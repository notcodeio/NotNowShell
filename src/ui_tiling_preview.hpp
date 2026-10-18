#pragma once
#include "ui_kit.hpp"
#include "layout.hpp"
#include "tiling_tree.hpp"
#include "tiling_ribbon.hpp"
#include "tiling_group_layout.hpp"

namespace ui {
inline std::vector<layout::Rect> tilingThumbnail(layout::Rect area, const std::wstring& mode) {
    if(mode==L"groups") {
        tilegroups::Board board;tilegroups::Scope scope{0,L"preview"};
        std::vector<tilegroups::Window> windows{{1,scope},{2,scope},{3,scope},{4,scope}};
        board.synchronize(windows,scope,area,2,4);board.join(2,1,windows);
        std::vector<layout::Rect> result;
        for(const auto& placement:board.solve().visible)result.push_back(placement.geometry.content);
        return result;
    }
    if (mode == L"ribbon") {
        tileribbon::Model model;
        std::vector<tileribbon::Column> columns{{1}, {2}, {3}, {4}};
        model.sync(columns);
        std::vector<layout::Rect> result;
        for (const auto& placement : model.solve(area, 2, 45, columns).visible) result.push_back(placement.bounds);
        return result;
    }
    if (mode == L"smart") {
        tiletree::Tree tree;
        tree.insert(1);
        tree.insert(2, 1);
        tree.insert(3, 2, tiletree::Axis::Vertical);
        tree.insert(4, 3);
        std::vector<layout::Rect> result;
        for (auto placement : tree.solve(area, 2).placements) result.push_back(placement.bounds);
        return result;
    }
    auto selected = mode == L"grid" ? layout::Mode::Grid : mode == L"columns" ? layout::Mode::Columns :
                    mode == L"monocle" ? layout::Mode::Monocle : layout::Mode::Master;
    return layout::tile(area, 4, 2, 58, selected);
}
inline void drawTilingThumbnail(const Canvas& canvas, RECT bounds, const std::wstring& mode) {
    canvas.fill(render::rect(bounds), radius::Chip, canvas.fg(.04f));
    auto rectangles = tilingThumbnail({bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top}, mode);
    for (const auto& rectangle : rectangles) {
        auto tile = D2D1::RectF((float)rectangle.x, (float)rectangle.y,
                                (float)(rectangle.x + rectangle.w), (float)(rectangle.y + rectangle.h));
        canvas.fill(tile, 2, canvas.accent(.25f));
        canvas.stroke(tile, 2, canvas.accent(.8f));
    }
}
}
