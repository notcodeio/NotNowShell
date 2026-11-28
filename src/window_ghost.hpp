#pragma once
// A tile glide paints a live picture of the window (a DWM thumbnail) and moves that picture.
// The real window is cloaked for the glide and placed once, on the final rectangle, so a browser or
// Office lays out a single time instead of once per frame. If cloaking or the thumbnail is refused,
// the caller keeps the older per-frame placement. A cloak is marked NotNow.MotionCloak so a later
// start can uncover a window a crash left hidden.
#include <vector>

namespace winghost {
constexpr wchar_t Mark[] = L"NotNow.MotionCloak";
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

inline void uncloak(HWND window) {
    if (!window || !IsWindow(window)) return;
    BOOL off = FALSE;
    DwmSetWindowAttribute(window, Cloak, &off, sizeof(off));
    RemovePropW(window, Mark);
}

inline bool cloak(HWND window) {
    BOOL on = TRUE;
    if (FAILED(DwmSetWindowAttribute(window, Cloak, &on, sizeof(on)))) return false;
    DWORD state = 0;
    if (FAILED(DwmGetWindowAttribute(window, Cloaked, &state, sizeof(state))) || !state) {
        uncloak(window);
        return false;
    }
    if (!SetPropW(window, Mark, (HANDLE)1)) {
        uncloak(window);
        return false;
    }
    return true;
}

inline void destroyHost(Ghost& ghost) {
    if (ghost.thumb) DwmUnregisterThumbnail(ghost.thumb);
    ghost.thumb = nullptr;
    if (ghost.host) DestroyWindow(ghost.host);
    ghost.host = nullptr;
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

inline LRESULT CALLBACK hostProc(HWND window, UINT message, WPARAM first, LPARAM second) {
    if (message == WM_NCHITTEST) return HTTRANSPARENT;
    if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (message == WM_ERASEBKGND) return 1;
    return DefWindowProcW(window, message, first, second);
}

inline bool ensureClass() {
    static bool ready = false;
    if (ready) return true;
    WNDCLASSW windowClass{};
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
    if (first) {
        if (HWND above = GetWindow(ghost.source, GW_HWNDPREV)) after = above;
    } else flags |= SWP_NOZORDER;
    SetWindowPos(ghost.host, first ? after : nullptr, at.left, at.top, width, height, flags);
    DWM_THUMBNAIL_PROPERTIES props{};
    props.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY;
    props.rcDestination = {0, 0, width, height};
    props.fVisible = TRUE;
    props.opacity = 255;
    DwmUpdateThumbnailProperties(ghost.thumb, &props);
    ghost.visual = at;
}

// Shows the picture at `visual` and hides the real window. False: nothing was changed, animate the window itself.
inline bool attach(HWND source, const RECT& visual) {
    if (!source || !IsWindow(source) || visual.right - visual.left < 16 || visual.bottom - visual.top < 16) return false;
    erase(source, false);
    bool marked = GetPropW(source, Mark) != nullptr;
    if (!marked && !cloak(source)) return false;
    if (!ensureClass()) {
        if (!marked) uncloak(source);
        return false;
    }
    int width = visual.right - visual.left, height = visual.bottom - visual.top;
    HWND host = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT, L"NotNow.TileGhost", L"", WS_POPUP,
                                visual.left, visual.top, width, height, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    HTHUMBNAIL thumb = nullptr;
    if (!host || FAILED(DwmRegisterThumbnail(host, source, &thumb)) || !thumb) {
        if (thumb) DwmUnregisterThumbnail(thumb);
        if (host) DestroyWindow(host);
        if (!marked) uncloak(source);
        return false;
    }
    Ghost ghost;
    ghost.source = source;
    ghost.host = host;
    ghost.thumb = thumb;
    ghosts().push_back(ghost);
    paint(ghosts().back(), visual, true);
    ever() = true;
    return true;
}

inline bool shown(HWND source) { return findGhost(source) != nullptr; }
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
            if (alive) uncloak(ghost.source);
            if (!alive || !arrived) {
                destroyHost(ghost);
                all.erase(all.begin() + (std::ptrdiff_t)i);
                continue;
            }
            ghost.phase = 2;
            ghost.phaseAt = now;
        }
        if (ghost.phase == 2 && now - ghost.phaseAt > 90) {
            destroyHost(ghost);
            all.erase(all.begin() + (std::ptrdiff_t)i);
            continue;
        }
        ++i;
    }
}

inline void drop(HWND source) { erase(source, true); }

inline void dropAll() {
    auto& all = ghosts();
    while (!all.empty()) erase(all.back().source, true);
    std::vector<HWND> marked;
    EnumWindows([](HWND window, LPARAM list) -> BOOL {
        if (GetPropW(window, Mark)) reinterpret_cast<std::vector<HWND>*>(list)->push_back(window);
        return TRUE;
    }, (LPARAM)&marked);
    for (auto window : marked) uncloak(window);
}
} // namespace winghost
