// Crash recovery, end to end, on a private desktop. Nothing here touches the machine's real state: the work area and
// Explorer's taskbar flags live in files (NOTNOW_FAKE_WORKAREA / NOTNOW_FAKE_TASKBAR), the desktop-icon state in a
// private LOCALAPPDATA, Windows' Snap switches in NOTNOW_FAKE_SNAP. The test also checks that the real work area of the primary monitor never changed.
//   recovery-tests.exe <NotNow.exe> [cycles]
#include "suite_lock.hpp"
#include "../src/recovery_journal.hpp"
#include "../src/workarea.hpp"
#include "../src/shell_restore.hpp"
#include "recovery_stages.hpp"
#include <iostream>
#include <functional>
#include <filesystem>
#include <tlhelp32.h>
static int count = 0;
static void check(bool ok, const char* name) {
    ++count;
    if (!ok) {
        std::cout << "FAIL " << name << std::endl;
        ExitProcess(1);
    }
}
static std::wstring exe, directory, config, workStore, taskbarStore, snapStore, journalFile, deskName;
static HDESK desk = nullptr;
static volatile LONG taskbarCreated = 0;
static UINT taskbarMessage = 0;
static LRESULT CALLBACK listener(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (m == taskbarMessage) InterlockedIncrement(&taskbarCreated);
    return DefWindowProcW(w, m, a, b);
}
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
// The journal has an entry per monitor with a bar (two screens: two entries, in the order the bars cut): the primary's.
static const journal::Monitor* primaryEntry(const journal::State& s, const workarea::Monitor& m) {
    for (auto& one : s.monitors)
        if (one.device == m.device) return &one;
    return nullptr;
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
// Snap switches in the fake store: "-" = the key is absent (registry value missing).
static std::wstring snapIs() {
    std::wstring text;
    for (auto key : {L"arranging", L"flyout", L"bar", L"assist"}) {
        wchar_t value[16]{};
        GetPrivateProfileStringW(L"snap", key, L"-", value, 16, snapStore.c_str());
        text += std::wstring(value) + L" ";
    }
    return text;
}
static void snapSet(const wchar_t* key, const wchar_t* value) {
    WritePrivateProfileStringW(L"snap", key, value, snapStore.c_str());
}
static void snapSeed(const wchar_t* arranging, const wchar_t* flyout, const wchar_t* bar, const wchar_t* assist) {
    DeleteFileW(snapStore.c_str());
    snapSet(L"arranging", arranging);
    snapSet(L"flyout", flyout);
    snapSet(L"bar", bar);
    snapSet(L"assist", assist);
}
static PROCESS_INFORMATION spawn(const std::wstring& arguments) {
    STARTUPINFOW si{sizeof(si)};
    si.lpDesktop = deskName.data();
    PROCESS_INFORMATION pi{};
    auto command = L"\"" + exe + L"\" " + arguments;
    auto folder = exe.substr(0, exe.find_last_of(L"\\/"));
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, folder.c_str(), &si, &pi)) {
        std::cout << "FAIL cannot start " << std::string(arguments.begin(), arguments.end()) << std::endl;
        ExitProcess(1);
    }
    return pi;
}
static journal::Load loadOf() {
    journal::State x;
    return journal::read(journalFile, x);
}
static int runToEnd(const std::wstring& arguments) {
    auto pi = spawn(arguments);
    DWORD code = 999;
    if (WaitForSingleObject(pi.hProcess, 30000) != WAIT_OBJECT_0) TerminateProcess(pi.hProcess, 998);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (int)code;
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
static RECT beside(const workarea::Monitor& m, int bottomTaken) { // a visible Explorer taskbar at the bottom
    return {m.bounds.left, m.bounds.top, m.bounds.right, m.bounds.bottom - bottomTaken};
}
static void writeConfig(bool cutting) {
    DeleteFileW(config.c_str());
    auto put = [&](const wchar_t* section, const wchar_t* key, const wchar_t* value) {
        WritePrivateProfileStringW(section, key, value, config.c_str());
    };
    for (auto name : {L"windows", L"panel", L"tray"}) put(L"modules", name, L"1");
    put(L"modules", L"launcher", L"0");
    put(L"keys", L"modifier", L"ctrlalt");
    put(L"keys", L"emergency", L"Ctrl+Alt+Shift+F11");
    put(L"recovery", L"explorerOnCrash", L"0");
    put(L"launcher", L"fileIndex", L"0");
    put(L"explorer", L"hideTaskbar", cutting ? L"1" : L"0");
    put(L"windows", L"disableSnap", cutting ? L"1" : L"0");
    put(L"tray", L"takeover", cutting ? L"1" : L"0");
    put(L"appearance", L"panelPosition", L"top");
}
static void seed(const workarea::Monitor& m, int taskbarFlags) {
    DeleteFileW(workStore.c_str());
    DeleteFileW(taskbarStore.c_str());
    DeleteFileW(journalFile.c_str());
    DeleteFileW((journalFile + L".tmp").c_str());
    snapSeed(L"1", nullptr, L"1", L"0");
    for (const auto& other : workarea::all())
        if (other.device != m.device) workarea::set(other, other.bounds, false);
    workarea::set(m, beside(m, 48), false);
    setFlags(taskbarFlags);
}
static journal::State dirty(const workarea::Monitor& m, DWORD pid, ULONGLONG started) {
    journal::State s;
    s.pid = pid;
    s.started = started;
    s.taskbar = 2;
    s.taskbarChanged = true;
    s.trayTaken = true;
    s.snapChanged = true;
    s.snap = {1, snap::Absent, 1, 0}; // what the dead run found: Snap on, flyout value missing, bar on, suggestions already off
    journal::markCut(s, m.device, journal::box(m.bounds), journal::box(beside(m, 48)), journal::box({m.bounds.left, m.bounds.top + 58, m.bounds.right, m.bounds.bottom}));
    return s;
}
static DWORD deadProcess(ULONGLONG* started) {
    wchar_t system[MAX_PATH]{};
    GetSystemDirectoryW(system, MAX_PATH);
    auto cmd = std::wstring(system) + L"\\cmd.exe";
    auto command = L"\"" + cmd + L"\" /c exit";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    CreateProcessW(cmd.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    WaitForSingleObject(pi.hProcess, 10000);
    *started = journal::startTime(pi.hProcess);
    DWORD pid = pi.dwProcessId;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return pid;
}
int wmain(int argc, wchar_t** argv) {
    SuiteLock suiteLock; // one system-touching test run at a time (suite_lock.hpp)
    if (argc < 2) return 2;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); // the same coordinates as NotNow.exe sees
    wchar_t fullExe[MAX_PATH * 4]{};
    GetFullPathNameW(argv[1], MAX_PATH * 4, fullExe, nullptr);
    exe = fullExe;
    int cycles = argc > 2 ? _wtoi(argv[2]) : 20;
    wchar_t temp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp);
    directory = std::wstring(temp) + L"aui-recovery-" + std::to_wstring(GetCurrentProcessId());
    CreateDirectoryW(directory.c_str(), nullptr);
    config = directory + L"\\notnow.ini";
    workStore = directory + L"\\fake-work.ini";
    taskbarStore = directory + L"\\fake-taskbar.ini";
    snapStore = directory + L"\\fake-snap.ini";
    journalFile = journal::path(config);
    SetEnvironmentVariableW(L"NOTNOW_FAKE_WORKAREA", workStore.c_str());
    SetEnvironmentVariableW(L"NOTNOW_FAKE_TASKBAR", taskbarStore.c_str());
    SetEnvironmentVariableW(L"NOTNOW_FAKE_SNAP", snapStore.c_str());
    SetEnvironmentVariableW(L"LOCALAPPDATA", directory.c_str()); // desktop-icon state: never the user's
    auto original = GetThreadDesktop(GetCurrentThreadId());
    deskName = L"NotNow.Recovery." + std::to_wstring(GetCurrentProcessId());
    desk = CreateDesktopW(deskName.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    check(desk && SetThreadDesktop(desk), "private desktop");
    taskbarMessage = RegisterWindowMessageW(L"TaskbarCreated");
    WNDCLASSW wc{};
    wc.lpfnWndProc = listener;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"NotNow.RecoveryListener";
    RegisterClassW(&wc);
    auto window = CreateWindowExW(0, wc.lpszClassName, L"listener", WS_OVERLAPPEDWINDOW, 0, 0, 10, 10, nullptr, nullptr, wc.hInstance, nullptr);
    check(window != nullptr, "TaskbarCreated listener window");
    auto m = primary();
    check(!m.device.empty() && m.bounds.right > m.bounds.left, "primary monitor found");
    RECT real = realWork();
    int baseline = processesOf(exe);
    RECT full = m.bounds;

    // --- 1. crash cycles: core killed with TerminateProcess, the watcher gives everything back ---
    writeConfig(true);
    for (int cycle = 1; cycle <= cycles; ++cycle) {
        seed(m, 2);
        auto pi = spawn(L"--config \"" + config + L"\"");
        bool up = until([&] {
            journal::State s;
            auto mine = journal::read(journalFile, s) == journal::Load::Ok ? primaryEntry(s, m) : nullptr;
            if (!mine || !mine->cut || !s.taskbarChanged || !s.trayTaken) return false;
            auto now = primary();
            return now.work.top > m.bounds.top && flags() == 3 && s.snapChanged && snapIs() == L"0 0 0 0 ";
        });
        check(up, "core cut the work area, hid the taskbar, turned Snap off and journaled it first");
        journal::State s;
        auto mine = journal::read(journalFile, s) == journal::Load::Ok ? primaryEntry(s, m) : nullptr;
        check(mine && s.pid == pi.dwProcessId && s.taskbar == 2 && s.monitors.size() <= workarea::all().size() &&
                  mine->original == journal::box(beside(m, 48)) && journal::box(primary().work) == mine->ours,
              "journal names the owner, the original taskbar and the original work area");
        check(s.snap == snap::Values{1, snap::Absent, 1, 0}, "journal keeps the original Snap switches (on, missing value, on, already off)");
        Sleep(300);
        InterlockedExchange(&taskbarCreated, 0);
        TerminateProcess(pi.hProcess, 99);
        bool back = until([&] {
            journal::State x;
            return journal::read(journalFile, x) == journal::Load::Missing && flags() == 2 && sameRect(primary().work, beside(m, 48));
        });
        check(back, "after TerminateProcess the watcher restored work area and taskbar and removed the journal");
        check(until([&] { return snapIs() == L"1 - 1 0 "; }, 5000), "after TerminateProcess the watcher gave Snap back (a missing value is deleted again)");
        check(until([&] { return taskbarCreated > 0; }, 5000), "the watcher announced TaskbarCreated");
        check(sameRect(realWork(), real), "the machine's real work area never changed");
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        check(until([&] { return processesOf(exe) == baseline; }, 10000), "no NotNow Shell process is left behind");
    }

    // --- 2. nobody watched: a dirty journal is healed by --recover and by the next start, twice is harmless ---
    ULONGLONG started = 0;
    DWORD gone = deadProcess(&started);
    seed(m, 3);
    workarea::set(m, {m.bounds.left, m.bounds.top + 58, m.bounds.right, m.bounds.bottom}, false);
    check(journal::write(journalFile, dirty(m, gone, started)), "dirty journal written");
    snapSeed(L"0", L"0", L"0", L"0"); // the dead run had switched Snap off
    InterlockedExchange(&taskbarCreated, 0);
    check(runToEnd(L"--recover --config \"" + config + L"\"") == 0, "--recover reports that it restored something");
    check(sameRect(primary().work, beside(m, 48)) && flags() == 2 && loadOf() == journal::Load::Missing, "--recover restored everything and removed the journal");
    check(snapIs() == L"1 - 1 0 ", "--recover gave Snap back");
    check(until([&] { return taskbarCreated > 0; }, 5000), "--recover announced TaskbarCreated");
    check(runToEnd(L"--recover --config \"" + config + L"\"") == 1 && sameRect(primary().work, beside(m, 48)) && flags() == 2, "a second --recover finds nothing to do");

    writeConfig(false); // a start that cuts nothing itself: whatever the dead run left must come from the heal
    seed(m, 3);
    workarea::set(m, {m.bounds.left, m.bounds.top + 58, m.bounds.right, m.bounds.bottom}, false);
    check(journal::write(journalFile, dirty(m, gone, started)), "dirty journal written for the start-up heal");
    snapSeed(L"0", L"0", L"0", L"0");
    auto pi = spawn(L"--config \"" + config + L"\"");
    check(until([&] {
              journal::State x;
              return journal::read(journalFile, x) == journal::Load::Ok && x.pid == pi.dwProcessId && sameRect(primary().work, beside(m, 48)) && flags() == 2 &&
                     FindWindowW(L"NotNow.Panel", nullptr); // modules load after the watcher is up
          }),
          "the next start healed the dirty journal before doing anything of its own");
    TerminateProcess(pi.hProcess, 99);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    check(until([&] { journal::State x; return journal::read(journalFile, x) == journal::Load::Missing; }), "the new run's journal is cleared by its watcher");
    check(snapIs() == L"1 - 1 0 ", "the next start gave back the Snap switches of the dead run and left them alone (disableSnap=0)");
    check(sameRect(primary().work, beside(m, 48)) && flags() == 2, "state still the original after the second run was killed");

    // --- 3. a live owner's journal is not touched ---
    writeConfig(true);
    seed(m, 3);
    workarea::set(m, {m.bounds.left, m.bounds.top + 58, m.bounds.right, m.bounds.bottom}, false);
    check(journal::write(journalFile, dirty(m, GetCurrentProcessId(), journal::startTime(GetCurrentProcess()))), "journal of a live owner written");
    snapSeed(L"0", L"0", L"0", L"0");
    check(runToEnd(L"--recover --config \"" + config + L"\"") == 1 && primary().work.top == m.bounds.top + 58 && flags() == 3, "a journal whose owner lives is left alone");
    check(snapIs() == L"0 0 0 0 ", "a journal whose owner lives leaves the Snap switches alone");

    // --- 3b. a switch the user changed after we turned it off stays as the user left it ---
    DeleteFileW(journalFile.c_str());
    {
        journal::State s = dirty(m, gone, started);
        check(journal::write(journalFile, s), "dirty journal written for the user-changed switch");
        snapSeed(L"0", L"1", L"0", L"0"); // flyout turned on again in Settings meanwhile
        check(runToEnd(L"--recover --config \"" + config + L"\"") == 0 && snapIs() == L"1 1 1 0 ", "a switch the user changed again is not overwritten, the others are given back");
    }

    // --- 4. no usable journal: a thin missing strip is given back only when nobody else can own it ---
    DeleteFileW(journalFile.c_str());
    seed(m, 3);
    workarea::set(m, {m.bounds.left, m.bounds.top + 58, m.bounds.right, m.bounds.bottom}, false);
    HANDLE torn = CreateFileW(journalFile.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD wrote = 0;
    WriteFile(torn, "NotNow-journal 1\npid=12\nmoni", 30, &wrote, nullptr);
    CloseHandle(torn);
    check(runToEnd(L"--recover --config \"" + config + L"\"") == 0 && sameRect(primary().work, full) && loadOf() == journal::Load::Missing,
          "a torn journal is dropped and the cut strip (auto-hidden taskbar, no appbar) becomes the whole monitor");
    seed(m, 2);
    workarea::set(m, {m.bounds.left, m.bounds.top + 58, m.bounds.right, m.bounds.bottom}, false);
    check(runToEnd(L"--recover --config \"" + config + L"\"") == 1 && primary().work.top == m.bounds.top + 58, "with a visible Windows taskbar the strip is not guessed away");
    seed(m, 3);
    workarea::set(m, {m.bounds.left, m.bounds.top + 58, m.bounds.right, m.bounds.bottom}, false);
    HWND bar = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"NotNow.RecoveryListener", L"foreign appbar", WS_POPUP | WS_VISIBLE, m.bounds.left, m.bounds.top,
                               m.bounds.right - m.bounds.left, 58, nullptr, nullptr, wc.hInstance, nullptr);
    // The test process is another process than the one that heals: its window in the strip is a foreign appbar.
    check(bar && runToEnd(L"--recover --config \"" + config + L"\"") == 1 && primary().work.top == m.bounds.top + 58, "another program's appbar window keeps its strip");
    DestroyWindow(bar);
    check(sameRect(realWork(), real), "the machine's real work area never changed (end)");

    // --- uninstall cleanup (Steam installscript, NotNowSetup): the sign-in entry of this copy goes, another copy's stays ---
    {
        SetEnvironmentVariableW(L"APPDATA", directory.c_str()); // --recover --user-config inside: never the user's settings
        auto runKey = L"Software\\NotNowRecoveryTest" + std::to_wstring(GetCurrentProcessId()) + L"\\Run";
        auto put = [&](const std::wstring& value) {
            return RegSetKeyValueW(HKEY_CURRENT_USER, runKey.c_str(), L"NotNow", REG_SZ, value.c_str(),
                                   DWORD((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
        };
        auto present = [&] {
            DWORD bytes = 0;
            return RegGetValueW(HKEY_CURRENT_USER, runKey.c_str(), L"NotNow", RRF_RT_REG_SZ, nullptr, nullptr, &bytes) == ERROR_SUCCESS;
        };
        check(put(L"\"" + exe + L"\" --user-config"), "cleanup: test Run entry written");
        check(runToEnd(L"--uninstall-cleanup --autostart-key \"" + runKey + L"\"") == 0 && !present(),
              "cleanup: the sign-in entry that starts this copy is removed");
        check(put(L"\"C:\\Other Folder\\NotNow.exe\" --user-config"), "cleanup: foreign Run entry written");
        check(runToEnd(L"--uninstall-cleanup --autostart-key \"" + runKey + L"\"") == 0 && present(),
              "cleanup: another copy's sign-in entry stays");

        // Terminal delegation cleanup: if NotNow Terminal was default terminal, delegation keys are cleared
        std::wstring consoleKey = L"Software\\NotNowRecoveryTest" + std::to_wstring(GetCurrentProcessId()) + L"\\ConsoleStartup";
        static const wchar_t* ClsidTerminal = L"{7C1D5E24-3B6A-4F0E-9D7A-5E8B1C2A4F60}";
        static const wchar_t* ClsidConsoleHost = L"{B23D10C0-E52E-411E-9D5B-C09FDF709C7D}";
        auto putTerminalKeys = [&](const wchar_t* termClsid) {
            RegSetKeyValueW(HKEY_CURRENT_USER, consoleKey.c_str(), L"DelegationConsole", REG_SZ, ClsidConsoleHost,
                            DWORD((wcslen(ClsidConsoleHost) + 1) * sizeof(wchar_t)));
            RegSetKeyValueW(HKEY_CURRENT_USER, consoleKey.c_str(), L"DelegationTerminal", REG_SZ, termClsid,
                            DWORD((wcslen(termClsid) + 1) * sizeof(wchar_t)));
        };
        auto termPresent = [&] {
            DWORD bytes = 0;
            return RegGetValueW(HKEY_CURRENT_USER, consoleKey.c_str(), L"DelegationTerminal", RRF_RT_REG_SZ, nullptr, nullptr, &bytes) == ERROR_SUCCESS;
        };
        putTerminalKeys(ClsidTerminal);
        check(termPresent(), "cleanup: terminal delegation test keys written");
        check(runToEnd(L"--uninstall-cleanup --autostart-key \"" + runKey + L"\" --console-key \"" + consoleKey + L"\"") == 0 && !termPresent(),
              "cleanup: NotNow Terminal delegation keys removed");
        putTerminalKeys(L"{00000000-0000-0000-0000-000000000000}");
        check(runToEnd(L"--uninstall-cleanup --autostart-key \"" + runKey + L"\" --console-key \"" + consoleKey + L"\"") == 0 && termPresent(),
              "cleanup: foreign terminal delegation keys preserved");
        putTerminalKeys(ClsidTerminal);
        check(termPresent(), "normal start: terminal delegation test keys written");
        {
            auto pi = spawn(L"--config \"" + config + L"\" --console-key \"" + consoleKey + L"\"");
            check(until([&] { return !termPresent(); }), "normal start: NotNow Terminal delegation keys removed");
            if (auto ctrl = FindWindowW(L"NotNow.Controller", nullptr)) PostMessageW(ctrl, WM_CLOSE, 0, 0);
            WaitForSingleObject(pi.hProcess, 5000);
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
        }

        RegDeleteTreeW(HKEY_CURRENT_USER, (L"Software\\NotNowRecoveryTest" + std::to_wstring(GetCurrentProcessId())).c_str());
    }

    { // "give Windows back": a Shell value naming NotNow is undone, a foreign one stays
        std::wstring key = L"Software\\NotNowRecoveryTest" + std::to_wstring(GetCurrentProcessId()) + L"\\Winlogon";
        auto set = [&](const wchar_t* v) {
            RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), L"Shell", REG_SZ, v, (DWORD)((wcslen(v) + 1) * sizeof(wchar_t)));
        };
        set(L"C:\\Program Files\\NotNow Shell\\NotNow.exe --shell");
        check(shellrestore::undoShell(HKEY_CURRENT_USER, key.c_str(), false) && shellrestore::readString(HKEY_CURRENT_USER, key.c_str(), L"Shell") == L"explorer.exe",
              "a Shell value that starts NotNow goes back to explorer.exe");
        set(L"C:\\Tools\\OtherShell.exe");
        check(!shellrestore::undoShell(HKEY_CURRENT_USER, key.c_str(), true) && shellrestore::readString(HKEY_CURRENT_USER, key.c_str(), L"Shell") == L"C:\\Tools\\OtherShell.exe",
              "a foreign Shell value is left alone");
        set(L"NOTNOW.EXE");
        check(shellrestore::undoShell(HKEY_CURRENT_USER, key.c_str(), true) && shellrestore::readString(HKEY_CURRENT_USER, key.c_str(), L"Shell").empty(),
              "a per-user Shell value naming NotNow is deleted");
        RegDeleteTreeW(HKEY_CURRENT_USER, (L"Software\\NotNowRecoveryTest" + std::to_wstring(GetCurrentProcessId())).c_str());
    }
    {
        recoverystages::Env stageEnv{
            exe,
            config,
            workStore,
            taskbarStore,
            snapStore,
            journalFile,
            m,
            real,
            baseline,
            [] { pump(); },
            [](const std::function<bool()>& fn, int ms) { return until(fn, ms); },
            [](const workarea::Monitor& mon, int fl) { seed(mon, fl); },
            [](const std::wstring& args) { return spawn(args); },
            [](const std::wstring& args) { return runToEnd(args); },
            [](const std::wstring& img) { return processesOf(img); },
            [] { return primary(); },
            [] { return flags(); },
            [] { return snapIs(); },
            [](const workarea::Monitor& mon, int h) { return beside(mon, h); },
            [](const RECT& x, const RECT& y) { return sameRect(x, y); },
            [] { return realWork(); },
            [](bool ok, const char* msg) { check(ok, msg); },
        };
        recoverystages::runStageKillTests(stageEnv);
    }
    DestroyWindow(window);
    SetThreadDesktop(original);
    CloseDesktop(desk);
    DeleteFileW(workStore.c_str());
    DeleteFileW(taskbarStore.c_str());
    DeleteFileW(snapStore.c_str());
    DeleteFileW(config.c_str());
    DeleteFileW(journalFile.c_str());
    std::error_code ec;
    std::filesystem::remove_all(directory, ec);
    std::cout << count << " crash recovery checks passed (" << cycles << " kill cycles)" << std::endl;
    return 0;
}
