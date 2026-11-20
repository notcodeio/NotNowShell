#pragma once
// Part of windows.cpp: floating window at the screen edge, live resize and drag events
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
        auto rects = layout::constrained(layout::Rect{area.left, area.top, area.right - area.left, area.bottom - area.top}, MulDiv(gap, dpi, 96), ratio, activeMode(), minimums);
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
// Master layout: the master share that matches the dragged window's visible frame, taken from the master column's right edge: the
// dragged window is the master (its width) or a stack window whose left edge moved (the room left of it). 0 = not a split resize.
static int liveRatioFor(HWND w, const RECT& visible, HMONITOR mon) {
    if (activeMode() != layout::Mode::Master || smartTiling || ribbonTiling || groupTiling || !dragSplit) return 0;
    HWND master = nullptr;
    int count = 0;
    for (auto& cl : clients)
        if (cl.space == current && !cl.floating && !cl.hidden && !cl.overlapping && !IsIconic(cl.w) && IsWindowVisible(cl.w) && monitorFor(cl) == mon) {
            if (!master) master = cl.w;
            ++count;
        }
    if (count < 2 || !master) return 0;
    UINT dpi = monitorDpi(mon);
    auto area = workArea(mon, dpi);
    int edge = std::clamp(MulDiv(gap, dpi, 96), 0, (int)std::max(0L, std::min(area.right - area.left, area.bottom - area.top) / 8));
    int width = area.right - area.left - 3 * edge;
    if (width <= 0) return 0;
    long masterWidth = w == master ? visible.right - visible.left : visible.left - edge - (area.left + edge);
    return (int)(((long long)masterWidth * 100 + width / 2) / width);
}
// The grip: a small rounded handle with three dots on the border that moves while a tiled window is resized (a layered window of its
// own, drawn here pixel by pixel: this module has no Direct2D). It never takes a click, and goes when the button is let go.
static HWND gripWindow = nullptr;
static void gripHide() {
    if (gripWindow) ShowWindow(gripWindow, SW_HIDE);
}
static void gripShow(POINT center, UINT dpi, bool wide = false) {
    if (!gripWindow) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"NotNow.ResizeGrip";
        RegisterClassW(&wc);
        gripWindow = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT, wc.lpszClassName, L"", WS_POPUP, 0, 0, 1, 1,
                                     nullptr, nullptr, wc.hInstance, nullptr);
        if (!gripWindow) return;
    }
    int shortSide = MulDiv(10, dpi, 96), longSide = MulDiv(56, dpi, 96);
    int w = wide ? longSide : shortSide, h = wide ? shortSide : longSide; // a tall handle on a vertical border, a wide one on a horizontal border
    DWORD color = 0;
    BOOL opaque = FALSE;
    if (FAILED(DwmGetColorizationColor(&color, &opaque))) color = 0xFF3B82F6;
    int red = (color >> 16) & 255, green = (color >> 8) & 255, blue = color & 255;
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
    uint32_t* pixels = nullptr;
    HDC screenDc = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screenDc);
    HBITMAP bitmap = CreateDIBSection(screenDc, &info, DIB_RGB_COLORS, (void**)&pixels, nullptr, 0);
    if (!bitmap || !pixels) {
        if (bitmap) DeleteObject(bitmap);
        DeleteDC(dc);
        ReleaseDC(nullptr, screenDc);
        return;
    }
    auto old = SelectObject(dc, bitmap);
    float radius = shortSide / 2.f, dot = std::max(1.2f, 1.7f * dpi / 96.f);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            // coverage of the rounded pill (capsule) with a one pixel soft edge
            float px = (wide ? y : x) + .5f, py = (wide ? x : y) + .5f; // the capsule is drawn upright; a wide handle is the same picture turned
            float cy = std::clamp(py, radius, longSide - radius);
            float distance = std::sqrt((px - radius) * (px - radius) + (py - cy) * (py - cy)) - radius;
            float cover = std::clamp(.5f - distance, 0.f, 1.f);
            float alpha = .92f * cover, r = (float)red, g = (float)green, b = (float)blue;
            for (int k = -1; k <= 1; ++k) { // three light dots down the middle
                float dy = py - (longSide / 2.f + k * 7.f * dpi / 96.f), d = std::sqrt((px - radius) * (px - radius) + dy * dy) - dot;
                float on = std::clamp(.5f - d, 0.f, 1.f) * cover;
                r += (255.f - r) * on;
                g += (255.f - g) * on;
                b += (255.f - b) * on;
            }
            pixels[y * w + x] = ((uint32_t)std::lround(alpha * 255) << 24) | ((uint32_t)std::lround(r * alpha) << 16) | ((uint32_t)std::lround(g * alpha) << 8) | (uint32_t)std::lround(b * alpha);
        }
    POINT at{center.x - w / 2, center.y - h / 2}, from{0, 0};
    SIZE size{w, h};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(gripWindow, screenDc, &at, &size, dc, &from, 0, &blend, ULW_ALPHA);
    SetWindowPos(gripWindow, HWND_TOPMOST, at.x, at.y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    ReleaseDC(nullptr, screenDc);
}
// What the live resize puts back before the drop is settled: the layouts keep their own undo steps and measure the drop against the
// layout as it was when the drag began, so the live frames must not leave their changes in the models.
static std::optional<tiletree::Tree> liveTree;
static std::optional<tiletree::Solution> liveLast;
using LiveBoard = std::decay_t<decltype(grouped::stateFor(HMONITOR{}).board)>;
static std::optional<LiveBoard> liveBoard;
static int liveRibbonWidth = -1;
static std::vector<int> liveColumns, liveRows;
static long long liveKey = 0;
static void liveResizeBegin(Client& client) {
    liveTree.reset();
    liveLast.reset();
    liveBoard.reset();
    liveRibbonWidth = -1;
    liveColumns = gridColumns;
    liveRows = gridRows;
    liveKey = 0;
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
static void persistShares() {
    if (!writeConfigValue(host.config, L"windows", L"gridColumns", sharesText(gridColumns).c_str()) ||
        !writeConfigValue(host.config, L"windows", L"gridRows", sharesText(gridRows).c_str()))
        startupLog(host, L"Failed to save grid proportions.");
}
static void liveResizeEnd(HWND held) {
    if (!smartTiling && !ribbonTiling && !groupTiling && (activeMode() == layout::Mode::Grid || activeMode() == layout::Mode::Columns) &&
        (liveColumns != gridColumns || liveRows != gridRows))
        persistShares(); // the drop keeps the user's column widths and row heights across restarts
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
}
// Grid and columns: the border between two columns (or rows) moves by `delta` pixels; the two neighbours trade the share.
static bool liveShares(const Client& client, bool horizontal, bool trailing, int delta, UINT dpi) {
    std::vector<HWND> order;
    for (auto& c : clients)
        if (c.space == current && !c.floating && !c.smartFloating && !c.hidden && !IsIconic(c.w) && IsWindowVisible(c.w) && monitorFor(c) == dragMonitor) order.push_back(c.w);
    auto self = std::find(order.begin(), order.end(), client.w);
    int count = (int)order.size();
    if (self == order.end() || count < 2) return false;
    int columns = activeMode() == layout::Mode::Columns ? count : (int)std::ceil(std::sqrt((double)count));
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
    (horizontal ? gridColumns : gridRows) = shares;
    return true;
}
// One frame of the live resize: the neighbours follow the dragged border while the button is down (every tiling layout).
static void liveResizeTick() {
    if (!dragging || !IsWindow(dragging)) { resizeTicksStop(); gripHide(); return; }
    RECT visible{};
    if (FAILED(DwmGetWindowAttribute(dragging, DWMWA_EXTENDED_FRAME_BOUNDS, &visible, sizeof(visible)))) GetWindowRect(dragging, &visible);
    const RECT& before = visibleDragBefore;
    bool sizeChanged = visible.right - visible.left != before.right - before.left || visible.bottom - visible.top != before.bottom - before.top;
    if (!sizeChanged || dragWasMaximized) return; // a plain move: the drop decides
    auto client = find(dragging);
    if (!client) return;
    UINT dpi = monitorDpi(dragMonitor);
    int gapPx = MulDiv(gap, dpi, 96);
    auto leftD = std::abs(visible.left - before.left), rightD = std::abs(visible.right - before.right);
    auto topD = std::abs(visible.top - before.top), bottomD = std::abs(visible.bottom - before.bottom);
    bool horizontal = std::max(leftD, rightD) >= std::max(topD, bottomD);
    bool trailing = horizontal ? rightD >= leftD : bottomD >= topD;
    int coordinate = horizontal ? (trailing ? visible.right : visible.left) : (trailing ? visible.bottom : visible.top);
    long long key = ((long long)coordinate << 2) | (horizontal ? 2 : 0) | (trailing ? 1 : 0);
    if (key == liveKey) return; // the border has not moved since the last frame
    bool changed = false;
    if (groupTiling) {
        if (!liveBoard) return;
        auto& state = grouped::stateFor(dragMonitor);
        state.board = *liveBoard;
        int target = coordinate;
        if (!horizontal && !trailing && state.board.model().groupFor(client->generation)) target -= MulDiv(28, dpi, 96);
        changed = state.board.resize(client->generation, horizontal ? tiletree::Axis::Horizontal : tiletree::Axis::Vertical, trailing, target);
        if (!changed) state.board = *liveBoard;
    } else if (ribbonTiling) {
        if (!horizontal) return;
        client->ribbonWidthDip = std::clamp(MulDiv(visible.right - visible.left, 96, dpi), 1, 8192);
        changed = true;
    } else if (smartTiling) {
        if (!liveTree || !liveLast) return;
        auto proposal = *liveTree;
        if (!proposal.resizeBoundary(client->generation, horizontal ? tiletree::Axis::Horizontal : tiletree::Axis::Vertical, trailing, coordinate, *liveLast, gapPx)) return;
        auto area = workArea(dragMonitor, dpi);
        auto result = proposal.solve({area.left, area.top, area.right - area.left, area.bottom - area.top}, gapPx);
        if (result.status != tiletree::Status::Ready) return;
        smart::stateFor(dragMonitor).tree = std::move(proposal);
        changed = true;
    } else if (activeMode() == layout::Mode::Master) {
        if (!horizontal) return;
        int raw = liveRatioFor(dragging, visible, dragMonitor);
        if (!raw) return; // not a split resize
        int wanted = std::clamp(raw, 20, 80);
        if (wanted != ratio) {
            ratio = wanted; // in memory only; the drop saves it (setRatio)
            changed = true;
        }
    } else if (activeMode() == layout::Mode::Grid || activeMode() == layout::Mode::Columns) {
        int delta = coordinate - (horizontal ? (trailing ? before.right : before.left) : (trailing ? before.bottom : before.top));
        changed = liveShares(*client, horizontal, trailing, delta, dpi);
    }
    liveKey = key;
    if (!changed) return;
    gripShow(horizontal ? POINT{trailing ? visible.right + gapPx / 2 : visible.left - gapPx / 2, (visible.top + visible.bottom) / 2}
                        : POINT{(visible.left + visible.right) / 2, trailing ? visible.bottom + gapPx / 2 : visible.top - gapPx / 2},
             dpi, !horizontal);
    liveResizing = true;
    tileMonitor(dragMonitor, nullptr, nullptr, 0);
    liveResizing = false;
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
    if (event == EVENT_SYSTEM_MOVESIZEEND) dragging = nullptr;
    auto client = find(w);
    if (!client || client->floating || !tiling) {
        if (event == EVENT_SYSTEM_MOVESIZEEND) dragGeneration = 0;
        return;
    }
    if (event == EVENT_SYSTEM_MOVESIZEEND && client->generation != dragGeneration) { dragGeneration = 0; return; }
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
        DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &visibleDragBefore, sizeof(visibleDragBefore));
        dragMonitor = MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST);
        dragSplit = !client->overlapping;
        if (dragSplit && !dragWasMaximized && (smartTiling || ribbonTiling || groupTiling || activeMode() != layout::Mode::Monocle)) {
            liveResizeBegin(*client); // live resize: the neighbours follow the border (liveResizeTick)
            resizeTicksStart(w);
        }
        return;
    }
    if (event != EVENT_SYSTEM_MOVESIZEEND) return;
    resizeTicksStop();
    gripHide();
    liveResizeEnd(w);
    if (IsZoomed(w)) {
        // Dropping on the native maximize edge is not a master-column resize or a tile swap.
        dragGeneration = 0;
        refresh();
        return;
    }
    RECT after;
    GetWindowRect(w, &after);
    // Measure the visible frame, as tileMonitor() lays out visible frames;
    // the outer rect includes invisible DWM resize borders and made the ratio drift.
    RECT visibleAfter = after;
    DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &visibleAfter, sizeof(visibleAfter));
    dragging = nullptr;
    bool resized = !dragWasMaximized && (after.right - after.left != dragBefore.right - dragBefore.left ||
                   after.bottom - after.top != dragBefore.bottom - dragBefore.top);
    if (EqualRect(&after, &dragBefore)) {
        client->monitorOverride = dragOverride;
        client->preferredMonitor = dragPreference;
        dragGeneration = 0;
        refresh();
        return;
    }
    auto mon = MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST);
    bool widthChanged = !dragWasMaximized && visibleAfter.right - visibleAfter.left != visibleDragBefore.right - visibleDragBefore.left;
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
    if (widthChanged && activeMode() == layout::Mode::Master && mon == dragMonitor && dragSplit) {
        if (int dropped = liveRatioFor(w, visibleAfter, mon)) setRatio(dropped); // the live frames already laid it out; this saves it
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
    dragGeneration = 0;
    refresh();
}