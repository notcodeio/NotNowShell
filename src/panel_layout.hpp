#pragma once
// Pure geometry of the floating panel bar, shared by drawing and hit testing
// and covered by unit tests. All values are physical pixels of the panel window.
#include <vector>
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
struct Metrics {
    int width = 0, height = 0, dpi = 96, margin = 8, spaces = 5, tasks = 0, tray = 0;
};
inline int scale(int value, int dpi) { return MulDiv(value, dpi, 96); }
// Distance from the monitor's right edge to the right edge of the embedded tray.
inline int trayInset(int margin, int dpi) { return scale(margin + 10 + 86 + 8, dpi); }
inline Layout compute(const Metrics& m) {
    Layout l;
    int margin = scale(m.margin, m.dpi);
    l.bar = {margin, margin, std::max(margin, m.width - margin), std::max(margin, m.height - margin)};
    int barHeight = l.bar.bottom - l.bar.top;
    int pill = std::min(scale(30, m.dpi), std::max(1, barHeight - 4));
    int pillTop = l.bar.top + (barHeight - pill) / 2;
    l.logo = {l.bar.left + scale(6, m.dpi), pillTop, l.bar.left + scale(6 + 108, m.dpi), pillTop + pill};
    int x = l.logo.right + scale(8, m.dpi);
    for (int i = 0; i < m.spaces; ++i) {
        l.spaces.push_back({x, pillTop, x + pill, pillTop + pill});
        x += pill + scale(4, m.dpi);
    }
    int right = l.bar.right - scale(10, m.dpi);
    l.clock = {right - scale(86, m.dpi), l.bar.top, right, l.bar.bottom};
    right = l.clock.left - scale(8, m.dpi) - (m.tray ? m.tray + scale(8, m.dpi) : 0);
    int modeHeight = std::min(scale(24, m.dpi), barHeight);
    int modeTop = l.bar.top + (barHeight - modeHeight) / 2;
    l.mode = {right - scale(64, m.dpi), modeTop, right, modeTop + modeHeight};
    int start = x + scale(12, m.dpi), end = l.mode.left - scale(12, m.dpi);
    int available = std::max(0, end - start);
    int cell = m.tasks ? std::min(scale(220, m.dpi), available / m.tasks) : 0;
    for (int i = 0; i < m.tasks; ++i) l.tasks.push_back({start + i * cell, pillTop, start + (i + 1) * cell, pillTop + pill});
    return l;
}
} // namespace panel
