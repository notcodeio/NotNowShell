#pragma once
// The "glass" look of the Liquid theme (`[appearance] glass=0` turns it off): translucent surfaces that blur what lies behind them, a faint
// diagonal sheen, and a lit rim. Two parts:
//   * backdrop: DWM acrylic (SetWindowCompositionAttribute, undocumented but stable since Windows 10 1803) in a small
//     companion window exactly under the card (window regions are ignored by acrylic, the system backdrop needs an active window);
//   * decorate: the Direct2D layers drawn on top of it (tint, sheen, rim, top highlight).
// Nothing here is required: when the setting is off, Windows' "Transparency effects" is off, a high contrast theme is
// on, or the call fails, `active()` is false and every window keeps its flat look.
#include "render.hpp"
#include "skin.hpp"
#include <dwmapi.h>
namespace glass {
// The blur belongs to the Liquid theme only (palette=clarity, owner 13.11.2026); `glass=0` is its switch (on when the INI has none).
inline bool setting(const wchar_t* config) {
    wchar_t palette[32]{};
    GetPrivateProfileStringW(L"appearance", L"palette", L"", palette, 32, config);
    return !_wcsicmp(palette, L"clarity") && GetPrivateProfileIntW(L"appearance", L"glass", 1, config) != 0;
}
// Windows' own switch (Settings > Personalization > Colors > Transparency effects).
inline bool systemTransparency() {
    DWORD value = 1, size = sizeof(value);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"EnableTransparency",
                 RRF_RT_REG_DWORD, nullptr, &value, &size);
    return value != 0;
}
inline bool highContrast() {
    HIGHCONTRASTW hc{sizeof(hc)};
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON);
}
// The Liquid theme (palette=clarity) with glass on looks like Apple's Liquid Glass (owner, 12.11.2026): a much clearer pane, a
// soft light from above and an edge lit along the top that fades towards the middle. Set by active(); every glass card of the
// process follows it.
inline bool liquid = false;
inline bool active(const wchar_t* config) {
    bool on = setting(config) && systemTransparency() && !highContrast();
    liquid = on; // setting() is true for Liquid only
    return on;
}
// ---- backdrop -------------------------------------------------------------------------------------------------
struct AccentPolicy {
    int state;
    int flags;
    unsigned tint; // 0xAABBGGRR
    int animation;
};
struct AttributeData {
    int attribute;
    void* data;
    ULONG size;
};
inline bool accent(HWND window, int state, unsigned tint) {
    using Fn = BOOL(WINAPI*)(HWND, AttributeData*);
    static auto set = (Fn)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute");
    if (!set) return false;
    AccentPolicy policy{state, 0, tint, 0};
    AttributeData data{19, &policy, sizeof(policy)}; // WCA_ACCENT_POLICY
    return set(window, &data) != FALSE;
}
// Windows 11 draws a 1 px system border (a light line, brightest along the top edge) around every top-level window; the card draws its own rim.
inline void noBorder(HWND window) {
    DWORD none = 0xFFFFFFFE; // DWMWA_COLOR_NONE
    DwmSetWindowAttribute(window, 34 /* DWMWA_BORDER_COLOR */, &none, sizeof(none));
}
// ---- decoration -----------------------------------------------------------------------------------------------
inline ID2D1LinearGradientBrush* gradient(ID2D1RenderTarget* dc, D2D1_POINT_2F from, D2D1_POINT_2F to, D2D1_COLOR_F a, D2D1_COLOR_F b) {
    D2D1_GRADIENT_STOP stops[2]{{0.f, a}, {1.f, b}};
    ID2D1GradientStopCollection* collection = nullptr;
    ID2D1LinearGradientBrush* brush = nullptr;
    if (SUCCEEDED(dc->CreateGradientStopCollection(stops, 2, &collection)))
        dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(from, to), collection, &brush);
    render::release(collection);
    return brush;
}
// Tint, sheen and lit rim of a glass card. `base` is the palette's background; the window behind it (acrylic) shows
// through the tint. `s` is the DPI scale.
inline void liquidDecorate(ID2D1RenderTarget* dc, const D2D1_RECT_F& card, float radius, COLORREF base, float s, float tint);
inline void decorate(ID2D1RenderTarget* dc, const D2D1_RECT_F& card, float radius, COLORREF base, float s, float tint = .30f) {
    if (liquid) {
        liquidDecorate(dc, card, radius, base, s, tint);
        return;
    }
    bool dark = !skin::isLight(base);
    auto round = D2D1::RoundedRect(card, radius, radius);
    render::fillRound(dc, card, radius, render::color(base, tint));
    // Diagonal sheen: bright in the upper left, nearly clear in the lower right.
    if (auto sheen = gradient(dc, D2D1::Point2F(card.left, card.top), D2D1::Point2F(card.right, card.bottom),
                              D2D1::ColorF(1, 1, 1, dark ? .08f : .22f), D2D1::ColorF(1, 1, 1, dark ? .02f : .05f))) {
        dc->FillRoundedRectangle(round, sheen);
        sheen->Release();
    }
    // A soft glow where the light hits the upper left corner.
    float width = card.right - card.left, height = card.bottom - card.top;
    {
        D2D1_GRADIENT_STOP stops[2]{{0.f, D2D1::ColorF(1, 1, 1, dark ? .10f : .24f)}, {1.f, D2D1::ColorF(1, 1, 1, 0.f)}};
        ID2D1GradientStopCollection* collection = nullptr;
        ID2D1RadialGradientBrush* glow = nullptr;
        if (SUCCEEDED(dc->CreateGradientStopCollection(stops, 2, &collection)) &&
            SUCCEEDED(dc->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(D2D1::Point2F(card.left + width * .14f, card.top), D2D1::Point2F(0, 0),
                                                                                       std::max(width * .5f, 90 * s), std::max(height * .6f, 70 * s)),
                                                    collection, &glow))) {
            dc->FillRoundedRectangle(round, glow);
        }
        render::release(glow);
        render::release(collection);
    }
    float line = std::max(1.f, s);
    auto rect = D2D1::RoundedRect(D2D1::RectF(card.left + line / 2, card.top + line / 2, card.right - line / 2, card.bottom - line / 2), radius, radius);
    // The edge is one even hairline, as faint as the border of a plain card (ui::alpha::Border): a lit (white, brightest on
    // top) rim read as a white line around every glass window, which the owner rejected twice.
    ID2D1SolidColorBrush* rim = nullptr;
    dc->CreateSolidColorBrush(dark ? D2D1::ColorF(1, 1, 1, .08f) : D2D1::ColorF(0, 0, 0, .10f), &rim);
    if (rim) {
        dc->DrawRoundedRectangle(rect, rim, line);
        rim->Release();
    }
}
// Liquid glass: a thin tint of the palette, light falling from above, and an edge that is bright along the top and fades out
// towards the middle (with a faint return of light along the bottom), the way Apple's glass catches light. Not a white line
// around the whole card: that was rejected twice (see decorate).
inline void liquidDecorate(ID2D1RenderTarget* dc, const D2D1_RECT_F& card, float radius, COLORREF base, float s, float tint) {
    bool dark = !skin::isLight(base);
    auto light = [](float a) { return D2D1::ColorF(D2D1::ColorF::White, a); };
    auto round = D2D1::RoundedRect(card, radius, radius);
    render::fillRound(dc, card, radius, render::color(base, tint * .5f));
    float height = card.bottom - card.top;
    // Light from above: bright at the top edge, gone a little below the middle.
    if (auto above = gradient(dc, D2D1::Point2F(card.left, card.top), D2D1::Point2F(card.left, card.top + std::max(height * .55f, 24 * s)),
                              light(dark ? .16f : .30f), light(0.f))) {
        dc->FillRoundedRectangle(round, above);
        above->Release();
    }
    // The lit edge.
    float line = std::max(1.f, s);
    auto rect = D2D1::RoundedRect(D2D1::RectF(card.left + line / 2, card.top + line / 2, card.right - line / 2, card.bottom - line / 2), radius, radius);
    D2D1_GRADIENT_STOP stops[3]{{0.f, light(dark ? .55f : .80f)}, {.5f, light(dark ? .06f : .10f)}, {1.f, light(dark ? .16f : .22f)}};
    ID2D1GradientStopCollection* collection = nullptr;
    ID2D1LinearGradientBrush* edge = nullptr;
    if (SUCCEEDED(dc->CreateGradientStopCollection(stops, 3, &collection)) &&
        SUCCEEDED(dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(card.left, card.top), D2D1::Point2F(card.left, card.bottom)),
                                                collection, &edge)))
        dc->DrawRoundedRectangle(rect, edge, line);
    render::release(edge);
    render::release(collection);
}
// ---- companion window -----------------------------------------------------------------------------------------
// Corner radius of the backdrop (Windows 11 rounds a top-level window by 8 px with DWMWCP_ROUND); glass cards use it too,
// so the card's own outline and the blur behind it meet exactly.
constexpr float Radius = 8.f;
// A window that shows nothing but the blurred desktop, exactly under the card of another window. DWM ignores window
// regions for acrylic and the system backdrop only lives while its window is active, so the blur is its own small
// window: acrylic accent, Windows' rounded corners, never active, never hit. The owner draws its card on top.
struct Backdrop {
    HWND window = nullptr;
    RECT at{};
    COLORREF base = 0;
    bool shown = false;
    int corner = 2, cornerSet = 0; // DWM_WINDOW_CORNER_PREFERENCE: 1 square, 2 round (8 px), 3 small (4 px); `cornerSet` is what the window has now
    static void registerClass() {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"NotNow.Glass";
        RegisterClassW(&wc); // fails when another module of the process registered it first: that is fine
    }
    // Acrylic takes the palette background (palette=material: already tinted by the wallpaper hue), about 70 % opaque so text keeps
    // the contrast the palette guarantees whatever lies behind the card.
    // A light palette needs more: over a dark wallpaper 70 % white turned into a muddy grey with dark text on it (design pass
    // 7.11.2026, light theme over the owner's night wallpaper), so it gets about 90 %.
    // Liquid: well under half opaque (light 44 %, dark 36 %; 13.11.2026, owner's reference: wallpaper clearly visible), so the desktop shows through the blur like Apple's glass; its
    // decoration (below) adds the light that keeps the edges readable.
    static unsigned tint(COLORREF base) {
        unsigned alpha = liquid ? (skin::isLight(base) ? 0x70000000u : 0x5C000000u) : (skin::isLight(base) ? 0xE6000000u : 0xB0000000u);
        return alpha | (base & 0xFFFFFFu); // 0xAABBGGRR
    }
    // `above`: the window this one sits directly under in z-order. `screen`: the card in screen coordinates.
    void place(HWND above, const RECT& screen, COLORREF paletteBase) {
        if (!window) {
            registerClass();
            window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_NOREDIRECTIONBITMAP, L"NotNow.Glass",
                                     L"", WS_POPUP, screen.left, screen.top, 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
            if (!window) return;
            DwmSetWindowAttribute(window, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof(corner));
            cornerSet = corner;
            noBorder(window);
            shown = false;
        }
        if (cornerSet != corner) {
            DwmSetWindowAttribute(window, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof(corner));
            cornerSet = corner;
        }
        if (shown && EqualRect(&at, &screen) && base == paletteBase) {
            // Same place, but the owner may have been re-ordered since (the panel and its tray raise themselves): the blur
            // must stay right under its card, never over it (5.11.2026: the glass hid the whole panel).
            if (above && GetWindow(above, GW_HWNDNEXT) != window)
                SetWindowPos(window, above, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
            return;
        }
        if (!shown || base != paletteBase) accent(window, 4 /* ACCENT_ENABLE_ACRYLICBLURBEHIND */, tint(paletteBase));
        base = paletteBase;
        at = screen;
        SetWindowPos(window, above, screen.left, screen.top, screen.right - screen.left, screen.bottom - screen.top,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
        shown = true;
    }
    void hide() {
        if (window && shown) ShowWindow(window, SW_HIDE);
        shown = false;
    }
    void destroy() {
        if (window) DestroyWindow(window);
        window = nullptr;
        shown = false;
    }
};
// ---- flyout windows -------------------------------------------------------------------------------------------
// The flyout processes (quick settings, mixer, network/power) are windows that ARE the card: DWM rounds them (8 px) and
// the acrylic goes on the window itself, no companion needed. Glass mode swaps their opaque layered window and
// HwndRenderTarget for a composition swap chain with per-pixel alpha, so the card can be translucent; the fade a
// layered window gets from SetLayeredWindowAttributes is done with a layer opacity instead (the blur itself shows
// at once). Usage: `if (flyout.want(config)) styles |= WS_EX_NOREDIRECTIONBITMAP, else WS_EX_LAYERED`; after the
// window exists `flyout.enable(window, palette.bg)`; then draw between `begin` and `end` and skip the opaque clear/card.
struct Flyout {
    bool on = false;
    render::Device* device = nullptr;
    render::Surface surface;
    static bool want(const wchar_t* config) { return active(config); }
    void enable(HWND window, COLORREF base) {
        noBorder(window);
        on = accent(window, 4 /* ACCENT_ENABLE_ACRYLICBLURBEHIND */, Backdrop::tint(base));
    }
    // The device context with the back buffer bound and the card (tint, sheen, rim) already drawn, or null.
    ID2D1DeviceContext* begin(render::Device& d, HWND window, float opacity, COLORREF base, float s) {
        if (!on) return nullptr;
        device = &d;
        if (!surface.ok() && !surface.attach(d, window)) return nullptr;
        auto dc = surface.begin();
        if (!dc) return nullptr;
        RECT r;
        GetClientRect(window, &r);
        dc->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), opacity), nullptr);
        decorate(dc, D2D1::RectF(0, 0, (float)r.right, (float)r.bottom), Radius * s, base, s, .22f);
        return dc;
    }
    void end() {
        if (!device) return;
        device->dc->PopLayer();
        surface.end();
    }
    void detach() { surface.detach(); }
};
} // namespace glass
