#pragma once
// One-time move of Explorer's desktop icons out from under the panel.
// Explorer keeps its icons where the user left them, so an icon that was in the strip the panel now covers stays
// behind it. This shifts the icon grid by whole cells (so every icon keeps its grid place) once per panel edge and size.
// `plan()` is pure geometry (unit-tested); `nudge()` talks to Explorer's desktop view through IFolderView2, which COM
// marshals across processes (LVM_GETITEMPOSITION would need memory inside Explorer).
#include "panel_layout.hpp"
#include <algorithm>
#include <string>
#include <vector>
namespace desktopicons {
struct Item {
    POINT at;       // top-left of the icon cell in the view's client coordinates
    POINT moved{};  // result of plan()
    bool move = false;
};
inline bool overlaps(const RECT& a, const RECT& b) {
    return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
}
// `band` is the strip under the panel and `work` the area left for icons, both in view coordinates; `cell` is the grid
// spacing. When any icon touches the band, the whole grid moves away from the panel by the number of cells that clears
// it; an icon whose new place would leave the work area stays where it is. Returns true when something moves.
inline bool plan(std::vector<Item>& items, SIZE cell, const RECT& band, const RECT& work, panel::Edge edge) {
    if (cell.cx <= 0 || cell.cy <= 0) return false;
    auto cellRect = [&](POINT p) { return RECT{p.x, p.y, p.x + cell.cx, p.y + cell.cy}; };
    bool touches = std::any_of(items.begin(), items.end(), [&](auto& i) { return overlaps(cellRect(i.at), band); });
    if (!touches) return false;
    int bandX = band.right - band.left, bandY = band.bottom - band.top;
    POINT shift{};
    if (edge == panel::Edge::Left) shift.x = ((bandX + cell.cx - 1) / cell.cx) * cell.cx;
    else if (edge == panel::Edge::Right) shift.x = -((bandX + cell.cx - 1) / cell.cx) * cell.cx;
    else if (edge == panel::Edge::Top) shift.y = ((bandY + cell.cy - 1) / cell.cy) * cell.cy;
    else shift.y = -((bandY + cell.cy - 1) / cell.cy) * cell.cy;

    bool fullSpan = false;
    if (edge == panel::Edge::Top || edge == panel::Edge::Bottom) {
        fullSpan = (band.left <= work.left && band.right >= work.right);
    } else {
        fullSpan = (band.top <= work.top && band.bottom >= work.bottom);
    }

    bool any = false;
    for (auto& item : items) {
        RECT r = cellRect(item.at);
        bool inSpan = fullSpan;
        if (!inSpan) {
            if (edge == panel::Edge::Top || edge == panel::Edge::Bottom) {
                inSpan = (r.left < band.right && r.right > band.left);
            } else {
                inSpan = (r.top < band.bottom && r.bottom > band.top);
            }
        }
        if (!inSpan) {
            item.move = false;
            item.moved = item.at;
            continue;
        }

        POINT target{item.at.x + shift.x, item.at.y + shift.y};
        auto rect = cellRect(target);
        bool inside = rect.left >= work.left && rect.top >= work.top && rect.right <= work.right && rect.bottom <= work.bottom;
        item.move = inside;
        item.moved = target;
        any = any || inside;
    }
    return any;
}
// The state file keeps the last edge+thickness that was handled, so the shift happens once, not on every start.
inline std::wstring statePath() {
    wchar_t base[MAX_PATH]{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    std::wstring dir = std::wstring(base) + L"\\NotNow";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\desktop-icons.ini";
}
inline std::wstring stateKey(panel::Edge edge, int thickness) {
    return std::to_wstring((int)edge) + L":" + std::to_wstring(thickness);
}
inline bool alreadyDone(const std::wstring& key) {
    wchar_t text[64]{};
    GetPrivateProfileStringW(L"nudge", L"done", L"", text, 64, statePath().c_str());
    return key == text;
}
inline void remember(const std::wstring& key) {
    WritePrivateProfileStringW(L"nudge", L"done", key.c_str(), statePath().c_str());
}
} // namespace desktopicons
