#pragma once
// The colours of the active-window frame (ui_tiling_frame.hpp), pure arithmetic for the unit tests.
//   [windows] borderColor=RRGGBB   empty = the accent of the theme
//   [windows] borderColor2=RRGGBB  empty = one colour; set = a gradient from borderColor to borderColor2
//   [windows] borderAngle=0..359   direction of the gradient: 0 left to right, 90 top to bottom, 45 top-left to bottom-right
// A gradient is a linear function of the position, so painting two triangles whose corners carry the colour of the
// gradient at that corner (GdiGradientFill) reproduces it exactly, at any angle, with no per-pixel work of our own.
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <string>

namespace framestyle {
// "RRGGBB" -> colour; false for anything else (empty included).
inline bool parse(const std::wstring& text, COLORREF& out) {
    if (text.size() != 6) return false;
    unsigned long value = 0;
    for (auto c : text) {
        int digit = c >= L'0' && c <= L'9' ? c - L'0' : c >= L'a' && c <= L'f' ? c - L'a' + 10 : c >= L'A' && c <= L'F' ? c - L'A' + 10 : -1;
        if (digit < 0) return false;
        value = value * 16 + (unsigned long)digit;
    }
    out = RGB((value >> 16) & 255, (value >> 8) & 255, value & 255);
    return true;
}
inline COLORREF mix(COLORREF a, COLORREF b, double t) {
    t = std::clamp(t, 0.0, 1.0);
    auto channel = [&](int x, int y) { return (BYTE)std::lround(x + (y - x) * t); };
    return RGB(channel(GetRValue(a), GetRValue(b)), channel(GetGValue(a), GetGValue(b)), channel(GetBValue(a), GetBValue(b)));
}
// How far along the gradient (0 = first colour, 1 = second) the point (x, y) of a width x height box lies.
inline double along(int width, int height, int angle, double x, double y) {
    double radians = (angle % 360) * 3.14159265358979323846 / 180.0;
    double dx = std::cos(radians), dy = std::sin(radians);
    double half = (std::fabs(width * dx) + std::fabs(height * dy)) / 2.0; // the corners reach exactly -half and +half
    if (half <= 0) return 0;
    double t = ((x - width / 2.0) * dx + (y - height / 2.0) * dy) / half;
    return std::clamp((t + 1) / 2, 0.0, 1.0);
}
// The colours at the four corners: top-left, top-right, bottom-right, bottom-left.
inline void corners(int width, int height, int angle, COLORREF first, COLORREF second, COLORREF (&out)[4]) {
    const double xs[4] = {0, (double)width, (double)width, 0}, ys[4] = {0, 0, (double)height, (double)height};
    for (int i = 0; i < 4; ++i) out[i] = mix(first, second, along(width, height, angle, xs[i], ys[i]));
}
// Paints `bounds` with the gradient (two triangles); a plain fill when GdiGradientFill is missing.
inline void paint(HDC context, const RECT& bounds, int angle, COLORREF first, COLORREF second) {
    using Fill = BOOL(WINAPI*)(HDC, PTRIVERTEX, ULONG, PVOID, ULONG, ULONG);
    static Fill fill = (Fill)(void*)GetProcAddress(GetModuleHandleW(L"gdi32.dll"), "GdiGradientFill");
    int width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
    COLORREF colour[4];
    corners(width, height, angle, first, second, colour);
    if (!fill || first == second) {
        auto brush = CreateSolidBrush(first);
        FillRect(context, &bounds, brush);
        DeleteObject(brush);
        return;
    }
    const LONG xs[4] = {bounds.left, bounds.right, bounds.right, bounds.left}, ys[4] = {bounds.top, bounds.top, bounds.bottom, bounds.bottom};
    TRIVERTEX vertex[4]{};
    for (int i = 0; i < 4; ++i) {
        vertex[i].x = xs[i];
        vertex[i].y = ys[i];
        vertex[i].Red = (COLOR16)(GetRValue(colour[i]) << 8);
        vertex[i].Green = (COLOR16)(GetGValue(colour[i]) << 8);
        vertex[i].Blue = (COLOR16)(GetBValue(colour[i]) << 8);
    }
    GRADIENT_TRIANGLE triangles[2] = {{0, 1, 2}, {0, 2, 3}};
    fill(context, vertex, 4, triangles, 2, GRADIENT_FILL_TRIANGLE);
}
} // namespace framestyle
