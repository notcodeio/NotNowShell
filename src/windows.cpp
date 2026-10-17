#include "common.hpp"
#include "layout.hpp"
#include "rules.hpp"
#include "game.hpp"
MODULE_ABI_EXPORT
struct Client {
    HWND w;
    DWORD pid;
    int space;
    bool floating, hidden;
    WINDOWPLACEMENT original;
    HMONITOR monitorOverride = nullptr;
    ULONGLONG hiddenAt = 0;
};
static Host host;
static HWND sink;
static std::vector<Client> clients;
static int current = 0, spaces = 5, gap = 10, ratio = 58;
static bool tiling = true, arranging = false;
static std::wstring floatClasses;
// Cached panel geometry; read from the INI only in configure().
static bool panelEnabled = true, panelBottom = false;
static int panelHeight = 42, panelMargin = 8;
static std::wstring includeProcesses, excludeProcesses;
// Game mode: windows of processes started by game launchers float by default.
static bool gameFloat = true;
static std::wstring gameLaunchers, gameHelpers;
static game::Table processes;
static bool processesFresh = false;
struct Rule {
    std::wstring process, cls;
    int floating, space, monitor;
};
static std::vector<Rule> rules;
static std::vector<HMONITOR> monitors;
static layout::Mode mode = layout::Mode::Master;
static HWND dragging = nullptr;
static RECT dragBefore{};
static void setRatio(int value) {
    ratio = std::clamp(value, 20, 80);
    auto text = std::to_wstring(ratio);
    if (!WritePrivateProfileStringW(L"windows", L"masterPercent", text.c_str(), host.config))
        startupLog(host, L"Failed to save masterPercent; current ratio remains active until reload.");
}
static BOOL CALLBACK listMonitor(HMONITOR m, HDC, LPRECT, LPARAM) {
    monitors.push_back(m);
    return TRUE;
}
static void loadRules() {
    wchar_t sections[32768];
    GetPrivateProfileSectionNamesW(sections, 32768, host.config);
    for (auto s = sections; *s; s += wcslen(s) + 1)
        if (!wcsncmp(s, L"rule:", 5))
            rules.push_back({ini(host.config, s, L"process", L"*"), ini(host.config, s, L"class", L"*"),
                             number(host.config, s, L"floating", -1, -1, 1),
                             number(host.config, s, L"workspace", 0, 0, spaces) - 1,
                             number(host.config, s, L"monitor", 0, 0, 32) - 1});
}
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
static bool inScope(const std::wstring& process) {
    return (includeProcesses.empty() || matchesProcessList(includeProcesses, process)) &&
           (excludeProcesses.empty() || !matchesProcessList(excludeProcesses, process));
}
static const Rule* ruleFor(HWND w, const std::wstring& process) {
    wchar_t cls[256];
    GetClassNameW(w, cls, 256);
    for (auto& rule : rules)
        if (wildcard(rule.process, process) && wildcard(rule.cls, cls)) return &rule;
    return nullptr;
}
static bool excluded(HWND w) {
    wchar_t cls[128];
    GetClassNameW(w, cls, 128);
    auto list = L";" + floatClasses + L";";
    return list.find(L";" + std::wstring(cls) + L";") != std::wstring::npos;
}
static bool valid(const Client& c) {
    DWORD pid = 0;
    GetWindowThreadProcessId(c.w, &pid);
    return IsWindow(c.w) && pid == c.pid;
}
static Client* find(HWND w) {
    for (auto& c : clients)
        if (c.w == w && valid(c)) return &c;
    return nullptr;
}
static BOOL CALLBACK discover(HWND w, LPARAM) {
    if (!appWindow(w) || find(w)) return TRUE;
    DWORD pid;
    GetWindowThreadProcessId(w, &pid);
    WINDOWPLACEMENT p{sizeof(p)};
    GetWindowPlacement(w, &p);
    std::wstring process;
    if (!rules.empty() || !includeProcesses.empty() || !excludeProcesses.empty()) process = processName(pid);
    if (!inScope(process)) return TRUE;
    auto style = GetWindowLongPtrW(w, GWL_STYLE);
    // A non-elevated shell cannot safely manage elevated windows.
    if (!SetPropW(w, L"AetherUI.Managed", (HANDLE)(UINT_PTR)GetCurrentProcessId())) return TRUE;
    remember(w, p);
    Client client{w, pid, current, excluded(w) || !(style & WS_THICKFRAME), false, p};
    if (gameFloat && !client.floating) {
        if (!processesFresh) {
            processes = game::snapshot();
            processesFresh = true;
        }
        if (game::launchedBy(pid, processes, gameLaunchers, gameHelpers, GetCurrentProcessId())) client.floating = true;
    }
    if (auto rule = ruleFor(w, process)) {
        if (rule->floating >= 0) client.floating = rule->floating != 0;
        if (rule->space >= 0) client.space = rule->space;
        if (rule->monitor >= 0 && rule->monitor < (int)monitors.size()) {
            client.monitorOverride = monitors[rule->monitor];
            MONITORINFO mi{sizeof(mi)};
            GetMonitorInfoW(client.monitorOverride, &mi);
            SetWindowPos(w, nullptr, mi.rcWork.left + gap, mi.rcWork.top + gap, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
        }
    }
    clients.push_back(client);
    return TRUE;
}
// Also re-hides windows that their application showed again while they belong
// to another workspace (notifications, "restore from tray").
// Diagnostics for screen flashes: timestamped window actions in the startup log.
static void trace(const wchar_t* what, HWND w) {
    wchar_t cls[64]{}, text[64]{};
    GetClassNameW(w, cls, 64);
    GetWindowTextW(w, text, 64);
    auto line = std::wstring(what) + L" " + cls + L" '" + text + L"' t=" + stamp();
    startupLog(host, line.c_str());
}
static void hide(Client& c) {
    if (!IsWindowVisible(c.w)) return;
    if (!c.hidden) {
        SetPropW(c.w, L"AetherUI.Hidden", (HANDLE)(UINT_PTR)GetCurrentProcessId());
        c.hiddenAt = GetTickCount64();
    }
    trace(L"win hide", c.w);
    ShowWindowAsync(c.w, SW_HIDE);
    c.hidden = true;
}
// A hidden window the user brought to the foreground (for example by clicking
// its notification) follows the user to the current workspace. The delay keeps
// a window whose asynchronous hide is still pending from being pulled back.
static bool reclaimed(Client& c) {
    if (!c.hidden || !IsWindowVisible(c.w) || GetForegroundWindow() != c.w) return false;
    if (GetTickCount64() - c.hiddenAt < 750) return false;
    RemovePropW(c.w, L"AetherUI.Hidden");
    c.hidden = false;
    c.space = current;
    return true;
}
static void show(Client& c) {
    if (c.hidden) {
        trace(L"win show", c.w);
        ShowWindowAsync(c.w, SW_SHOWNA);
        RemovePropW(c.w, L"AetherUI.Hidden");
        c.hidden = false;
    }
}
static HMONITOR monitorFor(Client& c) {
    MONITORINFO info{sizeof(info)};
    if (c.monitorOverride && !GetMonitorInfoW(c.monitorOverride, &info)) c.monitorOverride = nullptr;
    return c.monitorOverride ? c.monitorOverride : MonitorFromWindow(c.w, MONITOR_DEFAULTTONEAREST);
}
static BOOL CALLBACK tileMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM) {
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(monitor, &mi);
    if (dragging && MonitorFromWindow(dragging, MONITOR_DEFAULTTONEAREST) == monitor) return TRUE;
    // Leave the monitor alone while a fullscreen game or video is in front.
    if (fullscreenForeground(monitor)) return TRUE;
    std::vector<Client*> group;
    for (auto& c : clients)
        if (c.space == current && !c.floating && !c.hidden && !IsIconic(c.w) && c.w != dragging &&
            IsWindowVisible(c.w) && monitorFor(c) == monitor) {
            // Fullscreen windows retain their geometry and suspend tiling on their monitor.
            RECT r;
            GetWindowRect(c.w, &r);
            if (r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top && r.right >= mi.rcMonitor.right &&
                r.bottom >= mi.rcMonitor.bottom && !(GetWindowLongPtrW(c.w, GWL_STYLE) & WS_CAPTION))
                return TRUE;
            group.push_back(&c);
        }
    UINT dpi = group.empty() ? 96 : GetDpiForWindow(group.front()->w);
    auto r = mi.rcWork;
    if (host.shell) {
        r = mi.rcMonitor;
        if (panelEnabled) {
            auto height = MulDiv(panelHeight + 2 * panelMargin, dpi, 96);
            if (panelBottom)
                r.bottom -= height;
            else
                r.top += height;
        }
    }
    auto rects = layout::tile({r.left, r.top, r.right - r.left, r.bottom - r.top}, (int)group.size(),
                              MulDiv(gap, dpi, 96), ratio, mode);
    for (size_t i = 0; i < group.size(); ++i) {
        auto w = group[i]->w;
        auto a = rects[i];
        if (IsZoomed(w)) ShowWindowAsync(w, SW_RESTORE);
        RECT outer{}, visible{};
        GetWindowRect(w, &outer);
        visible = outer;
        DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &visible, sizeof(visible));
        int x = a.x - (visible.left - outer.left), y = a.y - (visible.top - outer.top);
        int width = a.w + (outer.right - outer.left) - (visible.right - visible.left),
            height = a.h + (outer.bottom - outer.top) - (visible.bottom - visible.top);
        if (outer.left == x && outer.top == y && outer.right - outer.left == width &&
            outer.bottom - outer.top == height)
            continue;
        {
            wchar_t detail[160];
            swprintf(detail, 160, L"win tile have=%ld,%ld,%ldx%ld want=%d,%d,%dx%d zoomed=%d", outer.left, outer.top, outer.right - outer.left,
                     outer.bottom - outer.top, x, y, width, height, (int)IsZoomed(w));
            trace(detail, w);
        }
        SetWindowPos(w, nullptr, x, y, width, height,
                     SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
    }
    return TRUE;
}
static void refresh() {
    if (arranging) return;
    arranging = true;
    if (dragging && !IsWindow(dragging)) dragging = nullptr;
    clients.erase(std::remove_if(clients.begin(), clients.end(), [](auto& c) { return !valid(c); }), clients.end());
    monitors.clear();
    EnumDisplayMonitors(nullptr, nullptr, listMonitor, 0);
    processesFresh = false;
    EnumWindows(discover, 0);
    processes.clear();
    for (auto& c : clients) {
        if (c.space == current)
            show(c);
        else if (!reclaimed(c))
            hide(c);
    }
    if (tiling) EnumDisplayMonitors(nullptr, nullptr, tileMonitor, 0);
    WPARAM occupied = 0;
    for (auto& c : clients)
        if (c.space >= 0 && c.space < 32) occupied |= (WPARAM)1 << c.space;
    PostMessageW(host.window, EV_STATUS, current, tiling);
    PostMessageW(host.window, EV_SPACES, occupied, 0);
    arranging = false;
}
static void switchSpace(int space) {
    if (space < 0 || space >= spaces) return;
    current = space;
    refresh();
    for (auto& c : clients)
        if (c.space == current && !IsIconic(c.w)) {
            activate(c.w);
            break;
        }
}
static void action(int c, HWND target = nullptr) {
    if (c >= Workspace && c < Workspace + spaces)
        switchSpace(c - Workspace);
    else if (c >= MoveWorkspace && c < MoveWorkspace + spaces) {
        if (auto cl = find(target ? target : GetForegroundWindow())) {
            cl->space = c - MoveWorkspace;
            refresh();
        }
    } else if (c == ToggleTile) {
        tiling = !tiling;
        refresh();
    } else if (c == NextLayout) {
        mode = (layout::Mode)(((int)mode + 1) % 4);
        refresh();
    } else if (c >= LayoutMaster && c <= LayoutMonocle) {
        mode = (layout::Mode)(c - LayoutMaster);
        refresh();
    } else if (c == GrowMaster || c == ShrinkMaster) {
        setRatio(ratio + (c == GrowMaster ? 5 : -5));
        refresh();
    } else if (c == ToggleFloat) {
        if (auto cl = find(target ? target : GetForegroundWindow())) {
            cl->floating = !cl->floating;
            refresh();
        }
    } else if (c == FocusNext || c == FocusPrevious) {
        std::vector<HWND> list;
        for (auto& cl : clients)
            if (cl.space == current && !cl.hidden) list.push_back(cl.w);
        if (list.empty()) return;
        auto it = std::find(list.begin(), list.end(), GetForegroundWindow());
        int i = it == list.end() ? 0 : (int)(it - list.begin());
        i = (i + (c == FocusNext ? 1 : (int)list.size() - 1)) % (int)list.size();
        activate(list[i]);
    }
}
static void dragEvent(DWORD event, HWND w) {
    if (event == EVENT_SYSTEM_MOVESIZEEND && dragging != w) return;
    if (event == EVENT_SYSTEM_MOVESIZEEND) dragging = nullptr;
    auto client = find(w);
    if (!client || client->floating || !tiling) return;
    if (event == EVENT_SYSTEM_MOVESIZESTART) {
        client->monitorOverride = nullptr;
        dragging = w;
        GetWindowRect(w, &dragBefore);
        return;
    }
    if (event != EVENT_SYSTEM_MOVESIZEEND) return;
    RECT after;
    GetWindowRect(w, &after);
    // Measure the visible frame, as tileMonitor() lays out visible frames;
    // the outer rect includes invisible DWM resize borders and made the ratio drift.
    RECT visibleAfter = after;
    DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &visibleAfter, sizeof(visibleAfter));
    dragging = nullptr;
    bool resized = after.right - after.left != dragBefore.right - dragBefore.left ||
                   after.bottom - after.top != dragBefore.bottom - dragBefore.top;
    auto mon = MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST);
    if (resized && mode == layout::Mode::Master) {
        HWND master = nullptr;
        for (auto& cl : clients)
            if (cl.space == current && !cl.floating && !cl.hidden && !IsIconic(cl.w) && IsWindowVisible(cl.w) &&
                monitorFor(cl) == mon) {
                master = cl.w;
                break;
            }
        if (master == w) {
            MONITORINFO mi{sizeof(mi)};
            GetMonitorInfoW(mon, &mi);
            int edge = MulDiv(gap, GetDpiForWindow(w), 96);
            auto area = host.shell ? mi.rcMonitor : mi.rcWork;
            int width = area.right - area.left - 3 * edge;
            if (width > 0) setRatio(((visibleAfter.right - visibleAfter.left) * 100 + width / 2) / width);
        }
    } else if (!resized) {
        POINT point;
        GetCursorPos(&point);
        HWND target = nullptr;
        for (auto& cl : clients)
            if (cl.w != w && cl.space == current && !cl.floating && !cl.hidden) {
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
    refresh();
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == WM_HOTKEY) {
        // The overlay lives in the panel module; the controller forwards the command to it.
        if ((int)a == Screenshot)
            command(host, Screenshot);
        else
            action((int)a);
        return 0;
    }
    if (m == WM_DISPLAYCHANGE || m == WM_SETTINGCHANGE) {
        PostMessageW(host.window, EV_REFRESH, 0, 0);
        return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
static void configure() {
    auto h = &host;
    includeProcesses = ini(h->config, L"windows", L"includeProcesses");
    excludeProcesses = ini(h->config, L"windows", L"excludeProcesses");
    if (!includeProcesses.empty() || !excludeProcesses.empty())
        clients.erase(std::remove_if(clients.begin(), clients.end(),
                                     [](auto& c) {
                                         if (inScope(processName(c.pid))) return false;
                                         if (valid(c)) {
                                             show(c);
                                             auto p = c.original;
                                             p.flags |= WPF_ASYNCWINDOWPLACEMENT;
                                             SetWindowPlacement(c.w, &p);
                                             forget(c.w);
                                         }
                                         return true;
                                     }),
                      clients.end());
    spaces = number(h->config, L"windows", L"workspaces", 5, 1, 9);
    gap = number(h->config, L"windows", L"gap", 10, 0, 100);
    ratio = number(h->config, L"windows", L"masterPercent", 58, 20, 80);
    tiling = GetPrivateProfileIntW(L"windows", L"tiling", 1, h->config) != 0;
    auto configured = ini(h->config, L"windows", L"layout", L"master");
    mode = configured == L"grid"      ? layout::Mode::Grid
           : configured == L"columns" ? layout::Mode::Columns
           : configured == L"monocle" ? layout::Mode::Monocle
                                      : layout::Mode::Master;
    rules.clear();
    loadRules();
    floatClasses = ini(h->config, L"windows", L"floatClasses", L"ConsoleWindowClass;TaskManagerWindow");
    gameFloat = GetPrivateProfileIntW(L"windows", L"gameFloat", 1, h->config) != 0;
    gameLaunchers = ini(h->config, L"windows", L"gameLaunchers", game::defaultLaunchers);
    gameHelpers = ini(h->config, L"windows", L"gameHelpers", game::defaultHelpers);
    panelEnabled = GetPrivateProfileIntW(L"modules", L"panel", 1, h->config) != 0;
    panelHeight = number(h->config, L"appearance", L"panelHeight", 42, 28, 90);
    panelMargin = number(h->config, L"appearance", L"panelMargin", 8, 0, 24);
    panelBottom = ini(h->config, L"appearance", L"panelPosition", L"top") == L"bottom";
    current = std::min(current, spaces - 1);
    for (auto& c : clients) c.space = std::min(c.space, spaces - 1);
}
// Windows keeps Win+Shift+S for itself (RegisterHotKey fails), so the shortcut is caught with a low-level hook
// while AetherUI is the shell. It starts the built-in region screenshot instead of the Snipping Tool.
static HHOOK screenshotHook = nullptr;
static LRESULT CALLBACK screenshotKey(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && (w == WM_KEYDOWN || w == WM_SYSKEYDOWN) && ((KBDLLHOOKSTRUCT*)l)->vkCode == 'S') {
        auto down = [](int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; };
        if ((down(VK_LWIN) || down(VK_RWIN)) && down(VK_SHIFT) && !down(VK_CONTROL) && !down(VK_MENU)) {
            command(host, Screenshot);
            return 1;
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}
static void syncScreenshotHook() {
    bool wanted = host.shell && ini(host.config, L"keys", L"screenshot", L"Mod+Shift+S") == L"Mod+Shift+S";
    if (wanted && !screenshotHook)
        screenshotHook = SetWindowsHookExW(WH_KEYBOARD_LL, screenshotKey, GetModuleHandleW(nullptr), 0);
    else if (!wanted && screenshotHook) {
        UnhookWindowsHookEx(screenshotHook);
        screenshotHook = nullptr;
    }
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
    if (host.shell) ok = bind(sink, Screenshot, h->config, L"screenshot", L"Mod+Shift+S", host.shell) && ok;
    for (int i = 0; i < spaces; ++i) {
        auto n = std::to_wstring(i + 1);
        ok = bind(sink, Workspace + i, h->config, (L"workspace" + n).c_str(), (L"Mod+" + n).c_str(), host.shell) && ok;
        ok = bind(sink, MoveWorkspace + i, h->config, (L"move" + n).c_str(), (L"Mod+Shift+" + n).c_str(), host.shell) &&
             ok;
    }
    if (!ok) OutputDebugStringW(L"AetherUI: some window shortcuts are unavailable; edit [keys] in aetherui.ini.\n");
}
extern "C" __declspec(dllexport) BOOL Start(const Host* h) {
    if (!compatibleHost()) return FALSE;
    host = *h;
    configure();
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"AetherUI.Windows";
    RegisterClassW(&wc);
    sink = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                           wc.hInstance, nullptr);
    if (!sink) return FALSE;
    bindKeys();
    syncScreenshotHook();
    return TRUE;
}
extern "C" __declspec(dllexport) void Event(UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == EV_REFRESH || m == EV_DISPLAY)
        refresh();
    else if (m == EV_COMMAND)
        action((int)a, (HWND)b);
    else if (m == EV_DRAG)
        dragEvent((DWORD)a, (HWND)b);
    else if (m == EV_CONFIG) {
        for (int i = 1; i < 256; ++i) UnregisterHotKey(sink, i);
        configure();
        bindKeys();
        syncScreenshotHook();
        refresh();
    }
}
extern "C" __declspec(dllexport) void Stop() {
    Activity active(host);
    if (screenshotHook) UnhookWindowsHookEx(screenshotHook);
    screenshotHook = nullptr;
    for (int i = 1; i < 256; ++i) UnregisterHotKey(sink, i);
    for (auto& c : clients)
        if (valid(c)) {
            show(c);
            auto p = c.original;
            p.flags |= WPF_ASYNCWINDOWPLACEMENT;
            SetWindowPlacement(c.w, &p);
            forget(c.w);
        }
    clients.clear();
    DestroyWindow(sink);
    UnregisterClassW(L"AetherUI.Windows", GetModuleHandleW(nullptr));
}
