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
#include <vector>
#include <algorithm>
#include <cwctype>
#include <cstdint>
#include <cstdio>

constexpr UINT EV_REFRESH = WM_APP + 10, EV_COMMAND = WM_APP + 11, EV_STATUS = WM_APP + 12, EV_DISPLAY = WM_APP + 13,
               EV_DRAG = WM_APP + 14, EV_HEALTH = WM_APP + 15, EV_CONFIG = WM_APP + 16, EV_RELOAD = WM_APP + 17,
               // wParam: bit i set when workspace i holds at least one managed window.
               EV_SPACES = WM_APP + 18;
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
    Screenshot = 15,
    LayoutMaster = 20,
    LayoutGrid = 21,
    LayoutColumns = 22,
    LayoutMonocle = 23,
    Workspace = 100,
    MoveWorkspace = 200,
    Quit = 300,
    RestoreExplorer = 301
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
inline void startupLog(const Host& host, const wchar_t* message) {
    auto path = std::wstring(host.config) + L".log";
    auto f = _wfopen(path.c_str(), L"a");
    if (f) {
        fwprintf(f, L"%lu %ls\n", GetCurrentProcessId(), message);
        fclose(f);
    }
}
using StartFn = BOOL (*)(const Host*);
using StopFn = void (*)();
using EventFn = void (*)(UINT, WPARAM, LPARAM);
using FilterFn = BOOL (*)(MSG*);
inline constexpr UINT ModuleAbi = 2;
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
    auto v = ini(f, L"appearance", key, def);
    wchar_t* end = nullptr;
    auto x = wcstoul(v.c_str(), &end, 16);
    if (v.size() != 6 || *end) x = wcstoul(def, nullptr, 16);
    return RGB((x >> 16) & 255, (x >> 8) & 255, x & 255);
}
struct Theme {
    COLORREF bg, fg, accent, muted;
    HFONT font = nullptr;
    HBRUSH brush = nullptr;
    void init(const wchar_t* f, int dpi = 96, int size = 14) {
        bg = color(f, L"background", L"181B24");
        fg = color(f, L"foreground", L"C6D0F5");
        accent = color(f, L"accent", L"8CAAEE");
        muted = color(f, L"muted", L"737994");
        auto face = ini(f, L"appearance", L"font", L"Segoe UI");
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
inline bool appWindow(HWND w) {
    if (!IsWindowVisible(w) || GetAncestor(w, GA_ROOT) != w || !GetWindowTextLengthW(w)) return false;
    DWORD pid;
    GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId()) return false;
    auto ex = GetWindowLongPtrW(w, GWL_EXSTYLE);
    if (ex & WS_EX_TOOLWINDOW || ex & WS_EX_NOACTIVATE) return false;
    if (GetWindow(w, GW_OWNER) && !(ex & WS_EX_APPWINDOW)) return false;
    DWORD cloaked = 0;
    DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    if (cloaked) return false;
    wchar_t cls[128];
    GetClassNameW(w, cls, 128);
    return wcscmp(cls, L"Progman") && wcscmp(cls, L"WorkerW") && wcscmp(cls, L"Shell_TrayWnd") &&
           wcscmp(cls, L"Shell_SecondaryTrayWnd");
}
// The foreground window when it covers `monitor` like a fullscreen game or
// video: borderless or exclusive, not maximized. Shell surfaces are ignored.
inline HWND fullscreenForeground(HMONITOR monitor) {
    auto w = GetForegroundWindow();
    if (!w || !IsWindowVisible(w) || IsIconic(w) || IsZoomed(w)) return nullptr;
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
    if (FAILED(DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) GetWindowRect(w, &r);
    return r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top && r.right >= mi.rcMonitor.right &&
                   r.bottom >= mi.rcMonitor.bottom
               ? w
               : nullptr;
}
inline void activate(HWND w) {
    if (IsIconic(w)) ShowWindowAsync(w, SW_RESTORE);
    SetForegroundWindow(w);
}
// "Mod" is the main shell modifier: Win when AetherUI replaces Explorer
// (shell or hot-swap mode, where Explorer no longer owns Win shortcuts) and
// Ctrl+Alt in preview next to Explorer.
inline UINT shellModifier(BOOL shell) {
    return shell ? MOD_WIN : (MOD_CONTROL | MOD_ALT);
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
inline bool bind(HWND w, int id, const wchar_t* file, const wchar_t* key, const wchar_t* def, BOOL shell = FALSE) {
    auto s = ini(file, L"keys", key, def);
    UINT mods = 0, vk = 0;
    if (!parseHotkey(s, mods, vk, shellModifier(shell))) return false;
    if (vk && RegisterHotKey(w, id, mods, vk)) return true;
    // Some Win chords stay reserved by Windows (Win+L) or another app; fall back to Ctrl+Alt.
    if (shell && parseHotkey(s, mods, vk, MOD_CONTROL | MOD_ALT) && RegisterHotKey(w, id, mods, vk)) {
        Host logHost{w, file, FALSE};
        startupLog(logHost, (L"AetherUI: hotkey " + s + L" uses Ctrl+Alt instead of Win").c_str());
        return true;
    }
    std::wstring message = L"AetherUI: cannot register hotkey " + s + L"\n";
    OutputDebugStringW(message.c_str());
    Host logHost{w, file, FALSE};
    startupLog(logHost, message.c_str());
    return false;
}
inline void command(const Host& h, int c, LPARAM v = 0) {
    PostMessageW(h.window, EV_COMMAND, c, v);
}
inline bool run(HWND owner, const std::wstring& target, const wchar_t* arguments = nullptr) {
    if (target.empty()) return false;
    auto resolved = target;
    if (target.find(L':') == std::wstring::npos && target.rfind(L"\\", 0) != 0) {
        wchar_t path[32768];
        GetModuleFileNameW(nullptr, path, 32768);
        std::wstring root = path;
        root.resize(root.find_last_of(L"\\/"));
        auto local = root + L"\\" + target;
        if (GetFileAttributesW(local.c_str()) != INVALID_FILE_ATTRIBUTES) resolved = local;
    }
    if ((INT_PTR)ShellExecuteW(owner, L"open", resolved.c_str(), arguments, nullptr, SW_SHOWNORMAL) <= 32) {
        MessageBoxW(owner, (L"Could not launch: " + target).c_str(), L"AetherUI", MB_OK | MB_ICONERROR);
        return false;
    }
    return true;
}
inline const wchar_t* recoveryKeys[] = {L"AetherUI.X", L"AetherUI.Y", L"AetherUI.W", L"AetherUI.H", L"AetherUI.Show"};
inline void remember(HWND w, const WINDOWPLACEMENT& p) {
    auto r = p.rcNormalPosition;
    int values[] = {r.left, r.top, r.right - r.left, r.bottom - r.top, (int)p.showCmd};
    for (int i = 0; i < 5; ++i) SetPropW(w, recoveryKeys[i], (HANDLE)(INT_PTR)(values[i] + 1));
    SetPropW(w, L"AetherUI.Managed", (HANDLE)(UINT_PTR)GetCurrentProcessId());
}
inline void forget(HWND w) {
    for (auto key : recoveryKeys) RemovePropW(w, key);
    RemovePropW(w, L"AetherUI.Managed");
    RemovePropW(w, L"AetherUI.Hidden");
}
