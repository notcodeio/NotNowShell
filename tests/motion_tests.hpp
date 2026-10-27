#pragma once
// Unit checks for motion.hpp (popup curve, tiling glides) and wallpaper_model.hpp (picture choice, sizing, cache, crossfade).
#include "../src/motion.hpp"
#include "../src/wallpaper_model.hpp"
#include <cmath>

template <class Check> void runMotionTests(Check check) {
    using namespace motion;
    // ---- curve and speeds
    check(ease(0.f) == 0.f && ease(1.f) == 1.f && ease(-1.f) == 0.f && ease(2.f) == 1.f, "motion curve is clamped to 0..1");
    check(ease(.5f) > .5f && ease(.2f) < ease(.4f), "motion curve eases out and rises");
    for (int count : {1, 6, 12, 13, 14, 20, 256}) {
        bool complete = true, monotone = true;
        for (int index = 0; index < count; ++index) {
            complete &= staggerProgress(0, index) == 0 && staggerProgress(1, index) == 1;
            float previous = 0;
            for (int frame = 0; frame <= 100; ++frame) {
                float current = staggerProgress(frame / 100.f, index);
                monotone &= current >= previous && current <= 1;
                previous = current;
            }
        }
        check(complete && monotone, "every staggered item appears completely, including long drawers");
    }
    check(Open > Close && Open == Base && Fast <= Base && Base <= Slow, "popups open slower than they close");
    check(Slide >= 6.f && Slide <= 10.f, "popup slide is within 6..10 px");
    check(TileMinMs >= 120 && TileMaxMs <= 180, "tiling glide is 120..180 ms");
    // ---- press: one rule for every clickable element
    check(PressTime > 0.f && PressTime <= Fast / 2, "a press is quicker than a hover");
    check(PressScale >= .02f && PressScale <= .04f, "a held element shrinks by 2..4 %");
    check(PressDark > 0.f && PressDark <= .2f, "a held element darkens a little");
    float held = 0.f;
    bool pressMoving = pressStep(held, true, PressTime / 2);
    check(pressMoving && std::fabs(held - .5f) < .001f, "press goes down at the Press speed");
    pressStep(held, true, 1.f);
    check(held == 1.f && !pressStep(held, true, .1f), "press stops at 1 while held");
    pressStep(held, false, PressTime / 2);
    check(std::fabs(held - .5f) < .001f, "press comes back at the same speed");
    pressStep(held, false, 1.f);
    check(held == 0.f && !pressStep(held, false, .1f), "press stops at 0 when let go");
    float instant = 0.f;
    check(!pressStep(instant, true, .001f, true) && instant == 1.f, "reduced motion presses at once");
    check(!pressStep(instant, false, .001f, true) && instant == 0.f, "reduced motion lets go at once");
    check(pressDark(0.f) == 0.f && pressDark(1.f) == PressDark && pressDark(2.f) == PressDark && pressDark(-1.f) == 0.f, "press darkness is clamped");
    check(pressInset(300.f, 40.f, 1.f) == 40.f * PressScale / 2.f, "a held row shrinks by the scale of its smaller side");
    check(pressInset(1000.f, 1000.f, 1.f) == PressMaxShrink && pressInset(1000.f, 1000.f, 1.f, 2.f) == 2 * PressMaxShrink, "a big element shrinks at most 4 px, scaled by DPI");
    check(pressInset(100.f, 100.f, 0.f) == 0.f && pressInset(100.f, 100.f, .5f) == .5f * pressInset(100.f, 100.f, 1.f), "the shrink follows the amount");
    Press tracker;
    check(!tracker.active() && tracker.of(3) == 0.f && !tracker.step(.1f), "an idle press tracker does nothing");
    tracker.down(3);
    check(tracker.held && tracker.of(3) == 0.f && tracker.of(4) == 0.f, "a press starts at zero, for its own element only");
    check(tracker.step(PressTime / 2) && tracker.of(3) > .49f && tracker.of(4) == 0.f, "only the held element grows");
    tracker.up();
    check(tracker.active() && tracker.of(3) > 0.f, "a released press fades out before the key is dropped");
    tracker.step(1.f);
    check(!tracker.active() && tracker.key == Press::None && tracker.of(3) == 0.f, "a faded press forgets its element");
    tracker.down(-2); // negative keys name elements too (reset button, back arrow)
    tracker.step(1.f);
    check(tracker.of(-2) == 1.f, "a negative key can be held");
    tracker.down(5); // the pointer moved to another element: the new one starts from zero
    check(tracker.key == 5 && tracker.of(5) == 0.f && tracker.of(-2) == 0.f, "a new element takes over the tracker");
    tracker.up();
    tracker.step(1.f, true);
    check(!tracker.active(), "reduced motion drops a released press at once");
    // ---- popups
    check(popupProgress(1000, 0, false, 1000) == 0.f && popupProgress(1000, 0, false, 1000 + Open * 1000.0 + 1) == 1.f, "popup opens in Open");
    check(popupVisible(1000, 0, false, 5000) == 1.f, "an opened popup stays fully visible");
    float half = popupProgress(1000, 0, false, 1000 + Open * 500);
    check(std::fabs(half - .5f) < .01f, "popup progress is linear in time before the curve");
    // interrupting an opening popup: closing continues from the value reached instead of jumping to 1
    double opened = 1000, closingAt = 1000 + Open * 500;
    float atClose = popupVisible(opened, closingAt, true, closingAt);
    check(std::fabs(atClose - popupVisible(opened, 0, false, closingAt)) < .001f, "closing starts at the visible amount already reached");
    check(popupVisible(opened, closingAt, true, closingAt + 5) < atClose, "closing a popup lowers it");
    check(popupGone(opened, closingAt, true, closingAt + 1000) && !popupGone(opened, closingAt, true, closingAt), "popup is gone after the close time");
    // a popup closed after it fully opened takes exactly Close
    check(std::fabs(popupProgress(0, 1000, true, 1000 + Close * 500) - .5f) < .01f && popupProgress(0, 1000, true, 1000 + Close * 1000.0 + 1) == 0.f,
          "a full close takes Close");
    // a half-open popup closes in half the time
    check(popupProgress(0, Open * 500, true, Open * 500 + Close * 500) <= .0001f, "a half-open popup closes in half the time");
    check(popupMoving(0, 0, true, 5000) && popupMoving(0, 0, false, 10) && !popupMoving(0, 0, false, 5000), "popup frames run only while moving");
    check(popupOffset(1.f, 1.f) == 0.f && popupOffset(0.f, 1.f) == Slide && popupOffset(0.f, 2.f) == 2 * Slide, "popup slide scales with DPI");
    check(popupOffset(2.f, 1.f) == 0.f && popupOffset(-1.f, 1.f) == Slide, "popup slide is clamped");
    float progress = 0.f;
    bool moving = popupStep(progress, true, .09f);
    check(moving && std::fabs(progress - .5f) < .001f, "popup step opens at the Open speed");
    popupStep(progress, true, 1.f);
    check(progress == 1.f && !popupStep(progress, true, .1f), "popup step stops at 1");
    popupStep(progress, false, Close / 2);
    check(std::fabs(progress - .5f) < .001f, "popup step closes at the Close speed");
    popupStep(progress, false, 1.f, false);
    check(progress == 0.f, "popup step stops at 0");
    progress = .3f;
    check(!popupStep(progress, true, .01f, true) && progress == 1.f, "reduced motion opens at once");
    // ---- tiling glides
    Edges a{0, 0, 100, 100}, b{200, 0, 300, 100};
    check(distance(a, b) == 200 && distance(a, a) == 0, "edge distance is the largest edge shift");
    check(tileDuration(0) == TileMinMs && tileDuration(600) == TileMaxMs && tileDuration(5000) == TileMaxMs && tileDuration(300) > TileMinMs &&
              tileDuration(300) < TileMaxMs,
          "glide duration grows with the distance within 120..180 ms");
    check(blendEdges(a, b, 0.f) == a && blendEdges(a, b, 1.f) == b && blendEdges(a, b, .5f).left == 100, "edges blend linearly");
    // A reversal changes only the target, never the displayed coordinate at that moment.
    for (float part : {.25f,.5f,.75f}) {
        DirectedSlide slide;
        slide.begin(0.f,1.f,0,Close);
        double at = part * Close * 1000;
        float visible = slide.value(at);
        slide.begin(visible,0.f,at,Open);
        check(std::fabs(slide.value(at)-visible)<.000001f,"panel reversal preserves its displayed offset exactly");
        check(slide.value(at+1)<=visible && slide.value(at+1000)==0.f,"reversed panel moves towards the new endpoint");
        float redirected=slide.value(at+4);
        slide.begin(redirected,1.f,at+4,Close);
        check(std::fabs(slide.value(at+4)-redirected)<.000001f,"a second reversal remains continuous");
    }
    DirectedSlide instantSlide;
    instantSlide.begin(.5f,0.f,100,0);
    check(instantSlide.value(100)==0.f&&!instantSlide.moving(100),"zero-duration panel slide reaches the exact endpoint");
    TileMotion cohort;
    TilePolicy wholeLayout;
    bool together=true;
    for(uintptr_t id=1;id<=20;++id)together&=cohort.begin(id,a,b,0,wholeLayout);
    check(together&&cohort.count()==20,"the default animation budget includes all twenty layout windows");
    TileMotion tiles;
    TilePolicy policy;
    check(tiles.begin(1, a, b, 0, policy) && tiles.active(1) && tiles.count() == 1, "a glide starts");
    check(tiles.headingTo(1, b) && !tiles.headingTo(1, a), "the glide knows its target");
    auto early = tiles.sample(10);
    check(early.size() == 1 && !early[0].done && early[0].at.left > 0 && early[0].at.left < 200, "a glide in progress is between the rectangles");
    check(early[0].to == b, "every frame carries the target (a window that cannot follow resizes once and only moves)");
    auto mid = tiles.sample(tileDuration(200) / 2);
    check(mid.size() == 1 && mid[0].at.left > 100 && mid[0].at.left < 200, "the curve is ahead of linear at half time");
    auto end = tiles.sample(tileDuration(200) + 1);
    check(end.size() == 1 && end[0].done && end[0].at == b && tiles.empty(), "a glide ends exactly on the target and is dropped");
    check(tiles.sample(1000).empty(), "finished glides report nothing more");
    // interruption: a new target continues from the window's current position
    tiles.begin(1, a, b, 0, policy);
    auto flying = tiles.sample(40)[0].at;
    Edges c{0, 200, 100, 300};
    check(tiles.begin(1, flying, c, 40, policy) && tiles.count() == 1 && tiles.headingTo(1, c), "a new target replaces the running glide");
    check(tiles.sample(40)[0].at == flying, "the redirected glide starts where the window is");
    // limits and switches
    TileMotion limited;
    TilePolicy two;
    two.limit = 2;
    check(limited.begin(1, a, b, 0, two) && limited.begin(2, a, b, 0, two) && !limited.begin(3, a, b, 0, two) && limited.count() == 2,
          "only `limit` windows glide at once; the next one jumps");
    check(limited.begin(1, a, c, 5, two) && limited.count() == 2, "redirecting a running glide does not need a free slot");
    TilePolicy off;
    off.enabled = false;
    check(!limited.begin(1, a, b, 0, off) && !limited.active(1), "motion off moves at once and drops the glide");
    TileMotion small;
    check(!small.begin(1, a, Edges{1, 1, 101, 101}, 0, policy), "a shift of 1 px is not animated");
    check(small.begin(1, a, Edges{NoticeablePx, 0, 100 + NoticeablePx, 100}, 0, policy), "a shift of 3 px is animated");
    TilePolicy zero;
    zero.limit = 0;
    check(!TileMotion().begin(1, a, b, 0, zero), "limit 0 disables gliding");
    TileMotion many;
    for (uintptr_t id = 1; id <= 3; ++id) many.begin(id, a, b, 0, policy);
    many.cancel(2);
    check(many.count() == 2 && !many.active(2), "a glide can be cancelled (window under the pointer, hidden window)");
    many.clear();
    check(many.empty(), "clear drops every glide");
    TileCost cost;
    cost.add(1.0, 3);
    cost.add(3.0, 2);
    check(cost.frames == 2 && cost.moves == 5 && std::fabs(cost.averageMs() - 2.0) < 1e-9 && cost.worstMs == 3.0, "glide cost counters");

    // ---- wallpapers
    using namespace wallpaper;
    check(parseFit(L"fit") == Fit::Fit && parseFit(L"stretch") == Fit::Stretch && parseFit(L"center") == Fit::Center &&
              parseFit(L"fill") == Fit::Fill && parseFit(L"nonsense") == Fit::Fill,
          "wallpaper fit modes");
    std::vector<std::wstring> per(9);
    per[1] = L"two.jpg";
    check(pick(per, L"all.jpg", 1) == L"two.jpg" && pick(per, L"all.jpg", 0) == L"all.jpg" && pick(per, L"", 3).empty() &&
              pick(per, L"all.jpg", 20) == L"all.jpg" && pick(per, L"all.jpg", -1) == L"all.jpg",
          "a workspace takes its own wallpaper, else the default, else Windows' wallpaper");
    Size monitor{2560, 1440};
    auto big = decodeSize({7680, 4320}, monitor, Fit::Fill);
    check(big.w == 2560 && big.h == 1440, "a large picture is shrunk to the monitor");
    auto small4 = decodeSize({1280, 720}, monitor, Fit::Fill);
    check(small4.w == 1280 && small4.h == 720, "a small picture is not enlarged when decoding");
    auto tall = decodeSize({3000, 6000}, monitor, Fit::Fill);
    check(tall.w == 2560 && tall.h == 5120, "fill decodes enough to cover both axes");
    auto contain = decodeSize({3000, 6000}, monitor, Fit::Fit);
    check(contain.w == 720 && contain.h == 1440, "fit decodes the whole picture inside the monitor");
    check(decodeSize({0, 10}, monitor, Fit::Fill).w == 0, "an empty picture gives no size");
    auto filled = place({2560, 5120}, monitor, Fit::Fill);
    check(filled.w == 2560 && filled.h == 5120 && filled.x == 0 && filled.y == (1440 - 5120) / 2.f, "fill centres and crops the overhang");
    auto fitted = place({720, 1440}, monitor, Fit::Fit);
    check(fitted.h == 1440 && fitted.w == 720 && fitted.x == (2560 - 720) / 2.f, "fit centres the whole picture");
    auto stretched = place({100, 100}, monitor, Fit::Stretch);
    check(stretched.w == 2560 && stretched.h == 1440 && stretched.x == 0, "stretch covers the monitor");
    auto centred = place({800, 600}, monitor, Fit::Center);
    check(centred.w == 800 && centred.h == 600 && centred.x == 880, "center keeps the pixel size");
    Lru lru(3);
    check(lru.touch(L"a").empty() && lru.touch(L"b").empty() && lru.touch(L"c").empty() && lru.size() == 3, "cache holds three pictures");
    auto dropped = lru.touch(L"d");
    check(dropped.size() == 1 && dropped[0] == L"a" && !lru.has(L"a") && lru.has(L"d"), "the least recently used picture is dropped");
    lru.touch(L"b");
    dropped = lru.touch(L"e");
    check(dropped.size() == 1 && dropped[0] == L"c" && lru.has(L"b"), "touching a picture keeps it");
    lru.drop(L"b");
    check(!lru.has(L"b") && lru.size() == 2, "a picture can be removed from the cache");
    // crossfade
    Fade fade;
    check(!fade.moving() && fade.coverage() == 0.f, "no wallpaper at start");
    fade.show(0);
    check(fade.moving() && fade.coverage() == 0.f && fade.frontDraw() == 1.f, "first wallpaper fades in over Windows' wallpaper");
    fade.step(WallpaperFade, false);
    check(!fade.moving() && fade.coverage() == 1.f && fade.front == 0 && fade.back == -1, "the fade ends fully shown");
    fade.show(1);
    check(fade.back == 0 && fade.front == 1 && fade.coverage() == 1.f && fade.frontDraw() == 0.f, "switching crossfades two pictures");
    fade.step(WallpaperFade / 2, false);
    check(fade.frontDraw() > .5f && fade.frontDraw() < 1.f && fade.moving(), "the crossfade is partway");
    fade.show(2); // interrupted after more than half: the new front covers the old front
    check(fade.back == 1 && fade.front == 2 && fade.amount == 0.f, "an interrupted fade keeps the more visible picture below");
    fade.step(1.f, false);
    check(!fade.moving() && fade.back == -1 && fade.front == 2, "the interrupted fade completes");
    fade.show(-1);
    check(fade.back == 2 && fade.front == -1, "no wallpaper on the next workspace");
    fade.step(WallpaperFade / 2, false);
    check(fade.coverage() > 0.f && fade.coverage() < 1.f, "fading back to Windows' wallpaper lowers the coverage");
    fade.step(1.f, false);
    check(fade.coverage() == 0.f && !fade.moving(), "Windows' wallpaper shows again");
    Fade slow;
    slow.show(0);
    slow.step(0.001f, true);
    check(!slow.moving() && slow.coverage() == 1.f, "reduced motion switches wallpapers at once");
    Fade same;
    same.show(3);
    same.step(1.f, false);
    same.show(3);
    check(!same.moving(), "showing the same picture again does nothing");
}
