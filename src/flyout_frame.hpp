#pragma once
// Where a flyout process (network/power, sound mixer, quick settings and notification centre) stands and how it moves.
// Opened from a panel button it hangs under (or above) that button, centred on it and kept on the screen; beside a
// left/right panel it opens next to the bar, level with the button, and stays inside the work area for its height.
// Without an anchor it stands in the corner of the work area under the cursor. It fades in while sliding from the panel
// edge (motion::popupOffset) and leaves the same way. The calendar is the exception: grow() takes it from the clock
// rectangle to the resting frame (and back) instead of that 8 px slide. place(), frame() and grow() are pure
// (unit-tested); placeNow() and Shown::apply() talk to Windows.
#include "common.hpp"
#include "motion.hpp"
namespace flyouts {
struct Placement {
    bool anchoredTop = true;           // the panel is at the top: the card hangs down from y
    bool side = false, sideLeft = false; // beside a left/right panel
    int x = 0, y = 0;                  // left edge; the top (anchoredTop) or the bottom edge of the card at rest
    int sideTop = 0, workTop = 0, workBottom = 0;
};
// `edge`: [appearance] panelPosition. `cursorWork`: work area of the monitor under the cursor (used without an anchor);
// `monitor`/`work`: the monitor and work area of the anchor.
inline Placement place(const std::wstring& edge, const RECT& cursorWork, bool anchored, POINT anchor, const RECT& monitor,
                       const RECT& work, int width, int dpi) {
    auto px = [dpi](int n) { return MulDiv(n, dpi, 96); };
    Placement p;
    int margin = px(12);
    bool leftPanel = !_wcsicmp(edge.c_str(), L"left"), rightPanel = !_wcsicmp(edge.c_str(), L"right");
    p.anchoredTop = !_wcsicmp(edge.c_str(), L"top");
    p.x = cursorWork.right - width - margin;
    p.y = p.anchoredTop ? cursorWork.top + margin : cursorWork.bottom - margin;
    if (!anchored) return p;
    p.x = std::clamp((int)anchor.x - width / 2, (int)monitor.left + margin, (int)monitor.right - width - margin);
    p.y = p.anchoredTop ? (int)anchor.y + px(6) : (int)anchor.y - px(6);
    if (leftPanel || rightPanel) { // the anchor is the bar's inner edge: open next to it
        p.x = leftPanel ? (int)anchor.x + px(6) : (int)anchor.x - width - px(6);
        p.x = std::clamp(p.x, (int)monitor.left + margin, (int)monitor.right - width - margin);
        p.y = monitor.bottom - margin;
        p.side = true;
        p.sideLeft = leftPanel;
        p.sideTop = (int)anchor.y - px(28);
        p.workTop = work.top;
        p.workBottom = work.bottom;
    }
    return p;
}
// The window rectangle at `visible` (0..1) for a card `height` tall. Beside a side panel the card keeps `reserve`
// pixels (its final height) inside the work area, so it does not jump while it grows.
inline RECT frame(const Placement& p, float visible, int width, int height, int reserve, int dpi) {
    auto px = [dpi](int n) { return MulDiv(n, dpi, 96); };
    int slide = (int)lroundf(motion::popupOffset(visible, px(100) / 100.f)) * (p.anchoredTop ? -1 : 1);
    int y = (p.anchoredTop ? p.y : p.y - height) + slide;
    int x = p.x;
    if (p.side) {
        y = std::clamp(p.sideTop, p.workTop + px(12), std::max(p.workTop + px(12), p.workBottom - px(12) - reserve));
        x = p.x + (p.sideLeft ? -slide : slide);
    }
    return {x, y, x + width, y + height};
}
// Rectangle at `visible` 0..1 between `from` (the clock) and `to` (the card at rest). 0 is the clock, 1 is `to` exactly.
inline RECT grow(const RECT& from, const RECT& to, float visible) {
    float t = std::clamp(visible, 0.f, 1.f);
    auto edge = [t](LONG a, LONG b) { return (LONG)lroundf((float)a + (float)(b - a) * t); };
    RECT r{edge(from.left, to.left), edge(from.top, to.top), edge(from.right, to.right), edge(from.bottom, to.bottom)};
    if (r.right <= r.left) r.right = r.left + 1;
    if (r.bottom <= r.top) r.bottom = r.top + 1;
    return r;
}
inline Placement placeNow(const wchar_t* config, bool anchored, POINT anchor, int width, int dpi) {
    POINT cursor{};
    GetCursorPos(&cursor);
    MONITORINFO under{sizeof(under)}, at{sizeof(at)};
    GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY), &under);
    if (anchored) GetMonitorInfoW(MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST), &at);
    return place(ini(config, L"appearance", L"panelPosition", L"top"), under.rcWork, anchored, anchor, at.rcMonitor, at.rcWork,
                 width, dpi);
}
// What was last given to Windows, so an unchanged frame costs nothing.
struct Shown {
    int x = INT_MIN, y = INT_MIN, w = -1, h = -1, alpha = -1;
    // `layered`: the window fades with SetLayeredWindowAttributes.
    void apply(HWND window, const RECT& r, float visible, bool layered) {
        int width = r.right - r.left, height = r.bottom - r.top;
        if (r.left != x || r.top != y || width != w || height != h) {
            SetWindowPos(window, nullptr, r.left, r.top, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
            x = r.left;
            y = r.top;
            w = width;
            h = height;
        }
        int a = (int)lroundf(std::clamp(visible, 0.f, 1.f) * 255.f);
        if (a != alpha) {
            if (layered) SetLayeredWindowAttributes(window, 0, (BYTE)a, LWA_ALPHA);
            alpha = a;
        }
    }
};
} // namespace flyouts
