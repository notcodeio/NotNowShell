// NotNowDesktop.exe, the shell's own desktop, on the REAL desktop (the shell view of the Desktop folder needs Explorer's desktop,
// a private desktop has none). It switches Explorer's icons off while it runs and always puts them back, also on failure.
//  * window: layered (colour-keyed), tool window, marked NotNow.Overlay, inside the monitors; Explorer's icon layer is hidden;
//  * selection for the quick preview / Actions: a fixture file in the Desktop folder is selected through WM_COPYDATA and then
//    comes back from the Query message (desktop_selection.hpp);
//  * WM_CLOSE: the process ends and Explorer's icons are back, the marker file is gone;
//  * a killed copy leaves the marker, `--quit` heals it; the copy ends by itself when `--parent` ends.
// Skipped (exit 0) when a NotNow desktop already runs: it is the owner's.
//   desktop-tests.exe <NotNowDesktop.exe>
#include "suite_lock.hpp"
#include "../src/desktop_selection.hpp"
#include <shlobj.h>
#include <functional>
#include <iostream>
static int count = 0;
static std::wstring exe, directory, fixture;
static PROCESS_INFORMATION desktop{}, parent{};
static HWND explorerList() {
    auto find = [](HWND top) -> HWND {
        auto view = FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr);
        return view ? FindWindowExW(view, nullptr, L"SysListView32", nullptr) : nullptr;
    };
    if (auto list = find(FindWindowW(L"Progman", nullptr))) return list;
    for (HWND w = FindWindowW(L"WorkerW", nullptr); w; w = FindWindowExW(nullptr, w, L"WorkerW", nullptr))
        if (auto list = find(w)) return list;
    return nullptr;
}
static std::wstring marker() {
    wchar_t base[MAX_PATH]{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    return std::wstring(base) + L"\\NotNow\\desktop-layout.txt.hidden";
}
static bool run(const std::wstring& arguments, PROCESS_INFORMATION& pi) {
    STARTUPINFOW si{sizeof(si)};
    auto line = L"\"" + exe + L"\" " + arguments;
    return CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, directory.c_str(), &si, &pi) != 0;
}
static void quitCopy() { // the safe way out of any state: a running copy is asked to close, a dead one is healed
    PROCESS_INFORMATION pi{};
    if (run(L"--quit", pi)) {
        WaitForSingleObject(pi.hProcess, 5000);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    for (int i = 0; i < 50 && FindWindowW(desktopsel::WindowClass, nullptr); ++i) Sleep(100);
    if (desktop.hProcess) {
        if (WaitForSingleObject(desktop.hProcess, 3000) == WAIT_TIMEOUT) TerminateProcess(desktop.hProcess, 1);
        CloseHandle(desktop.hProcess);
        desktop = {};
    }
    if (parent.hProcess) {
        TerminateProcess(parent.hProcess, 0);
        CloseHandle(parent.hProcess);
        parent = {};
    }
    if (!fixture.empty()) DeleteFileW(fixture.c_str());
}
static void check(bool ok, const char* name) {
    ++count;
    std::cout << (ok ? "PASS " : "FAIL ") << name << std::endl;
    if (!ok) {
        quitCopy();
        ExitProcess(1);
    }
}
static bool until(const std::function<bool()>& condition, int ms = 8000) {
    for (ULONGLONG end = GetTickCount64() + ms; GetTickCount64() < end; Sleep(50))
        if (condition()) return true;
    return condition();
}
static bool iconsVisible() {
    auto list = explorerList();
    return list && IsWindowVisible(list);
}
static bool startCopy(const std::wstring& extra) {
    if (!run(L"--config \"" + directory + L"\\desktop-test.ini\" " + extra, desktop)) return false;
    return until([] { return FindWindowW(desktopsel::WindowClass, nullptr) != nullptr; }, 15000);
}
int wmain(int argc, wchar_t** argv) {
    SuiteLock lock;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (argc < 2) return 2;
    exe = argv[1];
    directory = exe.substr(0, exe.find_last_of(L"\\/"));
    if (FindWindowW(desktopsel::WindowClass, nullptr)) {
        std::cout << "SKIP a NotNow desktop already runs (the owner's)" << std::endl;
        return 0;
    }
    if (!iconsVisible()) {
        std::cout << "SKIP Explorer desktop icons are not visible (disabled or hidden on host)" << std::endl;
        return 0;
    }
    check(iconsVisible(), "start: Explorer's icons are visible before the test");
    PWSTR known = nullptr;
    SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &known);
    fixture = std::wstring(known ? known : L"") + L"\\notnow-desktop-test-" + std::to_wstring(GetCurrentProcessId()) + L".txt";
    CoTaskMemFree(known);
    HANDLE file = CreateFileW(fixture.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    check(file != INVALID_HANDLE_VALUE, "fixture file created on the Desktop");
    CloseHandle(file);

    check(startCopy(L"--parent " + std::to_wstring(GetCurrentProcessId())), "the desktop window appears");
    HWND host = FindWindowW(desktopsel::WindowClass, nullptr);
    auto ex = GetWindowLongPtrW(host, GWL_EXSTYLE);
    check((ex & WS_EX_LAYERED) && (ex & WS_EX_TOOLWINDOW), "colour-keyed tool window");
    check(GetPropW(host, L"NotNow.Overlay") != nullptr, "marked NotNow.Overlay (no fullscreen game)");
    RECT r{};
    GetWindowRect(host, &r);
    check(r.right - r.left > 200 && r.bottom - r.top > 200 && MonitorFromRect(&r, MONITOR_DEFAULTTONULL), "the window lies on a monitor");
    check(until([] { return !iconsVisible(); }), "Explorer's own icons are hidden");
    check(GetFileAttributesW(marker().c_str()) != INVALID_FILE_ATTRIBUTES, "marker file written");

    std::wstring buffer = fixture;
    COPYDATASTRUCT data{desktopsel::SelectData, (DWORD)((buffer.size() + 1) * sizeof(wchar_t)), buffer.data()};
    bool selected = until([&] { // the view lists new files asynchronously: ask until it knows the fixture
        DWORD_PTR done = 0;
        SendMessageTimeoutW(host, WM_COPYDATA, 0, (LPARAM)&data, SMTO_ABORTIFHUNG, 1500, &done);
        return done != 0;
    }, 15000);
    check(selected, "a file on the Desktop is selected through WM_COPYDATA");
    auto paths = desktopsel::read(host);
    std::cout << "  selection size " << paths.size() << std::endl;
    for (auto& path : paths) std::cout << "  " << desktopsel::toUtf8(path) << std::endl;
    bool listed = false;
    for (auto& path : paths) listed = listed || !_wcsicmp(path.c_str(), fixture.c_str());
    check(listed, "the selection comes back from the Query message");
    check(desktopsel::read(host).size() == 1, "exactly the selected file");

    PostMessageW(host, WM_CLOSE, 0, 0);
    check(WaitForSingleObject(desktop.hProcess, 8000) == WAIT_OBJECT_0, "WM_CLOSE ends the process");
    CloseHandle(desktop.hProcess);
    CloseHandle(desktop.hThread);
    desktop = {};
    check(until([] { return iconsVisible(); }), "Explorer's icons are back after a close");
    check(GetFileAttributesW(marker().c_str()) == INVALID_FILE_ATTRIBUTES, "marker file removed after a close");

    check(startCopy(L""), "a second copy starts");
    check(until([] { return !iconsVisible(); }), "icons hidden again");
    TerminateProcess(desktop.hProcess, 1); // a crash: nothing runs the exit code
    WaitForSingleObject(desktop.hProcess, 3000);
    CloseHandle(desktop.hProcess);
    CloseHandle(desktop.hThread);
    desktop = {};
    check(!iconsVisible() && GetFileAttributesW(marker().c_str()) != INVALID_FILE_ATTRIBUTES, "a killed copy leaves the icons hidden and the marker");
    PROCESS_INFORMATION quit{};
    check(run(L"--quit", quit), "--quit starts");
    WaitForSingleObject(quit.hProcess, 5000);
    CloseHandle(quit.hProcess);
    CloseHandle(quit.hThread);
    check(until([] { return iconsVisible(); }) && GetFileAttributesW(marker().c_str()) == INVALID_FILE_ATTRIBUTES, "--quit heals a killed copy");

    // The copy follows its parent: a throwaway parent that lives 4 seconds.
    {
        STARTUPINFOW si{sizeof(si)};
        wchar_t line[] = L"cmd.exe /c ping -n 5 127.0.0.1 >nul";
        check(CreateProcessW(nullptr, line, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &parent) != 0, "throwaway parent started");
    }
    check(startCopy(L"--parent " + std::to_wstring(parent.dwProcessId)), "a copy with another parent starts");
    check(WaitForSingleObject(desktop.hProcess, 20000) == WAIT_OBJECT_0, "the copy ends when its parent ends");
    CloseHandle(desktop.hProcess);
    CloseHandle(desktop.hThread);
    desktop = {};
    check(until([] { return iconsVisible(); }), "Explorer's icons are back after the parent ended");

    quitCopy();
    std::cout << count << " desktop checks passed" << std::endl;
    return 0;
}
