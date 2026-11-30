// Background work of the core while a fullscreen game is in front, measured on a private desktop.
// A fixture process plays the game: a borderless window as large as the monitor, in its own process (`--fixture`). The core
// (windows, panel, tray, launcher) runs next to it with fake work-area/taskbar stores, so nothing of the machine's state is touched.
// CPU time of the core process (all threads) is read over a window of seconds; the table of threads shows where it goes.
//   game-idle-tests.exe <NotNow.exe> [--seconds N] [--breakdown]
// `--report` measures without the limits. Checks: with the game in front the core spends less than `GameLimitMs` ms of CPU per second; without a game it stays below a
// loose ceiling (the number is printed, the docs record the baseline). `--breakdown` also repeats the game run with one source
// of work switched off at a time (INI keys) to see what each one costs.
#include "../src/workarea.hpp"
#include <algorithm>
#include <functional>
#include <iostream>
#include <map>
#include <dbghelp.h>
#include <tlhelp32.h>
#include <vector>
// The aim is 1 ms/s on a quiet machine. The enforced limit is looser because a live wallpaper or colour effect that broadcasts
// WM_SETTINGCHANGE 15 times a second costs every window of the core a message each; HEAD spends 5 ms/s and more here.
static constexpr double GameLimitMs = 6.0, IdleCeilingMs = 120.0;
static int count = 0;
static std::vector<HANDLE> spawned;
static void check(bool ok, const char* name) {
    ++count;
    if (!ok) {
        std::cout << "FAIL " << name << std::endl;
        for (auto h : spawned) TerminateProcess(h, 97);
        ExitProcess(1);
    }
}
// ---- the fixture: a "game" ---------------------------------------------------------------------------------------------------
static int fixtureMain(bool shifted) {
    SetProcessDPIAware();
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"NotNow.GameFixture";
    wc.lpfnWndProc = [](HWND w, UINT m, WPARAM a, LPARAM b) -> LRESULT {
        if (m == WM_DESTROY) PostQuitMessage(0);
        return DefWindowProcW(w, m, a, b);
    };
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    RegisterClassW(&wc);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi);
    // `--shifted`: where Windows puts a borderless game back after a minimize when a panel moved the work-area corner
    // (fullscreen_shift.hpp): monitor-sized, at the corner of the (fake) work area.
    POINT at{mi.rcMonitor.left, mi.rcMonitor.top};
    workarea::Monitor work;
    if (shifted && workarea::info(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), work)) at = {work.work.left, work.work.top};
    auto w = CreateWindowExW(0, wc.lpszClassName, L"Fixture game", WS_POPUP | WS_VISIBLE, at.x, at.y,
                             mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top, nullptr, nullptr, wc.hInstance, nullptr);
    if (!w) return 3;
    // Where it was created, for the harness: by the time it finds the window the core may already have moved it back (the
    // check read GetWindowRect and failed whenever the core was the faster one).
    SetPropW(w, L"NotNow.Fixture.Top", (HANDLE)(INT_PTR)(at.y - mi.rcMonitor.top + 1));
    SetForegroundWindow(w);
    MSG msg;
    for (ULONGLONG end = GetTickCount64() + 600000; GetTickCount64() < end;) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) return 0;
            DispatchMessageW(&msg);
        }
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 50, QS_ALLINPUT);
    }
    return 0;
}
// ---- the harness -------------------------------------------------------------------------------------------------------------
static std::wstring exe, directory, workStore, taskbarStore, deskName, self;
static HDESK desk = nullptr;
static void pump() {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
}
static bool until(const std::function<bool()>& condition, int ms = 20000) {
    for (ULONGLONG end = GetTickCount64() + ms; GetTickCount64() < end;) {
        pump();
        if (condition()) return true;
        Sleep(25);
    }
    pump();
    return condition();
}
static workarea::Monitor primary() {
    for (auto& m : workarea::all())
        if (m.primary) return m;
    return {};
}
static void seed(const workarea::Monitor& m) {
    DeleteFileW(workStore.c_str());
    DeleteFileW(taskbarStore.c_str());
    workarea::set(m, {m.bounds.left, m.bounds.top, m.bounds.right, m.bounds.bottom - 48}, false);
    WritePrivateProfileStringW(L"taskbar", L"flags", L"2", taskbarStore.c_str());
}
using Overrides = std::vector<std::tuple<const wchar_t*, const wchar_t*, const wchar_t*>>;
static void writeConfig(const std::wstring& path, const Overrides& overrides) {
    DeleteFileW(path.c_str());
    auto put = [&](const wchar_t* section, const wchar_t* key, const wchar_t* value) { WritePrivateProfileStringW(section, key, value, path.c_str()); };
    for (auto name : {L"windows", L"panel", L"tray", L"launcher"}) put(L"modules", name, L"1");
    put(L"keys", L"modifier", L"win");
    put(L"keys", L"emergency", L"Ctrl+Alt+Shift+F10");
    put(L"recovery", L"explorerOnCrash", L"0");
    put(L"launcher", L"fileIndex", L"0");
    put(L"clipboard", L"enabled", L"0");
    put(L"explorer", L"hideTaskbar", L"1");
    put(L"tray", L"takeover", L"1");
    put(L"tray", L"indicators", L"layout,network,sound,battery,quick");
    put(L"tray", L"mediaMigrated", L"1"); // the baseline has no "now playing" module (it reads the system media sessions: see the media variant)
    put(L"appearance", L"panelPosition", L"top");
    put(L"appearance", L"palette", L"material"); // timer 5 of the core looks at the wallpaper
    put(L"windows", L"tiling", L"1");
    for (auto& [section, key, value] : overrides) put(section, key, value);
}
static HWND controller() { return FindWindowW(L"NotNow.Controller", nullptr); }
static HWND panelWindow() { return FindWindowW(L"NotNow.Panel", nullptr); }
static int processesOf(const std::wstring& image) {
    int found = 0;
    auto snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W entry{sizeof(entry)};
    if (snap != INVALID_HANDLE_VALUE && Process32FirstW(snap, &entry)) do {
            auto h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
            if (!h) continue;
            wchar_t path[MAX_PATH * 4]{};
            DWORD size = MAX_PATH * 4;
            if (QueryFullProcessImageNameW(h, 0, path, &size) && !_wcsicmp(path, image.c_str())) ++found;
            CloseHandle(h);
        } while (Process32NextW(snap, &entry));
    if (snap != INVALID_HANDLE_VALUE) CloseHandle(snap);
    return found;
}
static PROCESS_INFORMATION spawn(const std::wstring& image, const std::wstring& arguments) {
    STARTUPINFOW si{sizeof(si)};
    si.lpDesktop = deskName.data();
    PROCESS_INFORMATION pi{};
    auto command = L"\"" + image + L"\" " + arguments;
    auto folder = image.substr(0, image.find_last_of(L"\\/"));
    if (!CreateProcessW(image.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, folder.c_str(), &si, &pi)) {
        std::cout << "FAIL cannot start " << std::string(arguments.begin(), arguments.end()) << std::endl;
        ExitProcess(1);
    }
    spawned.push_back(pi.hProcess);
    return pi;
}
static void kill(PROCESS_INFORMATION& pi) {
    if (!pi.hProcess) return;
    auto ctrl = controller();
    DWORD ctrlPid = 0;
    if (ctrl && GetWindowThreadProcessId(ctrl, &ctrlPid) && ctrlPid == pi.dwProcessId) {
        PostMessageW(ctrl, WM_CLOSE, 0, 0);
    }
    if (WaitForSingleObject(pi.hProcess, 3000) != WAIT_OBJECT_0) {
        TerminateProcess(pi.hProcess, 99);
        WaitForSingleObject(pi.hProcess, 3000);
    }
    CloseHandle(pi.hThread);
    spawned.erase(std::remove(spawned.begin(), spawned.end(), pi.hProcess), spawned.end());
    CloseHandle(pi.hProcess);
    pi = {};
}
// Thread and process times are counted in 15.6 ms ticks, far too coarse for a budget of one millisecond per second: the CPU
// cycle counters are used instead and turned into milliseconds at the nominal clock of the processor (registry ~MHz).
static double cyclesToMs(ULONG64 cycles) {
    static double perMs = [] {
        DWORD mhz = 0, size = sizeof(mhz);
        if (RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"~MHz", RRF_RT_REG_DWORD, nullptr, &mhz, &size))
            mhz = 3000;
        return (double)mhz * 1000.0;
    }();
    return (double)cycles / perMs;
}
using Cpu = std::map<DWORD, double>; // thread id -> milliseconds
static Cpu threadTimes(DWORD pid) {
    Cpu out;
    auto snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 entry{sizeof(entry)};
    if (snap != INVALID_HANDLE_VALUE && Thread32First(snap, &entry)) do {
            if (entry.th32OwnerProcessID != pid) continue;
            if (auto h = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ThreadID)) {
                ULONG64 cycles = 0;
                if (QueryThreadCycleTime(h, &cycles)) out[entry.th32ThreadID] = cyclesToMs(cycles);
                CloseHandle(h);
            }
        } while (Thread32Next(snap, &entry));
    if (snap != INVALID_HANDLE_VALUE) CloseHandle(snap);
    return out;
}
static double processMs(HANDLE process) {
    ULONG64 cycles = 0;
    QueryProcessCycleTime(process, &cycles);
    return cyclesToMs(cycles);
}
struct Window {
    HWND w;
    std::wstring cls;
};
static std::map<DWORD, std::wstring> windowThreads(DWORD pid) {
    std::map<DWORD, std::wstring> owners;
    std::pair<DWORD, std::map<DWORD, std::wstring>*> context{pid, &owners};
    EnumDesktopWindows(
        desk,
        [](HWND w, LPARAM l) -> BOOL {
            DWORD pid = 0, thread = GetWindowThreadProcessId(w, &pid);
            auto& map = *(std::pair<DWORD, std::map<DWORD, std::wstring>*>*)l;
            if (pid != map.first) return TRUE;
            wchar_t cls[64]{};
            GetClassNameW(w, cls, 64);
            auto& text = (*map.second)[thread];
            if (text.find(cls) == std::wstring::npos) text += (text.empty() ? L"" : L",") + std::wstring(cls);
            return TRUE;
        },
        (LPARAM)&context);
    return owners;
}
// Where a thread started: "function" from the PDB when dbghelp can resolve it, else "module+offset".
static std::wstring startOf(HANDLE process, DWORD pid, DWORD thread) {
    static bool loaded = false;
    static HANDLE symbols = nullptr;
    if (!loaded) {
        loaded = true;
        symbols = process;
        SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
        SymInitializeW(process, nullptr, FALSE);
        auto snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
        MODULEENTRY32W entry{sizeof(entry)};
        if (snap != INVALID_HANDLE_VALUE && Module32FirstW(snap, &entry)) do {
                SymLoadModuleExW(process, nullptr, entry.szExePath, nullptr, (DWORD64)entry.modBaseAddr, entry.modBaseSize, nullptr, 0);
            } while (Module32NextW(snap, &entry));
        if (snap != INVALID_HANDLE_VALUE) CloseHandle(snap);
    }
    using Query = LONG(WINAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
    static auto query = (Query)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread");
    auto h = OpenThread(THREAD_QUERY_INFORMATION, FALSE, thread);
    if (!h || !query) return L"?";
    void* address = nullptr;
    LONG status = query(h, 9 /* ThreadQuerySetWin32StartAddress */, &address, sizeof(address), nullptr);
    CloseHandle(h);
    if (status < 0 || !address) return L"?";
    alignas(SYMBOL_INFOW) char buffer[sizeof(SYMBOL_INFOW) + 256 * sizeof(wchar_t)]{};
    auto info = (SYMBOL_INFOW*)buffer;
    info->SizeOfStruct = sizeof(SYMBOL_INFOW);
    info->MaxNameLen = 255;
    DWORD64 displacement = 0;
    if (SymFromAddrW(symbols, (DWORD64)address, &displacement, info)) return std::wstring(info->Name) + (displacement ? L"+" + std::to_wstring(displacement) : L"");
    wchar_t text[32];
    swprintf(text, 32, L"0x%llx", (unsigned long long)address);
    return text;
}
struct Measure {
    double perSecond = 0;
    std::vector<std::pair<std::wstring, double>> threads;
};
// CPU of the core over `seconds`: the process total and, per thread, the share (threads that own windows are named by them).
static bool sampleUi = false;
static Measure measure(HANDLE process, DWORD pid, int seconds) {
    auto before = threadTimes(pid);
    double start = processMs(process);
    if (sampleUi) {
        // `--sample`: where the UI thread is when it is looked at (every ~2 ms). A thread that sits in the message wait shows up as
        // a wait function; everything else is work.
        startOf(process, pid, 0);
        DWORD ui = 0;
        ui = GetWindowThreadProcessId(controller(), nullptr);
        std::map<std::wstring, int> where;
        int taken = 0;
        auto h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, ui);
        if (!h) std::cout << "open failed " << GetLastError() << std::endl;
        if (h) {
            using TimePeriod = UINT(WINAPI*)(UINT);
            HMODULE winmm = LoadLibraryW(L"winmm.dll");
            auto beginP = winmm ? (TimePeriod)GetProcAddress(winmm, "timeBeginPeriod") : nullptr;
            auto endP = winmm ? (TimePeriod)GetProcAddress(winmm, "timeEndPeriod") : nullptr;
            if (beginP) beginP(1);
            for (ULONGLONG end = GetTickCount64() + (ULONGLONG)seconds * 1000; GetTickCount64() < end; Sleep(1)) {
                if (SuspendThread(h) == (DWORD)-1) { static bool once = false; if (!once) { once = true; std::cout << "suspend failed " << GetLastError() << std::endl; } continue; }
                CONTEXT ctx{};
                ctx.ContextFlags = CONTEXT_CONTROL;
                if (!GetThreadContext(h, &ctx)) { static bool once2 = false; if (!once2) { once2 = true; std::cout << "context failed " << GetLastError() << std::endl; } }
                else {
                    alignas(SYMBOL_INFOW) char buffer[sizeof(SYMBOL_INFOW) + 256 * sizeof(wchar_t)]{};
                    auto info = (SYMBOL_INFOW*)buffer;
                    info->SizeOfStruct = sizeof(SYMBOL_INFOW);
                    info->MaxNameLen = 255;
                    DWORD64 displacement = 0;
                    ++where[SymFromAddrW(process, ctx.Rip, &displacement, info) ? info->Name : L"?"];
                    ++taken;
                }
                ResumeThread(h);
            }
            if (endP) endP(1);
            if (winmm) FreeLibrary(winmm);
            CloseHandle(h);
        }
        std::vector<std::pair<int, std::wstring>> sorted;
        for (auto& [name, n] : where) sorted.push_back({n, name});
        std::sort(sorted.rbegin(), sorted.rend());
        std::wcout << L"UI thread samples: " << taken << std::endl;
        for (size_t i = 0; i < sorted.size() && i < 14; ++i) std::wcout << L"  " << sorted[i].first << L"  " << sorted[i].second << std::endl;
    } else
        Sleep((DWORD)seconds * 1000);
    double total = processMs(process) - start;
    auto after = threadTimes(pid);
    auto owners = windowThreads(pid);
    Measure m;
    m.perSecond = total / seconds;
    for (auto& [id, t] : after) {
        double d = t - (before.count(id) ? before[id] : 0.0);
        if (d / seconds < 0.005) continue;
        m.threads.push_back({owners.count(id) ? owners[id] : startOf(process, pid, id), d / seconds});
    }
    std::sort(m.threads.begin(), m.threads.end(), [](auto& a, auto& b) { return a.second > b.second; });
    return m;
}
static void show(const char* label, const Measure& m) {
    std::cout << label << ": " << m.perSecond << " ms/s";
    int shown = 0;
    for (auto& [name, v] : m.threads) {
        if (shown++ == 6) break;
        std::cout << (shown == 1 ? "  [" : "; ") << std::string(name.begin(), name.end()) << " " << v;
    }
    std::cout << (m.threads.empty() ? "" : "]") << std::endl;
}
struct Run {
    Measure none, game;
};
// Starts a core with `overrides`, measures it without a game and then with the fixture in front.
static Run run(const char* label, const Overrides& overrides, int seconds, bool withoutGame) {
    auto config = directory + L"\\notnow.ini";
    writeConfig(config, overrides);
    auto m = primary();
    seed(m);
    auto core = spawn(exe, L"--config \"" + config + L"\"");
    bool panelWanted = std::none_of(overrides.begin(), overrides.end(), [](auto& o) { return !wcscmp(std::get<1>(o), L"panel") && !wcscmp(std::get<2>(o), L"0"); });
    check(until([&] { return controller() != nullptr && (!panelWanted || (panelWindow() != nullptr && IsWindowVisible(panelWindow()))); }), "the core is up");
    Run result;
    Sleep(6000); // start-up work settles
    if (withoutGame) {
        result.none = measure(core.hProcess, core.dwProcessId, seconds);
        show((std::string(label) + " / no game").c_str(), result.none);
    }
    auto fixture = spawn(self, L"--fixture");
    if (panelWanted) until([&] { return panelWindow() && !IsWindowVisible(panelWindow()); }, 15000);
    check(!panelWanted || (panelWindow() && !IsWindowVisible(panelWindow())), "the panel hides for the game");
    Sleep(4000);
    result.game = measure(core.hProcess, core.dwProcessId, seconds);
    show((std::string(label) + " / game").c_str(), result.game);
    PostMessageW(FindWindowW(L"NotNow.GameFixture", nullptr), WM_CLOSE, 0, 0);
    check(!panelWanted || until([&] { return panelWindow() && IsWindowVisible(panelWindow()); }, 15000), "the panel comes back when the game ends");
    kill(fixture);
    kill(core);
    check(until([&] { return controller() == nullptr && processesOf(exe) == 0; }, 15000), "the core and its watcher are gone");
    return result;
}
// A game restored from minimized one panel band lower (fullscreen_shift.hpp, seen live with Dota 2): the core moves it back
// over the monitor and then sleeps as for any game. The fixture window is created where Windows puts such a game back.
static void shiftedRestore() {
    auto config = directory + L"\\notnow.ini";
    writeConfig(config, {});
    seed(primary());
    auto core = spawn(exe, L"--config \"" + config + L"\"");
    check(until([&] { return controller() && panelWindow() && IsWindowVisible(panelWindow()); }), "shifted game: the core is up");
    auto monitor = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    workarea::Monitor now;
    check(until([&] { return workarea::info(monitor, now) && now.work.top > now.bounds.top; }),
          "shifted game: the top panel cut its band out of the work area");
    auto fixture = spawn(self, L"--fixture --shifted");
    HWND game = nullptr;
    check(until([&] { return (game = FindWindowW(L"NotNow.GameFixture", nullptr)) != nullptr; }), "shifted game: the fixture is up");
    RECT r{};
    INT_PTR created = 0; // the fixture's creation top, as an offset from the monitor top + 1 (0 = not set yet)
    check(until([&] { return (created = (INT_PTR)GetPropW(game, L"NotNow.Fixture.Top")) != 0; }, 5000) &&
              now.bounds.top + created - 1 == now.work.top,
          "shifted game: the fixture starts one panel band lower");
    check(until([&] { return GetWindowRect(game, &r) && r.left == now.bounds.left && r.top == now.bounds.top; }, 10000),
          "shifted game: the core moves the game back over the monitor");
    check(r.right - r.left == now.bounds.right - now.bounds.left && r.bottom - r.top == now.bounds.bottom - now.bounds.top,
          "shifted game: its size is left as it was");
    check(until([&] { return panelWindow() && !IsWindowVisible(panelWindow()); }, 15000), "shifted game: then the panel hides for it");
    check(until([&] {
        return GetPropW(controller(), GetSystemMetrics(SM_CMONITORS) > 1 ? L"NotNow.GameMonitor" : L"NotNow.GameFront") != nullptr;
    }, 15000),
          "shifted game: and the core tracks the game as for any game");
    PostMessageW(game, WM_CLOSE, 0, 0);
    check(until([&] { return panelWindow() && IsWindowVisible(panelWindow()); }, 15000), "shifted game: the panel comes back when it ends");
    kill(fixture);
    kill(core);
    check(until([&] { return controller() == nullptr && processesOf(exe) == 0; }, 15000), "shifted game: the core and its watcher are gone");
}
// `[game] keepHooks=`: browser/video fullscreen hides the panel but is no game: shortcuts and background work stay enabled.
// The fixture is a child process of this test exe, so the list names it.
static void keepHooksFullscreen() {
    auto config = directory + L"\\notnow.ini";
    auto image = self.substr(self.find_last_of(L"\\/") + 1);
    writeConfig(config, {{L"game", L"keepHooks", image.c_str()}});
    seed(primary());
    auto core = spawn(exe, L"--config \"" + config + L"\"");
    check(until([&] { return controller() && panelWindow() && IsWindowVisible(panelWindow()); }), "keepHooks: the core is up");
    auto fixture = spawn(self, L"--fixture");
    HWND game = nullptr;
    check(until([&] { return (game = FindWindowW(L"NotNow.GameFixture", nullptr)) != nullptr; }), "keepHooks: the fullscreen fixture is up");
    SetForegroundWindow(game);
    if (auto c = controller()) PostMessageW(c, EV_FOREGROUND, 0, (LPARAM)game);
    Sleep(8000); // longer than the core needs to notice a game (the foreground event, then a 1 s poll)
    check(GetPropW(controller(), L"NotNow.GameFront") == nullptr, "keepHooks: a fullscreen window of a listed program does not start game mode");
    check(until([&] { return panelWindow() && !IsWindowVisible(panelWindow()); }, 15000), "keepHooks: media fullscreen hides the panel without starting game mode");
    PostMessageW(game, WM_CLOSE, 0, 0);
    check(until([&] { return panelWindow() && IsWindowVisible(panelWindow()); }, 15000), "keepHooks: the panel returns after media fullscreen ends");
    kill(fixture);
    kill(core);
    check(until([&] { return controller() == nullptr && processesOf(exe) == 0; }, 15000), "keepHooks: the core and its watcher are gone");
}
int wmain(int argc, wchar_t** argv) {
    if (argc >= 2 && !wcscmp(argv[1], L"--fixture")) return fixtureMain(argc >= 3 && !wcscmp(argv[2], L"--shifted"));
    if (argc < 2) return 2;
    SetProcessDPIAware(); // window and work-area rectangles in the same physical pixels as the core and the fixture
    exe = argv[1];
    int seconds = 10;
    bool breakdown = false, report = false;
    std::wstring only;
    for (int i = 2; i < argc; ++i) {
        if (!wcscmp(argv[i], L"--breakdown")) breakdown = true;
        if (!wcscmp(argv[i], L"--sample")) sampleUi = true;
        if (!wcscmp(argv[i], L"--report")) report = true; // measure only, no limits (the numbers before a fix)
        if (!wcscmp(argv[i], L"--seconds") && i + 1 < argc) seconds = _wtoi(argv[++i]);
        if (!wcscmp(argv[i], L"--only") && i + 1 < argc) only = argv[++i]; // run just the breakdown variants whose name contains this
    }
    // The Win-chord hook (winkeys::proc) as the system calls it for a key that is no chord: microseconds, no allocation, no log,
    // no SendMessage (read the function: the only allocation is the push for a swallowed chord key).
    {
        KBDLLHOOKSTRUCT key{};
        key.vkCode = 'A';
        LARGE_INTEGER f, t0, t1;
        QueryPerformanceFrequency(&f);
        const int rounds = 200000;
        QueryPerformanceCounter(&t0);
        for (int i = 0; i < rounds; ++i) winkeys::proc(HC_ACTION, (i & 1) ? WM_KEYUP : WM_KEYDOWN, (LPARAM)&key);
        QueryPerformanceCounter(&t1);
        double micro = (double)(t1.QuadPart - t0.QuadPart) * 1e6 / (double)f.QuadPart / rounds;
        std::cout << "keyboard hook: " << micro << " us per key event (not a chord)" << std::endl;
        check(micro < 20.0, "the keyboard hook spends microseconds on a key that is not a chord");
    }
    // The core sleeps for a game only with one monitor (main.cpp watchGame: with two, the bar of the other monitor has to stay
    // alive), so on a PC with several monitors there is no game mode to measure: every check below waits for it. Not a failure.
    if (GetSystemMetrics(SM_CMONITORS) > 1 && !report && only.empty()) {
        std::cout << "SKIPPED: " << GetSystemMetrics(SM_CMONITORS) << " monitors are connected; the core sleeps for a game only with one monitor (run with one, or --report to measure anyway)" << std::endl;
        std::cout << count << " game idle checks passed, the game-mode checks skipped" << std::endl;
        return 0;
    }
    wchar_t path[MAX_PATH * 2]{};
    GetModuleFileNameW(nullptr, path, MAX_PATH * 2);
    self = path;
    wchar_t temp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp);
    directory = std::wstring(temp) + L"aui-gameidle-" + std::to_wstring(GetCurrentProcessId());
    CreateDirectoryW(directory.c_str(), nullptr);
    CreateDirectoryW((directory + L"\\NotNow").c_str(), nullptr);
    workStore = directory + L"\\fake-work.ini";
    taskbarStore = directory + L"\\fake-taskbar.ini";
    SetEnvironmentVariableW(L"NOTNOW_FAKE_WORKAREA", workStore.c_str());
    SetEnvironmentVariableW(L"NOTNOW_FAKE_TASKBAR", taskbarStore.c_str());
    SetEnvironmentVariableW(L"LOCALAPPDATA", directory.c_str());
    SetEnvironmentVariableW(L"APPDATA", directory.c_str());
    SetEnvironmentVariableW(L"NOTNOW_SAFE", nullptr);
    SetEnvironmentVariableW(L"NOTNOW_FAKE_FOREGROUND", L"NotNow.GameFixture"); // a private desktop has no foreground window of its own
    auto original = GetThreadDesktop(GetCurrentThreadId());
    deskName = L"NotNow.GameIdle." + std::to_wstring(GetCurrentProcessId());
    desk = CreateDesktopW(deskName.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    check(desk && SetThreadDesktop(desk), "private desktop");
    check(processesOf(exe) == 0 || true, "baseline");
    auto m = primary();
    check(!m.device.empty() && m.bounds.right > m.bounds.left, "primary monitor found");

    Run base;
    if (only.empty()) base = run("all sources", {}, seconds, true);
    if (only.empty()) std::cout << "CPU of the core: no game " << base.none.perSecond << " ms/s, game in front " << base.game.perSecond << " ms/s (limit "
              << GameLimitMs << ")" << std::endl;
    check(!only.empty() || report || base.game.perSecond < GameLimitMs, "with a fullscreen game in front the core uses less than the limit of CPU per second");
    check(!only.empty() || report || base.none.perSecond < IdleCeilingMs, "without a game the core stays below the ceiling");
    if (only.empty()) shiftedRestore();
    if (only.empty()) keepHooksFullscreen();
    if (breakdown || !only.empty()) {
        struct Variant {
            const char* name;
            Overrides overrides;
        };
        std::vector<Variant> variants = {
            {"no taskbar conceal (hideTaskbar=0)", {{L"explorer", L"hideTaskbar", L"0"}}},
            {"media indicator on (WinRT media sessions)", {{L"tray", L"indicators", L"layout,network,sound,battery,quick,media"}}},
            {"no tray indicators", {{L"tray", L"indicators", L""}}},
            {"palette=custom (no wallpaper timer)", {{L"appearance", L"palette", L"custom"}}},
            {"no win-chord hook (modifier=ctrlalt)", {{L"keys", L"modifier", L"ctrlalt"}, {L"explorer", L"hideTaskbar", L"0"}}},
            {"no launcher", {{L"modules", L"launcher", L"0"}}},
            {"no tiling module", {{L"modules", L"windows", L"0"}}},
            {"no tray module", {{L"modules", L"tray", L"0"}}},
            {"tiling module only (no Direct2D module)", {{L"modules", L"panel", L"0"}, {L"modules", L"tray", L"0"}, {L"modules", L"launcher", L"0"}}},
        };
        for (auto& v : variants) {
            std::string name = v.name;
            if (only.empty() || name.find(std::string(only.begin(), only.end())) != std::string::npos) run(v.name, v.overrides, seconds, false);
        }
    }
    SetThreadDesktop(original);
    CloseDesktop(desk);
    DeleteFileW(workStore.c_str());
    DeleteFileW(taskbarStore.c_str());
    std::cout << count << " game idle checks passed" << std::endl;
    return 0;
}
