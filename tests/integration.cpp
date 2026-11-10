#include "suite_lock.hpp"
#include "../src/notify_history.hpp"
#include "../src/common.hpp"
#include "../src/files_model.hpp"
#include "../src/store_apps.hpp"
#include "../src/window_reason.hpp"
#include <commctrl.h>
#include <tlhelp32.h>
#include <iostream>
#include <functional>
#include <wct.h>
#include <imm.h>
#include <oleacc.h>
static int count = 0;
static UINT callbackEvent = 0;
static int hostilePosts = 0;
static PROCESS_INFORMATION child{};
static HDESK desk = nullptr, original = nullptr;
static LRESULT CALLBACK fixture(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (m == WM_APP + 50) {
        callbackEvent = LOWORD(b);
        return 0;
    }
    if (m == WM_COMMAND && a == 77) { // posted by a hostile tray icon that chose a system message as its callback
        ++hostilePosts;
        return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
static void pump() {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}
static bool until(std::function<bool()> predicate, int timeout = 15000) {
    auto end = GetTickCount64() + timeout;
    do {
        pump();
        if (predicate()) return true;
        Sleep(25);
    } while (GetTickCount64() < end);
    return false;
}
static BOOL CALLBACK dump(HWND w, LPARAM) {
    wchar_t c[128];
    GetClassNameW(w, c, 128);
    std::wcerr << L"  window: " << c << L" / " << title(w) << std::endl;
    EnumChildWindows(
        w,
        [](HWND x, LPARAM) -> BOOL {
            std::wcerr << L"    " << title(x) << std::endl;
            return TRUE;
        },
        0);
    return TRUE;
}
static void check(bool ok, const char* name) {
    ++count;
    std::cout << (ok ? "PASS " : "FAIL ") << name << std::endl;
    if (!ok) {
        if (auto session = OpenThreadWaitChainSession(0, nullptr)) {
            WAITCHAIN_NODE_INFO nodes[16]{};
            DWORD size = 16;
            BOOL cycle = FALSE;
            if (GetThreadWaitChain(session, 0, 0, child.dwThreadId, &size, nodes, &cycle)) {
                std::cerr << "Wait chain cycle=" << cycle << " nodes=" << size << std::endl;
                for (DWORD i = 0; i < size; ++i) {
                    std::wcerr << L"  type=" << nodes[i].ObjectType << L" status=" << nodes[i].ObjectStatus;
                    if (nodes[i].ObjectType == WctThreadType)
                        std::wcerr << L" pid=" << nodes[i].ThreadObject.ProcessId << L" tid="
                                   << nodes[i].ThreadObject.ThreadId;
                    else
                        std::wcerr << L" object=" << nodes[i].LockObject.ObjectName;
                    std::wcerr << std::endl;
                }
            }
            CloseThreadWaitChainSession(session);
        }
        EnumWindows(dump, 0);
        if (child.hProcess) TerminateProcess(child.hProcess, 99);
        Sleep(400);
        std::exit(1);
    }
}
static HWND locate(const wchar_t* cls) {
    return FindWindowW(cls, nullptr);
}
static std::wstring controlText(HWND w) {
    wchar_t text[4096]{};
    DWORD_PTR result = 0;
    SendMessageTimeoutW(w, WM_GETTEXT, 4096, (LPARAM)text, SMTO_ABORTIFHUNG, 1000, &result);
    return text;
}
static bool hasModule(DWORD pid, const wchar_t* name) {
    auto snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) return false;
    MODULEENTRY32W m{sizeof(m)};
    bool found = false;
    if (Module32FirstW(snap, &m)) do {
            if (!_wcsicmp(m.szModule, name)) found = true;
        } while (Module32NextW(snap, &m));
    CloseHandle(snap);
    return found;
}
struct ThreadFixture {
    HANDLE ready;
    HWND window;
};
static DWORD WINAPI foreignWindow(void* value) {
    SetThreadDesktop(desk);
    auto f = (ThreadFixture*)value;
    f->window = CreateWindowExW(0, L"NotNow.Fixture", L"Unresponsive fixture", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 80,
                                80, 480, 320, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    SetEvent(f->ready);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    DestroyWindow(f->window);
    return 0;
}
#include "tiling_memory_integration.hpp"
#include "tiling_ribbon_integration.hpp"
#include "tiling_groups_integration.hpp"
#include "wallpaper_integration.hpp"
// The program a scratchpad starts in the tests: one window, like a terminal, that ends with its window (or after 90 s).
static LRESULT CALLBACK scratchFixtureProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (m == WM_DESTROY || (m == WM_TIMER && a == 1)) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
static int scratchFixtureMain() {
    WNDCLASSW wc{};
    wc.lpfnWndProc = scratchFixtureProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"AuiTest.ScratchFixture";
    RegisterClassW(&wc);
    auto window = CreateWindowExW(0, wc.lpszClassName, L"Scratch fixture", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 50, 50, 500, 300,
                                  nullptr, nullptr, wc.hInstance, nullptr);
    if (!window) return 3;
    SetTimer(window, 1, 90000, nullptr);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
int wmain(int argc, wchar_t** argv) {
    if (argc >= 2 && !wcscmp(argv[1], L"--scratch-fixture")) return scratchFixtureMain();
    // Copied under the helper filename by the lifecycle test. It deliberately
    // never finishes indexing so cancellation and job cleanup are observable.
    if (argc >= 3 && !wcscmp(argv[1], L"--index")) {
        Sleep(INFINITE);
        return 0;
    }
    SuiteLock suiteLock; // one system-touching test run at a time (suite_lock.hpp); the helper modes above are children of a run
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (argc < 2) return 2;
    std::wstring exe = argv[1], root = exe.substr(0, exe.find_last_of(L"\\/"));
    auto config = root + L"\\integration.ini";
    for (auto name : {L"windows", L"panel", L"launcher", L"tray"})
        WritePrivateProfileStringW(L"modules", name, L"1", config.c_str());
    WritePrivateProfileStringW(L"launcher", L"fileIndex", L"0", config.c_str()); // tests must not scan the user's drives
    WritePrivateProfileStringW(L"clipboard", L"enabled", L"0", config.c_str()); // nor start the user's clipboard watcher
    WritePrivateProfileStringW(L"media", L"mode", L"off", config.c_str()); // the player module follows whatever the machine plays: not in a test
    WritePrivateProfileStringW(L"notifications", L"systemToasts", L"0", config.c_str()); // nor take the user's Windows toasts
    WritePrivateProfileStringW(L"recovery", L"explorerOnCrash", L"0", config.c_str());
    WritePrivateProfileStringW(L"keys", L"emergency", L"Ctrl+Alt+Shift+F12", config.c_str());
    WritePrivateProfileStringW(L"windows", L"floatClasses", L"", config.c_str());
    WritePrivateProfileStringW(L"windows", L"layout", L"master", config.c_str());
    WritePrivateProfileStringW(L"wallpapers", nullptr, nullptr, config.c_str()); // left by an aborted run: the layer test starts without it
    WritePrivateProfileStringW(L"windows", L"motion", L"off", config.c_str()); // checks below sample geometry right after commands; wallpaper_integration.hpp switches glides on for its own test
    WritePrivateProfileStringW(L"windows", L"tiling", L"1", config.c_str());
    // The wallpaper crossfade (140 ms) lasts ~2 s in the cores started below: wallpaper_integration.hpp must catch a frame
    // where both pictures are drawn, which a loaded machine (another suite running in parallel) skipped at full speed.
    SetEnvironmentVariableW(L"NOTNOW_WALLPAPER_FADE_SPEED", L"0.07");
    original = GetThreadDesktop(GetCurrentThreadId());
    std::wstring name = L"NotNow.Tests." + std::to_wstring(GetCurrentProcessId());
    desk = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    check(desk != nullptr, "isolated desktop created");
    check(SetThreadDesktop(desk) != 0, "test thread attached to isolated desktop");
    check(ImmDisableIME((DWORD)-1) != 0, "non-text fixture process does not hold shared IME locks");
    auto accessibilityApartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    check(SUCCEEDED(accessibilityApartment), "accessibility client initializes STA on isolated desktop");
    for (auto name : {L"windows.dll", L"panel.dll", L"launcher.dll", L"tray.dll"}) {
        auto library = LoadLibraryW((root + L"\\" + name).c_str());
        check(library != nullptr, "module ABI inspection image loads");
        auto version = (UINT(*)())GetProcAddress(library, "AbiVersion");
        auto start = (StartFn)GetProcAddress(library, "Start");
        check(version && version() == ModuleAbi, "module exports matching ABI version");
        struct LegacyHost {
            HWND window;
            const wchar_t* config;
            BOOL shell;
        } legacy{nullptr, config.c_str(), FALSE};
        check(start && !start((const Host*)&legacy), "module rejects a legacy host before reading extended ABI fields");
        FreeLibrary(library);
    }
    STARTUPINFOW si{sizeof(si)};
    si.lpDesktop = name.data();
    auto cmd = L"\"" + exe + L"\" --shell --config \"" + config + L"\"";
    check(CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, root.c_str(), &si, &child) != 0,
          "standalone shell started without Explorer");
    check(until(
              [] {
                  return locate(L"NotNow.Controller") && locate(L"NotNow.Windows") &&
                         locate(L"NotNow.Launcher") && locate(L"Shell_TrayWnd");
              },
              45000),
          "all enabled module windows available");
    HWND host = locate(L"NotNow.Controller");
    check(locate(L"NotNow.Panel") != nullptr, "native panel created without Explorer");
    for (auto dll : {L"windows.dll", L"panel.dll", L"launcher.dll", L"tray.dll"})
        check(until([&] { return hasModule(child.dwProcessId, dll); }), "enabled module is loaded");
    WNDCLASSW wc{};
    wc.lpfnWndProc = fixture;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"NotNow.Fixture";
    RegisterClassW(&wc);
    std::vector<HWND> windows;
    std::vector<RECT> before;
    for (int i = 0; i < 3; ++i) {
        auto w = CreateWindowExW(0, wc.lpszClassName, (L"Fixture " + std::to_wstring(i)).c_str(),
                                 WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100 + i * 40, 120 + i * 40, 400, 300, nullptr,
                                 nullptr, wc.hInstance, nullptr);
        windows.push_back(w);
        RECT r;
        GetWindowRect(w, &r);
        before.push_back(r);
    }
    PostMessageW(host, EV_REFRESH, 0, 0);
    check(until([&] { return GetPropW(windows[0], L"NotNow.Managed") != nullptr; }), "window discovery");
    check(until([&] {
              RECT a, b, c;
              GetWindowRect(windows[0], &a);
              GetWindowRect(windows[1], &b);
              GetWindowRect(windows[2], &c);
              return a.right - a.left > 400 && b.right - b.left > 400 && c.right - c.left > 400;
          }),
          "three fixtures automatically tiled");
    if(argc>=3&&!wcscmp(argv[2],L"--groups-smoke")) {
        groupsIntegration(host,config,windows);
        PostMessageW(host,WM_CLOSE,0,0);
        check(until([]{return WaitForSingleObject(child.hProcess,0)==WAIT_OBJECT_0;}),"group smoke core shuts down");
        for(auto window:windows)DestroyWindow(window);
        CloseHandle(child.hProcess);CloseHandle(child.hThread);
        CoUninitialize();SetThreadDesktop(original);CloseDesktop(desk);
        std::cout<<count<<" group integration smoke checks passed\n";return 0;
    }
    if(argc>=3&&!wcscmp(argv[2],L"--ribbon-smoke")) {
        ribbonIntegration(host,config,windows);
        PostMessageW(host,WM_CLOSE,0,0);
        check(until([]{return WaitForSingleObject(child.hProcess,0)==WAIT_OBJECT_0;}),"ribbon smoke core shuts down");
        for(auto window:windows)DestroyWindow(window);
        CloseHandle(child.hProcess);CloseHandle(child.hThread);
        CoUninitialize();SetThreadDesktop(original);CloseDesktop(desk);
        std::cout<<count<<" ribbon integration smoke checks passed\n";return 0;
    }
    SendMessageW(host, EV_COMMAND, Workspace + 1, 0);
    check(until([&] {
              return !IsWindowVisible(windows[0]) && !IsWindowVisible(windows[1]) && !IsWindowVisible(windows[2]);
          }),
          "workspace switch hides previous windows");
    // While the user is on another workspace, an application shows its window for a moment (a click on its tray icon) and
    // closes it to the tray again (7.11.2026, Radmin VPN came back blank): coming back must not show it from outside.
    ShowWindow(windows[2], SW_SHOWNA);
    ShowWindow(windows[2], SW_HIDE);
    until([&] { return !GetPropW(windows[2], L"NotNow.Hidden"); }, 2000);
    SendMessageW(host, EV_COMMAND, Workspace, 0);
    check(until([&] { return IsWindowVisible(windows[0]) && IsWindowVisible(windows[1]); }), "workspace switch restores windows");
    until([] { return false; }, 300); // a wrong SW_SHOWNA would have arrived by now
    check(!IsWindowVisible(windows[2]) && !GetPropW(windows[2], L"NotNow.Hidden"),
          "a window its application hid on another workspace stays hidden on return");
    ShowWindow(windows[2], SW_SHOWNA); // its application shows it again: back in the layout as before
    check(until([&] { return IsWindowVisible(windows[2]) && GetPropW(windows[2], L"NotNow.Managed") && (UINT_PTR)GetPropW(windows[2], L"NotNow.Workspace") == 1; }),
          "the window its application shows again stays managed on this workspace");
    wallpaperIntegration(host, config, root); // tests/wallpaper_integration.hpp
    motionIntegration(host, config, windows);
    SendMessageW(host, EV_COMMAND, ToggleFloat, (LPARAM)windows[0]);
    SetWindowPos(windows[0], nullptr, 200, 200, 420, 320, SWP_NOZORDER | SWP_NOACTIVATE);
    SendMessageW(host, EV_REFRESH, 0, 0);
    Sleep(200);
    pump();
    RECT floating;
    GetWindowRect(windows[0], &floating);
    check(floating.right - floating.left == 420 && floating.bottom - floating.top == 320,
          "floating window excluded from automatic tiling");
    SendMessageW(host, EV_COMMAND, ToggleFloat, (LPARAM)windows[0]);
    check(until([&] {
              RECT r;
              GetWindowRect(windows[0], &r);
              return r.right - r.left > 420;
          }),
          "floating window returns to tiling");
    SendMessageW(host, EV_COMMAND, MoveWorkspace + 1, (LPARAM)windows[0]);
    check(until([&] { return !IsWindowVisible(windows[0]) && IsWindowVisible(windows[1]); }),
          "move one specific task to another workspace");
    SendMessageW(host, EV_COMMAND, Workspace + 1, 0);
    check(until([&] { return IsWindowVisible(windows[0]) && !IsWindowVisible(windows[1]); }),
          "destination workspace contains moved task");
    SendMessageW(host, EV_COMMAND, MoveWorkspace, (LPARAM)windows[0]);
    SendMessageW(host, EV_COMMAND, Workspace, 0);
    check(until([&] { return IsWindowVisible(windows[0]) && IsWindowVisible(windows[1]); }),
          "moved task returns to original workspace");
    for (auto command : {LayoutGrid, LayoutColumns, LayoutMonocle, LayoutMaster}) {
        SendMessageW(host, EV_COMMAND, command, 0);
        check(until([&] {
                  RECT a, b;
                  GetWindowRect(windows[0], &a);
                  GetWindowRect(windows[1], &b);
                  if (command == LayoutMonocle) return EqualRect(&a, &b) != 0;
                  if (command == LayoutColumns)
                      return abs((a.right - a.left) - (b.right - b.left)) <= 2 && a.top == b.top;
                  if (command == LayoutGrid) return abs((a.right - a.left) - (b.right - b.left)) <= 2;
                  RECT c;
                  GetWindowRect(windows[2], &c);
                  int widths[] = {(int)(a.right - a.left), (int)(b.right - b.left), (int)(c.right - c.left)};
                  return *std::max_element(widths, widths + 3) - *std::min_element(widths, widths + 3) > 30;
              }),
              "runtime layout selection changes real window geometry");
    }
    SendMessageW(host, EV_COMMAND, LayoutSmart, 0);
    check(until([&] {
              if (ini(config.c_str(), L"windows", L"layout") != L"smart") return false;
              for (int first = 0; first < 3; ++first) {
                  if (!GetPropW(windows[first], L"NotNow.Generation")) return false;
                  RECT left{};
                  GetWindowRect(windows[first], &left);
                  DwmGetWindowAttribute(windows[first], DWMWA_EXTENDED_FRAME_BOUNDS, &left, sizeof(left));
                  for (int second = first + 1; second < 3; ++second) {
                      RECT right{};
                      GetWindowRect(windows[second], &right);
                      DwmGetWindowAttribute(windows[second], DWMWA_EXTENDED_FRAME_BOUNDS, &right, sizeof(right));
                      if (!(left.right <= right.left || right.right <= left.left ||
                            left.bottom <= right.top || right.bottom <= left.top)) return false;
                  }
              }
              return true;
          }), "smart mode persists and tiles foreign-process windows without overlap");
    memoryIntegration(host, config);
    ribbonIntegration(host, config, windows);
    groupsIntegration(host, config, windows);
    SetForegroundWindow(windows[0]);
    SendMessageW(host, EV_FOREGROUND, 0, (LPARAM)windows[0]);
    SendMessageW(host, EV_TILING_FRAME, 1, (LPARAM)windows[0]);
    auto frameForeground = GetForegroundWindow();
    bool fixtureForeground = std::find(windows.begin(), windows.end(), frameForeground) != windows.end();
    check(until([&] {
              auto frame = locate(L"NotNow.TilingFrame");
              return fixtureForeground ? frame && IsWindowVisible(frame) &&
                         (HWND)GetPropW(frame, L"NotNow.Frame.Target") == frameForeground : !IsWindowVisible(frame);
          }), fixtureForeground ? "real controller routes current foreground frame to panel" :
                                  "inactive private desktop does not fabricate focus from synthetic foreground event");
    std::vector<RECT> workspaceBaseline(windows.size());
    for (size_t index = 0; index < windows.size(); ++index) GetWindowRect(windows[index], &workspaceBaseline[index]);
    auto restoredWorkspaceGeometry = [&] {
        for (size_t index = 0; index < windows.size(); ++index) {
            RECT bounds{};
            GetWindowRect(windows[index], &bounds);
            if (!IsWindowVisible(windows[index]) || GetPropW(windows[index], L"NotNow.Hidden") ||
                !EqualRect(&bounds, &workspaceBaseline[index])) return false;
        }
        return true;
    };
    SendMessageW(host, EV_COMMAND, MoveWorkspace + 1, (LPARAM)windows[0]);
    check(until([&] { return GetPropW(windows[0], L"NotNow.Hidden") && !IsWindowVisible(windows[0]); }),
          "smart transfer hides foreign window on destination workspace");
    SendMessageW(host, EV_COMMAND, UndoTiling, 0);
    check(until(restoredWorkspaceGeometry), "global smart undo restores foreign workspace ownership and exact source layout");
    for (auto window : windows) SendMessageW(host, EV_COMMAND, MoveWorkspace + 1, (LPARAM)window);
    check(until([&] {
              for (auto window : windows) if (!GetPropW(window, L"NotNow.Hidden") || IsWindowVisible(window)) return false;
              return true;
          }), "all foreign tasks can leave source workspace empty");
    PostMessageW(locate(L"NotNow.Panel"), WM_RBUTTONUP, MK_RBUTTON, MAKELPARAM(1, 1));
    HWND workspaceMenu = nullptr;
    check(until([&] { workspaceMenu = locate(L"NotNow.Menu"); return workspaceMenu && IsWindowVisible(workspaceMenu); }),
          "empty workspace exposes global panel menu without a task target");
    // The short panel menu (8.11.2026): "Layout >" first; in smart mode its submenu has the seven layouts, then "Undo the layout change".
    SendMessageW(workspaceMenu, WM_KEYDOWN, VK_HOME, 0);
    PostMessageW(workspaceMenu, WM_KEYDOWN, VK_RIGHT, 0); // posted: the menu opens the submenu inside this message
    HWND workspaceSub = nullptr;
    check(until([&] {
              HWND best = nullptr;
              LONG bestLeft = -1;
              std::pair<HWND*, LONG*> found{&best, &bestLeft};
              EnumWindows([](HWND w, LPARAM data) -> BOOL {
                  auto found = (std::pair<HWND*, LONG*>*)data;
                  wchar_t name[64]{};
                  GetClassNameW(w, name, 64);
                  RECT r{};
                  if (!wcscmp(name, L"NotNow.Menu") && IsWindowVisible(w) && GetWindowRect(w, &r) && r.left > *found->second) { *found->first = w; *found->second = r.left; }
                  return TRUE;
              }, (LPARAM)&found);
              workspaceSub = best;
              return workspaceSub && workspaceSub != workspaceMenu;
          }), "the layout submenu opens for the global undo");
    SendMessageW(workspaceSub, WM_KEYDOWN, VK_HOME, 0);
    for (int index = 0; index < 7; ++index) SendMessageW(workspaceSub, WM_KEYDOWN, VK_DOWN, 0);
    SendMessageW(workspaceSub, WM_KEYDOWN, VK_RETURN, 0);
    check(until([&] { return IsWindowVisible(windows.back()) && !GetPropW(windows.back(), L"NotNow.Hidden"); }),
          "real panel menu invokes global undo without configured shortcut or focused task");
    for (size_t index = 1; index < windows.size(); ++index) SendMessageW(host, EV_COMMAND, UndoTiling, 0);
    check(until(restoredWorkspaceGeometry), "undo with no focused source client restores all linked transfers in reverse order");
    SendMessageW(host, EV_COMMAND, MoveWorkspace + 1, (LPARAM)windows[0]);
    SendMessageW(host, EV_COMMAND, Workspace + 1, 0);
    check(until([&] { return IsWindowVisible(windows[0]) && !IsWindowVisible(windows[1]); }),
          "destination workspace exposes transferred foreign task");
    SendMessageW(host, EV_COMMAND, UndoTiling, 0);
    check(until([&] { return !IsWindowVisible(windows[0]) && GetPropW(windows[0], L"NotNow.Hidden"); }),
          "destination undo returns foreign task without switching the user's workspace");
    SendMessageW(host, EV_COMMAND, Workspace, 0);
    check(until(restoredWorkspaceGeometry), "destination undo preserves exact source layout on return");
    WritePrivateProfileStringW(L"windows", L"smartMinWidth", L"1600", config.c_str());
    SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
    HWND tilingNotice = nullptr;
    check(until([&] {
              tilingNotice = locate(L"NotNow.TilingNotice");
              return tilingNotice && IsWindowVisible(tilingNotice) &&
                     (UINT_PTR)GetPropW(tilingNotice, L"NotNow.TilingNoticeReason") == 1;
          }), "real smart overflow displays nonmodal explanation in panel style");
    auto retryTarget = (HWND)GetPropW(tilingNotice, L"NotNow.TilingNoticeTarget");
    check(retryTarget && GetPropW(retryTarget, L"NotNow.Floating") &&
              GetDlgItem(tilingNotice, 1) && GetDlgItem(tilingNotice, 2),
          "real overflow exposes accessible retry and launcher-settings actions");
    auto beforeRetryRevision = (UINT_PTR)GetPropW(host, L"NotNow.ConfigRevision");
    WritePrivateProfileStringW(L"windows", L"smartMinWidth", L"320", config.c_str());
    SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
    check(until([&] { return (UINT_PTR)GetPropW(host, L"NotNow.ConfigRevision") > beforeRetryRevision; }),
          "configuration revision acknowledges completed module reload before retry");
    check(until([&] {
              tilingNotice = locate(L"NotNow.TilingNotice");
              return tilingNotice && IsWindowVisible(tilingNotice);
          }), "overflow explanation survives live preference correction");
    retryTarget = (HWND)GetPropW(tilingNotice, L"NotNow.TilingNoticeTarget");
    SendMessageW(GetDlgItem(tilingNotice, 1), BM_CLICK, 0, 0);
    check(until([&] { return !GetPropW(retryTarget, L"NotNow.Floating"); }),
          "native retry button returns foreign window to smart tiling");
    for (auto window : windows) SendMessageW(host, EV_COMMAND, RetryTiling, (LPARAM)window);
    check(until([&] {
              for (auto window : windows) if (GetPropW(window, L"NotNow.Floating")) return false;
              return true;
          }), "remaining deferred windows can be explicitly retried without overlap fallback");
    check(until([&] { return !GetPropW(host, L"NotNow.TileGliding"); }), "tiling glides have finished before the layout is sampled");
    RECT smartBefore{};
    RECT smartFirst{}, smartSecond{};
    GetWindowRect(windows[2], &smartBefore);
    GetWindowRect(windows[0], &smartFirst);
    GetWindowRect(windows[1], &smartSecond);
    ShowWindow(windows[2], SW_MINIMIZE);
    check(until([&] {
              RECT first{}, second{};
              GetWindowRect(windows[0], &first);
              GetWindowRect(windows[1], &second);
              return IsIconic(windows[2]) && (!EqualRect(&first, &smartFirst) || !EqualRect(&second, &smartSecond));
          }), "foreign smart minimize redistributes visible geometry");
    ShowWindow(windows[2], SW_RESTORE);
    check(until([&] {
              RECT restored{};
              GetWindowRect(windows[2], &restored);
              return !IsIconic(windows[2]) && EqualRect(&smartBefore, &restored);
          }), "foreign smart window restores its previous layout slot");
    WritePrivateProfileStringW(L"modules", L"panel", L"0", config.c_str());
    WritePrivateProfileStringW(L"keys", L"focusLeft", L"A", config.c_str());
    SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
    HWND fallbackNotice = nullptr;
    check(until([&] {
              fallbackNotice = locate(L"NotNow.LauncherTilingNotice");
              return !locate(L"NotNow.Panel") && fallbackNotice && IsWindowVisible(fallbackNotice) &&
                     (UINT_PTR)GetPropW(fallbackNotice, L"NotNow.TilingNoticeReason") == 4;
          }), "disabled panel routes unsafe-shortcut explanation through launcher");
    SendMessageW(GetDlgItem(fallbackNotice, 1), BM_CLICK, 0, 0);
    check(until([&] { return !IsWindowVisible(fallbackNotice); }), "global shortcut warning acknowledges without window target");
    SetForegroundWindow(windows[0]);
    SendMessageW(host, EV_FOREGROUND, 0, (LPARAM)windows[0]);
    SendMessageW(host, EV_TILING_FRAME, 1, (LPARAM)windows[0]);
    frameForeground = GetForegroundWindow();
    fixtureForeground = std::find(windows.begin(), windows.end(), frameForeground) != windows.end();
    check(until([&] {
              auto frame = locate(L"NotNow.LauncherTilingFrame");
              return fixtureForeground ? frame && IsWindowVisible(frame) &&
                         (HWND)GetPropW(frame, L"NotNow.Frame.Target") == frameForeground : !IsWindowVisible(frame);
          }), fixtureForeground ? "active frame continues through launcher when panel is disabled" :
                                  "launcher fallback also rejects fabricated foreground on inactive private desktop");
    WritePrivateProfileStringW(L"keys", L"focusLeft", L"", config.c_str());
    WritePrivateProfileStringW(L"modules", L"panel", L"1", config.c_str());
    SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
    check(until([&] {
              RECT restored{};
              GetWindowRect(windows[2], &restored);
              return locate(L"NotNow.Panel") && EqualRect(&smartBefore, &restored);
          }), "restoring panel and clearing optional key preserves smart layout");
    SendMessageW(host, EV_COMMAND, LayoutMaster, 0);
    check(until([&] { return ini(config.c_str(), L"windows", L"layout") == L"master"; }),
          "smart mode can return to persisted legacy layout");
    // Since 7.11.2026 every tiled layout shows the active frame (market plan stage 2), the classic ones too; only one host draws it.
    check(until([&] {
              auto frame = locate(L"NotNow.TilingFrame");
              return !IsWindowVisible(locate(L"NotNow.LauncherTilingFrame")) &&
                     (fixtureForeground ? frame && IsWindowVisible(frame) : !IsWindowVisible(frame));
          }), fixtureForeground ? "classic layout keeps the active frame on the panel host" :
                                  "classic layout does not fabricate a frame on an inactive desktop");
    auto originalRatio = number(config.c_str(), L"windows", L"masterPercent", 58, 20, 80);
    RECT beforeRatio;
    GetWindowRect(windows[0], &beforeRatio);
    SendMessageW(host, EV_COMMAND, ShrinkMaster, 0);
    check(number(config.c_str(), L"windows", L"masterPercent", 58, 20, 80) == std::max(20, originalRatio - 5),
          "master ratio command persists configuration");
    check(until([&] {
              RECT r;
              GetWindowRect(windows[0], &r);
              return r.right - r.left != beforeRatio.right - beforeRatio.left;
          }),
          "master ratio command changes actual tiled widths");
    pump();
    Sleep(100);
    pump();
    std::vector<RECT> resizedRects;
    for (auto w : windows) {
        RECT r;
        GetWindowRect(w, &r);
        resizedRects.push_back(r);
    }
    SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
    check(until([&] {
              for (size_t i = 0; i < windows.size(); ++i) {
                  RECT r;
                  GetWindowRect(windows[i], &r);
                  if (!EqualRect(&r, &resizedRects[i])) return false;
              }
              return true;
          }),
          "saved master ratio survives configuration reload without geometry change");
    SendMessageW(host, EV_COMMAND, GrowMaster, 0);
    check(number(config.c_str(), L"windows", L"masterPercent", 58, 20, 80) == originalRatio,
          "master ratio restored through normal command");
    pump();
    Sleep(100);
    pump();
    HWND mouseMaster = windows[0];
    RECT mouseBefore{};
    GetWindowRect(mouseMaster, &mouseBefore);
    for (auto candidate : windows) {
        RECT r;
        GetWindowRect(candidate, &r);
        if (r.right - r.left > mouseBefore.right - mouseBefore.left) {
            mouseMaster = candidate;
            mouseBefore = r;
        }
    }
    SendMessageW(host, EV_DRAG, EVENT_SYSTEM_MOVESIZESTART, (LPARAM)mouseMaster);
    SetWindowPos(mouseMaster, nullptr, 0, 0, (mouseBefore.right - mouseBefore.left) * 3 / 4,
                 mouseBefore.bottom - mouseBefore.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    SendMessageW(host, EV_DRAG, EVENT_SYSTEM_MOVESIZEEND, (LPARAM)mouseMaster);
    auto mouseRatio = number(config.c_str(), L"windows", L"masterPercent", 58, 20, 80);
    check(mouseRatio < originalRatio, "move-size completion persists resized master ratio");
    check(until([&] {
              RECT r;
              GetWindowRect(mouseMaster, &r);
              return r.right - r.left < mouseBefore.right - mouseBefore.left - 30;
          }),
          "move-size completion retile uses resized master width");
    pump();
    Sleep(100);
    pump();
    RECT mouseAfter{};
    GetWindowRect(mouseMaster, &mouseAfter);
    SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
    check(until([&] {
              RECT r;
              GetWindowRect(mouseMaster, &r);
              return EqualRect(&r, &mouseAfter) != 0;
          }),
          "move-size master geometry survives configuration reload");
    WritePrivateProfileStringW(L"windows", L"masterPercent", std::to_wstring(originalRatio).c_str(), config.c_str());
    SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
    ShowWindow(mouseMaster, SW_MINIMIZE);
    SendMessageW(host, EV_REFRESH, 0, 0);
    pump();
    Sleep(150);
    pump();
    HWND remainingMaster = nullptr;
    RECT remainingBefore{};
    for (auto candidate : windows)
        if (!IsIconic(candidate)) {
            RECT r;
            GetWindowRect(candidate, &r);
            if (!remainingMaster || r.left < remainingBefore.left) {
                remainingMaster = candidate;
                remainingBefore = r;
            }
        }
    check(remainingMaster && IsIconic(mouseMaster), "minimized former master leaves a visible replacement master");
    SendMessageW(host, EV_DRAG, EVENT_SYSTEM_MOVESIZESTART, (LPARAM)remainingMaster);
    SetWindowPos(remainingMaster, nullptr, 0, 0, (remainingBefore.right - remainingBefore.left) * 3 / 4,
                 remainingBefore.bottom - remainingBefore.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    SendMessageW(host, EV_DRAG, EVENT_SYSTEM_MOVESIZEEND, (LPARAM)remainingMaster);
    check(number(config.c_str(), L"windows", L"masterPercent", 58, 20, 80) < originalRatio,
          "visible replacement master can resize while original master is minimized");
    ShowWindow(mouseMaster, SW_RESTORE);
    WritePrivateProfileStringW(L"windows", L"masterPercent", std::to_wstring(originalRatio).c_str(), config.c_str());
    SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
    DWORD_PTR reply = 0;
    SendMessageW(host, WM_POWERBROADCAST, PBT_APMRESUMEAUTOMATIC, 0);
    check(SendMessageTimeoutW(host, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 1000, &reply) != 0,
          "synthetic resume notification keeps controller responsive");
    SendMessageW(host, WM_DISPLAYCHANGE, 32, MAKELPARAM(1920, 1080));
    check(SendMessageTimeoutW(host, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 1000, &reply) != 0,
          "synthetic display-change notification keeps controller responsive");
    ThreadFixture stalled{CreateEventW(nullptr, TRUE, FALSE, nullptr), nullptr};
    DWORD stalledId = 0;
    auto stalledThread = CreateThread(nullptr, 0, foreignWindow, &stalled, 0, &stalledId);
    check(stalledThread && WaitForSingleObject(stalled.ready, 3000) == WAIT_OBJECT_0, "foreign fixture thread created");
    check(until([&] { return GetPropW(stalled.window, L"NotNow.Managed") != nullptr; }),
          "foreign fixture discovered");
    check(SuspendThread(stalledThread) != DWORD(-1), "freeze foreign fixture thread");
    PostMessageW(host, EV_COMMAND, Workspace + 1, 0);
    check(SendMessageTimeoutW(host, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 1000, &reply) != 0,
          "frozen foreign window cannot block workspace switch");
    PostMessageW(host, EV_COMMAND, Workspace, 0);
    check(SendMessageTimeoutW(host, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 1000, &reply) != 0,
          "frozen foreign window cannot block tiling");
    ResumeThread(stalledThread);
    PostThreadMessageW(stalledId, WM_QUIT, 0, 0);
    check(WaitForSingleObject(stalledThread, 3000) == WAIT_OBJECT_0, "foreign fixture cleaned up");
    CloseHandle(stalledThread);
    CloseHandle(stalled.ready);
    NOTIFYICONDATAW nid{sizeof(nid)};
    nid.hWnd = windows[0];
    nid.uID = 7;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_APP + 50;
    nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy(nid.szTip, L"NotNow Shell integration icon");
    check(Shell_NotifyIconW(NIM_ADD, &nid) != 0, "real Shell_NotifyIcon NIM_ADD accepted");
    auto tray = locate(L"Shell_TrayWnd");
    check(until([&] { return IsWindowVisible(tray) != 0; }), "tray icon makes native tray visible");
    NOTIFYICONIDENTIFIER identifier{sizeof(identifier)};
    identifier.hWnd = nid.hWnd;
    identifier.uID = nid.uID;
    RECT iconRect{};
    check(SUCCEEDED(Shell_NotifyIconGetRect(&identifier, &iconRect)) && iconRect.right > iconRect.left &&
              iconRect.bottom > iconRect.top,
          "real Shell_NotifyIconGetRect returns icon geometry");
    nid.uVersion = NOTIFYICON_VERSION_4;
    check(Shell_NotifyIconW(NIM_SETVERSION, &nid) != 0, "tray v4 protocol accepted");
    SendMessageW(tray, WM_LBUTTONUP, 0, MAKELPARAM(15, 15));
    check(until([] { return callbackEvent == NIN_SELECT; }), "tray v4 activation callback delivered");
    callbackEvent = 0;
    SendMessageW(tray, WM_RBUTTONUP, 0, MAKELPARAM(15, 15));
    check(until([] { return callbackEvent == WM_CONTEXTMENU; }), "tray context callback delivered");
    {
        // A system message as the "callback" must never be posted into the victim window on a click.
        auto victim = windows[0];
        NOTIFYICONDATAW hostile{sizeof(hostile)};
        hostile.hWnd = victim;
        hostile.uID = 77;
        hostile.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        hostile.uCallbackMessage = WM_COMMAND;
        hostile.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        wcscpy(hostile.szTip, L"hostile callback");
        check(Shell_NotifyIconW(NIM_ADD, &hostile) != 0, "icon with a system message as callback is accepted");
        NOTIFYICONIDENTIFIER hostileId{sizeof(hostileId)};
        hostileId.hWnd = victim;
        hostileId.uID = 77;
        RECT hostileRect{};
        bool located = SUCCEEDED(Shell_NotifyIconGetRect(&hostileId, &hostileRect));
        check(located, "hostile fixture icon has a position, so the click really lands on it");
        if (located) {
            POINT center{hostileRect.left + 10, hostileRect.top + 10}; // inside the slot; the far corner is not trusted here
            RECT trayBox{}; GetWindowRect(tray, &trayBox); // the tray window has no frame: client origin = window origin
            center.x -= trayBox.left; center.y -= trayBox.top;
            callbackEvent = 0;
            SendMessageW(tray, WM_LBUTTONUP, 0, MAKELPARAM(center.x, center.y));
        }
        for (int wait = 0; wait < 20; ++wait) { Sleep(25); pump(); }
        check(hostilePosts == 0, "callback below WM_USER is never posted into another window");
        Shell_NotifyIconW(NIM_DELETE, &hostile);
    }
    wcscpy(nid.szTip, L"Changed");
    nid.uFlags = NIF_TIP;
    check(Shell_NotifyIconW(NIM_MODIFY, &nid) != 0, "tray icon modified");
    DeleteFileW((config + L".notifications.log").c_str());
    nid.uFlags = NIF_INFO;
    wcscpy(nid.szInfoTitle, L"Notification fixture");
    wcscpy(nid.szInfo, L"Native Unicode notification: Пример");
    callbackEvent = 0;
    check(Shell_NotifyIconW(NIM_MODIFY, &nid) != 0, "real Shell_NotifyIcon notification accepted");
    check(until([] { return callbackEvent == NIN_BALLOONSHOW && IsWindowVisible(locate(L"NotNow.Notification")); }),
          "notification displays and reports BALLOONSHOW");
    auto balloon = locate(L"NotNow.Notification");
    callbackEvent = 0;
    SendMessageW(balloon, WM_LBUTTONUP, 0, MAKELPARAM(20, 60));
    check(until([&] { return callbackEvent == NIN_BALLOONUSERCLICK && !IsWindowVisible(balloon); }),
          "notification click hides popup and delivers application callback");
    callbackEvent = 0;
    check(Shell_NotifyIconW(NIM_MODIFY, &nid) != 0, "notification can be displayed again");
    check(until([] { return callbackEvent == NIN_BALLOONSHOW; }), "second notification show callback");
    nid.szInfo[0] = 0;
    callbackEvent = 0;
    check(Shell_NotifyIconW(NIM_MODIFY, &nid) != 0, "empty notification text cancels popup");
    check(until([&] { return callbackEvent == NIN_BALLOONHIDE && !IsWindowVisible(balloon); }),
          "application cancellation delivers BALLOONHIDE");
    {
        auto history = quick::parseAll(quick::readHistory(config + L".notifications.log"), 50);
        bool found = false;
        for (auto& entry : history) found |= entry.title == L"Notification fixture" && entry.text.rfind(L"Native Unicode", 0) == 0 && !entry.app.empty();
        check(found, "a balloon is recorded in the history of the notification centre");
    }
    WritePrivateProfileStringW(L"notifications", L"dnd", L"1", config.c_str());
    wcscpy(nid.szInfoTitle, L"Quiet fixture");
    wcscpy(nid.szInfo, L"Kept in the centre only");
    callbackEvent = 0;
    check(Shell_NotifyIconW(NIM_MODIFY, &nid) != 0, "do-not-disturb notification accepted");
    check(until([] { return callbackEvent == NIN_BALLOONHIDE; }), "do not disturb answers the application without a popup");
    check(!IsWindowVisible(balloon), "do not disturb shows no popup");
    {
        auto history = quick::parseAll(quick::readHistory(config + L".notifications.log"), 50);
        bool kept = false;
        for (auto& entry : history) kept |= entry.title == L"Quiet fixture";
        check(kept, "do not disturb still records the notification");
    }
    WritePrivateProfileStringW(L"notifications", L"dnd", nullptr, config.c_str());
    wcscpy(nid.szInfoTitle, L"Notification fixture");
    wcscpy(nid.szInfo, L"Timeout fixture");
    callbackEvent = 0;
    check(Shell_NotifyIconW(NIM_MODIFY, &nid) != 0, "timeout fixture accepted");
    check(until([] { return callbackEvent == NIN_BALLOONSHOW; }), "timeout fixture visible");
    callbackEvent = 0;
    SendMessageW(balloon, WM_TIMER, 1, 0);
    check(until([&] { return callbackEvent == NIN_BALLOONTIMEOUT && !IsWindowVisible(balloon); }),
          "notification timer delivers BALLOONTIMEOUT and hides popup");
    wcscpy(nid.szInfoTitle, L"Queue first");
    callbackEvent = 0;
    check(Shell_NotifyIconW(NIM_MODIFY, &nid) != 0, "first queued notification accepted");
    check(until([] { return callbackEvent == NIN_BALLOONSHOW; }), "first queued notification visible");
    wcscpy(nid.szInfoTitle, L"Queue second");
    check(Shell_NotifyIconW(NIM_MODIFY, &nid) != 0, "second notification queued");
    wcscpy(nid.szInfoTitle, L"Realtime discarded");
    nid.uFlags = NIF_INFO | NIF_REALTIME;
    check(Shell_NotifyIconW(NIM_MODIFY, &nid) != 0, "realtime notification accepted for immediate delivery decision");
    check(controlText(balloon) == L"Queue first", "queued notification does not replace active popup");
    SendMessageW(balloon, WM_TIMER, 1, 0);
    check(until([&] { return IsWindowVisible(balloon) && controlText(balloon) == L"Queue second"; }),
          "next notification displayed after current expires");
    SendMessageW(balloon, WM_TIMER, 1, 0);
    check(until([&] { return !IsWindowVisible(balloon); }), "realtime notification discarded instead of displayed late");
    nid.uFlags = NIF_INFO;
    callbackEvent = 0;
    check(Shell_NotifyIconW(NIM_MODIFY, &nid) != 0, "delete fixture notification accepted");
    check(until([] { return callbackEvent == NIN_BALLOONSHOW; }), "delete fixture notification visible");
    check(Shell_NotifyIconW(NIM_DELETE, &nid) != 0, "tray icon deleted");
    check(!IsWindowVisible(tray), "empty tray consumes no visible area");
    check(!IsWindowVisible(balloon), "deleting tray icon removes its pending notifications");
    PostMessageW(host, EV_COMMAND, Workspace + 1, 0);
    check(until([&] { return !IsWindowVisible(windows[0]); }), "workspace prepared for live settings test");
    check(until([&] { return (UINT_PTR)GetPropW(windows[0], L"NotNow.Workspace") == 1 && (UINT_PTR)GetPropW(host, L"NotNow.CurrentSpace") == 2; }),
          "the windows module publishes the workspace of every window and the current one for the overview");
    ShowWindow(windows[0], SW_SHOWNOACTIVATE);
    check(until([&] { return !IsWindowVisible(windows[0]); }),
          "window re-shown by its application on another workspace is hidden again");
    auto requestCmd = L"\"" + exe + L"\" --settings ";
    PROCESS_INFORMATION request{};
    check(CreateProcessW(exe.c_str(), requestCmd.data(), nullptr, nullptr, FALSE, 0, nullptr, root.c_str(), &si,
                         &request) != 0,
          "settings CLI accepts trailing whitespace");
    WaitForSingleObject(request.hProcess, 3000);
    DWORD requestExit = 99;
    GetExitCodeProcess(request.hProcess, &requestExit);
    CloseHandle(request.hProcess);
    CloseHandle(request.hThread);
    check(requestExit == 0, "settings CLI delivers request to running shell");
    check(until([] {
              auto launcher = locate(L"NotNow.Launcher");
              return launcher && IsWindowVisible(launcher) && GetPropW(launcher, L"NotNow.SettingsMode");
          }), "settings CLI opens preferences inside launcher");
    auto settings = locate(L"NotNow.Launcher");
    IAccessible* externalSettings = nullptr;
    check(SUCCEEDED(AccessibleObjectFromWindow(settings, OBJID_CLIENT, IID_IAccessible, (void**)&externalSettings)) && externalSettings,
          "external process retrieves settings accessibility from real launcher and core");
    VARIANT section{}; section.vt = VT_I4; section.lVal = 1002; // row 2 of the root list is Windows and tiling (RootOrder; the themes left the list)
    check(externalSettings->accDoDefaultAction(section) == S_OK &&
              (UINT_PTR)GetPropW(settings, L"NotNow.SettingsPage") == 3,
          "marshaled section action reaches actual settings page");
    section.lVal = 1;
    check(externalSettings->accDoDefaultAction(section) == S_OK &&
              (UINT_PTR)GetPropW(settings, L"NotNow.SettingsPage") == 1,
          "marshaled back action returns to section list");
    SendMessageW(settings, WM_ACTIVATE, WA_INACTIVE, 0);
    SendMessageW(settings, WM_ACTIVATE, WA_ACTIVE, 0);
    auto reactivatedAt = GetTickCount64();
    check(until([&] { return GetTickCount64() - reactivatedAt >= 250 && IsWindowVisible(settings); }),
          "reactivating preferences during fade cancels stale hide");
    VARIANT reactivatedRole{}; section.lVal = 1003;
    check(externalSettings->get_accState(section, &reactivatedRole) == S_OK && !(reactivatedRole.lVal & STATE_SYSTEM_UNAVAILABLE),
          "reactivating page resumes actual accessibility actions");
    externalSettings->Release();
    check(!locate(L"NotNow.Settings") && !hasModule(child.dwProcessId, L"settings.dll"),
          "settings have no separate native window or DLL");
    auto settingsKey = [&](UINT key) { SendMessageW(settings, WM_KEYDOWN, key, 0); };
    auto settingsText = [&](const wchar_t* value) {
        for (auto character = value; *character; ++character) SendMessageW(settings, WM_CHAR, *character, 0);
    };
    check((UINT_PTR)GetPropW(settings, L"NotNow.SettingsSelected") == 3,
          "back to the section list leaves the cursor on the section that was open");
    settingsKey(VK_RETURN);
    check((UINT_PTR)GetPropW(settings, L"NotNow.SettingsPage") == 3, "keyboard enters Windows preferences section");
    settingsKey(VK_DOWN); // tiling, then the gap number (the Snap toggle follows "Games float")
    check((UINT_PTR)GetPropW(settings, L"NotNow.SettingsSelected") == 2, "the cursor stands on the gap row");
    settingsKey(VK_RETURN);
    settingsText(L"12");
    settingsKey(VK_RETURN);
    check(until([&] { return ini(config.c_str(), L"windows", L"gap") == L"12"; }),
          "preferences debounce and persist a validated number");
    check(GetFileAttributesW((config + L".before-settings.bak").c_str()) != INVALID_FILE_ATTRIBUTES,
          "preferences create a configuration backup");
    check(IsWindowVisible(settings) && GetPropW(settings, L"NotNow.SettingsMode"),
          "live reload preserves the open preferences page");
    settingsKey(VK_RETURN);
    settingsText(L"999");
    settingsKey(VK_RETURN);
    check(GetPropW(settings, L"NotNow.SettingsInvalid") != nullptr, "invalid preference highlighted without a dialog");
    Sleep(350);
    pump();
    check(ini(config.c_str(), L"windows", L"gap") == L"12", "invalid preference never reaches the INI");
    auto lockedConfig = CreateFileW(config.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    check(lockedConfig != INVALID_HANDLE_VALUE, "configuration locked for rollback test");
    settingsKey(VK_RETURN);
    settingsText(L"13");
    settingsKey(VK_RETURN);
    check(until([&] { return !GetPropW(settings, L"NotNow.SettingsPending") &&
                             GetPropW(settings, L"NotNow.SettingsInvalid"); }),
          "failed atomic replacement rolls back pending preferences");
    check(ini(config.c_str(), L"windows", L"gap") == L"12", "write failure preserves live configuration");
    CloseHandle(lockedConfig);
    settingsKey(VK_RETURN);
    settingsText(L"14");
    settingsKey(VK_RETURN);
    check(until([&] { return ini(config.c_str(), L"windows", L"gap") == L"14"; }),
          "preferences recover after file access is restored");
    settingsKey(VK_RETURN);
    settingsText(L"15");
    settingsKey(VK_RETURN);
    settingsKey(VK_ESCAPE);
    check(GetPropW(settings, L"NotNow.SettingsMode") && (UINT_PTR)GetPropW(settings, L"NotNow.SettingsPage") == 1,
          "Escape in a preferences section returns to the section list");
    settingsKey(VK_ESCAPE);
    check(until([&] { return ini(config.c_str(), L"windows", L"gap") == L"15" && IsWindowVisible(settings) &&
                             !GetPropW(settings, L"NotNow.SettingsMode"); }),
          "returning to results flushes pending changes without closing launcher");
    SendMessageW(host, EV_COMMAND, ShowSettings, 0);
    settingsKey(VK_DOWN);
    settingsKey(VK_DOWN); // Appearance, Panel, then Windows and tiling (the themes left the root list)
    settingsKey(VK_RETURN);
    settingsKey(VK_DOWN); // tiling, then the gap number
    settingsKey(VK_RETURN);
    settingsText(L"99");
    settingsKey(VK_ESCAPE);
    check(GetPropW(settings, L"NotNow.SettingsMode") && (UINT_PTR)GetPropW(settings, L"NotNow.SettingsPage") == 3,
          "Escape cancels an uncommitted edit and stays in the section");
    settingsKey(VK_ESCAPE);
    settingsKey(VK_ESCAPE);
    Sleep(350);
    pump();
    check(!GetPropW(settings, L"NotNow.SettingsMode") && ini(config.c_str(), L"windows", L"gap") == L"15",
          "Escape steps back to application results without the cancelled edit");
    SendMessageW(host, EV_COMMAND, ShowSettings, 0);
    for (int tab = 0; tab < 4; ++tab) settingsKey(VK_TAB); // the fourth page of the root list is Keys
    check((UINT_PTR)GetPropW(settings, L"NotNow.SettingsPage") == 4, "Tab switches preferences sections");
    settingsKey(VK_DOWN);
    auto originalLauncherKey = ini(config.c_str(), L"keys", L"launcher", L"Mod+Space");
    settingsKey(VK_RETURN);
    SendMessageW(settings, WM_APP + 79, VK_F12, MOD_CONTROL | MOD_ALT | MOD_SHIFT);
    check(GetPropW(settings, L"NotNow.SettingsInvalid") != nullptr,
          "captured shortcut cannot collide with configured emergency shortcut");
    check(ini(config.c_str(), L"keys", L"launcher", L"Mod+Space") == originalLauncherKey,
          "shortcut conflict leaves live binding unchanged");
    settingsKey(VK_ESCAPE);
    check((UINT_PTR)GetPropW(settings, L"NotNow.SettingsPage") == 1 &&
              (UINT_PTR)GetPropW(settings, L"NotNow.SettingsSelected") == 4,
          "Escape back to the section list keeps the cursor on the section that was open");
    settingsKey(VK_ESCAPE);
    check(!GetPropW(settings, L"NotNow.SettingsMode") && IsWindowVisible(settings),
          "targeted Escape returns to application results");
    SendMessageW(GetDlgItem(settings, 1), WM_KEYDOWN, VK_ESCAPE, 0);
    check(until([&] { return !IsWindowVisible(settings); }), "second targeted Escape closes launcher");
    WritePrivateProfileStringW(L"appearance", L"panelPosition", L"bottom", config.c_str());
    SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
    check(until([&] {
              RECT r;
              auto panel = locate(L"NotNow.Panel");
              GetWindowRect(panel, &r);
              MONITORINFO mi{sizeof(mi)};
              GetMonitorInfoW(MonitorFromWindow(panel, MONITOR_DEFAULTTONEAREST), &mi);
              return r.bottom == mi.rcMonitor.bottom;
          }),
          "panel moves to bottom without restarting shell");
    check(!IsWindowVisible(windows[0]) && GetPropW(windows[0], L"NotNow.Managed"),
          "live settings preserve workspace ownership");
    PostMessageW(host, EV_COMMAND, Workspace, 0);
    check(until([&] { return IsWindowVisible(windows[0]); }), "workspace remains usable after live configuration");
    WritePrivateProfileStringW(L"modules", L"launcher", L"0", config.c_str());
    PostMessageW(host, EV_COMMAND, ReloadConfig, 0);
    check(until([&] { return !hasModule(child.dwProcessId, L"launcher.dll"); }),
          "live module disable unloads launcher DLL");
    check(GetPropW(windows[0], L"NotNow.Managed") != nullptr, "unrelated module disable preserves managed windows");
    WritePrivateProfileStringW(L"modules", L"launcher", L"1", config.c_str());
    PostMessageW(host, EV_COMMAND, ReloadConfig, 0);
    check(until([&] { return hasModule(child.dwProcessId, L"launcher.dll") && locate(L"NotNow.Launcher"); }),
          "live module enable loads launcher DLL");
    PostMessageW(host, EV_COMMAND, ShowSettings, 0);
    check(until([] { return GetPropW(locate(L"NotNow.Launcher"), L"NotNow.SettingsMode") != nullptr; }),
          "preferences reopen after launcher DLL reload");
    IAccessible* retainedSettings = nullptr;
    check(SUCCEEDED(AccessibleObjectFromWindow(locate(L"NotNow.Launcher"), OBJID_CLIENT, IID_IAccessible, (void**)&retainedSettings)) && retainedSettings,
          "accessibility client retains interface across launcher unload");
    WritePrivateProfileStringW(L"modules", L"launcher", L"0", config.c_str());
    PostMessageW(host, EV_COMMAND, ReloadConfig, 0);
    check(until([&] { return !hasModule(child.dwProcessId, L"launcher.dll"); }),
          "open preferences safely unload with launcher");
    VARIANT retainedSelf{}; retainedSelf.vt = VT_I4; retainedSelf.lVal = CHILDID_SELF;
    BSTR retainedName = nullptr;
    check(retainedSettings->get_accName(retainedSelf, &retainedName) == CO_E_OBJNOTCONNECTED,
          "retained marshaled accessibility safely disconnects after DLL is absent");
    SysFreeString(retainedName);
    PostMessageW(host, EV_COMMAND, ShowSettings, 0);
    check(until([] { return GetPropW(locate(L"NotNow.Launcher"), L"NotNow.SettingsMode") != nullptr; }),
          "settings command loads launcher on demand when its module was disabled");
    retainedSelf.lVal = 1001;
    check(retainedSettings->accDoDefaultAction(retainedSelf) == CO_E_OBJNOTCONNECTED,
          "old accessibility client cannot operate reloaded launcher lifetime");
    retainedSettings->Release();
    WritePrivateProfileStringW(L"modules", L"launcher", L"1", config.c_str());
    SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
    PostMessageW(locate(L"NotNow.Launcher"), WM_CLOSE, 0, 0);
    WritePrivateProfileStringW(L"rule:wrong", L"process", L"not-this-process.exe", config.c_str());
    WritePrivateProfileStringW(L"rule:wrong", L"workspace", L"3", config.c_str());
    WritePrivateProfileStringW(L"rule:fixture", L"process", L"integration-tests.exe", config.c_str());
    WritePrivateProfileStringW(L"rule:fixture", L"class", L"NotNow.RuleFixture", config.c_str());
    WritePrivateProfileStringW(L"rule:fixture", L"workspace", L"2", config.c_str());
    WritePrivateProfileStringW(L"rule:fixture", L"floating", L"1", config.c_str());
    SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
    wc.lpszClassName = L"NotNow.RuleFixture";
    RegisterClassW(&wc);
    auto ruleWindow = CreateWindowExW(0, wc.lpszClassName, L"Rule fixture", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100,
                                      420, 320, nullptr, nullptr, wc.hInstance, nullptr);
    check(until([&] { return GetPropW(ruleWindow, L"NotNow.Managed") && !IsWindowVisible(ruleWindow); }),
          "process and class rule assigns workspace");
    PostMessageW(host, EV_COMMAND, Workspace + 1, 0);
    check(until([&] { return IsWindowVisible(ruleWindow); }), "rule-assigned window appears on destination workspace");
    RECT ruleRect;
    GetWindowRect(ruleWindow, &ruleRect);
    check(ruleRect.right - ruleRect.left == 420 && ruleRect.bottom - ruleRect.top == 320,
          "floating rule preserves window size");
    // "Why is this window here?" (window_reason.hpp): the windows module answers on its own thread into memory of the core
    // process, so the reply is allocated there and read back.
    auto explainWindow = [&](HWND target, whyhere::Facts& facts) {
        auto sink = (HWND)GetPropW(host, L"NotNow.WhySink");
        DWORD corePid = 0;
        GetWindowThreadProcessId(host, &corePid);
        auto core = OpenProcess(PROCESS_VM_OPERATION | PROCESS_VM_READ | PROCESS_VM_WRITE, FALSE, corePid);
        if (!sink || !core) return false;
        void* remote = VirtualAllocEx(core, nullptr, sizeof(facts), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        DWORD_PTR answered = 0;
        SIZE_T got = 0;
        bool ok = remote && SendMessageTimeoutW(sink, MSG_EXPLAIN_WINDOW, (WPARAM)target, (LPARAM)remote, SMTO_ABORTIFHUNG, 3000, &answered) && answered &&
                  ReadProcessMemory(core, remote, &facts, sizeof(facts), &got) && got == sizeof(facts);
        if (remote) VirtualFreeEx(core, remote, 0, MEM_RELEASE);
        CloseHandle(core);
        return ok;
    };
    auto whyVerdict = [&](HWND target, whyhere::Facts& facts) {
        return explainWindow(target, facts) ? whyhere::verdictOf(facts) : whyhere::Verdict::ModuleOff;
    };
    {
        whyhere::Facts why;
        check(whyVerdict(ruleWindow, why) == whyhere::Verdict::FloatRule && !wcscmp(why.rule, L"fixture") && why.ruleWorkspace == 2 && why.space == 2,
              "why-here: a window floating by a rule names the rule and the workspace it set");
    }
    DestroyWindow(ruleWindow);
    {   // rule actions beyond workspace/floating (title, pin, size, ignore), the pin command and the scratchpad
        SendMessageW(host, EV_COMMAND, Workspace, 0);
        auto put = [&](const wchar_t* section, const wchar_t* key, const std::wstring& value) {
            WritePrivateProfileStringW(section, key, value.c_str(), config.c_str());
        };
        put(L"rule:pinned", L"class", L"AuiTest.PinFixture");
        put(L"rule:pinned", L"title", L"*pin me*");
        put(L"rule:pinned", L"pin", L"1");
        put(L"rule:pinned", L"width", L"50");
        put(L"rule:pinned", L"height", L"40");
        put(L"rule:ignored", L"class", L"AuiTest.IgnoreFixture");
        put(L"rule:ignored", L"ignore", L"1");
        put(L"windows", L"unfocusedGraceMs", L"0");
        wchar_t selfPath[MAX_PATH * 2]{};
        GetModuleFileNameW(nullptr, selfPath, MAX_PATH * 2); // this test program is the "terminal": it opens one window
        put(L"scratchpad", L"command", L"\"" + std::wstring(selfPath) + L"\" --scratch-fixture");
        put(L"scratchpad", L"class", L"AuiTest.ScratchFixture");
        SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
        wc.lpszClassName = L"AuiTest.PinFixture";
        RegisterClassW(&wc);
        wc.lpszClassName = L"AuiTest.IgnoreFixture";
        RegisterClassW(&wc);
        auto ignoredWindow = CreateWindowExW(0, L"AuiTest.IgnoreFixture", L"Ignored by rule", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 120, 120,
                                             420, 320, nullptr, nullptr, wc.hInstance, nullptr);
        auto pinWindow = CreateWindowExW(0, L"AuiTest.PinFixture", L"Please pin me now", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100,
                                         420, 320, nullptr, nullptr, wc.hInstance, nullptr);
        auto topmost = [](HWND w) { return (GetWindowLongPtrW(w, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0; };
        check(until([&] { return GetPropW(pinWindow, L"NotNow.Pinned") && topmost(pinWindow); }), "rule pin=1 pins the window on top");
        check(GetPropW(pinWindow, L"NotNow.Managed") && until([&] { return GetPropW(pinWindow, L"NotNow.Floating") != nullptr; }),
              "a pinned window leaves the tiling");
        {
            whyhere::Facts why;
            check(whyVerdict(pinWindow, why) == whyhere::Verdict::Pinned && !wcscmp(why.rule, L"pinned") && why.rulePin && why.pinned, "why-here: a pinned window says it is pinned by its rule");
        }
        MONITORINFO monitorInfo{sizeof(monitorInfo)};
        GetMonitorInfoW(MonitorFromWindow(pinWindow, MONITOR_DEFAULTTONEAREST), &monitorInfo);
        long screenWidth = monitorInfo.rcMonitor.right - monitorInfo.rcMonitor.left, screenHeight = monitorInfo.rcMonitor.bottom - monitorInfo.rcMonitor.top;
        RECT pinRect{};
        check(until([&] {
                  GetWindowRect(pinWindow, &pinRect);
                  return std::labs((pinRect.right - pinRect.left) - screenWidth / 2) <= screenWidth / 20;
              }),
              "rule width= sizes a floating window to a share of the screen");
        check(pinRect.bottom - pinRect.top >= screenHeight * 30 / 100 && pinRect.bottom - pinRect.top <= screenHeight * 45 / 100,
              "rule height= sizes a floating window to a share of the screen");
        auto sentinel = CreateWindowExW(0, L"NotNow.Fixture", L"Sentinel", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 140, 140, 400, 300, nullptr,
                                        nullptr, wc.hInstance, nullptr);
        PostMessageW(host, EV_REFRESH, 0, 0);
        check(until([&] { return GetPropW(sentinel, L"NotNow.Managed") != nullptr; }) && !GetPropW(ignoredWindow, L"NotNow.Managed"),
              "rule ignore=1 leaves the window alone");
        {
            whyhere::Facts why;
            check(whyVerdict(ignoredWindow, why) == whyhere::Verdict::RuleIgnores && !wcscmp(why.ruleNow, L"ignored"), "why-here: an ignored window names the rule that ignores it");
            check(whyVerdict(sentinel, why) != whyhere::Verdict::ModuleOff && why.managed == whyhere::Managed && !why.ruleNow[0] && why.space >= 1,
                  "why-here: a managed window with no rule says where it is and that no rule matched");
            // "Create a rule from this window": the command writes [rule:...] for its program and class, and the window follows it at once.
            wc.lpszClassName = L"AuiTest.WhyFixture";
            RegisterClassW(&wc);
            auto whyWindow = CreateWindowExW(0, L"AuiTest.WhyFixture", L"Why fixture", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 160, 160, 400, 300, nullptr, nullptr, wc.hInstance, nullptr);
            PostMessageW(host, EV_REFRESH, 0, 0);
            check(until([&] { return GetPropW(whyWindow, L"NotNow.Managed") != nullptr; }), "why-here fixture is managed");
            PostMessageW(host, EV_COMMAND, RuleFromWindow, (LPARAM)whyWindow);
            check(until([&] { return whyVerdict(whyWindow, why) == whyhere::Verdict::FloatRule; }) && !wcscmp(why.rule, L"integration-tests"),
                  "why-here: the rule command floats the window and names the new rule");
            check(ini(config.c_str(), L"rule:integration-tests", L"class") == L"AuiTest.WhyFixture" &&
                      ini(config.c_str(), L"rule:integration-tests", L"process") == L"integration-tests.exe" &&
                      ini(config.c_str(), L"rule:integration-tests", L"floating") == L"1",
                  "why-here: the rule is written to the INI with the program, the class and floating=1");
            DestroyWindow(whyWindow);
            WritePrivateProfileStringW(L"rule:integration-tests", nullptr, nullptr, config.c_str());
            SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
        }
        DestroyWindow(ignoredWindow);
        {   // a rule added while windows are open acts on them: pin=1 pins one, ignore=1 gives another one back
            wc.lpszClassName = L"AuiTest.LateFixture";
            RegisterClassW(&wc);
            wc.lpszClassName = L"AuiTest.LateIgnore";
            RegisterClassW(&wc);
            auto lateWindow = CreateWindowExW(0, L"AuiTest.LateFixture", L"Late rule", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 150, 150, 400, 300, nullptr, nullptr, wc.hInstance, nullptr);
            auto lateIgnore = CreateWindowExW(0, L"AuiTest.LateIgnore", L"Late ignore", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 170, 170, 400, 300, nullptr, nullptr, wc.hInstance, nullptr);
            PostMessageW(host, EV_REFRESH, 0, 0);
            check(until([&] { return GetPropW(lateWindow, L"NotNow.Managed") && GetPropW(lateIgnore, L"NotNow.Managed"); }), "windows opened before any rule are managed");
            check(!GetPropW(lateWindow, L"NotNow.Pinned"), "the window is not pinned before the rule exists");
            put(L"rule:late", L"class", L"AuiTest.LateFixture");
            put(L"rule:late", L"pin", L"1");
            put(L"rule:lateignore", L"class", L"AuiTest.LateIgnore");
            put(L"rule:lateignore", L"ignore", L"1");
            SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
            check(until([&] { return GetPropW(lateWindow, L"NotNow.Pinned") && topmost(lateWindow); }), "a rule added later pins a window that is already open");
            check(until([&] { return !GetPropW(lateIgnore, L"NotNow.Managed"); }), "an ignore rule added later gives an open window back");
            DestroyWindow(lateWindow);
            DestroyWindow(lateIgnore);
            WritePrivateProfileStringW(L"rule:late", nullptr, nullptr, config.c_str());
            WritePrivateProfileStringW(L"rule:lateignore", nullptr, nullptr, config.c_str());
            SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
        }
        DestroyWindow(sentinel);
        PostMessageW(host, EV_COMMAND, Workspace + 1, 0);
        check(until([&] { return GetPropW(host, L"NotNow.CurrentSpace") == (HANDLE)2; }) && until([&] { return IsWindowVisible(pinWindow) != 0; }),
              "a pinned window stays visible on every workspace");
        PostMessageW(host, EV_COMMAND, Workspace, 0);
        check(until([&] { return GetPropW(host, L"NotNow.CurrentSpace") == (HANDLE)1; }), "back on the first workspace");
        PostMessageW(host, EV_COMMAND, TogglePin, (LPARAM)pinWindow);
        check(until([&] { return !topmost(pinWindow) && !GetPropW(pinWindow, L"NotNow.Pinned"); }), "the pin command unpins a pinned window");
        PostMessageW(host, EV_COMMAND, TogglePin, (LPARAM)pinWindow);
        check(until([&] { return topmost(pinWindow) && GetPropW(pinWindow, L"NotNow.Pinned"); }), "the pin command pins it again");
        DestroyWindow(pinWindow);
        // Scratchpad: first press starts the command and takes over its window, then it hides and shows without closing.
        PostMessageW(host, EV_COMMAND, Scratchpad, 0);
        HWND scratch = nullptr;
        check(until([&] {
                  scratch = FindWindowW(L"AuiTest.ScratchFixture", nullptr);
                  return scratch && GetPropW(scratch, L"NotNow.Managed") && topmost(scratch) && IsWindowVisible(scratch);
              }, 30000),
              "scratchpad starts its command and takes the new window over as a topmost window");
        check(until([&] { return GetPropW(scratch, L"NotNow.Floating") != nullptr; }), "a scratchpad window is not tiled");
        {
            whyhere::Facts why;
            check(whyVerdict(scratch, why) == whyhere::Verdict::Scratchpad && why.scratchpad == 1, "why-here: a scratchpad window says which scratchpad it is");
        }
        GetMonitorInfoW(MonitorFromWindow(scratch, MONITOR_DEFAULTTONEAREST), &monitorInfo);
        RECT padRect{};
        check(until([&] {
                  GetWindowRect(scratch, &padRect);
                  return std::labs((padRect.right - padRect.left) - (monitorInfo.rcMonitor.right - monitorInfo.rcMonitor.left) * 70 / 100) <=
                         (monitorInfo.rcMonitor.right - monitorInfo.rcMonitor.left) / 20;
              }),
              "the scratchpad opens at its configured share of the screen");
        check(std::labs((padRect.left + padRect.right) / 2 - (monitorInfo.rcMonitor.left + monitorInfo.rcMonitor.right) / 2) <= 40,
              "the scratchpad opens centred");
        SetWindowPos(scratch, HWND_TOPMOST, 140, 130, 640, 360, SWP_NOACTIVATE); // the user moves and resizes it
        RECT moved{};
        GetWindowRect(scratch, &moved);
        PostMessageW(host, EV_COMMAND, Scratchpad, 0);
        check(until([&] { return !IsWindowVisible(scratch); }) && IsWindow(scratch), "the second press hides the scratchpad without closing it");
        PostMessageW(host, EV_COMMAND, Workspace + 1, 0);
        check(until([&] { return GetPropW(host, L"NotNow.CurrentSpace") == (HANDLE)2; }), "switched to the second workspace while it is hidden");
        PostMessageW(host, EV_COMMAND, Scratchpad, 0);
        check(until([&] { return IsWindowVisible(scratch) != 0; }), "the third press shows it on the current workspace");
        RECT shownAgain{};
        check(until([&] {
                  GetWindowRect(scratch, &shownAgain);
                  return std::labs(shownAgain.left - moved.left) <= 3 && std::labs(shownAgain.top - moved.top) <= 3 &&
                         std::labs((shownAgain.right - shownAgain.left) - (moved.right - moved.left)) <= 3;
              }),
              "it returns where the user left it");
        PostMessageW(host, EV_COMMAND, Workspace, 0);
        check(until([&] { return GetPropW(host, L"NotNow.CurrentSpace") == (HANDLE)1; }) && IsWindowVisible(scratch), "the scratchpad follows to every workspace");
        auto firstScratch = scratch;
        PostMessageW(scratch, WM_CLOSE, 0, 0);
        check(until([&] { return !IsWindow(firstScratch); }), "the user closes the scratchpad window");
        PostMessageW(host, EV_COMMAND, Scratchpad, 0);
        check(until([&] {
                  scratch = FindWindowW(L"AuiTest.ScratchFixture", nullptr);
                  return scratch && scratch != firstScratch && GetPropW(scratch, L"NotNow.Managed") && IsWindowVisible(scratch);
              }, 30000),
              "after closing, the next press starts the command again");
        PostMessageW(scratch, WM_CLOSE, 0, 0);
        put(L"windows", L"unfocusedGraceMs", L"4000");
        SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
        SendMessageW(host, EV_COMMAND, Workspace, 0);
    }
    wc.lpszClassName = L"NotNow.Fixture";
    SendMessageW(host, EV_COMMAND, Workspace, 0);
    WritePrivateProfileStringW(L"applications", L"NotNowRefreshFixture", L"action:sound", config.c_str());
    PostMessageW(host, EV_COMMAND, Launch, 0);
    check(until([] { return IsWindowVisible(locate(L"NotNow.Launcher")) != 0; }), "launcher opens on command");
    auto launcher = locate(L"NotNow.Launcher"), query = GetDlgItem(launcher, 1);
    SendMessageW(query, WM_SETTEXT, 0, (LPARAM)L"NotNowRefreshFixture");
    WritePrivateProfileStringW(L"applications", L"NotNowRefreshFixture", L"action:network", config.c_str());
    SendMessageW(query, WM_KEYDOWN, VK_F5, 0);
    check(controlText(query) == L"NotNowRefreshFixture", "F5 reindex preserves current launcher query");
    PostMessageW(query, WM_KEYDOWN, VK_RETURN, 0);
    check(until([] {
              auto c = locate(L"NotNow.Control");
              return c && GetPropW(c, L"NotNow.Control.Mode") == (HANDLE)1 && GetPropW(c, L"NotNow.Control.Items");
          }),
          "F5 replaces changed application target and executes new network action");
    auto closeLaunchedControl = [&] {
        auto c = locate(L"NotNow.Control");
        DWORD pid = 0;
        GetWindowThreadProcessId(c, &pid);
        auto process = OpenProcess(SYNCHRONIZE, FALSE, pid);
        PostMessageW(c, WM_CLOSE, 0, 0);
        bool exited = process && until([&] { return WaitForSingleObject(process, 0) == WAIT_OBJECT_0; });
        if (process) CloseHandle(process);
        return exited;
    };
    check(closeLaunchedControl(), "launcher-started network control exits without background process");
    auto historyPath = config + L".history.ini";
    check(until([&] {
              return ini(historyPath.c_str(), L"entry:0", L"target") == L"action:network" &&
                     number(historyPath.c_str(), L"entry:0", L"uses", 0, 0, 999999) == 1;
          }),
          "successful indexed launch records exact new target once");
    auto historyStamp = ini(historyPath.c_str(), L"entry:0", L"last");
    WritePrivateProfileStringW(L"launcher", L"history", L"0", config.c_str());
    PostMessageW(host, EV_COMMAND, Launch, 0);
    check(until([&] { return IsWindowVisible(launcher) != 0; }), "launcher reopens for disabled history test");
    SendMessageW(query, WM_SETTEXT, 0, (LPARAM)L"NotNowRefreshFixture");
    SendMessageW(query, WM_KEYDOWN, VK_F5, 0);
    PostMessageW(query, WM_KEYDOWN, VK_RETURN, 0);
    check(until([] {
              auto c = locate(L"NotNow.Control");
              return c && GetPropW(c, L"NotNow.Control.Items");
          }),
          "history disabled still permits normal application launch");
    check(closeLaunchedControl(), "history-disabled launched control exits cleanly");
    check(number(historyPath.c_str(), L"entry:0", L"uses", 0, 0, 999999) == 1 &&
              ini(historyPath.c_str(), L"entry:0", L"last") == historyStamp,
          "disabled history leaves existing usage and timestamp unchanged");
    WritePrivateProfileStringW(L"applications", L"NotNowRefreshFixture", nullptr, config.c_str());
    WritePrivateProfileStringW(L"launcher", L"history", L"1", config.c_str());
    SendMessageW(launcher, WM_CLOSE, 0, 0);
    DeleteFileW(historyPath.c_str());
    // The last fixture "closes to the tray" (its own application hides it): the exit must not show it again (6.11.2026,
    // a Qt window shown from outside stayed blank).
    ShowWindow(windows.back(), SW_HIDE);
    until([] { return false; }, 300);
    PostMessageW(host, WM_CLOSE, 0, 0);
    check(until([] { return WaitForSingleObject(child.hProcess, 0) == WAIT_OBJECT_0; }), "clean shell shutdown");
    for (size_t i = 0; i < windows.size(); ++i) {
        bool trayed = i + 1 == windows.size();
        // The core gives the placement back asynchronously (WPF_ASYNCWINDOWPLACEMENT): the requests wait in this thread's
        // queue and may still be there when the core process has already ended, so pump until they are applied.
        RECT r{};
        until([&] {
            GetWindowRect(windows[i], &r);
            return EqualRect(&r, &before[i]) != 0;
        }, 3000);
        check((IsWindowVisible(windows[i]) != 0) == !trayed && !GetPropW(windows[i], L"NotNow.Managed"),
              trayed ? "a window its application hid stays hidden after exit" : "window restored and recovery properties cleared");
        check(EqualRect(&r, &before[i]) != 0, "original window geometry restored");
        DestroyWindow(windows[i]);
    }
    CloseHandle(child.hProcess);
    CloseHandle(child.hThread);
    child = {};
    for (auto name : {L"windows", L"panel", L"launcher", L"tray"})
        WritePrivateProfileStringW(L"modules", name, L"0", config.c_str());
    cmd = L"\"" + exe + L"\" --config \"" + config + L"\"";
    check(CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, root.c_str(), &si, &child) != 0,
          "minimal core starts");
    check(until([] { return locate(L"NotNow.Controller") != nullptr; }), "minimal core ready");
    Sleep(200);
    for (auto dll : {L"windows.dll", L"panel.dll", L"launcher.dll", L"tray.dll"})
        check(!hasModule(child.dwProcessId, dll), "disabled module absent from process memory");
    PostMessageW(locate(L"NotNow.Controller"), WM_CLOSE, 0, 0);
    check(until([] { return WaitForSingleObject(child.hProcess, 0) == WAIT_OBJECT_0; }), "minimal core shuts down");
    CloseHandle(child.hProcess);
    CloseHandle(child.hThread);
    child = {};
    WritePrivateProfileStringW(L"modules", L"windows", L"1", config.c_str());
    cmd = L"\"" + exe + L"\" --config \"" + config + L"\"";
    check(CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, root.c_str(), &si, &child) != 0,
          "recovery fixture shell starts");
    check(until([] { return locate(L"NotNow.Windows") != nullptr; }), "recovery shell ready");
    auto recovery = CreateWindowExW(0, wc.lpszClassName, L"Crash recovery fixture", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                    150, 150, 500, 350, nullptr, nullptr, wc.hInstance, nullptr);
    RECT recoveryBefore;
    GetWindowRect(recovery, &recoveryBefore);
    host = locate(L"NotNow.Controller");
    PostMessageW(host, EV_REFRESH, 0, 0);
    check(until([&] { return GetPropW(recovery, L"NotNow.Managed") != nullptr; }), "recovery fixture managed");
    auto previousRecoveryLayout = ini(config.c_str(),L"windows",L"layout");
    std::vector<HWND> ribbonRecovery;
    for(int index=0;index<3;++index) ribbonRecovery.push_back(CreateWindowExW(0,wc.lpszClassName,L"Ribbon crash fixture",
        WS_OVERLAPPEDWINDOW|WS_VISIBLE,180+index*20,180,480,330,nullptr,nullptr,wc.hInstance,nullptr));
    PostMessageW(host,EV_REFRESH,0,0);
    check(until([&]{for(auto window:ribbonRecovery)if(!GetPropW(window,L"NotNow.Managed"))return false;return true;}),
          "ribbon recovery fixtures discovered by real core");
    SendMessageW(host,EV_COMMAND,LayoutRibbon,0);
    check(until([&]{for(auto window:ribbonRecovery)if(IsIconic(window)&&GetPropW(window,L"NotNow.RibbonParked"))return true;return false;}),
          "crash recovery test contains owned ribbon minimization");
    HWND userMinimized = nullptr;
    for(auto window:ribbonRecovery)if(!IsIconic(window)){userMinimized=window;break;}
    check(userMinimized!=nullptr,"crash fixture has a visible window for genuine user minimize");
    SendMessageW(host,EV_COMMAND,MinimizeManaged,LPARAM(userMinimized));
    check(until([&]{return IsIconic(userMinimized)&&!GetPropW(userMinimized,L"NotNow.RibbonParked");}),
          "real core distinguishes user minimization from ribbon parking");
    PostMessageW(host, EV_COMMAND, Workspace + 1, 0);
    check(until([&] { return !IsWindowVisible(recovery); }), "recovery fixture hidden on other workspace");
    check(TerminateProcess(child.hProcess, 99) != 0, "simulate shell crash in isolated desktop");
    check(until([&] { return IsWindowVisible(recovery) && !GetPropW(recovery, L"NotNow.Managed"); }),
          "watchdog restores hidden window after crash");
    RECT recovered;
    GetWindowRect(recovery, &recovered);
    check(EqualRect(&recovered, &recoveryBefore) != 0, "watchdog restores original geometry after crash");
    for(auto window:ribbonRecovery)check(until([&]{return IsWindowVisible(window)&&!GetPropW(window,L"NotNow.Managed")&&
        !GetPropW(window,L"NotNow.RibbonParked")&&(window==userMinimized ? IsIconic(window):!IsIconic(window));}),
        "independent watchdog releases ribbon ownership but preserves user minimize");
    for(auto window:ribbonRecovery)DestroyWindow(window);
    WritePrivateProfileStringW(L"windows",L"layout",previousRecoveryLayout.c_str(),config.c_str());
    DestroyWindow(recovery);
    CloseHandle(child.hProcess);
    CloseHandle(child.hThread);
    child = {};
    groupsCrashRecovery(exe,root,config,si,wc.lpszClassName);
    WritePrivateProfileStringW(L"recovery", L"hangTimeoutSeconds", L"5", config.c_str());
    for (bool emergency : {false, true}) {
        cmd = L"\"" + exe + L"\" --config \"" + config + L"\"";
        check(CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, root.c_str(), &si, &child) !=
                  0,
              "hang recovery shell started");
        check(until([] { return locate(L"NotNow.Windows") && locate(L"NotNow.Recovery"); }),
              "independent recovery window ready");
        host = locate(L"NotNow.Controller");
        auto victim = CreateWindowExW(0, wc.lpszClassName, L"Hang recovery fixture", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                      160, 160, 500, 350, nullptr, nullptr, wc.hInstance, nullptr);
        PostMessageW(host, EV_REFRESH, 0, 0);
        check(until([&] { return GetPropW(victim, L"NotNow.Managed") != nullptr; }), "hang recovery fixture managed");
        PostMessageW(host, EV_COMMAND, Workspace + 1, 0);
        check(until([&] { return !IsWindowVisible(victim); }), "hang recovery fixture hidden");
        check(SuspendThread(child.hThread) != DWORD(-1), "freeze shell UI thread");
        if (emergency) PostMessageW(locate(L"NotNow.Recovery"), WM_HOTKEY, 1, 0);
        check(until([&] { return WaitForSingleObject(child.hProcess, 0) == WAIT_OBJECT_0; }, 12000),
              emergency ? "independent emergency handler terminates frozen shell"
                        : "watchdog terminates unresponsive shell");
        check(until([&] { return IsWindowVisible(victim) && !GetPropW(victim, L"NotNow.Managed"); }),
              "hidden window recovered after UI hang");
        DWORD exitCode = 0;
        GetExitCodeProcess(child.hProcess, &exitCode);
        check(exitCode == 86, "recovery exit code proves watchdog intervention");
        DestroyWindow(victim);
        CloseHandle(child.hProcess);
        CloseHandle(child.hThread);
        child = {};
    }
    auto fileRoot = root + L"\\file-fixture-" + std::to_wstring(GetCurrentProcessId());
    check(CreateDirectoryW(fileRoot.c_str(), nullptr) != 0, "file browser test directory created");
    check(CreateDirectoryW((fileRoot + L"\\child").c_str(), nullptr) != 0, "file browser test subdirectory created");
    auto textFile = CreateFileW((fileRoot + L"\\sample.txt").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    check(textFile != INVALID_HANDLE_VALUE, "file browser test file created");
    CloseHandle(textFile);
    auto fileExe = root + L"\\NotNowFiles.exe";
    cmd = L"\"" + fileExe + L"\" --config \"" + config + L"\" \"" + fileRoot + L"\"";
    check(CreateProcessW(fileExe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, root.c_str(), &si, &child) !=
              0,
          "standalone kit file browser starts without Explorer");
    check(until([] { return locate(L"NotNow.Files") && GetDlgItem(locate(L"NotNow.Files"), 11); }),
          "file browser accessible list is ready");
    auto browser = locate(L"NotNow.Files");
    check(until([&] {
              return controlText(GetDlgItem(browser, 10)) == files::fullPath(fileRoot) &&
                     SendMessageW(GetDlgItem(browser, 11), LVM_GETITEMCOUNT, 0, 0) == 2;
          }),
          "file browser shows generated test contents");
    SendMessageW(GetDlgItem(browser, 10), WM_SETTEXT, 0, (LPARAM)(fileRoot + L"\\child").c_str());
    PostMessageW(GetDlgItem(browser, 10), WM_KEYDOWN, VK_RETURN, 0);
    check(until([&] { return SendMessageW(GetDlgItem(browser, 11), LVM_GETITEMCOUNT, 0, 0) == 0; }),
          "file browser navigates through address bar");
    PostMessageW(browser, WM_COMMAND, 101, 0);
    check(until([&] {
              return controlText(GetDlgItem(browser, 10)) == files::fullPath(fileRoot) &&
                     SendMessageW(GetDlgItem(browser, 11), LVM_GETITEMCOUNT, 0, 0) == 2;
          }),
          "file browser Up returns to parent directory");
    check((UINT_PTR)GetPropW(browser, L"NotNow.Files.Tabs") == 1,
          "file browser starts with one real folder tab");
    SendMessageW(browser, WM_COMMAND, 100, 0);
    check(controlText(GetDlgItem(browser, 10)) == files::fullPath(fileRoot + L"\\child"),
          "file browser Back restores child directory");
    SendMessageW(browser, WM_COMMAND, 112, 0);
    check(controlText(GetDlgItem(browser, 10)) == files::fullPath(fileRoot),
          "file browser Forward restores parent directory");
    // The listing arrives from a worker thread: wait for the parent's two items before filtering them.
    check(until([&] { return SendMessageW(GetDlgItem(browser, 11), LVM_GETITEMCOUNT, 0, 0) == 2 &&
                            !GetPropW(browser, L"NotNow.Files.Loading"); }),
          "file browser Forward shows the parent's contents");
    SendMessageW(GetDlgItem(browser, 12), WM_SETTEXT, 0, (LPARAM)L"SAMPLE");
    check(SendMessageW(GetDlgItem(browser, 11), LVM_GETITEMCOUNT, 0, 0) == 1,
          "file browser filters names case-insensitively");
    SendMessageW(GetDlgItem(browser, 12), WM_SETTEXT, 0, (LPARAM)L"missing-file-query");
    check(SendMessageW(GetDlgItem(browser, 11), LVM_GETITEMCOUNT, 0, 0) == 0,
          "file browser filter reports no matches without changing directory");
    SendMessageW(browser, WM_COMMAND, 113, 0);
    check((UINT_PTR)GetPropW(browser, L"NotNow.Files.Tabs") == 2 &&
              until([&] { return SendMessageW(GetDlgItem(browser, 11), LVM_GETITEMCOUNT, 0, 0) == 2; }),
          "new file browser tab has independent search state");
    SendMessageW(GetDlgItem(browser, 10), WM_SETTEXT, 0, (LPARAM)(fileRoot + L"\\child").c_str());
    PostMessageW(GetDlgItem(browser, 10), WM_KEYDOWN, VK_RETURN, 0);
    check(until([&] { return controlText(GetDlgItem(browser, 10)) == files::fullPath(fileRoot + L"\\child") &&
                            SendMessageW(GetDlgItem(browser, 11), LVM_GETITEMCOUNT, 0, 0) == 0; }),
          "second tab navigates independently");
    SendMessageW(browser, WM_COMMAND, 500, 0);
    check(controlText(GetDlgItem(browser, 10)) == files::fullPath(fileRoot) &&
              controlText(GetDlgItem(browser, 12)) == L"missing-file-query",
          "switching tabs restores folder and search query");
    SendMessageW(browser, WM_COMMAND, 114, 0);
    check((UINT_PTR)GetPropW(browser, L"NotNow.Files.Tabs") == 1 &&
              controlText(GetDlgItem(browser, 10)) == files::fullPath(fileRoot + L"\\child"),
          "closing active tab restores remaining folder without closing browser");
    SendMessageW(browser, WM_COMMAND, 117, 0);
    check(GetPropW(browser, L"NotNow.Files.Details") == nullptr,
          "file browser details pane can be hidden");
    SendMessageW(browser, WM_COMMAND, 117, 0);
    check((UINT_PTR)GetPropW(browser, L"NotNow.Files.Details") == 1,
          "file browser details pane can be restored");
    SendMessageW(browser, WM_COMMAND, 106, 0);
    HWND nameEditor = nullptr;
    check(until([&] {
              nameEditor = (HWND)SendMessageW(GetDlgItem(browser, 11), LVM_GETEDITCONTROL, 0, 0);
              return IsWindow(nameEditor);
          }), "new folder opens accessible inline rename editor");
    SendMessageW(nameEditor, WM_SETTEXT, 0, (LPARAM)L"created-in-test");
    PostMessageW(nameEditor, WM_KEYDOWN, VK_RETURN, 0);
    auto createdFolder = fileRoot + L"\\child\\created-in-test";
    check(until([&] { return GetFileAttributesW(createdFolder.c_str()) != INVALID_FILE_ATTRIBUTES; }),
          "inline rename commits new folder name to filesystem");
    auto unicodeFile = fileRoot + L"\\child\\ОТЧЁТ.txt";
    auto unicodeHandle = CreateFileW(unicodeFile.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                     FILE_ATTRIBUTE_NORMAL, nullptr);
    check(unicodeHandle != INVALID_HANDLE_VALUE, "Unicode search fixture created");
    CloseHandle(unicodeHandle);
    SendMessageW(browser, WM_COMMAND, 102, 0);
    SendMessageW(GetDlgItem(browser, 12), WM_SETTEXT, 0, (LPARAM)L"отчёт");
    check(until([&] { return !GetPropW(browser, L"NotNow.Files.Loading") &&
                            SendMessageW(GetDlgItem(browser, 11), LVM_GETITEMCOUNT, 0, 0) == 1; }),
          "file browser search folds Cyrillic case including accented letters");
    SendMessageW(browser, WM_COMMAND, 111, 0);
    SendMessageW(browser, WM_COMMAND, 113, 0);
    check(ListView_GetSelectedCount(GetDlgItem(browser, 11)) == 0,
          "new tab does not inherit selection from its source");
    SendMessageW(browser, WM_COMMAND, 500, 0);
    check(until([&] { return !GetPropW(browser, L"NotNow.Files.Loading") &&
                            ListView_GetSelectedCount(GetDlgItem(browser, 11)) == 1; }) &&
              controlText(GetDlgItem(browser, 12)) == L"отчёт",
          "switching tabs restores selection and Unicode query together");
    PostMessageW(browser, WM_CLOSE, 0, 0);
    check(until([] { return WaitForSingleObject(child.hProcess, 0) == WAIT_OBJECT_0; }),
          "file browser exits independently");
    check(RemoveDirectoryW(createdFolder.c_str()) != 0, "inline rename folder fixture removed");
    check(DeleteFileW(unicodeFile.c_str()) != 0, "Unicode search fixture removed");
    CloseHandle(child.hProcess);
    CloseHandle(child.hThread);
    child = {};
    auto copyDestination = fileRoot + L"\\Копия", moveDestination = fileRoot + L"\\Перемещено";
    DWORD fileError = 0;
    check(files::createFolder(fileRoot, L"Копия", fileError) && files::createFolder(fileRoot, L"Перемещено", fileError),
          "transfer destinations created in isolated fixture");
    const char payload[] = "NotNow Shell transfer fixture\r\n0123456789";
    DWORD written = 0;
    auto payloadPath = fileRoot + L"\\sample.txt";
    auto payloadFile =
        CreateFileW(payloadPath.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    check(payloadFile != INVALID_HANDLE_VALUE && WriteFile(payloadFile, payload, sizeof(payload), &written, nullptr) &&
              written == sizeof(payload),
          "transfer source contains known bytes");
    CloseHandle(payloadFile);
    auto hasPayload = [&](const std::wstring& path) {
        auto file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        char bytes[128]{};
        DWORD read = 0;
        bool ok = ReadFile(file, bytes, sizeof(bytes), &read, nullptr) && read == sizeof(payload) &&
                  !memcmp(bytes, payload, sizeof(payload));
        CloseHandle(file);
        return ok;
    };
    auto copied = files::transfer(nullptr, {payloadPath}, copyDestination, false);
    check(copied.success() && hasPayload(payloadPath) && hasPayload(copyDestination + L"\\sample.txt"),
          "shared file manager copy preserves source and exact destination bytes without Explorer");
    auto moved = files::transfer(nullptr, {copyDestination + L"\\sample.txt"}, moveDestination, true);
    check(moved.success() &&
              GetFileAttributesW((copyDestination + L"\\sample.txt").c_str()) == INVALID_FILE_ATTRIBUTES &&
              hasPayload(moveDestination + L"\\sample.txt"),
          "shared file manager move removes source only after successful transfer");
    auto folderCopy = files::transfer(nullptr, {fileRoot + L"\\child", payloadPath}, copyDestination, false);
    check(folderCopy.success() &&
              (GetFileAttributesW((copyDestination + L"\\child").c_str()) & FILE_ATTRIBUTE_DIRECTORY) &&
              hasPayload(copyDestination + L"\\sample.txt"),
          "multiple selection copies folder and file together");
    check(!files::transfer(nullptr, {fileRoot + L"\\missing.txt"}, copyDestination, false).success(),
          "missing transfer source returns error without opening a dialog");
    check(files::transfer(nullptr, {payloadPath}, payloadPath, false).code == ERROR_DIRECTORY,
          "transfer destination must be a directory");
    check(files::transfer(nullptr, {}, copyDestination, false).code == ERROR_INVALID_PARAMETER,
          "empty transfer selection rejected");
    check(files::transfer(nullptr, {std::wstring(L"bad\0path", 8)}, copyDestination, false).code ==
              ERROR_INVALID_PARAMETER,
          "transfer rejects embedded NUL paths");
    DeleteFileW((copyDestination + L"\\sample.txt").c_str());
    DeleteFileW((moveDestination + L"\\sample.txt").c_str());
    RemoveDirectoryW((copyDestination + L"\\child").c_str());
    check(RemoveDirectoryW(copyDestination.c_str()) && RemoveDirectoryW(moveDestination.c_str()),
          "transfer fixture destinations cleaned up");
    DeleteFileW((fileRoot + L"\\sample.txt").c_str());
    RemoveDirectoryW((fileRoot + L"\\child").c_str());
    check(RemoveDirectoryW(fileRoot.c_str()) != 0, "file browser fixture removed");
    auto controlExe = root + L"\\NotNowControl.exe";
    auto mixerExe = root + L"\\NotNowMixer.exe";
    cmd = L"\"" + mixerExe + L"\" --config \"" + config + L"\"";
    check(CreateProcessW(mixerExe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, root.c_str(), &si, &child) != 0,
          "volume mixer starts without Explorer");
    check(until([] { return locate(L"NotNow.Mixer") != nullptr; }), "volume mixer window appears");
    check(IsWindowVisible(locate(L"NotNow.Mixer")), "volume mixer window is visible");
    PostMessageW(locate(L"NotNow.Mixer"), WM_CLOSE, 0, 0);
    check(until([] { return WaitForSingleObject(child.hProcess, 0) == WAIT_OBJECT_0; }),
          "volume mixer leaves no background process after close");
    CloseHandle(child.hProcess);
    CloseHandle(child.hThread);
    child = {};
    for (auto option : {L"--network", L"--power"}) {
        cmd = L"\"" + controlExe + L"\" " + option + L" --config \"" + config + L"\"";
        check(CreateProcessW(controlExe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, root.c_str(), &si,
                             &child) != 0,
              "native system control starts without Explorer");
        check(until([] { return locate(L"NotNow.Control") && GetPropW(locate(L"NotNow.Control"), L"NotNow.Control.Items"); }),
              "system flyout UI ready");
        auto systemWindow = locate(L"NotNow.Control");
        if (!wcscmp(option, L"--network"))
            check(GetPropW(systemWindow, L"NotNow.Control.Status") != nullptr, "network adapters or explicit error are listed");
        else
            check((INT_PTR)GetPropW(systemWindow, L"NotNow.Control.Items") >= 6,
                  "power actions and settings link exist; no power action invoked in tests");
        check(!(GetWindowLongW(systemWindow, GWL_STYLE) & WS_CAPTION), "system flyout is a borderless popup");
        PostMessageW(systemWindow, WM_CLOSE, 0, 0);
        check(until([] { return WaitForSingleObject(child.hProcess, 0) == WAIT_OBJECT_0; }),
              "system control leaves no background process after close");
        CloseHandle(child.hProcess);
        CloseHandle(child.hThread);
        child = {};
    }
    auto appHelper = root + L"\\NotNowApps.exe",
         appIndex = root + L"\\store-fixture-" + std::to_wstring(GetCurrentProcessId()) + L".ini";
    cmd = L"\"" + appHelper + L"\" --index \"" + appIndex + L"\"";
    check(CreateProcessW(appHelper.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, root.c_str(), &si,
                         &child) != 0,
          "Store index helper starts without Explorer");
    check(until([] { return WaitForSingleObject(child.hProcess, 0) == WAIT_OBJECT_0; }, 30000),
          "Store index helper completes and exits");
    DWORD indexExit = 99;
    GetExitCodeProcess(child.hProcess, &indexExit);
    check(indexExit == 0, "Store index enumeration succeeded");
    auto indexedCount = number(appIndex.c_str(), L"index", L"count", -1, -1, 2048);
    check(indexedCount >= 0, "Store index schema is readable");
    for (int i = 0; i < indexedCount; ++i) {
        auto section = L"app:" + std::to_wstring(i);
        check(store::validId(ini(appIndex.c_str(), section.c_str(), L"id")), "indexed Store application ID is valid");
    }
    std::cout << "Store applications indexed: " << indexedCount << std::endl;
    DeleteFileW(appIndex.c_str());
    CloseHandle(child.hProcess);
    CloseHandle(child.hThread);
    child = {};
    cmd = L"\"" + exe + L"\" --config \"" + config + L"\"";
    check(CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, root.c_str(), &si, &child) != 0,
          "shutdown-with-stalled-window shell starts");
    check(until([] { return locate(L"NotNow.Windows"); }), "shutdown fixture shell ready");
    host = locate(L"NotNow.Controller");
    ThreadFixture frozenOnExit{CreateEventW(nullptr, TRUE, FALSE, nullptr), nullptr};
    DWORD frozenId = 0;
    auto frozenThread = CreateThread(nullptr, 0, foreignWindow, &frozenOnExit, 0, &frozenId);
    check(frozenThread && WaitForSingleObject(frozenOnExit.ready, 3000) == WAIT_OBJECT_0,
          "shutdown fixture window thread created");
    check(until([&] { return GetPropW(frozenOnExit.window, L"NotNow.Managed"); }), "shutdown fixture window managed");
    PostMessageW(host, EV_COMMAND, Workspace + 1, 0);
    check(until([&] { return !IsWindowVisible(frozenOnExit.window); }),
          "shutdown fixture window hidden on another workspace");
    check(SuspendThread(frozenThread) != DWORD(-1), "freeze hidden foreign window before shell exit");
    PostMessageW(host, WM_CLOSE, 0, 0);
    check(until([] { return WaitForSingleObject(child.hProcess, 0) == WAIT_OBJECT_0; }, 3000),
          "shell clean exit does not wait for frozen foreign window");
    DWORD cleanExit = 99;
    GetExitCodeProcess(child.hProcess, &cleanExit);
    check(cleanExit == 0, "stalled foreign window does not require watchdog kill for shell exit");
    ResumeThread(frozenThread);
    check(until([&] {
              return IsWindowVisible(frozenOnExit.window) && !GetPropW(frozenOnExit.window, L"NotNow.Managed");
          }),
          "queued restoration becomes visible when foreign window responds");
    PostThreadMessageW(frozenId, WM_QUIT, 0, 0);
    check(WaitForSingleObject(frozenThread, 3000) == WAIT_OBJECT_0, "shutdown fixture window thread cleaned up");
    CloseHandle(frozenThread);
    CloseHandle(frozenOnExit.ready);
    CloseHandle(child.hProcess);
    CloseHandle(child.hThread);
    child = {};
    check(until([] { return !locate(L"NotNow.Recovery"); }),
          "previous recovery process releases emergency shortcut before repeated cycles");
    for (auto module : {L"windows", L"panel", L"launcher", L"tray"})
        WritePrivateProfileStringW(L"modules", module, L"1", config.c_str());
    for (int cycle = 0; cycle < 4; ++cycle) {
        auto fixtureWindow =
            CreateWindowExW(0, L"NotNow.Fixture", L"Repeated lifecycle fixture", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                            130 + cycle * 10, 150, 440, 330, nullptr, nullptr, wc.hInstance, nullptr);
        RECT originalRect;
        GetWindowRect(fixtureWindow, &originalRect);
        check(fixtureWindow != nullptr, "lifecycle fixture window created");
        cmd = L"\"" + exe + L"\" --config \"" + config + L"\"";
        check(CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, root.c_str(), &si, &child) !=
                  0,
              "repeated lifecycle shell starts");
        check(until(
                  [&] {
                      return locate(L"NotNow.Controller") && GetPropW(fixtureWindow, L"NotNow.Managed") &&
                             locate(L"NotNow.Recovery");
                  },
                  45000),
              "repeated lifecycle modules and recovery ready");
        host = locate(L"NotNow.Controller");
        DWORD watcherPid = 0;
        GetWindowThreadProcessId(locate(L"NotNow.Recovery"), &watcherPid);
        auto watcher = OpenProcess(SYNCHRONIZE, FALSE, watcherPid);
        check(watcher != nullptr, "repeated lifecycle watcher process tracked");
        PostMessageW(host, EV_COMMAND, Workspace + 1, 0);
        check(until([&] { return !IsWindowVisible(fixtureWindow); }),
              "repeated lifecycle workspace hides owned fixture");
        PostMessageW(host, WM_CLOSE, 0, 0);
        check(until([] { return WaitForSingleObject(child.hProcess, 0) == WAIT_OBJECT_0; }),
              "repeated lifecycle core exits cleanly");
        DWORD exitCode = 99;
        GetExitCodeProcess(child.hProcess, &exitCode);
        check(exitCode == 0, "repeated lifecycle exit does not require watchdog termination");
        check(until([&] {
                  RECT r;
                  GetWindowRect(fixtureWindow, &r);
                  return IsWindowVisible(fixtureWindow) && !GetPropW(fixtureWindow, L"NotNow.Managed") &&
                         !GetPropW(fixtureWindow, L"NotNow.Hidden") && EqualRect(&r, &originalRect);
              }),
              "repeated lifecycle restores visibility geometry and ownership");
        check(until([&] { return WaitForSingleObject(watcher, 0) == WAIT_OBJECT_0; }),
              "repeated lifecycle leaves no watcher process");
        check(!locate(L"NotNow.Controller") && !locate(L"NotNow.Panel") && !locate(L"Shell_TrayWnd") &&
                  !locate(L"NotNow.Launcher") && !locate(L"NotNow.SettingsHost"),
              "repeated lifecycle leaves no module windows");
        CloseHandle(watcher);
        CloseHandle(child.hProcess);
        CloseHandle(child.hThread);
        child = {};
        DestroyWindow(fixtureWindow);
    }
    auto workerRoot = root + L"\\store-worker-test-" + std::to_wstring(GetCurrentProcessId());
    check(CreateDirectoryW(workerRoot.c_str(), nullptr) != 0, "stalled Store worker fixture directory created");
    for (auto file : {L"NotNow.exe", L"launcher.dll"})
        check(CopyFileW((root + L"\\" + file).c_str(), (workerRoot + L"\\" + file).c_str(), TRUE) != 0,
              "stalled worker fixture runtime copied");
    wchar_t testExecutable[32768];
    GetModuleFileNameW(nullptr, testExecutable, 32768);
    check(CopyFileW(testExecutable, (workerRoot + L"\\NotNowApps.exe").c_str(), TRUE) != 0,
          "controlled stalled Store helper installed in test fixture only");
    auto workerConfig = workerRoot + L"\\notnow.ini";
    for (auto module : {L"windows", L"panel", L"tray"})
        WritePrivateProfileStringW(L"modules", module, L"0", workerConfig.c_str());
    WritePrivateProfileStringW(L"modules", L"launcher", L"1", workerConfig.c_str());
    WritePrivateProfileStringW(L"launcher", L"storeApps", L"1", workerConfig.c_str());
    WritePrivateProfileStringW(L"recovery", L"explorerOnCrash", L"0", workerConfig.c_str());
    WritePrivateProfileStringW(L"keys", L"emergency", L"Ctrl+Alt+Shift+F12", workerConfig.c_str());
    auto workerExe = workerRoot + L"\\NotNow.exe";
    cmd = L"\"" + workerExe + L"\" --config \"" + workerConfig + L"\"";
    check(CreateProcessW(workerExe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, workerRoot.c_str(), &si,
                         &child) != 0,
          "stalled worker test shell starts");
    check(until([] { return locate(L"NotNow.Launcher") != nullptr; }, 45000), "stalled worker launcher ready");
    host = locate(L"NotNow.Controller");
    auto findWorker = [&]() -> HANDLE {
        auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE) return nullptr;
        PROCESSENTRY32W entry{sizeof(entry)};
        HANDLE process = nullptr;
        if (Process32FirstW(snapshot, &entry)) do {
                if (entry.th32ParentProcessID == child.dwProcessId && !_wcsicmp(entry.szExeFile, L"NotNowApps.exe")) {
                    process = OpenProcess(SYNCHRONIZE, FALSE, entry.th32ProcessID);
                    break;
                }
            } while (Process32NextW(snapshot, &entry));
        CloseHandle(snapshot);
        return process;
    };
    HANDLE stalledWorker = nullptr;
    auto startWorker = [&] {
        PostMessageW(host, EV_COMMAND, Launch, 0);
        return until([&] {
            if (stalledWorker) return true;
            stalledWorker = findWorker();
            return stalledWorker != nullptr;
        });
    };
    check(startWorker(), "launcher starts controlled indefinitely stalled index helper");
    SendMessageW(GetDlgItem(locate(L"NotNow.Launcher"), 1), WM_KEYDOWN, VK_F5, 0);
    check(until([&] { return WaitForSingleObject(stalledWorker, 0) == WAIT_OBJECT_0; }),
          "F5 terminates previous stalled Store helper");
    CloseHandle(stalledWorker);
    stalledWorker = nullptr;
    check(until([&] {
              stalledWorker = findWorker();
              return stalledWorker != nullptr;
          }),
          "F5 starts replacement helper after cancelling old worker");
    WritePrivateProfileStringW(L"modules", L"launcher", L"0", workerConfig.c_str());
    PostMessageW(host, EV_COMMAND, ReloadConfig, 0);
    check(until([&] {
              return WaitForSingleObject(stalledWorker, 0) == WAIT_OBJECT_0 &&
                     !hasModule(child.dwProcessId, L"launcher.dll");
          }),
          "disabling launcher kills stalled helper and unloads module");
    CloseHandle(stalledWorker);
    stalledWorker = nullptr;
    WritePrivateProfileStringW(L"modules", L"launcher", L"1", workerConfig.c_str());
    PostMessageW(host, EV_COMMAND, ReloadConfig, 0);
    check(until([] { return locate(L"NotNow.Launcher") != nullptr; }),
          "launcher reenabled after stalled helper cancellation");
    check(startWorker(), "reenabled launcher starts new stalled worker");
    check(TerminateProcess(child.hProcess, 99) != 0 && WaitForSingleObject(child.hProcess, 3000) == WAIT_OBJECT_0,
          "simulate core crash while index worker is stalled");
    check(until([&] { return WaitForSingleObject(stalledWorker, 0) == WAIT_OBJECT_0; }),
          "job closure kills stalled Store helper after core crash");
    CloseHandle(stalledWorker);
    check(until([] { return !locate(L"NotNow.Recovery"); }), "stalled worker test leaves no recovery process");
    CloseHandle(child.hProcess);
    CloseHandle(child.hThread);
    child = {};
    for (auto file : {L"NotNow.exe", L"launcher.dll", L"NotNowApps.exe", L"notnow.ini", L"notnow.ini.log"}) {
        auto path = workerRoot + L"\\" + file;
        check(until([&] {
                  return DeleteFileW(path.c_str()) || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES;
              }),
              "terminated worker fixture binary or configuration released and removed");
    }
    check(RemoveDirectoryW(workerRoot.c_str()) != 0, "stalled worker fixture cleaned without orphan cache files");
    auto sessionRoot = root + L"\\session entry test " + std::to_wstring(GetCurrentProcessId());
    check(CreateDirectoryW(sessionRoot.c_str(), nullptr) != 0,
          "session entrypoint fixture directory with spaces created");
    for (auto file : {L"NotNow.exe", L"NotNowSession.exe"})
        check(CopyFileW((root + L"\\" + file).c_str(), (sessionRoot + L"\\" + file).c_str(), TRUE) != 0,
              "session entrypoint fixture binary copied");
    auto sessionConfig = sessionRoot + L"\\notnow.ini";
    for (auto module : {L"windows", L"panel", L"launcher", L"tray"})
        WritePrivateProfileStringW(L"modules", module, L"0", sessionConfig.c_str());
    WritePrivateProfileStringW(L"recovery", L"explorerOnCrash", L"0", sessionConfig.c_str());
    WritePrivateProfileStringW(L"keys", L"emergency", L"Ctrl+Alt+Shift+F12", sessionConfig.c_str());
    auto sessionExe = sessionRoot + L"\\NotNowSession.exe";
    cmd = L"\"" + sessionExe + L"\"";
    check(CreateProcessW(sessionExe.c_str(), nullptr, nullptr, nullptr, FALSE, 0, nullptr, root.c_str(), &si, &child) !=
              0,
          "policy-style executable filename starts session without a command line or Explorer");
    check(until([] { return locate(L"NotNow.Controller") && locate(L"NotNow.Recovery"); }),
          "session entrypoint launches core and independent recovery");
    host = locate(L"NotNow.Controller");
    DWORD sessionCorePid = 0, sessionWatcherPid = 0;
    GetWindowThreadProcessId(host, &sessionCorePid);
    GetWindowThreadProcessId(locate(L"NotNow.Recovery"), &sessionWatcherPid);
    auto sessionCore = OpenProcess(SYNCHRONIZE, FALSE, sessionCorePid),
         sessionWatcher = OpenProcess(SYNCHRONIZE, FALSE, sessionWatcherPid);
    check(sessionCore && sessionWatcher, "session core and watcher process lifetimes tracked");
    check(until([] { return WaitForSingleObject(child.hProcess, 0) == WAIT_OBJECT_0; }),
          "session entrypoint exits after startup without remaining resident");
    DWORD sessionExit = 99;
    GetExitCodeProcess(child.hProcess, &sessionExit);
    check(sessionExit == 0, "session entrypoint reports successful startup");
    DWORD_PTR sessionReply = 0;
    check(WaitForSingleObject(sessionCore, 0) == WAIT_TIMEOUT &&
              SendMessageTimeoutW(host, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 1000, &sessionReply),
          "core remains responsive after session entrypoint exits");
    WIN32_FILE_ATTRIBUTE_DATA sessionLog{};
    check(GetFileAttributesExW((sessionRoot + L"\\session-start.log").c_str(), GetFileExInfoStandard, &sessionLog) &&
              sessionLog.nFileSizeLow > 0,
          "session startup writes persistent diagnostic evidence");
    PostMessageW(host, WM_CLOSE, 0, 0);
    check(until([&] {
              return WaitForSingleObject(sessionCore, 0) == WAIT_OBJECT_0 &&
                     WaitForSingleObject(sessionWatcher, 0) == WAIT_OBJECT_0;
          }),
          "session entrypoint fixture shuts down core and watcher cleanly");
    CloseHandle(sessionCore);
    CloseHandle(sessionWatcher);
    CloseHandle(child.hProcess);
    CloseHandle(child.hThread);
    child = {};
    for (auto file :
         {L"NotNow.exe", L"NotNowSession.exe", L"notnow.ini", L"notnow.ini.log", L"session-start.log"}) {
        auto path = sessionRoot + L"\\" + file;
        check(until([&] {
                  return DeleteFileW(path.c_str()) || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES;
              }),
              "session fixture file released and removed");
    }
    check(RemoveDirectoryW(sessionRoot.c_str()) != 0, "session entrypoint fixture fully removed");
    if (SUCCEEDED(accessibilityApartment)) CoUninitialize();
    SetThreadDesktop(original);
    CloseDesktop(desk);
    DeleteFileW(config.c_str());
    std::cout << count << " integration checks passed" << std::endl;
    return 0;
}
