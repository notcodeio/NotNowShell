#pragma once
#include "../src/recovery.hpp"

static void checkTilingCompatibility(HWND first, HWND second, HMONITOR monitor) {
    auto reserved = reservedTilingChords();
    std::pair<UINT, UINT> chord;
    auto configuredModifier = modifierFor(host.config, host.shell);
    auto launcherChord = ini(host.config, L"keys", L"launcher", L"Mod+Space");
    check(!optionalChord(launcherChord, reserved, chord) && !optionalChord(L"Mod+1", reserved, chord),
          "direct INI optional bindings cannot steal launcher or workspace chords");
    check(!optionalChord(L"A", reserved, chord) && !optionalChord(L"Shift+A", reserved, chord),
          "backend rejects unmodified and Shift-only typing keys");
    check(optionalChord(L"F24", reserved, chord), "unused extended function key is allowed without modifiers");
    reserved.push_back(chord);
    check(!optionalChord(L"F24", reserved, chord), "duplicate optional chords rejected independently of OS registration");
    check(optionalChord(L"Mod+Left", reserved, chord) && chord.first == configuredModifier,
          "optional direction resolves configured modifier without repeat flag");
    using tiletree::Route;
    for (unsigned mask = 0; mask < 64; ++mask) {
        bool connected = mask & 1, matches = mask & 2, moving = mask & 4;
        bool full = mask & 8, pending = mask & 16, reconnecting = mask & 32;
        auto result = tiletree::route(connected, matches, moving, full, pending, reconnecting);
        if (!connected || matches || moving || full) check(result == Route::Keep, "routing protects missing devices, gestures and fullscreen");
        else if (pending || reconnecting) check(result == Route::ReturnPreferred, "routing preserves a pending scene transaction or restored monitor");
        else check(result == Route::AdoptActual, "external system move adopts actual monitor instead of undoing it");
    }
    std::vector<bool> initialized(768, true);
    for (std::size_t index = 256; index < initialized.size(); ++index) initialized[index] = false;
    int rounds = 0;
    while (std::find(initialized.begin(), initialized.end(), false) != initialized.end()) {
        int budget = 2;
        for (std::size_t index = 0; index < initialized.size(); ++index)
            if (tiletree::queryMinimum(true, budget, true, !initialized[index], false)) {
                initialized[index] = true;
                --budget;
            }
        check(++rounds <= 256, "cold minimum requests cannot starve behind stale cached clients");
    }
    check(rounds == 256 && tiletree::queryMinimum(false, 0, true, false, false),
          "minimum queue drains at bounded throughput without changing legacy query semantics");
    auto dpi = monitorDpi(monitor);
    auto now = GetTickCount64();
    auto& cached = *find(first);
    cached.minimumChecked = now - 3000;
    cached.minimumDpi = dpi;
    auto& cold = *find(second);
    cold.minimumChecked = 0;
    minimumInitialOnly = true;
    minimumQueries = 2;
    auto cachedAt = cached.minimumChecked;
    minimumSize(cached, dpi);
    check(minimumQueries == 2 && cached.minimumChecked == cachedAt, "stale real client does not consume initial-query budget");
    minimumSize(cold, dpi);
    check(minimumQueries == 1 && cold.minimumChecked, "cold real client receives queued query before stale clients");
    minimumInitialOnly = false;
    auto secondStyle = GetWindowLongPtrW(second, GWL_STYLE);
    WINDOWPLACEMENT secondPlacement{sizeof(secondPlacement)};
    GetWindowPlacement(second, &secondPlacement);
    MONITORINFO fullscreenMonitor{sizeof(fullscreenMonitor)};
    GetMonitorInfoW(monitor, &fullscreenMonitor);
    SetWindowLongPtrW(second, GWL_STYLE, WS_POPUP | WS_VISIBLE);
    SetWindowPos(second, nullptr, fullscreenMonitor.rcMonitor.left, fullscreenMonitor.rcMonitor.top,
                 fullscreenMonitor.rcMonitor.right - fullscreenMonitor.rcMonitor.left,
                 fullscreenMonitor.rcMonitor.bottom - fullscreenMonitor.rcMonitor.top,
                 SWP_NOACTIVATE | SWP_NOZORDER | SWP_FRAMECHANGED);
    find(second)->minimumChecked = 0;
    refresh();
    check(!minimumInitialOnly, "cold fullscreen client cannot indefinitely suppress stale-cache refresh");
    SetWindowLongPtrW(second, GWL_STYLE, secondStyle);
    SetWindowPlacement(second, &secondPlacement);
    {   // Dota 2-style borderless popup carries WS_CAPTION bits alongside WS_POPUP (0x96CA0000): must count as captionless.
        check(!styleHasCaption((LONG_PTR)0x96CA0000u) && styleHasCaption(WS_OVERLAPPEDWINDOW) && !styleHasCaption(WS_POPUP),
              "WS_POPUP | WS_CAPTION counts as borderless captionless style");
        SetWindowLongPtrW(second, GWL_STYLE, WS_POPUP | WS_CAPTION | WS_VISIBLE);
        SetWindowPos(second, nullptr, fullscreenMonitor.rcMonitor.left, fullscreenMonitor.rcMonitor.top,
                     fullscreenMonitor.rcMonitor.right - fullscreenMonitor.rcMonitor.left,
                     fullscreenMonitor.rcMonitor.bottom - fullscreenMonitor.rcMonitor.top,
                     SWP_NOACTIVATE | SWP_NOZORDER | SWP_FRAMECHANGED);
        check(hasNoCaption(second) && borderlessFullscreen(second),
              "WS_POPUP | WS_CAPTION fullscreen window is recognized as borderless fullscreen");
        SetWindowLongPtrW(second, GWL_STYLE, secondStyle);
        SetWindowPlacement(second, &secondPlacement);
    }
    refresh();
    pump();
    auto probe = CreateWindowExW(WS_EX_TOOLWINDOW, L"NotNow.TilingFixture", L"Recovery compatibility",
                                  WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 500, 400, nullptr, nullptr,
                                  GetModuleHandleW(nullptr), nullptr);
    check(probe != nullptr, "recovery compatibility fixture created");
    WINDOWPLACEMENT original{sizeof(original)};
    GetWindowPlacement(probe, &original);
    MONITORINFO screen{sizeof(screen)};
    GetMonitorInfoW(monitor, &screen);
    SetWindowLongPtrW(probe, GWL_STYLE, WS_POPUP | WS_VISIBLE);
    SetWindowPos(probe, nullptr, screen.rcMonitor.left, screen.rcMonitor.top,
                 screen.rcMonitor.right - screen.rcMonitor.left, screen.rcMonitor.bottom - screen.rcMonitor.top,
                 SWP_NOACTIVATE | SWP_NOZORDER | SWP_FRAMECHANGED);
    auto fullscreenBounds = bounds(probe);
    restorePlacement(probe, original);
    auto preserved = bounds(probe);
    check(EqualRect(&fullscreenBounds, &preserved), "normal release preserves application-owned fullscreen geometry");
    remember(probe, original);
    recovery::restore(probe, GetCurrentProcessId());
    preserved = bounds(probe);
    check(EqualRect(&fullscreenBounds, &preserved) && !GetPropW(probe, L"NotNow.Managed"),
          "watchdog restoration releases fullscreen ownership without forcing normal geometry");
    SetWindowLongPtrW(probe, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
    SetWindowPlacement(probe, &original);
    ShowWindow(probe, SW_MINIMIZE);
    restorePlacement(probe, original);
    pump();
    check(IsIconic(probe), "release does not unminimize a user's minimized window");
    {   // A window pinned on top when NotNow died: the watchdog takes it off the top and clears the pin marks.
        ShowWindow(probe, SW_SHOWNOACTIVATE);
        remember(probe, original);
        auto owner = (HANDLE)(UINT_PTR)GetCurrentProcessId();
        SetPropW(probe, L"NotNow.Pinned", owner);
        SetPropW(probe, L"NotNow.PinTop", owner);
        SetWindowPos(probe, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        check((GetWindowLongPtrW(probe, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0, "pin fixture is on top before the crash");
        recovery::restore(probe, GetCurrentProcessId());
        bool settled = false;
        for (int i = 0; i < 100 && !settled; ++i) {
            pump();
            settled = (GetWindowLongPtrW(probe, GWL_EXSTYLE) & WS_EX_TOPMOST) == 0;
            if (!settled) Sleep(20);
        }
        check(settled && !GetPropW(probe, L"NotNow.Pinned") && !GetPropW(probe, L"NotNow.PinTop"),
              "watchdog restoration takes a pinned window off the top and clears the pin marks");
    }
    {   // A window cloaked (glide/workspace), region-clipped, or border-styled when NotNow crashed: restore clears all three.
        ShowWindow(probe, SW_SHOWNOACTIVATE);
        remember(probe, original);
        auto owner = (HANDLE)(UINT_PTR)GetCurrentProcessId();
        winghost::cloak(probe);
        SetPropW(probe, cloak::WorkspaceMark, owner);
        RECT clipBox{100, 100, 120, 120};
        winghost::clipTo(probe, clipBox);
        SetPropW(probe, cloak::BorderMark, owner);
        recovery::restore(probe, GetCurrentProcessId());
        pump();
        HRGN afterRgn = CreateRectRgn(0, 0, 1, 1);
        int rgnKind = GetWindowRgn(probe, afterRgn);
        DeleteObject(afterRgn);
        check(!winghost::cloakedNow(probe) && rgnKind == ERROR && !GetPropW(probe, cloak::MotionMark) &&
                  !GetPropW(probe, cloak::WorkspaceMark) && !GetPropW(probe, cloak::ClipMark) && !GetPropW(probe, cloak::BorderMark),
              "watchdog restoration uncloaks, unclips and clears border markers");
    }
    DestroyWindow(probe);
    {   // Late title change on a newly opened window triggers PiP auto-float unless overridden by user ToggleFloat.
        auto pip = CreateWindowExW(0, L"NotNow.TilingFixture", L"Video Stream", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                   120, 120, 360, 220, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        check(pip != nullptr && adopt(pip) != nullptr, "late PiP fixture created and adopted");
        refresh();
        pump();
        check(find(pip) && !find(pip)->floating, "regular window starts tiled before PiP title appears");
        SetWindowTextW(pip, L"Picture in picture");
        refresh(pip);
        pump();
        check(find(pip) && find(pip)->floating && find(pip)->floatSource == whyhere::SourceClass,
              "late NAMECHANGE title to Picture in picture switches young window to floating");
        action(ToggleFloat, pip);
        pump();
        check(find(pip) && !find(pip)->floating, "manual ToggleFloat returns PiP window back to tiling");
        SetWindowTextW(pip, L"Picture-in-Picture");
        refresh(pip);
        pump();
        check(find(pip) && !find(pip)->floating, "late compat check respects manual ToggleFloat override");
        DestroyWindow(pip);
    }
    {   // Classic spatial focus/swap (Columns mode) and durable monitorKey rules work cleanly.
        auto savedMode = mode;
        auto savedSmart = smartTiling;
        auto savedRibbon = ribbonTiling;
        auto savedGroups = groupTiling;
        smartTiling = ribbonTiling = groupTiling = false;
        mode = layout::Mode::Columns;
        refresh();
        pump();
        auto leftBefore = bounds(first), rightBefore = bounds(second);
        HWND starter = leftBefore.left < rightBefore.left ? first : second;
        HWND neighbor = starter == first ? second : first;
        action(FocusRight, starter);
        check(focused[current] == neighbor, "classic spatial FocusRight moves focus to right neighbor");
        action(SwapRight, starter);
        pump();
        check(bounds(starter).left > bounds(neighbor).left, "classic spatial SwapRight swaps column slots");
        action(SwapLeft, starter);
        pump();
        rules::Rule keyRule;
        keyRule.name = L"durableMonitorTest";
        keyRule.monitorKey = monitorRegistry.key(monitor);
        auto savedOverride = find(starter)->monitorOverride;
        auto savedPref = find(starter)->preferredMonitor;
        auto savedRuleName = find(starter)->ruleName;
        auto savedRuleStamp = find(starter)->ruleStamp;
        applyRule(*find(starter), keyRule);
        check(find(starter)->monitorOverride == monitor && find(starter)->preferredMonitor == keyRule.monitorKey,
              "durable monitorKey rule resolves monitor identity cleanly");
        find(starter)->monitorOverride = savedOverride;
        find(starter)->preferredMonitor = savedPref;
        find(starter)->ruleName = savedRuleName;
        find(starter)->ruleStamp = savedRuleStamp;
        find(starter)->monitorMovePending = false;
        mode = savedMode;
        smartTiling = savedSmart;
        ribbonTiling = savedRibbon;
        groupTiling = savedGroups;
        refresh();
        pump();
    }
    refresh();
    pump();
}
