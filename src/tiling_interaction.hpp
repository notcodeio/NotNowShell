#pragma once
#include "layout.hpp"
#include "tiling_types.hpp"
#include <cstdint>

namespace tiletree {
inline DropZone dropZone(layout::Rect area, int horizontal, int vertical) {
    auto offsetX = static_cast<std::int64_t>(horizontal) - area.x;
    auto offsetY = static_cast<std::int64_t>(vertical) - area.y;
    if (area.w < 1 || area.h < 1 || offsetX < 0 || offsetY < 0 || offsetX >= area.w || offsetY >= area.h)
        return DropZone::None;
    auto horizontalDistance = std::min(offsetX, area.w - offsetX);
    auto verticalDistance = std::min(offsetY, area.h - offsetY);
    if (horizontalDistance > area.w / 4 && verticalDistance > area.h / 4) return DropZone::Swap;
    if (horizontalDistance * area.h <= verticalDistance * area.w)
        return offsetX < area.w / 2 ? DropZone::Left : DropZone::Right;
    return offsetY < area.h / 2 ? DropZone::Top : DropZone::Bottom;
}
}
