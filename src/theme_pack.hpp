#pragma once
// Theme packs: a theme is data only (colours, a few panel looks, one wallpaper), never code.
//   <themes folder>\<name>\theme.ini   the theme            (a folder = one pack)
//   <themes folder>\<name>\preview.png optional picture shown in the gallery (at most 2 MB, 4096 px)
//   <themes folder>\<name>\<picture>   the wallpaper named by `[wallpapers] default=<file in this folder>`
//   <themes folder>\<name>.ini         a flat file with colours only (the first, plain form: config\themes\*.ini)
// theme.ini:
//   [theme]       name=, author=, description=, name.ru=, description.ru=   (shown in the gallery; the folder name stands in for a missing name)
//   [appearance]  palette= background= foreground= accent= muted= font= panelOpacity= popupOpacity= panelHeight= panelMargin=
//                 panelRadius= panelPosition= glass= panelOrder=logo,spaces,tasks,mode,tray,clock (any order of the six parts) panelHidden=<parts not shown> panelLength=full|content|percent panelLengthPercent= panelAlign=start|center|end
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
#include "wallpaper_art.hpp"
namespace themepack {
namespace fs = std::filesystem;
struct Change {
    std::wstring section, key, value;
};
struct Pack {
    std::wstring id, name, author, description, nameRu, descriptionRu; // `name.ru=` and `description.ru=` of [theme]: shown instead when the UI is Russian
    const std::wstring& shownName(bool russian) const { return russian && !nameRu.empty() ? nameRu : name; }
    const std::wstring& shownDescription(bool russian) const { return russian && !descriptionRu.empty() ? descriptionRu : description; }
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
inline constexpr size_t MaxIniBytes = 64 * 1024, MaxPacks = 200, MaxPreviewBytes = 2 * 1024 * 1024, MaxWallpaperBytes = 64u * 1024 * 1024;
// The keys a theme may set: section, key (spelled as the settings spell them).
inline const std::vector<std::pair<const wchar_t*, const wchar_t*>>& allowedKeys() {
    static const std::vector<std::pair<const wchar_t*, const wchar_t*>> keys = {
        {L"appearance", L"palette"},      {L"appearance", L"background"},   {L"appearance", L"foreground"}, {L"appearance", L"accent"},
        {L"appearance", L"muted"},        {L"appearance", L"font"},         {L"appearance", L"panelOpacity"}, {L"appearance", L"popupOpacity"},
        {L"appearance", L"panelHeight"},  {L"appearance", L"panelMargin"},  {L"appearance", L"panelRadius"}, {L"appearance", L"panelPosition"},
        {L"appearance", L"glass"},        {L"appearance", L"danger"},       {L"appearance", L"warning"},      {L"appearance", L"monoFont"},
        {L"appearance", L"textScale"},    {L"appearance", L"density"},      {L"appearance", L"panelOrder"},   {L"appearance", L"panelHidden"}, {L"appearance", L"panelLength"},
        {L"appearance", L"panelLengthPercent"}, {L"appearance", L"panelAlign"}, {L"wallpapers", L"default"},
        {L"wallpapers", L"fit"},          {L"windows", L"corners"},        {L"windows", L"inactiveOpacity"}, {L"windows", L"gap"}};
    return keys;
}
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
inline bool artSpec(const std::wstring& value) { // `art:<style>:<seed>`
    wallart::Style style;
    std::uint32_t seed = 0;
    return wallart::parseSpec(value, style, seed);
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
    bool colours = false;
    for (const auto& [section, key] : allowedKeys()) {
        auto value = get(section, key);
        if (value.empty()) continue;
        const auto* field = fieldFor(section, key);
        if (std::wstring(section) == L"wallpapers" && std::wstring(key) == L"default") {
            if (artSpec(value)) { // a wallpaper NotNow draws itself in the theme's colours (wallpaper_art.hpp): no file needed
                pack.changes.push_back({section, key, value});
                continue;
            }
            if (folder.empty() || !plainRelative(value) || !pictureName(value)) { pack.problem = L"the wallpaper must be a .jpg, .png or .bmp file inside the theme folder"; continue; }
            auto picture = folder / value;
            if (!fileSizeAtMost(picture, MaxWallpaperBytes)) { pack.problem = L"the wallpaper file is missing or larger than 64 MB"; continue; }
            pack.changes.push_back({section, key, picture.wstring()});
            continue;
        }
        if (!field || !(preferences::valid(*field, value) || (std::wstring(key) == L"palette" && value == L"custom"))) { pack.problem = std::wstring(L"invalid value: ") + key; continue; }
        if (field->kind == preferences::Kind::Color && std::wstring(key) != L"danger" && std::wstring(key) != L"warning") colours = true; // danger/warning alone keep the palette
        pack.changes.push_back({section, field->key, value});
    }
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
