#pragma once
// The picture of a page: a small drawn desktop for each section (neutral stand-ins until real clips are recorded).
// Everything is drawn from the theme's colours, in a 480 x 144 dp scene centred in the card.
#include "onboarding_look.hpp"

namespace onboarding::art {
struct Scene {
    const ui::Canvas& c;
    float ox, oy, k; // scene origin in px, px per dp
    COLORREF tint(int percent) const { return ui::blend(c.st.bg, c.st.fg, percent); }
    D2D1_RECT_F r(float x, float y, float w, float h) const {
        return D2D1::RectF(ox + x * k, oy + y * k, ox + (x + w) * k, oy + (y + h) * k);
    }
    RECT px(float x, float y, float w, float h) const {
        auto f = r(x, y, w, h);
        return RECT{(LONG)f.left, (LONG)f.top, (LONG)f.right, (LONG)f.bottom};
    }
    void box(float x, float y, float w, float h, float rad, COLORREF fill, float alpha = 1.f) const {
        c.fill(r(x, y, w, h), rad, render::color(fill, alpha));
    }
    void outline(float x, float y, float w, float h, float rad, D2D1_COLOR_F color, float width = 1.f) const {
        c.stroke(r(x, y, w, h), rad, color, width);
    }
    void accentBox(float x, float y, float w, float h, float rad, float alpha) const {
        c.fill(r(x, y, w, h), rad, c.accent(alpha));
    }
    // A window: a title strip and a few lines of "content"; `hot` is the place NotNow Shell points at.
    void window(float x, float y, float w, float h, bool hot = false, int lines = 3) const {
        if (hot) {
            accentBox(x, y, w, h, 6, .16f);
            outline(x, y, w, h, 6, c.accent(.95f), 1.5f);
        } else {
            box(x, y, w, h, 6, tint(12));
            outline(x, y, w, h, 6, c.fg(ui::alpha::Border));
        }
        box(x + 7, y + 6, std::min(46.f, w * .3f), 3.5f, 1.75f, hot ? c.st.accent : tint(38));
        for (int i = 0; i < lines && 20 + i * 10 < h - 8; ++i)
            box(x + 7, y + 18 + i * 10, (w - 14) * (i == lines - 1 ? .55f : .9f), 3.5f, 1.75f, tint(hot ? 26 : 22));
    }
    void line(float x0, float y0, float x1, float y1, D2D1_COLOR_F color, float width) const {
        c.line(D2D1::Point2F(ox + x0 * k, oy + y0 * k), D2D1::Point2F(ox + x1 * k, oy + y1 * k), color, width * c.st.s);
    }
    void circle(float cx, float cy, float rad, COLORREF fill, float alpha = 1.f) const {
        render::fillRound(c.rt, r(cx - rad, cy - rad, 2 * rad, 2 * rad), rad * k, render::color(fill, alpha));
    }
    void label(const std::wstring& value, float x, float y, float w, float h, float size, COLORREF ink, float alpha = 1.f) const {
        c.text(value, px(x, y, w, h), size, DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(ink, alpha), DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    void bar() const { // the panel along the bottom of the scene
        box(8, 114, 464, 24, 7, tint(16));
        outline(8, 114, 464, 24, 7, c.fg(ui::alpha::Border));
        circle(24, 126, 5, c.st.accent);
        for (int i = 0; i < 3; ++i) box(42 + i * 22, 119, 14, 14, 4, tint(30));
        label(L"12:30", 410, 118, 56, 16, ui::font::Label, c.st.fg, .8f);
    }
};
inline void draw(const ui::Canvas& c, const RECT& card, Art kind) {
    float s = c.st.s, w = (float)(card.right - card.left), h = (float)(card.bottom - card.top);
    float k = std::min(s, std::min((w - 24 * s) / 480.f, (h - 24 * s) / 144.f));
    Scene sc{c, card.left + (w - 480 * k) / 2, card.top + (h - 144 * k) / 2, k};
    sc.box(0, 0, 480, 144, 10, sc.tint(5));
    sc.outline(0, 0, 480, 144, 10, c.fg(ui::alpha::Border));
    switch (kind) {
        case Art::Tiling:
            sc.window(10, 10, 270, 124);
            sc.window(290, 10, 180, 59, false, 2);
            sc.window(290, 75, 180, 59, true, 0);
            sc.line(380, 96, 380, 114, c.accent(), 2);
            sc.line(371, 105, 389, 105, c.accent(), 2);
            break;
        case Art::Spaces:
            for (int i = 0; i < 5; ++i) {
                float x = 159 + i * 34;
                if (i == 1) sc.accentBox(x, 8, 26, 16, 8, 1.f);
                else sc.box(x, 8, 26, 16, 8, sc.tint(18));
                sc.label(std::to_wstring(i + 1), x, 8, 26, 16, ui::font::Label, i == 1 ? c.st.onAccent : c.st.fg, i == 1 ? 1.f : .7f);
            }
            sc.window(10, 32, 225, 102);
            sc.window(245, 32, 225, 102, false, 2);
            break;
        case Art::Pin:
            sc.window(10, 10, 225, 124);
            sc.window(245, 10, 225, 124, false, 2);
            ui::shadow(c, sc.r(140, 40, 200, 80), 6);
            sc.box(140, 40, 200, 80, 6, c.st.bg);
            sc.window(140, 40, 200, 80, true, 2);
            sc.circle(338, 42, 8, c.st.accent);
            sc.line(334, 46, 342, 38, render::color(c.st.onAccent), 1.8f);
            break;
        case Art::Drag:
            sc.window(10, 10, 225, 124, false, 2);
            sc.window(245, 10, 225, 124, true, 0);
            sc.box(150, 52, 170, 56, 6, c.st.bg, .92f);
            sc.window(150, 52, 170, 56, false, 1);
            sc.line(236, 80, 296, 80, c.accent(), 2.4f);
            sc.line(296, 80, 288, 74, c.accent(), 2.4f);
            sc.line(296, 80, 288, 86, c.accent(), 2.4f);
            break;
        case Art::Panel: {
            sc.window(20, 10, 440, 98, false, 3);
            ui::shadow(c, sc.r(110, 26, 130, 76), 8);
            sc.box(110, 26, 130, 76, 8, c.st.bg);
            sc.outline(110, 26, 130, 76, 8, c.fg(ui::alpha::Border));
            sc.window(120, 36, 110, 56, false, 2);
            sc.bar();
            sc.box(126, 119, 46, 14, 5, sc.tint(30));
            sc.box(132, 131, 34, 2.5f, 1.25f, c.st.accent);
            sc.box(178, 119, 30, 14, 5, sc.tint(22));
            sc.circle(206, 120, 5, c.st.accent);
            sc.label(L"2", 201, 115, 10, 10, ui::font::Label - 2, c.st.onAccent);
            sc.box(214, 119, 30, 14, 5, sc.tint(22));
            sc.box(218, 130, 22, 2.5f, 1.25f, sc.tint(14));
            sc.box(218, 130, 13, 2.5f, 1.25f, c.st.accent);
            break;
        }
        case Art::Launcher:
            sc.box(110, 16, 260, 34, 8, sc.tint(10));
            sc.outline(110, 16, 260, 34, 8, c.accent(.9f), 1.5f);
            sc.circle(130, 32, 6, sc.tint(5));
            sc.outline(124, 26, 12, 12, 6, c.fg(.6f), 1.5f);
            sc.line(135, 37, 140, 42, c.fg(.6f), 1.5f);
            sc.box(148, 30, 70, 4, 2, sc.tint(40));
            for (int i = 0; i < 3; ++i) {
                float y = 58 + i * 26;
                if (i == 0) sc.accentBox(110, y, 260, 22, 6, .18f);
                sc.box(118, y + 4, 14, 14, 4, i == 0 ? c.st.accent : sc.tint(32));
                sc.box(142, y + 9, 90 + i * 20, 4, 2, sc.tint(i == 0 ? 55 : 34));
            }
            break;
        case Art::Quick:
            sc.box(150, 8, 180, 128, 10, c.st.bg);
            sc.outline(150, 8, 180, 128, 10, c.fg(ui::alpha::Border));
            for (int i = 0; i < 6; ++i) {
                float x = 162 + (i % 3) * 54, y = 20 + (i / 3) * 46;
                bool on = i == 0 || i == 4;
                if (on) sc.accentBox(x, y, 48, 38, 9, 1.f);
                else sc.box(x, y, 48, 38, 9, sc.tint(14));
                sc.circle(x + 24, y + 19, 7, on ? c.st.onAccent : sc.tint(40), on ? .9f : 1.f);
            }
            sc.box(162, 114, 156, 5, 2.5f, sc.tint(22));
            sc.accentBox(162, 114, 92, 5, 2.5f, 1.f);
            sc.circle(254, 116.5f, 6, c.st.accent);
            break;
        case Art::Files:
            sc.box(10, 10, 84, 124, 8, sc.tint(10));
            for (int i = 0; i < 5; ++i) sc.box(20, 22 + i * 20, 54, 5, 2.5f, sc.tint(i == 1 ? 55 : 30));
            for (int i = 0; i < 6; ++i) {
                float y = 14 + i * 20;
                if (i == 2) sc.accentBox(102, y, 206, 18, 5, .2f);
                sc.box(110, y + 4, 10, 10, 3, i == 2 ? c.st.accent : sc.tint(34));
                sc.box(128, y + 7, 90 + (i % 3) * 22, 4, 2, sc.tint(i == 2 ? 55 : 32));
            }
            sc.box(318, 10, 152, 124, 8, c.st.bg);
            sc.outline(318, 10, 152, 124, 8, c.fg(ui::alpha::Border));
            sc.box(328, 20, 132, 74, 6, sc.tint(18));
            sc.circle(350, 40, 8, c.st.accent, .9f);
            sc.box(328, 70, 132, 24, 6, sc.tint(30));
            sc.box(328, 104, 90, 5, 2.5f, sc.tint(45));
            sc.box(328, 115, 60, 4, 2, sc.tint(28));
            break;
        case Art::Keyboard: {
            const int counts[] = {12, 11, 10, 0};
            for (int row = 0; row < 4; ++row) {
                if (row == 3) {
                    sc.box(140, 14 + row * 32, 200, 26, 6, sc.tint(16));
                    continue;
                }
                float x0 = (480 - (counts[row] * 30 + (counts[row] - 1) * 4)) / 2.f;
                for (int i = 0; i < counts[row]; ++i) {
                    bool hot = row == 1 && i == 4;
                    if (hot) sc.accentBox(x0 + i * 34, 14 + row * 32, 30, 26, 6, .9f);
                    else sc.box(x0 + i * 34, 14 + row * 32, 30, 26, 6, sc.tint(16));
                }
            }
            break;
        }
        case Art::Snip: { // a dimmed screen, the chosen area bright in an accent frame, the toolbar with GIF and video under it
            sc.window(10, 10, 225, 124, false, 3);
            sc.window(245, 10, 225, 124, false, 2);
            sc.box(0, 0, 480, 144, 10, c.st.bg, .55f);
            sc.window(150, 18, 180, 76, false, 3);
            sc.outline(150, 18, 180, 76, 6, c.accent(.95f), 1.6f);
            for (float x : {150.f, 330.f})
                for (float y : {18.f, 94.f}) sc.circle(x, y, 3.5f, c.st.accent);
            ui::shadow(c, sc.r(126, 104, 228, 30), 6);
            sc.box(126, 104, 228, 30, 9, c.st.bg);
            sc.outline(126, 104, 228, 30, 9, c.fg(ui::alpha::Border));
            for (int i = 0; i < 4; ++i) sc.box(136 + i * 24, 112, 14, 14, 4, sc.tint(30));
            sc.accentBox(238, 110, 44, 18, 6, 1.f);
            sc.label(L"GIF", 238, 110, 44, 18, ui::font::Label, c.st.onAccent);
            sc.box(288, 110, 58, 18, 6, sc.tint(18));
            sc.circle(298, 119, 4, c.st.danger);
            sc.label(tr::pick(L"Video", L"Видео"), 302, 110, 44, 18, ui::font::Label, c.st.fg, .85f);
            break;
        }
        case Art::Overview: // three workspace panels with window thumbnails, the middle one chosen
            for (int i = 0; i < 3; ++i) {
                float x = 10 + i * 158;
                sc.box(x, 10, 152, 124, 8, sc.tint(i == 1 ? 12 : 8));
                sc.outline(x, 10, 152, 124, 8, i == 1 ? c.accent(.9f) : c.fg(ui::alpha::Border), i == 1 ? 2.f : 1.f);
                sc.label(std::to_wstring(i + 1), x + 8, 14, 16, 16, ui::font::Label, i == 1 ? c.st.accent : c.st.fg, .8f);
                sc.window(x + 10, 36, 62, 40, i == 1, 1);
                sc.window(x + 80, 36, 62, 40, false, 1);
                if (i != 2) sc.window(x + 10, 84, 132, 40, false, 2);
            }
            break;
        case Art::Terminal:
            sc.box(70, 10, 340, 124, 8, c.st.bg);
            sc.outline(70, 10, 340, 124, 8, c.fg(ui::alpha::Border));
            sc.box(70, 10, 340, 22, 8, sc.tint(14));
            for (int i = 0; i < 3; ++i) sc.circle(84 + i * 14, 21, 3.5f, sc.tint(40));
            sc.label(L">", 80, 44, 14, 18, ui::font::Label, c.st.accent);
            sc.box(100, 51, 120, 4, 2, sc.tint(55));
            sc.box(80, 70, 190, 4, 2, sc.tint(28));
            sc.box(80, 82, 150, 4, 2, sc.tint(28));
            sc.label(L">", 80, 98, 14, 18, ui::font::Label, c.st.accent);
            sc.accentBox(100, 100, 8, 14, 2, 1.f);
            break;
        case Art::Clipboard: // a card with a list of copied things, the first one picked
            sc.window(10, 10, 225, 124, false, 2);
            ui::shadow(c, sc.r(250, 12, 210, 120), 8);
            sc.box(250, 12, 210, 120, 8, c.st.bg);
            sc.outline(250, 12, 210, 120, 8, c.fg(ui::alpha::Border));
            for (int i = 0; i < 4; ++i) {
                float y = 20 + i * 27;
                if (i == 0) sc.accentBox(258, y, 194, 23, 6, .2f);
                else sc.box(258, y, 194, 23, 6, sc.tint(10));
                if (i == 2) sc.box(264, y + 3, 28, 17, 4, sc.tint(30));
                else sc.box(264, y + 9, 100 + i * 14, 4, 2, sc.tint(i == 0 ? 55 : 34));
            }
            sc.line(236, 70, 248, 70, c.accent(), 2.f);
            break;
        case Art::Welcome:
            sc.window(10, 10, 270, 96);
            sc.window(290, 10, 180, 45, false, 1);
            sc.window(290, 61, 180, 45, true, 0);
            sc.bar();
            break;
        case Art::News:
            for (int i = 2; i >= 0; --i) {
                float y = 18 + i * 26, x = 80 + i * 14;
                sc.box(x, y, 290, 34, 8, c.st.bg);
                sc.outline(x, y, 290, 34, 8, c.fg(ui::alpha::Border));
                sc.box(x + 12, y + 11, 100 - i * 10, 4.5f, 2.25f, sc.tint(55));
                sc.box(x + 12, y + 21, 170, 3.5f, 1.75f, sc.tint(30));
            }
            sc.accentBox(364, 14, 52, 20, 10, 1.f);
            sc.label(tr::pick(L"NEW", L"НОВОЕ"), 364, 14, 52, 20, ui::font::Label, c.st.onAccent);
            break;
    }
}
} // namespace onboarding::art
