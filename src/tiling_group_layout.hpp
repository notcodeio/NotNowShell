#pragma once
#include "tiling_groups.hpp"
#include "tiling_types.hpp"

namespace tilegroups {
struct Binding {
    tiletree::WindowId leaf = 0;
    GroupId group = 0;
    WindowId single = 0;
    std::vector<WindowId> members;
    bool matches(const Slot& slot) const {
        return group == slot.group && single == (slot.group ? 0 : slot.members.front());
    }
};
struct PlacedSlot {
    tiletree::WindowId leaf = 0;
    Slot slot;
    Geometry geometry;
};
struct BoardSolution {
    tiletree::Status status = tiletree::Status::InvalidArea;
    std::vector<PlacedSlot> visible;
    std::vector<WindowId> parked;
};
class Board {
    Model model_;
    tiletree::Tree tree_;
    std::vector<Binding> bindings_;
    Projection projection_;
    Scope scope_;
    layout::Rect area_{0, 0, 0, 0};
    int gap_ = 0, tabHeight_ = 0;
    tiletree::WindowId next_ = 1;

    tiletree::Status rebuild(const std::vector<Window>& windows, const Scope& scope,
                             layout::Rect area, int gap, int tabHeight) {
        if ((!scope_.monitor.empty() && !(scope == scope_)) || tabHeight < 0 ||
            scope.space < 0 || scope.space > 8 || scope.monitor.empty() || scope.monitor.size() > 4096 ||
            area.w < 1 || area.h < 1 || gap < 0 || std::int64_t(gap) * 2 >= area.w || std::int64_t(gap) * 2 >= area.h ||
            std::int64_t(area.x) + area.w > INT32_MAX || std::int64_t(area.y) + area.h > INT32_MAX)
            return tiletree::Status::InvalidArea;
        for (const auto& window : windows) if (!(window.scope == scope)) return tiletree::Status::InvalidArea;
        if (!model_.reconcile(windows)) return tiletree::Status::InvalidArea;
        auto projection = model_.project(windows);
        if (!projection.valid) return tiletree::Status::InvalidArea;
        auto old = bindings_;
        std::vector<Binding> desired;
        std::set<tiletree::WindowId> retained;
        for (const auto& slot : projection.slots) {
            auto existing = std::find_if(old.begin(), old.end(), [&](const auto& binding) {return binding.matches(slot);});
            if (existing != old.end()) {
                desired.push_back(*existing);
                retained.insert(existing->leaf);
            } else {
                if (next_ == UINT64_MAX) return tiletree::Status::InvalidArea;
                desired.push_back({next_++, slot.group, slot.group ? 0 : slot.members.front(), slot.members});
            }
        }
        auto inherited = retained;
        for (std::size_t index = 0; index < desired.size(); ++index) {
            auto& binding = desired[index];
            const auto& slot = projection.slots[index];
            auto required = minimum(slot, tabHeight);
            if (!required) return tiletree::Status::InvalidArea;
            if (!tree_.contains(binding.leaf)) {
                auto previous = std::find_if(old.begin(), old.end(), [&](const auto& candidate) {
                    return !inherited.count(candidate.leaf) && tree_.contains(candidate.leaf) &&
                           std::find(candidate.members.begin(), candidate.members.end(), slot.members.front()) != candidate.members.end();
                });
                if (previous != old.end()) {
                    if (!tree_.replace(previous->leaf, {binding.leaf, *required, slot.window != 0}))
                        return tiletree::Status::InvalidArea;
                    inherited.insert(previous->leaf);
                }
            }
            binding.members = slot.members;
        }
        for (const auto& binding : old) if (!retained.count(binding.leaf)) tree_.remove(binding.leaf);
        for (std::size_t index = 0; index < desired.size(); ++index) {
            auto& binding = desired[index];
            const auto& slot = projection.slots[index];
            auto required = minimum(slot, tabHeight);
            if (!tree_.contains(binding.leaf)) {
                tiletree::WindowId target = 0;
                tiletree::Axis axis = tiletree::Axis::Horizontal;
                auto original = std::find_if(old.begin(), old.end(), [&](const auto& candidate) {
                    return std::find(candidate.members.begin(), candidate.members.end(), slot.members.front()) != candidate.members.end();
                });
                if (original != old.end()) {
                    for (const auto& candidate : desired) if (tree_.contains(candidate.leaf)) {
                        for (auto member : candidate.members)
                            if (std::find(original->members.begin(), original->members.end(), member) != original->members.end()) target = candidate.leaf;
                        if (target) break;
                    }
                }
                auto solved = tree_.solve(area, gap);
                std::int64_t largest = -1;
                for (const auto& placement : solved.placements) {
                    auto size = std::int64_t(placement.bounds.w) * placement.bounds.h;
                    if ((target && placement.window == target) || (!target && size > largest)) {
                        if (!target) largest = size;
                        axis = placement.bounds.w >= placement.bounds.h ? tiletree::Axis::Horizontal : tiletree::Axis::Vertical;
                    }
                }
                if (!target) {
                    for (const auto& placement : solved.placements)
                        if (std::int64_t(placement.bounds.w) * placement.bounds.h == largest) {target = placement.window; break;}
                    if (!target && tree_.size()) target = tree_.windows().front();
                }
                if (!tree_.insert(binding.leaf, target, axis, false, 5000, *required)) return tiletree::Status::InvalidArea;
            }
            tree_.setActive(binding.leaf, slot.window != 0);
            tree_.setMinimum(binding.leaf, *required);
        }
        auto solved = tree_.solve(area, gap);
        if (solved.status != tiletree::Status::Ready) return solved.status;
        bindings_ = std::move(desired);
        projection_ = std::move(projection);
        scope_ = scope;
        area_ = area;
        gap_ = gap;
        tabHeight_ = tabHeight;
        return tiletree::Status::Ready;
    }
    template<class Mutation> bool mutate(const std::vector<Window>& windows, Mutation mutation) {
        auto proposal = *this;
        if (!mutation(proposal.model_) ||
            proposal.rebuild(windows, scope_, area_, gap_, tabHeight_) != tiletree::Status::Ready) return false;
        *this = std::move(proposal);
        return true;
    }
public:
    const Model& model() const { return model_; }
    const std::vector<Binding>& bindings() const { return bindings_; }
    const tiletree::Tree& tree() const { return tree_; }
    const Scope& scope() const { return scope_; }
    tiletree::WindowId leafFor(WindowId window) const {
        for (const auto& binding : bindings_)
            if (std::find(binding.members.begin(), binding.members.end(), window) != binding.members.end()) return binding.leaf;
        return 0;
    }
    tiletree::Status synchronize(const std::vector<Window>& windows, const Scope& scope,
                                 layout::Rect area, int gap, int tabHeight) {
        auto proposal = *this;
        auto status = proposal.rebuild(windows, scope, area, gap, tabHeight);
        if (status == tiletree::Status::Ready) *this = std::move(proposal);
        return status;
    }
    bool join(WindowId window, WindowId target, const std::vector<Window>& windows) {
        return mutate(windows, [&](auto& model) {return model.join(window, target, windows);});
    }
    bool leave(WindowId window, const std::vector<Window>& windows) {
        return mutate(windows, [&](auto& model) {return model.leave(window, windows);});
    }
    bool dissolve(WindowId window, const std::vector<Window>& windows) {
        return mutate(windows, [&](auto& model) {return model.dissolve(window, windows);});
    }
    bool select(WindowId window, const std::vector<Window>& windows) {
        return mutate(windows, [&](auto& model) {return model.select(window, windows);});
    }
    bool restore(const Board& before, const std::vector<Window>& windows) {
        if (!(scope_ == before.scope_)) return false;
        auto proposal = before;
        proposal.next_ = std::max(next_, before.next_);
        if (proposal.rebuild(windows, scope_, area_, gap_, tabHeight_) != tiletree::Status::Ready) return false;
        *this = std::move(proposal);
        return true;
    }
    bool ratio(WindowId window, int value) { return tree_.setParentRatio(leafFor(window), value); }
    bool adjust(WindowId window, int delta) { return tree_.adjustParentRatio(leafFor(window), delta); }
    bool swap(WindowId window, WindowId target) {
        auto proposal = tree_;
        auto first = leafFor(window), second = leafFor(target);
        if (!first || first == second || !proposal.swap(first, second) ||
            proposal.solve(area_, gap_).status != tiletree::Status::Ready) return false;
        tree_ = std::move(proposal);
        return true;
    }
    // Centre swaps the two leaves. An edge lifts the dragged leaf out and inserts it on that side of the target.
    bool nudge(WindowId window, WindowId target, tiletree::DropZone zone) {
        if (zone == tiletree::DropZone::None || zone == tiletree::DropZone::Tab || zone == tiletree::DropZone::Fill)
            return false;
        auto moving = leafFor(window), other = leafFor(target);
        if (!moving || !other || moving == other) return false;
        auto proposal = tree_;
        bool horizontal = zone == tiletree::DropZone::Left || zone == tiletree::DropZone::Right;
        bool before = zone == tiletree::DropZone::Left || zone == tiletree::DropZone::Top;
        bool ok = zone == tiletree::DropZone::Swap ? proposal.swap(moving, other)
                                                   : proposal.move(moving, other, horizontal ? tiletree::Axis::Horizontal : tiletree::Axis::Vertical, before);
        if (!ok || proposal.solve(area_, gap_).status != tiletree::Status::Ready) return false;
        tree_ = std::move(proposal);
        return true;
    }
    bool resize(WindowId window, tiletree::Axis axis, bool trailing, int coordinate) {
        auto proposal = tree_;
        if (!proposal.resizeBoundary(leafFor(window), axis, trailing, coordinate, tree_.solve(area_, gap_), gap_) ||
            proposal.solve(area_, gap_).status != tiletree::Status::Ready) return false;
        tree_ = std::move(proposal);
        return true;
    }
    BoardSolution solve() const {
        BoardSolution result;
        auto solved = tree_.solve(area_, gap_);
        result.status = solved.status;
        if (solved.status != tiletree::Status::Ready || !projection_.valid) return result;
        for (const auto& placement : solved.placements) {
            auto binding = std::find_if(bindings_.begin(), bindings_.end(), [&](const auto& entry) {return entry.leaf == placement.window;});
            if (binding == bindings_.end()) {result.status = tiletree::Status::InvalidArea; result.visible.clear(); return result;}
            auto index = std::size_t(binding - bindings_.begin());
            const auto& slot = projection_.slots[index];
            auto placed = geometry(slot, placement.bounds, tabHeight_);
            if (placed.status != tiletree::Status::Ready) {result.status = placed.status; result.visible.clear(); return result;}
            result.visible.push_back({placement.window, slot, placed});
            result.parked.insert(result.parked.end(), slot.parked.begin(), slot.parked.end());
        }
        return result;
    }
};
}
