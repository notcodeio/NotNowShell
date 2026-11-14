#pragma once
#include "common.hpp"
#include "ini_unicode.hpp"
// One writer of a configuration file at a time, across processes: the core and its modules, quick settings, the settings
// page. A transaction copies the whole file, edits the copy and replaces the file; two of them at once would both copy
// the same version and the later replace would drop the keys the earlier one wrote. Writers hold it for milliseconds.
class ConfigLock {
    HANDLE mutex = nullptr;
    bool owned = false;

public:
    ConfigLock() = default;
    ConfigLock(const ConfigLock&) = delete;
    ConfigLock& operator=(const ConfigLock&) = delete;
    ~ConfigLock() { release(); }
    // False when another writer did not let go within `wait` ms (a hung process): the caller then writes nothing.
    bool acquire(const std::wstring& path, DWORD wait = 2000) {
        if (owned) return true;
        wchar_t full[MAX_PATH * 2];
        DWORD length = GetFullPathNameW(path.c_str(), MAX_PATH * 2, full, nullptr);
        std::wstring name = length && length < MAX_PATH * 2 ? std::wstring(full, length) : path;
        unsigned long long h = 1469598103934665603ull; // FNV-1a of the lower-case full path
        for (auto c : name) h = (h ^ (unsigned)towlower(c)) * 1099511628211ull;
        wchar_t id[64];
        swprintf(id, 64, L"Local\\NotNow.Config.%016llx", h);
        if (!mutex) mutex = CreateMutexW(nullptr, FALSE, id);
        if (!mutex) return false;
        auto r = WaitForSingleObject(mutex, wait);
        owned = r == WAIT_OBJECT_0 || r == WAIT_ABANDONED; // abandoned: a writer died; its temporary file never replaced ours
        return owned;
    }
    bool held() const { return owned; }
    void release() {
        if (owned) ReleaseMutex(mutex);
        owned = false;
        if (mutex) CloseHandle(mutex);
        mutex = nullptr;
    }
};
// All edits target a sibling temporary file. The live configuration changes once. The lock is held from begin() until
// the transaction ends.
class ConfigTransaction {
    std::wstring destination, temporary;
    ConfigLock lock;
    bool directWriteSafe = false; // the live file, not just the staged copy, has a Unicode BOM

public:
    explicit ConfigTransaction(const wchar_t* path)
        : destination(path), temporary(destination + L".settings-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                                       std::to_wstring(GetCurrentThreadId()) + L".tmp") {
    }
    ~ConfigTransaction() { DeleteFileW(temporary.c_str()); }
    ConfigTransaction(const ConfigTransaction&) = delete;
    ConfigTransaction& operator=(const ConfigTransaction&) = delete;
    const std::wstring& workingPath() const { return temporary; } // the sibling file all edits go to until commit()
    bool locked() const { return lock.held(); }
    bool canWriteDirectly() const { return locked() && directWriteSafe; }
    bool begin() {
        directWriteSafe = false;
        if (!lock.acquire(destination)) return false;
        if (!iniunicode::ensure(destination)) return false;
        bool copied = CopyFileW(destination.c_str(), temporary.c_str(), FALSE) != FALSE;
        if (!copied && GetLastError() != ERROR_FILE_NOT_FOUND) return false;
        auto file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, copied ? OPEN_EXISTING : CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER size{};
        bool ready = GetFileSizeEx(file, &size) != FALSE;
        // The profile API would keep a new/empty file ANSI. Seed only the staged
        // copy, so abandoning the transaction leaves even a missing INI intact.
        if (ready && size.QuadPart == 0) {
            const wchar_t bom = 0xFEFF;
            DWORD written = 0;
            ready = WriteFile(file, &bom, sizeof(bom), &written, nullptr) && written == sizeof(bom);
        }
        CloseHandle(file);
        directWriteSafe = ready && copied && size.QuadPart > 0;
        return ready;
    }
    bool write(const wchar_t* section, const wchar_t* key, const std::wstring& value) {
        return WritePrivateProfileStringW(section, key, value.c_str(), temporary.c_str()) != FALSE;
    }
    bool remove(const wchar_t* section, const wchar_t* key) {
        return WritePrivateProfileStringW(section, key, nullptr, temporary.c_str()) != FALSE;
    }
    // A whole section (every key and the header); a section that does not exist is not an error.
    bool removeSection(const wchar_t* section) {
        return WritePrivateProfileStringW(section, nullptr, nullptr, temporary.c_str()) != FALSE;
    }
    bool commit() {
        if (!lock.held()) return false;
        // The profile API also returns zero for a successful cache flush.
        WritePrivateProfileStringW(nullptr, nullptr, nullptr, temporary.c_str());
        auto file = CreateFileW(temporary.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        bool flushed = FlushFileBuffers(file) != FALSE;
        CloseHandle(file);
        if (!flushed) return false;
        return MoveFileExW(temporary.c_str(), destination.c_str(),
                           MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
    }
};
// One key, atomically: copy, edit, replace. A value of nullptr deletes the key. When the replacement is impossible
// (file locked by an editor, read-only) the profile API is used directly so the setting is not lost, still under the
// lock, and only when the live file was successfully prepared as Unicode.
inline bool writeConfigValue(const wchar_t* path, const wchar_t* section, const wchar_t* key, const wchar_t* value) {
    ConfigTransaction transaction(path);
    if (transaction.begin()) {
        bool ok = value ? transaction.write(section, key, value) : transaction.remove(section, key);
        if (ok && transaction.commit()) return true;
    }
    return transaction.canWriteDirectly() && WritePrivateProfileStringW(section, key, value, path) != FALSE;
}
// ---- Backup of a configuration that started fine ----------------------------------------------------------------
// `backupGood` copies the INI to `<ini>.good` (call it after a start that stayed up); `restoreIfBroken` runs before the
// file is read: an INI that is missing its Unicode BOM, is empty or cannot be read is set aside as
// `<ini>.broken-<yyyymmdd-hhmmss>` and `<ini>.good` takes its place. Without a `.good` copy nothing is touched.
inline bool configLooksBroken(const std::wstring& path) {
    auto file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return GetLastError() != ERROR_FILE_NOT_FOUND && GetLastError() != ERROR_PATH_NOT_FOUND;
    char head[4096]{};
    DWORD got = 0;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(file, &size) && ReadFile(file, head, sizeof(head), &got, nullptr);
    CloseHandle(file);
    if (!ok || size.QuadPart <= 2 || got < 2) return true;
    // a good INI is UTF-16LE with a BOM and at least one character after it
    if ((unsigned char)head[0] == 0xFF && (unsigned char)head[1] == 0xFE) return false;
    // Notepad saves UTF-8 (or ANSI): readable text with a [section] is the owner's edit, not damage; iniunicode::ensure converts it
    // at the start (R38). Binary data (a NUL byte) or text without any section stays "broken".
    if (memchr(head, 0, got)) return true;
    auto open = (const char*)memchr(head, '[', got);
    return !open || !memchr(open, ']', got - (open - head));
}
inline bool backupGood(const std::wstring& path) {
    if (configLooksBroken(path) || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    ConfigLock lock;
    if (!lock.acquire(path)) return false;
    return CopyFileW(path.c_str(), (path + L".good").c_str(), FALSE) != FALSE;
}
// True when the file was replaced from the backup.
inline bool restoreIfBroken(const std::wstring& path) {
    std::wstring good = path + L".good";
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES || GetFileAttributesW(good.c_str()) == INVALID_FILE_ATTRIBUTES)
        return false;
    if (!configLooksBroken(path) || configLooksBroken(good)) return false;
    ConfigLock lock;
    if (!lock.acquire(path)) return false;
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t stamp[32];
    swprintf(stamp, 32, L".broken-%04d%02d%02d-%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    if (!MoveFileExW(path.c_str(), (path + stamp).c_str(), MOVEFILE_REPLACE_EXISTING)) return false;
    return CopyFileW(good.c_str(), path.c_str(), FALSE) != FALSE;
}
