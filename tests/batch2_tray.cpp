// Exercises the production tray lookup on a private desktop. The second monitor
// is a deterministic monitor identity, not a claim of physical hardware coverage.
#include "../src/common.hpp"
static HMONITOR fixtureMonitor(HWND w, DWORD flags) {
    if (GetPropW(w, L"Batch2.SecondMonitor")) return (HMONITOR)(ULONG_PTR)0x12345;
    return MonitorFromWindow(w, flags);
}
#define MonitorFromWindow fixtureMonitor
#include "../src/tray.cpp"
#undef MonitorFromWindow
#include "suite_lock.hpp"

static LRESULT CALLBACK fixtureProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (m == WM_CLOSE) { DestroyWindow(w); PostQuitMessage(0); return 0; }
    return DefWindowProcW(w, m, a, b);
}
static HWND makePanel(bool secondary = false) {
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = fixtureProc;
    wc.lpszClassName = L"NotNow.Panel";
    RegisterClassW(&wc);
    HWND w = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, wc.lpszClassName, L"Batch2", WS_POPUP,
                             100, 100, 800, 60, nullptr, nullptr, wc.hInstance, nullptr);
    if (secondary) SetPropW(w, L"Batch2.SecondMonitor", (HANDLE)1);
    return w;
}
int wmain(int argc, wchar_t**) {
    SetProcessDPIAware();
    if (argc > 1) {
        HWND w = makePanel();
        SetPropW(w, L"NotNow.TrayAt", (HANDLE)(ULONG_PTR)((6000ull << 32) | 6000));
        SetPropW(w, L"NotNow.PanelEditing", (HANDLE)1);
        SetWindowPos(w, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);
        return 0;
    }
    SuiteLock lock;
    auto original = GetThreadDesktop(GetCurrentThreadId());
    auto name = L"NotNow.Batch2.Tray." + std::to_wstring(GetCurrentProcessId());
    HDESK desk = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desk || !SetThreadDesktop(desk)) return 2;
    HWND own = makePanel();
    ShowWindow(own, SW_SHOWNOACTIVATE);
    SetPropW(own, L"NotNow.TrayAt", (HANDLE)(ULONG_PTR)((120ull << 32) | 220));
    HWND secondary = makePanel(true);
    SetPropW(secondary, L"NotNow.TrayAt", (HANDLE)(ULONG_PTR)((5000ull << 32) | 5000));
    SetPropW(secondary, L"NotNow.Concealed", (HANDLE)1);
    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    auto command = L"\"" + std::wstring(exe) + L"\" --foreign";
    STARTUPINFOW si{sizeof(si)};
    si.lpDesktop = name.data();
    PROCESS_INFORMATION child{};
    if (!CreateProcessW(exe, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &child)) return 2;
    HWND foreign = nullptr;
    for (auto end = GetTickCount64() + 3000; !foreign && GetTickCount64() < end; Sleep(10)) {
        for (HWND w = FindWindowW(L"NotNow.Panel", nullptr); w;
             w = FindWindowExW(nullptr, w, L"NotNow.Panel", nullptr)) {
            DWORD pid = 0;
            GetWindowThreadProcessId(w, &pid);
            if (pid == child.dwProcessId) foreign = w;
        }
    }
    int checks = 0, failed = 0;
    auto check = [&](bool ok, const char* text) { ++checks; if (!ok) { ++failed; printf("FAIL %s\n", text); } };
    check(foreign != nullptr, "foreign process fixture ready");
    tray = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"Batch2 tray", WS_POPUP, 0, 0, 40, 40, nullptr, nullptr, nullptr, nullptr);
    host.config = L"";
    Icon entry{};
    entry.owner = own;
    icons.push_back(entry);
    position();
    RECT r{};
    GetWindowRect(tray, &r);
    check(r.left == 220 && r.top == 120, "tray slot belongs to own process on primary monitor");
    check(IsWindowVisible(tray), "hidden foreign or secondary panel does not hide own tray");
    SetPropW(own, L"NotNow.PanelEditing", (HANDLE)1);
    position();
    check(!IsWindowVisible(tray), "editing own primary panel hides tray");
    RemovePropW(own, L"NotNow.PanelEditing");
    SetPropW(own, L"NotNow.Concealed", (HANDLE)1);
    position();
    check(!IsWindowVisible(tray), "concealed own primary panel hides tray");
    RemovePropW(own, L"NotNow.Concealed");
    position();
    check(IsWindowVisible(tray), "own tray returns after panel reveal");
    // The bar slides in or out (auto-hide): the tray is not hidden meanwhile, it moves by the bar's offset.
    SetPropW(own, L"NotNow.Concealed", (HANDLE)1);
    SetPropW(own, L"NotNow.Sliding", (HANDLE)1);
    SetPropW(own, L"NotNow.SlideBy", (HANDLE)((ULONG_PTR)40 << 32)); // 40 px down
    position(true);
    GetWindowRect(tray, &r);
    check(IsWindowVisible(tray) && r.left == 220 && r.top == 160, "a sliding own panel keeps the tray visible and moves it with the bar");
    RemovePropW(own, L"NotNow.Sliding");
    position();
    check(!IsWindowVisible(tray), "the slide is over and the bar is hidden: the tray is hidden with it");
    RemovePropW(own, L"NotNow.Concealed");
    RemovePropW(own, L"NotNow.SlideBy");
    position();
    GetWindowRect(tray, &r);
    check(IsWindowVisible(tray) && r.left == 220 && r.top == 120, "the bar is back in place: the tray too");
    if (foreign) PostMessageW(foreign, WM_CLOSE, 0, 0);
    check(WaitForSingleObject(child.hProcess, 3000) == WAIT_OBJECT_0, "foreign fixture exits normally");
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    DestroyWindow(tray);
    tray = nullptr;
    DestroyWindow(secondary);
    DestroyWindow(own);
    SetThreadDesktop(original);
    CloseDesktop(desk);
    printf("%d/%d batch2 tray checks passed\n", checks - failed, checks);
    return failed ? 1 : 0;
}
