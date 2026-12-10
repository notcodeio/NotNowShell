#include "../src/skin.hpp"
#include "../src/icon_pixels.hpp"
#include "../src/windows_mode.hpp"
#include "palette_gen_tests.hpp"
#include <filesystem>
#include <fstream>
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
        // the derived colours every window uses stay readable too: text on cards (chrome), on fields, the accent on both,
        // dimmed text (fg at the kit's 72% over the background) and the label on a primary button (bg on accent)
        auto mixc = [](COLORREF a, COLORREF b, int percent) {
            auto m = [&](int x, int y) { return (x * (100 - percent) + y * percent) / 100; };
            return RGB(m(GetRValue(a), GetRValue(b)), m(GetGValue(a), GetGValue(b)), m(GetBValue(a), GetBValue(b)));
        };
        auto surfaces = [&](const skin::Palette& p, const char* name) {
            auto chrome = skin::isLight(p.bg) ? RGB(GetRValue(p.bg) * 93 / 100, GetGValue(p.bg) * 93 / 100, GetBValue(p.bg) * 93 / 100)
                                              : RGB(GetRValue(p.bg) * 78 / 100, GetGValue(p.bg) * 78 / 100, GetBValue(p.bg) * 78 / 100);
            auto field = mixc(p.bg, p.fg, 8);
            check(skin::contrast(p.fg, chrome) >= 7.f && skin::contrast(p.fg, field) >= 7.f, name);
            check(skin::contrast(p.accent, chrome) >= 4.f && skin::contrast(p.accent, field) >= 4.f, name);
            check(skin::contrast(p.muted, chrome) >= 3.f && skin::contrast(p.muted, field) >= 3.f, name);
            check(skin::contrast(mixc(p.bg, p.fg, 72), p.bg) >= 4.5f, name);   // dimmed text and hints
            check(skin::contrast(p.bg, p.accent) >= 4.5f, name);               // label on a primary button
        };
        surfaces(skin::light(), "light surfaces readable");
        // clarity: both schemes readable, white text on its selection bar, the scheme follows the Windows app mode
        for (bool lightScheme : {false, true}) {
            auto p = skin::clarity(lightScheme);
            readable(p, lightScheme ? "clarity light contrast" : "clarity dark contrast");
            surfaces(p, lightScheme ? "clarity light surfaces" : "clarity dark surfaces");
            check(skin::isLight(p.bg) == lightScheme, "clarity scheme decides background lightness");
            const float best = std::max(skin::contrast(RGB(255, 255, 255), p.accent), skin::contrast(RGB(0x1D, 0x1D, 0x1F), p.accent));
            check(skin::contrast(skin::onAccent(p.accent), p.accent) >= std::min(4.5f, best), "clarity selection text readable");
            check(skin::switchOn(p.bg) != skin::switchOff(p.bg), "clarity switch states differ");
            auto blue = lch(p.accent);
            check(blue.h > 235.f && blue.h < 275.f, "clarity accent stays a system blue");
        }
        // text on accent: 4.5:1 or the best either colour can do, for the accent of every shipped theme
        {
            namespace fs = std::filesystem;
            unsigned themes = 0;
            for (auto& e : fs::directory_iterator(fs::path(__FILE__).parent_path().parent_path() / "config" / "themes")) {
                std::ifstream in(e.path() / "theme.ini");
                std::string line;
                while (std::getline(in, line)) {
                    if (line.rfind("accent=", 0) != 0 || line.size() < 13) continue;
                    unsigned v = std::stoul(line.substr(7, 6), nullptr, 16);
                    COLORREF a = RGB((v >> 16) & 255, (v >> 8) & 255, v & 255);
                    float best = std::max(skin::contrast(RGB(255, 255, 255), a), skin::contrast(RGB(0x1D, 0x1D, 0x1F), a));
                    check(skin::contrast(skin::onAccent(a), a) >= std::min(4.5f, best) - 1e-3f, e.path().filename().string().c_str());
                    ++themes;
                }
            }
            check(themes >= 14, "theme accents were found");
        }
        check(skin::onAccent(RGB(0xF0, 0xE0, 0x60)) != RGB(255, 255, 255), "a light accent gets dark selection text");
        // card opacity: the low end of the slider keeps its look, near-opaque values let less than one level of white through
        check(std::fabs(skin::cardAlpha(80) - .8f) < 1e-4f && skin::cardAlpha(100) == 1.f, "card opacity ends stay put");
        check(std::fabs(skin::cardAlpha(90) - .95f) < 1e-4f, "card opacity 90 % is 95 % opaque");
        check((1.f - skin::cardAlpha(97)) * 184.f < 1.f && (1.f - skin::cardAlpha(98)) * 184.f < 1.f,
              "97 and 98 % let under one level of white text through a dark card");
        for (int p = 80; p < 100; ++p) check(skin::cardAlpha(p) < skin::cardAlpha(p + 1), "card opacity grows with the setting");
        check(skin::cardAlpha(10) == skin::cardAlpha(80) && skin::cardAlpha(500) == 1.f, "card opacity clamps the setting");
        check(skin::followsAppMode(L"clarity") && skin::followsAppMode(L"material") && !skin::followsAppMode(L"aether"),
              "themes that follow the app mode");
        {
            skin::Palette p;
            check(skin::resolve(L"clarity", p) && skin::contrast(p.fg, p.bg) >= 7.f, "clarity resolves by name");
        }
        for (int hue = 0; hue < 360; hue += 10)
            for (float chroma : {0.04f, 0.10f, 0.20f})
                for (bool lightScheme : {false, true}) {
                    skin::Seed seed;
                    seed.valid = true;
                    seed.hue = (float)hue;
                    seed.chroma = chroma;
                    surfaces(skin::material(seed, lightScheme), lightScheme ? "material light surfaces" : "material dark surfaces");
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
        // monochrome tray icons that would vanish on the bar are recoloured; others stay as they are
        {
            auto make = [](uint8_t r, uint8_t g, uint8_t b, uint8_t a) { // premultiplied BGRA pixels of a 16x16 glyph
                std::vector<uint8_t> px(16 * 16 * 4);
                for (int i = 0; i < 16 * 16; ++i) {
                    px[i * 4 + 0] = (uint8_t)(b * a / 255);
                    px[i * 4 + 1] = (uint8_t)(g * a / 255);
                    px[i * 4 + 2] = (uint8_t)(r * a / 255);
                    px[i * 4 + 3] = a;
                }
                return px;
            };
            const uint32_t darkBar = 0x2A1010, lightBar = 0xEEF0F6, ink = 0xF2D8D8;
            auto blackGlyph = make(10, 10, 10, 255);
            check(iconpixels::adaptToBackground(blackGlyph.data(), 256, darkBar, ink) && blackGlyph[2] > 200,
                  "black glyph on a dark bar becomes light");
            auto whiteGlyph = make(250, 250, 250, 255);
            check(iconpixels::adaptToBackground(whiteGlyph.data(), 256, lightBar, 0x1F2330) && whiteGlyph[2] < 60,
                  "white glyph on a light bar becomes dark");
            auto readable = make(240, 240, 240, 255);
            check(!iconpixels::adaptToBackground(readable.data(), 256, darkBar, ink) && readable[2] == 240, "readable glyph untouched");
            auto coloured = make(200, 40, 40, 255);
            check(!iconpixels::adaptToBackground(coloured.data(), 256, 0x301010, ink) && coloured[2] == 200, "coloured icon untouched");
            auto faint = make(0, 0, 0, 10);
            check(!iconpixels::adaptToBackground(faint.data(), 256, darkBar, ink), "nearly empty icon untouched");
            auto halfAlpha = make(0, 0, 0, 128);
            iconpixels::adaptToBackground(halfAlpha.data(), 256, darkBar, ink);
            check(halfAlpha[3] == 128 && halfAlpha[2] > 100 && halfAlpha[2] <= 128, "alpha is kept, colour stays premultiplied");
        }
        check(!skin::seedFromPixels(nullptr, 10, 10).valid && !skin::seedFromPixels(nullptr, 0, 0).valid, "empty input");
        runPaletteGenTests(check);
        // Windows dark/light mode that follows the theme (windows_mode.hpp): only a test branch of the registry is written
        {
            using winmode::Mode;
            check(winmode::modeOf(L"light", L"") == Mode::Light, "light palette asks for light");
            check(winmode::modeOf(L"aether", L"") == Mode::Dark, "aether asks for dark");
            check(winmode::modeOf(L"material", L"") == Mode::Keep && winmode::modeOf(L"clarity", L"") == Mode::Keep,
                  "material and clarity follow Windows, they do not set it");
            check(winmode::modeOf(L"custom", L"EEF0F6") == Mode::Light, "light background asks for light");
            check(winmode::modeOf(L"custom", L"181B24") == Mode::Dark, "dark background asks for dark");
            check(winmode::modeOf(L"", L"FFFFFF") == Mode::Light, "colours without a palette read by the background");
            check(winmode::modeOf(L"", L"") == Mode::Keep && winmode::modeOf(L"custom", L"") == Mode::Keep, "no colours: Windows left alone");
            check(winmode::modeOf(L"custom", L"zzzzzz") == Mode::Keep && winmode::modeOf(L"custom", L"FFF") == Mode::Keep, "bad colour: left alone");
            winmode::Snapshot parsed;
            check(winmode::parse(winmode::format({1, -1}), parsed) && parsed == winmode::Snapshot{1, -1}, "remembered mode round trip");
            check(!winmode::parse(L"", parsed) && !winmode::parse(L"1", parsed) && !winmode::parse(L"2,0", parsed) && !winmode::parse(L"1,x", parsed),
                  "damaged memory is refused");
            const std::wstring branch = L"Software\\NotNowTest\\Personalize" + std::to_wstring(GetCurrentProcessId());
            SetEnvironmentVariableW(L"NOTNOW_FAKE_PERSONALIZE", branch.c_str());
            check(winmode::key() == branch, "the test branch is used when named");
            check(winmode::read(HKEY_CURRENT_USER, branch.c_str()) == winmode::Snapshot{-1, -1}, "a missing branch reads as missing values");
            check(winmode::write(HKEY_CURRENT_USER, branch.c_str(), {0, 1}) && winmode::read(HKEY_CURRENT_USER, branch.c_str()) == winmode::Snapshot{0, 1},
                  "write and read back apps=dark system=light");
            check(winmode::forMode(Mode::Light, {0, 0}) == winmode::Snapshot{1, 1} && winmode::forMode(Mode::Dark, {1, -1}) == winmode::Snapshot{0, 0} &&
                      winmode::forMode(Mode::Keep, {0, 1}) == winmode::Snapshot{0, 1}, "a mode sets both values, Keep changes nothing");
            auto settled = [&](const winmode::Snapshot& want) {
                for (int wait = 0; wait < 200; ++wait) {
                    if (winmode::read(HKEY_CURRENT_USER, branch.c_str()) == want) return true;
                    Sleep(10);
                }
                return false;
            };
            winmode::applyAsync(winmode::forMode(Mode::Light, {}));
            check(settled({1, 1}), "applyAsync writes light for apps and system");
            winmode::applyAsync(winmode::forMode(Mode::Dark, {}));
            check(settled({0, 0}), "applyAsync writes dark for apps and system");
            winmode::applyAsync({-1, -1}); // giving back a mode that was missing removes the values again
            check(settled({-1, -1}), "a mode that was missing comes back as missing");
            check(winmode::key() != winmode::realKey(), "tests never point at the real key");
            RegDeleteTreeW(HKEY_CURRENT_USER, branch.c_str());
            RegDeleteKeyW(HKEY_CURRENT_USER, L"Software\\NotNowTest"); // only when empty
            SetEnvironmentVariableW(L"NOTNOW_FAKE_PERSONALIZE", nullptr);
        }
        std::cout << checks << " skin checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cout << "FAIL " << e.what() << '\n';
        return 1;
    }
}
