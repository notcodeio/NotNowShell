#pragma once
#include "tiling_tree.hpp"
#include <set>

namespace tileribbon {
struct Column {
    tiletree::WindowId window;
    layout::Size minimum{1, 1};
    int width = 0;
    bool active = true;
};
struct View {
    tiletree::Status status = tiletree::Status::Ready;
    std::vector<tiletree::Placement> visible;
    std::vector<tiletree::WindowId> parked, rejected;
    tiletree::WindowId selected = 0, anchor = 0;
};
struct Model {
    std::vector<tiletree::WindowId> order;
    tiletree::WindowId selected = 0, anchor = 0;

    bool sync(const std::vector<Column>& columns) {
        if (columns.size() > 256) return false;
        std::set<tiletree::WindowId> ids;
        for (const auto& column : columns)
            if (!column.window || !ids.insert(column.window).second || column.minimum.w < 1 ||
                column.minimum.h < 1 || column.width < 0) return false;
        std::set<tiletree::WindowId> oldIds;
        for (auto window : order) if (!window || !oldIds.insert(window).second) return false;
        auto old = std::find(order.begin(), order.end(), selected);
        auto oldIndex = old == order.end() ? 0 : std::size_t(old - order.begin());
        order.erase(std::remove_if(order.begin(), order.end(), [&](auto window) { return !ids.count(window); }), order.end());
        for (const auto& column : columns)
            if (std::find(order.begin(), order.end(), column.window) == order.end()) order.push_back(column.window);
        if (!ids.count(selected)) selected = order.empty() ? 0 : order[std::min(oldIndex, order.size() - 1)];
        if (!ids.count(anchor)) anchor = selected;
        return true;
    }
    tiletree::WindowId neighbor(tiletree::WindowId window, int direction, const std::vector<Column>& columns, bool wrap = false) const {
        std::vector<tiletree::WindowId> active;
        for (auto candidate : order)
            for (const auto& column : columns) if (column.window == candidate && column.active) active.push_back(candidate);
        if (active.empty()) return 0;
        auto found = std::find(active.begin(), active.end(), window);
        if (found == active.end()) return direction > 0 ? active.front() : active.back();
        auto index = int(found - active.begin()) + (direction > 0 ? 1 : -1);
        if (wrap) index = (index + int(active.size())) % int(active.size());
        return index >= 0 && index < int(active.size()) ? active[index] : 0;
    }
    View solve(layout::Rect area, int gap, int percent, const std::vector<Column>& columns, bool centered = false) const {
        View result;
        Model normalized = *this;
        if (!normalized.sync(columns) || gap < 0 || percent < 25 || percent > 100 || area.w < 1 || area.h < 1 ||
            std::int64_t(area.x) + area.w > INT32_MAX || std::int64_t(area.y) + area.h > INT32_MAX ||
            std::int64_t(gap) * 2 >= area.w || std::int64_t(gap) * 2 >= area.h) {
            result.status = tiletree::Status::InvalidArea; return result;
        }
        layout::Rect inner{area.x + gap, area.y + gap, area.w - 2 * gap, area.h - 2 * gap};
        std::vector<Column> active;
        for (auto window : normalized.order) for (auto column : columns) if (column.window == window && column.active) {
            if (column.minimum.w > inner.w || column.minimum.h > inner.h) { result.rejected.push_back(window); break; }
            column.width = std::clamp(column.width ? column.width : int(std::int64_t(inner.w) * percent / 100), column.minimum.w, inner.w);
            active.push_back(column);
        }
        if (active.empty()) return result;
        auto indexOf = [&](auto window) {
            auto found = std::find_if(active.begin(), active.end(), [&](const auto& column) { return column.window == window; });
            return found == active.end() ? active.size() : std::size_t(found - active.begin());
        };
        auto selectedIndex = indexOf(normalized.selected), start = indexOf(normalized.anchor);
        if (selectedIndex == active.size()) {
            auto old = std::find(normalized.order.begin(), normalized.order.end(), normalized.selected);
            selectedIndex = active.size() - 1;
            for (std::size_t index = 0; index < active.size(); ++index)
                if (std::find(normalized.order.begin(), normalized.order.end(), active[index].window) >= old) { selectedIndex = index; break; }
        }
        std::size_t end = start;
        if (!centered) {
            if (start == active.size()) start = selectedIndex;
            auto endOf = [&](std::size_t begin) {
                std::int64_t used = 0;
                auto tail = begin;
                while (tail < active.size() && used + active[tail].width + (tail > begin ? gap : 0) <= inner.w) {
                    used += active[tail].width + (tail > begin ? gap : 0); ++tail;
                }
                return tail;
            };
            if (selectedIndex < start) start = selectedIndex;
            while (selectedIndex >= endOf(start)) ++start;
            end = endOf(start);
        } else {
            start = selectedIndex;
            end = selectedIndex + 1;
            std::int64_t used = active[selectedIndex].width;
            bool expandRight = true;
            for (std::size_t tries = 0; tries < active.size() * 2; ++tries) {
                bool grew = false;
                if (expandRight && end < active.size() && used + gap + active[end].width <= inner.w) {
                    used += gap + active[end++].width;
                    grew = true;
                } else if (!expandRight && start > 0 && used + gap + active[start - 1].width <= inner.w) {
                    used += gap + active[--start].width;
                    grew = true;
                } else if (end < active.size() && used + gap + active[end].width <= inner.w) {
                    used += gap + active[end++].width;
                    grew = true;
                } else if (start > 0 && used + gap + active[start - 1].width <= inner.w) {
                    used += gap + active[--start].width;
                    grew = true;
                }
                expandRight = !expandRight;
                if (!grew) break;
            }
        }
        result.selected = active[selectedIndex].window;
        result.anchor = active[start].window;
        std::int64_t left = inner.x;
        if (centered) {
            std::int64_t blockW = 0, beforeSelectedW = 0;
            for (std::size_t index = start; index < end; ++index) {
                if (index > start) blockW += gap;
                if (index == selectedIndex) beforeSelectedW = blockW;
                blockW += active[index].width;
            }
            std::int64_t desiredSelectedX = std::int64_t(inner.x) + (std::int64_t(inner.w) - active[selectedIndex].width) / 2;
            std::int64_t minLeft = inner.x, maxLeft = std::int64_t(inner.x) + inner.w - blockW;
            left = std::clamp(desiredSelectedX - beforeSelectedW, minLeft, std::max(minLeft, maxLeft));
        }
        for (std::size_t index = 0; index < active.size(); ++index) {
            if (index < start || index >= end) result.parked.push_back(active[index].window);
            else {
                result.visible.push_back({active[index].window, {int(left), inner.y, active[index].width, inner.h}});
                left += active[index].width + gap;
            }
        }
        return result;
    }
};
}
