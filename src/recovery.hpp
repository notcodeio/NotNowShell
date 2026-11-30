#pragma once
#include "common.hpp"
#include "hot_swap.hpp"
#include "taskbar.hpp"
#include "recovery_restore.hpp"
#include "window_effects.hpp"
#include "window_cloak.hpp"

namespace recovery {
inline HANDLE runningSignal = nullptr;
inline HANDLE hotSwapSignal = nullptr;
inline void ready() {
    if (runningSignal) {
        SetEvent(runningSignal);
        CloseHandle(runningSignal);
        runningSignal = nullptr;
    }
}
inline BOOL CALLBACK restore(HWND w, LPARAM pid) {
    DWORD ownerPid = (DWORD)(UINT_PTR)pid;
    bool managedMatch = (UINT_PTR)GetPropW(w, L"NotNow.Managed") == (UINT_PTR)pid;
    bool hasMotionCloak = cloak::ownsProp(w, cloak::MotionMark, ownerPid, managedMatch);
    bool hasWorkspaceCloak = cloak::ownsProp(w, cloak::WorkspaceMark, ownerPid, managedMatch);
    bool hasParkedCloak = cloak::ownsProp(w, cloak::ParkedMark, ownerPid, managedMatch);
    bool hasClip = cloak::ownsProp(w, cloak::ClipMark, ownerPid, managedMatch);
    bool hasBorder = cloak::ownsProp(w, cloak::BorderMark, ownerPid, managedMatch);
    if (!managedMatch && !hasMotionCloak && !hasWorkspaceCloak && !hasParkedCloak && !hasClip && !hasBorder) return TRUE;
    if (hasClip) cloak::clearClip(w);
    if (hasMotionCloak || hasWorkspaceCloak || hasParkedCloak) cloak::uncloakWindow(w);
    if (hasBorder) cloak::clearBorderColor(w);
    if (managedMatch) {
        bool hiddenByUs = GetPropW(w, L"NotNow.Hidden") != nullptr;
        if (hiddenByUs) {
            ShowWindowAsync(w, SW_SHOWNA);
            cloak::refreshNoRedirection(w);
        }
        WINDOWPLACEMENT p{sizeof(p)};
        if (GetWindowPlacement(w, &p)) {
            int v[5];
            for (int i = 0; i < 5; ++i) v[i] = (int)(INT_PTR)GetPropW(w, recoveryKeys[i]) - 1;
            if (v[2] > 0 && v[3] > 0) {
                p.rcNormalPosition = {v[0], v[1], v[0] + v[2], v[1] + v[3]};
                p.showCmd = v[4];
                // A window its application hid itself (closed to the tray) keeps its place but stays hidden (windows.cpp Stop).
                if (!IsWindowVisible(w) && !hiddenByUs) p.showCmd = SW_HIDE;
                restorePlacement(w, p);
            }
        }
        // A window pinned on top stays on top after a crash: take it off again (asynchronously, the window may be hung).
        if (GetPropW(w, L"NotNow.PinTop"))
            SetWindowPos(w, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
        forget(w);
    }
    return TRUE;
}
struct Find {
    DWORD pid;
    HWND window;
};
inline BOOL CALLBACK find(HWND w, LPARAM value) {
    auto p = (Find*)value;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    wchar_t cls[64];
    GetClassNameW(w, cls, 64);
    if (pid == p->pid && !wcscmp(cls, L"NotNow.Controller")) {
        p->window = w;
        return FALSE;
    }
    return TRUE;
}
inline HWND controller(DWORD pid) {
    Find f{pid, nullptr};
    EnumWindows(find, (LPARAM)&f);
    return f.window;
}
// Restores windows/cloaks/clips/borders/effects left by dead NotNow processes (when --watch could not run, e.g. process tree kill).
inline int restoreOrphans() {
    struct OrphanScan {
        DWORD self = GetCurrentProcessId();
        int undone = 0;
    } scan;
    EnumWindows(
        [](HWND w, LPARAM value) -> BOOL {
            auto* scan = (OrphanScan*)value;
            DWORD owner = 0;
            for (auto prop : {L"NotNow.Managed", cloak::MotionMark, cloak::WorkspaceMark, cloak::ParkedMark,
                              cloak::ClipMark, cloak::BorderMark}) {
                auto val = (DWORD)(UINT_PTR)GetPropW(w, prop);
                if (val > 1) {
                    owner = val;
                    break;
                }
            }
            if (!owner || owner == scan->self || effects::ownerAlive(owner) || controller(owner)) return TRUE;
            restore(w, (LPARAM)owner);
            ++scan->undone;
            return TRUE;
        },
        (LPARAM)&scan);
    cloak::sharedSession().release();
    effects::sweep(0);
    return scan.undone;
}
inline ULONGLONG awakeMilliseconds() {
    ULONGLONG ticks = 0;
    return QueryUnbiasedInterruptTime(&ticks) ? ticks / 10000 : GetTickCount64();
}
inline int watch(DWORD pid, const std::wstring& readyName, bool explorer, int timeoutSeconds,
                 UINT modifiers = MOD_CONTROL | MOD_ALT | MOD_SHIFT, UINT key = VK_ESCAPE, bool hotSwapMode = false, int taskbarState = -1,
                 const std::wstring& journalFile = L"") {
    auto parent = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE, FALSE, pid);
    if (!parent) return 7;
    // The watcher may only supervise (and, on a hang, terminate) a process running this very executable.
    {
        wchar_t other[32768]{}, own[32768]{};
        DWORD otherLength = 32768;
        if (!QueryFullProcessImageNameW(parent, 0, other, &otherLength) || !GetModuleFileNameW(nullptr, own, 32768) ||
            _wcsicmp(other, own)) {
            CloseHandle(parent);
            return 7;
        }
    }
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = DefWindowProcW;
    wc.lpszClassName = L"NotNow.Recovery";
    RegisterClassW(&wc);
    auto window = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"NotNow Shell Recovery", WS_POPUP, 0, 0, 0, 0,
                                  nullptr, nullptr, wc.hInstance, nullptr);
    bool bound = false;
    for (int attempt = 0; window && attempt < 30 && !bound; ++attempt) {
        bound = RegisterHotKey(window, 1, modifiers | MOD_NOREPEAT, key) != 0;
        if (!bound) Sleep(50);
    }
    if (!bound) {
        if (window) DestroyWindow(window);
        CloseHandle(parent);
        return 8;
    }
    auto running = OpenEventW(SYNCHRONIZE, FALSE, (readyName + L".Running").c_str());
    auto swappedSignal =
        hotSwapMode ? OpenEventW(SYNCHRONIZE, FALSE, (L"Local\\NotNow.HotSwap.Armed." + std::to_wstring(pid)).c_str())
                    : nullptr;
    auto ready = OpenEventW(EVENT_MODIFY_STATE, FALSE, readyName.c_str());
    if (ready) {
        SetEvent(ready);
        CloseHandle(ready);
    }
    bool emergency = false, killed = false;
    ULONGLONG emergencyAt = 0, lastResponsive = awakeMilliseconds();
    while (true) {
        auto result = MsgWaitForMultipleObjects(1, &parent, FALSE, 2000, QS_ALLINPUT);
        if (result == WAIT_OBJECT_0) break;
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_HOTKEY) {
                emergency = true;
                emergencyAt = awakeMilliseconds();
                if (auto core = controller(pid)) PostMessageW(core, WM_CLOSE, 0, 0);
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        auto now = awakeMilliseconds();
        auto core = controller(pid);
        DWORD_PTR reply = 0;
        if (core && SendMessageTimeoutW(core, WM_NULL, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 250, &reply))
            lastResponsive = now;
        auto allowed = running && WaitForSingleObject(running, 0) == WAIT_OBJECT_0 ? timeoutSeconds : 60;
        if ((emergency && now - emergencyAt >= 2000) || now - lastResponsive >= (ULONGLONG)allowed * 1000) {
            if (TerminateProcess(parent, 86)) {
                killed = true;
                WaitForSingleObject(parent, 3000);
                break;
            }
        }
    }
    DWORD code = 0;
    GetExitCodeProcess(parent, &code);
    CloseHandle(parent);
    if (running) CloseHandle(running);
    EnumWindows(restore, (LPARAM)pid);
    cloak::sharedSession().release();
    effects::sweep(pid); // corners and see-through looks the core set (window_effects.hpp)
    // The journal lists everything the core changed (taskbar, work areas, tray takeover); the plain --taskbar-state is
    // the fallback for a core started without one.
    if (!journalFile.empty() ? !restoreJournal(journalFile, pid, true).found && taskbarState >= 0 : taskbarState >= 0) {
        taskbar::set(taskbarState, true);
        taskbar::reveal();
    }
    UnregisterHotKey(window, 1);
    DestroyWindow(window);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    bool swapped = swappedSignal && WaitForSingleObject(swappedSignal, 0) == WAIT_OBJECT_0;
    if (swappedSignal) CloseHandle(swappedSignal);
    if (hotSwapMode && swapped && (emergency || killed || code != 0)) {
        auto existing = hotSwap::explorerShell();
        if (existing)
            CloseHandle(existing);
        else
            launchNow(nullptr, L"explorer.exe");
    } else if (explorer && (emergency || killed || code != 0))
        launchNow(nullptr, L"explorer.exe");
    return 0;
}
inline bool start(const wchar_t* executable, bool explorer, int timeoutSeconds,
                  UINT modifiers = MOD_CONTROL | MOD_ALT | MOD_SHIFT, UINT key = VK_ESCAPE, bool hotSwapMode = false, int taskbarState = -1,
                  const std::wstring& journalFile = L"") {
    auto readyName = L"Local\\NotNow.Recovery.Ready." + std::to_wstring(GetCurrentProcessId());
    auto ready = CreateEventW(nullptr, TRUE, FALSE, readyName.c_str());
    if (!ready) return false;
    runningSignal = CreateEventW(nullptr, TRUE, FALSE, (readyName + L".Running").c_str());
    if (!runningSignal) {
        CloseHandle(ready);
        return false;
    }
    if (hotSwapMode) {
        hotSwapSignal = CreateEventW(
            nullptr, TRUE, FALSE, (L"Local\\NotNow.HotSwap.Armed." + std::to_wstring(GetCurrentProcessId())).c_str());
        if (!hotSwapSignal) {
            CloseHandle(ready);
            CloseHandle(runningSignal);
            runningSignal = nullptr;
            return false;
        }
    }
    auto args = L"\"" + std::wstring(executable) + L"\" --watch " + std::to_wstring(GetCurrentProcessId()) +
                L" --ready " + readyName + L" --timeout " + std::to_wstring(timeoutSeconds) + L" --modifiers " +
                std::to_wstring(modifiers) + L" --key " + std::to_wstring(key) +
                (explorer ? L" --recover-explorer" : L"") + (hotSwapMode ? L" --hot-swap-watch" : L"") +
                (taskbarState >= 0 ? L" --taskbar-state " + std::to_wstring(taskbarState) : L"") +
                (journalFile.empty() ? L"" : L" --journal \"" + journalFile + L"\"");
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(executable, args.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si,
                        &pi)) {
        CloseHandle(ready);
        CloseHandle(runningSignal);
        runningSignal = nullptr;
        if (hotSwapSignal) CloseHandle(hotSwapSignal);
        hotSwapSignal = nullptr;
        return false;
    }
    HANDLE handles[] = {ready, pi.hProcess};
    bool ok = WaitForMultipleObjects(2, handles, FALSE, 5000) == WAIT_OBJECT_0;
    if (!ok) {
        TerminateProcess(pi.hProcess, 8);
        WaitForSingleObject(pi.hProcess, 3000);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(ready);
    if (!ok) {
        CloseHandle(runningSignal);
        runningSignal = nullptr;
        if (hotSwapSignal) CloseHandle(hotSwapSignal);
        hotSwapSignal = nullptr;
    }
    return ok;
}
} // namespace recovery
