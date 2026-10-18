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
        {   // left panel 87 px wide: the first column moves one whole cell, the grid keeps its shape
            RECT band = panel::band(monitor, 87, panel::Edge::Left), work = panel::without(monitor, 87, panel::Edge::Left);
            std::vector<Item> items{{{0, 0}}, {{0, 120}}, {{115, 0}}, {{345, 240}}};
            check(desktopicons::plan(items, cell, band, work, panel::Edge::Left), "left: something moves");
            check(items[0].move && items[0].moved.x == 115 && items[0].moved.y == 0, "left: first column shifts by one cell");
            check(items[2].moved.x == 230 && items[3].moved.x == 460, "left: the whole grid keeps its shape");
            check(items[1].moved.y == 120, "left: rows do not change");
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
        {   // top panel moves the grid down; right panel moves it left
            RECT band = panel::band(monitor, 87, panel::Edge::Top), work = panel::without(monitor, 87, panel::Edge::Top);
            std::vector<Item> items{{{0, 0}}, {{0, 120}}};
            desktopicons::plan(items, cell, band, work, panel::Edge::Top);
            check(items[0].moved.y == 120 && items[0].moved.x == 0 && items[1].moved.y == 240, "top: one row down");
            band = panel::band(monitor, 87, panel::Edge::Right);
            work = panel::without(monitor, 87, panel::Edge::Right);
            std::vector<Item> right{{{3800 - 115, 0}}};
            desktopicons::plan(right, cell, band, work, panel::Edge::Right);
            check(right[0].move && right[0].moved.x == 3800 - 230, "right: one cell left");
        }
        {   // an icon that would leave the work area stays put
            RECT band = panel::band(monitor, 87, panel::Edge::Left), work = panel::without(monitor, 87, panel::Edge::Left);
            std::vector<Item> items{{{0, 0}}, {{3840 - 115, 0}}};
            desktopicons::plan(items, cell, band, work, panel::Edge::Left);
            check(items[0].move && !items[1].move, "edge icon is left alone");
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
