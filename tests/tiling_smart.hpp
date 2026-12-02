#pragma once
#include "tiling_workspace.hpp"

static void checkUndoConstraints(HWND first, HWND second, HWND third, HMONITOR monitor) {
    auto baseline = smart::scene();
    auto history = smart::histories;
    auto previousWidth = smartMinimumWidth;
    auto firstId = find(first)->generation, secondId = find(second)->generation, thirdId = find(third)->generation;
    tiletree::Tree columns;
    columns.insert(firstId);
    columns.insert(secondId, firstId);
    columns.insert(thirdId, secondId);
    auto& state = smart::stateFor(monitor);
    state.tree = columns;
    refresh();
    pump();
    smart::histories.clear();
    smart::save(smart::stateFor(monitor));
    tiletree::Tree stacked;
    stacked.insert(firstId);
    stacked.insert(secondId, firstId);
    stacked.insert(thirdId, secondId, tiletree::Axis::Vertical);
    smart::stateFor(monitor).tree = stacked;
    auto dpi = monitorDpi(monitor);
    auto area = workArea(monitor, dpi);
    smartMinimumWidth = MulDiv((area.right - area.left) * 2 / 5, 96, dpi);
    refresh();
    pump();
    auto live = smart::scene();
    check(live.valid() && !find(first)->smartFloating && !find(second)->smartFloating && !find(third)->smartFloating,
          "undo constraint fixture keeps all live windows in a feasible layout");
    action(UndoTiling, first);
    check(scene_test::equal(smart::scene(), live) && smart::histories.front().entries.size() == 1,
          "undo rejects obsolete constraints atomically and retains its snapshot");
    smartMinimumWidth = previousWidth;
    action(UndoTiling, first);
    check(smart::histories.front().entries.empty() && smart::stateFor(monitor).last.placements.size() == 3,
          "previously rejected undo succeeds after constraints permit it");
    check(smart::commit(baseline), "restore independent undo fixture baseline");
    smart::histories = std::move(history);
    refresh();
    pump();
}

static void runSmartTilingTests(HWND first, HWND second) {
    auto originalProc = (WNDPROC)SetWindowLongPtrW(sink, GWLP_WNDPROC, (LONG_PTR)proc);
    current = 0;
    smart::states.clear();
    smart::histories.clear();
    smartTiling = true;
    smartMinimumWidth = 0;
    smartMinimumHeight = 0;
    ShowWindow(first, SW_RESTORE);
    ShowWindow(second, SW_RESTORE);
    for (auto& client : clients) {
        client.space = 0;
        client.floating = false;
        client.hidden = false;
        client.minimumChecked = 0;
    }
    refresh();
    pump();
    refresh();
    pump();
    auto monitor = MonitorFromWindow(first, MONITOR_DEFAULTTONEAREST);
    auto before = smart::stateFor(monitor).last;
    check(before.status == tiletree::Status::Ready && before.placements.size() == 2,
          "smart adapter places real windows without overlap");
    auto firstId = find(first)->generation;
    auto secondId = find(second)->generation;
    checkTilingCompatibility(first, second, monitor);
    check(firstId && secondId && firstId != secondId, "smart clients have independent lifetime identities");
    auto registryQueries = monitorRegistry.queries();
    monitorRegistry.refresh(monitors);
    check(monitorRegistry.queries() == registryQueries && monitorRegistry.resolve(smart::monitorName(monitor)) == monitor,
          "monitor identity cache avoids querying display paths on unchanged topology");
    std::vector<monitorid::Path> paths = {{L"DISPLAY1", L"PATH-Z"}, {L"display1", L"PATH-A"}, {L"DISPLAY2", L"OTHER"}};
    check(monitorid::keyFor(L"Display1", paths) == L"device:path-a" &&
              monitorid::keyFor(L"DISPLAY3", paths) == L"gdi:display3",
          "display path matching is case-insensitive, deterministic and has explicit fallback");
    std::reverse(paths.begin(), paths.end());
    check(monitorid::keyFor(L"Display1", paths) == L"device:path-a", "display enumeration order does not alter identity");
    auto rememberedMonitor = find(first)->preferredMonitor;
    auto rememberedOverride = find(first)->monitorOverride;
    find(first)->preferredMonitor = L"device:temporarily-disconnected";
    check(monitorFor(*find(first)) == monitor && find(first)->preferredMonitor == L"device:temporarily-disconnected",
          "missing preferred display falls back without forgetting restoration preference");
    find(first)->preferredMonitor = smart::monitorName(monitor);
    find(first)->monitorOverride = monitor;
    auto cancellationScene = smart::scene();
    auto historyBeforeCancel = smart::histories;
    dragEvent(EVENT_SYSTEM_MOVESIZESTART, first);
    dragEvent(EVENT_SYSTEM_MOVESIZEEND, first);
    check(find(first)->preferredMonitor == smart::monitorName(monitor) &&
              scene_test::equal(smart::scene(), cancellationScene) && smart::histories.size() == historyBeforeCancel.size(),
          "native move-size end with rolled-back bounds keeps layout and monitor preference");
    dragEvent(EVENT_SYSTEM_MOVESIZESTART, first);
    auto resizedOutside = visibleDragBefore;
    resizedOutside.right += 30;
    smart::finishDrag(*find(first), visibleDragBefore, resizedOutside, true, nullptr);
    check(find(first)->preferredMonitor == smart::monitorName(monitor) && find(first)->monitorOverride == monitor &&
              scene_test::equal(smart::scene(), cancellationScene),
          "failed cross-display resize restores source routing as well as model");
    dragging = nullptr;
    dragGeneration = 0;
    find(first)->preferredMonitor = rememberedMonitor;
    find(first)->monitorOverride = rememberedOverride;
    auto smartRatio = ratio;
    auto beforeSharedResize = before;
    resizeClient(first, -40, 0);
    check(std::abs(tiling_test::bounds(smart::stateFor(monitor).last, firstId).w -
                    (tiling_test::bounds(beforeSharedResize, firstId).w - 40)) <= 2 && ratio == smartRatio,
          "native smart resize adjusts shared boundary without changing legacy master ratio");
    action(UndoTiling, first);
    check(tiling_test::equal(smart::stateFor(monitor).last, beforeSharedResize), "smart resize is undoable");
    auto firstArea = tiling_test::bounds(before, firstId);
    auto secondArea = tiling_test::bounds(before, secondId);
    auto unchangedId = 1LL * firstArea.w * firstArea.h >= 1LL * secondArea.w * secondArea.h ? secondId : firstId;
    focused[current] = nullptr;
    smart::save(smart::stateFor(monitor));
    auto third = createClient();
    refresh();
    pump();
    refresh();
    auto thirdId = find(third)->generation;
    auto inserted = smart::stateFor(monitor).last;
    check(inserted.placements.size() == 3 &&
              tiling_test::equal(tiling_test::bounds(inserted, unchangedId), tiling_test::bounds(before, unchangedId)),
          "smart insertion preserves unrelated real-window branch");
    action(UndoTiling, first);
    check(smart::stateFor(monitor).tree.contains(thirdId) && smart::stateFor(monitor).tree.size() == 3,
          "undo preserves a new live window created after the snapshot");
    inserted = smart::stateFor(monitor).last;
    checkUndoConstraints(first, second, third, monitor);
    auto targetArea = tiling_test::bounds(inserted, secondId);
    auto beforeDrop = inserted;
    dragEvent(EVENT_SYSTEM_MOVESIZESTART, third);
    POINT dropPoints[] = {{targetArea.x + 1, targetArea.y + targetArea.h / 2},
                          {targetArea.x + targetArea.w - 1, targetArea.y + targetArea.h / 2},
                          {targetArea.x + targetArea.w / 2, targetArea.y + 1},
                          {targetArea.x + targetArea.w / 2, targetArea.y + targetArea.h - 1},
                          {targetArea.x + targetArea.w / 2, targetArea.y + targetArea.h / 2}};
    TilingPreview expected;
    for (auto point : dropPoints) {
        check(QueryTilingPreview(third, point, &expected) && expected.allowed,
              "live preview validates each insertion zone through real solver");
        check(tiling_test::equal(smart::stateFor(monitor).last, beforeDrop), "preview never changes live layout");
    }
    auto expectedBounds = expected.bounds;
    dragging = nullptr;
    check(smart::finishDrop(*find(third), monitor, dropPoints[4]), "commit uses the same drop proposal as preview");
    refresh();
    pump();
    auto actualDrop = tiling_test::bounds(smart::stateFor(monitor).last, thirdId);
    check(actualDrop.x == expectedBounds.left && actualDrop.y == expectedBounds.top &&
              actualDrop.w == expectedBounds.right - expectedBounds.left &&
              actualDrop.h == expectedBounds.bottom - expectedBounds.top, "preview matches committed window geometry");
    action(UndoTiling, third);
    check(tiling_test::equal(smart::stateFor(monitor).last, beforeDrop), "mouse drop is undoable");
    dragEvent(EVENT_SYSTEM_MOVESIZESTART, third);
    smartMinimumWidth = workArea(monitor, monitorDpi(monitor)).right - workArea(monitor, monitorDpi(monitor)).left;
    check(QueryTilingPreview(third, dropPoints[0], &expected) && !expected.allowed,
          "preview exposes insufficient space before mouse release");
    dragging = nullptr;
    check(!smart::finishDrop(*find(third), monitor, dropPoints[0]) &&
              tiling_test::equal(smart::stateFor(monitor).last, beforeDrop), "rejected mouse drop preserves previous layout");
    smartMinimumWidth = 0;
    TilingPreview invalidPreview;
    invalidPreview.size = 0;
    check(!QueryTilingPreview(third, dropPoints[0], &invalidPreview), "preview export validates its ABI size");
    refresh();
    pump();
    auto moveCount = smart::repositionCount;
    for (int repeat = 0; repeat < 5; ++repeat) { refresh(); pump(); }
    check(smart::repositionCount == moveCount, "unchanged refresh issues no redundant SetWindowPos calls");

    auto& state = smart::stateFor(monitor);
    auto source = state.last.placements.front();
    tiletree::WindowId neighbor = 0;
    int direction = FocusLeft;
    for (; direction <= FocusDown; ++direction) {
        neighbor = tiletree::neighbor(state.last, source.window, (tiletree::Direction)(direction - FocusLeft));
        if (neighbor) break;
    }
    auto sourceWindow = smart::clientFor(source.window)->w;
    action(direction, sourceWindow);
    check(focused[current] == smart::clientFor(neighbor)->w, "smart directional focus targets a real neighbor");
    auto beforeSwap = smart::stateFor(monitor).last;
    action(SwapLeft + direction - FocusLeft, sourceWindow);
    check(tiling_test::equal(tiling_test::bounds(smart::stateFor(monitor).last, source.window),
                            tiling_test::bounds(beforeSwap, neighbor)), "directional swap updates real layout");
    action(UndoTiling, sourceWindow);
    check(tiling_test::equal(smart::stateFor(monitor).last, beforeSwap), "undo restores previous layout transaction");

    auto beforeMinimize = smart::stateFor(monitor).last;
    ShowWindow(third, SW_MINIMIZE);
    refresh();
    pump();
    check(smart::stateFor(monitor).tree.contains(thirdId) && smart::stateFor(monitor).last.placements.size() == 2,
          "smart minimize suspends leaf instead of deleting its path");
    ShowWindow(third, SW_RESTORE);
    refresh();
    pump();
    check(tiling_test::equal(smart::stateFor(monitor).last, beforeMinimize),
          "smart restore recovers previous real-window split");
    ShowWindow(third, SW_HIDE);
    refresh();
    check(smart::stateFor(monitor).tree.contains(thirdId) && smart::stateFor(monitor).last.placements.size() == 2,
          "application-hidden leaf does not consume smart geometry");
    ShowWindow(third, SW_SHOWNA);
    refresh();
    pump();

    auto work = workArea(monitor, monitorDpi(monitor));
    SetPropW(third, L"Audit.MinimumWidth", (HANDLE)(INT_PTR)((work.right - work.left) * 2));
    find(third)->minimumChecked = 0;
    refresh();
    pump();
    check(find(third)->smartFloating && !find(third)->floating && IsWindowVisible(third) &&
              !smart::stateFor(monitor).tree.contains(thirdId) && smart::stateFor(monitor).last.placements.size() == 2,
          "smart overflow keeps new window visible and other windows tiled");
    RemovePropW(third, L"Audit.MinimumWidth");
    find(third)->minimumChecked = 0;
    action(RetryTiling, third);
    pump();
    refresh();
    check(!find(third)->smartFloating && smart::stateFor(monitor).tree.contains(thirdId),
          "explicit retry returns overflow window to smart tiling");
    action(RetryTiling, third);
    check(!find(third)->smartFloating && !find(third)->floating,
          "repeated notification retry cannot turn an already tiled window into floating");
    {
        // A window pushed out for lack of space returns by itself after a display/configuration change, not before.
        SetPropW(third, L"Audit.MinimumWidth", (HANDLE)(INT_PTR)((work.right - work.left) * 2));
        find(third)->minimumChecked = 0;
        refresh();
        pump();
        check(find(third)->smartFloating && find(third)->deferReason == 1, "overflow defers a window with the insufficient-space reason");
        RemovePropW(third, L"Audit.MinimumWidth");
        find(third)->minimumChecked = 0;
        refresh();
        pump();
        check(find(third)->smartFloating, "without a display change the deferred window stays out of the layout");
        ++displayEpoch;
        find(third)->minimumChecked = 0;
        refresh();
        pump();
        refresh();
        check(!find(third)->smartFloating && smart::stateFor(monitor).tree.contains(thirdId),
              "a display change gives the deferred window another chance");
    }

    auto oldGeneration = find(first)->generation;
    auto savedPlacement = find(first)->original;
    dragEvent(EVENT_SYSTEM_MOVESIZESTART, first);
    RemovePropW(first, L"NotNow.Generation");
    check(!valid(clients.front()), "removed lifetime marker invalidates same-PID HWND");
    refresh();
    check(!dragging, "replacement lifetime terminates stale drag freeze before its end event");
    check(!smart::stateFor(monitor).tree.contains(oldGeneration), "stale lifetime removed from smart tree");
    clients.push_back({first, GetCurrentProcessId(), current, false, false, savedPlacement});
    refresh();
    auto replacementId = find(first)->generation;
    check(replacementId != oldGeneration && smart::stateFor(monitor).tree.contains(replacementId),
          "replacement HWND lifetime receives fresh model identity");
    auto beforeStaleDragEnd = smart::scene();
    dragEvent(EVENT_SYSTEM_MOVESIZEEND, first);
    check(scene_test::equal(smart::scene(), beforeStaleDragEnd), "late drag end cannot move a replacement lifetime");
    action(UndoTiling, first);
    check(!smart::stateFor(monitor).tree.contains(oldGeneration), "undo cannot resurrect closed lifetime as ghost tile");

    auto previousMoves = smart::repositionCount;
    auto thirdBounds = bounds(third);
    SetWindowPos(third, nullptr, thirdBounds.left + 40, thirdBounds.top + 30, 0, 0,
                 SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER);
    SetPropW(third, L"Audit.RefuseGeometry", (HANDLE)1);
    find(third)->positionedAt = 0;
    find(third)->positionAttempts = 0;
    refresh();
    auto refusedMoves = smart::repositionCount;
    auto refusedAttempts = find(third)->positionAttempts;
    for (int verification = 0; verification < 12; ++verification) {
        find(third)->positionedAt = GetTickCount64();
        SendMessageW(sink, WM_TIMER, 2, 0);
    }
    check(refusedAttempts == 1 && find(third)->positionAttempts == refusedAttempts &&
              smart::repositionCount == refusedMoves && !find(third)->smartFloating,
          "early geometry verification never bypasses refusal retry backoff");
    for (int attempt = 0; attempt < 4; ++attempt) {
        auto client = find(third);
        client->positionedAt = GetTickCount64() - 300;
        refresh();
        pump();
    }
    check(find(third)->smartFloating && smart::repositionCount - previousMoves < 12,
          "geometry refusal has bounded retries and leaves window accessible");
    RemovePropW(third, L"Audit.RefuseGeometry");
    action(ToggleFloat, third);
    check(!find(third)->smartFloating && !find(third)->floating && smart::stateFor(monitor).tree.contains(thirdId),
          "mouse-menu return resets exhausted geometry retries");
    refresh();
    auto acceptedBounds = bounds(third);
    SetWindowPos(third, nullptr, acceptedBounds.left + 1, acceptedBounds.top + 1, 0, 0,
                 SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER);
    find(third)->positionedAt = 0;
    find(third)->positionAttempts = 0;
    refresh();
    auto acceptedMoves = smart::repositionCount;
    check(find(third)->positionAttempts == 1, "accepted geometry awaits explicit verification");
    SendMessageW(sink, WM_TIMER, 2, 0);
    check(find(third)->positionAttempts == 0 && find(third)->positionedAt == 0 &&
              smart::repositionCount == acceptedMoves,
          "successful verification releases retry state without another native move");
    action(LayoutMaster);
    find(third)->smartFloating = true;
    action(ToggleFloat, third);
    check(find(third)->floating && !find(third)->smartFloating,
          "legacy float command is not overridden by stale smart overflow state");
    action(ToggleFloat, third);
    action(LayoutSmart);
    DestroyWindow(third);
    refresh();
    check(!smart::stateFor(monitor).tree.contains(thirdId), "destroyed smart client is pruned");
    check(!minimumPending, "minimum-query queue drains instead of becoming idle polling");
    auto closing = createClient();
    refresh();
    auto closingId = find(closing)->generation;
    dragEvent(EVENT_SYSTEM_MOVESIZESTART, closing);
    DestroyWindow(closing);
    refresh();
    dragEvent(EVENT_SYSTEM_MOVESIZEEND, closing);
    check(!dragging && !smart::stateFor(monitor).tree.contains(closingId),
          "closing during drag cannot leave frozen monitor or ghost tile");
    auto video = createClient();
    refresh();
    MONITORINFO screen{sizeof(screen)};
    GetMonitorInfoW(monitor, &screen);
    SetWindowLongPtrW(video, GWL_STYLE, WS_POPUP | WS_VISIBLE);
    SetWindowPos(video, nullptr, screen.rcMonitor.left, screen.rcMonitor.top,
                 screen.rcMonitor.right - screen.rcMonitor.left, screen.rcMonitor.bottom - screen.rcMonitor.top,
                 SWP_NOACTIVATE | SWP_NOZORDER | SWP_FRAMECHANGED);
    check(smart::fullscreen(*find(video)) && !smart::active(*find(video)),
          "borderless fullscreen suspends its leaf even when preferred display differs");
    auto fullBounds = bounds(video);
    refresh();
    auto protectedBounds = bounds(video);
    check(EqualRect(&fullBounds, &protectedBounds), "smart tiling preserves real borderless fullscreen geometry");
    auto candidateDrop = smart::prepareDrop(*find(first), monitor,
                                            {screen.rcMonitor.left + 100, screen.rcMonitor.top + 100});
    check(!candidateDrop.found, "fullscreen display cannot expose misleading drop zones behind its content");
    DestroyWindow(video);
    refresh();

    {   // 2D corner resize adjusts both horizontal and vertical splits simultaneously in Smart layout.
        auto corner = createClient();
        auto side = createClient();
        refresh();
        pump();
        auto firstId = find(first)->generation, secondId = find(second)->generation;
        auto cornerId = find(corner)->generation, sideId = find(side)->generation;
        tiletree::Tree gridTree;
        gridTree.insert(firstId);
        gridTree.insert(secondId, firstId, tiletree::Axis::Horizontal);
        gridTree.insert(cornerId, firstId, tiletree::Axis::Vertical);
        gridTree.insert(sideId, secondId, tiletree::Axis::Vertical);
        smart::stateFor(monitor).tree = gridTree;
        refresh();
        pump();
        auto before = bounds(first);
        dragEvent(EVENT_SYSTEM_MOVESIZESTART, first);
        SetWindowPos(first, nullptr, before.left, before.top,
                     (before.right - before.left) + 50, (before.bottom - before.top) - 40,
                     SWP_NOACTIVATE | SWP_NOZORDER);
        dragEvent(EVENT_SYSTEM_MOVESIZEEND, first);
        pump();
        auto after = bounds(first);
        check(after.right > before.right + 15 && after.bottom < before.bottom - 10,
              "smart 2D corner resize updates both horizontal and vertical splits together");
        DestroyWindow(corner);
        DestroyWindow(side);
        refresh();
        pump();
    }

    checkWorkspaceModel();
    checkWorkspaceTransfers(first, second);

    action(LayoutSmart);
    configure();
    check(smartTiling, "smart layout selection survives validated configuration reload");
    action(NextLayout);
    check(!smartTiling && mode == layout::Mode::Master, "layout cycle returns from smart to legacy master");
    KillTimer(sink, 2);
    SetWindowLongPtrW(sink, GWLP_WNDPROC, (LONG_PTR)originalProc);
    smart::states.clear();
}
