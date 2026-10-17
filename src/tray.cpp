#include "common.hpp"
#include "render.hpp"
#include "icon_pixels.hpp"
#include "tray_layout.hpp"
#include "taskbar.hpp"
#include <cmath>
#include "panel_layout.hpp"
#include <commctrl.h>
#include <cstring>
#include <map>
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
    std::wstring exe; // lower-case name of the owner process
    std::wstring key; // "exe#id": identifies one icon for pinning, ordering and renaming
    // Direct2D copy of `image` for the current device and size; owned by the icons list only.
    ID2D1Bitmap* bitmap = nullptr;
    int bitmapSize = 0;
    float appear = 0.f; // 0..1 entrance progress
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
static bool takeover = false;
// Tray drawer: icons that are not pinned live in a popup opened by a chevron on the panel (like a Linux tray).
static bool collapse = false;
static std::vector<std::wstring> pinned, order;
static std::map<std::wstring, std::wstring> names; // icon key -> user chosen name
static int popupOpacity = 92;                     // notification and drawer card, percent
static HWND drawer = nullptr;
static render::Surface drawerSurface;
static bool drawerOpen = false;
static int drawerHover = -1;
// Animation state, advanced by one timer on the tray window while anything is moving.
static float drawerT = 0.f, noticeT = 1.f, slotAmt[260]{}, drawerAmt[256]{};
static bool drawerAbove = false, animRunning = false;
static ULONGLONG lastTick = 0;
constexpr UINT_PTR AnimTimer = 100;
static float ease(float t) {
    t = std::clamp(t, 0.f, 1.f);
    return 1.f - (1.f - t) * (1.f - t) * (1.f - t);
}
static void kick() {
    if (animRunning || !tray) return;
    animRunning = true;
    lastTick = GetTickCount64();
    SetTimer(tray, AnimTimer, 15, nullptr);
}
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
    collapse = GetPrivateProfileIntW(L"tray", L"collapse", 0, host.config) != 0;
    pinned = traylayout::parse(ini(host.config, L"tray", L"pinned", L""));
    order = traylayout::parse(ini(host.config, L"tray", L"order", L""));
    popupOpacity = number(host.config, L"appearance", L"popupOpacity", 92, 40, 100);
    // [trayNames] holds "exe#id=Custom name" lines.
    names.clear();
    std::vector<wchar_t> section(32768);
    DWORD size = GetPrivateProfileSectionW(L"trayNames", section.data(), (DWORD)section.size(), host.config);
    for (size_t p = 0; p < size && section[p];) {
        std::wstring line = section.data() + p;
        p += line.size() + 1;
        auto eq = line.find(L'=');
        if (eq != std::wstring::npos && eq + 1 < line.size()) names[traylayout::lower(line.substr(0, eq))] = line.substr(eq + 1);
    }
}
// What the user sees for an icon: the chosen name, else the application's tooltip.
static std::wstring displayName(const Icon& i) {
    auto it = names.find(i.key);
    return it != names.end() ? it->second : i.tip;
}
static void sortIcons() {
    std::stable_sort(icons.begin(), icons.end(),
                     [](const Icon& a, const Icon& b) { return traylayout::rank(order, a.key) < traylayout::rank(order, b.key); });
}
static std::wstring exeOf(HWND window) {
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    auto process = pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : nullptr;
    if (!process) return L"";
    wchar_t image[32768]{};
    DWORD size = 32768;
    std::wstring name;
    if (QueryFullProcessImageNameW(process, 0, image, &size)) {
        name = image;
        auto slash = name.find_last_of(L"\\/");
        if (slash != std::wstring::npos) name.erase(0, slash + 1);
    }
    CloseHandle(process);
    return traylayout::lower(name);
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
    noticeT = 0.f;
    kick();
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
    // Entrance: the card fades in while sliding a little from the screen edge.
    float shown = ease(noticeT);
    dc->SetTransform(D2D1::Matrix3x2F::Translation(28 * s * (1 - shown), 0));
    dc->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                         D2D1::IdentityMatrix(), shown),
                  nullptr);
    // Soft shadow: a few widening translucent outlines under the card.
    for (int k = 4; k >= 1; --k)
        render::fillRound(dc, D2D1::RectF(card.left - k * 2 * s, card.top - k * s, card.right + k * 2 * s, card.bottom + k * 3 * s),
                          radius + k * 2 * s, render::color(RGB(0, 0, 0), .05f));
    render::fillRound(dc, card, radius, render::color(theme.bg, popupOpacity / 100.f));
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
    dc->PopLayer();
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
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
// The drawer needs Direct2D; without it every icon stays on the panel.
static bool collapsing() {
    return collapse && trayDirect;
}
static bool inDrawerIcon(const Icon& i) {
    return traylayout::inDrawerKey(collapsing(), i.hidden, pinned, i.exe, i.key);
}
static bool hasChevron() {
    return std::any_of(icons.begin(), icons.end(), [](const Icon& i) { return inDrawerIcon(i); });
}
static void closeDrawer();
static void position() {
    if (!tray) return;
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi);
    cell = MulDiv(30, GetDpiForWindow(tray), 96);
    // Slot 0 is the chevron when some icons sit in the drawer, then the pinned icons follow.
    int count = hasChevron() ? 1 : 0;
    for (auto& i : icons)
        if (!i.hidden && !inDrawerIcon(i)) ++count;
    if (drawerOpen && !hasChevron()) closeDrawer();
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
    // Keep the tray directly above the panel bar, but never above an app's menu that is open over the panel:
    // only reorder when a panel window has ended up above the tray.
    HWND insertAfter = nullptr;
    for (HWND panelWindow = FindWindowW(L"AetherUI.Panel", nullptr); panelWindow;
         panelWindow = FindWindowExW(nullptr, panelWindow, L"AetherUI.Panel", nullptr)) {
        bool above = false;
        for (HWND w = GetWindow(tray, GW_HWNDPREV); w && !above; w = GetWindow(w, GW_HWNDPREV)) above = w == panelWindow;
        if (above) {
            auto beforePanel = GetWindow(panelWindow, GW_HWNDPREV);
            insertAfter = beforePanel ? beforePanel : HWND_TOPMOST;
        }
    }
    SetWindowPos(tray, nullptr, target.left, target.top, target.right - target.left, target.bottom - target.top,
                 SWP_NOACTIVATE | SWP_NOZORDER);
    if (insertAfter) SetWindowPos(tray, insertAfter, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    // Hidden while a fullscreen game covers the monitor, and whenever the panel it lives in is hidden.
    bool covered = fullscreenForeground(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY)) != nullptr;
    if (panelEnabled)
        if (auto panelWindow = FindWindowW(L"AetherUI.Panel", nullptr)) covered = covered || !IsWindowVisible(panelWindow);
    ShowWindow(tray, count && !covered ? SW_SHOWNOACTIVATE : SW_HIDE);
    InvalidateRect(tray, nullptr, FALSE);
    // Let the panel shrink its task area when the tray footprint changes.
    if (!EqualRect(&target, &lastTray) || lastVisible != (count != 0)) {
        lastTray = target;
        lastVisible = count != 0;
        // Repaint the panel right away so its layout follows the new tray width instead of lagging a refresh behind.
        for (HWND panelWindow = FindWindowW(L"AetherUI.Panel", nullptr); panelWindow;
             panelWindow = FindWindowExW(nullptr, panelWindow, L"AetherUI.Panel", nullptr))
            InvalidateRect(panelWindow, nullptr, FALSE);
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
        i.exe = exeOf(i.owner);
        if (i.byGuid) {
            wchar_t text[64]{};
            StringFromGUID2(i.guid, text, 64);
            i.key = traylayout::key(i.exe, text);
        } else
            i.key = traylayout::key(i.exe, std::to_wstring(i.id));
        icons.push_back(i);
        sortIcons();
        it = std::find_if(icons.begin(), icons.end(), [&](auto& x) { return same(x, n); });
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
static bool onChevron(int x) {
    return hasChevron() && x >= 0 && x < cell;
}
// Pinned icon under panel x coordinate `x` (the chevron slot is not an icon).
static Icon* at(int x) {
    if (x < 0) return nullptr;
    int j = hasChevron() ? 1 : 0;
    for (auto& i : icons)
        if (!i.hidden && !inDrawerIcon(i)) {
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
// Delivers a mouse message on an icon the way Windows does for the legacy and version 4 protocols.
static void forward(Icon& i, UINT m) {
    if (i.version >= NOTIFYICON_VERSION_4) {
        if (m == WM_LBUTTONUP)
            callback(i, NIN_SELECT);
        else if (m == WM_RBUTTONUP)
            callback(i, WM_CONTEXTMENU);
        else if (m == WM_LBUTTONDBLCLK)
            callback(i, m);
    } else
        callback(i, m);
}
// Starts the closing animation; the window is hidden once it has faded out (see stepAnimations).
static void closeDrawer() {
    if (!drawer || !drawerOpen) return;
    drawerOpen = false;
    drawerHover = -1;
    if (tray) InvalidateRect(tray, nullptr, FALSE);
    kick();
}
static void hideDrawerNow() {
    drawerOpen = false;
    drawerT = 0.f;
    drawerHover = -1;
    if (drawer) {
        KillTimer(drawer, 1);
        ShowWindow(drawer, SW_HIDE);
    }
}
static void togglePin(Icon& icon) {
    if (!traylayout::toggleKey(pinned, icon.exe, icon.key)) return;
    WritePrivateProfileStringW(L"tray", L"pinned", traylayout::join(pinned).c_str(), host.config);
    closeDrawer();
    position();
}
// Ctrl+left / Ctrl+right click moves an icon one step towards the front / back of its strip (panel or drawer).
static void moveIcon(const Icon& icon, int delta) {
    bool inDrawer = inDrawerIcon(icon);
    std::vector<std::wstring> all, group;
    for (auto& i : icons) {
        all.push_back(i.key);
        if (!i.hidden && inDrawerIcon(i) == inDrawer) group.push_back(i.key);
    }
    if (!traylayout::move(all, group, icon.key, delta)) return;
    order = all;
    WritePrivateProfileStringW(L"tray", L"order", traylayout::join(order).c_str(), host.config);
    sortIcons();
    position();
    if (drawer && IsWindowVisible(drawer)) InvalidateRect(drawer, nullptr, FALSE);
}
// Alt+middle click renames an icon: a small box with one edit field; Enter saves (empty restores the tooltip), Esc cancels.
static HWND renameBox = nullptr, renameEdit = nullptr;
static std::wstring renameKey;
static WNDPROC renameBase = nullptr;
static void closeRename(bool commit) {
    if (!renameBox) return;
    if (commit) {
        auto value = title(renameEdit);
        while (!value.empty() && iswspace(value.back())) value.pop_back();
        while (!value.empty() && iswspace(value.front())) value.erase(value.begin());
        WritePrivateProfileStringW(L"trayNames", renameKey.c_str(), value.empty() ? nullptr : value.c_str(), host.config);
        if (value.empty())
            names.erase(renameKey);
        else
            names[renameKey] = value;
    }
    auto box = renameBox;
    renameBox = renameEdit = nullptr;
    DestroyWindow(box);
}
static LRESULT CALLBACK renameEditProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == WM_KEYDOWN && (a == VK_RETURN || a == VK_ESCAPE)) {
        closeRename(a == VK_RETURN);
        return 0;
    }
    if (m == WM_CHAR && (a == VK_RETURN || a == VK_ESCAPE)) return 0;
    // Clicking elsewhere cancels; closing is posted so the edit is not destroyed inside its own focus change.
    if (m == WM_KILLFOCUS && renameBox) PostMessageW(renameBox, WM_APP, 0, 0);
    return CallWindowProcW(renameBase, w, m, a, b);
}
static LRESULT CALLBACK renameProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == WM_APP) {
        if (w == renameBox) closeRename(false);
        return 0;
    }
    if (m == WM_CTLCOLOREDIT) {
        SetTextColor((HDC)a, theme.fg);
        SetBkColor((HDC)a, theme.bg);
        return (LRESULT)theme.brush;
    }
    if (m == WM_ERASEBKGND) {
        RECT r;
        GetClientRect(w, &r);
        FillRect((HDC)a, &r, theme.brush);
        return 1;
    }
    return DefWindowProcW(w, m, a, b);
}
static void openRename(const Icon& icon) {
    closeRename(false);
    POINT pt;
    GetCursorPos(&pt);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &mi);
    UINT dpi = GetDpiForWindow(tray);
    int width = MulDiv(260, dpi, 96), height = MulDiv(36, dpi, 96), pad = MulDiv(6, dpi, 96);
    int x = std::clamp((int)pt.x - width / 2, (int)mi.rcWork.left, (int)mi.rcWork.right - width);
    int y = pt.y > (mi.rcMonitor.top + mi.rcMonitor.bottom) / 2 ? (int)pt.y - height - MulDiv(24, dpi, 96)
                                                                : (int)pt.y + MulDiv(24, dpi, 96);
    renameKey = icon.key;
    renameBox = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"AetherUI.TrayRename", L"", WS_POPUP | WS_BORDER, x, y,
                                width, height, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!renameBox) return;
    renameEdit = CreateWindowExW(0, L"EDIT", displayName(icon).c_str(), WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, pad,
                                 (height - MulDiv(20, dpi, 96)) / 2 - 1, width - 2 * pad - 2, MulDiv(20, dpi, 96), renameBox,
                                 nullptr, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(renameEdit, WM_SETFONT, (WPARAM)theme.font, TRUE);
    SendMessageW(renameEdit, EM_SETLIMITTEXT, 64, 0);
    auto previous = (WNDPROC)SetWindowLongPtrW(renameEdit, GWLP_WNDPROC, (LONG_PTR)renameEditProc);
    if (!renameBase) renameBase = previous;
    ShowWindow(renameBox, SW_SHOW);
    AllowSetForegroundWindow(ASFW_ANY);
    SetForegroundWindow(renameBox);
    SetFocus(renameEdit);
    SendMessageW(renameEdit, EM_SETSEL, 0, -1);
}
// Click with a modifier on an icon: Ctrl reorders, Alt+middle renames. True when the click was consumed.
static bool modifierClick(Icon& icon, UINT m) {
    bool ctrl = GetKeyState(VK_CONTROL) < 0, alt = GetKeyState(VK_MENU) < 0;
    if (ctrl && (m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN || m == WM_LBUTTONDBLCLK)) return true;
    if (ctrl && m == WM_LBUTTONUP) {
        moveIcon(icon, -1);
        return true;
    }
    if (ctrl && m == WM_RBUTTONUP) {
        moveIcon(icon, 1);
        return true;
    }
    if (alt && m == WM_MBUTTONDOWN) return true;
    if (alt && m == WM_MBUTTONUP) {
        openRename(icon);
        return true;
    }
    return false;
}
static std::vector<Icon*> drawerIcons() {
    std::vector<Icon*> list;
    for (auto& i : icons)
        if (inDrawerIcon(i)) list.push_back(&i);
    return list;
}
struct DrawerMetrics {
    float s, margin, pad, caption;
    int columns, rows;
};
static DrawerMetrics drawerMetrics(int count) {
    DrawerMetrics d{};
    d.s = GetDpiForWindow(tray) / 96.f;
    d.margin = 10 * d.s;
    d.pad = 8 * d.s;
    d.caption = 24 * d.s;
    auto g = traylayout::grid(count);
    d.columns = std::max(1, g.columns);
    d.rows = g.rows;
    return d;
}
// Icon index under client point (x, y) of the drawer window, or -1.
static int drawerHit(int x, int y) {
    auto list = drawerIcons();
    auto d = drawerMetrics((int)list.size());
    float fx = x - d.margin - d.pad, fy = y - d.margin - d.pad;
    if (fx < 0 || fy < 0) return -1;
    int column = (int)(fx / cell), row = (int)(fy / cell);
    int index = row * d.columns + column;
    return column < d.columns && row < d.rows && index < (int)list.size() ? index : -1;
}
static void openDrawer() {
    auto list = drawerIcons();
    if (!drawer || !tray || list.empty()) return;
    auto d = drawerMetrics((int)list.size());
    // At least 8 cells wide so the caption with the shortcuts stays readable for a handful of icons.
    int cardWidth = (int)(std::max(d.columns, 8) * cell + 2 * d.pad), cardHeight = (int)(d.rows * cell + 2 * d.pad + d.caption);
    int m = (int)d.margin;
    RECT bar;
    GetWindowRect(tray, &bar);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(tray, MONITOR_DEFAULTTOPRIMARY), &mi);
    int x = std::min((int)bar.left, (int)mi.rcMonitor.right - cardWidth - 8);
    bool above = bar.top > (mi.rcMonitor.top + mi.rcMonitor.bottom) / 2;
    drawerAbove = above;
    int y = above ? bar.top - cardHeight - (int)(6 * d.s) : bar.bottom + (int)(6 * d.s);
    SetWindowPos(drawer, HWND_TOPMOST, x - m, y - m, cardWidth + 2 * m, cardHeight + 2 * m, SWP_NOACTIVATE);
    drawerOpen = true;
    drawerHover = -1;
    std::fill(std::begin(drawerAmt), std::end(drawerAmt), 0.f);
    ShowWindow(drawer, SW_SHOWNOACTIVATE);
    InvalidateRect(drawer, nullptr, FALSE);
    SetTimer(drawer, 1, 100, nullptr);
    InvalidateRect(tray, nullptr, FALSE);
    kick();
}
static void toggleDrawer() {
    if (drawerOpen)
        closeDrawer();
    else
        openDrawer();
}
static bool drawDrawer() {
    if (!trayDirect || drawerT <= 0.001f) return false;
    auto dc = acquire(drawerSurface, drawer);
    if (!dc) return false;
    auto list = drawerIcons();
    auto d = drawerMetrics((int)list.size());
    float s = d.s, margin = d.margin, pad = d.pad;
    RECT r;
    GetClientRect(drawer, &r);
    float radius = 12 * s;
    auto card = D2D1::RectF(margin, margin, r.right - margin, r.bottom - margin);
    // The card fades in, grows slightly from the panel edge and slides away from it.
    float shown = ease(drawerT);
    float edgeY = drawerAbove ? card.bottom : card.top, centerX = (card.left + card.right) / 2;
    float slide = (drawerAbove ? 1.f : -1.f) * (1 - shown) * 10 * s;
    dc->SetTransform(D2D1::Matrix3x2F::Scale(.94f + .06f * shown, .94f + .06f * shown, D2D1::Point2F(centerX, edgeY)) *
                     D2D1::Matrix3x2F::Translation(0, slide));
    dc->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                         D2D1::IdentityMatrix(), shown),
                  nullptr);
    for (int k = 4; k >= 1; --k)
        render::fillRound(dc, D2D1::RectF(card.left - k * 2 * s, card.top - k * s, card.right + k * 2 * s, card.bottom + k * 3 * s),
                          radius + k * 2 * s, render::color(RGB(0, 0, 0), .05f));
    render::fillRound(dc, card, radius, render::color(theme.bg, popupOpacity / 100.f));
    render::strokeRound(dc, D2D1::RectF(card.left + .5f, card.top + .5f, card.right - .5f, card.bottom - .5f), radius,
                        render::color(theme.fg, .10f), 1.f);
    int size = std::max(16, (int)(20 * s + .5f));
    for (size_t k = 0; k < list.size(); ++k) {
        float x = margin + pad + (k % d.columns) * (float)cell, y = margin + pad + (k / d.columns) * (float)cell;
        // Icons pop in one after another; the hovered one swells a little.
        float entrance = ease((drawerT - .08f * (float)k) / .55f), amount = k < 256 ? drawerAmt[k] : 0.f;
        if (amount > .01f)
            render::fillRound(dc, D2D1::RectF(x + 2 * s, y + 2 * s, x + cell - 2 * s, y + cell - 2 * s), 8 * s,
                              render::color(theme.fg, .12f * amount));
        if (auto bitmap = iconBitmap(dc, *list[k], size)) {
            float scale = (.55f + .45f * entrance) * (1.f + .12f * amount), half = size * scale / 2;
            float cx = x + cell / 2.f, cy = y + cell / 2.f + (1 - entrance) * 6 * s;
            dc->DrawBitmap(bitmap, D2D1::RectF(cx - half, cy - half, cx + half, cy + half), entrance,
                           D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        }
    }
    // Caption: tooltip of the hovered icon, otherwise how to pin.
    std::wstring hint = drawerHover >= 0 && drawerHover < (int)list.size() && !displayName(*list[drawerHover]).empty()
                            ? displayName(*list[drawerHover])
                            : L"СКМ — закрепить · Ctrl+клик — порядок";
    RECT box{(LONG)(card.left + pad + 2 * s), (LONG)(card.bottom - d.caption - pad / 2), (LONG)(card.right - pad),
             (LONG)(card.bottom - pad / 2)};
    render::text(dc, device.write, hint, box, fontFace.c_str(), 12 * s, DWRITE_FONT_WEIGHT_NORMAL,
                 render::color(theme.fg, .6f));
    dc->PopLayer();
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
    drawerSurface.end();
    if (!drawerSurface.ok()) dropBitmaps();
    return true;
}
static LRESULT CALLBACK drawerProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    switch (m) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            drawDrawer();
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_MOUSEMOVE: {
            if (!drawerOpen) return 0;
            int index = drawerHit(GET_X_LPARAM(b), GET_Y_LPARAM(b));
            if (index != drawerHover) {
                drawerHover = index;
                kick();
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            if (drawerHover >= 0) {
                drawerHover = -1;
                kick();
            }
            return 0;
        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
        case WM_MBUTTONUP: {
            if (!drawerOpen) return 0;
            int index = drawerHit(GET_X_LPARAM(b), GET_Y_LPARAM(b));
            auto list = drawerIcons();
            if (index >= 0 && index < (int)list.size()) {
                if (modifierClick(*list[index], m)) return 0;
                if (m == WM_MBUTTONUP)
                    togglePin(*list[index]);
                else {
                    forward(*list[index], m);
                    closeDrawer();
                }
            }
            return 0;
        }
        case WM_TIMER:
            if (a == 1 && drawerOpen) {
                // A click anywhere else dismisses the drawer; the panel's own chevron handles its clicks.
                POINT pt;
                GetCursorPos(&pt);
                RECT mine, bar;
                GetWindowRect(w, &mine);
                GetWindowRect(tray, &bar);
                bool pressed = ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000) != 0;
                if ((pressed && !PtInRect(&mine, pt) && !PtInRect(&bar, pt)) ||
                    fullscreenForeground(MonitorFromWindow(tray, MONITOR_DEFAULTTOPRIMARY)))
                    closeDrawer();
                return 0;
            }
            break;
        case WM_CLOSE: closeDrawer(); return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
// Moves every animation forward by the time since the last frame and repaints what changed.
static void stepAnimations() {
    ULONGLONG now = GetTickCount64();
    float dt = std::min(100.f, (float)(now - lastTick)) / 1000.f;
    lastTick = now;
    bool active = false;
    auto approach = [&](float& value, float target, float tau) {
        value += (target - value) * (1.f - expf(-dt / tau));
        if (fabsf(target - value) < .01f)
            value = target;
        else
            active = true;
    };
    for (int j = 0; j < 260; ++j) approach(slotAmt[j], j == hover ? 1.f : 0.f, .07f);
    for (int k = 0; k < 256; ++k) approach(drawerAmt[k], k == drawerHover ? 1.f : 0.f, .07f);
    float target = drawerOpen ? 1.f : 0.f;
    if (drawerT != target) {
        drawerT = std::clamp(drawerT + (target > drawerT ? 1.f : -1.f) * dt / (drawerOpen ? .22f : .14f), 0.f, 1.f);
        if ((target > 0.f && drawerT >= 1.f) || (target == 0.f && drawerT <= 0.f)) drawerT = target;
        active = true;
    }
    if (!drawerOpen && drawerT <= 0.f && drawer && IsWindowVisible(drawer)) hideDrawerNow();
    if (noticeT < 1.f) {
        noticeT = std::min(1.f, noticeT + dt / .26f);
        active = true;
    }
    for (auto& i : icons)
        if (i.appear < 1.f) {
            i.appear = std::min(1.f, i.appear + dt / .24f);
            active = true;
        }
    InvalidateRect(tray, nullptr, FALSE);
    if (drawer && IsWindowVisible(drawer)) InvalidateRect(drawer, nullptr, FALSE);
    if (balloon && noticeVisible) InvalidateRect(balloon, nullptr, FALSE);
    if (!active) {
        KillTimer(tray, AnimTimer);
        animRunning = false;
    }
}
// Icons float inside the panel bar: hover pills fade in, icons swell and pop in, the chevron turns as the drawer opens.
static bool drawTray() {
    if (!trayDirect) return false;
    auto dc = acquire(traySurface, tray);
    if (!dc) return false;
    RECT r;
    GetClientRect(tray, &r);
    float s = GetDpiForWindow(tray) / 96.f;
    float cy = (r.top + r.bottom) / 2.f, slotHalf = (cell - 4 * s) / 2;
    int size = std::max(16, (int)(20 * s + .5f)), j = 0;
    if (hasChevron()) {
        // Slot 0 opens the drawer: four rounded tiles that spread, turn into a diamond and take the accent colour while it is open.
        float cx = cell / 2.f, open = ease(drawerT), amount = slotAmt[0], emphasis = std::max(amount, open);
        auto slotRect = D2D1::RectF(2 * s, cy - slotHalf, cell - 2 * s, cy + slotHalf);
        if (amount > .01f) render::fillRound(dc, slotRect, 8 * s, render::color(theme.fg, .10f * amount * (1 - open)));
        if (open > .01f) render::fillRound(dc, slotRect, 8 * s, render::color(theme.accent, .20f * open));
        auto base = render::color(theme.fg, .65f + .25f * amount), lit = render::color(theme.accent);
        auto mix = [&](float a, float b) { return a + (b - a) * open; };
        auto fill = D2D1::ColorF(mix(base.r, lit.r), mix(base.g, lit.g), mix(base.b, lit.b), mix(base.a, 1.f));
        ID2D1SolidColorBrush* brush = nullptr;
        dc->CreateSolidColorBrush(fill, &brush);
        if (brush) {
            dc->SetTransform(D2D1::Matrix3x2F::Rotation(45.f * open, D2D1::Point2F(cx, cy)));
            float tile = 3.6f * s, gap = (1.8f + 1.2f * emphasis) * s, half = tile + gap / 2;
            for (int k = 0; k < 4; ++k) {
                float x = cx + ((k & 1) ? gap / 2 : -half), y = cy + ((k & 2) ? gap / 2 : -half);
                dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + tile, y + tile), 1.3f * s, 1.3f * s), brush);
            }
            dc->SetTransform(D2D1::Matrix3x2F::Identity());
        }
        render::release(brush);
        j = 1;
    }
    for (auto& i : icons) {
        if (i.hidden || inDrawerIcon(i)) continue;
        float left = (float)(j * cell), amount = j < 260 ? slotAmt[j] : 0.f, entrance = ease(i.appear);
        if (amount > .01f)
            render::fillRound(dc, D2D1::RectF(left + 2 * s, cy - slotHalf, left + cell - 2 * s, cy + slotHalf), 8 * s,
                              render::color(theme.fg, .12f * amount));
        if (auto bitmap = iconBitmap(dc, i, size)) {
            float scale = (.55f + .45f * entrance) * (1.f + .12f * amount), half = size * scale / 2;
            float x = left + cell / 2.f, y = cy - (1 - entrance) * 4 * s;
            dc->DrawBitmap(bitmap, D2D1::RectF(x - half, y - half, x + half, y + half), entrance,
                           D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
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
            int index = hasChevron() ? 1 : 0;
            GUID empty{};
            for (auto& icon : icons) {
                bool match = (!IsEqualGUID(id.guid, empty) && icon.byGuid && IsEqualGUID(icon.guid, id.guid)) ||
                             (icon.owner == (HWND)(UINT_PTR)id.window && icon.id == id.id);
                if (match) {
                    if (icon.hidden) return FALSE;
                    // Icons in the drawer are reported at the chevron, like Windows does for the overflow area.
                    int left = r.left + (inDrawerIcon(icon) ? 0 : index) * cell;
                    return id.message == 1 ? MAKELPARAM(left, r.top) : MAKELPARAM(left + cell, r.top + cell);
                }
                if (!icon.hidden && !inDrawerIcon(icon)) ++index;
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
            int j = hasChevron() ? 1 : 0;
            for (auto& i : icons)
                if (!i.hidden && !inDrawerIcon(i)) {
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
                kick();
            }
            return 0;
        case WM_MOUSEMOVE: {
            int index = GET_X_LPARAM(b) >= 0 ? GET_X_LPARAM(b) / std::max(1, cell) : -1;
            if (!at(GET_X_LPARAM(b)) && !onChevron(GET_X_LPARAM(b))) index = -1;
            if (onChevron(GET_X_LPARAM(b))) {
                TOOLINFOW tool{sizeof(tool)};
                tool.hwnd = w;
                tool.uId = 1;
                tool.lpszText = (LPWSTR)L"Скрытые значки";
                SendMessageW(tooltip, TTM_UPDATETIPTEXTW, 0, (LPARAM)&tool);
            }
            if (index != hover) {
                hover = index;
                kick();
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            if (auto i = at(GET_X_LPARAM(b))) {
                callback(*i, WM_MOUSEMOVE);
                TOOLINFOW tool{sizeof(tool)};
                tool.hwnd = w;
                tool.uId = 1;
                auto label = displayName(*i);
                tool.lpszText = (LPWSTR)label.c_str();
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
            int x = GET_X_LPARAM(b);
            if (onChevron(x)) {
                if (m == WM_LBUTTONUP) toggleDrawer();
                return 0;
            }
            if (auto i = at(x)) {
                if (modifierClick(*i, m)) return 0;
                // Middle click unpins an icon from the panel (it moves back into the drawer).
                if (collapsing() && (m == WM_MBUTTONDOWN || m == WM_MBUTTONUP)) {
                    if (m == WM_MBUTTONUP) togglePin(*i);
                    return 0;
                }
                forward(*i, m);
            }
            return 0;
        }
        case WM_TIMER:
            if (a == AnimTimer) {
                stepAnimations();
                return 0;
            }
            break;
        case WM_DISPLAYCHANGE:
        case WM_SETTINGCHANGE: position(); return 0;
        case WM_CLOSE: return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
extern "C" __declspec(dllexport) BOOL Start(const Host* h) {
    if (!compatibleHost()) return FALSE;
    host = *h;
    // Next to Explorer the notification area is only taken over on request: our Shell_TrayWnd then sits above
    // Explorer's, applications find it first and re-add their icons when TaskbarCreated is broadcast.
    takeover = GetPrivateProfileIntW(L"tray", L"takeover", 0, h->config) != 0;
    if (!h->shell && !takeover) return TRUE;
    if (!takeover && FindWindowW(L"Shell_TrayWnd", nullptr)) return TRUE;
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
    wc.lpszClassName = L"AetherUI.TrayRename";
    wc.lpfnWndProc = renameProc;
    RegisterClassW(&wc);
    wc.lpszClassName = L"AetherUI.TrayDrawer";
    wc.lpfnWndProc = drawerProc;
    RegisterClassW(&wc);
    if (trayDirect)
        drawer = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | composition, wc.lpszClassName, L"",
                                 WS_POPUP, 0, 0, 100, 100, nullptr, nullptr, wc.hInstance, nullptr);
    TOOLINFOW tool{sizeof(tool)};
    tool.hwnd = tray;
    tool.uId = 1;
    tool.rect = {0, 0, 10000, 100};
    tool.lpszText = (LPWSTR)L"";
    SendMessageW(tooltip, TTM_ADDTOOLW, 0, (LPARAM)&tool);
    ChangeWindowMessageFilterEx(tray, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
    if (takeover) {
        // Applications address the first window of class Shell_TrayWnd in z-order: keep ours ahead of Explorer's.
        for (auto window : taskbar::windows()) SetWindowPos(window, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        startupLog(host, FindWindowW(L"Shell_TrayWnd", nullptr) == tray ? L"Tray: takeover active" : L"Tray: takeover failed, Explorer's taskbar is still first");
    }
    DWORD_PTR result;
    SendMessageTimeoutW(HWND_BROADCAST, RegisterWindowMessageW(L"TaskbarCreated"), 0, 0, SMTO_ABORTIFHUNG, 1000,
                        &result);
    return TRUE;
}
extern "C" __declspec(dllexport) void Event(UINT m, WPARAM, LPARAM) {
    Activity active(host);
    if (m == EV_CONFIG && tray) {
        loadLayout();
        sortIcons();
        theme.free();
        theme.init(host.config);
        closeDrawer();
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
        hideDrawerNow();
        closeRename(false);
        animRunning = false;
        if (drawer) DestroyWindow(drawer);
        drawer = nullptr;
        if (balloon) DestroyWindow(balloon);
        balloon = nullptr;
        DestroyWindow(tooltip);
        DestroyWindow(notify);
        DestroyWindow(tray);
        tray = notify = tooltip = nullptr;
        UnregisterClassW(L"Shell_TrayWnd", GetModuleHandleW(nullptr));
        UnregisterClassW(L"TrayNotifyWnd", GetModuleHandleW(nullptr));
        UnregisterClassW(L"AetherUI.Notification", GetModuleHandleW(nullptr));
        UnregisterClassW(L"AetherUI.TrayDrawer", GetModuleHandleW(nullptr));
        UnregisterClassW(L"AetherUI.TrayRename", GetModuleHandleW(nullptr));
        if (takeover) {
            // Our tray window is gone: applications register with Explorer's taskbar again.
            DWORD_PTR result;
            SendMessageTimeoutW(HWND_BROADCAST, RegisterWindowMessageW(L"TaskbarCreated"), 0, 0, SMTO_ABORTIFHUNG, 1000, &result);
        }
    }
    traySurface.detach();
    drawerSurface.detach();
    balloonSurface.detach();
    bitmapOwner = nullptr;
    hover = -1;
    device.reset();
    device.failed = false;
    theme.free();
}
