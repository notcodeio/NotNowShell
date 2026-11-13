#pragma once
// Colour themes: the `palette` key of `[appearance]` picks the four base colours (background, foreground, accent, muted)
// that every window derives the rest from.
//   light     fixed light palette
//   material  hue taken from the wallpaper (Material You style): tones are fixed in OKLCH, the hue and a little of the
//             chroma come from the wallpaper's dominant colour, dark or light scheme follows the Windows app mode
//   clarity   quiet greys and a system blue in the spirit of macOS; dark or light follows the Windows app mode. Besides
//             the colours it changes the shape of the kit (ui_kit.hpp `Style::clarity`): graded corner radii, a solid
//             accent selection, pill switches
//   anything else (custom, aether): the four colour keys as written in the ini
// Pure maths with no Windows calls except the registry read in `appsUseLight()`; the wallpaper itself is read by the
// core (wallpaper_seed.hpp) and handed over through a small cache file.
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>
namespace skin {
struct Palette {
    COLORREF bg = 0, fg = 0, accent = 0, muted = 0;
};
struct Seed {
    bool valid = false;
    float hue = 265.f;    // degrees, OKLCH
    float chroma = 0.f;
};
// ---- OKLab ----------------------------------------------------------------------------------------------------
struct Lch {
    float l, c, h;
};
inline float toLinear(float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); }
inline float fromLinear(float v) { return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.f / 2.4f) - 0.055f; }
inline Lch toLch(COLORREF c) {
    float r = toLinear(GetRValue(c) / 255.f), g = toLinear(GetGValue(c) / 255.f), b = toLinear(GetBValue(c) / 255.f);
    float l = std::cbrt(0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b);
    float m = std::cbrt(0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b);
    float s = std::cbrt(0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b);
    float L = 0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s;
    float A = 1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s;
    float B = 0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s;
    float h = std::atan2(B, A) * 180.f / 3.14159265f;
    return {L, std::sqrt(A * A + B * B), h < 0 ? h + 360.f : h};
}
// False when the colour is outside sRGB (the caller then lowers the chroma).
inline bool fromLch(float L, float C, float h, COLORREF& out) {
    float a = C * std::cos(h * 3.14159265f / 180.f), b = C * std::sin(h * 3.14159265f / 180.f);
    float l = L + 0.3963377774f * a + 0.2158037573f * b, m = L - 0.1055613458f * a - 0.0638541728f * b,
          s = L - 0.0894841775f * a - 1.2914855480f * b;
    l = l * l * l;
    m = m * m * m;
    s = s * s * s;
    float r = 4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s;
    float g = -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s;
    float bl = -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s;
    bool inside = r >= -0.0005f && r <= 1.0005f && g >= -0.0005f && g <= 1.0005f && bl >= -0.0005f && bl <= 1.0005f;
    auto byte = [](float v) { return (int)std::lround(std::clamp(fromLinear(std::clamp(v, 0.f, 1.f)), 0.f, 1.f) * 255.f); };
    out = RGB(byte(r), byte(g), byte(bl));
    return inside;
}
inline COLORREF fromLchClamped(float L, float C, float h) {
    COLORREF out = 0;
    while (C > 0.f && !fromLch(L, C, h, out)) C -= 0.004f; // keep lightness and hue, give up chroma
    if (C <= 0.f) fromLch(L, 0.f, h, out);
    return out;
}
inline float luminance(COLORREF c) {
    return 0.2126f * toLinear(GetRValue(c) / 255.f) + 0.7152f * toLinear(GetGValue(c) / 255.f) +
           0.0722f * toLinear(GetBValue(c) / 255.f);
}
inline float contrast(COLORREF a, COLORREF b) {
    float x = luminance(a), y = luminance(b);
    if (x < y) std::swap(x, y);
    return (x + 0.05f) / (y + 0.05f);
}
inline bool isLight(COLORREF background) { return luminance(background) > 0.35f; }
// ---- Palettes -------------------------------------------------------------------------------------------------
inline Palette light() { return {RGB(0xEE, 0xF0, 0xF6), RGB(0x1F, 0x23, 0x30), RGB(0x2F, 0x62, 0xD0), RGB(0x5C, 0x63, 0x78)}; }
// Moves the lightness of `colour` away from `against` until the contrast ratio is reached (or lightness runs out).
inline COLORREF withContrast(COLORREF colour, COLORREF against, float ratio) {
    auto lch = toLch(colour);
    bool lighter = luminance(against) < 0.4f; // text on a dark background gets lighter, on a light one darker
    for (int step = 0; step < 60 && contrast(colour, against) < ratio; ++step) {
        lch.l = std::clamp(lch.l + (lighter ? 0.01f : -0.01f), 0.f, 1.f);
        colour = fromLchClamped(lch.l, lch.c, lch.h);
    }
    return colour;
}
// `share` of `top` laid over `under` (what a translucent fill composites to).
inline COLORREF over(COLORREF top, COLORREF under, float share) {
    auto mix = [share](int a, int b) { return (int)std::lround(a * share + b * (1.f - share)); };
    return RGB(mix(GetRValue(top), GetRValue(under)), mix(GetGValue(top), GetGValue(under)), mix(GetBValue(top), GetBValue(under)));
}
// Every colour role that is drawn as text, read against the background (WCAG AA for normal text, 4.5:1). Any theme
// (a shipped pack, the user's own colours) goes through this when it is loaded: hue and chroma stay, only the
// lightness moves, so a theme keeps its look and only gets readable.
constexpr float ReadableRatio = 4.5f;
struct Roles {
    COLORREF bg = 0, fg = 0, accent = 0, muted = 0, danger = 0, warning = 0;
};
inline Roles readable(Roles r) {
    r.fg = withContrast(r.fg, r.bg, ReadableRatio);
    r.accent = withContrast(r.accent, r.bg, ReadableRatio);
    r.muted = withContrast(r.muted, r.bg, ReadableRatio);
    r.danger = withContrast(r.danger, r.bg, ReadableRatio);
    r.warning = withContrast(r.warning, r.bg, ReadableRatio);
    return r;
}
// The smallest share of the text colour (at least `share`) whose blend over the background still reads at 4.5:1:
// secondary text is drawn as text at 72 %, which on a low-contrast theme (Solarized, One Dark) fell to 3.6:1.
inline float readableShare(COLORREF fg, COLORREF bg, float share) {
    for (; share < 1.f && contrast(over(fg, bg, share), bg) < ReadableRatio; share += .01f) {}
    return std::min(share, 1.f);
}
// Dark or light scheme tinted by the wallpaper: surfaces take a whisper of the hue, the accent a clear share of it.
inline Palette material(const Seed& seed, bool lightScheme) {
    float hue = seed.valid ? seed.hue : 265.f;
    float chroma = seed.valid ? std::clamp(seed.chroma, 0.07f, 0.16f) : 0.11f;
    Palette p;
    if (lightScheme) {
        p.bg = fromLchClamped(0.965f, 0.016f + chroma * 0.10f, hue);
        p.fg = fromLchClamped(0.24f, 0.02f + chroma * 0.10f, hue);
        p.accent = fromLchClamped(0.50f, chroma * 1.15f, hue);
        p.muted = fromLchClamped(0.50f, 0.03f + chroma * 0.12f, hue);
    } else {
        p.bg = fromLchClamped(0.205f, 0.022f + chroma * 0.16f, hue);
        p.fg = fromLchClamped(0.92f, 0.018f + chroma * 0.08f, hue);
        p.accent = fromLchClamped(0.80f, chroma * 1.05f, hue);
        p.muted = fromLchClamped(0.70f, 0.03f + chroma * 0.12f, hue);
    }
    p.fg = withContrast(p.fg, p.bg, 9.f);
    p.accent = withContrast(p.accent, p.bg, 4.8f);
    p.muted = withContrast(p.muted, p.bg, ReadableRatio);
    return p;
}
// Neutral greys with a system blue; the accent keeps enough contrast to stay readable as text (captions, links).
inline Palette clarity(bool lightScheme) {
    Palette p = lightScheme ? Palette{RGB(0xF5, 0xF5, 0xF7), RGB(0x1D, 0x1D, 0x1F), RGB(0x00, 0x7A, 0xFF), RGB(0x6E, 0x6E, 0x73)}
                            : Palette{RGB(0x1C, 0x1C, 0x1E), RGB(0xF5, 0xF5, 0xF7), RGB(0x0A, 0x84, 0xFF), RGB(0x98, 0x98, 0x9D)};
    // against the background with room to spare: the accent must stay 4:1 on the lighter field and card surfaces too,
    // so the blue gets a little deeper than 007AFF in light and a little lighter than 0A84FF in dark
    p.accent = withContrast(p.accent, p.bg, lightScheme ? 4.9f : 5.1f);
    p.muted = withContrast(p.muted, p.bg, 4.5f);
    return p;
}
// Text drawn on a solid accent fill (selected rows): white unless the accent is too light for it.
inline COLORREF onAccent(COLORREF accent) {
    // 4.5:1 is the WCAG AA bar for normal text; if neither colour reaches it, take the more contrasting one
    const COLORREF white = RGB(255, 255, 255), dark = RGB(0x1D, 0x1D, 0x1F);
    const float cw = contrast(white, accent);
    if (cw >= 4.5f) return white;
    return contrast(dark, accent) > cw ? dark : white;
}
// The two colours of an "on" switch track (system green) and an "off" one, for the scheme of `background`.
inline COLORREF switchOn(COLORREF background) { return isLight(background) ? RGB(0x34, 0xC7, 0x59) : RGB(0x30, 0xD1, 0x58); }
inline COLORREF switchOff(COLORREF background) { return isLight(background) ? RGB(0xD9, 0xD9, 0xDE) : RGB(0x48, 0x48, 0x4D); }
// Alpha of a flat card (menu, tooltip, tray drawer, notification) for `[appearance] popupOpacity` (80..100 %). Without a
// blur the edges of sharp text behind a card stay legible even through 2-3 % of see-through (measured: 97 % lets 6 of 184
// levels of white text through, and the words read), so the see-through share is squared, anchored at the slider's low end:
// 80 % stays 80 %, 90 % becomes 95 %, 97 % becomes 99.5 % (under one level), 100 % stays opaque.
inline float cardAlpha(int percent) {
    float leak = (100.f - std::clamp(percent, 80, 100)) / 100.f;
    return 1.f - leak * leak / .2f;
}
// ---- Dominant hue of an image ---------------------------------------------------------------------------------
// `bgra` is a w*h image (any size; it is sampled on a coarse grid). Pixels that are nearly grey, black or white say
// nothing about the colour of the wallpaper and are skipped; the rest vote for their hue weighted by chroma.
inline Seed seedFromPixels(const uint32_t* bgra, int w, int h) {
    Seed seed;
    if (!bgra || w <= 0 || h <= 0) return seed;
    const int bins = 24;
    double weight[bins]{}, chromaSum[bins]{}, sx[bins]{}, sy[bins]{};
    int stepX = std::max(1, w / 64), stepY = std::max(1, h / 64);
    for (int y = 0; y < h; y += stepY)
        for (int x = 0; x < w; x += stepX) {
            uint32_t p = bgra[(size_t)y * w + x];
            auto lch = toLch(RGB((p >> 16) & 255, (p >> 8) & 255, p & 255));
            if (lch.c < 0.04f || lch.l < 0.22f || lch.l > 0.94f) continue;
            int bin = std::min(bins - 1, (int)(lch.h / (360.f / bins)));
            double wgt = lch.c;
            weight[bin] += wgt;
            chromaSum[bin] += lch.c * wgt;
            sx[bin] += std::cos(lch.h * 3.14159265 / 180.0) * wgt;
            sy[bin] += std::sin(lch.h * 3.14159265 / 180.0) * wgt;
        }
    int best = -1;
    double bestScore = 0;
    for (int i = 0; i < bins; ++i) { // a hue spread over two neighbouring bins still wins as one
        double score = weight[i] + 0.5 * (weight[(i + 1) % bins] + weight[(i + bins - 1) % bins]);
        if (score > bestScore) { bestScore = score; best = i; }
    }
    if (best < 0 || bestScore < 1.0) return seed;
    double x = 0, y = 0, total = 0, chroma = 0;
    for (int d = -1; d <= 1; ++d) {
        int i = (best + d + bins) % bins;
        x += sx[i];
        y += sy[i];
        total += weight[i];
        chroma += chromaSum[i];
    }
    float hue = (float)(std::atan2(y, x) * 180.0 / 3.14159265);
    seed.hue = hue < 0 ? hue + 360.f : hue;
    seed.chroma = total > 0 ? (float)(chroma / total) : 0.f;
    seed.valid = true;
    return seed;
}
// `[appearance] accentFrom=wallpaper` (13.11.2026): any palette keeps its surfaces and text, the accent takes the hue of the
// wallpaper, as light or dark as the background needs, and reads at 4.8:1 on it like the accent of `material`.
inline COLORREF wallpaperAccent(const Seed& seed, COLORREF bg) {
    float chroma = std::clamp(seed.chroma * 1.1f, 0.08f, 0.17f);
    return withContrast(fromLchClamped(isLight(bg) ? 0.52f : 0.78f, chroma, seed.hue), bg, 4.8f);
}
// ---- Settings -------------------------------------------------------------------------------------------------
inline std::wstring cachePath() {
    wchar_t base[MAX_PATH]{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    return std::wstring(base) + L"\\NotNow\\wallpaper-seed.ini";
}
inline Seed readSeed() {
    Seed seed;
    auto path = cachePath();
    if (GetPrivateProfileIntW(L"seed", L"valid", 0, path.c_str()) != 1) return seed;
    seed.valid = true;
    seed.hue = GetPrivateProfileIntW(L"seed", L"hue", 2650, path.c_str()) / 10.f;
    seed.chroma = GetPrivateProfileIntW(L"seed", L"chroma", 110, path.c_str()) / 1000.f;
    return seed;
}
// Windows "Choose your default app mode"; light when the value is missing, like Windows itself.
inline bool appsUseLight() {
    DWORD value = 1, size = sizeof(value);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme",
                 RRF_RT_REG_DWORD, nullptr, &value, &size);
    return value != 0;
}
// The palette a theme name stands for; `fixed` is false for names that leave the colours to the four ini keys.
inline bool resolve(const std::wstring& name, Palette& out) {
    if (name == L"light") {
        out = light();
        return true;
    }
    if (name == L"material") {
        out = material(readSeed(), appsUseLight());
        return true;
    }
    if (name == L"clarity") {
        out = clarity(appsUseLight());
        return true;
    }
    return false;
}
// Themes whose colours follow the Windows light/dark app mode (the core reloads when it flips).
inline bool followsAppMode(const std::wstring& name) { return name == L"material" || name == L"clarity"; }
} // namespace skin
