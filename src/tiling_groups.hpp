#pragma once
#include "tiling_tree.hpp"
#include <set>
#include <string>

namespace tilegroups {
using WindowId = tiletree::WindowId;
using GroupId = std::uint64_t;
struct Scope {
    int space = 0;
    std::wstring monitor;
    bool operator==(const Scope& other) const { return space == other.space && monitor == other.monitor; }
};
struct Window {
    WindowId window = 0;
    Scope scope;
    layout::Size minimum{1, 1};
    bool available = true;
    bool groupable = true;
};
struct Group {
    GroupId id = 0;
    Scope scope;
    std::vector<WindowId> members;
    WindowId selected = 0;
};
struct Slot {
    GroupId group = 0;
    WindowId window = 0;
    Scope scope;
    layout::Size minimum{1, 1};
    std::vector<WindowId> members;
    std::vector<WindowId> parked;
};
struct Projection {
    bool valid = false;
    std::vector<Slot> slots;
};
struct Geometry {
    tiletree::Status status = tiletree::Status::InvalidArea;
    layout::Rect header{0, 0, 0, 0};
    layout::Rect content{0, 0, 0, 0};
};
inline std::optional<layout::Size> minimum(const Slot& slot, int tabHeight) {
    if (tabHeight < 0 || slot.minimum.w < 1 || slot.minimum.h < 1 || slot.members.empty()) return {};
    auto height = std::int64_t(slot.minimum.h) + (slot.group ? tabHeight : 0);
    if (height > INT32_MAX) return {};
    return layout::Size{slot.minimum.w, int(height)};
}
inline Geometry geometry(const Slot& slot, layout::Rect bounds, int tabHeight) {
    Geometry result;
    auto required = minimum(slot, tabHeight);
    if (!required || !slot.window || bounds.w < 1 || bounds.h < 1 ||
        std::int64_t(bounds.x) + bounds.w > INT32_MAX || std::int64_t(bounds.y) + bounds.h > INT32_MAX) return result;
    if (bounds.w < required->w || bounds.h < required->h) {
        result.status = tiletree::Status::InsufficientSpace;
        return result;
    }
    int header = slot.group ? tabHeight : 0;
    result.status = tiletree::Status::Ready;
    result.header = {bounds.x, bounds.y, bounds.w, header};
    result.content = {bounds.x, bounds.y + header, bounds.w, bounds.h - header};
    return result;
}

class Model {
    std::vector<Group> groups_;
    GroupId next_ = 1;
    std::uint64_t revision_ = 0;

    static const Window* find(const std::vector<Window>& windows, WindowId window) {
        for (const auto& entry : windows) if (entry.window == window) return &entry;
        return nullptr;
    }
    static WindowId available(const Group& group, const std::vector<Window>& windows) {
        auto selected = std::find(group.members.begin(), group.members.end(), group.selected);
        auto index = selected == group.members.end() ? 0 : std::size_t(selected - group.members.begin());
        for (std::size_t offset = 0; offset < group.members.size(); ++offset) {
            auto candidate = group.members[(index + offset) % group.members.size()];
            auto entry = find(windows, candidate);
            if (entry && entry->available) return candidate;
        }
        return 0;
    }
    Group* owner(WindowId window) {
        for (auto& group : groups_)
            if (std::find(group.members.begin(), group.members.end(), window) != group.members.end()) return &group;
        return nullptr;
    }
    void prune(const std::vector<Window>& windows) {
        for (auto& group : groups_) {
            auto old = group.members;
            auto selected = std::find(old.begin(), old.end(), group.selected);
            auto index = selected == old.end() ? 0 : std::size_t(selected - old.begin());
            group.members.erase(std::remove_if(group.members.begin(), group.members.end(), [&](auto window) {
                auto entry = find(windows, window);
                return !entry || !entry->groupable || !(entry->scope == group.scope);
            }), group.members.end());
            if (std::find(group.members.begin(), group.members.end(), group.selected) == group.members.end()) {
                group.selected = 0;
                for (std::size_t offset = 1; offset <= old.size(); ++offset) {
                    auto candidate = old[(index + offset) % old.size()];
                    if (std::find(group.members.begin(), group.members.end(), candidate) != group.members.end()) {
                        group.selected = candidate;
                        break;
                    }
                }
            }
            if (auto active = available(group, windows)) group.selected = active;
        }
        groups_.erase(std::remove_if(groups_.begin(), groups_.end(), [](const auto& group) {
            return group.members.size() < 2;
        }), groups_.end());
    }
    bool advance() {
        if (revision_ == UINT64_MAX) return false;
        ++revision_;
        return true;
    }
public:
    const std::vector<Group>& groups() const { return groups_; }
    std::uint64_t revision() const { return revision_; }
    const Group* groupFor(WindowId window) const {
        for (const auto& group : groups_)
            if (std::find(group.members.begin(), group.members.end(), window) != group.members.end()) return &group;
        return nullptr;
    }
    static bool validInput(const std::vector<Window>& windows) {
        if (windows.size() > 256) return false;
        std::set<WindowId> ids;
        for (const auto& entry : windows)
            if (!entry.window || !ids.insert(entry.window).second || entry.minimum.w < 1 || entry.minimum.h < 1 ||
                entry.scope.space < 0 || entry.scope.space > 8 || entry.scope.monitor.empty() || entry.scope.monitor.size() > 4096)
                return false;
        return true;
    }
    bool valid(const std::vector<Window>& windows) const {
        if (!validInput(windows) || groups_.size() > 128) return false;
        std::set<WindowId> members;
        std::set<GroupId> ids;
        for (const auto& group : groups_) {
            if (!group.id || group.id >= next_ || !ids.insert(group.id).second || group.members.size() < 2 ||
                std::find(group.members.begin(), group.members.end(), group.selected) == group.members.end()) return false;
            for (auto window : group.members) {
                auto entry = find(windows, window);
                if (!entry || !entry->groupable || !(entry->scope == group.scope) || !members.insert(window).second) return false;
            }
        }
        return true;
    }
    bool reconcile(const std::vector<Window>& windows) {
        if (!validInput(windows)) return false;
        auto proposal = *this;
        proposal.prune(windows);
        if (!proposal.valid(windows)) return false;
        *this = std::move(proposal);
        return true;
    }
    bool join(WindowId window, WindowId target, const std::vector<Window>& windows) {
        if (window == target || !validInput(windows)) return false;
        auto moving = find(windows, window), destination = find(windows, target);
        if (!moving || !destination || !moving->groupable || !destination->groupable ||
            !moving->available || !destination->available || !(moving->scope == destination->scope)) return false;
        auto proposal = *this;
        if (!proposal.reconcile(windows)) return false;
        auto source = proposal.owner(window), group = proposal.owner(target);
        if (source && source == group) return false;
        std::vector<WindowId> additions = source ? source->members : std::vector<WindowId>{window};
        GroupId removed = source ? source->id : 0;
        GroupId retained = group ? group->id : 0;
        if (removed) proposal.groups_.erase(std::remove_if(proposal.groups_.begin(), proposal.groups_.end(),
            [&](const auto& entry) { return entry.id == removed; }), proposal.groups_.end());
        if (!retained) {
            if (proposal.next_ == UINT64_MAX) return false;
            retained = proposal.next_++;
            proposal.groups_.push_back({retained, destination->scope, {target}, target});
        }
        for (auto& entry : proposal.groups_) if (entry.id == retained) {
            entry.members.insert(entry.members.end(), additions.begin(), additions.end());
            entry.selected = window;
        }
        if (!proposal.advance() || !proposal.valid(windows)) return false;
        *this = std::move(proposal);
        return true;
    }
    bool leave(WindowId window, const std::vector<Window>& windows) {
        auto proposal = *this;
        if (!proposal.reconcile(windows)) return false;
        auto group = proposal.owner(window);
        if (!group) return false;
        auto old = std::find(group->members.begin(), group->members.end(), window);
        auto successor = group->members[(std::size_t(old - group->members.begin()) + 1) % group->members.size()];
        group->members.erase(std::remove(group->members.begin(), group->members.end(), window), group->members.end());
        if (group->selected == window) group->selected = successor;
        proposal.prune(windows);
        if (!proposal.advance() || !proposal.valid(windows)) return false;
        *this = std::move(proposal);
        return true;
    }
    bool dissolve(WindowId window, const std::vector<Window>& windows) {
        auto proposal = *this;
        if (!proposal.reconcile(windows)) return false;
        auto group = proposal.owner(window);
        if (!group) return false;
        auto id = group->id;
        proposal.groups_.erase(std::remove_if(proposal.groups_.begin(), proposal.groups_.end(),
            [&](const auto& entry) { return entry.id == id; }), proposal.groups_.end());
        if (!proposal.advance()) return false;
        *this = std::move(proposal);
        return true;
    }
    bool select(WindowId window, const std::vector<Window>& windows) {
        auto proposal = *this;
        if (!proposal.reconcile(windows)) return false;
        auto entry = find(windows, window);
        auto group = proposal.owner(window);
        if (!group || !entry || !entry->available) return false;
        group->selected = window;
        *this = std::move(proposal);
        return true;
    }
    WindowId neighbor(WindowId window, int direction, const std::vector<Window>& windows) const {
        if (!direction || !valid(windows)) return 0;
        auto group = groupFor(window);
        if (!group) return 0;
        auto found = std::find(group->members.begin(), group->members.end(), window);
        auto index = std::size_t(found - group->members.begin());
        for (std::size_t offset = 1; offset < group->members.size(); ++offset) {
            auto next = direction > 0 ? (index + offset) % group->members.size()
                                      : (index + group->members.size() - offset) % group->members.size();
            auto entry = find(windows, group->members[next]);
            if (entry && entry->available) return entry->window;
        }
        return 0;
    }
    bool undo(const Model& before, std::uint64_t expectedRevision, const std::vector<Window>& windows) {
        if (revision_ != expectedRevision || before.revision_ >= expectedRevision || !validInput(windows)) return false;
        auto proposal = before;
        proposal.next_ = std::max(next_, before.next_);
        proposal.revision_ = revision_;
        if (!proposal.reconcile(windows) || !proposal.advance()) return false;
        *this = std::move(proposal);
        return true;
    }
    Projection project(const std::vector<Window>& windows) const {
        Projection result;
        if (!valid(windows)) return result;
        std::set<WindowId> emitted;
        for (const auto& entry : windows) {
            if (!entry.groupable || emitted.count(entry.window)) continue;
            Slot slot;
            if (auto group = groupFor(entry.window)) {
                slot.group = group->id;
                slot.scope = group->scope;
                slot.members = group->members;
                slot.window = available(*group, windows);
                for (auto member : group->members) {
                    emitted.insert(member);
                    auto candidate = find(windows, member);
                    if (candidate->available) {
                        slot.minimum.w = std::max(slot.minimum.w, candidate->minimum.w);
                        slot.minimum.h = std::max(slot.minimum.h, candidate->minimum.h);
                        if (member != slot.window) slot.parked.push_back(member);
                    }
                }
            } else {
                slot.scope = entry.scope;
                slot.members = {entry.window};
                slot.window = entry.available ? entry.window : 0;
                slot.minimum = entry.minimum;
                emitted.insert(entry.window);
            }
            result.slots.push_back(std::move(slot));
        }
        result.valid = true;
        return result;
    }
};
}
