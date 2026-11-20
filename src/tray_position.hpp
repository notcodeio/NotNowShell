#pragma once
// Part of tray.cpp: slot geometry, tooltips and panel bar positioning
static int lead() {
    return (int)indicators.size();
}
// Width of the leading modules in cells (sound and battery take two).
static int leadCells() {
    int n = 0;
    for (auto& i : indicators) n += i.cells();
    return n;
}
// Slots are numbered 0..lead()-1 for the modules, then the drawer button and the pinned icons, one cell each.
// Start (along the slot axis, relative to the tray window) and length of slot `j` in pixels.
static int slotStart(int j) {
    int cells = 0;
    for (int k = 0; k < j && k < lead(); ++k) cells += indicators[k].cells();
    if (j > lead()) cells += j - lead();
    return cells * cell;
}
static int slotLength(int j) {
    return (j < lead() ? indicators[j].cells() : 1) * cell;
}
// The slot under position `x` along the axis, or -1.
static int slotAt(int x) {
    if (x < 0) return -1;
    int total = leadCells() * cell;
    if (x < total) {
        int start = 0;
        for (int k = 0; k < lead(); ++k) {
            start += indicators[k].cells() * cell;
            if (x < start) return k;
        }
    }
    return lead() + (x - total) / std::max(1, cell);
}
// A panel on the left or right edge turns the tray into a column of slots.
static bool vertical() {
    return panelEnabled && panel::isVertical(panelEdge);
}
// Mouse position along the slot axis: x for a row of icons, y for a column.
static int along(LPARAM b) {
    return vertical() ? GET_Y_LPARAM(b) : GET_X_LPARAM(b);
}
// Centre of slot `j` (offset `part` cells into it) inside the tray window's client rectangle `r`.
static D2D1_POINT_2F slotCenter(int j, const RECT& r, float part = -1.f) {
    float mid = part < 0 ? slotStart(j) + slotLength(j) / 2.f : slotStart(j) + (part + .5f) * cell;
    return vertical() ? D2D1::Point2F((r.left + r.right) / 2.f, mid) : D2D1::Point2F(mid, (r.top + r.bottom) / 2.f);
}
// Tooltips are the kit's Direct2D card, opened on the side of the slot that faces the screen centre.
static void showTip(const std::wstring& text, int slot) {
    RECT window{};
    GetWindowRect(tray, &window);
    tipStyle.s = GetDpiForWindow(tray) / 96.f;
    int start = slotStart(slot), length = slotLength(slot);
    RECT anchor = vertical() ? RECT{window.left, window.top + start, window.right, window.top + start + length}
                             : RECT{window.left + start, window.top, window.left + start + length, window.bottom};
    auto side = vertical() ? (panelEdge == panel::Edge::Left ? ui::TipSide::Right : ui::TipSide::Left)
                           : (panelEdge == panel::Edge::Bottom ? ui::TipSide::Above : ui::TipSide::Below);
    tip.hover(device, tipStyle, text, anchor, side);
}
static void closeDrawer();
static void placeSatellites(HWND ownPanel, bool covered, bool slideOnly = false); // tray_satellite.hpp
// Classes are shared by every running copy. Coordinates, z-order and visibility
// must all come from the same panel in our process on the target monitor.
static HWND panelOnMonitor(HMONITOR monitor) {
    for (HWND w = FindWindowW(L"NotNow.Panel", nullptr); w;
         w = FindWindowExW(nullptr, w, L"NotNow.Panel", nullptr)) {
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        if (pid == GetCurrentProcessId() && MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST) == monitor) return w;
    }
    return nullptr;
}
// `slideOnly`: called on every step of the bar's slide; only the places of the windows change then, nothing is repainted.
static void position(bool slideOnly = false) {
    if (!tray) return;
    HMONITOR home = panelEnabled ? trayscreen::resolve(trayMonitors, trayMonitorKey, trayOffMonitors)
                                 : MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY); // the monitor of the tray icons
    HWND ownPanel = panelEnabled ? panelOnMonitor(home) : nullptr;
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(home, &mi);
    cell = MulDiv(30, GetDpiForWindow(tray), 96);
    // Indicators come first, then the drawer button when some icons sit in the drawer, then the pinned icons.
    int count = leadCells() + (hasChevron() ? 1 : 0);
    previewChevron = hasChevron();
    for (auto& i : icons)
        if (!i.hidden && !inDrawerIcon(i)) ++count;
    if (drawerOpen && !drawerHasIcons()) closeDrawer();
    int width = std::max(cell, cell * count);
    RECT target{mi.rcWork.right - width - 12, mi.rcWork.bottom - cell - 12, 0, 0};
    target.right = target.left + width;
    target.bottom = target.top + cell;
    if (panelEnabled) {
        UINT dpi = GetDpiForWindow(tray);
        // Inside the floating bar, left of the clock (see panel_layout.hpp).
        int bar = MulDiv(panelHeight, dpi, 96), margin = MulDiv(panelMargin, dpi, 96);
        int band = bar + 2 * margin;
        if (vertical()) {
            // A column above the volume button at the bottom of the band, as wide as the bar.
            int length = width;
            RECT strip = panel::band(mi.rcMonitor, band, panelEdge);
            target = {strip.left + margin, strip.bottom - panel::trayInsetVertical(panelMargin, (int)dpi) - length, 0, 0};
            target.right = target.left + bar;
            target.bottom = target.top + length;
        } else {
            target = {mi.rcMonitor.right - panel::trayInset(panelMargin, (int)dpi) - width,
                      (panelEdge == panel::Edge::Bottom ? mi.rcMonitor.bottom - band : mi.rcMonitor.top) + margin, 0, 0};
            target.right = target.left + width;
            target.bottom = target.top + bar;
        }
        // The panel may have put the tray elsewhere in the bar (edit mode, `[appearance] panelOrder`): it publishes the
        // screen position of the slot in a window property (panel.cpp publishTray).
        if (auto at = ownPanel ? (ULONG_PTR)GetPropW(ownPanel, L"NotNow.TrayAt") : 0) {
            int w = (int)(target.right - target.left), h = (int)(target.bottom - target.top);
            target.left = (LONG)(UINT)(at & 0xFFFFFFFF);
            target.top = (LONG)(UINT)(at >> 32);
            target.right = target.left + w;
            target.bottom = target.top + h;
        }
    }
    // Keep the tray directly above the panel bar, but never above an app's menu that is open over the panel:
    // only reorder when a panel window has ended up above the tray.
    HWND insertAfter = nullptr;
    if (ownPanel) {
        bool above = false;
        for (HWND w = GetWindow(tray, GW_HWNDPREV); w && !above; w = GetWindow(w, GW_HWNDPREV)) above = w == ownPanel;
        if (above) {
            auto beforePanel = GetWindow(ownPanel, GW_HWNDPREV);
            insertAfter = beforePanel ? beforePanel : HWND_TOPMOST;
        }
    }
    POINT slide = ownPanel ? trayscreen::slideOffset(ownPanel) : POINT{0, 0}; // the bar is on its way in or out: the tray goes along
    SetWindowPos(tray, nullptr, target.left + slide.x, target.top + slide.y, target.right - target.left, target.bottom - target.top,
                 SWP_NOACTIVATE | SWP_NOZORDER);
    if (insertAfter) SetWindowPos(tray, insertAfter, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    // Hidden while a fullscreen game covers the monitor, and whenever the panel it lives in is hidden.
    bool covered = coveringForeground(home) != nullptr;
    if (ownPanel)
        // Also while the panel is auto-hidden (not while it slides: the tray slides with it) or editing, and when the tray is
        // overflowed or a hidden part of the bar.
        covered = covered || !IsWindowVisible(ownPanel) || trayscreen::hiddenByPanel(ownPanel) ||
                  GetPropW(ownPanel, L"NotNow.TrayOverflow") != nullptr ||
                  GetPropW(ownPanel, L"NotNow.PanelEditing") != nullptr ||
                  GetPropW(ownPanel, L"NotNow.TrayOff") != nullptr;
    ShowWindow(tray, count && !covered ? SW_SHOWNOACTIVATE : SW_HIDE);
    placeSatellites(ownPanel, covered, slideOnly);
    if (!slideOnly) InvalidateRect(tray, nullptr, FALSE);
    // Let the panel shrink its task area when the tray footprint changes.
    if (!EqualRect(&target, &lastTray) || lastVisible != (count != 0)) {
        lastTray = target;
        lastVisible = count != 0;
        // Repaint the panel right away so its layout follows the new tray width instead of lagging a refresh behind.
        if (ownPanel) InvalidateRect(ownPanel, nullptr, FALSE);
        PostMessageW(host.window, EV_REFRESH, 0, 0);
    }
}
