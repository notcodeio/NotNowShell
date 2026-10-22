#pragma once
// Look of the learning centre: one centred column, a big heading, one sentence, a large stage with the teaching
// desktop, the keys under it and a single filled pill for the way forward. The palette is its own (light or dark like
// the theme), so the window reads like a product page rather than a tool window. Pure geometry and small drawing
// helpers; the window logic stays in onboarding.cpp.
#include "onboarding_scene.hpp"
#include <vector>

namespace onboarding::look {
struct Frame {
    RECT stage{}, stageFrame{}, eyebrow{}, heading{}, body{}, relate{}, keys{}, task{}, status{};
    RECT steps[6]{};
    RECT demo{}, practice{}, play{}, repeat{}, act[3]{}, back{}, skip{}, later{}, next{}, prefs{}, restart{};
};

inline RECT box(int x, int y, int w, int h) {
    return RECT{x, y, x + w, y + h};
}

// Heights of the wrapped texts, measured by the caller (DirectWrite) at the widths `columnWidths` reports.
struct Flow {
    int headingH = 0, bodyH = 0;
};
inline float headingSize(int clientWidth, float s) {
    return clientWidth < 900 * s ? 32.f : 40.f;
}
inline void columnWidths(RECT client, float s, int& headingW, int& bodyW) {
    int m = (int)lroundf(28 * s);
    headingW = client.right - 2 * m;
    bodyW = std::min((int)client.right - 2 * m, (int)lroundf(580 * s));
}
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

// `lesson`: pages 1..6, `finish`: the last page (two extra buttons). Everything between the header and the footer is
// laid out as one block and centred vertically, so a tall window does not leave a hole under the content.
inline Frame arrange(RECT client, float s, bool lesson, bool finish, const Flow& flow) {
    auto px = [&](float v) {
        return (int)lroundf(v * s);
    };
    Frame f;
    int W = client.right, H = client.bottom, m = px(28);
    int footerY = H - px(54), top = px(24), bottomLimit = footerY - px(52);
    int headingH = flow.headingH > 0 ? flow.headingH : px(50), bodyH = flow.bodyH > 0 ? flow.bodyH : px(48);
    int cw = std::min(W - 2 * m, px(1060)), cx = W / 2, bw = std::min(cw, px(580));
    f.back = box(m, footerY, px(88), px(36));
    f.later = box(m + px(96), footerY, px(160), px(36));
    f.next = box(cx - px(100), footerY, px(200), px(38));
    f.skip = box(W - m - px(176), footerY, px(176), px(36));
    int y = 0;
    f.eyebrow = box(m, y, W - 2 * m, px(20));
    y += px(26);
    f.heading = box(m, y, W - 2 * m, headingH);
    y += headingH + px(10);
    f.body = box(cx - bw / 2, y, bw, bodyH);
    y += bodyH + px(6);
    f.relate = box(cx - bw / 2, y, bw, lesson ? px(24) : 0);
    y += (lesson ? px(24) : 0) + px(22);
    // under the stage: modes row, keys, task, exercise buttons (lessons); a line or two and two buttons (welcome,
    // finish)
    int below = lesson ? px(192) : finish ? px(130) : px(100);
    int stageH = std::max(px(110), std::min((cw - px(20)) / 2, bottomLimit - top - y - below - px(40)));
    int stageW = stageH * 2;
    int content = y + px(10) + stageH + px(10) + below;
    int dy = std::max(top, top + (bottomLimit - top - content) / 2);
    for (RECT* r : {&f.eyebrow, &f.heading, &f.body, &f.relate}) OffsetRect(r, 0, dy);
    f.stage = box(cx - stageW / 2, dy + y + px(10), stageW, stageH);
    f.stageFrame = RECT{f.stage.left - px(10), f.stage.top - px(10), f.stage.right + px(10), f.stage.bottom + px(10)};
    int rowY = f.stageFrame.bottom + px(16);
    int rowW = px(132) + px(112) + px(150) + px(104) + 3 * px(8);
    int x = cx - rowW / 2;
    f.demo = box(x, rowY, px(132), px(32));
    f.practice = box(x += px(140), rowY, px(112), px(32));
    f.play = box(x += px(120), rowY, px(150), px(32));
    f.repeat = box(x += px(158), rowY, px(104), px(32));
    f.keys = box(m, rowY + px(46), W - 2 * m, px(44));
    f.task = box(cx - px(340), rowY + px(98), px(680), px(46));
    int aw = px(160);
    for (int i = 0; i < 3; ++i)
        f.act[i] = box(cx - (3 * aw + 2 * px(8)) / 2 + i * (aw + px(8)), rowY + px(152), aw, px(36));
    if (!lesson) {
        f.keys = box(m, rowY, W - 2 * m, px(36));
        f.task = box(cx - px(300), rowY + px(40), px(600), px(24));
    }
    f.prefs = box(cx - px(214), rowY + px(44), px(210), px(38));
    f.restart = box(cx + px(4), rowY + px(44), px(210), px(38));
    f.status = box(m, footerY - px(40), W - 2 * m, px(22));
    int dot = px(8), gapD = px(10), total = 6 * dot + 5 * gapD, x0 = cx - total / 2;
    for (int i = 0; i < 6; ++i) f.steps[i] = box(x0 + i * (dot + gapD), footerY - px(14), dot, dot);
    return f;
}

// Wrapped text with weight and alignment (the kit's paragraph() is leading and regular only).
inline void wrap(const ui::Canvas& c, const std::wstring& value, const RECT& r, float size, DWRITE_FONT_WEIGHT weight,
                 D2D1_COLOR_F fill, DWRITE_TEXT_ALIGNMENT align, bool middle = false) {
    IDWriteTextFormat* format = nullptr;
    if (FAILED(c.write->CreateTextFormat(c.st.face.c_str(), nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                         DWRITE_FONT_STRETCH_NORMAL, size * c.st.s, L"", &format)))
        return;
    format->SetTextAlignment(align);
    format->SetParagraphAlignment(middle ? DWRITE_PARAGRAPH_ALIGNMENT_CENTER : DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    format->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    ID2D1SolidColorBrush* brush = nullptr;
    c.rt->CreateSolidColorBrush(fill, &brush);
    if (brush)
        c.rt->DrawText(value.c_str(), (UINT32)value.size(), format, render::rect(r), brush,
                       D2D1_DRAW_TEXT_OPTIONS_CLIP);
    render::release(brush);
    render::release(format);
}

// What the user already knows from Windows, next to what Shellarchy does instead. Pages 1..6.
inline const wchar_t* before(int page) {
    static const wchar_t* en[] = {L"",
                                  L"Start menu, then search",
                                  L"Win + arrows, one window at a time",
                                  L"A window you drag over the others",
                                  L"Win + Tab, virtual desktops",
                                  L"Settings > Personalization",
                                  L"Task Manager, sign out"};
    static const wchar_t* ru[] = {L"",
                                  L"Пуск, затем поиск",
                                  L"Win + стрелки, по одному окну",
                                  L"Окно, которое тащите поверх других",
                                  L"Win + Tab, виртуальные столы",
                                  L"Параметры > Персонализация",
                                  L"Диспетчер задач, выход из системы"};
    return tr::pick(en[std::clamp(page, 0, 6)], ru[std::clamp(page, 0, 6)]);
}
inline const wchar_t* after(int page) {
    static const wchar_t* en[] = {L"",
                                  L"one box for everything",
                                  L"automatic, for all windows",
                                  L"float it, bring it back",
                                  L"separate windows per space",
                                  L"a theme in one step",
                                  L"menu on the panel, always"};
    static const wchar_t* ru[] = {L"",
                                  L"одно поле для всего",
                                  L"само, для всех окон сразу",
                                  L"плавающее, и обратно в сетку",
                                  L"свои окна у каждого пространства",
                                  L"тема в один шаг",
                                  L"меню на панели, всегда под рукой"};
    return tr::pick(en[std::clamp(page, 0, 6)], ru[std::clamp(page, 0, 6)]);
}

// ---- keys -----------------------------------------------------------------------------------------------------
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
// Draws keycaps centred in `r`; `flash` presses them down for a moment; `hot` outlines them in the accent.
inline void drawKeys(const ui::Canvas& c, const RECT& r, const std::wstring& value, bool hot, bool flash,
                     COLORREF keyFill, COLORREF ink, COLORREF line) {
    auto runs = keyRuns(value);
    if (runs.empty()) return;
    const auto& st = c.st;
    float size = 15.f;
    int h = (int)(40 * st.s), pad = (int)(12 * st.s), gap = (int)(6 * st.s);
    std::vector<int> widths;
    int total = 0;
    for (auto& run : runs) {
        int w = run.key
                    ? std::max((int)(40 * st.s), (int)ui::measure(c.write, run.text, st.face, size * st.s) + 2 * pad)
                    : (int)ui::measure(c.write, run.text, st.face, size * st.s) + (int)(2 * st.s);
        widths.push_back(w);
        total += w + gap;
    }
    total -= gap;
    int x = r.left + (r.right - r.left - total) / 2,
        y = r.top + (r.bottom - r.top - h) / 2 + (flash ? (int)(2 * st.s) : 0);
    for (size_t i = 0; i < runs.size(); ++i) {
        RECT cell{x, y, x + widths[i], y + h};
        if (runs[i].key) {
            auto rect = render::rect(cell);
            // a thicker lower edge reads as the side of a key
            c.fill(
                D2D1::RectF(rect.left, rect.top + 2 * st.s, rect.right, rect.bottom + 2 * st.s * (flash ? 0.f : 1.f)),
                10.f, render::color(line));
            c.fill(rect, 10.f, render::color(flash ? ui::blend(keyFill, ink, 8) : keyFill));
            if (hot) c.stroke(rect, 10.f, render::color(st.accent, .9f), 1.5f);
            c.text(runs[i].text, cell, size, DWRITE_FONT_WEIGHT_NORMAL, render::color(hot ? st.accent : ink),
                   DWRITE_TEXT_ALIGNMENT_CENTER);
        } else
            c.text(runs[i].text, cell, size, DWRITE_FONT_WEIGHT_NORMAL, render::color(ink, .6f),
                   DWRITE_TEXT_ALIGNMENT_CENTER);
        x += widths[i] + gap;
    }
}
} // namespace onboarding::look
