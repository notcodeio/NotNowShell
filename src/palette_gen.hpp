#pragma once
// A colour theme built from a picture, in the spirit of pywal and wallust.
//
// The picture is quantised with a median cut in OKLab: the same family as ColorThief, which pywal's
// haishoku backend and wallust's image backends are built on. The cut is deterministic (no random
// seed), so the same picture always yields the same theme, and it needs no library beyond the
// colour maths already in skin.hpp. Windows Imaging Component only decodes the file (wallpaper_theme.hpp);
// this header never touches it.
//
// Roles are then placed on those colours. Lightness moves until body text clears 7:1 and every other
// text role clears WCAG AA for normal text (4.5:1, skin::ReadableRatio). Hue and, as far as gamut
// allows, chroma stay, so the theme still looks like the picture. A grey picture gets a calm blue
// accent so the shell still has one.
//
// `Scheme::Auto` is light when the average relative luminance of the samples is at least 0.5
// (a bright picture) and dark otherwise. `Light` and `Dark` force the variant.
#include "skin.hpp"
#include <cstdio>
#include <string>
#include <vector>
namespace palettegen {
enum class Scheme { Auto, Dark, Light };
struct Result {
    bool ok = false;
    bool light = false; // the variant that was produced
    COLORREF background = 0, foreground = 0, accent = 0, muted = 0, danger = 0, warning = 0;
    COLORREF border = 0, border2 = 0; // the frame of the window in front (a second colour makes a gradient)
};
struct Assignment {
    const wchar_t* section;
    const wchar_t* key;
    std::wstring value;
};
inline Scheme schemeOf(const std::wstring& text) {
    if (text == L"dark") return Scheme::Dark;
    if (text == L"light") return Scheme::Light;
    return Scheme::Auto;
}
inline const wchar_t* schemeName(Scheme scheme) {
    if (scheme == Scheme::Dark) return L"dark";
    if (scheme == Scheme::Light) return L"light";
    return L"auto";
}
inline std::wstring hex(COLORREF colour) {
    wchar_t text[8];
    swprintf(text, 8, L"%02X%02X%02X", GetRValue(colour), GetGValue(colour), GetBValue(colour));
    return text;
}
inline float wrapHue(float hue) {
    while (hue < 0.f) hue += 360.f;
    while (hue >= 360.f) hue -= 360.f;
    return hue;
}
inline float hueDistance(float a, float b) {
    float d = std::fabs(a - b);
    return d > 180.f ? 360.f - d : d;
}
// The keys a generated theme writes. Empty values clear a panel colour so the bar follows the theme
// (`keepPanel` leaves those keys out: the user's "themes keep my panel" lock).
inline std::vector<Assignment> assignments(const Result& theme, bool keepPanel) {
    std::vector<Assignment> out;
    auto add = [&](const wchar_t* section, const wchar_t* key, std::wstring value) {
        out.push_back({section, key, std::move(value)});
    };
    add(L"appearance", L"palette", L"custom");
    add(L"appearance", L"background", hex(theme.background));
    add(L"appearance", L"foreground", hex(theme.foreground));
    add(L"appearance", L"accent", hex(theme.accent));
    add(L"appearance", L"muted", hex(theme.muted));
    add(L"appearance", L"danger", hex(theme.danger));
    add(L"appearance", L"warning", hex(theme.warning));
    add(L"appearance", L"accentFrom", L"theme"); // the generated accent, not the single wallpaper hue
    add(L"windows", L"activeBorder", L"1");      // the coloured frame is part of this look
    add(L"windows", L"borderColor", hex(theme.border));
    add(L"windows", L"borderColor2", hex(theme.border2));
    if (!keepPanel) {
        add(L"appearance", L"panelBackground", L"");
        add(L"appearance", L"panelText", L"");
        add(L"appearance", L"panelBorderColor", L"");
    }
    return out;
}
inline Result fromPixels(const uint32_t* bgra, int w, int h, Scheme scheme) {
    Result out;
    if (!bgra || w <= 0 || h <= 0 || w > 16384 || h > 16384) return out;
    int step = 1;
    while (step < w && step < h &&
           (long long)((w + step - 1) / step) * ((h + step - 1) / step) > 4096)
        ++step;
    struct Sample {
        float L, a, b;
    };
    std::vector<Sample> samples;
    samples.reserve((size_t)((w / step + 1) * (h / step + 1)));
    double luminanceSum = 0;
    for (int y = 0; y < h; y += step)
        for (int x = 0; x < w; x += step) {
            uint32_t pixel = bgra[(size_t)y * (size_t)w + x];
            COLORREF colour = RGB((pixel >> 16) & 255, (pixel >> 8) & 255, pixel & 255);
            auto lch = skin::toLch(colour);
            float rad = lch.h * 3.14159265f / 180.f;
            samples.push_back({lch.l, lch.c * std::cos(rad), lch.c * std::sin(rad)});
            luminanceSum += skin::luminance(colour);
        }
    if (samples.empty()) return out;
    float meanY = (float)(luminanceSum / (double)samples.size());
    bool light = scheme == Scheme::Light || (scheme == Scheme::Auto && meanY >= 0.5f);

    // Median cut. Each box is a range of `order`. The channel with the widest spread is split at its
    // median; a and b are stretched a little so a colourful picture splits on hue, not only on lightness.
    std::vector<int> order(samples.size());
    for (int i = 0; i < (int)samples.size(); ++i) order[i] = i;
    struct Box {
        int begin = 0, end = 0;
        float l0 = 0, l1 = 0, a0 = 0, a1 = 0, b0 = 0, b1 = 0;
        int count() const { return end - begin; }
    };
    auto bounds = [&](Box& box) {
        box.l0 = box.a0 = box.b0 = 1e9f;
        box.l1 = box.a1 = box.b1 = -1e9f;
        for (int i = box.begin; i < box.end; ++i) {
            const auto& sample = samples[order[i]];
            box.l0 = std::min(box.l0, sample.L);
            box.l1 = std::max(box.l1, sample.L);
            box.a0 = std::min(box.a0, sample.a);
            box.a1 = std::max(box.a1, sample.a);
            box.b0 = std::min(box.b0, sample.b);
            box.b1 = std::max(box.b1, sample.b);
        }
    };
    auto spread = [](const Box& box) {
        float rl = box.l1 - box.l0, ra = (box.a1 - box.a0) * 2.2f, rb = (box.b1 - box.b0) * 2.2f;
        return std::max(rl, std::max(ra, rb));
    };
    Box root;
    root.end = (int)order.size();
    bounds(root);
    std::vector<Box> boxes{root};
    for (int made = 1; made < 8; ++made) {
        int pick = -1;
        float best = 0.02f; // below this the box is one flat colour and a split would change nothing
        for (int i = 0; i < (int)boxes.size(); ++i) {
            if (boxes[i].count() < 8) continue;
            float score = spread(boxes[i]) * std::sqrt((float)boxes[i].count());
            if (score > best) { best = score; pick = i; }
        }
        if (pick < 0) break;
        Box box = boxes[pick];
        float rl = box.l1 - box.l0, ra = (box.a1 - box.a0) * 2.2f, rb = (box.b1 - box.b0) * 2.2f;
        int axis = ra >= rl && ra >= rb ? 1 : rb >= rl ? 2 : 0;
        auto coord = [&](int index) {
            const auto& sample = samples[index];
            return axis == 0 ? sample.L : axis == 1 ? sample.a : sample.b;
        };
        std::sort(order.begin() + box.begin, order.begin() + box.end, [&](int i, int j) {
            float di = coord(i), dj = coord(j);
            if (di < dj) return true;
            if (dj < di) return false;
            return i < j;
        });
        int mid = box.begin + box.count() / 2;
        Box left{box.begin, mid}, right{mid, box.end};
        bounds(left);
        bounds(right);
        boxes[pick] = left;
        boxes.push_back(right);
    }
    struct Swatch {
        float L, c, h;
        int count;
    };
    std::vector<Swatch> swatches;
    for (const auto& box : boxes) {
        if (box.count() <= 0) continue;
        double l = 0, x = 0, y = 0, chroma = 0;
        for (int i = box.begin; i < box.end; ++i) {
            const auto& sample = samples[order[i]];
            float c = std::sqrt(sample.a * sample.a + sample.b * sample.b);
            float h = std::atan2(sample.b, sample.a);
            l += sample.L;
            chroma += c;
            x += std::cos(h) * (double)c;
            y += std::sin(h) * (double)c;
        }
        double n = box.count();
        float hue = (float)(std::atan2(y, x) * 180.0 / 3.14159265);
        swatches.push_back({(float)(l / n), (float)(chroma / n), hue < 0 ? hue + 360.f : hue, box.count()});
    }
    if (swatches.empty()) return out;
    const Swatch* vivid = &swatches[0];
    for (const auto& swatch : swatches)
        if (swatch.c > vivid->c) vivid = &swatch;
    float accentH = vivid->c >= 0.04f ? vivid->h : 255.f;
    float accentC = vivid->c >= 0.04f ? std::clamp(vivid->c, 0.08f, 0.16f) : 0.11f;
    float bgC = std::min(accentC * 0.22f, light ? 0.018f : 0.028f);
    COLORREF background = skin::fromLchClamped(light ? 0.955f : 0.185f, bgC, accentH);
    auto tone = [&](float lightness, float chroma, float hue, float ratio) {
        return skin::withContrast(skin::fromLchClamped(lightness, chroma, hue), background, ratio);
    };
    COLORREF foreground = tone(light ? 0.22f : 0.93f, 0.015f, accentH, 8.f);
    COLORREF accent = tone(light ? 0.46f : 0.74f, accentC, accentH, 4.8f);
    COLORREF muted = tone(light ? 0.40f : 0.72f, 0.02f, accentH, skin::ReadableRatio);
    float dangerH = 25.f, dangerC = 0.14f, warningH = 95.f, warningC = 0.13f, dangerScore = 0, warningScore = 0;
    for (const auto& swatch : swatches) {
        if (swatch.c < 0.05f) continue;
        if ((hueDistance(swatch.h, 25.f) <= 22.f || hueDistance(swatch.h, 0.f) <= 14.f) && swatch.c > dangerScore) {
            dangerH = swatch.h;
            dangerC = std::clamp(swatch.c, 0.10f, 0.16f);
            dangerScore = swatch.c;
        }
        if (hueDistance(swatch.h, 95.f) <= 24.f && swatch.c > warningScore) {
            warningH = swatch.h;
            warningC = std::clamp(swatch.c, 0.10f, 0.16f);
            warningScore = swatch.c;
        }
    }
    COLORREF danger = tone(light ? 0.48f : 0.66f, dangerC, dangerH, skin::ReadableRatio);
    COLORREF warning = tone(light ? 0.55f : 0.80f, warningC, warningH, skin::ReadableRatio);
    float borderH = wrapHue(accentH + 32.f), borderC = accentC, borderScore = 0;
    for (const auto& swatch : swatches) {
        if (swatch.c < 0.05f || hueDistance(swatch.h, accentH) < 16.f) continue;
        if (swatch.c > borderScore) {
            borderScore = swatch.c;
            borderH = swatch.h;
            borderC = std::clamp(swatch.c, 0.08f, 0.16f);
        }
    }
    COLORREF border = tone(light ? 0.48f : 0.70f, borderC, borderH, 3.f);
    COLORREF border2 = tone(light ? 0.58f : 0.62f, borderC * 0.9f, wrapHue(borderH + 40.f), 3.f);
    auto roles = skin::readable({background, foreground, accent, muted, danger, warning});
    out.ok = true;
    out.light = light;
    out.background = roles.bg;
    out.foreground = roles.fg;
    out.accent = roles.accent;
    out.muted = roles.muted;
    out.danger = roles.danger;
    out.warning = roles.warning;
    out.border = border;
    out.border2 = border2;
    return out;
}
} // namespace palettegen
