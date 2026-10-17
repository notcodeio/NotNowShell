#include "../src/layout.hpp"
#include "../src/search.hpp"
#include "../src/rules.hpp"
#include "../src/common.hpp"
#include "../src/files_model.hpp"
#include "../src/history.hpp"
#include "../src/store_apps.hpp"
#include "../src/config_transaction.hpp"
#include "../src/game.hpp"
#include "../src/paths.hpp"
#include "../src/panel_layout.hpp"
#include "../src/icon_pixels.hpp"
#include "../src/tray_layout.hpp"
#include "../src/snip.hpp"
#include "../src/strings.hpp"
#include "../src/taskbar.hpp"
#include "../src/autostart.hpp"
#include "../src/glyphs.hpp"
#include <iostream>
#include <cstdlib>
static int checks = 0;
static void check(bool condition, const char* message) {
    ++checks;
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}
int main() {
    check(layout::tile({0, 0, 1920, 1080}, 0, 10, 58).empty(), "no clients");
    auto one = layout::tile({-1920, 42, 1920, 1038}, 1, 10, 58);
    check(one.size() == 1 && one[0].x == -1910 && one[0].y == 52 && one[0].w == 1900 && one[0].h == 1018,
          "single window and negative monitor origin");
    for (auto mode : {layout::Mode::Master, layout::Mode::Grid, layout::Mode::Columns})
        for (int count = 2; count <= 50; ++count)
            for (int width : {800, 1920, 3840})
                for (int height : {600, 1080, 2160}) {
                    auto cells = layout::tile({-width, 42, width, height}, count, 10, 58, mode);
                    check((int)cells.size() == count, "window count");
                    for (size_t i = 0; i < cells.size(); ++i) {
                        auto a = cells[i];
                        check(a.w > 0 && a.h > 0 && a.x >= -width && a.y >= 42 && a.x + a.w <= 0 &&
                                  a.y + a.h <= height + 42,
                              "inside work area");
                        for (size_t j = i + 1; j < cells.size(); ++j) {
                            auto b = cells[j];
                            check(a.x + a.w <= b.x || b.x + b.w <= a.x || a.y + a.h <= b.y || b.y + b.h <= a.y,
                                  "no overlapping tiles");
                        }
                    }
                }
    auto monocle = layout::tile({0, 0, 1920, 1080}, 5, 10, 58, layout::Mode::Monocle);
    check(monocle.size() == 5, "monocle count");
    for (auto r : monocle) check(r.x == 10 && r.y == 10 && r.w == 1900 && r.h == 1060, "monocle fills work area");
    check(wildcard(L"*.EXE", L"notepad.exe"), "process wildcard case insensitive");
    check(wildcard(L"Aeth?rUI.*", L"AetherUI.Fixture"), "class wildcard");
    check(!wildcard(L"notepad.exe", L"notepad.exe.other"), "exact rule boundary");
    check(wildcard(L"*a*b*c*", L"aaaabxxxbc"), "multiple wildcard retry");
    check(matchesProcessList(L" notepad.exe ; test-*.exe ", L"TEST-fixture.exe") &&
              !matchesProcessList(L"notepad.exe;calc.exe", L"brave.exe"),
          "management scope process list boundaries");
    UINT mods = 0, key = 0;
    check(parseHotkey(L"Ctrl + Alt + F12", mods, key) && key == VK_F12, "function hotkey syntax");
    check(!parseHotkey(L"Ctrl+Alt+J+K", mods, key), "reject multiple key tokens");
    check(!parseHotkey(L"Ctrl+", mods, key), "reject unfinished chord");
    check(!parseHotkey(L"Ctrl+F25", mods, key), "reject invalid function key");
    check(parseHotkey(L"Mod+1", mods, key, MOD_WIN) && mods == (MOD_WIN | MOD_NOREPEAT) && key == L'1',
          "Mod resolves to Win in shell mode");
    check(parseHotkey(L"mod+shift+space", mods, key) && mods == (MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_NOREPEAT) &&
              key == VK_SPACE,
          "Mod resolves to Ctrl+Alt in preview");
    check(files::validLeaf(L"Пример.txt") && !files::validLeaf(L"..") && !files::validLeaf(L"a/b") &&
              !files::validLeaf(L"trailing."),
          "file rename boundaries");
    auto packed = files::doubleNull({L"C:\\one.txt", L"C:\\two.txt"});
    check(packed.size() > 2 && packed.back() == 0 && packed[packed.size() - 2] == 0,
          "shell file list double terminator");
    wchar_t temp[MAX_PATH], unique[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    check(GetTempFileNameW(temp, L"WOF", 0, unique) != 0, "file model fixture reserved");
    DeleteFileW(unique);
    check(CreateDirectoryW(unique, nullptr) != 0, "file model fixture directory created");
    std::wstring dir = unique;
    check(CreateDirectoryW((dir + L"\\z-folder").c_str(), nullptr) != 0, "file model subfolder created");
    for (auto name : {L"a.txt", L"Пример.txt", L"hidden.txt"}) {
        auto path = dir + L"\\" + name;
        auto file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        check(file != INVALID_HANDLE_VALUE, "file model fixture file created");
        CloseHandle(file);
    }
    SetFileAttributesW((dir + L"\\hidden.txt").c_str(), FILE_ATTRIBUTE_HIDDEN);
    std::vector<files::Entry> listing;
    DWORD error = 0;
    check(files::list(dir, false, listing, error) && listing.size() == 3 && listing.front().directory(),
          "directory listing hides hidden entries and sorts folders first");
    check(files::list(dir, true, listing, error) && listing.size() == 4,
          "directory listing includes hidden entries on request");
    check(!files::list(dir + L"\\missing", false, listing, error) && error != 0, "missing directory reports an error");
    for (auto name : {L"CON", L"con.txt", L"AUX.log", L"NUL", L"PRN.tar.gz", L"COM1", L"lpt9.txt", L"COM¹.log", L"LPT²",
                      L"CONIN$", L"CONOUT$.txt", L"a\nb", L"a\tb", L"CON .txt"})
        check(!files::validLeaf(name), "reserved device or control character rejected");
    check(files::validLeaf(L"COM10.txt") && files::validLeaf(L"console.txt") && files::validLeaf(L"LPT0"),
          "ordinary names resembling devices accepted");
    check(!files::validLeaf(std::wstring(L"a\0b", 3)) && !files::validLeaf(std::wstring(256, L'x')),
          "embedded NUL and oversized leaf rejected");
    check(files::createFolder(dir, L"Новая папка", error) && error == 0, "file manager creates Unicode folder");
    check(!files::createFolder(dir, L"Новая папка", error) && error == ERROR_ALREADY_EXISTS,
          "folder collision reports error without replacing content");
    check(files::rename(dir, L"Новая папка", L"Переименовано", error) && error == 0,
          "file manager renames Unicode folder");
    check(!files::rename(dir, L"a.txt", L"Пример.txt", error) && error != 0,
          "rename refuses to overwrite existing file");
    check(GetFileAttributesW((dir + L"\\a.txt").c_str()) != INVALID_FILE_ATTRIBUTES &&
              GetFileAttributesW((dir + L"\\Пример.txt").c_str()) != INVALID_FILE_ATTRIBUTES,
          "rename collision preserves both originals");
    check(!files::rename(dir, L"a.txt", L"../escape", error) && error == ERROR_INVALID_NAME,
          "rename cannot escape chosen directory");
    check(!files::createFolder(dir, L"NUL.txt", error) && error == ERROR_INVALID_NAME,
          "folder creation rejects device before filesystem call");
    check(files::rename(dir, L"a.txt", L"проверка.txt", error) && files::rename(dir, L"проверка.txt", L"a.txt", error),
          "file rename Unicode round trip");
    check(RemoveDirectoryW((dir + L"\\Переименовано").c_str()) != 0, "write operation fixture removed");
    for (auto name : {L"a.txt", L"Пример.txt", L"hidden.txt"}) {
        auto path = dir + L"\\" + name;
        SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
        DeleteFileW(path.c_str());
    }
    RemoveDirectoryW((dir + L"\\z-folder").c_str());
    check(RemoveDirectoryW(dir.c_str()) != 0, "file model fixture removed");
    check(matchScore(L"Windows Terminal", L"wtr") >= 0, "fuzzy subsequence");
    check(matchScore(L"Notepad", L"xyz") == -1, "nonmatch");
    check(matchScore(L"Terminal", L"term") > matchScore(L"Other terminal", L"term"), "prefix ranking");
    check(matchScore(L"Terminal", L"TERM") == matchScore(L"Terminal", L"term"), "case insensitive");
    check(matchScore(L"Калькулятор", L"КАЛЬК") >= 0 && matchScore(L"Ёлка", L"ёл") >= 0,
          "Unicode Cyrillic case folding");
    check(matchScore(L"Windows Defender Firewall with Advanced Security", L"dota") == -1, "scattered letters do not match");
    check(matchScore(L"Unified Remote Manager", L"dota") == -1 && matchScore(L"NVIDIA Control Panel", L"dota") == -1,
          "unrelated names stay out");
    check(matchScore(L"Dota 2", L"dota") > matchScore(L"Wallpaper Engine for Dota", L"dota"), "name start ranks first");
    check(matchScore(L"Task Manager", L"tm") >= 0, "word initials still match");
    check(matchPositions(searchFold(L"Windows Terminal"), L"wtr") == std::vector<size_t>({0, 8, 10}), "fuzzy positions");
    check(matchPositions(searchFold(L"Dota 2"), L"ota") == std::vector<size_t>({1, 2, 3}), "substring positions");
    std::vector<history::Record> recent;
    history::record(recent, L"C:\\Пример\\app.exe");
    history::record(recent, L"C:\\Пример\\app.exe");
    check(recent.size() == 1 && recent.front().uses == 2, "launch history deduplicates and increments usage");
    wchar_t historyTemp[MAX_PATH];
    check(GetTempFileNameW(temp, L"WOH", 0, historyTemp) != 0, "history fixture reserved");
    std::wstring historyPath = historyTemp;
    check(history::save(historyPath, recent), "history atomically saved");
    auto restored = history::load(historyPath);
    check(restored.size() == 1 && restored.front().target == recent.front().target && restored.front().uses == 2 &&
              restored.front().last == recent.front().last,
          "Unicode history round trip");
    for (int i = 0; i < 60; ++i) history::record(recent, L"entry-" + std::to_wstring(i));
    check(recent.size() == 50, "history bounded to fifty applications");
    size_t before = recent.size();
    history::record(recent, L"bad\nentry");
    check(recent.size() == before, "history rejects line injection");
    DeleteFileW(historyPath.c_str());
    check(store::validId(L"Microsoft.WindowsCalculator_8wekyb3d8bbwe!App") && !store::validId(L"bad\"!id") &&
              !store::validId(L"no-package") && !store::validId(L"a!b!c"),
          "packaged application ID boundaries");
    {
        wchar_t storeTemp[MAX_PATH];
        check(GetTempFileNameW(temp, L"WOS", 0, storeTemp) != 0, "store index fixture reserved");
        std::vector<store::App> indexed{{L"Калькулятор", L"Microsoft.WindowsCalculator_8wekyb3d8bbwe!App"},
                                        {L"Bad", L"bad\"!id"},
                                        {L"Terminal", L"Microsoft.WindowsTerminal_8wekyb3d8bbwe!App"}};
        check(store::save(storeTemp, indexed), "store index saved");
        auto loaded = store::load(storeTemp);
        check(loaded.size() == 2 && loaded[0].name == L"Калькулятор" && loaded[1].id == indexed[2].id,
              "store index single-pass load keeps valid entries in order");
        check(store::load(std::wstring(storeTemp) + L".missing").empty(), "missing store index loads empty");
        DeleteFileW(storeTemp);
    }
    wchar_t configTemp[MAX_PATH];
    check(GetTempFileNameW(temp, L"WOC", 0, configTemp) != 0, "configuration transaction fixture reserved");
    auto configFixture = _wfopen(configTemp, L"wb");
    check(configFixture != nullptr, "Unicode configuration fixture opened");
    wchar_t bom = 0xFEFF;
    check(fwrite(&bom, sizeof(bom), 1, configFixture) == 1 && fclose(configFixture) == 0,
          "Unicode configuration fixture initialized");
    check(WritePrivateProfileStringW(L"windows", L"gap", L"10", configTemp) != 0,
          "configuration transaction original written");
    {
        ConfigTransaction transaction(configTemp);
        check(transaction.begin() && transaction.write(L"windows", L"gap", L"27") &&
                  transaction.write(L"custom", L"name", L"Пример"),
              "multiple configuration edits staged");
        check(ini(configTemp, L"windows", L"gap") == L"10" && ini(configTemp, L"custom", L"name").empty(),
              "staged settings do not affect live configuration");
        check(transaction.commit(), "configuration transaction commits");
    }
    check(ini(configTemp, L"windows", L"gap") == L"27" && ini(configTemp, L"custom", L"name") == L"Пример",
          "committed configuration contains all staged edits");
    {
        ConfigTransaction transaction(configTemp);
        check(transaction.begin() && transaction.write(L"windows", L"gap", L"99"), "failed commit fixture staged");
        auto lock = CreateFileW(configTemp, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
        check(lock != INVALID_HANDLE_VALUE, "configuration locked against replacement");
        check(!transaction.commit(), "locked destination rejects configuration commit");
        CloseHandle(lock);
    }
    check(ini(configTemp, L"windows", L"gap") == L"27" && ini(configTemp, L"custom", L"name") == L"Пример",
          "failed commit preserves every original setting");
    {
        ConfigTransaction transaction(configTemp);
        check(transaction.begin() && transaction.write(L"windows", L"gap", L"31"), "cancelled edit fixture staged");
    }
    check(ini(configTemp, L"windows", L"gap") == L"27", "abandoned transaction leaves live configuration unchanged");
    auto stagePath = std::wstring(configTemp) + L".settings-" + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    check(GetFileAttributesW(stagePath.c_str()) == INVALID_FILE_ATTRIBUTES,
          "transaction cleans temporary file after failure or cancellation");
    check(DeleteFileW(configTemp) != 0, "configuration transaction fixture removed");
    {
        game::Table table{{4, {0, L"System"}},
                          {100, {4, L"explorer.exe"}},
                          {200, {100, L"steam.exe"}},
                          {210, {200, L"steamwebhelper.exe"}},
                          {300, {200, L"GameLauncher.exe"}},
                          {310, {300, L"Game-Win64-Shipping.exe"}},
                          {400, {100, L"notepad.exe"}},
                          {500, {500, L"self-parent.exe"}},
                          {600, {200, L"AetherUI.exe"}},
                          {610, {600, L"notepad.exe"}},
                          {620, {600, L"explorer.exe"}},
                          {630, {620, L"code.exe"}}};
        std::wstring launchers = game::defaultLaunchers, helpers = game::defaultHelpers;
        check(game::launchedBy(300, table, launchers, helpers) && game::launchedBy(310, table, launchers, helpers),
              "games started directly or through a game launcher chain are detected");
        check(!game::launchedBy(210, table, launchers, helpers) && !game::launchedBy(200, table, launchers, helpers),
              "launcher UI and launcher itself are not games");
        check(!game::launchedBy(400, table, launchers, helpers) && !game::launchedBy(500, table, launchers, helpers) &&
                  !game::launchedBy(999, table, launchers, helpers),
              "ordinary, self-parented and unknown processes are not games");
        check(!game::launchedBy(610, table, launchers, helpers, 600) && !game::launchedBy(630, table, launchers, helpers, 600),
              "apps started from AetherUI launched by Steam are not games");
        check(game::launchedBy(310, table, launchers, helpers, 600), "games stay detected when AetherUI runs from Steam");
    }
    {
        wchar_t base[MAX_PATH];
        check(GetTempFileNameW(temp, L"WOP", 0, base) != 0, "user config fixture reserved");
        DeleteFileW(base);
        std::wstring install = std::wstring(base) + L"-install", user = std::wstring(base) + L"-user";
        check(CreateDirectoryW(install.c_str(), nullptr) && CreateDirectoryW(user.c_str(), nullptr),
              "user config fixture folders created");
        WritePrivateProfileStringW(L"windows", L"gap", L"10", (install + L"\\aetherui.ini").c_str());
        auto config = paths::userConfig(install, user);
        check(config == user + L"\\AetherUI\\aetherui.ini" && ini(config.c_str(), L"windows", L"gap") == L"10",
              "first run seeds per-user configuration from shipped defaults");
        WritePrivateProfileStringW(L"windows", L"gap", L"25", config.c_str());
        WritePrivateProfileStringW(L"windows", L"gap", L"12", (install + L"\\aetherui.ini").c_str());
        check(ini(paths::userConfig(install, user).c_str(), L"windows", L"gap") == L"25",
              "updated shipped defaults never overwrite user settings");
        check(paths::userConfig(install, L"") == install + L"\\aetherui.ini", "missing APPDATA falls back to install");
        WritePrivateProfileStringW(nullptr, nullptr, nullptr, config.c_str());
        DeleteFileW(config.c_str());
        RemoveDirectoryW((user + L"\\AetherUI").c_str());
        RemoveDirectoryW(user.c_str());
        DeleteFileW((install + L"\\aetherui.ini").c_str());
        check(RemoveDirectoryW(install.c_str()) != 0, "user config fixture removed");
    }
    for (int dpi : {96, 144, 192})
        for (int tasks : {0, 1, 7, 40})
            for (int tray : {0, 150}) {
                panel::Metrics metrics;
                metrics.width = MulDiv(1920, dpi, 96);
                metrics.height = MulDiv(58, dpi, 96);
                metrics.dpi = dpi;
                metrics.tasks = tasks;
                metrics.tray = MulDiv(tray, dpi, 96);
                auto l = panel::compute(metrics);
                auto inside = [&](const RECT& r) {
                    return r.left >= l.bar.left && r.right <= l.bar.right && r.top >= l.bar.top && r.bottom <= l.bar.bottom;
                };
                bool ok = inside(l.logo) && inside(l.mode) && inside(l.clock) && (int)l.spaces.size() == 5 &&
                          (int)l.tasks.size() == tasks && l.logo.right <= l.spaces[0].left &&
                          l.spaces.back().right <= (tasks ? l.tasks[0].left : l.mode.left) && l.mode.right <= l.clock.left;
                for (size_t i = 1; i < l.spaces.size(); ++i) ok = ok && l.spaces[i - 1].right <= l.spaces[i].left;
                for (auto& t : l.tasks) ok = ok && inside(t) && t.right <= l.mode.left;
                if (tray) ok = ok && l.clock.left - l.mode.right >= metrics.tray;
                check(ok, "floating panel layout keeps every element inside the bar without overlap");
            }
    {
        // Icon drawn over black/white: opaque, transparent, half-covered pixels.
        uint8_t black[12] = {10, 20, 30, 255, 0, 0, 0, 255, 50, 50, 50, 255};
        uint8_t white[12] = {10, 20, 30, 255, 255, 255, 255, 255, 178, 178, 178, 255};
        uint8_t out[12]{};
        iconpixels::resolve(black, white, out, 3);
        check(out[0] == 10 && out[1] == 20 && out[2] == 30 && out[3] == 255, "opaque icon pixel keeps colour and alpha");
        check(out[4] == 0 && out[5] == 0 && out[6] == 0 && out[7] == 0, "transparent icon pixel has zero alpha");
        check(out[11] == 127 && out[8] <= out[11] && out[9] <= out[11] && out[10] <= out[11],
              "translucent icon pixel is premultiplied");
    }
    {
        auto names = traylayout::parse(L" Discord.exe,steam.exe , ,DISCORD.EXE");
        check(names.size() == 2 && names[0] == L"discord.exe" && names[1] == L"steam.exe", "tray pin list is trimmed and de-duplicated");
        check(traylayout::join(names) == L"discord.exe, steam.exe", "tray pin list round-trips");
        check(traylayout::inDrawer(true, false, names, L"obs64.exe") && !traylayout::inDrawer(true, false, names, L"Steam.exe") &&
                  !traylayout::inDrawer(false, false, names, L"obs64.exe") && !traylayout::inDrawer(true, true, names, L"obs64.exe"),
              "only unpinned visible icons go into the drawer while collapsing");
        check(traylayout::toggle(names, L"OBS64.exe") && traylayout::pinned(names, L"obs64.exe") && traylayout::toggle(names, L"obs64.exe") &&
                  !traylayout::pinned(names, L"obs64.exe") && !traylayout::toggle(names, L""),
              "pin toggle adds, removes and rejects unknown owners");
        auto g = traylayout::grid(13);
        check(g.columns == 6 && g.rows == 3 && traylayout::grid(0).rows == 0 && traylayout::grid(2).columns == 2,
              "drawer grid wraps after six columns");
        // Per-icon keys: two icons of one program are pinned, ordered and found independently.
        auto first = traylayout::key(L"Discord.exe", L"1"), second = traylayout::key(L"discord.exe", L"2");
        check(first == L"discord.exe#1" && first != second, "icon key is exe plus id");
        std::vector<std::wstring> pins;
        check(traylayout::toggleKey(pins, L"discord.exe", first) && traylayout::pinnedKey(pins, L"discord.exe", first) &&
                  !traylayout::pinnedKey(pins, L"discord.exe", second) &&
                  traylayout::inDrawerKey(true, false, pins, L"discord.exe", second) &&
                  !traylayout::inDrawerKey(true, false, pins, L"discord.exe", first),
              "pinning one icon leaves its sibling in the drawer");
        auto legacy = traylayout::parse(L"discord.exe");
        check(traylayout::pinnedKey(legacy, L"discord.exe", second) && traylayout::toggleKey(legacy, L"discord.exe", second) &&
                  legacy.empty() && !traylayout::toggleKey(legacy, L"discord.exe", L""),
              "an old exe-only pin still matches every icon and unpins cleanly");
        std::vector<std::wstring> all{L"a#1", L"b#1", L"c#1", L"d#1"}, group{L"a#1", L"c#1", L"d#1"};
        check(traylayout::move(all, group, L"c#1", -1) && all == std::vector<std::wstring>({L"c#1", L"b#1", L"a#1", L"d#1"}),
              "moving an icon swaps it with the previous icon of its strip");
        check(!traylayout::move(all, group, L"d#1", 1) && !traylayout::move(all, group, L"zz#1", 1),
              "an icon cannot move past the end of its strip");
        check(traylayout::rank(all, L"C#1") == 0 && traylayout::rank(all, L"new#1") == all.size(), "unlisted icons sort last");
    }
    {
        auto r = snip::selection({50, 80}, {10, 20}, 100, 60);
        check(r.left == 10 && r.top == 20 && r.right == 50 && r.bottom == 60, "snip selection is normalised and clamped to the shot");
        snip::Shot shot;
        shot.w = 4;
        shot.h = 3;
        shot.pixels.resize(4 * 3 * 4);
        for (size_t i = 0; i < shot.pixels.size(); ++i) shot.pixels[i] = (uint8_t)i;
        auto part = snip::crop(shot, RECT{1, 1, 3, 3});
        check(part.size() == 2 * 2 * 4 && part[0] == shot.pixels[(1 * 4 + 1) * 4] && part[8] == shot.pixels[(2 * 4 + 1) * 4], "snip crop copies the selected rows");
    }
    {
        bool complete = true, differ = true;
        for (int i = 0; i < tr::Count; ++i) {
            auto en = tr::get((tr::Id)i, false), ru = tr::get((tr::Id)i, true);
            complete = complete && en && ru && *en && *ru;
            // The language-neutral strings are the only ones allowed to match.
            differ = differ && wcscmp(en, ru) != 0;
        }
        check(complete && differ, "every UI string exists in English and Russian");
        check(std::wstring(tr::get(tr::TabGames, true)) == L"Игры" && std::wstring(tr::get(tr::TabGames, false)) == L"Games",
              "string table returns the requested language");
        check(tr::format(tr::get(tr::RunQuoted, false), L"calc") == L"Run “calc”  —  Enter" &&
                  tr::format(tr::get(tr::RunQuoted, true), L"calc") == L"Запустить «calc»  —  Enter",
              "string template substitutes the typed text");
        tr::setLanguage(L"ru");
        bool forcedRussian = tr::russian();
        tr::setLanguage(L"en");
        bool forcedEnglish = !tr::russian();
        tr::setLanguage(L"auto");
        check(forcedRussian && forcedEnglish, "UI language can be forced from the config");
        check(glyphs::kindOf(L"action:power") == glyphs::Kind::Power && glyphs::kindOf(L"action:files") == glyphs::Kind::Files &&
                  glyphs::kindOf(L"C:\app.exe") == glyphs::Kind::None,
              "launcher actions map to their vector glyphs");
    check(glyphs::kindOf(L"ms-settings:") == glyphs::Kind::WinSettings && glyphs::kindOf(L"ms-settings:sound") == glyphs::Kind::WinSettings,
          "Windows settings links get their own glyph");
    }
    {
        wchar_t temp[MAX_PATH]{};
        GetTempPathW(MAX_PATH, temp);
        auto file = std::wstring(temp) + L"aetherui-modifier-test.ini";
        DeleteFileW(file.c_str());
        check(modifierFor(file.c_str(), FALSE) == (MOD_CONTROL | MOD_ALT), "Mod defaults to Ctrl+Alt next to Explorer");
        check(modifierFor(file.c_str(), TRUE) == MOD_WIN, "Mod is Win when AetherUI is the shell");
        WritePrivateProfileStringW(L"keys", L"modifier", L"win", file.c_str());
        check(modifierFor(file.c_str(), FALSE) == MOD_WIN, "[keys] modifier=win makes Mod the Win key next to Explorer");
        WritePrivateProfileStringW(L"keys", L"modifier", L"ctrlalt", file.c_str());
        check(modifierFor(file.c_str(), FALSE) == (MOD_CONTROL | MOD_ALT), "[keys] modifier=ctrlalt keeps Ctrl+Alt");
        WritePrivateProfileStringW(nullptr, nullptr, nullptr, file.c_str());
        DeleteFileW(file.c_str());
        // The hook table adds, replaces and removes entries and unhooks when it is empty.
        auto window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        check(window && winkeys::add(window, 7, MOD_WIN | MOD_NOREPEAT, VK_SPACE) && winkeys::table().size() == 1 &&
                  winkeys::table()[0].mods == MOD_WIN && winkeys::handle() != nullptr,
              "Win shortcut is registered with the keyboard hook");
        winkeys::add(window, 7, MOD_WIN, 'T');
        check(winkeys::table().size() == 1 && winkeys::table()[0].vk == 'T', "re-adding the same id replaces the entry");
        winkeys::add(window, 8, MOD_WIN | MOD_SHIFT, 'S');
        winkeys::remove(window, 7);
        check(winkeys::table().size() == 1 && winkeys::handle() != nullptr, "removing one entry keeps the hook for the others");
        unbindAll(window);
        check(winkeys::table().empty() && winkeys::handle() == nullptr, "removing the last entry unhooks the keyboard");
        if (window) DestroyWindow(window);
        check(taskbar::hidden(ABS_AUTOHIDE | ABS_ALWAYSONTOP) && !taskbar::hidden(ABS_ALWAYSONTOP) && !taskbar::hidden(-1),
              "taskbar auto-hide flag is read from the Explorer state");
    }
    {
        check(autostart::command(L"C:\Games\AetherUI\AetherUI.exe", true, L"") == L"\"C:\Games\AetherUI\AetherUI.exe\" --user-config",
              "autostart command line quotes the executable and keeps --user-config");
        check(autostart::command(L"C:\A\a.exe", false, L"D:\my.ini") == L"\"C:\A\a.exe\" --config \"D:\my.ini\"",
              "autostart command line carries an explicit config");
    }
    std::cout << checks << " checks passed\n";
}
