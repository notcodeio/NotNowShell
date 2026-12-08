#pragma once
// Part of panel.cpp: clock text and bar drawing (Direct2D and GDI)
static std::wstring clockTime(const SYSTEMTIME& now) {
    wchar_t text[24];
    int hour = now.wHour;
    if (clock12) { // 12-hour time: no leading zero, AM / PM after it (not with seconds: the strip is 72 dp wide)
        bool pm = hour >= 12;
        hour = hour % 12 ? hour % 12 : 12;
        if (clockSeconds) swprintf(text, 24, L"%d:%02d:%02d", hour, now.wMinute, now.wSecond);
        else swprintf(text, 24, L"%d:%02d %ls", hour, now.wMinute, pm ? L"PM" : L"AM");
        return text;
    }
    if (clockSeconds) swprintf(text, 24, L"%02d:%02d:%02d", hour, now.wMinute, now.wSecond);
    else swprintf(text, 24, L"%02d:%02d", hour, now.wMinute);
    return text;
}
// Text colour of a part with a colour choice: 0 the normal text colour, 1 the accent, 2 muted.
static D2D1_COLOR_F partInk(const Theme& t, int mode, float alpha) {
    return mode == 1 ? render::color(t.accent, alpha) : render::color(t.fg, mode == 2 ? alpha * .55f : alpha);
}
static std::wstring clockDate(const SYSTEMTIME& now) {
    wchar_t text[64]{};
    if (!GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &now, clockPicture.c_str(), text, 64, nullptr)) // [clock] dateFormat
        swprintf(text, 64, L"%02d.%02d", now.wDay, now.wMonth);
    return text;
}
static std::wstring clockDateShort(const SYSTEMTIME& now) {
    wchar_t text[16];
    swprintf(text, 16, L"%02d.%02d", now.wDay, now.wMonth);
    return text;
}
// A narrow vertical bar has no room for "19:45" in a line: the time is stacked (19 over 45, a 12-hour AM / PM and the seconds
// get a line each) and the date is day over month, so nothing is cut to "19...".
static std::wstring clockTimeStacked(const SYSTEMTIME& now) {
    auto text = clockTime(now);
    for (auto& c : text)
        if (c == L':' || c == L' ') c = L'\n';
    return text;
}
static std::wstring clockDateStacked(const SYSTEMTIME& now) {
    wchar_t text[16];
    swprintf(text, 16, L"%02d\n%02d", now.wDay, now.wMonth);
    return text;
}
// A listed window with no workspace mark is on the desktop now showing. Another desktop's windows are listed only when the
// panel already keeps them (taskAllSpaces); otherwise the cell knows only the occupied bit and must not invent pictures.
static int taskSpace(HWND w) {
    UINT_PTR mark = (UINT_PTR)GetPropW(w, L"NotNow.Workspace");
    if (mark >= 1 && mark <= 32) return (int)mark - 1;
    return current;
}
template <class Fn>
static void eachSpaceWindow(Panel* p, int space, Fn fn) {
    if (!p || space < 0) return;
    for (auto button : p->tasks) {
        if (!IsWindow(button) || isPinProxy(button) || dividerButton(p, button)) continue;
        for (auto w : windowsOf(p, button)) {
            if (!IsWindow(w) || isPinProxy(w)) continue;
            if (taskSpace(w) == space) fn(w);
        }
    }
}
struct SpaceWins {
    HWND w[panelspaces::MaxIcons]{};
    int count = 0;
};
static SpaceWins collectSpaceWins(Panel* p, int space) {
    SpaceWins out;
    eachSpaceWindow(p, space, [&](HWND w) {
        if (out.count < panelspaces::MaxIcons) out.w[out.count] = w;
        ++out.count;
    });
    return out;
}
static std::wstring spaceProgramName(Panel* p, HWND w) {
    if (explorerButton(p, w)) return tr::pick(L"File Explorer", L"Проводник");
    return panelspaces::programName(title(w));
}
static std::wstring spaceTip(Panel* p, int index) {
    std::wstring desk = tr::format(tr::get(tr::TaskWorkspace), std::to_wstring(index + 1));
    std::vector<std::wstring> names;
    eachSpaceWindow(p, index, [&](HWND w) { panelspaces::rememberProgram(names, spaceProgramName(p, w)); });
    return panelspaces::tipLine(desk, names);
}
static Panel::TaskIcon* spaceIconEntry(Panel* p, HWND w) {
    auto ready = [&](HWND key) -> Panel::TaskIcon* {
        auto found = p->icons.find(key);
        if (found != p->icons.end() && found->second.icon) return &found->second;
        return nullptr;
    };
    if (auto own = ready(w)) return own;
    for (const auto& item : p->members) {
        if (std::find(item.second.begin(), item.second.end(), w) == item.second.end()) continue;
        if (auto button = ready(item.first)) return button;
    }
    return nullptr;
}
static int spaceIconPx(const panel::Layout& l, Panel* p, HWND w) {
    HWND button = w;
    for (const auto& item : p->members)
        if (std::find(item.second.begin(), item.second.end(), w) != item.second.end()) button = item.first;
    size_t index = 0;
    for (size_t i = 0; i < p->tasks.size(); ++i)
        if (p->tasks[i] == button) index = i;
    if (l.tasks.empty()) return iconpixels::crispSize(20);
    const RECT& row = l.tasks[std::min(index, l.tasks.size() - 1)];
    int side = std::min<int>(row.bottom - row.top, l.spaces.empty() ? row.right - row.left : l.spaces[0].right - l.spaces[0].left);
    return iconpixels::crispSize(std::max(16, side * 2 / 3));
}
static ID2D1Bitmap* spaceIconBitmap(Panel* p, ID2D1DeviceContext* dc, const panel::Layout& l, HWND w) {
    auto entry = spaceIconEntry(p, w);
    if (!entry) return nullptr;
    if (!entry->bitmap && entry->icon) {
        int px = spaceIconPx(l, p, w);
        entry->bitmap = render::iconBitmap(dc, entry->icon, px, render::rgbOf(p->theme.bg), render::rgbOf(p->theme.fg));
        entry->size = entry->bitmap ? px : 0;
    }
    return entry->bitmap;
}
static void drawSearchMark(ID2D1RenderTarget* dc, IDWriteFactory* write, const D2D1_RECT_F& box, float s, D2D1_COLOR_F ink) {
    float cx = (box.left + box.right) / 2.f, cy = (box.top + box.bottom) / 2.f;
    if (const wchar_t* face = ui::icons::family(write)) {
        RECT cell{(LONG)lroundf(cx - 12.f * s), (LONG)lroundf(cy - 12.f * s), (LONG)lroundf(cx + 12.f * s), (LONG)lroundf(cy + 12.f * s)};
        render::text(dc, write, std::wstring(1, ui::icons::Search), cell, face, 20.f * s, DWRITE_FONT_WEIGHT_NORMAL, ink, DWRITE_TEXT_ALIGNMENT_CENTER);
        return;
    }
    ID2D1SolidColorBrush* brush = nullptr;
    dc->CreateSolidColorBrush(ink, &brush);
    if (!brush) return;
    dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx - 1.5f * s, cy - 1.5f * s), 7.f * s, 7.f * s), brush, 1.7f * s);
    dc->DrawLine(D2D1::Point2F(cx + 3.6f * s, cy + 3.6f * s), D2D1::Point2F(cx + 9.f * s, cy + 9.f * s), brush, 1.7f * s);
    render::release(brush);
}
// Direct2D frame: rounded floating bar, antialiased text, transparent margins.
static bool drawDirect(Panel* p, const panel::Layout& l) {
    if (!p->direct) return false;
    if (!p->surface.ok() && !p->surface.attach(device, p->w)) return false;
    auto dc = p->surface.begin();
    if (dc && !p->iconOwner.is(dc)) { // bitmaps belong to the device context that made them
        for (auto& entry : p->icons) {
            render::release(entry.second.bitmap);
            render::release(entry.second.overlayBitmap);
        }
        p->iconOwner.take(dc);
    }
    if (!dc) return false;
    auto& t = p->theme;
    auto write = device.write;
    float s = p->dpi / 96.f;
    auto face = fontFace.c_str();
    bool vertical = panel::isVertical(edge);
    auto bar = render::rect(l.bar);
    auto shownPart = [&](panel::Block b) { // a part that is hidden has no room on the bar (edit mode keeps it, dimmed)
        const RECT& r = l.block[(int)b];
        return r.right > r.left && r.bottom > r.top;
    };
    // Edit mode: a part that changed place glides there, the held one follows the pointer (a little raised).
    auto shiftOf = [&](panel::Block b) {
        bool held = editing && p->dragBlock == (int)b && p->dragging;
        float along = !editing ? 0.f : held ? heldDelta(p) : p->blockShift[(int)b], lift = held ? -2.5f * s : 0.f;
        return vertical ? D2D1::Matrix3x2F::Translation(lift, along) : D2D1::Matrix3x2F::Translation(along, lift);
    };
    float radius = std::min((float)panelRadius * s, (vertical ? l.bar.right - l.bar.left : l.bar.bottom - l.bar.top) / 2.f);
    // Islands: each plate is a rounded card of its own.
    std::vector<D2D1_RECT_F> plates;
    for (auto& r : l.islands) plates.push_back(render::rect(r));
    if (plates.empty()) plates.push_back(bar);
    auto plateRadiusOf = [&](const D2D1_RECT_F& plate) {
        float wanted = std::min(radius, std::min(plate.right - plate.left, plate.bottom - plate.top) / 2.f);
        return wanted;
    };
    // The tray is a transparent Direct2D layer over the bar, so the bar can stay translucent.
    for (auto& plate : plates) {
        float plateRadius = plateRadiusOf(plate);
        if (panelShadow > 0) // [appearance] panelShadow: a soft shadow under each plate, five widening rings (no effect objects)
            for (int ring = 5; ring >= 1; --ring) {
                float grow = ring * 1.6f * s, drop = 1.f * s;
                auto shade = D2D1::RectF(plate.left - grow, plate.top - grow + drop, plate.right + grow, plate.bottom + grow + drop);
                render::fillRound(dc, shade, plateRadius + grow, render::color(RGB(0, 0, 0), panelShadow / 100.f * .07f));
            }
        render::fillRound(dc, plate, plateRadius, render::color(t.bg, panelOpacity / 100.f));
        if (liquidLook) glass::liquidLight(dc, plate, plateRadius, t.bg, s); // Liquid: light from above and the lit edge
    }
    for (auto& plate : plates) { // the edge: the usual hairline, or [appearance] panelBorder (1-3 dp) in panelBorderColor / the accent
        float plateRadius = plateRadiusOf(plate);
        if (panelBorder > 0) {
            COLORREF ink = t.accent;
            framestyle::parse(panelBorderColor, ink);
            float w = panelBorder * s;
            render::strokeRound(dc, D2D1::RectF(plate.left + w / 2, plate.top + w / 2, plate.right - w / 2, plate.bottom - w / 2), std::max(0.f, plateRadius - w / 2),
                                render::color(ink), w);
        } else if (!liquidLook) // Liquid has its lit edge instead
            render::strokeRound(dc, D2D1::RectF(plate.left + .5f, plate.top + .5f, plate.right - .5f, plate.bottom - .5f), plateRadius,
                                render::color(t.fg, .08f), 1.f);
    }
    if (shownPart(panel::Block::Launch)) { // the magnifier opens the launcher
        auto box = ui::pressedBox(render::rect(l.launch), p->press.of(PressSearch), s);
        float hot = p->hoverAmounts[PressSearch];
        dc->SetTransform(shiftOf(panel::Block::Launch));
        if (hot > 0.f) render::fillRound(dc, box, ui::radius::Button * s, render::color(t.fg, ui::alpha::Hover * hot));
        float held = p->press.of(PressSearch);
        if (held > .001f) render::fillRound(dc, box, ui::radius::Button * s, render::color(RGB(0, 0, 0), motion::pressDark(held)));
        drawSearchMark(dc, write, box, s, render::color(t.fg));
        dc->SetTransform(D2D1::Matrix3x2F::Identity());
    }
    // Logo: nickname only (decorative); in safe mode an amber label replaces it.
    if (shownPart(panel::Block::Logo)) {
        float dx = 0, span = 0, wordWidth = 0;
        if (!vertical && !safemode::active() && l.logo.right - l.logo.left > panel::scale(30, p->dpi)) {
            wordWidth = ui::measure(write, logoTyping ? logoText + L"|" : logoText, face, ui::font::Paragraph * s) + (logoTyping ? 6.f * s : 0.f);
            float total = wordWidth + 14.f * s, room = (float)(l.logo.right - l.logo.left);
            span = std::max(0.f, room - total);
            dx = span * std::clamp(logoPos, 0, 100) / 100.f;
        }
        p->logoSpan = span;
        p->logoDx = dx;
        dc->SetTransform(shiftOf(panel::Block::Logo));
        if (!vertical && l.logo.right > l.logo.left) {
            float wordLeft = (float)l.logo.left + 7.f * s + dx;
            p->logoContentHit = p->logoWordHit =
                RECT{(LONG)wordLeft, l.logo.top, l.logo.right, l.logo.bottom};
            if (safemode::active()) {
                RECT pill = l.logo;
                InflateRect(&pill, -(LONG)(2 * s), -(LONG)(6 * s));
                render::fillRound(dc, render::rect(pill), ui::radius::Base * s, render::color(t.warning, .22f));
                render::text(dc, write, L"SAFE MODE", pill, face, ui::font::scaled(10.f) * s, DWRITE_FONT_WEIGHT_BOLD, render::color(t.warning), DWRITE_TEXT_ALIGNMENT_CENTER);
            } else {
                RECT word = l.logo;
                word.left = (LONG)wordLeft;
                std::wstring shownWord = logoTyping ? logoText + L"|" : logoText;
                if (logoTyping) {
                    RECT field = word;
                    InflateRect(&field, -(LONG)(2 * s), -(LONG)(7 * s));
                    render::fillRound(dc, render::rect(field), ui::radius::Base * s, render::color(t.accent, logoFresh ? .28f : .14f));
                    render::strokeRound(dc, D2D1::RectF(field.left + .5f, field.top + .5f, field.right - .5f, field.bottom - .5f), ui::radius::Base * s, render::color(t.accent, .7f), 1.f);
                    word.left += (LONG)(6 * s);
                }
                render::text(dc, write, shownWord, word, face, ui::font::Paragraph * s, DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(t.accent));
            }
        } else if (vertical && l.logo.bottom > l.logo.top) {
            p->logoWordHit = l.logo;
            if (!safemode::active())
                render::text(dc, write, logoTyping ? logoText + L"|" : logoText, l.logo, face, ui::font::Paragraph * s, DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(t.accent),
                             DWRITE_TEXT_ALIGNMENT_CENTER);
            else
                render::text(dc, write, L"SAFE MODE", l.logo, face, ui::font::scaled(10.f) * s, DWRITE_FONT_WEIGHT_BOLD, render::color(t.warning), DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        dc->SetTransform(D2D1::Matrix3x2F::Identity());
    }
    dc->SetTransform(shiftOf(panel::Block::Spaces));
    if (current >= 0 && current < (int)l.spaces.size()) { // the highlight of the current desktop, gliding between numbers
        float from = p->glideFrom < 0 ? (float)current : std::clamp(p->glideFrom, 0.f, (float)l.spaces.size() - 1);
        float at = from + (current - from) * motion::ease(p->glide);
        int lower = std::clamp((int)std::floor(at), 0, (int)l.spaces.size() - 1), upper = std::min(lower + 1, (int)l.spaces.size() - 1);
        float part = at - lower;
        auto a = render::rect(l.spaces[lower]), b = render::rect(l.spaces[upper]);
        auto cell = ui::pressedBox(D2D1::RectF(a.left + (b.left - a.left) * part, a.top + (b.top - a.top) * part, a.right + (b.right - a.right) * part,
                                               a.bottom + (b.bottom - a.bottom) * part), p->press.of(PressSpace + current), s);
        float cx = (cell.left + cell.right) / 2, cy = (cell.top + cell.bottom) / 2;
        if (spaceStyle == panelspaces::Style::Dots || spaceStyle == panelspaces::Style::Pills) { // the accent mark itself glides
            float radius = 4 * s, half = spaceStyle == panelspaces::Style::Pills ? std::max(radius, std::min((cell.right - cell.left) / 2 - 2 * s, 9 * s)) : radius;
            render::fillRound(dc, D2D1::RectF(cx - half, cy - radius, cx + half, cy + radius), radius, render::color(t.accent));
        } else {
            render::fillRound(dc, cell, ui::radius::Button * s, render::color(t.accent, .16f));
            render::fillRound(dc, D2D1::RectF(cx - 3 * s, cell.bottom - 5 * s, cx + 3 * s, cell.bottom - 3 * s), 1 * s, render::color(t.accent));
        }
    }
    bool marks = spaceStyle == panelspaces::Style::Dots || spaceStyle == panelspaces::Style::Pills; // a mark per desktop instead of its number
    for (size_t i = 0; i < l.spaces.size(); ++i) {
        float held = p->press.of(PressSpace + (int)i);
        auto cell = ui::pressedBox(render::rect(l.spaces[i]), held, s);
        bool active = (int)i == current;
        float hot = p->hoverAmounts[PressSpace + (int)i];
        if (hot > 0) render::fillRound(dc, cell, ui::radius::Button * s, render::color(t.fg, ui::alpha::Hover * hot));
        auto wins = collectSpaceWins(p, (int)i);
        bool occupied = (occupiedSpaces & ((WPARAM)1 << i)) || wins.count > 0;
        float cellW = cell.right - cell.left, cellH = cell.bottom - cell.top;
        auto fit = panelspaces::fitUnderNumber(cellW, cellH, s, wins.count);
        bool under = !marks && fit.side > 0.f; // pictures under the digit; a cell too short keeps the digit alone
        float along = vertical ? cellH : cellW;
        float markAlong = 6.f * s;
        if (active && marks) {
            if (spaceStyle == panelspaces::Style::Pills && !vertical) {
                float radius = 4 * s, half = std::max(radius, std::min(cellW / 2 - 2 * s, 9 * s));
                markAlong = half * 2;
            } else
                markAlong = 8.f * s;
        }
        bool beside = marks && panelspaces::fitsBesideMark(along, markAlong, s, wins.count);
        if (active) {
            // drawn above, before the numbers: it glides
        } else if (marks) { // a filled dot for a desktop with windows, a ring for an empty one
            float cx = (cell.left + cell.right) / 2, cy = (cell.top + cell.bottom) / 2, radius = 3 * s;
            auto dot = D2D1::RectF(cx - radius, cy - radius, cx + radius, cy + radius);
            if (occupied) render::fillRound(dc, dot, radius, render::color(t.fg, .7f));
            else render::strokeRound(dc, D2D1::RectF(dot.left + .6f * s, dot.top + .6f * s, dot.right - .6f * s, dot.bottom - .6f * s), radius, render::color(t.fg, .45f), 1.2f * s);
        } else if (occupied && !under) {
            float cx = (cell.left + cell.right) / 2;
            render::fillRound(dc, D2D1::RectF(cx - 2 * s, cell.bottom - 6 * s, cx + 2 * s, cell.bottom - 2 * s), 2 * s,
                              render::color(t.fg, .55f));
        }
        if (held > .001f) render::fillRound(dc, cell, ui::radius::Button * s, render::color(RGB(0, 0, 0), motion::pressDark(held)));
        if (under || beside) {
            int shown = under ? fit.shown : std::min(wins.count, panelspaces::MaxIcons);
            float side = under ? fit.side : 10.f * s, gap = 1.f * s;
            int more = wins.count - shown;
            float row = shown * side + (shown - 1) * gap + (beside && more > 0 ? gap + 12.f * s : 0.f);
            float x = (cell.left + cell.right - (vertical && beside ? side : row)) / 2;
            float y = under ? cell.bottom - 5.f * s - side : (cell.top + cell.bottom - (vertical && beside ? row : side)) / 2;
            if (beside) {
                float cx = (cell.left + cell.right) / 2, cy = (cell.top + cell.bottom) / 2;
                if (vertical) {
                    x = cx - side / 2;
                    y = cy + markAlong / 2 + 2.f * s;
                } else {
                    x = cx + markAlong / 2 + 2.f * s;
                    y = cy - side / 2;
                }
            }
            for (int n = 0; n < shown; ++n) {
                if (auto bitmap = spaceIconBitmap(p, dc, l, wins.w[n]))
                    dc->DrawBitmap(bitmap, render::iconRect(x + side / 2, y + side / 2, side / 2), 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                if (vertical && beside) y += side + gap;
                else x += side + gap;
            }
            if (beside && more > 0) {
                RECT plus{(LONG)x, (LONG)y, (LONG)(x + 12.f * s), (LONG)(y + side)};
                render::text(dc, write, L"+" + std::to_wstring(more), plus, face, 9.f * s, DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(t.fg, .7f),
                             DWRITE_TEXT_ALIGNMENT_CENTER);
            }
        }
        if (!marks) {
            RECT number = l.spaces[i];
            if (under) {
                number.bottom = number.top + (LONG)(15.f * s);
                if (fit.more > 0) number.right -= (LONG)(12.f * s);
            }
            render::text(dc, write, panelspaces::text(spaceStyle, spaceNames, i), number, face, ui::font::Paragraph * s,
                         active ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                         active ? render::color(t.accent) : render::color(t.fg, .7f), DWRITE_TEXT_ALIGNMENT_CENTER);
            if (under && fit.more > 0) {
                RECT plus = l.spaces[i];
                plus.left = plus.right - (LONG)(14.f * s);
                plus.bottom = plus.top + (LONG)(15.f * s);
                render::text(dc, write, L"+" + std::to_wstring(fit.more), plus, face, 9.f * s, DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(t.fg, .7f),
                             DWRITE_TEXT_ALIGNMENT_CENTER);
            }
        }
    }
    dc->SetTransform(shiftOf(panel::Block::Tasks));
    // The carried icon is drawn last, over the neighbours it passes, where the pointer is right now (read at the paint itself:
    // the frame message came a moment earlier, and the icon would trail the pointer by that much).
    if (p->dragging && p->dragWindow) {
        POINT cursor{};
        GetCursorPos(&cursor);
        ScreenToClient(p->w, &cursor);
        p->dragAt = vertical ? cursor.y : cursor.x;
    }
    std::vector<size_t> taskOrder;
    for (size_t i = 0; i < l.tasks.size() && i < p->tasks.size(); ++i)
        if (!(p->dragging && p->tasks[i] == p->dragWindow)) taskOrder.push_back(i);
    for (size_t i = 0; i < l.tasks.size() && i < p->tasks.size(); ++i)
        if (p->dragging && p->tasks[i] == p->dragWindow) taskOrder.push_back(i);
    for (size_t i : taskOrder) {
        {
            auto gliding = p->taskShift.find(p->tasks[i]); // a button on its way to a new place
            float slide = gliding == p->taskShift.end() ? 0.f : gliding->second;
            if (p->dragging && p->tasks[i] == p->dragWindow) slide = heldTaskSlide(p); // the carried one is under the pointer
            dc->SetTransform(D2D1::Matrix3x2F::Translation(vertical ? 0.f : slide, vertical ? slide : 0.f) * shiftOf(panel::Block::Tasks));
        }
        if (dividerButton(p, p->tasks[i])) { // between two groups of pins: a thin line across the strip (islands: the gap between plates is the divider)
            if (!l.islands.empty()) continue;
            const RECT& slot = l.tasks[i];
            float mid = vertical ? (slot.top + slot.bottom) / 2.f : (slot.left + slot.right) / 2.f;
            float across = vertical ? (slot.left + slot.right) / 2.f : (slot.top + slot.bottom) / 2.f;
            float half = 9.f * s, thick = std::max(1.f, 1.5f * s);
            D2D1_RECT_F line = vertical ? D2D1::RectF(across - half, mid - thick / 2, across + half, mid + thick / 2)
                                        : D2D1::RectF(mid - thick / 2, across - half, mid + thick / 2, across + half);
            render::fillRound(dc, line, thick / 2, render::color(t.fg, .3f));
            continue;
        }
        bool focused = buttonFocused(p, p->tasks[i]);
        {
            // A window is its icon: a square tile centred in the row, tinted while it has focus.
            RECT row = l.tasks[i];
            bool named = (int)i == p->titleTask && p->titleExtra > 0 && !p->shownTitle.empty(); // the button carries the window's name behind its icon
            if (named) row.right -= p->titleExtra; // the icon and the tile are laid out as in a plain button
            int side = std::min<int>(row.bottom-row.top, l.spaces.empty() ? row.right-row.left : l.spaces[0].right-l.spaces[0].left);
            int cx = (row.left + row.right) / 2, cy = (row.top + row.bottom) / 2;
            RECT tile{cx - side / 2, cy - side / 2, cx - side / 2 + side, cy - side / 2 + side};
            float held = p->press.of(PressTask + (int)i);
            auto pressed = ui::pressedBox(render::rect(tile), held, s);
            float hot = p->hoverAmounts[PressTask + (int)i];
            if (hot > 0) render::fillRound(dc, pressed, ui::radius::Button * s, render::color(t.fg, ui::alpha::Hover * hot));
            auto focIt = p->taskFocus.find(p->tasks[i]);
            float focusAmt = focIt != p->taskFocus.end() ? focIt->second : (focused ? 1.f : 0.f);
            if (focusAmt > .001f) {
                // Focus is the tinted tile alone: the accent dot under an element means "current desktop".
                auto wide = pressed;
                if (named) wide.right += (float)p->titleExtra; // the tint reaches over the name
                render::fillRound(dc, wide, ui::radius::Button * s, render::color(t.accent, .16f * focusAmt));
            }
            if (named) {
                RECT box{(LONG)pressed.right, tile.top, row.right + p->titleExtra - (LONG)(8 * s), tile.bottom};
                render::text(dc, write, p->shownTitle, box, face, ui::font::scaled(13.f) * s, DWRITE_FONT_WEIGHT_NORMAL,
                             partInk(t, titleColor, focused ? .95f : .8f), DWRITE_TEXT_ALIGNMENT_LEADING);
            }
            if (p->dragging && p->tasks[i] == p->dragWindow) // the icon being carried
                render::fillRound(dc, pressed, ui::radius::Button * s, render::color(t.fg, .14f));
            if (held > .001f) render::fillRound(dc, pressed, ui::radius::Button * s, render::color(RGB(0, 0, 0), motion::pressDark(held)));
            int size = iconpixels::crispSize(std::max(16, side * 2 / 3)); // 20 dp in the default 30 dp tile; grows with a thicker panel
            auto found = p->icons.find(p->tasks[i]);
            ID2D1Bitmap* bitmap = nullptr;
            if (found != p->icons.end()) {
                auto& entry = found->second;
                if (!entry.bitmap || entry.size != size) {
                    render::release(entry.bitmap);
                    entry.bitmap = render::iconBitmap(dc, entry.icon, size, render::rgbOf(p->theme.bg), render::rgbOf(p->theme.fg));
                    entry.size = entry.bitmap ? size : 0;
                }
                bitmap = entry.bitmap;
            }
            if (explorerButton(p, p->tasks[i])) {
                // Explorer in the panel's own flat style, still read as the Windows folder: a darker back with a tab, the
                // lighter front and the coloured strip along it (theme warning = the folder yellow, accent = the strip).
                float k = size / 20.f * (1 - ui::press::Scale * held);
                bool elsewhere = GetPropW(p->tasks[i], L"NotNow.Hidden") &&
                                 (!IsWindowVisible(p->tasks[i]) || GetPropW(p->tasks[i], L"NotNow.WorkspaceCloak"));
                float a = elsewhere ? .6f : 1.f;
                auto back = render::color(ui::blend(t.warning, t.bg, 70), a), front = render::color(t.warning, a);
                render::fillRound(dc, D2D1::RectF(cx - 9 * k, cy - 7.5f * k, cx - 1 * k, cy - 3 * k), 1.5f * k, back);
                render::fillRound(dc, D2D1::RectF(cx - 9 * k, cy - 5 * k, cx + 9 * k, cy + 7.5f * k), 2 * k, back);
                render::fillRound(dc, D2D1::RectF(cx - 9 * k, cy - 2 * k, cx + 9 * k, cy + 7.5f * k), 2 * k, front);
                render::fillRound(dc, D2D1::RectF(cx - 5 * k, cy + 3.2f * k, cx + 5 * k, cy + 5 * k), .9f * k, render::color(t.accent, a));
            } else if (bitmap) {
                float half = size / 2.f * (1 - ui::press::Scale * held);
                bool elsewhere = GetPropW(p->tasks[i], L"NotNow.Hidden") &&
                                 (!IsWindowVisible(p->tasks[i]) || GetPropW(p->tasks[i], L"NotNow.WorkspaceCloak")); // another workspace
                // Full strength like the Windows taskbar (a dimmed icon looks washed out); only another workspace is faded.
                dc->DrawBitmap(bitmap, render::iconRect((float)cx, (float)cy, half), elsewhere ? .6f : 1.f,
                               D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            } else {
                auto name = title(p->tasks[i]);
                render::text(dc, write, name.empty() ? L"?" : name.substr(0, 1), tile, face, ui::font::Title * s, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                             focused ? render::color(t.fg) : render::color(t.fg, .65f), DWRITE_TEXT_ALIGNMENT_CENTER);
            }
            if (!isPinProxy(p->tasks[i])) {
                // A running program, as in the Windows taskbar: a short bar under the icon, longer and in the accent while the
                // program has focus; several windows add a faint second bar behind it.
                size_t open = windowsOf(p, p->tasks[i]).size();
                float barH = std::max(2.f, 3 * s), barW = (focused ? 14.f : 6.f) * s;
                float bx = (float)((tile.left + tile.right) / 2) - barW / 2, by = (float)tile.bottom - barH - 1.5f * s;
                if (open > 1) render::fillRound(dc, D2D1::RectF(bx + 3 * s, by, bx + barW + 3 * s, by + barH), barH / 2, render::color(t.fg, .35f));
                render::fillRound(dc, D2D1::RectF(bx, by, bx + barW, by + barH), barH / 2, focused ? render::color(t.accent) : render::color(t.fg, .7f));
            }
            if (auto count = windowsOf(p, p->tasks[i]).size(); count > 1) { // several windows share this button: how many
                float bw = 13 * s, bh = 12 * s, bx = (float)tile.left + 2 * s, by = (float)tile.top + 2 * s;
                render::fillRound(dc, D2D1::RectF(bx, by, bx + bw, by + bh), bh / 2, render::color(t.accent, .9f));
                RECT cell{(LONG)bx, (LONG)by, (LONG)(bx + bw), (LONG)(by + bh)};
                render::text(dc, write, std::to_wstring(std::min<size_t>(count, 9)), cell, face, 9.f * s, DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(skin::onAccent(t.accent)), DWRITE_TEXT_ALIGNMENT_CENTER);
            }
            if (GetPropW(p->tasks[i], L"NotNow.Pinned")) { // a pinned window: a small push-pin badge on the corner of its tile
                float r = 6.f * s, px = tile.right - r - 1.5f * s, py = tile.top + r + 1.5f * s;
                auto ink = render::color(skin::onAccent(t.accent));
                render::fillRound(dc, D2D1::RectF(px - r, py - r, px + r, py + r), r, render::color(t.accent));
                render::fillRound(dc, D2D1::RectF(px - 1.7f * s, py - 4.f * s, px + 1.7f * s, py - 0.6f * s), .7f * s, ink); // head
                render::fillRound(dc, D2D1::RectF(px - 3.f * s, py - 0.6f * s, px + 3.f * s, py + .7f * s), .5f * s, ink);    // bar
                render::fillRound(dc, D2D1::RectF(px - .55f * s, py + .7f * s, px + .55f * s, py + 3.8f * s), .5f * s, ink); // needle
            }
            if (trayDot(p, p->tasks[i])) { // closed to the tray, something new: a dot on the corner of the tile
                float r = 4.5f * s, px = tile.right - r - 2.f * s, py = tile.top + r + 2.f * s;
                render::fillRound(dc, D2D1::RectF(px - r - 1.5f * s, py - r - 1.5f * s, px + r + 1.5f * s, py + r + 1.5f * s), r + 1.5f * s, render::color(t.bg));
                render::fillRound(dc, D2D1::RectF(px - r, py - r, px + r, py + r), r, render::color(t.accent));
            }
            bool hasOverlay = false;
            if (auto state = groupEntry(p, p->tasks[i])) {
                if (state->attention && !focused) {
                    render::strokeRound(dc, render::rect(tile), ui::radius::Button * s, render::color(t.warning, .9f), 1.5f * s);
                    float r = 3.f * s, px = tile.left + 5.f * s, py = tile.bottom - 5.f * s;
                    render::fillRound(dc, D2D1::RectF(px-r,py-r,px+r,py+r),r,render::color(t.warning));
                }
                if (state->progress) { // the application's own progress, a thin bar along the bottom of the tile
                    float inset = 5 * s, bar = std::max(2.f, 3 * s), y = tile.bottom - 3 * s - bar;
                    D2D1_RECT_F track{(float)tile.left + inset, y, (float)tile.right - inset, y + bar};
                    render::fillRound(dc, track, bar / 2, render::color(t.fg, .22f));
                    auto tone = state->progress == tasknotify::Error ? t.danger : state->progress == tasknotify::Paused ? t.warning : t.accent;
                    float width = track.right - track.left, from = track.left, to = track.left;
                    if (state->progress == tasknotify::Indeterminate) { // a short piece sliding to and fro
                        double phase = fmod(vsync::nowMs() / 1100.0, 1.0);
                        float centre = (float)(.5 - .5 * cos(phase * 6.2831853)), piece = width * .35f;
                        from = track.left + (width - piece) * centre; to = from + piece;
                    } else to = track.left + width * state->value;
                    if (to > from) render::fillRound(dc, D2D1::RectF(from, track.top, to, track.bottom), bar / 2, render::color(tone));
                }
                if (state->overlay) {
                    hasOverlay = true;
                    auto& entry = p->icons[p->tasks[i]];
                    int badge = std::max(10, (int)(12 * s));
                    if (!entry.overlayBitmap || entry.overlayRevision != state->revision || entry.overlaySize != badge) {
                        render::release(entry.overlayBitmap);
                        entry.overlayBitmap = render::iconBitmap(dc, state->overlay, badge, render::rgbOf(t.bg), render::rgbOf(t.warning));
                        entry.overlayRevision = state->revision; entry.overlaySize = badge;
                    }
                    if (entry.overlayBitmap) dc->DrawBitmap(entry.overlayBitmap, D2D1::RectF(tile.right-badge,tile.bottom-badge,(float)tile.right,(float)tile.bottom),1.f,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                }
            }
            if (!hasOverlay && taskElevated(p->tasks[i])) {
                float r = 4.5f * s, px = (float)tile.right - r - 1.5f * s, py = (float)tile.bottom - r - 1.5f * s;
                auto halo = render::color(t.bg);
                render::fillRound(dc, D2D1::RectF(px - r - 1.2f * s, py - r - 1.2f * s, px + r + 1.2f * s, py + r + 1.2f * s), r + 1.2f * s, halo);
                render::fillRound(dc, D2D1::RectF(px - r, py - r, px + r, py + r), r * .7f, render::color(t.warning));
                render::fillRound(dc, D2D1::RectF(px - .7f * s, py - 2.3f * s, px + .7f * s, py + .7f * s), .4f * s, halo);
                render::fillRound(dc, D2D1::RectF(px - .7f * s, py + 1.3f * s, px + .7f * s, py + 2.5f * s), .5f * s, halo);
            }
            continue;
        }
    }
    dc->SetTransform(shiftOf(panel::Block::Desktop));
    if (shownPart(panel::Block::Desktop)) { // the show-desktop corner: a thin line, a soft tint under the pointer
        const RECT& slot = l.desktop;
        float hot = p->hoverAmounts[PressDesktop];
        auto box = render::rect(slot);
        if (hot > 0) render::fillRound(dc, box, ui::radius::Button * s, render::color(t.fg, ui::alpha::Hover * hot));
        float mid = vertical ? (slot.top + slot.bottom) / 2.f : (slot.left + slot.right) / 2.f;
        float across = vertical ? (slot.left + slot.right) / 2.f : (slot.top + slot.bottom) / 2.f;
        float half = std::max(6.f * s, (vertical ? slot.right - slot.left : slot.bottom - slot.top) * .28f), thick = std::max(1.f, 1.5f * s);
        D2D1_RECT_F line = vertical ? D2D1::RectF(across - half, mid - thick / 2, across + half, mid + thick / 2)
                                    : D2D1::RectF(mid - thick / 2, across - half, mid + thick / 2, across + half);
        render::fillRound(dc, line, thick / 2, render::color(t.fg, .45f + .4f * hot));
    }
    dc->SetTransform(shiftOf(panel::Block::Mode));
    if (windowModule && shownPart(panel::Block::Mode) && l.mode.right>l.mode.left) {
        // Tiling state as a glyph (no word to translate or to squeeze into a vertical panel): three tiles while the
        // layout manages windows, two overlapping free windows while it is paused. The tooltip names it.
        float modeHeld = p->press.of(PressMode);
        auto modeBox = ui::pressedBox(render::rect(l.mode), modeHeld, s);
        float hot = p->modeAmount;
        if (hot > .001f) render::fillRound(dc, modeBox, ui::radius::Button * s, render::color(t.fg, ui::alpha::Hover * hot));
        if (modeHeld > .001f) render::fillRound(dc, modeBox, ui::radius::Button * s, render::color(RGB(0, 0, 0), motion::pressDark(modeHeld)));
        ID2D1SolidColorBrush* ink = nullptr;
        dc->CreateSolidColorBrush(render::color(tiled ? t.accent : t.fg, tiled ? .95f : .7f), &ink);
        if (ink) {
            float cx = (l.mode.left + l.mode.right) / 2.f, cy = (l.mode.top + l.mode.bottom) / 2.f;
            float w = 15 * s, h = 11 * s, g = 1.6f * s, r = 1.6f * s, stroke = 1.3f * s;
            float left = cx - w / 2, top = cy - h / 2;
            if (tiled) {
                float master = w * .55f;
                dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(left, top, left + master - g / 2, top + h), r, r), ink);
                dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(left + master + g / 2, top, left + w, cy - g / 2), r, r), ink);
                dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(left + master + g / 2, cy + g / 2, left + w, top + h), r, r), ink);
            } else {
                dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(left, top, left + w * .7f, top + h * .7f), r, r), ink, stroke);
                dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(left + w * .3f, top + h * .3f, left + w, top + h), r, r), ink);
            }
            render::release(ink);
        }
    }
    dc->SetTransform(shiftOf(panel::Block::Clock));
    if (shownPart(panel::Block::Clock)) {
    SYSTEMTIME now;
    GetLocalTime(&now);
    // The clock is a button: one pill (the same height as the other pills of the bar) holds both lines, centred in it
    // on every edge, so the time and the date line up and the hover highlight has equal padding all round.
    RECT clockPill = l.clock;
    if (vertical)
        InflateRect(&clockPill, -(LONG)(4 * s), -(LONG)(3 * s));
    else {
        long barH = l.bar.bottom - l.bar.top, h = std::min<long>((long)(34 * s), std::max<long>(1, barH - (long)(8 * s)));
        long mid = (l.bar.top + l.bar.bottom) / 2;
        clockPill = {l.clock.left, mid - h / 2, l.clock.right, mid - h / 2 + h};
    }
    float clockHeld = p->press.of(PressClock);
    if (p->clockAmount > .01f || clockHeld > .001f) { // hover / press feedback
        auto edge = ui::pressedBox(render::rect(clockPill), clockHeld, s);
        render::fillRound(dc, edge, ui::radius::Button * s, render::color(t.fg, .10f * p->clockAmount));
        if (clockHeld > .001f) render::fillRound(dc, edge, ui::radius::Button * s, render::color(RGB(0, 0, 0), motion::pressDark(clockHeld)));
        render::strokeRound(dc, D2D1::RectF(edge.left + .5f, edge.top + .5f, edge.right - .5f, edge.bottom - .5f), ui::radius::Button * s,
                            render::color(t.fg, .10f * p->clockAmount), 1.f);
    }
    float clockH = (float)(clockPill.bottom - clockPill.top);
    // Seconds on a narrow vertical bar: a smaller time so "12:34:56" fits the column.
    float timeSize = vertical ? 12.f : 13.f;
    auto shownTime = [&] { return vertical ? clockTimeStacked(now) : clockTime(now); };
    // A Focus session is running: on a horizontal bar its minutes left take the date's line (accent colour), on a vertical one the time turns accent.
    bool focusLine_ = p->focusShown > 0 && !vertical;
    auto timeInk = [&] { return p->focusShown > 0 && vertical ? render::color(t.accent, 1.f) : partInk(t, clockColor, 1.f); };
    if (clockDateShown || focusLine_) {
        // Vertical: the time lines and the two date lines share the pill by their line count (the pill is made tall enough by the panel).
        float share = .54f;
        if (vertical) {
            auto stacked = shownTime();
            int timeLines = 1 + (int)std::count(stacked.begin(), stacked.end(), L'\n');
            share = timeLines / (timeLines + 2.f * .8f);
        }
        RECT upper{clockPill.left, clockPill.top, clockPill.right, clockPill.top + (LONG)(clockH * (vertical ? share : .54f))};
        RECT lower{clockPill.left, clockPill.top + (LONG)(clockH * (vertical ? share : .46f)), clockPill.right, clockPill.bottom};
        render::text(dc, write, shownTime(), upper, face, ui::font::scaled(timeSize) * s, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                     timeInk(), DWRITE_TEXT_ALIGNMENT_CENTER);
        if (focusLine_)
            render::text(dc, write, focusLine(p->focusShown), lower, face, ui::font::scaled(11.f) * s, DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(t.accent, 1.f), DWRITE_TEXT_ALIGNMENT_CENTER);
        else render::text(dc, write, vertical ? clockDateStacked(now) : clockDate(now), lower, face, ui::font::scaled(vertical ? 10.f : 11.f) * s,
                     DWRITE_FONT_WEIGHT_NORMAL, render::color(t.fg, .6f + .25f * p->clockAmount), DWRITE_TEXT_ALIGNMENT_CENTER);
    } else // the time alone, centred in the pill and a little larger
        render::text(dc, write, shownTime(), clockPill, face, ui::font::scaled(timeSize + 1.f) * s, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                     timeInk(), DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
    if (editingOn(p) && p->dragging) { // the thirds of the bar while a part is carried: let go in one of them and it joins that zone
        for (int third = 1; third <= 2; ++third) {
            float mark = vertical ? l.bar.top + (l.bar.bottom - l.bar.top) * third / 3.f : l.bar.left + (l.bar.right - l.bar.left) * third / 3.f;
            D2D1_RECT_F line = vertical ? D2D1::RectF((float)l.bar.left + 6 * s, mark - .5f, (float)l.bar.right - 6 * s, mark + .5f)
                                        : D2D1::RectF(mark - .5f, (float)l.bar.top + 4 * s, mark + .5f, (float)l.bar.bottom - 4 * s);
            render::fillRound(dc, line, 0.f, render::color(t.accent, .35f));
        }
    }
    if (editingOn(p)) {
        // Every part is a frame to grab; the one in the hand is filled. The tray window is hidden, so its frame is labelled.
        // A tray widget is drawn by the tray module itself (tray_preview.hpp): the same icons, text and widths as on the live bar. One that the
        // live tray does not show (switched off, no battery here) is the same picture, veiled.
        const auto& pictures = trayPictures();
        auto widgetMark = [&](const std::wstring& name, const RECT& at) {
            bool live = !pictures.live || pictures.live(name.c_str()) == 1;
            if (pictures.paint)
                pictures.paint(dc, name.c_str(), &at, s, live ? 1.f : .5f);
            else
                render::text(dc, write, widgetLabel(name), at, face, ui::font::scaled(9.5f) * s, DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(t.fg, .85f),
                             DWRITE_TEXT_ALIGNMENT_CENTER);
        };
        for (int i = 0; i < panel::BlockCount; ++i) {
            RECT r = l.block[i];
            if (r.right <= r.left || r.bottom <= r.top) continue;
            auto box = render::rect(r);
            box = D2D1::RectF(box.left + 1 * s, box.top + 1 * s, box.right - 1 * s, box.bottom - 1 * s);
            dc->SetTransform(shiftOf((panel::Block)i));
            bool held = p->dragBlock == i || editSelected==i;
            // Parts stay as they are (no frames, owner 13.11.2026); only the one picked or in the hand is tinted, softly.
            if (held) render::fillRound(dc, box, ui::radius::Button * s, render::color(t.accent, .16f));
            if (i == (int)panel::Block::Tray) {
                auto chips = trayChips(p);
                if (chips.empty())
                    render::text(dc, write, tr::pick(L"Tray icons", L"Значки"), r, face, ui::font::Paragraph * s, DWRITE_FONT_WEIGHT_NORMAL,
                                 render::color(t.accent, .8f), DWRITE_TEXT_ALIGNMENT_CENTER);
                for (size_t c = 0; c < chips.size(); ++c) { // the tray widgets: drag one along the row to put it elsewhere
                    bool held = (int)c == p->dragChip || (int)c == editChip;
                    if (held) render::fillRound(dc, render::rect(chips[c]), ui::radius::Button * s, render::color(t.accent, .26f));
                    widgetMark(widgetOrder[c], chips[c]);
                }
                if (pictures.rest && !chips.empty()) { // and what follows them in the live tray: the drawer button, the other modules
                    RECT after = chips.back();
                    if (vertical) { after.top = after.bottom; after.bottom = r.bottom; }
                    else { after.left = after.right; after.right = r.right; }
                    pictures.rest(dc, &after, s);
                }
            }
            if (panel::isWidget((panel::Block)i)) // a tray widget on the bar: its icon (its window is hidden while editing)
                widgetMark(panel::widgetOf((panel::Block)i), r);
            if (partsHidden & (1u << i)) { // not shown outside edit mode: veiled, and named so it can be told from the others
                render::fillRound(dc, box, ui::radius::Button * s, render::color(t.bg, .78f));
                if (!vertical)
                    render::text(dc, write, tr::pick(L"hidden", L"скрыто"), r, face, ui::font::Paragraph * s, DWRITE_FONT_WEIGHT_NORMAL,
                                 render::color(t.fg, .7f), DWRITE_TEXT_ALIGNMENT_CENTER);
            }
        }
    }
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
    if (editing && !editingOn(p) && offHere(p)) { // another monitor's bar switched off in the draft: veiled, a click picks it to switch it on
        render::fillRound(dc, bar, radius, render::color(t.bg, .82f));
        render::text(dc, write, vertical ? tr::pick(L"Off", L"Выкл.") : tr::pick(L"Hidden on this screen: click to change", L"Скрыта на этом экране — нажмите, чтобы изменить"),
                     l.bar, face, ui::font::Paragraph * s, DWRITE_FONT_WEIGHT_NORMAL, render::color(t.fg, .75f), DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    if (!p->buttonStyleDpi || p->buttonStyleDpi != p->dpi || GetTickCount64() - p->buttonStyleAt > 1000) {
        p->buttonStyle.init(host.config, p->dpi);
        p->buttonStyleDpi = p->dpi;
        p->buttonStyleAt = GetTickCount64();
    }
    ui::Canvas buttons{dc, write, p->buttonStyle};
    // `glyph` (vertical panel): an icon in place of the caption, drawn in the button's own cell
    auto button = [&](RECT r, const wchar_t* text, int key, bool primary = false, wchar_t glyph = 0) {
        if (r.right <= r.left) return;
        ui::State state; state.hot = p->hoverAmounts[key]; state.pressed = p->press.of(key);
        ui::button(buttons, render::rect(r), glyph ? L"" : text, primary ? ui::Kind::Primary : ui::Kind::Normal, state);
        if (glyph) ui::icons::draw(buttons, glyph, render::rect(r), render::color(buttons.st.fg), text);
    };
    button(l.more, vertical ? L"…" : tr::pick(L"More", L"Ещё"), PressMore, false, vertical ? ui::icons::More : 0);
    p->surface.end();
    return true;
}
// GDI fallback when Direct3D/DirectComposition is unavailable: same layout, square shapes.
static void drawGdi(Panel* p, HDC target, const RECT& r, const panel::Layout& l) {
    auto dc = CreateCompatibleDC(target);
    auto bmp = CreateCompatibleBitmap(target, std::max(1L, r.right), std::max(1L, r.bottom));
    auto old = SelectObject(dc, bmp);
    auto font = SelectObject(dc, p->theme.font);
    FillRect(dc, &r, p->theme.brush);
    bool vertical = panel::isVertical(edge);
    if (l.launch.right > l.launch.left) {
        int cx = (l.launch.left + l.launch.right) / 2, cy = (l.launch.top + l.launch.bottom) / 2;
        int radius = std::max(6, MulDiv(7, p->dpi, 96)), nudge = MulDiv(2, p->dpi, 96);
        LOGBRUSH ink{BS_SOLID, p->theme.fg, 0};
        HPEN pen = ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_ROUND, std::max(1, MulDiv(2, p->dpi, 96)), &ink, 0, nullptr);
        auto oldPen = SelectObject(dc, pen);
        auto oldBrush = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
        Ellipse(dc, cx - radius - nudge, cy - radius - nudge, cx + radius - nudge, cy + radius - nudge);
        int x0 = cx + MulDiv(4, p->dpi, 96), y0 = cy + MulDiv(4, p->dpi, 96);
        MoveToEx(dc, x0, y0, nullptr);
        LineTo(dc, x0 + MulDiv(6, p->dpi, 96), y0 + MulDiv(6, p->dpi, 96));
        SelectObject(dc, oldBrush);
        SelectObject(dc, oldPen);
        DeleteObject(pen);
    }
    if (l.logo.right > l.logo.left)
        label(dc, l.logo, safemode::active() ? L"SAFE MODE" : (vertical ? logoText : L"      " + logoText), safemode::active() ? p->theme.warning : p->theme.accent,
              vertical ? DT_CENTER | DT_SINGLELINE | DT_VCENTER : DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    bool gdiMarks = spaceStyle == panelspaces::Style::Dots || spaceStyle == panelspaces::Style::Pills;
    float gdiS = p->dpi / 96.f;
    for (size_t i = 0; i < l.spaces.size(); ++i) {
        auto wins = collectSpaceWins(p, (int)i);
        auto fit = panelspaces::fitUnderNumber((float)(l.spaces[i].right - l.spaces[i].left), (float)(l.spaces[i].bottom - l.spaces[i].top), gdiS, wins.count);
        bool under = !gdiMarks && fit.side > 0.f;
        RECT number = l.spaces[i];
        if (under) number.bottom = number.top + (LONG)(15.f * gdiS);
        label(dc, number, gdiMarks ? std::wstring(L"•") : panelspaces::text(spaceStyle, spaceNames, i),
              (int)i == current ? p->theme.accent : p->theme.muted,
              DT_CENTER | DT_SINGLELINE | DT_VCENTER);
        if (!under) continue;
        int shown = fit.shown;
        float gap = gdiS, row = shown * fit.side + (shown - 1) * gap;
        float x = ((l.spaces[i].left + l.spaces[i].right) - row) / 2.f;
        float y = l.spaces[i].bottom - 5.f * gdiS - fit.side;
        for (int n = 0; n < shown; ++n) {
            if (auto entry = spaceIconEntry(p, wins.w[n]); entry && entry->icon)
                DrawIconEx(dc, (int)x, (int)y, entry->icon, (int)fit.side, (int)fit.side, 0, nullptr, DI_NORMAL);
            x += fit.side + gap;
        }
        if (fit.more > 0) {
            RECT plus = l.spaces[i];
            plus.left = plus.right - (LONG)(14.f * gdiS);
            plus.bottom = plus.top + (LONG)(15.f * gdiS);
            label(dc, plus, L"+" + std::to_wstring(fit.more), p->theme.muted, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
        }
    }
    auto foreground = GetForegroundWindow();
    for (size_t i = 0; i < l.tasks.size() && i < p->tasks.size(); ++i) {
        {
            auto found = p->icons.find(p->tasks[i]);
            const RECT& row = l.tasks[i];
            if (p->tasks[i] == foreground) { // focus = a tinted tile behind the icon (no underline: that marks the desktop)
                int cx = (row.left + row.right) / 2, cy = (row.top + row.bottom) / 2, half = std::min<int>(row.bottom - row.top, row.right - row.left) / 2;
                RECT tile{cx - half, cy - half, cx + half, cy + half};
                auto tint = CreateSolidBrush(ui::blend(p->theme.bg, p->theme.accent, 16));
                FillRect(dc, &tile, tint);
                DeleteObject(tint);
            }
            if (found != p->icons.end() && found->second.icon)
                DrawIconEx(dc, (row.left + row.right) / 2 - 10, (row.top + row.bottom) / 2 - 10, found->second.icon, 20, 20, 0,
                           nullptr, DI_NORMAL);
            else
                label(dc, row, title(p->tasks[i]).substr(0, 1), p->tasks[i] == foreground ? p->theme.accent : p->theme.fg,
                      DT_CENTER | DT_SINGLELINE | DT_VCENTER);
            if (GetPropW(p->tasks[i], L"NotNow.Pinned")) {
                RECT dot{row.right - 9, row.top + 4, row.right - 4, row.top + 9};
                auto accent = CreateSolidBrush(p->theme.accent);
                FillRect(dc, &dot, accent);
                DeleteObject(accent);
            }
            if (trayDot(p, p->tasks[i])) {
                RECT dot{row.right - 9, row.top + 4, row.right - 3, row.top + 10};
                auto accent = CreateSolidBrush(p->theme.accent);
                FillRect(dc, &dot, accent);
                DeleteObject(accent);
            }
            if (auto state = groupEntry(p, p->tasks[i])) {
                int badge = std::max(10, MulDiv(12,p->dpi,96));
                if (state->overlay) DrawIconEx(dc,row.right-badge,row.bottom-badge,state->overlay,badge,badge,0,nullptr,DI_NORMAL);
                if (state->attention && p->tasks[i] != foreground) {
                    RECT dot{row.left+2,row.bottom-8,row.left+8,row.bottom-2};
                    auto warning = CreateSolidBrush(p->theme.warning); FillRect(dc,&dot,warning); DeleteObject(warning);
                }
            } else if (taskElevated(p->tasks[i])) {
                RECT dot{row.right - 8, row.bottom - 8, row.right - 2, row.bottom - 2};
                auto warning = CreateSolidBrush(p->theme.warning); FillRect(dc, &dot, warning); DeleteObject(warning);
            }
            continue;
        }
    }
    if (windowModule)
        label(dc, l.mode, tiled ? tr::pick(L"TILE", L"ТАЙЛ") : tr::pick(L"FREE", L"СВОБ"), p->theme.muted, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SYSTEMTIME now;
    GetLocalTime(&now);
    if (!clockDateShown)
        label(dc, l.clock, clockTime(now), p->theme.fg, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    else if (vertical)
        label(dc, l.clock, clockTime(now) + L"\n" + clockDateShort(now), p->theme.fg, DT_CENTER | DT_VCENTER | DT_WORDBREAK);
    else
        label(dc, l.clock, clockDate(now) + L"  " + clockTime(now), p->theme.fg, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    label(dc, l.more, vertical ? L"…" : tr::pick(L"More", L"Ещё"), p->theme.fg, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    BitBlt(target, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, font);
    SelectObject(dc, old);
    DeleteObject(bmp);
    DeleteDC(dc);
}
