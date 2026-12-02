#pragma once
#include "common.hpp"
#include "strings.hpp"
#include "ui_kit.hpp"
#include "vsync.hpp"
#include "frame_style.hpp"

namespace ui {
class TilingFrame {
    HWND window_ = nullptr, target_ = nullptr;
    std::uint64_t generation_ = 0;
    std::wstring className_;
    COLORREF accent_ = 0, ink_ = 0, ink2_ = 0, second_ = 0; // second_: the end of a gradient (borderColor2), ink2_ what is painted
    bool gradient_ = false;
    int angle_ = 0;
    int width_ = 2;
    int placedWidth_ = 0;
    int radiusDip_ = (int)ui::radius::Window;
    int placedRadius_ = -1;
    SIZE placedSize_{};
    bool enabled_ = true, overlayEnabled_ = true, motion_ = true;
    Host host_{};
    // Diagnostics for screen flashes: timestamped frame show/hide in the startup log.
    void trace(const wchar_t* what) const {
        if (!host_.config) return;
        wchar_t cls[64]{};
        if (target_) GetClassNameW(target_, cls, 64);
        auto line = std::wstring(what) + L" target=" + cls + L" t=" + stamp();
        startupLog(host_, line.c_str());
    }
    double started_ = 0;
    bool chasing_ = false; // keep reading the window until its rectangle stops moving (the placement arrives late)
    int chaseStable_ = 0;
    double chaseUntil_ = 0;
    vsync::Pump frames_; // fade-in ticks at the display refresh rate
    void follow(double now) {
        if (!chasing_ || !window_ || !validTarget()) { chasing_ = false; return; }
        if (now >= chaseUntil_) { chasing_ = false; return; }
        RECT bounds{};
        if (FAILED(DwmGetWindowAttribute(target_, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds))))
            if (!GetWindowRect(target_, &bounds)) return;
        RECT current{};
        GetWindowRect(window_, &current);
        if (EqualRect(&current, &bounds)) {
            if (++chaseStable_ >= 4) chasing_ = false;
            return;
        }
        chaseStable_ = 0;
        int width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
        bool resized = current.right - current.left != width || current.bottom - current.top != height;
        SetWindowPos(window_, HWND_TOPMOST, bounds.left, bounds.top, width, height, SWP_NOACTIVATE);
        if (resized && !region()) { hide(); return; }
        InvalidateRect(window_, nullptr, FALSE);
    }
    bool validTarget() const {
        if (!target_ || !IsWindow(target_) || !IsWindowVisible(target_) || IsIconic(target_) || IsZoomed(target_) ||
            borderlessFullscreen(target_) || GetPropW(target_, L"NotNow.Floating") || GetPropW(target_, L"NotNow.Hidden")) return false;
        return generation_ && (std::uint64_t)(UINT_PTR)GetPropW(target_, L"NotNow.Generation") == generation_;
    }
    bool region() {
        RECT bounds{};
        GetClientRect(window_, &bounds);
        int width = std::max(1, MulDiv(width_, GetDpiForWindow(window_), 96));
        int radius = radiusDip_ > 0 ? MulDiv(2 * radiusDip_, GetDpiForWindow(window_), 96) : 0;
        HRGN outer = radius > 0 ? CreateRoundRectRgn(0, 0, bounds.right + 1, bounds.bottom + 1, radius, radius)
                                : CreateRectRgn(0, 0, bounds.right, bounds.bottom);
        HRGN inner = radius > 0 ? CreateRoundRectRgn(width, width, bounds.right - width + 1, bounds.bottom - width + 1,
                                                     std::max(0, radius - 2 * width), std::max(0, radius - 2 * width))
                                : CreateRectRgn(width, width, bounds.right - width, bounds.bottom - width);
        bool success = outer && inner && CombineRgn(outer, outer, inner, RGN_DIFF) != ERROR &&
                       SetWindowRgn(window_, outer, TRUE);
        if (!success && outer) DeleteObject(outer);
        if (inner) DeleteObject(inner);
        SetPropW(window_, L"NotNow.Frame.Width", (HANDLE)(UINT_PTR)width);
        return success;
    }
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM first, LPARAM second) {
        auto self = (TilingFrame*)GetWindowLongPtrW(window, GWLP_USERDATA);
        if (message == WM_NCCREATE) {
            self = (TilingFrame*)((CREATESTRUCTW*)second)->lpCreateParams;
            SetWindowLongPtrW(window, GWLP_USERDATA, (LONG_PTR)self);
        }
        if (!self) return DefWindowProcW(window, message, first, second);
        if (message == WM_NCHITTEST) return HTTRANSPARENT;
        if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        if (message == WM_TIMER && first == 1) { self->frames_.ack(); self->tick(vsync::nowMs()); return 0; }
        if (message == WM_ERASEBKGND) return 1;
        if (message == WM_PAINT) {
            PAINTSTRUCT painting{};
            auto context = BeginPaint(window, &painting);
            RECT bounds{};
            GetClientRect(window, &bounds);
            framestyle::paint(context, bounds, self->angle_, self->ink_, self->ink2_); // one colour when both are the same
            EndPaint(window, &painting);
            return 0;
        }
        return DefWindowProcW(window, message, first, second);
    }
public:
    explicit TilingFrame(std::wstring className = L"NotNow.TilingFrame") : className_(std::move(className)) {}
    void configure(const Host& host) {
        host_ = host;
        enabled_ = GetPrivateProfileIntW(L"windows", L"activeBorder", 1, host.config) != 0;
        auto style = ini(host.config, L"windows", L"borderStyle", L"auto");
        overlayEnabled_ = enabled_ && style != L"native";
        width_ = number(host.config, L"windows", L"borderWidth", 2, 1, 4);
        auto corners = ini(host.config, L"windows", L"corners", L"system");
        radiusDip_ = corners == L"square" ? 0 : corners == L"small" ? 4 : (int)ui::radius::Window;
        motion_ = ini(host.config, L"windows", L"motion", L"system") != L"off";
        accent_ = color(host.config, L"accent", L"8CAAEE");
        framestyle::parse(ini(host.config, L"windows", L"borderColor", L""), accent_); // own frame colour; empty = the accent
        gradient_ = framestyle::parse(ini(host.config, L"windows", L"borderColor2", L""), second_);
        angle_ = number(host.config, L"windows", L"borderAngle", 45, 0, 359);
        hide();
    }
    void update(bool smartEnabled, HWND foreground) {
        if (!overlayEnabled_ || !smartEnabled) { hide(); return; }
        auto generation = (std::uint64_t)(UINT_PTR)GetPropW(foreground, L"NotNow.Generation");
        bool changed = target_ != foreground || generation_ != generation;
        target_ = foreground;
        generation_ = generation;
        GUITHREADINFO input{sizeof(input)};
        if (!validTarget() || (GetGUIThreadInfo(GetWindowThreadProcessId(foreground, nullptr), &input) &&
            (input.flags & (GUI_INMENUMODE | GUI_INMOVESIZE | GUI_POPUPMENUMODE)))) { hide(); return; }
        RECT bounds{};
        if (FAILED(DwmGetWindowAttribute(target_, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds))))
            if (!GetWindowRect(target_, &bounds)) { hide(); return; }
        if (bounds.right - bounds.left < 16 || bounds.bottom - bounds.top < 16) { hide(); return; }
        if (!window_) {
            WNDCLASSW definition{};
            definition.hInstance = module();
            definition.lpfnWndProc = proc;
            definition.lpszClassName = className_.c_str();
            RegisterClassW(&definition);
            window_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
                                      className_.c_str(), tr::get(tr::SmartActiveBorder), WS_POPUP,
                                      bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top,
                                      nullptr, nullptr, definition.hInstance, this);
            if (!window_) return;
        }
        HIGHCONTRASTW contrast{sizeof(contrast)};
        SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0);
        bool animate = motion_ && !motion::reducedMotion() && !(contrast.dwFlags & HCF_HIGHCONTRASTON);
        auto previousInk = ink_, previousInk2 = ink2_;
        bool contrasted = contrast.dwFlags & HCF_HIGHCONTRASTON;
        ink_ = contrasted ? GetSysColor(COLOR_HIGHLIGHT) : accent_;
        ink2_ = contrasted || !gradient_ ? ink_ : second_; // high contrast: the system colour, never a gradient
        bool visible = IsWindowVisible(window_);
        if (changed || !visible) {
            started_ = vsync::nowMs();
            SetLayeredWindowAttributes(window_, 0, animate ? 0 : 255, LWA_ALPHA);
            if (animate) {
                if (!frames_.running()) frames_.start(window_, WM_TIMER, 1);
                frames_.enable(true);
            }
        }
        if (!animate) {
            frames_.enable(false);
            SetLayeredWindowAttributes(window_, 0, 255, LWA_ALPHA);
        }
        SetPropW(window_, L"NotNow.Frame.Animating", (HANDLE)(UINT_PTR)(animate && vsync::nowMs() - started_ < 100));
        SetPropW(window_, L"NotNow.Frame.Target", target_);
        RECT current{};
        GetWindowRect(window_, &current);
        bool moved = !EqualRect(&current, &bounds);
        if (moved || !visible)
            SetWindowPos(window_, HWND_TOPMOST, bounds.left, bounds.top, bounds.right - bounds.left,
                         bounds.bottom - bounds.top, SWP_NOACTIVATE);
        int placedWidth = MulDiv(width_, GetDpiForWindow(window_), 96);
        SIZE newSize{bounds.right - bounds.left, bounds.bottom - bounds.top};
        bool resized = newSize.cx != placedSize_.cx || newSize.cy != placedSize_.cy;
        if (!visible || resized || placedWidth != placedWidth_ || radiusDip_ != placedRadius_) {
            if (!region()) { hide(); return; }
            placedWidth_ = placedWidth;
            placedRadius_ = radiusDip_;
            placedSize_ = newSize;
        }
        if (changed || !visible || moved || previousInk != ink_ || previousInk2 != ink2_)
            InvalidateRect(window_, nullptr, FALSE);
        chasing_ = true;
        chaseStable_ = 0;
        chaseUntil_ = vsync::nowMs() + 400;
        if (!frames_.running()) frames_.start(window_, WM_TIMER, 1);
        frames_.enable(true);
        if (!visible) {
            trace(L"frame show");
            ShowWindow(window_, SW_SHOWNOACTIVATE);
        }
    }
    void tick(double now) {
        if (!validTarget()) { hide(); return; }
        follow(now);
        double elapsed = now >= started_ ? now - started_ : 0;
        bool fade = motion_ && !motion::reducedMotion();
        if (fade) SetLayeredWindowAttributes(window_, 0, (BYTE)(std::min(100.0, elapsed) * 255 / 100), LWA_ALPHA);
        if ((!fade || elapsed >= 100) && !chasing_) {
            frames_.enable(false);
            RemovePropW(window_, L"NotNow.Frame.Animating");
        }
    }
    void hide() {
        if (window_) {
            if (IsWindowVisible(window_)) trace(L"frame hide");
            frames_.enable(false);
            chasing_ = false;
            ShowWindow(window_, SW_HIDE);
            RemovePropW(window_, L"NotNow.Frame.Animating");
            RemovePropW(window_, L"NotNow.Frame.Target");
        }
        target_ = nullptr;
        generation_ = 0;
    }
    static HMODULE module() {
        HMODULE result = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&proc), &result);
        return result;
    }
    void destroy() {
        hide();
        frames_.stop();
        if (window_) DestroyWindow(window_);
        window_ = nullptr;
        UnregisterClassW(className_.c_str(), module());
    }
};
}
