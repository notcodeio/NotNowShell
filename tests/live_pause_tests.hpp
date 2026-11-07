#pragma once
// Unit checks for live_pause.hpp: how much of a monitor the windows hide, and when Wallpaper Engine is paused and played.
#include "../src/live_pause.hpp"

template <class Check> void runLivePauseTests(Check check) {
    using namespace livepause;
    RECT work{0, 48, 3840, 2160}, screen{0, 0, 3840, 2160};
    check(coverage({}, work) == 0, "no windows hide nothing");
    check(coverage({screen}, work) > .999, "a window over the whole screen hides all of it");
    std::vector<RECT> tiles{{15, 63, 1912, 2145}, {1927, 63, 3825, 2145}}; // two master/stack tiles with 15 px gaps (the owner's layout)
    double two = coverage(tiles, work);
    check(two > .95, "two tiles with 15 px gaps count as covering the work area (thin gaps do not matter)");
    check(coverage({RECT{0, 48, 1920, 2160}}, work) > .49 && coverage({RECT{0, 48, 1920, 2160}}, work) < .51, "a window over half the screen hides half");
    check(coverage({RECT{-3000, -3000, -2000, -2000}}, work) == 0, "a window elsewhere hides nothing here");
    check(coverage(tiles, RECT{0, 0, 0, 0}) == 0, "an empty monitor area is never covered");

    Decider d;
    check(d.step(true, true, false, .95) == Act::None, "one covered second is not enough");
    check(d.step(true, true, false, .95) == Act::Pause && d.pausedByUs, "two covered seconds pause the wallpaper");
    bool quiet = true;
    for (int i = 1; i < RepeatTicks; ++i) quiet &= d.step(true, true, false, .92) == Act::None;
    check(quiet, "nothing is sent while the windows keep covering");
    check(d.step(true, true, false, .92) == Act::Pause, "the pause is sent again every 30 seconds");
    check(d.step(true, true, false, .92, true) == Act::Pause && d.step(true, true, false, .92) == Act::None,
          "a sleeping service that wakes after 30 s sends the pause again at once");
    check(d.step(true, true, false, .88) == Act::None && d.pausedByUs, "between 86 and 90 % the pause stays (no flapping)");
    check(d.step(true, true, false, .70) == Act::Play && !d.pausedByUs, "uncovered desktop plays the wallpaper at once");
    check(d.step(true, true, false, .70) == Act::None, "playing again sends nothing more");
    Decider flap;
    flap.step(true, true, false, .95);
    check(flap.step(true, true, false, .50) == Act::None && flap.step(true, true, false, .95) == Act::None, "a covered second between uncovered ones does not count");
    Decider paused;
    paused.step(true, true, false, .95);
    paused.step(true, true, false, .95);
    check(paused.step(true, false, false, .95) == Act::Play && !paused.pausedByUs, "turning the option off while paused plays the wallpaper");
    Decider gone;
    gone.step(true, true, false, .95);
    gone.step(true, true, false, .95);
    check(gone.step(false, true, false, 0) == Act::None && !gone.pausedByUs, "an engine that ended needs no play");
    Decider game;
    check(game.step(true, true, true, .99) == Act::None && game.step(true, true, true, .99) == Act::None && !game.pausedByUs, "a fullscreen game in front changes nothing");
    Decider own;
    own.step(true, true, false, .95);
    own.step(true, true, false, .95);
    check(own.step(true, true, true, .0) == Act::None && own.pausedByUs, "a game in front leaves our pause as it is");
    Decider disabled;
    check(disabled.step(true, false, false, 1.0) == Act::None && disabled.step(true, false, false, 1.0) == Act::None, "livePause=off never pauses");
}
