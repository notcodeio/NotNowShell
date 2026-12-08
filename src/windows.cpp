#include "common.hpp"
#include <optional>
#include "config_transaction.hpp"
#include <atomic>
#include <unordered_map>
#include "layout.hpp"
#include "motion.hpp"
#include "vsync.hpp"
#include "frame_bounds.hpp"
#include "foreground_context.hpp"
#include "rules_store.hpp"
#include "scratchpad.hpp"
#include "window_reason.hpp"
#include "game.hpp"
#include "panel_layout.hpp"
#include "tiling_tree.hpp"
#include "monitor_identity.hpp"
#include "tiling_routing.hpp"
#include "tiling_group_ui_types.hpp"
#include "panel_autohide.hpp"
#include "window_effects.hpp"
#include "window_cloak.hpp"
#include "tiling_compat_rules.hpp"
#include "layout_conflict.hpp"
#include <thread>
MODULE_ABI_EXPORT
struct Client {
    HWND w;
    DWORD pid;
    int space;
    bool floating, hidden;
    WINDOWPLACEMENT original;
    HMONITOR monitorOverride = nullptr;
    ULONGLONG hiddenAt = 0;
    // Hidden for another workspace: our SW_HIDE requests whose EVENT_OBJECT_HIDE has not come back yet (they expire after 5 s),
    // and whether a hide that was not ours came meanwhile: its application closed it to the tray, so it is not shown on return.
    int ownHides = 0;
    ULONGLONG ownHideAt = 0;
    bool appHidden = false;
    POINT minimumTrack{};
    UINT minimumDpi = 0;
    ULONGLONG minimumChecked = 0;
    bool overlapping = false;
    tiletree::WindowId generation = 0;
    bool smartFloating = false;
    int deferReason = 0;
    unsigned deferEpoch = 0;
    RECT expectedBounds{};
    ULONGLONG positionedAt = 0;
    unsigned positionAttempts = 0;
    // The tiler has placed this window in a tile at least once. A later maximize is then the user's: the window stays
    // maximized over the other tiles (its slot is kept) and is fitted under the panel once (`zoomFitted`).
    bool placed = false, zoomFitted = false;
    std::wstring preferredMonitor;
    bool monitorMovePending = false;
    tiletree::WindowId insertionAnchor = 0;
    bool ribbonParked = false, ribbonFailed = false;
    int ribbonGoal = 0, ribbonWidthDip = 0;
    unsigned ribbonAttempts = 0;
    ULONGLONG ribbonAt = 0;
    layout::Size ribbonMinimumDip{0, 0};
    bool ribbonRestorePending = false, ribbonRestoreReveal = false;
    ULONGLONG ribbonForegroundAt = 0; // since when the window to park has been in the foreground
    // Pinned: floating and topmost on every workspace (TogglePin, `pin=1` in a rule). The flags remember what to restore.
    bool pinned = false, wasFloating = false, wasTopmost = false;
    int scratchpad = 0; // 1-based index of the scratchpad this window is, else 0
    int floatSource = whyhere::SourceNone; // why `floating` is on (window_reason.hpp), for "Why is this window here?"
    bool isGame = false;
    std::wstring ruleName;                 // the rule that acted when the window appeared
    std::wstring ruleStamp;                // its values then (ruleStamp()): a changed rule acts again on open windows
    RECT motionQueued{};
    bool motionPending = false; // at most one intermediate async placement outstanding in the application's thread
    int motionSkips = 0;          // ticks in a row that skipped this window because its last placement was not applied yet
    bool motionSizeFirst = false; // it cannot keep up with a resize every frame: this glide gives it the final size once and only moves it
    framebounds::Cache frameInsets;
    bool nativeMaximized = false;
    RECT restoreTarget{};
    bool restoreTargetWritten = false;
    // A window that answers a placement with a size of its own (a WinForms window snapping to its grid: 1 px off, seen 26
    // times in a row in the owner's log, 11.11.2026) is not asked again for the same place while it stays there.
    RECT refusedTarget{}, refusedOuter{};
    HMONITOR lastTiledMonitor = nullptr;
    ULONGLONG adoptedAt = 0;
    bool userToggledFloat = false;
    bool autoCompatFloat = false;
    std::wstring compatTitle;
};
static Host host;
static HWND sink;
static foregroundcontext::State applicationFront;
static std::vector<Client> clients;
static int current = 0, spaces = 5, gap = 10, ratio = 58;
static bool tiling = true, arranging = false;
static bool smartTiling = false;
static bool configuredOnce = false;
struct ConflictWorker { // looks at the running programs once; Stop() joins it, the destructor only covers a host that never calls Stop
    std::thread thread;
    ~ConflictWorker() { if (thread.joinable()) thread.join(); }
    bool joinable() const { return thread.joinable(); }
    void join() { thread.join(); }
    ConflictWorker& operator=(std::thread&& other) { thread = std::move(other); return *this; }
};
static ConflictWorker conflictWorker;
static unsigned displayEpoch = 1; // bumped when monitors or the work area change; deferred windows get another chance
static bool ribbonTiling = false;
static bool groupTiling = false;
static bool groupsPublished = false;
static int ribbonPercent = 45;
static bool ribbonCenter = false;
static tiletree::WindowId nextGeneration = 0;
static int smartMinimumWidth = 320, smartMinimumHeight = 200;
static std::wstring smartInsertion = L"auto";
static int minimumQueries = 0, legacyQueries = 0;
static bool minimumPending = false;
static bool minimumInitialOnly = false;
static std::wstring floatClasses;
// Cached panel geometry; read from the INI only in configure().
static bool panelEnabled = true;
static panel::Edge panelEdge = panel::Edge::Top;
static int panelHeight = 42, panelMargin = 8;
static autohide::Mode panelAutoHide = autohide::Mode::Off; // [appearance] panelAutoHide: "always" reserves no band
static std::vector<std::wstring> panelOffMonitors; // [appearance] panelOffMonitors: monitors without a bar, no band there (panel_layout.hpp)
static bool panelOwnsWorkArea = false;
static std::wstring includeProcesses, excludeProcesses;
// Game mode: windows of processes started by game launchers float by default.
static bool gameFloat = true;
static bool autoMinimizeGames = false; // off by default (owner, 11.11.2026): a game that loses the focus stays behind the windows and keeps playing, as in Windows
static std::wstring gameLaunchers, gameHelpers;
static game::Table processes;
static bool processesFresh = false;
static std::vector<rules::Rule> windowRules;
static std::vector<HMONITOR> monitors;
static monitorid::Registry monitorRegistry;
// One scratchpad: a command that opens a window which one key shows (centred, floating, topmost) and hides again.
struct Pad {
    std::wstring command, process = L"*", cls = L"*"; // [scratchpad] command=, process=, class= (which new window is ours)
    int widthPercent = 70, heightPercent = 60;
    HWND window = nullptr;
    DWORD pid = 0;
    bool shown = false;
    bool launching = false;
    ULONGLONG deadline = 0;
    std::vector<HWND> before; // windows that existed when the command started: the new one is not among them
    bool placed = false;      // the user moved or resized it: that geometry wins over width/height
    scratchpad::Fraction part;
};
static Pad pads[scratchpad::Count];
static layout::Mode mode = layout::Mode::Master;
// [windows] layoutRules: with rules the layout of a monitor follows the number of its windows (layout.hpp); `shownMode` is what the
// monitor tiled last, and drags and previews work with it. Without rules it is the layout in force.
static std::vector<layout::Rule> layoutRules;
static layout::Mode shownMode = layout::Mode::Master;
static layout::Mode activeMode() { return layoutRules.empty() ? mode : shownMode; }
static bool mouseFollowsFocus = false; // [windows] mouseFollowsFocus=1: after a focus shortcut the pointer moves into that window
static bool focusFollowsMouse = false; // [windows] focusFollowsMouse=1: hovering over a managed window focuses it after a brief dwell
static bool mouseDragEnabled = true;   // [windows] mouseDrag=1: Mod+Left moves / Mod+Right resizes anywhere inside a tile
constexpr UINT_PTR MouseFollowTimer = 14;
constexpr UINT_PTR HoverFocusTimer = 15;
static ULONGLONG suppressHoverUntil = 0;
static HWND dragging = nullptr;
static ULONGLONG dragStartedAt = 0;
static RECT dragBefore{};
static RECT visibleDragBefore{};
static HMONITOR dragMonitor = nullptr;
static bool dragSplit = false;
static int dragRatioSnapshot = -1; // master share at press; -1 until a drag starts. A carry must put this back.
static int dragShareSnapshot = 0;
static bool liveResizing = false; // a frame of the live resize is being laid out: the dragged window takes part in the layout but is not moved
static bool liveResizeSession = false; // the border drag is in progress, from press to release
static bool liveNeighborsGhost = false; // every tiled neighbour on the drag monitor is covered by a plate
static bool liveUseNeighborGhosts = false; // live frame: move plates only; drop frame: real SetWindowPos
static bool dragHookDriven = false;
static COLORREF tilePlateColor = 0;
constexpr UINT_PTR ResizeTimer = 12;
static std::vector<int> gridColumns, gridRows; // grid and columns layouts: the user's column widths and row heights, per mille (empty = equal)
static bool dragWasMaximized = false;
static HMONITOR dragOverride = nullptr;
static std::wstring dragPreference;
static tiletree::WindowId dragGeneration = 0;
static HWND focused[9]{};
static HWND pendingFocus = nullptr;
static int focusAttempts = 0;
#include "mouse_drag.hpp"
namespace ribbon { inline void select(HWND window); }
namespace grouped { inline void select(HWND window, bool restoreMinimized = false); }
struct Client;
static Client* find(HWND w);
static HMONITOR monitorFor(Client& c);
static void focusWindow(HWND window) {
    if (ribbonTiling) ribbon::select(window);
    if (groupTiling) grouped::select(window);
    focused[current] = window;
    if (IsWindowVisible(window)) {
        activate(window);
        pendingFocus = nullptr;
        KillTimer(sink, 1);
    } else {
        pendingFocus = window;
        focusAttempts = 20;
        SetTimer(sink, 1, 25, nullptr);
    }
}
static UINT monitorDpi(HMONITOR monitor) {
    if (monitor) {
        using Fn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
        static auto fn = []() -> Fn {
            HMODULE mod = GetModuleHandleW(L"shcore.dll");
            if (!mod) mod = LoadLibraryW(L"shcore.dll");
            return mod ? (Fn)GetProcAddress(mod, "GetDpiForMonitor") : nullptr;
        }();
        UINT x = 0, y = 0;
        if (fn && SUCCEEDED(fn(monitor, 0, &x, &y)) && x) return x;
    }
    return GetDpiForSystem();
}
#include "windows_monitor_state.hpp"
static HMONITOR activeClassicMonitor() {
    HWND fg = GetForegroundWindow();
    if (fg)
        if (auto m = MonitorFromWindow(fg, MONITOR_DEFAULTTONULL)) return m;
    if (auto c = find(focused[current]))
        if (auto m = monitorFor(*c)) return m;
    return monitors.empty() ? nullptr : monitors.front();
}
static ClassicMonitorState& classicStateFor(HMONITOR monitor) {
    if (!monitor) monitor = activeClassicMonitor();
    auto key = monitor ? monitorRegistry.key(monitor) : std::wstring();
    return classicstate::stateFor(current, key, ratio, gridColumns, gridRows, mode);
}
static HMONITOR gameMonitorOnHost() {
    return host.window ? (HMONITOR)GetPropW(host.window, GameMonitorProperty) : nullptr;
}
static RECT workArea(HMONITOR monitor, UINT dpi) {
    MONITORINFO info{sizeof(info)};
    if (!GetMonitorInfoW(monitor, &info)) return {};
    auto area = info.rcWork;
    bool band = panelEnabled && autohide::reservesBand(panelAutoHide) && // an always-hidden panel floats over the tiles
                !panel::offMonitor(panelOffMonitors, monitorRegistry.key(monitor)); // "show the panel on this screen" is off
    if (host.shell || panelOwnsWorkArea) {
        area = info.rcMonitor;
        if (band) area = panel::without(area, MulDiv(panelHeight + 2 * panelMargin, dpi, 96), panelEdge);
    } else if (band) {
        // Next to Explorer the panel is an appbar, but with the tray takeover our own Shell_TrayWnd answers the
        // appbar messages (nobody), so the band is cut out here too: the intersection never counts it twice.
        auto cut = panel::without(info.rcMonitor, MulDiv(panelHeight + 2 * panelMargin, dpi, 96), panelEdge);
        area = {std::max(area.left, cut.left), std::max(area.top, cut.top), std::min(area.right, cut.right),
                std::min(area.bottom, cut.bottom)};
    }
    return area;
}
static RECT visibleTarget(Client& client,const RECT& outer,const RECT& visibleTarget) {
    auto style=GetWindowLongPtrW(client.w,GWL_STYLE),ex=GetWindowLongPtrW(client.w,GWL_EXSTYLE);
    auto dpi=GetDpiForWindow(client.w);
    if(!client.frameInsets.matches(style,ex,dpi)) {
        client.frameInsets.clear();
        RECT visible{};
        if(SUCCEEDED(DwmGetWindowAttribute(client.w,DWMWA_EXTENDED_FRAME_BOUNDS,&visible,sizeof(visible))))
            client.frameInsets.capture(outer,visible,style,ex,dpi);
    }
    return client.frameInsets.get().outside(visibleTarget);
}
static void updateRestoreTarget(Client& client, const RECT& visible) {
    auto style = GetWindowLongPtrW(client.w, GWL_STYLE), ex = GetWindowLongPtrW(client.w, GWL_EXSTYLE);
    RECT outer{};
    if (!client.frameInsets.normalTarget(visible, style, ex, GetDpiForWindow(client.w), outer)) return;
    auto monitor = MonitorFromWindow(client.w, MONITOR_DEFAULTTONEAREST);
    if (MonitorFromRect(&outer, MONITOR_DEFAULTTONEAREST) != monitor) return; // cross-display moves use the existing path
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(monitor, &mi)) return;
    auto normal = framebounds::workspacePosition(outer, mi.rcMonitor, mi.rcWork, (ex & WS_EX_TOOLWINDOW) != 0);
    if (client.restoreTargetWritten && EqualRect(&normal, &client.restoreTarget)) return;
    // At most one request for this goal in a maximize cycle, even if the application rejects/changes its placement.
    client.restoreTarget = normal;
    client.restoreTargetWritten = true;
    WINDOWPLACEMENT placement{sizeof(placement)};
    if (!GetWindowPlacement(client.w, &placement) || placement.showCmd != SW_SHOWMAXIMIZED ||
        EqualRect(&normal, &placement.rcNormalPosition)) return;
    placement.rcNormalPosition = normal;
    placement.flags |= WPF_ASYNCWINDOWPLACEMENT;
    // Preserve the state at delivery time: an async request must not re-maximize a window the user just restored.
    placement.showCmd = SW_SHOWNA;
    if (!SetWindowPlacement(client.w, &placement)) startupLog(host, L"Tiling: could not update the native restore target.");
}
// Already tiled windows keep native maximize; new windows that opened maximized follow the initial-tiling rule.
// The next tile is stored in Windows' normal placement, so Restore needs no second animation after a layout change.
static bool keepUserMaximized(Client& client, const RECT& nextTile) {
    if (!client.placed || !IsZoomed(client.w)) return false;
    if (!client.nativeMaximized) client.restoreTargetWritten = false;
    client.nativeMaximized = true;
    updateRestoreTarget(client, nextTile);
    client.positionAttempts = 0;
    client.positionedAt = 0;
    // Native maximize/restore owns its animation and normal placement. Auto-hide modes keep a fixed full work area;
    // only the panel moves, so there is no restore-to-monitor followed by another maximize/tile pass.
    if (panelAutoHide != autohide::Mode::Off) return true;
    if (client.zoomFitted) return true;
    client.zoomFitted = true;
    auto monitor = MonitorFromWindow(client.w, MONITOR_DEFAULTTONEAREST);
    auto area = workArea(monitor, monitorDpi(monitor));
    RECT outer{}, visible{};
    if (!GetWindowRect(client.w, &outer)) return true;
    visible = outer;
    DwmGetWindowAttribute(client.w, DWMWA_EXTENDED_FRAME_BOUNDS, &visible, sizeof(visible));
    RECT inside{};
    if (IntersectRect(&inside, &visible, &area) && EqualRect(&inside, &visible)) return true; // already clear of the panel
    // The visible frame goes to the area; the invisible resize borders of a maximized window stay outside it.
    SetWindowPos(client.w, nullptr, area.left - (visible.left - outer.left), area.top - (visible.top - outer.top),
                 (area.right - area.left) + (outer.right - outer.left) - (visible.right - visible.left),
                 (area.bottom - area.top) + (outer.bottom - outer.top) - (visible.bottom - visible.top),
                 SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
    return true;
}
static void persistMode() {
    const wchar_t* names[] = {L"master", L"grid", L"columns", L"monocle"};
    if (!writeConfigValue(host.config, L"windows", L"layout", groupTiling ? L"groups" : ribbonTiling ? L"ribbon" : smartTiling ? L"smart" : names[(int)mode]))
        startupLog(host, L"Failed to save layout.");
}
static void setRatio(int value, HMONITOR monitor = nullptr) {
    int clamped = std::clamp(value, 20, 80);
    HMONITOR target = monitor ? monitor : activeClassicMonitor();
    auto& cs = classicStateFor(target);
    cs.ratio = clamped;
    cs.masterShare = clamped * 100;
    if (!monitor || target == activeClassicMonitor() || monitors.size() <= 1) ratio = clamped;
    auto text = std::to_wstring(ratio);
    if (!writeConfigValue(host.config, L"windows", L"masterPercent", text.c_str()))
        startupLog(host, L"Failed to save masterPercent; current ratio remains active until reload.");
}
static BOOL CALLBACK listMonitor(HMONITOR m, HDC, LPRECT, LPARAM) {
    monitors.push_back(m);
    return TRUE;
}
static void loadRules() { windowRules = rules::load(host.config, spaces); }
static std::wstring processName(DWORD pid) {
    std::wstring process;
    auto handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (handle) {
        wchar_t path[32768];
        DWORD len = 32768;
        if (QueryFullProcessImageNameW(handle, 0, path, &len)) {
            process = path;
            auto slash = process.find_last_of(L"\\/");
            if (slash != std::wstring::npos) process = process.substr(slash + 1);
        }
        CloseHandle(handle);
    }
    return process;
}
// Another layout program next to ours makes windows jump. One look, off the interface thread (a process snapshot can take a
// moment); the answer comes back as a tiling notice: reason 16, the program's number + 1 in the packet's upper part.
static void checkLayoutConflict() {
    if (conflictWorker.joinable()) conflictWorker.join(); // an earlier look is long over (it ends right after the snapshot)
    auto quiet = ini(host.config, L"windows", layoutconflict::QuietKey);
    HWND target = host.window;
    conflictWorker = std::thread([quiet, target] {
        int found = layoutconflict::find(layoutconflict::runningNames(), quiet);
        if (found >= 0) PostMessageW(target, EV_TILING_NOTICE, ((WPARAM)(found + 1) << 8) | 16, 0);
    });
}
static bool inScope(const std::wstring& process) {
    return (includeProcesses.empty() || matchesProcessList(includeProcesses, process)) &&
           (excludeProcesses.empty() || !matchesProcessList(excludeProcesses, process));
}
static const rules::Rule* ruleFor(HWND w, const std::wstring& process) {
    wchar_t cls[256]{};
    GetClassNameW(w, cls, 256);
    // The title is only read when some rule asks for it: a hung window answers WM_GETTEXT slowly.
    std::wstring text;
    bool wantTitle = std::any_of(windowRules.begin(), windowRules.end(), [](const auto& rule) { return rule.title != L"*"; });
    if (wantTitle) text = title(w);
    auto index = rules::firstMatch(windowRules, process, cls, text);
    return index < 0 ? nullptr : &windowRules[index];
}
static bool isDialogClass(HWND w) {
    wchar_t cls[64]{};
    return GetClassNameW(w, cls, 64) && !wcscmp(cls, L"#32770");
}
static bool excluded(HWND w) {
    wchar_t cls[128];
    GetClassNameW(w, cls, 128);
    if (!wcscmp(cls, L"#32770")) return true; // native dialogs and NSIS/installer wizards keep their own size and layout
    if (!wcscmp(cls, L"NotNow.Onboarding")) return true; // the guide: floats until its "Start tiling" button puts it into the layout
    if (!wcscmp(cls, L"NotNow.Keys")) return true; // the on-screen keyboard: always floating (it is an ordinary window while minimized, so the panel lists it)
    auto list = L";" + floatClasses + L";";
    return list.find(L";" + std::wstring(cls) + L";") != std::wstring::npos;
}
static compat::Decision compatDecisionFor(HWND w, LONG_PTR style) {
    wchar_t cls[128]{};
    GetClassNameW(w, cls, 128);
    return compat::classify(cls, title(w).c_str(), style, GetWindowLongPtrW(w, GWL_EXSTYLE), GetWindow(w, GW_OWNER) != nullptr);
}
static bool valid(const Client& c) {
    DWORD pid = 0;
    GetWindowThreadProcessId(c.w, &pid);
    return IsWindow(c.w) && pid == c.pid &&
           (!c.generation || (tiletree::WindowId)(UINT_PTR)GetPropW(c.w, L"NotNow.Generation") == c.generation);
}
static bool assignGeneration(Client& client) {
    if (client.generation) return valid(client);
    auto generation = ++nextGeneration;
    if (!generation) generation = ++nextGeneration;
    if (!SetPropW(client.w, L"NotNow.Generation", (HANDLE)(UINT_PTR)generation)) return false;
    client.generation = generation;
    return true;
}
static Client* find(HWND w) {
    for (auto& c : clients)
        if (c.w == w && valid(c)) return &c;
    return nullptr;
}
static bool isGame(Client& c) {
    if (c.isGame || c.floatSource == whyhere::SourceGame) return true;
    if (borderlessFullscreen(c.w) && !keepHooksProcess(c.pid) && !shellSurfaceProcess(c.pid)) {
        c.isGame = true;
        return true;
    }
    return false;
}
static bool isGame(const Client& c) {
    if (c.isGame || c.floatSource == whyhere::SourceGame) return true;
    if (borderlessFullscreen(c.w) && !keepHooksProcess(c.pid) && !shellSurfaceProcess(c.pid)) return true;
    return false;
}
// Window effects (window_effects.hpp): corner style and see-through windows not in front, on every managed window.
static effects::Settings windowEffects;
static effects::Worker effectsWorker;
// The window's rectangle reaches every edge of its monitor (whatever its caption style says).
static bool coversWholeMonitor(HWND w) {
    RECT bounds{};
    MONITORINFO monitor{sizeof(monitor)};
    if (IsIconic(w) || !GetWindowRect(w, &bounds) || !GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &monitor)) return false;
    return bounds.left <= monitor.rcMonitor.left && bounds.top <= monitor.rcMonitor.top && bounds.right >= monitor.rcMonitor.right &&
           bounds.bottom >= monitor.rcMonitor.bottom;
}
static void paintEffects() {
    if (!windowEffects.any() && effectsWorker.idle()) return;
    auto front = GetForegroundWindow();
    wchar_t frontClass[64]{};
    if (front) GetClassNameW(front, frontClass, 64);
    auto frontRoot = front ? GetAncestor(front, GA_ROOTOWNER) : nullptr;
    // Our panel, a menu or the launcher in front (not a managed window): the windows keep their look.
    if (!wcsncmp(frontClass, L"NotNow.", 7) && !find(front) && !find(frontRoot)) return;
    for (auto& c : clients) {
        if (!valid(c)) continue;
        effects::Facts facts;
        facts.active = c.w == front || c.w == frontRoot;
        auto style = GetWindowLongPtrW(c.w, GWL_EXSTYLE);
        facts.layeredByApp = (style & WS_EX_LAYERED) && !((UINT_PTR)GetPropW(c.w, effects::MarkProp) & effects::MarkLayer);
        facts.noRedirection = (style & WS_EX_NOREDIRECTIONBITMAP) != 0;
        facts.game = c.floatSource == whyhere::SourceGame;
        facts.fullscreen = borderlessFullscreen(c.w) || coversWholeMonitor(c.w); // a game window may still carry a caption style
        HMONITOR gm = gameMonitorOnHost();
        facts.borderAllowed = tiling && !c.floating && !c.smartFloating && !c.scratchpad &&
                              !IsZoomed(c.w) && !GetPropW(host.window, GameProperty) && (!gm || monitorFor(c) != gm);
        effectsWorker.want(c.w, effects::want(windowEffects, facts));
    }
    effectsWorker.release([](HWND window) { return find(window) != nullptr; });
}
// A window that appears without taking focus (a tray tool's popup, a background updater) is not tiled at once: it is
// often gone in seconds, and tiling it and then untiling it would resize and repaint every other window twice.
static std::unordered_map<HWND, ULONGLONG> firstSeen;
static bool scanStarted = false, graceWaiting = false;
static ULONGLONG UnfocusedGraceMs = 4000; // [windows] unfocusedGraceMs; 0 tiles new windows at once
// Moves a window so that its visible frame (without the invisible DWM resize borders) is `box`. Asynchronous: the target
// may belong to a hung thread. `after` = HWND_TOPMOST etc. changes the z-order in the same call.
static void moveVisible(HWND w, const scratchpad::Box& box, HWND after = nullptr, UINT flags = 0) {
    RECT outer{}, visible{};
    GetWindowRect(w, &outer);
    visible = outer;
    DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &visible, sizeof(visible));
    int x = box.x - (visible.left - outer.left), y = box.y - (visible.top - outer.top);
    int width = box.w + (outer.right - outer.left) - (visible.right - visible.left),
        height = box.h + (outer.bottom - outer.top) - (visible.bottom - visible.top);
    SetWindowPos(w, after, x, y, width, height, SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS | (after ? 0 : SWP_NOZORDER) | flags);
}
static scratchpad::Box boxOf(const RECT& r) { return {r.left, r.top, r.right - r.left, r.bottom - r.top}; }
// Size a floating window to a share of its monitor's work area and centre it (rule `width=` / `height=`); a share of 0
// keeps that dimension.
static void sizeFloating(Client& client, int widthPercent, int heightPercent) {
    if (!widthPercent && !heightPercent) return;
    auto monitor = client.monitorOverride ? client.monitorOverride : MonitorFromWindow(client.w, MONITOR_DEFAULTTONEAREST);
    auto area = boxOf(workArea(monitor, monitorDpi(monitor)));
    RECT visible{};
    if (FAILED(DwmGetWindowAttribute(client.w, DWMWA_EXTENDED_FRAME_BOUNDS, &visible, sizeof(visible)))) GetWindowRect(client.w, &visible);
    auto box = boxOf(visible);
    if (widthPercent) box.w = std::min(area.w, area.w * std::max(10, widthPercent) / 100);
    if (heightPercent) box.h = std::min(area.h, area.h * std::max(10, heightPercent) / 100);
    box.x = area.x + (area.w - box.w) / 2;
    box.y = area.y + (area.h - box.h) / 2;
    moveVisible(client.w, box);
}
static void resetPlacement(Client& cl) {
    cl.smartFloating = false;
    cl.positionAttempts = 0;
    cl.positionedAt = 0;
    cl.ribbonFailed = false;
    if (!cl.ribbonParked) cl.ribbonGoal = 0;
    cl.ribbonAt = 0;
    cl.monitorMovePending = smartTiling && !cl.floating;
    cl.minimumChecked = 0;
}
// Windows that must never be pinned or turned into a scratchpad: the desktop, the taskbars and our own windows.
static bool pinnable(HWND w) {
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (!IsWindow(w) || pid == GetCurrentProcessId()) return false;
    wchar_t cls[128]{};
    GetClassNameW(w, cls, 128);
    return wcscmp(cls, L"Progman") && wcscmp(cls, L"WorkerW") && wcscmp(cls, L"Shell_TrayWnd") &&
           wcscmp(cls, L"Shell_SecondaryTrayWnd") && wcsncmp(cls, L"NotNow Shell.", std::size(L"NotNow Shell.") - 1);
}
// A window of an elevated program (or one whose process cannot be queried at all) is out of reach for a shell that is not
// elevated: Windows refuses its properties and z-order changes. Quick: two handle calls, no window message.
static bool outOfReach(HWND w) {
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (!pid) return false;
    auto elevated = [](HANDLE process) {
        HANDLE token = nullptr;
        TOKEN_ELEVATION value{};
        DWORD size = 0;
        bool yes = OpenProcessToken(process, TOKEN_QUERY, &token) && GetTokenInformation(token, TokenElevation, &value, sizeof(value), &size) && value.TokenIsElevated;
        if (token) CloseHandle(token);
        return yes;
    };
    if (elevated(GetCurrentProcess())) return false;
    auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return true; // access denied: a higher integrity level
    bool high = elevated(process);
    if (!high) { // the token of an elevated process often cannot be opened at all: that is the same answer
        HANDLE token = nullptr;
        high = !OpenProcessToken(process, TOKEN_QUERY, &token);
        if (token) CloseHandle(token);
    }
    CloseHandle(process);
    return high;
}
static void setPinned(Client& cl, bool on) {
    if (cl.pinned == on || cl.scratchpad || (on && !pinnable(cl.w))) return;
    cl.pinned = on;
    if (on) {
        cl.wasTopmost = (GetWindowLongPtrW(cl.w, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
        cl.wasFloating = cl.floating;
        cl.floating = true;
        SetPropW(cl.w, L"NotNow.Pinned", (HANDLE)(UINT_PTR)GetCurrentProcessId());
        // Whoever restores the window after a crash (recovery.hpp) takes it off the top only if it was not there before.
        if (!cl.wasTopmost) SetPropW(cl.w, L"NotNow.PinTop", (HANDLE)(UINT_PTR)GetCurrentProcessId());
        SetWindowPos(cl.w, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
    } else {
        cl.floating = cl.wasFloating;
        cl.space = current; // the window stays where the user is
        RemovePropW(cl.w, L"NotNow.Pinned");
        RemovePropW(cl.w, L"NotNow.PinTop");
        if (!cl.wasTopmost)
            SetWindowPos(cl.w, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
    }
    resetPlacement(cl);
}
static std::wstring ruleStamp(const rules::Rule& rule) {
    return rule.name + L"|" + std::to_wstring(rule.floating) + L"|" + std::to_wstring(rule.workspace) + L"|" + std::to_wstring(rule.monitor) + L"|" +
           rule.monitorKey + L"|" + std::to_wstring(rule.width) + L"x" + std::to_wstring(rule.height) + L"|" + (rule.pin ? L"pin" : L"");
}
// What a rule does to a managed window (also called for a window that was already open when the rule appeared or changed).
static void applyRule(Client& client, const rules::Rule& rule) {
    client.ruleName = rule.name;
    client.ruleStamp = ruleStamp(rule);
    if (rule.floating >= 0) {
        client.floating = rule.floating != 0;
        client.floatSource = client.floating ? whyhere::SourceRule : whyhere::SourceNone;
        client.autoCompatFloat = false;
    }
    if (rule.workspace > 0) client.space = std::min(rule.workspace, spaces) - 1;
    HMONITOR ruleMonitor = !rule.monitorKey.empty() ? monitorRegistry.resolve(rule.monitorKey) : nullptr;
    if (!ruleMonitor && rule.monitor > 0 && rule.monitor <= (int)monitors.size()) ruleMonitor = monitors[rule.monitor - 1];
    if (ruleMonitor) {
        client.monitorOverride = ruleMonitor;
        client.preferredMonitor = !rule.monitorKey.empty() ? rule.monitorKey : monitorRegistry.key(ruleMonitor);
        client.monitorMovePending = true;
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(ruleMonitor, &mi);
        SetWindowPos(client.w, nullptr, mi.rcWork.left + gap, mi.rcWork.top + gap, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
    }
    if (rule.pin) setPinned(client, true);
    if (client.floating) sizeFloating(client, rule.width, rule.height);
}
// Starts managing a window. `forced` (a scratchpad claiming its window) ignores the process scope and the rules.
static Client* adopt(HWND w, bool forced = false) {
    if (!forced && (isDialogClass(w) || outOfReach(w))) return nullptr; // native dialogs/installers and elevated windows are left to Windows
    DWORD pid;
    GetWindowThreadProcessId(w, &pid);
    WINDOWPLACEMENT p{sizeof(p)};
    GetWindowPlacement(w, &p);
    std::wstring process;
    if (!windowRules.empty() || !includeProcesses.empty() || !excludeProcesses.empty()) process = processName(pid);
    if (!forced && !inScope(process)) return nullptr;
    auto rule = forced ? nullptr : ruleFor(w, process);
    if (rule && rule->ignore) return nullptr; // not managed at all: no property, no tiling, nothing is moved
    auto style = GetWindowLongPtrW(w, GWL_STYLE);
    // A non-elevated shell cannot safely manage elevated windows.
    if (!SetPropW(w, L"NotNow.Managed", (HANDLE)(UINT_PTR)GetCurrentProcessId())) return nullptr;
    remember(w, p);
    bool byExcluded = excluded(w);
    bool byFrame = !(style & WS_THICKFRAME);
    auto compatDecision = forced ? compat::Decision{} : compatDecisionFor(w, style);
    Client client{w, pid, current, byExcluded || byFrame || compatDecision.floating, false, p};
    client.adoptedAt = GetTickCount64();
    client.compatTitle = title(w);
    if (byExcluded) client.floatSource = whyhere::SourceClass;
    else if (byFrame || compatDecision.whySourceFrame()) client.floatSource = whyhere::SourceFrame;
    else if (compatDecision.floating) {
        client.floatSource = whyhere::SourceClass;
        client.autoCompatFloat = true;
    }
    if (!assignGeneration(client)) {
        forget(w);
        return nullptr;
    }
    if (!processesFresh) {
        processes = game::snapshot();
        processesFresh = true;
    }
    if (game::launchedBy(pid, processes, gameLaunchers, gameHelpers, GetCurrentProcessId())) {
        client.isGame = true;
        if (gameFloat) {
            client.floating = true;
            client.floatSource = whyhere::SourceGame;
        }
    }
    if (rule) applyRule(client, *rule);
    if (auto anchor = find(focused[client.space])) client.insertionAnchor = anchor->generation;
    clients.push_back(client);
    return &clients.back();
}
static BOOL CALLBACK discover(HWND w, LPARAM) {
    if (!appWindow(w) || find(w)) return TRUE;
    if (scanStarted && w != GetForegroundWindow()) {
        auto now = GetTickCount64();
        auto seen = firstSeen.emplace(w, now).first->second;
        if (now - seen < UnfocusedGraceMs) {
            graceWaiting = true;
            return TRUE;
        }
    }
    adopt(w);
    return TRUE;
}
// Also re-hides windows that their application showed again while they belong
// to another workspace (notifications, "restore from tray").
// Diagnostics for screen flashes: timestamped window actions in the startup log.
static void trace(const wchar_t* what, HWND w) {
    wchar_t cls[64]{};
    GetClassNameW(w, cls, 64);
    auto line = std::wstring(what) + L" " + cls + L" t=" + stamp();
    startupLog(host, line.c_str());
}
static void hide(Client& c) {
    if (!IsWindowVisible(c.w) || GetPropW(c.w, cloak::WorkspaceMark)) return;
    if (!isGame(c) && borderlessFullscreen(c.w)) return; // a video keeps its screen whatever workspace is shown
    if (!c.hidden) {
        SetPropW(c.w, L"NotNow.Hidden", (HANDLE)(UINT_PTR)GetCurrentProcessId());
        c.hiddenAt = GetTickCount64();
    } else if (c.appHidden) // its application showed it again (restore from the tray): it is ours to hide and show again
        SetPropW(c.w, L"NotNow.Hidden", (HANDLE)(UINT_PTR)GetCurrentProcessId());
    c.appHidden = false;
    trace(L"win hide", c.w);
    if (autoMinimizeGames && isGame(c)) {
        ++c.ownHides;
        c.ownHideAt = GetTickCount64();
        ShowWindowAsync(c.w, SW_MINIMIZE);
        ShowWindowAsync(c.w, SW_HIDE);
        cloak::sharedSession().noteSwHide(false);
        c.hidden = true;
        return;
    }
    bool triedCloak = false;
    if (!GetPropW(c.w, cloak::MotionMark)) {
        if (GetPropW(c.w, cloak::ParkedMark)) {
            SetPropW(c.w, cloak::WorkspaceMark, (HANDLE)(UINT_PTR)GetCurrentProcessId());
            c.hidden = true;
            return;
        }
        triedCloak = true;
        auto pid = (HANDLE)(UINT_PTR)GetCurrentProcessId();
        bool shelled = SetPropW(c.w, cloak::WorkspaceMark, pid) && cloak::shell(c.w, true);
        if (shelled && cloak::cloakedNow(c.w)) {
            c.hidden = true;
            return;
        }
        if (shelled) cloak::shell(c.w, false);
        RemovePropW(c.w, cloak::WorkspaceMark);
    }
    ++c.ownHides;
    c.ownHideAt = GetTickCount64();
    ShowWindowAsync(c.w, SW_HIDE);
    cloak::sharedSession().noteSwHide(triedCloak);
    c.hidden = true;
}
// EV_HIDDEN: a window hidden for another workspace got hidden. Our own SW_HIDE comes back as such an event; any other is its
// application hiding it (closed to the tray while the user was on another workspace). Shown from outside on return, such a
// window stays blank (a Qt window like Radmin VPN believes it is hidden; owner, 6.11.2026), so it is left hidden then, and
// `NotNow.Hidden` goes at once: the panel stops listing it on that workspace and crash recovery does not show it either.
static void hiddenEvent(Client& c) {
    if (!c.hidden || c.appHidden) return;
    if (c.ownHides > 0 && GetTickCount64() - c.ownHideAt < 5000) {
        --c.ownHides;
        return;
    }
    c.ownHides = 0;
    if (IsWindowVisible(c.w)) return; // shown again since: refresh() looks at it
    c.appHidden = true;
    cloak::uncloakWindow(c.w, cloak::WorkspaceMark);
    RemovePropW(c.w, L"NotNow.Hidden");
    trace(L"win hidden by its application", c.w);
}
// A window of another workspace the user brought to the foreground (Alt+Tab to a window that stays visible, a click on its
// notification, an application that raised itself) is not dragged here: workspace switching stays with the user (panel, keys).
// The delay keeps a window whose asynchronous hide is still pending from being taken for one the user asked for.
static HWND followTarget = nullptr;
static bool reclaimed(Client& c) {
    if (!c.hidden || !IsWindowVisible(c.w) || GetForegroundWindow() != c.w) return false;
    if (GetTickCount64() - c.hiddenAt < 750) return false;
    if (c.space == current) { // hidden on this very workspace: nothing to switch to, it is simply shown again
        cloak::uncloakWindow(c.w, cloak::WorkspaceMark);
        RemovePropW(c.w, L"NotNow.Hidden");
        c.hidden = false;
        return true;
    }
    followTarget = c.w; // stays as it is (no hide, no flash); refresh() switches the workspace when it has finished
    return true;
}
static void show(Client& c) {
    if (c.hidden) {
        if (c.appHidden && !IsWindowVisible(c.w)) trace(L"win stays hidden (its application hid it)", c.w);
        else {
            trace(L"win show", c.w);
            bool wasCloaked = GetPropW(c.w, cloak::WorkspaceMark) != nullptr;
            if (wasCloaked) cloak::uncloakWindow(c.w, cloak::WorkspaceMark);
            // Always balance an earlier async SW_HIDE even if IsWindowVisible has not flipped yet.
            if (isGame(c)) ShowWindowAsync(c.w, SW_RESTORE);
            else if (!wasCloaked || !IsWindowVisible(c.w)) {
                ShowWindowAsync(c.w, SW_SHOWNA);
                cloak::refreshNoRedirection(c.w);
            }
        }
        RemovePropW(c.w, L"NotNow.Hidden");
        c.hidden = false;
        c.appHidden = false;
        c.ownHides = 0;
    }
}
// Gives a window back as it was before tiling (exit, an `ignore` rule, a process taken out of scope). A window hidden by its
// own application (closed to the tray) rather than by a workspace switch gets its place back but stays hidden: shown from
// outside, a Qt window such as Radmin VPN stays blank, because it believes it is hidden (owner, 6.11.2026).
static void giveBack(Client& c) {
    bool hiddenByApp = (!c.hidden || c.appHidden) && !IsWindowVisible(c.w);
    show(c);
    auto placement = c.original;
    if (hiddenByApp) placement.showCmd = SW_HIDE;
    restorePlacement(c.w, placement);
}
static HMONITOR monitorFor(Client& c) {
    if (smartTiling && !c.preferredMonitor.empty()) {
        auto preferred = monitorRegistry.resolve(c.preferredMonitor);
        c.monitorOverride = preferred;
        if (preferred) return preferred;
    }
    MONITORINFO info{sizeof(info)};
    if (c.monitorOverride && !GetMonitorInfoW(c.monitorOverride, &info)) c.monitorOverride = nullptr;
    return c.monitorOverride ? c.monitorOverride : MonitorFromWindow(c.w, MONITOR_DEFAULTTONEAREST);
}
static layout::Size minimumSize(Client& client, UINT targetDpi) {
    UINT dpi = GetDpiForWindow(client.w);
    auto now = GetTickCount64();
    if (!client.minimumChecked || client.minimumDpi != targetDpi || (!liveResizing && now - client.minimumChecked >= 2000)) {
        bool adaptive = smartTiling || ribbonTiling || groupTiling;
        bool query = tiletree::queryMinimum(adaptive, minimumQueries, minimumInitialOnly,
                                            !client.minimumChecked, client.minimumDpi != targetDpi);
        if (adaptive && query) --minimumQueries;
        // The classic layouts used to ask every window every 2 s without a limit; a few slow windows could stall the UI.
        if (!adaptive && query) {
            if (legacyQueries >= 4) query = false;
            else ++legacyQueries;
        }
        if (!query && (!client.minimumChecked || client.minimumDpi != targetDpi)) minimumPending = true;
        MINMAXINFO limits{};
        limits.ptMinTrackSize = {GetSystemMetricsForDpi(SM_CXMINTRACK, dpi),
                                GetSystemMetricsForDpi(SM_CYMINTRACK, dpi)};
        DWORD_PTR reply = 0;
        if (query && !IsHungAppWindow(client.w) &&
            SendMessageTimeoutW(client.w, WM_GETMINMAXINFO, 0, (LPARAM)&limits,
                                SMTO_ABORTIFHUNG | SMTO_BLOCK, adaptive ? 8 : 20, &reply)) {
            client.minimumTrack = limits.ptMinTrackSize;
            if (dpi) {
                client.minimumTrack.x = MulDiv(client.minimumTrack.x, targetDpi, dpi);
                client.minimumTrack.y = MulDiv(client.minimumTrack.y, targetDpi, dpi);
            }
        } else if (!client.minimumChecked) {
            client.minimumTrack = {GetSystemMetricsForDpi(SM_CXMINTRACK, targetDpi),
                                   GetSystemMetricsForDpi(SM_CYMINTRACK, targetDpi)};
        } else if (client.minimumDpi && client.minimumDpi != targetDpi) {
            client.minimumTrack.x = MulDiv(client.minimumTrack.x, targetDpi, client.minimumDpi);
            client.minimumTrack.y = MulDiv(client.minimumTrack.y, targetDpi, client.minimumDpi);
        }
        client.minimumDpi = targetDpi;
        if (query) client.minimumChecked = now;
    }
    RECT outer{}, visible{};
    GetWindowRect(client.w, &outer);
    visible = outer;
    DwmGetWindowAttribute(client.w, DWMWA_EXTENDED_FRAME_BOUNDS, &visible, sizeof(visible));
    UINT shadowDpi = monitorDpi(MonitorFromWindow(client.w, MONITOR_DEFAULTTONEAREST));
    return {framebounds::visibleMinimumFromOuter(client.minimumTrack.x, outer.right - outer.left, visible.right - visible.left, shadowDpi ? shadowDpi : dpi, targetDpi),
            framebounds::visibleMinimumFromOuter(client.minimumTrack.y, outer.bottom - outer.top, visible.bottom - visible.top, shadowDpi ? shadowDpi : dpi, targetDpi)};
}
#include "windows_motion.hpp"
#include "windows_classic_nav.hpp"
#include "windows_scratchpad.hpp"
#include "windows_drag.hpp"
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == MSG_EXPLAIN_WINDOW) {
        if (b) explainWindow((HWND)a, *(whyhere::Facts*)b);
        return b != 0;
    }
    static HWND mdWindow = nullptr;
    static POINT mdStart{};
    static RECT mdRect{};
    static int mdMinW = 160, mdMinH = 120;
    static mousehook::ResizeEdges mdEdges{};
    if (m == mousehook::MessageWheel) {
        if (ribbonTiling && tiling) action(a ? FocusPrevious : FocusNext);
        return 0;
    }
    if (m == mousehook::MessageMove) {
        HWND target = mousehook::pendingWindow.exchange(nullptr);
        POINT pt{(short)LOWORD(b), (short)HIWORD(b)};
        auto client = target && IsWindow(target) ? find(target) : nullptr;
        if (tiling && client && client->space == current && !client->hidden && !isGame(*client) &&
            !smart::fullscreen(*client)) {
            SetForegroundWindow(target);
            PostMessageW(target, WM_SYSCOMMAND, SC_MOVE | 2, MAKELPARAM(pt.x, pt.y));
        }
        return 0;
    }
    if (m == mousehook::MessageResizeStart) {
        HWND target = mousehook::pendingWindow.exchange(nullptr);
        POINT pt{(short)LOWORD(b), (short)HIWORD(b)};
        auto client = target && IsWindow(target) ? find(target) : nullptr;
        if (!tiling || !client || client->floating || client->space != current || client->hidden ||
            isGame(*client) || smart::fullscreen(*client) || IsZoomed(target)) {
            mousehook::rightDragging.store(false, std::memory_order_relaxed);
            dragHookDriven = false;
            return 0;
        }
        GetWindowRect(target, &mdRect);
        RECT vis = mdRect;
        DwmGetWindowAttribute(target, DWMWA_EXTENDED_FRAME_BOUNDS, &vis, sizeof(vis));
        UINT dpi = monitorDpi(MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST));
        auto minSz = minimumSize(*client, dpi);
        mdMinW = std::max<int>(MulDiv(160, dpi, 96), minSz.w + ((mdRect.right - mdRect.left) - (vis.right - vis.left)));
        mdMinH = std::max<int>(MulDiv(120, dpi, 96), minSz.h + ((mdRect.bottom - mdRect.top) - (vis.bottom - vis.top)));
        mdWindow = target;
        mdStart = pt;
        mdEdges = mousehook::resizeEdgesForPoint(mdRect, pt);
        dragHookDriven = true;
        SetForegroundWindow(target);
        dragEvent(EVENT_SYSTEM_MOVESIZESTART, target);
        return 0;
    }
    if (m == mousehook::MessageResizeMove) {
        MSG newer{};
        while (PeekMessageW(&newer, w, mousehook::MessageResizeMove, mousehook::MessageResizeMove, PM_REMOVE)) b = newer.lParam;
        if (mdWindow && IsWindow(mdWindow)) {
            POINT pt{(short)LOWORD(b), (short)HIWORD(b)};
            RECT next = mousehook::applyResizeDelta(mdRect, mdEdges, pt.x - mdStart.x, pt.y - mdStart.y, mdMinW, mdMinH);
            SetWindowPos(mdWindow, nullptr, next.left, next.top, next.right - next.left, next.bottom - next.top,
                         SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
        }
        return 0;
    }
    if (m == mousehook::MessageResizeEnd) {
        HWND finished = mdWindow;
        mdWindow = nullptr;
        dragHookDriven = false;
        if (finished && IsWindow(finished)) dragEvent(EVENT_SYSTEM_MOVESIZEEND, finished);
        return 0;
    }
    static HWND hoverCandidate = nullptr;
    if (m == mousehook::MessageHoverFocus) {
        if (tiling && focusFollowsMouse && !dragging && !liveResizing && GetTickCount64() >= suppressHoverUntil) {
            POINT pt{(short)LOWORD(b), (short)HIWORD(b)};
            HWND raw = WindowFromPoint(pt);
            HWND root = raw ? GetAncestor(raw, GA_ROOT) : nullptr;
            auto c = root ? find(root) : nullptr;
            HMONITOR gm = gameMonitorOnHost();
            if (c && valid(*c) && c->space == current && !c->hidden && IsWindowVisible(root) && !IsIconic(root) &&
                !isGame(*c) && root != foregroundWindow() && (!gm || monitorFor(*c) != gm)) {
                hoverCandidate = root;
                SetTimer(sink, HoverFocusTimer, 110, nullptr);
            } else {
                hoverCandidate = nullptr;
                KillTimer(sink, HoverFocusTimer);
            }
        }
        return 0;
    }
    if (m == WM_TIMER && a == HoverFocusTimer) {
        KillTimer(w, HoverFocusTimer);
        if (!tiling || !focusFollowsMouse || dragging || liveResizing || arranging || GetTickCount64() < suppressHoverUntil)
            return 0;
        if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) || (GetAsyncKeyState(VK_RBUTTON) & 0x8000) || (GetAsyncKeyState(VK_MBUTTON) & 0x8000))
            return 0;
        if (FindWindowW(L"#32768", nullptr)) return 0; // active popup menu
        HWND front = foregroundWindow();
        if (front) {
            wchar_t fcls[64]{};
            GetClassNameW(front, fcls, 64);
            if (!wcsncmp(fcls, L"NotNow.", 7)) return 0; // our panel, launcher or popup is open
        }
        POINT cur{};
        if (!hoverCandidate || !GetCursorPos(&cur)) return 0;
        HWND nowRaw = WindowFromPoint(cur);
        HWND nowRoot = nowRaw ? GetAncestor(nowRaw, GA_ROOT) : nullptr;
        auto c = nowRoot && nowRoot == hoverCandidate ? find(nowRoot) : nullptr;
        HMONITOR gm = gameMonitorOnHost();
        if (c && valid(*c) && c->space == current && !c->hidden && IsWindowVisible(nowRoot) && !IsIconic(nowRoot) &&
            !isGame(*c) && !coveringForeground(monitorFor(*c)) && (!gm || monitorFor(*c) != gm) && nowRoot != front) {
            focused[current] = nowRoot;
            SetForegroundWindow(nowRoot);
        }
        hoverCandidate = nullptr;
        return 0;
    }
    if (m == WM_TIMER && a == 2) {
        KillTimer(w, 2);
        if (tiling || ribbon::pending()) refresh();
        return 0;
    }
    if (m == WM_TIMER && a == SwitchFadeTimer) {
        switchFadeTick();
        return 0;
    }
    if (m == WM_TIMER && a == MouseFollowTimer) {
        KillTimer(w, MouseFollowTimer);
        HWND front = foregroundWindow();
        auto client = front ? find(front) : nullptr;
        RECT box{};
        POINT pointer{};
        // Only a window the shell manages on this workspace, never a game, and not when the pointer is already inside it.
        if (mouseFollowsFocus && client && client->space == current && !client->hidden && !isGame(*client) && IsWindowVisible(front) && !IsIconic(front) &&
            GetWindowRect(front, &box) && GetCursorPos(&pointer) && !PtInRect(&box, pointer))
            SetCursorPos((box.left + box.right) / 2, (box.top + box.bottom) / 2);
        return 0;
    }
    if (m == WM_TIMER && a == 3) {
        padTick();
        return 0;
    }
    if (m == WM_TIMER && a == ResizeTimer) {
        resizePump.ack();
        liveResizeTick();
        return 0;
    }
    if (m == WM_TIMER && a == TileTimer) {
        tilePump.ack();
        tileMotionTick();
        return 0;
    }
    if (m == WM_TIMER && a == 1) {
        auto client = find(pendingFocus);
        if (!client || client->space != current || client->hidden || IsIconic(client->w) || --focusAttempts <= 0) {
            pendingFocus = nullptr;
            KillTimer(w, 1);
        } else if (IsWindowVisible(client->w)) {
            focusWindow(client->w);
        }
        return 0;
    }
    if (m == WM_HOTKEY) {
        // [keys] winNumbersTasks=1: the number chords press the panel buttons (Windows' habit) instead of switching workspaces.
        if (winNumbersTasks && (int)a >= Workspace && (int)a < Workspace + spaces && !gameInFront()) {
            PostMessageW(host.window, EV_COMMAND, ActivateTask + ((int)a - Workspace), 0);
            return 0;
        }
        action((int)a);
        return 0;
    }
    if (m == WM_DISPLAYCHANGE || m == WM_SETTINGCHANGE) {
        if (m == WM_SETTINGCHANGE && GetPropW(host.window, GameProperty)) return 0; // a game is in front: the core refreshes when it leaves
        PostMessageW(host.window, EV_REFRESH, 0, 0);
        return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
// The rules were loaded again (settings, INI): a rule that is new or changed acts on the windows that are open now, once, like it would
// have when they appeared. Rules that stayed the same do not touch a window again (the user may have moved it since); a window that an
// `ignore` rule now covers is given back.
static void reapplyRules() {
    if (windowRules.empty()) return;
    for (size_t i = 0; i < clients.size(); ++i) {
        auto& c = clients[i];
        if (!valid(c) || c.scratchpad) continue;
        auto rule = ruleFor(c.w, processName(c.pid));
        if (!rule) continue;
        if (rule->ignore) {
            giveBack(c);
            forget(c.w);
            clients.erase(clients.begin() + (std::ptrdiff_t)i--);
        } else if (c.ruleStamp != ruleStamp(*rule))
            applyRule(c, *rule);
    }
}
static void configure() {
    bool wasRibbon = (ribbonTiling || groupTiling) && tiling;
    bool wasTiling = configuredOnce && tiling;
    auto h = &host;
    includeProcesses = ini(h->config, L"windows", L"includeProcesses");
    excludeProcesses = ini(h->config, L"windows", L"excludeProcesses");
    if (!includeProcesses.empty() || !excludeProcesses.empty())
        clients.erase(std::remove_if(clients.begin(), clients.end(),
                                     [](auto& c) {
                                         if (inScope(processName(c.pid))) return false;
                                         if (valid(c)) {
                                             giveBack(c);
                                             forget(c.w);
                                         }
                                         return true;
                                     }),
                      clients.end());
    spaces = number(h->config, L"windows", L"workspaces", 5, 1, 9);
    gap = number(h->config, L"windows", L"gap", 10, 0, 100);
    tileMotionOn = ini(h->config, L"windows", L"motion", L"system") != L"off";
    tileMotionLimit = number(h->config, L"windows", L"motionLimit", motion::DefaultLimit, 0, 128);
    tileStyle = motion::parseTileStyle(ini(h->config, L"windows", L"motionStyle", L"smooth"));
    tileGrowOn = ini(h->config, L"windows", L"appearMotion", L"grow") != L"none";
    switchSlideOn = ini(h->config, L"windows", L"switchMotion", L"fade") == L"slide";
    motion::useSpeed(ini(h->config, L"appearance", L"motionSpeed", L"normal")); // the tiling glide follows motionSpeed too
    if (!tileMotionOn) {
        tileGlide.clear();
        winghost::dropAll();
        frameGate.on = false;
        tilePump.enable(false); KillTimer(sink, TileTimer);
        if (tileOverlaysHidden && host.window) { // no tick will come to show the active-window frame again
            tileOverlaysHidden = false;
            publishTilingFrame();
        }
    }
    ratio = number(h->config, L"windows", L"masterPercent", 58, 20, 80);
    gridColumns = sharesFrom(ini(h->config, L"windows", L"gridColumns", L""));
    gridRows = sharesFrom(ini(h->config, L"windows", L"gridRows", L""));
    tiling = GetPrivateProfileIntW(L"windows", L"tiling", 1, h->config) != 0;
    configuredOnce = true;
    if (tiling && !wasTiling) checkLayoutConflict(); // tiling starts or was switched on: one look at the other programs
    auto configured = ini(h->config, L"windows", L"layout", L"master");
    smartTiling = configured == L"smart";
    ribbonTiling = configured == L"ribbon";
    groupTiling = configured == L"groups";
    ribbonPercent = number(h->config, L"windows", L"ribbonPercent", 45, 25, 100);
    ribbonCenter = GetPrivateProfileIntW(L"windows", L"ribbonCenter", 0, h->config) != 0;
    if (wasRibbon && ((!ribbonTiling && !groupTiling) || !tiling)) ribbon::resetTransitions();
    smartMinimumWidth = number(h->config, L"windows", L"smartMinWidth", 320, 0, 1600);
    smartMinimumHeight = number(h->config, L"windows", L"smartMinHeight", 200, 0, 1200);
    smartInsertion = ini(h->config, L"windows", L"smartInsertion", L"auto");
    windowEffects = effects::read(h->config);
    tilePlateColor = color(h->config, L"background", L"181B24");
    if (smartInsertion != L"horizontal" && smartInsertion != L"vertical") smartInsertion = L"auto";
    mode = configured == L"grid"      ? layout::Mode::Grid
           : configured == L"columns" ? layout::Mode::Columns
           : configured == L"monocle" ? layout::Mode::Monocle
                                      : layout::Mode::Master;
    {
        static bool syncedDefaults = false;
        static int prevRatio = 58;
        static std::vector<int> prevCols, prevRows;
        static layout::Mode prevMode = layout::Mode::Master;
        if (!syncedDefaults) {
            syncedDefaults = true;
            prevRatio = ratio;
            prevCols = gridColumns;
            prevRows = gridRows;
            prevMode = mode;
        } else {
            for (auto& st : classicstate::states) {
                if (ratio != prevRatio && st.ratio == prevRatio) { st.ratio = ratio; st.masterShare = 0; }
                if (gridColumns != prevCols && st.gridColumns == prevCols) st.gridColumns = gridColumns;
                if (gridRows != prevRows && st.gridRows == prevRows) st.gridRows = gridRows;
                if (mode != prevMode && st.mode == prevMode) st.mode = mode;
            }
            prevRatio = ratio;
            prevCols = gridColumns;
            prevRows = gridRows;
            prevMode = mode;
        }
    }
    layoutRules = layout::parseRules(ini(h->config, L"windows", L"layoutRules", L""));
    mouseFollowsFocus = GetPrivateProfileIntW(L"windows", L"mouseFollowsFocus", 0, h->config) != 0;
    focusFollowsMouse = GetPrivateProfileIntW(L"windows", L"focusFollowsMouse", 0, h->config) != 0;
    mouseDragEnabled = GetPrivateProfileIntW(L"windows", L"mouseDrag", 1, h->config) != 0;
    windowRules.clear();
    loadRules();
    for (int index = 0; index < scratchpad::Count; ++index) {
        auto section = index ? L"scratchpad" + std::to_wstring(index + 1) : std::wstring(L"scratchpad");
        auto& pad = pads[index];
        pad.command = ini(h->config, section.c_str(), L"command", index ? L"" : L"wt.exe");
        pad.process = ini(h->config, section.c_str(), L"process", L"*");
        pad.cls = ini(h->config, section.c_str(), L"class", L"*");
        int width = number(h->config, section.c_str(), L"width", 70, 10, 100);
        int height = number(h->config, section.c_str(), L"height", 60, 10, 100);
        if (width != pad.widthPercent || height != pad.heightPercent) pad.placed = false; // a new size beats the old drag
        pad.widthPercent = width;
        pad.heightPercent = height;
    }
    floatClasses = ini(h->config, L"windows", L"floatClasses", L"ConsoleWindowClass;TaskManagerWindow");
    gameFloat = GetPrivateProfileIntW(L"windows", L"gameFloat", 1, h->config) != 0;
    autoMinimizeGames = GetPrivateProfileIntW(L"windows", L"autoMinimizeGames", 0, h->config) != 0;
    UnfocusedGraceMs = (ULONGLONG)number(h->config, L"windows", L"unfocusedGraceMs", 4000, 0, 60000);
    winNumbersTasks = GetPrivateProfileIntW(L"keys", L"winNumbersTasks", 0, h->config) != 0;
    gameLaunchers = ini(h->config, L"windows", L"gameLaunchers", game::defaultLaunchers);
    gameHelpers = ini(h->config, L"windows", L"gameHelpers", game::defaultHelpers);
    panelEnabled = GetPrivateProfileIntW(L"modules", L"panel", 1, h->config) != 0;
    panelHeight = number(h->config, L"appearance", L"panelHeight", 42, 28, 90);
    panelMargin = number(h->config, L"appearance", L"panelMargin", 8, 0, 24);
    panelEdge = panel::parseEdge(ini(h->config, L"appearance", L"panelPosition", L"top"));
    panelAutoHide = safemode::active() ? autohide::Mode::Off : autohide::parse(ini(h->config, L"appearance", L"panelAutoHide", L"off"));
    panelOffMonitors = panel::parseOffMonitors(ini(h->config, L"appearance", L"panelOffMonitors", L""));
    panelOwnsWorkArea = panelEnabled && !safemode::active() &&
                       GetPrivateProfileIntW(L"tray",L"takeover",0,h->config)!=0 &&
                       GetPrivateProfileIntW(L"explorer",L"hideTaskbar",0,h->config)!=0;
    current = std::min(current, spaces - 1);
    for (auto& c : clients) c.space = std::min(c.space, spaces - 1);
}
static std::vector<std::pair<UINT, UINT>> reservedTilingChords() {
    std::vector<std::pair<UINT, UINT>> result;
    auto reserve = [&](const wchar_t* key, const wchar_t* fallback) {
        UINT modifiers = 0, virtualKey = 0;
        if (parseHotkey(ini(host.config, L"keys", key, fallback), modifiers, virtualKey, modifierFor(host.config, host.shell)))
            result.push_back({modifiers & ~(UINT)MOD_NOREPEAT, virtualKey});
    };
    const std::pair<const wchar_t*, const wchar_t*> defaults[] = {
        {L"tile", L"Mod+T"}, {L"float", L"Mod+F"}, {L"next", L"Mod+J"}, {L"previous", L"Mod+K"},
        {L"layout", L"Mod+L"}, {L"growMaster", L"Mod+O"}, {L"shrinkMaster", L"Mod+I"},
        {L"launcher", L"Mod+Space"}, {L"settings", L"Mod+S"}, {L"emergency", L"Ctrl+Alt+Shift+Escape"},
        {L"pin", L"Mod+P"}, {L"scratchpad", L"Mod+Grave"}, {L"scratchpad2", L""}, {L"scratchpad3", L""}};
    for (const auto& entry : defaults) reserve(entry.first, entry.second);
    for (int index = 1; index <= spaces; ++index) {
        auto suffix = std::to_wstring(index);
        reserve((L"workspace" + suffix).c_str(), (L"Mod+" + suffix).c_str());
        reserve((L"move" + suffix).c_str(), (L"Mod+Shift+" + suffix).c_str());
    }
    return result;
}
static bool optionalChord(const std::wstring& value, const std::vector<std::pair<UINT, UINT>>& reserved,
                          std::pair<UINT, UINT>& chord) {
    UINT modifiers = 0, virtualKey = 0;
    if (!parseHotkey(value, modifiers, virtualKey, modifierFor(host.config, host.shell)) ||
        !safeOptionalHotkey(modifiers, virtualKey)) return false;
    chord = {modifiers & ~(UINT)MOD_NOREPEAT, virtualKey};
    return std::find(reserved.begin(), reserved.end(), chord) == reserved.end();
}
static void bindKeys() {
    auto h = &host;
    // Every shortcut is registered even when an earlier one fails.
    bool ok = bind(sink, ToggleTile, h->config, L"tile", L"Mod+T", host.shell);
    ok = bind(sink, ToggleFloat, h->config, L"float", L"Mod+F", host.shell) && ok;
    ok = bind(sink, FocusNext, h->config, L"next", L"Mod+J", host.shell) && ok;
    ok = bind(sink, FocusPrevious, h->config, L"previous", L"Mod+K", host.shell) && ok;
    ok = bind(sink, NextLayout, h->config, L"layout", L"Mod+L", host.shell) && ok;
    ok = bind(sink, GrowMaster, h->config, L"growMaster", L"Mod+O", host.shell) && ok;
    ok = bind(sink, ShrinkMaster, h->config, L"shrinkMaster", L"Mod+I", host.shell) && ok;
    // Pin and the scratchpads can be switched off by emptying their key; scratchpads 2 and 3 are off until a key is set.
    auto optionalKey = [&](int id, const wchar_t* key, const wchar_t* fallback) {
        if (ini(h->config, L"keys", key, fallback).empty()) return true;
        return bind(sink, id, h->config, key, fallback, host.shell);
    };
    ok = optionalKey(TogglePin, L"pin", L"Mod+P") && ok;
    ok = optionalKey(Scratchpad, L"scratchpad", L"Mod+Grave") && ok;
    ok = optionalKey(Scratchpad2, L"scratchpad2", L"") && ok;
    ok = optionalKey(Scratchpad3, L"scratchpad3", L"") && ok;
    bool optionalOk = true;
    auto reserved = reservedTilingChords();
    const wchar_t* optionalKeys[] = {L"focusLeft", L"focusRight", L"focusUp", L"focusDown",
                                    L"swapLeft", L"swapRight", L"swapUp", L"swapDown", L"undoTiling"};
    for (int index = 0; index < 9; ++index) {
        if (!tiling) break;
        if (index == 8 && !smartTiling && !ribbonTiling && !groupTiling) continue;
        auto value = ini(h->config, L"keys", optionalKeys[index]);
        if (value.empty()) continue;
        std::pair<UINT, UINT> chord;
        bool safe = optionalChord(value, reserved, chord);
        if (safe) reserved.push_back(chord);
        optionalOk = (safe && bind(sink, FocusLeft + index, h->config, optionalKeys[index], L"", host.shell)) && optionalOk;
    }
    if (!optionalOk) {
        startupLog(host, L"Some optional tiling shortcuts are unsafe or unavailable.");
        PostMessageW(host.window, EV_TILING_NOTICE, 4, 0);
    }
    for (int i = 0; i < spaces; ++i) {
        auto n = std::to_wstring(i + 1);
        ok = bind(sink, Workspace + i, h->config, (L"workspace" + n).c_str(), (L"Mod+" + n).c_str(), host.shell) && ok;
        ok = bind(sink, MoveWorkspace + i, h->config, (L"move" + n).c_str(), (L"Mod+Shift+" + n).c_str(), host.shell) &&
             ok;
    }
    if (!ok) OutputDebugStringW(L"NotNow Shell: some window shortcuts are unavailable; edit [keys] in notnow.ini.\n");
}
extern "C" __declspec(dllexport) BOOL Start(const Host* h) {
    if (!compatibleHost()) return FALSE;
    host = *h;
    configure();
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"NotNow.Windows";
    RegisterClassW(&wc);
    sink = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                           wc.hInstance, nullptr);
    if (!sink) return FALSE;
    SetPropW(host.window, L"NotNow.WhySink", (HANDLE)sink); // the panel asks "why is this window here?" through it
    effectsWorker.start();
    effectsWorker.sweepStale(); // looks left by a core that died with its watcher
    winghost::dropAll(); // a crash during a glide can leave the real window cloaked; uncover it before anything is tiled
    cloak::sharedSession().resetStats();
    cloak::sharedSession().setLogger([](void*, const wchar_t* msg) { startupLog(host, msg); });
    cloak::sharedSession().probeStartup(wc.hInstance);
    bindKeys();
    return TRUE;
}
extern "C" __declspec(dllexport) void Event(UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == EV_MINIMIZE) ribbon::nativeState((HWND)b, (DWORD)a);
    if (m == EV_MINIMIZE) grouped::nativeState((HWND)b, (DWORD)a);
    if (m == EV_HIDDEN)
        if (auto client = find((HWND)b)) hiddenEvent(*client);
    if (m == EV_FOREGROUND) {
        applicationFront.observe((HWND)b);
        if (IsWindow((HWND)b)) trace(L"win foreground", (HWND)b);
        ribbon::foreground((HWND)b);
        grouped::foreground((HWND)b);
        publishTilingFrame();
    }
    if (m == EV_FOREGROUND && autoMinimizeGames && !arranging && !dragging) {
        HWND front = (HWND)b;
        DWORD frontPid = 0;
        if (front) GetWindowThreadProcessId(front, &frontPid);
        HWND frontRoot = front ? GetAncestor(front, GA_ROOTOWNER) : nullptr;
        for (auto& c : clients) {
            if (!valid(c) || c.hidden || IsIconic(c.w) || !IsWindowVisible(c.w)) continue;
            if (isGame(c) && borderlessFullscreen(c.w)) {
                bool same = (c.w == front) || (frontRoot && frontRoot == c.w) ||
                            (frontPid && frontPid == c.pid);
                if (!same && frontPid) {
                    auto proc = processName(frontPid);
                    if (matchesProcessList(gameHelpers, proc)) same = true;
                }
                if (!same) {
                    trace(L"game auto-minimize on focus loss", c.w);
                    ShowWindowAsync(c.w, SW_MINIMIZE);
                }
            }
        }
    }
    if (m == EV_FOREGROUND)
        if (auto client = find((HWND)b)) {
            if (client->space == current && !client->hidden && !client->pinned && !client->scratchpad) focused[current] = client->w;
            else if (!arranging) followForeground((HWND)b, GetForegroundWindow());
        }
    if (m == EV_FOREGROUND && !arranging) paintEffects();
    if (m == EV_DISPLAY) {
        ++displayEpoch;
        monitorRegistry.invalidate();
        for (auto& client : clients) { client.minimumChecked = 0; client.frameInsets.clear(); client.restoreTargetWritten = false; }
    }
    if (m == EV_DISPLAY)
        refresh();
    else if (m == EV_REFRESH)
        refresh((HWND)b);
    else if (m == EV_COMMAND) {
        if ((a >= FocusLeft && a <= SwapDown) || a == FocusNext || a == FocusPrevious ||
            (a >= (WPARAM)Workspace && a < (WPARAM)(Workspace + spaces)))
            suppressHoverUntil = GetTickCount64() + 350;
        action((int)a, (HWND)b);
        // Only the keyboard shortcuts that change focus bring the pointer along; a click never does.
        if (mouseFollowsFocus && !b && ((a >= FocusLeft && a <= FocusDown) || a == FocusNext || a == FocusPrevious))
            SetTimer(sink, MouseFollowTimer, 80, nullptr); // the new window is in front a moment later
    }
    else if (m == EV_DRAG)
        dragEvent((DWORD)a, (HWND)b);
    else if (m == EV_GAME) {
        if (!b) {
            mousehook::paused.store(a != 0, std::memory_order_relaxed);
            if (!a) mousehook::pausedMonitor.store(nullptr, std::memory_order_relaxed);
        } else {
            mousehook::pausedMonitor.store(a ? (HMONITOR)b : nullptr, std::memory_order_relaxed);
        }
    } else if (m == EV_CONFIG) {
        ++displayEpoch;
        unbindAll(sink);
        for (auto& client : clients) {
            client.minimumChecked = 0;
            // A maximized DWM frame cannot replace its normal-frame insets. Style/DPI checks still reject stale data.
            if (!IsZoomed(client.w)) client.frameInsets.clear();
        }
        configure();
        reapplyRules();
        bindKeys();
        refresh();
    }
}
// The classic, ribbon and group layouts all drop a dragged window by swapping it with the tile it is dropped on (the code at the
// end of dragEvent and the finishDrag of ribbon_tiling.hpp / group_tiling.hpp). The preview shows that tile before the button
// is let go, with the same overlay the smart layout uses for its zones.
static BOOL swapPreview(HWND window, POINT point, TilingPreview& result) {
    result = TilingPreview{};
    if (smartTiling || !tiling || dragging != window) return FALSE;
    auto client = find(window);
    if (!client || client->generation != dragGeneration || client->floating || client->smartFloating || client->space != current) return FALSE;
    RECT now{};
    GetWindowRect(window, &now);
    if (now.right - now.left != dragBefore.right - dragBefore.left || now.bottom - now.top != dragBefore.bottom - dragBefore.top)
        return FALSE; // being resized: a resize drops nothing
    auto monitor = MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST);
    RECT hit{};
    bool found = false;
    if (groupTiling) {
        if (monitor != dragMonitor) return FALSE;
        RECT tabBounds{};
        if (grouped::tabDropTarget(grouped::stateFor(dragMonitor).last, client->generation, point,
                                   MulDiv(34, monitorDpi(monitor), 96), &tabBounds)) {
            result.zone = tiletree::DropZone::Tab;
            result.bounds = tabBounds;
            result.allowed = TRUE;
            return TRUE;
        }
        auto centerX = (std::int64_t(now.left) + now.right) / 2, centerY = (std::int64_t(now.top) + now.bottom) / 2;
        for (const auto& placement : grouped::stateFor(dragMonitor).last.visible) {
            const auto& content = placement.geometry.content;
            if (placement.slot.window != client->generation && centerX >= content.x && centerX < std::int64_t(content.x) + content.w &&
                centerY >= content.y && centerY < std::int64_t(content.y) + content.h) {
                hit = {content.x, content.y, content.x + content.w, content.y + content.h};
                found = true;
                break;
            }
        }
    } else if (ribbonTiling) {
        auto center = (std::int64_t(now.left) + now.right) / 2;
        for (const auto& placement : ribbon::stateFor(monitor).last.visible)
            if (placement.window != client->generation && center >= placement.bounds.x && center < std::int64_t(placement.bounds.x) + placement.bounds.w) {
                hit = {placement.bounds.x, placement.bounds.y, placement.bounds.x + placement.bounds.w, placement.bounds.y + placement.bounds.h};
                found = true;
                break;
            }
    } else {
        for (auto& other : clients)
            if (other.w != window && valid(other) && other.space == current && !other.floating && !other.hidden && !IsIconic(other.w) &&
                IsWindowVisible(other.w) && monitorFor(other) == monitor) {
                RECT outer{};
                GetWindowRect(other.w, &outer);
                if (!PtInRect(&outer, point)) continue;
                hit = outer;
                DwmGetWindowAttribute(other.w, DWMWA_EXTENDED_FRAME_BOUNDS, &hit, sizeof(hit)); // the visible frame, not the invisible resize border
                found = true;
                break;
            }
    }
    if (!found) return FALSE;
    result.zone = tiletree::DropZone::Swap;
    result.bounds = hit;
    result.allowed = TRUE;
    return TRUE;
}
extern "C" __declspec(dllexport) BOOL QueryTilingPreview(HWND window, POINT point, TilingPreview* preview) {
    Activity active(host);
    if (!preview || preview->size != sizeof(TilingPreview)) return FALSE;
    if (floatDrag == window) return floatTilePreview(window, point, *preview);
    if (smartTiling) return smart::preview(window, point, *preview);
    return swapPreview(window, point, *preview);
}

extern "C" __declspec(dllexport) BOOL QueryTilingGroups(groupui::Snapshot* snapshot) {
    Activity active(host);
    if (!snapshot || snapshot->size != sizeof(groupui::Snapshot) || snapshot->version != 1) return FALSE;
    snapshot->count = snapshot->members = snapshot->candidates = 0;
    if (!groupTiling || !tiling || !IsWindow(sink) || dragging) return TRUE;
    for (auto& client : clients) if (valid(client) && client.space == current && !client.floating && !client.smartFloating && !client.hidden && IsWindowVisible(client.w)) {
        if (snapshot->candidates == 256) return FALSE;
        auto& member = snapshot->choices[snapshot->candidates++];
        member = {}; member.window = client.w; member.monitor = monitorFor(client); member.generation = client.generation;
        member.available = !IsIconic(client.w) || client.ribbonParked;
        GetWindowTextW(client.w,member.title,160);
    }
    for (const auto& state : grouped::states) if (state.space == current) {
        auto monitor = monitorRegistry.resolve(state.monitor);
        if (!monitor || coveringForeground(monitor)) continue;
        auto front=applicationFront.observe(foregroundWindow());
        if(coveringWindow(front,monitor)||(front&&IsZoomed(front)&&MonitorFromWindow(front,MONITOR_DEFAULTTONULL)==monitor))continue;
        for (const auto& placement : state.last.visible) if (placement.slot.group) {
            auto selected = smart::clientFor(placement.slot.window);
            auto shows = [](const Client* client) {
                return client && !client->hidden && (!IsIconic(client->w) || client->ribbonParked) && !client->floating && !client->smartFloating;
            };
            if (!shows(selected)) {
                // The tile's window was just minimized by the user and the layout has not been solved again yet: the strip
                // moves to a member that is still shown instead of disappearing for a moment (a new strip would also cut
                // every accessibility client that holds the old one).
                selected = nullptr;
                for (auto generation : placement.slot.members)
                    if (auto member = smart::clientFor(generation))
                        if (shows(member)) { selected = member; break; }
            }
            if (!selected) continue;
            if (snapshot->count == 128 || snapshot->members + placement.slot.members.size() > 256) return FALSE;
            auto& card = snapshot->cards[snapshot->count++];
            auto header = placement.geometry.header;
            card = {current,monitor,placement.slot.group,{header.x,header.y,header.x+header.w,header.y+header.h},
                    selected->w,snapshot->members,0};
            for (auto generation : placement.slot.members) if (auto client = smart::clientFor(generation)) {
                if (client->space != current || client->floating || client->smartFloating || monitorFor(*client) != monitor) continue;
                auto& member = snapshot->windows[snapshot->members++];
                member = {};
                member.window = client->w; member.monitor = monitor; member.generation = client->generation;
                member.available = !client->hidden && IsWindowVisible(client->w);
                GetWindowTextW(client->w,member.title,160);
                ++card.count;
            }
            if (card.count < 2) {snapshot->members=card.first;--snapshot->count;}
        }
    }
    return TRUE;
}
extern "C" __declspec(dllexport) BOOL ExecuteGroupCommand(const groupui::Request* request) {
    Activity active(host);
    if (!request || request->size != sizeof(groupui::Request) || request->version != 1 || !groupTiling || !tiling) return FALSE;
    auto source = find(request->source);
    if (!source || !valid(*source) || source->generation != request->generation || source->space != current) return FALSE;
    if (request->operation == GroupJoin) {
        auto target = find(request->target);
        if (!target || !valid(*target) || target->generation != request->targetGeneration || target->space != current) return FALSE;
        grouped::command(GroupBegin,source->w);
        grouped::command(GroupJoin,target->w);
    } else if (request->operation == GroupLeave || request->operation == GroupDissolve || request->operation == GroupPrevious ||
               request->operation == GroupNext || request->operation == GroupSelect || request->operation == UndoTiling)
        grouped::command(request->operation,source->w);
    else return FALSE;
    refresh();
    return TRUE;
}
extern "C" __declspec(dllexport) void Stop() {
    Activity active(host);
    if (conflictWorker.joinable()) conflictWorker.join();
    configuredOnce = false;
    tilePump.stop();
    resizePump.stop();
    KillTimer(sink, TileTimer);
    tileGlide.clear();
    if (auto summary = cloak::sharedSession().formatSummary(); !summary.empty()) startupLog(host, summary.c_str());
    winghost::shutdown();
    frameGate.on = false;
    applicationFront.clear();
    mousehook::stop();
    PostMessageW(host.window, EV_TILING_FRAME, 0, 0);
    PostMessageW(host.window, EV_GROUPS, 0, 0);
    groupsPublished = false;
    unbindAll(sink);
    KillTimer(sink, 2);
    smart::states.clear();
    smart::histories.clear();
    ribbon::states.clear();
    ribbon::histories.clear();
    grouped::states.clear();
    grouped::pendingJoin = 0;
    monitorRegistry.clear();
    KillTimer(sink, 3);
    effectsWorker.stop(); // windows get their own corners and full opacity back before they are given back
    for (auto& c : clients)
        if (valid(c)) {
            if ((c.pinned && !c.wasTopmost) || c.scratchpad)
                SetWindowPos(c.w, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
            RemovePropW(c.w, L"NotNow.Pinned");
            RemovePropW(c.w, L"NotNow.Scratchpad");
            RemovePropW(c.w, L"NotNow.FullTile");
            giveBack(c);
            RemovePropW(c.w, L"NotNow.Generation");
            forget(c.w);
        }
    clients.clear();
    classicstate::states.clear();
    for (auto& pad : pads) {
        pad.window = nullptr;
        pad.shown = pad.launching = pad.placed = false;
        pad.before.clear();
    }
    std::fill(std::begin(focused), std::end(focused), nullptr);
    dragging = nullptr;
    pendingFocus = nullptr;
    RemovePropW(host.window, L"NotNow.WhySink");
    switchFadeEnd();
    if (switchFadeWindow) { DestroyWindow(switchFadeWindow); switchFadeWindow = nullptr; }
    DestroyWindow(sink);
    UnregisterClassW(L"NotNow.Windows", GetModuleHandleW(nullptr));
}
