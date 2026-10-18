#pragma once
#include "../src/tiling_scene.hpp"
#include <iostream>
#include <random>

namespace scene_test {
inline int checks = 0;
inline void check(bool condition, const char* message) {
    ++checks;
    if (!condition) { std::cerr << "FAIL: tiling scene: " << message << std::endl; std::exit(1); }
}
inline bool equal(const tiletree::Scene& first, const tiletree::Scene& second) {
    if (first.boards.size() != second.boards.size()) return false;
    for (const auto& board : first.boards) {
        auto other = second.board(board.monitor);
        if (!other || !tiling_test::equal(board.area, other->area) || board.gap != other->gap ||
            !tiling_test::equal(board.tree.solve(board.area, board.gap), other->tree.solve(other->area, other->gap))) return false;
        auto leaves = board.tree.windows();
        auto counterparts = other->tree.windows();
        std::sort(leaves.begin(), leaves.end());
        std::sort(counterparts.begin(), counterparts.end());
        if (leaves != counterparts) return false;
        for (auto window : leaves) {
            auto left = board.tree.leaf(window), right = other->tree.leaf(window);
            if (left->minimum.w != right->minimum.w || left->minimum.h != right->minimum.h || left->active != right->active)
                return false;
        }
    }
    return true;
}
inline tiletree::Scene fixture(int count, int dpi) {
    tiletree::Scene result;
    result.boards = {{L"device:left", {}, {-1920 * dpi / 96, -1080 * dpi / 96, 1920 * dpi / 96, 1080 * dpi / 96}, 10 * dpi / 96},
                     {L"device:right", {}, {0, 0, 2560, 1440}, 16}, {L"device:empty", {}, {2560, -900, 1600, 900}, 8}};
    for (int index = 1; index <= count; ++index) {
        auto& board = result.boards[(index - 1) % 2];
        auto solution = board.tree.solve(board.area, board.gap);
        tiletree::WindowId target = 0;
        layout::Rect largest{};
        for (auto placement : solution.placements)
            if (!target || 1LL * placement.bounds.w * placement.bounds.h > 1LL * largest.w * largest.h) {
                target = placement.window;
                largest = placement.bounds;
            }
        check(board.tree.insert(index, target, largest.w >= largest.h ? tiletree::Axis::Horizontal : tiletree::Axis::Vertical,
                                 false, 5000, {64, 48}), "fixture inserts stable identities on distinct displays");
    }
    check(result.valid(), "fixture scene is valid");
    return result;
}
inline void validate(const tiletree::Scene& scene, int count) {
    check(scene.valid(), "transaction retains valid scene and globally unique identities");
    std::size_t total = 0;
    for (const auto& board : scene.boards) {
        total += board.tree.size();
        auto solution = board.tree.solve(board.area, board.gap);
        for (auto placement : solution.placements) {
            auto minimum = board.tree.leaf(placement.window)->minimum;
            auto bounds = placement.bounds;
            check(bounds.w >= minimum.w && bounds.h >= minimum.h && bounds.x >= board.area.x + board.gap &&
                      bounds.y >= board.area.y + board.gap &&
                      1LL * bounds.x + bounds.w <= 1LL * board.area.x + board.area.w - board.gap &&
                      1LL * bounds.y + bounds.h <= 1LL * board.area.y + board.area.h - board.gap,
                  "transaction respects work area, gaps and per-display minimums");
        }
        for (std::size_t first = 0; first < solution.placements.size(); ++first)
            for (std::size_t second = first + 1; second < solution.placements.size(); ++second) {
                auto left = solution.placements[first].bounds, right = solution.placements[second].bounds;
                check(left.x + left.w + board.gap <= right.x || right.x + right.w + board.gap <= left.x ||
                          left.y + left.h + board.gap <= right.y || right.y + right.h + board.gap <= left.y,
                      "no transaction causes overlapping tiles");
            }
    }
    check(total == (std::size_t)count, "transfer never loses or duplicates a window");
}
inline void run() {
    using tiletree::DropZone;
    auto original = fixture(6, 96);
    for (auto zone : {DropZone::Left, DropZone::Right, DropZone::Top, DropZone::Bottom, DropZone::Swap}) {
        auto moved = original;
        check(moved.transfer(1, L"device:right", 2, zone, {80, 60}, {70, 50}), "cross-display move or swap commits");
        validate(moved, 6);
        check(moved.owner(1)->monitor == L"device:right" && moved.owner(1)->tree.leaf(1)->minimum.w == 80,
              "destination uses its own physical minimum");
        if (zone == DropZone::Swap)
            check(moved.owner(2)->monitor == L"device:left" && moved.owner(2)->tree.leaf(2)->minimum.w == 70,
                  "center swaps the other window back to source display with converted minimum");
        auto restored = original;
        check(equal(restored, original), "whole scene snapshot restores both displays");
    }
    auto filled = original;
    check(filled.transfer(1, L"device:empty", 0, DropZone::Fill, {100, 70}), "drop onto empty monitor fills its usable area");
    validate(filled, 6);
    auto full = filled.board(L"device:empty")->tree.solve(filled.board(L"device:empty")->area, 8).placements.front().bounds;
    check(full.w == 1584 && full.h == 884, "empty monitor placement honors outer gap exactly");
    auto dormant = original;
    dormant.boards[2].tree.insert(99);
    dormant.boards[2].tree.setActive(99, false);
    check(dormant.transfer(1, L"device:empty", 0, DropZone::Fill, {80, 60}) &&
              dormant.board(L"device:empty")->tree.contains(99), "empty viewport retains minimized paths");
    for (bool failOnSource : {false, true}) {
        auto rejected = original;
        check(!rejected.transfer(1, L"device:right", 2, DropZone::Swap,
                                 failOnSource ? layout::Size{64, 48} : layout::Size{4000, 4000},
                                 failOnSource ? layout::Size{4000, 4000} : layout::Size{64, 48}) && equal(rejected, original),
              "failure on either display rolls back both trees");
    }
    auto invalid = original;
    check(!invalid.transfer(1, L"missing", 2, DropZone::Left, {64, 48}) &&
              !invalid.transfer(1, L"device:right", 1, DropZone::Swap, {64, 48}) &&
              !invalid.transfer(1, L"device:right", 500, DropZone::Swap, {64, 48}) &&
              !invalid.transfer(1, L"device:right", 2, DropZone::None, {64, 48}) &&
              !invalid.transfer(1, L"device:right", 2, DropZone::Left, {0, 48}) && equal(invalid, original),
          "invalid commands and stale target identities are atomic failures");
    auto duplicate = original;
    duplicate.boards[2].tree.insert(1);
    check(!duplicate.valid() && !duplicate.transfer(1, L"device:right", 2, DropZone::Left, {64, 48}),
          "ambiguous lifetime in two trees is rejected instead of guessed");
    auto crowded = original;
    crowded.boards[2].gap = 0;
    for (std::size_t index = 0; index < tiletree::Tree::capacity; ++index)
        check(crowded.boards[2].tree.insert(100 + index, index ? 99 + index : 0), "capacity fixture created");
    auto crowdedBefore = crowded;
    check(crowded.valid() && !crowded.transfer(1, L"device:empty", 100, DropZone::Right, {1, 1}) &&
              equal(crowded, crowdedBefore), "full destination rejects transfer without deleting source leaf");
    auto world = original.geometry();
    for (auto placement : world.placements)
        for (auto direction : {tiletree::Direction::Left, tiletree::Direction::Right, tiletree::Direction::Up, tiletree::Direction::Down}) {
            auto selected = tiletree::neighbor(world, placement.window, direction);
            if (selected) check(original.owner(selected) != nullptr, "directional focus spans valid connected display models");
        }
    auto ghost = original;
    ghost.board(L"device:left")->tree.remove(1);
    check(ghost.transfer(1, L"device:right", 2, DropZone::Right, {64, 48}), "explicit placement can recover a deferred live window");
    validate(ghost, 6);
    for (int count : {1, 2, 3, 5, 7, 10, 20})
        for (int dpi : {96, 120, 144, 192}) {
            auto example = fixture(count, dpi);
            check(example.transfer(1, L"device:empty", 0, DropZone::Fill, {64 * dpi / 96, 48 * dpi / 96}),
                  "representative window count transfers across synthetic mixed DPI");
            validate(example, count);
        }
    auto stress = fixture(20, 96);
    std::mt19937 random(0xD15A1A7);
    for (int iteration = 0; iteration < 2500; ++iteration) {
        tiletree::WindowId moving = random() % 20 + 1;
        auto destination = stress.boards[random() % stress.boards.size()];
        auto placements = destination.tree.solve(destination.area, destination.gap).placements;
        tiletree::WindowId target = placements.empty() ? 0 : placements[random() % placements.size()].window;
        auto zone = placements.empty() ? DropZone::Fill : (DropZone)(random() % 5 + 1);
        auto before = stress;
        bool accepted = stress.transfer(moving, destination.monitor, target, zone,
                                        {static_cast<int>(random() % 150 + 1), static_cast<int>(random() % 100 + 1)}, {64, 48});
        if (!accepted) check(equal(stress, before), "random failed transaction preserves every board");
        validate(stress, 20);
        if (iteration % 17 == 0) {
            auto restored = before;
            check(restored.valid(), "random snapshot remains independently restorable");
        }
    }
    auto measured = fixture(20, 96);
    tiling_test::benchmark("scene copy + cross-display swap + validation", [&] {
        auto proposal = measured;
        bool accepted = proposal.transfer(1, L"device:right", 2, DropZone::Swap, {64, 48}, {64, 48});
        return proposal.geometry().placements.size() + (accepted ? 1 : 0);
    });
    std::cout << checks << " tiling scene/transaction checks passed\n";
}
}
