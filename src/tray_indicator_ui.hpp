#pragma once
// Part of tray.cpp: indicator glyph drawing, device battery alerts and flyouts
// One module: `icon` and `text` are the centres of its icon and (two-cell modules) percentage, `pill` the hover
// background covering the whole slot; `amount` is the hover glow.
static void drawIndicator(ID2D1DeviceContext* dc, const Indicator& i, D2D1_POINT_2F icon, D2D1_POINT_2F text,
                          const D2D1_RECT_F& pill, float s, float amount) {
    float cx = icon.x, cy = icon.y;
    // The factory of the context being drawn on: the panel editor draws these icons on the panel's context (tray_preview.hpp).
    ID2D1Factory* dcFactory = nullptr;
    dc->GetFactory(&dcFactory);
    if (dcFactory) dcFactory->Release();
    if (amount > .01f) render::fillRound(dc, pill, ui::radius::Button * s, render::color(theme.fg, .12f * amount));
    float alpha = .72f + .23f * amount;
    // The colour the user chose for this widget (editor, Tray frame): normal text colour, the accent, or a muted tone.
    const int mode = indicatorColor[i.kind];
    const COLORREF base = mode == 1 ? theme.accent : theme.fg;
    const float fade = mode == 2 ? .55f : 1.f;
    auto inkOf = [&](float a) { return render::color(base, a * fade); };
    auto ink = inkOf(alpha);
    // Letters and digits are centred by their capitals (render::capShift), so they stand on the same line as the glyph beside them.
    auto lift = [&](float size) { return (LONG)lroundf(render::capShift(device.write, fontFace.c_str(), DWRITE_FONT_WEIGHT_SEMI_BOLD, size)); };
    auto percent = [&](int value, D2D1_COLOR_F color) {
        float size = ui::font::scaled(vertical() ? 10.f : 11.5f) * s;
        LONG down = lift(size);
        RECT box{(LONG)(text.x - cell / 2.f), (LONG)(text.y - cell / 2.f) + down, (LONG)(text.x + cell / 2.f), (LONG)(text.y + cell / 2.f) + down};
        render::text(dc, device.write, std::to_wstring(value) + L"%", box, fontFace.c_str(), size,
                     DWRITE_FONT_WEIGHT_SEMI_BOLD, color, DWRITE_TEXT_ALIGNMENT_CENTER);
    };
    if (i.kind == Indicator::Layout) {
        float size = ui::font::scaled(11.5f) * s;
        LONG down = lift(size);
        RECT box{(LONG)(cx - cell / 2.f + 1 * s), (LONG)(cy - cell / 2.f) + down, (LONG)(cx + cell / 2.f - 1 * s), (LONG)(cy + cell / 2.f) + down};
        render::text(dc, device.write, i.text, box, fontFace.c_str(), size, DWRITE_FONT_WEIGHT_SEMI_BOLD, ink,
                     DWRITE_TEXT_ALIGNMENT_CENTER);
        return;
    }
    if (i.kind == Indicator::Drawer) { // the drawer button: four rounded tiles that spread, turn into a diamond and take the accent colour while the drawer is open
        float open = ui::ease(drawerT), emphasis = std::max(amount, open);
        auto base = render::color(theme.fg, .65f + .25f * amount), lit = render::color(theme.accent);
        auto mix = [&](float a, float b) { return a + (b - a) * open; };
        if (open > .01f) render::fillRound(dc, pill, ui::radius::Button * s, render::color(theme.accent, .20f * open));
        ID2D1SolidColorBrush* brush = nullptr;
        dc->CreateSolidColorBrush(D2D1::ColorF(mix(base.r, lit.r), mix(base.g, lit.g), mix(base.b, lit.b), mix(base.a, 1.f)), &brush);
        if (brush) {
            dc->SetTransform(D2D1::Matrix3x2F::Rotation(45.f * open, D2D1::Point2F(cx, cy)));
            float tile = 3.6f * s, gap = (1.8f + 1.2f * emphasis) * s, half = tile + gap / 2;
            for (int k = 0; k < 4; ++k) {
                float x = cx + ((k & 1) ? gap / 2 : -half), y = cy + ((k & 2) ? gap / 2 : -half);
                dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + tile, y + tile), 1.3f * s, 1.3f * s), brush);
            }
            dc->SetTransform(D2D1::Matrix3x2F::Identity());
        }
        render::release(brush);
        return;
    }
    if (i.kind == Indicator::Media) { // a music note: it is a player (the buttons are in its window); accent while something plays
        // Drawn with the same 1.6 dp stroke and the same 14 dp height as the speaker and the folder beside it (the font glyph
        // stood taller and thinner than its neighbours).
        ID2D1SolidColorBrush* note = nullptr;
        dc->CreateSolidColorBrush(i.playing ? render::color(theme.accent, .75f + .25f * amount) : i.idle ? render::color(theme.fg, .55f + .3f * amount) : ink, &note);
        if (note && dcFactory) {
            float w = 1.6f * s, stem = cx + 2.5f * s;
            glyphs::line(dc, dcFactory, note, D2D1::Point2F(stem, cy + 4 * s), D2D1::Point2F(stem, cy - 7 * s), w);
            glyphs::line(dc, dcFactory, note, D2D1::Point2F(stem, cy - 7 * s), D2D1::Point2F(stem + 4.5f * s, cy - 4.5f * s), w);
            dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(stem - 2.6f * s, cy + 4.4f * s), 3.2f * s, 2.6f * s), note);
        }
        render::release(note);
        return;
    }
    if (i.kind == Indicator::Devices) { // a keyboard glyph and the percentage in the warning colour: some device needs charging
        RECT box{(LONG)(cx - cell / 2.f), (LONG)(cy - cell / 2.f), (LONG)(cx + cell / 2.f), (LONG)(cy + cell / 2.f)};
        auto tone = i.idle ? render::color(theme.fg, .6f + .3f * amount) : render::color(theme.danger); // an island on the bar with nothing low: quiet
        render::text(dc, device.write, std::wstring(1, (wchar_t)0xE765), box, L"Segoe Fluent Icons", 16.f * s, DWRITE_FONT_WEIGHT_NORMAL,
                     tone, DWRITE_TEXT_ALIGNMENT_CENTER);
        if (i.level >= 0) percent(i.level, tone);
        return;
    }
    if (i.kind == Indicator::Mic) { // the microphone is muted: a crossed-out microphone in the danger colour (not the colour alone: the slash too)
        if (i.idle) { // an island on the bar while the microphone is on: the same glyph in the ordinary ink, no slash
            RECT box{(LONG)(cx - cell / 2.f), (LONG)(cy - cell / 2.f), (LONG)(cx + cell / 2.f), (LONG)(cy + cell / 2.f)};
            render::text(dc, device.write, std::wstring(1, ui::icons::Microphone), box, L"Segoe Fluent Icons", 16.f * s, DWRITE_FONT_WEIGHT_NORMAL,
                         render::color(theme.fg, .6f + .3f * amount), DWRITE_TEXT_ALIGNMENT_CENTER);
            return;
        }
        auto danger = render::color(theme.danger, .8f + .2f * amount);
        RECT box{(LONG)(cx - cell / 2.f), (LONG)(cy - cell / 2.f), (LONG)(cx + cell / 2.f), (LONG)(cy + cell / 2.f)};
        render::text(dc, device.write, std::wstring(1, ui::icons::Microphone), box, L"Segoe Fluent Icons", 16.f * s, DWRITE_FONT_WEIGHT_NORMAL,
                     danger, DWRITE_TEXT_ALIGNMENT_CENTER);
        ID2D1SolidColorBrush* brush = nullptr;
        dc->CreateSolidColorBrush(danger, &brush);
        if (brush && dcFactory) glyphs::line(dc, dcFactory, brush, D2D1::Point2F(cx - 7 * s, cy - 7 * s), D2D1::Point2F(cx + 7 * s, cy + 7 * s), 1.6f * s);
        render::release(brush);
        return;
    }
    // A small count in the corner of a glyph (sessions waiting, files on the shelf): a filled circle, text in its readable ink.
    auto badge = [&](const std::wstring& count, COLORREF fillColor) {
        if (count.empty()) return;
        float r = 5.5f * s, bx = cx + 7.f * s, by = cy - 6.f * s, size = 8.5f * s;
        ID2D1SolidColorBrush* fill = nullptr;
        dc->CreateSolidColorBrush(render::color(fillColor), &fill);
        if (fill) dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(bx, by), r, r), fill);
        render::release(fill);
        LONG down = lift(size);
        RECT box{(LONG)(bx - 8 * s), (LONG)(by - r) + down, (LONG)(bx + 8 * s), (LONG)(by + r) + down};
        render::text(dc, device.write, count.size() > 2 ? std::wstring(L"99") : count, box, fontFace.c_str(), size, DWRITE_FONT_WEIGHT_BOLD,
                     render::color(skin::onAccent(fillColor)), DWRITE_TEXT_ALIGNMENT_CENTER);
    };
    if (i.kind == Indicator::Agents || i.kind == Indicator::AgentPin) {
        // A robot head. Not connected: dim. Working: a ring of dots turns around it (accent). Waiting for you: a warning-coloured
        // plate behind it, the robot in that colour, blinking slowly, with the number of sessions waiting. Done: an accent tick.
        const int state = i.link; // agents::State
        const bool working = state == 1, waiting = state == 2, done = state == 3;
        const bool pin = i.kind == Indicator::AgentPin;
        float a = !i.known ? alpha * .5f : pin && !working && !waiting && !done ? alpha * .6f : alpha;
        if (waiting) {
            float glow = (i.level / 12) % 2 ? .45f : 1.f; // about 0.7 s on, 0.7 s dimmer
            render::fillRound(dc, D2D1::RectF(cx - cell / 2.f + 1 * s, cy - cell / 2.f + 2 * s, cx + cell / 2.f - 1 * s, cy + cell / 2.f - 2 * s), ui::radius::Button * s,
                              render::color(theme.warning, .22f));
            a = glow;
        }
        ID2D1SolidColorBrush* line = nullptr;
        dc->CreateSolidColorBrush(waiting ? render::color(theme.warning, a) : inkOf(a), &line);
        if (pin) { // a pinned agent: its initial inside a circle (the same ring, tick and warning plate as the general icon)
            if (line) dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 8.f * s * (working ? .82f : 1.f), 8.f * s * (working ? .82f : 1.f)), line, 1.5f * s);
            std::wstring initials = i.text.empty() ? std::wstring(L"?") : std::wstring(1, (wchar_t)towupper(i.text[0])); // two letters: Claude and Codex differ
            if (i.text.size() > 1) initials += (wchar_t)towlower(i.text[1]);
            float size = ui::font::scaled(initials.size() > 1 ? 9.5f : 11.f) * s;
            LONG down = lift(size);
            RECT box{(LONG)(cx - 10 * s), (LONG)(cy - 9 * s) + down, (LONG)(cx + 10 * s), (LONG)(cy + 9 * s) + down};
            render::text(dc, device.write, initials, box, fontFace.c_str(), size,
                         DWRITE_FONT_WEIGHT_BOLD, waiting ? render::color(theme.warning, a) : inkOf(a), DWRITE_TEXT_ALIGNMENT_CENTER);
        } else if (line && dcFactory) {
            float w = 1.6f * s;
            float shrink = working ? .82f : 1.f; // room for the ring
            auto at = [&](float x, float y) { return D2D1::Point2F(cx + x * s * shrink, cy + y * s * shrink); };
            dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(at(-7, -4).x, at(-7, -4).y, at(7, 6.5f).x, at(7, 6.5f).y), 3 * s * shrink, 3 * s * shrink), line, w);
            glyphs::line(dc, dcFactory, line, at(0, -4), at(0, -7), w);
            dc->FillEllipse(D2D1::Ellipse(at(0, -8), 1.6f * s * shrink, 1.6f * s * shrink), line);
            for (float side : {-1.f, 1.f}) dc->FillEllipse(D2D1::Ellipse(at(side * 3, 1.2f), 1.7f * s * shrink, 1.7f * s * shrink), line);
        }
        render::release(line);
        if (working) { // eight dots on a circle, the brightest one going round
            ID2D1SolidColorBrush* dot = nullptr;
            dc->CreateSolidColorBrush(render::color(theme.accent), &dot);
            if (dot) {
                float radius = 11.5f * s;
                int head = i.level % 8;
                for (int k = 0; k < 8; ++k) {
                    int behind = (head - k + 8) % 8;
                    dot->SetOpacity(behind == 0 ? 1.f : std::max(.12f, .85f - behind * .14f));
                    float angle = (float)k / 8.f * 6.2831853f - 1.5707963f;
                    dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + cosf(angle) * radius, cy + sinf(angle) * radius), 1.4f * s, 1.4f * s), dot);
                }
            }
            render::release(dot);
        }
        if (done) { // a small accent circle with a tick, lower right
            float bx = cx + 7.5f * s, by = cy + 6.f * s, r = 4.8f * s;
            ID2D1SolidColorBrush* fill = nullptr;
            dc->CreateSolidColorBrush(render::color(theme.accent), &fill);
            if (fill) {
                dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(bx, by), r, r), fill);
                fill->SetColor(render::color(skin::onAccent(theme.accent)));
                if (dcFactory) {
                    glyphs::line(dc, dcFactory, fill, D2D1::Point2F(bx - 2.2f * s, by + .1f * s), D2D1::Point2F(bx - .5f * s, by + 1.8f * s), 1.3f * s);
                    glyphs::line(dc, dcFactory, fill, D2D1::Point2F(bx - .5f * s, by + 1.8f * s), D2D1::Point2F(bx + 2.4f * s, by - 1.6f * s), 1.3f * s);
                }
            }
            render::release(fill);
        }
        if (waiting && !pin) badge(i.text, theme.warning);
        return;
    }
    if (i.kind == Indicator::Shelf) { // a tray with a sheet in it, and the number of files on the shelf
        ID2D1SolidColorBrush* line = nullptr;
        dc->CreateSolidColorBrush(ink, &line);
        if (line && dcFactory) {
            float w = 1.6f * s;
            glyphs::line(dc, dcFactory, line, D2D1::Point2F(cx - 7 * s, cy), D2D1::Point2F(cx - 7 * s, cy + 6 * s), w);
            glyphs::line(dc, dcFactory, line, D2D1::Point2F(cx - 7 * s, cy + 6 * s), D2D1::Point2F(cx + 7 * s, cy + 6 * s), w);
            glyphs::line(dc, dcFactory, line, D2D1::Point2F(cx + 7 * s, cy + 6 * s), D2D1::Point2F(cx + 7 * s, cy), w);
            dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 3.5f * s, cy - 6 * s, cx + 3.5f * s, cy + 3 * s), 1.5f * s, 1.5f * s), line, w);
        }
        render::release(line);
        badge(i.text, theme.accent);
        return;
    }
    if (i.kind == Indicator::Speed) { // two short lines over two cells: download above, upload below
        float mx = (icon.x + text.x) / 2.f, my = (icon.y + text.y) / 2.f;
        float w = vertical() ? cell : 2.f * cell, h = vertical() ? 2.f * cell : cell;
        float size = ui::font::scaled(vertical() ? 10.f : 11.5f) * s; // the size of the other widgets' text (layout code, percentages)
        LONG down = lift(size);
        for (int row = 0; row < 2; ++row) {
            float top = my - h / 2.f + row * h / 2.f;
            RECT box{(LONG)(mx - w / 2.f), (LONG)top + down, (LONG)(mx + w / 2.f), (LONG)(top + h / 2.f) + down};
            render::text(dc, device.write, row ? i.text2 : i.text, box, fontFace.c_str(), size, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                         ink, DWRITE_TEXT_ALIGNMENT_CENTER); // the same ink as the other widgets (no accent download line)
        }
        return;
    }
    if (i.kind == Indicator::System) { // three mini meters side by side: processor, memory, graphics card
        float barW = 4.f * s, gap = 3.f * s, barH = 16.f * s, total = 3 * barW + 2 * gap, left = cx - total / 2.f, bottom = cy + barH / 2.f;
        int levels[3] = {i.cpu, i.memory, i.gpuKnown ? i.gpu : -1};
        for (int b = 0; b < 3; ++b) {
            float x = left + b * (barW + gap);
            render::fillRound(dc, D2D1::RectF(x, bottom - barH, x + barW, bottom), 2.f * s, render::color(theme.fg, .26f * alpha)); // the empty track must read on a dark bar
            if (levels[b] < 0) continue;
            float h = (float)sysmon::barHeight(levels[b], (int)barH, std::max(2, (int)(2 * s)));
            // the level in the same ink as every other widget (the half-strength accent read as switched off)
            if (h > 0) render::fillRound(dc, D2D1::RectF(x, bottom - h, x + barW, bottom), 2.f * s, ink);
        }
        return;
    }
    if (i.kind == Indicator::Sound) {
        float dim = i.kind == Indicator::Sound && i.muted ? .55f : 1.f;
        auto box = D2D1::RectF(cx - cell / 2.f, cy - cell / 2.f, cx + cell / 2.f, cy + cell / 2.f);
        glyphs::draw(dc, dcFactory, glyphs::Kind::Sound, box,
                     s * .72f, inkOf(alpha * dim));
        if (i.kind == Indicator::Sound) {
            if (i.muted) { // slashed speaker
                ID2D1SolidColorBrush* brush = nullptr;
                dc->CreateSolidColorBrush(render::color(theme.accent), &brush);
                if (brush) glyphs::line(dc, dcFactory, brush, D2D1::Point2F(cx - 7 * s, cy - 7 * s), D2D1::Point2F(cx + 7 * s, cy + 7 * s), 1.6f * s);
                render::release(brush);
            }
            percent(i.level, inkOf(alpha * dim));
        }
        return;
    }
    ID2D1SolidColorBrush* brush = nullptr;
    dc->CreateSolidColorBrush(ink, &brush);
    auto* factory = dcFactory;
    if (brush && factory) {
        if (i.kind == Indicator::Quick) {
            // Two sliders: a track with a knob each.
            float w = 1.6f * s;
            for (int row = 0; row < 2; ++row) {
                float y = cy + (row ? 3.6f : -3.6f) * s, knob = cx + (row ? -2.5f : 2.5f) * s;
                glyphs::line(dc, factory, brush, D2D1::Point2F(cx - 7 * s, y), D2D1::Point2F(cx + 7 * s, y), w);
                dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(knob, y), 2.4f * s, 2.4f * s), brush);
            }
        } else if (i.kind == Indicator::Network) {
            float w = 1.6f * s;
            if (i.link == 1) {
                // Ethernet: a plug (body with three contacts).
                dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 6 * s, cy - 4.5f * s, cx + 6 * s, cy + 3.5f * s), 2 * s, 2 * s), brush, w);
                for (int k = -1; k <= 1; ++k) glyphs::line(dc, factory, brush, D2D1::Point2F(cx + k * 3.2f * s, cy - 1 * s), D2D1::Point2F(cx + k * 3.2f * s, cy + 1.5f * s), w);
                glyphs::line(dc, factory, brush, D2D1::Point2F(cx, cy + 3.5f * s), D2D1::Point2F(cx, cy + 6.5f * s), w);
            } else {
                dc->SetTransform(D2D1::Matrix3x2F::Identity());
                auto origin = D2D1::Point2F(cx, cy + 5 * s);
                ID2D1SolidColorBrush* dim = nullptr;
                dc->CreateSolidColorBrush(render::color(theme.fg, i.link ? alpha : .38f), &dim);
                if (dim) {
                    for (int k = 1; k <= 3; ++k) glyphs::arc(dc, factory, dim, origin, 3.6f * k * s, -135, 90, w);
                    dc->FillEllipse(D2D1::Ellipse(origin, 1.4f * s, 1.4f * s), dim);
                    if (!i.link) glyphs::line(dc, factory, dim, D2D1::Point2F(cx - 7 * s, cy - 6 * s), D2D1::Point2F(cx + 7 * s, cy + 6.5f * s), w);
                }
                render::release(dim);
            }
        } else {
            // Battery: outline, level fill, mains bolt; red when low and not charging.
            float w = 1.5f * s, bodyW = 17 * s, bodyH = 9.5f * s, x0 = cx - bodyW / 2 - 1 * s, y0 = cy - bodyH / 2;
            bool low = i.level <= 20 && !i.charging;
            ID2D1SolidColorBrush* fill = nullptr;
            dc->CreateSolidColorBrush(low ? render::color(theme.danger) : render::color(i.charging ? theme.accent : theme.fg, alpha), &fill);
            dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x0, y0, x0 + bodyW, y0 + bodyH), 2.2f * s, 2.2f * s), brush, w);
            dc->FillRectangle(D2D1::RectF(x0 + bodyW + 1 * s, cy - 2 * s, x0 + bodyW + 3 * s, cy + 2 * s), brush);
            if (fill) {
                float inner = (bodyW - 5 * s) * std::clamp(i.level, 3, 100) / 100.f;
                dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x0 + 2.5f * s, y0 + 2.5f * s, x0 + 2.5f * s + inner, y0 + bodyH - 2.5f * s), 1 * s, 1 * s), fill);
            }
            render::release(fill);
            percent(i.level, low ? render::color(theme.danger) : inkOf(alpha));
        }
    }
    render::release(brush);
}
constexpr UINT_PTR IndicatorTimer = 101;
constexpr UINT_PTR AgentSpinTimer = 102; // ~8 steps a second while an agent works or waits (it was 12: each step repaints a composition window, ~4.5 ms) (tray_window.hpp)
static void syncAgentSpin() {
    if (!tray) return;
    bool spin = false;
    for (auto* list : {&indicators, &satelliteData})
        for (auto& i : *list) spin |= (i.kind == Indicator::Agents || i.kind == Indicator::AgentPin) && (i.link == 1 || i.link == 2);
    if (spin && !gameFront) SetTimer(tray, AgentSpinTimer, 120, nullptr); // called about once a second: restarting it costs nothing
    else KillTimer(tray, AgentSpinTimer);
}
static void syncIndicators() {
    if (!tray) return;
    tr::setLanguage(ini(host.config, L"ui", L"language", L"auto"));
    loadIndicators();
    refreshIndicators();
    if (std::find(wantedIndicators.begin(), wantedIndicators.end(), Indicator::Media) != wantedIndicators.end()) mediaService.start(tray, MediaMsg);
    else mediaService.stop();
    if (std::find(wantedIndicators.begin(), wantedIndicators.end(), Indicator::System) != wantedIndicators.end()) systemSampler.start();
    else systemSampler.stop();
    if (std::find(wantedIndicators.begin(), wantedIndicators.end(), Indicator::Network) != wantedIndicators.end()) netwatch::start();
    else netwatch::stop();
    { // the file shelf runs as a process of its own while it is on (src/shelf.cpp)
        bool want = std::find(wantedIndicators.begin(), wantedIndicators.end(), Indicator::Shelf) != wantedIndicators.end();
        HWND shelf = shelfWindow();
        if (want && !shelf && !safemode::active() && realDesktop()) {
            auto arguments = L"--config \"" + std::wstring(host.config) + L"\" --parent " + std::to_wstring(GetCurrentProcessId());
            run(tray, L"NotNowShelf.exe", arguments.c_str());
        } else if (!want && shelf)
            PostMessageW(shelf, WM_CLOSE, 0, 0);
    }
    if (wantedIndicators.empty())
        KillTimer(tray, IndicatorTimer);
    else
        SetTimer(tray, IndicatorTimer, 1000, nullptr);
    position();
}
// ---- Charge of the wireless devices: read every two minutes on a worker; the panel shows a low one and says it once ----------
// The quick settings read the same devices (device_battery.hpp) and share the file that remembers sleeping ones. A device at
// 15 % or less that is not charging gets one notice; it may speak again after a charge above 30 %.
constexpr UINT DevicesMsg = WM_APP + 33;
static std::thread deviceThread;
static HANDLE deviceStop = nullptr;
static std::set<std::wstring> deviceWarned;
static std::wstring deviceMemoryFile() {
    wchar_t base[MAX_PATH]{};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH)) return L"";
    std::wstring dir = std::wstring(base) + L"\\NotNow";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\device-battery.txt";
}
static void deviceWorker(HWND target, std::wstring config) {
    auto file = deviceMemoryFile();
    DWORD wait = 3000; // the first read soon after the start
    while (WaitForSingleObject(deviceStop, wait) == WAIT_TIMEOUT) {
        wait = 120000;
        if (!GetPrivateProfileIntW(L"quick", L"devices", 1, config.c_str())) continue;
        auto* list = new std::vector<battery::Device>(file.empty() ? battery::read() : battery::readRemembering(file));
        if (!PostMessageW(target, DevicesMsg, 0, (LPARAM)list)) delete list;
    }
}
static void receiveDevices(std::vector<battery::Device>* in) {
    std::unique_ptr<std::vector<battery::Device>> list(in);
    deviceList = *list;
    for (auto& d : deviceList) {
        if (d.percent > 30 || d.charging == 1) deviceWarned.erase(d.name);
        if (d.ageSeconds == 0 && battery::isLow(d) && deviceWarned.insert(d.name).second)
            receiveToast(new IncomingToast{L"NotNow Shell", L"", d.name + L" " + std::to_wstring(d.percent) + L"%",
                                           tr::pick(L"The battery is low: time to charge it.", L"Батарея садится: пора зарядить.")});
    }
    if (refreshIndicators()) {
        position();
        kick();
    }
}
static void startDevices() {
    if (deviceThread.joinable() || safemode::active() || !realDesktop()) return;
    deviceStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    deviceThread = std::thread(deviceWorker, tray, std::wstring(host.config));
}
static void stopDevices() {
    if (deviceStop) SetEvent(deviceStop);
    if (deviceThread.joinable()) deviceThread.join();
    if (deviceStop) CloseHandle(deviceStop);
    deviceStop = nullptr;
}
// The screen point where a flyout hangs when it belongs to the tray position `along` (pixels from the tray's start): the open side of the bar.
static POINT flyoutPoint(int along) {
    RECT window{};
    GetWindowRect(tray, &window);
    if (vertical()) return {panelEdge == panel::Edge::Left ? window.right : window.left, window.top + along};
    return {window.left + along, panelEdge == panel::Edge::Bottom ? window.top : window.bottom};
}
// `slot` is the module's place in the tray row, or -1 for a widget on the bar in a window of its own; `anchor` is the screen
// point on the open side of the bar where its flyout hangs.
static void indicatorMenuAt(const Indicator& indicator, POINT at, RECT avoid, POINT flyout, int slot); // tray_window.hpp
static void activateIndicatorAt(const Indicator& indicator, POINT anchor, bool middle, int slot) {
    const Indicator i = indicator; // a copy: a refresh may replace the module list meanwhile
    if (i.kind == Indicator::Drawer) { // the drawer button on the bar: opens the drawer under it, a second click closes it
        if (middle) return;
        tip.hideNow();
        if (drawerOpen) {
            closeDrawer();
        } else {
            drawerAnchored = true;
            drawerAnchorPt = anchor;
            openDrawer();
        }
        return;
    }
    if (!middle) { // opening something: no stale tooltip and no second popup next to it
        tip.hideNow();
        tipMuted = slot;
        closeDrawer();
    }
    if (middle) {
        if (i.kind == Indicator::Sound) {
            toggleVolumeMute();
            SetTimer(tray, IndicatorTimer, 30, nullptr); // redraw soon with the new state
        }
        if (i.kind == Indicator::Media) mediaService.send(media::Command::Next);
        if (i.kind == Indicator::Mic) toggleMic(false);
        return;
    }
    if (i.kind == Indicator::AgentPin) { // one session waiting for an answer: straight to its window; otherwise the card of this agent
        if (auto only = agents::onlyWaiting(agentstatus::records, i.agent)) {
            agentfiles::show(*only);
            return;
        }
        auto arguments = L"--config \"" + std::wstring(host.config) + L"\" --agent " + agentfiles::wide(i.agent) + L" --anchor " + std::to_wstring(anchor.x) + L" " + std::to_wstring(anchor.y);
        run(tray, L"NotNowAgents.exe", arguments.c_str());
        return;
    }
    if (i.kind == Indicator::Agents) { // the card of the sessions (NotNowAgents.exe) hangs under the icon, centred on it
        auto arguments = L"--config \"" + std::wstring(host.config) + L"\" --anchor " + std::to_wstring(anchor.x) + L" " + std::to_wstring(anchor.y);
        run(tray, L"NotNowAgents.exe", arguments.c_str());
        return;
    }
    if (i.kind == Indicator::Shelf) { // the shelf card opens next to the icon
        if (HWND shelf = shelfWindow()) {
            DWORD pid = 0;
            GetWindowThreadProcessId(shelf, &pid);
            AllowSetForegroundWindow(pid); // the card takes the keyboard when it opens from the icon
            PostMessageW(shelf, WM_APP + 1, (WPARAM)anchor.x, (LPARAM)anchor.y);
        }
        return;
    }
    if (i.kind == Indicator::Layout) {
        // Next installed layout for the focused window (the same request the language bar sends); the tray window
        // itself never takes the focus.
        if (auto foreground = GetForegroundWindow()) {
            HKL layouts[32];
            int count = GetKeyboardLayoutList(32, layouts);
            HKL current = GetKeyboardLayout(GetWindowThreadProcessId(foreground, nullptr));
            int at = 0;
            for (int k = 0; k < count; ++k)
                if ((UINT_PTR)layouts[k] == (UINT_PTR)current) at = k;
            if (count > 1) PostMessageW(foreground, WM_INPUTLANGCHANGEREQUEST, 0, (LPARAM)layouts[(at + 1) % count]);
        }
        SetTimer(tray, IndicatorTimer, 150, nullptr); // look again soon, then back to the slow poll
    } else {
        // The mixer, network and power flyouts open next to the module: pass where its open side is on screen.
        int x = anchor.x, y = anchor.y;
        if (i.kind == Indicator::Media) { // the player flyout: cover, title, progress and the buttons
            auto arguments = L"--media --config \"" + std::wstring(host.config) + L"\" --anchor " + std::to_wstring(x) + L" " + std::to_wstring(y);
            run(tray, L"NotNowQuick.exe", arguments.c_str());
            return;
        }
        if (i.kind == Indicator::System) { // the load meters: a click opens the Task Manager
            run(tray, L"taskmgr.exe");
            return;
        }
        if (i.kind == Indicator::Quick || i.kind == Indicator::Devices) { // its own flyout (the cards of the devices are in it): toggles tiles and sliders, not a card of the core
            auto arguments = L"--quick --config \"" + std::wstring(host.config) + L"\" --anchor " + std::to_wstring(x) + L" " + std::to_wstring(y);
            run(tray, L"NotNowQuick.exe", arguments.c_str());
            return;
        }
        command(host, i.kind == Indicator::Sound || i.kind == Indicator::Mic ? OpenSound : i.kind == Indicator::Network || i.kind == Indicator::Speed ? OpenNetwork : OpenPower,
                MAKELPARAM((short)x, (short)y));
    }
}
static void activateIndicator(int slot, bool middle) {
    if (slot < 0 || slot >= lead()) return;
    activateIndicatorAt(indicators[slot], flyoutPoint(slotStart(slot) + slotLength(slot) / 2), middle, slot);
}
