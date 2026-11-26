#include "suite_lock.hpp"
#include "../src/layout.hpp"
#include "../src/ui_settings_model.hpp"
#include "../src/search.hpp"
#include "../src/rules.hpp"
#include "../src/rules_store.hpp"
#include "../src/scratchpad.hpp"
#include "../src/common.hpp"
#include "../src/history.hpp"
#include "../src/store_apps.hpp"
#include "../src/config_transaction.hpp"
#include "../src/game.hpp"
#include "../src/paths.hpp"
#include "../src/steam_env.hpp"
#include "../src/panel_layout.hpp"
#include "../src/icon_pixels.hpp"
#include "../src/tray_layout.hpp"
#include "../src/strings.hpp"
#include "../src/taskbar.hpp"
#include "../src/autostart.hpp"
#include "../src/glyphs.hpp"
#include "../src/mixer_model.hpp"
#include "../src/file_index.hpp"
#include "../src/launcher_query.hpp"
#include "../src/web_search.hpp"
#include "../src/launcher_smart.hpp"
#include "../src/quick_model.hpp"
#include "../src/notice_app.hpp"
#include "../src/night_light.hpp"
#include "../src/clip_model.hpp"
#include "../src/clip_seal.hpp"
#include "../src/safe_model.hpp"
#include "../src/toast_model.hpp"
#include "motion_tests.hpp"
#include "media_tests.hpp"
#include "agents_shelf_tests.hpp"
#include "safe_mode_tests.hpp"
#include "snap_tests.hpp"
#include "theme_pack_tests.hpp"
#include "diagnostics_tests.hpp"
#include "live_pause_tests.hpp"
#include "text_field_tests.hpp"
#include "sysmon_tests.hpp"
#include "../src/logo_icon.hpp"
#include "../src/panel_wallpaper.hpp"
#include "snip_tests.hpp"
#include "winsettings_tests.hpp"
#include "keyboard_tests.hpp"
#include "peek_tests.hpp"
#include "archive_tests.hpp"
#include "codex_regression_tests.hpp"
#include "config_regression_tests.hpp"
#include "flyout_tests.hpp"
#include "window_effects_tests.hpp"
#include "wallpaper_seed_tests.hpp"
#include "window_reason_tests.hpp"
#include "panel_autohide_tests.hpp"
#include "task_notifications_tests.hpp"
#include "panel_pins_tests.hpp"
#include "tray_dots_tests.hpp"
#include "panel_screens_tests.hpp"
#include "device_battery_tests.hpp"
#include "bluetooth_tests.hpp"
#include "record_tests.hpp"
#include "frame_bounds_tests.hpp"
#include "fullscreen_shift_tests.hpp"
#include "auto_minimize_games_tests.hpp"
#include "license_tests.hpp"
#include "../src/recovery_journal.hpp"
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
    SuiteLock suiteLock; // one system-touching test run at a time (suite_lock.hpp)
    runCodexConfigRegressions(check);
    runCodexArchiveRegressions(check);
    runLicenseTests(check);
    { // A colour change crosses over instead of jumping (common.hpp ThemeFade: the bar and the tray on a theme or light/dark switch)
        Theme before{}, now{};
        before.bg = RGB(0, 0, 0), before.fg = RGB(255, 255, 255), before.accent = before.muted = RGB(10, 20, 30);
        now = before;
        ThemeFade fade;
        check(!fade.start(before, now, false) && !fade.running(), "theme fade: the same colours start nothing");
        now.bg = RGB(200, 100, 50), now.fg = RGB(0, 0, 0);
        Theme target = now;
        check(fade.start(before, now, false) && now.bg == before.bg && now.fg == before.fg, "theme fade: it starts from the colours on screen");
        check(fade.step(now, .12f, .24f) && now.bg != before.bg && now.bg != target.bg && GetRValue(now.bg) > 100,
              "theme fade: halfway it is in between, past the middle (eased out)");
        check(now.accent == target.accent, "theme fade: a colour that did not change stays");
        check(!fade.step(now, .5f, .24f) && now.bg == target.bg && now.fg == target.fg, "theme fade: it ends exactly on the new colours");
        now = target;
        check(!fade.start(before, now, true) && now.bg == target.bg, "theme fade: with reduced motion the new colours are simply there");
    }
    { // Night light per monitor: which [night] lines are a monitor's switch, and the gamma ramp of a warmth (night_light.hpp)
        std::wstring key;
        quick::screens::NightSetting setting;
        check(nightlight::monitorLine(L"DISPLAY_ABC1234_5&1&0&UID1=1,3400", key, setting) && setting.on && setting.kelvin == 3400 &&
                  key == L"DISPLAY_ABC1234_5&1&0&UID1",
              "night light: a monitor's line is read with its switch and warmth");
        check(nightlight::monitorLine(L"DISPLAY_ABC1234_5&1&0&UID1=0,4200", key, setting) && !setting.on, "night light: a monitor that is off is still a monitor");
        check(!nightlight::monitorLine(L"started=1", key, setting) && !nightlight::monitorLine(L"DISPLAY_X.orig=100,100,100,7", key, setting) &&
                  !nightlight::monitorLine(L"DISPLAY_X.follows=2", key, setting) && !nightlight::monitorLine(L"DISPLAY_X.noGains=1", key, setting),
              "night light: flags and the retired monitor-gain keys are no monitors");
        WORD ramp[3][256];
        const float plain[3]{1, 1, 1};
        nightlight::fillRamp(ramp, plain);
        check(ramp[0][0] == 0 && ramp[1][128] == 128 * 257 && ramp[2][255] == 65535, "night light: the straight ramp");
        float r = 1, g = 1, b = 1;
        quick::nightMultipliers(2000, r, g, b); // the warmest the slider goes
        const float warm[3]{r, g, b};
        nightlight::fillRamp(ramp, warm);
        check(ramp[0][255] == 65535 && ramp[2][255] >= 65535 / 2 - 1 && ramp[2][255] < ramp[1][255] && ramp[1][255] < ramp[0][255],
              "night light: the warmest ramp keeps red, lowers green, lowers blue most and never goes below half (Windows refuses less)");
        check(nightlight::Hold::Ramp::plain(plain) && !nightlight::Hold::Ramp::plain(warm), "night light: a straight ramp is told from a warm one");
    }
    { // Steam's app ID must not reach the programs NotNow Shell starts (steam_env.hpp)
        SetEnvironmentVariableW(L"SteamAppId", L"480");
        SetEnvironmentVariableW(L"SteamGameId", L"480");
        SetEnvironmentVariableW(L"PATH_KEEP_TEST", L"1");
        check(steamenv::drop() == 2, "Steam variables: the present ones are counted");
        check(!GetEnvironmentVariableW(L"SteamAppId", nullptr, 0) && !GetEnvironmentVariableW(L"SteamGameId", nullptr, 0),
              "Steam variables: SteamAppId and SteamGameId are gone");
        check(GetEnvironmentVariableW(L"PATH_KEEP_TEST", nullptr, 0) != 0, "Steam variables: other variables stay");
        SetEnvironmentVariableW(L"PATH_KEEP_TEST", nullptr);
        check(steamenv::drop() == 0, "Steam variables: a second run finds nothing");
    }
    { // Programs are started by Explorer, our own helpers and Explorer itself by us (explorer_launch.hpp)
        using namespace explorerlaunch;
        const std::wstring own = L"C:\\Steam\\steamapps\\common\\NotNow Shell", windows = L"C:\\Windows";
        check(wanted(L"C:\\Program Files\\App\\app.exe", own, windows, L"open"), "Explorer launch: a program elsewhere goes through Explorer");
        check(wanted(L"C:\\Program Files\\App\\app.exe", own, windows, L"runas"), "Explorer launch: as administrator too");
        check(wanted(L"ms-settings:sound", own, windows, L"open") && wanted(L"wt.exe", own, windows, nullptr), "Explorer launch: addresses and bare names too");
        check(!wanted(own + L"\\NotNowMixer.exe", own, windows, L"open"), "Explorer launch: a helper beside the core stays our child");
        check(!wanted(L"c:\\steam\\STEAMAPPS\\common\\notnow shell\\NotNow.exe", own + L"\\", windows, L"open"), "Explorer launch: the own folder is compared without case and trailing slash");
        check(wanted(own + L" Extra\\app.exe", own, windows, L"open"), "Explorer launch: a folder that only begins like ours is not ours");
        check(!wanted(L"explorer.exe", own, windows, L"open") && !wanted(L"C:\\WINDOWS\\explorer.exe", own, windows, L"open"), "Explorer launch: Explorer itself is started directly");
        check(!wanted(L"C:\\a.txt", own, windows, L"print") && !wanted(L"", own, windows, L"open"), "Explorer launch: other verbs and an empty target stay on the old path");
        check(drivePath(L"C:\\a") && drivePath(L"d:/a") && !drivePath(L"\\\\server\\share\\a") && !drivePath(L"ms-settings:sound") && !drivePath(L"wt.exe") && !drivePath(L"shell:AppsFolder\\x!y"),
              "Explorer launch: only a path on a drive is checked for existence");
        check(folderOf(L"C:\\Games\\Game\\game.exe") == L"C:\\Games\\Game" && folderOf(L"C:\\tool.exe") == L"C:\\" && folderOf(L"wt.exe").empty(),
              "Explorer launch: a file starts in its own folder");
    }
    { // config/notnow.package beside the program makes a start without options use %APPDATA% (paths.hpp, main.cpp)
        wchar_t self[MAX_PATH]{};
        GetModuleFileNameW(nullptr, self, MAX_PATH);
        std::wstring marker = self;
        marker = marker.substr(0, marker.find_last_of(L"\\/") + 1) + L"notnow.package";
        DeleteFileW(marker.c_str());
        check(!paths::packagedInstall(), "packaged install: a build folder without the marker stays portable");
        HANDLE f = CreateFileW(marker.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        check(paths::packagedInstall(), "packaged install: the marker beside the program is found");
        DeleteFileW(marker.c_str());
    }
    for (int id = 0; id < tr::Count; ++id)
        for (bool russian : {false, true})
            check(tr::get((tr::Id)id, russian) && tr::get((tr::Id)id, russian)[0], "every UI string exists in EN and RU");
    {
        // List fields are shown as chips: entries split on the field's own separator, blanks and spaces dropped.
        int lists = 0;
        for (auto& field : preferences::fields())
            if (auto separator = preferences::listSeparator(field)) {
                ++lists;
                check(field.kind == preferences::Kind::Text, "only text fields are shown as chips");
                auto sample = std::wstring(L" a ") + separator + separator + L"b" + separator;
                auto items = preferences::listItems(sample, separator);
                check(items.size() == 2 && items[0] == L"a" && items[1] == L"b", "chip list drops blanks and trims entries");
            }
        check(lists == 7, "process filters, game words, tray pins and file index drives and exclusions are lists");
        check(preferences::listItems(L"", L';').empty(), "an empty list has no chips");
        auto forced = tr::forced();
        tr::setLanguage(L"en");
        check(std::wstring(tr::pick(L"Open", L"Открыть")) == L"Open", "pick follows English");
        tr::setLanguage(L"ru");
        check(std::wstring(tr::pick(L"Open", L"Открыть")) == L"Открыть", "pick follows Russian");
        int langCount = 0;
        auto langCodes = tr::languageCodes(langCount);
        check(langCount == 21 && langCodes && std::wstring(langCodes[0]) == L"en", "21 supported languages");
        check(tr::knownCode(L"de") && tr::knownCode(L"uk") && tr::knownCode(L"zh-CN") && tr::knownCode(L"ja"),
              "known language codes recognized");
        check(!tr::knownCode(L"invalid_code"), "unknown language code rejected");
        check(std::wstring(tr::nativeName(L"de")) == L"Deutsch", "native name Deutsch");
        check(std::wstring(tr::nativeName(L"ja")) == L"日本語", "native name Japanese");
        check(std::wstring(tr::nativeName(L"zh-CN")) == L"简体中文", "native name Simplified Chinese");
        check(std::wstring(tr::nativeName(L"uk")) == L"Українська", "native name Ukrainian");
        tr::forced() = forced;
        tr::setLanguage(L"auto");
        int languageGroup = -1;
        for (auto& field : preferences::fields())
            if (field.section == L"ui" && field.key == L"language") languageGroup = field.group;
        check(languageGroup == 0, "the language choice lives in Appearance");
        // a theme bundle writes only keys the settings know, with values they accept
        auto bundle = preferences::themeBundle(L"clarity");
        check(bundle.size() == 7, "clarity sets the bar, the popups and the font (no glass key since the blur was removed)");
        for (auto& [key, value] : bundle) {
            bool known = false;
            for (auto& field : preferences::fields())
                if (field.section == L"appearance" && field.key == key) {
                    known = true;
                    check(preferences::valid(field, value), "clarity bundle values validate");
                }
            check(known, "clarity bundle keys are settings fields");
        }
        check(preferences::themeBundle(L"aether").empty() && preferences::themeBundle(L"material").empty(),
              "other themes change only their colours");
    }
    for (auto& field : preferences::fields()) {
        check(preferences::valid(field, field.fallback), "preference defaults validate");
        check(!preferences::valid(field, L"x\ny"), "preference values cannot inject INI lines");
        check(!preferences::valid(field, std::wstring(4096, L'x')), "profile values have bounded length");
        if (field.kind == preferences::Kind::Number) {
            check(preferences::valid(field, std::to_wstring(field.low)), "numeric lower bound accepted");
            check(preferences::valid(field, std::to_wstring(field.high)), "numeric upper bound accepted");
            check(!preferences::valid(field, std::to_wstring(field.high + 1)), "numeric overflow rejected");
            check(!preferences::valid(field, L"99999999999999999999999"), "integer overflow rejected");
            check(!preferences::valid(field, L"12px"), "numeric suffix rejected");
            check(!preferences::valid(field, L""), "empty number rejected");
        }
        if (field.kind == preferences::Kind::Color) {
            check(preferences::valid(field, L"a0B1c2"), "hex accepts either case");
            check(!preferences::valid(field, L"#123456"), "hex prefix rejected");
            check(!preferences::valid(field, L"12345z"), "non-hex characters rejected");
        }
        if (field.kind == preferences::Kind::Choice || field.kind == preferences::Kind::Preset) {
            for (auto& option : field.options) check(preferences::valid(field, option), "choice option validates");
            check(!preferences::valid(field, L"unknown"), "unknown preference choice rejected");
        }
        if (field.section == L"modules" && field.key == L"launcher")
            check(!preferences::valid(field, L"0"), "settings cannot disable their own launcher");
    }
    check(preferences::join(preferences::indicators(L" sound, files, SOUND , network ")) == L"sound,files,network",
          "indicator order normalizes and deduplicates");
    check(preferences::toggleIndicator(L"layout,sound,files", L"sound") == L"layout,files",
          "indicator can be removed without reordering others");
    check(preferences::toggleIndicator(L"layout,files", L"sound") == L"layout,files,sound",
          "new indicator appends");
    check(preferences::moveIndicator(L"layout,sound,files", L"files", -1) == L"layout,files,sound",
          "indicator moves one position");
    check(preferences::moveIndicator(L"layout,sound,files", L"layout", -1) == L"layout,sound,files",
          "indicator first position bounded");
    check(preferences::moveIndicator(L"layout,sound,files", L"files", 1) == L"layout,sound,files",
          "indicator last position bounded");
    check(layout::tile({0, 0, 1920, 1080}, 0, 10, 58).empty(), "no clients");
    auto one = layout::tile({-1920, 42, 1920, 1038}, 1, 10, 58);
    check(one.size() == 1 && one[0].x == -1910 && one[0].y == 52 && one[0].w == 1900 && one[0].h == 1018,
          "single window and negative monitor origin");
    { // [windows] layoutRules: the layout follows the number of windows
        auto rules = layout::parseRules(L"4:grid; 7 : Columns ;bad;0:grid;3:nonsense;x:grid;123:grid;,");
        check(rules.size() == 2 && rules[0].from == 4 && rules[0].mode == layout::Mode::Grid && rules[1].from == 7 && rules[1].mode == layout::Mode::Columns,
              "layout rules: valid pairs kept in order, bad ones ignored");
        check(layout::parseRules(L"").empty() && layout::parseRules(L";;").empty(), "no rules is fine");
        auto reversed = layout::parseRules(L"7:columns,4:grid");
        check(reversed.size() == 2 && reversed[0].from == 4, "layout rules are sorted by number");
        check(layout::modeForCount(layout::Mode::Master, rules, 1) == layout::Mode::Master && layout::modeForCount(layout::Mode::Master, rules, 3) == layout::Mode::Master,
              "below the first rule the base layout applies");
        check(layout::modeForCount(layout::Mode::Master, rules, 4) == layout::Mode::Grid && layout::modeForCount(layout::Mode::Master, rules, 6) == layout::Mode::Grid,
              "a rule applies from its number on");
        check(layout::modeForCount(layout::Mode::Master, rules, 7) == layout::Mode::Columns && layout::modeForCount(layout::Mode::Master, rules, 40) == layout::Mode::Columns,
              "the rule with the largest fitting number wins");
        check(layout::modeForCount(layout::Mode::Monocle, {}, 9) == layout::Mode::Monocle, "no rules keeps the base layout");
    }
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
    check(wildcard(L"NotN?w.*", L"NotNow.Fixture"), "class wildcard");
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
    check(parseHotkey(L"Win+Ctrl+Home", mods, key) && key == VK_HOME && (mods & MOD_WIN) && (mods & MOD_CONTROL), "Home is a hotkey name");
    check(parseHotkey(L"Win+Comma", mods, key) && key == VK_OEM_COMMA, "Comma is a hotkey name");
    {
        auto blockedIni = std::wstring(_wgetenv(L"TEMP")) + L"\\notnow-blocked-unit.ini";
        DeleteFileW(blockedIni.c_str());
        auto has = [](const std::vector<std::pair<UINT, UINT>>& list, UINT m, UINT k) {
            return std::find(list.begin(), list.end(), std::make_pair(m, k)) != list.end();
        };
        auto defaults = blockedChords(blockedIni.c_str());
        check(has(defaults, MOD_WIN, 'D') && has(defaults, MOD_WIN, 'M') && has(defaults, MOD_WIN | MOD_CONTROL, VK_LEFT) &&
                  has(defaults, MOD_WIN, VK_OEM_COMMA) && has(defaults, MOD_WIN, 'Q') && !has(defaults, MOD_WIN, 'E') && !has(defaults, MOD_WIN, 'L'),
              "blocked chords default list swallows show-desktop and friends, leaves Win+E and Win+L");
        WritePrivateProfileStringW(L"keys", L"blocked", L"Win+D;nonsense;Win+Q;Win+D", blockedIni.c_str());
        auto custom = blockedChords(blockedIni.c_str());
        check(custom.size() == 2 && has(custom, MOD_WIN, 'D') && has(custom, MOD_WIN, 'Q'), "blocked chords skip unparsable and repeated entries");
        WritePrivateProfileStringW(L"keys", L"float", L"Win+D", blockedIni.c_str());
        check(!has(blockedChords(blockedIni.c_str()), MOD_WIN, 'D'), "a chord the user gave to an action is never swallowed");
        WritePrivateProfileStringW(L"keys", L"blocked", L"", blockedIni.c_str());
        check(blockedChords(blockedIni.c_str()).empty(), "an empty blocked list gives every chord back to Windows");
        DeleteFileW(blockedIni.c_str());
    }
    check(listedProcess(L"brave.exe;Chrome.EXE", L"CHROME.exe") && listedProcess(L" mpv.exe ; vlc.exe", L"vlc.exe") && !listedProcess(L"brave.exe", L"dota2.exe") && !listedProcess(L"", L"brave.exe") && !listedProcess(L"brave.exe", L"brave.exe.old"),
          "keepHooks list matches image names exactly, ignoring case and spaces");
    // A flyout anchor travels as one message result: any screen point (negative on a monitor left of the main one) survives.
    {
        POINT back{};
        check(unpackAnchor(packAnchor({3768, 1241}), back) && back.x == 3768 && back.y == 1241, "an anchor round-trips");
        check(unpackAnchor(packAnchor({-1920, -40}), back) && back.x == -1920 && back.y == -40, "a negative anchor round-trips");
        check(!unpackAnchor(0, back), "0 means no answer, even for the point 0,0");
        check(unpackAnchor(packAnchor({0, 0}), back) && back.x == 0 && back.y == 0, "the point 0,0 is an answer");
    }
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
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
    check(appMatch(searchFold(L"Steam"), L"steam") > appMatch(searchFold(L"Steam Client Bootstrapper"), L"steam"), "exact app name first");
    check(appMatch(searchFold(L"Dota 2"), L"dota2") >= 1000 && appMatch(searchFold(L"Dota 2"), L"dota 2") >= 1000, "spacing forgiven");
    check(appMatch(searchFold(L"Steam"), L"ыеуфь") >= 1000 && appMatch(searchFold(L"Телеграм"), L"ntktuhfv") >= 1000, "wrong layout found");
    check(appMatch(searchFold(L"Notepad"), L"xyz") == -1, "app non-match");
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
    auto stagePath = std::wstring(configTemp) + L".settings-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                     std::to_wstring(GetCurrentThreadId()) + L".tmp";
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
                          {600, {200, L"NotNow.exe"}},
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
              "apps started from NotNow Shell launched by Steam are not games");
        check(game::launchedBy(310, table, launchers, helpers, 600), "games stay detected when NotNow Shell runs from Steam");
    }
    {
        wchar_t base[MAX_PATH];
        check(GetTempFileNameW(temp, L"WOP", 0, base) != 0, "user config fixture reserved");
        DeleteFileW(base);
        std::wstring install = std::wstring(base) + L"-install", user = std::wstring(base) + L"-user";
        check(CreateDirectoryW(install.c_str(), nullptr) && CreateDirectoryW(user.c_str(), nullptr),
              "user config fixture folders created");
        WritePrivateProfileStringW(L"windows", L"gap", L"10", (install + L"\\notnow.ini").c_str());
        auto config = paths::userConfig(install, user);
        check(config == user + L"\\NotNow\\notnow.ini" && ini(config.c_str(), L"windows", L"gap") == L"10",
              "first run seeds per-user configuration from shipped defaults");
        WritePrivateProfileStringW(L"windows", L"gap", L"25", config.c_str());
        WritePrivateProfileStringW(L"windows", L"gap", L"12", (install + L"\\notnow.ini").c_str());
        check(ini(paths::userConfig(install, user).c_str(), L"windows", L"gap") == L"25",
              "updated shipped defaults never overwrite user settings");
        check(paths::userConfig(install, L"") == install + L"\\notnow.ini", "missing APPDATA falls back to install");
        WritePrivateProfileStringW(nullptr, nullptr, nullptr, config.c_str());
        DeleteFileW(config.c_str());
        RemoveDirectoryW((user + L"\\NotNow").c_str());
        RemoveDirectoryW(user.c_str());
        DeleteFileW((install + L"\\notnow.ini").c_str());
        check(RemoveDirectoryW(install.c_str()) != 0, "user config fixture removed");
    }
    for (int dpi : {96, 144, 192})
        for (int tasks : {0, 1, 7, 40})
            for (int tray : {0, 150})
                for (int cellPercent : {86, 100, 114}) {
                panel::Metrics metrics;
                metrics.width = MulDiv(1920, dpi, 96);
                metrics.cellPercent = cellPercent;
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
                // The embedded tray (it also holds the sound, network and battery modules) ends right before the clock.
                ok = ok && metrics.width - panel::trayInset(metrics.margin, dpi) == l.clock.left - panel::scale(8, dpi);
                if (tray) ok = ok && l.clock.left - l.mode.right >= metrics.tray;
                check(ok, "floating panel layout keeps every element inside the bar without overlap");
                }
    for (int dpi : {96, 144, 192}) { // a thicker bar grows its cells; up to the default 42 dp bar they stay 30 dp
        check(panel::pillSize(MulDiv(42, dpi, 96), dpi) == MulDiv(30, dpi, 96), "default bar keeps 30 dp cells");
        check(panel::pillSize(MulDiv(28, dpi, 96), dpi) == MulDiv(28, dpi, 96) - 4, "thin bar keeps its margin around the cells");
        check(panel::pillSize(MulDiv(90, dpi, 96), dpi) == MulDiv(78, dpi, 96), "thick bar gets bigger cells");
    }
    check(panel::formatOrder(panel::parseOrder(L"")) == L"logo,spaces,tasks,mode,tray,clock", "no panelOrder = the default order");
    check(preferences::panelOrderValid(L"") && preferences::panelOrderValid(L"clock,logo") && preferences::panelOrderValid(L"logo,spaces,tasks,mode,tray,clock") &&
              !preferences::panelOrderValid(L"logo,logo") && !preferences::panelOrderValid(L"widget") && !preferences::panelOrderValid(L"logo,") && !preferences::panelOrderValid(L"Logo"),
          "the settings validator accepts only known panel parts, each once");
    check(panel::formatOrder(panel::parseOrder(L"clock, logo;clock,bogus")) == L"clock,logo,spaces,tasks,mode,tray",
          "panelOrder ignores repeats and unknown names and keeps every part");
    {   // any order of the parts, both directions, edit mode on and off: the parts follow each other inside the bar without overlap
        std::vector<panel::Block> order = panel::defaultOrder();
        std::sort(order.begin(), order.end());
        bool ok = true;
        int permutations = 0;
        do {
            ++permutations;
            for (bool vertical : {false, true})
                for (bool editing : {false, true})
                    for (int tray : {0, 150}) {
                        panel::Metrics metrics;
                        metrics.dpi = 144;
                        metrics.vertical = vertical;
                        metrics.width = vertical ? MulDiv(58, 144, 96) : MulDiv(1920, 144, 96);
                        metrics.height = vertical ? MulDiv(1080, 144, 96) : MulDiv(58, 144, 96);
                        metrics.tasks = 6;
                        metrics.tray = MulDiv(tray, 144, 96);
                        metrics.order = order;
                        metrics.editing = editing;
                        auto l = panel::compute(metrics);
                        long previousEnd = -1;
                        for (auto b : order) {
                            const RECT& r = l.block[(int)b];
                            if (b == panel::Block::Tray && !tray) {
                                ok = ok && r.right == r.left;
                                continue;
                            }
                            long start = vertical ? r.top : r.left, end = vertical ? r.bottom : r.right;
                            ok = ok && r.left >= l.bar.left && r.right <= l.bar.right && r.top >= l.bar.top && r.bottom <= l.bar.bottom &&
                                 start >= previousEnd && end >= start;
                            previousEnd = end;
                        }
                        ok = ok && (editing == (l.done.right > l.done.left)) && (int)l.tasks.size() == 6 && (int)l.spaces.size() == 5;
                        if (editing) ok = ok && (vertical ? l.done.top : l.done.left) >= previousEnd;
                        for (auto& t : l.tasks) {
                            const RECT& area = l.block[(int)panel::Block::Tasks];
                            ok = ok && t.left >= area.left && t.right <= area.right && t.top >= area.top && t.bottom <= area.bottom;
                        }
                    }
        } while (std::next_permutation(order.begin(), order.end()));
        check(permutations == 720 && ok, "every order of the panel parts lays out inside the bar without overlap");
    }
    {   // length, place, hidden parts and round ends of the bar (both directions): everything stays inside the bar, in the same order
        bool ok = true;
        for (bool vertical : {false, true})
            for (int dpi : {96, 144})
                for (int tasks : {0, 3, 40})
                    for (int mode : {0, 1, 2, 3}) { // 0 whole edge, 1 content, 2 percent 60, 3 percent 30
                        for (int align : {0, 1, 2})
                            for (unsigned hidden : {0u, 1u << (int)panel::Block::Clock, (1u << (int)panel::Block::Logo) | (1u << (int)panel::Block::Spaces)})
                                for (int radius : {0, 8, 100})
                                    for (bool editing : {false, true}) {
                                        panel::Metrics m;
                                        m.dpi = dpi;
                                        m.vertical = vertical;
                                        m.width = vertical ? MulDiv(58, dpi, 96) : MulDiv(1920, dpi, 96);
                                        m.height = vertical ? MulDiv(1080, dpi, 96) : MulDiv(58, dpi, 96);
                                        m.tasks = tasks;
                                        m.tray = MulDiv(100, dpi, 96);
                                        m.lengthContent = mode == 1;
                                        m.lengthPercent = mode == 2 ? 60 : mode == 3 ? 30 : 100;
                                        m.align = align;
                                        m.hidden = hidden;
                                        m.radius = radius;
                                        m.editing = editing;
                                        auto l = panel::compute(m);
                                        auto main = [&](const RECT& r) { return std::make_pair(vertical ? r.top : r.left, vertical ? r.bottom : r.right); };
                                        auto bar = main(l.bar);
                                        int edgeLength = (vertical ? m.height : m.width) - 2 * panel::scale(m.margin, dpi);
                                        int length = bar.second - bar.first;
                                        int fullFrom = panel::scale(m.margin, dpi);
                                        ok = ok && length > 0 && length <= edgeLength && bar.first >= fullFrom && bar.second <= fullFrom + edgeLength;
                                        if (mode == 0) ok = ok && length == edgeLength;
                                        if (mode >= 1 && length < edgeLength) { // a short bar sits where it was asked to
                                            if (align == 0) ok = ok && bar.first == fullFrom;
                                            if (align == 2) ok = ok && bar.second == fullFrom + edgeLength;
                                            if (align == 1) ok = ok && std::abs((bar.first - fullFrom) - (fullFrom + edgeLength - bar.second)) <= 1;
                                        }
                                        for (int b = 0; b < panel::BlockCount; ++b) {
                                            const RECT& r = l.block[b];
                                            bool empty = r.right <= r.left || r.bottom <= r.top;
                                            bool hiddenNow = !editing && (hidden & (1u << b));
                                            if (hiddenNow) {
                                                ok = ok && empty;
                                                continue;
                                            }
                                            if (empty) continue;
                                            auto span = main(r);
                                            ok = ok && span.first >= bar.first && span.second <= bar.second;
                                        }
                                        ok = ok && (hidden == 0 || editing || (l.clock.right <= l.clock.left) == ((hidden & (1u << (int)panel::Block::Clock)) != 0));
                                    }
                    }
        check(ok, "length, alignment, hidden parts and round ends keep every part inside the bar");
        check(panel::parseMask(L"clock,logo") == ((1u << (int)panel::Block::Clock) | (1u << (int)panel::Block::Logo)) && panel::parseMask(L"") == 0 &&
                  panel::parseMask(L"logo,spaces,tasks,mode,tray,clock") == 0 && panel::formatMask(panel::parseMask(L"clock;logo")) == L"logo,clock",
              "the hidden-parts list round-trips and never hides everything");
        { // the window title: no part of its own on the bar (its name is drawn inside the button of the window in front), only a switch
            using panel::Block;
            panel::Metrics m;
            m.dpi = 96; m.width = 1600; m.height = 60; m.spaces = 4; m.tasks = 3; m.tray = 120;
            auto plain = panel::compute(m);
            m.order = {Block::Logo, Block::Spaces, Block::Tasks, Block::Title, Block::Mode, Block::Tray, Block::Clock};
            auto with = panel::compute(m);
            auto empty = [](const RECT& r) { return r.right <= r.left || r.bottom <= r.top; };
            check(empty(plain.block[(int)Block::Title]) && empty(with.block[(int)Block::Title]) && empty(with.title) &&
                      panel::parseOrder(L"logo,title").back() == Block::Clock,
                  "title: takes no room of its own on the bar, listed or not");
            check(plain.block[(int)Block::Tasks].right == with.block[(int)Block::Tasks].right, "title: listing it does not shrink the windows");
            m.vertical = true; m.width = 60; m.height = 1200;
            check(empty(panel::compute(m).block[(int)Block::Title]), "title: not on a vertical bar");
            check(panel::parseMask(L"logo,spaces,tasks,mode,tray,clock") == 0 && panel::parseMask(L"title") == (1u << (int)Block::Title), "title: hiding the title alone is allowed");
        }
        { // files: the Explorer button as a part of its own (13.11.2026): listed = on the bar one task cell long, not listed = no room
            using panel::Block;
            panel::Metrics m;
            m.width = 1600; m.height = 48; m.dpi = 96; m.tasks = 4;
            auto plain = panel::compute(m);
            m.order = {Block::Logo, Block::Files, Block::Spaces, Block::Tasks, Block::Mode, Block::Tray, Block::Clock};
            auto without = panel::compute(m); // listed but the panel did not say it has the button: nothing is placed
            m.files = true; m.tasks = 3;
            auto with = panel::compute(m);
            auto empty = [](const RECT& r) { return r.right <= r.left; };
            check(empty(plain.block[(int)Block::Files]) && empty(without.block[(int)Block::Files]) && !empty(with.block[(int)Block::Files]) &&
                      with.files.right - with.files.left > 0 && with.tasks.size() == 3 && panel::parseOrder(L"files").front() == Block::Files &&
                      !panel::isWidget(Block::Files) && std::wstring(panel::blockName(Block::Files)) == L"files",
                  "files: the Explorer part takes a cell of its own only when listed and wanted");
        }
        { // desktop: the show-desktop corner (13.11.2026), a thin strip, on the bar only when listed and wanted
            using panel::Block;
            panel::Metrics m;
            m.width = 1600; m.height = 48; m.dpi = 96; m.tasks = 3;
            m.order = {Block::Logo, Block::Spaces, Block::Tasks, Block::Mode, Block::Tray, Block::Clock, Block::Desktop};
            auto without = panel::compute(m);
            m.desktop = true;
            auto with = panel::compute(m);
            auto empty = [](const RECT& r) { return r.right <= r.left; };
            check(empty(without.block[(int)Block::Desktop]) && !empty(with.block[(int)Block::Desktop]) && !empty(with.desktop) &&
                      with.desktop.right - with.desktop.left <= 16 && with.desktop.left >= with.clock.right - 2 && !panel::isWidget(Block::Desktop) &&
                      std::wstring(panel::blockName(Block::Desktop)) == L"desktop" && panel::parseOrder(L"desktop").front() == Block::Desktop,
                  "desktop: the show-desktop corner is a thin strip after the clock, only when listed and wanted");
        }
        { // zones: the classic zones (before the windows / the windows / after them) reproduce the one-run bar exactly
            using panel::Block;
            int zones[panel::BlockCount]{};
            check(panel::parseZones(L"llccrrr", zones) && zones[2] == 1 && zones[3] == 1 && zones[6] == 2 && panel::formatZones(zones) == std::wstring(L"llcc") + std::wstring(panel::BlockCount - 4, L'r') &&
                      !panel::parseZones(L"", zones) && !panel::parseZones(L"llx", zones) &&
                      !panel::parseZones(std::wstring(panel::BlockCount + 1, L'l'), zones) &&
                      panel::parseZones(L"lc", zones) && zones[0] == 0 && zones[1] == 1 && zones[2] == 1 && zones[5] == 2,
                  "zones: the zone list parses and formats, a short list keeps the classic place of the rest");
            std::vector<std::vector<Block>> orders = {panel::defaultOrder(),
                                                      {Block::Clock, Block::Tray, Block::Mode, Block::Tasks, Block::Spaces, Block::Logo},
                                                      {Block::Logo, Block::Tasks, Block::Spaces, Block::Title, Block::Mode, Block::Tray, Block::Clock},
                                                      {Block::Tasks, Block::Logo, Block::Clock}};
            bool same = true;
            int cases = 0;
            for (auto& order : orders)
                for (int dpi : {96, 144, 192})
                    for (int width : {700, 1100, 1600, 2560})
                        for (int tasks : {0, 3, 12})
                            for (bool islands : {false, true})
                                for (bool editing : {false, true})
                                    for (unsigned hidden : {0u, 1u << (int)Block::Clock}) {
                                        panel::Metrics a;
                                        a.dpi = dpi; a.width = width; a.height = 60; a.spaces = 5; a.tasks = tasks; a.tray = 130;
                                        a.order = order; a.islands = islands; a.hidden = hidden; a.margin = 8; a.radius = 12;
                                        panel::Metrics b = a;
                                        b.zoned = true;
                                        panel::classicZones(order, b.zone);
                                        auto la = panel::compute(a), lb = panel::compute(b);
                                        ++cases;
                                        if (editing) continue; // edit mode places Done, Cancel and Reset itself (checked below)
                                        for (int i = 0; i < panel::BlockCount; ++i) same &= EqualRect(&la.block[i], &lb.block[i]) != 0;
                                        same &= la.tasks.size() == lb.tasks.size() && la.spaces.size() == lb.spaces.size() && la.islands.size() == lb.islands.size() &&
                                                EqualRect(&la.bar, &lb.bar) != 0 && la.overflow == lb.overflow;
                                        for (size_t i = 0; i < la.islands.size() && i < lb.islands.size(); ++i) same &= EqualRect(&la.islands[i], &lb.islands[i]) != 0;
                                    }
            check(same && cases > 0, "zones: classic zones give the same bar as no zones (blocks, windows, islands, overflow)");
            // The middle zone is centred; the right zone ends where the bar ends; the left one starts where it starts.
            panel::Metrics m;
            m.dpi = 96; m.width = 1600; m.height = 60; m.spaces = 4; m.tasks = 3; m.tray = 120;
            m.order = {Block::Logo, Block::Spaces, Block::Tasks, Block::Tray, Block::Mode, Block::Clock, Block::Title};
            m.zoned = true;
            int z[panel::BlockCount] = {0, 0, 0, 1, 2, 2, 2}; // logo, spaces, tasks | the tray in the middle (the title has no room of its own)
            z[(int)Block::Tray] = 1; z[(int)Block::Mode] = 2; z[(int)Block::Clock] = 2; z[(int)Block::Tasks] = 0;
            std::copy(std::begin(z), std::end(z), std::begin(m.zone));
            auto lz = panel::compute(m);
            const RECT& title = lz.block[(int)Block::Tray];
            long middle = (title.left + title.right) / 2, barMiddle = (lz.bar.left + lz.bar.right) / 2;
            check(!lz.overfull && title.right - title.left == 120 && std::labs(middle - barMiddle) <= 12 &&
                      lz.block[(int)Block::Clock].right <= lz.bar.right && lz.block[(int)Block::Clock].right >= lz.bar.right - 12 &&
                      lz.block[(int)Block::Tasks].right + 8 <= title.left && title.right + 8 <= lz.block[(int)Block::Mode].left,
                  "zones: the middle zone sits in the middle, the right zone at the end, the windows fill the left zone up to the middle one");
            // No window strip anywhere: left parts at the start, right parts at the end, a gap between.
            m.tasks = 0;
            z[(int)Block::Tasks] = 0;
            m.hidden = 1u << (int)Block::Tasks;
            auto lw = panel::compute(m);
            check(lw.block[(int)Block::Logo].left <= lw.bar.left + 16 && lw.block[(int)Block::Clock].right >= lw.bar.right - 16 &&
                      lw.block[(int)Block::Spaces].right < lw.block[(int)Block::Tray].left,
                  "zones: without windows the zones keep to their ends");
            m.hidden = 0;
            // Too narrow: the zones fall back to one run, nothing leaves the bar.
            m.width = 420; m.tasks = 6;
            auto ln = panel::compute(m);
            bool inside = true;
            for (auto& r : ln.block)
                if (r.right > r.left) inside &= r.left >= ln.bar.left && r.right <= ln.bar.right;
            check(inside, "zones: a bar too short for its zones still keeps every part inside");
            // Edit mode on a zoned bar: Done, Cancel and Reset close the bar, the parts keep out of them.
            m.width = 1600; m.editing = true;
            auto le = panel::compute(m);
            check(!le.overfull && le.done.right > le.done.left && le.cancel.left > le.done.right && le.reset.left > le.cancel.right && le.reset.right <= le.bar.right &&
                      le.block[(int)Block::Clock].right < le.done.left,
                  "zones: edit mode puts Done, Cancel and Reset at the end of a zoned bar");
            { // free places: room before a part of the left zone moves it from the start, room after one of the right zone from the end, a centred one by half
                panel::Metrics f = m;
                f.editing = false; f.width = 1600; f.tasks = 3;
                auto base = panel::compute(f);
                f.pad[(int)Block::Logo] = 100; // dp: px at 96 dpi
                auto moved = panel::compute(f);
                f.pad[(int)Block::Logo] = 0; f.pad[(int)Block::Clock] = -60;
                auto right = panel::compute(f);
                f.pad[(int)Block::Clock] = 0; f.pad[(int)Block::Tray] = 80;
                auto centre = panel::compute(f);
                f.pad[(int)Block::Tray] = 0; f.pad[(int)Block::Logo] = 5000; // far too much for the bar: the zones are given up, nothing leaves the bar
                auto crowded = panel::compute(f);
                bool kept = crowded.overfull;
                for (auto& r : crowded.block)
                    if (r.right > r.left) kept &= r.left >= crowded.bar.left && r.right <= crowded.bar.right;
                check(!moved.overfull && moved.block[(int)Block::Logo].left == base.block[(int)Block::Logo].left + 100 &&
                          right.block[(int)Block::Clock].right == base.block[(int)Block::Clock].right - 60 &&
                          std::labs((centre.block[(int)Block::Tray].left - base.block[(int)Block::Tray].left) - 40) <= 2 && kept,
                      "pads: a free place moves a part along its zone, a crowded bar gives the zones up");
                int zoneText[panel::BlockCount]{}, otherZones[panel::BlockCount]{}, padsIn[panel::BlockCount]{}, padsOut[panel::BlockCount]{};
                panel::parseZones(L"llcrrrr", zoneText);
                panel::parseZones(L"cllrrrr", otherZones);
                padsIn[0] = 40; padsIn[5] = -20;
                auto text = panel::formatPads(zoneText, padsIn);
                check(panel::widgetBlock(L"media") == (int)Block::WMedia && panel::widgetBlock(L"mic") == (int)Block::WMic && panel::widgetBlock(L"devices") == (int)Block::WDevices &&
                          panel::widgetBlock(L"shelf") == (int)Block::WShelf && panel::isWidget(Block::WShelf) && panel::parseOrder(L"logo,w-mic,tasks,w-shelf,clock").size() == 8 &&
                          std::wstring(panel::widgetOf(Block::WDevices)) == L"devices",
                      "widgets: the player, microphone, device charge and shelf are parts of the bar of their own");
                check(panel::parsePads(text, zoneText, padsOut) && padsOut[0] == 40 && padsOut[5] == -20 && !panel::parsePads(text, otherZones, padsOut) &&
                          !panel::parsePads(L"", zoneText, padsOut) && !panel::parsePads(std::wstring(panel::formatZones(zoneText)) + L":x", zoneText, padsOut),
                      "pads: the free places parse and format, places made for other zones are dropped");
            }
            m.vertical = true; m.width = 60; m.height = 1200; m.editing = false;
            auto lv = panel::compute(m);
            check(lv.block[(int)Block::Logo].top <= lv.bar.top + 16 && lv.block[(int)Block::Clock].bottom >= lv.bar.bottom - 16, "zones: a vertical bar works the same along its length");
        }
        { // the logo picture: any picture becomes a 128x128 PNG with the same proportions and a transparent margin
            unsigned w = 0, h = 0;
            logoicon::fit(1000, 500, w, h);
            bool sizes = w == 128 && h == 64;
            logoicon::fit(10, 10, w, h);
            sizes &= w == 128 && h == 128;
            logoicon::fit(5000, 10, w, h);
            sizes &= w == 128 && h == 1;
            check(sizes, "logo picture: fitted into the square keeping proportions, never zero");
            wchar_t temp[MAX_PATH]{};
            GetTempPathW(MAX_PATH, temp);
            std::wstring bmp = std::wstring(temp) + L"nn-logo-test.bmp", png = std::wstring(temp) + L"nn-logo-test.png";
            {   // a 20x10 red 24-bit bitmap, written by hand
                const int bw = 20, bh = 10, stride = (bw * 3 + 3) / 4 * 4, size = 54 + stride * bh;
                std::vector<uint8_t> file(size, 0);
                auto put32 = [&](int at, uint32_t v) { for (int i = 0; i < 4; ++i) file[at + i] = (uint8_t)(v >> (8 * i)); };
                file[0] = 'B'; file[1] = 'M';
                put32(2, size); put32(10, 54); put32(14, 40); put32(18, bw); put32(22, bh);
                file[26] = 1; file[28] = 24; put32(34, stride * bh);
                for (int y = 0; y < bh; ++y)
                    for (int x = 0; x < bw; ++x) file[54 + y * stride + x * 3 + 2] = 255; // red
                HANDLE out = CreateFileW(bmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                DWORD written = 0;
                if (out != INVALID_HANDLE_VALUE) { WriteFile(out, file.data(), (DWORD)file.size(), &written, nullptr); CloseHandle(out); }
            }
            bool converted = logoicon::convert(bmp, png);
            unsigned lw = 0, lh = 0;
            std::vector<uint8_t> px;
            bool loaded = converted && logoicon::load(png, lw, lh, px) && lw == 128 && lh == 128;
            auto alphaAt = [&](int x, int y) { return px[((size_t)y * 128 + x) * 4 + 3]; };
            auto redAt = [&](int x, int y) { return px[((size_t)y * 128 + x) * 4 + 2]; };
            check(loaded && alphaAt(64, 64) == 255 && redAt(64, 64) > 240 && alphaAt(64, 5) == 0 && alphaAt(0, 0) == 0,
                  "logo picture: a 2:1 bitmap becomes a 128x128 PNG, picture in the middle, margin transparent");
            check(!logoicon::convert(std::wstring(temp) + L"nn-no-such-picture.png", png) && !logoicon::convert(bmp + L".missing", png),
                  "logo picture: a missing file is refused");
            DeleteFileW(bmp.c_str());
            DeleteFileW(png.c_str());
        }
        panel::Metrics a, b;
        a.dpi = b.dpi = 96; a.width = b.width = 1920; a.height = b.height = 58; a.tasks = b.tasks = 4;
        b.lengthContent = true;
        auto la = panel::compute(a), lb = panel::compute(b);
        check(lb.bar.right - lb.bar.left < la.bar.right - la.bar.left && lb.tasks.size() == 4 && lb.tasks[3].right <= lb.block[(int)panel::Block::Tasks].right,
              "a bar that is as long as its content is shorter than the edge and still holds every window");
        panel::Metrics c = a;
        c.radius = 100;
        c.lengthContent = true;
        auto lc = panel::compute(c);
        check(lc.logo.left - lc.bar.left >= (lc.bar.bottom - lc.bar.top) / 4 - 1, "a capsule keeps its first part away from the round end");
    }
    for (int dpi : {96, 144, 192})
        for (int tasks : {0, 1, 7, 60})
            for (int tray : {0, 150})
                for (int thickness : {44, 58, 106})
                    for (int cellPercent : {86, 100, 114}) {
                    panel::Metrics metrics;
                    metrics.cellPercent = cellPercent;
                    metrics.vertical = true;
                    metrics.width = MulDiv(thickness, dpi, 96);
                    metrics.height = MulDiv(1080, dpi, 96);
                    metrics.dpi = dpi;
                    metrics.tasks = tasks;
                    metrics.tray = MulDiv(tray, dpi, 96);
                    auto l = panel::compute(metrics);
                    // Impossible all-visible cases now have a 24 dp target and More; covered exhaustively in batch2_layout.
                    if (l.hiddenTasks || !l.overflow.empty()) continue;
                    auto inside = [&](const RECT& r) {
                        return r.left >= l.bar.left && r.right <= l.bar.right && r.top >= l.bar.top && r.bottom <= l.bar.bottom;
                    };
                    bool ok = inside(l.logo) && inside(l.mode) && inside(l.clock) &&
                              (int)l.spaces.size() == 5 && (int)l.tasks.size() == tasks && l.logo.bottom <= l.spaces[0].top &&
                              l.spaces.back().bottom <= (tasks ? l.tasks[0].top : l.mode.top) &&
                              l.mode.bottom <= l.clock.top;
                    for (size_t i = 1; i < l.spaces.size(); ++i) ok = ok && l.spaces[i - 1].bottom <= l.spaces[i].top;
                    for (size_t i = 0; i < l.tasks.size(); ++i)
                        ok = ok && inside(l.tasks[i]) && l.tasks[i].bottom <= l.mode.top &&
                             (i == 0 || l.tasks[i - 1].bottom <= l.tasks[i].top);
                    // The tray slot ends right above the clock and starts below the mode label.
                    ok = ok && metrics.height - panel::trayInsetVertical(metrics.margin, dpi) ==
                                   l.clock.top - panel::scale(8, dpi);
                    if (tray) ok = ok && l.clock.top - l.mode.bottom >= metrics.tray;
                    check(ok, "vertical panel layout stacks every element inside the bar without overlap");
                }
    {
        check(panel::parseEdge(L"bottom") == panel::Edge::Bottom && panel::parseEdge(L"LEFT") == panel::Edge::Left &&
                  panel::parseEdge(L"Right") == panel::Edge::Right && panel::parseEdge(L"top") == panel::Edge::Top &&
                  panel::parseEdge(L"") == panel::Edge::Top && panel::parseEdge(L"diagonal") == panel::Edge::Top,
              "panelPosition accepts the four edges and falls back to top");
        RECT monitor{100, 50, 2100, 1250};
        auto left = panel::band(monitor, 60, panel::Edge::Left), right = panel::band(monitor, 60, panel::Edge::Right);
        auto top = panel::band(monitor, 60, panel::Edge::Top), bottom = panel::band(monitor, 60, panel::Edge::Bottom);
        check(left.left == 100 && left.right == 160 && left.top == 50 && left.bottom == 1250 && right.left == 2040 &&
                  right.right == 2100 && top.top == 50 && top.bottom == 110 && top.left == 100 && top.right == 2100 &&
                  bottom.top == 1190 && bottom.bottom == 1250,
              "panel band hugs the chosen monitor edge");
        auto rest = panel::without(monitor, 60, panel::Edge::Right);
        auto restLeft = panel::without(monitor, 60, panel::Edge::Left);
        check(rest.right == 2040 && rest.left == 100 && restLeft.left == 160 && restLeft.right == 2100 &&
                  panel::without(monitor, 60, panel::Edge::Top).top == 110 &&
                  panel::without(monitor, 60, panel::Edge::Bottom).bottom == 1190,
              "tiling area excludes the panel band on any edge");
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
        auto file = std::wstring(temp) + L"notnow-modifier-test.ini";
        DeleteFileW(file.c_str());
        check(modifierFor(file.c_str(), FALSE) == MOD_WIN, "Mod defaults to Win next to Explorer (owner, 10.11.2026)");
        check(modifierFor(file.c_str(), TRUE) == MOD_WIN, "Mod is Win when NotNow Shell is the shell");
        WritePrivateProfileStringW(L"keys", L"modifier", L"win", file.c_str());
        check(modifierFor(file.c_str(), FALSE) == MOD_WIN, "[keys] modifier=win makes Mod the Win key next to Explorer");
        WritePrivateProfileStringW(L"keys", L"modifier", L"ctrlalt", file.c_str());
        check(modifierFor(file.c_str(), FALSE) == (MOD_CONTROL | MOD_ALT), "[keys] modifier=ctrlalt keeps Ctrl+Alt");
        check(!keyboardHookAllowed(file.c_str(), FALSE), "modifier=ctrlalt installs no keyboard hook next to Explorer");
        WritePrivateProfileStringW(L"keys", L"modifier", L"winctrlalt", file.c_str());
        check(modifierFor(file.c_str(), FALSE) == (MOD_WIN | MOD_CONTROL | MOD_ALT), "[keys] modifier=winctrlalt makes Mod Win+Ctrl+Alt");
        check(!keyboardHookAllowed(file.c_str(), FALSE), "modifier=winctrlalt installs no keyboard hook next to Explorer");
        check(keyboardHookAllowed(file.c_str(), TRUE), "the shell itself may still use the keyboard hook");
        check(hotkeyText(file.c_str(), L"launcher", L"Mod+Space") == L"Win+Ctrl+Alt+Space", "Mod reads as Win+Ctrl+Alt in shortcut texts");
        UINT parsedMods = 0, parsedKey = 0;
        check(parseHotkey(L"Mod+1", parsedMods, parsedKey, modifierFor(file.c_str(), FALSE)) &&
                  parsedMods == (MOD_WIN | MOD_CONTROL | MOD_ALT | MOD_NOREPEAT) && parsedKey == '1',
              "Mod+1 parses to Win+Ctrl+Alt+1");
        WritePrivateProfileStringW(L"keys", L"modifier", L"win", file.c_str());
        check(keyboardHookAllowed(file.c_str(), FALSE), "modifier=win lets the keyboard hook take Win chords");
        check(modifierFromName(L"WinCtrlAlt") == (MOD_WIN | MOD_CONTROL | MOD_ALT) && modifierFromName(L"bogus") == (MOD_CONTROL | MOD_ALT),
              "modifier names are read case-insensitively; unknown ones mean Ctrl+Alt");
        WritePrivateProfileStringW(nullptr, nullptr, nullptr, file.c_str());
        DeleteFileW(file.c_str());
        // The hook table adds, replaces and removes entries and unhooks when it is empty.
        auto window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        check(window && winkeys::add(window, 7, MOD_WIN | MOD_NOREPEAT, VK_SPACE) && winkeys::table().size() == 1 &&
                  winkeys::table()[0].mods == MOD_WIN && winkeys::alive(),
              "Win shortcut is registered with the keyboard hook");
        check(winkeys::worker().thread && winkeys::worker().id != GetCurrentThreadId(),
              "the keyboard hook runs on its own thread, not on the UI thread");
        {
            // A stalled UI thread must not matter to the hook: it keeps running while this thread sleeps. (alive(), not handle():
            // the hook is taken off while a fullscreen window of the machine is in front, which depends on what the user is running.)
            DWORD before = winkeys::worker().id;
            Sleep(50);
            check(winkeys::worker().id == before && winkeys::alive(), "hook survives a stalled caller");
        }
        winkeys::add(window, 7, MOD_WIN, 'T');
        check(winkeys::table().size() == 1 && winkeys::table()[0].vk == 'T', "re-adding the same id replaces the entry");
        winkeys::add(window, 8, MOD_WIN | MOD_SHIFT, 'S');
        winkeys::remove(window, 7);
        check(winkeys::table().size() == 1 && winkeys::alive(), "removing one entry keeps the hook for the others");
        unbindAll(window);
        check(winkeys::table().empty() && winkeys::handle() == nullptr && !winkeys::worker().thread,
              "removing the last entry unhooks the keyboard and ends the hook thread");
        if (window) DestroyWindow(window);
        check(taskbar::hidden(ABS_AUTOHIDE | ABS_ALWAYSONTOP) && !taskbar::hidden(ABS_ALWAYSONTOP) && !taskbar::hidden(-1),
              "taskbar auto-hide flag is read from the Explorer state");
        {   // The per-user original survives runs with other configs; the fake store keeps the real one untouched.
            wchar_t temp[MAX_PATH]{};
            GetTempPathW(MAX_PATH, temp);
            auto store = std::wstring(temp) + L"notnow-unit-taskbar-" + std::to_wstring(GetCurrentProcessId()) + L".ini";
            DeleteFileW(store.c_str());
            SetEnvironmentVariableW(L"NOTNOW_FAKE_TASKBAR", store.c_str());
            check(taskbar::trueOriginal(ABS_AUTOHIDE) == ABS_AUTOHIDE, "auto-hide with no saved original is the user's own");
            taskbar::rememberOriginal(ABS_ALWAYSONTOP);
            taskbar::rememberOriginal(ABS_AUTOHIDE);
            check(taskbar::savedOriginal() == ABS_ALWAYSONTOP, "the first saved original wins");
            check(taskbar::trueOriginal(ABS_AUTOHIDE) == ABS_ALWAYSONTOP, "auto-hide left by a cut-off run gives way to the saved original");
            check(taskbar::trueOriginal(ABS_ALWAYSONTOP) == ABS_ALWAYSONTOP, "a visible taskbar is taken as it is");
            taskbar::forgetOriginal();
            check(taskbar::savedOriginal() == -1, "giving the taskbar back forgets the original");
            SetEnvironmentVariableW(L"NOTNOW_FAKE_TASKBAR", nullptr);
            DeleteFileW(store.c_str());
        }
    }
    // Volume mixer model.
    check(mixer::groupKey(L"C:\\Apps\\Spotify.EXE", false) == L"c:\\apps\\spotify.exe", "mixer groups sessions by lower-case image path");
    check(mixer::groupKey(L"", true) == L"system" && mixer::groupKey(L"C:\\x.exe", true) == L"system", "system sounds share one key");
    check(mixer::nameFromPath(L"C:\\Apps\\spotify.exe") == L"Spotify" && mixer::nameFromPath(L"chrome.exe") == L"Chrome" &&
              mixer::nameFromPath(L"") == L"" && mixer::nameFromPath(L"C:\\a\\.hidden") == L".hidden",
          "mixer derives a name from the image path");
    check(mixer::chooseName(L"", L"", L"Wallpaper Engine", L"Z:\\wallpaper64.exe") == L"Wallpaper Engine" &&
              mixer::chooseName(L"@x.dll,-1", L"Chrome", L"Google", L"c.exe") == L"Chrome" &&
              mixer::chooseName(L"", L"", L"", L"Z:\\wallpaper64.exe") == L"Wallpaper64",
          "mixer names a program by session name, description, product, then file name");
    check(mixer::resourceReference(L"@%SystemRoot%\\System32\\AudioSrv.Dll,-202") && !mixer::resourceReference(L"Spotify") &&
              !mixer::resourceReference(L""),
          "mixer recognises resource-reference names");
    check(mixer::percent(0.f) == 0 && mixer::percent(1.f) == 100 && mixer::percent(.455f) == 46 && mixer::percent(-1.f) == 0 &&
              mixer::percent(7.f) == 100,
          "mixer percent is clamped and rounded");
    check(mixer::levelAt(50, 50, 250) == 0.f && mixer::levelAt(250, 50, 250) == 1.f && mixer::levelAt(150, 50, 250) == .5f &&
              mixer::levelAt(-30, 50, 250) == 0.f && mixer::levelAt(999, 50, 250) == 1.f && mixer::levelAt(10, 5, 5) == 0.f,
          "slider x maps to a clamped level");
    for (int level = 0; level <= 100; ++level)
        check(mixer::percent(mixer::levelAt(mixer::xAt(level / 100.f, 40, 340), 40, 340)) == level, "slider position round-trips");
    check(mixer::stepped(.5f, 1) == .55f && mixer::stepped(.5f, -2) == .4f && mixer::stepped(.98f, 3) == 1.f &&
              mixer::stepped(.02f, -3) == 0.f && mixer::stepped(.5f, 0) == .5f,
          "wheel steps by five percent and stays in range");
    {
        mixer::Merge group;
        group.add(.3f, .1f, true);
        group.add(.6f, .0f, true);
        check(group.level == .6f && group.peak == .1f && group.muted, "program with only muted sessions is muted");
        group.add(.2f, .5f, false);
        check(group.level == .6f && group.peak == .5f && !group.muted, "one audible session un-mutes the program row");
    }
    check(mixer::windowHeight(0) == mixer::windowHeight(1) && mixer::windowHeight(3) > mixer::windowHeight(2) &&
              mixer::windowHeight(50) == mixer::windowHeight(8),
          "mixer window height grows with programs and is capped");
    check(tr::get(tr::MixerEmpty, false)[0] && tr::get(tr::MixerTitle, true)[0],
          "mixer strings exist in both languages");
    {
        check(autostart::command(L"C:\\Games\\NotNow\\NotNow.exe", true, L"") == L"\"C:\\Games\\NotNow\\NotNow.exe\" --user-config",
              "autostart command line quotes the executable and keeps --user-config");
        check(autostart::command(L"C:\\A\\a.exe", false, L"D:\\my.ini") == L"\"C:\\A\\a.exe\" --config \"D:\\my.ini\"",
              "autostart command line carries an explicit config");
        // self-repair of the Run value on a throw-away key
        std::wstring key = L"Software\\NotNow.Tests\\UnitAutostart." + std::to_wstring(GetCurrentProcessId());
        check(!autostart::refresh(L"C:\\New\\NotNow.exe", key), "autostart refresh does nothing without a value");
        check(autostart::apply(true, L"\"C:\\Old\\NotNow.exe\" --user-config", key), "autostart fixture written");
        check(autostart::refresh(L"C:\\New\\NotNow.exe", key), "autostart refresh moves a stale path");
        check(!autostart::refresh(L"C:\\New\\NotNow.exe", key), "autostart refresh is idempotent");
        {
            HKEY h = nullptr;
            wchar_t v[512]{};
            DWORD size = sizeof(v) - 2;
            RegOpenKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, KEY_QUERY_VALUE, &h);
            RegQueryValueExW(h, autostart::valueName, nullptr, nullptr, (BYTE*)v, &size);
            RegCloseKey(h);
            check(std::wstring(v) == L"\"C:\\New\\NotNow.exe\" --user-config", "autostart refresh keeps the options");
        }
        check(autostart::apply(true, L"\"C:\\Tools\\other.exe\"", key) && !autostart::refresh(L"C:\\New\\NotNow.exe", key),
              "autostart refresh leaves a foreign value alone");
        autostart::apply(false, L"", key);
        RegDeleteKeyW(HKEY_CURRENT_USER, key.c_str());
    }
    {
        // backup of a good configuration and restore of a broken one
        wchar_t tmp[MAX_PATH];
        GetTempPathW(MAX_PATH, tmp);
        std::wstring dir = tmp;
        if (!dir.empty() && dir.back() == L'\\') dir.pop_back();
        std::wstring cfg = dir + L"\\backup-" + std::to_wstring(GetCurrentProcessId()) + L".ini";
        auto writeRaw = [&](const std::wstring& path, const void* data, size_t bytes) {
            auto f = _wfopen(path.c_str(), L"wb");
            if (f) { fwrite(data, 1, bytes, f); fclose(f); }
        };
        const wchar_t good[] = L"\xFEFF[windows]\r\ngap=10\r\n";
        writeRaw(cfg, good, sizeof(good) - sizeof(wchar_t));
        check(!configLooksBroken(cfg), "a Unicode INI with content is not broken");
        check(!restoreIfBroken(cfg), "nothing is restored without a backup");
        check(backupGood(cfg) && GetFileAttributesW((cfg + L".good").c_str()) != INVALID_FILE_ATTRIBUTES, "backup of a good INI written");
        writeRaw(cfg, "gap=1\r\n", 7); // ANSI, no BOM
        check(configLooksBroken(cfg) && !backupGood(cfg), "an INI without BOM is broken and is never backed up");
        writeRaw(cfg, "[windows]\r\ngap=12\r\n", 19); // UTF-8 from Notepad: an edit, not damage
        check(!configLooksBroken(cfg) && !restoreIfBroken(cfg), "a UTF-8 INI with a section is not broken and is not replaced (R38)");
        writeRaw(cfg, "gap=1\r\n", 7);
        check(restoreIfBroken(cfg) && !configLooksBroken(cfg), "a broken INI is replaced from the backup");
        WIN32_FIND_DATAW found;
        HANDLE search = FindFirstFileW((cfg + L".broken-*").c_str(), &found);
        check(search != INVALID_HANDLE_VALUE, "the broken INI is kept aside");
        if (search != INVALID_HANDLE_VALUE) {
            FindClose(search);
            DeleteFileW((dir + L"\\" + found.cFileName).c_str());
        }
        writeRaw(cfg, "", 0); // empty
        check(configLooksBroken(cfg) && restoreIfBroken(cfg), "an empty INI is restored too");
        DeleteFileW(cfg.c_str());
        DeleteFileW((cfg + L".good").c_str());
        search = FindFirstFileW((cfg + L".broken-*").c_str(), &found);
        if (search != INVALID_HANDLE_VALUE) {
            FindClose(search);
            DeleteFileW((dir + L"\\" + found.cFileName).c_str());
        }
    }
    {
        for (const wchar_t* sample : {L"plain", L"with space", L"quote\"inside", L"trailing\\", L"C:\\dir with space\\", L"two\\\\\"q", L"", L"\\\"\\"}) {
            int count = 0;
            auto line = std::wstring(L"program ") + quoteArgument(sample);
            auto parsed = CommandLineToArgvW(line.c_str(), &count);
            check(parsed && count == 2 && std::wstring(parsed[1]) == sample, "quoteArgument survives CommandLineToArgvW");
            if (parsed) LocalFree(parsed);
        }
        wchar_t folder[MAX_PATH]{};
        GetTempPathW(MAX_PATH, folder);
        auto path = std::wstring(folder) + L"notnow-unit-" + std::to_wstring(GetCurrentProcessId()) + L".ini";
        auto cleanup = [&] { for (auto suffix : {L"", L".ansi.bak", L".unicode.tmp", L".log", L".log.1"}) DeleteFileW((path + suffix).c_str()); };
        cleanup();
        auto file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        DWORD written = 0;
        const char ansi[] = "[general]\n; comment\nname=old\n";
        WriteFile(file, ansi, sizeof(ansi) - 1, &written, nullptr);
        CloseHandle(file);
        check(iniunicode::ensure(path), "ANSI configuration converts to UTF-16");
        file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        unsigned char head[2]{};
        ReadFile(file, head, 2, &written, nullptr);
        CloseHandle(file);
        check(head[0] == 0xFF && head[1] == 0xFE, "converted configuration starts with the UTF-16LE BOM");
        check(GetFileAttributesW((path + L".ansi.bak").c_str()) == INVALID_FILE_ATTRIBUTES, "pure ASCII needs no backup copy");
        check(ini(path.c_str(), L"general", L"name") == L"old", "values survive the conversion");
        const std::wstring unicode = L"\x4e2d\x6587 \x0424\x0430\x0439\x043b";
        check(writeConfigValue(path.c_str(), L"trayNames", L"app#1", unicode.c_str()), "atomic single-key write succeeds");
        check(ini(path.c_str(), L"trayNames", L"app#1") == unicode, "CJK and Cyrillic values round-trip without '?'");
        check(writeConfigValue(path.c_str(), L"trayNames", L"quoted", L"\"x\"") && ini(path.c_str(), L"trayNames", L"quoted") == L"x",
              "profile API still strips one pair of quotes (documented behaviour)");
        check(writeConfigValue(path.c_str(), L"trayNames", L"app#1", nullptr) && ini(path.c_str(), L"trayNames", L"app#1", L"gone") == L"gone",
              "a null value deletes the key");
        check(iniunicode::ensure(path), "converting a Unicode file is a no-op");
        for (int bom = 0; bom < 2; ++bom) {
            auto utf8 = path + (bom ? L".bom.ini" : L".utf8.ini");
            file = CreateFileW(utf8.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            const char text[] = "\xEF\xBB\xBF[trayNames]\nt#1=\xD0\xA2\xD0\xB5\xD0\xBB\xD0\xB5\xD0\xB3\xD1\x80\xD0\xB0\xD0\xBC \xE4\xB8\xAD\n";
            WriteFile(file, text + (bom ? 0 : 3), (DWORD)(sizeof(text) - 1 - (bom ? 0 : 3)), &written, nullptr);
            CloseHandle(file);
            check(iniunicode::ensure(utf8) && ini(utf8.c_str(), L"trayNames", L"t#1") == L"\x0422\x0435\x043B\x0435\x0433\x0440\x0430\x043C \x4E2D",
                  bom ? "UTF-8 with BOM converts without loss" : "UTF-8 without BOM (default of current editors) converts without loss");
            for (auto suffix : {L"", L".ansi.bak", L".unicode.tmp"}) DeleteFileW((utf8 + suffix).c_str());
        }
        {
            // Legacy code page text that is not valid UTF-8 still converts through the code page (byte 0xC0 alone).
            auto legacy = path + L".acp.ini";
            file = CreateFileW(legacy.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            const char text[] = "[general]\nname=a\xC0z\n";
            WriteFile(file, text, sizeof(text) - 1, &written, nullptr);
            CloseHandle(file);
            wchar_t expected[4]{};
            MultiByteToWideChar(CP_ACP, 0, "a\xC0z", 3, expected, 3);
            check(iniunicode::ensure(legacy) && ini(legacy.c_str(), L"general", L"name") == expected, "invalid UTF-8 falls back to the ANSI code page");
            for (auto suffix : {L"", L".ansi.bak", L".unicode.tmp"}) DeleteFileW((legacy + suffix).c_str());
        }
        check(iniunicode::ensure(path + L".missing"), "a missing file is not an error");
        auto big = path + L".log";
        file = CreateFileW(big.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        std::vector<char> filler((1 << 20) + 16, 'x');
        WriteFile(file, filler.data(), (DWORD)filler.size(), &written, nullptr);
        CloseHandle(file);
        if (auto log = openLog(big)) fclose(log);
        check(GetFileAttributesW((big + L".1").c_str()) != INVALID_FILE_ATTRIBUTES, "log rolls over after 1 MiB");
        cleanup();
        check(safeOptionalHotkey(MOD_CONTROL | MOD_ALT | MOD_SHIFT, VK_ESCAPE) && !safeOptionalHotkey(0, 'A'),
              "emergency chord needs Ctrl, Alt or Win");
    }
    { // the folder table of the file index: found by path, and checked against the index, never a wrong folder
        fileindex::Index index;
        fileindex::DirTable dirs;
        auto c = index.add(fileindex::None, L"C:\\", true, true);
        auto users = index.add(c, L"Users", true), docs = index.add(users, L"Документы", true);
        dirs.set(L"c:", c);
        dirs.set(L"c:\\", c);
        dirs.set(L"c:\\users", users);
        dirs.set(fileindex::foldText(L"C:\\Users\\Документы"), docs);
        uint32_t id = 0;
        check(dirs.find(index, L"c:\\users", id) && id == users, "the folder table finds a folder by its folded path");
        check(dirs.find(index, fileindex::foldText(L"C:\\USERS\\ДОКУМЕНТЫ"), id) && id == docs, "any case, Cyrillic too");
        check(dirs.find(index, L"c:\\", id) && id == c, "the root is found");
        check(dirs.find(index, L"c:\\users\\", id) && id == users, "a trailing backslash does not matter");
        check(!dirs.find(index, L"c:\\nothing", id), "an unknown folder is not found");
        index.rename(users, c, L"People");
        check(!dirs.find(index, L"c:\\users", id), "a renamed folder is not found under its old path (the table would have said the wrong folder)");
        index.remove(docs);
        check(!dirs.find(index, fileindex::foldText(L"C:\\Users\\Документы"), id), "a removed folder is not found");
        dirs.set(L"c:\\other", users);
        check(!dirs.find(index, L"c:\\other", id), "an entry reached by a path that is not its own is refused");
        fileindex::DirTable other;
        other.set(L"c:", c);
        dirs.swap(other);
        check(dirs.size() == 1 && other.size() > 1, "tables swap (a full rescan builds a new one beside the old)");
    }
    {
        fileindex::Index index;
        auto c = index.add(fileindex::None, L"C:\\", true, true);
        auto users = index.add(c, L"Users", true);
        auto docs = index.add(users, L"Документы", true);
        auto report = index.add(docs, L"Отчёт 2026.docx", false);
        auto notes = index.add(users, L"notes.txt", false);
        auto notebook = index.add(users, L"My Notebook.md", false);
        auto note = index.add(users, L"note", true);
        check(index.path(report) == L"C:\\Users\\Документы\\Отчёт 2026.docx", "path is rebuilt from the parent chain");
        auto hits = index.search(L"NOTE", 10);
        check(hits.size() == 3 && (hits[0].id == note || hits[0].id == notes), "substring search is case-insensitive");
        check(hits[0].id == note, "exact name beats prefix and substring");
        check(hits[2].id == notebook, "a mid-word substring ranks last");
        check(index.search(L"отчет", 10).size() == 1, "ё matches е");
        check(index.search(L"my zzz", 10).empty() && index.search(L"my note", 10).size() == 1, "all words must match");
        check(index.search(L"документы\\отчёт", 10).size() == 1, "a word with a backslash is tested against the path");
        {
            bool rootFound = false;
            for (auto& hit : index.search(L"c:\\", 100)) rootFound |= hit.id == c;
            check(!rootFound, "roots are not results");
        }
        check(index.search(L"note", 1).size() == 1, "limit is honoured");
        index.remove(notes);
        check(index.search(L"notes", 10).empty() && index.path(notes).empty(), "removed entries disappear");
        index.rename(report, users, L"final.docx");
        check(index.path(report) == L"C:\\Users\\final.docx" && index.search(L"final", 5).size() == 1, "rename moves an entry");
        fileindex::Reply reply;
        check(fileindex::decodeReply(fileindex::encodeReply(2, 7, {{true, L"C:\\a"}, {false, L"C:\\b c.txt"}}), reply) &&
                  reply.state == 2 && reply.count == 7 && reply.hits.size() == 2 && reply.hits[0].directory && reply.hits[1].path == L"C:\\b c.txt" && reply.hits[1].detail.empty(),
              "reply round trip");
        check(fileindex::decodeReply(fileindex::encodeReply(2, 1, {{false, L"C:\\n.txt", L"a\tline\nwith breaks"}}), reply) &&
                  reply.hits.size() == 1 && reply.hits[0].path == L"C:\\n.txt" && reply.hits[0].detail == L"a line with breaks",
              "a content hit carries its line, tabs and breaks flattened");
        std::wstring q;
        int limit = 0;
        check(fileindex::decodeRequest(fileindex::encodeRequest(L"a\tb", 30), q, limit) && q == L"a b" && limit == 30, "request round trip");
        bool content = false;
        check(fileindex::decodeRequest(fileindex::encodeRequest(L"needle", 20, true), q, limit, &content) && content && q == L"needle" && limit == 20,
              "content request round trip");
        check(!fileindex::decodeRequest(L"X", q, limit), "garbage request is refused");
        {
            auto profile = L"c:\\users\\me\\";
            check(fileindex::pathBoost(L"C:\\Users\\Me\\Documents\\a.txt", profile, -1) > fileindex::pathBoost(L"D:\\Games\\a.txt", profile, -1),
                  "own folders rank before other drives");
            check(fileindex::pathBoost(L"C:\\Users\\Me\\AppData\\Local\\a.txt", profile, -1) < fileindex::pathBoost(L"D:\\Games\\a.txt", profile, -1),
                  "AppData ranks below ordinary folders");
            check(fileindex::pathBoost(L"C:\\Program Files\\X\\a.txt", profile, -1) < fileindex::pathBoost(L"D:\\a.txt", profile, -1),
                  "Program Files ranks low");
            check(fileindex::pathBoost(L"D:\\a.txt", profile, 0.5) > fileindex::pathBoost(L"D:\\a.txt", profile, 400) &&
                      fileindex::pathBoost(L"D:\\a\\b\\c\\d\\e\\f\\g\\a.txt", profile, -1) < fileindex::pathBoost(L"D:\\a.txt", profile, -1),
                  "recent files and shallow paths rank higher");
        }
        {
            using fileindex::MftRecord;
            // Parents may follow their children; node_modules, $Extend and orphans stay out.
            std::vector<MftRecord> records = {
                {0x0001000000000010ull, 0x0005000000000005ull, L"Users", true},
                {0x000100000000000Bull, 0x0001000000000010ull, L"node_modules", true},
                {0x000100000000000Cull, 0x000100000000000Bull, L"x.js", false},
                {0x000100000000000Dull, 0x0001000000000010ull, L"a.txt", false},
                {0x000100000000000Eull, 0x0005000000000005ull, L"$Extend", true},
                {0x000100000000000Full, 0x0000000000000063ull, L"orphan.txt", false},
                {0x0001000000000020ull, 0x0001000000000021ull, L"b.txt", false},
                {0x0001000000000021ull, 0x0001000000000010ull, L"Docs", true},
                {0x0001000000000022ull, 0x0005000000000005ull, L"top.log", false}};
            fileindex::Index volume;
            auto added = fileindex::addMftVolume(volume, L"C:\\", 0x0005000000000005ull, records,
                                                 [](const std::wstring& name) { return name == L"node_modules"; });
            check(added == 5, "MFT volume keeps Users, a.txt, Docs, b.txt and top.log");
            check(volume.search(L"x.js", 5).empty() && volume.search(L"orphan", 5).empty() && volume.search(L"extend", 5).empty(),
                  "excluded folders, their children and orphans are dropped");
            auto b = volume.search(L"b.txt", 5);
            check(b.size() == 1 && volume.path(b[0].id) == L"C:\\Users\\Docs\\b.txt", "a child listed before its parent still gets the right path");
            auto top = volume.search(L"top.log", 5);
            check(top.size() == 1 && volume.path(top[0].id) == L"C:\\top.log", "root entries hang directly under the volume");
        }
    }
    {
        double v = 0;
        auto calc = [&](const wchar_t* text) { return lq::Calculator::evaluate(text, v); };
        check(calc(L"2+2*3") && v == 8, "calculator precedence");
        check(calc(L"(1+2)^2") && v == 9 && calc(L"2^3^2") && v == 512, "calculator powers, right associative");
        check(calc(L"sqrt(16)+abs(-1)") && v == 5, "calculator functions");
        check(calc(L"= 5*5") && v == 25 && calc(L"-3+5") && v == 2 && calc(L"1,5*2") && v == 3, "calculator equals sign, unary minus, decimal comma");
        check(calc(L"pi*2") && std::fabs(v - 6.283185307) < 1e-6, "calculator constants");
        check(!calc(L"2024") && !calc(L"7zip") && !calc(L"1/0") && !calc(L"(1+2") && !calc(L"dota 2") && !calc(L"") && !calc(L"2+"),
              "plain numbers, names, division by zero and broken input are not calculations");
        check(lq::formatNumber(2.5) == L"2.5" && lq::formatNumber(8) == L"8" && lq::formatNumber(1.0 / 3) == L"0.3333333333", "number formatting");
        // launcher QA fixes (R13, R20, R87, R17)
        check(calc(L"-2^2") && v == -4 && calc(L"2^-1") && v == 0.5 && calc(L"(-2)^2") && v == 4 && calc(L"2*-3") && v == -6, "calculator: minus binds weaker than ^");
        check(!calc(L"e") && !calc(L"pi") && !calc(L"π") && calc(L"e*2") && calc(L"sqrt(2)"), "calculator: a bare constant is a program name, not a calculation");
        check(!calc(L"12-05-2026") && !calc(L"2026-05-12") && !calc(L"555-1234") && !calc(L"8-800-555-35-35") && calc(L"10-5") && v == 5 && calc(L"100 - 25") && v == 75,
              "calculator: dates and phone numbers are not sums");
        {
            bool zero = false;
            check(!lq::Calculator::evaluate(L"5/0", v, &zero) && zero && !lq::Calculator::evaluate(L"5+", v, &zero) && !zero && lq::Calculator::evaluate(L"6/3", v, &zero) && !zero,
                  "calculator: division by zero is reported, other failures are not");
        }
        check(lq::formatNumber(2.5, L',') == L"2,5" && lq::formatNumber(-0.25, L',') == L"-0,25" && lq::formatNumber(1000, L',') == L"1000", "number formatting with the user's decimal sign");
        {
            std::wstring big;
            check(lq::convert(L"5 КМ в М", big) && big == L"5000 м", "units: capital Cyrillic letters");
        }
        check(fileindex::foldText(L"Łódź") == fileindex::foldText(L"łódź") && fileindex::foldText(L"Їжа") == fileindex::foldText(L"їжа") &&
                  fileindex::foldText(L"Šablona") == L"šablona" && fileindex::foldText(L"İstanbul") == L"istanbul" && fileindex::foldText(L"Ґанок") == L"ґанок" &&
                  fileindex::foldText(L"Ёлка") == fileindex::foldText(L"елка") && fileindex::foldText(L"ŁÓDŹ") == L"łódź" && fileindex::foldText(L"Ĺ") == L"ĺ",
              "file index folds capitals of Ukrainian, Polish, Czech and Turkish names");
        check(lq::contentText(L"c договор") == L"договор" && lq::contentText(L"C x") == L"x" && lq::contentText(L"c ").empty() && lq::contentText(L"c   ").empty() &&
                  lq::contentText(L"cx").empty() && lq::contentText(L"c").empty(),
              "launcher: the c prefix needs text after it");
        check(lq::webText(L"? кошки") == L"кошки" && lq::webText(L"?кошки") == L"кошки" && lq::webText(L"? ").empty() && lq::webText(L"?").empty() && lq::webText(L"a?b").empty(),
              "launcher: web search with or without a space after the question mark");
        check(lq::answersText(L"c:/docs/report2.txt", L"report2") && !lq::answersText(L"c:/docs/report.txt", L"report2") && lq::answersText(L"c:/docs/a b.txt", L"docs b") && !lq::answersText(L"x", L" "),
              "launcher: a row of an older answer is kept only while it fits the new text");
        check(lq::usageBonus(0, false) == 0 && lq::usageBonus(0, true) == 30 && lq::usageBonus(3, true) == 66 && lq::usageBonus(500, true) == 150, "launcher: usage bonus grows with launches and stays bounded");
        std::wstring out;
        check(lq::convert(L"5 km to mi", out) && out.rfind(L"3.10685", 0) == 0 && out.find(L" mi") != std::wstring::npos, "km to miles");
        check(lq::convert(L"100 f в c", out) && out.rfind(L"37.77", 0) == 0, "Fahrenheit to Celsius, Russian link word");
        check(lq::convert(L"2gb=mb", out) && out == L"2048 mb" && lq::convert(L"1 h -> min", out) && out == L"60 min", "glued units and arrow");
        check(!lq::convert(L"5 kg to m", out) && !lq::convert(L"5 km", out) && !lq::convert(L"abc to d", out), "mixed or incomplete conversions are refused");
        check(lq::urlEncode(L"a \x0431&c") == L"a+%D0%B1%26c", "URL encoding is UTF-8 percent encoding");
        check(lq::webUrl(L"https://x/?q=%s&l=1", L"a b") == L"https://x/?q=a+b&l=1" && lq::webUrl(L"https://x", L"a").empty(), "web search URL");
        check(websearch::resolveId(L"", L"") == L"google" && websearch::resolveId(L"", websearch::DefaultPattern) == L"google" && websearch::resolveId(L"", L"https://x/?q=%s") == L"custom" &&
                  websearch::resolveId(L"bing", L"https://x/?q=%s") == L"bing" && websearch::resolveId(L"nonsense", L"") == L"google" && websearch::resolveId(L"custom", L"") == L"custom",
              "web search engine: default, old custom address, choice");
        check(websearch::nameFor(L"duckduckgo") == L"DuckDuckGo" && websearch::nameFor(L"custom").empty() && websearch::patternFor(L"yandex", L"").find(L"%s") != std::wstring::npos &&
                  websearch::patternFor(L"custom", L"https://x/?q=%s") == L"https://x/?q=%s",
              "web search engine: name in the row, address of each engine");
    }
    {   // the smart line: percentages, dates in words, emoji, notes
        std::wstring out;
        check(lq::percent(L"15% от 2400", out) && out == L"360" && lq::percent(L"15% of 200", out) && out == L"30", "percent: N% of M, Russian and English");
        check(lq::percent(L"2400 + 15%", out) && out == L"2760" && lq::percent(L"200 - 10%", out) && out == L"180" && lq::percent(L"200 * 50%", out) && out == L"100", "percent: add, subtract and take a percentage");
        check(!lq::percent(L"50%", out) && !lq::percent(L"10 % 3", out) && !lq::percent(L"abc", out) && !lq::percent(L"% от 5", out), "percent: incomplete phrases are left to the calculator");
        lq::Civil now{2026, 10, 28, 19, 40}; // a Wednesday
        check(lq::weekday(now) == 3, "smart: 28 October 2026 is a Wednesday");
        check(lq::whenIs(L"через 3 дня", now, true, out) && out == L"суббота, 31 октября 2026", "date: in 3 days, Russian");
        check(lq::whenIs(L"in 5 days", now, false, out) && out == L"Monday, November 2, 2026", "date: in 5 days, English");
        check(lq::whenIs(L"1 month ago", now, false, out) && out == L"Monday, September 28, 2026", "date: a month ago");
        check(lq::whenIs(L"завтра", now, true, out) && out == L"четверг, 29 октября 2026" && lq::whenIs(L"вчера", now, true, out) && out == L"вторник, 27 октября 2026", "date: tomorrow and yesterday");
        check(lq::whenIs(L"через 90 минут", now, true, out) && out == L"21:10, среда, 28 октября 2026", "date: minutes carry the time of day");
        check(lq::whenIs(L"через 2 года", now, true, out) && out.find(L"2028") != std::wstring::npos, "date: years");
        auto january = lq::shifted({2026, 1, 31, 0, 0}, 1, 'm');
        check(january.month == 2 && january.day == 28 && lq::shifted({2026, 12, 15, 0, 0}, 2, 'm').year == 2027 && lq::shifted({2026, 1, 15, 0, 0}, -2, 'm').year == 2025, "date: months keep the day or the end of a shorter month, across years");
        check(!lq::whenIs(L"через много дней", now, true, out) && !lq::whenIs(L"in 3 apples", now, false, out) && !lq::whenIs(L"hello", now, false, out), "date: other text is not a date");
        check(lq::daysFromCivil(1970, 1, 1) == 0 && lq::civilFromDays(lq::daysFromCivil(2024, 2, 29)).day == 29, "date: day numbers round-trip");
        std::wstring query;
        check(lq::emojiQuery(L"emoji heart", query) && query == L"heart" && lq::emojiQuery(L"эмодзи сердце", query) && query == L"сердце" && lq::emojiQuery(L":rocket", query) && !lq::emojiQuery(L"emoji ", query) && !lq::emojiQuery(L"hello", query), "emoji: the prefixes that start a search");
        auto rocket = lq::emojiFind(L"rocket");
        check(rocket.size() == 1 && std::wstring(rocket[0]->glyph) == L"\U0001F680" && !lq::emojiFind(L"сердце").empty() && lq::emojiFind(L"zzzz").empty() && lq::emojiFind(L"heart", 2).size() == 2, "emoji: words match key prefixes in both languages");
        check(lq::noteText(L"note buy milk", out) && out == L"buy milk" && lq::noteText(L"Заметка  позвонить маме ", out) && out == L"позвонить маме" && !lq::noteText(L"note ", out) && !lq::noteText(L"notebook", out), "notes: the prefix and the text");
        check(lq::notesOpen(L"notes") && lq::notesOpen(L" Заметки ") && !lq::notesOpen(L"notes 1"), "notes: the bare word opens the file");
        check(lq::noteLine(now, L"x") == L"[2026-10-28 19:40] x\r\n", "notes: a line is stamped with the minute");
    }
    {
        using namespace quick;
        check(cal::weekday(2026, 10, 19) == 0 && cal::weekday(2026, 10, 18) == 6 && cal::weekday(2000, 1, 1) == 5, "weekday: Monday is 0");
        check(cal::daysIn(2024, 2) == 29 && cal::daysIn(2026, 2) == 28 && cal::daysIn(1900, 2) == 28 && cal::daysIn(2000, 2) == 29 && cal::daysIn(2026, 12) == 31,
              "days in a month, leap years");
        auto grid = cal::grid(2026, 10, 0);
        check(grid.size() == 42 && !grid[0].inMonth && grid[0].month == 9 && grid[0].day == 28 && grid[3].inMonth && grid[3].day == 1 &&
                  grid[33].day == 31 && grid[33].inMonth && !grid[34].inMonth && grid[34].month == 11 && grid[34].day == 1,
              "calendar grid starts on Monday and fills the neighbouring months");
        auto sunday = cal::grid(2026, 10, 6);
        check(sunday[4].day == 1 && sunday[4].inMonth && sunday[0].month == 9, "calendar grid with Sunday first");
        int year = 2026, month = 1;
        cal::shift(year, month, -1);
        check(year == 2025 && month == 12, "previous month crosses the year");
        cal::shift(year, month, 13);
        check(year == 2027 && month == 1, "next months cross the year");
        auto line = formatLine(132000000000000000ull, L"discord.exe", L"New\tmessage", L"two\nlines " + std::wstring(L"\x043F\x0440\x0438\x0432\x0435\x0442"));
        Entry entry;
        check(parseLine(line, entry) && entry.time == 132000000000000000ull && entry.app == L"discord.exe" && entry.title == L"New message" &&
                  entry.text == L"two lines \x043F\x0440\x0438\x0432\x0435\x0442" && entry.raw == line,
              "notification line round trip flattens tabs and breaks");
        check(!parseLine("not a line", entry) && !parseLine("12\tonly\ttwo", entry) && !parseLine("x1\ta\tb\tc", entry), "damaged notification lines are refused");
        std::string file = formatLine(100, L"a.exe", L"old", L"1") + "\n" + formatLine(300, L"b.exe", L"newest", L"3") + "\r\ngarbage\n" + formatLine(200, L"c.exe", L"middle", L"2") + "\n";
        auto all = parseAll(file, 10);
        check(all.size() == 3 && all[0].title == L"newest" && all[1].title == L"middle" && all[2].title == L"old", "history is listed newest first, garbage skipped");
        check(parseAll(file, 2).size() == 2 && parseAll("", 5).empty(), "history limit and empty file");
        // R62: the program that sent the notification rides in a fifth field; older lines have none
        auto sent = formatLine(400, L"chat.exe", L"Hi", L"text", noticeapp::forExe(L"C:\\Apps\\chat.exe"));
        Entry known, oldLine, nameless;
        check(parseLine(sent, known) && known.launch == L"exe:C:\\Apps\\chat.exe" && known.text == L"text" && known.raw == sent,
              "a notification line keeps the program that sent it");
        check(parseLine(formatLine(100, L"a.exe", L"old", L"1"), oldLine) && oldLine.launch.empty() && oldLine.text == L"1" && oldLine.title == L"old",
              "an old notification line without the program is read as before");
        auto plain = formatLine(100, L"a.exe", L"old", L"1");
        check(plain == formatLine(100, L"a.exe", L"old", L"1", L"") && std::count(plain.begin(), plain.end(), '\t') == 3,
              "no program: the line stays in the old format");
        check(parseLine("100\ta.exe\tT\tbody\t", nameless) && nameless.launch.empty() && nameless.text == L"body", "an empty fifth field is no program");
        auto mixed = parseAll(file + sent + "\n", 10);
        check(mixed.size() == 4 && mixed[0].launch == L"exe:C:\\Apps\\chat.exe" && mixed[1].launch.empty(), "old and new lines live in one history");
        check(noticeapp::forExe(L"C:\\Windows\\explorer.exe").empty() && noticeapp::forExe(L"C:\\Apps\\tool.dll").empty() && noticeapp::forExe(L"").empty(),
              "the shell and non-programs are not offered as the sender");
        check(noticeapp::forAumid(L"").empty() && noticeapp::forAumid(L"Pub.App_x!App") == L"aumid:Pub.App_x!App", "a toast keeps its application id");
        check(noticeapp::findWindow(L"") == nullptr && noticeapp::findWindow(L"exe:C:\\No\\Such\\Program.exe") == nullptr, "no program: no window");
        check(prettyApp(L"discord.exe") == L"Discord" && prettyApp(L"Steam") == L"Steam", "application names are prettified");
        check(ageText(10000000ull * 100, 10000000ull * 70, true) == L"\x0441\x0435\x0439\x0447\x0430\x0441" && ageText(10000000ull * 3700, 10000000ull * 100, false) == L"1 h" &&
                  ageText(10000000ull * 86400 * 3, 0, false).empty() && ageText(10000000ull * (86400 * 3 + 10), 10000000ull * 10, false) == L"3 d",
              "relative ages");
        float r, g, b;
        nightMultipliers(6500, r, g, b);
        check(r > .99f && g > .95f && b > .95f, "6500 K leaves the screen neutral");
        nightMultipliers(3400, r, g, b);
        check(r > .99f && b < g && g < r && b >= .5f, "3400 K cuts blue most");
        nightMultipliers(1000, r, g, b);
        check(r >= .5f && g >= .5f && b >= .5f, "the ramp never goes darker than half");
        const wchar_t* names[] = {L"wifi", L"bluetooth", L"night"};
        check(shown::mask(L"", false, names, 3) == 7u, "missing key shows all quick items");
        check(shown::mask(L"", true, names, 3) == 0u, "empty key hides all");
        check(shown::mask(L" Night , wifi,bogus", true, names, 3) == 5u, "names are trimmed, case-blind, unknown ignored");
        check(shown::join(5u, names, 3) == L"wifi,night", "join keeps the canonical order");
        check(shown::order(L"night,wifi,night,x", true, names, 3) == std::vector<int>({2, 0}), "order keeps the listed order, once each");
        check(shown::order(L"", false, names, 3) == std::vector<int>({0, 1, 2}) && shown::order(L"", true, names, 3).empty(), "order: missing key all, empty key none");
        check(shown::joinOrder({2, 0}, names, 3) == L"night,wifi", "joinOrder writes the order back");
        check(screens::number(L"\\\\.\\DISPLAY2") == 2 && screens::number(L"\\\\.\\DISPLAY12") == 12 && screens::number(L"") == 0 && screens::number(L"DISPLAY") == 0,
              "screens: the number comes from the GDI name");
        std::wstring path = L"\\\\?\\DISPLAY#BOE0867#4&2c1b&0&UID8388688#{e6f07b5f-ee97-4a90-b076-33f57bf4eaa7}";
        check(screens::instanceOfPath(path) == L"DISPLAY\\BOE0867\\4&2c1b&0&UID8388688", "screens: the device instance of a monitor path");
        check(screens::sameMonitor(L"DISPLAY\\BOE0867\\4&2c1b&0&UID8388688_0", path) && screens::sameMonitor(L"display\\boe0867\\4&2C1B&0&uid8388688_0", path) &&
                  !screens::sameMonitor(L"DISPLAY\\BOE0867\\4&2c1b&0&UID83886881_0", path) && !screens::sameMonitor(L"DISPLAY\\GBT2747\\5&9f&0&UID4355_0", path) &&
                  !screens::sameMonitor(L"DISPLAY\\BOE0867\\4&2c1b&0&UID8388688_0", L""),
              "screens: a WMI brightness instance matches only its own monitor");
        check(screens::percentOf(0, 50, 100) == 50 && screens::percentOf(10, 10, 110) == 0 && screens::percentOf(0, 200, 100) == 100 && screens::percentOf(5, 5, 5) == -1 &&
                  screens::rawOf(50, 0, 100) == 50 && screens::rawOf(120, 10, 110) == 110 && screens::rawOf(-5, 10, 110) == 10,
              "screens: DDC/CI raw values and percent");
        {
            int relative = 99;
            check(screens::scalePercent(-2, 0) == 150 && screens::scalePercent(-2, -2) == 100 && screens::scalePercent(0, 0) == 100 &&
                      screens::scalePercent(-2, 3) == 225 && screens::scalePercent(1, 0) == -1 && screens::scalePercent(-2, -3) == -1 &&
                      screens::recommendedScale(-1) == 125,
                  "scale: the current percent from the steps relative to the recommended one");
            check(screens::scaleChoices(-2, 2) == std::vector<int>({100, 125, 150, 175, 200}) && screens::scaleChoices(0, 0) == std::vector<int>({100}) &&
                      screens::scaleChoices(-2, 40).size() == (size_t)screens::ScaleStepCount,
                  "scale: the allowed list runs from 100 % to the monitor's maximum");
            check(screens::scaleRelative(100, -2, relative) && relative == -2 && screens::scaleRelative(175, -2, relative) && relative == 1 &&
                      !screens::scaleRelative(110, -2, relative),
                  "scale: a chosen percent becomes the step to send");
            auto sizes = screens::uniqueSizes({{1920, 1080}, {2560, 1440}, {1920, 1080}, {640, 400}, {1280, 1024}, {2560, 1080}});
            check(sizes.size() == 4 && sizes[0] == screens::Size{2560, 1440} && sizes[1] == screens::Size{2560, 1080} && sizes[2] == screens::Size{1920, 1080} &&
                      sizes[3] == screens::Size{1280, 1024},
                  "resolution: the mode list folds to each size once, largest first, tiny modes left out");
            check(screens::rotatedSize({2560, 1440}, 0, 1) == screens::Size{1440, 2560} && screens::rotatedSize({2560, 1440}, 0, 2) == screens::Size{2560, 1440} &&
                      screens::rotatedSize({1440, 2560}, 3, 2) == screens::Size{2560, 1440},
                  "orientation: a quarter turn swaps the sides, a half turn does not");
            std::vector<screens::Mode> modes = {{{3840, 2160}, 60}, {{3840, 2160}, 144}, {{3840, 2160}, 120}, {{3840, 2160}, 144}, {{2560, 1440}, 165}, {{3840, 2160}, 1}};
            check(screens::ratesAt(modes, {3840, 2160}) == std::vector<int>({144, 120, 60}) && screens::ratesAt(modes, {2560, 1440}) == std::vector<int>({165}) &&
                      screens::ratesAt(modes, {1920, 1080}).empty(),
                  "refresh rate: the rates of the current size, highest first, the hardware default left out");
            check(screens::sdrPercentOf(1000) == 0 && screens::sdrPercentOf(6000) == 100 && screens::sdrPercentOf(3000) == 40 && screens::sdrPercentOf(500) == 0 &&
                      screens::sdrPercentOf(9000) == 100 && screens::sdrLevelOf(40) == 3000 && screens::sdrLevelOf(150) == 6000 && screens::sdrLevelOf(-3) == 1000 &&
                      screens::sdrPercentOf(screens::sdrLevelOf(73)) == 73,
                  "SDR content brightness: Windows' white level and the 0..100 slider");
            check(screens::nightKey(L"\\\\?\\DISPLAY#GBT2747#5&9f06493&0&UID4355#{e6f07b5f-ee97-4a90-b076-33f57bf4eaa7}") == L"DISPLAY_GBT2747_5&9f06493&0&UID4355" &&
                      screens::nightKey(L"").empty(),
                  "night per monitor: the INI key is the monitor's device instance");
            screens::NightSetting fallback{true, 3700};
            auto parsed = screens::parseNight(L"1,3400", fallback);
            auto off = screens::parseNight(L"0,9000", fallback);
            auto broken = screens::parseNight(L"yes,3400", fallback);
            check(parsed.on && parsed.kelvin == 3400 && !off.on && off.kelvin == 6000 && broken.on && broken.kelvin == 3700 &&
                      screens::parseNight(L"", fallback).kelvin == 3700 && screens::formatNight({true, 2500}) == L"1,2500" &&
                      screens::parseNight(screens::formatNight({false, 4100}), fallback).kelvin == 4100,
                  "night per monitor: on/off and warmth read and write back");
            screens::Gains gains;
            check(screens::parseGains(L"47,48,47,12", gains) && gains.red == 47 && gains.green == 48 && gains.blue == 47 && gains.preset == 12 &&
                      screens::parseGains(L"100,100,100,-1", gains) && gains.preset == -1 && !screens::parseGains(L"1,2,3", gains) &&
                      !screens::parseGains(L"1,2,3,4,5", gains) && !screens::parseGains(L"a,2,3,4", gains) && !screens::parseGains(L"-1,2,3,4", gains) &&
                      screens::formatGains({47, 48, 47, 12}) == L"47,48,47,12",
                  "night per monitor: the monitor's own gains are kept as text and read back");
            float r, g, b;
            nightMultipliers(3400, r, g, b);
            auto warm = screens::warmGains({100, 100, 100, 7}, 3400);
            auto dim = screens::warmGains({47, 48, 47, 12}, 3400);
            check(warm.red == (int)std::lround(100 * r) && warm.green == (int)std::lround(100 * g) && warm.blue == (int)std::lround(100 * b) && warm.blue < warm.green &&
                      warm.green < warm.red + 1 && warm.preset == 7 && dim.red == 47 && dim.blue < 47 && dim.preset == 12 &&
                      screens::warmGains({100, 100, 100, 7}, 6500).blue >= 97,
                  "night per monitor: warm gains scale the monitor's own gains, blue drops most");
        }
        check(kelvinOfWarmth(0.f) == 6000 && kelvinOfWarmth(1.f) == 2000 && kelvinOfWarmth(.65f) == 3400 && kelvinOfWarmth(-1.f) == 6000 && kelvinOfWarmth(2.f) == 2000 &&
                  kelvinOfWarmth(warmthOfKelvin(3400)) == 3400 && warmthOfKelvin(9000) == 0.f,
              "night light: the warmth slider and the colour temperature");
        {
            auto about = [](float a, float b) { return std::fabs(a - b) < .002f; };
            auto same = [&](const Matrix& a, const Matrix& b) {
                for (int i = 0; i < 5; ++i)
                    for (int j = 0; j < 5; ++j)
                        if (!about(a.m[i][j], b.m[i][j])) return false;
                return true;
            };
            const float white[3] = {1, 1, 1}, black[3] = {0, 0, 0}, red[3] = {1, 0, 0}, grey[3] = {.25f, .5f, .75f};
            float out[3];
            check(same(colorMatrix(false, 3400, FilterNone), identityMatrix()) && same(colorMatrix(false, 2000, FilterNone), identityMatrix()),
                  "colour matrix: no light and no filter leave the screen alone");
            check(filterOf(L"gray") == FilterGray && filterOf(L"Grey") == FilterGray && filterOf(L"invert") == FilterInvert && filterOf(L"") == FilterNone &&
                      filterOf(L"sepia") == FilterNone && filterOf(filterName(FilterGray)) == FilterGray && filterOf(filterName(FilterInvert)) == FilterInvert &&
                      filterOf(filterName(FilterNone)) == FilterNone,
                  "colour filter: the INI names read and write back");
            transform(colorMatrix(false, 3400, FilterGray), red, out);
            bool grayRed = about(out[0], .2126f) && about(out[1], .2126f) && about(out[2], .2126f);
            transform(colorMatrix(false, 3400, FilterGray), white, out);
            check(grayRed && about(out[0], 1) && about(out[1], 1) && about(out[2], 1), "grey filter: every channel becomes the luminance, white stays white");
            transform(colorMatrix(false, 3400, FilterInvert), black, out);
            bool blackToWhite = about(out[0], 1) && about(out[1], 1) && about(out[2], 1);
            transform(colorMatrix(false, 3400, FilterInvert), grey, out);
            check(blackToWhite && about(out[0], .75f) && about(out[1], .5f) && about(out[2], .25f), "invert filter: black becomes white, each channel is 1 - itself");
            float r, g, b;
            nightMultipliers(3400, r, g, b);
            transform(colorMatrix(true, 3400, FilterNone), white, out);
            bool warmWhite = about(out[0], r) && about(out[1], g) && about(out[2], b);
            transform(colorMatrix(true, 3400, FilterGray), red, out);
            check(warmWhite && about(out[0], .2126f * r) && about(out[1], .2126f * g) && about(out[2], .2126f * b) && out[2] < out[0],
                  "grey and night light together: a warm grey (the filter first, the warmth over it)");
            transform(colorMatrix(true, 3400, FilterInvert), black, out);
            check(about(out[0], r) && about(out[1], g) && about(out[2], b), "invert and night light together: black turns into the warm white");
            check(same(multiply(identityMatrix(), filterMatrix(FilterGray)), filterMatrix(FilterGray)) &&
                      same(multiply(filterMatrix(FilterInvert), filterMatrix(FilterInvert)), identityMatrix()),
                  "colour matrix: the identity changes nothing, inverting twice gives the screen back");
        }
    }
    {   // the Safe (R57): records, encryption, browser CSV import, generator
        using namespace safe;
        std::vector<Record> list;
        Record a;
        a.id = 1;
        a.time = 5;
        a.title = L"Mail";
        a.user = L"me@example.com";
        a.password = L"p\u00e4ss, \"word\"\nline2 \xD83D\xDE00";
        a.url = L"https://mail.example.com/login";
        a.note = L"";
        list.push_back(a);
        Record b = a;
        b.id = 2;
        b.title = L"Bank";
        b.note = L"note \u0436";
        list.push_back(b);
        auto bytes = serialize(list);
        auto back = parse(bytes);
        check(back.size() == 2 && back[0].password == a.password && back[1].note == b.note && back[0].note.empty() && back[1].title == L"Bank", "safe records round trip, even with quotes, line breaks, emoji and empty fields");
        check(parse(bytes.substr(0, bytes.size() - 5)).size() == 1 && parse("junk").empty() && nextId(back) == 3, "a torn last safe record is dropped, ids grow");
        auto file = encrypt(bytes, L"correct horse", 2000);
        check(!file.empty() && file.compare(0, 8, magic()) == 0 && file.find("example.com") == std::string::npos && file.find("Bank") == std::string::npos, "a safe file does not hold the records in the clear");
        std::string plain;
        check(decrypt(file, L"correct horse", plain) == Open::Ok && plain == bytes, "the right master password opens the safe");
        check(decrypt(file, L"wrong horse", plain) == Open::Wrong && plain.empty(), "a wrong master password is refused and gives nothing");
        check(decrypt(file, L"", plain) == Open::Wrong, "an empty master password is a wrong one");
        auto cut = file.substr(0, file.size() - 3);
        auto flipped = file;
        flipped[flipped.size() / 2] ^= 0x40;
        check(decrypt(cut, L"correct horse", plain) == Open::Damaged && decrypt(flipped, L"correct horse", plain) == Open::Damaged && decrypt("nothing", L"x", plain) == Open::Damaged && decrypt("", L"x", plain) == Open::Damaged,
              "a cut, changed or foreign file is damaged, never opened");
        auto again = encrypt(bytes, L"correct horse", 2000);
        check(again != file, "two files of the same safe differ (new salt and nonce)");
        // CSV
        auto rows = parseCsv(L"\xFEFF" L"a,\"b,1\",\"say \"\"hi\"\"\"\r\nx,\"two\nlines\",\r\n\r\nlast,,z");
        check(rows.size() == 3 && rows[0].size() == 3 && rows[0][1] == L"b,1" && rows[0][2] == L"say \"hi\"" && rows[1][1] == L"two\nlines" && rows[1].size() == 3 && rows[1][2].empty() && rows[2][2] == L"z", "CSV: quotes, commas, line breaks, BOM, blank lines");
        auto chrome = importCsv(L"name,url,username,password,note\r\nGitHub,https://github.com/login,me,s3cret,work\r\n,https://www.example.org/a,you,pw2,\r\n,,,,\r\n");
        check(chrome.known && chrome.records.size() == 2 && chrome.skipped == 1 && chrome.records[0].title == L"GitHub" && chrome.records[0].note == L"work" && chrome.records[1].title == L"example.org", "Chrome CSV: columns by name, a title from the address, an empty row skipped");
        auto firefox = importCsv(L"\"url\",\"username\",\"password\",\"httpRealm\",\"guid\"\n\"https://site.test\",\"u\",\"p\",\"\",\"{x}\"\n");
        check(firefox.known && firefox.records.size() == 1 && firefox.records[0].url == L"https://site.test" && firefox.records[0].title == L"site.test", "Firefox CSV is read the same way");
        auto bitwarden = importCsv(L"folder,favorite,type,name,notes,fields,reprompt,login_uri,login_username,login_password,login_totp\n,,login,Shop,hi,,0,https://shop.test,bob,pw,\n");
        check(bitwarden.known && bitwarden.records.size() == 1 && bitwarden.records[0].user == L"bob" && bitwarden.records[0].password == L"pw" && bitwarden.records[0].title == L"Shop", "Bitwarden CSV is read the same way");
        check(!importCsv(L"just,some,table\n1,2,3\n").known && !importCsv(L"").known, "a CSV without a password column is not a password file");
        std::vector<Record> target;
        check(merge(target, chrome.records, 9) == 2 && merge(target, chrome.records, 10) == 0 && target.size() == 2 && target[0].id == 1 && target[1].id == 2, "importing the same file again adds nothing");
        check(hostOf(L"https://user@www.Example.com:8080/x?y#z") == L"Example.com" && hostOf(L"plain.org") == L"plain.org", "the site name of an address");
        // generator
        bool good = true;
        for (int i = 0; i < 50; ++i) {
            auto p = generate(20, true);
            bool lo = false, up = false, di = false, sy = false;
            for (auto c : p) {
                lo |= c >= L'a' && c <= L'z';
                up |= c >= L'A' && c <= L'Z';
                di |= c >= L'0' && c <= L'9';
                sy |= !iswalnum(c);
            }
            good = good && p.size() == 20 && lo && up && di && sy && generate(20, true) != p;
        }
        check(good, "generated passwords have the length and one of every kind, and differ");
        auto plainChars = generate(12, false);
        check(plainChars.size() == 12 && std::all_of(plainChars.begin(), plainChars.end(), [](wchar_t c) { return iswalnum(c) != 0; }) && generate(1, true).size() == 4, "no symbols on request; a short length is raised to one of every kind");
    }
    {   // clipboard history: dedupe, pin, limits, search, kinds, file format
        using namespace clip;
        std::vector<Entry> list;
        auto text = [](unsigned long long id, const wchar_t* t, unsigned long long time) {
            Entry e;
            e.id = id;
            e.text = t;
            e.time = time;
            return e;
        };
        push(list, text(1, L"alpha", 10));
        push(list, text(2, L"beta", 20));
        check(list.size() == 2 && list[0].text == L"beta", "a new copy goes to the front");
        togglePin(list, 1);
        push(list, text(3, L"alpha", 30));
        check(list.size() == 2 && list[0].text == L"alpha" && list[0].pinned && list[0].id == 1, "the same text moves up and keeps its pin and id");
        Entry img;
        img.id = 9;
        img.type = Type::Image;
        img.text = L"10x10";
        push(list, img);
        push(list, img);
        check(list.size() == 4, "images are never merged");
        std::vector<Entry> many;
        for (int i = 0; i < 10; ++i) push(many, text(10 + i, (std::wstring(L"t") + std::to_wstring(i)).c_str(), 100 + i));
        togglePin(many, 10); // the oldest, pinned
        auto dropped = prune(many, 3, 0, 1000);
        check(many.size() == 4 && dropped.size() == 6 && std::any_of(many.begin(), many.end(), [](const Entry& e) { return e.pinned; }), "limit drops the oldest unpinned, never a pinned one");
        std::vector<Entry> aged;
        push(aged, text(1, L"old", 1));
        push(aged, text(2, L"new", 10000000ull * 86400 * 40));
        check(prune(aged, 50, 30, 10000000ull * 86400 * 41).size() == 1 && aged.size() == 1 && aged[0].text == L"new", "entries older than the day limit go");
        std::vector<Entry> found;
        push(found, text(1, L"Hello World", 1));
        push(found, text(2, L"hello there", 2));
        push(found, text(3, L"other", 3));
        togglePin(found, 1);
        auto shownList = view(found, L"HELLO");
        check(shownList.size() == 2 && found[shownList[0]].id == 1, "search is case-blind and lists pinned first");
        check(view(found, L"hello wor").size() == 1 && view(found, L"").size() == 3 && view(found, L"zzz").empty(), "search needs every word");
        {   // sealing of the history on disk (R55)
            std::string history = serialize({text(1, L"secret password: hunter2", 5)});
            auto sealed = seal(history);
            check(isSealed(sealed) && sealed.find("hunter2") == std::string::npos, "a sealed history does not hold the text in the clear");
            check(unseal(sealed) == history && parse(unseal(sealed)).size() == 1, "a sealed history opens to the same bytes");
            check(unseal(history) == history && !isSealed(history), "an older plain history is read as it is");
            check(seal(history, false) == history && seal("") == "", "sealing off or empty leaves the bytes alone");
            auto damaged = sealed;
            damaged[damaged.size() / 2] ^= 0x55;
            check(unseal(damaged).empty() && unseal(std::string(sealMagic(), SealMagicSize) + "junk").empty(), "a damaged sealed file reads as empty, not as garbage");
            check(!isSealed(std::string(sealMagic(), SealMagicSize)), "the magic alone is not a sealed file");
            // a big picture seals and opens fast (AES-GCM; the first build sent it all through DPAPI, ~50 ms per MB) and the first build's files still open
            check(isCurrent(sealed) && !isCurrent(history), "a new file has the current magic, a plain one does not");
            std::string big(8u << 20, 'x');
            for (size_t i = 0; i < big.size(); i += 4099) big[i] = (char)(i * 7);
            ULONGLONG began = GetTickCount64();
            auto bigSealed = seal(big);
            bool bigOpens = unseal(bigSealed) == big;
            ULONGLONG took = GetTickCount64() - began;
            check(isCurrent(bigSealed) && bigOpens && took < 400, "an 8 MB picture seals and opens in well under half a second");
            auto tampered = sealed;
            tampered[tampered.size() - 1] ^= 1;
            check(unseal(tampered).empty(), "a changed byte of the cipher text is refused");
            DATA_BLOB oldIn{(DWORD)history.size(), (BYTE*)history.data()}, oldOut{};
            if (CryptProtectData(&oldIn, L"NotNow clipboard", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &oldOut)) {
                std::string first(sealMagicV1(), SealMagicSize);
                first.append((const char*)oldOut.pbData, oldOut.cbData);
                LocalFree(oldOut.pbData);
                check(isSealed(first) && !isCurrent(first) && unseal(first) == history, "a file of the first build (NNSEAL1) still opens");
            }
        }
        {   // tabs (R54): All / Text / Links / Images / Files / Pinned
            std::vector<Entry> mixed;
            push(mixed, text(1, L"just words", 1));
            push(mixed, text(2, L"https://example.com", 2));
            push(mixed, text(3, L"C:/dev/x.exe", 3));
            push(mixed, text(4, L"me@example.com", 4));
            Entry pic;
            pic.id = 5;
            pic.type = Type::Image;
            pic.text = L"4x4";
            push(mixed, pic);
            Entry files;
            files.id = 6;
            files.type = Type::Files;
            files.text = L"C:\\a.txt\nC:\\b.txt";
            files.count = 2;
            push(mixed, files);
            togglePin(mixed, 2);
            check(view(mixed, L"", Tab::All).size() == 6, "the All tab lists everything");
            check(view(mixed, L"", Tab::Text).size() == 3, "the Text tab holds plain text, paths and mail, not links");
            auto links = view(mixed, L"", Tab::Links);
            check(links.size() == 1 && mixed[links[0]].id == 2, "the Links tab holds links only");
            check(view(mixed, L"", Tab::Images).size() == 1 && view(mixed, L"", Tab::Files).size() == 1, "images and files have a tab each");
            auto pinnedOnly = view(mixed, L"", Tab::Pinned);
            check(pinnedOnly.size() == 1 && mixed[pinnedOnly[0]].id == 2, "the Pinned tab holds pinned entries, whatever their type");
            check(view(mixed, L"example", Tab::Text).size() == 1 && view(mixed, L"example", Tab::Links).size() == 1 && view(mixed, L"zzz", Tab::Links).empty(),
                  "search works inside a tab");
        }
        auto kind = [&](const wchar_t* t) { return kindOf(text(1, t, 1)); };
        check(kind(L"https://example.com/a") == Kind::Link && kind(L"me@example.com") == Kind::Mail && kind(L"C:/dev/x.exe") == Kind::Path &&
                  kind(L"just words") == Kind::Text && kind(L"if (a) {\n  b = c;\n}") == Kind::Code,
              "kinds of text");
        auto round = parse(serialize(list));
        check(round.size() == list.size() && round[0].text == list[0].text && round[0].pinned == list[0].pinned && round[1].type == Type::Image, "history file round trip");
        Entry multi = text(5, L"line one\nline two \xD83D\xDE00", 7);
        auto both = parse(serialize({multi, text(6, L"x", 8)}));
        check(both.size() == 2 && both[0].text == multi.text, "payload may hold line breaks and emoji");
        auto bytes = serialize({multi, text(6, L"second", 8)});
        check(parse(bytes.substr(0, bytes.size() - 4)).size() == 1 && parse("garbage").empty(), "a torn last record is dropped");
        check(preview(multi) == L"line one line two \xD83D\xDE00" && nextId(both) == 7, "preview is one line, ids grow");
        // R53: formatting (RTF/HTML) of a text is kept next to the history; the record only carries which kinds there are
        Entry rich = text(20, L"bold text", 30);
        rich.formats = FormatRtf | FormatHtml;
        Entry onlyHtml = text(21, L"table", 31);
        onlyHtml.formats = FormatHtml;
        auto richBytes = serialize({rich, onlyHtml, text(22, L"plain", 32)});
        check(richBytes.compare(0, 11, "AUI-CLIP 2\n") == 0, "the history file is written as version 2");
        auto richBack = parse(richBytes);
        check(richBack.size() == 3 && richBack[0].formats == (FormatRtf | FormatHtml) && richBack[1].formats == FormatHtml && richBack[2].formats == 0 &&
                  richBack[0].text == L"bold text",
              "formatting flags survive the history file");
        std::string oldFile = "AUI-CLIP 1\n7 t 0 100 1 3\nabc\n8 t 1 200 1 2\nxy\n";
        auto oldRead = parse(oldFile);
        check(oldRead.size() == 2 && oldRead[0].text == L"abc" && oldRead[0].formats == 0 && oldRead[1].pinned && oldRead[1].text == L"xy",
              "a version 1 history (before formatting) is read without errors");
        check(parse("AUI-CLIP 2\n7 t 0 100 1 3\nabc\n").empty(), "a version 2 record without its formatting field is damaged, not guessed");
        auto odd = parse("AUI-CLIP 2\n9 t 0 100 1 1 255\nz\n10 i 0 100 1 3 3\n5x5\n");
        check(odd.size() == 2 && odd[0].formats == (FormatRtf | FormatHtml) && odd[1].formats == 0, "unknown format bits are dropped and an image has no formatting");
        std::vector<Entry> again;
        push(again, rich);
        Entry copiedAgain = text(23, L"bold text", 40);
        copiedAgain.formats = FormatHtml;
        push(again, copiedAgain);
        check(again.size() == 1 && again[0].id == 20 && again[0].formats == FormatHtml && again[0].time == 40,
              "the same text copied again keeps its entry and takes the new formatting");
        check(view(again, L"bold").size() == 1 && preview(again[0]) == L"bold text", "search and the list use the plain text");
        auto cleared = both;
        togglePin(cleared, 6);
        check(clearUnpinned(cleared).size() == 1 && cleared.size() == 1 && cleared[0].id == 6, "clear keeps pinned entries");
    }
    {   // Windows toasts: payload parsing and which toasts stay with Windows
        using namespace toast;
        auto p = parse("<toast launch=\"app://open?id=1&amp;x=2\"><visual><binding template=\"ToastGeneric\"><text>Hello &amp; welcome</text><text>Line one</text><text hint-maxLines=\"2\">Line &lt;two&gt;</text></binding></visual><actions><action content=\"OK\"/></actions></toast>");
        check(p.valid && p.title == L"Hello & welcome" && p.text == L"Line one\nLine <two>" && p.launch == L"app://open?id=1&x=2", "toast: title, body lines, launch string and entities");
        auto q = parse("<toast scenario=\"incomingCall\"><visual><binding template=\"ToastGeneric\"><text>Call</text><text placement=\"attribution\">via Phone</text></binding></visual></toast>");
        check(q.valid && q.title == L"Call" && q.text == L"via Phone" && leaveToWindows(q), "toast: attribution goes last, calls stay with Windows");
        auto r = parse("<toast><visual><binding template=\"ToastGeneric\"><text>Downloading</text><progress value=\"{v}\" status=\"x\"/></binding></visual></toast>");
        check(r.valid && r.progress && leaveToWindows(r), "toast: progress toasts are not shown as cards");
        check(!parse("<badge value=\"7\"/>").valid && !parse("").valid && !parse("<toast><visual><binding template=\"ToastGeneric\"></binding></visual></toast>").valid, "toast: nothing to show");
        auto s = parse("<toast><visual><binding template=\"ToastGeneric\"><text>{title}</text><text>&#x1F600; smile &#233;</text></binding></visual></toast>");
        check(s.valid && s.title == L"\xD83D\xDE00 smile \xE9" && s.text.empty(), "toast: data-binding placeholders are skipped, character references decoded");
        check(guessApp(L"Microsoft.WindowsStore_8wekyb3d8bbwe!App") == L"WindowsStore" && guessApp(L"Claude_pzs8sxrjxfjjc!Claude") == L"Claude" &&
                  guessApp(L"{1AC14E77-02E7-4E5D-B744-2EB1AE5198B7}\\WindowsPowerShell\\v1.0\\powershell.exe") == L"powershell",
              "toast: application name guessed from the id");
    }
    {   // recovery journal: format, torn files, planning, idempotence
        using namespace journal;
        State s;
        s.pid = 4242;
        s.started = 133000000000000000ull;
        s.taskbar = 2;
        s.taskbarChanged = true;
        s.trayTaken = true;
        markCut(s, "\\\\.\\DISPLAY1", {0, 0, 3840, 2160}, {0, 0, 3840, 2112}, {0, 58, 3840, 2160});
        auto text = serialize(s);
        State back;
        check(parse(text, back) && back.pid == 4242 && back.started == s.started && back.taskbar == 2 && back.taskbarChanged &&
                  back.trayTaken && back.monitors.size() == 1 && back.monitors[0].cut && back.monitors[0].device == "\\\\.\\DISPLAY1" &&
                  back.monitors[0].original == Box{0, 0, 3840, 2112} && back.monitors[0].ours == Box{0, 58, 3840, 2160},
              "journal round trip");
        check(serialize(back) == text, "journal serialisation is stable");
        bool allTornRejected = true;
        for (size_t cut = 0; cut < text.size(); ++cut) {
            State x;
            if (parse(text.substr(0, cut), x)) allTornRejected = false; // a power cut at any byte
        }
        check(allTornRejected, "a journal cut short at any byte is rejected");
        auto edited = text;
        edited[edited.find("3840")] = '9';
        State x;
        check(!parse(edited, x) && !parse("", x) && !parse("garbage\ncheck=0000000000000000\n", x), "edited, empty and foreign files are rejected");
        auto body = std::string("NotNow-journal 1\npid=7\nfuture=thing\n");
        check(parse(body + "check=" + hex(hash(body)) + "\n", x) && x.pid == 7 && !needsRestore(x), "unknown keys of a newer version are ignored");
        check(needsRestore(s) && !needsRestore(State{}), "a journal with nothing changed needs no restore");
        State only;
        only.pid = 1;
        only.taskbar = 3;
        check(!needsRestore(only), "an original taskbar state alone is not a change");
        only.taskbarChanged = true;
        check(needsRestore(only), "a changed taskbar needs a restore");
        // the original survives a re-assert and a new panel while the area is cut; a free area is measured again
        markCut(s, "\\\\.\\DISPLAY1", {0, 0, 3840, 2160}, {0, 0, 3840, 2160}, {0, 58, 3840, 2160});
        check(s.monitors.size() == 1 && s.monitors[0].original == Box{0, 0, 3840, 2112}, "re-cutting keeps the first original");
        s.monitors[0].cut = false;
        markCut(s, "\\\\.\\DISPLAY1", {0, 0, 3840, 2160}, {0, 0, 3840, 2160}, {0, 58, 3840, 2160});
        check(s.monitors[0].original == Box{0, 0, 3840, 2160}, "a released monitor is measured again");
        markCut(s, "\\\\.\\DISPLAY1", {0, 0, 3840, 2160}, {0, 0, 3840, 2112}, {0, 58, 3840, 2160});
        // planning
        std::vector<std::string> handled;
        std::vector<Current> now{{"\\\\.\\DISPLAY1", {0, 0, 3840, 2160}, {0, 58, 3840, 2160}}};
        auto steps = planWork(s, now, &handled);
        check(steps.size() == 1 && steps[0].target == Box{0, 0, 3840, 2160} && !steps[0].unknown && handled.empty(), "a cut monitor is planned back to its original");
        now[0].work = {0, 0, 3840, 2160};
        steps = planWork(s, now, &handled);
        check(steps.empty() && handled.size() == 1, "an area that already is the original needs nothing (idempotent)");
        now.clear();
        handled.clear();
        check(planWork(s, now, &handled).empty() && handled.size() == 1, "an unplugged monitor needs nothing");
        now = {{"\\\\.\\DISPLAY1", {0, 0, 1920, 1080}, {0, 40, 1920, 1080}}};
        steps = planWork(s, now);
        check(steps.size() == 1 && steps[0].unknown && steps[0].target == Box{0, 0, 1920, 1080}, "a changed resolution falls back to the whole monitor");
        s.monitors[0].cut = false;
        check(planWork(s, now).empty(), "a monitor that is not cut is never touched");
        // unknown cuts: only a thin band on one side
        Box band;
        Box screen{0, 0, 3840, 2160};
        check(bandOf(screen, {0, 58, 3840, 2160}, band) && band == Box{0, 0, 3840, 58}, "top band");
        check(bandOf(screen, {0, 0, 3840, 2102}, band) && band == Box{0, 2102, 3840, 2160}, "bottom band");
        check(bandOf(screen, {87, 0, 3840, 2160}, band) && band == Box{0, 0, 87, 2160}, "left band");
        check(bandOf(screen, {0, 0, 3753, 2160}, band) && band == Box{3753, 0, 3840, 2160}, "right band");
        check(!bandOf(screen, screen, band) && !bandOf(screen, {10, 10, 3840, 2160}, band) && !bandOf(screen, {0, 1000, 3840, 2160}, band) &&
                  !bandOf(screen, {0, 0, 4000, 2160}, band),
              "no band: whole monitor, two sides, too thick, outside");
        check(fillsBand({0, 0, 3840, 58}, {0, 0, 3840, 58}) && fillsBand({0, 1, 3839, 57}, {0, 0, 3840, 58}) &&
                  !fillsBand({0, 0, 3840, 500}, {0, 0, 3840, 58}) && !fillsBand({0, 0, 0, 0}, {0, 0, 3840, 58}),
              "an appbar window fills the band, an ordinary window does not");
        check(narrow(L"\\\\.\\DISPLAY1") == "\\\\.\\DISPLAY1" && narrow(L"a|b=c d") == "a_b_c_d", "device names are made safe for the file");
        check(journal::path(L"C:\\x\\notnow.ini") == L"C:\\x\\notnow.ini.recovery", "journal sits next to the ini");
        // files: atomic replace, torn temporary file ignored, owner detection
        wchar_t temp[MAX_PATH]{};
        GetTempPathW(MAX_PATH, temp);
        auto file = std::wstring(temp) + L"aui-journal-unit-" + std::to_wstring(GetCurrentProcessId()) + L".recovery";
        journal::remove(file);
        State loaded;
        check(read(file, loaded) == Load::Missing, "no file: missing");
        check(begin(file, 2) && read(file, loaded) == Load::Ok && loaded.pid == GetCurrentProcessId() && loaded.taskbar == 2 && ownerAlive(loaded) && !needsRestore(loaded),
              "begin writes a journal owned by this process");
        check(markCutFile(file, "D1", {0, 0, 100, 100}, {0, 0, 100, 90}, {0, 10, 100, 100}) && read(file, loaded) == Load::Ok && loaded.monitors.size() == 1 && needsRestore(loaded),
              "marking a cut is persisted");
        Box bb, oo;
        check(originalOf(file, "D1", bb, oo) && oo == Box{0, 0, 100, 90} && !originalOf(file, "D2", bb, oo), "the original is read back per device");
        clearCutFile(file, "D1");
        check(read(file, loaded) == Load::Ok && !needsRestore(loaded) && !originalOf(file, "D1", bb, oo), "clearing a cut");
        setTaskbarChanged(file, true);
        setTrayTaken(file, true);
        check(read(file, loaded) == Load::Ok && loaded.taskbarChanged && loaded.trayTaken, "flags are persisted");
        HANDLE torn = CreateFileW((file + L".tmp").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        DWORD wrote = 0;
        WriteFile(torn, "NotNow-journal 1\npid=9\ntask", 29, &wrote, nullptr);
        CloseHandle(torn);
        check(read(file, loaded) == Load::Ok && loaded.pid == GetCurrentProcessId(), "a torn temporary file does not disturb the journal");
        State dead = loaded;
        dead.pid = 0;
        check(!ownerAlive(dead), "no owner is a dead owner");
        dead.pid = GetCurrentProcessId();
        dead.started += 12345;
        check(!ownerAlive(dead), "a reused pid with another start time is not the owner");
        journal::remove(file);
        check(read(file, loaded) == Load::Missing, "removed");
    }
    {   // window rules: matching, order, validation, and the INI round trip
        using namespace rules;
        std::vector<Rule> list(3);
        list[0].name = L"term";
        list[0].process = L"WindowsTerminal.exe";
        list[0].floating = 1;
        list[1].name = L"notes";
        list[1].process = L"notepad*";
        list[1].title = L"*todo*";
        list[1].workspace = 2;
        list[2].name = L"any notepad";
        list[2].process = L"notepad.exe";
        list[2].ignore = true;
        check(firstMatch(list, L"windowsterminal.exe", L"CASCADIA_HOSTING_WINDOW_CLASS", L"pwsh") == 0, "rule matches the process, case-insensitively");
        check(firstMatch(list, L"notepad.exe", L"Notepad", L"My TODO list") == 1, "title pattern narrows a rule");
        check(firstMatch(list, L"notepad.exe", L"Notepad", L"notes.txt") == 2, "a rule that does not match its title is skipped");
        check(firstMatch(list, L"calc.exe", L"CalcFrame", L"Calculator") == -1, "no rule matches an unrelated window");
        auto hits = allMatches(list, L"notepad.exe", L"Notepad", L"todo");
        check(hits.size() == 2 && hits[0] == 1 && hits[1] == 2, "the check view lists every matching rule in order, the first one acts");
        Rule everything;
        everything.name = L"all";
        check(matchesEverything(everything) && rules::check(everything, {}, 5) == Problem::Everything, "a rule that names nothing is refused");
        Rule fine = list[0];
        check(rules::check(fine, {}, 5) == Problem::None, "a normal rule is accepted");
        check(rules::check(fine, list, 5) == Problem::Duplicate, "a rule name is unique");
        fine.name = L"TERM";
        check(rules::check(fine, list, 5) == Problem::Duplicate, "duplicate names ignore case");
        fine.name = L"bad[name]";
        check(rules::check(fine, {}, 5) == Problem::Name, "brackets cannot be part of a section name");
        fine.name = L"ok";
        fine.workspace = 6;
        check(rules::check(fine, {}, 5) == Problem::Number, "a workspace beyond the configured count is refused");
        fine.workspace = 2;
        fine.width = 101;
        check(rules::check(fine, {}, 5) == Problem::Number, "a size above 100 % is refused");
        fine.width = 60;
        check(rules::check(fine, {}, 5) == Problem::None, "a size share is accepted");
        auto moved = list;
        check(rules::move(moved, 1, -1) && moved[0].name == L"notes" && moved[1].name == L"term", "a rule moves up");
        check(!rules::move(moved, 0, -1) && !rules::move(moved, 2, 1), "the ends of the list do not move further");
        check(uniqueName(list, L"notepad.exe") == L"notepad", "the suggested name is the program without .exe");
        check(uniqueName(list, L"term") == L"term 2", "a taken suggestion gets a number");
        check(uniqueName(list, L"*") == L"rule", "a name with only wildcards falls back to 'rule'");
        wchar_t temp[MAX_PATH];
        GetTempPathW(MAX_PATH, temp);
        auto file = std::wstring(temp) + L"aui-rules-unit-" + std::to_wstring(GetCurrentProcessId()) + L".ini";
        DeleteFileW(file.c_str());
        WritePrivateProfileStringW(L"windows", L"gap", L"10", file.c_str());
        WritePrivateProfileStringW(L"keys", L"pin", L"Mod+P", file.c_str());
        check(save(file.c_str(), list, 5), "rules are written in one transaction");
        auto back = load(file.c_str(), 5);
        check(back.size() == 3 && back[0].name == L"term" && back[1].name == L"notes" && back[2].name == L"any notepad", "rules come back in the saved order");
        check(back[0].floating == 1 && back[0].workspace == 0 && back[1].workspace == 2 && back[1].title == L"*todo*" && back[2].ignore &&
                  back[0].process == L"WindowsTerminal.exe" && back[2].floating == -1 && !back[2].pin,
              "rule fields survive the round trip");
        check(GetPrivateProfileIntW(L"windows", L"gap", 0, file.c_str()) == 10 && ini(file.c_str(), L"keys", L"pin") == L"Mod+P",
              "other sections are left alone");
        wchar_t keyBuffer[256]{};
        GetPrivateProfileStringW(L"rule:term", L"workspace", L"absent", keyBuffer, 256, file.c_str());
        check(!wcscmp(keyBuffer, L"absent"), "a key at its default is not written");
        auto reordered = back;
        rules::move(reordered, 2, -1);
        reordered[0].pin = true;
        reordered.erase(reordered.begin() + 2);
        check(save(file.c_str(), reordered, 5), "reordered rules replace the old sections");
        auto again = load(file.c_str(), 5);
        check(again.size() == 2 && again[0].name == L"term" && again[1].name == L"any notepad" && again[0].pin &&
                  GetPrivateProfileIntW(L"rule:notes", L"workspace", 0, file.c_str()) == 0,
              "a deleted rule leaves no section behind");
        auto broken = again;
        broken[1].name = L"";
        check(!save(file.c_str(), broken, 5) && load(file.c_str(), 5).size() == 2, "an invalid rule is refused and the file keeps the old rules");
        DeleteFileW(file.c_str());
        DeleteFileW((file + L".bak").c_str());
    }
    {   // scratchpad geometry and command line, pin and scratchpad shortcuts
        using namespace scratchpad;
        Box area{100, 50, 1000, 800};
        auto box = centered(area, 70, 60);
        check(box.w == 700 && box.h == 480 && box.x == 250 && box.y == 210, "the scratchpad is centred at its share of the work area");
        check(centered(area, 5, 500) == centered(area, 70, 60), "a share outside 10-100 falls back to the default");
        auto part = toFraction(area, Box{300, 100, 500, 400});
        check(fromFraction(area, part) == Box{300, 100, 500, 400}, "a moved window keeps its place as a fraction");
        Box other{0, 0, 2000, 1000};
        check(fromFraction(other, part) == Box{400, 63, 1000, 500}, "the same fraction on another monitor scales with it");
        auto out = fromFraction(area, Fraction{.9, .9, .5, .5});
        check(out.x + out.w <= area.x + area.w && out.y + out.h <= area.y + area.h, "a remembered place never leaves the work area");
        check(!usable(Fraction{0, 0, .02, .5}) && usable(part), "a window squeezed to nothing is not remembered");
        std::wstring program, arguments;
        check(split(L"wt.exe", program, arguments) && program == L"wt.exe" && arguments.empty(), "a bare command has no arguments");
        check(split(L"  wt.exe -w _quake  ", program, arguments) && program == L"wt.exe" && arguments == L"-w _quake", "arguments follow the first word");
        check(split(L"\"C:\\Program Files\\App\\a.exe\" --x \"y z\"", program, arguments) && program == L"C:\\Program Files\\App\\a.exe" &&
                  arguments == L"--x \"y z\"", "a quoted program path may contain spaces");
        auto exists = [](const std::wstring& path) { return path == L"C:\\Program Files\\App\\a.exe"; };
        check(split(L"C:\\Program Files\\App\\a.exe --x", program, arguments, exists) && program == L"C:\\Program Files\\App\\a.exe" && arguments == L"--x",
              "an unquoted path with spaces is found by trying prefixes");
        check(!split(L"   ", program, arguments) && !split(L"\"unterminated", program, arguments), "an empty or broken command is refused");
        UINT mods = 0, vk = 0;
        check(parseHotkey(L"Mod+Grave", mods, vk, MOD_WIN) && vk == VK_OEM_3 && (mods & MOD_WIN), "the backtick key is a hotkey name");
        const preferences::Field* pin = nullptr;
        const preferences::Field* pad = nullptr;
        const preferences::Field* second = nullptr;
        for (const auto& field : preferences::fields()) {
            if (field.section == L"keys" && field.key == L"pin") pin = &field;
            if (field.section == L"keys" && field.key == L"scratchpad") pad = &field;
            if (field.section == L"keys" && field.key == L"scratchpad2") second = &field;
        }
        check(pin && pad && second && pin->fallback == L"Mod+P" && pad->fallback == L"Mod+Grave" && second->fallback.empty() &&
                  pin->kind == preferences::Kind::Hotkey && preferences::valid(*pin, L"Mod+P") && preferences::valid(*second, L""),
              "pin and scratchpad shortcuts are settings; scratchpad 2 may be empty");
        check(::Scratchpad == 50 && ::Scratchpad2 == 51 && ::Scratchpad3 == 52 && ::TogglePin == 53 && ::Scratchpad3 - ::Scratchpad + 1 == Count,
              "the scratchpad and pin commands are plain core commands");
    }
    runMotionTests(check);
    for (auto& field : preferences::fields()) if (field.section == L"windows" && field.key == L"motionLimit")
        check(field.fallback == std::to_wstring(motion::DefaultLimit) && preferences::valid(field,L"64") &&
                  preferences::valid(field,L"128") && !preferences::valid(field,L"129"),
              "gliding preferences agree with the runtime cohort budget and upper bound");
    runMediaTests(check);
    runAgentsShelfTests(check);
    runSafeModeTests(check);
    runSnapTests(check);
    runThemePackTests(check);
    runDiagnosticsTests(check);
    runLivePauseTests(check);
    runTextFieldTests(check);
    runSysmonTests(check);
    runSnipTests(check);
    runWinSettingsTests(check);
    runKeyboardTests(check);
    runPeekTests(check);
    runArchiveTests(check);
    runFlyoutTests(check);
    runWindowEffectsTests(check);
    runWallpaperSeedTests(check);
    runWindowReasonTests(check);
    runPanelAutoHideTests(check);
    runTaskNotificationTests(check);
    runPanelPinsTests(check);
    runTrayDotsTests(check);
    runPanelScreensTests(check);
    runDeviceBatteryTests(check);
    runBluetoothTests(check);
    runRecordTests(check);
    runFrameBoundsTests(check);
    runFullscreenShiftTests(check);
    runAutoMinimizeGamesTests(check);
    { // Panel wallpaper helpers: classification, cover math, fit scaling, and WIC decode of a temporary BMP
        check(panelwallpaper::validSetting(L"desktop") && !panelwallpaper::validSetting(L"bad\npath") &&
                  !panelwallpaper::validSetting(std::wstring(1025, L'a')),
              "panel wallpaper: validates length and control characters");
        check(panelwallpaper::isDesktop(L"Desktop") && !panelwallpaper::isDesktop(L"custom.png"),
              "panel wallpaper: recognizes desktop keyword case-insensitively");
        check(panelwallpaper::pictureName(L"hero.webp") && panelwallpaper::pictureName(L"F:\\Art\\fox.PNG") &&
                  !panelwallpaper::pictureName(L"readme.txt"),
              "panel wallpaper: accepts supported picture extensions only");
        check(panelwallpaper::displayName(L"C:\\Pictures\\furry-fox.png") == L"furry-fox.png",
              "panel wallpaper: displays file basename");
        UINT fw = 0, fh = 0;
        panelwallpaper::fit(1280, 720, 2560, 1440, fw, fh);
        check(fw == 1280 && fh == 720, "panel wallpaper: smaller images are not upscaled");
        panelwallpaper::fit(5120, 2880, 2560, 1440, fw, fh);
        check(fw == 2560 && fh == 1440, "panel wallpaper: large 16:9 image scales proportionally to max bounds");
        panelwallpaper::fit(1000, 4000, 2560, 1440, fw, fh);
        check(fw == 360 && fh == 1440, "panel wallpaper: tall image fits max height preserving aspect ratio");
        float cx = 0.f, cy = 0.f, cs = 0.f;
        check(panelwallpaper::coverRect(1000.f, 1000.f, 0.f, 0.f, 1000.f, 44.f, cx, cy, cs) &&
                  cs == 1.f && cx == 0.f && std::abs(cy - (-478.f)) < 0.01f,
              "panel wallpaper: cover crop fills horizontal bar and centers vertically");
        std::wstring cached;
        ULONGLONG cachedAt = 0;
        check(panelwallpaper::resolveSourcePath(L"C:\\custom.png", cached, cachedAt, 5000) == L"C:\\custom.png",
              "panel wallpaper: custom file path resolves directly without touching desktop cache");
        wchar_t tempDir[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tempDir);
        auto bmpPath = std::wstring(tempDir) + L"notnow_panel_wallpaper_test.bmp";
        // Minimal 24-bit 4x2 BMP (12 bytes/row = 4-byte aligned, total 54 + 24 = 78 bytes).
        uint8_t bmp[78]{
            'B', 'M', 78, 0, 0, 0, 0, 0, 0, 0, 54, 0, 0, 0,
            40, 0, 0, 0, 4, 0, 0, 0, 2, 0, 0, 0, 1, 0, 24, 0,
            0, 0, 0, 0, 24, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        for (int i = 54; i < 78; i += 3) { bmp[i] = 20; bmp[i + 1] = 140; bmp[i + 2] = 250; }
        HANDLE h = CreateFileW(bmpPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        DWORD wrote = 0;
        bool wroteOk = h != INVALID_HANDLE_VALUE && WriteFile(h, bmp, sizeof(bmp), &wrote, nullptr) && wrote == sizeof(bmp);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        UINT lw = 0, lh = 0;
        std::vector<uint8_t> pixels;
        check(wroteOk && !panelwallpaper::cacheKey(bmpPath).empty() &&
                  panelwallpaper::load(bmpPath, panelwallpaper::MaxDimW, panelwallpaper::MaxDimH, lw, lh, pixels) &&
                  lw == 4 && lh == 2 && pixels.size() == 32 && pixels[0] == 20 && pixels[2] == 250 && pixels[3] == 255,
              "panel wallpaper: WIC decodes valid bitmap to 32bpp PBGRA");
        DeleteFileW(bmpPath.c_str());
        check(panelwallpaper::cacheKey(bmpPath).empty(), "panel wallpaper: missing file produces empty cache key");
    }
    std::cout << checks << " checks passed\n";
}
