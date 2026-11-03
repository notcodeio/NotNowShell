#include "common.hpp"
#include "render.hpp"
#include "ui_kit.hpp"
#include "icon_pixels.hpp"
#include "tray_layout.hpp"
#include "taskbar.hpp"
#include "recovery_journal.hpp"
#include "glass.hpp"
#include "config_transaction.hpp"
#include "notify_history.hpp"
#include "glyphs.hpp"
#include "audio.hpp"
#include "ui_tooltip.hpp"
#include "ui_menu.hpp"
#include "ui_menu_pages.hpp"
#include "files_dialog.hpp"
#include "strings.hpp"
#include <winsock2.h>
#include <iphlpapi.h>
#include "vsync.hpp"
#include <cmath>
#include "panel_layout.hpp"
#include <commctrl.h>
#include <cstring>
#include <map>
#include <thread>
#include "media.hpp"
#include "sysmon.hpp"
#include "device_battery.hpp"
#include <set>
#include "toast_model.hpp"
#include "toast_source.hpp"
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
static HWND tray = nullptr, notify = nullptr;
static Theme theme;
static std::vector<Icon> icons;
static int cell = 30;
// Direct2D: the tray is a transparent composition layer over the panel bar and the notification a rounded
// card. Either falls back to GDI when Direct3D/DirectComposition is unavailable.
static render::Device device;
static std::atomic<bool> gameFront{false}; // a fullscreen game is in front (EV_GAME): no polls, no drawing, the GPU is given back
static render::Surface traySurface, balloonSurface;
static bool trayDirect = false, balloonDirect = false;
static render::BitmapOwner bitmapOwner;
static std::wstring fontFace = L"Segoe UI";
static int hover = -1;
static int pressedSlot = -1; // slot under a held mouse button: drawn pressed
static ui::Press stripPress, drawerPress;
static std::map<std::wstring, int> iconMotionIds;
static int iconMotionId(const Icon& icon) {
    auto found = iconMotionIds.find(icon.key);
    if (found != iconMotionIds.end()) return found->second;
    int id = (int)iconMotionIds.size() + 1;
    iconMotionIds[icon.key] = id;
    return id;
}
static bool closeHover = false;
static bool takeover = false;
// Tray drawer: icons that are not pinned live in a popup opened by a chevron on the panel (like a Linux tray).
static bool collapse = false;
static std::vector<std::wstring> pinned, order;
static std::map<std::wstring, std::wstring> names; // icon key -> user chosen name
static int popupOpacity = 98;                     // notification and drawer card, percent
static bool glassOn = false;                      // [appearance] glass=1 (experimental): drawer and notification blur what lies behind them
static glass::Backdrop drawerGlass, balloonGlass;
static HWND drawer = nullptr;
static render::Surface drawerSurface;
static bool drawerOpen = false;
static int drawerHover = -1;
// Animation state, advanced by one timer on the tray window while anything is moving.
static float drawerT = 0.f, noticeT = 1.f, slotAmt[260]{}, drawerAmt[256]{};
enum class Side { Below, Above, RightOf, LeftOf }; // where the drawer opens relative to the tray
static Side drawerSide = Side::Below;
static bool animRunning = false;
static int noticeDirection = 1; // the notification slides in from the right, or from the left beside a left panel
static double lastTick = 0;
static vsync::Pump pump; // one frame per display refresh while animating
constexpr UINT FrameMsg = WM_APP + 30;
constexpr UINT_PTR AnimTimer = 100;
static void kick() {
    if (animRunning || !tray) return;
    animRunning = true;
    lastTick = vsync::nowMs();
    pump.enable(true);
}
// The tray sits inside the panel band on the primary monitor, left of the clock,
// so tiled windows never end up underneath it.
static bool panelEnabled = true;
static panel::Edge panelEdge = panel::Edge::Top;
static int panelHeight = 42, panelMargin = 8;
static RECT lastTray{};
static bool lastVisible = false;
static ui::Tooltip tip;
static int tipMuted = -1; // slot whose tooltip stays hidden after a click until the pointer leaves it
static ui::Style tipStyle;
static void loadLayout() {
    panelEnabled = GetPrivateProfileIntW(L"modules", L"panel", 1, host.config) != 0;
    panelHeight = number(host.config, L"appearance", L"panelHeight", 42, 28, 90);
    panelMargin = number(host.config, L"appearance", L"panelMargin", 8, 0, 24);
    panelEdge = panel::parseEdge(ini(host.config, L"appearance", L"panelPosition", L"top"));
    fontFace = ini(host.config, L"appearance", L"font", L"Segoe UI");
    tipStyle.init(host.config, 96);
    collapse = GetPrivateProfileIntW(L"tray", L"collapse", 0, host.config) != 0;
    pinned = traylayout::parse(ini(host.config, L"tray", L"pinned", L""));
    order = traylayout::parse(ini(host.config, L"tray", L"order", L""));
    popupOpacity = ui::highContrast() ? 100 : number(host.config, L"appearance", L"popupOpacity", 98, 80, 100);
    glassOn = glass::active(host.config);
    if (!glassOn) drawerGlass.hide(), balloonGlass.hide();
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
    bitmapOwner = {};
}
// Back buffer of `surface` ready for drawing, or nullptr (the surface is then rebuilt on the next paint).
static ID2D1DeviceContext* acquire(render::Surface& surface, HWND window) {
    if (!surface.ok() && !surface.attach(device, window)) return nullptr;
    auto dc = surface.begin();
    if (!dc && surface.ok()) surface.detach();
    if (dc && !bitmapOwner.is(dc)) {
        dropBitmaps();
        bitmapOwner.take(dc);
    }
    return dc;
}
// Icons are converted once per size; see render::iconBitmap.
static ID2D1Bitmap* iconBitmap(ID2D1DeviceContext* dc, Icon& i, int size) {
    if (i.bitmap && i.bitmapSize == size) return i.bitmap;
    releaseBitmap(i);
    i.bitmap = render::iconBitmap(dc, i.image, size, render::rgbOf(theme.bg), render::rgbOf(theme.fg));
    i.bitmapSize = i.bitmap ? size : 0;
    return i.bitmap;
}
struct Notice {
    Icon source;
    std::wstring title, text;
    bool toast = false;           // a Windows toast (no tray icon behind it): a click opens the application
    std::wstring aumid;
};
static HWND balloon = nullptr;
static std::vector<Notice> notices;
static bool noticeVisible = false;
static void callback(Icon& i, UINT event);
static void showNotice();
// The card's life: it slides in (noticeT), waits (the display timer stops while the pointer is over the card), then slides out
// (noticeOut) before the next one comes. cardHover/cardDown ease the pointer feedback.
static bool noticeLeaving = false, cardHover = false, cardDown = false;
static float noticeOut = 0.f, cardHoverAmt = 0.f, cardPressAmt = 0.f, closeHoverAmt = 0.f;
static LONGLONG noticeRemain = 10000; // ms of display left; stops while the pointer is over the card
static ULONGLONG noticeStarted = 0;
constexpr float NoticeLeave = .2f; // seconds
static void finishNotice() { // the card has left: the window goes, the next card may come
    noticeLeaving = false;
    noticeVisible = false;
    noticeOut = 0.f;
    ShowWindow(balloon, SW_HIDE);
    balloonGlass.hide();
    if (!notices.empty()) notices.erase(notices.begin());
    showNotice();
}
// What the dismissal means happens at once (the application is told, the toast's application opens); the card then leaves
// with an animation unless `instant` or reduced motion asks for no motion.
static void dismissNotice(UINT reason, bool instant = false) {
    if (notices.empty() || noticeLeaving) return;
    auto source = notices.front().source;
    bool shown = noticeVisible, isToast = notices.front().toast;
    auto aumid = notices.front().aumid;
    if (shown && !isToast) callback(source, reason);
    if (isToast && reason == NIN_BALLOONUSERCLICK && !aumid.empty()) run(balloon, L"shell:AppsFolder\\" + aumid); // the application of the toast
    KillTimer(balloon, 1);
    if (shown && !instant && !ui::reducedMotion() && IsWindowVisible(balloon)) {
        noticeLeaving = true;
        noticeOut = 0.f;
        kick();
        return;
    }
    finishNotice();
}
static void showNotice() {
    if (noticeVisible || !balloon) return;
    while (!notices.empty() && !notices.front().toast && !IsWindow(notices.front().source.owner)) notices.erase(notices.begin());
    if (notices.empty()) return;
    // Keep notifications queued while a fullscreen game or video is in front.
    if (coveringForeground(MonitorFromWindow(tray, MONITOR_DEFAULTTOPRIMARY))) return;
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(tray, MONITOR_DEFAULTTOPRIMARY), &mi);
    // The window is the card plus a transparent margin that holds its shadow.
    UINT dpi = GetDpiForWindow(tray);
    int m = MulDiv(10, dpi, 96);
    int width = std::min(MulDiv(380, dpi, 96), (int)(mi.rcWork.right - mi.rcWork.left) - 24), height = MulDiv(140, dpi, 96);
    int x = mi.rcWork.right - width - 12, y = mi.rcWork.bottom - height - cell - 24;
    noticeDirection = 1;
    if (panelEnabled) {
        int band = MulDiv(panelHeight + 2 * panelMargin, dpi, 96);
        // Beside a left/right panel the card stands at the bottom, next to the tray.
        if (panelEdge == panel::Edge::Left) {
            x = mi.rcMonitor.left + band + 12;
            y = mi.rcMonitor.bottom - height - 12;
            noticeDirection = -1;
        } else if (panelEdge == panel::Edge::Right) {
            x = mi.rcMonitor.right - band - width - 12;
            y = mi.rcMonitor.bottom - height - 12;
        } else
            y = panelEdge == panel::Edge::Bottom ? mi.rcMonitor.bottom - band - height - 12 : mi.rcMonitor.top + band + 12;
    }
    SetWindowPos(balloon, HWND_TOPMOST, x - m, y - m, width + 2 * m, height + 2 * m, SWP_NOACTIVATE);
    SetWindowTextW(balloon, notices.front().title.c_str());
    noticeVisible = true;
    closeHover = cardHover = cardDown = false;
    cardHoverAmt = cardPressAmt = closeHoverAmt = 0.f;
    noticeLeaving = false;
    noticeOut = 0.f;
    noticeT = 0.f;
    UINT seconds = 10;
    SystemParametersInfoW(SPI_GETMESSAGEDURATION, 0, &seconds, 0);
    noticeRemain = (LONGLONG)std::max(10u, std::min(60u, seconds)) * 1000;
    noticeStarted = GetTickCount64();
    SetTimer(balloon, 1, (UINT)noticeRemain, nullptr);
    kick();
    ShowWindow(balloon, SW_SHOWNOACTIVATE);
    InvalidateRect(balloon, nullptr, TRUE);
    if (!notices.front().toast) callback(notices.front().source, NIN_BALLOONSHOW);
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
        noticeLeaving = false;
        KillTimer(balloon, 1);
        ShowWindow(balloon, SW_HIDE);
        balloonGlass.hide();
        callback(source, NIN_BALLOONHIDE);
    }
    showNotice();
}
// History for the notification centre: every balloon is written to `<ini>.notifications.log` (quick_model.hpp), also
// while "do not disturb" keeps its card off the screen.
static bool keepNoticeHistory() { return GetPrivateProfileIntW(L"notifications", L"keepHistory", 1, host.config) != 0; } // off: nothing is written to disk
static void recordNotice(const Icon& icon, const WireIcon& n) {
    if (!keepNoticeHistory()) return;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    auto line = quick::formatLine(((unsigned long long)now.dwHighDateTime << 32) | now.dwLowDateTime, icon.exe,
                                  std::wstring(n.infoTitle, wcsnlen(n.infoTitle, 64)), std::wstring(n.info, wcsnlen(n.info, 256)));
    quick::appendHistory(std::wstring(host.config) + L".notifications.log", line);
}
static void receiveNotice(const Icon& icon, const WireIcon& n) {
    if (!n.info[0]) {
        cancelNotices(icon);
        return;
    }
    recordNotice(icon, n);
    // Do not disturb, or a focus session started from quick settings (`[quick] focusUntil` = end time, seconds since 1970): kept in the centre only.
    bool quiet = GetPrivateProfileIntW(L"notifications", L"dnd", 0, host.config) != 0 ||
                 (unsigned long long)GetPrivateProfileIntW(L"quick", L"focusUntil", 0, host.config) > (unsigned long long)time(nullptr);
    if (quiet) {
        auto copy = icon;
        callback(copy, NIN_BALLOONHIDE);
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
// ---- Windows toasts: shown in our card, taken back from Windows --------------------------------------------------------------
// A worker thread watches the notification platform (toast_source.hpp). A toast of an application is parsed, written to the
// notification history, shown in the card and, with `[notifications] hideSystem=1` (default), removed from Windows so its own
// banner goes away. Calls and alarms stay with Windows. `[notifications] systemToasts=0` turns the bridge off.
constexpr UINT ToastMsg = WM_APP + 31;
struct IncomingToast {
    std::wstring app, aumid, title, text;
};
static std::thread toastThread;
static HANDLE toastStop = nullptr;
static bool quietNow() { // do not disturb, or a focus session started from quick settings (`[quick] focusUntil`, seconds since 1970)
    return GetPrivateProfileIntW(L"notifications", L"dnd", 0, host.config) != 0 ||
           (unsigned long long)GetPrivateProfileIntW(L"quick", L"focusUntil", 0, host.config) > (unsigned long long)time(nullptr);
}
static void receiveToast(IncomingToast* in) {
    std::unique_ptr<IncomingToast> toast(in);
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    if (keepNoticeHistory())
        quick::appendHistory(std::wstring(host.config) + L".notifications.log",
                         quick::formatLine(((unsigned long long)now.dwHighDateTime << 32) | now.dwLowDateTime, toast->app, toast->title, toast->text));
    if (quietNow() || notices.size() >= 32) return;
    QUERY_USER_NOTIFICATION_STATE state{};
    // A game in front: the toast waits in the queue (the newest few) and appears when the game leaves. Any other full-screen
    // application that asked for quiet gets none.
    bool waiting = gameFront;
    if (!waiting && SUCCEEDED(SHQueryUserNotificationState(&state)) && (state == QUNS_BUSY || state == QUNS_PRESENTATION_MODE)) return;
    Notice notice{};
    notice.toast = true;
    notice.aumid = toast->aumid;
    notice.title = toast->title;
    notice.text = toast->text;
    notices.push_back(std::move(notice));
    if (waiting) {
        constexpr size_t Kept = 5;
        size_t toasts = std::count_if(notices.begin(), notices.end(), [](const Notice& n) { return n.toast; });
        for (auto it = notices.begin(); toasts > Kept && it != notices.end();) {
            if (it->toast && !(noticeVisible && it == notices.begin())) {
                it = notices.erase(it);
                --toasts;
            } else
                ++it;
        }
    }
    showNotice();
}
static std::wstring toastAppName(const std::wstring& aumid) {
    IShellItem* item = nullptr;
    std::wstring name;
    if (SUCCEEDED(SHCreateItemFromParsingName((L"shell:AppsFolder\\" + aumid).c_str(), nullptr, IID_PPV_ARGS(&item))) && item) {
        PWSTR text = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &text)) && text) {
            name = text;
            CoTaskMemFree(text);
        }
        item->Release();
    }
    return name.empty() ? toast::guessApp(aumid) : name;
}
static void toastWorker(HWND target, std::wstring config) {
    radios::combase().initialize(1); // RO_INIT_MULTITHREADED
    toastsrc::Source source;
    if (!source.open()) return; // no platform database or no access: Windows keeps showing its own banners
    std::map<std::wstring, std::wstring> names;
    std::wstring lastKey;
    ULONGLONG lastAt = 0;
    // The database folder is watched: Windows writing a toast wakes the worker at once, otherwise it looks every 1.5 s as a safety net
    // (every 2 s while a game is in front, the toasts then wait in the queue). The switch is read from the INI every 2 s.
    ULONGLONG checkedAt = 0;
    bool enabled = true;
    wchar_t base[MAX_PATH]{};
    HANDLE change = INVALID_HANDLE_VALUE;
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH))
        change = FindFirstChangeNotificationW((std::wstring(base) + L"\\Microsoft\\Windows\\Notifications").c_str(), FALSE,
                                              FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE);
    HANDLE waits[2] = {toastStop, change};
    ULONGLONG lastPoll = 0;
    for (;;) {
        DWORD woke = WaitForMultipleObjects(change != INVALID_HANDLE_VALUE ? 2 : 1, waits, FALSE, gameFront ? 2000 : (change != INVALID_HANDLE_VALUE ? 1500 : 100));
        if (woke != WAIT_TIMEOUT && woke != WAIT_OBJECT_0 + 1) break;
        if (woke == WAIT_OBJECT_0 + 1) {
            FindNextChangeNotification(change);
            // A toast is several writes: let them finish. Reading the database may touch its files too, so wakes are at least 250 ms apart.
            ULONGLONG since = GetTickCount64() - lastPoll;
            Sleep(since >= 250 ? 40 : (DWORD)(250 - since));
        }
        lastPoll = GetTickCount64();
        if (auto tick = GetTickCount64(); !checkedAt || tick - checkedAt >= 2000) {
            enabled = GetPrivateProfileIntW(L"notifications", L"systemToasts", 1, config.c_str()) != 0;
            checkedAt = tick;
        }
        if (!enabled) continue;
        for (auto& item : source.poll()) {
            auto parsed = toast::parse(item.payload);
            if (!parsed.valid || toast::leaveToWindows(parsed)) continue;
            if (GetPrivateProfileIntW(L"notifications", L"hideSystem", 1, config.c_str())) source.remove(item.id);
            auto key = item.aumid + L"\n" + parsed.title + L"\n" + parsed.text;
            if (key == lastKey && GetTickCount64() - lastAt < 3000) continue; // the same toast twice in a row (an update)
            lastKey = key;
            lastAt = GetTickCount64();
            auto& name = names[item.aumid];
            if (name.empty()) name = toastAppName(item.aumid);
            auto* in = new IncomingToast{name, item.aumid, parsed.title, parsed.text};
            if (parsed.text.empty()) { // a single line: the application's name is the title
                in->text = parsed.title;
                in->title = name;
            }
            if (!PostMessageW(target, ToastMsg, 0, (LPARAM)in)) delete in;
        }
    }
    if (change != INVALID_HANDLE_VALUE) FindCloseChangeNotification(change);
    source.close();
}
static bool realDesktop() { // tests run cores on private desktops or with fake stores: they must never take the user's toasts
    if (GetEnvironmentVariableW(L"NOTNOW_FAKE_WORKAREA", nullptr, 0) || GetEnvironmentVariableW(L"NOTNOW_FAKE_TASKBAR", nullptr, 0)) return false;
    wchar_t name[64]{};
    DWORD n = 0;
    return GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, name, sizeof(name), &n) && !_wcsicmp(name, L"Default");
}
static void startToasts() {
    if (toastThread.joinable() || !GetPrivateProfileIntW(L"notifications", L"systemToasts", 1, host.config) || safemode::active() || !realDesktop()) return;
    toastStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    toastThread = std::thread(toastWorker, tray, std::wstring(host.config));
}
static void stopToasts() {
    if (toastStop) SetEvent(toastStop);
    if (toastThread.joinable()) toastThread.join();
    if (toastStop) CloseHandle(toastStop);
    toastStop = nullptr;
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
    float s = GetDpiForWindow(balloon) / 96.f, margin = 10 * s, radius = ui::radius::Card * s;
    auto write = device.write;
    auto face = fontFace.c_str();
    auto card = D2D1::RectF(margin, margin, r.right - margin, r.bottom - margin);
    // Entrance: the card grows from a slightly smaller size while it glides in from the screen edge and fades in; the text and
    // the accent bar follow a moment later. Leaving is the same motion backwards, shorter. A press sinks the card a little.
    float shown = ui::ease(std::min(1.f, noticeT)), out = ui::ease(noticeOut), visible = shown * (1.f - out);
    float slide = noticeDirection * ((1.f - shown) * 36 * s + out * 22 * s);
    float pressShrink = 2.f * motion::pressInset(card.right - card.left, card.bottom - card.top, cardPressAmt, s) / std::min(card.right - card.left, card.bottom - card.top);
    float scale = (.965f + .035f * visible) * (1.f - pressShrink); // a press: the shared ui::press rule
    auto middle = D2D1::Point2F((card.left + card.right) / 2, (card.top + card.bottom) / 2);
    dc->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale, middle) * D2D1::Matrix3x2F::Translation(slide, 0));
    dc->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                         D2D1::IdentityMatrix(), visible),
                  nullptr);
    auto stage = [&](float from) { return ui::ease(std::clamp((shown - from) / (1.f - from), 0.f, 1.f)) * (1.f - out); };
    if (glassOn) {
        // The blur is a window of its own under this one (glass.hpp); it follows the card once it is mostly there and goes when it is mostly gone.
        if (visible > .6f) {
            RECT frame{};
            GetWindowRect(balloon, &frame);
            LONG dx = (LONG)lroundf(slide);
            balloonGlass.place(balloon, RECT{frame.left + (LONG)card.left + dx, frame.top + (LONG)card.top, frame.left + (LONG)card.right + dx, frame.top + (LONG)card.bottom},
                               theme.bg);
        } else
            balloonGlass.hide();
        glass::decorate(dc, card, glass::Radius * s, theme.bg, s, .22f);
    } else {
    // No shadow under the card (owner, 23.10.2026): a flat card with a hairline edge, like the menus.
    render::fillRound(dc, card, radius, render::color(theme.bg, skin::cardAlpha(popupOpacity)));
    render::strokeRound(dc, D2D1::RectF(card.left + .5f, card.top + .5f, card.right - .5f, card.bottom - .5f), radius,
                        render::color(theme.fg, .10f), 1.f);
    }
    if (cardHoverAmt > .01f) render::fillRound(dc, card, radius, render::color(theme.fg, .045f * cardHoverAmt)); // the pointer rests on it: it waits
    if (cardPressAmt > .001f) render::fillRound(dc, card, radius, render::color(RGB(0, 0, 0), motion::pressDark(cardPressAmt)));
    float bar = 20 * s * stage(.1f); // the accent bar grows from its middle
    render::fillRound(dc, D2D1::RectF(card.left + 14 * s, card.top + 26 * s - bar / 2, card.left + 17 * s, card.top + 26 * s + bar / 2), 1.5f * s,
                      render::color(theme.accent));
    RECT title{(LONG)(card.left + 26 * s), (LONG)(card.top + 12 * s), (LONG)(card.right - 44 * s), (LONG)(card.top + 40 * s)};
    RECT body{(LONG)(card.left + 16 * s), (LONG)(card.top + 46 * s), (LONG)(card.right - 16 * s), (LONG)(card.bottom - 12 * s)};
    render::text(dc, write, notices.front().title, title, face, ui::font::Title * s, DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(theme.fg, stage(.12f)));
    render::paragraph(dc, write, notices.front().text, body, face, ui::font::Paragraph * s, DWRITE_FONT_WEIGHT_NORMAL,
                      render::color(theme.fg, .8f * stage(.28f)));
    // Close glyph, highlighted under the cursor.
    float cx = card.right - 24 * s, cy = card.top + 24 * s, arm = 5 * s;
    if (closeHoverAmt > .01f) render::fillRound(dc, D2D1::RectF(cx - 13 * s, cy - 13 * s, cx + 13 * s, cy + 13 * s), ui::radius::Base * s,
                                                render::color(theme.fg, ui::alpha::Hover * closeHoverAmt));
    ID2D1SolidColorBrush* brush = nullptr;
    dc->CreateSolidColorBrush(render::color(theme.fg, .6f + .35f * closeHoverAmt), &brush);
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
        case WM_LBUTTONDOWN:
            cardDown = true;
            if (!noticeLeaving) kick();
            return 0;
        case WM_LBUTTONUP: {
            RECT zone = closeZone(w);
            POINT pt{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            cardDown = false;
            dismissNotice(PtInRect(&zone, pt) ? NIN_BALLOONHIDE : NIN_BALLOONUSERCLICK);
            return 0;
        }
        case WM_MOUSEMOVE: {
            RECT zone = closeZone(w);
            POINT pt{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            bool over = PtInRect(&zone, pt) != 0;
            if (over != closeHover) {
                closeHover = over;
                kick();
            }
            if (!cardHover && !noticeLeaving) { // the display time stops while the pointer rests on the card
                cardHover = true;
                noticeRemain = std::max<LONGLONG>(1500, noticeRemain - (LONGLONG)(GetTickCount64() - noticeStarted));
                KillTimer(w, 1);
                kick();
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            if (closeHover) {
                closeHover = false;
                kick();
            }
            cardDown = false;
            if (cardHover) {
                cardHover = false;
                if (!noticeLeaving) { // and runs on, for at least a short while, when it leaves
                    noticeStarted = GetTickCount64();
                    SetTimer(w, 1, (UINT)noticeRemain, nullptr);
                    kick();
                }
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
// ---- Panel modules: keyboard layout, network, sound, battery, file manager ----
// Explorer's own system icons are not part of the notification protocol, so with the taskbar gone the panel
// shows them itself. They are slots before the drawer button; `[tray] indicators=` picks them and their order.
// Sound and battery are two cells wide (icon, then the percentage).
struct Indicator {
    enum Kind { Layout, Network, Battery, Sound, Files, Quick, Media, System, Devices } kind;
    std::wstring text, tip;
    int level = 0;         // battery or sound percent
    bool charging = false; // battery: on mains power
    bool muted = false;    // sound: muted, or no device (level then 0)
    bool known = true;     // sound: an output device was read
    int link = 0;          // network: 0 none, 1 Ethernet, 2 Wi-Fi
    bool playing = false;  // media: a track is playing (the glyph is "pause"), else "play"
    int cpu = 0, memory = 0, gpu = 0; // system: load in percent (three mini bars)
    bool gpuKnown = false;
    int cells() const { return kind == Battery || kind == Sound || kind == Devices ? 2 : 1; }
    bool same(const Indicator& o) const {
        return kind == o.kind && text == o.text && tip == o.tip && level == o.level && charging == o.charging &&
               link == o.link && muted == o.muted && known == o.known && playing == o.playing && cpu == o.cpu && memory == o.memory &&
               gpu == o.gpu && gpuKnown == o.gpuKnown;
    }
};
static media::Service mediaService; // polls the system media sessions while the module is on (media.hpp)
static sysmon::Sampler systemSampler; // CPU / memory / GPU load while the `system` module is on (sysmon.hpp)
constexpr UINT MediaMsg = WM_APP + 32;
static std::vector<Indicator> indicators;
static std::vector<battery::Device> deviceList; // the charge of the wireless keyboard, mouse and controllers (UI thread; filled by deviceWorker's messages)
static std::vector<Indicator::Kind> wantedIndicators;
static void loadIndicators() {
    wantedIndicators.clear();
    // One-time migration: a panel set up before the quick settings existed gets the new module once (the marker keeps it
    // from coming back when the user removes it).
    if (GetPrivateProfileIntW(L"tray", L"quickMigrated", 0, host.config) == 0) {
        auto text = ini(host.config, L"tray", L"indicators", L"");
        if (!text.empty()) {
            auto names = traylayout::parse(text);
            if (std::find(names.begin(), names.end(), L"quick") == names.end() && writeConfigValue(host.config, L"tray", L"indicators", (text + L",quick").c_str()))
                writeConfigValue(host.config, L"tray", L"quickMigrated", L"1");
        } else
            writeConfigValue(host.config, L"tray", L"quickMigrated", L"1");
    }
    for (auto& name : traylayout::parse(ini(host.config, L"tray", L"indicators", L"")))
        if (name == L"layout")
            wantedIndicators.push_back(Indicator::Layout);
        else if (name == L"network")
            wantedIndicators.push_back(Indicator::Network);
        else if (name == L"battery")
            wantedIndicators.push_back(Indicator::Battery);
        else if (name == L"sound")
            wantedIndicators.push_back(Indicator::Sound);
        else if (name == L"files")
            wantedIndicators.push_back(Indicator::Files);
        else if (name == L"quick")
            wantedIndicators.push_back(Indicator::Quick);
        else if (name == L"system")
            wantedIndicators.push_back(Indicator::System);
    if (GetPrivateProfileIntW(L"quick", L"devices", 1, host.config) != 0) wantedIndicators.push_back(Indicator::Devices); // shown only while a device is low
    // `[media] mode=icon` (the default): the player is a module of its own, shown while some player exists; its flyout is NotNowQuick --media.
    if (media::placement(host.config) == media::Placement::Icon) wantedIndicators.push_back(Indicator::Media);
}
// Master volume behind the sound module. COM is initialised lazily on the tray (UI) thread.
static audio::Endpoint endpoint;
static float volumeLevel = 0;
static BOOL volumeMuted = FALSE;
static bool volumeKnown = false, comReady = false;
static void readVolume() {
    if (!comReady) {
        auto hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        comReady = SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE;
        if (comReady) endpoint.watcher = new audio::ChangeFlag;
    }
    // The audio service says when the volume, the mute state or the output device changes: nothing to ask in between.
    if (volumeKnown && endpoint.watcher && !endpoint.watcher->dirty.exchange(false)) return;
    if (endpoint.watcher) endpoint.watcher->dirty = false;
    float level = 0;
    BOOL muted = FALSE;
    volumeKnown = comReady && endpoint.read(level, muted);
    if (volumeKnown) {
        volumeLevel = level;
        volumeMuted = muted;
    }
}
static void nudgeVolume(int notches) {
    readVolume();
    if (!volumeKnown) return;
    float next = mixer::stepped(volumeLevel, notches);
    if (endpoint.setLevel(next)) {
        volumeLevel = next;
        if (next > 0.f && volumeMuted && endpoint.setMute(FALSE)) volumeMuted = FALSE;
    }
}
static void toggleVolumeMute() {
    readVolume();
    if (volumeKnown && endpoint.setMute(!volumeMuted)) volumeMuted = !volumeMuted;
}
static std::wstring layoutCode(std::wstring* name) {
    DWORD thread = 0;
    if (auto foreground = GetForegroundWindow()) thread = GetWindowThreadProcessId(foreground, nullptr);
    LANGID language = LOWORD((UINT_PTR)GetKeyboardLayout(thread));
    wchar_t code[16]{}, full[64]{};
    GetLocaleInfoW(MAKELCID(language, SORT_DEFAULT), LOCALE_SISO639LANGNAME, code, 16);
    GetLocaleInfoW(MAKELCID(language, SORT_DEFAULT), LOCALE_SLOCALIZEDLANGUAGENAME, full, 64);
    if (name) *name = full;
    std::wstring text = code;
    for (auto& c : text) c = (wchar_t)towupper(c);
    return text.empty() ? L"?" : text;
}
// 0 = no connection, 1 = Ethernet, 2 = Wi-Fi: the best adapter that is up and has a gateway.
static int networkLink() {
    using Fn = ULONG(WINAPI*)(ULONG, ULONG, PVOID, PIP_ADAPTER_ADDRESSES, PULONG);
    static Fn adapters = []() -> Fn {
        auto library = LoadLibraryW(L"iphlpapi.dll");
        return library ? (Fn)GetProcAddress(library, "GetAdaptersAddresses") : nullptr;
    }();
    if (!adapters) return 0;
    ULONG size = 16384;
    std::vector<uint8_t> buffer(size);
    ULONG result = adapters(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_INCLUDE_GATEWAYS, nullptr,
                            (PIP_ADAPTER_ADDRESSES)buffer.data(), &size);
    if (result == ERROR_BUFFER_OVERFLOW) {
        buffer.resize(size);
        result = adapters(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_INCLUDE_GATEWAYS, nullptr,
                          (PIP_ADAPTER_ADDRESSES)buffer.data(), &size);
    }
    if (result != NO_ERROR) return 0;
    int best = 0;
    for (auto a = (PIP_ADAPTER_ADDRESSES)buffer.data(); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || !a->FirstGatewayAddress) continue;
        if (a->IfType == IF_TYPE_IEEE80211) best = std::max(best, 2);
        if (a->IfType == IF_TYPE_ETHERNET_CSMACD) best = std::max(best, 1);
    }
    return best;
}
// Rebuilds the indicator list from the system; returns true when anything visible changed.
static bool refreshIndicators() {
    std::vector<Indicator> now;
    for (auto kind : wantedIndicators) {
        Indicator i{kind};
        if (kind == Indicator::Layout) {
            std::wstring name;
            i.text = layoutCode(&name);
            i.tip = std::wstring(tr::pick(L"Keyboard layout: ", L"Раскладка: ")) + name;
        } else if (kind == Indicator::Network) {
            {
                // The adapter table is comparatively costly (about a millisecond): look at it every 5 s, not every tick.
                static int cachedLink = 0;
                static ULONGLONG cachedAt = 0;
                auto tick = GetTickCount64();
                if (!cachedAt || tick - cachedAt >= 5000) {
                    cachedLink = networkLink();
                    cachedAt = tick;
                }
                i.link = cachedLink;
            }
            i.tip = i.link == 2 ? tr::pick(L"Network: Wi-Fi", L"Сеть: Wi-Fi")
                    : i.link == 1 ? tr::pick(L"Network: Ethernet", L"Сеть: Ethernet")
                                  : tr::pick(L"No network connection", L"Нет подключения к сети");
        } else if (kind == Indicator::Files) {
            i.tip = tr::get(tr::MenuFiles);
        } else if (kind == Indicator::Quick) {
            i.tip = tr::pick(L"Quick settings", L"Быстрые настройки");
        } else if (kind == Indicator::System) {
            auto load = systemSampler.snapshot();
            i.cpu = load.cpu;
            i.memory = load.memory;
            i.gpu = load.gpu;
            i.gpuKnown = load.gpuKnown;
            i.tip = sysmon::tipText(load, tr::russian());
        } else if (kind == Indicator::Devices) {
            const battery::Device* lowest = nullptr; // the emptiest device that is not on a charger
            for (auto& d : deviceList)
                if (battery::isLow(d) && (!lowest || d.percent < lowest->percent)) lowest = &d;
            if (!lowest) continue;
            i.level = lowest->percent;
            i.text = lowest->name;
            i.tip = lowest->name + L" " + std::to_wstring(lowest->percent) + L"%" + tr::pick(L", charge it", L", пора зарядить");
        } else if (kind == Indicator::Media) {
            auto now = mediaService.snapshot();

            if (!now.present()) continue; // nothing is playing anywhere: the module is not shown
            i.playing = now.playing();
            i.tip = media::headline(now) + (now.app.empty() || now.title.empty() ? L"" : L"  ·  " + now.app);
        } else if (kind == Indicator::Sound) {
            readVolume();
            i.known = volumeKnown;
            i.muted = !volumeKnown || volumeMuted;
            i.level = volumeKnown ? mixer::percent(volumeLevel) : 0;
            auto percent = std::to_wstring(i.level) + L"%";
            i.tip = !volumeKnown ? tr::get(tr::TipSoundOff)
                    : volumeMuted ? tr::get(tr::TipSoundMuted)
                                  : tr::format(tr::get(tr::TipSound), percent);
        } else {
            SYSTEM_POWER_STATUS power{};
            if (!GetSystemPowerStatus(&power) || (power.BatteryFlag & 128) || power.BatteryLifePercent > 100) continue; // no battery
            i.level = power.BatteryLifePercent;
            i.charging = power.ACLineStatus == 1;
            i.tip = tr::pick(L"Battery ", L"Батарея ") + std::to_wstring(i.level) + L"%" +
                    (i.charging ? tr::pick(L", on mains power", L", питание от сети") : L"");
        }
        now.push_back(i);
    }
    bool changed = now.size() != indicators.size();
    for (size_t k = 0; !changed && k < now.size(); ++k) changed = !now[k].same(indicators[k]);
    if (changed) indicators = now;
    return changed;
}
static int lead() {
    return (int)indicators.size();
}
// Width of the leading modules in cells (sound and battery take two).
static int leadCells() {
    int n = 0;
    for (auto& i : indicators) n += i.cells();
    return n;
}
// Slots are numbered 0..lead()-1 for the modules, then the drawer button and the pinned icons, one cell each.
// Start (along the slot axis, relative to the tray window) and length of slot `j` in pixels.
static int slotStart(int j) {
    int cells = 0;
    for (int k = 0; k < j && k < lead(); ++k) cells += indicators[k].cells();
    if (j > lead()) cells += j - lead();
    return cells * cell;
}
static int slotLength(int j) {
    return (j < lead() ? indicators[j].cells() : 1) * cell;
}
// The slot under position `x` along the axis, or -1.
static int slotAt(int x) {
    if (x < 0) return -1;
    int total = leadCells() * cell;
    if (x < total) {
        int start = 0;
        for (int k = 0; k < lead(); ++k) {
            start += indicators[k].cells() * cell;
            if (x < start) return k;
        }
    }
    return lead() + (x - total) / std::max(1, cell);
}
// A panel on the left or right edge turns the tray into a column of slots.
static bool vertical() {
    return panelEnabled && panel::isVertical(panelEdge);
}
// Mouse position along the slot axis: x for a row of icons, y for a column.
static int along(LPARAM b) {
    return vertical() ? GET_Y_LPARAM(b) : GET_X_LPARAM(b);
}
// Centre of slot `j` (offset `part` cells into it) inside the tray window's client rectangle `r`.
static D2D1_POINT_2F slotCenter(int j, const RECT& r, float part = -1.f) {
    float mid = part < 0 ? slotStart(j) + slotLength(j) / 2.f : slotStart(j) + (part + .5f) * cell;
    return vertical() ? D2D1::Point2F((r.left + r.right) / 2.f, mid) : D2D1::Point2F(mid, (r.top + r.bottom) / 2.f);
}
// Tooltips are the kit's Direct2D card, opened on the side of the slot that faces the screen centre.
static void showTip(const std::wstring& text, int slot) {
    RECT window{};
    GetWindowRect(tray, &window);
    tipStyle.s = GetDpiForWindow(tray) / 96.f;
    int start = slotStart(slot), length = slotLength(slot);
    RECT anchor = vertical() ? RECT{window.left, window.top + start, window.right, window.top + start + length}
                             : RECT{window.left + start, window.top, window.left + start + length, window.bottom};
    auto side = vertical() ? (panelEdge == panel::Edge::Left ? ui::TipSide::Right : ui::TipSide::Left)
                           : (panelEdge == panel::Edge::Bottom ? ui::TipSide::Above : ui::TipSide::Below);
    tip.hover(device, tipStyle, text, anchor, side);
}
static void closeDrawer();
// Classes are shared by every running copy. Coordinates, z-order and visibility
// must all come from the same panel in our process on the target monitor.
static HWND panelOnMonitor(HMONITOR monitor) {
    for (HWND w = FindWindowW(L"NotNow.Panel", nullptr); w;
         w = FindWindowExW(nullptr, w, L"NotNow.Panel", nullptr)) {
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        if (pid == GetCurrentProcessId() && MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST) == monitor) return w;
    }
    return nullptr;
}
static void position() {
    if (!tray) return;
    HMONITOR primary = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    HWND ownPanel = panelEnabled ? panelOnMonitor(primary) : nullptr;
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(primary, &mi);
    cell = MulDiv(30, GetDpiForWindow(tray), 96);
    // Indicators come first, then the drawer button when some icons sit in the drawer, then the pinned icons.
    int count = leadCells() + (hasChevron() ? 1 : 0);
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
        if (vertical()) {
            // A column above the volume button at the bottom of the band, as wide as the bar.
            int length = width;
            RECT strip = panel::band(mi.rcMonitor, band, panelEdge);
            target = {strip.left + margin, strip.bottom - panel::trayInsetVertical(panelMargin, (int)dpi) - length, 0, 0};
            target.right = target.left + bar;
            target.bottom = target.top + length;
        } else {
            target = {mi.rcMonitor.right - panel::trayInset(panelMargin, (int)dpi) - width,
                      (panelEdge == panel::Edge::Bottom ? mi.rcMonitor.bottom - band : mi.rcMonitor.top) + margin, 0, 0};
            target.right = target.left + width;
            target.bottom = target.top + bar;
        }
        // The panel may have put the tray elsewhere in the bar (edit mode, `[appearance] panelOrder`): it publishes the
        // screen position of the slot in a window property (panel.cpp publishTray).
        if (auto at = ownPanel ? (ULONG_PTR)GetPropW(ownPanel, L"NotNow.TrayAt") : 0) {
            int w = (int)(target.right - target.left), h = (int)(target.bottom - target.top);
            target.left = (LONG)(UINT)(at & 0xFFFFFFFF);
            target.top = (LONG)(UINT)(at >> 32);
            target.right = target.left + w;
            target.bottom = target.top + h;
        }
    }
    // Keep the tray directly above the panel bar, but never above an app's menu that is open over the panel:
    // only reorder when a panel window has ended up above the tray.
    HWND insertAfter = nullptr;
    if (ownPanel) {
        bool above = false;
        for (HWND w = GetWindow(tray, GW_HWNDPREV); w && !above; w = GetWindow(w, GW_HWNDPREV)) above = w == ownPanel;
        if (above) {
            auto beforePanel = GetWindow(ownPanel, GW_HWNDPREV);
            insertAfter = beforePanel ? beforePanel : HWND_TOPMOST;
        }
    }
    SetWindowPos(tray, nullptr, target.left, target.top, target.right - target.left, target.bottom - target.top,
                 SWP_NOACTIVATE | SWP_NOZORDER);
    if (insertAfter) SetWindowPos(tray, insertAfter, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    // Hidden while a fullscreen game covers the monitor, and whenever the panel it lives in is hidden.
    bool covered = coveringForeground(primary) != nullptr;
    if (ownPanel)
        // Also while the panel is auto-hidden, sliding or editing, and when the tray is overflowed or a hidden part of the bar.
        covered = covered || !IsWindowVisible(ownPanel) || GetPropW(ownPanel, L"NotNow.Concealed") != nullptr ||
                  GetPropW(ownPanel, L"NotNow.TrayOverflow") != nullptr ||
                  GetPropW(ownPanel, L"NotNow.PanelEditing") != nullptr ||
                  GetPropW(ownPanel, L"NotNow.TrayOff") != nullptr;
    ShowWindow(tray, count && !covered ? SW_SHOWNOACTIVATE : SW_HIDE);
    InvalidateRect(tray, nullptr, FALSE);
    // Let the panel shrink its task area when the tray footprint changes.
    if (!EqualRect(&target, &lastTray) || lastVisible != (count != 0)) {
        lastTray = target;
        lastVisible = count != 0;
        // Repaint the panel right away so its layout follows the new tray width instead of lagging a refresh behind.
        if (ownPanel) InvalidateRect(ownPanel, nullptr, FALSE);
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
    // The sender picks the message posted to its window on a click. System messages (WM_CLOSE, WM_SYSCOMMAND, ...)
    // are not callbacks: refusing everything below WM_USER stops an icon from steering NotNow Shell into other windows.
    if (n.flags & NIF_MESSAGE) it->callback = n.callback >= WM_USER ? n.callback : 0;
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
    return hasChevron() && x >= leadCells() * cell && x < (leadCells() + 1) * cell;
}
// Pinned icon under slot-axis coordinate `x` (see along(); the chevron slot is not an icon).
static Icon* at(int x) {
    if (x < 0) return nullptr;
    int j = lead() + (hasChevron() ? 1 : 0);
    for (auto& i : icons)
        if (!i.hidden && !inDrawerIcon(i)) {
            if (x >= slotStart(j) && x < slotStart(j) + cell) return &i;
            ++j;
        }
    return nullptr;
}
static void callback(Icon& i, UINT event) {
    if (!IsWindow(i.owner) || !i.callback) return;
    POINT pt;
    GetCursorPos(&pt);
    DWORD ownerProcess = 0;
    GetWindowThreadProcessId(i.owner, &ownerProcess);
    if (ownerProcess) AllowSetForegroundWindow(ownerProcess); // only the icon's own program, not every process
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
        drawerGlass.hide();
    }
}
static void togglePin(Icon& icon) {
    if (!traylayout::toggleKey(pinned, icon.exe, icon.key)) return;
    writeConfigValue(host.config, L"tray", L"pinned", traylayout::join(pinned).c_str());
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
    writeConfigValue(host.config, L"tray", L"order", traylayout::join(order).c_str());
    sortIcons();
    position();
    if (drawer && IsWindowVisible(drawer)) InvalidateRect(drawer, nullptr, FALSE);
}
// Renaming uses the same modal card as settings and Files; an empty name restores the application's tooltip.
static HWND editor = nullptr; // the icon editor (below); renaming from it returns the focus to it
static bool editorClass = false;
static bool renaming = false;
static HINSTANCE editorInstance = nullptr;
static void openRename(const Icon& icon) {
    const auto key = icon.key; // the modal loop may reorder/remove the original icon
    auto value = displayName(icon);
    ui::Style st; st.init(host.config, GetDpiForWindow(editor ? editor : tray));
    filesdialog::Spec spec{tr::pick(L"Icon name", L"Имя значка"),
                          tr::pick(L"Leave empty to restore the application's name.", L"Оставьте пустым, чтобы вернуть имя приложения."),
                          tr::pick(L"Save", L"Сохранить"), tr::get(tr::Cancel), nullptr, &value};
    renaming = true;
    bool accepted = filesdialog::ask(device, st, editor ? editor : tray, spec);
    renaming = false;
    if (accepted) {
        while (!value.empty() && iswspace(value.back())) value.pop_back();
        while (!value.empty() && iswspace(value.front())) value.erase(value.begin());
        if (key.find_first_of(L"=[];") == std::wstring::npos)
            writeConfigValue(host.config, L"trayNames", key.c_str(), value.empty() ? nullptr : value.c_str());
        if (value.empty()) names.erase(key); else names[key] = value;
    }
    if (editor) { SetForegroundWindow(editor); InvalidateRect(editor, nullptr, FALSE); }
    InvalidateRect(tray, nullptr, FALSE);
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
    int x, y;
    if (vertical()) {
        // Beside the column, the card's bottom edge level with the tray's.
        bool right = panelEdge == panel::Edge::Left;
        drawerSide = right ? Side::RightOf : Side::LeftOf;
        x = right ? bar.right + (int)(6 * d.s) : bar.left - cardWidth - (int)(6 * d.s);
        y = std::max((int)mi.rcMonitor.top + 8, std::min((int)bar.bottom, (int)mi.rcMonitor.bottom - 8) - cardHeight);
    } else {
        x = std::min((int)bar.left + leadCells() * cell, (int)mi.rcMonitor.right - cardWidth - 8);
        bool above = bar.top > (mi.rcMonitor.top + mi.rcMonitor.bottom) / 2;
        drawerSide = above ? Side::Above : Side::Below;
        y = above ? bar.top - cardHeight - (int)(6 * d.s) : bar.bottom + (int)(6 * d.s);
    }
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
// The style of the two animated surfaces: read from the INI once, again after EV_CONFIG, a system setting change or a new DPI
// (Style::init is ~25 INI reads: per frame it was the biggest idle cost of the core).
static bool drawStyleStale = true;
static const ui::Style& drawStyleFor(HWND w) {
    static ui::Style style;
    static int dpi = 0;
    int now = (int)GetDpiForWindow(w);
    if (drawStyleStale || now != dpi) { style.init(host.config, now); dpi = now; drawStyleStale = false; }
    return style;
}
static bool drawDrawer() {
    if (!trayDirect || drawerT <= 0.001f) return false;
    auto dc = acquire(drawerSurface, drawer);
    if (!dc) return false;
    auto list = drawerIcons();
    auto d = drawerMetrics((int)list.size());
    float s = d.s, margin = d.margin, pad = d.pad;
    ui::Style drawStyle = drawStyleFor(drawer);
    ui::Canvas canvas{dc, device.write, drawStyle};
    RECT r;
    GetClientRect(drawer, &r);
    float radius = ui::radius::Card * s;
    auto card = D2D1::RectF(margin, margin, r.right - margin, r.bottom - margin);
    // The card fades in, grows slightly from the panel edge and slides away from it.
    float shown = ui::ease(drawerT);
    // The pivot is the middle of the edge facing the panel; the card starts shifted towards it.
    bool sideways = drawerSide == Side::RightOf || drawerSide == Side::LeftOf;
    D2D1_POINT_2F pivot = D2D1::Point2F((card.left + card.right) / 2, (card.top + card.bottom) / 2);
    float slide = ui::popupOffset(shown, s);
    if (drawerSide == Side::Above) pivot.y = card.bottom;
    if (drawerSide == Side::Below) pivot.y = card.top, slide = -slide;
    if (drawerSide == Side::RightOf) pivot.x = card.left, slide = -slide;
    if (drawerSide == Side::LeftOf) pivot.x = card.right;
    dc->SetTransform(D2D1::Matrix3x2F::Scale(.94f + .06f * shown, .94f + .06f * shown, pivot) *
                     D2D1::Matrix3x2F::Translation(sideways ? slide : 0, sideways ? 0 : slide));
    dc->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                         D2D1::IdentityMatrix(), shown),
                  nullptr);
    if (glassOn) {
        // Blur window under the drawer: it takes the final card rectangle once the card is mostly open and goes at once on close.
        if (shown > .6f && drawerOpen) {
            RECT frame{};
            GetWindowRect(drawer, &frame);
            drawerGlass.place(drawer, RECT{frame.left + (LONG)card.left, frame.top + (LONG)card.top, frame.left + (LONG)card.right, frame.top + (LONG)card.bottom},
                              theme.bg);
        } else
            drawerGlass.hide();
        glass::decorate(dc, card, glass::Radius * s, theme.bg, s, .22f);
    } else {
    for (int k = 4; k >= 1; --k)
        render::fillRound(dc, D2D1::RectF(card.left - k * 2 * s, card.top - k * s, card.right + k * 2 * s, card.bottom + k * 3 * s),
                          radius + k * 2 * s, render::color(RGB(0, 0, 0), .05f));
    render::fillRound(dc, card, radius, render::color(theme.bg, skin::cardAlpha(popupOpacity)));
    render::strokeRound(dc, D2D1::RectF(card.left + .5f, card.top + .5f, card.right - .5f, card.bottom - .5f), radius,
                        render::color(theme.fg, .10f), 1.f);
    }
    int size = std::max(16, (int)(20 * s + .5f));
    for (size_t k = 0; k < list.size(); ++k) {
        float x = margin + pad + (k % d.columns) * (float)cell, y = margin + pad + (k / d.columns) * (float)cell;
        // Icons pop in one after another; the hovered one swells a little.
        float entrance = ui::ease(motion::staggerProgress(drawerT, k)), amount = k < 256 ? drawerAmt[k] : 0.f;
        float held = drawerPress.of(iconMotionId(*list[k]));
        auto backing = ui::pressedBox(D2D1::RectF(x + 2 * s, y + 2 * s, x + cell - 2 * s, y + cell - 2 * s), held, s);
        if (amount > .01f)
            render::fillRound(dc, backing, ui::radius::Base * s,
                              render::color(theme.fg, .12f * amount));
        ui::pressShade(canvas, backing, ui::radius::Button, held);
        if (auto bitmap = iconBitmap(dc, *list[k], size)) {
            float scale = (.55f + .45f * entrance) * (1.f + .12f * amount) * (1 - ui::press::Scale * held), half = size * scale / 2;
            float cx = x + cell / 2.f, cy = y + cell / 2.f + (1 - entrance) * 6 * s;
            dc->DrawBitmap(bitmap, D2D1::RectF(cx - half, cy - half, cx + half, cy + half), entrance,
                           D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        }
    }
    // Caption: tooltip of the hovered icon, otherwise how to pin.
    std::wstring hint = drawerHover >= 0 && drawerHover < (int)list.size() && !displayName(*list[drawerHover]).empty()
                            ? displayName(*list[drawerHover])
                            : tr::get(tr::DrawerHint);
    RECT box{(LONG)(card.left + pad + 2 * s), (LONG)(card.bottom - d.caption - pad / 2), (LONG)(card.right - pad),
             (LONG)(card.bottom - pad / 2)};
    render::text(dc, device.write, hint, box, fontFace.c_str(), ui::font::Caption * s, DWRITE_FONT_WEIGHT_NORMAL,
                 render::color(theme.fg, .75f));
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
                auto hovered = drawerIcons(); // programs expect a mouse move before the buttons, as on the panel
                if (index >= 0 && index < (int)hovered.size()) callback(*hovered[index], WM_MOUSEMOVE);
                kick();
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            drawerPress.up(); kick();
            if (drawerHover >= 0) {
                drawerHover = -1;
                kick();
            }
            return 0;
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN: {
            // Many programs only show their menu after the button went down and up on their icon.
            if (!drawerOpen) return 0;
            int index = drawerHit(GET_X_LPARAM(b), GET_Y_LPARAM(b));
            auto list = drawerIcons();
            if (index >= 0 && index < (int)list.size()) { drawerPress.down(iconMotionId(*list[index])); kick(); }
            if (index >= 0 && index < (int)list.size() && !modifierClick(*list[index], m)) forward(*list[index], m);
            return 0;
        }
        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
        case WM_MBUTTONUP: {
            if (!drawerOpen) return 0;
            drawerPress.up(); kick();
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
                    coveringForeground(MonitorFromWindow(tray, MONITOR_DEFAULTTOPRIMARY)))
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
    double now = vsync::nowMs();
    float dt = (float)std::min(100.0, now - lastTick) / 1000.f;
    lastTick = now;
    bool active = false;
    active |= stripPress.step(dt, ui::reducedMotion());
    active |= drawerPress.step(dt, ui::reducedMotion());
    // Hover glows use the kit's shared curve and speed, like every other window (ui::approach; reduced motion is instant).
    for (int j = 0; j < 260; ++j) active |= ui::approach(slotAmt[j], j == hover ? 1.f : 0.f, dt, ui::time::Hover);
    for (int k = 0; k < 256; ++k) active |= ui::approach(drawerAmt[k], k == drawerHover ? 1.f : 0.f, dt, ui::time::Hover);
    float target = drawerOpen ? 1.f : 0.f;
    if (drawerT != target) {
        drawerT = std::clamp(drawerT + (target > drawerT ? 1.f : -1.f) * (ui::reducedMotion() ? 1.f : dt / (drawerOpen ? ui::time::Open : ui::time::Close)), 0.f, 1.f);
        if ((target > 0.f && drawerT >= 1.f) || (target == 0.f && drawerT <= 0.f)) drawerT = target;
        active = true;
    }
    if (!drawerOpen && drawerT <= 0.f && drawer && IsWindowVisible(drawer)) hideDrawerNow();
    if (noticeVisible) { // the notification card: in, pointer feedback, out
        if (noticeT < 1.f) {
            noticeT = ui::reducedMotion() ? 1.f : std::min(1.f, noticeT + dt / (ui::time::Notice * 1.25f));
            active = true;
        }
        active |= ui::approach(cardHoverAmt, cardHover ? 1.f : 0.f, dt, ui::time::Hover);
        active |= ui::approach(cardPressAmt, cardDown ? 1.f : 0.f, dt, ui::time::Press);
        active |= ui::approach(closeHoverAmt, closeHover ? 1.f : 0.f, dt, ui::time::Hover);
        if (noticeLeaving) {
            noticeOut = std::min(1.f, noticeOut + dt / NoticeLeave);
            active = true;
            if (noticeOut >= 1.f) finishNotice();
        }
    }
    for (auto& i : icons)
        if (i.appear < 1.f) {
            i.appear = ui::reducedMotion() ? 1.f : std::min(1.f, i.appear + dt / ui::time::Slow);
            active = true;
        }
    InvalidateRect(tray, nullptr, FALSE);
    if (drawer && IsWindowVisible(drawer)) InvalidateRect(drawer, nullptr, FALSE);
    if (balloon && noticeVisible) InvalidateRect(balloon, nullptr, FALSE);
    if (!active) {
        pump.enable(false);
        animRunning = false;
    }
}
// One module: `icon` and `text` are the centres of its icon and (two-cell modules) percentage, `pill` the hover
// background covering the whole slot; `amount` is the hover glow.
static void drawIndicator(ID2D1DeviceContext* dc, const Indicator& i, D2D1_POINT_2F icon, D2D1_POINT_2F text,
                          const D2D1_RECT_F& pill, float s, float amount) {
    float cx = icon.x, cy = icon.y;
    if (amount > .01f) render::fillRound(dc, pill, ui::radius::Button * s, render::color(theme.fg, .12f * amount));
    float alpha = .72f + .23f * amount;
    auto ink = render::color(theme.fg, alpha);
    auto percent = [&](int value, D2D1_COLOR_F color) {
        RECT box{(LONG)(text.x - cell / 2.f), (LONG)(text.y - cell / 2.f), (LONG)(text.x + cell / 2.f), (LONG)(text.y + cell / 2.f)};
        render::text(dc, device.write, std::to_wstring(value) + L"%", box, fontFace.c_str(), ui::font::scaled(vertical() ? 10.f : 11.5f) * s,
                     DWRITE_FONT_WEIGHT_SEMI_BOLD, color, DWRITE_TEXT_ALIGNMENT_CENTER);
    };
    if (i.kind == Indicator::Layout) {
        RECT box{(LONG)(cx - cell / 2.f + 1 * s), (LONG)(cy - cell / 2.f), (LONG)(cx + cell / 2.f - 1 * s), (LONG)(cy + cell / 2.f)};
        render::text(dc, device.write, i.text, box, fontFace.c_str(), ui::font::scaled(11.5f) * s, DWRITE_FONT_WEIGHT_SEMI_BOLD, ink,
                     DWRITE_TEXT_ALIGNMENT_CENTER);
        return;
    }
    if (i.kind == Indicator::Media) { // a music note: it is a player (the buttons are in its window); accent while something plays
        RECT box{(LONG)(cx - cell / 2.f), (LONG)(cy - cell / 2.f), (LONG)(cx + cell / 2.f), (LONG)(cy + cell / 2.f)};
        render::text(dc, device.write, std::wstring(1, (wchar_t)0xE8D6), box, L"Segoe Fluent Icons", 17.f * s, DWRITE_FONT_WEIGHT_NORMAL,
                     i.playing ? render::color(theme.accent, .75f + .25f * amount) : ink, DWRITE_TEXT_ALIGNMENT_CENTER);
        return;
    }
    if (i.kind == Indicator::Devices) { // a keyboard glyph and the percentage in the warning colour: some device needs charging
        RECT box{(LONG)(cx - cell / 2.f), (LONG)(cy - cell / 2.f), (LONG)(cx + cell / 2.f), (LONG)(cy + cell / 2.f)};
        render::text(dc, device.write, std::wstring(1, (wchar_t)0xE765), box, L"Segoe Fluent Icons", 16.f * s, DWRITE_FONT_WEIGHT_NORMAL,
                     render::color(theme.danger), DWRITE_TEXT_ALIGNMENT_CENTER);
        percent(i.level, render::color(theme.danger));
        return;
    }
    if (i.kind == Indicator::System) { // three mini meters side by side: processor, memory, graphics card
        float barW = 4.f * s, gap = 3.f * s, barH = 16.f * s, total = 3 * barW + 2 * gap, left = cx - total / 2.f, bottom = cy + barH / 2.f;
        int levels[3] = {i.cpu, i.memory, i.gpuKnown ? i.gpu : -1};
        for (int b = 0; b < 3; ++b) {
            float x = left + b * (barW + gap);
            render::fillRound(dc, D2D1::RectF(x, bottom - barH, x + barW, bottom), 2.f * s, render::color(theme.fg, .16f * alpha));
            if (levels[b] < 0) continue;
            float h = (float)sysmon::barHeight(levels[b], (int)barH, std::max(2, (int)(2 * s)));
            if (h > 0) render::fillRound(dc, D2D1::RectF(x, bottom - h, x + barW, bottom), 2.f * s, render::color(theme.accent, (.6f + .4f * amount) * alpha));
        }
        return;
    }
    if (i.kind == Indicator::Files || i.kind == Indicator::Sound) {
        float dim = i.kind == Indicator::Sound && i.muted ? .55f : 1.f;
        auto box = D2D1::RectF(cx - cell / 2.f, cy - cell / 2.f, cx + cell / 2.f, cy + cell / 2.f);
        glyphs::draw(dc, device.d2dFactory, i.kind == Indicator::Sound ? glyphs::Kind::Sound : glyphs::Kind::Files, box,
                     s * .72f, render::color(theme.fg, alpha * dim));
        if (i.kind == Indicator::Sound) {
            if (i.muted) { // slashed speaker
                ID2D1SolidColorBrush* brush = nullptr;
                dc->CreateSolidColorBrush(render::color(theme.accent), &brush);
                if (brush) glyphs::line(dc, device.d2dFactory, brush, D2D1::Point2F(cx - 7 * s, cy - 7 * s), D2D1::Point2F(cx + 7 * s, cy + 7 * s), 1.6f * s);
                render::release(brush);
            }
            percent(i.level, render::color(theme.fg, alpha * dim));
        }
        return;
    }
    ID2D1SolidColorBrush* brush = nullptr;
    dc->CreateSolidColorBrush(ink, &brush);
    auto* factory = device.d2dFactory;
    if (brush && factory) {
        if (i.kind == Indicator::Quick) {
            // Two sliders: a track with a knob each.
            float w = 1.6f * s;
            for (int row = 0; row < 2; ++row) {
                float y = cy + (row ? 3.6f : -3.6f) * s, knob = cx + (row ? -2.5f : 2.5f) * s;
                glyphs::line(dc, factory, brush, D2D1::Point2F(cx - 7 * s, y), D2D1::Point2F(cx + 7 * s, y), w);
                dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(knob, y), 2.4f * s, 2.4f * s), brush);
            }
        } else if (i.kind == Indicator::Network) {
            float w = 1.6f * s;
            if (i.link == 1) {
                // Ethernet: a plug (body with three contacts).
                dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 6 * s, cy - 4.5f * s, cx + 6 * s, cy + 3.5f * s), 2 * s, 2 * s), brush, w);
                for (int k = -1; k <= 1; ++k) glyphs::line(dc, factory, brush, D2D1::Point2F(cx + k * 3.2f * s, cy - 1 * s), D2D1::Point2F(cx + k * 3.2f * s, cy + 1.5f * s), w);
                glyphs::line(dc, factory, brush, D2D1::Point2F(cx, cy + 3.5f * s), D2D1::Point2F(cx, cy + 6.5f * s), w);
            } else {
                dc->SetTransform(D2D1::Matrix3x2F::Identity());
                auto origin = D2D1::Point2F(cx, cy + 5 * s);
                ID2D1SolidColorBrush* dim = nullptr;
                dc->CreateSolidColorBrush(render::color(theme.fg, i.link ? alpha : .38f), &dim);
                if (dim) {
                    for (int k = 1; k <= 3; ++k) glyphs::arc(dc, factory, dim, origin, 3.6f * k * s, -135, 90, w);
                    dc->FillEllipse(D2D1::Ellipse(origin, 1.4f * s, 1.4f * s), dim);
                    if (!i.link) glyphs::line(dc, factory, dim, D2D1::Point2F(cx - 7 * s, cy - 6 * s), D2D1::Point2F(cx + 7 * s, cy + 6.5f * s), w);
                }
                render::release(dim);
            }
        } else {
            // Battery: outline, level fill, mains bolt; red when low and not charging.
            float w = 1.5f * s, bodyW = 17 * s, bodyH = 9.5f * s, x0 = cx - bodyW / 2 - 1 * s, y0 = cy - bodyH / 2;
            bool low = i.level <= 20 && !i.charging;
            ID2D1SolidColorBrush* fill = nullptr;
            dc->CreateSolidColorBrush(low ? render::color(theme.danger) : render::color(i.charging ? theme.accent : theme.fg, alpha), &fill);
            dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x0, y0, x0 + bodyW, y0 + bodyH), 2.2f * s, 2.2f * s), brush, w);
            dc->FillRectangle(D2D1::RectF(x0 + bodyW + 1 * s, cy - 2 * s, x0 + bodyW + 3 * s, cy + 2 * s), brush);
            if (fill) {
                float inner = (bodyW - 5 * s) * std::clamp(i.level, 3, 100) / 100.f;
                dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x0 + 2.5f * s, y0 + 2.5f * s, x0 + 2.5f * s + inner, y0 + bodyH - 2.5f * s), 1 * s, 1 * s), fill);
            }
            render::release(fill);
            percent(i.level, low ? render::color(theme.danger) : render::color(theme.fg, alpha));
        }
    }
    render::release(brush);
}
constexpr UINT_PTR IndicatorTimer = 101;
static void syncIndicators() {
    if (!tray) return;
    tr::setLanguage(ini(host.config, L"ui", L"language", L"auto"));
    loadIndicators();
    refreshIndicators();
    if (std::find(wantedIndicators.begin(), wantedIndicators.end(), Indicator::Media) != wantedIndicators.end()) mediaService.start(tray, MediaMsg);
    else mediaService.stop();
    if (std::find(wantedIndicators.begin(), wantedIndicators.end(), Indicator::System) != wantedIndicators.end()) systemSampler.start();
    else systemSampler.stop();
    if (wantedIndicators.empty())
        KillTimer(tray, IndicatorTimer);
    else
        SetTimer(tray, IndicatorTimer, 1000, nullptr);
    position();
}
// ---- Charge of the wireless devices: read every two minutes on a worker; the panel shows a low one and says it once ----------
// The quick settings read the same devices (device_battery.hpp) and share the file that remembers sleeping ones. A device at
// 15 % or less that is not charging gets one notice; it may speak again after a charge above 30 %.
constexpr UINT DevicesMsg = WM_APP + 33;
static std::thread deviceThread;
static HANDLE deviceStop = nullptr;
static std::set<std::wstring> deviceWarned;
static std::wstring deviceMemoryFile() {
    wchar_t base[MAX_PATH]{};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH)) return L"";
    std::wstring dir = std::wstring(base) + L"\\NotNow";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\device-battery.txt";
}
static void deviceWorker(HWND target, std::wstring config) {
    auto file = deviceMemoryFile();
    DWORD wait = 3000; // the first read soon after the start
    while (WaitForSingleObject(deviceStop, wait) == WAIT_TIMEOUT) {
        wait = 120000;
        if (!GetPrivateProfileIntW(L"quick", L"devices", 1, config.c_str())) continue;
        auto* list = new std::vector<battery::Device>(file.empty() ? battery::read() : battery::readRemembering(file));
        if (!PostMessageW(target, DevicesMsg, 0, (LPARAM)list)) delete list;
    }
}
static void receiveDevices(std::vector<battery::Device>* in) {
    std::unique_ptr<std::vector<battery::Device>> list(in);
    deviceList = *list;
    for (auto& d : deviceList) {
        if (d.percent > 30 || d.charging == 1) deviceWarned.erase(d.name);
        if (d.ageSeconds == 0 && battery::isLow(d) && deviceWarned.insert(d.name).second)
            receiveToast(new IncomingToast{L"NotNow Shell", L"", d.name + L" " + std::to_wstring(d.percent) + L"%",
                                           tr::pick(L"The battery is low: time to charge it.", L"Батарея садится: пора зарядить.")});
    }
    if (refreshIndicators()) {
        position();
        kick();
    }
}
static void startDevices() {
    if (deviceThread.joinable() || safemode::active() || !realDesktop()) return;
    deviceStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    deviceThread = std::thread(deviceWorker, tray, std::wstring(host.config));
}
static void stopDevices() {
    if (deviceStop) SetEvent(deviceStop);
    if (deviceThread.joinable()) deviceThread.join();
    if (deviceStop) CloseHandle(deviceStop);
    deviceStop = nullptr;
}
// The screen point where a flyout hangs when it belongs to the tray position `along` (pixels from the tray's start): the open side of the bar.
static POINT flyoutPoint(int along) {
    RECT window{};
    GetWindowRect(tray, &window);
    if (vertical()) return {panelEdge == panel::Edge::Left ? window.right : window.left, window.top + along};
    return {window.left + along, panelEdge == panel::Edge::Bottom ? window.top : window.bottom};
}
static void activateIndicator(int slot, bool middle) {

    if (slot < 0 || slot >= lead()) return;
    const auto& i = indicators[slot];
    if (!middle) { // opening something: no stale tooltip and no second popup next to it
        tip.hideNow();
        tipMuted = slot;
        closeDrawer();
    }
    if (middle) {
        if (i.kind == Indicator::Sound) {
            toggleVolumeMute();
            SetTimer(tray, IndicatorTimer, 30, nullptr); // redraw soon with the new state
        }
        if (i.kind == Indicator::Media) mediaService.send(media::Command::Next);
        return;
    }
    if (i.kind == Indicator::Layout) {
        // Next installed layout for the focused window (the same request the language bar sends); the tray window
        // itself never takes the focus.
        if (auto foreground = GetForegroundWindow()) {
            HKL layouts[32];
            int count = GetKeyboardLayoutList(32, layouts);
            HKL current = GetKeyboardLayout(GetWindowThreadProcessId(foreground, nullptr));
            int at = 0;
            for (int k = 0; k < count; ++k)
                if ((UINT_PTR)layouts[k] == (UINT_PTR)current) at = k;
            if (count > 1) PostMessageW(foreground, WM_INPUTLANGCHANGEREQUEST, 0, (LPARAM)layouts[(at + 1) % count]);
        }
        SetTimer(tray, IndicatorTimer, 150, nullptr); // look again soon, then back to the slow poll
    } else if (i.kind == Indicator::Files)
        command(host, OpenFiles);
    else {
        // The mixer, network and power flyouts open next to the module: pass where its open side is on screen.
        auto anchor = flyoutPoint(slotStart(slot) + slotLength(slot) / 2);
        int x = anchor.x, y = anchor.y;
        if (i.kind == Indicator::Media) { // the player flyout: cover, title, progress and the buttons
            auto arguments = L"--media --config \"" + std::wstring(host.config) + L"\" --anchor " + std::to_wstring(x) + L" " + std::to_wstring(y);
            run(tray, L"NotNowQuick.exe", arguments.c_str());
            return;
        }
        if (i.kind == Indicator::System) { // the load meters: a click opens the Task Manager
            run(tray, L"taskmgr.exe");
            return;
        }
        if (i.kind == Indicator::Quick || i.kind == Indicator::Devices) { // its own flyout (the cards of the devices are in it): toggles tiles and sliders, not a card of the core
            auto arguments = L"--quick --config \"" + std::wstring(host.config) + L"\" --anchor " + std::to_wstring(x) + L" " + std::to_wstring(y);
            run(tray, L"NotNowQuick.exe", arguments.c_str());
            return;
        }
        command(host, i.kind == Indicator::Sound ? OpenSound : i.kind == Indicator::Network ? OpenNetwork : OpenPower,
                MAKELPARAM((short)x, (short)y));
    }
}
// ---- Icon editor: order, panel/drawer and names of the application icons in one place -------------------------------
// Opened by a right click on the chevron (or on the free part of the tray). Rows follow the icon order; buttons move an
// icon within its strip, the switch moves it between the panel and the drawer, the pencil renames it.
// Keyboard: Up/Down select, Ctrl+Up/Down move, Space panel/drawer, F2 rename, Esc close.
static render::Surface editorSurface;
static vsync::Pump editorFrames;
static ui::Press editorPress;
static float editorOpen = 0;
static bool editorClosing = false;
static double editorLast = 0;
static std::map<std::pair<std::wstring, int>, float> editorHovers;
static std::map<std::pair<std::wstring, int>, int> editorIds;
static std::pair<std::wstring, int> editorHot;
static int editorId(const std::wstring& key, int part) {
    auto item = std::make_pair(key, part);
    auto found = editorIds.find(item);
    if (found != editorIds.end()) return found->second;
    int id = (int)editorIds.size() + 1;
    editorIds[item] = id;
    return id;
}
static void wakeEditor() {
    if (!editor) return;
    if (!editorLast) editorLast = vsync::nowMs();
    if (!editorFrames.running()) editorFrames.start(editor, WM_TIMER, 9001);
    editorFrames.enable(true);
}
static int editorSel = 0, editorHover = -1, editorHoverPart = -1;
static std::vector<std::wstring> editorKeys; // icon keys in row order, rebuilt on every paint
enum EditorPart { PartRow = 0, PartUp, PartDown, PartPin, PartRename };
struct EditorMetrics {
    float s, header, row, footer, width;
};
static EditorMetrics editorMetrics() {
    float s = GetDpiForWindow(editor ? editor : tray) / 96.f;
    return {s, 56 * s, 44 * s, 36 * s, 400 * s};
}
static std::vector<Icon*> editorIcons() {
    std::vector<Icon*> list;
    for (auto& i : icons)
        if (!i.hidden) list.push_back(&i);
    return list;
}
// Button boxes of one row, right to left: switch, pencil, down, up.
static D2D1_RECT_F editorPart(int row, int part) {
    auto m = editorMetrics();
    float top = m.header + row * m.row, cy = top + m.row / 2, right = m.width - 12 * m.s, size = 28 * m.s;
    float switchWidth = collapse ? 38 * m.s : 0;
    if (part == PartPin) return D2D1::RectF(right - switchWidth, cy - 10 * m.s, right, cy + 10 * m.s);
    float x = right - switchWidth - (collapse ? 10 * m.s : 0);
    int slot = part == PartRename ? 0 : part == PartDown ? 1 : 2;
    x -= (slot + 1) * size + slot * 2 * m.s;
    return D2D1::RectF(x, cy - size / 2, x + size, cy + size / 2);
}
static void editorHit(int x, int y, int& row, int& part) {
    auto m = editorMetrics();
    row = part = -1;
    auto list = editorIcons();
    if (y < m.header) return;
    int index = (int)((y - m.header) / m.row);
    if (index < 0 || index >= (int)list.size()) return;
    row = index;
    part = PartRow;
    for (int p : {PartUp, PartDown, PartPin, PartRename}) {
        if (p == PartPin && !collapse) continue;
        auto box = editorPart(index, p);
        if (x >= box.left && x < box.right && y >= box.top && y < box.bottom) part = p;
    }
}
static void editorResize() {
    if (!editor) return;
    auto m = editorMetrics();
    int rows = std::max<int>(1, (int)editorIcons().size());
    RECT bar{};
    GetWindowRect(tray, &bar);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(tray, MONITOR_DEFAULTTONEAREST), &mi);
    int width = (int)m.width, height = std::min((int)(m.header + rows * m.row + m.footer), (int)(mi.rcWork.bottom - mi.rcWork.top - 24));
    int x = std::clamp((int)bar.right - width, (int)mi.rcWork.left + 12, (int)mi.rcWork.right - width - 12);
    int y = panelEdge == panel::Edge::Bottom ? bar.top - height - (int)(8 * m.s) : bar.bottom + (int)(8 * m.s);
    if (vertical()) {
        x = panelEdge == panel::Edge::Left ? bar.right + (int)(8 * m.s) : bar.left - width - (int)(8 * m.s);
        y = std::clamp((int)bar.top, (int)mi.rcWork.top + 12, (int)mi.rcWork.bottom - height - 12);
    }
    y = std::clamp(y, (int)mi.rcWork.top + 12, std::max((int)mi.rcWork.top + 12, (int)mi.rcWork.bottom - height - 12));
    SetWindowPos(editor, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE);
}
static void drawEditor() {
    auto dc = acquire(editorSurface, editor);
    if (!dc) return;
    auto m = editorMetrics();
    float s = m.s;
    RECT r;
    GetClientRect(editor, &r);
    ui::Style st;
    st.init(host.config, GetDpiForWindow(editor));
    ui::Canvas c{dc, device.write, st};
    dc->Clear(render::color(theme.bg, 0));
    float visible = ui::ease(editorOpen), offset = ui::popupOffset(visible, s);
    dc->SetTransform(D2D1::Matrix3x2F::Translation(vertical() ? (panelEdge == panel::Edge::Left ? -offset : offset) : 0,
                                                vertical() ? 0 : panelEdge == panel::Edge::Bottom ? offset : -offset));
    dc->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                       D2D1::IdentityMatrix(), visible), nullptr);
    ui::card(c, render::rect(r), L"", skin::cardAlpha(st.popupOpacity));
    auto list = editorIcons();
    editorKeys.clear();
    RECT title{(LONG)(16 * s), (LONG)(8 * s), r.right - (LONG)(16 * s), (LONG)(32 * s)};
    c.text(tr::pick(L"Tray icons", L"Значки трея"), title, ui::font::Title, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg());
    RECT sub{(LONG)(16 * s), (LONG)(30 * s), r.right - (LONG)(16 * s), (LONG)(50 * s)};
    c.text(collapse ? tr::pick(L"Order, names, and which icons stay on the panel", L"Порядок, имена и какие значки остаются на панели")
                    : tr::pick(L"Order and names of the icons", L"Порядок и имена значков"),
           sub, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
    ui::divider(c, 0, (float)r.right, m.header - 2 * s);
    if (list.empty()) {
        RECT none{(LONG)(16 * s), (LONG)m.header, r.right - (LONG)(16 * s), (LONG)(m.header + m.row)};
        c.text(tr::pick(L"No application icons yet", L"Значков приложений пока нет"), none, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL,
               c.fg(ui::alpha::TextDim));
    }
    int size = std::max(16, (int)(20 * s + .5f));
    for (size_t k = 0; k < list.size(); ++k) {
        auto& icon = *list[k];
        editorKeys.push_back(icon.key);
        float top = m.header + k * m.row;
        if (top > r.bottom - m.footer) break;
        auto box = D2D1::RectF(6 * s, top + 2 * s, r.right - 6 * s, top + m.row - 2 * s);
        bool selected = (int)k == editorSel;
        float rowHot = editorHovers[{icon.key, PartRow}];
        float held = editorPress.of(editorId(icon.key, PartRow));
        box = ui::pressedBox(box, held, s);
        if (selected || rowHot > 0) c.fill(box, ui::radius::Row, c.fg(selected ? .10f : ui::alpha::Hover * rowHot));
        ui::pressShade(c, box, ui::radius::Row, held);
        if (auto bitmap = iconBitmap(dc, icon, size)) {
            float cy = top + m.row / 2;
            dc->DrawBitmap(bitmap, D2D1::RectF(16 * s, cy - size / 2.f, 16 * s + size, cy + size / 2.f), 1.f,
                           D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        }
        float textRight = editorPart((int)k, PartUp).left - 8 * s;
        RECT name{(LONG)(48 * s), (LONG)(top + 4 * s), (LONG)textRight, (LONG)(top + m.row / 2 + 2 * s)};
        RECT exe{(LONG)(48 * s), (LONG)(top + m.row / 2), (LONG)textRight, (LONG)(top + m.row - 4 * s)};
        auto shown = displayName(icon);
        c.text(shown.empty() ? icon.exe : shown, name, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.95f));
        c.text(icon.exe, exe, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
        auto button = [&](int part, const wchar_t* glyph) {
            auto b = editorPart((int)k, part);
            ui::State state;
            state.hot = editorHovers[{icon.key, part}];
            state.pressed = editorPress.of(editorId(icon.key, part));
            ui::button(c, b, glyph, ui::Kind::Normal, state);
        };
        button(PartUp, L"↑");
        button(PartDown, L"↓");
        button(PartRename, L"✎");
        if (collapse) {
            ui::State state;
            state.hot = editorHovers[{icon.key, PartPin}];
            state.pressed = editorPress.of(editorId(icon.key, PartPin));
            ui::toggle(c, editorPart((int)k, PartPin), !inDrawerIcon(icon), state);
        }
    }
    ui::divider(c, 0, (float)r.right, r.bottom - m.footer);
    RECT foot{(LONG)(16 * s), (LONG)(r.bottom - m.footer), r.right - (LONG)(16 * s), r.bottom};
    c.text(collapse ? tr::pick(L"Ctrl+↑↓ order · Space panel/drawer · F2 rename · Esc close", L"Ctrl+↑↓ порядок · Пробел панель/ящик · F2 имя · Esc закрыть")
                    : tr::pick(L"Ctrl+↑↓ order · F2 rename · Esc close", L"Ctrl+↑↓ порядок · F2 имя · Esc закрыть"),
           foot, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::Hint));
    dc->PopLayer();
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
    editorSurface.end();
    if (!editorSurface.ok()) dropBitmaps();
}
static Icon* editorIcon(int row) {
    auto list = editorIcons();
    return row >= 0 && row < (int)list.size() ? list[row] : nullptr;
}
static void editorApply(int row, int part) {
    auto icon = editorIcon(row);
    if (!icon) return;
    auto key = icon->key;
    if (part == PartUp || part == PartDown) moveIcon(*icon, part == PartUp ? -1 : 1);
    else if (part == PartPin && collapse) togglePin(*icon);
    else if (part == PartRename) {
        openRename(*icon);
        return;
    }
    auto list = editorIcons(); // the selection follows the moved icon
    for (size_t k = 0; k < list.size(); ++k)
        if (list[k]->key == key) editorSel = (int)k;
    editorResize();
    InvalidateRect(editor, nullptr, FALSE);
}
static void destroyEditor() {
    if (!editor) return;
    editorFrames.stop();
    auto window = editor;
    editor = nullptr;
    editorSurface.detach();
    DestroyWindow(window);
}
static void closeEditor() {
    if (!editor || editorClosing) return;
    editorClosing = true;
    editorPress.up();
    wakeEditor();
}
static LRESULT CALLBACK editorProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (editorClosing && (m == WM_LBUTTONDOWN || m == WM_LBUTTONUP || m == WM_LBUTTONDBLCLK || m == WM_KEYDOWN)) return 0;
    switch (m) {
        case WM_TIMER:
            if (a == 9001) {
                editorFrames.ack();
                double now = vsync::nowMs();
                float dt = (float)std::clamp((now - editorLast) / 1000, 0.0, .05);
                editorLast = now;
                bool moving = motion::popupStep(editorOpen, !editorClosing, dt, ui::reducedMotion());
                moving |= editorPress.step(dt, ui::reducedMotion());
                for (auto& item : editorHovers) moving |= ui::approach(item.second, item.first == editorHot ? 1.f : 0.f, dt, ui::time::Hover);
                if (editorClosing && editorOpen == 0) { destroyEditor(); return 0; }
                InvalidateRect(w, nullptr, FALSE);
                if (!moving) { editorFrames.enable(false); editorLast = 0; }
            }
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            drawEditor();
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_MOUSEMOVE: {
            int row, part;
            editorHit(GET_X_LPARAM(b), GET_Y_LPARAM(b), row, part);
            if (row != editorHover || part != editorHoverPart) {
                editorHover = row;
                editorHoverPart = part;
                auto icon = editorIcon(row);
                editorHot = {icon ? icon->key : L"", part};
                editorHovers[editorHot];
                wakeEditor();
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            editorHover = editorHoverPart = -1;
            editorHot = {};
            wakeEditor();
            return 0;
        case WM_LBUTTONDOWN: {
            int row, part; editorHit(GET_X_LPARAM(b), GET_Y_LPARAM(b), row, part);
            if (auto icon = editorIcon(row)) { editorPress.down(editorId(icon->key, part)); SetCapture(w); wakeEditor(); }
            return 0;
        }
        case WM_CAPTURECHANGED: editorPress.up(); wakeEditor(); return 0;
        case WM_LBUTTONUP: {
            int row, part;
            editorHit(GET_X_LPARAM(b), GET_Y_LPARAM(b), row, part);
            auto icon = editorIcon(row);
            bool apply = icon && editorPress.held && editorPress.key == editorId(icon->key, part);
            editorPress.up(); if (GetCapture() == w) ReleaseCapture(); wakeEditor();
            if (!apply) return 0;
            editorSel = row;
            if (part > PartRow) editorApply(row, part);
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        }
        case WM_LBUTTONDBLCLK: {
            int row, part;
            editorHit(GET_X_LPARAM(b), GET_Y_LPARAM(b), row, part);
            if (row >= 0 && part == PartRow) editorApply(row, PartRename);
            return 0;
        }
        case WM_KEYDOWN: {
            int count = (int)editorIcons().size();
            bool ctrl = GetKeyState(VK_CONTROL) < 0;
            if (a == VK_ESCAPE) closeEditor();
            else if ((a == VK_UP || a == VK_DOWN) && ctrl) editorApply(editorSel, a == VK_UP ? PartUp : PartDown);
            else if ((a == VK_UP || a == VK_DOWN) && count) {
                editorSel = (editorSel + (a == VK_UP ? count - 1 : 1)) % count;
                InvalidateRect(w, nullptr, FALSE);
            } else if (a == VK_SPACE) editorApply(editorSel, PartPin);
            else if (a == VK_F2 || a == VK_RETURN) editorApply(editorSel, PartRename);
            return 0;
        }
        case WM_ACTIVATE:
            // Losing the focus closes the editor, except to its own rename box.
            if (LOWORD(a) == WA_INACTIVE && !renaming) PostMessageW(w, WM_CLOSE, 0, 0);
            return 0;
        case WM_CLOSE: closeEditor(); return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
static void openEditor() {
    if (!trayDirect) return; // the editor draws with the tray's Direct2D device
    if (editor) {
        if (editorClosing) { editorClosing = false; wakeEditor(); }
        SetForegroundWindow(editor);
        return;
    }
    closeDrawer();
    tip.hideNow();
    if (!editorClass) {
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          reinterpret_cast<LPCWSTR>(&editorProc), &editorInstance);
        WNDCLASSW wc{};
        wc.hInstance = editorInstance;
        wc.lpfnWndProc = editorProc;
        wc.lpszClassName = L"NotNow.TrayEditor";
        wc.style = CS_DBLCLKS;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        editorClass = RegisterClassW(&wc) != 0;
    }
    editor = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOREDIRECTIONBITMAP, L"NotNow.TrayEditor",
                             tr::pick(L"Tray icons", L"Значки трея"), WS_POPUP, 0, 0, 100, 100, nullptr, nullptr,
                             editorInstance, nullptr);
    if (!editor) return;
    DWORD corner = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(editor, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof(corner));
    editorSel = 0;
    editorOpen = ui::reducedMotion() ? 1.f : 0.f;
    editorClosing = false;
    editorLast = 0;
    editorPress = {};
    editorHovers.clear(); editorIds.clear(); editorHot = {};
    editorHover = editorHoverPart = -1;
    editorResize();
    ShowWindow(editor, SW_SHOW);
    wakeEditor();
    AllowSetForegroundWindow(ASFW_ANY);
    SetForegroundWindow(editor);
    SetFocus(editor);
}
// Right click on a module: what each one can do besides its click (device and layout choice, Windows settings).
static void indicatorMenu(int slot) {
    if (slot < 0 || slot >= lead()) return;
    auto kind = indicators[slot].kind;
    tip.hideNow();
    tipMuted = slot;
    closeDrawer();
    HWND previous = GetForegroundWindow(); // a layout is switched for the window that had the focus
    enum { OpenCard = 1, SoundSettings, NetworkSettings, WifiSettings, PowerSettings, LanguageSettings, Mute, OpenManager,
           ChooseManager, MediaPlay, MediaNext, MediaPrevious, MediaHide, OpenTaskManager, Device = 100, Layout = 200 };
    auto item = [](int id, const wchar_t* label, const std::wstring& detail = L"") {
        ui::MenuItem entry;
        entry.id = id;
        entry.label = label;
        entry.detail = detail;
        return entry;
    };
    std::vector<ui::MenuItem> items;
    std::vector<audio::Device> devices;
    std::vector<HKL> layouts;
    if (kind == Indicator::Sound) {
        devices = audio::outputs();
        if (devices.size() > 1) {
            for (size_t k = 0; k < devices.size() && k < 32; ++k)
                items.push_back(item(Device + (int)k, devices[k].name.c_str(), devices[k].current ? L"✓" : L""));
            items.push_back(ui::MenuItem::line());
        }
        items.push_back(item(Mute, volumeMuted ? tr::pick(L"Unmute", L"Включить звук") : tr::pick(L"Mute", L"Выключить звук")));
        items.push_back(item(OpenCard, tr::pick(L"Volume mixer", L"Микшер громкости")));
        items.push_back(item(SoundSettings, tr::pick(L"Sound settings", L"Параметры звука")));
    } else if (kind == Indicator::Network) {
        items.push_back(item(OpenCard, tr::pick(L"Networks and Wi-Fi", L"Сети и Wi-Fi")));
        items.push_back(item(NetworkSettings, tr::pick(L"Network settings", L"Параметры сети")));
        items.push_back(item(WifiSettings, tr::pick(L"Wi-Fi settings", L"Параметры Wi-Fi")));
    } else if (kind == Indicator::Battery) {
        items.push_back(item(OpenCard, tr::pick(L"Power", L"Питание")));
        items.push_back(item(PowerSettings, tr::pick(L"Power and battery settings", L"Параметры питания и батареи")));
    } else if (kind == Indicator::Layout) {
        HKL list[32];
        int count = GetKeyboardLayoutList(32, list);
        HKL current = previous ? GetKeyboardLayout(GetWindowThreadProcessId(previous, nullptr)) : nullptr;
        std::vector<std::wstring> names;
        for (int k = 0; k < count; ++k) {
            wchar_t locale[LOCALE_NAME_MAX_LENGTH]{}, name[128]{};
            if (LCIDToLocaleName(MAKELCID(LOWORD((UINT_PTR)list[k]), SORT_DEFAULT), locale, LOCALE_NAME_MAX_LENGTH, 0))
                GetLocaleInfoEx(locale, LOCALE_SLOCALIZEDDISPLAYNAME, name, 128);
            std::wstring label = name[0] ? name : locale;
            int same = (int)std::count(names.begin(), names.end(), label);
            names.push_back(label);
            if (same) label += L" (" + std::to_wstring(same + 1) + L")"; // two layouts of one language
            layouts.push_back(list[k]);
            items.push_back(item(Layout + k, label.c_str(), (UINT_PTR)list[k] == (UINT_PTR)current ? L"✓" : L""));
        }
        if (!items.empty()) items.push_back(ui::MenuItem::line());
        items.push_back(item(LanguageSettings, tr::pick(L"Language and keyboard settings", L"Параметры языка и клавиатуры")));
    } else if (kind == Indicator::System) {
        items.push_back(item(OpenCard, tr::pick(L"System load", L"Нагрузка системы")));
        items.push_back(item(OpenTaskManager, tr::pick(L"Task Manager", L"Диспетчер задач")));
    } else if (kind == Indicator::Quick || kind == Indicator::Devices) {
        items.push_back(item(OpenCard, tr::pick(L"Quick settings", L"Быстрые настройки")));
    } else if (kind == Indicator::Media) {
        auto now = mediaService.snapshot();
        items.push_back(item(MediaPlay, now.playing() ? tr::pick(L"Pause", L"Пауза") : tr::pick(L"Play", L"Играть")));
        if (now.canNext) items.push_back(item(MediaNext, tr::pick(L"Next track", L"Следующий трек")));
        if (now.canPrevious) items.push_back(item(MediaPrevious, tr::pick(L"Previous track", L"Предыдущий трек")));
        items.push_back(ui::MenuItem::line());
        items.push_back(item(MediaHide, tr::pick(L"Hide the player", L"Скрыть плеер")));
    } else {
        items.push_back(item(OpenManager, tr::pick(L"Open file manager", L"Открыть файловый менеджер")));
        items.push_back(item(ChooseManager, tr::pick(L"Choose file manager…", L"Выбрать файловый менеджер…")));
    }
    ui::Style menuStyle;
    menuStyle.init(host.config, GetDpiForWindow(tray));
    ui::MenuPlacement where;
    RECT bar{};
    GetWindowRect(tray, &bar);
    int along = slotStart(slot) + slotLength(slot) / 2;
    where.at = vertical() ? POINT{bar.left, bar.top + along} : POINT{bar.left + along, bar.top};
    where.avoid = bar; // opens on the side of the bar that faces the middle of the screen
    where.hasAvoid = true;
    pressedSlot = -1;
    int id = ui::popup(device, menuStyle, tray, items, where);
    InvalidateRect(tray, nullptr, FALSE);
    if (id >= Layout && id - Layout < (int)layouts.size()) {
        if (previous) {
            SetForegroundWindow(previous);
            PostMessageW(previous, WM_INPUTLANGCHANGEREQUEST, 0, (LPARAM)layouts[id - Layout]);
        }
        SetTimer(tray, IndicatorTimer, 150, nullptr);
    } else if (id >= Device && id - Device < (int)devices.size()) {
        audio::setDefaultOutput(devices[id - Device].id);
        SetTimer(tray, IndicatorTimer, 150, nullptr); // the module follows the new device
    } else if (id == Mute) {
        toggleVolumeMute();
        SetTimer(tray, IndicatorTimer, 30, nullptr);
    } else if (id == MediaPlay)
        mediaService.send(media::Command::PlayPause);
    else if (id == MediaNext)
        mediaService.send(media::Command::Next);
    else if (id == MediaPrevious)
        mediaService.send(media::Command::Previous);
    else if (id == MediaHide) { // the place of the player is the user's choice: the INI says it, the core reloads
        writeConfigValue(host.config, L"media", L"mode", L"off");
        command(host, ReloadConfig);
    } else if (id == OpenCard)
        activateIndicator(slot, false);
    else if (id == OpenTaskManager)
        run(nullptr, L"taskmgr.exe");
    else if (id == OpenManager)
        command(host, OpenFiles);
    else if (id == ChooseManager)
        command(host, ShowSettings);
    else if (id) {
        const wchar_t* page = id == SoundSettings     ? L"ms-settings:sound"
                              : id == NetworkSettings ? L"ms-settings:network-status"
                              : id == WifiSettings    ? L"ms-settings:network-wifi"
                              : id == PowerSettings   ? L"ms-settings:powersleep"
                                                      : L"ms-settings:regionlanguage";
        run(nullptr, page);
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
    ui::Style drawStyle = drawStyleFor(tray);
    ui::Canvas canvas{dc, device.write, drawStyle};
    float slotHalf = (cell - 4 * s) / 2;
    // Every slot is a square around its centre; along the long axis they are `cell` apart (a row, or a column on a left/right panel).
    auto squareAt = [&](int slot, float inset = 0) {
        auto c = slotCenter(slot, r);
        return D2D1::RectF(c.x - slotHalf + inset, c.y - slotHalf + inset, c.x + slotHalf - inset, c.y + slotHalf - inset);
    };
    int size = std::max(16, (int)(20 * s + .5f)), j = 0;
    for (int k = 0; k < lead(); ++k) {
        auto c = slotCenter(k, r, indicators[k].cells() > 1 ? 0.f : -1.f);
        auto t = slotCenter(k, r, indicators[k].cells() > 1 ? 1.f : -1.f);
        float start = (float)slotStart(k), length = (float)slotLength(k);
        auto pill = vertical() ? D2D1::RectF(c.x - slotHalf, start + 2 * s, c.x + slotHalf, start + length - 2 * s)
                               : D2D1::RectF(start + 2 * s, c.y - slotHalf, start + length - 2 * s, c.y + slotHalf);
        float held = stripPress.of(-k - 1);
        pill = ui::pressedBox(pill, held, s);
        drawIndicator(dc, indicators[k], c, t, pill, s, slotAmt[k]);
        ui::pressShade(canvas, pill, ui::radius::Button, held);
    }
    j = lead();
    if (hasChevron()) {
        // Slot 0 opens the drawer: four rounded tiles that spread, turn into a diamond and take the accent colour while it is open.
        auto center = slotCenter(lead(), r);
        float cx = center.x, cy = center.y, open = ui::ease(drawerT), amount = slotAmt[lead()], emphasis = std::max(amount, open);
        float held = stripPress.of(-lead() - 1);
        auto slotRect = ui::pressedBox(squareAt(lead()), held, s);
        if (amount > .01f) render::fillRound(dc, slotRect, ui::radius::Button * s, render::color(theme.fg, .10f * amount * (1 - open)));
        if (open > .01f) render::fillRound(dc, slotRect, ui::radius::Button * s, render::color(theme.accent, .20f * open));
        ui::pressShade(canvas, slotRect, ui::radius::Button, held);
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
        j = lead() + 1;
    }
    for (auto& i : icons) {
        if (i.hidden || inDrawerIcon(i)) continue;
        float amount = j < 260 ? slotAmt[j] : 0.f, entrance = ui::ease(i.appear);
        auto center = slotCenter(j, r);
        float held = stripPress.of(iconMotionId(i));
        auto backing = ui::pressedBox(squareAt(j), held, s);
        if (amount > .01f) render::fillRound(dc, backing, ui::radius::Button * s, render::color(theme.fg, .12f * amount));
        ui::pressShade(canvas, backing, ui::radius::Button, held);
        if (auto bitmap = iconBitmap(dc, i, size)) {
            float scale = (.55f + .45f * entrance) * (1.f + .12f * amount) * (1 - ui::press::Scale * held), half = size * scale / 2;
            float x = center.x, y = center.y - (1 - entrance) * 4 * s;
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
    if (m == flyoutAnchorMessage()) { // a hotkey asks where the quick-settings module (or the tray as a whole) is
        RECT window{};
        GetWindowRect(w, &window);
        int along = (vertical() ? window.bottom - window.top : window.right - window.left) / 2;
        int want = a == FlyoutQuick ? Indicator::Quick : a == FlyoutSound ? Indicator::Sound : a == FlyoutNetwork ? Indicator::Network
                 : a == FlyoutPower ? Indicator::Battery : -1;
        for (int k = 0; k < lead() && want >= 0; ++k)
            if (indicators[k].kind == want) along = slotStart(k) + slotLength(k) / 2;
        return want >= 0 || a == FlyoutTray ? packAnchor(flyoutPoint(along)) : 0;
    }
    if (m == RegisterWindowMessageW(L"NotNow.TrayOverflow.Menu")) {
        DWORD pid=0; GetWindowThreadProcessId((HWND)a,&pid);
        if (pid!=GetCurrentProcessId() || !GetPropW((HWND)a,L"NotNow.TrayOverflow")) return 0;
        auto snapshot=icons;
        std::vector<ui::MenuItem> entries;
        auto add=[&](int id,const std::wstring& text) { ui::MenuItem item; item.id=id; item.label=text; entries.push_back(std::move(item)); };
        for (int i=0;i<lead();++i) add(100+i,indicators[i].tip);
        for (size_t i=0;i<snapshot.size();++i) if (!snapshot[i].hidden) {
            ui::MenuItem entry; entry.label=displayName(snapshot[i]);
            ui::MenuItem open; open.id=1000+(int)i*2; open.label=tr::pick(L"Open",L"Открыть");
            ui::MenuItem context; context.id=open.id+1; context.label=tr::pick(L"Context menu",L"Меню значка");
            entry.sub={open,context}; entries.push_back(std::move(entry));
        }
        ui::Style style; style.init(host.config,GetDpiForWindow(w));
        ui::MenuPlacement where; GetCursorPos(&where.at);
        entries=ui::menuPages(tr::pick(L"Tray",L"Трей"),std::move(entries));
        int id=ui::popup(device,style,(HWND)a,entries,where);
        if (id>=100 && id<100+lead()) activateIndicator(id-100,false);
        if (id>=1000 && (id-1000)/2<(int)snapshot.size()) {
            auto key=snapshot[(id-1000)/2].key;
            auto found=std::find_if(icons.begin(),icons.end(),[&](const Icon& icon){return icon.key==key;});
            if (found!=icons.end() && IsWindow(found->owner)) {
                callback(*found,WM_MOUSEMOVE);
                forward(*found,(id-1000)%2 ? WM_RBUTTONUP : WM_LBUTTONUP);
            }
        }
        return 0;
    }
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
            int index = lead() + (hasChevron() ? 1 : 0);
            GUID empty{};
            for (auto& icon : icons) {
                bool match = (!IsEqualGUID(id.guid, empty) && icon.byGuid && IsEqualGUID(icon.guid, id.guid)) ||
                             (icon.owner == (HWND)(UINT_PTR)id.window && icon.id == id.id);
                if (match) {
                    if (icon.hidden) return FALSE;
                    // Icons in the drawer are reported at the chevron, like Windows does for the overflow area.
                    int slot = slotStart(inDrawerIcon(icon) ? lead() : index);
                    int left = r.left + (vertical() ? 0 : slot), top = r.top + (vertical() ? slot : 0);
                    int width = vertical() ? r.right - r.left : cell;
                    return id.message == 1 ? MAKELPARAM(left, top) : MAKELPARAM(left + width, top + cell);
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
            int j = lead() + (hasChevron() ? 1 : 0);
            for (auto& i : icons)
                if (!i.hidden && !inDrawerIcon(i)) {
                    if (i.image) {
                        auto c = slotCenter(j, r);
                        DrawIconEx(dc, (int)c.x - 10, (int)c.y - 10, i.image, 20, 20, 0, nullptr, DI_NORMAL);
                    }
                    ++j;
                }
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_MOUSELEAVE:
            tip.leave();
            stripPress.up(); kick();
            tipMuted = -1;
            if (pressedSlot >= 0) {
                pressedSlot = -1;
                InvalidateRect(w, nullptr, FALSE);
            }
            if (hover >= 0) {
                hover = -1;
                kick();
            }
            return 0;
        case WM_MOUSEMOVE: {
            int index = slotAt(along(b));
            bool overIndicator = along(b) >= 0 && along(b) < leadCells() * cell;
            auto icon = at(along(b));
            if (!icon && !onChevron(along(b)) && !overIndicator) index = -1;
            if (index != hover) {
                hover = index;
                kick();
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            if (icon) callback(*icon, WM_MOUSEMOVE);
            // Tooltip: the module's state, "hidden icons" at the chevron, or the application's own name.
            if (tipMuted >= 0 && index != tipMuted) tipMuted = -1;
            if (index == tipMuted)
                tip.leave();
            else if (overIndicator)
                showTip(indicators[index].tip, index);
            else if (onChevron(along(b)) && drawerOpen)
                tip.leave();
            else if (onChevron(along(b)))
                showTip(std::wstring(tr::get(tr::TipHiddenIcons)) + tr::pick(L" · right click: arrange", L" · правая кнопка: настроить"), index);
            else if (icon)
                showTip(displayName(*icon), index);
            else
                tip.leave();
            return 0;
        }
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case WM_LBUTTONDBLCLK:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP: {
            if (m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN) {
                tip.hideNow();
                tipMuted = slotAt(along(b));
            }
            // Pressed look while a button is held on a slot (module, chevron or icon).
            int pressedNow = m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN || m == WM_MBUTTONDOWN ? slotAt(along(b)) : -1;
            if (pressedNow != pressedSlot) {
                pressedSlot = pressedNow;
                if (pressedNow >= 0) { auto icon = at(along(b)); stripPress.down(icon ? iconMotionId(*icon) : -pressedNow - 1); }
                else stripPress.up();
                kick();
                InvalidateRect(w, nullptr, FALSE);
            }
            int x = along(b);
            if (x >= 0 && x < leadCells() * cell) {
                if (m == WM_LBUTTONUP || m == WM_MBUTTONUP) activateIndicator(slotAt(x), m == WM_MBUTTONUP);
                if (m == WM_RBUTTONUP) indicatorMenu(slotAt(x));
                return 0;
            }
            if (onChevron(x)) {
                if (m == WM_LBUTTONUP) toggleDrawer();
                if (m == WM_RBUTTONUP) openEditor();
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
            } else if (m == WM_RBUTTONUP)
                openEditor(); // the free part of the tray: arrange the icons
            return 0;
        }
        case WM_MOUSEWHEEL: {
            POINT at{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            ScreenToClient(w, &at);
            int slot = slotAt(vertical() ? at.y : at.x);
            if (slot >= 0 && slot < lead() && indicators[slot].kind == Indicator::Sound) {
                nudgeVolume(GET_WHEEL_DELTA_WPARAM(a) / WHEEL_DELTA);
                if (refreshIndicators()) {
                    position();
                    kick();
                }
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            break;
        }
        case ToastMsg: receiveToast((IncomingToast*)b); return 0;
        case DevicesMsg: receiveDevices((std::vector<battery::Device>*)b); return 0;
        case MediaMsg:
            if (refreshIndicators()) {
                position();
                kick();
            }
            return 0;
        case FrameMsg:
            pump.ack();
            if (animRunning) stepAnimations();
            return 0;
        case WM_TIMER:
            if (a == IndicatorTimer) {
                if (gameFront) { // asleep: EV_GAME(0) starts the poll again
                    KillTimer(w, IndicatorTimer);
                    return 0;
                }
                SetTimer(w, IndicatorTimer, 1000, nullptr);
                if (refreshIndicators()) {
                    position();
                    kick();
                }
                return 0;
            }
            if (a == AnimTimer) {
                stepAnimations();
                return 0;
            }
            break;
        case WM_SYSCOLORCHANGE:
        case WM_THEMECHANGED:
        case WM_DISPLAYCHANGE:
        case WM_SETTINGCHANGE:
            drawStyleStale = true;
            if (!gameFront) position();
            return 0;
        case WM_CLOSE: return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
extern "C" __declspec(dllexport) BOOL Start(const Host* h) {
    if (!compatibleHost()) return FALSE;
    host = *h;
    if (!GetPrivateProfileIntW(L"notifications", L"keepHistory", 1, h->config)) DeleteFileW((std::wstring(h->config) + L".notifications.log").c_str());
    // Next to Explorer the notification area is only taken over on request: our Shell_TrayWnd then sits above
    // Explorer's, applications find it first and re-add their icons when TaskbarCreated is broadcast.
    takeover = GetPrivateProfileIntW(L"tray", L"takeover", 0, h->config) != 0 && !safemode::active(); // safe mode leaves the notification area to Explorer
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
                           L"NotNow Shell Tray", WS_POPUP, 0, 0, 30, 30, nullptr, nullptr, wc.hInstance, nullptr);
    if (!tray) {
        startupLog(host, (L"Tray: CreateWindow failed error=" + std::to_wstring(GetLastError())).c_str());
        return FALSE;
    }
    pump.start(tray, FrameMsg);
    wc.lpszClassName = L"TrayNotifyWnd";
    RegisterClassW(&wc);
    notify = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD, 0, 0, 1, 1, tray, nullptr, wc.hInstance, nullptr);
    wc.lpszClassName = L"NotNow.Notification";
    wc.lpfnWndProc = balloonProc;
    RegisterClassW(&wc);
    balloon = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | composition, wc.lpszClassName, L"",
                              WS_POPUP | (balloonDirect ? 0 : WS_BORDER), 0, 0, 380, 180, nullptr, nullptr, wc.hInstance,
                              nullptr);
    wc.lpszClassName = L"NotNow.TrayDrawer";
    wc.lpfnWndProc = drawerProc;
    RegisterClassW(&wc);
    if (trayDirect)
        drawer = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | composition, wc.lpszClassName, L"",
                                 WS_POPUP, 0, 0, 100, 100, nullptr, nullptr, wc.hInstance, nullptr);
    ChangeWindowMessageFilterEx(tray, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
    // Only our own window is changed. ITaskbarList3 sends overlays to this controller, while Explorer keeps
    // its original TaskbandHWND for when the takeover ends. The panel copies borrowed icons synchronously.
    if (takeover || host.shell) SetPropW(tray, L"TaskbandHWND", host.window);
    if (takeover) {
        journal::setTrayTaken(journal::path(host.config), true); // before the takeover: a crash owes applications a TaskbarCreated
        // Applications address the first window of class Shell_TrayWnd in z-order: keep ours ahead of Explorer's. The move is asynchronous: a synchronous one blocks the UI thread while Explorer does not pump.
        for (auto window : taskbar::windows())
            if (!IsHungAppWindow(window)) SetWindowPos(window, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
        startupLog(host, FindWindowW(L"Shell_TrayWnd", nullptr) == tray ? L"Tray: takeover active" : L"Tray: takeover requested, Explorer's taskbar sinks asynchronously");
    }
    syncIndicators();
    PostMessageW(HWND_BROADCAST, RegisterWindowMessageW(L"TaskbarCreated"), 0, 0); // posted: a hung window cannot stall the shell
    startToasts();
    startDevices();
    return TRUE;
}
extern "C" __declspec(dllexport) void Event(UINT m, WPARAM a, LPARAM) {
    Activity active(host);
    if (m == EV_GAME) {
        gameFront = a != 0;
        systemSampler.pause(gameFront); // no counters are read while a game is in front
        if (!tray) return;
        if (gameFront) {
            KillTimer(tray, IndicatorTimer);
            hideDrawerNow();
            if (noticeVisible) dismissNotice(NIN_BALLOONHIDE, true);
            pump.enable(false);
            animRunning = false;
            dropBitmaps();
            auto left = render::park(device);
            startupLog(host, (L"tray: GPU given back, references left " + std::to_wstring(left)).c_str());
        } else {
            syncIndicators(); // the poll again, and the state as it is now
            showNotice();     // what arrived meanwhile
        }
        return;
    }
    if (m == EV_CONFIG && tray) {
        loadLayout();
        sortIcons();
        drawStyleStale = true;
        theme.free();
        theme.init(host.config);
        dropBitmaps(); // icons are recoloured against the bar: a new palette needs new bitmaps
        closeDrawer();
        syncIndicators();
        if (balloon) InvalidateRect(balloon, nullptr, TRUE);
    }
    if (m == EV_REFRESH && tray) {
        if (noticeVisible && !notices.empty() && !notices.front().toast && !IsWindow(notices.front().source.owner))
            dismissNotice(NIN_BALLOONHIDE, true);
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
    mediaService.stop();
    systemSampler.stop();
    stopToasts();
    stopDevices();
    if (noticeVisible && !notices.empty() && !notices.front().toast) callback(notices.front().source, NIN_BALLOONHIDE);
    notices.clear();
    noticeVisible = false;
    for (auto& i : icons) {
        if (i.image) DestroyIcon(i.image);
        releaseBitmap(i);
    }
    icons.clear();
    if (tray) {
        hideDrawerNow();
        destroyEditor();
        if (editorClass) UnregisterClassW(L"NotNow.TrayEditor", editorInstance);
        editorClass = false;
        animRunning = false;
        pump.stop();
        drawerGlass.destroy();
        balloonGlass.destroy();
        if (drawer) DestroyWindow(drawer);
        drawer = nullptr;
        if (balloon) DestroyWindow(balloon);
        balloon = nullptr;
        tip.destroy();
        DestroyWindow(notify);
        DestroyWindow(tray);
        tray = notify = nullptr;
        UnregisterClassW(L"Shell_TrayWnd", GetModuleHandleW(nullptr));
        UnregisterClassW(L"TrayNotifyWnd", GetModuleHandleW(nullptr));
        UnregisterClassW(L"NotNow.Notification", GetModuleHandleW(nullptr));
        UnregisterClassW(L"NotNow.TrayDrawer", GetModuleHandleW(nullptr));
        if (takeover) {
            // Our tray window is gone: applications register with Explorer's taskbar again.
            PostMessageW(HWND_BROADCAST, RegisterWindowMessageW(L"TaskbarCreated"), 0, 0);
            journal::setTrayTaken(journal::path(host.config), false);
        }
    }
    indicators.clear();
    endpoint.close();
    volumeKnown = false;
    traySurface.detach();
    drawerSurface.detach();
    balloonSurface.detach();
    bitmapOwner = {};
    hover = -1;
    device.reset();
    device.failed = false;
    theme.free();
}
