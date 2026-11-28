#pragma once
// A tile glide paints a live picture of the window (a DWM thumbnail) and moves that picture.
// The real window is cloaked for the glide and placed once, on the final rectangle, so a browser or
// Office lays out a single time instead of once per frame. If cloaking or the thumbnail is refused,
// the caller keeps the older per-frame placement. A cloak is marked NotNow.MotionCloak so a later
// start can uncover a window a crash left hidden.
// A live resize uses the same cloak, but the picture is a flat plate with the program icon: the
// neighbour's contents stay hidden until the drag ends and the real window is shown once.
#include <servprov.h>
#include <vector>

namespace winghost {
constexpr wchar_t Mark[] = L"NotNow.MotionCloak";
constexpr wchar_t ClipMark[] = L"NotNow.PlateClip";
constexpr UINT Cloak = 13;   // DWMWA_CLOAK
constexpr UINT Cloaked = 14; // DWMWA_CLOAKED

inline bool nearRect(const RECT& a, const RECT& b) {
    auto close = [](LONG p, LONG q) { return p - q <= 2 && q - p <= 2; };
    return close(a.left, b.left) && close(a.top, b.top) && close(a.right, b.right) && close(a.bottom, b.bottom);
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
    ULONGLONG phaseAt = 0;
    int phase = 0; // 0 picture moving, 1 real window catching up, 2 picture fading off the settled window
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

// DWMWA_CLOAK is refused on other programs. The shell view (the same call Komorebi uses) is what actually hides them.
struct ViewCollection : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetViews(void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetViewsByZOrder(void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetViewsByAppUserModelId(const wchar_t*, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetViewForHwnd(HWND, void**) = 0;
};
struct AppView : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetIids(ULONG*, GUID**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetRuntimeClassName(void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetTrustLevel(void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetFocus() = 0;
    virtual HRESULT STDMETHODCALLTYPE SwitchTo() = 0;
    virtual HRESULT STDMETHODCALLTYPE TryInvokeBack(UINT) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetThumbnailWindow(HWND*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMonitor(void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetVisibility(void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetCloak(UINT type, INT flags) = 0;
};

inline bool shellCloak(HWND window, bool hide) {
    const GUID shellClass = {0xC2F03A33, 0x21F5, 0x47FA, {0xB4, 0xBB, 0x15, 0x63, 0x62, 0xA2, 0xF2, 0x39}};
    const GUID collectionId = {0x1841C6D7, 0x4F9D, 0x42C0, {0xAF, 0x41, 0x87, 0x47, 0x53, 0x8F, 0x10, 0xE5}};
    const GUID providerId = {0x6D5140C1, 0x7436, 0x11CE, {0x80, 0x34, 0x00, 0xAA, 0x00, 0x60, 0x09, 0xFA}};
    HRESULT started = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IServiceProvider* provider = nullptr;
    HRESULT hr = CoCreateInstance(shellClass, nullptr, CLSCTX_LOCAL_SERVER, providerId, (void**)&provider);
    if (FAILED(hr) || !provider) {
        if (started == S_OK) CoUninitialize();
        return false;
    }
    ViewCollection* views = nullptr;
    hr = provider->QueryService(collectionId, collectionId, (void**)&views);
    provider->Release();
    if (FAILED(hr) || !views) {
        if (started == S_OK) CoUninitialize();
        return false;
    }
    AppView* view = nullptr;
    hr = views->GetViewForHwnd(window, (void**)&view);
    views->Release();
    if (FAILED(hr) || !view) {
        if (started == S_OK) CoUninitialize();
        return false;
    }
    hr = view->SetCloak(1, hide ? 2 : 0);
    view->Release();
    if (started == S_OK) CoUninitialize();
    return SUCCEEDED(hr);
}

inline void uncloak(HWND window) {
    if (!window || !IsWindow(window)) return;
    shellCloak(window, false);
    BOOL off = FALSE;
    DwmSetWindowAttribute(window, Cloak, &off, sizeof(off));
    RemovePropW(window, Mark);
}

inline bool cloakedNow(HWND window) {
    DWORD state = 0;
    return SUCCEEDED(DwmGetWindowAttribute(window, Cloaked, &state, sizeof(state))) && state;
}

inline bool cloak(HWND window) {
    if (shellCloak(window, true) && cloakedNow(window)) {
        if (SetPropW(window, Mark, (HANDLE)1)) return true;
        uncloak(window);
        return false;
    }
    shellCloak(window, false);
    BOOL on = TRUE;
    if (FAILED(DwmSetWindowAttribute(window, Cloak, &on, sizeof(on)))) return false;
    if (!cloakedNow(window)) {
        uncloak(window);
        return false;
    }
    if (!SetPropW(window, Mark, (HANDLE)1)) {
        uncloak(window);
        return false;
    }
    return true;
}

inline void clearClip(HWND window) {
    if (!window || !IsWindow(window) || !GetPropW(window, ClipMark)) return;
    SetWindowRgn(window, nullptr, TRUE);
    RemovePropW(window, ClipMark);
}

// Keeps `window` from drawing anything outside `cover`. The program is not resized, so it does not reflow; the plate
// paints the covered area. Works on windows that refuse to be cloaked.
inline void clipTo(HWND window, const RECT& cover) {
    if (!window || !IsWindow(window)) return;
    RECT win{};
    if (!GetWindowRect(window, &win)) return;
    RECT inter{};
    HRGN region = nullptr;
    if (!IntersectRect(&inter, &win, &cover) || inter.right <= inter.left || inter.bottom <= inter.top)
        region = CreateRectRgn(0, 0, 0, 0);
    else
        region = CreateRectRgn(inter.left - win.left, inter.top - win.top, inter.right - win.left, inter.bottom - win.top);
    if (!region) return;
    if (SetWindowRgn(window, region, TRUE)) SetPropW(window, ClipMark, (HANDLE)1);
    else DeleteObject(region);
}

inline void destroyHost(Ghost& ghost) {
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
        if (SendMessageTimeoutW(window, WM_GETICON, ICON_BIG, 0, SMTO_ABORTIFHUNG, 50, &result) && result)
            return CopyIcon((HICON)result);
        result = 0;
        if (SendMessageTimeoutW(window, WM_GETICON, ICON_SMALL2, 0, SMTO_ABORTIFHUNG, 50, &result) && result)
            return CopyIcon((HICON)result);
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

inline void paint(Ghost& ghost, const RECT& at, bool first) {
    int width = std::max(1L, at.right - at.left), height = std::max(1L, at.bottom - at.top);
    HWND after = HWND_TOP;
    UINT flags = SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW;
    if (ghost.plate) {
        flags |= SWP_NOCOPYBITS;
        if (first) after = HWND_TOP;
        else flags |= SWP_NOZORDER;
    } else if (first) {
        if (HWND above = GetWindow(ghost.source, GW_HWNDPREV)) after = above;
    } else flags |= SWP_NOZORDER;
    SetWindowPos(ghost.host, first ? after : nullptr, at.left, at.top, width, height, flags);
    if (ghost.thumb) {
        DWM_THUMBNAIL_PROPERTIES props{};
        props.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY;
        props.rcDestination = {0, 0, width, height};
        props.fVisible = TRUE;
        props.opacity = 255;
        DwmUpdateThumbnailProperties(ghost.thumb, &props);
    } else if (ghost.plate) {
        InvalidateRect(ghost.host, nullptr, FALSE);
        UpdateWindow(ghost.host);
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
    HICON icon = copyWindowIcon(source);
    erase(source, false);
    if (!ensureClass()) {
        if (icon) DestroyIcon(icon);
        return false;
    }
    int width = visual.right - visual.left, height = visual.bottom - visual.top;
    HWND host = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"NotNow.TileGhost", L"", WS_POPUP, visual.left, visual.top,
                                width, height, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!host) {
        if (icon) DestroyIcon(icon);
        return false;
    }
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
    ghost->phaseAt = GetTickCount64();
    SetWindowPos(source, nullptr, target.left, target.top, target.right - target.left, target.bottom - target.top,
                 SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS | SWP_DEFERERASE);
}

inline void settle() {
    auto now = GetTickCount64();
    auto& all = ghosts();
    for (size_t i = 0; i < all.size();) {
        auto& ghost = all[i];
        if (ghost.phase == 0) { ++i; continue; }
        RECT actual{};
        bool alive = IsWindow(ghost.source);
        bool arrived = alive && GetWindowRect(ghost.source, &actual) && nearRect(actual, ghost.expect);
        if (ghost.phase == 1 && (arrived || !alive || now - ghost.phaseAt > 250)) {
            if (alive) {
                clearClip(ghost.source);
                uncloak(ghost.source);
            }
            if (!alive || !arrived) {
                destroyHost(ghost);
                all.erase(all.begin() + (std::ptrdiff_t)i);
                continue;
            }
            ghost.phase = 2;
            ghost.phaseAt = now;
        }
        // A plate stays up after the window is shown, so the program can lay itself out underneath before it is seen.
        ULONGLONG hold = ghost.plate ? 250 : 90;
        if (ghost.phase == 2 && now - ghost.phaseAt > hold) {
            destroyHost(ghost);
            all.erase(all.begin() + (std::ptrdiff_t)i);
            continue;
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
} // namespace winghost
