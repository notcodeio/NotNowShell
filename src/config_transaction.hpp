#pragma once
#include "common.hpp"
#include "ini_unicode.hpp"
// All edits target a sibling temporary file. The live configuration changes once.
class ConfigTransaction {
    std::wstring destination, temporary;

public:
    explicit ConfigTransaction(const wchar_t* path)
        : destination(path), temporary(destination + L".settings-" + std::to_wstring(GetCurrentProcessId()) + L".tmp") {
    }
    ~ConfigTransaction() { DeleteFileW(temporary.c_str()); }
    ConfigTransaction(const ConfigTransaction&) = delete;
    ConfigTransaction& operator=(const ConfigTransaction&) = delete;
    const std::wstring& workingPath() const { return temporary; } // the sibling file all edits go to until commit()
    bool begin() {
        iniunicode::ensure(destination); // keeps non-ASCII values intact (see ini_unicode.hpp)
        return CopyFileW(destination.c_str(), temporary.c_str(), FALSE) != FALSE;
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
// (file locked by an editor, read-only) the profile API is used directly so the setting is not lost.
inline bool writeConfigValue(const wchar_t* path, const wchar_t* section, const wchar_t* key, const wchar_t* value) {
    {
        ConfigTransaction transaction(path);
        if (transaction.begin()) {
            bool ok = value ? transaction.write(section, key, value) : transaction.remove(section, key);
            if (ok && transaction.commit()) return true;
        }
    }
    return WritePrivateProfileStringW(section, key, value, path) != FALSE;
}
