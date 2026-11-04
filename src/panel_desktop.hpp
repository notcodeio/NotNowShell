#pragma once
// Part of panel.cpp: Progman/WorkerW stand-in windows for Wallpaper Engine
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
