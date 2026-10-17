#pragma once
// Explorer's own taskbar, for the mode where AetherUI runs next to Explorer: the taskbar is switched to
// auto-hide (the Windows "Automatically hide the taskbar" setting, ABM_SETSTATE) while AetherUI's panel is up, and
// the original state is restored on exit and by the recovery watcher after a crash.
#include "common.hpp"
#include "hot_swap.hpp"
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
inline bool hidden(int flags) {
    return flags >= 0 && (flags & ABS_AUTOHIDE) != 0;
}
} // namespace taskbar
