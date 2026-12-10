#pragma once
#include "tiling_group_layout.hpp"
#include "tiling_interaction.hpp"

namespace grouped {
struct State {
    int space;
    std::wstring monitor;
    tilegroups::Board board;
    tilegroups::BoardSolution last;
    std::vector<tilegroups::Board> history;
};
inline std::deque<State> states; // a deque: references handed out by stateFor() survive later push_back calls
inline tiletree::WindowId pendingJoin = 0;
inline void clearHistory(int source, int destination) {
    for (auto& state : states) if (state.space == source || state.space == destination) state.history.clear();
}
inline void cleanup() {
    states.erase(std::remove_if(states.begin(), states.end(), [](const auto& state) {
        return state.space >= spaces || !monitorRegistry.resolve(state.monitor);
    }), states.end());
    if (!smart::clientFor(pendingJoin)) pendingJoin = 0;
}
inline State& stateFor(HMONITOR monitor) {
    auto name = smart::monitorName(monitor);
    for (auto& state : states) if (state.space == current && state.monitor == name) return state;
    states.push_back({current, name});
    return states.back();
}
inline std::vector<tilegroups::Window> input(HMONITOR monitor, bool measure = false) {
    auto dpi = monitorDpi(monitor);
    std::vector<tilegroups::Window> result;
    for (auto& client : clients) if (valid(client) && client.space == current && monitorFor(client) == monitor) {
        bool groupable = !client.floating && !client.smartFloating && !smart::fullscreen(client);
        bool available = !client.hidden && IsWindowVisible(client.w) && (!IsIconic(client.w) || client.ribbonParked);
        result.push_back({client.generation, {current,smart::monitorName(monitor)},
                          ribbon::minimum(client,dpi,measure && groupable && available), available, groupable});
    }
    return result;
}
inline tiletree::Status synchronize(State& state, HMONITOR monitor, const std::vector<tilegroups::Window>& windows) {
    auto dpi = monitorDpi(monitor);
    auto area = workArea(monitor,dpi);
    return state.board.synchronize(windows,{current,state.monitor},
        {area.left,area.top,area.right-area.left,area.bottom-area.top},MulDiv(gap,dpi,96),MulDiv(28,dpi,96));
}
inline void save(State& state, const tilegroups::Board& before) {
    if (state.history.size() == 20) state.history.erase(state.history.begin());
    state.history.push_back(before);
}
inline void apply(State& state, HMONITOR monitor) {
    state.last = state.board.solve();
    if (state.last.status != tiletree::Status::Ready) return;
    std::set<tiletree::WindowId> parked(state.last.parked.begin(),state.last.parked.end());
    auto protectedOwners = liveResizing ? std::set<tiletree::WindowId>{} : ribbon::popupOwners();
    for (auto& client : clients) if (valid(client) && client.space == current && monitorFor(client) == monitor && client.ribbonParked &&
        (!parked.count(client.generation) || client.floating || client.smartFloating || protectedOwners.count(client.generation)))
        ribbon::transition(client,false);
    for (const auto& placement : state.last.visible) if (auto client = smart::clientFor(placement.slot.window)) {
        if (GetPropW(client->w, cloak::ParkedMark) && !IsIconic(client->w)) smart::position(*client, placement.geometry.content);
        ribbon::transition(*client,false);
        if (!IsIconic(client->w)) smart::position(*client,placement.geometry.content);
    }
    for (auto generation : state.last.parked) if (auto client = smart::clientFor(generation))
        if (!protectedOwners.count(generation)) ribbon::transition(*client,true);
}
inline void select(HWND window, bool restoreMinimized) {
    if (!groupTiling || !tiling) return;
    auto client = find(window);
    if (!client || client->space != current || client->floating || client->smartFloating || client->hidden ||
        !IsWindowVisible(window) || smart::fullscreen(*client)) return;
    auto monitor = monitorFor(*client);
    auto& state = stateFor(monitor);
    bool claimed = restoreMinimized && IsIconic(window) && !client->ribbonParked;
    if (claimed) {
        if (!state.board.model().groupFor(client->generation) ||
            !SetPropW(window,L"NotNow.RibbonParked",(HANDLE)(UINT_PTR)GetCurrentProcessId())) return;
        client->ribbonParked = true;
        client->ribbonGoal = 0;
        client->ribbonFailed = false;
        client->ribbonAttempts = 0;
        client->ribbonAt = 0;
    }
    auto windows = input(monitor);
    if (state.board.select(client->generation,windows)) {
        for (auto& other : clients) if (other.space == current) other.ribbonRestoreReveal = false;
        if (claimed) client->ribbonRestoreReveal = true;
        ribbon::transition(*client,false);
    } else if (claimed) ribbon::clearParking(*client);
}
inline void arrange(HMONITOR monitor) {
    auto& state = stateFor(monitor);
    auto windows = input(monitor,true);
    auto status = synchronize(state,monitor,windows);
    for (std::size_t attempt = 0; status != tiletree::Status::Ready && attempt < windows.size(); ++attempt) {
        Client* victim = nullptr;
        for (const auto& window : windows) if (window.groupable && window.available)
            if (auto candidate = smart::clientFor(window.window)) if (!victim || candidate->generation > victim->generation) victim = candidate;
        if (!victim) break;
        smart::defer(*victim,1);
        ribbon::transition(*victim,false);
        windows = input(monitor);
        status = synchronize(state,monitor,windows);
    }
    if (status != tiletree::Status::Ready) {
        for (auto& client : clients) if (client.space == current && valid(client) && monitorFor(client) == monitor && client.ribbonParked)
            ribbon::transition(client,false);
        return;
    }
    auto protectedOwners = ribbon::popupOwners();
    std::set<tilegroups::GroupId> handled;
    for (auto& client : clients) if (client.space == current && valid(client) && monitorFor(client) == monitor) {
        if (cloak::parkedRevealedExternally(client.w, client.ribbonParked, client.ribbonGoal, client.hidden)) {
            state.board.select(client.generation,windows);
            ribbon::clearParking(client);
        }
        if (protectedOwners.count(client.generation)) if (auto group = state.board.model().groupFor(client.generation)) {
            auto id = group->id;
            if (!handled.insert(id).second) state.board.dissolve(client.generation,windows);
            else state.board.select(client.generation,windows);
            ribbon::transition(client,false);
        }
    }
    apply(state,monitor);
}
inline void undo(State& state, HMONITOR monitor) {
    if (state.history.empty()) return;
    if (state.board.restore(state.history.back(),input(monitor))) state.history.pop_back();
    else PostMessageW(host.window,EV_TILING_NOTICE,5,0);
}
inline void command(int operation, HWND window) {
    if (!groupTiling || !tiling) return;
    auto client = find(window);
    if (!client) client = find(focused[current]);
    if (operation == UndoTiling && (!client || client->space != current)) {
        for (auto& state : states) if (state.space == current && !state.history.empty()) {
            auto monitor = monitorRegistry.resolve(state.monitor);
            if (monitor) undo(state,monitor);
            return;
        }
    }
    if (!client || client->space != current || client->floating || client->smartFloating) {pendingJoin = 0;return;}
    auto monitor = monitorFor(*client);
    auto& state = stateFor(monitor);
    auto windows = input(monitor);
    if (operation == GroupBegin) {pendingJoin = client->generation;return;}
    auto before = state.board;
    bool changed = false;
    if (operation == GroupJoin) {
        auto source = smart::clientFor(pendingJoin);
        pendingJoin = 0;
        if (source && source->space == current && monitorFor(*source) == monitor && !source->floating && !source->smartFloating)
            changed = state.board.join(source->generation,client->generation,windows);
        if (!changed) PostMessageW(host.window,EV_TILING_NOTICE,14,0);
    } else if (operation == GroupLeave) changed = state.board.leave(client->generation,windows);
    else if (operation == GroupDissolve) changed = state.board.dissolve(client->generation,windows);
    else if (operation == UndoTiling) {undo(state,monitor);return;}
    else if (operation == GrowMaster || operation == ShrinkMaster)
        changed = state.board.adjust(client->generation,operation == GrowMaster ? 500 : -500);
    else if (operation == GroupSelect) {select(client->w,true);return;}
    else if (operation == GroupPrevious || operation == GroupNext) {
        for (auto& entry : windows) if (auto target = smart::clientFor(entry.window))
            if (!target->hidden && IsWindowVisible(target->w)) entry.available = true;
        auto next = state.board.model().neighbor(client->generation,operation == GroupNext ? 1 : -1,windows);
        if (auto target = smart::clientFor(next)) {select(target->w,true);focusWindow(target->w);}
        return;
    } else {
        auto view = state.board.solve();
        tiletree::WindowId next = 0;
        if (operation == FocusNext || operation == FocusPrevious) {
            auto found = std::find_if(view.visible.begin(),view.visible.end(),[&](const auto& item){return item.leaf == state.board.leafFor(client->generation);});
            if (!view.visible.empty()) {
                auto index = found == view.visible.end() ? 0 : std::size_t(found-view.visible.begin());
                index = (index + (operation == FocusNext ? 1 : view.visible.size()-1)) % view.visible.size();
                next = view.visible[index].slot.window;
            }
        } else if (operation >= FocusLeft && operation <= SwapDown) {
            bool swapping = operation >= SwapLeft;
            tiletree::Solution geometry;
            for (const auto& placement : view.visible) geometry.placements.push_back({placement.slot.window,placement.geometry.content});
            next = tiletree::neighbor(geometry,client->generation,(tiletree::Direction)(operation-(swapping ? SwapLeft : FocusLeft)));
            if (swapping) changed = state.board.swap(client->generation,next);
        }
        if (!changed && !(operation >= SwapLeft && operation <= SwapDown))
            if (auto target = smart::clientFor(next)) focusWindow(target->w);
    }
    if (changed) save(state,before);
}
inline void nativeState(HWND window, DWORD event) {
    if (!groupTiling || event != EVENT_SYSTEM_MINIMIZEEND) return;
    auto client = find(window);
    if (!client) return;
    bool expected = client->ribbonRestorePending;
    client->ribbonRestorePending = false;
    if (!tiling || client->space != current || client->floating || client->smartFloating) return;
    if (expected) {
        if (client->ribbonRestoreReveal) {select(window);return;}
        return;
    }
    if (client->ribbonParked) {
        client->ribbonGoal = 1;
        select(window);
        client->ribbonRestoreReveal = true;
        ribbon::transition(*client,false);
    }
}
inline void foreground(HWND window) {
    if (!groupTiling || window != GetForegroundWindow()) return;
    auto owner = GetAncestor(window,GA_ROOTOWNER);
    select(owner ? owner : window);
    PostMessageW(host.window,EV_REFRESH,0,0);
}
inline const tilegroups::PlacedSlot* tabDropTarget(const tilegroups::BoardSolution& last, tiletree::WindowId moving, POINT cursor,
                                                  int tabBand, RECT* fullOut = nullptr) {
    for (const auto& placement : last.visible) {
        if (placement.slot.window == moving) continue;
        const auto& g = placement.geometry;
        int top = g.header.h > 0 ? g.header.y : g.content.y;
        int left = g.header.h > 0 ? g.header.x : g.content.x;
        int headerBottom = g.header.h > 0 ? g.header.y + g.header.h : top + tabBand;
        if (cursor.x >= left && cursor.x < left + g.content.w && cursor.y >= top && cursor.y < headerBottom) {
            if (fullOut) *fullOut = {left, top, left + g.content.w, g.content.y + g.content.h};
            return &placement;
        }
    }
    return nullptr;
}
struct DropHit {
    tiletree::DropZone zone = tiletree::DropZone::None;
    tiletree::WindowId target = 0;
    layout::Rect bounds{};
    layout::Rect targetBounds{};
    bool tab = false;
    bool allowed = false;
};
// The cell under the pointer: the tab strip joins the group, the centre swaps, an edge inserts beside that cell.
// `allowed` is false when the tree cannot make the split (the overlay then says there is no room).
inline DropHit hitDrop(const State& state, tiletree::WindowId moving, POINT cursor, int tabBand) {
    DropHit result;
    if (!state.board.leafFor(moving)) return result;
    RECT tabBounds{};
    if (auto* target = tabDropTarget(state.last, moving, cursor, tabBand, &tabBounds)) {
        result.tab = true;
        result.allowed = true;
        result.zone = tiletree::DropZone::Tab;
        result.target = target->slot.window;
        result.bounds = {tabBounds.left, tabBounds.top, tabBounds.right - tabBounds.left, tabBounds.bottom - tabBounds.top};
        return result;
    }
    for (const auto& placement : state.last.visible) {
        if (placement.slot.window == moving) continue;
        bool mine = false;
        for (auto member : placement.slot.members)
            if (member == moving) mine = true;
        if (mine) continue;
        const auto& content = placement.geometry.content;
        auto zone = tiletree::dropZone(content, cursor.x, cursor.y);
        if (zone == tiletree::DropZone::None) continue;
        result.zone = zone;
        result.target = placement.slot.window;
        result.targetBounds = content;
        auto board = state.board;
        if (board.nudge(moving, result.target, zone)) {
            auto solved = board.solve();
            for (const auto& placed : solved.visible) {
                bool found = placed.slot.window == moving;
                if (!found)
                    for (auto member : placed.slot.members)
                        if (member == moving) found = true;
                if (!found) continue;
                result.bounds = placed.geometry.content;
                result.allowed = true;
                break;
            }
        }
        if (!result.allowed) result.bounds = content;
        return result;
    }
    return result;
}
inline void finishDrag(Client& client, const RECT& before, const RECT& after, bool resized, HMONITOR monitor, const POINT* dropAt = nullptr) {
    client.monitorOverride = dragOverride;
    client.preferredMonitor = dragPreference;
    if (!resized && dropAt)
        if (auto under = MonitorFromPoint(*dropAt, MONITOR_DEFAULTTONULL)) monitor = under;
    auto& state = stateFor(dragMonitor);
    auto snapshot = state.board;
    if (monitor != dragMonitor) {
        clearHistory(current,current);
        state.board.leave(client.generation,input(dragMonitor));
        client.monitorOverride = monitor;
        client.preferredMonitor = smart::monitorName(monitor);
        return;
    }
    if (!resized) {
        POINT cursor{};
        if (dropAt) cursor = *dropAt;
        else GetCursorPos(&cursor);
        auto hit = hitDrop(state, client.generation, cursor, MulDiv(34, monitorDpi(monitor), 96));
        if (hit.tab) {
            if (state.board.join(client.generation, hit.target, input(dragMonitor))) save(state, snapshot);
            return;
        }
        if (hit.target && hit.allowed && state.board.nudge(client.generation, hit.target, hit.zone)) save(state, snapshot);
        return;
    }
    auto left = std::abs(after.left-before.left), right = std::abs(after.right-before.right);
    auto top = std::abs(after.top-before.top), bottom = std::abs(after.bottom-before.bottom);
    bool wantH = std::max(left, right) > 2;
    bool wantV = std::max(top, bottom) > 2;
    bool changed = false;
    if (wantH) {
        bool trailingH = right >= left;
        if (state.board.resize(client.generation, tiletree::Axis::Horizontal, trailingH, trailingH ? after.right : after.left))
            changed = true;
    }
    if (wantV) {
        bool trailingV = bottom >= top;
        int coordV = trailingV ? after.bottom : after.top;
        if (!trailingV && state.board.model().groupFor(client.generation)) coordV -= MulDiv(28, monitorDpi(monitor), 96);
        if (state.board.resize(client.generation, tiletree::Axis::Vertical, trailingV, coordV)) changed = true;
    }
    if (changed) save(state, snapshot);
}
}
