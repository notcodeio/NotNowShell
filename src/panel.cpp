#include "common.hpp"
#include "render.hpp"
#include "panel_layout.hpp"
#include "tray_screen.hpp"
#include "glyphs.hpp"
#include "strings.hpp"
#include "ui_menu.hpp"
#include "ui_menu_pages.hpp"
#include "ui_why_card.hpp"
#include "ui_tooltip.hpp"
#include "ui_task_preview.hpp"
#include "ui_panel_editor.hpp"
#include "panel_pins.hpp"
#include "tray_layout.hpp"
#include "tray_dots.hpp"
#include "agents_install.hpp"
#include "panel_spaces.hpp"
#include "clock_format.hpp"
#include <shobjidl.h>
#include <propsys.h>
#include "ui_tiling_feedback.hpp"
#include "ui_tiling_frame.hpp"
#include "ui_tiling_groups.hpp"
#include "tiling_memory_options.hpp"
#include <map>
#include <atomic>
#include <mutex>
#include <thread>
#include <shellapi.h>
#include "taskbar.hpp"
#include "workarea_sync.hpp"
#include "workarea.hpp"
#include "glass.hpp"
#include "desktop_icons_shell.hpp"
#include "live_pause.hpp"
#include "panel_autohide.hpp"
#include "vsync.hpp"
#include "task_notifications.hpp"
#include "foreground_context.hpp"
#include "config_transaction.hpp"
#include <algorithm>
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
    std::wstring monitorKey; // the identity of the monitor (monitor_identity.hpp): [appearance] panelOffMonitors names it
    Theme theme;
    ThemeFade themeFade; // new colours fade in (timer 6)
    int dpi, height; // `height` is the band thickness: height of a top/bottom panel, width of a left/right one
    bool appbar = false;
    bool workReserved = false; // overlay mode with our own taskbar: the band was cut out of the work area
    RECT journaledWork{}; // the cut last written to the recovery journal
    workarea_sync::MonitorSync workSync;
    PanelInputShape inputShape;
    UINT appbarEdge = 0; // edge the appbar is registered for; a change needs ABM_REMOVE + ABM_NEW
    std::vector<HWND> tasks;
    std::vector<RECT> taskRects;
    // The user's order of the window icons: set by dragging an icon, kept (new windows go to the end) until the panel closes.
    std::vector<HWND> order;
    bool customOrder = false;
    HWND dragWindow = nullptr; // the icon under the pressed button; `dragging` once the pointer moved past the threshold
    POINT dragFrom{};
    bool dragging = false;
    long dragGrab = 0, dragAt = 0; // a carried icon: where the pointer holds it (from the start of its slot) and where the pointer is, along the bar
    int dragFrames = 0; double dragFirstMs = 0, dragLastMs = 0, dragWorstGap = 0; // frames of that carry, logged when it is let go
    // Edit mode: a whole part of the bar (panel::Block) held by the pointer, or -1; `donePressed` while the button is held.
    int dragBlock = -1;
    int dragChip = -1; // edit mode: a tray widget chip held by the pointer (widgetOrder index), or -1
    bool blockMoved = false, donePressed = false, editGestureRecorded = false;
    // Edit-mode motion: where each part stood in the last layout (along the bar), how far it still has to glide to its new place,
    // and for the held part where the pointer is and where it was grabbed.
    float blockShift[panel::BlockCount]{};
    std::map<HWND, float> taskShift; // buttons that changed place glide from where they stood (timer 6 eases it to 0)
    std::map<HWND, long> taskPos;    // where each button stood at the last layout
    long blockPos[panel::BlockCount]{};
    bool blockPosKnown = false;
    int focusShown = 0; // minutes of a Focus session the clock shows (0 = none): read every 2 s by pollFocus, never while painting
    std::wstring shownTitle; // the window title on the bar (Block::Title is a switch only: the name sits inside the button of the window in front)
    int titleTask = -1, titleExtra = 0; // the button of the window in front that carries the name, and how many pixels it is wider than a plain one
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
    bool logoContentPress = false, logoMoved = false; // edit mode: the nickname was pressed (dragging it sets logoPos), and moved
    float logoSpan = 0, logoDx = 0; // how far the content can slide in the field, and how far it is slid now (pixels, set by the drawing)
    long logoGrab = 0;
    RECT logoContentHit{};
    RECT logoWordHit{}; // where the nickname was drawn (edit mode: click = type a name)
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
    bool onGameMonitor = false;
    UINT autoHideInterval = 0;
    // The last auto-hide check found a reason to hide the panel (a maximized or fullscreen window in front, mode `always`), or
    // none was made yet. Without one, the pointer and Win key do not matter and the 20 Hz poll stops (panel_hide.hpp).
    bool hideWanted = true;
    ui::Style buttonStyle; // Style::init reads the INI a dozen times: kept for a second instead of being rebuilt on every frame
    int buttonStyleDpi = 0;
    ULONGLONG buttonStyleAt = 0;
    panel::Layout layout;
    bool modeHot = false, modePressed = false; // pointer over / pressing the tiling badge
    bool clockOver = false, clockPressed = false, clockTipOff = false; // the clock opens the notification centre
    bool launchDown = false; // the button went down on the launcher magnifier (a click needs the press and the release on the same element)
    int wheelAccum = 0; // wheel delta not yet worth a desktop step (touchpads send many small ones)
    ui::Press press; // the held element (PressClock, PressMode, PressSpace + i, PressTask + i): the ui::press rule, drawn by timer 6
    float clockAmount = 0.f, modeAmount = 0.f; // eased hover amounts (timer 6)
    // The highlight of the current desktop glides from the old number to the new one (Hover, 120 ms; block L2):
    // `glideFrom` is where it started (a cell index, fractional while a glide was cut short), `glide` 0..1 the progress.
    float glideFrom = -1.f, glide = 1.f;
    int hoverKey = ui::Press::None;
    std::map<int, float> hoverAmounts;
    std::map<HWND, float> taskFocus;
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
static livepause::Service livePause; // Wallpaper Engine is paused while windows cover the desktop (live_pause.hpp)
static void startLivePause() { livePause.start(host.config, [](const std::wstring& text) { startupLog(host, text.c_str()); }); }
static bool tiled = true;
static bool ribbonMode = false; // EV_STATUS bit 1: the ribbon layout is active
static UINT appbarMsg;
static HWND desktop = nullptr;
static bool windowModule = true;
// Settings cached from the INI at Start and on EV_CONFIG, never in input or paint handlers.
static int panelHeight = 42, panelMargin = 8, panelRadius = 8, panelOpacity = 88;
static bool liquidLook = false; // the Liquid theme: its plates get the drawn light and lit edge (glass.hpp)
static WPARAM occupiedSpaces = 0;
static panel::Edge edge = panel::Edge::Top;
static std::vector<pins::Pin> pinList; // [panel] pinned=
static std::vector<pins::Pin> windowsSeen; // [panel] windowsSeen=: the Windows taskbar pins already offered (panel_taskbuttons.hpp)
static bool windowsSeenKnown = false;
static bool allSpaces = false; // [mouse] taskAllSpaces: the buttons of every workspace, not only the shown one
static HWND pendingActivate = nullptr;
static bool clockSeconds = false, clockDateShown = true; // [clock] seconds=1 date=0 (5.11.2026, panel editor)
static bool middleClose = false, wheelSwitch = true, clickMinimize = true, previewOn = true, groupOn = true;
static bool reserveWorkArea = false;
static std::vector<panel::Block> blockOrder = panel::defaultOrder(); // [appearance] panelOrder
static unsigned partsHidden = 0; // [appearance] panelHidden: bit per panel::Block that the bar does not show
static std::vector<std::wstring> widgetOrder; // edit draft: the tray widgets that are on, in the order of [tray] indicators (dragged on the bar)
static int logoPos = 0; // [appearance] panelLogoPos=0..100: where the picture and the word sit in the logo's field (0 left, 50 middle, 100 right)
static std::wstring logoText = L"NOTNOW"; // [appearance] panelLogoText: the nickname on the bar (at most 14 characters)
static bool logoTyping = false, logoFresh = false, logoTouched = false; // edit mode: the word is being typed (the first key replaces it)
static std::wstring logoTypingStart;
static bool clock12 = false; // [clock] hour12=1: 12-hour time with AM/PM
static panelspaces::Style spaceStyle = panelspaces::Style::Numbers; // [appearance] panelSpaces, panelSpaceLabels (panel_spaces.hpp)
static std::vector<std::wstring> spaceNames;
static int clockColor = 0, titleColor = 0, titleWidth = 220; // text colour of the clock / the title (0 text, 1 accent, 2 muted); title width in dp
static bool zonedBar = false; // [appearance] panelZones: parts belong to the left / middle / right zone of the bar
static int blockZone[panel::BlockCount]{}; // the zone of each part while zonedBar (0 left, 1 middle, 2 right)
static int blockPad[panel::BlockCount]{}; // [appearance] panelPads: the free place of each part inside its zone, dp (panel::Metrics::pad); all 0 = every part next to its neighbour
static bool panelIslands = false; // [appearance] panelIslands=1: the bar is drawn as separate floating plates (parts before the task strip, the strip, the parts after it)
static bool lengthContent = false; // [appearance] panelLength=content
static int lengthPercent = 100, panelAlign = 1; // panelLength=percent with panelLengthPercent; panelAlign start/center/end = 0/1/2
static bool editing = false; // edit mode: the parts of the bar are dragged around, nothing else reacts
// The bar being edited: the one the edit mode was opened on, or the one clicked since (owner, 12.11.2026). It shows the frames,
// the buttons and the card; the bars on other monitors show the draft as it will look, and a click on one makes it the active bar.
static Panel* editPanel = nullptr;
static bool editingOn(const Panel* p) { return editing && p == editPanel; }
// Monitors without a bar ([appearance] panelOffMonitors, panel_layout.hpp): as saved, and the draft of the edit mode. A bar on
// such a monitor stays hidden and keeps no band; in edit mode it shows (the draft veiled) so it can be switched on again.
static std::vector<std::wstring> offMonitors, offDraft;
static monitorid::Registry monitorKeys;
static bool offHere(const Panel* p) { return panel::offMonitor(editing ? offDraft : offMonitors, p->monitorKey); }
// As saved: the work area and the hiding follow this one, so a switch on the card changes nothing for the windows before Done.
static bool offSaved(const Panel* p) { return panel::offMonitor(offMonitors, p->monitorKey); }
// The identity key of a monitor, asked among all the monitors there are now.
static BOOL CALLBACK collectMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM list) {
    ((std::vector<HMONITOR>*)list)->push_back(monitor);
    return TRUE;
}
static std::wstring keyOfMonitor(HMONITOR monitor) {
    std::vector<HMONITOR> all;
    EnumDisplayMonitors(nullptr, nullptr, collectMonitor, (LPARAM)&all);
    monitorKeys.refresh(all);
    return monitorKeys.key(monitor);
}
// The monitor of the tray icons ([tray] monitor, tray_screen.hpp): as saved, and the draft of the edit mode (Done writes it).
static std::wstring trayScreen, trayScreenDraft;
// The bar that holds the tray icons (in the draft while editing): it keeps the tray's slot and cannot be switched off.
static bool holdsTray(const Panel* p) {
    HMONITOR home = editing ? trayscreen::resolve(monitorKeys, trayScreenDraft, offDraft) : trayscreen::resolve(monitorKeys, trayScreen, offMonitors);
    return p->monitor == home;
}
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
// A Focus session (quick settings, quick_focus.hpp) is running: its minutes left replace the date under the time. 0 = none.
static int focusMinutesNow() {
    long long left = (long long)(unsigned)GetPrivateProfileIntW(L"quick", L"focusUntil", 0, host.config) - (long long)time(nullptr);
    return left > 0 ? (int)((left + 59) / 60) : 0;
}
static std::wstring focusLine(int minutes) { return std::wstring(tr::pick(L"Focus ", L"Фокус ")) + std::to_wstring(minutes) + std::wstring(tr::pick(L" min", L" мин")); }
static std::wstring clockPicture = L"ddd d MMM"; // [clock] dateFormat: the date line of the clock (a Windows date picture)
static int panelBorder = 0, panelShadow = 0;      // [appearance] panelBorder 0-3 dp (0 = the hairline), panelShadow 0-100
static std::wstring panelBorderColor;              // [appearance] panelBorderColor, empty = the accent
static render::Device device;
static ui::TilingOverlay tilingOverlay;
static ui::TilingNotice tilingNotice;
static ui::TilingFrame tilingFrame;
static ui::TilingGroups tilingGroups;
static Theme desktopTheme;
static int desktopDpi = 0;
// Length (width, or height on a left/right panel) of NotNow Shell's own tray when it is embedded in this panel's band.
static int keptLiveTray = 0; // the tray window is hidden while the panel is auto-hidden: its last length keeps the bar and the tray slot as they were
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
    if (tray && !IsWindowVisible(tray) && GetPropW(p->w, L"NotNow.Concealed") && MonitorFromWindow(tray, MONITOR_DEFAULTTONEAREST) == p->monitor)
        return keptLiveTray;
    if (!tray || (!IsWindowVisible(tray) && !GetPropW(p->w, L"NotNow.TrayOverflow")) ||
        MonitorFromWindow(tray, MONITOR_DEFAULTTONEAREST) != p->monitor) return 0;
    RECT r;
    GetWindowRect(tray, &r);
    return keptLiveTray = panel::isVertical(edge) ? r.bottom - r.top : r.right - r.left;
}
// Edit mode hides the tray window (its icons would take the pointer from the bar), so its length is kept from before.
static HMONITOR trayKeptOn = nullptr;
static int trayKeptCells = 0; // the tray widgets (in cells) that length holds
static int editTrayDelta(const Panel* p); // panel_edit.hpp: the draft's widgets against those
static int trayLength(const Panel* p) {
    if (editingOn(p)) { // the edited bar keeps the tray's slot if the icons are (in the draft) on its monitor, at its own scale
        if (!holdsTray(p)) return 0;
        int measured = p->dpi;
        for (auto q : panels)
            if (q->monitor == trayKeptOn) measured = q->dpi;
        return (measured ? MulDiv(trayKept, p->dpi, measured) : trayKept) + editTrayDelta(p);
    }
    return liveTrayLength(p);
}
#include "panel_icons.hpp"
static void loadSettings() {
    spaces = number(host.config, L"windows", L"workspaces", 5, 1, 9);
    windowModule = GetPrivateProfileIntW(L"modules", L"windows", 1, host.config) != 0 && !safemode::active(); // safe mode: no tiling
    panelHeight = number(host.config, L"appearance", L"panelHeight", 42, 28, 90);
    panelMargin = number(host.config, L"appearance", L"panelMargin", 8, 0, 24);
    panelRadius = number(host.config, L"appearance", L"panelRadius", 8, 0, 100); // above half the bar thickness it is a capsule
    partsHidden = panel::parseMask(ini(host.config, L"appearance", L"panelHidden", L""));
    panelIslands = GetPrivateProfileIntW(L"appearance", L"panelIslands", 0, host.config) != 0;
    {
        auto length = ini(host.config, L"appearance", L"panelLength", L"full");
        lengthContent = length == L"content";
        lengthPercent = length == L"percent" ? number(host.config, L"appearance", L"panelLengthPercent", 70, 30, 100) : 100;
        auto align = ini(host.config, L"appearance", L"panelAlign", L"center");
        panelAlign = align == L"start" ? 0 : align == L"end" ? 2 : 1;
    }
    blockOrder = panel::parseOrder(ini(host.config, L"appearance", L"panelOrder", L""));
    zonedBar = panel::parseZones(ini(host.config, L"appearance", L"panelZones", L""), blockZone);
    std::fill(std::begin(blockPad), std::end(blockPad), 0);
    if (zonedBar) panel::parsePads(ini(host.config, L"appearance", L"panelPads", L""), blockZone, blockPad); // places made for other zones are dropped
    offMonitors = panel::parseOffMonitors(ini(host.config, L"appearance", L"panelOffMonitors", L""));
    trayScreen = trayscreen::normalized(ini(host.config, L"tray", L"monitor", L""));
    if (zonedBar) blockOrder = panel::zoneSorted(blockOrder, blockZone);
    liquidLook = glass::liquid(host.config);
    panelOpacity = ui::highContrast() ? 100 : number(host.config, L"appearance", L"panelOpacity", 88, 40, 100);
    ui::follow(host.config); // text size and density of this module (the bar draws with the kit tokens)
    fontFace = panelFontName(host.config); // [appearance] panelFont, else the font of every window
    clockPicture = ini(host.config, L"clock", L"dateFormat", L"ddd d MMM"); // the date line (clock_format.hpp)
    if (!clockformat::valid(clockPicture) || clockPicture.empty()) clockPicture = L"ddd d MMM";
    panelBorder = number(host.config, L"appearance", L"panelBorder", 0, 0, 3);
    panelShadow = number(host.config, L"appearance", L"panelShadow", 0, 0, 100);
    panelBorderColor = ini(host.config, L"appearance", L"panelBorderColor", L"");
    tr::setLanguage(ini(host.config, L"ui", L"language", L"auto"));
    edge = panel::parseEdge(ini(host.config, L"appearance", L"panelPosition", L"top"));
    reserveWorkArea = GetPrivateProfileIntW(L"appearance", L"reserveWorkArea", 0, host.config) != 0;
    autoHide = safemode::active() ? autohide::Mode::Off : autohide::parse(ini(host.config, L"appearance", L"panelAutoHide", L"off"));
    middleClose = GetPrivateProfileIntW(L"mouse", L"taskMiddleClose", 0, host.config) != 0;
    clickMinimize = GetPrivateProfileIntW(L"mouse", L"taskClickMinimize", 1, host.config) != 0;
    previewOn = GetPrivateProfileIntW(L"mouse", L"taskPreview", 1, host.config) != 0;
    auto pinned = ini(host.config, L"panel", L"pinned", L"?"); // "?" cannot be a path: the key is absent
    if (pinned == L"?") { // first start: take over what was pinned to the Windows taskbar, once
        // Explorer goes first, among the programs, where Windows and macOS keep it (a tester looked for it there; the
        // tray `files` module is no longer in the default set). Its folder windows gather under this button.
        wchar_t windows[MAX_PATH]{};
        GetWindowsDirectoryW(windows, MAX_PATH);
        std::wstring imported = std::wstring(windows) + L"\\explorer.exe";
        for (auto& target : pins::shell::windowsTaskbarPins()) imported += (imported.empty() ? L"" : L"|") + target;
        pinList = pins::parse(imported);
        imported = pins::format(pinList);
        writeConfigValue(host.config, L"panel", L"pinned", imported.c_str()); // "" too: removing every pin later stays removed
        std::wstring offered;
        for (auto& target : pins::shell::windowsTaskbarPins()) offered += (offered.empty() ? L"" : L"|") + target;
        windowsSeen = pins::parse(offered);
        windowsSeenKnown = true;
        writeConfigValue(host.config, L"panel", L"windowsSeen", offered.c_str());
    } else {
        pinList = pins::parse(pinned);
        auto seen = ini(host.config, L"panel", L"windowsSeen", L"?");
        windowsSeenKnown = seen != L"?"; // an older INI: the first look only remembers what is pinned in Windows now
        windowsSeen = windowsSeenKnown ? pins::parse(seen) : std::vector<pins::Pin>{};
    }
    allSpaces = GetPrivateProfileIntW(L"mouse", L"taskAllSpaces", 0, host.config) != 0;
    groupOn = GetPrivateProfileIntW(L"mouse", L"taskGroup", 1, host.config) != 0;
    wheelSwitch = GetPrivateProfileIntW(L"mouse", L"workspaceWheel", 1, host.config) != 0;
    clockSeconds = GetPrivateProfileIntW(L"clock", L"seconds", 0, host.config) != 0;
    clockDateShown = GetPrivateProfileIntW(L"clock", L"date", 1, host.config) != 0;
    clock12 = GetPrivateProfileIntW(L"clock", L"hour12", 0, host.config) != 0;
    {
        logoPos = number(host.config, L"appearance", L"panelLogoPos", -1, -1, 100);
        if (logoPos < 0) { // the first version of the key: panelLogoAlign=left|center|right
            auto align = ini(host.config, L"appearance", L"panelLogoAlign", L"left");
            logoPos = align == L"center" ? 50 : align == L"right" ? 100 : 0;
        }
    }
    logoText = ini(host.config, L"appearance", L"panelLogoText", L"NOTNOW");
    if (logoText.empty()) logoText = L"NOTNOW";
    if (logoText.size() > 14) logoText.resize(14);
    clockColor = number(host.config, L"clock", L"color", 0, 0, 2);
    spaceStyle = panelspaces::parse(ini(host.config, L"appearance", L"panelSpaces", L"numbers"));
    spaceNames = panelspaces::labels(ini(host.config, L"appearance", L"panelSpaceLabels", L""));
    titleColor = number(host.config, L"appearance", L"panelTitleColor", 0, 0, 2);
    titleWidth = number(host.config, L"appearance", L"panelTitleWidth", 220, 120, 400);
    for (auto p : panels) SetTimer(p->w, 1, 1000, nullptr); // the clock picks up the seconds setting on the next tick, not a minute later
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
static void keepWorkArea(Panel* p, bool immediate = true) {
    if (safemode::active()) return;
    if (!ownTaskbarMode() && !reserveWorkArea) return;
    workarea::Monitor mi;
    if (!workarea::info(p->monitor, mi)) return;
    // Auto-hide "always" keeps no band: the whole monitor (an Explorer taskbar strip left in it is taken back too).
    RECT work = autohide::reservesWorkArea(autoHide) && !offSaved(p) ? panel::without(mi.bounds, p->height, edge) : mi.bounds;
    p->workReserved = true;
    bool matches = EqualRect(&mi.work, &work) != FALSE;
    auto d = p->workSync.evaluate(GetTickCount64(), matches, immediate);
    if (d.enteredHoldoff)
        startupLog(host, L"work area reset loop detected by another program; waiting for Explorer or display event");
    if (d.writeNow) {
        wchar_t line[200];
        swprintf(line, 200, L"work area reasserted (%ls) was=%ld,%ld,%ld,%ld want=%ld,%ld,%ld,%ld t=%ls",
                 workarea_sync::triggerName(d.writeSource), mi.work.left, mi.work.top, mi.work.right, mi.work.bottom,
                 work.left, work.top, work.right, work.bottom, stamp().c_str());
        startupLog(host, line);
        // The journal first (what the area was, what we make it), so a crash after the write below can be undone.
        if (!EqualRect(&p->journaledWork, &work)) {
            if (journal::markCutFile(journal::path(host.config), mi.device, journal::box(mi.bounds), journal::box(mi.work), journal::box(work)))
                p->journaledWork = work;
            else
                startupLog(host, L"recovery journal not writable; the work area cut cannot be undone after a crash");
        }
        if (workarea::set(mi, work, false)) tellDesktop();
    }
    if (d.scheduleMs) SetTimer(p->w, 5, d.scheduleMs, nullptr);
    else KillTimer(p->w, 5);
    // Every screen with a bar that keeps a band: icons never stand in it (not while the bar is being edited: the height changes live).
    if (!host.shell && !editing && autohide::reservesWorkArea(autoHide) && !offSaved(p)) {
        RECT barScreen = p->layout.bar;
        OffsetRect(&barScreen, p->bandRect.left, p->bandRect.top);
        desktopicons::nudgePanel(mi.bounds, barScreen, p->height, edge);
    }
}
static void scheduleWorkArea(Panel* p, workarea_sync::Trigger reason) {
    if (!p || safemode::active() || (!ownTaskbarMode() && !reserveWorkArea)) return;
    if (UINT delay = p->workSync.request(reason, GetTickCount64())) SetTimer(p->w, 5, delay, nullptr);
}
#include "panel_hide.hpp"
#include "panel_taskbuttons.hpp"
#include "panel_edit.hpp"
// Icons are recoloured against the bar: a new palette needs new bitmaps.
static void dropIconBitmaps(Panel* p) {
    for (auto& entry : p->icons) {
        render::release(entry.second.bitmap);
        render::release(entry.second.overlayBitmap);
        entry.second.size = 0;
    }
}
// The theme was read again (EV_CONFIG): the bar fades from the colours it shows to the new ones (timer 6 steps it).
static void recolour(Panel* p) {
    Theme before = p->theme;
    p->theme.free();
    p->theme.init(host.config, p->dpi, 14, true); // the bar may have colours and a font of its own
    dropIconBitmaps(p);
    // Posted, not a timer: WM_TIMER waits for an empty queue, and the tray's frames of the same crossfade keep it busy.
    if (p->themeFade.start(before, p->theme, ui::reducedMotion() || !IsWindowVisible(p->w))) PostMessageW(p->w, WM_TIMER, 6, 0);
}
// The tray window sits where this panel's layout puts it (screen position in the property; tray.cpp reads it).
static void publishTray(Panel* p) {
    // The tray part is hidden: the tray window is not shown at all (tray.cpp reads this property).
    bool trayOff = !editingOn(p) && (partsHidden & (1u << (int)panel::Block::Tray));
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
    // Each tray widget pulled out of the tray: the screen rectangle of its block, for the tray's window of that widget
    // (tray_satellite.hpp). Two properties per widget: the top-left corner and the size, each packed in two 32-bit halves.
    bool widgetMoved = false;
    for (int k = 0; k < panel::WidgetSlots; ++k) {
        if (!panel::isWidget((panel::Block)(panel::FirstWidget + k))) continue;
        auto name = std::wstring(panel::widgetOf((panel::Block)(panel::FirstWidget + k)));
        const RECT& b = p->layout.block[panel::FirstWidget + k];
        HANDLE at = nullptr, size = nullptr;
        if (!editingOn(p) && !(editing && offHere(p)) && b.right > b.left && b.bottom > b.top) { // none over a veiled bar
            at = (HANDLE)(((ULONG_PTR)(UINT)(p->bandRect.top + b.top) << 32) | (ULONG_PTR)(UINT)(p->bandRect.left + b.left));
            size = (HANDLE)(((ULONG_PTR)(UINT)(b.bottom - b.top) << 32) | (ULONG_PTR)(UINT)(b.right - b.left));
        }
        auto atKey = L"NotNow.WidgetAt." + name, sizeKey = L"NotNow.WidgetSize." + name;
        if (GetPropW(p->w, atKey.c_str()) == at && GetPropW(p->w, sizeKey.c_str()) == size) continue;
        widgetMoved = true;
        if (at) {
            SetPropW(p->w, atKey.c_str(), at);
            SetPropW(p->w, sizeKey.c_str(), size);
        } else {
            RemovePropW(p->w, atKey.c_str());
            RemovePropW(p->w, sizeKey.c_str());
        }
    }
    if (widgetMoved) PostMessageW(host.window, EV_REFRESH, 0, 0);
    HANDLE now = nullptr;
    const RECT& t = p->layout.tray;
    if (!editingOn(p) && t.right > t.left && t.bottom > t.top)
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
    // Any part goes anywhere: the third of the bar the pointer is in names the zone (left, middle, right), the pointer among that zone's
    // parts the place. The first move turns a classic bar into a zoned one that looks the same.
    auto held = (panel::Block)p->dragBlock;
    std::vector<panel::Block> rest;
    for (auto b : blockOrder)
        if (b != held) rest.push_back(b);
    bool wasZoned = zonedBar;
    int oldZone[panel::BlockCount];
    std::copy(std::begin(blockZone), std::end(blockZone), oldZone);
    if (!zonedBar) {
        panel::classicZones(blockOrder, blockZone);
        zonedBar = true;
    }
    bool vertical = panel::isVertical(edge);
    long at = vertical ? pt.y : pt.x;
    long from = vertical ? p->layout.bar.top : p->layout.bar.left, to = vertical ? p->layout.bar.bottom : p->layout.bar.right;
    int zone = to > from ? (int)std::clamp((at - from) * 3 / (to - from), 0L, 2L) : 1;
    rest = panel::zoneSorted(rest, blockZone);
    auto probe = layoutFor(p, &rest);
    size_t base = 0, place = 0;
    for (size_t i = 0; i < rest.size(); ++i) {
        int z = blockZone[(int)rest[i]];
        if (z < zone) ++base;
        if (z != zone) continue;
        const RECT& r = probe.block[(int)rest[i]];
        if (r.right <= r.left || r.bottom <= r.top) continue; // not shown (no tray)
        long centre = vertical ? (r.top + r.bottom) / 2 : (r.left + r.right) / 2;
        if (centre < at) place = i + 1 - base;
    }
    auto next = rest;
    next.insert(next.begin() + base + place, held);
    bool sameSlot = next == blockOrder && blockZone[(int)held] == zone;
    int newZone[panel::BlockCount];
    std::copy(std::begin(blockZone), std::end(blockZone), newZone);
    newZone[(int)held] = zone;
    // The free place (18.11.2026, owner: a part can stand anywhere along the bar): room is left beside the held part until it stands where
    // the pointer holds it. The zone it is in decides which way the room has to go (the left zone starts at the left end, the right one
    // ends at the right end, the middle one is centred), and the window strip takes none, so the answer is measured on probe layouts
    // instead of worked out here.
    int oldPad[panel::BlockCount];
    std::copy(std::begin(blockPad), std::end(blockPad), oldPad);
    const int heldIndex = (int)held;
    int pad = 0;
    if (held != panel::Block::Tasks) {
        std::copy(std::begin(newZone), std::end(newZone), std::begin(blockZone));
        auto startWith = [&](int dp, bool& fits) {
            blockPad[heldIndex] = dp;
            auto laid = layoutFor(p, &next);
            fits = !laid.overfull;
            const RECT& r = laid.block[heldIndex];
            return (long)(vertical ? r.top : r.left);
        };
        bool fits = true;
        long natural = startWith(0, fits), wanted = heldTarget(p), delta = wanted - natural;
        if (std::labs(delta) > MulDiv(6, p->dpi, 96)) {
            int probe = delta > 0 ? 40 : -40;
            long moved = startWith(probe, fits) - natural;
            if (fits && moved != 0 && (moved > 0) == (delta > 0)) { // this way of making room moves the part towards the pointer
                double dp = (double)delta / (double)moved * probe;
                pad = (int)std::clamp(std::lround(dp), (long)-panel::MaxPad, (long)panel::MaxPad);
                for (int tries = 0; tries < 12 && pad; ++tries) { // too much for the bar: the zones would no longer fit side by side
                    startWith(pad, fits);
                    if (fits) break;
                    pad = pad * 3 / 4;
                }
                if (!fits) pad = 0;
            }
        }
        std::copy(std::begin(oldPad), std::end(oldPad), std::begin(blockPad));
        std::copy(std::begin(oldZone), std::end(oldZone), std::begin(blockZone));
    }
    if (sameSlot && pad == oldPad[heldIndex]) { // nothing moved: a classic bar stays classic
        zonedBar = wasZoned;
        std::copy(std::begin(oldZone), std::end(oldZone), std::begin(blockZone));
        std::copy(std::begin(oldPad), std::end(oldPad), std::begin(blockPad));
        return;
    }
    zonedBar = wasZoned; // the undo step records the bar as it was
    std::copy(std::begin(oldZone), std::end(oldZone), std::begin(blockZone));
    std::copy(std::begin(oldPad), std::end(oldPad), std::begin(blockPad));
    rememberGesture(p);
    zonedBar = true;
    std::copy(std::begin(newZone), std::end(newZone), std::begin(blockZone));
    blockPad[heldIndex] = pad;
    blockOrder = next;
    p->blockMoved = true;
    repaintAll();
}
// Edit mode: a tray widget chip carried out of the tray becomes a part of its own; from here on it is dragged like any part.
static void detachChip(Panel* p, POINT pt) {
    if (p->dragChip < 0 || p->dragChip >= (int)widgetOrder.size()) return;
    auto name = widgetOrder[p->dragChip];
    int b = panel::widgetBlock(name);
    if (b < 0) return;
    p->dragChip = -1;
    editChip = -1;
    p->dragBlock = b;
    editSelected = b;
    p->dragging = true;
    bool vertical = panel::isVertical(edge);
    p->pointerAxis = vertical ? pt.y : pt.x;
    p->grabOffset = MulDiv(15, p->dpi, 96);
    dragBlockTo(p, pt); // records the undo step with the widget still in the tray row
    widgetOrder.erase(std::find(widgetOrder.begin(), widgetOrder.end(), name));
    p->blockMoved = true;
    editorSync();
    repaintAll();
}
// Edit mode: a widget part let go over the tray goes back into the tray row, at the place the pointer is among the chips.
static void attachWidget(Panel* p, POINT pt) {
    auto held = (panel::Block)p->dragBlock;
    auto at = std::find(blockOrder.begin(), blockOrder.end(), held);
    if (at == blockOrder.end()) return;
    rememberGesture(p);
    blockOrder.erase(at);
    auto chips = trayChips(p);
    size_t where = 0;
    for (size_t i = 0; i < chips.size() && i < widgetOrder.size(); ++i)
        if (panel::isVertical(edge) ? (chips[i].top + chips[i].bottom) / 2 < pt.y : (chips[i].left + chips[i].right) / 2 < pt.x) where = i + 1;
    widgetOrder.insert(widgetOrder.begin() + std::min(where, widgetOrder.size()), std::wstring(panel::widgetOf(held)));
    p->blockShift[(int)held] = 0.f;
    p->dragBlock = -1;
    p->dragging = false;
    editorSync();
    repaintAll();
}
#include "ui_icons.hpp"
#include "panel_draw.hpp"
#include "panel_menus.hpp"
#include "panel_desktop.hpp"
#include "panel_input.hpp"
static BOOL CALLBACK createPanel(HMONITOR mon, HDC, LPRECT, LPARAM) {
    for (auto p : panels)
        if (p->monitor == mon) {
            p->monitorKey = keyOfMonitor(mon);
            place(p);
            return TRUE;
        }
    auto p = new Panel{};
    p->monitor = mon;
    p->monitorKey = keyOfMonitor(mon);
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
    if (offSaved(p)) setConcealed(p, true, true); // "show the panel on this screen" is off: it never shows outside the edit mode
    else ShowWindow(w, SW_SHOWNOACTIVATE);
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
    if (m == EV_COMMAND && (int)a == EditPanel) { // asked by the settings page: the same edit mode as the panel's menu
        // On the bar of the monitor the settings window is on (else the one under the pointer), not always the first bar.
        Panel* at = panelNear(GetForegroundWindow());
        if (at && at->direct && device.ready()) {
            editPreviousFocus = GetForegroundWindow();
            setEditing(true, at);
        } else editorUnavailable(at ? at->w : nullptr);
        return;
    }
    if (m == tasknotify::shellMessage() || m == tasknotify::OverlayMessage || m == tasknotify::ProgressValueMessage || m == tasknotify::ProgressStateMessage) {
        if (m == tasknotify::OverlayMessage) taskNotifications.setOverlay((HWND)a,(HICON)b);
        else if (m == tasknotify::ProgressStateMessage) taskNotifications.setProgressState((HWND)a,(int)b);
        else if (m == tasknotify::ProgressValueMessage) taskNotifications.setProgressValue((HWND)a,(UINT_PTR)b);
        else {
            taskNotifications.shell(a,(HWND)b,GetForegroundWindow());
            if (a == HSHELL_WINDOWCREATED && tasknotify::ownTray()) tasknotify::announceButton((HWND)b);
        }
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
            updatePanelLayout(q); // the button of the window in front carries its name: it moves with the focus
            SetTimer(q->w, 6, 15, nullptr);
            InvalidateRect(q->w, nullptr, FALSE);
        }
    }
    if (m == EV_EXPLORER_BAR) {
        for (auto p : panels)
            if (!p->covered) scheduleWorkArea(p, workarea_sync::Trigger::ExplorerBar);
        return;
    }
    if (m == EV_GAME) {
        HMONITOR gm = (HMONITOR)b;
        if (!gm) {
            gameFront = a != 0;
            livePause.game(gameFront);
            if (gameFront) {
                tilingFrame.hide();
                tilingOverlay.end();
                tilingNotice.hide();
                for (auto p : panels) {
                    p->coverAt = 0;
                    p->covered = true;
                    p->onGameMonitor = true;
                    p->hide.fullscreen = true;
                    p->hide.shown = false;
                    p->concealed = true;
                    p->workSync.enterGame();
                    KillTimer(p->w, WorkAreaTimer);
                    KillTimer(p->w, FocusTimer);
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
                    p->onGameMonitor = false;
                    p->hide.fullscreen = false;
                    SetTimer(p->w, FocusTimer, 5000, nullptr);
                    scheduleWorkArea(p, workarea_sync::Trigger::GameExit);
                    autoHideArm(p);
                    autoHideTick(p);
                }
            }
            return;
        }
        gameFront = false;
        livePause.game(a != 0);
        for (auto p : panels) {
            bool onGame = a != 0 && p->monitor == gm;
            p->coverAt = 0;
            p->covered = onGame;
            p->onGameMonitor = onGame;
            p->hide.fullscreen = onGame;
            if (onGame) {
                p->hide.shown = false;
                p->concealed = true;
                p->workSync.enterGame();
                KillTimer(p->w, WorkAreaTimer);
                KillTimer(p->w, FocusTimer);
                finishSlide(p);
                for (auto& entry : p->icons) {
                    render::release(entry.second.bitmap);
                    render::release(entry.second.overlayBitmap);
                    entry.second.size = 0;
                }
                p->iconOwner = {};
            } else {
                SetTimer(p->w, FocusTimer, 5000, nullptr);
                if (a == 0 || p->workSync.isPaused()) scheduleWorkArea(p, workarea_sync::Trigger::GameExit);
            }
            autoHideArm(p);
            if (!onGame) autoHideTick(p);
        }
        if (a) { tilingFrame.hide(); tilingOverlay.end(); }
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
        // The active-window frame is a separate window: it would trail the one being carried or resized. It is hidden for the whole
        // move and fades back in on the settled place (the controller filters it like every other frame update).
        if(a==EVENT_SYSTEM_MOVESIZESTART)tilingFrame.hide();
        else if(a==EVENT_SYSTEM_MOVESIZEEND&&host.window)PostMessageW(host.window,EV_TILING_FRAME,tiled,(LPARAM)GetForegroundWindow());
        if (a == EVENT_SYSTEM_MOVESIZESTART && tiled && GetPrivateProfileIntW(L"windows", L"dragPreview", 1, host.config) != 0)
            tilingOverlay.start(device, host, (HWND)b); // every layout: the target of the drop is shown while the window is carried
        else if (a == EVENT_SYSTEM_MOVESIZEEND) tilingOverlay.end();
    }
    if (m == EV_CONFIG && editing) { // a colour theme was picked on the editor card, Windows switched light/dark, the wallpaper changed or another window wrote a setting: the bar recolours, the draft stays (it lives in the live values: no reload here)
        themeReloadGuard = false;
        liquidLook = glass::liquid(host.config); // the drawn glass follows the theme picked on the card
        for (auto p : panels) {
            recolour(p);
            InvalidateRect(p->w, nullptr, FALSE);
        }
        editorShow(); // the card in the new colours
    } else if (m == EV_CONFIG) {
        if(editing)setEditing(false);
        startLivePause();
        tilingGroups.update(device,host,true);
        tilingFrame.configure(host);
        tilingOverlay.end();
        loadSettings();
        if (ini(host.config, L"windows", L"layout") == L"smart" || ini(host.config, L"windows", L"layout") == L"ribbon") tilingNotice.refresh(device, host);
        else tilingNotice.destroy();
        for (auto p : panels) {
            recolour(p);
            p->workSync.request(workarea_sync::Trigger::Display, GetTickCount64());
            place(p);
            refresh(p);
        }
        if (desktop) InvalidateRect(desktop, nullptr, TRUE);
    }
    if (m == EV_DISPLAY) {
        bool editCancelled = editing;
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
        if (editCancelled) noticeEditCancelled();
        if (desktop)
            SetWindowPos(desktop, HWND_BOTTOM, GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                         GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN), SWP_NOACTIVATE);
    }
    if (m == EV_STATUS) {
        if ((int)a != current)
            for (auto p : panels) { // start the glide from wherever the highlight is now
                float shown = p->glideFrom < 0 ? (float)current : p->glideFrom + (current - p->glideFrom) * motion::ease(p->glide);
                p->glideFrom = shown;
                p->glide = ui::reducedMotion() ? 1.f : 0.f;
                SetTimer(p->w, 6, 15, nullptr);
            }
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
    if (m == EV_REFRESH || m == EV_STATUS) {
        for (auto p : panels) refresh(p);
        livePause.poke(); // windows changed: the wallpaper pause looks again (it sleeps otherwise)
    }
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
    stopWindowsPins();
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
