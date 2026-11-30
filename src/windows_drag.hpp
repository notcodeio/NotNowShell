#pragma once
// Part of windows.cpp: floating window at the screen edge, live resize and drag events
static layout::Mode classicModeFor(HMONITOR mon) {
    if (!mon) return activeMode();
    auto& cs = classicStateFor(mon);
    return layoutRules.empty() ? cs.mode : cs.shownMode;
}
// ---- A floating window dragged to an edge of the screen joins the layout ----------------------------------------------------
// Only a window the user (or a rule) made floating can come back this way; a dialog, a fixed-size window or a game never.
static HWND floatDrag = nullptr;
// A floating window only joins the layout when the pointer rested at the edge (the highlight shows it) or Shift is held: a window
// that is merely let go near the edge stays where it is.
constexpr ULONGLONG FloatEdgeDwell = 350;
static int floatZone = 0;
static ULONGLONG floatZoneSince = 0;
static bool floatEdgeArmed(int zone) {
    ULONGLONG now = GetTickCount64();
    if (!zone) { floatZone = 0; return false; }
    if (zone != floatZone) { floatZone = zone; floatZoneSince = now; }
    return now - floatZoneSince >= FloatEdgeDwell;
}
static bool floatMayTile(const Client& c) {
    return c.floating && !c.scratchpad && !c.pinned && (c.floatSource == whyhere::SourceUser || c.floatSource == whyhere::SourceRule);
}
// 0 = not at an edge; else 1 left, 2 right, 3 top, 4 bottom of the work area of the monitor under the pointer.
static int edgeZone(POINT p, HMONITOR& monitor, RECT& area) {
    monitor = MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST);
    UINT dpi = monitorDpi(monitor);
    area = workArea(monitor, dpi);
    int band = MulDiv(40, dpi, 96);
    if (p.x < area.left + band) return 1;
    if (p.x >= area.right - band) return 2;
    if (p.y < area.top + band) return 3;
    if (p.y >= area.bottom - band) return 4;
    return 0;
}
// The tiled windows of `monitor` in layout order (what tileMonitor lays out), as indices into `clients`.
static std::vector<size_t> tiledOn(HMONITOR monitor) {
    std::vector<size_t> list;
    for (size_t i = 0; i < clients.size(); ++i) {
        auto& c = clients[i];
        if (c.space == current && !c.floating && !c.smartFloating && !c.hidden && !IsIconic(c.w) && IsWindowVisible(c.w) && monitorFor(c) == monitor)
            list.push_back(i);
    }
    return list;
}
// What a floating window dragged to an edge gets: in the classic layouts the slot it would take (first for the left and top
// edge, last for the right and bottom), in the others the half of the screen at that edge (the layout places it there).
static BOOL floatTilePreview(HWND window, POINT point, TilingPreview& result) {
    result = TilingPreview{};
    auto client = find(window);
    if (!tiling || floatDrag != window || !client || !floatMayTile(*client)) return FALSE;
    HMONITOR monitor = nullptr;
    RECT area{};
    int zone = edgeZone(point, monitor, area);
    if (!floatEdgeArmed(zone)) return FALSE;
    RECT slot = area;
    if (!smartTiling && !ribbonTiling && !groupTiling) {
        UINT dpi = monitorDpi(monitor);
        auto count = tiledOn(monitor).size();
        std::vector<layout::Size> minimums(count + 1, layout::Size{1, 1});
        auto& cs = classicStateFor(monitor);
        auto rects = layout::constrained(layout::Rect{area.left, area.top, area.right - area.left, area.bottom - area.top}, MulDiv(gap, dpi, 96), cs.ratio, classicModeFor(monitor), minimums, nullptr, nullptr, cs.masterShare);
        size_t index = zone == 1 || zone == 3 ? 0 : count;
        if (index >= rects.size()) return FALSE;
        slot = {rects[index].x, rects[index].y, rects[index].x + rects[index].w, rects[index].y + rects[index].h};
    } else {
        if (zone == 1) slot.right = (area.left + area.right) / 2;
        else if (zone == 2) slot.left = (area.left + area.right) / 2;
        else if (zone == 3) slot.bottom = (area.top + area.bottom) / 2;
        else slot.top = (area.top + area.bottom) / 2;
    }
    result.zone = tiletree::DropZone::None;
    result.bounds = slot;
    result.allowed = TRUE;
    return TRUE;
}
static void dropFloating(Client& client, POINT point) {
    HMONITOR monitor = nullptr;
    RECT area{};
    int zone = edgeZone(point, monitor, area);
    bool rested = zone && zone == floatZone && GetTickCount64() - floatZoneSince >= FloatEdgeDwell;
    floatZone = 0;
    if (!zone || (!rested && GetKeyState(VK_SHIFT) >= 0)) return;
    HWND w = client.w;
    client.floating = false;
    client.floatSource = whyhere::SourceNone;
    client.monitorOverride = monitor;
    client.positionedAt = 0;
    client.positionAttempts = 0;
    if (!smartTiling && !ribbonTiling && !groupTiling) { // classic: the window takes the first or the last slot of the monitor
        auto list = tiledOn(monitor);
        auto self = std::find_if(clients.begin(), clients.end(), [&](const Client& c) { return c.w == w; });
        if (!list.empty() && self != clients.end()) {
            size_t from = self - clients.begin();
            size_t to = zone == 1 || zone == 3 ? list.front() : list.back();
            if (from < to) std::rotate(clients.begin() + from, clients.begin() + from + 1, clients.begin() + to + 1);
            else if (from > to) std::rotate(clients.begin() + to, clients.begin() + from, clients.begin() + from + 1);
        }
    }
    refresh();
}
// Master layout: the master share (per 10,000 of width) that matches the dragged window's visible frame, taken from the master
// column's right edge: the dragged window is the master (its width) or a stack window whose left edge moved (room left of it).
// `before` is the frame at the press. Both edges travelling together is a carry, not a resize, so the share stays.
static int liveMasterShareFor(HWND w, const RECT& visible, const RECT& before, HMONITOR mon) {
    if (classicModeFor(mon) != layout::Mode::Master || smartTiling || ribbonTiling || groupTiling || !dragSplit) return 0;
    HWND master = nullptr;
    int count = 0;
    for (auto& cl : clients)
        if (cl.space == current && !cl.floating && !cl.hidden && !cl.overlapping && !IsIconic(cl.w) && IsWindowVisible(cl.w) && monitorFor(cl) == mon) {
            if (!master) master = cl.w;
            ++count;
        }
    if (count < 2 || !master) return 0;
    UINT dpi = monitorDpi(mon);
    long slack = MulDiv(16, (int)dpi, 96);
    if (!layout::splitEdgeMoved(visible.left - before.left, visible.right - before.right, w == master, slack)) return 0;
    auto area = workArea(mon, dpi);
    int edge = std::clamp(MulDiv(gap, dpi, 96), 0, (int)std::max(0L, std::min(area.right - area.left, area.bottom - area.top) / 8));
    int width = area.right - area.left - 3 * edge;
    if (width <= 0) return 0;
    long masterWidth = w == master ? visible.right - visible.left : visible.left - edge - (area.left + edge);
    return (int)(((long long)masterWidth * 10000 + width / 2) / width);
}
static void gripHide() {} // resize grip removed: the user sees the window border only (owner 28.11.2026)
static void rememberMasterRatio() {
    if (!dragMonitor) return;
    auto& cs = classicStateFor(dragMonitor);
    dragRatioSnapshot = cs.ratio;
    dragShareSnapshot = cs.masterShare;
}
static void restoreMasterRatioSnapshot() {
    if (dragRatioSnapshot < 0 || !dragMonitor) return;
    auto& cs = classicStateFor(dragMonitor);
    cs.ratio = dragRatioSnapshot;
    cs.masterShare = dragShareSnapshot;
    if (dragMonitor == activeClassicMonitor() || monitors.size() <= 1) ratio = dragRatioSnapshot;
}
// Carrying a tiled window (both edges move) is not a resize of the main column, even when the frame size jitters by a pixel or the scale changes on the way to another monitor.
static bool masterFrameIsCarry(HWND w, const RECT& visible, const RECT& before) {
    if (smartTiling || ribbonTiling || groupTiling || !dragSplit || !dragMonitor) return false;
    if (classicModeFor(dragMonitor) != layout::Mode::Master) return false;
    HWND master = nullptr;
    int count = 0;
    for (auto& cl : clients)
        if (cl.space == current && !cl.floating && !cl.hidden && !cl.overlapping && !IsIconic(cl.w) && IsWindowVisible(cl.w) && monitorFor(cl) == dragMonitor) {
            if (!master) master = cl.w;
            ++count;
        }
    if (count < 2 || !master) return false;
    long slack = MulDiv(16, (int)monitorDpi(dragMonitor), 96);
    return !layout::splitEdgeMoved(visible.left - before.left, visible.right - before.right, w == master, slack);
}
static void finishMasterRatio(bool committed) {
    if (!committed && !smartTiling && !ribbonTiling && !groupTiling && dragMonitor &&
        classicModeFor(dragMonitor) == layout::Mode::Master)
        restoreMasterRatioSnapshot();
    dragRatioSnapshot = -1;
}
// What the live resize puts back before the drop is settled: the layouts keep their own undo steps and measure the drop against the
// layout as it was when the drag began, so the live frames must not leave their changes in the models.
static std::optional<tiletree::Tree> liveTree;
static std::optional<tiletree::Solution> liveLast;
using LiveBoard = std::decay_t<decltype(grouped::stateFor(HMONITOR{}).board)>;
static std::optional<LiveBoard> liveBoard;
static int liveRibbonWidth = -1;
static std::vector<int> liveColumns, liveRows;
static bool liveLayoutDirty = false;
static long long liveKey = 0;
static constexpr double LiveTileIntervalMs = 33.0;
static constexpr double LiveGhostIntervalMs = 16.0;
static double liveTileLastAt = 0;
static bool liveNeighborMotionPending() {
    for (auto& c : clients)
        if (c.space == current && !c.floating && !c.smartFloating && !c.hidden && !IsIconic(c.w) && IsWindowVisible(c.w) &&
            monitorFor(c) == dragMonitor && c.w != dragging && c.motionPending)
            return true;
    return false;
}
static void liveReleaseNeighborGhosts() {
    for (auto& c : clients)
        if (c.w != dragging && c.space == current && !c.floating && !c.smartFloating && !c.hidden && IsWindowVisible(c.w) &&
            !IsIconic(c.w) && monitorFor(c) == dragMonitor && winghost::shown(c.w) && !winghost::settling(c.w))
            winghost::drop(c.w);
    liveNeighborsGhost = false;
}
static void liveResizeApplyLayout(bool finalDrop) {
    if (!liveLayoutDirty && !finalDrop) return;
    double now = tileNowMs();
    if (!finalDrop) {
        if (now - liveTileLastAt < (liveNeighborsGhost ? LiveGhostIntervalMs : LiveTileIntervalMs)) return;
        if (!liveNeighborsGhost && liveNeighborMotionPending()) return;
    }
    liveLayoutDirty = false;
    liveTileLastAt = now;
    liveResizing = true;
    liveUseNeighborGhosts = !finalDrop;
    tileMonitor(dragMonitor, nullptr, nullptr, 0);
    liveUseNeighborGhosts = false;
    liveResizing = false;
}
static void liveResizeBegin(Client& client) {
    liveTree.reset();
    liveLast.reset();
    liveBoard.reset();
    liveRibbonWidth = -1;
    auto& cs = classicStateFor(dragMonitor);
    liveColumns = cs.gridColumns;
    liveRows = cs.gridRows;
    liveResizeSession = true;
    liveLayoutDirty = false;
    liveKey = 0;
    liveTileLastAt = 0;
    liveNeighborsGhost = false;
    for (auto& c : clients)
        if (c.w != client.w && c.space == current && !c.floating && !c.smartFloating && !c.hidden && IsWindowVisible(c.w) &&
            !IsIconic(c.w) && monitorFor(c) == dragMonitor) {
            tileGlide.cancel((uintptr_t)c.w);
            winghost::drop(c.w);
            c.motionPending = false;
            RECT outer{};
            if (GetWindowRect(c.w, &outer) && winghost::attachPlate(c.w, outer, liveNeighborPlate())) liveNeighborsGhost = true;
        }
    if (liveResizeSession) {
        int plates = 0;
        for (auto& ghost : winghost::ghosts())
            if (ghost.plate) ++plates;
        wchar_t line[80];
        swprintf(line, 80, L"live resize plates=%d", plates);
        startupLog(host, line);
    }
    if (groupTiling) liveBoard = grouped::stateFor(dragMonitor).board;
    else if (ribbonTiling) liveRibbonWidth = client.ribbonWidthDip;
    else if (smartTiling) {
        auto& state = smart::stateFor(dragMonitor);
        liveTree = state.tree;
        liveLast = state.last;
    }
}
static std::wstring sharesText(const std::vector<int>& shares) {
    std::wstring text;
    for (int share : shares) text += (text.empty() ? L"" : L",") + std::to_wstring(share);
    return text;
}
static std::vector<int> sharesFrom(const std::wstring& text) {
    std::vector<int> shares;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find(L',', at);
        if (end == std::wstring::npos) end = text.size();
        int value = _wtoi(text.substr(at, end - at).c_str());
        if (value < 80 || value > 1000) return {}; // a damaged value falls back to equal shares
        shares.push_back(value);
        at = end + 1;
    }
    return shares;
}
static void persistShares(const std::vector<int>& cols, const std::vector<int>& rows) {
    if (!writeConfigValue(host.config, L"windows", L"gridColumns", sharesText(cols).c_str()) ||
        !writeConfigValue(host.config, L"windows", L"gridRows", sharesText(rows).c_str()))
        startupLog(host, L"Failed to save grid proportions.");
}
static void liveResizeEnd(HWND held) {
    auto& cs = classicStateFor(dragMonitor);
    auto m = classicModeFor(dragMonitor);
    if (!smartTiling && !ribbonTiling && !groupTiling && (m == layout::Mode::Grid || m == layout::Mode::Columns) &&
        (liveColumns != cs.gridColumns || liveRows != cs.gridRows)) {
        gridColumns = cs.gridColumns;
        gridRows = cs.gridRows;
        persistShares(cs.gridColumns, cs.gridRows); // the drop keeps the user's column widths and row heights across restarts
    }
    if (liveTree && liveLast) {
        auto& state = smart::stateFor(dragMonitor);
        state.tree = *liveTree;
        state.last = *liveLast;
    }
    if (liveBoard) grouped::stateFor(dragMonitor).board = *liveBoard;
    if (liveRibbonWidth >= 0)
        if (auto client = find(held)) client->ribbonWidthDip = liveRibbonWidth;
    liveTree.reset();
    liveLast.reset();
    liveBoard.reset();
    liveRibbonWidth = -1;
    liveResizeSession = false;
    liveLayoutDirty = false;
}
// Grid and columns: the border between two columns (or rows) moves by `delta` pixels; the two neighbours trade the share.
static bool liveShares(const Client& client, bool horizontal, bool trailing, int delta, UINT dpi) {
    std::vector<HWND> order;
    for (auto& c : clients)
        if (c.space == current && !c.floating && !c.smartFloating && !c.hidden && !IsIconic(c.w) && IsWindowVisible(c.w) && monitorFor(c) == dragMonitor) order.push_back(c.w);
    auto self = std::find(order.begin(), order.end(), client.w);
    int count = (int)order.size();
    if (self == order.end() || count < 2) return false;
    int columns = classicModeFor(dragMonitor) == layout::Mode::Columns ? count : (int)std::ceil(std::sqrt((double)count));
    int rows = (count + columns - 1) / columns, index = (int)(self - order.begin());
    int n = horizontal ? columns : rows, at = horizontal ? index % columns : index / columns;
    int first = trailing ? at : at - 1; // the border sits between `first` and `first + 1`
    if (first < 0 || first + 1 >= n) return false; // an outer edge of the screen
    auto area = workArea(dragMonitor, dpi);
    int gapPx = MulDiv(gap, dpi, 96);
    int total = (horizontal ? area.right - area.left : area.bottom - area.top) - 2 * gapPx - gapPx * (n - 1);
    if (total < n * 40) return false;
    auto& base = horizontal ? liveColumns : liveRows;
    std::vector<int> shares = (int)base.size() == n ? base : std::vector<int>();
    if (shares.empty()) {
        shares.assign(n, 1000 / n);
        shares.back() += 1000 - (1000 / n) * n;
    }
    int move = (int)((long long)delta * 1000 / total);
    move = std::clamp(move, -(shares[first] - 80), shares[first + 1] - 80);
    shares[first] += move;
    shares[first + 1] -= move;
    auto& cs = classicStateFor(dragMonitor);
    (horizontal ? cs.gridColumns : cs.gridRows) = shares;
    (horizontal ? gridColumns : gridRows) = shares;
    return true;
}
// Update ratio/tree/shares from the dragged window's visible frame (Windows keeps the held window native; neighbours track the model).
static bool liveResizeUpdateModel(HWND w, const RECT& visible, const RECT& before, Client& client) {
    UINT dpi = monitorDpi(dragMonitor);
    int gapPx = MulDiv(gap, dpi, 96);
    auto leftD = std::abs(visible.left - before.left), rightD = std::abs(visible.right - before.right);
    auto topD = std::abs(visible.top - before.top), bottomD = std::abs(visible.bottom - before.bottom);
    bool wantH = std::max(leftD, rightD) > 2;
    bool wantV = std::max(topD, bottomD) > 2;
    if (!wantH && !wantV) return false;
    bool trailingH = rightD >= leftD;
    bool trailingV = bottomD >= topD;
    int coordH = trailingH ? visible.right : visible.left;
    int coordV = trailingV ? visible.bottom : visible.top;
    if (groupTiling) {
        if (!liveBoard) return false;
        auto& state = grouped::stateFor(dragMonitor);
        state.board = *liveBoard;
        bool ok = false;
        if (wantH && state.board.resize(client.generation, tiletree::Axis::Horizontal, trailingH, coordH)) ok = true;
        if (wantV) {
            int targetV = coordV;
            if (!trailingV && state.board.model().groupFor(client.generation)) targetV -= MulDiv(28, dpi, 96);
            if (state.board.resize(client.generation, tiletree::Axis::Vertical, trailingV, targetV)) ok = true;
        }
        if (!ok) state.board = *liveBoard;
        return ok;
    }
    if (ribbonTiling) {
        if (!wantH) return false;
        client.ribbonWidthDip = std::clamp(MulDiv(visible.right - visible.left, 96, dpi), 1, 8192);
        return true;
    }
    if (smartTiling) {
        if (!liveTree || !liveLast) return false;
        auto proposal = *liveTree;
        bool movedAny = false;
        if (wantH && proposal.resizeBoundary(client.generation, tiletree::Axis::Horizontal, trailingH, coordH, *liveLast, gapPx))
            movedAny = true;
        if (wantV && proposal.resizeBoundary(client.generation, tiletree::Axis::Vertical, trailingV, coordV, *liveLast, gapPx))
            movedAny = true;
        if (!movedAny) return false;
        auto area = workArea(dragMonitor, dpi);
        auto result = proposal.solve({area.left, area.top, area.right - area.left, area.bottom - area.top}, gapPx);
        if (result.status != tiletree::Status::Ready) return false;
        smart::stateFor(dragMonitor).tree = std::move(proposal);
        return true;
    }
    auto dragClassicMode = classicModeFor(dragMonitor);
    if (dragClassicMode == layout::Mode::Master) {
        if (!wantH) return false;
        int raw = liveMasterShareFor(w, visible, visibleDragBefore, dragMonitor);
        if (!raw) return false;
        int wantedShare = std::clamp(raw, 2000, 8000);
        int wantedRatio = std::clamp((wantedShare + 50) / 100, 20, 80);
        auto& cs = classicStateFor(dragMonitor);
        if (wantedShare == cs.masterShare && wantedRatio == cs.ratio) return false;
        cs.masterShare = wantedShare;
        cs.ratio = wantedRatio;
        if (dragMonitor == activeClassicMonitor() || monitors.size() <= 1) ratio = wantedRatio;
        return true;
    }
    if (dragClassicMode == layout::Mode::Grid || dragClassicMode == layout::Mode::Columns) {
        bool ok = false;
        if (wantH) {
            int dH = coordH - (trailingH ? before.right : before.left);
            if (liveShares(client, true, trailingH, dH, dpi)) ok = true;
        }
        if (wantV) {
            int dV = coordV - (trailingV ? before.bottom : before.top);
            if (liveShares(client, false, trailingV, dV, dpi)) ok = true;
        }
        return ok;
    }
    return false;
}
static RECT dragInsets{};
static UINT dragDpi = 96;
// Reads the visible frame and computes fallback from `GetWindowRect` minus the DWM frame insets if DWM has not yet committed a frame (headless desktops / rapid releases).
static RECT visibleFrameFor(HWND w, RECT* outerOut = nullptr) {
    RECT outer{};
    GetWindowRect(w, &outer);
    if (outerOut) *outerOut = outer;
    RECT visible = outer;
    if (FAILED(DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &visible, sizeof(visible))) ||
        (!EqualRect(&outer, &dragBefore) && EqualRect(&visible, &visibleDragBefore))) {
        UINT curDpi = monitorDpi(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST));
        auto scaled = framebounds::scaleInsets({dragInsets.left, dragInsets.top, dragInsets.right, dragInsets.bottom}, dragDpi, curDpi);
        return {outer.left + scaled.left, outer.top + scaled.top,
                outer.right - scaled.right, outer.bottom - scaled.bottom};
    }
    return visible;
}
static void liveResizeTick() {
    if (!dragging || !IsWindow(dragging)) { liveReleaseNeighborGhosts(); resizeTicksStop(); gripHide(); return; }
    RECT visible = visibleFrameFor(dragging);
    const RECT& before = visibleDragBefore;
    if (visible.right - visible.left == before.right - before.left && visible.bottom - visible.top == before.bottom - before.top) {
        if (liveLayoutDirty) liveResizeApplyLayout(false);
        return;
    }
    if (dragWasMaximized) return;
    auto client = find(dragging);
    if (!client) return;
    HMONITOR curMon = MonitorFromWindow(dragging, MONITOR_DEFAULTTONEAREST);
    bool dpiCarry = curMon != dragMonitor && framebounds::isDpiScaledCarry(before, visible, dragDpi, monitorDpi(curMon));
    // A carry is not a resize, even when the frame size changes by a pixel or by the other monitor's scale.
    // The neighbours stay put; a share written by an earlier frame of this drag is put back.
    if (dpiCarry || masterFrameIsCarry(dragging, visible, before)) {
        if (liveResizeSession) {
            restoreMasterRatioSnapshot();
            liveLayoutDirty = true;
            liveResizeApplyLayout(true);
            liveReleaseNeighborGhosts();
            liveResizeEnd(dragging);
        }
        return;
    }
    if (!liveResizeSession) liveResizeBegin(*client);
    auto leftD = std::abs(visible.left - before.left), rightD = std::abs(visible.right - before.right);
    auto topD = std::abs(visible.top - before.top), bottomD = std::abs(visible.bottom - before.bottom);
    bool trailingH = rightD >= leftD, trailingV = bottomD >= topD;
    long long coordH = std::max(leftD, rightD) > 2 ? (trailingH ? visible.right : visible.left) : 0;
    long long coordV = std::max(topD, bottomD) > 2 ? (trailingV ? visible.bottom : visible.top) : 0;
    long long key = ((coordH & 0xFFFFF) << 22) | ((coordV & 0xFFFFF) << 2) | (trailingH ? 2 : 0) | (trailingV ? 1 : 0);
    if (key == liveKey) {
        if (liveLayoutDirty) liveResizeApplyLayout(false);
        return;
    }
    if (!liveResizeUpdateModel(dragging, visible, before, *client)) return;
    liveKey = key;
    liveLayoutDirty = true;
    liveResizeApplyLayout(false);
}
static void dragEvent(DWORD event, HWND w) {
    if (event == EVENT_SYSTEM_MOVESIZESTART) { // why a drag does or does not get a preview: one line per drag in the log
        auto probe = find(w);
        wchar_t line[200];
        swprintf(line, 200, L"drag start: managed=%d floating=%d source=%d smartFloating=%d tiling=%d zoomed=%d", probe != nullptr, probe ? probe->floating : -1,
                 probe ? probe->floatSource : -1, probe ? probe->smartFloating : -1, (int)tiling, (int)IsZoomed(w));
        startupLog(host, line);
    }
    if (auto floater = find(w); floater && tiling && floatMayTile(*floater)) { // the layout is left alone while a floating window is carried
        if (event == EVENT_SYSTEM_MOVESIZESTART) { floatDrag = w; floatZone = 0; }
        else if (event == EVENT_SYSTEM_MOVESIZEEND && floatDrag == w) { floatDrag = nullptr; { POINT cursor{}; GetCursorPos(&cursor); dropFloating(*floater, cursor); } }
        return;
    }
    if (event == EVENT_SYSTEM_MOVESIZEEND && dragging != w) return;
    auto client = find(w);
    if (!client || client->floating || !tiling) {
        if (event == EVENT_SYSTEM_MOVESIZEEND) { dragging = nullptr; dragGeneration = 0; }
        return;
    }
    if (event == EVENT_SYSTEM_MOVESIZEEND && client->generation != dragGeneration) {
        dragging = nullptr;
        dragGeneration = 0;
        return;
    }
    if (event == EVENT_SYSTEM_MOVESIZESTART) {
        dragWasMaximized = IsZoomed(w) || client->nativeMaximized;
        dragOverride = client->monitorOverride;
        dragPreference = client->preferredMonitor;
        client->monitorOverride = nullptr;
        client->preferredMonitor.clear();
        dragging = w;
        dragStartedAt = GetTickCount64();
        dragGeneration = client->generation;
        GetWindowRect(w, &dragBefore);
        visibleDragBefore = dragBefore;
        dragMonitor = MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST);
        dragDpi = monitorDpi(dragMonitor);
        int maxInset = MulDiv(24, dragDpi, 96);
        RECT cand = dragBefore;
        bool hasDwm = SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &cand, sizeof(cand)));
        RECT inset{cand.left - dragBefore.left, cand.top - dragBefore.top,
                   dragBefore.right - cand.right, dragBefore.bottom - cand.bottom};
        bool validInset = hasDwm && inset.left >= 0 && inset.left <= maxInset && inset.top >= 0 && inset.top <= maxInset &&
                          inset.right >= 0 && inset.right <= maxInset && inset.bottom >= 0 && inset.bottom <= maxInset &&
                          cand.right > cand.left && cand.bottom > cand.top;
        dragInsets = validInset ? inset : RECT{0, 0, 0, 0};
        visibleDragBefore = validInset ? cand : dragBefore;
        dragSplit = !client->overlapping;
        rememberMasterRatio();
        if (dragSplit && !dragWasMaximized && (smartTiling || ribbonTiling || groupTiling || classicModeFor(dragMonitor) != layout::Mode::Monocle))
            resizeTicksStart(w);
        return;
    }
    if (event != EVENT_SYSTEM_MOVESIZEEND) return;
    resizeTicksStop();
    gripHide();
    bool wasLive = liveResizeSession;
    if (liveResizeSession) {
        RECT visibleDrop = visibleFrameFor(w);
        if (masterFrameIsCarry(w, visibleDrop, visibleDragBefore)) restoreMasterRatioSnapshot();
        else if (liveResizeUpdateModel(w, visibleDrop, visibleDragBefore, *client)) liveLayoutDirty = true;
        liveResizeApplyLayout(true); // places each neighbour, then takes its plate down
        liveReleaseNeighborGhosts();
    }
    dragging = nullptr; // after the final layout: until then the held window is left where the user put it
    liveResizeEnd(w);
    if (IsZoomed(w)) {
        // Dropping on the native maximize edge is not a master-column resize or a tile swap.
        finishMasterRatio(false);
        dragGeneration = 0;
        refresh();
        return;
    }
    RECT after{};
    // Measure the visible frame, as tileMonitor() lays out visible frames;
    // the outer rect includes invisible DWM resize borders and made the ratio drift.
    RECT visibleAfter = visibleFrameFor(w, &after);
    dragging = nullptr;
    auto mon = MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST);
    bool crossDpiCarry = mon != dragMonitor && framebounds::isDpiScaledCarry(dragBefore, after, dragDpi, monitorDpi(mon));
    bool resized = !dragWasMaximized && !crossDpiCarry &&
                   (after.right - after.left != dragBefore.right - dragBefore.left ||
                    after.bottom - after.top != dragBefore.bottom - dragBefore.top);
    if (EqualRect(&after, &dragBefore)) {
        client->monitorOverride = dragOverride;
        client->preferredMonitor = dragPreference;
        finishMasterRatio(false);
        dragGeneration = 0;
        refresh();
        return;
    }
    bool widthChanged = !dragWasMaximized && !crossDpiCarry && visibleAfter.right - visibleAfter.left != visibleDragBefore.right - visibleDragBefore.left;
    client->minimumChecked = 0;
    if (groupTiling) {
        grouped::finishDrag(*client, visibleDragBefore, visibleAfter, resized, mon);
        dragGeneration = 0; refresh(); return;
    }
    if (ribbonTiling) {
        ribbon::finishDrag(*client, visibleDragBefore, visibleAfter, resized, mon);
        dragGeneration = 0; refresh(); return;
    }
    if (smartTiling) {
        smart::finishDrag(*client, visibleDragBefore, visibleAfter, resized, mon);
        dragGeneration = 0;
        refresh();
        return;
    }
    auto monMode = classicModeFor(mon);
    bool masterRatioCommitted = false;
    if (widthChanged && monMode == layout::Mode::Master && mon == dragMonitor && dragSplit) {
        if (int dropped = liveMasterShareFor(w, visibleAfter, visibleDragBefore, mon)) {
            int clampedShare = std::clamp(dropped, 2000, 8000);
            int clampedRatio = std::clamp((clampedShare + 50) / 100, 20, 80);
            setRatio(clampedRatio, mon); // persists ratio; restore pixel-exact share immediately below
            classicStateFor(mon).masterShare = clampedShare;
            masterRatioCommitted = true;
        }
    } else if (!wasLive && resized && (monMode == layout::Mode::Grid || monMode == layout::Mode::Columns) &&
               mon == dragMonitor && dragSplit) {
        auto& cs = classicStateFor(mon);
        liveColumns = cs.gridColumns;
        liveRows = cs.gridRows;
        if (liveResizeUpdateModel(w, visibleAfter, visibleDragBefore, *client)) {
            gridColumns = cs.gridColumns;
            gridRows = cs.gridRows;
            persistShares(cs.gridColumns, cs.gridRows);
        }
        liveColumns.clear();
        liveRows.clear();
    } else if (!resized) {
        POINT point;
        GetCursorPos(&point);
        HWND target = nullptr;
        for (auto& cl : clients)
            if (cl.w != w && valid(cl) && cl.space == current && !cl.floating && !cl.hidden &&
                !IsIconic(cl.w) && IsWindowVisible(cl.w) && monitorFor(cl) == mon) {
                RECT r;
                GetWindowRect(cl.w, &r);
                if (PtInRect(&r, point)) {
                    target = cl.w;
                    break;
                }
            }
        if (target) {
            auto first = std::find_if(clients.begin(), clients.end(), [&](auto& cl) { return cl.w == w; });
            auto second = std::find_if(clients.begin(), clients.end(), [&](auto& cl) { return cl.w == target; });
            std::iter_swap(first, second);
        }
    }
    finishMasterRatio(masterRatioCommitted);
    dragGeneration = 0;
    refresh();
}
