#pragma once
// Look of the guide window: small drawing helpers (wrapped text, key caps, the coloured plaque of a page). Colours come
// from the theme (ui::Style); nothing here knows about pages or windows.
#include "onboarding_model.hpp"
#include "ui_kit.hpp"
#include <vector>

namespace onboarding::look {
// Height of `value` wrapped at `width` px (DirectWrite), for laying a page out before it is drawn.
inline int textHeight(IDWriteFactory* write, const std::wstring& face, const std::wstring& value, int width, float size,
                      DWRITE_FONT_WEIGHT weight) {
    IDWriteTextFormat* format = nullptr;
    IDWriteTextLayout* layout = nullptr;
    int result = (int)(size * 1.4f);
    if (SUCCEEDED(write->CreateTextFormat(face.c_str(), nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                          DWRITE_FONT_STRETCH_NORMAL, size, L"", &format))) {
        format->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
        if (SUCCEEDED(write->CreateTextLayout(value.c_str(), (UINT32)value.size(), format, (float)std::max(width, 10),
                                              10000.f, &layout))) {
            DWRITE_TEXT_METRICS metrics{};
            if (SUCCEEDED(layout->GetMetrics(&metrics))) result = (int)ceilf(metrics.height) + 2;
        }
    }
    render::release(layout);
    render::release(format);
    return result;
}
// Wrapped text with weight and alignment (the kit's paragraph() is leading and regular only). `size` is a kit token
// (already carries the text scale) or a literal dip size passed through ui::font::scaled by the caller.
inline void wrap(const ui::Canvas& c, const std::wstring& value, const RECT& r, float size, DWRITE_FONT_WEIGHT weight,
                 D2D1_COLOR_F fill, DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING, bool middle = false) {
    IDWriteTextFormat* format = nullptr;
    if (FAILED(c.write->CreateTextFormat(c.st.face.c_str(), nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                         DWRITE_FONT_STRETCH_NORMAL, size * c.st.s, L"", &format)))
        return;
    format->SetTextAlignment(align);
    format->SetParagraphAlignment(middle ? DWRITE_PARAGRAPH_ALIGNMENT_CENTER : DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    format->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    ID2D1SolidColorBrush* brush = nullptr;
    c.rt->CreateSolidColorBrush(fill, &brush);
    if (brush) c.rt->DrawText(value.c_str(), (UINT32)value.size(), format, render::rect(r), brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    render::release(brush);
    render::release(format);
}
// The colour of a page's plaque: spread over the theme's own colours, one system colour in high contrast.
inline COLORREF plaque(const ui::Style& st, int page) {
    if (st.contrast) return st.accent;
    const COLORREF palette[] = {st.accent,
                                st.switchOn,
                                st.warning,
                                st.danger,
                                ui::blend(st.accent, st.danger, 50),
                                ui::blend(st.accent, st.switchOn, 50),
                                ui::blend(st.warning, st.danger, 50),
                                ui::blend(st.accent, st.fg, 60)};
    return palette[(unsigned)std::max(page, 0) % 8];
}

// ---- keys -------------------------------------------------------------------------------------------------------------
struct KeyRun {
    bool key;
    std::wstring text;
};
// "Win+Enter / Win+Shift+Enter" -> key, plus, key, " / " ...; separators other than '+' are drawn as plain text.
inline std::vector<KeyRun> keyRuns(const std::wstring& value) {
    std::vector<KeyRun> runs;
    std::wstring current;
    auto flush = [&] {
        while (!current.empty() && current.back() == L' ') current.pop_back();
        size_t first = current.find_first_not_of(L' ');
        if (first != std::wstring::npos && first > 0) current.erase(0, first);
        if (!current.empty()) runs.push_back({true, current});
        current.clear();
    };
    for (size_t i = 0; i < value.size(); ++i) {
        wchar_t ch = value[i];
        if (ch == L'+') {
            flush();
            runs.push_back({false, L"+"});
        } else if ((ch == L'/' || ch == 0x2192) && i > 0) { // '/' or '→'
            flush();
            runs.push_back({false, std::wstring(1, ch == L'/' ? L'/' : L'→')});
        } else
            current.push_back(ch);
    }
    flush();
    return runs;
}
// Widths of the caps and signs of `value` and their sum, so a caller can lay text out beside them before drawing.
inline int keysWidth(IDWriteFactory* write, const ui::Style& st, const std::wstring& value, std::vector<int>* each = nullptr) {
    float size = ui::font::Caption;
    int pad = (int)(9 * st.s), gap = (int)(5 * st.s), total = 0;
    for (auto& run : keyRuns(value)) {
        int text = (int)ui::measure(write, run.text, st.face, size * st.s);
        int w = run.key ? std::max((int)(28 * st.s), text + 2 * pad) : text + (int)(2 * st.s);
        if (each) each->push_back(w);
        total += w + gap;
    }
    return std::max(0, total - gap);
}
// Draws key caps inside `r`, flush right (or centred); returns their total width in px.
inline int drawKeys(const ui::Canvas& c, const RECT& r, const std::wstring& value, bool right = true) {
    auto runs = keyRuns(value);
    if (runs.empty()) return 0;
    const auto& st = c.st;
    float size = ui::font::Caption;
    int h = (int)(28 * st.s), gap = (int)(5 * st.s);
    std::vector<int> widths;
    int total = keysWidth(c.write, st, value, &widths);
    int x = right ? r.right - total : r.left + (r.right - r.left - total) / 2, y = r.top + (r.bottom - r.top - h) / 2;
    COLORREF cap = ui::blend(st.bg, st.fg, 14), edge = ui::blend(st.bg, st.fg, 28);
    for (size_t i = 0; i < runs.size(); ++i) {
        RECT cell{x, y, x + widths[i], y + h};
        if (runs[i].key) {
            auto box = render::rect(cell);
            c.fill(D2D1::RectF(box.left, box.top + 1.5f * st.s, box.right, box.bottom + 1.5f * st.s), 6.f, render::color(edge)); // the lower edge reads as the side of a key
            c.fill(box, 6.f, render::color(cap));
            c.stroke(box, 6.f, c.fg(ui::alpha::Border));
            c.text(runs[i].text, cell, size, DWRITE_FONT_WEIGHT_NORMAL, c.fg(), DWRITE_TEXT_ALIGNMENT_CENTER);
        } else
            c.text(runs[i].text, cell, size, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.6f), DWRITE_TEXT_ALIGNMENT_CENTER);
        x += widths[i] + gap;
    }
    return total;
}
} // namespace onboarding::look
