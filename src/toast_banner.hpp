#pragma once
// Windows' own toast banner (a CoreWindow of ShellExperienceHost) is kept off the screen while our card replaces it, so the
// application's banner (Telegram, mail, ...) no longer flashes before ours. The banner is only moved aside, never closed: when
// a toast stays with Windows (a call, an alarm, a progress bar) `release()` puts it back where it was.
// One thread with a message loop and a WinEvent hook (show / move of a window); nothing is polled.
#include <windows.h>
#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <thread>

namespace toastbanner {
constexpr LONG Away = -32000;
struct State {
    std::mutex lock;
    std::map<HWND, RECT> moved;       // banners put aside and where they stood
    std::atomic<ULONGLONG> releasedAt{0}; // a toast stayed with Windows: new banners are left alone for a few seconds
    std::atomic<bool> on{false};
    DWORD thread = 0;
    HWINEVENTHOOK hook = nullptr;
    std::thread worker;
};
inline State& state() {
    static State s;
    return s;
}
inline bool isBanner(HWND w) {
    wchar_t cls[48]{};
    if (!GetClassNameW(w, cls, 48) || wcscmp(cls, L"Windows.UI.Core.CoreWindow")) return false;
    wchar_t title[96]{};
    GetWindowTextW(w, title, 96);
    std::wstring t = title;
    for (auto& c : t) c = (wchar_t)towlower(c);
    // "New notification" / "Новое уведомление": the banner; the notification centre and the other core windows have other titles.
    if (t.find(L"notification") == std::wstring::npos && t.find(L"уведомлен") == std::wstring::npos) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return false;
    wchar_t path[MAX_PATH]{};
    DWORD size = MAX_PATH;
    bool ok = QueryFullProcessImageNameW(process, 0, path, &size) != 0;
    CloseHandle(process);
    if (!ok) return false;
    std::wstring p = path;
    for (auto& c : p) c = (wchar_t)towlower(c);
    return p.size() >= 24 && p.compare(p.size() - 24, 24, L"\\shellexperiencehost.exe") == 0;
}
inline void CALLBACK onEvent(HWINEVENTHOOK, DWORD, HWND w, LONG object, LONG, DWORD, DWORD) {
    auto& s = state();
    if (!w || object != OBJID_WINDOW || !s.on) return;
    RECT r{};
    if (!GetWindowRect(w, &r) || r.left <= Away / 2) return; // already aside (our own move raises a location event)
    ULONGLONG at = s.releasedAt;
    if (at && GetTickCount64() - at < 6000) return; // a toast stayed with Windows a moment ago
    if (!isBanner(w)) return;
    {
        std::lock_guard<std::mutex> guard(s.lock);
        s.moved[w] = r;
    }
    SetWindowPos(w, nullptr, Away, Away, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
}
inline void threadMain() {
    auto& s = state();
    MSG m;
    PeekMessageW(&m, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
    s.thread = GetCurrentThreadId();
    s.hook = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_LOCATIONCHANGE, nullptr, onEvent, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    while (s.hook && GetMessageW(&m, nullptr, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    if (s.hook) UnhookWinEvent(s.hook);
    s.hook = nullptr;
}
// The banners put aside come back to where they stood (a toast Windows keeps, or the bridge stops).
inline void restore() {
    auto& s = state();
    std::map<HWND, RECT> back;
    {
        std::lock_guard<std::mutex> guard(s.lock);
        back.swap(s.moved);
    }
    for (auto& [w, r] : back)
        if (IsWindow(w)) SetWindowPos(w, nullptr, r.left, r.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
}
inline void release() { // a toast that stays with Windows is about to show (or showing): let its banner be
    state().releasedAt = GetTickCount64();
    restore();
}
inline void start() {
    auto& s = state();
    if (s.on.exchange(true)) return;
    s.worker = std::thread(threadMain);
}
inline void stop() {
    auto& s = state();
    if (!s.on.exchange(false)) return;
    restore();
    for (int i = 0; i < 100 && !s.thread; ++i) Sleep(10);
    if (s.thread) PostThreadMessageW(s.thread, WM_QUIT, 0, 0);
    if (s.worker.joinable()) s.worker.join();
    s.thread = 0;
}
} // namespace toastbanner
