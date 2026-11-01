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
    check(reservesWorkArea(Mode::Off)&&!reservesWorkArea(Mode::Maximized)&&!reservesWorkArea(Mode::Always),
          "native work area reserves only an always-visible panel; auto-hide never resizes a maximized app");
    Input in;
    State s;
    in.mode = Mode::Off;
    in.now = 1000;
    check(step(s, in), "auto-hide off: the panel is shown");
    in.mode = Mode::Maximized;
    check(step(s, in), "maximized mode without a maximized window: shown");
    in.maximizedInFront = true;
    check(!step(s, in), "initial maximize hides on the first event, without the pointer leave delay");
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
    for (auto mode : {Mode::Off, Mode::Maximized, Mode::Always}) {
        State full;
        Input video;
        video.mode = mode;
        video.now = 1000;
        video.pointerOverPanel = video.popupOpen = true;
        video.fullscreenInFront = true;
        check(!step(full, video), "fullscreen entry hides even a previously hovered panel or open popup");
        video.pointerOverPanel = video.popupOpen = false;
        video.pointerAtEdge = true;
        video.now += 10;
        check(!step(full, video), "fullscreen starts a fresh edge hold, including auto-hide off");
        video.now += RevealDelay;
        check(step(full, video), "fullscreen permits a deliberate edge reveal in every mode");
        video.pointerAtEdge = false;
        video.pointerOverPanel = true;
        video.now += 1000;
        check(step(full, video), "fullscreen refresh keeps the user-revealed panel under the pointer");
        video.pointerOverPanel = false;
        video.popupOpen = true;
        video.now += 1000;
        check(step(full, video), "fullscreen panel stays while its own menu is open");
        video.popupOpen = false;
        video.now += 10;
        step(full, video);
        video.now += LeaveDelay;
        check(!step(full, video), "fullscreen panel hides again after the pointer leaves");
        video.fullscreenInFront = false;
        video.now += 10;
        check(step(full, video) == (mode != Mode::Always), "leaving fullscreen resumes the configured ordinary policy");
        State game;
        Input dota;
        dota.mode = mode;
        dota.now = 1000;
        dota.fullscreenInFront = dota.gameInFront = true;
        step(game, dota);
        dota.pointerAtEdge = true;
        dota.now += 10;
        step(game, dota);
        dota.now += RevealDelay * 10;
        check(!step(game, dota), "a game's edge panning never reveals the panel");
        dota.winHeld = true;
        dota.now += 10;
        step(game, dota);
        dota.now += HoldDelay;
        check(step(game, dota), "holding Win still reveals the panel over a game");
    }
}
