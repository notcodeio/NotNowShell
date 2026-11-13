#pragma once
// Theme packs: a theme is data only (colours, a few panel looks, one wallpaper), never code.
//   <themes folder>\<name>\theme.ini   the theme            (a folder = one pack)
//   <themes folder>\<name>\preview.png optional picture shown in the gallery (at most 2 MB, 4096 px)
//   <themes folder>\<name>\<picture>   the wallpaper named by `default=` and the logo named by `logoImage=` (files in this folder)
//   <themes folder>\<name>.ini         a flat file with colours only (the first, plain form: config\themes\*.ini)
// theme.ini, format 2 (`[theme] format=2`, what the program writes): sections [colors] [fonts] [surfaces] [panel] [launcher]
// [windows] [wallpaper], names in v2Keys() below; docs/THEMES.md. Format 1 (no format=, the shipped packs) uses the INI's own names:
//   [theme]       name=, author=, description=, name.ru=, description.ru=, version=, tags=, license=, requires=  (shown in the gallery)
//   [appearance]  palette= background= foreground= accent= muted= font= panelOpacity= popupOpacity= panelHeight= panelMargin=
//                 panelRadius= panelPosition= glass= panelOrder=logo,spaces,tasks,mode,tray,clock (any order of the six parts) panelHidden=<parts not shown> panelLength=full|content|percent panelLengthPercent= panelAlign=start|center|end
//                 panelZones= panelTitleWidth= panelTitleColor= panelIslands= panelLogoText= panelLogoPos= panelLogoIcon= panelLogoImage=<file>
//                 settingsOpacity= danger= warning= monoFont=
//   [clock]       seconds= date= color=        [launcher] width= iconShape= iconRadius=
//   [windows]     corners= inactiveOpacity= gap= activeBorder= borderWidth=
//   [wallpapers]  default=<file name in the pack folder>  fit=fill|fit|stretch|center
// Only the keys above are ever written to the user's INI, each one checked by the settings' own validator (preferences::valid);
// anything else in the file is ignored. Folders searched: the one next to the program (shipped themes) and `themes` next to the
// user's INI (%APPDATA%\NotNow\themes with --user-config); a user pack hides a shipped one with the same folder name.
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <cwctype>
#include <filesystem>
#include <map>
#include <string>
#include <vector>
#include "ui_settings_model.hpp"
#include "version.hpp"
namespace themepack {
namespace fs = std::filesystem;
struct Change {
    std::wstring section, key, value;
};
struct Pack {
    std::wstring id, name, author, description, nameRu, descriptionRu; // `name.ru=` and `description.ru=` of [theme]: shown instead when the UI is Russian
    const std::wstring& shownName(bool russian) const { return russian && !nameRu.empty() ? nameRu : name; }
    const std::wstring& shownDescription(bool russian) const { return russian && !descriptionRu.empty() ? descriptionRu : description; }
    int format = 1;    // [theme] format=2: the sections of v2Keys(); otherwise the INI's own sections
    std::wstring version, license; // [theme] version= (of the theme itself), license= (optional; none = the Steam Workshop agreement)
    std::vector<std::wstring> tags; // [theme] tags=dark,glass (lower case, at most 12)
    fs::path folder;   // the pack folder; empty for a flat file
    fs::path preview;  // empty when the pack has none
    bool user = false; // from the user's folder, not the shipped one
    std::wstring problem; // set: listed, but it cannot be applied (the text says why)
    std::vector<Change> changes;
    std::wstring value(const wchar_t* section, const wchar_t* key) const {
        for (const auto& change : changes)
            if (change.section == section && change.key == key) return change.value;
        return L"";
    }
};
inline constexpr size_t MaxIniBytes = 64 * 1024, MaxPacks = 200, MaxPreviewBytes = 2 * 1024 * 1024, MaxWallpaperBytes = 64u * 1024 * 1024,
                        MaxLogoBytes = 2 * 1024 * 1024;
inline constexpr uintmax_t MaxPicturesBytes = 256ull * 1024 * 1024; // every wallpaper of one pack together
inline std::wstring lower(std::wstring text) {
    for (auto& c : text) c = (wchar_t)towlower(c);
    return text;
}
inline std::wstring trim(const std::wstring& text) {
    size_t first = 0, last = text.size();
    while (first < last && iswspace(text[first])) ++first;
    while (last > first && iswspace(text[last - 1])) --last;
    return text.substr(first, last - first);
}
// The keys a theme may set: section, key (spelled as the settings spell them).
inline const std::vector<std::pair<const wchar_t*, const wchar_t*>>& allowedKeys() {
    static const std::vector<std::pair<const wchar_t*, const wchar_t*>> keys = {
        {L"appearance", L"palette"},      {L"appearance", L"background"},   {L"appearance", L"foreground"}, {L"appearance", L"accent"},
        {L"appearance", L"muted"},        {L"appearance", L"font"},         {L"appearance", L"panelOpacity"}, {L"appearance", L"popupOpacity"},
        {L"appearance", L"panelHeight"},  {L"appearance", L"panelMargin"},  {L"appearance", L"panelRadius"}, {L"appearance", L"panelPosition"},
        {L"appearance", L"glass"},        {L"appearance", L"danger"},       {L"appearance", L"warning"},      {L"appearance", L"monoFont"},
        {L"appearance", L"panelOrder"},   {L"appearance", L"panelHidden"},  {L"appearance", L"panelZones"},   {L"appearance", L"panelTitleWidth"}, {L"appearance", L"panelTitleColor"}, {L"appearance", L"panelLength"},
        {L"appearance", L"panelLengthPercent"}, {L"appearance", L"panelAlign"}, {L"appearance", L"panelIslands"}, {L"appearance", L"panelLogoText"},
        {L"appearance", L"panelLogoPos"}, {L"appearance", L"settingsOpacity"}, {L"clock", L"seconds"},    {L"clock", L"date"},
        {L"clock", L"color"},             {L"launcher", L"width"},          {L"launcher", L"iconShape"},      {L"launcher", L"iconRadius"},
        {L"wallpapers", L"default"},      {L"wallpapers", L"fit"},          {L"wallpapers", L"1"},            {L"wallpapers", L"2"},
        {L"wallpapers", L"3"},            {L"wallpapers", L"4"},            {L"wallpapers", L"5"},            {L"wallpapers", L"6"},
        {L"wallpapers", L"7"},            {L"wallpapers", L"8"},            {L"wallpapers", L"9"},          {L"windows", L"corners"},         {L"windows", L"inactiveOpacity"},
        {L"windows", L"gap"},             {L"windows", L"activeBorder"},    {L"windows", L"borderWidth"},     {L"windows", L"borderColor"},     {L"windows", L"borderColor2"},
        {L"windows", L"borderAngle"},     {L"appearance", L"panelSpaces"},  {L"appearance", L"panelSpaceLabels"}, {L"clock", L"hour12"},
        {L"clock", L"dateFormat"},        {L"appearance", L"panelFont"},    {L"appearance", L"panelBackground"}, {L"appearance", L"panelText"},
        {L"appearance", L"panelBorder"},  {L"appearance", L"panelBorderColor"}, {L"appearance", L"panelShadow"},
        {L"appearance", L"cornerRadius"}, {L"appearance", L"accentFrom"},   {L"appearance", L"motionSpeed"},  {L"appearance", L"panelLogoIcon"},
        {L"appearance", L"panelLogoImage"}};
    // Not theme keys (owner, 12.11.2026): `textScale` and `density` are the user's comfort, not a style; a pack that names
    // them is applied without them. The tray widgets pulled onto the panel stay the user's too (see `forCurrent`).
    return keys;
}
// ---- Format 2 (owner, 12.11.2026): the same keys, grouped by the part of the screen they change -------------------
// [theme] format=2 picks these names; a file without it is read as before (the INI's sections, v1). Inside the program both
// become the same INI keys, checked by the same rules. The program writes v2 (saveTheme).
struct V2Key {
    const wchar_t *section, *key, *iniSection, *iniKey;
};
inline const std::vector<V2Key>& v2Keys() {
    static const std::vector<V2Key> keys = {
        {L"colors", L"palette", L"appearance", L"palette"},           {L"colors", L"background", L"appearance", L"background"},
        {L"colors", L"foreground", L"appearance", L"foreground"},     {L"colors", L"accent", L"appearance", L"accent"},
        {L"colors", L"muted", L"appearance", L"muted"},               {L"colors", L"danger", L"appearance", L"danger"},
        {L"colors", L"warning", L"appearance", L"warning"},           {L"fonts", L"ui", L"appearance", L"font"},
        {L"fonts", L"mono", L"appearance", L"monoFont"},              {L"surfaces", L"glass", L"appearance", L"glass"},
        {L"surfaces", L"popupOpacity", L"appearance", L"popupOpacity"}, {L"surfaces", L"settingsOpacity", L"appearance", L"settingsOpacity"},
        {L"surfaces", L"radius", L"appearance", L"cornerRadius"},     {L"colors", L"accentFrom", L"appearance", L"accentFrom"},
        {L"motion", L"speed", L"appearance", L"motionSpeed"},
        {L"panel", L"clockDateFormat", L"clock", L"dateFormat"},     {L"fonts", L"panel", L"appearance", L"panelFont"},
        {L"panel", L"background", L"appearance", L"panelBackground"}, {L"panel", L"text", L"appearance", L"panelText"},
        {L"panel", L"border", L"appearance", L"panelBorder"},         {L"panel", L"borderColor", L"appearance", L"panelBorderColor"},
        {L"panel", L"shadow", L"appearance", L"panelShadow"},
        {L"panel", L"position", L"appearance", L"panelPosition"},     {L"panel", L"height", L"appearance", L"panelHeight"},
        {L"panel", L"margin", L"appearance", L"panelMargin"},         {L"panel", L"radius", L"appearance", L"panelRadius"},
        {L"panel", L"opacity", L"appearance", L"panelOpacity"},       {L"panel", L"length", L"appearance", L"panelLength"},
        {L"panel", L"lengthPercent", L"appearance", L"panelLengthPercent"}, {L"panel", L"align", L"appearance", L"panelAlign"},
        {L"panel", L"order", L"appearance", L"panelOrder"},           {L"panel", L"hidden", L"appearance", L"panelHidden"},
        {L"panel", L"zones", L"appearance", L"panelZones"},           {L"panel", L"islands", L"appearance", L"panelIslands"},
        {L"panel", L"titleWidth", L"appearance", L"panelTitleWidth"}, {L"panel", L"titleColor", L"appearance", L"panelTitleColor"},
        {L"panel", L"logoText", L"appearance", L"panelLogoText"},     {L"panel", L"logoPos", L"appearance", L"panelLogoPos"},
        {L"panel", L"logoIcon", L"appearance", L"panelLogoIcon"},     {L"panel", L"logoImage", L"appearance", L"panelLogoImage"},
        {L"panel", L"clockSeconds", L"clock", L"seconds"},            {L"panel", L"clockDate", L"clock", L"date"},
        {L"panel", L"clockColor", L"clock", L"color"},                {L"panel", L"clock12Hour", L"clock", L"hour12"},
        {L"panel", L"spaces", L"appearance", L"panelSpaces"},         {L"panel", L"spaceLabels", L"appearance", L"panelSpaceLabels"},                {L"launcher", L"width", L"launcher", L"width"},
        {L"launcher", L"iconShape", L"launcher", L"iconShape"},       {L"launcher", L"iconRadius", L"launcher", L"iconRadius"},
        {L"windows", L"corners", L"windows", L"corners"},             {L"windows", L"inactiveOpacity", L"windows", L"inactiveOpacity"},
        {L"windows", L"gap", L"windows", L"gap"},                     {L"windows", L"border", L"windows", L"activeBorder"},
        {L"windows", L"borderWidth", L"windows", L"borderWidth"},
        {L"windows", L"borderColor", L"windows", L"borderColor"},     {L"windows", L"borderColor2", L"windows", L"borderColor2"},
        {L"windows", L"borderAngle", L"windows", L"borderAngle"},     {L"wallpaper", L"default", L"wallpapers", L"default"},
        {L"wallpaper", L"fit", L"wallpapers", L"fit"},
        {L"wallpaper", L"desktop1", L"wallpapers", L"1"}, {L"wallpaper", L"desktop2", L"wallpapers", L"2"}, {L"wallpaper", L"desktop3", L"wallpapers", L"3"},
        {L"wallpaper", L"desktop4", L"wallpapers", L"4"}, {L"wallpaper", L"desktop5", L"wallpapers", L"5"}, {L"wallpaper", L"desktop6", L"wallpapers", L"6"},
        {L"wallpaper", L"desktop7", L"wallpapers", L"7"}, {L"wallpaper", L"desktop8", L"wallpapers", L"8"}, {L"wallpaper", L"desktop9", L"wallpapers", L"9"}};
    return keys;
}
inline const V2Key* v2Of(const std::wstring& iniSection, const std::wstring& iniKey) {
    for (const auto& name : v2Keys())
        if (iniSection == name.iniSection && iniKey == name.iniKey) return &name;
    return nullptr;
}
// "1.2" >= "1.10" style comparison of dotted numbers (missing parts are 0; anything after a number is ignored).
inline bool versionAtLeast(const std::wstring& have, const std::wstring& need) {
    auto parts = [](const std::wstring& text) {
        std::vector<long> numbers;
        for (size_t at = 0; at < text.size();) {
            long n = 0;
            size_t start = at;
            while (at < text.size() && iswdigit(text[at])) n = std::min(n * 10 + (text[at++] - L'0'), 1000000L);
            if (at == start) break;
            numbers.push_back(n);
            if (at < text.size() && text[at] == L'.') ++at;
            else break;
        }
        return numbers;
    };
    auto a = parts(have), b = parts(need);
    for (size_t i = 0; i < std::max(a.size(), b.size()); ++i) {
        long x = i < a.size() ? a[i] : 0, y = i < b.size() ? b[i] : 0;
        if (x != y) return x > y;
    }
    return true;
}
// ---- Locks (owner, 12.11.2026): "keep mine" for the wallpaper, the panel or the fonts --------------------------------
// `[appearance] themeKeepWallpaper=1`, `themeKeepPanel=1`, `themeKeepFont=1` are the user's settings (switches in the theme
// gallery). A theme, "Default look" and "Go back" then leave those keys alone.
inline const wchar_t* lockOf(const std::wstring& section, const std::wstring& key) {
    if (section == L"wallpapers") return L"themeKeepWallpaper";
    if (section == L"clock" || (section == L"appearance" && key.rfind(L"panel", 0) == 0)) return L"themeKeepPanel";
    if (section == L"appearance" && (key == L"font" || key == L"monoFont")) return L"themeKeepFont";
    return nullptr;
}
// ---- The panel parts of a theme and the user's tray widgets ------------------------------------------------------
// `panelOrder` may list tray widgets pulled out onto the bar (`w-sound`, ...: panel_layout.hpp), and `panelZones` holds a
// letter for each of them after the seven of the bar's own parts. Those widgets are the user's (owner, 12.11.2026): a
// theme orders and zones only logo, spaces, tasks, mode, tray, clock and title. A pack's order is read without widgets and
// its zones without the widget letters; when it is applied, `forCurrent` puts the user's widgets back next to the part they
// stood beside (before the tray when that part is not in the theme's order) and gives each the zone of that part.
inline constexpr size_t CoreParts = 7; // logo, spaces, tasks, mode, tray, clock, title: the first letters of panelZones
inline const wchar_t* const* partNames() { // the order of panel::blockName (panel_layout.hpp); tests check they agree
    static const wchar_t* names[] = {L"logo", L"spaces", L"tasks", L"mode", L"tray", L"clock", L"title",
                                     L"w-layout", L"w-network", L"w-speed", L"w-sound", L"w-battery", L"w-quick", L"w-system", L"files"};
    return names;
}
inline constexpr size_t PartCount = 15;
inline const wchar_t* DefaultPanelOrder = L"logo,spaces,tasks,mode,tray,clock";
// The parts of the bar that are the user's, not a theme's: the tray widgets (`w-...`) and the Explorer button pulled off
// the window strip (`files`, 13.11.2026). A theme neither adds, moves nor removes them.
inline bool widgetPart(const std::wstring& word) { return word == L"files" || (word.size() > 2 && word[0] == L'w' && word[1] == L'-'); }
inline std::vector<std::wstring> splitOrder(const std::wstring& text) {
    std::vector<std::wstring> words;
    for (size_t from = 0; from <= text.size();) {
        size_t to = text.find_first_of(L",; ", from);
        if (to == std::wstring::npos) to = text.size();
        auto word = lower(text.substr(from, to - from));
        if (!word.empty() && std::find(words.begin(), words.end(), word) == words.end()) words.push_back(word);
        from = to + 1;
    }
    return words;
}
inline std::wstring joinOrder(const std::vector<std::wstring>& words) {
    std::wstring text;
    for (const auto& word : words) text += (text.empty() ? L"" : L",") + word;
    return text;
}
inline std::wstring withoutWidgets(const std::wstring& order) {
    auto words = splitOrder(order);
    words.erase(std::remove_if(words.begin(), words.end(), widgetPart), words.end());
    return joinOrder(words);
}
inline std::wstring coreZones(const std::wstring& zones) { return zones.substr(0, std::min(zones.size(), CoreParts)); }
// The theme's order with the user's widgets put back. An order without widgets on either side comes back as the theme wrote it.
inline std::wstring mergePanelOrder(const std::wstring& user, const std::wstring& theme) {
    auto mine = splitOrder(user);
    auto result = splitOrder(withoutWidgets(theme));
    if (std::none_of(mine.begin(), mine.end(), widgetPart)) return withoutWidgets(theme);
    if (result.empty()) result = splitOrder(DefaultPanelOrder);
    for (size_t index = 0; index < mine.size(); ++index) {
        if (!widgetPart(mine[index])) continue;
        auto at = result.end();
        bool placed = false;
        if (index > 0) { // after the part (or widget, already placed) it followed
            auto before = std::find(result.begin(), result.end(), mine[index - 1]);
            if (before != result.end()) at = before + 1, placed = true;
        }
        for (size_t next = index + 1; !placed && next < mine.size(); ++next) // or before the part it preceded
            if (!widgetPart(mine[next])) {
                auto after = std::find(result.begin(), result.end(), mine[next]);
                if (after != result.end()) at = after, placed = true;
                break;
            }
        if (!placed) at = std::find(result.begin(), result.end(), std::wstring(L"tray")); // the end when the theme has no tray
        result.insert(at, mine[index]);
    }
    return joinOrder(result);
}
// The theme's zones for the bar's own parts; each widget of `order` (already merged) takes the zone of the part before it
// (or after it, at the start). Empty theme zones stay empty: the classic bar places widgets by the order alone.
inline std::wstring mergePanelZones(const std::wstring& order, const std::wstring& theme) {
    auto zones = coreZones(theme);
    auto words = splitOrder(order);
    if (zones.empty() || std::none_of(words.begin(), words.end(), widgetPart)) return zones;
    static const wchar_t classic[] = L"llcrrrr"; // panel::parseZones fills missing letters the same way
    auto indexOf = [](const std::wstring& word) {
        for (size_t i = 0; i < PartCount; ++i)
            if (word == partNames()[i]) return (int)i;
        return -1;
    };
    std::wstring letters(PartCount, L'r');
    for (size_t i = 0; i < CoreParts; ++i) letters[i] = i < zones.size() ? (wchar_t)towlower(zones[i]) : classic[i];
    for (size_t at = 0; at < words.size(); ++at) {
        int part = indexOf(words[at]);
        if (part < (int)CoreParts) continue;
        int beside = -1; // (`near` is a Windows macro)
        for (size_t back = at; back-- > 0 && beside < 0;) beside = indexOf(words[back]); // widgets before were set already
        for (size_t next = at + 1; next < words.size() && beside < 0; ++next)
            if (!widgetPart(words[next])) beside = indexOf(words[next]);
        if (beside >= 0) letters[(size_t)part] = letters[(size_t)beside];
    }
    size_t used = CoreParts; // letters only as far as the last part on the bar (an older panel reads at most 14)
    for (const auto& word : words)
        if (int part = indexOf(word); part >= 0) used = std::max(used, (size_t)part + 1);
    return letters.substr(0, used);
}
// The changes of a pack as they go into this user's INI: the widgets of the current panelOrder are kept (see above).
// `read(section, key)` returns the value in the INI now.
template <class Read> std::vector<Change> forCurrent(std::vector<Change> changes, Read read) {
    changes.erase(std::remove_if(changes.begin(), changes.end(),
                                 [&](const Change& change) {
                                     auto lock = lockOf(change.section, change.key);
                                     return lock && read(L"appearance", lock) == L"1"; // "keep mine" is on for this part
                                 }),
                  changes.end());
    std::wstring order;
    bool hasOrder = false;
    for (auto& change : changes)
        if (change.section == L"appearance" && change.key == L"panelOrder") {
            change.value = order = mergePanelOrder(read(L"appearance", L"panelOrder"), change.value);
            hasOrder = true;
        }
    if (!hasOrder) order = read(L"appearance", L"panelOrder");
    for (auto& change : changes)
        if (change.section == L"appearance" && change.key == L"panelZones") change.value = mergePanelZones(order, change.value);
    return changes;
}
// True when the INI value `current` already says what the theme's `value` says (widgets and their zones aside).
inline bool sameAsTheme(const std::wstring& section, const std::wstring& key, const std::wstring& current, const std::wstring& value) {
    if (section == L"appearance" && key == L"panelOrder") return lower(withoutWidgets(current)) == lower(withoutWidgets(value));
    if (section == L"appearance" && key == L"panelZones") return lower(coreZones(current)) == lower(coreZones(value));
    return lower(current) == lower(value);
}
// UTF-16LE with BOM, UTF-8 (with or without BOM) or, when that is not valid UTF-8, the ANSI code page.
inline std::wstring decode(const std::string& bytes) {
    if (bytes.size() >= 2 && (uint8_t)bytes[0] == 0xFF && (uint8_t)bytes[1] == 0xFE)
        return std::wstring((const wchar_t*)(bytes.data() + 2), (bytes.size() - 2) / 2);
    size_t skip = bytes.size() >= 3 && (uint8_t)bytes[0] == 0xEF && (uint8_t)bytes[1] == 0xBB && (uint8_t)bytes[2] == 0xBF ? 3 : 0;
    const char* data = bytes.data() + skip;
    int length = (int)(bytes.size() - skip);
    if (length <= 0) return L"";
    UINT codePage = CP_UTF8;
    int count = MultiByteToWideChar(codePage, MB_ERR_INVALID_CHARS, data, length, nullptr, 0);
    if (count <= 0) {
        codePage = CP_ACP;
        count = MultiByteToWideChar(codePage, 0, data, length, nullptr, 0);
    }
    if (count <= 0) return L"";
    std::wstring text((size_t)count, L'\0');
    MultiByteToWideChar(codePage, 0, data, length, text.data(), count);
    return text;
}
// section -> key -> value, with section and key in lower case.
using Ini = std::map<std::wstring, std::map<std::wstring, std::wstring>>;
inline Ini parse(const std::wstring& text) {
    Ini ini;
    std::wstring section;
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find(L'\n', at);
        auto line = trim(text.substr(at, end == std::wstring::npos ? end : end - at));
        at = end == std::wstring::npos ? text.size() : end + 1;
        if (line.empty() || line[0] == L';' || line[0] == L'#') continue;
        if (line[0] == L'[') {
            auto close = line.find(L']');
            section = close == std::wstring::npos ? L"" : lower(trim(line.substr(1, close - 1)));
            continue;
        }
        auto equals = line.find(L'=');
        if (equals == std::wstring::npos || section.empty()) continue;
        ini[section][lower(trim(line.substr(0, equals)))] = trim(line.substr(equals + 1));
    }
    return ini;
}
inline std::string readBytes(const fs::path& file, size_t limit, bool* tooBig = nullptr) {
    std::string bytes;
    HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return bytes;
    LARGE_INTEGER size{};
    if (GetFileSizeEx(handle, &size) && size.QuadPart > (long long)limit) {
        if (tooBig) *tooBig = true;
    } else if (size.QuadPart > 0) {
        bytes.resize((size_t)size.QuadPart);
        DWORD got = 0;
        if (!ReadFile(handle, bytes.data(), (DWORD)bytes.size(), &got, nullptr)) got = 0;
        bytes.resize(got);
    }
    CloseHandle(handle);
    return bytes;
}
inline bool fileSizeAtMost(const fs::path& file, uintmax_t limit) {
    std::error_code error;
    auto size = fs::file_size(file, error);
    return !error && size > 0 && size <= limit;
}
// A wallpaper name is one file inside the pack folder: no drive, no root, no `..`.
inline bool plainRelative(const std::wstring& name) {
    if (name.empty() || name.size() > 200 || name.find(L':') != std::wstring::npos || name[0] == L'\\' || name[0] == L'/') return false;
    for (const auto& part : fs::path(name))
        if (part == L".." || part == L".") return false;
    return true;
}
inline bool pictureName(const std::wstring& name) {
    auto extension = lower(fs::path(name).extension().wstring());
    return extension == L".jpg" || extension == L".jpeg" || extension == L".png" || extension == L".bmp";
}
inline const preferences::Field* fieldFor(const wchar_t* section, const wchar_t* key) {
    for (const auto& field : preferences::fields())
        if (field.section == section && field.key == key) return &field;
    return nullptr;
}
// `file` is theme.ini (or a flat .ini), `folder` the pack folder (empty for a flat file).
inline Pack load(const fs::path& file, const fs::path& folder, bool user) {
    Pack pack;
    pack.user = user;
    pack.folder = folder;
    pack.id = lower(folder.empty() ? file.stem().wstring() : folder.filename().wstring());
    pack.name = folder.empty() ? file.stem().wstring() : folder.filename().wstring();
    bool tooBig = false;
    auto bytes = readBytes(file, MaxIniBytes, &tooBig);
    if (tooBig) { pack.problem = L"theme.ini is larger than 64 KB"; return pack; }
    if (bytes.empty()) { pack.problem = L"theme.ini is empty or unreadable"; return pack; }
    auto ini = parse(decode(bytes));
    auto get = [&](const wchar_t* section, const wchar_t* key) -> std::wstring {
        auto s = ini.find(section);
        if (s == ini.end()) return L"";
        auto k = s->second.find(lower(key));
        return k == s->second.end() ? L"" : k->second;
    };
    auto limited = [](std::wstring text, size_t length) { return text.size() > length ? text.substr(0, length) : text; };
    if (auto name = get(L"theme", L"name"); !name.empty()) pack.name = limited(name, 60);
    pack.author = limited(get(L"theme", L"author"), 60);
    pack.description = limited(get(L"theme", L"description"), 160);
    pack.nameRu = limited(get(L"theme", L"name.ru"), 60);
    pack.descriptionRu = limited(get(L"theme", L"description.ru"), 160);
    if (!folder.empty()) {
        auto picture = folder / L"preview.png";
        if (fileSizeAtMost(picture, MaxPreviewBytes)) pack.preview = picture;
    }
    pack.format = get(L"theme", L"format") == L"2" ? 2 : 1;
    pack.version = limited(get(L"theme", L"version"), 20);
    pack.license = limited(get(L"theme", L"license"), 60);
    for (const auto& tag : splitOrder(limited(get(L"theme", L"tags"), 200)))
        if (pack.tags.size() < 12) pack.tags.push_back(limited(tag, 24));
    if (auto needs = get(L"theme", L"requires"); !needs.empty() && !versionAtLeast(product::Version, needs)) {
        pack.problem = L"needs NotNow " + limited(needs, 20) + L" or newer";
        return pack;
    }
    // Where a key of the settings is found in this file: v2 has its own sections (v2Keys), v1 the INI's.
    auto find = [&](const wchar_t* section, const wchar_t* key) -> std::wstring {
        if (pack.format == 1) return get(section, key);
        for (const auto& name : v2Keys())
            if (!wcscmp(name.iniSection, section) && !wcscmp(name.iniKey, key)) return get(name.section, name.key);
        return L"";
    };
    bool colours = false, wallpapers = false;
    uintmax_t pictures = 0;
    for (const auto& [section, key] : allowedKeys()) {
        auto value = find(section, key);
        if (value.empty()) continue;
        const auto* field = fieldFor(section, key);
        if (std::wstring(section) == L"wallpapers" && std::wstring(key) != L"fit") { // default and the pictures of desktops 1..9
            if (folder.empty() || !plainRelative(value) || !pictureName(value)) { pack.problem = L"the wallpaper must be a .jpg, .png or .bmp file inside the theme folder"; continue; }
            auto picture = folder / value;
            if (!fileSizeAtMost(picture, MaxWallpaperBytes)) { pack.problem = L"the wallpaper file is missing or larger than 64 MB"; continue; }
            std::error_code error;
            if ((pictures += fs::file_size(picture, error)) > MaxPicturesBytes) { pack.problem = L"the pictures of the theme are larger than 256 MB together"; continue; }
            pack.changes.push_back({section, key, picture.wstring()});
            wallpapers = true;
            continue;
        }
        if (std::wstring(key) == L"panelLogoImage") { // a picture of the pack replaces the logo diamond; the user's own panel-logo.png stays on disk
            if (folder.empty() || !plainRelative(value) || !pictureName(value)) { pack.problem = L"the logo must be a .png, .jpg or .bmp file inside the theme folder"; continue; }
            auto picture = folder / value;
            if (!fileSizeAtMost(picture, MaxLogoBytes)) { pack.problem = L"the logo file is missing or larger than 2 MB"; continue; }
            pack.changes.push_back({section, key, picture.wstring()});
            pack.changes.push_back({L"appearance", L"panelLogoIcon", L"1"});
            continue;
        }
        if (std::wstring(key) == L"panelLogoIcon" && !find(L"appearance", L"panelLogoImage").empty()) continue; // set with the picture above
        if (!field || !(preferences::valid(*field, value) || (std::wstring(key) == L"palette" && value == L"custom"))) { pack.problem = std::wstring(L"invalid value: ") + key; continue; }
        if (std::wstring(key) == L"panelOrder" && (value = withoutWidgets(value)).empty()) continue; // the tray widgets on the bar are the user's
        if (std::wstring(key) == L"panelZones") value = coreZones(value);
        std::wstring name = key;
        if (std::wstring(section) == L"appearance" && (name == L"background" || name == L"foreground" || name == L"accent" || name == L"muted"))
            colours = true; // the four base colours need palette=custom; danger, warning and the frame colours keep the palette
        pack.changes.push_back({section, field->key, value});
    }
    // A theme's wallpaper is one whole: the desktops it does not give a picture lose the user's own one (else they would hide it).
    if (wallpapers)
        for (const auto& [section, key] : allowedKeys())
            if (std::wstring(section) == L"wallpapers" && std::wstring(key) != L"fit" && pack.value(section, key).empty())
                pack.changes.push_back({section, key, L""});
    // Colours only make sense with the palette that takes them as written.
    bool hasPalette = false;
    for (const auto& change : pack.changes) hasPalette |= change.key == L"palette";
    if (colours && !hasPalette) pack.changes.insert(pack.changes.begin(), {L"appearance", L"palette", L"custom"});
    if (pack.changes.empty() && pack.problem.empty()) pack.problem = L"the theme sets nothing";
    return pack;
}
inline std::vector<Pack> scan(const std::vector<std::pair<fs::path, bool>>& roots) {
    std::vector<Pack> packs;
    std::error_code error;
    for (const auto& [root, user] : roots) {
        if (!fs::is_directory(root, error)) continue;
        std::vector<Pack> found;
        for (fs::directory_iterator it(root, error), end; !error && it != end && found.size() < MaxPacks; it.increment(error)) {
            if (it->is_directory(error)) {
                if (fs::is_regular_file(it->path() / L"theme.ini", error)) found.push_back(load(it->path() / L"theme.ini", it->path(), user));
            } else if (it->is_regular_file(error) && lower(it->path().extension().wstring()) == L".ini")
                found.push_back(load(it->path(), {}, user));
        }
        for (auto& pack : found) {
            auto same = std::find_if(packs.begin(), packs.end(), [&](const Pack& other) { return other.id == pack.id; });
            if (same != packs.end()) *same = std::move(pack); // a user pack replaces the shipped one of the same name
            else if (packs.size() < MaxPacks) packs.push_back(std::move(pack));
        }
    }
    std::sort(packs.begin(), packs.end(), [](const Pack& a, const Pack& b) { return lower(a.name) < lower(b.name); });
    return packs;
}
// Everything a theme can touch, back to the program's own defaults ("Default look").
inline std::vector<Change> defaultLook() {
    std::vector<Change> changes;
    for (const auto& [section, key] : allowedKeys())
        if (const auto* field = fieldFor(section, key)) changes.push_back({section, field->key, field->fallback});
    return changes;
}
} // namespace themepack
