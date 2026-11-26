#pragma once
// Part of tray.cpp: overflow drawer popup window, layout, drawing and input
static std::vector<Icon*> drawerIcons() {
    std::vector<Icon*> list;
    for (auto& i : icons)
        if (inDrawerIcon(i)) list.push_back(&i);
    return list;
}
struct DrawerMetrics {
    float s, margin, pad, caption;
    int columns, rows;
};
static DrawerMetrics drawerMetrics(int count) {
    DrawerMetrics d{};
    d.s = GetDpiForWindow(tray) / 96.f;
    d.margin = ui::space::Medium * d.s;
    d.pad = ui::space::Small * d.s;
    d.caption = 24 * d.s;
    auto g = traylayout::grid(count);
    d.columns = std::max(1, g.columns);
    d.rows = g.rows;
    return d;
}
// Icon index under client point (x, y) of the drawer window, or -1.
static int drawerHit(int x, int y) {
    auto list = drawerIcons();
    auto d = drawerMetrics((int)list.size());
    float fx = x - d.margin - d.pad, fy = y - d.margin - d.pad;
    if (fx < 0 || fy < 0) return -1;
    int column = (int)(fx / cell), row = (int)(fy / cell);
    int index = row * d.columns + column;
    return column < d.columns && row < d.rows && index < (int)list.size() ? index : -1;
}
// The drawer opened from its button standing on the bar (a widget window, tray_satellite.hpp): `drawerAnchorPt` is the open side of that button.
static bool drawerAnchored = false;
static POINT drawerAnchorPt{};
static bool overDrawerButton(POINT pt); // tray_satellite.hpp: the pointer is over the drawer button on the bar
static void focusDrawer(); // keyboard opening: the drawer takes the focus
static void openDrawer(bool keyboard = false) {
    auto list = drawerIcons();
    if (!drawer || !tray || list.empty()) return;
    auto d = drawerMetrics((int)list.size());
    // At least 8 cells wide so the caption with the shortcuts stays readable for a handful of icons.
    int cardWidth = (int)(std::max(d.columns, 8) * cell + 2 * d.pad), cardHeight = (int)(d.rows * cell + 2 * d.pad + d.caption);
    int m = (int)d.margin;
    RECT bar;
    GetWindowRect(tray, &bar);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(tray, MONITOR_DEFAULTTOPRIMARY), &mi);
    int x, y;
    if (drawerAnchored) { // from the button on the bar: under (or over) its middle, or beside it
        GetMonitorInfoW(MonitorFromPoint(drawerAnchorPt, MONITOR_DEFAULTTONEAREST), &mi);
        if (vertical()) {
            bool right = panelEdge == panel::Edge::Left;
            drawerSide = right ? Side::RightOf : Side::LeftOf;
            x = right ? drawerAnchorPt.x + (int)(6 * d.s) : drawerAnchorPt.x - cardWidth - (int)(6 * d.s);
            y = std::max((int)mi.rcMonitor.top + 8, std::min((int)drawerAnchorPt.y - cell / 2, (int)mi.rcMonitor.bottom - 8 - cardHeight));
        } else {
            x = std::max((int)mi.rcMonitor.left + 8, std::min((int)drawerAnchorPt.x - cell / 2, (int)mi.rcMonitor.right - cardWidth - 8));
            bool above = panelEdge == panel::Edge::Bottom;
            drawerSide = above ? Side::Above : Side::Below;
            y = above ? drawerAnchorPt.y - cardHeight - (int)(6 * d.s) : drawerAnchorPt.y + (int)(6 * d.s);
        }
    } else if (vertical()) {
        // Beside the column, the card's bottom edge level with the tray's.
        bool right = panelEdge == panel::Edge::Left;
        drawerSide = right ? Side::RightOf : Side::LeftOf;
        x = right ? bar.right + (int)(6 * d.s) : bar.left - cardWidth - (int)(6 * d.s);
        y = std::max((int)mi.rcMonitor.top + 8, std::min((int)bar.bottom, (int)mi.rcMonitor.bottom - 8) - cardHeight);
    } else {
        x = std::min((int)bar.left + leadCells() * cell, (int)mi.rcMonitor.right - cardWidth - 8);
        bool above = bar.top > (mi.rcMonitor.top + mi.rcMonitor.bottom) / 2;
        drawerSide = above ? Side::Above : Side::Below;
        y = above ? bar.top - cardHeight - (int)(6 * d.s) : bar.bottom + (int)(6 * d.s);
    }
    SetWindowPos(drawer, HWND_TOPMOST, x - m, y - m, cardWidth + 2 * m, cardHeight + 2 * m, SWP_NOACTIVATE);
    drawerOpen = true;
    drawerHover = -1;
    std::fill(std::begin(drawerAmt), std::end(drawerAmt), 0.f);
    ShowWindow(drawer, SW_SHOWNOACTIVATE);
    InvalidateRect(drawer, nullptr, FALSE);
    SetTimer(drawer, 1, 100, nullptr);
    InvalidateRect(tray, nullptr, FALSE);
    kick();
    if (keyboard) {
        HWND front = GetForegroundWindow();
        drawerReturn = front == drawer || front == tray ? nullptr : front;
        drawerKeys = true;
        drawerSel = 0;
        focusDrawer();
    }
}
static void toggleDrawer() {
    if (drawerOpen)
        closeDrawer();
    else
        openDrawer();
}
// ---- Keyboard: the hotkey (`[keys] trayDrawer=`, Mod+B), arrows, Enter, Shift+F10 / menu key, Esc ----
static void focusDrawer() {
    if (!drawer) return;
    SetForegroundWindow(drawer);
    if (GetForegroundWindow() == drawer) return;
    // The hook path of a Win chord gives no right to the foreground: borrow the input queue of the window in front for the moment.
    HWND front = GetForegroundWindow();
    DWORD mine = GetCurrentThreadId(), theirs = front ? GetWindowThreadProcessId(front, nullptr) : 0;
    bool joined = theirs && theirs != mine && !IsHungAppWindow(front) && AttachThreadInput(mine, theirs, TRUE);
    SetForegroundWindow(drawer);
    if (joined) AttachThreadInput(mine, theirs, FALSE);
}
// Esc, and the hotkey again: the drawer closes and the window that was in front gets the focus back.
static void leaveDrawerKeys() {
    HWND back = drawerReturn;
    drawerReturn = nullptr;
    closeDrawer();
    if (back && IsWindow(back) && !IsIconic(back)) SetForegroundWindow(back);
}
constexpr int DrawerHotkeyId = 201; // `[keys] trayDrawer=`, Mod+B: Win+B is Windows' own "focus the notification area"
static ui::Osd drawerOsd;           // "No hidden icons"
static void bindDrawerKey() {
    unbind(tray, DrawerHotkeyId);
    if (ini(host.config, L"keys", L"trayDrawer", L"Mod+B").empty()) return; // switched off on the Keys page
    bind(tray, DrawerHotkeyId, host.config, L"trayDrawer", L"Mod+B", host.shell);
}
// The hotkey: opens the drawer for the keyboard (a second press closes it); an empty drawer says so.
static void drawerHotkey() {
    if (!tray || gameFront) return;
    if (drawerOpen && drawerKeys) return leaveDrawerKeys();
    if (drawerOpen) closeDrawer();
    if (!drawer || drawerIcons().empty()) {
        if (!gameFront)
            drawerOsd.show(device, host.config, ui::icons::More, tr::pick(L"No hidden icons", L"Скрытых значков нет"), false);
        return;
    }
    drawerAnchored = false;
    openDrawer(true);
}
// Enter = left click, Shift+F10 / menu key = right click on the chosen icon. The pointer goes to the icon first: programs open their
// menu or window where the pointer is.
static void drawerPick(bool right) {
    auto list = drawerIcons();
    if (drawerSel < 0 || drawerSel >= (int)list.size()) return;
    auto d = drawerMetrics((int)list.size());
    POINT centre{(LONG)(d.margin + d.pad + (drawerSel % d.columns) * (float)cell + cell / 2.f),
                 (LONG)(d.margin + d.pad + (drawerSel / d.columns) * (float)cell + cell / 2.f)};
    ClientToScreen(drawer, &centre);
    SetCursorPos(centre.x, centre.y);
    Icon& icon = *list[drawerSel];
    forward(icon, right ? WM_RBUTTONDOWN : WM_LBUTTONDOWN);
    forward(icon, right ? WM_RBUTTONUP : WM_LBUTTONUP);
    drawerReturn = nullptr; // the program that was asked takes the focus
    closeDrawer();
}
static void drawerKey(UINT key) {
    auto list = drawerIcons();
    int n = (int)list.size();
    if (!n) return;
    int columns = drawerMetrics(n).columns, sel = std::clamp(drawerSel, 0, n - 1);
    switch (key) {
        case VK_LEFT: sel = sel == 0 ? n - 1 : sel - 1; break;
        case VK_RIGHT: sel = sel == n - 1 ? 0 : sel + 1; break;
        case VK_UP: sel = sel >= columns ? sel - columns : sel; break;
        case VK_DOWN: sel = sel + columns < n ? sel + columns : sel; break;
        case VK_HOME: sel = 0; break;
        case VK_END: sel = n - 1; break;
        case VK_TAB: sel = GetKeyState(VK_SHIFT) < 0 ? (sel == 0 ? n - 1 : sel - 1) : (sel == n - 1 ? 0 : sel + 1); break;
    }
    drawerSel = sel;
    drawerHover = -1;
    InvalidateRect(drawer, nullptr, FALSE);
    kick();
}
// The style of the two animated surfaces: read from the INI once, again after EV_CONFIG, a system setting change or a new DPI
// (Style::init is ~25 INI reads: per frame it was the biggest idle cost of the core).
static bool drawStyleStale = true;
static const ui::Style& drawStyleFor(HWND w) {
    static ui::Style style;
    static int dpi = 0;
    int now = (int)GetDpiForWindow(w);
    if (drawStyleStale || now != dpi) { style.init(host.config, now); dpi = now; drawStyleStale = false; }
    return style;
}
static bool drawDrawer() {
    if (!trayDirect || drawerT <= 0.001f) return false;
    auto dc = acquire(drawerSurface, drawer);
    if (!dc) return false;
    auto list = drawerIcons();
    auto d = drawerMetrics((int)list.size());
    float s = d.s, margin = d.margin, pad = d.pad;
    ui::Style drawStyle = drawStyleFor(drawer);
    ui::Canvas canvas{dc, device.write, drawStyle};
    RECT r;
    GetClientRect(drawer, &r);
    float radius = ui::radius::Card * s;
    auto card = D2D1::RectF(margin, margin, r.right - margin, r.bottom - margin);
    // The card fades in, grows slightly from the panel edge and slides away from it.
    float shown = ui::ease(drawerT);
    // The pivot is the middle of the edge facing the panel; the card starts shifted towards it.
    bool sideways = drawerSide == Side::RightOf || drawerSide == Side::LeftOf;
    D2D1_POINT_2F pivot = D2D1::Point2F((card.left + card.right) / 2, (card.top + card.bottom) / 2);
    float slide = ui::popupOffset(shown, s);
    if (drawerSide == Side::Above) pivot.y = card.bottom;
    if (drawerSide == Side::Below) pivot.y = card.top, slide = -slide;
    if (drawerSide == Side::RightOf) pivot.x = card.left, slide = -slide;
    if (drawerSide == Side::LeftOf) pivot.x = card.right;
    dc->SetTransform(D2D1::Matrix3x2F::Scale(.94f + .06f * shown, .94f + .06f * shown, pivot) *
                     D2D1::Matrix3x2F::Translation(sideways ? slide : 0, sideways ? 0 : slide));
    dc->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                         D2D1::IdentityMatrix(), shown),
                  nullptr);
    for (int k = 4; k >= 1; --k)
        render::fillRound(dc, D2D1::RectF(card.left - k * 2 * s, card.top - k * s, card.right + k * 2 * s, card.bottom + k * 3 * s),
                          radius + k * 2 * s, render::color(RGB(0, 0, 0), .05f));
    render::fillRound(dc, card, radius, render::color(theme.bg, skin::cardAlpha(popupOpacity)));
    render::strokeRound(dc, D2D1::RectF(card.left + .5f, card.top + .5f, card.right - .5f, card.bottom - .5f), radius,
                        render::color(theme.fg, .10f), 1.f);
    int size = iconpixels::crispSize(std::max(16, (int)(16 * s + .5f)));
    for (size_t k = 0; k < list.size(); ++k) {
        float x = margin + pad + (k % d.columns) * (float)cell, y = margin + pad + (k / d.columns) * (float)cell;
        // The icons come with the card (one movement, like every other popup); the hovered one swells a little.
        float amount = k < 256 ? drawerAmt[k] : 0.f;
        float held = drawerPress.of(iconMotionId(*list[k]));
        auto backing = ui::pressedBox(D2D1::RectF(x + 2 * s, y + 2 * s, x + cell - 2 * s, y + cell - 2 * s), held, s);
        if (amount > .01f)
            render::fillRound(dc, backing, ui::radius::Base * s,
                              render::color(theme.fg, .12f * amount));
        if (drawerKeys && (int)k == drawerSel) { // the keyboard's choice: an accent tint and the focus ring of the design system
            render::fillRound(dc, backing, ui::radius::Base * s, canvas.accent(.30f));
            ui::focusRing(canvas, backing, ui::radius::Button);
        }
        ui::pressShade(canvas, backing, ui::radius::Button, held);
        if (auto bitmap = iconBitmap(dc, *list[k], size)) {
            float scale = (1.f + .12f * amount) * (1 - ui::press::Scale * held), half = size * scale / 2;
            float cx = x + cell / 2.f, cy = y + cell / 2.f;
            dc->DrawBitmap(bitmap, render::iconRect(cx, cy, half), 1.f,
                           D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        }
    }
    // Caption: tooltip of the hovered icon, otherwise how to pin.
    int named = drawerKeys ? drawerSel : drawerHover;
    std::wstring hint = named >= 0 && named < (int)list.size() && !displayName(*list[named]).empty()
                            ? displayName(*list[named])
                            : tr::get(tr::DrawerHint);
    RECT box{(LONG)(card.left + pad + 2 * s), (LONG)(card.bottom - d.caption - pad / 2), (LONG)(card.right - pad),
             (LONG)(card.bottom - pad / 2)};
    render::text(dc, device.write, hint, box, fontFace.c_str(), ui::font::Caption * s, DWRITE_FONT_WEIGHT_NORMAL,
                 render::color(theme.fg, .75f));
    dc->PopLayer();
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
    drawerSurface.end();
    if (!drawerSurface.ok()) dropBitmaps();
    return true;
}
static LRESULT CALLBACK drawerProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    switch (m) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            drawDrawer();
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_MOUSEMOVE: {
            if (!drawerOpen) return 0;
            int index = drawerHit(GET_X_LPARAM(b), GET_Y_LPARAM(b));
            if (index != drawerHover) {
                drawerHover = index;
                if (drawerKeys && index >= 0) drawerSel = index; // the choice follows the pointer: one highlight only
                auto hovered = drawerIcons(); // programs expect a mouse move before the buttons, as on the panel
                if (index >= 0 && index < (int)hovered.size()) callback(*hovered[index], WM_MOUSEMOVE);
                kick();
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            drawerPress.up(); kick();
            if (drawerHover >= 0) {
                drawerHover = -1;
                kick();
            }
            return 0;
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN: {
            // Many programs only show their menu after the button went down and up on their icon.
            if (!drawerOpen) return 0;
            int index = drawerHit(GET_X_LPARAM(b), GET_Y_LPARAM(b));
            auto list = drawerIcons();
            if (index >= 0 && index < (int)list.size()) { drawerPress.down(iconMotionId(*list[index])); kick(); }
            if (index >= 0 && index < (int)list.size() && !modifierClick(*list[index], m)) forward(*list[index], m);
            return 0;
        }
        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
        case WM_MBUTTONUP: {
            if (!drawerOpen) return 0;
            drawerPress.up(); kick();
            int index = drawerHit(GET_X_LPARAM(b), GET_Y_LPARAM(b));
            auto list = drawerIcons();
            if (index >= 0 && index < (int)list.size()) {
                if (modifierClick(*list[index], m)) return 0;
                if (m == WM_MBUTTONUP)
                    togglePin(*list[index]);
                else {
                    forward(*list[index], m);
                    closeDrawer();
                }
            }
            return 0;
        }
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (!drawerOpen || !drawerKeys) break;
            switch (a) {
                case VK_ESCAPE: leaveDrawerKeys(); return 0;
                case VK_RETURN:
                case VK_SPACE: drawerPick(false); return 0;
                case VK_APPS: drawerPick(true); return 0;
                case VK_F10:
                    if (GetKeyState(VK_SHIFT) < 0) { drawerPick(true); return 0; }
                    break;
                case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: case VK_HOME: case VK_END: case VK_TAB:
                    drawerKey((UINT)a);
                    return 0;
            }
            break;
        case WM_ACTIVATE:
            // Another window took the focus (a click elsewhere, Alt+Tab): the drawer goes, nothing is given back.
            if (LOWORD(a) == WA_INACTIVE && drawerOpen && drawerKeys) {
                drawerReturn = nullptr;
                closeDrawer();
            }
            return 0;
        case WM_TIMER:
            if (a == 1 && drawerOpen) {
                // A click anywhere else dismisses the drawer; the panel's own chevron handles its clicks.
                POINT pt;
                GetCursorPos(&pt);
                RECT mine, bar;
                GetWindowRect(w, &mine);
                GetWindowRect(tray, &bar);
                bool pressed = ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000) != 0;
                if ((pressed && !PtInRect(&mine, pt) && !PtInRect(&bar, pt) && !overDrawerButton(pt)) ||
                    coveringForeground(MonitorFromWindow(tray, MONITOR_DEFAULTTOPRIMARY)))
                    closeDrawer();
                return 0;
            }
            break;
        case WM_CLOSE: closeDrawer(); return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
