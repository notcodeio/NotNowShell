#pragma once
// Unit checks for fullscreen_shift.hpp: which windows are fullscreen games put back one panel band away, and how far.
#include "../src/fullscreen_shift.hpp"

template <class Check> void runFullscreenShiftTests(Check check) {
    using fullshift::offset;
    RECT monitor{0, 0, 3840, 2160}, top{0, 48, 3840, 2160}, left{64, 0, 3840, 2160}, bottom{0, 0, 3840, 2112};
    int dx = 0, dy = 0;
    check(offset({0, 48, 3840, 2208}, monitor, top, dx, dy) && dx == 0 && dy == -48,
          "fullscreen shift: a monitor-sized window restored under a top panel goes back up by the band");
    check(offset({64, 0, 3904, 2160}, monitor, left, dx, dy) && dx == -64 && dy == 0,
          "fullscreen shift: under a left panel it goes back left by the band");
    check(!offset({0, 0, 3840, 2160}, monitor, top, dx, dy), "fullscreen shift: a window already over the monitor is left alone");
    check(!offset({0, 0, 3840, 2112}, monitor, bottom, dx, dy),
          "fullscreen shift: a bottom panel does not move the work-area corner: nothing to correct");
    check(!offset({0, 48, 3840, 2160}, monitor, top, dx, dy),
          "fullscreen shift: a window as large as the work area (a maximized-like tile) is not a shifted game");
    check(!offset({0, 48, 2560, 1488}, monitor, top, dx, dy), "fullscreen shift: a smaller window at the work-area corner is left alone");
    check(!offset({0, 20, 3840, 2180}, monitor, top, dx, dy),
          "fullscreen shift: a monitor-sized window at another offset is not the restore shift");
    RECT second{3840, 0, 5760, 1080}, secondWork{3840, 32, 5760, 1080};
    check(offset({3840, 32, 5760, 1112}, second, secondWork, dx, dy) && dx == 0 && dy == -32,
          "fullscreen shift: a second monitor uses its own corner");
    RECT negative{-1920, -200, 0, 880}, negativeWork{-1920, -160, 0, 880};
    check(offset({-1920, -160, 0, 920}, negative, negativeWork, dx, dy) && dx == 0 && dy == -40,
          "fullscreen shift: a monitor at negative coordinates works the same");
}
