// Panel auto-hide on a private desktop with a real core (panel_autohide.hpp, owner decision 21.10.2026):
//  * always: the panel slides away, tiles use the whole monitor (no band);
//  * maximized: the panel stays while nothing is maximized; maximizing the tiled fixture makes it a normal window over
//    the whole monitor and the panel slides away; maximizing it again returns it to its tile and the panel comes back;
//  * off: the panel never hides.
// Revealing at the edge or with Win needs the real pointer and keyboard; that part is the pure state machine
// (tests/panel_autohide_tests.hpp) and the live check.
//   panel-autohide-tests.exe <Shellarchy.exe>
#include "suite_lock.hpp"
#include "../src/common.hpp"
#include <functional>
#include <iostream>
static int count = 0;
static void check(bool ok, const char* name) {
    ++count;
    std::cout << (ok ? "PASS " : "FAIL ") << name << std::endl;
    if (!ok) ExitProcess(1);
}
static void pump() {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
}
static bool until(const std::function<bool()>& condition, int ms = 15000) {
    for (ULONGLONG end = GetTickCount64() + ms; GetTickCount64() < end;) {
        pump();
        if (condition()) return true;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 20, QS_ALLINPUT);
    }
    pump();
    return condition();
}
static RECT frame(HWND w) {
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) GetWindowRect(w, &r);
    return r;
}
static bool panelShown(HWND panel) { return panel && IsWindowVisible(panel) && !GetPropW(panel, L"Shellarchy.Concealed"); }
static bool panelHidden(HWND panel) { return panel && !IsWindowVisible(panel) && GetPropW(panel, L"Shellarchy.Concealed"); }
// Brings the fixture to the front. A private desktop receives no input, so GetForegroundWindow() is null in the core
// and the EVENT_SYSTEM_FOREGROUND that a real desktop always sends was missing in about 1 of 6 runs: the core is told
// what its WinEvent hook would have reported (main.cpp posts the same EV_FOREGROUND).
static void front(HWND window) {
    SetForegroundWindow(window);
    if (auto controller = FindWindowW(L"Shellarchy.Controller", nullptr)) PostMessageW(controller, EV_FOREGROUND, 0, (LPARAM)window);
}
int wmain(int argc, wchar_t** argv) {
    SuiteLock suiteLock; // one system-touching test run at a time (suite_lock.hpp)
    if (argc < 2) return 2;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    std::wstring exe = argv[1];
    wchar_t temp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp);
    auto base = std::wstring(temp) + L"aui-autohide-" + std::to_wstring(GetCurrentProcessId());
    auto config = base + L".ini";
    // The work area and Explorer's taskbar are session-wide: the core writes them into files instead (workarea.hpp).
    SetEnvironmentVariableW(L"SHELLARCHY_FAKE_WORKAREA", (base + L".work.ini").c_str());
    SetEnvironmentVariableW(L"SHELLARCHY_FAKE_TASKBAR", (base + L".taskbar.ini").c_str());
    auto original = GetThreadDesktop(GetCurrentThreadId());
    auto name = L"Shellarchy.AutoHide.Test." + std::to_wstring(GetCurrentProcessId());
    auto desk = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    check(desk && SetThreadDesktop(desk), "private desktop");
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"AutoHideTestFixture";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    auto monitor = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(monitor, &mi);
    for (const wchar_t* mode : {L"always", L"maximized", L"off"}) {
        for (auto file : {config, base + L".work.ini", base + L".taskbar.ini"}) DeleteFileW(file.c_str());
        auto put = [&](const wchar_t* section, const wchar_t* key, const wchar_t* value) { WritePrivateProfileStringW(section, key, value, config.c_str()); };
        put(L"modules", L"windows", L"1");
        put(L"modules", L"panel", L"1");
        put(L"modules", L"launcher", L"0");
        put(L"modules", L"tray", L"0");
        put(L"keys", L"emergency", L"Ctrl+Alt+Shift+F10");
        put(L"recovery", L"explorerOnCrash", L"0");
        put(L"windows", L"tiling", L"1");
        put(L"windows", L"layout", L"master");
        put(L"windows", L"motion", L"off");
        put(L"windows", L"unfocusedGraceMs", L"0");
        put(L"windows", L"floatClasses", L"");
        put(L"appearance", L"panelPosition", L"top");
        put(L"appearance", L"panelAutoHide", mode);
        std::string tag = std::string("[") + (mode[0] == L'a' ? "always" : mode[0] == L'm' ? "maximized" : "off") + "] ";
        auto say = [&](const char* text) { return tag + text; };
        STARTUPINFOW si{sizeof(si)};
        si.lpDesktop = (LPWSTR)name.c_str();
        PROCESS_INFORMATION pi{};
        auto command = L"\"" + exe + L"\" --shell --config \"" + config + L"\"";
        auto folder = exe.substr(0, exe.find_last_of(L"\\/"));
        check(CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, folder.c_str(), &si, &pi) != 0,
              say("core starts").c_str());
        HWND panel = nullptr;
        check(until([&] { return (panel = FindWindowW(L"Shellarchy.Panel", nullptr)) != nullptr; }), say("panel appears").c_str());
        RECT band{};
        GetWindowRect(panel, &band);
        int bandHeight = band.bottom - band.top;
        auto fixture = CreateWindowExW(0, wc.lpszClassName, L"AutoHide fixture", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 200, 300, 900, 700,
                                       nullptr, nullptr, wc.hInstance, nullptr);
        front(fixture);
        check(until([&] { return GetPropW(fixture, L"Shellarchy.Managed") != nullptr; }), say("fixture is managed").c_str());
        RECT tile{};
        until([&] {
            tile = frame(fixture);
            return tile.right - tile.left > (mi.rcMonitor.right - mi.rcMonitor.left) / 2;
        }, 5000);
        Sleep(300);
        pump();
        tile = frame(fixture);
        if (mode[0] == L'a') {
            check(until([&] { return panelHidden(panel); }, 5000), say("panel slides away by itself").c_str());
            check(tile.top < mi.rcMonitor.top + bandHeight, say("tiles take the whole monitor (no panel band)").c_str());
        } else if (mode[0] == L'm') {
            Sleep(1500); // longer than the leave delay
            pump();
            check(panelShown(panel), say("nothing maximized: panel stays").c_str());
            check(tile.top >= mi.rcMonitor.top + bandHeight, say("tiles keep the panel band").c_str());
            ShowWindow(fixture, SW_MAXIMIZE);
            front(fixture);
            RECT full{};
            check(until([&] {
                      full = frame(fixture);
                      return !IsZoomed(fixture) && EqualRect(&full, &mi.rcMonitor) && GetPropW(fixture, L"Shellarchy.FullTile");
                  }, 5000),
                  say("maximize turns the tile into a normal window over the whole monitor").c_str());
            check(until([&] { return panelHidden(panel); }, 5000), say("full-monitor window in front: panel slides away").c_str());
            Sleep(1500); // the tiler must leave it there (no ping-pong between the tile and the monitor)
            pump();
            full = frame(fixture);
            check(!IsZoomed(fixture) && EqualRect(&full, &mi.rcMonitor) && panelHidden(panel), say("it stays over the whole monitor").c_str());
            ShowWindow(fixture, SW_MAXIMIZE); // the caption's maximize button or a double click on the title
            check(until([&] {
                      auto r = frame(fixture);
                      return !IsZoomed(fixture) && EqualRect(&r, &tile) && !GetPropW(fixture, L"Shellarchy.FullTile");
                  }, 5000),
                  say("a second maximize returns the window to its tile").c_str());
            check(until([&] { return panelShown(panel); }, 5000), say("back in its tile: panel comes back").c_str());
        } else {
            ShowWindow(fixture, SW_MAXIMIZE);
            front(fixture);
            Sleep(1500);
            pump();
            check(panelShown(panel), say("auto-hide off: panel stays even over a maximized window").c_str());
        }
        DestroyWindow(fixture);
        pump();
        auto controller = FindWindowW(L"Shellarchy.Controller", nullptr);
        if (controller) PostMessageW(controller, WM_CLOSE, 0, 0);
        if (WaitForSingleObject(pi.hProcess, 10000) != WAIT_OBJECT_0) TerminateProcess(pi.hProcess, 99);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        Sleep(500);
    }
    for (auto file : {config, base + L".work.ini", base + L".taskbar.ini"}) DeleteFileW(file.c_str());
    SetThreadDesktop(original);
    CloseDesktop(desk);
    std::cout << count << " panel auto-hide checks passed on isolated desktop" << std::endl;
    return 0;
}
