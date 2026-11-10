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
        {   // bottom panel (full span) moves the grid up; top icon does not leave work area
            RECT band = panel::band(monitor, 87, panel::Edge::Bottom), work = panel::without(monitor, 87, panel::Edge::Bottom);
            std::vector<Item> items{{{0, 2160 - 120}}, {{0, 0}}};
            check(desktopicons::plan(items, cell, band, work, panel::Edge::Bottom), "bottom: something moves");
            check(items[0].move && items[0].moved.y == 2160 - 240, "bottom: icon moves up one cell");
            check(!items[1].move, "bottom: icon at top edge is not moved outside work area");
        }
        {   // custom length: centered top panel (e.g. 50% width dock from x=960 to x=2880)
            RECT band{960, 0, 2880, 87}, work{0, 87, 3840, 2160};
            std::vector<Item> items{{{0, 0}}, {{1500, 0}}, {{3000, 0}}};
            check(desktopicons::plan(items, cell, band, work, panel::Edge::Top), "custom top: moves icon under dock");
            check(!items[0].move && items[0].moved.x == 0 && items[0].moved.y == 0, "custom top: left icon outside dock untouched");
            check(items[1].move && items[1].moved.x == 1500 && items[1].moved.y == 120, "custom top: icon under dock pushed down");
            check(!items[2].move && items[2].moved.x == 3000 && items[2].moved.y == 0, "custom top: right icon outside dock untouched");
        }
        {   // custom length: align-left top panel (e.g. from x=0 to x=1500)
            RECT band{0, 0, 1500, 87}, work{0, 87, 3840, 2160};
            std::vector<Item> items{{{0, 0}}, {{2000, 0}}};
            check(desktopicons::plan(items, cell, band, work, panel::Edge::Top), "align-left top: moves");
            check(items[0].move && items[0].moved.y == 120, "align-left top: icon under panel pushed down");
            check(!items[1].move && items[1].moved.y == 0, "align-left top: icon to the right untouched");
        }
        {   // custom length: align-right top panel (e.g. from x=2000 to x=3840)
            RECT band{2000, 0, 3840, 87}, work{0, 87, 3840, 2160};
            std::vector<Item> items{{{0, 0}}, {{2500, 0}}};
            check(desktopicons::plan(items, cell, band, work, panel::Edge::Top), "align-right top: moves");
            check(!items[0].move && items[0].moved.y == 0, "align-right top: icon to the left untouched");
            check(items[1].move && items[1].moved.y == 120, "align-right top: icon under panel pushed down");
        }
        {   // custom length: centered bottom panel (dock at bottom from x=960 to x=2880)
            RECT band{960, 2073, 2880, 2160}, work{0, 0, 3840, 2073};
            std::vector<Item> items{{{0, 2040}}, {{1500, 2040}}, {{3000, 2040}}};
            check(desktopicons::plan(items, cell, band, work, panel::Edge::Bottom), "custom bottom: moves");
            check(!items[0].move && items[0].moved.y == 2040, "custom bottom: left icon untouched");
            check(items[1].move && items[1].moved.y == 1920, "custom bottom: icon under dock pushed up");
            check(!items[2].move && items[2].moved.y == 2040, "custom bottom: right icon untouched");
        }
        {   // custom length: centered left vertical panel (dock from y=500 to y=1500)
            RECT band{0, 500, 87, 1500}, work{87, 0, 3840, 2160};
            std::vector<Item> items{{{0, 0}}, {{0, 700}}, {{0, 1800}}};
            check(desktopicons::plan(items, cell, band, work, panel::Edge::Left), "custom left: moves");
            check(!items[0].move && items[0].moved.x == 0, "custom left: icon above dock untouched");
            check(items[1].move && items[1].moved.x == 115, "custom left: icon under dock pushed right");
            check(!items[2].move && items[2].moved.x == 0, "custom left: icon below dock untouched");
        }
        {   // custom length: centered right vertical panel (dock at right from y=500 to y=1500)
            RECT band{3753, 500, 3840, 1500}, work{0, 0, 3753, 2160};
            std::vector<Item> items{{{3725, 0}}, {{3725, 700}}, {{3725, 1800}}};
            check(desktopicons::plan(items, cell, band, work, panel::Edge::Right), "custom right: moves");
            check(!items[0].move && items[0].moved.x == 3725, "custom right: icon above dock untouched");
            check(items[1].move && items[1].moved.x == 3610, "custom right: icon under dock pushed left");
            check(!items[2].move && items[2].moved.x == 3725, "custom right: icon below dock untouched");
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
