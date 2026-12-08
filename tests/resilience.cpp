// Regressions for three failure paths found in the 20.10.2026 audit:
//   F01  a GPU device loss seen by one composition surface left the other surfaces of the same device with a swap chain
//        of the dead device and a null device context (render.hpp);
//   F02  the start-up restore deleted a journal that still listed state it could not give back, and a restore the start
//        stopped waiting for could later overwrite the journal of the new run (recovery_journal/restore.hpp);
//   F05  two processes writing the configuration at the same time could each copy the same version, so the later
//        replace dropped the keys of the earlier one (config_transaction.hpp).
// Nothing here touches the machine's real state: the work area and the taskbar flags live in files
// (NOTNOW_FAKE_WORKAREA / NOTNOW_FAKE_TASKBAR), the windows are never shown, all files are in a private TEMP folder.
//   resilience-tests.exe
#include "suite_lock.hpp"
#include "../src/render.hpp"
#include "../src/recovery_restore.hpp"
#include "../src/config_transaction.hpp"
#include "noredir_tests.hpp"
#include "ghost_tests.hpp"
#include <iostream>
#include <algorithm>
#include <memory>
#include <thread>
static int count = 0;
static void check(bool ok, const char* name) {
    ++count;
    if (!ok) {
        std::cout << "FAIL " << name << std::endl;
        ExitProcess(1);
    }
}
static std::wstring directory;

// ---- F01: device loss with several surfaces on one device ----
static HWND surfaceWindow(int width, int height) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"NotNow.ResilienceSurface";
        RegisterClassW(&wc);
        registered = true;
    }
    // Never shown: a composition target and a swap chain do not need a visible window.
    return CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW, L"NotNow.ResilienceSurface", L"", WS_POPUP, 0, 0, width,
                           height, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
}
static bool paint(render::Surface& s) {
    auto dc = s.begin();
    if (!dc) return false;
    ID2D1SolidColorBrush* brush = nullptr;
    dc->CreateSolidColorBrush(D2D1::ColorF(.2f, .4f, .8f, .9f), &brush);
    if (brush) dc->FillRectangle(D2D1::RectF(4, 4, 40, 20), brush);
    render::release(brush);
    s.end();
    return s.ok();
}
// What a surface does when EndDraw reports the loss: the frame is closed first, then the loss is handed in.
static void lose(render::Surface& s, HRESULT why) {
    auto dc = s.begin();
    if (dc) dc->EndDraw();
    s.finish(why);
}
static DWORD resources() {
    return GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS) + GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
}
static void deviceLoss() {
    render::Device device;
    if (!device.ready()) {
        std::cout << "SKIP device loss: no Direct3D device (not even WARP)" << std::endl;
        return;
    }
    HWND wa = surfaceWindow(160, 90), wb = surfaceWindow(200, 60), wc = surfaceWindow(120, 40);
    check(wa && wb && wc, "surface windows created");
    render::Surface a, b, c;
    check(a.attach(device, wa) && b.attach(device, wb) && c.attach(device, wc), "three surfaces share one device");
    check(paint(a) && paint(b) && paint(c), "all surfaces draw before the loss");
    auto write = device.write;
    auto factory = device.d2dFactory;
    unsigned epoch = device.epoch;

    lose(a, (HRESULT)D2DERR_RECREATE_TARGET);
    check(!device.dc && !device.d3d, "a loss releases the device context and the Direct3D device");
    check(device.write == write && device.d2dFactory == factory, "the factories survive a device loss");
    check(!a.ok(), "the surface that saw the loss is no longer usable");
    check(!b.ok() && !c.ok(), "the other surfaces of the device are stale too (no swap chain of the dead device in use)");
    check(paint(b), "another surface draws after the loss (device and its swap chain rebuilt)");
    check(device.epoch == epoch + 1, "the rebuilt device is a new generation");
    check(paint(a) && paint(c), "every surface draws again on the new device");

    // A cache keyed on the device context sees the new generation even if the new context reused the old address.
    render::BitmapOwner owner;
    owner.take(device.dc);
    check(owner.is(device.dc), "a bitmap owner recognises its device context");
    lose(c, DXGI_ERROR_DEVICE_REMOVED);
    check(!b.ok(), "a removed device (DXGI) is handled like a recreate-target loss");
    check(paint(b), "draws after a removed device");
    check(!owner.is(device.dc), "bitmaps of the old device are not taken for the new one");

    // A loss while another surface's window changed size: the rebuilt swap chain has the new size.
    SetWindowPos(wb, nullptr, 0, 0, 260, 80, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    lose(a, (HRESULT)D2DERR_RECREATE_TARGET);
    check(paint(b) && b.width == 260 && b.height == 80, "a surface resized during the loss comes back at its new size");

    // Many losses: no growth of handles, GDI or USER objects once warm.
    for (int i = 0; i < 5; ++i) {
        lose(i % 2 ? a : c, (HRESULT)D2DERR_RECREATE_TARGET);
        paint(a), paint(b), paint(c);
    }
    DWORD handles = 0, handlesAfter = 0;
    GetProcessHandleCount(GetCurrentProcess(), &handles);
    DWORD gui = resources();
    bool all = true;
    for (int i = 0; i < 40; ++i) {
        lose(i % 3 == 0 ? a : i % 3 == 1 ? b : c, i % 2 ? DXGI_ERROR_DEVICE_RESET : (HRESULT)D2DERR_RECREATE_TARGET);
        all = paint(a) && paint(b) && paint(c) && all;
    }
    GetProcessHandleCount(GetCurrentProcess(), &handlesAfter);
    check(all, "every surface draws after each of 40 losses");
    check(handlesAfter <= handles + 16 && resources() <= gui + 8, "40 device losses leak no handles or GUI objects");

    a.detach(), b.detach(), c.detach();
    device.reset();
    DestroyWindow(wa), DestroyWindow(wb), DestroyWindow(wc);
}

// ---- F02: the recovery journal across a failed or slow restore ----
static DWORD deadPid = 0;
static ULONGLONG deadStarted = 0;
static HANDLE deadProcess = nullptr; // kept open: the pid cannot be reused while the test runs
static void startDead() {
    wchar_t system[MAX_PATH]{};
    GetSystemDirectoryW(system, MAX_PATH);
    auto cmd = std::wstring(system) + L"\\cmd.exe";
    auto command = L"\"" + cmd + L"\" /c exit";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    check(CreateProcessW(cmd.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi) != 0,
          "helper process for a dead owner started");
    WaitForSingleObject(pi.hProcess, 10000);
    deadStarted = journal::startTime(pi.hProcess);
    deadPid = pi.dwProcessId;
    deadProcess = pi.hProcess;
    CloseHandle(pi.hThread);
}
static std::wstring workStore, taskbarStore, journalFile;
static workarea::Monitor monitor;
static RECT cutOf(const RECT& bounds) { return {bounds.left, bounds.top + 40, bounds.right, bounds.bottom}; }
static journal::State deadJournal() {
    journal::State s;
    s.pid = deadPid;
    s.started = deadStarted;
    s.taskbar = 0; // the taskbar was visible before the dead run auto-hid it
    s.taskbarChanged = true;
    journal::markCut(s, monitor.device, journal::box(monitor.bounds), journal::box(monitor.bounds), journal::box(cutOf(monitor.bounds)));
    return s;
}
static void setStores(bool writable) {
    for (auto& file : {workStore, taskbarStore}) SetFileAttributesW(file.c_str(), writable ? FILE_ATTRIBUTE_NORMAL : FILE_ATTRIBUTE_READONLY);
}
// The dead run's changes are in place: the taskbar auto-hidden, the strip cut from the work area.
static void dirtyMachine() {
    setStores(true);
    auto cut = cutOf(monitor.bounds);
    wchar_t text[96];
    swprintf(text, 96, L"%ld,%ld,%ld,%ld", cut.left, cut.top, cut.right, cut.bottom);
    std::wstring key(monitor.device.begin(), monitor.device.end());
    WritePrivateProfileStringW(L"work", key.c_str(), text, workStore.c_str());
    WritePrivateProfileStringW(L"taskbar", L"flags", L"1", taskbarStore.c_str());
    check(journal::write(journalFile, deadJournal()), "journal of a dead owner written");
}
static bool fakeWorkIs(const RECT& r) {
    for (auto& m : workarea::all())
        if (m.device == monitor.device) return m.work.left == r.left && m.work.top == r.top && m.work.right == r.right && m.work.bottom == r.bottom;
    return false;
}
static bool ownedByUs(const journal::State& s) { return s.pid == GetCurrentProcessId() && s.started == journal::startTime(GetCurrentProcess()); }
static bool inheritedFromDead(const journal::State& s) {
    auto m = std::find_if(s.monitors.begin(), s.monitors.end(), [](const journal::Monitor& x) { return x.device == monitor.device; });
    return ownedByUs(s) && s.taskbarChanged && s.taskbar == 0 && m != s.monitors.end() && m->cut &&
           m->original == journal::box(monitor.bounds);
}
static void journalLeftovers() {
    startDead();
    workStore = directory + L"\\work.ini";
    taskbarStore = directory + L"\\taskbar.ini";
    journalFile = directory + L"\\notnow.ini.recovery";
    SetEnvironmentVariableW(L"NOTNOW_FAKE_WORKAREA", workStore.c_str());
    SetEnvironmentVariableW(L"NOTNOW_FAKE_TASKBAR", taskbarStore.c_str());
    for (auto& m : workarea::all())
        if (m.primary) monitor = m;
    check(!monitor.device.empty(), "primary monitor found");
    journal::State s;

    // Nothing can be written back (Explorer not answering; here the fake stores are read-only).
    dirtyMachine();
    setStores(false);
    auto outcome = recovery::healStale(journalFile, true);
    check(outcome.found && outcome.leftover && !outcome.taskbar && !outcome.workAreas, "a failed restore reports a leftover");
    check(journal::read(journalFile, s) == journal::Load::Ok && s.pid == deadPid && journal::needsRestore(s),
          "the journal of a failed restore is kept for the next attempt");
    check(journal::begin(journalFile, 1) == 0, "the new run gives back the original taskbar flags, not the changed ones read now");
    check(journal::read(journalFile, s) == journal::Load::Ok && inheritedFromDead(s), "the new run takes the leftover entries over");
    check(!journal::settle(journalFile, deadJournal()) && journal::read(journalFile, s) == journal::Load::Ok && inheritedFromDead(s),
          "a restore of the dead run does not overwrite the new run's journal");
    journal::remove(journalFile);

    // The start stops waiting while the restore still talks to Explorer; the new run begins meanwhile.
    dirtyMachine();
    setStores(false);
    recovery::Outcome late;
    std::thread restore([&] { late = recovery::healStale(journalFile, true); });
    Sleep(150);
    ULONGLONG before = GetTickCount64();
    int original = journal::begin(journalFile, 1);
    ULONGLONG waited = GetTickCount64() - before;
    restore.join();
    check(waited < 400, "a restore does not hold the journal lock while it waits for Explorer");
    check(original == 0 && journal::read(journalFile, s) == journal::Load::Ok && inheritedFromDead(s),
          "a restore that ends after the new run began leaves the new journal, with the leftovers, in place");
    journal::remove(journalFile);

    // Everything goes back: the journal is removed.
    dirtyMachine();
    outcome = recovery::healStale(journalFile, true);
    check(outcome.found && !outcome.leftover && outcome.taskbar && outcome.workAreas == 1, "a complete restore");
    check(GetFileAttributesW(journalFile.c_str()) == INVALID_FILE_ATTRIBUTES, "the journal is removed after a complete restore");
    check(fakeWorkIs(monitor.bounds) && GetPrivateProfileIntW(L"taskbar", L"flags", -1, taskbarStore.c_str()) == 0,
          "work area and taskbar flags are back");
    check(journal::begin(journalFile, 1) == 1 && journal::read(journalFile, s) == journal::Load::Ok && ownedByUs(s) &&
              !journal::needsRestore(s) && s.taskbar == 1,
          "without leftovers the new journal starts clean with the flags read now");

    journal::remove(journalFile);
    setStores(true);
    DeleteFileW(workStore.c_str());
    DeleteFileW(taskbarStore.c_str());
    SetEnvironmentVariableW(L"NOTNOW_FAKE_WORKAREA", nullptr);
    SetEnvironmentVariableW(L"NOTNOW_FAKE_TASKBAR", nullptr);
    CloseHandle(deadProcess);
}

// ---- F05: concurrent configuration writers ----
static std::wstring self;
static HANDLE writer(const std::wstring& ini, const std::wstring& tag, int keys) {
    auto command = L"\"" + self + L"\" --writer \"" + ini + L"\" " + tag + L" " + std::to_wstring(keys);
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(self.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
        return nullptr;
    CloseHandle(pi.hThread);
    return pi.hProcess;
}
static DWORD finished(HANDLE process, DWORD ms = 60000) {
    DWORD code = 1000;
    if (WaitForSingleObject(process, ms) == WAIT_OBJECT_0) GetExitCodeProcess(process, &code);
    CloseHandle(process);
    return code;
}
static std::wstring value(const std::wstring& ini, const std::wstring& section, const std::wstring& key) {
    wchar_t text[64]{};
    GetPrivateProfileStringW(section.c_str(), key.c_str(), L"", text, 64, ini.c_str());
    return text;
}
static int writeKeys(const std::wstring& ini, const std::wstring& tag, int keys) {
    int failures = 0;
    for (int i = 0; i < keys; ++i)
        if (!writeConfigValue(ini.c_str(), tag.c_str(), (L"k" + std::to_wstring(i)).c_str(), (tag + L"-" + std::to_wstring(i)).c_str()))
            ++failures;
    return failures;
}
static void configWriters() {
    auto ini = directory + L"\\notnow.ini";
    {
        auto file = CreateFileW(ini.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        const char text[] = "\xFF\xFE[\0b\0a\0s\0e\0]\0\r\0\n\0k\0e\0e\0p\0=\0\x31\0\r\0\n\0";
        DWORD wrote = 0;
        WriteFile(file, text, sizeof(text) - 1, &wrote, nullptr);
        CloseHandle(file);
    }
    const int writers = 4, keys = 30;
    std::vector<HANDLE> running;
    for (int w = 0; w < writers; ++w) running.push_back(writer(ini, L"w" + std::to_wstring(w), keys));
    bool started = std::all_of(running.begin(), running.end(), [](HANDLE h) { return h != nullptr; });
    check(started, "concurrent configuration writers started");
    int failures = 0;
    for (auto h : running) failures += (int)finished(h);
    check(failures == 0, "every concurrent configuration write reports success");
    int missing = 0;
    for (int w = 0; w < writers; ++w)
        for (int i = 0; i < keys; ++i) {
            auto tag = L"w" + std::to_wstring(w);
            if (value(ini, tag, L"k" + std::to_wstring(i)) != tag + L"-" + std::to_wstring(i)) ++missing;
        }
    if (missing) std::cout << "  missing keys: " << missing << " of " << writers * keys << std::endl;
    check(missing == 0, "no key written by one process is lost to another process's replace");
    check(value(ini, L"base", L"keep") == L"1", "keys nobody wrote survive the concurrent writes");

    // A writer that does not get the lock writes nothing (not an unserialised direct write).
    {
        ConfigLock held;
        check(held.acquire(ini), "test holds the configuration lock");
        auto blocked = writer(ini, L"held", 1);
        check(blocked && finished(blocked, 15000) == 1, "a write without the lock reports failure");
        check(value(ini, L"held", L"k0").empty(), "a write without the lock leaves the file untouched");
    }
    // A short hold only delays the writer.
    {
        auto lock = std::make_unique<ConfigLock>();
        check(lock->acquire(ini), "test holds the configuration lock again");
        auto delayed = writer(ini, L"late", 1);
        Sleep(500);
        lock.reset();
        check(delayed && finished(delayed, 15000) == 0 && value(ini, L"late", L"k0") == L"late-0", "a writer waits for a short hold and then writes");
    }
    DeleteFileW(ini.c_str());
}

int wmain(int argc, wchar_t** argv) {
    if (argc == 5 && !wcscmp(argv[1], L"--writer")) return writeKeys(argv[2], argv[3], _wtoi(argv[4]));
    SuiteLock suiteLock; // one system-touching test run at a time (suite_lock.hpp); --writer is a child of a run
    SetProcessDPIAware(); // monitor rectangles as the core sees them
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    self = path;
    wchar_t temp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp);
    directory = std::wstring(temp) + L"aui-resilience-" + std::to_wstring(GetCurrentProcessId());
    CreateDirectoryW(directory.c_str(), nullptr);
    deviceLoss();
    journalLeftovers();
    configWriters();
    runNoRedirMatrixTests(check);
    ghost_tests::runGhostReadyTests(check);
    ghost_tests::runGhostSoakTests(check);
    RemoveDirectoryW(directory.c_str());
    std::cout << count << " resilience checks passed" << std::endl;
    return 0;
}
