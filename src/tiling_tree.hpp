#pragma once
#include "layout.hpp"
#include <cstdint>
#include <limits>
#include <utility>
#include <optional>

namespace tiletree {
using WindowId = std::uint64_t;
enum class Axis { Horizontal, Vertical };
enum class Direction { Left, Right, Up, Down };
enum class Status { Ready, InvalidArea, InsufficientSpace };

struct Placement {
    WindowId window;
    layout::Rect bounds;
};

struct Solution {
    Status status = Status::Ready;
    std::vector<Placement> placements;
};
struct Leaf {
    WindowId window;
    layout::Size minimum;
    bool active;
};
struct Branch {
    WindowId window = 0;
    Axis axis = Axis::Horizontal;
    int ratio = 5000;
};

class Tree {
    struct Node {
        bool used = false;
        int parent = -1;
        int first = -1;
        int second = -1;
        Axis axis = Axis::Horizontal;
        int ratio = 5000;
        WindowId window = 0;
        layout::Size minimum{1, 1};
        bool active = true;
    };
    struct Required {
        std::int64_t width = 0;
        std::int64_t height = 0;
        bool active = false;
    };
    std::vector<Node> nodes_;
    int root_ = -1;
    std::size_t size_ = 0;

    int find(WindowId window) const {
        if (!window) return -1;
        for (std::size_t index = 0; index < nodes_.size(); ++index)
            if (nodes_[index].used && nodes_[index].window == window) return static_cast<int>(index);
        return -1;
    }

    int allocate(Node node) {
        node.used = true;
        for (std::size_t index = 0; index < nodes_.size(); ++index)
            if (!nodes_[index].used) {
                nodes_[index] = node;
                return static_cast<int>(index);
            }
        nodes_.push_back(node);
        return static_cast<int>(nodes_.size() - 1);
    }

    bool descendant(int index, int ancestor) const {
        for (; index >= 0; index = nodes_[index].parent)
            if (index == ancestor) return true;
        return false;
    }

    Required measure(int index, int gap, std::vector<Required>& required) const {
        const auto& node = nodes_[index];
        Required result;
        if (node.window) {
            if (node.active) result = {node.minimum.w, node.minimum.h, true};
        } else {
            auto first = measure(node.first, gap, required);
            auto second = measure(node.second, gap, required);
            if (!first.active) result = second;
            else if (!second.active) result = first;
            else if (node.axis == Axis::Horizontal)
                result = {first.width + gap + second.width, std::max(first.height, second.height), true};
            else
                result = {std::max(first.width, second.width), first.height + gap + second.height, true};
        }
        required[index] = result;
        return result;
    }

    void place(int index, layout::Rect area, int gap, const std::vector<Required>& required,
               std::vector<Placement>& placements) const {
        const auto& node = nodes_[index];
        if (!required[index].active) return;
        if (node.window) {
            placements.push_back({node.window, area});
            return;
        }
        if (!required[node.first].active) {
            place(node.second, area, gap, required, placements);
            return;
        }
        if (!required[node.second].active) {
            place(node.first, area, gap, required, placements);
            return;
        }
        bool horizontal = node.axis == Axis::Horizontal;
        auto extent = static_cast<std::int64_t>(horizontal ? area.w : area.h) - gap;
        auto firstMinimum = horizontal ? required[node.first].width : required[node.first].height;
        auto secondMinimum = horizontal ? required[node.second].width : required[node.second].height;
        auto firstExtent = static_cast<int>(std::clamp(extent * node.ratio / 10000, firstMinimum,
                                                      extent - secondMinimum));
        auto firstArea = area;
        auto secondArea = area;
        if (horizontal) {
            firstArea.w = firstExtent;
            secondArea.x += firstExtent + gap;
            secondArea.w -= firstExtent + gap;
        } else {
            firstArea.h = firstExtent;
            secondArea.y += firstExtent + gap;
            secondArea.h -= firstExtent + gap;
        }
        place(node.first, firstArea, gap, required, placements);
        place(node.second, secondArea, gap, required, placements);
    }

public:
    static constexpr std::size_t capacity = 256;
    std::vector<Branch> structure() const {
        std::vector<Branch> result;
        std::vector<int> pending;
        if (root_ >= 0) pending.push_back(root_);
        while (!pending.empty()) {
            auto index = pending.back();
            pending.pop_back();
            const auto& node = nodes_[index];
            result.push_back({node.window, node.window ? Axis::Horizontal : node.axis, node.window ? 5000 : node.ratio});
            if (!node.window) { pending.push_back(node.second); pending.push_back(node.first); }
        }
        return result;
    }
    static std::optional<Tree> fromStructure(const std::vector<Branch>& branches) {
        if (branches.size() > 2 * capacity - 1) return {};
        Tree result;
        struct Slot { int parent; bool second; };
        std::vector<Slot> pending;
        if (!branches.empty()) pending.push_back({-1, false});
        for (const auto& branch : branches) {
            if (pending.empty() || (branch.axis != Axis::Horizontal && branch.axis != Axis::Vertical) ||
                branch.ratio < 100 || branch.ratio > 9900 ||
                (branch.window && (result.contains(branch.window) || result.size_ == capacity ||
                                   branch.axis != Axis::Horizontal || branch.ratio != 5000))) return {};
            auto slot = pending.back();
            pending.pop_back();
            Node node;
            node.parent = slot.parent;
            node.window = branch.window;
            node.axis = branch.axis;
            node.ratio = branch.ratio;
            auto index = result.allocate(node);
            if (slot.parent < 0) result.root_ = index;
            else if (slot.second) result.nodes_[slot.parent].second = index;
            else result.nodes_[slot.parent].first = index;
            if (branch.window) ++result.size_;
            else { pending.push_back({index, true}); pending.push_back({index, false}); }
        }
        if (!pending.empty()) return {};
        return result;
    }
    std::size_t size() const { return size_; }
    bool contains(WindowId window) const { return find(window) >= 0; }
    std::optional<Leaf> leaf(WindowId window) const {
        auto index = find(window);
        if (index < 0) return {};
        const auto& node = nodes_[index];
        return Leaf{node.window, node.minimum, node.active};
    }
    bool replace(WindowId previous, Leaf replacement) {
        auto index = find(previous);
        if (index < 0 || !replacement.window || replacement.minimum.w < 1 || replacement.minimum.h < 1 ||
            (replacement.window != previous && contains(replacement.window))) return false;
        auto& node = nodes_[index];
        node.window = replacement.window;
        node.minimum = replacement.minimum;
        node.active = replacement.active;
        return true;
    }
    std::vector<WindowId> windows() const {
        std::vector<WindowId> result;
        result.reserve(size_);
        for (const auto& node : nodes_)
            if (node.used && node.window) result.push_back(node.window);
        return result;
    }

    bool insert(WindowId window, WindowId target = 0, Axis axis = Axis::Horizontal,
                bool before = false, int ratio = 5000, layout::Size minimum = {1, 1}) {
        if (!window || contains(window) || size_ >= capacity || ratio < 100 || ratio > 9900 ||
            minimum.w < 1 || minimum.h < 1) return false;
        auto targetIndex = find(target);
        if (root_ >= 0 && targetIndex < 0) return false;
        if (root_ < 0 && target) return false;
        Node leaf;
        leaf.window = window;
        leaf.minimum = minimum;
        auto leafIndex = allocate(leaf);
        if (root_ < 0) root_ = leafIndex;
        else {
            auto parent = nodes_[targetIndex].parent;
            Node split;
            split.parent = parent;
            split.axis = axis;
            split.ratio = ratio;
            split.first = before ? leafIndex : targetIndex;
            split.second = before ? targetIndex : leafIndex;
            auto splitIndex = allocate(split);
            nodes_[targetIndex].parent = splitIndex;
            nodes_[leafIndex].parent = splitIndex;
            if (parent < 0) root_ = splitIndex;
            else if (nodes_[parent].first == targetIndex) nodes_[parent].first = splitIndex;
            else nodes_[parent].second = splitIndex;
        }
        ++size_;
        return true;
    }

    bool remove(WindowId window) {
        auto index = find(window);
        if (index < 0) return false;
        auto parent = nodes_[index].parent;
        if (parent < 0) root_ = -1;
        else {
            auto sibling = nodes_[parent].first == index ? nodes_[parent].second : nodes_[parent].first;
            auto grandparent = nodes_[parent].parent;
            nodes_[sibling].parent = grandparent;
            if (grandparent < 0) root_ = sibling;
            else if (nodes_[grandparent].first == parent) nodes_[grandparent].first = sibling;
            else nodes_[grandparent].second = sibling;
            nodes_[parent] = Node{};
        }
        nodes_[index] = Node{};
        --size_;
        return true;
    }

    bool setActive(WindowId window, bool active) {
        auto index = find(window);
        if (index < 0) return false;
        nodes_[index].active = active;
        return true;
    }

    bool setMinimum(WindowId window, layout::Size minimum) {
        auto index = find(window);
        if (index < 0 || minimum.w < 1 || minimum.h < 1) return false;
        nodes_[index].minimum = minimum;
        return true;
    }

    bool setParentRatio(WindowId window, int ratio) {
        auto index = find(window);
        if (index < 0 || nodes_[index].parent < 0 || ratio < 100 || ratio > 9900) return false;
        nodes_[nodes_[index].parent].ratio = ratio;
        return true;
    }

    bool swap(WindowId first, WindowId second) {
        auto firstIndex = find(first);
        auto secondIndex = find(second);
        if (firstIndex < 0 || secondIndex < 0) return false;
        std::swap(nodes_[firstIndex].window, nodes_[secondIndex].window);
        std::swap(nodes_[firstIndex].minimum, nodes_[secondIndex].minimum);
        std::swap(nodes_[firstIndex].active, nodes_[secondIndex].active);
        return true;
    }

    bool adjustParentRatio(WindowId window, int delta) {
        auto index = find(window);
        if (index < 0 || nodes_[index].parent < 0) return false;
        auto& parent = nodes_[nodes_[index].parent];
        auto adjusted = static_cast<std::int64_t>(parent.ratio) +
                        (parent.first == index ? static_cast<std::int64_t>(delta) : -static_cast<std::int64_t>(delta));
        parent.ratio = static_cast<int>(std::clamp<std::int64_t>(adjusted, 100, 9900));
        return true;
    }

    bool move(WindowId window, WindowId target, Axis axis, bool before) {
        auto index = find(window);
        if (index < 0 || !contains(target) || window == target) return false;
        auto leaf = nodes_[index];
        auto proposal = *this;
        proposal.remove(window);
        if (!proposal.insert(window, target, axis, before, 5000, leaf.minimum)) return false;
        proposal.setActive(window, leaf.active);
        *this = std::move(proposal);
        return true;
    }

    bool resizeBoundary(WindowId window, Axis axis, bool trailing, int coordinate,
                        const Solution& solution, int gap) {
        if (solution.status != Status::Ready || gap < 0) return false;
        auto index = find(window);
        if (index < 0) return false;
        for (auto child = index; nodes_[child].parent >= 0; child = nodes_[child].parent) {
            auto parentIndex = nodes_[child].parent;
            auto& parent = nodes_[parentIndex];
            if (parent.axis != axis || ((parent.first == child) != trailing)) continue;
            bool found = false;
            std::int64_t start = 0, end = 0;
            for (const auto& placement : solution.placements) {
                auto leaf = find(placement.window);
                if (leaf < 0 || !descendant(leaf, parentIndex)) continue;
                auto leafStart = static_cast<std::int64_t>(axis == Axis::Horizontal ? placement.bounds.x : placement.bounds.y);
                auto leafEnd = leafStart + (axis == Axis::Horizontal ? placement.bounds.w : placement.bounds.h);
                if (!found) { start = leafStart; end = leafEnd; found = true; }
                else { start = std::min(start, leafStart); end = std::max(end, leafEnd); }
            }
            if (!found || end - start <= gap) return false;
            auto firstExtent = static_cast<std::int64_t>(coordinate) - start - (trailing ? 0 : gap);
            parent.ratio = static_cast<int>(std::clamp<std::int64_t>(firstExtent * 10000 / (end - start - gap), 100, 9900));
            return true;
        }
        return false;
    }

    Solution solve(layout::Rect area, int gap) const {
        Solution result;
        if (area.w < 1 || area.h < 1 || gap < 0 ||
            static_cast<std::int64_t>(area.x) + area.w > std::numeric_limits<int>::max() ||
            static_cast<std::int64_t>(area.y) + area.h > std::numeric_limits<int>::max()) {
            result.status = Status::InvalidArea;
            return result;
        }
        if (root_ < 0) return result;
        std::vector<Required> required(nodes_.size());
        auto minimum = measure(root_, gap, required);
        if (!minimum.active) return result;
        if (minimum.width + 2LL * gap > area.w || minimum.height + 2LL * gap > area.h) {
            result.status = Status::InsufficientSpace;
            return result;
        }
        area.x += gap;
        area.y += gap;
        area.w -= 2 * gap;
        area.h -= 2 * gap;
        result.placements.reserve(size_);
        place(root_, area, gap, required, result.placements);
        return result;
    }
};

inline WindowId neighbor(const Solution& solution, WindowId window, Direction direction) {
    if (solution.status != Status::Ready) return 0;
    auto source = std::find_if(solution.placements.begin(), solution.placements.end(),
                               [window](const Placement& entry) { return entry.window == window; });
    if (source == solution.placements.end()) return 0;
    bool horizontal = direction == Direction::Left || direction == Direction::Right;
    bool positive = direction == Direction::Right || direction == Direction::Down;
    auto primary = [horizontal](layout::Rect bounds) -> std::int64_t {
        return horizontal ? 2LL * bounds.x + bounds.w : 2LL * bounds.y + bounds.h;
    };
    auto crossStart = [horizontal](layout::Rect bounds) -> std::int64_t {
        return horizontal ? bounds.y : bounds.x;
    };
    auto crossEnd = [horizontal, &crossStart](layout::Rect bounds) -> std::int64_t {
        return crossStart(bounds) + (horizontal ? bounds.h : bounds.w);
    };
    WindowId best = 0;
    bool bestAligned = false;
    long double bestDistance = std::numeric_limits<long double>::max();
    for (const auto& candidate : solution.placements) {
        if (candidate.window == window) continue;
        auto delta = primary(candidate.bounds) - primary(source->bounds);
        if (positive ? delta <= 0 : delta >= 0) continue;
        auto crossDelta = crossStart(candidate.bounds) + crossEnd(candidate.bounds) -
                          crossStart(source->bounds) - crossEnd(source->bounds);
        bool aligned = crossStart(candidate.bounds) < crossEnd(source->bounds) &&
                       crossEnd(candidate.bounds) > crossStart(source->bounds);
        auto distance = static_cast<long double>(delta) * delta +
                        static_cast<long double>(crossDelta) * crossDelta;
        if (!best || (aligned && !bestAligned) ||
            (aligned == bestAligned && (distance < bestDistance ||
                                       (distance == bestDistance && candidate.window < best)))) {
            best = candidate.window;
            bestAligned = aligned;
            bestDistance = distance;
        }
    }
    return best;
}
}
