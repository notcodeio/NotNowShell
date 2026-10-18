#pragma once

static void checkWorkspaceModel() {
    for (int count = 0; count < 20; ++count) {
        tiletree::Scene source, destination;
        source.boards.push_back({L"display", {}, {-1600, 0, 1600, 1000}, 4});
        destination.boards.push_back({L"display", {}, {0, 0, 1600, 1000}, 4});
        source.boards.front().tree.insert(1);
        for (int index = 0; index < count; ++index)
            destination.boards.front().tree.insert(100 + index, index ? 99 + index : 0);
        auto target = count ? 100 : 0;
        check(tiletree::transferWorkspace(source, destination, {1, {1, 1}, true}, L"display", target,
                                           tiletree::Axis::Vertical), "workspace model transfers between independent monitor namespaces");
        check(!source.owner(1) && destination.owner(1) && source.valid() && destination.valid(),
              "workspace model keeps generation unique and both scenes feasible");
        auto previousSource = source, previousDestination = destination;
        check(!tiletree::transferWorkspace(source, destination, {2, {5000, 5000}, true}, L"display", 1,
                                            tiletree::Axis::Horizontal) &&
                  scene_test::equal(source, previousSource) && scene_test::equal(destination, previousDestination),
              "infeasible workspace insertion leaves both pure scenes unchanged");
        check(tiletree::transferWorkspace(destination, source, {1, {1, 1}, true}, L"display", 0,
                                           tiletree::Axis::Horizontal), "pure workspace transfer is reversible");
        check(tiletree::transferWorkspace(source, destination, {1, {5000, 5000}, false}, L"display", target,
                                           tiletree::Axis::Horizontal), "dormant workspace leaf preserves lifetime without active minimum");
    }
}

static void checkWorkspaceTransfers(HWND first, HWND second) {
    auto originalClients = clients;
    auto originalStates = smart::states;
    auto originalHistories = smart::histories;
    auto originalInsertion = smartInsertion;
    auto originalWidth = smartMinimumWidth, originalHeight = smartMinimumHeight, originalSpaces = spaces;
    auto reset = [&] {
        current = 0;
        spaces = 5;
        smartMinimumWidth = smartMinimumHeight = 0;
        smartInsertion = L"horizontal";
        smart::states.clear();
        smart::histories.clear();
        for (auto& client : clients) {
            client.space = 0;
            client.floating = client.smartFloating = client.hidden = false;
            client.positionAttempts = 0;
            client.positionedAt = 0;
            ShowWindow(client.w, SW_SHOWNOACTIVATE);
        }
        std::fill(std::begin(focused), std::end(focused), nullptr);
        refresh(); pump();
    };
    reset();
    auto firstId = find(first)->generation, secondId = find(second)->generation;
    auto baseline = smart::scene();
    action(MoveWorkspace + 1, first);
    pump();
    check(find(first)->space == 1 && find(first)->hidden && !smart::sceneForSpace(0).owner(firstId) &&
              smart::sceneForSpace(1).owner(firstId), "real move commits source/destination models and workspace visibility");
    check(smart::historyFor(0).entries.back().transfer == smart::historyFor(1).entries.back().transfer,
          "workspace move shares one transaction across both bounded histories");
    check(smart::undo(nullptr), "undo does not require a current focused client");
    refresh(); pump();
    check(find(first)->space == 0 && !find(first)->hidden && scene_test::equal(smart::scene(), baseline) &&
              smart::historyFor(0).entries.empty() && smart::historyFor(1).entries.empty(),
          "source undo restores exact original layout and consumes both history links");

    action(MoveWorkspace + 1, first);
    action(MoveWorkspace + 1, second);
    pump();
    check(smart::sceneForSpace(0).geometry().placements.empty(), "workspace transfer fixture empties source");
    focused[0] = nullptr;
    action(UndoTiling, nullptr);
    pump();
    check(find(second)->space == 0 && find(first)->space == 1, "global undo restores last window from empty source workspace");
    action(UndoTiling, second);
    pump();
    check(find(first)->space == 0 && scene_test::equal(smart::scene(), baseline), "consecutive workspace moves unwind in order");

    action(MoveWorkspace + 1, first);
    switchSpace(1); pump();
    check(smart::undo(find(first)), "destination can undo shared workspace transfer");
    refresh(); pump();
    check(find(first)->space == 0 && find(first)->hidden, "destination undo returns ownership without exposing other workspace");
    switchSpace(0); pump();
    check(scene_test::equal(smart::scene(), baseline), "destination undo preserves restored source tree");

    action(MoveWorkspace + 1, first);
    switchSpace(1); pump();
    smart::save(smart::stateFor(monitorFor(*find(first))));
    switchSpace(0); pump();
    auto beforeSource = smart::sceneForSpace(0), beforeDestination = smart::sceneForSpace(1);
    check(!smart::undo(find(second)) && scene_test::equal(smart::sceneForSpace(0), beforeSource) &&
              scene_test::equal(smart::sceneForSpace(1), beforeDestination) && find(first)->space == 1,
          "undo refuses to overwrite newer changes in other workspace atomically");
    switchSpace(1); pump();
    action(UndoTiling, first);
    switchSpace(0); pump();
    check(smart::undo(nullptr), "shared transfer becomes undoable after newer counterpart action is undone");
    refresh(); pump();

    reset();
    action(MoveWorkspace + 1, first);
    auto newcomer = createClient();
    find(newcomer)->space = 1;
    refresh(); pump();
    auto newcomerId = find(newcomer)->generation;
    check(smart::undo(nullptr), "workspace undo can merge post-snapshot clients");
    refresh(); pump();
    check(find(newcomer)->space == 1 && smart::sceneForSpace(1).owner(newcomerId) &&
              find(first)->space == 0, "workspace undo keeps new destination window and never steals its ownership");
    DestroyWindow(newcomer); refresh(); pump();

    reset();
    action(MoveWorkspace + 1, second);
    smart::histories.clear();
    auto monitor = monitorFor(*find(first));
    auto area = workArea(monitor, monitorDpi(monitor));
    smartMinimumWidth = MulDiv(area.right - area.left - MulDiv(gap * 2, monitorDpi(monitor), 96), 96, monitorDpi(monitor));
    refresh(); pump();
    beforeSource = smart::sceneForSpace(0); beforeDestination = smart::sceneForSpace(1);
    check(!smart::moveSpace(*find(first), 1) && find(first)->space == 0 &&
              scene_test::equal(smart::sceneForSpace(0), beforeSource) && scene_test::equal(smart::sceneForSpace(1), beforeDestination) &&
              smart::historyFor(0).entries.empty(), "infeasible destination rejects move without partial ownership, geometry or history");
    smartMinimumWidth = 0;
    check(smart::moveSpace(*find(first), 1), "workspace move succeeds once constraints permit");
    refresh(); pump();
    check(smart::undo(nullptr), "workspace move remains undoable after earlier constraint rejection");
    refresh(); pump();

    reset();
    find(first)->floating = true;
    refresh(); pump();
    action(MoveWorkspace + 1, first);
    check(smart::undo(nullptr), "floating window workspace move has ownership undo");
    refresh(); pump();
    check(find(first)->space == 0 && find(first)->floating && !smart::sceneForSpace(0).owner(firstId),
          "floating workspace undo preserves explicit manual floating choice");

    reset();
    action(MoveWorkspace + 1, first);
    switchSpace(1); pump();
    action(ToggleFloat, first);
    switchSpace(0); pump();
    check(smart::undo(nullptr), "ownership undo can retain a newer manual floating decision");
    refresh(); pump();
    check(find(first)->space == 0 && find(first)->floating && !smart::sceneForSpace(0).owner(firstId),
          "workspace undo never overrides manual floating chosen after transfer");

    reset();
    action(MoveWorkspace + 1, first);
    switchSpace(1); pump();
    action(MoveWorkspace + 2, first);
    switchSpace(0); pump();
    check(!smart::undo(nullptr) && find(first)->space == 2, "chained transfer cannot skip newer transaction through intermediate workspace");
    switchSpace(2); pump();
    check(smart::undo(nullptr), "last step of three-workspace chain is reversible from destination");
    refresh(); pump();
    check(find(first)->space == 1 && smart::historyFor(2).entries.empty(), "last chain undo restores intermediate ownership and removes both links");
    switchSpace(0); pump();
    check(smart::undo(nullptr), "earlier shared transaction becomes available after chain tail is undone");
    refresh(); pump();
    check(find(first)->space == 0 && scene_test::equal(smart::scene(), baseline), "three-workspace chain restores original source geometry exactly");

    reset();
    ShowWindow(first, SW_MINIMIZE);
    refresh(); pump();
    action(MoveWorkspace + 1, first);
    check(smart::undo(nullptr), "minimized workspace transfer is reversible");
    refresh(); pump();
    check(find(first)->space == 0 && IsIconic(first), "workspace undo does not unminimize user's window");
    ShowWindow(first, SW_RESTORE);

    reset();
    auto closing = createClient(); refresh(); pump();
    auto closingId = find(closing)->generation;
    action(MoveWorkspace + 1, closing);
    DestroyWindow(closing); refresh(); pump();
    check(smart::undo(nullptr) && !smart::sceneForSpace(0).owner(closingId) && !smart::sceneForSpace(1).owner(closingId),
          "closed transfer lifetime is pruned instead of resurrected by undo");

    reset();
    action(MoveWorkspace + 1, first);
    auto constrainedMonitor = monitorFor(*find(second));
    auto constrainedDpi = monitorDpi(constrainedMonitor);
    auto constrainedArea = workArea(constrainedMonitor, constrainedDpi);
    smartMinimumWidth = MulDiv(constrainedArea.right - constrainedArea.left - MulDiv(gap * 2, constrainedDpi, 96), 96, constrainedDpi);
    beforeSource = smart::sceneForSpace(0); beforeDestination = smart::sceneForSpace(1);
    check(!smart::undo(nullptr) && find(first)->space == 1 &&
              scene_test::equal(smart::sceneForSpace(0), beforeSource) && scene_test::equal(smart::sceneForSpace(1), beforeDestination) &&
              smart::historyFor(0).entries.size() == 1 && smart::historyFor(1).entries.size() == 1,
          "minimum rejection preserves both workspace scenes, ownership and linked snapshots");
    smartMinimumWidth = 0;
    check(smart::undo(nullptr), "workspace undo succeeds when previously rejected minimum becomes feasible");
    refresh(); pump();

    reset();
    action(MoveWorkspace + 1, first);
    spaces = 1;
    check(!smart::undo(nullptr) && find(first)->space == 1, "obsolete workspace topology cannot partially apply undo");
    spaces = 5;
    check(smart::undo(nullptr), "workspace undo snapshot survives temporary topology rejection");
    refresh(); pump();

    reset();
    action(MoveWorkspace + 1, first);
    std::weak_ptr<smart::SpaceTransfer> transaction = smart::historyFor(0).entries.back().transfer;
    switchSpace(1); pump();
    for (int index = 0; index < 21; ++index) smart::save(smart::stateFor(monitorFor(*find(first))));
    switchSpace(0); pump();
    check(!smart::undo(nullptr) && find(first)->space == 1 && smart::historyFor(1).entries.size() == 20,
          "expired counterpart history rejects linked undo without unbounded snapshots");
    check(smart::historyFor(0).entries.empty(), "expired transfer cannot permanently block older local undo history");
    smart::histories.clear();
    check(transaction.expired(), "shared transfer record is released when both history references disappear");

    reset();
    clients = std::move(originalClients);
    smart::states = std::move(originalStates);
    smart::histories = std::move(originalHistories);
    smartInsertion = std::move(originalInsertion);
    smartMinimumWidth = originalWidth; smartMinimumHeight = originalHeight; spaces = originalSpaces;
    refresh(); pump();
    check(find(first)->generation == firstId && find(second)->generation == secondId, "workspace tests preserve original native lifetimes");
}
