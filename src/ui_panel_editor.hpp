#pragma once
// The card beside the panel while its bar is edited: sliders for the height, the length and the corners, a choice of where a
// short panel sits, a chip per part of the bar (show or hide), and Undo / Reset / Cancel / Done. It only shows and changes numbers:
// the panel owns the draft and passes the changes through `Actions` (a drag of a slider is one undo step: `first` marks its
// first change). The card opens with a short fade and slide like every popup of the app, hover and press follow the UI kit.
#include "ui_kit.hpp"
#include "ui_slider.hpp"
#include "ui_tooltip.hpp" // TipSide
#include "vsync.hpp"
#include <dwmapi.h>
#include <string>
#include <vector>

namespace ui {
class PanelEditorCard {
  public:
    static constexpr int PartCount = 6;
    struct Values {
        int height = 44;           // 28..90 px
        bool content = false;      // the length follows the content
        int percent = 100;         // 30..100 % of the edge
        int align = 1;             // 0 start, 1 middle, 2 end
        int edge = 0;              // the screen edge: 0 top, 1 bottom, 2 left, 3 right
        int radius = 8;            // 0..100
        unsigned hidden = 0;       // bit per part: not shown on the bar
        bool canUndo = false;
        std::wstring parts[PartCount];
    };
    struct Actions {
        void (*height)(int value, bool first) = nullptr;
        void (*length)(bool content, int percent, bool first) = nullptr;
        void (*align)(int value) = nullptr;
        void (*edge)(int value) = nullptr;
        void (*radius)(int value, bool first) = nullptr;
        void (*togglePart)(int part) = nullptr;
        void (*undo)() = nullptr;
        void (*reset)() = nullptr;
        void (*cancel)() = nullptr;
        void (*done)() = nullptr;
    };
    // `bar`: the panel bar in screen pixels when the editing started; the card stands on `side` of it at a fixed distance (the
    // bar grows and shrinks while the height slider moves, the card must not run away from the pointer).
    void show(render::Device& device, const Style& style, const Values& values, const RECT& bar, TipSide side, const Actions& actions) {
        device_ = &device;
        style_ = style;
        actions_ = actions;
        values_ = values;
        if (!ensure()) return;
        bar_ = bar;
        side_ = side;
        build();
        want_ = true;
        if (!visible_) {
            visible_ = true;
            open_ = 0.f;
            SetLayeredWindowAttributes(window_, 0, 0, LWA_ALPHA);
            COLORREF border = blend(style_.bg, style_.fg, (int)(alpha::Border * 100));
            if (style_.glass) glass::noBorder(window_); else DwmSetWindowAttribute(window_, 34, &border, sizeof(border));
            SetWindowPos(window_, HWND_TOPMOST, rest_.left, rest_.top + offsetFor(open_), rest_.right - rest_.left, rest_.bottom - rest_.top,
                         SWP_NOACTIVATE | SWP_SHOWWINDOW);
        }
        InvalidateRect(window_, nullptr, FALSE);
        wake();
    }
    // The panel changed the draft (undo, reset, the keyboard, another slider): follow it.
    void update(const Values& values) {
        if (!window_ || !visible_) return;
        values_ = values;
        InvalidateRect(window_, nullptr, FALSE);
    }
    void hide(bool now = false) {
        if (!window_ || !visible_) return;
        want_ = false;
        drag_ = -1;
        if (GetCapture() == window_) ReleaseCapture();
        if (now || reducedMotion()) {
            visible_ = false;
            open_ = 0.f;
            frames_.enable(false);
            ShowWindow(window_, SW_HIDE);
            return;
        }
        wake();
    }
    bool visible() const { return visible_ && want_; }
    HWND window() const { return window_; }
    void destroy() {
        frames_.stop();
        if (window_) {
            target_.drop();
            SetWindowLongPtrW(window_, GWLP_USERDATA, 0);
            DestroyWindow(window_);
            if (--live() == 0) UnregisterClassW(L"NotNow.PanelEditor", classInstance());
        }
        window_ = nullptr;
        visible_ = want_ = false;
    }
    ~PanelEditorCard() { destroy(); }

  private:
    enum Role { SliderHeight, SliderLength, SliderRadius, FitContent, Edge, Place, Part, BtnUndo, BtnReset, BtnCancel, BtnDone };
    struct Ctl {
        Role kind;
        int index = 0;      // Edge: 0..3, Place: 0..2, Part: 0..5
        RECT box{};         // the clickable area
        RECT track{};       // sliders: the line itself
        RECT label{}, value{};
        float hot = 0.f, pressed = 0.f;
        SliderState slider;
    };
    static constexpr UINT_PTR AnimTimer = 2;
    render::Device* device_ = nullptr;
    Style style_;
    Values values_;
    Actions actions_;
    render::HwndTarget target_;
    HWND window_ = nullptr;
    RECT bar_{}, rest_{};
    RECT titleBox_{}, hintBox_{}, edgeLabel_{}, placeLabel_{}, partsLabel_{};
    TipSide side_ = TipSide::Below;
    std::vector<Ctl> ctls_;
    bool want_ = false, visible_ = false;
    int hover_ = -1, down_ = -1, drag_ = -1;
    bool dragFirst_ = true;
    float open_ = 0.f;
    double last_ = 0;
    vsync::Pump frames_;
    static int& live() { static int count = 0; return count; }
    static HINSTANCE classInstance() {
        HMODULE module = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&classInstance, &module);
        return module;
    }
    bool ensure() {
        if (window_) return true;
        auto instance = classInstance();
        WNDCLASSW wc{};
        wc.lpfnWndProc = proc;
        wc.hInstance = instance;
        wc.lpszClassName = L"NotNow.PanelEditor";
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
        window_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_LAYERED, wc.lpszClassName, L"", WS_POPUP, 0, 0, 10, 10,
                                  nullptr, nullptr, instance, nullptr);
        if (!window_) return false;
        ++live();
        SetWindowLongPtrW(window_, GWLP_USERDATA, (LONG_PTR)this);
        target_.software = true;
        DWORD corner = 2;
        DwmSetWindowAttribute(window_, 33, &corner, sizeof(corner));
        return true;
    }
    void wake() {
        last_ = vsync::nowMs();
        if (!frames_.running()) frames_.start(window_, WM_TIMER, AnimTimer);
        frames_.enable(true);
    }
    int offsetFor(float shown) const {
        float off = popupOffset(motion::ease(shown), style_.s);
        return (int)((side_ == TipSide::Above || side_ == TipSide::Left) ? off : -off);
    }
    // ---- layout (in pixels, from dp) ----
    void build() {
        float s = style_.s;
        auto D = [&](float dp) { return (int)(dp * s + .5f); };
        int width = D(340), pad = D(16), inner = width - 2 * pad;
        ctls_.clear();
        int y = pad;
        titleBox_ = {pad, y, width - pad, y + D(24)};
        y += D(26);
        hintBox_ = {pad, y, width - pad, y + D(34)};
        y += D(40);
        auto addSlider = [&](Role kind) {
            Ctl c{kind};
            c.label = {pad, y, pad + inner * 2 / 3, y + D(20)};
            c.value = {pad + inner / 2, y, width - pad, y + D(20)};
            y += D(22);
            c.track = {pad, y + D(8), width - pad, y + D(14)};
            c.box = {pad - D(6), y, width - pad + D(6), y + D(22)};
            y += D(26);
            ctls_.push_back(c);
        };
        addSlider(SliderHeight);
        addSlider(SliderLength);
        {   // the length can also follow the content: a chip under its slider
            Ctl c{FitContent};
            c.box = {pad, y, pad + D(150), y + D(28)};
            y += D(36);
            ctls_.push_back(c);
        }
        addSlider(SliderRadius);
        edgeLabel_ = {pad, y, width - pad, y + D(20)};
        y += D(22);
        {
            int gap = D(6), each = (inner - 3 * gap) / 4;
            for (int i = 0; i < 4; ++i) {
                Ctl c{Edge, i};
                c.box = {pad + i * (each + gap), y, pad + i * (each + gap) + each, y + D(30)};
                ctls_.push_back(c);
            }
            y += D(40);
        }
        placeLabel_ = {pad, y, width - pad, y + D(20)};
        y += D(22);
        {
            int gap = D(8), each = (inner - 2 * gap) / 3;
            for (int i = 0; i < 3; ++i) {
                Ctl c{Place, i};
                c.box = {pad + i * (each + gap), y, pad + i * (each + gap) + each, y + D(30)};
                ctls_.push_back(c);
            }
            y += D(40);
        }
        partsLabel_ = {pad, y, width - pad, y + D(20)};
        y += D(22);
        {
            int gap = D(8), each = (inner - 2 * gap) / 3;
            for (int i = 0; i < PartCount; ++i) {
                Ctl c{Part, i};
                int col = i % 3, row = i / 3;
                c.box = {pad + col * (each + gap), y + row * D(38), pad + col * (each + gap) + each, y + row * D(38) + D(30)};
                ctls_.push_back(c);
            }
            y += D(38) * 2 + D(6);
        }
        {
            int gap = D(8), each = (inner - 3 * gap) / 4;
            Role kinds[4] = {BtnUndo, BtnReset, BtnCancel, BtnDone};
            for (int i = 0; i < 4; ++i) {
                Ctl c{kinds[i]};
                c.box = {pad + i * (each + gap), y, pad + i * (each + gap) + each, y + D(34)};
                ctls_.push_back(c);
            }
            y += D(34);
        }
        int height = y + pad;
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(MonitorFromRect(&bar_, MONITOR_DEFAULTTONEAREST), &mi);
        // a fixed distance from the edge the bar lives on, as far as the thickest bar reaches
        int reach = D(90 + 26);
        int cx = (bar_.left + bar_.right) / 2, cy = (bar_.top + bar_.bottom) / 2;
        int x = cx - width / 2, top = cy - height / 2;
        switch (side_) {
            case TipSide::Below: top = mi.rcMonitor.top + reach; break;
            case TipSide::Above: top = mi.rcMonitor.bottom - reach - height; break;
            case TipSide::Right: x = mi.rcMonitor.left + reach; break;
            case TipSide::Left: x = mi.rcMonitor.right - reach - width; break;
        }
        int m = D(8);
        x = std::clamp(x, (int)mi.rcWork.left + m, std::max((int)mi.rcWork.left + m, (int)mi.rcWork.right - width - m));
        top = std::clamp(top, (int)mi.rcWork.top + m, std::max((int)mi.rcWork.top + m, (int)mi.rcWork.bottom - height - m));
        rest_ = {x, top, x + width, top + height};
    }
    static float sliderValue(const Values& v, Role kind) {
        if (kind == SliderHeight) return (v.height - 28) / 62.f;
        if (kind == SliderLength) return (v.percent - 30) / 70.f;
        return radiusStep(v) / 4.f;
    }
    // Corners have five steps (owner, 5.11.2026). A radius above half the bar thickness changes nothing (the bar is a
    // capsule already), so the steps are quarters of that half: square, 1/4, 1/2, 3/4, capsule (stored as 100, which
    // stays a capsule when the panel gets thicker).
    static int radiusFor(const Values& v, int step) {
        if (step <= 0) return 0;
        if (step >= 4) return 100;
        return std::max(1, (v.height * step + 4) / 8);
    }
    static int radiusStep(const Values& v) {
        if (v.radius <= 0) return 0;
        if (v.radius * 2 >= v.height) return 4;
        int best = 1;
        for (int k = 2; k <= 3; ++k)
            if (std::abs(radiusFor(v, k) - v.radius) < std::abs(radiusFor(v, best) - v.radius)) best = k;
        return best;
    }
    std::wstring valueText(Role kind) const {
        if (kind == SliderHeight) return std::to_wstring(values_.height) + L" px";
        if (kind == SliderLength) return values_.content ? tr::pick(L"Fits the content", L"По содержимому") : values_.percent >= 100 ? tr::pick(L"Whole edge", L"Весь край") : std::to_wstring(values_.percent) + L" %";
        switch (radiusStep(values_)) {
            case 0: return tr::pick(L"Square", L"Прямые");
            case 1: return tr::pick(L"Slight", L"Чуть-чуть");
            case 2: return tr::pick(L"Soft", L"Мягкие");
            case 3: return tr::pick(L"Round", L"Сильные");
            default: return tr::pick(L"Capsule", L"Капсула");
        }
    }
    std::wstring sliderName(Role kind) const {
        if (kind == SliderHeight) return tr::pick(L"Thickness", L"Толщина");
        if (kind == SliderLength) return tr::pick(L"Length", L"Длина");
        return tr::pick(L"Corners", L"Скругление");
    }
    int ctlAt(POINT p) const {
        for (int i = (int)ctls_.size() - 1; i >= 0; --i)
            if (PtInRect(&ctls_[i].box, p)) return i;
        return -1;
    }
    bool enabled(const Ctl& c) const {
        if (c.kind == SliderLength) return !values_.content;
        if (c.kind == BtnUndo) return values_.canUndo;
        if (c.kind == Place) return values_.content || values_.percent < 100;
        return true;
    }
    // ---- drawing ----
    void paint() {
        RECT client{};
        GetClientRect(window_, &client);
        auto context = target_.begin(*device_, window_);
        if (!context) return;
        Canvas c{context, device_->write, style_};
        context->Clear(render::color(style_.bg));
        if (style_.glass) glass::decorate(context, D2D1::RectF(0, 0, (float)client.right, (float)client.bottom), glass::Radius * style_.s, style_.bg, style_.s, 0.f);
        c.text(tr::pick(L"Edit the panel", L"Редактор панели"), titleBox_, font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg());
        c.paragraph(tr::pick(L"Drag the parts on the bar to change their order. Nothing is saved until you press Done.",
                             L"Перетаскивайте части панели, чтобы менять порядок. Пока вы не нажали «Готово», ничего не сохраняется."),
                    hintBox_, font::Caption, c.fg(.62f));
        c.text(tr::pick(L"Side of the screen", L"Сторона экрана"), edgeLabel_, font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.7f));
        c.text(tr::pick(L"Where a shorter panel sits", L"Где стоит короткая панель"), placeLabel_, font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.7f));
        c.text(tr::pick(L"Parts of the bar: click to show or hide", L"Части панели: нажмите, чтобы показать или скрыть"), partsLabel_, font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.7f));
        for (int i = 0; i < (int)ctls_.size(); ++i) {
            auto& t = ctls_[i];
            bool on = enabled(t);
            switch (t.kind) {
                case SliderHeight: case SliderLength: case SliderRadius: {
                    float opacity = on ? 1.f : alpha::TextDim;
                    c.text(sliderName(t.kind), t.label, font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.9f * opacity));
                    c.text(valueText(t.kind), t.value, font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.accent(opacity), DWRITE_TEXT_ALIGNMENT_TRAILING);
                    SliderState state = t.slider;
                    state.disabled = !on;
                    float shown = sliderValue(values_, t.kind);
                    // the track is thin; the thumb is drawn on the same line
                    slider(c, render::rect(t.track), std::clamp(shown, 0.f, 1.f), state);
                    break;
                }
                case FitContent: case Edge: case Place: case Part: {
                    bool selected = t.kind == FitContent ? values_.content : t.kind == Edge ? values_.edge == t.index
                                    : t.kind == Place ? values_.align == t.index : !(values_.hidden & (1u << t.index));
                    float lit = on ? 1.f : alpha::TextDim;
                    auto box = render::rect(t.box);
                    c.fill(box, radius::Button, selected ? c.accent(.20f * lit) : c.fg((.06f + alpha::Hover * t.hot) * lit));
                    c.stroke(box, radius::Button, selected ? c.accent(.75f * lit) : c.fg(.14f * lit));
                    static const wchar_t* edgesEn[4] = {L"Top", L"Bottom", L"Left", L"Right"};
                    static const wchar_t* edgesRu[4] = {L"Сверху", L"Снизу", L"Слева", L"Справа"};
                    std::wstring label = t.kind == FitContent ? tr::pick(L"Fit to the content", L"По размеру содержимого")
                                         : t.kind == Edge ? tr::pick(edgesEn[t.index], edgesRu[t.index])
                                         : t.kind == Place ? (t.index == 0 ? tr::pick(L"Start", L"Начало") : t.index == 1 ? tr::pick(L"Middle", L"Центр") : tr::pick(L"End", L"Конец"))
                                                           : values_.parts[t.index];
                    c.text(label, t.box, font::Caption, selected ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                           selected ? c.fg(lit) : c.fg(.62f * lit), DWRITE_TEXT_ALIGNMENT_CENTER);
                    break;
                }
                default: {
                    State state;
                    state.hot = t.hot;
                    state.pressed = t.pressed;
                    state.disabled = !on;
                    std::wstring label = t.kind == BtnUndo ? tr::pick(L"Undo", L"Шаг назад") : t.kind == BtnReset ? tr::pick(L"Reset", L"Сброс")
                                         : t.kind == BtnCancel ? tr::pick(L"Cancel", L"Отмена") : tr::pick(L"Done", L"Готово");
                    button(c, render::rect(t.box), label, t.kind == BtnDone ? Kind::Primary : Kind::Normal, state);
                    break;
                }
            }
        }
        target_.end();
    }
    void step() {
        double now = vsync::nowMs();
        float dt = (float)std::min((now - last_) / 1000.0, .05);
        last_ = now;
        bool reduced = reducedMotion(), moving = motion::popupStep(open_, want_, dt, reduced);
        for (int i = 0; i < (int)ctls_.size(); ++i) {
            auto& t = ctls_[i];
            bool over = hover_ == i && enabled(t), held = down_ == i && enabled(t);
            moving |= approach(t.hot, over ? 1.f : 0.f, dt, time::Hover);
            moving |= approach(t.pressed, held ? 1.f : 0.f, dt, time::Press);
            if (t.kind <= SliderRadius) moving |= t.slider.animate(dt, over || drag_ == i, drag_ == i);
        }
        float eased = motion::ease(open_);
        SetLayeredWindowAttributes(window_, 0, (BYTE)(255 * eased), LWA_ALPHA);
        SetWindowPos(window_, nullptr, rest_.left, rest_.top + offsetFor(open_), 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        InvalidateRect(window_, nullptr, FALSE);
        if (!want_ && open_ <= 0.f) {
            visible_ = false;
            ShowWindow(window_, SW_HIDE);
            frames_.enable(false);
            return;
        }
        if (!moving) frames_.enable(false);
    }
    // ---- input ----
    void sliderTo(int index, LONG x) {
        auto& t = ctls_[index];
        float v = std::clamp((float)(x - t.track.left) / std::max(1L, t.track.right - t.track.left), 0.f, 1.f);
        bool first = dragFirst_;
        dragFirst_ = false;
        if (t.kind == SliderHeight) {
            int value = 28 + (int)(v * 62.f + .5f);
            if (value != values_.height) { values_.height = value; if (actions_.height) actions_.height(value, first); else dragFirst_ = first; }
            else dragFirst_ = first;
        } else if (t.kind == SliderLength) {
            int value = 30 + (int)(v * 70.f + .5f);
            if (value != values_.percent) { values_.percent = value; if (actions_.length) actions_.length(false, value, first); else dragFirst_ = first; }
            else dragFirst_ = first;
        } else {
            int value = radiusFor(values_, (int)(v * 4.f + .5f));
            if (value != values_.radius) { values_.radius = value; if (actions_.radius) actions_.radius(value, first); else dragFirst_ = first; }
            else dragFirst_ = first;
        }
        wake();
    }
    void click(int index) {
        auto& t = ctls_[index];
        if (!enabled(t)) return;
        switch (t.kind) {
            case FitContent:
                values_.content = !values_.content;
                if (actions_.length) actions_.length(values_.content, values_.percent, true);
                break;
            case Edge:
                if (actions_.edge) actions_.edge(t.index);
                break;
            case Place:
                if (actions_.align) actions_.align(t.index);
                break;
            case Part:
                if (actions_.togglePart) actions_.togglePart(t.index);
                break;
            case BtnUndo: if (actions_.undo) actions_.undo(); break;
            case BtnReset: if (actions_.reset) actions_.reset(); break;
            case BtnCancel: if (actions_.cancel) actions_.cancel(); break;
            case BtnDone: if (actions_.done) actions_.done(); break;
            default: break;
        }
        wake();
    }
    static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
        auto* self = (PanelEditorCard*)GetWindowLongPtrW(w, GWLP_USERDATA);
        if (!self) return DefWindowProcW(w, m, a, b);
        switch (m) {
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
                if (a == AnimTimer) {
                    self->frames_.ack();
                    self->step();
                }
                return 0;
            case WM_MOUSEMOVE: {
                POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
                if (self->drag_ >= 0) {
                    self->sliderTo(self->drag_, p.x);
                    return 0;
                }
                int index = self->ctlAt(p);
                if (index != self->hover_) {
                    self->hover_ = index;
                    self->wake();
                }
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
                TrackMouseEvent(&track);
                return 0;
            }
            case WM_MOUSELEAVE:
                if (self->drag_ < 0) { self->hover_ = -1; self->wake(); }
                return 0;
            case WM_LBUTTONDOWN: {
                POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
                int index = self->ctlAt(p);
                self->down_ = index;
                if (index >= 0 && self->ctls_[index].kind <= SliderRadius && self->enabled(self->ctls_[index])) {
                    self->drag_ = index;
                    self->dragFirst_ = true;
                    SetCapture(w);
                    self->sliderTo(index, p.x);
                }
                self->wake();
                return 0;
            }
            case WM_LBUTTONUP: {
                POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
                int down = self->down_;
                self->down_ = -1;
                if (self->drag_ >= 0) {
                    self->drag_ = -1;
                    if (GetCapture() == w) ReleaseCapture();
                    self->wake();
                    return 0;
                }
                if (down >= 0 && self->ctlAt(p) == down) self->click(down);
                self->wake();
                return 0;
            }
            case WM_CAPTURECHANGED:
                self->drag_ = -1;
                self->down_ = -1;
                return 0;
        }
        return DefWindowProcW(w, m, a, b);
    }
};
} // namespace ui
