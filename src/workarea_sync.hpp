#pragma once
// Pure per-monitor state machine replacing keepWorkArea's 2s poll and shared 4-try/11s backoff.
// Workarea writes are triggered strictly by Explorer taskbar WinEvents, WM_SETTINGCHANGE(SPI_SETWORKAREA)
// with debounce, display changes, startup, and a single post-EV_GAME stabilization window.
#include <windows.h>
#include <algorithm>

namespace workarea_sync {

enum class Trigger {
    Startup,
    SettingChange,
    ExplorerBar,
    GameExit,
    Display,
    Timer
};

inline const wchar_t* triggerName(Trigger t) {
    switch (t) {
        case Trigger::Startup: return L"startup";
        case Trigger::SettingChange: return L"settingChange";
        case Trigger::ExplorerBar: return L"explorerBar";
        case Trigger::GameExit: return L"gameExit";
        case Trigger::Display: return L"display";
        case Trigger::Timer: return L"timer";
    }
    return L"unknown";
}

struct Decision {
    bool writeNow = false;
    UINT scheduleMs = 0; // 0 = no timer needed (stop polling)
    bool enteredHoldoff = false;
    Trigger writeSource = Trigger::Timer;
};

class MonitorSync {
    Trigger pending_ = Trigger::Startup;
    ULONGLONG stabilizeUntil_ = 0;
    ULONGLONG burstStart_ = 0;
    ULONGLONG lastWriteAt_ = 0;
    int burstWrites_ = 0;
    bool paused_ = false;
    bool holdoff_ = false;
    bool confirmArmed_ = false;

public:
    static constexpr UINT DebounceMs = 220;
    static constexpr UINT DisplayDebounceMs = 150;
    static constexpr UINT StartupWindowMs = 1200;
    static constexpr UINT GameWindowMs = 1500;
    static constexpr UINT GameCheckMs = 250;
    static constexpr UINT ConfirmDelayMs = 600;
    static constexpr ULONGLONG BurstWindowMs = 5000;
    static constexpr int MaxBurstWrites = 4;

    bool isPaused() const { return paused_; }
    bool isHoldoff() const { return holdoff_; }

    void enterGame() {
        paused_ = true;
        stabilizeUntil_ = 0;
        confirmArmed_ = false;
    }

    UINT request(Trigger reason, ULONGLONG now) {
        if (reason == Trigger::GameExit) {
            paused_ = false;
            holdoff_ = false;
            burstWrites_ = 0;
            burstStart_ = 0;
            stabilizeUntil_ = now + GameWindowMs;
            confirmArmed_ = false;
            pending_ = reason;
            return GameCheckMs;
        }
        if (reason == Trigger::Display) {
            holdoff_ = false;
            burstWrites_ = 0;
            burstStart_ = 0;
            confirmArmed_ = false;
            pending_ = reason;
            return DisplayDebounceMs;
        }
        if (reason == Trigger::Startup) {
            paused_ = false;
            holdoff_ = false;
            burstWrites_ = 0;
            burstStart_ = 0;
            stabilizeUntil_ = std::max(stabilizeUntil_, now + StartupWindowMs);
            confirmArmed_ = false;
            pending_ = reason;
            return DebounceMs;
        }
        if (paused_) return 0;
        if (reason == Trigger::ExplorerBar) {
            if (holdoff_) {
                if (now - lastWriteAt_ < 2000) return 0;
                holdoff_ = false;
                burstWrites_ = 0;
                burstStart_ = 0;
            }
            pending_ = reason;
            return DebounceMs;
        }
        if (reason == Trigger::SettingChange) {
            if (holdoff_) return 0;
            pending_ = reason;
            return DebounceMs;
        }
        pending_ = reason;
        return DebounceMs;
    }

    Decision evaluate(ULONGLONG now, bool matchesWanted, bool allowImmediate = false) {
        Decision out{};
        out.writeSource = pending_;
        if (paused_) {
            stabilizeUntil_ = 0;
            confirmArmed_ = false;
            return out;
        }
        if (matchesWanted) {
            // Current work area already matches wanted: never write, and schedule at most one confirm check
            // if currently inside the single post-game or startup stabilization window.
            if (stabilizeUntil_ > now && !confirmArmed_ && now + 50 < stabilizeUntil_) {
                confirmArmed_ = true;
                out.scheduleMs = std::max<UINT>(150, (UINT)std::min<ULONGLONG>(ConfirmDelayMs, stabilizeUntil_ - now));
            } else {
                stabilizeUntil_ = 0;
                confirmArmed_ = false;
            }
            return out;
        }
        if (holdoff_ && !allowImmediate) {
            stabilizeUntil_ = 0;
            confirmArmed_ = false;
            return out;
        }
        if (!burstStart_ || now - burstStart_ > BurstWindowMs) {
            burstStart_ = now;
            burstWrites_ = 0;
        }
        if (!allowImmediate && burstWrites_ >= MaxBurstWrites) {
            holdoff_ = true;
            stabilizeUntil_ = 0;
            confirmArmed_ = false;
            out.enteredHoldoff = true;
            return out;
        }
        ++burstWrites_;
        lastWriteAt_ = now;
        out.writeNow = true;
        out.writeSource = allowImmediate ? Trigger::Startup : pending_;
        if (stabilizeUntil_ > now && !confirmArmed_) {
            confirmArmed_ = true;
            out.scheduleMs = std::max<UINT>(150, (UINT)std::min<ULONGLONG>(ConfirmDelayMs, stabilizeUntil_ - now));
        } else {
            stabilizeUntil_ = 0;
            confirmArmed_ = false;
            out.scheduleMs = 0;
        }
        return out;
    }
};

} // namespace workarea_sync
