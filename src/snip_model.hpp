#pragma once
// Pure part of the screenshot tool (ShellarchySnip.exe, Win+Shift+S): the selection rectangle (dragging, handles, moving,
// the place of the toolbar), the arrow head, the mosaic that hides a part of the picture, the file name. No window, no
// capture: unit-tested in tests/unit.cpp. Pixels are 32-bit BGRA, row after row from the top.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <string>
#include <vector>

namespace snip {
inline int width(const RECT& r) { return r.right - r.left; }
inline int height(const RECT& r) { return r.bottom - r.top; }
inline RECT normalized(POINT a, POINT b) { return RECT{std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y)}; }
inline RECT clampTo(RECT r, const RECT& bounds) {
    r.left = std::clamp(r.left, bounds.left, bounds.right);
    r.right = std::clamp(r.right, bounds.left, bounds.right);
    r.top = std::clamp(r.top, bounds.top, bounds.bottom);
    r.bottom = std::clamp(r.bottom, bounds.top, bounds.bottom);
    return r;
}
// What the pointer is over: a corner or an edge handle of the selection, its inside, or nothing.
enum class Handle { None, Inside, TopLeft, Top, TopRight, Right, BottomRight, Bottom, BottomLeft, Left };
inline Handle hit(const RECT& s, POINT p, int grab) {
    bool nearL = std::abs(p.x - s.left) <= grab, nearR = std::abs(p.x - s.right) <= grab, nearT = std::abs(p.y - s.top) <= grab,
         nearB = std::abs(p.y - s.bottom) <= grab;
    bool inX = p.x >= s.left - grab && p.x <= s.right + grab, inY = p.y >= s.top - grab && p.y <= s.bottom + grab;
    if (nearL && nearT) return Handle::TopLeft;
    if (nearR && nearT) return Handle::TopRight;
    if (nearR && nearB) return Handle::BottomRight;
    if (nearL && nearB) return Handle::BottomLeft;
    if (nearT && inX) return Handle::Top;
    if (nearB && inX) return Handle::Bottom;
    if (nearL && inY) return Handle::Left;
    if (nearR && inY) return Handle::Right;
    if (p.x > s.left && p.x < s.right && p.y > s.top && p.y < s.bottom) return Handle::Inside;
    return Handle::None;
}
// The selection `start` after `handle` was dragged to `p` (corners and edges), kept inside `bounds` and at least `minimum` wide and tall.
inline RECT resize(RECT s, Handle handle, POINT p, const RECT& bounds, int minimum = 8) {
    p.x = std::clamp((int)p.x, (int)bounds.left, (int)bounds.right);
    p.y = std::clamp((int)p.y, (int)bounds.top, (int)bounds.bottom);
    bool l = handle == Handle::Left || handle == Handle::TopLeft || handle == Handle::BottomLeft;
    bool r = handle == Handle::Right || handle == Handle::TopRight || handle == Handle::BottomRight;
    bool t = handle == Handle::Top || handle == Handle::TopLeft || handle == Handle::TopRight;
    bool b = handle == Handle::Bottom || handle == Handle::BottomLeft || handle == Handle::BottomRight;
    if (l) s.left = std::min((int)p.x, (int)s.right - minimum);
    if (r) s.right = std::max((int)p.x, (int)s.left + minimum);
    if (t) s.top = std::min((int)p.y, (int)s.bottom - minimum);
    if (b) s.bottom = std::max((int)p.y, (int)s.top + minimum);
    return s;
}
// The selection moved by (dx, dy) and held inside `bounds` without changing its size.
inline RECT moved(RECT s, int dx, int dy, const RECT& bounds) {
    int w = width(s), h = height(s);
    int left = std::clamp((int)(s.left + dx), (int)bounds.left, std::max((int)bounds.left, (int)bounds.right - w));
    int top = std::clamp((int)(s.top + dy), (int)bounds.top, std::max((int)bounds.top, (int)bounds.bottom - h));
    return RECT{left, top, left + w, top + h};
}
// Where the toolbar of `size` stands: under the selection, else above it, else inside its lower edge; always on the screen.
inline POINT toolbarAt(const RECT& s, SIZE size, const RECT& bounds, int gap) {
    int x = std::clamp((int)s.right - (int)size.cx, (int)bounds.left + gap, std::max((int)bounds.left + gap, (int)bounds.right - (int)size.cx - gap));
    int below = s.bottom + gap, above = s.top - gap - (int)size.cy;
    int y;
    if (below + size.cy <= bounds.bottom - gap) y = below;
    else if (above >= bounds.top + gap) y = above;
    else y = (int)s.bottom - gap - (int)size.cy;
    y = std::clamp(y, (int)bounds.top + gap, std::max((int)bounds.top + gap, (int)bounds.bottom - (int)size.cy - gap));
    return POINT{x, y};
}
// The two barbs of an arrow that runs from `from` to `to`, `length` long, spread by about 28 degrees on either side.
inline void arrowHead(POINT from, POINT to, double length, POINT barbs[2]) {
    double dx = (double)(from.x - to.x), dy = (double)(from.y - to.y), len = std::sqrt(dx * dx + dy * dy);
    if (len < 1e-6) {
        barbs[0] = barbs[1] = to;
        return;
    }
    dx /= len;
    dy /= len;
    const double c = 0.8829, s = 0.4695; // cos / sin of 28 degrees
    barbs[0] = POINT{(LONG)std::lround(to.x + length * (dx * c - dy * s)), (LONG)std::lround(to.y + length * (dx * s + dy * c))};
    barbs[1] = POINT{(LONG)std::lround(to.x + length * (dx * c + dy * s)), (LONG)std::lround(to.y + length * (-dx * s + dy * c))};
}
// A mosaic over `region` of a `w` x `h` picture: every `block` x `block` square takes its average colour, so what was there
// cannot be read any more.
inline void pixelate(std::vector<uint32_t>& pixels, int w, int h, RECT region, int block) {
    region = clampTo(region, RECT{0, 0, w, h});
    block = std::max(2, block);
    for (int by = region.top; by < region.bottom; by += block)
        for (int bx = region.left; bx < region.right; bx += block) {
            int x1 = std::min(bx + block, (int)region.right), y1 = std::min(by + block, (int)region.bottom);
            uint64_t sum[3] = {0, 0, 0};
            int count = 0;
            for (int y = by; y < y1; ++y)
                for (int x = bx; x < x1; ++x) {
                    uint32_t p = pixels[(size_t)y * w + x];
                    sum[0] += p & 0xFF;
                    sum[1] += (p >> 8) & 0xFF;
                    sum[2] += (p >> 16) & 0xFF;
                    ++count;
                }
            if (!count) continue;
            uint32_t avg = 0xFF000000u | (uint32_t)(sum[2] / count) << 16 | (uint32_t)(sum[1] / count) << 8 | (uint32_t)(sum[0] / count);
            for (int y = by; y < y1; ++y)
                for (int x = bx; x < x1; ++x) pixels[(size_t)y * w + x] = avg;
        }
}
// The pixels of `region` copied out of a `w`-wide picture.
inline std::vector<uint32_t> crop(const std::vector<uint32_t>& pixels, int w, int h, RECT region) {
    region = clampTo(region, RECT{0, 0, w, h});
    std::vector<uint32_t> out((size_t)std::max(0, width(region)) * std::max(0, height(region)));
    for (int y = region.top; y < region.bottom; ++y)
        std::copy_n(pixels.begin() + (size_t)y * w + region.left, width(region), out.begin() + (size_t)(y - region.top) * width(region));
    return out;
}
// "Shellarchy-2026-10-22-193005.png"
inline std::wstring fileName(int year, int month, int day, int hour, int minute, int second) {
    wchar_t text[64];
    swprintf(text, 64, L"Shellarchy-%04d-%02d-%02d-%02d%02d%02d.png", year, month, day, hour, minute, second);
    return text;
}
} // namespace snip
