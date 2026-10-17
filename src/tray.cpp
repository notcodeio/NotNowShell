#include "common.hpp"
#include "render.hpp"
#include "icon_pixels.hpp"
#include "panel_layout.hpp"
#include <commctrl.h>
#include <cstring>
MODULE_ABI_EXPORT
// Shell32 transports NOTIFYICONDATA as fixed-width 32-bit handles, including on x64.
// This Explorer-compatible WM_COPYDATA protocol is undocumented: keep it isolated.
#pragma pack(push, 4)
struct WireIcon {
    DWORD size, window, id, flags, callback, icon;
    wchar_t tip[128];
    DWORD state, stateMask;
    wchar_t info[256];
    DWORD version;
    wchar_t infoTitle[64];
    DWORD infoFlags;
    GUID guid;
    DWORD balloon;
};
struct WirePacket {
    DWORD signature, message;
    WireIcon icon;
};
struct WireIdentifier {
    DWORD signature, message, size, padding, window, id;
    GUID guid;
};
#pragma pack(pop)
static_assert(sizeof(WireIcon) == 956, "tray wire ABI");
static_assert(sizeof(WireIdentifier) == 40, "tray rect ABI");
struct Icon {
    HWND owner;
    UINT id, callback, version = 0;
    GUID guid{};
    bool byGuid = false, hidden = false;
    HICON image = nullptr;
    std::wstring tip;
    // Direct2D copy of `image` for the current device and size; owned by the icons list only.
    ID2D1Bitmap* bitmap = nullptr;
    int bitmapSize = 0;
};
static Host host;
static HWND tray = nullptr, notify = nullptr, tooltip = nullptr;
static Theme theme;
static std::vector<Icon> icons;
static int cell = 30;
// Direct2D: the tray is a transparent composition layer over the panel bar and the notification a rounded
// card. Either falls back to GDI when Direct3D/DirectComposition is unavailable.
static render::Device device;
static render::Surface traySurface, balloonSurface;
static bool trayDirect = false, balloonDirect = false;
static ID2D1DeviceContext* bitmapOwner = nullptr;
static std::wstring fontFace = L"Segoe UI";
static int hover = -1;
static bool closeHover = false;
// The tray sits inside the panel band on the primary monitor, left of the clock,
// so tiled windows never end up underneath it.
static bool panelEnabled = true, panelBottom = false;
static int panelHeight = 42, panelMargin = 8;
static RECT lastTray{};
static bool lastVisible = false;
static void loadLayout() {
    panelEnabled = GetPrivateProfileIntW(L"modules", L"panel", 1, host.config) != 0;
    panelHeight = number(host.config, L"appearance", L"panelHeight", 42, 28, 90);
    panelMargin = number(host.config, L"appearance", L"panelMargin", 8, 0, 24);
    panelBottom = ini(host.config, L"appearance", L"panelPosition", L"top") == L"bottom";
    fontFace = ini(host.config, L"appearance", L"font", L"Segoe UI");
}
static void releaseBitmap(Icon& i) {
    render::release(i.bitmap);
    i.bitmapSize = 0;
}
static void dropBitmaps() {
    for (auto& i : icons) releaseBitmap(i);
    bitmapOwner = nullptr;
}
// Back buffer of `surface` ready for drawing, or nullptr (the surface is then rebuilt on the next paint).
static ID2D1DeviceContext* acquire(render::Surface& surface, HWND window) {
    if (!surface.ok() && !surface.attach(device, window)) return nullptr;
    auto dc = surface.begin();
    if (!dc && surface.ok()) surface.detach();
    if (dc && dc != bitmapOwner) {
        dropBitmaps();
        bitmapOwner = dc;
    }
    return dc;
}
// The icon drawn over black and over white gives its alpha, whatever kind of icon it is.
static ID2D1Bitmap* iconBitmap(ID2D1DeviceContext* dc, Icon& i, int size) {
    if (i.bitmap && i.bitmapSize == size) return i.bitmap;
    releaseBitmap(i);
    if (!i.image || size <= 0) return nullptr;
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), size, -size, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    size_t count = (size_t)size * size;
    std::vector<uint8_t> pass[2];
    auto memory = CreateCompatibleDC(nullptr);
    bool ok = memory != nullptr;
    for (int k = 0; k < 2 && ok; ++k) {
        void* bits = nullptr;
        auto dib = CreateDIBSection(memory, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!dib || !bits) {
            ok = false;
            break;
        }
        auto old = SelectObject(memory, dib);
        memset(bits, k ? 0xFF : 0x00, count * 4);
        DrawIconEx(memory, 0, 0, i.image, size, size, 0, nullptr, DI_NORMAL);
        GdiFlush();
        pass[k].assign((uint8_t*)bits, (uint8_t*)bits + count * 4);
        SelectObject(memory, old);
        DeleteObject(dib);
    }
    if (memory) DeleteDC(memory);
    if (!ok) return nullptr;
    std::vector<uint8_t> pixels(count * 4);
    iconpixels::resolve(pass[0].data(), pass[1].data(), pixels.data(), count);
    ID2D1Bitmap1* bitmap = nullptr;
    auto props = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
                                         D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(dc->CreateBitmap(D2D1::SizeU(size, size), pixels.data(), size * 4, props, &bitmap))) return nullptr;
    i.bitmap = bitmap;
    i.bitmapSize = size;
    return i.bitmap;
}
struct Notice {
    Icon source;
    std::wstring title, text;
};
static HWND balloon = nullptr;
static std::vector<Notice> notices;
static bool noticeVisible = false;
static void callback(Icon& i, UINT event);
static void showNotice();
static void dismissNotice(UINT reason) {
    if (notices.empty()) return;
    auto source = notices.front().source;
    bool shown = noticeVisible;
    noticeVisible = false;
    KillTimer(balloon, 1);
    ShowWindow(balloon, SW_HIDE);
    notices.erase(notices.begin());
    if (shown) callback(source, reason);
    showNotice();
}
static void showNotice() {
    if (noticeVisible || !balloon) return;
    while (!notices.empty() && !IsWindow(notices.front().source.owner)) notices.erase(notices.begin());
    if (notices.empty()) return;
    // Keep notifications queued while a fullscreen game or video is in front.
    if (fullscreenForeground(MonitorFromWindow(tray, MONITOR_DEFAULTTOPRIMARY))) return;
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(tray, MONITOR_DEFAULTTOPRIMARY), &mi);
    // The window is the card plus a transparent margin that holds its shadow.
    UINT dpi = GetDpiForWindow(tray);
    int m = MulDiv(10, dpi, 96);
    int width = std::min(MulDiv(380, dpi, 96), (int)(mi.rcWork.right - mi.rcWork.left) - 24), height = MulDiv(140, dpi, 96);
    int y = mi.rcWork.bottom - height - cell - 24;
    if (panelEnabled) {
        int band = MulDiv(panelHeight + 2 * panelMargin, dpi, 96);
        y = panelBottom ? mi.rcMonitor.bottom - band - height - 12 : mi.rcMonitor.top + band + 12;
    }
    SetWindowPos(balloon, HWND_TOPMOST, mi.rcWork.right - width - 12 - m, y - m, width + 2 * m, height + 2 * m,
                 SWP_NOACTIVATE);
    SetWindowTextW(balloon, notices.front().title.c_str());
    noticeVisible = true;
    closeHover = false;
    ShowWindow(balloon, SW_SHOWNOACTIVATE);
    InvalidateRect(balloon, nullptr, TRUE);
    UINT seconds = 10;
    SystemParametersInfoW(SPI_GETMESSAGEDURATION, 0, &seconds, 0);
    SetTimer(balloon, 1, std::max(10u, std::min(60u, seconds)) * 1000, nullptr);
    callback(notices.front().source, NIN_BALLOONSHOW);
}
static void cancelNotices(const Icon& icon) {
    auto matches = [&](const Notice& n) {
        return icon.byGuid ? n.source.byGuid && IsEqualGUID(icon.guid, n.source.guid)
                           : icon.owner == n.source.owner && icon.id == n.source.id;
    };
    bool active = noticeVisible && !notices.empty() && matches(notices.front());
    Icon source{};
    if (active) source = notices.front().source;
    notices.erase(std::remove_if(notices.begin(), notices.end(), matches), notices.end());
    if (active) {
        noticeVisible = false;
        KillTimer(balloon, 1);
        ShowWindow(balloon, SW_HIDE);
        callback(source, NIN_BALLOONHIDE);
    }
    showNotice();
}
static void receiveNotice(const Icon& icon, const WireIcon& n) {
    if (!n.info[0]) {
        cancelNotices(icon);
        return;
    }
    if (n.infoFlags & NIIF_RESPECT_QUIET_TIME) {
        QUERY_USER_NOTIFICATION_STATE state{};
        if (SUCCEEDED(SHQueryUserNotificationState(&state)) && state != QUNS_ACCEPTS_NOTIFICATIONS) {
            auto copy = icon;
            callback(copy, NIN_BALLOONHIDE);
            return;
        }
    }
    if ((n.flags & NIF_REALTIME) && noticeVisible) return;
    if (notices.size() >= 32) return;
    notices.push_back(
        {icon, std::wstring(n.infoTitle, wcsnlen(n.infoTitle, 64)), std::wstring(n.info, wcsnlen(n.info, 256))});
    showNotice();
}
static RECT closeZone(HWND w) {
    RECT r;
    GetClientRect(w, &r);
    int dpi = (int)GetDpiForWindow(w), margin = MulDiv(10, dpi, 96), size = MulDiv(44, dpi, 96);
    return {r.right - margin - size, 0, r.right, margin + size};
}
static bool drawBalloon() {
    if (!balloonDirect || notices.empty()) return false;
    auto dc = acquire(balloonSurface, balloon);
    if (!dc) return false;
    RECT r;
    GetClientRect(balloon, &r);
    float s = GetDpiForWindow(balloon) / 96.f, margin = 10 * s, radius = 12 * s;
    auto write = device.write;
    auto face = fontFace.c_str();
    auto card = D2D1::RectF(margin, margin, r.right - margin, r.bottom - margin);
    // Soft shadow: a few widening translucent outlines under the card.
    for (int k = 4; k >= 1; --k)
        render::fillRound(dc, D2D1::RectF(card.left - k * 2 * s, card.top - k * s, card.right + k * 2 * s, card.bottom + k * 3 * s),
                          radius + k * 2 * s, render::color(RGB(0, 0, 0), .05f));
    render::fillRound(dc, card, radius, render::color(theme.bg, .96f));
    render::strokeRound(dc, D2D1::RectF(card.left + .5f, card.top + .5f, card.right - .5f, card.bottom - .5f), radius,
                        render::color(theme.fg, .10f), 1.f);
    render::fillRound(dc, D2D1::RectF(card.left + 14 * s, card.top + 16 * s, card.left + 17 * s, card.top + 36 * s), 1.5f * s,
                      render::color(theme.accent));
    RECT title{(LONG)(card.left + 26 * s), (LONG)(card.top + 12 * s), (LONG)(card.right - 44 * s), (LONG)(card.top + 40 * s)};
    RECT body{(LONG)(card.left + 16 * s), (LONG)(card.top + 46 * s), (LONG)(card.right - 16 * s), (LONG)(card.bottom - 12 * s)};
    render::text(dc, write, notices.front().title, title, face, 14 * s, DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(theme.fg));
    render::paragraph(dc, write, notices.front().text, body, face, 13 * s, DWRITE_FONT_WEIGHT_NORMAL,
                      render::color(theme.fg, .8f));
    // Close glyph, highlighted under the cursor.
    float cx = card.right - 24 * s, cy = card.top + 24 * s, arm = 5 * s;
    if (closeHover) render::fillRound(dc, D2D1::RectF(cx - 13 * s, cy - 13 * s, cx + 13 * s, cy + 13 * s), 7 * s,
                                      render::color(theme.fg, .10f));
    ID2D1SolidColorBrush* brush = nullptr;
    dc->CreateSolidColorBrush(render::color(theme.fg, closeHover ? .95f : .6f), &brush);
    if (brush) {
        dc->DrawLine(D2D1::Point2F(cx - arm, cy - arm), D2D1::Point2F(cx + arm, cy + arm), brush, 1.5f * s);
        dc->DrawLine(D2D1::Point2F(cx - arm, cy + arm), D2D1::Point2F(cx + arm, cy - arm), brush, 1.5f * s);
    }
    render::release(brush);
    balloonSurface.end();
    if (!balloonSurface.ok()) dropBitmaps();
    return true;
}
static LRESULT CALLBACK balloonProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    switch (m) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            auto dc = BeginPaint(w, &ps);
            if (drawBalloon()) {
                EndPaint(w, &ps);
                return 0;
            }
            RECT r;
            GetClientRect(w, &r);
            FillRect(dc, &r, theme.brush);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, theme.fg);
            auto old = SelectObject(dc, theme.font);
            if (!notices.empty()) {
                RECT title{16, 12, r.right - 42, 42}, body{16, 48, r.right - 16, r.bottom - 12};
                DrawTextW(dc, notices.front().title.c_str(), -1, &title, DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
                DrawTextW(dc, notices.front().text.c_str(), -1, &body, DT_WORDBREAK | DT_END_ELLIPSIS | DT_NOPREFIX);
            }
            RECT close{r.right - 36, 8, r.right - 8, 36};
            DrawTextW(dc, L"×", 1, &close, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(dc, old);
            EndPaint(w, &ps);
            return 0;
        }
        case WM_LBUTTONUP: {
            RECT zone = closeZone(w);
            POINT pt{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            dismissNotice(PtInRect(&zone, pt) ? NIN_BALLOONHIDE : NIN_BALLOONUSERCLICK);
            return 0;
        }
        case WM_MOUSEMOVE: {
            RECT zone = closeZone(w);
            POINT pt{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            bool over = PtInRect(&zone, pt) != 0;
            if (over != closeHover) {
                closeHover = over;
                InvalidateRect(w, nullptr, FALSE);
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            if (closeHover) {
                closeHover = false;
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        case WM_ERASEBKGND: return balloonDirect ? 1 : DefWindowProcW(w, m, a, b);
        case WM_TIMER:
            if (a == 1) {
                dismissNotice(NIN_BALLOONTIMEOUT);
                return 0;
            }
            break;
        case WM_CLOSE: dismissNotice(NIN_BALLOONHIDE); return 0;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    }
    return DefWindowProcW(w, m, a, b);
}
static bool same(const Icon& a, const WireIcon& b) {
    return (b.flags & NIF_GUID) ? a.byGuid && IsEqualGUID(a.guid, b.guid)
                                : a.owner == (HWND)(UINT_PTR)b.window && a.id == b.id;
}
static void position() {
    if (!tray) return;
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi);
    cell = MulDiv(30, GetDpiForWindow(tray), 96);
    int count = 0;
    for (auto& i : icons)
        if (!i.hidden) ++count;
    int width = std::max(cell, cell * count);
    RECT target{mi.rcWork.right - width - 12, mi.rcWork.bottom - cell - 12, 0, 0};
    target.right = target.left + width;
    target.bottom = target.top + cell;
    if (panelEnabled) {
        UINT dpi = GetDpiForWindow(tray);
        // Inside the floating bar, left of the clock (see panel_layout.hpp).
        int bar = MulDiv(panelHeight, dpi, 96), margin = MulDiv(panelMargin, dpi, 96);
        int band = bar + 2 * margin;
        target = {mi.rcMonitor.right - panel::trayInset(panelMargin, (int)dpi) - width,
                  (panelBottom ? mi.rcMonitor.bottom - band : mi.rcMonitor.top) + margin, 0, 0};
        target.right = target.left + width;
        target.bottom = target.top + bar;
    }
    SetWindowPos(tray, HWND_TOPMOST, target.left, target.top, target.right - target.left, target.bottom - target.top,
                 SWP_NOACTIVATE);
    bool covered = fullscreenForeground(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY)) != nullptr;
    ShowWindow(tray, count && !covered ? SW_SHOWNOACTIVATE : SW_HIDE);
    InvalidateRect(tray, nullptr, FALSE);
    // Let the panel shrink its task area when the tray footprint changes.
    if (!EqualRect(&target, &lastTray) || lastVisible != (count != 0)) {
        lastTray = target;
        lastVisible = count != 0;
        PostMessageW(host.window, EV_REFRESH, 0, 0);
    }
}
static bool receive(DWORD message, const WireIcon& n) {
    if (n.size < 24) return false;
    auto it = std::find_if(icons.begin(), icons.end(), [&](auto& i) { return same(i, n); });
    if (message == NIM_DELETE) {
        if (it != icons.end()) {
            cancelNotices(*it);
            if (it->image) DestroyIcon(it->image);
            releaseBitmap(*it);
            icons.erase(it);
        }
        position();
        return true;
    }
    if (message == NIM_ADD && it == icons.end()) {
        if (!IsWindow((HWND)(UINT_PTR)n.window) || icons.size() >= 256) return false;
        Icon i{};
        i.owner = (HWND)(UINT_PTR)n.window;
        i.id = n.id;
        i.byGuid = (n.flags & NIF_GUID) != 0;
        i.guid = n.guid;
        icons.push_back(i);
        it = icons.end() - 1;
    }
    if (it == icons.end()) return false;
    if (message == NIM_SETVERSION) {
        it->version = n.version;
        return true;
    }
    if (message == NIM_SETFOCUS) {
        SetForegroundWindow(tray);
        return true;
    }
    if (message != NIM_ADD && message != NIM_MODIFY) return false;
    if (n.flags & NIF_MESSAGE) it->callback = n.callback;
    if (n.flags & NIF_ICON) {
        if (it->image) DestroyIcon(it->image);
        it->image = CopyIcon((HICON)(UINT_PTR)n.icon);
        releaseBitmap(*it);
    }
    if (n.flags & NIF_TIP) it->tip = std::wstring(n.tip, wcsnlen(n.tip, 128));
    if (n.flags & NIF_STATE)
        it->hidden = (((it->hidden ? NIS_HIDDEN : 0) & ~n.stateMask) | (n.state & n.stateMask)) & NIS_HIDDEN;
    position();
    if (n.flags & NIF_INFO) receiveNotice(*it, n);
    return true;
}
static Icon* at(int x) {
    int j = 0;
    for (auto& i : icons)
        if (!i.hidden) {
            if (x >= j * cell && x < (j + 1) * cell) return &i;
            ++j;
        }
    return nullptr;
}
static void callback(Icon& i, UINT event) {
    if (!IsWindow(i.owner) || !i.callback) return;
    POINT pt;
    GetCursorPos(&pt);
    AllowSetForegroundWindow(ASFW_ANY);
    if (i.version >= NOTIFYICON_VERSION_4)
        PostMessageW(i.owner, i.callback, MAKEWPARAM(pt.x, pt.y), MAKELPARAM(event, i.id));
    else
        PostMessageW(i.owner, i.callback, i.id, event);
}
// Icons float inside the panel bar: only the hovered one gets a soft highlight pill.
static bool drawTray() {
    if (!trayDirect) return false;
    auto dc = acquire(traySurface, tray);
    if (!dc) return false;
    RECT r;
    GetClientRect(tray, &r);
    float s = GetDpiForWindow(tray) / 96.f;
    int size = std::max(16, (int)(20 * s + .5f)), j = 0;
    for (auto& i : icons) {
        if (i.hidden) continue;
        float left = (float)(j * cell), top = (float)r.top;
        auto slot = D2D1::RectF(left + 2 * s, top + (r.bottom - r.top - (cell - 4 * s)) / 2, left + cell - 2 * s,
                                top + (r.bottom - r.top + (cell - 4 * s)) / 2);
        if (j == hover) render::fillRound(dc, slot, 8 * s, render::color(theme.fg, .12f));
        if (auto bitmap = iconBitmap(dc, i, size)) {
            float x = left + (cell - size) / 2.f, y = top + (r.bottom - r.top - size) / 2.f;
            dc->DrawBitmap(bitmap, D2D1::RectF(x, y, x + size, y + size), 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        }
        ++j;
    }
    traySurface.end();
    if (!traySurface.ok()) dropBitmaps();
    return true;
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == WM_COPYDATA) {
        auto data = (COPYDATASTRUCT*)b;
        if (!data || !data->lpData || data->cbData > 65536) return FALSE;
        if (data->dwData == 3) {
            if (data->cbData < sizeof(WireIdentifier)) return FALSE;
            WireIdentifier id{};
            memcpy(&id, data->lpData, sizeof(id));
            if (id.message != 1 && id.message != 2) return FALSE;
            RECT r;
            GetWindowRect(tray, &r);
            int index = 0;
            GUID empty{};
            for (auto& icon : icons) {
                bool match = (!IsEqualGUID(id.guid, empty) && icon.byGuid && IsEqualGUID(icon.guid, id.guid)) ||
                             (icon.owner == (HWND)(UINT_PTR)id.window && icon.id == id.id);
                if (match) {
                    if (icon.hidden) return FALSE;
                    int left = r.left + index * cell;
                    return id.message == 1 ? MAKELPARAM(left, r.top) : MAKELPARAM(left + cell, r.top + cell);
                }
                if (!icon.hidden) ++index;
            }
            return FALSE;
        }
        if (data->dwData != 1 || data->cbData < 8 + 24) return FALSE;
        WirePacket p{};
        memcpy(&p, data->lpData, std::min((size_t)data->cbData, sizeof(p)));
        if (p.icon.size > sizeof(WireIcon) || data->cbData < 8 + std::min(p.icon.size, (DWORD)sizeof(WireIcon)))
            return FALSE;
        return receive(p.message, p.icon);
    }
    switch (m) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            auto dc = BeginPaint(w, &ps);
            if (drawTray()) {
                EndPaint(w, &ps);
                return 0;
            }
            RECT r;
            GetClientRect(w, &r);
            FillRect(dc, &r, theme.brush);
            int j = 0;
            for (auto& i : icons)
                if (!i.hidden) {
                    if (i.image)
                        DrawIconEx(dc, j * cell + (cell - 20) / 2, (r.bottom - 20) / 2, i.image, 20, 20, 0, nullptr,
                                   DI_NORMAL);
                    ++j;
                }
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_MOUSELEAVE:
            if (hover >= 0) {
                hover = -1;
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        case WM_MOUSEMOVE: {
            int index = GET_X_LPARAM(b) >= 0 ? GET_X_LPARAM(b) / std::max(1, cell) : -1;
            if (!at(GET_X_LPARAM(b))) index = -1;
            if (index != hover) {
                hover = index;
                InvalidateRect(w, nullptr, FALSE);
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            if (auto i = at(GET_X_LPARAM(b))) {
                callback(*i, WM_MOUSEMOVE);
                TOOLINFOW tool{sizeof(tool)};
                tool.hwnd = w;
                tool.uId = 1;
                tool.lpszText = (LPWSTR)i->tip.c_str();
                SendMessageW(tooltip, TTM_UPDATETIPTEXTW, 0, (LPARAM)&tool);
            }
            MSG msg{w, m, a, b};
            SendMessageW(tooltip, TTM_RELAYEVENT, 0, (LPARAM)&msg);
            return 0;
        }
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case WM_LBUTTONDBLCLK:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP: {
            if (auto i = at(GET_X_LPARAM(b))) {
                if (i->version >= NOTIFYICON_VERSION_4) {
                    if (m == WM_LBUTTONUP)
                        callback(*i, NIN_SELECT);
                    else if (m == WM_RBUTTONUP)
                        callback(*i, WM_CONTEXTMENU);
                    else if (m == WM_LBUTTONDBLCLK)
                        callback(*i, m);
                } else
                    callback(*i, m);
            }
            return 0;
        }
        case WM_DISPLAYCHANGE:
        case WM_SETTINGCHANGE: position(); return 0;
        case WM_CLOSE: return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
extern "C" __declspec(dllexport) BOOL Start(const Host* h) {
    if (!compatibleHost()) return FALSE;
    host = *h;
    // Never impersonate or hijack Explorer's notification area during preview.
    if (!h->shell || FindWindowW(L"Shell_TrayWnd", nullptr)) return TRUE;
    theme.init(h->config);
    loadLayout();
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_WIN95_CLASSES};
    InitCommonControlsEx(&controls);
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"Shell_TrayWnd";
    wc.style = CS_DBLCLKS;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (!RegisterClassW(&wc)) {
        startupLog(host, (L"Tray: RegisterClass failed error=" + std::to_wstring(GetLastError())).c_str());
        return FALSE;
    }
    // Composition windows have no redirection bitmap, so they are only used when Direct2D can draw.
    trayDirect = balloonDirect = device.ready();
    DWORD composition = trayDirect ? WS_EX_NOREDIRECTIONBITMAP : 0;
    tray = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | composition, wc.lpszClassName,
                           L"AetherUI Tray", WS_POPUP, 0, 0, 30, 30, nullptr, nullptr, wc.hInstance, nullptr);
    if (!tray) {
        startupLog(host, (L"Tray: CreateWindow failed error=" + std::to_wstring(GetLastError())).c_str());
        return FALSE;
    }
    wc.lpszClassName = L"TrayNotifyWnd";
    RegisterClassW(&wc);
    notify = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD, 0, 0, 1, 1, tray, nullptr, wc.hInstance, nullptr);
    tooltip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP, 0, 0, 0, 0, tray,
                              nullptr, wc.hInstance, nullptr);
    wc.lpszClassName = L"AetherUI.Notification";
    wc.lpfnWndProc = balloonProc;
    RegisterClassW(&wc);
    balloon = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | composition, wc.lpszClassName, L"",
                              WS_POPUP | (balloonDirect ? 0 : WS_BORDER), 0, 0, 380, 180, nullptr, nullptr, wc.hInstance,
                              nullptr);
    TOOLINFOW tool{sizeof(tool)};
    tool.hwnd = tray;
    tool.uId = 1;
    tool.rect = {0, 0, 10000, 100};
    tool.lpszText = (LPWSTR)L"";
    SendMessageW(tooltip, TTM_ADDTOOLW, 0, (LPARAM)&tool);
    ChangeWindowMessageFilterEx(tray, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
    DWORD_PTR result;
    SendMessageTimeoutW(HWND_BROADCAST, RegisterWindowMessageW(L"TaskbarCreated"), 0, 0, SMTO_ABORTIFHUNG, 1000,
                        &result);
    return TRUE;
}
extern "C" __declspec(dllexport) void Event(UINT m, WPARAM, LPARAM) {
    Activity active(host);
    if (m == EV_CONFIG && tray) {
        loadLayout();
        theme.free();
        theme.init(host.config);
        position();
        if (balloon) InvalidateRect(balloon, nullptr, TRUE);
    }
    if (m == EV_REFRESH && tray) {
        if (noticeVisible && !notices.empty() && !IsWindow(notices.front().source.owner))
            dismissNotice(NIN_BALLOONHIDE);
        icons.erase(std::remove_if(icons.begin(), icons.end(),
                                   [](auto& i) {
                                       if (IsWindow(i.owner)) return false;
                                       if (i.image) DestroyIcon(i.image);
                                       releaseBitmap(i);
                                       return true;
                                   }),
                    icons.end());
        position();
        showNotice();
    }
}
extern "C" __declspec(dllexport) void Stop() {
    Activity active(host);
    if (noticeVisible && !notices.empty()) callback(notices.front().source, NIN_BALLOONHIDE);
    notices.clear();
    noticeVisible = false;
    for (auto& i : icons) {
        if (i.image) DestroyIcon(i.image);
        releaseBitmap(i);
    }
    icons.clear();
    if (tray) {
        if (balloon) DestroyWindow(balloon);
        balloon = nullptr;
        DestroyWindow(tooltip);
        DestroyWindow(notify);
        DestroyWindow(tray);
        tray = notify = tooltip = nullptr;
        UnregisterClassW(L"Shell_TrayWnd", GetModuleHandleW(nullptr));
        UnregisterClassW(L"TrayNotifyWnd", GetModuleHandleW(nullptr));
        UnregisterClassW(L"AetherUI.Notification", GetModuleHandleW(nullptr));
    }
    traySurface.detach();
    balloonSurface.detach();
    bitmapOwner = nullptr;
    hover = -1;
    device.reset();
    device.failed = false;
    theme.free();
}
