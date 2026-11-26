#pragma once
// Part of panel.cpp: auto-hide, slide animation, panel placement and work area
// ---- Auto-hide (panel_autohide.hpp) ----
constexpr UINT_PTR AutoHideTimer = 7, SlideTimer = 8, MotionFrame = 66, TitleTimer = 11, EditFocusTimer = 95;
constexpr UINT MSG_CHOOSE_LOGO = WM_APP + 60; // edit mode: open the file dialog for the picture of the logo (posted, not run inside the capture handler)
constexpr UINT MSG_CHOOSE_WALLPAPER = WM_APP + 61; // edit mode: open the file dialog for the panel background picture (posted cleanly)
// The name of the application window in front for Block::Title ("" when the desktop, the panel or a system window has the focus).
static std::wstring frontTitle() {
    HWND root = GetAncestor(GetForegroundWindow(), GA_ROOT);
    return root && appWindow(root, true) ? title(root) : std::wstring();
}
static void refresh(Panel* p);
static void openFlyoutAt(HWND owner, const wchar_t* exe, const wchar_t* option, FlyoutKind kind);
static void updatePanelLayout(Panel* p);
static void autoHideArm(Panel* p);
// The topmost application window on `monitor` (z-order, not focus) when it covers the whole monitor like a borderless game.
// A game left running on one monitor while the focus is on the other keeps hiding that monitor's panel. Only cheap reads;
// the walk stops at the first application window that touches the monitor. Skipped: ours, shell surfaces, tool windows,
// click-through/no-activate overlays, minimized and cloaked windows.
static HWND topmostCovering(HMONITOR monitor) {
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(monitor, &mi)) return nullptr;
    DWORD self = GetCurrentProcessId();
    int seen = 0;
    for (HWND w = GetTopWindow(nullptr); w && seen < 400; w = GetWindow(w, GW_HWNDNEXT), ++seen) {
        if (!IsWindowVisible(w)) continue;
        RECT r{}, hit{};
        if (!GetWindowRect(w, &r) || !IntersectRect(&hit, &r, &mi.rcMonitor)) continue;
        if (IsIconic(w)) continue;
        LONG_PTR ex = GetWindowLongPtrW(w, GWL_EXSTYLE);
        if (ex & (WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE)) continue;
        DWORD cloaked = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) continue;
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        if (pid == self) continue;
        wchar_t cls[64]{};
        GetClassNameW(w, cls, 64);
        if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW") || !wcscmp(cls, L"Shell_TrayWnd")) continue;
        if (shellSurfaceProcess(pid)) continue;
        return coveringWindow(w, monitor); // the first real window decides: a small one over the game lets the panel back
    }
    return nullptr;
}
static HWND coveredApplication(Panel* p) {
    if(auto w=coveringForeground(p->monitor))return w;
    if(auto w=coveringWindow(applicationFront.observeCached(GetForegroundWindow(), 100),p->monitor))return w;
    return topmostCovering(p->monitor);
}
static void pauseSlide(Panel* p) {
    p->slidePump.enable(false);
    KillTimer(p->w, SlideTimer);
}
// The band moved outwards by `out` of its thickness (0 = in place); by default where the slide stands now.
static RECT slideRect(const Panel* p, float out = -1.f) {
    RECT r = p->bandRect;
    int d = (int)lroundf((out < 0.f ? p->slide : out) * (float)p->height);
    switch (edge) {
        case panel::Edge::Top: OffsetRect(&r, 0, -d); break;
        case panel::Edge::Bottom: OffsetRect(&r, 0, d); break;
        case panel::Edge::Left: OffsetRect(&r, -d, 0); break;
        case panel::Edge::Right: OffsetRect(&r, d, 0); break;
    }
    return r;
}
// Our own tray window (Explorer's Shell_TrayWnd is another process): the tray and its widgets slide with the bar.
static HWND ourTrayWindow() {
    static HWND ours = nullptr;
    if (!ours || !IsWindow(ours)) {
        ours = nullptr;
        for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, L"Shell_TrayWnd", nullptr)) != nullptr;) {
            DWORD pid = 0;
            GetWindowThreadProcessId(w, &pid);
            if (pid == GetCurrentProcessId()) { ours = w; break; }
        }
    }
    return ours;
}
// Where the window is against its resting place goes to the tray (tray_screen.hpp), which moves its windows by the same.
static void publishSlide(Panel* p) {
    RECT r = slideRect(p);
    int dx = r.left - p->bandRect.left, dy = r.top - p->bandRect.top;
    HANDLE now = dx || dy ? (HANDLE)(((ULONG_PTR)(UINT)dy << 32) | (ULONG_PTR)(UINT)dx) : nullptr;
    if (GetPropW(p->w, L"NotNow.SlideBy") == now) return;
    if (now) SetPropW(p->w, L"NotNow.SlideBy", now);
    else RemovePropW(p->w, L"NotNow.SlideBy");
    if (auto tray = ourTrayWindow()) PostMessageW(tray, trayscreen::slideMessage(), 0, 0);
}
static void finishSlide(Panel* p) {
    bool wasShown = IsWindowVisible(p->w), slid = GetPropW(p->w, L"NotNow.Sliding") != nullptr;
    p->slide = p->concealed ? 1.f : 0.f;
    pauseSlide(p);
    auto r = slideRect(p);
    SetWindowPos(p->w, HWND_TOPMOST, r.left, r.top, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    RemovePropW(p->w, L"NotNow.Sliding");
    publishSlide(p);
    if (p->concealed) {
        ShowWindow(p->w, SW_HIDE);
        if (wasShown || slid) PostMessageW(host.window, EV_REFRESH, 0, 0); // the tray goes with the bar
    } else {
        RemovePropW(p->w, L"NotNow.Concealed");
        PostMessageW(host.window, EV_REFRESH, 0, 0); // the tray is back for good once the bar is in place
    }
}
// Starts sliding the panel out (concealed) or in. The tray and its widgets slide with it (publishSlide; tray.cpp).
static void setConcealed(Panel* p, bool concealed, bool immediate = false) {
    if (p->concealed == concealed) { if (immediate) finishSlide(p); return; }
    p->concealed = concealed;
    if (concealed) p->preview.hideNow();
    startupLog(host, (std::wstring(concealed ? L"panel auto-hide out at " : L"panel auto-hide in at ") + stamp()).c_str());
    SetPropW(p->w, L"NotNow.Concealed", (HANDLE)1);
    SetPropW(p->w, L"NotNow.Sliding", (HANDLE)1); // until finishSlide: the tray is not hidden meanwhile, it follows the bar
    if (concealed) PostMessageW(host.window, EV_REFRESH, 0, 0);
    if (immediate) { finishSlide(p); return; }
    if(concealed&&!IsWindowVisible(p->w)){finishSlide(p);return;}
    if (!concealed && !IsWindowVisible(p->w)) {
        auto r = slideRect(p);
        SetWindowPos(p->w, HWND_TOPMOST, r.left, r.top, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    if (motion::reducedMotion()) {
        finishSlide(p);
        return;
    }
    p->slideMotion.begin(p->slide, concealed ? 1.f : 0.f, vsync::nowMs(), concealed ? motion::Close : motion::Open);
    if (!p->slideMotion.moving(vsync::nowMs())) { finishSlide(p); return; }
    publishSlide(p); // the tray shows at the bar's place at once (a hidden bar coming in: it was not shown before)
    PostMessageW(host.window, EV_REFRESH, 0, 0);
    if (p->slidePump.start(p->w, WM_TIMER, SlideTimer)) p->slidePump.enable(true);
    else SetTimer(p->w, SlideTimer, 15, nullptr);
}
static void stepSlide(Panel* p) {
    double now = vsync::nowMs();
    if (!p->slideMotion.moving(now) || motion::reducedMotion()) {
        finishSlide(p);
        return;
    }
    p->slide = p->slideMotion.value(now);
    auto r = slideRect(p);
    SetWindowPos(p->w, HWND_TOPMOST, r.left, r.top, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    InvalidateRect(p->w, nullptr, FALSE);
    publishSlide(p); // the tray and its widgets move by the same, in this frame
}
// True when this thread's desktop is the one receiving input (true when that cannot be told).
static bool onInputDesktop() {
    // Asked on auto-hide ticks while the cursor reads 0,0: the answer is kept for a second (three kernel calls each time).
    static ULONGLONG askedAt = 0;
    static bool answer = true;
    auto now = GetTickCount64();
    if (askedAt && now - askedAt < 1000) return answer;
    askedAt = now;
    HDESK input = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!input) return answer = true;
    wchar_t inputName[128]{}, ownName[128]{};
    bool same = !GetUserObjectInformationW(input, UOI_NAME, inputName, sizeof(inputName), nullptr) ||
                !GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, ownName, sizeof(ownName), nullptr) ||
                !_wcsicmp(inputName, ownName);
    CloseDesktop(input);
    return answer = same;
}
static bool ourPopupInFront() {
    // Asked on every auto-hide tick: the class of a window does not change, so the answer for the same window is kept for half a second.
    static HWND lastWindow = nullptr;
    static bool lastAnswer = false;
    static ULONGLONG lastAt = 0;
    HWND front = GetForegroundWindow();
    ULONGLONG now = GetTickCount64();
    if (front && front == lastWindow && now - lastAt < 500) return lastAnswer;
    wchar_t cls[64]{};
    GetClassNameW(front, cls, 64);
    lastWindow = front;
    lastAt = now;
    lastAnswer = !wcsncmp(cls, L"NotNow Shell.", std::size(L"NotNow Shell.") - 1) || !wcscmp(cls, L"Shell_TrayWnd");
    return lastAnswer;
}
static void autoHideTick(Panel* p) {
    auto now = GetTickCount64();
    if (gameFront) {
        p->covered = true;
        p->coverAt = now;
    } else if (now - p->coverAt >= 150 || !p->autoHideInterval) { // without the poll every check is an event: look again
        p->covered = coveredApplication(p) != nullptr;
        p->coverAt = now;
    }
    bool fullscreen = p->covered;
    if (fullscreen) p->uncoveredSince = 0;
    else if (p->hide.fullscreen) {
        // Retain fullscreen policy through brief foreground/geometry hand-offs, without blocking an edge reveal.
        if (!p->uncoveredSince) p->uncoveredSince = now;
        fullscreen = now - p->uncoveredSince < 400;
    }
    bool enteredFullscreen = fullscreen && !p->hide.fullscreen;
    if (editing && !fullscreen) { // editing the bar: it stays in view (on a switched-off monitor too, so it can be switched on)
        setConcealed(p, false);
        return;
    }
    if (offSaved(p)) { // "show the panel on this screen" is off: hidden, no edge reveal, no poll
        setConcealed(p, true, true);
        p->hideWanted = true;
        autoHideArm(p);
        return;
    }
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(p->monitor, &mi)) return;
    auto fg = applicationFront.observeCached(GetForegroundWindow(), 100);
    autohide::Input in;
    in.mode = autoHide;
    in.now = now;
    in.fullscreenInFront = fullscreen;
    bool here = fg && !IsIconic(fg) && MonitorFromWindow(fg, MONITOR_DEFAULTTONULL) == p->monitor;
    in.maximizedInFront = here && IsZoomed(fg);
    POINT pt{};
    // Off the input desktop (tests on a private desktop) the cursor reads as 0,0 — the very corner that counts as the
    // edge: there is no pointer for this panel then. Over a game with the panel hidden only Win reveals it (autohide::step):
    // the pointer is not read on that 4 Hz tick at all.
    // A fullscreen game on THIS monitor: with two monitors the core never goes into game mode (gameFront stays false, the other
    // screen's bar must live on), so the game is asked about here, per panel (owner, 19.11.2026: Dota, two screens, the bar slid
    // up over the chat when the mouse went to the bottom edge). Videos and browsers keep their edge reveal (fullscreenForeground).
    bool gameHere = fullscreen && (gameFront || fullscreenForeground(p->monitor) != nullptr);
    bool pointerMatters = !(gameHere && !p->hide.shown);
    bool pointer = pointerMatters && GetCursorPos(&pt) && !(pt.x == 0 && pt.y == 0 && !onInputDesktop());
    RECT m = mi.rcMonitor;
    bool inSpan = edge == panel::Edge::Top || edge == panel::Edge::Bottom ? pt.x >= m.left && pt.x < m.right
                                                                          : pt.y >= m.top && pt.y < m.bottom;
    int s = autohide::EdgeSlack;
    in.pointerAtEdge = pointer && inSpan && (edge == panel::Edge::Top      ? pt.y >= m.top && pt.y < m.top + s
                                  : edge == panel::Edge::Bottom ? pt.y >= m.bottom - s && pt.y < m.bottom
                                  : edge == panel::Edge::Left   ? pt.x >= m.left && pt.x < m.left + s
                                                                : pt.x >= m.right - s && pt.x < m.right);
    RECT actual{};
    if (pointer) GetWindowRect(p->w, &actual);
    POINT local{pt.x-actual.left,pt.y-actual.top};
    in.pointerOverPanel = pointer && IsWindowVisible(p->w) && PtInRect(&p->layout.bar, local) != 0;
    in.winHeld = ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) != 0;
    if (in.winHeld) // Win with another key (Win+Shift+S, Win+arrows) is a chord, not a request for the panel
        for (int vk = 0x08; vk < 0xFF; ++vk)
            if (vk != VK_LWIN && vk != VK_RWIN && (GetAsyncKeyState(vk) & 0x8000)) { in.winHeld = false; break; }
    in.popupOpen = ourPopupInFront();
    in.gameInFront = gameHere;
    p->hideWanted = autohide::wantsHidden(in);
    bool shown = autohide::step(p->hide, in);
    setConcealed(p, !shown, enteredFullscreen);
    autoHideArm(p);
}
// Fullscreen needs edge polling even in Off mode. No input window is left behind to catch the edge.
// The poll runs only while the panel is hidden, about to hide or shown on demand over a window that wants it hidden: that is
// when the pointer at the edge, over the bar, or the Win key matter. A panel in plain view (`maximized` mode, nothing
// maximized in front) waits for events instead: a foreground change (EV_FOREGROUND), a maximize, restore or fullscreen of the
// foreground window (its location change reaches the core) and every window refresh call autoHideTick (it used to tick 20
// times a second all day: ~9 ms of CPU per second live, 7.11.2026).
static void autoHideArm(Panel* p) {
    bool poll = (gameFront || p->hide.fullscreen || p->hideWanted || p->concealed || !p->hide.shown) && !(offSaved(p) && !editing);
    UINT interval = poll ? (gameFront ? 250 : 50) : 0;
    if (interval == p->autoHideInterval) return;
    p->autoHideInterval = interval;
    if (interval) SetTimer(p->w, AutoHideTimer, interval, nullptr);
    else KillTimer(p->w, AutoHideTimer);
}
static void place(Panel* p) {
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(p->monitor, &mi);
    RECT r = mi.rcMonitor;
    // The window is the whole band; the visible bar floats inside it by panelMargin.
    p->height = MulDiv(panelHeight + 2 * panelMargin, p->dpi, 96);
    UINT abEdge = edge == panel::Edge::Bottom ? ABE_BOTTOM
                  : edge == panel::Edge::Left ? ABE_LEFT
                  : edge == panel::Edge::Right ? ABE_RIGHT
                                               : ABE_TOP;
    APPBARDATA a{sizeof(a)};
    a.hWnd = p->w;
    a.uEdge = abEdge;
    a.rc = r;
    if (p->appbar && p->appbarEdge != abEdge) {
        taskbar::appBarMessage(ABM_REMOVE, &a);
        p->appbar = false;
    }
    bool ownTaskbar = ownTaskbarMode();
    // auto-hide overlays native maximize, with no appbar resize; a monitor without a bar keeps its whole area
    bool reserve = autohide::reservesWorkArea(autoHide) && !offSaved(p);
    if (p->appbar && (ownTaskbar || !reserve)) {
        taskbar::appBarMessage(ABM_REMOVE, &a);
        p->appbar = false;
    }
    if (!host.shell && !ownTaskbar && reserve && !p->appbar && !safemode::active()) { // safe mode sends nothing to Explorer's taskbar: the panel floats
        a.uCallbackMessage = appbarMsg;
        UINT_PTR added = 0; // Explorer not answering in time: no appbar this round, place() retries on the next call
        p->appbar = taskbar::appBarMessage(ABM_NEW, &a, &added) && added != 0;
        p->appbarEdge = abEdge;
    }
    if (p->appbar && taskbar::appBarMessage(ABM_QUERYPOS, &a)) {
        a.rc = panel::band(a.rc, p->height, edge);
        taskbar::appBarMessage(ABM_SETPOS, &a);
        r = a.rc;
    } else
        r = panel::band(r, p->height, edge);
    p->bandRect = r;
    r = slideRect(p);
    SetWindowPos(p->w, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE);
    publishSlide(p);
    updatePanelLayout(p);
    autoHideArm(p);
    keepWorkArea(p); // restored in releaseWorkArea
    // Icons the user left in the strip the panel now covers move out of it (the work area alone does not move them).
    RECT barScreen = p->layout.bar;
    OffsetRect(&barScreen, p->bandRect.left, p->bandRect.top);
    if (!host.shell && !safemode::active() && !editing && autohide::reservesWorkArea(autoHide)) {
        desktopicons::nudgePanel(mi.rcMonitor, barScreen, p->height, edge);
    }
}
static void releaseWorkArea(const Panel* p) {
    if (!p->workReserved && !reserveWorkArea) return;
    workarea::Monitor mi;
    if (!workarea::info(p->monitor, mi)) return;
    // Back to what the area was before our first cut (a visible Explorer taskbar keeps its strip); the whole monitor
    // when the journal does not say.
    RECT target = mi.bounds;
    auto file = journal::path(host.config);
    journal::Box bounds, original;
    if (journal::originalOf(file, mi.device, bounds, original) && bounds == journal::box(mi.bounds)) target = journal::rect(original);
    if (workarea::set(mi, target, true)) journal::clearCutFile(file, mi.device);
}
