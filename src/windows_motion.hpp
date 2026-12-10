#pragma once
// Part of windows.cpp: tiling motion, workspace switch fade and refresh
#include "window_ghost.hpp"
// ---- Tiling motion --------------------------------------------------------------------------------------------------
// Windows glide to their new tile in 120..180 ms instead of jumping (rules and curve: motion.hpp). The picture of the window
// moves (window_ghost.hpp); the window itself is placed once, on the final rectangle. If that picture cannot be taken, each
// frame places the real window instead. A window that is being dragged or has the pressed mouse under it is never animated.
// `[windows] motion=off`, the Windows "Show animations" switch and `motionLimit=N` (windows gliding at once; more jump) turn it off or bound it.
static void ipcObserveWindows();
static motion::TileMotion tileGlide;
static motion::TileCost tileCost, tileLastRun; // the run in progress and the one that ended last
static int tileFramesTotal = 0, tileRunsTotal = 0; // since start, published for the tests
static bool tileGhostRun = false;
static bool tileMotionOn = true;
static bool tileOverlaysHidden = false; // the active-window frame waits while windows glide, then fades in on the settled window
static int tileMotionLimit = motion::DefaultLimit;
static motion::TileStyle tileStyle = motion::TileStyle::Smooth; // [windows] motionStyle=smooth|spring|snap
static bool tileGrowOn = true;       // [windows] appearMotion=grow|none: a new window grows out of its tile
static bool switchSlideOn = false;   // [windows] switchMotion=fade|slide: the old workspace slides away while it fades
static const ULONGLONG shellStartedAt = GetTickCount64();
constexpr int GrowFromPercent = 60;  // a new window starts at this part of its tile, centred
static vsync::Pump tilePump;
static vsync::Pump resizePump; // paces the live resize by the display's vblank (a plain 16 ms timer drifts against the refresh)
static void resizeTicksStart(HWND target) {
    if (resizePump.start(sink, WM_TIMER, ResizeTimer)) {
        resizePump.follow(MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST));
        resizePump.enable(true);
    } else SetTimer(sink, ResizeTimer, 16, nullptr);
}
static void resizeTicksStop() {
    resizePump.enable(false);
    KillTimer(sink, ResizeTimer);
}
constexpr UINT_PTR TileTimer = 4;
static double tileNowMs() {
    static LARGE_INTEGER frequency{};
    if (!frequency.QuadPart) QueryPerformanceFrequency(&frequency);
    LARGE_INTEGER counter;
    QueryPerformanceCounter(&counter);
    return counter.QuadPart * 1000.0 / frequency.QuadPart;
}
static motion::Edges edgesOf(const RECT& r) { return {r.left, r.top, r.right, r.bottom}; }
static void publishTileMotion() {
    if (!host.window) return;
    SetPropW(host.window, L"NotNow.TileGliding", (HANDLE)(UINT_PTR)tileGlide.count());
    SetPropW(host.window, L"NotNow.TileFrames", (HANDLE)(UINT_PTR)tileFramesTotal);
    SetPropW(host.window, L"NotNow.TileRuns", (HANDLE)(UINT_PTR)tileRunsTotal);
}
static bool tileInputBusy(HWND w) {
    if (w == dragging) return true;
    if (!((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON)) & 0x8000)) return false;
    POINT p;
    HWND under = GetCursorPos(&p) ? GetAncestor(WindowFromPoint(p), GA_ROOT) : nullptr;
    return under == w; // the pointer is pressed on this window: it may be being resized from its edge
}
// The active-window frame is shown only once the foreground window has actually reached the rectangle we asked for.
// Showing it in the same breath as an asynchronous move leaves it on the place the window opened in.
struct FrameGate {
    bool on = false;
    HWND window = nullptr;
    RECT want{};
    ULONGLONG since = 0;
};
static FrameGate frameGate;
static bool frameNear(const RECT& a, const RECT& b) {
    auto close = [](LONG p, LONG q) { return p - q <= 2 && q - p <= 2; };
    return close(a.left, b.left) && close(a.top, b.top) && close(a.right, b.right) && close(a.bottom, b.bottom);
}
static void watchFrame(HWND w, const RECT& want) {
    HWND front = GetForegroundWindow();
    if (!front) return;
    HWND root = GetAncestor(front, GA_ROOT);
    if (w != front && w != root) return;
    frameGate = {true, w, want, GetTickCount64()};
}
static bool frameSettled() {
    if (!frameGate.on) return true;
    RECT now{};
    bool arrived = IsWindow(frameGate.window) && GetWindowRect(frameGate.window, &now) && frameNear(now, frameGate.want);
    if (!arrived && GetTickCount64() - frameGate.since <= 300) return false;
    if (arrived)
        if (auto client = find(frameGate.window)) client->motionPending = false;
    frameGate.on = false;
    return true;
}
static bool frameHeld() {
    return tileOverlaysHidden || !tileGlide.empty() || winghost::busy() || frameGate.on || dragging != nullptr || liveResizeSession;
}
static void publishTilingFrame() {
    if (!host.window) return;
    HWND front = GetForegroundWindow();
    auto monitor = front ? MonitorFromWindow(front, MONITOR_DEFAULTTONULL) : nullptr;
    bool covered = monitor && (coveringForeground(monitor) || coveringWindow(front, monitor));
    bool show = tiling && !covered && !frameHeld();
    PostMessageW(host.window, EV_TILING_FRAME, show ? 1 : 0, (LPARAM)front);
}
static void ensureTileClock(HWND w) {
    if (!sink) return;
    if (tilePump.start(sink, WM_TIMER, TileTimer)) {
        tilePump.follow(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST));
        tilePump.enable(true);
    } else SetTimer(sink, TileTimer, 15, nullptr);
}
// Moves `w` to `expected` (outer rectangle). Returns false only when SetWindowPos itself failed.
// `fresh`: the first placement of a window that opened while the shell runs; with [windows] appearMotion=grow it grows out of
// the middle of its tile instead of sliding in from wherever the application put it.
static COLORREF liveNeighborPlate() {
    return tilePlateColor ? tilePlateColor : GetSysColor(COLOR_WINDOW);
}
static bool placeTile(HWND w, const RECT& expected, bool fresh = false) {
    if (liveUseNeighborGhosts && liveResizing && w != dragging && !IsZoomed(w)) {
        RECT now{};
        if (winghost::visual(w, now) || GetWindowRect(w, &now)) {
            if (winghost::shown(w)) {
                winghost::move(w, expected);
                return true;
            }
            if (winghost::attachPlate(w, now, liveNeighborPlate())) {
                liveNeighborsGhost = true;
                winghost::move(w, expected);
                return true;
            }
        }
    }
    RECT actualNow{};
    bool hasActual = GetWindowRect(w, &actualNow) != FALSE;
    RECT now{};
    bool hadGhost = winghost::visual(w, now);
    if (!hadGhost) now = hasActual ? actualNow : RECT{}; // a picture already on its way continues from where it is shown
    auto target = edgesOf(expected);
    if (tileGlide.headingTo((uintptr_t)w, target)) return true; // already on its way
    bool grown = false;
    if (fresh && tileGrowOn && GetTickCount64() - shellStartedAt > 4000) { // not for the windows that were open before the shell started
        int dx = (expected.right - expected.left) * (100 - GrowFromPercent) / 200, dy = (expected.bottom - expected.top) * (100 - GrowFromPercent) / 200;
        now = RECT{expected.left + dx, expected.top + dy, expected.right - dx, expected.bottom - dy};
        grown = true;
    }
    int curW = hasActual ? actualNow.right - actualNow.left : now.right - now.left;
    int curH = hasActual ? actualNow.bottom - actualNow.top : now.bottom - now.top;
    int expW = expected.right - expected.left, expH = expected.bottom - expected.top;
    // A DWM thumbnail stretches the old window bitmap across the new size; use a theme plate whenever dimensions differ
    // (or when a glide is redirected), keeping live thumbnails only for pure same-size glides.
    bool usePlate = grown || std::abs(curW - expW) > 8 || std::abs(curH - expH) > 8 || (GetPropW(w, winghost::Mark) != nullptr);
    motion::TilePolicy policy;
    policy.style = tileStyle;
    policy.enabled = tileMotionOn && !liveResizing && !motion::reducedMotion() && !tileInputBusy(w) && !IsHungAppWindow(w) && IsWindowVisible(w) && !IsZoomed(w);
    policy.limit = tileMotionLimit;
    if (tileGlide.begin((uintptr_t)w, edgesOf(now), target, tileNowMs(), policy)) {
        if (auto client = find(w)) { client->motionSkips = 0; client->motionSizeFirst = false; }
        bool picture = usePlate ? winghost::attachPlate(w, now, liveNeighborPlate()) : winghost::attach(w, now);
        if (grown && !picture) {
            // No picture: put the real window at the start of the growth now, otherwise it shows at the application's
            // own place for one more frame and then jumps.
            if (SetWindowPos(w, nullptr, now.left, now.top, now.right - now.left, now.bottom - now.top,
                             SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS | SWP_DEFERERASE))
                if (auto client = find(w)) { client->motionQueued = now; client->motionPending = true; }
        }
        ensureTileClock(w);
        if (!tileOverlaysHidden && host.window) {
            tileOverlaysHidden = true;
            PostMessageW(host.window, EV_TILING_FRAME, 0, 0);
        }
        publishTileMotion();
        return true;
    }
    // A plate stays up until the real window has reached `expected`, so the old contents do not flash on release.
    if (winghost::shown(w)) {
        winghost::finish(w, expected);
        if (auto client = find(w)) client->motionPending = false;
        watchFrame(w, expected);
        ensureTileClock(w);
        return true;
    }
    winghost::drop(w);
    // A direct placement replaces the old glide's queued geometry (limit/off/tiny move). Otherwise that stale
    // rectangle could suppress every intermediate frame when animation is enabled again.
    if (auto client = find(w)) client->motionPending = false;
    watchFrame(w, expected);
    ensureTileClock(w);
    return SetWindowPos(w, nullptr, expected.left, expected.top, expected.right - expected.left, expected.bottom - expected.top,
                        SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS) != FALSE;
}
// One frame of every glide (asynchronous SetWindowPos per window, see below).
static void tileMotionTick() {
    if ((!tileMotionOn || motion::reducedMotion()) && !liveResizeSession)
        if (winghost::busy()) winghost::dropIdle(); // a glide that is no longer allowed must not leave the real window hidden
    double begun = tileNowMs();
    auto front = applicationFront.observe(foregroundWindow());
    auto coveredMonitor = front ? MonitorFromWindow(front,MONITOR_DEFAULTTONULL) : nullptr;
    if (coveredMonitor && !coveringWindow(front,coveredMonitor)) coveredMonitor = nullptr;
    auto frames = tileGlide.sample(begun);
    frames.erase(std::remove_if(frames.begin(), frames.end(), [&](const motion::TileFrame& f) {
                     HWND w = (HWND)f.id;
                     // A window that became floating, pinned, hidden or left this workspace while gliding is not ours to move any more.
                     auto client = IsWindow(w) ? find(w) : nullptr;
                     bool gone = !client || client->floating || client->smartFloating || client->pinned || client->hidden || client->space != current ||
                                 !IsWindowVisible(w) || IsIconic(w) || IsZoomed(w) ||
                                 (coveredMonitor && MonitorFromWindow(w,MONITOR_DEFAULTTONULL)==coveredMonitor) ||
                                 tileInputBusy(w) || motion::reducedMotion() || !tileMotionOn;
                     if (gone) {
                         tileGlide.cancel(f.id);
                         winghost::drop(w);
                         if (client) client->motionPending = false;
                     }
                     return gone;
                 }), frames.end());
    int moved = 0, pictured = 0;
    // A picture of the window moves every frame. The real window is placed once, at the end. Without a picture, every frame
    // is an asynchronous SetWindowPos: the request is queued to the window's own thread, so a window that answers a ping and
    // then stalls in WM_WINDOWPOSCHANGING (or a browser that relayouts on every resize) can never block this UI thread.
    // DeferWindowPos could not be used: it refuses SWP_ASYNCWINDOWPOS and EndDeferWindowPos waits for every thread.
    // A window that is already hung is skipped for the frame (IsHungAppWindow does not wait); the last frame of a glide is the
    // exact target, so the final placement is unchanged.
    for (const auto& f : frames) {
        HWND w = (HWND)f.id;
        if (winghost::shown(w)) {
            tileGhostRun = true;
            RECT at{f.at.left, f.at.top, f.at.right, f.at.bottom};
            if (!f.done) {
                winghost::move(w, at);
                ++pictured;
                continue;
            }
            RECT to{f.to.left, f.to.top, f.to.right, f.to.bottom};
            winghost::finish(w, to);
            watchFrame(w, to);
            if (auto client = find(w)) { client->motionQueued = to; client->motionPending = true; }
            ++moved;
            continue;
        }
        if (IsHungAppWindow(w) && !f.done) continue;
        auto client = find(w);
        RECT actual{}, target{f.at.left,f.at.top,f.at.right,f.at.bottom};
        if (client && client->motionPending) {
            if (GetWindowRect(w,&actual) && EqualRect(&actual,&client->motionQueued)) client->motionPending = false;
            // A slow resize must not accumulate dozens of obsolete rectangles at a high refresh rate.
            // The exact final target is always queued, even while an intermediate move is still pending.
            if (client->motionPending && !f.done) {
                // Two skipped ticks in a row: the window (or the machine) cannot lay out a new size every frame. Resizing it
                // once and only moving it from now on keeps the glide even; a window that keeps up still morphs.
                if (++client->motionSkips >= 2) client->motionSizeFirst = true;
                continue;
            }
        }
        if (client) client->motionSkips = 0;
        if (client && client->motionSizeFirst && !f.done) {
            target.right = target.left + (f.to.right - f.to.left);
            target.bottom = target.top + (f.to.bottom - f.to.top);
        }
        if (SetWindowPos(w, nullptr, target.left, target.top, target.right - target.left, target.bottom - target.top,
                         SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS | SWP_DEFERERASE)) {
            if (client) { client->motionQueued = target; client->motionPending = true; }
            ++moved;
            if (f.done) watchFrame(w, RECT{f.to.left, f.to.top, f.to.right, f.to.bottom});
        }
    }
    winghost::settle();
    double spent = tileNowMs() - begun;
    if (moved || pictured) {
        tileCost.add(spent, moved);
        ++tileFramesTotal;
    }
    bool moving = !tileGlide.empty() || winghost::busy() || !frameSettled();
    if (!moving) {
        tilePump.enable(false);
        KillTimer(sink, TileTimer);
        if (tileOverlaysHidden && host.window) { // overlays that follow windows are placed again on the settled layout
            tileOverlaysHidden = false;
            publishTilingFrame();
            if (groupTiling) PostMessageW(host.window, EV_GROUPS, 0, 0);
        } else if (host.window) publishTilingFrame();
        if (tileCost.frames) {
            ++tileRunsTotal;
            tileLastRun = tileCost;
            wchar_t line[240];
            swprintf(line, 240, L"tile motion: %d frames, %d window moves, %.2f ms per frame (worst %.2f ms)%s", tileCost.frames, tileCost.moves,
                     tileCost.averageMs(), tileCost.worstMs, tileGhostRun ? L" ghost" : L"");
            startupLog(host, line);
            tileGhostRun = false;
            tileCost.frames = tileCost.moves = 0;
            tileCost.totalMs = tileCost.worstMs = 0;
        }
    }
    publishTileMotion();
}
#include "smart_tiling.hpp"
static void refresh(HWND hintWindow = nullptr);
#include "ribbon_tiling.hpp"
#include "group_tiling.hpp"
static BOOL CALLBACK tileMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM) {
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(monitor, &mi);
    if (dragging && !liveResizing && (monitor == dragMonitor || MonitorFromWindow(dragging, MONITOR_DEFAULTTONEAREST) == monitor)) return TRUE;
    // Leave the monitor alone while a fullscreen game or video is in front.
    if (coveringForeground(monitor) || monitor == gameMonitorOnHost()) return TRUE;
    std::vector<Client*> group;
    for (auto& c : clients)
        if (c.smartFloating && c.deferReason == 2 && !smartTiling && !ribbonTiling && !groupTiling && !IsZoomed(c.w)) {
            c.smartFloating = false; // a classic-layout window that gave up restoring comes back once it is restorable
            c.deferReason = 0;
            c.positionAttempts = 0;
        }
    for (auto& c : clients)
        if (c.space == current && !c.floating && !c.smartFloating && !c.hidden && !IsIconic(c.w) && (c.w != dragging || liveResizing) &&
            IsWindowVisible(c.w) && monitorFor(c) == monitor) {
            // Fullscreen windows retain their geometry and suspend tiling on their monitor.
            RECT r;
            GetWindowRect(c.w, &r);
            if (r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top && r.right >= mi.rcMonitor.right &&
                r.bottom >= mi.rcMonitor.bottom && hasNoCaption(c.w))
                return TRUE;
            c.lastTiledMonitor = monitor;
            group.push_back(&c);
        }
    if (smartTiling) {
        if (liveResizing) smart::arrangeLive(monitor);
        else smart::arrange(monitor);
        return TRUE;
    }
    if (ribbonTiling) {
        if (liveResizing) ribbon::arrangeLive(monitor);
        else ribbon::arrange(monitor);
        return TRUE;
    }
    if (groupTiling) {
        if (liveResizing) grouped::apply(grouped::stateFor(monitor), monitor);
        else grouped::arrange(monitor);
        return TRUE;
    }
    UINT dpi = monitorDpi(monitor);
    auto r = workArea(monitor, dpi);
    layout::Rect area{r.left, r.top, r.right - r.left, r.bottom - r.top};
    int scaledGap = MulDiv(gap, dpi, 96);
    auto& cs = classicStateFor(monitor);
    auto inner = layout::tile(area, 1, scaledGap, cs.ratio).front();
    std::vector<layout::Size> minimums;
    group.erase(std::remove_if(group.begin(), group.end(), [&](auto client) {
                    auto minimum = minimumSize(*client, dpi);
                    if (minimum.w <= inner.w && minimum.h <= inner.h) {
                        minimums.push_back(minimum);
                        return false;
                    }
                    RECT bounds{};
                    GetWindowRect(client->w, &bounds);
                    if (bounds.left != inner.x || bounds.top != inner.y)
                        SetWindowPos(client->w, nullptr, inner.x, inner.y, 0, 0,
                                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
                    client->overlapping = true;
                    return true;
                }), group.end());
    cs.shownMode = layout::modeForCount(cs.mode, layoutRules, (int)group.size());
    shownMode = cs.shownMode;
    auto rects = layout::constrained(area, scaledGap, cs.ratio, cs.shownMode, minimums, &cs.gridColumns, &cs.gridRows, cs.masterShare);
    for (size_t i = 0; i < group.size(); ++i) {
        group[i]->overlapping = rects.size() > 1 && rects[0].x == rects[1].x && rects[0].y == rects[1].y;
        auto w = group[i]->w;
        auto a = rects[i];
        if (liveResizing && w == dragging) continue; // the user holds this one
        if (keepUserMaximized(*group[i], RECT{a.x,a.y,a.x+a.w,a.y+a.h})) continue;
        if (IsZoomed(w)) {
            // Same bounded retry as smart::position(): three restores, 250 ms apart, then the window floats. Posting
            // EV_REFRESH here instead spins the UI thread for as long as the window ignores SW_RESTORE.
            auto now = GetTickCount64();
            if (!group[i]->positionedAt || now - group[i]->positionedAt >= 250) {
                if (++group[i]->positionAttempts > 3) {
                    group[i]->smartFloating = true;
                    group[i]->deferReason = 2;
                    group[i]->positionedAt = 0;
                    startupLog(host, L"Tiling: window ignored restore; it stays floating.");
                    SetTimer(sink, 2, 16, nullptr);
                    continue;
                }
                group[i]->positionedAt = now;
                ShowWindowAsync(w, SW_RESTORE);
            }
            SetTimer(sink, 2, 100, nullptr);
            continue;
        }
        group[i]->positionAttempts = 0;
        group[i]->positionedAt = 0;
        bool fresh = !group[i]->placed;
        group[i]->placed = true;
        group[i]->zoomFitted = false;
        group[i]->nativeMaximized = false;
        RECT outer{};
        GetWindowRect(w, &outer);
        auto target=visibleTarget(*group[i],outer,RECT{a.x,a.y,a.x+a.w,a.y+a.h});
        int x=target.left,y=target.top,width=target.right-target.left,height=target.bottom-target.top;
        if (outer.left == x && outer.top == y && outer.right - outer.left == width &&
            outer.bottom - outer.top == height)
            continue;
        {
            // It was asked for exactly this place before and stayed where it is now, within two pixels: settled.
            RECT want{x, y, x + width, y + height};
            auto near2 = [](LONG a, LONG b) { return a - b <= 2 && b - a <= 2; };
            if (EqualRect(&group[i]->refusedTarget, &want) && EqualRect(&group[i]->refusedOuter, &outer) && near2(outer.left, want.left) &&
                near2(outer.top, want.top) && near2(outer.right, want.right) && near2(outer.bottom, want.bottom))
                continue;
            group[i]->refusedTarget = want;
            group[i]->refusedOuter = outer;
        }
        if (!liveResizing) {
            wchar_t detail[160];
            swprintf(detail, 160, L"win tile have=%ld,%ld,%ldx%ld want=%d,%d,%dx%d zoomed=%d", outer.left, outer.top, outer.right - outer.left,
                     outer.bottom - outer.top, x, y, width, height, (int)IsZoomed(w));
            trace(detail, w);
        }
        placeTile(w, RECT{x, y, x + width, y + height}, fresh);
    }
    return TRUE;
}
// ---- Workspace switch fade ----
// The windows of the workspace being left must not vanish in the first frame. They belong to other processes, so nothing is
// done to them (no layered alpha on a foreign window, no synchronous call across processes): before they are hidden their pixels
// are copied from the screen into a click-through layered window of our own that sits where they were and fades out over
// motion::Fast, uncovering the new workspace. `[windows] motion=off` and "Show animations" off skip it (instant, as before).
constexpr UINT_PTR SwitchFadeTimer = 13;
static HWND switchFadeWindow = nullptr;
static HDC switchFadeDc = nullptr;
static HBITMAP switchFadeBitmap = nullptr;
static HGDIOBJ switchFadeOld = nullptr;
static POINT switchFadeAt{};
static SIZE switchFadeSize{};
static ULONGLONG switchFadeStart = 0;
static void switchFadeEnd() {
    KillTimer(sink, SwitchFadeTimer);
    if (switchFadeWindow) ShowWindow(switchFadeWindow, SW_HIDE);
    if (switchFadeDc) {
        if (switchFadeOld) SelectObject(switchFadeDc, switchFadeOld);
        DeleteDC(switchFadeDc);
    }
    if (switchFadeBitmap) DeleteObject(switchFadeBitmap);
    switchFadeDc = nullptr;
    switchFadeBitmap = nullptr;
    switchFadeOld = nullptr;
}
static int switchFadeShift = 0; // [windows] switchMotion=slide: how far the old windows travel (negative = to the left) while they fade
static void switchFadeDraw(BYTE alpha, int dx = 0) {
    POINT origin{0, 0};
    POINT at{switchFadeAt.x + dx, switchFadeAt.y};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, alpha, AC_SRC_ALPHA};
    UpdateLayeredWindow(switchFadeWindow, nullptr, &at, &switchFadeSize, switchFadeDc, &origin, 0, &blend, ULW_ALPHA);
}
// `direction`: -1 the new workspace lies to the right (the old windows leave to the left), 1 the other way, 0 none.
static void switchFadeBegin(const std::vector<RECT>& rects, int direction = 0) {
    if (rects.empty() || !tileMotionOn || motion::reducedMotion()) return;
    bool busy = switchFadeDc != nullptr;
    switchFadeEnd(); // a switch inside the previous fade: that one ends at once, this one is not animated
    if (busy) return;
    RECT virtualScreen{GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN), 0, 0};
    virtualScreen.right = virtualScreen.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
    virtualScreen.bottom = virtualScreen.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    std::vector<RECT> parts;
    RECT bounds{};
    for (auto r : rects) {
        RECT clipped;
        if (!IntersectRect(&clipped, &r, &virtualScreen) || clipped.right - clipped.left < 8 || clipped.bottom - clipped.top < 8) continue;
        parts.push_back(clipped);
        UnionRect(&bounds, &bounds, &clipped);
    }
    if (parts.empty()) return;
    int width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
    uint32_t* pixels = nullptr;
    HDC screenDc = GetDC(nullptr);
    switchFadeDc = CreateCompatibleDC(screenDc);
    switchFadeBitmap = CreateDIBSection(screenDc, &info, DIB_RGB_COLORS, (void**)&pixels, nullptr, 0);
    if (!switchFadeDc || !switchFadeBitmap || !pixels) {
        ReleaseDC(nullptr, screenDc);
        switchFadeEnd();
        return;
    }
    switchFadeOld = SelectObject(switchFadeDc, switchFadeBitmap);
    for (auto& part : parts) { // only the window rectangles are copied; the rest of the layer stays transparent
        BitBlt(switchFadeDc, part.left - bounds.left, part.top - bounds.top, part.right - part.left, part.bottom - part.top, screenDc, part.left, part.top,
               SRCCOPY | CAPTUREBLT);
        for (int y = part.top - bounds.top; y < part.bottom - bounds.top; ++y)
            for (int x = part.left - bounds.left; x < part.right - bounds.left; ++x) pixels[(size_t)y * width + x] |= 0xFF000000u;
    }
    ReleaseDC(nullptr, screenDc);
    if (!switchFadeWindow) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"NotNow.SwitchFade";
        RegisterClassW(&wc);
        switchFadeWindow = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT, wc.lpszClassName, L"",
                                           WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, wc.hInstance, nullptr);
    }
    if (!switchFadeWindow) {
        switchFadeEnd();
        return;
    }
    switchFadeAt = POINT{bounds.left, bounds.top};
    switchFadeSize = SIZE{width, height};
    switchFadeShift = switchSlideOn ? direction * std::max(24, width / 10) : 0;
    switchFadeDraw(255);
    ShowWindow(switchFadeWindow, SW_SHOWNOACTIVATE);
    SetWindowPos(switchFadeWindow, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE); // own window: not a cross-process call
    switchFadeStart = GetTickCount64();
    SetTimer(sink, SwitchFadeTimer, 15, nullptr);
}
static void switchFadeTick() {
    if (!switchFadeWindow || !switchFadeDc) {
        switchFadeEnd();
        return;
    }
    // Sliding takes a little longer than the plain fade: the travel needs to be seen.
    float t = (float)(GetTickCount64() - switchFadeStart) / (motion::Fast * 1000.f * (switchFadeShift ? 1.6f : 1.f));
    if (t >= 1.f) {
        switchFadeEnd();
        return;
    }
    switchFadeDraw((BYTE)std::lround(255.f * (1.f - motion::ease(t))), (int)std::lround(switchFadeShift * motion::ease(t)));
}
static void followForeground(HWND window, HWND foreground);
static void recheckYoungClientRules(HWND hintWindow, HMONITOR& onlyMonitor) {
    auto now = GetTickCount64();
    for (size_t i = 0; i < clients.size(); ++i) {
        auto& c = clients[i];
        if (c.scratchpad || c.pinned || c.userToggledFloat || !c.adoptedAt || now - c.adoptedAt > 3000) continue;
        if (hintWindow && c.w != hintWindow) continue;
        if (!valid(c) || !IsWindowVisible(c.w)) continue;
        auto currentTitle = title(c.w);
        if (currentTitle == c.compatTitle) continue;
        c.compatTitle = currentTitle;
        auto rule = windowRules.empty() ? nullptr : ruleFor(c.w, processName(c.pid));
        if (rule) {
            if (rule->ignore) {
                giveBack(c);
                forget(c.w);
                clients.erase(clients.begin() + (std::ptrdiff_t)i--);
                onlyMonitor = nullptr;
                continue;
            }
            if (c.ruleStamp != ruleStamp(*rule)) {
                applyRule(c, *rule);
                resetPlacement(c);
                onlyMonitor = nullptr;
                continue;
            }
        }
        if (!c.ruleName.empty()) continue;
        auto decision = compatDecisionFor(c.w, GetWindowLongPtrW(c.w, GWL_STYLE));
        if (decision.floating && !c.floating) {
            c.floating = true;
            c.floatSource = decision.whySourceFrame() ? whyhere::SourceFrame : whyhere::SourceClass;
            c.autoCompatFloat = !decision.whySourceFrame();
            resetPlacement(c);
            int origW = c.original.rcNormalPosition.right - c.original.rcNormalPosition.left;
            int origH = c.original.rcNormalPosition.bottom - c.original.rcNormalPosition.top;
            if (c.placed && origW > 40 && origH > 40) {
                auto area = boxOf(workArea(monitorFor(c), monitorDpi(monitorFor(c))));
                scratchpad::Box box{area.x + std::max<int>(0, ((int)area.w - origW) / 2), area.y + std::max<int>(0, ((int)area.h - origH) / 2),
                                    std::min<int>(origW, (int)area.w), std::min<int>(origH, (int)area.h)};
                moveVisible(c.w, box);
            }
            onlyMonitor = nullptr;
        }
    }
}
static void refresh(HWND hintWindow) {
    if (arranging) return;
    arranging = true;
    minimumQueries = 2;
    legacyQueries = 0;
    minimumPending = false;
    HMONITOR onlyMonitor = nullptr;
    if (hintWindow) {
        if (auto hinted = find(hintWindow); hinted && valid(*hinted) && hinted->lastTiledMonitor && hinted->space == current &&
            !hinted->floating && !hinted->smartFloating && !hinted->hidden && !IsIconic(hinted->w) &&
            IsWindowVisible(hinted->w) && MonitorFromWindow(hinted->w, MONITOR_DEFAULTTONULL) == hinted->lastTiledMonitor)
            onlyMonitor = hinted->lastTiledMonitor;
    }
    size_t countBefore = clients.size();
    if (dragging) {
        auto client = find(dragging);
        if (!client || client->generation != dragGeneration) { dragging = nullptr; dragGeneration = 0; }
        else if (GetTickCount64() - dragStartedAt > 2000) {
            // A MOVESIZEEND that never arrives (hung or killed move loop) must not freeze tiling on the monitor.
            bool activeHookDrag = dragHookDriven && mousehook::rightDragging.load(std::memory_order_relaxed) &&
                                  (GetAsyncKeyState(VK_RBUTTON) & 0x8000);
            GUITHREADINFO info{sizeof(info)};
            if (!activeHookDrag &&
                (!GetGUIThreadInfo(GetWindowThreadProcessId(dragging, nullptr), &info) || !(info.flags & GUI_INMOVESIZE))) {
                dragging = nullptr;
                dragGeneration = 0;
            }
        }
    }
    clients.erase(std::remove_if(clients.begin(), clients.end(), [](auto& c) { return !valid(c); }), clients.end());
    monitors.clear();
    EnumDisplayMonitors(nullptr, nullptr, listMonitor, 0);
    auto previousMonitors = monitorRegistry.entries();
    monitorRegistry.refresh(monitors);
    ribbon::cleanup();
    grouped::cleanup();
    classicstate::cleanup(spaces, monitorRegistry);
    smart::upgradedIdentities(previousMonitors);
    classicstate::upgradedIdentities(previousMonitors, monitorRegistry);
    if (smartTiling) smart::externalMoves(previousMonitors);
    // A window pushed out for lack of space is not lost for good: after a display or configuration change it is
    // offered to the layout again (when it still does not fit, defer() puts it back with the new epoch).
    for (auto& client : clients)
        if (client.smartFloating && !client.floating && client.deferReason == 1 && client.deferEpoch != displayEpoch) {
            client.smartFloating = false;
            client.deferReason = 0;
            client.positionAttempts = 0;
            client.positionedAt = 0;
            client.minimumChecked = 0;
        }
    processesFresh = false;
    graceWaiting = false;
    EnumWindows(discover, 0);
    recheckYoungClientRules(hintWindow, onlyMonitor);
    scanStarted = true;
    for (auto it = firstSeen.begin(); it != firstSeen.end();)
        it = IsWindow(it->first) && IsWindowVisible(it->first) && !find(it->first) ? std::next(it) : firstSeen.erase(it);
    if (graceWaiting && tiling) SetTimer(sink, 2, (UINT)(UnfocusedGraceMs / 4 + 1), nullptr);
    processes.clear();
    for (auto& client : clients) assignGeneration(client);
    minimumInitialOnly = (smartTiling || ribbonTiling || groupTiling) && std::any_of(clients.begin(), clients.end(), [](const auto& client) {
        return client.space == current && !client.floating && !client.smartFloating && !client.hidden &&
               !IsIconic(client.w) && IsWindowVisible(client.w) && !smart::fullscreen(client) && !client.minimumChecked;
    });
    if (auto active = find(GetForegroundWindow()))
        if (active->space == current && !active->hidden && !active->pinned && !active->scratchpad) focused[current] = active->w;
    { // the windows about to be hidden for another workspace: their pixels are copied before the first SW_HIDE is posted
        std::vector<RECT> leaving;
        for (auto& c : clients)
            if (!c.scratchpad && !c.pinned && c.space != current && !c.hidden && IsWindowVisible(c.w) && !IsIconic(c.w) && !isGame(c) && !borderlessFullscreen(c.w)) {
                RECT rect;
                if (GetWindowRect(c.w, &rect)) leaving.push_back(rect);
            }
        static int lastWorkspace = -1;
        int direction = lastWorkspace >= 0 && lastWorkspace != current ? (current > lastWorkspace ? -1 : 1) : 0;
        lastWorkspace = current;
        switchFadeBegin(leaving, direction);
    }
    for (auto& c : clients) {
        if (c.scratchpad) {
            if (pads[c.scratchpad - 1].shown) {
                c.space = current;
                if (c.hidden) onlyMonitor = nullptr;
                show(c);
            } else {
                if (!c.hidden) onlyMonitor = nullptr;
                hide(c);
            }
        } else if (c.pinned) {
            c.space = current; // visible on every workspace
            if (c.hidden) onlyMonitor = nullptr;
            show(c);
        } else if (c.space == current) {
            if (c.hidden) onlyMonitor = nullptr;
            show(c);
        } else if (!reclaimed(c)) {
            if (!c.hidden) onlyMonitor = nullptr;
            hide(c);
        }
    }
    if (onlyMonitor && (clients.size() != countBefore || followTarget || minimumInitialOnly ||
                        std::find(monitors.begin(), monitors.end(), onlyMonitor) == monitors.end()))
        onlyMonitor = nullptr;
    ribbon::releaseInactive();
    if (tiling) {
        if (onlyMonitor) tileMonitor(onlyMonitor, nullptr, nullptr, 0);
        else EnumDisplayMonitors(nullptr, nullptr, tileMonitor, 0);
    }
    for (auto& client : clients)
        if (valid(client)) {
            if (client.floating || ((smartTiling || ribbonTiling || groupTiling) && client.smartFloating)) SetPropW(client.w, L"NotNow.Floating", (HANDLE)1);
            else RemovePropW(client.w, L"NotNow.Floating");
            // Other modules read where every window lives through window properties, also the hidden ones.
            if ((UINT_PTR)GetPropW(client.w, L"NotNow.Workspace") != (UINT_PTR)(client.space + 1))
                SetPropW(client.w, L"NotNow.Workspace", (HANDLE)(UINT_PTR)(client.space + 1));
        }
    if (tiling && minimumPending) SetTimer(sink, 2, 16, nullptr);
    WPARAM occupied = 0;
    for (auto& c : clients)
        if (c.space >= 0 && c.space < 32) occupied |= (WPARAM)1 << c.space;
    SetPropW(host.window, L"NotNow.CurrentSpace", (HANDLE)(UINT_PTR)(current + 1));
    PostMessageW(host.window, EV_STATUS, current, tiling ? 1 | (ribbonTiling ? 2 : 0) : 0); // bit 0 tiling, bit 1 ribbon
    mousehook::sync(sink, tiling && ribbonTiling, tiling && mouseDragEnabled, tiling && focusFollowsMouse, modifierFor(host.config, host.shell));
    PostMessageW(host.window, EV_SPACES, occupied, 0);
    // While windows glide, the frame stays hidden: the glide end places it on the settled layout. Showing it here would draw it
    // on the old rectangle (a stale box that trails the moving windows, worst when a new window opens and everything reflows).
    if (!tileOverlaysHidden) publishTilingFrame();
    if (groupTiling || groupsPublished) PostMessageW(host.window,EV_GROUPS,0,0);
    groupsPublished = groupTiling;
    arranging = false;
    paintEffects();
    if (auto target = followTarget) {
        followTarget = nullptr;
        followForeground(target, GetForegroundWindow());
    }
    ipcObserveWindows();
}
#include "smart_tiling_memory.hpp"
