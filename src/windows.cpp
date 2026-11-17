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
static HWND dragging = nullptr;
static ULONGLONG dragStartedAt = 0;
static RECT dragBefore{};
static RECT visibleDragBefore{};
static HMONITOR dragMonitor = nullptr;
static bool dragSplit = false;
static bool liveResizing = false; // a frame of the live resize is being laid out: the dragged window takes part in the layout but is not moved
constexpr UINT_PTR ResizeTimer = 12;
static std::vector<int> gridColumns, gridRows; // grid and columns layouts: the user's column widths and row heights, per mille (empty = equal)
static bool dragWasMaximized = false;
static HMONITOR dragOverride = nullptr;
static std::wstring dragPreference;
static tiletree::WindowId dragGeneration = 0;
static HWND focused[9]{};
static HWND pendingFocus = nullptr;
static int focusAttempts = 0;
// Mod+wheel anywhere scrolls the ribbon (up: the window to the left, down: to the right). A low-level mouse hook on its
// own thread, installed only while the ribbon layout is active, so no other layout (and no game) pays for it. The
// thread only posts to the sink; it keeps this DLL mapped until it has left.
namespace ribbonwheel {
constexpr UINT Message = WM_APP + 40; // to the sink: wParam 1 = previous, 0 = next
constexpr UINT MaskMessage = WM_APP + 41; // to the hook thread itself: send the dummy key
inline std::atomic<UINT> modifiers{0};
inline std::atomic<HWND> target{nullptr};
inline HANDLE thread = nullptr;
inline DWORD threadId = 0;
inline LRESULT CALLBACK proc(int code, WPARAM message, LPARAM data) {
    if (code == HC_ACTION && message == WM_MOUSEWHEEL) {
        auto down = [](int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; };
        UINT mods = modifiers.load();
        bool held = mods == MOD_WIN ? down(VK_LWIN) || down(VK_RWIN) : down(VK_CONTROL) && down(VK_MENU);
        if (held) {
            short delta = (short)HIWORD(((MSLLHOOKSTRUCT*)data)->mouseData);
            PostMessageW(target.load(), Message, delta > 0 ? 1 : 0, 0);
            // Like the Win shortcuts, a dummy key keeps Win's release from opening Start. It is sent by this thread's
            // loop after the hook has returned: injecting input from inside a low-level hook can make the hook run
            // late, and Windows silently removes a late hook (Win+wheel then reaches Explorer and opens Start).
            if (mods == MOD_WIN) PostThreadMessageW(GetCurrentThreadId(), MaskMessage, 0, 0);
            return 1; // the window under the pointer does not scroll as well
        }
    }
    return CallNextHookEx(nullptr, code, message, data);
}
inline DWORD WINAPI loop(void* ready) {
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)&proc, &self);
    MSG msg;
    PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
    auto hook = SetWindowsHookExW(WH_MOUSE_LL, proc, GetModuleHandleW(nullptr), 0);
    SetEvent((HANDLE)ready);
    if (hook) {
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (msg.message != MaskMessage) continue;
            MSG more; // several notches in one go need one dummy key
            while (PeekMessageW(&more, nullptr, MaskMessage, MaskMessage, PM_REMOVE)) {
            }
            INPUT dummy[2]{};
            dummy[0].type = dummy[1].type = INPUT_KEYBOARD;
            dummy[0].ki.wVk = dummy[1].ki.wVk = 0xE8;
            dummy[1].ki.dwFlags = KEYEVENTF_KEYUP;
            SendInput(2, dummy, sizeof(INPUT));
        }
        UnhookWindowsHookEx(hook);
    }
    if (self) FreeLibraryAndExitThread(self, 0);
    return 0;
}
inline void stop() {
    if (!thread) return;
    PostThreadMessageW(threadId, WM_QUIT, 0, 0);
    WaitForSingleObject(thread, 2000); // it only waits in GetMessage; the pinned DLL makes a late exit safe
    CloseHandle(thread);
    thread = nullptr;
    threadId = 0;
}
inline void sync(HWND sink, bool wanted, UINT modifier) {
    target = sink;
    modifiers = (modifier & MOD_WIN) ? MOD_WIN : (MOD_CONTROL | MOD_ALT);
    if (!wanted) {
        stop();
        return;
    }
    if (thread) return;
    auto ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ready) return;
    thread = CreateThread(nullptr, 0, loop, ready, 0, &threadId);
    if (thread) WaitForSingleObject(ready, 2000);
    CloseHandle(ready);
}
} // namespace ribbonwheel
namespace ribbon { inline void select(HWND window); }
namespace grouped { inline void select(HWND window, bool restoreMinimized = false); }
struct Client;
static Client* find(HWND w);
static bool isGame(HWND w);
static void focusWindow(HWND window) {
    if (ribbonTiling) ribbon::select(window);
    if (groupTiling) grouped::select(window);
    focused[current] = window;
    if (IsWindowVisible(window)) {
        activate(window, isGame(window));
        pendingFocus = nullptr;
        KillTimer(sink, 1);
    } else {
        pendingFocus = window;
        focusAttempts = 20;
        SetTimer(sink, 1, 25, nullptr);
    }
}
struct DpiProbe {
    HMONITOR monitor;
    HWND window;
};
static std::vector<DpiProbe> dpiProbes;
static UINT monitorDpi(HMONITOR monitor) {
    MONITORINFO info{sizeof(info)};
    if (!GetMonitorInfoW(monitor, &info)) return GetDpiForSystem();
    for (auto& probe : dpiProbes)
        if (probe.monitor == monitor) {
            SetWindowPos(probe.window, nullptr, info.rcMonitor.left, info.rcMonitor.top, 1, 1,
                         SWP_NOACTIVATE | SWP_NOZORDER);
            return GetDpiForWindow(probe.window);
        }
    auto window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP,
                                  info.rcMonitor.left, info.rcMonitor.top, 1, 1, nullptr, nullptr,
                                  GetModuleHandleW(nullptr), nullptr);
    if (!window) return GetDpiForSystem();
    dpiProbes.push_back({monitor, window});
    return GetDpiForWindow(window);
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
static void setRatio(int value) {
    ratio = std::clamp(value, 20, 80);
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
static bool excluded(HWND w) {
    wchar_t cls[128];
    GetClassNameW(w, cls, 128);
    if (!wcscmp(cls, L"NotNow.Onboarding")) return true; // the guide: floats until its "Start tiling" button puts it into the layout
    if (!wcscmp(cls, L"NotNow.Keys")) return true; // the on-screen keyboard: always floating (it is an ordinary window while minimized, so the panel lists it)
    auto list = L";" + floatClasses + L";";
    return list.find(L";" + std::wstring(cls) + L";") != std::wstring::npos;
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
static bool isGame(HWND w) {
    auto c = find(w);
    return c && isGame(*c);
}
// Window effects (window_effects.hpp): corner style and see-through windows not in front, on every managed window.
static effects::Settings windowEffects;
static effects::Worker effectsWorker;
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
        facts.fullscreen = borderlessFullscreen(c.w);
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
           std::to_wstring(rule.width) + L"x" + std::to_wstring(rule.height) + L"|" + (rule.pin ? L"pin" : L"");
}
// What a rule does to a managed window (also called for a window that was already open when the rule appeared or changed).
static void applyRule(Client& client, const rules::Rule& rule) {
    client.ruleName = rule.name;
    client.ruleStamp = ruleStamp(rule);
    if (rule.floating >= 0) {
        client.floating = rule.floating != 0;
        client.floatSource = client.floating ? whyhere::SourceRule : whyhere::SourceNone;
    }
    if (rule.workspace > 0) client.space = std::min(rule.workspace, spaces) - 1;
    if (rule.monitor > 0 && rule.monitor <= (int)monitors.size()) {
        client.monitorOverride = monitors[rule.monitor - 1];
        client.preferredMonitor = monitorRegistry.key(client.monitorOverride);
        client.monitorMovePending = true;
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(client.monitorOverride, &mi);
        SetWindowPos(client.w, nullptr, mi.rcWork.left + gap, mi.rcWork.top + gap, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
    }
    if (rule.pin) setPinned(client, true);
    if (client.floating) sizeFloating(client, rule.width, rule.height);
}
// Starts managing a window. `forced` (a scratchpad claiming its window) ignores the process scope and the rules.
static Client* adopt(HWND w, bool forced = false) {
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
    Client client{w, pid, current, excluded(w) || !(style & WS_THICKFRAME), false, p};
    if (client.floating) client.floatSource = excluded(w) ? whyhere::SourceClass : whyhere::SourceFrame;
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
    if (!IsWindowVisible(c.w)) return;
    if (!isGame(c) && borderlessFullscreen(c.w)) return; // a video keeps its screen whatever workspace is shown
    if (!c.hidden) {
        SetPropW(c.w, L"NotNow.Hidden", (HANDLE)(UINT_PTR)GetCurrentProcessId());
        c.hiddenAt = GetTickCount64();
    } else if (c.appHidden) // its application showed it again (restore from the tray): it is ours to hide and show again
        SetPropW(c.w, L"NotNow.Hidden", (HANDLE)(UINT_PTR)GetCurrentProcessId());
    c.appHidden = false;
    trace(L"win hide", c.w);
    ++c.ownHides;
    c.ownHideAt = GetTickCount64();
    if (autoMinimizeGames && isGame(c)) ShowWindowAsync(c.w, SW_MINIMIZE);
    ShowWindowAsync(c.w, SW_HIDE);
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
    RemovePropW(c.w, L"NotNow.Hidden");
    trace(L"win hidden by its application", c.w);
}
// A window of another workspace the user brought to the foreground (Alt+Tab to a window that stays visible, a click on its
// notification, an application that raised itself) is not dragged here: the user goes to ITS workspace (followForeground).
// The delay keeps a window whose asynchronous hide is still pending from being taken for one the user asked for.
static HWND followTarget = nullptr;
static bool reclaimed(Client& c) {
    if (!c.hidden || !IsWindowVisible(c.w) || GetForegroundWindow() != c.w) return false;
    if (GetTickCount64() - c.hiddenAt < 750) return false;
    if (c.space == current) { // hidden on this very workspace: nothing to switch to, it is simply shown again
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
            if (isGame(c)) ShowWindowAsync(c.w, SW_RESTORE);
            else ShowWindowAsync(c.w, SW_SHOWNA);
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
    if (!client.minimumChecked || client.minimumDpi != targetDpi || now - client.minimumChecked >= 2000) {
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
        if (query && SendMessageTimeoutW(client.w, WM_GETMINMAXINFO, 0, (LPARAM)&limits,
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
    return {std::max(1L, client.minimumTrack.x - ((outer.right - outer.left) - (visible.right - visible.left))),
            std::max(1L, client.minimumTrack.y - ((outer.bottom - outer.top) - (visible.bottom - visible.top)))};
}
// ---- Tiling motion --------------------------------------------------------------------------------------------------
// Windows glide to their new tile in 120..180 ms instead of jumping (rules and curve: motion.hpp). Only the look of the move
// changes: every layout still decides the final rectangle, the glide ends with an exact SetWindowPos to it, and a window that
// is being dragged or has the pressed mouse under it is never animated. `[windows] motion=off`, the Windows "Show animations"
// switch and `motionLimit=N` (windows gliding at once; more jump) turn it off or bound it.
static motion::TileMotion tileGlide;
static motion::TileCost tileCost, tileLastRun; // the run in progress and the one that ended last
static int tileFramesTotal = 0, tileRunsTotal = 0; // since start, published for the tests
static bool tileMotionOn = true;
static bool tileOverlaysHidden = false; // the active-window frame waits while windows glide, then fades in on the settled window
static int tileMotionLimit = motion::DefaultLimit;
static vsync::Pump tilePump;
static vsync::Pump resizePump; // paces the live resize by the display's vblank (a plain 16 ms timer drifts against the refresh)
static void resizeTicksStart(HWND target) {
    if (resizePump.start(sink, WM_TIMER, ResizeTimer)) {
        resizePump.follow(MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST));
        resizePump.enable(true);
    } else SetTimer(sink, ResizeTimer, 16, nullptr); // thread failure: keep the plain timer
}
static void resizeTicksStop() {
    resizePump.enable(false);
    KillTimer(sink, ResizeTimer);
}
constexpr UINT_PTR TileTimer = 4;
static double tileNowMs() {
    static LARGE_INTEGER frequency{};
    if (!frequency.QuadPart) QueryPerformanceFrequency(&frequency);
    LARGE_INTEGER counter;
    QueryPerformanceCounter(&counter);
    return counter.QuadPart * 1000.0 / frequency.QuadPart;
}
static motion::Edges edgesOf(const RECT& r) { return {r.left, r.top, r.right, r.bottom}; }
static void publishTileMotion() {
    if (!host.window) return;
    SetPropW(host.window, L"NotNow.TileGliding", (HANDLE)(UINT_PTR)tileGlide.count());
    SetPropW(host.window, L"NotNow.TileFrames", (HANDLE)(UINT_PTR)tileFramesTotal);
    SetPropW(host.window, L"NotNow.TileRuns", (HANDLE)(UINT_PTR)tileRunsTotal);
}
static bool tileInputBusy(HWND w) {
    if (w == dragging) return true;
    if (!(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) return false;
    POINT p;
    HWND under = GetCursorPos(&p) ? GetAncestor(WindowFromPoint(p), GA_ROOT) : nullptr;
    return under == w; // the pointer is pressed on this window: it may be being resized from its edge
}
// Moves `w` to `expected` (outer rectangle). Returns false only when SetWindowPos itself failed.
static bool placeTile(HWND w, const RECT& expected) {
    RECT now{};
    GetWindowRect(w, &now);
    auto target = edgesOf(expected);
    if (tileGlide.headingTo((uintptr_t)w, target)) return true; // already on its way
    motion::TilePolicy policy;
    policy.enabled = tileMotionOn && !liveResizing && !motion::reducedMotion() && !tileInputBusy(w) && !IsHungAppWindow(w) && IsWindowVisible(w) && !IsZoomed(w);
    policy.limit = tileMotionLimit;
    if (tileGlide.begin((uintptr_t)w, edgesOf(now), target, tileNowMs(), policy)) {
        if (auto client = find(w)) { client->motionSkips = 0; client->motionSizeFirst = false; }
        if (tilePump.start(sink, WM_TIMER, TileTimer)) {
            tilePump.follow(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST)); // pace frames by the display the window is on
            tilePump.enable(true);
        }
        else SetTimer(sink, TileTimer, 15, nullptr); // allocation/thread failure: retain a bounded fallback
        if (!tileOverlaysHidden && host.window) {
            tileOverlaysHidden = true;
            PostMessageW(host.window, EV_TILING_FRAME, 0, 0);
        }
        publishTileMotion();
        return true;
    }
    // A direct placement replaces the old glide's queued geometry (limit/off/tiny move). Otherwise that stale
    // rectangle could suppress every intermediate frame when animation is enabled again.
    if (auto client = find(w)) client->motionPending = false;
    return SetWindowPos(w, nullptr, expected.left, expected.top, expected.right - expected.left, expected.bottom - expected.top,
                        SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS) != FALSE;
}
// One frame of every glide (asynchronous SetWindowPos per window, see below).
static void tileMotionTick() {
    double begun = tileNowMs();
    auto front = applicationFront.observe(foregroundWindow());
    auto coveredMonitor = front ? MonitorFromWindow(front,MONITOR_DEFAULTTONULL) : nullptr;
    if (coveredMonitor && !coveringWindow(front,coveredMonitor)) coveredMonitor = nullptr;
    auto frames = tileGlide.sample(begun);
    frames.erase(std::remove_if(frames.begin(), frames.end(), [&](const motion::TileFrame& f) {
                     HWND w = (HWND)f.id;
                     // A window that became floating, pinned, hidden or left this workspace while gliding is not ours to move any more.
                     auto client = IsWindow(w) ? find(w) : nullptr;
                     bool gone = !client || client->floating || client->smartFloating || client->pinned || client->hidden || client->space != current ||
                                 !IsWindowVisible(w) || IsIconic(w) || IsZoomed(w) ||
                                 (coveredMonitor && MonitorFromWindow(w,MONITOR_DEFAULTTONULL)==coveredMonitor) ||
                                 tileInputBusy(w) || motion::reducedMotion() || !tileMotionOn;
                     if (gone) {
                         tileGlide.cancel(f.id);
                         if (client) client->motionPending = false;
                     }
                     return gone;
                 }), frames.end());
    int moved = 0;
    // Every frame is an asynchronous SetWindowPos: the request is queued to the window's own thread, so a window that answers
    // a ping and then stalls in WM_WINDOWPOSCHANGING (or a browser that relayouts on every resize) can never block this UI
    // thread. DeferWindowPos could not be used: it refuses SWP_ASYNCWINDOWPOS and EndDeferWindowPos waits for every thread.
    // A window that is already hung is skipped for the frame (IsHungAppWindow does not wait); the last frame of a glide is the
    // exact target, so the final placement is unchanged.
    for (const auto& f : frames) {
        HWND w = (HWND)f.id;
        if (IsHungAppWindow(w) && !f.done) continue;
        auto client = find(w);
        RECT actual{}, target{f.at.left,f.at.top,f.at.right,f.at.bottom};
        if (client && client->motionPending) {
            if (GetWindowRect(w,&actual) && EqualRect(&actual,&client->motionQueued)) client->motionPending = false;
            // A slow resize must not accumulate dozens of obsolete rectangles at a high refresh rate.
            // The exact final target is always queued, even while an intermediate move is still pending.
            if (client->motionPending && !f.done) {
                // Two skipped ticks in a row: the window (or the machine) cannot lay out a new size every frame. Resizing it
                // once and only moving it from now on keeps the glide even; a window that keeps up still morphs.
                if (++client->motionSkips >= 2) client->motionSizeFirst = true;
                continue;
            }
        }
        if (client) client->motionSkips = 0;
        if (client && client->motionSizeFirst && !f.done) {
            target.right = target.left + (f.to.right - f.to.left);
            target.bottom = target.top + (f.to.bottom - f.to.top);
        }
        if (SetWindowPos(w, nullptr, target.left, target.top, target.right - target.left, target.bottom - target.top,
                         SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS | SWP_DEFERERASE)) {
            if (client) { client->motionQueued = target; client->motionPending = true; }
            ++moved;
        }
    }
    double spent = tileNowMs() - begun;
    if (moved) {
        tileCost.add(spent, moved);
        ++tileFramesTotal;
    }
    if (tileGlide.empty()) {
        tilePump.enable(false);
        KillTimer(sink, TileTimer);
        if (tileOverlaysHidden && host.window) { // overlays that follow windows are placed again on the settled layout
            tileOverlaysHidden = false;
            PostMessageW(host.window, EV_TILING_FRAME, tiling && !coveredMonitor, (LPARAM)GetForegroundWindow());
            if (groupTiling) PostMessageW(host.window, EV_GROUPS, 0, 0);
        }
        if (tileCost.frames) {
            ++tileRunsTotal;
            tileLastRun = tileCost;
            wchar_t line[200];
            swprintf(line, 200, L"tile motion: %d frames, %d window moves, %.2f ms per frame (worst %.2f ms)", tileCost.frames, tileCost.moves,
                     tileCost.averageMs(), tileCost.worstMs);
            startupLog(host, line);
            tileCost.frames = tileCost.moves = 0;
            tileCost.totalMs = tileCost.worstMs = 0;
        }
    }
    publishTileMotion();
}
#include "smart_tiling.hpp"
static void refresh();
#include "ribbon_tiling.hpp"
#include "group_tiling.hpp"
static BOOL CALLBACK tileMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM) {
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(monitor, &mi);
    if (dragging && !liveResizing && (monitor == dragMonitor || MonitorFromWindow(dragging, MONITOR_DEFAULTTONEAREST) == monitor)) return TRUE;
    // Leave the monitor alone while a fullscreen game or video is in front.
    if (coveringForeground(monitor)) return TRUE;
    std::vector<Client*> group;
    for (auto& c : clients)
        if (c.smartFloating && c.deferReason == 2 && !smartTiling && !ribbonTiling && !groupTiling && !IsZoomed(c.w)) {
            c.smartFloating = false; // a classic-layout window that gave up restoring comes back once it is restorable
            c.deferReason = 0;
            c.positionAttempts = 0;
        }
    for (auto& c : clients)
        if (c.space == current && !c.floating && !c.smartFloating && !c.hidden && !IsIconic(c.w) && (c.w != dragging || liveResizing) &&
            IsWindowVisible(c.w) && monitorFor(c) == monitor) {
            // Fullscreen windows retain their geometry and suspend tiling on their monitor.
            RECT r;
            GetWindowRect(c.w, &r);
            if (r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top && r.right >= mi.rcMonitor.right &&
                r.bottom >= mi.rcMonitor.bottom && hasNoCaption(c.w))
                return TRUE;
            group.push_back(&c);
        }
    if (smartTiling) {
        smart::arrange(monitor);
        return TRUE;
    }
    if (ribbonTiling) { ribbon::arrange(monitor); return TRUE; }
    if (groupTiling) { grouped::arrange(monitor); return TRUE; }
    UINT dpi = monitorDpi(monitor);
    auto r = workArea(monitor, dpi);
    layout::Rect area{r.left, r.top, r.right - r.left, r.bottom - r.top};
    int scaledGap = MulDiv(gap, dpi, 96);
    auto inner = layout::tile(area, 1, scaledGap, ratio).front();
    std::vector<layout::Size> minimums;
    group.erase(std::remove_if(group.begin(), group.end(), [&](auto client) {
                    auto minimum = minimumSize(*client, dpi);
                    if (minimum.w <= inner.w && minimum.h <= inner.h) {
                        minimums.push_back(minimum);
                        return false;
                    }
                    RECT bounds{};
                    GetWindowRect(client->w, &bounds);
                    if (bounds.left != inner.x || bounds.top != inner.y)
                        SetWindowPos(client->w, nullptr, inner.x, inner.y, 0, 0,
                                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
                    client->overlapping = true;
                    return true;
                }), group.end());
    auto rects = layout::constrained(area, scaledGap, ratio, mode, minimums, &gridColumns, &gridRows);
    for (size_t i = 0; i < group.size(); ++i) {
        group[i]->overlapping = rects.size() > 1 && rects[0].x == rects[1].x && rects[0].y == rects[1].y;
        auto w = group[i]->w;
        auto a = rects[i];
        if (liveResizing && w == dragging) continue; // the user holds this one
        if (keepUserMaximized(*group[i], RECT{a.x,a.y,a.x+a.w,a.y+a.h})) continue;
        if (IsZoomed(w)) {
            // Same bounded retry as smart::position(): three restores, 250 ms apart, then the window floats. Posting
            // EV_REFRESH here instead spins the UI thread for as long as the window ignores SW_RESTORE.
            auto now = GetTickCount64();
            if (!group[i]->positionedAt || now - group[i]->positionedAt >= 250) {
                if (++group[i]->positionAttempts > 3) {
                    group[i]->smartFloating = true;
                    group[i]->deferReason = 2;
                    group[i]->positionedAt = 0;
                    startupLog(host, L"Tiling: window ignored restore; it stays floating.");
                    SetTimer(sink, 2, 16, nullptr);
                    continue;
                }
                group[i]->positionedAt = now;
                ShowWindowAsync(w, SW_RESTORE);
            }
            SetTimer(sink, 2, 100, nullptr);
            continue;
        }
        group[i]->positionAttempts = 0;
        group[i]->positionedAt = 0;
        group[i]->placed = true;
        group[i]->zoomFitted = false;
        group[i]->nativeMaximized = false;
        RECT outer{};
        GetWindowRect(w, &outer);
        auto target=visibleTarget(*group[i],outer,RECT{a.x,a.y,a.x+a.w,a.y+a.h});
        int x=target.left,y=target.top,width=target.right-target.left,height=target.bottom-target.top;
        if (outer.left == x && outer.top == y && outer.right - outer.left == width &&
            outer.bottom - outer.top == height)
            continue;
        {
            // It was asked for exactly this place before and stayed where it is now, within two pixels: settled.
            RECT want{x, y, x + width, y + height};
            auto near2 = [](LONG a, LONG b) { return a - b <= 2 && b - a <= 2; };
            if (EqualRect(&group[i]->refusedTarget, &want) && EqualRect(&group[i]->refusedOuter, &outer) && near2(outer.left, want.left) &&
                near2(outer.top, want.top) && near2(outer.right, want.right) && near2(outer.bottom, want.bottom))
                continue;
            group[i]->refusedTarget = want;
            group[i]->refusedOuter = outer;
        }
        {
            wchar_t detail[160];
            swprintf(detail, 160, L"win tile have=%ld,%ld,%ldx%ld want=%d,%d,%dx%d zoomed=%d", outer.left, outer.top, outer.right - outer.left,
                     outer.bottom - outer.top, x, y, width, height, (int)IsZoomed(w));
            trace(detail, w);
        }
        placeTile(w, RECT{x, y, x + width, y + height});
    }
    return TRUE;
}
// ---- Workspace switch fade ----
// The windows of the workspace being left must not vanish in the first frame. They belong to other processes, so nothing is
// done to them (no layered alpha on a foreign window, no synchronous call across processes): before they are hidden their pixels
// are copied from the screen into a click-through layered window of our own that sits where they were and fades out over
// motion::Fast, uncovering the new workspace. `[windows] motion=off` and "Show animations" off skip it (instant, as before).
constexpr UINT_PTR SwitchFadeTimer = 13;
static HWND switchFadeWindow = nullptr;
static HDC switchFadeDc = nullptr;
static HBITMAP switchFadeBitmap = nullptr;
static HGDIOBJ switchFadeOld = nullptr;
static POINT switchFadeAt{};
static SIZE switchFadeSize{};
static ULONGLONG switchFadeStart = 0;
static void switchFadeEnd() {
    KillTimer(sink, SwitchFadeTimer);
    if (switchFadeWindow) ShowWindow(switchFadeWindow, SW_HIDE);
    if (switchFadeDc) {
        if (switchFadeOld) SelectObject(switchFadeDc, switchFadeOld);
        DeleteDC(switchFadeDc);
    }
    if (switchFadeBitmap) DeleteObject(switchFadeBitmap);
    switchFadeDc = nullptr;
    switchFadeBitmap = nullptr;
    switchFadeOld = nullptr;
}
static void switchFadeDraw(BYTE alpha) {
    POINT origin{0, 0};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, alpha, AC_SRC_ALPHA};
    UpdateLayeredWindow(switchFadeWindow, nullptr, &switchFadeAt, &switchFadeSize, switchFadeDc, &origin, 0, &blend, ULW_ALPHA);
}
static void switchFadeBegin(const std::vector<RECT>& rects) {
    if (rects.empty() || !tileMotionOn || motion::reducedMotion()) return;
    bool busy = switchFadeDc != nullptr;
    switchFadeEnd(); // a switch inside the previous fade: that one ends at once, this one is not animated
    if (busy) return;
    RECT virtualScreen{GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN), 0, 0};
    virtualScreen.right = virtualScreen.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
    virtualScreen.bottom = virtualScreen.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    std::vector<RECT> parts;
    RECT bounds{};
    for (auto r : rects) {
        RECT clipped;
        if (!IntersectRect(&clipped, &r, &virtualScreen) || clipped.right - clipped.left < 8 || clipped.bottom - clipped.top < 8) continue;
        parts.push_back(clipped);
        UnionRect(&bounds, &bounds, &clipped);
    }
    if (parts.empty()) return;
    int width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
    uint32_t* pixels = nullptr;
    HDC screenDc = GetDC(nullptr);
    switchFadeDc = CreateCompatibleDC(screenDc);
    switchFadeBitmap = CreateDIBSection(screenDc, &info, DIB_RGB_COLORS, (void**)&pixels, nullptr, 0);
    if (!switchFadeDc || !switchFadeBitmap || !pixels) {
        ReleaseDC(nullptr, screenDc);
        switchFadeEnd();
        return;
    }
    switchFadeOld = SelectObject(switchFadeDc, switchFadeBitmap);
    for (auto& part : parts) { // only the window rectangles are copied; the rest of the layer stays transparent
        BitBlt(switchFadeDc, part.left - bounds.left, part.top - bounds.top, part.right - part.left, part.bottom - part.top, screenDc, part.left, part.top,
               SRCCOPY | CAPTUREBLT);
        for (int y = part.top - bounds.top; y < part.bottom - bounds.top; ++y)
            for (int x = part.left - bounds.left; x < part.right - bounds.left; ++x) pixels[(size_t)y * width + x] |= 0xFF000000u;
    }
    ReleaseDC(nullptr, screenDc);
    if (!switchFadeWindow) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"NotNow.SwitchFade";
        RegisterClassW(&wc);
        switchFadeWindow = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT, wc.lpszClassName, L"",
                                           WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, wc.hInstance, nullptr);
    }
    if (!switchFadeWindow) {
        switchFadeEnd();
        return;
    }
    switchFadeAt = POINT{bounds.left, bounds.top};
    switchFadeSize = SIZE{width, height};
    switchFadeDraw(255);
    ShowWindow(switchFadeWindow, SW_SHOWNOACTIVATE);
    SetWindowPos(switchFadeWindow, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE); // own window: not a cross-process call
    switchFadeStart = GetTickCount64();
    SetTimer(sink, SwitchFadeTimer, 15, nullptr);
}
static void switchFadeTick() {
    if (!switchFadeWindow || !switchFadeDc) {
        switchFadeEnd();
        return;
    }
    float t = (float)(GetTickCount64() - switchFadeStart) / (motion::Fast * 1000.f);
    if (t >= 1.f) {
        switchFadeEnd();
        return;
    }
    switchFadeDraw((BYTE)std::lround(255.f * (1.f - motion::ease(t))));
}
static void followForeground(HWND window, HWND foreground);
static void refresh() {
    if (arranging) return;
    arranging = true;
    minimumQueries = 2;
    legacyQueries = 0;
    minimumPending = false;
    if (dragging) {
        auto client = find(dragging);
        if (!client || client->generation != dragGeneration) { dragging = nullptr; dragGeneration = 0; }
        else if (GetTickCount64() - dragStartedAt > 2000) {
            // A MOVESIZEEND that never arrives (hung or killed move loop) must not freeze tiling on the monitor.
            GUITHREADINFO info{sizeof(info)};
            if (!GetGUIThreadInfo(GetWindowThreadProcessId(dragging, nullptr), &info) || !(info.flags & GUI_INMOVESIZE)) {
                dragging = nullptr;
                dragGeneration = 0;
            }
        }
    }
    clients.erase(std::remove_if(clients.begin(), clients.end(), [](auto& c) { return !valid(c); }), clients.end());
    monitors.clear();
    EnumDisplayMonitors(nullptr, nullptr, listMonitor, 0);
    auto previousMonitors = monitorRegistry.entries();
    monitorRegistry.refresh(monitors);
    ribbon::cleanup();
    grouped::cleanup();
    smart::upgradedIdentities(previousMonitors);
    if (smartTiling) smart::externalMoves(previousMonitors);
    dpiProbes.erase(std::remove_if(dpiProbes.begin(), dpiProbes.end(), [](auto& probe) {
                        if (std::find(monitors.begin(), monitors.end(), probe.monitor) != monitors.end()) return false;
                        DestroyWindow(probe.window);
                        return true;
                    }), dpiProbes.end());
    // A window pushed out for lack of space is not lost for good: after a display or configuration change it is
    // offered to the layout again (when it still does not fit, defer() puts it back with the new epoch).
    for (auto& client : clients)
        if (client.smartFloating && !client.floating && client.deferReason == 1 && client.deferEpoch != displayEpoch) {
            client.smartFloating = false;
            client.deferReason = 0;
            client.positionAttempts = 0;
            client.positionedAt = 0;
            client.minimumChecked = 0;
        }
    processesFresh = false;
    graceWaiting = false;
    EnumWindows(discover, 0);
    scanStarted = true;
    for (auto it = firstSeen.begin(); it != firstSeen.end();)
        it = IsWindow(it->first) && IsWindowVisible(it->first) && !find(it->first) ? std::next(it) : firstSeen.erase(it);
    if (graceWaiting && tiling) SetTimer(sink, 2, (UINT)(UnfocusedGraceMs / 4 + 1), nullptr);
    processes.clear();
    for (auto& client : clients) assignGeneration(client);
    minimumInitialOnly = (smartTiling || ribbonTiling || groupTiling) && std::any_of(clients.begin(), clients.end(), [](const auto& client) {
        return client.space == current && !client.floating && !client.smartFloating && !client.hidden &&
               !IsIconic(client.w) && IsWindowVisible(client.w) && !smart::fullscreen(client) && !client.minimumChecked;
    });
    if (auto active = find(GetForegroundWindow()))
        if (active->space == current && !active->hidden && !active->pinned && !active->scratchpad) focused[current] = active->w;
    { // the windows about to be hidden for another workspace: their pixels are copied before the first SW_HIDE is posted
        std::vector<RECT> leaving;
        for (auto& c : clients)
            if (!c.scratchpad && !c.pinned && c.space != current && !c.hidden && IsWindowVisible(c.w) && !IsIconic(c.w) && !isGame(c) && !borderlessFullscreen(c.w)) {
                RECT rect;
                if (GetWindowRect(c.w, &rect)) leaving.push_back(rect);
            }
        switchFadeBegin(leaving);
    }
    for (auto& c : clients) {
        if (c.scratchpad) {
            if (pads[c.scratchpad - 1].shown) {
                c.space = current;
                show(c);
            } else
                hide(c);
        } else if (c.pinned) {
            c.space = current; // visible on every workspace
            show(c);
        } else if (c.space == current)
            show(c);
        else if (!reclaimed(c))
            hide(c);
    }
    ribbon::releaseInactive();
    if (tiling) EnumDisplayMonitors(nullptr, nullptr, tileMonitor, 0);
    for (auto& client : clients)
        if (valid(client)) {
            if (client.floating || ((smartTiling || ribbonTiling || groupTiling) && client.smartFloating)) SetPropW(client.w, L"NotNow.Floating", (HANDLE)1);
            else RemovePropW(client.w, L"NotNow.Floating");
            // The window overview (NotNowOverview.exe) reads where every window lives, also the hidden ones.
            if ((UINT_PTR)GetPropW(client.w, L"NotNow.Workspace") != (UINT_PTR)(client.space + 1))
                SetPropW(client.w, L"NotNow.Workspace", (HANDLE)(UINT_PTR)(client.space + 1));
        }
    if (tiling && minimumPending) SetTimer(sink, 2, 16, nullptr);
    WPARAM occupied = 0;
    for (auto& c : clients)
        if (c.space >= 0 && c.space < 32) occupied |= (WPARAM)1 << c.space;
    SetPropW(host.window, L"NotNow.CurrentSpace", (HANDLE)(UINT_PTR)(current + 1));
    PostMessageW(host.window, EV_STATUS, current, tiling ? 1 | (ribbonTiling ? 2 : 0) : 0); // bit 0 tiling, bit 1 ribbon
    ribbonwheel::sync(sink, tiling && ribbonTiling, modifierFor(host.config, host.shell));
    PostMessageW(host.window, EV_SPACES, occupied, 0);
    // While windows glide, the frame stays hidden: the glide end places it on the settled layout. Showing it here would draw it
    // on the old rectangle (a stale box that trails the moving windows, worst when a new window opens and everything reflows).
    if (!tileOverlaysHidden) PostMessageW(host.window, EV_TILING_FRAME, tiling, (LPARAM)GetForegroundWindow());
    if (groupTiling || groupsPublished) PostMessageW(host.window,EV_GROUPS,0,0);
    groupsPublished = groupTiling;
    arranging = false;
    paintEffects();
    if (auto target = followTarget) {
        followTarget = nullptr;
        followForeground(target, GetForegroundWindow());
    }
}
#include "smart_tiling_memory.hpp"
// ---- Scratchpad ----
// First press: run `[scratchpad] command=`, wait for the window it opens (a window that did not exist before, optionally
// narrowed by process=/class=), take it over as a floating topmost window centred on the monitor under the pointer. Next
// press: hide it (not close). Next: show it on the current workspace and monitor, where the user left it. A window the
// user closed starts the command again.
static Client* padClient(Pad& pad) {
    if (!pad.window) return nullptr;
    auto client = find(pad.window);
    if (!client || !client->scratchpad) {
        pad.window = nullptr;
        pad.shown = false;
        return nullptr;
    }
    return client;
}
static BOOL CALLBACK collectWindow(HWND w, LPARAM list) {
    ((std::vector<HWND>*)list)->push_back(w);
    return TRUE;
}
struct PadSearch {
    const Pad* pad;
    HWND found;
};
static BOOL CALLBACK padCandidate(HWND w, LPARAM data) {
    auto search = (PadSearch*)data;
    if (search->found || !appWindow(w) || !pinnable(w) ||
        std::find(search->pad->before.begin(), search->pad->before.end(), w) != search->pad->before.end())
        return TRUE;
    if (auto known = find(w); known && known->scratchpad) return TRUE; // another scratchpad's window
    wchar_t cls[256]{};
    GetClassNameW(w, cls, 256);
    if (!wildcard(search->pad->cls, cls)) return TRUE;
    if (search->pad->process != L"*") {
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        if (!wildcard(search->pad->process, processName(pid))) return TRUE;
    }
    search->found = w;
    return TRUE;
}
static void placePad(Pad& pad, Client& client) {
    POINT cursor{};
    GetCursorPos(&cursor);
    auto monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    auto area = boxOf(workArea(monitor, monitorDpi(monitor)));
    auto box = pad.placed && scratchpad::usable(pad.part) ? scratchpad::fromFraction(area, pad.part)
                                                          : scratchpad::centered(area, pad.widthPercent, pad.heightPercent);
    if (IsIconic(client.w) || IsZoomed(client.w)) ShowWindowAsync(client.w, SW_RESTORE);
    moveVisible(client.w, box, HWND_TOPMOST);
}
static void claimPad(int index, HWND window) {
    auto& pad = pads[index];
    auto client = find(window);
    if (!client) client = adopt(window, true);
    if (!client) {
        pad.launching = false;
        startupLog(host, L"Scratchpad: could not take over the new window.");
        return;
    }
    if (client->pinned) setPinned(*client, false);
    client->scratchpad = index + 1;
    client->floating = true;
    resetPlacement(*client);
    SetPropW(window, L"NotNow.Scratchpad", (HANDLE)(UINT_PTR)(index + 1));
    pad.window = window;
    pad.pid = client->pid;
    pad.launching = false;
    pad.shown = true;
    client->space = current;
    placePad(pad, *client);
    refresh();
    focusWindow(window);
}
static void padTick() {
    bool waiting = false;
    for (int index = 0; index < scratchpad::Count; ++index) {
        auto& pad = pads[index];
        if (!pad.launching) continue;
        PadSearch search{&pad, nullptr};
        EnumWindows(padCandidate, (LPARAM)&search);
        if (search.found) claimPad(index, search.found);
        else if (GetTickCount64() > pad.deadline) {
            pad.launching = false;
            startupLog(host, L"Scratchpad: the command did not open a window in time.");
        }
        waiting = waiting || pad.launching;
    }
    if (!waiting) KillTimer(sink, 3);
}
static void startPad(int index) {
    auto& pad = pads[index];
    std::wstring file, arguments;
    if (!scratchpad::split(pad.command, file, arguments,
                           [](const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; })) {
        startupLog(host, L"Scratchpad: no command is configured ([scratchpad] command=).");
        return;
    }
    pad.before.clear();
    EnumWindows(collectWindow, (LPARAM)&pad.before);
    // run() starts it on a worker thread; a program that cannot be started is reported there (a box, never a freeze here).
    if (!run(sink, file, arguments.empty() ? nullptr : arguments.c_str())) {
        startupLog(host, L"Scratchpad: could not start the command.");
        return;
    }
    pad.launching = true;
    pad.deadline = GetTickCount64() + 15000;
    SetTimer(sink, 3, 100, nullptr);
}
static void hidePad(Pad& pad, Client& client) {
    // Remember where the user left it (a drag or resize during the session), as a share of the monitor's work area.
    if (IsWindowVisible(client.w) && !IsIconic(client.w) && !IsZoomed(client.w)) {
        RECT visible{};
        if (FAILED(DwmGetWindowAttribute(client.w, DWMWA_EXTENDED_FRAME_BOUNDS, &visible, sizeof(visible)))) GetWindowRect(client.w, &visible);
        auto monitor = MonitorFromWindow(client.w, MONITOR_DEFAULTTONEAREST);
        auto part = scratchpad::toFraction(boxOf(workArea(monitor, monitorDpi(monitor))), boxOf(visible));
        if (scratchpad::usable(part)) {
            pad.part = part;
            pad.placed = true;
        }
    }
    pad.shown = false;
    refresh();
}
static void togglePad(int index) {
    auto& pad = pads[index];
    if (pad.launching) return;
    auto client = padClient(pad);
    if (!client) {
        if (pad.command.empty()) startupLog(host, L"Scratchpad: no command is configured ([scratchpad] command=).");
        else startPad(index);
        return;
    }
    if (!pad.shown) {
        pad.shown = true;
        client->space = current;
        placePad(pad, *client);
        auto window = client->w;
        refresh();
        focusWindow(window);
    } else
        hidePad(pad, *client);
}
// `keep`: the window the user just chose; it stays focused instead of the one remembered for the workspace.
static void switchSpace(int space, HWND keep = nullptr) {
    if (space < 0 || space >= spaces) return;
    std::vector<HWND> restored;
    for (auto& client : clients)
        if (client.space == space && client.hidden) restored.push_back(client.w);
    auto available = [&](const Client& client) {
        return client.space == current && !client.hidden && (!IsIconic(client.w) || ((ribbonTiling || groupTiling) && client.ribbonParked) || isGame(client)) &&
               (IsWindowVisible(client.w) || std::find(restored.begin(), restored.end(), client.w) != restored.end());
    };
    if (auto active = find(GetForegroundWindow()))
        if (active->space == current && !active->hidden && !active->pinned && !active->scratchpad) focused[current] = active->w;
    current = space;
    refresh();
    if (keep)
        if (auto chosen = find(keep))
            if (available(*chosen)) {
                focusWindow(keep);
                return;
            }
    if (auto previous = find(focused[current]))
        if (available(*previous)) {
            focusWindow(previous->w);
            return;
        }
    for (auto& c : clients)
        if (available(c)) {
            focusWindow(c.w);
            break;
        }
}
// The foreground window belongs to another workspace: show that workspace, leave the window itself alone.
static void followForeground(HWND window, HWND foreground) {
    auto client = find(window);
    if (!client || window != foreground || client->pinned || client->scratchpad || client->space == current) return;
    if (client->space < 0 || client->space >= spaces || !IsWindowVisible(window) || dragging) return;
    if (client->hidden && GetTickCount64() - client->hiddenAt < 750) return;
    trace(L"win follow", window);
    switchSpace(client->space, window);
}
// ---- "Why is this window here?" (window_reason.hpp; asked by the panel's task menu, answered on this thread) -----------
static void copyName(wchar_t* to, const std::wstring& from) {
    wcsncpy(to, from.c_str(), whyhere::NameLength);
    to[whyhere::NameLength] = 0;
}
static void explainWindow(HWND w, whyhere::Facts& f) {
    f = {};
    f.layout = smartTiling ? whyhere::Smart : ribbonTiling ? whyhere::Ribbon : groupTiling ? whyhere::Groups : whyhere::Classic;
    f.tilingOn = tiling;
    f.currentSpace = current + 1;
    f.monitors = (int)monitors.size();
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    auto process = processName(pid);
    copyName(f.process, process);
    auto client = find(w);
    if (!client) {
        const rules::Rule* rule = IsWindow(w) ? ruleFor(w, process) : nullptr;
        if (rule) copyName(f.ruleNow, rule->name);
        f.managed = rule && rule->ignore ? whyhere::RuleIgnores : !inScope(process) ? whyhere::OutOfScope : whyhere::NotManageable;
        return;
    }
    f.managed = whyhere::Managed;
    f.space = client->space + 1;
    f.hidden = client->hidden || client->space != current;
    f.minimized = IsIconic(w) != 0;
    f.floating = client->floating;
    f.floatSource = client->floatSource;
    f.pinned = client->pinned;
    f.scratchpad = client->scratchpad;
    f.deferred = client->smartFloating && !client->floating ? client->deferReason : whyhere::DeferNone;
    if (client->minimumChecked && f.deferred) {
        f.minWidth = client->minimumTrack.x;
        f.minHeight = client->minimumTrack.y;
    }
    auto monitor = monitorFor(*client);
    for (size_t index = 0; index < monitors.size(); ++index)
        if (monitors[index] == monitor) f.monitor = (int)index + 1;
    if (monitor) {
        auto area = workArea(monitor, monitorDpi(monitor));
        f.areaWidth = area.right - area.left;
        f.areaHeight = area.bottom - area.top;
    }
    copyName(f.rule, client->ruleName);
    if (!client->ruleName.empty())
        for (auto& rule : windowRules)
            if (rules::sameName(rule.name, client->ruleName)) {
                f.ruleFloating = rule.floating;
                f.ruleWorkspace = rule.workspace;
                f.ruleMonitor = rule.monitor;
                f.rulePin = rule.pin;
            }
    if (client->ruleName.empty())
        if (auto rule = ruleFor(w, process)) copyName(f.ruleNow, rule->name);
}
// A floating rule for this window's program and class, applied to the window at once.
static void ruleFromWindow(HWND w) {
    auto client = find(w);
    if (!client || client->pinned || client->scratchpad || !client->ruleName.empty()) return;
    auto process = processName(client->pid);
    wchar_t cls[256]{};
    GetClassNameW(w, cls, 256);
    if (process.empty()) return;
    auto list = rules::load(host.config, spaces);
    rules::Rule rule;
    rule.name = rules::uniqueName(list, process);
    rule.process = process;
    rule.cls = cls[0] ? cls : L"*";
    rule.floating = 1;
    list.push_back(rule);
    if (!rules::save(host.config, list, spaces)) {
        startupLog(host, L"Rule from window: could not write the rule.");
        return;
    }
    loadRules();
    client->ruleName = rule.name;
    client->ruleStamp = ruleStamp(rule);
    client->floating = true;
    client->floatSource = whyhere::SourceRule;
    resetPlacement(*client);
    refresh();
}
static void bindKeys();
static bool winNumbersTasks = false;
static void action(int c, HWND target = nullptr) {
    if (!target && gameInFront()) return; // keyboard shortcuts never reach into a fullscreen game
    if (groupTiling && c >= GroupBegin && c <= GroupSelect) {
        grouped::command(c, target ? target : GetForegroundWindow());
        refresh();
    } else if (c == MinimizeManaged) {
        if (auto client = find(target)) { ribbon::clearParking(*client); ShowWindowAsync(client->w, SW_MINIMIZE); refresh(); }
    } else if (c >= Scratchpad && c < Scratchpad + scratchpad::Count)
        togglePad(c - Scratchpad);
    else if (c == RuleFromWindow) {
        auto window = target ? target : GetForegroundWindow();
        if (window) ruleFromWindow(window);
    } else if (c == TogglePin) {
        auto window = target ? target : GetForegroundWindow();
        auto client = find(window);
        if (!client && window && appWindow(window)) { // focused a moment ago and not scanned yet
            refresh();
            client = find(window);
        }
        if (client && !client->scratchpad) {
            setPinned(*client, !client->pinned);
            refresh();
        } else if (!client && window && appWindow(window) && pinnable(window) && outOfReach(window))
            PostMessageW(host.window, EV_TILING_NOTICE, 15, 0); // an elevated program: say so, no error
    } else if (c == SaveTilingLayout || c == RestoreTilingLayout)
        smart::memoryCommand(c);
    else if (c >= Workspace && c < Workspace + spaces)
        switchSpace(c - Workspace);
    else if (c >= MoveWorkspace && c < MoveWorkspace + spaces) {
        if (auto cl = find(target ? target : GetForegroundWindow())) {
            HWND moved = cl->w;
            bool hadFocus = moved == GetForegroundWindow();
            int from = cl->space;
            if (smartTiling) smart::moveSpace(*cl, c - MoveWorkspace);
            else {
                if (groupTiling) grouped::clearHistory(cl->space, c - MoveWorkspace);
                if (ribbonTiling) { ribbon::histories[cl->space].clear(); ribbon::histories[c - MoveWorkspace].clear(); }
                cl->space = c - MoveWorkspace;
            }
            refresh();
            if (hadFocus && from == current && c - MoveWorkspace != current) { // the window left: focus goes to the one remembered here, not to whatever Windows picks
                auto usable = [&](const Client& k) { return k.space == current && !k.hidden && !k.scratchpad && IsWindowVisible(k.w) && !IsIconic(k.w); };
                HWND next = nullptr;
                if (auto previous = find(focused[current]); previous && previous->w != moved && usable(*previous)) next = previous->w;
                else
                    for (auto& k : clients)
                        if (k.w != moved && !k.pinned && usable(k)) { next = k.w; break; }
                if (next) focusWindow(next);
            }
        }
    } else if (c == ToggleTile || (c == DisableTiling && tiling)) {
        grouped::pendingJoin = 0;
        ribbon::resetTransitions();
        tiling = c == ToggleTile ? !tiling : false;
        if (tiling) checkLayoutConflict();
        if (!writeConfigValue(host.config, L"windows", L"tiling", tiling ? L"1" : L"0"))
            startupLog(host, L"Failed to save tiling state.");
        refresh();
    } else if (c == NextLayout) {
        grouped::pendingJoin = 0;
        ribbon::resetTransitions();
        if (groupTiling) { groupTiling = false; ribbonTiling = false; smartTiling = false; mode = layout::Mode::Master; }
        else if (ribbonTiling) { ribbonTiling = false; smartTiling = false; mode = layout::Mode::Master; }
        else if (smartTiling) { smartTiling = false; mode = layout::Mode::Master; }
        else if (mode == layout::Mode::Monocle) smartTiling = true;
        else mode = (layout::Mode)((int)mode + 1);
        persistMode();
        unbindAll(sink);
        bindKeys();
        refresh();
    } else if (c >= LayoutMaster && c <= LayoutGroups) {
        grouped::pendingJoin = 0;
        ribbon::resetTransitions();
        groupTiling = c == LayoutGroups;
        ribbonTiling = c == LayoutRibbon;
        smartTiling = c == LayoutSmart;
        if (!smartTiling && !ribbonTiling && !groupTiling) mode = (layout::Mode)(c - LayoutMaster);
        persistMode();
        unbindAll(sink);
        bindKeys();
        refresh();
    } else if (c == GrowMaster || c == ShrinkMaster) {
        if (groupTiling) grouped::command(c,target ? target : GetForegroundWindow());
        else if (ribbonTiling) {
            ribbonPercent = std::clamp(ribbonPercent + (c == GrowMaster ? 5 : -5), 25, 100);
            writeConfigValue(host.config, L"windows", L"ribbonPercent", std::to_wstring(ribbonPercent).c_str());
        } else if (smartTiling) smart::adjust(target ? target : GetForegroundWindow(), c == GrowMaster ? 500 : -500);
        else setRatio(ratio + (c == GrowMaster ? 5 : -5));
        refresh();
    } else if (c == ToggleFloat) {
        if (auto cl = find(target ? target : GetForegroundWindow())) {
            if (cl->pinned || cl->scratchpad) return; // pinned and scratchpad windows always float: unpin first
            if ((smartTiling || ribbonTiling || groupTiling) && cl->smartFloating && !cl->floating) cl->floating = false;
            else cl->floating = !cl->floating;
            cl->floatSource = cl->floating ? whyhere::SourceUser : whyhere::SourceNone;
            cl->smartFloating = false;
            cl->positionAttempts = 0;
            cl->positionedAt = 0;
            cl->ribbonFailed = false;
            if (!cl->ribbonParked) cl->ribbonGoal = 0;
            cl->ribbonAt = 0;
            cl->monitorMovePending = smartTiling && !cl->floating;
            cl->minimumChecked = 0;
            refresh();
        }
    } else if (c == RetryTiling && (smartTiling || ribbonTiling || groupTiling)) {
        if (auto client = find(target))
            if (client->smartFloating && !client->floating) {
                client->smartFloating = false;
                client->positionAttempts = 0;
                client->positionedAt = 0;
                client->minimumChecked = 0;
                client->monitorMovePending = true;
                client->ribbonFailed = false; if (!client->ribbonParked) client->ribbonGoal = 0; client->ribbonAt = 0;
                refresh();
            }
    } else if (groupTiling && ((c >= FocusLeft && c <= UndoTiling) || c == FocusNext || c == FocusPrevious)) {
        grouped::command(c, target ? target : GetForegroundWindow());
        refresh();
    } else if (ribbonTiling && ((c >= FocusLeft && c <= UndoTiling) || c == FocusNext || c == FocusPrevious)) {
        ribbon::command(c, target ? target : GetForegroundWindow());
        refresh();
    } else if (((c >= FocusLeft && c <= UndoTiling) || c == FocusNext || c == FocusPrevious) && smartTiling) {
        smart::command(c, target ? target : GetForegroundWindow());
        refresh();
    } else if (c == FocusNext || c == FocusPrevious) {
        std::vector<HWND> list;
        for (auto& cl : clients)
            if (valid(cl) && cl.space == current && !cl.hidden && IsWindowVisible(cl.w) && !IsIconic(cl.w))
                list.push_back(cl.w);
        if (list.empty()) return;
        auto it = std::find(list.begin(), list.end(), GetForegroundWindow());
        int i = it == list.end() ? (c == FocusNext ? 0 : (int)list.size() - 1)
                                : ((int)(it - list.begin()) + (c == FocusNext ? 1 : (int)list.size() - 1)) %
                                      (int)list.size();
        focusWindow(list[i]);
    }
}
// ---- A floating window dragged to an edge of the screen joins the layout ----------------------------------------------------
// Only a window the user (or a rule) made floating can come back this way; a dialog, a fixed-size window or a game never.
static HWND floatDrag = nullptr;
// A floating window only joins the layout when the pointer rested at the edge (the highlight shows it) or Shift is held: a window
// that is merely let go near the edge stays where it is.
constexpr ULONGLONG FloatEdgeDwell = 350;
static int floatZone = 0;
static ULONGLONG floatZoneSince = 0;
static bool floatEdgeArmed(int zone) {
    ULONGLONG now = GetTickCount64();
    if (!zone) { floatZone = 0; return false; }
    if (zone != floatZone) { floatZone = zone; floatZoneSince = now; }
    return now - floatZoneSince >= FloatEdgeDwell;
}
static bool floatMayTile(const Client& c) {
    return c.floating && !c.scratchpad && !c.pinned && (c.floatSource == whyhere::SourceUser || c.floatSource == whyhere::SourceRule);
}
// 0 = not at an edge; else 1 left, 2 right, 3 top, 4 bottom of the work area of the monitor under the pointer.
static int edgeZone(POINT p, HMONITOR& monitor, RECT& area) {
    monitor = MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST);
    UINT dpi = monitorDpi(monitor);
    area = workArea(monitor, dpi);
    int band = MulDiv(40, dpi, 96);
    if (p.x < area.left + band) return 1;
    if (p.x >= area.right - band) return 2;
    if (p.y < area.top + band) return 3;
    if (p.y >= area.bottom - band) return 4;
    return 0;
}
// The tiled windows of `monitor` in layout order (what tileMonitor lays out), as indices into `clients`.
static std::vector<size_t> tiledOn(HMONITOR monitor) {
    std::vector<size_t> list;
    for (size_t i = 0; i < clients.size(); ++i) {
        auto& c = clients[i];
        if (c.space == current && !c.floating && !c.smartFloating && !c.hidden && !IsIconic(c.w) && IsWindowVisible(c.w) && monitorFor(c) == monitor)
            list.push_back(i);
    }
    return list;
}
// What a floating window dragged to an edge gets: in the classic layouts the slot it would take (first for the left and top
// edge, last for the right and bottom), in the others the half of the screen at that edge (the layout places it there).
static BOOL floatTilePreview(HWND window, POINT point, TilingPreview& result) {
    result = TilingPreview{};
    auto client = find(window);
    if (!tiling || floatDrag != window || !client || !floatMayTile(*client)) return FALSE;
    HMONITOR monitor = nullptr;
    RECT area{};
    int zone = edgeZone(point, monitor, area);
    if (!floatEdgeArmed(zone)) return FALSE;
    RECT slot = area;
    if (!smartTiling && !ribbonTiling && !groupTiling) {
        UINT dpi = monitorDpi(monitor);
        auto count = tiledOn(monitor).size();
        std::vector<layout::Size> minimums(count + 1, layout::Size{1, 1});
        auto rects = layout::constrained(layout::Rect{area.left, area.top, area.right - area.left, area.bottom - area.top}, MulDiv(gap, dpi, 96), ratio, mode, minimums);
        size_t index = zone == 1 || zone == 3 ? 0 : count;
        if (index >= rects.size()) return FALSE;
        slot = {rects[index].x, rects[index].y, rects[index].x + rects[index].w, rects[index].y + rects[index].h};
    } else {
        if (zone == 1) slot.right = (area.left + area.right) / 2;
        else if (zone == 2) slot.left = (area.left + area.right) / 2;
        else if (zone == 3) slot.bottom = (area.top + area.bottom) / 2;
        else slot.top = (area.top + area.bottom) / 2;
    }
    result.zone = tiletree::DropZone::None;
    result.bounds = slot;
    result.allowed = TRUE;
    return TRUE;
}
static void dropFloating(Client& client, POINT point) {
    HMONITOR monitor = nullptr;
    RECT area{};
    int zone = edgeZone(point, monitor, area);
    bool rested = zone && zone == floatZone && GetTickCount64() - floatZoneSince >= FloatEdgeDwell;
    floatZone = 0;
    if (!zone || (!rested && GetKeyState(VK_SHIFT) >= 0)) return;
    HWND w = client.w;
    client.floating = false;
    client.floatSource = whyhere::SourceNone;
    client.monitorOverride = monitor;
    client.positionedAt = 0;
    client.positionAttempts = 0;
    if (!smartTiling && !ribbonTiling && !groupTiling) { // classic: the window takes the first or the last slot of the monitor
        auto list = tiledOn(monitor);
        auto self = std::find_if(clients.begin(), clients.end(), [&](const Client& c) { return c.w == w; });
        if (!list.empty() && self != clients.end()) {
            size_t from = self - clients.begin();
            size_t to = zone == 1 || zone == 3 ? list.front() : list.back();
            if (from < to) std::rotate(clients.begin() + from, clients.begin() + from + 1, clients.begin() + to + 1);
            else if (from > to) std::rotate(clients.begin() + to, clients.begin() + from, clients.begin() + from + 1);
        }
    }
    refresh();
}
// Master layout: the master share that matches the dragged window's visible frame, taken from the master column's right edge: the
// dragged window is the master (its width) or a stack window whose left edge moved (the room left of it). 0 = not a split resize.
static int liveRatioFor(HWND w, const RECT& visible, HMONITOR mon) {
    if (mode != layout::Mode::Master || smartTiling || ribbonTiling || groupTiling || !dragSplit) return 0;
    HWND master = nullptr;
    int count = 0;
    for (auto& cl : clients)
        if (cl.space == current && !cl.floating && !cl.hidden && !cl.overlapping && !IsIconic(cl.w) && IsWindowVisible(cl.w) && monitorFor(cl) == mon) {
            if (!master) master = cl.w;
            ++count;
        }
    if (count < 2 || !master) return 0;
    UINT dpi = monitorDpi(mon);
    auto area = workArea(mon, dpi);
    int edge = std::clamp(MulDiv(gap, dpi, 96), 0, (int)std::max(0L, std::min(area.right - area.left, area.bottom - area.top) / 8));
    int width = area.right - area.left - 3 * edge;
    if (width <= 0) return 0;
    long masterWidth = w == master ? visible.right - visible.left : visible.left - edge - (area.left + edge);
    return (int)(((long long)masterWidth * 100 + width / 2) / width);
}
// The grip: a small rounded handle with three dots on the border that moves while a tiled window is resized (a layered window of its
// own, drawn here pixel by pixel: this module has no Direct2D). It never takes a click, and goes when the button is let go.
static HWND gripWindow = nullptr;
static void gripHide() {
    if (gripWindow) ShowWindow(gripWindow, SW_HIDE);
}
static void gripShow(POINT center, UINT dpi, bool wide = false) {
    if (!gripWindow) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"NotNow.ResizeGrip";
        RegisterClassW(&wc);
        gripWindow = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT, wc.lpszClassName, L"", WS_POPUP, 0, 0, 1, 1,
                                     nullptr, nullptr, wc.hInstance, nullptr);
        if (!gripWindow) return;
    }
    int shortSide = MulDiv(10, dpi, 96), longSide = MulDiv(56, dpi, 96);
    int w = wide ? longSide : shortSide, h = wide ? shortSide : longSide; // a tall handle on a vertical border, a wide one on a horizontal border
    DWORD color = 0;
    BOOL opaque = FALSE;
    if (FAILED(DwmGetColorizationColor(&color, &opaque))) color = 0xFF3B82F6;
    int red = (color >> 16) & 255, green = (color >> 8) & 255, blue = color & 255;
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
    uint32_t* pixels = nullptr;
    HDC screenDc = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screenDc);
    HBITMAP bitmap = CreateDIBSection(screenDc, &info, DIB_RGB_COLORS, (void**)&pixels, nullptr, 0);
    if (!bitmap || !pixels) {
        if (bitmap) DeleteObject(bitmap);
        DeleteDC(dc);
        ReleaseDC(nullptr, screenDc);
        return;
    }
    auto old = SelectObject(dc, bitmap);
    float radius = shortSide / 2.f, dot = std::max(1.2f, 1.7f * dpi / 96.f);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            // coverage of the rounded pill (capsule) with a one pixel soft edge
            float px = (wide ? y : x) + .5f, py = (wide ? x : y) + .5f; // the capsule is drawn upright; a wide handle is the same picture turned
            float cy = std::clamp(py, radius, longSide - radius);
            float distance = std::sqrt((px - radius) * (px - radius) + (py - cy) * (py - cy)) - radius;
            float cover = std::clamp(.5f - distance, 0.f, 1.f);
            float alpha = .92f * cover, r = (float)red, g = (float)green, b = (float)blue;
            for (int k = -1; k <= 1; ++k) { // three light dots down the middle
                float dy = py - (longSide / 2.f + k * 7.f * dpi / 96.f), d = std::sqrt((px - radius) * (px - radius) + dy * dy) - dot;
                float on = std::clamp(.5f - d, 0.f, 1.f) * cover;
                r += (255.f - r) * on;
                g += (255.f - g) * on;
                b += (255.f - b) * on;
            }
            pixels[y * w + x] = ((uint32_t)std::lround(alpha * 255) << 24) | ((uint32_t)std::lround(r * alpha) << 16) | ((uint32_t)std::lround(g * alpha) << 8) | (uint32_t)std::lround(b * alpha);
        }
    POINT at{center.x - w / 2, center.y - h / 2}, from{0, 0};
    SIZE size{w, h};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(gripWindow, screenDc, &at, &size, dc, &from, 0, &blend, ULW_ALPHA);
    SetWindowPos(gripWindow, HWND_TOPMOST, at.x, at.y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    ReleaseDC(nullptr, screenDc);
}
// What the live resize puts back before the drop is settled: the layouts keep their own undo steps and measure the drop against the
// layout as it was when the drag began, so the live frames must not leave their changes in the models.
static std::optional<tiletree::Tree> liveTree;
static std::optional<tiletree::Solution> liveLast;
using LiveBoard = std::decay_t<decltype(grouped::stateFor(HMONITOR{}).board)>;
static std::optional<LiveBoard> liveBoard;
static int liveRibbonWidth = -1;
static std::vector<int> liveColumns, liveRows;
static long long liveKey = 0;
static void liveResizeBegin(Client& client) {
    liveTree.reset();
    liveLast.reset();
    liveBoard.reset();
    liveRibbonWidth = -1;
    liveColumns = gridColumns;
    liveRows = gridRows;
    liveKey = 0;
    if (groupTiling) liveBoard = grouped::stateFor(dragMonitor).board;
    else if (ribbonTiling) liveRibbonWidth = client.ribbonWidthDip;
    else if (smartTiling) {
        auto& state = smart::stateFor(dragMonitor);
        liveTree = state.tree;
        liveLast = state.last;
    }
}
static std::wstring sharesText(const std::vector<int>& shares) {
    std::wstring text;
    for (int share : shares) text += (text.empty() ? L"" : L",") + std::to_wstring(share);
    return text;
}
static std::vector<int> sharesFrom(const std::wstring& text) {
    std::vector<int> shares;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find(L',', at);
        if (end == std::wstring::npos) end = text.size();
        int value = _wtoi(text.substr(at, end - at).c_str());
        if (value < 80 || value > 1000) return {}; // a damaged value falls back to equal shares
        shares.push_back(value);
        at = end + 1;
    }
    return shares;
}
static void persistShares() {
    if (!writeConfigValue(host.config, L"windows", L"gridColumns", sharesText(gridColumns).c_str()) ||
        !writeConfigValue(host.config, L"windows", L"gridRows", sharesText(gridRows).c_str()))
        startupLog(host, L"Failed to save grid proportions.");
}
static void liveResizeEnd(HWND held) {
    if (!smartTiling && !ribbonTiling && !groupTiling && (mode == layout::Mode::Grid || mode == layout::Mode::Columns) &&
        (liveColumns != gridColumns || liveRows != gridRows))
        persistShares(); // the drop keeps the user's column widths and row heights across restarts
    if (liveTree && liveLast) {
        auto& state = smart::stateFor(dragMonitor);
        state.tree = *liveTree;
        state.last = *liveLast;
    }
    if (liveBoard) grouped::stateFor(dragMonitor).board = *liveBoard;
    if (liveRibbonWidth >= 0)
        if (auto client = find(held)) client->ribbonWidthDip = liveRibbonWidth;
    liveTree.reset();
    liveLast.reset();
    liveBoard.reset();
    liveRibbonWidth = -1;
}
// Grid and columns: the border between two columns (or rows) moves by `delta` pixels; the two neighbours trade the share.
static bool liveShares(const Client& client, bool horizontal, bool trailing, int delta, UINT dpi) {
    std::vector<HWND> order;
    for (auto& c : clients)
        if (c.space == current && !c.floating && !c.smartFloating && !c.hidden && !IsIconic(c.w) && IsWindowVisible(c.w) && monitorFor(c) == dragMonitor) order.push_back(c.w);
    auto self = std::find(order.begin(), order.end(), client.w);
    int count = (int)order.size();
    if (self == order.end() || count < 2) return false;
    int columns = mode == layout::Mode::Columns ? count : (int)std::ceil(std::sqrt((double)count));
    int rows = (count + columns - 1) / columns, index = (int)(self - order.begin());
    int n = horizontal ? columns : rows, at = horizontal ? index % columns : index / columns;
    int first = trailing ? at : at - 1; // the border sits between `first` and `first + 1`
    if (first < 0 || first + 1 >= n) return false; // an outer edge of the screen
    auto area = workArea(dragMonitor, dpi);
    int gapPx = MulDiv(gap, dpi, 96);
    int total = (horizontal ? area.right - area.left : area.bottom - area.top) - 2 * gapPx - gapPx * (n - 1);
    if (total < n * 40) return false;
    auto& base = horizontal ? liveColumns : liveRows;
    std::vector<int> shares = (int)base.size() == n ? base : std::vector<int>();
    if (shares.empty()) {
        shares.assign(n, 1000 / n);
        shares.back() += 1000 - (1000 / n) * n;
    }
    int move = (int)((long long)delta * 1000 / total);
    move = std::clamp(move, -(shares[first] - 80), shares[first + 1] - 80);
    shares[first] += move;
    shares[first + 1] -= move;
    (horizontal ? gridColumns : gridRows) = shares;
    return true;
}
// One frame of the live resize: the neighbours follow the dragged border while the button is down (every tiling layout).
static void liveResizeTick() {
    if (!dragging || !IsWindow(dragging)) { resizeTicksStop(); gripHide(); return; }
    RECT visible{};
    if (FAILED(DwmGetWindowAttribute(dragging, DWMWA_EXTENDED_FRAME_BOUNDS, &visible, sizeof(visible)))) GetWindowRect(dragging, &visible);
    const RECT& before = visibleDragBefore;
    bool sizeChanged = visible.right - visible.left != before.right - before.left || visible.bottom - visible.top != before.bottom - before.top;
    if (!sizeChanged || dragWasMaximized) return; // a plain move: the drop decides
    auto client = find(dragging);
    if (!client) return;
    UINT dpi = monitorDpi(dragMonitor);
    int gapPx = MulDiv(gap, dpi, 96);
    auto leftD = std::abs(visible.left - before.left), rightD = std::abs(visible.right - before.right);
    auto topD = std::abs(visible.top - before.top), bottomD = std::abs(visible.bottom - before.bottom);
    bool horizontal = std::max(leftD, rightD) >= std::max(topD, bottomD);
    bool trailing = horizontal ? rightD >= leftD : bottomD >= topD;
    int coordinate = horizontal ? (trailing ? visible.right : visible.left) : (trailing ? visible.bottom : visible.top);
    long long key = ((long long)coordinate << 2) | (horizontal ? 2 : 0) | (trailing ? 1 : 0);
    if (key == liveKey) return; // the border has not moved since the last frame
    bool changed = false;
    if (groupTiling) {
        if (!liveBoard) return;
        auto& state = grouped::stateFor(dragMonitor);
        state.board = *liveBoard;
        int target = coordinate;
        if (!horizontal && !trailing && state.board.model().groupFor(client->generation)) target -= MulDiv(28, dpi, 96);
        changed = state.board.resize(client->generation, horizontal ? tiletree::Axis::Horizontal : tiletree::Axis::Vertical, trailing, target);
        if (!changed) state.board = *liveBoard;
    } else if (ribbonTiling) {
        if (!horizontal) return;
        client->ribbonWidthDip = std::clamp(MulDiv(visible.right - visible.left, 96, dpi), 1, 8192);
        changed = true;
    } else if (smartTiling) {
        if (!liveTree || !liveLast) return;
        auto proposal = *liveTree;
        if (!proposal.resizeBoundary(client->generation, horizontal ? tiletree::Axis::Horizontal : tiletree::Axis::Vertical, trailing, coordinate, *liveLast, gapPx)) return;
        auto area = workArea(dragMonitor, dpi);
        auto result = proposal.solve({area.left, area.top, area.right - area.left, area.bottom - area.top}, gapPx);
        if (result.status != tiletree::Status::Ready) return;
        smart::stateFor(dragMonitor).tree = std::move(proposal);
        changed = true;
    } else if (mode == layout::Mode::Master) {
        if (!horizontal) return;
        int raw = liveRatioFor(dragging, visible, dragMonitor);
        if (!raw) return; // not a split resize
        int wanted = std::clamp(raw, 20, 80);
        if (wanted != ratio) {
            ratio = wanted; // in memory only; the drop saves it (setRatio)
            changed = true;
        }
    } else if (mode == layout::Mode::Grid || mode == layout::Mode::Columns) {
        int delta = coordinate - (horizontal ? (trailing ? before.right : before.left) : (trailing ? before.bottom : before.top));
        changed = liveShares(*client, horizontal, trailing, delta, dpi);
    }
    liveKey = key;
    if (!changed) return;
    gripShow(horizontal ? POINT{trailing ? visible.right + gapPx / 2 : visible.left - gapPx / 2, (visible.top + visible.bottom) / 2}
                        : POINT{(visible.left + visible.right) / 2, trailing ? visible.bottom + gapPx / 2 : visible.top - gapPx / 2},
             dpi, !horizontal);
    liveResizing = true;
    tileMonitor(dragMonitor, nullptr, nullptr, 0);
    liveResizing = false;
}
static void dragEvent(DWORD event, HWND w) {
    if (event == EVENT_SYSTEM_MOVESIZESTART) { // why a drag does or does not get a preview: one line per drag in the log
        auto probe = find(w);
        wchar_t line[200];
        swprintf(line, 200, L"drag start: managed=%d floating=%d source=%d smartFloating=%d tiling=%d zoomed=%d", probe != nullptr, probe ? probe->floating : -1,
                 probe ? probe->floatSource : -1, probe ? probe->smartFloating : -1, (int)tiling, (int)IsZoomed(w));
        startupLog(host, line);
    }
    if (auto floater = find(w); floater && tiling && floatMayTile(*floater)) { // the layout is left alone while a floating window is carried
        if (event == EVENT_SYSTEM_MOVESIZESTART) { floatDrag = w; floatZone = 0; }
        else if (event == EVENT_SYSTEM_MOVESIZEEND && floatDrag == w) { floatDrag = nullptr; { POINT cursor{}; GetCursorPos(&cursor); dropFloating(*floater, cursor); } }
        return;
    }
    if (event == EVENT_SYSTEM_MOVESIZEEND && dragging != w) return;
    if (event == EVENT_SYSTEM_MOVESIZEEND) dragging = nullptr;
    auto client = find(w);
    if (!client || client->floating || !tiling) {
        if (event == EVENT_SYSTEM_MOVESIZEEND) dragGeneration = 0;
        return;
    }
    if (event == EVENT_SYSTEM_MOVESIZEEND && client->generation != dragGeneration) { dragGeneration = 0; return; }
    if (event == EVENT_SYSTEM_MOVESIZESTART) {
        dragWasMaximized = IsZoomed(w) || client->nativeMaximized;
        dragOverride = client->monitorOverride;
        dragPreference = client->preferredMonitor;
        client->monitorOverride = nullptr;
        client->preferredMonitor.clear();
        dragging = w;
        dragStartedAt = GetTickCount64();
        dragGeneration = client->generation;
        GetWindowRect(w, &dragBefore);
        visibleDragBefore = dragBefore;
        DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &visibleDragBefore, sizeof(visibleDragBefore));
        dragMonitor = MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST);
        dragSplit = !client->overlapping;
        if (dragSplit && !dragWasMaximized && (smartTiling || ribbonTiling || groupTiling || mode != layout::Mode::Monocle)) {
            liveResizeBegin(*client); // live resize: the neighbours follow the border (liveResizeTick)
            resizeTicksStart(w);
        }
        return;
    }
    if (event != EVENT_SYSTEM_MOVESIZEEND) return;
    resizeTicksStop();
    gripHide();
    liveResizeEnd(w);
    if (IsZoomed(w)) {
        // Dropping on the native maximize edge is not a master-column resize or a tile swap.
        dragGeneration = 0;
        refresh();
        return;
    }
    RECT after;
    GetWindowRect(w, &after);
    // Measure the visible frame, as tileMonitor() lays out visible frames;
    // the outer rect includes invisible DWM resize borders and made the ratio drift.
    RECT visibleAfter = after;
    DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &visibleAfter, sizeof(visibleAfter));
    dragging = nullptr;
    bool resized = !dragWasMaximized && (after.right - after.left != dragBefore.right - dragBefore.left ||
                   after.bottom - after.top != dragBefore.bottom - dragBefore.top);
    if (EqualRect(&after, &dragBefore)) {
        client->monitorOverride = dragOverride;
        client->preferredMonitor = dragPreference;
        dragGeneration = 0;
        refresh();
        return;
    }
    auto mon = MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST);
    bool widthChanged = !dragWasMaximized && visibleAfter.right - visibleAfter.left != visibleDragBefore.right - visibleDragBefore.left;
    client->minimumChecked = 0;
    if (groupTiling) {
        grouped::finishDrag(*client, visibleDragBefore, visibleAfter, resized, mon);
        dragGeneration = 0; refresh(); return;
    }
    if (ribbonTiling) {
        ribbon::finishDrag(*client, visibleDragBefore, visibleAfter, resized, mon);
        dragGeneration = 0; refresh(); return;
    }
    if (smartTiling) {
        smart::finishDrag(*client, visibleDragBefore, visibleAfter, resized, mon);
        dragGeneration = 0;
        refresh();
        return;
    }
    if (widthChanged && mode == layout::Mode::Master && mon == dragMonitor && dragSplit) {
        if (int dropped = liveRatioFor(w, visibleAfter, mon)) setRatio(dropped); // the live frames already laid it out; this saves it
    } else if (!resized) {
        POINT point;
        GetCursorPos(&point);
        HWND target = nullptr;
        for (auto& cl : clients)
            if (cl.w != w && valid(cl) && cl.space == current && !cl.floating && !cl.hidden &&
                !IsIconic(cl.w) && IsWindowVisible(cl.w) && monitorFor(cl) == mon) {
                RECT r;
                GetWindowRect(cl.w, &r);
                if (PtInRect(&r, point)) {
                    target = cl.w;
                    break;
                }
            }
        if (target) {
            auto first = std::find_if(clients.begin(), clients.end(), [&](auto& cl) { return cl.w == w; });
            auto second = std::find_if(clients.begin(), clients.end(), [&](auto& cl) { return cl.w == target; });
            std::iter_swap(first, second);
        }
    }
    dragGeneration = 0;
    refresh();
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == MSG_EXPLAIN_WINDOW) {
        if (b) explainWindow((HWND)a, *(whyhere::Facts*)b);
        return b != 0;
    }
    if (m == ribbonwheel::Message) {
        if (ribbonTiling && tiling) action(a ? FocusPrevious : FocusNext);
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
    motion::useSpeed(ini(h->config, L"appearance", L"motionSpeed", L"normal")); // the tiling glide follows motionSpeed too
    if (!tileMotionOn) {
        tileGlide.clear(); tilePump.enable(false); KillTimer(sink, TileTimer);
        if (tileOverlaysHidden && host.window) { // no tick will come to show the active-window frame again
            tileOverlaysHidden = false;
            PostMessageW(host.window, EV_TILING_FRAME, tiling, (LPARAM)GetForegroundWindow());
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
    if (wasRibbon && ((!ribbonTiling && !groupTiling) || !tiling)) ribbon::resetTransitions();
    smartMinimumWidth = number(h->config, L"windows", L"smartMinWidth", 320, 0, 1600);
    smartMinimumHeight = number(h->config, L"windows", L"smartMinHeight", 200, 0, 1200);
    smartInsertion = ini(h->config, L"windows", L"smartInsertion", L"auto");
    windowEffects = effects::read(h->config);
    if (smartInsertion != L"horizontal" && smartInsertion != L"vertical") smartInsertion = L"auto";
    mode = configured == L"grid"      ? layout::Mode::Grid
           : configured == L"columns" ? layout::Mode::Columns
           : configured == L"monocle" ? layout::Mode::Monocle
                                      : layout::Mode::Master;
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
        if (!smartTiling && !ribbonTiling && !groupTiling) break;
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
        PostMessageW(host.window, EV_TILING_FRAME, tiling, b);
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
    if (m == EV_REFRESH || m == EV_DISPLAY)
        refresh();
    else if (m == EV_COMMAND)
        action((int)a, (HWND)b);
    else if (m == EV_DRAG)
        dragEvent((DWORD)a, (HWND)b);
    else if (m == EV_CONFIG) {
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
    applicationFront.clear();
    ribbonwheel::stop();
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
    for (auto& pad : pads) {
        pad.window = nullptr;
        pad.shown = pad.launching = pad.placed = false;
        pad.before.clear();
    }
    for (auto& probe : dpiProbes) DestroyWindow(probe.window);
    dpiProbes.clear();
    std::fill(std::begin(focused), std::end(focused), nullptr);
    dragging = nullptr;
    pendingFocus = nullptr;
    RemovePropW(host.window, L"NotNow.WhySink");
    if (gripWindow) { DestroyWindow(gripWindow); gripWindow = nullptr; }
    switchFadeEnd();
    if (switchFadeWindow) { DestroyWindow(switchFadeWindow); switchFadeWindow = nullptr; }
    DestroyWindow(sink);
    UnregisterClassW(L"NotNow.Windows", GetModuleHandleW(nullptr));
}
