#include "common.hpp"
#include "recovery.hpp"
#include "shell_restore.hpp"
#include "boot_log.hpp"
#include "crash_handler.hpp"
#include "paths.hpp"
#include "onboarding_state.hpp"
#include "autostart.hpp"
#include "config_transaction.hpp"
#include "ini_unicode.hpp"
#include "wallpaper_seed.hpp"
#include "accessibility_provider.hpp"
#include "tiling_group_ui_types.hpp"
#include "fullscreen_shift.hpp"
#include "render_share.hpp"
#include "steam_env.hpp"
#include "windows_version.hpp"
#include "store_license.hpp"
#include <fstream>
#include <atomic>

struct Module {
    HMODULE library;
    StopFn stop;
    EventFn event;
    std::wstring name;
    FilterFn filter;
};
static std::vector<Module> modules;
static HWND controller;
extern "C" __declspec(dllexport) BOOL NotNowQueryGroups(groupui::Snapshot* snapshot) {
    if (!snapshot || snapshot->size != sizeof(groupui::Snapshot) || snapshot->version != 1 ||
        GetWindowThreadProcessId(controller,nullptr) != GetCurrentThreadId()) return FALSE;
    snapshot->count = snapshot->members = snapshot->candidates = 0;
    for (const auto& module : modules) if (module.name == L"windows") {
        auto query = (groupui::QueryFn)GetProcAddress(module.library,"QueryTilingGroups");
        return query ? query(snapshot) : FALSE;
    }
    return TRUE;
}
extern "C" __declspec(dllexport) BOOL NotNowGroupCommand(const groupui::Request* request) {
    if (!request || request->size != sizeof(groupui::Request) || request->version != 1 ||
        GetWindowThreadProcessId(controller,nullptr) != GetCurrentThreadId()) return FALSE;
    for (const auto& module : modules) if (module.name == L"windows") {
        auto execute = (groupui::ExecuteFn)GetProcAddress(module.library,"ExecuteGroupCommand");
        return execute && execute(request);
    }
    return FALSE;
}
// WinEvent hooks run on their own thread: every event in the session is delivered to the hooking thread, including
// the ones filtered out below, so a storm of accessibility events must not cost the shared UI thread anything.
static HANDLE eventThread = nullptr;
static DWORD eventThreadId = 0;
// At most one refresh request of each kind waits in the UI queue; the controller clears the flag when it takes it.
static std::atomic<bool> urgentRefreshPosted{false}, lazyRefreshPosted{false};
static UINT shellMessage;
static bool pending = false, pendingLazy = false, shellMode = false;
static bool hotSwapMode = false, sessionEnding = false;
static std::wstring endSessionJournal; // recovery journal of this run: given back at once when the session or a package update ends us
static std::wstring configPath;
static std::wstring root;
// The guide opens by itself at sign-in: the first time, and once after an update that has news. Hidden unless `[onboarding] enabled=1`.
static bool guideDue() {
    return onboarding::enabled(configPath.c_str()) &&
           onboarding::due(configPath, onboarding::latestRelease(onboarding::parseNews(onboarding::readText(onboarding::newsPath(root))))) !=
               onboarding::Due::No;
}
static Host host;
static bool initialized = false;
static UINT_PTR configRevision = 0;
// Explorer's taskbar when NotNow Shell runs next to it: auto-hidden while the panel is up (`[explorer] hideTaskbar=1`).
static int taskbarOriginal = -1;
static bool taskbarHidden = false;
static snap::Values snapOriginal; // Windows' Snap switches before `[windows] disableSnap=1` turned them off (snap.hpp)
static bool snapOff = false;
static bool gameMode = false;       // a fullscreen game or video is in front (see setGame)
static bool refreshMissed = false;   // an EV_REFRESH was held back while the game was in front
static bool taskbarOwed = false; // an earlier run left the taskbar changed (journal leftover) and this one does not hide it
// Safe mode (safe_mode.hpp): next to Explorer with no hooks, no taskbar changes, no tray takeover, no work-area cut, no tiling.
static bool safeActive = false;
static bool licenseHold = false; // an expired Store trial: the Windows taskbar is back while its card is open (store_license.hpp)
static std::vector<std::wstring> launchArguments;
// The windows module (tiling, rules, scratchpad, the mouse-wheel hook) is the one that touches other programs' windows.
static bool moduleWanted(const wchar_t* name) {
    return GetPrivateProfileIntW(L"modules", name, 1, configPath.c_str()) != 0 && !(safeActive && !wcscmp(name, L"windows"));
}
// Next to Explorer with its taskbar hidden, the Start menu has no place either (`[explorer] startMenu=0`, the default).
// Windows opens Start when Win goes up without another key in between, so the real Win release is swallowed and
// replayed after a dummy key (0xE8, as the Win shortcuts do). Ctrl+Esc, the other way to Start, is dropped. The hook
// lives on its own thread: a stalled UI thread must never delay the keyboard. Should the replay fail, the real
// release passes through instead: Start may open, but Win can never stay stuck down.
namespace startmenu {
constexpr ULONG_PTR Marker = 0x41455448; // dwExtraInfo of our own replayed keys ("AETH")
inline HANDLE thread = nullptr;
inline DWORD threadId = 0;
inline bool escapeSwallowed = false;
inline std::atomic<bool> active{false};
inline HHOOK& hook() {
    static HHOOK handle = nullptr; // only touched by the hook thread
    return handle;
}
inline LRESULT CALLBACK proc(int code, WPARAM message, LPARAM data) {
    if (code != HC_ACTION) return CallNextHookEx(nullptr, code, message, data);
    auto key = (KBDLLHOOKSTRUCT*)data;
    if (key->dwExtraInfo == Marker) return CallNextHookEx(nullptr, code, message, data);
    bool up = message == WM_KEYUP || message == WM_SYSKEYUP;
    // Windows shows Start only for a Win press with nothing in between, so a Win release that followed another key
    // (Win+V clipboard, Win+A, Win+N ...) passes through untouched: the replayed dummy key used to close those flyouts.
    static bool otherKeyWhileWin = false; // hook thread only
    bool winKey = key->vkCode == VK_LWIN || key->vkCode == VK_RWIN;
    if (!winKey && !up && key->vkCode != 0xE8) otherKeyWhileWin = true;
    if (winKey && !up && !((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000)) otherKeyWhileWin = false;
    if (key->vkCode == VK_ESCAPE) {
        bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0, other = (GetAsyncKeyState(VK_MENU) & 0x8000) ||
                    (GetAsyncKeyState(VK_SHIFT) & 0x8000) || (GetAsyncKeyState(VK_LWIN) & 0x8000) || (GetAsyncKeyState(VK_RWIN) & 0x8000);
        if (!up && ctrl && !other) {
            escapeSwallowed = true;
            return 1;
        }
        if (up && escapeSwallowed) {
            escapeSwallowed = false;
            return 1;
        }
    }
    if (up && winKey) {
        if (otherKeyWhileWin) {
            otherKeyWhileWin = false;
            return CallNextHookEx(nullptr, code, message, data);
        }
        INPUT replay[3]{};
        for (auto& input : replay) {
            input.type = INPUT_KEYBOARD;
            input.ki.dwExtraInfo = Marker;
        }
        replay[0].ki.wVk = replay[1].ki.wVk = 0xE8;
        replay[1].ki.dwFlags = KEYEVENTF_KEYUP;
        replay[2].ki.wVk = (WORD)key->vkCode;
        replay[2].ki.dwFlags = KEYEVENTF_KEYUP | KEYEVENTF_EXTENDEDKEY;
        if (SendInput(3, replay, sizeof(INPUT)) == 3) return 1; // the replay carries the release
    }
    return CallNextHookEx(nullptr, code, message, data);
}
inline DWORD WINAPI loop(void* ready) {
    MSG msg;
    PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
    hook() = SetWindowsHookExW(WH_KEYBOARD_LL, proc, GetModuleHandleW(nullptr), 0);
    active = hook() != nullptr;
    SetEvent((HANDLE)ready);
    if (hook()) {
        // This hook stays on while a fullscreen game is in front (owner, 4.11.2026): with it off, Win in a borderless
        // game opened Start over the game. It only acts on a lone Win release and Ctrl+Esc; every other key passes
        // straight on. The Win-chord hook (winkeys) is still taken off in games.
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);
        if (hook()) UnhookWindowsHookEx(hook());
        hook() = nullptr;
    }
    active = false;
    return 0;
}
inline void sync(bool wanted) {
    if (!wanted && thread) {
        PostThreadMessageW(threadId, WM_QUIT, 0, 0);
        WaitForSingleObject(thread, 2000); // it only waits in GetMessage; core code is never unloaded
        CloseHandle(thread);
        thread = nullptr;
        threadId = 0;
        active = false;
    } else if (wanted && !thread) {
        auto ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!ready) return;
        thread = CreateThread(nullptr, 0, loop, ready, 0, &threadId);
        if (thread) WaitForSingleObject(ready, 2000);
        CloseHandle(ready);
        if (thread && !active) { // hook refused: do not keep a dead thread handle
            PostThreadMessageW(threadId, WM_QUIT, 0, 0);
            WaitForSingleObject(thread, 2000);
            CloseHandle(thread);
            thread = nullptr;
            threadId = 0;
        }
    }
}
} // namespace startmenu
// This configuration cuts the monitor's work area itself (panel.cpp: own taskbar mode, or shell mode with reserveWorkArea).
static bool cuttingConfig(const wchar_t* config, bool shell) {
    if (shell) return GetPrivateProfileIntW(L"appearance", L"reserveWorkArea", 0, config) != 0;
    return GetPrivateProfileIntW(L"tray", L"takeover", 0, config) != 0 &&
           GetPrivateProfileIntW(L"explorer", L"hideTaskbar", 0, config) != 0;
}
// `[game] keepHooks=`: programs whose fullscreen is no game (common.hpp keepHooksProcess reads this variable in every module).
static void applyGameSettings() {
    auto list = ini(configPath.c_str(), L"game", L"keepHooks", DefaultKeepHooks);
    SetEnvironmentVariableW(KeepHooksVariable, list.empty() ? nullptr : list.c_str());
}
static void applyTaskbar() {
    applyGameSettings();
    bool wanted = !safeActive && !shellMode && !licenseHold && GetPrivateProfileIntW(L"explorer", L"hideTaskbar", 0, configPath.c_str()) != 0;
    // The lone-Win hook (Start menu -> launcher) is a keyboard hook too: only when the user let NotNow take Win (modifier=win).
    startmenu::sync(wanted && GetPrivateProfileIntW(L"explorer", L"startMenu", 0, configPath.c_str()) == 0 &&
                    modifierFor(configPath.c_str(), FALSE) == MOD_WIN);
    if (wanted && !taskbarHidden && taskbarOriginal >= 0) {
        // Auto-hide first (no reserved area, no hover pop-up), then take the window off the screen and keep it off.
        journal::setTaskbarChanged(journal::path(configPath), true); // written before the change; the watcher clears it
        taskbar::rememberOriginal(taskbarOriginal);
        if (!taskbar::hidden(taskbarOriginal)) taskbar::set(taskbarOriginal | ABS_AUTOHIDE);
        taskbar::conceal();
        SetTimer(controller, 3, 1000, nullptr);
        taskbarHidden = true;
    } else if (!wanted && taskbarHidden) {
        KillTimer(controller, 3);
        if (taskbar::set(taskbarOriginal)) taskbar::forgetOriginal();
        taskbar::reveal();
        taskbarHidden = false;
    } else if (!wanted && !safeActive && taskbarOwed && taskbarOriginal >= 0) {
        if (taskbar::set(taskbarOriginal)) taskbar::forgetOriginal(); // the journal entry stays: the watcher writes the same flags again at the end
        taskbar::reveal();
    }
    taskbarOwed = false;
}
// `[windows] disableSnap=1`: Windows' own Snap would fight the tiler. The original is journaled before anything changes (the
// watcher gives it back after a crash, `--recover` by hand). Safe mode changes nothing.
static void trace(const std::wstring& text);
static void applySnap() {
    bool wanted = !safeActive && GetPrivateProfileIntW(L"windows", L"disableSnap", 1, configPath.c_str()) != 0; // a missing key: Snap off, NotNow tiles (R24)
    auto file = journal::path(configPath);
    if (wanted && !snapOff) {
        auto original = snap::read();
        journal::State kept;
        if (journal::read(file, kept) == journal::Load::Ok && kept.snapChanged && kept.snap.any()) original = kept.snap; // an earlier run left it off
        if (original.any() && !journal::setSnap(file, original, true)) // journaled first, or not changed at all
            trace(L"Snap left on: the recovery journal could not be written");
        else if (original.any()) {
            snap::off();
            snapOriginal = original;
            snapOff = true;
            trace(L"Snap switched off (arranging=" + std::to_wstring(original.arranging) + L" flyout=" + std::to_wstring(original.flyout) +
                  L" bar=" + std::to_wstring(original.bar) + L" assist=" + std::to_wstring(original.assist) + L")");
        }
    } else if (!wanted && snapOff) {
        if (snap::back(snapOriginal)) journal::setSnap(file, snapOriginal, false);
        snapOff = false;
    }
}
extern "C" __declspec(dllexport) UINT HostAbiVersion() {
    return ModuleAbi;
}
// The Direct3D device the modules share (render_share.hpp); only for the thread that runs the modules.
extern "C" __declspec(dllexport) rendershare::Slot* NotNowDeviceShare() {
    static rendershare::Slot slot;
    return controller && GetWindowThreadProcessId(controller, nullptr) == GetCurrentThreadId() ? &slot : nullptr;
}
static std::vector<std::pair<WPARAM, LPARAM>> startupCommands;
static std::vector<std::pair<WPARAM, LPARAM>> startupNotices;
static int moduleActivity = 0;
static bool reloadPending = false, reloading = false;
static void enterModule() {
    ++moduleActivity;
}
static void leaveModule() {
    --moduleActivity;
    if (moduleActivity == 0 && reloadPending && !reloading) PostMessageW(controller, EV_RELOAD, 0, 0);
}
static void trace(const std::wstring& text) {
    logLine(configPath + L".log", std::to_wstring(GetCurrentProcessId()) + L" " + text);
}
static HANDLE stopWorkersEvent = nullptr;
static std::vector<HANDLE> workerThreads;
static void trackWorker(HANDLE thread) {
    for (auto it = workerThreads.begin(); it != workerThreads.end();) {
        if (WaitForSingleObject(*it, 0) == WAIT_OBJECT_0) {
            CloseHandle(*it);
            it = workerThreads.erase(it);
        } else
            ++it;
    }
    workerThreads.push_back(thread);
}
static void stopWorkers() {
    if (stopWorkersEvent) SetEvent(stopWorkersEvent);
    if (!workerThreads.empty()) {
        WaitForMultipleObjects((DWORD)std::min<size_t>(workerThreads.size(), MAXIMUM_WAIT_OBJECTS), workerThreads.data(), TRUE, 5000);
        for (HANDLE t : workerThreads) CloseHandle(t);
        workerThreads.clear();
    }
    if (stopWorkersEvent) {
        CloseHandle(stopWorkersEvent);
        stopWorkersEvent = nullptr;
    }
}
// The Store licence (store_license.hpp). Asked on a worker thread a few seconds after start, never before the panel is up;
// the answer arrives as EV_LICENSE (wParam = license::encode). EV_LICENSE_DONE: the trial-ended card closed (wParam 1 = Exit).
constexpr UINT EV_LICENSE = WM_APP + 40, EV_LICENSE_DONE = WM_APP + 41;
static void checkLicense(DWORD delayMs) {
    struct Job { HWND window; DWORD delay; std::wstring config; HANDLE stop; };
    auto job = new Job{controller, delayMs, configPath, stopWorkersEvent};
    auto work = [](void* parameter) -> DWORD {
        std::unique_ptr<Job> job((Job*)parameter);
        if (job->stop && job->delay && WaitForSingleObject(job->stop, job->delay) == WAIT_OBJECT_0) return 0;
        if (!job->stop && job->delay) Sleep(job->delay);
        if (job->stop && WaitForSingleObject(job->stop, 0) == WAIT_OBJECT_0) return 0;
        license::Info real, fake;
        if (license::storeIdentity()) real = license::query(job->window);
        bool faked = license::fake(fake);
        auto info = faked ? license::stricter(real, fake) : real;
        auto line = std::wstring(L"Licence: ") + license::name(info.state) +
                    (info.state == license::State::Trial ? L", " + std::to_wstring(info.days) + L" days left" : L"") +
                    (faked ? L" (NOTNOW_FAKE_LICENSE)" : L"") +
                    (info.state == license::State::Unknown ? L"; runs normally: " + (real.note.empty() ? std::wstring(L"no answer") : real.note) : L"");
        logLine(job->config + L".log", std::to_wstring(GetCurrentProcessId()) + L" " + line);
        if (!job->stop || WaitForSingleObject(job->stop, 0) != WAIT_OBJECT_0)
            PostMessageW(job->window, EV_LICENSE, (WPARAM)license::encode(info), 0);
        return 0;
    };
    if (auto thread = CreateThread(nullptr, 0, work, job, 0, nullptr)) trackWorker(thread);
    else delete job;
}
// An expired trial: the card runs in NotNowOnboarding.exe (the core draws no Direct2D); this thread waits for its answer.
static void showTrialEnded() {
    struct Job { HWND window; std::wstring exe; std::wstring arguments; std::wstring config; HANDLE stop; };
    auto job = new Job{controller, root + L"\\NotNowOnboarding.exe", L"--trial-ended --config \"" + configPath + L"\"", configPath, stopWorkersEvent};
    auto work = [](void* parameter) -> DWORD {
        std::unique_ptr<Job> job((Job*)parameter);
        SHELLEXECUTEINFOW run{sizeof(run)};
        run.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
        run.lpFile = job->exe.c_str();
        run.lpParameters = job->arguments.c_str();
        run.nShow = SW_SHOWNORMAL;
        DWORD code = 0;
        bool quitting = false;
        if (!ShellExecuteExW(&run) || !run.hProcess)
            logLine(job->config + L".log", std::to_wstring(GetCurrentProcessId()) + L" Licence: the trial-ended window could not start; runs normally");
        else {
            if (job->stop) {
                HANDLE handles[2] = {run.hProcess, job->stop};
                quitting = WaitForMultipleObjects(2, handles, FALSE, INFINITE) == WAIT_OBJECT_0 + 1;
            } else
                WaitForSingleObject(run.hProcess, INFINITE);
            if (!quitting) GetExitCodeProcess(run.hProcess, &code);
            CloseHandle(run.hProcess);
        }
        if (!quitting) PostMessageW(job->window, EV_LICENSE_DONE, code == (DWORD)license::QuitCode ? 1 : 0, 0);
        return 0;
    };
    if (auto thread = CreateThread(nullptr, 0, work, job, 0, nullptr)) trackWorker(thread);
    else {
        delete job;
        PostMessageW(controller, EV_LICENSE_DONE, 0, 0);
    }
}
static bool loadModule(const wchar_t* name) {
    trace(L"Loading " + std::wstring(name));
    auto path = root + L"\\" + name + L".dll";
    auto lib = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    trace((lib ? L"Library loaded " : L"Library load failed ") + std::wstring(name) +
          (lib ? L"" : L" error=" + std::to_wstring(GetLastError())));
    auto version = lib ? (UINT(*)())GetProcAddress(lib, "AbiVersion") : nullptr;
    if (!version || version() != ModuleAbi) {
        if (lib) FreeLibrary(lib);
        trace(L"Incompatible module ABI: " + std::wstring(name));
        return false;
    }
    auto start = lib ? (StartFn)GetProcAddress(lib, "Start") : nullptr;
    auto stop = lib ? (StopFn)GetProcAddress(lib, "Stop") : nullptr;
    auto event = lib ? (EventFn)GetProcAddress(lib, "Event") : nullptr;
    if (!start || !stop || !start(&host)) {
        if (start && stop) stop();
        if (lib) FreeLibrary(lib);
        trace(L"Failed module " + std::wstring(name));
        return false;
    }
    auto filter = (FilterFn)GetProcAddress(lib, "Filter");
    modules.push_back({lib, stop, event, name, filter});
    trace(L"Started " + std::wstring(name));
    return true;
}
static void syncHooks();
// Windows managed by a previous core that died together with its watcher
// (for example via "End process tree") keep their NotNow Shell properties.
// Return them before this core starts managing the desktop.
static BOOL CALLBACK adoptOrphan(HWND w, LPARAM) {
    auto owner = (DWORD)(UINT_PTR)GetPropW(w, L"NotNow.Managed");
    if (!owner || owner == GetCurrentProcessId() || recovery::controller(owner)) return TRUE;
    recovery::restore(w, (LPARAM)owner);
    return TRUE;
}
static void signalShellReady() {
    // Winlogon waits for this event before dismissing the welcome screen.
    if (auto ready = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"msgina: ShellReadyEvent")) {
        SetEvent(ready);
        CloseHandle(ready);
        trace(L"Signalled ShellReadyEvent");
    } else
        trace(L"ShellReadyEvent unavailable error=" + std::to_wstring(GetLastError()));
}
// `palette=material` takes its hue from the wallpaper: keep the cached seed current. `material` and `clarity` follow the
// Windows light/dark app mode. True when the colours the windows would pick changed (new wallpaper, or the mode flipped).
static int lastLight = -1; // the app mode the windows were last coloured for (-1: the theme does not follow it)
static bool refreshThemeSeed() {
    auto palette = ini(configPath.c_str(), L"appearance", L"palette", L"custom");
    bool accent = ini(configPath.c_str(), L"appearance", L"accentFrom", L"theme") == L"wallpaper"; // any palette, accent from the wallpaper
    if (!skin::followsAppMode(palette)) {
        lastLight = -1;
        return accent && wallpaperseed::refresh();
    }
    bool changed = (palette == L"material" || accent) && wallpaperseed::refresh(); // clarity only follows the app mode
    int light = skin::appsUseLight() ? 1 : 0;
    if (lastLight >= 0 && lastLight != light) changed = true;
    lastLight = light;
    return changed;
}
static void reload() {
    if (moduleActivity || reloading) {
        reloadPending = true;
        return;
    }
    reloading = true;
    reloadPending = false;
    WritePrivateProfileStringW(nullptr, nullptr, nullptr, configPath.c_str());
    refreshThemeSeed(); // before the modules read their colours
    for (size_t i = modules.size(); i > 0; --i)
        if (!moduleWanted(modules[i - 1].name.c_str())) {
            auto m = modules[i - 1];
            m.stop();
            FreeLibrary(m.library);
            modules.erase(modules.begin() + i - 1);
        }
    for (auto& m : modules)
        if (m.event) m.event(EV_CONFIG, 0, 0);
    for (auto name : {L"windows", L"panel", L"launcher", L"tray"}) {
        bool loaded = std::any_of(modules.begin(), modules.end(), [&](auto& m) { return m.name == name; });
        if (!loaded && moduleWanted(name)) loadModule(name);
    }
    syncHooks();
    applyTaskbar();
    applySnap();
    SetPropW(controller, L"NotNow.ConfigRevision", (HANDLE)++configRevision);
    reloading = false;
    if (reloadPending) PostMessageW(controller, EV_RELOAD, 0, 0);
    PostMessageW(controller, EV_REFRESH, 0, 0);
}
static void CALLBACK changed(HWINEVENTHOOK, DWORD event, HWND w, LONG object, LONG, DWORD, DWORD) {
    if (event == EVENT_OBJECT_LOCATIONCHANGE) {
        // Fullscreen video changes geometry without changing foreground. Avoid feeding ordinary animated tiles
        // back into the layout on every frame; remember the borderless candidate so its exit is reported too.
        static HWND candidate = nullptr;
        if (!w || object != OBJID_WINDOW || w != foregroundWindow()) return;
        bool borderless = hasNoCaption(w) || IsZoomed(w);
        bool relevant = borderless || w == candidate;
        candidate = borderless ? w : nullptr;
        if (!relevant) return;
    }
    if (event == EVENT_SYSTEM_FOREGROUND && w) PostMessageW(controller, EV_FOREGROUND, 0, (LPARAM)w);
    if ((event == EVENT_SYSTEM_MINIMIZESTART || event == EVENT_SYSTEM_MINIMIZEEND) && w) {
        PostMessageW(controller, EV_MINIMIZE, event, (LPARAM)w); return;
    }
    if (event == EVENT_SYSTEM_MOVESIZESTART || event == EVENT_SYSTEM_MOVESIZEEND) {
        PostMessageW(controller, EV_DRAG, event, (LPARAM)w);
        return;
    }
    // A window kept hidden for another workspace got hidden (again): ours, or its application closed it to the tray (windows.cpp).
    if (event == EVENT_OBJECT_HIDE && w && object == OBJID_WINDOW && GetPropW(w, L"NotNow.Hidden")) PostMessageW(controller, EV_HIDDEN, 0, (LPARAM)w);
    // Only top-level windows matter to the shell; a title change is batched longer (terminals and players retitle at 10+ Hz).
    if (w && object == OBJID_WINDOW && GetAncestor(w, GA_PARENT) == GetDesktopWindow()) {
        bool lazy = event == EVENT_OBJECT_NAMECHANGE;
        auto& posted = lazy ? lazyRefreshPosted : urgentRefreshPosted;
        if (!posted.exchange(true) && !PostMessageW(controller, EV_REFRESH, lazy ? 1 : 0, 0)) posted = false;
    }
}
static DWORD WINAPI eventLoop(void* ready) {
    MSG message;
    PeekMessageW(&message, nullptr, WM_USER, WM_USER, PM_NOREMOVE); // creates the queue before the hooks exist
    // Slot 1 (foreground) always stays: it is what tells the core that a game came and went. The others only matter for the
    // tiling and the panel, which sleep while a game is in front, so they are taken off then (WM_APP + 1 to this thread).
    HWINEVENTHOOK hooks[6] = {};
    auto hook = [&](int slot, bool on) {
        if (!on) {
            if (hooks[slot]) UnhookWinEvent(hooks[slot]);
            hooks[slot] = nullptr;
            return;
        }
        if (hooks[slot]) return;
        switch (slot) {
            case 0: hooks[0] = SetWinEventHook(EVENT_OBJECT_CREATE, EVENT_OBJECT_HIDE, nullptr, changed, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS); break;
            case 1: hooks[1] = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, changed, 0, 0, WINEVENT_OUTOFCONTEXT); break;
            case 2: hooks[2] = SetWinEventHook(EVENT_OBJECT_NAMECHANGE, EVENT_OBJECT_NAMECHANGE, nullptr, changed, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS); break;
            case 3: hooks[3] = SetWinEventHook(EVENT_SYSTEM_MOVESIZESTART, EVENT_SYSTEM_MOVESIZEEND, nullptr, changed, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS); break;
            case 4: hooks[4] = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, nullptr, changed, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS); break;
            default: hooks[5] = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, changed, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS); break;
        }
    };
    for (int slot = 0; slot < 6; ++slot) hook(slot, true);
    SetEvent((HANDLE)ready);
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (!message.hwnd && message.message == WM_APP + 1) {
            for (int slot : {0, 2, 3, 4, 5}) hook(slot, message.wParam == 0);
            continue;
        }
        DispatchMessageW(&message);
    }
    for (int slot = 0; slot < 6; ++slot) hook(slot, false);
    return 0;
}
// The event thread only posts to the controller and never waits for the UI thread, so joining it cannot deadlock.
static void stopEvents() {
    if (!eventThread) return;
    PostThreadMessageW(eventThreadId, WM_QUIT, 0, 0);
    WaitForSingleObject(eventThread, 5000);
    CloseHandle(eventThread);
    eventThread = nullptr;
    eventThreadId = 0;
}
static void startEvents() {
    auto ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ready) return;
    eventThread = CreateThread(nullptr, 0, eventLoop, ready, 0, &eventThreadId);
    if (eventThread) WaitForSingleObject(ready, 5000);
    else trace(L"WinEvent thread could not be created");
    CloseHandle(ready);
}
// Starts a fresh core (same arguments, safe mode on or off) that waits for this one to end, then closes this one.
static void restartSelf(bool safe) {
    wchar_t exe[32768];
    GetModuleFileNameW(nullptr, exe, 32768);
    std::wstring line = L"\"" + std::wstring(exe) + L"\"";
    for (size_t i = 0; i < launchArguments.size(); ++i) {
        if (launchArguments[i] == L"--safe" || launchArguments[i] == L"--no-safe") continue;
        if (launchArguments[i] == L"--wait-for") {
            ++i;
            continue;
        }
        line += L" \"" + launchArguments[i] + L"\"";
    }
    line += safe ? L" --safe" : L" --no-safe"; // --no-safe: the restart is the user's answer, no Shift/crash offer overrides it
    line += L" --wait-for " + std::to_wstring(GetCurrentProcessId());
    SetEnvironmentVariableW(L"NOTNOW_SAFE", nullptr); // the new core decides for itself
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(exe, line.data(), nullptr, nullptr, FALSE, 0, nullptr, root.c_str(), &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        trace(safe ? L"Restarting in safe mode" : L"Restarting normally");
        DestroyWindow(controller);
    } else {
        if (safeActive) SetEnvironmentVariableW(L"NOTNOW_SAFE", L"1");
        trace(L"Restart failed error=" + std::to_wstring(GetLastError()));
    }
}
// The offer after repeated crashes: Yes starts safe mode, and so does doing nothing for PromptSeconds.
static bool askSafeMode() {
    static std::atomic<bool> answered;
    answered = false;
    auto countdown = CreateThread(
        nullptr, 0,
        [](void*) -> DWORD {
            for (int i = 0; i < safemode::PromptSeconds * 10 && !answered; ++i) Sleep(100);
            if (answered) return 0;
            EnumWindows(
                [](HWND w, LPARAM) -> BOOL {
                    DWORD pid = 0;
                    wchar_t cls[16]{}, title[16]{};
                    GetWindowThreadProcessId(w, &pid);
                    GetClassNameW(w, cls, 16);
                    GetWindowTextW(w, title, 16);
                    if (pid == GetCurrentProcessId() && !wcscmp(cls, L"#32770") && !wcscmp(title, L"NotNow Shell")) PostMessageW(w, WM_COMMAND, IDYES, 0);
                    return TRUE;
                },
                0);
            return 0;
        },
        nullptr, 0, nullptr);
    auto answer = MessageBoxW(nullptr,
                              tr::pick(L"NotNow Shell ended unexpectedly several times in a row. Start in safe mode (no keyboard or mouse hooks, "
                                       L"Explorer's taskbar left alone, no tiling)? Safe mode starts by itself in 10 seconds.",
                                       L"NotNow Shell несколько раз подряд завершился аварийно. Запустить в безопасном режиме (без перехвата "
                                       L"клавиатуры и мыши, панель задач Проводника не трогается, без авто-раскладки)? Через 10 секунд безопасный "
                                       L"режим запустится сам."),
                              L"NotNow Shell", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON1 | MB_TOPMOST | MB_SETFOREGROUND);
    answered = true;
    if (countdown) {
        WaitForSingleObject(countdown, 2000);
        CloseHandle(countdown);
    }
    return answer != IDNO;
}
// A fullscreen game or video is in front (only with one monitor: with several, the panel of another monitor stays alive). The modules
// get EV_GAME and give back what they can (GPU device, timers, polls); EV_REFRESH is held back; the heavy WinEvent hooks come off.
// Leaving restores everything and asks for one full refresh. Never touches a window of the game.
static void setGame(bool on) {
    if (on == gameMode) return;
    if (on) {
        for (auto& x : modules)
            if (x.event) x.event(EV_REFRESH, 0, 0); // the panel hides, as it always did, before it is told to sleep
        gameMode = true;
        SetPropW(controller, GameProperty, (HANDLE)1);
        trace(L"game in front: background work suspended");
    } else {
        gameMode = false;
        RemovePropW(controller, GameProperty);
        trace(L"game left the front: background work resumed");
    }
    SetTimer(controller, 6, on ? 2000 : 1000, nullptr); // a late fullscreen is caught within a second, the end of a game within two
    if (eventThreadId) PostThreadMessageW(eventThreadId, WM_APP + 1, on ? 1 : 0, 0);
    for (auto& x : modules)
        if (x.event) x.event(EV_GAME, on ? 1 : 0, 0);
    if (!on) {
        SetTimer(controller, 4, 300, nullptr); // look at the wallpaper again (timer 5 does not run meanwhile)
        refreshMissed = false;
        PostMessageW(controller, EV_REFRESH, 0, 0);
    }
}
// A fullscreen game restored from minimized one panel band away (fullscreen_shift.hpp) goes back over its monitor; the game
// watch looks again once the asynchronous move is done (timer 8). Only the position changes, nothing is sent to the game.
// The same window is moved at most once in 2 s, so an application that insists on the work area cannot make a loop.
static bool reseatShiftedFullscreen(HWND w) {
    static HWND lastWindow = nullptr;
    static ULONGLONG lastAt = 0;
    if (!w || !IsWindowVisible(w) || IsIconic(w) || IsZoomed(w) || GetPropW(w, L"NotNow.FullTile")) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId() || shellSurfaceProcess(pid)) return false;
    workarea::Monitor monitor;
    if (!workarea::info(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), monitor)) return false;
    RECT frame{}, outer{};
    if (!GetWindowRect(w, &outer)) return false;
    if (FAILED(DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame)))) frame = outer;
    int dx = 0, dy = 0;
    if (!fullshift::offset(frame, monitor.bounds, monitor.work, dx, dy)) return false;
    auto now = GetTickCount64();
    if (w == lastWindow && now - lastAt < 2000) return false;
    lastWindow = w;
    lastAt = now;
    wchar_t cls[64]{};
    GetClassNameW(w, cls, 64);
    trace(L"fullscreen window restored one panel band away, moved back over the monitor: " + std::wstring(cls) + L" by " +
          std::to_wstring(dx) + L"," + std::to_wstring(dy));
    SetWindowPos(w, nullptr, outer.left + dx, outer.top + dy, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
    return true;
}
static void watchGame() {
    static HWND previousCover = nullptr;
    auto front = foregroundWindow();
    auto covered = front ? coveringForeground(MonitorFromWindow(front, MONITOR_DEFAULTTONULL)) : nullptr;
    if (covered != previousCover) {
        previousCover = covered;
        PostMessageW(controller, EV_REFRESH, 0, 0);
    }
    if (!sessionEnding && reseatShiftedFullscreen(foregroundWindow())) SetTimer(controller, 8, 150, nullptr);
    bool game = !sessionEnding && GetSystemMetrics(SM_CMONITORS) == 1 && gameInFront();
    if (game != gameMode) setGame(game);
}
// Refresh requests of the WinEvent hooks come in bursts (a window being created fires several events): after the first one
// is served, the rest within BatchMs are folded into one more refresh.
constexpr UINT BatchMs = 16;
static double lastRefreshMs = -1000;
static double qpcMs() {
    static LARGE_INTEGER frequency{};
    if (!frequency.QuadPart) QueryPerformanceFrequency(&frequency);
    LARGE_INTEGER counter;
    QueryPerformanceCounter(&counter);
    return counter.QuadPart * 1000.0 / frequency.QuadPart;
}
static void refreshModules() {
    watchGame(); // may put the modules to sleep (after one last refresh)
    if (gameMode)
        refreshMissed = true;
    else
        for (auto& x : modules)
            if (x.event) x.event(EV_REFRESH, 0, 0);
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (m == shellMessage && shellMessage) {
        for (auto& module : modules)
            if (module.name == L"panel" && module.event) module.event(m, a, b);
        PostMessageW(w, EV_REFRESH, 0, 0);
        return 0;
    }
    // ITaskbarList3 addresses TaskbandHWND on our own tray. The icon is borrowed for this synchronous call:
    // the panel copies it before returning, without redirecting or changing Explorer's taskband.
    if (m == WM_USER + 79 || m == WM_USER + 64 || m == WM_USER + 65) { // overlay icon, progress value, progress state
        for (auto& module : modules)
            if (module.name == L"panel" && module.event) module.event(m, a, b);
        return 0;
    }
    switch (m) {
        case EV_HEALTH: return moduleActivity;
        case EV_RELOAD:
            if (reloadPending && !moduleActivity && !reloading) reload();
            return 0;
        case WM_POWERBROADCAST:
            if (a == PBT_APMRESUMEAUTOMATIC || a == PBT_APMRESUMESUSPEND) {
                for (auto& x : modules)
                    if (x.event) x.event(EV_DISPLAY, 0, 0);
                PostMessageW(w, EV_REFRESH, 0, 0);
            }
            return TRUE;
        case WM_SYSCOLORCHANGE:
        case WM_SETTINGCHANGE:
            // A game in front: settings keep changing all the time on some PCs (a live wallpaper, colour effects); the modules look
            // at everything again when it leaves (timer 4 and the full refresh of setGame).
            if (gameMode) return 0;
            // A new wallpaper or the app light/dark switch: look again once the burst of notifications is over.
            if (a == SPI_SETDESKWALLPAPER || (b && !wcscmp((const wchar_t*)b, L"ImmersiveColorSet"))) {
                SetTimer(w, 4, 800, nullptr);
                // The light/dark switch itself is already in the registry when it is announced: recolour now, not 800 ms later
                // (the wait is for a wallpaper file still being written).
                if (lastLight >= 0 && lastLight != (skin::appsUseLight() ? 1 : 0) && refreshThemeSeed()) {
                    reloadPending = true;
                    PostMessageW(w, EV_RELOAD, 0, 0);
                }
            }
            PostMessageW(w, EV_REFRESH, 0, 0);
            return 0;
        case WM_DISPLAYCHANGE:
            for (auto& x : modules)
                if (x.event) x.event(EV_DISPLAY, 0, 0);
            PostMessageW(w, EV_REFRESH, 0, 0);
            return 0;
        case EV_REFRESH:
            (a ? lazyRefreshPosted : urgentRefreshPosted) = false; // the event thread may post the next one
            // Leading edge: the first urgent request after a quiet moment is served at once (a 16 ms WM_TIMER fires 16..31 ms
            // later, which is a visible delay before a layout starts to move); requests that follow within BatchMs are batched.
            if (!pending && !a && qpcMs() - lastRefreshMs >= BatchMs) {
                lastRefreshMs = qpcMs();
                refreshModules();
                return 0;
            }
            if (!pending) {
                pending = true;
                pendingLazy = a != 0;
                SetTimer(w, 1, pendingLazy ? 150 : BatchMs, nullptr);
            } else if (pendingLazy && !a) { // an urgent request shortens a waiting title-change batch
                pendingLazy = false;
                SetTimer(w, 1, BatchMs, nullptr);
            }
            return 0;
        case WM_TIMER:
            if (a == 7) {
                if (gameInFront()) { SetTimer(w, 7, 15000, nullptr); return 0; }
                KillTimer(w, 7);
                if (guideDue() && GetFileAttributesW((root + L"\\NotNowOnboarding.exe").c_str()) != INVALID_FILE_ATTRIBUTES)
                    PostMessageW(w, EV_COMMAND, ShowOnboarding, 0);
                return 0;
            }
            if (a == 11) { // the next look at a running trial
                KillTimer(w, 11);
                checkLicense(0);
                return 0;
            }
            if (a == 9) {
                KillTimer(w, 9);
                if (!safeActive) backupGood(configPath);
                return 0;
            }
            if (a == 6) { // the game watch: the foreground event is the fast path, this catches a game that goes fullscreen late
                watchGame();
                return 0;
            }
            if (a == 8) { // a shifted fullscreen window was just moved back (reseatShiftedFullscreen): look at it again
                KillTimer(w, 8);
                watchGame();
                return 0;
            }
            if (a == 4 || a == 5) {
                if (a == 5 && gameMode) return 0;
                if (a == 4) KillTimer(w, 4);
                bool seed = refreshThemeSeed();
                // Windows' own wallpaper announces a change (WM_SETTINGCHANGE, timer 4); only Wallpaper Engine changes it silently:
                // without the engine the poll slows to 15 s (each look reads the INI and the wallpaper file; 7.11.2026).
                if (a == 5) SetTimer(w, 5, wallpaperseed::engineRunning ? 3000 : 15000, nullptr);
                if (seed) {
                    reloadPending = true;
                    PostMessageW(w, EV_RELOAD, 0, 0);
                }
                return 0;
            }
            if (a == 3) {
                // Explorer does bring its taskbar back over a game (a flashing game button, 4.11.2026 in Dota): in a game
                // only a visible primary taskbar costs the full pass, otherwise it is a FindWindow per second. The tray
                // takeover window has the same class but belongs to this process.
                bool shown = !gameMode;
                for (HWND bar = nullptr; !shown && (bar = FindWindowExW(nullptr, bar, L"Shell_TrayWnd", nullptr)) != nullptr;) {
                    DWORD owner = 0;
                    GetWindowThreadProcessId(bar, &owner);
                    shown = owner != GetCurrentProcessId() && IsWindowVisible(bar);
                }
                if (taskbarHidden && shown) taskbar::conceal();
                // Explorer was restarted: its new taskbar window announced TaskbarCreated to the programs while it stood on top, so their tray icons
                // went to it. Once it is hidden and sunk again, the broadcast is repeated (a second later) so they add their icons to ours.
                static HWND lastBar = nullptr;
                static bool repeatBroadcast = false;
                if (repeatBroadcast) {
                    repeatBroadcast = false;
                    PostMessageW(HWND_BROADCAST, RegisterWindowMessageW(L"TaskbarCreated"), 0, 0);
                } else if (taskbarHidden) {
                    HWND bar = nullptr, found = nullptr;
                    while ((bar = FindWindowExW(nullptr, bar, L"Shell_TrayWnd", nullptr)) != nullptr) {
                        DWORD owner = 0;
                        GetWindowThreadProcessId(bar, &owner);
                        if (owner != GetCurrentProcessId()) found = bar;
                    }
                    if (found && found != lastBar) {
                        repeatBroadcast = lastBar != nullptr; // the first window seen is the one Explorer had at our start
                        lastBar = found;
                    }
                }
                return 0;
            }
            if (a == 2 && hotSwapMode) {
                if (auto explorer = hotSwap::explorerShell(nullptr, true)) {
                    CloseHandle(explorer);
                    KillTimer(w, 2);
                    trace(L"Visible Explorer taskbar returned; ending hot swap");
                    PostMessageW(w, WM_CLOSE, 0, 0);
                }
                return 0;
            }
            if (a == 1) {
                KillTimer(w, 1);
                pending = false;
                lastRefreshMs = qpcMs();
                refreshModules();
            }
            return 0;
        case EV_COMMAND:
            if (!initialized && a != Quit && a != RestoreExplorer) {
                startupCommands.push_back({a, b});
                return 0;
            }
            if (a == ShowOnboarding) {
                if (auto existing = FindWindowW(onboarding::WindowClass, nullptr)) {
                    ShowWindowAsync(existing, SW_RESTORE); SetForegroundWindow(existing);
                } else {
                    auto arguments = L"--config \"" + configPath + L"\" --parent " + std::to_wstring(GetCurrentProcessId()) + (shellMode ? L" --shell-mode" : L"");
                    // The very first time the short wizard comes before the guide (onboarding_wizard.hpp).
                    if (onboarding::due(configPath, 0) == onboarding::Due::Welcome) arguments += L" --wizard";
                    run(w, (root + L"\\NotNowOnboarding.exe").c_str(), arguments.c_str());
                }
                return 0;
            }
            if (a == ReloadConfig) {
                reload();
                return 0;
            }
            if (a == ShowSettings && std::none_of(modules.begin(), modules.end(), [](auto& module) {
                    return module.name == L"launcher";
                })) {
                if (!loadModule(L"launcher")) {
                    run(w, L"notepad.exe", (L"\"" + configPath + L"\"").c_str());
                    return 0;
                }
            }
            if (a == OpenFiles) {
                // Default: Windows Explorer. In standalone mode without Explorer (--shell/--hot-swap, experimental),
                // explorer.exe still opens a folder window without starting the shell desktop.
                auto manager = ini(configPath.c_str(), L"applications", L"File Manager", L"explorer.exe");
                if (manager.empty()) manager = L"explorer.exe";
                // An open Explorer folder window comes forward instead of a new one: repeated clicks stacked dozens of
                // windows (11.11.2026 tester report). Ctrl+N in Explorer still opens another one.
                if (!_wcsicmp(manager.c_str(), L"explorer.exe") || !_wcsicmp(manager.c_str(), L"explorer")) {
                    HWND open = nullptr;
                    EnumWindows(
                        [](HWND h, LPARAM out) -> BOOL {
                            wchar_t cls[32]{};
                            GetClassNameW(h, cls, 32);
                            if (wcscmp(cls, L"CabinetWClass") || !IsWindowVisible(h)) return TRUE;
                            *(HWND*)out = h; // z-order: the first one is the most recently used
                            return FALSE;
                        },
                        (LPARAM)&open);
                    if (open) {
                        activate(open, true);
                        return 0;
                    }
                }
                run(w, manager);
                return 0;
            }
            if (a == OpenSound) {
                // A second request while the mixer is open closes it, so the panel button works as a toggle.
                if (auto open = FindWindowW(L"NotNow.Mixer", nullptr))
                    PostMessageW(open, WM_CLOSE, 0, 0);
                else {
                    auto arguments = L"--config \"" + configPath + L"\"";
                    // The panel button passes its screen position (packed signed words) so the mixer opens under it.
                    POINT where{};
                    if (b) arguments += L" --anchor " + std::to_wstring((short)LOWORD(b)) + L" " + std::to_wstring((short)HIWORD(b));
                    else if (flyoutAnchor(FlyoutSound, where)) arguments += L" --anchor " + std::to_wstring(where.x) + L" " + std::to_wstring(where.y);
                    run(w, L"NotNowMixer.exe", arguments.c_str());
                }
                return 0;
            }
            if (a == OpenNetwork || a == OpenPower) {
                // A second request while the flyout is open closes it, like the mixer.
                if (auto open = FindWindowW(L"NotNow.Control", nullptr)) {
                    PostMessageW(open, WM_CLOSE, 0, 0);
                    return 0;
                }
                auto args = std::wstring(a == OpenNetwork ? L"--network" : L"--power") + L" --config \"" + configPath + L"\"";
                POINT where{};
                if (b) args += L" --anchor " + std::to_wstring((short)LOWORD(b)) + L" " + std::to_wstring((short)HIWORD(b));
                else if (flyoutAnchor(a == OpenNetwork ? FlyoutNetwork : FlyoutPower, where)) args += L" --anchor " + std::to_wstring(where.x) + L" " + std::to_wstring(where.y);
                run(w, L"NotNowControl.exe", args.c_str());
                return 0;
            }
            if (a == RestartSafe || a == RestartNormal) {
                restartSelf(a == RestartSafe);
                return 0;
            }
            if (a == Quit || a == RestoreExplorer) {
                if (a == RestoreExplorer) shellrestore::undoWinlogon();
                // Emergency way back: the sign-in setting is back to explorer.exe (above) and Explorer starts only after this core is
                // gone (started earlier it found the shell role taken and came up as a bare /factory process without a desktop,
                // 01.11.2026): a helper copy of this exe waits for our pid (`--explorer-after`). Taskbar, work area and Snap
                // come back through the normal exit / the recovery journal.
                if (a == RestoreExplorer) {
                    std::wstring self(32768, L'\0');
                    self.resize(GetModuleFileNameW(nullptr, self.data(), (DWORD)self.size()));
                    auto arguments = L"--explorer-after " + std::to_wstring(GetCurrentProcessId());
                    launchNow(w, self.c_str(), arguments.c_str());
                } else if (!hotSwapMode && shellMode) {
                    if (!FindWindowW(L"Shell_TrayWnd", nullptr))
                        launchNow(w, L"explorer.exe"); // the core exits right after: a worker would be cut off
                }
                DestroyWindow(w);
                return 0;
            }
            [[fallthrough]];
        case EV_STATUS:
        case EV_SPACES:
        case EV_FOREGROUND:
        case EV_DRAG:
        case EV_MINIMIZE:
        case EV_HIDDEN:
            if (m == EV_FOREGROUND) watchGame();
            for (auto& x : modules)
                if (x.event) x.event(m, a, b);
            if (m == EV_MINIMIZE) PostMessageW(w, EV_REFRESH, 0, 0);
            return 0;
        case EV_LAUNCH_FAILED: // the launch worker already showed the box; only the error code arrives here
            trace(L"Launch failed (" + std::to_wstring((unsigned long)a) + L")");
            return 0;
        case EV_TILING_FRAME:
        case EV_GROUPS:
        case EV_TILING_NOTICE: {
            if (!initialized) { if (m == EV_TILING_NOTICE) startupNotices.push_back({a, b}); return 0; }
            if (m == EV_TILING_FRAME && std::none_of(modules.begin(), modules.end(), [](const auto& module) {
                    return module.name == L"windows";
                })) a = 0;
            if (m == EV_TILING_FRAME && gameMode) a = 0; // no frame over a game
            if (m == EV_TILING_FRAME && a) b = (LPARAM)GetForegroundWindow();
            auto target = std::find_if(modules.begin(), modules.end(), [](const auto& module) { return module.name == L"panel"; });
            if (target == modules.end())
                target = std::find_if(modules.begin(), modules.end(), [](const auto& module) { return module.name == L"launcher"; });
            if (target != modules.end() && target->event) target->event(m, a, b);
            else if (m == EV_TILING_NOTICE) trace(L"Tiling notification not shown: UI modules are disabled.");
            return 0;
        }
        case EV_LICENSE: {
            auto info = license::decode((LONG_PTR)a);
            SetPropW(w, license::Prop, (HANDLE)license::encode(info)); // the About page reads it
            auto action = license::decide(info);
            if (action == license::Action::TrialLine) SetTimer(w, 11, 6 * 3600 * 1000, nullptr); // a trial can end while the shell runs
            else KillTimer(w, 11);
            if (action == license::Action::Ended && !licenseHold) {
                licenseHold = true; // never without a taskbar: the Windows one is back while the card is open
                applyTaskbar();
                showTrialEnded();
            }
            return 0;
        }
        case EV_LICENSE_DONE:
            licenseHold = false;
            if (a) {
                trace(L"Licence: trial ended, quitting");
                PostMessageW(w, EV_COMMAND, Quit, 0); // the normal exit: taskbar, work area and Snap come back
                return 0;
            }
            SetPropW(w, license::Prop, nullptr);
            applyTaskbar();
            SetTimer(w, 11, 6 * 3600 * 1000, nullptr); // look again later: the Store's offline cache may lag behind a purchase
            return 0;
        case WM_QUERYENDSESSION: return TRUE;
        case WM_ENDSESSION:
            if (a) {
                sessionEnding = true;
                // Windows may end the process as soon as this returns (sign-out, shutdown, a package update or removal asks
                // for ENDSESSION_CLOSEAPP): give the taskbar, work area and Snap back now, before the normal exit path, so a
                // dead core never leaves the screen without a taskbar (review 13.11.2026, item 1). The next start and the
                // watcher find the journal settled and do nothing.
                if (!endSessionJournal.empty()) recovery::restoreJournal(endSessionJournal, GetCurrentProcessId(), false);
                DestroyWindow(w);
            }
            return 0;
        case WM_CLOSE: DestroyWindow(w); return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
static void syncHooks() {
    stopEvents();
    DeregisterShellHookWindow(controller);
    bool events =
        std::any_of(modules.begin(), modules.end(), [](auto& m) { return m.name == L"windows" || m.name == L"panel"; });
    if (!events) return;
    startEvents();
    shellMessage = RegisterWindowMessageW(L"SHELLHOOK");
    RegisterShellHookWindow(controller);
}
static void unsetDefaultTerminal(const std::wstring& consoleKey = L"Console\\%%Startup") {
    static const wchar_t* ClsidText = L"{7C1D5E24-3B6A-4F0E-9D7A-5E8B1C2A4F60}";
    wchar_t now[64]{};
    DWORD bytes = sizeof(now) - sizeof(wchar_t);
    if (RegGetValueW(HKEY_CURRENT_USER, consoleKey.c_str(), L"DelegationTerminal", RRF_RT_REG_SZ, nullptr, now, &bytes) == ERROR_SUCCESS && !_wcsicmp(now, ClsidText)) {
        RegDeleteKeyValueW(HKEY_CURRENT_USER, consoleKey.c_str(), L"DelegationTerminal");
        RegDeleteKeyValueW(HKEY_CURRENT_USER, consoleKey.c_str(), L"DelegationConsole");
    }
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    crash::install(L"NotNow", &configPath);
    steamenv::drop(); // before any helper or program starts: they must not inherit Steam's app ID (steam_env.hpp)
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    int argc = 0;
    auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::wstring> arguments;
    if (argv) {
        for (int i = 1; i < argc; ++i) arguments.emplace_back(argv[i]);
        LocalFree(argv);
    }
    // A packaged install (config/notnow.package beside the program: Steam depot, installer) started without options, from a
    // shortcut of the user's own or a double click in the folder, uses the per-user settings like the Steam launch option.
    // Otherwise it would read the shipped notnow.ini that Steam overwrites on every update (review 6.11.2026).
    if (paths::packagedInstall() && std::find(arguments.begin(), arguments.end(), L"--config") == arguments.end() &&
        std::find(arguments.begin(), arguments.end(), L"--user-config") == arguments.end())
        arguments.emplace_back(L"--user-config");
    launchArguments = arguments;
    bool shiftAtStart = safemode::shiftHeld(); // Shift is sampled again just before the decision
    auto flag = [&](const wchar_t* name) {
        return std::find(arguments.begin(), arguments.end(), name) != arguments.end();
    };
    auto option = [&](const wchar_t* name, const wchar_t* def) {
        for (size_t i = 0; i + 1 < arguments.size(); ++i)
            if (arguments[i] == name) return arguments[i + 1];
        return std::wstring(def);
    };
    const std::pair<const wchar_t*, int> requests[] = {
        {L"--quit", Quit},           {L"--launcher", Launch}, {L"--settings", ShowSettings},
        {L"--reload", ReloadConfig}, {L"--sound", OpenSound}, {L"--network", OpenNetwork},
        {L"--power", OpenPower},     {L"--files", OpenFiles}, {L"--onboarding", ShowOnboarding}};
    for (auto request : requests)
        if (flag(request.first)) {
            HWND existing = nullptr;
            for (int attempt = 0; attempt < 20 && !existing; ++attempt) {
                existing = FindWindowW(L"NotNow.Controller", nullptr);
                if (!existing) Sleep(50);
            }
            if (!existing) return 9;
            return PostMessageW(existing, EV_COMMAND, request.second, 0) ? 0 : 10;
        }
    // --uninstall-cleanup [--autostart-key <HKCU subkey>]: run by Steam's installscript ("Run Process On Uninstall",
    // package-steam.ps1) and by NotNowSetup before the files go (review 6.11.2026). Ends a NotNow Shell started from this
    // folder, gives back what a dead one left changed (taskbar, work area, Snap, tray: the journal), removes the sign-in
    // entry when it starts this copy and takes NotNow Terminal back as Windows' default terminal. The settings stay.
    // Always 0: an uninstaller must not stop on it.
    if (flag(L"--uninstall-cleanup")) {
        wchar_t self[32768]{};
        GetModuleFileNameW(nullptr, self, 32768);
        auto folder = std::filesystem::path(self).parent_path();
        auto fromHere = [&](DWORD pid) {
            wchar_t image[32768]{};
            DWORD size = 32768;
            HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            bool ok = process && QueryFullProcessImageNameW(process, 0, image, &size) &&
                      !_wcsicmp(std::filesystem::path(image).parent_path().c_str(), folder.c_str());
            if (process) CloseHandle(process);
            return ok;
        };
        HWND controller = nullptr;
        while ((controller = FindWindowExW(nullptr, controller, L"NotNow.Controller", nullptr))) {
            DWORD pid = 0;
            GetWindowThreadProcessId(controller, &pid);
            if (!fromHere(pid)) continue;
            HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, pid);
            PostMessageW(controller, EV_COMMAND, Quit, 0); // the normal exit gives everything back
            if (process) {
                WaitForSingleObject(process, 15000);
                CloseHandle(process);
            }
        }
        auto runAndWait = [&](const std::filesystem::path& program, const std::wstring& arguments) {
            if (GetFileAttributesW(program.c_str()) == INVALID_FILE_ATTRIBUTES) return;
            std::wstring line = L"\"" + program.wstring() + L"\" " + arguments;
            STARTUPINFOW si{sizeof(si)};
            PROCESS_INFORMATION pi{};
            if (!CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, folder.c_str(), &si, &pi)) return;
            WaitForSingleObject(pi.hProcess, 30000);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        };
        runAndWait(self, L"--recover --user-config"); // a crash or kill before: the journal in %APPDATA%\NotNow
        runAndWait(self, L"--recover --config \"" + (folder / L"notnow.ini").wstring() + L"\""); // a portable start in this folder
        if (taskbar::windows().empty() && !FindWindowW(L"Shell_TrayWnd", nullptr)) {
            ShellExecuteW(nullptr, L"open", L"explorer.exe", nullptr, nullptr, SW_SHOWNORMAL);
            for (int i = 0; i < 20 && taskbar::windows().empty(); ++i) Sleep(150);
        }
        int saved = taskbar::savedOriginal();
        if (saved >= 0) {
            if (taskbar::set(saved, true)) taskbar::forgetOriginal();
        } else {
            int now = taskbar::state();
            if (now >= 0 && taskbar::hidden(now)) taskbar::set(ABS_ALWAYSONTOP, true);
        }
        taskbar::reveal();
        recovery::healUnknown();
        std::wstring key = option(L"--autostart-key", autostart::defaultKey);
        wchar_t entry[32768]{};
        DWORD bytes = sizeof(entry) - sizeof(wchar_t);
        if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), autostart::valueName, RRF_RT_REG_SZ, nullptr, entry, &bytes) == ERROR_SUCCESS) {
            std::wstring line = entry, mine = self;
            std::transform(line.begin(), line.end(), line.begin(), ::towlower);
            std::transform(mine.begin(), mine.end(), mine.begin(), ::towlower);
            if (line.find(mine) != std::wstring::npos) autostart::apply(false, L"", key); // another copy's entry stays
        }
        std::wstring consoleKey = option(L"--console-key", L"");
        if (!consoleKey.empty()) {
            unsetDefaultTerminal(consoleKey);
        } else if (!flag(L"--autostart-key")) {
            unsetDefaultTerminal(L"Console\\%%Startup");
            RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\CLSID\\{7C1D5E24-3B6A-4F0E-9D7A-5E8B1C2A4F60}");
        }
        if (!flag(L"--autostart-key")) {
            shellrestore::undoWinlogon();
        }
        return 0;
    }
    // --autostart on|off|status [--autostart-key <HKCU subkey>]: manage the sign-in entry and exit (status: 0 = on).
    if (flag(L"--autostart")) {
        auto action = option(L"--autostart", L"status");
        std::wstring key = option(L"--autostart-key", autostart::defaultKey);
        wchar_t exe[32768];
        GetModuleFileNameW(nullptr, exe, 32768);
        if (action == L"status") return autostart::enabled(key) ? 0 : 1;
        auto line = autostart::command(exe, true, L"");
        if (action == L"on") return autostart::apply(true, line, key) ? 0 : 12;
        if (action == L"off") return autostart::apply(false, line, key) ? 0 : 12;
        return autostart::enabled(key) ? 0 : 1;
    }
    // --explorer-after <pid>: wait until that NotNow core is gone, then start Explorer when no taskbar is running.
    if (flag(L"--explorer-after")) {
        if (auto old = OpenProcess(SYNCHRONIZE, FALSE, (DWORD)_wtoi(option(L"--explorer-after", L"0").c_str()))) {
            WaitForSingleObject(old, 20000);
            CloseHandle(old);
        }
        for (int i = 0; i < 20 && !FindWindowW(L"Shell_TrayWnd", nullptr); ++i) {
            if (i == 0) ShellExecuteW(nullptr, L"open", L"explorer.exe", nullptr, nullptr, SW_SHOWNORMAL);
            Sleep(250);
        }
        return 0;
    }
    // --recover [--config <ini>]: give back whatever a dead NotNow Shell left changed (journal next to the ini), then exit.
    if (flag(L"--recover")) {
        wchar_t self[32768];
        GetModuleFileNameW(nullptr, self, 32768);
        std::wstring base = self;
        base.resize(base.find_last_of(L"\\/"));
        std::wstring config;
        if (flag(L"--config")) config = option(L"--config", L"");
        else if (flag(L"--user-config") && !paths::roamingAppData().empty()) config = paths::roamingAppData() + L"\\NotNow\\notnow.ini";
        else config = base + L"\\notnow.ini";
        auto done = recovery::healStale(journal::path(config), cuttingConfig(config.c_str(), flag(L"--shell") || flag(L"--hot-swap")));
        return done.found || done.workAreas ? 0 : 1;
    }
    if (flag(L"--watch"))
        return recovery::watch(
            wcstoul(option(L"--watch", L"0").c_str(), nullptr, 10), option(L"--ready", L""),
            flag(L"--recover-explorer"), std::clamp(_wtoi(option(L"--timeout", L"15").c_str()), 5, 120),
            (UINT)_wtoi(option(L"--modifiers", L"7").c_str()) & (MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_WIN),
            (UINT)std::clamp(_wtoi(option(L"--key", L"27").c_str()), 1, 255), flag(L"--hot-swap-watch"),
            std::clamp(_wtoi(option(L"--taskbar-state", L"-1").c_str()), -1, 255), option(L"--journal", L""));
    if (auto waitFor = (DWORD)_wtoi(option(L"--wait-for", L"0").c_str())) { // a restart: the old core must be gone first (single instance)
        if (auto old = OpenProcess(SYNCHRONIZE, FALSE, waitFor)) {
            WaitForSingleObject(old, 20000);
            CloseHandle(old);
        }
    }
    wchar_t desktopName[256]{};
    DWORD desktopBytes = 0;
    GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, desktopName, sizeof(desktopName),
                              &desktopBytes);
    auto mutexName = L"Local\\NotNow.Shell." + std::wstring(desktopName);
    auto mutex = CreateMutexW(nullptr, TRUE, mutexName.c_str());
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (mutex) CloseHandle(mutex);
        // NotNow already runs and is started again without any option (the Start menu tile, a double click): that opens the settings
        // window of the running one instead of nothing (Store review item 4). A start with other options (a restart, tests) stays silent.
        bool plain = std::all_of(arguments.begin(), arguments.end(), [](const std::wstring& argument) { return argument == L"--user-config"; });
        if (plain) {
            HWND existing = nullptr;
            for (int wait = 0; wait < 40 && !(existing = FindWindowW(L"NotNow.Controller", nullptr)); ++wait) Sleep(50); // the running copy may still be starting (R46)
            if (existing) {
                AllowSetForegroundWindow(ASFW_ANY); // the settings window of the running copy may come to the front
                PostMessageW(existing, EV_COMMAND, ShowSettings, 0);
            }
        }
        return 1;
    }
    wchar_t path[32768];
    GetModuleFileNameW(nullptr, path, 32768);
    root = path;
    root.resize(root.find_last_of(L"\\/"));
    // --user-config: settings live in %APPDATA%\NotNow (Steam installs); --config still wins.
    if (flag(L"--config")) configPath = option(L"--config", L"");
    else if (flag(L"--user-config")) configPath = paths::userConfig(root, paths::roamingAppData());
    else configPath = paths::defaultConfig(root);
    if (configPath.empty()) {
        MessageBoxW(nullptr,
                    tr::pick(L"NotNow Shell could not open its settings folder. Check that your user folder is writable, then start the app again.",
                             L"NotNow Shell не смог открыть папку с настройками. Проверьте, что в вашей пользовательской папке можно писать, и запустите приложение снова."),
                    L"NotNow Shell", MB_OK | MB_ICONERROR);
        CloseHandle(mutex); return 15;
    }
    writeBootEarly();
    crash::testFault();
    // A settings file that cannot be read (no BOM, empty) is replaced by the copy of the last good start, the broken one is kept aside.
    if (restoreIfBroken(configPath)) trace(L"The settings file was damaged: restored the copy of the last good start");
    iniunicode::ensure(configPath); // lossless storage of non-ASCII values (names, fonts)
    refreshThemeSeed();             // palette=material: the wallpaper hue is ready before any window reads its colours
    tr::setLanguage(ini(configPath.c_str(), L"ui", L"language", L"auto")); // the core's own messages follow [ui] language too
    hotSwapMode = flag(L"--hot-swap");
    shellMode = flag(L"--shell") || hotSwapMode;
    // [general] autostart=1|0 keeps the sign-in entry in line with the config (absent: leave the entry alone).
    // The sign-in entry of an installed copy follows the exe when the folder moved (only --user-config starts: a test or portable run never repoints it).
    if (!hotSwapMode && !shellMode && flag(L"--user-config") && !flag(L"--config")) autostart::refresh(path);
    // A Store copy is not pushed at start: its StartupTask is switched by the wizard and the settings switch, and a user who changed it
    // in Windows' own Settings must not be overruled at every start (R8).
    if (!hotSwapMode && !shellMode && !(storepkg::packaged() && !flag(L"--autostart-key"))) {
        int wanted = (int)GetPrivateProfileIntW(L"general", L"autostart", -1, configPath.c_str());
        if (wanted >= 0) {
            auto line = autostart::command(path, flag(L"--user-config"), flag(L"--config") ? configPath : L"");
            if (autostart::apply(wanted != 0, line, option(L"--autostart-key", autostart::defaultKey))) trace(wanted ? L"Autostart entry written" : L"Autostart entry removed");
        }
    }
    std::wstring consoleKey = option(L"--console-key", L"");
    if (!consoleKey.empty()) {
        unsetDefaultTerminal(consoleKey);
    } else if (!flag(L"--autostart-key")) {
        unsetDefaultTerminal(L"Console\\%%Startup");
    }
    // Standalone mode never kills or hides Explorer implicitly.
    if (shellMode && !hotSwapMode && FindWindowW(L"Shell_TrayWnd", nullptr)) {
        MessageBoxW(nullptr,
                    tr::pick(L"Explorer is still running. Use preview mode, or start --shell after signing in with NotNow Shell as "
                             L"your shell.",
                             L"Проводник ещё работает. Используйте режим рядом с Проводником или запустите --shell после входа "
                             L"с NotNow Shell в качестве оболочки."),
                    L"NotNow Shell", MB_ICONINFORMATION);
        CloseHandle(mutex);
        return 2;
    }
    if (hotSwapMode && (!GetPrivateProfileIntW(L"modules", L"windows", 1, configPath.c_str()) ||
                        !GetPrivateProfileIntW(L"modules", L"panel", 1, configPath.c_str()))) {
        trace(L"Hot swap requires panel and windows modules; Explorer unchanged");
        CloseHandle(mutex);
        return 11;
    }
    struct Apartment {
        HRESULT status = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        ~Apartment() { if (SUCCEEDED(status)) CoUninitialize(); }
    } apartment;
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"NotNow.Controller";
    RegisterClassW(&wc);
    controller = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"NotNow Shell Controller", WS_POPUP, 0, 0, 0, 0,
                                 nullptr, nullptr, instance, nullptr);
    if (!controller) {
        CloseHandle(mutex);
        return 3;
    }
    SetTimer(controller, 9, 60000, nullptr); // a start that stayed up for a minute: its settings become the backup copy
    SetTimer(controller, 6, 1000, nullptr);
    SetTimer(controller, 5, 3000, nullptr); // palette=material: notices a wallpaper change that sends no message (Wallpaper Engine)
    host = {controller, configPath.c_str(), shellMode, enterModule, leaveModule};
    UINT emergencyModifiers = 0, emergencyKey = 0;
    auto emergency = ini(configPath.c_str(), L"keys", L"emergency", L"Ctrl+Alt+Shift+Escape");
    // A chord without Ctrl/Alt/Win (or an F13-F24 key) would swallow an ordinary key system-wide.
    if (!parseHotkey(emergency, emergencyModifiers, emergencyKey) || !safeOptionalHotkey(emergencyModifiers, emergencyKey)) {
        // Not a reason to leave without a word (R3): the default chord takes over for this run.
        trace(L"Invalid emergency shortcut in the settings: using Ctrl+Alt+Shift+Escape");
        parseHotkey(L"Ctrl+Alt+Shift+Escape", emergencyModifiers, emergencyKey);
    }
    // Which mode is this start? Safe mode (safe_mode.hpp): the flag, Shift held during the start, or an offer after repeated crashes.
    // Only a normal start (no explicit --config) is tracked for crashes: developers and tests run with --config and never see the offer.
    struct SessionMark { // clears the "running" entry on every ordinary return; a crash never gets here, which is how it is told apart
        std::wstring path;
        ~SessionMark() {
            if (path.empty()) return;
            auto session = safemode::load(path);
            session.pid = 0;
            session.created = 0;
            safemode::store(path, session);
        }
    } sessionMark;
    {
        SetEnvironmentVariableW(L"NOTNOW_SAFE", nullptr);
        safemode::Request request;
        request.flag = flag(L"--safe");
        request.forceNormal = flag(L"--no-safe");
        request.shift = shiftAtStart || safemode::shiftHeld();
        request.overlay = !shellMode;
        bool tracked = !flag(L"--config") && !shellMode;
        request.offerAllowed = tracked;
        safemode::Session session;
        auto now = safemode::nowSeconds();
        std::wstring sessionPath = configPath + L".session";
        if (tracked) {
            session = safemode::load(sessionPath);
            if (session.pid && session.pid != GetCurrentProcessId() && !safemode::alive(session.pid, session.created)) {
                safemode::addCrash(session.history, now); // the previous run left its "running" entry: it did not end cleanly
                trace(L"The previous run ended without a clean exit");
            }
        }
        auto mode = safemode::decide(request, session.history, now);
        bool asked = mode == safemode::Mode::Ask;
        if (asked) mode = askSafeMode() ? safemode::Mode::Safe : safemode::Mode::Normal;
        if (asked || mode == safemode::Mode::Safe) session.history.crashes.clear(); // the user has answered: start counting afresh
        safeActive = mode == safemode::Mode::Safe;
        if (safeActive) {
            SetEnvironmentVariableW(L"NOTNOW_SAFE", L"1"); // the modules (DLLs in this process) read it
            SetPropW(controller, L"NotNow.SafeMode", (HANDLE)1);
            trace(L"SAFE MODE: no hooks, Explorer's taskbar and the work area untouched, no tray takeover, no tiling");
        }
        if (tracked) {
            session.pid = GetCurrentProcessId();
            session.created = safemode::createdOfSelf();
            if (safemode::store(sessionPath, session)) sessionMark.path = sessionPath;
        }
    }
    // A journal whose owner died (power cut, the watcher killed with it) is undone before this run changes anything.
    auto journalFile = journal::path(configPath);
    endSessionJournal = journalFile;
    {
        auto healed = recovery::healBounded(journalFile, cuttingConfig(configPath.c_str(), shellMode));
        if (healed.found || healed.workAreas)
            trace(L"Recovered state left by an earlier run: taskbar=" + std::to_wstring(healed.taskbar) + L" workAreas=" +
                  std::to_wstring(healed.workAreas) + L" trayAnnounced=" + std::to_wstring(healed.rebroadcast) +
                  L" leftover=" + std::to_wstring(healed.leftover));
        if (healed.timedOut) trace(L"Recovery of an earlier run is still running; this run takes its journal over");
    }
    // Explorer's taskbar state is read before anything changes it; the watcher restores it if the core dies. A taskbar an
    // earlier run left changed keeps that run's original (begin() takes the leftover entries over).
    int taskbarKept = journal::begin(journalFile, shellMode ? -1 : taskbar::trueOriginal(taskbar::state()));
    if (!shellMode && taskbar::trueOriginal(taskbarKept) != taskbarKept) { // a journal of another cut-off run kept auto-hide as "original"
        taskbarKept = taskbar::trueOriginal(taskbarKept);
        journal::update(journalFile, [&](journal::State& s) { s.taskbar = taskbarKept; });
    }
    taskbarOriginal = shellMode ? -1 : taskbarKept;
    {
        journal::State kept;
        taskbarOwed = journal::read(journalFile, kept) == journal::Load::Ok && kept.taskbarChanged;
    }
    int watcherTaskbar = !safeActive && !shellMode && GetPrivateProfileIntW(L"explorer", L"hideTaskbar", 0, configPath.c_str()) && taskbarOriginal >= 0
                             ? taskbarOriginal
                             : -1;
    if (!recovery::start(path,
                         !hotSwapMode && shellMode &&
                             GetPrivateProfileIntW(L"recovery", L"explorerOnCrash", 1, configPath.c_str()),
                         number(configPath.c_str(), L"recovery", L"hangTimeoutSeconds", 15, 5, 120), emergencyModifiers,
                         emergencyKey, hotSwapMode, watcherTaskbar, journalFile)) {
        trace(L"Recovery process failed; emergency shortcut may be in use");
        DestroyWindow(controller);
        CloseHandle(mutex);
        return 6;
    }
    EnumWindows(adoptOrphan, 0);
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_APPLICATION_DIR);
    const wchar_t* names[] = {L"windows", L"panel", L"launcher", L"tray"};
    for (auto name : names) {
        if (!moduleWanted(name)) continue;
        if (!loadModule(name)) {
            trace(L"Module failed to start: " + std::wstring(name));
            MessageBoxW(controller,
                        tr::pick(L"NotNow Shell could not start one of its parts. Reinstall the app; if it still fails, contact support.",
                                 L"NotNow Shell не смог запустить одну из своих частей. Переустановите приложение; если не поможет, напишите в поддержку."),
                        L"NotNow Shell", MB_ICONERROR);
            for (auto it = modules.rbegin(); it != modules.rend(); ++it) {
                it->stop();
                FreeLibrary(it->library);
            }
            DestroyWindow(controller);
            CloseHandle(mutex);
            return 5;
        }
    }
    syncHooks();
    applyTaskbar();
    applySnap();
    initialized = true;
    SetPropW(controller, L"NotNow.ConfigRevision", (HANDLE)++configRevision);
    if (hotSwapMode) {
        HWND explorerTray = nullptr;
        auto explorer = hotSwap::explorerShell(&explorerTray);
        bool ok = explorer && FindWindowW(L"NotNow.Panel", nullptr) && FindWindowW(L"NotNow.Windows", nullptr);
        if (ok) {
            SetEvent(recovery::hotSwapSignal);
            ok = PostMessageW(explorerTray, 0x05B4, 0, 0) != 0;
            trace(ok ? L"Posted Explorer exit message 0x05B4" : L"Explorer exit message rejected");
        }
        if (ok) {
            // Newer Windows 11 builds drop the taskbar on 0x05B4 but can keep the Explorer process alive,
            // so the shell is gone when its tray window is destroyed or the process exits.
            ULONGLONG deadline = GetTickCount64() + 3000;
            ok = false;
            while (GetTickCount64() < deadline) {
                if (!IsWindow(explorerTray) || WaitForSingleObject(explorer, 0) == WAIT_OBJECT_0) {
                    ok = true;
                    break;
                }
                Sleep(50);
            }
            // An Explorer that was not started at logon (for example restarted after an earlier hot swap)
            // ignores 0x05B4. The panel and recovery watcher are already running, so end that shell instead.
            if (!ok) {
                trace(L"Explorer taskbar did not close within 3 seconds; terminating the Explorer shell process");
                if (TerminateProcess(explorer, 0)) {
                    WaitForSingleObject(explorer, 3000);
                    ok = !IsWindow(explorerTray);
                }
            }
        }
        if (explorer) CloseHandle(explorer);
        if (ok) {
            for (auto it = modules.begin(); it != modules.end(); ++it)
                if (it->name == L"tray") {
                    it->stop();
                    auto start = (StartFn)GetProcAddress(it->library, "Start");
                    ok = start && start(&host);
                    if (!ok) {
                        trace(L"Tray module failed to restart after Explorer exit");
                        FreeLibrary(it->library);
                        modules.erase(it);
                    }
                    break;
                }
        }
        if (!ok) {
            trace(L"Hot swap failed; restoring Explorer");
            PostMessageW(controller, WM_CLOSE, 0, 0);
        } else {
            trace(L"Hot swap completed after panel, tiler and recovery startup");
            SetTimer(controller, 2, 1000, nullptr);
        }
    }
    stopWorkersEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    recovery::ready();
    if (shellMode && !hotSwapMode) signalShellReady();
    for (auto request : startupCommands) PostMessageW(controller, EV_COMMAND, request.first, request.second);
    startupCommands.clear();
    for (auto notice : startupNotices) PostMessageW(controller, EV_TILING_NOTICE, notice.first, notice.second);
    startupNotices.clear();
    PostMessageW(controller, EV_REFRESH, 0, 0);
    if (license::wanted()) checkLicense(3000); // the Store copy (or a test fake) only; the shell is up and running meanwhile
    if (!flag(L"--config") && !flag(L"--no-onboarding") && !shellMode && !safeActive && guideDue())
        SetTimer(controller, 7, 1800, nullptr);
    // Windows 10: one notice per user (owner, 6.11.2026: warn, but run). Not for test configurations.
    if (!flag(L"--config") && !safeActive && winversion::windows10() &&
        !GetPrivateProfileIntW(L"general", L"windows10Notice", 0, configPath.c_str())) {
        writeConfigValue(configPath.c_str(), L"general", L"windows10Notice", L"1");
        winversion::showNotice();
    }
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        bool handled = false;
        for (auto& m : modules)
            if (m.filter && m.filter(&msg)) {
                handled = true;
                break;
            }
        if (!handled) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (snapOff) {
        if (snap::back(snapOriginal)) journal::setSnap(journal::path(configPath), snapOriginal, false);
        snapOff = false;
    }
    startmenu::sync(false); // the Start menu belongs to Explorer again
    stopWorkers();
    stopEvents();
    DeregisterShellHookWindow(controller);
    // Stop and unload modules first (so tray's Shell_TrayWnd goes away before SHAppBarMessage talks to Explorer's taskbar).
    // Each module's stop is timed in the log (5.11.2026: one quit took long enough to hang programs with a tray icon).
    for (auto it = modules.rbegin(); it != modules.rend(); ++it) {
        auto begun = GetTickCount64();
        it->stop();
        trace(L"Stopped " + it->name + L" in " + std::to_wstring(GetTickCount64() - begun) + L" ms");
        FreeLibrary(it->library);
    }
    if (taskbarHidden) {
        if (taskbar::set(taskbarOriginal, true)) {
            taskbar::forgetOriginal(); // last call before exit
            journal::setTaskbarChanged(journal::path(configPath), false);
        }
        taskbar::reveal();
        KillTimer(controller, 3);
        taskbarHidden = false;
    }
    if (hotSwapMode && recovery::hotSwapSignal && WaitForSingleObject(recovery::hotSwapSignal, 0) == WAIT_OBJECT_0 &&
        !sessionEnding) {
        auto explorer = hotSwap::explorerShell();
        if (explorer)
            CloseHandle(explorer);
        else
            launchNow(nullptr, L"explorer.exe");
    }
    if (recovery::hotSwapSignal) CloseHandle(recovery::hotSwapSignal);
    CloseHandle(mutex);
    return 0;
}
