#pragma once
// UI-thread task state. Overlay icons are supplied by the application (ITaskbarList3); attention comes from
// SHELLHOOK/FlashWindowEx. Neither signal is an invented unread-message count. Handles are copied and bounded.
#include <windows.h>
#include <algorithm>
#include <map>
#include <cstdint>

namespace tasknotify {
constexpr UINT OverlayMessage = WM_USER + 79; // Explorer-compatible TaskbandHWND protocol
constexpr UINT ProgressValueMessage = WM_USER + 64, ProgressStateMessage = WM_USER + 65; // ITaskbarList3::SetProgressValue / SetProgressState
enum Progress { NoProgress = 0, Indeterminate = 1, Normal = 2, Error = 4, Paused = 8 };
inline UINT shellMessage() { static UINT id = RegisterWindowMessageW(L"SHELLHOOK"); return id; }
// Explorer tells a window "your taskbar button exists" (TaskbarButtonCreated); applications answer by setting their overlay
// and progress again. Without it an application started before us keeps its unread badge to itself until the next change.
inline bool ownTray() {
    DWORD pid = 0;
    HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr);
    return tray && GetWindowThreadProcessId(tray, &pid) && pid == GetCurrentProcessId();
}
inline void announceButton(HWND w) { // posted: a hung window cannot stall the shell
    static UINT id = RegisterWindowMessageW(L"TaskbarButtonCreated");
    if (w && IsWindow(w)) PostMessageW(w, id, 0, 0);
}
inline void announceAllButtons() {
    EnumWindows([](HWND w, LPARAM) -> BOOL {
        if (IsWindowVisible(w) && !GetWindow(w, GW_OWNER) && !(GetWindowLongW(w, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) announceButton(w);
        return TRUE;
    }, 0);
}
struct Entry {
    DWORD pid = 0, tid = 0;
    HICON overlay = nullptr;
    bool attention = false;
    int progress = NoProgress; // the application's own progress on its button (copy of TBPFLAG)
    float value = 0.f;         // 0..1, meaningful for Normal, Error and Paused
    uint64_t revision = 0;
};
class Store {
    std::map<HWND, Entry> entries;
    uint64_t sequence = 0;
    Entry* touch(HWND w) {
        DWORD pid = 0;
        auto tid = GetWindowThreadProcessId(w, &pid);
        if (!tid || !pid) return nullptr;
        auto found = entries.find(w);
        if (found != entries.end() && (found->second.pid != pid || found->second.tid != tid)) erase(w);
        if (entries.find(w) == entries.end() && entries.size() >= 4096) {
            prune();
            if (entries.size() >= 4096) return nullptr;
        }
        auto& entry = entries[w]; entry.pid = pid; entry.tid = tid;
        return &entry;
    }
  public:
    Store() = default;
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
    ~Store() { clear(); }
    const Entry* get(HWND w) const {
        auto it = entries.find(w);
        DWORD pid = 0; auto tid = GetWindowThreadProcessId(w, &pid);
        return it != entries.end() && it->second.pid == pid && it->second.tid == tid ? &it->second : nullptr;
    }
    bool setOverlay(HWND w, HICON borrowed) {
        auto entry = touch(w);
        if (!entry) return false;
        HICON copy = borrowed ? CopyIcon(borrowed) : nullptr;
        if (borrowed && !copy) return false;
        if (entry->overlay) DestroyIcon(entry->overlay);
        entry->overlay = copy; entry->revision = ++sequence;
        return true;
    }
    // wParam of ProgressStateMessage is the window, lParam the TBPFLAG; ProgressValueMessage carries value * 65535.
    void setProgressState(HWND w, int state) {
        if (state == NoProgress && entries.find(w) == entries.end()) return;
        if (auto entry = touch(w)) { entry->progress = state; if (!state) entry->value = 0.f; entry->revision = ++sequence; }
    }
    void setProgressValue(HWND w, UINT_PTR scaled) {
        if (auto entry = touch(w)) { entry->value = std::min(1.f, (float)scaled / 65535.f); if (entry->progress == NoProgress) entry->progress = Normal; }
    }
    bool anyIndeterminate() const {
        for (auto& pair : entries) if (pair.second.progress == Indeterminate) return true;
        return false;
    }
    void attention(HWND w, bool on) {
        if (!on && entries.find(w) == entries.end()) return;
        if (auto entry = touch(w)) entry->attention = on;
    }
    void erase(HWND w) {
        auto it = entries.find(w);
        if (it == entries.end()) return;
        if (it->second.overlay) DestroyIcon(it->second.overlay);
        entries.erase(it);
    }
    void prune() {
        for (auto it = entries.begin(); it != entries.end();) {
            DWORD pid = 0; auto tid = GetWindowThreadProcessId(it->first, &pid);
            if (!tid || pid != it->second.pid || tid != it->second.tid) {
                if (it->second.overlay) DestroyIcon(it->second.overlay);
                it = entries.erase(it);
            } else ++it;
        }
    }
    void shell(WPARAM event, HWND w, HWND foreground) {
        if (event == HSHELL_WINDOWDESTROYED) erase(w);
        else if (event == HSHELL_FLASH && w != foreground) attention(w, true);
        else if (event == HSHELL_WINDOWACTIVATED || event == HSHELL_RUDEAPPACTIVATED) attention(w, false);
    }
    void clear() { for (auto& pair : entries) if (pair.second.overlay) DestroyIcon(pair.second.overlay); entries.clear(); }
};
} // namespace tasknotify
