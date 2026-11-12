#pragma once
// Unit checks for winsettings_pages.hpp (Windows settings pages in the launcher search).
#include "../src/winsettings_pages.hpp"
#include "../src/search.hpp"
#include <set>

template <class Check> void runWinSettingsTests(Check check) {
    unsigned count = 0;
    auto* table = winsettings::pages(count);
    check(count >= 40, "winsettings: about forty pages or more");
    std::set<std::wstring> uris, english, russian;
    bool prefix = true, both = true, fresh = true;
    for (unsigned i = 0; i < count; ++i) {
        std::wstring uri = table[i].uri;
        prefix = prefix && uri.rfind(L"ms-settings:", 0) == 0 && uri.size() > 12 && uri.find(L' ') == std::wstring::npos;
        both = both && *table[i].en && *table[i].ru && *table[i].words;
        fresh = fresh && uris.insert(uri).second && english.insert(searchFold(table[i].en)).second &&
                russian.insert(searchFold(table[i].ru)).second;
    }
    check(prefix, "winsettings: every address starts with ms-settings:");
    check(both, "winsettings: every page has an English name, a Russian name and search words");
    check(fresh, "winsettings: no page, English name or Russian name twice");
    auto finds = [&](const wchar_t* uri, const wchar_t* typed) {
        for (unsigned i = 0; i < count; ++i)
            if (!wcscmp(table[i].uri, uri)) {
                auto text = searchFold(std::wstring(table[i].en) + L" " + table[i].ru + L" " + table[i].words);
                return appMatch(text, searchFold(typed)) >= 1000;
            }
        return false;
    };
    check(finds(L"ms-settings:windowsupdate", L"обновления") && finds(L"ms-settings:windowsupdate", L"updates"), "winsettings: updates in both languages");
    check(finds(L"ms-settings:printers", L"принтер") && finds(L"ms-settings:printers", L"печать") && finds(L"ms-settings:printers", L"printer"),
          "winsettings: printers by Russian and English words");
    check(finds(L"ms-settings:devices-touchpad", L"сенсорная панель") && finds(L"ms-settings:storagesense", L"память устройства"), "winsettings: touchpad and storage by name");
}
