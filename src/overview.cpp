#include "common.hpp"
#include "paths.hpp"
#include "strings.hpp"
#include "ui_kit.hpp"
#include "vsync.hpp"
#include <dwmapi.h>
// Window overview (Mod+Tab): every workspace as a panel with live thumbnails of its windows, on a full-screen overlay of the
// monitor under the pointer. Click a window to go to it (its workspace is shown first), click a panel to switch to that
// workspace, drag a window onto another panel to move it, middle click (or the cross) closes a window, 1-9 jump to a
// workspace, arrows and Enter work as well, Esc closes. Windows of other workspaces are hidden by the tiling module: they
// show their icon instead of a thumbnail. Reads `NotNow.Workspace` of each window and `NotNow.CurrentSpace` of the
// controller window; sends the workspace commands to the controller.
static HWND window, controller;
static HANDLE activator = nullptr;
static bool switcher = false; // `--switch`: the Alt+Tab strip instead of the overview
static ui::Style style;
static render::Device device;
static render::HwndTarget target;
static std::wstring configPath;
static int dpi = 96, spaces = 5, current = 0;
static RECT screen{};
static int topInset = 0; // the NotNow panel covers the top edge of the monitor: the title and the panels start below it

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
    bool movable = true; // only a window the tiling module manages (and does not pin) can change workspace: for the others the card would move and the window not
    RECT box{}, image{}; // card and the area the thumbnail or icon fills
    RECT close{};
    float hot = 0.f;
};
struct Panel {
    RECT box{}, header{};
    float hot = 0.f;
};
static std::vector<Card> cards;
static std::vector<Panel> panels;
static render::BitmapOwner bitmapOwner;
static int hoverCard = -1, hoverPanel = -1, pressedCard = -1, pressedPanel = -1, dragCard = -1, dragPanel = -1, focusCard = -1;
static POINT pressAt{}, dragAt{};
static ui::Press press; // the held card (index) or panel (PressPanel + index): the ui::press rule
constexpr int PressPanel = 1000;
static bool dragging = false;
static HWND goWindow = nullptr;
static int goSpace = -1;
static int px(int n) { return MulDiv(n, dpi, 96); }
static double nowMs() { return vsync::nowMs(); }
static HICON iconOf(HWND w) {
    DWORD_PTR result = 0;
    if (SendMessageTimeoutW(w, WM_GETICON, ICON_BIG, 0, SMTO_ABORTIFHUNG, 40, &result) && result) return (HICON)result;
    if (SendMessageTimeoutW(w, WM_GETICON, ICON_SMALL2, 0, SMTO_ABORTIFHUNG, 40, &result) && result) return (HICON)result;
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
    cards.push_back(std::move(c));
    return TRUE;
}
// Panels side by side, the windows of each as a grid of cards; also places the live thumbnails.
static void layout() {
    panels.assign(spaces, Panel{});
    int margin = px(48), gap = px(16), top = px(96) + topInset, bottom = px(56);
    int width = screen.right - screen.left, height = screen.bottom - screen.top;
    // One row of panels; on a narrow screen two rows. A panel is a small desktop: its height follows the screen shape.
    int perRow = spaces, lines = 1;
    if ((width - 2 * margin - (spaces - 1) * gap) / spaces < px(380) && spaces > 1) {
        perRow = (spaces + 1) / 2;
        lines = 2;
    }
    int pw = (width - 2 * margin - (perRow - 1) * gap) / perRow;
    int available = height - top - bottom - (lines - 1) * gap;
    // The row of workspaces takes the free height (a panel is at most about as tall as it is wide), so the cards inside get room.
    int ph = std::min<int>(available / lines, pw * 5 / 4);
    int usedHeight = lines * ph + (lines - 1) * gap, startY = top + std::max(0, (height - top - bottom - usedHeight) / 2);
    for (int i = 0; i < spaces; ++i) {
        int row = i / perRow, col = i % perRow;
        int inRow = row == lines - 1 ? spaces - row * perRow : perRow; // the last row is centred
        int rowLeft = margin + (perRow - inRow) * (pw + gap) / 2;
        int left = rowLeft + col * (pw + gap), y = startY + row * (ph + gap);
        panels[i].box = RECT{left, y, left + pw, y + ph};
        panels[i].header = RECT{panels[i].box.left, panels[i].box.top, panels[i].box.right, panels[i].box.top + px(44)};
    }
    for (int s = 0; s < spaces; ++s) {
        std::vector<int> members;
        for (size_t i = 0; i < cards.size(); ++i)
            if (cards[i].space == s) members.push_back((int)i);
        int shown = std::min<int>((int)members.size(), 9);
        int cols = shown <= 2 ? 1 : shown <= 6 ? 2 : 3, rows = shown ? (shown + cols - 1) / cols : 0;
        int pad = px((int)ui::space::Small);
        RECT area{panels[s].box.left + pad, panels[s].header.bottom + pad / 2, panels[s].box.right - pad, panels[s].box.bottom - pad};
        int cw = cols ? (area.right - area.left - (cols - 1) * pad) / cols : 0;
        int ch = rows ? std::min<int>(cw * 3 / 4 + px(30), ((int)(area.bottom - area.top) - (rows - 1) * pad) / rows) : 0;
        for (int k = 0; k < (int)members.size(); ++k) {
            auto& c = cards[members[k]];
            if (k >= shown) {
                c.box = RECT{};
                dropThumbnail(c);
                continue;
            }
            int col = k % cols, row = k / cols;
            c.box = RECT{area.left + col * (cw + pad), area.top + row * (ch + pad), area.left + col * (cw + pad) + cw, area.top + row * (ch + pad) + ch};
            c.image = RECT{c.box.left + px(6), c.box.top + px(6), c.box.right - px(6), c.box.bottom - px(28)};
            c.close = RECT{c.box.right - px(30), c.box.top + px(4), c.box.right - px(6), c.box.top + px(28)};
        }
    }
}
static void placeThumbnails(int only = -1) { // only >= 0: just that card (the press animation)
    for (size_t i = 0; i < cards.size(); ++i) {
        if (only >= 0 && (int)i != only) continue;
        auto& c = cards[i];
        bool wanted = c.box.right > c.box.left && IsWindowVisible(c.w) && (int)i != dragCard;
        if (!wanted) {
            dropThumbnail(c);
            continue;
        }
        if (!c.thumb && FAILED(DwmRegisterThumbnail(window, c.w, &c.thumb))) {
            c.thumb = nullptr;
            continue;
        }
        SIZE source{};
        DwmQueryThumbnailSourceSize(c.thumb, &source);
        RECT fit = c.image;
        int aw = fit.right - fit.left, ah = fit.bottom - fit.top;
        if (source.cx > 0 && source.cy > 0) { // keep the window's proportions, centred
            double scale = std::min((double)aw / source.cx, (double)ah / source.cy);
            int w = (int)(source.cx * scale), h = (int)(source.cy * scale);
            fit = RECT{fit.left + (aw - w) / 2, fit.top + (ah - h) / 2, fit.left + (aw - w) / 2 + w, fit.top + (ah - h) / 2 + h};
        }
        float held = press.of((int)i); // a held card shrinks with its frame and dims (the thumbnail is a DWM layer over our window)
        if (held > 0.f) {
            double shrink = 1.0 - motion::PressScale * held;
            int w = (int)((fit.right - fit.left) * shrink), h = (int)((fit.bottom - fit.top) * shrink);
            int cx = (fit.left + fit.right) / 2, cy = (fit.top + fit.bottom) / 2;
            fit = RECT{cx - w / 2, cy - h / 2, cx - w / 2 + w, cy - h / 2 + h};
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
    EnumWindows(collect, 0);
    // Order inside a workspace: the foreground window first, the rest as Windows lists them (front to back).
    HWND front = GetForegroundWindow();
    std::stable_sort(cards.begin(), cards.end(), [&](const Card& a, const Card& b) {
        if (a.space != b.space) return a.space < b.space;
        return false;
    });
    (void)front;
    layout();
    placeThumbnails();
}
static int cardAt(int x, int y) {
    for (size_t i = 0; i < cards.size(); ++i)
        if (cards[i].box.right > cards[i].box.left && x >= cards[i].box.left && x < cards[i].box.right && y >= cards[i].box.top && y < cards[i].box.bottom)
            return (int)i;
    return -1;
}
static int panelAt(int x, int y) {
    for (size_t i = 0; i < panels.size(); ++i)
        if (x >= panels[i].box.left && x < panels[i].box.right && y >= panels[i].box.top && y < panels[i].box.bottom) return (int)i;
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
    cards.erase(cards.begin() + index);
    hoverCard = pressedCard = dragCard = focusCard = -1;
    press = ui::Press{};
    layout();
    placeThumbnails();
}
// ---- Drawing ----------------------------------------------------------------------------------------------------------------
static void drawCard(const ui::Canvas& c, ID2D1RenderTarget* rt, Card& card, bool ghost) {
    float s = style.s;
    float held = ghost ? 0.f : press.of((int)(&card - cards.data()));
    auto box = ui::pressedBox(render::rect(card.box), held, s);
    float hot = card.hot;
    c.fill(box, ui::radius::Row, c.fg(ghost ? .16f : .06f + .08f * hot));
    if (hot > .01f && !ghost) c.stroke(box, ui::radius::Row, c.accent(.35f + .5f * hot), (switcher ? 1.5f + 1.f * hot : 1.5f) * s); // the strip: the chosen card gets a thicker frame
    if (!card.live || ghost) { // no thumbnail (hidden or minimized window): a large icon
        if (!card.bitmap && rt) {
            if (bitmapOwner && !bitmapOwner.is(rt)) releaseBitmaps();
            bitmapOwner.take(rt);
            card.bitmap = iconBitmap(rt, card.icon);
        }
        float side = std::min<float>((float)(card.image.right - card.image.left), (float)(card.image.bottom - card.image.top)) * .5f;
        side = std::min(side, 64.f * s);
        float cx = (card.image.left + card.image.right) / 2.f, cy = (card.image.top + card.image.bottom) / 2.f;
        if (card.bitmap)
            rt->DrawBitmap(card.bitmap, D2D1::RectF(cx - side / 2, cy - side / 2, cx + side / 2, cy + side / 2), ghost ? .9f : .85f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    }
    RECT label{card.box.left + px(10), card.box.bottom - px(28), card.box.right - px(10), card.box.bottom - px(4)};
    c.text(card.title, label, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.9f));
    if (hot > .05f && !ghost && !switcher) { // close cross
        auto cross = render::rect(card.close);
        float cx = (cross.left + cross.right) / 2, cy = (cross.top + cross.bottom) / 2, h = 4.5f * s;
        c.fill(cross, ui::radius::Chip, c.fg(.12f * hot));
        c.line(D2D1::Point2F(cx - h, cy - h), D2D1::Point2F(cx + h, cy + h), c.fg(.85f * hot), 1.5f * s);
        c.line(D2D1::Point2F(cx + h, cy - h), D2D1::Point2F(cx - h, cy + h), c.fg(.85f * hot), 1.5f * s);
    }
}
static void draw() {
    auto rt = target.begin(device, window);
    if (!rt) return;
    RECT r;
    GetClientRect(window, &r);
    ui::Canvas c{rt, device.write, style};
    float s = style.s;
    rt->Clear(render::color(ui::shade(style.bg, 55)));
    RECT title{px(48), px(28) + topInset, r.right - px(48), px(76) + topInset};
    c.text(tr::pick(L"Windows and workspaces", L"Окна и рабочие столы"), title, ui::font::scaled(22.f), DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg());
    for (int i = 0; i < (int)panels.size(); ++i) {
        auto& p = panels[i];
        auto box = ui::pressedBox(render::rect(p.box), press.of(PressPanel + i), style.s);
        bool isCurrent = i == current, target_ = dragging && i == dragPanel;
        c.fill(box, ui::radius::Card, render::color(style.bg, .92f));
        c.stroke(box, ui::radius::Card, isCurrent ? c.accent(.8f) : c.fg(ui::alpha::Border + .06f * p.hot), isCurrent ? 2.f * s : 1.f);
        if (target_) c.fill(box, ui::radius::Card, c.accent(.12f));
        int count = 0;
        for (auto& card : cards) count += card.space == i;
        RECT name{p.header.left + px(14), p.header.top, p.header.right - px(14), p.header.bottom};
        c.text(std::to_wstring(i + 1), name, ui::font::scaled(18.f), DWRITE_FONT_WEIGHT_SEMI_BOLD, isCurrent ? c.accent() : c.fg(.85f));
        RECT sub{p.header.left + px(40), p.header.top, p.header.right - px(14), p.header.bottom};
        c.text(count ? std::to_wstring(count) + (tr::russian() ? (count % 10 == 1 && count % 100 != 11 ? L" окно" : (count % 10 >= 2 && count % 10 <= 4 && (count % 100 < 10 || count % 100 >= 20)) ? L" окна" : L" окон")
                                                    : (count == 1 ? tr::pick(L" window", L" окно") : tr::pick(L" windows", L" окон")))
                : std::wstring(tr::pick(L"Empty", L"Пусто")), sub,
               ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f));
        ui::divider(c, box.left + px(10), box.right - px(10), (float)p.header.bottom);
        int extra = 0;
        for (auto& card : cards)
            if (card.space == i && card.box.right == card.box.left) ++extra;
        if (extra) {
            RECT more{p.box.left, p.box.bottom - px(26), p.box.right, p.box.bottom - px(6)};
            c.text(L"+" + std::to_wstring(extra), more, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f), DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    }
    for (size_t i = 0; i < cards.size(); ++i)
        if (cards[i].box.right > cards[i].box.left) drawCard(c, rt, cards[i], false);
    if (dragging && dragCard >= 0 && dragCard < (int)cards.size()) {
        Card ghost = cards[dragCard];
        int w = ghost.box.right - ghost.box.left, h = ghost.box.bottom - ghost.box.top;
        RECT moved{dragAt.x - w / 2, dragAt.y - h / 2, dragAt.x + w / 2, dragAt.y + h / 2};
        int dx = moved.left - ghost.box.left, dy = moved.top - ghost.box.top;
        ghost.box = moved;
        OffsetRect(&ghost.image, dx, dy);
        ghost.bitmap = cards[dragCard].bitmap;
        drawCard(c, rt, ghost, true);
    }
    RECT hint{px(48), r.bottom - px(44), r.right - px(48), r.bottom - px(14)};
    c.text(tr::pick(L"Click: go · drag: move to another workspace · middle click: close · 1–9: workspace · Esc: close",
                    L"Клик: перейти · перетащить: на другой стол · средняя кнопка: закрыть · 1–9: рабочий стол · Esc: закрыть"),
           hint, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::Hint), DWRITE_TEXT_ALIGNMENT_CENTER);
    if (shown < 1.f) // fade: a veil of the background colour over everything we drew (the thumbnails fade by their own opacity)
        c.fill(D2D1::RectF(0, 0, (float)r.right, (float)r.bottom), 0.f, render::color(ui::shade(style.bg, 55), 1.f - std::clamp(shown, 0.f, 1.f)));
    target.end();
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
    for (int i = 0; i < (int)cards.size(); ++i) busy |= ui::approach(cards[i].hot, i == hoverCard && !dragging ? 1.f : (i == focusCard ? .6f : 0.f), dt, ui::time::Hover);
    for (int i = 0; i < (int)panels.size(); ++i) busy |= ui::approach(panels[i].hot, i == hoverPanel ? 1.f : 0.f, dt, ui::time::Hover);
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
static void moveFocus(int dx, int dy) {
    std::vector<int> order;
    for (int s = 0; s < spaces; ++s)
        for (size_t i = 0; i < cards.size(); ++i)
            if (cards[i].space == s && cards[i].box.right > cards[i].box.left) order.push_back((int)i);
    if (order.empty()) return;
    auto at = std::find(order.begin(), order.end(), focusCard);
    int index = at == order.end() ? 0 : (int)(at - order.begin());
    int step = dx ? dx : dy * 2; // rows have two or three cards: a vertical step jumps a couple of cards
    index = ((index + step) % (int)order.size() + (int)order.size()) % (int)order.size();
    focusCard = order[index];
    wake();
}
// The button came up (or the pointer left): the held card or panel springs back.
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
            if (pressedCard >= 0 && !dragging && cards[pressedCard].movable && (abs(x - pressAt.x) > px(6) || abs(y - pressAt.y) > px(6))) {
                dragging = true;
                dragCard = pressedCard;
                releasePress();
                dropThumbnail(cards[dragCard]);
                SetCapture(w);
            }
            if (dragging) {
                dragAt = POINT{x, y};
                dragPanel = panelAt(x, y);
            }
            int card = dragging ? -1 : cardAt(x, y);
            hoverCard = card;
            hoverPanel = panelAt(x, y);
            wake();
            InvalidateRect(w, nullptr, FALSE);
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            hoverCard = hoverPanel = -1;
            if (press.held) { releasePress(); pressedCard = pressedPanel = -1; }
            wake();
            return 0;
        case WM_LBUTTONDOWN: {
            int x = GET_X_LPARAM(b), y = GET_Y_LPARAM(b), card = cardAt(x, y);
            if (card >= 0 && PtInRect(&cards[card].close, POINT{x, y}) && cards[card].hot > .3f) {
                closeCard(card);
                return 0;
            }
            pressedCard = card;
            pressedPanel = card < 0 ? panelAt(x, y) : -1;
            pressAt = POINT{x, y};
            if (card >= 0) press.down(card);
            else if (pressedPanel >= 0) press.down(PressPanel + pressedPanel);
            wake();
            if (card < 0 && pressedPanel < 0) finish(); // a click outside every panel closes the overview
            return 0;
        }
        case WM_LBUTTONUP: {
            int x = GET_X_LPARAM(b), y = GET_Y_LPARAM(b);
            releasePress();
            if (dragging) {
                ReleaseCapture();
                int target_ = panelAt(x, y), source = dragCard;
                dragging = false;
                dragCard = -1;
                dragPanel = -1;
                if (target_ >= 0 && source >= 0 && source < (int)cards.size() && cards[source].space != target_) moveTo(source, target_);
                else {
                    layout();
                    placeThumbnails();
                }
                wake();
            } else if (pressedCard >= 0 && pressedCard == cardAt(x, y))
                go(cards[pressedCard].space, cards[pressedCard].w);
            else if (pressedPanel >= 0 && pressedPanel == panelAt(x, y))
                go(pressedPanel, nullptr);
            pressedCard = pressedPanel = -1;
            return 0;
        }
        case WM_MBUTTONUP: {
            int card = cardAt(GET_X_LPARAM(b), GET_Y_LPARAM(b));
            if (card >= 0) closeCard(card);
            return 0;
        }
        case WM_KEYDOWN:
            if (a == VK_ESCAPE) finish();
            else if (a >= '1' && a <= '9' && (int)(a - '1') < spaces) go((int)(a - '1'), nullptr);
            else if (a == VK_RIGHT || a == VK_TAB) moveFocus(1, 0);
            else if (a == VK_LEFT) moveFocus(-1, 0);
            else if (a == VK_DOWN) moveFocus(0, 1);
            else if (a == VK_UP) moveFocus(0, -1);
            else if (a == VK_RETURN && focusCard >= 0 && focusCard < (int)cards.size()) go(cards[focusCard].space, cards[focusCard].w);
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
    if (w && IsWindow(w)) CreateThread(nullptr, 0, [](void* p) -> DWORD { activate((HWND)p, true); return 0; }, w, 0, nullptr); // never blocks the strip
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
    window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, wc.lpszClassName, tr::pick(L"NotNow Shell — overview", L"NotNow Shell — обзор окон"), WS_POPUP,
                             screen.left, screen.top, screen.right - screen.left, screen.bottom - screen.top, nullptr, nullptr, instance, nullptr);
    if (!window) {
        if (SUCCEEDED(com)) CoUninitialize();
        return 1;
    }
    dpi = GetDpiForWindow(window);
    style.init(configPath.c_str(), dpi);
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