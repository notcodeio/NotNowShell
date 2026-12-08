#pragma once
#include "../src/workarea_sync.hpp"
#include "../src/taskbar.hpp"
#include <string>

template <typename Check>
inline void runWorkAreaSyncTests(Check& check) {
    // 1. No write when work area already matches wanted; Timer stays stopped.
    {
        workarea_sync::MonitorSync sync;
        auto d = sync.evaluate(1000, true, true);
        check(!d.writeNow && d.scheduleMs == 0 && !d.enteredHoldoff,
              "workarea sync writes nothing and arms no timer when area already matches");
    }

    // 2. Startup + stabilization window confirms at most once cleanly then stops polling.
    {
        workarea_sync::MonitorSync sync;
        sync.request(workarea_sync::Trigger::Startup, 100);
        auto d1 = sync.evaluate(100, false, true);
        check(d1.writeNow && d1.scheduleMs > 0 && !d1.enteredHoldoff,
              "startup mismatch writes once immediately and schedules startup settle verify");
        auto d2 = sync.evaluate(100 + d1.scheduleMs, true, false);
        check(!d2.writeNow && d2.scheduleMs == 0,
              "startup confirm stops Timer 5 once work area holds");
    }

    // 3. SPI_SETWORKAREA setting change debounces bursts and stops loop echoes via holdoff without 2s poll.
    {
        workarea_sync::MonitorSync sync;
        UINT delay = sync.request(workarea_sync::Trigger::SettingChange, 2000);
        check(delay == workarea_sync::MonitorSync::DebounceMs, "WM_SETTINGCHANGE uses debounce delay");
        auto ok = sync.evaluate(2000 + delay, true, false);
        check(!ok.writeNow && ok.scheduleMs == 0,
              "matching area on SettingChange causes zero writes and zero ongoing timers");

        // Adversarial external program resetting repeatedly within burst window hits holdoff after MaxBurstWrites.
        ULONGLONG t = 3000;
        for (int i = 0; i < workarea_sync::MonitorSync::MaxBurstWrites; ++i) {
            UINT w = sync.request(workarea_sync::Trigger::SettingChange, t);
            check(w > 0, "pre-holdoff SettingChange arms debounced check");
            t += w;
            auto d = sync.evaluate(t, false, false);
            check(d.writeNow && !d.enteredHoldoff, "bounded writes succeed before burst limit");
        }
        UINT blocked = sync.request(workarea_sync::Trigger::SettingChange, t + 50);
        auto hold = sync.evaluate(t + 50 + blocked, false, false);
        check(hold.enteredHoldoff && !hold.writeNow && hold.scheduleMs == 0,
              "continuous mismatch loop enters event-gated holdoff instead of 2s polling");
        check(sync.isHoldoff() && sync.request(workarea_sync::Trigger::SettingChange, t + 100) == 0,
              "SettingChange echoes are suppressed during holdoff");

        // Fresh Explorer taskbar event after 2s cooldown exits holdoff cleanly.
        UINT expDelay = sync.request(workarea_sync::Trigger::ExplorerBar, t + 2500);
        check(expDelay == workarea_sync::MonitorSync::DebounceMs && !sync.isHoldoff(),
              "Explorer taskbar WinEvent clears holdoff after cooldown");
        auto recovered = sync.evaluate(t + 2500 + expDelay, false, false);
        check(recovered.writeNow && recovered.writeSource == workarea_sync::Trigger::ExplorerBar,
              "Explorer taskbar recovery writes once with ExplorerBar trigger");
    }

    // 4. EV_GAME enter cancels timers and pauses writes; EV_GAME exit opens a single stabilization window.
    {
        workarea_sync::MonitorSync sync;
        sync.enterGame();
        check(sync.isPaused() && sync.request(workarea_sync::Trigger::SettingChange, 10000) == 0 &&
                  sync.request(workarea_sync::Trigger::ExplorerBar, 10000) == 0,
              "game mode pauses work area requests");

        UINT exitDelay = sync.request(workarea_sync::Trigger::GameExit, 20000);
        check(!sync.isPaused() && exitDelay == workarea_sync::MonitorSync::GameCheckMs,
              "EV_GAME exit schedules debounced stabilization check");
        auto first = sync.evaluate(20000 + exitDelay, true, false);
        check(!first.writeNow && first.scheduleMs > 0,
              "EV_GAME stabilization schedules single follow-up verify within window");
        auto second = sync.evaluate(20000 + exitDelay + first.scheduleMs, false, false);
        check(second.writeNow && second.scheduleMs == 0 && second.writeSource == workarea_sync::Trigger::GameExit,
              "EV_GAME follow-up repairs late reset once and closes stabilization window");
    }

    // 5. taskbar::ensureState sets and verifies flags in fake store cleanly.
    {
        wchar_t tempDir[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tempDir);
        std::wstring fake = std::wstring(tempDir) + L"notnow-taskbar-sync-" + std::to_wstring(GetCurrentProcessId()) + L".ini";
        DeleteFileW(fake.c_str());
        SetEnvironmentVariableW(L"NOTNOW_FAKE_TASKBAR", fake.c_str());
        check(taskbar::ensureState(3) && taskbar::state() == 3, "ensureState sets ABS_AUTOHIDE | ABS_ALWAYSONTOP");
        check(taskbar::ensureState(2) && taskbar::state() == 2, "ensureState restores original ABS_ALWAYSONTOP cleanly");
        SetEnvironmentVariableW(L"NOTNOW_FAKE_TASKBAR", nullptr);
        DeleteFileW(fake.c_str());
    }
}
