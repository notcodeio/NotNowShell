#pragma once
// Pure geometry of the floating panel bar, shared by drawing and hit testing
// and covered by unit tests. All values are physical pixels of the panel window.
#include <vector>
#include <string>
#include <algorithm>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
namespace panel {
struct Layout {
    RECT bar{}, logo{}, mode{}, clock{};
    std::vector<RECT> spaces, tasks;
};
// `vertical` is a panel on the left or right edge: the same parts stacked in a column, `tray` is then the height
// of the embedded tray instead of its width.
struct Metrics {
    int width = 0, height = 0, dpi = 96, margin = 8, spaces = 5, tasks = 0, tray = 0;
    int cellPercent = 100; // `[appearance] density`: the size of the workspace and task cells along the bar (86 compact, 100 normal, 114 roomy)
    bool vertical = false;
};
enum class Edge { Top, Bottom, Left, Right };
inline bool isVertical(Edge e) { return e == Edge::Left || e == Edge::Right; }
// Value of `[appearance] panelPosition`; anything unknown means top.
inline Edge parseEdge(const std::wstring& text) {
    if (!_wcsicmp(text.c_str(), L"bottom")) return Edge::Bottom;
    if (!_wcsicmp(text.c_str(), L"left")) return Edge::Left;
    if (!_wcsicmp(text.c_str(), L"right")) return Edge::Right;
    return Edge::Top;
}
// The strip of `monitor` taken by a panel `thickness` pixels thick on `edge`.
inline RECT band(RECT monitor, int thickness, Edge edge) {
    RECT r = monitor;
    if (edge == Edge::Bottom)
        r.top = std::max(r.top, r.bottom - thickness);
    else if (edge == Edge::Left)
        r.right = std::min(r.right, r.left + thickness);
    else if (edge == Edge::Right)
        r.left = std::max(r.left, r.right - thickness);
    else
        r.bottom = std::min(r.bottom, r.top + thickness);
    return r;
}
// `area` without the panel band (what is left for tiled windows).
inline RECT without(RECT area, int thickness, Edge edge) {
    if (edge == Edge::Bottom)
        area.bottom -= thickness;
    else if (edge == Edge::Left)
        area.left += thickness;
    else if (edge == Edge::Right)
        area.right -= thickness;
    else
        area.top += thickness;
    return area;
}
inline int scale(int value, int dpi) { return MulDiv(value, dpi, 96); }
// Distance from the monitor's right edge to the right edge of the embedded tray.
// The panel modules (sound, network, ...) live inside the tray window, so the tray ends right before the clock.
inline int trayInset(int margin, int dpi) { return scale(margin + 10 + 86 + 8, dpi); }
// Vertical panel: the clock closes the column, the tray slot sits right above it.
inline int clockHeightVertical(int dpi) { return scale(40, dpi); }
// Distance from the panel window's end (bottom of the monitor) to the bottom of the embedded tray.
inline int trayInsetVertical(int margin, int dpi) {
    return scale(margin + 10 + 8, dpi) + clockHeightVertical(dpi);
}
inline Layout computeVertical(const Metrics& m) {
    Layout l;
    int margin = scale(m.margin, m.dpi), pad = scale(6, m.dpi), gap = scale(4, m.dpi), eight = scale(8, m.dpi);
    l.bar = {margin, margin, std::max(margin, m.width - margin), std::max(margin, m.height - margin)};
    int barWidth = l.bar.right - l.bar.left;
    int pill = std::min(scale(30, m.dpi), std::max(1, barWidth - 4));
    int pillLeft = l.bar.left + (barWidth - pill) / 2;
    auto cellAt = [&](int top, int height) { return RECT{pillLeft, top, pillLeft + pill, top + height}; };
    l.logo = cellAt(l.bar.top + pad, pill);
    int cellLength = std::max(1, pill * m.cellPercent / 100);
    int y = l.logo.bottom + eight;
    for (int i = 0; i < m.spaces; ++i) {
        l.spaces.push_back(cellAt(y, cellLength));
        y += cellLength + gap;
    }
    int bottom = l.bar.bottom - scale(10, m.dpi);
    l.clock = {l.bar.left, bottom - clockHeightVertical(m.dpi), l.bar.right, bottom};
    bottom = l.clock.top - eight - (m.tray ? m.tray + eight : 0);
    int modeHeight = std::min(scale(24, m.dpi), barWidth);
    l.mode = {l.bar.left + pad / 2, bottom - modeHeight, l.bar.right - pad / 2, bottom};
    int start = y + scale(12, m.dpi), end = l.mode.top - scale(12, m.dpi);
    int available = std::max(0, end - start);
    int cell = m.tasks ? std::min(cellLength + gap, available / m.tasks) : 0;
    // Task rows span the bar so the whole row is clickable; the icon is centred in it.
    for (int i = 0; i < m.tasks; ++i)
        l.tasks.push_back({l.bar.left, start + i * cell, l.bar.right, start + (i + 1) * cell});
    return l;
}
inline Layout compute(const Metrics& m) {
    if (m.vertical) return computeVertical(m);
    Layout l;
    int margin = scale(m.margin, m.dpi);
    l.bar = {margin, margin, std::max(margin, m.width - margin), std::max(margin, m.height - margin)};
    int barHeight = l.bar.bottom - l.bar.top;
    int pill = std::min(scale(30, m.dpi), std::max(1, barHeight - 4));
    int pillTop = l.bar.top + (barHeight - pill) / 2;
    l.logo = {l.bar.left + scale(6, m.dpi), pillTop, l.bar.left + scale(6 + 138, m.dpi), pillTop + pill};
    int cellWidth = std::max(1, pill * m.cellPercent / 100);
    int x = l.logo.right + scale(8, m.dpi);
    for (int i = 0; i < m.spaces; ++i) {
        l.spaces.push_back({x, pillTop, x + cellWidth, pillTop + pill});
        x += cellWidth + scale(4, m.dpi);
    }
    int right = l.bar.right - scale(10, m.dpi);
    l.clock = {right - scale(86, m.dpi), l.bar.top, right, l.bar.bottom};
    right = l.clock.left - scale(8, m.dpi) - (m.tray ? m.tray + scale(8, m.dpi) : 0);
    int modeHeight = std::min(scale(24, m.dpi), barHeight);
    int modeTop = l.bar.top + (barHeight - modeHeight) / 2;
    l.mode = {right - scale(64, m.dpi), modeTop, right, modeTop + modeHeight};
    int start = x + scale(12, m.dpi), end = l.mode.left - scale(12, m.dpi);
    int available = std::max(0, end - start);
    int cell = m.tasks ? std::min(cellWidth + scale(4, m.dpi), available / m.tasks) : 0;
    for (int i = 0; i < m.tasks; ++i) l.tasks.push_back({start + i * cell, pillTop, start + (i + 1) * cell, pillTop + pill});
    return l;
}
} // namespace panel
