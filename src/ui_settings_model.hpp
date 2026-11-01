#pragma once
#include <algorithm>
#include <climits>
#include <cwctype>
#include <string>
#include <utility>
#include <vector>

namespace preferences {
enum class Kind { Toggle, Number, Choice, Text, Hotkey, Color, Indicator, Preset, Action };
struct Field {
    int group;
    std::wstring section, key, fallback;
    Kind kind;
    int low = 0, high = 0;
    std::vector<std::wstring> options;
};
// A field in this group is a valid setting (themes, reset, validation) that no settings page lists: the colour theme is picked on the Themes page.
inline constexpr int NoPage = 100;
inline constexpr int PrivacyGroup = 8; // what is kept on disk: clipboard and notification history
inline constexpr int FilesGroup = 9; // quick preview and the file actions
inline constexpr int ExperimentalGroup = 10; // unfinished features: NotNow Files instead of Explorer, glass blur, saved layouts (ordinary fields of this group)
inline const std::vector<Field>& fields() {
    static const std::vector<Field> values = {
        {NoPage, L"appearance", L"palette", L"aether", Kind::Preset, 0, 0, {L"aether", L"light", L"material", L"clarity"}},
        {ExperimentalGroup, L"applications", L"File Manager", L"explorer.exe", Kind::Choice, 0, 0, {L"explorer.exe", L"NotNowFiles.exe"}},
        {ExperimentalGroup, L"appearance", L"glass", L"0", Kind::Toggle},
        {NoPage, L"appearance", L"panelOrder", L"", Kind::Text}, // the order of the parts of the panel, set by its edit mode and carried by themes
        {0, L"appearance", L"background", L"181B24", Kind::Color},
        {0, L"appearance", L"foreground", L"C6D0F5", Kind::Color},
        {0, L"appearance", L"accent", L"8CAAEE", Kind::Color},
        {0, L"appearance", L"muted", L"8B91AD", Kind::Color},
        {0, L"appearance", L"font", L"Segoe UI", Kind::Text},
        {0, L"appearance", L"monoFont", L"", Kind::Text},
        {0, L"appearance", L"textScale", L"100", Kind::Number, 85, 130},
        {0, L"appearance", L"density", L"normal", Kind::Choice, 0, 0, {L"compact", L"normal", L"roomy"}},
        {0, L"appearance", L"danger", L"EB5C5C", Kind::Color},
        {0, L"appearance", L"warning", L"FAC24D", Kind::Color},
        {0, L"appearance", L"panelOpacity", L"88", Kind::Number, 40, 100},
        {0, L"appearance", L"panelAutoHide", L"off", Kind::Choice, 0, 0, {L"off", L"maximized", L"always"}},
        {0, L"appearance", L"popupOpacity", L"98", Kind::Number, 80, 100},
        {0, L"appearance", L"settingsOpacity", L"100", Kind::Number, 85, 100},
        {1, L"windows", L"tiling", L"1", Kind::Toggle},
        {1, L"windows", L"gap", L"10", Kind::Number, 0, 100},
        {1, L"windows", L"masterPercent", L"58", Kind::Number, 20, 80},
        {1, L"windows", L"workspaces", L"5", Kind::Number, 1, 9},
        {1, L"windows", L"layout", L"master", Kind::Choice, 0, 0, {L"master", L"grid", L"columns", L"monocle", L"smart", L"ribbon",L"groups"}},
        {1, L"windows", L"gameFloat", L"1", Kind::Toggle},
        {1, L"game", L"keepHooks", L"brave.exe;chrome.exe;msedge.exe;firefox.exe;opera.exe;vivaldi.exe;browser.exe;vlc.exe;mpv.exe;mpc-hc64.exe;mpc-hc.exe;potplayermini64.exe;potplayermini.exe;video.ui.exe;kodi.exe", Kind::Text},
        {1, L"windows", L"disableSnap", L"0", Kind::Toggle},
        {1, L"windows", L"smartMinWidth", L"320", Kind::Number, 0, 1600},
        {1, L"windows", L"smartMinHeight", L"200", Kind::Number, 0, 1200},
        {1, L"windows", L"preset", L"manual", Kind::Preset, 0, 0, {L"manual", L"comfortable", L"compact", L"spacious"}},
        {1, L"windows", L"smartInsertion", L"auto", Kind::Choice, 0, 0, {L"auto", L"horizontal", L"vertical"}},
        {1, L"windows", L"includeProcesses", L"", Kind::Text},
        {1, L"windows", L"excludeProcesses", L"", Kind::Text},
        {1, L"windows", L"activeBorder", L"1", Kind::Toggle},
        {1, L"windows", L"borderWidth", L"2", Kind::Number, 1, 4},
        {1, L"windows", L"motion", L"system", Kind::Choice, 0, 0, {L"system", L"off"}},
        {2, L"keys", L"modifier", L"win", Kind::Choice, 0, 0, {L"ctrlalt", L"win"}},
        {2, L"keys", L"launcher", L"Mod+Space", Kind::Hotkey},
        {2, L"keys", L"settings", L"Mod+S", Kind::Hotkey},
        {2, L"keys", L"quick", L"Mod+A", Kind::Hotkey},
        {2, L"keys", L"center", L"Mod+N", Kind::Hotkey},
        {2, L"keys", L"overview", L"Mod+Tab", Kind::Hotkey},
        {2, L"keys", L"clipboard", L"Mod+V", Kind::Hotkey},
        {2, L"keys", L"run", L"Mod+R", Kind::Hotkey},
        {2, L"keys", L"snip", L"Mod+Shift+S", Kind::Hotkey},
        {2, L"keys", L"snipKey", L"PrintScreen", Kind::Hotkey},
        {2, L"keys", L"files", L"Mod+E", Kind::Hotkey},
        {2, L"keys", L"terminal", L"Mod+Enter", Kind::Hotkey},
        {2, L"keys", L"tile", L"Mod+T", Kind::Hotkey},
        {2, L"keys", L"float", L"Mod+F", Kind::Hotkey},
        {2, L"keys", L"layout", L"Mod+L", Kind::Hotkey},
        {2, L"keys", L"next", L"Mod+J", Kind::Hotkey},
        {2, L"keys", L"previous", L"Mod+K", Kind::Hotkey},
        {2, L"keys", L"growMaster", L"Mod+O", Kind::Hotkey},
        {2, L"keys", L"shrinkMaster", L"Mod+I", Kind::Hotkey},
        {2, L"keys", L"emergency", L"Ctrl+Alt+Shift+Escape", Kind::Hotkey},
        {2, L"keys", L"blocked", L"Win+D;Win+M;Win+Home;Win+Ctrl+D;Win+Ctrl+Left;Win+Ctrl+Right;Win+Ctrl+F4;Win+W;Win+C;Win+G;Win+Z;Win+Q;Win+H;Win+U;Win+Period;Win+Comma", Kind::Text},
        {FilesGroup, L"peek", L"enabled", L"1", Kind::Toggle},
        {FilesGroup, L"peek", L"explorer", L"1", Kind::Toggle},
        {FilesGroup, L"keys", L"peek", L"Space", Kind::Hotkey},
        {FilesGroup, L"actions", L"explorer", L"1", Kind::Toggle},
        {FilesGroup, L"keys", L"actions", L"Mod+Shift+A", Kind::Hotkey},
        {FilesGroup, L"actions", L"explorerMenu", L"0", Kind::Toggle},
        {FilesGroup, L"actions", L"jpegQuality", L"90", Kind::Number, 1, 100},
        {FilesGroup, L"actions", L"webpQuality", L"85", Kind::Number, 1, 100},
        {FilesGroup, L"actions", L"gamePause", L"on", Kind::Choice, 0, 0, {L"on", L"off"}},
        {FilesGroup, L"actions", L"memoryMb", L"0", Kind::Number, 0, 8192},
        {2, L"keys", L"focusLeft", L"", Kind::Hotkey},
        {2, L"keys", L"focusRight", L"", Kind::Hotkey},
        {2, L"keys", L"focusUp", L"", Kind::Hotkey},
        {2, L"keys", L"focusDown", L"", Kind::Hotkey},
        {2, L"keys", L"swapLeft", L"", Kind::Hotkey},
        {2, L"keys", L"swapRight", L"", Kind::Hotkey},
        {2, L"keys", L"swapUp", L"", Kind::Hotkey},
        {2, L"keys", L"swapDown", L"", Kind::Hotkey},
        {2, L"keys", L"undoTiling", L"", Kind::Hotkey},
        {3, L"appearance", L"panelPosition", L"top", Kind::Choice, 0, 0, {L"top", L"bottom", L"left", L"right"}},
        {3, L"appearance", L"panelHeight", L"42", Kind::Number, 28, 90},
        {3, L"appearance", L"panelMargin", L"8", Kind::Number, 0, 24},
        {3, L"appearance", L"panelRadius", L"8", Kind::Number, 0, 100}, // above half the bar thickness it is a full capsule
        {3, L"appearance", L"panelLength", L"full", Kind::Choice, 0, 0, {L"full", L"content", L"percent"}},
        {3, L"appearance", L"panelLengthPercent", L"70", Kind::Number, 30, 100},
        {3, L"appearance", L"panelAlign", L"center", Kind::Choice, 0, 0, {L"start", L"center", L"end"}},
        {NoPage, L"appearance", L"panelHidden", L"", Kind::Text}, // parts of the panel that are not shown (panel edit mode), carried by themes
        {3, L"explorer", L"hideTaskbar", L"1", Kind::Toggle},
        {3, L"explorer", L"startMenu", L"0", Kind::Toggle},
        {3, L"desktop", L"own", L"0", Kind::Toggle},
        {3, L"modules", L"windows", L"1", Kind::Toggle},
        {3, L"modules", L"panel", L"1", Kind::Toggle},
        {3, L"modules", L"launcher", L"1", Kind::Toggle},
        {3, L"modules", L"tray", L"1", Kind::Toggle},
        {3, L"mouse", L"workspaceWheel", L"1", Kind::Toggle},
        {3, L"mouse", L"taskMiddleClose", L"0", Kind::Toggle},
        {3, L"mouse", L"taskClickMinimize", L"1", Kind::Toggle},
        {3, L"mouse", L"taskPreview", L"1", Kind::Toggle},
        {3, L"mouse", L"taskGroup", L"1", Kind::Toggle},
        {3, L"windows", L"dragPreview", L"1", Kind::Toggle},
        {3, L"mouse", L"taskAllSpaces", L"0", Kind::Toggle},
        {3, L"keys", L"winNumbersTasks", L"0", Kind::Toggle},
        {NoPage, L"panel", L"pinned", L"", Kind::Text}, // programs pinned to the panel (panel_pins.hpp)
        {4, L"tray", L"collapse", L"1", Kind::Toggle},
        {4, L"tray", L"takeover", L"1", Kind::Toggle},
        {4, L"tray", L"pinned", L"", Kind::Text},
        {4, L"tray", L"layout", L"", Kind::Indicator},
        {4, L"tray", L"network", L"", Kind::Indicator},
        {4, L"tray", L"sound", L"", Kind::Indicator},
        {4, L"tray", L"battery", L"", Kind::Indicator},
        {4, L"tray", L"files", L"", Kind::Indicator},
        {4, L"tray", L"quick", L"", Kind::Indicator},
        {4, L"tray", L"system", L"", Kind::Indicator},
        {4, L"media", L"mode", L"icon", Kind::Choice, 0, 0, {L"icon", L"off"}},
        {4, L"notifications", L"systemToasts", L"1", Kind::Toggle},
        {4, L"notifications", L"hideSystem", L"1", Kind::Toggle},
        {PrivacyGroup, L"notifications", L"keepHistory", L"1", Kind::Toggle},
        {4, L"quick", L"devices", L"1", Kind::Toggle},
        {4, L"snip", L"recordSound", L"1", Kind::Toggle},
        {4, L"snip", L"recordMic", L"0", Kind::Toggle},
        {4, L"quick", L"wifi", L"", Kind::Indicator},
        {4, L"quick", L"bluetooth", L"", Kind::Indicator},
        {4, L"quick", L"airplane", L"", Kind::Indicator},
        {4, L"quick", L"night", L"", Kind::Indicator},
        {4, L"quick", L"dnd", L"", Kind::Indicator},
        {4, L"quick", L"power", L"", Kind::Indicator},
        {4, L"quick", L"project", L"", Kind::Indicator},
        {4, L"quick", L"focus", L"", Kind::Indicator},
        {4, L"quick", L"keyboard", L"", Kind::Indicator},
        {5, L"launcher", L"games", L"", Kind::Text},
        {5, L"launcher", L"history", L"1", Kind::Toggle},
        {5, L"launcher", L"storeApps", L"1", Kind::Toggle},
        {5, L"launcher", L"iconShape", L"original", Kind::Choice, 0, 0, {L"original", L"round", L"square", L"custom"}},
        {5, L"launcher", L"iconRadius", L"25", Kind::Number, 0, 50},
        {5, L"launcher", L"width", L"560", Kind::Number, 420, 900},
        {5, L"launcher", L"maxResults", L"9", Kind::Number, 3, 15},
        {5, L"launcher", L"refreshSeconds", L"60", Kind::Number, 5, 3600},
        {5, L"launcher", L"fileIndex", L"1", Kind::Toggle},
        {5, L"launcher", L"fileIndexDrives", L"", Kind::Text},
        {5, L"launcher", L"fileIndexExclude", L"", Kind::Text},
        {5, L"launcher", L"calculator", L"1", Kind::Toggle},
        {5, L"launcher", L"webSearch", L"https://www.google.com/search?q=%s", Kind::Text},
        {5, L"launcher", L"fileIndexMft", L"0", Kind::Toggle},
        {5, L"launcher", L"fileContentFolders", L"", Kind::Text},
        {PrivacyGroup, L"clipboard", L"enabled", L"1", Kind::Toggle},
        {PrivacyGroup, L"clipboard", L"limit", L"50", Kind::Number, 5, 500},
        {PrivacyGroup, L"clipboard", L"days", L"30", Kind::Number, 0, 3650},
        {PrivacyGroup, L"clipboard", L"persist", L"1", Kind::Toggle},
        {0, L"ui", L"language", L"auto", Kind::Choice, 0, 0, {L"auto", L"en", L"ru"}}, // in Appearance: a page of one setting helped nobody
        {ExperimentalGroup, L"windows", L"layoutMemory", L"0", Kind::Toggle},
        {1, L"windows", L"ribbonPercent", L"45", Kind::Number, 25, 100},
        {2, L"keys", L"pin", L"Mod+P", Kind::Hotkey},
        {2, L"keys", L"scratchpad", L"Mod+Grave", Kind::Hotkey},
        {2, L"keys", L"scratchpad2", L"", Kind::Hotkey},
        {2, L"keys", L"scratchpad3", L"", Kind::Hotkey},
        {1, L"windows", L"motionLimit", L"64", Kind::Number, 0, 128},
        {0, L"wallpapers", L"default", L"", Kind::Text},
        {0, L"wallpapers", L"fit", L"fill", Kind::Choice, 0, 0, {L"fill", L"fit", L"stretch", L"center"}},
        {0, L"wallpapers", L"liveWallpaper", L"below", Kind::Choice, 0, 0, {L"below", L"off"}},
        {0, L"wallpapers", L"livePause", L"auto", Kind::Choice, 0, 0, {L"auto", L"off"}},
        {0, L"wallpapers", L"1", L"", Kind::Text},
        {0, L"wallpapers", L"2", L"", Kind::Text},
        {0, L"wallpapers", L"3", L"", Kind::Text},
        {0, L"wallpapers", L"4", L"", Kind::Text},
        {0, L"wallpapers", L"5", L"", Kind::Text},
        {0, L"wallpapers", L"6", L"", Kind::Text},
        {0, L"wallpapers", L"7", L"", Kind::Text},
        {0, L"wallpapers", L"8", L"", Kind::Text},
        {0, L"wallpapers", L"9", L"", Kind::Text},
        {FilesGroup, L"actions", L"convert.png", L"normal", Kind::Choice, 0, 0, {L"normal", L"favorite", L"hidden"}},
        {FilesGroup, L"actions", L"convert.jpeg", L"normal", Kind::Choice, 0, 0, {L"normal", L"favorite", L"hidden"}},
        {FilesGroup, L"actions", L"convert.webp", L"normal", Kind::Choice, 0, 0, {L"normal", L"favorite", L"hidden"}},
        {FilesGroup, L"actions", L"convert.bmp", L"normal", Kind::Choice, 0, 0, {L"normal", L"favorite", L"hidden"}},
        {FilesGroup, L"actions", L"convert.tiff", L"normal", Kind::Choice, 0, 0, {L"normal", L"favorite", L"hidden"}},
        {FilesGroup, L"actions", L"compress", L"normal", Kind::Choice, 0, 0, {L"normal", L"favorite", L"hidden"}},
        {FilesGroup, L"actions", L"resize", L"normal", Kind::Choice, 0, 0, {L"normal", L"favorite", L"hidden"}},
        {FilesGroup, L"actions", L"rename", L"normal", Kind::Choice, 0, 0, {L"normal", L"favorite", L"hidden"}}
    };
    return values;
}
// Text fields that hold a list: the settings page shows them as chips (the INI keeps the separator).
inline wchar_t listSeparator(const Field& field) {
    if (field.section == L"tray" && field.key == L"pinned") return L',';
    if ((field.section == L"windows" && (field.key == L"includeProcesses" || field.key == L"excludeProcesses")) ||
        (field.section == L"launcher" && (field.key == L"ai" || field.key == L"games" || field.key == L"fileIndexDrives" || field.key == L"fileIndexExclude" || field.key == L"fileContentFolders")))
        return L';';
    return 0;
}
inline constexpr int RulesGroup = 6; // the window rules page: rows are built by the page, not listed in fields()
inline constexpr int ThemesGroup = 7; // the theme gallery: rows are built by the page from the theme packs on disk (theme_pack.hpp)
inline constexpr int AboutGroup = 11; // the About page: version, language, licenses; rows are built by the page too
inline std::vector<std::wstring> listItems(const std::wstring& text, wchar_t separator) {
    std::vector<std::wstring> items;
    for (size_t p = 0; p <= text.size();) {
        auto e = text.find(separator, p);
        auto item = text.substr(p, e == std::wstring::npos ? e : e - p);
        while (!item.empty() && iswspace(item.front())) item.erase(item.begin());
        while (!item.empty() && iswspace(item.back())) item.pop_back();
        if (!item.empty()) items.push_back(item);
        if (e == std::wstring::npos) break;
        p = e + 1;
    }
    return items;
}
inline bool integer(const std::wstring& value, int low, int high) {
    if (value.empty()) return false;
    int result = 0;
    for (auto character : value) {
        if (character < L'0' || character > L'9' || result > (INT_MAX - (character - L'0')) / 10) return false;
        result = result * 10 + character - L'0';
    }
    return result >= low && result <= high;
}
// "logo,spaces,tasks,mode,tray,clock" in any order, each part at most once (panel_layout.hpp reads it; empty = the default order).
inline bool panelOrderValid(const std::wstring& value) {
    static const wchar_t* names[] = {L"logo", L"spaces", L"tasks", L"mode", L"tray", L"clock"};
    bool seen[6]{};
    size_t from = 0;
    while (from <= value.size() && !value.empty()) {
        size_t to = value.find(L',', from);
        if (to == std::wstring::npos) to = value.size();
        auto word = value.substr(from, to - from);
        int found = -1;
        for (int i = 0; i < 6; ++i)
            if (word == names[i]) found = i;
        if (found < 0 || seen[found]) return false;
        seen[found] = true;
        from = to + 1;
    }
    return true;
}
inline bool valid(const Field& field, const std::wstring& value) {
    if (field.section == L"appearance" && (field.key == L"panelOrder" || field.key == L"panelHidden") && !panelOrderValid(value)) return false;
    if (value.size() > 4095 || value.find_first_of(L"\r\n") != std::wstring::npos ||
        value.find(L'\0') != std::wstring::npos) return false;
    if (field.section == L"modules" && (field.key == L"launcher" || field.key == L"panel") && value != L"1") return false;
    if (field.kind == Kind::Action) return false;
    if (field.kind == Kind::Number) return integer(value, field.low, field.high);
    if (field.kind == Kind::Toggle) return value == L"0" || value == L"1";
    if (field.kind == Kind::Color)
        return value.size() == 6 && std::all_of(value.begin(), value.end(), [](auto character) {
            return (character >= L'0' && character <= L'9') || (character >= L'a' && character <= L'f') ||
                   (character >= L'A' && character <= L'F');
        });
    if (field.kind == Kind::Choice || field.kind == Kind::Preset)
        return std::find(field.options.begin(), field.options.end(), value) != field.options.end();
    if (field.kind == Kind::Hotkey && value.empty()) return field.fallback.empty();
    if (field.key == L"font" && value.empty()) return false;
    if (field.section == L"launcher" && field.key == L"webSearch")
        return value.rfind(L"https://", 0) == 0 && value.find(L"%s") != std::wstring::npos;
    return true;
}
struct TilingPreset {
    int gap, width, height;
};
inline TilingPreset tilingPreset(const std::wstring& value) {
    if (value == L"compact") return {6, 240, 160};
    if (value == L"spacious") return {16, 480, 300};
    return {10, 320, 200};
}
// Keys a theme sets besides its colours when it is picked in the settings (the user can change each one afterwards).
// `clarity` is a thin menu bar along the top edge, flat (glass would force 8 px corners on every card) and Segoe UI Variable.
inline std::vector<std::pair<std::wstring, std::wstring>> themeBundle(const std::wstring& palette) {
    if (palette != L"clarity") return {};
    return {{L"panelPosition", L"top"}, {L"panelHeight", L"32"}, {L"panelMargin", L"0"}, {L"panelRadius", L"0"},
            {L"panelOpacity", L"82"}, {L"popupOpacity", L"97"}, {L"glass", L"0"}, {L"font", L"Segoe UI Variable Text"}};
}
inline std::vector<std::wstring> indicators(const std::wstring& text) {
    std::vector<std::wstring> values;
    size_t begin = 0;
    while (begin < text.size()) {
        auto end = text.find(L',', begin);
        auto value = text.substr(begin, end == std::wstring::npos ? end : end - begin);
        while (!value.empty() && iswspace(value.front())) value.erase(value.begin());
        while (!value.empty() && iswspace(value.back())) value.pop_back();
        for (auto& character : value) character = (wchar_t)towlower(character);
        if (!value.empty() && std::find(values.begin(), values.end(), value) == values.end()) values.push_back(value);
        if (end == std::wstring::npos) break;
        begin = end + 1;
    }
    return values;
}
inline std::wstring join(const std::vector<std::wstring>& values) {
    std::wstring text;
    for (auto& value : values) {
        if (!text.empty()) text += L",";
        text += value;
    }
    return text;
}
// Indicator rows of the section "quick" are the tiles of quick settings; they keep their own list ([quick] tiles=, a missing key = all).
inline const wchar_t* QuickTilesAll = L"wifi,bluetooth,airplane,night,dnd,power,project,focus,keyboard";
inline bool quickTile(const Field& field) { return field.kind == Kind::Indicator && field.section == L"quick"; }
inline std::wstring toggleIndicator(const std::wstring& text, const std::wstring& name) {
    auto values = indicators(text);
    auto found = std::find(values.begin(), values.end(), name);
    if (found == values.end()) values.push_back(name);
    else values.erase(found);
    return join(values);
}
inline std::wstring moveIndicator(const std::wstring& text, const std::wstring& name, int direction) {
    auto values = indicators(text);
    auto found = std::find(values.begin(), values.end(), name);
    if (found == values.end()) return join(values);
    int index = (int)(found - values.begin()), next = index + direction;
    if (next >= 0 && next < (int)values.size()) std::swap(values[index], values[next]);
    return join(values);
}
}
