// Manual QA: shows the "another layout program is running" notice (tiling notice, reason 16) without the shell.
// Usage: notice-preview.exe config.ini programIndex [click1|click2] [seconds]
//   programIndex = number in layoutconflict::programs() (0 = FancyZones ...). click1/click2 press that button of the card with
//   BM_CLICK (a message to our own window, no synthetic keys) and the commands that reach the host are printed.
#include "../src/common.hpp"
#include "../src/ui_tiling_feedback.hpp"
#include <cstdio>
static LRESULT CALLBACK hostProc(HWND window, UINT message, WPARAM first, LPARAM second) {
    if (message == EV_COMMAND) wprintf(L"host got command %d\n", (int)first), fflush(stdout);
    return DefWindowProcW(window, message, first, second);
}
int wmain(int argc, wchar_t** argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    std::wstring config = argc > 1 ? argv[1] : L"notnow.ini";
    int program = argc > 2 ? _wtoi(argv[2]) : 0;
    std::wstring click = argc > 3 ? argv[3] : L"";
    int seconds = argc > 4 ? _wtoi(argv[4]) : 6;
    WNDCLASSW wc{};
    wc.lpfnWndProc = hostProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"NoticePreviewHost";
    RegisterClassW(&wc);
    HWND hostWindow = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"host", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, wc.hInstance, nullptr);
    Host host{hostWindow, config.c_str(), FALSE};
    tr::setLanguage(ini(config.c_str(), L"ui", L"language", L"auto"));
    render::Device device;
    ui::TilingNotice notice;
    notice.show(device, host, ((WPARAM)(program + 1) << 8) | 16, nullptr);
    ULONGLONG started = GetTickCount64();
    bool clicked = false;
    while (GetTickCount64() - started < (ULONGLONG)seconds * 1000) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) return 0;
            if (notice.filter(&message)) continue;
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (!clicked && !click.empty() && GetTickCount64() - started > 1500) {
            clicked = true;
            if (auto card = FindWindowW(L"NotNow.TilingNotice", nullptr))
                if (auto button = GetDlgItem(card, click == L"click1" ? 1 : 2)) SendMessageW(button, BM_CLICK, 0, 0);
        }
        Sleep(10);
    }
    notice.destroy();
    return 0;
}
