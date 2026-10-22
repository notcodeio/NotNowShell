#pragma once
// Start Shellarchy at sign-in through the per-user Run key (no administrator rights, no shell replacement).
// The registry key is a parameter so tests and `--autostart-key` can use a throw-away key.
#include "common.hpp"
namespace autostart {
inline const wchar_t* defaultKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
inline const wchar_t* valueName = L"Shellarchy";
// "C:\path\Shellarchy.exe" --user-config --config "C:\custom.ini" (the options of the current launch that matter at sign-in).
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
    HKEY handle = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &handle, nullptr) != ERROR_SUCCESS)
        return false;
    LSTATUS status = enable ? RegSetValueExW(handle, valueName, 0, REG_SZ, (const BYTE*)commandLine.c_str(),
                                             (DWORD)((commandLine.size() + 1) * sizeof(wchar_t)))
                            : RegDeleteValueW(handle, valueName);
    RegCloseKey(handle);
    return status == ERROR_SUCCESS || (!enable && status == ERROR_FILE_NOT_FOUND);
}
} // namespace autostart
