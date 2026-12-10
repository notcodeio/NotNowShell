#pragma once
// Palette and contrast checks for palettegen (a theme built from a picture). No files and no WIC:
// the pixels are filled here, the way skin.cpp already checks seedFromPixels.
#include "../src/palette_gen.hpp"

template <class Check> void runPaletteGenTests(Check check) {
    auto pixel = [](int red, int green, int blue) {
        return (0xFFu << 24) | ((unsigned)red << 16) | ((unsigned)green << 8) | (unsigned)blue;
    };
    auto fill = [&](int red, int green, int blue, int side = 32) {
        std::vector<uint32_t> pixels((size_t)side * side, pixel(red, green, blue));
        return pixels;
    };
    auto apart = [](float a, float b) {
        float d = std::fabs(a - b);
        return d > 180.f ? 360.f - d : d;
    };
    auto readable = [&](const palettegen::Result& theme, const char* name) {
        check(theme.ok, name);
        check(skin::contrast(theme.foreground, theme.background) >= 7.f, name);
        check(skin::contrast(theme.accent, theme.background) >= 4.5f, name);
        check(skin::contrast(theme.muted, theme.background) >= 4.5f, name);
        check(skin::contrast(theme.danger, theme.background) >= 4.5f, name);
        check(skin::contrast(theme.warning, theme.background) >= 4.5f, name);
        check(skin::contrast(theme.border, theme.background) >= 3.f, name);
        check(skin::contrast(theme.border2, theme.background) >= 3.f, name);
        check(skin::contrast(theme.background, theme.accent) >= 4.5f, name); // text drawn on a solid accent
        check(skin::isLight(theme.background) == theme.light, name);
    };

    check(!palettegen::fromPixels(nullptr, 8, 8, palettegen::Scheme::Auto).ok, "palette: empty input");
    check(!palettegen::fromPixels(nullptr, 0, 0, palettegen::Scheme::Auto).ok, "palette: zero size");
    auto red = fill(200, 36, 36), blue = fill(32, 96, 220);
    check(!palettegen::fromPixels(red.data(), 0, 32, palettegen::Scheme::Auto).ok, "palette: no width");

    auto redTheme = palettegen::fromPixels(red.data(), 32, 32, palettegen::Scheme::Auto);
    auto blueTheme = palettegen::fromPixels(blue.data(), 32, 32, palettegen::Scheme::Auto);
    readable(redTheme, "palette: red picture contrast");
    readable(blueTheme, "palette: blue picture contrast");
    check(!redTheme.light && !blueTheme.light, "palette: saturated mid pictures stay dark");
    auto redHue = skin::toLch(redTheme.accent).h, blueHue = skin::toLch(blueTheme.accent).h;
    auto sourceRed = skin::toLch(RGB(200, 36, 36)).h, sourceBlue = skin::toLch(RGB(32, 96, 220)).h;
    check(apart(redHue, sourceRed) < 18.f, "palette: a red picture gives a red accent");
    check(apart(blueHue, sourceBlue) < 18.f, "palette: a blue picture gives a blue accent");
    check(apart(redHue, blueHue) > 40.f, "palette: red and blue pictures do not share an accent");

    auto again = palettegen::fromPixels(red.data(), 32, 32, palettegen::Scheme::Auto);
    check(again.background == redTheme.background && again.foreground == redTheme.foreground && again.accent == redTheme.accent &&
              again.muted == redTheme.muted && again.border == redTheme.border && again.border2 == redTheme.border2,
          "palette: the same picture gives the same theme");
    auto small = fill(200, 36, 36, 4);
    auto fromSmall = palettegen::fromPixels(small.data(), 4, 4, palettegen::Scheme::Auto);
    check(fromSmall.accent == redTheme.accent && fromSmall.background == redTheme.background, "palette: size does not change a flat colour");

    auto paper = fill(236, 232, 224);
    auto lightTheme = palettegen::fromPixels(paper.data(), 32, 32, palettegen::Scheme::Auto);
    readable(lightTheme, "palette: bright picture contrast");
    check(lightTheme.light, "palette: a bright picture becomes a light theme");
    auto forced = palettegen::fromPixels(red.data(), 32, 32, palettegen::Scheme::Light);
    readable(forced, "palette: forced light contrast");
    check(forced.light && skin::isLight(forced.background), "palette: light can be forced on a dark picture");
    auto forcedDark = palettegen::fromPixels(paper.data(), 32, 32, palettegen::Scheme::Dark);
    readable(forcedDark, "palette: forced dark contrast");
    check(!forcedDark.light && !skin::isLight(forcedDark.background), "palette: dark can be forced on a bright picture");

    auto grey = fill(128, 128, 128);
    auto greyTheme = palettegen::fromPixels(grey.data(), 32, 32, palettegen::Scheme::Auto);
    readable(greyTheme, "palette: grey picture still readable");
    check(!greyTheme.light, "palette: mid grey is a dark theme");
    auto greyHue = skin::toLch(greyTheme.accent).h;
    check(greyHue > 220.f && greyHue < 290.f, "palette: a grey picture gets a blue accent");

    std::vector<uint32_t> mixed(48 * 48, pixel(16, 28, 80));
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x) mixed[y * 48 + x] = pixel(230, 110, 24);
    auto mixedTheme = palettegen::fromPixels(mixed.data(), 48, 48, palettegen::Scheme::Auto);
    readable(mixedTheme, "palette: two-colour picture contrast");
    check(apart(skin::toLch(mixedTheme.accent).h, skin::toLch(RGB(230, 110, 24)).h) < 22.f,
          "palette: the vivid patch becomes the accent");

    check(palettegen::schemeOf(L"dark") == palettegen::Scheme::Dark && palettegen::schemeOf(L"light") == palettegen::Scheme::Light &&
              palettegen::schemeOf(L"auto") == palettegen::Scheme::Auto && palettegen::schemeOf(L"nope") == palettegen::Scheme::Auto,
          "palette: scheme names");
    auto keys = palettegen::assignments(redTheme, false);
    int colours = 0, cleared = 0;
    bool custom = false, accentFrom = false, frame = false;
    for (const auto& item : keys) {
        if (item.section == std::wstring(L"appearance") && item.key == std::wstring(L"palette") && item.value == L"custom") custom = true;
        if (item.key == std::wstring(L"accentFrom") && item.value == L"theme") accentFrom = true;
        if (item.section == std::wstring(L"windows") && item.key == std::wstring(L"activeBorder") && item.value == L"1") frame = true;
        bool colourKey = item.key == std::wstring(L"background") || item.key == std::wstring(L"foreground") ||
                         item.key == std::wstring(L"accent") || item.key == std::wstring(L"muted") ||
                         item.key == std::wstring(L"danger") || item.key == std::wstring(L"warning") ||
                         item.key == std::wstring(L"borderColor") || item.key == std::wstring(L"borderColor2");
        if (item.value.empty()) {
            ++cleared;
            check(item.key == std::wstring(L"panelBackground") || item.key == std::wstring(L"panelText") ||
                      item.key == std::wstring(L"panelBorderColor"),
                  "palette: only panel colours are cleared");
        } else if (colourKey) {
            ++colours;
            check(item.value.size() == 6 && item.value.find_first_not_of(L"0123456789ABCDEF") == std::wstring::npos,
                  "palette: colours are hex");
        }
    }
    check(custom && accentFrom && frame && colours >= 8 && cleared == 3, "palette: the theme writes colours, accent and frame");
    int panelKeys = 0;
    for (const auto& item : palettegen::assignments(redTheme, true))
        if (std::wstring(item.key).rfind(L"panel", 0) == 0) ++panelKeys;
    check(panelKeys == 0, "palette: keeping the panel leaves its colours alone");
}
