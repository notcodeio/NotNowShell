#pragma once
// Start NotNow Shell at sign-in through the per-user Run key (no administrator rights, no shell replacement).
// The registry key is a parameter so tests and `--autostart-key` can use a throw-away key.
#include "common.hpp"
#include "store_package.hpp"
namespace autostart {
inline const wchar_t* defaultKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
inline const wchar_t* valueName = L"NotNow";
// "C:\path\NotNow.exe" --user-config --config "C:\custom.ini" (the options of the current launch that matter at sign-in).
inline std::wstring command(const std::wstring& executable, bool userConfig, const std::wstring& configOverride) {
    std::wstring text = L"\"" + executable + L"\"";
    if (userConfig) text += L" --user-config";
    if (!configOverride.empty()) text += L" --config \"" + configOverride + L"\"";
    return text;
}
inline bool enabled(const std::wstring& key = defaultKey) {
    HKEY handle = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, KEY_QUERY_VALUE, &handle) != ERROR_SUCCESS) return false;
    DWORD type = 0, size = 0;
    bool present = RegQueryValueExW(handle, valueName, nullptr, &type, nullptr, &size) == ERROR_SUCCESS && type == REG_SZ;
    RegCloseKey(handle);
    return present;
}
// Writes (enable) or deletes the Run value; returns false when the registry refuses.
inline bool apply(bool enable, const std::wstring& commandLine, const std::wstring& key = defaultKey) {
    if (storepkg::packaged() && key == defaultKey) return true; // a Store copy starts through its StartupTask (store_package.hpp)
    HKEY handle = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &handle, nullptr) != ERROR_SUCCESS)
        return false;
    LSTATUS status = enable ? RegSetValueExW(handle, valueName, 0, REG_SZ, (const BYTE*)commandLine.c_str(),
                                             (DWORD)((commandLine.size() + 1) * sizeof(wchar_t)))
                            : RegDeleteValueW(handle, valueName);
    RegCloseKey(handle);
    return status == ERROR_SUCCESS || (!enable && status == ERROR_FILE_NOT_FOUND);
}
// Self-repair: the Run value exists and points at another copy of NotNow.exe (the folder was moved, the app was
// reinstalled elsewhere) -> only the path is rewritten, the options after it stay. A value that is missing or points at
// something that is not NotNow.exe is left alone. True when the value was changed.
inline bool refresh(const std::wstring& executable, const std::wstring& key = defaultKey) {
    if (storepkg::packaged() && key == defaultKey) return false; // nothing to repoint: the Store copy has no Run value
    HKEY handle = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &handle) != ERROR_SUCCESS) return false;
    wchar_t buffer[2048];
    DWORD type = 0, size = sizeof(buffer) - sizeof(wchar_t);
    bool changed = false;
    if (RegQueryValueExW(handle, valueName, nullptr, &type, (BYTE*)buffer, &size) == ERROR_SUCCESS && type == REG_SZ) {
        buffer[size / sizeof(wchar_t)] = 0;
        std::wstring value = buffer, path, rest;
        if (!value.empty() && value[0] == L'"') {
            auto close = value.find(L'"', 1);
            if (close != std::wstring::npos) path = value.substr(1, close - 1), rest = value.substr(close + 1);
        } else {
            auto space = value.find(L' ');
            path = value.substr(0, space);
            if (space != std::wstring::npos) rest = value.substr(space);
        }
        auto slash = path.find_last_of(L"\\/");
        auto name = path.substr(slash == std::wstring::npos ? 0 : slash + 1);
        if (!_wcsicmp(name.c_str(), L"NotNow.exe") && _wcsicmp(path.c_str(), executable.c_str())) {
            std::wstring fixed = L"\"" + executable + L"\"" + rest;
            changed = RegSetValueExW(handle, valueName, 0, REG_SZ, (const BYTE*)fixed.c_str(),
                                     (DWORD)((fixed.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
        }
    }
    RegCloseKey(handle);
    return changed;
}
} // namespace autostart
