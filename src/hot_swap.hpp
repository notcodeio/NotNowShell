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
// FindWindowEx, not EnumWindows: on a clean Windows 11 24H2 (26100, Windows Sandbox 7.11.2026) EnumWindows does not list
// Explorer's Shell_TrayWnd at all, so the taskbar was never found and never hidden. FindWindowEx walks the same z-order.
inline HANDLE explorerShell(HWND* matched = nullptr, bool visibleOnly = false) {
    for (HWND window = nullptr; (window = FindWindowExW(nullptr, window, L"Shell_TrayWnd", nullptr)) != nullptr;) {
        if (visibleOnly && !IsWindowVisible(window)) continue;
        if (auto process = explorerForWindow(window)) {
            if (matched) *matched = window;
            return process;
        }
    }
    if (matched) *matched = nullptr;
    return nullptr;
}
} // namespace hotSwap
