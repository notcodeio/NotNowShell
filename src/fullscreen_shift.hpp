#pragma once
// A borderless fullscreen window (a game such as Dota 2) that Windows brings back from minimized lands one panel band away
// from the corner of its monitor: Windows keeps the restore position in work-area coordinates, and a panel on the top or
// left edge moves the work area. Seen live 22.10.2026: Dota restored at 0,32 instead of 0,0 under a 32 px top panel. The
// window then no longer covers the monitor, is no longer taken for a game (the panel stays over it, the core does not
// sleep) and loses its bottom edge off the screen. The core moves such a window back (main.cpp, `reseatShiftedFullscreen`).
// Pure geometry, unit-tested in tests/fullscreen_shift_tests.hpp.
#include <windows.h>
namespace fullshift {
// True when `window` is exactly as large as `monitor` and sits exactly at the corner of `work` (the work area of that
// monitor) while that corner is not the monitor's own; `dx`/`dy` is then the move that puts it back over the monitor.
inline bool offset(const RECT& window, const RECT& monitor, const RECT& work, int& dx, int& dy) {
    long bandX = work.left - monitor.left, bandY = work.top - monitor.top;
    if (!bandX && !bandY) return false;
    if (window.right - window.left != monitor.right - monitor.left || window.bottom - window.top != monitor.bottom - monitor.top)
        return false;
    if (window.left - monitor.left != bandX || window.top - monitor.top != bandY) return false;
    dx = (int)-bandX;
    dy = (int)-bandY;
    return true;
}
} // namespace fullshift
