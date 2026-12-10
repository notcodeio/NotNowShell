#pragma once
// "Any picture becomes a theme" (pywal / wallust). The current wallpaper, or a picture the user picks,
// is decoded with Windows Imaging Component, quantised by palettegen, and saved as an ordinary theme
// pack (`themes\from-wallpaper` next to the INI) so it can be opened and edited like any other theme.
// With `[appearance] wallpaperTheme=1` the core rebuilds that pack when the wallpaper file changes.
// The check is the one wallpaper_seed already does (path, write time, size): cheap, and the decode
// runs only when that key changes. `[appearance] wallpaperThemeScheme` is auto, dark or light.
//
// The pack and the INI carry the same colours. Panel, launcher and notifications read the theme
// colours; clearing the panel's own colours (unless "themes keep my panel" is on) makes the bar follow.
// The window frame gets the two border colours. `accentFrom=theme` so the single wallpaper hue does
// not replace the palette.
#include "palette_gen.hpp"
#include "wallpaper_seed.hpp"
#include "config_transaction.hpp"
#include <algorithm>
#include <string>
#include <vector>
namespace wallpapertheme {
inline constexpr const wchar_t* PackId = L"from-wallpaper";
inline std::wstring parentOf(const std::wstring& file) {
    auto slash = file.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : file.substr(0, slash);
}
inline std::wstring packFolder(const wchar_t* config) {
    auto root = parentOf(config ? config : L"");
    return (root.empty() ? std::wstring(L"themes") : root + L"\\themes") + L"\\from-wallpaper";
}
// What `follow` compares. The scheme is part of it, so switching light/dark rebuilds the theme.
inline std::wstring stamp(const wchar_t* config) {
    auto scheme = palettegen::schemeName(palettegen::schemeOf(ini(config, L"appearance", L"wallpaperThemeScheme", L"auto")));
    return wallpaperseed::keyFor(wallpaperseed::currentPath()) + L"|" + scheme;
}
inline std::string utf8(const std::wstring& text) {
    if (text.empty()) return {};
    int length = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    std::string out((size_t)std::max(length, 0), '\0');
    if (length > 0) WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), out.data(), length, nullptr, nullptr);
    return out;
}
inline std::string packText(const palettegen::Result& theme) {
    auto line = [](const char* key, const std::wstring& value) { return std::string(key) + "=" + utf8(value) + "\n"; };
    std::string text = "[theme]\nformat=2\nname=From wallpaper\nname.ru=Из обоев\nauthor=NotNow\n";
    text += "description=Colours from a picture. You can edit this theme. A new wallpaper replaces it while following is on.\n";
    text += "description.ru=Цвета с картинки. Тему можно править. Новые обои заменят её, пока включено следование за обоями.\n";
    text += "tags=wallpaper,generated\nversion=1\n\n[colors]\n";
    text += line("palette", L"custom");
    text += line("background", palettegen::hex(theme.background));
    text += line("foreground", palettegen::hex(theme.foreground));
    text += line("accent", palettegen::hex(theme.accent));
    text += line("muted", palettegen::hex(theme.muted));
    text += line("danger", palettegen::hex(theme.danger));
    text += line("warning", palettegen::hex(theme.warning));
    text += "accentFrom=theme\n\n[windows]\nborder=1\n";
    text += line("borderColor", palettegen::hex(theme.border));
    text += line("borderColor2", palettegen::hex(theme.border2));
    return text;
}
// Writes `<folder>\theme.ini`, replacing a previous generation. Other files in the folder (a preview) stay.
inline bool savePack(const std::wstring& folder, const palettegen::Result& theme) {
    if (!theme.ok || folder.empty()) return false;
    auto root = parentOf(folder);
    if (!root.empty()) CreateDirectoryW(root.c_str(), nullptr);
    CreateDirectoryW(folder.c_str(), nullptr);
    auto text = packText(theme);
    auto file = folder + L"\\theme.ini";
    HANDLE handle = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = WriteFile(handle, text.data(), (DWORD)text.size(), &written, nullptr) && written == text.size();
    CloseHandle(handle);
    if (!ok) DeleteFileW(file.c_str());
    return ok;
}
inline palettegen::Result fromPixels(const uint32_t* bgra, int w, int h, palettegen::Scheme scheme) {
    return palettegen::fromPixels(bgra, w, h, scheme);
}
// Decodes `path` with WIC at the same 128x72 the wallpaper hue already uses. COM is initialised only
// when this thread had none: a window that already called CoInitialize is left initialised.
inline palettegen::Result fromFile(const std::wstring& path, palettegen::Scheme scheme) {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool owned = hr == S_OK;
    std::vector<uint32_t> pixels;
    bool read = wallpaperseed::readPixels(path, pixels);
    if (owned) CoUninitialize();
    if (!read) return {};
    return palettegen::fromPixels(pixels.data(), 128, 72, scheme);
}
// One transaction: the colour keys, and `stamp` so the next poll knows this picture was applied.
// True when the file was replaced. The profile cache is flushed so the rest of this process reads
// the new colours (the same flush a reload does after a settings write).
inline bool writeTheme(const wchar_t* config, const palettegen::Result& theme, const std::wstring& stamp) {
    if (!config || !theme.ok) return false;
    ConfigTransaction transaction(config);
    if (!transaction.begin()) return false;
    bool keepPanel = ini(config, L"appearance", L"themeKeepPanel", L"0") == L"1";
    for (const auto& item : palettegen::assignments(theme, keepPanel))
        if (!transaction.write(item.section, item.key, item.value)) return false;
    if (!transaction.write(L"appearance", L"wallpaperThemeKey", stamp)) return false;
    if (!transaction.commit()) return false;
    WritePrivateProfileStringW(nullptr, nullptr, nullptr, config);
    return true;
}
// On when the user asked the theme to follow the desktop picture. Rebuilds the pack and the colours
// when the picture or the light/dark choice changed. False when nothing was written. A desktop with
// no picture file is remembered too, so the poll does not decode "nothing" every time.
inline bool follow(const wchar_t* config) {
    if (!config || !*config) return false;
    auto stored = ini(config, L"appearance", L"wallpaperThemeKey", L"");
    if (ini(config, L"appearance", L"wallpaperTheme", L"0") != L"1") {
        if (stored.empty()) return false;
        writeConfigValue(config, L"appearance", L"wallpaperThemeKey", nullptr);
        return false;
    }
    auto now = stamp(config);
    if (now == stored) return false;
    auto scheme = palettegen::schemeOf(ini(config, L"appearance", L"wallpaperThemeScheme", L"auto"));
    auto path = wallpaperseed::currentPath();
    palettegen::Result theme;
    if (!path.empty()) theme = fromFile(path, scheme);
    if (!theme.ok) {
        writeConfigValue(config, L"appearance", L"wallpaperThemeKey", now.c_str());
        return false;
    }
    savePack(packFolder(config), theme); // the editable copy; the INI is what the shell paints
    return writeTheme(config, theme, now);
}
} // namespace wallpapertheme
