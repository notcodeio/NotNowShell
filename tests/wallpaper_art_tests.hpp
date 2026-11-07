#pragma once
// Unit checks for wallpaper_art.hpp (wallpapers NotNow draws, 7.11.2026) and the looks shipped in config/themes/look-*.
#include "../src/wallpaper_art.hpp"
#include "../src/theme_pack.hpp"

template <class Check> void runWallpaperArtTests(Check check) {
    using namespace wallart;
    Style style = Style::Aurora;
    std::uint32_t seed = 0;
    check(parseSpec(L"art:waves:42", style, seed) && style == Style::Waves && seed == 42, "art: a spec names a style and a seed");
    check(!parseSpec(L"art:picture:1", style, seed) && !parseSpec(L"art:waves:", style, seed) && !parseSpec(L"art:waves:-3", style, seed) &&
              !parseSpec(L"art:waves:1234567890", style, seed) && !parseSpec(L"C:\\wall.png", style, seed) && !parseSpec(L"art:odd:1", style, seed),
          "art: anything but a known style with up to nine digits is refused (the picture style needs a file)");
    check(spec(Style::Rain, 7) == L"art:rain:7", "art: spec() writes what parseSpec() reads");

    Colors theme{0x261B1A, 0xF5CAC0, 0xF7A27A, 0x895F56}; // Tokyo Night, COLORREF
    auto key = keyOf(L"art:glow:5", theme);
    Colors back{};
    check(key == L"art:glow:5#1A1B26.C0CAF5.7AA2F7.565F89", "art: the layer key carries the theme colours as RRGGBB");
    check(parseKey(key, style, seed, back) && style == Style::Glow && seed == 5 && back.bg == theme.bg && back.fg == theme.fg &&
              back.accent == theme.accent && back.muted == theme.muted, "art: the key gives style, seed and colours back");
    Colors other = theme;
    other.accent = 0x3DDC84;
    check(keyOf(L"art:glow:5", other) != key, "art: another theme gives another key (the picture is drawn again)");
    check(!parseKey(L"art:glow:5", style, seed, back), "art: a spec without colours is not a layer key");

    check(rampChar(0.f) == L' ' && rampChar(1.f) == L'@' && rampChar(1.f, true) == L'$', "art: empty to full ink on both ramps");

    // Every style draws, the same seed draws the same picture, another seed another one.
    for (auto s : {Style::Aurora, Style::Waves, Style::Glow, Style::Ascii, Style::Rain}) {
        Request q;
        q.style = s;
        q.colors = theme;
        q.width = 320;
        q.height = 180;
        q.seed = 3;
        std::vector<std::uint32_t> first, again, changed;
        bool drawn = wallart::render(q, first) && wallart::render(q, again);
        q.seed = 4;
        drawn = drawn && wallart::render(q, changed);
        check(drawn && first.size() == 320u * 180u && first == again && first != changed,
              (std::string("art: ") + std::string(styleName(s), styleName(s) + wcslen(styleName(s))) + " draws, repeatably per seed").c_str());
        bool opaque = std::all_of(first.begin(), first.end(), [](std::uint32_t p) { return (p >> 24) == 255; });
        check(opaque, "art: every pixel is opaque (the layer takes the buffer as premultiplied)");
    }
    Request tiny;
    tiny.width = 8;
    std::vector<std::uint32_t> none;
    check(!wallart::render(tiny, none), "art: a size out of range is refused");

    // A picture into characters: a dark left half and a bright right half.
    std::vector<std::uint32_t> picture(8 * 2);
    for (int i = 0; i < 16; ++i) picture[i] = (i % 8) < 4 ? 0xFF101010U : 0xFFF0F0F0U;
    auto own = pictureCells(picture, 8, 2, theme, true), themed = pictureCells(picture, 8, 2, theme, false);
    check(own[0].ch == L' ' && own[7].ch == L'$', "art: dark parts stay empty, bright parts get the fullest character");
    check(own[7].colour != themed[7].colour, "art: a picture's own colours or the theme's");

    // Theme packs accept a drawn wallpaper, and every shipped look is valid.
    namespace fs = std::filesystem;
    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    fs::path themes;
    for (auto folder = fs::path(exe).parent_path(); !folder.empty() && folder != folder.root_path(); folder = folder.parent_path())
        if (fs::exists(folder / L"config" / L"themes")) {
            themes = folder / L"config" / L"themes";
            break;
        }
    check(!themes.empty(), "art: config/themes found next to the test");
    if (themes.empty()) return;
    int looks = 0;
    for (auto& pack : themepack::scan({{themes, false}})) {
        if (pack.id.rfind(L"look-", 0) != 0) continue;
        ++looks;
        bool drawnWallpaper = false, corners = false;
        for (auto& change : pack.changes) {
            drawnWallpaper |= change.section == L"wallpapers" && change.key == L"default" && parseSpec(change.value, style, seed);
            corners |= change.section == L"windows" && change.key == L"corners";
        }
        check(pack.problem.empty() && drawnWallpaper && corners && !pack.preview.empty(),
              "art: a shipped look is valid, sets a drawn wallpaper and window corners, and has a preview");
    }
    check(looks == 5, "art: five looks ship");
}
