#pragma once
// A short on-screen hint after a hotkey ("Microphone off"): a small card at the bottom centre of the monitor the user is
// working on. It never takes the focus or the mouse (click-through), eases in with the popup tokens, stays ~1.4 s and eases
// out; a second press while it is up only changes the text and starts the wait again. Reduced motion: no fade or slide.
// The window class is registered with the module that owns the object and unregistered by destroy().
#include "ui_kit.hpp"
#include "ui_icons.hpp"
#include "vsync.hpp"
namespace ui {
class Osd {
  public:
    Osd() = default;
    Osd(const Osd&) = delete;
    Osd& operator=(const Osd&) = delete;
    ~Osd() { destroy(); }
    // `alert` draws the glyph in the danger colour (something is switched off).
    void show(render::Device& device, const wchar_t* config, wchar_t glyph, const std::wstring& text, bool alert) {
        if (!ensure()) return;
        device_ = &device;
        glyph_ = glyph;
        text_ = text;
        alert_ = alert;
        POINT cursor{};
        GetCursorPos(&cursor);
        HWND front = GetForegroundWindow();
        HMONITOR monitor = front ? MonitorFromWindow(front, MONITOR_DEFAULTTONEAREST) : MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
        MONITORINFO info{sizeof(info)};
        GetMonitorInfoW(monitor, &info);
        UINT dpiX = 96, dpiY = 96;
        dpi_ = SUCCEEDED(GetDpiForMonitorSafe(monitor, &dpiX, &dpiY)) ? (int)dpiX : (int)GetDpiForSystem();
        style_.init(config ? config : L"", dpi_);
        float s = style_.s;
        float textWidth = measure(device.write, text_, style_.face, font::Text * s) * 1.06f; // measured regular, drawn semibold
        int width = (int)std::ceil(textWidth + (16 + 20 + 10 + 20) * s), height = (int)std::lround(44 * s);
        auto& work = info.rcWork;
        rest_ = {(work.left + work.right - width) / 2, work.bottom - height - (int)std::lround(56 * s), width, height};
        frames_.follow(monitor);
        if (!IsWindowVisible(window_) || closing_) {
            closing_ = false;
            open_ = reducedMotion() ? 1.f : std::min(open_, 1.f);
        }
        place();
        ShowWindow(window_, SW_SHOWNOACTIVATE);
        InvalidateRect(window_, nullptr, FALSE);
        SetTimer(window_, HoldTimer, 1400, nullptr);
        wake();
        NotifyWinEvent(EVENT_OBJECT_NAMECHANGE, window_, OBJID_CLIENT, CHILDID_SELF);
        SetWindowTextW(window_, text_.c_str()); // read by screen readers
    }
    void hide() {
        if (!window_ || !IsWindowVisible(window_) || closing_) return;
        KillTimer(window_, HoldTimer);
        closing_ = true;
        wake();
    }
    void destroy() {
        frames_.stop();
        target_.drop();
        if (window_) DestroyWindow(window_);
        window_ = nullptr;
        if (registered_) UnregisterClassW(ClassName, module());
        registered_ = false;
        device_ = nullptr;
    }
    bool visible() const { return window_ && IsWindowVisible(window_); }

  private:
    static constexpr const wchar_t* ClassName = L"NotNow.Osd";
    static constexpr UINT_PTR HoldTimer = 1, FrameTimer = 2;
    HWND window_ = nullptr;
    bool registered_ = false, closing_ = false, alert_ = false;
    render::Device* device_ = nullptr;
    render::HwndTarget target_;
    Style style_;
    vsync::Pump frames_;
    std::wstring text_;
    wchar_t glyph_ = 0;
    float open_ = 0;
    double last_ = 0;
    int dpi_ = 96;
    RECT rest_{}; // left, top, width, height
    static HRESULT GetDpiForMonitorSafe(HMONITOR monitor, UINT* x, UINT* y) {
        using Fn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
        static Fn get = [] {
            auto shcore = LoadLibraryExW(L"shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            return shcore ? (Fn)GetProcAddress(shcore, "GetDpiForMonitor") : nullptr;
        }();
        return get ? get(monitor, 0, x, y) : E_NOTIMPL;
    }
    static HMODULE module() {
        HMODULE result = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&proc), &result);
        return result;
    }
    bool ensure() {
        if (window_) return true;
        WNDCLASSW definition{};
        definition.hInstance = module();
        definition.lpfnWndProc = proc;
        definition.lpszClassName = ClassName;
        definition.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        registered_ = RegisterClassW(&definition) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
        window_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT, ClassName, L"",
                                  WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, definition.hInstance, this);
        if (!window_) return false;
        DWORD corner = 2; // DWMWCP_ROUND
        DwmSetWindowAttribute(window_, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof(corner));
        target_.software = true; // a small card shown now and then: no GPU swap chain to keep
        frames_.start(window_, WM_TIMER, FrameTimer);
        return true;
    }
    void wake() {
        last_ = vsync::nowMs();
        frames_.enable(true);
    }
    void place() {
        float visible = ease(std::clamp(open_, 0.f, 1.f));
        SetLayeredWindowAttributes(window_, 0, (BYTE)std::lround(255 * visible), LWA_ALPHA);
        COLORREF border = blend(style_.bg, style_.fg, (int)(alpha::Border * 100));
        DwmSetWindowAttribute(window_, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof(border));
        SetWindowPos(window_, HWND_TOPMOST, rest_.left, rest_.top + (int)popupOffset(visible, style_.s), rest_.right, rest_.bottom,
                     SWP_NOACTIVATE);
    }
    void paint() {
        if (!device_) return;
        auto rt = target_.begin(*device_, window_);
        if (!rt) return;
        RECT r;
        GetClientRect(window_, &r);
        float s = style_.s;
        Canvas canvas{rt, device_->write, style_};
        rt->Clear(render::color(style_.bg));
        auto cell = D2D1::RectF(16 * s, (r.bottom - 20 * s) / 2.f, 36 * s, (r.bottom + 20 * s) / 2.f);
        auto ink = alert_ ? render::color(style_.danger) : canvas.accent();
        icons::draw(canvas, glyph_, cell, ink, L"", 18.f);
        if (alert_) { // the slash of "off", as on the panel icon
            ID2D1SolidColorBrush* brush = nullptr;
            rt->CreateSolidColorBrush(ink, &brush);
            if (brush) rt->DrawLine(D2D1::Point2F(cell.left + 2 * s, cell.top + 2 * s), D2D1::Point2F(cell.right - 2 * s, cell.bottom - 2 * s), brush, 1.6f * s);
            render::release(brush);
        }
        RECT line{(LONG)(46 * s), 0, r.right - (LONG)(12 * s), r.bottom};
        canvas.text(text_, line, font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD, canvas.fg());
        target_.end();
    }
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM first, LPARAM second) {
        auto self = (Osd*)GetWindowLongPtrW(window, GWLP_USERDATA);
        if (message == WM_NCCREATE) {
            self = (Osd*)((CREATESTRUCTW*)second)->lpCreateParams;
            SetWindowLongPtrW(window, GWLP_USERDATA, (LONG_PTR)self);
        }
        if (!self) return DefWindowProcW(window, message, first, second);
        switch (message) {
            case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
            case WM_NCHITTEST: return HTTRANSPARENT;
            case WM_ERASEBKGND: return 1;
            case WM_PAINT: {
                PAINTSTRUCT painting;
                BeginPaint(window, &painting);
                self->paint();
                EndPaint(window, &painting);
                return 0;
            }
            case WM_TIMER:
                if (first == HoldTimer) {
                    self->hide();
                    return 0;
                }
                if (first == FrameTimer) {
                    self->frames_.ack();
                    double now = vsync::nowMs();
                    float dt = (float)std::clamp((now - self->last_) / 1000.0, 0.0, .05);
                    self->last_ = now;
                    bool moving = motion::popupStep(self->open_, !self->closing_, dt, reducedMotion());
                    self->place();
                    if (self->closing_ && self->open_ <= 0.f) {
                        ShowWindow(window, SW_HIDE);
                        self->closing_ = false;
                        self->target_.drop(); // nothing kept while hidden
                    }
                    if (!moving) self->frames_.enable(false);
                    return 0;
                }
                break;
        }
        return DefWindowProcW(window, message, first, second);
    }
};
} // namespace ui
