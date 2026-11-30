#pragma once
#include "../src/common.hpp"
#include <string>
#include <vector>

namespace activate_tests {
struct State {
    std::vector<std::string> trace;
    bool iconic = false;
    bool allowFirst = true;
    bool allowSecond = true;
    bool uipi = false;
    bool nowFront = false;
};
inline State* state = nullptr;
} // namespace activate_tests

template <typename Check>
inline void runActivateTests(Check& check) {
    ActivateOps ops;
    ops.isIconic = [](HWND) -> bool {
        activate_tests::state->trace.push_back("isIconic");
        return activate_tests::state->iconic;
    };
    ops.restoreAsync = [](HWND) {
        activate_tests::state->trace.push_back("restoreAsync");
    };
    ops.setForeground = [](HWND) -> bool {
        activate_tests::state->trace.push_back("setForeground");
        bool first = std::count(activate_tests::state->trace.begin(), activate_tests::state->trace.end(), "setForeground") == 1;
        bool ok = first ? activate_tests::state->allowFirst : activate_tests::state->allowSecond;
        if (ok) activate_tests::state->nowFront = true;
        return ok;
    };
    ops.inFront = [](HWND) -> bool {
        activate_tests::state->trace.push_back("inFront");
        return activate_tests::state->nowFront;
    };
    ops.foreground = []() -> HWND { return (HWND)(UINT_PTR)0x2000; };
    ops.threadPid = [](HWND, DWORD*) -> DWORD { return 200; };
    ops.selfThread = []() -> DWORD { return 100; };
    ops.isHung = [](HWND) -> bool { return false; };
    ops.attach = [](DWORD, DWORD, BOOL on) -> bool {
        activate_tests::state->trace.push_back(on ? "attach+" : "attach-");
        return true;
    };
    ops.bringToTop = [](HWND) { activate_tests::state->trace.push_back("bringToTop"); };
    ops.uipiBlocked = [](HWND) -> bool { return activate_tests::state->uipi; };
    ops.switchTo = [](HWND) { activate_tests::state->trace.push_back("switchTo"); };

    auto has = [](const std::vector<std::string>& trace, const char* step) {
        return std::find(trace.begin(), trace.end(), step) != trace.end();
    };

    // 1. Non-click focus never invokes AttachThreadInput or SwitchToThisWindow even on failure/UIPI.
    {
        activate_tests::State s;
        s.iconic = true;
        s.allowFirst = false;
        s.allowSecond = false;
        s.uipi = true;
        activate_tests::state = &s;
        activateWith((HWND)(UINT_PTR)0x1000, false, ops);
        check(has(s.trace, "restoreAsync") && has(s.trace, "setForeground") && !has(s.trace, "attach+") &&
                  !has(s.trace, "switchTo"),
              "non-click activation never uses AttachThreadInput or SwitchToThisWindow");
    }

    // 2. Direct click on a normal iconic window that succeeds via SetForegroundWindow never triggers SwitchToThisWindow
    // even while ShowWindowAsync(SW_RESTORE) is still in flight (isIconic still true).
    {
        activate_tests::State s;
        s.iconic = true;
        s.allowFirst = true;
        s.uipi = false;
        activate_tests::state = &s;
        activateWith((HWND)(UINT_PTR)0x1000, true, ops);
        check(has(s.trace, "setForeground") && !has(s.trace, "attach+") && !has(s.trace, "switchTo"),
              "direct click on normal iconic window avoids SwitchToThisWindow when SetForegroundWindow succeeds");
    }

    // 3. Direct click falling back cleanly through AttachThreadInput + BringWindowToTop without SwitchToThisWindow.
    {
        activate_tests::State s;
        s.allowFirst = false;
        s.allowSecond = true;
        activate_tests::state = &s;
        activateWith((HWND)(UINT_PTR)0x1000, true, ops);
        check(has(s.trace, "attach+") && has(s.trace, "bringToTop") && has(s.trace, "attach-") &&
                  !has(s.trace, "switchTo"),
              "direct click stops after AttachThreadInput succeeds without SwitchToThisWindow");
    }

    // 4. Direct click invokes SwitchToThisWindow strictly as final fallback when SetForegroundWindow + AttachThreadInput fail.
    {
        activate_tests::State s;
        s.allowFirst = false;
        s.allowSecond = false;
        activate_tests::state = &s;
        activateWith((HWND)(UINT_PTR)0x1000, true, ops);
        check(!s.trace.empty() && s.trace.back() == "switchTo" && has(s.trace, "attach+") && has(s.trace, "bringToTop"),
              "SwitchToThisWindow runs strictly last after SetForegroundWindow and AttachThreadInput fail");
    }

    // 5. Direct click rescues an elevated iconic window (UIPI drops async SW_RESTORE) via SwitchToThisWindow last.
    {
        activate_tests::State s;
        s.iconic = true;
        s.allowFirst = true;
        s.uipi = true;
        activate_tests::state = &s;
        activateWith((HWND)(UINT_PTR)0x1000, true, ops);
        check(!s.trace.empty() && s.trace.back() == "switchTo",
              "SwitchToThisWindow still rescues UIPI-blocked iconic windows on direct click");
    }
    activate_tests::state = nullptr;
}
