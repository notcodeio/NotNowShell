#pragma once
// Unit checks for snip_model.hpp (the screenshot tool).
#include "../src/snip_model.hpp"

template <class Check> void runSnipTests(Check check) {
    using namespace snip;
    RECT screen{0, 0, 1920, 1080};
    auto r = normalized(POINT{300, 400}, POINT{100, 50});
    check(r.left == 100 && r.top == 50 && r.right == 300 && r.bottom == 400, "snip: a selection dragged up and to the left is normalized");
    r = clampTo(RECT{-20, -5, 2000, 1100}, screen);
    check(r.left == 0 && r.top == 0 && r.right == 1920 && r.bottom == 1080, "snip: a selection is held inside the screen");

    RECT s{100, 100, 400, 300};
    check(hit(s, POINT{100, 100}, 6) == Handle::TopLeft && hit(s, POINT{402, 298}, 6) == Handle::BottomRight && hit(s, POINT{250, 98}, 6) == Handle::Top &&
              hit(s, POINT{98, 200}, 6) == Handle::Left && hit(s, POINT{250, 200}, 6) == Handle::Inside && hit(s, POINT{600, 600}, 6) == Handle::None &&
              hit(s, POINT{400, 100}, 6) == Handle::TopRight && hit(s, POINT{100, 300}, 6) == Handle::BottomLeft,
          "snip: handles, inside and outside of the selection");
    check(hit(s, POINT{250, 306}, 6) == Handle::Bottom && hit(s, POINT{406, 200}, 6) == Handle::Right && hit(s, POINT{250, 320}, 6) == Handle::None,
          "snip: edge handles reach a few pixels outside");

    auto big = resize(s, Handle::BottomRight, POINT{700, 500}, screen);
    check(big.left == 100 && big.top == 100 && big.right == 700 && big.bottom == 500, "snip: dragging a corner resizes");
    auto flip = resize(s, Handle::Left, POINT{900, 0}, screen, 10);
    check(flip.left == 390 && flip.right == 400, "snip: a handle cannot cross the opposite edge, a minimum size stays");
    auto edge = resize(s, Handle::Top, POINT{0, -50}, screen);
    check(edge.top == 0 && edge.bottom == 300, "snip: an edge handle is held inside the screen");

    auto m = moved(s, 5000, 5000, screen);
    check(m.right == 1920 && m.bottom == 1080 && width(m) == 300 && height(m) == 200, "snip: moving keeps the size and the screen");
    m = moved(s, -500, -500, screen);
    check(m.left == 0 && m.top == 0 && width(m) == 300, "snip: moving up and left stops at the corner");

    auto bar = toolbarAt(s, SIZE{420, 44}, screen, 10);
    check(bar.y == 310 && bar.x == 10, "snip: the toolbar goes under the selection, kept on the screen");
    bar = toolbarAt(RECT{100, 900, 400, 1070}, SIZE{420, 44}, screen, 10);
    check(bar.y == 900 - 10 - 44, "snip: no room below, the toolbar goes above");
    bar = toolbarAt(RECT{0, 0, 1920, 1080}, SIZE{420, 44}, screen, 10);
    check(bar.y == 1080 - 10 - 44 && bar.x == 1920 - 420 - 10, "snip: a full-screen selection carries the toolbar inside its lower edge");

    POINT barbs[2];
    arrowHead(POINT{0, 0}, POINT{100, 0}, 20, barbs);
    check(barbs[0].x < 100 && barbs[1].x < 100 && barbs[0].y == -barbs[1].y && std::abs(barbs[0].y) >= 8 && std::abs(barbs[0].y) <= 10,
          "snip: an arrow head opens backwards from the tip, symmetrically");
    arrowHead(POINT{5, 5}, POINT{5, 5}, 20, barbs);
    check(barbs[0].x == 5 && barbs[1].y == 5, "snip: a zero-length arrow has no head");

    // 4 x 4 picture: left half black, right half white
    std::vector<uint32_t> px(16);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) px[y * 4 + x] = x < 2 ? 0xFF000000u : 0xFFFFFFFFu;
    auto before = px;
    pixelate(px, 4, 4, RECT{0, 0, 4, 4}, 4);
    check(px[0] == px[15] && (px[0] & 0xFF) >= 0x7F && (px[0] & 0xFF) <= 0x80 && (px[0] >> 24) == 0xFF, "snip: a mosaic block takes the average colour");
    px = before;
    pixelate(px, 4, 4, RECT{2, 0, 4, 4}, 2);
    check(px[0] == before[0] && px[2] == 0xFFFFFFFFu && px[3] == 0xFFFFFFFFu, "snip: pixels outside the mosaic region stay");
    px = before;
    pixelate(px, 4, 4, RECT{-5, -5, 100, 100}, 100);
    check(px[5] == px[10], "snip: a mosaic region outside the picture is cut to it");

    auto part = crop(before, 4, 4, RECT{1, 1, 3, 3});
    check(part.size() == 4 && part[0] == 0xFF000000u && part[1] == 0xFFFFFFFFu, "snip: crop copies the region");
    check(crop(before, 4, 4, RECT{3, 3, 9, 9}).size() == 1 && crop(before, 4, 4, RECT{5, 5, 9, 9}).empty(), "snip: crop stays inside the picture");
    check(fileName(2026, 10, 22, 19, 30, 5) == L"Shellarchy-2026-10-22-193005.png", "snip: file name");
}
