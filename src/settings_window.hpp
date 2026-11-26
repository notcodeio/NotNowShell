#pragma once
// Part of launcher.cpp: "NotNow Shell settings", a window of its own (13.11.2026, owner). Windows 11 Settings layout: the
// sections are listed on the left (with a search box that filters the settings of this window), the page of the chosen section
// is on the right. The page itself is preferences::Page (ui_settings_page.hpp) in its `wide` mode; this file only holds the
// window, the section list, the search and the remembered size and position.
namespace settingswin {
static constexpr UINT FrameMsg = WM_APP + 75;
static constexpr UINT_PTR SaveTimer = 90;
static HWND hwnd = nullptr, edit = nullptr;
static bool classRegistered = false;
static render::HwndTarget target;
static std::unique_ptr<preferences::Page> page;
static vsync::Pump pump;
static bool running = false;
static double lastFrame = 0;
static WNDPROC oldEdit = nullptr;
static HFONT editFont = nullptr;
static HBRUSH editBrush = nullptr;
static ui::Press press; // the held section or found setting
static std::vector<float> hot;
static int hoverRow = -1, navScroll = 0;
static float navScrollF = 0.f;
static bool trackingLeave = false;
struct Hit {
    int group;
    std::wstring section, key, label, where;
};
static std::vector<Hit> hits;
static std::wstring needle;
static std::wstring searchText() {
    std::wstring text(GetWindowTextLengthW(edit) + 1, L'\0');
    text.resize(GetWindowTextW(edit, text.data(), (int)text.size()));
    return text;
}
static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);

static ui::Style& style() { return page->style; }
static int px(float value) { return (int)std::lround(style().px(value)); }
static int navWidth() { return px(264); }
static int itemHeight() { return px((float)ui::density::rows(36)); }
static int itemStep() { return itemHeight() + px(2); }
static int hitHeight() { return px((float)ui::density::rows(52)); }
static int listTop() { return px(64); }
static bool searching() { return !needle.empty(); }
static int rowCount() { return searching() ? (int)hits.size() : preferences::WideCount; }
static int rowStep() { return searching() ? hitHeight() : itemStep(); }
static int listSpan() { return rowCount() * rowStep(); }
static RECT searchBox() { return RECT{px(12), px(12), navWidth() - px(12), px(48)}; }
static RECT client() {
    RECT r{};
    GetClientRect(hwnd, &r);
    return r;
}
static void clampScroll() {
    int room = client().bottom - listTop() - px(8);
    int limit = std::max(0, listSpan() - room);
    navScroll = std::clamp(navScroll, 0, limit);
    navScrollF = std::clamp(navScrollF, 0.f, (float)limit);
}
static RECT rowBox(int index) {
    int top = listTop() + index * rowStep() - (int)std::lround(navScrollF);
    return RECT{px(8), top, navWidth() - px(8), top + (searching() ? hitHeight() : itemHeight())};
}
static int rowAt(int x, int y) {
    if (x < 0 || x >= navWidth() || y < listTop()) return -1;
    int index = (y - listTop() + (int)std::lround(navScrollF)) / rowStep();
    return index >= 0 && index < rowCount() ? index : -1;
}
static void kick() {
    if (!hwnd || running) return;
    running = true;
    lastFrame = vsync::nowMs();
    pump.enable(true);
}
static void layoutPage() {
    RECT r = client();
    page->originX = navWidth();
    page->top = px((float)preferences::Page::TopDp);
    page->rowHeight = px((float)ui::density::rows(50));
    int room = r.bottom - page->top - page->editorExtra() - px((float)preferences::Page::FooterDp);
    page->visibleRows = std::max(1, room / std::max(1, page->rowHeight));
    page->ensureVisible();
}
static void placeEdit() {
    auto box = searchBox();
    int height = px(22);
    if (editFont) { // the line is as tall as the font: a single-line EDIT puts its text at the top, so any spare height shows as text sitting high
        HDC dc = GetDC(edit);
        HGDIOBJ old = SelectObject(dc, editFont);
        TEXTMETRICW metrics{};
        if (GetTextMetricsW(dc, &metrics)) height = metrics.tmHeight;
        SelectObject(dc, old);
        ReleaseDC(edit, dc);
    }
    MoveWindow(edit, box.left + px(36), box.top + (box.bottom - box.top - height) / 2, box.right - box.left - px(36) - px(10), height, TRUE);
}
static void skinEdit() {
    if (editFont) DeleteObject(editFont);
    if (editBrush) DeleteObject(editBrush);
    editFont = CreateFontW(-(int)std::lround(style().px(ui::font::Text)), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, style().face.c_str());
    editBrush = CreateSolidBrush(style().field);
    SendMessageW(edit, WM_SETFONT, (WPARAM)editFont, TRUE);
    placeEdit();
    // The title bar follows the theme (Windows 11; older versions ignore these attributes).
    BOOL dark = !skin::isLight(style().bg);
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    if (!style().contrast) {
        COLORREF caption = style().chrome, text = style().fg, border = style().chrome;
        DwmSetWindowAttribute(hwnd, 35 /* DWMWA_CAPTION_COLOR */, &caption, sizeof(caption));
        DwmSetWindowAttribute(hwnd, 36 /* DWMWA_TEXT_COLOR */, &text, sizeof(text));
        DwmSetWindowAttribute(hwnd, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof(border));
    }
    DWORD corner = ui::radius::windowCorners();
    DwmSetWindowAttribute(hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof(corner));
}
// ---- search: the settings of this window by name (in either language) --------------------------------------------------
static void buildHits() {
    hits.clear();
    needle = searchFold(searchText());
    while (!needle.empty() && needle.front() == L' ') needle.erase(needle.begin());
    if (needle.empty()) return;
    for (int row = 0; row < preferences::WideCount; ++row) { // a section found by its own name
        int group = preferences::WideOrder[row];
        if (searchFold(preferences::groupName(group)).find(needle) != std::wstring::npos)
            hits.push_back({group, L"", L"", preferences::groupName(group), L""});
    }
    auto now = tr::forced();
    std::set<std::wstring> seen;
    for (auto& field : preferences::fields()) {
        if (field.group == preferences::NoPage || field.section.empty() || field.section[0] == L'@') continue;
        auto name = preferences::fieldName(field);
        if (name.empty() || !seen.insert(name).second) continue;
        tr::forced() = tr::russian() ? 1 : 2; // the same name in the other language: both find it
        auto other = preferences::fieldName(field);
        tr::forced() = now;
        int group = field.group; // a row shown on another page opens that page; a row left to the INI is not offered
        if (preferences::offPage(field)) {
            if (field.section == L"ui") group = preferences::AboutGroup;
            else if (field.section == L"explorer" || field.section == L"modules") group = preferences::AdvancedGroup;
            else if (field.section != L"appearance" && field.section != L"clock") continue;
        }
        if (preferences::wideRow(group) < 0) continue;
        if (searchFold(name).find(needle) == std::wstring::npos && searchFold(other).find(needle) == std::wstring::npos) continue;
        hits.push_back({group, field.section, field.key, name, preferences::groupName(group)});
        if (hits.size() >= 60) break;
    }
    tr::forced() = now;
}
static void onSearch() {
    buildHits();
    navScroll = 0;
    navScrollF = 0.f;
    hoverRow = -1;
    hot.assign(rowCount(), 0.f);
    kick();
    InvalidateRect(hwnd, nullptr, FALSE);
}
static void showSection(int group) {
    page->enterWide(group);
    layoutPage();
    kick();
}
static void chooseRow(int index) {
    if (index < 0 || index >= rowCount()) return;
    if (!searching()) {
        showSection(preferences::WideOrder[index]);
        return;
    }
    auto hit = hits[index];
    SetWindowTextW(edit, L""); // the list of sections comes back with the found one chosen
    buildHits();
    hot.assign(rowCount(), 0.f);
    if (hit.section.empty()) showSection(hit.group);
    else {
        page->enterWide(hit.group);
        layoutPage();
        page->reveal(hit.group, hit.section, hit.key);
    }
    int row = preferences::wideRow(hit.group);
    RECT r = client();
    if (row >= 0) navScroll = std::clamp(row * itemStep() - ((int)r.bottom - listTop()) / 2, 0, std::max(0, listSpan() - ((int)r.bottom - listTop() - px(8))));
    SetFocus(hwnd);
    kick();
    InvalidateRect(hwnd, nullptr, FALSE);
}
// ---- the remembered window rectangle ------------------------------------------------------------------------------------
static std::wstring rectFile() { return std::wstring(host.config) + L".settings-window.ini"; }
static bool onScreen(const RECT& r) {
    RECT visible{};
    auto monitor = MonitorFromRect(&r, MONITOR_DEFAULTTONULL);
    if (!monitor) return false;
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    workarea::trimPanels(info);
    return IntersectRect(&visible, &r, &info.rcWork) && visible.right - visible.left > 200 && visible.bottom - visible.top > 120 &&
           r.top >= info.rcWork.top - 8;
}
static void saveRect() {
    if (!hwnd) return;
    WINDOWPLACEMENT placement{sizeof(placement)};
    if (!GetWindowPlacement(hwnd, &placement)) return;
    auto file = rectFile();
    auto write = [&](const wchar_t* key, long value) { WritePrivateProfileStringW(L"window", key, std::to_wstring(value).c_str(), file.c_str()); };
    write(L"left", placement.rcNormalPosition.left);
    write(L"top", placement.rcNormalPosition.top);
    write(L"right", placement.rcNormalPosition.right);
    write(L"bottom", placement.rcNormalPosition.bottom);
    write(L"maximized", placement.showCmd == SW_SHOWMAXIMIZED ? 1 : 0);
}
static bool loadRect(RECT& r, bool& maximized) {
    auto file = rectFile();
    auto read = [&](const wchar_t* key) { return (LONG)GetPrivateProfileIntW(L"window", key, INT_MIN, file.c_str()); };
    r = RECT{read(L"left"), read(L"top"), read(L"right"), read(L"bottom")};
    maximized = GetPrivateProfileIntW(L"window", L"maximized", 0, file.c_str()) != 0;
    if (!(r.left != INT_MIN && r.top != INT_MIN && r.right > r.left && r.bottom > r.top && onScreen(r))) return false;
    // The size is kept to the screen the window lands on: a rectangle saved on a 4K monitor no longer fits a laptop (R44).
    MONITORINFO info{sizeof(info)};
    if (GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &info)) {
        workarea::trimPanels(info);
        LONG w = std::min(r.right - r.left, info.rcWork.right - info.rcWork.left), h = std::min(r.bottom - r.top, info.rcWork.bottom - info.rcWork.top);
        r.left = std::clamp(r.left, info.rcWork.left, info.rcWork.right - w);
        r.top = std::clamp(r.top, info.rcWork.top, info.rcWork.bottom - h);
        r.right = r.left + w;
        r.bottom = r.top + h;
    }
    return true;
}
// ---- drawing ------------------------------------------------------------------------------------------------------------
static void drawList(ID2D1RenderTarget* rt, const RECT& r) {
    ui::Canvas canvas{rt, device.write, style()};
    auto& st = style();
    float width = (float)navWidth();
    render::fillRound(rt, D2D1::RectF(0, 0, width, (float)r.bottom), 0, render::color(st.chrome));
    render::fillRound(rt, D2D1::RectF(width - std::max(1.f, st.s), 0, width, (float)r.bottom), 0, canvas.fg(ui::alpha::Border));
    // the search box
    auto box = searchBox();
    bool focused = GetFocus() == edit;
    ui::field(canvas, render::rect(box), focused);
    const wchar_t* face = preferences::Page::iconFace(device.write);
    if (face) {
        RECT glyph{box.left + px(6), box.top, box.left + px(34), box.bottom};
        render::text(rt, device.write, L"", glyph, face, 13 * st.s, DWRITE_FONT_WEIGHT_NORMAL, canvas.fg(ui::alpha::TextDim), DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    // the sections or the found settings, clipped under the search box
    rt->PushAxisAlignedClip(D2D1::RectF(0, (float)listTop() - st.px(4), width - std::max(1.f, st.s), (float)r.bottom), D2D1_ANTIALIAS_MODE_ALIASED);
    if (searching() && hits.empty()) {
        RECT empty{px(16), listTop(), navWidth() - px(16), listTop() + px(40)};
        canvas.text(tr::get(tr::NothingHere), empty, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, canvas.fg(ui::alpha::TextDim));
    }
    int current = preferences::wideRow(page->group);
    for (int index = 0; index < rowCount(); ++index) {
        auto cell = rowBox(index);
        if (cell.bottom < listTop() - px(4) || cell.top > r.bottom) continue;
        ui::State state;
        state.hot = index < (int)hot.size() ? hot[index] : 0.f;
        state.pressed = press.of(index);
        if (searching()) {
            auto& hit = hits[index];
            ui::row(canvas, render::rect(cell), L"", L"", nullptr, false, state);
            RECT label{cell.left + px(ui::space::Medium), cell.top + px(5), cell.right - px(ui::space::Medium), cell.top + (cell.bottom - cell.top) / 2 + px(2)};
            RECT where{label.left, label.bottom, label.right, cell.bottom - px(4)};
            canvas.text(hit.label, label, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, canvas.fg(.95f));
            if (!hit.where.empty()) canvas.text(hit.where, where, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, canvas.fg(ui::alpha::TextDim));
            continue;
        }
        int group = preferences::WideOrder[index];
        bool selected = index == current;
        float plate = 26 * st.s;
        ui::row(canvas, render::rect(cell), preferences::groupName(group), L"", nullptr, selected, state, false, face ? plate + st.px(ui::space::Medium) : 0.f);
        float cy = (cell.top + cell.bottom) / 2.f;
        if (face) { // the page symbol in the accent on a 12 % accent plaque (as the old section list)
            float left = cell.left + st.px(ui::space::Medium);
            auto square = D2D1::RectF(left, cy - plate / 2, left + plate, cy + plate / 2);
            bool solid = st.filled(selected); // clarity: the chosen section is a solid accent bar, its symbol is drawn in the on-accent colour
            canvas.fill(square, ui::radius::Row, solid ? canvas.onAccent(ui::alpha::OnAccentTile) : canvas.accent(ui::alpha::Selection));
            RECT inner{(LONG)square.left, (LONG)square.top, (LONG)square.right, (LONG)square.bottom};
            render::text(rt, device.write, preferences::Page::pageGlyph(group), inner, face, 14 * st.s, DWRITE_FONT_WEIGHT_NORMAL, solid ? canvas.onAccent() : canvas.accent(), DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        if (selected && !st.filled(true)) { // Windows 11: a short accent bar at the left edge of the chosen section
            float bar = st.px(3), height = st.px(16), left = cell.left + st.px(1);
            canvas.fill(D2D1::RectF(left, cy - height / 2, left + bar, cy + height / 2), 2, canvas.accent());
        }
        if (index == preferences::WideCount - 2) // the way back and About stand apart from the settings above
            ui::divider(canvas, cell.left + st.px(ui::space::Medium), cell.right - st.px(ui::space::Medium), (float)cell.top - st.px(1));
    }
    rt->PopAxisAlignedClip();
    if (listSpan() > r.bottom - listTop()) { // thin scroll thumb, as in the pages
        float track = (float)(r.bottom - listTop() - px(8)), size = std::max(st.px(24), track * track / (float)listSpan());
        float offset = (track - size) * std::clamp(navScrollF / std::max(1, listSpan() - (int)track), 0.f, 1.f);
        float x = width - st.px(6);
        canvas.fill(D2D1::RectF(x, listTop() + offset, x + st.px(2), listTop() + offset + size), 1, canvas.fg(.28f));
    }
}
static bool draw() {
    auto* rt = target.begin(device, hwnd);
    if (!rt) return false;
    RECT r = client();
    layoutPage();
    clampScroll();
    rt->Clear(render::color(style().bg));
    page->draw(rt, page->pane());
    drawList(rt, r);
    target.end();
    return true;
}
static void frame() {
    double now = vsync::nowMs();
    float dt = (float)std::min(now - lastFrame, 50.0) / 1000.f;
    lastFrame = now;
    bool busy = page->step(dt);
    if (ui::reducedMotion()) {
        navScrollF = (float)navScroll;
    } else if (std::fabs(navScrollF - (float)navScroll) >= .5f) {
        navScrollF += ((float)navScroll - navScrollF) * (1.f - std::exp(-22.f * dt));
        busy = true;
    } else {
        navScrollF = (float)navScroll;
    }
    hot.resize(rowCount(), 0.f);
    for (int index = 0; index < rowCount(); ++index) busy |= ui::approach(hot[index], hoverRow == index ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= press.step(dt, ui::reducedMotion());
    InvalidateRect(hwnd, nullptr, FALSE);
    if (!busy) {
        pump.enable(false);
        running = false;
    }
}
// ---- the window ---------------------------------------------------------------------------------------------------------
static LRESULT CALLBACK editProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == WM_CHAR && (a == VK_TAB || a == 1 || a == VK_ESCAPE || a == VK_RETURN)) return 0;
    if (m == WM_PAINT) { // placeholder while empty (the native cue banner needs visual styles)
        LRESULT result = CallWindowProcW(oldEdit, w, m, a, b);
        if (GetWindowTextLengthW(w) == 0) {
            HDC dc = GetDC(w);
            RECT area;
            SendMessageW(w, EM_GETRECT, 0, (LPARAM)&area);
            HGDIOBJ old = SelectObject(dc, editFont);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, ui::blend(style().field, style().fg, 55));
            DrawTextW(dc, tr::pick(L"Search settings", L"Поиск настроек"), -1, &area, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
            SelectObject(dc, old);
            ReleaseDC(w, dc);
        }
        return result;
    }
    if (m == WM_KEYDOWN) {
        bool ctrl = GetKeyState(VK_CONTROL) < 0;
        if (ctrl && a == 'A') {
            SendMessageW(w, EM_SETSEL, 0, -1);
            return 0;
        }
        if (a == VK_ESCAPE) {
            if (GetWindowTextLengthW(w)) SetWindowTextW(w, L"");
            else SetFocus(hwnd);
            return 0;
        }
        if (a == VK_RETURN || a == VK_DOWN) { // the first found setting
            if (searching() && !hits.empty()) chooseRow(0);
            return 0;
        }
        if (a == VK_TAB) {
            SetFocus(hwnd);
            return 0;
        }
    }
    LRESULT result = CallWindowProcW(oldEdit, w, m, a, b);
    if ((m == WM_KEYDOWN || m == WM_CHAR || m == WM_CUT || m == WM_CLEAR || m == WM_PASTE || m == WM_UNDO) && GetWindowTextLengthW(w) == 0)
        InvalidateRect(w, nullptr, TRUE); // emptied: bring the placeholder back
    if (m == WM_SETFOCUS || m == WM_KILLFOCUS) InvalidateRect(hwnd, nullptr, FALSE);
    return result;
}
static void teardown() {
    if (page) page->stop();
    KillTimer(hwnd, SaveTimer);
    pump.stop();
    running = false;
    target.drop();
    if (editFont) DeleteObject(editFont);
    if (editBrush) DeleteObject(editBrush);
    editFont = nullptr;
    editBrush = nullptr;
    edit = nullptr;
    hits.clear();
    needle.clear();
    hot.clear();
    hoverRow = -1;
    navScroll = 0;
    press = ui::Press{};
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (!page) return DefWindowProcW(w, m, a, b);
    auto lx = [&](LPARAM l) { return GET_X_LPARAM(l) - navWidth(); };
    switch (m) {
        case WM_GETMINMAXINFO: {
            auto info = (MINMAXINFO*)b;
            float scale = GetDpiForWindow(w) / 96.f;
            info->ptMinTrackSize = {(LONG)(720 * scale), (LONG)(480 * scale)};
            return 0;
        }
        case WM_GETOBJECT:
            if (auto object = page->accessibilityObject(a, b)) return object;
            break;
        case a11y::ActionMessage: {
            auto accepted = page->accessibilityAction(a, b);
            layoutPage();
            kick();
            return accepted;
        }
        case preferences::CaptureMessage:
            page->key((UINT)a, (UINT)b);
            kick();
            return 0;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (a == 'F' && GetKeyState(VK_CONTROL) < 0 && !page->typing()) {
                SetFocus(edit);
                SendMessageW(edit, EM_SETSEL, 0, -1);
                return 0;
            }
            page->key((UINT)a);
            layoutPage();
            kick();
            return 0;
        case WM_CHAR:
            page->character((wchar_t)a);
            return 0;
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
            page->accessibilitySync();
            InvalidateRect(w, nullptr, FALSE);
            break;
        case WM_ACTIVATE:
            if (LOWORD(a) != WA_INACTIVE) page->resume();
            else if (!page->popupOpen) {
                page->flush();
                page->pause();
            }
            return 0;
        case WM_COMMAND:
            if ((HWND)b == edit && HIWORD(a) == EN_CHANGE) onSearch();
            return 0;
        case WM_CTLCOLOREDIT: {
            auto dc = (HDC)a;
            SetTextColor(dc, style().fg);
            SetBkColor(dc, style().field);
            return (LRESULT)editBrush;
        }
        case WM_MOUSEMOVE: {
            int x = GET_X_LPARAM(b), y = GET_Y_LPARAM(b);
            RECT pane = page->pane();
            if (!trackingLeave) {
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
                trackingLeave = TrackMouseEvent(&track) != 0;
            }
            if (page->dragging) {
                page->drag(lx(b), pane);
                return 0;
            }
            if (x >= navWidth()) {
                if (hoverRow != -1) { hoverRow = -1; kick(); }
                page->mouse(lx(b), y, pane, false);
            } else {
                page->pointerLeave();
                int row = rowAt(x, y);
                if (row != hoverRow) { hoverRow = row; kick(); }
                SetCursor(LoadCursorW(nullptr, row >= 0 ? IDC_HAND : IDC_ARROW));
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            trackingLeave = false;
            page->pointerLeave();
            hoverRow = -1;
            if (press.held) press.up();
            kick();
            return 0;
        case WM_LBUTTONDOWN: {
            SetFocus(w);
            int x = GET_X_LPARAM(b), y = GET_Y_LPARAM(b);
            RECT pane = page->pane();
            if (x >= navWidth()) {
                if (page->beginDrag(lx(b), y, pane)) SetCapture(w);
                else page->holdAt(lx(b), y, pane);
            } else if (int row = rowAt(x, y); row >= 0) press.down(row);
            kick();
            return 0;
        }
        case WM_CAPTURECHANGED:
            page->dragging = false;
            page->picking = false;
            page->pressEnd();
            press.up();
            kick();
            return 0;
        case WM_LBUTTONUP: {
            int x = GET_X_LPARAM(b), y = GET_Y_LPARAM(b);
            bool wasHeld = press.held;
            int pressed = press.key;
            if (wasHeld) press.up();
            RECT pane = page->pane();
            page->pressEnd();
            if (page->dragging) {
                page->drag(lx(b), pane);
                page->endDrag(); // a window pick (rules page) ends where the button is released
                page->dragging = false;
                ReleaseCapture();
            } else if (x >= navWidth()) page->mouse(lx(b), y, pane, true);
            else if (wasHeld && rowAt(x, y) == pressed) chooseRow(pressed);
            layoutPage();
            kick();
            return 0;
        }
        case WM_MOUSEWHEEL: {
            POINT at{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            ScreenToClient(w, &at);
            int direction = GET_WHEEL_DELTA_WPARAM(a) > 0 ? -1 : 1;
            if (at.x >= navWidth()) page->wheel(direction);
            else {
                navScroll += direction * rowStep() * 2;
                clampScroll();
            }
            kick();
            return 0;
        }
        case WM_TIMER:
            if (a == SaveTimer) {
                KillTimer(w, SaveTimer);
                saveRect();
                return 0;
            }
            if (page->timer(a)) return 0;
            return 0;
        case FrameMsg:
            pump.ack();
            if (running) frame();
            return 0;
        case WM_SIZE:
            if (a != SIZE_MINIMIZED) {
                placeEdit();
                clampScroll();
                layoutPage();
                page->accessibilitySync();
                InvalidateRect(w, nullptr, FALSE);
            }
            SetTimer(w, SaveTimer, 600, nullptr);
            return 0;
        case WM_MOVE:
            SetTimer(w, SaveTimer, 600, nullptr);
            return 0;
        case WM_DPICHANGED: {
            auto suggested = (RECT*)b;
            SetWindowPos(w, nullptr, suggested->left, suggested->top, suggested->right - suggested->left, suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
            page->refresh();
            skinEdit();
            layoutPage();
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            draw();
            EndPaint(w, &ps);
            return 0;
        }
        case WM_NCDESTROY:
            page->accessibilityDetach();
            break;
        case WM_CLOSE:
            page->flush();
            saveRect();
            teardown();
            DestroyWindow(w);
            return 0;
        case WM_DESTROY:
            hwnd = nullptr;
            page.reset();
            return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
static void bringForward() {
    if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
    else ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
}
static HMODULE module() {
    HMODULE mod = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCWSTR)&module, &mod);
    return mod ? mod : GetModuleHandleW(nullptr);
}
// Opens the window (a second call brings the first one forward); `group` is a section id of the old settings tree (-1: the first).
static void open(int group = -1) {
    startupLog(host, hwnd ? L"Settings window: already open" : L"Settings window: opening");
    if (hwnd) {
        if (group >= 0 && preferences::wideRow(group) >= 0) showSection(group);
        bringForward();
        return;
    }
    if (!device.factories()) { // no Direct2D: the INI itself (the settings have no GDI fallback)
        run(nullptr, L"notepad.exe", (L"\"" + std::wstring(host.config) + L"\"").c_str());
        return;
    }
    auto instance = module();
    if (!classRegistered) {
        WNDCLASSW wc{};
        wc.hInstance = instance;
        wc.lpfnWndProc = proc;
        wc.lpszClassName = L"NotNow.SettingsWindow";
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));
        classRegistered = RegisterClassW(&wc) != 0;
    }
    // Size and place: what the user left, else the middle of the monitor the pointer is on.
    POINT cursor{};
    GetCursorPos(&cursor);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &info);
    workarea::trimPanels(info);
    RECT work = info.rcWork, rect{};
    bool maximized = false;
    bool fresh = !loadRect(rect, maximized); // nothing remembered: the size comes once the monitor's scale is known
    if (fresh) {
        rect = RECT{work.left + 100, work.top + 100, work.left + 400, work.top + 400};
        maximized = false;
    }
    hwnd = CreateWindowExW(WS_EX_APPWINDOW, L"NotNow.SettingsWindow", tr::pick(L"NotNow Shell settings", L"Настройки NotNow Shell"),
                           WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, nullptr, nullptr,
                           instance, nullptr);
    if (!hwnd) {
        startupLog(host, L"Settings window: CreateWindow failed");
        return;
    }
    page = std::make_unique<preferences::Page>();
    page->wide = true;
    page->init(host, hwnd, device, kick);
    edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 10, 10, hwnd, (HMENU)1, instance, nullptr);
    oldEdit = (WNDPROC)SetWindowLongPtrW(edit, GWLP_WNDPROC, (LONG_PTR)editProc);
    SendMessageW(edit, EM_LIMITTEXT, 80, 0);
    skinEdit();
    if (fresh) { // about 1040 x 720 DIP, centred on the monitor under the pointer
        float scale = GetDpiForWindow(hwnd) / 96.f;
        int width = std::min<int>((int)(1040 * scale), (work.right - work.left) * 9 / 10), height = std::min<int>((int)(720 * scale), (work.bottom - work.top) * 9 / 10);
        SetWindowPos(hwnd, nullptr, work.left + (work.right - work.left - width) / 2, work.top + (work.bottom - work.top - height) / 2, width, height,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }
    pump.start(hwnd, FrameMsg);
    running = false; // the page asked for frames while it was set up, before the pump existed
    press = ui::Press{};
    needle.clear();
    page->enterWide(group);
    layoutPage();
    ShowWindow(hwnd, maximized ? SW_SHOWMAXIMIZED : SW_SHOW);
    UpdateWindow(hwnd);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);
    kick();
}
// [appearance] or another setting changed: colours, fonts, language of the open window.
static void refresh() {
    if (!hwnd || !page) return;
    page->refresh();
    skinEdit();
    SetWindowTextW(hwnd, tr::pick(L"NotNow Shell settings", L"Настройки NotNow Shell"));
    buildHits();
    layoutPage();
    kick();
    InvalidateRect(hwnd, nullptr, FALSE);
}
static void destroy() {
    if (hwnd) {
        page->flush();
        saveRect();
        teardown();
        DestroyWindow(hwnd);
        hwnd = nullptr;
        page.reset();
    }
    if (classRegistered) {
        UnregisterClassW(L"NotNow.SettingsWindow", module());
        classRegistered = false;
    }
}
// A game takes the GPU: a window that is not on screen goes away (it is made again by the next open).
static void gameStarted() {
    if (hwnd && (!IsWindowVisible(hwnd) || IsIconic(hwnd))) destroy();
}
} // namespace settingswin
