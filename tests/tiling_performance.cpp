#include "suite_lock.hpp"
#include "../src/common.hpp"
#include "../src/tiling_tree.hpp"
#include <imm.h>
#include <psapi.h>
#include <functional>
#include <iomanip>
#include <iostream>
#include <stdexcept>

namespace performance {
static unsigned checks = 0;
static uint64_t positionChanges = 0;
static LARGE_INTEGER frequency{};

static void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
    ++checks;
}

static double clockMilliseconds() {
    LARGE_INTEGER counter{};
    QueryPerformanceCounter(&counter);
    return double(counter.QuadPart) * 1000.0 / double(frequency.QuadPart);
}

static void pump() {
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}

static void wait(unsigned milliseconds) {
    auto deadline = GetTickCount64() + milliseconds;
    do {
        pump();
        MsgWaitForMultipleObjectsEx(0, nullptr, 1, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    } while (GetTickCount64() < deadline);
    pump();
}

static bool until(const std::function<bool()>& predicate, unsigned timeout = 10000) {
    auto deadline = GetTickCount64() + timeout;
    do {
        pump();
        if (predicate()) return true;
        MsgWaitForMultipleObjectsEx(0, nullptr, 1, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    } while (GetTickCount64() < deadline);
    return false;
}

static LRESULT CALLBACK fixture(HWND window, UINT message, WPARAM first, LPARAM second) {
    if (message == WM_WINDOWPOSCHANGED) {
        auto position = reinterpret_cast<const WINDOWPOS*>(second);
        if (!(position->flags & SWP_NOMOVE) || !(position->flags & SWP_NOSIZE)) ++positionChanges;
    }
    return DefWindowProcW(window, message, first, second);
}

static uint64_t ticks(FILETIME value) {
    return (uint64_t(value.dwHighDateTime) << 32) | value.dwLowDateTime;
}

struct Snapshot {
    double milliseconds = 0;
    uint64_t cpu = 0;
    uint64_t positions = 0;
    SIZE_T privateBytes = 0;
    DWORD handles = 0;
    DWORD userObjects = 0;
    DWORD gdiObjects = 0;
};

static Snapshot snapshot(HANDLE process) {
    FILETIME creation{}, exit{}, kernel{}, user{};
    PROCESS_MEMORY_COUNTERS_EX memory{};
    memory.cb = sizeof(memory);
    Snapshot result;
    require(GetProcessTimes(process, &creation, &exit, &kernel, &user) != 0, "read child CPU times");
    require(GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory)) != 0,
            "read child private bytes");
    require(GetProcessHandleCount(process, &result.handles) != 0, "read child handle count");
    result.cpu = ticks(kernel) + ticks(user);
    result.privateBytes = memory.PrivateUsage;
    result.positions = positionChanges;
    result.userObjects = GetGuiResources(process, GR_USEROBJECTS);
    result.gdiObjects = GetGuiResources(process, GR_GDIOBJECTS);
    result.milliseconds = clockMilliseconds();
    return result;
}

struct Environment {
    HDESK original = nullptr;
    HDESK desktop = nullptr;
    PROCESS_INFORMATION child{};
    HANDLE watcher = nullptr;
    HWND controller = nullptr;
    std::wstring profile;
    bool profileOwned = false;
    std::vector<HWND> windows;
    std::vector<RECT> expected;
    std::string phase;
    std::wstring failureLog;

    ~Environment() {
        if (std::uncaught_exceptions()) {
            std::cerr << "Measurement context: " << phase << std::endl;
            for (size_t index = 0; index < windows.size(); ++index) {
                RECT actual{};
                GetWindowRect(windows[index], &actual);
                auto target = index < expected.size() ? expected[index] : RECT{};
                std::cerr << "fixture=" << index << " actual=" << actual.left << ',' << actual.top << ','
                          << actual.right << ',' << actual.bottom << " expected=" << target.left << ','
                          << target.top << ',' << target.right << ',' << target.bottom
                          << " floating=" << bool(GetPropW(windows[index], L"Shellarchy.Floating"))
                          << " managed=" << bool(GetPropW(windows[index], L"Shellarchy.Managed"))
                          << " visible=" << IsWindowVisible(windows[index]) << " iconic=" << IsIconic(windows[index])
                          << std::endl;
            }
            if (profileOwned) CopyFileW((profile + L".log").c_str(), failureLog.c_str(), FALSE);
        }
        if (controller && IsWindow(controller)) PostMessageW(controller, WM_CLOSE, 0, 0);
        if (child.hProcess) {
            until([&] { return WaitForSingleObject(child.hProcess, 0) == WAIT_OBJECT_0; }, 15000);
            if (WaitForSingleObject(child.hProcess, 0) != WAIT_OBJECT_0) {
                TerminateProcess(child.hProcess, 99);
                WaitForSingleObject(child.hProcess, 3000);
            }
            CloseHandle(child.hProcess);
            CloseHandle(child.hThread);
        }
        if (watcher) {
            until([&] { return WaitForSingleObject(watcher, 0) == WAIT_OBJECT_0; }, 15000);
            CloseHandle(watcher);
        }
        for (auto window : windows) DestroyWindow(window);
        if (profileOwned) {
            DeleteFileW(profile.c_str());
            DeleteFileW((profile + L".log").c_str());
        }
        if (desktop) {
            SetThreadDesktop(original);
            CloseDesktop(desktop);
        }
    }
};

static bool geometry(const Environment& environment, const std::vector<RECT>& expected) {
    for (size_t index = 0; index < expected.size(); ++index) {
        RECT actual{};
        if (!GetWindowRect(environment.windows[index], &actual) || !EqualRect(&actual, &expected[index])) return false;
    }
    return true;
}

static double percentile(std::vector<double> samples, unsigned percent) {
    require(!samples.empty(), "percentile has samples");
    std::sort(samples.begin(), samples.end());
    return samples[(samples.size() * percent + 99) / 100 - 1];
}

static void commands(Environment& environment, const std::vector<RECT>& expected) {
    if (expected.size() < 2) return;
    tiletree::Solution solution;
    for (size_t index = 0; index < expected.size(); ++index) {
        const auto& rectangle = expected[index];
        solution.placements.push_back({index + 1, {rectangle.left, rectangle.top,
            rectangle.right - rectangle.left, rectangle.bottom - rectangle.top}});
    }
    tiletree::WindowId neighbor = 0;
    int swapCommand = 0;
    for (auto candidate : {std::make_pair(tiletree::Direction::Right, SwapRight),
                           std::make_pair(tiletree::Direction::Down, SwapDown),
                           std::make_pair(tiletree::Direction::Left, SwapLeft),
                           std::make_pair(tiletree::Direction::Up, SwapUp)}) {
        neighbor = tiletree::neighbor(solution, 1, candidate.first);
        if (neighbor) { swapCommand = candidate.second; break; }
    }
    require(neighbor != 0, "native smart geometry has a directional neighbor");
    auto swapped = expected;
    std::swap(swapped.front(), swapped[size_t(neighbor - 1)]);
    std::vector<double> swapSamples, undoSamples;
    for (int sample = -2; sample < 20; ++sample) {
        auto start = clockMilliseconds();
        require(PostMessageW(environment.controller, EV_COMMAND, swapCommand, LPARAM(environment.windows.front())) != 0,
                "queue real directional swap command");
        require(until([&] { return geometry(environment, swapped); }), "directional swap reaches every expected native rectangle");
        auto elapsed = clockMilliseconds() - start;
        if (sample >= 0) swapSamples.push_back(elapsed);
        wait(110);
        start = clockMilliseconds();
        require(PostMessageW(environment.controller, EV_COMMAND, UndoTiling, 0) != 0, "queue real undo command");
        require(until([&] { return geometry(environment, expected); }), "undo restores every expected native rectangle");
        elapsed = clockMilliseconds() - start;
        if (sample >= 0) undoSamples.push_back(elapsed);
        wait(110);
    }
    for (const auto& metric : {std::make_pair("smart_swap", swapSamples), std::make_pair("smart_undo", undoSamples)})
        std::cout << "command," << metric.first << ',' << expected.size() << ',' << metric.second.size() << ','
                  << percentile(metric.second, 50) << ',' << percentile(metric.second, 95) << ','
                  << *std::max_element(metric.second.begin(), metric.second.end()) << std::endl;
}

static void run(const std::wstring& executable, bool fullUi) {
    Environment environment;
    auto root = executable.substr(0, executable.find_last_of(L"\\/"));
    environment.profile = root + L"\\performance-" + std::to_wstring(GetCurrentProcessId()) + L".ini";
    environment.failureLog = root + (fullUi ? L"\\tiling-performance-diagnostic-full-ui.log" :
                                             L"\\tiling-performance-diagnostic-windows.log");
    require(GetFileAttributesW(environment.profile.c_str()) == INVALID_FILE_ATTRIBUTES, "unique benchmark profile");
    environment.profileOwned = true;
    auto write = [&](const wchar_t* section, const wchar_t* key, const wchar_t* value) {
        require(WritePrivateProfileStringW(section, key, value, environment.profile.c_str()) != 0,
                "write isolated benchmark configuration");
    };
    for (auto module : {L"panel", L"launcher", L"tray"}) write(L"modules", module, fullUi ? L"1" : L"0");
    write(L"modules", L"windows", L"1");
    write(L"windows", L"layout", L"smart");
    write(L"windows", L"smartMinWidth", L"0");
    write(L"windows", L"smartMinHeight", L"0");
    write(L"windows", L"floatClasses", L"");
    write(L"windows", L"gameFloat", L"0");
    write(L"windows", L"unfocusedGraceMs", L"0");
    write(L"keys", L"modifier", L"ctrlalt");
    write(L"keys", L"emergency", L"Ctrl+Alt+Shift+F12");
    write(L"recovery", L"explorerOnCrash", L"0");
    write(L"launcher", L"storeApps", L"0");
    environment.original = GetThreadDesktop(GetCurrentThreadId());
    auto desktopName = L"Shellarchy.Performance." + std::to_wstring(GetCurrentProcessId());
    environment.desktop = CreateDesktopW(desktopName.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    require(environment.desktop && SetThreadDesktop(environment.desktop), "create private benchmark desktop");
    require(ImmDisableIME(DWORD(-1)) != 0, "avoid shared IME lock in fixture process");
    WNDCLASSW windowClass{};
    windowClass.lpfnWndProc = fixture;
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.lpszClassName = L"Shellarchy.PerformanceFixture";
    require(RegisterClassW(&windowClass) != 0, "register benchmark fixture");
    STARTUPINFOW startup{sizeof(startup)};
    startup.lpDesktop = desktopName.data();
    auto command = L"\"" + executable + L"\" --shell --config \"" + environment.profile + L"\"";
    require(CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr,
                           root.c_str(), &startup, &environment.child) != 0, "start real core on private desktop");
    require(until([&] {
        environment.controller = FindWindowW(L"Shellarchy.Controller", nullptr);
        return environment.controller && GetPropW(environment.controller, L"Shellarchy.ConfigRevision") &&
               FindWindowW(L"Shellarchy.Windows", nullptr) && (!fullUi || FindWindowW(L"Shellarchy.Launcher", nullptr));
    }, 45000), "wait for initialized core and selected modules");
    require(until([&] {
        auto recovery = FindWindowW(L"Shellarchy.Recovery", nullptr);
        DWORD process = 0;
        if (recovery) GetWindowThreadProcessId(recovery, &process);
        if (process) environment.watcher = OpenProcess(SYNCHRONIZE, FALSE, process);
        return environment.watcher != nullptr;
    }), "retain benchmark recovery watcher for cleanup");
    SYSTEM_INFO system{};
    GetSystemInfo(&system);
    std::cout << "profile=" << (fullUi ? "full-ui" : "windows-only")
              << ", logical_processors=" << system.dwNumberOfProcessors
              << ", latency=external displacement + queued refresh to all native rectangles restored"
              << ", CPU_percent=one logical CPU, excludes watcher/fixture/DWM"
              << ", comfort_minimum=0, polling_request_ms=1\n";
    std::cout << "mode,windows,samples,p50_ms,p95_ms,max_ms,idle_ms,cpu_ms,cpu_percent,"
                 "idle_position_changes,private_MiB,handles,user_objects,gdi_objects\n";
    for (auto commandId : {LayoutMaster, LayoutGrid, LayoutSmart}) {
        const char* modeName = commandId == LayoutSmart ? "smart" : commandId == LayoutGrid ? "grid" : "master";
        for (auto window : environment.windows) DestroyWindow(window);
        environment.windows.clear();
        PostMessageW(environment.controller, EV_REFRESH, 0, 0);
        wait(350);
        PostMessageW(environment.controller, EV_COMMAND, commandId, 0);
        const wchar_t* modeValue = commandId == LayoutSmart ? L"smart" : commandId == LayoutGrid ? L"grid" : L"master";
        require(until([&] { return ini(environment.profile.c_str(), L"windows", L"layout") == modeValue; }),
                "selected layout persisted in isolated profile");
        for (int windowCount : {1, 2, 3, 5, 7, 10, 20}) {
            environment.phase = std::string(modeName) + ", windows=" + std::to_string(windowCount);
            while (int(environment.windows.size()) < windowCount) {
                auto window = CreateWindowExW(0, windowClass.lpszClassName, L"Performance fixture",
                    WS_OVERLAPPEDWINDOW | WS_VISIBLE, 90, 90, 400, 300, nullptr, nullptr, windowClass.hInstance, nullptr);
                require(window != nullptr, "create native benchmark window");
                environment.windows.push_back(window);
            }
            PostMessageW(environment.controller, EV_REFRESH, 0, 0);
            require(until([&] {
                for (auto window : environment.windows)
                    if (!GetPropW(window, L"Shellarchy.Managed") || GetPropW(window, L"Shellarchy.Floating")) return false;
                return true;
            }), "all benchmark windows managed without floating fallback");
            wait(600);
            std::vector<RECT> expected(environment.windows.size());
            for (size_t index = 0; index < expected.size(); ++index)
                require(GetWindowRect(environment.windows[index], &expected[index]) != 0, "capture native layout geometry");
            environment.expected = expected;
            std::vector<double> samples;
            auto sampleCount = windowCount == 3 || windowCount == 20 ? 40 : 10;
            for (int sample = -2; sample < sampleCount; ++sample) {
                environment.phase = std::string(modeName) + ", windows=" + std::to_string(windowCount) +
                                    ", sample=" + std::to_string(sample);
                auto index = size_t(sample + 2) % environment.windows.size();
                auto rectangle = expected[index];
                auto start = clockMilliseconds();
                require(SetWindowPos(environment.windows[index], nullptr, rectangle.left + 17, rectangle.top + 13, 0, 0,
                    SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE) != 0, "displace native fixture");
                require(!geometry(environment, expected), "displacement changes actual geometry");
                require(PostMessageW(environment.controller, EV_REFRESH, 0, 0) != 0, "queue measured refresh");
                require(until([&] { return geometry(environment, expected); }), "all native rectangles converge to baseline");
                auto elapsed = clockMilliseconds() - start;
                if (sample >= 0) samples.push_back(elapsed);
                wait(110);
            }
            wait(500);
            auto before = snapshot(environment.child.hProcess);
            wait(windowCount == 3 || windowCount == 20 ? 3000 : 500);
            auto after = snapshot(environment.child.hProcess);
            auto duration = after.milliseconds - before.milliseconds;
            auto cpuMilliseconds = double(after.cpu - before.cpu) / 10000.0;
            require(WaitForSingleObject(environment.child.hProcess, 0) == WAIT_TIMEOUT, "core remains alive during measurement");
            require(geometry(environment, expected), "idle geometry remains stable");
            require(after.positions == before.positions, "no native reposition loop during idle sample");
            std::cout << modeName << ',' << windowCount << ',' << samples.size() << ','
                      << percentile(samples, 50) << ',' << percentile(samples, 95) << ','
                      << *std::max_element(samples.begin(), samples.end()) << ',' << duration << ','
                      << cpuMilliseconds << ',' << cpuMilliseconds * 100.0 / duration << ','
                      << after.positions - before.positions << ',' << double(after.privateBytes) / (1024 * 1024)
                      << ',' << after.handles << ',' << after.userObjects << ',' << after.gdiObjects << std::endl;
            if (commandId == LayoutSmart && (windowCount == 3 || windowCount == 20)) commands(environment, expected);
        }
    }
    require(PostMessageW(environment.controller, WM_CLOSE, 0, 0) != 0, "request measured core shutdown");
    require(until([&] { return WaitForSingleObject(environment.child.hProcess, 0) == WAIT_OBJECT_0; }, 15000),
            "measured core exits without forced termination");
    DWORD exitCode = 99;
    require(GetExitCodeProcess(environment.child.hProcess, &exitCode) && exitCode == 0, "measured core exits cleanly");
    require(until([&] { return WaitForSingleObject(environment.watcher, 0) == WAIT_OBJECT_0; }, 15000),
            "measurement leaves no recovery watcher");
    environment.controller = nullptr;
    std::cout << checks << " performance correctness checks passed; timing values are observations, not universal budgets"
              << std::endl;
}
}

int wmain(int argumentCount, wchar_t** arguments) {
    SuiteLock suiteLock; // one system-touching test run at a time (suite_lock.hpp)
    if (argumentCount < 2 || argumentCount > 3 ||
        (argumentCount == 3 && wcscmp(arguments[2], L"--full-ui"))) return 2;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    QueryPerformanceFrequency(&performance::frequency);
    std::cout << std::fixed << std::setprecision(3);
    try {
        performance::run(arguments[1], argumentCount == 3);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL performance: " << error.what() << ", Win32=" << GetLastError() << std::endl;
        return 1;
    }
}
