// Manual QA helper (not run automatically): opens one glass card on the real desktop for a few seconds so the effect
// can be looked at or captured. glass-probe.exe [dark|light] [seconds] [x y]
#include "../src/glass.hpp"
#include <cstdio>
static render::Device device;
static render::Surface surface;
static bool dark = true;
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (m == WM_PAINT || m == WM_ERASEBKGND) {
        ValidateRect(w, nullptr);
        if (!surface.ok() && !surface.attach(device, w)) return 0;
        auto dc = surface.begin();
        if (!dc) return 0;
        RECT r;
        GetClientRect(w, &r);
        auto card = D2D1::RectF(20, 20, (float)r.right - 20, (float)r.bottom - 20);
        COLORREF base = dark ? RGB(24, 27, 36) : RGB(240, 242, 248);
        glass::decorate(dc, card, glass::Radius, base, 1.f);
        render::text(dc, device.write, L"Liquid glass probe", RECT{44, 40, r.right - 44, 80}, L"Segoe UI", 18.f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                     render::color(dark ? RGB(240, 244, 255) : RGB(20, 24, 40)));
        render::text(dc, device.write, L"the blur behind follows the rounded corners", RECT{44, 80, r.right - 44, 110}, L"Segoe UI", 14.f,
                     DWRITE_FONT_WEIGHT_NORMAL, render::color(dark ? RGB(200, 206, 230) : RGB(60, 66, 90)));
        surface.end();
        return 0;
    }
    if (m == WM_DESTROY) PostQuitMessage(0);
    return DefWindowProcW(w, m, a, b);
}
int wmain(int argc, wchar_t** argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    dark = argc < 2 || wcscmp(argv[1], L"light");
    int seconds = argc > 2 ? _wtoi(argv[2]) : 6, x = argc > 4 ? _wtoi(argv[3]) : 300, y = argc > 4 ? _wtoi(argv[4]) : 300;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (!device.ready()) return 2;
    WNDCLASSW wc{};
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"Shellarchy.GlassProbe";
    RegisterClassW(&wc);
    auto w = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP, wc.lpszClassName, L"probe", WS_POPUP, x, y,
                             480, 220, nullptr, nullptr, wc.hInstance, nullptr);
    glass::Backdrop backdrop;
    backdrop.place(w, RECT{x + 20, y + 20, x + 460, y + 200}, dark);
    bool ok = backdrop.window != nullptr;
    printf("backdrop %d\n", ok);
    fflush(stdout);
    ShowWindow(w, SW_SHOWNA);
    InvalidateRect(w, nullptr, FALSE);
    SetTimer(w, 1, seconds * 1000, nullptr);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_TIMER) DestroyWindow(w);
        DispatchMessageW(&msg);
    }
    return 0;
}
