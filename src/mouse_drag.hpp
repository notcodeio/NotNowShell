#pragma once
// Low-level mouse hook (on its own pinned thread) for Ribbon Win+Wheel scrolling and
// Mod+Left (move) / Mod+Right (resize) anywhere inside managed windows.
// Suspended cleanly when games are in front and stopped on DLL unload.
#include <windows.h>
#include <algorithm>
#include <atomic>

namespace mousehook {
constexpr UINT MessageWheel = WM_APP + 40;      // wParam: 1 = previous, 0 = next
constexpr UINT MaskMessage = WM_APP + 41;       // hook thread: emit dummy key for Win mask
constexpr UINT MessageMove = WM_APP + 42;       // lParam: packed screen point
constexpr UINT MessageResizeStart = WM_APP + 43;// lParam: packed screen point
constexpr UINT MessageResizeMove = WM_APP + 44; // lParam: packed screen point
constexpr UINT MessageResizeEnd = WM_APP + 45;  // lParam: 0
constexpr UINT MessageHoverFocus = WM_APP + 46; // lParam: packed screen point

struct ResizeEdges {
    bool left = false, right = false, top = false, bottom = false;
};

inline ResizeEdges resizeEdgesForPoint(const RECT& outer, POINT pt) {
    ResizeEdges edges;
    LONG w = std::max(1L, outer.right - outer.left);
    LONG h = std::max(1L, outer.bottom - outer.top);
    LONG thirdX = std::max(1L, w / 3);
    LONG thirdY = std::max(1L, h / 3);
    if (pt.x < outer.left + thirdX) edges.left = true;
    else if (pt.x >= outer.right - thirdX) edges.right = true;
    if (pt.y < outer.top + thirdY) edges.top = true;
    else if (pt.y >= outer.bottom - thirdY) edges.bottom = true;
    if (!edges.left && !edges.right && !edges.top && !edges.bottom) {
        edges.right = pt.x >= (outer.left + outer.right) / 2;
        edges.left = !edges.right;
        edges.bottom = pt.y >= (outer.top + outer.bottom) / 2;
        edges.top = !edges.bottom;
    }
    return edges;
}

inline RECT applyResizeDelta(const RECT& startOuter, ResizeEdges e, int dx, int dy, int minW = 160, int minH = 120) {
    RECT r = startOuter;
    if (e.left) r.left = std::min(startOuter.right - minW, startOuter.left + dx);
    if (e.right) r.right = std::max(startOuter.left + minW, startOuter.right + dx);
    if (e.top) r.top = std::min(startOuter.bottom - minH, startOuter.top + dy);
    if (e.bottom) r.bottom = std::max(startOuter.top + minH, startOuter.bottom + dy);
    return r;
}

inline std::atomic<UINT> modifiers{0};
inline std::atomic<bool> wheelActive{false};
inline std::atomic<bool> dragActive{false};
inline std::atomic<bool> hoverActive{false};
inline std::atomic<bool> paused{false};
inline std::atomic<HMONITOR> pausedMonitor{nullptr};
inline std::atomic<bool> rightDragging{false};
inline std::atomic<HWND> pendingWindow{nullptr};
inline std::atomic<HWND> target{nullptr};
inline std::atomic<LONGLONG> lastMoveTick{0};
inline std::atomic<ULONGLONG> lastHoverPost{0};

inline LONGLONG qpcNow() {
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    return c.QuadPart;
}
inline double qpcElapsedMs(LONGLONG from, LONGLONG to) {
    static LARGE_INTEGER freq{};
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    return (to - from) * 1000.0 / freq.QuadPart;
}
inline POINT lastHoverPt{-10000, -10000};
inline HANDLE thread = nullptr;
inline DWORD threadId = 0;

inline bool isDesktopOrShell(HWND root) {
    if (!root) return true;
    DWORD pid = 0;
    GetWindowThreadProcessId(root, &pid);
    if (pid == GetCurrentProcessId()) return true;
    wchar_t cls[64]{};
    if (!GetClassNameW(root, cls, 64)) return true;
    return !wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW") || !wcscmp(cls, L"Shell_TrayWnd") ||
           !wcscmp(cls, L"Shell_SecondaryTrayWnd") || !wcscmp(cls, L"Windows.UI.Core.CoreWindow");
}

inline LRESULT CALLBACK proc(int code, WPARAM message, LPARAM data) {
    if (code != HC_ACTION) return CallNextHookEx(nullptr, code, message, data);
    auto* info = (MSLLHOOKSTRUCT*)data;
    if (rightDragging.load(std::memory_order_relaxed)) {
        if (message == WM_RBUTTONUP || message == WM_CANCELMODE) {
            rightDragging.store(false, std::memory_order_relaxed);
            PostMessageW(target.load(), MessageResizeEnd, 0, 0);
            if (message == WM_RBUTTONUP) return 1;
            return CallNextHookEx(nullptr, code, message, data);
        }
        if (message == WM_MOUSEMOVE) {
            LONGLONG now = qpcNow();
            LONGLONG prev = lastMoveTick.load(std::memory_order_relaxed);
            if (qpcElapsedMs(prev, now) >= 7.0) {
                lastMoveTick.store(now, std::memory_order_relaxed);
                PostMessageW(target.load(), MessageResizeMove, 0, MAKELPARAM(info->pt.x, info->pt.y));
            }
            return CallNextHookEx(nullptr, code, message, data);
        }
    }
    if (paused.load(std::memory_order_relaxed))
        return CallNextHookEx(nullptr, code, message, data);
    HMONITOR gm = pausedMonitor.load(std::memory_order_relaxed);
    if (gm && MonitorFromPoint(info->pt, MONITOR_DEFAULTTONULL) == gm)
        return CallNextHookEx(nullptr, code, message, data);
    auto down = [](int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; };
    UINT mods = modifiers.load(std::memory_order_relaxed);
    bool held = mods == MOD_WIN ? (down(VK_LWIN) || down(VK_RWIN)) : (down(VK_CONTROL) && down(VK_MENU));
    if (message == WM_MOUSEWHEEL && wheelActive.load(std::memory_order_relaxed) && held) {
        short delta = (short)HIWORD(info->mouseData);
        PostMessageW(target.load(), MessageWheel, delta > 0 ? 1 : 0, 0);
        if (mods == MOD_WIN) PostThreadMessageW(GetCurrentThreadId(), MaskMessage, 0, 0);
        return 1;
    }
    if (message == WM_MOUSEMOVE && hoverActive.load(std::memory_order_relaxed)) {
        ULONGLONG now = GetTickCount64();
        ULONGLONG prev = lastHoverPost.load(std::memory_order_relaxed);
        if (now - prev >= 60 && (std::abs(info->pt.x - lastHoverPt.x) >= 4 || std::abs(info->pt.y - lastHoverPt.y) >= 4)) {
            lastHoverPt = info->pt;
            lastHoverPost.store(now, std::memory_order_relaxed);
            PostMessageW(target.load(), MessageHoverFocus, 0, MAKELPARAM(info->pt.x, info->pt.y));
        }
    }
    if ((message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN) && dragActive.load(std::memory_order_relaxed) && held) {
        HWND raw = WindowFromPoint(info->pt);
        HWND root = raw ? GetAncestor(raw, GA_ROOT) : nullptr;
        if (root && !isDesktopOrShell(root)) {
            if (mods == MOD_WIN) PostThreadMessageW(GetCurrentThreadId(), MaskMessage, 0, 0);
            pendingWindow.store(root, std::memory_order_relaxed);
            if (message == WM_LBUTTONDOWN) {
                PostMessageW(target.load(), MessageMove, 0, MAKELPARAM(info->pt.x, info->pt.y));
                return 1;
            }
            rightDragging.store(true, std::memory_order_relaxed);
            lastMoveTick.store(qpcNow(), std::memory_order_relaxed);
            PostMessageW(target.load(), MessageResizeStart, 0, MAKELPARAM(info->pt.x, info->pt.y));
            return 1;
        }
    }
    return CallNextHookEx(nullptr, code, message, data);
}

inline DWORD WINAPI loop(void* ready) {
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)&proc, &self);
    MSG msg;
    PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
    auto hook = SetWindowsHookExW(WH_MOUSE_LL, proc, GetModuleHandleW(nullptr), 0);
    SetEvent((HANDLE)ready);
    if (hook) {
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (msg.message != MaskMessage) continue;
            MSG more;
            while (PeekMessageW(&more, nullptr, MaskMessage, MaskMessage, PM_REMOVE)) {
            }
            INPUT dummy[2]{};
            dummy[0].type = dummy[1].type = INPUT_KEYBOARD;
            dummy[0].ki.wVk = dummy[1].ki.wVk = 0xE8;
            dummy[1].ki.dwFlags = KEYEVENTF_KEYUP;
            SendInput(2, dummy, sizeof(INPUT));
        }
        UnhookWindowsHookEx(hook);
    }
    if (self) FreeLibraryAndExitThread(self, 0);
    return 0;
}

inline void stop() {
    rightDragging.store(false, std::memory_order_relaxed);
    if (!thread) return;
    PostThreadMessageW(threadId, WM_QUIT, 0, 0);
    WaitForSingleObject(thread, 2000);
    CloseHandle(thread);
    thread = nullptr;
    threadId = 0;
}

inline void sync(HWND sink, bool wantWheel, bool wantDrag, bool wantHover, UINT modifier) {
    target.store(sink);
    wheelActive.store(wantWheel);
    dragActive.store(wantDrag);
    hoverActive.store(wantHover);
    modifiers.store((modifier & MOD_WIN) ? MOD_WIN : (MOD_CONTROL | MOD_ALT));
    if (!wantWheel && !wantDrag && !wantHover) {
        stop();
        return;
    }
    if (thread) return;
    auto ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ready) return;
    thread = CreateThread(nullptr, 0, loop, ready, 0, &threadId);
    if (thread) WaitForSingleObject(ready, 2000);
    CloseHandle(ready);
}
} // namespace mousehook
