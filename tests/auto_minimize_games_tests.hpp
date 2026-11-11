#pragma once
#include "../src/ui_settings_model.hpp"
#include "../src/ui_settings_labels.hpp"
#include "../src/strings.hpp"
#include "../src/game.hpp"
#include "../src/common.hpp"
#include <string>

template <class Check> void runAutoMinimizeGamesTests(Check check) {
    // 1. Strings table check
    check(std::wstring(tr::get(tr::PrefAutoMinimizeGames, false)) == L"Minimize borderless games on focus loss",
          "strings: PrefAutoMinimizeGames has correct English label");
    check(std::wstring(tr::get(tr::PrefAutoMinimizeGames, true)) == L"Сворачивать игры без рамки при потере фокуса",
          "strings: PrefAutoMinimizeGames has correct Russian label");

    // 2. Settings model check
    bool foundInModel = false;
    for (const auto& field : preferences::fields()) {
        if (field.section == L"windows" && field.key == L"autoMinimizeGames") {
            foundInModel = true;
            check(field.group == 1, "settings model: autoMinimizeGames belongs to Windows page (group 1)");
            check(field.fallback == L"0", "settings model: autoMinimizeGames defaults to 0 (games behave as in Windows)");
            check(field.kind == preferences::Kind::Toggle, "settings model: autoMinimizeGames is a Toggle");
            break;
        }
    }
    check(foundInModel, "settings model: autoMinimizeGames is registered in preferences fields");

    // 3. Labels mapping check
    preferences::Field testField{1, L"windows", L"autoMinimizeGames", L"1", preferences::Kind::Toggle};
    check(preferences::fieldLabel(testField) == tr::PrefAutoMinimizeGames,
          "settings labels: fieldLabel maps windows/autoMinimizeGames to PrefAutoMinimizeGames");
    tr::setLanguage(L"en");
    check(preferences::fieldName(testField) == L"Minimize borderless games on focus loss",
          "settings labels: fieldName returns correct English text");
    tr::setLanguage(L"ru");
    check(preferences::fieldName(testField) == L"Сворачивать игры без рамки при потере фокуса",
          "settings labels: fieldName returns correct Russian text");
    tr::setLanguage(L"auto");

    // 4. Default configuration file check
    wchar_t val[32]{};
    GetPrivateProfileStringW(L"windows", L"autoMinimizeGames", L"missing", val, 32, L".\\config\\notnow.ini");
    check(std::wstring(val) == L"0", "config: notnow.ini has autoMinimizeGames=0 in [windows]");

    GetPrivateProfileStringW(L"windows", L"autoMinimizeGames", L"missing", val, 32, L".\\config\\notnow.example.ini");
    check(std::wstring(val) == L"0", "config: notnow.example.ini has autoMinimizeGames=0 in [windows]");

    // 5. Game launcher helper process detection (Steam overlay, etc.)
    std::wstring helpers = game::defaultHelpers;
    check(matchesProcessList(helpers, L"gameoverlayui.exe"), "game helpers: gameoverlayui.exe is recognized as an overlay");
    check(matchesProcessList(helpers, L"steamwebhelper.exe"), "game helpers: steamwebhelper.exe is recognized as a helper");
    check(!matchesProcessList(helpers, L"dota2.exe"), "game helpers: dota2.exe is not a helper");
    check(!matchesProcessList(helpers, L"notepad.exe"), "game helpers: notepad.exe is not a helper");

    // 6. KeepHooks list preserves browsers/players without mistaking them for games
    check(listedProcess(DefaultKeepHooks, L"chrome.exe"), "keepHooks: chrome is protected from game mode");
    check(listedProcess(DefaultKeepHooks, L"vlc.exe"), "keepHooks: vlc is protected from game mode");
    check(listedProcess(DefaultKeepHooks, L"mpv.exe"), "keepHooks: mpv is protected from game mode");
    check(!listedProcess(DefaultKeepHooks, L"dota2.exe"), "keepHooks: dota2 is not in keepHooks");
}
