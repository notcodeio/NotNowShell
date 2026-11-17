#pragma once
// NotNow Shell interface kit: design tokens and Direct2D elements shared by every window of the shell
// (settings, system controls, mixer, popup menu). The values are the ones the first windows used,
// so moving a window onto the kit does not change how it looks. Colours come from `[appearance]`.
#include "motion.hpp"
#include "render.hpp"
#include "glass.hpp"
#include "vsync.hpp"
#include <commctrl.h>

namespace ui {
// ---- Tokens ---------------------------------------------------------------------------------------------------
// Sizes are in device-independent pixels at 96 dpi; multiply by Style::s (done once per window).
namespace radius {
// Every theme but clarity: ONE corner radius for every card, button, field, row, chip and popup (Windows 11 rounds
// windows by 8 px too). Clarity grades them (cards 14, tiles 10, buttons 8, fields 7, rows and chips 6) unless glass is
// on: the acrylic backdrop is cut by DWM with 8 px corners. Set once per module by `follow()` (Style::init calls it), so
// these are per-DLL variables, not constants.
inline float Base = glass::Radius, Card = Base, Button = Base, Field = Base, Row = Base, Chip = Base;
constexpr float Check = 5;            // a check box is 16 px: Base would make it a circle
constexpr float Window = glass::Radius; // a frame hugging a top-level window: Windows 11 rounds those by 8 px
// `base`: `[appearance] cornerRadius` (0-16, 13.11.2026; 8 = as Windows 11 rounds windows). Clarity's grades scale with it.
inline void use(bool graded, float base = glass::Radius) {
    float k = base / glass::Radius;
    if (graded) {
        Base = 10 * k, Card = 14 * k, Button = 8 * k, Field = 7 * k, Row = 6 * k, Chip = 6 * k;
    } else
        Base = Card = Button = Field = Row = Chip = base;
}
// Liquid (clarity with glass on, owner 13.11.2026): the top-level windows keep the 8 px DWM cuts the blur with, but
// everything drawn inside them (islands, tiles, tray cards, menu rows, fields) gets the large soft corners of Apple's
// glass. `base` (`cornerRadius`, 8 by default) still scales them, so the look stays editable.
inline void useLiquid(float base) {
    float k = base / glass::Radius;
    Base = 14 * k, Card = 22 * k, Button = 12 * k, Field = 12 * k, Row = 10 * k, Chip = 10 * k;
}
// The corners Windows gives our own top-level windows to match: none for square cards, small ones for 1-5 px.
inline DWORD windowCorners() { return Base <= 0 ? 1u /* DWMWCP_DONOTROUND */ : Base <= 5 ? 3u /* DWMWCP_ROUNDSMALL */ : 2u /* DWMWCP_ROUND */; }
}
namespace space {
constexpr float Tiny = 4, Small = 8, Medium = 12, Large = 16;
}
namespace font {
// Base sizes in DIP, times `[appearance] textScale` (85-130 %): per-module variables like the radii, set by `follow()`.
constexpr float TitleBase = 14, TextBase = 14, ParagraphBase = 13, CaptionBase = 12, SmallBase = 12, LabelBase = 11.5f, HeadingBase = 15,
                DisplayBase = 22; // Display: the one large title (first-run wizard, guide), SemiBold
inline float Title = TitleBase, Text = TextBase, Paragraph = ParagraphBase, Caption = CaptionBase, Small = SmallBase, Label = LabelBase, Heading = HeadingBase, Display = DisplayBase;
inline float Percent = 100;
inline float scaled(float dip) { return dip * Percent / 100.f; } // for windows that draw with literal sizes (Files)
inline void use(int percent) {
    Percent = (float)percent;
    float k = percent / 100.f;
    Title = TitleBase * k, Text = TextBase * k, Paragraph = ParagraphBase * k, Caption = CaptionBase * k, Small = SmallBase * k, Label = LabelBase * k, Heading = HeadingBase * k, Display = DisplayBase * k;
}
}
namespace density {
// `[appearance] density=compact|normal|roomy`: the height of list rows (launcher results, settings, menus, clipboard, Files).
inline float Rows = 1.f;
inline void use(const std::wstring& name) { Rows = name == L"compact" ? .86f : name == L"roomy" ? 1.14f : 1.f; }
inline int rows(int dip) { return (int)(dip * Rows + .5f); }
}
namespace alpha { // fractions of the foreground colour
constexpr float Border = .10f, FieldBorder = .14f, CheckBorder = .30f, CheckBorderHot = .55f, TextDim = .72f, Hint = .72f,
                Hover = .10f, Selection = .12f;
constexpr float Press = motion::PressDark; // black layer over a held element (at full press)
constexpr float OnAccent = .22f, OnAccentTile = .28f; // white veils on an accent fill: a hovered button (.22), the icon tile of the selected row (.28)
}
namespace press { // the one press rule: a held element shrinks by Scale (of its smaller side) and darkens by alpha::Press
constexpr float Scale = motion::PressScale;
}
namespace time { // seconds; the three speeds every window shares (fast = hover, base = open, slow = large moves)
// References, not copies: `[appearance] motionSpeed` changes motion::Fast/Base/Slow when the module reads its settings.
inline const float &Fast = motion::Fast, &Base = motion::Base, &Slow = motion::Slow;
inline const float &Hover = motion::Fast, &Open = motion::Open, &Close = motion::Close; // every window opens in Open and closes in Close
constexpr float Press = motion::PressTime;
}
namespace popuprule { // one rule for every popup (menu, tooltip, flyouts, launcher, tray drawer): fade plus a slide towards its edge
constexpr float Slide = motion::Slide; // px at 96 dpi
}
// System settings the whole kit follows: "Show animations in Windows" off (reduced motion) and high contrast themes.
inline bool reducedMotion() { return motion::reducedMotion(); }
// Time-stamped popups (flyout processes): visible amount 0..1, whether the window can go, and the slide in pixels. With
// reduced motion a popup is simply there or gone.
inline float popupVisible(double openedAt, double closingAt, bool closing, double now) {
    if (reducedMotion()) return closing ? 0.f : 1.f;
    return motion::popupVisible(openedAt, closingAt, closing, now);
}
inline bool popupGone(double openedAt, double closingAt, bool closing, double now) {
    return closing && popupVisible(openedAt, closingAt, closing, now) <= 0.f;
}
inline bool popupMoving(double openedAt, double closingAt, bool closing, double now) {
    return !reducedMotion() && motion::popupMoving(openedAt, closingAt, closing, now);
}
inline float popupOffset(float visible, float scale) { return motion::popupOffset(visible, scale); }
inline bool highContrast() {
    HIGHCONTRASTW hc{sizeof(hc)};
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON);
}
// `[appearance] palette=clarity` (skin.hpp) changes shapes as well as colours; never under high contrast.
inline bool clarity(const wchar_t* config) {
    return ::ini(config, L"appearance", L"palette", L"custom") == L"clarity" && !highContrast();
}
// Sets the module's corner radii for the theme in `config`. Style::init calls it; a module that draws with the radii
// before it builds a Style (the launcher list) calls it itself after reading its colours.
inline void follow(const wchar_t* config) {
    bool glassy = glass::active(config); // the acrylic backdrop is cut by DWM with 8 px corners: cards keep those
    float corner = (float)number(config, L"appearance", L"cornerRadius", 8, 0, 16);
    if (glassy && clarity(config))
        radius::useLiquid(corner);
    else
        radius::use(clarity(config) && !glassy, glassy ? glass::Radius : corner);
    motion::useSpeed(::ini(config, L"appearance", L"motionSpeed", L"normal"));
    font::use(number(config, L"appearance", L"textScale", 100, 85, 130));
    density::use(::ini(config, L"appearance", L"density", L"normal"));
}
inline COLORREF shade(COLORREF c, int percent) {
    return RGB(GetRValue(c) * percent / 100, GetGValue(c) * percent / 100, GetBValue(c) * percent / 100);
}
inline COLORREF blend(COLORREF a, COLORREF b, int percent) {
    auto mix = [&](int x, int y) { return (x * (100 - percent) + y * percent) / 100; };
    return RGB(mix(GetRValue(a), GetRValue(b)), mix(GetGValue(a), GetGValue(b)), mix(GetBValue(a), GetBValue(b)));
}
inline float ease(float t) { return motion::ease(t); }
// Moves `value` towards `target` so that a full 0..1 swing takes `seconds`; true while it is still moving.
inline bool approach(float& value, float target, float dt, float seconds) {
    if (value == target) return false;
    if (reducedMotion()) { // no easing: the state change is instant
        value = target;
        return false;
    }
    float step = seconds > 0 ? dt / seconds : 1.f;
    value = value < target ? std::min(target, value + step) : std::max(target, value - step);
    return value != target;
}
// Width in pixels of one line of `text` (no wrapping) at `size` px.
inline float measure(IDWriteFactory* write, const std::wstring& text, const std::wstring& face, float size) {
    IDWriteTextFormat* format = nullptr;
    IDWriteTextLayout* layout = nullptr;
    float width = 0;
    if (SUCCEEDED(write->CreateTextFormat(face.c_str(), nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                          DWRITE_FONT_STRETCH_NORMAL, size, L"", &format)) &&
        SUCCEEDED(write->CreateTextLayout(text.c_str(), (UINT32)text.size(), format, 4000.f, 100.f, &layout))) {
        DWRITE_TEXT_METRICS metrics{};
        if (SUCCEEDED(layout->GetMetrics(&metrics))) width = metrics.widthIncludingTrailingWhitespace;
    }
    render::release(layout);
    render::release(format);
    return width;
}
// Colours, font and scale of one window. `init` reads the same keys as common.hpp's Theme.
struct Style {
    COLORREF bg = 0, fg = 0, accent = 0, muted = 0;
    COLORREF chrome = 0;  // window background behind cards
    COLORREF field = 0;   // input field and unchecked box
    float text = 1.f;      // extra factor for windows that draw with literal sizes (Files): the ui::font tokens already carry textScale
    COLORREF danger = RGB(235, 92, 92), warning = RGB(250, 194, 77); // `[appearance] danger=` / `warning=`
    std::wstring face = L"Segoe UI", mono = L"Cascadia Mono"; // `font=` / `monoFont=` (code, hotkey badges)
    float s = 1.f;        // DPI scale
    int popupOpacity = 98; // percent, menus and drawers
    bool contrast = false; // Windows high contrast theme: system colours, near-opaque tints
    bool glass = false;    // [appearance] glass=1 (experimental): translucent cards over a blurred backdrop (glass.hpp)
    bool clarity = false;  // palette=clarity: a selected row is filled with the accent, switches are green pills
    COLORREF onAccent = RGB(255, 255, 255); // text and glyphs on a solid accent fill
    COLORREF switchOn = 0, switchOff = 0;
    // Smallest share of `fg` over `bg` that still reads at 4.5:1. Secondary text (drawn at 55-90 % of the text colour)
    // never goes below it, so "text 72 %" stays readable on low-contrast themes (Solarized, One Dark).
    float textFloor = 0.f;
    void init(const wchar_t* config, int dpi) {
        bg = color(config, L"background", L"181B24");
        fg = color(config, L"foreground", L"C6D0F5");
        accent = color(config, L"accent", L"8CAAEE");
        muted = color(config, L"muted", L"8B91AD");
        danger = color(config, L"danger", L"EB5C5C");
        warning = color(config, L"warning", L"FAC24D");
        // every role drawn as text reads at 4.5:1 on the background whatever the theme file says (only lightness moves)
        auto roles = skin::readable({bg, fg, accent, muted, danger, warning});
        fg = roles.fg, accent = roles.accent, muted = roles.muted, danger = roles.danger, warning = roles.warning;
        chrome = skin::isLight(bg) ? shade(bg, 93) : shade(bg, 78);
        field = blend(bg, fg, 8);
        face = ::ini(config, L"appearance", L"font", L"Segoe UI");
        mono = monoFontName(config);
        popupOpacity = number(config, L"appearance", L"popupOpacity", 98, 80, 100);
        s = dpi / 96.f;
        contrast = highContrast();
        if (contrast) { // the user's own high contrast colours win over the palette
            bg = GetSysColor(COLOR_WINDOW);
            fg = GetSysColor(COLOR_WINDOWTEXT);
            accent = GetSysColor(COLOR_HOTLIGHT);
            muted = GetSysColor(COLOR_GRAYTEXT);
            chrome = bg;
            field = bg;
            popupOpacity = 100;
        }
        textFloor = skin::readableShare(fg, bg, 0.f); // after the high contrast colours, which may replace both
        glass = glass::active(config);
        clarity = ui::clarity(config);
        onAccent = skin::onAccent(accent);
        switchOn = skin::switchOn(bg);
        switchOff = skin::switchOff(bg);
        follow(config);
    }
    float px(float v) const { return v * s; }
    // True when `selected` rows of this style are drawn as a solid accent bar (clarity), not a tint.
    bool filled(bool selected) const { return clarity && selected; }
};
// ---- Drawing context ------------------------------------------------------------------------------------------
struct Canvas {
    ID2D1RenderTarget* rt;
    IDWriteFactory* write;
    const Style& st;
    // In high contrast every translucent tint (borders, hover, dim text) becomes nearly opaque.
    // High contrast keeps text solid; glass lifts the mid alphas (secondary text) a little: its backdrop is lighter and busier than a flat card.
    // Shares of .55 and up are secondary text: they never fall under the theme's readable floor (Style::textFloor).
    D2D1_COLOR_F fg(float a = 1.f) const {
        float shown = st.contrast ? std::max(a, .85f) : st.glass && a >= .3f && a < .95f ? std::min(1.f, a + .15f) : a;
        if (a >= .55f && a < 1.f) shown = std::max(shown, st.textFloor);
        return render::color(st.fg, shown);
    }
    D2D1_COLOR_F accent(float a = 1.f) const { return render::color(st.accent, a); }
    D2D1_COLOR_F onAccent(float a = 1.f) const { return render::color(st.onAccent, a); }
    // `normal` ink, or the on-accent colour (same alpha) when it sits on a solid accent selection.
    D2D1_COLOR_F ink(D2D1_COLOR_F normal, bool filled) const { return filled ? onAccent(normal.a) : normal; }
    void text(const std::wstring& value, const RECT& box, float size, DWRITE_FONT_WEIGHT weight, D2D1_COLOR_F fill,
              DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING) const {
        render::text(rt, write, value, box, st.face.c_str(), size * st.s * st.text, weight, fill, align);
    }
    void paragraph(const std::wstring& value, const RECT& box, float size, D2D1_COLOR_F fill) const {
        render::paragraph(rt, write, value, box, st.face.c_str(), size * st.s * st.text, DWRITE_FONT_WEIGHT_NORMAL, fill);
    }
    void fill(const D2D1_RECT_F& r, float rad, D2D1_COLOR_F c) const { render::fillRound(rt, r, rad * st.s, c); }
    void stroke(const D2D1_RECT_F& r, float rad, D2D1_COLOR_F c, float width = 1.f) const {
        render::strokeRound(rt, D2D1::RectF(r.left + .5f, r.top + .5f, r.right - .5f, r.bottom - .5f), rad * st.s, c, width);
    }
    void line(D2D1_POINT_2F a, D2D1_POINT_2F b, D2D1_COLOR_F c, float width) const {
        ID2D1SolidColorBrush* brush = nullptr;
        rt->CreateSolidColorBrush(c, &brush);
        if (brush) rt->DrawLine(a, b, brush, width);
        render::release(brush);
    }
};
// ---- Elements -------------------------------------------------------------------------------------------------
// `hot` is the hover amount 0..1 (animated by the caller with approach()), `down` the pressed state.
enum class Kind { Normal, Primary, Danger, Destructive }; // Danger is tinted, Destructive solid (confirmations)
struct State {
    float hot = 0.f;
    float pressed = 0.f; // 0..1, animated by the caller with motion::Press (ui::Press)
    bool down = false, focus = false, disabled = false;
    // The press amount the element is drawn with: an instant `down` (owner-drawn controls) counts as fully pressed.
    float press() const { return disabled ? 0.f : std::max(pressed, down ? 1.f : 0.f); }
};
using Press = motion::Press;
// Keyboard focus ring (design system, section 7): 2 DIP in the accent, 2 DIP outside `box`. `rad` is the radius of the
// element itself; the ring's own radius grows by the offset so both curves stay concentric.
inline void focusRing(const Canvas& c, const D2D1_RECT_F& box, float rad) {
    float o = 2.f * c.st.s;
    c.stroke(D2D1::RectF(box.left - o, box.top - o, box.right + o, box.bottom + o), rad + 2.f, c.accent(), 2.f * c.st.s);
}
// Keep the real BUTTON (keyboard, focus and accessibility) while animating its owner-drawn appearance.
struct NativeButton {
    static constexpr UINT Frame = WM_APP + 0x32a;
    HWND window = nullptr;
    vsync::Pump frames;
    State state;
    bool hover = false, held = false;
    double last = 0;
    static constexpr const wchar_t* Property = L"NotNow.UI.ButtonMotion";
    static NativeButton* get(HWND w) { return (NativeButton*)GetPropW(w, Property); }
    void wake() {
        if (!frames.running()) frames.start(window, Frame, 0);
        if (!last) last = vsync::nowMs();
        frames.enable(true);
    }
    static State read(HWND window, bool focus, bool disabled) {
        State result;
        if (auto motion = get(window)) result = motion->state;
        else result.down = (SendMessageW(window, BM_GETSTATE, 0, 0) & BST_PUSHED) != 0;
        result.focus = focus; result.disabled = disabled;
        return result;
    }
    static LRESULT CALLBACK proc(HWND w, UINT message, WPARAM a, LPARAM b, UINT_PTR id, DWORD_PTR data) {
        auto self = reinterpret_cast<NativeButton*>(data);
        if (message == Frame) {
            self->frames.ack();
            double now = vsync::nowMs();
            float dt = (float)std::clamp((now - self->last) / 1000.0, 0.0, .05);
            self->last = now;
            bool moving = approach(self->state.hot, self->hover ? 1.f : 0.f, dt, time::Hover);
            moving |= approach(self->state.pressed, self->held ? 1.f : 0.f, dt, time::Press);
            InvalidateRect(w, nullptr, FALSE);
            if (!moving) { self->frames.enable(false); self->last = 0; }
            return 0;
        }
        if (message == WM_NCDESTROY) {
            self->frames.stop();
            RemovePropW(w, Property);
            RemoveWindowSubclass(w, proc, id);
            delete self;
            return DefSubclassProc(w, message, a, b);
        }
        LRESULT result = DefSubclassProc(w, message, a, b);
        if (get(w) != self) return result; // BN_CLICKED can destroy the control in its parent's handler
        if (message == WM_MOUSEMOVE) {
            self->hover = true;
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
        }
        if (message == WM_MOUSELEAVE || message == WM_ENABLE || message == WM_KILLFOCUS) self->hover = false;
        if (message == WM_MOUSEMOVE || message == WM_MOUSELEAVE || message == BM_SETSTATE || message == WM_LBUTTONDOWN ||
            message == WM_LBUTTONUP || message == WM_KEYDOWN || message == WM_KEYUP || message == WM_CAPTURECHANGED || message == WM_ENABLE || message == WM_KILLFOCUS) {
            self->held = IsWindowEnabled(w) && (SendMessageW(w, BM_GETSTATE, 0, 0) & BST_PUSHED);
            self->wake();
        }
        return result;
    }
    static void attach(HWND window) {
        if (!window || get(window)) return;
        auto self = new NativeButton;
        self->window = window;
        if (!SetPropW(window, Property, self) || !SetWindowSubclass(window, proc, reinterpret_cast<UINT_PTR>(&proc), reinterpret_cast<DWORD_PTR>(self))) {
            RemovePropW(window, Property); delete self;
        }
    }
};
// The box of an element held down: smaller by the press rule (ui::press::Scale of its smaller side, at most 4 px).
inline D2D1_RECT_F pressedBox(const D2D1_RECT_F& box, float amount, float scale) {
    float inset = motion::pressInset(box.right - box.left, box.bottom - box.top, amount, scale);
    return D2D1::RectF(box.left + inset, box.top + inset, box.right - inset, box.bottom - inset);
}
// The dark layer over a held element (call after the backing is drawn, with the shrunk box).
inline void pressShade(const Canvas& c, const D2D1_RECT_F& box, float rad, float amount) {
    if (amount > .001f) c.fill(box, rad, render::color(RGB(0, 0, 0), motion::pressDark(amount)));
}
inline void card(const Canvas& c, const D2D1_RECT_F& box, const std::wstring& title = L"", float opacity = 1.f) {
    c.fill(box, radius::Card, render::color(c.st.bg, opacity));
    c.stroke(box, radius::Card, c.fg(alpha::Border));
    if (title.empty()) return;
    RECT caption{(LONG)(box.left + c.st.px(space::Large)), (LONG)(box.top + c.st.px(space::Small)),
                 (LONG)(box.right - c.st.px(space::Large)), (LONG)(box.top + c.st.px(32))};
    c.text(title, caption, font::Caption - 1, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.accent());
}
inline void divider(const Canvas& c, float x0, float x1, float y) {
    c.fill(D2D1::RectF(x0, y, x1, y + std::max(1.f, c.st.s)), 0, c.fg(alpha::Border));
}
inline void hint(const Canvas& c, const std::wstring& value, const RECT& box) {
    c.text(value, box, font::Small, DWRITE_FONT_WEIGHT_NORMAL, c.fg(alpha::Hint));
}
inline void button(const Canvas& c, const D2D1_RECT_F& full, const std::wstring& caption, Kind kind, const State& state, float size = 0) {
    const auto& st = c.st;
    float press = state.press();
    auto box = pressedBox(full, press, st.s);
    bool tinted = kind == Kind::Danger, soft = kind == Kind::Normal || tinted;
    COLORREF base = kind == Kind::Destructive ? st.danger : st.accent, fill;
    if (state.disabled)
        fill = blend(st.chrome, st.fg, 5);
    else if (soft) {
        COLORREF tint = tinted ? st.danger : st.fg;
        int amount = tinted ? 20 : 10, hover = tinted ? 8 : 6;
        fill = blend(st.chrome, tint, (int)(amount + hover * state.hot + .5f));
    } else
        fill = blend(base, RGB(255, 255, 255), (int)(12 * state.hot + .5f));
    c.fill(box, radius::Button, render::color(fill));
    pressShade(c, box, radius::Button, press);
    if (state.focus) focusRing(c, box, radius::Button);
    RECT t{(LONG)box.left, (LONG)box.top, (LONG)box.right, (LONG)box.bottom};
    auto ink = state.disabled ? render::color(st.fg, st.contrast ? 1.f : .45f)
               : tinted ? render::color(st.danger)
               : kind == Kind::Normal ? render::color(st.fg)
                                      : render::color(skin::onAccent(fill));
    // Token sizes already include textScale. Style::text is only for callers drawing literal sizes (Files).
    render::text(c.rt, c.write, caption, t, st.face.c_str(), (size > 0 ? size : font::Text) * st.s,
                 DWRITE_FONT_WEIGHT_SEMI_BOLD, ink, DWRITE_TEXT_ALIGNMENT_CENTER);
}
// Check box with its caption; `box` is the whole control, the square sits at its left edge.
inline void check(const Canvas& c, const D2D1_RECT_F& box, const std::wstring& caption, bool on, const State& state, float size = 0) {
    const auto& st = c.st;
    float side = 18 * st.s, top = (box.top + box.bottom - side) / 2, left = box.left + 1.f;
    auto sq = pressedBox(D2D1::RectF(left, top, left + side, top + side), state.press(), st.s);
    if (on)
        c.fill(sq, radius::Check, c.accent(state.disabled ? .4f : 1.f));
    else {
        c.fill(sq, radius::Check, render::color(st.field));
        float edge = alpha::CheckBorder + (alpha::CheckBorderHot - alpha::CheckBorder) * state.hot;
        c.stroke(sq, radius::Check, c.fg(edge));
        if (state.disabled) c.fill(sq, radius::Check, render::color(st.bg, .5f));
    }
    pressShade(c, sq, radius::Check, state.press());
    if (on) {
        auto ink = render::color(st.bg);
        c.line(D2D1::Point2F(left + side * .27f, top + side * .53f), D2D1::Point2F(left + side * .43f, top + side * .69f), ink, 2.f * st.s);
        c.line(D2D1::Point2F(left + side * .43f, top + side * .69f), D2D1::Point2F(left + side * .75f, top + side * .33f), ink, 2.f * st.s);
    }
    if (state.focus) focusRing(c, sq, radius::Check);
    RECT t{(LONG)(left + side + 12 * st.s), (LONG)box.top, (LONG)box.right, (LONG)box.bottom};
    c.text(caption, t, size > 0 ? size : font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(state.disabled ? .4f : .9f + .1f * state.hot));
}
// On/off switch; `box` is the track.
inline void toggle(const Canvas& c, const D2D1_RECT_F& full, bool on, const State& state) {
    const auto& st = c.st;
    auto box = pressedBox(full, state.press(), st.s);
    float h = box.bottom - box.top, pad = 3 * st.s;
    if (st.clarity) { // a green or grey pill with a white knob that carries a soft shadow
        float k = state.disabled ? .45f : 1.f;
        c.fill(box, h / st.s / 2, render::color(on ? st.switchOn : st.switchOff, k));
        if (state.hot > .01f) c.fill(box, h / st.s / 2, render::color(RGB(0, 0, 0), .06f * state.hot));
        pad = 2 * st.s;
        float d = h - 2 * pad, x = on ? box.right - pad - d : box.left + pad;
        auto knob = D2D1::RectF(x, box.top + pad, x + d, box.top + pad + d);
        render::fillRound(c.rt, D2D1::RectF(knob.left, knob.top + .8f * st.s, knob.right, knob.bottom + .8f * st.s), d / 2,
                          render::color(RGB(0, 0, 0), .18f * k));
        render::fillRound(c.rt, knob, d / 2, render::color(RGB(255, 255, 255), state.disabled ? .7f : 1.f));
        pressShade(c, box, h / st.s / 2, state.press());
        if (state.focus) focusRing(c, box, h / st.s / 2);
        return;
    }
    c.fill(box, h / st.s / 2, on ? c.accent(state.disabled ? .4f : 1.f) : render::color(st.field));
    if (!on) c.stroke(box, h / st.s / 2, c.fg(alpha::CheckBorder + .25f * state.hot));
    pressShade(c, box, h / st.s / 2, state.press());
    float d = h - 2 * pad, x = on ? box.right - pad - d : box.left + pad;
    render::fillRound(c.rt, D2D1::RectF(x, box.top + pad, x + d, box.top + pad + d), d / 2, on ? render::color(st.bg) : c.fg(.7f));
}
inline void field(const Canvas& c, const D2D1_RECT_F& box, bool focused) {
    c.fill(box, radius::Field, render::color(c.st.field));
    c.stroke(box, radius::Field, focused ? c.accent(.9f) : c.fg(alpha::FieldBorder));
}
// List row: optional icon (may be null), label, right-aligned detail (hotkey, value). `selected` is a keyboard or
// pointer selection, `state.hot` the animated hover amount.
inline void row(const Canvas& c, const D2D1_RECT_F& full, const std::wstring& label, const std::wstring& detail,
                ID2D1Bitmap* icon, bool selected, const State& state, bool danger = false, float indent = 0.f) {
    const auto& st = c.st;
    auto box = pressedBox(full, state.press(), st.s);
    float amount = std::max(state.hot, selected ? 1.f : 0.f);
    // clarity: the selection is a solid accent bar with on-accent text, a mere hover stays a tint
    bool filled = st.filled(selected) && !danger && !state.disabled;
    if (filled)
        c.fill(box, radius::Row, c.accent());
    else if (amount > .01f && !state.disabled)
        c.fill(box, radius::Row, danger ? render::color(st.danger, .16f * amount) : c.fg(alpha::Selection * amount));
    pressShade(c, box, radius::Row, state.press());
    float pad = st.px(space::Medium), iconSize = 18 * st.s, x = box.left + pad;
    if (icon) {
        float cy = (box.top + box.bottom) / 2;
        c.rt->DrawBitmap(icon, D2D1::RectF(x, cy - iconSize / 2, x + iconSize, cy + iconSize / 2), state.disabled ? .4f : 1.f,
                         D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    }
    if (icon) x += iconSize + st.px(space::Medium);
    x += indent; // room for a glyph the caller draws itself
    auto ink = state.disabled ? c.fg(.35f) : danger ? render::color(st.danger) : c.ink(c.fg(.95f), filled);
    float detailWidth = detail.empty() ? 0.f : std::min(140 * st.s, measure(c.write, detail, st.face, font::Caption * st.s) + 6 * st.s);
    RECT detailBox{(LONG)(box.right - pad - detailWidth), (LONG)box.top, (LONG)(box.right - pad), (LONG)box.bottom};
    RECT labelBox{(LONG)x, (LONG)box.top, (LONG)(detail.empty() ? box.right - pad : detailBox.left - st.px(space::Small)), (LONG)box.bottom};
    c.text(label, labelBox, font::Text, DWRITE_FONT_WEIGHT_NORMAL, ink);
    if (!detail.empty())
        c.text(detail, detailBox, font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.ink(c.fg(state.disabled ? .25f : alpha::Hint), filled),
               DWRITE_TEXT_ALIGNMENT_TRAILING);
}
// Small chevron for rows that open a submenu; centred on (cx, cy).
inline void chevron(const Canvas& c, float cx, float cy, bool right, D2D1_COLOR_F ink) {
    float a = 4 * c.st.s, dir = right ? 1.f : -1.f;
    c.line(D2D1::Point2F(cx - a * dir * .5f, cy - a), D2D1::Point2F(cx + a * dir * .5f, cy), ink, 1.5f * c.st.s);
    c.line(D2D1::Point2F(cx + a * dir * .5f, cy), D2D1::Point2F(cx - a * dir * .5f, cy + a), ink, 1.5f * c.st.s);
}
// Rows that fade and rise into place (the open stagger of the flyouts). A Direct2D layer is an offscreen surface, and
// INITIALIZE_FOR_CLEARTYPE also copies what lies under it: one layer per row per frame, kept for rows long fully shown,
// made the notification centre's first frame take ~600 ms on the software rasteriser (22.10.2026). Rows that fade alike
// share one layer, a fully shown row takes none, and `bounds` (when given) keeps the surface the size of the row.
// Each row() sets the row's translation; end() (or the destructor) puts the identity transform back.
class FadeLayers {
  public:
    explicit FadeLayers(ID2D1RenderTarget* rt) : rt_(rt) {}
    FadeLayers(const FadeLayers&) = delete;
    FadeLayers& operator=(const FadeLayers&) = delete;
    ~FadeLayers() { end(); }
    void row(float opacity, float dx, float dy, const D2D1_RECT_F& bounds = D2D1::InfiniteRect()) {
        bool layered = opacity < .999f, unbounded = bounds.left <= -1e30f && bounds.right >= 1e30f;
        if (open_ && layered == layered_ && dx == dx_ && dy == dy_ && (!layered || (opacity == opacity_ && unbounded && unbounded_))) return;
        end();
        rt_->SetTransform(D2D1::Matrix3x2F::Translation(dx, dy));
        if (layered)
            rt_->PushLayer(D2D1::LayerParameters(bounds, nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), opacity, nullptr,
                                                 D2D1_LAYER_OPTIONS_INITIALIZE_FOR_CLEARTYPE),
                           nullptr);
        open_ = true;
        layered_ = layered;
        unbounded_ = unbounded;
        opacity_ = opacity;
        dx_ = dx;
        dy_ = dy;
    }
    void end() {
        if (!open_) return;
        if (layered_) rt_->PopLayer();
        rt_->SetTransform(D2D1::Matrix3x2F::Identity());
        open_ = false;
    }

  private:
    ID2D1RenderTarget* rt_;
    bool open_ = false, layered_ = false, unbounded_ = true;
    float opacity_ = 1.f, dx_ = 0.f, dy_ = 0.f;
};
// Soft shadow under a floating card (same four widening outlines the tray drawer uses).
inline void shadow(const Canvas& c, const D2D1_RECT_F& card, float rad) {
    float s = c.st.s;
    for (int k = 4; k >= 1; --k)
        render::fillRound(c.rt, D2D1::RectF(card.left - k * 2 * s, card.top - k * s, card.right + k * 2 * s, card.bottom + k * 3 * s),
                          rad * s + k * 2 * s, render::color(RGB(0, 0, 0), .05f));
}
} // namespace ui

namespace ui {
// Owner-drawn BUTTON control (push button or check box) painted with Direct2D on the control's own DC. `clear` is the
// colour behind the control. Returns false when Direct2D refused and the caller should draw a plain fallback.
inline bool drawOwnerButton(render::Device& device, const Style& st, const DRAWITEMSTRUCT* d, Kind kind, bool hot,
                            COLORREF clear, bool check = false, bool on = false) {
    if (!device.factories()) return false;
    RECT r = d->rcItem;
    ID2D1DCRenderTarget* rt = nullptr;
    auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
                                              D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.f, 96.f);
    if (FAILED(device.d2dFactory->CreateDCRenderTarget(&props, &rt)) || FAILED(rt->BindDC(d->hDC, &r))) {
        render::release(rt);
        return false;
    }
    wchar_t caption[128];
    GetWindowTextW(d->hwndItem, caption, 128);
    State state = NativeButton::read(d->hwndItem, (d->itemState & ODS_FOCUS) != 0, (d->itemState & ODS_DISABLED) != 0);
    if (!NativeButton::get(d->hwndItem)) state.hot = hot ? 1.f : 0.f;
    auto box = D2D1::RectF(0.f, 0.f, (float)(r.right - r.left), (float)(r.bottom - r.top));
    rt->BeginDraw();
    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    rt->Clear(render::color(clear));
    Canvas canvas{rt, device.write, st};
    if (check)
        ui::check(canvas, box, caption, on, state);
    else
        button(canvas, box, caption, kind, state);
    bool drawn = SUCCEEDED(rt->EndDraw()); // a lost device: the caller draws the plain fallback instead of leaving an empty button
    render::release(rt);
    return drawn;
}
} // namespace ui
