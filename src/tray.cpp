#include "common.hpp"
#include "render.hpp"
#include "ui_kit.hpp"
#include "ui_icons.hpp"
#include "icon_pixels.hpp"
#include "tray_layout.hpp"
#include "tray_dots.hpp"
#include "taskbar.hpp"
#include "recovery_journal.hpp"
#include "config_transaction.hpp"
#include "notify_history.hpp"
#include "notice_app.hpp"
#include "glyphs.hpp"
#include "audio.hpp"
#include "mic_worker.hpp"
#include "ui_osd.hpp"
#include "ui_tooltip.hpp"
#include "ui_menu.hpp"
#include "ui_menu_pages.hpp"
#include "confirm_dialog.hpp"
#include "strings.hpp"
#include "task_notifications.hpp"
#include "toast_banner.hpp"
#include "accessibility_types.hpp"
#include <winsock2.h>
#include <iphlpapi.h>
#include "vsync.hpp"
#include <cmath>
#include "panel_layout.hpp"
#include "tray_screen.hpp"
#include <commctrl.h>
#include <cstring>
#include <map>
#include <mutex>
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
    traydots::Watch dot; // its quiet picture and the latest one (tray_dots.hpp)
    // Direct2D copy of `image` for the current device and size; owned by the icons list only.
    ID2D1Bitmap* bitmap = nullptr;
    int bitmapSize = 0;
    float appear = 0.f; // 0..1 entrance progress
};
static Host host;
static HWND tray = nullptr, notify = nullptr;
static Theme theme;
static ThemeFade themeFade; // new colours fade in together with the panel's (stepAnimations)
static void satellitesChanged(); // tray_satellite.hpp
static void fadeRepaintNext();   // tray_satellite.hpp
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
static HWND drawer = nullptr;
static render::Surface drawerSurface;
static bool drawerOpen = false;
static int drawerHover = -1;
// Opened from the keyboard (tray_drawer.hpp): the drawer is the active window, `drawerSel` is the chosen icon, `drawerReturn` where the focus goes back on Esc.
static bool drawerKeys = false;
static int drawerSel = -1;
static HWND drawerReturn = nullptr;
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
// The tray sits inside the panel band of its monitor (tray_screen.hpp: [tray] monitor, the primary one by default), left of
// the clock, so tiled windows never end up underneath it.
static bool panelEnabled = true;
static std::wstring trayMonitorKey;                 // [tray] monitor
static std::vector<std::wstring> trayOffMonitors;   // [appearance] panelOffMonitors: no bar there, so no tray either
static monitorid::Registry trayMonitors;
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
    trayMonitorKey = ini(host.config, L"tray", L"monitor", L"");
    trayOffMonitors = panel::parseOffMonitors(ini(host.config, L"appearance", L"panelOffMonitors", L""));
    trayMonitors.invalidate();
    fontFace = panelFontName(host.config); // the tray is on the panel: [appearance] panelFont, else the font of every window
    tipStyle.init(host.config, 96);
    collapse = GetPrivateProfileIntW(L"tray", L"collapse", 0, host.config) != 0;
    pinned = traylayout::parse(ini(host.config, L"tray", L"pinned", L""));
    order = traylayout::parse(ini(host.config, L"tray", L"order", L""));
    popupOpacity = ui::highContrast() ? 100 : number(host.config, L"appearance", L"popupOpacity", 98, 80, 100);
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
#include "tray_notifications.hpp"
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
// Some icons wait in the drawer. The button that opens it stands in the tray row (hasChevron) unless it was pulled out onto the bar as a part
// of its own (`w-drawer` in `panelOrder`, 18.11.2026): then a widget window carries it (tray_satellite.hpp) and the row has no slot for it.
static bool chevronDetached = false;
static bool drawerHasIcons() {
    return std::any_of(icons.begin(), icons.end(), [](const Icon& i) { return inDrawerIcon(i); });
}
static bool hasChevron() {
    return drawerHasIcons() && !chevronDetached;
}
#include "shelf_model.hpp"
#include "tray_agents.hpp"
#include "tray_indicators.hpp"
#include "tray_position.hpp"
#include "tray_icons.hpp"
#include "tray_drawer.hpp"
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
        satellitesChanged(); // the drawer button on the bar turns with it
    }
    if (!drawerOpen && drawerT <= 0.f && drawer && IsWindowVisible(drawer)) hideDrawerNow();
    if (noticeVisible) { // the notification card: in, pointer feedback, out
        if (noticeT < 1.f) {
            noticeT = ui::reducedMotion() ? 1.f : std::min(1.f, noticeT + dt / ui::time::Slow); // 240 ms, the longest popup token (block L6)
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
    const bool recolouring = themeFade.running();
    if (recolouring) {
        if (themeFade.step(theme, dt, ui::time::Slow)) {
            active = true;
            fadeRepaintNext(); // one window per frame, see there
        } else {
            dropBitmaps(); // icons against the final bar colour
            satellitesChanged();
        }
    }
    for (auto& i : icons)
        if (i.appear < 1.f) {
            i.appear = ui::reducedMotion() ? 1.f : std::min(1.f, i.appear + dt / ui::time::Slow);
            active = true;
        }
    if (!themeFade.running()) InvalidateRect(tray, nullptr, FALSE); // during the crossfade the tray takes its turn (fadeRepaintNext)
    if (drawer && IsWindowVisible(drawer)) InvalidateRect(drawer, nullptr, FALSE);
    if (balloon && noticeVisible) InvalidateRect(balloon, nullptr, FALSE);
    if (!active) {
        pump.enable(false);
        animRunning = false;
    }
}
#include "tray_indicator_ui.hpp"
#include "tray_mic.hpp"
#include "tray_editor.hpp"
#include "tray_window.hpp"
#include "tray_satellite.hpp"
#include "tray_preview.hpp"
#include "tray_shelf_drop.hpp"
extern "C" __declspec(dllexport) BOOL Start(const Host* h) {
    if (!compatibleHost()) return FALSE;
    host = *h;
    if (!GetPrivateProfileIntW(L"notifications", L"keepHistory", 1, h->config)) DeleteFileW((std::wstring(h->config) + L".notifications.log").c_str());
    // Next to Explorer the notification area is only taken over on request: our Shell_TrayWnd then sits above
    // Explorer's, applications find it first and re-add their icons when TaskbarCreated is broadcast.
    takeover = GetPrivateProfileIntW(L"tray", L"takeover", 0, h->config) != 0 && !safemode::active(); // safe mode leaves the notification area to Explorer
    if (!h->shell && !takeover) return TRUE;
    if (!takeover && FindWindowW(L"Shell_TrayWnd", nullptr)) return TRUE;
    theme.init(h->config, 96, 14, true); // the tray is drawn on the panel: its colours and font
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
        theme.free();
        return FALSE;
    }
    // Composition windows have no redirection bitmap, so they are only used when Direct2D can draw.
    trayDirect = balloonDirect = device.ready();
    DWORD composition = trayDirect ? WS_EX_NOREDIRECTIONBITMAP : 0;
    tray = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | composition, wc.lpszClassName,
                           L"NotNow Shell Tray", WS_POPUP, 0, 0, 30, 30, nullptr, nullptr, wc.hInstance, nullptr);
    if (!tray) {
        startupLog(host, (L"Tray: CreateWindow failed error=" + std::to_wstring(GetLastError())).c_str());
        UnregisterClassW(L"Shell_TrayWnd", wc.hInstance);
        device.reset();
        device.failed = false;
        theme.free();
        return FALSE;
    }
    pump.start(tray, FrameMsg);
    registerSatellites();
    wc.lpszClassName = L"TrayNotifyWnd";
    RegisterClassW(&wc);
    notify = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD, 0, 0, 1, 1, tray, nullptr, wc.hInstance, nullptr);
    wc.lpszClassName = L"NotNow.Notification";
    wc.lpfnWndProc = balloonProc;
    RegisterClassW(&wc);
    balloon = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | composition, wc.lpszClassName, L"",
                              WS_POPUP | (balloonDirect ? 0 : WS_BORDER), 0, 0, 380, 180, nullptr, nullptr, wc.hInstance,
                              nullptr);
    if (balloon) balloonAccess.attach(balloon);
    if (balloon) SetTimer(balloon, 2, 5000, nullptr); // a focus session that has run out is announced (tray_notifications.hpp)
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
    startShelfDrop(); // files dropped on the file shelf icon (tray_shelf_drop.hpp)
    syncIndicators();
    PostMessageW(HWND_BROADCAST, RegisterWindowMessageW(L"TaskbarCreated"), 0, 0); // posted: a hung window cannot stall the shell
    // Windows that already exist get "your taskbar button was created" too: they set their overlay (unread count) and progress again.
    if (takeover || host.shell) tasknotify::announceAllButtons();
    startToasts();
    startDevices();
    startMic();
    bindDrawerKey();
    return TRUE;
}
extern "C" __declspec(dllexport) void Event(UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == EV_GAME) {
        HMONITOR trayMon = tray ? MonitorFromWindow(tray, MONITOR_DEFAULTTONEAREST) : nullptr;
        bool nextGame = a != 0 && (!b || (trayMon && trayMon == (HMONITOR)b));
        systemSampler.pause(b ? (a != 0) : nextGame); // no counters are read while a game is in front
        if (nextGame == gameFront) {
            if (!nextGame && b && !a && tray) {
                syncIndicators();
                showNotice();
            }
            return;
        }
        gameFront = nextGame;
        if (!tray) return;
        if (gameFront) {
            KillTimer(tray, IndicatorTimer);
            hideDrawerNow();
            if (noticeVisible) dismissNotice(NIN_BALLOONHIDE, true);
            pump.enable(false);
            animRunning = false;
            dropBitmaps();
            // The player card (its own process) may still be holding the previous cover bitmap.
            if (HWND player = FindWindowW(L"NotNow.Player", nullptr)) PostMessageW(player, EV_GAME, 1, 0);
            auto left = render::park(device);
            startupLog(host, (L"tray: GPU given back, references left " + std::to_wstring(left)).c_str());
        } else {
            syncIndicators(); // the poll again, and the state as it is now
            showNotice();     // what arrived meanwhile
        }
        return;
    }
    if (m == EV_CONFIG) previewStale = true; // the editor's pictures of a tray that did not start (tray_preview.hpp)
    if (m == EV_CONFIG && tray) {
        loadLayout();
        sortIcons();
        drawStyleStale = true;
        Theme before = theme;
        theme.free();
        theme.init(host.config, 96, 14, true); // the tray is drawn on the panel: its colours and font
        dropBitmaps(); // icons are recoloured against the bar: a new palette needs new bitmaps
        if (themeFade.start(before, theme, ui::reducedMotion() || gameFront)) kick();
        else satellitesChanged();
        closeDrawer();
        syncIndicators();
        bindMic(); // the Keys page may have changed the chord
        bindDrawerKey();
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
        publishDots();
        position();
        showNotice();
    }
}
extern "C" __declspec(dllexport) void Stop() {
    Activity active(host);
    if (noticeVisible && !notices.empty() && !notices.front().toast) callback(notices.front().source, NIN_BALLOONHIDE);
    notices.clear();
    noticeVisible = false;
    // The tray window goes first and the programs are sent back to Explorer at once: stopping the services below waits for
    // their threads (media, toasts, devices), and meanwhile a program updating its icon would wait on a window that no
    // longer answers (5.11.2026: Claude and v2rayN hung after a slow quit).
    if (tray) unbind(tray, DrawerHotkeyId);
    drawerOsd.destroy();
    stopMic(); // before the window: its hotkey is unregistered and the worker no longer posts to it
    if (tray) {
        stopShelfDrop();
        hideDrawerNow();
        destroyEditor();
        if (editorClass) UnregisterClassW(L"NotNow.TrayEditor", editorInstance);
        editorClass = false;
        animRunning = false;
        pump.stop();
        if (drawer) DestroyWindow(drawer);
        drawer = nullptr;
        balloonAccess.detach();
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
    if (HWND shelf = shelfWindow()) PostMessageW(shelf, WM_CLOSE, 0, 0); // the shelf ends with the tray (it also watches the core)
    agentstatus::stop();
    mediaService.stop();
    systemSampler.stop();
    netwatch::stop();
    stopToasts();
    stopDevices();
    for (auto& i : icons) {
        if (i.image) DestroyIcon(i.image);
        releaseBitmap(i);
    }
    icons.clear();
    dotted.clear();
    indicators.clear();
    endpoint.close();
    volumeKnown = false;
    stopSatellites();
    traySurface.detach();
    drawerSurface.detach();
    balloonSurface.detach();
    bitmapOwner = {};
    hover = -1;
    device.reset();
    device.failed = false;
    theme.free();
}
