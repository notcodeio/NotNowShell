#pragma once
// Pure parts of the scratchpad (a floating window that one key shows and hides): where it opens and how its command line
// is read. The windows module owns the window itself (windows.cpp).
#include <algorithm>
#include <cmath>
#include <cwctype>
#include <functional>
#include <string>
namespace scratchpad {
inline constexpr int Count = 3;
struct Box {
    long x = 0, y = 0, w = 0, h = 0;
    bool operator==(const Box& other) const { return x == other.x && y == other.y && w == other.w && h == other.h; }
};
// Position and size as parts of a work area, so a window the user moved comes back at the same place on another monitor.
struct Fraction {
    double x = 0, y = 0, w = 0, h = 0;
};
inline int percent(int value, int fallback) { return value >= 10 && value <= 100 ? value : fallback; }
// `widthPercent` x `heightPercent` of the work area, centred.
inline Box centered(const Box& area, int widthPercent, int heightPercent) {
    Box box;
    box.w = std::max(1L, (long)std::lround(area.w * percent(widthPercent, 70) / 100.0));
    box.h = std::max(1L, (long)std::lround(area.h * percent(heightPercent, 60) / 100.0));
    box.x = area.x + (area.w - box.w) / 2;
    box.y = area.y + (area.h - box.h) / 2;
    return box;
}
inline Fraction toFraction(const Box& area, const Box& box) {
    if (area.w <= 0 || area.h <= 0) return {};
    return {(double)(box.x - area.x) / area.w, (double)(box.y - area.y) / area.h, (double)box.w / area.w, (double)box.h / area.h};
}
// Always inside the area, never smaller than a tenth of it (a window dragged almost out of sight must stay reachable).
inline Box fromFraction(const Box& area, const Fraction& part) {
    Box box;
    box.w = std::clamp((long)std::lround(part.w * area.w), std::max(1L, area.w / 10), std::max(1L, area.w));
    box.h = std::clamp((long)std::lround(part.h * area.h), std::max(1L, area.h / 10), std::max(1L, area.h));
    box.x = std::clamp(area.x + (long)std::lround(part.x * area.w), area.x, area.x + std::max(0L, area.w - box.w));
    box.y = std::clamp(area.y + (long)std::lround(part.y * area.h), area.y, area.y + std::max(0L, area.h - box.h));
    return box;
}
inline bool usable(const Fraction& part) { return part.w >= 0.1 && part.h >= 0.1 && std::isfinite(part.x) && std::isfinite(part.y); }
// `"C:\Program Files\wt.exe" -d C:\work`, `wt.exe -w _quake` or a bare path with spaces: the file part and the arguments.
// `exists` (optional) lets an unquoted path with spaces be found: the longest prefix that names a file wins.
inline bool split(const std::wstring& command, std::wstring& file, std::wstring& arguments,
                  const std::function<bool(const std::wstring&)>& exists = nullptr) {
    auto trim = [](std::wstring text) {
        while (!text.empty() && iswspace(text.front())) text.erase(text.begin());
        while (!text.empty() && iswspace(text.back())) text.pop_back();
        return text;
    };
    auto text = trim(command);
    file.clear();
    arguments.clear();
    if (text.empty()) return false;
    if (text.front() == L'"') {
        auto close = text.find(L'"', 1);
        if (close == std::wstring::npos || close == 1) return false;
        file = text.substr(1, close - 1);
        arguments = trim(text.substr(close + 1));
        return true;
    }
    if (exists) {
        for (auto space = text.size();;) {
            auto candidate = text.substr(0, space);
            if (exists(candidate)) {
                file = candidate;
                arguments = trim(text.substr(space));
                return true;
            }
            space = text.find_last_of(L' ', space - 1);
            if (space == std::wstring::npos || space == 0) break;
        }
    }
    auto space = text.find_first_of(L" \t");
    file = text.substr(0, space);
    arguments = space == std::wstring::npos ? L"" : trim(text.substr(space));
    return true;
}
} // namespace scratchpad
