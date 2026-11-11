#pragma once
// Part of launcher.cpp: Direct2D drawing of glass search field, chip row, results list and keys
// ---- the search box of the glass launcher (textfield::Field drawn with Direct2D/DirectWrite) --------------------------
// Same place the native EDIT occupies (see WM_SIZE).
static RECT fieldRect() {
    RECT r;
    GetClientRect(window, &r);
    int h = MulDiv(30, dpi, 96), left = MulDiv(52, dpi, 96);
    return {left, (headerHeight() - h) / 2, r.right - MulDiv(124, dpi, 96), (headerHeight() - h) / 2 + h};
}
static IDWriteTextLayout* fieldLayout(float s, float height) {
    IDWriteTextFormat* format = nullptr;
    IDWriteTextLayout* layout = nullptr;
    if (!device.write || FAILED(device.write->CreateTextFormat(fontFace.c_str(), nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                                               DWRITE_FONT_STRETCH_NORMAL, 18.f * s, L"", &format)))
        return nullptr;
    format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    device.write->CreateTextLayout(field.text.c_str(), (UINT32)field.text.size(), format, 100000.f, height, &layout);
    render::release(format);
    return layout;
}
// Caret position in UTF-16 units for a point in client coordinates.
static size_t fieldPositionAt(int x, int y) {
    RECT fr = fieldRect();
    float s = dpi / 96.f;
    auto layout = fieldLayout(s, (float)(fr.bottom - fr.top));
    if (!layout) return field.caret;
    BOOL trailing = FALSE, inside = FALSE;
    DWRITE_HIT_TEST_METRICS m{};
    layout->HitTestPoint((float)(x - fr.left) + fieldScroll, (float)(y - fr.top), &trailing, &inside, &m);
    render::release(layout);
    size_t at = m.textPosition + (trailing ? m.length : 0);
    return std::min(at, field.text.size());
}
static float textWidth(const std::wstring& text, float size, DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL) {
    IDWriteTextFormat* format = nullptr;
    IDWriteTextLayout* layout = nullptr;
    float width = 0.f;
    if (device.write && SUCCEEDED(device.write->CreateTextFormat(fontFace.c_str(), nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"", &format))) {
        format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        if (SUCCEEDED(device.write->CreateTextLayout(text.c_str(), (UINT32)text.size(), format, 100000.f, 100.f, &layout))) {
            DWRITE_TEXT_METRICS metrics{};
            layout->GetMetrics(&metrics);
            width = metrics.widthIncludingTrailingWhitespace;
        }
    }
    render::release(layout);
    render::release(format);
    return width;
}
// Where the baseline of one line of `size` text falls when render::text centres it in a box `height` tall (DirectWrite
// centres the line box): two sizes drawn this way are put on one baseline by moving the smaller one by the difference.
static float centredBaseline(float size, DWRITE_FONT_WEIGHT weight, float height) {
    IDWriteTextFormat* format = nullptr;
    IDWriteTextLayout* layout = nullptr;
    float baseline = height / 2;
    if (device.write && SUCCEEDED(device.write->CreateTextFormat(fontFace.c_str(), nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"", &format)) &&
        SUCCEEDED(device.write->CreateTextLayout(L"Ag", 2, format, 1000.f, height, &layout))) {
        DWRITE_LINE_METRICS metrics{};
        UINT32 lines = 0;
        if (SUCCEEDED(layout->GetLineMetrics(&metrics, 1, &lines)) && lines) baseline = (height - metrics.height) / 2 + metrics.baseline;
    }
    render::release(layout);
    render::release(format);
    return baseline;
}
// The search hint that fits the box: the full sentence, a shorter one, then a word; an ellipsis only as the last resort.
static std::wstring placeholderFor(float room, float size) {
    std::wstring options[] = {tr::get(tr::SearchPlaceholder), tr::pick(L"Search apps and files", L"Найти программу или файл"),
                              tr::pick(L"Search apps", L"Найти программу"), tr::pick(L"Search", L"Поиск")};
    for (auto& option : options)
        if (textWidth(option, size) <= room) return option;
    return options[3];
}
// The key hints are "key — action" pieces joined by " · ": when the line is too long whole pieces go from the end, never half of one.
static std::wstring hintFor(const std::wstring& full, float room, float size) {
    if (textWidth(full, size) <= room) return full;
    const std::wstring joint = L" · ";
    std::vector<std::wstring> parts;
    for (size_t at = 0;;) {
        auto next = full.find(joint, at);
        parts.push_back(full.substr(at, next == std::wstring::npos ? next : next - at));
        if (next == std::wstring::npos) break;
        at = next + joint.size();
    }
    while (parts.size() > 1) {
        parts.pop_back();
        std::wstring text;
        for (size_t i = 0; i < parts.size(); ++i) text += (i ? joint : L"") + parts[i];
        if (textWidth(text, size) <= room) return text;
    }
    return parts[0];
}
static void drawField(ID2D1RenderTarget* rt, float s) {
    if (!glassOn || !fieldVisible) return;
    RECT fr = fieldRect();
    float width = (float)(fr.right - fr.left), height = (float)(fr.bottom - fr.top);
    auto layout = fieldLayout(s, height);
    if (!layout) return;
    float caretX = 0, caretY = 0;
    DWRITE_HIT_TEST_METRICS caret{};
    layout->HitTestTextPosition((UINT32)field.caret, FALSE, &caretX, &caretY, &caret);
    DWRITE_TEXT_METRICS total{};
    layout->GetMetrics(&total);
    float pad = 2 * s;
    if (total.widthIncludingTrailingWhitespace <= width - pad) fieldScroll = 0;
    else {
        if (caretX - fieldScroll > width - pad) fieldScroll = caretX - (width - pad);
        if (caretX - fieldScroll < 0) fieldScroll = caretX;
        fieldScroll = std::clamp(fieldScroll, 0.f, std::max(0.f, total.widthIncludingTrailingWhitespace - (width - pad)));
    }
    rt->PushAxisAlignedClip(D2D1::RectF((float)fr.left, (float)fr.top, (float)fr.right, (float)fr.bottom), D2D1_ANTIALIAS_MODE_ALIASED);
    float ox = fr.left - fieldScroll, oy = (float)fr.top;
    if (field.hasSelection()) {
        UINT32 count = 0;
        layout->HitTestTextRange((UINT32)field.begin(), (UINT32)(field.end() - field.begin()), 0, 0, nullptr, 0, &count);
        std::vector<DWRITE_HIT_TEST_METRICS> boxes(count);
        if (count && SUCCEEDED(layout->HitTestTextRange((UINT32)field.begin(), (UINT32)(field.end() - field.begin()), 0, 0, boxes.data(), count, &count)))
            for (auto& b : boxes)
                render::fillRound(rt, D2D1::RectF(ox + b.left, oy + b.top, ox + b.left + b.width, oy + b.top + b.height), 3 * s,
                                  render::color(theme.accent, .38f));
    }
    if (field.text.empty()) {
        // the hint starts a little right of the caret, which blinks at the very left of the empty box
        RECT hint = fr;
        hint.left += (LONG)std::lround(5 * s);
        render::text(rt, device.write, placeholderFor(width - pad - 5 * s, ui::font::scaled(18) * s), hint, fontFace.c_str(), ui::font::scaled(18) * s, DWRITE_FONT_WEIGHT_NORMAL, render::color(theme.fg, soft(.45f)));
    } else {
        ID2D1SolidColorBrush* ink = nullptr;
        rt->CreateSolidColorBrush(render::color(theme.fg), &ink);
        if (ink) rt->DrawTextLayout(D2D1::Point2F(ox, oy), layout, ink, D2D1_DRAW_TEXT_OPTIONS_NONE);
        render::release(ink);
    }
    bool blinkOn = ((GetTickCount64() - fieldInput) / 530) % 2 == 0;
    if (blinkOn && GetFocus() == window && !field.hasSelection()) {
        float h = caret.height > 0 ? caret.height : 22 * s, y = caret.height > 0 ? caretY : (height - h) / 2;
        render::fillRound(rt, D2D1::RectF(ox + caretX, oy + y, ox + caretX + std::max(1.5f, 1.5f * s), oy + y + h), 0, render::color(theme.fg));
    }
    rt->PopAxisAlignedClip();
    render::release(layout);
}
static bool drawDirect() {
    ID2D1RenderTarget* rt = flyout.on ? (ID2D1RenderTarget*)flyout.begin(device, window, glassOpacity, theme.bg, dpi / 96.f) : target.begin(device, window);
    if (!rt) return false;
    RECT r;
    GetClientRect(window, &r);
    if (settingsPage.active) {
        settingsPage.cardDrawn = flyout.on;
        settingsPage.draw(rt, r);
        endTarget();
        return true;
    }
    bool returning = settingsPage.returning && settingsPage.transition < 1.f;
    if (returning) {
        auto amount = ui::ease(settingsPage.transition);
        rt->SetTransform(D2D1::Matrix3x2F::Translation((1 - amount) * ui::space::Large * dpi / 96.f, 0));
        rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                           D2D1::IdentityMatrix(), amount, nullptr, D2D1_LAYER_OPTIONS_INITIALIZE_FOR_CLEARTYPE), nullptr);
    }
    float s = dpi / 96.f;
    auto face = fontFace.c_str();
    auto write = device.write;
    if (!flyout.on) rt->Clear(render::color(theme.bg));
    // Search glyph left of the edit box, divider under the header.
    ID2D1SolidColorBrush* muted = nullptr;
    rt->CreateSolidColorBrush(render::color(theme.fg, .55f), &muted);
    if (muted) {
        float cx = 30 * s, cy = headerHeight() / 2.f - 1 * s;
        rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 7 * s, 7 * s), muted, 1.8f * s);
        rt->DrawLine(D2D1::Point2F(cx + 5 * s, cy + 5 * s), D2D1::Point2F(cx + 10 * s, cy + 10 * s), muted, 1.8f * s);
    }
    render::release(muted);
    drawField(rt, s);
    RECT badge{r.right - (LONG)(110 * s), (LONG)(20 * s), r.right - (LONG)(20 * s), headerHeight() - (LONG)(20 * s)};
    render::fillRound(rt, render::rect(badge), ui::radius::Chip * s, render::color(theme.fg, .06f));
    render::text(rt, write, hotkeyLabel, badge, face, ui::font::Label * s,
                 DWRITE_FONT_WEIGHT_MEDIUM, render::color(theme.fg, soft(.7f)), DWRITE_TEXT_ALIGNMENT_CENTER);
    render::fillRound(rt, D2D1::RectF(0, (float)headerHeight(), (float)r.right, headerHeight() + 1.f), 0,
                      render::color(theme.fg, .08f));
    auto shadeAt = [&](float amount, const D2D1_RECT_F& box, float rad) { // the dark layer of a held element
        if (amount > .001f) render::fillRound(rt, box, rad, render::color(RGB(0, 0, 0), motion::pressDark(amount)));
    };
    for (int i = 0; i < (int)tabs.size(); ++i) {
        auto chip = tabRect(i);
        bool on = i == tab;
        if (i == 0) // the pill glides between tabs
            render::fillRound(rt, ui::pressedBox(D2D1::RectF(tabX, (float)chip.top, tabX + tabW, (float)chip.bottom), press.of(tab), s),
                              ui::radius::Chip * s, render::color(theme.accent, .18f));
        shadeAt(press.of(i), ui::pressedBox(render::rect(chip), press.of(i), s), ui::radius::Chip * s);
        if (i == renameTab) // the name is being typed: the chip becomes an input
            render::strokeRound(rt, render::rect(chip), ui::radius::Chip * s, render::color(theme.accent, .8f), 1.5f * s);
        render::text(rt, write, tabShownLabel(i, chip.right - chip.left), chip, face, ui::font::scaled(12.5f) * s, on ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_MEDIUM,
                     on ? render::color(theme.accent) : render::color(theme.fg, soft(.72f)), DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    auto query = searchFold(queryText());
    int top = listTop();
    int scrolled = (int)lroundf(scrollPos * row);
    int listBottom = std::min<int>(top + maxResults * row, r.bottom - footerHeight());
    auto row_ = [&](int i) { return RECT{(LONG)(8 * s), top + i * row - scrolled, r.right - (LONG)(8 * s), top + (i + 1) * row - scrolled}; };
    // clarity: the selection bar is solid accent; `lit` (0..1, how much of the row it covers) turns that row's ink white
    float lit = 0.f;
    auto litInk = [&](D2D1_COLOR_F normal) -> D2D1_COLOR_F {
        if (lit <= 0.f) return normal;
        auto on = render::color(skin::onAccent(theme.accent), normal.a);
        return D2D1::ColorF(normal.r + (on.r - normal.r) * lit, normal.g + (on.g - normal.g) * lit, normal.b + (on.b - normal.b) * lit, normal.a);
    };
    auto icon = [&](const RECT& line, const std::wstring& glyph, bool action, const std::wstring& appTarget = {}) {
        float size = 36 * s, x = line.left + 12 * s, y = (line.top + line.bottom - size) / 2;
        auto box = D2D1::RectF(x, y, x + size, y + size);
        if (!appTarget.empty())
            if (auto bitmap = iconBitmap(rt, appTarget)) {
                // [launcher] iconShape: as they are, or clipped to a corner radius (round / square / custom). An icon with a solid
                // white or black square background is the usual reason to ask for it.
                ID2D1BitmapBrush* brush = nullptr;
                auto bitmapSize = bitmap->GetSize();
                if (iconCorner >= 0 && bitmapSize.width > 0 && bitmapSize.height > 0 &&
                    SUCCEEDED(rt->CreateBitmapBrush(bitmap, D2D1::BitmapBrushProperties(D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR), &brush)) && brush) {
                    brush->SetTransform(D2D1::Matrix3x2F::Scale((box.right - box.left) / bitmapSize.width, (box.bottom - box.top) / bitmapSize.height) *
                                        D2D1::Matrix3x2F::Translation(box.left, box.top));
                    rt->FillRoundedRectangle(D2D1::RoundedRect(box, iconCorner * size, iconCorner * size), brush);
                    brush->Release();
                } else
                    rt->DrawBitmap(bitmap, box, 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                return;
            }
        bool system = appTarget.rfind(L"ms-settings:", 0) == 0;
        float tile = iconCorner >= 0 ? iconCorner * size : ui::radius::Button * s; // the tiles without an icon follow the same shape
        render::fillRound(rt, box, tile, litInk(action ? render::color(theme.accent, .12f) : render::color(theme.fg, .05f)));
        render::strokeRound(rt, box, tile, litInk(render::color(theme.fg, .10f)), 1.f);
        // NotNow Shell's own actions get a vector glyph instead of a letter.
        if ((action || system) && glyphs::draw(rt, device.d2dFactory, glyphs::kindOf(appTarget), box, s,
                                                 litInk(action ? render::color(theme.accent) : render::color(theme.fg, .85f))))
            return;
        RECT g{(LONG)x, (LONG)y, (LONG)(x + size), (LONG)(y + size)};
        render::text(rt, write, glyph, g, face, ui::font::scaled(15) * s, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                     litInk(action ? render::color(theme.accent) : render::color(theme.fg, .85f)), DWRITE_TEXT_ALIGNMENT_CENTER);
    };
    rt->PushAxisAlignedClip(D2D1::RectF(0, (float)top, (float)r.right, (float)listBottom), D2D1_ANTIALIAS_MODE_ALIASED);
    float barTop = top + selY - scrolled;
    if (!results.empty()) // the selection bar glides between rows
        render::fillRound(rt, ui::pressedBox(D2D1::RectF(8 * s, barTop, r.right - 8 * s, barTop + row), press.of(PressResult + selected), s), ui::radius::Row * s,
                          render::color(theme.accent, clarityLook ? 1.f : .14f));
    for (size_t i = 0; i < results.size(); ++i) {
        auto& app = entry(results[i]);
        auto line = row_((int)i);
        if (line.bottom < top || line.top > listBottom) continue;
        { float held = press.of(PressResult + (int)i); shadeAt(held, ui::pressedBox(render::rect(line), held, s), ui::radius::Row * s); }
        lit = clarityLook ? std::clamp((std::min((float)line.bottom, barTop + row) - std::max((float)line.top, barTop)) / row, 0.f, 1.f) : 0.f;
        if (!app.special) requestIcon(app.target);
        bool action = app.special || app.target.rfind(L"action:", 0) == 0;
        icon(line, app.special == 1 ? L"=" : app.special == 2 ? L"↗" : app.special == 3 ? L"…" : app.special == 6 ? app.target : app.special >= 4 ? L"✎" : app.name.empty() ? L"?" : std::wstring(1, (wchar_t)towupper(app.name[0])), action,
             app.special ? std::wstring() : app.target);
        int textLeft = line.left + (LONG)(62 * s), textRight = line.right - (LONG)(16 * s);
        auto subtitle = (app.file || app.special) ? app.detail : std::wstring(app.pinned ? tr::pick(L"Pinned · ", L"Закреплено · ") : app.hidden ? tr::pick(L"Hidden · ", L"Скрыто · ") : L"") + (app.category == CatGames ? tr::get(tr::KindGame) : kindOf(app.target));
        // A plain "Application" under nearly every row says nothing: such a row shows its name alone. Every row has one
        // line: the name centred in the row, the kind or path after it in small dim text on the same baseline, so the
        // names of all rows sit on one line whether a row has a kind or not.
        bool plain = subtitle.empty() || subtitle == tr::get(tr::KindApp);
        RECT name{textLeft, line.top, textRight, line.bottom};
        float nameSize = ui::font::scaled(15) * s, kindSize = ui::font::scaled(12) * s;
        if (!plain) {
            float room = (float)(textRight - textLeft), gap = 10 * s;
            float nameWide = textWidth(app.name, nameSize, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 2 * s; // highlighted letters are semibold
            float kindWide = textWidth(subtitle, kindSize);
            float nameRoom = std::min(nameWide, std::max(room * .6f, room - kindWide - gap));
            name.right = textLeft + (LONG)std::ceil(nameRoom);
            float height = (float)(line.bottom - line.top);
            LONG drop = (LONG)std::lround(centredBaseline(nameSize, DWRITE_FONT_WEIGHT_MEDIUM, height) - centredBaseline(kindSize, DWRITE_FONT_WEIGHT_NORMAL, height));
            RECT kind{name.right + (LONG)gap, line.top + drop, textRight, line.bottom + drop};
            if (kind.right - kind.left > (LONG)(24 * s))
                render::text(rt, write, subtitle, kind, face, kindSize, DWRITE_FONT_WEIGHT_NORMAL, litInk(render::color(theme.fg, soft(.7f))));
        }
        drawName(rt, app.name, app.folded, query, name, nameSize, litInk(render::color(theme.fg)), litInk(render::color(theme.accent)));
    }
    lit = 0.f;
    rt->PopAxisAlignedClip();
    if (results.empty()) {
        auto line = row_(0);
        auto typed = queryText();
        bool noMatch = tabKind() == CatAll && !typed.empty(); // the typed text can still be run as a command
        icon(line, noMatch ? L"∅" : tabKind() == CatAll ? L"›" : L"∅", false);
        RECT label{line.left + (LONG)(62 * s), line.top, line.right - (LONG)(12 * s), line.bottom};
        if (noMatch) {
            int middle = (line.top + line.bottom) / 2;
            RECT name{label.left, line.top + (LONG)(7 * s), label.right, middle + (LONG)(3 * s)};
            RECT kind{label.left, middle + (LONG)(1 * s), label.right, line.bottom - (LONG)(7 * s)};
            render::text(rt, write, tr::get(tr::NoMatchTitle), name, face, ui::font::scaled(15) * s, DWRITE_FONT_WEIGHT_MEDIUM, render::color(theme.fg, .9f));
            render::text(rt, write, tr::format(tr::get(tr::RunQuoted), typed), kind, face, ui::font::scaled(12) * s, DWRITE_FONT_WEIGHT_NORMAL,
                         render::color(theme.fg, soft(.65f)));
        } else
            render::text(rt, write,
                         tabKind() != CatAll ? emptyTabText()
                                       : std::wstring(scanning ? tr::get(tr::Indexing) : tr::get(tr::TypeToSearch)),
                         label, face, ui::font::scaled(15) * s, DWRITE_FONT_WEIGHT_MEDIUM, render::color(theme.fg, .8f));
    }
    RECT footer{(LONG)(20 * s), r.bottom - footerHeight(), r.right - (LONG)(20 * s), r.bottom};
    render::fillRound(rt, D2D1::RectF(0, (float)footer.top, (float)r.right, footer.top + 1.f), 0,
                      render::color(theme.fg, .08f));
    auto power = powerRect(r), gear = gearRect(r), terminal = terminalRect(r), plus = plusRect(r);
    footer.right = plus.left - (LONG)(8 * s);
    auto plusBox = ui::pressedBox(render::rect(plus), press.of(PressPlus), s);
    bool plusFull = tabsFull();
    render::fillRound(rt, plusBox, ui::radius::Button * s, render::color(theme.fg, plusFull ? .02f : .04f + .10f * plusHot));
    shadeAt(press.of(PressPlus), plusBox, ui::radius::Button * s);
    glyphs::draw(rt, device.d2dFactory, glyphs::Kind::NewTab, plusBox, s * .8f,
                 plusFull ? render::color(theme.fg, .3f)
                 : plusHot > .01f ? render::color(theme.accent, .7f + .3f * plusHot) : render::color(theme.fg, soft(.72f)));
    auto tbox = ui::pressedBox(render::rect(terminal), press.of(PressTerminal), s);
    render::fillRound(rt, tbox, ui::radius::Button * s, render::color(theme.fg, .04f + .10f * terminalHot));
    shadeAt(press.of(PressTerminal), tbox, ui::radius::Button * s);
    glyphs::draw(rt, device.d2dFactory, glyphs::Kind::Terminal, tbox, s * .8f,
                 terminalHot > .01f ? render::color(theme.accent, .7f + .3f * terminalHot) : render::color(theme.fg, soft(.72f)));
    auto gbox = ui::pressedBox(render::rect(gear), press.of(PressGear), s);
    render::fillRound(rt, gbox, ui::radius::Button * s, render::color(theme.fg, .04f + .10f * gearHot));
    shadeAt(press.of(PressGear), gbox, ui::radius::Button * s);
    glyphs::draw(rt, device.d2dFactory, glyphs::Kind::Settings, gbox, s * .8f,
                 gearHot > .01f ? render::color(theme.accent, .7f + .3f * gearHot) : render::color(theme.fg, soft(.72f)));
    render::text(rt, write, hintFor(hintText(), (float)(footer.right - footer.left), ui::font::scaled(12) * s), footer, face,
                 ui::font::scaled(12) * s, DWRITE_FONT_WEIGHT_NORMAL, render::color(theme.fg, soft(.7f)));
    // Power button: soft square that lights up under the pointer (and while its menu is open).
    auto pbox = ui::pressedBox(render::rect(power), press.of(PressPower), s);
    render::fillRound(rt, pbox, ui::radius::Button * s, render::color(theme.fg, .04f + .10f * powerHot));
    shadeAt(press.of(PressPower), pbox, ui::radius::Button * s);
    glyphs::draw(rt, device.d2dFactory, glyphs::Kind::Power, pbox, s * .8f,
                 powerHot > .01f ? render::color(theme.accent, .7f + .3f * powerHot) : render::color(theme.fg, soft(.72f)));
    if (returning) { rt->PopLayer(); rt->SetTransform(D2D1::Matrix3x2F::Identity()); }
    endTarget();
    return true;
}
// The launcher's own keys (category, close, run, result menu, refresh, selection): shared by the native EDIT and the glass search box.
static bool launcherKey(UINT a) {
    bool ctrl = GetKeyState(VK_CONTROL) < 0;
    if (renameTab >= 0) {
        if (a == VK_RETURN || a == VK_TAB) { commitRename(); return true; }
        if (a == VK_ESCAPE) { cancelRename(); return true; }
        if (a == VK_UP || a == VK_DOWN) return true;
    }
    int tabCount = (int)tabs.size();
    if (a == VK_TAB || (ctrl && a >= '1' && a < (UINT)('1' + tabCount))) {
        tab = a == VK_TAB ? (tab + (GetKeyState(VK_SHIFT) < 0 ? tabCount - 1 : 1)) % tabCount : (int)(a - '1');
        filter();
        return true;
    }
    if (a == VK_ESCAPE) {
        hideWindow();
        return true;
    }
    if (ctrl && (a == 'T' || a == VK_OEM_COMMA || a == 'P')) { // the footer buttons from the keyboard: +, terminal, gear, power
        RECT client;
        GetClientRect(window, &client);
        if (a == 'T' && GetKeyState(VK_SHIFT) < 0) openTerminal(false);
        else if (a == 'T') plusPressed();
        else if (a == 'P') powerMenu(powerRect(client));
        else settingsMenu(gearRect(client));
        return true;
    }
    if (a == VK_RETURN) {
        execute();
        return true;
    }
    if (a == VK_APPS || (a == VK_F10 && GetKeyState(VK_SHIFT) < 0)) { // the keyboard way to the result's menu
        RECT box{};
        GetWindowRect(window, &box);
        POINT at{box.left + MulDiv(60, dpi, 96), box.top + listTop() + (selected - scroll + 1) * row};
        appMenu(results.empty() ? SIZE_MAX : (size_t)selected, at);
        return true;
    }
    if (a == VK_F5) {
        indexed = false;
        indexApps();
        filter();
        return true;
    }
    if (a == VK_DOWN || a == VK_UP) {
        if (!results.empty())
            selected = (selected + (a == VK_DOWN ? 1 : (int)results.size() - 1)) % (int)results.size();
        ensureVisible();
        animKick();
        InvalidateRect(window, nullptr, FALSE);
        return true;
    }
    return false;
}
