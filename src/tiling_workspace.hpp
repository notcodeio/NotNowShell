#pragma once
#include "tiling_scene.hpp"

namespace tiletree {
inline bool transferWorkspace(Scene& source, Scene& destination, Leaf moving, const std::wstring& monitor,
                              WindowId target, Axis axis) {
    if (&source == &destination || !moving.window || moving.minimum.w < 1 || moving.minimum.h < 1 ||
        !source.valid() || !destination.valid() || destination.owner(moving.window)) return false;
    std::set<WindowId> windows;
    for (const auto* scene : {&source, &destination})
        for (const auto& board : scene->boards)
            for (auto generation : board.tree.windows()) if (!windows.insert(generation).second) return false;
    auto nextSource = source;
    auto nextDestination = destination;
    auto board = nextDestination.board(monitor);
    if (!board) return false;
    if (auto original = nextSource.owner(moving.window)) original->tree.remove(moving.window);
    if (!board->tree.insert(moving.window, target, axis, false, 5000, moving.minimum)) return false;
    board->tree.setActive(moving.window, moving.active);
    if (!nextSource.valid() || !nextDestination.valid()) return false;
    source = std::move(nextSource);
    destination = std::move(nextDestination);
    return true;
}
}
