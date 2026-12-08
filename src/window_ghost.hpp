#pragma once
// A tile glide paints a live picture of the window (a DWM thumbnail) and moves that picture.
// The real window is cloaked for the glide and placed once, on the final rectangle, so a browser or
// Office lays out a single time instead of once per frame. If cloaking or the thumbnail is refused,
// the caller keeps the older per-frame placement. A cloak is marked NotNow.MotionCloak so a later
// start can uncover a window a crash left hidden.
// A live resize uses the same cloak, but the picture is a flat plate with the program icon: the
// neighbour's contents stay hidden until the drag ends and the real window is shown once.
#include "window_cloak.hpp"
#include "motion.hpp"
#include "vsync.hpp"
#include <atomic>
#include <vector>

namespace winghost {
constexpr wchar_t Mark[] = L"NotNow.MotionCloak";
constexpr wchar_t ClipMark[] = L"NotNow.PlateClip";
constexpr UINT Cloak = cloak::DwmCloakAttr;     // DWMWA_CLOAK
constexpr UINT Cloaked = cloak::DwmCloakedAttr; // DWMWA_CLOAKED

inline bool nearRect(const RECT& a, const RECT& b) {
    auto close = [](LONG p, LONG q) { return p - q <= 2 && q - p <= 2; };
    return close(a.left, b.left) && close(a.top, b.top) && close(a.right, b.right) && close(a.bottom, b.bottom);
}

struct ReadyProbe {
    std::atomic<long> refs{2};
    std::atomic<bool> answered{false};
    std::atomic<bool> done{false};
    HWND target = nullptr;
    UINT timeoutMs = 90;
    HMODULE self = nullptr;

    void release() {
        if (--refs == 0) delete this;
    }
};

inline DWORD WINAPI readyProbeThread(void* param) {
    auto* probe = static_cast<ReadyProbe*>(param);
    DWORD_PTR reply = 0;
    if (probe->target && IsWindow(probe->target) && !IsHungAppWindow(probe->target) &&
        SendMessageTimeoutW(probe->target, WM_NULL, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, probe->timeoutMs, &reply)) {
        DwmFlush();
        probe->answered.store(true, std::memory_order_release);
    }
    probe->done.store(true, std::memory_order_release);
    HMODULE mod = probe->self;
    probe->release();
    if (mod) FreeLibraryAndExitThread(mod, 0);
    return 0;
}

inline ReadyProbe* startReadyProbe(HWND target, UINT timeoutMs) {
    if (!target || !IsWindow(target) || IsHungAppWindow(target)) return nullptr;
    auto* probe = new ReadyProbe{};
    probe->target = target;
    probe->timeoutMs = timeoutMs;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)&readyProbeThread, &probe->self);
    HANDLE thread = CreateThread(nullptr, 0, readyProbeThread, probe, 0, nullptr);
    if (!thread) {
        if (probe->self) FreeLibrary(probe->self);
        delete probe;
        return nullptr;
    }
    CloseHandle(thread);
    return probe;
}

struct Ghost {
    HWND source = nullptr;
    HWND host = nullptr;
    HTHUMBNAIL thumb = nullptr;
    HICON icon = nullptr; // owned copy, plate only
    COLORREF fill = 0;
    bool plate = false;
    bool hidden = false; // the real window accepted a cloak (other programs usually refuse)
    RECT visual{};
    RECT expect{};
    double phaseAt = 0;
    double ceilingMs = 90.0;
    int probeVblanks = 0;
    ReadyProbe* probe = nullptr;
    BYTE alpha = 255;
    int phase = 0; // 0 moving, 1 waiting real window rect, 2 non-blocking WM_NULL/DwmFlush readiness, 3 fading alpha out
};

inline std::vector<Ghost>& ghosts() {
    static std::vector<Ghost> all;
    return all;
}
inline bool& ever() {
    static bool used = false;
    return used;
}

inline Ghost* findGhost(HWND source) {
    for (auto& ghost : ghosts())
        if (ghost.source == source) return &ghost;
    return nullptr;
}

inline bool shellCloak(HWND window, bool hide) { return cloak::shell(window, hide); }

inline void uncloak(HWND window) { cloak::uncloakWindow(window); }

inline bool cloakedNow(HWND window) { return cloak::cloakedNow(window); }

inline bool cloak(HWND window) { return cloak::cloakWindow(window, Mark); }

inline void clearClip(HWND window) { cloak::clearClip(window); }

// Keeps `window` from drawing anything outside `cover`. The program is not resized, so it does not reflow; the plate
// paints the covered area. Works on windows that refuse to be cloaked.
inline void clipTo(HWND window, const RECT& cover) {
    if (!window || !IsWindow(window) || IsHungAppWindow(window) || cloak::isNoRedirectionBitmap(window)) return;
    RECT win{};
    if (!GetWindowRect(window, &win)) return;
    RECT inter{};
    HRGN region = nullptr;
    if (!IntersectRect(&inter, &win, &cover) || inter.right <= inter.left || inter.bottom <= inter.top)
        region = CreateRectRgn(0, 0, 0, 0);
    else
        region = CreateRectRgn(inter.left - win.left, inter.top - win.top, inter.right - win.left, inter.bottom - win.top);
    if (!region) return;
    if (cloak::applyWindowRegion(window, region)) SetPropW(window, ClipMark, (HANDLE)(UINT_PTR)GetCurrentProcessId());
}

inline void destroyHost(Ghost& ghost) {
    if (ghost.probe) {
        ghost.probe->release();
        ghost.probe = nullptr;
    }
    if (ghost.thumb) DwmUnregisterThumbnail(ghost.thumb);
    ghost.thumb = nullptr;
    if (ghost.icon) DestroyIcon(ghost.icon);
    ghost.icon = nullptr;
    clearClip(ghost.source);
    if (ghost.host) DestroyWindow(ghost.host);
    ghost.host = nullptr;
}

inline Ghost* findHost(HWND host) {
    for (auto& ghost : ghosts())
        if (ghost.host == host) return &ghost;
    return nullptr;
}

inline HICON copyWindowIcon(HWND window) {
    DWORD_PTR result = 0;
    if (!IsHungAppWindow(window)) {
        SetLastError(0);
        if (SendMessageTimeoutW(window, WM_GETICON, ICON_BIG, 0, SMTO_ABORTIFHUNG, 15, &result) && result)
            return CopyIcon((HICON)result);
        if (GetLastError() != ERROR_TIMEOUT) {
            result = 0;
            if (SendMessageTimeoutW(window, WM_GETICON, ICON_SMALL2, 0, SMTO_ABORTIFHUNG, 15, &result) && result)
                return CopyIcon((HICON)result);
        }
    }
    if (HICON big = (HICON)GetClassLongPtrW(window, GCLP_HICON)) return CopyIcon(big);
    if (HICON small = (HICON)GetClassLongPtrW(window, GCLP_HICONSM)) return CopyIcon(small);
    return nullptr;
}

inline void erase(HWND source, bool uncover) {
    auto& all = ghosts();
    bool found = false;
    for (size_t i = 0; i < all.size(); ++i) {
        if (all[i].source != source) continue;
        destroyHost(all[i]);
        all.erase(all.begin() + (std::ptrdiff_t)i);
        found = true;
        break;
    }
    if (uncover && (found || GetPropW(source, Mark))) uncloak(source);
}

inline void paintPlate(Ghost& ghost, HDC dc) {
    RECT box{};
    GetClientRect(ghost.host, &box);
    HBRUSH brush = CreateSolidBrush(ghost.fill);
    FillRect(dc, &box, brush);
    DeleteObject(brush);
    if (!ghost.icon) return;
    int dpi = GetDpiForWindow(ghost.host);
    if (dpi <= 0) dpi = 96;
    int side = std::max(32, MulDiv(72, dpi, 96));
    int x = box.left + (box.right - box.left - side) / 2;
    int y = box.top + (box.bottom - box.top - side) / 2;
    DrawIconEx(dc, x, y, ghost.icon, side, side, 0, nullptr, DI_NORMAL);
}

inline LRESULT CALLBACK hostProc(HWND window, UINT message, WPARAM first, LPARAM second) {
    if (message == WM_NCHITTEST) return HTTRANSPARENT;
    if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (message == WM_ERASEBKGND || message == WM_PAINT) {
        Ghost* ghost = findHost(window);
        if (ghost && ghost->plate) {
            if (message == WM_ERASEBKGND) {
                paintPlate(*ghost, (HDC)first);
                return 1;
            }
            PAINTSTRUCT paint;
            HDC dc = BeginPaint(window, &paint);
            paintPlate(*ghost, dc);
            EndPaint(window, &paint);
            return 0;
        }
        if (message == WM_ERASEBKGND) return 1;
    }
    return DefWindowProcW(window, message, first, second);
}

inline bool ensureClass() {
    static bool ready = false;
    if (ready) return true;
    WNDCLASSW windowClass{};
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = hostProc;
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.lpszClassName = L"NotNow.TileGhost";
    ready = RegisterClassW(&windowClass) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
    return ready;
}

inline HWND aboveSource(HWND source) {
    for (HWND cur = GetWindow(source, GW_HWNDPREV); cur; cur = GetWindow(cur, GW_HWNDPREV))
        if (!(GetWindowLongPtrW(cur, GWL_EXSTYLE) & WS_EX_TOPMOST)) return cur;
    return HWND_TOP;
}

inline void paint(Ghost& ghost, const RECT& at, bool first) {
    if (!first && EqualRect(&ghost.visual, &at)) return;
    int width = std::max(1L, at.right - at.left), height = std::max(1L, at.bottom - at.top);
    bool resized = first || width != (ghost.visual.right - ghost.visual.left) ||
                   height != (ghost.visual.bottom - ghost.visual.top);
    HWND after = HWND_TOP;
    UINT flags = SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW;
    if (ghost.plate) {
        flags |= SWP_NOCOPYBITS;
        if (first) after = aboveSource(ghost.source);
        else flags |= SWP_NOZORDER;
    } else if (first) {
        after = aboveSource(ghost.source);
    } else flags |= SWP_NOZORDER;
    SetWindowPos(ghost.host, first ? after : nullptr, at.left, at.top, width, height, flags);
    if (ghost.thumb) {
        DWM_THUMBNAIL_PROPERTIES props{};
        props.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY;
        props.rcDestination = {0, 0, width, height};
        props.fVisible = TRUE;
        props.opacity = ghost.alpha;
        DwmUpdateThumbnailProperties(ghost.thumb, &props);
    } else if (ghost.plate && resized) {
        InvalidateRect(ghost.host, nullptr, FALSE);
        if (first) UpdateWindow(ghost.host);
    }
    ghost.visual = at;
}

// Shows the picture at `visual` and hides the real window. False: nothing was changed, animate the window itself.
inline bool attach(HWND source, const RECT& visual) {
    if (!source || !IsWindow(source) || visual.right - visual.left < 16 || visual.bottom - visual.top < 16) return false;
    erase(source, false);
    bool marked = GetPropW(source, Mark) != nullptr;
    if (!ensureClass()) return false;
    int width = visual.right - visual.left, height = visual.bottom - visual.top;
    HWND host = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT, L"NotNow.TileGhost", L"", WS_POPUP,
                                visual.left, visual.top, width, height, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    HTHUMBNAIL thumb = nullptr;
    // The picture is taken before the window is hidden: a cloaked window has nothing to show.
    if (!host || FAILED(DwmRegisterThumbnail(host, source, &thumb)) || !thumb || (!marked && !cloak(source))) {
        if (thumb) DwmUnregisterThumbnail(thumb);
        if (host) DestroyWindow(host);
        if (!marked) uncloak(source);
        return false;
    }
    Ghost ghost;
    ghost.source = source;
    ghost.host = host;
    ghost.thumb = thumb;
    ghost.hidden = true;
    ghosts().push_back(ghost);
    paint(ghosts().back(), visual, true);
    ever() = true;
    return true;
}

// Covers `visual` with a flat plate (theme fill and the program icon) and hides `source`. The real window is not
// resized until the drag ends, so nothing stretches and nothing is laid out on the way. False: nothing was changed.
inline bool attachPlate(HWND source, const RECT& visual, COLORREF fill) {
    if (!source || !IsWindow(source) || visual.right - visual.left < 16 || visual.bottom - visual.top < 16) return false;
    if (auto* existing = findGhost(source); existing && existing->plate && existing->host && IsWindow(existing->host)) {
        if (existing->probe) {
            existing->probe->release();
            existing->probe = nullptr;
        }
        existing->fill = fill;
        existing->phase = 0;
        existing->phaseAt = 0;
        existing->probeVblanks = 0;
        existing->alpha = 255;
        SetLayeredWindowAttributes(existing->host, 0, 255, LWA_ALPHA);
        clearClip(source);
        if (!cloakedNow(source) && !cloak(source)) {
            erase(source, true);
            return false;
        }
        existing->hidden = true;
        paint(*existing, visual, false);
        return true;
    }
    HICON icon = copyWindowIcon(source);
    erase(source, false);
    if (!ensureClass()) {
        if (icon) DestroyIcon(icon);
        if (GetPropW(source, Mark)) uncloak(source);
        return false;
    }
    int width = visual.right - visual.left, height = visual.bottom - visual.top;
    HWND host = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_LAYERED,
                                L"NotNow.TileGhost", L"", WS_POPUP, visual.left, visual.top, width, height, nullptr,
                                nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!host) {
        if (icon) DestroyIcon(icon);
        if (GetPropW(source, Mark)) uncloak(source);
        return false;
    }
    SetLayeredWindowAttributes(host, 0, 255, LWA_ALPHA);
    int corner = 2; // DWMWCP_ROUND, same rounded frame as a snapped window
    DwmSetWindowAttribute(host, 33, &corner, sizeof(corner)); // DWMWA_WINDOW_CORNER_PREFERENCE
    Ghost ghost;
    ghost.source = source;
    ghost.host = host;
    ghost.icon = icon;
    ghost.fill = fill;
    ghost.plate = true;
    ghosts().push_back(ghost);
    paint(ghosts().back(), visual, true);
    if (!cloak(source)) {
        erase(source, true);
        return false;
    }
    if (Ghost* placed = findGhost(source)) placed->hidden = true;
    ever() = true;
    return true;
}

inline bool shown(HWND source) { return findGhost(source) != nullptr; }
inline bool settling(HWND source) {
    auto ghost = findGhost(source);
    return ghost && ghost->phase != 0;
}
inline bool busy() { return !ghosts().empty(); }
inline bool used() { return ever(); }

inline bool visual(HWND source, RECT& out) {
    auto ghost = findGhost(source);
    if (!ghost) return false;
    out = ghost->visual;
    return true;
}

inline void move(HWND source, const RECT& at) {
    auto ghost = findGhost(source);
    if (!ghost || ghost->phase != 0) return;
    paint(*ghost, at, false);
}

// The picture is already on the final rectangle. The real window is asked to go there once.
inline void finish(HWND source, const RECT& target) {
    auto ghost = findGhost(source);
    if (!ghost) return;
    paint(*ghost, target, false);
    ghost->expect = target;
    ghost->phase = 1;
    ghost->phaseAt = vsync::nowMs();
    UINT flags = SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS;
    if (!cloak::isNoRedirectionBitmap(source)) flags |= SWP_DEFERERASE;
    SetWindowPos(source, nullptr, target.left, target.top, target.right - target.left, target.bottom - target.top, flags);
}

// Heavy webview/office/terminal/Java apps can need up to ~200 ms after uncloak; ordinary windows default to a 90 ms ceiling.
inline UINT plateCeilingMs(HWND w) {
    wchar_t cls[64]{};
    if (!GetClassNameW(w, cls, 64)) return 200;
    for (auto slow : {L"Chrome_WidgetWin", L"MozillaWindowClass", L"ApplicationFrameWindow",
                      L"OpusApp", L"XLMAIN", L"CASCADIA_HOSTING_WINDOW_CLASS", L"SunAwtFrame"})
        if (wcsstr(cls, slow)) return 200;
    return 90;
}

inline void applyGhostAlpha(Ghost& ghost, BYTE alpha) {
    ghost.alpha = alpha;
    if (ghost.thumb) {
        DWM_THUMBNAIL_PROPERTIES props{};
        props.dwFlags = DWM_TNP_OPACITY;
        props.opacity = alpha;
        DwmUpdateThumbnailProperties(ghost.thumb, &props);
    } else if (ghost.plate && ghost.host && IsWindow(ghost.host)) {
        SetLayeredWindowAttributes(ghost.host, 0, alpha, LWA_ALPHA);
    }
}

inline void settle(bool reduced = motion::reducedMotion()) {
    double now = vsync::nowMs();
    auto& all = ghosts();
    for (size_t i = 0; i < all.size();) {
        auto& ghost = all[i];
        if (ghost.phase == 0) { ++i; continue; }
        RECT actual{};
        bool alive = IsWindow(ghost.source) != FALSE;
        bool arrived = alive && GetWindowRect(ghost.source, &actual) && nearRect(actual, ghost.expect);
        if (ghost.phase == 1 && (arrived || !alive || now - ghost.phaseAt > 250.0)) {
            if (alive) {
                clearClip(ghost.source);
                uncloak(ghost.source);
            }
            if (!alive || !arrived) {
                destroyHost(ghost);
                all.erase(all.begin() + (std::ptrdiff_t)i);
                continue;
            }
            UINT ceiling = ghost.plate ? plateCeilingMs(ghost.source) : 90u;
            ghost.ceilingMs = (double)ceiling;
            ghost.probeVblanks = 0;
            ghost.probe = startReadyProbe(ghost.source, ceiling);
            ghost.phase = 2;
            ghost.phaseAt = now;
        }
        if (ghost.phase == 2) {
            ++ghost.probeVblanks;
            bool probedReady = ghost.probe && ghost.probe->answered.load(std::memory_order_acquire) && ghost.probeVblanks >= 1;
            bool ceilingHit = (now - ghost.phaseAt) >= ghost.ceilingMs;
            if (probedReady || ceilingHit) {
                if (ghost.probe) {
                    ghost.probe->release();
                    ghost.probe = nullptr;
                }
                if (reduced) {
                    destroyHost(ghost);
                    all.erase(all.begin() + (std::ptrdiff_t)i);
                    continue;
                }
                ghost.phase = 3;
                ghost.phaseAt = now;
            }
        }
        if (ghost.phase == 3) {
            double fadeDurationMs = std::clamp((double)motion::Fast * 550.0, 50.0, 90.0);
            double t = std::clamp((now - ghost.phaseAt) / fadeDurationMs, 0.0, 1.0);
            BYTE nextAlpha = (BYTE)std::lround(255.0 * (1.0 - motion::ease((float)t)));
            if (t >= 1.0 || nextAlpha == 0 || reduced) {
                destroyHost(ghost);
                all.erase(all.begin() + (std::ptrdiff_t)i);
                continue;
            }
            if (nextAlpha != ghost.alpha) applyGhostAlpha(ghost, nextAlpha);
        }
        ++i;
    }
}

inline void drop(HWND source) { erase(source, true); }

// Uncovers pictures that are still following the pointer. A picture already waiting for its real window (phase 1 or 2) stays
// until settle: dropping it early would show the window at the old size.
inline void dropIdle() {
    std::vector<HWND> idle;
    for (auto& ghost : ghosts())
        if (ghost.phase == 0) idle.push_back(ghost.source);
    for (HWND source : idle) erase(source, true);
}

inline void dropAll() {
    auto& all = ghosts();
    while (!all.empty()) erase(all.back().source, true);
    std::vector<HWND> marked;
    EnumWindows([](HWND window, LPARAM list) -> BOOL {
        if (GetPropW(window, Mark)) reinterpret_cast<std::vector<HWND>*>(list)->push_back(window);
        return TRUE;
    }, (LPARAM)&marked);
    for (auto window : marked) uncloak(window);
    std::vector<HWND> clipped;
    EnumWindows([](HWND window, LPARAM list) -> BOOL {
        if (GetPropW(window, ClipMark)) reinterpret_cast<std::vector<HWND>*>(list)->push_back(window);
        return TRUE;
    }, (LPARAM)&clipped);
    for (auto window : clipped) clearClip(window);
}

inline void shutdown() {
    dropAll();
    ::cloak::sharedSession().release();
}
} // namespace winghost
