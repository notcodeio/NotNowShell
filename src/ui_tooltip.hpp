#pragma once
// Shellarchy tooltip: a small Direct2D card that fades in after a short hover delay, replacing the system tooltip
// control. One instance per owner window. `hover()` is called on every mouse move with the same target and is cheap;
// `leave()` hides the card (fade-out). Mouse input passes through it.
#include "ui_kit.hpp"
#include "vsync.hpp"

namespace ui {
enum class TipSide { Below, Above, Right, Left };
class Tooltip {
  public:
    // A timed status label, anchored to its owner; no hover, activation or animation.
    void notice(render::Device& device, const Style& style, const std::wstring& text, const RECT& anchor, TipSide side, UINT ms) {
        hideNow();
        muted_ = false; device_=&device; style_=style; text_=text; anchor_=anchor; side_=side;
        if (!ensure()) return;
        pending_=false; want_=visible_=true; shown_=1.f;
        KillTimer(window_, DelayTimer); KillTimer(window_, PollTimer); frames_.enable(false);
        place(); ShowWindow(window_,SW_SHOWNOACTIVATE); InvalidateRect(window_,nullptr,FALSE);
        SetTimer(window_,4,ms,nullptr);
    }
    // `anchor` is the hovered element in screen pixels; the card opens on `side` of it, centred, kept on the monitor.
    void hover(render::Device& device, const Style& style, const std::wstring& text, const RECT& anchor, TipSide side) {
        if (text.empty()) {
            leave();
            return;
        }
        device_ = &device;
        style_ = style;
        if (muted_) { // a click hid the card: it stays hidden while the pointer rests on the same target
            if (text == mutedText_ && EqualRect(&anchor, &mutedAnchor_)) return;
            muted_ = false;
        }
        bool same = text == text_ && EqualRect(&anchor, &anchor_) && side == side_;
        if (same && (want_ || pending_)) return;
        text_ = text;
        anchor_ = anchor;
        side_ = side;
        if (visible_) { // already open: follow the pointer to the new target at once
            place();
            want_ = true;
            wake();
            return;
        }
        auto card = ensure();
        if (!card) return;
        pending_ = true;
        SetTimer(card, DelayTimer, delayMs_, nullptr);
    }
    void leave() {
        muted_ = false;
        fold();
    }
    void fold() {
        pending_ = false;
        want_ = false;
        if (window_) {
            KillTimer(window_, DelayTimer);
            if (visible_) wake();
        }
        text_.clear();
        anchor_ = {};
    }
    // Hides the card at once, without the fade (a click opened something that must not sit under it).
    void hideNow() {
        if (!text_.empty()) {
            mutedText_ = text_;
            mutedAnchor_ = anchor_;
            muted_ = true;
        }
        fold();
        if (window_ && visible_) {
            frames_.enable(false);
            KillTimer(window_, PollTimer);
            ShowWindow(window_, SW_HIDE);
            backdrop_.hide();
            visible_ = false;
            shown_ = 0.f;
        }
    }
    void destroy() {
        frames_.stop();
        if (window_) {
            surface_.detach();
            backdrop_.destroy();
            SetWindowLongPtrW(window_, GWLP_USERDATA, 0);
            DestroyWindow(window_);
            if (--liveCards() == 0) UnregisterClassW(L"Shellarchy.Tooltip", classInstance());
        }
        window_ = nullptr;
        visible_ = want_ = pending_ = false;
    }
    ~Tooltip() { destroy(); }

  private:
    static constexpr UINT_PTR DelayTimer = 1, AnimTimer = 2, PollTimer = 3;
    bool muted_ = false;
    std::wstring mutedText_;
    RECT mutedAnchor_{};
    render::Device* device_ = nullptr;
    Style style_;
    render::Surface surface_;
    HWND window_ = nullptr;
    std::wstring text_;
    RECT anchor_{};
    TipSide side_ = TipSide::Below;
    bool want_ = false, pending_ = false, visible_ = false;
    float shown_ = 0.f;
    double last_ = 0;
    vsync::Pump frames_; // fade ticks at the display refresh rate
    glass::Backdrop backdrop_; // blur behind the card while Style::glass is on
    int delayMs_ = 300, margin_ = 0, textWidth_ = 0;
    void wake() {
        last_ = vsync::nowMs();
        if (!frames_.running()) frames_.start(window_, WM_TIMER, AnimTimer);
        frames_.enable(true);
    }
    static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
        auto* self = (Tooltip*)GetWindowLongPtrW(w, GWLP_USERDATA);
        if (!self) return DefWindowProcW(w, m, a, b);
        switch (m) {
            case WM_NCHITTEST: return HTTRANSPARENT;
            case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
            case WM_ERASEBKGND: return 1;
            case WM_PAINT: {
                PAINTSTRUCT ps;
                BeginPaint(w, &ps);
                self->paint();
                EndPaint(w, &ps);
                return 0;
            }
            case WM_TIMER:
                if (a==4) { KillTimer(w,4); self->hideNow(); return 0; }
                if (a == DelayTimer) {
                    KillTimer(w, DelayTimer);
                    if (self->pending_) {
                        self->pending_ = false;
                        self->want_ = true;
                        self->visible_ = true;
                        self->place();
                        ShowWindow(w, SW_SHOWNOACTIVATE);
                        SetTimer(w, PollTimer, 40, nullptr);
                        self->wake();
                    }
                } else if (a == PollTimer) { // a pressed mouse button means the user is acting: the card gets out of the way
                    bool pressed = ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000) != 0;
                    if (!self->visible_)
                        KillTimer(w, PollTimer);
                    else if (pressed)
                        self->hideNow();
                } else if (a == AnimTimer) {
                    self->frames_.ack();
                    double now = vsync::nowMs();
                    float dt = (float)std::min((now - self->last_) / 1000.0, .05);
                    self->last_ = now;
                    bool moving = approach(self->shown_, self->want_ ? 1.f : 0.f, dt, self->want_ ? time::Open : time::Hover);
                    InvalidateRect(w, nullptr, FALSE);
                    if (!moving) {
                        self->frames_.enable(false);
                        if (!self->want_) {
                            ShowWindow(w, SW_HIDE);
                            self->backdrop_.hide();
                            self->visible_ = false;
                        }
                    }
                }
                return 0;
        }
        return DefWindowProcW(w, m, a, b);
    }
    // The window class belongs to the module that holds this `proc`, not to the exe: a class registered under the exe's
    // instance is shared by name with every module of the process, so the tooltip of the module that registered it
    // first (the tray) answered for the panel's too, and the panel's window kept calling into tray.dll after it was
    // unloaded (crash dumps of 19-21.10.2026). Each module registers its own class and takes it back with its last card.
    static HINSTANCE classInstance() {
        HMODULE module = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&proc), &module);
        return module;
    }
    static int& liveCards() {
        static int count = 0; // cards of this module that exist now
        return count;
    }
    HWND ensure() {
        if (window_) return window_;
        auto instance = classInstance();
        if (!instance) return nullptr;
        WNDCLASSW wc{};
        wc.lpfnWndProc = proc;
        wc.hInstance = instance;
        wc.lpszClassName = L"Shellarchy.Tooltip";
        if (!RegisterClassW(&wc)) {
            WNDCLASSW existing{};
            if (!GetClassInfoW(instance, wc.lpszClassName, &existing) || existing.lpfnWndProc != proc) return nullptr;
        }
        window_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP,
                                  L"Shellarchy.Tooltip", L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, instance, nullptr);
        if (window_) {
            ++liveCards();
            SetWindowLongPtrW(window_, GWLP_USERDATA, (LONG_PTR)this);
        } else if (!liveCards())
            UnregisterClassW(L"Shellarchy.Tooltip", instance);
        return window_;
    }
    // Sizes the window around the text and puts it beside the anchor.
    void place() {
        if (!ensure() || !device_ || !device_->factories()) return;
        float s = style_.s;
        margin_ = (int)(8 * s + .5f);
        textWidth_ = (int)(measure(device_->write, text_, style_.face, font::Caption * s) + .5f);
        int cardW = textWidth_ + (int)(2 * space::Medium * s), cardH = (int)(28 * s + .5f);
        int gap = (int)(6 * s + .5f);
        POINT center{(anchor_.left + anchor_.right) / 2, (anchor_.top + anchor_.bottom) / 2};
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(MonitorFromPoint(center, MONITOR_DEFAULTTONEAREST), &mi);
        int x = center.x - cardW / 2, y = center.y - cardH / 2;
        if (side_ == TipSide::Below) y = anchor_.bottom + gap;
        if (side_ == TipSide::Above) y = anchor_.top - gap - cardH;
        if (side_ == TipSide::Right) x = anchor_.right + gap;
        if (side_ == TipSide::Left) x = anchor_.left - gap - cardW;
        x = std::clamp(x, (int)mi.rcMonitor.left + 4, std::max((int)mi.rcMonitor.left + 4, (int)mi.rcMonitor.right - cardW - 4));
        y = std::clamp(y, (int)mi.rcMonitor.top + 4, std::max((int)mi.rcMonitor.top + 4, (int)mi.rcMonitor.bottom - cardH - 4));
        SetWindowPos(window_, HWND_TOPMOST, x - margin_, y - margin_, cardW + 2 * margin_, cardH + 2 * margin_,
                     SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        if (!surface_.ok()) surface_.attach(*device_, window_);
        InvalidateRect(window_, nullptr, FALSE);
    }
    void paint() {
        if (!device_ || !surface_.ok()) return;
        auto dc = surface_.begin();
        if (!dc) return;
        Canvas c{dc, device_->write, style_};
        RECT r;
        GetClientRect(window_, &r);
        float s = style_.s, shown = ease(shown_);
        auto card = D2D1::RectF((float)margin_, (float)margin_, (float)(r.right - margin_), (float)(r.bottom - margin_));
        dc->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                             D2D1::IdentityMatrix(), shown),
                      nullptr);
        if (style_.glass) {
            if (shown > .5f && want_) {
                RECT frame{};
                GetWindowRect(window_, &frame);
                backdrop_.place(window_, RECT{frame.left + (LONG)card.left, frame.top + (LONG)card.top, frame.left + (LONG)card.right, frame.top + (LONG)card.bottom},
                                !skin::isLight(style_.bg));
            } else
                backdrop_.hide();
            glass::decorate(dc, card, glass::Radius * s, style_.bg, s, .22f);
        } else {
            c.fill(card, radius::Button, render::color(style_.bg, skin::cardAlpha(style_.popupOpacity)));
            c.stroke(card, radius::Button, c.fg(alpha::Border));
        }
        RECT text{(LONG)card.left, (LONG)card.top, (LONG)card.right, (LONG)card.bottom};
        c.text(text_, text, font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.9f), DWRITE_TEXT_ALIGNMENT_CENTER);
        (void)s;
        dc->PopLayer();
        surface_.end();
    }
};
} // namespace ui
