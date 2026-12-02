#include "memory_trim.hpp"
#include "common.hpp"
#include "paths.hpp"
#include "config_transaction.hpp"
#include "strings.hpp"
#include "ui_kit.hpp"
#include "vsync.hpp"
#include "window_cloak.hpp"
#include "uipi.hpp"
#include <dwmapi.h>
// Window overview (Mod+Tab, Win+Tab), in the manner of Windows 11 Task View: the windows of the current workspace as large
// thumbnails in centred rows (sized to fit, proportions kept), each with the program icon and title above it, over the
// dimmed desktop (a translucent layer, no blur); a window that is minimized, or has nothing to show, is a card with its icon.
// A strip of workspaces lies along the bottom: one tile per workspace with the icons of its windows, the current one marked;
// a click switches, a window dropped on a tile moves there, "New workspace" raises `[windows] workspaces` by one. Click or Enter
// opens a window (its workspace is shown first), middle click or the cross closes it, arrows move the choice, 1-9 jump to a
// workspace, Esc (or the chord again) closes. Windows of other workspaces are hidden by the tiling module: only their icons
// show on the strip. Reads `NotNow.Workspace` of each window and `NotNow.CurrentSpace` of the controller window; sends the
// workspace commands to the controller. The overview window composes with per-pixel alpha (render::Surface); the Alt+Tab
// strip below it keeps a plain window.
static HWND window, controller;
static HANDLE activator = nullptr;
static bool switcher = false; // `--switch`: the Alt+Tab strip instead of the overview
static ui::Style style;
static render::Device device;
static render::HwndTarget target; // the Alt+Tab strip (and the overview when no composition surface can be made)
static render::Surface surface;   // the overview
static bool composed = false;     // the overview window draws through `surface`: the desktop shows through the dim layer
static std::wstring configPath;
static int dpi = 96, spaces = 5, current = 0;
static RECT screen{};
static int topInset = 0; // the NotNow panel covers the top edge of the monitor: the windows start below it

static bool closing = false, activated = false;
static double openedAt = 0, closingAt = 0, lastTick = 0;
static float shown = 0.f; // 0..1: how far the overview has faded in or out (the popup rule of every window)
static vsync::Pump frames;
enum : UINT_PTR { AnimTimer = 1, GoTimer = 2, CloseTimer = 3 };
constexpr UINT GoDelay = 220;
struct Card {
    HWND w = nullptr;
    int space = 0;
    std::wstring title;
    HICON icon = nullptr;
    ID2D1Bitmap* bitmap = nullptr;
    HTHUMBNAIL thumb = nullptr;
    bool live = false; // a thumbnail is registered and shown
    bool iconic = false; // minimized: DWM has nothing to show, the card carries the icon
    bool movable = true; // only a window the tiling module manages (and does not pin) can change workspace: for the others the card would move and the window not
    bool elevated = false; // higher-integrity UIPI window: NotNow cannot move or hide it without elevation
    SIZE source{1, 1};   // the size of the window (its restored size when minimized): the proportions of the thumbnail
    RECT box{}, header{}, image{}; // the tile, the line with icon and title, and the area the thumbnail or icon fills
    RECT close{};
    float hot = 0.f;
};
// One tile of the workspace strip; the one after the last workspace is "New workspace".
struct Tile {
    RECT box{};
    float hot = 0.f;
};
static std::vector<Card> cards;
static std::vector<Tile> tiles;
static render::BitmapOwner bitmapOwner;
static int hoverCard = -1, hoverTile = -1, pressedCard = -1, pressedTile = -1, dragCard = -1, dragTile = -1, focusCard = -1;
static bool keyed = false; // the keyboard moved the choice: its ring shows (a mouse move hides it)
static int hiddenCount = 0; // windows of this workspace that do not fit even at the smallest size
static POINT pressAt{}, dragAt{}, lastPointer{-1, -1};
static ui::Press press; // the held card (index) or strip tile (PressTile + index): the ui::press rule
constexpr int PressTile = 1000;
static bool dragging = false;
static HWND goWindow = nullptr;
static int goSpace = -1;
static int px(int n) { return MulDiv(n, dpi, 96); }
static double nowMs() { return vsync::nowMs(); }
static HICON iconOf(HWND w) {
    DWORD_PTR result = 0;
    if (!IsHungAppWindow(w)) {
        if (SendMessageTimeoutW(w, WM_GETICON, ICON_BIG, 0, SMTO_ABORTIFHUNG, 40, &result) && result) return (HICON)result;
        if (SendMessageTimeoutW(w, WM_GETICON, ICON_SMALL2, 0, SMTO_ABORTIFHUNG, 40, &result) && result) return (HICON)result;
    }
    if (auto big = (HICON)GetClassLongPtrW(w, GCLP_HICON)) return big;
    return (HICON)GetClassLongPtrW(w, GCLP_HICONSM);
}
// Direct2D copy of a window icon (32-bit colour with alpha, or colour plus mask for old icons).
static ID2D1Bitmap* iconBitmap(ID2D1RenderTarget* rt, HICON icon) {
    ICONINFO info{};
    if (!icon || !GetIconInfo(icon, &info)) return nullptr;
    ID2D1Bitmap* bitmap = nullptr;
    BITMAP color{};
    if (info.hbmColor && GetObjectW(info.hbmColor, sizeof(color), &color) && color.bmWidth > 0 && color.bmHeight > 0) {
        int w = color.bmWidth, h = color.bmHeight;
        std::vector<uint8_t> pixels((size_t)w * h * 4), mask;
        BITMAPINFO header{};
        header.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
        HDC dc = GetDC(nullptr);
        bool ok = GetDIBits(dc, info.hbmColor, 0, h, pixels.data(), &header, DIB_RGB_COLORS) != 0;
        bool alpha = false;
        for (size_t i = 3; i < pixels.size(); i += 4) alpha |= pixels[i] != 0;
        if (ok && !alpha && info.hbmMask) { // old icon: the transparency lives in the mask
            mask.assign((size_t)w * h * 4, 0);
            BITMAPINFO maskHeader = header;
            if (GetDIBits(dc, info.hbmMask, 0, h, mask.data(), &maskHeader, DIB_RGB_COLORS))
                for (size_t i = 0; i < (size_t)w * h; ++i) pixels[i * 4 + 3] = mask[i * 4] ? 0 : 255;
            else
                for (size_t i = 3; i < pixels.size(); i += 4) pixels[i] = 255;
        }
        ReleaseDC(nullptr, dc);
        if (ok) { // premultiply
            for (size_t i = 0; i < (size_t)w * h; ++i) {
                uint8_t a = pixels[i * 4 + 3];
                pixels[i * 4] = (uint8_t)(pixels[i * 4] * a / 255);
                pixels[i * 4 + 1] = (uint8_t)(pixels[i * 4 + 1] * a / 255);
                pixels[i * 4 + 2] = (uint8_t)(pixels[i * 4 + 2] * a / 255);
            }
            rt->CreateBitmap(D2D1::SizeU(w, h), pixels.data(), w * 4,
                             D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)), &bitmap);
        }
    }
    if (info.hbmColor) DeleteObject(info.hbmColor);
    if (info.hbmMask) DeleteObject(info.hbmMask);
    return bitmap;
}
static void releaseBitmaps() {
    for (auto& c : cards) render::release(c.bitmap);
    bitmapOwner = {};
}
// The icon of a card as a Direct2D bitmap (made on first use for the surface that draws it); null when the window has none.
static ID2D1Bitmap* bitmapOf(ID2D1RenderTarget* rt, Card& card) {
    if (!card.bitmap && rt) {
        if (bitmapOwner && !bitmapOwner.is(rt)) releaseBitmaps();
        bitmapOwner.take(rt);
        card.bitmap = iconBitmap(rt, card.icon);
    }
    return card.bitmap;
}
static void dropThumbnail(Card& c) {
    if (c.thumb) DwmUnregisterThumbnail(c.thumb);
    c.thumb = nullptr;
    c.live = false;
}
static BOOL CALLBACK collect(HWND w, LPARAM) {
    if (w == window || GetAncestor(w, GA_ROOT) != w || !GetWindowTextLengthW(w)) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId()) return TRUE;
    UINT_PTR managed = (UINT_PTR)GetPropW(w, L"NotNow.Managed");
    if (!managed && !appWindow(w)) return TRUE;
    if (managed) { // the tiling module owns it: hidden windows of other workspaces are still its windows
        auto ex = GetWindowLongPtrW(w, GWL_EXSTYLE);
        if (ex & WS_EX_TOOLWINDOW) return TRUE;
    }
    Card c;
    c.w = w;
    UINT_PTR space = (UINT_PTR)GetPropW(w, L"NotNow.Workspace");
    c.space = space ? (int)space - 1 : current;
    if (c.space < 0 || c.space >= spaces) c.space = std::clamp(c.space, 0, spaces - 1);
    wchar_t text[256]{};
    GetWindowTextW(w, text, 256);
    c.title = text;
    c.icon = iconOf(w);
    c.movable = managed && !GetPropW(w, L"NotNow.Pinned");
    c.elevated = !managed && uipi::blocksInput(w);
    c.iconic = IsIconic(w) != FALSE;
    RECT size{};
    if (c.iconic) {
        WINDOWPLACEMENT placement{sizeof(placement)};
        if (GetWindowPlacement(w, &placement)) size = placement.rcNormalPosition;
    } else
        GetWindowRect(w, &size);
    c.source = SIZE{std::max<LONG>(1, size.right - size.left), std::max<LONG>(1, size.bottom - size.top)};
    cards.push_back(std::move(c));
    return TRUE;
}
// ---- Layout -----------------------------------------------------------------------------------------------------------------
constexpr int MaxSpaces = 9;
static int tileCount() { return spaces + (spaces < MaxSpaces ? 1 : 0); }
static bool isNewTile(int index) { return index == spaces; }
// The proportions a window's thumbnail is given: an extreme window (a tall sidebar, a wide ticker) keeps a sensible card.
static double aspectOf(const Card& c) { return std::clamp((double)c.source.cx / c.source.cy, .45, 2.8); }
static std::vector<int> membersOfCurrent() {
    std::vector<int> members;
    for (size_t i = 0; i < cards.size(); ++i)
        if (cards[i].space == current) members.push_back((int)i);
    return members;
}
// Splits the windows into rows for the thumbnail height `h`: a row ends when the next card would not fit its width.
static std::vector<std::vector<int>> rowsFor(const std::vector<int>& members, int h, int availWidth, int gap, int pad, std::vector<int>* widths = nullptr) {
    std::vector<std::vector<int>> rows;
    int used = 0;
    if (widths) widths->assign(cards.size(), 0);
    for (int index : members) {
        int image = std::max(px(120), (int)std::lround(h * aspectOf(cards[index])));
        int w = std::min(image, availWidth - 2 * pad) + 2 * pad;
        if (widths) (*widths)[index] = w;
        if (rows.empty() || (used > 0 && used + gap + w > availWidth)) {
            rows.emplace_back();
            used = 0;
        }
        used += (used ? gap : 0) + w;
        rows.back().push_back(index);
    }
    return rows;
}
// The strip of workspaces at the bottom and the thumbnails of the current workspace above it; also places the live thumbnails.
static void layout() {
    int width = screen.right - screen.left, height = screen.bottom - screen.top;
    // ---- the strip
    bool single = spaces == 1; // one workspace: a small unobtrusive strip
    int count = tileCount(), gap = px(12), edge = px(24);
    int tileH = single ? px(44) : px(100);
    int tileW = single ? px(150) : px(188);
    tileW = std::min(tileW, (width - 2 * px(32) - (count - 1) * gap) / count);
    int freshW = single ? std::min(px(200), tileW + px(50)) : tileW; // "New workspace" needs more room in the small strip
    int total = spaces * tileW + (count - spaces) * freshW + (count - 1) * gap, left = (width - total) / 2, stripTop = height - edge - tileH;
    tiles.resize(count);
    for (int i = 0, x = left; i < count; ++i) {
        int w = isNewTile(i) ? freshW : tileW;
        tiles[i].box = RECT{x, stripTop, x + w, stripTop + tileH};
        x += w + gap;
    }
    // ---- the windows of the current workspace: rows of equal image height, each row centred
    int pad = px(8), headerH = px(38), rowGap = px(18), colGap = px(18);
    RECT area{px(64), topInset + px(48), width - px(64), stripTop - px(36)};
    int availW = area.right - area.left, availH = std::max(px(120), (int)(area.bottom - area.top));
    for (auto& c : cards) c.box = c.header = c.image = c.close = RECT{};
    auto members = membersOfCurrent();
    hiddenCount = 0;
    int minH = px(90), maxH = std::min(px(460), availH - headerH - pad);
    std::vector<std::vector<int>> rows;
    std::vector<int> widths;
    int h = minH;
    int fitted = (int)members.size();
    for (; fitted > 0; --fitted) { // too many windows for the smallest cards: the last ones are only counted
        std::vector<int> head(members.begin(), members.begin() + fitted);
        bool found = false;
        for (int trial = std::max(minH, maxH); trial >= minH; trial -= px(6)) {
            rows = rowsFor(head, trial, availW, colGap, pad, &widths);
            int rowsHeight = (int)rows.size() * (headerH + trial + pad) + ((int)rows.size() - 1) * rowGap;
            if (rowsHeight <= availH) {
                h = trial;
                found = true;
                break;
            }
        }
        if (found) break;
    }
    if (fitted == 0) rows.clear(); // not even one card fits (a tiny screen): nothing is placed
    hiddenCount = (int)members.size() - fitted;
    int blockHeight = rows.empty() ? 0 : (int)rows.size() * (headerH + h + pad) + ((int)rows.size() - 1) * rowGap;
    int y = area.top + std::max(0, (availH - blockHeight) / 2);
    for (auto& row : rows) {
        int rowWidth = 0, x;
        for (int index : row) rowWidth += widths[index];
        rowWidth += ((int)row.size() - 1) * colGap;
        x = area.left + std::max(0, (availW - rowWidth) / 2);
        for (int index : row) {
            auto& c = cards[index];
            c.box = RECT{x, y, x + widths[index], y + headerH + h + pad};
            c.header = RECT{c.box.left + pad, c.box.top + px(6), c.box.right - pad, c.box.top + headerH - px(2)};
            c.image = RECT{c.box.left + pad, c.box.top + headerH, c.box.right - pad, c.box.bottom - pad};
            c.close = RECT{c.header.right - px(28), c.header.top, c.header.right, c.header.top + px(28)};
            x += widths[index] + colGap;
        }
        y += headerH + h + pad + rowGap;
    }
    for (auto& c : cards)
        if (c.box.right == c.box.left) dropThumbnail(c);
}
static void placeThumbnails(int only = -1) { // only >= 0: just that card (the press animation)
    for (size_t i = 0; i < cards.size(); ++i) {
        if (only >= 0 && (int)i != only) continue;
        auto& c = cards[i];
        // A minimized window has nothing for DWM to show (black): its card carries the icon. While a card is carried the
        // thumbnails go too: they are a layer above our window and would cover the carried card.
        bool wanted = c.box.right > c.box.left && IsWindowVisible(c.w) && !IsIconic(c.w) && !cloak::cloakedNow(c.w) &&
                      (int)i != dragCard && !dragging;
        if (!wanted) {
            dropThumbnail(c);
            continue;
        }
        if (!c.thumb && FAILED(DwmRegisterThumbnail(window, c.w, &c.thumb))) {
            c.thumb = nullptr;
            continue;
        }
        SIZE source{};
        if (FAILED(DwmQueryThumbnailSourceSize(c.thumb, &source)) || source.cx <= 0 || source.cy <= 0) { // nothing to show: the icon card
            dropThumbnail(c);
            continue;
        }
        RECT fit = c.image;
        int aw = fit.right - fit.left, ah = fit.bottom - fit.top;
        double scale = std::min((double)aw / source.cx, (double)ah / source.cy); // keep the window's proportions, centred
        int w = std::max(1, (int)(source.cx * scale)), h = std::max(1, (int)(source.cy * scale));
        fit = RECT{fit.left + (aw - w) / 2, fit.top + (ah - h) / 2, fit.left + (aw - w) / 2 + w, fit.top + (ah - h) / 2 + h};
        float held = press.of((int)i); // a held card shrinks with its frame and dims (the thumbnail is a DWM layer over our window)
        if (held > 0.f) {
            double shrink = 1.0 - motion::PressScale * held;
            int w2 = (int)((fit.right - fit.left) * shrink), h2 = (int)((fit.bottom - fit.top) * shrink);
            int cx = (fit.left + fit.right) / 2, cy = (fit.top + fit.bottom) / 2;
            fit = RECT{cx - w2 / 2, cy - h2 / 2, cx - w2 / 2 + w2, cy - h2 / 2 + h2};
        }
        DWM_THUMBNAIL_PROPERTIES p{};
        p.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY;
        p.rcDestination = fit;
        p.fVisible = TRUE;
        p.opacity = (BYTE)std::lround(255.0 * (1.0 - motion::pressDark(press.of((int)i))) * std::clamp(shown, 0.f, 1.f));
        DwmUpdateThumbnailProperties(c.thumb, &p);
        c.live = true;
    }
}
static void snapshot() {
    for (auto& c : cards) dropThumbnail(c);
    releaseBitmaps();
    cards.clear();
    EnumWindows(collect, 0); // front to back: the window in use first
    layout();
    placeThumbnails();
    focusCard = -1;
    for (size_t i = 0; i < cards.size() && focusCard < 0; ++i)
        if (cards[i].space == current && cards[i].box.right > cards[i].box.left) focusCard = (int)i;
}
static int cardAt(int x, int y) {
    for (size_t i = 0; i < cards.size(); ++i)
        if (cards[i].box.right > cards[i].box.left && x >= cards[i].box.left && x < cards[i].box.right && y >= cards[i].box.top && y < cards[i].box.bottom)
            return (int)i;
    return -1;
}
static int tileAt(int x, int y) {
    for (size_t i = 0; i < tiles.size(); ++i)
        if (x >= tiles[i].box.left && x < tiles[i].box.right && y >= tiles[i].box.top && y < tiles[i].box.bottom) return (int)i;
    return -1;
}
static void wake() {
    if (!frames.running()) frames.start(window, WM_TIMER, AnimTimer);
    frames.enable(true);
}
static void leave() { // the fade-out is over (or there is none): the window goes
    static bool left = false; // the frame pump keeps calling this until the window is gone: the delay below must not restart each time
    if (left) return;
    left = true;
    frames.enable(false);
    for (auto& c : cards) dropThumbnail(c);
    ShowWindow(window, SW_HIDE);
    if (goWindow || goSpace >= 0) SetTimer(window, GoTimer, GoDelay, nullptr);
    else DestroyWindow(window);
}
static void finish() {
    if (closing) return;
    closing = true;
    SetPropW(window, L"NotNow.Closing", (HANDLE)1); // a new Win+Tab during the fade-out opens the overview again instead of closing it
    closingAt = nowMs();
    if (ui::reducedMotion()) {
        shown = 0.f;
        leave();
    } else wake();
}
// Goes to a workspace (and a window in it): the tiling module shows the workspace first, then the window is raised.
static void go(int space, HWND w) {
    if (controller && space != current) PostMessageW(controller, EV_COMMAND, Workspace + space, 0);
    goSpace = space;
    goWindow = w;
    finish();
}
static void moveTo(int index, int space) {
    if (index < 0 || index >= (int)cards.size() || cards[index].space == space || !cards[index].movable) return;
    if (controller) PostMessageW(controller, EV_COMMAND, MoveWorkspace + space, (LPARAM)cards[index].w);
    cards[index].space = space; // the module answers within a frame or two; show it at once
    focusCard = -1;
    layout();
    placeThumbnails();
}
// "New workspace": `[windows] workspaces` goes up by one (at most 9) through the INI write path; the core reads it again.
static void addWorkspace() {
    if (spaces >= MaxSpaces) return;
    wchar_t value[8];
    swprintf(value, 8, L"%d", spaces + 1);
    if (!writeConfigValue(configPath.c_str(), L"windows", L"workspaces", value)) return;
    if (controller) PostMessageW(controller, EV_COMMAND, ReloadConfig, 0);
    ++spaces;
    hoverTile = pressedTile = -1;
    layout();
    placeThumbnails();
}
static std::vector<HWND> closing_; // windows sent WM_CLOSE from a card
static void closeCard(int index) {
    if (index < 0 || index >= (int)cards.size()) return;
    PostMessageW(cards[index].w, WM_CLOSE, 0, 0);
    closing_.push_back(cards[index].w);
    SetTimer(window, CloseTimer, 1200, nullptr); // a window with an unsaved document asks first and stays: its card comes back
    dropThumbnail(cards[index]);
    render::release(cards[index].bitmap);
    cards.erase(cards.begin() + index);
    hoverCard = pressedCard = dragCard = focusCard = -1;
    press = ui::Press{};
    layout();
    placeThumbnails();
}
// ---- Drawing ----------------------------------------------------------------------------------------------------------------
static void drawElevatedBadge(const ui::Canvas& c, const RECT& pill) {
    auto box = render::rect(pill);
    c.fill(box, ui::radius::Chip, render::color(style.warning, .18f));
    c.stroke(box, ui::radius::Chip, render::color(style.warning, .55f), 1.f);
    c.text(tr::pick(L"Admin", L"Админ"), pill, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(style.warning),
           DWRITE_TEXT_ALIGNMENT_CENTER);
}
// The Alt+Tab strip's card: icon or thumbnail with the title under it (the overview has its own, below).
static void drawCard(const ui::Canvas& c, ID2D1RenderTarget* rt, Card& card, bool ghost) {
    float s = style.s;
    float held = ghost ? 0.f : press.of((int)(&card - cards.data()));
    auto box = ui::pressedBox(render::rect(card.box), held, s);
    float hot = card.hot;
    c.fill(box, ui::radius::Row, c.fg(ghost ? .16f : .06f + .08f * hot));
    if (hot > .01f && !ghost) c.stroke(box, ui::radius::Row, c.accent(.35f + .5f * hot), (switcher ? 1.5f + 1.f * hot : 1.5f) * s); // the strip: the chosen card gets a thicker frame
    if (!card.live || ghost) { // no thumbnail (hidden or minimized window): a large icon
        float side = std::min<float>((float)(card.image.right - card.image.left), (float)(card.image.bottom - card.image.top)) * .5f;
        side = std::min(side, 64.f * s);
        float cx = (card.image.left + card.image.right) / 2.f, cy = (card.image.top + card.image.bottom) / 2.f;
        if (auto bitmap = bitmapOf(rt, card))
            rt->DrawBitmap(bitmap, D2D1::RectF(cx - side / 2, cy - side / 2, cx + side / 2, cy + side / 2), ghost ? .9f : .85f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    }
    RECT label{card.box.left + px(10), card.box.bottom - px(28), card.box.right - px(10), card.box.bottom - px(4)};
    if (card.elevated && label.right - label.left > px(70)) {
        RECT pill{label.right - px(50), label.top + px(2), label.right, label.bottom - px(2)};
        drawElevatedBadge(c, pill);
        label.right = pill.left - px(6);
    }
    c.text(card.title, label, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.9f));
    if (hot > .05f && !ghost && !switcher) { // close cross
        auto cross = render::rect(card.close);
        float cx = (cross.left + cross.right) / 2, cy = (cross.top + cross.bottom) / 2, h = 4.5f * s;
        c.fill(cross, ui::radius::Chip, c.fg(.12f * hot));
        c.line(D2D1::Point2F(cx - h, cy - h), D2D1::Point2F(cx + h, cy + h), c.fg(.85f * hot), 1.5f * s);
        c.line(D2D1::Point2F(cx + h, cy - h), D2D1::Point2F(cx - h, cy + h), c.fg(.85f * hot), 1.5f * s);
    }
}
// The program icon at `box` (a letter in an accent square when the window has none).
static void drawIcon(const ui::Canvas& c, ID2D1RenderTarget* rt, Card& card, const D2D1_RECT_F& box, float opacity = 1.f) {
    if (auto bitmap = bitmapOf(rt, card)) {
        rt->DrawBitmap(bitmap, box, opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        return;
    }
    c.fill(box, ui::radius::Chip, c.accent(.25f * opacity));
    RECT letter{(LONG)box.left, (LONG)box.top, (LONG)box.right, (LONG)box.bottom};
    c.text(card.title.substr(0, 1), letter, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.accent(opacity), DWRITE_TEXT_ALIGNMENT_CENTER);
}
// The window's tile of the overview: icon and title above, the thumbnail (a DWM layer on top of us) or the large icon below.
static void drawTile(const ui::Canvas& c, ID2D1RenderTarget* rt, int index, bool focus) {
    auto& card = cards[index];
    float s = style.s;
    auto box = ui::pressedBox(render::rect(card.box), press.of(index), s);
    float hot = card.hot;
    c.fill(box, ui::radius::Card, render::color(style.bg, .90f));
    if (!style.contrast) c.fill(box, ui::radius::Card, c.fg(.05f * hot)); // in high contrast a tint is nearly opaque: a hover shows by the frame only
    c.stroke(box, ui::radius::Card, hot > .01f ? c.accent(.35f + .55f * hot) : c.fg(ui::alpha::Border), hot > .01f ? 2.f * s : 1.f);
    if (focus) ui::focusRing(c, box, ui::radius::Card);
    float icon = (float)px(20);
    float top = (float)card.header.top + ((card.header.bottom - card.header.top) - icon) / 2;
    drawIcon(c, rt, card, D2D1::RectF((float)card.header.left, top, card.header.left + icon, top + icon));
    bool cross = hot > .05f && !dragging;
    int titleRight = card.header.right - (cross ? px(32) : 0);
    if (card.elevated && titleRight - (card.header.left + px(28)) > px(70)) {
        int pillH = px(20), cy = (card.header.top + card.header.bottom) / 2;
        RECT pill{titleRight - px(52), cy - pillH / 2, titleRight - px(2), cy + pillH / 2};
        drawElevatedBadge(c, pill);
        titleRight = pill.left - px(6);
    }
    RECT title{card.header.left + px(28), card.header.top, titleRight, card.header.bottom};
    c.text(card.title, title, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.9f));
    if (cross) { // close cross
        auto x = render::rect(card.close);
        float cx = (x.left + x.right) / 2, cy = (x.top + x.bottom) / 2, h = 4.5f * s;
        if (!style.contrast) c.fill(x, ui::radius::Chip, c.fg(.12f * hot));
        c.line(D2D1::Point2F(cx - h, cy - h), D2D1::Point2F(cx + h, cy + h), c.fg(.85f * hot), 1.5f * s);
        c.line(D2D1::Point2F(cx + h, cy - h), D2D1::Point2F(cx - h, cy + h), c.fg(.85f * hot), 1.5f * s);
    }
    if (!card.live) { // minimized, or nothing to show: a large icon on a darker plate
        auto plate = render::rect(card.image);
        if (!style.contrast) c.fill(plate, ui::radius::Row, c.fg(.07f));
        float side = std::min((float)(card.image.right - card.image.left), (float)(card.image.bottom - card.image.top)) * .5f;
        side = std::min(side, 72.f * s);
        float cx = (plate.left + plate.right) / 2.f, cy = (plate.top + plate.bottom) / 2.f;
        drawIcon(c, rt, card, D2D1::RectF(cx - side / 2, cy - side / 2, cx + side / 2, cy + side / 2), .95f);
    }
}
// One tile of the workspace strip.
static void drawStripTile(const ui::Canvas& c, ID2D1RenderTarget* rt, int i) {
    float s = style.s;
    auto& t = tiles[i];
    bool fresh = isNewTile(i), isCurrent = !fresh && i == current;
    bool single = spaces == 1;
    bool target_ = dragging && i == dragTile && !fresh && dragCard >= 0 && dragCard < (int)cards.size() && cards[dragCard].space != i;
    auto box = ui::pressedBox(render::rect(t.box), press.of(PressTile + i), s);
    c.fill(box, ui::radius::Card, render::color(style.bg, fresh ? .55f : .92f));
    if (!style.contrast) c.fill(box, ui::radius::Card, c.fg(.07f * t.hot));
    if (isCurrent) c.fill(box, ui::radius::Card, c.accent(.12f));
    if (target_) c.fill(box, ui::radius::Card, c.accent(.22f));
    c.stroke(box, ui::radius::Card, isCurrent ? c.accent(.85f) : (target_ ? c.accent(.7f) : c.fg(ui::alpha::Border + .06f * t.hot)), isCurrent ? 2.f * s : 1.f);
    int pad = px(10);
    if (fresh) {
        RECT label{t.box.left + pad, t.box.top, t.box.right - pad, t.box.bottom};
        float cx = (float)(t.box.left + t.box.right) / 2, cy = (float)(t.box.top + t.box.bottom) / 2;
        float h = (single ? 5.f : 8.f) * s;
        if (single) {
            c.line(D2D1::Point2F(t.box.left + pad + h, cy - h), D2D1::Point2F(t.box.left + pad + h, cy + h), c.fg(.75f), 1.5f * s);
            c.line(D2D1::Point2F(t.box.left + pad, cy), D2D1::Point2F(t.box.left + pad + 2 * h, cy), c.fg(.75f), 1.5f * s);
            label.left += px(26);
            c.text(tr::pick(L"New workspace", L"Новый рабочий стол"), label, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.85f));
        } else {
            c.line(D2D1::Point2F(cx, cy - h - px(12)), D2D1::Point2F(cx, cy + h - px(12)), c.fg(.75f), 1.5f * s);
            c.line(D2D1::Point2F(cx - h, cy - px(12)), D2D1::Point2F(cx + h, cy - px(12)), c.fg(.75f), 1.5f * s);
            RECT under{t.box.left + pad, (LONG)(cy + px(2)), t.box.right - pad, t.box.bottom - px(6)};
            c.text(tr::pick(L"New workspace", L"Новый рабочий стол"), under, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.85f), DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        return;
    }
    RECT name{t.box.left + pad, t.box.top + px(6), t.box.right - pad, t.box.top + px(30)};
    if (single) name = RECT{t.box.left + pad, t.box.top, t.box.right - pad, t.box.bottom};
    c.text(std::wstring(tr::pick(L"Workspace ", L"Рабочий стол ")) + std::to_wstring(i + 1), name, ui::font::Caption,
           isCurrent ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL, isCurrent ? c.accent() : c.fg(.85f));
    if (single) return;
    // the icons of the windows living there (also those hidden by the tiling module)
    float icon = (float)px(24), gap = (float)px(6), x = (float)t.box.left + pad, y = (float)t.box.top + px(40);
    float room = (float)(t.box.right - pad) - x;
    int members = 0;
    for (auto& card : cards) members += card.space == i;
    if (!members) {
        RECT empty{t.box.left + pad, (LONG)y, t.box.right - pad, (LONG)(y + icon)};
        c.text(tr::pick(L"Empty", L"Пусто"), empty, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f));
        return;
    }
    int capacity = std::max(1, (int)((room + gap) / (icon + gap)));
    int drawn = 0;
    bool more = members > capacity;
    if (more) --capacity; // the last slot says "+N"
    for (auto& card : cards) {
        if (card.space != i) continue;
        if (drawn >= capacity) break;
        drawIcon(c, rt, card, D2D1::RectF(x, y, x + icon, y + icon));
        x += icon + gap;
        ++drawn;
    }
    if (more) {
        RECT rest{(LONG)x, (LONG)y, t.box.right - pad / 2, (LONG)(y + icon)};
        c.text(L"+" + std::to_wstring(members - drawn), rest, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.7f));
    }
}
static void draw() {
    ID2D1RenderTarget* rt = composed ? (ID2D1RenderTarget*)surface.begin() : target.begin(device, window);
    if (!rt) return;
    RECT r;
    GetClientRect(window, &r);
    ui::Canvas c{rt, device.write, style};
    {
        ui::FadeLayers fade(rt); // the whole picture fades in and out; the DWM thumbnails by their own opacity
        float visible = std::clamp(shown, 0.f, 1.f);
        if (composed) fade.row(visible, 0.f, 0.f);
        // The desktop, dimmed: a translucent layer of the theme's dark tone (no blur). Without a composition surface (or in
        // high contrast) it is solid.
        float dim = composed && !style.contrast ? .72f : 1.f;
        c.fill(D2D1::RectF(0, 0, (float)r.right, (float)r.bottom), 0.f, render::color(ui::shade(style.bg, 40), dim));
        int visibleCards = 0;
        for (int i = 0; i < (int)cards.size(); ++i) visibleCards += cards[i].space == current && cards[i].box.right > cards[i].box.left;
        for (int i = 0; i < (int)cards.size(); ++i)
            if (cards[i].space == current && cards[i].box.right > cards[i].box.left && i != dragCard) drawTile(c, rt, i, keyed && i == focusCard);
        if (dragCard >= 0 && dragCard < (int)cards.size() && cards[dragCard].box.right > cards[dragCard].box.left) { // the slot of the carried window
            auto slot = render::rect(cards[dragCard].box);
            if (!style.contrast) c.fill(slot, ui::radius::Card, c.fg(.05f));
            c.stroke(slot, ui::radius::Card, c.fg(.25f), 1.f);
        }
        if (!visibleCards) {
            RECT text{px(64), topInset + px(48), r.right - px(64), tiles.empty() ? r.bottom : tiles[0].box.top - px(36)};
            float width = px(280);
            RECT chip{(LONG)((text.left + text.right) / 2 - width / 2), (LONG)((text.top + text.bottom) / 2 - px(22)), (LONG)((text.left + text.right) / 2 + width / 2), (LONG)((text.top + text.bottom) / 2 + px(22))};
            c.fill(render::rect(chip), ui::radius::Card, render::color(style.bg, .90f));
            c.text(tr::pick(L"No open windows", L"Нет открытых окон"), chip, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.85f), DWRITE_TEXT_ALIGNMENT_CENTER);
        } else if (hiddenCount > 0 && !tiles.empty()) {
            RECT chip{(LONG)(r.right / 2 - px(40)), tiles[0].box.top - px(34), (LONG)(r.right / 2 + px(40)), tiles[0].box.top - px(8)};
            c.fill(render::rect(chip), ui::radius::Chip, render::color(style.bg, .90f));
            c.text(L"+" + std::to_wstring(hiddenCount), chip, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.8f), DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        for (int i = 0; i < (int)tiles.size(); ++i) drawStripTile(c, rt, i);
        if (dragging && dragCard >= 0 && dragCard < (int)cards.size()) { // the carried window: a chip with its icon and title at the pointer
            auto& card = cards[dragCard];
            float w = (float)px(240), h = (float)px(44);
            auto chip = D2D1::RectF(dragAt.x - w / 2, dragAt.y - h / 2, dragAt.x + w / 2, dragAt.y + h / 2);
            ui::shadow(c, chip, ui::radius::Card);
            c.fill(chip, ui::radius::Card, render::color(style.bg, .97f));
            c.stroke(chip, ui::radius::Card, c.accent(.8f), 2.f * style.s);
            float icon = (float)px(24);
            drawIcon(c, rt, card, D2D1::RectF(chip.left + px(10), chip.top + (h - icon) / 2, chip.left + px(10) + icon, chip.top + (h - icon) / 2 + icon));
            RECT label{(LONG)chip.left + px(42), (LONG)chip.top, (LONG)chip.right - px(10), (LONG)chip.bottom};
            c.text(card.title, label, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.9f));
        }
        fade.end();
    }
    if (composed) surface.end();
    else target.end();
}
static void step() {
    double now = nowMs();
    float dt = lastTick ? (float)std::min((now - lastTick) / 1000.0, .05) : .016f;
    lastTick = now;
    bool busy = false;
    float before = shown;
    shown = ui::popupVisible(openedAt, closingAt, closing, now);
    if (shown != before) {
        placeThumbnails();
        busy = ui::popupMoving(openedAt, closingAt, closing, now);
    }
    if (closing && ui::popupGone(openedAt, closingAt, closing, now)) {
        leave();
        return;
    }
    for (int i = 0; i < (int)cards.size(); ++i) busy |= ui::approach(cards[i].hot, i == hoverCard && !dragging ? 1.f : (keyed && i == focusCard ? .6f : 0.f), dt, ui::time::Hover);
    for (int i = 0; i < (int)tiles.size(); ++i) busy |= ui::approach(tiles[i].hot, i == hoverTile ? 1.f : 0.f, dt, ui::time::Hover);
    if (int held = press.key; held != ui::Press::None) {
        busy |= press.step(dt, ui::reducedMotion());
        if (held >= 0 && held < (int)cards.size()) placeThumbnails(held);
    }
    InvalidateRect(window, nullptr, FALSE);
    if (!busy && !dragging) {
        frames.enable(false);
        lastTick = 0;
    }
}
// The choice moves: left/right through the windows in reading order (wrapping), up/down to the nearest card in the row above or below.
static void moveFocus(int dx, int dy) {
    std::vector<int> order;
    for (size_t i = 0; i < cards.size(); ++i)
        if (cards[i].space == current && cards[i].box.right > cards[i].box.left) order.push_back((int)i);
    if (order.empty()) return;
    keyed = true;
    auto at = std::find(order.begin(), order.end(), focusCard);
    if (at == order.end()) {
        focusCard = order[0];
        wake();
        return;
    }
    int index = (int)(at - order.begin());
    if (dx) {
        index = ((index + dx) % (int)order.size() + (int)order.size()) % (int)order.size();
        focusCard = order[index];
    } else {
        const RECT& from = cards[focusCard].box;
        int fromX = (from.left + from.right) / 2, fromY = (from.top + from.bottom) / 2, best = -1;
        long long bestScore = 0;
        for (int candidate : order) {
            const RECT& to = cards[candidate].box;
            int toX = (to.left + to.right) / 2, toY = (to.top + to.bottom) / 2;
            if (dy > 0 ? toY <= from.bottom : toY >= from.top) continue; // only rows below / above
            long long score = (long long)std::abs(toY - fromY) * 4 + std::abs(toX - fromX);
            if (best < 0 || score < bestScore) best = candidate, bestScore = score;
        }
        if (best >= 0) focusCard = best;
    }
    wake();
}
// The button came up (or the pointer left): the held card or tile springs back.
static void releasePress() {
    if (!press.held) return;
    press.up();
    wake();
}
static LRESULT CALLBACK proc(HWND w, UINT message, WPARAM a, LPARAM b) {
    switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            draw();
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_TIMER:
            if (a == AnimTimer) {
                frames.ack();
                step();
            } else if (a == CloseTimer) {
                KillTimer(w, CloseTimer);
                bool back = false;
                for (HWND gone : closing_)
                    if (IsWindow(gone) && IsWindowVisible(gone)) { collect(gone, 0); back = true; }
                closing_.clear();
                if (back) {
                    layout();
                    placeThumbnails();
                    wake();
                    InvalidateRect(w, nullptr, FALSE);
                }
            } else if (a == GoTimer) {
                KillTimer(w, GoTimer);
                // The overview goes first and the window is raised from a thread of its own: a target that does not answer must not keep a hidden
                // overview window alive (the next Win+Tab then found it and did nothing).
                if (goWindow && IsWindow(goWindow)) activator = CreateThread(nullptr, 0, [](void*) -> DWORD { activate(goWindow, true); return 0; }, nullptr, 0, nullptr);
                DestroyWindow(w);
            }
            return 0;
        case WM_MOUSEMOVE: {
            int x = GET_X_LPARAM(b), y = GET_Y_LPARAM(b);
            if (x != lastPointer.x || y != lastPointer.y) { // a real move (a resting pointer reports once when the window appears)
                if (lastPointer.x >= 0) keyed = false;
                lastPointer = POINT{x, y};
            }
            if (pressedCard >= 0 && !dragging && cards[pressedCard].movable && (abs(x - pressAt.x) > px(6) || abs(y - pressAt.y) > px(6))) {
                dragging = true;
                dragCard = pressedCard;
                releasePress();
                for (auto& c : cards) dropThumbnail(c); // the thumbnails are a layer above the window: they would cover the carried card
                SetCapture(w);
            }
            if (dragging) {
                dragAt = POINT{x, y};
                dragTile = tileAt(x, y);
            }
            hoverCard = dragging ? -1 : cardAt(x, y);
            if (hoverCard >= 0 && cards[hoverCard].space != current) hoverCard = -1;
            hoverTile = tileAt(x, y);
            wake();
            InvalidateRect(w, nullptr, FALSE);
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            hoverCard = hoverTile = -1;
            if (press.held) { releasePress(); pressedCard = pressedTile = -1; }
            wake();
            return 0;
        case WM_LBUTTONDOWN: {
            int x = GET_X_LPARAM(b), y = GET_Y_LPARAM(b), card = cardAt(x, y);
            if (card >= 0 && PtInRect(&cards[card].close, POINT{x, y}) && cards[card].hot > .3f) {
                closeCard(card);
                return 0;
            }
            pressedCard = card;
            pressedTile = card < 0 ? tileAt(x, y) : -1;
            pressAt = POINT{x, y};
            if (card >= 0) press.down(card);
            else if (pressedTile >= 0) press.down(PressTile + pressedTile);
            wake();
            if (card < 0 && pressedTile < 0) finish(); // a click on the empty dimmed desktop closes the overview
            return 0;
        }
        case WM_LBUTTONUP: {
            int x = GET_X_LPARAM(b), y = GET_Y_LPARAM(b);
            releasePress();
            if (dragging) {
                int over = tileAt(x, y), source = dragCard;
                dragging = false; // before ReleaseCapture: it sends WM_CAPTURECHANGED at once, which would put the carried window back
                dragCard = -1;
                dragTile = -1;
                ReleaseCapture();
                if (over >= 0 && !isNewTile(over) && source >= 0 && source < (int)cards.size() && cards[source].space != over) moveTo(source, over);
                else {
                    layout();
                    placeThumbnails();
                }
                wake();
            } else if (pressedCard >= 0 && pressedCard == cardAt(x, y))
                go(cards[pressedCard].space, cards[pressedCard].w);
            else if (pressedTile >= 0 && pressedTile == tileAt(x, y)) {
                if (isNewTile(pressedTile)) addWorkspace();
                else go(pressedTile, nullptr);
            }
            pressedCard = pressedTile = -1;
            wake();
            return 0;
        }
        case WM_CAPTURECHANGED:
            if (dragging && (HWND)b != w) { // the capture was taken away: the carried window is put back
                dragging = false;
                dragCard = dragTile = -1;
                layout();
                placeThumbnails();
                wake();
            }
            return 0;
        case WM_MBUTTONUP: {
            int card = cardAt(GET_X_LPARAM(b), GET_Y_LPARAM(b));
            if (card >= 0 && cards[card].space == current) closeCard(card);
            return 0;
        }
        case WM_KEYDOWN:
            if (a == VK_ESCAPE) finish();
            else if (a >= '1' && a <= '9' && (int)(a - '1') < spaces) go((int)(a - '1'), nullptr);
            else if (a == VK_TAB) moveFocus(GetKeyState(VK_SHIFT) < 0 ? -1 : 1, 0);
            else if (a == VK_RIGHT) moveFocus(1, 0);
            else if (a == VK_LEFT) moveFocus(-1, 0);
            else if (a == VK_DOWN) moveFocus(0, 1);
            else if (a == VK_UP) moveFocus(0, -1);
            else if ((a == VK_RETURN || a == VK_SPACE) && focusCard >= 0 && focusCard < (int)cards.size()) go(cards[focusCard].space, cards[focusCard].w);
            else if (a == VK_DELETE && focusCard >= 0) closeCard(focusCard);
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(a) == WA_INACTIVE) {
                if (activated && !closing && !dragging) finish();
            } else
                activated = true;
            return 0;
        case WM_MOUSEACTIVATE: return MA_ACTIVATE;
        case WM_CLOSE: finish(); return 0;
        case WM_DESTROY:
            frames.stop();
            for (auto& c : cards) dropThumbnail(c);
            releaseBitmaps();
            surface.detach();
            render::release(target.target);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(w, message, a, b);
}
// ---- Alt+Tab (`--switch`): a strip of the windows, newest first, in the look of the overview ----------------------------------
// The keyboard hook (winkeys) turns Alt+Tab / Alt+Shift+Tab into a message to this program, which the core starts once and which
// stays resident and hidden (`--switch --standby --parent <pid>`: no start-up delay when the chord comes, it ends with the core).
// Every Tab while the strip is up is a SwitchOpen again and moves the choice. The strip never takes the focus: it watches the Alt
// key (released = go to the chosen window), Esc and the arrows, and answers the mouse. Windows of other workspaces are listed too.
constexpr UINT SwitchOpen = WM_APP + 2; // wParam 1 = backwards; opens the strip, or moves the choice when it is up
constexpr UINT_PTR SwitchTimer = 3, ParentTimer = 4;
static memtrim::Idle idleTrim; // the strip waits hidden most of the day: its memory is let go after a while (memory_trim.hpp)
static int chosen = 0;
static bool holdOpen = false; // `--hold` (tests): the strip does not wait for the Alt key
static bool escapeWas = false, leftWas = false, rightWas = false, pointerMoved = false, stripUp = false;
static POINT pointerFirst{LONG_MIN, LONG_MIN};
static DWORD parentProcess = 0;
static void switchLayout() {
    int width = screen.right - screen.left, height = screen.bottom - screen.top;
    int cw = px(220), ch = px(168), gap = px((int)ui::space::Medium), pad = px((int)ui::space::Large);
    int maxWidth = width - px(80);
    int perRow = std::max(1, (maxWidth - 2 * pad + gap) / (cw + gap));
    int maxRows = std::max(1, (height - px(120) - 2 * pad) / (ch + gap));
    int count = std::min<int>((int)cards.size(), perRow * maxRows);
    int cols = std::min(perRow, std::max(1, count)), rows = std::max(1, (count + cols - 1) / cols);
    int w = cols * cw + (cols - 1) * gap + 2 * pad, h = rows * ch + (rows - 1) * gap + 2 * pad;
    int left = screen.left + (width - w) / 2, top = screen.top + (height - h) / 2;
    SetWindowPos(window, HWND_TOPMOST, left, top, w, h, SWP_NOACTIVATE);
    for (int i = 0; i < (int)cards.size(); ++i) {
        auto& c = cards[i];
        if (i >= count) {
            c.box = RECT{};
            dropThumbnail(c);
            continue;
        }
        int col = i % cols, row = i / cols;
        c.box = RECT{pad + col * (cw + gap), pad + row * (ch + gap), pad + col * (cw + gap) + cw, pad + row * (ch + gap) + ch};
        c.image = RECT{c.box.left + px(6), c.box.top + px(6), c.box.right - px(6), c.box.bottom - px(28)};
    }
}
// The choice moves: the frame glides to the new card (the timer runs the glide); `instant` is for the first show.
static void switchMark(bool instant = false) {
    if (instant)
        for (int i = 0; i < (int)cards.size(); ++i) cards[i].hot = i == chosen ? 1.f : 0.f;
    InvalidateRect(window, nullptr, FALSE);
}
static void switchGlide(float dt) {
    bool moved = false; // the last step reaches the target and reports "not busy", but it still has to be painted
    for (int i = 0; i < (int)cards.size(); ++i) {
        float before = cards[i].hot;
        ui::approach(cards[i].hot, i == chosen ? 1.f : 0.f, dt, ui::time::Hover);
        moved |= cards[i].hot != before;
    }
    if (moved) InvalidateRect(window, nullptr, FALSE);
}
static void switchStep(int direction) {
    int shownCards = 0;
    for (auto& c : cards) shownCards += c.box.right > c.box.left;
    if (shownCards < 1) return;
    chosen = ((chosen + direction) % shownCards + shownCards) % shownCards;
    switchMark();
}
static void switchDraw() {
    auto rt = target.begin(device, window);
    if (!rt) return;
    RECT r;
    GetClientRect(window, &r);
    ui::Canvas c{rt, device.write, style};
    rt->Clear(render::color(style.bg));
    auto frame = D2D1::RectF(.5f, .5f, (float)r.right - .5f, (float)r.bottom - .5f);
    c.stroke(frame, ui::radius::Card, c.fg(ui::alpha::Border + .04f), 1.f);
    for (auto& card : cards)
        if (card.box.right > card.box.left) drawCard(c, rt, card, false);
    target.end();
}
static void switchShow(bool backwards) {
    HWND front = GetForegroundWindow();
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(front ? front : GetDesktopWindow(), MONITOR_DEFAULTTOPRIMARY), &mi);
    screen = mi.rcMonitor;
    topInset = 0;
    controller = FindWindowW(L"NotNow.Controller", nullptr);
    if (controller) current = std::clamp((int)(UINT_PTR)GetPropW(controller, L"NotNow.CurrentSpace") - 1, 0, spaces - 1);
    for (auto& c : cards) dropThumbnail(c);
    releaseBitmaps();
    cards.clear();
    EnumWindows(collect, 0); // front to back: the window in use first
    if (cards.empty()) return;
    chosen = backwards ? (int)cards.size() - 1 : (cards.size() > 1 ? 1 : 0);
    escapeWas = GetAsyncKeyState(VK_ESCAPE) < 0;
    leftWas = GetAsyncKeyState(VK_LEFT) < 0;
    rightWas = GetAsyncKeyState(VK_RIGHT) < 0;
    pointerMoved = false;
    pointerFirst = POINT{LONG_MIN, LONG_MIN};
    switchLayout();
    switchMark(true);
    placeThumbnails();
    stripUp = true;
    ShowWindow(window, SW_SHOWNOACTIVATE);
    UpdateWindow(window);
    SetTimer(window, SwitchTimer, 25, nullptr);
}
// The strip goes (the program stays, hidden, for the next time).
static void switchHide() {
    stripUp = false;
    KillTimer(window, SwitchTimer);
    ShowWindow(window, SW_HIDE);
    for (auto& c : cards) dropThumbnail(c);
}
static void raise(HWND w) {
    if (w && IsWindow(w))
        if (HANDLE h = CreateThread(nullptr, 0, [](void* p) -> DWORD { activate((HWND)p, true); return 0; }, w, 0, nullptr)) CloseHandle(h); // never blocks the strip
}
static void switchGo(bool accept) {
    HWND target_ = nullptr;
    int space = -1;
    if (accept && chosen >= 0 && chosen < (int)cards.size() && cards[chosen].box.right > cards[chosen].box.left) {
        target_ = cards[chosen].w;
        space = cards[chosen].space;
    }
    switchHide();
    if (!target_) return;
    goWindow = target_;
    if (controller && space != current) {
        PostMessageW(controller, EV_COMMAND, Workspace + space, 0);
        SetTimer(window, GoTimer, GoDelay, nullptr); // the workspace is shown first, then the window is raised
        return;
    }
    raise(target_);
}
static LRESULT CALLBACK switchProc(HWND w, UINT message, WPARAM a, LPARAM b) {
    switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            switchDraw();
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case SwitchOpen:
            if (stripUp) switchStep(a ? -1 : 1);
            else switchShow(a != 0);
            return 0;
        case WM_TIMER:
            if (a == GoTimer) {
                KillTimer(w, GoTimer);
                raise(goWindow);
            } else if (a == ParentTimer) {
                HANDLE parent = parentProcess ? OpenProcess(SYNCHRONIZE, FALSE, parentProcess) : nullptr;
                bool gone = parentProcess && (!parent || WaitForSingleObject(parent, 0) == WAIT_OBJECT_0);
                if (parent) CloseHandle(parent);
                if (gone) DestroyWindow(w);
                if (stripUp || IsWindowVisible(w)) idleTrim.active();
                else idleTrim.tick(15000);
            } else if (a == SwitchTimer && stripUp) {
                auto down = [](int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; };
                if (!holdOpen && !down(VK_MENU)) { // Alt released: go to the chosen window
                    switchGo(true);
                    return 0;
                }
                bool esc = down(VK_ESCAPE), left = down(VK_LEFT), right = down(VK_RIGHT);
                if (esc && !escapeWas) { switchGo(false); return 0; }
                if (left && !leftWas) switchStep(-1);
                if (right && !rightWas) switchStep(1);
                escapeWas = esc;
                leftWas = left;
                rightWas = right;
                switchGlide(ui::reducedMotion() ? 1.f : .025f);
            }
            return 0;
        case WM_MOUSEMOVE: {
            if (!stripUp) return 0;
            // A pointer resting where the strip appears must not change the choice: only a real move counts.
            POINT now{};
            GetCursorPos(&now);
            if (pointerFirst.x == LONG_MIN) pointerFirst = now;
            if (!pointerMoved && abs(now.x - pointerFirst.x) + abs(now.y - pointerFirst.y) < 6) return 0;
            pointerMoved = true;
            int at = cardAt(GET_X_LPARAM(b), GET_Y_LPARAM(b));
            if (at >= 0 && at != chosen) {
                chosen = at;
                switchMark();
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            if (!stripUp) return 0;
            int at = cardAt(GET_X_LPARAM(b), GET_Y_LPARAM(b));
            if (at >= 0) {
                chosen = at;
                switchGo(true);
            }
            return 0;
        }
        case WM_CLOSE: DestroyWindow(w); return 0;
        case WM_DESTROY:
            for (auto& c : cards) dropThumbnail(c);
            releaseBitmaps();
            render::release(target.target);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(w, message, a, b);
}
static int runSwitcher(HINSTANCE instance, bool backwards, bool standby) {
    // One strip program per user: a second launch hands the chord to the first one, even before that has its window.
    HANDLE once = CreateMutexW(nullptr, FALSE, L"Local\\NotNow.Switcher");
    if (once && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (!standby)
            for (int i = 0; i < 80; ++i) {
                if (auto open = FindWindowW(L"NotNow.Switcher", nullptr)) {
                    PostMessageW(open, SwitchOpen, backwards ? 1 : 0, 0);
                    break;
                }
                Sleep(10);
            }
        return 0;
    }
    tr::setLanguage(ini(configPath.c_str(), L"ui", L"language", L"auto"));
    spaces = number(configPath.c_str(), L"windows", L"workspaces", 5, 1, 9);
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = switchProc;
    wc.lpszClassName = L"NotNow.Switcher";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, L"NotNow Shell Alt+Tab", WS_POPUP, 0, 0, 100, 100,
                             nullptr, nullptr, instance, nullptr);
    if (!window) return 1;
    int corner = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(window, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof(corner));
    dpi = GetDpiForWindow(window);
    style.init(configPath.c_str(), dpi);
    shown = 1.f;
    SetPropW(window, L"NotNow.Overlay", (HANDLE)1); // no fullscreen game: the keyboard hooks stay on (common.hpp)
    if (parentProcess) SetTimer(window, ParentTimer, 2000, nullptr);
    switchDraw(); // warms the Direct2D device while the window is still hidden
    if (!standby) switchShow(backwards);
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    ExitProcess(0);
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t path[32768];
    GetModuleFileNameW(nullptr, path, 32768);
    configPath = path;
    configPath.resize(configPath.find_last_of(L"\\/"));
    configPath += L"\\notnow.ini";
    bool backwards = false, standby = false;
    int argc = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (args) {
        for (int i = 1; i < argc; ++i)
            if (!wcscmp(args[i], L"--switch")) switcher = true;
            else if (!wcscmp(args[i], L"--prev")) backwards = true;
            else if (!wcscmp(args[i], L"--hold")) holdOpen = true;
            else if (!wcscmp(args[i], L"--standby")) standby = true;
            else if (!wcscmp(args[i], L"--parent") && i + 1 < argc) parentProcess = (DWORD)_wtoi(args[++i]);
            else if (!wcscmp(args[i], L"--config") && i + 1 < argc) configPath = args[++i];
        LocalFree(args);
    }
    if (switcher) return runSwitcher(instance, backwards, standby);
    if (auto open = FindWindowW(L"NotNow.Overview", nullptr)) { // a second launch closes it, unless it is already leaving: then it opens anew
        if (!GetPropW(open, L"NotNow.Closing")) {
            PostMessageW(open, WM_CLOSE, 0, 0);
            if (SUCCEEDED(com)) CoUninitialize();
            return 0;
        }
        for (int i = 0; i < 100 && IsWindow(open); ++i) Sleep(10);
        if (IsWindow(open)) {
            if (SUCCEEDED(com)) CoUninitialize();
            return 0;
        }
    }
    tr::setLanguage(ini(configPath.c_str(), L"ui", L"language", L"auto"));
    spaces = number(configPath.c_str(), L"windows", L"workspaces", 5, 1, 9);
    controller = FindWindowW(L"NotNow.Controller", nullptr);
    if (controller) current = std::clamp((int)(UINT_PTR)GetPropW(controller, L"NotNow.CurrentSpace") - 1, 0, spaces - 1);
    POINT cursor{};
    GetCursorPos(&cursor);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY), &mi);
    screen = mi.rcMonitor;
    topInset = std::max<int>(0, mi.rcWork.top - mi.rcMonitor.top);
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"NotNow.Overview";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)); // the program's own icon in the title bar, taskbar and Alt+Tab
    RegisterClassW(&wc);
    composed = device.ready(); // a composition window: the dimmed desktop shows through (no GPU device: a plain, solid one)
    window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | (composed ? WS_EX_NOREDIRECTIONBITMAP : 0), wc.lpszClassName, tr::pick(L"NotNow Shell — overview", L"NotNow Shell — обзор окон"), WS_POPUP,
                             screen.left, screen.top, screen.right - screen.left, screen.bottom - screen.top, nullptr, nullptr, instance, nullptr);
    if (!window) {
        if (SUCCEEDED(com)) CoUninitialize();
        return 1;
    }
    dpi = GetDpiForWindow(window);
    style.init(configPath.c_str(), dpi);
    if (composed && !surface.attach(device, window)) {
        DestroyWindow(window);
        if (SUCCEEDED(com)) CoUninitialize();
        return 1;
    }
    shown = ui::reducedMotion() ? 1.f : 0.f;
    snapshot();
    openedAt = nowMs();
    SetPropW(window, L"NotNow.Overlay", (HANDLE)1); // no fullscreen game: the keyboard hooks stay on (common.hpp)
    ShowWindow(window, SW_SHOW);
    SetForegroundWindow(window);
    SetFocus(window);
    wake();
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (activator) WaitForSingleObject(activator, 1500);
    ExitProcess(0); // never wait on a stuck thread or a device at exit
}