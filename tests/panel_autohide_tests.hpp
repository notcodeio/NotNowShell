#pragma once
// Unit checks for panel_autohide.hpp: when the panel hides, comes back on demand and hides again.
#include "../src/panel_autohide.hpp"

template <class Check> void runPanelAutoHideTests(Check check) {
    using namespace autohide;
    check(parse(L"maximized") == Mode::Maximized && parse(L"ALWAYS") == Mode::Always && parse(L"") == Mode::Off &&
              parse(L"nonsense") == Mode::Off,
          "auto-hide: modes parse, anything unknown is off");
    check(reservesBand(Mode::Off) && reservesBand(Mode::Maximized) && !reservesBand(Mode::Always),
          "auto-hide: only the always mode gives the band back to the windows");
    Input in;
    State s;
    in.mode = Mode::Off;
    in.now = 1000;
    check(step(s, in), "auto-hide off: the panel is shown");
    in.mode = Mode::Maximized;
    check(step(s, in), "maximized mode without a maximized window: shown");
    in.maximizedInFront = true;
    check(step(s, in), "a window was just maximized: the panel stays for the leave delay");
    in.now += LeaveDelay - 1;
    check(step(s, in), "still shown just before the leave delay");
    in.now += 1;
    check(!step(s, in), "hidden once the leave delay passed");
    in.pointerAtEdge = true;
    in.now += 10;
    check(!step(s, in), "pointer at the edge: not shown before the reveal delay");
    in.now += RevealDelay;
    check(step(s, in), "pointer pressed against the edge for the reveal delay: shown");
    in.pointerAtEdge = false;
    in.pointerOverPanel = true;
    in.now += 5000;
    check(step(s, in), "shown while the pointer is on the panel");
    in.pointerOverPanel = false;
    in.popupOpen = true;
    in.now += 5000;
    check(step(s, in), "shown while a menu from the panel is open");
    in.popupOpen = false;
    in.now += 10;
    check(step(s, in), "pointer left: stays for the leave delay");
    in.now += LeaveDelay;
    check(!step(s, in), "pointer left for the leave delay: hidden again");
    in.pointerAtEdge = true;
    in.now += 10;
    step(s, in);
    in.pointerAtEdge = false;
    in.now += RevealDelay;
    check(!step(s, in), "a pointer that only brushed the edge does not reveal it");
    in.winHeld = true;
    in.now += 10;
    check(!step(s, in), "Win just pressed: not yet");
    in.now += HoldDelay;
    check(step(s, in), "Win held for the hold delay: shown");
    in.winHeld = false;
    in.now += 10;
    step(s, in);
    in.now += LeaveDelay;
    check(!step(s, in), "Win released: hidden again after the leave delay");
    in.maximizedInFront = false;
    in.now += 10;
    check(step(s, in), "maximized mode: the window restored or another one in front, shown at once");
    in.mode = Mode::Always;
    in.now += 10;
    step(s, in);
    in.now += LeaveDelay;
    check(!step(s, in), "always mode: hidden without a maximized window");
    in.mode = Mode::Off;
    in.now += 10;
    check(step(s, in), "switching auto-hide off shows the panel at once");
}
