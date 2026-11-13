#include "../src/desktop_icons.hpp"
#include <iostream>
#include <stdexcept>

static unsigned checks = 0;
static void check(bool condition, const char* message) {
    ++checks;
    if (!condition) throw std::runtime_error(message);
}
using desktopicons::Item;
int main() {
    try {
        const SIZE cell{115, 120};
        const RECT monitor{0, 0, 3840, 2160};
        {   // left panel 87 px wide: only the icons in the strip move, each to the nearest free cell away from the panel
            RECT band = panel::band(monitor, 87, panel::Edge::Left), work = panel::without(monitor, 87, panel::Edge::Left);
            std::vector<Item> items{{{0, 0}}, {{0, 120}}, {{115, 0}}, {{345, 240}}};
            check(desktopicons::plan(items, cell, band, work, panel::Edge::Left), "left: something moves");
            check(items[0].move && items[0].moved.x == 230 && items[0].moved.y == 0, "left: the cell next to it is taken, so it goes one further");
            check(items[1].move && items[1].moved.x == 115 && items[1].moved.y == 120, "left: a free cell is used at once");
            check(!items[2].move && items[2].moved.x == 115 && !items[3].move && items[3].moved.x == 345, "left: icons outside the strip never move");
        }
        {   // nothing under the panel: nothing moves
            RECT band = panel::band(monitor, 87, panel::Edge::Left), work = panel::without(monitor, 87, panel::Edge::Left);
            std::vector<Item> items{{{115, 0}}, {{230, 120}}};
            check(!desktopicons::plan(items, cell, band, work, panel::Edge::Left), "clear grid: no move");
        }
        {   // a band thicker than one cell moves by two
            RECT band = panel::band(monitor, 200, panel::Edge::Left), work = panel::without(monitor, 200, panel::Edge::Left);
            std::vector<Item> items{{{0, 0}}};
            desktopicons::plan(items, cell, band, work, panel::Edge::Left);
            check(items[0].moved.x == 230, "thick band: two cells");
        }
        {   // top panel: down; right panel: left
            RECT band = panel::band(monitor, 87, panel::Edge::Top), work = panel::without(monitor, 87, panel::Edge::Top);
            std::vector<Item> items{{{0, 0}}, {{0, 120}}};
            desktopicons::plan(items, cell, band, work, panel::Edge::Top);
            check(items[0].moved.y == 240 && items[0].moved.x == 0 && !items[1].move && items[1].moved.y == 120, "top: one row down past the taken cell");
            band = panel::band(monitor, 87, panel::Edge::Right);
            work = panel::without(monitor, 87, panel::Edge::Right);
            std::vector<Item> right{{{3800 - 115, 0}}};
            desktopicons::plan(right, cell, band, work, panel::Edge::Right);
            check(right[0].move && right[0].moved.x == 3800 - 230, "right: one cell left");
        }
        {   // bottom panel: up; an icon at the top edge has nothing to do
            RECT band = panel::band(monitor, 87, panel::Edge::Bottom), work = panel::without(monitor, 87, panel::Edge::Bottom);
            std::vector<Item> items{{{0, 2160 - 120}}, {{0, 0}}};
            check(desktopicons::plan(items, cell, band, work, panel::Edge::Bottom), "bottom: something moves");
            check(items[0].move && items[0].moved.y == 2160 - 240, "bottom: icon moves up one cell");
            check(!items[1].move, "bottom: icon at top edge is not moved");
        }
        {   // a bar shorter than the edge still reserves the whole strip (the work area does): icons beside it move out too
            RECT band = panel::band(monitor, 87, panel::Edge::Top), work = panel::without(monitor, 87, panel::Edge::Top);
            std::vector<Item> items{{{0, 0}}, {{1500, 0}}, {{3000, 0}}};
            check(desktopicons::plan(items, cell, band, work, panel::Edge::Top), "short bar: moves");
            check(items[0].move && items[1].move && items[2].move && items[1].moved.y == 120, "short bar: every icon in the strip moves down");
        }
        {   // the icons below stay where they are however many times it is asked: nothing drifts
            RECT band = panel::band(monitor, 87, panel::Edge::Left), work = panel::without(monitor, 87, panel::Edge::Left);
            std::vector<Item> items{{{0, 0}}, {{230, 360}}, {{460, 480}}};
            desktopicons::plan(items, cell, band, work, panel::Edge::Left);
            std::vector<Item> again{{items[0].moved}, {{230, 360}}, {{460, 480}}};
            check(!desktopicons::plan(again, cell, band, work, panel::Edge::Left), "second pass: nothing moves again");
        }
        {   // an icon with no free cell on the way stays put
            RECT band = panel::band(monitor, 87, panel::Edge::Left), work{87, 0, 200, 2160};
            std::vector<Item> items{{{0, 0}}};
            check(!desktopicons::plan(items, cell, band, work, panel::Edge::Left) && !items[0].move, "no room: stays");
        }
        {
            RECT band{0, 0, 87, 2160}, work{87, 0, 3840, 2160};
            std::vector<Item> items{{{0, 0}}};
            check(!desktopicons::plan(items, SIZE{0, 0}, band, work, panel::Edge::Left), "no spacing: no move");
        }
        std::cout << checks << " desktop icon checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cout << "FAIL " << e.what() << '\n';
        return 1;
    }
}
