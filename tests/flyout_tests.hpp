#pragma once
// Unit checks for flyout_frame.hpp: where the flyout processes (network/power, mixer, quick settings) stand and slide.
// The expected numbers restate the rules the three windows each had before they shared this code.
#include "../src/flyout_frame.hpp"

template <class Check> void runFlyoutTests(Check check) {
    using namespace flyouts;
    const int dpi = 144, width = 540; // 150 %: margin 18, gap 9, slide 12 px
    const RECT screen{0, 0, 3840, 2160}, topWork{0, 87, 3840, 2160}, bottomWork{0, 0, 3840, 2073};
    auto same = [](const RECT& a, const RECT& b) { return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom; };

    auto top = place(L"top", topWork, true, POINT{3400, 90}, screen, topWork, width, dpi);
    check(top.anchoredTop && !top.side && top.x == 3130 && top.y == 99, "flyout hangs under the panel button, centred on it");
    check(same(frame(top, 1.f, width, 400, 400, dpi), RECT{3130, 99, 3670, 499}), "an open flyout stands at rest");
    check(same(frame(top, 0.f, width, 400, 400, dpi), RECT{3130, 87, 3670, 487}), "a top flyout starts 8 px (scaled) up, towards the panel");
    auto edge = place(L"top", topWork, true, POINT{3830, 90}, screen, topWork, width, dpi);
    check(edge.x == 3840 - width - 18, "a flyout of a button at the screen edge is kept on the screen");

    auto bottom = place(L"bottom", bottomWork, true, POINT{3400, 2070}, screen, bottomWork, width, dpi);
    check(!bottom.anchoredTop && bottom.y == 2061, "above a bottom panel the anchor is the card's bottom edge");
    check(same(frame(bottom, 1.f, width, 400, 400, dpi), RECT{3130, 1661, 3670, 2061}), "a bottom flyout grows upwards from its anchor");
    check(frame(bottom, 0.f, width, 400, 400, dpi).top == 1673, "a bottom flyout starts lower, towards the panel");

    const RECT rightWork{0, 0, 3780, 2160}, leftWork{60, 0, 3840, 2160};
    auto right = place(L"right", rightWork, true, POINT{3780, 500}, screen, rightWork, width, dpi);
    check(right.side && !right.sideLeft && right.x == 3780 - width - 9 && right.sideTop == 458, "beside a right panel the flyout opens next to the bar, level with the button");
    check(same(frame(right, 1.f, width, 400, 400, dpi), RECT{3231, 458, 3771, 858}), "a side flyout stands level with its button");
    check(frame(right, 0.f, width, 400, 400, dpi).left == 3243, "a right-side flyout slides in from the panel side");
    check(frame(right, 1.f, width, 100, 2000, dpi).top == 2160 - 18 - 2000, "a side flyout keeps its final height inside the work area while it grows");
    auto left = place(L"left", leftWork, true, POINT{60, 500}, screen, leftWork, width, dpi);
    check(left.side && left.sideLeft && left.x == 69 && frame(left, 0.f, width, 400, 400, dpi).left == 57, "a left-side flyout opens right of the bar and slides from it");

    auto loose = place(L"top", topWork, false, POINT{}, RECT{}, RECT{}, width, dpi);
    check(!loose.side && loose.x == 3840 - width - 18 && loose.y == 87 + 18, "without an anchor the flyout stands in the corner of the work area");

    RECT clock{3720, 470, 3780, 530};
    auto rest = frame(right, 1.f, width, 400, 400, dpi);
    check(same(grow(clock, rest, 0.f), clock), "a calendar starts on the clock rectangle");
    check(same(grow(clock, rest, 1.f), rest), "a calendar ends where an open flyout already stands");
    auto half = grow(clock, rest, 0.5f);
    int halfMid = (half.left + half.right) / 2, restMid = (rest.left + rest.right) / 2, clockMid = (clock.left + clock.right) / 2;
    check(halfMid != restMid && std::abs(halfMid - clockMid) < std::abs(restMid - clockMid), "halfway the calendar is closer to the clock than to the middle of the card");
    auto topRest = frame(top, 1.f, width, 400, 400, dpi);
    RECT topClock{3360, 20, 3480, 87};
    auto topHalf = grow(topClock, topRest, 0.5f);
    int topHalfY = (topHalf.top + topHalf.bottom) / 2, topRestY = (topRest.top + topRest.bottom) / 2, topClockY = (topClock.top + topClock.bottom) / 2;
    check(topHalfY != topRestY && std::abs(topHalfY - topClockY) < std::abs(topRestY - topClockY), "under a top panel the calendar grows down from the clock, not out of the card's centre");
}
