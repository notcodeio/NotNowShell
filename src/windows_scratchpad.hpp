#pragma once
// Part of windows.cpp: scratchpads, workspace switch, why-is-this-window-here and commands
// ---- Scratchpad ----
// First press: run `[scratchpad] command=`, wait for the window it opens (a window that did not exist before, optionally
// narrowed by process=/class=), take it over as a floating topmost window centred on the monitor under the pointer. Next
// press: hide it (not close). Next: show it on the current workspace and monitor, where the user left it. A window the
// user closed starts the command again.
static Client* padClient(Pad& pad) {
    if (!pad.window) return nullptr;
    auto client = find(pad.window);
    if (!client || !client->scratchpad) {
        pad.window = nullptr;
        pad.shown = false;
        return nullptr;
    }
    return client;
}
static BOOL CALLBACK collectWindow(HWND w, LPARAM list) {
    ((std::vector<HWND>*)list)->push_back(w);
    return TRUE;
}
struct PadSearch {
    const Pad* pad;
    HWND found;
};
static BOOL CALLBACK padCandidate(HWND w, LPARAM data) {
    auto search = (PadSearch*)data;
    if (search->found || !appWindow(w) || !pinnable(w) ||
        std::find(search->pad->before.begin(), search->pad->before.end(), w) != search->pad->before.end())
        return TRUE;
    if (auto known = find(w); known && known->scratchpad) return TRUE; // another scratchpad's window
    wchar_t cls[256]{};
    GetClassNameW(w, cls, 256);
    if (!wildcard(search->pad->cls, cls)) return TRUE;
    if (search->pad->process != L"*") {
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        if (!wildcard(search->pad->process, processName(pid))) return TRUE;
    }
    search->found = w;
    return TRUE;
}
static void placePad(Pad& pad, Client& client) {
    POINT cursor{};
    GetCursorPos(&cursor);
    auto monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    auto area = boxOf(workArea(monitor, monitorDpi(monitor)));
    auto box = pad.placed && scratchpad::usable(pad.part) ? scratchpad::fromFraction(area, pad.part)
                                                          : scratchpad::centered(area, pad.widthPercent, pad.heightPercent);
    if (IsIconic(client.w) || IsZoomed(client.w)) ShowWindowAsync(client.w, SW_RESTORE);
    moveVisible(client.w, box, HWND_TOPMOST);
}
static void claimPad(int index, HWND window) {
    auto& pad = pads[index];
    auto client = find(window);
    if (!client) client = adopt(window, true);
    if (!client) {
        pad.launching = false;
        startupLog(host, L"Scratchpad: could not take over the new window.");
        return;
    }
    if (client->pinned) setPinned(*client, false);
    client->scratchpad = index + 1;
    client->floating = true;
    resetPlacement(*client);
    SetPropW(window, L"NotNow.Scratchpad", (HANDLE)(UINT_PTR)(index + 1));
    pad.window = window;
    pad.pid = client->pid;
    pad.launching = false;
    pad.shown = true;
    client->space = current;
    placePad(pad, *client);
    refresh();
    focusWindow(window);
}
static void padTick() {
    bool waiting = false;
    for (int index = 0; index < scratchpad::Count; ++index) {
        auto& pad = pads[index];
        if (!pad.launching) continue;
        PadSearch search{&pad, nullptr};
        EnumWindows(padCandidate, (LPARAM)&search);
        if (search.found) claimPad(index, search.found);
        else if (GetTickCount64() > pad.deadline) {
            pad.launching = false;
            startupLog(host, L"Scratchpad: the command did not open a window in time.");
        }
        waiting = waiting || pad.launching;
    }
    if (!waiting) KillTimer(sink, 3);
}
static void startPad(int index) {
    auto& pad = pads[index];
    std::wstring file, arguments;
    if (!scratchpad::split(pad.command, file, arguments,
                           [](const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; })) {
        startupLog(host, L"Scratchpad: no command is configured ([scratchpad] command=).");
        return;
    }
    pad.before.clear();
    EnumWindows(collectWindow, (LPARAM)&pad.before);
    // run() starts it on a worker thread; a program that cannot be started is reported there (a box, never a freeze here).
    if (!run(sink, file, arguments.empty() ? nullptr : arguments.c_str())) {
        startupLog(host, L"Scratchpad: could not start the command.");
        return;
    }
    pad.launching = true;
    pad.deadline = GetTickCount64() + 15000;
    SetTimer(sink, 3, 100, nullptr);
}
static void hidePad(Pad& pad, Client& client) {
    // Remember where the user left it (a drag or resize during the session), as a share of the monitor's work area.
    if (IsWindowVisible(client.w) && !IsIconic(client.w) && !IsZoomed(client.w)) {
        RECT visible{};
        if (FAILED(DwmGetWindowAttribute(client.w, DWMWA_EXTENDED_FRAME_BOUNDS, &visible, sizeof(visible)))) GetWindowRect(client.w, &visible);
        auto monitor = MonitorFromWindow(client.w, MONITOR_DEFAULTTONEAREST);
        auto part = scratchpad::toFraction(boxOf(workArea(monitor, monitorDpi(monitor))), boxOf(visible));
        if (scratchpad::usable(part)) {
            pad.part = part;
            pad.placed = true;
        }
    }
    pad.shown = false;
    refresh();
}
static void togglePad(int index) {
    auto& pad = pads[index];
    if (pad.launching) return;
    auto client = padClient(pad);
    if (!client) {
        if (pad.command.empty()) startupLog(host, L"Scratchpad: no command is configured ([scratchpad] command=).");
        else startPad(index);
        return;
    }
    if (!pad.shown) {
        pad.shown = true;
        client->space = current;
        placePad(pad, *client);
        auto window = client->w;
        refresh();
        focusWindow(window);
    } else
        hidePad(pad, *client);
}
// `keep`: the window the user just chose; it stays focused instead of the one remembered for the workspace.
static void switchSpace(int space, HWND keep = nullptr) {
    if (space < 0 || space >= spaces) return;
    std::vector<HWND> restored;
    for (auto& client : clients)
        if (client.space == space && client.hidden) restored.push_back(client.w);
    auto available = [&](const Client& client) {
        return client.space == current && !client.hidden && (!IsIconic(client.w) || ((ribbonTiling || groupTiling) && client.ribbonParked) || isGame(client)) &&
               (IsWindowVisible(client.w) || std::find(restored.begin(), restored.end(), client.w) != restored.end());
    };
    if (auto active = find(GetForegroundWindow()))
        if (active->space == current && !active->hidden && !active->pinned && !active->scratchpad) focused[current] = active->w;
    current = space;
    refresh();
    if (keep)
        if (auto chosen = find(keep))
            if (available(*chosen)) {
                focusWindow(keep);
                return;
            }
    if (auto previous = find(focused[current]))
        if (available(*previous)) {
            focusWindow(previous->w);
            return;
        }
    for (auto& c : clients)
        if (available(c)) {
            focusWindow(c.w);
            break;
        }
}
// The foreground window belongs to another workspace: show that workspace, as Windows does for its virtual desktops.
static void followForeground(HWND window, HWND foreground) {
    auto client = find(window);
    if (!client || window != foreground || client->pinned || client->scratchpad || client->space == current) return;
    if (client->space < 0 || client->space >= spaces || !IsWindowVisible(window) || dragging) return;
    if (client->hidden && GetTickCount64() - client->hiddenAt < 750) return;
    trace(L"win follow", window);
    switchSpace(client->space, window);
}
// ---- "Why is this window here?" (window_reason.hpp; asked by the panel's task menu, answered on this thread) -----------
static void copyName(wchar_t* to, const std::wstring& from) {
    wcsncpy(to, from.c_str(), whyhere::NameLength);
    to[whyhere::NameLength] = 0;
}
static void explainWindow(HWND w, whyhere::Facts& f) {
    f = {};
    f.layout = smartTiling ? whyhere::Smart : ribbonTiling ? whyhere::Ribbon : groupTiling ? whyhere::Groups : whyhere::Classic;
    f.tilingOn = tiling;
    f.currentSpace = current + 1;
    f.monitors = (int)monitors.size();
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    auto process = processName(pid);
    copyName(f.process, process);
    auto client = find(w);
    if (!client) {
        const rules::Rule* rule = IsWindow(w) ? ruleFor(w, process) : nullptr;
        if (rule) copyName(f.ruleNow, rule->name);
        f.managed = IsWindow(w) && outOfReach(w) ? whyhere::Elevated
                    : rule && rule->ignore      ? whyhere::RuleIgnores
                    : !inScope(process)         ? whyhere::OutOfScope
                                                : whyhere::NotManageable;
        return;
    }
    f.managed = whyhere::Managed;
    f.space = client->space + 1;
    f.hidden = client->hidden || client->space != current;
    f.minimized = IsIconic(w) != 0;
    f.floating = client->floating;
    f.floatSource = client->floatSource;
    f.pinned = client->pinned;
    f.scratchpad = client->scratchpad;
    f.deferred = client->smartFloating && !client->floating ? client->deferReason : whyhere::DeferNone;
    if (client->minimumChecked && f.deferred) {
        f.minWidth = client->minimumTrack.x;
        f.minHeight = client->minimumTrack.y;
    }
    auto monitor = monitorFor(*client);
    for (size_t index = 0; index < monitors.size(); ++index)
        if (monitors[index] == monitor) f.monitor = (int)index + 1;
    if (monitor) {
        auto area = workArea(monitor, monitorDpi(monitor));
        f.areaWidth = area.right - area.left;
        f.areaHeight = area.bottom - area.top;
    }
    copyName(f.rule, client->ruleName);
    if (!client->ruleName.empty())
        for (auto& rule : windowRules)
            if (rules::sameName(rule.name, client->ruleName)) {
                f.ruleFloating = rule.floating;
                f.ruleWorkspace = rule.workspace;
                f.ruleMonitor = rule.monitor;
                if (!rule.monitorKey.empty())
                    if (auto m = monitorRegistry.resolve(rule.monitorKey))
                        for (size_t idx = 0; idx < monitors.size(); ++idx)
                            if (monitors[idx] == m) f.ruleMonitor = (int)idx + 1;
                f.rulePin = rule.pin;
            }
    if (client->ruleName.empty())
        if (auto rule = ruleFor(w, process)) copyName(f.ruleNow, rule->name);
}
// A floating rule for this window's program and class, applied to the window at once.
static void ruleFromWindow(HWND w) {
    auto client = find(w);
    if (!client || client->pinned || client->scratchpad || !client->ruleName.empty()) return;
    auto process = processName(client->pid);
    wchar_t cls[256]{};
    GetClassNameW(w, cls, 256);
    if (process.empty()) return;
    auto list = rules::load(host.config, spaces);
    rules::Rule rule;
    rule.name = rules::uniqueName(list, process);
    rule.process = process;
    rule.cls = cls[0] ? cls : L"*";
    rule.floating = 1;
    list.push_back(rule);
    if (!rules::save(host.config, list, spaces)) {
        startupLog(host, L"Rule from window: could not write the rule.");
        return;
    }
    loadRules();
    client->ruleName = rule.name;
    client->ruleStamp = ruleStamp(rule);
    client->floating = true;
    client->floatSource = whyhere::SourceRule;
    resetPlacement(*client);
    refresh();
}
static void bindKeys();
static bool winNumbersTasks = false;
static void action(int c, HWND target = nullptr) {
    if (!target && gameInFront()) return; // keyboard shortcuts never reach into a fullscreen game
    if (groupTiling && c >= GroupBegin && c <= GroupSelect) {
        grouped::command(c, target ? target : GetForegroundWindow());
        refresh();
    } else if (c == MinimizeManaged) {
        if (auto client = find(target)) { ribbon::clearParking(*client); ShowWindowAsync(client->w, SW_MINIMIZE); refresh(); }
    } else if (c >= Scratchpad && c < Scratchpad + scratchpad::Count)
        togglePad(c - Scratchpad);
    else if (c == RuleFromWindow) {
        auto window = target ? target : GetForegroundWindow();
        if (window) ruleFromWindow(window);
    } else if (c == TogglePin) {
        auto window = target ? target : GetForegroundWindow();
        auto client = find(window);
        if (!client && window && appWindow(window)) { // focused a moment ago and not scanned yet
            refresh();
            client = find(window);
        }
        if (client && !client->scratchpad) {
            setPinned(*client, !client->pinned);
            refresh();
        } else if (!client && window && appWindow(window) && pinnable(window) && outOfReach(window))
            PostMessageW(host.window, EV_TILING_NOTICE, 15, 0); // an elevated program: say so, no error
    } else if (c == SaveTilingLayout || c == RestoreTilingLayout)
        smart::memoryCommand(c);
    else if (c >= Workspace && c < Workspace + spaces)
        switchSpace(c - Workspace);
    else if (c >= MoveWorkspace && c < MoveWorkspace + spaces) {
        if (auto cl = find(target ? target : GetForegroundWindow())) {
            HWND moved = cl->w;
            bool hadFocus = moved == GetForegroundWindow();
            int from = cl->space;
            if (smartTiling) smart::moveSpace(*cl, c - MoveWorkspace);
            else {
                if (groupTiling) grouped::clearHistory(cl->space, c - MoveWorkspace);
                if (ribbonTiling) { ribbon::histories[cl->space].clear(); ribbon::histories[c - MoveWorkspace].clear(); }
                cl->space = c - MoveWorkspace;
            }
            refresh();
            if (hadFocus && from == current && c - MoveWorkspace != current) { // the window left: focus goes to the one remembered here, not to whatever Windows picks
                auto usable = [&](const Client& k) { return k.space == current && !k.hidden && !k.scratchpad && IsWindowVisible(k.w) && !IsIconic(k.w); };
                HWND next = nullptr;
                if (auto previous = find(focused[current]); previous && previous->w != moved && usable(*previous)) next = previous->w;
                else
                    for (auto& k : clients)
                        if (k.w != moved && !k.pinned && usable(k)) { next = k.w; break; }
                if (next) focusWindow(next);
            }
        }
    } else if (c == ToggleTile || (c == DisableTiling && tiling)) {
        grouped::pendingJoin = 0;
        ribbon::resetTransitions();
        tiling = c == ToggleTile ? !tiling : false;
        if (tiling) checkLayoutConflict();
        if (!writeConfigValue(host.config, L"windows", L"tiling", tiling ? L"1" : L"0"))
            startupLog(host, L"Failed to save tiling state.");
        refresh();
    } else if (c == NextLayout) {
        grouped::pendingJoin = 0;
        ribbon::resetTransitions();
        if (groupTiling) { groupTiling = false; ribbonTiling = false; smartTiling = false; mode = layout::Mode::Master; }
        else if (ribbonTiling) { ribbonTiling = false; smartTiling = false; mode = layout::Mode::Master; }
        else if (smartTiling) { smartTiling = false; mode = layout::Mode::Master; }
        else if (mode == layout::Mode::Monocle) smartTiling = true;
        else mode = (layout::Mode)((int)mode + 1);
        persistMode();
        for (auto& st : classicstate::states)
            if (st.space == current) st.mode = mode;
        unbindAll(sink);
        bindKeys();
        refresh();
    } else if (c >= LayoutMaster && c <= LayoutGroups) {
        grouped::pendingJoin = 0;
        ribbon::resetTransitions();
        groupTiling = c == LayoutGroups;
        ribbonTiling = c == LayoutRibbon;
        smartTiling = c == LayoutSmart;
        if (!smartTiling && !ribbonTiling && !groupTiling) {
            mode = (layout::Mode)(c - LayoutMaster);
            for (auto& st : classicstate::states)
                if (st.space == current) st.mode = mode;
        }
        persistMode();
        unbindAll(sink);
        bindKeys();
        refresh();
    } else if (c == GrowMaster || c == ShrinkMaster) {
        HWND win = target ? target : GetForegroundWindow();
        if (groupTiling) grouped::command(c, win);
        else if (ribbonTiling) {
            ribbonPercent = std::clamp(ribbonPercent + (c == GrowMaster ? 5 : -5), 25, 100);
            writeConfigValue(host.config, L"windows", L"ribbonPercent", std::to_wstring(ribbonPercent).c_str());
        } else if (smartTiling) smart::adjust(win, c == GrowMaster ? 500 : -500);
        else {
            HMONITOR mon = win && IsWindow(win) ? MonitorFromWindow(win, MONITOR_DEFAULTTONULL) : nullptr;
            if (!mon) mon = activeClassicMonitor();
            setRatio(classicStateFor(mon).ratio + (c == GrowMaster ? 5 : -5), mon);
        }
        refresh();
    } else if (c == ToggleFloat) {
        if (auto cl = find(target ? target : GetForegroundWindow())) {
            if (cl->pinned || cl->scratchpad) return; // pinned and scratchpad windows always float: unpin first
            cl->floating = !((smartTiling || ribbonTiling || groupTiling) && cl->smartFloating && !cl->floating) ? !cl->floating : false;
            cl->userToggledFloat = true;
            cl->autoCompatFloat = false;
            cl->floatSource = cl->floating ? whyhere::SourceUser : whyhere::SourceNone;
            cl->smartFloating = false;
            cl->positionAttempts = 0;
            cl->positionedAt = 0;
            cl->ribbonFailed = false;
            if (!cl->ribbonParked) cl->ribbonGoal = 0;
            cl->ribbonAt = 0;
            cl->monitorMovePending = smartTiling && !cl->floating;
            cl->minimumChecked = 0;
            refresh();
        }
    } else if (c == RetryTiling && (smartTiling || ribbonTiling || groupTiling)) {
        if (auto client = find(target))
            if (client->smartFloating && !client->floating) {
                client->smartFloating = false;
                client->positionAttempts = 0;
                client->positionedAt = 0;
                client->minimumChecked = 0;
                client->monitorMovePending = true;
                client->ribbonFailed = false; if (!client->ribbonParked) client->ribbonGoal = 0; client->ribbonAt = 0;
                refresh();
            }
    } else if (groupTiling && ((c >= FocusLeft && c <= UndoTiling) || c == FocusNext || c == FocusPrevious)) {
        grouped::command(c, target ? target : GetForegroundWindow());
        refresh();
    } else if (ribbonTiling && ((c >= FocusLeft && c <= UndoTiling) || c == FocusNext || c == FocusPrevious)) {
        ribbon::command(c, target ? target : GetForegroundWindow());
        refresh();
    } else if (((c >= FocusLeft && c <= UndoTiling) || c == FocusNext || c == FocusPrevious) && smartTiling) {
        smart::command(c, target ? target : GetForegroundWindow());
        refresh();
    } else if (c >= FocusLeft && c <= SwapDown) {
        if (classicnav::command(c, target ? target : GetForegroundWindow())) refresh();
    } else if (c == FocusNext || c == FocusPrevious) {
        std::vector<HWND> list;
        for (auto& cl : clients)
            if (valid(cl) && cl.space == current && !cl.hidden && IsWindowVisible(cl.w) && !IsIconic(cl.w))
                list.push_back(cl.w);
        if (list.empty()) return;
        auto it = std::find(list.begin(), list.end(), GetForegroundWindow());
        int i = it == list.end() ? (c == FocusNext ? 0 : (int)list.size() - 1)
                                : ((int)(it - list.begin()) + (c == FocusNext ? 1 : (int)list.size() - 1)) %
                                      (int)list.size();
        focusWindow(list[i]);
    }
}