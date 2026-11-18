#pragma once
// Part of onboarding.cpp: settings actions and painting (included inside the anonymous namespace)
// ---- settings ---------------------------------------------------------------------------------------------------------
void writeSetting(size_t j, const std::wstring& value) {
    if (j >= fields.size() || value == values[j]) return;
    if (onboarding::apply(config.c_str(), *fields[j], value)) {
        values[j] = value;
        saveFailed = false;
        ++saves;
        notifyCore();
        auto label = settingTitle(*fields[j]) + L": " + (fields[j]->kind == preferences::Kind::Toggle ? (value == L"1" ? pick(L"on", L"включено") : pick(L"off", L"выключено")) : shown(*fields[j], value));
        SetWindowTextW(buttons[SettingBase + (int)j], label.c_str());
        if (fields[j]->section == L"appearance" || fields[j]->section == L"windows") retheme();
    } else
        saveFailed = true;
    publish();
    InvalidateRect(buttons[SettingBase + (int)j], nullptr, FALSE);
    InvalidateRect(window, nullptr, FALSE);
}
// `arg`: number: +1 / -1; choice: option index + 1 (0 opens the list, which is what a click does).
void activate(int id, int arg) {
    size_t j = id - SettingBase;
    if (j >= fields.size()) return;
    auto& f = *fields[j];
    if (f.kind == preferences::Kind::Toggle)
        writeSetting(j, values[j] == L"1" ? L"0" : L"1");
    else if (f.kind == preferences::Kind::Number) {
        if (arg) writeSetting(j, stepped(f, values[j], arg > 0 ? 1 : -1));
    } else if (f.kind == preferences::Kind::Font) {
        if (arg) return;
        auto fonts = fontFamilies();
        auto current = values[j].empty() ? L"Segoe UI" : values[j];
        if (std::find(fonts.begin(), fonts.end(), current) == fonts.end()) fonts.push_back(current);
        std::vector<ui::MenuItem> items;
        for (size_t i = 0; i < fonts.size(); ++i) {
            ui::MenuItem item;
            item.id = (int)i + 1;
            item.label = fonts[i];
            if (fonts[i] == current) item.detail = L"✓";
            items.push_back(item);
        }
        RECT at{};
        GetWindowRect(buttons[id], &at);
        ui::MenuPlacement where;
        where.at = POINT{at.left, at.bottom + px(4)};
        int chosen = ui::popup(device, style, window, items, where);
        if (chosen > 0 && chosen <= (int)fonts.size()) {
            writeSetting(j, fonts[chosen - 1]);
        }
    } else if (f.section == L"appearance" && f.key == L"palette") {
        if (arg) return;
        auto packs = availableThemePacks();
        int activePack = -1;
        for (size_t i = 0; i < packs.size(); ++i) {
            if (!packs[i].problem.empty() || packs[i].changes.empty()) continue;
            bool all = true;
            for (const auto& c : packs[i].changes) {
                auto val = ini(config.c_str(), c.section.c_str(), c.key.c_str(), L"");
                if (!themepack::sameAsTheme(c.section, c.key, val, c.value)) { all = false; break; }
            }
            if (all) { activePack = (int)i; break; }
        }

        struct ThemeOption {
            bool isPack = false;
            std::wstring preset;
            size_t packIndex = 0;
        };
        std::vector<ThemeOption> themeOpts;
        std::vector<ui::MenuItem> items;

        auto addPreset = [&](const wchar_t* code, const std::wstring& name) {
            ThemeOption opt;
            opt.isPack = false;
            opt.preset = code;
            themeOpts.push_back(opt);
            ui::MenuItem it;
            it.id = (int)themeOpts.size();
            it.label = name;
            if (activePack < 0 && values[j] == code) it.detail = L"✓";
            items.push_back(it);
        };

        addPreset(L"aether", L"NotNow Shell Dark");
        addPreset(L"light", L"NotNow Shell Light");
        addPreset(L"material", tr::pick(L"Material (wallpaper)", L"Material (по обоям)"));
        addPreset(L"clarity", L"Liquid");

        for (size_t i = 0; i < packs.size(); ++i) {
            if (!packs[i].problem.empty() || packs[i].changes.empty()) continue;
            ThemeOption opt;
            opt.isPack = true;
            opt.packIndex = i;
            themeOpts.push_back(opt);
            ui::MenuItem it;
            it.id = (int)themeOpts.size();
            it.label = packs[i].shownName(tr::russian());
            if (activePack == (int)i) it.detail = L"✓";
            items.push_back(it);
        }

        RECT at{};
        GetWindowRect(buttons[id], &at);
        ui::MenuPlacement where;
        where.at = POINT{at.left, at.bottom + px(4)};
        int chosen = ui::popup(device, style, window, items, where);
        if (chosen > 0 && chosen <= (int)themeOpts.size()) {
            const auto& opt = themeOpts[chosen - 1];
            if (!opt.isPack) {
                if (opt.preset == L"aether") {
                    writeConfigValue(config.c_str(), L"appearance", L"palette", L"aether");
                    writeConfigValue(config.c_str(), L"appearance", L"background", L"181B24");
                    writeConfigValue(config.c_str(), L"appearance", L"foreground", L"C6D0F5");
                    writeConfigValue(config.c_str(), L"appearance", L"accent", L"8CAAEE");
                    writeConfigValue(config.c_str(), L"appearance", L"muted", L"8B91AD");
                } else {
                    writeConfigValue(config.c_str(), L"appearance", L"palette", opt.preset.c_str());
                }
            } else {
                const auto& pack = packs[opt.packIndex];
                auto current = [&](const wchar_t* section, const wchar_t* key) { return ini(config.c_str(), section, key, L""); };
                for (const auto& ch : themepack::forCurrent(pack.changes, current)) { // the user's tray widgets on the bar stay
                    writeConfigValue(config.c_str(), ch.section.c_str(), ch.key.c_str(), ch.value.c_str());
                }
            }
            values[j] = opt.isPack ? L"custom" : opt.preset;
            saveFailed = false;
            ++saves;
            notifyCore();
            retheme();
            publish();
        }
    } else if (f.kind == preferences::Kind::Choice || f.kind == preferences::Kind::Preset) {
        if (arg > 0 && arg <= (int)f.options.size()) {
            writeSetting(j, f.options[arg - 1]);
            return;
        }
        if (arg) return;
        std::vector<ui::MenuItem> items;
        for (size_t i = 0; i < f.options.size(); ++i) {
            ui::MenuItem item;
            item.id = (int)i + 1;
            item.label = preferences::choiceLabel(f, f.options[i]);
            if (f.options[i] == values[j]) item.detail = L"✓";
            items.push_back(item);
        }
        RECT at{};
        GetWindowRect(buttons[id], &at);
        ui::MenuPlacement where;
        where.at = POINT{at.left, at.bottom + px(4)};
        int chosen = ui::popup(device, style, window, items, where);
        if (chosen > 0 && chosen <= (int)f.options.size()) writeSetting(j, f.options[chosen - 1]);
    }
}
void openSettings(int group) {
    if (auto core = FindWindowW(L"NotNow.Controller", nullptr)) PostMessageW(core, EV_COMMAND, ShowSettings, group >= 0 ? group + 1 : 0);
}
void command(int id) {
    if (id >= NavBase && id < NavBase + pageCount()) {
        showPage(id - NavBase);
        return;
    }
    if (isSetting(id)) {
        int arg = 0;
        size_t j = id - SettingBase;
        if (j < fields.size() && fields[j]->kind == preferences::Kind::Number) { // a click on the left or right part of the stepper
            POINT at{};
            RECT r{};
            GetCursorPos(&at);
            GetWindowRect(buttons[id], &r);
            arg = at.x < r.left + (r.right - r.left) / 3 ? -1 : at.x > r.right - (r.right - r.left) / 3 ? 1 : 0;
        }
        activate(id, arg);
        return;
    }
    switch (id) {
        case FooterNext:
            if (auto action = pageAction()) { // the switch of the page, then the button becomes "Next"
                for (size_t j = 0; j < fields.size(); ++j)
                    if (fields[j]->section == action->section && fields[j]->key == action->key) writeSetting(j, L"1");
                updateFooter();
                InvalidateRect(buttons[FooterNext], nullptr, FALSE);
            } else if (!sectionOf(page)) showPage(FirstSection);
            else if (page + 1 < pageCount()) showPage(page + 1);
            else requestClose();
            break;
        case FooterClose: requestClose(); break;
        case PageSettings:
            if (auto s = sectionOf(page)) openSettings(s->settings);
            break;
        case AllSettings: openSettings(-1); break;
    }
}

// ---- painting ---------------------------------------------------------------------------------------------------------
void drawScrollbar(const ui::Canvas& c, const RECT& view, int scroll, int content) {
    if (content <= view.bottom) return;
    float track = (float)view.bottom - 2 * px(4), thumb = std::max((float)px(24), track * view.bottom / content);
    float top = px(4) + (track - thumb) * scroll / std::max(1, content - (int)view.bottom);
    c.fill(D2D1::RectF((float)view.right - px(6), top, (float)view.right - px(2), top + thumb), 2.f, c.fg(.28f));
}
// A row of the page list: the same row as in the settings window (fill and a short accent bar on the chosen one, an accent-tinted plaque).
void drawNavButton(const ui::Canvas& c, int p, D2D1_RECT_F full, const ui::State& state) {
    bool active = p == page;
    float plate = 26 * style.s, pad = style.px(ui::space::Medium);
    ui::row(c, full, pageName(p), L"", nullptr, active, state, false, plate + pad);
    auto box = ui::pressedBox(full, state.press(), style.s);
    float cy = (box.top + box.bottom) / 2.f, left = box.left + pad;
    auto square = D2D1::RectF(left, cy - plate / 2, left + plate, cy + plate / 2);
    bool solid = style.filled(active); // clarity: the chosen row is a solid accent bar, its symbol is drawn in the on-accent colour
    c.fill(square, ui::radius::Row, solid ? c.onAccent(ui::alpha::OnAccentTile) : c.accent(ui::alpha::Selection));
    RECT inner{(LONG)square.left, (LONG)square.top, (LONG)square.right, (LONG)square.bottom};
    D2D1_COLOR_F ink = solid ? c.onAccent() : c.accent();
    std::wstring code = p == WelcomePage ? L"" : p == NewsPage ? L"" : sectionOf(p)->glyph;
    if (iconsKnown && !code.empty()) render::text(c.rt, c.write, code, inner, iconFace.c_str(), 14 * style.s, DWRITE_FONT_WEIGHT_NORMAL, ink, DWRITE_TEXT_ALIGNMENT_CENTER);
    else render::text(c.rt, c.write, pageName(p).substr(0, 1), inner, style.face.c_str(), 12 * style.s, DWRITE_FONT_WEIGHT_SEMI_BOLD, ink, DWRITE_TEXT_ALIGNMENT_CENTER);
    if (active && !style.filled(true)) { // Windows 11: a short accent bar at the left edge of the chosen row
        float bar = style.px(3), height = style.px(16), edge = box.left + style.px(1);
        c.fill(D2D1::RectF(edge, cy - height / 2, edge + bar, cy + height / 2), 2, c.accent());
    }
    if (p == NewsPage && unreadNews())
        render::fillRound(c.rt, D2D1::RectF(box.right - px(20), cy - px(4), box.right - px(12), cy + px(4)), px(4), c.accent());
    if (state.focus) c.stroke(box, ui::radius::Row, render::color(style.accent, .9f), 1.5f);
}
void drawSetting(const ui::Canvas& c, size_t j, D2D1_RECT_F box, const ui::State& state) {
    if (j >= fields.size()) return;
    auto& f = *fields[j];
    if (f.kind == preferences::Kind::Toggle) {
        ui::toggle(c, box, values[j] == L"1", state);
        return;
    }
    auto edge = state.focus ? c.accent(.9f) : c.fg(ui::alpha::FieldBorder + .1f * state.hot);
    c.fill(box, ui::radius::Field, render::color(style.field));
    c.stroke(box, ui::radius::Field, edge, state.focus ? 1.5f : 1.f);
    float cy = (box.top + box.bottom) / 2, pad = px(14);
    if (f.kind == preferences::Kind::Number) {
        int low = f.low, high = f.high, now = _wtoi(values[j].c_str());
        ui::chevron(c, box.left + pad, cy, false, c.fg(now > low ? .8f : .25f));
        ui::chevron(c, box.right - pad, cy, true, c.fg(now < high ? .8f : .25f));
        c.text(values[j], RECT{(LONG)box.left, (LONG)box.top, (LONG)box.right, (LONG)box.bottom}, ui::font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg(), DWRITE_TEXT_ALIGNMENT_CENTER);
        return;
    }
    c.text(shown(f, values[j]), RECT{(LONG)(box.left + px(12)), (LONG)box.top, (LONG)(box.right - px(32)), (LONG)box.bottom}, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg());
    float cx = box.right - px(16), a = 3.5f * style.s; // a small down chevron
    c.line(D2D1::Point2F(cx - a, cy - a * .5f), D2D1::Point2F(cx, cy + a * .5f), c.fg(.7f), 1.5f * style.s);
    c.line(D2D1::Point2F(cx, cy + a * .5f), D2D1::Point2F(cx + a, cy - a * .5f), c.fg(.7f), 1.5f * style.s);
}
void drawButton(ID2D1RenderTarget* rt, int id, RECT bounds, bool focus) {
    ui::Canvas c{rt, device.write, style};
    HWND h = buttons[id];
    ui::State state = ui::NativeButton::read(h, focus, !IsWindowEnabled(h));
    auto box = render::rect(bounds);
    c.fill(box, 0, render::color(isSetting(id) ? style.bg : style.chrome)); // the colour behind the control: a setting sits on a card, the rest on the window (a different one shows as a box around it)
    ui::FadeLayers layers(rt);
    if ((isSetting(id) || id == PageSettings) && fade < .999f) layers.row(incoming(), 0, 0); // row() also sets the transform: only when there is something to fade
    else if ((isSetting(id) || id == PageSettings) && pageAge < revealEnd) layers.row(ui::ease(std::clamp((pageAge - (revealEnd - .5f)) / .35f, 0.f, 1.f)), 0, 0); // the controls come in with the last pieces of their page
    if (id >= NavBase && id < NavBase + pageCount()) drawNavButton(c, id - NavBase, box, state);
    else if (isSetting(id)) drawSetting(c, id - SettingBase, box, state);
    else ui::button(c, box, title(h), id == FooterNext ? ui::Kind::Primary : ui::Kind::Normal, state);
    layers.end();
}
void paintNav(ID2D1RenderTarget* rt) {
    RECT r{};
    GetClientRect(navView, &r);
    ui::Canvas c{rt, device.write, style};
    rt->Clear(render::color(style.chrome));
    for (auto& e : nav)
        if (e.page < 0)
            c.text(e.text, RECT{px(8) + (int)style.px(ui::space::Medium), e.y - navScroll, r.right - px(10), e.y - navScroll + e.h}, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg(ui::alpha::TextDim));
    drawScrollbar(c, r, navScroll, navContent);
}
void paintBody(ID2D1RenderTarget* rt) {
    ui::Canvas c{rt, device.write, style};
    rt->Clear(render::color(style.chrome));
    if (oldPage && fade < .999f) { // the leaving page: fades and drifts away
        float left = outgoingLeft();
        if (left > .01f) {
            D2D1_SIZE_F size = oldPage->GetSize();
            float dx = -slideDir * (1.f - left) * SlideDip * style.s;
            rt->DrawBitmap(oldPage, D2D1::RectF(dx, 0, dx + size.width, size.height), left);
        }
    }
    ui::FadeLayers layers(rt);
    if (fade < .999f) layers.row(incoming(), slideDir * (1.f - incoming()) * SlideDip * style.s, 0);
    bool pieces = pageAge < revealEnd && !ui::reducedMotion() && bodyScroll == 0;
    if (pieces && !revealBitmap) snapshotReveal(rt);
    if (pieces && revealBitmap && !revealRects.empty()) drawRevealPieces(rt);
    else flow(&c);
    layers.end();
    drawScrollbar(c, bodyClient(), bodyScroll, bodyContent);
}
void paintMain(ID2D1RenderTarget* rt) {
    RECT r{};
    GetClientRect(window, &r);
    ui::Canvas c{rt, device.write, style};
    rt->Clear(render::color(style.chrome));
    auto s = searchRect();
    ui::field(c, render::rect(s), GetFocus() == searchBox);
    if (iconsKnown) // the magnifier left of the text, as in the settings window
        render::text(c.rt, c.write, L"", RECT{s.left + px(6), s.top, s.left + px(34), s.bottom}, iconFace.c_str(), 13 * style.s, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim), DWRITE_TEXT_ALIGNMENT_CENTER);
    c.fill(D2D1::RectF((float)navWidth() - 1, 0, (float)navWidth(), (float)r.bottom), 0, c.fg(ui::alpha::Border));
    int base = r.bottom - footerHeight(), left = navWidth() + px(24);
    ui::divider(c, (float)navWidth(), (float)r.right, (float)base);
    std::wstring note;
    D2D1_COLOR_F ink = c.fg(ui::alpha::Hint);
    if (saveFailed) {
        note = pick(L"Could not save the setting. Check access to the settings folder.", L"Не удалось сохранить настройку. Проверьте доступ к папке настроек.");
        ink = render::color(style.danger);
    } else if (!fields.empty())
        note = pick(L"Changes apply at once.", L"Изменения применяются сразу.");
    if (!note.empty()) {
        RECT other{};
        GetWindowRect(buttons[FooterClose], &other);
        MapWindowPoints(nullptr, window, (POINT*)&other, 2);
        c.text(note, RECT{left, base, other.left - px(12), r.bottom}, ui::font::Small, DWRITE_FONT_WEIGHT_NORMAL, ink);
    }
}
bool captureUi() {
    if (captureDirectory.empty()) return false;
    RECT client{};
    GetClientRect(window, &client);
    IWICImagingFactory* factory = nullptr;
    IWICBitmap* bitmap = nullptr;
    ID2D1RenderTarget* rt = nullptr;
    bool ok = device.factories() && SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
    if (ok) ok = SUCCEEDED(factory->CreateBitmap(client.right, client.bottom, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap));
    auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
    if (ok) ok = SUCCEEDED(device.d2dFactory->CreateWicBitmapRenderTarget(bitmap, props, &rt));
    if (ok) {
        float savedAge = pageAge;
        pageAge = 99.f;
        float savedFade = fade;
        fade = 1.f;
        if (buttonsHeld) { // a picture of the finished page, not of the change
            buttonsHeld = false;
            placeBody();
        }
        rt->BeginDraw();
        paintMain(rt);
        auto view = [&](HWND v, void (*paint)(ID2D1RenderTarget*)) {
            RECT at{};
            GetWindowRect(v, &at);
            MapWindowPoints(nullptr, window, (POINT*)&at, 2);
            rt->SetTransform(D2D1::Matrix3x2F::Translation((float)at.left, (float)at.top));
            rt->PushAxisAlignedClip(D2D1::RectF(0, 0, (float)(at.right - at.left), (float)(at.bottom - at.top)), D2D1_ANTIALIAS_MODE_ALIASED);
            paint(rt);
            rt->PopAxisAlignedClip();
            rt->SetTransform(D2D1::Matrix3x2F::Identity());
        };
        view(navView, paintNav);
        view(bodyView, paintBody);
        for (auto& button : buttons)
            if (IsWindowVisible(button.second)) {
                RECT at{};
                GetWindowRect(button.second, &at);
                MapWindowPoints(nullptr, window, (POINT*)&at, 2);
                RECT clip{};
                GetWindowRect(GetParent(button.second), &clip);
                MapWindowPoints(nullptr, window, (POINT*)&clip, 2);
                rt->PushAxisAlignedClip(render::rect(clip), D2D1_ANTIALIAS_MODE_ALIASED);
                rt->SetTransform(D2D1::Matrix3x2F::Translation((float)at.left, (float)at.top));
                drawButton(rt, button.first, RECT{0, 0, at.right - at.left, at.bottom - at.top}, false);
                rt->SetTransform(D2D1::Matrix3x2F::Identity());
                rt->PopAxisAlignedClip();
            }
        ok = SUCCEEDED(rt->EndDraw());
        fade = savedFade;
        pageAge = savedAge;
        if (ok) {
            std::wstring id = sectionOf(page) ? sectionOf(page)->id : page == NewsPage ? L"news" : L"welcome";
            ok = onboarding::png(factory, bitmap, captureDirectory + L"\\guide-" + tr::pick(L"en-", L"ru-") + id + L".png");
        }
    }
    render::release(rt);
    render::release(bitmap);
    render::release(factory);
    return ok;
}
