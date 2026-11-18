#pragma once
// Part of onboarding.cpp: the page flow, window layout, theming and config watch (included inside the anonymous namespace)
// ---- the page ---------------------------------------------------------------------------------------------------------
struct Out {
    int height = 0;
    std::vector<RECT> controls;
    RECT open{}; // the "Open the settings" button of a section page, content coordinates
    bool hasOpen = false;
};
RECT bodyClient() {
    RECT r{};
    if (bodyView) GetClientRect(bodyView, &r);
    return r;
}
std::wstring newsTitle(const NewsItem& item) { return std::wstring(tr::pick(L"en", L"ru")) == L"ru" && !item.titleRu.empty() ? item.titleRu : item.titleEn; }
std::wstring newsText(const NewsItem& item) { return std::wstring(tr::pick(L"en", L"ru")) == L"ru" && !item.titleRu.empty() ? item.textRu : item.textEn; }
// Lays the open page out and, when `c` is given, draws it (scrolled by bodyScroll). One code path, so the controls sit
// exactly where the text says they do.
Out flow(const ui::Canvas* c) {
    using namespace look;
    Out out;
    // The page starts right next to the menu (4.11.2026, owner: a centred column left an empty strip on a wide window).
    // The welcome page fills the whole available width with a responsive 2, 3 or 4-column grid.
    int W = bodyClient().right, m = px(32);
    int maxW = std::max(px(480), W - 2 * m); // every page fills the window (a full-screen window had an empty strip on the right)
    int cw = std::clamp(W - 2 * m, px(480), maxW), x0 = m, y = px(22), dy = -bodyScroll;
    // Every page arrives piece by piece (the fade-in of the guide): while `recordReveal` is on, each block of the page reports its rectangle here and the
    // page is drawn once into a picture; paintBody then fades those pieces in one after another (cheap: no Direct2D layers, they made a full-screen window lag).
    struct Reveal {
        bool begin(int index, RECT area) {
            if (recordReveal) revealRects.push_back({index, area});
            return false;
        }
        void end(bool) {}
    } reveal;
    int blockIndex = 0;
    const bool autoMark = page != WelcomePage; // the welcome page numbers its blocks itself
    auto mark = [&](RECT area) {
        if (autoMark) reveal.begin(blockIndex++, area);
    };
    auto height = [&](const std::wstring& t, int w, float size, DWRITE_FONT_WEIGHT wt) {
        return textHeight(device.write, style.face, t, w, size * style.s, wt);
    };
    auto para = [&](const std::wstring& t, int x, int w, float size, DWRITE_FONT_WEIGHT wt, float alpha) {
        int h = height(t, w, size, wt);
        mark(RECT{x, y, x + w, y + h});
        if (c) wrap(*c, t, shifted(RECT{x, y, x + w, y + h}, dy), size, wt, c->fg(alpha));
        y += h;
        return h;
    };
    auto caption = [&](const std::wstring& t) {
        mark(RECT{x0, y, x0 + cw, y + px(24)});
        if (c) c->text(t, shifted(RECT{x0 + px(4), y, x0 + cw, y + px(16)}, dy), ui::font::Label, DWRITE_FONT_WEIGHT_SEMI_BOLD, c->fg(.6f));
        y += px(24);
    };
    auto art = [&](Art kind) {
        RECT card{x0, y, x0 + cw, y + px(176)};
        mark(card);
        if (c) {
            RECT at = shifted(card, dy);
            ui::card(*c, render::rect(at));
            art::draw(*c, at, kind);
        }
        y += px(176) + px(16);
    };
    auto heading = [&](const std::wstring& t) {
        float size = ui::font::scaled(28);
        int h = height(t, cw, size, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        mark(RECT{x0, y, x0 + cw, y + h});
        if (c) wrap(*c, t, shifted(RECT{x0, y, x0 + cw, y + h}, dy), size, DWRITE_FONT_WEIGHT_SEMI_BOLD, c->fg());
        y += h + px(12);
    };
    struct Row {
        std::wstring label, keys;
        int h;
        bool bullet;
    };
    auto rows = [&](const std::vector<Row>& list, int pad) {
        int total = 0;
        for (auto& r : list) total += r.h;
        RECT card{x0, y, x0 + cw, y + total};
        mark(card);
        if (c) ui::card(*c, render::rect(shifted(card, dy)));
        int top = y;
        for (size_t i = 0; i < list.size(); ++i) {
            auto& r = list[i];
            if (c) {
                if (i) ui::divider(*c, (float)(x0 + pad), (float)(x0 + cw - pad), (float)(top + dy));
                int capsW = r.keys.empty() ? 0 : keysWidth(device.write, style, r.keys), left = x0 + pad + (r.bullet ? px(16) : 0);
                if (r.bullet) c->fill(render::rect(shifted(RECT{x0 + pad + px(2), top + r.h / 2 - px(3), x0 + pad + px(8), top + r.h / 2 + px(3)}, dy)), 3.f, c->accent());
                wrap(*c, r.label, shifted(RECT{left, top, x0 + cw - pad - capsW - (capsW ? px(12) : 0), top + r.h}, dy), ui::font::Text,
                     DWRITE_FONT_WEIGHT_NORMAL, c->fg(r.bullet ? .8f : .95f), DWRITE_TEXT_ALIGNMENT_LEADING, true);
                if (capsW) drawKeys(*c, shifted(RECT{x0 + cw - pad - capsW, top, x0 + cw - pad, top + r.h}, dy), r.keys);
            }
            top += r.h;
        }
        y += total + px(18);
    };

    if (page == WelcomePage) {
        {
            bool shown = reveal.begin(0, RECT{x0, y, x0 + cw, y + px(96)});
            heading(pick(L"Welcome to NotNow Shell", L"Добро пожаловать в NotNow Shell"));
            para(pick(L"A shell that adapts to you: windows settle into place on their own, and everything you need is one key away.",
                      L"Оболочка, которая подстраивается под вас: окна встают на места сами, а всё нужное лежит в одной клавише от вас."),
                 x0, cw, ui::font::Paragraph + 1, DWRITE_FONT_WEIGHT_NORMAL, .8f);
            reveal.end(shown);
        }
        y += px(22);
        // Four cards that say what NotNow is for (a click opens the section), then a tile for every section: the page is a map, not a wall of text.
        tiles.clear();
        struct Intro {
            const wchar_t *page, *titleEn, *titleRu, *bodyEn, *bodyRu, *badgeEn, *badgeRu;
            bool chord;
        };
        const Intro intros[] = {
            {L"launcher", L"Search", L"Поиск и запуск", L"Start typing and find anything: programs and files.",
             L"Начните печатать — и найдётся всё: программы и файлы.", nullptr, nullptr, true},
            {L"panel", L"Panel", L"Панель", L"Your panel, your rules: move it to any edge, stretch it, hide icons, group them into islands, pick your own font and colours.",
             L"Ваша панель — ваши правила: переносите к любому краю, растягивайте, прячьте значки, собирайте их в острова, выбирайте свой шрифт и цвета.", L"Right-click → Edit panel", L"Правый клик → Редактировать панель", false},
            {L"looks", L"Themes", L"Темы", L"Recolour everything in one click: ready-made themes or the colours of your wallpaper.",
             L"Перекрасьте всё одним щелчком: готовые темы или цвета ваших обоев.", L"Settings → Appearance", L"Настройки → Внешний вид", false},
            {L"snip", L"Always at hand", L"Всё под рукой", L"Scissors: screenshots, GIFs and screen recording.",
             L"Ножницы: снимок, GIF и запись экрана.", L"Settings → Laboratory", L"Настройки → Лаборатория", false}};
        int gap = px(10), icols = cw >= px(1000) ? 4 : 2, introW = (cw - (icols - 1) * gap) / icols, innerW = introW - px(28);
        int introH = 0;
        for (auto& in : intros) { // every card is as tall as the tallest one
            int h = px(14) + px(34) + px(10) + px(22) + (in.badgeEn || in.chord ? px(30) : px(4)) + height(pick(in.bodyEn, in.bodyRu), innerW, ui::font::Small, DWRITE_FONT_WEIGHT_NORMAL) + px(14);
            introH = std::max(introH, h);
        }
        Key launcherKey{L"Find and start anything", L"Найти и запустить что угодно", L"launcher", L"Mod+Space"};
        for (int i = 0; i < 4; ++i) {
            auto& in = intros[i];
            int row = i / icols, col = i % icols;
            RECT card{x0 + col * (introW + gap), y + row * (introH + gap), 0, 0};
            card.right = card.left + introW;
            card.bottom = card.top + introH;
            int target = pageOfId(in.page);
            if (target >= 0) tiles.push_back({card, target});
            if (!c) continue;
            bool shown = reveal.begin(1 + i, card);
            float press = target >= 0 ? tilePress.of(target) : 0.f;
            auto lifted = ui::pressedBox(render::rect(shifted(card, dy)), press, style.s);
            RECT at{(LONG)lifted.left, (LONG)lifted.top, (LONG)lifted.right, (LONG)lifted.bottom};
            ui::card(*c, lifted);
            if (target >= 0 && tileAmount[target] > .01f) c->fill(lifted, ui::radius::Row, c->accent(ui::alpha::Selection * tileAmount[target]));
            c->stroke(lifted, ui::radius::Card, target >= 0 && tileHot == target ? c->accent(.45f) : c->fg(ui::alpha::Border + .03f));
            if (target >= 0) ui::pressShade(*c, lifted, ui::radius::Card, press);
            RECT plate{at.left + px(14), at.top + px(14), at.left + px(14) + px(34), at.top + px(14) + px(34)};
            COLORREF fill = target >= 0 ? plaque(style, target) : style.accent;
            c->fill(render::rect(plate), 9.f, render::color(fill));
            auto section = target >= 0 ? sectionOf(target) : nullptr;
            if (iconsKnown && section) glyph(*c, section->glyph, plate, 18, render::color(skin::onAccent(fill)));
            int ty = plate.bottom + px(10);
            c->text(pick(in.titleEn, in.titleRu), RECT{at.left + px(14), ty, at.right - px(12), ty + px(22)}, ui::font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD, c->fg());
            ty += px(24);
            if (in.chord) {
                auto caps = keyText(config.c_str(), launcherKey, shell);
                drawKeys(*c, RECT{at.left + px(14), ty, at.left + px(14) + keysWidth(device.write, style, caps), ty + px(24)}, caps);
                ty += px(30);
            } else if (in.badgeEn) {
                std::wstring badge = pick(in.badgeEn, in.badgeRu);
                int bw = std::min(innerW, (int)(badge.size() * 6.4f * style.s) + px(16));
                RECT pill{at.left + px(14), ty, at.left + px(14) + bw, ty + px(22)};
                c->fill(render::rect(pill), 6.f, c->fg(.07f));
                c->text(badge, pill, ui::font::Small, DWRITE_FONT_WEIGHT_NORMAL, c->fg(.75f), DWRITE_TEXT_ALIGNMENT_CENTER);
                ty += px(30);
            } else
                ty += px(4);
            wrap(*c, pick(in.bodyEn, in.bodyRu), RECT{at.left + px(14), ty, at.right - px(12), at.bottom - px(8)}, ui::font::Small, DWRITE_FONT_WEIGHT_NORMAL, c->fg(.72f));
            reveal.end(shown);
        }
        y += ((4 + icols - 1) / icols) * (introH + gap) + px(14);
        {
            bool shown = reveal.begin(5, RECT{x0, y, x0 + cw, y + px(24)});
            caption(pick(L"WHAT NOTNOW CAN DO", L"ЧТО УМЕЕТ NOTNOW"));
            reveal.end(shown);
        }
        int cols = cw >= px(1320) ? 4 : (cw >= px(840) ? 3 : (cw >= px(520) ? 2 : 1)), tileW = (cw - (cols - 1) * gap) / cols, tileH = px(76), count = pageCount() - FirstSection;
        for (int i = 0; i < count; ++i) {
            int p = FirstSection + i;
            auto s = sectionOf(p);
            RECT tile{x0 + (i % cols) * (tileW + gap), y + (i / cols) * (tileH + gap), 0, 0};
            tile.right = tile.left + tileW;
            tile.bottom = tile.top + tileH;
            tiles.push_back({tile, p});
            if (!c) continue;
            bool shownTile = reveal.begin(6 + i / cols, tile);
            float press = tilePress.of(p);
            auto lifted = ui::pressedBox(render::rect(shifted(tile, dy)), press, style.s); // the press rule: smaller and darker while held
            RECT at{(LONG)lifted.left, (LONG)lifted.top, (LONG)lifted.right, (LONG)lifted.bottom};
            ui::card(*c, lifted);
            if (tileAmount[p] > .01f) c->fill(lifted, ui::radius::Row, c->accent(ui::alpha::Selection * tileAmount[p]));
            c->stroke(lifted, ui::radius::Card, tileHot == p ? c->accent(.45f) : c->fg(ui::alpha::Border));
            ui::pressShade(*c, lifted, ui::radius::Card, press);
            RECT plate{at.left + px(14), at.top + ((at.bottom - at.top) - px(38)) / 2, at.left + px(52), at.top + ((at.bottom - at.top) - px(38)) / 2 + px(38)};
            COLORREF fill = plaque(style, p);
            c->fill(render::rect(plate), 10.f, render::color(fill));
            if (iconsKnown) glyph(*c, s->glyph, plate, 19, render::color(skin::onAccent(fill)));
            else c->text(pick(s->name).substr(0, 1), plate, ui::font::scaled(17), DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(skin::onAccent(fill)), DWRITE_TEXT_ALIGNMENT_CENTER);
            int textRight = at.right - px(24);
            c->text(pick(s->name), RECT{plate.right + px(12), at.top + px(12), textRight, at.top + px(32)}, ui::font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD, c->fg());
            wrap(*c, pick(s->gives), RECT{plate.right + px(12), at.top + px(32), textRight, at.bottom - px(6)}, ui::font::Small, DWRITE_FONT_WEIGHT_NORMAL, c->fg(.65f));
            float arrX = (float)at.right - px(13), arrY = (at.top + at.bottom) / 2.f, a = 3.f * style.s;
            float chevronAlpha = tileHot == p ? .9f : .28f;
            D2D1_COLOR_F arrColor = tileHot == p ? c->accent(chevronAlpha) : c->fg(chevronAlpha);
            c->line(D2D1::Point2F(arrX - a, arrY - a), D2D1::Point2F(arrX, arrY), arrColor, 1.3f * style.s);
            c->line(D2D1::Point2F(arrX, arrY), D2D1::Point2F(arrX - a, arrY + a), arrColor, 1.3f * style.s);
            reveal.end(shownTile);
        }
        y += ((count + cols - 1) / cols) * (tileH + gap) + px(8);
        {
            bool shownNote = reveal.begin(6 + (count + cols - 1) / cols, RECT{x0, y, x0 + cw, y + px(30)});
        para(pick(L"Nothing in the guide touches your files or windows. Open it again from the panel menu or from Settings, About.",
                  L"Обучение ничего не меняет в ваших файлах и окнах. Открыть его снова можно из меню панели или в настройках, «О программе»."),
             x0, cw, ui::font::Small, DWRITE_FONT_WEIGHT_NORMAL, .6f);
            reveal.end(shownNote);
        }
    } else if (page == NewsPage) {
        heading(pick(L"What's new", L"Что нового"));
        art(Art::News);
        if (releases.empty()) {
            std::vector<Row> none = {{pick(L"Nothing new yet.", L"Пока ничего нового нет."), L"", px(52), false}};
            rows(none, px(16));
        }
        std::vector<const Release*> order;
        for (auto& r : releases) order.push_back(&r);
        std::sort(order.begin(), order.end(), [](auto a, auto b) { return a->id > b->id; });
        for (auto r : order) {
            caption(pick(L"VERSION ", L"ВЕРСИЯ ") + r->version);
            int pad = px(16), w = cw - 2 * pad, total = 0;
            std::vector<std::pair<int, int>> heights;
            for (auto& item : r->items) {
                int th = height(newsTitle(item), w, ui::font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD),
                    xh = newsText(item).empty() ? 0 : height(newsText(item), w, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL);
                heights.push_back({th, xh});
                total += th + xh + 2 * px(12) + (xh ? px(2) : 0);
            }
            RECT card{x0, y, x0 + cw, y + total};
            mark(card);
            if (c) ui::card(*c, render::rect(shifted(card, dy)));
            int top = y;
            for (size_t i = 0; i < r->items.size(); ++i) {
                int rowH = heights[i].first + heights[i].second + 2 * px(12) + (heights[i].second ? px(2) : 0);
                if (c) {
                    if (i) ui::divider(*c, (float)(x0 + pad), (float)(x0 + cw - pad), (float)(top + dy));
                    wrap(*c, newsTitle(r->items[i]), shifted(RECT{x0 + pad, top + px(12), x0 + cw - pad, top + px(12) + heights[i].first}, dy), ui::font::Text,
                         DWRITE_FONT_WEIGHT_SEMI_BOLD, c->fg());
                    if (heights[i].second)
                        wrap(*c, newsText(r->items[i]), shifted(RECT{x0 + pad, top + px(14) + heights[i].first, x0 + cw - pad, top + rowH - px(12)}, dy),
                             ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c->fg(ui::alpha::Hint));
                }
                top += rowH;
            }
            y += total + px(18);
        }
    } else if (auto s = sectionOf(page)) {
        int icon = px(44), titleH = (int)(ui::font::scaled(21) * style.s * 1.35f), givesH = (int)(ui::font::Text * style.s * 1.45f), block = std::max(icon, titleH + givesH);
        mark(RECT{x0, y, x0 + cw, y + block});
        int openW = std::max(px(120), (int)ceilf(ui::measure(device.write, title(buttons[PageSettings]), style.face, ui::font::Text * style.s)) + px(36)), textRight = x0 + cw - openW - px(16);
        out.open = RECT{x0 + cw - openW, y + (block - px(36)) / 2, x0 + cw, y + (block - px(36)) / 2 + px(36)};
        out.hasOpen = true;
        if (c) {
            RECT plate = shifted(RECT{x0, y, x0 + icon, y + icon}, dy);
            COLORREF fill = plaque(style, page);
            c->fill(render::rect(plate), 11.f, render::color(fill));
            if (iconsKnown) glyph(*c, s->glyph, plate, 22, render::color(skin::onAccent(fill)));
            else c->text(pick(s->name.en, s->name.ru).substr(0, 1), plate, ui::font::scaled(20), DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(skin::onAccent(fill)), DWRITE_TEXT_ALIGNMENT_CENTER);
            c->text(pick(s->name), shifted(RECT{x0 + icon + px(14), y, textRight, y + titleH}, dy), ui::font::scaled(21), DWRITE_FONT_WEIGHT_SEMI_BOLD, c->fg());
            c->text(pick(s->gives), shifted(RECT{x0 + icon + px(14), y + titleH, textRight, y + titleH + givesH}, dy), ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c->fg(.7f));
        }
        y += block + px(16);
        art(s->art);
        para(pick(s->what), x0 + px(4), cw - px(8), ui::font::Paragraph, DWRITE_FONT_WEIGHT_NORMAL, .8f);
        if (pageAction()) { // the feature is off for now: say how to turn it on
            y += px(8);
            para(pick(L"Off for now: turn it on with the button below or in Settings → Laboratory.", L"Сейчас выключено: включите кнопкой внизу или в «Настройки → Лаборатория»."), x0 + px(4), cw - px(8), ui::font::Text,
                 DWRITE_FONT_WEIGHT_SEMI_BOLD, .7f);
        }
        y += px(20);
        int pad = px(16);
        std::vector<Row> list;
        for (auto& key : s->keys) {
            auto label = pick(key.en, key.ru);
            auto caps = keyText(config.c_str(), key, shell);
            int labelW = cw - 2 * pad - keysWidth(device.write, style, caps) - px(12);
            list.push_back({label, caps, std::max(px(48), height(label, labelW, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL) + px(20)), false});
        }
        for (auto& g : s->gestures) {
            auto label = pick(g);
            list.push_back({label, L"", std::max(px(48), height(label, cw - 2 * pad - px(16), ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL) + px(20)), true});
        }
        if (!s->ownWay.empty()) { // the panel page: what can be changed, in plain words
            std::vector<Row> own;
            for (auto& g : s->ownWay) {
                auto label = pick(g);
                own.push_back({label, L"", std::max(px(48), height(label, cw - 2 * pad - px(16), ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL) + px(20)), true});
            }
            caption(pick(L"YOUR PANEL, YOUR WAY", L"ВАША ПАНЕЛЬ — КАК ВАМ УДОБНО"));
            rows(own, pad);
        }
        if (!list.empty()) {
            caption(s->keys.empty() ? pick(L"GESTURES", L"ЖЕСТЫ") : pick(L"KEYS", L"КЛАВИШИ"));
            rows(list, pad);
        }
        if (!fields.empty()) {
            caption(pick(L"SETTINGS", L"НАСТРОЙКИ"));
            struct Setting {
                int h, cw, ch;
            };
            int total = 0;
            std::vector<Setting> sizes;
            for (size_t i = 0; i < fields.size(); ++i) {
                bool toggle = fields[i]->kind == preferences::Kind::Toggle;
                int ctlW = toggle ? px(44) : fields[i]->kind == preferences::Kind::Number ? px(150) : px(220), ctlH = toggle ? px(24) : px(34);
                int textW = cw - 2 * pad - ctlW - px(20);
                int h = height(settingTitle(*fields[i]), textW, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL) +
                        height(pick(s->fields[i].hintEn, s->fields[i].hintRu), textW, ui::font::Small, DWRITE_FONT_WEIGHT_NORMAL) + px(24);
                sizes.push_back({std::max(h, px(60)), ctlW, ctlH});
                total += sizes.back().h;
            }
            RECT card{x0, y, x0 + cw, y + total};
            mark(card);
            if (c) ui::card(*c, render::rect(shifted(card, dy)));
            int top = y;
            for (size_t i = 0; i < fields.size(); ++i) {
                int textW = cw - 2 * pad - sizes[i].cw - px(20);
                if (c) {
                    if (i) ui::divider(*c, (float)(x0 + pad), (float)(x0 + cw - pad), (float)(top + dy));
                    int th = height(settingTitle(*fields[i]), textW, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL);
                    wrap(*c, settingTitle(*fields[i]), shifted(RECT{x0 + pad, top + px(12), x0 + pad + textW, top + px(12) + th}, dy), ui::font::Text,
                         DWRITE_FONT_WEIGHT_NORMAL, c->fg(.95f));
                    wrap(*c, pick(s->fields[i].hintEn, s->fields[i].hintRu), shifted(RECT{x0 + pad, top + px(14) + th, x0 + pad + textW, top + sizes[i].h - px(8)}, dy),
                         ui::font::Small, DWRITE_FONT_WEIGHT_NORMAL, c->fg(ui::alpha::Hint));
                }
                int cy = top + (sizes[i].h - sizes[i].ch) / 2;
                out.controls.push_back(RECT{x0 + cw - pad - sizes[i].cw, cy, x0 + cw - pad, cy + sizes[i].ch});
                top += sizes[i].h;
            }
            y += total + px(18);
        }
    }
    out.height = y + px(6);
    return out;
}

// ---- layout of the window ---------------------------------------------------------------------------------------------
RECT searchRect() { return RECT{px(12), px(12), navWidth() - px(12), px(48)}; } // as the search box of the settings window
// The text line is as tall as the font (a single-line EDIT puts its text at the top, spare height would show as text sitting high); it
// starts right of the magnifier and is centred in the box.
void placeSearch() {
    auto s = searchRect();
    int editH = px(22);
    if (controlFont) {
        HDC dc = GetDC(searchBox);
        HGDIOBJ old = SelectObject(dc, controlFont);
        TEXTMETRICW metrics{};
        if (GetTextMetricsW(dc, &metrics)) editH = metrics.tmHeight;
        SelectObject(dc, old);
        ReleaseDC(searchBox, dc);
    }
    SetWindowPos(searchBox, nullptr, s.left + px(36), s.top + (s.bottom - s.top - editH) / 2, s.right - s.left - px(36) - px(10), editH, SWP_NOZORDER | SWP_NOACTIVATE);
}
void placeButton(int id, int x, int y, int w, int h, bool visible) {
    SetWindowPos(buttons[id], nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE | (visible ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
}
int clampScroll(int value, int content, int view) { return std::clamp(value, 0, std::max(0, content - view)); }
void placeNav() {
    RECT r{};
    GetClientRect(navView, &r);
    navScroll = clampScroll(navScroll, navContent, r.bottom);
    navGoal = (float)clampScroll((int)navGoal, navContent, r.bottom);
    std::vector<bool> shownPage(pageCount(), false);
    for (auto& e : nav)
        if (e.page >= 0) {
            shownPage[e.page] = true;
            placeButton(NavBase + e.page, px(8), e.y - navScroll, r.right - px(16), e.h, true);
        }
    for (int p = 0; p < pageCount(); ++p)
        if (!shownPage[p]) placeButton(NavBase + p, 0, 0, 1, 1, false);
    InvalidateRect(navView, nullptr, FALSE);
    for (int p = 0; p < pageCount(); ++p) InvalidateRect(buttons[NavBase + p], nullptr, FALSE); // the buttons repaint themselves: the selection and ticks live there
}
void rebuildNav() {
    nav.clear();
    int y = px(4), itemH = px((float)ui::density::rows(36));
    bool filtering = false;
    for (auto ch : query) filtering |= !iswspace(ch);
    auto item = [&](int p) {
        nav.push_back({p, pageName(p), y, itemH});
        y += itemH + px(2);
    };
    if (!filtering) {
        item(WelcomePage);
        item(NewsPage);
    }
    bool any = false;
    for (int g = 0; g < 3; ++g) {
        bool first = true;
        for (size_t i = 0; i < sections().size(); ++i)
            if (sections()[i].group == g && matches(sections()[i], query)) {
                if (first) {
                    y += px(first && (!nav.empty()) ? 12 : 0);
                    nav.push_back({-1, groupName(g), y, px(24)});
                    y += px(26);
                    first = false;
                }
                item(FirstSection + (int)i);
                any = true;
            }
    }
    if (filtering && !any) nav.push_back({-1, pick(L"Nothing found", L"Ничего не найдено"), y, px(24)}), y += px(26);
    navContent = y + px(6);
    placeNav();
}
void placeBody() {
    RECT r = bodyClient();
    bodyScroll = clampScroll(bodyScroll, bodyContent, r.bottom);
    bodyGoal = (float)clampScroll((int)bodyGoal, bodyContent, r.bottom);
    for (int j = 0; j < MaxSettings; ++j) {
        bool on = j < (int)fields.size() && j < (int)controlRects.size() && !buttonsHeld && pageAge >= revealEnd - .5f; // the controls wait for their page: no empty boxes on a card that is still fading in
        if (on) {
            RECT b = shifted(controlRects[j], -bodyScroll);
            placeButton(SettingBase + j, b.left, b.top, b.right - b.left, b.bottom - b.top, true);
        } else
            placeButton(SettingBase + j, 0, 0, 1, 1, false);
    }
    if (openShown && !buttonsHeld) {
        RECT b = shifted(openRect, -bodyScroll);
        placeButton(PageSettings, b.left, b.top, b.right - b.left, b.bottom - b.top, true);
    } else
        placeButton(PageSettings, 0, 0, 1, 1, false);
    InvalidateRect(bodyView, nullptr, FALSE);
}
void layoutBody() {
    auto out = flow(nullptr);
    bodyContent = out.height;
    controlRects = out.controls;
    openRect = out.open;
    openShown = out.hasOpen;
    placeBody();
}
// The primary button of the footer: what the page can switch on for you (only while it is off), else the way on.
const Action* pageAction() {
    auto s = sectionOf(page);
    auto action = s ? actionOf(s->id) : nullptr;
    if (!action) return nullptr;
    auto field = fieldOf(Setting{action->section, action->key, nullptr, nullptr});
    return field && valueOf(config.c_str(), *field) == L"0" ? action : nullptr;
}
std::wstring primaryText() {
    if (auto action = pageAction()) return pick(action->label);
    if (!sectionOf(page)) return pick(L"Start", L"Начать");
    if (page + 1 < pageCount()) return pick(L"Next: ", L"Дальше: ") + pageName(page + 1);
    return pick(L"Done", L"Готово");
}
// Two buttons, one primary: the page's action (or "Start" / "Next: ...") and a plain "Close"; the way to the settings of a page is the
// button in the page itself, "All settings" stays under the list.
void updateFooter() {
    RECT r{};
    GetClientRect(window, &r);
    SetWindowTextW(buttons[FooterNext], primaryText().c_str());
    SetWindowTextW(buttons[FooterClose], pick(L"Close", L"Закрыть").c_str());
    int h = px(36), y = r.bottom - footerHeight() + (footerHeight() - h) / 2, right = r.right - px(24), gap = px(8);
    // The widths do not depend on the page: the buttons stay where they are while the text changes.
    auto textWidth = [&](const std::wstring& t) { return (int)ceilf(ui::measure(device.write, t, style.face, ui::font::Text * style.s)) + px(36); };
    int w = std::max(px(96), textWidth(pick(L"Start", L"Начать")));
    w = std::max(w, textWidth(pick(L"Done", L"Готово")));
    for (int p = 1; p < pageCount(); ++p) w = std::max(w, textWidth(pick(L"Next: ", L"Дальше: ") + pageName(p)));
    for (auto id : {L"tiling", L"snip", L"clipboard"}) w = std::max(w, textWidth(pick(actionOf(id)->label)));
    int closeW = std::max(px(96), textWidth(pick(L"Close", L"Закрыть")));
    // Large text in the smallest window: the primary button gives up the rest (its text is clipped, the page name is in the list anyway).
    int room = right - (navWidth() + px(16));
    if (w + gap + closeW > room) w = std::max(px(96), room - gap - closeW);
    placeButton(FooterNext, right - w, y, w, h, true);
    placeButton(FooterClose, right - w - gap - closeW, y, closeW, h, true);
}
void arrange() {
    if (!window) return;
    RECT r{};
    GetClientRect(window, &r);
    int navW = navWidth(), bottom = px(56);
    auto s = searchRect();
    placeSearch();
    SetWindowPos(navView, nullptr, 0, s.bottom + px(8), navW, std::max(10L, r.bottom - (s.bottom + px(8)) - bottom), SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(bodyView, nullptr, navW, 0, std::max(10L, r.right - navW), std::max(10L, r.bottom - footerHeight()), SWP_NOZORDER | SWP_NOACTIVATE);
    placeButton(AllSettings, px(12), r.bottom - bottom + px(10), navW - px(24), px(36), true);
    rebuildNav();
    layoutBody();
    updateFooter();
    InvalidateRect(window, nullptr, FALSE);
}
// Draws the open page (as it is now) into a bitmap: it fades out while the new one comes in.
[[maybe_unused]] void snapshotPage() {
    releaseOld();
    RECT r = bodyClient();
    if (!bodyTarget.target || r.right <= 0 || r.bottom <= 0) return;
    ID2D1BitmapRenderTarget* offscreen = nullptr;
    if (FAILED(bodyTarget.target->CreateCompatibleRenderTarget(D2D1::SizeF((float)r.right, (float)r.bottom), &offscreen)) || !offscreen) return;
    offscreen->BeginDraw();
    offscreen->Clear(render::color(style.chrome));
    ui::Canvas c{offscreen, device.write, style};
    flow(&c);
    if (SUCCEEDED(offscreen->EndDraw())) offscreen->GetBitmap(&oldPage);
    render::release(offscreen);
}
// The page, drawn once as it will stand, to be faded in piece by piece (revealRects are the pieces; see Reveal in flow).
void snapshotReveal(ID2D1RenderTarget* rt) {
    render::release(revealBitmap);
    RECT r = bodyClient();
    if (!rt || r.right <= 0 || r.bottom <= 0) return;
    ID2D1BitmapRenderTarget* offscreen = nullptr;
    if (FAILED(rt->CreateCompatibleRenderTarget(D2D1::SizeF((float)r.right, (float)r.bottom), &offscreen)) || !offscreen) return;
    float savedAge = pageAge;
    pageAge = 99.f;
    recordReveal = true;
    revealRects.clear();
    offscreen->BeginDraw();
    offscreen->Clear(render::color(style.chrome));
    ui::Canvas c{offscreen, device.write, style};
    flow(&c);
    HRESULT hr = offscreen->EndDraw();
    recordReveal = false;
    pageAge = savedAge;
    if (SUCCEEDED(hr)) offscreen->GetBitmap(&revealBitmap);
    render::release(offscreen);
    int last = 0;
    for (auto& piece : revealRects) last = std::max(last, piece.first);
    revealStep = std::min(.055f, .5f / (float)std::max(1, last));
    revealEnd = last * revealStep + .45f;
}
// One frame of the fade-in: every piece comes up from nothing, lifting and growing a little into place.
void drawRevealPieces(ID2D1RenderTarget* rt) {
    D2D1_SIZE_F size = revealBitmap->GetSize();
    for (auto& [index, area] : revealRects) {
        float t = ui::ease(std::clamp((pageAge - index * revealStep) / .4f, 0.f, 1.f));
        if (t <= .002f) continue;
        D2D1_RECT_F source = D2D1::RectF((float)std::max<LONG>(0, area.left), (float)std::max<LONG>(0, area.top), std::min((float)area.right, size.width), std::min((float)area.bottom, size.height));
        if (source.right <= source.left || source.bottom <= source.top) continue;
        float w = source.right - source.left, h = source.bottom - source.top, k = .97f + .03f * t, cx = (source.left + source.right) / 2, cy = (source.top + source.bottom) / 2 + (1.f - t) * 12.f * style.s;
        rt->DrawBitmap(revealBitmap, D2D1::RectF(cx - w * k / 2, cy - h * k / 2, cx + w * k / 2, cy + h * k / 2), t, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, source);
    }
}
void startFade(int from) {
    buttonsHeld = false;
    if (!oldPage || ui::reducedMotion() || from == page || !IsWindowVisible(window)) {
        releaseOld();
        fade = 1.f;
        return;
    }
    fade = 0.f;
    lastFrame = 0;
    slideDir = page > from ? 1 : -1;
    buttonsHeld = true;
    wake();
}
void showPage(int next) {
    next = std::clamp(next, 0, pageCount() - 1);
    int from = page;
    releaseOld();
    page = next;
    if (page >= FirstSection) visited |= 1u << (page - FirstSection);
    if (page == NewsPage && progress.news != latestNews) {
        progress.news = latestNews;
        store();
    }
    bodyScroll = 0;
    bodyGoal = 0;
    loadValues();
    for (size_t j = 0; j < fields.size(); ++j) {
        auto label = settingTitle(*fields[j]) + L": " + (fields[j]->kind == preferences::Kind::Toggle ? (values[j] == L"1" ? pick(L"on", L"включено") : pick(L"off", L"выключено")) : shown(*fields[j], values[j]));
        SetWindowTextW(buttons[SettingBase + (int)j], label.c_str());
    }
    SetWindowTextW(bodyView, (pageName(page) + L". " + (sectionOf(page) ? pick(sectionOf(page)->gives) : std::wstring())).c_str());
    pageAge = 99.f; // the page appears at once (the piece-by-piece fade-in was taken out: it showed late and lagged)
    startFade(from);
    rebuildNav();
    layoutBody();
    updateFooter();
    publish();
    InvalidateRect(window, nullptr, FALSE);
    for (int j = 0; j < MaxSettings; ++j) InvalidateRect(buttons[SettingBase + j], nullptr, FALSE);
}
void ensureVisible(HWND control) {
    RECT view = bodyClient(), at{};
    GetWindowRect(control, &at);
    MapWindowPoints(nullptr, bodyView, (POINT*)&at, 2);
    int margin = px(16);
    int delta;
    if (at.top < margin) delta = at.top - margin;
    else if (at.bottom > view.bottom - margin) delta = at.bottom - (view.bottom - margin);
    else return;
    bodyGoal = (float)clampScroll(bodyScroll + delta, bodyContent, view.bottom);
    wake();
}

static UINT_PTR lastConfigRev = 0;
static std::filesystem::file_time_type lastConfigTime{};

void retheme() {
    releaseOld();
    style.init(config.c_str(), GetDpiForWindow(window));
    applyChrome();
    if (controlBrush) DeleteObject(controlBrush);
    controlBrush = CreateSolidBrush(style.field);
    if (controlFont) DeleteObject(controlFont);
    controlFont = CreateFontW(-px(ui::font::Text), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH, style.face.c_str());
    SendMessageW(searchBox, WM_SETFONT, (WPARAM)controlFont, TRUE);
    placeSearch();
    loadValues();
    for (size_t j = 0; j < fields.size(); ++j) {
        auto label = settingTitle(*fields[j]) + L": " + (fields[j]->kind == preferences::Kind::Toggle ? (values[j] == L"1" ? pick(L"on", L"включено") : pick(L"off", L"выключено")) : shown(*fields[j], values[j]));
        SetWindowTextW(buttons[SettingBase + (int)j], label.c_str());
    }
    rebuildNav();
    layoutBody();
    updateFooter();
    std::error_code ec;
    auto curTime = std::filesystem::last_write_time(config, ec);
    if (!ec) lastConfigTime = curTime;
    if (auto core = FindWindowW(L"NotNow.Controller", nullptr)) {
        lastConfigRev = (UINT_PTR)GetPropW(core, L"NotNow.ConfigRevision");
    }
    InvalidateRect(window, nullptr, FALSE);
    InvalidateRect(navView, nullptr, FALSE);
    InvalidateRect(bodyView, nullptr, FALSE);
    for (auto& b : buttons) InvalidateRect(b.second, nullptr, FALSE);
    wake();
}

void checkConfigChanged() {
    bool changed = false;
    if (auto core = FindWindowW(L"NotNow.Controller", nullptr)) {
        UINT_PTR rev = (UINT_PTR)GetPropW(core, L"NotNow.ConfigRevision");
        if (rev != 0) {
            if (lastConfigRev == 0) lastConfigRev = rev;
            else if (rev != lastConfigRev) {
                lastConfigRev = rev;
                changed = true;
            }
        }
    }
    std::error_code ec;
    auto curTime = std::filesystem::last_write_time(config, ec);
    if (!ec) {
        if (lastConfigTime == std::filesystem::file_time_type{}) {
            lastConfigTime = curTime;
        } else if (curTime != lastConfigTime) {
            lastConfigTime = curTime;
            changed = true;
        }
    }
    if (changed) {
        retheme();
    }
}
