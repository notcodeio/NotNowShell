// Safe mode, end to end, on a private desktop. Nothing here touches the machine's real state: the work area and Explorer's
// taskbar flags live in files (NOTNOW_FAKE_WORKAREA / NOTNOW_FAKE_TASKBAR), the desktop-icon state and the per-user config
// (APPDATA) in a private folder. What is checked:
//   * `--safe` leaves Explorer's taskbar, the work area and the notification area alone, loads no tiling module and starts
//     fewer threads than a normal start (the keyboard-hook threads are the difference);
//   * the restart commands switch between the two modes;
//   * a normal start (no explicit --config) counts crashes and offers safe mode after three, answered by No, by Yes or by time.
// Shift held at start is not tested: synthetic key input must not touch the user's desktop.
//   safe-mode-tests.exe <NotNow.exe>
#include "suite_lock.hpp"
#include "../src/safe_mode.hpp"
#include "../src/workarea.hpp"
#include <functional>
#include <iostream>
#include <filesystem>
#include <tlhelp32.h>
#include <vector>
static int count = 0;
static std::vector<HANDLE> spawned;
static DWORD controllerPid();
static void check(bool ok, const char* name) {
    ++count;
    if (!ok) {
        std::cout << "FAIL " << name << std::endl;
        for (auto h : spawned) TerminateProcess(h, 97);
        if (auto pid = controllerPid()) // a core started by a restart is not in `spawned`; its watcher ends with it
            if (auto h = OpenProcess(PROCESS_TERMINATE, FALSE, pid)) TerminateProcess(h, 97);
        ExitProcess(1);
    }
}
static std::wstring exe, directory, config, workStore, taskbarStore, deskName;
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
static RECT realWork() {
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi);
    return mi.rcWork;
}
static bool sameRect(const RECT& a, const RECT& b) {
    return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
}
static int flags() {
    return (int)GetPrivateProfileIntW(L"taskbar", L"flags", -1, taskbarStore.c_str());
}
static void setFlags(int value) {
    WritePrivateProfileStringW(L"taskbar", L"flags", std::to_wstring(value).c_str(), taskbarStore.c_str());
}
static RECT beside(const workarea::Monitor& m, int bottomTaken) {
    return {m.bounds.left, m.bounds.top, m.bounds.right, m.bounds.bottom - bottomTaken};
}
// Windows' Snap switches live in NOTNOW_FAKE_SNAP; "-" = the key is absent.
static std::wstring snapStore;
static std::wstring snapIs() {
    std::wstring text;
    for (auto key : {L"arranging", L"flyout", L"bar", L"assist"}) {
        wchar_t value[16]{};
        GetPrivateProfileStringW(L"snap", key, L"-", value, 16, snapStore.c_str());
        text += std::wstring(value) + L" ";
    }
    return text;
}
static void seed(const workarea::Monitor& m, int taskbarFlags) {
    DeleteFileW(snapStore.c_str());
    WritePrivateProfileStringW(L"snap", L"arranging", L"1", snapStore.c_str());
    WritePrivateProfileStringW(L"snap", L"bar", L"1", snapStore.c_str());
    DeleteFileW(workStore.c_str());
    DeleteFileW(taskbarStore.c_str());
    workarea::set(m, beside(m, 48), false);
    setFlags(taskbarFlags);
}
static void writeConfig(const std::wstring& path) {
    DeleteFileW(path.c_str());
    auto put = [&](const wchar_t* section, const wchar_t* key, const wchar_t* value) { WritePrivateProfileStringW(section, key, value, path.c_str()); };
    for (auto name : {L"windows", L"panel", L"tray"}) put(L"modules", name, L"1");
    put(L"modules", L"launcher", L"0");
    put(L"keys", L"modifier", L"win"); // a normal start installs the Win-chord keyboard hook for this
    put(L"keys", L"emergency", L"Ctrl+Alt+Shift+F10");
    put(L"recovery", L"explorerOnCrash", L"0");
    put(L"launcher", L"fileIndex", L"0");
    put(L"explorer", L"hideTaskbar", L"1");
    put(L"tray", L"takeover", L"1");
    put(L"appearance", L"panelPosition", L"top");
    put(L"windows", L"tiling", L"1");
    put(L"windows", L"disableSnap", L"1");
}
static PROCESS_INFORMATION spawn(const std::wstring& arguments) {
    STARTUPINFOW si{sizeof(si)};
    si.lpDesktop = deskName.data();
    PROCESS_INFORMATION pi{};
    auto command = L"\"" + exe + L"\" " + arguments + L" --autostart-key Software\\NotNow.Tests\\SafeMode." + std::to_wstring(GetCurrentProcessId());
    auto folder = exe.substr(0, exe.find_last_of(L"\\/"));
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, folder.c_str(), &si, &pi)) {
        std::cout << "FAIL cannot start " << std::string(arguments.begin(), arguments.end()) << std::endl;
        ExitProcess(1);
    }
    spawned.push_back(pi.hProcess);
    return pi;
}
static void kill(PROCESS_INFORMATION& pi) {
    TerminateProcess(pi.hProcess, 99);
    WaitForSingleObject(pi.hProcess, 5000);
    CloseHandle(pi.hThread);
    spawned.erase(std::remove(spawned.begin(), spawned.end(), pi.hProcess), spawned.end());
    CloseHandle(pi.hProcess);
}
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
static int threadsOf(DWORD pid) {
    int found = 0;
    auto snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 entry{sizeof(entry)};
    if (snap != INVALID_HANDLE_VALUE && Thread32First(snap, &entry)) do {
            if (entry.th32OwnerProcessID == pid) ++found;
        } while (Thread32Next(snap, &entry));
    if (snap != INVALID_HANDLE_VALUE) CloseHandle(snap);
    return found;
}
static HWND controller() {
    return FindWindowW(L"NotNow.Controller", nullptr);
}
static DWORD controllerPid() {
    DWORD pid = 0;
    if (auto w = controller()) GetWindowThreadProcessId(w, &pid);
    return pid;
}
static bool safeProp() {
    auto w = controller();
    return w && GetPropW(w, L"NotNow.SafeMode") != nullptr;
}
static bool panelUp() {
    return FindWindowW(L"NotNow.Panel", nullptr) != nullptr;
}
static HWND dialog() {
    HWND found = nullptr;
    EnumDesktopWindows(
        desk,
        [](HWND w, LPARAM l) -> BOOL {
            wchar_t cls[16]{}, title[16]{};
            GetClassNameW(w, cls, 16);
            GetWindowTextW(w, title, 16);
            if (!wcscmp(cls, L"#32770") && !wcscmp(title, L"NotNow Shell")) *(HWND*)l = w;
            return TRUE;
        },
        (LPARAM)&found);
    return found;
}
static void seedSession(const std::wstring& path, int crashes) {
    safemode::Session session;
    auto now = safemode::nowSeconds();
    for (int i = 0; i < crashes; ++i) session.history.crashes.push_back(now - 30 + i);
    safemode::store(path, session);
}
int wmain(int argc, wchar_t** argv) {
    SuiteLock suiteLock; // one system-touching test run at a time (suite_lock.hpp)
    if (argc < 2) return 2;
    exe = argv[1];
    wchar_t temp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp);
    directory = std::wstring(temp) + L"aui-safe-" + std::to_wstring(GetCurrentProcessId());
    CreateDirectoryW(directory.c_str(), nullptr);
    CreateDirectoryW((directory + L"\\NotNow").c_str(), nullptr);
    config = directory + L"\\notnow.ini";
    workStore = directory + L"\\fake-work.ini";
    taskbarStore = directory + L"\\fake-taskbar.ini";
    SetEnvironmentVariableW(L"NOTNOW_FAKE_WORKAREA", workStore.c_str());
    SetEnvironmentVariableW(L"NOTNOW_FAKE_TASKBAR", taskbarStore.c_str());
    snapStore = directory + L"\\fake-snap.ini";
    SetEnvironmentVariableW(L"NOTNOW_FAKE_SNAP", snapStore.c_str());
    SetEnvironmentVariableW(L"LOCALAPPDATA", directory.c_str()); // desktop-icon state: never the user's
    SetEnvironmentVariableW(L"APPDATA", directory.c_str());      // --user-config: the config of a "normal" start lives here
    SetEnvironmentVariableW(L"NOTNOW_SAFE", nullptr);
    auto original = GetThreadDesktop(GetCurrentThreadId());
    deskName = L"NotNow.SafeMode." + std::to_wstring(GetCurrentProcessId());
    desk = CreateDesktopW(deskName.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    check(desk && SetThreadDesktop(desk), "private desktop");
    auto m = primary();
    check(!m.device.empty() && m.bounds.right > m.bounds.left, "primary monitor found");
    RECT real = realWork();
    int baseline = processesOf(exe);
    writeConfig(config);

    // --- 1. a normal start changes things; this is the control for the safe start ---
    seed(m, 2);
    auto pi = spawn(L"--config \"" + config + L"\"");
    check(until([&] { return panelUp() && flags() == 3 && primary().work.top > m.bounds.top && FindWindowW(L"Shell_TrayWnd", nullptr); }),
          "a normal start hides the taskbar, cuts the work area and takes over the tray");
    check(until([&] { return snapIs() == L"0 0 0 0 "; }), "a normal start turns Windows' Snap off (disableSnap=1)");
    check(!safeProp() && FindWindowW(L"NotNow.Windows", nullptr), "a normal start is not safe and has the tiling module");
    Sleep(500);
    int normalThreads = threadsOf(pi.dwProcessId);
    kill(pi);
    check(until([&] { return flags() == 2 && sameRect(primary().work, beside(m, 48)); }), "the watcher gave everything back after the control run");
    check(until([&] { return snapIs() == L"1 - 1 - "; }), "the watcher gave Snap back after the control run");
    check(until([&] { return processesOf(exe) == baseline; }, 10000), "no process left after the control run");

    // --- 2. --safe: nothing of the above ---
    seed(m, 2);
    pi = spawn(L"--config \"" + config + L"\" --safe");
    check(until([&] { return panelUp() && safeProp(); }), "--safe starts the panel and marks the core safe");
    Sleep(2500); // long enough for the taskbar, work-area and hook code to have acted if they were going to
    check(flags() == 2, "safe mode leaves Explorer's taskbar flags alone");
    check(snapIs() == L"1 - 1 - ", "safe mode leaves Windows' Snap alone");
    check(sameRect(primary().work, beside(m, 48)), "safe mode does not cut the work area");
    check(!FindWindowW(L"Shell_TrayWnd", nullptr), "safe mode ignores the tray takeover");
    check(!FindWindowW(L"NotNow.Windows", nullptr), "safe mode loads no tiling module");
    int safeThreads = threadsOf(pi.dwProcessId);
    std::cout << "threads: normal " << normalThreads << ", safe " << safeThreads << std::endl;
    check(safeThreads + 2 <= normalThreads, "safe mode runs without the keyboard-hook threads (start menu and Win chords)");
    check(sameRect(realWork(), real), "the machine's real work area never changed");

    // --- 3. the restart commands ---
    auto old = pi.dwProcessId;
    PostMessageW(controller(), WM_APP + 11, 303, 0); // RestartNormal
    check(until([&] { return controllerPid() && controllerPid() != old && !safeProp() && flags() == 3; }, 30000), "the exit-safe-mode restart gives a normal core that hides the taskbar again");
    check(WaitForSingleObject(pi.hProcess, 10000) == WAIT_OBJECT_0, "the old safe core is gone");
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    spawned.clear();
    old = controllerPid();
    PostMessageW(controller(), WM_APP + 11, 302, 0); // RestartSafe
    check(until([&] { return controllerPid() && controllerPid() != old && safeProp() && flags() == 2 && sameRect(primary().work, beside(m, 48)); }, 30000),
          "the restart in safe mode gives a safe core and the taskbar and work area are back");
    PostMessageW(controller(), WM_QUIT, 0, 0);
    PostMessageW(controller(), WM_CLOSE, 0, 0);
    check(until([&] { return controller() == nullptr; }), "the safe core closes cleanly");
    check(until([&] { return processesOf(exe) == baseline; }, 10000), "no process left after the restarts");

    // --- 4. a normal start counts crashes and offers safe mode (APPDATA is private; --user-config is the normal way) ---
    auto userConfig = directory + L"\\NotNow\\notnow.ini";
    auto session = userConfig + L".session";
    writeConfig(userConfig);
    seed(m, 2);
    auto crashesOf = [&] { return (int)safemode::load(session).history.crashes.size(); };
    auto runningOf = [&] { return safemode::load(session).pid; };
    // clean runs leave no "running" entry and count nothing
    pi = spawn(L"--user-config");
    check(until([&] { return panelUp() && runningOf() == pi.dwProcessId; }), "a normal start records that it is running");
    PostMessageW(controller(), WM_CLOSE, 0, 0);
    check(WaitForSingleObject(pi.hProcess, 15000) == WAIT_OBJECT_0 && runningOf() == 0 && crashesOf() == 0, "a clean exit clears the running entry and counts no crash");
    kill(pi);
    check(until([&] { return flags() == 2; }), "taskbar restored after the clean run");
    // three crashes (killed runs) in a row
    for (int i = 1; i <= 3; ++i) {
        seed(m, 2);
        pi = spawn(L"--user-config");
        check(until([&] { return panelUp() && runningOf() == pi.dwProcessId && crashesOf() == i - 1; }), "a start after a crash records it");
        Sleep(300);
        kill(pi);
        check(until([&] { return flags() == 2 && controller() == nullptr; }), "the watcher cleaned up after the killed run");
    }
    // the fourth start sees three crashes: the offer; No = normal start
    seed(m, 2);
    pi = spawn(L"--user-config");
    check(until([&] { return dialog() != nullptr; }, 15000), "after three crashes the next start asks about safe mode");
    PostMessageW(dialog(), WM_COMMAND, IDNO, 0);
    check(until([&] { return panelUp() && !safeProp() && flags() == 3; }, 20000), "answering No starts normally");
    check(crashesOf() == 0, "the history is cleared once the user has answered");
    PostMessageW(controller(), WM_CLOSE, 0, 0);
    WaitForSingleObject(pi.hProcess, 15000);
    kill(pi);
    // the offer again, answered by waiting: safe mode starts by itself
    seedSession(session, 3);
    seed(m, 2);
    pi = spawn(L"--user-config");
    check(until([&] { return dialog() != nullptr; }, 15000), "three recorded crashes make the offer");
    ULONGLONG waitStart = GetTickCount64();
    check(until([&] { return panelUp() && safeProp(); }, 30000), "unanswered, the offer turns into safe mode");
    auto waited = GetTickCount64() - waitStart;
    check(waited >= 7000 && waited <= 25000, "that took about ten seconds");
    check(flags() == 2 && sameRect(primary().work, beside(m, 48)), "the automatic safe start left taskbar and work area alone");
    PostMessageW(controller(), WM_CLOSE, 0, 0);
    WaitForSingleObject(pi.hProcess, 15000);
    kill(pi);
    // an explicit --config never gets the offer
    seedSession(userConfig + L".session", 3);
    seedSession(config + L".session", 3);
    seed(m, 2);
    pi = spawn(L"--config \"" + config + L"\"");
    check(until([&] { return panelUp() && !safeProp(); }, 20000) && dialog() == nullptr, "a start with an explicit --config is never offered safe mode");
    kill(pi);
    check(until([&] { return flags() == 2; }), "taskbar restored at the end");
    check(sameRect(realWork(), real), "the machine's real work area never changed (end)");
    check(until([&] { return processesOf(exe) == baseline; }, 10000), "no NotNow Shell process is left behind");

    SetThreadDesktop(original);
    CloseDesktop(desk);
    DeleteFileW(workStore.c_str());
    DeleteFileW(taskbarStore.c_str());
    std::error_code ec;
    std::filesystem::remove_all(directory, ec);
    std::cout << count << " safe mode checks passed" << std::endl;
    return 0;
}
