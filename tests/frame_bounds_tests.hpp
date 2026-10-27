#pragma once
#include "../src/frame_bounds.hpp"
template<class Check> void runFrameBoundsTests(Check check) {
    framebounds::Cache cache;
    RECT outer{92,100,708,508},visible{100,100,700,500},tile{200,150,900,700};
    check(cache.capture(outer,visible,WS_OVERLAPPEDWINDOW,0,96),"stationary DWM bounds capture bounded invisible resize insets");
    auto expected=cache.get().outside(tile);RECT wanted{192,150,908,708};
    check(EqualRect(&expected,&wanted),"visible tile converts once to an exact outer target");
    check(cache.matches(WS_OVERLAPPEDWINDOW,0,96)&&!cache.matches(WS_OVERLAPPEDWINDOW,0,144),"frame insets are scoped to their DPI epoch");
    check(!cache.matches(WS_POPUP,0,96)&&!cache.matches(WS_OVERLAPPEDWINDOW,WS_EX_TOOLWINDOW,96),"style or extended style changes require a new frame snapshot");
    RECT restore{};
    check(cache.normalTarget(tile,WS_OVERLAPPEDWINDOW|WS_MAXIMIZE,0,96,restore)&&EqualRect(&restore,&wanted),
          "native restore target reuses normal insets instead of measuring the maximized top border");
    check(!cache.normalTarget(tile,WS_OVERLAPPEDWINDOW|WS_MAXIMIZE,0,144,restore),
          "native restore target is not guessed after an unobserved DPI change");
    RECT moved{1092,100,1708,508};
    check(!cache.capture(moved,visible,WS_OVERLAPPEDWINDOW,0,96),"DWM coordinates from before a move are rejected instead of producing a new huge target");
    auto retained=cache.get().outside(tile);
    check(EqualRect(&retained,&wanted),"a stale DWM sample cannot corrupt already verified insets");
    RECT tooWide{0,0,100,100},stale{40,0,60,100};
    check(!cache.capture(tooWide,stale,WS_OVERLAPPEDWINDOW,0,96),"implausibly large frame insets are bounded");
    cache.clear();auto plain=cache.get().outside(tile);
    check(!cache.matches(WS_OVERLAPPEDWINDOW,0,96)&&EqualRect(&plain,&tile),"unavailable frame data safely uses zero insets until a valid sample arrives");
    check(!cache.normalTarget(tile,WS_OVERLAPPEDWINDOW|WS_MAXIMIZE,0,96,restore),
          "unavailable normal frame does not overwrite Windows restore placement");
    check(cache.capture(tile,tile,WS_POPUP,0,144),"borderless windows can have verified zero insets");
    RECT monitor{-1920,0,0,1080},work{-1880,36,0,1080},screen{-1800,100,-1200,700},workspace{-1840,64,-1240,664};
    auto shifted=framebounds::workspacePosition(screen,monitor,work,false);
    check(EqualRect(&shifted,&workspace),"restore coordinates account for top/left appbars on a negative-origin monitor");
    auto tool=framebounds::workspacePosition(screen,monitor,work,true);
    check(EqualRect(&tool,&screen),"tool window placement remains in screen coordinates");
    auto full=framebounds::workspacePosition(screen,monitor,monitor,false);
    check(EqualRect(&full,&screen),"unreserved native work area needs no restore-coordinate offset");
}
