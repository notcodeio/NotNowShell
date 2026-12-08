#pragma once
// Part of panel.cpp: clock anchor, flyout launching and the panel window procedure (mouse, keys, timers)
// The point under (or beside) the clock where the calendar hangs; false when this panel shows no clock.
static bool clockAnchor(Panel* p, POINT& at) {
    if (!p || p->layout.clock.right <= p->layout.clock.left) return false;
    RECT band{};
    GetWindowRect(p->w, &band);
    POINT middle{(p->layout.clock.left + p->layout.clock.right) / 2, (p->layout.clock.top + p->layout.clock.bottom) / 2};
    if (panel::isVertical(edge)) {
        at.x = edge == panel::Edge::Left ? band.right : band.left;
        at.y = band.top + middle.y;
    } else {
        at.x = band.left + middle.x;
        at.y = edge == panel::Edge::Bottom ? band.top : band.bottom;
    }
    return true;
}
// The clock's own rectangle in screen pixels: the calendar grows from here. False when this panel shows no clock.
static bool clockScreen(Panel* p, RECT& screen) {
    if (!p || p->layout.clock.right <= p->layout.clock.left) return false;
    screen = p->layout.clock;
    MapWindowPoints(p->w, nullptr, (POINT*)&screen, 2);
    return screen.right > screen.left && screen.bottom > screen.top;
}
// A fullscreen game on this panel's monitor: the calendar must not open over it. A second press still closes one that is already up.
static bool calendarBlocked(Panel* p) {
    return p && p->monitor && !FindWindowW(L"NotNow.Center", nullptr) && fullscreenForeground(p->monitor);
}
// A flyout process (quick settings, calendar, clipboard) opened from the panel's own menus stands where its element is, as after a click.
static void openFlyoutAt(HWND owner, const wchar_t* exe, const wchar_t* option, FlyoutKind kind) {
    auto panel = owner ? (Panel*)GetWindowLongPtrW(owner, GWLP_USERDATA) : nullptr;
    if (kind == FlyoutClock && option && !wcscmp(option, L"--center") && calendarBlocked(panel)) return;
    auto arguments = std::wstring(option) + L" --config \"" + host.config + L"\"";
    POINT at{};
    if (kind && flyoutAnchor(kind, at)) arguments += L" --anchor " + std::to_wstring(at.x) + L" " + std::to_wstring(at.y);
    RECT origin{};
    if (kind == FlyoutClock && clockScreen(panel, origin))
        arguments += L" --origin " + std::to_wstring(origin.left) + L" " + std::to_wstring(origin.top) + L" " + std::to_wstring(origin.right) + L" " + std::to_wstring(origin.bottom);
    run(owner, exe, arguments.c_str());
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    auto p = (Panel*)GetWindowLongPtrW(w, GWLP_USERDATA);
    if (m == flyoutAnchorMessage()) {
        if (a != FlyoutClock) return 0;
        if (!b) {
            POINT at{};
            return clockAnchor(p, at) ? packAnchor(at) : 0;
        }
        RECT origin{};
        if (!clockScreen(p, origin)) return 0;
        if (b == 1) return packAnchor(POINT{origin.left, origin.top});
        if (b == 2) return packAnchor(POINT{origin.right, origin.bottom});
        return 0;
    }
    if (m == WM_NCCREATE) {
        p = (Panel*)((CREATESTRUCTW*)b)->lpCreateParams;
        SetWindowLongPtrW(w, GWLP_USERDATA, (LONG_PTR)p);
        p->w = w;
    }
    if (!p) return DefWindowProcW(w, m, a, b);
    if (m == appbarMsg && a == ABN_POSCHANGED) {
        place(p);
        return 0;
    }
    switch (m) {
        case WM_KEYDOWN:
            if(editKey(w,a,GetKeyState(VK_CONTROL)<0,GetKeyState(VK_SHIFT)<0))return 0;
            break;
        case WM_CHAR:
            if (editChar((wchar_t)a)) return 0;
            break;
        case WM_GETDLGCODE: return editing ? DLGC_WANTALLKEYS | DLGC_WANTCHARS : 0;
        case WM_MOUSEACTIVATE: return editing ? MA_ACTIVATE : MA_NOACTIVATE;
        case WM_CREATE:
            p->dpi = GetDpiForWindow(w);
            p->theme.init(host.config, p->dpi, 14, true);
            if (editing) SetPropW(w, L"NotNow.PanelEditing", (HANDLE)1);
            SetPropW(w, L"NotNow.PanelIconState", p->iconState.get());
            DragAcceptFiles(w, TRUE); // a file let go on a button opens in that program (WM_DROPFILES)
            SetTimer(w, 1, clockSeconds ? 1000 : 1000 * (60 - (GetTickCount() / 1000) % 60), nullptr);
            SetTimer(w, FocusTimer, 5000, nullptr);
            scheduleWorkArea(p, workarea_sync::Trigger::Startup);
            return 0;
        case WM_DROPFILES: {
            POINT at{};
            DragQueryPoint((HDROP)a, &at);
            std::vector<std::wstring> files;
            UINT count = DragQueryFileW((HDROP)a, 0xFFFFFFFF, nullptr, 0);
            for (UINT k = 0; k < count && k < 32; ++k) {
                wchar_t path[MAX_PATH * 2]{};
                if (DragQueryFileW((HDROP)a, k, path, MAX_PATH * 2)) files.push_back(path);
            }
            DragFinish((HDROP)a);
            for (size_t i = 0; i < p->taskRects.size() && i < p->tasks.size(); ++i)
                if (PtInRect(&p->taskRects[i], at)) {
                    openFilesWith(p, p->tasks[i], files);
                    break;
                }
            return 0;
        }
        case WM_SETTINGCHANGE:
            if (a == SPI_SETWORKAREA && p) scheduleWorkArea(p, workarea_sync::Trigger::SettingChange);
            return 0;
        case WM_MOUSEMOVE: {
            // Tooltip: the title of the window under the pointer (the row of a vertical panel shows only an icon).
            POINT pt{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            int hovered = pressKeyAt(p, pt);
            if (hovered != p->hoverKey) {
                p->hoverKey = hovered;
                p->hoverAmounts[hovered];
                SetTimer(w, 6, 15, nullptr);
            }
            TRACKMOUSEEVENT hoverTrack{sizeof(hoverTrack), TME_LEAVE, w, 0};
            TrackMouseEvent(&hoverTrack);
            if (p->layout.bar.right == 0) p->layout = layoutFor(p);
            if (p->dragWindow) { // an icon is held: past the threshold it follows the pointer by swapping places with its neighbours
                if (!(a & MK_LBUTTON)) {
                    ReleaseCapture();
                    return 0;
                }
                int threshold = MulDiv(5, p->dpi, 96);
                bool vertical = panel::isVertical(edge);
                auto from = std::find(p->tasks.begin(), p->tasks.end(), p->dragWindow);
                if (!p->dragging && (abs(pt.x - p->dragFrom.x) > threshold || abs(pt.y - p->dragFrom.y) > threshold)) {
                    p->dragging = true;
                    p->press.up();
                    p->tip.hideNow();
                    SetTimer(w, 6, 15, nullptr);
                    size_t index = (size_t)(from - p->tasks.begin());
                    if (from != p->tasks.end() && index < p->taskRects.size()) // where the pointer holds the icon
                        p->dragGrab = (vertical ? p->dragFrom.y - p->taskRects[index].top : p->dragFrom.x - p->taskRects[index].left);
                    p->taskShift.erase(p->dragWindow); // it follows the pointer from now on
                }
                p->dragAt = vertical ? pt.y : pt.x;
                // The carried icon is drawn by the vblank frames (timer 6 starts them), which read the pointer themselves: one paint
                // per refresh of the monitor whatever its rate, not one per mouse report (owner, 18.11.2026: not smooth at high Hz).
                if (p->dragging) SetTimer(w, 6, 15, nullptr);
                if (p->dragging && from != p->tasks.end() && !p->taskRects.empty() && !explorerButton(p, p->dragWindow)) {
                    // The slot is chosen by the middle of the carried icon, not by the pointer: it swaps when it covers half its neighbour.
                    size_t index = (size_t)(from - p->tasks.begin());
                    const RECT& own = p->taskRects[std::min(index, p->taskRects.size() - 1)];
                    long half = vertical ? (own.bottom - own.top) / 2 : (own.right - own.left) / 2;
                    long at = (vertical ? own.top : own.left) + (long)heldTaskSlide(p) + half;
                    size_t best = 0;
                    long bestDistance = LONG_MAX;
                    for (size_t i = 0; i < p->taskRects.size() && i < p->tasks.size(); ++i) {
                        const RECT& r = p->taskRects[i];
                        long distance = labs(at - (vertical ? (r.top + r.bottom) / 2 : (r.left + r.right) / 2));
                        if (distance < bestDistance) {
                            bestDistance = distance;
                            best = i;
                        }
                    }
                    if (best != index) {
                        rememberGesture(p);
                        p->tasks.erase(from);
                        p->tasks.insert(p->tasks.begin() + best, p->dragWindow);
                        p->order = p->tasks;
                        p->customOrder = true;
                        updatePanelLayout(p);
                        p->taskShift.erase(p->dragWindow); // the neighbours glide aside; the carried one stays under the pointer
                        InvalidateRect(w, nullptr, FALSE);
                    }
                }
                return 0;
            }
            if (p->dragChip >= 0) { // edit mode: a tray widget chip is held
                if (!(a & MK_LBUTTON)) {
                    ReleaseCapture();
                    return 0;
                }
                // Carried past the ends of the tray: the widget leaves the tray and becomes a part of its own (11.11.2026).
                const RECT& tray = p->layout.block[(int)panel::Block::Tray];
                long slack = MulDiv(12, p->dpi, 96);
                bool out = panel::isVertical(edge) ? pt.y < tray.top - slack || pt.y > tray.bottom + slack
                                                   : pt.x < tray.left - slack || pt.x > tray.right + slack;
                if (out) {
                    detachChip(p, pt);
                    return 0;
                }
                dragChipTo(p, pt);
                return 0;
            }
            if (p->dragBlock >= 0) { // edit mode: a whole part of the bar is held
                if (!(a & MK_LBUTTON)) {
                    ReleaseCapture();
                    return 0;
                }
                int threshold = MulDiv(5, p->dpi, 96);
                bool moved = abs(pt.x - p->dragFrom.x) > threshold || abs(pt.y - p->dragFrom.y) > threshold;
                if (p->logoContentPress && p->dragBlock == (int)panel::Block::Logo) { // the picture or the word of the logo: slide them inside the field
                    if (moved || p->logoMoved) {
                        int pos = (int)std::clamp(std::lround(100.0 * (pt.x - p->logoGrab) / std::max(1.f, p->logoSpan)), 0L, 100L);
                        if (pos != logoPos) {
                            rememberGesture(p);
                            logoPos = pos;
                            repaintAll();
                        }
                        p->logoMoved = true;
                    }
                    return 0;
                }
                if (!p->dragging && moved) p->dragging = true;
                if (p->dragging) {
                    p->pointerAxis = panel::isVertical(edge) ? pt.y : pt.x;
                    dragBlockTo(p, pt);
                    InvalidateRect(w, nullptr, FALSE); // the held part follows the pointer
                }
                return 0;
            }
            if (editing) {
                p->tip.leave();
                return 0;
            }
            int target = -1;
            for (size_t i = 0; i < p->taskRects.size() && i < p->tasks.size(); ++i)
                if (PtInRect(&p->taskRects[i], pt)) target = (int)i;
            int overSpace = -1;
            if (target < 0)
                for (size_t i = 0; i < p->layout.spaces.size(); ++i)
                    if (PtInRect(&p->layout.spaces[i], pt)) { overSpace = (int)i; break; }
            bool overMode = windowModule && PtInRect(&p->layout.mode, pt);
            bool overClock = PtInRect(&p->layout.clock, pt) != 0;
            bool overLaunch = PtInRect(&p->layout.launch, pt);
            if (p->press.held && pressKeyAt(p, pt) != p->press.key) { // slid off the held element
                p->press.up();
                SetTimer(w, 6, 15, nullptr);
            }
            if (overMode != p->modeHot) {
                p->modeHot = overMode;
                if (!overMode) p->modePressed = false;
                SetTimer(w, 6, 15, nullptr);
            }
            if (overClock != p->clockOver) {
                p->clockOver = overClock;
                if (!overClock) p->clockPressed = p->clockTipOff = false;
                SetTimer(w, 6, 15, nullptr);
            }
            if (overClock && (p->clockTipOff || FindWindowW(L"NotNow.Center", nullptr))) overClock = false; // the calendar is open: no tip over its corner
            if (target >= 0 || overSpace >= 0 || overMode || overClock || overLaunch) {
                RECT window{}, anchor = target >= 0 ? p->taskRects[target] : overSpace >= 0 ? p->layout.spaces[overSpace] : overLaunch ? p->layout.launch : overClock ? p->layout.clock : p->layout.mode;
                GetWindowRect(w, &window);
                OffsetRect(&anchor, window.left, window.top);
                ui::Style style;
                style.init(host.config, p->dpi);
                auto side = panel::isVertical(edge) ? (edge == panel::Edge::Left ? ui::TipSide::Right : ui::TipSide::Left)
                                                    : (edge == panel::Edge::Bottom ? ui::TipSide::Above : ui::TipSide::Below);
                std::wstring text = target >= 0 ? taskLabel(p->tasks[target], true)
                                    : overSpace >= 0 ? spaceTip(p, overSpace)
                                    : overLaunch ? tr::pick(L"Search", L"Поиск")
                                    : overClock ? tr::pick(L"Calendar and notifications", L"Календарь и уведомления")
                                    : tiled ? tr::pick(L"Tiling is on. Click to pause", L"Авто-раскладка включена. Нажмите, чтобы приостановить")
                                            : tr::pick(L"Windows are free. Click to tile them", L"Окна свободны. Нажмите, чтобы разложить");
                // A pin that is not running has only its stand-in window: its name, not an empty preview of it.
                if (target >= 0 && previewOn && !editing && !p->dragging && !isPinProxy(p->tasks[target])) {
                    p->tip.leave();
                    std::vector<ui::TaskPreview::Item> items;
                    for (auto member : windowsOf(p, p->tasks[target])) items.push_back({member, taskLabel(member, false), isForegroundRoot(member)});
                    p->preview.hover(device, style, items, anchor, side);
                } else {
                    p->preview.leave();
                    p->tip.hover(device, style, text, anchor, side);
                }
            } else {
                p->tip.leave();
                p->preview.leave();
            }

            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_CANCELMODE:
            if(editing) {setEditing(false);return 0;}
            if (GetCapture() == w) ReleaseCapture();
            [[fallthrough]];
        case WM_CAPTURECHANGED:
            if(editing && !releasingEditCapture) {setEditing(false);return 0;}
            if (p->press.held) {
                p->press.up();
                SetTimer(w, 6, 15, nullptr);
            }
            p->modePressed = p->clockPressed = false;
            p->overflowPressed=0;
            if (editing && p->dragBlock >= 0 && p->dragging) { // let go: the part glides from the pointer into its slot
                p->blockShift[p->dragBlock] = heldDelta(p);
                SetTimer(w, 6, 15, nullptr);
            }
            if (editing && p->dragBlock == (int)panel::Block::Logo && !p->dragging && !p->logoMoved && !logoTyping && !safemode::active() &&
                PtInRect(&p->logoWordHit, p->dragFrom)) { // a click on the nickname, not a drag: type it
                logoTyping = true;
                logoFresh = true;
                logoTouched = false;
                logoTypingStart = logoText;
                InvalidateRect(w, nullptr, FALSE);
            }
            if (p->dragWindow && p->dragging) { // let go: the carried icon glides from the pointer into its slot
                if (p->dragFrames > 1) { // how evenly the carry was drawn (one frame per refresh of the monitor is the aim)
                    wchar_t line[160];
                    double span = p->dragLastMs - p->dragFirstMs;
                    swprintf(line, 160, L"panel drag: %d frames in %.0f ms (%.0f per second), worst gap %.1f ms", p->dragFrames, span,
                             span > 0 ? (p->dragFrames - 1) * 1000.0 / span : 0.0, p->dragWorstGap);
                    startupLog(host, line);
                }
                p->dragFrames = 0;
                p->dragWorstGap = 0;
                if (float slide = heldTaskSlide(p); slide != 0.f && !ui::reducedMotion()) {
                    p->taskShift[p->dragWindow] = slide;
                    SetTimer(w, 6, 15, nullptr);
                }
                InvalidateRect(w, nullptr, FALSE);
            }
            p->dragWindow = nullptr;
            p->dragging = false;
            p->dragBlock = -1;
            p->dragChip = -1;
            p->logoContentPress = false;
            p->donePressed = false;
            if (p->blockMoved) { // the order is written once the part is let go (or the capture is lost)
                p->blockMoved = false;
                // A draft is persisted only by Done, never by a drop or capture loss.
            }
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        case WM_MOUSELEAVE:
            p->hoverKey = ui::Press::None;
            p->preview.leave();
            SetTimer(w, 6, 15, nullptr);
            p->tip.leave();
            if (p->modeHot || p->modePressed || p->clockOver || p->clockPressed || p->press.active()) {
                p->modeHot = p->modePressed = p->clockOver = p->clockPressed = false;
                p->press.up();
                SetTimer(w, 6, 15, nullptr);
            }
            return 0;
        case WM_LBUTTONDOWN: {
            POINT pt{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            if (editing && !editingOn(p)) { // a bar on another monitor: it becomes the edited one (frames, buttons, card); the next press edits
                switchEditPanel(p);
                return 0;
            }
            if (p->layout.bar.right == 0) p->layout = layoutFor(p);
            p->overflowPressed=PtInRect(&p->layout.more,pt)?1:editing && PtInRect(&p->layout.cancel,pt)?2:editing && PtInRect(&p->layout.reset,pt)?3:0;
            if(p->overflowPressed) {p->press.down(pressKeyAt(p,pt));SetTimer(w,6,15,nullptr);SetCapture(w);return 0;}
            if (editing) { // nothing is pressed in edit mode: the button, a window icon or a part of the bar is picked up
                if (logoTyping && !PtInRect(&p->layout.block[(int)panel::Block::Logo], pt)) endLogoTyping(true); // a click elsewhere keeps the word
                p->editGestureRecorded=false;
                p->dragging = false;
                p->dragFrom = pt;
                if (PtInRect(&p->layout.done, pt)) {
                    p->donePressed = true;
                    p->press.down(PressDone);
                    SetTimer(w, 6, 15, nullptr);
                    SetCapture(w);
                    InvalidateRect(w, nullptr, FALSE);
                    return 0;
                }
                for (size_t i = 0; i < p->taskRects.size() && i < p->tasks.size(); ++i)
                    if (PtInRect(&p->taskRects[i], pt)) {
                        p->dragWindow = p->tasks[i];
                        p->dragFrom = pt;
                        p->dragging = false;
                        SetCapture(w);
                        return 0;
                    }
                if (int chip = chipAt(p, pt); chip >= 0) { // a widget of the tray row: carried along the row (and picked: the card shows its colour)
                    p->dragChip = chip;
                    editChip = chip;
                    editorSync();
                    editorCard.showParts();
                    SetCapture(w);
                    return 0;
                }
                for (int i = 0; i < panel::BlockCount; ++i)
                    if (PtInRect(&p->layout.block[i], pt)) {
                        p->dragBlock = i;
                        editSelected = i; // the part picked last is the one whose settings the card shows
                        editChip = -1;
                        editorSync();
                        editorCard.showParts();
                        p->logoMoved = false;
                        p->logoContentPress = i == (int)panel::Block::Logo && !panel::isVertical(edge) && p->logoSpan > 0 && PtInRect(&p->logoContentHit, pt);
                        p->logoGrab = pt.x - (long)p->logoDx;
                        p->blockMoved = false;
                        p->grabOffset = (panel::isVertical(edge) ? pt.y : pt.x) - blockStart(p, i);
                        p->pointerAxis = panel::isVertical(edge) ? pt.y : pt.x;
                        SetCapture(w);
                        break;
                    }
                return 0;
            }
            if (int key = pressKeyAt(p, pt); key != ui::Press::None) {
                p->press.down(key);
                SetTimer(w, 6, 15, nullptr);
                if (key >= PressTask && key - PressTask < (int)p->tasks.size()) { // maybe the start of a drag
                    p->dragWindow = p->tasks[key - PressTask];
                    p->dragFrom = pt;
                    p->dragging = false;
                    SetCapture(w);
                }
            }
            if (windowModule && PtInRect(&p->layout.mode, pt)) {
                p->modePressed = true; // pressed look until the button comes up
                InvalidateRect(w, nullptr, FALSE);
            }
            if (PtInRect(&p->layout.clock, pt)) {
                p->clockPressed = true;
                InvalidateRect(w, nullptr, FALSE);
            }
            p->launchDown = PtInRect(&p->layout.launch, pt) != 0;
            return 0;
        }
        case WM_TIMER:
            if (a == EditFocusTimer) { KillTimer(w, EditFocusTimer); PostMessageW(w, WM_APP + 95, 0, 0); return 0; }
            if (a == 1) pollWindowsPins(); // programs pinned to the Windows taskbar join the panel's pins
            if (a == 9) { InvalidateRect(w, nullptr, FALSE); return 0; } // indeterminate task progress
            if (a == 10) { // the workspace of a window from another workspace has been shown: bring it up
                static int tries = 0;
                KillTimer(w, 10);
                auto target = pendingActivate;
                if (target && IsWindow(target)) {
                    if (IsWindowVisible(target) && !GetPropW(target, L"NotNow.WorkspaceCloak")) { pendingActivate = nullptr; tries = 0; activate(target, true); }
                    else if (++tries < 6) SetTimer(w, 10, 120, nullptr);
                    else { pendingActivate = nullptr; tries = 0; }
                }
                return 0;
            }
            if (a == 6 || a == MotionFrame) { // eased hover of the clock and the tiling badge, glide of the edited parts
                // Frames come from the vblank pump (even at any refresh rate); the 15 ms timer only starts it.
                if (a == MotionFrame) p->motionPump.ack();
                else if (p->motionPump.start(w, WM_TIMER, MotionFrame)) {
                    p->motionPump.enable(true);
                    KillTimer(w, 6);
                    return 0;
                }
                bool busy = false;
                // The kit's shared hover speed, independent of the frame rate; instant with reduced motion.
                double tick = vsync::nowMs();
                float dt = p->easeMs ? (float)std::min(.05, (tick - p->easeMs) / 1000.0) : .016f;
                p->easeMs = tick;
                auto ease = [&](float& value, bool on) { busy |= ui::approach(value, on ? 1.f : 0.f, dt, ui::time::Hover); };
                ease(p->clockAmount, p->clockOver);
                ease(p->modeAmount, p->modeHot);
                if (p->glide < 1.f) { // the current-desktop highlight on its way to the new number
                    p->glide = ui::reducedMotion() ? 1.f : std::min(1.f, p->glide + dt / ui::time::Hover);
                    busy = true;
                }
                for (auto& item : p->hoverAmounts) ease(item.second, item.first == p->hoverKey);
                for (auto it = p->taskFocus.begin(); it != p->taskFocus.end();) {
                    if (std::find(p->tasks.begin(), p->tasks.end(), it->first) == p->tasks.end()) {
                        it = p->taskFocus.erase(it);
                    } else {
                        ++it;
                    }
                }
                for (HWND taskWin : p->tasks) {
                    if (dividerButton(p, taskWin)) continue;
                    bool isFoc = buttonFocused(p, taskWin);
                    auto it = p->taskFocus.find(taskWin);
                    if (it == p->taskFocus.end()) p->taskFocus[taskWin] = isFoc ? 1.f : 0.f;
                    else ease(it->second, isFoc);
                }
                busy |= p->press.step(dt, ui::reducedMotion());
                for (auto& shift : p->blockShift) // parts that changed place in the editor glide in (about 60 ms to settle)
                    if (shift != 0.f) {
                        if (ui::reducedMotion() || std::fabs(shift) < .5f) shift = 0.f;
                        else { shift -= shift * (1.f - std::exp(-dt * 11.f)); busy = true; }
                    }
                for (auto it = p->taskShift.begin(); it != p->taskShift.end();) { // task buttons that changed place (a swap, a closed window)
                    auto& shift = it->second;
                    if (ui::reducedMotion() || std::fabs(shift) < .5f) { it = p->taskShift.erase(it); continue; }
                    shift -= shift * (1.f - std::exp(-dt * 14.f));
                    busy = true;
                    ++it;
                }
                bool recolouring = p->themeFade.running();
                if (recolouring) { // a new theme, light/dark or wallpaper hue: the colours cross over in 240 ms
                    if (p->themeFade.step(p->theme, dt, ui::time::Slow)) busy = true;
                    else dropIconBitmaps(p); // icons against the final bar colour
                }
                if (stepHeld(p, dt)) busy = true;
                if (p->dragging && p->dragWindow) { // a window icon in the hand: where the pointer is at this very frame
                    POINT cursor{};
                    GetCursorPos(&cursor);
                    ScreenToClient(w, &cursor);
                    p->dragAt = panel::isVertical(edge) ? cursor.y : cursor.x;
                    busy = true;
                    if (p->dragFrames++) p->dragWorstGap = std::max(p->dragWorstGap, tick - p->dragLastMs);
                    else p->dragFirstMs = tick;
                    p->dragLastMs = tick;
                }
                if (!busy) {
                    KillTimer(w, 6);
                    p->motionPump.enable(false);
                    p->easeMs = 0;
                }
                InvalidateRect(w, nullptr, FALSE);
                // Every bar, the tray and its widgets recolour at once on one thread: frame messages outrun WM_PAINT and the last
                // window in the paint order (the primary bar) stood still until the fade was over. Each step is painted here.
                if (recolouring) UpdateWindow(w);
                return 0;
            }
            if (a == AutoHideTimer) {
                autoHideTick(p);
                return 0;
            }
            if (a == TitleTimer) { // repaint only when the name of the window in front changed (another window, or a new tab title)
                if (!gameFront && !p->concealed && frontTitle() != p->shownTitle) { updatePanelLayout(p); InvalidateRect(w, nullptr, FALSE); }
                return 0;
            }
            if (a == SlideTimer) {
                p->slidePump.ack();
                stepSlide(p);
                return 0;
            }
            if (a == 2) {
                KillTimer(w, 2);
                refresh(p);
                return 0;
            }
            if (a == WorkAreaTimer) {
                KillTimer(w, WorkAreaTimer);
                if (!gameFront) keepWorkArea(p, false);
                return 0;
            }
            if (a == FocusTimer) {
                if (!gameFront) {
                    if (int minutes = focusMinutesNow(); minutes != p->focusShown) { // a Focus session started, ran a minute down or ended
                        bool widthChanges = (minutes > 0) != (p->focusShown > 0);
                        p->focusShown = minutes;
                        if (widthChanges) updatePanelLayout(p); // the clock is as wide as its longer line
                        InvalidateRect(w, nullptr, FALSE);
                    }
                }
                return 0;
            }
            KillTimer(w, 1);
            {
                SYSTEMTIME now;
                GetLocalTime(&now);
                SetTimer(w, 1, clockSeconds ? 1000 - now.wMilliseconds : (60 - now.wSecond) * 1000 - now.wMilliseconds, nullptr);
            }
            if (!gameFront && !p->concealed) InvalidateRect(w, nullptr, FALSE);
            return 0;
        case WM_DPICHANGED:
            p->dpi = HIWORD(a);
            p->theme.free();
            p->theme.init(host.config, p->dpi, 14, true);
            place(p);
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        case WM_DISPLAYCHANGE:
            if (p) scheduleWorkArea(p, workarea_sync::Trigger::Display);
            place(p);
            return 0;
        case WM_WINDOWPOSCHANGED:
            if (p->appbar) {
                APPBARDATA d{sizeof(d)};
                d.hWnd = w;
                taskbar::appBarMessage(ABM_WINDOWPOSCHANGED, &d, nullptr, 100);
            }
            return 0;
        case WM_ACTIVATE:
            // Another program in front ends the edit mode. Asked a moment later: while the edit mode moves to the bar of another
            // monitor (switchEditPanel), Windows shows a window of another program in front for an instant (12.11.2026).
            if(editing && LOWORD(a)==WA_INACTIVE) SetTimer(w,EditFocusTimer,250,nullptr);
            if (p->appbar) {
                APPBARDATA d{sizeof(d)};
                d.hWnd = w;
                d.lParam = a;
                taskbar::appBarMessage(ABM_ACTIVATE, &d, nullptr, 100);
            }
            return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            auto target = BeginPaint(w, &ps);
            RECT r;
            GetClientRect(w, &r);
            updatePanelLayout(p);
            publishTray(p);
            if (!drawDirect(p, p->layout)) drawGdi(p, target, r, p->layout);
            EndPaint(w, &ps);
            return 0;
        }
        case WM_SIZE: updatePanelLayout(p); InvalidateRect(w, nullptr, FALSE); return 0;
        case WM_LBUTTONUP:
        case WM_MBUTTONUP:
        case WM_RBUTTONUP: {
            POINT pt{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            if(m==WM_LBUTTONUP && p->overflowPressed) {
                p->press.up(); SetTimer(w,6,15,nullptr);
                int pressed=p->overflowPressed; p->overflowPressed=0; releasePanelCapture(w);
                if(pressed==1 && PtInRect(&p->layout.more,pt))moreMenu(p);
                if(pressed==2 && editing && PtInRect(&p->layout.cancel,pt))setEditing(false);
                if(pressed==3 && editing && PtInRect(&p->layout.reset,pt))resetDraftOrder();
                return 0;
            }
            if (m == WM_LBUTTONUP && p->dragWindow) {
                bool carried = p->dragging;
                HWND dropped = p->dragWindow;
                releasePanelCapture(w); // A normal drop keeps the draft; unexpected capture loss cancels it.
                if (carried) {
                    bool island = std::find(blockOrder.begin(), blockOrder.end(), panel::Block::Files) != blockOrder.end();
                    if (explorerButton(p, dropped)) { // the Explorer button leaves the window strip (a part of its own), or comes back to it
                        // On the strip = over the run of buttons (a little beyond its ends) and inside the bar. The empty rest of the
                        // strip counts as outside: the Explorer button is let go there to become an island.
                        RECT run{};
                        for (auto& r : p->taskRects) UnionRect(&run, &run, &r);
                        int slack = MulDiv(14, p->dpi, 96);
                        InflateRect(&run, slack, slack);
                        bool onStrip = PtInRect(&run, pt) && PtInRect(&p->layout.bar, pt);
                        if (!island && !onStrip) { setFilesDetached(p, true, &pt); return 0; }
                        if (island && onStrip) { setFilesDetached(p, false, nullptr); return 0; }
                        if (island && !onStrip) { setFilesDetached(p, true, &pt); return 0; } // the island let go elsewhere: moved there
                    }
                    persistPinOrder(p);
                    InvalidateRect(w, nullptr, FALSE);
                    return 0; // a drop is not a click: the window is not activated
                }
            }
            if (editing) {
                if (m != WM_LBUTTONUP && !editingOn(p)) switchEditPanel(p); // a right or middle click on another bar picks it too
                if (m == WM_LBUTTONUP && p->dragging && panel::isWidget((panel::Block)std::max(0, p->dragBlock)) &&
                    PtInRect(&p->layout.block[(int)panel::Block::Tray], pt))
                    attachWidget(p, pt); // a widget part let go over the tray: back into the tray row
                if (m == WM_LBUTTONUP) {
                    bool finish = p->donePressed && PtInRect(&p->layout.done, pt);
                    releasePanelCapture(w);
                    if (finish) finishEditing();
                }
                return 0; // (no right-click menu in edit mode: everything is done on the bar and in the card)
            }
            int downKey = p->press.held ? p->press.key : ui::Press::None; // what the button went down on (cleared when the pointer slid off it)
            bool downLaunch = p->launchDown;
            p->launchDown = false;
            if (p->press.held) {
                p->press.up();
                SetTimer(w, 6, 15, nullptr);
            }
            if (p->layout.bar.right == 0) p->layout = layoutFor(p);
            for (size_t i = 0; i < p->taskRects.size() && i < p->tasks.size(); ++i)
                if (PtInRect(&p->taskRects[i], pt)) {
                    if (m == WM_RBUTTONUP)
                        taskMenu(w, p->tasks[i]);
                    else if (m == WM_MBUTTONUP) {
                        if (middleClose) PostMessageW(p->tasks[i], WM_CLOSE, 0, 0);
                        else if (auto pinned = p->pinOf.find(p->tasks[i]); pinned != p->pinOf.end()) launchPin(pinned->second);
                        else newInstanceOf(p->tasks[i]);
                    } else if (GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_SHIFT) < 0 && !dividerButton(p, p->tasks[i])) {
                        p->preview.hideNow();
                        runAsAdmin(p, p->tasks[i]);
                    } else if (isPinProxy(p->tasks[i])) {
                        p->preview.hideNow();
                        launchPin(pinIndexOfProxy(p->tasks[i]));
                    } else if (GetKeyState(VK_SHIFT) < 0) { // Shift+click: a new window of the program, as in the Windows taskbar
                        p->preview.hideNow();
                        if (auto pinned = p->pinOf.find(p->tasks[i]); pinned != p->pinOf.end()) launchPin(pinned->second);
                        else newInstanceOf(p->tasks[i]);
                    } else if (GetKeyState(VK_CONTROL) < 0 && windowsOf(p, p->tasks[i]).size() > 1) { // Ctrl+click: the next window of the group
                        auto& members = windowsOf(p, p->tasks[i]);
                        size_t next = 0;
                        for (size_t k = 0; k < members.size(); ++k) if (isForegroundRoot(members[k])) next = k + 1;
                        p->preview.hideNow();
                        activateTask(members[next % members.size()]);
                    } else if (previewOn && windowsOf(p, p->tasks[i]).size() > 1) {
                        // Several windows behind one button: the click opens the thumbnails (a choice, as in Windows).
                        RECT window{}, anchor = p->taskRects[i];
                        GetWindowRect(w, &window);
                        OffsetRect(&anchor, window.left, window.top);
                        ui::Style style;
                        style.init(host.config, p->dpi);
                        auto side = panel::isVertical(edge) ? (edge == panel::Edge::Left ? ui::TipSide::Right : ui::TipSide::Left)
                                                            : (edge == panel::Edge::Bottom ? ui::TipSide::Above : ui::TipSide::Below);
                        std::vector<ui::TaskPreview::Item> items;
                        for (auto member : windowsOf(p, p->tasks[i])) items.push_back({member, title(member), isForegroundRoot(member)});
                        p->tip.hideNow();
                        p->preview.open(device, style, items, anchor, side);
                    } else if (clickMinimize && isActiveTask(p->tasks[i])) {
                        p->preview.hideNow();
                        minimizeTask(p->tasks[i]);
                    } else {
                        p->preview.hideNow();
                        activateTask(p->tasks[i]);
                    }

                    return 0;
                }
            if (m == WM_RBUTTONUP) {
                menu(w);
                return 0;
            }
            if (m != WM_LBUTTONUP) return 0;
            if (p->layout.spaces.empty()) p->layout = layoutFor(p);
            if (safemode::active() && !host.shell && PtInRect(&p->layout.logo, pt)) {
                safeMenu(w);
                return 0;
            }
            if (!editing && PtInRect(&p->layout.desktop, pt)) { // the corner of the bar: every window away, again: back
                if (downKey != PressDesktop) return 0;
                p->tip.hideNow();
                toggleShowDesktop();
                return 0;
            }
            if (p->modePressed) {
                p->modePressed = false;
                InvalidateRect(w, nullptr, FALSE);
                if (windowModule && PtInRect(&p->layout.mode, pt)) {
                    p->tip.hideNow();
                    command(host, ToggleTile);
                    return 0;
                }
            }
            if (PtInRect(&p->layout.clock, pt)) {
                if (downKey != PressClock) { p->clockPressed = false; InvalidateRect(w, nullptr, FALSE); return 0; }
                p->clockPressed = false;
                if (calendarBlocked(p)) { InvalidateRect(w, nullptr, FALSE); return 0; }
                p->clockTipOff = true;
                p->tip.hideNow();
                InvalidateRect(w, nullptr, FALSE);
                // The clock opens the notification centre and calendar under it (a second click closes it).
                openFlyoutAt(w, L"NotNowQuick.exe", L"--center", FlyoutClock);
                return 0;
            }
            if (PtInRect(&p->layout.launch, pt)) { if (downLaunch) command(host, Launch); return 0; }
            for (size_t i = 0; i < p->layout.spaces.size(); ++i)
                if (PtInRect(&p->layout.spaces[i], pt)) {
                    if (downKey == PressSpace + (int)i) {
                        p->tip.hideNow();
                        command(host, Workspace + (int)i);
                    }
                    return 0;
                }
            return 0;
        }
        case WM_MOUSEWHEEL: {
            if (ribbonMode && tiled) // up: the window to the left, down: the one to the right
                command(host, GET_WHEEL_DELTA_WPARAM(a) > 0 ? FocusPrevious : FocusNext);
            else if (wheelSwitch && !editing) { // a touchpad sends many small deltas: one desktop step per notch (120), the rest is kept
                p->wheelAccum += GET_WHEEL_DELTA_WPARAM(a);
                int steps = p->wheelAccum / WHEEL_DELTA;
                p->wheelAccum -= steps * WHEEL_DELTA;
                if (steps) command(host, Workspace + (current + spaces + (steps > 0 ? -1 : 1)) % spaces);
            }
            return 0;
        }
        case WM_DESTROY:
            p->slidePump.stop();
            p->motionPump.stop();
            p->preview.destroy();
            dropProxies(p, 0);
            KillTimer(w, SlideTimer);
            KillTimer(w, AutoHideTimer);
            KillTimer(w, 9);
            if(editing)setEditing(false);
            RemovePropW(w,L"NotNow.EditPreviousNoActivate");
            p->saveNotice.destroy();
            RemovePropW(w, L"NotNow.TrayOverflow");
            RemovePropW(w, L"NotNow.PanelIconState");
            RemovePropW(w, L"NotNow.TrayAt");
            for (int k = 0; k < panel::WidgetSlots; ++k) {
                if (!panel::isWidget((panel::Block)(panel::FirstWidget + k))) continue;
                auto name = std::wstring(panel::widgetOf((panel::Block)(panel::FirstWidget + k)));
                RemovePropW(w, (L"NotNow.WidgetAt." + name).c_str());
                RemovePropW(w, (L"NotNow.WidgetSize." + name).c_str());
            }
            RemovePropW(w, L"NotNow.PanelEditing");
            RemovePropW(w, L"NotNow.Concealed");
            RemovePropW(w, L"NotNow.Sliding");
            RemovePropW(w, L"NotNow.SlideBy");
            RemovePropW(w, L"NotNow.TaskAttention");
            RemovePropW(w, L"NotNow.TaskOverlays");
            KillTimer(w, 1);
            KillTimer(w, 4);
            KillTimer(w, WorkAreaTimer);
            KillTimer(w, FocusTimer);
            KillTimer(w, 6);
            p->surface.detach();
            freeIcons(p);
            if (p->appbar || (!host.shell && !safemode::active())) { // also covers an ABM_NEW that finished after place() gave up waiting
                APPBARDATA d{sizeof(d)};
                d.hWnd = w;
                taskbar::appBarSettle(300);
                taskbar::appBarMessage(ABM_REMOVE, &d, nullptr, 300);
                p->appbar = false;
            }
            return 0;
        case PanelIconsReady:
            acceptIcons(p);
            if (!gameFront && !p->concealed) InvalidateRect(w, nullptr, FALSE);
            return 0;
        case WM_APP+95: {
            DWORD pid=0; auto foreground=GetForegroundWindow(); GetWindowThreadProcessId(foreground,&pid);
            if(editing && pid && pid!=GetCurrentProcessId())setEditing(false);
            return 0;
        }
        case WM_NCDESTROY:
            SetWindowLongPtrW(w, GWLP_USERDATA, 0);
            break;
    }
    return DefWindowProcW(w, m, a, b);
}
