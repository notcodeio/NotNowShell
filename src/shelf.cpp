#include <winsock2.h>
#include "common.hpp"
#include "strings.hpp"
#include "ui_kit.hpp"
#include "ui_icons.hpp"
#include "vsync.hpp"
#include "crash_handler.hpp"
#include "shelf_model.hpp"
#include "phone_client.hpp"
#include "panel_layout.hpp"
#include "panel_autohide.hpp"
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
// File shelf (NotNowShelf.exe). The tray module starts it while `[shelf] enabled=1` and closes it with the core.
//  * While the left button is held and the pointer moves (any drag), a thin, almost invisible strip appears on the right
//    edge of the screen (the left one when the panel is on the right). A drag that reaches it slides the card out.
//  * Files dropped on the card stay on the shelf (as references: nothing is copied or moved). The panel shows an icon (always,
//    while the shelf is on) with their number (window property `NotNow.Shelf.Count`); a click on it opens the card (WM_APP+1,
//    x/y anchor). Files can also be dropped on that icon: the core is the drop target there and hands the paths over in a file
//    `<ini>.shelfdrop.<n>` (one path per line, UTF-16) and WM_APP+3; a drag hovering over the icon keeps the card open (WM_APP+2).
//  * A row, or the "drag all" handle in the header, is dragged out into any program; files delivered leave the shelf.
// While no button is held and the card is closed the mouse is looked at 5 times a second (60 ms during a press or while the card is up);
// nothing shows over a fullscreen game. The card opened from the panel icon takes the keyboard: Up/Down, Enter (show in Explorer),
// Delete (remove), Esc (close).
static std::wstring configPath;
static HWND card = nullptr, strip = nullptr;
static DWORD parentPid = 0;
static std::vector<std::wstring> items;
static ui::Style style;
static render::Device device;
static render::HwndTarget target;
static vsync::Pump frames;
static int dpi = 96;
static bool leftEdge = false;
static bool shown = false, closing = false, dropHover = false, draggingOut = false;
static double openedAt = 0, closingAt = 0, lastTick = 0, leftAt = 0;
static POINT downAt{};
static bool buttonWasDown = false, dragSeen = false;
static int hoverRow = -1, hoverPart = -1; // part: -1 nothing, 0 row, 1 remove, 2 clear, 3 drag all, 4 to the phone
static int pressRow = -1, pressPart = -1;
static int focusRow = -1;      // keyboard selection (card opened from the panel icon)
static UINT pollEvery = 200;   // ms of the poll timer now: 200 idle, 60 while a button is down or the card is up
static std::vector<float> hot;
static float clearHot = 0, allHot = 0, phoneHot = 0;
static bool dropDone = false; // files came in: the card goes once the pointer leaves it
static bool byDrag = false;   // opened by a drag at the edge (goes by itself) or from the panel icon (stays until a click elsewhere)
enum : UINT_PTR { PollTimer = 1, AnimTimer = 2 };
constexpr int CardW = 320, HeaderH = 56, RowDip = 46, FooterH = 42, MaxRows = 7, EmptyH = 110;
static int px(int n) { return MulDiv(n, dpi, 96); }
static double nowMs() { return vsync::nowMs(); }
static bool safeTab = false;  // the Safe tab shows (shelf_safe.hpp), not the files
static bool modalUp = false;  // a file dialog of the Safe is open: the card must not close under it
static float tabPillX = -1, tabHot[2]{}, cardH = 0.f;
constexpr UINT_PTR SafeTimer = 3;
#include "shelf_safe.hpp"
static int listHeight() { return items.empty() ? px(EmptyH) : px(RowDip) * std::min<int>((int)items.size(), MaxRows); }
static int cardHeight() { return px(HeaderH) + (safeTab ? shelfsafe::bodyHeight() : listHeight() + (items.empty() ? 0 : px(FooterH))); } // an empty shelf has no footer
static void publishCount() { SetPropW(card, L"NotNow.Shelf.Count", (HANDLE)(INT_PTR)items.size()); }
static void wake() {
    if (!frames.running()) frames.start(card, WM_TIMER, AnimTimer);
    frames.enable(true);
}
static bool fullscreenInFront() {
    QUERY_USER_NOTIFICATION_STATE state{};
    return SUCCEEDED(SHQueryUserNotificationState(&state)) && (state == QUNS_RUNNING_D3D_FULL_SCREEN || state == QUNS_BUSY || state == QUNS_PRESENTATION_MODE);
}
static void dropMissing() {
    items.erase(std::remove_if(items.begin(), items.end(), [](const std::wstring& p) { return GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES; }), items.end());
    publishCount();
}
// ---- Placement --------------------------------------------------------------------------------------------------------
// The part of the monitor the card may stand in: the monitor without the panel's band (its thickness and side come from the
// config). The work area is not used: it can lag behind the bar, and then the card stood under the bar.
static RECT freeArea(HMONITOR monitor) {
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(monitor, &mi);
    auto cfg = configPath.c_str();
    if (autohide::parse(ini(cfg, L"appearance", L"panelAutoHide", L"off")) == autohide::Mode::Always) return mi.rcMonitor; // no band kept
    int bar = std::clamp((int)GetPrivateProfileIntW(L"appearance", L"panelHeight", 42, cfg), 28, 90);
    int margin = std::clamp((int)GetPrivateProfileIntW(L"appearance", L"panelMargin", 8, cfg), 0, 24);
    auto edge = panel::parseEdge(ini(cfg, L"appearance", L"panelPosition", L"top"));
    return panel::without(mi.rcMonitor, MulDiv(bar + 2 * margin, dpi, 96), edge);
}
static POINT anchorAt{};     // where the card was opened from (the panel icon), kept so it can stay next to it when it changes size
static bool anchorOn = false; // opened from the panel icon (not by a drag at the edge)
static RECT placeAt(POINT at, bool anchored, int overrideH = -1) {
    RECT area = freeArea(MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST));
    int w = px(CardW), h = overrideH > 0 ? overrideH : cardHeight(), margin = px(12), gap = px(8);
    if (!anchored) return shelf::card(area, leftEdge, at.y, w, h, margin);
    // from the panel icon: just beside the panel's band, on its side (top, bottom, left or right)
    auto edge = panel::parseEdge(ini(configPath.c_str(), L"appearance", L"panelPosition", L"top"));
    int x = std::clamp((int)at.x - w / 2, (int)area.left + margin, std::max((int)area.left + margin, (int)area.right - w - margin));
    int y = edge == panel::Edge::Bottom ? (int)area.bottom - h - gap : (int)area.top + gap;
    int sideY = std::clamp((int)at.y - h / 2, (int)area.top + gap, std::max((int)area.top + gap, (int)area.bottom - h - gap));
    if (edge == panel::Edge::Left) x = (int)area.left + gap, y = sideY;
    if (edge == panel::Edge::Right) x = (int)area.right - w - gap, y = sideY;
    return {x, y, x + w, y + h};
}
static RECT restRect{};
static float visibility() { return ui::popupVisible(openedAt, closingAt, closing, nowMs()); }
static void applyFrame() {
    float v = std::clamp(visibility(), 0.f, 1.f);
    int h = cardH > 0.f ? (int)lroundf(cardH) : cardHeight();
    if (anchorOn) {
        restRect = placeAt(anchorAt, true, h);
    } else {
        RECT r = restRect;
        r.bottom = r.top + h;
        RECT area = freeArea(MonitorFromRect(&restRect, MONITOR_DEFAULTTONEAREST));
        if (r.bottom > area.bottom - px(8)) OffsetRect(&r, 0, area.bottom - px(8) - r.bottom);
        restRect = r;
    }
    int slide = (int)lroundf((1.f - ui::ease(v)) * px(24)) * (leftEdge ? -1 : 1);
    SetWindowPos(card, HWND_TOPMOST, restRect.left + slide, restRect.top, restRect.right - restRect.left, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetLayeredWindowAttributes(card, 0, (BYTE)lroundf(v * 255.f), LWA_ALPHA);
}
// `focus`: the card opened by a click takes the keyboard; the one opened while a file is dragged over the panel icon does not (it goes by itself afterwards).
static void open(POINT at, bool anchored, bool focus = true) {
    dpi = GetDpiForWindow(card);
    style.init(configPath.c_str(), dpi);
    tr::setLanguage(ini(configPath.c_str(), L"ui", L"language", L"auto"));
    dropMissing();
    cardH = (float)cardHeight();
    restRect = placeAt(at, anchored, (int)lroundf(cardH));
    anchorAt = at;
    anchorOn = anchored;
    if (!shown || closing) {
        openedAt = ui::reducedMotion() ? nowMs() - 1000 : nowMs();
        closing = false;
    }
    shown = true;
    byDrag = !anchored || !focus;
    focusRow = -1;
    if (anchored && focus) // from the panel icon: the card may take the keyboard (a card opened by a drag never takes the focus from the program)
        SetWindowLongPtrW(card, GWL_EXSTYLE, GetWindowLongPtrW(card, GWL_EXSTYLE) & ~(LONG_PTR)WS_EX_NOACTIVATE);
    else
        SetWindowLongPtrW(card, GWL_EXSTYLE, GetWindowLongPtrW(card, GWL_EXSTYLE) | WS_EX_NOACTIVATE);
    dropDone = false;
    leftAt = 0;
    hot.assign(items.size(), 0.f);
    applyFrame();
    if (anchored && focus) SetForegroundWindow(card);
    InvalidateRect(card, nullptr, FALSE);
    wake();
}
static void startClose() {
    if (!shown || closing) return;
    closing = true;
    closingAt = ui::reducedMotion() ? nowMs() - 1000 : nowMs();
    wake();
}
static void relayout() {
    hot.resize(items.size(), 0.f);
    publishCount();
    if (shown) {
        if (anchorOn) {
            restRect = placeAt(anchorAt, true); // the height changed: from the bottom panel it grows upwards, not into the bar
        } else {
            RECT r = restRect;
            r.bottom = r.top + cardHeight();
            RECT area = freeArea(MonitorFromRect(&restRect, MONITOR_DEFAULTTONEAREST));
            if (r.bottom > area.bottom - px(8)) OffsetRect(&r, 0, area.bottom - px(8) - r.bottom);
            restRect = r;
        }
        applyFrame();
    }
    InvalidateRect(card, nullptr, FALSE);
    wake();
}
// The tabs of the header: the files, or the Safe. The Safe needs the keyboard, and stays until the user leaves it (a card that a drag opened goes by itself).
static void selectTab(bool toSafe) {
    if (safeTab == toSafe) return;
    safeTab = toSafe;
    if (toSafe) {
        byDrag = false;
        SetWindowLongPtrW(card, GWL_EXSTYLE, GetWindowLongPtrW(card, GWL_EXSTYLE) & ~(LONG_PTR)WS_EX_NOACTIVATE);
        SetForegroundWindow(card);
        shelfsafe::enter();
    }
    hoverRow = hoverPart = -1;
    relayout();
}
static RECT tabRect(int i) { return {px(12) + i * px(92), px(10), px(12) + i * px(92) + px(88), px(36)}; }
// ---- Hit testing ------------------------------------------------------------------------------------------------------
static RECT rowRect(int k) { return {px(8), px(HeaderH) + k * px(RowDip), px(CardW) - px(8), px(HeaderH) + (k + 1) * px(RowDip)}; }
static RECT removeRect(int k) {
    auto r = rowRect(k);
    int cy = (r.top + r.bottom) / 2;
    return {r.right - px(36), cy - px(14), r.right - px(8), cy + px(14)};
}
static RECT clearRect() {
    int top = px(HeaderH) + listHeight();
    return {px(CardW) - px(120), top, px(CardW) - px(10), top + px(FooterH)};
}
static RECT phoneRect() { // the footer, left: the shelf as a QR code for a phone (no app on it)
    int top = px(HeaderH) + listHeight();
    return {px(8), top, px(150), top + px(FooterH)};
}
static RECT allRect() { return {px(CardW) - px(134), px(12), px(CardW) - px(12), px(44)}; }
static bool inside(const RECT& r, POINT p) { return PtInRect(&r, p) != FALSE; }
static void hitTest(int x, int y, int& row, int& part) {
    row = -1;
    part = -1;
    POINT p{x, y};
    if (inside(tabRect(0), p)) {
        part = 10;
        return;
    }
    if (inside(tabRect(1), p)) {
        part = 11;
        return;
    }
    if (safeTab) return; // the rest of the card belongs to the Safe (shelfsafe::hitAt)
    if (!items.empty() && inside(clearRect(), p)) {
        part = 2;
        return;
    }
    if (!items.empty() && inside(allRect(), p)) {
        part = 3;
        return;
    }
    if (!items.empty() && inside(phoneRect(), p)) {
        part = 4;
        return;
    }
    for (int k = 0; k < (int)items.size() && k < MaxRows; ++k)
        if (inside(rowRect(k), p)) {
            row = k;
            part = inside(removeRect(k), p) ? 1 : 0;
            return;
        }
}
// ---- Drawing ----------------------------------------------------------------------------------------------------------
static void glyph(const ui::Canvas& c, wchar_t code, float cx, float cy, float size, D2D1_COLOR_F ink) {
    const wchar_t* face = ui::icons::family(c.write);
    if (!face) return;
    float half = size * 1.3f;
    RECT box{(LONG)lroundf(cx - half), (LONG)lroundf(cy - half), (LONG)lroundf(cx + half), (LONG)lroundf(cy + half)};
    render::text(c.rt, c.write, std::wstring(1, code), box, face, size, DWRITE_FONT_WEIGHT_NORMAL, ink, DWRITE_TEXT_ALIGNMENT_CENTER);
}
static wchar_t kindGlyph(int kind) {
    static const wchar_t glyphs[] = {0xE8A5, 0xE8B7, 0xEB9F, 0xE8B2, 0xF012, 0xE8A5};
    return glyphs[std::clamp(kind, 0, 5)];
}
static void draw() {
    auto rt = target.begin(device, card);
    if (!rt) return;
    RECT r;
    GetClientRect(card, &r);
    ui::Canvas c{rt, device.write, style};
    float s = style.s;
    rt->Clear(render::color(style.bg));
    ui::card(c, render::rect(r));
    if (dropHover) { // a drag over the card: an accent frame says "let go here"
        ID2D1SolidColorBrush* frame = nullptr;
        rt->CreateSolidColorBrush(c.accent(), &frame);
        if (frame)
            rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(2 * s, 2 * s, r.right - 2 * s, r.bottom - 2 * s), ui::radius::Base * s, ui::radius::Base * s), frame,
                                     2 * s);
        render::release(frame);
    }
    { // the tabs: the pill slides to the one that is on
        if (tabPillX < 0) tabPillX = (float)tabRect(safeTab ? 1 : 0).left;
        auto pill = D2D1::RectF(tabPillX, (float)tabRect(0).top, tabPillX + px(88), (float)tabRect(0).bottom);
        c.fill(pill, ui::radius::Base, c.fg(.14f));
        for (int i = 0; i < 2; ++i) {
            bool on = (i == 1) == safeTab;
            if (!on && tabHot[i] > .01f) c.fill(D2D1::RectF((float)tabRect(i).left, (float)tabRect(i).top, (float)tabRect(i).right, (float)tabRect(i).bottom), ui::radius::Base, c.fg(ui::alpha::Hover * tabHot[i]));
            if (pressPart == 10 + i) ui::pressShade(c, ui::pressedBox(D2D1::RectF((float)tabRect(i).left, (float)tabRect(i).top, (float)tabRect(i).right, (float)tabRect(i).bottom), 1.f, s), ui::radius::Base, 1.f);
            c.text(i == 0 ? tr::pick(L"Files", L"Файлы") : tr::pick(L"Safe", L"Сейф"), tabRect(i), ui::font::Paragraph, DWRITE_FONT_WEIGHT_MEDIUM, c.fg(on ? .95f : .6f + .25f * tabHot[i]),
                   DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    }
    RECT sub{px(18), px(38), r.right - px(140), px(54)};
    c.text(safeTab ? shelfsafe::subtitle() : items.empty() ? std::wstring(tr::pick(L"Drop files here", L"Бросьте сюда файлы")) : shelf::countText(items.size(), tr::russian()), sub,
           ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
    if (!safeTab && !items.empty()) { // the "drag all" handle
        auto box = allRect();
        bool allDown = pressPart == 3;
        auto f = ui::pressedBox(D2D1::RectF((float)box.left, (float)box.top, (float)box.right, (float)box.bottom), allDown ? 1.f : 0.f, s);
        c.fill(f, ui::radius::Base, c.fg(.06f + ui::alpha::Hover * allHot));
        if (allDown) ui::pressShade(c, f, ui::radius::Base, 1.f);
        glyph(c, 0xE759, f.left + px(16), (f.top + f.bottom) / 2, 13 * s, c.fg(.8f));
        RECT label{(LONG)f.left + px(28), (LONG)f.top, (LONG)f.right - px(6), (LONG)f.bottom};
        c.text(tr::pick(L"Drag all", L"Тащить все"), label, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM, c.fg(.85f), DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    ui::divider(c, 0, (float)r.right, (float)px(HeaderH) - 1);
    if (safeTab) {
        shelfsafe::draw(c, r, px(HeaderH));
        target.end();
        return;
    }
    if (items.empty()) {
        float cx = r.right / 2.f, top = (float)px(HeaderH);
        glyph(c, 0xE896, cx, top + px(36), 22 * s, dropHover ? c.accent() : c.fg(.45f));
        RECT hint{px(16), (LONG)top + px(60), r.right - px(16), (LONG)top + px(78)};
        RECT hint2{px(16), (LONG)top + px(78), r.right - px(16), (LONG)top + px(96)};
        c.text(tr::pick(L"Drop files here, then drag them out", L"Перетащите сюда файлы — потом их"), hint, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.6f),
               DWRITE_TEXT_ALIGNMENT_CENTER);
        c.text(tr::pick(L"into any program", L"можно вытащить в любую программу"), hint2, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.6f),
               DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    for (int k = 0; k < (int)items.size() && k < MaxRows; ++k) {
        auto row = rowRect(k);
        float amount = k < (int)hot.size() ? hot[k] : 0.f;
        auto box = D2D1::RectF((float)row.left, (float)row.top + 2, (float)row.right, (float)row.bottom - 2);
        bool rowDown = pressPart == 0 && pressRow == k;
        if (amount > .01f || focusRow == k) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Hover * std::max(amount, focusRow == k ? 1.f : 0.f)));
        if (focusRow == k) c.stroke(box, ui::radius::Base, c.accent(.7f));
        if (rowDown) ui::pressShade(c, box, ui::radius::Base, 1.f);
        auto& path = items[k];
        DWORD attr = GetFileAttributesW(path.c_str());
        int kind = shelf::kindOf(path, attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY));
        float cy = (box.top + box.bottom) / 2, tx = box.left + px(8);
        auto tile = D2D1::RectF(tx, cy - px(15), tx + px(30), cy + px(15));
        c.fill(tile, ui::radius::Base, c.accent(.16f));
        glyph(c, kindGlyph(kind), tx + px(15), cy, 15 * s, c.accent());
        float right = box.right - px(amount > .3f ? 44 : 10);
        RECT name{(LONG)(tx + px(40)), (LONG)box.top + px(4), (LONG)right, (LONG)cy + px(2)};
        RECT where{(LONG)(tx + px(40)), (LONG)cy, (LONG)right, (LONG)box.bottom - px(4)};
        c.text(shelf::nameOf(path), name, ui::font::Paragraph, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.95f));
        c.text(shelf::folderOf(path), where, ui::font::Label, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f));
        if (amount > .3f) {
            auto x = removeRect(k);
            bool xDown = pressPart == 1 && pressRow == k;
            auto xb = ui::pressedBox(D2D1::RectF((float)x.left, (float)x.top, (float)x.right, (float)x.bottom), xDown ? 1.f : 0.f, s);
            if (hoverRow == k && hoverPart == 1) c.fill(xb, ui::radius::Base, c.fg(ui::alpha::Hover));
            if (xDown) ui::pressShade(c, xb, ui::radius::Base, 1.f);
            glyph(c, 0xE711, (xb.left + xb.right) / 2, (xb.top + xb.bottom) / 2, 12 * s, c.fg(.75f * amount));
        }
    }
    float footerTop = (float)(px(HeaderH) + listHeight());
    if (!items.empty()) ui::divider(c, 0, (float)r.right, footerTop);
    RECT more{px(156), (LONG)footerTop, r.right - px(110), (LONG)footerTop + px(FooterH)};
    if ((int)items.size() > MaxRows)
        c.text(L"+" + std::to_wstring(items.size() - MaxRows) + tr::pick(L" more", L" ещё"), more, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f));
    if (!items.empty()) { // "To the phone": the files as a QR code the phone's camera reads (a page on the home network, no app)
        auto pr = phoneRect();
        auto pb = ui::pressedBox(D2D1::RectF((float)pr.left, (float)pr.top + px(8), (float)pr.right, (float)pr.bottom - px(8)), pressPart == 4 ? 1.f : 0.f, s);
        if (phoneHot > .01f) c.fill(pb, ui::radius::Base, c.fg(ui::alpha::Hover * phoneHot));
        if (pressPart == 4) ui::pressShade(c, pb, ui::radius::Base, 1.f);
        glyph(c, 0xE8EA, pb.left + px(16), (pb.top + pb.bottom) / 2, 13 * s, c.accent(.85f + .15f * phoneHot));
        RECT phoneText{(LONG)pb.left + px(30), (LONG)pb.top, (LONG)pb.right - px(4), (LONG)pb.bottom};
        c.text(tr::pick(L"To the phone", L"На телефон"), phoneText, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM, c.accent(.85f + .15f * phoneHot));
    }
    auto cr = clearRect();
    if (!items.empty() && clearHot > .01f) {
        float w = ui::measure(c.write, tr::pick(L"Clear", L"Очистить"), style.face, ui::font::Caption * s), mid = (cr.top + cr.bottom) / 2.f;
        c.fill(D2D1::RectF(cr.right - w - px(10), mid - px(13), (float)cr.right + px(4), mid + px(13)), ui::radius::Base, c.fg(ui::alpha::Hover * clearHot));
    }
    if (!items.empty() && pressPart == 2) { // the press rule: a dent under the caption while the button is held
        float w = ui::measure(c.write, tr::pick(L"Clear", L"Очистить"), style.face, ui::font::Caption * s), mid = (cr.top + cr.bottom) / 2.f;
        ui::pressShade(c, ui::pressedBox(D2D1::RectF(cr.right - w - px(10), mid - px(13), (float)cr.right + px(4), mid + px(13)), 1.f, s), ui::radius::Base, 1.f);
    }
    RECT clearText{cr.left, cr.top, cr.right - px(4), cr.bottom};
    if (!items.empty())
        c.text(tr::pick(L"Clear", L"Очистить"), clearText, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM, c.accent(.85f + .15f * clearHot), DWRITE_TEXT_ALIGNMENT_TRAILING);
    target.end();
}
static void step() {
    double now = nowMs();
    float dt = lastTick ? (float)std::min((now - lastTick) / 1000.0, .05) : .016f;
    lastTick = now;
    bool busy = shown && ui::popupMoving(openedAt, closingAt, closing, now);
    for (size_t k = 0; k < hot.size(); ++k) busy |= ui::approach(hot[k], (int)k == hoverRow ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= ui::approach(clearHot, hoverPart == 2 ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= ui::approach(allHot, hoverPart == 3 ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= ui::approach(phoneHot, hoverPart == 4 ? 1.f : 0.f, dt, ui::time::Hover);
    for (int i = 0; i < 2; ++i) busy |= ui::approach(tabHot[i], hoverPart == 10 + i ? 1.f : 0.f, dt, ui::time::Hover);
    {   // the tab pill slides to the tab that is on
        float goal = (float)tabRect(safeTab ? 1 : 0).left;
        if (tabPillX < 0 || ui::reducedMotion()) tabPillX = goal;
        else tabPillX += (goal - tabPillX) * (1.f - expf(-22.f * dt));
        if (fabsf(tabPillX - goal) < .5f) tabPillX = goal;
        else busy = true;
    }
    {   // the card height glides smoothly when switching tabs or editing entries
        float goalH = (float)cardHeight();
        if (cardH <= 0.f || ui::reducedMotion()) cardH = goalH;
        else cardH += (goalH - cardH) * (1.f - expf(-22.f * dt));
        if (fabsf(cardH - goalH) < .5f) cardH = goalH;
        else busy = true;
    }
    if (safeTab) busy |= shelfsafe::step(dt);
    if (shown) applyFrame();
    if (closing && visibility() <= 0.f) {
        shown = closing = false;
        shelfsafe::lock(); // the card goes: the safe locks, and the next opening starts on the files
        safeTab = false;
        ShowWindow(card, SW_HIDE);
        busy = false;
    }
    if (shown) draw();
    if (!busy) {
        frames.enable(false);
        lastTick = 0;
    }
}
// ---- Drag and drop ----------------------------------------------------------------------------------------------------
static std::vector<std::wstring> pathsOf(IDataObject* data) {
    std::vector<std::wstring> paths;
    FORMATETC format{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM medium{};
    if (FAILED(data->GetData(&format, &medium))) return paths;
    auto drop = (HDROP)GlobalLock(medium.hGlobal);
    if (drop) {
        UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT k = 0; k < n; ++k) {
            UINT len = DragQueryFileW(drop, k, nullptr, 0);
            std::wstring p(len, L'\0');
            DragQueryFileW(drop, k, p.data(), len + 1);
            paths.push_back(p);
        }
        GlobalUnlock(medium.hGlobal);
    }
    ReleaseStgMedium(&medium);
    return paths;
}
static bool hasFiles(IDataObject* data) {
    FORMATETC format{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    return SUCCEEDED(data->QueryGetData(&format));
}
// One drop target class for the strip and the card. The effect offered is "copy": the source never deletes anything.
struct Target final : IDropTarget {
    LONG refs = 1;
    bool isStrip;
    bool accepts = false;
    explicit Target(bool strip) : isStrip(strip) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (id == IID_IUnknown || id == IID_IDropTarget) {
            *out = this;
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs); }
    ULONG STDMETHODCALLTYPE Release() override {
        auto n = InterlockedDecrement(&refs);
        if (!n) delete this;
        return n;
    }
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data, DWORD, POINTL at, DWORD* effect) override {
        accepts = !draggingOut && hasFiles(data);
        *effect = accepts ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        if (!accepts) return S_OK;
        if (isStrip) open(POINT{at.x, at.y}, false); // the drag reached the edge: the card slides out beside the pointer
        else {
            dropHover = true;
            leftAt = 0;
            InvalidateRect(card, nullptr, FALSE);
            wake();
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL, DWORD* effect) override {
        *effect = accepts ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override {
        if (!isStrip) {
            dropHover = false;
            leftAt = nowMs();
            InvalidateRect(card, nullptr, FALSE);
            wake();
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* data, DWORD, POINTL at, DWORD* effect) override {
        *effect = DROPEFFECT_NONE;
        dropHover = false;
        if (!accepts) return S_OK;
        shelf::add(items, pathsOf(data));
        *effect = DROPEFFECT_COPY;
        if (isStrip) open(POINT{at.x, at.y}, false);
        dropDone = true;
        leftAt = 0;
        if (safeTab) selectTab(false); // files came in: the files tab
        relayout();
        return S_OK;
    }
};
struct Source final : IDropSource {
    LONG refs = 1;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (id == IID_IUnknown || id == IID_IDropSource) {
            *out = this;
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs); }
    ULONG STDMETHODCALLTYPE Release() override {
        auto n = InterlockedDecrement(&refs);
        if (!n) delete this;
        return n;
    }
    HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL escape, DWORD keys) override {
        if (escape) return DRAGDROP_S_CANCEL;
        if (!(keys & MK_LBUTTON)) return DRAGDROP_S_DROP;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD) override { return DRAGDROP_S_USEDEFAULTCURSORS; }
};
// Drags `paths` out of the shelf (files of different folders together); the ones delivered leave the shelf.
static void dragOut(std::vector<std::wstring> paths) {
    std::vector<PIDLIST_ABSOLUTE> lists;
    for (auto& p : paths)
        if (auto id = ILCreateFromPathW(p.c_str())) lists.push_back(id);
    if (lists.empty()) return;
    IShellItemArray* array = nullptr;
    IDataObject* data = nullptr;
    if (SUCCEEDED(SHCreateShellItemArrayFromIDLists((UINT)lists.size(), (PCIDLIST_ABSOLUTE_ARRAY)lists.data(), &array)) && array)
        array->BindToHandler(nullptr, BHID_DataObject, IID_IDataObject, (void**)&data);
    for (auto id : lists) ILFree(id);
    if (array) array->Release();
    if (!data) return;
    auto source = new Source;
    DWORD effect = DROPEFFECT_NONE;
    draggingOut = true;
    HRESULT result = DoDragDrop(data, source, DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK, &effect);
    draggingOut = false;
    source->Release();
    data->Release();
    if (result == DRAGDROP_S_DROP && effect != DROPEFFECT_NONE) {
        for (auto& p : paths)
            items.erase(std::remove_if(items.begin(), items.end(), [&](const std::wstring& q) { return _wcsicmp(q.c_str(), p.c_str()) == 0; }), items.end());
        relayout();
        if (items.empty()) startClose();
    }
    dropMissing();
}
// Files dropped on the panel icon: the core wrote their paths to `<ini>.shelfdrop.<n>` (UTF-16, one per line, no BOM).
static void takeHandedOver() {
    WIN32_FIND_DATAW found;
    std::wstring base = configPath + L".shelfdrop.";
    std::wstring dir = base.substr(0, base.find_last_of(L"\\/") + 1);
    HANDLE find = FindFirstFileW((base + L"*").c_str(), &found);
    if (find == INVALID_HANDLE_VALUE) return;
    std::vector<std::wstring> paths;
    do {
        if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring file = dir + found.cFileName;
        HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;
        LARGE_INTEGER size{};
        GetFileSizeEx(h, &size);
        std::wstring text((size_t)std::min<LONGLONG>(size.QuadPart, 4 << 20) / sizeof(wchar_t), L'\0');
        DWORD read = 0;
        ReadFile(h, text.data(), (DWORD)(text.size() * sizeof(wchar_t)), &read, nullptr);
        CloseHandle(h);
        DeleteFileW(file.c_str());
        size_t from = 0;
        while (from < text.size()) {
            size_t end = text.find(L'\n', from);
            if (end == std::wstring::npos) end = text.size();
            std::wstring line = text.substr(from, end - from);
            if (!line.empty() && line.back() == L'\r') line.pop_back();
            if (!line.empty()) paths.push_back(line);
            from = end + 1;
        }
    } while (FindNextFileW(find, &found));
    FindClose(find);
    if (paths.empty()) return;
    shelf::add(items, paths);
    dropDone = true;
    leftAt = 0;
    if (safeTab) selectTab(false);
    relayout();
}
// ---- The edge strip ---------------------------------------------------------------------------------------------------
// Every 60 ms: is a drag going on (the left button held and moved)? Then the strip waits at the edge, else it hides.
static void poll() {
    if (parentPid) { // the core went: so does the shelf (checked about once a second)
        static ULONGLONG checkedAt = 0;
        if (GetTickCount64() - checkedAt > 1000) {
            checkedAt = GetTickCount64();
            HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, parentPid);
            bool alive = p && WaitForSingleObject(p, 0) == WAIT_TIMEOUT;
            if (p) CloseHandle(p);
            if (!alive) {
                PostMessageW(card, WM_CLOSE, 0, 0);
                return;
            }
        }
    }
    bool down = (GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON) & 0x8000) != 0;
    POINT cursor{};
    GetCursorPos(&cursor);
    if (down && !buttonWasDown) {
        downAt = cursor;
        dragSeen = false;
    }
    if (down && !dragSeen && !draggingOut && shelf::dragging(downAt, cursor, GetSystemMetrics(SM_CXDRAG) * 2) && !fullscreenInFront()) {
        dragSeen = true;
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &mi);
        UINT stripDpi = GetDpiForWindow(strip);
        auto r = shelf::strip(mi.rcMonitor, leftEdge, MulDiv(8, stripDpi ? (int)stripDpi : 96, 96));
        // The strip stands only at an edge of the desktop: where another monitor lies beyond the edge, a file dragged across to it
        // must not be caught (that made every drag between two monitors drop onto the shelf).
        POINT beyond{leftEdge ? mi.rcMonitor.left - 1 : mi.rcMonitor.right, (r.top + r.bottom) / 2};
        if (!MonitorFromPoint(beyond, MONITOR_DEFAULTTONULL))
            SetWindowPos(strip, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    if (!down && buttonWasDown) {
        if (IsWindowVisible(strip)) ShowWindow(strip, SW_HIDE);
        dragSeen = false;
    }
    buttonWasDown = down;
    // The card that opened for a drag goes when the pointer has left it a moment (sooner after a drop), or on a click elsewhere.
    if (shown && !closing && !draggingOut && !modalUp) {
        RECT r{};
        GetWindowRect(card, &r);
        bool in = PtInRect(&r, cursor) != FALSE;
        if (in || dropHover) leftAt = 0;
        else if (!leftAt) leftAt = nowMs();
        if (byDrag && !in && !down && leftAt && nowMs() - leftAt > (dropDone ? 900 : 1600)) startClose();
        if (!in && down && !dragSeen && !dropHover) startClose();
    }
    UINT want = (down || shown) ? 60 : 200; // idle: five looks a second are enough to see a drag begin
    if (want != pollEvery) {
        pollEvery = want;
        SetTimer(card, PollTimer, pollEvery, nullptr);
    }
}
// ---- Window procedures ------------------------------------------------------------------------------------------------
static LRESULT CALLBACK cardProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    switch (m) {
        case WM_TIMER:
            if (a == PollTimer) poll();
            else if (a == SafeTimer) { // twice a second: the idle lock, the clipboard clean-up, the caret of a field
                shelfsafe::tick();
                if (safeTab && shown && !closing) InvalidateRect(card, nullptr, FALSE);
            } else if (a == AnimTimer) {
                frames.ack();
                step();
            }
            return 0;
        case WM_APP + 1: // the panel icon: open (or close) the card next to it
            if (shown && !closing) startClose();
            else open(POINT{(int)a, (int)b}, true);
            return 0;
        case WM_APP + 2: // a file is dragged over the panel icon: the card opens beside it (no keyboard focus) and stays while this repeats
            if (shown && !closing) leftAt = 0;
            else open(POINT{(int)a, (int)b}, true, false);
            return 0;
        case WM_APP + 3: takeHandedOver(); return 0; // files dropped on the panel icon
        case WM_MOUSEMOVE: {
            int row, part;
            hitTest(GET_X_LPARAM(b), GET_Y_LPARAM(b), row, part);
            if (row != hoverRow || part != hoverPart) {
                hoverRow = row;
                hoverPart = part;
                wake();
            }
            if (safeTab) {
                int id = part >= 10 ? 0 : shelfsafe::hitAt(GET_X_LPARAM(b), GET_Y_LPARAM(b));
                if (id != shelfsafe::hoverId) {
                    shelfsafe::hoverId = id;
                    wake();
                }
            }
            if ((a & MK_LBUTTON) && GetCapture() == w && (pressPart == 3 || (pressPart == 0 && pressRow >= 0))) {
                POINT now{};
                GetCursorPos(&now);
                if (shelf::dragging(downAt, now, GetSystemMetrics(SM_CXDRAG))) {
                    ReleaseCapture();
                    int row0 = pressRow, part0 = pressPart;
                    pressRow = pressPart = -1;
                    if (part0 == 3) dragOut(items);
                    else if (row0 < (int)items.size()) dragOut({items[row0]});
                }
            }
            TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, w, 0};
            TrackMouseEvent(&t);
            return 0;
        }
        case WM_MOUSELEAVE:
            hoverRow = -1;
            hoverPart = -1;
            wake();
            return 0;
        case WM_LBUTTONDOWN:
            hitTest(GET_X_LPARAM(b), GET_Y_LPARAM(b), pressRow, pressPart);
            if (safeTab) shelfsafe::pressId = pressPart >= 10 ? 0 : shelfsafe::hitAt(GET_X_LPARAM(b), GET_Y_LPARAM(b));
            GetCursorPos(&downAt);
            SetCapture(w);
            wake();
            return 0;
        case WM_LBUTTONUP: {
            if (GetCapture() == w) ReleaseCapture();
            int row, part;
            hitTest(GET_X_LPARAM(b), GET_Y_LPARAM(b), row, part);
            bool same = part == pressPart && row == pressRow;
            pressRow = pressPart = -1;
            int safePressed = shelfsafe::pressId;
            shelfsafe::pressId = 0;
            wake();
            if (!same) return 0; // released elsewhere
            if (part == 10 || part == 11) { // a tab
                selectTab(part == 11);
                return 0;
            }
            if (safeTab) {
                int id = shelfsafe::hitAt(GET_X_LPARAM(b), GET_Y_LPARAM(b));
                if (id && id == safePressed) {
                    if (id == shelfsafe::Import) {
                        shelfsafe::touch();
                        modalUp = true; // the file dialog takes the focus: the card stays
                        shelfsafe::importDialog();
                        modalUp = false;
                        SetForegroundWindow(card);
                    } else
                        shelfsafe::act(id);
                    relayout();
                }
                return 0;
            }
            if (part == 1 && row >= 0 && row < (int)items.size()) {
                items.erase(items.begin() + row);
                relayout();
            } else if (part == 2 && !items.empty()) {
                items.clear();
                relayout();
                startClose();
            } else if (part == 4 && !items.empty()) { // the shelf goes to a phone as a QR code: shown on the Phone page of the quick settings
                std::vector<std::wstring> paths;
                for (auto& item : items)
                    if (GetFileAttributesW(item.c_str()) != INVALID_FILE_ATTRIBUTES) paths.push_back(item);
                if (phoneclient::shareFiles(configPath, card, paths)) {
                    phoneclient::openQuickPage(configPath);
                    startClose();
                }
            } else if (part == 0 && row >= 0 && row < (int)items.size()) { // a click shows the file in Explorer
                if (auto id = ILCreateFromPathW(items[row].c_str())) {
                    SHOpenFolderAndSelectItems(id, 0, nullptr, 0);
                    ILFree(id);
                }
            }
            return 0;
        }
        case WM_MOUSEACTIVATE: return byDrag ? MA_NOACTIVATE : MA_ACTIVATE;
        case WM_GETDLGCODE: return DLGC_WANTALLKEYS;
        case WM_MOUSEWHEEL:
            if (safeTab) {
                shelfsafe::wheel(GET_WHEEL_DELTA_WPARAM(a) > 0 ? 1 : -1);
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        case WM_CHAR:
            if (safeTab && shown && !closing && shelfsafe::onChar((wchar_t)a)) {
                InvalidateRect(w, nullptr, FALSE);
                wake();
            }
            return 0;
        case WM_KEYDOWN: {
            if (!shown || closing) return 0;
            if ((GetKeyState(VK_CONTROL) < 0) && (a == '1' || a == '2')) { // Ctrl+1 the files, Ctrl+2 the safe
                selectTab(a == '2');
                InvalidateRect(w, nullptr, FALSE);
                wake();
                return 0;
            }
            if (safeTab) {
                bool closeCard = false;
                shelfsafe::onKey(a, GetKeyState(VK_CONTROL) < 0, GetKeyState(VK_SHIFT) < 0, closeCard);
                if (closeCard) startClose();
                relayout();
                return 0;
            }
            int n = std::min<int>((int)items.size(), MaxRows);
            switch (a) {
                case VK_ESCAPE: startClose(); break;
                case VK_DOWN:
                case VK_TAB:
                    if (n) focusRow = (a == VK_TAB && GetKeyState(VK_SHIFT) < 0) ? (focusRow <= 0 ? n - 1 : focusRow - 1) : (focusRow + 1) % n;
                    break;
                case VK_UP:
                    if (n) focusRow = focusRow <= 0 ? n - 1 : focusRow - 1;
                    break;
                case VK_HOME: focusRow = n ? 0 : -1; break;
                case VK_END: focusRow = n - 1; break;
                case VK_RETURN:
                case VK_SPACE:
                    if (focusRow >= 0 && focusRow < (int)items.size())
                        if (auto id = ILCreateFromPathW(items[focusRow].c_str())) {
                            SHOpenFolderAndSelectItems(id, 0, nullptr, 0);
                            ILFree(id);
                        }
                    break;
                case VK_DELETE:
                case VK_BACK:
                    if (focusRow >= 0 && focusRow < (int)items.size()) {
                        items.erase(items.begin() + focusRow);
                        if (items.empty()) focusRow = -1;
                        else focusRow = std::min<int>(focusRow, (int)items.size() - 1);
                        relayout();
                    }
                    break;
            }
            InvalidateRect(w, nullptr, FALSE);
            wake();
            return 0;
        }
        case WM_DPICHANGED:
            dpi = HIWORD(a);
            style.init(configPath.c_str(), dpi);
            relayout();
            return 0;
        case WM_SETTINGCHANGE:
        case WM_THEMECHANGED:
            style.init(configPath.c_str(), dpi);
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            EndPaint(w, &ps);
            if (shown) draw();
            return 0;
        }
        case WM_CLOSE: DestroyWindow(w); return 0;
        case WM_DESTROY:
            RevokeDragDrop(w);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
static LRESULT CALLBACK stripProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(w, m, a, b);
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    crash::install(L"NotNowShelf", &configPath);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(OleInitialize(nullptr))) return 1;
    wchar_t path[32768];
    GetModuleFileNameW(nullptr, path, 32768);
    configPath = path;
    configPath.resize(configPath.find_last_of(L"\\/"));
    configPath += L"\\notnow.ini";
    int argc = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (args) {
        for (int i = 1; i < argc; ++i) {
            if (!wcscmp(args[i], L"--config") && i + 1 < argc) configPath = args[++i];
            else if (!wcscmp(args[i], L"--parent") && i + 1 < argc) parentPid = (DWORD)_wtoi(args[++i]);
        }
        LocalFree(args);
    }
    if (FindWindowW(L"NotNow.Shelf", nullptr)) { // one shelf per user session
        OleUninitialize();
        return 0;
    }
    tr::setLanguage(ini(configPath.c_str(), L"ui", L"language", L"auto"));
    leftEdge = !_wcsicmp(ini(configPath.c_str(), L"appearance", L"panelPosition", L"top").c_str(), L"right");
    target.software = true;
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpfnWndProc = cardProc;
    wc.lpszClassName = L"NotNow.Shelf";
    RegisterClassW(&wc);
    wc.lpfnWndProc = stripProc;
    wc.lpszClassName = L"NotNow.ShelfStrip";
    RegisterClassW(&wc);
    card = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_NOACTIVATE, L"NotNow.Shelf",
                           tr::pick(L"NotNow Shell — shelf", L"NotNow Shell — полка"), WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, instance, nullptr);
    // The strip is all but invisible (alpha 1 of 255: a fully transparent window would not receive the drop).
    strip = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_NOACTIVATE, L"NotNow.ShelfStrip", L"", WS_POPUP, 0, 0, 8, 8,
                            nullptr, nullptr, instance, nullptr);
    if (!card || !strip) {
        OleUninitialize();
        return 1;
    }
    SetLayeredWindowAttributes(strip, 0, 1, LWA_ALPHA);
    dpi = GetDpiForWindow(card);
    style.init(configPath.c_str(), dpi);
    DWORD corner = ui::radius::windowCorners();
    DwmSetWindowAttribute(card, 33, &corner, sizeof(corner));
    COLORREF border = ui::blend(style.bg, style.fg, (int)(ui::alpha::Border * 100));
    DwmSetWindowAttribute(card, 34, &border, sizeof(border));
    auto cardTarget = new Target(false), stripTarget = new Target(true);
    RegisterDragDrop(card, cardTarget);
    RegisterDragDrop(strip, stripTarget);
    publishCount();
    SetTimer(card, PollTimer, pollEvery, nullptr);
    SetTimer(card, SafeTimer, 500, nullptr);
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (IsWindow(strip)) {
        RevokeDragDrop(strip);
        DestroyWindow(strip);
    }
    cardTarget->Release();
    stripTarget->Release();
    OleUninitialize();
    return 0;
}
