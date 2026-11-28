#pragma once
// Independent per-(workspace, monitor) layout state for Classic tiling modes (master, grid, columns, monocle),
// mirroring the per-monitor isolation of Smart, Ribbon and Groups modes.

#include "layout.hpp"
#include "monitor_identity.hpp"
#include <algorithm>
#include <deque>
#include <string>
#include <vector>

struct ClassicMonitorState {
    int space = 0;
    std::wstring monitor;
    int ratio = 58;
    std::vector<int> gridColumns;
    std::vector<int> gridRows;
    layout::Mode mode = layout::Mode::Master;
    layout::Mode shownMode = layout::Mode::Master;
    int masterShare = 0; // per 10,000 of work width (2000..8000); 0 means ratio * 100
};

namespace classicstate {

inline std::deque<ClassicMonitorState> states; // deque keeps references stable across push_back

inline void cleanup(int maxSpaces, const monitorid::Registry& registry) {
    states.erase(std::remove_if(states.begin(), states.end(), [&](const ClassicMonitorState& s) {
        return s.space >= maxSpaces || !registry.resolve(s.monitor);
    }), states.end());
}

inline void upgradedIdentities(const std::vector<monitorid::Entry>& previous, const monitorid::Registry& registry) {
    for (const auto& before : previous) {
        auto after = registry.key(before.handle);
        if (before.key.rfind(L"gdi:", 0) != 0 || after.rfind(L"device:", 0) != 0) continue;
        for (auto& state : states)
            if (state.monitor == before.key) state.monitor = after;
        for (std::size_t index = states.size(); index > 0; --index) {
            auto& state = states[index - 1];
            auto dup = std::find_if(states.begin(), states.begin() + index - 1, [&](const auto& other) {
                return other.space == state.space && other.monitor == state.monitor;
            });
            if (dup != states.begin() + index - 1) {
                *dup = state;
                states.erase(states.begin() + index - 1);
            }
        }
    }
}

inline ClassicMonitorState& stateFor(int space, const std::wstring& monitorKey, int defaultRatio,
                                     const std::vector<int>& defaultCols, const std::vector<int>& defaultRows,
                                     layout::Mode defaultMode) {
    for (auto& state : states)
        if (state.space == space && state.monitor == monitorKey) return state;
    states.push_back({space, monitorKey, defaultRatio, defaultCols, defaultRows, defaultMode, defaultMode});
    return states.back();
}

} // namespace classicstate
