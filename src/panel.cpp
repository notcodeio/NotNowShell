#include "common.hpp"
MODULE_ABI_EXPORT
struct Panel {
    HWND w;
    HMONITOR monitor;
    Theme theme;
    int dpi, height;
    bool appbar = false;
    std::vector<HWND> tasks;
    std::vector<RECT> taskRects;
};
static Host host;
static std::vector<Panel*> panels;
static int current = 0, spaces = 5;
static bool tiled = true;
static UINT appbarMsg;
static HWND desktop = nullptr;
static bool windowModule = true;
// Settings cached from the INI at Start and on EV_CONFIG, never in input or paint handlers.
static int panelHeight = 42;
static bool panelBottom = false, middleClose = false, wheelSwitch = true;
static Theme desktopTheme;
static int desktopDpi = 0;
// Width of AetherUI's own tray when it is embedded in this panel's band.
static int trayWidth(const Panel* p) {
    auto tray = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (!tray || !IsWindowVisible(tray)) return 0;
    DWORD pid = 0;
    GetWindowThreadProcessId(tray, &pid);
    if (pid != GetCurrentProcessId() || MonitorFromWindow(tray, MONITOR_DEFAULTTONEAREST) != p->monitor) return 0;
    RECT r;
    GetWindowRect(tray, &r);
    return r.right - r.left;
}
static void loadSettings() {
    spaces = number(host.config, L"windows", L"workspaces", 5, 1, 9);
    windowModule = GetPrivateProfileIntW(L"modules", L"windows", 1, host.config) != 0;
    panelHeight = number(host.config, L"appearance", L"panelHeight", 42, 28, 90);
    panelBottom = ini(host.config, L"appearance", L"panelPosition", L"top") == L"bottom";
    middleClose = GetPrivateProfileIntW(L"mouse", L"taskMiddleClose", 0, host.config) != 0;
    wheelSwitch = GetPrivateProfileIntW(L"mouse", L"workspaceWheel", 1, host.config) != 0;
    desktopTheme.free();
    desktopDpi = 0;
}
static void place(Panel* p) {
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(p->monitor, &mi);
    RECT r = mi.rcMonitor;
    p->height = MulDiv(panelHeight, p->dpi, 96);
    bool bottom = panelBottom;
    APPBARDATA a{sizeof(a)};
    a.hWnd = p->w;
    a.uEdge = bottom ? ABE_BOTTOM : ABE_TOP;
    a.rc = r;
    if (!host.shell && !p->appbar) {
        a.uCallbackMessage = appbarMsg;
        p->appbar = SHAppBarMessage(ABM_NEW, &a) != 0;
    }
    if (p->appbar) {
        SHAppBarMessage(ABM_QUERYPOS, &a);
        if (bottom)
            a.rc.top = a.rc.bottom - p->height;
        else
            a.rc.bottom = a.rc.top + p->height;
        SHAppBarMessage(ABM_SETPOS, &a);
        r = a.rc;
    } else if (bottom)
        r.top = r.bottom - p->height;
    else
        r.bottom = r.top + p->height;
    SetWindowPos(p->w, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE);
}
static BOOL CALLBACK collect(HWND w, LPARAM arg) {
    auto p = (Panel*)arg;
    if (appWindow(w) && MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST) == p->monitor) p->tasks.push_back(w);
    return TRUE;
}
static void refresh(Panel* p) {
    // Step aside for fullscreen games and video like the Windows taskbar does.
    bool covered = fullscreenForeground(p->monitor) != nullptr;
    if (covered == (IsWindowVisible(p->w) != 0)) {
        if (covered)
            ShowWindow(p->w, SW_HIDE);
        else {
            ShowWindow(p->w, SW_SHOWNOACTIVATE);
            SetWindowPos(p->w, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
    }
    p->tasks.clear();
    EnumWindows(collect, (LPARAM)p);
    InvalidateRect(p->w, nullptr, FALSE);
}
static void menu(HWND w) {
    auto m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, Launch, L"Launch application");
    AppendMenuW(m, MF_STRING, ToggleTile, tiled ? L"Pause tiling" : L"Enable tiling");
    AppendMenuW(m, MF_STRING, LayoutMaster, L"Layout: master / stack");
    AppendMenuW(m, MF_STRING, LayoutGrid, L"Layout: grid");
    AppendMenuW(m, MF_STRING, LayoutColumns, L"Layout: columns");
    AppendMenuW(m, MF_STRING, LayoutMonocle, L"Layout: monocle");
    AppendMenuW(m, MF_STRING, OpenFiles, L"File manager");
    AppendMenuW(m, MF_STRING, OpenSound, L"Sound");
    AppendMenuW(m, MF_STRING, OpenNetwork, L"Network");
    AppendMenuW(m, MF_STRING, OpenPower, L"Power settings");
    AppendMenuW(m, MF_STRING, ShowSettings, L"AetherUI settings");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, RestoreExplorer, L"Restore Explorer and exit");
    AppendMenuW(m, MF_STRING, Quit, L"Exit AetherUI");
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(w);
    auto c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, w, nullptr);
    DestroyMenu(m);
    if (c) command(host, c);
}
static void taskMenu(HWND w, HWND task) {
    auto m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, 1, L"Activate");
    AppendMenuW(m, MF_STRING, 2, L"Minimize");
    AppendMenuW(m, MF_STRING, 3, L"Close");
    for (int i = 0; i < spaces; ++i)
        AppendMenuW(m, MF_STRING, 100 + i, (L"Move to workspace " + std::to_wstring(i + 1)).c_str());
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(w);
    int c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, w, nullptr);
    DestroyMenu(m);
    if (c == 1) activate(task);
    if (c == 2) ShowWindowAsync(task, SW_MINIMIZE);
    if (c == 3) PostMessageW(task, WM_CLOSE, 0, 0);
    if (c >= 100) command(host, MoveWorkspace + c - 100, (LPARAM)task);
}
static LRESULT CALLBACK desktopProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == WM_PAINT) {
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
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    auto p = (Panel*)GetWindowLongPtrW(w, GWLP_USERDATA);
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
    int unit = MulDiv(38, p->dpi, 96), left = MulDiv(138, p->dpi, 96);
    switch (m) {
        case WM_CREATE:
            p->dpi = GetDpiForWindow(w);
            p->theme.init(host.config, p->dpi);
            SetTimer(w, 1, 1000 * (60 - (GetTickCount() / 1000) % 60), nullptr);
            return 0;
        case WM_TIMER:
            KillTimer(w, 1);
            {
                SYSTEMTIME now;
                GetLocalTime(&now);
                SetTimer(w, 1, (60 - now.wSecond) * 1000 - now.wMilliseconds, nullptr);
            }
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        case WM_DPICHANGED:
            p->dpi = HIWORD(a);
            p->theme.free();
            p->theme.init(host.config, p->dpi);
            place(p);
            return 0;
        case WM_DISPLAYCHANGE: place(p); return 0;
        case WM_WINDOWPOSCHANGED:
            if (p->appbar) {
                APPBARDATA d{sizeof(d)};
                d.hWnd = w;
                SHAppBarMessage(ABM_WINDOWPOSCHANGED, &d);
            }
            return 0;
        case WM_ACTIVATE:
            if (p->appbar) {
                APPBARDATA d{sizeof(d)};
                d.hWnd = w;
                d.lParam = a;
                SHAppBarMessage(ABM_ACTIVATE, &d);
            }
            return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            auto target = BeginPaint(w, &ps);
            RECT r;
            GetClientRect(w, &r);
            auto dc = CreateCompatibleDC(target);
            auto bmp = CreateCompatibleBitmap(target, std::max(1L, r.right), std::max(1L, r.bottom));
            auto old = SelectObject(dc, bmp);
            auto font = SelectObject(dc, p->theme.font);
            FillRect(dc, &r, p->theme.brush);
            RECT logo{16, 0, left - 5, r.bottom};
            label(dc, logo, L"◈  AETHERUI", p->theme.accent);
            for (int i = 0; i < spaces; ++i) {
                RECT cell{left + i * unit, 0, left + (i + 1) * unit, r.bottom};
                label(dc, cell, std::to_wstring(i + 1), i == current ? p->theme.accent : p->theme.muted,
                      DT_CENTER | DT_SINGLELINE | DT_VCENTER);
                if (i == current) {
                    RECT line{cell.left + 9, r.bottom - 3, cell.right - 9, r.bottom};
                    auto br = CreateSolidBrush(p->theme.accent);
                    FillRect(dc, &line, br);
                    DeleteObject(br);
                }
            }
            int tray = trayWidth(p);
            int x = left + spaces * unit + 16, end = r.right - MulDiv(240, p->dpi, 96) - tray;
            int available = std::max(0, end - x);
            int width = p->tasks.empty() ? 0 : std::min(MulDiv(220, p->dpi, 96), available / (int)p->tasks.size());
            p->taskRects.clear();
            for (auto task : p->tasks) {
                RECT cell{x, 0, x + width, r.bottom};
                p->taskRects.push_back(cell);
                RECT text = cell;
                text.left += 10;
                text.right -= 8;
                label(dc, text, title(task), GetForegroundWindow() == task ? p->theme.accent : p->theme.fg);
                x += width;
            }
            SYSTEMTIME now;
            GetLocalTime(&now);
            wchar_t time[64];
            swprintf(time, 64, L"%02d.%02d   %02d:%02d", now.wDay, now.wMonth, now.wHour, now.wMinute);
            RECT clock{r.right - MulDiv(160, p->dpi, 96), 0, r.right - 16, r.bottom};
            label(dc, clock, time, p->theme.fg, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            RECT mode{end, 0, clock.left - 6 - tray, r.bottom};
            label(dc, mode, windowModule ? (tiled ? L"TILE" : L"FLOAT") : L"", p->theme.muted,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            BitBlt(target, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY);
            SelectObject(dc, font);
            SelectObject(dc, old);
            DeleteObject(bmp);
            DeleteDC(dc);
            EndPaint(w, &ps);
            return 0;
        }
        case WM_LBUTTONUP:
        case WM_MBUTTONUP:
        case WM_RBUTTONUP: {
            POINT pt{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            for (size_t i = 0; i < p->taskRects.size(); ++i)
                if (PtInRect(&p->taskRects[i], pt)) {
                    if (m == WM_RBUTTONUP)
                        taskMenu(w, p->tasks[i]);
                    else if (m == WM_MBUTTONUP) {
                        if (middleClose)
                            PostMessageW(p->tasks[i], WM_CLOSE, 0, 0);
                    } else
                        activate(p->tasks[i]);
                    return 0;
                }
            if (m == WM_RBUTTONUP) {
                menu(w);
                return 0;
            }
            if (m != WM_LBUTTONUP) return 0;
            if (pt.x < left)
                command(host, Launch);
            else if (pt.x < left + spaces * unit)
                command(host, Workspace + (pt.x - left) / unit);
            return 0;
        }
        case WM_MOUSEWHEEL:
            if (wheelSwitch)
                command(host, Workspace + (current + spaces + (GET_WHEEL_DELTA_WPARAM(a) > 0 ? -1 : 1)) % spaces);
            return 0;
        case WM_DESTROY:
            KillTimer(w, 1);
            if (p->appbar) {
                APPBARDATA d{sizeof(d)};
                d.hWnd = w;
                SHAppBarMessage(ABM_REMOVE, &d);
                p->appbar = false;
            }
            return 0;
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
    auto w = CreateWindowExW(WS_EX_TOPMOST | (inspect ? WS_EX_APPWINDOW : WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE),
                             L"AetherUI.Panel", L"AetherUI Panel", WS_POPUP, mi.rcMonitor.left, mi.rcMonitor.top, 100,
                             42, nullptr, nullptr, GetModuleHandleW(nullptr), p);
    if (!w) {
        delete p;
        return TRUE;
    }
    startupLog(host, L"Panel created");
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
    appbarMsg = RegisterWindowMessageW(L"AetherUI.Appbar");
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"AetherUI.Panel";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    if (h->shell) {
        wc.lpfnWndProc = desktopProc;
        wc.lpszClassName = L"AetherUI.Desktop";
        wc.style = CS_DBLCLKS;
        RegisterClassW(&wc);
        desktop = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"AetherUI Desktop", WS_POPUP | WS_VISIBLE,
                                  GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                                  GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN), nullptr,
                                  nullptr, wc.hInstance, nullptr);
        SetWindowPos(desktop, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    EnumDisplayMonitors(nullptr, nullptr, createPanel, 0);
    return !panels.empty();
}
extern "C" __declspec(dllexport) void Event(UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == EV_CONFIG) {
        loadSettings();
        for (auto p : panels) {
            p->theme.free();
            p->theme.init(host.config, p->dpi);
            place(p);
            refresh(p);
        }
        if (desktop) InvalidateRect(desktop, nullptr, TRUE);
    }
    if (m == EV_DISPLAY) {
        for (auto it = panels.begin(); it != panels.end();) {
            MONITORINFO mi{sizeof(mi)};
            if (!GetMonitorInfoW((*it)->monitor, &mi)) {
                auto p = *it;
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
        tiled = b != 0;
    }
    if (m == EV_REFRESH || m == EV_STATUS)
        for (auto p : panels) refresh(p);
}
extern "C" __declspec(dllexport) void Stop() {
    Activity active(host);
    for (auto p : panels) {
        DestroyWindow(p->w);
        p->theme.free();
        delete p;
    }
    panels.clear();
    if (desktop) DestroyWindow(desktop);
    UnregisterClassW(L"AetherUI.Panel", GetModuleHandleW(nullptr));
    UnregisterClassW(L"AetherUI.Desktop", GetModuleHandleW(nullptr));
    desktopTheme.free();
    desktopDpi = 0;
}
