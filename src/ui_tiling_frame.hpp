#pragma once
#include "common.hpp"
#include "strings.hpp"
#include "ui_kit.hpp"
#include "vsync.hpp"

namespace ui {
class TilingFrame {
    HWND window_ = nullptr, target_ = nullptr;
    std::uint64_t generation_ = 0;
    std::wstring className_;
    COLORREF accent_ = 0, ink_ = 0;
    int width_ = 2;
    int placedWidth_ = 0;
    bool enabled_ = true, motion_ = true;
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
    vsync::Pump frames_; // fade-in ticks at the display refresh rate
    bool validTarget() const {
        if (!target_ || !IsWindow(target_) || !IsWindowVisible(target_) || IsIconic(target_) || IsZoomed(target_) ||
            borderlessFullscreen(target_) || GetPropW(target_, L"Shellarchy.Floating") || GetPropW(target_, L"Shellarchy.Hidden")) return false;
        return generation_ && (std::uint64_t)(UINT_PTR)GetPropW(target_, L"Shellarchy.Generation") == generation_;
    }
    bool region() {
        RECT bounds{};
        GetClientRect(window_, &bounds);
        int width = std::max(1, MulDiv(width_, GetDpiForWindow(window_), 96));
        int radius = MulDiv((int)(2 * ui::radius::Window), GetDpiForWindow(window_), 96); // GDI takes the ellipse diameter; hugs the window's own corners
        auto outer = CreateRoundRectRgn(0, 0, bounds.right + 1, bounds.bottom + 1, radius, radius);
        auto inner = CreateRoundRectRgn(width, width, bounds.right - width + 1, bounds.bottom - width + 1,
                                        std::max(0, radius - 2 * width), std::max(0, radius - 2 * width));
        bool success = outer && inner && CombineRgn(outer, outer, inner, RGN_DIFF) != ERROR &&
                       SetWindowRgn(window_, outer, TRUE);
        if (!success && outer) DeleteObject(outer);
        if (inner) DeleteObject(inner);
        SetPropW(window_, L"Shellarchy.Frame.Width", (HANDLE)(UINT_PTR)width);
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
            auto brush = CreateSolidBrush(self->ink_);
            FillRect(context, &bounds, brush);
            DeleteObject(brush);
            EndPaint(window, &painting);
            return 0;
        }
        return DefWindowProcW(window, message, first, second);
    }
public:
    explicit TilingFrame(std::wstring className = L"Shellarchy.TilingFrame") : className_(std::move(className)) {}
    void configure(const Host& host) {
        host_ = host;
        enabled_ = GetPrivateProfileIntW(L"windows", L"activeBorder", 1, host.config) != 0;
        width_ = number(host.config, L"windows", L"borderWidth", 2, 1, 4);
        motion_ = ini(host.config, L"windows", L"motion", L"system") != L"off";
        accent_ = color(host.config, L"accent", L"8CAAEE");
        hide();
    }
    void update(bool smartEnabled, HWND foreground) {
        if (!enabled_ || !smartEnabled) { hide(); return; }
        auto generation = (std::uint64_t)(UINT_PTR)GetPropW(foreground, L"Shellarchy.Generation");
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
            definition.hInstance = GetModuleHandleW(nullptr);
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
        auto previousInk = ink_;
        ink_ = contrast.dwFlags & HCF_HIGHCONTRASTON ? GetSysColor(COLOR_HIGHLIGHT) : accent_;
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
        SetPropW(window_, L"Shellarchy.Frame.Animating", (HANDLE)(UINT_PTR)(animate && vsync::nowMs() - started_ < 100));
        SetPropW(window_, L"Shellarchy.Frame.Target", target_);
        RECT current{};
        GetWindowRect(window_, &current);
        bool moved = !EqualRect(&current, &bounds);
        if (moved || !visible)
            SetWindowPos(window_, HWND_TOPMOST, bounds.left, bounds.top, bounds.right - bounds.left,
                         bounds.bottom - bounds.top, SWP_NOACTIVATE);
        int placedWidth = MulDiv(width_, GetDpiForWindow(window_), 96);
        if (moved || !visible || placedWidth != placedWidth_) {
            if (!region()) { hide(); return; }
            placedWidth_ = placedWidth;
        }
        if (changed || !visible || moved || previousInk != ink_)
            InvalidateRect(window_, nullptr, FALSE);
        if (!visible) {
            trace(L"frame show");
            ShowWindow(window_, SW_SHOWNOACTIVATE);
        }
    }
    void tick(double now) {
        if (!validTarget()) { hide(); return; }
        double elapsed = now >= started_ ? now - started_ : 0;
        SetLayeredWindowAttributes(window_, 0, (BYTE)(std::min(100.0, elapsed) * 255 / 100), LWA_ALPHA);
        if (elapsed >= 100) {
            frames_.enable(false);
            RemovePropW(window_, L"Shellarchy.Frame.Animating");
        }
    }
    void hide() {
        if (window_) {
            if (IsWindowVisible(window_)) trace(L"frame hide");
            frames_.enable(false);
            ShowWindow(window_, SW_HIDE);
            RemovePropW(window_, L"Shellarchy.Frame.Animating");
            RemovePropW(window_, L"Shellarchy.Frame.Target");
        }
        target_ = nullptr;
        generation_ = 0;
    }
    void destroy() {
        hide();
        frames_.stop();
        if (window_) DestroyWindow(window_);
        window_ = nullptr;
        UnregisterClassW(className_.c_str(), GetModuleHandleW(nullptr));
    }
};
}
