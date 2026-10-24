// Compile with libc++ extensive hardening to turn the old stale-task access
// into a deterministic assertion. No shell is started and no work area is set.
#include "../src/panel.cpp"
#include <cstdio>

static LRESULT CALLBACK fixtureProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (GetWindowLongPtrW(w, GWLP_USERDATA) &&
        (m == WM_PAINT || m == WM_TIMER || m == WM_LBUTTONDOWN || m == WM_CAPTURECHANGED || m == WM_CANCELMODE))
        return proc(w, m, a, b);
    return DefWindowProcW(w, m, a, b);
}
static int liveCheck() {
    // A small production-rendered panel fixture, never Start(): no hotkeys,
    // Explorer takeover, appbar, wallpaper service, or real work-area writes.
    wchar_t temp[MAX_PATH]{}, config[MAX_PATH]{};
    if (!GetTempPathW(MAX_PATH, temp) || !GetTempFileNameW(temp, L"SPL", 0, config)) return 2;
    host.config = config;
    if (!writeConfigValue(config, L"appearance", L"panelHeight", L"42")) return 2;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = fixtureProc;
    wc.lpszClassName = L"Shellarchy.CodexLivePanel";
    if (!RegisterClassW(&wc)) return 2;
    bool direct = device.ready();
    HWND w = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | (direct ? WS_EX_NOREDIRECTIONBITMAP : 0),
                             wc.lpszClassName, L"Shellarchy review fixture", WS_POPUP, 450, 350, 1500, 87,
                             nullptr, nullptr, wc.hInstance, nullptr);
    if (!w) return 2;
    Panel p{};
    p.w = w;
    p.dpi = GetDpiForWindow(w);
    p.monitor = MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST);
    p.direct = direct;
    p.theme.init(config, p.dpi);
    p.tasks.push_back(w);
    SetWindowLongPtrW(w, GWLP_USERDATA, (LONG_PTR)&p);
    ShowWindow(w, SW_SHOWNOACTIVATE);
    UpdateWindow(w);
    auto rect = p.taskRects.front();
    SendMessageW(w, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM((rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2));
    bool pressed = p.press.held;
    ULONGLONG start = GetTickCount64();
    bool cancelled = false;
    while (GetTickCount64() - start < 6500) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        auto elapsed = GetTickCount64() - start;
        if (elapsed >= 500 && !cancelled) SetPropW(w, L"Shellarchy.CodexLiveStage", (HANDLE)1);
        if (elapsed >= 3200 && !cancelled) {
            SendMessageW(w, WM_CANCELMODE, 0, 0);
            cancelled = true;
        }
        if (elapsed >= 3700) SetPropW(w, L"Shellarchy.CodexLiveStage", (HANDLE)2);
        Sleep(10);
    }
    bool released = !p.press.held && !p.dragWindow && !p.press.active();
    RemovePropW(w, L"Shellarchy.CodexLiveStage");
    if (GetCapture() == w) ReleaseCapture();
    KillTimer(w, 6);
    p.surface.detach();
    p.backdrop.destroy();
    p.theme.free();
    SetWindowLongPtrW(w, GWLP_USERDATA, 0);
    SendMessageW(w, WM_CLOSE, 0, 0);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    device.reset();
    CoUninitialize();
    DeleteFileW(config);
    printf("live panel: direct=%d pressed=%d released=%d closed=%d\n", direct, pressed, released, !IsWindow(w));
    return direct && pressed && released && !IsWindow(w) ? 0 : 1;
}
int main(int argc, char** argv) {
    SetProcessDPIAware();
    host.shell = TRUE;
    host.config = L"";
    appbarMsg = RegisterWindowMessageW(L"Shellarchy.CodexRegression.Appbar");
    if (argc > 1 && !strcmp(argv[1], "live")) return liveCheck();
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = DefWindowProcW;
    wc.lpszClassName = L"Shellarchy.CodexRegression";
    if (!RegisterClassW(&wc)) return 2;
    HWND w = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP, 0, 0, 800, 60, nullptr, nullptr, wc.hInstance, nullptr);
    if (!w) return 2;
    Panel p{};
    p.w = w;
    p.dpi = 96;
    p.layout.bar = {0, 0, 800, 60};
    SetWindowLongPtrW(w, GWLP_USERDATA, (LONG_PTR)&p);
    int checks = 0, failed = 0;
    auto check = [&](bool ok, const char* message) {
        ++checks;
        if (!ok) { ++failed; printf("FAIL: %s\n", message); }
    };
    if (argc > 1 && !strcmp(argv[1], "stale")) {
        p.taskRects.push_back({300, 10, 340, 50});
        proc(w, WM_LBUTTONUP, 0, MAKELPARAM(320, 30));
        check(p.tasks.empty(), "mouse-up ignores a stale task rectangle before paint");
    } else {
        p.press.down(PressTask);
        p.dragWindow = w;
        p.dragging = true;
        p.dragBlock = 0;
        p.donePressed = true;
        proc(w, WM_CAPTURECHANGED, 0, 0);
        check(!p.press.held, "capture loss releases the pressed task");
        check(!p.dragWindow && !p.dragging && p.dragBlock < 0 && !p.donePressed, "capture loss clears all drag state");
        p.press.down(PressTask);
        p.dragWindow = w;
        proc(w, WM_CANCELMODE, 0, 0);
        check(!p.press.held && !p.dragWindow, "cancel mode releases pending input without a click");
    }
    KillTimer(w, 6);
    SetWindowLongPtrW(w, GWLP_USERDATA, 0);
    DestroyWindow(w);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    printf("%d/%d panel regression checks passed\n", checks - failed, checks);
    return failed ? 1 : 0;
}
