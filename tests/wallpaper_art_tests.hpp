#pragma once
// Unit checks for ASCII wallpaper (wallpaper_art.hpp: a picture into characters; wallpaper_live.hpp: a video as live ASCII)
// and for the looks shipped in config/themes/look-* (7.11.2026).
#include "../src/wallpaper_art.hpp"
#include "../src/theme_pack.hpp"
#include "../src/wallpaper_live.hpp"

template <class Check> void runWallpaperArtTests(Check check) {
    using namespace wallart;
    Colors theme{0x261B1A, 0xF5CAC0, 0xF7A27A, 0x895F56}; // Tokyo Night, COLORREF
    check(rampChar(0.f) == L' ' && rampChar(1.f) == L'$', "ascii: empty to full ink");
    check(colourKey(theme) == L"#1A1B26.C0CAF5.7AA2F7.565F89", "ascii: the colour key spells RRGGBB");

    // A picture into characters: a dark left half and a bright right half.
    std::vector<std::uint32_t> picture(8 * 2);
    for (int i = 0; i < 16; ++i) picture[i] = (i % 8) < 4 ? 0xFF101010U : 0xFFF0F0F0U;
    auto own = pictureCells(picture, 8, 2, theme, true), themed = pictureCells(picture, 8, 2, theme, false);
    check(own[0].ch == L' ' && own[7].ch == L'$', "ascii: dark parts stay empty, bright parts get the fullest character");
    check(own[7].colour != themed[7].colour, "ascii: a picture's own colours or the theme's");

    // Without a picture only the background is drawn (under a live video); a missing picture or an odd size is refused.
    Request plain;
    plain.colors = theme;
    plain.width = 320;
    plain.height = 180;
    std::vector<std::uint32_t> pixels;
    check(wallart::render(plain, pixels) && pixels.size() == 320u * 180u && std::all_of(pixels.begin(), pixels.end(), [](std::uint32_t p) { return (p >> 24) == 255; }),
          "ascii: the background alone is opaque");
    check((pixels.front() & 0xFFFFFF) == 0x1A1B26, "ascii: the background is the theme's");
    Request missing = plain;
    missing.picture = L"Z:\\no\\such\\picture.png";
    Request tiny = plain;
    tiny.width = 8;
    check(!wallart::render(missing, pixels) && !wallart::render(tiny, pixels), "ascii: a missing picture or a size out of range is refused");

    // A video as ASCII: the spec, the layer key with colours and the colour choice, frames sampled onto the grid.
    std::wstring videoPath;
    Colors videoColors{};
    bool videoOwn = false;
    auto key = liveart::videoKey(L"ascii-video:D:\\clips\\sea.mp4", theme, true);
    check(liveart::videoSpec(L"ascii-video:D:\\clips\\sea.mp4", &videoPath) && videoPath == L"D:\\clips\\sea.mp4" && !liveart::videoSpec(L"ascii-video:") &&
              !liveart::videoSpec(L"C:\\wall.png"), "live: a video spec names its file");
    check(key.find(L"~live") != std::wstring::npos && liveart::parseVideoKey(key, videoPath, videoColors, videoOwn) && videoPath == L"D:\\clips\\sea.mp4" &&
              videoOwn && videoColors.accent == theme.accent, "live: the video key gives the file, the theme colours and the colour choice back");
    check(liveart::videoKey(L"ascii-video:D:\\a.mp4", theme, false) != liveart::videoKey(L"ascii-video:D:\\a.mp4", theme, true),
          "live: the colour choice is part of the key (switching it rebuilds the layer)");
    liveart::Scene film;
    film.reset(theme, 640, 360);
    std::vector<std::uint32_t> frame(8 * 4, 0xFF000000U);
    for (int i = 0; i < 4; ++i) frame[i * 8 + 7] = 0xFFFFFFFFU; // a bright right edge
    film.setFrame(frame, 8, 4, false);
    std::vector<liveart::Scene::Lit> shown;
    film.cells(shown);
    bool rightOnly = !shown.empty() && std::all_of(shown.begin(), shown.end(), [&](auto& cell) { return cell.index % film.columns >= film.columns * 7 / 8; });
    check(rightOnly, "live: a video frame is sampled onto the whole grid (dark stays empty, the bright edge is drawn)");
    bool known = std::all_of(shown.begin(), shown.end(), [](auto& cell) { return liveart::glyphs().find(cell.ch) != std::wstring::npos; });
    check(known, "live: every character of a frame is in the atlas");

    // Every shipped look is valid and sets the window look; looks bring no wallpaper of their own.
    namespace fs = std::filesystem;
    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    fs::path themes;
    for (auto folder = fs::path(exe).parent_path(); !folder.empty() && folder != folder.root_path(); folder = folder.parent_path())
        if (fs::exists(folder / L"config" / L"themes")) {
            themes = folder / L"config" / L"themes";
            break;
        }
    check(!themes.empty(), "looks: config/themes found next to the test");
    if (themes.empty()) return;
    int looks = 0;
    for (auto& pack : themepack::scan({{themes, false}})) {
        if (pack.id.rfind(L"look-", 0) != 0) continue;
        ++looks;
        bool wallpaper = false, corners = false;
        for (auto& change : pack.changes) {
            wallpaper |= change.section == L"wallpapers";
            corners |= change.section == L"windows" && change.key == L"corners";
        }
        check(pack.problem.empty() && !wallpaper && corners && !pack.preview.empty(), "looks: a shipped look is valid, sets window corners, keeps the user's wallpaper, has a preview");
    }
    check(looks == 5, "looks: five looks ship");
}
