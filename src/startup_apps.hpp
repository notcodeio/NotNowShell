#pragma once
// What Explorer does at sign-in and the logon shell must do instead: RunOnce, Run (HKLM, HKLM 32-bit, HKCU) and the
// two Startup folders, honouring the Task Manager "Startup apps" switches (StartupApproved). Used by ShellarchySession.exe.
#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#include <string>
#include <vector>
namespace startupapps {
// StartupApproved value: first byte with bit 0 set (3, 7) means "disabled in Task Manager". No value = enabled.
inline bool approved(const std::vector<BYTE>& data) { return data.empty() || !(data[0] & 1); }
inline const wchar_t* realBase = L"Software\\Microsoft\\Windows\\CurrentVersion";
inline bool approvedIn(HKEY root, const wchar_t* subkey, const std::wstring& name, const wchar_t* base = realBase) {
    std::wstring path = std::wstring(base) + L"\\Explorer\\StartupApproved\\" + subkey;
    DWORD size = 0;
    if (RegGetValueW(root, path.c_str(), name.c_str(), RRF_RT_REG_BINARY, nullptr, nullptr, &size) != ERROR_SUCCESS || !size) return true;
    std::vector<BYTE> data(size);
    if (RegGetValueW(root, path.c_str(), name.c_str(), RRF_RT_REG_BINARY, nullptr, data.data(), &size) != ERROR_SUCCESS) return true;
    return approved(data);
}
inline bool launch(std::wstring line) {
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    bool ok = CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process) != 0;
    if (ok) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
    return ok;
}
// Values of one Run-like key as (name, expanded command line).
inline std::vector<std::pair<std::wstring, std::wstring>> values(HKEY root, const wchar_t* key, REGSAM view = 0) {
    std::vector<std::pair<std::wstring, std::wstring>> result;
    HKEY handle = nullptr;
    if (RegOpenKeyExW(root, key, 0, KEY_QUERY_VALUE | view, &handle) != ERROR_SUCCESS) return result;
    for (DWORD index = 0;; ++index) {
        wchar_t name[16384];
        DWORD length = 16384;
        if (RegEnumValueW(handle, index, name, &length, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        DWORD size = 0;
        if (RegGetValueW(handle, nullptr, name, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS || !size) continue;
        std::wstring text(size / sizeof(wchar_t), L'\0');
        if (RegGetValueW(handle, nullptr, name, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, text.data(), &size) != ERROR_SUCCESS) continue;
        text.resize(wcsnlen(text.c_str(), text.size()));
        result.emplace_back(name, text);
    }
    RegCloseKey(handle);
    return result;
}
// Returns how many entries were started. `skipName` is our own Run value (the core is already running).
// `base`/`real` let a test point at a throw-away HKCU key and skip HKLM and the real Startup folders.
inline int runAll(const wchar_t* skipName, const wchar_t* base = realBase, bool real = true) {
    std::wstring runKey = std::wstring(base) + L"\\Run", onceKey = std::wstring(base) + L"\\RunOnce";
    int started = 0;
    for (HKEY root : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER})
        if (real || root == HKEY_CURRENT_USER)
        for (auto& item : values(root, onceKey.c_str())) {
            std::wstring name = item.first, line = item.second;
            HKEY handle = nullptr; // deleted first: a failing entry must not run at every sign-in
            if (RegOpenKeyExW(root, onceKey.c_str(), 0, KEY_SET_VALUE, &handle) == ERROR_SUCCESS) {
                RegDeleteValueW(handle, name.c_str());
                RegCloseKey(handle);
            }
            started += launch(line);
        }
    struct Source {
        HKEY root;
        REGSAM view;
        const wchar_t* approvedKey;
    };
    for (Source source : {Source{HKEY_LOCAL_MACHINE, 0, L"Run"}, Source{HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY, L"Run32"},
                          Source{HKEY_CURRENT_USER, 0, L"Run"}})
        for (auto& item : values(source.root, runKey.c_str(), source.view)) {
            if (!real && source.root != HKEY_CURRENT_USER) continue;
            if (skipName && !_wcsicmp(item.first.c_str(), skipName)) continue;
            if (!approvedIn(source.root, source.approvedKey, item.first, base)) continue;
            started += launch(item.second);
        }
    for (int folder : {CSIDL_COMMON_STARTUP, CSIDL_STARTUP}) {
        if (!real) break;
        wchar_t directory[MAX_PATH]{};
        if (FAILED(SHGetFolderPathW(nullptr, folder, nullptr, SHGFP_TYPE_CURRENT, directory))) continue;
        WIN32_FIND_DATAW found;
        HANDLE search = FindFirstFileW((std::wstring(directory) + L"\\*").c_str(), &found);
        if (search == INVALID_HANDLE_VALUE) continue;
        do {
            if (found.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
            if (!approvedIn(folder == CSIDL_STARTUP ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE, L"StartupFolder", found.cFileName) ||
                (folder == CSIDL_COMMON_STARTUP && !approvedIn(HKEY_CURRENT_USER, L"StartupFolder", found.cFileName)))
                continue;
            auto path = std::wstring(directory) + L"\\" + found.cFileName;
            started += (INT_PTR)ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, directory, SW_SHOWNORMAL) > 32;
        } while (FindNextFileW(search, &found));
        FindClose(search);
    }
    return started;
}
} // namespace startupapps
