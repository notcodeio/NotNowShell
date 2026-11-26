#pragma once
#include <algorithm>
#include <climits>
#include <initializer_list>
#include <cwctype>
#include <string>
#include <utility>
#include <vector>
#include "panel_spaces.hpp"
#include "clock_format.hpp"

namespace preferences {
enum class Kind { Toggle, Number, Choice, Text, Hotkey, Color, Indicator, Preset, Action, Font };
// Kinds that open a list to pick from (the options of a Font field are the installed fonts, asked when the list opens).
inline bool listed(Kind kind) { return kind == Kind::Choice || kind == Kind::Preset || kind == Kind::Font; }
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
inline constexpr int FilesGroup = 9; // quick preview
inline constexpr int ExperimentalGroup = 10; // unfinished features: saved layouts (ordinary fields of this group)
inline constexpr int SnipGroup = 12;     // screenshots and screen recording (NotNowSnip.exe)
inline constexpr int AdvancedGroup = 13; // settings an ordinary user never needs (4.11.2026, owner: the other pages stay short)
// Rows of a page follow this list. Order inside a page: what people change most first (4.11.2026 review).
inline const std::vector<Field>& fields() {
    static const std::vector<Field> values = {
        {NoPage, L"appearance", L"palette", L"aether", Kind::Preset, 0, 0, {L"aether", L"light", L"material", L"clarity"}},
        {NoPage, L"appearance", L"panelOrder", L"", Kind::Text}, // the order of the parts of the panel, set by its edit mode and carried by themes
        {NoPage, L"appearance", L"panelLogoPos", L"0", Kind::Number, 0, 100}, // where the logo's picture and word sit in its field, 0 left .. 100 right (dragged in panel edit mode)
        {NoPage, L"appearance", L"panelLogoAlign", L"left", Kind::Choice, 0, 0, {L"left", L"center", L"right"}}, // the first form of the same setting (read when panelLogoPos is absent)
        {NoPage, L"appearance", L"panelLogoIcon", L"0", Kind::Toggle}, // 1: panel-logo.png beside the INI replaces the diamond
        {NoPage, L"appearance", L"panelLogoText", L"NOTNOW", Kind::Text}, // the word beside the logo diamond, typed on the bar in edit mode (at most 14 characters)
        {NoPage, L"appearance", L"panelZones", L"", Kind::Text}, // the zone (l, c, r) of each part of the panel, set by its edit mode and carried by themes
        {NoPage, L"appearance", L"panelPads", L"", Kind::Text}, // free places of the parts inside their zones: "<zones>:<dp>,..." (panel::parsePads), set by the panel's edit mode; dropped when panelZones changes
        {NoPage, L"appearance", L"panelHidden", L"", Kind::Text}, // parts of the panel that are not shown (panel edit mode), carried by themes
        {NoPage, L"appearance", L"panelIslands", L"0", Kind::Toggle}, // 1: the bar is drawn as floating plates (panel edit mode), carried by themes
        {NoPage, L"appearance", L"panelLogoImage", L"", Kind::Text}, // a theme's own logo picture (a file of the pack; with panelLogoIcon=1 it is shown instead of panel-logo.png)
        {NoPage, L"appearance", L"themeKeepPanel", L"0", Kind::Toggle}, // the locks of the theme gallery: themes leave the user's panel or fonts alone (theme_pack.hpp lockOf)
        {NoPage, L"appearance", L"themeKeepFont", L"0", Kind::Toggle},
        {NoPage, L"panel", L"pinned", L"", Kind::Text}, // programs pinned to the panel (panel_pins.hpp)
        // The colours are edited in the theme editor (Themes > Create your own theme), which finds them here.
        {NoPage, L"appearance", L"background", L"181B24", Kind::Color},
        {NoPage, L"appearance", L"foreground", L"C6D0F5", Kind::Color},
        {NoPage, L"appearance", L"accent", L"8CAAEE", Kind::Color},
        {NoPage, L"appearance", L"muted", L"8B91AD", Kind::Color},
        {NoPage, L"appearance", L"danger", L"EB5C5C", Kind::Color},
        {NoPage, L"appearance", L"warning", L"FAC24D", Kind::Color},
        // Valid keys that need no row: the panel and the launcher cannot be switched off, Mod+R only opens the launcher.
        {NoPage, L"modules", L"panel", L"1", Kind::Toggle},
        {NoPage, L"modules", L"launcher", L"1", Kind::Toggle},
        {NoPage, L"keys", L"run", L"Mod+R", Kind::Hotkey},
        // The mode Windows had before a theme changed it ("apps,system", windows_mode.hpp); never carried by a theme.
        {NoPage, L"appearance", L"windowsModeBefore", L"", Kind::Text},
        {NoPage, L"appearance", L"windowsModeSet", L"", Kind::Text}, // the mode the last theme gave Windows (apps,system): rememberWindowsMode
        // ---- Appearance
        // The user's own switch, not a key of any theme pack: a theme then also sets Windows' dark or light mode.
        {0, L"appearance", L"themeWindowsMode", L"0", Kind::Toggle},
        {0, L"ui", L"language", L"auto", Kind::Choice, 0, 0, {L"auto", L"en", L"ru", L"uk", L"de", L"fr", L"es", L"pt-BR", L"it", L"pl", L"tr", L"nl", L"sv", L"cs", L"hu", L"ro", L"id", L"vi", L"zh-CN", L"zh-TW", L"ja", L"ko"}},
        {0, L"appearance", L"font", L"Segoe UI", Kind::Font},
        {0, L"appearance", L"textScale", L"100", Kind::Number, 85, 130},
        {0, L"appearance", L"density", L"normal", Kind::Choice, 0, 0, {L"compact", L"normal", L"roomy"}},
        {0, L"wallpapers", L"livePause", L"auto", Kind::Choice, 0, 0, {L"auto", L"off"}},
        {0, L"appearance", L"popupOpacity", L"98", Kind::Number, 80, 100},
        {0, L"appearance", L"settingsOpacity", L"100", Kind::Number, 85, 100},
        {0, L"appearance", L"accentFrom", L"theme", Kind::Choice, 0, 0, {L"theme", L"wallpaper"}}, // the accent from the wallpaper with any palette (skin::wallpaperAccent)
        {0, L"appearance", L"cornerRadius", L"8", Kind::Number, 0, 16}, // corners of cards, buttons, menus and our windows (ui::radius::use)
        // ---- Windows and tiling (tiling and gap stay the first two rows: tests/integration.cpp walks to the gap)
        {1, L"windows", L"tiling", L"1", Kind::Toggle},
        {1, L"windows", L"gap", L"10", Kind::Number, 0, 100},
        {1, L"windows", L"layout", L"master", Kind::Choice, 0, 0, {L"master", L"grid", L"columns", L"monocle", L"smart", L"ribbon",L"groups"}},
        {NoPage, L"windows", L"preset", L"manual", Kind::Preset, 0, 0, {L"manual", L"comfortable", L"compact", L"spacious"}}, // off the page (R7, 11.11.2026): a preset also picks the smart layout
        {1, L"windows", L"masterPercent", L"58", Kind::Number, 20, 80},
        {1, L"windows", L"workspaces", L"5", Kind::Number, 1, 9},
        {1, L"windows", L"activeBorder", L"0", Kind::Toggle},
        {1, L"windows", L"borderWidth", L"2", Kind::Number, 1, 4},
        {1, L"windows", L"borderColor", L"", Kind::Color},  // the frame of the window in front; empty = the accent (frame_style.hpp)
        {1, L"windows", L"borderColor2", L"", Kind::Color}, // set: a gradient from borderColor to this one
        {1, L"windows", L"borderAngle", L"45", Kind::Number, 0, 359},
        {1, L"windows", L"corners", L"system", Kind::Choice, 0, 0, {L"system", L"round", L"small", L"square"}},
        {1, L"windows", L"inactiveOpacity", L"100", Kind::Number, 50, 100},
        {1, L"windows", L"motion", L"system", Kind::Choice, 0, 0, {L"system", L"off"}},
        {1, L"windows", L"motionStyle", L"smooth", Kind::Choice, 0, 0, {L"smooth", L"spring", L"snap"}}, // motion::parseTileStyle
        {1, L"windows", L"appearMotion", L"grow", Kind::Choice, 0, 0, {L"grow", L"none"}},                // a new window grows out of its tile
        {1, L"windows", L"switchMotion", L"fade", Kind::Choice, 0, 0, {L"fade", L"slide"}},               // the old workspace fades or slides away
        {1, L"windows", L"layoutRules", L"", Kind::Text},                                                  // "4:grid;7:columns": the layout follows the number of windows (layout::parseRules)
        {1, L"windows", L"mouseFollowsFocus", L"0", Kind::Toggle},                                         // the pointer follows a focus shortcut into the window
        {1, L"appearance", L"motionSpeed", L"normal", Kind::Choice, 0, 0, {L"calm", L"normal", L"snappy"}}, // motion::useSpeed
        {1, L"windows", L"dragPreview", L"1", Kind::Toggle},
        {1, L"windows", L"gameFloat", L"1", Kind::Toggle},
        {1, L"windows", L"autoMinimizeGames", L"0", Kind::Toggle}, // off: games behave as in Windows (owner, 11.11.2026)
        // ---- Keys
        // win first: the recommended default (owner, 10.11.2026); it takes the Win key from Windows with a keyboard hook.
        {2, L"keys", L"modifier", L"win", Kind::Choice, 0, 0, {L"win", L"winctrlalt", L"ctrlalt"}},
        {2, L"keys", L"launcher", L"Mod+Space", Kind::Hotkey},
        {2, L"keys", L"settings", L"Mod+S", Kind::Hotkey},
        {2, L"keys", L"quick", L"Mod+A", Kind::Hotkey},
        {2, L"keys", L"center", L"Mod+N", Kind::Hotkey},
        {2, L"keys", L"overview", L"Mod+Tab", Kind::Hotkey},
        {2, L"keys", L"files", L"Mod+E", Kind::Hotkey},
        {2, L"keys", L"terminal", L"Mod+Enter", Kind::Hotkey},
        {2, L"keys", L"clipboard", L"Mod+V", Kind::Hotkey},
        {2, L"keys", L"trayDrawer", L"Mod+B", Kind::Hotkey}, // the drawer of hidden tray icons from the keyboard (tray_drawer.hpp)
        {2, L"keys", L"micMute", L"Win+Alt+K", Kind::Hotkey}, // mic::DefaultHotkey: the microphone off and on (tray_mic.hpp)
        {2, L"keys", L"tile", L"Mod+T", Kind::Hotkey},
        {2, L"keys", L"float", L"Mod+F", Kind::Hotkey},
        {2, L"keys", L"pin", L"Mod+P", Kind::Hotkey},
        {2, L"keys", L"layout", L"Mod+L", Kind::Hotkey},
        {2, L"keys", L"next", L"Mod+J", Kind::Hotkey},
        {2, L"keys", L"previous", L"Mod+K", Kind::Hotkey},
        {2, L"keys", L"growMaster", L"Mod+O", Kind::Hotkey},
        {2, L"keys", L"shrinkMaster", L"Mod+I", Kind::Hotkey},
        {2, L"keys", L"scratchpad", L"Mod+Grave", Kind::Hotkey},
        {2, L"keys", L"emergency", L"Ctrl+Alt+Shift+Escape", Kind::Hotkey},
        // ---- Panel
        {3, L"appearance", L"panelPosition", L"top", Kind::Choice, 0, 0, {L"top", L"bottom", L"left", L"right"}},
        {3, L"appearance", L"panelAutoHide", L"off", Kind::Choice, 0, 0, {L"off", L"maximized", L"always"}},
        {3, L"appearance", L"panelHeight", L"42", Kind::Number, 28, 90},
        {3, L"appearance", L"panelOpacity", L"88", Kind::Number, 40, 100},
        {3, L"appearance", L"panelMargin", L"8", Kind::Number, 0, 24},
        {3, L"appearance", L"panelRadius", L"8", Kind::Number, 0, 100}, // above half the bar thickness it is a full capsule
        {3, L"appearance", L"panelLength", L"full", Kind::Choice, 0, 0, {L"full", L"content", L"percent"}},
        {3, L"appearance", L"panelLengthPercent", L"70", Kind::Number, 30, 100},
        {3, L"appearance", L"panelAlign", L"center", Kind::Choice, 0, 0, {L"start", L"center", L"end"}},
        {3, L"appearance", L"panelSpaces", L"numbers", Kind::Choice, 0, 0, {L"numbers", L"dots", L"pills", L"labels"}}, // panel_spaces.hpp
        {3, L"appearance", L"panelSpaceLabels", L"", Kind::Text}, // one label per desktop for panelSpaces=labels, "W,C,一"
        {3, L"clock", L"dateFormat", L"ddd d MMM", Kind::Choice, 0, 0, {L"ddd d MMM", L"d MMMM", L"dddd", L"dd.MM", L"dd.MM.yyyy", L"MMM d", L"ddd dd.MM"}}, // clock_format.hpp; any valid picture may be typed in the INI or a theme
        {3, L"appearance", L"panelFont", L"", Kind::Font},          // the font of the panel and the tray on it (empty = the font of every window)
        {3, L"appearance", L"panelBackground", L"", Kind::Color},   // colours of the bar itself (empty = the theme's background and text)
        {3, L"appearance", L"panelText", L"", Kind::Color},
        {3, L"appearance", L"panelBorder", L"0", Kind::Number, 0, 3}, // the edge of the bar in dp (0 = the usual hairline)
        {3, L"appearance", L"panelBorderColor", L"", Kind::Color},  // empty = the accent
        {3, L"appearance", L"panelShadow", L"0", Kind::Number, 0, 100},
        {3, L"appearance", L"panelWallpaper", L"", Kind::Text},      // "", "desktop", or a picture path
        {3, L"appearance", L"panelWallpaperDim", L"55", Kind::Number, 0, 90},
        {3, L"clock", L"seconds", L"0", Kind::Toggle}, // 5.11.2026, owner: the clock options of the panel editor
        {3, L"clock", L"date", L"1", Kind::Toggle},
        {3, L"clock", L"hour12", L"0", Kind::Toggle}, // 12-hour time (panel editor, Parts tab, clock picked)
        {NoPage, L"clock", L"color", L"0", Kind::Number, 0, 2}, // text colour of the clock: 0 normal, 1 accent, 2 muted (panel editor)
        {NoPage, L"appearance", L"panelTitleWidth", L"220", Kind::Number, 120, 400}, // width of the window title part, dp (panel editor)
        {NoPage, L"appearance", L"panelTitleColor", L"0", Kind::Number, 0, 2},
        {3, L"mouse", L"taskPreview", L"1", Kind::Toggle},
        {3, L"mouse", L"taskGroup", L"1", Kind::Toggle},
        {3, L"mouse", L"taskClickMinimize", L"1", Kind::Toggle},
        {3, L"mouse", L"taskMiddleClose", L"0", Kind::Toggle},
        {3, L"mouse", L"taskAllSpaces", L"0", Kind::Toggle},
        {3, L"mouse", L"workspaceWheel", L"1", Kind::Toggle},
        {3, L"keys", L"winNumbersTasks", L"0", Kind::Toggle},
        {3, L"explorer", L"startMenu", L"0", Kind::Toggle},
        {3, L"modules", L"windows", L"1", Kind::Toggle},
        {3, L"modules", L"tray", L"1", Kind::Toggle},
        // ---- Tray and notifications
        {4, L"tray", L"collapse", L"1", Kind::Toggle},
        {4, L"tray", L"pinned", L"", Kind::Text},
        {4, L"tray", L"layout", L"", Kind::Indicator},
        {4, L"tray", L"network", L"", Kind::Indicator},
        {4, L"tray", L"sound", L"", Kind::Indicator},
        {4, L"tray", L"battery", L"", Kind::Indicator},
        {4, L"tray", L"quick", L"", Kind::Indicator},
        {4, L"tray", L"system", L"", Kind::Indicator},
        {4, L"tray", L"speed", L"", Kind::Indicator},
        {4, L"notifications", L"systemToasts", L"1", Kind::Toggle},
        {4, L"notifications", L"hideSystem", L"1", Kind::Toggle},
        {4, L"media", L"mode", L"icon", Kind::Choice, 0, 0, {L"icon", L"off"}},
        {4, L"quick", L"devices", L"1", Kind::Toggle},
        {4, L"tray", L"micIcon", L"1", Kind::Toggle},
        {4, L"quick", L"wifi", L"", Kind::Indicator},
        {4, L"quick", L"bluetooth", L"", Kind::Indicator},
        {4, L"quick", L"airplane", L"", Kind::Indicator},
        {4, L"quick", L"dnd", L"", Kind::Indicator},
        {4, L"quick", L"power", L"", Kind::Indicator},
        {4, L"quick", L"project", L"", Kind::Indicator},
        {4, L"quick", L"focus", L"", Kind::Indicator},
        {4, L"quick", L"keyboard", L"", Kind::Indicator},
        {4, L"quick", L"display", L"", Kind::Indicator},
        {4, L"quick", L"theme", L"", Kind::Indicator},
        // ---- Launcher
        {5, L"launcher", L"fileIndex", L"1", Kind::Toggle},
        {5, L"launcher", L"calculator", L"1", Kind::Toggle},
        {5, L"launcher", L"history", L"1", Kind::Toggle},
        {5, L"launcher", L"storeApps", L"1", Kind::Toggle},
        {5, L"launcher", L"webEngine", L"google", Kind::Choice, 0, 0, {L"google", L"bing", L"duckduckgo", L"yandex", L"custom"}},
        {5, L"launcher", L"webSearch", L"https://www.google.com/search?q=%s", Kind::Text},
        {5, L"launcher", L"maxResults", L"9", Kind::Number, 3, 15},
        {5, L"launcher", L"width", L"560", Kind::Number, 420, 900},
        {5, L"launcher", L"iconShape", L"original", Kind::Choice, 0, 0, {L"original", L"round", L"square", L"custom"}},
        {5, L"launcher", L"iconRadius", L"25", Kind::Number, 0, 50},
        {5, L"launcher", L"fileIndexDrives", L"", Kind::Text},
        {5, L"launcher", L"fileIndexExclude", L"", Kind::Text},
        // ---- Privacy
        {ExperimentalGroup, L"clipboard", L"enabled", L"0", Kind::Toggle}, // off by default (owner, 19.11.2026); when on, Win+V is ours
        {ExperimentalGroup, L"clipboard", L"limit", L"50", Kind::Number, 5, 500},
        {ExperimentalGroup, L"clipboard", L"days", L"30", Kind::Number, 0, 3650},
        {ExperimentalGroup, L"clipboard", L"persist", L"0", Kind::Toggle},
        {ExperimentalGroup, L"clipboard", L"encrypt", L"1", Kind::Toggle},
        {PrivacyGroup, L"notifications", L"keepHistory", L"1", Kind::Toggle},
        // ---- Files
        {ExperimentalGroup, L"peek", L"enabled", L"0", Kind::Toggle},
        {ExperimentalGroup, L"peek", L"explorer", L"0", Kind::Toggle},
        {ExperimentalGroup, L"keys", L"peek", L"Space", Kind::Hotkey},
        // ---- Screenshots and recording: Windows' own tool by default (3.11.2026, owner), ours on request
        {ExperimentalGroup, L"snip", L"hotkeys", L"0", Kind::Toggle},
        {ExperimentalGroup, L"keys", L"snip", L"Mod+Shift+S", Kind::Hotkey},
        {ExperimentalGroup, L"keys", L"snipKey", L"PrintScreen", Kind::Hotkey},
        {ExperimentalGroup, L"snip", L"recordSound", L"1", Kind::Toggle},
        {ExperimentalGroup, L"snip", L"recordMic", L"0", Kind::Toggle},
        {ExperimentalGroup, L"keys", L"record", L"Mod+Shift+R", Kind::Hotkey},
        {ExperimentalGroup, L"snip", L"recordQuality", L"high", Kind::Choice, 0, 0, {L"high", L"normal"}},
        {ExperimentalGroup, L"snip", L"recordFps", L"30", Kind::Choice, 0, 0, {L"30", L"60"}},
        {ExperimentalGroup, L"snip", L"recordHighlight", L"1", Kind::Toggle},
        {ExperimentalGroup, L"snip", L"recordFolder", L"", Kind::Text},
        // ---- Experimental
        {ExperimentalGroup, L"windows", L"layoutMemory", L"0", Kind::Toggle},
        // ---- Advanced
        {AdvancedGroup, L"appearance", L"monoFont", L"", Kind::Font},
        {AdvancedGroup, L"windows", L"smartInsertion", L"auto", Kind::Choice, 0, 0, {L"auto", L"horizontal", L"vertical"}},
        {AdvancedGroup, L"windows", L"smartMinWidth", L"320", Kind::Number, 0, 1600},
        {AdvancedGroup, L"windows", L"smartMinHeight", L"200", Kind::Number, 0, 1200},
        {AdvancedGroup, L"windows", L"ribbonPercent", L"45", Kind::Number, 25, 100},
        {AdvancedGroup, L"windows", L"motionLimit", L"64", Kind::Number, 0, 128},
        {AdvancedGroup, L"windows", L"includeProcesses", L"", Kind::Text},
        {AdvancedGroup, L"windows", L"excludeProcesses", L"", Kind::Text},
        {AdvancedGroup, L"game", L"keepHooks", L"brave.exe;chrome.exe;msedge.exe;firefox.exe;opera.exe;vivaldi.exe;browser.exe;vlc.exe;mpv.exe;mpc-hc64.exe;mpc-hc.exe;potplayermini64.exe;potplayermini.exe;video.ui.exe;kodi.exe", Kind::Text},
        {AdvancedGroup, L"keys", L"blocked", L"Win+D;Win+M;Win+Home;Win+Ctrl+D;Win+Ctrl+Left;Win+Ctrl+Right;Win+Ctrl+F4;Win+W;Win+C;Win+G;Win+Z;Win+Q;Win+H;Win+U;Win+Period;Win+Comma", Kind::Text},
        {AdvancedGroup, L"keys", L"focusLeft", L"", Kind::Hotkey},
        {AdvancedGroup, L"keys", L"focusRight", L"", Kind::Hotkey},
        {AdvancedGroup, L"keys", L"focusUp", L"", Kind::Hotkey},
        {AdvancedGroup, L"keys", L"focusDown", L"", Kind::Hotkey},
        {AdvancedGroup, L"keys", L"swapLeft", L"", Kind::Hotkey},
        {AdvancedGroup, L"keys", L"swapRight", L"", Kind::Hotkey},
        {AdvancedGroup, L"keys", L"swapUp", L"", Kind::Hotkey},
        {AdvancedGroup, L"keys", L"swapDown", L"", Kind::Hotkey},
        {AdvancedGroup, L"keys", L"undoTiling", L"", Kind::Hotkey},
        {AdvancedGroup, L"keys", L"scratchpad2", L"", Kind::Hotkey},
        {AdvancedGroup, L"keys", L"scratchpad3", L"", Kind::Hotkey},
        {AdvancedGroup, L"launcher", L"games", L"", Kind::Text},
        {AdvancedGroup, L"launcher", L"refreshSeconds", L"60", Kind::Number, 5, 3600},
        {AdvancedGroup, L"launcher", L"fileIndexMft", L"0", Kind::Toggle},
        {AdvancedGroup, L"launcher", L"fileContentFolders", L"", Kind::Text},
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
// Pages of the settings tree that hold no fields of their own (block K of the 11.11.2026 review): "Give Windows back" lists
// what NotNow changed with a way back for each, "More" leads to the pages an ordinary user rarely needs.
inline constexpr int RestoreGroup = 15, MoreGroup = 16;
inline constexpr int DiagnosticsGroup = 17; // versions, monitors, possible conflicts and the "Collect report" button; rows are built by the page
// The pages behind "More", in this order (the guide is a row of its own after them).
inline constexpr int MoreOrder[] = {RulesGroup, PrivacyGroup, ExperimentalGroup, AdvancedGroup, DiagnosticsGroup, AboutGroup};
inline bool underMore(int group) {
    for (int g : MoreOrder) if (g == group) return true;
    return false;
}
// A page shows at most this many rows at the top; the rest wait under a folded "More settings (N)" row.
inline constexpr int TopRows = 6;
inline bool fieldIs(const Field& field, const wchar_t* section, std::initializer_list<const wchar_t*> keys) {
    if (field.section != section) return false;
    for (auto key : keys) if (field.key == key) return true;
    return false;
}
// Rows that stay valid settings (the INI, themes, reset, the launcher's settings search) but are not listed on their page:
// the look of the panel is edited in the panel editor, a few tuning numbers are left to the INI, and three rows are shown
// on another page (the language on About; the Start menu and the window and tray modules on Advanced).
inline bool offPage(const Field& field) {
    return fieldIs(field, L"appearance", {L"panelOpacity", L"panelMargin", L"panelRadius", L"panelLength", L"panelLengthPercent", L"panelAlign"}) ||
           fieldIs(field, L"clock", {L"seconds", L"date", L"hour12"}) || fieldIs(field, L"launcher", {L"refreshSeconds", L"fileIndexMft"}) ||
           fieldIs(field, L"windows", {L"motionLimit", L"smartMinWidth", L"smartMinHeight", L"ribbonPercent"}) ||
           fieldIs(field, L"ui", {L"language"}) || fieldIs(field, L"explorer", {L"startMenu"}) || fieldIs(field, L"modules", {L"windows", L"tray"});
}
// Rows of a page that go under "More settings" whatever their number: the things people change least (the table of block K).
inline bool secondary(const Field& field) {
    if (field.group == 2) return !fieldIs(field, L"keys", {L"emergency", L"modifier", L"launcher", L"settings", L"overview", L"quick"});
    return fieldIs(field, L"appearance", {L"density", L"popupOpacity", L"settingsOpacity", L"panelSpaceLabels", L"cornerRadius", L"motionSpeed", L"panelFont", L"panelBackground", L"panelText",
                                                L"panelBorder", L"panelBorderColor", L"panelShadow", L"panelWallpaper", L"panelWallpaperDim"}) ||
           fieldIs(field, L"wallpapers", {L"livePause"}) ||
           fieldIs(field, L"windows", {L"masterPercent", L"borderWidth", L"borderColor", L"borderColor2", L"borderAngle", L"corners", L"inactiveOpacity", L"motion", L"motionStyle", L"appearMotion", L"switchMotion", L"layoutRules", L"mouseFollowsFocus", L"dragPreview", L"gameFloat", L"autoMinimizeGames"}) ||
           field.section == L"mouse" || fieldIs(field, L"keys", {L"winNumbersTasks"}) ||
           fieldIs(field, L"launcher", {L"width", L"iconShape", L"iconRadius", L"fileIndexDrives", L"fileIndexExclude"}) ||
           fieldIs(field, L"tray", {L"collapse"});
}
// The four layouts an ordinary user is offered (owner, R7: "four simple ones"); smart, ribbon and groups stay valid values
// and are shown ticked when the INI already holds one of them.
inline bool simpleLayout(const std::wstring& value) { return value == L"master" || value == L"grid" || value == L"columns" || value == L"monocle"; }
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
// "logo,spaces,tasks,mode,tray,clock" in any order, each part at most once (panel_layout.hpp reads it; empty = the default order),
// plus "title" and the tray widgets pulled out onto the bar (`w-sound`, ...; panel::blockName).
inline bool panelOrderValid(const std::wstring& value) {
    static const wchar_t* names[] = {L"logo", L"spaces", L"tasks", L"mode", L"tray", L"clock", L"title",
                                     L"w-layout", L"w-network", L"w-speed", L"w-sound", L"w-battery", L"w-quick", L"w-system", L"files"};
    constexpr int count = (int)(sizeof(names) / sizeof(names[0]));
    bool seen[count]{};
    size_t from = 0;
    while (from <= value.size() && !value.empty()) {
        size_t to = value.find(L',', from);
        if (to == std::wstring::npos) to = value.size();
        auto word = value.substr(from, to - from);
        int found = -1;
        for (int i = 0; i < count; ++i)
            if (word == names[i]) found = i;
        if (found < 0 || seen[found]) return false;
        seen[found] = true;
        from = to + 1;
    }
    return true;
}
inline bool valid(const Field& field, const std::wstring& value) {
    if (field.section == L"appearance" && field.key == L"panelSpaceLabels") return panelspaces::labelsValid(value);
    if (field.section == L"clock" && field.key == L"dateFormat") return !value.empty() && clockformat::valid(value); // presets in the list, any picture in the INI
    if (field.section == L"appearance" && field.key == L"panelLogoText") return value.size() <= 14 && value.find_first_of(L"\r\n\t") == std::wstring::npos;
    if (field.section == L"appearance" && field.key == L"panelWallpaper") return value.size() <= 1024 && value.find_first_of(L"\r\n\t") == std::wstring::npos;
    if (field.section == L"appearance" && field.key == L"panelZones") {
        if (value.size() > 24) return false; // one letter per part of the bar (panel::BlockCount, 21 now)
        for (auto c : value) if (c != L'l' && c != L'c' && c != L'r') return false;
        return true;
    }
    if (field.section == L"appearance" && field.key == L"panelPads") {
        if (value.size() > 200) return false;
        for (auto c : value) if (!wcschr(L"lcr:,-0123456789", c)) return false;
        return true;
    }
    if (field.section == L"appearance" && (field.key == L"panelOrder" || field.key == L"panelHidden") && !panelOrderValid(value)) return false;
    if (value.size() > 4095 || value.find_first_of(L"\r\n") != std::wstring::npos ||
        value.find(L'\0') != std::wstring::npos) return false;
    if (field.section == L"modules" && (field.key == L"launcher" || field.key == L"panel") && value != L"1") return false;
    if (field.kind == Kind::Action) return false;
    if (field.kind == Kind::Number) return integer(value, field.low, field.high);
    if (field.kind == Kind::Toggle) return value == L"0" || value == L"1";
    if (field.kind == Kind::Color && value.empty()) return field.fallback.empty(); // a colour that may stay unset (the frame: the accent)
    if (field.kind == Kind::Color)
        return value.size() == 6 && std::all_of(value.begin(), value.end(), [](auto character) {
            return (character >= L'0' && character <= L'9') || (character >= L'a' && character <= L'f') ||
                   (character >= L'A' && character <= L'F');
        });
    if (field.kind == Kind::Font) return field.key != L"font" || !value.empty();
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
// `clarity` (Liquid) is a floating bar along the top edge with the drawn glass edge, Segoe UI Variable.
inline std::vector<std::pair<std::wstring, std::wstring>> themeBundle(const std::wstring& palette) {
    if (palette != L"clarity") return {};
    // Liquid (owner, 12.11.2026: "more glass"): a floating see-through bar. Without the blur (removed 18.11.2026) the bar and the
    // popups are denser (78 / 94 %, were 64 / 88 over the blur), so text reads over any wallpaper.
    return {{L"panelPosition", L"top"}, {L"panelHeight", L"32"}, {L"panelMargin", L"6"}, {L"panelRadius", L"8"},
            {L"panelOpacity", L"78"}, {L"popupOpacity", L"94"}, {L"font", L"Segoe UI Variable Text"}};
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
inline const wchar_t* QuickTilesAll = L"wifi,bluetooth,airplane,dnd,power,project,focus,keyboard,display,theme";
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
