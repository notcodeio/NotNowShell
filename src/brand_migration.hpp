#pragma once
// Recoverable brand migration. A committed manifest is the authority; the old tree is never the authority again.
// Each published file is flushed and atomically renamed. A crash between files resumes the same manifest before use.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <filesystem>
#include <string>
#include <vector>
#include <algorithm>
#include <cwctype>
#include "recovery_journal.hpp"

namespace brandmigration {
namespace fs = std::filesystem;
inline constexpr wchar_t LegacyName[] = L"AetherUI";
inline constexpr wchar_t LegacyIni[] = L"aetherui.ini";
inline constexpr wchar_t LegacyExecutable[] = L"AetherUI.exe";
inline constexpr wchar_t LegacyController[] = L"AetherUI.Controller";
inline constexpr wchar_t LegacyShellMutex[] = L"Local\\AetherUI.Shell.";
inline constexpr wchar_t LegacyOnboardingMutex[] = L"Local\\AetherUI.Onboarding.";
inline constexpr char LegacyJournalHeader[] = "AetherUI-journal 1\n";
// The core publishes all data first, then the Run value, and only then retires original files. A failed registry
// transaction therefore leaves a complete old installation as well as the resumable new one.
inline bool deferRetirement = false;
struct Result {
    bool ok = true, changed = false;
    unsigned conflicts = 0;
    std::wstring error, backup;
};
inline Result failure(const std::wstring& what) {
    Result r;
    r.ok = false;
    r.error = what;
    return r;
}
inline bool present(const fs::path& path) {
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}
inline bool safe(const fs::path& path) {
    // No junctions/symlinks, including ancestors: neither a backup nor a published file may escape the selected roots.
    for (auto p = path; !p.empty(); p = p.parent_path()) {
        auto a = GetFileAttributesW(p.c_str());
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
        if (p == p.parent_path()) break;
    }
    return true;
}
inline bool directories(const fs::path& path) {
    if (!safe(path)) return false;
    std::error_code ec;
    fs::create_directories(path, ec);
    return !ec;
}
inline std::wstring digest(std::wstring name) {
    unsigned long long h = 1469598103934665603ull;
    for (auto c : name) h = (h ^ (unsigned)towlower(c)) * 1099511628211ull;
    wchar_t value[32];
    swprintf(value, 32, L"%016llx", h);
    return value;
}
struct Lock {
    HANDLE handle = nullptr;
    bool held = false;
    explicit Lock(const std::wstring& name, DWORD timeout = 5000) {
        handle = CreateMutexW(nullptr, FALSE, name.c_str());
        if (handle) {
            auto r = WaitForSingleObject(handle, timeout);
            held = r == WAIT_OBJECT_0 || r == WAIT_ABANDONED;
        }
    }
    ~Lock() {
        if (handle) {
            if (held) ReleaseMutex(handle);
            CloseHandle(handle);
        }
    }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
};
inline bool sameFile(const fs::path& a, const fs::path& b) {
    HANDLE x = CreateFileW(a.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    HANDLE y = CreateFileW(b.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    bool ok = x != INVALID_HANDLE_VALUE && y != INVALID_HANDLE_VALUE;
    LARGE_INTEGER nx{}, ny{};
    if (ok) ok = GetFileSizeEx(x, &nx) && GetFileSizeEx(y, &ny) && nx.QuadPart == ny.QuadPart;
    char bx[32768], by[32768];
    DWORD rx = 0, ry = 0;
    while (ok) {
        ok = ReadFile(x, bx, sizeof(bx), &rx, nullptr) && ReadFile(y, by, sizeof(by), &ry, nullptr) && rx == ry;
        if (!ok || !rx) break;
        ok = std::equal(bx, bx + rx, by);
    }
    if (x != INVALID_HANDLE_VALUE) CloseHandle(x);
    if (y != INVALID_HANDLE_VALUE) CloseHandle(y);
    return ok;
}
inline fs::path temporary(const fs::path& target) {
    static LONG serial = 0;
    return target.wstring() + L".migration-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
           std::to_wstring(InterlockedIncrement(&serial)) + L".tmp";
}
inline bool atomicCopy(const fs::path& from, const fs::path& to, bool replace = false) {
    if (!safe(from) || !safe(to) || !directories(to.parent_path())) return false;
    auto tmp = temporary(to);
    if (!CopyFileW(from.c_str(), tmp.c_str(), TRUE)) return false;
    auto attr = GetFileAttributesW(tmp.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES) SetFileAttributesW(tmp.c_str(), attr & ~FILE_ATTRIBUTE_READONLY);
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    bool ok = f != INVALID_HANDLE_VALUE && FlushFileBuffers(f);
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    if (ok)
        ok = MoveFileExW(tmp.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0));
    if (!ok) DeleteFileW(tmp.c_str());
    return ok;
}
inline bool writeText(const fs::path& to, const std::wstring& text) {
    if (!safe(to) || !directories(to.parent_path())) return false;
    auto tmp = temporary(to);
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD n = 0;
    auto size = DWORD(text.size() * sizeof(wchar_t));
    bool ok = WriteFile(f, text.data(), size, &n, nullptr) && n == size && FlushFileBuffers(f);
    CloseHandle(f);
    if (ok) ok = MoveFileExW(tmp.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (!ok) DeleteFileW(tmp.c_str());
    return ok;
}
inline bool readText(const fs::path& from, std::wstring& text) {
    if (!safe(from)) return false;
    HANDLE f = CreateFileW(from.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    DWORD n = 0;
    bool ok =
        GetFileSizeEx(f, &size) && size.QuadPart >= 0 && size.QuadPart <= 16 * 1024 * 1024 && !(size.QuadPart % 2);
    if (ok) {
        text.resize(size_t(size.QuadPart / 2));
        ok = ReadFile(f, text.data(), DWORD(size.QuadPart), &n, nullptr) && n == size.QuadPart;
    }
    CloseHandle(f);
    return ok;
}
inline bool relative(const std::wstring& text) {
    fs::path p(text);
    if (text.empty() || p.is_absolute() || p.has_root_name() || text.find_first_of(L"\r\n\t:") != std::wstring::npos)
        return false;
    for (const auto& part : p)
        if (part == L".." || part == L".") return false;
    return true;
}
struct Entry {
    std::wstring from, to;
    bool directory = false, keep = false;
};
inline std::wstring manifest(const std::vector<Entry>& entries) {
    std::wstring text = L"Shellarchy migration 1\n";
    for (const auto& e : entries)
        text += (e.directory ? L"d" : e.keep ? L"k" : L"f") + std::wstring(L"\t") + e.from + L"\t" + e.to + L"\n";
    return text;
}
inline bool parse(const std::wstring& text, std::vector<Entry>& entries) {
    const std::wstring header = L"Shellarchy migration 1\n";
    if (text.compare(0, header.size(), header)) return false;
    size_t at = header.size();
    while (at < text.size()) {
        auto end = text.find(L'\n', at), mid = text.find(L'\t', at + 2);
        if (end == std::wstring::npos || mid == std::wstring::npos || mid >= end || at + 2 >= mid ||
            text[at + 1] != L'\t')
            return false;
        auto flag = text[at];
        Entry e{text.substr(at + 2, mid - at - 2), text.substr(mid + 1, end - mid - 1), flag == L'd', flag == L'k'};
        if ((flag != L'f' && flag != L'k' && flag != L'd') || !relative(e.from) || !relative(e.to)) return false;
        entries.push_back(e);
        at = end + 1;
    }
    return true;
}
inline bool add(std::vector<Entry>& entries, const fs::path& sourceRoot, const fs::path& targetRoot,
                const std::wstring& from, const std::wstring& to) {
    if (!relative(from) || !relative(to) || !safe(sourceRoot / from) || !safe(targetRoot / to)) return false;
    auto attr = GetFileAttributesW((sourceRoot / from).c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) return false;
    bool dir = (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
    entries.push_back({from, to, dir, !dir && present(targetRoot / to)});
    if (dir) {
        std::error_code ec;
        fs::directory_iterator it(sourceRoot / from, ec), end;
        if (ec) return false;
        for (; it != end; it.increment(ec)) {
            if (ec || !add(entries, sourceRoot, targetRoot, (fs::path(from) / it->path().filename()).wstring(),
                           (fs::path(to) / it->path().filename()).wstring()))
                return false;
        }
        if (ec) return false;
    }
    return true;
}
// `stopAfter` is an injected crash boundary for tests: an unfinished manifest remains resumable.
inline Result transfer(const fs::path& source, const fs::path& target, const std::wstring& kind,
                       const std::vector<std::pair<std::wstring, std::wstring>>& roots, int stopAfter = -1) {
    auto root = target / (L".shellarchy-migration-" + digest(source.wstring() + L"|" + kind));
    Lock lock(L"Local\\Shellarchy.Migration." + digest(root.wstring()));
    if (!lock.held) return failure(L"Migration is busy: " + root.wstring());
    if (!safe(source) || !safe(target) || !safe(root)) return failure(L"Migration refuses a reparse point");
    std::vector<Entry> entries;
    bool committed = present(root / L"complete");
    if (committed) {
        std::wstring marker;
        if (!readText(root / L"complete", marker) || marker != L"committed\n")
            return failure(L"Invalid migration commit marker: " + root.wstring());
    }
    if (present(root / L"manifest")) {
        std::wstring bytes;
        if (!readText(root / L"manifest", bytes) || !parse(bytes, entries))
            return failure(L"Invalid migration manifest: " + root.wstring());
    } else {
        if (committed) return failure(L"Missing committed migration manifest");
        for (auto& r : roots)
            if (!add(entries, source, target, r.first, r.second))
                return failure(L"Cannot enumerate migration source: " + r.first);
        if (entries.empty()) return {};
        // Backup is complete before the manifest allows publishing or deleting anything.
        for (auto& e : entries) {
            if (e.directory) {
                if (!directories(root / L"backup" / e.from)) return failure(L"Cannot create migration backup");
            } else if (!atomicCopy(source / e.from, root / L"backup" / e.from, true))
                return failure(L"Cannot back up: " + e.from);
        }
        if (!writeText(root / L"manifest", manifest(entries))) return failure(L"Cannot save migration manifest");
    }
    Result result;
    result.backup = (root / L"backup").wstring();
    result.changed = !committed && !entries.empty();
    if (!committed) {
        for (const auto& e : entries)
            if (!e.directory && !sameFile(source / e.from, root / L"backup" / e.from))
                return failure(L"Legacy data changed after backup: " + e.from);
        int count = 0;
        for (auto& e : entries) {
            if (stopAfter >= 0 && count++ == stopAfter) return failure(L"Injected migration interruption");
            if (e.directory) {
                if (!directories(target / e.to)) return failure(L"Cannot publish directory: " + e.to);
            } else if (e.keep)
                ++result.conflicts;
            else if (present(target / e.to)) {
                if (!sameFile(root / L"backup" / e.from, target / e.to))
                    return failure(L"Migration destination changed: " + e.to);
            } else if (!atomicCopy(root / L"backup" / e.from, target / e.to))
                return failure(L"Cannot publish: " + e.to);
        }
        if (!writeText(root / L"complete", L"committed\n")) return failure(L"Cannot commit migration");
    }
    if (deferRetirement) return result;
    // Cleanup is also repeatable. A source changed since its backup is kept, never deleted on a guess.
    for (auto i = entries.rbegin(); i != entries.rend(); ++i) {
        auto original = source / i->from;
        if (!safe(original)) return failure(L"Migration source became a reparse point");
        if (kind == L"local" && (original.filename() == L"shell-policy-backup.json" ||
                                 original.extension() == L".ps1" || original.extension() == L".cmd"))
            continue;
        if (i->directory)
            RemoveDirectoryW(original.c_str());
        else if (present(original) && sameFile(original, root / L"backup" / i->from)) {
            auto attributes = GetFileAttributesW(original.c_str());
            if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY)) {
                // Settings can remain as a redundant backup. An active legacy journal cannot: replaying its stale
                // system state on a later start could undo the user's newer taskbar/work-area settings.
                if (_wcsicmp(original.extension().c_str(), L".recovery")) continue;
                if (!SetFileAttributesW(original.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY))
                    return failure(L"Cannot retire readonly legacy recovery journal: " + i->from);
            }
            if (!DeleteFileW(original.c_str())) return failure(L"Cannot retire migrated source: " + i->from);
        }
    }
    return result;
}
inline Result config(const std::wstring& oldFile, const std::wstring& newFile, int stopAfter = -1) {
    fs::path from(oldFile), to(newFile);
    wchar_t full[32768]{};
    auto length = GetFullPathNameW(oldFile.c_str(), 32768, full, nullptr);
    Lock legacyWriter(L"Local\\AetherUI.Config." + digest(length && length < 32768 ? std::wstring(full) : oldFile));
    if (!legacyWriter.held) return failure(L"Legacy configuration writer is busy");
    // A live owner (even on another desktop) must keep its files and recovery identity.
    journal::State state;
    auto oldJournal = oldFile + L".recovery";
    if (journal::read(oldJournal, state) == journal::Load::Ok && journal::ownerAlive(state))
        return failure(L"Legacy configuration is in use");
    if (present(oldJournal) && present(newFile + L".recovery") && !sameFile(oldJournal, newFile + L".recovery"))
        return failure(L"Both recovery journals exist; recover the legacy configuration first with --recover --config");
    auto migrationRoot =
        to.parent_path() /
        (L".shellarchy-migration-" + digest(from.parent_path().wstring() + L"|config:" + from.filename().wstring()));
    auto example = to.parent_path() / L"shellarchy.example.ini";
    // New package defaults must not hide old user settings. Do this under the legacy writer lock and only before
    // preparing the manifest: an identical old/default config must also survive the later retirement phase.
    if (!present(migrationRoot / L"manifest") && present(from) && present(to) && present(example) &&
        sameFile(to, example)) {
        if (!MoveFileExW(to.c_str(), (to.wstring() + L".shipped-before-migration").c_str(), MOVEFILE_WRITE_THROUGH))
            return failure(L"Cannot preserve shipped defaults before importing legacy settings");
    }
    std::vector<std::pair<std::wstring, std::wstring>> roots;
    std::error_code ec;
    if (present(from.parent_path())) {
        fs::directory_iterator it(from.parent_path(), ec), end;
        if (ec) return failure(L"Cannot inspect legacy configuration directory");
        auto leaf = from.filename().wstring();
        for (; it != end; it.increment(ec)) {
            if (ec) return failure(L"Cannot enumerate legacy configuration directory");
            auto name = it->path().filename().wstring();
            if (!_wcsicmp(name.c_str(), leaf.c_str()) ||
                !_wcsnicmp(name.c_str(), (leaf + L".").c_str(), leaf.size() + 1))
                roots.push_back({name, to.filename().wstring() + name.substr(leaf.size())});
        }
        if (ec) return failure(L"Cannot enumerate legacy configuration directory");
    }
    return transfer(from.parent_path(), to.parent_path(), L"config:" + from.filename().wstring(), roots, stopAfter);
}
inline Result localData(const std::wstring& localRoot) {
    if (localRoot.empty()) return {};
    fs::path oldRoot = fs::path(localRoot) / L"AetherUI", newRoot = fs::path(localRoot) / L"Shellarchy";
    std::vector<std::pair<std::wstring, std::wstring>> roots;
    if (present(oldRoot)) {
        std::error_code ec;
        fs::directory_iterator it(oldRoot, ec), end;
        if (ec) return failure(L"Cannot inspect legacy local data");
        for (; it != end; it.increment(ec)) {
            if (ec) return failure(L"Cannot enumerate legacy local data");
            auto name = it->path().filename().wstring();
            auto ext = it->path().extension().wstring();
            for (auto& c : ext) c = (wchar_t)towlower(c);
            // The logon policy and recovery scripts can reference these old paths. Preserve installed
            // runtimes/archives.
            if (!_wcsicmp(name.c_str(), L"archive") || !_wcsnicmp(name.c_str(), L"runtime-", 8) || ext == L".exe" ||
                ext == L".dll" || ext == L".pdb" ||
                name.compare(0, std::wstring(L".shellarchy-migration-").size(), L".shellarchy-migration-") == 0)
                continue;
            roots.push_back({name, name});
        }
        if (ec) return failure(L"Cannot enumerate legacy local data");
    }
    return transfer(oldRoot, newRoot, L"local", roots);
}
inline std::wstring environment(const wchar_t* name) {
    auto size = GetEnvironmentVariableW(name, nullptr, 0);
    if (!size) return {};
    std::wstring text(size, 0);
    auto n = GetEnvironmentVariableW(name, text.data(), size);
    if (!n || n >= size) return {};
    text.resize(n);
    return text;
}
} // namespace brandmigration
