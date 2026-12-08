#pragma once
#include "../src/common.hpp"
#include "../src/window_cloak.hpp"
#include "../src/workarea.hpp"
#include "../src/recovery_journal.hpp"
#include <functional>
#include <string>

namespace recoverystages {

struct Env {
    std::wstring exe;
    std::wstring config;
    std::wstring workStore;
    std::wstring taskbarStore;
    std::wstring snapStore;
    std::wstring journalFile;
    workarea::Monitor monitor;
    RECT realWorkBefore{};
    int baselineProcesses = 0;
    std::function<void()> pump;
    std::function<bool(const std::function<bool()>&, int)> until;
    std::function<void(const workarea::Monitor&, int)> seed;
    std::function<PROCESS_INFORMATION(const std::wstring&)> spawn;
    std::function<int(const std::wstring&)> runToEnd;
    std::function<int(const std::wstring&)> processesOf;
    std::function<workarea::Monitor()> primary;
    std::function<int()> flags;
    std::function<std::wstring()> snapIs;
    std::function<RECT(const workarea::Monitor&, int)> beside;
    std::function<bool(const RECT&, const RECT&)> sameRect;
    std::function<RECT()> realWork;
    std::function<void(bool, const char*)> check;
};

inline void writeStageConfig(const std::wstring& config, const wchar_t* motionMode, const wchar_t* motionSpeed) {
    DeleteFileW(config.c_str());
    auto put = [&](const wchar_t* s, const wchar_t* k, const wchar_t* v) {
        WritePrivateProfileStringW(s, k, v, config.c_str());
    };
    for (auto name : {L"windows", L"panel", L"tray"}) put(L"modules", name, L"1");
    put(L"modules", L"launcher", L"0");
    put(L"launcher", L"fileIndex", L"0");
    put(L"clipboard", L"enabled", L"0");
    put(L"notifications", L"systemToasts", L"0");
    put(L"media", L"mode", L"off");
    put(L"keys", L"modifier", L"ctrlalt");
    put(L"keys", L"emergency", L"Ctrl+Alt+Shift+F11");
    put(L"recovery", L"explorerOnCrash", L"0");
    put(L"explorer", L"hideTaskbar", L"1");
    put(L"windows", L"disableSnap", L"1");
    put(L"windows", L"layout", L"master");
    put(L"windows", L"motion", motionMode);
    put(L"windows", L"gameFloat", L"1");
    put(L"windows", L"autoMinimizeGames", L"0");
    put(L"tray", L"takeover", L"1");
    put(L"appearance", L"panelPosition", L"top");
    put(L"appearance", L"motionSpeed", motionSpeed);
}

inline RECT rectOf(HWND w) {
    RECT r{};
    GetWindowRect(w, &r);
    return r;
}

inline void verifyFullRestore(Env& env, HWND a, HWND b, const RECT& origA, const RECT& origB, const char* label) {
    std::string prefix(label);
    bool restoredState = env.until([&] {
        journal::State x;
        return journal::read(env.journalFile, x) == journal::Load::Missing && env.flags() == 2 &&
               env.sameRect(env.primary().work, env.beside(env.monitor, 48));
    }, 20000);
    env.check(restoredState, (prefix + ": watcher restored work area, taskbar and journal").c_str());
    env.check(env.until([&] { return env.snapIs() == L"1 - 1 0 "; }, 5000),
              (prefix + ": watcher restored Snap switches").c_str());
    auto winRecovered = [&](HWND w, const RECT& orig) {
        return env.until([&] {
            if (!IsWindowVisible(w) || cloak::cloakedNow(w)) return false;
            if (GetPropW(w, L"NotNow.Managed") || GetPropW(w, L"NotNow.Hidden") || GetPropW(w, cloak::MotionMark) ||
                GetPropW(w, cloak::WorkspaceMark) || GetPropW(w, cloak::ClipMark) || GetPropW(w, cloak::BorderMark))
                return false;
            return env.sameRect(rectOf(w), orig);
        }, 10000);
    };
    if (a) env.check(winRecovered(a, origA), (prefix + ": fixture A visibility, cloaks and position restored").c_str());
    if (b) env.check(winRecovered(b, origB), (prefix + ": fixture B visibility, cloaks and position restored").c_str());
    env.check(!FindWindowW(L"NotNow.TileGhost", nullptr) && !FindWindowW(L"NotNow.DragOverlay", nullptr) &&
                  !FindWindowW(L"NotNow.TileFrame", nullptr),
              (prefix + ": no ghost plates or overlay windows left behind").c_str());
    env.check(env.until([&] { return env.processesOf(env.exe) == env.baselineProcesses; }, 10000),
              (prefix + ": no NotNow process left behind").c_str());
    env.check(env.sameRect(env.realWork(), env.realWorkBefore), (prefix + ": host real work area untouched").c_str());
}

inline void runStageKillTests(Env& env) {
    auto waitFor = [&](const std::function<bool()>& fn, int ms = 20000) { return env.until(fn, ms); };
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
    wc.lpszClassName = L"NotNow.RecoveryStageFixture";
    RegisterClassW(&wc);

    const auto& b = env.monitor.bounds;
    RECT origA{b.left + 80, b.top + 120, b.left + 520, b.top + 480};
    RECT origB{b.left + 560, b.top + 160, b.left + 980, b.top + 520};

    // --- Stage A: Kill core right mid-glide ---
    {
        writeStageConfig(env.config, L"system", L"calm");
        env.seed(env.monitor, 2);
        HWND wA = CreateWindowExW(0, wc.lpszClassName, L"StageGlideA", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                  origA.left, origA.top, origA.right - origA.left, origA.bottom - origA.top,
                                  nullptr, nullptr, wc.hInstance, nullptr);
        HWND wB = CreateWindowExW(0, wc.lpszClassName, L"StageGlideB", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                  origB.left, origB.top, origB.right - origB.left, origB.bottom - origB.top,
                                  nullptr, nullptr, wc.hInstance, nullptr);
        env.check(wA && wB, "glide stage: fixture windows created");
        auto pi = env.spawn(L"--config \"" + env.config + L"\"");
        HWND ctrl = nullptr;
        env.check(waitFor([&] {
                      ctrl = FindWindowW(L"NotNow.Controller", nullptr);
                      return ctrl && FindWindowW(L"NotNow.Windows", nullptr) &&
                             (UINT_PTR)GetPropW(wA, L"NotNow.Managed") == pi.dwProcessId &&
                             (UINT_PTR)GetPropW(wB, L"NotNow.Managed") == pi.dwProcessId &&
                             !env.sameRect(rectOf(wA), origA) && !(UINT_PTR)GetPropW(ctrl, L"NotNow.TileGliding");
                  }),
                  "glide stage: shell tiled both fixtures before glide trigger");
        // Trigger a master ratio resize glide and wait for glide or ghost plate in flight.
        PostMessageW(ctrl, EV_COMMAND, GrowMaster, 0);
        bool sawGlide = false;
        for (ULONGLONG end = GetTickCount64() + 5000; GetTickCount64() < end;) {
            env.pump();
            if ((UINT_PTR)GetPropW(ctrl, L"NotNow.TileGliding") > 0 || FindWindowW(L"NotNow.TileGhost", nullptr) ||
                GetPropW(wA, cloak::MotionMark) || GetPropW(wB, cloak::MotionMark)) {
                sawGlide = true;
                break;
            }
            Sleep(1);
        }
        env.check(sawGlide, "glide stage: observed active glide or ghost plate before terminate");
        TerminateProcess(pi.hProcess, 99);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        verifyFullRestore(env, wA, wB, origA, origB, "glide stage");
        DestroyWindow(wA);
        DestroyWindow(wB);
        env.pump();
    }

    // --- Stage B: Kill core during workspace transfer + move/drag ---
    {
        writeStageConfig(env.config, L"off", L"normal");
        env.seed(env.monitor, 2);
        HWND wA = CreateWindowExW(0, wc.lpszClassName, L"StageMoveA", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                  origA.left, origA.top, origA.right - origA.left, origA.bottom - origA.top,
                                  nullptr, nullptr, wc.hInstance, nullptr);
        HWND wB = CreateWindowExW(0, wc.lpszClassName, L"StageMoveB", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                  origB.left, origB.top, origB.right - origB.left, origB.bottom - origB.top,
                                  nullptr, nullptr, wc.hInstance, nullptr);
        env.check(wA && wB, "move stage: fixture windows created");
        auto pi = env.spawn(L"--config \"" + env.config + L"\"");
        HWND ctrl = nullptr;
        env.check(waitFor([&] {
                      ctrl = FindWindowW(L"NotNow.Controller", nullptr);
                      return ctrl && FindWindowW(L"NotNow.Windows", nullptr) &&
                             (UINT_PTR)GetPropW(wA, L"NotNow.Managed") == pi.dwProcessId &&
                             (UINT_PTR)GetPropW(wB, L"NotNow.Managed") == pi.dwProcessId;
                  }),
                  "move stage: shell adopted both fixtures");
        AllowSetForegroundWindow(ASFW_ANY);
        SetForegroundWindow(wB);
        PostMessageW(ctrl, EV_COMMAND, MoveWorkspace + 1, (LPARAM)wB);
        env.check(waitFor([&] {
                      return (!IsWindowVisible(wB) || cloak::cloakedNow(wB)) &&
                             (GetPropW(wB, L"NotNow.Hidden") || GetPropW(wB, cloak::WorkspaceMark));
                  }),
                  "move stage: fixture B transferred and hidden/cloaked on workspace 2");
        // Signal mid-move drag state for fixture A (Windows notifies shell via EVENT_SYSTEM_MOVESIZESTART / foreground swap).
        SetForegroundWindow(wA);
        SetWindowPos(wA, nullptr, origA.left + 40, origA.top + 40, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        NotifyWinEvent(EVENT_SYSTEM_MOVESIZESTART, wA, OBJID_WINDOW, CHILDID_SELF);
        env.until([&] { return FindWindowW(L"NotNow.DragOverlay", nullptr) != nullptr; }, 400);
        TerminateProcess(pi.hProcess, 99);
        NotifyWinEvent(EVENT_SYSTEM_MOVESIZEEND, wA, OBJID_WINDOW, CHILDID_SELF);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        verifyFullRestore(env, wA, wB, origA, origB, "move stage");
        DestroyWindow(wA);
        DestroyWindow(wB);
        env.pump();
    }

    // --- Stage C: Kill core during active fullscreen game mode ---
    {
        writeStageConfig(env.config, L"off", L"normal");
        env.seed(env.monitor, 2);
        HWND wDesktop = CreateWindowExW(0, wc.lpszClassName, L"StageGameDesktop", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                        origA.left, origA.top, origA.right - origA.left, origA.bottom - origA.top,
                                        nullptr, nullptr, wc.hInstance, nullptr);
        env.check(wDesktop != nullptr, "game stage: desktop fixture created");
        WNDCLASSW gwc{};
        gwc.lpfnWndProc = DefWindowProcW;
        gwc.hInstance = wc.hInstance;
        gwc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
        gwc.lpszClassName = L"NotNow.GameFixture";
        RegisterClassW(&gwc);
        SetEnvironmentVariableW(L"NOTNOW_FAKE_FOREGROUND", L"NotNow.GameFixture");
        auto pi = env.spawn(L"--config \"" + env.config + L"\"");
        HWND ctrl = nullptr;
        env.check(waitFor([&] {
                      ctrl = FindWindowW(L"NotNow.Controller", nullptr);
                      return ctrl && FindWindowW(L"NotNow.Windows", nullptr) &&
                             (UINT_PTR)GetPropW(wDesktop, L"NotNow.Managed") == pi.dwProcessId &&
                             !env.sameRect(rectOf(wDesktop), origA);
                  }),
                  "game stage: desktop fixture managed and tiled");
        HWND wGame = CreateWindowExW(0, gwc.lpszClassName, L"StageGameFullscreen", WS_POPUP | WS_VISIBLE,
                                     b.left, b.top, b.right - b.left, b.bottom - b.top,
                                     nullptr, nullptr, gwc.hInstance, nullptr);
        env.check(wGame != nullptr, "game stage: fullscreen game fixture created");
        PostMessageW(ctrl, EV_FOREGROUND, 0, (LPARAM)wGame);
        env.check(waitFor([&] {
                      return GetPropW(ctrl, GameProperty) != nullptr || GetPropW(ctrl, GameMonitorProperty) != nullptr;
                  }),
                  "game stage: core entered fullscreen game mode");
        TerminateProcess(pi.hProcess, 99);
        SetEnvironmentVariableW(L"NOTNOW_FAKE_FOREGROUND", nullptr);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        verifyFullRestore(env, wDesktop, nullptr, origA, origA, "game stage");
        env.check(IsWindowVisible(wGame) && env.sameRect(rectOf(wGame), b),
                  "game stage: fullscreen game window kept intact after crash");
        DestroyWindow(wGame);
        UnregisterClassW(gwc.lpszClassName, gwc.hInstance);
        DestroyWindow(wDesktop);
        env.pump();
    }

    // --- Stage D: Dead core + dead watcher -> --recover restores orphan cloaked/moved windows ---
    {
        writeStageConfig(env.config, L"off", L"normal");
        env.seed(env.monitor, 2);
        HWND wOrphan = CreateWindowExW(0, wc.lpszClassName, L"StageOrphanRecover", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                       origA.left + 180, origA.top + 120, 320, 260,
                                       nullptr, nullptr, wc.hInstance, nullptr);
        env.check(wOrphan != nullptr, "orphan recover: fixture window created");
        // Simulate left-behind properties from an already-dead helper PID (pid 4? No, use real dead cmd pid via deadProcess caller or cmd).
        wchar_t sys[MAX_PATH]{};
        GetSystemDirectoryW(sys, MAX_PATH);
        std::wstring cmd = std::wstring(sys) + L"\\cmd.exe";
        std::wstring args = L"\"" + cmd + L"\" /c exit";
        STARTUPINFOW si{sizeof(si)};
        PROCESS_INFORMATION deadPi{};
        CreateProcessW(cmd.c_str(), args.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &deadPi);
        WaitForSingleObject(deadPi.hProcess, 10000);
        DWORD deadPid = deadPi.dwProcessId;
        CloseHandle(deadPi.hThread);
        CloseHandle(deadPi.hProcess);

        WINDOWPLACEMENT wp{sizeof(wp)};
        wp.showCmd = SW_SHOWNORMAL;
        wp.rcNormalPosition = origA;
        remember(wOrphan, wp);
        SetPropW(wOrphan, L"NotNow.Managed", (HANDLE)(UINT_PTR)deadPid);
        SetPropW(wOrphan, cloak::MotionMark, (HANDLE)(UINT_PTR)deadPid);
        SetPropW(wOrphan, L"NotNow.Hidden", (HANDLE)(UINT_PTR)deadPid);
        ShowWindow(wOrphan, SW_HIDE);
        env.check(env.runToEnd(L"--recover --config \"" + env.config + L"\"") == 0,
                  "--recover reports work done for orphan cloaked/hidden window");
        env.check(env.until([&] {
                      return IsWindowVisible(wOrphan) && !cloak::cloakedNow(wOrphan) &&
                             !GetPropW(wOrphan, L"NotNow.Managed") && !GetPropW(wOrphan, cloak::MotionMark) &&
                             !GetPropW(wOrphan, L"NotNow.Hidden") && env.sameRect(rectOf(wOrphan), origA);
                  }, 5000),
                  "--recover restores orphan window visibility, cloak, props and position");
        DestroyWindow(wOrphan);
        env.pump();
    }

    UnregisterClassW(wc.lpszClassName, wc.hInstance);
}

} // namespace recoverystages
