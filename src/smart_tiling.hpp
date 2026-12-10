#pragma once
#include "tiling_tree.hpp"
#include "tiling_interaction.hpp"
#include "tiling_scene.hpp"
#include "tiling_workspace.hpp"
#include <memory>
#include <deque>

namespace smart {
struct State {
    int space;
    std::wstring monitor;
    tiletree::Tree tree;
    tiletree::Solution last;
    std::vector<tiletree::WindowId> members;
};
inline std::deque<State> states; // a deque: references handed out by stateFor() survive later push_back calls
struct SpaceTransfer {
    int source, destination;
    tiletree::WindowId window;
    std::wstring preference, monitor;
};
struct Snapshot : tiletree::Scene {
    std::shared_ptr<SpaceTransfer> transfer;
    Snapshot(tiletree::Scene scene, std::shared_ptr<SpaceTransfer> transaction = {})
        : tiletree::Scene(std::move(scene)), transfer(std::move(transaction)) {}
};
struct History {
    int space;
    std::vector<Snapshot> entries;
};
inline std::vector<History> histories;
inline void upgradedIdentities(const std::vector<monitorid::Entry>& previous) {
    for (const auto& before : previous) {
        auto after = monitorRegistry.key(before.handle);
        if (before.key.rfind(L"gdi:", 0) != 0 || after.rfind(L"device:", 0) != 0) continue;
        for (auto& state : states)
            if (state.monitor == before.key) state.monitor = after;
        for (std::size_t index = states.size(); index > 0; --index) {
            auto& state = states[index - 1];
            auto duplicate = std::find_if(states.begin(), states.begin() + index - 1, [&](const auto& other) {
                return other.space == state.space && other.monitor == state.monitor;
            });
            if (duplicate != states.begin() + index - 1) {
                duplicate->tree = state.tree;
                duplicate->last = state.last;
                duplicate->members = state.members;
                states.erase(states.begin() + index - 1);
            }
        }
        for (auto& client : clients) if (client.preferredMonitor == before.key) client.preferredMonitor = after;
        if (dragPreference == before.key) dragPreference = after;
        for (auto& history : histories)
            for (auto& snapshot : history.entries)
                for (auto& board : snapshot.boards) if (board.monitor == before.key) board.monitor = after;
        for (auto& history : histories)
            for (auto& snapshot : history.entries)
                if (snapshot.transfer) {
                    if (snapshot.transfer->preference == before.key) snapshot.transfer->preference = after;
                    if (snapshot.transfer->monitor == before.key) snapshot.transfer->monitor = after;
                }
    }
}
inline std::uint64_t repositionCount = 0;
inline std::uint64_t rejectedCount = 0;

inline void notice(Client& client, int reason) {
    auto packet = ((WPARAM)client.generation << 8) | (reason & 255);
    PostMessageW(host.window, EV_TILING_NOTICE, packet, (LPARAM)client.w);
}

inline std::wstring monitorName(HMONITOR monitor) {
    return monitorRegistry.key(monitor);
}

inline State& stateForSpace(int space, HMONITOR monitor) {
    auto name = monitorName(monitor);
    for (auto& state : states)
        if (state.space == space && state.monitor == name) return state;
    states.push_back({space, name});
    return states.back();
}
inline State& stateFor(HMONITOR monitor) { return stateForSpace(current, monitor); }

inline Client* clientFor(tiletree::WindowId generation) {
    for (auto& client : clients)
        if (client.generation == generation && valid(client)) return &client;
    return nullptr;
}

inline void save(State& state, tiletree::WindowId moving = 0);
inline bool undo(Client* client);
inline tiletree::Scene scene(tiletree::WindowId moving = 0);
inline bool commit(const tiletree::Scene& proposal);
inline layout::Size cachedMinimum(const Client& client, UINT dpi);

inline void defer(Client& client, int reason) {
    if (client.smartFloating) return;
    client.smartFloating = true;
    client.deferReason = reason;
    client.deferEpoch = displayEpoch;
    client.monitorMovePending = false;
    client.positionedAt = 0;
    ++rejectedCount;
    startupLog(host, reason == 13 ? L"Groups: unsafe parking rejected; window remains accessible."
                                : reason == 12 ? L"Ribbon: unsafe parking rejected; window remains accessible."
                                : reason == 1 ? L"Smart tiling: insufficient space; window remains floating."
                                : L"Smart tiling: window rejected geometry; window remains floating.");
    notice(client, reason);
}

inline layout::Size minimum(Client& client, UINT dpi) {
    auto required = minimumSize(client, dpi);
    required.w = std::max(required.w, MulDiv(smartMinimumWidth, dpi, 96));
    required.h = std::max(required.h, MulDiv(smartMinimumHeight, dpi, 96));
    return required;
}

inline bool fullscreen(const Client& client) {
    return borderlessFullscreen(client.w);
}

inline bool active(const Client& client) {
    return !client.hidden && !IsIconic(client.w) && IsWindowVisible(client.w) && !fullscreen(client);
}
inline void externalMoves(const std::vector<monitorid::Entry>& previous) {
    for (auto& client : clients) {
        if (!valid(client) || client.preferredMonitor.empty()) continue;
        auto preferred = monitorRegistry.resolve(client.preferredMonitor);
        bool reconnected = preferred && std::none_of(previous.begin(), previous.end(), [&](const auto& entry) {
            return entry.key == client.preferredMonitor;
        });
        if (reconnected) client.monitorMovePending = true;
        if (client.hidden || !IsWindowVisible(client.w) || IsIconic(client.w) || client.floating || client.smartFloating) continue;
        auto actual = MonitorFromWindow(client.w, MONITOR_DEFAULTTONEAREST);
        auto decision = tiletree::route(preferred != nullptr, preferred == actual, client.w == dragging,
                                        fullscreen(client), client.monitorMovePending, reconnected);
        if (decision == tiletree::Route::AdoptActual) {
            client.preferredMonitor = monitorName(actual);
            client.monitorOverride = actual;
            client.minimumChecked = 0;
        }
    }
}

inline void position(Client& client, layout::Rect target) {
    if (!valid(client)) return;
    if (liveResizing) { // a border is being dragged: the others follow at once, no retry bookkeeping; the held window is left alone
        if (client.w == dragging || IsZoomed(client.w)) return;
        RECT outer{};
        if (!GetWindowRect(client.w, &outer)) return;
        RECT expected = visibleTarget(client, outer, RECT{target.x, target.y, target.x + target.w, target.y + target.h});
        if (!EqualRect(&outer, &expected)) placeTile(client.w, expected);
        return;
    }
    if (keepUserMaximized(client, RECT{target.x,target.y,target.x+target.w,target.y+target.h})) return;
    if (IsZoomed(client.w)) {
        auto now = GetTickCount64();
        if (!client.positionedAt || now - client.positionedAt >= 250) {
            if (++client.positionAttempts > 3) {
                defer(client, 2);
                SetTimer(sink, 2, 16, nullptr);
                return;
            }
            client.positionedAt = now;
            ShowWindowAsync(client.w, SW_RESTORE);
        }
        SetTimer(sink, 2, 100, nullptr);
        return;
    }
    RECT outer{};
    if (!GetWindowRect(client.w, &outer)) return;
    bool fresh = !client.placed;
    client.placed = true;
    client.zoomFitted = false;
    client.nativeMaximized = false;
    RECT expected=visibleTarget(client,outer,RECT{target.x,target.y,target.x+target.w,target.y+target.h});
    if (EqualRect(&outer, &expected)) {
        client.monitorMovePending = false;
        client.positionedAt = 0;
        client.positionAttempts = 0;
        return;
    }
    auto now = GetTickCount64();
    if (!EqualRect(&client.expectedBounds, &expected)) {
        client.expectedBounds = expected;
        client.positionAttempts = 0;
        client.positionedAt = 0;
    }
    if (client.positionedAt && now - client.positionedAt < 250) {
        SetTimer(sink, 2, 100, nullptr);
        return;
    }
    if (client.positionAttempts >= 3) {
        defer(client, 2);
        SetTimer(sink, 2, 16, nullptr);
        return;
    }
    ++client.positionAttempts;
    ++repositionCount;
    client.positionedAt = now;
    if (!placeTile(client.w, expected, fresh)) { // glides when motion allows it, else an asynchronous SetWindowPos
        defer(client, 2);
    }
    SetTimer(sink, 2, 16, nullptr);
}

inline void arrangeLive(HMONITOR monitor) {
    auto& state = stateFor(monitor);
    auto dpi = monitorDpi(monitor);
    auto work = workArea(monitor, dpi);
    layout::Rect area{work.left, work.top, work.right - work.left, work.bottom - work.top};
    int spacing = MulDiv(gap, dpi, 96);
    auto solution = state.tree.solve(area, spacing);
    state.last = solution;
    if (solution.status != tiletree::Status::Ready) return;
    for (const auto& placement : solution.placements)
        if (auto client = clientFor(placement.window)) {
            client->overlapping = false;
            position(*client, placement.bounds);
        }
}
inline void arrange(HMONITOR monitor) {
    auto& state = stateFor(monitor);
    auto dpi = monitorDpi(monitor);
    auto work = workArea(monitor, dpi);
    layout::Rect area{work.left, work.top, work.right - work.left, work.bottom - work.top};
    int spacing = MulDiv(gap, dpi, 96);
    state.members = state.tree.windows();
    state.members.erase(std::remove_if(state.members.begin(), state.members.end(), [&](auto generation) {
        auto client = clientFor(generation);
        if (client && client->space == current && !client->floating && !client->smartFloating &&
            monitorFor(*client) == monitor) {
            state.tree.setActive(generation, active(*client));
            if (active(*client)) state.tree.setMinimum(generation, minimum(*client, dpi));
            return false;
        }
        state.tree.remove(generation);
        return true;
    }), state.members.end());

    auto solution = state.tree.solve(area, spacing);
    while (solution.status == tiletree::Status::InsufficientSpace) {
        Client* newest = nullptr;
        for (auto generation : state.members)
            if (auto client = clientFor(generation))
                if (active(*client) && (!newest || client->generation > newest->generation)) newest = client;
        if (!newest) break;
        defer(*newest, 1);
        state.tree.remove(newest->generation);
        state.members.erase(std::remove(state.members.begin(), state.members.end(), newest->generation), state.members.end());
        solution = state.tree.solve(area, spacing);
    }

    for (auto& client : clients) {
        if (client.space != current || client.floating || client.smartFloating || !valid(client) ||
            monitorFor(client) != monitor || state.tree.contains(client.generation)) continue;
        if (!client.generation && !assignGeneration(client)) continue;
        auto proposal = state.tree;
        tiletree::WindowId target = 0;
        layout::Rect targetBounds{};
        auto remembered = find(focused[current]);
        for (const auto& placement : solution.placements) {
            if (!target || 1LL * placement.bounds.w * placement.bounds.h > 1LL * targetBounds.w * targetBounds.h) {
                target = placement.window;
                targetBounds = placement.bounds;
            }
        }
        if (remembered && remembered->w != client.w)
            for (const auto& placement : solution.placements)
                if (placement.window == remembered->generation) {
                    target = placement.window;
                    targetBounds = placement.bounds;
                    break;
                }
        for (const auto& placement : solution.placements)
            if (placement.window == client.insertionAnchor) {
                target = placement.window;
                targetBounds = placement.bounds;
                break;
            }
        if (!target && !state.members.empty()) target = state.members.front();
        auto axis = targetBounds.w >= targetBounds.h ? tiletree::Axis::Horizontal : tiletree::Axis::Vertical;
        if (smartInsertion == L"horizontal") axis = tiletree::Axis::Horizontal;
        if (smartInsertion == L"vertical") axis = tiletree::Axis::Vertical;
        if (!proposal.insert(client.generation, target, axis, false, 5000, minimum(client, dpi))) {
            defer(client, 1);
            continue;
        }
        proposal.setActive(client.generation, active(client));
        auto candidate = proposal.solve(area, spacing);
        if (candidate.status != tiletree::Status::Ready) {
            defer(client, 1);
            continue;
        }
        state.tree = std::move(proposal);
        state.members.push_back(client.generation);
        if (client.preferredMonitor.empty()) client.preferredMonitor = state.monitor;
        solution = std::move(candidate);
    }
    state.last = solution;
    if (solution.status != tiletree::Status::Ready) return;
    for (const auto& placement : solution.placements)
        if (auto client = clientFor(placement.window)) {
            client->overlapping = false;
            position(*client, placement.bounds);
        }
}

inline void adjust(HWND window, int delta) {
    auto client = find(window);
    if (!client) return;
    auto& state = stateFor(monitorFor(*client));
    auto candidate = state.tree;
    if (!candidate.adjustParentRatio(client->generation, delta)) return;
    save(state);
    state.tree = std::move(candidate);
}

inline void command(int operation, HWND window) {
    auto client = find(window);
    if (!client) client = find(focused[current]);
    if (operation == UndoTiling) { undo(client); return; }
    if (!client || client->space != current) return;
    auto& state = stateFor(monitorFor(*client));
    auto candidate = scene();
    if (operation == FocusNext || operation == FocusPrevious) { // walk the tiles in tree order, wrapping around
        auto solution = candidate.geometry();
        auto& list = solution.placements;
        auto at = std::find_if(list.begin(), list.end(), [&](const auto& entry) { return entry.window == client->generation; });
        if (at == list.end() || list.size() < 2) return;
        int count = (int)list.size(), start = (int)(at - list.begin());
        for (int step = 1; step < count; ++step) {
            int index = ((start + (operation == FocusNext ? step : -step)) % count + count) % count;
            if (auto target = clientFor(list[index].window)) { focusWindow(target->w); return; }
        }
        return;
    }
    bool swapping = operation >= SwapLeft;
    auto direction = (tiletree::Direction)(operation - (swapping ? SwapLeft : FocusLeft));
    auto neighbor = tiletree::neighbor(candidate.geometry(), client->generation, direction);
    auto target = clientFor(neighbor);
    if (!target) return;
    if (!swapping) focusWindow(target->w);
    else {
        auto destination = candidate.owner(target->generation);
        if (!destination) return;
        auto targetMonitor = monitorRegistry.resolve(destination->monitor);
        auto sourceMonitor = monitorFor(*client);
        if (!candidate.transfer(client->generation, destination->monitor, target->generation, tiletree::DropZone::Swap,
                                 cachedMinimum(*client, monitorDpi(targetMonitor)), cachedMinimum(*target, monitorDpi(sourceMonitor)))) {
            notice(*client, 3);
            return;
        }
        save(state);
        commit(candidate);
    }
}

struct Drop {
    bool found = false;
    TilingPreview preview;
    tiletree::Scene scene;
};

inline layout::Size cachedMinimum(const Client& client, UINT dpi) {
    auto width = client.minimumTrack.x > 0 ? client.minimumTrack.x : GetSystemMetricsForDpi(SM_CXMINTRACK, dpi);
    auto height = client.minimumTrack.y > 0 ? client.minimumTrack.y : GetSystemMetricsForDpi(SM_CYMINTRACK, dpi);
    if (client.minimumDpi && client.minimumDpi != dpi) {
        width = MulDiv(width, dpi, client.minimumDpi);
        height = MulDiv(height, dpi, client.minimumDpi);
    }
    RECT outer{}, visible{};
    GetWindowRect(client.w, &outer);
    visible = outer;
    DwmGetWindowAttribute(client.w, DWMWA_EXTENDED_FRAME_BOUNDS, &visible, sizeof(visible));
    width -= (outer.right - outer.left) - (visible.right - visible.left);
    height -= (outer.bottom - outer.top) - (visible.bottom - visible.top);
    return {std::max({1, (int)width, MulDiv(smartMinimumWidth, dpi, 96)}),
            std::max({1, (int)height, MulDiv(smartMinimumHeight, dpi, 96)})};
}

inline bool activeInSpace(const Client& client) {
    return !IsIconic(client.w) && (client.hidden || IsWindowVisible(client.w)) && !borderlessFullscreen(client.w, true);
}
inline tiletree::Scene sceneForSpace(int space, tiletree::WindowId moving = 0) {
    tiletree::Scene result;
    for (auto monitor : monitors) {
        auto key = monitorName(monitor);
        if (key.empty()) continue;
        auto dpi = monitorDpi(monitor);
        auto area = workArea(monitor, dpi);
        tiletree::Board board{key, {}, {area.left, area.top, area.right - area.left, area.bottom - area.top}, MulDiv(gap, dpi, 96)};
        for (const auto& state : states)
            if (state.space == space && state.monitor == key) { board.tree = state.tree; break; }
        for (auto generation : board.tree.windows()) {
            auto client = clientFor(generation);
            if (!client || client->space != space || client->floating || client->smartFloating ||
                (moving && generation == moving && generation == dragGeneration ? monitor != dragMonitor : monitorFor(*client) != monitor))
                board.tree.remove(generation);
            else board.tree.setActive(generation, space == current ? active(*client) : activeInSpace(*client));
        }
        result.boards.push_back(std::move(board));
    }
    return result;
}
inline tiletree::Scene scene(tiletree::WindowId moving) { return sceneForSpace(current, moving); }

inline History& historyFor(int space) {
    auto found = std::find_if(histories.begin(), histories.end(), [&](const auto& history) { return history.space == space; });
    if (found == histories.end()) { histories.push_back({space, {}}); return histories.back(); }
    return *found;
}
inline void pushSnapshot(int space, tiletree::Scene snapshot, std::shared_ptr<SpaceTransfer> transfer = {}) {
    auto& history = historyFor(space);
    if (history.entries.size() >= 20) history.entries.erase(history.entries.begin());
    history.entries.emplace_back(std::move(snapshot), std::move(transfer));
}

inline void save(State& state, tiletree::WindowId moving) {
    if (state.space != current) return;
    pushSnapshot(current, scene(moving));
}

inline bool canCommit(const tiletree::Scene& proposal) {
    if (!proposal.valid()) return false;
    for (const auto& board : proposal.boards) if (!monitorRegistry.resolve(board.monitor)) return false;
    return true;
}
inline void applyScene(const tiletree::Scene& proposal, int space) {
    for (const auto& board : proposal.boards) {
        auto monitor = monitorRegistry.resolve(board.monitor);
        auto& state = stateForSpace(space, monitor);
        state.tree = board.tree;
        state.last = board.tree.solve(board.area, board.gap);
        state.members = board.tree.windows();
        for (auto generation : state.members)
            if (auto client = clientFor(generation)) {
                bool changed = client->preferredMonitor != board.monitor || client->smartFloating;
                client->monitorOverride = monitor;
                client->preferredMonitor = board.monitor;
                client->smartFloating = false;
                if (changed) {
                    client->monitorMovePending = MonitorFromWindow(client->w, MONITOR_DEFAULTTONEAREST) != monitor;
                    client->minimumChecked = 0;
                    client->positionedAt = 0;
                    client->positionAttempts = 0;
                }
            }
    }
}
inline bool commit(const tiletree::Scene& proposal) {
    if (!canCommit(proposal)) return false;
    applyScene(proposal, current);
    return true;
}

inline int restoredSpace(const Client& client, const SpaceTransfer* transfer) {
    return transfer && transfer->window == client.generation ? transfer->source : client.space;
}
inline bool normalizeSnapshot(tiletree::Scene& proposal, int space, const SpaceTransfer* transfer = nullptr) {
    auto live = sceneForSpace(space);
    for (auto iterator = proposal.boards.begin(); iterator != proposal.boards.end();) {
        auto available = live.board(iterator->monitor);
        for (auto generation : iterator->tree.windows()) {
            auto member = clientFor(generation);
            if (!member || restoredSpace(*member, transfer) != space || member->floating) iterator->tree.remove(generation);
            else {
                if (!available) return false;
                iterator->tree.setActive(generation, activeInSpace(*member));
                iterator->tree.setMinimum(generation, cachedMinimum(*member, monitorDpi(monitorRegistry.resolve(iterator->monitor))));
            }
        }
        if (!available) iterator = proposal.boards.erase(iterator);
        else { iterator->area = available->area; iterator->gap = available->gap; ++iterator; }
    }
    for (const auto& board : live.boards)
        if (!proposal.board(board.monitor)) proposal.boards.push_back({board.monitor, {}, board.area, board.gap});
    for (auto& member : clients) {
        auto generation = member.generation;
        if (!valid(member) || restoredSpace(member, transfer) != space || member.floating || member.smartFloating ||
            !generation || proposal.owner(generation)) continue;
        auto monitor = monitorFor(member);
        auto destination = proposal.board(monitorName(monitor));
        if (!destination) return false;
        auto solution = destination->tree.solve(destination->area, destination->gap);
        tiletree::WindowId target = 0;
        layout::Rect largest{};
        for (auto placement : solution.placements)
            if (!target || 1LL * placement.bounds.w * placement.bounds.h > 1LL * largest.w * largest.h) {
                target = placement.window;
                largest = placement.bounds;
            }
        auto leaves = destination->tree.windows();
        if (!target && !leaves.empty()) target = leaves.front();
        if (!destination->tree.insert(generation, target, largest.w >= largest.h ? tiletree::Axis::Horizontal : tiletree::Axis::Vertical,
                                       false, 5000, cachedMinimum(member, monitorDpi(monitor)))) return false;
        destination->tree.setActive(generation, activeInSpace(member));
    }
    return canCommit(proposal);
}
inline void undoNotice(Client* client, int reason) {
    if (client && valid(*client)) notice(*client, reason);
    else PostMessageW(host.window, EV_TILING_NOTICE, reason, 0);
}
inline bool undo(Client* client) {
    auto& history = historyFor(current);
    if (history.entries.empty()) return false;
    auto snapshot = history.entries.back();
    if (!snapshot.transfer) {
        if (!normalizeSnapshot(snapshot, current)) { undoNotice(client, 3); return false; }
        applyScene(snapshot, current);
        history.entries.pop_back();
        return true;
    }
    auto transfer = snapshot.transfer;
    if (transfer->source < 0 || transfer->source >= spaces || transfer->destination < 0 || transfer->destination >= spaces) {
        undoNotice(client, 5); return false;
    }
    int otherSpace = current == transfer->source ? transfer->destination : transfer->source;
    auto other = std::find_if(histories.begin(), histories.end(), [&](const auto& entry) { return entry.space == otherSpace; });
    if (other == histories.end() || other->entries.empty() || other->entries.back().transfer != transfer) {
        bool retained = other != histories.end() && std::any_of(other->entries.begin(), other->entries.end(),
                                                               [&](const auto& entry) { return entry.transfer == transfer; });
        if (!retained) history.entries.pop_back();
        undoNotice(client, 5); return false;
    }
    auto otherSnapshot = other->entries.back();
    auto moved = clientFor(transfer->window);
    if (moved && moved->space != transfer->destination) {
        undoNotice(client, 5); return false;
    }
    if (!normalizeSnapshot(snapshot, current, transfer.get()) || !normalizeSnapshot(otherSnapshot, otherSpace, transfer.get())) {
        undoNotice(client, 3); return false;
    }
    if (moved) moved->space = transfer->source;
    applyScene(snapshot, current);
    applyScene(otherSnapshot, otherSpace);
    if (moved && (moved->floating || moved->smartFloating)) {
        moved->preferredMonitor = transfer->preference;
        moved->monitorOverride = monitorRegistry.resolve(transfer->monitor);
    }
    historyFor(current).entries.pop_back();
    historyFor(otherSpace).entries.pop_back();
    return true;
}
inline bool moveSpace(Client& client, int destinationSpace) {
    if (!valid(client) || !client.generation || client.space < 0 || client.space >= spaces ||
        destinationSpace < 0 || destinationSpace >= spaces || destinationSpace == client.space) return false;
    auto source = sceneForSpace(client.space);
    auto destination = sceneForSpace(destinationSpace);
    auto beforeSource = source;
    auto beforeDestination = destination;
    if (!normalizeSnapshot(source, client.space) || !normalizeSnapshot(destination, destinationSpace)) {
        notice(client, 3); return false;
    }
    auto monitor = monitorFor(client);
    auto monitorKey = monitorName(monitor);
    if (!client.floating && !client.smartFloating) {
        auto board = destination.board(monitorKey);
        if (!board) return false;
        auto solution = board->tree.solve(board->area, board->gap);
        tiletree::WindowId target = 0;
        layout::Rect largest{};
        for (auto placement : solution.placements)
            if (!target || 1LL * placement.bounds.w * placement.bounds.h > 1LL * largest.w * largest.h) {
                target = placement.window; largest = placement.bounds;
            }
        if (auto remembered = find(focused[destinationSpace]))
            if (board->tree.contains(remembered->generation)) target = remembered->generation;
        auto leaves = board->tree.windows();
        if (!target && !leaves.empty()) target = leaves.front();
        auto axis = smartInsertion == L"vertical" ? tiletree::Axis::Vertical :
                    smartInsertion == L"horizontal" ? tiletree::Axis::Horizontal :
                    largest.w >= largest.h ? tiletree::Axis::Horizontal : tiletree::Axis::Vertical;
        if (!tiletree::transferWorkspace(source, destination, {client.generation, cachedMinimum(client, monitorDpi(monitor)),
                                                             activeInSpace(client)}, monitorKey, target, axis)) {
            notice(client, 3); return false;
        }
    }
    if (!canCommit(source) || !canCommit(destination)) { notice(client, 3); return false; }
    auto transfer = std::make_shared<SpaceTransfer>(SpaceTransfer{client.space, destinationSpace, client.generation,
                                                                client.preferredMonitor, monitorKey});
    pushSnapshot(client.space, beforeSource, transfer);
    pushSnapshot(destinationSpace, beforeDestination, transfer);
    client.space = destinationSpace;
    applyScene(source, transfer->source);
    applyScene(destination, transfer->destination);
    return true;
}

inline Drop prepareDrop(Client& client, HMONITOR monitor, POINT point) {
    Drop result;
    for (const auto& other : clients)
        if (other.space == current && !other.hidden && valid(other) && fullscreen(other) &&
            MonitorFromWindow(other.w, MONITOR_DEFAULTTONEAREST) == monitor) return result;
    auto name = monitorName(monitor);
    result.scene = scene(client.generation);
    auto destination = result.scene.board(name);
    if (!destination) return result;
    auto destinationArea = destination->area;
    auto destinationGap = destination->gap;
    tiletree::WindowId target = 0;
    auto solution = destination->tree.solve(destination->area, destination->gap);
    for (auto placement : solution.placements) {
        auto targetClient = clientFor(placement.window);
        if (!targetClient || !active(*targetClient) || targetClient->floating || targetClient->smartFloating ||
            targetClient->space != current || placement.window == client.generation) continue;
        auto zone = tiletree::dropZone(placement.bounds, point.x, point.y);
        if (zone == tiletree::DropZone::None) continue;
        target = placement.window;
        result.preview.zone = zone;
        result.preview.target = targetClient->w;
        auto bounds = placement.bounds;
        result.preview.targetBounds = {bounds.x, bounds.y, bounds.x + bounds.w, bounds.y + bounds.h};
        break;
    }
    if (!target) {
        if (!solution.placements.empty()) return result;
        auto area = destination->area;
        if (point.x < area.x || point.y < area.y || point.x >= area.x + area.w || point.y >= area.y + area.h) return result;
        result.preview.zone = tiletree::DropZone::Fill;
        result.preview.targetBounds = {area.x, area.y, area.x + area.w, area.y + area.h};
    }
    result.found = true;
    auto dpi = monitorDpi(monitor);
    auto minimum = cachedMinimum(client, dpi);
    auto zone = result.preview.zone;
    auto source = result.scene.owner(client.generation);
    if (!source && zone == tiletree::DropZone::Swap) zone = result.preview.zone = tiletree::DropZone::Right;
    auto swappedMinimum = layout::Size{1, 1};
    if (auto other = clientFor(target))
        swappedMinimum = cachedMinimum(*other, source ? monitorDpi(monitorRegistry.resolve(source->monitor)) : dpi);
    bool changed = result.scene.transfer(client.generation, name, target, zone, minimum, swappedMinimum);
    result.preview.bounds = result.preview.targetBounds;
    if (changed)
        for (auto placement : result.scene.board(name)->tree.solve(destinationArea, destinationGap).placements)
            if (placement.window == client.generation) {
                auto area = placement.bounds;
                result.preview.bounds = {area.x, area.y, area.x + area.w, area.y + area.h};
                result.preview.allowed = TRUE;
                break;
            }
    return result;
}

inline BOOL preview(HWND window, POINT point, TilingPreview& result) {
    result = TilingPreview{};
    if (!smartTiling || !tiling) return FALSE;
    auto client = find(window);
    bool joining = client && client->floating && floatDrag == window;
    if (!joining && dragging != window) return FALSE;
    if (!client || client->space != current || !active(*client)) return FALSE;
    if (!joining && (client->generation != dragGeneration || client->floating)) return FALSE;
    if (!joining) {
        RECT bounds{};
        GetWindowRect(window, &bounds);
        if (bounds.right - bounds.left != dragBefore.right - dragBefore.left ||
            bounds.bottom - bounds.top != dragBefore.bottom - dragBefore.top) return FALSE;
    }
    auto prepared = prepareDrop(*client, MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST), point);
    result = prepared.preview;
    return prepared.found;
}

inline bool finishDrop(Client& client, HMONITOR monitor, POINT point) {
    auto prepared = prepareDrop(client, monitor, point);
    if (!prepared.found) return false;
    if (!prepared.preview.allowed) { notice(client, 3); return false; }
    auto& state = stateFor(monitor);
    save(state, client.generation);
    if (!commit(prepared.scene)) { notice(client, 3); return false; }
    client.monitorOverride = monitor;
    client.preferredMonitor = monitorName(monitor);
    client.smartFloating = false;
    client.positionedAt = 0;
    client.positionAttempts = 0;
    return true;
}

inline void finishDrag(Client& client, RECT before, RECT after, bool resized, HMONITOR monitor, const POINT* dropAt = nullptr) {
    struct Rollback {
        Client& client;
        bool accepted = false;
        ~Rollback() {
            if (accepted || client.generation != dragGeneration) return;
            client.preferredMonitor = dragPreference;
            client.monitorOverride = dragOverride ? dragOverride : dragMonitor;
            client.monitorMovePending = true;
            client.positionedAt = 0;
            client.positionAttempts = 0;
        }
    } rollback{client};
    if (EqualRect(&before, &after)) return;
    if (!resized) {
        POINT point{};
        if (dropAt) point = *dropAt;
        else GetCursorPos(&point);
        rollback.accepted = finishDrop(client, MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST), point);
        return;
    }
    auto& state = stateFor(monitor);
    auto proposal = state.tree;
    if (resized && monitor == dragMonitor) {
        auto dpi = monitorDpi(monitor);
        int gapPx = MulDiv(gap, dpi, 96);
        auto leftDelta = std::abs(after.left - before.left), rightDelta = std::abs(after.right - before.right);
        auto topDelta = std::abs(after.top - before.top), bottomDelta = std::abs(after.bottom - before.bottom);
        bool wantH = std::max(leftDelta, rightDelta) > 2;
        bool wantV = std::max(topDelta, bottomDelta) > 2;
        if (!wantH && !wantV) return;
        bool resizedAny = false;
        if (wantH) {
            bool trailingH = rightDelta >= leftDelta;
            int coordH = trailingH ? after.right : after.left;
            if (proposal.resizeBoundary(client.generation, tiletree::Axis::Horizontal, trailingH, coordH, state.last, gapPx))
                resizedAny = true;
        }
        if (wantV) {
            bool trailingV = bottomDelta >= topDelta;
            int coordV = trailingV ? after.bottom : after.top;
            if (proposal.resizeBoundary(client.generation, tiletree::Axis::Vertical, trailingV, coordV, state.last, gapPx))
                resizedAny = true;
        }
        if (!resizedAny) return;
    } else return;
    auto dpi = monitorDpi(monitor);
    auto area = workArea(monitor, dpi);
    auto result = proposal.solve({area.left, area.top, area.right - area.left, area.bottom - area.top}, MulDiv(gap, dpi, 96));
    if (result.status != tiletree::Status::Ready) {
        notice(client, 3);
        return;
    }
    save(state);
    state.tree = std::move(proposal);
    client.monitorOverride = monitor;
    client.preferredMonitor = monitorName(monitor);
    client.smartFloating = false;
    client.positionedAt = 0;
    client.positionAttempts = 0;
    rollback.accepted = true;
}
}
