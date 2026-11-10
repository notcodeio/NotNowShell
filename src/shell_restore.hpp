#pragma once
// "Give Windows back" without PowerShell: the sign-in Shell value goes back to Explorer, but only when it points at
// NotNow; a value that names anything else is not ours to change. Taskbar, work area and Snap come back through the
// recovery journal (recovery.hpp); starting Explorer after the core is gone is `--explorer-after <pid>` in main.cpp.
#include "common.hpp"
#include <algorithm>
#include <string>
namespace shellrestore {
inline const wchar_t* winlogonKey = L"Software\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon";
inline const wchar_t* winlogonKeyMachine = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon";
// A string value of any length ("" when it is missing or not a string).
inline std::wstring readString(HKEY root, const wchar_t* subkey, const wchar_t* name) {
    DWORD bytes = 0;
    if (RegGetValueW(root, subkey, name, RRF_RT_REG_SZ, nullptr, nullptr, &bytes) != ERROR_SUCCESS || bytes < sizeof(wchar_t)) return {};
    std::wstring value(bytes / sizeof(wchar_t), L'\0');
    if (RegGetValueW(root, subkey, name, RRF_RT_REG_SZ, nullptr, value.data(), &bytes) != ERROR_SUCCESS) return {};
    value.resize(wcsnlen(value.c_str(), value.size()));
    return value;
}
inline bool namesNotNow(std::wstring value) {
    std::transform(value.begin(), value.end(), value.begin(), ::towlower);
    return value.find(L"notnow") != std::wstring::npos;
}
// Per-user value (`remove` = true): deleted, Windows then uses the machine-wide one. Machine value: set to explorer.exe.
// True when something was changed.
inline bool undoShell(HKEY root, const wchar_t* subkey, bool remove) {
    if (!namesNotNow(readString(root, subkey, L"Shell"))) return false;
    if (remove) return RegDeleteKeyValueW(root, subkey, L"Shell") == ERROR_SUCCESS;
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) return false;
    const wchar_t explorer[] = L"explorer.exe";
    bool ok = RegSetValueExW(key, L"Shell", 0, REG_SZ, (const BYTE*)explorer, sizeof(explorer)) == ERROR_SUCCESS;
    RegCloseKey(key);
    return ok;
}
inline void undoWinlogon() {
    undoShell(HKEY_CURRENT_USER, winlogonKey, true);
    undoShell(HKEY_LOCAL_MACHINE, winlogonKeyMachine, false); // needs administrator rights; without them it changes nothing
}
} // namespace shellrestore
