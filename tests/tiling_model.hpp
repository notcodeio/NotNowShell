#pragma once
#include "../src/tiling_tree.hpp"
#include "../src/tiling_interaction.hpp"
#include "../src/drag_tile.hpp"
#include <chrono>
#include <climits>
#include <cstdlib>
#include <iostream>
#include <map>
#include <random>
#include <set>

namespace tiling_test {
namespace tiling = tiletree;
inline int checks = 0;
inline volatile std::uint64_t benchmarkSink = 0;

inline void expect(bool condition, const char* message) {
    ++checks;
    if (!condition) {
        std::cerr << "FAIL: tiling model: " << message << std::endl;
        std::exit(1);
    }
}

inline layout::Rect bounds(const tiling::Solution& solution, tiling::WindowId window) {
    for (const auto& placement : solution.placements)
        if (placement.window == window) return placement.bounds;
    return {};
}

inline bool equal(layout::Rect first, layout::Rect second) {
    return first.x == second.x && first.y == second.y && first.w == second.w && first.h == second.h;
}

inline bool equal(const tiling::Solution& first, const tiling::Solution& second) {
    if (first.status != second.status || first.placements.size() != second.placements.size()) return false;
    for (std::size_t index = 0; index < first.placements.size(); ++index)
        if (first.placements[index].window != second.placements[index].window ||
            !equal(first.placements[index].bounds, second.placements[index].bounds)) return false;
    return true;
}

inline void validate(const tiling::Solution& solution, layout::Rect area, int gap,
                     const std::map<tiling::WindowId, layout::Size>& active) {
    if (solution.status != tiling::Status::Ready) {
        expect(solution.placements.empty(), "failed solve exposes no partial placement");
        return;
    }
    expect(solution.placements.size() == active.size(), "each active window is placed exactly once");
    std::set<tiling::WindowId> seen;
    for (const auto& placement : solution.placements) {
        expect(seen.insert(placement.window).second, "window identity is unique");
        auto entry = active.find(placement.window);
        expect(entry != active.end(), "placement belongs to active window");
        expect(placement.bounds.w >= entry->second.w && placement.bounds.h >= entry->second.h,
               "technical minimum is respected");
        expect(placement.bounds.x >= area.x + gap && placement.bounds.y >= area.y + gap &&
                   static_cast<std::int64_t>(placement.bounds.x) + placement.bounds.w <=
                       static_cast<std::int64_t>(area.x) + area.w - gap &&
                   static_cast<std::int64_t>(placement.bounds.y) + placement.bounds.h <=
                       static_cast<std::int64_t>(area.y) + area.h - gap,
               "placement stays within work area and outer gap");
    }
    for (std::size_t first = 0; first < solution.placements.size(); ++first)
        for (std::size_t second = first + 1; second < solution.placements.size(); ++second) {
            auto left = solution.placements[first].bounds;
            auto right = solution.placements[second].bounds;
            expect(static_cast<std::int64_t>(left.x) + left.w + gap <= right.x ||
                       static_cast<std::int64_t>(right.x) + right.w + gap <= left.x ||
                       static_cast<std::int64_t>(left.y) + left.h + gap <= right.y ||
                       static_cast<std::int64_t>(right.y) + right.h + gap <= left.y,
                   "tiles neither overlap nor lose their separating gap");
        }
}

inline tiling::Tree balanced(int count, layout::Rect area, int gap) {
    tiling::Tree tree;
    expect(tree.insert(1, 0, tiling::Axis::Horizontal, false, 5000, {64, 48}), "insert root");
    for (int index = 2; index <= count; ++index) {
        auto solution = tree.solve(area, gap);
        expect(solution.status == tiling::Status::Ready, "fixture can be split");
        auto target = std::max_element(solution.placements.begin(), solution.placements.end(),
                                       [](const auto& first, const auto& second) {
                                           return first.bounds.w * first.bounds.h < second.bounds.w * second.bounds.h;
                                       });
        auto axis = target->bounds.w >= target->bounds.h ? tiling::Axis::Horizontal : tiling::Axis::Vertical;
        expect(tree.insert(index, target->window, axis, false, 5000, {64, 48}), "insert local split");
    }
    return tree;
}

template <typename Operation>
inline void benchmark(const char* label, Operation operation) {
    using Clock = std::chrono::steady_clock;
    std::vector<double> samples;
    for (int warmup = 0; warmup < 100; ++warmup) benchmarkSink += operation();
    for (int sample = 0; sample < 101; ++sample) {
        auto start = Clock::now();
        std::uint64_t checksum = 0;
        for (int iteration = 0; iteration < 64; ++iteration) checksum += operation();
        auto end = Clock::now();
        benchmarkSink += checksum;
        samples.push_back(std::chrono::duration<double, std::micro>(end - start).count() / 64);
    }
    std::sort(samples.begin(), samples.end());
    std::cout << "Pure compute benchmark (20 windows), " << label << ": p50=" << samples[50]
              << " us, p95=" << samples[95] << " us; excludes Win32\n";
}

inline void run() {
    using tiling::Axis;
    using tiling::Direction;
    using tiling::Status;
    expect(tiling::dropZone({-400, -200, 400, 200}, -399, -100) == tiling::DropZone::Left &&
               tiling::dropZone({-400, -200, 400, 200}, -1, -100) == tiling::DropZone::Right &&
               tiling::dropZone({-400, -200, 400, 200}, -200, -199) == tiling::DropZone::Top &&
               tiling::dropZone({-400, -200, 400, 200}, -200, -1) == tiling::DropZone::Bottom &&
               tiling::dropZone({-400, -200, 400, 200}, -200, -100) == tiling::DropZone::Swap,
           "drop zones distinguish all edges and center at negative coordinates");
    expect(tiling::dropZone({0, 0, 400, 200}, 400, 100) == tiling::DropZone::None &&
               tiling::dropZone({0, 0, 0, 200}, 0, 100) == tiling::DropZone::None &&
               tiling::dropZone({INT_MIN, INT_MIN, INT_MAX, INT_MAX}, -2, -1000) != tiling::DropZone::None,
           "drop hit testing rejects outside and safely handles extreme coordinates");
    tiling::Tree tree;
    layout::Rect area{-1600, -900, 1600, 900};
    expect(tree.solve(area, 10).placements.empty(), "empty model produces no windows");
    expect(!tree.insert(0) && !tree.insert(1, 9) && !tree.remove(9), "invalid identities rejected");
    expect(tree.insert(1) && !tree.insert(1), "duplicate identity rejected");
    expect(!tree.insert(2, 9) && !tree.insert(2, 1, Axis::Horizontal, false, 99), "invalid split rejected");
    expect(!tree.setParentRatio(1, 6000), "single window has no resize boundary");
    expect(tree.insert(2, 1, Axis::Horizontal, false, 6000), "split focused root");
    auto original = tree.solve(area, 10);
    auto untouched = bounds(original, 2);
    expect(tree.insert(3, 1, Axis::Vertical), "split focused leaf");
    expect(equal(bounds(tree.solve(area, 10), 2), untouched), "insertion leaves unrelated branch untouched");
    auto three = tree.solve(area, 10);
    expect(tree.setParentRatio(1, 7000), "resize local boundary");
    expect(equal(bounds(tree.solve(area, 10), 2), untouched), "resize leaves unrelated branch untouched");
    expect(tree.setParentRatio(1, 5000), "restore ratio");
    expect(equal(tree.solve(area, 10), three), "ratios are deterministic");
    expect(tree.setActive(3, false), "minimize keeps identity");
    expect(tree.size() == 3 && tree.contains(3) && equal(tree.solve(area, 10), original),
           "inactive leaf collapses geometrically without deleting its path");
    expect(tree.setActive(3, true) && equal(tree.solve(area, 10), three), "restore recovers original split");
    expect(tree.remove(3) && equal(tree.solve(area, 10), original), "close collapses only local split");
    auto saved = tree;
    expect(tree.swap(1, 2), "swap leaves");
    expect(equal(bounds(tree.solve(area, 10), 1), untouched), "swap preserves geometry and moves identity");
    tree = saved;
    expect(equal(tree.solve(area, 10), original), "snapshot restore is independent of later edits");
    expect(tree.setMinimum(1, {1400, 100}), "update technical minimum");
    expect(bounds(tree.solve(area, 10), 1).w >= 1400, "solver redistributes space to satisfy minimum");
    expect(tree.setMinimum(2, {1400, 100}), "update second minimum");
    auto failure = tree.solve(area, 10);
    expect(failure.status == Status::InsufficientSpace && failure.placements.empty(),
           "overflow is explicit rather than silently overlapping windows");
    tree = saved;
    auto proposed = tree;
    expect(proposed.insert(3, 2, Axis::Horizontal, false, 5000, {2000, 100}), "prepare candidate insertion");
    expect(proposed.solve(area, 10).status == Status::InsufficientSpace &&
               equal(tree.solve(area, 10), original), "rejected transaction preserves live tree");
    expect(tree.remove(1) && tree.remove(2) && tree.size() == 0, "remove root and sibling");
    expect(tree.insert(999) && tree.contains(999) && !tree.contains(1), "new lifetime never inherits old identity");
    expect(!tree.setMinimum(999, {0, 1}) && !tree.setActive(42, false) && !tree.swap(999, 42),
           "invalid commands do not mutate state");
    expect(tree.solve({0, 0, 0, 100}, 0).status == Status::InvalidArea &&
               tree.solve({0, 0, 100, 100}, -1).status == Status::InvalidArea &&
               tree.solve({INT_MAX, 0, 2, 2}, 0).status == Status::InvalidArea,
           "invalid geometry and integer overflow rejected");
    expect(tree.solve({INT_MIN, INT_MIN, INT_MAX, INT_MAX}, INT_MAX).status == Status::InsufficientSpace,
           "extreme gaps cannot overflow arithmetic");
    expect(tree.solve({INT_MIN, INT_MIN, 1, 1}, 0).status == Status::Ready &&
               tree.solve({INT_MAX - 1, INT_MAX - 1, 1, 1}, 0).status == Status::Ready,
           "single pixel tiles work at coordinate limits");
    expect(tree.setActive(999, false) && tree.solve(area, INT_MAX).placements.empty() &&
               tree.solve(area, INT_MAX).status == Status::Ready, "all minimized windows require no area");
    expect(tree.setActive(999, true), "restore last active leaf");
    expect(!tree.setActive(1, false) && tree.contains(999), "stale lifetime command cannot affect replacement");
    auto unmodified = tree.solve(area, 10);
    expect(!tree.insert(999) && !tree.setParentRatio(999, 10000) && !tree.remove(42) &&
               equal(tree.solve(area, 10), unmodified), "invalid commands leave geometry unchanged");

    tiling::Tree clamped;
    expect(clamped.insert(1) && clamped.insert(2, 1, Axis::Horizontal, false, 3000), "ratio fixture");
    auto requested = clamped.solve(area, 10);
    clamped.setMinimum(1, {1200, 1});
    expect(bounds(clamped.solve(area, 10), 1).w == 1200, "minimum temporarily clamps ratio");
    clamped.setMinimum(1, {1, 1});
    expect(equal(clamped.solve(area, 10), requested), "minimum adjustment does not overwrite user ratio");
    auto moved = clamped;
    expect(moved.insert(3, 2, tiling::Axis::Vertical) && moved.move(3, 1, tiling::Axis::Horizontal, true),
           "move leaf into explicit drop edge");
    auto movedSolution = moved.solve(area, 10);
    expect(bounds(movedSolution, 3).x < bounds(movedSolution, 1).x && !moved.move(3, 3, tiling::Axis::Vertical, false),
           "edge insertion honors ordering and rejects self insertion");
    auto resized = saved;
    auto resizeSolution = resized.solve(area, 10);
    auto requestedEdge = bounds(resizeSolution, 1).x + 1100;
    expect(resized.resizeBoundary(1, tiling::Axis::Horizontal, true, requestedEdge, resizeSolution, 10),
           "resize shared boundary from first child");
    auto resizedSolution = resized.solve(area, 10);
    expect(std::abs(bounds(resizedSolution, 1).w - 1100) <= 1 &&
               bounds(resizedSolution, 2).x == bounds(resizedSolution, 1).x + bounds(resizedSolution, 1).w + 10,
           "shared boundary resizes neighbors without gaps or overlap");
    expect(resized.resizeBoundary(2, tiling::Axis::Horizontal, false, requestedEdge + 10,
                                   resizeSolution, 10), "resize same shared boundary from second child");
    expect(equal(resized.solve(area, 10), resizedSolution), "shared-boundary operation is symmetric");
    expect(clamped.solve({0, 0, 1, 1}, 0).status == Status::InsufficientSpace,
           "two windows cannot overlap inside a single pixel");
    expect(clamped.setActive(1, false) && clamped.insert(3, 1, Axis::Vertical), "insert beside dormant leaf");
    clamped.setActive(1, true);
    expect(clamped.solve(area, 10).placements.size() == 3, "dormant branch retains its insertion point");

    tiling::Tree independentMonitor;
    independentMonitor.insert(1);
    auto independentGeometry = independentMonitor.solve({1920, 0, 2560, 1440}, 12);
    clamped.setParentRatio(1, 8000);
    expect(equal(independentMonitor.solve({1920, 0, 2560, 1440}, 12), independentGeometry),
           "workspace/monitor models do not share mutable state");

    for (int count : {1, 2, 3, 5, 7, 10, 20})
        for (int dpi : {96, 120, 144, 192}) {
            layout::Rect monitor{-1920 * dpi / 96, -1080 * dpi / 96, 1920 * dpi / 96, 1080 * dpi / 96};
            int gap = 10 * dpi / 96;
            auto model = balanced(count, monitor, gap);
            std::map<tiling::WindowId, layout::Size> active;
            for (int index = 1; index <= count; ++index) {
                active[index] = {64 * dpi / 96, 48 * dpi / 96};
                expect(model.setMinimum(index, active[index]), "scale physical minimum");
            }
            auto solution = model.solve(monitor, gap);
            expect(solution.status == Status::Ready, "representative window count fits");
            validate(solution, monitor, gap, active);
            auto gapless = model.solve(monitor, 0);
            std::int64_t total = 0;
            for (auto placement : gapless.placements) total += 1LL * placement.bounds.w * placement.bounds.h;
            expect(total == 1LL * monitor.w * monitor.h, "incomplete grid rows leave no unused area");
        }

    tiling::Tree focus;
    expect(focus.insert(1) && focus.insert(2, 1) && focus.insert(3, 2, Axis::Vertical), "focus fixture");
    auto geometry = focus.solve(area, 10);
    expect(tiling::neighbor(geometry, 1, Direction::Right) == 2 &&
               tiling::neighbor(geometry, 2, Direction::Down) == 3 &&
               tiling::neighbor(geometry, 3, Direction::Up) == 2 &&
               tiling::neighbor(geometry, 3, Direction::Left) == 1, "directional focus uses spatial neighbors");
    expect(!tiling::neighbor(geometry, 1, Direction::Left) &&
               !tiling::neighbor(geometry, 42, Direction::Right) &&
               !tiling::neighbor(failure, 1, Direction::Right), "focus never wraps or uses invalid solutions");
    focus.setActive(2, false);
    expect(tiling::neighbor(focus.solve(area, 10), 1, Direction::Right) == 3, "focus skips inactive leaves");

    tiling::Tree stress;
    for (std::size_t index = 1; index <= tiling::Tree::capacity; ++index)
        expect(stress.insert(index, index == 1 ? 0 : index - 1), "bounded deep tree accepts supported capacity");
    expect(!stress.insert(1000, 1), "capacity exhaustion is explicit");
    auto deepest = stress.solve({0, 0, 256, 1}, 0);
    expect(deepest.status == Status::Ready && deepest.placements.size() == 256, "deep tree can be solved");
    for (std::size_t index = 1; index <= tiling::Tree::capacity; ++index)
        expect(stress.remove(index), "deep tree collapses safely");

    std::mt19937 random(0xA37E);
    std::map<tiling::WindowId, layout::Size> active;
    std::map<tiling::WindowId, layout::Size> known;
    tiling::WindowId next = 1;
    for (int iteration = 0; iteration < 3000; ++iteration) {
        auto selected = known.begin();
        if (!known.empty()) std::advance(selected, random() % known.size());
        auto command = random() % 6;
        if (known.empty() || (command == 0 && known.size() < 20)) {
            auto target = known.empty() ? 0 : selected->first;
            layout::Size minimum{static_cast<int>(random() % 120 + 1), static_cast<int>(random() % 80 + 1)};
            expect(stress.insert(next, target, random() % 2 ? Axis::Horizontal : Axis::Vertical,
                                 random() % 2 != 0, 100 + random() % 9801, minimum), "random insert");
            known[next] = active[next] = minimum;
            ++next;
        } else if (command == 1) {
            expect(stress.remove(selected->first), "random close");
            active.erase(selected->first);
            known.erase(selected);
        } else if (command == 2) {
            bool enabled = !active.count(selected->first);
            expect(stress.setActive(selected->first, enabled), "random minimize/restore");
            if (enabled) active[selected->first] = selected->second;
            else active.erase(selected->first);
        } else if (command == 3) {
            stress.setParentRatio(selected->first, 100 + random() % 9801);
        } else if (command == 4) {
            expect(stress.swap(selected->first, known.begin()->first), "random swap");
        } else {
            selected->second = {static_cast<int>(random() % 500 + 1), static_cast<int>(random() % 300 + 1)};
            expect(stress.setMinimum(selected->first, selected->second), "random minimum change");
            if (active.count(selected->first)) active[selected->first] = selected->second;
        }
        expect(stress.size() == known.size(), "random lifecycle preserves window count");
        layout::Rect stepArea = (iteration % 5 == 0)
                                    ? layout::Rect{-1920, -1080, 1920, 1080}
                                    : (iteration % 7 == 0) ? layout::Rect{0, 0, 1280, 720} : area;
        auto solution = stress.solve(stepArea, iteration % 21);
        validate(solution, stepArea, iteration % 21, active);
        expect(equal(solution, stress.solve(stepArea, iteration % 21)), "repeated solve is pure and stable");
    }

    // Multi-mode pure layout fuzzer across Master/Grid/Columns/Monocle, negative coordinates, and extreme constraints.
    {
        std::mt19937 layoutRng(0x5EED2026u);
        const layout::Mode modes[] = {layout::Mode::Master, layout::Mode::Grid, layout::Mode::Columns, layout::Mode::Monocle};
        const layout::Rect areas[] = {
            {0, 0, 3840, 2072}, {3840, 0, 2560, 1392}, {-1920, 0, 1920, 1040}, {0, 0, 640, 480}, {0, 0, 12, 12}, {0, 0, 1, 1}};
        for (int iter = 0; iter < 2500; ++iter) {
            auto mon = areas[layoutRng() % std::size(areas)];
            auto mode = modes[layoutRng() % std::size(modes)];
            int count = static_cast<int>(layoutRng() % 17); // 0..16 windows
            int gapVal = static_cast<int>(layoutRng() % 41);
            int ratioVal = static_cast<int>(20 + layoutRng() % 61);
            int masterShare = (layoutRng() % 3 == 0) ? 0 : static_cast<int>(2000 + layoutRng() % 6001);
            std::vector<layout::Size> mins(count);
            for (int k = 0; k < count; ++k) {
                int mw = (layoutRng() % 9 == 0) ? 1600 : static_cast<int>(layoutRng() % 420);
                int mh = (layoutRng() % 9 == 0) ? 1200 : static_cast<int>(layoutRng() % 280);
                mins[k] = {mw, mh};
            }
            auto first = layout::constrained(mon, gapVal, ratioVal, mode, mins, nullptr, nullptr, masterShare);
            auto second = layout::constrained(mon, gapVal, ratioVal, mode, mins, nullptr, nullptr, masterShare);
            expect((int)first.size() == count && first.size() == second.size(), "constrained output count matches input");
            for (int k = 0; k < count; ++k) {
                expect(equal(first[k], second[k]), "constrained solve is deterministic");
                expect(first[k].w >= 1 && first[k].h >= 1, "constrained tiles stay positive");
                if (mon.w >= 3 && mon.h >= 3) {
                    expect(first[k].x >= mon.x && first[k].y >= mon.y &&
                               static_cast<std::int64_t>(first[k].x) + first[k].w <= static_cast<std::int64_t>(mon.x) + mon.w &&
                               static_cast<std::int64_t>(first[k].y) + first[k].h <= static_cast<std::int64_t>(mon.y) + mon.h,
                           "constrained tile stays within monitor work area");
                }
            }
            bool stacked = count > 1 && first[0].x == first[1].x && first[0].y == first[1].y;
            if (mode != layout::Mode::Monocle && !stacked) {
                if (count >= 2) {
                    for (int k = 0; k < count; ++k)
                        expect(first[k].w >= mins[k].w && first[k].h >= mins[k].h,
                               "non-overlapping multi-window layout respects minimums");
                }
                for (int i = 0; i < count; ++i)
                    for (int j = i + 1; j < count; ++j)
                        expect(static_cast<std::int64_t>(first[i].x) + first[i].w <= first[j].x ||
                                   static_cast<std::int64_t>(first[j].x) + first[j].w <= first[i].x ||
                                   static_cast<std::int64_t>(first[i].y) + first[i].h <= first[j].y ||
                                   static_cast<std::int64_t>(first[j].y) + first[j].h <= first[i].y,
                               "non-overlapping multi-mode tiles never overlap");
            }
        }
    }

    {
        layout::Rect area{0, 0, 1000, 800};
        auto slots = layout::tile(area, 2, 10, 58, layout::Mode::Master);
        expect(slots.size() == 2, "two master slots");
        auto centre = slots[1];
        dragtile::Input input;
        input.area = area;
        input.gap = 10;
        input.percent = 58;
        input.mode = layout::Mode::Master;
        input.slots = slots;
        input.moving = 0;
        input.x = centre.x + centre.w / 2;
        input.y = centre.y + centre.h / 2;
        auto swapped = dragtile::plan(input);
        expect(swapped.kind == dragtile::Kind::Tile && swapped.allowed && swapped.zone == tiletree::DropZone::Swap &&
                   swapped.order.size() == 2 && swapped.order[0] == 1 && swapped.order[1] == 0 &&
                   swapped.preview.x == slots[1].x && swapped.preview.w == slots[1].w,
               "centre of the other tile swaps and previews that slot");
        input.x = centre.x + centre.w / 8;
        auto before = dragtile::plan(input);
        expect(before.kind == dragtile::Kind::Tile && before.zone == tiletree::DropZone::Left && before.order.size() == 2 &&
                   before.order[0] == 0 && before.order[1] == 1 && before.preview.x == slots[0].x,
               "leading edge inserts before the tile, which keeps the master in front");
        input.x = centre.x + centre.w * 7 / 8;
        auto after = dragtile::plan(input);
        expect(after.kind == dragtile::Kind::Tile && after.zone == tiletree::DropZone::Right && after.order[0] == 1 &&
                   after.order[1] == 0,
               "far edge inserts after the tile");
        auto three = layout::tile(area, 3, 10, 58, layout::Mode::Master);
        input.slots = three;
        input.moving = 2;
        input.x = three[0].x + three[0].w * 7 / 8;
        input.y = three[0].y + three[0].h / 2;
        auto inserted = dragtile::plan(input);
        expect(inserted.zone == tiletree::DropZone::Right && inserted.order.size() == 3 && inserted.order[0] == 0 &&
                   inserted.order[1] == 2 && inserted.order[2] == 1 && inserted.preview.x > three[0].x,
               "inserting after the master lands in the first stack slot");
        input.moving = -1;
        input.slots = {three[0]};
        input.x = three[0].x + three[0].w / 2;
        input.y = three[0].y + three[0].h / 2;
        auto joined = dragtile::plan(input);
        expect(joined.kind == dragtile::Kind::Tile && joined.zone == tiletree::DropZone::Right && joined.order.size() == 2 &&
                   joined.order[0] == 0 && joined.order[1] == -1 && joined.preview.x > three[0].x,
               "a window that is not tiled yet takes the side instead of swapping");
        input.slots.clear();
        input.x = 500;
        input.y = 400;
        auto filled = dragtile::plan(input);
        expect(filled.kind == dragtile::Kind::Tile && filled.zone == tiletree::DropZone::Fill && filled.order.size() == 1 &&
                   filled.order[0] == -1 && filled.preview.w > 900 && filled.preview.x >= area.x,
               "an empty monitor previews the whole work area");
        input.slots = slots;
        input.moving = 0;
        input.x = -50;
        input.y = -50;
        auto missed = dragtile::plan(input);
        expect(missed.kind == dragtile::Kind::None && missed.order.empty(), "a pointer outside every tile previews nothing");
        input.x = centre.x + centre.w / 2;
        input.y = centre.y + centre.h / 2;
        input.wantFloat = true;
        auto floating = dragtile::plan(input);
        expect(floating.kind == dragtile::Kind::Float && floating.allowed && floating.order.empty(),
               "the float key drops the window where it is and does not retile");
        input.wantFloat = false;
        input.moving = 9;
        expect(dragtile::plan(input).kind == dragtile::Kind::None, "a slot index that is not in the list is ignored");
    }
    auto measured = balanced(20, {0, 0, 1920, 1080}, 10);
    benchmark("persistent tree", [&] {
        auto solution = measured.solve({0, 0, 1920, 1080}, 10);
        return solution.placements.size() + solution.placements.front().bounds.w;
    });
    std::vector<layout::Size> minimums(20, {64, 48});
    for (auto mode : {layout::Mode::Master, layout::Mode::Grid, layout::Mode::Columns, layout::Mode::Monocle})
        benchmark(mode == layout::Mode::Master ? "legacy master" : mode == layout::Mode::Grid ? "legacy grid" :
                  mode == layout::Mode::Columns ? "legacy columns" : "legacy monocle", [&] {
            auto result = layout::constrained({0, 0, 1920, 1080}, 10, 58, mode, minimums);
            return result.size() + result.front().w;
        });
    std::cout << checks << " tiling model checks passed\n";
}
}
