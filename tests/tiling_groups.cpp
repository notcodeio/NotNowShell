#include "../src/tiling_groups.hpp"
#include "../src/tiling_group_layout.hpp"
#include <iostream>
#include <random>
#include <stdexcept>

static unsigned groupChecks = 0;
static void check(bool condition, const char* message) {
    ++groupChecks;
    if (!condition) throw std::runtime_error(message);
}
static std::vector<tilegroups::Window> fixture(int count) {
    std::vector<tilegroups::Window> windows;
    for (int index = 0; index < count; ++index)
        windows.push_back({tilegroups::WindowId(index + 1), {0, L"display-a"}, {320 + index, 200 + index}});
    return windows;
}
static void verify(const tilegroups::Model& model, const std::vector<tilegroups::Window>& windows) {
    check(model.valid(windows), "group identities, scopes and selections remain valid");
    auto projected = model.project(windows);
    check(projected.valid, "valid model projects into explicit slots");
    std::set<tilegroups::WindowId> covered;
    for (const auto& slot : projected.slots) {
        check(!slot.members.empty(), "every slot represents at least one live window");
        unsigned active = 0;
        std::set<tilegroups::WindowId> parked(slot.parked.begin(), slot.parked.end());
        check(parked.size() == slot.parked.size() && !parked.count(slot.window), "selected window never also parked");
        for (auto member : slot.members) {
            auto found = std::find_if(windows.begin(), windows.end(), [&](const auto& entry) {return entry.window == member;});
            check(found != windows.end() && covered.insert(member).second && found->groupable && found->scope == slot.scope,
                  "each groupable window belongs to one slot in its own scope");
            if (found->available) {
                ++active;
                check(member == slot.window || parked.count(member), "available member selected or explicitly parked");
                check(slot.minimum.w >= found->minimum.w && slot.minimum.h >= found->minimum.h,
                      "slot fits every available tab without changing geometry on selection");
            } else check(!parked.count(member) && slot.window != member, "user-minimized member is not manager-owned parking");
        }
        check(active ? slot.window && slot.parked.size() == active - 1 : !slot.window && slot.parked.empty(),
              "exactly one available member per active slot");
    }
    check(covered.size() == std::size_t(std::count_if(windows.begin(), windows.end(), [](const auto& window) { return window.groupable; })),
          "projection neither loses windows nor invents hidden groups");
}
static void sizing() {
    for (int dpi : {96,120,144,192}) for (int count : {1,2,3,20,256}) {
        auto windows = fixture(count);
        tilegroups::Model model;
        for (int index = 1; index < count; ++index) model.join(windows[index].window,1,windows);
        auto slot = model.project(windows).slots.front();
        int tabHeight = 28*dpi/96;
        auto required = tilegroups::minimum(slot,tabHeight);
        check(required && required->w == slot.minimum.w && required->h == slot.minimum.h + (count > 1 ? tabHeight : 0),
              "group minimum reserves tab strip once at physical DPI");
        auto placed = tilegroups::geometry(slot,{-2000,-1000,required->w,required->h},tabHeight);
        check(placed.status == tiletree::Status::Ready && placed.content.h == slot.minimum.h && placed.content.w == slot.minimum.w,
              "header never reduces actual application below its minimum");
        check(placed.content.y == -1000 + placed.header.h && placed.header.h == (count > 1 ? tabHeight : 0),
              "group header sits above content with no overlap or double gap");
        check(tilegroups::geometry(slot,{0,0,required->w,required->h-1},tabHeight).status == tiletree::Status::InsufficientSpace,
              "insufficient header plus content rejected rather than clipped");
        check(tilegroups::geometry(slot,{INT32_MAX-10,0,required->w,required->h},tabHeight).status == tiletree::Status::InvalidArea,
              "physical coordinate overflow rejected");
        slot.minimum.h = INT32_MAX;
        if (count > 1) check(!tilegroups::minimum(slot,tabHeight), "header size overflow rejected");
    }
}
static void lifecycle() {
    auto windows = fixture(6);
    tilegroups::Model model;
    verify(model, windows);
    check(model.join(2,1,windows), "explicit grouping creates two-member group");
    auto id = model.groupFor(1)->id;
    check(model.groupFor(1)->members == std::vector<tilegroups::WindowId>{1,2} && model.groupFor(1)->selected == 2,
          "target order retained and explicitly moved window selected");
    check(model.join(3,2,windows), "single tab joins existing group");
    check(model.groupFor(1)->id == id && model.groupFor(1)->members.size() == 3, "slot identity stable when appending tab");
    check(model.join(5,4,windows) && model.join(4,1,windows), "explicit merge combines groups");
    check(model.groupFor(1)->members == std::vector<tilegroups::WindowId>{1,2,3,4,5}, "merge preserves both member orders");
    auto revision = model.revision();
    check(!model.join(2,3,windows) && model.revision() == revision, "joining current group is atomic no-op");
    check(model.select(3,windows) && model.revision() == revision, "selection does not invalidate structural undo");
    auto projection = model.project(windows);
    auto minimum = projection.slots.front().minimum;
    check(model.select(1,windows) && model.project(windows).slots.front().minimum.w == minimum.w,
          "tab switch keeps all-member minimum");
    windows[0].available = false;
    check(model.reconcile(windows) && model.groupFor(1)->selected == 2, "manual minimize selects following available tab");
    check(model.neighbor(2,-1,windows) == 5 && model.neighbor(5,1,windows) == 2, "tab cycling wraps and skips manual minimize");
    check(!model.select(1,windows), "selection does not silently restore user minimization");
    for (auto& entry : windows) entry.available = false;
    check(model.reconcile(windows) && !model.project(windows).slots.front().window, "fully minimized group retains inactive slot");
    verify(model,windows);
    for (auto& entry : windows) entry.available = true;
    windows[1].scope.space = 1;
    windows[2].scope.monitor = L"display-b";
    windows[3].groupable = false;
    check(model.reconcile(windows), "move workspace, monitor and manual float detach affected tabs");
    check(model.groupFor(1)->members == std::vector<tilegroups::WindowId>{1,5}, "unrelated tabs remain in same group");
    check(model.leave(5,windows) && model.groups().empty(), "two-member group dissolves after detach");
    check(!model.join(1,2,windows) && !model.join(1,3,windows) && !model.join(1,4,windows), "cross-scope and floating grouping rejected");
    verify(model,windows);
    windows = fixture(4);
    model = {};
    model.join(2,1,windows); model.join(3,1,windows); model.join(4,1,windows);
    model.select(2,windows);
    check(model.leave(2,windows) && model.groupFor(1)->selected == 3, "detach selects following tab instead of jumping to first");
    windows.erase(windows.begin()+2);
    check(model.reconcile(windows) && model.groupFor(1)->selected == 4, "closing selected tab selects following surviving generation");
}
static void history() {
    auto windows = fixture(6);
    tilegroups::Model model;
    model.join(2,1,windows);
    auto originalId = model.groupFor(1)->id;
    auto before = model;
    check(model.join(3,2,windows), "history fixture mutation");
    auto expected = model.revision();
    check(model.select(1,windows), "selection after mutation");
    windows.erase(windows.begin()+1);
    windows.push_back({100,{0,L"display-a"},{400,300}});
    check(model.reconcile(windows) && model.revision() == expected, "native lifecycle does not invalidate structural transaction");
    check(model.undo(before,expected,windows), "undo filters closed tabs and preserves newly discovered windows");
    check(model.groups().empty() && !model.groupFor(2), "undo never resurrects closed generation");
    verify(model,windows);
    before = model;
    model.join(3,1,windows); expected = model.revision();
    model.join(5,4,windows);
    check(!model.undo(before,expected,windows), "undo rejects later explicit structural decision");
    check(model.dissolve(4,windows) && model.join(6,4,windows), "dissolve and recreate group");
    check(model.groupFor(4)->id > originalId, "released slot identity is never reused");
    verify(model,windows);
    before = model;
    model.join(5,1,windows); expected = model.revision();
    auto moved = std::find_if(windows.begin(),windows.end(),[](const auto& entry){return entry.window == 6;});
    moved->scope.monitor = L"display-b";
    check(model.reconcile(windows) && model.undo(before,expected,windows) && !model.groupFor(6),
          "undo never steals manually moved window back across monitor scope");
}
static void invalidInput() {
    auto windows = fixture(4);
    tilegroups::Model model;
    model.join(2,1,windows);
    auto revision = model.revision();
    for (int fault = 0; fault < 7; ++fault) {
        auto invalid = windows;
        if (fault == 0) invalid.push_back(invalid.front());
        if (fault == 1) invalid.front().window = 0;
        if (fault == 2) invalid.front().scope.space = 9;
        if (fault == 3) invalid.front().scope.monitor.clear();
        if (fault == 4) invalid.front().minimum.w = 0;
        if (fault == 5) invalid.front().minimum.h = -1;
        if (fault == 6) invalid = fixture(257);
        check(!model.reconcile(invalid) && !model.join(4,3,invalid) && !model.select(2,invalid) && !model.project(invalid).valid,
              "invalid live input rejected across commands and projection");
        check(model.revision() == revision && model.groupFor(1)->members.size() == 2, "invalid operation preserves original state");
    }
    check(!model.join(1,1,windows) && !model.join(UINT64_MAX,1,windows) && !model.leave(4,windows) && !model.dissolve(4,windows),
          "self, stale and ungrouped commands rejected");
    check(model.reconcile({}) && model.groups().empty(), "empty session releases all groups");
}
static void randomized() {
    std::mt19937 random(0x47524f55);
    for (int sample = 0; sample < 100; ++sample) {
        auto windows = fixture(30);
        tilegroups::Model model;
        tilegroups::WindowId next = 31;
        for (int operation = 0; operation < 150; ++operation) {
            auto first = random()%windows.size(), second = random()%windows.size();
            auto window = windows[first].window, target = windows[second].window;
            auto before = model;
            bool changed = false;
            switch (random()%9) {
            case 0: case 1: changed = model.join(window,target,windows); break;
            case 2: changed = model.leave(window,windows); break;
            case 3: changed = model.dissolve(window,windows); break;
            case 4: model.select(window,windows); break;
            case 5: windows[first].available = !windows[first].available; break;
            case 6: windows[first].groupable = !windows[first].groupable; break;
            case 7: windows[first].scope.space = random()%3; windows[first].scope.monitor = random()%2 ? L"display-a" : L"display-b"; break;
            case 8: windows[first].window = next++; break;
            }
            check(model.reconcile(windows), "random native changes reconcile");
            verify(model,windows);
            if (changed && random()%3 == 0) {
                check(model.undo(before,model.revision(),windows), "random structural transaction undo succeeds without new mutation");
                verify(model,windows);
            }
        }
    }
    auto windows = fixture(256);
    tilegroups::Model model;
    for (std::size_t index = 1; index < windows.size(); ++index)
        check(model.join(windows[index].window,1,windows), "maximum size group accepts bounded members");
    check(model.groups().size() == 1 && model.groups().front().members.size() == 256, "one bounded group can contain entire supported session");
    verify(model,windows);
    model.dissolve(1,windows);
    for (std::size_t index = 0; index < windows.size(); index += 2) model.join(windows[index].window,windows[index+1].window,windows);
    check(model.groups().size() == 128, "maximum independent group count supported");
    verify(model,windows);
}
static bool equalRect(layout::Rect first, layout::Rect second) {
    return first.x == second.x && first.y == second.y && first.w == second.w && first.h == second.h;
}
static void boardTests() {
    auto windows = fixture(4);
    for (auto& window : windows) window.minimum = {100,80};
    tilegroups::Scope scope{0,L"display-a"};
    tilegroups::Board board;
    check(board.synchronize(windows,scope,{-1600,-1000,1600,1000},10,28) == tiletree::Status::Ready,
          "group board builds actual persistent BSP geometry");
    auto baseline = board.solve();
    check(baseline.visible.size() == 4 && baseline.parked.empty(), "ungrouped windows remain individual BSP slots");
    auto before = board;
    check(board.join(3,1,windows), "group transaction checks and commits native content plus header geometry");
    auto joined = board.solve();
    check(joined.visible.size() == 3 && joined.parked == std::vector<tilegroups::WindowId>{1},
          "grouped scene emits exactly one real content placement and explicit parking");
    auto leaf = board.leafFor(3);
    check(leaf && leaf == board.leafFor(1), "all tabs resolve through explicit stable BSP leaf mapping");
    auto grouped = std::find_if(joined.visible.begin(),joined.visible.end(),[](const auto& placement){return placement.slot.group != 0;});
    auto rectangle = grouped->geometry.content;
    for (auto window : {2u,4u}) {
        auto original = std::find_if(baseline.visible.begin(),baseline.visible.end(),[&](const auto& item){return item.slot.window == window;});
        auto current = std::find_if(joined.visible.begin(),joined.visible.end(),[&](const auto& item){return item.slot.window == window;});
        check(original != baseline.visible.end() && current != joined.visible.end() && equalRect(original->geometry.content,current->geometry.content),
              "grouping siblings does not rebuild unrelated branches");
    }
    check(board.select(1,windows) && board.leafFor(1) == leaf, "selection never swaps group slot identity with client generation");
    auto selected = board.solve();
    auto selectedGroup = std::find_if(selected.visible.begin(),selected.visible.end(),[](const auto& placement){return placement.slot.group != 0;});
    check(selectedGroup->slot.window == 1 && equalRect(selectedGroup->geometry.content,rectangle),
          "tab switch preserves exact geometry and header budget");
    check(board.ratio(1,3700), "native group resize can address persistent shared tree boundary");
    check(board.select(3,windows) && board.leafFor(3) == leaf, "tab change preserves manually adjusted tree");
    auto structure = board.tree().structure();
    std::reverse(windows.begin(),windows.end());
    check(board.synchronize(windows,scope,{-1600,-1000,1600,1000},10,28) == tiletree::Status::Ready,
          "discovery order does not determine stable group positions");
    auto reordered = board.tree().structure();
    check(structure.size() == reordered.size() && std::equal(structure.begin(),structure.end(),reordered.begin(),[](const auto& first,const auto& second){
        return first.window == second.window && first.axis == second.axis && first.ratio == second.ratio;
    }), "native enumeration reorder retains BSP topology and ratios");
    check(board.restore(before,windows) && board.solve().visible.size() == 4 && board.model().groups().empty(),
          "board transaction undo restores membership and geometry together");
    check(board.join(3,1,windows), "second group after undo");
    check(board.leafFor(1) > leaf, "undo never reuses released synthetic leaf identity");
    windows.erase(std::remove_if(windows.begin(),windows.end(),[](const auto& entry){return entry.window == 3;}),windows.end());
    check(board.synchronize(windows,scope,{-1600,-1000,1600,1000},10,28) == tiletree::Status::Ready &&
          board.model().groups().empty() && !board.leafFor(3), "closing active tab dissolves obsolete group without stale slot");
    windows.front().window = UINT64_MAX;
    check(board.synchronize(windows,scope,{-1600,-1000,1600,1000},10,28) == tiletree::Status::Ready && board.leafFor(UINT64_MAX),
          "64-bit client generation is not packed into group or synthetic leaf domain");
    auto constrainedWindows = fixture(2);
    for (auto& window : constrainedWindows) window.minimum = {100,100};
    tilegroups::Board constrained;
    check(constrained.synchronize(constrainedWindows,scope,{0,0,600,120},10,28) == tiletree::Status::Ready,
          "header rejection fixture fits two ordinary windows");
    auto firstLeaf = constrained.leafFor(1);
    check(!constrained.join(2,1,constrainedWindows) && constrained.model().groups().empty() &&
          constrained.leafFor(1) == firstLeaf && constrained.solve().visible.size() == 2,
          "failed header fit leaves native plan, membership and identities unchanged");
    check(constrained.synchronize(constrainedWindows,scope,{0,0,600,600},10,28) == tiletree::Status::Ready &&
          constrained.join(2,1,constrainedWindows), "same grouping succeeds when actual work area permits header");
    auto joinedBefore = constrained;
    auto originalSolution = constrained.solve();
    constrainedWindows.front().minimum = {10000,10000};
    check(constrained.synchronize(constrainedWindows,scope,{0,0,600,600},10,28) == tiletree::Status::InsufficientSpace &&
          constrained.leafFor(1) == joinedBefore.leafFor(1) && equalRect(constrained.solve().visible.front().geometry.content,originalSolution.visible.front().geometry.content),
          "failed constraint refresh preserves last accepted group plan atomically");
}
static void randomizedBoards() {
    std::mt19937 random(0x424f4152);
    tilegroups::Scope scope{0,L"display-a"};
    for (int sample = 0; sample < 30; ++sample) {
        auto windows = fixture(20);
        for (auto& window : windows) window.minimum = {20,20};
        tilegroups::Board board;
        check(board.synchronize(windows,scope,{-8000,-6000,8000,6000},8,28) == tiletree::Status::Ready,
              "random group scene starts with room for all actual windows");
        tilegroups::WindowId next = 21;
        for (int operation = 0; operation < 80; ++operation) {
            auto first = random()%windows.size(), second = random()%windows.size();
            auto before = board;
            bool changed = false;
            switch (random()%8) {
            case 0: changed = board.join(windows[first].window,windows[second].window,windows); break;
            case 1: changed = board.leave(windows[first].window,windows); break;
            case 2: changed = board.dissolve(windows[first].window,windows); break;
            case 3: board.select(windows[first].window,windows); break;
            case 4: windows[first].available = !windows[first].available; break;
            case 5: windows[first].groupable = !windows[first].groupable; break;
            case 6: windows[first].window = next++; break;
            case 7: std::shuffle(windows.begin(),windows.end(),random); break;
            }
            check(board.synchronize(windows,scope,{-8000,-6000,8000,6000},8,28) == tiletree::Status::Ready,
                  "random layout reconcile handles native state and enumeration changes");
            if (changed && random()%4 == 0) check(board.restore(before,windows), "whole-board undo handles current live input");
            verify(board.model(),windows);
            auto solved = board.solve();
            check(solved.status == tiletree::Status::Ready, "accepted persistent group scene remains solvable");
            std::set<tilegroups::WindowId> placed(solved.parked.begin(),solved.parked.end());
            std::set<tilegroups::WindowId> leaves;
            for (const auto& placement : solved.visible) {
                check(placed.insert(placement.slot.window).second && leaves.insert(placement.leaf).second,
                      "each actual window and leaf has exactly one native disposition");
                check(placement.geometry.status == tiletree::Status::Ready &&
                      placement.geometry.content.w >= placement.slot.minimum.w && placement.geometry.content.h >= placement.slot.minimum.h,
                      "all native content plans respect tab aggregate minimum");
                check(placement.geometry.content.x >= -8000 && placement.geometry.content.y >= -6000 &&
                      placement.geometry.content.x + placement.geometry.content.w <= 0 && placement.geometry.content.y + placement.geometry.content.h <= 0,
                      "all native content plans remain inside negative-coordinate work area");
            }
            check(placed.size() == std::size_t(std::count_if(windows.begin(),windows.end(),[](const auto& window){return window.groupable && window.available;})),
                  "accepted scene covers exactly all currently available groupable windows");
        }
    }
}
int main() {
    try {
        lifecycle(); history(); invalidInput(); sizing(); randomized(); boardTests(); randomizedBoards();
        std::cout << groupChecks << " tiling group model checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL tiling groups: " << error.what() << '\n';
        return 1;
    }
}
