#pragma once
#include "tiling_ribbon.hpp"
#include <map>

namespace ribbon {
struct State { int space; std::wstring monitor; tileribbon::Model model; tileribbon::View last; };
struct Route { tiletree::WindowId window; std::wstring monitor; int width; };
struct Snapshot { std::vector<State> states; std::vector<Route> routes; };
inline std::deque<State> states; // a deque: references handed out by stateFor() survive later push_back calls
inline std::map<int, std::vector<Snapshot>> histories;
inline decltype(&ShowWindowAsync) showWindow = ShowWindowAsync;
inline void failed(Client& client) { smart::defer(client, groupTiling ? 13 : 12); SetTimer(sink, 2, 16, nullptr); }
inline void resetTransitions() {
    for (auto& client : clients) client.ribbonRestoreReveal = false;
    for (auto& client : clients) if (client.ribbonParked) {
        client.ribbonFailed = false; client.ribbonAttempts = 0; client.ribbonAt = 0;
    }
}
inline void cleanup() {
    states.erase(std::remove_if(states.begin(), states.end(), [](const auto& state) {
        return state.space >= spaces || !monitorRegistry.resolve(state.monitor);
    }), states.end());
    for (auto iterator = histories.begin(); iterator != histories.end();)
        if (iterator->first >= spaces) iterator = histories.erase(iterator); else ++iterator;
}

inline State& stateFor(HMONITOR monitor) {
    auto key = smart::monitorName(monitor);
    for (auto& state : states) if (state.space == current && state.monitor == key) return state;
    states.push_back({current, key, {}, {}});
    return states.back();
}
inline void clearParking(Client& client) {
    if (GetPropW(client.w, cloak::ParkedMark)) cloak::uncloakWindow(client.w, cloak::ParkedMark);
    client.ribbonParked = false;
    client.ribbonGoal = 0;
    client.ribbonAttempts = 0;
    client.ribbonAt = 0;
    RemovePropW(client.w, L"NotNow.RibbonParked");
}
inline bool transition(Client& client, bool park) {
    if (!valid(client)) return false;
    bool iconic = IsIconic(client.w) != FALSE;
    bool cloakedPark = GetPropW(client.w, cloak::ParkedMark) != nullptr;
    if (!park && !client.ribbonParked) return true;
    int goal = park ? 1 : -1;
    if (park) client.ribbonRestoreReveal = false;
    bool reversing = client.ribbonGoal && client.ribbonGoal != goal;
    if (!park && cloakedPark) {
        cloak::uncloakWindow(client.w, cloak::ParkedMark);
        cloakedPark = false;
    }
    bool parked = iconic || (cloakedPark && cloak::cloakedNow(client.w));
    if (parked == park && !reversing) {
        if (!park) clearParking(client);
        else { client.ribbonGoal = 0; client.ribbonAttempts = 0; client.ribbonAt = 0; }
        return true;
    }
    if (client.ribbonFailed) return false;
    if (park && GetAncestor(GetForegroundWindow(), GA_ROOTOWNER) == client.w) {
        // The window that has just lost its tab may still be in the foreground for a moment (focus follows
        // asynchronously, or the system delayed it): wait a bounded time before declaring the parking unsafe.
        auto waiting = GetTickCount64();
        if (!client.ribbonForegroundAt) client.ribbonForegroundAt = waiting;
        if (waiting - client.ribbonForegroundAt < 1000) { SetTimer(sink, 2, 100, nullptr); return false; }
        client.ribbonForegroundAt = 0;
        failed(client); return false;
    }
    client.ribbonForegroundAt = 0;
    if (park && !iconic && !cloakedPark && !client.ribbonParked) {
        auto pid = (HANDLE)(UINT_PTR)GetCurrentProcessId();
        if (SetPropW(client.w, L"NotNow.RibbonParked", pid) && SetPropW(client.w, cloak::ParkedMark, pid) &&
            cloak::shell(client.w, true) && cloak::cloakedNow(client.w)) {
            client.ribbonParked = true;
            client.ribbonGoal = 0;
            client.ribbonAttempts = 0;
            client.ribbonAt = 0;
            return true;
        }
        cloak::uncloakWindow(client.w, cloak::ParkedMark);
        RemovePropW(client.w, L"NotNow.RibbonParked");
    }
    if (park && !(GetWindowLongPtrW(client.w, GWL_STYLE) & WS_MINIMIZEBOX)) { failed(client); return false; }
    if (client.ribbonGoal != goal) { client.ribbonGoal = goal; client.ribbonAttempts = 0; client.ribbonAt = 0; }
    auto now = GetTickCount64();
    if (client.ribbonAt && now - client.ribbonAt < 250) { SetTimer(sink, 2, 100, nullptr); return false; }
    if (client.ribbonAttempts >= 3) {
        client.ribbonFailed = true;
        client.ribbonGoal = 0;
        if (!iconic) clearParking(client);
        failed(client);
        return false;
    }
    if (park && !client.ribbonParked) {
        if (!SetPropW(client.w, L"NotNow.RibbonParked", (HANDLE)(UINT_PTR)GetCurrentProcessId())) {
            client.ribbonFailed = true; client.ribbonGoal = 0; failed(client); return false;
        }
        client.ribbonParked = true;
    }
    ++client.ribbonAttempts;
    client.ribbonAt = now;
    if (!showWindow(client.w, park ? SW_SHOWMINNOACTIVE : SW_SHOWNOACTIVATE)) {
        client.ribbonAttempts = 3;
        SetTimer(sink, 2, 16, nullptr);
        return false;
    }
    // Only a window that is minimized sends the restore event this flag waits for: after a restore request to a window that is
    // already shown it would stay set and swallow the next genuine native restore as "our own".
    if (!park && iconic) client.ribbonRestorePending = true;
    SetTimer(sink, 2, 16, nullptr);
    return false;
}
inline bool pending() {
    for (const auto& client : clients)
        if (valid(client) && client.space == current && !client.hidden && IsWindowVisible(client.w) && client.ribbonGoal && !client.ribbonFailed)
            return true;
    return false;
}
inline void releaseInactive() {
    for (auto& client : clients) if (client.ribbonParked && valid(client) && client.space == current && !client.hidden && IsWindowVisible(client.w) &&
        ((!ribbonTiling && !groupTiling) || !tiling || client.floating || client.smartFloating || smart::fullscreen(client))) transition(client, false);
}
inline std::set<tiletree::WindowId> popupOwners() {
    std::set<tiletree::WindowId> result;
    EnumWindows([](HWND window, LPARAM value) -> BOOL {
        if (!IsWindowVisible(window) || IsIconic(window) || !GetWindow(window, GW_OWNER)) return TRUE;
        auto owner = find(GetAncestor(window, GA_ROOTOWNER));
        if (owner && owner->space == current) reinterpret_cast<std::set<tiletree::WindowId>*>(value)->insert(owner->generation);
        return TRUE;
    }, LPARAM(&result));
    return result;
}
inline layout::Size minimum(Client& client, UINT dpi, bool measure) {
    if (measure && !IsIconic(client.w)) {
        auto measured = minimumSize(client, dpi);
        client.ribbonMinimumDip = {std::max(1, MulDiv(measured.w, 96, dpi)), std::max(1, MulDiv(measured.h, 96, dpi))};
    }
    auto width = client.ribbonMinimumDip.w > 0 ? MulDiv(client.ribbonMinimumDip.w, dpi, 96) : GetSystemMetricsForDpi(SM_CXMINTRACK, dpi);
    auto height = client.ribbonMinimumDip.h > 0 ? MulDiv(client.ribbonMinimumDip.h, dpi, 96) : GetSystemMetricsForDpi(SM_CYMINTRACK, dpi);
    return {std::max({1, width, MulDiv(smartMinimumWidth, dpi, 96)}), std::max({1, height, MulDiv(smartMinimumHeight, dpi, 96)})};
}
inline std::vector<tileribbon::Column> columns(HMONITOR monitor, bool measure = false, bool checkPopups = true) {
    auto protectedOwners = checkPopups ? popupOwners() : std::set<tiletree::WindowId>{};
    auto dpi = monitorDpi(monitor);
    std::vector<tileribbon::Column> result;
    for (auto& client : clients) if (valid(client) && client.space == current && !client.floating && !client.smartFloating &&
        monitorFor(client) == monitor && !smart::fullscreen(client)) {
        bool active = !client.hidden && IsWindowVisible(client.w) && (!IsIconic(client.w) || client.ribbonParked) &&
                      !protectedOwners.count(client.generation);
        if (checkPopups && protectedOwners.count(client.generation)) transition(client, false);
        result.push_back({client.generation, minimum(client, dpi, measure && active),
                          client.ribbonWidthDip > 0 ? MulDiv(client.ribbonWidthDip, dpi, 96) : 0, active});
    }
    return result;
}
inline void arrangeLive(HMONITOR monitor) {
    auto& state = stateFor(monitor);
    auto input = columns(monitor, false, false);
    auto dpi = monitorDpi(monitor);
    auto work = workArea(monitor, dpi);
    if (!state.model.sync(input)) return;
    auto view = state.model.solve({work.left, work.top, work.right - work.left, work.bottom - work.top}, MulDiv(gap, dpi, 96), ribbonPercent, input, ribbonCenter);
    if (view.status != tiletree::Status::Ready) return;
    state.last = view;
    for (const auto& placement : view.visible)
        if (auto client = smart::clientFor(placement.window))
            if (!IsIconic(client->w)) smart::position(*client, placement.bounds);
}
inline void arrange(HMONITOR monitor) {
    auto input = columns(monitor, true);
    auto& state = stateFor(monitor);
    for (auto& client : clients) if (client.space == current && valid(client) && monitorFor(client) == monitor &&
        cloak::parkedRevealedExternally(client.w, client.ribbonParked, client.ribbonGoal, client.hidden)) {
        state.model.selected = client.generation;
        clearParking(client);
    }
    auto dpi = monitorDpi(monitor);
    auto work = workArea(monitor, dpi);
    if (!state.model.sync(input)) {
        for (const auto& column : input) if (auto client = smart::clientFor(column.window)) { smart::defer(*client, 1); transition(*client, false); }
        return;
    }
    auto view = state.model.solve({work.left, work.top, work.right - work.left, work.bottom - work.top}, MulDiv(gap, dpi, 96), ribbonPercent, input, ribbonCenter);
    if (view.status != tiletree::Status::Ready) {
        for (const auto& column : input) if (auto client = smart::clientFor(column.window)) { smart::defer(*client, 1); transition(*client, false); }
        return;
    }
    state.model.selected = view.selected;
    state.model.anchor = view.anchor;
    state.last = view;
    for (auto window : view.rejected) if (auto client = smart::clientFor(window)) { smart::defer(*client, 1); transition(*client, false); }
    for (const auto& placement : view.visible) if (auto client = smart::clientFor(placement.window)) {
        if (GetPropW(client->w, cloak::ParkedMark) && !IsIconic(client->w)) smart::position(*client, placement.bounds);
        transition(*client, false);
        if (!IsIconic(client->w)) smart::position(*client, placement.bounds);
    }
    for (auto window : view.parked) if (auto client = smart::clientFor(window)) transition(*client, true);
}
inline void select(HWND window) {
    auto client = find(window);
    if (!client || client->space != current || client->floating || client->smartFloating) return;
    for (auto& other : clients) if (other.space == current) other.ribbonRestoreReveal = false;
    stateFor(monitorFor(*client)).model.selected = client->generation;
    transition(*client, false);
}
inline void nativeState(HWND window, DWORD event) {
    auto client = find(window);
    if (!client) return;
    if (event == EVENT_SYSTEM_MINIMIZESTART) {
        if (client->ribbonGoal >= 0) client->ribbonRestorePending = false;
        return;
    }
    if (groupTiling || event != EVENT_SYSTEM_MINIMIZEEND) return;
    bool expected = client->ribbonRestorePending;
    client->ribbonRestorePending = false;
    if (!ribbonTiling || !tiling || client->space != current || client->floating || client->smartFloating) return;
    if (expected) {
        if (client->ribbonRestoreReveal) { select(window); return; }
        return;
    }
    if (client->ribbonParked) {
        for (auto& other : clients) if (other.space == current) other.ribbonRestoreReveal = false;
        stateFor(monitorFor(*client)).model.selected = client->generation;
        client->ribbonRestoreReveal = true;
        client->ribbonGoal = 1;
        transition(*client,false);
    }
}
inline void foreground(HWND window) {
    if (!ribbonTiling || window != GetForegroundWindow()) return;
    auto owner = GetAncestor(window, GA_ROOTOWNER);
    if (auto client = find(owner ? owner : window)) if (client->space == current) focused[current] = client->w;
    select(owner ? owner : window);
    PostMessageW(host.window, EV_REFRESH, 0, 0);
}
inline void save() {
    Snapshot snapshot;
    for (const auto& state : states) if (state.space == current) snapshot.states.push_back(state);
    for (auto& client : clients) if (valid(client) && client.space == current && !client.floating && !client.smartFloating)
        snapshot.routes.push_back({client.generation, smart::monitorName(monitorFor(client)), client.ribbonWidthDip});
    auto& history = histories[current];
    if (history.size() == 20) history.erase(history.begin());
    history.push_back(std::move(snapshot));
}
inline void undo() {
    auto& history = histories[current];
    if (history.empty()) return;
    auto snapshot = history.back();
    for (const auto& route : snapshot.routes) if (auto client = smart::clientFor(route.window))
        if (client->space == current && !client->floating && !client->smartFloating && !monitorRegistry.resolve(route.monitor)) {
            PostMessageW(host.window, EV_TILING_NOTICE, 3, 0); return;
        }
    history.pop_back();
    for (auto& client : clients) if (client.space == current) client.ribbonRestoreReveal = false;
    states.erase(std::remove_if(states.begin(), states.end(), [](const auto& state) { return state.space == current; }), states.end());
    states.insert(states.end(), snapshot.states.begin(), snapshot.states.end());
    for (const auto& route : snapshot.routes) if (auto client = smart::clientFor(route.window))
        if (client->space == current && !client->floating && !client->smartFloating) {
            client->ribbonWidthDip = route.width;
            client->monitorOverride = monitorRegistry.resolve(route.monitor);
            client->preferredMonitor = route.monitor;
        }
}
inline void command(int command, HWND target) {
    if (command == UndoTiling) { undo(); return; }
    auto client = find(target);
    if (!client) {
        auto remembered = find(focused[current]);
        for (const auto& state : states) if (state.space == current &&
            (!remembered || state.monitor == smart::monitorName(monitorFor(*remembered))))
            if (auto selected = smart::clientFor(state.model.selected)) { client = selected; break; }
        if (!client) client = remembered;
    }
    if (!client || client->space != current || client->floating || client->smartFloating) return;
    auto monitor = monitorFor(*client);
    auto& state = stateFor(monitor);
    auto input = columns(monitor);
    if (!state.model.sync(input)) return;
    bool swap = command == SwapLeft || command == SwapRight;
    if (!swap && command != FocusLeft && command != FocusRight && command != FocusNext && command != FocusPrevious) return;
    int direction = command == SwapLeft || command == FocusLeft || command == FocusPrevious ? -1 : 1;
    auto neighbor = state.model.neighbor(client->generation, direction, input, command == FocusNext || command == FocusPrevious);
    auto other = smart::clientFor(neighbor);
    if (!other) return;
    if (swap) {
        save();
        std::iter_swap(std::find(state.model.order.begin(), state.model.order.end(), client->generation),
                       std::find(state.model.order.begin(), state.model.order.end(), neighbor));
        select(client->w);
    } else {
        state.model.selected = neighbor;
        focusWindow(other->w);
    }
}
inline void finishDrag(Client& client, const RECT& before, const RECT& after, bool resized, HMONITOR monitor) {
    if (resized && after.right - after.left == before.right - before.left) {
        client.monitorOverride = dragOverride; client.preferredMonitor = dragPreference; return;
    }
    client.monitorOverride = dragMonitor;
    client.preferredMonitor = smart::monitorName(dragMonitor);
    save();
    client.monitorOverride = monitor;
    client.preferredMonitor = smart::monitorName(monitor);
    if (resized) {
        client.ribbonWidthDip = std::clamp(MulDiv(after.right - after.left, 96, monitorDpi(monitor)), 1, 8192);
    } else {
        auto& state = stateFor(monitor);
        auto input = columns(monitor);
        state.model.sync(input);
        auto center = (std::int64_t(after.left) + after.right) / 2;
        for (const auto& placement : state.last.visible) if (placement.window != client.generation &&
            center >= placement.bounds.x && center < std::int64_t(placement.bounds.x) + placement.bounds.w) {
            auto first = std::find(state.model.order.begin(), state.model.order.end(), client.generation);
            auto second = std::find(state.model.order.begin(), state.model.order.end(), placement.window);
            if (first != state.model.order.end() && second != state.model.order.end()) std::iter_swap(first, second);
            break;
        }
    }
    stateFor(monitor).model.selected = client.generation;
}
}
