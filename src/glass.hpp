#pragma once
// The drawn "glass" of the Liquid theme (palette=clarity): a soft light falling from above and an edge lit along the top that fades
// towards the middle, painted over the bar's own translucent plates. Nothing is blurred and no window is made: the acrylic backdrop
// (companion windows under every card, composition flyouts) was removed on 18.11.2026 (owner: it cost speed, and the plain opacity
// settings already make the bar and the popups see-through). Off under high contrast.
#include "render.hpp"
#include "skin.hpp"
namespace glass {
inline bool liquidPalette(const wchar_t* config) {
    wchar_t palette[32]{};
    GetPrivateProfileStringW(L"appearance", L"palette", L"", palette, 32, config);
    return !_wcsicmp(palette, L"clarity");
}
inline bool highContrast() {
    HIGHCONTRASTW hc{sizeof(hc)};
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON);
}
// The Liquid look is on: the theme is Liquid and Windows does not use high contrast.
inline bool liquid(const wchar_t* config) { return liquidPalette(config) && !highContrast(); }
inline ID2D1LinearGradientBrush* gradient(ID2D1RenderTarget* dc, D2D1_POINT_2F from, D2D1_POINT_2F to, const D2D1_GRADIENT_STOP* stops, UINT count) {
    ID2D1GradientStopCollection* collection = nullptr;
    ID2D1LinearGradientBrush* brush = nullptr;
    if (SUCCEEDED(dc->CreateGradientStopCollection(stops, count, &collection)))
        dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(from, to), collection, &brush);
    render::release(collection);
    return brush;
}
// Light and edge of one Liquid plate, drawn after its fill. `base` is the theme background (the light is stronger on a light one),
// `s` the DPI scale. The edge is bright along the top, fades out towards the middle and comes back faintly along the bottom, the way
// Apple's glass catches light; never one white line around the whole card (rejected twice by the owner).
inline void liquidLight(ID2D1RenderTarget* dc, const D2D1_RECT_F& card, float radius, COLORREF base, float s) {
    bool dark = !skin::isLight(base);
    auto light = [](float a) { return D2D1::ColorF(D2D1::ColorF::White, a); };
    auto round = D2D1::RoundedRect(card, radius, radius);
    float height = card.bottom - card.top;
    D2D1_GRADIENT_STOP above[2]{{0.f, light(dark ? .12f : .26f)}, {1.f, light(0.f)}};
    if (auto brush = gradient(dc, D2D1::Point2F(card.left, card.top), D2D1::Point2F(card.left, card.top + std::max(height * .55f, 24 * s)), above, 2)) {
        dc->FillRoundedRectangle(round, brush);
        brush->Release();
    }
    float line = std::max(1.f, s);
    auto rim = D2D1::RoundedRect(D2D1::RectF(card.left + line / 2, card.top + line / 2, card.right - line / 2, card.bottom - line / 2), radius, radius);
    D2D1_GRADIENT_STOP edge[3]{{0.f, light(dark ? .45f : .75f)}, {.5f, light(dark ? .06f : .10f)}, {1.f, light(dark ? .14f : .20f)}};
    if (auto brush = gradient(dc, D2D1::Point2F(card.left, card.top), D2D1::Point2F(card.left, card.bottom), edge, 3)) {
        dc->DrawRoundedRectangle(rim, brush, line);
        brush->Release();
    }
}
} // namespace glass
