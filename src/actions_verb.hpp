#pragma once
// The optional "Shellarchy Actions" item in the CLASSIC Explorer menu (Win11: under "Show more options"). It is a per-user registry verb
// under HKCU only: it just runs ShellarchyActions.exe, and one call removes every key it made. `root` is the key that holds the verbs
// (tests pass their own, the product uses SystemFileAssociations\image\shell).
// shortcut: MultiSelectModel=Player hands all selected files to ONE process; a very long selection can still hit the command-line limit.
#include <windows.h>
#include <string>
namespace actionsverb {
inline const wchar_t* ProductRoot = L"Software\\Classes\\SystemFileAssociations\\image\\shell";
inline const wchar_t* Name = L"ShellarchyActions";
inline std::wstring keyOf(const wchar_t* root) { return std::wstring(root) + L"\\" + Name; }
inline bool installed(const wchar_t* root) {
    HKEY key = nullptr;
    bool found = RegOpenKeyExW(HKEY_CURRENT_USER, keyOf(root).c_str(), 0, KEY_READ, &key) == ERROR_SUCCESS;
    if (found) RegCloseKey(key);
    return found;
}
inline bool setText(HKEY key, const wchar_t* name, const std::wstring& value) {
    return RegSetValueExW(key, name, 0, REG_SZ, (const BYTE*)value.c_str(), (DWORD)((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}
inline bool install(const wchar_t* root, const std::wstring& exe, const std::wstring& config, const std::wstring& label) {
    auto base = keyOf(root);
    HKEY key = nullptr, command = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, base.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS) return false;
    bool ok = setText(key, nullptr, label) && setText(key, L"Icon", exe) && setText(key, L"MultiSelectModel", L"Player");
    RegCloseKey(key);
    if (ok && RegCreateKeyExW(HKEY_CURRENT_USER, (base + L"\\command").c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &command, nullptr) == ERROR_SUCCESS) {
        // "%1" covers one file; %* the whole selection (the tool drops repeated paths)
        ok = setText(command, nullptr, L"\"" + exe + L"\" --config \"" + config + L"\" \"%1\" %*");
        RegCloseKey(command);
    } else
        ok = false;
    if (!ok) RegDeleteTreeW(HKEY_CURRENT_USER, base.c_str());
    return ok;
}
inline void remove(const wchar_t* root) { RegDeleteTreeW(HKEY_CURRENT_USER, keyOf(root).c_str()); }
// Makes the registry match the setting. Called with every config reload.
inline void sync(const wchar_t* root, bool wanted, const std::wstring& exe, const std::wstring& config, const std::wstring& label) {
    if (!wanted) {
        if (installed(root)) remove(root);
        return;
    }
    install(root, exe, config, label); // rewritten each time: the exe or ini may have moved
}
} // namespace actionsverb
