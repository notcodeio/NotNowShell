#pragma once
// One place for the shell's icon glyphs (docs/DESIGN-SYSTEM.md, section 8): Segoe Fluent Icons code points, the font
// choice (Segoe Fluent Icons -> Segoe MDL2 Assets -> a plain text fallback) and drawing a glyph centred in a cell.
#include "ui_kit.hpp"

namespace ui::icons {
// Code points (the same in Segoe Fluent Icons and Segoe MDL2 Assets).
constexpr wchar_t Settings = 0xE713, Close = 0xE711, Back = 0xE72B, ChevronDown = 0xE70D, Check = 0xE73E, More = 0xE712,
                  Minimize = 0xE921, CloseWindow = 0xE8BB, ChevronUp = 0xE70E, Up = 0xE74A, Down = 0xE74B, Rename = 0xE8AC,
                  Undo = 0xE7A7, Microphone = 0xE720, Search = 0xE721;
// The installed icon family, found once per process: Fluent, else MDL2, else null (callers then draw `fallback`).
inline const wchar_t* family(IDWriteFactory* write) {
    static int known = -1;
    static const wchar_t* chosen = nullptr;
    if (known < 0) {
        known = 0;
        IDWriteFontCollection* fonts = nullptr;
        if (write && SUCCEEDED(write->GetSystemFontCollection(&fonts, FALSE))) {
            for (const wchar_t* name : {L"Segoe Fluent Icons", L"Segoe MDL2 Assets"}) {
                UINT32 index = 0;
                BOOL found = FALSE;
                if (SUCCEEDED(fonts->FindFamilyName(name, &index, &found)) && found) {
                    chosen = name;
                    break;
                }
            }
            fonts->Release();
        }
        known = 1;
    }
    return chosen;
}
// Draws `glyph` centred in `cell` (a 16 or 20 DIP cell scaled by the window), in `ink`. Without an icon font the plain
// `fallback` text is drawn instead, so the control never ends up blank.
inline void draw(const Canvas& c, wchar_t glyph, const D2D1_RECT_F& cell, D2D1_COLOR_F ink, const wchar_t* fallback = L"",
                 float size = 16.f) {
    RECT box{(LONG)lroundf(cell.left), (LONG)lroundf(cell.top), (LONG)lroundf(cell.right), (LONG)lroundf(cell.bottom)};
    if (const wchar_t* face = family(c.write))
        render::text(c.rt, c.write, std::wstring(1, glyph), box, face, size * c.st.s, DWRITE_FONT_WEIGHT_NORMAL, ink,
                     DWRITE_TEXT_ALIGNMENT_CENTER);
    else if (*fallback)
        c.text(fallback, box, size * c.st.s, DWRITE_FONT_WEIGHT_NORMAL, ink, DWRITE_TEXT_ALIGNMENT_CENTER);
}
// Empty list (design system, section 9): a 24 DIP icon over one line of 72 % text, centred in `box`.
inline void emptyState(const Canvas& c, const RECT& box, wchar_t glyph, const std::wstring& text, float visibility = 1.f) {
    float s = c.st.s, mid = (box.left + box.right) / 2.f, top = (float)box.top + std::max(0.f, ((float)(box.bottom - box.top) - 48.f * s) / 2.f);
    draw(c, glyph, D2D1::RectF(mid - 16 * s, top, mid + 16 * s, top + 28 * s), c.fg(.72f * visibility), L"", 24.f);
    RECT line{box.left, (LONG)(top + 30 * s), box.right, (LONG)(top + 52 * s)};
    c.text(text, line, font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(alpha::TextDim * visibility), DWRITE_TEXT_ALIGNMENT_CENTER);
}
}
