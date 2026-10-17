#pragma once
#include <vector>
#include <algorithm>
#include <cmath>
namespace layout {
struct Rect {
    int x, y, w, h;
};
enum class Mode { Master, Grid, Columns, Monocle };
inline const wchar_t* name(Mode mode) {
    switch (mode) {
        case Mode::Grid: return L"GRID";
        case Mode::Columns: return L"COLUMNS";
        case Mode::Monocle: return L"MONOCLE";
        default: return L"MASTER";
    }
}
inline std::vector<Rect> tile(Rect area, int count, int gap, int percent, Mode mode = Mode::Master) {
    std::vector<Rect> out;
    if (count < 1) return out;
    gap = std::clamp(gap, 0, std::max(0, std::min(area.w, area.h) / 8));
    area.x += gap;
    area.y += gap;
    area.w = std::max(1, area.w - 2 * gap);
    area.h = std::max(1, area.h - 2 * gap);
    if (count == 1) {
        out.push_back(area);
        return out;
    }
    if (mode == Mode::Monocle) {
        out.assign(count, area);
        return out;
    }
    if (mode == Mode::Grid || mode == Mode::Columns) {
        int columns = mode == Mode::Columns ? count : (int)std::ceil(std::sqrt((double)count));
        int rows = (count + columns - 1) / columns;
        int gx = columns > 1 ? std::min(gap, std::max(0, (area.w - columns) / (columns - 1))) : 0;
        int gy = rows > 1 ? std::min(gap, std::max(0, (area.h - rows) / (rows - 1))) : 0;
        int width = std::max(columns, area.w - gx * (columns - 1)), height = std::max(rows, area.h - gy * (rows - 1));
        for (int i = 0; i < count; ++i) {
            int col = i % columns, row = i / columns;
            int x = col * width / columns, y = row * height / rows;
            out.push_back({area.x + x + col * gx, area.y + y + row * gy, (col + 1) * width / columns - x,
                           (row + 1) * height / rows - y});
        }
        return out;
    }
    int master = std::clamp((area.w - gap) * percent / 100, 1, std::max(1, area.w - gap - 1));
    out.push_back({area.x, area.y, master, area.h});
    int n = count - 1, verticalGap = n > 1 ? std::min(gap, std::max(0, (area.h - n) / (n - 1))) : 0;
    int available = std::max(n, area.h - verticalGap * (n - 1));
    for (int i = 0; i < n; ++i) {
        int top = i * available / n, bottom = (i + 1) * available / n;
        out.push_back(
            {area.x + master + gap, area.y + top + i * verticalGap, std::max(1, area.w - master - gap), bottom - top});
    }
    return out;
}
} // namespace layout
