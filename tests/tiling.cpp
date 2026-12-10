#include "suite_lock.hpp"
#include "../src/windows.cpp"
#include "tiling_model.hpp"
#include "tiling_scene.hpp"
#include <iostream>

static int checks = 0;
static void check(bool condition, const char* message) {
    ++checks;
    if (!condition) {
        std::cerr << "FAIL: " << message << std::endl;
        std::exit(1);
    }
}
static void pump() {
    MSG message;
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}
static LRESULT CALLBACK fixture(HWND window, UINT message, WPARAM first, LPARAM second) {
    if (message == WM_WINDOWPOSCHANGING && GetPropW(window, L"Audit.RefuseGeometry"))
        ((WINDOWPOS*)second)->flags |= SWP_NOMOVE | SWP_NOSIZE;
    auto result = DefWindowProcW(window, message, first, second);
    if (message == WM_GETMINMAXINFO) {
        auto minimum = (MINMAXINFO*)second;
        if (auto width = GetPropW(window, L"Audit.MinimumWidth")) minimum->ptMinTrackSize.x = (LONG)(INT_PTR)width;
        if (auto height = GetPropW(window, L"Audit.MinimumHeight")) minimum->ptMinTrackSize.y = (LONG)(INT_PTR)height;
    }
    return result;
}
static HWND createClient() {
    auto window = CreateWindowExW(0, L"NotNow.TilingFixture", L"Tiling fixture", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                  100, 100, 600, 400, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    check(window != nullptr, "fixture created");
    WINDOWPLACEMENT placement{sizeof(placement)};
    GetWindowPlacement(window, &placement);
    clients.push_back({window, GetCurrentProcessId(), current, false, false, placement});
    return window;
}
static RECT bounds(HWND window) {
    RECT rect{};
    GetWindowRect(window, &rect);
    return rect;
}
static void resizeClient(HWND window, int widthDelta, int heightDelta) {
    auto before = bounds(window);
    dragEvent(EVENT_SYSTEM_MOVESIZESTART, window);
    SetWindowPos(window, nullptr, 0, 0, before.right - before.left + widthDelta,
                 before.bottom - before.top + heightDelta, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    dragEvent(EVENT_SYSTEM_MOVESIZEEND, window);
    pump();
}
#include "tiling_compatibility.hpp"
#include "tiling_smart.hpp"
#include "tiling_motion.hpp"
static void runNativeRestoreTargetTests(HWND window) {
    auto savedMode=mode;
    auto savedAutoHide=panelAutoHide;
    auto currentBounds=[&]{ return bounds(window); };
    auto normalPlacement=[&]{ WINDOWPLACEMENT p{sizeof(p)};GetWindowPlacement(window,&p);return p; };
    auto workspace=[&](RECT outer){MONITORINFO mi{sizeof(mi)};GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&mi);
        return framebounds::workspacePosition(outer,mi.rcMonitor,mi.rcWork,false);};
    for(auto conceal:{autohide::Mode::Off,autohide::Mode::Maximized,autohide::Mode::Always}) {
        panelAutoHide=conceal;
        mode=layout::Mode::Monocle;refresh();pump();auto monocle=currentBounds();
        mode=layout::Mode::Columns;refresh();pump();auto columns=currentBounds();
        ShowWindow(window,SW_MAXIMIZE);refresh();pump();auto maximized=currentBounds();
        mode=layout::Mode::Monocle;refresh();pump();auto retained=currentBounds(),stored=normalPlacement().rcNormalPosition;
        auto expected=workspace(monocle);
        check(IsZoomed(window)&&EqualRect(&maximized,&retained),"changing the restore tile never resizes native maximize in any panel mode");
        check(EqualRect(&stored,&expected),"classic layout stores its current tile in Windows normal placement before Restore");
        ShowWindow(window,SW_RESTORE);auto restored=currentBounds();
        check(EqualRect(&restored,&monocle),"classic native Restore lands directly in the new layout without a second glide");
        refresh();pump();
        auto normalInsets=find(window)->frameInsets.get();
        RECT visible{columns.left+normalInsets.left,columns.top+normalInsets.top,columns.right-normalInsets.right,columns.bottom-normalInsets.bottom};
        ShowWindow(window,SW_MAXIMIZE);refresh();pump();
        smart::position(*find(window),{visible.left,visible.top,visible.right-visible.left,visible.bottom-visible.top});pump();
        stored=normalPlacement().rcNormalPosition;expected=workspace(columns);
        check(IsZoomed(window)&&EqualRect(&stored,&expected),"shared Smart Ribbon Groups position path updates only the native restore target");
        ShowWindow(window,SW_RESTORE);restored=currentBounds();
        check(EqualRect(&restored,&columns),"shared position path restores directly to its new tile in every panel mode");
        refresh();pump();
    }
    ShowWindow(window,SW_MAXIMIZE);refresh();pump();
    auto applicationPlacement=normalPlacement();applicationPlacement.rcNormalPosition.right-=17;
    SetWindowPlacement(window,&applicationPlacement);pump();
    for(int i=0;i<5;++i){refresh();pump();}
    auto preserved=normalPlacement();
    check(EqualRect(&applicationPlacement.rcNormalPosition,&preserved.rcNormalPosition),
          "repeated refresh does not fight an application's own restore placement for the same tile goal");
    ShowWindow(window,SW_RESTORE);mode=savedMode;panelAutoHide=savedAutoHide;refresh();pump();
}
// Another layout program next to NotNow: a fake process list stands in for the real programs (nothing is installed).
static void runLayoutConflictTests() {
    using namespace layoutconflict;
    check(find({L"explorer.exe", L"chrome.exe"}, L"") == -1, "no layout program running: no notice");
    int glaze = find({L"explorer.exe", L"GLAZEWM.EXE"}, L"");
    check(glaze >= 0 && !_wcsicmp(programs()[glaze].id, L"glazewm"), "GlazeWM is found whatever the letter case");
    check(find({L"PowerToys.FancyZones.exe"}, L"") >= 0, "FancyZones is found");
    check(find({L"PowerToys.exe"}, L"") == -1, "the PowerToys runner alone is not FancyZones");
    for (auto& program : programs()) {
        std::wstring first = program.exe;
        first = first.substr(0, first.find(L';'));
        check(find({first}, L"") >= 0, "every listed program is found by its own process name");
    }
    check(find({L"glazewm.exe"}, L"glazewm") == -1, "a silenced program gives no notice");
    check(find({L"glazewm.exe"}, L"komorebi, GlazeWM") == -1, "the silenced list ignores spaces and letter case");
    check(find({L"glazewm.exe", L"komorebi.exe"}, L"glazewm") == find({L"komorebi.exe"}, L""), "another program is still reported");
    check(withQuiet(L"", L"a") == L"a" && withQuiet(L"a", L"b") == L"a,b" && withQuiet(L"a,b", L"a") == L"a,b", "silencing is added once");
    // the whole path: environment fake -> worker thread -> notice message with the program number
    wchar_t temp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp);
    std::wstring config = std::wstring(temp) + L"notnow-conflict-test-" + std::to_wstring(GetCurrentProcessId()) + L".ini";
    auto writeIni = [&](const wchar_t* quiet) { WritePrivateProfileStringW(L"windows", L"conflictQuiet", quiet, config.c_str()); };
    writeIni(L"");
    auto sinkWindow = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
    check(sinkWindow != nullptr, "message window for the notice");
    auto savedHost = host;
    host.window = sinkWindow;
    host.config = config.c_str();
    auto notice = [&]() -> WPARAM {
        checkLayoutConflict();
        if (conflictWorker.joinable()) conflictWorker.join();
        MSG message;
        WPARAM result = 0;
        while (PeekMessageW(&message, sinkWindow, EV_TILING_NOTICE, EV_TILING_NOTICE, PM_REMOVE)) result = message.wParam;
        return result;
    };
    SetEnvironmentVariableW(L"NOTNOW_FAKE_PROCESSES", L"explorer.exe;komorebi.exe");
    auto packet = notice();
    check((packet & 255) == 16 && (int)(packet >> 8) == find({L"komorebi.exe"}, L"") + 1, "komorebi running: one notice, reason 16, its number");
    writeIni(L"komorebi");
    check(notice() == 0, "after \"don't show again\" the same program is quiet");
    SetEnvironmentVariableW(L"NOTNOW_FAKE_PROCESSES", L"explorer.exe");
    writeIni(L"");
    check(notice() == 0, "nothing running: no notice");
    SetEnvironmentVariableW(L"NOTNOW_FAKE_PROCESSES", nullptr);
    host = savedHost;
    DestroyWindow(sinkWindow);
    DeleteFileW(config.c_str());
}
int main() {
    runLayoutConflictTests();
    tiling_test::run();
    scene_test::run();
    for (auto layoutMode : {layout::Mode::Master, layout::Mode::Grid, layout::Mode::Columns, layout::Mode::Monocle})
        for (int width : {1, 2, 20, 800})
            for (int height : {1, 2, 20, 600})
                for (int count : {1, 2, 3, 30}) {
                    auto rects = layout::tile({-width, 0, width, height}, count, 10, 58, layoutMode);
                    check((int)rects.size() == count, "small area preserves window count");
                    for (auto rect : rects)
                        check(rect.w > 0 && rect.h > 0 && rect.x >= -width && rect.x + rect.w <= 0 &&
                                  rect.y >= 0 && rect.y + rect.h <= height,
                              "small area never overflows monitor");
                }
    auto columns = layout::constrained({0, 0, 1000, 800}, 10, 58, layout::Mode::Columns, {{650, 100}, {100, 100}});
    check(columns[0].w >= 650 && columns[0].x + columns[0].w < columns[1].x,
          "columns redistribute space for a larger minimum width");
    auto kept = layout::tile({0, 0, 1000, 800}, 3, 10, 53);
    auto left = layout::tile({0, 0, 1000, 800}, 2, 10, 53);
    check(kept[0].w == left[0].w && kept[1].w == left[1].w && left[1].h > kept[1].h,
          "main column keeps its width when one stack window leaves");
    check(layout::splitEdgeMoved(0, 80, true, 16) && layout::splitEdgeMoved(80, 2, false, 16),
          "dragging the border between the main column and the stack changes the share");
    check(!layout::splitEdgeMoved(600, 590, true, 16) && !layout::splitEdgeMoved(600, 640, false, 16) &&
              !layout::splitEdgeMoved(0, 0, false, 16),
          "carrying a window, including onto another monitor, does not change the share");
    auto master = layout::constrained({0, 0, 1000, 800}, 10, 58, layout::Mode::Master,
                                      {{100, 100}, {550, 500}, {100, 100}});
    check(master[1].w >= 550 && master[1].h >= 500 && master[0].x + master[0].w < master[1].x &&
              master[1].y + master[1].h < master[2].y,
          "master respects stack width and individual minimum heights");
    auto grid = layout::constrained({0, 0, 1000, 800}, 10, 58, layout::Mode::Grid,
                                    {{600, 450}, {100, 100}, {100, 100}, {100, 100}});
    check(grid[0].w >= 600 && grid[0].h >= 450 && grid[0].x + grid[0].w < grid[1].x &&
              grid[0].y + grid[0].h < grid[2].y,
          "grid redistributes rows and columns to fit minimums");
    auto fallback = layout::constrained({0, 0, 1000, 800}, 10, 58, layout::Mode::Columns, {{700, 100}, {700, 100}});
    check(fallback[0].x == fallback[1].x && fallback[0].w == 980 && fallback[1].w == 980,
          "impossible columns temporarily use full-area monocle");
    auto shrunkGap = layout::constrained({0, 0, 1000, 800}, 20, 58, layout::Mode::Columns, {{330, 100}, {330, 100}, {330, 100}});
    check(shrunkGap.size() == 3 && shrunkGap[0].x + shrunkGap[0].w <= shrunkGap[1].x && shrunkGap[1].x + shrunkGap[1].w <= shrunkGap[2].x,
          "tight column overflow shrinks gaps cleanly instead of falling back to monocle");
    {
        RECT winBox{100, 100, 700, 500};
        auto tl = mousehook::resizeEdgesForPoint(winBox, {120, 120});
        auto br = mousehook::resizeEdgesForPoint(winBox, {650, 460});
        auto rightEdge = mousehook::resizeEdgesForPoint(winBox, {650, 300});
        auto center = mousehook::resizeEdgesForPoint(winBox, {420, 320});
        check(tl.left && tl.top && !tl.right && !tl.bottom && br.right && br.bottom &&
                  rightEdge.right && !rightEdge.top && !rightEdge.bottom && center.right && center.bottom,
              "3x3 zone and center corner math selects expected resize edges");
        RECT applied = mousehook::applyResizeDelta(winBox, br, 80, -50);
        check(applied.left == 100 && applied.top == 100 && applied.right == 780 && applied.bottom == 450,
              "resize delta adjusts dragged edges cleanly within minimum size");
    }

    {
        wchar_t snapPath[MAX_PATH]{};
        wchar_t tempDir[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tempDir);
        check(GetTempFileNameW(tempDir, L"snp", 0, snapPath) != 0, "temporary snap store created");
        SetEnvironmentVariableW(L"NOTNOW_FAKE_SNAP", snapPath);
        check(snap::read().arranging == 1, "snap arranging defaults to on when the store has no value");
        int held = snap::holdArranging();
        check(held == 1 && snap::read().arranging == 0, "a drag pauses Windows snap arranging");
        snap::releaseArranging(held);
        check(snap::read().arranging == 1, "letting go of the window gives snap arranging back");
        check(snap::setArrangingQuiet(0) && snap::holdArranging() == 0 && snap::read().arranging == 0, "arranging that is already off stays off");
        snap::releaseArranging(0);
        check(snap::read().arranging == 0, "a drag that did not pause snap does not turn it on afterwards");
        SetEnvironmentVariableW(L"NOTNOW_FAKE_SNAP", nullptr);
        DeleteFileW(snapPath);
    }
    SuiteLock suiteLock; // one system-touching test run at a time (suite_lock.hpp): the Win32 half below shares the machine
    SetEnvironmentVariableW(L"NOTNOW_FAKE_FOREGROUND",L"NotNow.TilingFixture");
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto originalDesktop = GetThreadDesktop(GetCurrentThreadId());
    auto name = L"NotNow.TilingTests." + std::to_wstring(GetCurrentProcessId());
    auto desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    check(desktop && SetThreadDesktop(desktop), "isolated tiling desktop created");
    WNDCLASSW windowClass{};
    windowClass.lpfnWndProc = fixture;
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.lpszClassName = L"NotNow.TilingFixture";
    check(RegisterClassW(&windowClass) != 0, "fixture class registered");
    wchar_t temporaryPath[MAX_PATH]{}, config[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temporaryPath);
    check(GetTempFileNameW(temporaryPath, L"aui", 0, config) != 0, "temporary configuration created");
    host = {nullptr, config, FALSE};
    WritePrivateProfileStringW(L"windows", L"motion", L"off", config); // geometry checks below expect moves at once; tiling_motion.hpp tests glides
    tileMotionOn = false;
    sink = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr,
                           GetModuleHandleW(nullptr), nullptr);
    auto first = createClient();
    auto monitor = MonitorFromWindow(first, MONITOR_DEFAULTTONEAREST);
    auto dpi = GetDpiForWindow(first);
    check(monitorDpi(monitor) == dpi, "monitor scale matches own per-monitor-aware window");
    auto previousContext = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_UNAWARE);
    auto legacy = createClient();
    SetThreadDpiAwarenessContext(previousContext);
    check(GetDpiForWindow(legacy) == 96 && monitorDpi(monitor) == dpi,
          "legacy application's DPI cannot change monitor scale");
    clients[1].floating = true;
    refresh();
    pump();
    setRatio(58);
    resizeClient(first, 0, -40);
    check(ratio == 58, "single-window vertical resize preserves master ratio");
    resizeClient(first, -100, 0);
    check(ratio == 58, "single-window horizontal resize preserves master ratio");
    clients[1].floating = false;
    refresh();
    pump();
    resizeClient(first, 0, -40);
    check(ratio == 58, "multi-window vertical resize preserves master ratio");
    resizeClient(first, -100, 0);
    check(ratio < 58, "multi-window horizontal resize persists master ratio");
    auto area = workArea(monitor, dpi);
    int minimumWidth = (area.right - area.left) * 3 / 4;
    SetPropW(first, L"Audit.MinimumWidth", (HANDLE)(INT_PTR)minimumWidth);
    SetPropW(legacy, L"Audit.MinimumWidth", (HANDLE)(INT_PTR)MulDiv(minimumWidth, 96, dpi));
    for (auto& client : clients) client.minimumChecked = 0;
    mode = layout::Mode::Columns;
    refresh();
    pump();
    auto firstBounds = bounds(first);
    auto legacyBounds = bounds(legacy);
    check(clients.front().overlapping && abs(firstBounds.left - legacyBounds.left) <= 2 &&
              abs((firstBounds.right - firstBounds.left) - (legacyBounds.right - legacyBounds.left)) <= 8,
          "real minimum-constrained windows use monocle instead of overflowing columns");
    mode = layout::Mode::Master;
    refresh();
    pump();
    auto fallbackRatio = ratio;
    resizeClient(first, -100, 0);
    check(ratio == fallbackRatio, "resizing fallback monocle does not alter master ratio");
    RemovePropW(first, L"Audit.MinimumWidth");
    RemovePropW(legacy, L"Audit.MinimumWidth");
    for (auto& client : clients) client.minimumChecked = 0;
    refresh();
    pump();
    check(!clients.front().overlapping, "normal tiling resumes when size constraints are removed");
    SetPropW(first, L"Audit.MinimumWidth", (HANDLE)(INT_PTR)((area.right - area.left) * 2));
    clients.front().minimumChecked = 0;
    refresh();
    pump();
    check(clients.front().overlapping && !clients[1].overlapping,
          "window larger than monitor leaves other clients in normal tiling");
    RemovePropW(first, L"Audit.MinimumWidth");
    clients.front().minimumChecked = 0;
    refresh();
    pump();
    // A tiled window the user maximizes stays maximized over the other tiles, which do not move; restoring it brings it
    // back to its own tile (owner decision 21.10.2026). A window that was never placed (it opened maximized) is restored.
    RECT tileBefore{}, otherBefore{};
    GetWindowRect(first, &tileBefore);
    GetWindowRect(legacy, &otherBefore);
    check(clients.front().placed, "a tiled client is marked as placed");
    ShowWindow(first, SW_MAXIMIZE);
    refresh();
    pump();
    refresh();
    pump();
    RECT otherDuring{};
    GetWindowRect(legacy, &otherDuring);
    check(IsZoomed(first) && clients.front().positionAttempts == 0 && !clients.front().smartFloating,
          "user-maximized tiled client stays maximized without restore attempts");
    check(EqualRect(&otherBefore, &otherDuring) != 0, "other tiles keep their geometry while a client is maximized");
    RECT zoomed{};
    DwmGetWindowAttribute(first, DWMWA_EXTENDED_FRAME_BOUNDS, &zoomed, sizeof(zoomed));
    auto tilingArea = workArea(MonitorFromWindow(first, MONITOR_DEFAULTTONEAREST), monitorDpi(MonitorFromWindow(first, MONITOR_DEFAULTTONEAREST)));
    RECT clipped{};
    check(IntersectRect(&clipped, &zoomed, &tilingArea) && EqualRect(&clipped, &zoomed),
          "maximized client stays inside the tiling area (not under the panel band)");
    ShowWindow(first, SW_RESTORE);
    refresh();
    pump();
    RECT tileAfter{};
    GetWindowRect(first, &tileAfter);
    check(!IsZoomed(first) && EqualRect(&tileBefore, &tileAfter) != 0, "restored client returns to its own tile");
    {   // the classic layouts show the tile a drop would swap with, while the window is still being carried
        dragEvent(EVENT_SYSTEM_MOVESIZESTART, first);
        RECT other{};
        GetWindowRect(legacy, &other);
        POINT inside{(other.left + other.right) / 2, (other.top + other.bottom) / 2}, nowhere{-9000, -9000};
        TilingPreview shown;
        check(!smartTiling && QueryTilingPreview(first, inside, &shown) && shown.allowed && shown.zone == tiletree::DropZone::Swap &&
                  shown.bounds.left >= other.left - 40 && shown.bounds.right <= other.right + 40 && shown.bounds.top >= other.top - 40 && shown.bounds.bottom <= other.bottom + 40,
              "classic layout: a drag over the centre of another tile previews the swap");
        POINT edge{(other.left * 7 + other.right) / 8, (other.top + other.bottom) / 2};
        POINT farEdge{(other.left + other.right * 7) / 8, (other.top + other.bottom) / 2};
        check(QueryTilingPreview(first, edge, &shown) && shown.allowed && shown.zone == tiletree::DropZone::Left,
              "classic layout: the leading edge of a tile previews an insert before it");
        check(QueryTilingPreview(first, farEdge, &shown) && shown.allowed &&
                  (shown.zone == tiletree::DropZone::Right || shown.zone == tiletree::DropZone::Bottom),
              "classic layout: the far edge of a tile previews an insert after it");
        check(!QueryTilingPreview(first, nowhere, &shown), "classic layout: a drag over no tile previews nothing");
        dragEvent(EVENT_SYSTEM_MOVESIZEEND, first);
        pump();
        // a floating window carried to an edge of the screen is previewed in the slot it would take; away from the edges nothing
        auto floater = createClient();
        find(floater)->floating = true;
        find(floater)->floatSource = whyhere::SourceUser;
        auto screen = workArea(MonitorFromWindow(first, MONITOR_DEFAULTTONEAREST), monitorDpi(MonitorFromWindow(first, MONITOR_DEFAULTTONEAREST)));
        POINT atLeft{screen.left + 4, (screen.top + screen.bottom) / 2}, atRight{screen.right - 4, (screen.top + screen.bottom) / 2}, middle{(screen.left + screen.right) / 2, (screen.top + screen.bottom) / 2};
        dragEvent(EVENT_SYSTEM_MOVESIZESTART, floater);
        TilingPreview join, other2, onto;
        RECT under{};
        GetWindowRect(legacy, &under);
        POINT onTile{(under.left + under.right) / 2, (under.top + under.bottom) / 2};
        check(QueryTilingPreview(floater, onTile, &onto) && onto.allowed && onto.zone != tiletree::DropZone::None,
              "floating window over a tile: the drop zone shows at once, without waiting at the edge");
        check(!QueryTilingPreview(floater, atLeft, &join), "floating window just arrived at the edge: no preview before it rested there");
        Sleep((DWORD)FloatEdgeDwell + 60);
        check(QueryTilingPreview(floater, atLeft, &join) && join.allowed && join.zone == tiletree::DropZone::None && join.bounds.left < screen.left + 80 &&
                  join.bounds.right <= screen.right && join.bounds.right > join.bounds.left,
              "floating window at the left edge: preview of the first slot of the layout");
        QueryTilingPreview(floater, atRight, &other2); // the pointer moved to the other edge: resting starts again
        Sleep((DWORD)FloatEdgeDwell + 60);
        check(QueryTilingPreview(floater, atRight, &other2) && other2.allowed && other2.bounds.right > screen.right - 80 && other2.bounds.left > join.bounds.left,
              "floating window at the right edge: preview of the last slot");
        check(!QueryTilingPreview(floater, middle, &join), "floating window away from the edges: no preview, it stays floating");
        check(!QueryTilingPreview(first, atLeft, &join), "a tiled window is not given the join preview");
        find(floater)->floatSource = whyhere::SourceFrame;
        dragEvent(EVENT_SYSTEM_MOVESIZEEND, floater);
        dragEvent(EVENT_SYSTEM_MOVESIZESTART, floater);
        check(!QueryTilingPreview(floater, atLeft, &join), "a fixed-size or excluded window never joins the layout");
        dragEvent(EVENT_SYSTEM_MOVESIZEEND, floater);
        {   // the drop: let go at the left edge and the window is a tiled one, first in the layout; elsewhere it stays floating
            auto joiner = createClient();
            find(joiner)->floating = true;
            find(joiner)->floatSource = whyhere::SourceUser;
            dropFloating(*find(joiner), middle);
            check(find(joiner)->floating, "let go away from the edges: the window stays floating");
            dropFloating(*find(joiner), atLeft); // let go at the edge without resting there: it stays where it is
            check(find(joiner)->floating, "let go at an edge without resting there: the window stays floating");
            {
                floatZone = 1;
                floatZoneSince = GetTickCount64() - FloatEdgeDwell - 1; // rested at the left edge
                dropFloating(*find(joiner), atLeft);
                pump();
                check(!find(joiner)->floating && find(joiner)->floatSource == whyhere::SourceNone, "let go at an edge: the floating window joins the layout");
                size_t at = 0;
                for (size_t i = 0; i < clients.size(); ++i) if (clients[i].w == joiner) at = i;
                bool firstTiled = true;
                for (size_t i = 0; i < at; ++i) if (!clients[i].floating && clients[i].space == current && IsWindowVisible(clients[i].w)) firstTiled = false;
                check(firstTiled, "at the left edge it takes the first slot of the layout");
            }
            DestroyWindow(joiner);
            clients.erase(std::remove_if(clients.begin(), clients.end(), [&](const Client& c) { return c.w == joiner; }), clients.end());
        }
        {
            std::vector<HWND> order;
            for (auto& c : clients) order.push_back(c.w);
            auto third = createClient();
            refresh();
            pump();
            dragEvent(EVENT_SYSTEM_MOVESIZESTART, third);
            RECT masterBox = bounds(first), cur = bounds(third);
            SetWindowPos(third, nullptr, cur.left + 36, cur.top + 20, cur.right - cur.left, cur.bottom - cur.top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            dragPointerOverride = true;
            dragPointerOverrideAt = POINT{masterBox.left + (masterBox.right - masterBox.left) / 8,
                                          (masterBox.top + masterBox.bottom) / 2};
            dragEvent(EVENT_SYSTEM_MOVESIZEEND, third);
            dragPointerOverride = false;
            pump();
            HWND lead = nullptr;
            for (auto& c : clients)
                if (!c.floating && c.space == current && IsWindowVisible(c.w) && !IsIconic(c.w)) {
                    lead = c.w;
                    break;
                }
            check(lead == third, "dropping on the leading edge of the master inserts the window in front of it");
            DestroyWindow(third);
            std::vector<Client> back;
            for (HWND h : order)
                for (auto& c : clients)
                    if (c.w == h) {
                        back.push_back(c);
                        break;
                    }
            clients.swap(back);
            refresh();
            pump();
        }
        DestroyWindow(floater);
        clients.erase(std::remove_if(clients.begin(), clients.end(), [&](const Client& c) { return c.w == floater; }), clients.end());
    }
    runNativeRestoreTargetTests(first);
    int nativeDragRatio=ratio;
    ShowWindow(first,SW_MAXIMIZE);refresh();pump();
    dragEvent(EVENT_SYSTEM_MOVESIZESTART,first);
    ShowWindow(first,SW_RESTORE);
    SetWindowPos(first,nullptr,tileBefore.left+60,tileBefore.top+40,tileBefore.right-tileBefore.left,
                 tileBefore.bottom-tileBefore.top,SWP_NOACTIVATE|SWP_NOZORDER);
    dragEvent(EVENT_SYSTEM_MOVESIZEEND,first);pump();
    check(ratio==nativeDragRatio&&!IsZoomed(first),"dragging a native maximized window out is a move, not a master-ratio resize");
    dragEvent(EVENT_SYSTEM_MOVESIZESTART,first);
    ShowWindow(first,SW_MAXIMIZE);
    dragEvent(EVENT_SYSTEM_MOVESIZEEND,first);pump();
    check(ratio==nativeDragRatio&&IsZoomed(first),"dropping on the native maximize edge keeps native maximize without changing the tiling ratio");
    ShowWindow(first,SW_RESTORE);refresh();pump();
    clients.front().placed = false; // as if it had opened maximized
    ShowWindow(first, SW_MAXIMIZE);
    refresh();
    pump();
    refresh();
    pump();
    check(!IsZoomed(first) && !clients.front().overlapping, "client that opened maximized restores before normal tiling");
    action(LayoutGrid);
    configure();
    check(mode == layout::Mode::Grid, "layout selection survives config reload");
    action(ToggleTile);
    configure();
    check(!tiling, "disabled tiling survives config reload");
    action(ToggleTile);
    configure();
    check(tiling, "enabled tiling survives config reload");
    ShowWindow(first, SW_HIDE);
    action(FocusNext);
    check(focused[current] == legacy, "focus traversal skips an application-hidden window");
    ShowWindow(first, SW_SHOWNA);
    ShowWindow(legacy, SW_MINIMIZE);
    action(FocusPrevious);
    check(focused[current] == first, "focus traversal skips minimized windows");
    ShowWindow(legacy, SW_RESTORE);
    if (!find(GetForegroundWindow())) {
        action(FocusNext);
        check(focused[current] == first, "next focus starts at first client when foreground is unmanaged");
        action(FocusPrevious);
        check(focused[current] == legacy, "previous focus starts at last client when foreground is unmanaged");
    }
    focused[0] = legacy;
    switchSpace(1);
    pump();
    switchSpace(0);
    pump();
    check(focused[0] == legacy, "workspace restores remembered focus target");
    ShowWindow(first, SW_MINIMIZE);
    switchSpace(1);
    pump();
    switchSpace(0);
    pump();
    check(IsIconic(first), "workspace roundtrip preserves minimized state");
    ShowWindow(first, SW_RESTORE);
    focused[current] = first;
    ShowWindow(first, SW_HIDE);
    switchSpace(current);
    check(focused[current] == legacy && !pendingFocus, "workspace skips a remembered window hidden by its application");
    ShowWindow(first, SW_SHOWNA);
    refresh();
    pump();
    {
        auto other = [&] { return find(legacy); };
        other()->space = 1;
        other()->hidden = false;
        followForeground(legacy, first);
        check(current == 0, "a window that is not the foreground one does not switch the workspace");
        followForeground(legacy, legacy);
        pump();
        check(current == 1 && other()->space == 1 && IsWindowVisible(legacy) && !IsWindowVisible(first),
              "the foreground window of another workspace brings its workspace, the old one is hidden");
        check(focused[current] == legacy && !pendingFocus && other()->space == 1,
              "the chosen window stays the focused one and on its own workspace");
        switchSpace(0);
        pump();
        check(current == 0 && other()->hidden && !IsWindowVisible(legacy), "back on the first workspace the other one is hidden");
        ShowWindow(legacy, SW_SHOWNA);
        followForeground(legacy, legacy);
        check(current == 0, "a window we have just hidden is not mistaken for a choice of the user");
        other()->hiddenAt -= 1000;
        followForeground(legacy, legacy);
        pump();
        check(current == 1 && other()->space == 1 && IsWindowVisible(legacy), "later the same window does bring its workspace");
        switchSpace(0);
        other()->space = 0;
        other()->hidden = false;
        refresh();
        pump();
        check(current == 0 && other()->space == 0, "workspace follow test leaves the clients where they were");
    }
    runSmartTilingTests(first, legacy);
    {
        smartTiling = ribbonTiling = groupTiling = false;
        tiling = true;
        mode = layout::Mode::Master;
        classicStateFor(MonitorFromWindow(first, MONITOR_DEFAULTTONEAREST)).mode = layout::Mode::Master;
        setRatio(58);
        refresh();
        pump();
        HWND masterW = clients.front().w;
        RECT before = bounds(masterW);
        int draggedWidth = (before.right - before.left) + 17;
        dragEvent(EVENT_SYSTEM_MOVESIZESTART, masterW);
        SetWindowPos(masterW, nullptr, before.left, before.top, draggedWidth, before.bottom - before.top, SWP_NOACTIVATE | SWP_NOZORDER);
        liveResizeTick();
        dragEvent(EVENT_SYSTEM_MOVESIZEEND, masterW);
        pump();
        RECT after = bounds(masterW);
        check(std::abs((after.right - after.left) - draggedWidth) <= 2,
              "master live resize drop keeps sub-percent width without bouncing back");
        setRatio(58);
        refresh();
        pump();
        mousehook::rightDragging.store(true, std::memory_order_relaxed);
        mousehook::paused.store(true, std::memory_order_relaxed);
        mousehook::target.store(sink);
        MSLLHOOKSTRUCT hookInfo{};
        mousehook::proc(HC_ACTION, WM_RBUTTONUP, (LPARAM)&hookInfo);
        check(!mousehook::rightDragging.load(std::memory_order_relaxed),
              "mousehook clears rightDragging even when paused monitor/game guard activates mid-drag");
        mousehook::paused.store(false, std::memory_order_relaxed);
    }
    runTilingMotionTests();
    clients.clear();
    DestroyWindow(first);
    DestroyWindow(legacy);
    DestroyWindow(sink);
    UnregisterClassW(windowClass.lpszClassName, windowClass.hInstance);
    SetThreadDesktop(originalDesktop);
    CloseDesktop(desktop);
    DeleteFileW(config);
    DeleteFileW((std::wstring(config) + L".log").c_str());
    std::cout << checks << " tiling checks passed\n";
}
