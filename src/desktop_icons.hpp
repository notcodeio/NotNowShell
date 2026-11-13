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
// `band` is the strip the panel reserves and `work` the area left for icons, both in view coordinates; `cell` is the grid
// spacing. As with the Windows taskbar only the icons that stand in the band move (an icon never leaves its place for another
// reason): each goes away from the panel to the nearest grid cell that is free and inside the work area. An icon that has no
// such cell stays where it is. Returns true when something moves.
inline bool plan(std::vector<Item>& items, SIZE cell, const RECT& band, const RECT& work, panel::Edge edge) {
    if (cell.cx <= 0 || cell.cy <= 0) return false;
    auto cellRect = [&](POINT p) { return RECT{p.x, p.y, p.x + cell.cx, p.y + cell.cy}; };
    POINT step{};
    if (edge == panel::Edge::Left) step.x = cell.cx;
    else if (edge == panel::Edge::Right) step.x = -cell.cx;
    else if (edge == panel::Edge::Top) step.y = cell.cy;
    else step.y = -cell.cy;
    for (auto& item : items) {
        item.move = false;
        item.moved = item.at;
    }
    bool any = false;
    for (size_t i = 0; i < items.size(); ++i) {
        if (!overlaps(cellRect(items[i].moved), band)) continue;
        int limit = std::max<int>(1, (int)((work.right - work.left) / cell.cx + (work.bottom - work.top) / cell.cy));
        for (int k = 1; k <= limit; ++k) {
            POINT target{items[i].at.x + step.x * k, items[i].at.y + step.y * k};
            auto rect = cellRect(target);
            bool vertical = edge == panel::Edge::Left || edge == panel::Edge::Right;
            bool acrossOut = vertical ? (rect.top < work.top || rect.bottom > work.bottom) : (rect.left < work.left || rect.right > work.right);
            bool farOut = edge == panel::Edge::Left ? rect.right > work.right : edge == panel::Edge::Right ? rect.left < work.left
                        : edge == panel::Edge::Top ? rect.bottom > work.bottom : rect.top < work.top;
            if (acrossOut || farOut) break; // no room that way
            if (overlaps(rect, band) || rect.left < work.left || rect.top < work.top || rect.right > work.right || rect.bottom > work.bottom) continue;
            bool taken = false;
            for (size_t j = 0; j < items.size() && !taken; ++j)
                if (j != i && overlaps(rect, cellRect(items[j].moved))) taken = true;
            if (taken) continue;
            items[i].moved = target;
            items[i].move = true;
            any = true;
            break;
        }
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
