#include "suite_lock.hpp"
#include "../src/brand_autostart.hpp"
#include "../src/workarea.hpp"
#include "../src/taskbar.hpp"
#include <cstdio>
#include <cstdlib>
namespace fs = std::filesystem;
namespace bm = brandmigration;
static unsigned checks = 0;
static std::vector<HANDLE> children;
static void check(bool ok, const char* text) {
    ++checks;
    if (!ok) {
        fprintf(stderr, "FAIL: %s (Win32 %lu)\n", text, GetLastError());
        for (auto h : children)
            if (WaitForSingleObject(h, 0) == WAIT_TIMEOUT) {
                TerminateProcess(h, 99);
                WaitForSingleObject(h, 5000);
            }
        std::exit(1);
    }
}
template <class F> static bool until(F f, DWORD timeout = 10000) {
    auto end = GetTickCount64() + timeout;
    do {
        if (f()) return true;
        Sleep(20);
    } while (GetTickCount64() < end);
    return false;
}
static std::wstring desktop;
static bool legacyFixture = false;
static PROCESS_INFORMATION spawn(const fs::path& exe, const std::wstring& arguments) {
    STARTUPINFOW si{sizeof(si)};
    si.lpDesktop = desktop.data();
    PROCESS_INFORMATION pi{};
    auto line = bm::quoteArgument(exe.wstring()) + L" " + arguments;
    check(CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                         exe.parent_path().c_str(), &si, &pi) != FALSE,
          "upgrade fixture process starts");
    children.push_back(pi.hProcess);
    CloseHandle(pi.hThread);
    return pi;
}
static DWORD exitCode(PROCESS_INFORMATION pi) {
    check(WaitForSingleObject(pi.hProcess, 10000) == WAIT_OBJECT_0, "fixture finishes within bounded time");
    DWORD code = STILL_ACTIVE;
    GetExitCodeProcess(pi.hProcess, &code);
    return code;
}
static bool ready(const wchar_t* cls) {
    auto w = FindWindowW(cls, nullptr);
    return w && GetPropW(w, L"Shellarchy.ConfigRevision");
}
static void closeCore(PROCESS_INFORMATION pi, const wchar_t* cls, const wchar_t* watcher) {
    auto window = FindWindowW(cls, nullptr);
    check(window != nullptr, "own controller found");
    check(PostMessageW(window, WM_CLOSE, 0, 0) != FALSE, "own core closes normally");
    check(exitCode(pi) == 0, "normal core exit succeeds");
    check(until([&] { return !FindWindowW(watcher, nullptr); }), "watcher finishes restoring before next case");
}
static void config(const fs::path& path, bool windows = false) {
    check(bm::directories(path.parent_path()), "fixture configuration folder");
    for (auto name : {L"windows", L"panel", L"launcher", L"tray"})
        check(WritePrivateProfileStringW(L"modules", name, windows && !wcscmp(name, L"windows") ? L"1" : L"0",
                                         path.c_str()) != FALSE,
              "minimal modules configured");
    for (auto pair : {std::pair{L"emergency", L"Ctrl+Alt+Shift+F19"}, std::pair{L"modifier", L"ctrlalt"}})
        check(WritePrivateProfileStringW(L"keys", pair.first, pair.second, path.c_str()) != FALSE,
              "private fixture hotkeys");
    check(WritePrivateProfileStringW(L"ui", L"language", L"ru", path.c_str()) != FALSE, "legacy language configured");
    check(WritePrivateProfileStringW(L"recovery", L"explorerOnCrash", L"0", path.c_str()) != FALSE,
          "fixture never restarts Explorer");
    check(WritePrivateProfileStringW(L"launcher", L"fileIndex", L"0", path.c_str()) != FALSE,
          "index disabled in fixture");
    check(WritePrivateProfileStringW(L"clipboard", L"enabled", L"0", path.c_str()) != FALSE,
          "clipboard disabled in fixture");
}
static void legacyJournal(const fs::path& path, const workarea::Monitor& monitor) {
    journal::State s;
    s.pid = 0x7ffffffe;
    s.started = 1;
    s.taskbar = 2;
    s.taskbarChanged = true;
    auto cut = monitor.bounds;
    cut.top += 48;
    journal::markCut(s, monitor.device, journal::box(monitor.bounds), journal::box(monitor.work), journal::box(cut));
    std::string bytes = journal::serialize(s);
    auto first = bytes.find('\n');
    bytes.replace(0, first + 1, bm::LegacyJournalHeader);
    auto tail = bytes.rfind("check=");
    bytes.resize(tail);
    bytes += "check=" + journal::hex(journal::hash(bytes)) + "\n";
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    check(f != INVALID_HANDLE_VALUE, "legacy journal file created");
    DWORD wrote = 0;
    check(WriteFile(f, bytes.data(), DWORD(bytes.size()), &wrote, nullptr) && wrote == bytes.size() &&
              FlushFileBuffers(f),
          "literal old-format journal flushed");
    CloseHandle(f);
    journal::State loaded;
    check(journal::read(path.wstring(), loaded) == journal::Load::Ok && loaded.taskbar == 2,
          "new parser accepts checksummed old format");
}
static int runLegacyFixture() {
    wchar_t name[256]{};
    DWORD bytes = 0;
    GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, name, sizeof(name), &bytes);
    auto mutex = CreateMutexW(nullptr, TRUE, (std::wstring(bm::LegacyShellMutex) + name).c_str());
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (mutex) CloseHandle(mutex);
        return 1;
    }
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = [](HWND w, UINT m, WPARAM a, LPARAM b) -> LRESULT {
        if (m == WM_DESTROY) PostQuitMessage(0);
        return DefWindowProcW(w, m, a, b);
    };
    wc.lpszClassName = bm::LegacyController;
    RegisterClassW(&wc);
    auto controller = CreateWindowW(wc.lpszClassName, L"legacy protocol fixture", 0, 0, 0, 0, 0, nullptr, nullptr,
                                    wc.hInstance, nullptr);
    wc.lpszClassName = L"AetherUI.Recovery";
    RegisterClassW(&wc);
    auto recovery = CreateWindowW(wc.lpszClassName, L"legacy recovery fixture", 0, 0, 0, 0, 0, nullptr, nullptr,
                                  wc.hInstance, nullptr);
    if (!controller || !recovery) return 2;
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) DispatchMessageW(&message);
    DestroyWindow(recovery);
    CloseHandle(mutex);
    return 0;
}
int wmain(int argc, wchar_t** argv) {
    if (argc > 1 && !wcscmp(argv[1], L"--legacy-fixture")) return runLegacyFixture();
    if (argc != 2 && argc != 3) {
        fputs("usage: brand-upgrade-tests new-core [old-core]\n", stderr);
        return 2;
    }
    SuiteLock lock;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto monitors = workarea::all();
    check(!monitors.empty(), "real monitor available for fake-store geometry");
    auto monitor = monitors.front();
    legacyFixture = argc != 3;
    fs::path newExe = fs::absolute(argv[1]), oldExe = fs::absolute(legacyFixture ? argv[0] : argv[2]);
    wchar_t temp[32768];
    check(GetTempPathW(32768, temp), "temporary root");
    fs::path root = fs::path(temp) / (L"shellarchy-upgrade-" + std::to_wstring(GetCurrentProcessId()));
    check(!bm::present(root) && bm::directories(root), "unique upgrade root");
    auto work = (root / L"work.ini").wstring(), task = (root / L"task.ini").wstring(),
         snap = (root / L"snap.ini").wstring();
    for (auto prefix : {L"AETHERUI_", L"SHELLARCHY_"}) {
        check(SetEnvironmentVariableW((std::wstring(prefix) + L"FAKE_WORKAREA").c_str(), work.c_str()),
              "fake work area inherited");
        check(SetEnvironmentVariableW((std::wstring(prefix) + L"FAKE_TASKBAR").c_str(), task.c_str()),
              "fake taskbar inherited");
        check(SetEnvironmentVariableW((std::wstring(prefix) + L"FAKE_SNAP").c_str(), snap.c_str()),
              "fake Snap inherited");
    }
    auto local = (root / L"local").wstring(), roaming = (root / L"roaming").wstring();
    check(SetEnvironmentVariableW(L"LOCALAPPDATA", local.c_str()) &&
              SetEnvironmentVariableW(L"APPDATA", roaming.c_str()),
          "private APPDATA and LOCALAPPDATA inherited");
    desktop = L"Shellarchy.Upgrade." + std::to_wstring(GetCurrentProcessId());
    auto before = GetThreadDesktop(GetCurrentThreadId());
    auto desk = CreateDesktopW(desktop.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    check(desk && SetThreadDesktop(desk), "isolated upgrade desktop");
    check(workarea::set(monitor, monitor.work, false) && taskbar::set(2, false), "fake system initial state");
    {
        auto oldConfig = root / L"portable" / bm::LegacyIni, newConfig = root / L"portable" / L"shellarchy.ini";
        config(oldConfig);
        check(bm::writeText(oldConfig.wstring() + L".history.ini", L"recent applications"), "portable history fixture");
        legacyJournal(oldConfig.wstring() + L".recovery", monitor);
        auto cut = monitor.bounds;
        cut.top += 48;
        check(workarea::set(monitor, cut, false) && taskbar::set(3, false),
              "simulate the old crashed shell with hidden taskbar");
        auto pi = spawn(newExe, L"--config " + bm::quoteArgument(oldConfig.wstring()));
        check(until([] { return ready(L"Shellarchy.Controller"); }), "new core starts from legacy portable config");
        check(bm::present(newConfig) && !bm::present(oldConfig), "core resolves renamed portable config");
        check(GetPrivateProfileIntW(L"taskbar", L"flags", 99, task.c_str()) == 2,
              "legacy recovery restores fake taskbar before startup");
        auto now = workarea::all().front();
        check(journal::box(now.work) == journal::box(monitor.work), "legacy recovery restores fake work area");
        check(GetPrivateProfileIntW(L"modules", L"panel", 99, newConfig.c_str()) == 0,
              "startup does not seed over migrated settings");
        check(bm::present(newConfig.wstring() + L".history.ini"), "core migrates portable companions");
        closeCore(pi, L"Shellarchy.Controller", L"Shellarchy.Recovery");
    }
    {
        auto oldConfig = root / L"old-running.ini";
        config(oldConfig);
        auto old = spawn(oldExe, (legacyFixture ? L"--legacy-fixture --config " : L"--config ") +
                                     bm::quoteArgument(oldConfig.wstring()));
        check(until([] {
                  return FindWindowW(L"AetherUI.Controller", nullptr) && FindWindowW(L"AetherUI.Recovery", nullptr);
              }),
              "actual old core and watchdog run");
        auto attempted = spawn(newExe, L"--config " + bm::quoteArgument(oldConfig.wstring()));
        check(exitCode(attempted) == 14, "new core refuses an actual running old core");
        closeCore(old, L"AetherUI.Controller", L"AetherUI.Recovery");
        auto next = spawn(newExe, L"--config " + bm::quoteArgument(oldConfig.wstring()));
        check(until([] { return ready(L"Shellarchy.Controller"); }), "new core starts after old owner exits");
        auto backwards = spawn(oldExe, (legacyFixture ? L"--legacy-fixture --config " : L"--config ") +
                                           bm::quoteArgument(oldConfig.wstring()));
        check(exitCode(backwards) == 1, "actual old core refuses the new core's shared legacy guard");
        closeCore(next, L"Shellarchy.Controller", L"Shellarchy.Recovery");
    }
    {
        auto oldConfig = fs::path(roaming) / bm::LegacyName / bm::LegacyIni;
        config(oldConfig);
        check(bm::writeText(fs::path(local) / bm::LegacyName / L"desktop-icons.ini", L"nudge done"),
              "legacy LOCALAPPDATA fixture");
        auto keyPath = L"Software\\Shellarchy.Tests\\Upgrade." + std::to_wstring(GetCurrentProcessId());
        HKEY key = nullptr;
        check(RegCreateKeyExW(HKEY_CURRENT_USER, keyPath.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &key,
                              nullptr) == ERROR_SUCCESS,
              "isolated startup Run key");
        auto command = bm::quoteArgument(oldExe.wstring()) + L" --user-config";
        check(RegSetValueExW(key, bm::LegacyName, 0, REG_SZ, reinterpret_cast<const BYTE*>(command.c_str()),
                             DWORD((command.size() + 1) * 2)) == ERROR_SUCCESS,
              "legacy Run entry fixture");
        auto pi = spawn(newExe, L"--user-config --autostart-key " + bm::quoteArgument(keyPath));
        check(until([] { return ready(L"Shellarchy.Controller"); }),
              "normal per-user start migrates before seeding defaults");
        check(bm::present(fs::path(roaming) / L"Shellarchy" / L"shellarchy.ini"), "APPDATA configuration relocated");
        check(bm::present(fs::path(local) / L"Shellarchy" / L"desktop-icons.ini"), "LOCALAPPDATA state relocated");
        bm::RegistryValue legacy, current;
        check(bm::registryValue(key, bm::LegacyName, legacy) && !legacy.present &&
                  bm::registryValue(key, L"Shellarchy", current) && current.present,
              "core migrates Run only inside selected test key");
        closeCore(pi, L"Shellarchy.Controller", L"Shellarchy.Recovery");
        RegCloseKey(key);
        check(RegDeleteTreeW(HKEY_CURRENT_USER, keyPath.c_str()) == ERROR_SUCCESS, "isolated Run key removed");
    }
    {
        auto mixed = root / L"mixed", mixedExe = mixed / L"Shellarchy.exe", mixedConfig = mixed / L"test.ini";
        check(bm::atomicCopy(newExe, mixedExe), "mixed installation contains new core");
        auto oldDll =
            legacyFixture ? newExe.parent_path() / L"brand-legacy-module.dll" : oldExe.parent_path() / L"windows.dll";
        check(bm::atomicCopy(oldDll, mixed / L"windows.dll"), "mixed installation contains old ABI DLL");
        config(mixedConfig, true);
        auto marker = (mixed / L"old-module-started").wstring();
        check(SetEnvironmentVariableW(L"SHELLARCHY_BAD_MODULE_CALLED", marker.c_str()),
              "old module Start trap installed");
        auto pi = spawn(mixedExe, L"--config " + bm::quoteArgument(mixedConfig.wstring()));
        check(until([&] {
                  struct Find {
                      DWORD pid;
                  } find{pi.dwProcessId};
                  EnumThreadWindows(
                      pi.dwThreadId,
                      [](HWND w, LPARAM value) -> BOOL {
                          auto find = reinterpret_cast<Find*>(value);
                          DWORD pid = 0;
                          GetWindowThreadProcessId(w, &pid);
                          wchar_t cls[32]{};
                          GetClassNameW(w, cls, 32);
                          if (pid == find->pid && !wcscmp(cls, L"#32770")) PostMessageW(w, WM_CLOSE, 0, 0);
                          return TRUE;
                      },
                      reinterpret_cast<LPARAM>(&find));
                  return WaitForSingleObject(pi.hProcess, 0) == WAIT_OBJECT_0;
              }),
              "mixed ABI error is dismissible and exits within bounded time");
        check(exitCode(pi) == 5 && !bm::present(marker), "old DLL is rejected before Start runs");
        check(until([] { return !FindWindowW(L"Shellarchy.Recovery", nullptr); }),
              "mixed-install watcher restores before exit");
        check(GetPrivateProfileIntW(L"taskbar", L"flags", 99, task.c_str()) == 2 &&
                  journal::box(workarea::all().front().work) == journal::box(monitor.work),
              "mixed installation does not corrupt taskbar or work area");
    }
    check(SetThreadDesktop(before), "test leaves isolated desktop");
    CloseDesktop(desk);
    for (auto handle : children) CloseHandle(handle);
    check(fs::equivalent(root.parent_path(), fs::path(temp)) &&
              root.filename().wstring().find(L"shellarchy-upgrade-") == 0,
          "cleanup stays inside private temporary root");
    std::error_code ec;
    // A vanished watchdog window precedes process/image teardown on Windows.
    // Keep cleanup bounded while its mapped executable is being released.
    check(until([&] {
              ec.clear();
              fs::remove_all(root, ec);
              return !ec;
          }),
          "upgrade fixtures removed after image teardown");
    printf("%u real-core upgrade checks passed on isolated desktop\n", checks);
}
