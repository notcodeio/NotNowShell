#pragma once
#include "common.hpp"
namespace hotSwap {
inline HANDLE explorerForWindow(HWND window) {
    DWORD pid = 0, session = 0, ownSession = 0;
    GetWindowThreadProcessId(window, &pid);
    if (!ProcessIdToSessionId(pid, &session) || !ProcessIdToSessionId(GetCurrentProcessId(), &ownSession) ||
        session != ownSession)
        return nullptr;
    auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE | PROCESS_TERMINATE, FALSE, pid);
    if (!process) return nullptr;
    wchar_t image[32768]{}, windows[32768]{};
    DWORD size = 32768;
    GetWindowsDirectoryW(windows, 32768);
    if (!QueryFullProcessImageNameW(process, 0, image, &size) ||
        _wcsicmp(image, (std::wstring(windows) + L"\\explorer.exe").c_str())) {
        CloseHandle(process);
        return nullptr;
    }
    return process;
}
inline HANDLE explorerShell(HWND* matched = nullptr, bool visibleOnly = false) {
    struct Search {
        HANDLE result;
        HWND window;
        bool visibleOnly;
    } search{nullptr, nullptr, visibleOnly};
    EnumWindows(
        [](HWND window, LPARAM value) -> BOOL {
            auto search = (Search*)value;
            if (search->visibleOnly && !IsWindowVisible(window)) return TRUE;
            wchar_t cls[64]{};
            GetClassNameW(window, cls, 64);
            if (wcscmp(cls, L"Shell_TrayWnd")) return TRUE;
            auto process = explorerForWindow(window);
            if (!process) return TRUE;
            search->result = process;
            search->window = window;
            return FALSE;
        },
        (LPARAM)&search);
    if (matched) *matched = search.window;
    return search.result;
}
} // namespace hotSwap
