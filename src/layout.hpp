#pragma once
#include <vector>
#include <algorithm>
#include <cmath>
#include <cwctype>
#include <string>
namespace layout {
struct Rect {
    int x, y, w, h;
};
struct Size {
    int w, h;
};
enum class Mode { Master, Grid, Columns, Monocle };
// `[windows] layoutRules=4:grid;7:columns`: from that many windows on a monitor the layout changes by itself (the base layout
// applies below the first number). The rule with the largest number that fits wins; unknown names and numbers are ignored.
struct Rule {
    int from;
    Mode mode;
};
inline std::vector<Rule> parseRules(const std::wstring& text) {
    std::vector<Rule> rules;
    size_t at = 0;
    while (at <= text.size()) {
        size_t end = text.find_first_of(L";,", at);
        if (end == std::wstring::npos) end = text.size();
        std::wstring item = text.substr(at, end - at);
        at = end + 1;
        size_t colon = item.find(L':');
        if (colon == std::wstring::npos) continue;
        auto trim = [](std::wstring s) {
            while (!s.empty() && iswspace(s.front())) s.erase(s.begin());
            while (!s.empty() && iswspace(s.back())) s.pop_back();
            std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return (wchar_t)towlower(c); });
            return s;
        };
        std::wstring number = trim(item.substr(0, colon)), name = trim(item.substr(colon + 1));
        if (number.empty() || number.size() > 2 || !std::all_of(number.begin(), number.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; })) continue;
        int from = std::stoi(number);
        if (from < 1) continue;
        Mode mode;
        if (name == L"master") mode = Mode::Master;
        else if (name == L"grid") mode = Mode::Grid;
        else if (name == L"columns") mode = Mode::Columns;
        else if (name == L"monocle") mode = Mode::Monocle;
        else continue;
        rules.push_back({from, mode});
    }
    std::sort(rules.begin(), rules.end(), [](const Rule& a, const Rule& b) { return a.from < b.from; });
    return rules;
}
inline Mode modeForCount(Mode base, const std::vector<Rule>& rules, int count) {
    Mode result = base;
    for (auto& rule : rules)
        if (count >= rule.from) result = rule.mode;
    return result;
}
inline const wchar_t* name(Mode mode) {
    switch (mode) {
        case Mode::Grid: return L"GRID";
        case Mode::Columns: return L"COLUMNS";
        case Mode::Monocle: return L"MONOCLE";
        default: return L"MASTER";
    }
}
// True when the dragged frame moved the border between the main column and the stack.
// The main window's border is its right edge; a stack window's border is its left edge.
// Carrying a window (onto another monitor, or across this one) moves both edges together and must not change the share.
// `slack` is how far the resting edge may drift, in pixels, and still count as a resize (frame jitter, scale).
inline bool splitEdgeMoved(long leftDelta, long rightDelta, bool mainWindow, long slack) {
    if (leftDelta < 0) leftDelta = -leftDelta;
    if (rightDelta < 0) rightDelta = -rightDelta;
    if (slack < 0) slack = 0;
    long moved = mainWindow ? rightDelta : leftDelta;
    long rested = mainWindow ? leftDelta : rightDelta;
    return moved > 2 && rested <= slack;
}
// `columnShares` / `rowShares` (per mille, grid and columns only): the user's own column widths and row heights; ignored when their count does not match.
inline std::vector<Rect> tile(Rect area, int count, int gap, int percent, Mode mode = Mode::Master, const std::vector<int>* columnShares = nullptr,
                              const std::vector<int>* rowShares = nullptr, int masterShare = 0) {
    std::vector<Rect> out;
    if (count < 1) return out;
    gap = std::clamp(gap, 0, std::max(0, std::min(area.w, area.h) / 8));
    area.x += gap;
    area.y += gap;
    area.w = std::max(1, area.w - 2 * gap);
    area.h = std::max(1, area.h - 2 * gap);
    if ((mode == Mode::Columns && count > area.w) ||
        (mode == Mode::Grid && ((int)std::ceil(std::sqrt((double)count)) > area.w ||
                               (count + (int)std::ceil(std::sqrt((double)count)) - 1) /
                                       (int)std::ceil(std::sqrt((double)count)) > area.h)) ||
        (mode == Mode::Master && (area.w < gap + 2 || count - 1 > area.h)))
        mode = Mode::Monocle;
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
        auto edgesOf = [](const std::vector<int>* shares, int n, int total) {
            std::vector<int> e(n + 1);
            int sum = 0;
            for (int k = 0; k < n; ++k) {
                e[k] = shares && (int)shares->size() == n ? (int)((long long)sum * total / 1000) : k * total / n;
                if (shares && (int)shares->size() == n) sum += (*shares)[k];
            }
            e[n] = total;
            return e;
        };
        auto columnEdges = edgesOf(columnShares, columns, width), rowEdges = edgesOf(rowShares, rows, height);
        for (int i = 0; i < count; ++i) {
            int col = i % columns, row = i / columns;
            int x = columnEdges[col], y = rowEdges[row];
            out.push_back({area.x + x + col * gx, area.y + y + row * gy, columnEdges[col + 1] - x, rowEdges[row + 1] - y});
        }
        return out;
    }
    int share = masterShare > 0 ? masterShare : percent * 100;
    int master = std::clamp((int)((long long)(area.w - gap) * share / 10000), 1, std::max(1, area.w - gap - 1));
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
inline std::vector<int> distribute(int extent, int gap, const std::vector<int>& minimums) {
    int available = extent - gap * ((int)minimums.size() - 1);
    for (auto minimum : minimums) available -= minimum;
    if (available < 0) return {};
    auto sizes = minimums;
    for (size_t index = 0; index < sizes.size(); ++index)
        sizes[index] += (int)((index + 1) * available / sizes.size() - index * available / sizes.size());
    return sizes;
}
inline std::vector<Rect> constrainedOne(Rect area, int gap, int percent, Mode mode, const std::vector<Size>& minimums,
                                        const std::vector<int>* columnShares = nullptr, const std::vector<int>* rowShares = nullptr,
                                        int masterShare = 0) {
    int count = (int)minimums.size();
    auto rects = tile(area, count, gap, percent, mode, columnShares, rowShares, masterShare);
    bool fits = true;
    for (int index = 0; index < count; ++index)
        fits = fits && rects[index].w >= minimums[index].w && rects[index].h >= minimums[index].h;
    if (fits || count < 2 || mode == Mode::Monocle) return rects;
    auto inner = tile(area, 1, gap, percent).front();
    gap = std::clamp(gap, 0, std::max(0, std::min(area.w, area.h) / 8));
    if (mode == Mode::Master) {
        int stackWidth = 1;
        std::vector<int> heights;
        for (int index = 1; index < count; ++index) {
            stackWidth = std::max(stackWidth, minimums[index].w);
            heights.push_back(minimums[index].h);
        }
        auto rows = distribute(inner.h, gap, heights);
        if (!rows.empty() && minimums.front().h <= inner.h &&
            minimums.front().w + gap + stackWidth <= inner.w) {
            int share = masterShare > 0 ? masterShare : percent * 100;
            int masterWidth = std::clamp((int)((long long)(inner.w - gap) * share / 10000), minimums.front().w,
                                         inner.w - gap - stackWidth);
            rects = {{inner.x, inner.y, masterWidth, inner.h}};
            int top = inner.y;
            for (auto height : rows) {
                rects.push_back({inner.x + masterWidth + gap, top, inner.w - masterWidth - gap, height});
                top += height + gap;
            }
            return rects;
        }
    } else {
        int columns = mode == Mode::Columns ? count : (int)std::ceil(std::sqrt((double)count));
        int rows = (count + columns - 1) / columns;
        std::vector<int> widths(columns, 1), heights(rows, 1);
        for (int index = 0; index < count; ++index) {
            widths[index % columns] = std::max(widths[index % columns], minimums[index].w);
            heights[index / columns] = std::max(heights[index / columns], minimums[index].h);
        }
        widths = distribute(inner.w, gap, widths);
        heights = distribute(inner.h, gap, heights);
        if (!widths.empty() && !heights.empty()) {
            int top = inner.y;
            for (int row = 0; row < rows; ++row) {
                int left = inner.x;
                for (int column = 0; column < columns && row * columns + column < count; ++column) {
                    rects[row * columns + column] = {left, top, widths[column], heights[row]};
                    left += widths[column] + gap;
                }
                top += heights[row] + gap;
            }
            return rects;
        }
    }
    return {};
}
inline std::vector<Rect> constrained(Rect area, int gap, int percent, Mode mode, const std::vector<Size>& minimums,
                                     const std::vector<int>* columnShares = nullptr, const std::vector<int>* rowShares = nullptr,
                                     int masterShare = 0) {
    int count = (int)minimums.size();
    // Before degrading into stacked Monocle on a tight monitor, try halving or dropping gaps so windows stay tiled.
    int tries[3] = {gap, gap / 2, 0};
    for (int i = 0; i < 3; ++i) {
        if (i > 0 && tries[i] == tries[i - 1]) continue;
        auto solved = constrainedOne(area, tries[i], percent, mode, minimums, columnShares, rowShares, masterShare);
        if (!solved.empty()) return solved;
    }
    return tile(area, count, gap, percent, Mode::Monocle);
}
} // namespace layout
