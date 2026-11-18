#pragma once
// Which program sent a notification, and what a click on its record in the notification centre does (R62).
// The history line carries one more field, "launch": "exe:<full path of the program>" for a tray balloon and "aumid:<id>" for a Windows
// toast. A click brings the program's window forward when it has one, otherwise starts the program. A line without the field (written
// before) or with a program that cannot be named has no launch and its record is no button.
#include <windows.h>
#include <dwmapi.h>
#include <string>
namespace noticeapp {
inline constexpr const wchar_t* ExePrefix = L"exe:";
inline constexpr const wchar_t* AumidPrefix = L"aumid:";
inline bool startsWith(const std::wstring& text, const wchar_t* prefix) { return !_wcsnicmp(text.c_str(), prefix, wcslen(prefix)); }
inline bool sameText(const std::wstring& a, const std::wstring& b) { return !_wcsicmp(a.c_str(), b.c_str()); }
// What the history keeps; empty when there is nothing worth a click.
inline std::wstring forExe(const std::wstring& path) {
    if (path.size() < 5 || _wcsicmp(path.c_str() + path.size() - 4, L".exe")) return L"";
    auto cut = path.find_last_of(L"\\/");
    auto name = cut == std::wstring::npos ? path : path.substr(cut + 1);
    if (sameText(name, L"explorer.exe") || sameText(name, L"applicationframehost.exe")) return L""; // the shell itself: nothing to open
    return ExePrefix + path;
}
inline std::wstring forAumid(const std::wstring& aumid) { return aumid.empty() ? std::wstring() : AumidPrefix + aumid; }
inline std::wstring pathOfProcess(DWORD pid) {
    std::wstring path;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return path;
    wchar_t buffer[32768];
    DWORD size = 32768;
    if (QueryFullProcessImageNameW(process, 0, buffer, &size)) path.assign(buffer, size);
    CloseHandle(process);
    return path;
}
// The program behind a tray icon's window.
inline std::wstring forWindow(HWND owner) {
    DWORD pid = 0;
    if (!owner || !GetWindowThreadProcessId(owner, &pid) || !pid) return L"";
    return forExe(pathOfProcess(pid));
}
inline std::wstring aumidOfProcess(DWORD pid) {
    using Get = LONG(WINAPI*)(HANDLE, UINT32*, PWSTR);
    static Get get = (Get)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetApplicationUserModelId");
    std::wstring id;
    HANDLE process = get ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : nullptr;
    if (!process) return id;
    wchar_t buffer[256];
    UINT32 size = 256;
    if (get(process, &size, buffer) == ERROR_SUCCESS && size > 1) id.assign(buffer, size - 1);
    CloseHandle(process);
    return id;
}
struct Search {
    std::wstring launch;
    HWND found = nullptr;
};
inline bool windowShown(HWND window) {
    if (!IsWindowVisible(window) || GetWindow(window, GW_OWNER)) return false;
    if (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return false;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return false;
    return GetWindowTextLengthW(window) > 0;
}
inline BOOL CALLBACK matchChild(HWND child, LPARAM value) {
    auto* search = (Search*)value;
    DWORD pid = 0;
    GetWindowThreadProcessId(child, &pid);
    if (pid && sameText(aumidOfProcess(pid), search->launch.substr(wcslen(AumidPrefix)))) {
        search->found = child;
        return FALSE;
    }
    return TRUE;
}
inline BOOL CALLBACK matchWindow(HWND window, LPARAM value) {
    auto* search = (Search*)value;
    if (!windowShown(window)) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (!pid) return TRUE;
    if (startsWith(search->launch, ExePrefix)) {
        if (sameText(pathOfProcess(pid), search->launch.substr(wcslen(ExePrefix)))) {
            search->found = window;
            return FALSE;
        }
        return TRUE;
    }
    wchar_t cls[64]{};
    GetClassNameW(window, cls, 64);
    bool match = sameText(aumidOfProcess(pid), search->launch.substr(wcslen(AumidPrefix)));
    if (!match && !wcscmp(cls, L"ApplicationFrameWindow")) { // a Store app: its window lives in the frame host, the program in a child
        EnumChildWindows(window, matchChild, value);
        if (search->found) {
            search->found = window;
            return FALSE;
        }
    }
    if (match) {
        search->found = window;
        return FALSE;
    }
    return TRUE;
}
// The topmost shown window of the program, or null.
inline HWND findWindow(const std::wstring& launch) {
    if (!startsWith(launch, ExePrefix) && !startsWith(launch, AumidPrefix)) return nullptr;
    Search search{launch, nullptr};
    EnumWindows(matchWindow, (LPARAM)&search);
    return search.found;
}
inline void bringForward(HWND window) {
    if (IsIconic(window)) ShowWindow(window, SW_RESTORE);
    SetForegroundWindow(window);
}
} // namespace noticeapp
