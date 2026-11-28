#pragma once
// Unified spatial focus and swap commands (FocusLeft..SwapDown) for Classic layouts (master, grid, columns).
// Reuses tiletree::neighbor across all visible tiled windows on the current workspace (including across monitors).

#include "tiling_tree.hpp"
#include <algorithm>
#include <vector>

namespace classicnav {

inline bool command(int operation, HWND targetWindow) {
    if (!tiling || operation < FocusLeft || operation > SwapDown) return false;
    bool swapping = operation >= SwapLeft;
    auto dir = (tiletree::Direction)(operation - (swapping ? SwapLeft : FocusLeft));

    tiletree::Solution geometry;
    geometry.status = tiletree::Status::Ready;
    for (auto& cl : clients) {
        if (!valid(cl) || cl.space != current || cl.floating || cl.smartFloating || cl.hidden ||
            !IsWindowVisible(cl.w) || IsIconic(cl.w))
            continue;
        RECT r{};
        GetWindowRect(cl.w, &r);
        DwmGetWindowAttribute(cl.w, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r));
        geometry.placements.push_back({cl.generation, {r.left, r.top, std::max(1L, r.right - r.left), std::max(1L, r.bottom - r.top)}});
    }
    if (geometry.placements.empty()) return false;

    Client* currentClient = find(targetWindow);
    if (!currentClient || currentClient->space != current || currentClient->floating ||
        currentClient->smartFloating || currentClient->hidden || IsIconic(currentClient->w)) {
        if (swapping) return false;
        auto remembered = find(focused[current]);
        HWND fallback = (remembered && !remembered->floating && !remembered->smartFloating &&
                         !remembered->hidden && IsWindowVisible(remembered->w) && !IsIconic(remembered->w))
                            ? remembered->w
                            : smart::clientFor(geometry.placements.front().window)->w;
        if (fallback) focusWindow(fallback);
        return false;
    }

    auto nextId = tiletree::neighbor(geometry, currentClient->generation, dir);
    auto destClient = smart::clientFor(nextId);
    if (!destClient) return false;

    if (!swapping) {
        focusWindow(destClient->w);
        return false;
    }

    HWND srcHwnd = currentClient->w, dstHwnd = destClient->w;
    HMONITOR monSrc = monitorFor(*currentClient), monDst = monitorFor(*destClient);
    auto itSrc = std::find_if(clients.begin(), clients.end(), [srcHwnd](const Client& c) { return c.w == srcHwnd; });
    auto itDst = std::find_if(clients.begin(), clients.end(), [dstHwnd](const Client& c) { return c.w == dstHwnd; });
    if (itSrc == clients.end() || itDst == clients.end()) return false;

    if (monSrc != monDst) {
        itSrc->monitorOverride = monDst;
        itSrc->preferredMonitor = monitorRegistry.key(monDst);
        itDst->monitorOverride = monSrc;
        itDst->preferredMonitor = monitorRegistry.key(monSrc);
        itSrc->positionAttempts = itDst->positionAttempts = 0;
        itSrc->positionedAt = itDst->positionedAt = 0;
    }
    std::iter_swap(itSrc, itDst);
    focused[current] = srcHwnd;
    return true;
}

} // namespace classicnav
