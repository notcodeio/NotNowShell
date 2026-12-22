// Regression tests for the three UI-thread freezes found by the 18.10.2026 audit. Each scenario starts the real core on a
// private desktop and watches it the way the out-of-process watchdog does: SendMessageTimeout(WM_NULL, 250 ms,
// SMTO_ABORTIFHUNG | SMTO_BLOCK) to the controller. While the shared UI thread is stuck the ping is never answered.
//   1. ShellExecute on the UI thread (a dead UNC target blocks it for over a minute).
//   2. SHAppBarMessage to a Shell_TrayWnd whose thread stopped pumping (panel place()).
//   3. Classic layout: a maximized window that ignores SW_RESTORE made the windows module spin on EV_REFRESH.
//   4. WinEvent storm: the hooks were set on the UI thread, which received every event of the session.
//   5. Tile glide of a window that answers a ping and then stalls in WM_WINDOWPOSCHANGING (EndDeferWindowPos waited for it).
// Usage: ui-freeze-tests.exe <NotNow.exe>
#include "suite_lock.hpp"
#include <windows.h>
#include <shellapi.h>
#include <algorithm>
#include <cstdio>
#include <string>

static int checks = 0, skipped = 0, failures = 0;
static void check(bool ok, const char* name) {
    ++checks;
    if (!ok) ++failures;
    printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    fflush(stdout);
}

static HDESK original;
struct Core {
    HDESK desk = nullptr;
    PROCESS_INFORMATION process{};
    HWND controller = nullptr;
    std::wstring config;
};

static void pump(DWORD ms) {
    ULONGLONG end = GetTickCount64() + ms;
    MSG msg;
    while (GetTickCount64() < end) {
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
}

static std::wstring logText(const std::wstring& config) {
    FILE* f = _wfopen((config + L".log").c_str(), L"rb");
    if (!f) return L"";
    std::string bytes;
    char buffer[65536];
    size_t n;
    while ((n = fread(buffer, 1, sizeof(buffer), f)) > 0) bytes.append(buffer, n);
    fclose(f);
    std::wstring text; // UTF-16 or ANSI depending on the CRT: drop zero bytes
    for (char c : bytes)
        if (c) text.push_back((wchar_t)(unsigned char)c);
    return text;
}

static bool waitForLog(const std::wstring& config, const wchar_t* needle, DWORD ms) {
    ULONGLONG end = GetTickCount64() + ms;
    do {
        if (logText(config).find(needle) != std::wstring::npos) return true;
        Sleep(50);
    } while (GetTickCount64() < end);
    return false;
}

static void write(const std::wstring& config, const wchar_t* section, const wchar_t* key, const wchar_t* value) {
    WritePrivateProfileStringW(section, key, value, config.c_str());
}

static std::wstring tempDirectory() {
    wchar_t path[MAX_PATH]{};
    GetTempPathW(MAX_PATH, path);
    return path;
}

static Core start(const std::wstring& exe, const wchar_t* tag, bool windowsModule, bool panelModule, bool shellFlag,
                  void (*extra)(const std::wstring&) = nullptr) {
    Core core;
    core.config = tempDirectory() + L"aui-freeze-" + tag + L"-" + std::to_wstring(GetCurrentProcessId()) + L".ini";
    DeleteFileW(core.config.c_str());
    DeleteFileW((core.config + L".log").c_str());
    write(core.config, L"modules", L"windows", windowsModule ? L"1" : L"0");
    write(core.config, L"modules", L"panel", panelModule ? L"1" : L"0");
    write(core.config, L"modules", L"launcher", L"0");
    write(core.config, L"modules", L"tray", L"0");
    write(core.config, L"recovery", L"explorerOnCrash", L"0");
    write(core.config, L"recovery", L"hangTimeoutSeconds", L"120");
    write(core.config, L"keys", L"emergency", L"Ctrl+Alt+Shift+F11");
    write(core.config, L"windows", L"floatClasses", L"");
    write(core.config, L"windows", L"gameFloat", L"0");
    write(core.config, L"windows", L"unfocusedGraceMs", L"0");
    write(core.config, L"windows", L"layout", L"master");
    write(core.config, L"windows", L"tiling", L"1");
    write(core.config, L"launcher", L"fileIndex", L"0");
    write(core.config, L"clipboard", L"enabled", L"0");
    write(core.config, L"notifications", L"systemToasts", L"0");
    write(core.config, L"media", L"mode", L"off");
    if (extra) extra(core.config);
    std::wstring deskName = std::wstring(L"NotNow.Freeze.") + tag + L"." + std::to_wstring(GetCurrentProcessId());
    core.desk = CreateDesktopW(deskName.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!core.desk || !SetThreadDesktop(core.desk)) {
        printf("FAIL cannot create a private desktop\n");
        ExitProcess(1);
    }
    auto root = exe.substr(0, exe.find_last_of(L'\\'));
    STARTUPINFOW si{sizeof(si)};
    si.lpDesktop = deskName.data();
    auto command = L"\"" + exe + L"\"" + (shellFlag ? L" --shell" : L"") + L" --config \"" + core.config + L"\"";
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, root.c_str(), &si, &core.process)) {
        printf("FAIL cannot start the core\n");
        ExitProcess(1);
    }
    for (int i = 0; i < 300 && !(core.controller = FindWindowW(L"NotNow.Controller", nullptr)); ++i) Sleep(50);
    return core;
}

static void stop(Core& core) {
    if (core.controller) PostMessageW(core.controller, WM_CLOSE, 0, 0);
    if (WaitForSingleObject(core.process.hProcess, 8000) != WAIT_OBJECT_0) TerminateProcess(core.process.hProcess, 1);
    CloseHandle(core.process.hProcess);
    CloseHandle(core.process.hThread);
    SetThreadDesktop(original);
    CloseDesktop(core.desk);
}

struct Pings {
    int answered = 0, missed = 0;
    DWORD longestGap = 0; // longest time without an answered ping, the watchdog's view of the UI thread
};
static Pings watch(HWND controller, DWORD durationMs) {
    Pings result;
    ULONGLONG begin = GetTickCount64(), end = begin + durationMs, lastAnswer = begin;
    while (GetTickCount64() < end) {
        DWORD_PTR ignored;
        if (SendMessageTimeoutW(controller, WM_NULL, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 250, &ignored)) {
            ++result.answered;
            lastAnswer = GetTickCount64();
        } else {
            ++result.missed;
            result.longestGap = std::max<DWORD>(result.longestGap, (DWORD)(GetTickCount64() - lastAnswer));
        }
        pump(50);
    }
    return result;
}

static double cpuMs(HANDLE process) {
    FILETIME c, e, k, u;
    GetProcessTimes(process, &c, &e, &k, &u);
    auto v = [](FILETIME f) { return ((ULONGLONG)f.dwHighDateTime << 32 | f.dwLowDateTime) / 10000.0; };
    return v(k) + v(u);
}

// ---- 1. ShellExecute ---------------------------------------------------------------------------------------------------
static const wchar_t* unreachable = L"\\\\192.0.2.1\\share\\tool.exe"; // TEST-NET-1 (RFC 5737): never answers

static void fileManager(const std::wstring& config) { write(config, L"applications", L"File Manager", unreachable); }
static void missingFileManager(const std::wstring& config) {
    write(config, L"applications", L"File Manager", L"C:\\aui-freeze-no-such-folder\\tool.exe");
}

static DWORD WINAPI blockingProbe(void* done) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    SHELLEXECUTEINFOW info{sizeof(info)};
    info.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
    info.lpVerb = L"open";
    info.lpFile = unreachable;
    info.nShow = SW_SHOWNORMAL;
    ShellExecuteExW(&info);
    SetEvent((HANDLE)done);
    return 0;
}

static void launchScenario(const std::wstring& exe) {
    // The test is only meaningful where the unreachable path really blocks ShellExecute for a while.
    auto probeDone = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    CloseHandle(CreateThread(nullptr, 0, blockingProbe, probeDone, 0, nullptr));
    auto core = start(exe, L"launch", true, false, true, fileManager);
    check(core.controller != nullptr, "launch: core started");
    for (int i = 0; i < 100 && !FindWindowW(L"NotNow.Windows", nullptr); ++i) Sleep(50);
    PostMessageW(core.controller, WM_APP + 11, 11 /* OpenFiles */, 0);
    Sleep(300);
    bool blocks = WaitForSingleObject(probeDone, 0) != WAIT_OBJECT_0;
    if (!blocks) {
        printf("SKIP launch: the unreachable UNC path did not block ShellExecute on this machine (test would be vacuous)\n");
        ++skipped;
    } else {
        auto pings = watch(core.controller, 5000);
        printf("  launch: %d pings answered, %d missed, longest silence %lu ms\n", pings.answered, pings.missed, pings.longestGap);
        check(pings.answered > 20 && pings.longestGap < 1500, "launch: UI thread keeps answering while ShellExecute is stuck on a dead path");
    }
    stop(core);

    // A launch that fails quickly is reported to the controller and logged; no modal box on the UI thread.
    auto failing = start(exe, L"launchfail", true, false, true, missingFileManager);
    for (int i = 0; i < 100 && !FindWindowW(L"NotNow.Windows", nullptr); ++i) Sleep(50);
    PostMessageW(failing.controller, WM_APP + 11, 11, 0);
    check(waitForLog(failing.config, L"Launch failed", 8000), "launch: a failed launch is reported back to the controller");
    auto pings = watch(failing.controller, 1500);
    check(pings.missed == 0, "launch: UI thread answers after a failed launch (no modal box on it)");
    stop(failing);
}

// ---- 2. SHAppBarMessage ------------------------------------------------------------------------------------------------
static HWND fakeTray;
static volatile LONG trayMessages = 0; // appbar requests that reached the fake taskbar
static LRESULT CALLBACK trayProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (m == WM_COPYDATA) InterlockedIncrement(&trayMessages);
    return DefWindowProcW(w, m, a, b);
}
static HANDLE trayReady, trayStall, trayRelease;
static HDESK trayDesktop;
static DWORD WINAPI trayOwner(void*) {
    SetThreadDesktop(trayDesktop);
    WNDCLASSW wc{};
    wc.lpfnWndProc = trayProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"Shell_TrayWnd";
    RegisterClassW(&wc);
    fakeTray = CreateWindowExW(WS_EX_TOOLWINDOW, L"Shell_TrayWnd", L"", WS_POPUP | WS_VISIBLE, 0, 0, 200, 40, nullptr, nullptr,
                               wc.hInstance, nullptr);
    SetEvent(trayReady);
    MSG msg;
    for (;;) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        if (WaitForSingleObject(trayStall, 0) == WAIT_OBJECT_0) {
            WaitForSingleObject(trayRelease, INFINITE); // a stalled taskbar thread: does not pump
            if (WaitForSingleObject(trayRelease, 0) == WAIT_OBJECT_0) {
                ULONGLONG until = GetTickCount64() + 500;
                while (GetTickCount64() < until) {
                    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
                    Sleep(1);
                }
                return 0;
            }
        }
        MsgWaitForMultipleObjects(1, &trayStall, FALSE, 20, QS_ALLINPUT);
    }
}

static void appBarScenario(const std::wstring& exe, bool stalledAtStart) {
    const wchar_t* tag = stalledAtStart ? L"appbar0" : L"appbar1";
    trayMessages = 0;
    trayReady = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    trayStall = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    trayRelease = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    // The core must find the fake taskbar on its desktop: create the desktop first through the same name.
    Core core;
    core.config = tempDirectory() + L"aui-freeze-" + tag + L"-" + std::to_wstring(GetCurrentProcessId()) + L".ini";
    // start() creates the desktop; the fake tray thread needs it before the core runs, so open it by the same name here.
    std::wstring deskName = std::wstring(L"NotNow.Freeze.") + tag + L"." + std::to_wstring(GetCurrentProcessId());
    trayDesktop = CreateDesktopW(deskName.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    CloseHandle(CreateThread(nullptr, 0, trayOwner, nullptr, 0, nullptr));
    WaitForSingleObject(trayReady, 5000);
    if (stalledAtStart) SetEvent(trayStall);
    Sleep(200);
    core = start(exe, tag, false, true, false);
    check(core.controller != nullptr, "appbar: core started next to a fake taskbar");
    if (!stalledAtStart) {
        pump(1500); // panel up, taskbar still healthy
        SetEvent(trayStall);
        Sleep(200);
        // A display change makes the panel place itself again: ABM_NEW / ABM_QUERYPOS go to the stalled taskbar.
        HWND panel = FindWindowW(L"NotNow.Panel", nullptr);
        check(panel != nullptr, "appbar: panel window exists");
        PostMessageW(panel, WM_DISPLAYCHANGE, 32, MAKELPARAM(1920, 1080));
        PostMessageW(panel, WM_ACTIVATE, WA_ACTIVE, 0);
    }
    // A sent message (the ping) is still dispatched to a thread blocked in SendMessage, so also check that a *posted*
    // message (timers, input and hotkeys arrive that way) is served: ReloadConfig bumps the controller's ConfigRevision.
    auto revision = [&] { return (UINT_PTR)GetPropW(core.controller, L"NotNow.ConfigRevision"); };
    if (stalledAtStart) pump(1500);
    auto before = revision();
    PostMessageW(core.controller, WM_APP + 11, 10 /* ReloadConfig */, 0);
    bool served = false;
    for (ULONGLONG end = GetTickCount64() + 2500; GetTickCount64() < end && !served; pump(25)) served = revision() != before;
    check(served, stalledAtStart ? "appbar: posted messages are served while the taskbar is stalled from the start"
                                 : "appbar: posted messages are served when the taskbar stalls while the panel is up");
    auto pings = watch(core.controller, 3000);
    printf("  appbar (%s): %d pings answered, %d missed, longest silence %lu ms\n", stalledAtStart ? "stalled at start" : "stalled later",
           pings.answered, pings.missed, pings.longestGap);
    SetEvent(trayRelease); // let the stuck call (old code) finish so the core can be closed normally
    Sleep(700);
    printf("  appbar: %ld requests reached the fake taskbar\n", trayMessages);
    check(trayMessages > 0, "appbar: the panel really sent appbar messages to the (stalled) taskbar");
    stop(core);
    CloseHandle(trayReady);
    CloseHandle(trayStall);
    CloseHandle(trayRelease);
}

// ---- 3. Maximized window that ignores SW_RESTORE -------------------------------------------------------------------------
static HDESK hungDesk;
static HANDLE hungGo, hungRelease;
static HWND hungWindow;
static DWORD WINAPI hungMaximized(void*) {
    SetThreadDesktop(hungDesk);
    hungWindow = CreateWindowExW(0, L"NotNow.FreezeFixture", L"Hung maximized", WS_OVERLAPPEDWINDOW, 200, 200, 500, 400, nullptr, nullptr,
                                 GetModuleHandleW(nullptr), nullptr);
    ShowWindow(hungWindow, SW_MAXIMIZE);
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
    SetEvent(hungGo);
    WaitForSingleObject(hungRelease, INFINITE); // not pumping: SW_RESTORE is never processed
    for (int i = 0; i < 20; ++i) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        Sleep(10);
    }
    DestroyWindow(hungWindow);
    return 0;
}

static void refreshScenario(const std::wstring& exe) {
    auto core = start(exe, L"refresh", true, false, true);
    check(core.controller != nullptr, "refresh: core started");
    for (int i = 0; i < 100 && !FindWindowW(L"NotNow.Windows", nullptr); ++i) Sleep(50);
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"NotNow.FreezeFixture";
    RegisterClassW(&wc);
    HWND normal[2];
    for (int i = 0; i < 2; ++i)
        normal[i] = CreateWindowExW(0, wc.lpszClassName, (L"Normal " + std::to_wstring(i)).c_str(), WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                    100 + 50 * i, 100 + 50 * i, 400, 300, nullptr, nullptr, wc.hInstance, nullptr);
    pump(2000);
    hungDesk = core.desk;
    hungGo = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    hungRelease = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    auto thread = CreateThread(nullptr, 0, hungMaximized, nullptr, 0, nullptr);
    WaitForSingleObject(hungGo, 5000);
    pump(1500); // the core adopts the window and tries to restore it (bounded retries), then lets it float
    double begin = cpuMs(core.process.hProcess);
    pump(6000);
    double used = cpuMs(core.process.hProcess) - begin;
    printf("  refresh: core CPU over 6 s with a window that ignores SW_RESTORE: %.1f ms (%.1f%% of one CPU), zoomed=%d\n", used,
           used / 60.0, IsZoomed(hungWindow));
    check(GetPropW(hungWindow, L"NotNow.Managed") != nullptr, "refresh: the core manages the fixture window");
    check(IsZoomed(hungWindow) != FALSE, "refresh: fixture window stayed maximized");
    check(used < 60, "refresh: core does not spin on EV_REFRESH for a window that ignores SW_RESTORE");
    check(waitForLog(core.config, L"ignored restore", 3000), "refresh: window that ignores restore is given up and floats");
    auto pings = watch(core.controller, 1000);
    check(pings.missed == 0, "refresh: UI thread answers pings");
    SetEvent(hungRelease);
    WaitForSingleObject(thread, 5000);
    for (auto w : normal) DestroyWindow(w);
    pump(300);
    stop(core);
}

// ---- 4. WinEvent storm -------------------------------------------------------------------------------------------------
// Every EVENT_OBJECT_NAMECHANGE in the session reaches the thread that set the hook, even the ones the core drops
// (child objects). The hooks must not live on the shared UI thread.
static double threadCpuMs(HANDLE thread) {
    FILETIME c, e, k, u;
    if (!GetThreadTimes(thread, &c, &e, &k, &u)) return -1;
    auto v = [](FILETIME f) { return ((ULONGLONG)f.dwHighDateTime << 32 | f.dwLowDateTime) / 10000.0; };
    return v(k) + v(u);
}
static void stormScenario(const std::wstring& exe) {
    auto core = start(exe, L"storm", true, false, true);
    check(core.controller != nullptr, "storm: core started");
    for (int i = 0; i < 100 && !FindWindowW(L"NotNow.Windows", nullptr); ++i) Sleep(50);
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"NotNow.StormFixture";
    RegisterClassW(&wc);
    auto source = CreateWindowExW(0, wc.lpszClassName, L"Storm source", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 400, 300,
                                  nullptr, nullptr, wc.hInstance, nullptr);
    pump(1500);
    auto ui = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, GetWindowThreadProcessId(core.controller, nullptr));
    check(ui != nullptr, "storm: UI thread of the core can be measured");
    double before = threadCpuMs(ui);
    // A fixed number of events, not a fixed time: a busy machine sends fewer per second (the old core spent ~1 s of its
    // UI thread on 94000 of them).
    long sent = 0;
    for (ULONGLONG limit = GetTickCount64() + 30000; sent < 100000 && GetTickCount64() < limit;) {
        for (int i = 0; i < 200; ++i, ++sent) NotifyWinEvent(EVENT_OBJECT_NAMECHANGE, source, OBJID_CLIENT, 1 + (sent % 100));
        pump(0);
    }
    pump(500); // let queued events drain
    double used = threadCpuMs(ui) - before;
    printf("  storm: %ld child-object NAMECHANGE events, core UI thread CPU %.1f ms\n", sent, used);
    check(sent >= 100000, "storm: the storm is large enough to matter");
    check(used >= 0 && used < 150, "storm: events the core filters out cost the UI thread nothing");
    // The hooks still work from their own thread: a new window is adopted by the tiler.
    auto late = CreateWindowExW(0, wc.lpszClassName, L"Storm late window", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 150, 150, 400, 300,
                                nullptr, nullptr, wc.hInstance, nullptr);
    bool adopted = false;
    for (int i = 0; i < 60 && !adopted; ++i) {
        pump(50);
        adopted = GetPropW(late, L"NotNow.Managed") != nullptr;
    }
    check(adopted, "storm: a window created afterwards is still discovered through the hooks");
    if (ui) CloseHandle(ui);
    DestroyWindow(late);
    DestroyWindow(source);
    pump(300);
    stop(core);
}

// ---- 5. Tile glide of a window that answers pings and then stalls in WM_WINDOWPOSCHANGING --------------------------------
// The glide used to ping a window (WM_NULL, 15 ms) and then move it inside a DeferWindowPos batch whose EndDeferWindowPos waits
// for the window's thread without a limit. A window that answers the ping and then blocks in WM_WINDOWPOSCHANGING (a browser
// relayouting on every resize) froze the core's UI thread for as long as it stalled. Frames are now asynchronous SetWindowPos.
static volatile LONG stallArmed = 0;
static volatile LONG stalls = 0;
static LRESULT CALLBACK stallProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (m == WM_WINDOWPOSCHANGING) {
        const auto* wp = reinterpret_cast<const WINDOWPOS*>(b);
        if (wp && (!(wp->flags & SWP_NOMOVE) || !(wp->flags & SWP_NOSIZE)) &&
            InterlockedCompareExchange(&stallArmed, 0, 1) == 1) {
            InterlockedIncrement(&stalls);
            Sleep(2000); // the thread of this window is busy, it answers nothing meanwhile
        }
    }
    return DefWindowProcW(w, m, a, b);
}
static HDESK stallDesk;
static HANDLE stallGo, stallStop;
static HWND stallWindow;
static size_t countOccurrences(const std::wstring& hay, const wchar_t* needle) {
    size_t n = 0, pos = 0, step = wcslen(needle);
    while ((pos = hay.find(needle, pos)) != std::wstring::npos) {
        ++n;
        pos += step;
    }
    return n;
}
static DWORD WINAPI stallingWindow(void*) {
    SetThreadDesktop(stallDesk);
    stallWindow = CreateWindowExW(0, L"NotNow.StallFixture", L"Stalling", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 200, 200, 400, 300, nullptr, nullptr,
                                  GetModuleHandleW(nullptr), nullptr);
    SetEvent(stallGo);
    MSG msg;
    while (WaitForSingleObject(stallStop, 0) != WAIT_OBJECT_0) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
    }
    DestroyWindow(stallWindow);
    return 0;
}
static void glideStallScenario(const std::wstring& exe) {
    InterlockedExchange(&stallArmed, 0);
    InterlockedExchange(&stalls, 0);
    stallWindow = nullptr;
    auto core = start(exe, L"glide", true, false, true, [](const std::wstring& config) { write(config, L"windows", L"motion", L"system"); });
    check(core.controller != nullptr, "glide: core started");
    for (int i = 0; i < 100 && !FindWindowW(L"NotNow.Windows", nullptr); ++i) Sleep(50);
    WNDCLASSW wc{};
    wc.lpfnWndProc = stallProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"NotNow.StallFixture";
    RegisterClassW(&wc);
    stallDesk = core.desk;
    stallGo = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    stallStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    auto thread = CreateThread(nullptr, 0, stallingWindow, nullptr, 0, nullptr);
    WaitForSingleObject(stallGo, 5000);
    // Wait for the lone stallWindow to settle fullscreen first: then a second window MUST resize/move it whether it lands in master or stack.
    HMONITOR mon = MonitorFromWindow(stallWindow, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    LONG monW = mi.rcMonitor.right - mi.rcMonitor.left;
    for (int i = 0; i < 60; ++i) {
        pump(50);
        RECT r{};
        GetWindowRect(stallWindow, &r);
        if (r.right - r.left >= monW * 3 / 4) break;
    }
    pump(400);
    size_t glidesBefore = countOccurrences(logText(core.config), L"tile motion:");
    RECT before{};
    GetWindowRect(stallWindow, &before);
    InterlockedExchange(&stallArmed, 1);
    HWND second = CreateWindowExW(0, wc.lpszClassName, L"Second", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 400, 300, nullptr, nullptr,
                                  wc.hInstance, nullptr); // 1 -> 2 windows: stallWindow shrinks from fullscreen to master or stack
    auto pings = watch(core.controller, 3500);
    RECT after{};
    GetWindowRect(stallWindow, &after);
    printf("  glide: %d pings answered, %d missed, longest gap %lu ms, stalls hit %ld, before=(%ld,%ld,%ld,%ld), after=(%ld,%ld,%ld,%ld)\n",
           pings.answered, pings.missed, pings.longestGap, stalls, before.left, before.top, before.right, before.bottom,
           after.left, after.top, after.right, after.bottom);
    check(stalls == 1, "glide: the fixture window really stalled inside WM_WINDOWPOSCHANGING");
    check(pings.missed == 0 && pings.longestGap < 500, "glide: UI thread keeps answering while a gliding window is stalled");
    bool glideRan = false;
    for (int i = 0; i < 60; ++i) {
        if (countOccurrences(logText(core.config), L"tile motion:") > glidesBefore) {
            glideRan = true;
            break;
        }
        Sleep(50);
    }
    check(glideRan, "glide: the glide ran and ended");
    bool moved = !EqualRect(&before, &after);
    if (!moved) {
        auto log = logText(core.config);
        printf("--- glide log on fail ---\n%ls\n--- end glide log ---\n", log.c_str());
    }
    check(moved, "glide: the stalled window still reached its new place");
    SetEvent(stallStop);
    WaitForSingleObject(thread, 5000);
    CloseHandle(thread);
    CloseHandle(stallGo);
    CloseHandle(stallStop);
    DestroyWindow(second);
    pump(300);
    stop(core);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
}

// Scenarios that create fixture windows run on a fresh thread: on some Windows builds a thread that owned a visible
// window can no longer call SetThreadDesktop afterwards (ERROR_BUSY for every desktop), so the next scenario's start()
// fails on the switch. A fresh thread per scenario keeps the main thread window-free whatever the Windows build does.
static void onFreshThread(void (*scenario)(const std::wstring&), const std::wstring& exe) {
    struct Params {
        const std::wstring& exe;
        void (*scenario)(const std::wstring&);
    } params{exe, scenario};
    if (auto thread = CreateThread(nullptr, 0,
                                   [](void* p) -> DWORD {
                                       auto* q = static_cast<Params*>(p);
                                       q->scenario(q->exe);
                                       return 0;
                                   },
                                   &params, 0, nullptr)) {
        WaitForSingleObject(thread, INFINITE);
        CloseHandle(thread);
    } else
        check(false, "a fresh thread for the scenario started");
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) {
        printf("usage: ui-freeze-tests.exe <NotNow.exe> [--only launch|appbar|refresh|glide|storm] [--repeat N]\n");
        return 2;
    }
    SuiteLock suiteLock;
    SetProcessDPIAware();
    std::wstring fakeSnap = tempDirectory() + L"aui-freeze-snap-" + std::to_wstring(GetCurrentProcessId()) + L".dat";
    SetEnvironmentVariableW(L"NOTNOW_FAKE_SNAP", fakeSnap.c_str());
    std::wstring exe = argv[1];
    wchar_t full[MAX_PATH];
    GetFullPathNameW(exe.c_str(), MAX_PATH, full, nullptr);
    exe = full;
    std::wstring only;
    int repeat = 1;
    for (int i = 2; i < argc; ++i) {
        if (!wcscmp(argv[i], L"--only") && i + 1 < argc) only = argv[++i];
        else if (!wcscmp(argv[i], L"--repeat") && i + 1 < argc) repeat = std::max(1, _wtoi(argv[++i]));
    }
    original = GetThreadDesktop(GetCurrentThreadId());
    for (int iter = 0; iter < repeat; ++iter) {
        if (repeat > 1) printf("=== iter %d/%d ===\n", iter + 1, repeat);
        if (only.empty() || only == L"launch") launchScenario(exe); // no COM on this thread: an STA window would stop SetThreadDesktop
        if (only.empty() || only == L"appbar") {
            appBarScenario(exe, true);
            appBarScenario(exe, false);
        }
        if (only.empty() || only == L"refresh") onFreshThread(refreshScenario, exe);
        if (only.empty() || only == L"glide") onFreshThread(glideStallScenario, exe);
        if (only.empty() || only == L"storm") onFreshThread(stormScenario, exe);
    }
    DeleteFileW(fakeSnap.c_str());
    printf("%d checks, %d failed, %d skipped\n", checks, failures, skipped);
    fflush(stdout);
    return failures ? 1 : 0;
}
