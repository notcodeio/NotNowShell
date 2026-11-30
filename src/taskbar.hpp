#pragma once
// Explorer's own taskbar, for the mode where NotNow Shell runs next to Explorer: the taskbar is switched to
// auto-hide (the Windows "Automatically hide the taskbar" setting, ABM_SETSTATE) while NotNow Shell's panel is up, and
// the original state is restored on exit and by the recovery watcher after a crash.
#include "common.hpp"
#include "hot_swap.hpp"
#include <algorithm>
#include <vector>
#include <atomic>
namespace taskbar {
// SHAppBarMessage is a plain blocking SendMessage to Explorer's taskbar thread: when that thread stalls, the caller
// (here the shared UI thread, whose heartbeat the watchdog checks) stalls with it. Every call therefore runs on a short-lived
// worker thread and the caller waits at most `waitMs`. While an earlier call is still stuck, new ones are skipped
// instead of piling up behind it. Returns true when the call finished in time; `data` (QUERYPOS/SETPOS write the
// rectangle back) and `result` are only updated then.
struct AppBarCall {
    APPBARDATA data;
    DWORD message;
    UINT_PTR result = 0;
    HANDLE done;
    HMODULE self;
    std::atomic<int> references{2};
    void release() {
        if (--references == 0) {
            CloseHandle(done);
            delete this;
        }
    }
};
inline std::atomic<int>& appBarBusy() {
    static std::atomic<int> busy{0};
    return busy;
}
inline DWORD WINAPI appBarWorker(void* value) {
    auto call = (AppBarCall*)value;
    call->result = SHAppBarMessage(call->message, &call->data);
    appBarBusy() = 0;
    SetEvent(call->done);
    HMODULE self = call->self;
    call->release();
    if (self) FreeLibraryAndExitThread(self, 0);
    return 0;
}
inline bool appBarMessage(DWORD message, APPBARDATA* data, UINT_PTR* result = nullptr, DWORD waitMs = 250) {
    // Shell32 sends to the first Shell_TrayWnd. When that is our own tray (takeover) on this thread, the call is a direct
    // one: a worker would wait for this very thread, which is blocked waiting for the worker.
    auto first = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (first && GetWindowThreadProcessId(first, nullptr) == GetCurrentThreadId()) {
        auto value = SHAppBarMessage(message, data);
        if (result) *result = value;
        return true;
    }
    int expected = 0;
    if (!appBarBusy().compare_exchange_strong(expected, 1)) return false;
    auto call = new AppBarCall;
    call->data = *data;
    call->message = message;
    call->done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    call->self = nullptr; // keeps this module's code mapped if it is unloaded while the call is stuck
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)&appBarWorker, &call->self);
    auto thread = CreateThread(nullptr, 0, appBarWorker, call, 0, nullptr);
    if (!thread) {
        if (call->self) FreeLibrary(call->self);
        CloseHandle(call->done);
        delete call;
        appBarBusy() = 0;
        return false;
    }
    CloseHandle(thread);
    bool finished = waitMs && WaitForSingleObject(call->done, waitMs) == WAIT_OBJECT_0;
    if (finished) {
        *data = call->data;
        if (result) *result = call->result;
    }
    call->release();
    return finished;
}
// Waits (bounded) for a stuck call to leave before the next one: used where a dropped message would matter (exit).
inline void appBarSettle(DWORD waitMs) {
    for (DWORD waited = 0; appBarBusy() && waited < waitMs; waited += 10) Sleep(10);
}
inline HWND explorerWindow() {
    HWND window = nullptr;
    if (auto process = hotSwap::explorerShell(&window)) CloseHandle(process);
    return window;
}
// ABS_AUTOHIDE / ABS_ALWAYSONTOP flags of Explorer's taskbar, or -1 when Explorer has none.
// Tests never touch the taskbar of the machine they run on: NOTNOW_FAKE_TASKBAR=<ini file> keeps the flags in
// [taskbar] flags= of that file instead (absent key: no Explorer taskbar).
inline std::wstring fakeStore() {
    wchar_t value[1024]{};
    auto length = GetEnvironmentVariableW(L"NOTNOW_FAKE_TASKBAR", value, 1024);
    return length && length < 1024 ? std::wstring(value) : std::wstring();
}
inline int state() {
    auto fake = fakeStore();
    if (!fake.empty()) return (int)GetPrivateProfileIntW(L"taskbar", L"flags", -1, fake.c_str());
    auto window = explorerWindow();
    if (!window) return -1;
    APPBARDATA data{sizeof(data)};
    data.hWnd = window;
    UINT_PTR flags = 0;
    return appBarMessage(ABM_GETSTATE, &data, &flags, 1000) ? (int)flags : -1; // -1: Explorer does not answer, leave its taskbar alone
}
// `wait` is for the last call before the process ends: it lets a stuck earlier call finish and waits for this one (both bounded).
inline bool set(int flags, bool wait = false) {
    auto fake = fakeStore();
    if (!fake.empty()) {
        if (flags < 0) return false;
        WritePrivateProfileStringW(L"taskbar", L"flags", std::to_wstring(flags).c_str(), fake.c_str());
        return true;
    }
    auto window = explorerWindow();
    if (!window || flags < 0) return false;
    APPBARDATA data{sizeof(data)};
    data.hWnd = window;
    data.lParam = flags;
    if (wait) appBarSettle(1000);
    bool sent = appBarMessage(ABM_SETSTATE, &data, nullptr, wait ? 1000 : 0);
    return wait ? sent : true;
}
inline bool ensureState(int flags) {
    if (flags < 0) return false;
    const int mask = ABS_AUTOHIDE | ABS_ALWAYSONTOP;
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (!set(flags, true)) return false;
        int now = state();
        if (now >= 0 && (now & mask) == (flags & mask)) return true;
        if (attempt + 1 < 3) Sleep(150);
    }
    return false;
}
// Explorer's taskbar windows (the primary and one per extra monitor); NotNow Shell's own tray window has the same
// class in takeover/shell mode but belongs to another process and is skipped.
inline std::vector<HWND> windows() {
    std::vector<HWND> list;
    // FindWindowEx filters by class inside the window manager; EnumWindows + GetClassName asked every top-level window each second.
    // Whether a window belongs to Explorer (open its process, read the image path) is remembered per window and process id: the
    // conceal timer asks every second (7.11.2026).
    thread_local std::vector<std::pair<HWND, DWORD>> known;
    std::vector<std::pair<HWND, DWORD>> seen;
    for (auto cls : {L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd"})
        for (HWND window = nullptr; (window = FindWindowExW(nullptr, window, cls, nullptr)) != nullptr;) {
            DWORD pid = 0;
            GetWindowThreadProcessId(window, &pid);
            bool explorer = std::find(known.begin(), known.end(), std::make_pair(window, pid)) != known.end();
            if (!explorer)
                if (auto process = hotSwap::explorerForWindow(window)) {
                    CloseHandle(process);
                    explorer = true;
                }
            if (explorer) {
                list.push_back(window);
                seen.push_back({window, pid});
            }
        }
    known = std::move(seen);
    return list;
}
// Removes the taskbar from the screen: hidden and sunk below everything, so a window of NotNow Shell with the same
// class is the one applications find. Explorer shows it again now and then; callers repeat this on a timer.
// Explorer owns these windows: every call here is asynchronous and skipped while Explorer does not answer, because a
// synchronous ShowWindow/SetWindowPos would block the shared UI thread (and the keyboard hook) until Explorer pumps again.
inline bool atBottom(HWND window) {
    return GetWindow(window, GW_HWNDNEXT) == nullptr;
}
inline void conceal() {
    for (auto window : windows()) {
        if (IsHungAppWindow(window)) continue;
        if (IsWindowVisible(window)) ShowWindowAsync(window, SW_HIDE);
        if (!atBottom(window))
            SetWindowPos(window, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
    }
}
inline void reveal() {
    if (!fakeStore().empty()) return; // a test with a fake taskbar must not raise the real one
    for (auto window : windows()) {
        if (IsHungAppWindow(window)) continue;
        SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_ASYNCWINDOWPOS);
        ShowWindowAsync(window, SW_SHOWNA);
    }
}
inline bool hidden(int flags) {
    return flags >= 0 && (flags & ABS_AUTOHIDE) != 0;
}
// The flags the user had before NotNow Shell first hid the taskbar, kept per user and not in the per-config journal: a run
// cut off by a reboot leaves auto-hide set (Explorer is gone when the session ends), and a later run with another config,
// or plain Explorer, took that for the user's own choice (01.11.2026). Tests keep it in the fake store.
inline std::wstring originalStore() {
    auto fake = fakeStore();
    if (!fake.empty()) return fake;
    wchar_t local[MAX_PATH]{};
    DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    if (!length || length >= MAX_PATH) return L"";
    CreateDirectoryW((std::wstring(local) + L"\\NotNow").c_str(), nullptr);
    return std::wstring(local) + L"\\NotNow\\taskbar-original.ini";
}
inline int savedOriginal() {
    auto store = originalStore();
    return store.empty() ? -1 : (int)GetPrivateProfileIntW(L"taskbar", L"original", -1, store.c_str());
}
inline void rememberOriginal(int flags) {
    auto store = originalStore();
    if (flags >= 0 && !store.empty() && savedOriginal() < 0) // the first original wins until the taskbar is given back
        WritePrivateProfileStringW(L"taskbar", L"original", std::to_wstring(flags).c_str(), store.c_str());
}
inline void forgetOriginal() {
    auto store = originalStore();
    if (!store.empty()) WritePrivateProfileStringW(L"taskbar", L"original", nullptr, store.c_str());
}
// Auto-hide that only a cut-off run explains: it is on now, and the saved original says the user had it off.
inline int trueOriginal(int now) {
    int saved = savedOriginal();
    return hidden(now) && saved >= 0 && !hidden(saved) ? saved : now;
}
} // namespace taskbar
