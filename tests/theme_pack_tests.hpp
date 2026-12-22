#pragma once
// Unit checks for theme_pack.hpp: what a pack may set, what is refused, where packs are found. Files live in a temporary folder.
#include "../src/theme_pack.hpp"
#include "../src/skin.hpp"
#include "../src/frame_style.hpp"
#include "../src/panel_spaces.hpp"
#include "../src/motion.hpp"
#include "../src/clock_format.hpp"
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
    // ---- a full pack: UTF-8 text and a preview next to theme.ini
    auto shipped = root / L"shipped", user = root / L"user";
    write(shipped / L"dawn" / L"theme.ini",
          "[theme]\nname=Dawn\nauthor=NotNow\n[appearance]\nbackground=101820\nforeground=F2F2F2\naccent=FFB347\nmuted=8899AA\npanelOpacity=80\n");
    write(user / L"dawn" / L"theme.ini", "\xEF\xBB\xBF[theme]\nname=\xD0\xA0\xD0\xB0\xD1\x81\xD1\x81\xD0\xB2\xD0\xB5\xD1\x82\nauthor=me\n; a comment\n[Appearance]\nBackground = 112233\nforeground=EEEEEE\naccent=00AAFF\nmuted=778899\nfont=Segoe UI\n[wallpapers]\ndefault=wall.png\nfit=fit\n");
    write(user / L"dawn" / L"preview.png", std::string(100, 'y'));
    auto packs = tp::scan({{shipped, false}, {user, true}});
    check(packs.size() == 1 && packs[0].id == L"dawn" && packs[0].user, "a user pack replaces the shipped pack of the same folder name");
    const auto& dawn = packs[0];
    check(dawn.name == L"\x0420\x0430\x0441\x0441\x0432\x0435\x0442" && dawn.author == L"me", "UTF-8 names with a BOM are read");
    check(dawn.problem.empty() && dawn.changes.size() == 6 && absent(dawn, L"default") && absent(dawn, L"fit"), "a valid pack lists exactly the keys it sets plus the palette (a [wallpapers] section is ignored: NotNow has no wallpapers of its own since 20.11.2026)");
    check(!dawn.changes.empty() && dawn.changes[0].key == L"palette" && dawn.changes[0].value == L"custom", "colours without a palette get palette=custom first");
    check(has(dawn, L"background", L"112233") && has(dawn, L"font", L"Segoe UI"), "section and key names are case-insensitive, spaces around = are dropped");
    check(!dawn.preview.empty(), "the preview is found");
    // ---- refusals
    write(root / L"bad" / L"a" / L"theme.ini", "[appearance]\nbackground=nothex\naccent=00AAFF\n[windows]\ntiling=0\nlayout=grid\n[keys]\nlauncher=Ctrl+Q\n[modules]\npanel=0\n");
    write(root / L"bad" / L"f" / L"theme.ini", "[windows]\ntiling=0\n[keys]\nlauncher=Ctrl+Q\n");
    write(root / L"bad" / L"g" / L"theme.ini", std::string(tp::MaxIniBytes + 10, 'a'));
    auto bad = tp::scan({{root / L"bad", true}});
    auto by = [&](const wchar_t* id) -> const tp::Pack* {
        for (const auto& pack : bad) if (pack.id == id) return &pack;
        return nullptr;
    };
    check(bad.size() == 3 && by(L"a") && by(L"g"), "every folder with a theme.ini is listed, good or not");
    check(by(L"a")->problem.size() && absent(*by(L"a"), L"background") && has(*by(L"a"), L"accent", L"00AAFF"),
          "an invalid value is refused and reported, the other keys stay");
    check(absent(*by(L"a"), L"tiling") && absent(*by(L"a"), L"layout") && absent(*by(L"a"), L"launcher") && absent(*by(L"a"), L"panel"), "keys outside the allowed list (tiling and layout, keys, modules; a look may set only corners, opacity and gap of windows) are never taken");
    check(by(L"f")->problem.size() && by(L"f")->changes.empty(), "a theme that sets nothing allowed cannot be applied");
    check(by(L"g")->problem.size() && by(L"g")->changes.empty(), "an oversized theme.ini is refused");
    // ---- the look keys beyond colours
    write(root / L"look" / L"a" / L"theme.ini", "[appearance]\ndanger=CC2222\nwarning=DDAA00\ntextScale=115\ndensity=roomy\nmonoFont=Consolas\n");
    write(root / L"look" / L"b" / L"theme.ini", "[appearance]\ntextScale=200\ndensity=huge\ndanger=red\n");
    auto looks = tp::scan({{root / L"look", true}});
    check(looks.size() == 2 && looks[0].problem.empty() && looks[0].changes.size() == 3 && has(looks[0], L"monoFont", L"Consolas") &&
              has(looks[0], L"danger", L"CC2222") && has(looks[0], L"warning", L"DDAA00"),
          "danger, warning and the code font are theme keys");
    check(absent(looks[0], L"textScale") && absent(looks[0], L"density"), "text size and density are the user's: a pack that names them is applied without them");
    check(absent(looks[0], L"palette"), "danger and warning alone do not switch to own colours");
    check(looks[1].problem.size() && looks[1].changes.empty(), "a colour name is refused (text size and density are not read at all)");
    // ---- keys added 12.11.2026: islands, logo word, clock, launcher, window frame, settings opacity
    write(root / L"more" / L"a" / L"theme.ini",
          "[appearance]\npanelIslands=1\npanelLogoText=ARC\npanelLogoPos=50\nsettingsOpacity=90\n[clock]\nseconds=1\ndate=0\ncolor=2\n"
          "[launcher]\nwidth=700\niconShape=round\niconRadius=30\nmaxResults=12\n[windows]\nactiveBorder=0\nborderWidth=3\nlayout=grid\n");
    write(root / L"more" / L"b" / L"theme.ini", "[appearance]\npanelLogoText=FIFTEEN-LETTERS\n");
    write(root / L"more" / L"c" / L"theme.ini", "[windows]\nborderWidth=9\n");
    auto more = tp::scan({{root / L"more", true}});
    check(more.size() == 3 && more[0].problem.empty() && more[0].changes.size() == 12 && has(more[0], L"panelIslands", L"1") && has(more[0], L"panelLogoText", L"ARC") &&
              has(more[0], L"seconds", L"1") && has(more[0], L"color", L"2") && has(more[0], L"iconShape", L"round") && has(more[0], L"borderWidth", L"3") &&
              more[0].value(L"launcher", L"width") == L"700" && more[0].value(L"windows", L"activeBorder") == L"0",
          "islands, the logo word and place, clock, launcher look, window frame and settings opacity are theme keys");
    check(absent(more[0], L"maxResults") && absent(more[0], L"layout"), "how many results the launcher shows and the tiling layout stay the user's");
    check(more.size() == 3 && more[1].problem.size() && more[2].problem.size(), "a logo word over 14 characters and a frame of 9 px are refused");
    // ---- the tray widgets the user pulled onto the bar stay the user's (owner, 12.11.2026)
    for (size_t i = 0; i < std::min(tp::PartCount, (size_t)panel::BlockCount); ++i) check(std::wstring(tp::partNames()[i]) == panel::blockName((panel::Block)i), "theme_pack knows the panel parts in panel_layout's order");
    write(root / L"bar" / L"a" / L"theme.ini", "[appearance]\npanelOrder=clock,w-sound,tray,logo\npanelZones=rrrlcclrr\n");
    write(root / L"bar" / L"b" / L"theme.ini", "[appearance]\npanelOrder=w-sound\n");
    auto bars = tp::scan({{root / L"bar", true}});
    check(bars.size() == 2 && bars[0].problem.empty() && bars[0].value(L"appearance", L"panelOrder") == L"clock,tray,logo" && bars[0].value(L"appearance", L"panelZones") == L"rrrlccl",
          "a pack's order is read without tray widgets and its zones without their letters");
    check(bars.size() == 2 && absent(bars[1], L"panelOrder"), "an order of widgets only sets nothing");
    check(tp::mergePanelOrder(L"", L"clock,tray,logo") == L"clock,tray,logo" && tp::mergePanelOrder(L"logo,spaces,tasks,mode,tray,clock", L"tray,clock") == L"tray,clock",
          "without widgets the theme's order goes in as written");
    check(tp::mergePanelOrder(L"logo,spaces,tasks,w-sound,w-battery,mode,tray,clock", L"clock,tray,mode,tasks,spaces,logo") == L"clock,tray,mode,tasks,w-sound,w-battery,spaces,logo",
          "widgets keep their place after the part they followed, in their own order");
    check(tp::mergePanelOrder(L"w-quick,logo,spaces,tasks,mode,tray,clock", L"clock,tasks,logo") == L"clock,tasks,w-quick,logo",
          "a widget at the start goes before the part it preceded");
    check(tp::mergePanelOrder(L"logo,title,w-network,tasks,tray,clock", L"logo,tasks,tray,clock") == L"logo,w-network,tasks,tray,clock" &&
              tp::mergePanelOrder(L"title,w-network", L"logo,tasks,tray,clock") == L"logo,tasks,w-network,tray,clock",
          "a widget whose earlier neighbour the theme lacks goes before its later one, or else before the tray");
    check(tp::mergePanelOrder(L"logo,w-sound,tray", L"") == L"logo,w-sound,spaces,tasks,mode,tray,clock", "the default order (an empty theme value) keeps the widgets too");
    check(tp::mergePanelZones(L"logo,w-sound,tasks,tray,clock", L"lcrrr") == L"lcrrrrrrrrl", "a widget takes the zone of the part before it");
    check(tp::mergePanelZones(L"w-quick,logo,tasks", L"cllll") == L"cllllrrrrrrrc", "a widget at the start takes the zone of the part after it");
    check(tp::mergePanelOrder(L"logo,files,tasks,tray", L"tray,tasks,logo") == L"tray,tasks,logo,files" && tp::mergePanelZones(L"logo,tasks,files", L"lcr").size() == 15,
          "the Explorer button on the bar is the user's like the tray widgets, and has the last zone letter");
    check(tp::mergePanelZones(L"logo,w-sound", L"") == L"" && tp::mergePanelZones(L"logo,tasks", L"lcr") == L"lcr", "no theme zones stay none; no widgets, the zones as written");
    auto merged = tp::forCurrent({{L"appearance", L"panelOrder", L"clock,tray,logo"}, {L"appearance", L"panelZones", L"lccrrrr"}, {L"appearance", L"accent", L"112233"}},
                                 [](const wchar_t*, const wchar_t* key) { return std::wstring(std::wstring(key) == L"panelOrder" ? L"logo,w-sound,tray,clock" : L""); });
    check(merged.size() == 3 && merged[0].value == L"clock,tray,logo,w-sound" && merged[1].value == L"lccrrrrrrrl" && merged[2].value == L"112233",
          "applying a pack keeps the user's widgets in order and zones and leaves other keys alone");
    check(tp::sameAsTheme(L"appearance", L"panelOrder", L"clock,tray,logo,w-sound", L"clock,tray,logo") && tp::sameAsTheme(L"appearance", L"panelZones", L"lccrrrrrrrlrrr", L"lccrrrr") &&
              !tp::sameAsTheme(L"appearance", L"panelOrder", L"tray,clock,logo", L"clock,tray,logo"),
          "a theme is still the current one when only the widgets differ");
    write(root / L"look" / L"c" / L"theme.ini", "[appearance]\npalette=custom\nbackground=102030\n");
    check(tp::scan({{root / L"look", true}})[2].problem.empty(), "palette=custom is a valid palette name (what the editor writes)");
    // ---- format 2 (13.11.2026): sections by part of the screen, metadata, the logo picture, the locks
    write(root / L"v2" / L"a" / L"theme.ini",
          "[theme]\nformat=2\nname=Two\nversion=1.2\ntags=Dark, glass ,dark\nlicense=CC BY 4.0\n"
          "[colors]\nbackground=101010\naccent=FF8800\n[fonts]\nui=Consolas\nmono=Consolas\n[surfaces]\nglass=1\npopupOpacity=90\n"
          "[panel]\nposition=bottom\nheight=40\norder=clock,w-sound,tray\nislands=1\nlogoText=TWO\nlogoImage=logo.png\nclockSeconds=1\n"
          "[launcher]\nwidth=700\n[windows]\nborder=0\nborderWidth=3\ngap=20\n"
          "[appearance]\naccent=00FF00\npanelHeight=60\n");
    write(root / L"v2" / L"a" / L"logo.png", "not really a png, only the size and the name are checked");
    write(root / L"v2" / L"b" / L"theme.ini", "[theme]\nformat=2\nrequires=99.0\n[colors]\naccent=FF8800\n");
    write(root / L"v2" / L"c" / L"theme.ini", "[theme]\nformat=2\n[panel]\nlogoImage=..\\evil.png\n");
    write(root / L"v2" / L"d" / L"theme.ini", "[theme]\nrequires=0.0.1\n[appearance]\npanelLogoImage=missing.png\n"); // the product version is 0.0.1 since 8.12.2026
    auto two = tp::scan({{root / L"v2", true}});
    auto byTwo = [&](const wchar_t* id) -> const tp::Pack* {
        for (const auto& pack : two) if (pack.id == id) return &pack;
        return nullptr;
    };
    const auto* a2 = byTwo(L"a");
    check(a2 && a2->problem.empty() && a2->format == 2 && a2->value(L"appearance", L"background") == L"101010" && a2->value(L"appearance", L"accent") == L"FF8800" &&
              a2->value(L"appearance", L"font") == L"Consolas" && a2->value(L"appearance", L"glass").empty() && a2->value(L"appearance", L"panelPosition") == L"bottom" &&
              a2->value(L"appearance", L"panelHeight") == L"40" && a2->value(L"clock", L"seconds") == L"1" && a2->value(L"launcher", L"width") == L"700" &&
              a2->value(L"windows", L"activeBorder") == L"0" && a2->value(L"windows", L"gap") == L"20" &&
              a2->value(L"appearance", L"palette") == L"custom",
          "a format 2 pack sets the same INI keys from its own sections (an old [surfaces] glass is skipped, the pack still applies)");
    check(a2 && a2->value(L"appearance", L"panelOrder") == L"clock,tray", "format 2 keeps the tray widgets out of the order too");
    check(a2 && a2->version == L"1.2" && a2->license == L"CC BY 4.0" && a2->tags.size() == 2 && a2->tags[0] == L"dark" && a2->tags[1] == L"glass",
          "version, licence and tags (lower case, no repeats) are read from [theme]");
    check(a2 && a2->value(L"appearance", L"panelLogoImage").empty() && a2->value(L"appearance", L"panelLogoIcon").empty(),
          "logo pictures in a theme pack are ignored (nickname only on the panel)");
    check(byTwo(L"b") && byTwo(L"b")->problem.find(L"99.0") != std::wstring::npos && byTwo(L"b")->changes.empty(), "a pack that needs a newer NotNow says so and sets nothing");
    check(byTwo(L"c") && byTwo(L"c")->problem.find(L"sets nothing") != std::wstring::npos && byTwo(L"d") && byTwo(L"d")->problem.find(L"sets nothing") != std::wstring::npos,
          "a theme with only logo picture keys sets nothing (pictures are ignored)");
    check(tp::versionAtLeast(L"0.9.0", L"0.9") && tp::versionAtLeast(L"1.10", L"1.9") && !tp::versionAtLeast(L"0.9.0", L"0.10") && tp::versionAtLeast(L"1", L"") &&
              !tp::versionAtLeast(L"0.9.0", L"1.0beta"),
          "versions compare number by number");
    for (const auto& [section, key] : tp::allowedKeys())
        check(tp::v2Of(section, key) != nullptr, "every theme key has a format 2 name");
    for (const auto& name : tp::v2Keys()) {
        bool allowed = false;
        for (const auto& [section, key] : tp::allowedKeys()) allowed |= !wcscmp(section, name.iniSection) && !wcscmp(key, name.iniKey);
        check(allowed, "every format 2 name points at a theme key");
    }
    // The locks: "keep my panel / fonts" drop those changes when a pack is applied.
    std::vector<tp::Change> sample = {{L"appearance", L"accent", L"112233"}, {L"appearance", L"font", L"Consolas"}, {L"appearance", L"monoFont", L"Consolas"},
                                    {L"appearance", L"panelHeight", L"40"}, {L"clock", L"seconds", L"1"},       {L"windows", L"gap", L"20"}};
    auto keepAll = [](const wchar_t*, const wchar_t* key) { return std::wstring(std::wstring(key).rfind(L"themeKeep", 0) == 0 ? L"1" : L""); };
    auto keepNone = [](const wchar_t*, const wchar_t*) { return std::wstring(); };
    auto kept = tp::forCurrent(sample, keepAll);
    check(kept.size() == 2 && kept[0].key == L"accent" && kept[1].key == L"gap", "with every lock on, only colours and windows are applied");
    check(tp::forCurrent(sample, keepNone).size() == sample.size(), "with no lock every change goes in");
    auto keepPanel = [](const wchar_t*, const wchar_t* key) { return std::wstring(std::wstring(key) == L"themeKeepPanel" ? L"1" : L""); };
    check(tp::forCurrent(sample, keepPanel).size() == sample.size() - 2, "the panel lock keeps the panel keys and the clock");
    // ---- step 3 (13.11.2026): frame colours, desktops on the panel
    write(root / L"s3" / L"a" / L"theme.ini",
          "[theme]\nformat=2\n[windows]\nborderColor=FF0080\nborderColor2=00C8FF\nborderAngle=90\n[panel]\nspaces=pills\nspaceLabels=W,C\nclock12Hour=1\n");
    write(root / L"s3" / L"b" / L"theme.ini", "[windows]\nborderColor=red\n");
    write(root / L"s3" / L"c" / L"theme.ini", "[appearance]\npanelSpaces=stars\npanelSpaceLabels=abcd\n");
    auto three = tp::scan({{root / L"s3", true}});
    check(three.size() == 3 && three[0].problem.empty() && three[0].value(L"windows", L"borderColor") == L"FF0080" &&
              three[0].value(L"windows", L"borderColor2") == L"00C8FF" && three[0].value(L"windows", L"borderAngle") == L"90" &&
              three[0].value(L"appearance", L"panelSpaces") == L"pills" && three[0].value(L"appearance", L"panelSpaceLabels") == L"W,C" &&
              three[0].value(L"clock", L"hour12") == L"1",
          "frame colours, the desktops on the panel and the 12-hour clock are theme keys");
    check(three.size() == 3 && absent(three[0], L"palette"), "frame colours alone do not switch the palette to own colours");
    check(three.size() == 3 && three[1].problem.size() && three[2].problem.size(), "a colour name, an unknown desktop look and a 4-letter label are refused");
    // The frame gradient (frame_style.hpp)
    COLORREF parsed = 0;
    check(framestyle::parse(L"FF0080", parsed) && parsed == RGB(255, 0, 128) && !framestyle::parse(L"", parsed) && !framestyle::parse(L"12345G", parsed),
          "frame colours are six hex digits; empty means the accent");
    COLORREF at[4];
    framestyle::corners(200, 100, 0, RGB(0, 0, 0), RGB(255, 255, 255), at);
    check(at[0] == RGB(0, 0, 0) && at[3] == RGB(0, 0, 0) && at[1] == RGB(255, 255, 255) && at[2] == RGB(255, 255, 255), "0 degrees runs left to right");
    framestyle::corners(200, 100, 90, RGB(0, 0, 0), RGB(255, 255, 255), at);
    check(at[0] == RGB(0, 0, 0) && at[1] == RGB(0, 0, 0) && at[2] == RGB(255, 255, 255) && at[3] == RGB(255, 255, 255), "90 degrees runs top to bottom");
    framestyle::corners(200, 100, 45, RGB(0, 0, 0), RGB(200, 200, 200), at);
    check(at[0] == RGB(0, 0, 0) && at[2] == RGB(200, 200, 200) && GetRValue(at[1]) > 0 && GetRValue(at[1]) < 200, "45 degrees runs from the top-left to the bottom-right corner");
    check(std::fabs(framestyle::along(200, 100, 30, 100, 50) - .5) < 1e-9, "the middle of the box is the middle of the gradient at any angle");
    // The desktops on the panel (panel_spaces.hpp)
    namespace ps = panelspaces;
    check(ps::parse(L"dots") == ps::Style::Dots && ps::parse(L"pills") == ps::Style::Pills && ps::parse(L"labels") == ps::Style::Labels && ps::parse(L"x") == ps::Style::Numbers,
          "the desktop looks parse, anything else is numbers");
    auto names = ps::labels(L" W, ,一 ");
    check(names.size() == 3 && names[0] == L"W" && names[1].empty() && names[2] == L"一", "labels are trimmed and an empty one is kept");
    check(ps::text(ps::Style::Labels, names, 0) == L"W" && ps::text(ps::Style::Labels, names, 1) == L"2" && ps::text(ps::Style::Labels, names, 5) == L"6" &&
              ps::text(ps::Style::Numbers, names, 0) == L"1" && ps::text(ps::Style::Dots, names, 0).empty(),
          "a desktop without a label keeps its number; dots and pills show no text");
    check(ps::labelsValid(L"W,C,一") && ps::labelsValid(L"") && !ps::labelsValid(L"abcd") && !ps::labelsValid(L"1,2,3,4,5,6,7,8,9,10") && !ps::labelsValid(L"a\nb"),
          "at most nine labels of two characters");
    auto twoIcons = ps::fitUnderNumber(45.f, 45.f, 1.5f, 2);
    auto threeIcons = ps::fitUnderNumber(45.f, 45.f, 1.5f, 3);
    auto fourIcons = ps::fitUnderNumber(45.f, 45.f, 1.5f, 4);
    auto tight = ps::fitUnderNumber(36.f, 36.f, 1.5f, 2);
    check(ps::fitUnderNumber(45.f, 45.f, 1.5f, 0).side == 0.f && twoIcons.shown == 2 && twoIcons.more == 0 && twoIcons.side > 14.f && twoIcons.side < 16.f,
          "two windows under a digit are two pictures of about 10 dp");
    check(threeIcons.shown == 3 && threeIcons.more == 0 && threeIcons.side >= 10.5f && fourIcons.shown == 3 && fourIcons.more == 1,
          "a fourth window is +N, not a fourth picture");
    check(tight.side == 0.f && !ps::fitsBesideMark(45.f, 9.f, 1.5f, 2) && ps::fitsBesideMark(120.f, 9.f, 1.5f, 2),
          "a narrow dot cell stays a dot; a wide one can take the pictures beside the mark");
    std::vector<std::wstring> programs;
    ps::rememberProgram(programs, ps::programName(L"Безымянный — Блокнот"));
    ps::rememberProgram(programs, ps::programName(L"*Безымянный — Блокнот"));
    ps::rememberProgram(programs, ps::programName(L"Calculator"));
    check(programs.size() == 2 && programs[0] == L"Блокнот" && programs[1] == L"Calculator" && ps::programName(L"Untitled - Notepad") == L"Notepad" &&
              ps::programName(L"Inbox - a@b - Outlook") == L"Outlook",
          "a window title names the program after the last dash, once");
    check(ps::tipLine(L"Workspace 2", programs) == L"Workspace 2: Блокнот, Calculator" && ps::tipLine(L"Workspace 1", {}) == L"Workspace 1",
          "the tooltip is the desktop, then the program names");
    // ---- step 4 (13.11.2026): corner rounding, animation speed, the accent from the wallpaper
    write(root / L"s4" / L"a" / L"theme.ini", "[theme]\nformat=2\n[surfaces]\nradius=0\n[colors]\naccentFrom=wallpaper\n[motion]\nspeed=snappy\n");
    write(root / L"s4" / L"b" / L"theme.ini", "[appearance]\ncornerRadius=40\n");
    auto four = tp::scan({{root / L"s4", true}});
    check(four.size() == 2 && four[0].problem.empty() && four[0].value(L"appearance", L"cornerRadius") == L"0" &&
              four[0].value(L"appearance", L"accentFrom") == L"wallpaper" && four[0].value(L"appearance", L"motionSpeed") == L"snappy" && absent(four[0], L"palette"),
          "corner rounding, the accent from the wallpaper and the animation speed are theme keys (and keep the palette)");
    check(four.size() == 2 && four[1].problem.size(), "a rounding above 16 px is refused");
    motion::useSpeed(L"snappy");
    bool snappy = std::fabs(motion::Base - .18f * .7f) < 1e-6f && std::fabs(motion::Open - motion::Base) < 1e-6f && std::fabs(motion::TileMaxMs - 126) < 1e-9;
    motion::useSpeed(L"calm");
    bool calm = std::fabs(motion::Fast - .12f * 1.35f) < 1e-6f && motion::Close == motion::Fast;
    motion::useSpeed(L"anything");
    check(snappy && calm && motion::Base == .18f && motion::TileMinMs == 120 && motion::PressTime == .06f,
          "the animation speed scales the three speeds and the tiling glide; press feedback keeps its own; anything else is normal");
    skin::Seed seed;
    seed.valid = true, seed.hue = 30.f, seed.chroma = .12f; // a warm orange wallpaper
    auto onDark = skin::wallpaperAccent(seed, RGB(0x18, 0x1B, 0x24)), onLight = skin::wallpaperAccent(seed, RGB(0xF5, 0xF5, 0xF0));
    check(skin::contrast(onDark, RGB(0x18, 0x1B, 0x24)) >= 4.7f && skin::contrast(onLight, RGB(0xF5, 0xF5, 0xF0)) >= 4.7f && GetRValue(onDark) > GetBValue(onDark),
          "the accent from the wallpaper takes its hue and reads on dark and light backgrounds");
    // ---- step 4, part 2 (13.11.2026): the panel's clock date, font, colours, edge and shadow
    write(root / L"s5" / L"a" / L"theme.ini",
          "[theme]\nformat=2\n[panel]\nclockDateFormat=d MMMM 'week'\nbackground=101010\ntext=F0F0F0\nborder=2\nborderColor=FF8800\nshadow=60\n"
          "[fonts]\npanel=Cascadia Mono\n");
    write(root / L"s5" / L"b" / L"theme.ini", "[clock]\ndateFormat=HH:mm\n");
    write(root / L"s5" / L"c" / L"theme.ini", "[appearance]\npanelBorder=5\n");
    auto five = tp::scan({{root / L"s5", true}});
    check(five.size() == 3 && five[0].problem.empty() && five[0].value(L"clock", L"dateFormat") == L"d MMMM 'week'" &&
              five[0].value(L"appearance", L"panelBackground") == L"101010" && five[0].value(L"appearance", L"panelText") == L"F0F0F0" &&
              five[0].value(L"appearance", L"panelBorder") == L"2" && five[0].value(L"appearance", L"panelBorderColor") == L"FF8800" &&
              five[0].value(L"appearance", L"panelShadow") == L"60" && five[0].value(L"appearance", L"panelFont") == L"Cascadia Mono" && absent(five[0], L"palette"),
          "the clock date, the panel's font, colours, edge and shadow are theme keys (and keep the palette)");
    check(five.size() == 3 && five[1].problem.size() && five[2].problem.size(), "a time picture on the date line and an edge of 5 px are refused");
    check(clockformat::valid(L"ddd d MMM") && clockformat::valid(L"dd.MM.yyyy") && clockformat::valid(L"d MMMM 'week' yy") && clockformat::valid(L"ddd, d") &&
              !clockformat::valid(L"HH:mm") && !clockformat::valid(L"d 'open") && !clockformat::valid(std::wstring(40, L'd')),
          "the date line takes date letters, quoted words and punctuation; no time letters, no open quote, at most 32 characters");
    for (size_t i = 0; clockformat::presets()[i]; ++i) check(clockformat::valid(clockformat::presets()[i]), "every date preset is valid");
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
    bool palette = false;
    for (const auto& change : look) palette |= change.key == L"palette" && change.value == L"aether";
    check(palette && look.size() == tp::allowedKeys().size(), "the default look resets every key a theme can set");
    for (const auto& change : look) {
        const auto* field = tp::fieldFor(change.section.c_str(), change.key.c_str());
        check(field && preferences::valid(*field, change.value), "default look values validate");
    }

    // Every shipped look is valid and sets the window look.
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
            bool corners = false;
            for (auto& change : pack.changes) corners |= change.section == L"windows" && change.key == L"corners";
            check(pack.problem.empty() && corners && !pack.preview.empty(), "looks: a shipped look is valid, sets window corners, has a preview");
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

    write(root / L"wall" / L"desk" / L"theme.ini",
          "[theme]\nformat=2\n[panel]\nwallpaper=Desktop\nwallpaperDim=40\n");
    write(root / L"wall" / L"img" / L"theme.ini",
          "[theme]\nformat=2\n[panel]\nwallpaper=panel-wallpaper.webp\nwallpaperDim=25\n");
    write(root / L"wall" / L"img" / L"panel-wallpaper.webp", "RIFF");
    write(root / L"wall" / L"badpath" / L"theme.ini",
          "[theme]\nformat=2\n[panel]\nwallpaper=../escape.png\n");
    write(root / L"wall" / L"missing" / L"theme.ini",
          "[theme]\nformat=2\n[panel]\nwallpaper=missing.png\n");
    write(root / L"wall" / L"baddim" / L"theme.ini",
          "[theme]\nformat=2\n[panel]\nwallpaper=desktop\nwallpaperDim=95\n");
    auto wall = tp::scan({{root / L"wall", true}});
    auto findWall = [&](const wchar_t* id) -> const tp::Pack* {
        for (const auto& p : wall) if (p.id == id) return &p;
        return nullptr;
    };
    auto* wpDesk = findWall(L"desk");
    auto* wpImg = findWall(L"img");
    auto* wpBadPath = findWall(L"badpath");
    auto* wpMissing = findWall(L"missing");
    auto* wpBadDim = findWall(L"baddim");
    check(wpDesk && wpDesk->problem == L"the theme sets nothing" && wpImg && wpImg->problem == L"the theme sets nothing" &&
              wpBadPath && wpBadPath->problem == L"the theme sets nothing" && wpMissing && wpMissing->problem == L"the theme sets nothing" &&
              wpBadDim && wpBadDim->problem == L"the theme sets nothing",
          "theme pack: panel wallpaper keys are ignored");

    fs::remove_all(root, error);
}
