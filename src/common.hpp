#pragma once
#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <dwmapi.h>
#include <string>
#include <atomic>
#include <memory>
#include <vector>
#include <algorithm>
#include <cwctype>
#include <cstdint>
#include <cstdio>
#include "explorer_launch.hpp"
#include "launch_watch.hpp"
#include "safe_mode.hpp"
#include "skin.hpp"
#include "tiling_types.hpp"
#include "uipi.hpp"
#include "strings.hpp"

struct TilingPreview {
    UINT size = sizeof(TilingPreview);
    tiletree::DropZone zone = tiletree::DropZone::None;
    RECT bounds{};
    RECT targetBounds{};
    HWND target = nullptr;
    BOOL allowed = FALSE;
};
using TilingPreviewFn = BOOL (*)(HWND, POINT, TilingPreview*);

// EV_STATUS: wParam = current workspace, lParam bit 0 = tiling on, bit 1 = ribbon layout (0 when tiling is paused).
constexpr UINT EV_REFRESH = WM_APP + 10, EV_COMMAND = WM_APP + 11, EV_STATUS = WM_APP + 12, EV_DISPLAY = WM_APP + 13,
               EV_DRAG = WM_APP + 14, EV_HEALTH = WM_APP + 15, EV_CONFIG = WM_APP + 16, EV_RELOAD = WM_APP + 17,
               // wParam: bit i set when workspace i holds at least one managed window.
               EV_SPACES = WM_APP + 18, EV_TILING_NOTICE = WM_APP + 19, EV_FOREGROUND = WM_APP + 20,
               EV_TILING_FRAME = WM_APP + 21, EV_MINIMIZE = WM_APP + 22, EV_GROUPS = WM_APP + 23,
               // Posted to the controller by a launch worker of the core process: wParam = Win32 error, lParam = 0.
               EV_LAUNCH_FAILED = WM_APP + 24,
               // To the modules: wParam 1 = a fullscreen game or video came to the front, 0 = it left (see main.cpp `setGame`). While it
               // is in front nothing is polled, redrawn or refreshed, and the GPU device is given back; EV_REFRESH follows on return.
               EV_GAME = WM_APP + 25,
               // To the modules: lParam = a window that carries `NotNow.Hidden` (kept hidden for another workspace) just got hidden. When
               // that was not our own SW_HIDE, its application hid it (closed to the tray) and it must not be shown on return (windows.cpp).
               EV_HIDDEN = WM_APP + 26,
               // Posted when Explorer's own Shell_TrayWnd/Shell_SecondaryTrayWnd shows, moves, or appears (P1 workarea/taskbar).
               EV_EXPLORER_BAR = WM_APP + 27;
// Property of the controller window while a fullscreen game is in front (set by the core before EV_GAME is sent).
inline constexpr wchar_t GameProperty[] = L"NotNow.GameFront";
inline constexpr wchar_t GameMonitorProperty[] = L"NotNow.GameMonitor";
// Sent to the windows module's sink window (the handle is the property `NotNow.WhySink` of the controller): wParam = the window, lParam = a
// whyhere::Facts to fill (window_reason.hpp). Answered synchronously on the sink's thread.
constexpr UINT MSG_EXPLAIN_WINDOW = WM_APP + 93;
enum Command {
    Launch = 1,
    ToggleTile,
    ToggleFloat,
    FocusNext,
    FocusPrevious,
    NextLayout = 6,
    GrowMaster = 7,
    ShrinkMaster = 8,
    ShowSettings = 9,
    ReloadConfig = 10,
    OpenFiles = 11,
    OpenSound = 12,
    OpenNetwork = 13,
    OpenPower = 14,
    // 15 was the region screenshot (removed: it clashed with the Snipping Tool)
    ShowOnboarding = 16,
    LayoutMaster = 20,
    LayoutGrid = 21,
    LayoutColumns = 22,
    LayoutMonocle = 23,
    LayoutSmart = 24,
    LayoutRibbon = 25,
    LayoutGroups = 26,
    FocusLeft = 30, FocusRight, FocusUp, FocusDown,
    SwapLeft, SwapRight, SwapUp, SwapDown,
    UndoTiling = 38,
    RetryTiling = 39,
    SaveTilingLayout = 40, RestoreTilingLayout = 41,
    MinimizeManaged = 42,
    GroupBegin = 43, GroupJoin = 44, GroupLeave = 45, GroupDissolve = 46,
    GroupPrevious = 47, GroupNext = 48, GroupSelect = 49,
    Scratchpad = 50, Scratchpad2 = 51, Scratchpad3 = 52, // named scratchpads (windows.cpp)
    TogglePin = 53, // keep the target window above all others on every workspace
    RuleFromWindow = 54, // write a floating rule for the target window's program and class ("Why is this window here?")
    DisableTiling = 55, // switch tiling off (never on): the "another layout program is running" notice
    Workspace = 100,
    MoveWorkspace = 200,
    Quit = 300,
    RestoreExplorer = 301,
    RestartSafe = 302,   // restart this core in safe mode (safe_mode.hpp)
    RestartNormal = 303, // restart it normally
    ActivateTask = 310,  // 310..318: the panel button N (Win+N when [keys] winNumbersTasks=1); the panel handles it
    EditPanel = 320      // the panel's edit mode (Settings > Panel > Edit the panel); the panel handles it
};
struct Host {
    HWND window;
    const wchar_t* config;
    BOOL shell;
    void (*enter)() = nullptr;
    void (*leave)() = nullptr;
};
struct Activity {
    const Host& host;
    explicit Activity(const Host& h) : host(h) {
        if (host.enter) host.enter();
    }
    ~Activity() {
        if (host.leave) host.leave();
    }
    Activity(const Activity&) = delete;
    Activity& operator=(const Activity&) = delete;
};
inline std::wstring stamp() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t text[32];
    swprintf(text, 32, L"%02d:%02d:%02d.%03d", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    return text;
}
// Append-mode log file that rolls over to `<name>.1` after 1 MiB, so a long session cannot grow it without limit.
inline FILE* openLog(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data) && data.nFileSizeHigh == 0 && data.nFileSizeLow > (1u << 20))
        MoveFileExW(path.c_str(), (path + L".1").c_str(), MOVEFILE_REPLACE_EXISTING);
    return _wfopen(path.c_str(), L"a");
}
inline void logLine(const std::wstring& path, const std::wstring& line) {
    static SRWLOCK lock = SRWLOCK_INIT;
    AcquireSRWLockExclusive(&lock);
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data) && data.nFileSizeHigh == 0 && data.nFileSizeLow > (1u << 20))
        MoveFileExW(path.c_str(), (path + L".1").c_str(), MOVEFILE_REPLACE_EXISTING);
    HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        std::wstring text = line + L"\r\n";
        int bytes = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
        if (bytes > 0) {
            std::string utf8((size_t)bytes, '\0');
            WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), utf8.data(), bytes, nullptr, nullptr);
            DWORD wrote = 0;
            WriteFile(file, utf8.data(), (DWORD)utf8.size(), &wrote, nullptr);
        }
        CloseHandle(file);
    }
    ReleaseSRWLockExclusive(&lock);
}
inline void startupLog(const Host& host, const wchar_t* message) {
    logLine(std::wstring(host.config) + L".log", std::to_wstring(GetCurrentProcessId()) + L" " + message);
}
using StartFn = BOOL (*)(const Host*);
using StopFn = void (*)();
using EventFn = void (*)(UINT, WPARAM, LPARAM);
using FilterFn = BOOL (*)(MSG*);
inline constexpr UINT ModuleAbi = 3;
#define MODULE_ABI_EXPORT                                                                                              \
    extern "C" __declspec(dllexport) UINT AbiVersion() {                                                               \
        return ModuleAbi;                                                                                              \
    }
inline bool compatibleHost() {
    auto version = (UINT(*)())GetProcAddress(GetModuleHandleW(nullptr), "HostAbiVersion");
    return version && version() == ModuleAbi;
}
inline std::wstring ini(const wchar_t* file, const wchar_t* section, const wchar_t* key,
                        const wchar_t* fallback = L"") {
    wchar_t b[4096];
    GetPrivateProfileStringW(section, key, fallback, b, 4096, file);
    return b;
}
inline int number(const wchar_t* f, const wchar_t* s, const wchar_t* k, int d, int low, int high) {
    return std::clamp((int)GetPrivateProfileIntW(s, k, d, f), low, high);
}
inline COLORREF color(const wchar_t* f, const wchar_t* key, const wchar_t* def) {
    skin::Palette palette; // `palette=light` and `palette=material` supply the four base colours themselves
    auto name = ini(f, L"appearance", L"palette", L"custom");
    if (!wcscmp(key, L"accent") && name != L"material" && ini(f, L"appearance", L"accentFrom", L"theme") == L"wallpaper") {
        auto seed = skin::readSeed(); // the hue the core takes from the wallpaper on screen (main.cpp refreshThemeSeed)
        if (seed.valid) return skin::wallpaperAccent(seed, color(f, L"background", L"181B24"));
    }
    if (skin::resolve(name, palette)) {
        if (!wcscmp(key, L"background")) return palette.bg;
        if (!wcscmp(key, L"foreground")) return palette.fg;
        if (!wcscmp(key, L"accent")) return palette.accent;
        if (!wcscmp(key, L"muted")) return palette.muted;
    }
    auto v = ini(f, L"appearance", key, def);
    wchar_t* end = nullptr;
    auto x = wcstoul(v.c_str(), &end, 16);
    if (v.size() != 6 || *end) x = wcstoul(def, nullptr, 16);
    return RGB((x >> 16) & 255, (x >> 8) & 255, x & 255);
}
inline std::wstring monoFontName(const wchar_t* f) { // `[appearance] monoFont=` (empty = Cascadia Mono)
    auto face = ini(f, L"appearance", L"monoFont", L"");
    return face.empty() ? L"Cascadia Mono" : face;
}
// The font of the panel and the tray on it: `[appearance] panelFont=` (13.11.2026), empty = the font of every window.
inline std::wstring panelFontName(const wchar_t* f) {
    auto face = ini(f, L"appearance", L"panelFont", L"");
    return face.empty() ? ini(f, L"appearance", L"font", L"Segoe UI") : face;
}
struct Theme {
    COLORREF bg, fg, accent, muted;
    COLORREF danger = RGB(235, 92, 92), warning = RGB(250, 194, 77); // `danger=` / `warning=` of [appearance]
    HFONT font = nullptr;
    HBRUSH brush = nullptr;
    // `bar`: the panel and the tray on it, which may have colours and a font of their own (`[appearance] panelBackground`,
    // `panelText`, `panelFont`; empty = the theme's). The text still reads at 4.5:1 on the bar's own background.
    void init(const wchar_t* f, int dpi = 96, int size = 14, bool bar = false) {
        bg = color(f, L"background", L"181B24");
        fg = color(f, L"foreground", L"C6D0F5");
        if (bar && ini(f, L"appearance", L"panelBackground", L"").size() == 6) bg = color(f, L"panelBackground", L"181B24");
        if (bar && ini(f, L"appearance", L"panelText", L"").size() == 6) fg = color(f, L"panelText", L"C6D0F5");
        accent = color(f, L"accent", L"8CAAEE");
        muted = color(f, L"muted", L"8B91AD");
        danger = color(f, L"danger", L"EB5C5C");
        warning = color(f, L"warning", L"FAC24D");
        auto roles = skin::readable({bg, fg, accent, muted, danger, warning}); // same roles as ui::Style: 4.5:1 on the background
        fg = roles.fg, accent = roles.accent, muted = roles.muted, danger = roles.danger, warning = roles.warning;
        HIGHCONTRASTW contrast{sizeof(contrast)};
        if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) && (contrast.dwFlags & HCF_HIGHCONTRASTON)) {
            bg = GetSysColor(COLOR_WINDOW);
            fg = GetSysColor(COLOR_WINDOWTEXT);
            accent = GetSysColor(COLOR_HOTLIGHT);
            muted = GetSysColor(COLOR_GRAYTEXT);
        }
        auto face = bar ? panelFontName(f) : ini(f, L"appearance", L"font", L"Segoe UI");
        font = CreateFontW(-MulDiv(size, dpi, 96), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face.c_str());
        brush = CreateSolidBrush(bg);
    }
    void free() {
        if (font) DeleteObject(font);
        if (brush) DeleteObject(brush);
        font = nullptr;
        brush = nullptr;
    }
};
// A colour change is a short crossfade, never a jump (owner, 12.11.2026: light/dark, a new wallpaper hue, a picked theme).
// `start` keeps where the colours were and puts them back into the theme; `step` moves them to the new ones and returns true
// while it is still on its way. Linear over `seconds`, eased out; with reduced motion the new colours are simply there.
struct ThemeFade {
    COLORREF from[6]{}, to[6]{};
    float t = 1.f;
    static void read(const Theme& th, COLORREF* out) {
        out[0] = th.bg, out[1] = th.fg, out[2] = th.accent, out[3] = th.muted, out[4] = th.danger, out[5] = th.warning;
    }
    static void write(Theme& th, const COLORREF* in) {
        th.bg = in[0], th.fg = in[1], th.accent = in[2], th.muted = in[3], th.danger = in[4], th.warning = in[5];
    }
    bool running() const { return t < 1.f; }
    // `before`: the colours on screen now (a fade cut short hands over its in-between colours). False = nothing changed.
    bool start(const Theme& before, Theme& now, bool reduced) {
        read(before, from);
        read(now, to);
        bool differs = false;
        for (int i = 0; i < 6; ++i) differs = differs || from[i] != to[i];
        t = differs && !reduced ? 0.f : 1.f;
        if (running()) write(now, from);
        return running();
    }
    bool step(Theme& th, float dt, float seconds) {
        if (!running()) return false;
        t = std::min(1.f, t + dt / std::max(.001f, seconds));
        float k = 1.f - (1.f - t) * (1.f - t) * (1.f - t);
        COLORREF mixed[6];
        for (int i = 0; i < 6; ++i) mixed[i] = t >= 1.f ? to[i] : skin::over(to[i], from[i], k);
        write(th, mixed);
        return running();
    }
};
inline void label(HDC dc, RECT r, const std::wstring& text, COLORREF c,
                  UINT flags = DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS) {
    SetTextColor(dc, c);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, text.c_str(), (int)text.size(), &r, flags);
}
inline std::wstring title(HWND w) {
    wchar_t b[512];
    GetWindowTextW(w, b, 512);
    return b;
}
// `allowHidden`: a window the tiler hid for another workspace still counts (the panel lists it with [mouse] taskAllSpaces=1).
inline bool appWindow(HWND w, bool allowHidden = false) {
    if ((!allowHidden && !IsWindowVisible(w)) || GetAncestor(w, GA_ROOT) != w || !GetWindowTextLengthW(w)) return false;
    DWORD pid;
    GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId()) return false;
    auto ex = GetWindowLongPtrW(w, GWL_EXSTYLE);
    if (ex & WS_EX_TOOLWINDOW || ex & WS_EX_NOACTIVATE) return false;
    if (GetWindow(w, GW_OWNER) && !(ex & WS_EX_APPWINDOW)) return false;
    DWORD cloaked = 0;
    DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    // A tile glide or parked tab/column keeps the real window on the task list of its workspace.
    // A workspace cloak belongs to another space and appears only when `allowHidden` (taskAllSpaces=1) is asked.
    if (cloaked && !GetPropW(w, L"NotNow.MotionCloak") &&
        !(GetPropW(w, L"NotNow.RibbonParked") && !GetPropW(w, L"NotNow.WorkspaceCloak")) &&
        !(allowHidden && GetPropW(w, L"NotNow.WorkspaceCloak")))
        return false;
    wchar_t cls[128];
    GetClassNameW(w, cls, 128);
    return wcscmp(cls, L"Progman") && wcscmp(cls, L"WorkerW") && wcscmp(cls, L"Shell_TrayWnd") &&
           wcscmp(cls, L"Shell_SecondaryTrayWnd");
}
// Windows' own flyouts (clipboard history, quick settings, Start, search, emoji panel) are transparent host windows as
// big as the monitor; they must never count as a fullscreen game, or the panel and tray hide and the Win-chord hook
// is dropped every time one opens.
inline bool shellSurfaceProcess(DWORD pid) {
    // The answer is asked again for the same foreground process every second or faster: remember it for a few seconds
    // (a process image does not change; a recycled id is the only risk and 5 s keeps it small).
    thread_local DWORD lastPid = 0;
    thread_local ULONGLONG lastAt = 0;
    thread_local bool lastShell = false;
    auto tick = GetTickCount64();
    if (pid == lastPid && tick - lastAt < 5000) return lastShell;
    bool shell = false;
    if (auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t path[MAX_PATH * 2];
        DWORD length = MAX_PATH * 2;
        if (QueryFullProcessImageNameW(process, 0, path, &length)) {
            auto name = wcsrchr(path, L'\\');
            name = name ? name + 1 : path;
            for (auto known : {L"explorer.exe", L"ShellExperienceHost.exe", L"StartMenuExperienceHost.exe", L"SearchHost.exe",
                               L"TextInputHost.exe", L"ShellHost.exe"})
                shell = shell || !_wcsicmp(name, known);
        }
        CloseHandle(process);
    }
    lastPid = pid;
    lastAt = tick;
    lastShell = shell;
    return shell;
}
// Programs whose fullscreen is no game (browsers on F11, video players): the Win-chord hook stays on and game mode does not start.
// `[game] keepHooks=` (a `;` list of image names); the core copies it into the environment variable below at start and on every
// reload, because every module DLL has its own copy of this header.
inline const wchar_t* DefaultKeepHooks =
    L"brave.exe;chrome.exe;msedge.exe;firefox.exe;opera.exe;vivaldi.exe;browser.exe;vlc.exe;mpv.exe;mpc-hc64.exe;mpc-hc.exe;potplayermini64.exe;potplayermini.exe;video.ui.exe;kodi.exe";
inline const wchar_t* KeepHooksVariable = L"NOTNOW_KEEPHOOKS";
inline bool listedProcess(const std::wstring& list, const wchar_t* name) {
    if (!name || !*name) return false;
    size_t at = 0;
    while (at <= list.size()) {
        auto end = list.find(L';', at);
        auto item = list.substr(at, end == std::wstring::npos ? end : end - at);
        while (!item.empty() && iswspace(item.front())) item.erase(item.begin());
        while (!item.empty() && iswspace(item.back())) item.pop_back();
        if (!item.empty() && !_wcsicmp(item.c_str(), name)) return true;
        if (end == std::wstring::npos) break;
        at = end + 1;
    }
    return false;
}
inline bool keepHooksProcess(DWORD pid) {
    thread_local DWORD lastPid = 0;
    thread_local ULONGLONG lastAt = 0;
    thread_local bool lastAnswer = false;
    auto tick = GetTickCount64();
    if (pid == lastPid && tick - lastAt < 5000) return lastAnswer;
    bool listed = false;
    wchar_t value[4096]{};
    if (GetEnvironmentVariableW(KeepHooksVariable, value, 4096) > 0) {
        if (auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
            wchar_t path[MAX_PATH * 2];
            DWORD length = MAX_PATH * 2;
            if (QueryFullProcessImageNameW(process, 0, path, &length)) {
                auto name = wcsrchr(path, L'\\');
                listed = listedProcess(value, name ? name + 1 : path);
            }
            CloseHandle(process);
        }
    }
    lastPid = pid;
    lastAt = tick;
    lastAnswer = listed;
    return listed;
}
// The foreground window. Only the input desktop has one, so a test on a private desktop names the class of a window that plays
// it (NOTNOW_FAKE_FOREGROUND, read once; the same kind of seam as the fake work-area and taskbar stores).
inline HWND foregroundWindow() {
    static const std::wstring fake = [] {
        wchar_t value[128]{};
        GetEnvironmentVariableW(L"NOTNOW_FAKE_FOREGROUND", value, 128);
        return std::wstring(value);
    }();
    if (fake.empty()) return GetForegroundWindow();
    // Browsers have several top-level widgets with one class, including hidden helper windows.
    for (HWND w=nullptr;(w=FindWindowExW(nullptr,w,fake.c_str(),nullptr));)
        if (IsWindowVisible(w) && !IsIconic(w)) return w;
    return nullptr;
}
inline bool styleHasCaption(LONG_PTR style) { return (style & WS_CAPTION) && !(style & WS_POPUP); }
inline bool hasNoCaption(HWND window);
// The foreground window when it covers `monitor` like a fullscreen game or
// video: borderless or exclusive, not maximized. Shell surfaces are ignored.
inline HWND coveringWindow(HWND w, HMONITOR monitor) {
    if (!w || !IsWindowVisible(w) || IsIconic(w)) return nullptr;
    // A browser can enter video fullscreen in the same HWND that was our FullTile. Its caption disappears,
    // so the old FullTile marker (or WS_MAXIMIZE) must not exempt the video from hiding the panel.
    // Borderless popups (e.g. Dota 2: WS_POPUP | WS_CAPTION) have no visible title bar, so treat them via hasNoCaption().
    bool caption = !hasNoCaption(w);
    if (caption && (IsZoomed(w) || GetPropW(w, L"NotNow.FullTile"))) return nullptr;
    // A full-screen overlay of ours in another process is no game either: while it was taken
    // for one the keyboard hooks were off and a tap on Win opened the Start menu over it.
    if (GetPropW(w, L"NotNow.Overlay")) return nullptr;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId()) return nullptr;
    wchar_t cls[64]{};
    GetClassNameW(w, cls, 64);
    if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW") || !wcscmp(cls, L"Shell_TrayWnd")) return nullptr;
    if (MonitorFromWindow(w, MONITOR_DEFAULTTONULL) != monitor) return nullptr;
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(monitor, &mi)) return nullptr;
    RECT r{};
    // Borderless media uses its outer bounds; DWM's extended bounds can lag the native fullscreen transition.
    if (!caption || FAILED(DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) GetWindowRect(w, &r);
    bool covers = r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top && r.right >= mi.rcMonitor.right &&
                  r.bottom >= mi.rcMonitor.bottom;
    return covers && !shellSurfaceProcess(pid) ? w : nullptr;
}
inline HWND coveringForeground(HMONITOR monitor) { return coveringWindow(foregroundWindow(),monitor); }
// Geometry and game policy are separate: browsers/players still cover the panel, but retain their shell shortcuts.
inline HWND fullscreenForeground(HMONITOR monitor) {
    auto w = coveringForeground(monitor);
    DWORD pid = 0;
    if (w) GetWindowThreadProcessId(w, &pid);
    return w && !keepHooksProcess(pid) ? w : nullptr;
}
// Monitor of a fullscreen game or video in front, else null.
inline HMONITOR gameMonitorInFront() {
    auto w = foregroundWindow();
    if (!w) return nullptr;
    auto monitor = MonitorFromWindow(w, MONITOR_DEFAULTTONULL);
    return monitor && fullscreenForeground(monitor) != nullptr ? monitor : nullptr;
}
// True while a fullscreen game or video is in front: shell hotkeys must not touch windows then.
inline bool gameInFront() { return gameMonitorInFront() != nullptr; }
// ShowWindowAsync is a posted message, and UIPI drops it for a window of a higher integrity level; SetForegroundWindow can be
// refused too. An installer waiting for its UAC prompt (the consent "interim" window, 5.11.2026 owner report: Hamachi) then
// never came up from the panel, while Explorer's taskbar opened the prompt. The Alt+Tab switch does both inside the window manager.
// Only a user's click asks for it (`userChoice`): the tiling focus calls activate() on its own, and the Alt+Tab switch there
// moved windows of the layout (integration test "foreign smart window restores its previous layout slot").
struct ActivateOps {
    bool (*isIconic)(HWND) = [](HWND h) -> bool { return IsIconic(h) != FALSE; };
    void (*restoreAsync)(HWND) = [](HWND h) { ShowWindowAsync(h, SW_RESTORE); };
    bool (*setForeground)(HWND) = [](HWND h) -> bool { return SetForegroundWindow(h) != FALSE; };
    bool (*inFront)(HWND) = [](HWND h) -> bool { return GetAncestor(GetForegroundWindow(), GA_ROOT) == GetAncestor(h, GA_ROOT); };
    HWND (*foreground)() = []() -> HWND { return GetForegroundWindow(); };
    DWORD (*threadPid)(HWND, DWORD*) = [](HWND h, DWORD* pid) -> DWORD { return GetWindowThreadProcessId(h, pid); };
    DWORD (*selfThread)() = []() -> DWORD { return GetCurrentThreadId(); };
    bool (*isHung)(HWND) = [](HWND h) -> bool { return IsHungAppWindow(h) != FALSE; };
    bool (*attach)(DWORD, DWORD, BOOL) = [](DWORD a, DWORD b, BOOL f) -> bool { return AttachThreadInput(a, b, f) != FALSE; };
    void (*bringToTop)(HWND) = [](HWND h) { BringWindowToTop(h); };
    bool (*uipiBlocked)(HWND) = [](HWND h) -> bool { return uipi::blocksInput(h); };
    void (*switchTo)(HWND) = [](HWND h) { SwitchToThisWindow(h, TRUE); };
};
inline void activateWith(HWND w, bool userChoice, const ActivateOps& ops) {
    bool iconic = ops.isIconic(w);
    if (iconic) ops.restoreAsync(w);
    bool front = ops.setForeground(w) && ops.inFront(w);
    if (userChoice && !front) {
        // A resident background program (the Alt+Tab strip) has no right to take the focus: Windows hands it only to the program
        // that got the last input. Joining the input queue of the window that has the focus borrows that right for a moment.
        HWND currentFront = ops.foreground();
        DWORD mine = ops.selfThread(), theirs = currentFront ? ops.threadPid(currentFront, nullptr) : 0;
        bool joined = theirs && theirs != mine && !ops.isHung(currentFront) && ops.attach(mine, theirs, TRUE);
        ops.bringToTop(w);
        ops.setForeground(w);
        if (joined) ops.attach(mine, theirs, FALSE);
        front = ops.inFront(w);
    }
    // Same-IL ShowWindowAsync(SW_RESTORE) is queued asynchronously and does not flip IsIconic instantaneously: reserve
    // SwitchToThisWindow strictly as the final fallback when foreground activation failed or UIPI dropped SW_RESTORE.
    if (userChoice && (!front || (iconic && ops.uipiBlocked(w) && ops.isIconic(w)))) ops.switchTo(w);
}
inline void activate(HWND w, bool userChoice = false) { activateWith(w, userChoice, ActivateOps{}); }
// Where a flyout belongs: the panel element that opens it with a click (the clock for the calendar, the quick-settings module,
// the tray). A hotkey asks the same element, so the flyout stands in the same place however it was opened. The panel and the
// tray answer this message with the screen point where the flyout hangs (packed, see packAnchor), 0 for "not mine".
// LPARAM 0 is that point. For the clock, LPARAM 1 is the clock rectangle's top-left and LPARAM 2 its bottom-right (same packing):
// the calendar grows from that rectangle.
enum FlyoutKind { FlyoutClock = 1, FlyoutQuick = 2, FlyoutTray = 3, FlyoutSound = 4, FlyoutNetwork = 5, FlyoutPower = 6 };
inline UINT flyoutAnchorMessage() {
    static const UINT message = RegisterWindowMessageW(L"NotNow.FlyoutAnchor");
    return message;
}
inline LRESULT packAnchor(POINT p) { return ((LRESULT)1 << 62) | ((LRESULT)(unsigned short)(short)p.x << 16) | (LRESULT)(unsigned short)(short)p.y; }
inline bool unpackAnchor(LRESULT r, POINT& p) {
    if (!((r >> 62) & 1)) return false;
    p.x = (short)((r >> 16) & 0xFFFF);
    p.y = (short)(r & 0xFFFF);
    return true;
}
// The anchor of `kind` on the panel of the monitor under the cursor (else the first one that answers); false: open the old way.
inline bool flyoutAnchor(FlyoutKind kind, POINT& out) {
    POINT cursor{};
    GetCursorPos(&cursor);
    auto here = MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY);
    bool found = false;
    for (auto cls : {kind == FlyoutClock ? L"NotNow.Panel" : L"Shell_TrayWnd"})
        for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, cls, nullptr)) != nullptr;) {
            DWORD pid = 0;
            GetWindowThreadProcessId(w, &pid);
            DWORD_PTR answer = 0;
            POINT at{};
            if (pid != GetCurrentProcessId() ||
                !SendMessageTimeoutW(w, flyoutAnchorMessage(), (WPARAM)kind, 0, SMTO_ABORTIFHUNG, 200, &answer) ||
                !unpackAnchor((LRESULT)answer, at))
                continue;
            bool onThisMonitor = MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST) == here;
            if (!found || onThisMonitor) { out = at; found = true; }
            if (onThisMonitor) return true;
        }
    return found;
}
// The clock rectangle (screen pixels) of the panel a click would use. `sameProcess`: the panel and the launcher share
// NotNow.exe; the calendar process passes false because it is NotNowQuick.exe. Coordinates use the same 16-bit packing as the anchor.
inline bool flyoutOrigin(FlyoutKind kind, RECT& out, bool sameProcess = true) {
    if (kind != FlyoutClock) return false;
    POINT cursor{};
    GetCursorPos(&cursor);
    auto here = MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY);
    bool found = false;
    for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, L"NotNow.Panel", nullptr)) != nullptr;) {
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        if (sameProcess && pid != GetCurrentProcessId()) continue;
        auto ask = [&](LPARAM part, POINT& at) {
            DWORD_PTR answer = 0;
            return SendMessageTimeoutW(w, flyoutAnchorMessage(), (WPARAM)kind, part, SMTO_ABORTIFHUNG, 200, &answer) &&
                   unpackAnchor((LRESULT)answer, at);
        };
        POINT lt{}, rb{};
        if (!ask(1, lt) || !ask(2, rb) || rb.x <= lt.x || rb.y <= lt.y) continue;
        RECT r{lt.x, lt.y, rb.x, rb.y};
        bool onThis = MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST) == here;
        if (!found || onThis) {
            out = r;
            found = true;
        }
        if (onThis) return true;
    }
    return found;
}
// A window with no title bar. Dota 2 is a WS_POPUP covering the whole monitor yet carries the WS_CAPTION bits (style
// 0x96CA0000, owner test 11.11.2026); a popup has no visible caption, so it counts as borderless too.
inline bool hasNoCaption(HWND window) {
    return !styleHasCaption(GetWindowLongPtrW(window, GWL_STYLE));
}
inline bool borderlessFullscreen(HWND window, bool includeHidden = false) {
    if ((!includeHidden && !IsWindowVisible(window)) || IsIconic(window) || IsZoomed(window) ||
        !hasNoCaption(window)) return false;
    RECT bounds{};
    MONITORINFO monitor{sizeof(monitor)};
    if (!GetWindowRect(window, &bounds) ||
        !GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor)) return false;
    return bounds.left <= monitor.rcMonitor.left && bounds.top <= monitor.rcMonitor.top &&
           bounds.right >= monitor.rcMonitor.right && bounds.bottom >= monitor.rcMonitor.bottom;
}
inline void restorePlacement(HWND window, WINDOWPLACEMENT placement) {
    if (borderlessFullscreen(window, true)) return;
    auto parked = GetPropW(window, L"NotNow.RibbonParked");
    if (IsIconic(window) && (!parked || parked != GetPropW(window, L"NotNow.Managed"))) placement.showCmd = SW_SHOWMINIMIZED;
    placement.flags |= WPF_ASYNCWINDOWPLACEMENT;
    SetWindowPlacement(window, &placement);
}
// "Mod" is the main shell modifier: Win when NotNow Shell replaces Explorer (shell or hot-swap mode, where Explorer
// no longer owns Win shortcuts). Next to Explorer `[keys] modifier=` picks it (owner, 10.11.2026):
//   win         Win, taken from Explorer with a low-level keyboard hook (winkeys); the default, also what a missing key means
//               (owner, 10.11.2026; DECISIONS.md);
//   winctrlalt  Win+Ctrl+Alt: ordinary RegisterHotKey chords, no low-level keyboard hook at all
//               (Windows leaves every Win+Ctrl+Alt chord free, while Win+Alt+digits, Win+Ctrl+digits ... are Explorer's);
//   ctrlalt     Ctrl+Alt (collides with AltGr on many European layouts), opt-in.
constexpr UINT ModWinCtrlAlt = MOD_WIN | MOD_CONTROL | MOD_ALT;
inline UINT modifierFromName(const std::wstring& name) {
    if (!_wcsicmp(name.c_str(), L"win")) return MOD_WIN;
    if (!_wcsicmp(name.c_str(), L"winctrlalt")) return ModWinCtrlAlt;
    return MOD_CONTROL | MOD_ALT;
}
inline const wchar_t* modifierName(UINT modifier) {
    return modifier == MOD_WIN ? L"Win" : modifier == ModWinCtrlAlt ? L"Win+Ctrl+Alt" : L"Ctrl+Alt";
}
inline UINT modifierFor(const wchar_t* config, BOOL shell) {
    if (shell) return MOD_WIN;
    if (safemode::active()) return MOD_CONTROL | MOD_ALT; // safe mode never needs the Win-chord keyboard hook
    wchar_t value[16]{};
    GetPrivateProfileStringW(L"keys", L"modifier", L"win", value, 16, config);
    return modifierFromName(value);
}
// May this configuration install the low-level keyboard hook (winkeys, the Start menu hook)? Only when the user chose to
// take Win chords from Windows (`modifier=win`) or NotNow Shell is the shell; never in safe mode.
inline bool keyboardHookAllowed(const wchar_t* config, BOOL shell) {
    if (safemode::active()) return false;
    return shell || modifierFor(config, FALSE) == MOD_WIN;
}
inline bool parseHotkey(const std::wstring& s, UINT& mods, UINT& vk, UINT modifier = MOD_CONTROL | MOD_ALT) {
    mods = MOD_NOREPEAT;
    vk = 0;
    size_t p = 0;
    while (p < s.size()) {
        auto e = s.find(L'+', p);
        auto t = s.substr(p, e == std::wstring::npos ? e : e - p);
        while (!t.empty() && iswspace(t.front())) t.erase(t.begin());
        while (!t.empty() && iswspace(t.back())) t.pop_back();
        std::transform(t.begin(), t.end(), t.begin(), towlower);
        if (t == L"mod")
            mods |= modifier;
        else if (t == L"ctrl")
            mods |= MOD_CONTROL;
        else if (t == L"alt")
            mods |= MOD_ALT;
        else if (t == L"shift")
            mods |= MOD_SHIFT;
        else if (t == L"win")
            mods |= MOD_WIN;
        else {
            if (vk) return false;
            if (t == L"space")
                vk = VK_SPACE;
            else if (t == L"tab")
                vk = VK_TAB;
            else if (t == L"escape" || t == L"esc")
                vk = VK_ESCAPE;
            else if (t == L"enter")
                vk = VK_RETURN;
            else if (t == L"left")
                vk = VK_LEFT;
            else if (t == L"right")
                vk = VK_RIGHT;
            else if (t == L"up")
                vk = VK_UP;
            else if (t == L"down")
                vk = VK_DOWN;
            else if (t == L"grave")
                vk = VK_OEM_3; // the backtick / tilde key
            else if (t == L"home")
                vk = VK_HOME;
            else if (t == L"end")
                vk = VK_END;
            else if (t == L"delete")
                vk = VK_DELETE;
            else if (t == L"comma")
                vk = VK_OEM_COMMA;
            else if (t == L"period")
                vk = VK_OEM_PERIOD;
            else if (t == L"printscreen" || t == L"prtsc")
                vk = VK_SNAPSHOT;
            else if (t.size() == 1 && ((t[0] >= L'a' && t[0] <= L'z') || (t[0] >= L'0' && t[0] <= L'9')))
                vk = (UINT)towupper(t[0]);
            else if (t.size() >= 2 && t[0] == L'f') {
                wchar_t* end = nullptr;
                long function = wcstol(t.c_str() + 1, &end, 10);
                if (*end || function < 1 || function > 24) return false;
                vk = VK_F1 + (UINT)function - 1;
            } else
                return false;
        }
        if (e == std::wstring::npos) break;
        p = e + 1;
    }
    return vk != 0 && !s.empty() && s.back() != L'+';
}
inline bool safeOptionalHotkey(UINT modifiers, UINT key) {
    return (modifiers & (MOD_CONTROL | MOD_ALT | MOD_WIN)) || (key >= VK_F13 && key <= VK_F24);
}
// Win shortcuts that RegisterHotKey cannot get (Explorer owns them, or Windows reserves them) are caught with a
// low-level keyboard hook instead: the matching key is swallowed and WM_HOTKEY is posted to the registered
// window. A dummy key press keeps Explorer from opening the Start menu when Win is released afterwards.
// Each module DLL has its own copy of this table and hook; modules must call unbindAll before they unload.

namespace winkeys {
struct Entry {
    UINT mods, vk;
    HWND window;
    int id;
    bool block = false; // swallowed only: the chord does nothing and Windows never sees it
    bool (*when)() = nullptr; // an extra condition checked on the hook thread; must be quick
};
inline std::vector<Entry>& table() {
    static std::vector<Entry> entries;
    return entries;
}
// Only touched by the hook thread (and by add/remove after the thread has been joined).
inline std::vector<DWORD>& held() {
    static std::vector<DWORD> keys;
    return keys;
}
inline HHOOK& handle() {
    static HHOOK hook = nullptr;
    return hook;
}
// True once the hook thread installed its hook.
inline std::atomic<bool>& alive() {
    static std::atomic<bool> flag{false};
    return flag;
}
// The table is read by the hook thread and edited by the UI thread.
struct Lock {
    CRITICAL_SECTION section;
    Lock() { InitializeCriticalSection(&section); }
};
inline CRITICAL_SECTION& lock() {
    static Lock instance;
    return instance.section;
}
struct Guard {
    Guard() { EnterCriticalSection(&lock()); }
    ~Guard() { LeaveCriticalSection(&lock()); }
};
struct Thread {
    HANDLE thread = nullptr, ready = nullptr;
    DWORD id = 0;
};
inline Thread& worker() {
    static Thread instance;
    return instance;
}
inline UINT currentMods() {
    auto down = [](int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; };
    return (down(VK_LWIN) || down(VK_RWIN) ? MOD_WIN : 0) | (down(VK_CONTROL) ? MOD_CONTROL : 0) |
           (down(VK_MENU) ? MOD_ALT : 0) | (down(VK_SHIFT) ? MOD_SHIFT : 0);
}
inline LRESULT CALLBACK proc(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION) {
        auto key = (KBDLLHOOKSTRUCT*)l;
        // Only the dummy key sent below is ignored; other synthetic input (remote tools, macros) still counts.
        if (!((key->flags & LLKHF_INJECTED) && key->vkCode == 0xE8)) {
            auto& keys = held();
            auto at = std::find(keys.begin(), keys.end(), key->vkCode);
            if (w == WM_KEYUP || w == WM_SYSKEYUP) {
                if (at != keys.end()) {
                    keys.erase(at);
                    return 1;
                }
            } else if (w == WM_KEYDOWN || w == WM_SYSKEYDOWN) {
                if (at != keys.end()) return 1; // auto-repeat of a swallowed key
                // Most keys are no chord at all: look at the table by key code first, and ask for the modifier state (four system calls)
                // only for a key that some chord uses.
                bool used = false;
                {
                    Guard guard;
                    for (auto& e : table())
                        if (e.vk == key->vkCode) {
                            used = true;
                            break;
                        }
                }
                if (!used) return CallNextHookEx(nullptr, code, w, l);
                UINT mods = currentMods();
                Entry match{};
                bool found = false;
                {
                    Guard guard;
                    for (auto& e : table())
                        if (e.vk == key->vkCode && e.mods == mods && (e.block || IsWindow(e.window)) && (!e.when || e.when())) {
                            match = e;
                            found = true;
                            break;
                        }
                }
                if (found) {
                    keys.push_back(key->vkCode);
                    if (!match.block) PostMessageW(match.window, WM_HOTKEY, (WPARAM)match.id, MAKELPARAM(mods, key->vkCode));
                    INPUT dummy[2]{};
                    dummy[0].type = dummy[1].type = INPUT_KEYBOARD;
                    dummy[0].ki.wVk = dummy[1].ki.wVk = 0xE8; // unassigned virtual key
                    dummy[1].ki.dwFlags = KEYEVENTF_KEYUP;
                    SendInput(2, dummy, sizeof(INPUT));
                    return 1;
                }
            }
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}
// The low-level hook runs on its own thread with its own message loop: a stalled UI thread must never delay
// the keyboard of the whole session (Windows waits for the hook thread on every key press).
// The hook stays on while a fullscreen game is in front (owner, 4.11.2026): with it off, Win+Tab in a game opened
// Windows' Task View, and once Task View took the foreground the hook came back and caught the same Tab, so both
// opened. Only chords in the table are swallowed; every other key reaches the game untouched.
inline DWORD WINAPI threadMain(void*) {
    MSG message;
    PeekMessageW(&message, nullptr, WM_USER, WM_USER, PM_NOREMOVE); // creates the thread's queue
    handle() = SetWindowsHookExW(WH_KEYBOARD_LL, proc, GetModuleHandleW(nullptr), 0);
    alive() = handle() != nullptr;
    SetEvent(worker().ready);
    if (handle()) {
        while (GetMessageW(&message, nullptr, 0, 0) > 0) DispatchMessageW(&message);
        if (handle()) UnhookWindowsHookEx(handle());
    }
    return 0;
}
inline void stopThread() {
    auto& t = worker();
    if (!t.thread) return;
    PostThreadMessageW(t.id, WM_QUIT, 0, 0);
    WaitForSingleObject(t.thread, 3000);
    CloseHandle(t.thread);
    CloseHandle(t.ready);
    t = Thread{};
    handle() = nullptr;
    alive() = false;
    held().clear();
}
inline bool add(HWND window, int id, UINT mods, UINT vk, bool block = false, bool (*when)() = nullptr) {
    mods &= ~(UINT)MOD_NOREPEAT;
    {
        Guard guard;
        auto& entries = table();
        entries.erase(std::remove_if(entries.begin(), entries.end(), [&](auto& e) { return e.window == window && e.id == id; }),
                      entries.end());
        entries.push_back({mods, vk, window, id, block, when});
    }
    auto& t = worker();
    if (!t.thread) {
        t.ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (t.ready) t.thread = CreateThread(nullptr, 0, threadMain, nullptr, 0, &t.id);
        if (!t.thread) {
            if (t.ready) CloseHandle(t.ready);
            t = Thread{};
        } else
            WaitForSingleObject(t.ready, 3000);
        if (t.thread && !alive()) stopThread(); // hook refused: do not keep a dead thread
    }
    if (alive()) return true;
    // No hook: the entry must not linger and fire later when another chord creates a hook.
    Guard guard;
    auto& entries = table();
    entries.erase(std::remove_if(entries.begin(), entries.end(), [&](auto& e) { return e.window == window && e.id == id; }),
                  entries.end());
    return false;
}
inline void remove(HWND window, int id) {
    bool empty = false;
    {
        Guard guard;
        auto& entries = table();
        entries.erase(std::remove_if(entries.begin(), entries.end(),
                                     [&](auto& e) { return e.window == window && (id < 0 || e.id == id); }),
                      entries.end());
        empty = entries.empty();
    }
    if (empty) stopThread();
}
} // namespace winkeys
inline void unbind(HWND w, int id) {
    UnregisterHotKey(w, id);
    winkeys::remove(w, id);
}
inline void unbindAll(HWND w) {
    for (int i = 1; i < 256; ++i) UnregisterHotKey(w, i);
    winkeys::remove(w, -1);
}
// A [keys] chord as the user reads it, "Mod" spelled out as the modifier in force ("Win+S", "Ctrl+Alt+S"); empty when off.
inline std::wstring hotkeyText(const wchar_t* file, const wchar_t* key, const wchar_t* def, BOOL shell = FALSE) {
    auto text = ini(file, L"keys", key, def);
    auto mod = text.find(L"Mod");
    if (mod != std::wstring::npos) text.replace(mod, 3, modifierName(modifierFor(file, shell)));
    return text;
}
inline bool bind(HWND w, int id, const wchar_t* file, const wchar_t* key, const wchar_t* def, BOOL shell = FALSE) {
    auto s = ini(file, L"keys", key, def);
    UINT mods = 0, vk = 0;
    if (!parseHotkey(s, mods, vk, modifierFor(file, shell))) return false;
    bool win = (mods & MOD_WIN) != 0;
    // Win+L locks the workstation before any hook sees it, so it never goes through the hook path.
    bool lockChord = win && vk == 'L' && (mods & ~(UINT)MOD_NOREPEAT) == MOD_WIN;
    // Next to Explorer a Win chord belongs to Explorer: take it with the hook rather than RegisterHotKey.
    bool hooks = keyboardHookAllowed(file, shell); // only `modifier=win` (or the shell) installs the hook; never safe mode
    if (vk && win && !shell && !lockChord && hooks && winkeys::add(w, id, mods, vk)) return true;
    if (vk && RegisterHotKey(w, id, mods, vk)) return true;
    // Win chords that stay reserved by Windows or another app are taken with the hook too.
    if (vk && win && !lockChord && hooks && winkeys::add(w, id, mods, vk)) {
        Host logHost{w, file, FALSE};
        startupLog(logHost, (L"NotNow Shell: hotkey " + s + L" is caught with a keyboard hook").c_str());
        return true;
    }
    // Chords that cannot be had at all (Win+L): fall back to Ctrl+Alt.
    if ((shell || win) && parseHotkey(s, mods, vk, MOD_CONTROL | MOD_ALT) && RegisterHotKey(w, id, mods, vk)) {
        Host logHost{w, file, FALSE};
        startupLog(logHost, (L"NotNow Shell: hotkey " + s + L" uses Ctrl+Alt instead of Win").c_str());
        return true;
    }
    std::wstring message = L"NotNow Shell: cannot register hotkey " + s + L"\n";
    OutputDebugStringW(message.c_str());
    Host logHost{w, file, FALSE};
    startupLog(logHost, message.c_str());
    return false;
}
// Windows chords that would put a native window or an action of its own on top of the shell (show desktop, Windows' own
// virtual desktops, widgets, Copilot, Game Bar, snap layouts ...). `[keys] blocked=` lists the ones the keyboard hook
// swallows; an empty value gives all of them back to Windows.
inline const wchar_t* DefaultBlockedChords =
    L"Win+D;Win+M;Win+Home;Win+Ctrl+D;Win+Ctrl+Left;Win+Ctrl+Right;Win+Ctrl+F4;Win+W;Win+C;Win+G;Win+Z;Win+Q;Win+H;Win+U;Win+Period;Win+Comma";
constexpr int BlockedFirstId = 100, BlockedMaxCount = 32;
// The chords of the list that can be swallowed: a chord the user gave to something else in [keys] stays theirs.
inline std::vector<std::pair<UINT, UINT>> blockedChords(const wchar_t* file, BOOL shell = FALSE) {
    std::vector<std::pair<UINT, UINT>> own, result;
    wchar_t section[8192]{};
    GetPrivateProfileSectionW(L"keys", section, 8192, file);
    for (const wchar_t* line = section; *line; line += wcslen(line) + 1) {
        std::wstring entry = line;
        auto eq = entry.find(L'=');
        if (eq == std::wstring::npos || !_wcsicmp(entry.substr(0, eq).c_str(), L"blocked") ||
            !_wcsicmp(entry.substr(0, eq).c_str(), L"modifier"))
            continue;
        UINT mods = 0, vk = 0;
        if (parseHotkey(entry.substr(eq + 1), mods, vk, modifierFor(file, shell))) own.push_back({mods & ~(UINT)MOD_NOREPEAT, vk});
    }
    auto list = ini(file, L"keys", L"blocked", DefaultBlockedChords);
    for (size_t p = 0; p <= list.size() && (int)result.size() < BlockedMaxCount;) {
        auto end = list.find(L';', p);
        auto text = list.substr(p, end == std::wstring::npos ? end : end - p);
        p = end == std::wstring::npos ? list.size() + 1 : end + 1;
        UINT mods = 0, vk = 0;
        if (!parseHotkey(text, mods, vk, modifierFor(file, shell))) continue;
        std::pair<UINT, UINT> chord{mods & ~(UINT)MOD_NOREPEAT, vk};
        if (std::find(own.begin(), own.end(), chord) == own.end() && std::find(result.begin(), result.end(), chord) == result.end())
            result.push_back(chord);
    }
    return result;
}
// Needs the keyboard hook, which exists next to Explorer only (shell mode has no Windows shortcuts to take) and never in safe mode.
inline void bindBlocked(HWND w, const wchar_t* file, BOOL shell) {
    for (int i = 0; i < BlockedMaxCount; ++i) winkeys::remove(w, BlockedFirstId + i);
    if (shell || !keyboardHookAllowed(file, shell)) return; // Win+Ctrl+Alt / Ctrl+Alt: Windows keeps its own chords
    int id = BlockedFirstId;
    for (auto& chord : blockedChords(file, shell)) winkeys::add(w, id++, chord.first, chord.second, true);
}
inline void command(const Host& h, int c, LPARAM v = 0) {
    PostMessageW(h.window, EV_COMMAND, c, v);
}
// The exact inverse of CommandLineToArgvW for one argument (quotes and trailing backslashes survive a round trip).
inline std::wstring quoteArgument(const std::wstring& argument) {
    if (!argument.empty() && argument.find_first_of(L" \t\n\v\"") == std::wstring::npos) return argument;
    std::wstring result = L"\"";
    for (size_t i = 0;; ++i) {
        size_t slashes = 0;
        while (i < argument.size() && argument[i] == L'\\') {
            ++i;
            ++slashes;
        }
        if (i == argument.size()) {
            result.append(slashes * 2, L'\\');
            break;
        }
        if (argument[i] == L'"') result.append(slashes * 2 + 1, L'\\');
        else result.append(slashes, L'\\');
        result.push_back(argument[i]);
    }
    result.push_back(L'"');
    return result;
}
inline std::wstring resolveTarget(const std::wstring& target) {
    auto resolved = target;
    // The system programs the shell relies on (also in crash recovery) never come from the install folder.
    wchar_t systemFolder[MAX_PATH]{};
    bool systemTool = false;
    if (!_wcsicmp(target.c_str(), L"explorer.exe") && GetWindowsDirectoryW(systemFolder, MAX_PATH)) systemTool = true;
    else if (!_wcsicmp(target.c_str(), L"notepad.exe") && GetSystemDirectoryW(systemFolder, MAX_PATH)) systemTool = true;
    if (systemTool) resolved = std::wstring(systemFolder) + L"\\" + target;
    else if (target.find(L':') == std::wstring::npos && target.rfind(L"\\", 0) != 0) {
        wchar_t path[32768];
        GetModuleFileNameW(nullptr, path, 32768);
        std::wstring root = path;
        root.resize(root.find_last_of(L"\\/"));
        auto local = root + L"\\" + target;
        if (GetFileAttributesW(local.c_str()) != INVALID_FILE_ATTRIBUTES) resolved = local;
    }
    return resolved;
}
// Blocks until the shell has started the target (a dead network path can take over a minute): only for processes
// that exit right afterwards (crash recovery, one-shot helpers). Never call it from the shared UI thread.
// `verb`: "open", or "runas" for the elevation prompt (a "No" there fails with ERROR_CANCELLED).
inline bool launchNow(HWND owner, const std::wstring& target, const wchar_t* arguments = nullptr, DWORD* error = nullptr, const wchar_t* verb = L"open") {
    if (target.empty()) return false;
    // shell:AppsFolder\<package app id> is parsed by Explorer only: without it (logon shell) a toast click or a Store pin
    // failed (01.11.2026). The Store helper activates the id itself, as the launcher's store: entries always did.
    static const std::wstring appsFolder = L"shell:AppsFolder\\";
    if (!_wcsnicmp(target.c_str(), appsFolder.c_str(), appsFolder.size()) && target.find(L'!') != std::wstring::npos &&
        target.find(L'"') == std::wstring::npos && !arguments && !_wcsicmp(verb, L"open")) {
        auto helper = resolveTarget(L"NotNowApps.exe");
        if (helper != L"NotNowApps.exe") { // found beside this program
            auto activation = L"--activate \"" + target.substr(appsFolder.size()) + L"\" --language " + tr::code();
            return launchNow(owner, helper, activation.c_str(), error, L"open");
        }
    }
    auto resolved = resolveTarget(target);
    // Next to Explorer the program is started by Explorer, so it is Explorer's child and not ours (explorer_launch.hpp):
    // started from Steam, NotNow Shell must not make every program the user opens a part of its own process tree.
    {
        wchar_t self[32768]{}, windows[MAX_PATH]{};
        GetModuleFileNameW(nullptr, self, 32768);
        std::wstring own = self;
        own.resize(own.find_last_of(L"\\/") == std::wstring::npos ? 0 : own.find_last_of(L"\\/"));
        GetWindowsDirectoryW(windows, MAX_PATH);
        if (explorerlaunch::wanted(resolved, own, windows, verb) && explorerlaunch::desktopShell()) {
            // Explorer shows its own box for a target it cannot start and answers only when the box is closed; a path
            // that is not there is refused here, so the caller's own notice is shown as before.
            DWORD attributes = explorerlaunch::drivePath(resolved) ? GetFileAttributesW(resolved.c_str()) : 0;
            if (attributes == INVALID_FILE_ATTRIBUTES) {
                DWORD code = GetLastError();
                if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND || code == ERROR_INVALID_NAME) {
                    if (error) *error = code;
                    return false;
                }
            }
            // A file starts in its own folder, like after a double click; a name or an address in the user's folder,
            // like from the Run box (our own folder, which Steam may update or remove, is no place to start in).
            std::wstring directory;
            if (attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY)) directory = explorerlaunch::folderOf(resolved);
            if (directory.empty()) {
                wchar_t home[MAX_PATH]{};
                if (GetEnvironmentVariableW(L"USERPROFILE", home, MAX_PATH)) directory = home;
            }
            if (SUCCEEDED(explorerlaunch::start(resolved.c_str(), arguments, directory.empty() ? nullptr : directory.c_str(), verb))) return true;
        }
    }
    SHELLEXECUTEINFOW info{sizeof(info)};
    info.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
    info.hwnd = owner;
    info.lpVerb = verb;
    info.lpFile = resolved.c_str();
    info.lpParameters = arguments;
    info.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&info)) return true;
    if (error) *error = GetLastError();
    return false;
}
// A module with the Direct2D kit sets this to show the failure in its own card; without it a system box is shown.
inline bool (*launchFailureNotice)(const std::wstring& text) = nullptr;
// The same module shows "Launching <name>..." when a start is slow (launch_watch.hpp); called from the launch worker, so it only posts.
inline void (*launchProgressNotice)(const std::wstring& text) = nullptr;
inline std::wstring launchingText(const std::wstring& target) { return std::wstring(tr::pick(L"Launching ", L"Запускаю ")) + launchwatch::nameOf(target) + L"…"; }
struct LaunchJob {
    HWND owner;
    std::wstring target, arguments;
    bool hasArguments;
    HMODULE self;
    std::wstring verb = L"open";
    std::wstring key; // launchwatch::keyOf: the start counts as waiting until the worker is done
};
inline DWORD WINAPI launchWorker(void* value) {
    std::unique_ptr<LaunchJob> job((LaunchJob*)value);
    // ShellExecute needs an STA; it may block for as long as the target's path or handler takes.
    HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    DWORD error = 0;
    // Only the error code crosses to the controller (a pointer would be meaningless in another process: Files and
    // the mixer use run() too); the box is shown here, off the shared UI thread.
    auto report = [](DWORD code, const std::wstring& text) {
        DWORD controllerProcess = 0;
        auto controller = FindWindowW(L"NotNow.Controller", nullptr);
        if (controller && GetWindowThreadProcessId(controller, &controllerProcess) && controllerProcess == GetCurrentProcessId())
            PostMessageW(controller, EV_LAUNCH_FAILED, code ? code : ERROR_GEN_FAILURE, 0);
        if (!launchFailureNotice || !launchFailureNotice(text)) MessageBoxW(nullptr, text.c_str(), L"NotNow Shell", MB_OK | MB_ICONERROR | MB_TOPMOST);
    };
    // A slow start (a dead network drive): after about a second "Launching ...", after about 15 s an error instead of silence.
    {
        launchwatch::Watch watch(
            launchwatch::HintAfterMs, launchwatch::GiveUpMs,
            [&]() { if (launchProgressNotice) launchProgressNotice(launchingText(job->target)); },
            [&]() {
                auto text = std::wstring(launchwatch::networkTarget(job->target) ? tr::pick(L"Drive not available: ", L"Диск недоступен: ")
                                                                                 : tr::pick(L"Did not start in time: ", L"Не запустилось вовремя: ")) + job->target;
                report(WAIT_TIMEOUT, text);
            });
        bool ok = launchNow(job->owner && IsWindow(job->owner) ? job->owner : nullptr, job->target,
                            job->hasArguments ? job->arguments.c_str() : nullptr, &error, job->verb.c_str());
        bool alreadyReported = watch.gaveUp(); // the error of the wait was shown already
        launchwatch::inflight().end(job->key);
        if (!ok && error != ERROR_CANCELLED && !alreadyReported) // "No" at the elevation prompt is the user's answer, not a failure
            report(error, std::wstring(tr::pick(L"Could not launch: ", L"Не удалось запустить: ")) + job->target);
        watch.finish();
    }
    HMODULE self = job->self;
    job.reset();
    if (SUCCEEDED(com)) CoUninitialize();
    --launchwatch::workers();
    if (self) FreeLibraryAndExitThread(self, 0);
    return 0;
}
// Starts the target without blocking the caller: the work runs on a worker thread and a failure is reported to the
// controller with EV_LAUNCH_FAILED (never a modal box on the shared UI thread). The result only says it was queued.
inline bool run(HWND owner, const std::wstring& target, const wchar_t* arguments = nullptr, const wchar_t* verb = L"open") {
    if (target.empty()) return false;
    HMODULE self = nullptr; // keeps this module's code mapped if it is unloaded while the worker runs
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)&launchWorker, &self);
    auto key = launchwatch::keyOf(verb ? verb : L"open", target, arguments ? arguments : L"");
    if (!launchwatch::inflight().begin(key)) { // the same start still waits: no second one, only a reminder that it is on its way
        if (self) FreeLibrary(self);
        if (launchProgressNotice) launchProgressNotice(launchingText(target));
        return true;
    }
    auto job = new LaunchJob{owner, target, arguments ? arguments : L"", arguments != nullptr, self, verb ? verb : L"open", key};
    ++launchwatch::workers();
    auto thread = CreateThread(nullptr, 0, launchWorker, job, 0, nullptr);
    if (!thread) {
        --launchwatch::workers();
        launchwatch::inflight().end(key);
        delete job;
        if (self) FreeLibrary(self);
        return false;
    }
    CloseHandle(thread);
    return true;
}
inline const wchar_t* recoveryKeys[] = {L"NotNow.X", L"NotNow.Y", L"NotNow.W", L"NotNow.H", L"NotNow.Show"};
inline void remember(HWND w, const WINDOWPLACEMENT& p) {
    auto r = p.rcNormalPosition;
    int values[] = {r.left, r.top, r.right - r.left, r.bottom - r.top, (int)p.showCmd};
    for (int i = 0; i < 5; ++i) SetPropW(w, recoveryKeys[i], (HANDLE)(INT_PTR)(values[i] + 1));
    SetPropW(w, L"NotNow.Managed", (HANDLE)(UINT_PTR)GetCurrentProcessId());
}
inline void forget(HWND w) {
    for (auto key : recoveryKeys) RemovePropW(w, key);
    RemovePropW(w, L"NotNow.Managed");
    RemovePropW(w, L"NotNow.Generation");
    RemovePropW(w, L"NotNow.Floating");
    RemovePropW(w, L"NotNow.FullTile");
    RemovePropW(w, L"NotNow.Hidden");
    RemovePropW(w, L"NotNow.RibbonParked");
    RemovePropW(w, L"NotNow.ParkedCloak");
    RemovePropW(w, L"NotNow.Pinned");
    RemovePropW(w, L"NotNow.PinTop");
    RemovePropW(w, L"NotNow.MotionCloak");
    RemovePropW(w, L"NotNow.WorkspaceCloak");
    RemovePropW(w, L"NotNow.PlateClip");
    RemovePropW(w, L"NotNow.BorderStyled");
}
