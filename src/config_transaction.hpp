#pragma once
#include "common.hpp"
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
    bool begin() { return CopyFileW(destination.c_str(), temporary.c_str(), FALSE) != FALSE; }
    bool write(const wchar_t* section, const wchar_t* key, const std::wstring& value) {
        return WritePrivateProfileStringW(section, key, value.c_str(), temporary.c_str()) != FALSE;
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
