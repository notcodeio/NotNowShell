#include "../src/skin.hpp"
#include <iostream>
#include <stdexcept>

static unsigned checks = 0;
static void check(bool condition, const char* message) {
    ++checks;
    if (!condition) throw std::runtime_error(message);
}
static skin::Lch lch(COLORREF c) { return skin::toLch(c); }
int main() {
    try {
        // OKLab round trip: a colour converted to OKLCH and back comes out within a rounding step
        for (int r = 0; r < 256; r += 51)
            for (int g = 0; g < 256; g += 51)
                for (int b = 0; b < 256; b += 51) {
                    auto c = RGB(r, g, b);
                    auto l = lch(c);
                    COLORREF back = 0;
                    skin::fromLch(l.l, l.c, l.h, back);
                    check(std::abs((int)GetRValue(back) - r) <= 1 && std::abs((int)GetGValue(back) - g) <= 1 &&
                              std::abs((int)GetBValue(back) - b) <= 1, "OKLCH round trip");
                }
        check(skin::contrast(RGB(0, 0, 0), RGB(255, 255, 255)) > 20.9f, "black on white is 21:1");
        // every theme keeps text readable: foreground 7:1 (the generator aims higher), accent 4.5:1, muted 3:1
        auto readable = [](const skin::Palette& p, const char* name) {
            check(skin::contrast(p.fg, p.bg) >= 7.f, name);
            check(skin::contrast(p.accent, p.bg) >= 4.5f, name);
            check(skin::contrast(p.muted, p.bg) >= 3.f, name);
        };
        readable(skin::light(), "light palette contrast");
        for (int hue = 0; hue < 360; hue += 10)
            for (float chroma : {0.04f, 0.10f, 0.20f})
                for (bool lightScheme : {false, true}) {
                    skin::Seed seed;
                    seed.valid = true;
                    seed.hue = (float)hue;
                    seed.chroma = chroma;
                    auto p = skin::material(seed, lightScheme);
                    readable(p, lightScheme ? "material light contrast" : "material dark contrast");
                    check(skin::isLight(p.bg) == lightScheme, "scheme decides background lightness");
                }
        // the accent really follows the hue of the seed
        for (int hue : {30, 120, 200, 300}) {
            skin::Seed seed;
            seed.valid = true;
            seed.hue = (float)hue;
            seed.chroma = 0.12f;
            auto accent = lch(skin::material(seed, false).accent);
            float diff = std::fabs(accent.h - (float)hue);
            if (diff > 180.f) diff = 360.f - diff;
            check(diff < 12.f, "accent hue follows the wallpaper hue");
        }
        // no wallpaper hue: the default blue
        auto fallback = skin::material(skin::Seed{}, false);
        check(skin::contrast(fallback.fg, fallback.bg) >= 7.f, "fallback palette is readable");
        // seed from pixels: a mostly red picture gives a red hue, grey and black give nothing
        {
            std::vector<uint32_t> red(100 * 100, 0xFFC03030u), grey(100 * 100, 0xFF808080u), dark(100 * 100, 0xFF101010u);
            auto fromRed = skin::seedFromPixels(red.data(), 100, 100);
            check(fromRed.valid && (fromRed.hue < 40.f || fromRed.hue > 340.f), "red picture, red hue");
            check(!skin::seedFromPixels(grey.data(), 100, 100).valid, "grey picture has no hue");
            check(!skin::seedFromPixels(dark.data(), 100, 100).valid, "dark picture has no hue");
            // a small coloured patch on a large grey field still wins over the grey
            std::vector<uint32_t> mixed(100 * 100, 0xFF808080u);
            for (int y = 0; y < 40; ++y)
                for (int x = 0; x < 40; ++x) mixed[y * 100 + x] = 0xFF2060C0u; // blue
            auto fromMixed = skin::seedFromPixels(mixed.data(), 100, 100);
            check(fromMixed.valid && fromMixed.hue > 230.f && fromMixed.hue < 280.f, "coloured patch gives the hue");
            // two hues: the one with more weight wins
            std::vector<uint32_t> two(100 * 100, 0xFF3070C0u);
            for (int y = 0; y < 100; ++y)
                for (int x = 0; x < 20; ++x) two[y * 100 + x] = 0xFFC03030u;
            auto fromTwo = skin::seedFromPixels(two.data(), 100, 100);
            check(fromTwo.valid && fromTwo.hue > 230.f && fromTwo.hue < 280.f, "the larger area wins");
        }
        check(!skin::seedFromPixels(nullptr, 10, 10).valid && !skin::seedFromPixels(nullptr, 0, 0).valid, "empty input");
        std::cout << checks << " skin checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cout << "FAIL " << e.what() << '\n';
        return 1;
    }
}
