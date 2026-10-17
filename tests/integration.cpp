#include "../src/common.hpp"
#include "../src/files_model.hpp"
#include "../src/store_apps.hpp"
#include <commctrl.h>
#include <tlhelp32.h>
#include <iostream>
#include <functional>
#include <wct.h>
#include <imm.h>
static int count = 0;
static UINT callbackEvent = 0;
static PROCESS_INFORMATION child{};
static HDESK desk = nullptr, original = nullptr;
static LRESULT CALLBACK fixture(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (m == WM_APP + 50) {
        callbackEvent = LOWORD(b);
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
    f->window = CreateWindowExW(0, L"AetherUI.Fixture", L"Unresponsive fixture", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 80,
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
int wmain(int argc, wchar_t** argv) {
    // Copied under the helper filename by the lifecycle test. It deliberately
    // never finishes indexing so cancellation and job cleanup are observable.
    if (argc >= 3 && !wcscmp(argv[1], L"--index")) {
        Sleep(INFINITE);
        return 0;
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (argc < 2) return 2;
    std::wstring exe = argv[1], root = exe.substr(0, exe.find_last_of(L"\\/"));
    auto config = root + L"\\integration.ini";
    for (auto name : {L"windows", L"panel", L"launcher", L"tray"})
        WritePrivateProfileStringW(L"modules", name, L"1", config.c_str());
    WritePrivateProfileStringW(L"recovery", L"explorerOnCrash", L"0", config.c_str());
    WritePrivateProfileStringW(L"keys", L"emergency", L"Ctrl+Alt+Shift+F12", config.c_str());
    WritePrivateProfileStringW(L"windows", L"floatClasses", L"", config.c_str());
    original = GetThreadDesktop(GetCurrentThreadId());
    std::wstring name = L"AetherUI.Tests." + std::to_wstring(GetCurrentProcessId());
    desk = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    check(desk != nullptr, "isolated desktop created");
    check(SetThreadDesktop(desk) != 0, "test thread attached to isolated desktop");
    check(ImmDisableIME((DWORD)-1) != 0, "non-text fixture process does not hold shared IME locks");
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
                  return locate(L"AetherUI.Controller") && locate(L"AetherUI.Windows") &&
                         locate(L"AetherUI.Launcher") && locate(L"Shell_TrayWnd");
              },
              45000),
          "all enabled module windows available");
    HWND host = locate(L"AetherUI.Controller");
    check(locate(L"AetherUI.Panel") != nullptr, "native panel created without Explorer");
    for (auto dll : {L"windows.dll", L"panel.dll", L"launcher.dll", L"tray.dll"})
        check(until([&] { return hasModule(child.dwProcessId, dll); }), "enabled module is loaded");
    WNDCLASSW wc{};
    wc.lpfnWndProc = fixture;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"AetherUI.Fixture";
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
    check(until([&] { return GetPropW(windows[0], L"AetherUI.Managed") != nullptr; }), "window discovery");
    check(until([&] {
              RECT a, b, c;
              GetWindowRect(windows[0], &a);
              GetWindowRect(windows[1], &b);
              GetWindowRect(windows[2], &c);
              return a.right - a.left > 400 && b.right - b.left > 400 && c.right - c.left > 400;
          }),
          "three fixtures automatically tiled");
    SendMessageW(host, EV_COMMAND, Workspace + 1, 0);
    check(until([&] {
              return !IsWindowVisible(windows[0]) && !IsWindowVisible(windows[1]) && !IsWindowVisible(windows[2]);
          }),
          "workspace switch hides previous windows");
    SendMessageW(host, EV_COMMAND, Workspace, 0);
    check(until([&] {
              return IsWindowVisible(windows[0]) && IsWindowVisible(windows[1]) && IsWindowVisible(windows[2]);
          }),
          "workspace switch restores windows");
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
    check(until([&] { return GetPropW(stalled.window, L"AetherUI.Managed") != nullptr; }),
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
    wcscpy(nid.szTip, L"AetherUI integration icon");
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
    wcscpy(nid.szTip, L"Changed");
    nid.uFlags = NIF_TIP;
    check(Shell_NotifyIconW(NIM_MODIFY, &nid) != 0, "tray icon modified");
    nid.uFlags = NIF_INFO;
    wcscpy(nid.szInfoTitle, L"Notification fixture");
    wcscpy(nid.szInfo, L"Native Unicode notification: Пример");
    callbackEvent = 0;
    check(Shell_NotifyIconW(NIM_MODIFY, &nid) != 0, "real Shell_NotifyIcon notification accepted");
    check(until([] { return callbackEvent == NIN_BALLOONSHOW && IsWindowVisible(locate(L"AetherUI.Notification")); }),
          "notification displays and reports BALLOONSHOW");
    auto balloon = locate(L"AetherUI.Notification");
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
    check(!IsWindowVisible(balloon), "realtime notification discarded instead of displayed late");
    nid.uFlags = NIF_INFO;
    callbackEvent = 0;
    check(Shell_NotifyIconW(NIM_MODIFY, &nid) != 0, "delete fixture notification accepted");
    check(until([] { return callbackEvent == NIN_BALLOONSHOW; }), "delete fixture notification visible");
    check(Shell_NotifyIconW(NIM_DELETE, &nid) != 0, "tray icon deleted");
    check(!IsWindowVisible(tray), "empty tray consumes no visible area");
    check(!IsWindowVisible(balloon), "deleting tray icon removes its pending notifications");
    PostMessageW(host, EV_COMMAND, Workspace + 1, 0);
    check(until([&] { return !IsWindowVisible(windows[0]); }), "workspace prepared for live settings test");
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
              auto launcher = locate(L"AetherUI.Launcher");
              return launcher && IsWindowVisible(launcher) && GetPropW(launcher, L"AetherUI.SettingsMode");
          }), "settings CLI opens preferences inside launcher");
    auto settings = locate(L"AetherUI.Launcher");
    check(!locate(L"AetherUI.Settings") && !hasModule(child.dwProcessId, L"settings.dll"),
          "settings have no separate native window or DLL");
    auto settingsKey = [&](UINT key) { SendMessageW(settings, WM_KEYDOWN, key, 0); };
    auto settingsText = [&](const wchar_t* value) {
        for (auto character = value; *character; ++character) SendMessageW(settings, WM_CHAR, *character, 0);
    };
    settingsKey(VK_DOWN);
    settingsKey(VK_RETURN);
    check((UINT_PTR)GetPropW(settings, L"AetherUI.SettingsPage") == 3, "keyboard enters Windows preferences section");
    settingsKey(VK_DOWN);
    settingsKey(VK_RETURN);
    settingsText(L"12");
    settingsKey(VK_RETURN);
    check(until([&] { return ini(config.c_str(), L"windows", L"gap") == L"12"; }),
          "preferences debounce and persist a validated number");
    check(GetFileAttributesW((config + L".before-settings.bak").c_str()) != INVALID_FILE_ATTRIBUTES,
          "preferences create a configuration backup");
    check(IsWindowVisible(settings) && GetPropW(settings, L"AetherUI.SettingsMode"),
          "live reload preserves the open preferences page");
    settingsKey(VK_RETURN);
    settingsText(L"999");
    settingsKey(VK_RETURN);
    check(GetPropW(settings, L"AetherUI.SettingsInvalid") != nullptr, "invalid preference highlighted without a dialog");
    Sleep(350);
    pump();
    check(ini(config.c_str(), L"windows", L"gap") == L"12", "invalid preference never reaches the INI");
    auto lockedConfig = CreateFileW(config.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    check(lockedConfig != INVALID_HANDLE_VALUE, "configuration locked for rollback test");
    settingsKey(VK_RETURN);
    settingsText(L"13");
    settingsKey(VK_RETURN);
    check(until([&] { return !GetPropW(settings, L"AetherUI.SettingsPending") &&
                             GetPropW(settings, L"AetherUI.SettingsInvalid"); }),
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
    check(until([&] { return ini(config.c_str(), L"windows", L"gap") == L"15" && IsWindowVisible(settings) &&
                             !GetPropW(settings, L"AetherUI.SettingsMode"); }),
          "returning to results flushes pending changes without closing launcher");
    SendMessageW(host, EV_COMMAND, ShowSettings, 0);
    settingsKey(VK_DOWN);
    settingsKey(VK_RETURN);
    settingsKey(VK_DOWN);
    settingsKey(VK_RETURN);
    settingsText(L"99");
    settingsKey(VK_ESCAPE);
    Sleep(350);
    pump();
    check(!GetPropW(settings, L"AetherUI.SettingsMode") && ini(config.c_str(), L"windows", L"gap") == L"15",
          "Escape cancels an uncommitted edit and returns to application results");
    SendMessageW(host, EV_COMMAND, ShowSettings, 0);
    settingsKey(VK_TAB);
    settingsKey(VK_TAB);
    settingsKey(VK_TAB);
    check((UINT_PTR)GetPropW(settings, L"AetherUI.SettingsPage") == 4, "Tab switches preferences sections");
    settingsKey(VK_DOWN);
    auto originalLauncherKey = ini(config.c_str(), L"keys", L"launcher", L"Mod+Space");
    settingsKey(VK_RETURN);
    SendMessageW(settings, WM_APP + 79, VK_F12, MOD_CONTROL | MOD_ALT | MOD_SHIFT);
    check(GetPropW(settings, L"AetherUI.SettingsInvalid") != nullptr,
          "captured shortcut cannot collide with configured emergency shortcut");
    check(ini(config.c_str(), L"keys", L"launcher", L"Mod+Space") == originalLauncherKey,
          "shortcut conflict leaves live binding unchanged");
    settingsKey(VK_ESCAPE);
    check(!GetPropW(settings, L"AetherUI.SettingsMode") && IsWindowVisible(settings),
          "targeted Escape returns to application results");
    SendMessageW(GetDlgItem(settings, 1), WM_KEYDOWN, VK_ESCAPE, 0);
    check(until([&] { return !IsWindowVisible(settings); }), "second targeted Escape closes launcher");
    WritePrivateProfileStringW(L"appearance", L"panelPosition", L"bottom", config.c_str());
    SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
    check(until([&] {
              RECT r;
              auto panel = locate(L"AetherUI.Panel");
              GetWindowRect(panel, &r);
              MONITORINFO mi{sizeof(mi)};
              GetMonitorInfoW(MonitorFromWindow(panel, MONITOR_DEFAULTTONEAREST), &mi);
              return r.bottom == mi.rcMonitor.bottom;
          }),
          "panel moves to bottom without restarting shell");
    check(!IsWindowVisible(windows[0]) && GetPropW(windows[0], L"AetherUI.Managed"),
          "live settings preserve workspace ownership");
    PostMessageW(host, EV_COMMAND, Workspace, 0);
    check(until([&] { return IsWindowVisible(windows[0]); }), "workspace remains usable after live configuration");
    WritePrivateProfileStringW(L"modules", L"launcher", L"0", config.c_str());
    PostMessageW(host, EV_COMMAND, ReloadConfig, 0);
    check(until([&] { return !hasModule(child.dwProcessId, L"launcher.dll"); }),
          "live module disable unloads launcher DLL");
    check(GetPropW(windows[0], L"AetherUI.Managed") != nullptr, "unrelated module disable preserves managed windows");
    WritePrivateProfileStringW(L"modules", L"launcher", L"1", config.c_str());
    PostMessageW(host, EV_COMMAND, ReloadConfig, 0);
    check(until([&] { return hasModule(child.dwProcessId, L"launcher.dll") && locate(L"AetherUI.Launcher"); }),
          "live module enable loads launcher DLL");
    PostMessageW(host, EV_COMMAND, ShowSettings, 0);
    check(until([] { return GetPropW(locate(L"AetherUI.Launcher"), L"AetherUI.SettingsMode") != nullptr; }),
          "preferences reopen after launcher DLL reload");
    WritePrivateProfileStringW(L"modules", L"launcher", L"0", config.c_str());
    PostMessageW(host, EV_COMMAND, ReloadConfig, 0);
    check(until([&] { return !hasModule(child.dwProcessId, L"launcher.dll"); }),
          "open preferences safely unload with launcher");
    PostMessageW(host, EV_COMMAND, ShowSettings, 0);
    check(until([] { return GetPropW(locate(L"AetherUI.Launcher"), L"AetherUI.SettingsMode") != nullptr; }),
          "settings command loads launcher on demand when its module was disabled");
    WritePrivateProfileStringW(L"modules", L"launcher", L"1", config.c_str());
    SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
    PostMessageW(locate(L"AetherUI.Launcher"), WM_CLOSE, 0, 0);
    WritePrivateProfileStringW(L"rule:wrong", L"process", L"not-this-process.exe", config.c_str());
    WritePrivateProfileStringW(L"rule:wrong", L"workspace", L"3", config.c_str());
    WritePrivateProfileStringW(L"rule:fixture", L"process", L"integration-tests.exe", config.c_str());
    WritePrivateProfileStringW(L"rule:fixture", L"class", L"AetherUI.RuleFixture", config.c_str());
    WritePrivateProfileStringW(L"rule:fixture", L"workspace", L"2", config.c_str());
    WritePrivateProfileStringW(L"rule:fixture", L"floating", L"1", config.c_str());
    SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
    wc.lpszClassName = L"AetherUI.RuleFixture";
    RegisterClassW(&wc);
    auto ruleWindow = CreateWindowExW(0, wc.lpszClassName, L"Rule fixture", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100,
                                      420, 320, nullptr, nullptr, wc.hInstance, nullptr);
    check(until([&] { return GetPropW(ruleWindow, L"AetherUI.Managed") && !IsWindowVisible(ruleWindow); }),
          "process and class rule assigns workspace");
    PostMessageW(host, EV_COMMAND, Workspace + 1, 0);
    check(until([&] { return IsWindowVisible(ruleWindow); }), "rule-assigned window appears on destination workspace");
    RECT ruleRect;
    GetWindowRect(ruleWindow, &ruleRect);
    check(ruleRect.right - ruleRect.left == 420 && ruleRect.bottom - ruleRect.top == 320,
          "floating rule preserves window size");
    DestroyWindow(ruleWindow);
    wc.lpszClassName = L"AetherUI.Fixture";
    SendMessageW(host, EV_COMMAND, Workspace, 0);
    WritePrivateProfileStringW(L"applications", L"AetherUIRefreshFixture", L"action:sound", config.c_str());
    PostMessageW(host, EV_COMMAND, Launch, 0);
    check(until([] { return IsWindowVisible(locate(L"AetherUI.Launcher")) != 0; }), "launcher opens on command");
    auto launcher = locate(L"AetherUI.Launcher"), query = GetDlgItem(launcher, 1);
    SendMessageW(query, WM_SETTEXT, 0, (LPARAM)L"AetherUIRefreshFixture");
    WritePrivateProfileStringW(L"applications", L"AetherUIRefreshFixture", L"action:network", config.c_str());
    SendMessageW(query, WM_KEYDOWN, VK_F5, 0);
    check(controlText(query) == L"AetherUIRefreshFixture", "F5 reindex preserves current launcher query");
    PostMessageW(query, WM_KEYDOWN, VK_RETURN, 0);
    check(until([] {
              auto c = locate(L"AetherUI.Control");
              return c && GetDlgItem(c, 103) && !GetDlgItem(c, 100);
          }),
          "F5 replaces changed application target and executes new network action");
    auto closeLaunchedControl = [&] {
        auto c = locate(L"AetherUI.Control");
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
    SendMessageW(query, WM_SETTEXT, 0, (LPARAM)L"AetherUIRefreshFixture");
    SendMessageW(query, WM_KEYDOWN, VK_F5, 0);
    PostMessageW(query, WM_KEYDOWN, VK_RETURN, 0);
    check(until([] {
              auto c = locate(L"AetherUI.Control");
              return c && GetDlgItem(c, 103);
          }),
          "history disabled still permits normal application launch");
    check(closeLaunchedControl(), "history-disabled launched control exits cleanly");
    check(number(historyPath.c_str(), L"entry:0", L"uses", 0, 0, 999999) == 1 &&
              ini(historyPath.c_str(), L"entry:0", L"last") == historyStamp,
          "disabled history leaves existing usage and timestamp unchanged");
    WritePrivateProfileStringW(L"applications", L"AetherUIRefreshFixture", nullptr, config.c_str());
    WritePrivateProfileStringW(L"launcher", L"history", L"1", config.c_str());
    SendMessageW(launcher, WM_CLOSE, 0, 0);
    DeleteFileW(historyPath.c_str());
    PostMessageW(host, WM_CLOSE, 0, 0);
    check(until([] { return WaitForSingleObject(child.hProcess, 0) == WAIT_OBJECT_0; }), "clean shell shutdown");
    for (size_t i = 0; i < windows.size(); ++i) {
        RECT r;
        GetWindowRect(windows[i], &r);
        check(IsWindowVisible(windows[i]) && !GetPropW(windows[i], L"AetherUI.Managed"),
              "window restored and recovery properties cleared");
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
    check(until([] { return locate(L"AetherUI.Controller") != nullptr; }), "minimal core ready");
    Sleep(200);
    for (auto dll : {L"windows.dll", L"panel.dll", L"launcher.dll", L"tray.dll"})
        check(!hasModule(child.dwProcessId, dll), "disabled module absent from process memory");
    PostMessageW(locate(L"AetherUI.Controller"), WM_CLOSE, 0, 0);
    check(until([] { return WaitForSingleObject(child.hProcess, 0) == WAIT_OBJECT_0; }), "minimal core shuts down");
    CloseHandle(child.hProcess);
    CloseHandle(child.hThread);
    child = {};
    WritePrivateProfileStringW(L"modules", L"windows", L"1", config.c_str());
    cmd = L"\"" + exe + L"\" --config \"" + config + L"\"";
    check(CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, root.c_str(), &si, &child) != 0,
          "recovery fixture shell starts");
    check(until([] { return locate(L"AetherUI.Windows") != nullptr; }), "recovery shell ready");
    auto recovery = CreateWindowExW(0, wc.lpszClassName, L"Crash recovery fixture", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                    150, 150, 500, 350, nullptr, nullptr, wc.hInstance, nullptr);
    RECT recoveryBefore;
    GetWindowRect(recovery, &recoveryBefore);
    host = locate(L"AetherUI.Controller");
    PostMessageW(host, EV_REFRESH, 0, 0);
    check(until([&] { return GetPropW(recovery, L"AetherUI.Managed") != nullptr; }), "recovery fixture managed");
    PostMessageW(host, EV_COMMAND, Workspace + 1, 0);
    check(until([&] { return !IsWindowVisible(recovery); }), "recovery fixture hidden on other workspace");
    check(TerminateProcess(child.hProcess, 99) != 0, "simulate shell crash in isolated desktop");
    check(until([&] { return IsWindowVisible(recovery) && !GetPropW(recovery, L"AetherUI.Managed"); }),
          "watchdog restores hidden window after crash");
    RECT recovered;
    GetWindowRect(recovery, &recovered);
    check(EqualRect(&recovered, &recoveryBefore) != 0, "watchdog restores original geometry after crash");
    DestroyWindow(recovery);
    CloseHandle(child.hProcess);
    CloseHandle(child.hThread);
    child = {};
    WritePrivateProfileStringW(L"recovery", L"hangTimeoutSeconds", L"5", config.c_str());
    for (bool emergency : {false, true}) {
        cmd = L"\"" + exe + L"\" --config \"" + config + L"\"";
        check(CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, root.c_str(), &si, &child) !=
                  0,
              "hang recovery shell started");
        check(until([] { return locate(L"AetherUI.Windows") && locate(L"AetherUI.Recovery"); }),
              "independent recovery window ready");
        host = locate(L"AetherUI.Controller");
        auto victim = CreateWindowExW(0, wc.lpszClassName, L"Hang recovery fixture", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                      160, 160, 500, 350, nullptr, nullptr, wc.hInstance, nullptr);
        PostMessageW(host, EV_REFRESH, 0, 0);
        check(until([&] { return GetPropW(victim, L"AetherUI.Managed") != nullptr; }), "hang recovery fixture managed");
        PostMessageW(host, EV_COMMAND, Workspace + 1, 0);
        check(until([&] { return !IsWindowVisible(victim); }), "hang recovery fixture hidden");
        check(SuspendThread(child.hThread) != DWORD(-1), "freeze shell UI thread");
        if (emergency) PostMessageW(locate(L"AetherUI.Recovery"), WM_HOTKEY, 1, 0);
        check(until([&] { return WaitForSingleObject(child.hProcess, 0) == WAIT_OBJECT_0; }, 12000),
              emergency ? "independent emergency handler terminates frozen shell"
                        : "watchdog terminates unresponsive shell");
        check(until([&] { return IsWindowVisible(victim) && !GetPropW(victim, L"AetherUI.Managed"); }),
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
    auto fileExe = root + L"\\AetherUIFiles.exe";
    cmd = L"\"" + fileExe + L"\" --config \"" + config + L"\" \"" + fileRoot + L"\"";
    check(CreateProcessW(fileExe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, root.c_str(), &si, &child) !=
              0,
          "standalone native file browser starts without Explorer");
    check(until([] { return locate(L"AetherUI.Files") && GetDlgItem(locate(L"AetherUI.Files"), 11); }),
          "file browser native list is ready");
    auto browser = locate(L"AetherUI.Files");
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
    PostMessageW(browser, WM_CLOSE, 0, 0);
    check(until([] { return WaitForSingleObject(child.hProcess, 0) == WAIT_OBJECT_0; }),
          "file browser exits independently");
    CloseHandle(child.hProcess);
    CloseHandle(child.hThread);
    child = {};
    auto copyDestination = fileRoot + L"\\Копия", moveDestination = fileRoot + L"\\Перемещено";
    DWORD fileError = 0;
    check(files::createFolder(fileRoot, L"Копия", fileError) && files::createFolder(fileRoot, L"Перемещено", fileError),
          "transfer destinations created in isolated fixture");
    const char payload[] = "AetherUI transfer fixture\r\n0123456789";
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
    auto controlExe = root + L"\\AetherUIControl.exe";
    auto mixerExe = root + L"\\AetherUIMixer.exe";
    cmd = L"\"" + mixerExe + L"\" --config \"" + config + L"\"";
    check(CreateProcessW(mixerExe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, root.c_str(), &si, &child) != 0,
          "volume mixer starts without Explorer");
    check(until([] { return locate(L"AetherUI.Mixer") != nullptr; }), "volume mixer window appears");
    check(IsWindowVisible(locate(L"AetherUI.Mixer")), "volume mixer window is visible");
    PostMessageW(locate(L"AetherUI.Mixer"), WM_CLOSE, 0, 0);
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
        check(until([] { return locate(L"AetherUI.Control") && GetDlgItem(locate(L"AetherUI.Control"), 103); }),
              "native system control UI ready");
        auto systemWindow = locate(L"AetherUI.Control");
        if (!wcscmp(option, L"--network"))
            check(until([&] { return !controlText(GetDlgItem(systemWindow, 10)).empty(); }),
                  "network state or explicit error is displayed");
        else
            check(GetDlgItem(systemWindow, 110) && GetDlgItem(systemWindow, 111) && GetDlgItem(systemWindow, 112) &&
                      GetDlgItem(systemWindow, 113),
                  "power controls exist; no power action invoked in tests");
        PostMessageW(systemWindow, WM_CLOSE, 0, 0);
        check(until([] { return WaitForSingleObject(child.hProcess, 0) == WAIT_OBJECT_0; }),
              "system control leaves no background process after close");
        CloseHandle(child.hProcess);
        CloseHandle(child.hThread);
        child = {};
    }
    auto appHelper = root + L"\\AetherUIApps.exe",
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
    check(until([] { return locate(L"AetherUI.Windows"); }), "shutdown fixture shell ready");
    host = locate(L"AetherUI.Controller");
    ThreadFixture frozenOnExit{CreateEventW(nullptr, TRUE, FALSE, nullptr), nullptr};
    DWORD frozenId = 0;
    auto frozenThread = CreateThread(nullptr, 0, foreignWindow, &frozenOnExit, 0, &frozenId);
    check(frozenThread && WaitForSingleObject(frozenOnExit.ready, 3000) == WAIT_OBJECT_0,
          "shutdown fixture window thread created");
    check(until([&] { return GetPropW(frozenOnExit.window, L"AetherUI.Managed"); }), "shutdown fixture window managed");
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
              return IsWindowVisible(frozenOnExit.window) && !GetPropW(frozenOnExit.window, L"AetherUI.Managed");
          }),
          "queued restoration becomes visible when foreign window responds");
    PostThreadMessageW(frozenId, WM_QUIT, 0, 0);
    check(WaitForSingleObject(frozenThread, 3000) == WAIT_OBJECT_0, "shutdown fixture window thread cleaned up");
    CloseHandle(frozenThread);
    CloseHandle(frozenOnExit.ready);
    CloseHandle(child.hProcess);
    CloseHandle(child.hThread);
    child = {};
    check(until([] { return !locate(L"AetherUI.Recovery"); }),
          "previous recovery process releases emergency shortcut before repeated cycles");
    for (auto module : {L"windows", L"panel", L"launcher", L"tray"})
        WritePrivateProfileStringW(L"modules", module, L"1", config.c_str());
    for (int cycle = 0; cycle < 4; ++cycle) {
        auto fixtureWindow =
            CreateWindowExW(0, L"AetherUI.Fixture", L"Repeated lifecycle fixture", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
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
                      return locate(L"AetherUI.Controller") && GetPropW(fixtureWindow, L"AetherUI.Managed") &&
                             locate(L"AetherUI.Recovery");
                  },
                  45000),
              "repeated lifecycle modules and recovery ready");
        host = locate(L"AetherUI.Controller");
        DWORD watcherPid = 0;
        GetWindowThreadProcessId(locate(L"AetherUI.Recovery"), &watcherPid);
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
                  return IsWindowVisible(fixtureWindow) && !GetPropW(fixtureWindow, L"AetherUI.Managed") &&
                         !GetPropW(fixtureWindow, L"AetherUI.Hidden") && EqualRect(&r, &originalRect);
              }),
              "repeated lifecycle restores visibility geometry and ownership");
        check(until([&] { return WaitForSingleObject(watcher, 0) == WAIT_OBJECT_0; }),
              "repeated lifecycle leaves no watcher process");
        check(!locate(L"AetherUI.Controller") && !locate(L"AetherUI.Panel") && !locate(L"Shell_TrayWnd") &&
                  !locate(L"AetherUI.Launcher") && !locate(L"AetherUI.SettingsHost"),
              "repeated lifecycle leaves no module windows");
        CloseHandle(watcher);
        CloseHandle(child.hProcess);
        CloseHandle(child.hThread);
        child = {};
        DestroyWindow(fixtureWindow);
    }
    auto workerRoot = root + L"\\store-worker-test-" + std::to_wstring(GetCurrentProcessId());
    check(CreateDirectoryW(workerRoot.c_str(), nullptr) != 0, "stalled Store worker fixture directory created");
    for (auto file : {L"AetherUI.exe", L"launcher.dll"})
        check(CopyFileW((root + L"\\" + file).c_str(), (workerRoot + L"\\" + file).c_str(), TRUE) != 0,
              "stalled worker fixture runtime copied");
    wchar_t testExecutable[32768];
    GetModuleFileNameW(nullptr, testExecutable, 32768);
    check(CopyFileW(testExecutable, (workerRoot + L"\\AetherUIApps.exe").c_str(), TRUE) != 0,
          "controlled stalled Store helper installed in test fixture only");
    auto workerConfig = workerRoot + L"\\aetherui.ini";
    for (auto module : {L"windows", L"panel", L"tray"})
        WritePrivateProfileStringW(L"modules", module, L"0", workerConfig.c_str());
    WritePrivateProfileStringW(L"modules", L"launcher", L"1", workerConfig.c_str());
    WritePrivateProfileStringW(L"launcher", L"storeApps", L"1", workerConfig.c_str());
    WritePrivateProfileStringW(L"recovery", L"explorerOnCrash", L"0", workerConfig.c_str());
    WritePrivateProfileStringW(L"keys", L"emergency", L"Ctrl+Alt+Shift+F12", workerConfig.c_str());
    auto workerExe = workerRoot + L"\\AetherUI.exe";
    cmd = L"\"" + workerExe + L"\" --config \"" + workerConfig + L"\"";
    check(CreateProcessW(workerExe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, workerRoot.c_str(), &si,
                         &child) != 0,
          "stalled worker test shell starts");
    check(until([] { return locate(L"AetherUI.Launcher") != nullptr; }, 45000), "stalled worker launcher ready");
    host = locate(L"AetherUI.Controller");
    auto findWorker = [&]() -> HANDLE {
        auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE) return nullptr;
        PROCESSENTRY32W entry{sizeof(entry)};
        HANDLE process = nullptr;
        if (Process32FirstW(snapshot, &entry)) do {
                if (entry.th32ParentProcessID == child.dwProcessId && !_wcsicmp(entry.szExeFile, L"AetherUIApps.exe")) {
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
    SendMessageW(GetDlgItem(locate(L"AetherUI.Launcher"), 1), WM_KEYDOWN, VK_F5, 0);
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
    check(until([] { return locate(L"AetherUI.Launcher") != nullptr; }),
          "launcher reenabled after stalled helper cancellation");
    check(startWorker(), "reenabled launcher starts new stalled worker");
    check(TerminateProcess(child.hProcess, 99) != 0 && WaitForSingleObject(child.hProcess, 3000) == WAIT_OBJECT_0,
          "simulate core crash while index worker is stalled");
    check(until([&] { return WaitForSingleObject(stalledWorker, 0) == WAIT_OBJECT_0; }),
          "job closure kills stalled Store helper after core crash");
    CloseHandle(stalledWorker);
    check(until([] { return !locate(L"AetherUI.Recovery"); }), "stalled worker test leaves no recovery process");
    CloseHandle(child.hProcess);
    CloseHandle(child.hThread);
    child = {};
    for (auto file : {L"AetherUI.exe", L"launcher.dll", L"AetherUIApps.exe", L"aetherui.ini", L"aetherui.ini.log"}) {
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
    for (auto file : {L"AetherUI.exe", L"AetherUISession.exe"})
        check(CopyFileW((root + L"\\" + file).c_str(), (sessionRoot + L"\\" + file).c_str(), TRUE) != 0,
              "session entrypoint fixture binary copied");
    auto sessionConfig = sessionRoot + L"\\aetherui.ini";
    for (auto module : {L"windows", L"panel", L"launcher", L"tray"})
        WritePrivateProfileStringW(L"modules", module, L"0", sessionConfig.c_str());
    WritePrivateProfileStringW(L"recovery", L"explorerOnCrash", L"0", sessionConfig.c_str());
    WritePrivateProfileStringW(L"keys", L"emergency", L"Ctrl+Alt+Shift+F12", sessionConfig.c_str());
    auto sessionExe = sessionRoot + L"\\AetherUISession.exe";
    cmd = L"\"" + sessionExe + L"\"";
    check(CreateProcessW(sessionExe.c_str(), nullptr, nullptr, nullptr, FALSE, 0, nullptr, root.c_str(), &si, &child) !=
              0,
          "policy-style executable filename starts session without a command line or Explorer");
    check(until([] { return locate(L"AetherUI.Controller") && locate(L"AetherUI.Recovery"); }),
          "session entrypoint launches core and independent recovery");
    host = locate(L"AetherUI.Controller");
    DWORD sessionCorePid = 0, sessionWatcherPid = 0;
    GetWindowThreadProcessId(host, &sessionCorePid);
    GetWindowThreadProcessId(locate(L"AetherUI.Recovery"), &sessionWatcherPid);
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
         {L"AetherUI.exe", L"AetherUISession.exe", L"aetherui.ini", L"aetherui.ini.log", L"session-start.log"}) {
        auto path = sessionRoot + L"\\" + file;
        check(until([&] {
                  return DeleteFileW(path.c_str()) || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES;
              }),
              "session fixture file released and removed");
    }
    check(RemoveDirectoryW(sessionRoot.c_str()) != 0, "session entrypoint fixture fully removed");
    SetThreadDesktop(original);
    CloseDesktop(desk);
    DeleteFileW(config.c_str());
    std::cout << count << " integration checks passed" << std::endl;
    return 0;
}
