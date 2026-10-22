#include "../src/common.hpp"
static int alive = 0;
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (m == WM_CREATE) {
        ++alive;
        return 0;
    }
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        auto dc = BeginPaint(w, &ps);
        RECT r;
        GetClientRect(w, &r);
        auto brush = CreateSolidBrush(RGB(30, 35, 50));
        FillRect(dc, &r, brush);
        DeleteObject(brush);
        label(dc, r, title(w), RGB(198, 208, 245), DT_CENTER | DT_SINGLELINE | DT_VCENTER);
        EndPaint(w, &ps);
        return 0;
    }
    if (m == WM_DESTROY) {
        if (--alive == 0) PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"Shellarchy.LiveFixture";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    for (int i = 0; i < 3; ++i) {
        auto w = CreateWindowExW(0, wc.lpszClassName, (L"Shellarchy QA " + std::to_wstring(i + 1)).c_str(),
                                 WS_OVERLAPPEDWINDOW, 100 + i * 80, 100 + i * 80, 500, 350, nullptr, nullptr, instance,
                                 nullptr);
        if (w) ShowWindow(w, SW_SHOWNORMAL);
    }
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
