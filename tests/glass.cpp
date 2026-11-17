// Experimental glass look, smoke test on a private desktop: with `[appearance] glass=1` the panel gets a companion
// window (NotNow.Glass) exactly under its bar and just below it in z-order; with glass=0 there is none. The blur itself
// cannot be seen from here (a private desktop is not composed to a screen): glass_probe.cpp is the visual check.
//   glass-tests.exe <NotNow.exe>
#include "suite_lock.hpp"
#include "../src/common.hpp"
#include <functional>
#include <iostream>
static int count = 0;
static void check(bool ok, const char* name) {
    ++count;
    if (!ok) {
        std::cout << "FAIL " << name << std::endl;
        ExitProcess(1);
    }
}
static void pump() {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
}
static bool until(const std::function<bool()>& condition, int ms = 30000) {
    for (ULONGLONG end = GetTickCount64() + ms; GetTickCount64() < end;) {
        pump();
        if (condition()) return true;
        Sleep(25);
    }
    return condition();
}
int wmain(int argc, wchar_t** argv) {
    SuiteLock suiteLock; // one system-touching test run at a time (suite_lock.hpp)
    if (argc < 2) return 2;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    std::wstring exe = argv[1];
    wchar_t temp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp);
    auto config = std::wstring(temp) + L"aui-glass-" + std::to_wstring(GetCurrentProcessId()) + L".ini";
    auto original = GetThreadDesktop(GetCurrentThreadId());
    auto name = L"NotNow.Glass.Test." + std::to_wstring(GetCurrentProcessId());
    auto desk = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    check(desk && SetThreadDesktop(desk), "private desktop");
    for (int mode : {2, 1, 0}) {
        int glass = mode != 0;
        int islands = mode == 2;
        DeleteFileW(config.c_str());
        auto put = [&](const wchar_t* section, const wchar_t* key, const wchar_t* value) {
            WritePrivateProfileStringW(section, key, value, config.c_str());
        };
        put(L"modules", L"windows", L"0");
        put(L"modules", L"panel", L"1");
        put(L"modules", L"launcher", L"0");
        put(L"modules", L"tray", L"0");
        put(L"keys", L"emergency", L"Ctrl+Alt+Shift+F10");
        put(L"recovery", L"explorerOnCrash", L"0");
        put(L"appearance", L"palette", glass ? L"clarity" : L"aether"); // the blur belongs to the Liquid theme only
        put(L"appearance", L"glass", glass ? L"1" : L"0");
        put(L"appearance", L"panelIslands", islands ? L"1" : L"0");
        STARTUPINFOW si{sizeof(si)};
        si.lpDesktop = (LPWSTR)name.c_str();
        PROCESS_INFORMATION pi{};
        auto command = L"\"" + exe + L"\" --shell --config \"" + config + L"\"";
        auto folder = exe.substr(0, exe.find_last_of(L"\\/"));
        check(CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, folder.c_str(), &si, &pi), "core starts");
        check(until([] { return FindWindowW(L"NotNow.Panel", nullptr) != nullptr; }), "panel appears");
        if (mode == 2) {
            std::vector<HWND> backdrops;
            check(until([&] {
                backdrops.clear();
                EnumDesktopWindows(desk, [](HWND w, LPARAM l) -> BOOL {
                    auto list = (std::vector<HWND>*)l;
                    wchar_t cls[64]{};
                    if (GetClassNameW(w, cls, 64) && !wcscmp(cls, L"NotNow.Glass") && IsWindowVisible(w)) list->push_back(w);
                    return TRUE;
                }, (LPARAM)&backdrops);
                return backdrops.size() >= 2;
            }, 15000), "glass+islands: multiple companion windows appear");
            // One panel per monitor: each companion must lie inside the panel of its own monitor (FindWindowW gives just one of them).
            std::vector<HWND> panels;
            EnumDesktopWindows(desk, [](HWND w, LPARAM l) -> BOOL {
                auto list = (std::vector<HWND>*)l;
                wchar_t cls[64]{};
                if (GetClassNameW(w, cls, 64) && !wcscmp(cls, L"NotNow.Panel") && IsWindowVisible(w)) list->push_back(w);
                return TRUE;
            }, (LPARAM)&panels);
            for (auto b : backdrops) {
                HWND panel = nullptr;
                for (auto q : panels)
                    if (MonitorFromWindow(q, MONITOR_DEFAULTTONEAREST) == MonitorFromWindow(b, MONITOR_DEFAULTTONEAREST)) panel = q;
                check(panel != nullptr, "glass+islands: a panel on the companion's monitor");
                RECT p{}, r{};
                if (panel) GetWindowRect(panel, &p);
                GetWindowRect(b, &r);
                check(r.left >= p.left && r.top >= p.top && r.right <= p.right && r.bottom <= p.bottom,
                      "glass+islands: companion lies inside panel band");
                check((GetWindowLongW(b, GWL_EXSTYLE) & (WS_EX_TRANSPARENT | WS_EX_NOACTIVATE)) == (WS_EX_TRANSPARENT | WS_EX_NOACTIVATE),
                      "glass+islands: companion is transparent & noactivate");
            }
        } else if (mode == 1) {
            HWND backdrop = nullptr;
            check(until([&] { return (backdrop = FindWindowW(L"NotNow.Glass", nullptr)) && IsWindowVisible(backdrop); }, 15000), "glass: companion window appears");
            HWND panel = FindWindowW(L"NotNow.Panel", nullptr);
            RECT b{}, p{};
            GetWindowRect(backdrop, &b);
            GetWindowRect(panel, &p);
            check(b.left >= p.left && b.top >= p.top && b.right <= p.right && b.bottom <= p.bottom && b.right - b.left > 100 && b.bottom - b.top > 20,
                  "glass: the companion lies inside the panel band (the bar)");
            check((GetWindowLongW(backdrop, GWL_EXSTYLE) & (WS_EX_TRANSPARENT | WS_EX_NOACTIVATE)) == (WS_EX_TRANSPARENT | WS_EX_NOACTIVATE),
                  "glass: the companion is never hit and never activated");
            check(GetWindow(backdrop, GW_HWNDPREV) == panel, "glass: the companion sits directly under the panel in z-order");
        } else {
            Sleep(1500);
            pump();
            check(FindWindowW(L"NotNow.Glass", nullptr) == nullptr, "no glass: no companion window");
        }
        TerminateProcess(pi.hProcess, 99);
        WaitForSingleObject(pi.hProcess, 5000);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        Sleep(500);
    }
    DeleteFileW(config.c_str());
    SetThreadDesktop(original);
    CloseDesktop(desk);
    std::cout << count << " glass smoke checks passed" << std::endl;
    return 0;
}
