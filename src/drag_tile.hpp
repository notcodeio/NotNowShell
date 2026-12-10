#pragma once
// Where a dragged window lands in an ordered layout (master, grid, columns, monocle, and the ribbon's column order).
// No windows and no cursors: the caller passes the slots it already has and the pointer, in pixels.
// The centre of a slot swaps. An edge inserts beside that slot. A window that is not in the list yet
// (floating, or coming from another monitor) cannot swap, so the centre takes the right side instead,
// the same rule the smart layout uses. An empty work area is the whole tile. Holding the float key
// is the caller's flag: the window is put down where it is and the layout is left alone.
#include "layout.hpp"
#include "tiling_interaction.hpp"
#include <cstdint>
#include <utility>
#include <vector>

namespace dragtile {
enum class Kind { None, Tile, Float };

struct Input {
    layout::Rect area{};
    int gap = 0;
    int percent = 58;
    layout::Mode mode = layout::Mode::Master;
    int masterShare = 0;
    const std::vector<int>* columnShares = nullptr;
    const std::vector<int>* rowShares = nullptr;
    std::vector<layout::Rect> slots;
    int moving = -1; // index in slots, or -1 when the window is not among them
    int x = 0;
    int y = 0;
    bool wantFloat = false;
};

struct Result {
    Kind kind = Kind::None;
    tiletree::DropZone zone = tiletree::DropZone::None;
    int target = -1; // index in the slots that were passed in
    layout::Rect preview{};
    layout::Rect targetBounds{};
    std::vector<int> order; // indexes into slots; -1 is a window that was not in the list
    bool allowed = false;
};

inline bool inside(layout::Rect area, int x, int y) {
    return area.w > 0 && area.h > 0 && x >= area.x && y >= area.y &&
           static_cast<std::int64_t>(x) < static_cast<std::int64_t>(area.x) + area.w &&
           static_cast<std::int64_t>(y) < static_cast<std::int64_t>(area.y) + area.h;
}

inline Result plan(const Input& in) {
    Result out;
    if (in.wantFloat) {
        out.kind = Kind::Float;
        out.allowed = true;
        return out;
    }
    if (in.moving < -1 || (in.moving >= 0 && in.moving >= (int)in.slots.size())) return out;

    int hit = -1;
    auto zone = tiletree::DropZone::None;
    for (int index = 0; index < (int)in.slots.size(); ++index) {
        if (index == in.moving) continue;
        auto at = tiletree::dropZone(in.slots[index], in.x, in.y);
        if (at == tiletree::DropZone::None) continue;
        hit = index;
        zone = at;
        break;
    }

    std::vector<int> rest;
    rest.reserve(in.slots.size());
    for (int index = 0; index < (int)in.slots.size(); ++index)
        if (index != in.moving) rest.push_back(index);
    int token = in.moving >= 0 ? in.moving : -1;

    if (hit >= 0) {
        // A window with no slot of its own has nothing to exchange: it takes the side.
        if (token < 0 && zone == tiletree::DropZone::Swap) zone = tiletree::DropZone::Right;
        out.zone = zone;
        out.target = hit;
        out.targetBounds = in.slots[hit];
        if (zone == tiletree::DropZone::Swap) {
            out.order.resize(in.slots.size());
            for (int index = 0; index < (int)in.slots.size(); ++index) out.order[index] = index;
            std::swap(out.order[in.moving], out.order[hit]);
        } else {
            int at = 0;
            for (; at < (int)rest.size(); ++at)
                if (rest[at] == hit) break;
            if (at == (int)rest.size()) return Result{};
            bool before = zone == tiletree::DropZone::Left || zone == tiletree::DropZone::Top;
            out.order = rest;
            out.order.insert(out.order.begin() + (before ? at : at + 1), token);
        }
    } else if (token < 0 && rest.empty() && inside(in.area, in.x, in.y)) {
        out.order = {token};
        out.zone = tiletree::DropZone::Fill;
        out.targetBounds = in.area;
    } else {
        return out;
    }

    std::vector<layout::Size> minimums(out.order.size(), layout::Size{1, 1});
    auto rects = layout::constrained(in.area, in.gap, in.percent, in.mode, minimums, in.columnShares, in.rowShares, in.masterShare);
    int at = -1;
    for (int index = 0; index < (int)out.order.size(); ++index)
        if (out.order[index] == token) {
            at = index;
            break;
        }
    if (at < 0 || at >= (int)rects.size()) return Result{};
    out.preview = rects[at];
    out.kind = Kind::Tile;
    out.allowed = out.preview.w > 0 && out.preview.h > 0;
    if (out.zone == tiletree::DropZone::Fill) out.targetBounds = out.preview;
    return out;
}
} // namespace dragtile
