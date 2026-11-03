#include "common.hpp"
#include "render.hpp"
#include "panel_layout.hpp"
#include "glyphs.hpp"
#include "strings.hpp"
#include "ui_menu.hpp"
#include "ui_menu_pages.hpp"
#include "ui_why_card.hpp"
#include "ui_tooltip.hpp"
#include "ui_task_preview.hpp"
#include "ui_panel_editor.hpp"
#include "panel_pins.hpp"
#include <propsys.h>
#include "ui_tiling_feedback.hpp"
#include "ui_tiling_frame.hpp"
#include "ui_tiling_groups.hpp"
#include "tiling_memory_options.hpp"
#include <map>
#include <shellapi.h>
#include "taskbar.hpp"
#include "workarea.hpp"
#include "glass.hpp"
#include "desktop_icons_shell.hpp"
#include "wallpaper_host.hpp"
#include "live_pause.hpp"
#include "panel_autohide.hpp"
#include "vsync.hpp"
#include "task_notifications.hpp"
#include "foreground_context.hpp"
#include "config_transaction.hpp"
#include <mutex>
MODULE_ABI_EXPORT
#define NOTNOW_PANEL_ASYNC_ICONS 1
struct PanelIconAnswer {
    HWND window = nullptr;
    DWORD pid = 0, tid = 0;
    ULONG_PTR token = 0;
    HICON icon = nullptr;
    bool executable = false;
    ~PanelIconAnswer() { if (icon) DestroyIcon(icon); }
};
struct PanelIconState {
    std::atomic<bool> cancelled{false};
    std::mutex lock;
    std::vector<std::unique_ptr<PanelIconAnswer>> ready;
};
struct PanelInputShape {
    HWND window = nullptr;
    RECT bounds{};
    int radius = -1;
    void apply(HWND target, const RECT& rectangle, int round) {
        if (!target || (window == target && radius == round && EqualRect(&bounds, &rectangle))) return;
        auto region = round > 0 ? CreateRoundRectRgn(rectangle.left, rectangle.top, rectangle.right + 1, rectangle.bottom + 1, 2 * round, 2 * round)
                                : CreateRectRgn(rectangle.left, rectangle.top, rectangle.right, rectangle.bottom);
        if (!region) return;
        // Cache before the call: SetWindowRgn can cause a synchronous window-position notification.
        window = target; bounds = rectangle; radius = round;
        if (!SetWindowRgn(target, region, FALSE)) {
            DeleteObject(region);
            window = nullptr;
        } // after success Windows owns the HRGN
    }
};
struct Panel {
    HWND w;
    HMONITOR monitor;
    Theme theme;
    int dpi, height; // `height` is the band thickness: height of a top/bottom panel, width of a left/right one
    bool appbar = false;
    bool workReserved = false; // overlay mode with our own taskbar: the band was cut out of the work area
    RECT journaledWork{}; // the cut last written to the recovery journal
    glass::Backdrop backdrop; // blur under the bar while [appearance] glass is on
    PanelInputShape inputShape, backdropInputShape;
    UINT appbarEdge = 0; // edge the appbar is registered for; a change needs ABM_REMOVE + ABM_NEW
    std::vector<HWND> tasks;
    std::vector<RECT> taskRects;
    // The user's order of the window icons: set by dragging an icon, kept (new windows go to the end) until the panel closes.
    std::vector<HWND> order;
    bool customOrder = false;
    HWND dragWindow = nullptr; // the icon under the pressed button; `dragging` once the pointer moved past the threshold
    POINT dragFrom{};
    bool dragging = false;
    // Edit mode: a whole part of the bar (panel::Block) held by the pointer, or -1; `donePressed` while the button is held.
    int dragBlock = -1;
    bool blockMoved = false, donePressed = false, editGestureRecorded = false;
    // Edit-mode motion: where each part stood in the last layout (along the bar), how far it still has to glide to its new place,
    // and for the held part where the pointer is and where it was grabbed.
    float blockShift[panel::BlockCount]{};
    long blockPos[panel::BlockCount]{};
    bool blockPosKnown = false;
    long grabOffset = 0, pointerAxis = 0;
    float heldPos = 0; // where the held part is drawn along the bar: eases toward the pointer every frame (a mouse reports less often than the screen refreshes)
    int heldFor = -1;  // the part `heldPos` belongs to
    int overflowPressed = 0;
    // Vertical panels show a window as its icon: handle (owned only when it came from SHGetFileInfo) and D2D bitmap.
    struct TaskIcon {
        HICON icon = nullptr;
        bool owned = false;
        ID2D1Bitmap* bitmap = nullptr;
        ID2D1Bitmap* overlayBitmap = nullptr;
        uint64_t overlayRevision = 0;
        int overlaySize = 0;
        int size = 0;
        ULONGLONG fetched = 0;
        DWORD pid = 0, tid = 0;
        ULONG_PTR token = 0;
        bool pending = false, executable = false;
    };
    std::map<HWND, TaskIcon> icons;
    render::BitmapOwner iconOwner;
    std::shared_ptr<PanelIconState> iconState = std::make_shared<PanelIconState>();
    size_t iconCursor = 0;
    ui::Tooltip tip, saveNotice;
    ui::TaskPreview preview;                          // thumbnails of the windows behind a task button
    std::map<HWND, std::vector<HWND>> members;         // task button (its first window) -> every window of the button
    std::map<HWND, int> pinOf;                         // task button -> index of the program pinned there
    std::vector<HWND> proxies;                         // one hidden window per pin whose program is not running
    std::vector<std::wstring> proxyTarget;             // the pin each proxy was made for (pins shift when one is removed)
    render::Surface surface;
    bool direct = false;
    ULONGLONG uncoveredSince = 0;
    ULONGLONG coverAt = 0; // the covering-window check costs ~0.3 ms (cross-process window calls): redone at most every 150 ms, at once on a foreground change
    bool covered = false;
    UINT autoHideInterval = 0;
    ui::Style buttonStyle; // Style::init reads the INI a dozen times: kept for a second instead of being rebuilt on every frame
    int buttonStyleDpi = 0;
    ULONGLONG buttonStyleAt = 0;
    panel::Layout layout;
    bool modeHot = false, modePressed = false; // pointer over / pressing the tiling badge
    bool clockOver = false, clockPressed = false; // the clock opens the notification centre
    ui::Press press; // the held element (PressClock, PressMode, PressSpace + i, PressTask + i): the ui::press rule, drawn by timer 6
    float clockAmount = 0.f, modeAmount = 0.f; // eased hover amounts (timer 6)
    int hoverKey = ui::Press::None;
    std::map<int, float> hoverAmounts;
    // `slide` is the displayed offset (0 in place, 1 outside), not a linear progress that changes meaning on reversal.
    RECT bandRect{};
    autohide::State hide;
    bool concealed = false;
    float slide = 0.f;
    motion::DirectedSlide slideMotion;
    vsync::Pump slidePump;
    vsync::Pump motionPump; // frames of the eased hover and the editor motion (timer 6 is only the fallback)
    double easeMs = 0;
};
static Host host;
static std::vector<Panel*> panels;
static tasknotify::Store taskNotifications;
static int current = 0, spaces = 5;
static bool gameFront = false; // GPU is parked on game entry; a low-rate edge poll still permits an explicit panel reveal
static wallpaper::Service wallpapers; // per-workspace wallpapers under the desktop icons (wallpaper_host.hpp)
static livepause::Service livePause; // Wallpaper Engine is paused while windows cover the desktop (live_pause.hpp)
static void startLivePause() { livePause.start(host.config, [](const std::wstring& text) { startupLog(host, text.c_str()); }); }
static bool tiled = true;
static bool ribbonMode = false; // EV_STATUS bit 1: the ribbon layout is active
static UINT appbarMsg;
static HWND desktop = nullptr;
static bool windowModule = true;
// Settings cached from the INI at Start and on EV_CONFIG, never in input or paint handlers.
static int panelHeight = 42, panelMargin = 8, panelRadius = 8, panelOpacity = 88;
static bool glassOn = false; // [appearance] glass=1 (experimental): the bar blurs what lies behind it
static WPARAM occupiedSpaces = 0;
static panel::Edge edge = panel::Edge::Top;
static std::vector<pins::Pin> pinList; // [panel] pinned=
static bool allSpaces = false; // [mouse] taskAllSpaces: the buttons of every workspace, not only the shown one
static HWND pendingActivate = nullptr;
static bool middleClose = false, wheelSwitch = true, clickMinimize = true, previewOn = true, groupOn = true;
static bool reserveWorkArea = false;
static std::vector<panel::Block> blockOrder = panel::defaultOrder(); // [appearance] panelOrder
static unsigned partsHidden = 0; // [appearance] panelHidden: bit per panel::Block that the bar does not show
static bool lengthContent = false; // [appearance] panelLength=content
static int lengthPercent = 100, panelAlign = 1; // panelLength=percent with panelLengthPercent; panelAlign start/center/end = 0/1/2
static bool editing = false; // edit mode: the parts of the bar are dragged around, nothing else reacts
#define NOTNOW_PANEL_SAVE_ERRORS 1
static ULONGLONG saveFailedUntil = 0;
static int trayKept = 0; // tray length remembered while edit mode hides the tray window
static autohide::Mode autoHide = autohide::Mode::Off; // [appearance] panelAutoHide
static foregroundcontext::State applicationFront;
static ui::PanelEditorCard editorCard; // sliders and chips beside the bar while it is edited
static void editorShow();
static void editorSync();
static std::wstring partName(panel::Block b);
static std::wstring fontFace = L"Segoe UI";
static render::Device device;
static ui::TilingOverlay tilingOverlay;
static ui::TilingNotice tilingNotice;
static ui::TilingFrame tilingFrame;
static ui::TilingGroups tilingGroups;
static Theme desktopTheme;
static int desktopDpi = 0;
// Length (width, or height on a left/right panel) of NotNow Shell's own tray when it is embedded in this panel's band.
static int liveTrayLength(const Panel* p) {
    // Not the first Shell_TrayWnd in z-order: Explorer raises its own hidden taskbar on Win+D and similar, and the mode
    // badge then lost its place next to the tray until the next conceal pass sank it again.
    HWND tray = nullptr;
    for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, L"Shell_TrayWnd", nullptr)) != nullptr;) {
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        if (pid == GetCurrentProcessId()) {
            tray = w;
            break;
        }
    }
    if (!tray || (!IsWindowVisible(tray) && !GetPropW(p->w, L"NotNow.TrayOverflow")) ||
        MonitorFromWindow(tray, MONITOR_DEFAULTTONEAREST) != p->monitor) return 0;
    RECT r;
    GetWindowRect(tray, &r);
    return panel::isVertical(edge) ? r.bottom - r.top : r.right - r.left;
}
// Edit mode hides the tray window (its icons would take the pointer from the bar), so its length is kept from before.
static HMONITOR trayKeptOn = nullptr;
static int trayLength(const Panel* p) {
    if (editing) return p->monitor == trayKeptOn ? trayKept : 0;
    return liveTrayLength(p);
}
// Icon of a window for the vertical panel: its own (WM_GETICON, class icon), else the icon of its executable.
static std::atomic<bool> iconWorkerBusy{false};
static std::atomic<ULONG_PTR> iconSequence{0};
static constexpr UINT PanelIconsReady = WM_APP + 94;
static const std::wstring& panelIconProperty() {
    static const auto name = L"NotNow.PanelIcon." + std::to_wstring(GetCurrentProcessId()) + L"." +
                             std::to_wstring((uintptr_t)&host);
    return name;
}
template<class Identity> static bool sameIconWindow(HWND window, const Identity& identity) {
    DWORD pid = 0;
    DWORD tid = GetWindowThreadProcessId(window, &pid);
    return pid && pid == identity.pid && tid == identity.tid && identity.token &&
           (ULONG_PTR)GetPropW(window, panelIconProperty().c_str()) == identity.token;
}
static HICON windowIcon(HWND w, bool& owned, ULONGLONG deadline, const PanelIconState& state) {
    owned = false;
    DWORD_PTR icon = 0;
    for (WPARAM kind : {(WPARAM)ICON_BIG, (WPARAM)ICON_SMALL2, (WPARAM)ICON_SMALL}) {
        auto now = GetTickCount64();
        if (state.cancelled || now >= deadline) return nullptr;
        if (SendMessageTimeoutW(w, WM_GETICON, kind, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK,
                                (UINT)std::min<ULONGLONG>(8, deadline - now), &icon) && icon)
            return (HICON)icon;
    }
    if (state.cancelled || GetTickCount64() >= deadline) return nullptr;
    if (auto h = (HICON)GetClassLongPtrW(w, GCLP_HICON)) return h;
    if (auto h = (HICON)GetClassLongPtrW(w, GCLP_HICONSM)) return h;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t path[MAX_PATH * 2];
        DWORD size = MAX_PATH * 2;
        bool got = QueryFullProcessImageNameW(process, 0, path, &size) != 0;
        CloseHandle(process);
        SHFILEINFOW info{};
        if (got && SHGetFileInfoW(path, 0, &info, sizeof(info), SHGFI_ICON | SHGFI_LARGEICON) && info.hIcon) {
            owned = true;
            return info.hIcon;
        }
    }
    return nullptr;
}
static void dropIcon(Panel::TaskIcon& i, HWND window = nullptr) {
    if (window && i.token && (ULONG_PTR)GetPropW(window, panelIconProperty().c_str()) == i.token)
        RemovePropW(window, panelIconProperty().c_str());
    render::release(i.bitmap);
    render::release(i.overlayBitmap);
    if (i.owned && i.icon) DestroyIcon(i.icon);
    i = {};
}
static void freeIcons(Panel* p) {
    p->iconState->cancelled = true;
    {
        std::lock_guard<std::mutex> lock(p->iconState->lock);
        p->iconState->ready.clear();
    }
    for (auto& entry : p->icons) dropIcon(entry.second, entry.first);
    p->icons.clear();
    p->iconOwner = {};
}
static void acceptIcons(Panel* p) {
    std::vector<std::unique_ptr<PanelIconAnswer>> ready;
    {
        std::lock_guard<std::mutex> lock(p->iconState->lock);
        ready.swap(p->iconState->ready);
    }
    for (auto& result : ready) {
        auto found = p->icons.find(result->window);
        if (found == p->icons.end() || found->second.token != result->token || !sameIconWindow(result->window, *result)) continue;
        auto& entry = found->second;
        entry.pending = false;
        entry.fetched = GetTickCount64();
        if (!result->icon) continue; // keep the previous usable icon on a transient failure
        render::release(entry.bitmap);
        if (entry.owned && entry.icon) DestroyIcon(entry.icon);
        entry.icon = result->icon;
        result->icon = nullptr;
        entry.owned = true;
        entry.executable = result->executable;
        entry.size = 0;
    }
}
struct PanelIconRequest { HWND window; DWORD pid, tid; ULONG_PTR token; };
struct PanelIconWork {
    HWND target;
    std::shared_ptr<PanelIconState> state;
    std::vector<PanelIconRequest> requests;
};
static void CALLBACK fetchPanelIcons(PTP_CALLBACK_INSTANCE, void* context) {
    std::unique_ptr<PanelIconWork> work((PanelIconWork*)context);
    auto deadline = GetTickCount64() + 100;
    HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    for (const auto& request : work->requests) {
        if (work->state->cancelled || GetTickCount64() >= deadline) break;
        if (!sameIconWindow(request.window, request)) continue;
        bool owned = false;
        auto raw = windowIcon(request.window, owned, deadline, *work->state);
        HICON copy = owned ? raw : raw ? CopyIcon(raw) : nullptr;
        auto answer = std::make_unique<PanelIconAnswer>();
        answer->window = request.window;
        answer->pid = request.pid;
        answer->tid = request.tid;
        answer->token = request.token;
        answer->icon = copy;
        answer->executable = owned;
        if (!sameIconWindow(request.window, request)) continue;
        std::lock_guard<std::mutex> lock(work->state->lock);
        if (!work->state->cancelled) work->state->ready.push_back(std::move(answer));
    }
    if (SUCCEEDED(co)) CoUninitialize();
    iconWorkerBusy = false;
    // No heap payload is posted. The state owns replies even if the target dies
    // before dispatch; the property rejects a recycled panel HWND.
    if (!work->state->cancelled && GetPropW(work->target, L"NotNow.PanelIconState") == work->state.get())
        PostMessageW(work->target, PanelIconsReady, 0, 0);
}
// UI work is bounded by four requests, 64 inspected entries and a 2 ms budget.
// Only one pinned callback per module may fetch icons; shell icon handlers never
// execute on the UI thread. Its 100 ms budget is checked between API calls.
static void syncIcons(Panel* p) {
    auto now = GetTickCount64();
    acceptIcons(p);
    for (auto it = p->icons.begin(); it != p->icons.end();)
        if (std::find(p->tasks.begin(), p->tasks.end(), it->first) == p->tasks.end()) {
            dropIcon(it->second, it->first);
            it = p->icons.erase(it);
        } else
            ++it;
    if (gameFront || p->iconState->cancelled || p->tasks.empty() || iconWorkerBusy.exchange(true)) return;
    auto work = std::make_unique<PanelIconWork>();
    work->target = p->w;
    work->state = p->iconState;
    for (size_t visited = 0; visited < std::min<size_t>(64, p->tasks.size()) && work->requests.size() < 4; ++visited) {
        if (GetTickCount64() - now >= 2) break;
        auto w = p->tasks[p->iconCursor++ % p->tasks.size()];
        auto& entry = p->icons[w];
        if (entry.token && !sameIconWindow(w, entry)) dropIcon(entry, w);
        if (entry.fetched && now - entry.fetched < 4000) continue;
        if (entry.executable && entry.icon) { // the executable's icon never changes
            entry.fetched = now;
            continue;
        }
        if (!entry.token) {
            entry.tid = GetWindowThreadProcessId(w, &entry.pid);
            entry.token = ++iconSequence;
            if (!entry.pid || !SetPropW(w, panelIconProperty().c_str(), (HANDLE)entry.token)) {
                entry.token = 0;
                // UIPI can reject a property on an elevated window. Its class
                // icon needs no asynchronous reply or foreign message handler.
                auto raw = (HICON)GetClassLongPtrW(w, GCLP_HICON);
                if (!raw) raw = (HICON)GetClassLongPtrW(w, GCLP_HICONSM);
                if (auto copy = raw ? CopyIcon(raw) : nullptr) {
                    render::release(entry.bitmap);
                    if (entry.owned && entry.icon) DestroyIcon(entry.icon);
                    entry.icon = copy;
                    entry.owned = true;
                    entry.size = 0;
                }
                entry.fetched = now;
                continue;
            }
        }
        entry.pending = true;
        work->requests.push_back({w, entry.pid, entry.tid, entry.token});
    }
    if (work->requests.empty()) { iconWorkerBusy = false; return; }
    static TP_CALLBACK_ENVIRON environment = [] {
        TP_CALLBACK_ENVIRON value;
        InitializeThreadpoolEnvironment(&value);
        HMODULE module = nullptr;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(&fetchPanelIcons), &module)) SetThreadpoolCallbackLibrary(&value, module);
        return value;
    }();
    if (TrySubmitThreadpoolCallback(fetchPanelIcons, work.get(), &environment)) work.release();
    else iconWorkerBusy = false;
}
static void loadSettings() {
    spaces = number(host.config, L"windows", L"workspaces", 5, 1, 9);
    windowModule = GetPrivateProfileIntW(L"modules", L"windows", 1, host.config) != 0 && !safemode::active(); // safe mode: no tiling
    panelHeight = number(host.config, L"appearance", L"panelHeight", 42, 28, 90);
    panelMargin = number(host.config, L"appearance", L"panelMargin", 8, 0, 24);
    panelRadius = number(host.config, L"appearance", L"panelRadius", 8, 0, 100); // above half the bar thickness it is a capsule
    partsHidden = panel::parseMask(ini(host.config, L"appearance", L"panelHidden", L""));
    {
        auto length = ini(host.config, L"appearance", L"panelLength", L"full");
        lengthContent = length == L"content";
        lengthPercent = length == L"percent" ? number(host.config, L"appearance", L"panelLengthPercent", 70, 30, 100) : 100;
        auto align = ini(host.config, L"appearance", L"panelAlign", L"center");
        panelAlign = align == L"start" ? 0 : align == L"end" ? 2 : 1;
    }
    blockOrder = panel::parseOrder(ini(host.config, L"appearance", L"panelOrder", L""));
    glassOn = glass::active(host.config);
    panelOpacity = ui::highContrast() ? 100 : number(host.config, L"appearance", L"panelOpacity", 88, 40, 100);
    ui::follow(host.config); // text size and density of this module (the bar draws with the kit tokens)
    fontFace = ini(host.config, L"appearance", L"font", L"Segoe UI");
    tr::setLanguage(ini(host.config, L"ui", L"language", L"auto"));
    edge = panel::parseEdge(ini(host.config, L"appearance", L"panelPosition", L"top"));
    reserveWorkArea = GetPrivateProfileIntW(L"appearance", L"reserveWorkArea", 0, host.config) != 0;
    autoHide = safemode::active() ? autohide::Mode::Off : autohide::parse(ini(host.config, L"appearance", L"panelAutoHide", L"off"));
    middleClose = GetPrivateProfileIntW(L"mouse", L"taskMiddleClose", 0, host.config) != 0;
    clickMinimize = GetPrivateProfileIntW(L"mouse", L"taskClickMinimize", 1, host.config) != 0;
    previewOn = GetPrivateProfileIntW(L"mouse", L"taskPreview", 1, host.config) != 0;
    pinList = pins::parse(ini(host.config, L"panel", L"pinned", L""));
    allSpaces = GetPrivateProfileIntW(L"mouse", L"taskAllSpaces", 0, host.config) != 0;
    groupOn = GetPrivateProfileIntW(L"mouse", L"taskGroup", 1, host.config) != 0;
    wheelSwitch = GetPrivateProfileIntW(L"mouse", L"workspaceWheel", 1, host.config) != 0;
    desktopTheme.free();
    desktopDpi = 0;
}
// With our own Shell_TrayWnd on top (tray takeover) appbar messages go to nobody: registering would only leave
// a reservation Explorer never releases. The windows module cuts the band out of the tiling area instead.
static bool ownTaskbarMode() {
    return !host.shell && !safemode::active() && GetPrivateProfileIntW(L"tray", L"takeover", 0, host.config) != 0 &&
           GetPrivateProfileIntW(L"explorer", L"hideTaskbar", 0, host.config) != 0;
}
// Nobody else reserves the band then (our own taskbar, or no Explorer): the work area is cut here so desktop icons,
// maximised windows and dialogs never end up behind the panel. Explorer, another NotNow Shell instance or a display
// event can reset it, so this runs again on WM_SETTINGCHANGE and from a slow timer; it only writes on a mismatch.
// Windows applies SPI_SETWORKAREA to the primary monitor only.
// The write is not broadcast (SPIF_SENDCHANGE reaches Explorer's taskbar, which answered by resetting the work area
// within 100 ms and made every window relayout twice a second); only the desktop icon view is told.
static void tellDesktop() {
    auto notify = [](HWND parent) {
        for (HWND view = FindWindowExW(parent, nullptr, L"SHELLDLL_DefView", nullptr); view;
             view = FindWindowExW(parent, view, L"SHELLDLL_DefView", nullptr)) {
            SendNotifyMessageW(view, WM_SETTINGCHANGE, SPI_SETWORKAREA, 0);
            if (auto list = FindWindowExW(view, nullptr, L"SysListView32", nullptr))
                SendNotifyMessageW(list, WM_SETTINGCHANGE, SPI_SETWORKAREA, 0);
        }
    };
    notify(FindWindowW(L"Progman", nullptr));
    for (HWND w = FindWindowW(L"WorkerW", nullptr); w; w = FindWindowExW(nullptr, w, L"WorkerW", nullptr)) notify(w);
}
static void keepWorkArea(Panel* p) {
    if (!ownTaskbarMode() && !(host.shell && reserveWorkArea)) return;
    workarea::Monitor mi;
    if (!workarea::info(p->monitor, mi)) return;
    // Auto-hide "always" keeps no band: the whole monitor (an Explorer taskbar strip left in it is taken back too).
    RECT work = autohide::reservesWorkArea(autoHide) ? panel::without(mi.bounds, p->height, edge) : mi.bounds;
    p->workReserved = true;
    if (EqualRect(&mi.work, &work)) return;
    // Something keeps resetting it: Explorer settles for a few seconds after start (taskbar auto-hide): pause between bursts instead of writing every tick.
    static ULONGLONG windowStart = 0, quietUntil = 0;
    static int rounds = 0;
    auto now = GetTickCount64();
    if (now < quietUntil) return;
    if (now - windowStart > 10000) { windowStart = now; rounds = 0; }
    if (++rounds > 4) {
        quietUntil = now + 5000;
        startupLog(host, L"work area keeps being reset by another program; retrying in 5 s");
        return;
    }
    wchar_t line[160];
    swprintf(line, 160, L"work area reasserted was=%ld,%ld,%ld,%ld want=%ld,%ld,%ld,%ld t=%ls", mi.work.left, mi.work.top,
             mi.work.right, mi.work.bottom, work.left, work.top, work.right, work.bottom, stamp().c_str());
    startupLog(host, line);
    // The journal first (what the area was, what we make it), so a crash after the write below can be undone.
    if (!EqualRect(&p->journaledWork, &work)) {
        if (journal::markCutFile(journal::path(host.config), mi.device, journal::box(mi.bounds), journal::box(mi.work), journal::box(work)))
            p->journaledWork = work;
        else
            startupLog(host, L"recovery journal not writable; the work area cut cannot be undone after a crash");
    }
    workarea::set(mi, work, false);
    tellDesktop();
}
// ---- Auto-hide (panel_autohide.hpp) ----
constexpr UINT_PTR AutoHideTimer = 7, SlideTimer = 8, MotionFrame = 66;
static void refresh(Panel* p);
static void openFlyoutAt(HWND owner, const wchar_t* exe, const wchar_t* option, FlyoutKind kind);
static void updatePanelLayout(Panel* p);
static void autoHideArm(Panel* p);
static HWND coveredApplication(Panel* p) {
    if(auto w=coveringForeground(p->monitor))return w;
    return coveringWindow(applicationFront.observeCached(GetForegroundWindow(), 100),p->monitor);
}
static void pauseSlide(Panel* p) {
    p->slidePump.enable(false);
    KillTimer(p->w, SlideTimer);
}
// The band moved outwards by `out` of its thickness (0 = in place); by default where the slide stands now.
static RECT slideRect(const Panel* p, float out = -1.f) {
    RECT r = p->bandRect;
    int d = (int)lroundf((out < 0.f ? p->slide : out) * (float)p->height);
    switch (edge) {
        case panel::Edge::Top: OffsetRect(&r, 0, -d); break;
        case panel::Edge::Bottom: OffsetRect(&r, 0, d); break;
        case panel::Edge::Left: OffsetRect(&r, -d, 0); break;
        case panel::Edge::Right: OffsetRect(&r, d, 0); break;
    }
    return r;
}
static void finishSlide(Panel* p) {
    p->slide = p->concealed ? 1.f : 0.f;
    pauseSlide(p);
    auto r = slideRect(p);
    SetWindowPos(p->w, HWND_TOPMOST, r.left, r.top, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    if (p->concealed) {
        ShowWindow(p->w, SW_HIDE);
        p->backdrop.hide();
    } else {
        RemovePropW(p->w, L"NotNow.Concealed");
        PostMessageW(host.window, EV_REFRESH, 0, 0); // the tray comes back once the bar is in place
    }
}
// Starts sliding the panel out (concealed) or in. The tray hides at once and returns after the slide (tray.cpp).
static void setConcealed(Panel* p, bool concealed, bool immediate = false) {
    if (p->concealed == concealed) { if (immediate) finishSlide(p); return; }
    p->concealed = concealed;
    if (concealed) p->preview.hideNow();
    startupLog(host, (std::wstring(concealed ? L"panel auto-hide out at " : L"panel auto-hide in at ") + stamp()).c_str());
    SetPropW(p->w, L"NotNow.Concealed", (HANDLE)1);
    if (concealed) PostMessageW(host.window, EV_REFRESH, 0, 0);
    if (immediate) { finishSlide(p); return; }
    if(concealed&&!IsWindowVisible(p->w)){finishSlide(p);return;}
    if (!concealed && !IsWindowVisible(p->w)) {
        auto r = slideRect(p);
        SetWindowPos(p->w, HWND_TOPMOST, r.left, r.top, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    if (motion::reducedMotion()) {
        finishSlide(p);
        return;
    }
    p->slideMotion.begin(p->slide, concealed ? 1.f : 0.f, vsync::nowMs(), concealed ? motion::Close : motion::Open);
    if (!p->slideMotion.moving(vsync::nowMs())) { finishSlide(p); return; }
    if (p->slidePump.start(p->w, WM_TIMER, SlideTimer)) p->slidePump.enable(true);
    else SetTimer(p->w, SlideTimer, 15, nullptr);
}
static void stepSlide(Panel* p) {
    double now = vsync::nowMs();
    if (!p->slideMotion.moving(now) || motion::reducedMotion()) {
        finishSlide(p);
        return;
    }
    p->slide = p->slideMotion.value(now);
    auto r = slideRect(p);
    SetWindowPos(p->w, HWND_TOPMOST, r.left, r.top, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    InvalidateRect(p->w, nullptr, FALSE); // the glass backdrop follows the bar when it is drawn
}
// True when this thread's desktop is the one receiving input (true when that cannot be told).
static bool onInputDesktop() {
    HDESK input = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!input) return true;
    wchar_t inputName[128]{}, ownName[128]{};
    bool same = !GetUserObjectInformationW(input, UOI_NAME, inputName, sizeof(inputName), nullptr) ||
                !GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, ownName, sizeof(ownName), nullptr) ||
                !_wcsicmp(inputName, ownName);
    CloseDesktop(input);
    return same;
}
static bool ourPopupInFront() {
    // Asked on every auto-hide tick: the class of a window does not change, so the answer for the same window is kept for half a second.
    static HWND lastWindow = nullptr;
    static bool lastAnswer = false;
    static ULONGLONG lastAt = 0;
    HWND front = GetForegroundWindow();
    ULONGLONG now = GetTickCount64();
    if (front && front == lastWindow && now - lastAt < 500) return lastAnswer;
    wchar_t cls[64]{};
    GetClassNameW(front, cls, 64);
    lastWindow = front;
    lastAt = now;
    lastAnswer = !wcsncmp(cls, L"NotNow Shell.", std::size(L"NotNow Shell.") - 1) || !wcscmp(cls, L"Shell_TrayWnd");
    return lastAnswer;
}
static void autoHideTick(Panel* p) {
    auto now = GetTickCount64();
    if (gameFront) {
        p->covered = true;
        p->coverAt = now;
    } else if (now - p->coverAt >= 150) {
        p->covered = coveredApplication(p) != nullptr;
        p->coverAt = now;
    }
    bool fullscreen = p->covered;
    if (fullscreen) p->uncoveredSince = 0;
    else if (p->hide.fullscreen) {
        // Retain fullscreen policy through brief foreground/geometry hand-offs, without blocking an edge reveal.
        if (!p->uncoveredSince) p->uncoveredSince = now;
        fullscreen = now - p->uncoveredSince < 400;
    }
    bool enteredFullscreen = fullscreen && !p->hide.fullscreen;
    if (editing && !fullscreen) { // editing the bar: it stays in view
        setConcealed(p, false);
        return;
    }
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(p->monitor, &mi)) return;
    auto fg = applicationFront.observeCached(GetForegroundWindow(), 100);
    autohide::Input in;
    in.mode = autoHide;
    in.now = now;
    in.fullscreenInFront = fullscreen;
    bool here = fg && !IsIconic(fg) && MonitorFromWindow(fg, MONITOR_DEFAULTTONULL) == p->monitor;
    in.maximizedInFront = here && IsZoomed(fg);
    POINT pt{};
    // Off the input desktop (tests on a private desktop) the cursor reads as 0,0 — the very corner that counts as the
    // edge: there is no pointer for this panel then.
    bool pointer = GetCursorPos(&pt) && !(pt.x == 0 && pt.y == 0 && !onInputDesktop());
    RECT m = mi.rcMonitor;
    bool inSpan = edge == panel::Edge::Top || edge == panel::Edge::Bottom ? pt.x >= m.left && pt.x < m.right
                                                                          : pt.y >= m.top && pt.y < m.bottom;
    int s = autohide::EdgeSlack;
    in.pointerAtEdge = pointer && inSpan && (edge == panel::Edge::Top      ? pt.y >= m.top && pt.y < m.top + s
                                  : edge == panel::Edge::Bottom ? pt.y >= m.bottom - s && pt.y < m.bottom
                                  : edge == panel::Edge::Left   ? pt.x >= m.left && pt.x < m.left + s
                                                                : pt.x >= m.right - s && pt.x < m.right);
    RECT actual{};GetWindowRect(p->w,&actual);
    POINT local{pt.x-actual.left,pt.y-actual.top};
    in.pointerOverPanel = pointer && IsWindowVisible(p->w) && PtInRect(&p->layout.bar, local) != 0;
    in.winHeld = ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) != 0;
    in.popupOpen = ourPopupInFront();
    in.gameInFront = gameFront && fullscreen;
    bool shown = autohide::step(p->hide, in);
    setConcealed(p, !shown, enteredFullscreen);
    autoHideArm(p);
}
// Fullscreen needs edge polling even in Off mode. No input window is left behind to catch the edge.
static void autoHideArm(Panel* p) {
    UINT interval = autoHide != autohide::Mode::Off || p->hide.fullscreen || gameFront ? (gameFront ? 250 : 50) : 0;
    if (interval == p->autoHideInterval) return;
    p->autoHideInterval = interval;
    if (interval) SetTimer(p->w, AutoHideTimer, interval, nullptr);
    else KillTimer(p->w, AutoHideTimer);
}
static void place(Panel* p) {
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(p->monitor, &mi);
    RECT r = mi.rcMonitor;
    // The window is the whole band; the visible bar floats inside it by panelMargin.
    p->height = MulDiv(panelHeight + 2 * panelMargin, p->dpi, 96);
    UINT abEdge = edge == panel::Edge::Bottom ? ABE_BOTTOM
                  : edge == panel::Edge::Left ? ABE_LEFT
                  : edge == panel::Edge::Right ? ABE_RIGHT
                                               : ABE_TOP;
    APPBARDATA a{sizeof(a)};
    a.hWnd = p->w;
    a.uEdge = abEdge;
    a.rc = r;
    if (p->appbar && p->appbarEdge != abEdge) {
        taskbar::appBarMessage(ABM_REMOVE, &a);
        p->appbar = false;
    }
    bool ownTaskbar = ownTaskbarMode();
    bool reserve = autohide::reservesWorkArea(autoHide); // auto-hide overlays native maximize, with no appbar resize
    if (p->appbar && (ownTaskbar || !reserve)) {
        taskbar::appBarMessage(ABM_REMOVE, &a);
        p->appbar = false;
    }
    if (!host.shell && !ownTaskbar && reserve && !p->appbar && !safemode::active()) { // safe mode sends nothing to Explorer's taskbar: the panel floats
        a.uCallbackMessage = appbarMsg;
        UINT_PTR added = 0; // Explorer not answering in time: no appbar this round, place() retries on the next call
        p->appbar = taskbar::appBarMessage(ABM_NEW, &a, &added) && added != 0;
        p->appbarEdge = abEdge;
    }
    if (p->appbar && taskbar::appBarMessage(ABM_QUERYPOS, &a)) {
        a.rc = panel::band(a.rc, p->height, edge);
        taskbar::appBarMessage(ABM_SETPOS, &a);
        r = a.rc;
    } else
        r = panel::band(r, p->height, edge);
    p->bandRect = r;
    r = slideRect(p);
    SetWindowPos(p->w, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE);
    updatePanelLayout(p);
    autoHideArm(p);
    keepWorkArea(p); // restored in releaseWorkArea
    // Icons the user left in the strip the panel now covers move out of it once (the work area alone does not move them).
    if (!host.shell && !safemode::active() && (MONITORINFOF_PRIMARY & mi.dwFlags)) desktopicons::nudgeOnce(mi.rcMonitor, p->height, edge);
}
static void releaseWorkArea(const Panel* p) {
    if (!p->workReserved && (!host.shell || !reserveWorkArea)) return;
    workarea::Monitor mi;
    if (!workarea::info(p->monitor, mi)) return;
    // Back to what the area was before our first cut (a visible Explorer taskbar keeps its strip); the whole monitor
    // when the journal does not say.
    RECT target = mi.bounds;
    auto file = journal::path(host.config);
    journal::Box bounds, original;
    if (journal::originalOf(file, mi.device, bounds, original) && bounds == journal::box(mi.bounds)) target = journal::rect(original);
    if (workarea::set(mi, target, true)) journal::clearCutFile(file, mi.device);
}
// Windows of one program share a button: by the application's own id when it has one (Store apps), else by its executable.
static std::wstring groupKey(HWND w) {
    auto id = pins::shell::aumidOf(w);
    if (!id.empty()) return L"id:" + id;
    auto image = pins::shell::imageOf(w);
    return image.empty() ? L"win:" + std::to_wstring((UINT_PTR)w) : L"exe:" + pins::lower(image); // unknown program: its own button
}
// ---- Pinned programs ----------------------------------------------------------------------------------------------------
// A pin whose program is not running is a hidden proxy window: the bar treats it like any other task (icon, title, order),
// a click starts the program instead of activating a window.
static LRESULT CALLBACK pinProxyProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (m == WM_GETICON) return (LRESULT)GetPropW(w, L"NotNow.PinIcon");
    if (m == WM_DESTROY) {
        if (auto icon = (HICON)GetPropW(w, L"NotNow.PinIcon")) DestroyIcon(icon);
        RemovePropW(w, L"NotNow.PinIcon");
        RemovePropW(w, L"NotNow.PinIndex");
    }
    return DefWindowProcW(w, m, a, b);
}
static HINSTANCE pinInstance() {
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&pinProxyProc, &module);
    return module;
}
static bool isPinProxy(HWND w) { return IsWindow(w) && GetPropW(w, L"NotNow.PinIndex") != nullptr; }
static int pinIndexOfProxy(HWND w) { return (int)(INT_PTR)GetPropW(w, L"NotNow.PinIndex") - 1; }
static HWND pinProxy(Panel* p, int index) {
    if ((int)p->proxies.size() <= index) { p->proxies.resize(index + 1, nullptr); p->proxyTarget.resize(index + 1); }
    auto& proxy = p->proxies[index];
    if (proxy && IsWindow(proxy) && pinIndexOfProxy(proxy) == index && p->proxyTarget[index] == pinList[index].target) return proxy;
    if (proxy && IsWindow(proxy)) DestroyWindow(proxy);
    p->proxyTarget[index] = pinList[index].target;
    auto instance = pinInstance();
    WNDCLASSW wc{};
    wc.lpfnWndProc = pinProxyProc;
    wc.hInstance = instance;
    wc.lpszClassName = L"NotNow.PinProxy";
    RegisterClassW(&wc);
    auto name = pins::shell::displayName(pinList[index].target);
    proxy = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, name.c_str(), WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, instance, nullptr);
    if (proxy) {
        SetPropW(proxy, L"NotNow.PinIndex", (HANDLE)(INT_PTR)(index + 1));
        if (auto icon = pins::shell::iconOf(pinList[index].target, 32)) SetPropW(proxy, L"NotNow.PinIcon", icon);
    }
    return proxy;
}
static void dropProxies(Panel* p, size_t keep) {
    for (size_t i = 0; i < p->proxies.size(); ++i)
        if (p->proxies[i] && (i >= keep || !IsWindow(p->proxies[i]) || p->proxyTarget[i] != pinList[i].target)) {
            if (IsWindow(p->proxies[i])) DestroyWindow(p->proxies[i]);
            p->proxies[i] = nullptr;
        }
}
static void launchPin(int index) {
    if (index >= 0 && index < (int)pinList.size()) run(nullptr, pinList[index].target);
}
static bool savePins() { return writeConfigValue(host.config, L"panel", L"pinned", pins::format(pinList).empty() ? nullptr : pins::format(pinList).c_str()); }
// One button per program: the first window of a program (in the order of the bar) stands for all of them.
static void groupTasks(Panel* p) {
    p->members.clear();
    p->pinOf.clear();
    std::vector<HWND> buttons;
    if (!groupOn) {
        for (auto w : p->tasks) { p->members[w] = {w}; buttons.push_back(w); }
    } else {
        std::map<std::wstring, HWND> first;
        for (auto w : p->tasks) {
            auto key = groupKey(w);
            auto found = first.find(key);
            if (found == first.end()) {
                first[key] = w;
                buttons.push_back(w);
                p->members[w] = {w};
            } else
                p->members[found->second].push_back(w);
        }
    }
    // Pinned programs come first, in the order they were pinned: the running one takes its place, the others stand as a proxy.
    std::vector<HWND> ordered;
    std::vector<bool> used(buttons.size(), false);
    for (int i = 0; i < (int)pinList.size(); ++i) {
        int found = -1;
        for (size_t b = 0; b < buttons.size() && found < 0; ++b)
            if (!used[b] && pins::matches(pinList[i], pins::lower(pins::shell::imageOf(buttons[b])), pins::shell::aumidOf(buttons[b]))) found = (int)b;
        if (found >= 0) {
            used[found] = true;
            ordered.push_back(buttons[found]);
            p->pinOf[buttons[found]] = i;
        } else if (auto proxy = pinProxy(p, i)) {
            ordered.push_back(proxy);
            p->members[proxy] = {proxy};
            p->pinOf[proxy] = i;
        }
    }
    dropProxies(p, pinList.size());
    for (size_t b = 0; b < buttons.size(); ++b)
        if (!used[b]) ordered.push_back(buttons[b]);
    p->tasks = ordered;
}
static const std::vector<HWND>& windowsOf(Panel* p, HWND button) {
    static const std::vector<HWND> none;
    auto found = p->members.find(button);
    if (found != p->members.end()) return found->second;
    static std::vector<HWND> one;
    one = {button};
    return one;
}
static bool isForegroundRoot(HWND w) { return GetAncestor(GetForegroundWindow(), GA_ROOT) == w; }
static bool buttonFocused(Panel* p, HWND button) {
    for (auto w : windowsOf(p, button)) if (isForegroundRoot(w)) return true;
    return false;
}
// Attention, overlay and progress of a button: those of its windows (one of each kind is shown).
static const tasknotify::Entry* groupEntry(Panel* p, HWND button) {
    static tasknotify::Entry combined;
    combined = {};
    bool any = false;
    for (auto w : windowsOf(p, button))
        if (auto e = taskNotifications.get(w)) {
            any = true;
            combined.attention = combined.attention || e->attention;
            if (!combined.overlay && e->overlay) { combined.overlay = e->overlay; combined.revision = e->revision; }
            if (!combined.progress && e->progress) { combined.progress = e->progress; combined.value = e->value; }
        }
    return any ? &combined : nullptr;
}
static BOOL CALLBACK collect(HWND w, LPARAM arg) {
    auto p = (Panel*)arg;
    bool listed = appWindow(w) || (allSpaces && GetPropW(w, L"NotNow.Hidden") && appWindow(w, true));
    if (listed && MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST) == p->monitor) p->tasks.push_back(w);
    return TRUE;
}
static void publishTaskIndicators(Panel* p) {
    UINT_PTR attention=0, overlays=0;
    for(auto w:p->tasks) if(auto state=taskNotifications.get(w)) {
        attention+=state->attention; overlays+=state->overlay!=nullptr;
    }
    SetPropW(p->w,L"NotNow.TaskAttention",(HANDLE)attention);
    SetPropW(p->w,L"NotNow.TaskOverlays",(HANDLE)overlays);
}
static void refresh(Panel* p) {
    taskNotifications.prune();
    // Fullscreen shares the normal hide/reveal state machine. Hide immediately on entry, then permit an explicit
    // edge reveal over the application; never resize it or keep an invisible full-width input surface above it.
    autoHideTick(p);
    if (p->hide.fullscreen) {
        tilingFrame.hide();
        tilingOverlay.end();
        tilingGroups.destroy();
        if (!p->hide.shown) return;
    }
    p->tasks.clear();
    EnumWindows(collect, (LPARAM)p);
    if (p->customOrder) {
        std::vector<HWND> sorted;
        for (auto w : p->order)
            if (std::find(p->tasks.begin(), p->tasks.end(), w) != p->tasks.end()) sorted.push_back(w);
        for (auto w : p->tasks)
            if (std::find(sorted.begin(), sorted.end(), w) == sorted.end()) sorted.push_back(w);
        p->tasks = p->order = sorted;
    }
    groupTasks(p);
    syncIcons(p);
    publishTaskIndicators(p);
    updatePanelLayout(p);
    InvalidateRect(p->w, nullptr, FALSE);
}
constexpr int PressClock = 1, PressMode = 2, PressMore = 3, PressCancel = 4, PressReset = 5, PressDone = 6, PressSpace = 100, PressTask = 1000;
// What lies under `pt` for the press rule (None: nothing that reacts).
static int pressKeyAt(const Panel* p, POINT pt) {
    if (PtInRect(&p->layout.more, pt)) return PressMore;
    if (editing && PtInRect(&p->layout.cancel, pt)) return PressCancel;
    if (editing && PtInRect(&p->layout.reset, pt)) return PressReset;
    if (editing && PtInRect(&p->layout.done, pt)) return PressDone;
    if (windowModule && PtInRect(&p->layout.mode, pt)) return PressMode;
    if (PtInRect(&p->layout.clock, pt)) return PressClock;
    for (size_t i = 0; i < p->layout.spaces.size(); ++i)
        if (PtInRect(&p->layout.spaces[i], pt)) return PressSpace + (int)i;
    for (size_t i = 0; i < p->taskRects.size() && i < p->tasks.size(); ++i)
        if (PtInRect(&p->taskRects[i], pt)) return PressTask + (int)i;
    return ui::Press::None;
}
// `order`: the order to lay out (edit mode asks what the bar would look like without the part being dragged).
static panel::Layout layoutFor(Panel* p, const std::vector<panel::Block>* order = nullptr) {
    RECT r;
    GetClientRect(p->w, &r);
    panel::Metrics m;
    m.width = r.right;
    m.height = r.bottom;
    m.dpi = p->dpi;
    m.margin = panelMargin;
    m.spaces = spaces;
    m.tasks = (int)p->tasks.size();
    m.cellPercent = (int)(ui::density::Rows * 100.f + .5f); // [appearance] density: workspace and task cells
    m.tray = trayLength(p);
    m.vertical = panel::isVertical(edge);
    m.order = order ? *order : blockOrder;
    m.editing = editing;
    m.hidden = partsHidden;
    m.lengthContent = lengthContent;
    m.lengthPercent = lengthPercent;
    m.align = panelAlign;
    m.radius = panelRadius;
    return panel::compute(m);
}
static int panelInputRadius(const Panel* p, const RECT& bar) {
    int half=std::max(0L,std::min(bar.right-bar.left,bar.bottom-bar.top)/2);
    return p->direct ? std::min(half,MulDiv(panelRadius,p->dpi,96)) : 0;
}
static long blockStart(const Panel* p, int b) {
    const RECT& r = p->layout.block[b];
    return panel::isVertical(edge) ? r.top : r.left;
}
// A part that changed place in the edit session does not jump: it starts where it stood and glides (timer 6 eases `blockShift` to 0).
static void trackBlockMotion(Panel* p) {
    bool any = false;
    for (int b = 0; b < panel::BlockCount; ++b) {
        const RECT& r = p->layout.block[b];
        bool shown = r.right > r.left && r.bottom > r.top;
        long now = shown ? blockStart(p, b) : LONG_MIN;
        if (editing && p->blockPosKnown && shown && p->blockPos[b] != LONG_MIN && !ui::reducedMotion())
            p->blockShift[b] = std::clamp(p->blockShift[b] + (float)(p->blockPos[b] - now), -4000.f, 4000.f);
        else if (!editing || !shown)
            p->blockShift[b] = 0.f;
        p->blockPos[b] = now;
        any |= std::fabs(p->blockShift[b]) >= .5f;
    }
    p->blockPosKnown = editing;
    if (any) SetTimer(p->w, 6, 15, nullptr);
}
// How far the held part is from its slot: it follows the pointer along the bar, kept inside the bar.
static long heldTarget(const Panel* p) {
    bool vertical = panel::isVertical(edge);
    const RECT& r = p->layout.block[p->dragBlock];
    long length = vertical ? r.bottom - r.top : r.right - r.left;
    long from = vertical ? p->layout.bar.top : p->layout.bar.left, to = vertical ? p->layout.bar.bottom : p->layout.bar.right;
    return std::clamp(p->pointerAxis - p->grabOffset, from, std::max(from, to - length));
}
static float heldDelta(const Panel* p) {
    if (p->dragBlock < 0 || !p->dragging) return 0.f;
    float position = p->heldFor == p->dragBlock ? p->heldPos : (float)heldTarget(p);
    return position - (float)blockStart(p, p->dragBlock);
}
// One frame of the held part: it chases the pointer (about 25 ms behind) instead of jumping to each mouse report.
static bool stepHeld(Panel* p, float dt) {
    if (!(editing && p->dragBlock >= 0 && p->dragging)) { p->heldFor = -1; return false; }
    float target = (float)heldTarget(p);
    if (p->heldFor != p->dragBlock || ui::reducedMotion()) { p->heldFor = p->dragBlock; p->heldPos = target; return true; }
    p->heldPos += (target - p->heldPos) * (1.f - std::exp(-dt * 40.f));
    return true;
}
static void updatePanelLayout(Panel* p) {
    p->layout = layoutFor(p);
    p->taskRects = p->layout.tasks;
    trackBlockMotion(p);
    // Alpha-only margins still receive mouse input across processes. A native region excludes those pixels.
    p->inputShape.apply(p->w,p->layout.bar,panelInputRadius(p,p->layout.bar));
}
// ---- Edit mode: the parts of the bar (panel::Block) are dragged into the order the user wants ----
static void repaintAll() {
    for (auto q : panels) {
        updatePanelLayout(q);
        InvalidateRect(q->w, nullptr, FALSE);
    }
    if (editing) editorSync();
}
static bool saveResult(bool ok) {
    saveFailedUntil = ok ? 0 : GetTickCount64()+5000;
    if (!ok) startupLog(host,L"panel: could not save appearance settings; keeping the visible draft");
    for (auto p:panels) {
        if (ok) p->saveNotice.hideNow();
        else {
            RECT anchor; GetWindowRect(p->w,&anchor);
            ui::Style style; style.init(host.config,p->dpi); style.fg=style.danger;
            auto side=panel::isVertical(edge) ? (edge==panel::Edge::Left?ui::TipSide::Right:ui::TipSide::Left)
                                             : (edge==panel::Edge::Bottom?ui::TipSide::Above:ui::TipSide::Below);
            p->saveNotice.notice(device,style,tr::pick(L"Could not save",L"Не удалось сохранить"),anchor,side,5000);
        }
        InvalidateRect(p->w,nullptr,FALSE);
    }
    return ok;
}
[[maybe_unused]] static bool saveOrder() {
    auto text = panel::formatOrder(blockOrder);
    bool plain = blockOrder == panel::defaultOrder();
    return saveResult(writeConfigValue(host.config, L"appearance", L"panelOrder", plain ? nullptr : text.c_str()));
}
#define NOTNOW_PANEL_DRAFT 1
struct EditSnapshot {
    struct Tasks { HWND panel; std::vector<HWND> order, tasks; bool custom; };
    std::vector<panel::Block> order;
    int height=42;
    unsigned hidden=0; // the shape of the bar is part of the draft too: hidden parts, length, place, corners
    bool lengthContent=false;
    int lengthPercent=100, align=1, radius=8, edgeValue=0; // edgeValue: panel::Edge
    std::vector<Tasks> tasks;
};
static EditSnapshot editOriginal;
static std::vector<EditSnapshot> editUndo;
static HWND editPreviousFocus=nullptr;
static int editSelected=0;
static bool releasingEditCapture=false;
static EditSnapshot snapshotEdit() {
    EditSnapshot s; s.order=blockOrder; s.height=panelHeight;
    s.hidden=partsHidden; s.lengthContent=lengthContent; s.lengthPercent=lengthPercent; s.align=panelAlign; s.radius=panelRadius; s.edgeValue=(int)edge;
    for(auto p:panels) s.tasks.push_back({p->w,p->order,p->tasks,p->customOrder});
    return s;
}
static bool closingEdit=false; // restoreEdit runs on the way out of edit mode: the card is closing, not following
static void restoreEdit(const EditSnapshot& s) {
    bool moved=(int)edge!=s.edgeValue;
    bool resized=panelHeight!=s.height || moved;
    if(moved) edge=(panel::Edge)s.edgeValue;
    blockOrder=s.order; panelHeight=s.height;
    partsHidden=s.hidden; lengthContent=s.lengthContent; lengthPercent=s.lengthPercent; panelAlign=s.align; panelRadius=s.radius;
    for(auto p:panels) {
        auto found=std::find_if(s.tasks.begin(),s.tasks.end(),[&](const auto& t){return t.panel==p->w;});
        if(found!=s.tasks.end()) {
            // Keep newly opened windows, drop destroyed ones; never resurrect stale HWNDs.
            auto live=p->tasks; p->tasks.clear();
            for(auto w:found->tasks) if(IsWindow(w) && std::find(live.begin(),live.end(),w)!=live.end()) p->tasks.push_back(w);
            for(auto w:live) if(IsWindow(w) && std::find(p->tasks.begin(),p->tasks.end(),w)==p->tasks.end()) p->tasks.push_back(w);
            p->customOrder=found->custom; p->order=found->order;
        }
        if(resized) place(p);
    }
    repaintAll();
    if(moved && editing && !closingEdit) editorShow(); // the card follows the bar to its new side
}
static void rememberEdit() {
    if(!editing)return;
    if(editUndo.size()==20) editUndo.erase(editUndo.begin());
    editUndo.push_back(snapshotEdit());
}
static void rememberGesture(Panel* p) { if(editing && !p->editGestureRecorded) { rememberEdit(); p->editGestureRecorded=true; } }
static void undoEdit() {
    if(!editing || editUndo.empty())return;
    auto s=std::move(editUndo.back()); editUndo.pop_back(); restoreEdit(s);
}
static void releasePanelCapture(HWND w) {
    releasingEditCapture=true;
    if(GetCapture()==w)ReleaseCapture();
    releasingEditCapture=false;
}
static void setEditing(bool on) {
    if (editing == on) return;
    if (on) {
        editOriginal=snapshotEdit(); editUndo.clear(); editSelected=0; editPreviousFocus=GetForegroundWindow();
        trayKept = 0;
        trayKeptOn = nullptr;
        for (auto p : panels)
            if (int length = liveTrayLength(p)) {
                trayKept = length;
                trayKeptOn = p->monitor;
            }
    } else { closingEdit=true; restoreEdit(editOriginal); closingEdit=false; }
    editing = on;
    for (auto p : panels) {
        p->dragBlock = -1;
        p->donePressed = p->dragging = p->blockMoved = p->editGestureRecorded = false;
        p->overflowPressed=0;
        p->dragWindow=nullptr;
        releasePanelCapture(p->w);
        auto style=GetWindowLongPtrW(p->w,GWL_EXSTYLE);
        if(on) {
            SetPropW(p->w,L"NotNow.EditPreviousNoActivate",(HANDLE)(ULONG_PTR)((style&WS_EX_NOACTIVATE)?2:1));
            SetWindowLongPtrW(p->w,GWL_EXSTYLE,style&~WS_EX_NOACTIVATE);
        } else {
            auto previous=(ULONG_PTR)RemovePropW(p->w,L"NotNow.EditPreviousNoActivate");
            if(previous==2) SetWindowLongPtrW(p->w,GWL_EXSTYLE,style|WS_EX_NOACTIVATE);
        }
        if (on)
            SetPropW(p->w, L"NotNow.PanelEditing", (HANDLE)1); // the tray window hides itself meanwhile (tray.cpp)
        else
            RemovePropW(p->w, L"NotNow.PanelEditing");
    }
    repaintAll();
    if (on) editorShow(); else editorCard.hide();
    PostMessageW(host.window, EV_REFRESH, 0, 0);
    if(on && !panels.empty()) { SetForegroundWindow(panels.front()->w); SetFocus(panels.front()->w); }
    if(!on) {
        HWND foreground=GetForegroundWindow();
        bool ours=std::any_of(panels.begin(),panels.end(),[&](auto p){return p->w==foreground;});
        if(ours && IsWindow(editPreviousFocus)) SetForegroundWindow(editPreviousFocus);
        editPreviousFocus=nullptr; editUndo.clear();
    }
}
static bool finishEditing() {
    if(!editing)return false;
    ConfigTransaction tx(host.config);
    auto text=panel::formatOrder(blockOrder);
    // The shape keys are written only when the draft changed them, so an untouched INI stays as it was.
    bool lengthChanged=lengthContent!=editOriginal.lengthContent || lengthPercent!=editOriginal.lengthPercent;
    bool ok=tx.begin() && (blockOrder==panel::defaultOrder() ? tx.remove(L"appearance",L"panelOrder") : tx.write(L"appearance",L"panelOrder",text)) &&
            tx.write(L"appearance",L"panelHeight",std::to_wstring(panelHeight)) &&
            (partsHidden==editOriginal.hidden || (partsHidden ? tx.write(L"appearance",L"panelHidden",panel::formatMask(partsHidden)) : tx.remove(L"appearance",L"panelHidden"))) &&
            (!lengthChanged || (tx.write(L"appearance",L"panelLength",lengthContent ? L"content" : lengthPercent<100 ? L"percent" : L"full") &&
                                (lengthContent || lengthPercent>=100 || tx.write(L"appearance",L"panelLengthPercent",std::to_wstring(lengthPercent))))) &&
            (panelAlign==editOriginal.align || tx.write(L"appearance",L"panelAlign",panelAlign==0 ? L"start" : panelAlign==2 ? L"end" : L"center")) &&
            (panelRadius==editOriginal.radius || tx.write(L"appearance",L"panelRadius",std::to_wstring(panelRadius))) &&
            ((int)edge==editOriginal.edgeValue || tx.write(L"appearance",L"panelPosition",edge==panel::Edge::Bottom ? L"bottom" : edge==panel::Edge::Left ? L"left" : edge==panel::Edge::Right ? L"right" : L"top")) && tx.commit();
    if(!saveResult(ok))return false;
    editOriginal=snapshotEdit(); // End through the same cleanup, accepting this draft instead of restoring the old one.
    setEditing(false); command(host,ReloadConfig); return true;
}
static void resetDraftOrder() {
    if(blockOrder==panel::defaultOrder() && partsHidden==0)return;
    rememberEdit(); blockOrder=panel::defaultOrder(); partsHidden=0; repaintAll();
}
static void changeDraftHidden(int part) {
    unsigned next=partsHidden^(1u<<part);
    if(panel::parseMask(panel::formatMask(next))!=next)return; // the last part on the bar cannot be hidden
    rememberEdit(); partsHidden=next; repaintAll();
}
static void changeDraftLength(bool content,int percent) {
    if(lengthContent==content && lengthPercent==percent)return;
    rememberEdit(); lengthContent=content; lengthPercent=percent; repaintAll();
}
static void changeDraftAlign(int align) { if(panelAlign==align)return; rememberEdit(); panelAlign=align; repaintAll(); }
static void changeDraftRadius(int radius) { if(panelRadius==radius)return; rememberEdit(); panelRadius=radius; repaintAll(); }
// Another side of the screen: the bar moves there at once (the work area follows, like the thickness slider); Cancel and Undo bring it back.
static void changeDraftEdge(int side) {
    auto next=(panel::Edge)std::clamp(side,0,3);
    if(next==edge)return;
    rememberEdit(); edge=next; // the kept tray length stays: the bar keeps room for the tray, so it is as long now as it will be after Done
    for(auto p:panels)place(p);
    repaintAll();
    editorShow();
}
static void changeDraftHeight(int delta) {
    int next=std::clamp(panelHeight+delta,28,90);
    if(next==panelHeight)return;
    rememberEdit(); panelHeight=next; for(auto p:panels)place(p); repaintAll();
}
// ---- the card with the sliders (ui_panel_editor.hpp): it only passes numbers, the draft lives here ----
static ui::PanelEditorCard::Values editorValues() {
    ui::PanelEditorCard::Values v;
    v.height = panelHeight;
    v.content = lengthContent;
    v.percent = lengthPercent;
    v.align = panelAlign;
    v.edge = (int)edge;
    v.radius = panelRadius;
    v.hidden = partsHidden;
    v.canUndo = !editUndo.empty();
    for (int i = 0; i < ui::PanelEditorCard::PartCount && i < panel::BlockCount; ++i) v.parts[i] = partName((panel::Block)i);
    return v;
}
static void editorSync() { editorCard.update(editorValues()); }
static void editorShow() {
    if (panels.empty()) return;
    auto p = panels.front();
    RECT window{};
    GetWindowRect(p->w, &window);
    if (p->layout.bar.right == 0) p->layout = layoutFor(p);
    RECT bar{window.left + p->layout.bar.left, window.top + p->layout.bar.top, window.left + p->layout.bar.right, window.top + p->layout.bar.bottom};
    ui::Style style;
    style.init(host.config, p->dpi);
    auto side = panel::isVertical(edge) ? (edge == panel::Edge::Left ? ui::TipSide::Right : ui::TipSide::Left)
                                        : (edge == panel::Edge::Bottom ? ui::TipSide::Above : ui::TipSide::Below);
    ui::PanelEditorCard::Actions actions;
    actions.height = [](int value, bool first) {
        if (first) rememberEdit();
        if (value == panelHeight) return;
        panelHeight = value;
        for (auto q : panels) place(q);
        repaintAll();
    };
    actions.length = [](bool content, int percent, bool first) {
        if (first) rememberEdit();
        lengthContent = content;
        lengthPercent = percent;
        repaintAll();
    };
    actions.align = [](int value) { changeDraftAlign(value); };
    actions.edge = [](int value) { changeDraftEdge(value); };
    actions.radius = [](int value, bool first) {
        if (first) rememberEdit();
        panelRadius = value;
        repaintAll();
    };
    actions.togglePart = [](int part) { changeDraftHidden(part); };
    actions.undo = [] { undoEdit(); };
    actions.reset = [] { resetDraftOrder(); };
    actions.cancel = [] { setEditing(false); };
    actions.done = [] { finishEditing(); };
    editorCard.show(device, style, editorValues(), bar, side, actions);
}
static void cancelForDisplayChange() { if(editing)setEditing(false); }
static bool editKey(HWND,WPARAM key,bool ctrl,bool shift) {
    if(!editing)return false;
    if(key==VK_ESCAPE) {setEditing(false);return true;}
    if(key==VK_RETURN) {finishEditing();return true;}
    if(ctrl && key=='Z') {undoEdit();return true;}
    if(key==VK_TAB) {editSelected=(editSelected+(shift?panel::BlockCount-1:1))%panel::BlockCount;repaintAll();return true;}
    bool vertical=panel::isVertical(edge);
    int step=key==(vertical?VK_UP:VK_LEFT)?-1:key==(vertical?VK_DOWN:VK_RIGHT)?1:0;
    if(step) {
        auto from=std::find(blockOrder.begin(),blockOrder.end(),(panel::Block)editSelected);
        int index=(int)(from-blockOrder.begin()),next=index+step;
        if(from!=blockOrder.end() && next>=0 && next<(int)blockOrder.size()) { rememberEdit(); std::swap(blockOrder[index],blockOrder[next]); repaintAll(); }
        return true;
    }
    return false;
}
// The tray window sits where this panel's layout puts it (screen position in the property; tray.cpp reads it).
static void publishTray(Panel* p) {
    // The tray part is hidden: the tray window is not shown at all (tray.cpp reads this property).
    bool trayOff = !editing && (partsHidden & (1u << (int)panel::Block::Tray));
    if ((GetPropW(p->w, L"NotNow.TrayOff") != nullptr) != trayOff) {
        if (trayOff)
            SetPropW(p->w, L"NotNow.TrayOff", (HANDLE)1);
        else
            RemovePropW(p->w, L"NotNow.TrayOff");
        PostMessageW(host.window, EV_REFRESH, 0, 0);
    }
    bool overflow = std::find(p->layout.overflow.begin(), p->layout.overflow.end(), panel::Block::Tray) != p->layout.overflow.end();
    bool wasOverflow = GetPropW(p->w, L"NotNow.TrayOverflow") != nullptr;
    if (overflow) SetPropW(p->w, L"NotNow.TrayOverflow", (HANDLE)1);
    else RemovePropW(p->w, L"NotNow.TrayOverflow");
    if (overflow != wasOverflow) PostMessageW(host.window, EV_REFRESH, 0, 0);
    HANDLE now = nullptr;
    const RECT& t = p->layout.tray;
    if (!editing && t.right > t.left && t.bottom > t.top)
        now = (HANDLE)(((ULONG_PTR)(UINT)(p->bandRect.top + t.top) << 32) | (ULONG_PTR)(UINT)(p->bandRect.left + t.left));
    if (GetPropW(p->w, L"NotNow.TrayAt") == now) return;
    if (now)
        SetPropW(p->w, L"NotNow.TrayAt", now);
    else
        RemovePropW(p->w, L"NotNow.TrayAt");
    PostMessageW(host.window, EV_REFRESH, 0, 0);
}
// The held part follows the pointer: it goes where the pointer is among the other parts. Decided on the bar laid out
// without it, so the answer depends on the pointer alone (a wide task area would otherwise throw it back and forth).
static void dragBlockTo(Panel* p, POINT pt) {
    auto held = (panel::Block)p->dragBlock;
    std::vector<panel::Block> rest;
    for (auto b : blockOrder)
        if (b != held) rest.push_back(b);
    auto probe = layoutFor(p, &rest);
    bool vertical = panel::isVertical(edge);
    long at = vertical ? pt.y : pt.x;
    size_t where = 0;
    for (size_t i = 0; i < rest.size(); ++i) {
        const RECT& r = probe.block[(int)rest[i]];
        if (r.right <= r.left || r.bottom <= r.top) continue; // not shown (no tray)
        long centre = vertical ? (r.top + r.bottom) / 2 : (r.left + r.right) / 2;
        if (centre < at) where = i + 1;
    }
    auto next = rest;
    next.insert(next.begin() + where, held);
    if (next == blockOrder) return;
    rememberGesture(p);
    blockOrder = next;
    p->blockMoved = true;
    repaintAll();
}
static std::wstring clockTime(const SYSTEMTIME& now) {
    wchar_t text[16];
    swprintf(text, 16, L"%02d:%02d", now.wHour, now.wMinute);
    return text;
}
static std::wstring clockDate(const SYSTEMTIME& now) {
    wchar_t text[64]{};
    if (!GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &now, L"ddd d MMM", text, 64, nullptr))
        swprintf(text, 64, L"%02d.%02d", now.wDay, now.wMonth);
    return text;
}
static std::wstring clockDateShort(const SYSTEMTIME& now) {
    wchar_t text[16];
    swprintf(text, 16, L"%02d.%02d", now.wDay, now.wMonth);
    return text;
}
// Direct2D frame: rounded floating bar, antialiased text, transparent margins.
static bool drawDirect(Panel* p, const panel::Layout& l) {
    if (!p->direct) return false;
    if (!p->surface.ok() && !p->surface.attach(device, p->w)) return false;
    auto dc = p->surface.begin();
    if (dc && !p->iconOwner.is(dc)) { // bitmaps belong to the device context that made them
        for (auto& entry : p->icons) {
            render::release(entry.second.bitmap);
            render::release(entry.second.overlayBitmap);
        }
        p->iconOwner.take(dc);
    }
    if (!dc) return false;
    auto& t = p->theme;
    auto write = device.write;
    float s = p->dpi / 96.f;
    auto face = fontFace.c_str();
    bool vertical = panel::isVertical(edge);
    auto bar = render::rect(l.bar);
    auto shownPart = [&](panel::Block b) { // a part that is hidden has no room on the bar (edit mode keeps it, dimmed)
        const RECT& r = l.block[(int)b];
        return r.right > r.left && r.bottom > r.top;
    };
    // Edit mode: a part that changed place glides there, the held one follows the pointer (a little raised).
    auto shiftOf = [&](panel::Block b) {
        bool held = editing && p->dragBlock == (int)b && p->dragging;
        float along = !editing ? 0.f : held ? heldDelta(p) : p->blockShift[(int)b], lift = held ? -2.5f * s : 0.f;
        return vertical ? D2D1::Matrix3x2F::Translation(lift, along) : D2D1::Matrix3x2F::Translation(along, lift);
    };
    float radius = std::min((float)panelRadius * s, (vertical ? l.bar.right - l.bar.left : l.bar.bottom - l.bar.top) / 2.f);
    // The tray is a transparent Direct2D layer over the bar, so the bar can stay translucent.
    if (glassOn) {
        // Blur lives in a companion window under the bar; this window only adds tint, sheen and the lit rim.
        RECT window{};
        GetWindowRect(p->w, &window);
        RECT shape{window.left + (LONG)l.bar.left, window.top + (LONG)l.bar.top, window.left + (LONG)l.bar.right, window.top + (LONG)l.bar.bottom};
        // Windows rounds the blur window by a fixed 8 px (square, 4 px or 8 px: the closest to the corners the user chose); a rounder
        // bar pulls the blur in so its corners stay inside the card instead of showing beyond it.
        p->backdrop.corner = radius < 2.f * s ? 1 : radius < 6.f * s ? 3 : 2;
        int pull = p->backdrop.corner == 2 ? (int)std::ceil(std::max(0.f, .2929f * radius - 2.343f * s)) : 0;
        InflateRect(&shape, -pull, -pull);
        p->backdrop.place(p->w, shape, t.bg);
        p->backdropInputShape.apply(p->backdrop.window,RECT{0,0,shape.right-shape.left,shape.bottom-shape.top},std::max(0,panelInputRadius(p,l.bar)-pull));
        glass::decorate(dc, bar, radius, t.bg, s, .18f * panelOpacity / 88.f);
    } else {
        p->backdrop.hide();
        render::fillRound(dc, bar, radius, render::color(t.bg, panelOpacity / 100.f));
        render::strokeRound(dc, D2D1::RectF(bar.left + .5f, bar.top + .5f, bar.right - .5f, bar.bottom - .5f), radius,
                            render::color(t.fg, .08f), 1.f);
    }
    // Logo: a diamond outline with a filled core, then the wordmark.
    if (shownPart(panel::Block::Logo)) {
    ID2D1SolidColorBrush* accent = nullptr;
    dc->CreateSolidColorBrush(render::color(safemode::active() ? t.warning : t.accent), &accent);
    if (accent && l.logo.right>l.logo.left) {
        float cx = vertical ? (l.logo.left + l.logo.right) / 2.f : l.logo.left + 16 * s, cy = (l.logo.top + l.logo.bottom) / 2.f;
        dc->SetTransform(D2D1::Matrix3x2F::Rotation(45.f, D2D1::Point2F(cx, cy)) * shiftOf(panel::Block::Logo));
        float outer = 4.6f * s, inner = 2.1f * s;
        dc->DrawRectangle(D2D1::RectF(cx - outer, cy - outer, cx + outer, cy + outer), accent, 1.6f * s);
        dc->FillRectangle(D2D1::RectF(cx - inner, cy - inner, cx + inner, cy + inner), accent);
        dc->SetTransform(shiftOf(panel::Block::Logo));
    }
    render::release(accent);
    dc->SetTransform(shiftOf(panel::Block::Logo));
    if (!vertical && l.logo.right-l.logo.left>panel::scale(30,p->dpi)) {
        RECT word = l.logo;
        word.left += (LONG)(30 * s);
        if (safemode::active()) { // safe mode is always visible: an amber label in place of the wordmark (click: leave safe mode)
            RECT pill = l.logo;
            InflateRect(&pill, -(LONG)(2 * s), -(LONG)(6 * s));
            pill.left += (LONG)(26 * s);
            render::fillRound(dc, render::rect(pill), ui::radius::Base * s, render::color(t.warning, .22f));
            render::text(dc, write, L"SAFE MODE", pill, face, ui::font::scaled(10.f) * s, DWRITE_FONT_WEIGHT_BOLD, render::color(t.warning), DWRITE_TEXT_ALIGNMENT_CENTER);
        } else
            render::text(dc, write, L"NOTNOW", word, face, ui::font::Paragraph * s, DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(t.accent));
    }
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
    }
    dc->SetTransform(shiftOf(panel::Block::Spaces));
    for (size_t i = 0; i < l.spaces.size(); ++i) {
        float held = p->press.of(PressSpace + (int)i);
        auto cell = ui::pressedBox(render::rect(l.spaces[i]), held, s);
        bool active = (int)i == current;
        float hot = p->hoverAmounts[PressSpace + (int)i];
        if (hot > 0) render::fillRound(dc, cell, ui::radius::Button * s, render::color(t.fg, ui::alpha::Hover * hot));
        if (active) {
            render::fillRound(dc, cell, ui::radius::Button * s, render::color(t.accent, .18f));
            float cx = (cell.left + cell.right) / 2;
            render::fillRound(dc, D2D1::RectF(cx - 3 * s, cell.bottom - 5 * s, cx + 3 * s, cell.bottom - 3 * s), 1 * s,
                              render::color(t.accent));
        } else if (occupiedSpaces & ((WPARAM)1 << i)) {
            float cx = (cell.left + cell.right) / 2;
            render::fillRound(dc, D2D1::RectF(cx - 2 * s, cell.bottom - 6 * s, cx + 2 * s, cell.bottom - 2 * s), 2 * s,
                              render::color(t.fg, .55f));
        }
        if (held > .001f) render::fillRound(dc, cell, ui::radius::Button * s, render::color(RGB(0, 0, 0), motion::pressDark(held)));
        render::text(dc, write, std::to_wstring(i + 1), l.spaces[i], face, ui::font::Paragraph * s,
                     active ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                     active ? render::color(t.accent) : render::color(t.fg, .7f), DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    dc->SetTransform(shiftOf(panel::Block::Tasks));
    for (size_t i = 0; i < l.tasks.size() && i < p->tasks.size(); ++i) {
        bool focused = buttonFocused(p, p->tasks[i]);
        {
            // A window is its icon: a square tile centred in the row, tinted while it has focus.
            RECT row = l.tasks[i];
            int side = std::min<int>(row.bottom-row.top, l.spaces.empty() ? row.right-row.left : l.spaces[0].right-l.spaces[0].left);
            int cx = (row.left + row.right) / 2, cy = (row.top + row.bottom) / 2;
            RECT tile{cx - side / 2, cy - side / 2, cx - side / 2 + side, cy - side / 2 + side};
            float held = p->press.of(PressTask + (int)i);
            auto pressed = ui::pressedBox(render::rect(tile), held, s);
            float hot = p->hoverAmounts[PressTask + (int)i];
            if (hot > 0) render::fillRound(dc, pressed, ui::radius::Button * s, render::color(t.fg, ui::alpha::Hover * hot));
            if (focused) {
                // Focus is the tinted tile alone: the accent dot under an element means "current desktop".
                render::fillRound(dc, pressed, ui::radius::Button * s, render::color(t.accent, .16f));
            }
            if (p->dragging && p->tasks[i] == p->dragWindow) // the icon being carried
                render::fillRound(dc, pressed, ui::radius::Button * s, render::color(t.fg, .14f));
            if (held > .001f) render::fillRound(dc, pressed, ui::radius::Button * s, render::color(RGB(0, 0, 0), motion::pressDark(held)));
            int size = std::max(16, side * 2 / 3); // 20 dp in the default 30 dp tile; grows with a thicker panel
            auto found = p->icons.find(p->tasks[i]);
            ID2D1Bitmap* bitmap = nullptr;
            if (found != p->icons.end()) {
                auto& entry = found->second;
                if (!entry.bitmap || entry.size != size) {
                    render::release(entry.bitmap);
                    entry.bitmap = render::iconBitmap(dc, entry.icon, size, render::rgbOf(p->theme.bg), render::rgbOf(p->theme.fg));
                    entry.size = entry.bitmap ? size : 0;
                }
                bitmap = entry.bitmap;
            }
            if (bitmap) {
                float half = size / 2.f * (1 - ui::press::Scale * held);
                bool elsewhere = GetPropW(p->tasks[i], L"NotNow.Hidden") && !IsWindowVisible(p->tasks[i]); // another workspace
                dc->DrawBitmap(bitmap, D2D1::RectF(cx - half, cy - half, cx + half, cy + half), isPinProxy(p->tasks[i]) || elsewhere ? .5f : focused ? 1.f : .8f,
                               D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            } else {
                auto name = title(p->tasks[i]);
                render::text(dc, write, name.empty() ? L"?" : name.substr(0, 1), tile, face, ui::font::Title * s, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                             focused ? render::color(t.fg) : render::color(t.fg, .65f), DWRITE_TEXT_ALIGNMENT_CENTER);
            }
            if (auto count = windowsOf(p, p->tasks[i]).size(); count > 1) { // several windows share this button: how many
                float bw = 13 * s, bh = 12 * s, bx = (float)tile.left + 2 * s, by = (float)tile.top + 2 * s;
                render::fillRound(dc, D2D1::RectF(bx, by, bx + bw, by + bh), bh / 2, render::color(t.accent, .9f));
                RECT cell{(LONG)bx, (LONG)by, (LONG)(bx + bw), (LONG)(by + bh)};
                render::text(dc, write, std::to_wstring(std::min<size_t>(count, 9)), cell, face, 9.f * s, DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(skin::onAccent(t.accent)), DWRITE_TEXT_ALIGNMENT_CENTER);
            }
            if (GetPropW(p->tasks[i], L"NotNow.Pinned")) { // a pinned window: small accent dot on the corner of its tile
                float r = 2.6f * s, px = tile.right - 4 * s, py = tile.top + 4 * s;
                render::fillRound(dc, D2D1::RectF(px - r, py - r, px + r, py + r), r, render::color(t.accent));
            }
            if (auto state = groupEntry(p, p->tasks[i])) {
                if (state->attention && !focused) {
                    render::strokeRound(dc, render::rect(tile), ui::radius::Button * s, render::color(t.warning, .9f), 1.5f * s);
                    float r = 3.f * s, px = tile.left + 5.f * s, py = tile.bottom - 5.f * s;
                    render::fillRound(dc, D2D1::RectF(px-r,py-r,px+r,py+r),r,render::color(t.warning));
                }
                if (state->progress) { // the application's own progress, a thin bar along the bottom of the tile
                    float inset = 5 * s, bar = std::max(2.f, 3 * s), y = tile.bottom - 3 * s - bar;
                    D2D1_RECT_F track{(float)tile.left + inset, y, (float)tile.right - inset, y + bar};
                    render::fillRound(dc, track, bar / 2, render::color(t.fg, .22f));
                    auto tone = state->progress == tasknotify::Error ? t.danger : state->progress == tasknotify::Paused ? t.warning : t.accent;
                    float width = track.right - track.left, from = track.left, to = track.left;
                    if (state->progress == tasknotify::Indeterminate) { // a short piece sliding to and fro
                        double phase = fmod(vsync::nowMs() / 1100.0, 1.0);
                        float centre = (float)(.5 - .5 * cos(phase * 6.2831853)), piece = width * .35f;
                        from = track.left + (width - piece) * centre; to = from + piece;
                    } else to = track.left + width * state->value;
                    if (to > from) render::fillRound(dc, D2D1::RectF(from, track.top, to, track.bottom), bar / 2, render::color(tone));
                }
                if (state->overlay) {
                    auto& entry = p->icons[p->tasks[i]];
                    int badge = std::max(10, (int)(12 * s));
                    if (!entry.overlayBitmap || entry.overlayRevision != state->revision || entry.overlaySize != badge) {
                        render::release(entry.overlayBitmap);
                        entry.overlayBitmap = render::iconBitmap(dc, state->overlay, badge, render::rgbOf(t.bg), render::rgbOf(t.warning));
                        entry.overlayRevision = state->revision; entry.overlaySize = badge;
                    }
                    if (entry.overlayBitmap) dc->DrawBitmap(entry.overlayBitmap, D2D1::RectF(tile.right-badge,tile.bottom-badge,(float)tile.right,(float)tile.bottom),1.f,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                }
            }
            continue;
        }
    }
    dc->SetTransform(shiftOf(panel::Block::Mode));
    if (windowModule && shownPart(panel::Block::Mode) && l.mode.right>l.mode.left) {
        // Tiling state as a glyph (no word to translate or to squeeze into a vertical panel): three tiles while the
        // layout manages windows, two overlapping free windows while it is paused. The tooltip names it.
        float modeHeld = p->press.of(PressMode);
        auto modeBox = ui::pressedBox(render::rect(l.mode), modeHeld, s);
        render::fillRound(dc, modeBox, ui::radius::Chip * s, render::color(t.fg, .06f + .06f * p->modeAmount));
        if (modeHeld > .001f) render::fillRound(dc, modeBox, ui::radius::Chip * s, render::color(RGB(0, 0, 0), motion::pressDark(modeHeld)));
        ID2D1SolidColorBrush* ink = nullptr;
        dc->CreateSolidColorBrush(render::color(tiled ? t.accent : t.fg, tiled ? .95f : .7f), &ink);
        if (ink) {
            float cx = (l.mode.left + l.mode.right) / 2.f, cy = (l.mode.top + l.mode.bottom) / 2.f;
            float w = 15 * s, h = 11 * s, g = 1.6f * s, r = 1.6f * s, stroke = 1.3f * s;
            float left = cx - w / 2, top = cy - h / 2;
            if (tiled) {
                float master = w * .55f;
                dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(left, top, left + master - g / 2, top + h), r, r), ink);
                dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(left + master + g / 2, top, left + w, cy - g / 2), r, r), ink);
                dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(left + master + g / 2, cy + g / 2, left + w, top + h), r, r), ink);
            } else {
                dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(left, top, left + w * .7f, top + h * .7f), r, r), ink, stroke);
                dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(left + w * .3f, top + h * .3f, left + w, top + h), r, r), ink);
            }
            render::release(ink);
        }
    }
    dc->SetTransform(shiftOf(panel::Block::Clock));
    if (shownPart(panel::Block::Clock)) {
    SYSTEMTIME now;
    GetLocalTime(&now);
    // The clock is a button: one pill (the same height as the other pills of the bar) holds both lines, centred in it
    // on every edge, so the time and the date line up and the hover highlight has equal padding all round.
    RECT clockPill = l.clock;
    if (vertical)
        InflateRect(&clockPill, -(LONG)(4 * s), -(LONG)(3 * s));
    else {
        long barH = l.bar.bottom - l.bar.top, h = std::min<long>((long)(34 * s), std::max<long>(1, barH - (long)(8 * s)));
        long mid = (l.bar.top + l.bar.bottom) / 2;
        clockPill = {l.clock.left, mid - h / 2, l.clock.right, mid - h / 2 + h};
    }
    float clockHeld = p->press.of(PressClock);
    if (p->clockAmount > .01f || clockHeld > .001f) { // hover / press feedback
        auto edge = ui::pressedBox(render::rect(clockPill), clockHeld, s);
        render::fillRound(dc, edge, ui::radius::Button * s, render::color(t.fg, .10f * p->clockAmount));
        if (clockHeld > .001f) render::fillRound(dc, edge, ui::radius::Button * s, render::color(RGB(0, 0, 0), motion::pressDark(clockHeld)));
        render::strokeRound(dc, D2D1::RectF(edge.left + .5f, edge.top + .5f, edge.right - .5f, edge.bottom - .5f), ui::radius::Button * s,
                            render::color(t.fg, .10f * p->clockAmount), 1.f);
    }
    float clockH = (float)(clockPill.bottom - clockPill.top);
    RECT upper{clockPill.left, clockPill.top, clockPill.right, clockPill.top + (LONG)(clockH * .54f)};
    RECT lower{clockPill.left, clockPill.top + (LONG)(clockH * .46f), clockPill.right, clockPill.bottom};
    render::text(dc, write, clockTime(now), upper, face, ui::font::scaled(vertical ? 12.f : 13.f) * s, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                 render::color(t.fg), DWRITE_TEXT_ALIGNMENT_CENTER);
    render::text(dc, write, vertical ? clockDateShort(now) : clockDate(now), lower, face, ui::font::scaled(vertical ? 10.f : 11.f) * s,
                 DWRITE_FONT_WEIGHT_NORMAL, render::color(t.fg, .6f + .25f * p->clockAmount), DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
    if (editing) {
        // Every part is a frame to grab; the one in the hand is filled. The tray window is hidden, so its frame is labelled.
        for (int i = 0; i < panel::BlockCount; ++i) {
            RECT r = l.block[i];
            if (r.right <= r.left || r.bottom <= r.top) continue;
            auto box = render::rect(r);
            box = D2D1::RectF(box.left + 1 * s, box.top + 1 * s, box.right - 1 * s, box.bottom - 1 * s);
            dc->SetTransform(shiftOf((panel::Block)i));
            bool held = p->dragBlock == i || editSelected==i;
            render::fillRound(dc, box, ui::radius::Button * s, render::color(t.accent, held ? .24f : .07f));
            render::strokeRound(dc, D2D1::RectF(box.left + .5f, box.top + .5f, box.right - .5f, box.bottom - .5f), ui::radius::Button * s,
                                render::color(t.accent, held ? .95f : .45f), 1.f);
            if (i == (int)panel::Block::Tray && !vertical)
                render::text(dc, write, tr::pick(L"Tray", L"Трей"), r, face, ui::font::Paragraph * s, DWRITE_FONT_WEIGHT_NORMAL,
                             render::color(t.accent, .8f), DWRITE_TEXT_ALIGNMENT_CENTER);
            if (partsHidden & (1u << i)) { // not shown outside edit mode: veiled, and named so it can be told from the others
                render::fillRound(dc, box, ui::radius::Button * s, render::color(t.bg, .78f));
                if (!vertical)
                    render::text(dc, write, tr::pick(L"hidden", L"скрыто"), r, face, ui::font::Paragraph * s, DWRITE_FONT_WEIGHT_NORMAL,
                                 render::color(t.fg, .7f), DWRITE_TEXT_ALIGNMENT_CENTER);
            }
        }
    }
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
    if (!p->buttonStyleDpi || p->buttonStyleDpi != p->dpi || GetTickCount64() - p->buttonStyleAt > 1000) {
        p->buttonStyle.init(host.config, p->dpi);
        p->buttonStyleDpi = p->dpi;
        p->buttonStyleAt = GetTickCount64();
    }
    ui::Canvas buttons{dc, write, p->buttonStyle};
    auto button = [&](RECT r, const wchar_t* text, int key, bool primary = false) {
        if (r.right <= r.left) return;
        ui::State state; state.hot = p->hoverAmounts[key]; state.pressed = p->press.of(key);
        ui::button(buttons, render::rect(r), text, primary ? ui::Kind::Primary : ui::Kind::Normal, state);
    };
    button(l.more, vertical ? L"…" : tr::pick(L"More", L"Ещё"), PressMore);
    if (editing) {
        button(l.cancel, vertical ? L"×" : tr::pick(L"Cancel", L"Отмена"), PressCancel);
        button(l.reset, L"↺", PressReset);
        button(l.done, vertical ? tr::pick(L"OK", L"ОК") : tr::pick(L"Done", L"Готово"), PressDone, true);
    }
    p->surface.end();
    return true;
}
// GDI fallback when Direct3D/DirectComposition is unavailable: same layout, square shapes.
static void drawGdi(Panel* p, HDC target, const RECT& r, const panel::Layout& l) {
    auto dc = CreateCompatibleDC(target);
    auto bmp = CreateCompatibleBitmap(target, std::max(1L, r.right), std::max(1L, r.bottom));
    auto old = SelectObject(dc, bmp);
    auto font = SelectObject(dc, p->theme.font);
    FillRect(dc, &r, p->theme.brush);
    bool vertical = panel::isVertical(edge);
    label(dc, l.logo, vertical ? L"S" : L"      NOTNOW", p->theme.accent, vertical ? DT_CENTER | DT_SINGLELINE | DT_VCENTER : DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    for (size_t i = 0; i < l.spaces.size(); ++i)
        label(dc, l.spaces[i], std::to_wstring(i + 1), (int)i == current ? p->theme.accent : p->theme.muted,
              DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    auto foreground = GetForegroundWindow();
    for (size_t i = 0; i < l.tasks.size() && i < p->tasks.size(); ++i) {
        {
            auto found = p->icons.find(p->tasks[i]);
            const RECT& row = l.tasks[i];
            if (p->tasks[i] == foreground) { // focus = a tinted tile behind the icon (no underline: that marks the desktop)
                int cx = (row.left + row.right) / 2, cy = (row.top + row.bottom) / 2, half = std::min<int>(row.bottom - row.top, row.right - row.left) / 2;
                RECT tile{cx - half, cy - half, cx + half, cy + half};
                auto tint = CreateSolidBrush(ui::blend(p->theme.bg, p->theme.accent, 16));
                FillRect(dc, &tile, tint);
                DeleteObject(tint);
            }
            if (found != p->icons.end() && found->second.icon)
                DrawIconEx(dc, (row.left + row.right) / 2 - 10, (row.top + row.bottom) / 2 - 10, found->second.icon, 20, 20, 0,
                           nullptr, DI_NORMAL);
            else
                label(dc, row, title(p->tasks[i]).substr(0, 1), p->tasks[i] == foreground ? p->theme.accent : p->theme.fg,
                      DT_CENTER | DT_SINGLELINE | DT_VCENTER);
            if (GetPropW(p->tasks[i], L"NotNow.Pinned")) {
                RECT dot{row.right - 9, row.top + 4, row.right - 4, row.top + 9};
                auto accent = CreateSolidBrush(p->theme.accent);
                FillRect(dc, &dot, accent);
                DeleteObject(accent);
            }
            if (auto state = groupEntry(p, p->tasks[i])) {
                int badge = std::max(10, MulDiv(12,p->dpi,96));
                if (state->overlay) DrawIconEx(dc,row.right-badge,row.bottom-badge,state->overlay,badge,badge,0,nullptr,DI_NORMAL);
                if (state->attention && p->tasks[i] != foreground) {
                    RECT dot{row.left+2,row.bottom-8,row.left+8,row.bottom-2};
                    auto warning = CreateSolidBrush(p->theme.warning); FillRect(dc,&dot,warning); DeleteObject(warning);
                }
            }
            continue;
        }
    }
    if (windowModule)
        label(dc, l.mode, tiled ? tr::pick(L"TILE", L"ТАЙЛ") : tr::pick(L"FREE", L"СВОБ"), p->theme.muted, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SYSTEMTIME now;
    GetLocalTime(&now);
    if (vertical)
        label(dc, l.clock, clockTime(now) + L"\n" + clockDateShort(now), p->theme.fg, DT_CENTER | DT_VCENTER | DT_WORDBREAK);
    else
        label(dc, l.clock, clockDate(now) + L"  " + clockTime(now), p->theme.fg, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    label(dc, l.more, vertical ? L"…" : tr::pick(L"More", L"Ещё"), p->theme.fg, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    BitBlt(target, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, font);
    SelectObject(dc, old);
    DeleteObject(bmp);
    DeleteDC(dc);
}
// Placement for a menu opened by a click on `w`: beside the panel bar when `w` is a panel, at the pointer otherwise.
static ui::MenuPlacement menuPlacement(HWND w) {
    ui::MenuPlacement where;
    GetCursorPos(&where.at);
    for (auto p : panels)
        if (p->w == w) {
            RECT window{};
            GetWindowRect(w, &window);
            if (p->layout.bar.right == 0) p->layout = layoutFor(p);
            where.avoid = {window.left + p->layout.bar.left, window.top + p->layout.bar.top, window.left + p->layout.bar.right,
                           window.top + p->layout.bar.bottom};
            where.hasAvoid = true;
        }
    return where;
}
static ui::Style menuStyle(HWND w) {
    ui::Style style;
    style.init(host.config, (int)GetDpiForWindow(w));
    return style;
}
// Safe mode: a click on the amber label offers the way out (a restart, so a stray click does nothing by itself).
static void safeMenu(HWND w) {
    ui::MenuItem leave;
    leave.id = RestartNormal;
    leave.label = tr::pick(L"Exit safe mode (restart)", L"Выйти из безопасного режима (перезапуск)");
    leave.description = tr::pick(L"Safe mode runs without keyboard hooks, taskbar changes, tray takeover and tiling",
                                 L"Безопасный режим работает без перехвата клавиатуры, правок панели задач, трея и тайлинга");
    auto c = ui::popup(device, menuStyle(w), w, {leave}, menuPlacement(w));
    if (c) command(host, c);
}
static std::wstring partName(panel::Block b) {
    switch (b) {
        case panel::Block::Logo: return tr::pick(L"Logo", L"Логотип");
        case panel::Block::Spaces: return tr::pick(L"Workspaces", L"Рабочие столы");
        case panel::Block::Tasks: return tr::pick(L"Windows", L"Окна");
        case panel::Block::Mode: return tr::pick(L"Tiling badge", L"Значок тайлинга");
        case panel::Block::Tray: return tr::pick(L"Tray", L"Трей");
        case panel::Block::Clock: return tr::pick(L"Clock", L"Часы");
    }
    return L"";
}
// Right click in edit mode: finish, start over, show or hide the part under the pointer, the shape of the bar (length, place,
// thickness). `part` is the panel::Block under the pointer or -1.
static void editMenu(HWND w, int part) {
    using ui::MenuItem;
    auto item = [](int id, const std::wstring& label) {
        MenuItem entry;
        entry.id = id;
        entry.label = label;
        return entry;
    };
    std::vector<MenuItem> items = {item(7011, tr::pick(L"Done", L"Готово")), item(7015, tr::pick(L"Cancel", L"Отмена")),
                                   item(7016, tr::pick(L"Undo · Ctrl+Z", L"Отменить шаг · Ctrl+Z")), MenuItem::line()};
    if (part >= 0) {
        bool hiddenNow = partsHidden & (1u << part);
        items.push_back(item(7018, (hiddenNow ? tr::pick(L"Show: ", L"Показать: ") : tr::pick(L"Hide: ", L"Скрыть: ")) + partName((panel::Block)part)));
        items.push_back(MenuItem::line());
    }
    MenuItem length = item(0, tr::pick(L"Panel length", L"Длина панели"));
    length.sub = {item(7020, tr::pick(L"The whole edge", L"Весь край экрана")), item(7021, tr::pick(L"Just what is on it", L"По содержимому")),
                  item(7022, tr::pick(L"75% of the edge", L"75% края экрана")), item(7023, tr::pick(L"50% of the edge", L"50% края экрана"))};
    MenuItem place = item(0, tr::pick(L"Where a shorter panel sits", L"Где стоит короткая панель"));
    place.sub = {item(7030, tr::pick(L"At the start", L"В начале")), item(7031, tr::pick(L"In the middle", L"По центру")), item(7032, tr::pick(L"At the end", L"В конце"))};
    MenuItem corners = item(0, tr::pick(L"Corners", L"Скругление"));
    corners.sub = {item(7040, tr::pick(L"Square", L"Прямые")), item(7041, tr::pick(L"Soft", L"Мягкие")), item(7042, tr::pick(L"Round", L"Круглые")),
                   item(7043, tr::pick(L"Capsule", L"Капсула"))};
    items.push_back(length);
    items.push_back(place);
    items.push_back(corners);
    items.push_back(item(7013, tr::pick(L"Bigger panel", L"Панель крупнее")));
    items.push_back(item(7014, tr::pick(L"Smaller panel", L"Панель мельче")));
    items.push_back(MenuItem::line());
    items.push_back(item(7012, tr::pick(L"Default order and all parts shown", L"Порядок по умолчанию, все части видны")));
    auto c = ui::popup(device, menuStyle(w), w, items, menuPlacement(w));
    // Everything below changes the draft only: Done writes it in one transaction, Cancel (or Esc) drops it.
    if (c == 7011) finishEditing();
    if (c == 7015) setEditing(false);
    if (c == 7016) undoEdit();
    if (c == 7012) resetDraftOrder();
    if (c == 7018 && part >= 0) changeDraftHidden(part);
    if (c == 7013 || c == 7014) changeDraftHeight(c == 7013 ? 6 : -6);
    if (c >= 7020 && c <= 7023) changeDraftLength(c == 7021, c == 7022 ? 75 : c == 7023 ? 50 : 100);
    if (c >= 7030 && c <= 7032) changeDraftAlign(c == 7030 ? 0 : c == 7031 ? 1 : 2);
    if (c >= 7040 && c <= 7043) changeDraftRadius(c == 7040 ? 0 : c == 7041 ? 8 : c == 7042 ? 20 : 100);
}
// Explorer is the program Windows starts at sign-in (HKLM Winlogon Shell; absent counts as Explorer).
static bool explorerSignsIn() {
    wchar_t value[MAX_PATH]{};
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon", L"Shell", RRF_RT_REG_SZ,
                     nullptr, value, &size) != ERROR_SUCCESS)
        return true;
    std::wstring shell = value;
    auto name = shell.substr(shell.find_last_of(L"\\/") == std::wstring::npos ? 0 : shell.find_last_of(L"\\/") + 1);
    return !_wcsicmp(name.c_str(), L"explorer.exe") || !_wcsicmp(name.c_str(), L"explorer");
}
static void menu(HWND w) {
    HWND beforeMenu=GetForegroundWindow();
    using ui::MenuItem;
    auto item = [](int id, tr::Id label, glyphs::Kind glyph = glyphs::Kind::None) {
        MenuItem entry;
        entry.id = id;
        entry.label = tr::get(label);
        entry.glyph = glyph;
        return entry;
    };
    MenuItem layout = item(0, tr::MenuLayout);
    layout.sub = {item(LayoutMaster, tr::MenuLayoutMaster), item(LayoutGrid, tr::MenuLayoutGrid),
                  item(LayoutColumns, tr::MenuLayoutColumns), item(LayoutMonocle, tr::MenuLayoutMonocle),
                  item(LayoutSmart, tr::MenuLayoutSmart), item(LayoutRibbon, tr::RibbonLayout),item(LayoutGroups,tr::GroupsLayout)};
    layout.sub[5].description = tr::get(tr::RibbonHint);
    layout.sub[6].description = tr::get(tr::GroupsHint);
    { // the layout in force carries a tick
        static const wchar_t* names[] = {L"master", L"grid", L"columns", L"monocle", L"smart", L"ribbon", L"groups"};
        auto current = ini(host.config, L"windows", L"layout", L"master");
        for (size_t i = 0; i < layout.sub.size() && i < 7; ++i)
            if (!_wcsicmp(current.c_str(), names[i])) layout.sub[i].detail = L"✓";
    }
    MenuItem quit = item(Quit, tr::MenuQuit);
    quit.danger = true;
    if (host.shell && !explorerSignsIn()) { // Quit left no desktop: Explorer is a desktop only as the sign-in shell (01.11.2026)
        quit = MenuItem{};
        quit.id = RestartNormal;
        quit.label = tr::pick(L"Restart NotNow", L"Перезапустить NotNow");
    }
    MenuItem launch = item(Launch, tr::MenuLaunch);
    launch.detail = hotkeyText(host.config, L"launcher", L"Mod+Space", host.shell);
    std::vector<MenuItem> items = {launch,
                                   item(ToggleTile, tiled ? tr::MenuTilingPause : tr::MenuTilingEnable),
                                   layout,
                                   MenuItem::line(),
                                   item(RestoreExplorer, tr::MenuRestoreExplorer),
                                   quit};
    if (ini(host.config, L"windows", L"layout") == L"smart" || ini(host.config,L"windows",L"layout")==L"groups")
        items.insert(items.begin() + 3, item(UndoTiling, tr::SmartUndo));
    if (ini(host.config,L"windows",L"layout")==L"groups")items.insert(items.begin()+3,item(6001,tr::GroupJoinWith));
    if (ini(host.config, L"windows", L"layout") == L"ribbon") {
        items.insert(items.begin() + 3, item(FocusPrevious, tr::RibbonPrevious));
        items.insert(items.begin() + 4, item(FocusNext, tr::RibbonNext));
        items.insert(items.begin() + 5, item(UndoTiling, tr::RibbonUndo));
    }
    if (tilememory::enabled(host.config)) {
        auto saved = item(SaveTilingLayout, tr::LayoutSave);
        saved.description = tr::get(tr::LayoutMemoryHint); // a second line: as a right-hand detail the long hint was cut off
        items.insert(items.begin() + 4, std::move(saved));
        items.insert(items.begin() + 5, item(RestoreTilingLayout, tr::LayoutRestore));
    }
    {   // The new flyouts are one click away from the panel menu too (their hotkeys are Mod+A and Mod+N).
        MenuItem center, clipboard;
        center.id = 7002;
        center.label = tr::pick(L"Notifications and calendar", L"Уведомления и календарь");
        center.detail = hotkeyText(host.config, L"center", L"Mod+N", host.shell);
        clipboard.id = 7003;
        clipboard.label = tr::pick(L"Clipboard", L"Буфер обмена");
        clipboard.detail = hotkeyText(host.config, L"clipboard", L"Mod+V", host.shell);
        MenuItem settings = item(ShowSettings, tr::MenuSettings);
        settings.detail = hotkeyText(host.config, L"settings", L"Mod+S", host.shell);
        MenuItem learning;
        learning.id = ShowOnboarding;
        learning.label = tr::pick(L"Show the guide", L"Показать обучение");
        if (GetPrivateProfileIntW(L"onboarding", L"enabled", 0, host.config) != 0) // hidden unless the guide is switched on
            items.insert(items.end() - 3, std::move(learning));
        items.insert(items.end() - 3, std::move(center)); // before the separator and the two exits
        items.insert(items.end() - 3, std::move(clipboard));
        items.insert(items.end() - 3, std::move(settings));
        auto panel = (Panel*)GetWindowLongPtrW(w, GWLP_USERDATA);
        if (panel && panel->direct && device.ready()) {
            MenuItem editPanel;
            editPanel.id = 7010;
            editPanel.label = tr::pick(L"Edit panel", L"Редактировать панель");
            editPanel.description = tr::pick(L"Drag its parts into the order you like", L"Перетащите части панели в нужном порядке");
            items.insert(items.end() - 3, std::move(editPanel));
        }
        if (!host.shell) { // safe mode is for running next to Explorer
            MenuItem safe;
            safe.id = safemode::active() ? RestartNormal : RestartSafe;
            safe.label = safemode::active() ? tr::pick(L"Exit safe mode (restart)", L"Выйти из безопасного режима (перезапуск)")
                                            : tr::pick(L"Restart in safe mode", L"Перезапустить в безопасном режиме");
            items.insert(items.end() - 3, std::move(safe));
        }
    }
    auto c = ui::popup(device, menuStyle(w), w, items, menuPlacement(w));
    if (c == 7001 || c == 7002) {
        openFlyoutAt(w, L"NotNowQuick.exe", c == 7001 ? L"--quick" : L"--center", c == 7001 ? FlyoutQuick : FlyoutClock);
    } else if (c == 7003) {
        openFlyoutAt(w, L"NotNowClip.exe", L"--show", (FlyoutKind)0); // centred by design
    } else if (c == 7010) {
        auto panel = (Panel*)GetWindowLongPtrW(w, GWLP_USERDATA);
        if (panel && panel->direct && device.ready()) {setEditing(true);editPreviousFocus=beforeMenu;}
    } else if (c==6001)tilingGroups.manage(device,host,w);
    else if (c) command(host, c);
}
// Overflow retains the same actions as the visible parts. Snapshot HWNDs; verify again after the popup pumps messages.
static void moreMenu(Panel* p) {
    std::vector<ui::MenuItem> items;
    auto add = [&](int id, const std::wstring& text) { ui::MenuItem item; item.id=id; item.label=text; items.push_back(std::move(item)); };
    auto tasks = p->tasks;
    if(editing) {
        for(auto block:blockOrder) {
            ui::MenuItem entry;
            switch(block) {
                case panel::Block::Logo: entry.label=tr::pick(L"Logo",L"Логотип");break;
                case panel::Block::Spaces: entry.label=tr::pick(L"Workspaces",L"Рабочие пространства");break;
                case panel::Block::Tasks: entry.label=tr::pick(L"Windows",L"Окна");break;
                case panel::Block::Mode: entry.label=tr::pick(L"Tiling",L"Тайлинг");break;
                case panel::Block::Tray: entry.label=tr::pick(L"Tray",L"Трей");break;
                case panel::Block::Clock: entry.label=tr::pick(L"Clock",L"Часы");break;
            }
            ui::MenuItem select; select.id=9000+(int)block; select.label=tr::pick(L"Select block",L"Выбрать блок");
            entry.sub={select}; items.push_back(std::move(entry));
        }
        int id=ui::popup(device,menuStyle(p->w),p->w,items,menuPlacement(p->w));
        if(id>=9000 && id<9000+panel::BlockCount && editing) {editSelected=id-9000;SetForegroundWindow(p->w);SetFocus(p->w);repaintAll();}
        return;
    }
    for (size_t i=p->layout.tasks.size();i<tasks.size();++i) add(10000+(int)i,title(tasks[i]));
    if(!items.empty()) {
        ui::MenuItem windows;windows.label=tr::pick(L"Windows",L"Окна");
        windows.sub=ui::menuPages(windows.label,std::move(items));items.clear();items.push_back(std::move(windows));
    }
    for (auto block : p->layout.overflow) {
        if (block==panel::Block::Logo) add(7001,tr::pick(L"Launcher",L"Лаунчер"));
        if (block==panel::Block::Spaces) for (int i=0;i<spaces;++i) add(8000+i,tr::pick(L"Workspace ",L"Рабочее пространство ")+std::to_wstring(i+1));
        if (block==panel::Block::Mode) add(7002,tr::pick(L"Toggle tiling",L"Переключить тайлинг"));
        if (block==panel::Block::Clock) add(7003,tr::pick(L"Calendar and notifications",L"Календарь и уведомления"));
        if (block==panel::Block::Tray) add(7004,tr::pick(L"Tray",L"Трей"));
    }
    int id=ui::popup(device,menuStyle(p->w),p->w,items,menuPlacement(p->w));
    if (id>=10000 && id-10000<(int)tasks.size()) { if (!editing && IsWindow(tasks[id-10000])) activate(tasks[id-10000]); }
    else if (id>=8000 && id<8000+spaces) { if (!editing) command(host,Workspace+id-8000); }
    else if (id==7001 && !editing) command(host,Launch);
    else if (id==7002 && !editing) command(host,ToggleTile);
    else if (id==7003 && !editing) openFlyoutAt(p->w,L"NotNowQuick.exe",L"--center",FlyoutClock);
    else if (id==7004 && !editing) {
        for (HWND w=nullptr;(w=FindWindowExW(nullptr,w,L"Shell_TrayWnd",nullptr));) {
            DWORD pid=0; GetWindowThreadProcessId(w,&pid);
            if (pid==GetCurrentProcessId()) { PostMessageW(w,RegisterWindowMessageW(L"NotNow.TrayOverflow.Menu"),(WPARAM)p->w,0); break; }
        }
    }
}
// "Why is this window here?": the windows module explains one window (window_reason.hpp), shown as a card in the menu style.
// Actions act on the window; after a rule is written the card opens again, showing the rule it now follows.
static void whyHere(HWND w, HWND task) {
    for (int round = 0; round < 3; ++round) {
        whyhere::Facts facts;
        DWORD_PTR answered = 0;
        auto sink = (HWND)GetPropW(host.window, L"NotNow.WhySink");
        if (!sink || !SendMessageTimeoutW(sink, MSG_EXPLAIN_WINDOW, (WPARAM)task, (LPARAM)&facts, SMTO_ABORTIFHUNG, 400, &answered) || !answered)
            facts = whyhere::Facts{};
        auto items = ui::whycard::items(whyhere::explain(facts, tr::russian()));
        int c = ui::popup(device, menuStyle(w), w, items, menuPlacement(w));
        if (c == ui::whycard::ToggleFloating) command(host, ToggleFloat, (LPARAM)task);
        else if (c == ui::whycard::Retry) command(host, RetryTiling, (LPARAM)task);
        else if (c == ui::whycard::MakeRule) {
            command(host, RuleFromWindow, (LPARAM)task);
            Sleep(250); // the command is queued to the windows module; the next card shows the new rule
            continue;
        }
        break;
    }
}
// A button of another workspace (taskAllSpaces): go to its workspace first, the window is shown there and gets the focus.
static void activateTask(HWND w) {
    if (GetPropW(w, L"NotNow.Hidden") && !IsWindowVisible(w)) {
        int space = (int)(UINT_PTR)GetPropW(w, L"NotNow.Workspace") - 1;
        if (space >= 0) command(host, Workspace + space);
        pendingActivate = w;
        if (!panels.empty()) SetTimer(panels.front()->w, 10, 180, nullptr);
    } else
        activate(w);
}
static void minimizeTask(HWND task) {
    if (GetPropW(task, L"NotNow.RibbonParked")) command(host, MinimizeManaged, (LPARAM)task);
    else ShowWindowAsync(task, SW_MINIMIZE);
}
// The window behind a task button is the active one (the panel never takes the focus by a click).
static bool isActiveTask(HWND task) {
    return !IsIconic(task) && GetAncestor(GetForegroundWindow(), GA_ROOT) == task;
}
// Middle click without the "close" option: a new window of the same program, like the Windows taskbar.
static void newInstanceOf(HWND task) {
    DWORD pid = 0;
    GetWindowThreadProcessId(task, &pid);
    auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return;
    wchar_t path[MAX_PATH]{};
    DWORD size = MAX_PATH;
    bool ok = QueryFullProcessImageNameW(process, 0, path, &size) != 0;
    CloseHandle(process);
    // Store apps live behind ApplicationFrameHost: the frame is not the program.
    auto slash = wcsrchr(path, L'\\');
    if (ok && _wcsicmp(slash ? slash + 1 : path, L"ApplicationFrameHost.exe")) run(nullptr, path);
}
static Panel* panelOf(HWND bar) {
    for (auto p : panels) if (p->w == bar) return p;
    return nullptr;
}
static void refreshPanels() {
    for (auto p : panels) refresh(p);
}
static void pinProgram(HWND task) {
    auto target = pins::targetFor(pins::shell::imageOf(task), pins::shell::aumidOf(task));
    if (target.empty() || pins::indexOf(pinList, target) >= 0) return;
    pinList.push_back(pins::classify(target));
    savePins();
    refreshPanels();
}
static void unpinProgram(int index) {
    if (index < 0 || index >= (int)pinList.size()) return;
    pinList.erase(pinList.begin() + index);
    savePins();
    refreshPanels();
}
// The recent documents of a program (only those that name themselves to the shell), as menu rows 3000...
static void addRecent(std::vector<ui::MenuItem>& items, const std::wstring& aumid, std::vector<pins::shell::Recent>& recent) {
    recent = pins::shell::recentOf(aumid);
    if (recent.empty()) return;
    ui::MenuItem group;
    group.label = tr::pick(L"Recent", L"Недавние");
    for (size_t i = 0; i < recent.size(); ++i) {
        ui::MenuItem entry;
        entry.id = 3000 + (int)i;
        entry.label = recent[i].name;
        group.sub.push_back(entry);
    }
    items.push_back(group);
}
// A pin whose program is not running: open it, take it off the bar, its recent documents.
static void pinMenu(HWND w, HWND task) {
    int index = pinIndexOfProxy(task);
    if (index < 0 || index >= (int)pinList.size()) return;
    using ui::MenuItem;
    MenuItem open, unpin;
    open.id = 1;
    open.label = tr::pick(L"Open", L"Открыть");
    unpin.id = 2;
    unpin.label = tr::pick(L"Unpin from panel", L"Открепить от панели");
    std::vector<MenuItem> items = {open};
    std::vector<pins::shell::Recent> recent;
    addRecent(items, pinList[index].aumid, recent);
    items.push_back(MenuItem::line());
    items.push_back(unpin);
    int c = ui::popup(device, menuStyle(w), w, items, menuPlacement(w));
    if (c == 1) launchPin(index);
    if (c == 2) unpinProgram(index);
    if (c >= 3000 && c < 3000 + (int)recent.size()) run(nullptr, recent[c - 3000].path);
}
// Win+N (with [keys] winNumbersTasks=1): the Nth button of the bar under the pointer. A pin that is not running starts; a
// program with several windows goes to the next window at every press; the only window of the shown program minimizes.
static void activateNumber(int n) {
    POINT cursor{};
    GetCursorPos(&cursor);
    auto monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY);
    Panel* bar = panels.empty() ? nullptr : panels.front();
    for (auto p : panels) if (p->monitor == monitor) bar = p;
    if (!bar || n < 0 || n >= (int)bar->tasks.size()) return;
    HWND button = bar->tasks[n];
    if (isPinProxy(button)) { launchPin(pinIndexOfProxy(button)); return; }
    auto members = windowsOf(bar, button);
    if (members.size() == 1 && clickMinimize && isActiveTask(button)) { minimizeTask(button); return; }
    size_t next = 0;
    for (size_t i = 0; i < members.size(); ++i) if (isForegroundRoot(members[i])) next = i + 1;
    activateTask(members[next % members.size()]);
}
static void taskMenu(HWND w, HWND task) {
    if (isPinProxy(task)) { pinMenu(w, task); return; }
    auto groupSourceGeneration=(std::uint64_t)(UINT_PTR)GetPropW(task,L"NotNow.Generation");
    using ui::MenuItem;
    auto item = [](int id, tr::Id label) {
        MenuItem entry;
        entry.id = id;
        entry.label = tr::get(label);
        return entry;
    };
    MenuItem move = item(0, tr::TaskMoveTo);
    for (int i = 0; i < spaces; ++i) {
        MenuItem target;
        target.id = 100 + i;
        target.label = tr::format(tr::get(tr::TaskWorkspace), std::to_wstring(i + 1));
        move.sub.push_back(target);
    }
    MenuItem close = item(3, tr::TaskClose);
    close.danger = true;
    std::vector<MenuItem> items = {item(1, tr::TaskActivate), item(2, tr::TaskMinimize),
                                  item(4, GetPropW(task, L"NotNow.Floating") ? tr::SmartReturn : tr::SettingsFloating),
                                  MenuItem::line(), move};
    MenuItem pin;
    pin.id = 7;
    pin.label = GetPropW(task, L"NotNow.Pinned") ? tr::pick(L"Unpin", L"Открепить") : tr::pick(L"Pin on top", L"Закрепить поверх всех");
    items.insert(items.begin() + 3, pin);
    MenuItem why;
    why.id = 8;
    why.label = tr::pick(L"Why is it here?", L"Почему здесь?");
    items.insert(items.begin() + 4, why);
    if (ini(host.config, L"windows", L"layout") == L"smart" || ini(host.config, L"windows", L"layout") == L"ribbon" || ini(host.config,L"windows",L"layout")==L"groups") {
        auto focus = item(0, tr::SmartFocus);
        auto swap = item(0, tr::SmartSwap);
        const tr::Id directions[] = {tr::SettingsLeft, tr::SettingsRight, tr::SettingsTop, tr::SettingsBottom};
        for (int index = 0; index < (ini(host.config, L"windows", L"layout") == L"ribbon" ? 2 : 4); ++index) {
            focus.sub.push_back(item(1000 + FocusLeft + index, directions[index]));
            swap.sub.push_back(item(1000 + SwapLeft + index, directions[index]));
        }
        items.push_back(focus);
        items.push_back(swap);
        items.push_back(item(5, tr::SmartUndo));
    }
    if(ini(host.config,L"windows",L"layout")==L"groups")items.push_back(item(6,tr::GroupJoinWith));
    int pinned = -1;
    if (auto bar = panelOf(w))
        if (auto found = bar->pinOf.find(task); found != bar->pinOf.end()) pinned = found->second;
    MenuItem fresh, keep;
    fresh.id = 20;
    fresh.label = tr::pick(L"New window", L"Новое окно");
    keep.id = 21;
    keep.label = pinned >= 0 ? tr::pick(L"Unpin from panel", L"Открепить от панели") : tr::pick(L"Pin to panel", L"Закрепить на панели");
    items.insert(items.begin(), fresh);
    items.push_back(MenuItem::line());
    std::vector<pins::shell::Recent> recent;
    addRecent(items, pins::shell::aumidOf(task), recent);
    items.push_back(keep);
    items.push_back(MenuItem::line());
    items.push_back(close);
    int c = ui::popup(device, menuStyle(w), w, items, menuPlacement(w));
    if (c == 20) { if (pinned >= 0) launchPin(pinned); else newInstanceOf(task); }
    if (c == 21) { if (pinned >= 0) unpinProgram(pinned); else pinProgram(task); }
    if (c >= 3000 && c < 3000 + (int)recent.size()) run(nullptr, recent[c - 3000].path);
    if (c == 1) activateTask(task);
    if (c == 2) {
        minimizeTask(task);
    }
    if (c == 3) PostMessageW(task, WM_CLOSE, 0, 0);
    if (c == 4) command(host, ToggleFloat, (LPARAM)task);
    if (c == 7) command(host, TogglePin, (LPARAM)task);
    if (c == 8) whyHere(w, task);
    if (c == 5) command(host, UndoTiling, (LPARAM)task);
    if (c == 6)tilingGroups.manage(device,host,w,task,groupSourceGeneration);
    if (c >= 100 && c < 100 + spaces) command(host, MoveWorkspace + c - 100, (LPARAM)task);
    if (c >= 1000 + FocusLeft && c <= 1000 + SwapDown) command(host, c - 1000, (LPARAM)task);
}
static LRESULT CALLBACK desktopProc(HWND w, UINT m, WPARAM a, LPARAM b);
static void paintDesktop(HWND w) {
    startupLog(host, (L"desktop paint at " + stamp()).c_str());
    PAINTSTRUCT ps;
    auto dc = BeginPaint(w, &ps);
    RECT r;
    GetClientRect(w, &r);
    int dpi = (int)GetDpiForWindow(w);
    if (desktopDpi != dpi) {
        desktopTheme.free();
        desktopTheme.init(host.config, dpi, 40);
        desktopDpi = dpi;
    }
    FillRect(dc, &r, desktopTheme.brush);
    auto old = SelectObject(dc, desktopTheme.font);
    label(dc, r, L"A E T H E R U I", desktopTheme.muted, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, old);
    EndPaint(w, &ps);
}
// Wallpaper Engine (and similar tools) look for Progman, send it 0x052C and parent their render window to the
// WorkerW child that Explorer spawns. Without Explorer this window plays both roles.
static LRESULT CALLBACK workerProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == WM_PAINT) {
        paintDesktop(w);
        return 0;
    }
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_RBUTTONUP || m == WM_LBUTTONDBLCLK) return desktopProc(GetParent(w), m, a, b);
    return DefWindowProcW(w, m, a, b);
}
static LRESULT CALLBACK desktopProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == 0x052C) {
        if (!FindWindowExW(w, nullptr, L"WorkerW", nullptr)) {
            RECT r;
            GetClientRect(w, &r);
            CreateWindowExW(0, L"WorkerW", L"", WS_CHILD | WS_VISIBLE, 0, 0, r.right, r.bottom, w, nullptr,
                            GetModuleHandleW(nullptr), nullptr);
        }
        return 0;
    }
    if (m == WM_SIZE) {
        if (auto worker = FindWindowExW(w, nullptr, L"WorkerW", nullptr))
            SetWindowPos(worker, nullptr, 0, 0, LOWORD(b), HIWORD(b), SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    if (m == WM_PAINT) {
        paintDesktop(w);
        return 0;
    }
    if (m == WM_RBUTTONUP) {
        menu(w);
        return 0;
    }
    if (m == WM_LBUTTONDBLCLK) {
        command(host, Launch);
        return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
// The point under (or beside) the clock where the calendar hangs; false when this panel shows no clock.
static bool clockAnchor(Panel* p, POINT& at) {
    if (!p || p->layout.clock.right <= p->layout.clock.left) return false;
    RECT band{};
    GetWindowRect(p->w, &band);
    POINT middle{(p->layout.clock.left + p->layout.clock.right) / 2, (p->layout.clock.top + p->layout.clock.bottom) / 2};
    if (panel::isVertical(edge)) {
        at.x = edge == panel::Edge::Left ? band.right : band.left;
        at.y = band.top + middle.y;
    } else {
        at.x = band.left + middle.x;
        at.y = edge == panel::Edge::Bottom ? band.top : band.bottom;
    }
    return true;
}
// A flyout process (quick settings, calendar, clipboard) opened from the panel's own menus stands where its element is, as after a click.
static void openFlyoutAt(HWND owner, const wchar_t* exe, const wchar_t* option, FlyoutKind kind) {
    auto arguments = std::wstring(option) + L" --config \"" + host.config + L"\"";
    POINT at{};
    if (kind && flyoutAnchor(kind, at)) arguments += L" --anchor " + std::to_wstring(at.x) + L" " + std::to_wstring(at.y);
    run(owner, exe, arguments.c_str());
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    auto p = (Panel*)GetWindowLongPtrW(w, GWLP_USERDATA);
    if (m == flyoutAnchorMessage()) {
        POINT at{};
        return a == FlyoutClock && clockAnchor(p, at) ? packAnchor(at) : 0;
    }
    if (m == WM_NCCREATE) {
        p = (Panel*)((CREATESTRUCTW*)b)->lpCreateParams;
        SetWindowLongPtrW(w, GWLP_USERDATA, (LONG_PTR)p);
        p->w = w;
    }
    if (!p) return DefWindowProcW(w, m, a, b);
    if (m == appbarMsg && a == ABN_POSCHANGED) {
        place(p);
        return 0;
    }
    switch (m) {
        case WM_KEYDOWN:
            if(editKey(w,a,GetKeyState(VK_CONTROL)<0,GetKeyState(VK_SHIFT)<0))return 0;
            break;
        case WM_GETDLGCODE: return editing ? DLGC_WANTALLKEYS : 0;
        case WM_MOUSEACTIVATE: return editing ? MA_ACTIVATE : MA_NOACTIVATE;
        case WM_CREATE:
            p->dpi = GetDpiForWindow(w);
            p->theme.init(host.config, p->dpi);
            if (editing) SetPropW(w, L"NotNow.PanelEditing", (HANDLE)1);
            SetPropW(w, L"NotNow.PanelIconState", p->iconState.get());
            SetTimer(w, 1, 1000 * (60 - (GetTickCount() / 1000) % 60), nullptr);
            SetTimer(w, 5, 5000, nullptr);
            return 0;
        case WM_SETTINGCHANGE:
            if (a == SPI_SETWORKAREA) SetTimer(w, 5, 300, nullptr); // debounced: our own write comes back here too
            return 0;
        case WM_MOUSEMOVE: {
            // Tooltip: the title of the window under the pointer (the row of a vertical panel shows only an icon).
            POINT pt{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            int hovered = pressKeyAt(p, pt);
            if (hovered != p->hoverKey) {
                p->hoverKey = hovered;
                p->hoverAmounts[hovered];
                SetTimer(w, 6, 15, nullptr);
            }
            TRACKMOUSEEVENT hoverTrack{sizeof(hoverTrack), TME_LEAVE, w, 0};
            TrackMouseEvent(&hoverTrack);
            if (p->layout.bar.right == 0) p->layout = layoutFor(p);
            if (p->dragWindow) { // an icon is held: past the threshold it follows the pointer by swapping places with its neighbours
                if (!(a & MK_LBUTTON)) {
                    ReleaseCapture();
                    return 0;
                }
                int threshold = MulDiv(5, p->dpi, 96);
                if (!p->dragging && (abs(pt.x - p->dragFrom.x) > threshold || abs(pt.y - p->dragFrom.y) > threshold)) {
                    p->dragging = true;
                    p->press.up();
                    p->tip.hideNow();
                    SetTimer(w, 6, 15, nullptr);
                }
                auto from = std::find(p->tasks.begin(), p->tasks.end(), p->dragWindow);
                if (p->dragging && from != p->tasks.end() && !p->taskRects.empty()) {
                    bool vertical = panel::isVertical(edge);
                    long at = vertical ? pt.y : pt.x;
                    size_t best = 0;
                    long bestDistance = LONG_MAX;
                    for (size_t i = 0; i < p->taskRects.size() && i < p->tasks.size(); ++i) {
                        const RECT& r = p->taskRects[i];
                        long distance = labs(at - (vertical ? (r.top + r.bottom) / 2 : (r.left + r.right) / 2));
                        if (distance < bestDistance) {
                            bestDistance = distance;
                            best = i;
                        }
                    }
                    size_t index = from - p->tasks.begin();
                    if (best != index) {
                        rememberGesture(p);
                        p->tasks.erase(from);
                        p->tasks.insert(p->tasks.begin() + best, p->dragWindow);
                        p->order = p->tasks;
                        p->customOrder = true;
                        updatePanelLayout(p);
                        InvalidateRect(w, nullptr, FALSE);
                    }
                }
                return 0;
            }
            if (p->dragBlock >= 0) { // edit mode: a whole part of the bar is held
                if (!(a & MK_LBUTTON)) {
                    ReleaseCapture();
                    return 0;
                }
                int threshold = MulDiv(5, p->dpi, 96);
                if (!p->dragging && (abs(pt.x - p->dragFrom.x) > threshold || abs(pt.y - p->dragFrom.y) > threshold)) p->dragging = true;
                if (p->dragging) {
                    p->pointerAxis = panel::isVertical(edge) ? pt.y : pt.x;
                    dragBlockTo(p, pt);
                    InvalidateRect(w, nullptr, FALSE); // the held part follows the pointer
                }
                return 0;
            }
            if (editing) {
                p->tip.leave();
                return 0;
            }
            int target = -1;
            for (size_t i = 0; i < p->taskRects.size() && i < p->tasks.size(); ++i)
                if (PtInRect(&p->taskRects[i], pt)) target = (int)i;
            bool overMode = windowModule && PtInRect(&p->layout.mode, pt);
            bool overClock = PtInRect(&p->layout.clock, pt) != 0;
            if (p->press.held && pressKeyAt(p, pt) != p->press.key) { // slid off the held element
                p->press.up();
                SetTimer(w, 6, 15, nullptr);
            }
            if (overMode != p->modeHot) {
                p->modeHot = overMode;
                if (!overMode) p->modePressed = false;
                SetTimer(w, 6, 15, nullptr);
            }
            if (overClock != p->clockOver) {
                p->clockOver = overClock;
                if (!overClock) p->clockPressed = false;
                SetTimer(w, 6, 15, nullptr);
            }
            if (target >= 0 || overMode || overClock) {
                RECT window{}, anchor = target >= 0 ? p->taskRects[target] : overClock ? p->layout.clock : p->layout.mode;
                GetWindowRect(w, &window);
                OffsetRect(&anchor, window.left, window.top);
                ui::Style style;
                style.init(host.config, p->dpi);
                auto side = panel::isVertical(edge) ? (edge == panel::Edge::Left ? ui::TipSide::Right : ui::TipSide::Left)
                                                    : (edge == panel::Edge::Bottom ? ui::TipSide::Above : ui::TipSide::Below);
                std::wstring text = target >= 0 ? title(p->tasks[target])
                                    : overClock ? tr::pick(L"Calendar and notifications", L"Календарь и уведомления")
                                    : tiled ? tr::pick(L"Tiling is on. Click to pause", L"Тайлинг включён. Нажмите, чтобы приостановить")
                                            : tr::pick(L"Windows are free. Click to tile them", L"Окна свободны. Нажмите, чтобы разложить");
                if (target >= 0 && previewOn && !editing && !p->dragging) {
                    p->tip.leave();
                    std::vector<ui::TaskPreview::Item> items;
                    for (auto member : windowsOf(p, p->tasks[target])) items.push_back({member, title(member), isForegroundRoot(member)});
                    p->preview.hover(device, style, items, anchor, side);
                } else {
                    p->preview.leave();
                    p->tip.hover(device, style, text, anchor, side);
                }
            } else {
                p->tip.leave();
                p->preview.leave();
            }

            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_CANCELMODE:
            if(editing) {setEditing(false);return 0;}
            if (GetCapture() == w) ReleaseCapture();
            [[fallthrough]];
        case WM_CAPTURECHANGED:
            if(editing && !releasingEditCapture) {setEditing(false);return 0;}
            if (p->press.held) {
                p->press.up();
                SetTimer(w, 6, 15, nullptr);
            }
            p->modePressed = p->clockPressed = false;
            p->overflowPressed=0;
            if (editing && p->dragBlock >= 0 && p->dragging) { // let go: the part glides from the pointer into its slot
                p->blockShift[p->dragBlock] = heldDelta(p);
                SetTimer(w, 6, 15, nullptr);
            }
            p->dragWindow = nullptr;
            p->dragging = false;
            p->dragBlock = -1;
            p->donePressed = false;
            if (p->blockMoved) { // the order is written once the part is let go (or the capture is lost)
                p->blockMoved = false;
                // A draft is persisted only by Done, never by a drop or capture loss.
            }
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        case WM_MOUSELEAVE:
            p->hoverKey = ui::Press::None;
            p->preview.leave();
            SetTimer(w, 6, 15, nullptr);
            p->tip.leave();
            if (p->modeHot || p->modePressed || p->clockOver || p->clockPressed || p->press.active()) {
                p->modeHot = p->modePressed = p->clockOver = p->clockPressed = false;
                p->press.up();
                SetTimer(w, 6, 15, nullptr);
            }
            return 0;
        case WM_LBUTTONDOWN: {
            POINT pt{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            if (p->layout.bar.right == 0) p->layout = layoutFor(p);
            p->overflowPressed=PtInRect(&p->layout.more,pt)?1:editing && PtInRect(&p->layout.cancel,pt)?2:editing && PtInRect(&p->layout.reset,pt)?3:0;
            if(p->overflowPressed) {p->press.down(pressKeyAt(p,pt));SetTimer(w,6,15,nullptr);SetCapture(w);return 0;}
            if (editing) { // nothing is pressed in edit mode: the button, a window icon or a part of the bar is picked up
                p->editGestureRecorded=false;
                p->dragging = false;
                p->dragFrom = pt;
                if (PtInRect(&p->layout.done, pt)) {
                    p->donePressed = true;
                    p->press.down(PressDone);
                    SetTimer(w, 6, 15, nullptr);
                    SetCapture(w);
                    InvalidateRect(w, nullptr, FALSE);
                    return 0;
                }
                for (size_t i = 0; i < p->taskRects.size() && i < p->tasks.size(); ++i)
                    if (PtInRect(&p->taskRects[i], pt)) {
                        p->dragWindow = p->tasks[i];
                        SetCapture(w);
                        return 0;
                    }
                for (int i = 0; i < panel::BlockCount; ++i)
                    if (PtInRect(&p->layout.block[i], pt)) {
                        p->dragBlock = i;
                        p->blockMoved = false;
                        p->grabOffset = (panel::isVertical(edge) ? pt.y : pt.x) - blockStart(p, i);
                        p->pointerAxis = panel::isVertical(edge) ? pt.y : pt.x;
                        SetCapture(w);
                        break;
                    }
                return 0;
            }
            if (int key = pressKeyAt(p, pt); key != ui::Press::None) {
                p->press.down(key);
                SetTimer(w, 6, 15, nullptr);
                if (key >= PressTask && key - PressTask < (int)p->tasks.size()) { // maybe the start of a drag
                    p->dragWindow = p->tasks[key - PressTask];
                    p->dragFrom = pt;
                    p->dragging = false;
                    SetCapture(w);
                }
            }
            if (windowModule && PtInRect(&p->layout.mode, pt)) {
                p->modePressed = true; // pressed look until the button comes up
                InvalidateRect(w, nullptr, FALSE);
            }
            if (PtInRect(&p->layout.clock, pt)) {
                p->clockPressed = true;
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        }
        case WM_TIMER:
            if (a == 9) { InvalidateRect(w, nullptr, FALSE); return 0; } // indeterminate task progress
            if (a == 10) { // the workspace of a window from another workspace has been shown: bring it up
                static int tries = 0;
                KillTimer(w, 10);
                auto target = pendingActivate;
                if (target && IsWindow(target)) {
                    if (IsWindowVisible(target)) { pendingActivate = nullptr; tries = 0; activate(target); }
                    else if (++tries < 6) SetTimer(w, 10, 120, nullptr);
                    else { pendingActivate = nullptr; tries = 0; }
                }
                return 0;
            }
            if (a == 6 || a == MotionFrame) { // eased hover of the clock and the tiling badge, glide of the edited parts
                // Frames come from the vblank pump (even at any refresh rate); the 15 ms timer only starts it.
                if (a == MotionFrame) p->motionPump.ack();
                else if (p->motionPump.start(w, WM_TIMER, MotionFrame)) {
                    p->motionPump.enable(true);
                    KillTimer(w, 6);
                    return 0;
                }
                bool busy = false;
                // The kit's shared hover speed, independent of the frame rate; instant with reduced motion.
                double tick = vsync::nowMs();
                float dt = p->easeMs ? (float)std::min(.05, (tick - p->easeMs) / 1000.0) : .016f;
                p->easeMs = tick;
                auto ease = [&](float& value, bool on) { busy |= ui::approach(value, on ? 1.f : 0.f, dt, ui::time::Hover); };
                ease(p->clockAmount, p->clockOver);
                ease(p->modeAmount, p->modeHot);
                for (auto& item : p->hoverAmounts) ease(item.second, item.first == p->hoverKey);
                busy |= p->press.step(dt, ui::reducedMotion());
                for (auto& shift : p->blockShift) // parts that changed place in the editor glide in (about 60 ms to settle)
                    if (shift != 0.f) {
                        if (ui::reducedMotion() || std::fabs(shift) < .5f) shift = 0.f;
                        else { shift -= shift * (1.f - std::exp(-dt * 11.f)); busy = true; }
                    }
                if (stepHeld(p, dt)) busy = true;
                if (!busy) {
                    KillTimer(w, 6);
                    p->motionPump.enable(false);
                    p->easeMs = 0;
                }
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            if (a == AutoHideTimer) {
                autoHideTick(p);
                return 0;
            }
            if (a == SlideTimer) {
                p->slidePump.ack();
                stepSlide(p);
                return 0;
            }
            if (a == 2) {
                KillTimer(w, 2);
                refresh(p);
                return 0;
            }
            if (a == 5) {
                SetTimer(w, 5, 5000, nullptr);
                if (!gameFront) keepWorkArea(p);
                return 0;
            }
            KillTimer(w, 1);
            {
                SYSTEMTIME now;
                GetLocalTime(&now);
                SetTimer(w, 1, (60 - now.wSecond) * 1000 - now.wMilliseconds, nullptr);
            }
            if (!gameFront) InvalidateRect(w, nullptr, FALSE);
            return 0;
        case WM_DPICHANGED:
            p->dpi = HIWORD(a);
            p->theme.free();
            p->theme.init(host.config, p->dpi);
            place(p);
            return 0;
        case WM_DISPLAYCHANGE: wallpapers.displayChanged(); place(p); return 0;
        case WM_WINDOWPOSCHANGED:
            if (p->appbar) {
                APPBARDATA d{sizeof(d)};
                d.hWnd = w;
                taskbar::appBarMessage(ABM_WINDOWPOSCHANGED, &d, nullptr, 100);
            }
            return 0;
        case WM_ACTIVATE:
            if(editing && LOWORD(a)==WA_INACTIVE) PostMessageW(w,WM_APP+95,0,0);
            if (p->appbar) {
                APPBARDATA d{sizeof(d)};
                d.hWnd = w;
                d.lParam = a;
                taskbar::appBarMessage(ABM_ACTIVATE, &d, nullptr, 100);
            }
            return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            auto target = BeginPaint(w, &ps);
            RECT r;
            GetClientRect(w, &r);
            updatePanelLayout(p);
            publishTray(p);
            if (!drawDirect(p, p->layout)) drawGdi(p, target, r, p->layout);
            EndPaint(w, &ps);
            return 0;
        }
        case WM_SIZE: updatePanelLayout(p); InvalidateRect(w, nullptr, FALSE); return 0;
        case WM_LBUTTONUP:
        case WM_MBUTTONUP:
        case WM_RBUTTONUP: {
            POINT pt{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            if(m==WM_LBUTTONUP && p->overflowPressed) {
                p->press.up(); SetTimer(w,6,15,nullptr);
                int pressed=p->overflowPressed; p->overflowPressed=0; releasePanelCapture(w);
                if(pressed==1 && PtInRect(&p->layout.more,pt))moreMenu(p);
                if(pressed==2 && editing && PtInRect(&p->layout.cancel,pt))setEditing(false);
                if(pressed==3 && editing && PtInRect(&p->layout.reset,pt))resetDraftOrder();
                return 0;
            }
            if (m == WM_LBUTTONUP && p->dragWindow) {
                bool carried = p->dragging;
                releasePanelCapture(w); // A normal drop keeps the draft; unexpected capture loss cancels it.
                if (carried) {
                    InvalidateRect(w, nullptr, FALSE);
                    return 0; // a drop is not a click: the window is not activated
                }
            }
            if (editing) {
                if (m == WM_LBUTTONUP) {
                    bool finish = p->donePressed && PtInRect(&p->layout.done, pt);
                    releasePanelCapture(w);
                    if (finish) finishEditing();
                } else if (m == WM_RBUTTONUP)
                    {
                        int part = -1;
                        for (int i = 0; i < panel::BlockCount; ++i)
                            if (PtInRect(&p->layout.block[i], pt)) part = i;
                        editMenu(w, part);
                    }
                return 0;
            }
            if (p->press.held) {
                p->press.up();
                SetTimer(w, 6, 15, nullptr);
            }
            if (p->layout.bar.right == 0) p->layout = layoutFor(p);
            for (size_t i = 0; i < p->taskRects.size() && i < p->tasks.size(); ++i)
                if (PtInRect(&p->taskRects[i], pt)) {
                    if (m == WM_RBUTTONUP)
                        taskMenu(w, p->tasks[i]);
                    else if (m == WM_MBUTTONUP) {
                        if (middleClose) PostMessageW(p->tasks[i], WM_CLOSE, 0, 0);
                        else if (auto pinned = p->pinOf.find(p->tasks[i]); pinned != p->pinOf.end()) launchPin(pinned->second);
                        else newInstanceOf(p->tasks[i]);
                    } else if (isPinProxy(p->tasks[i])) {
                        p->preview.hideNow();
                        launchPin(pinIndexOfProxy(p->tasks[i]));
                    } else if (previewOn && windowsOf(p, p->tasks[i]).size() > 1) {
                        // Several windows behind one button: the click opens the thumbnails (a choice, as in Windows).
                        RECT window{}, anchor = p->taskRects[i];
                        GetWindowRect(w, &window);
                        OffsetRect(&anchor, window.left, window.top);
                        ui::Style style;
                        style.init(host.config, p->dpi);
                        auto side = panel::isVertical(edge) ? (edge == panel::Edge::Left ? ui::TipSide::Right : ui::TipSide::Left)
                                                            : (edge == panel::Edge::Bottom ? ui::TipSide::Above : ui::TipSide::Below);
                        std::vector<ui::TaskPreview::Item> items;
                        for (auto member : windowsOf(p, p->tasks[i])) items.push_back({member, title(member), isForegroundRoot(member)});
                        p->tip.hideNow();
                        p->preview.open(device, style, items, anchor, side);
                    } else if (clickMinimize && isActiveTask(p->tasks[i])) {
                        p->preview.hideNow();
                        minimizeTask(p->tasks[i]);
                    } else {
                        p->preview.hideNow();
                        activateTask(p->tasks[i]);
                    }

                    return 0;
                }
            if (m == WM_RBUTTONUP) {
                menu(w);
                return 0;
            }
            if (m != WM_LBUTTONUP) return 0;
            if (p->layout.spaces.empty()) p->layout = layoutFor(p);
            if (safemode::active() && !host.shell && PtInRect(&p->layout.logo, pt)) {
                safeMenu(w);
                return 0;
            }
            if (p->modePressed) {
                p->modePressed = false;
                InvalidateRect(w, nullptr, FALSE);
                if (windowModule && PtInRect(&p->layout.mode, pt)) {
                    p->tip.hideNow();
                    command(host, ToggleTile);
                    return 0;
                }
            }
            if (PtInRect(&p->layout.clock, pt)) {
                p->clockPressed = false;
                InvalidateRect(w, nullptr, FALSE);
                // The clock opens the notification centre and calendar under it (a second click closes it).
                openFlyoutAt(w, L"NotNowQuick.exe", L"--center", FlyoutClock);
                return 0;
            }
            if (PtInRect(&p->layout.logo, pt)) command(host, Launch);
            for (size_t i = 0; i < p->layout.spaces.size(); ++i)
                if (PtInRect(&p->layout.spaces[i], pt)) command(host, Workspace + (int)i);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            if (ribbonMode && tiled) // up: the window to the left, down: the one to the right
                command(host, GET_WHEEL_DELTA_WPARAM(a) > 0 ? FocusPrevious : FocusNext);
            else if (wheelSwitch)
                command(host, Workspace + (current + spaces + (GET_WHEEL_DELTA_WPARAM(a) > 0 ? -1 : 1)) % spaces);
            return 0;
        }
        case WM_DESTROY:
            p->slidePump.stop();
            p->motionPump.stop();
            p->preview.destroy();
            dropProxies(p, 0);
            KillTimer(w, SlideTimer);
            KillTimer(w, AutoHideTimer);
            KillTimer(w, 9);
            if(editing)setEditing(false);
            RemovePropW(w,L"NotNow.EditPreviousNoActivate");
            p->saveNotice.destroy();
            RemovePropW(w, L"NotNow.TrayOverflow");
            RemovePropW(w, L"NotNow.PanelIconState");
            RemovePropW(w, L"NotNow.TrayAt");
            RemovePropW(w, L"NotNow.PanelEditing");
            RemovePropW(w, L"NotNow.Concealed");
            RemovePropW(w, L"NotNow.TaskAttention");
            RemovePropW(w, L"NotNow.TaskOverlays");
            KillTimer(w, 1);
            KillTimer(w, 4);
            KillTimer(w, 5);
            KillTimer(w, 6);
            p->surface.detach();
            p->backdrop.destroy();
            freeIcons(p);
            if (p->appbar || (!host.shell && !safemode::active())) { // also covers an ABM_NEW that finished after place() gave up waiting
                APPBARDATA d{sizeof(d)};
                d.hWnd = w;
                taskbar::appBarSettle(300);
                taskbar::appBarMessage(ABM_REMOVE, &d, nullptr, 300);
                p->appbar = false;
            }
            return 0;
        case PanelIconsReady:
            acceptIcons(p);
            if (!gameFront) InvalidateRect(w, nullptr, FALSE);
            return 0;
        case WM_APP+95: {
            DWORD pid=0; auto foreground=GetForegroundWindow(); GetWindowThreadProcessId(foreground,&pid);
            if(editing && pid && pid!=GetCurrentProcessId())setEditing(false);
            return 0;
        }
        case WM_NCDESTROY:
            SetWindowLongPtrW(w, GWLP_USERDATA, 0);
            break;
    }
    return DefWindowProcW(w, m, a, b);
}
static BOOL CALLBACK createPanel(HMONITOR mon, HDC, LPRECT, LPARAM) {
    for (auto p : panels)
        if (p->monitor == mon) {
            place(p);
            return TRUE;
        }
    auto p = new Panel{};
    p->monitor = mon;
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    auto inspect = GetPrivateProfileIntW(L"appearance", L"inspectPanel", 0, host.config);
    // Composition windows have no redirection bitmap; only use the style when Direct2D can draw.
    p->direct = device.ready();
    DWORD composition = p->direct ? WS_EX_NOREDIRECTIONBITMAP : 0;
    auto w = CreateWindowExW(WS_EX_TOPMOST | composition | (inspect ? WS_EX_APPWINDOW : WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE),
                             L"NotNow.Panel", L"NotNow Shell Panel", WS_POPUP, mi.rcMonitor.left, mi.rcMonitor.top, 100,
                             42, nullptr, nullptr, GetModuleHandleW(nullptr), p);
    if (!w) {
        delete p;
        return TRUE;
    }
    startupLog(host, p->direct ? L"Panel created (Direct2D/DirectComposition)" : L"Panel created (GDI fallback)");
    panels.push_back(p);
    place(p);
    startupLog(host, L"Panel positioned");
    ShowWindow(w, SW_SHOWNOACTIVATE);
    startupLog(host, L"Panel shown");
    refresh(p);
    startupLog(host, L"Panel refreshed");
    return TRUE;
}
extern "C" __declspec(dllexport) BOOL Start(const Host* h) {
    if (!compatibleHost()) return FALSE;
    host = *h;
    loadSettings();
    tilingFrame.configure(host);
    ui::taskActivate = activateTask; // thumbnails activate windows of other workspaces too
    appbarMsg = RegisterWindowMessageW(L"NotNow.Appbar");
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"NotNow.Panel";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"NotNow.Panel";
    if (h->shell) {
        wc.lpfnWndProc = desktopProc;
        wc.lpszClassName = L"Progman";
        wc.style = CS_DBLCLKS;
        RegisterClassW(&wc);
        wc.lpfnWndProc = workerProc;
        wc.lpszClassName = L"WorkerW";
        RegisterClassW(&wc);
        desktop = CreateWindowExW(WS_EX_TOOLWINDOW, L"Progman", L"Program Manager", WS_POPUP | WS_VISIBLE,
                                  GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                                  GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN), nullptr,
                                  nullptr, wc.hInstance, nullptr);
        SetWindowPos(desktop, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    wallpapers.configure(host, std::max(0, (int)(UINT_PTR)GetPropW(host.window, L"NotNow.CurrentSpace") - 1));
    startLivePause();
    EnumDisplayMonitors(nullptr, nullptr, createPanel, 0);
    return !panels.empty();
}
extern "C" __declspec(dllexport) void Event(UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == EV_COMMAND && (int)a >= ActivateTask && (int)a < ActivateTask + 9) {
        activateNumber((int)a - ActivateTask);
        return;
    }
    if (m == tasknotify::shellMessage() || m == tasknotify::OverlayMessage || m == tasknotify::ProgressValueMessage || m == tasknotify::ProgressStateMessage) {
        if (m == tasknotify::OverlayMessage) taskNotifications.setOverlay((HWND)a,(HICON)b);
        else if (m == tasknotify::ProgressStateMessage) taskNotifications.setProgressState((HWND)a,(int)b);
        else if (m == tasknotify::ProgressValueMessage) taskNotifications.setProgressValue((HWND)a,(UINT_PTR)b);
        else taskNotifications.shell(a,(HWND)b,GetForegroundWindow());
        for (auto p : panels) { publishTaskIndicators(p); InvalidateRect(p->w,nullptr,FALSE); }
        // an indeterminate bar moves: a light timer repaints while one exists
        for (auto p : panels) { if (taskNotifications.anyIndeterminate()) SetTimer(p->w, 9, 33, nullptr); else KillTimer(p->w, 9); }
        return;
    }
    if (m == EV_FOREGROUND) {
        applicationFront.observe((HWND)b);
        taskNotifications.attention((HWND)b, false);
        for (auto q : panels) {
            q->coverAt = 0;
            autoHideTick(q);
        }
    }
    if (m == EV_GAME) {
        gameFront = a != 0;
        wallpapers.pause(gameFront);
        livePause.game(gameFront);
        if (gameFront) {
            tilingFrame.hide();
            tilingOverlay.end();
            tilingNotice.hide();
            for (auto p : panels) {
                p->coverAt = 0;
                p->covered = true;
                p->hide.fullscreen = true;
                p->hide.shown = false;
                p->concealed = true;
                finishSlide(p);
                for (auto& entry : p->icons) {
                    render::release(entry.second.bitmap);
                    render::release(entry.second.overlayBitmap);
                    entry.second.size = 0;
                }
                p->iconOwner = {};
                autoHideArm(p);
            }
            auto left = render::park(device);
            startupLog(host, (L"panel: GPU given back, references left " + std::to_wstring(left)).c_str());
        } else {
            for (auto p : panels) {
                p->coverAt = 0;
                p->covered = false;
                p->hide.fullscreen = false;
                SetTimer(p->w, 5, 300, nullptr); // look at the work area again
                autoHideArm(p);
                autoHideTick(p);
            }
        }
        return;
    }
    if (m == EV_TILING_NOTICE) tilingNotice.show(device, host, a, (HWND)b);
    if (m == EV_TILING_FRAME) {
        auto monitor=b?MonitorFromWindow((HWND)b,MONITOR_DEFAULTTONULL):nullptr;
        auto front=applicationFront.observe(GetForegroundWindow());
        bool maximized=front&&IsZoomed(front)&&MonitorFromWindow(front,MONITOR_DEFAULTTONULL)==monitor;
        tilingFrame.update(a!=0 && !maximized && !(monitor&&(coveringForeground(monitor)||coveringWindow(front,monitor))),(HWND)b);
    }
    if (m == EV_GROUPS)tilingGroups.update(device,host);
    if (m == EV_DRAG) {
        if(a==EVENT_SYSTEM_MOVESIZESTART)tilingGroups.destroy();
        if (a == EVENT_SYSTEM_MOVESIZESTART && tiled && GetPrivateProfileIntW(L"windows", L"dragPreview", 1, host.config) != 0)
            tilingOverlay.start(device, host, (HWND)b); // every layout: the target of the drop is shown while the window is carried
        else if (a == EVENT_SYSTEM_MOVESIZEEND) tilingOverlay.end();
    }
    if (m == EV_CONFIG) {
        if(editing)setEditing(false);
        wallpapers.configure(host, current);
        startLivePause();
        tilingGroups.update(device,host,true);
        tilingFrame.configure(host);
        tilingOverlay.end();
        loadSettings();
        if (ini(host.config, L"windows", L"layout") == L"smart" || ini(host.config, L"windows", L"layout") == L"ribbon") tilingNotice.refresh(device, host);
        else tilingNotice.destroy();
        for (auto p : panels) {
            p->theme.free();
            p->theme.init(host.config, p->dpi);
            for (auto& entry : p->icons) { // recoloured against the bar: new palette, new bitmaps
                render::release(entry.second.bitmap);
                render::release(entry.second.overlayBitmap);
                entry.second.size = 0;
            }
            place(p);
            refresh(p);
        }
        if (desktop) InvalidateRect(desktop, nullptr, TRUE);
    }
    if (m == EV_DISPLAY) {
        cancelForDisplayChange();
        tilingGroups.destroy();
        tilingFrame.hide();
        tilingOverlay.end();
        tilingNotice.destroy();
        for (auto it = panels.begin(); it != panels.end();) {
            MONITORINFO mi{sizeof(mi)};
            if (!GetMonitorInfoW((*it)->monitor, &mi)) {
                auto p = *it;
                releaseWorkArea(p);
                DestroyWindow(p->w);
                p->theme.free();
                delete p;
                it = panels.erase(it);
            } else
                ++it;
        }
        EnumDisplayMonitors(nullptr, nullptr, createPanel, 0);
        if (desktop)
            SetWindowPos(desktop, HWND_BOTTOM, GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                         GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN), SWP_NOACTIVATE);
    }
    if (m == EV_STATUS) {
        current = (int)a;
        tiled = (b & 1) != 0;
        ribbonMode = (b & 2) != 0; // the wheel then scrolls the ribbon instead of switching workspaces
        if (!tiled) { tilingOverlay.end(); tilingNotice.hide(); }
        if (!tiled) tilingFrame.hide();
    }
    if (m == EV_SPACES && occupiedSpaces != a) {
        occupiedSpaces = a;
        for (auto p : panels) InvalidateRect(p->w, nullptr, FALSE);
    }
    if (m == EV_STATUS) wallpapers.setSpace((int)a);
    if (m == EV_REFRESH || m == EV_STATUS)
        for (auto p : panels) refresh(p);
}
extern "C" __declspec(dllexport) BOOL Filter(MSG* message) {
    Activity active(host);
    return tilingNotice.filter(message);
}
extern "C" __declspec(dllexport) void Stop() {
    if(editing)setEditing(false);
    editorCard.destroy();
    Activity active(host);
    livePause.stop();
    wallpapers.stop();
    tilingGroups.destroy();
    tilingOverlay.destroy();
    tilingNotice.destroy();
    tilingFrame.destroy();
    for (auto p : panels) {
        releaseWorkArea(p);
        DestroyWindow(p->w);
        p->theme.free();
        delete p;
    }
    panels.clear();
    taskNotifications.clear();
    applicationFront.clear();
    if (desktop) DestroyWindow(desktop);
    UnregisterClassW(L"NotNow.Panel", GetModuleHandleW(nullptr));
    UnregisterClassW(L"Progman", GetModuleHandleW(nullptr));
    UnregisterClassW(L"WorkerW", GetModuleHandleW(nullptr));
    desktopTheme.free();
    desktopDpi = 0;
    device.reset();
    device.failed = false;
}
