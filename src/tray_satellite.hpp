#pragma once
// Part of tray.cpp: tray widgets standing on the bar as parts of their own (owner, 12.11.2026). The panel lays out a block for
// each widget listed in `[appearance] panelOrder` as `w-<name>` and publishes its screen rectangle on its window
// (`NotNow.WidgetAt.<name>` = top-left, `NotNow.WidgetSize.<name>` = width and height, each packed in two 32-bit halves;
// panel.cpp publishTray). Here every such widget gets a small window on that block: the same drawing, click, middle click,
// wheel and right-click menu as its slot in the tray row (`activateIndicatorAt`, `indicatorMenuAt`).
struct Satellite {
    Indicator::Kind kind{};
    HWND window = nullptr;
    render::Surface surface;
    bool hot = false;
};
static std::vector<std::unique_ptr<Satellite>> satellites;
static const wchar_t* satelliteName(Indicator::Kind kind) {
    switch (kind) {
        case Indicator::Layout: return L"layout";
        case Indicator::Network: return L"network";
        case Indicator::Speed: return L"speed";
        case Indicator::Sound: return L"sound";
        case Indicator::Battery: return L"battery";
        case Indicator::Quick: return L"quick";
        case Indicator::System: return L"system";
        default: return L"";
    }
}
static Satellite* satelliteOf(HWND w) {
    for (auto& s : satellites)
        if (s->window == w) return s.get();
    return nullptr;
}
static const Indicator* satelliteIndicator(const Satellite& s) {
    for (auto& i : satelliteData)
        if (i.kind == s.kind) return &i;
    return nullptr;
}
static void satellitesChanged() {
    for (auto& s : satellites)
        if (s->window) InvalidateRect(s->window, nullptr, FALSE);
}
// The point on the open side of the bar under the middle of the widget, where its flyout or menu hangs.
static POINT satelliteAnchor(HWND w) {
    RECT r{};
    GetWindowRect(w, &r);
    if (vertical()) return {panelEdge == panel::Edge::Left ? r.right : r.left, (r.top + r.bottom) / 2};
    return {(r.left + r.right) / 2, panelEdge == panel::Edge::Bottom ? r.top : r.bottom};
}
static void drawSatellite(Satellite& s) {
    if (!trayDirect || !s.window) return;
    auto dc = acquire(s.surface, s.window);
    if (!dc) return;
    RECT r{};
    GetClientRect(s.window, &r);
    float scale = GetDpiForWindow(s.window) / 96.f;
    if (auto i = satelliteIndicator(s)) {
        // The widget's slots laid out as in the tray row: centred on the block, icon and percentage a cell apart, drawn closer.
        float cx = (r.left + r.right) / 2.f, cy = (r.top + r.bottom) / 2.f, half = cell / 2.f;
        auto icon = D2D1::Point2F(cx, cy), text = icon;
        if (i->cells() > 1) {
            float pull = 4 * scale;
            if (vertical()) {
                icon.y = cy - half + pull;
                text.y = cy + half - pull;
            } else {
                icon.x = cx - half + pull;
                text.x = cx + half - pull;
            }
        }
        float slotHalf = (cell - 4 * scale) / 2, along = i->cells() * cell / 2.f - 2 * scale;
        auto pill = vertical() ? D2D1::RectF(cx - slotHalf, cy - along, cx + slotHalf, cy + along)
                               : D2D1::RectF(cx - along, cy - slotHalf, cx + along, cy + slotHalf);
        drawIndicator(dc, *i, icon, text, pill, scale, s.hot ? 1.f : 0.f);
    }
    s.surface.end();
}
static LRESULT CALLBACK satelliteProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    auto s = satelliteOf(w);
    switch (m) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            if (s) drawSatellite(*s);
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_MOUSEMOVE:
            if (s && !s->hot) {
                s->hot = true;
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
                TrackMouseEvent(&track);
                InvalidateRect(w, nullptr, FALSE);
                if (auto i = satelliteIndicator(*s)) {
                    RECT anchor{};
                    GetWindowRect(w, &anchor);
                    tipStyle.s = GetDpiForWindow(w) / 96.f;
                    auto side = vertical() ? (panelEdge == panel::Edge::Left ? ui::TipSide::Right : ui::TipSide::Left)
                                           : (panelEdge == panel::Edge::Bottom ? ui::TipSide::Above : ui::TipSide::Below);
                    tip.hover(device, tipStyle, i->tip, anchor, side);
                }
            }
            return 0;
        case WM_MOUSELEAVE:
            if (s) s->hot = false;
            tip.leave();
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        case WM_LBUTTONUP:
        case WM_MBUTTONUP:
            if (s)
                if (auto i = satelliteIndicator(*s)) activateIndicatorAt(*i, satelliteAnchor(w), m == WM_MBUTTONUP, -1);
            return 0;
        case WM_RBUTTONUP:
            if (s)
                if (auto i = satelliteIndicator(*s)) {
                    RECT bar{};
                    GetWindowRect(w, &bar);
                    POINT at = vertical() ? POINT{bar.left, (bar.top + bar.bottom) / 2} : POINT{(bar.left + bar.right) / 2, bar.top};
                    indicatorMenuAt(*i, at, bar, satelliteAnchor(w), -1);
                }
            return 0;
        case WM_MOUSEWHEEL:
            if (s && s->kind == Indicator::Sound) {
                nudgeVolume(GET_WHEEL_DELTA_WPARAM(a) / WHEEL_DELTA);
                if (refreshIndicators()) position();
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
static void dropSatellite(Satellite& s) {
    s.surface.detach();
    if (s.window) DestroyWindow(s.window);
    s.window = nullptr;
}
// Called by position(): one window per widget on the bar, on the rectangle the panel published, hidden with the tray.
static void placeSatellites(HWND ownPanel, bool covered) {
    for (auto it = satellites.begin(); it != satellites.end();) // a widget put back into the tray (or switched off) loses its window
        if (std::find(detachedKinds.begin(), detachedKinds.end(), (*it)->kind) == detachedKinds.end()) {
            dropSatellite(**it);
            it = satellites.erase(it);
        } else
            ++it;
    for (auto kind : detachedKinds) {
        Satellite* s = nullptr;
        for (auto& each : satellites)
            if (each->kind == kind) s = each.get();
        if (!s) {
            satellites.push_back(std::make_unique<Satellite>());
            s = satellites.back().get();
            s->kind = kind;
        }
        std::wstring name = satelliteName(kind);
        auto at = ownPanel ? (ULONG_PTR)GetPropW(ownPanel, (L"NotNow.WidgetAt." + name).c_str()) : 0;
        auto size = ownPanel ? (ULONG_PTR)GetPropW(ownPanel, (L"NotNow.WidgetSize." + name).c_str()) : 0;
        bool shown = at && size && !covered && trayDirect && satelliteIndicator(*s);
        if (!shown) {
            if (s->window) ShowWindow(s->window, SW_HIDE);
            continue;
        }
        if (!s->window) {
            s->window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP, L"NotNow.TrayWidget",
                                        name.c_str(), WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
            if (!s->window) continue;
        }
        int x = (int)(UINT)(at & 0xFFFFFFFF), y = (int)(UINT)(at >> 32), width = (int)(UINT)(size & 0xFFFFFFFF), height = (int)(UINT)(size >> 32);
        SetWindowPos(s->window, nullptr, x, y, width, height, SWP_NOACTIVATE | SWP_NOZORDER);
        if (ownPanel) { // above its panel, as the tray is
            auto beforePanel = GetWindow(ownPanel, GW_HWNDPREV);
            SetWindowPos(s->window, beforePanel && beforePanel != s->window ? beforePanel : HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        ShowWindow(s->window, SW_SHOWNOACTIVATE);
        InvalidateRect(s->window, nullptr, FALSE);
    }
}
static void registerSatellites() {
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = satelliteProc;
    wc.lpszClassName = L"NotNow.TrayWidget";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
}
static void stopSatellites() {
    for (auto& s : satellites) dropSatellite(*s);
    satellites.clear();
    satelliteData.clear();
    UnregisterClassW(L"NotNow.TrayWidget", GetModuleHandleW(nullptr));
}
