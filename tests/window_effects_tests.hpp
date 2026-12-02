#pragma once
// Unit checks for window_effects.hpp: which look a window gets, and that apply/sweep put a real window back as it was.
#include "../src/window_effects.hpp"
#include <atomic>
#include <thread>

static LRESULT CALLBACK effectsFixtureProc(HWND window, UINT message, WPARAM first, LPARAM second) {
    return DefWindowProcW(window, message, first, second);
}

template <class Check> void runWindowEffectsTests(Check check) {
    using namespace effects;
    check(parseCorners(L"round") == Corners::Round && parseCorners(L"small") == Corners::Small &&
              parseCorners(L"square") == Corners::Square && parseCorners(L"") == Corners::System && parseCorners(L"odd") == Corners::System,
          "effects: corner names, anything unknown is the Windows default");
    check(cornerValue(Corners::System) == 0 && cornerValue(Corners::Square) == 1 && cornerValue(Corners::Round) == 2 &&
              cornerValue(Corners::Small) == 3, "effects: corner styles map to the DWM preference values");

    Settings off;
    Facts plain;
    check(!off.any() && want(off, plain) == Look{}, "effects: default settings leave every window alone");

    Settings see;
    see.inactiveOpacity = 80;
    Facts inactive, active;
    active.active = true;
    auto back = want(see, inactive), front = want(see, active);
    check(back.layer && back.alpha == 204, "effects: a window not in front gets the configured opacity");
    check(front.layer && front.alpha == 255, "effects: the window in front stays layered but solid (focus only changes alpha)");
    for (auto field : {&Facts::layeredByApp, &Facts::noRedirection, &Facts::game, &Facts::fullscreen}) {
        Facts excluded;
        excluded.*field = true;
        check(!want(see, excluded).layer, "effects: games, fullscreen, app-layered and DirectComposition windows are never see-through");
    }
    Settings low;
    low.inactiveOpacity = 10;
    check(want(low, inactive).alpha == MinimumOpacity * 255 / 100, "effects: opacity never goes below the minimum");
    Settings corners;
    corners.corners = Corners::Square;
    check(want(corners, plain).corner == 1 && !want(corners, plain).layer, "effects: corners alone do not make a window layered");
    Facts gameFacts = plain, fullFacts = plain;
    gameFacts.game = true;
    fullFacts.fullscreen = true;
    check(want(corners, gameFacts).corner == 0 && want(corners, fullFacts).corner == 0, "effects: a game or a window over the whole monitor keeps the Windows corners (no border strip on it)");

    // A real window of this process: apply marks it, undo and a sweep for its owner restore it.
    WNDCLASSW wc{};
    wc.lpfnWndProc = effectsFixtureProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"NotNow.EffectsFixture";
    RegisterClassW(&wc);
    auto window = CreateWindowExW(0, wc.lpszClassName, L"effects fixture", WS_OVERLAPPEDWINDOW, -32000, -32000, 200, 120,
                                  nullptr, nullptr, wc.hInstance, nullptr);
    check(window != nullptr, "effects: fixture window created");
    if (!window) return;
    Look look;
    look.layer = true;
    look.alpha = 128;
    look.corner = 1;
    apply(window, look, 4242);
    BYTE alpha = 0;
    DWORD flags = 0;
    bool layered = (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_LAYERED) != 0;
    check(layered && GetLayeredWindowAttributes(window, nullptr, &alpha, &flags) && alpha == 128,
          "effects: a window not in front becomes see-through");
    check(((UINT_PTR)GetPropW(window, MarkProp) & MarkLayer) && (UINT_PTR)GetPropW(window, OwnerProp) == 4242,
          "effects: the window carries the mark and its owner");
    look.alpha = 255;
    apply(window, look, 4242);
    check(GetLayeredWindowAttributes(window, nullptr, &alpha, &flags) && alpha == 255 &&
              (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_LAYERED), "effects: brought to front it is solid again, still layered");
    check(sweep(9999) == 0 && marked(window), "effects: a sweep for another owner leaves the window alone");
    check(sweep(4242) == 1 && !marked(window) && !(GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_LAYERED),
          "effects: the watcher's sweep removes the layer and the marks");

    {   // Native DWM active border (DWMWA_BORDER_COLOR): sets mark/border prop and resets cleanly on deactivation or sweep.
        Settings border;
        border.activeBorder = true;
        border.borderColor = RGB(30, 120, 220);
        Facts activeTile = plain, inactiveTile = plain, floatingTile = plain;
        activeTile.active = true;
        floatingTile.active = true;
        floatingTile.borderAllowed = false;
        auto activeLook = want(border, activeTile);
        check(activeLook.border && activeLook.borderColor == RGB(30, 120, 220),
              "effects: active tiled window receives native border colour");
        check(!want(border, inactiveTile).border && !want(border, floatingTile).border,
              "effects: inactive and floating windows do not receive active border");
        apply(window, activeLook, 4343);
        if ((UINT_PTR)GetPropW(window, MarkProp) & MarkBorder) {
            check((UINT_PTR)GetPropW(window, L"NotNow.BorderStyled") == 4343,
                  "effects: styled native border records process ownership");
            check(sweep(4343) == 1 && !GetPropW(window, L"NotNow.BorderStyled") && !marked(window),
                  "effects: sweep restores default border and clears ownership marks");
        } else {
            undo(window);
        }
    }

    // A window the application made layered itself is never restyled or un-layered by us.
    SetWindowLongPtrW(window, GWL_EXSTYLE, GetWindowLongPtrW(window, GWL_EXSTYLE) | WS_EX_LAYERED);
    SetLayeredWindowAttributes(window, 0, 200, LWA_ALPHA);
    look.alpha = 100;
    apply(window, look, 4242);
    GetLayeredWindowAttributes(window, nullptr, &alpha, &flags);
    check(alpha == 200 && !((UINT_PTR)GetPropW(window, MarkProp) & MarkLayer), "effects: an app's own layered window keeps its alpha");
    undo(window);
    check((GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_LAYERED) != 0, "effects: undo does not remove an app's own layered flag");

    // Stale marks of a dead owner are swept by the next start, live owners are not touched.
    SetWindowLongPtrW(window, GWL_EXSTYLE, GetWindowLongPtrW(window, GWL_EXSTYLE) & ~WS_EX_LAYERED);
    look.alpha = 128;
    apply(window, look, GetCurrentProcessId());
    check(sweep(0, GetCurrentProcessId() + 1) == 0 && marked(window), "effects: a live owner's marks survive the stale sweep");
    apply(window, look, 0x7FFFFFF0); // no such process
    check(sweep(0) == 1 && !marked(window), "effects: marks of a dead owner are swept at start");

    // The worker applies asked looks off the UI thread and undoes them on stop. Restyling sends messages to the window's
    // thread (this one here, another process in real use), so the test keeps pumping while it waits.
    auto pump = [] {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
    };
    Worker worker;
    worker.start();
    worker.want(window, look);
    for (int i = 0; i < 200 && !marked(window); ++i) {
        pump();
        Sleep(5);
    }
    check(marked(window), "effects: the worker applies a look");
    std::atomic<bool> stopped{false};
    std::thread stopper([&] { worker.stop(); stopped = true; });
    while (!stopped) {
        pump();
        Sleep(5);
    }
    stopper.join();
    check(!marked(window) && !(GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_LAYERED), "effects: stopping the worker undoes every look");
    DestroyWindow(window);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
}
