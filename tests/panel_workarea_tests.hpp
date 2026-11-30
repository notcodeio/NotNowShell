#pragma once
#include "../src/common.hpp"
#include "../src/workarea.hpp"
#include "../src/recovery_journal.hpp"
#include <fstream>
#include <functional>
#include <string>

namespace panelworktests {

inline std::wstring readLogText(const std::wstring& logPath) {
    std::ifstream in(logPath.c_str(), std::ios::binary);
    if (!in) return {};
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    int n = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)bytes.size(), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)bytes.size(), out.data(), n);
    return out;
}

inline int countSubstr(const std::wstring& haystack, const std::wstring& needle) {
    int count = 0;
    size_t pos = 0;
    while ((pos = haystack.find(needle, pos)) != std::wstring::npos) {
        ++count;
        pos += needle.size();
    }
    return count;
}

template <typename Check>
inline void run(const std::wstring& exe, const std::wstring& base, const std::wstring& deskName,
                const std::function<void()>& pump, const std::function<bool(const std::function<bool()>&, int)>& until,
                Check& check) {
    std::wstring config = base + L".wa.ini";
    std::wstring workFile = base + L".work.ini";
    std::wstring taskFile = base + L".taskbar.ini";
    std::wstring snapFile = base + L".snap.ini";
    std::wstring logFile = config + L".log";
    for (const auto& f : {config, workFile, taskFile, snapFile, logFile, journal::path(config)}) DeleteFileW(f.c_str());

    auto primaryMon = []() -> workarea::Monitor {
        for (auto& m : workarea::all())
            if (m.primary) return m;
        return {};
    };
    auto m = primaryMon();
    check(!m.device.empty(), "[workarea] primary monitor detected");
    RECT explorerWork{m.bounds.left, m.bounds.top, m.bounds.right, m.bounds.bottom - 48};
    auto sameRect = [](const RECT& a, const RECT& b) {
        return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
    };

    WritePrivateProfileStringW(L"taskbar", L"flags", L"2", taskFile.c_str());
    check(workarea::set(m, explorerWork, false), "[workarea] seeded fake Explorer taskbar area");
    WritePrivateProfileStringW(L"snap", L"arranging", L"1", snapFile.c_str());

    auto put = [&](const wchar_t* s, const wchar_t* k, const wchar_t* v) {
        WritePrivateProfileStringW(s, k, v, config.c_str());
    };
    put(L"modules", L"windows", L"0");
    put(L"modules", L"panel", L"1");
    put(L"modules", L"launcher", L"0");
    put(L"modules", L"tray", L"0");
    put(L"launcher", L"fileIndex", L"0");
    put(L"clipboard", L"enabled", L"0");
    put(L"notifications", L"systemToasts", L"0");
    put(L"media", L"mode", L"off");
    put(L"wallpapers", L"livePause", L"off");
    put(L"keys", L"modifier", L"ctrlalt");
    put(L"keys", L"emergency", L"Ctrl+Alt+Shift+F10");
    put(L"recovery", L"explorerOnCrash", L"0");
    put(L"explorer", L"hideTaskbar", L"1");
    put(L"tray", L"takeover", L"1");
    put(L"windows", L"disableSnap", L"0");
    put(L"appearance", L"panelPosition", L"top");
    put(L"appearance", L"panelAutoHide", L"maximized");

    SetEnvironmentVariableW(L"NOTNOW_FAKE_FOREGROUND", L"AutoHideTestGame");
    STARTUPINFOW si{sizeof(si)};
    si.lpDesktop = (LPWSTR)deskName.c_str();
    PROCESS_INFORMATION pi{};
    std::wstring cmd = L"\"" + exe + L"\" --config \"" + config + L"\"";
    std::wstring folder = exe.substr(0, exe.find_last_of(L"\\/"));
    check(CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, folder.c_str(), &si, &pi) != 0,
          "[workarea] core starts in takeover=1 mode");

    HMONITOR primaryHandle = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    auto findPrimaryPanel = [&]() -> HWND {
        for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, L"NotNow.Panel", nullptr)) != nullptr;)
            if (MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST) == primaryHandle) return w;
        return nullptr;
    };
    HWND panel = nullptr, ctrl = nullptr;
    check(until([&] {
              panel = findPrimaryPanel();
              ctrl = FindWindowW(L"NotNow.Controller", nullptr);
              int flags = (int)GetPrivateProfileIntW(L"taskbar", L"flags", -1, taskFile.c_str());
              return panel && ctrl && flags == 3 && sameRect(primaryMon().work, m.bounds);
          }, 15000),
          "[workarea] ABM_SETSTATE enables ABS_AUTOHIDE and full work area is asserted");

    auto startupLog = readLogText(logFile);
    check(startupLog.find(L"taskbar: ABM_SETSTATE original=2 target=3") != std::wstring::npos,
          "[workarea] ABM_SETSTATE transition logged at startup");

    // Let startup stabilization settle cleanly, then confirm 0 spurious writes when idle or when workarea matches.
    for (ULONGLONG end = GetTickCount64() + 1400; GetTickCount64() < end; pump()) Sleep(25);
    int baselineWrites = countSubstr(readLogText(logFile), L"work area reasserted");
    SendMessageW(panel, WM_SETTINGCHANGE, SPI_SETWORKAREA, 0);
    for (ULONGLONG end = GetTickCount64() + 2500; GetTickCount64() < end; pump()) Sleep(25);
    int afterIdleWrites = countSubstr(readLogText(logFile), L"work area reasserted");
    check(afterIdleWrites == baselineWrites,
          "[workarea] zero writes over 2.5s idle and on matching SPI_SETWORKAREA (no 2s poll)");

    // External reset + rapid SPI_SETWORKAREA burst coalesces into a single debounced write.
    workarea::set(m, explorerWork, false);
    DWORD_PTR smResult = 0;
    BOOL sm1 = SendMessageTimeoutW(panel, WM_SETTINGCHANGE, SPI_SETWORKAREA, 0, SMTO_ABORTIFHUNG, 500, &smResult);
    if (!sm1) printf("DEBUG SendMessageTimeoutW 1 err=%lu\n", GetLastError());
    check(sm1 != 0, "[workarea] SendMessageTimeoutW SPI_SETWORKAREA 1 delivered");
    Sleep(30);
    BOOL sm2 = SendMessageTimeoutW(panel, WM_SETTINGCHANGE, SPI_SETWORKAREA, 0, SMTO_ABORTIFHUNG, 500, &smResult);
    check(sm2 != 0, "[workarea] SendMessageTimeoutW SPI_SETWORKAREA 2 delivered");
    bool burstOk = until([&] {
              return sameRect(primaryMon().work, m.bounds) &&
                     countSubstr(readLogText(logFile), L"work area reasserted (settingChange)") == 1;
          }, 5000);
    if (!burstOk) {
        auto wnow = primaryMon().work;
        printf("DEBUG burst work=%ld,%ld,%ld,%ld expected=%ld,%ld,%ld,%ld scCount=%d\n",
               wnow.left, wnow.top, wnow.right, wnow.bottom, m.bounds.left, m.bounds.top, m.bounds.right, m.bounds.bottom,
               countSubstr(readLogText(logFile), L"work area reasserted (settingChange)"));
        wprintf(L"%ls\n", readLogText(logFile).c_str());
    }
    check(burstOk, "[workarea] rapid SPI_SETWORKAREA burst coalesces into single debounced write");

    // Explorer bar WinEvent trigger restores workarea cleanly.
    workarea::set(m, explorerWork, false);
    PostMessageW(ctrl, EV_EXPLORER_BAR, EVENT_OBJECT_SHOW, 0);
    check(until([&] {
              return sameRect(primaryMon().work, m.bounds) &&
                     countSubstr(readLogText(logFile), L"work area reasserted (explorerBar)") == 1;
          }, 5000),
          "[workarea] EV_EXPLORER_BAR restores work area after debounce");

    // Game enter pauses workarea changes; game exit opens one stabilization window to heal late resets.
    HWND game = CreateWindowExW(0, L"AutoHideTestGame", L"Game", WS_POPUP | WS_VISIBLE,
                                m.bounds.left, m.bounds.top, m.bounds.right - m.bounds.left, m.bounds.bottom - m.bounds.top,
                                nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    check(game != nullptr, "[workarea] game fixture created");
    PostMessageW(ctrl, EV_FOREGROUND, 0, (LPARAM)game);
    check(until([&] { return GetPropW(ctrl, GameProperty) != nullptr || GetPropW(ctrl, GameMonitorProperty) != nullptr; }, 8000),
          "[workarea] core entered game mode");
    int beforeGameReset = countSubstr(readLogText(logFile), L"work area reasserted");
    workarea::set(m, explorerWork, false);
    SendMessageW(panel, WM_SETTINGCHANGE, SPI_SETWORKAREA, 0);
    for (ULONGLONG end = GetTickCount64() + 500; GetTickCount64() < end; pump()) Sleep(25);
    check(countSubstr(readLogText(logFile), L"work area reasserted") == beforeGameReset &&
              sameRect(primaryMon().work, explorerWork),
          "[workarea] paused during active game mode without writing SPI_SETWORKAREA");

    DestroyWindow(game);
    PostMessageW(ctrl, EV_FOREGROUND, 0, 0);
    check(until([&] {
              return sameRect(primaryMon().work, m.bounds) &&
                     countSubstr(readLogText(logFile), L"work area reasserted (gameExit)") >= 1;
          }, 8000),
          "[workarea] EV_GAME exit stabilization window restores work area");

    // Clean exit restores both ABM_SETSTATE original=2 and Explorer's original work area.
    PostMessageW(ctrl, WM_CLOSE, 0, 0);
    check(WaitForSingleObject(pi.hProcess, 10000) == WAIT_OBJECT_0, "[workarea] core exited cleanly");
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    check((int)GetPrivateProfileIntW(L"taskbar", L"flags", -1, taskFile.c_str()) == 2 &&
              readLogText(logFile).find(L"taskbar: ABM_SETSTATE restored original=2") != std::wstring::npos,
          "[workarea] ABM_SETSTATE original flags=2 guaranteed restored on exit");
    check(sameRect(primaryMon().work, explorerWork), "[workarea] Explorer work area restored on exit");

    SetEnvironmentVariableW(L"NOTNOW_FAKE_FOREGROUND", L"AutoHideTestFixture");
    for (const auto& f : {config, workFile, taskFile, snapFile, logFile, journal::path(config)}) DeleteFileW(f.c_str());
}

} // namespace panelworktests
