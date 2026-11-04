#pragma once
// Part of files.cpp: listview scrollbar, marquee selection, custom item painting, and list procedure
// The thumb and the track of the list scrollbar in list client pixels; false when everything fits.
static bool scrollGeometry(RECT& track, RECT& thumb) {
    RECT client{};
    GetClientRect(list, &client);
    int width = (int)(layout.list.right - layout.list.left);
    SCROLLINFO info{sizeof(info), SIF_ALL};
    if (!GetScrollInfo(list, SB_VERT, &info) || info.nPage == 0 || (int)info.nPage > info.nMax - info.nMin) return false;
    track = {width - px(12), px(4), width - px(2), client.bottom - px(4)};
    int span = (int)(track.bottom - track.top), range = info.nMax - info.nMin + 1;
    int length = std::clamp(span * (int)info.nPage / range, std::min(px(36), span), span);
    int travel = span - length, room = std::max(1, range - (int)info.nPage);
    int top = (int)track.top + travel * std::clamp(info.nPos - info.nMin, 0, room) / room;
    thumb = {track.left, top, track.right, top + length};
    return true;
}
static void paintScrollbar(ui::Canvas& canvas) {
    RECT track{}, thumb{};
    if (!scrollGeometry(track, thumb)) return;
    float hot = std::max(hoverAmount(ScrollHot), scrollDrag ? 1.f : 0.f);
    float inset = (1.f - hot) * px(2) + px(1); // a hair-thin bar that thickens when the mouse comes near
    D2D1_RECT_F bar = D2D1::RectF((float)thumb.left + inset, (float)thumb.top, (float)thumb.right - px(1), (float)thumb.bottom);
    if (hot > 0) canvas.fill(D2D1::RectF((float)track.left + inset, (float)track.top, (float)track.right - px(1), (float)track.bottom),
                             (bar.right - bar.left) / 2, canvas.fg(.06f * hot));
    canvas.fill(bar, (bar.right - bar.left) / 2, scrollDrag ? canvas.accent() : canvas.fg(.28f + .3f * hot));
}
// The items that can be on screen, and the box one item is painted (and hit) in.
static void visibleItems(const RECT& client, int& first, int& count) {
    first = ListView_GetTopIndex(list);
    count = ListView_GetCountPerPage(list) + 2;
    if (gridView) {
        POINT origin{};
        ListView_GetOrigin(list, &origin);
        int columns = std::max(1L, client.right / px(146));
        first = columns * std::max(0L, origin.y / px(126) - 1);
        count = columns * (client.bottom / px(126) + 4);
    }
}
static bool itemBox(int index, const RECT& client, RECT& row) {
    if (!ListView_GetItemRect(list, index, &row, LVIR_BOUNDS)) return false;
    if (gridView) {
        RECT iconBox{};
        ListView_GetItemRect(list, index, &iconBox, LVIR_ICON);
        int center = (iconBox.left + iconBox.right) / 2;
        row = {center - px(69), iconBox.top - px(3), center + px(69), iconBox.top + px(115)};
    } else { row.left = 0; row.right = client.right - px(14); }
    return true;
}
// Rubber-band selection: a press on empty space of the list drags a rectangle, the items it touches are selected live.
static bool marquee = false;
static POINT marqueeFrom{}, marqueeTo{};
static std::vector<int> marqueeBase; // Ctrl: the selection before the drag
static RECT marqueeRect() {
    return {std::min(marqueeFrom.x, marqueeTo.x), std::min(marqueeFrom.y, marqueeTo.y), std::max(marqueeFrom.x, marqueeTo.x), std::max(marqueeFrom.y, marqueeTo.y)};
}
static RECT shownArea() {
    RECT client{};
    GetClientRect(list, &client);
    client.right = layout.list.right - layout.list.left;
    return client;
}
static bool itemAt(POINT point) {
    RECT client = shownArea(), row{};
    int first = 0, count = 0;
    visibleItems(client, first, count);
    for (int index = first; index < std::min((int)entries.size(), first + count); ++index)
        if (itemBox(index, client, row) && PtInRect(&row, point)) return true;
    return false;
}
static void marqueeSelect() {
    RECT client = shownArea(), row{}, box = marqueeRect(), hit{};
    box.right++; box.bottom++; // a drag along one line still touches items
    int first = 0, count = 0;
    visibleItems(client, first, count);
    for (int index = first; index < std::min((int)entries.size(), first + count); ++index) {
        if (!itemBox(index, client, row)) continue;
        bool want = IntersectRect(&hit, &row, &box) || std::find(marqueeBase.begin(), marqueeBase.end(), index) != marqueeBase.end();
        if (want != ((ListView_GetItemState(list, index, LVIS_SELECTED) & LVIS_SELECTED) != 0))
            ListView_SetItemState(list, index, want ? LVIS_SELECTED : 0, LVIS_SELECTED);
    }
    InvalidateRect(list, nullptr, FALSE);
}
static D2D1_COLOR_F entryInk(const ui::Canvas& canvas, const files::Entry& entry) {
    auto kind = fileui::kindOf(entry.name, entry.directory());
    return kind == fileui::Kind::Other ? canvas.fg(.8f) : render::color(fileui::tint(style, kind));
}
// a soft tile of the entry's colour behind its icon
static void iconTile(const ui::Canvas& canvas, RECT iconBox, D2D1_COLOR_F ink) {
    float side = (float)px(28), centerX = (iconBox.left + iconBox.right) * .5f, centerY = (iconBox.top + iconBox.bottom) * .5f;
    ink.a = .16f;
    canvas.fill(D2D1::RectF(centerX - side / 2, centerY - side / 2, centerX + side / 2, centerY + side / 2), 7.f, ink);
}
static void paintList() {
    PAINTSTRUCT paintState{};
    BeginPaint(list, &paintState);
    auto context = listTarget.begin(device, list);
    if (context) {
        context->Clear(render::color(style.bg));
        ui::Canvas canvas{context, device.write, style};
        RECT client = shownArea(); // what shows; the strip beyond it holds the hidden native bar
        int first = 0, count = 0;
        visibleItems(client, first, count);
        for (int index = first; index < std::min((int)entries.size(), first + count); ++index) {
            RECT row{};
            if (!itemBox(index, client, row)) continue;
            const auto& entry = entries[index];
            bool selected = (ListView_GetItemState(list, index, LVIS_SELECTED) & LVIS_SELECTED) != 0;
            ui::State state;
            state.hot = index == dropRow ? 1.f : hoverAmount(900 + index);
            auto box = render::rect(row);
            box.top += px(2); box.bottom -= px(2);
            // clarity: a selected list row is a solid accent bar (lit); a selected grid tile keeps a tint and its outline
            bool lit = style.filled(selected) && !gridView;
            if (style.clarity && gridView && selected) state.hot = 1.f;
            ui::row(canvas, box, L"", L"", nullptr, selected && !(style.clarity && gridView), state);
            if (selected && !gridView && !lit) {
                canvas.fill(D2D1::RectF(box.left, box.top + px(5), box.left + px(3), box.bottom - px(5)), 2, canvas.accent());
            }
            if (gridView) {
                RECT iconBox{row.left + px(38), row.top + px(10), row.right - px(38), row.top + px(66)};
                auto iconStyle = style;
                iconStyle.s *= 2;
                ui::Canvas iconCanvas{context, device.write, iconStyle};
                fileui::icon(iconCanvas, device, entry.directory() ? fileui::Icon::Folder : fileui::Icon::File,
                             iconBox, faded(entry, entryInk(canvas, entry)));
                canvas.text(entry.name, {row.left + px(8), row.top + px(70), row.right - px(8), row.top + px(94)},
                            12, DWRITE_FONT_WEIGHT_NORMAL, faded(entry, canvas.fg()), DWRITE_TEXT_ALIGNMENT_CENTER);
                if (selected) canvas.stroke(box, ui::radius::Row, canvas.accent(.8f), 1.5f); // the tile is a ui::row: same corners
                if (!entry.directory()) // a folder needs no caption: the icon says it
                    canvas.text(fileui::size(entry.size),
                            {row.left + px(8), row.top + px(94), row.right - px(8), row.bottom},
                            11, DWRITE_FONT_WEIGHT_NORMAL, canvas.fg(.7f), DWRITE_TEXT_ALIGNMENT_CENTER);
                if ((ListView_GetItemState(list, index, LVIS_FOCUSED) & LVIS_FOCUSED) && GetFocus() == list)
                    canvas.stroke(box, ui::radius::Row, canvas.accent(.45f));
                continue;
            }
            if (!inBin() && index > 0 && !entry.directory() && entries[index - 1].directory()) // where the folders end and the files begin
                canvas.fill(D2D1::RectF((float)px(10), (float)row.top, (float)(row.right - px(10)), (float)row.top + std::max(1.f, (float)px(1))), 0,
                            render::color(fileui::tint(style, fileui::Kind::Document), .55f));
            RECT iconBox{px(10), row.top, px(38), row.bottom};
            if (!lit) iconTile(canvas, iconBox, faded(entry, entryInk(canvas, entry)));
            fileui::icon(canvas, device, entry.directory() ? fileui::Icon::Folder : fileui::Icon::File,
                         iconBox, canvas.ink(faded(entry, entryInk(canvas, entry)), lit));
            if (inBin()) { // name | from | deleted | size
                auto edge = binColumns(client.right);
                auto quiet = canvas.ink(canvas.fg(.65f), lit);
                canvas.text(entry.name, {px(46), row.top, edge[0] - px(12), row.bottom}, 13, DWRITE_FONT_WEIGHT_NORMAL,
                            canvas.ink(faded(entry, canvas.fg()), lit));
                canvas.text(entry.origin, {edge[0], row.top, edge[1] - px(12), row.bottom}, 12, DWRITE_FONT_WEIGHT_NORMAL, quiet);
                canvas.text(fileui::date(entry.deleted), {edge[1], row.top, edge[2], row.bottom}, 12, DWRITE_FONT_WEIGHT_NORMAL, quiet);
                canvas.text(fileui::size(entry.size), {edge[2], row.top, client.right - px(10), row.bottom}, 12,
                            DWRITE_FONT_WEIGHT_NORMAL, quiet, DWRITE_TEXT_ALIGNMENT_TRAILING);
                if ((ListView_GetItemState(list, index, LVIS_FOCUSED) & LVIS_FOCUSED) && GetFocus() == list)
                    canvas.stroke(box, ui::radius::Row, lit ? canvas.onAccent(.6f) : canvas.accent(.45f));
                continue;
            }
            int nameWidth = ListView_GetColumnWidth(list, 0), sizeWidth = ListView_GetColumnWidth(list, 1);
            canvas.text(entry.name, {px(48), row.top, nameWidth - px(12), row.bottom}, 14,
                        DWRITE_FONT_WEIGHT_MEDIUM, canvas.ink(faded(entry, canvas.fg()), lit));
            canvas.text(entry.directory() ? L"—" : fileui::size(entry.size),
                        {nameWidth, row.top, nameWidth + sizeWidth, row.bottom}, 12,
                        DWRITE_FONT_WEIGHT_NORMAL, canvas.ink(canvas.fg(.65f), lit));
            canvas.text(fileui::date(entry.modified),
                        {nameWidth + sizeWidth, row.top, client.right - px(8), row.bottom},
                        12, DWRITE_FONT_WEIGHT_NORMAL, canvas.ink(canvas.fg(.65f), lit));
            if ((ListView_GetItemState(list, index, LVIS_FOCUSED) & LVIS_FOCUSED) && GetFocus() == list)
                canvas.stroke(box, ui::radius::Row, lit ? canvas.onAccent(.6f) : canvas.accent(.45f));
        }
        if (entries.empty() && !directory.empty() && !GetPropW(window, L"NotNow.Files.Loading"))
            canvas.text(tr::get(tabs[activeTab].query.empty() ? tr::FilesEmpty : tr::FilesNoMatches), client,
                        14, DWRITE_FONT_WEIGHT_NORMAL, canvas.fg(.6f), DWRITE_TEXT_ALIGNMENT_CENTER);
        if (marquee) {
            RECT box = marqueeRect();
            auto shape = D2D1::RectF((float)box.left, (float)box.top, (float)box.right + 1, (float)box.bottom + 1);
            canvas.fill(shape, 2, canvas.accent(.18f));
            canvas.stroke(shape, 2, canvas.accent(.7f));
        }
        paintScrollbar(canvas);
        listTarget.end();
    }
    EndPaint(list, &paintState);
}
static LRESULT CALLBACK listProc(HWND control, UINT message, WPARAM first, LPARAM second) {
    if (message == WM_MOUSEWHEEL) {
        POINT point{GET_X_LPARAM(second), GET_Y_LPARAM(second)};
        ScreenToClient(window, &point);
        if (PtInRect(&previewBounds, point)) return SendMessageW(window, message, first, second);
    }
    if (message == WM_PAINT) { paintList(); return 0; }
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_CTLCOLOREDIT) {
        SetTextColor((HDC)first, style.fg); SetBkColor((HDC)first, style.field);
        SetDCBrushColor((HDC)first, style.field);
        return (LRESULT)GetStockObject(DC_BRUSH);
    }
    if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) {
        RECT track{}, thumb{};
        POINT point{GET_X_LPARAM(second), GET_Y_LPARAM(second)};
        if (scrollGeometry(track, thumb) && point.x >= track.left - px(4) && point.x < layout.list.right - layout.list.left) {
            if (PtInRect(&thumb, point)) {
                scrollDrag = true;
                scrollGrab = point.y - (int)thumb.top;
                SetCapture(control);
            } else SendMessageW(control, WM_VSCROLL, point.y < thumb.top ? SB_PAGEUP : SB_PAGEDOWN, 0);
            wake();
            return 0;
        }
    }
    if (message == WM_LBUTTONDOWN && !ListView_GetEditControl(control) && !itemAt({GET_X_LPARAM(second), GET_Y_LPARAM(second)})) {
        marqueeBase.clear();
        if (GetKeyState(VK_CONTROL) < 0)
            for (int at = -1; (at = ListView_GetNextItem(control, at, LVNI_SELECTED)) >= 0;) marqueeBase.push_back(at);
        else ListView_SetItemState(control, -1, 0, LVIS_SELECTED);
        marquee = true;
        marqueeFrom = marqueeTo = {GET_X_LPARAM(second), GET_Y_LPARAM(second)};
        SetFocus(control);
        SetCapture(control);
        InvalidateRect(control, nullptr, FALSE);
        return 0;
    }
    if (marquee && message == WM_MOUSEMOVE) {
        RECT area = shownArea();
        marqueeTo = {std::clamp((int)GET_X_LPARAM(second), 0, (int)area.right), std::clamp((int)GET_Y_LPARAM(second), 0, (int)area.bottom)};
        marqueeSelect();
        return 0;
    }
    if (marquee && (message == WM_LBUTTONUP || message == WM_CAPTURECHANGED)) {
        marquee = false;
        if (message == WM_LBUTTONUP) ReleaseCapture();
        InvalidateRect(control, nullptr, FALSE);
        return 0;
    }
    if (scrollDrag && message == WM_MOUSEMOVE) {
        RECT track{}, thumb{};
        SCROLLINFO info{sizeof(info), SIF_ALL};
        if (scrollGeometry(track, thumb) && GetScrollInfo(control, SB_VERT, &info)) {
            int travel = std::max(1, (int)(track.bottom - track.top) - (int)(thumb.bottom - thumb.top));
            int room = std::max(1, info.nMax - info.nMin + 1 - (int)info.nPage);
            int want = (GET_Y_LPARAM(second) - scrollGrab - (int)track.top) * room / travel;
            SendMessageW(control, WM_VSCROLL, MAKEWPARAM(SB_THUMBTRACK, std::clamp(want, 0, room)), 0);
            InvalidateRect(control, nullptr, FALSE);
        }
        return 0;
    }
    if (scrollDrag && (message == WM_LBUTTONUP || message == WM_CAPTURECHANGED)) {
        scrollDrag = false;
        if (message == WM_LBUTTONUP) ReleaseCapture();
        wake();
        return 0;
    }
    if (message == WM_MOUSEMOVE) {
        RECT track{}, thumb{};
        bool closeBy = scrollGeometry(track, thumb) && GET_X_LPARAM(second) >= track.left - px(4);
        if (closeBy != scrollHot) { scrollHot = closeBy; wake(); }
        tooltip.leave();
        LVHITTESTINFO hit{};
        hit.pt = {GET_X_LPARAM(second), GET_Y_LPARAM(second)};
        int row = ListView_HitTest(control, &hit);
        if (hoveredRow != row) { hoveredRow = row; wake(); }
        TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, control, 0};
        TrackMouseEvent(&tracking);
    }
    if (message == WM_MOUSELEAVE) { hoveredRow = -1; scrollHot = false; wake(); }
    auto result = CallWindowProcW(originalListProc, control, message, first, second);
    if (message == WM_VSCROLL || message == WM_MOUSEWHEEL || message == WM_KEYDOWN ||
        message == LVM_SETITEMSTATE || message == WM_SETFOCUS || message == WM_KILLFOCUS)
        InvalidateRect(control, nullptr, FALSE);
    return result;
}
