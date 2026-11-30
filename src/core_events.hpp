#pragma once
// Part of main.cpp: WinEvent hook thread and foreground game/fullscreen monitor.

static constexpr DWORD EventCloaked = 0x8017, EventUncloaked = 0x8018;

struct ExplorerBars {
    HWND handles[16]{};
    int count = 0;
    bool contains(HWND w) const {
        for (int i = 0; i < count; ++i)
            if (handles[i] == w) return true;
        return false;
    }
    void refresh() {
        count = 0;
        for (auto w : taskbar::windows())
            if (count < 16) handles[count++] = w;
    }
    void consider(DWORD event, HWND w) {
        if (event == EVENT_OBJECT_DESTROY) {
            for (int i = 0; i < count; ++i)
                if (handles[i] == w) { handles[i] = handles[--count]; break; }
            return;
        }
        if (contains(w)) return;
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        if (!pid || pid == GetCurrentProcessId()) return;
        wchar_t cls[32]{};
        if (!GetClassNameW(w, cls, 32)) return;
        if (wcscmp(cls, L"Shell_TrayWnd") && wcscmp(cls, L"Shell_SecondaryTrayWnd")) return;
        if (auto proc = hotSwap::explorerForWindow(w)) {
            CloseHandle(proc);
            if (count < 16) handles[count++] = w;
        }
    }
};
static ExplorerBars explorerBars;

static void recordRefreshTarget(HWND w) {
    if (dirtyRefreshAll.load(std::memory_order_relaxed)) return;
    HWND expected = nullptr;
    if (!dirtyRefreshWindow.compare_exchange_strong(expected, w) && expected != w)
        dirtyRefreshAll.store(true, std::memory_order_relaxed);
}

static void CALLBACK changed(HWINEVENTHOOK, DWORD event, HWND w, LONG object, LONG, DWORD, DWORD) {
    if (w && object == OBJID_WINDOW) {
        if (event == EVENT_OBJECT_CREATE || event == EVENT_OBJECT_SHOW || event == EVENT_OBJECT_DESTROY)
            explorerBars.consider(event, w);
        if ((event == EVENT_OBJECT_CREATE || event == EVENT_OBJECT_SHOW || event == EVENT_OBJECT_LOCATIONCHANGE) &&
            explorerBars.contains(w)) {
            if (!explorerBarPosted.exchange(true) && !PostMessageW(controller, EV_EXPLORER_BAR, event, (LPARAM)w))
                explorerBarPosted = false;
            if (event == EVENT_OBJECT_LOCATIONCHANGE) return;
        }
    }
    if (event == EVENT_OBJECT_LOCATIONCHANGE) {
        // Fullscreen video changes geometry without changing foreground. Avoid feeding ordinary animated tiles
        // back into the layout on every frame; remember the borderless candidate so its exit is reported too.
        static HWND candidate = nullptr;
        if (!w || object != OBJID_WINDOW || w != foregroundWindow()) return;
        bool borderless = hasNoCaption(w) || IsZoomed(w);
        bool relevant = borderless || w == candidate;
        candidate = borderless ? w : nullptr;
        if (!relevant) return;
    }
    if (event == EVENT_SYSTEM_FOREGROUND && w) PostMessageW(controller, EV_FOREGROUND, 0, (LPARAM)w);
    if ((event == EVENT_SYSTEM_MINIMIZESTART || event == EVENT_SYSTEM_MINIMIZEEND) && w) {
        PostMessageW(controller, EV_MINIMIZE, event, (LPARAM)w); return;
    }
    if (event == EVENT_SYSTEM_MOVESIZESTART || event == EVENT_SYSTEM_MOVESIZEEND) {
        PostMessageW(controller, EV_DRAG, event, (LPARAM)w);
        return;
    }
    // A window kept hidden for another workspace got hidden (again): ours, or its application closed it to the tray (windows.cpp).
    if (event == EVENT_OBJECT_HIDE && w && object == OBJID_WINDOW && GetPropW(w, L"NotNow.Hidden")) PostMessageW(controller, EV_HIDDEN, 0, (LPARAM)w);
    if (event == EventCloaked && w &&
        (GetPropW(w, L"NotNow.MotionCloak") || GetPropW(w, L"NotNow.WorkspaceCloak") || GetPropW(w, L"NotNow.ParkedCloak")))
        return;
    // Only top-level windows matter to the shell; a title change is batched longer (terminals and players retitle at 10+ Hz).
    if (w && object == OBJID_WINDOW && GetAncestor(w, GA_PARENT) == GetDesktopWindow()) {
        recordRefreshTarget(w);
        bool lazy = event == EVENT_OBJECT_NAMECHANGE;
        auto& posted = lazy ? lazyRefreshPosted : urgentRefreshPosted;
        if (!posted.exchange(true) && !PostMessageW(controller, EV_REFRESH, lazy ? 1 : 0, 1)) posted = false;
    }
}
static DWORD WINAPI eventLoop(void* ready) {
    MSG message;
    PeekMessageW(&message, nullptr, WM_USER, WM_USER, PM_NOREMOVE); // creates the queue before the hooks exist
    // Slot 1 (foreground) always stays: it is what tells the core that a game came and went. The others only matter for the
    // tiling and the panel, which sleep while a game is in front, so they are taken off then (WM_APP + 1 to this thread).
    HWINEVENTHOOK hooks[7] = {};
    auto hook = [&](int slot, bool on) {
        if (!on) {
            if (hooks[slot]) UnhookWinEvent(hooks[slot]);
            hooks[slot] = nullptr;
            return;
        }
        if (hooks[slot]) return;
        switch (slot) {
            case 0: hooks[0] = SetWinEventHook(EVENT_OBJECT_CREATE, EVENT_OBJECT_HIDE, nullptr, changed, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS); break;
            case 1: hooks[1] = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, changed, 0, 0, WINEVENT_OUTOFCONTEXT); break;
            case 2: hooks[2] = SetWinEventHook(EVENT_OBJECT_NAMECHANGE, EVENT_OBJECT_NAMECHANGE, nullptr, changed, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS); break;
            case 3: hooks[3] = SetWinEventHook(EVENT_SYSTEM_MOVESIZESTART, EVENT_SYSTEM_MOVESIZEEND, nullptr, changed, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS); break;
            case 4: hooks[4] = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, nullptr, changed, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS); break;
            case 5: hooks[5] = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, changed, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS); break;
            default: hooks[6] = SetWinEventHook(EventCloaked, EventUncloaked, nullptr, changed, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS); break;
        }
    };
    for (int slot = 0; slot < 7; ++slot) hook(slot, true);
    explorerBars.refresh();
    SetEvent((HANDLE)ready);
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (!message.hwnd && message.message == WM_APP + 1) {
            for (int slot : {0, 2, 3, 4, 5, 6}) hook(slot, message.wParam == 0);
            continue;
        }
        DispatchMessageW(&message);
    }
    explorerBars.count = 0;
    for (int slot = 0; slot < 7; ++slot) hook(slot, false);
    return 0;
}
// The event thread only posts to the controller and never waits for the UI thread, so joining it cannot deadlock.
static void stopEvents() {
    if (!eventThread) return;
    PostThreadMessageW(eventThreadId, WM_QUIT, 0, 0);
    WaitForSingleObject(eventThread, 5000);
    CloseHandle(eventThread);
    eventThread = nullptr;
    eventThreadId = 0;
}
static void startEvents() {
    auto ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ready) return;
    eventThread = CreateThread(nullptr, 0, eventLoop, ready, 0, &eventThreadId);
    if (eventThread) WaitForSingleObject(ready, 5000);
    else trace(L"WinEvent thread could not be created");
    CloseHandle(ready);
}
// A fullscreen game or video is in front (only with one monitor: with several, the panel of another monitor stays alive). The modules
// get EV_GAME and give back what they can (GPU device, timers, polls); EV_REFRESH is held back; the heavy WinEvent hooks come off.
// Leaving restores everything and asks for one full refresh. Never touches a window of the game.
static void setGame(bool on) {
    if (on == gameMode) return;
    if (on) {
        for (auto& x : modules)
            if (x.event) x.event(EV_REFRESH, 0, 0); // the panel hides, as it always did, before it is told to sleep
        gameMode = true;
        SetPropW(controller, GameProperty, (HANDLE)1);
        trace(L"game in front: background work suspended");
    } else {
        gameMode = false;
        RemovePropW(controller, GameProperty);
        trace(L"game left the front: background work resumed");
    }
    SetTimer(controller, 6, on ? 2000 : 1000, nullptr); // a late fullscreen is caught within a second, the end of a game within two
    if (eventThreadId) PostThreadMessageW(eventThreadId, WM_APP + 1, on ? 1 : 0, 0);
    for (auto& x : modules)
        if (x.event) x.event(EV_GAME, on ? 1 : 0, 0);
    if (!on) {
        SetTimer(controller, 4, 300, nullptr); // look at the wallpaper again (timer 5 does not run meanwhile)
        refreshMissed = false;
        PostMessageW(controller, EV_REFRESH, 0, 0);
    }
}
// A fullscreen game restored from minimized one panel band away (fullscreen_shift.hpp) goes back over its monitor; the game
// watch looks again once the asynchronous move is done (timer 8). Only the position changes, nothing is sent to the game.
// The same window is moved at most once in 2 s, so an application that insists on the work area cannot make a loop.
static bool reseatShiftedFullscreen(HWND w) {
    static HWND lastWindow = nullptr, cleanWindow = nullptr;
    static ULONGLONG lastAt = 0, cleanAt = 0;
    static RECT cleanOuter{};
    if (!w || !IsWindowVisible(w) || IsIconic(w) || IsZoomed(w) || GetPropW(w, L"NotNow.FullTile")) return false;
    RECT outer{};
    if (!GetWindowRect(w, &outer)) return false;
    auto now = GetTickCount64();
    if (w == cleanWindow && EqualRect(&outer, &cleanOuter) && now - cleanAt < 5000) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId() || shellSurfaceProcess(pid)) return false;
    workarea::Monitor monitor;
    if (!workarea::info(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), monitor)) return false;
    RECT frame{};
    if (FAILED(DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame)))) frame = outer;
    int dx = 0, dy = 0;
    if (!fullshift::offset(frame, monitor.bounds, monitor.work, dx, dy)) {
        cleanWindow = w;
        cleanOuter = outer;
        cleanAt = now;
        return false;
    }
    if (w == lastWindow && now - lastAt < 2000) return false;
    cleanWindow = nullptr;
    lastWindow = w;
    lastAt = now;
    wchar_t cls[64]{};
    GetClassNameW(w, cls, 64);
    trace(L"fullscreen window restored one panel band away, moved back over the monitor: " + std::wstring(cls) + L" by " +
          std::to_wstring(dx) + L"," + std::to_wstring(dy));
    SetWindowPos(w, nullptr, outer.left + dx, outer.top + dy, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
    return true;
}
static void watchGame() {
    static HWND previousCover = nullptr;
    auto front = foregroundWindow();
    auto frontMonitor = front ? MonitorFromWindow(front, MONITOR_DEFAULTTONULL) : nullptr;
    auto covered = front && frontMonitor ? coveringWindow(front, frontMonitor) : nullptr;
    if (covered != previousCover) {
        previousCover = covered;
        PostMessageW(controller, EV_REFRESH, 0, 0);
    }
    if (!sessionEnding && reseatShiftedFullscreen(front)) SetTimer(controller, 8, 150, nullptr);
    DWORD frontPid = 0;
    if (covered) GetWindowThreadProcessId(covered, &frontPid);
    bool gameCovered = covered && !keepHooksProcess(frontPid);
    if (GetSystemMetrics(SM_CMONITORS) == 1) {
        if (gameMonitor) {
            gameMonitor = nullptr;
            RemovePropW(controller, GameMonitorProperty);
            for (auto& x : modules)
                if (x.event) x.event(EV_GAME, 0, 0);
        }
        bool game = !sessionEnding && gameCovered;
        if (game != gameMode) setGame(game);
        return;
    }
    if (gameMode) setGame(false);
    HMONITOR gm = !sessionEnding && gameCovered ? frontMonitor : nullptr;
    if (gm != gameMonitor) {
        gameMonitor = gm;
        if (gm) SetPropW(controller, GameMonitorProperty, (HANDLE)gm);
        else RemovePropW(controller, GameMonitorProperty);
        SetTimer(controller, 6, gm ? 2000 : 1000, nullptr);
        for (auto& x : modules)
            if (x.event) x.event(EV_GAME, gm ? 1 : 0, (LPARAM)gm);
        if (!gm) PostMessageW(controller, EV_REFRESH, 0, 0);
    }
}
