#pragma once
// Pure geometry of the floating panel bar, shared by drawing and hit testing
// and covered by unit tests. All values are physical pixels of the panel window.
#include <vector>
#include <string>
#include <algorithm>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
namespace panel {
#define NOTNOW_PANEL_OVERFLOW 1
// The parts of the bar the user can put in any order (`[appearance] panelOrder=`, edit mode of the panel).
// Title (the name of the window in front) is not in the default order: a bar shows it once the user adds it in the editor.
// The tray widgets after Title (11.11.2026, owner): a widget pulled out of the tray is a part of its own (`w-sound` in
// `panelOrder`), an island that goes anywhere like the clock. A widget block is "detached" exactly when the order lists it:
// none is in the default order, so an INI without them lays out the bar as before, pixel for pixel.
// Files (13.11.2026, owner): the Explorer button pulled off the window strip, an island of its own; like a widget it is on the bar
// exactly when `panelOrder` lists it. Last in the enum so the letters of older zone lists keep their parts.
enum class Block { Logo, Spaces, Tasks, Mode, Tray, Clock, Title, WLayout, WNetwork, WSpeed, WSound, WBattery, WQuick, WSystem, Files, Desktop, WAgents, WMedia, WMic, WDevices, WShelf, WDrawer };
constexpr int BlockCount = 22; // WAgents (13.11.2026): the AI agent icons as one island, last so saved masks and zone letters keep their parts.
// WMedia, WMic, WDevices, WShelf (18.11.2026, owner: everything can be pulled out): the player, the microphone, the charge of the wireless devices
// and the file shelf, each an island of its own like the other widgets. WDrawer: the "four tiles" button that opens the drawer of hidden tray icons.
//  Desktop (13.11.2026): the thin "show desktop" corner button, on the bar exactly when `panelOrder` lists it
constexpr int FirstWidget = (int)Block::WLayout, WidgetCount = (int)Block::WSystem - FirstWidget + 1;
constexpr int WidgetSlots = BlockCount - FirstWidget; // m.widget[] is indexed by block - FirstWidget, so it also covers Files, Desktop and WAgents
constexpr unsigned CoreParts = (1u << 6) - 1; // logo .. clock: a bar never hides all of them
inline bool isWidget(Block b) { return (int)b >= FirstWidget && b != Block::Files && b != Block::Desktop; }
inline const wchar_t* blockName(Block b) {
    static const wchar_t* names[BlockCount] = {L"logo",     L"spaces",    L"tasks",   L"mode",    L"tray",      L"clock",   L"title",
                                               L"w-layout", L"w-network", L"w-speed", L"w-sound", L"w-battery", L"w-quick", L"w-system", L"files", L"desktop", L"w-agents", L"w-media", L"w-mic", L"w-devices", L"w-shelf", L"w-drawer"};
    return names[(int)b];
}
// The tray's own name of a widget block ("sound" for w-sound), "" for the other parts.
inline const wchar_t* widgetOf(Block b) { return isWidget(b) ? blockName(b) + 2 : L""; }
inline int widgetBlock(const std::wstring& name) { // the block of the tray widget `name`, -1 when it has none
    for (int i = FirstWidget; i < BlockCount; ++i)
        if (isWidget((Block)i) && name == widgetOf((Block)i)) return i;
    return -1;
}
inline std::vector<Block> defaultOrder() {
    return {Block::Logo, Block::Spaces, Block::Tasks, Block::Mode, Block::Tray, Block::Clock};
}
// "logo,spaces,tasks,mode,tray,clock" in the user's order. Unknown names and repeats are ignored; a part the text does
// not mention (an older INI, a hand edit) goes after the others in its default place, so no part can be lost.
inline std::vector<Block> parseOrder(const std::wstring& text) {
    std::vector<Block> order;
    auto add = [&](Block b) {
        if (std::find(order.begin(), order.end(), b) == order.end()) order.push_back(b);
    };
    size_t from = 0;
    while (from <= text.size()) {
        size_t to = text.find_first_of(L",; ", from);
        if (to == std::wstring::npos) to = text.size();
        auto word = text.substr(from, to - from);
        for (int i = 0; i < BlockCount; ++i)
            if (!_wcsicmp(word.c_str(), blockName((Block)i))) add((Block)i);
        from = to + 1;
    }
    for (auto b : defaultOrder()) add(b);
    return order;
}
inline std::wstring formatOrder(const std::vector<Block>& order) {
    std::wstring text;
    for (auto b : order) text += (text.empty() ? L"" : L",") + std::wstring(blockName(b));
    return text;
}
// A set of parts as a bit mask (`[appearance] panelHidden=` names the parts that are not shown), "" = none.
inline unsigned parseMask(const std::wstring& text) {
    unsigned mask = 0;
    size_t from = 0;
    while (from <= text.size()) {
        size_t to = text.find_first_of(L",; ", from);
        if (to == std::wstring::npos) to = text.size();
        auto word = text.substr(from, to - from);
        for (int i = 0; i < BlockCount; ++i)
            if (!_wcsicmp(word.c_str(), blockName((Block)i))) mask |= 1u << i;
        from = to + 1;
    }
    if ((mask & CoreParts) == CoreParts) return 0; // a bar with nothing on it is never wanted (the title is not one of the always-present parts)
    return mask;
}
inline std::wstring formatMask(unsigned mask) {
    std::wstring text;
    for (int i = 0; i < BlockCount; ++i)
        if (mask & (1u << i)) text += (text.empty() ? L"" : L",") + std::wstring(blockName((Block)i));
    return text;
}
struct Layout {
    RECT bar{}, logo{}, mode{}, clock{}, tray{}, title{}, files{}, desktop{}, done{}, cancel{}, reset{}, more{};
    std::vector<Block> overflow;
    int hiddenTasks = 0;
    std::vector<RECT> spaces, tasks;
    RECT block[BlockCount]{}; // the whole strip of each part across the bar (hit areas of the edit mode); empty = not shown
    std::vector<RECT> islands; // `[appearance] panelIslands=1`: the floating plates the bar is drawn as (empty = one plate, `bar`)
    bool overfull = false; // zoned bar only: the zones do not fit side by side (compute() then lays the parts out in one run)
};
// `vertical` is a panel on the left or right edge: the same parts stacked in a column, `tray` is then the height
// of the embedded tray instead of its width.
struct Metrics {
    int width = 0, height = 0, dpi = 96, margin = 8, spaces = 5, tasks = 0, tray = 0;
    int cellPercent = 100; // `[appearance] density`: the size of the workspace and task cells along the bar (86 compact, 100 normal, 114 roomy)
    bool vertical = false;
    std::vector<Block> order; // empty = the default order; a part that is not listed is not placed
    bool editing = false; // edit mode adds the "Done" button at the end of the bar
    // Length of the bar along the edge: the whole edge (the classic bar), exactly what the parts need ("content"), or a percentage of the
    // edge. A shorter bar sits at the start, the middle or the end of the edge (align 0, 1, 2); the band the window covers does not change.
    bool lengthContent = false;
    int lengthPercent = 100, align = 1;
    int radius = 0; // corner radius in dp: a round end needs room, so the first and the last part keep away from it
    unsigned hidden = 0; // parts that are not shown (edit mode still lays them out so they can be brought back)
    bool islands = false; // separate floating plates: the window-button strip is an island of its own, the parts either side of it share one
    // Zones (`[appearance] panelZones=`): when `zoned`, every part belongs to the left (0), middle (1) or right (2) zone. The left zone
    // starts at the start of the bar, the right one ends at its end, the middle one sits in the middle; the window strip, being flexible,
    // fills what lies between its zone and the next. Not zoned = one run in `order`, exactly as before.
    bool zoned = false;
    int zone[BlockCount]{};
    // Free places (`[appearance] panelPads=`, 18.11.2026, owner: parts anywhere along the bar, not only in a third of it): dp of empty room
    // beside a part inside its zone, positive before it, negative after it. Zoned bars only; the window strip takes none.
    int pad[BlockCount]{};
    bool files = false; // the Explorer button stands as a part of its own (one task cell long)
    bool desktop = false; // the show-desktop corner button is on the bar (a thin strip, 12 dp)
    int widget[WidgetSlots]{}; // length of each detached tray widget along the bar in px (the panel asks the tray's cell size)
    int titleWidth = 220; // dp: the window title part (`[appearance] panelTitleWidth`, 120..400)
    int logoWidth = 138;  // dp: the logo part along a horizontal bar (the panel measures its mark and word; 138 = the old fixed field)
    int clockWidth = 72;  // dp: the clock part along a horizontal bar (the panel measures its lines; [clock] dateFormat)
    int clockHeight = 40; // dp: the clock part along a vertical bar (the time and the date are stacked; the panel counts the lines)
};
// "llccrrr": one letter per part in the order of the Block enum (l, c, r). Returns false when the text is not a zone list.
// A part the text does not reach keeps the place it has in the classic bar.
inline bool parseZones(const std::wstring& text, int (&zone)[BlockCount]) {
    if (text.empty() || text.size() > (size_t)BlockCount) return false;
    static const int classic[BlockCount] = {0, 0, 1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2}; // logo, spaces | tasks | mode, tray, clock, title, widgets
    int out[BlockCount]{};
    for (int i = 0; i < BlockCount; ++i) {
        if (i >= (int)text.size()) { out[i] = classic[i]; continue; }
        wchar_t c = (wchar_t)towlower(text[i]);
        if (c != L'l' && c != L'c' && c != L'r') return false;
        out[i] = c == L'l' ? 0 : c == L'c' ? 1 : 2;
    }
    std::copy(std::begin(out), std::end(out), std::begin(zone));
    return true;
}
inline std::wstring formatZones(const int (&zone)[BlockCount]) {
    std::wstring text;
    for (int i = 0; i < BlockCount; ++i) text += zone[i] == 0 ? L'l' : zone[i] == 1 ? L'c' : L'r';
    return text;
}
// The free places of the parts (Metrics::pad): "<zone letters>:<dp>,<dp>,..." one number per part in the order of the Block enum. The zones come
// first because a place only means something inside the zone it was made in: when `panelZones` is changed by hand or by a theme, the old
// places no longer match it and are dropped (parsePads gets the current zones and returns false then).
constexpr int MaxPad = 1500;
inline bool anyPad(const int (&pad)[BlockCount]) {
    for (int i = 0; i < BlockCount; ++i)
        if (pad[i]) return true;
    return false;
}
inline std::wstring formatPads(const int (&zone)[BlockCount], const int (&pad)[BlockCount]) {
    std::wstring text = formatZones(zone) + L":";
    for (int i = 0; i < BlockCount; ++i) text += (i ? L"," : L"") + std::to_wstring(pad[i]);
    return text;
}
inline bool parsePads(const std::wstring& text, const int (&zone)[BlockCount], int (&pad)[BlockCount]) {
    int out[BlockCount]{};
    size_t colon = text.find(L':');
    if (colon == std::wstring::npos || text.substr(0, colon) != formatZones(zone)) return false;
    size_t from = colon + 1;
    for (int i = 0; i < BlockCount && from <= text.size(); ++i) {
        size_t to = text.find(L',', from);
        if (to == std::wstring::npos) to = text.size();
        auto word = text.substr(from, to - from);
        wchar_t* end = nullptr;
        long value = word.empty() ? 0 : wcstol(word.c_str(), &end, 10);
        if (!word.empty() && (!end || *end)) return false;
        out[i] = (int)std::clamp(value, (long)-MaxPad, (long)MaxPad);
        from = to + 1;
    }
    std::copy(std::begin(out), std::end(out), std::begin(pad));
    return true;
}
// Monitors without a bar (owner, 12.11.2026: "show the panel on this screen", a switch per monitor): `[appearance]
// panelOffMonitors=` holds their identity keys (monitor_identity.hpp, `device:<path>`), joined by '|'. A monitor that is
// unplugged keeps its place in the list, so its choice is back when it returns. Read by the panel and by the tiler (no band there).
inline std::vector<std::wstring> parseOffMonitors(const std::wstring& text) {
    std::vector<std::wstring> keys;
    size_t from = 0;
    while (from <= text.size()) {
        size_t bar = text.find(L'|', from);
        if (bar == std::wstring::npos) bar = text.size();
        std::wstring key = text.substr(from, bar - from);
        std::transform(key.begin(), key.end(), key.begin(), [](wchar_t c) { return (wchar_t)towlower(c); });
        if (!key.empty() && std::find(keys.begin(), keys.end(), key) == keys.end()) keys.push_back(key);
        from = bar + 1;
    }
    return keys;
}
inline std::wstring formatOffMonitors(const std::vector<std::wstring>& keys) {
    std::wstring text;
    for (const auto& key : keys) {
        if (key.empty()) continue;
        if (!text.empty()) text += L'|';
        text += key;
    }
    return text;
}
inline bool offMonitor(const std::vector<std::wstring>& keys, const std::wstring& key) {
    return !key.empty() && std::find(keys.begin(), keys.end(), key) != keys.end();
}
// The zones that reproduce the classic one-run bar for `order`: what is before the window strip is left, the strip is middle, the rest is right.
inline void classicZones(const std::vector<Block>& order, int (&zone)[BlockCount]) {
    bool after = false;
    for (int i = 0; i < BlockCount; ++i) zone[i] = 2;
    for (auto b : order) {
        if (b == Block::Tasks) { zone[(int)b] = 1; after = true; }
        else zone[(int)b] = after ? 2 : 0;
    }
}
// `order` sorted by zone (stable): the order the zoned layout walks.
inline std::vector<Block> zoneSorted(const std::vector<Block>& order, const int (&zone)[BlockCount]) {
    std::vector<Block> out;
    for (int z = 0; z < 3; ++z)
        for (auto b : order)
            if (zone[(int)b] == z) out.push_back(b);
    return out;
}
enum class Edge { Top, Bottom, Left, Right };
inline bool isVertical(Edge e) { return e == Edge::Left || e == Edge::Right; }
// Value of `[appearance] panelPosition`; anything unknown means top.
inline Edge parseEdge(const std::wstring& text) {
    if (!_wcsicmp(text.c_str(), L"bottom")) return Edge::Bottom;
    if (!_wcsicmp(text.c_str(), L"left")) return Edge::Left;
    if (!_wcsicmp(text.c_str(), L"right")) return Edge::Right;
    return Edge::Top;
}
// The strip of `monitor` taken by a panel `thickness` pixels thick on `edge`.
inline RECT band(RECT monitor, int thickness, Edge edge) {
    RECT r = monitor;
    if (edge == Edge::Bottom)
        r.top = std::max(r.top, r.bottom - thickness);
    else if (edge == Edge::Left)
        r.right = std::min(r.right, r.left + thickness);
    else if (edge == Edge::Right)
        r.left = std::max(r.left, r.right - thickness);
    else
        r.bottom = std::min(r.bottom, r.top + thickness);
    return r;
}
// `area` without the panel band (what is left for tiled windows).
inline RECT without(RECT area, int thickness, Edge edge) {
    if (edge == Edge::Bottom)
        area.bottom -= thickness;
    else if (edge == Edge::Left)
        area.left += thickness;
    else if (edge == Edge::Right)
        area.right -= thickness;
    else
        area.top += thickness;
    return area;
}
inline int scale(int value, int dpi) { return MulDiv(value, dpi, 96); }
// Distance from the monitor's right edge to the right edge of the embedded tray in the default order.
// The panel modules (sound, network, ...) live inside the tray window, so the tray ends right before the clock.
inline int trayInset(int margin, int dpi) { return scale(margin + 6 + 72 + 8, dpi); }
// Vertical panel: the clock closes the column, the tray slot sits right above it.
inline int clockHeightVertical(int dpi) { return scale(40, dpi); }
// Distance from the panel window's end (bottom of the monitor) to the bottom of the embedded tray in the default order.
inline int trayInsetVertical(int margin, int dpi) {
    return scale(margin + 10 + 8, dpi) + clockHeightVertical(dpi);
}
// Side of a cell (workspace, window icon) in a bar `thickness` thick: 30 dp up to the default bar, then it grows with the
// bar (thickness - 12 dp) so a thicker panel gets bigger icons instead of empty space.
inline int pillSize(int thickness, int dpi) {
    return std::min(std::max(scale(30, dpi), thickness - scale(12, dpi)), std::max(1, thickness - 4));
}
// One walk along the bar for both directions: the listed parts follow each other 8 dp apart, the task area takes
// whatever the others leave. In the default order this is the classic bar (logo, workspaces, windows, tiling badge,
// tray, clock).
inline Layout computeLegacy(const Metrics& m) {
    Layout l;
    const bool v = m.vertical;
    int margin = scale(m.margin, m.dpi), gap = scale(8, m.dpi), small = scale(4, m.dpi), pad = scale(6, m.dpi);
    l.bar = {margin, margin, std::max(margin, m.width - margin), std::max(margin, m.height - margin)};
    int across = v ? l.bar.right - l.bar.left : l.bar.bottom - l.bar.top; // the bar's thickness
    int pill = pillSize(across, m.dpi);
    int pillAt = (v ? l.bar.left : l.bar.top) + (across - pill) / 2; // where a pill starts across the bar
    int cell = std::max(1, pill * m.cellPercent / 100);
    int modeAcross = std::min(v ? scale(24, m.dpi) : pill, across); // a horizontal bar: as tall as the other pills (workspaces, windows)
    const int fullFrom = v ? l.bar.top : l.bar.left, fullTo = v ? l.bar.bottom : l.bar.right;
    int radiusPx = std::min(scale(m.radius, m.dpi), across / 2);
    int startPad = std::max(scale(v ? 6 : 8, m.dpi), radiusPx / 2), endPad = std::max(scale(v ? 10 : 6, m.dpi), radiusPx / 2); // the logo mark sits ~16 dp in, the clock text ~8 dp inside its strip: both ends look equally far from the edge
    // The title is no part of its own: the name of the window in front is drawn inside its task button (panel_taskbuttons.hpp).
    auto skip = [&](Block b) {
        return (b == Block::Tray && m.tray <= 0) || b == Block::Title || (isWidget(b) && m.widget[(int)b - FirstWidget] <= 0) || (b == Block::Files && !m.files) || (b == Block::Desktop && !m.desktop) ||
               (!m.editing && (m.hidden & (1u << (int)b)));
    };
    auto order = m.order.empty() ? defaultOrder() : m.order;
    auto lengthOf = [&](Block b) {
        switch (b) {
            case Block::Logo: return v ? pill : scale(m.logoWidth, m.dpi);
            case Block::Spaces: return m.spaces * cell + std::max(0, m.spaces - 1) * small;
            case Block::Mode: return v ? modeAcross : cell;
            case Block::Tray: return m.tray;
            case Block::Clock: return v ? scale(m.clockHeight, m.dpi) : scale(m.clockWidth, m.dpi);
            case Block::Title: return scale(m.titleWidth, m.dpi); // the name of the window in front; longer names are cut with an ellipsis
            case Block::Tasks: break;
            case Block::Files: return cell;
            case Block::Desktop: return scale(12, m.dpi);
            default: return m.widget[(int)b - FirstWidget];
        }
        return 0;
    };
    // The free place of a part (zoned bars): room before it (positive) or after it (negative), in px. The window strip stretches, so it has none.
    auto padBefore = [&](Block b) { return m.zoned && b != Block::Tasks && m.pad[(int)b] > 0 ? scale(std::min(m.pad[(int)b], MaxPad), m.dpi) : 0; };
    auto padAfter = [&](Block b) { return m.zoned && b != Block::Tasks && m.pad[(int)b] < 0 ? scale(std::min(-m.pad[(int)b], MaxPad), m.dpi) : 0; };
    int shown = 0, fixed = 0;
    bool tasksShown = false;
    for (auto b : order) {
        if (skip(b)) continue;
        ++shown;
        fixed += lengthOf(b);
        tasksShown |= b == Block::Tasks;
    }
    const bool zoned = m.zoned;
    // A zoned bar closes with Done, Cancel and Reset after the zones (the one-run bar gets them from compute()).
    const int editDone = m.editing ? scale(v ? 24 : 72, m.dpi) : 0, editReset = m.editing ? scale(28, m.dpi) : 0;
    if (zoned) fixed += 2 * editDone + editReset;
    int doneLength = m.editing && !zoned ? (v ? pill : scale(88, m.dpi)) : 0;
    if (doneLength) {
        ++shown;
        fixed += doneLength;
    }
    // Islands: every block sits on its own plate when m.islands is true. The plates reach `grow` past their parts, so
    // the gap between the parts grows by twice that and the see-through gap between two plates stays the usual 8 dp.
    const bool islands = m.islands;
    const int grow = scale(6, m.dpi);
    auto gapBetween = [&](Block before, Block after) {
        (void)before; (void)after;
        return islands ? gap + 2 * grow : gap;
    };
    int gaps = 0;
    {
        bool first = true;
        Block before = Block::Logo;
        for (auto b : order) {
            if (skip(b)) continue;
            if (!first) gaps += gapBetween(before, b);
            first = false;
            before = b;
        }
    }
    std::vector<Block> zl[3]; // zoned: the shown parts of each zone, in order
    const int zoneGap = islands ? gap + 2 * grow : gap;
    const int buttonSep = islands ? gap + 2 * grow : gap;
    int zoneWidth[3]{}; // fixed lengths and the gaps between them, without the window strip
    if (zoned) {
        for (auto b : order)
            if (!skip(b)) zl[std::clamp(m.zone[(int)b], 0, 2)].push_back(b);
        int nonEmpty = 0;
        gaps = 0;
        for (int z = 0; z < 3; ++z) {
            for (auto b : zl[z]) {
                zoneWidth[z] += lengthOf(b) + padBefore(b) + padAfter(b);
                gaps += padBefore(b) + padAfter(b);
            }
            if (!zl[z].empty()) {
                int blockGap = islands ? gap + 2 * grow : gap;
                zoneWidth[z] += ((int)zl[z].size() - 1) * blockGap;
                gaps += ((int)zl[z].size() - 1) * blockGap;
                ++nonEmpty;
            }
        }
        gaps += std::max(0, nonEmpty - 1) * zoneGap + (m.editing ? 2 * gap + buttonSep : 0);
    } else if (m.editing)
        gaps = std::max(0, shown - 1) * gap; // (the Done button counts as a part)
    // The length of the bar: what the parts need at the least, what they need to show every window, or a share of the edge.
    int fullLength = fullTo - fullFrom, least = startPad + fixed + gaps + endPad;
    int natural = least + (tasksShown ? std::max(m.tasks, m.editing ? 2 : 0) * (cell + small) + scale(8, m.dpi) + small : 0);
    // Edit mode lays out Cancel and Reset after Done (see compute): a bar that fits its content needs room for them, or it would
    // show a "More" button and look different from the finished bar.
    if (m.editing && !zoned) natural += scale(v ? 24 : 72, m.dpi) + scale(28, m.dpi) + 2 * gap + (v ? 0 : scale(40, m.dpi));
    int wanted = m.lengthContent ? natural : (int)((long long)fullLength * std::clamp(m.lengthPercent, 10, 100) / 100);
    int barLength = std::clamp(wanted, std::min(least, fullLength), fullLength);
    int barFrom = fullFrom + (int)((long long)(fullLength - barLength) * std::clamp(m.align, 0, 2) / 2);
    if (v) {
        l.bar.top = barFrom;
        l.bar.bottom = barFrom + barLength;
    } else {
        l.bar.left = barFrom;
        l.bar.right = barFrom + barLength;
    }
    int from = barFrom + startPad, to = barFrom + barLength - endPad;
    int tasksLength = std::max(0, to - from - fixed - gaps);
    auto strip = [&](int at, int length) { // the part across the whole bar
        return v ? RECT{l.bar.left, at, l.bar.right, at + length} : RECT{at, l.bar.top, at + length, l.bar.bottom};
    };
    auto pillRect = [&](int at, int length) {
        return v ? RECT{pillAt, at, pillAt + pill, at + length} : RECT{at, pillAt, at + length, pillAt + pill};
    };
    auto put = [&](Block b, int at, int length) { // the rectangles of one part placed at `at`
        l.block[(int)b] = strip(at, length);
        switch (b) {
            case Block::Logo: l.logo = pillRect(at, length); break;
            case Block::Spaces:
                for (int i = 0; i < m.spaces; ++i) l.spaces.push_back(pillRect(at + i * (cell + small), cell));
                break;
            case Block::Mode:
                l.mode = v ? RECT{l.bar.left + pad / 2, at, l.bar.right - pad / 2, at + length}
                           : RECT{at, l.bar.top + (across - modeAcross) / 2, at + length, l.bar.top + (across - modeAcross) / 2 + modeAcross};
                break;
            case Block::Tray: l.tray = strip(at, length); break;
            case Block::Clock: l.clock = strip(at, length); break;
            case Block::Title: l.title = pillRect(at, length); break;
            case Block::Files: l.files = pillRect(at, length); break;
            case Block::Desktop: l.desktop = pillRect(at, length); break;
            default: break; // a tray widget: its own window stands on `block`
            case Block::Tasks: {
                int start = at + scale(8, m.dpi), end = at + length - small;
                int room = std::max(0, end - start);
                int step = m.tasks ? std::min(cell + small, room / m.tasks) : 0;
                for (int i = 0; i < m.tasks; ++i)
                    l.tasks.push_back(v ? RECT{l.bar.left, start + i * step, l.bar.right, start + (i + 1) * step}
                                        : RECT{start + i * step, pillAt, start + (i + 1) * step, pillAt + pill});
                break;
            }
        }
    };
    int at = from;
    std::vector<std::pair<int, int>> runs; // along-the-bar start and end of the parts of each island
    if (!zoned) {
        bool placed = false;
        Block before = Block::Logo;
        for (auto b : order) {
            if (skip(b)) continue;
            int length = b == Block::Tasks ? tasksLength : lengthOf(b);
            if (length <= 0) continue;
            if (placed) at += gapBetween(before, b);
            if (islands) {
                runs.push_back({at, at + length});
            } else {
                if (!placed || gapBetween(before, b) != gap) runs.push_back({at, at});
                runs.back().second = at + length;
            }
            placed = true;
            before = b;
            put(b, at, length);
            at += length;
        }
        if (doneLength) {
            int btnStart = at + (islands ? gap + 2 * grow : gap);
            l.done = pillRect(btnStart, doneLength);
            if (islands) runs.push_back({btnStart, btnStart + doneLength});
        }
    } else {
        // Where each zone starts. The window strip (flexible) fills what lies between its zone and the neighbour; the middle zone is
        // centred on the bar unless it holds the strip. Zones that cannot stand side by side mark the layout overfull.
        int tz = -1;
        for (int z = 0; z < 3; ++z)
            if (std::find(zl[z].begin(), zl[z].end(), Block::Tasks) != zl[z].end()) tz = z;
        const bool has[3] = {!zl[0].empty(), !zl[1].empty(), !zl[2].empty()};
        const int buttons = m.editing ? 2 * editDone + editReset + 2 * gap + buttonSep : 0, to2 = to - buttons, centre = (from + to2) / 2;
        bool over = false;
        auto between = [&](int ideal, int lo, int hi) {
            if (hi < lo) { over = true; return lo; }
            return std::max(lo, std::min(ideal, hi));
        };
        int start[3]{from, 0, 0}, extent[3]{zoneWidth[0], zoneWidth[1], zoneWidth[2]};
        const int afterLeft = from + (has[0] ? zoneWidth[0] + zoneGap : 0);
        if (tz == 1) {
            start[1] = afterLeft;
            start[2] = to2 - zoneWidth[2];
            extent[1] = start[2] - (has[2] ? zoneGap : 0) - start[1];
        } else if (tz == 0) {
            start[2] = to2 - zoneWidth[2];
            if (has[1]) {
                start[1] = between(centre - zoneWidth[1] / 2, afterLeft, start[2] - (has[2] ? zoneGap : 0) - zoneWidth[1]);
                extent[0] = start[1] - zoneGap - from;
            } else
                extent[0] = (has[2] ? start[2] - zoneGap : to2) - from;
        } else if (tz == 2) {
            if (has[1]) {
                start[1] = between(centre - zoneWidth[1] / 2, afterLeft, to2 - zoneWidth[2] - zoneGap - zoneWidth[1]);
                start[2] = start[1] + zoneWidth[1] + zoneGap;
            } else
                start[2] = afterLeft;
            extent[2] = to2 - start[2];
        } else {
            start[2] = to2 - zoneWidth[2];
            start[1] = between(centre - zoneWidth[1] / 2, afterLeft, start[2] - (has[2] ? zoneGap : 0) - zoneWidth[1]);
        }
        int taskLength = tz >= 0 ? extent[tz] - zoneWidth[tz] : 0;
        if (taskLength < 0) { over = true; taskLength = 0; }
        for (int z = 0, lastEnd = 0; z < 3; ++z) { // the zones follow each other without overlap
            if (!has[z]) continue;
            if (lastEnd && start[z] < lastEnd + zoneGap) over = true;
            lastEnd = start[z] + extent[z];
        }
        for (int z = 0; z < 3; ++z) {
            if (!has[z]) continue;
            int atZone = start[z];
            for (auto b : zl[z]) {
                int length = b == Block::Tasks ? taskLength : lengthOf(b);
                atZone += padBefore(b);
                put(b, atZone, length);
                if (islands) {
                    if (length > 0) runs.push_back({atZone, atZone + length});
                }
                atZone += length + padAfter(b) + (islands ? gap + 2 * grow : gap);
            }
            if (!islands) {
                runs.push_back({start[z], atZone - gap});
            }
        }
        if (m.editing) {
            int atButton = to2 + buttonSep;
            int btnStart = atButton;
            l.done = pillRect(atButton, editDone);
            atButton += editDone + gap;
            l.cancel = pillRect(atButton, editDone);
            atButton += editDone + gap;
            l.reset = pillRect(atButton, editReset);
            atButton += editReset;
            if (islands) {
                runs.push_back({btnStart, atButton});
            }
        }
        l.overfull = over;
    }
    if (islands && runs.size() > 1) {
        for (size_t i = 0; i < runs.size(); ++i) {
            int a = std::max(barFrom, runs[i].first - grow);
            int z = std::min(barFrom + barLength, runs[i].second + grow);
            if (z > a) l.islands.push_back(strip(a, z - a));
        }
    }
    return l;
}
inline Layout compute(const Metrics& m) {
    auto legacy = computeLegacy(m);
    if (m.zoned && legacy.overfull) { // the zones do not fit side by side: one run in zone order, with More
        Metrics flat = m;
        flat.zoned = false;
        flat.order = zoneSorted(m.order.empty() ? defaultOrder() : m.order, m.zone);
        auto laid = compute(flat);
        laid.overfull = true; // the caller can tell that the zones (and the free places in them) were given up
        return laid;
    }
    const bool v = m.vertical;
    const int minimum = scale(24, m.dpi), gap = scale(8, m.dpi), small = scale(4, m.dpi);
    auto length = [v](RECT r) { return v ? r.bottom - r.top : r.right - r.left; };
    bool fits = m.zoned || !m.editing;
    for (auto r : legacy.block) {
        if (r.right <= r.left || r.bottom <= r.top) continue;
        fits &= r.left >= legacy.bar.left && r.top >= legacy.bar.top && r.right <= legacy.bar.right && r.bottom <= legacy.bar.bottom;
    }
    for (auto r : legacy.tasks) fits &= length(r) >= minimum;
    for (auto r : legacy.spaces) fits &= length(r) >= minimum;
    if (fits) return legacy; // Preserve every pixel of an ordinary, already usable layout.
    Layout l;
    l.bar = legacy.bar;
    int across = v ? l.bar.right-l.bar.left : l.bar.bottom-l.bar.top;
    int pill = pillSize(across, m.dpi), pillAt = (v ? l.bar.left : l.bar.top)+(across-pill)/2;
    int radiusPx = std::min(scale(m.radius,m.dpi), across/2); // round ends keep the first and the last part away, as in the ordinary layout
    int from = (v ? l.bar.top : l.bar.left)+std::max(scale(v ? 6 : 8,m.dpi), radiusPx/2);
    int to = (v ? l.bar.bottom : l.bar.right)-std::max(scale(v ? 10 : 6,m.dpi), radiusPx/2);
    int available = std::max(0,to-from);
    auto order = m.order.empty() ? defaultOrder() : m.order;
    if (m.zoned) order = zoneSorted(order, m.zone); // a zoned bar that does not fit anymore is laid out in one run, zone by zone
    int taskCell =std::max(minimum,pill*m.cellPercent/100+small);
    int spaceCell = std::max(minimum,pill*m.cellPercent/100);
    int taskCount = std::clamp(m.tasks,0,100000), spaceCount = std::clamp(m.spaces,0,1000);
    int logo = v ? pill : scale(m.logoWidth,m.dpi);
    int title = 0; // the name of the window in front lives inside its task button: no room of its own
    int sizes[BlockCount]{};
    bool hidden[BlockCount]{};
    const int done = m.editing ? scale(v ? 24 : 72,m.dpi) : 0;
    const int cancel = done, reset = m.editing ? scale(28,m.dpi) : 0;
    const int more = scale(v ? 24 : 40,m.dpi);
    auto masked = [&](Block b) { return !m.editing && (m.hidden & (1u << (int)b)); }; // parts the user hid: no room, not in More
    auto update = [&] {
        sizes[(int)Block::Logo] = logo;
        sizes[(int)Block::Spaces] = spaceCount ? spaceCount*spaceCell+(spaceCount-1)*small : 0;
        sizes[(int)Block::Tasks] = taskCount ? taskCount*taskCell : 0;
        sizes[(int)Block::Mode] = v ? scale(24, m.dpi) : spaceCell;
        sizes[(int)Block::Clock] = v ? scale(m.clockHeight,m.dpi) : scale(m.clockWidth,m.dpi);
        sizes[(int)Block::Tray] = std::max(0,m.tray);
        sizes[(int)Block::Title] = title;
        for (int k = 0; k < WidgetSlots; ++k)
            if (isWidget((Block)(FirstWidget + k))) sizes[FirstWidget + k] = std::max(0, m.widget[k]);
        sizes[(int)Block::Files] = m.files ? taskCell : 0;
        sizes[(int)Block::Desktop] = m.desktop ? scale(12, m.dpi) : 0;
        for (int i = 0; i < BlockCount; ++i)
            if (masked((Block)i)) sizes[i] = 0;
    };
    bool overflow = false;
    // Islands: as in computeLegacy, each block sits on its own plate, which reaches `grow` past its parts.
    const int grow = scale(6,m.dpi);
    auto gapBetween = [&](Block before,Block after) { (void)before; (void)after; return m.islands ? gap+2*grow : gap; };
    auto total = [&] {
        update();
        int sum = 0, count = 0;
        bool first = true;
        Block before = Block::Logo;
        for (auto b : order) if (!hidden[(int)b] && sizes[(int)b]) {
            sum += sizes[(int)b]; ++count;
            if (!first) sum += gapBetween(before,b)-gap;
            first = false;
            before = b;
        }
        if (m.editing) {
            sum += done+cancel+reset;
            count += 3;
            if (m.islands) sum += 2*grow;
        }
        if (overflow) {
            sum += more;
            ++count;
            if (m.islands) sum += 2*grow;
        }
        return sum+std::max(0,count-1)*gap;
    };
    // Compression order is intentional: the title, tasks, workspaces, then the wordmark.
    int deficit = std::max(0,total()-available);
    title -= std::min(std::max(0,title-scale(60,m.dpi)),deficit);
    deficit = std::max(0,total()-available);
    if (taskCount) taskCell -= std::min(taskCell-minimum,(deficit+taskCount-1)/taskCount);
    deficit = std::max(0,total()-available);
    if (spaceCount) spaceCell -= std::min(spaceCell-minimum,(deficit+spaceCount-1)/spaceCount);
    deficit = std::max(0,total()-available);
    logo -= std::min(std::max(0,logo-minimum),deficit);
    if (total() > available) {
        overflow = true;
        int excess = total()-available;
        if (taskCount) taskCount -= std::min(taskCount,(std::max(0,excess)+taskCell-1)/taskCell);
        // Whole blocks that cannot be clicked comfortably move into More. The tray is kept last.
        for (auto b : {Block::Title,Block::Desktop,Block::Files,Block::WDrawer,Block::WShelf,Block::WDevices,Block::WMic,Block::WMedia,Block::WAgents,Block::WSystem,Block::WSpeed,Block::WBattery,Block::WNetwork,Block::WLayout,Block::WQuick,Block::WSound,Block::Logo,Block::Spaces,Block::Mode,Block::Clock,Block::Tasks,Block::Tray}) {
            if (total() <= available) break;
            hidden[(int)b] = true;
        }
    }
    update();
    if (!overflow && !hidden[(int)Block::Tasks] && !masked(Block::Tasks) && std::find(order.begin(),order.end(),Block::Tasks)!=order.end()) {
        int spare=std::max(0,available-total());
        sizes[(int)Block::Tasks] += taskCount ? spare : std::max(0,spare-gap);
    }
    auto strip = [&](int at,int size) { return v ? RECT{l.bar.left,at,l.bar.right,at+size} : RECT{at,l.bar.top,at+size,l.bar.bottom}; };
    auto cell = [&](int at,int size) { return v ? RECT{pillAt,at,pillAt+pill,at+size} : RECT{at,pillAt,at+size,pillAt+pill}; };
    int at = from;
    bool placed = false;
    Block before = Block::Logo;
    std::vector<std::pair<int,int>> runs;
    for (auto b : order) {
        int n = sizes[(int)b];
        if (hidden[(int)b]) { if (n) l.overflow.push_back(b); continue; }
        if (!n) continue;
        if (placed) at += gapBetween(before,b)-gap; // the gap that follows every part is added below; islands make some of them wider
        if (m.islands) {
            runs.push_back({at, at + n});
        } else {
            if (!placed || gapBetween(before,b)!=gap) runs.push_back({at,at});
            runs.back().second = at+n;
        }
        placed = true;
        before = b;
        l.block[(int)b] = strip(at,n);
        switch (b) {
            case Block::Logo: l.logo=cell(at,n); break;
            case Block::Spaces: for (int i=0;i<spaceCount;++i) l.spaces.push_back(cell(at+i*(spaceCell+small),spaceCell)); break;
            case Block::Tasks: for (int i=0;i<taskCount;++i) l.tasks.push_back(cell(at+i*taskCell,taskCell)); break;
            case Block::Mode: l.mode=cell(at,n); break;
            case Block::Tray: l.tray=strip(at,n); break;
            case Block::Clock: l.clock=strip(at,n); break;
            case Block::Title: l.title=cell(at,n); break;
            case Block::Files: l.files=cell(at,n); break;
            case Block::Desktop: l.desktop=cell(at,n); break;
            default: break;
        }
        at += n+gap;
    }
    l.hiddenTasks = std::max(0,m.tasks-(int)l.tasks.size());
    if (overflow) {
        if (m.islands && placed) at += 2 * grow;
        int moreStart = at;
        l.more=cell(at,more);
        at+=more+gap;
        if (m.islands) runs.push_back({moreStart, moreStart + more});
    }
    if (m.editing) {
        if (m.islands && (placed || overflow)) at += 2 * grow;
        int btnStart = at;
        l.done=cell(at,done); at+=done+gap;
        l.cancel=cell(at,cancel); at+=cancel+gap;
        l.reset=cell(at,reset);
        int btnEnd = at + reset;
        at += reset+gap;
        if (m.islands) runs.push_back({btnStart, btnEnd});
    }
    if (m.islands && runs.size() > 1) {
        const int barFrom = v ? l.bar.top : l.bar.left, barTo = v ? l.bar.bottom : l.bar.right;
        for (size_t i = 0; i < runs.size(); ++i) {
            int a = std::max(barFrom, runs[i].first-grow), z = std::min(barTo, runs[i].second+grow);
            if (z > a) l.islands.push_back(strip(a,z-a));
        }
    }
    return l;
}
} // namespace panel
