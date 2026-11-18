// The drawer of hidden tray icons from the keyboard (R65): arrows, Enter = left click, Shift+F10 / menu key = right click,
// Esc closes and gives the focus back. Runs the production drawer code on a private desktop (the pointer is moved by Enter).
#include "../src/common.hpp"
#include "../src/tray.cpp"
#include "suite_lock.hpp"

static std::vector<std::pair<WPARAM, LPARAM>> received;
static LRESULT CALLBACK ownerProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (m == WM_APP + 77) {
        received.push_back({a, b});
        return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
int wmain() {
    SetProcessDPIAware();
    SuiteLock lock;
    auto original = GetThreadDesktop(GetCurrentThreadId());
    auto name = L"NotNow.TrayKeys." + std::to_wstring(GetCurrentProcessId());
    HDESK desk = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desk || !SetThreadDesktop(desk)) return 2;
    int checks = 0, failed = 0;
    auto check = [&](bool ok, const char* text) { ++checks; if (!ok) { ++failed; printf("FAIL %s\n", text); } };
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = ownerProc;
    wc.lpszClassName = L"NotNow.TrayKeysOwner";
    RegisterClassW(&wc);
    HWND owner = CreateWindowExW(0, wc.lpszClassName, L"owner", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, wc.hInstance, nullptr);
    wc.lpfnWndProc = drawerProc;
    wc.lpszClassName = L"NotNow.TrayDrawer";
    RegisterClassW(&wc);
    tray = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"tray", WS_POPUP, 0, 0, 40, 40, nullptr, nullptr, nullptr, nullptr);
    drawer = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, wc.lpszClassName, L"", WS_POPUP, 0, 0, 400, 200, nullptr,
                             nullptr, wc.hInstance, nullptr);
    host.config = L"";
    collapse = trayDirect = true; // the drawer holds every icon that is not pinned
    for (int i = 0; i < 8; ++i) {
        Icon icon{};
        icon.owner = owner;
        icon.id = i + 1;
        icon.callback = WM_APP + 77;
        icon.key = L"fixture#" + std::to_wstring(i + 1);
        icon.exe = L"fixture.exe";
        icons.push_back(icon);
    }
    check(drawerIcons().size() == 8, "eight icons wait in the drawer");
    auto press = [&](UINT key) { SendMessageW(drawer, WM_KEYDOWN, key, 0); };
    drawerOpen = drawerKeys = true;
    drawerSel = 0;
    press(VK_RIGHT);
    check(drawerSel == 1, "right moves to the next icon");
    press(VK_DOWN);
    check(drawerSel == 7, "down moves one row (six columns), clamped to the last icon");
    press(VK_DOWN);
    check(drawerSel == 7, "down on the last row stays");
    press(VK_RIGHT);
    check(drawerSel == 0, "right after the last icon wraps to the first");
    press(VK_LEFT);
    check(drawerSel == 7, "left before the first icon wraps to the last");
    press(VK_UP);
    check(drawerSel == 1, "up moves one row back");
    press(VK_UP);
    check(drawerSel == 1, "up on the first row stays");
    press(VK_END);
    check(drawerSel == 7, "End goes to the last icon");
    press(VK_HOME);
    check(drawerSel == 0, "Home goes to the first icon");
    received.clear();
    drawerSel = 2;
    press(VK_RETURN);
    MSG msg;
    while (PeekMessageW(&msg, owner, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
    check(received.size() == 2 && received[0].first == 3 && received[0].second == WM_LBUTTONDOWN && received[1].second == WM_LBUTTONUP,
          "Enter sends a left button down and up to the chosen icon");
    check(!drawerOpen, "Enter closes the drawer");
    drawerOpen = drawerKeys = true;
    drawerSel = 4;
    received.clear();
    press(VK_APPS);
    while (PeekMessageW(&msg, owner, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
    check(received.size() == 2 && received[0].first == 5 && received[0].second == WM_RBUTTONDOWN && received[1].second == WM_RBUTTONUP,
          "the menu key sends a right click to the chosen icon");
    drawerOpen = drawerKeys = true;
    drawerSel = 1;
    received.clear();
    SendMessageW(drawer, WM_SYSKEYDOWN, VK_F10, 0); // no Shift held in this process: nothing happens
    while (PeekMessageW(&msg, owner, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
    check(received.empty() && drawerOpen, "F10 without Shift does nothing");
    drawerOpen = drawerKeys = true;
    drawerSel = 1;
    press(VK_ESCAPE);
    check(!drawerOpen && !drawerKeys && drawerSel == -1, "Esc closes the drawer and drops the keyboard choice");
    // Mouse use is not touched: without the keyboard state a key does nothing.
    drawerOpen = true;
    drawerKeys = false;
    drawerSel = -1;
    received.clear();
    press(VK_RIGHT);
    press(VK_RETURN);
    while (PeekMessageW(&msg, owner, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
    check(drawerOpen && drawerSel == -1 && received.empty(), "keys are ignored when the drawer was opened with the mouse");
    // Nothing hidden: the keys do not crash and the empty drawer has no choice.
    icons.clear();
    drawerOpen = drawerKeys = true;
    drawerSel = 0;
    press(VK_RIGHT);
    press(VK_RETURN);
    check(drawerSel == 0, "an empty drawer ignores the arrows and Enter");
    drawerOpen = drawerKeys = false;
    DestroyWindow(drawer);
    DestroyWindow(tray);
    DestroyWindow(owner);
    SetThreadDesktop(original);
    CloseDesktop(desk);
    printf("%d/%d tray drawer keyboard checks passed\n", checks - failed, checks);
    return failed ? 1 : 0;
}
