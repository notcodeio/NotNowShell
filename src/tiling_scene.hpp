#pragma once
#include "tiling_tree.hpp"
#include "tiling_types.hpp"
#include <string>
#include <set>

namespace tiletree {
struct Board {
    std::wstring monitor;
    Tree tree;
    layout::Rect area{};
    int gap = 0;
};

struct Scene {
    std::vector<Board> boards;

    Board* board(const std::wstring& monitor) {
        for (auto& entry : boards) if (entry.monitor == monitor) return &entry;
        return nullptr;
    }
    const Board* board(const std::wstring& monitor) const {
        for (const auto& entry : boards) if (entry.monitor == monitor) return &entry;
        return nullptr;
    }
    Board* owner(WindowId window) {
        for (auto& entry : boards) if (entry.tree.contains(window)) return &entry;
        return nullptr;
    }
    const Board* owner(WindowId window) const {
        for (const auto& entry : boards) if (entry.tree.contains(window)) return &entry;
        return nullptr;
    }
    bool valid() const {
        if (boards.size() > 32) return false;
        std::set<std::wstring> monitors;
        std::set<WindowId> windows;
        for (const auto& entry : boards) {
            if (entry.monitor.empty() || !monitors.insert(entry.monitor).second ||
                entry.tree.solve(entry.area, entry.gap).status != Status::Ready) return false;
            for (auto window : entry.tree.windows()) if (!windows.insert(window).second) return false;
        }
        return true;
    }
    Solution geometry() const {
        Solution result;
        if (!valid()) { result.status = Status::InvalidArea; return result; }
        for (const auto& entry : boards) {
            auto solved = entry.tree.solve(entry.area, entry.gap);
            result.placements.insert(result.placements.end(), solved.placements.begin(), solved.placements.end());
        }
        return result;
    }

    bool transfer(WindowId window, const std::wstring& monitor, WindowId target, DropZone zone,
                  layout::Size movingMinimum, layout::Size swappedMinimum = {1, 1}) {
        if (!window || movingMinimum.w < 1 || movingMinimum.h < 1 ||
            swappedMinimum.w < 1 || swappedMinimum.h < 1 || !valid()) return false;
        auto proposal = *this;
        auto source = proposal.owner(window);
        auto destination = proposal.board(monitor);
        if (!destination || target == window || zone == DropZone::None) return false;
        auto moving = source ? source->tree.leaf(window) : std::optional<Leaf>{Leaf{window, movingMinimum, true}};
        if (!moving || !moving->active) return false;
        moving->minimum = movingMinimum;
        auto other = destination->tree.leaf(target);
        if (zone != DropZone::Fill && (!other || !other->active)) return false;
        bool changed = false;
        if (zone == DropZone::Swap && source && source != destination) {
            other->minimum = swappedMinimum;
            changed = source->tree.replace(window, *other) && destination->tree.replace(target, *moving);
        } else if (zone == DropZone::Swap && source == destination) {
            changed = source->tree.swap(window, target);
            source->tree.setMinimum(window, movingMinimum);
            source->tree.setMinimum(target, swappedMinimum);
        } else {
            if (zone == DropZone::Swap) return false;
            if (zone == DropZone::Fill) {
                auto available = destination->tree.solve(destination->area, destination->gap);
                if (!available.placements.empty()) return false;
                auto leaves = destination->tree.windows();
                target = leaves.empty() ? 0 : leaves.front();
            }
            bool horizontal = zone == DropZone::Left || zone == DropZone::Right || zone == DropZone::Fill;
            bool before = zone == DropZone::Left || zone == DropZone::Top;
            if (source == destination) {
                changed = source->tree.move(window, target, horizontal ? Axis::Horizontal : Axis::Vertical, before);
                source->tree.setMinimum(window, movingMinimum);
            } else {
                if (source) source->tree.remove(window);
                changed = destination->tree.insert(window, target, horizontal ? Axis::Horizontal : Axis::Vertical,
                                                    before, 5000, movingMinimum);
                destination->tree.setActive(window, moving->active);
            }
        }
        if (!changed || !proposal.valid()) return false;
        *this = std::move(proposal);
        return true;
    }
};
}
