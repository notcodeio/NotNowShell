#pragma once
// Unit checks for theme_pack.hpp: what a pack may set, what is refused, where packs are found. Files live in a temporary folder.
#include "../src/theme_pack.hpp"
#include "../src/skin.hpp"
#include <cmath>
#include <fstream>

template <class Check> void runThemePackTests(Check check) {
    namespace fs = std::filesystem;
    namespace tp = themepack;
    auto root = fs::temp_directory_path() / (L"notnow-themepack-" + std::to_wstring(GetCurrentProcessId()));
    std::error_code error;
    fs::remove_all(root, error);
    auto write = [](const fs::path& file, const std::string& bytes) {
        fs::create_directories(file.parent_path());
        std::ofstream out(file, std::ios::binary);
        out.write(bytes.data(), (std::streamsize)bytes.size());
    };
    auto has = [](const tp::Pack& pack, const wchar_t* key, const wchar_t* value) {
        for (const auto& change : pack.changes)
            if (change.key == key) return change.value == value;
        return false;
    };
    auto absent = [](const tp::Pack& pack, const wchar_t* key) {
        for (const auto& change : pack.changes)
            if (change.key == key) return false;
        return true;
    };
    // ---- a full pack: UTF-8 text, a wallpaper and a preview next to theme.ini
    auto shipped = root / L"shipped", user = root / L"user";
    write(shipped / L"dawn" / L"theme.ini",
          "[theme]\nname=Dawn\nauthor=NotNow\n[appearance]\nbackground=101820\nforeground=F2F2F2\naccent=FFB347\nmuted=8899AA\npanelOpacity=80\n");
    write(user / L"dawn" / L"theme.ini", "\xEF\xBB\xBF[theme]\nname=\xD0\xA0\xD0\xB0\xD1\x81\xD1\x81\xD0\xB2\xD0\xB5\xD1\x82\nauthor=me\n; a comment\n[Appearance]\nBackground = 112233\nforeground=EEEEEE\naccent=00AAFF\nmuted=778899\nfont=Segoe UI\n[wallpapers]\ndefault=wall.png\nfit=fit\n");
    write(user / L"dawn" / L"wall.png", std::string(100, 'x'));
    write(user / L"dawn" / L"preview.png", std::string(100, 'y'));
    auto packs = tp::scan({{shipped, false}, {user, true}});
    check(packs.size() == 1 && packs[0].id == L"dawn" && packs[0].user, "a user pack replaces the shipped pack of the same folder name");
    const auto& dawn = packs[0];
    check(dawn.name == L"\x0420\x0430\x0441\x0441\x0432\x0435\x0442" && dawn.author == L"me", "UTF-8 names with a BOM are read");
    check(dawn.problem.empty() && dawn.changes.size() == 8, "a valid pack lists exactly the keys it sets plus the palette");
    check(!dawn.changes.empty() && dawn.changes[0].key == L"palette" && dawn.changes[0].value == L"custom", "colours without a palette get palette=custom first");
    check(has(dawn, L"background", L"112233") && has(dawn, L"font", L"Segoe UI") && has(dawn, L"fit", L"fit"), "section and key names are case-insensitive, spaces around = are dropped");
    check(has(dawn, L"default", (user / L"dawn" / L"wall.png").c_str()) && !dawn.preview.empty(), "the wallpaper becomes the full path inside the pack, the preview is found");
    // ---- refusals
    write(root / L"bad" / L"a" / L"theme.ini", "[appearance]\nbackground=nothex\naccent=00AAFF\n[windows]\ntiling=0\nlayout=grid\n[keys]\nlauncher=Ctrl+Q\n[modules]\npanel=0\n");
    write(root / L"bad" / L"b" / L"theme.ini", "[appearance]\naccent=00AAFF\n[wallpapers]\ndefault=..\\..\\secret.png\n");
    write(root / L"bad" / L"c" / L"theme.ini", "[appearance]\naccent=00AAFF\n[wallpapers]\ndefault=C:\\Windows\\Web\\x.jpg\n");
    write(root / L"bad" / L"d" / L"theme.ini", "[appearance]\naccent=00AAFF\n[wallpapers]\ndefault=run.exe\n");
    write(root / L"bad" / L"d" / L"run.exe", "MZ");
    write(root / L"bad" / L"e" / L"theme.ini", "[appearance]\naccent=00AAFF\n[wallpapers]\ndefault=missing.png\n");
    write(root / L"bad" / L"f" / L"theme.ini", "[windows]\ntiling=0\n[keys]\nlauncher=Ctrl+Q\n");
    write(root / L"bad" / L"g" / L"theme.ini", std::string(tp::MaxIniBytes + 10, 'a'));
    auto bad = tp::scan({{root / L"bad", true}});
    auto by = [&](const wchar_t* id) -> const tp::Pack* {
        for (const auto& pack : bad) if (pack.id == id) return &pack;
        return nullptr;
    };
    check(bad.size() == 7 && by(L"a") && by(L"g"), "every folder with a theme.ini is listed, good or not");
    check(by(L"a")->problem.size() && absent(*by(L"a"), L"background") && has(*by(L"a"), L"accent", L"00AAFF"),
          "an invalid value is refused and reported, the other keys stay");
    check(absent(*by(L"a"), L"tiling") && absent(*by(L"a"), L"layout") && absent(*by(L"a"), L"launcher") && absent(*by(L"a"), L"panel"), "keys outside the allowed list (tiling and layout, keys, modules; a look may set only corners, opacity and gap of windows) are never taken");
    check(by(L"b")->problem.size() && absent(*by(L"b"), L"default"), "a wallpaper path with .. is refused");
    check(by(L"c")->problem.size() && absent(*by(L"c"), L"default"), "an absolute wallpaper path is refused");
    check(by(L"d")->problem.size() && absent(*by(L"d"), L"default"), "a wallpaper that is not a picture is refused");
    check(by(L"e")->problem.size() && absent(*by(L"e"), L"default"), "a missing wallpaper file is refused");
    check(by(L"f")->problem.size() && by(L"f")->changes.empty(), "a theme that sets nothing allowed cannot be applied");
    check(by(L"g")->problem.size() && by(L"g")->changes.empty(), "an oversized theme.ini is refused");
    // ---- the look keys beyond colours
    write(root / L"look" / L"a" / L"theme.ini", "[appearance]\ndanger=CC2222\nwarning=DDAA00\ntextScale=115\ndensity=roomy\nmonoFont=Consolas\n");
    write(root / L"look" / L"b" / L"theme.ini", "[appearance]\ntextScale=200\ndensity=huge\ndanger=red\n");
    auto looks = tp::scan({{root / L"look", true}});
    check(looks.size() == 2 && looks[0].problem.empty() && looks[0].changes.size() == 5 && has(looks[0], L"textScale", L"115") && has(looks[0], L"density", L"roomy") &&
              has(looks[0], L"monoFont", L"Consolas") && has(looks[0], L"danger", L"CC2222"),
          "text size, density, danger, warning and the code font are theme keys");
    check(absent(looks[0], L"palette"), "danger and warning alone do not switch to own colours");
    check(looks[1].problem.size() && looks[1].changes.empty(), "a text size of 200 %, an unknown density and a colour name are refused");
    write(root / L"look" / L"c" / L"theme.ini", "[appearance]\npalette=custom\nbackground=102030\n");
    check(tp::scan({{root / L"look", true}})[2].problem.empty(), "palette=custom is a valid palette name (what the editor writes)");
    // ---- flat files and encodings
    write(root / L"flat" / L"nord.ini", "[appearance]\nbackground=2E3440\nforeground=D8DEE9\naccent=88C0D0\nmuted=81A1C1\n");
    std::string utf16 = "\xFF\xFE";
    for (wchar_t c : std::wstring(L"[theme]\nname=Wide\n[appearance]\naccent=123456\n")) { utf16 += (char)(c & 255); utf16 += (char)(c >> 8); }
    write(root / L"flat" / L"wide.ini", utf16);
    write(root / L"flat" / L"notes.txt", "not a theme");
    auto flat = tp::scan({{root / L"flat", false}});
    check(flat.size() == 2 && flat[0].name == L"nord" && flat[1].name == L"Wide", "flat .ini files are packs too, sorted by name; other files are ignored");
    check(flat[0].problem.empty() && flat[0].folder.empty() && flat[0].preview.empty() && has(flat[0], L"accent", L"88C0D0") && has(flat[0], L"palette", L"custom"),
          "a flat colour file works without a folder");
    check(has(flat[1], L"accent", L"123456"), "UTF-16 files are read");
    write(root / L"ru" / L"duskpack" / L"theme.ini", "[theme]\nname=Dusk\nname.ru=\xD0\xA1\xD1\x83\xD0\xBC\xD0\xB5\xD1\x80\xD0\xBA\xD0\xB8\ndescription=Warm\n[appearance]\naccent=AA5500\n");
    auto ru = tp::scan({{root / L"ru", false}});
    check(ru.size() == 1 && ru[0].shownName(false) == L"Dusk" && ru[0].shownName(true) == L"\x0421\x0443\x043c\x0435\x0440\x043a\x0438" && ru[0].shownDescription(true) == L"Warm",
          "a Russian name is used for a Russian UI, a missing Russian text falls back to the English one");
    check(tp::scan({{root / L"nowhere", true}}).empty(), "a missing themes folder is just empty");
    // ---- the way back
    auto look = tp::defaultLook();
    bool palette = false, wallpaper = false;
    for (const auto& change : look) {
        palette |= change.key == L"palette" && change.value == L"aether";
        wallpaper |= change.key == L"default" && change.value.empty();
    }
    check(palette && wallpaper && look.size() == tp::allowedKeys().size(), "the default look resets every key a theme can set");
    for (const auto& change : look) {
        const auto* field = tp::fieldFor(change.section.c_str(), change.key.c_str());
        check(field && preferences::valid(*field, change.value), "default look values validate");
    }

    // Every shipped look is valid and sets the window look; looks bring no wallpaper of their own.
    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    fs::path themes;
    for (auto folder = fs::path(exe).parent_path(); !folder.empty() && folder != folder.root_path(); folder = folder.parent_path())
        if (fs::exists(folder / L"config" / L"themes")) {
            themes = folder / L"config" / L"themes";
            break;
        }
    check(!themes.empty(), "looks: config/themes found next to the test");
    if (!themes.empty()) {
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

    // ---- contrast: every theme, once loaded, reads at 4.5:1 for text, secondary text (72 %), muted, accent, danger,
    // warning. The shipped packs from config/themes plus the built-in palettes (default, light, material, clarity).
    auto hex = [](const std::wstring& v, COLORREF fallback) {
        wchar_t* end = nullptr;
        auto x = wcstoul(v.c_str(), &end, 16);
        return v.size() == 6 && !*end ? RGB((x >> 16) & 255, (x >> 8) & 255, x & 255) : fallback;
    };
    const skin::Roles defaults{RGB(0x18, 0x1B, 0x24), RGB(0xC6, 0xD0, 0xF5), RGB(0x8C, 0xAA, 0xEE),
                               RGB(0x8B, 0x91, 0xAD), RGB(0xEB, 0x5C, 0x5C), RGB(0xFA, 0xC2, 0x4D)};
    std::vector<std::pair<std::wstring, skin::Roles>> themesToCheck{{L"default", defaults}};
    auto withPalette = [&](const wchar_t* name, const skin::Palette& p) {
        auto r = defaults;
        r.bg = p.bg, r.fg = p.fg, r.accent = p.accent, r.muted = p.muted;
        themesToCheck.push_back({name, r});
    };
    withPalette(L"light", skin::light());
    withPalette(L"clarity light", skin::clarity(true));
    withPalette(L"clarity dark", skin::clarity(false));
    for (float hue = 0.f; hue < 360.f; hue += 30.f)
        for (float chroma : {0.02f, 0.10f, 0.20f}) {
            skin::Seed seed{true, hue, chroma};
            withPalette(L"material light", skin::material(seed, true));
            withPalette(L"material dark", skin::material(seed, false));
        }
    if (!themes.empty())
        for (auto& pack : themepack::scan({{themes, false}})) {
            auto r = defaults;
            for (auto& change : pack.changes) {
                if (change.section != L"appearance") continue;
                if (change.key == L"background") r.bg = hex(change.value, r.bg);
                if (change.key == L"foreground") r.fg = hex(change.value, r.fg);
                if (change.key == L"accent") r.accent = hex(change.value, r.accent);
                if (change.key == L"muted") r.muted = hex(change.value, r.muted);
                if (change.key == L"danger") r.danger = hex(change.value, r.danger);
                if (change.key == L"warning") r.warning = hex(change.value, r.warning);
            }
            themesToCheck.push_back({pack.id, r});
        }
    check(themesToCheck.size() > 14 + 3 + 72, "contrast: the shipped packs and the built-in palettes are all checked");
    int unreadable = 0;
    for (auto& [name, raw] : themesToCheck) {
        auto r = skin::readable(raw);
        auto dim = skin::over(r.fg, r.bg, skin::readableShare(r.fg, r.bg, .72f));
        const COLORREF roles[] = {r.fg, dim, r.muted, r.accent, r.danger, r.warning};
        bool ok = true;
        for (COLORREF c : roles) ok &= skin::contrast(c, r.bg) >= 4.5f;
        if (!ok && ++unreadable <= 3) wprintf(L"  unreadable theme: %ls\n", name.c_str());
        // the tone is kept: a coloured accent stays within a few degrees of its hue
        auto before = skin::toLch(raw.accent), after = skin::toLch(r.accent);
        float turn = std::fabs(before.h - after.h);
        if (before.c > .05f && after.c > .03f) ok &= std::min(turn, 360.f - turn) < 12.f;
        check(ok, "contrast: text, 72 % text, muted, accent, danger and warning reach 4.5:1 on the background, the accent keeps its hue");
    }

    fs::remove_all(root, error);
}
