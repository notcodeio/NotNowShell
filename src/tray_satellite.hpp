#pragma once
// Part of tray.cpp: tray widgets standing on the bar as parts of their own (owner, 12.11.2026). The panel lays out a block for
// each widget listed in `[appearance] panelOrder` as `w-<name>` and publishes its screen rectangle on its window
// (`NotNow.WidgetAt.<name>` = top-left, `NotNow.WidgetSize.<name>` = width and height, each packed in two 32-bit halves;
// panel.cpp publishTray). Here every such widget gets a small window on that block: the same drawing, click, middle click,
// wheel and right-click menu as its slot in the tray row (`activateIndicatorAt`, `indicatorMenuAt`).
// Every monitor's bar gets its own set (owner, 12.11.2026: the widgets were empty islands on the second screen): a window per
// widget and panel, drawn at that monitor's scale; its flyout and menu open on that monitor.
struct Satellite {
    Indicator::Kind kind{};
    HWND panel = nullptr; // the bar it stands on
    HWND window = nullptr;
    render::Surface surface;
    bool hot = false;
    int hotItem = 0; // the agents island holds several icons side by side: the one under the pointer
    bool dropping = false; // the shelf island takes files (tray_shelf_drop.hpp)
};
static bool dropReady();
static void dropTargetOn(HWND window);
static void dropTargetOff(HWND window);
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
        case Indicator::Agents: return L"agents";
        case Indicator::Media: return L"media";
        case Indicator::Mic: return L"mic";
        case Indicator::Devices: return L"devices";
        case Indicator::Shelf: return L"shelf";
        case Indicator::Drawer: return L"drawer";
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
// The icons a widget window shows: one, except the agents island (the general icon and one per pinned agent, side by side).
static std::vector<const Indicator*> satelliteItems(const Satellite& s) {
    std::vector<const Indicator*> out;
    for (auto& i : satelliteData)
        if (i.kind == s.kind || (s.kind == Indicator::Agents && i.kind == Indicator::AgentPin)) out.push_back(&i);
    return out;
}
// Which icon of the window a client point (packed lParam) is over.
static int satelliteItemAt(HWND w, const Satellite& s, LPARAM point) {
    if (s.kind != Indicator::Agents) return 0;
    int unit = MulDiv(30, GetDpiForWindow(w), 96);
    int along = vertical() ? GET_Y_LPARAM(point) : GET_X_LPARAM(point);
    return std::max(0, along / std::max(1, unit));
}
// The screen rectangle of icon `item` of the window.
static RECT satelliteItemRect(HWND w, int item) {
    RECT r{};
    GetWindowRect(w, &r);
    int unit = MulDiv(30, GetDpiForWindow(w), 96);
    if (vertical()) {
        r.top += item * unit;
        r.bottom = r.top + unit;
    } else {
        r.left += item * unit;
        r.right = r.left + unit;
    }
    return r;
}
static bool overDrawerButton(POINT pt) {
    for (auto& s : satellites) {
        RECT r{};
        if (s->kind == Indicator::Drawer && s->window && IsWindowVisible(s->window) && GetWindowRect(s->window, &r) && PtInRect(&r, pt)) return true;
    }
    return false;
}
static void satellitesChanged() {
    for (auto& s : satellites)
        if (s->window) InvalidateRect(s->window, nullptr, FALSE);
}
// A turn of the agents ring (12 a second while an agent works) repaints only the islands that show it: every composition window costs about
// 4.5 ms, and repainting all of them each turn kept the shell at a third of a core while an agent was working (measured 19.11.2026).
static void agentSatellitesChanged() {
    for (auto& s : satellites)
        if (s->window && (s->kind == Indicator::Agents || s->kind == Indicator::AgentPin)) InvalidateRect(s->window, nullptr, FALSE);
}
// While the colours cross over (themeFade) the tray and each widget are painted in turn, one window per frame. Painting a
// composition window costs about 4.5 ms here whatever its size (measured 12.11.2026, 160 Hz), so all of them in every frame
// took 30-47 ms and the bars, on the same thread, stood still until the tray was done. The last frame repaints them all.
static void fadeRepaintNext() {
    static size_t turn = 0;
    std::vector<HWND> shown;
    if (tray && IsWindowVisible(tray)) shown.push_back(tray);
    for (auto& s : satellites)
        if (s->window && IsWindowVisible(s->window)) shown.push_back(s->window);
    if (shown.empty()) return;
    HWND next = shown[turn++ % shown.size()];
    InvalidateRect(next, nullptr, FALSE);
    UpdateWindow(next);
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
    // `cell` is the tray's own (the scale of its monitor): this bar may stand on a monitor with another one.
    struct CellOf {
        int kept;
        explicit CellOf(HWND w) : kept(cell) { cell = MulDiv(30, GetDpiForWindow(w), 96); }
        ~CellOf() { cell = kept; }
    } ownCell(s.window);
    if (s.kind == Indicator::Agents) {
        auto items = satelliteItems(s);
        float x0 = 0, y0 = 0;
        for (size_t n = 0; n < items.size(); ++n) {
            float cx = vertical() ? (r.left + r.right) / 2.f : r.left + (n + .5f) * cell + x0;
            float cy = vertical() ? r.top + (n + .5f) * cell + y0 : (r.top + r.bottom) / 2.f;
            float slotHalf = (cell - 4 * scale) / 2;
            auto pill = D2D1::RectF(cx - slotHalf, cy - slotHalf, cx + slotHalf, cy + slotHalf);
            drawIndicator(dc, *items[n], D2D1::Point2F(cx, cy), D2D1::Point2F(cx, cy), pill, scale, s.hot && s.hotItem == (int)n ? 1.f : 0.f);
        }
    } else if (auto i = satelliteIndicator(s)) {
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
            if (s && (!s->hot || s->hotItem != satelliteItemAt(w, *s, b))) {
                s->hot = true;
                s->hotItem = satelliteItemAt(w, *s, b);
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
                TrackMouseEvent(&track);
                InvalidateRect(w, nullptr, FALSE);
                auto shown = satelliteItems(*s);
                if (s->hotItem < (int)shown.size()) {
                    auto i = shown[s->hotItem];
                    RECT anchor = satelliteItemRect(w, s->hotItem);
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
            if (s) {
                auto shown = satelliteItems(*s);
                int item = satelliteItemAt(w, *s, b);
                if (item < (int)shown.size()) {
                    RECT cellRect = satelliteItemRect(w, item);
                    POINT anchor = vertical() ? POINT{panelEdge == panel::Edge::Left ? cellRect.right : cellRect.left, (cellRect.top + cellRect.bottom) / 2}
                                              : POINT{(cellRect.left + cellRect.right) / 2, panelEdge == panel::Edge::Bottom ? cellRect.top : cellRect.bottom};
                    activateIndicatorAt(*shown[item], anchor, m == WM_MBUTTONUP, -1);
                }
            }
            return 0;
        case WM_RBUTTONUP:
            if (s) {
                auto shown = satelliteItems(*s);
                int item = satelliteItemAt(w, *s, b);
                if (item < (int)shown.size()) {
                    RECT bar = satelliteItemRect(w, item);
                    POINT at = vertical() ? POINT{bar.left, (bar.top + bar.bottom) / 2} : POINT{(bar.left + bar.right) / 2, bar.top};
                    POINT anchor = vertical() ? POINT{panelEdge == panel::Edge::Left ? bar.right : bar.left, (bar.top + bar.bottom) / 2}
                                              : POINT{(bar.left + bar.right) / 2, panelEdge == panel::Edge::Bottom ? bar.top : bar.bottom};
                    indicatorMenuAt(*shown[item], at, bar, anchor, -1);
                }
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
    if (s.window && s.dropping) dropTargetOff(s.window);
    s.dropping = false;
    if (s.window) DestroyWindow(s.window);
    s.window = nullptr;
}
static HMODULE satelliteModule() {
    HMODULE mod = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCWSTR)&satelliteModule, &mod);
    return mod ? mod : GetModuleHandleW(nullptr);
}
// Our own bars, one per monitor (the classes are shared by every running copy).
static std::vector<HWND> ownPanels() {
    std::vector<HWND> found;
    for (HWND w = FindWindowW(L"NotNow.Panel", nullptr); w; w = FindWindowExW(nullptr, w, L"NotNow.Panel", nullptr)) {
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        if (pid == GetCurrentProcessId()) found.push_back(w);
    }
    return found;
}
// Called by position(): one window per widget on every bar, on the rectangle that bar published. `trayPanel` is the bar the
// tray lives in (tray_screen.hpp: [tray] monitor) and `trayCovered` its state: the widgets there are hidden with the tray, the ones on
// another monitor with their own bar (a fullscreen game on that monitor, the bar auto-hidden, sliding or being edited).
static void placeSatellites(HWND trayPanel, bool trayCovered, bool slideOnly) {
    auto panels = ownPanels();
    for (auto it = satellites.begin(); it != satellites.end();) { // a widget put back into the tray (or switched off), or a bar that is gone
        bool wanted = std::find(detachedKinds.begin(), detachedKinds.end(), (*it)->kind) != detachedKinds.end();
        if (!wanted || std::find(panels.begin(), panels.end(), (*it)->panel) == panels.end()) {
            dropSatellite(**it);
            it = satellites.erase(it);
        } else
            ++it;
    }
    for (auto panel : panels) {
        bool covered = trayCovered;
        if (panel != trayPanel)
            covered = coveringForeground(MonitorFromWindow(panel, MONITOR_DEFAULTTONEAREST)) != nullptr || !IsWindowVisible(panel) ||
                      trayscreen::hiddenByPanel(panel) || GetPropW(panel, L"NotNow.PanelEditing") != nullptr;
        for (auto kind : detachedKinds) {
            Satellite* s = nullptr;
            for (auto& each : satellites)
                if (each->kind == kind && each->panel == panel) s = each.get();
            if (!s) {
                satellites.push_back(std::make_unique<Satellite>());
                s = satellites.back().get();
                s->kind = kind;
                s->panel = panel;
            }
            std::wstring name = satelliteName(kind);
            auto at = (ULONG_PTR)GetPropW(panel, (L"NotNow.WidgetAt." + name).c_str());
            auto size = (ULONG_PTR)GetPropW(panel, (L"NotNow.WidgetSize." + name).c_str());
            bool shown = at && size && !covered && trayDirect && satelliteIndicator(*s);
            if (!shown) {
                if (s->window) ShowWindow(s->window, SW_HIDE);
                continue;
            }
            if (!s->window) {
                s->window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP, L"NotNow.TrayWidget",
                                            name.c_str(), WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, satelliteModule(), nullptr);
                if (!s->window) continue;
            }
            if (kind == Indicator::Shelf && !s->dropping && dropReady()) { // after startShelfDrop has made OLE ready
                dropTargetOn(s->window);
                s->dropping = true;
            }
            int x = (int)(UINT)(at & 0xFFFFFFFF), y = (int)(UINT)(at >> 32), width = (int)(UINT)(size & 0xFFFFFFFF), height = (int)(UINT)(size >> 32);
            POINT slide = trayscreen::slideOffset(panel); // the bar slides in or out: the widget goes along
            x += slide.x;
            y += slide.y;
            RECT was{};
            GetWindowRect(s->window, &was);
            bool moved = was.left != x || was.top != y || was.right - was.left != width || was.bottom - was.top != height;
            if (moved) SetWindowPos(s->window, nullptr, x, y, width, height, SWP_NOACTIVATE | SWP_NOZORDER);
            // Above its panel, as the tray is; only reordered when the panel has ended up above it.
            bool above = false;
            for (HWND w = GetWindow(s->window, GW_HWNDPREV); w && !above; w = GetWindow(w, GW_HWNDPREV)) above = w == panel;
            if (above) {
                auto beforePanel = GetWindow(panel, GW_HWNDPREV);
                SetWindowPos(s->window, beforePanel && beforePanel != s->window ? beforePanel : HWND_TOPMOST, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            }
            if (!IsWindowVisible(s->window)) ShowWindow(s->window, SW_SHOWNOACTIVATE);
            if (!slideOnly) InvalidateRect(s->window, nullptr, FALSE);
        }
    }
}
static void registerSatellites() {
    WNDCLASSW wc{};
    wc.hInstance = satelliteModule();
    wc.lpfnWndProc = satelliteProc;
    wc.lpszClassName = L"NotNow.TrayWidget";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
}
static void stopSatellites() {
    for (auto& s : satellites) dropSatellite(*s);
    satellites.clear();
    satelliteData.clear();
    UnregisterClassW(L"NotNow.TrayWidget", satelliteModule());
}
