// Panel auto-hide on a private desktop with a real core (panel_autohide.hpp, owner decision 21.10.2026):
//  * always: the panel slides away, tiles use the whole monitor (no band);
//  * maximized: the panel stays while nothing is maximized; native maximize keeps WS_MAXIMIZE while the panel slides
//    away; native restore returns to the tile, without a fake FullTile state or a change to the work area;
//  * off: the panel never hides.
// Revealing at the edge or with Win needs the real pointer and keyboard; that part is the pure state machine
// (tests/panel_autohide_tests.hpp) and the live check.
//   panel-autohide-tests.exe <NotNow.exe>
#include "suite_lock.hpp"
#include "../src/common.hpp"
#include "panel_workarea_tests.hpp"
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
static bool panelShown(HWND panel) { return panel && IsWindowVisible(panel) && !GetPropW(panel, L"NotNow.Concealed"); }
static bool panelHidden(HWND panel) { return panel && !IsWindowVisible(panel) && GetPropW(panel, L"NotNow.Concealed"); }
static RECT inputBounds(HWND window) {
    RECT bounds{};auto region=CreateRectRgn(0,0,0,0);
    if(GetWindowRgn(window,region)!=ERROR)GetRgnBox(region,&bounds);
    DeleteObject(region);return bounds;
}
// Brings the fixture to the front. A private desktop receives no input, so GetForegroundWindow() is null in the core
// and the EVENT_SYSTEM_FOREGROUND that a real desktop always sends was missing in about 1 of 6 runs: the core is told
// what its WinEvent hook would have reported (main.cpp posts the same EV_FOREGROUND).
static void front(HWND window) {
    SetForegroundWindow(window);
    if (auto controller = FindWindowW(L"NotNow.Controller", nullptr)) PostMessageW(controller, EV_FOREGROUND, 0, (LPARAM)window);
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
    SetEnvironmentVariableW(L"NOTNOW_FAKE_WORKAREA", (base + L".work.ini").c_str());
    SetEnvironmentVariableW(L"NOTNOW_FAKE_TASKBAR", (base + L".taskbar.ini").c_str());
    SetEnvironmentVariableW(L"NOTNOW_FAKE_SNAP", (base + L".snap.ini").c_str());
    SetEnvironmentVariableW(L"NOTNOW_FAKE_FOREGROUND", L"AutoHideTestFixture");
    wchar_t self[32768]{}; GetModuleFileNameW(nullptr,self,32768);
    const wchar_t* image=wcsrchr(self,L'\\'); image=image?image+1:self;
    auto original = GetThreadDesktop(GetCurrentThreadId());
    auto name = L"NotNow.AutoHide.Test." + std::to_wstring(GetCurrentProcessId());
    auto desk = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    check(desk && SetThreadDesktop(desk), "private desktop");
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"AutoHideTestFixture";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    wc.lpszClassName=L"ForegroundStaging";
    RegisterClassW(&wc);
    wc.lpszClassName=L"AutoHideTestGame";
    RegisterClassW(&wc);
    wc.lpszClassName=L"AutoHideTestFixture";
    auto monitor = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(monitor, &mi);
    for (const wchar_t* mode : {L"always", L"maximized", L"off"}) {
        for (auto file : {config, base + L".work.ini", base + L".taskbar.ini",base+L".snap.ini"}) DeleteFileW(file.c_str());
        auto put = [&](const wchar_t* section, const wchar_t* key, const wchar_t* value) { WritePrivateProfileStringW(section, key, value, config.c_str()); };
        put(L"modules", L"windows", L"1");
        put(L"modules", L"panel", L"1");
        put(L"modules", L"launcher", L"0");
        put(L"modules", L"tray", L"0");
        put(L"wallpapers",L"livePause",L"off");
        put(L"keys", L"emergency", L"Ctrl+Alt+Shift+F10");
        put(L"recovery", L"explorerOnCrash", L"0");
        put(L"windows", L"tiling", L"1");
        put(L"windows", L"layout", L"master");
        put(L"windows", L"motion", L"off");
        put(L"windows", L"unfocusedGraceMs", L"0");
        put(L"windows", L"floatClasses", L"");
        put(L"appearance", L"panelPosition", L"top");
        put(L"appearance", L"panelAutoHide", mode);
        put(L"game",L"keepHooks",image); // behaves like a browser/player, not a game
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
        check(until([&] { return (panel = FindWindowW(L"NotNow.Panel", nullptr)) != nullptr; }), say("panel appears").c_str());
        RECT band{};
        GetWindowRect(panel, &band);
        int bandHeight = band.bottom - band.top;
        auto fixture = CreateWindowExW(0, wc.lpszClassName, L"AutoHide fixture", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 200, 300, 900, 700,
                                       nullptr, nullptr, wc.hInstance, nullptr);
        front(fixture);
        check(until([&] { return GetPropW(fixture, L"NotNow.Managed") != nullptr; }), say("fixture is managed").c_str());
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
            auto maximizedAt=GetTickCount64();
            ShowWindow(fixture, SW_MAXIMIZE);
            front(fixture);
            check(until([&] {
                      return IsZoomed(fixture) && !GetPropW(fixture, L"NotNow.FullTile");
                  }, 5000),
                  say("maximize keeps native WS_MAXIMIZE and creates no fake full-monitor state").c_str());
            check(until([&] { return panelHidden(panel); }, 5000), say("full-monitor window in front: panel slides away").c_str());
            check(GetTickCount64()-maximizedAt<650,say("initial maximize hides without the old 800 ms leave wait").c_str());
            auto staging=CreateWindowExW(WS_EX_TOOLWINDOW,L"ForegroundStaging",L"",WS_POPUP|WS_VISIBLE,0,0,1,1,
                                         nullptr,nullptr,wc.hInstance,nullptr);
            auto coreWindow=FindWindowW(L"NotNow.Controller",nullptr);
            PostMessageW(coreWindow,EV_FOREGROUND,0,(LPARAM)staging);Sleep(350);pump();
            check(panelHidden(panel),say("foreground staging keeps panel hidden over native maximize").c_str());
            DestroyWindow(staging);
            auto dialog=CreateWindowExW(WS_EX_TOOLWINDOW,wc.lpszClassName,L"Owned dialog",WS_POPUP|WS_CAPTION|WS_VISIBLE,
                                        200,250,300,200,fixture,nullptr,wc.hInstance,nullptr);
            PostMessageW(coreWindow,EV_FOREGROUND,0,(LPARAM)dialog);Sleep(350);pump();
            check(panelHidden(panel),say("owned dialog keeps its maximized application context").c_str());
            DestroyWindow(dialog);front(fixture);
            WINDOWPLACEMENT originalPlacement{sizeof(originalPlacement)};GetWindowPlacement(fixture,&originalPlacement);
            RECT nativeMax{};GetWindowRect(fixture,&nativeMax);
            auto restoreAt=[&](const RECT& expected){WINDOWPLACEMENT p{sizeof(p)};GetWindowPlacement(fixture,&p);
                RECT r{};GetWindowRect(fixture,&r);return IsZoomed(fixture)&&EqualRect(&r,&nativeMax)&&EqualRect(&p.rcNormalPosition,&expected);};
            auto changedPlacement=originalPlacement.rcNormalPosition;
            int inset=MulDiv(18,GetDpiForWindow(fixture),96)-MulDiv(10,GetDpiForWindow(fixture),96);
            InflateRect(&changedPlacement,-inset,-inset);
            put(L"windows",L"gap",L"18");PostMessageW(coreWindow,EV_COMMAND,ReloadConfig,0);
            check(until([&]{return restoreAt(changedPlacement);}),say("config reload updates the normal restore tile without resizing native maximize").c_str());
            put(L"windows",L"gap",L"10");PostMessageW(coreWindow,EV_COMMAND,ReloadConfig,0);
            check(until([&]{return restoreAt(originalPlacement.rcNormalPosition)&&panelHidden(panel);}),say("returning the gap restores its normal target while the panel remains hidden").c_str());
            for(int layout=0;layout<7;++layout){
                PostMessageW(coreWindow,EV_COMMAND,LayoutMaster+layout,0);Sleep(250);pump();
                check(IsZoomed(fixture),say("switching layout never restores a natively maximized window").c_str());
            }
            PostMessageW(coreWindow,EV_COMMAND,LayoutMaster,0);Sleep(250);pump();
            Sleep(1500); // the tiler must leave it there (no ping-pong between the tile and the monitor)
            pump();
            check(IsZoomed(fixture) && panelHidden(panel), say("native maximize is retained while the panel is hidden").c_str());
            ShowWindow(fixture, SW_RESTORE); // native caption restore or a title double click
            check(until([&] {
                      auto r = frame(fixture);
                      return !IsZoomed(fixture) && EqualRect(&r, &tile) && !GetPropW(fixture, L"NotNow.FullTile");
                  }, 5000),
                  say("native restore returns the window to its tile").c_str());
            check(until([&] { return panelShown(panel); }, 5000), say("back in its tile: panel comes back").c_str());
        } else {
            ShowWindow(fixture, SW_MAXIMIZE);
            front(fixture);
            Sleep(1500);
            pump();
            check(panelShown(panel), say("auto-hide off: panel stays even over a maximized window").c_str());
            RECT client{};GetClientRect(panel,&client);
            put(L"appearance",L"panelLength",L"percent");put(L"appearance",L"panelLengthPercent",L"30");
            put(L"appearance",L"panelAlign",L"center");put(L"appearance",L"palette",L"clarity");
            PostMessageW(FindWindowW(L"NotNow.Controller",nullptr),EV_COMMAND,ReloadConfig,0);
            check(until([&]{auto r=inputBounds(panel);return r.left>client.right/10&&r.right-r.left<client.right*8/10;}),
                  say("compact panel has a native input region matching its visible length").c_str());
            auto compact=inputBounds(panel);auto region=CreateRectRgn(0,0,0,0);GetWindowRgn(panel,region);
            int middle=(compact.top+compact.bottom)/2;
            check(!PtInRegion(region,1,middle)&&!PtInRegion(region,client.right-2,middle)&&PtInRegion(region,(compact.left+compact.right)/2,middle),
                  say("empty panel margins are excluded while visible controls retain mouse input").c_str());DeleteObject(region);
            put(L"appearance",L"panelLengthPercent",L"70");PostMessageW(FindWindowW(L"NotNow.Controller",nullptr),EV_COMMAND,ReloadConfig,0);
            check(until([&]{auto r=inputBounds(panel);return r.right-r.left>compact.right-compact.left;}),
                  say("resizing the panel immediately updates its native input region").c_str());
            auto centered=inputBounds(panel);put(L"appearance",L"panelAlign",L"start");
            PostMessageW(FindWindowW(L"NotNow.Controller",nullptr),EV_COMMAND,ReloadConfig,0);
            check(until([&]{return inputBounds(panel).left<centered.left;}),say("panel alignment moves the input region with the bar").c_str());
            put(L"appearance",L"panelLength",L"full");put(L"appearance",L"panelAlign",L"center");
            PostMessageW(FindWindowW(L"NotNow.Controller",nullptr),EV_COMMAND,ReloadConfig,0);
            check(until([&]{auto r=inputBounds(panel);return r.right-r.left>client.right*9/10;}),
                  say("returning to full length restores the complete visible bar input").c_str());
        }
        // A browser/HTML video can remove its caption in an HWND that still carries our FullTile marker.
        auto style=GetWindowLongPtrW(fixture,GWL_STYLE);auto previous=frame(fixture);
        SetPropW(fixture,L"NotNow.FullTile",(HANDLE)1);
        SetWindowLongPtrW(fixture,GWL_STYLE,WS_POPUP|WS_VISIBLE);
        SetWindowPos(fixture,HWND_TOP,mi.rcMonitor.left,mi.rcMonitor.top,mi.rcMonitor.right-mi.rcMonitor.left,
                     mi.rcMonitor.bottom-mi.rcMonitor.top,SWP_FRAMECHANGED|SWP_NOACTIVATE);
        front(fixture);
        check(until([&]{return !IsWindowVisible(panel);},3000),say("browser-like fullscreen hides the panel, including auto-hide off").c_str());
        RECT fullscreenBounds{};GetWindowRect(fixture,&fullscreenBounds);
        check(panelHidden(panel),say("fullscreen leaves no visible panel HWND to intercept window input").c_str());
        auto activeCore=FindWindowW(L"NotNow.Controller",nullptr);
        check(activeCore&&!GetPropW(activeCore,GameProperty),say("browser-like fullscreen keeps hooks and does not enter game mode").c_str());
        auto videoDialog=CreateWindowExW(WS_EX_TOOLWINDOW,wc.lpszClassName,L"Video owned dialog",WS_POPUP|WS_CAPTION|WS_VISIBLE,
                                         200,250,300,200,fixture,nullptr,wc.hInstance,nullptr);
        PostMessageW(activeCore,EV_FOREGROUND,0,(LPARAM)videoDialog);Sleep(600);pump();
        check(!IsWindowVisible(panel),say("an owned dialog over fullscreen media does not reveal the panel").c_str());
        RECT afterDialog{};GetWindowRect(fixture,&afterDialog);
        check(EqualRect(&fullscreenBounds,&afterDialog),say("fullscreen hide and dialog never resize the covered application").c_str());
        DestroyWindow(videoDialog);front(fixture);
        RemovePropW(fixture,L"NotNow.FullTile");
        SetWindowLongPtrW(fixture,GWL_STYLE,style);
        SetWindowPos(fixture,HWND_TOP,previous.left,previous.top,previous.right-previous.left,previous.bottom-previous.top,
                     SWP_FRAMECHANGED|SWP_NOACTIVATE);
        front(fixture);
        if(mode[0]==L'o')check(until([&]{return panelShown(panel);},3000),say("panel returns after browser-like fullscreen").c_str());
        // A borderless game that is topmost on its monitor keeps the panel hidden although the focus is elsewhere (the other
        // monitor): the fixture plays the focused window, sent to the bottom of the z-order beneath the game.
        {
            auto core=FindWindowW(L"NotNow.Controller",nullptr);
            auto game=CreateWindowExW(0,L"AutoHideTestGame",L"Game",WS_POPUP|WS_VISIBLE,mi.rcMonitor.left,mi.rcMonitor.top,
                                      mi.rcMonitor.right-mi.rcMonitor.left,mi.rcMonitor.bottom-mi.rcMonitor.top,nullptr,nullptr,wc.hInstance,nullptr);
            SetWindowPos(fixture,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
            PostMessageW(core,EV_FOREGROUND,0,(LPARAM)fixture);
            check(until([&]{return panelHidden(panel);},3000),say("topmost fullscreen game hides the panel while another window has the focus").c_str());
            Sleep(700);pump();
            check(panelHidden(panel),say("the panel stays hidden over the game that lost the focus").c_str());
            DestroyWindow(game);
            PostMessageW(core,EV_FOREGROUND,0,(LPARAM)fixture);
            if(mode[0]!=L'a')check(until([&]{return panelShown(panel);},3000),say("game closed: panel returns").c_str());
        }
        DestroyWindow(fixture);
        pump();
        auto controller = FindWindowW(L"NotNow.Controller", nullptr);
        if (controller) PostMessageW(controller, WM_CLOSE, 0, 0);
        if (WaitForSingleObject(pi.hProcess, 10000) != WAIT_OBJECT_0) TerminateProcess(pi.hProcess, 99);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        Sleep(500);
    }
    panelworktests::run(
        exe, base, name, [] { pump(); },
        [](const std::function<bool()>& fn, int ms) { return until(fn, ms); }, check);
    for (auto file : {config, base + L".work.ini", base + L".taskbar.ini", base+L".snap.ini"}) DeleteFileW(file.c_str());
    SetThreadDesktop(original);
    CloseDesktop(desk);
    std::cout << count << " panel auto-hide checks passed on isolated desktop" << std::endl;
    return 0;
}
