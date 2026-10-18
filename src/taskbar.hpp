#pragma once
// Explorer's own taskbar, for the mode where AetherUI runs next to Explorer: the taskbar is switched to
// auto-hide (the Windows "Automatically hide the taskbar" setting, ABM_SETSTATE) while AetherUI's panel is up, and
// the original state is restored on exit and by the recovery watcher after a crash.
#include "common.hpp"
#include "hot_swap.hpp"
#include <vector>
namespace taskbar {
inline HWND explorerWindow() {
    HWND window = nullptr;
    if (auto process = hotSwap::explorerShell(&window)) CloseHandle(process);
    return window;
}
// ABS_AUTOHIDE / ABS_ALWAYSONTOP flags of Explorer's taskbar, or -1 when Explorer has none.
inline int state() {
    auto window = explorerWindow();
    if (!window) return -1;
    APPBARDATA data{sizeof(data)};
    data.hWnd = window;
    return (int)SHAppBarMessage(ABM_GETSTATE, &data);
}
inline bool set(int flags) {
    auto window = explorerWindow();
    if (!window || flags < 0) return false;
    APPBARDATA data{sizeof(data)};
    data.hWnd = window;
    data.lParam = flags;
    SHAppBarMessage(ABM_SETSTATE, &data);
    return true;
}
// Explorer's taskbar windows (the primary and one per extra monitor); AetherUI's own tray window has the same
// class in takeover/shell mode but belongs to another process and is skipped.
inline std::vector<HWND> windows() {
    struct Search {
        std::vector<HWND> list;
    } search;
    EnumWindows(
        [](HWND window, LPARAM value) -> BOOL {
            wchar_t cls[64]{};
            GetClassNameW(window, cls, 64);
            if (wcscmp(cls, L"Shell_TrayWnd") && wcscmp(cls, L"Shell_SecondaryTrayWnd")) return TRUE;
            if (auto process = hotSwap::explorerForWindow(window)) {
                CloseHandle(process);
                ((Search*)value)->list.push_back(window);
            }
            return TRUE;
        },
        (LPARAM)&search);
    return search.list;
}
// Removes the taskbar from the screen: hidden and sunk below everything, so a window of AetherUI with the same
// class is the one applications find. Explorer shows it again now and then; callers repeat this on a timer.
// Explorer owns these windows: every call here is asynchronous and skipped while Explorer does not answer, because a
// synchronous ShowWindow/SetWindowPos would block the shared UI thread (and the keyboard hook) until Explorer pumps again.
inline bool atBottom(HWND window) {
    return GetWindow(window, GW_HWNDNEXT) == nullptr;
}
inline void conceal() {
    for (auto window : windows()) {
        if (IsHungAppWindow(window)) continue;
        if (IsWindowVisible(window)) ShowWindowAsync(window, SW_HIDE);
        if (!atBottom(window))
            SetWindowPos(window, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
    }
}
inline void reveal() {
    for (auto window : windows()) {
        if (IsHungAppWindow(window)) continue;
        SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
        ShowWindowAsync(window, SW_SHOWNA);
    }
}
inline bool hidden(int flags) {
    return flags >= 0 && (flags & ABS_AUTOHIDE) != 0;
}
} // namespace taskbar
