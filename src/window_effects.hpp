#pragma once
// Window effects on application windows (7.11.2026, market plan stage 2): the corner style of every managed window
// (DWM, Windows 11; Windows 10 ignores it) and see-through windows that are not in front (layered alpha).
// `[windows] corners=system|round|small|square`, `[windows] inactiveOpacity=100` (50-100, 100 = off).
//
// Unlike the active frame (ui_tiling_frame.hpp, our own overlay), these change the application's own window, so every
// change is marked on the window and undone: on Stop, by the watcher after a crash (recovery.hpp), and by the next start
// for a dead owner. Marks: `NotNow.Effects` (bits below) and `NotNow.EffectsOwner` (process id of the core that set them).
// Never see-through: games, windows the application made layered itself, windows drawn through DirectComposition
// (WS_EX_NOREDIRECTIONBITMAP: a layered flag turns them black, docs/ARCHITECTURE.md "Black or see-through windows"),
// fullscreen windows. Style changes send messages to the application, so they run on a worker thread, never on the UI
// thread (CLAUDE.md), and a hung window is skipped.
#include "common.hpp"
#include "frame_style.hpp"
#include <condition_variable>
#include <deque>
#include <mutex>
#include <unordered_map>

namespace effects {
enum class Corners { System, Round, Small, Square };
constexpr UINT_PTR MarkCorner = 1, MarkLayer = 2, MarkBorder = 4;
constexpr const wchar_t* MarkProp = L"NotNow.Effects";
constexpr const wchar_t* OwnerProp = L"NotNow.EffectsOwner";
constexpr int MinimumOpacity = 50;

struct Settings {
    Corners corners = Corners::System;
    int inactiveOpacity = 100;
    bool activeBorder = false;
    bool nativeBorder = true;
    COLORREF borderColor = 0;
    bool any() const { return corners != Corners::System || inactiveOpacity < 100 || activeBorder; }
};
inline Corners parseCorners(const std::wstring& value) {
    if (value == L"round") return Corners::Round;
    if (value == L"small") return Corners::Small;
    if (value == L"square") return Corners::Square;
    return Corners::System;
}
inline Settings read(const wchar_t* config) {
    Settings settings;
    settings.corners = parseCorners(ini(config, L"windows", L"corners", L"system"));
    settings.inactiveOpacity = number(config, L"windows", L"inactiveOpacity", 100, MinimumOpacity, 100);
    settings.activeBorder = GetPrivateProfileIntW(L"windows", L"activeBorder", 1, config) != 0;
    settings.nativeBorder = ini(config, L"windows", L"borderStyle", L"auto") != L"frame";
    COLORREF accent = color(config, L"accent", L"8CAAEE");
    framestyle::parse(ini(config, L"windows", L"borderColor", L""), accent);
    settings.borderColor = accent;
    return settings;
}
// DWMWA_WINDOW_CORNER_PREFERENCE values: 0 default, 1 do not round, 2 round, 3 round small.
inline int cornerValue(Corners corners) {
    switch (corners) {
    case Corners::Square: return 1;
    case Corners::Round: return 2;
    case Corners::Small: return 3;
    default: return 0;
    }
}

// What is known about one window when its look is decided.
struct Facts {
    bool active = false;        // in front (or its dialog is)
    bool layeredByApp = false;  // WS_EX_LAYERED that we did not add
    bool noRedirection = false; // WS_EX_NOREDIRECTIONBITMAP
    bool game = false;
    bool fullscreen = false;
    bool borderAllowed = true;
};
struct Look {
    int corner = 0;   // DWM corner preference; 0 = leave it to Windows
    bool layer = false; // keep our layered flag on the window
    BYTE alpha = 255;
    bool border = false;
    COLORREF borderColor = 0;
    bool operator==(const Look& other) const {
        return corner == other.corner && layer == other.layer && alpha == other.alpha &&
               border == other.border && (!border || borderColor == other.borderColor);
    }
    bool operator!=(const Look& other) const { return !(*this == other); }
};
// Pure: the look a window should have. A window that can be see-through keeps the layered flag while it is in front
// (alpha 255), so focus changes only change the alpha and never restyle the window.
inline Look want(const Settings& settings, const Facts& facts) {
    Look look;
    // A game or a window that fills the whole monitor keeps the corners Windows gives it: Windows 11 draws a thin border round a
    // rounded window, and on a fullscreen game that shows as a strip of the desktop along every edge.
    look.corner = facts.game || facts.fullscreen ? 0 : cornerValue(settings.corners);
    if (settings.inactiveOpacity < 100 && !facts.layeredByApp && !facts.noRedirection && !facts.game && !facts.fullscreen) {
        look.layer = true;
        look.alpha = facts.active ? 255 : (BYTE)(std::clamp(settings.inactiveOpacity, MinimumOpacity, 100) * 255 / 100);
    }
    if (settings.activeBorder && settings.nativeBorder && facts.active && facts.borderAllowed && !facts.game && !facts.fullscreen) {
        look.border = true;
        look.borderColor = settings.borderColor;
    }
    return look;
}

// Applies one look to a window and keeps the marks. Runs on the worker (or in the watcher, which owns no UI).
inline void apply(HWND window, const Look& look, DWORD owner) {
    if (!IsWindow(window) || IsHungAppWindow(window)) return;
    wchar_t cls[32]{};
    if ((GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_DLGMODALFRAME) || (GetClassNameW(window, cls, 32) && !wcscmp(cls, L"#32770"))) return;
    auto marks = (UINT_PTR)GetPropW(window, MarkProp);
    if (look.corner) {
        int value = look.corner;
        if (SUCCEEDED(DwmSetWindowAttribute(window, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &value, sizeof(value))))
            marks |= MarkCorner;
    } else if (marks & MarkCorner) {
        int value = 0;
        DwmSetWindowAttribute(window, 33, &value, sizeof(value));
        marks &= ~MarkCorner;
    }
    if (look.border) {
        COLORREF c = look.borderColor;
        if (SUCCEEDED(DwmSetWindowAttribute(window, 34 /* DWMWA_BORDER_COLOR */, &c, sizeof(c)))) {
            marks |= MarkBorder;
            SetPropW(window, L"NotNow.BorderStyled", (HANDLE)(UINT_PTR)owner);
        }
    } else if ((marks & MarkBorder) || GetPropW(window, L"NotNow.BorderStyled")) {
        DWORD def = 0xFFFFFFFFu; // DWMWA_COLOR_DEFAULT
        DwmSetWindowAttribute(window, 34 /* DWMWA_BORDER_COLOR */, &def, sizeof(def));
        RemovePropW(window, L"NotNow.BorderStyled");
        marks &= ~MarkBorder;
    }
    auto style = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if (look.layer) {
        if (!(marks & MarkLayer)) {
            if (!(style & WS_EX_LAYERED) && !(style & WS_EX_NOREDIRECTIONBITMAP)) {
                SetLastError(0);
                if (SetWindowLongPtrW(window, GWL_EXSTYLE, style | WS_EX_LAYERED) || !GetLastError()) {
                    if (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_LAYERED) marks |= MarkLayer; // an elevated window refuses
                }
            }
        }
        if (marks & MarkLayer) SetLayeredWindowAttributes(window, 0, look.alpha, LWA_ALPHA);
    } else if (marks & MarkLayer) {
        SetLayeredWindowAttributes(window, 0, 255, LWA_ALPHA);
        if (style & WS_EX_LAYERED) SetWindowLongPtrW(window, GWL_EXSTYLE, style & ~WS_EX_LAYERED);
        RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME | RDW_ALLCHILDREN | RDW_ERASE);
        marks &= ~MarkLayer;
    }
    if (marks) {
        SetPropW(window, MarkProp, (HANDLE)marks);
        SetPropW(window, OwnerProp, (HANDLE)(UINT_PTR)owner);
    } else {
        RemovePropW(window, MarkProp);
        RemovePropW(window, OwnerProp);
    }
}
inline void undo(HWND window) { apply(window, Look{}, 0); }
inline bool marked(HWND window) { return GetPropW(window, MarkProp) != nullptr; }

// The watcher after its core ended (owner = that core) or a new core for owners no longer running (owner = 0).
struct Sweep {
    DWORD owner;
    DWORD self;
    int undone = 0;
};
inline bool ownerAlive(DWORD pid) {
    if (!pid) return false;
    auto process = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!process) return false;
    bool alive = WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    CloseHandle(process);
    return alive;
}
inline BOOL CALLBACK sweepOne(HWND window, LPARAM value) {
    auto sweep = (Sweep*)value;
    if (!marked(window)) return TRUE;
    auto owner = (DWORD)(UINT_PTR)GetPropW(window, OwnerProp);
    bool mine = sweep->owner ? owner == sweep->owner : (owner != sweep->self && !ownerAlive(owner));
    if (!mine) return TRUE;
    undo(window);
    if (!marked(window)) ++sweep->undone;
    return TRUE;
}
inline int sweep(DWORD owner, DWORD self = GetCurrentProcessId()) {
    Sweep state{owner, self};
    EnumWindows(sweepOne, (LPARAM)&state);
    return state.undone;
}

// One thread that applies looks in the order asked; a newer look for the same window replaces a waiting one.
class Worker {
    std::mutex lock_;
    std::condition_variable wake_;
    std::deque<HWND> order_;
    std::unordered_map<HWND, Look> waiting_;
    std::unordered_map<HWND, Look> asked_; // UI thread only: the last look asked per window
    bool quit_ = false, sweepStale_ = false;
    HANDLE thread_ = nullptr;
    DWORD owner_ = GetCurrentProcessId();
    static DWORD WINAPI loop(void* self) {
        HMODULE module = nullptr; // keeps the DLL mapped if Stop gave up waiting
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)&loop, &module);
        ((Worker*)self)->run();
        if (module) FreeLibraryAndExitThread(module, 0);
        return 0;
    }
    void run() {
        while (true) {
            HWND window = nullptr;
            Look look;
            bool stale = false;
            {
                std::unique_lock<std::mutex> guard(lock_);
                wake_.wait(guard, [&] { return quit_ || sweepStale_ || !order_.empty(); });
                if (sweepStale_) {
                    sweepStale_ = false;
                    stale = true;
                } else if (!order_.empty()) {
                    window = order_.front();
                    order_.pop_front();
                    auto found = waiting_.find(window);
                    if (found == waiting_.end()) continue;
                    look = found->second;
                    waiting_.erase(found);
                } else if (quit_)
                    return;
            }
            if (stale) sweep(0, owner_);
            else apply(window, look, owner_);
        }
    }
    void push(HWND window, const Look& look) {
        {
            std::lock_guard<std::mutex> guard(lock_);
            if (!waiting_.count(window)) order_.push_back(window);
            waiting_[window] = look;
        }
        wake_.notify_one();
    }
public:
    void start() {
        if (thread_) return;
        quit_ = false;
        thread_ = CreateThread(nullptr, 0, loop, this, 0, nullptr);
    }
    // Undo what an earlier core left on windows whose owner is gone (it was killed together with its watcher).
    void sweepStale() {
        {
            std::lock_guard<std::mutex> guard(lock_);
            sweepStale_ = true;
        }
        wake_.notify_one();
    }
    // UI thread: ask for a look; nothing is queued when it is already the one asked.
    void want(HWND window, const Look& look) {
        auto found = asked_.find(window);
        if (found != asked_.end() ? found->second == look : look == Look{}) return;
        if (look == Look{}) asked_.erase(window);
        else asked_[window] = look;
        push(window, look);
    }
    // UI thread: windows that got a look but are not in `keep` any more go back to normal (closed ones are dropped).
    template <class Keep> void release(Keep keep) {
        for (auto it = asked_.begin(); it != asked_.end();) {
            if (!IsWindow(it->first)) {
                it = asked_.erase(it);
                continue;
            }
            if (keep(it->first)) {
                ++it;
                continue;
            }
            auto window = it->first;
            it = asked_.erase(it);
            push(window, Look{});
        }
    }
    bool idle() const { return asked_.empty(); }
    // Undo every look, then end the thread (waits at most `wait` ms; the watcher sweeps what is left after exit).
    void stop(DWORD wait = 1500) {
        if (!thread_) return;
        for (auto& entry : asked_) push(entry.first, Look{});
        asked_.clear();
        {
            std::lock_guard<std::mutex> guard(lock_);
            quit_ = true;
        }
        wake_.notify_one();
        WaitForSingleObject(thread_, wait);
        CloseHandle(thread_);
        thread_ = nullptr;
    }
};
} // namespace effects
