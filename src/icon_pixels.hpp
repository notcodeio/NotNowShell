#pragma once
// Pure pixel math for turning an HICON into a premultiplied BGRA bitmap without
// COM/WIC: the icon is drawn once over black and once over white, which recovers
// per-pixel alpha for every icon kind (32-bit alpha, legacy mask, mixed).
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstddef>
namespace iconpixels {
// The size to draw an icon at: icons carry real images only at 16, 24, 32, 48 and 64 px, and any other size is a resampled
// (soft) picture. The nearest of them within 10 % is taken (30 px at 150 % scale becomes 32, 25 px at 125 % becomes 24;
// 36 px, 20 px and 40 px have none near them and stay as asked, drawn from the next larger image), else `wanted` stays.
inline int crispSize(int wanted) {
    int best = wanted, bestDistance = wanted + 1;
    for (int standard : {16, 24, 32, 48, 64}) {
        int distance = standard > wanted ? standard - wanted : wanted - standard;
        if (distance * 100 <= wanted * 10 && distance <= bestDistance) {
            best = standard;
            bestDistance = distance;
        }
    }
    return best;
}
// `onBlack` and `onWhite` hold `count` BGRA pixels; the result is written into `out` (premultiplied BGRA).
inline void resolve(const uint8_t* onBlack, const uint8_t* onWhite, uint8_t* out, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        const uint8_t* b = onBlack + i * 4;
        const uint8_t* w = onWhite + i * 4;
        // white - black = 255 * (1 - alpha) for every colour channel.
        int distance = 0;
        for (int c = 0; c < 3; ++c) distance = distance > (w[c] - b[c]) ? distance : (w[c] - b[c]);
        if (distance < 0) distance = 0;
        if (distance > 255) distance = 255;
        int alpha = 255 - distance;
        for (int c = 0; c < 3; ++c) out[i * 4 + c] = (uint8_t)(b[c] > alpha ? alpha : b[c]);
        out[i * 4 + 3] = (uint8_t)alpha;
    }
}
inline float linear(float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); }
inline float luminance(float r, float g, float b) { // r, g, b in 0..1 (sRGB)
    return 0.2126f * linear(r) + 0.7152f * linear(g) + 0.0722f * linear(b);
}
// Monochrome glyph icons (a black cloud, a white arrow) are drawn for one kind of tray and vanish on the other. When an
// icon is nearly colourless and its mean tone has less than 2.5:1 contrast with the bar it sits on, its tones are
// inverted and tinted with the bar's text colour (black becomes `foreground`, white becomes black). Colourful icons and
// icons that already read well are left alone. Colours are 0xRRGGBB. Returns true when the pixels were changed.
inline bool adaptToBackground(uint8_t* premultipliedBgra, size_t count, uint32_t background, uint32_t foreground) {
    double weight = 0, sumR = 0, sumG = 0, sumB = 0, chroma = 0;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t* p = premultipliedBgra + i * 4;
        int alpha = p[3];
        if (alpha < 24) continue;
        double r = p[2] * 255.0 / alpha, g = p[1] * 255.0 / alpha, b = p[0] * 255.0 / alpha;
        r = std::min(r, 255.0);
        g = std::min(g, 255.0);
        b = std::min(b, 255.0);
        weight += alpha;
        sumR += r * alpha;
        sumG += g * alpha;
        sumB += b * alpha;
        chroma += (std::max({r, g, b}) - std::min({r, g, b})) * alpha;
    }
    if (weight < 255.0 * 6) return false; // nothing to speak of
    float meanR = (float)(sumR / weight), meanG = (float)(sumG / weight), meanB = (float)(sumB / weight);
    if (chroma / weight > 28.0) return false; // a coloured icon: its own colours tell it apart
    float iconLum = luminance(meanR / 255.f, meanG / 255.f, meanB / 255.f);
    float backLum = luminance(((background >> 16) & 255) / 255.f, ((background >> 8) & 255) / 255.f, (background & 255) / 255.f);
    float hi = std::max(iconLum, backLum), lo = std::min(iconLum, backLum);
    if ((hi + 0.05f) / (lo + 0.05f) >= 2.5f) return false;
    float fr = ((foreground >> 16) & 255) / 255.f, fg = ((foreground >> 8) & 255) / 255.f, fb = (foreground & 255) / 255.f;
    for (size_t i = 0; i < count; ++i) {
        uint8_t* p = premultipliedBgra + i * 4;
        int alpha = p[3];
        if (!alpha) continue;
        float r = std::min(1.f, p[2] / (float)alpha), g = std::min(1.f, p[1] / (float)alpha), b = std::min(1.f, p[0] / (float)alpha);
        float tone = 1.f - (0.299f * r + 0.587f * g + 0.114f * b); // dark parts become the text colour
        p[2] = (uint8_t)std::lround(fr * tone * alpha);
        p[1] = (uint8_t)std::lround(fg * tone * alpha);
        p[0] = (uint8_t)std::lround(fb * tone * alpha);
    }
    return true;
}
} // namespace iconpixels
