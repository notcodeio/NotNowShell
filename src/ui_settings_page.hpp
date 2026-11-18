#pragma once
#include "ui_settings_model.hpp"
#include "ui_settings_labels.hpp"
#include "ui_slider.hpp"
#include "ui_menu.hpp"
#include "config_transaction.hpp"
#include "rules_store.hpp"
#include "strings.hpp"
#include "ui_settings_capture.hpp"
#include "ui_tiling_preview.hpp"
#include "ui_icons.hpp"
#include "version.hpp"
#include "theme_pack.hpp"
#include "theme_preview.hpp"
#include "logo_icon.hpp"
#include "accessibility_types.hpp"
#include "confirm_dialog.hpp"
#include "autostart.hpp"
#include "store_license.hpp"
#include "diagnostics.hpp"
#include "windows_mode.hpp"
#include "web_search.hpp"
#include <commdlg.h>
#include <cmath>
#include <map>
#include <set>
#include <functional>

namespace preferences {
class Page {
    struct Change { std::wstring section, key, value, origin; };
    Host host{};
    HWND window = nullptr;
    render::Device* device = nullptr;
    void (*wake)() = nullptr;
    std::map<std::wstring, Change> pending;
    std::map<std::wstring, std::wstring> drafts;
    std::map<std::wstring, bool> invalid;
    std::vector<float> hovered;
    std::vector<ui::SliderState> sliders;
    std::wstring buffer;
    bool editing = false, capturing = false, replace = false, failed = false;
    KeyCapture captureHook;
    int hover = -1, scroll = 0;
    float selection = 0, scrollShown = 0;
    float resetHot = 0, backHot = 0;
    ui::Press press; // held row (index), PressReset or PressBack; the page acts on release (mouse(click))
    static constexpr int PressReset = -2, PressBack = -3;
    ui::State pressState(int key) const {
        ui::State state;
        state.pressed = press.of(key);
        return state;
    }
    a11y::Bridge accessible;
    bool accessPaused = false;
    static constexpr UINT_PTR WriteTimer = 77, DiagTimer = 78;
public:
    // Header and bottom padding in DIP; status messages float above the list instead of owning a footer strip.
    static constexpr int TopDp = 72, FooterDp = 12;
    // Pages of fields have "Reset"; the rules list and the About page do not.
    bool resettable() const { return group >= 0 && group < GroupCount && group != RulesGroup && group != AboutGroup && group != ThemesGroup; }
    int editorExtra() const { return extraTop(); } // height of the theme editor card above the list (0 elsewhere): the host adds it to the window
    // The button went down at (x, y): remember what is under it (sliders and window picks have their own feedback).
    void holdAt(int x, int y, const RECT& client) {
        int key = ui::Press::None;
        if (resettable() && y < (int)style.px(64) && x > client.right - (int)style.px(132)) key = PressReset;
        else if (!wide && y < (int)style.px(64) && x < (int)style.px(56)) key = PressBack;
        else if (y < client.bottom - (int)style.px(FooterDp) && at(y) >= 0) key = at(y);
        if (key == ui::Press::None) return;
        press.down(key);
        changed(false);
    }
    void pressEnd() {
        if (!press.held) return;
        press.up();
        changed(false);
    }
private:
    static std::wstring path(const std::wstring& section, const std::wstring& key) { return section + L"/" + key; }
    // The About page of the settings window has rows of two heights: buttons and group headings are shorter than the rows with a value
    // under their name. `heights` (px per row, empty = every row `rowHeight`) is rebuilt whenever the page changes.
    std::vector<int> heights;
    void rebuildHeights() {
        heights.clear();
        if (!wide || group != AboutGroup) return;
        for (auto field : entries())
            heights.push_back(field->section == L"@about" && field->key.rfind(L"h-", 0) == 0 ? (int)style.px(36)
                              : field->kind == Kind::Action ? (int)style.px(42) : rowHeight);
    }
    int heightOf(int index) const { return index >= 0 && index < (int)heights.size() ? heights[index] : rowHeight; }
    // Distance of row `index` (a fraction too, for the gliding highlight) from the first row.
    float offsetOf(float index) const {
        if (heights.empty()) return index * rowHeight;
        int whole = std::clamp((int)std::floor(index), 0, (int)heights.size());
        float offset = 0;
        for (int row = 0; row < whole; ++row) offset += heights[row];
        return offset + (index - whole) * heightOf(whole);
    }
    void changed(bool publish = true) {
        rebuildHeights();
        SetPropW(window, L"NotNow.SettingsMode", (HANDLE)(UINT_PTR)(active ? 1 : 0));
        SetPropW(window, L"NotNow.SettingsPage", (HANDLE)(UINT_PTR)(group + 2));
        SetPropW(window, L"NotNow.SettingsSelected", (HANDLE)(UINT_PTR)(selected + 1));
        SetPropW(window, L"NotNow.SettingsInvalid", (HANDLE)(UINT_PTR)(!invalid.empty() || failed));
        SetPropW(window, L"NotNow.SettingsPending", (HANDLE)(UINT_PTR)pending.size());
        if (publish) accessibilitySync();
        if (wake) wake();
        InvalidateRect(window, nullptr, FALSE);
    }
    std::wstring read(const std::wstring& section, const std::wstring& key, const std::wstring& fallback) const {
        auto found = drafts.find(path(section, key));
        if (found != drafts.end()) return found->second;
        if (section == L"launcher" && key == L"webEngine") // an INI without the key: the old web address says which engine it was
            return websearch::resolveId(ini(host.config, L"launcher", L"webEngine", L""), ini(host.config, L"launcher", L"webSearch", L""));
        if (section == L"@about") return aboutValue(key);
        if (section == L"@sys") return sysValue(key);
        if (section == L"@diag") return diagValue(key);
        if (section == L"@edit") return key == L"name" ? editName : key == L"author" ? editAuthor : key == L"description" ? editDescription : key == L"wallpaper" ? std::wstring(editWallpaper ? L"1" : L"0") : std::wstring();
        if (section == L"@wallpapers") return L"";
        if (section == L"@rules") return ruleSummary(key);
        if (section == L"@rule") return ruleValue(key);
        return ini(host.config, section.c_str(), key.c_str(), fallback.c_str());
    }
    // ---- Window rules page (group RulesGroup): a list of rules, and an editor for one of them. Rows are Field objects the
    // page builds itself (sections starting with '@'), so selection, scrolling, drawing and accessibility are shared.
    std::vector<rules::Rule> ruleList;   // what the INI holds (also after a failed write: reloaded)
    rules::Rule ruleDraft;               // the rule being edited; written only by "Save rule"
    std::vector<Field> ruleRows;
    Field safeRow{AdvancedGroup, L"@safe", L"restart", L"", Kind::Action}; // "Restart in safe mode" (or leave it): last row of Advanced
    Field restoreRow{RestoreGroup, L"@restore", L"explorer", L"", Kind::Action}; // "Give everything back and exit": last row of "Give Windows back"
    Field learningRow{AboutGroup, L"@learning", L"open", L"", Kind::Action}; // "Show the guide", on the About page
    Field wallpapersRow{0, L"@wallpapers", L"open", L"", Kind::Action}; // opens the sub-page WallpapersGroup
    // Rows of the shorter settings tree (block K, 11.11.2026): the pages behind "More", the folded part of a page, the
    // panel editor, and what "Give Windows back" offers.
    std::vector<Field> moreRows = [] {
        std::vector<Field> rows;
        for (int g : MoreOrder) rows.push_back({MoreGroup, L"@go", std::to_wstring(g), L"", Kind::Action});
        rows.push_back({MoreGroup, L"@go", L"guide", L"", Kind::Action});
        return rows;
    }();
    mutable Field foldRow{-1, L"@more", L"closed", L"", Kind::Action}; // "More settings (N)" / "Fewer settings"; N in `fallback`
    Field panelEditRow{3, L"@paneledit", L"open", L"", Kind::Action};
    Field giveKeysRow{RestoreGroup, L"@give", L"keys", L"", Kind::Action};
    // The three plain switches of "Give Windows back" (R25): the Windows taskbar, Windows Snap, the start with Windows. Each is applied at once.
    Field sysTaskbarRow{RestoreGroup, L"@sys", L"taskbar", L"", Kind::Toggle}, sysSnapRow{RestoreGroup, L"@sys", L"snap", L"", Kind::Toggle},
        sysAutostartRow{RestoreGroup, L"@sys", L"autostart", L"", Kind::Toggle};
    bool selectionShown = false; // the highlighted row appears once the pointer or the keyboard picked one: a fresh page highlights nothing (R110)
    bool autostartKnown = false; // asked once when the page opens and after a change (the Store build asks WinRT: never per frame, R43)
    Field giveModeRow{RestoreGroup, L"@give", L"winmode", L"", Kind::Action}; // only while a theme changed the Windows dark/light mode
    Field emergencyRow{RestoreGroup, L"@about", L"emergency", L"", Kind::Text};
    std::set<int> unfolded; // pages whose "More settings" are open; kept while the shell runs
    // The About page: two read-only lines (Text kind, never edited), the language choice (the Appearance field itself) and two buttons.
    Field aboutVersion{AboutGroup, L"@about", L"version", L"", Kind::Text}, aboutConfig{AboutGroup, L"@about", L"config", L"", Kind::Text};
    Field aboutLicenses{AboutGroup, L"@about", L"licenses", L"", Kind::Action}, aboutData{AboutGroup, L"@about", L"data", L"", Kind::Action};
    Field aboutSave{AboutGroup, L"@about", L"save", L"", Kind::Action}, aboutLoad{AboutGroup, L"@about", L"load", L"", Kind::Action}; // a copy of the ini to and from a file (the Store build removes its settings with the app)
    Field aboutHelp{AboutGroup, L"@about", L"h-help", L"", Kind::Text}, aboutMine{AboutGroup, L"@about", L"h-mine", L"", Kind::Text}; // headings of the two groups of buttons
    Field aboutLicence{AboutGroup, L"@about", L"licence", L"", Kind::Text}, aboutPrivacy{AboutGroup, L"@about", L"privacy", L"", Kind::Action};
    Field aboutTrial{AboutGroup, L"@about", L"trial", L"", Kind::Text}, aboutBuy{AboutGroup, L"@about", L"buy", L"", Kind::Action}; // only while a Store trial runs
    // The Store licence as the core read it (store_license.hpp; a property of NotNow.Controller). Days left of a running trial, else 0.
    int trialDays() const { auto info = license::decode((LONG_PTR)GetPropW(host.window, license::Prop)); return info.state == license::State::Trial ? info.days : 0; }
    static std::wstring parentFolder(const std::wstring& file) { return file.substr(0, file.find_last_of(L"\\/")); }
    std::wstring aboutValue(const std::wstring& key) const {
        if (key == L"version") return std::wstring(product::Version) + L" · " + product::Copyright;
        if (key == L"emergency") return ini(host.config, L"keys", L"emergency", L"Ctrl+Alt+Shift+Escape");
        if (key == L"licence") return tr::pick(L"Commercial software, all rights reserved", L"Коммерческая программа, все права защищены");
        if (key == L"trial") {
            wchar_t text[96];
            swprintf(text, 96, tr::pick(L"Days left: %d", L"Осталось дней: %d"), trialDays());
            return text;
        }
        return key == L"config" ? storepkg::realFolder(host.config) : L""; // the real place, as Explorer shows it
    }
    std::wstring sysValue(const std::wstring& key) const {
        if (key == L"taskbar") return read(L"explorer", L"hideTaskbar", L"0") == L"0" ? L"1" : L"0"; // on = the Windows taskbar is shown
        if (key == L"snap") return read(L"windows", L"disableSnap", L"1") == L"0" ? L"1" : L"0";     // on = Windows Snap is left on
        return autostartKnown ? L"1" : L"0";
    }
    static std::wstring startupCommand() {
        wchar_t module[32768];
        GetModuleFileNameW(nullptr, module, 32768);
        return autostart::command(module, true, L"");
    }
    // Turns the start with Windows on or off for real (StartupTask in the package, Run key outside) and writes the same into the INI,
    // so the next start does not undo it (R8). False: Windows refused (switched off in its own Settings, or by policy).
    bool setAutostart(bool on) {
        bool done = autostart::apply(on, storepkg::packaged() ? std::wstring() : startupCommand());
        autostartKnown = autostart::enabled();
        if (done) queue(L"general", L"autostart", on ? L"1" : L"0");
        return done;
    }
    void proposeSys(const Field& field, const std::wstring& value) {
        bool on = value == L"1";
        notice.clear(); noticeBad = false;
        if (field.key == L"taskbar") {
            // The panel stays and works beside the Windows taskbar (it is an app bar then); the tray icons move after the next start.
            queue(L"explorer", L"hideTaskbar", on ? L"0" : L"1");
            queue(L"tray", L"takeover", on ? L"0" : L"1");
            notice = tr::pick(L"The Windows taskbar is switched. Tray icons move after NotNow restarts.", L"Панель задач Windows переключена. Значки трея переедут после перезапуска NotNow.");
        } else if (field.key == L"snap") {
            queue(L"windows", L"disableSnap", on ? L"0" : L"1");
        } else if (!setAutostart(on)) {
            noticeBad = true;
            notice = autostart::taskState() == autostart::TaskDisabledByUser
                         ? tr::pick(L"Switched off in Windows: Settings > Apps > Startup", L"Выключено в Windows: Параметры > Приложения > Автозагрузка")
                         : tr::pick(L"Could not change the start with Windows.", L"Не удалось изменить автозапуск.");
        }
        changed();
    }
    // ---- Diagnostics page (DiagnosticsGroup, diagnostics.hpp): read-only rows built from what a thread of its own gathered when the page
    // opened (the process list is not asked on the interface thread), and the button that packs the report on another thread.
    std::shared_ptr<diag::Gathered> gathered;
    std::shared_ptr<diag::Report> reporting;
    std::vector<Field> diagRows;
    std::map<std::wstring, std::wstring> diagValues;
    Field diagCollectRow{DiagnosticsGroup, L"@diag", L"collect", L"", Kind::Action};
    std::wstring diagValue(const std::wstring& key) const {
        auto found = diagValues.find(key);
        return found == diagValues.end() ? std::wstring() : found->second;
    }
    void diagBuild(const std::vector<diag::Row>& rows) {
        diagRows.clear();
        diagValues.clear();
        diagRows.reserve(rows.size() + 1); // the page holds pointers into it
        for (auto& row : rows) {
            diagRows.push_back({DiagnosticsGroup, L"@diag", row.id, row.label, Kind::Text});
            diagValues[row.id] = row.value;
        }
    }
    void diagOpen() {
        diagBuild({{L"loading", tr::pick(L"Looking at this computer…", L"Смотрим этот компьютер…"), L""}});
        gathered = diag::gatherAsync();
        SetTimer(window, DiagTimer, 150, nullptr);
    }
    std::wstring installFolder() const {
        wchar_t module[32768];
        GetModuleFileNameW(nullptr, module, 32768);
        return parentFolder(module);
    }
    void diagCollect() {
        if (reporting) return; // one report at a time
        notice = tr::pick(L"Collecting the report…", L"Собираем отчёт…");
        noticeBad = false;
        reporting = diag::reportAsync(host.config, installFolder());
        SetTimer(window, DiagTimer, 150, nullptr);
        changed();
    }
    // The timer of the page: shows what the gathering thread found, and ends the report (the folder opens with the file selected).
    void diagPoll() {
        bool waiting = false;
        if (gathered) {
            if (gathered->done) {
                diagBuild(gathered->rows);
                gathered.reset();
                if (group == DiagnosticsGroup) {
                    auto rows = entries();
                    selected = std::min(selected, std::max(0, (int)rows.size() - 1));
                }
            } else waiting = true;
        }
        if (reporting) {
            if (reporting->done) {
                auto result = reporting->result;
                reporting.reset();
                if (result.ok) {
                    run(window, L"explorer.exe", (L"/select,\"" + result.path + L"\"").c_str());
                    notice = tr::pick(L"The report is on the desktop", L"Отчёт лежит на рабочем столе");
                    noticeBad = false;
                } else {
                    notice = tr::pick(L"The report was not made: ", L"Отчёт не собран: ") + result.error;
                    noticeBad = true;
                }
            } else waiting = true;
        }
        if (!waiting) KillTimer(window, DiagTimer);
        changed();
    }
    // ---- Themes page (ThemesGroup): the packs found on disk (theme_pack.hpp), applied by writing their keys through `queue`.
    std::vector<themepack::Pack> packs;
    std::vector<Field> themeRows; // one Action row per pack (name in `fallback`), then the undo / default / folder buttons
    std::vector<char> themeOn;    // per pack: every key it sets already has its value
    std::vector<themepack::Change> lookBefore; // the values of the keys a theme can set, taken before the first theme of this visit
    themepreview::Gallery gallery;
    bool previewsPending = false;
    // ---- Theme editor (ThemesGroup with `themeEditor` on): the Appearance fields edited live (they write the INI, the shell restyles
    // at once), a mock-desktop card above the list that follows them, name/author/description and "Save as theme pack" (folder with
    // theme.ini, preview.png and, on request, a copy of the current wallpaper in the user's themes folder).
    bool themeEditor = false, editWallpaper = false;
    std::wstring editName, editAuthor, editDescription;
    Field editNameRow{ThemesGroup, L"@edit", L"name", L"", Kind::Text}, editAuthorRow{ThemesGroup, L"@edit", L"author", L"", Kind::Text},
        editDescriptionRow{ThemesGroup, L"@edit", L"description", L"", Kind::Text}, editWallpaperRow{ThemesGroup, L"@edit", L"wallpaper", L"", Kind::Toggle},
        editSaveRow{ThemesGroup, L"@edit", L"save", L"", Kind::Action}, editCancelRow{ThemesGroup, L"@edit", L"cancel", L"", Kind::Action},
        editReplaceRow{ThemesGroup, L"@edit", L"replace", L"", Kind::Action}, editKeepRow{ThemesGroup, L"@edit", L"keep", L"", Kind::Action};
    bool themeConflict = false; // Save found a pack of the same name: the two rows below Save ask "replace" or "keep both"
    static const Field* appearanceField(const wchar_t* key) {
        for (const auto& field : fields())
            if (field.section == L"appearance" && field.key == key) return &field;
        return nullptr;
    }
    std::wstring wallpaperSource() const {
        auto path = read(L"wallpapers", L"default", L"");
        if (path.empty()) return L"";
        wchar_t expanded[MAX_PATH * 2]{};
        if (!ExpandEnvironmentStringsW(path.c_str(), expanded, MAX_PATH * 2)) return L"";
        return themepack::pictureName(expanded) && themepack::fileSizeAtMost(expanded, themepack::MaxWallpaperBytes) ? std::wstring(expanded) : std::wstring();
    }
    // The colours the card shows: the four of the INI for own colours, the ones in use for light / material / clarity.
    themepreview::Mock mockColours() const {
        auto palette = read(L"appearance", L"palette", L"aether");
        themepreview::Mock mock{style.bg, style.fg, style.accent, style.muted};
        if (palette == L"light" || palette == L"material" || palette == L"clarity") return mock;
        auto hex = [&](const wchar_t* key, COLORREF fallback) {
            auto text = read(L"appearance", key, L"");
            if (text.size() != 6 || text.find_first_not_of(L"0123456789abcdefABCDEF") != std::wstring::npos) return fallback;
            unsigned long rgb = std::wcstoul(text.c_str(), nullptr, 16);
            return RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255);
        };
        return {hex(L"background", mock.bg), hex(L"foreground", mock.fg), hex(L"accent", mock.accent), hex(L"muted", mock.muted)};
    }
    int extraTop() const { return group == 0 && themeEditor ? (int)style.px(150) : 0; }
    int listTop() const { return top + extraTop(); }
    void openThemeEditor() {
        themeEditor = true;
        editName.clear(); editAuthor.clear(); editDescription.clear();
        editWallpaper = false;
        themeConflict = false;
        selected = scroll = 0;
        selection = scrollShown = 0;
        notice.clear(); noticeBad = false;
        changed();
    }
    void closeThemeEditor() {
        themeEditor = false;
        themeConflict = false;
        selected = scroll = 0;
        selection = scrollShown = 0;
        changed();
    }
    void proposeEdit(const Field& field, const std::wstring& value) {
        auto name = path(field.section, field.key);
        size_t limit = field.key == L"description" ? 160 : 60;
        themeConflict = false; // any edit asks the question again on the next Save
        if (field.kind == Kind::Toggle) {
            editWallpaper = value == L"1";
            changed();
            return;
        }
        if (value.find_first_of(L"\r\n") != std::wstring::npos || value.size() > limit) {
            invalid[name] = true; // too long or a line break: shown in red, the text is not taken
            changed();
            return;
        }
        invalid.erase(name);
        (field.key == L"name" ? editName : field.key == L"author" ? editAuthor : editDescription) = value;
        changed();
    }
    static std::wstring folderNameFor(std::wstring name) {
        for (auto& c : name)
            if (wcschr(L"\\/:*?\"<>|", c) || c < L' ') c = L'-';
        name = themepack::trim(name);
        while (!name.empty() && (name.back() == L'.' || name.back() == L' ')) name.pop_back();
        if (name.size() > 48) name.resize(48);
        static const wchar_t* reserved[] = {L"con", L"prn", L"aux", L"nul", L"com1", L"com2", L"com3", L"com4", L"lpt1", L"lpt2", L"lpt3"};
        for (auto word : reserved)
            if (themepack::lower(name) == word) name += L"-theme";
        return name.empty() ? std::wstring(L"theme") : name;
    }
    static std::string utf8(const std::wstring& text) {
        int length = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr);
        std::string out((size_t)std::max(length, 0), '\0');
        if (length > 0) WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), out.data(), length, nullptr, nullptr);
        return out;
    }
    // Writes <user themes>\<name>\theme.ini (+ preview.png, + wallpaper copy). Only what makes the look differ is written: the four colours
    // (palette=custom) or the built-in palette name, and every other look key that is not at its default.
    // `mode`: SaveAsk stops with a question when a pack of this name is already in the user's folder; SaveReplace removes that
    // folder first; SaveKeepBoth gives the new pack a number.
    enum SaveMode { SaveAsk, SaveReplace, SaveKeepBoth };
    void saveTheme(SaveMode mode = SaveAsk) {
        notice.clear(); noticeBad = false;
        auto name = themepack::trim(editName);
        if (name.empty()) {
            notice = tr::pick(L"Give the theme a name first", L"Сначала дайте теме название");
            noticeBad = true;
            selected = 0; scroll = 0; selection = scrollShown = 0;
            changed();
            return;
        }
        auto palette = read(L"appearance", L"palette", L"aether");
        bool builtIn = palette == L"light" || palette == L"material" || palette == L"clarity";
        // Format 2 (theme_pack.hpp v2Keys): one section per part of the screen, in this order.
        std::string ini = "[theme]\nformat=2\nname=" + utf8(name) + "\n";
        if (!themepack::trim(editAuthor).empty()) ini += "author=" + utf8(themepack::trim(editAuthor)) + "\n";
        if (!themepack::trim(editDescription).empty()) ini += "description=" + utf8(themepack::trim(editDescription)) + "\n";
        std::vector<std::pair<std::wstring, std::string>> parts = {{L"colors", ""}, {L"fonts", ""},   {L"surfaces", ""}, {L"panel", ""},
                                                                   {L"launcher", ""}, {L"windows", ""}, {L"wallpaper", ""}};
        auto put = [&](const std::wstring& section, const std::wstring& key, const std::wstring& value) {
            for (auto& [part, lines] : parts)
                if (part == section) lines += utf8(key) + "=" + utf8(value) + "\n";
        };
        put(L"colors", L"palette", builtIn ? palette : std::wstring(L"custom"));
        for (const auto& [section, key] : themepack::allowedKeys()) {
            std::wstring sectionName = section, keyName = key;
            if (keyName == L"palette" || sectionName == L"wallpapers" || keyName == L"panelLogoIcon" || keyName == L"panelLogoImage") continue; // below
            const auto* field = themepack::fieldFor(section, key);
            const auto* v2 = themepack::v2Of(sectionName, keyName);
            if (!field || !v2) continue;
            bool colour = field->key == L"background" || field->key == L"foreground" || field->key == L"accent" || field->key == L"muted";
            if (colour && builtIn) continue;
            auto value = read(section, field->key, field->fallback);
            if (field->key == L"panelOrder") value = themepack::withoutWidgets(value); // the tray widgets on the bar are the user's
            if (field->key == L"panelZones") value = themepack::coreZones(value);
            if (!colour && value == field->fallback) continue;
            if (!valid(*field, value)) continue;
            put(v2->section, v2->key, value);
        }
        std::error_code error;
        std::filesystem::path root = userThemes(), folder = root / folderNameFor(name);
        if (std::filesystem::exists(folder, error)) {
            if (mode == SaveAsk) {
                themeConflict = true;
                notice = tr::pick(L"A theme with this name already exists: replace it or keep both", L"Тема с таким названием уже есть: заменить или оставить обе");
                selected = 4; scroll = 0; selection = scrollShown = 0; // the first of the two question rows
                changed();
                return;
            }
            if (mode == SaveReplace) {
                std::filesystem::remove_all(folder, error); // only <user themes>\<sanitised name>: folderNameFor() leaves no separators or ..
                if (error) {
                    notice = tr::pick(L"Cannot replace the old theme (a file in it is in use)", L"Не удалось заменить старую тему (файл занят)");
                    noticeBad = true;
                    changed();
                    return;
                }
            } else
                for (int n = 2; std::filesystem::exists(folder, error) && n < 100; ++n) folder = root / (folderNameFor(name) + L"-" + std::to_wstring(n));
        }
        themeConflict = false;
        if (!std::filesystem::create_directories(folder, error) && error) {
            notice = tr::pick(L"Cannot create the theme folder", L"Не удалось создать папку темы");
            noticeBad = true;
            changed();
            return;
        }
        bool wallpaperCopied = false;
        if (editWallpaper) {
            auto source = wallpaperSource();
            if (!source.empty()) {
                auto target = folder / (L"wallpaper" + themepack::lower(std::filesystem::path(source).extension().wstring()));
                if (CopyFileW(source.c_str(), target.c_str(), TRUE)) {
                    wallpaperCopied = true;
                    put(L"wallpaper", L"default", target.filename().wstring());
                    auto fit = read(L"wallpapers", L"fit", L"fill");
                    if (fit != L"fill") put(L"wallpaper", L"fit", fit);
                }
            }
            for (int desktop = 1; desktop <= 9; ++desktop) { // the desktops with a picture of their own go in too (wallpaper-3.jpg)
                auto key = std::to_wstring(desktop);
                wchar_t own[MAX_PATH * 2]{};
                if (!ExpandEnvironmentStringsW(read(L"wallpapers", key, L"").c_str(), own, MAX_PATH * 2) || !*own) continue;
                if (!themepack::pictureName(own) || !themepack::fileSizeAtMost(own, themepack::MaxWallpaperBytes)) continue;
                auto target = folder / (L"wallpaper-" + key + themepack::lower(std::filesystem::path(own).extension().wstring()));
                if (CopyFileW(own, target.c_str(), TRUE)) put(L"wallpaper", L"desktop" + key, target.filename().wstring());
            }
        }
        if (read(L"appearance", L"panelLogoIcon", L"0") == L"1") { // the logo picture the panel shows goes into the pack as logo.<ext>
            auto source = logoicon::shownPath(host.config);
            auto target = folder / (L"logo" + themepack::lower(std::filesystem::path(source).extension().wstring()));
            if (themepack::pictureName(target.filename().wstring()) && themepack::fileSizeAtMost(source, themepack::MaxLogoBytes) &&
                CopyFileW(source.c_str(), target.c_str(), TRUE))
                put(L"panel", L"logoImage", target.filename().wstring());
        }
        for (const auto& [part, lines] : parts)
            if (!lines.empty()) ini += "\n[" + utf8(part) + "]\n" + lines;
        std::wstring file = (folder / L"theme.ini").wstring();
        HANDLE handle = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        DWORD written = 0;
        bool wrote = handle != INVALID_HANDLE_VALUE && WriteFile(handle, ini.data(), (DWORD)ini.size(), &written, nullptr) && written == ini.size();
        if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
        if (!wrote) {
            std::filesystem::remove_all(folder, error);
            notice = tr::pick(L"Cannot write theme.ini", L"Не удалось записать theme.ini");
            noticeBad = true;
            changed();
            return;
        }
        bool preview = device && device->factories() && themepreview::savePng(device->d2dFactory, folder / L"preview.png", mockColours());
        reloadThemes();
        closeThemeEditor();
        notice = tr::pick(L"Theme saved: ", L"Тема сохранена: ") + folder.filename().wstring() +
                 (preview ? L"" : tr::pick(L" (no preview picture)", L" (без картинки-превью)")) + (wallpaperCopied ? L"" : L"");
        for (size_t index = 0; index < packs.size(); ++index)
            if (packs[index].id == themepack::lower(folder.filename().wstring())) selected = (int)index + 1; // the first row is "Create"
        ensureVisible();
        changed();
    }
    std::wstring exeFolder() const {
        wchar_t module[32768];
        GetModuleFileNameW(nullptr, module, 32768);
        return parentFolder(module);
    }
    std::wstring userThemes() const { return parentFolder(host.config) + L"\\themes"; }
    const themepack::Pack* packOf(const std::wstring& id) const {
        for (const auto& pack : packs) if (pack.id == id) return &pack;
        return nullptr;
    }
    bool sameValue(const std::wstring& a, const std::wstring& b) const { return themepack::lower(a) == themepack::lower(b); }
    void markThemes() {
        themeOn.assign(packs.size(), 0);
        for (size_t index = 0; index < packs.size(); ++index) {
            bool all = packs[index].problem.empty() && !packs[index].changes.empty();
            auto current = [&](const wchar_t* section, const wchar_t* key) { return read(section, key, L""); };
            for (const auto& change : themepack::forCurrent(packs[index].changes, current)) // what the locks leave of it
                if (all && !themepack::sameAsTheme(change.section, change.key, read(change.section, change.key, L"\x01"), change.value)) all = false;
            themeOn[index] = all;
        }
    }
    void rebuildRows() {
        std::wstring section, key;
        if (selected >= 0 && selected < (int)themeRows.size()) section = themeRows[selected].section, key = themeRows[selected].key;
        themeRows.clear();
        themeRows.push_back({ThemesGroup, L"@themes", L"new", L"", Kind::Action});
        for (const auto& pack : packs) themeRows.push_back({ThemesGroup, L"@theme", pack.id, pack.shownName(tr::russian()), Kind::Action});
        for (auto key : {L"themeKeepWallpaper", L"themeKeepPanel", L"themeKeepFont"}) // the locks: ordinary switches of the INI, shown in the gallery
            themeRows.push_back({ThemesGroup, L"appearance", key, L"0", Kind::Toggle});
        if (!lookBefore.empty()) themeRows.push_back({ThemesGroup, L"@themes", L"undo", L"", Kind::Action});
        themeRows.push_back({ThemesGroup, L"@themes", L"default", L"", Kind::Action});
        themeRows.push_back({ThemesGroup, L"@themes", L"folder", L"", Kind::Action});
        selected = std::clamp(selected, 0, (int)themeRows.size() - 1);
        for (int index = 0; index < (int)themeRows.size(); ++index)
            if (themeRows[index].section == section && themeRows[index].key == key) selected = index;
        markThemes();
    }
    void reloadThemes() {
        std::vector<std::pair<std::filesystem::path, bool>> roots = {{exeFolder() + L"\\themes", false}};
        if (!sameValue(userThemes(), roots[0].first.wstring())) roots.push_back({userThemes(), true});
        packs = themepack::scan(roots);
        bool russian = tr::russian();
        std::stable_sort(packs.begin(), packs.end(), [&](const themepack::Pack& a, const themepack::Pack& b) {
            return themepack::lower(a.shownName(russian)) < themepack::lower(b.shownName(russian)); // the order the user reads
        });
        gallery.clear();
        themeRows.clear();
        rebuildRows();
    }
    // Takes the current values of every key a theme can set (once per visit: "go back" returns to the look before the first theme).
    void rememberLook() {
        if (!lookBefore.empty()) return;
        for (const auto& [section, key] : themepack::allowedKeys())
            if (const auto* field = themepack::fieldFor(section, key)) lookBefore.push_back({section, field->key, read(section, field->key, field->fallback)});
        rebuildRows();
    }
    // ---- Windows' dark/light mode follows the theme when the user switched that on (windows_mode.hpp). The switch is the
    // user's own setting and not a key of a theme pack; the mode Windows had is remembered in the INI the first time.
    bool followsWindowsMode() const { return read(L"appearance", L"themeWindowsMode", L"0") == L"1"; }
    winmode::Snapshot windowsModeNow() const { return winmode::read(HKEY_CURRENT_USER, winmode::key().c_str()); }
    // The mode to give back is the user's own latest choice (13.11.2026): it is taken again whenever Windows is no longer in the
    // mode the last theme set (`windowsModeSet`), i.e. the user switched it by hand since.
    void rememberWindowsMode() {
        auto now = windowsModeNow();
        winmode::Snapshot ours;
        bool known = winmode::parse(read(L"appearance", L"windowsModeSet", L""), ours);
        if (!read(L"appearance", L"windowsModeBefore", L"").empty() && known && ours == now) return; // still the mode a theme set
        queue(L"appearance", L"windowsModeBefore", winmode::format(now));
    }
    void applyWindowsMode(const std::vector<themepack::Change>& changes) {
        if (!followsWindowsMode()) return;
        std::wstring palette, background;
        for (const auto& change : changes) {
            if (change.section != L"appearance") continue;
            if (change.key == L"palette") palette = change.value;
            else if (change.key == L"background") background = change.value;
        }
        auto mode = winmode::modeOf(palette, background);
        if (mode == winmode::Mode::Keep) return;
        rememberWindowsMode();
        auto target = winmode::forMode(mode, windowsModeNow());
        winmode::applyAsync(target);
        queue(L"appearance", L"windowsModeSet", winmode::format(target));
    }
    bool windowsModeRemembered() const {
        winmode::Snapshot before;
        return winmode::parse(read(L"appearance", L"windowsModeBefore", L""), before);
    }
    // Gives Windows the mode it had before the first theme changed it; false when nothing was remembered.
    bool restoreWindowsMode() {
        winmode::Snapshot before;
        if (!winmode::parse(read(L"appearance", L"windowsModeBefore", L""), before)) return false;
        winmode::applyAsync(before);
        queue(L"appearance", L"windowsModeBefore", L"");
        queue(L"appearance", L"windowsModeSet", L"");
        return true;
    }
    void applyChanges(const std::vector<themepack::Change>& changes, const std::wstring& origin) {
        auto current = [&](const wchar_t* section, const wchar_t* key) { return read(section, key, L""); };
        for (const auto& change : themepack::forCurrent(changes, current)) queue(change.section, change.key, change.value, origin); // the user's tray widgets on the bar stay
        markThemes();
    }
    void themeActivate(const Field& field) {
        notice.clear(); noticeBad = false;
        if (field.section == L"@themes" && field.key == L"folder") {
            auto folder = userThemes();
            CreateDirectoryW(folder.c_str(), nullptr);
            run(window, folder);
            return;
        }
        if (field.section == L"@themes" && field.key == L"undo") {
            auto back = lookBefore;
            lookBefore.clear();
            applyChanges(back, L"theme/undo");
            restoreWindowsMode();
            rebuildRows();
            notice = tr::pick(L"The look before the themes is back", L"Прежнее оформление возвращено");
            return;
        }
        if (field.section == L"@themes" && field.key == L"default") {
            rememberLook();
            applyChanges(themepack::defaultLook(), L"theme/default");
            applyWindowsMode(themepack::defaultLook());
            notice = tr::pick(L"Default look applied", L"Оформление по умолчанию применено");
            return;
        }
        if (field.section == L"@themes" && field.key == L"new") { openThemeEditor(); return; }
        const auto* pack = packOf(field.key);
        if (!pack) return;
        if (!pack->problem.empty()) {
            notice = tr::pick(L"This theme cannot be applied: ", L"Эту тему нельзя применить: ") + pack->problem;
            noticeBad = true;
            return;
        }
        rememberLook();
        applyChanges(pack->changes, L"theme/" + pack->id);
        applyWindowsMode(pack->changes);
        notice = tr::pick(L"Theme applied: ", L"Тема применена: ") + pack->name;
    }
    // "licenses" sits next to the program in the shipped package; a development build has none.
    void openAbout(const std::wstring& key) {
        std::wstring target;
        if (key == L"privacy") target = L"https://marksheindes.github.io/notnow-privacy/";
        else if (key == L"buy") target = license::StorePage; // the product page in the Store app: Buy is there
        else if (key == L"data") target = storepkg::realFolder(parentFolder(host.config)); // a Store copy keeps it in the package's private AppData
        else if (key == L"save") return saveSettingsFile();
        else if (key == L"load") return loadSettingsFile();
        else {
            wchar_t module[32768];
            GetModuleFileNameW(nullptr, module, 32768);
            target = parentFolder(module) + L"\\licenses";
            if (GetFileAttributesW(target.c_str()) == INVALID_FILE_ATTRIBUTES) {
                notice = tr::pick(L"This build has no licenses folder", L"В этой сборке нет папки licenses");
                noticeBad = true;
                return;
            }
        }
        run(window, target);
    }
    // A file dialog for the settings copy; `save` = "save as" (asks before replacing), else "open" (the file must exist). "" = cancelled.
    std::wstring askSettingsFile(bool save) {
        IFileDialog* dialog = nullptr;
        if (FAILED(CoCreateInstance(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return L"";
        COMDLG_FILTERSPEC filters[] = {{L"NotNow (*.ini)", L"*.ini"}};
        dialog->SetFileTypes(1, filters);
        dialog->SetDefaultExtension(L"ini");
        if (save) dialog->SetFileName(L"NotNow-settings.ini");
        { // the first time Windows has no "last folder" for us and opens System32: start in the user's Documents
            IShellItem* folder = nullptr;
            if (SUCCEEDED(SHGetKnownFolderItem(FOLDERID_Documents, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(&folder)))) {
                dialog->SetDefaultFolder(folder);
                folder->Release();
            }
        }
        dialog->SetTitle(save ? tr::pick(L"Save settings to a file…", L"Сохранить настройки в файл…") : tr::pick(L"Load settings from a file…", L"Загрузить настройки из файла…"));
        FILEOPENDIALOGOPTIONS options = 0;
        dialog->GetOptions(&options);
        dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | (save ? FOS_OVERWRITEPROMPT : FOS_FILEMUSTEXIST));
        std::wstring path;
        IShellItem* item = nullptr;
        if (SUCCEEDED(dialog->Show(window)) && SUCCEEDED(dialog->GetResult(&item))) {
            PWSTR text = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &text))) {
                path = text;
                CoTaskMemFree(text);
            }
            item->Release();
        }
        dialog->Release();
        return path;
    }
    // About > "Save settings to a file…": a copy of the ini (the Store build removes its settings together with the app).
    void saveSettingsFile() {
        auto path = askSettingsFile(true);
        if (path.empty()) return;
        flush(); // edits that wait for their write go into the copy too
        noticeBad = !CopyFileW(host.config, path.c_str(), FALSE);
        notice = noticeBad ? tr::pick(L"Could not write the settings file", L"Не удалось записать файл настроек") : tr::pick(L"Settings saved to the file", L"Настройки сохранены в файл");
    }
    // An ini with at least one section (UTF-16 as NotNow writes it, or UTF-8 from Notepad: it is converted after loading, R38); anything else is refused.
    static bool looksLikeSettings(const std::wstring& path) {
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER size{};
        bool sane = GetFileSizeEx(file, &size) && size.QuadPart > 8 && size.QuadPart < (16 << 20);
        CloseHandle(file);
        if (!sane || configLooksBroken(path)) return false;
        wchar_t names[256]{};
        return GetPrivateProfileSectionNamesW(names, 256, path.c_str()) > 2;
    }
    // The first value of a file about to be loaded that the settings would refuse (R40); empty when all are fine.
    std::wstring badValueIn(const std::wstring& path) const {
        for (auto& field : fields()) {
            if (field.kind == Kind::Action || field.kind == Kind::Indicator) continue;
            wchar_t text[4200]{};
            static const wchar_t marker[] = L"@none@";
            GetPrivateProfileStringW(field.section.c_str(), field.key.c_str(), marker, text, 4200, path.c_str());
            if (!wcscmp(text, marker)) continue;
            if (!valid(field, text)) return field.section + L"/" + field.key;
            if (field.section == L"keys" && field.key == L"emergency") {
                UINT modifiers = 0, key = 0;
                if (!parseHotkey(text, modifiers, key) || !safeOptionalHotkey(modifiers, key)) return field.section + L"/" + field.key;
            }
        }
        return L"";
    }
    // About > "Load settings from a file…": replaces the ini in one atomic step, keeps the old one as `.before-load.bak`, then every window reloads.
    void loadSettingsFile() {
        auto path = askSettingsFile(false);
        if (path.empty()) return;
        if (!looksLikeSettings(path)) {
            notice = tr::pick(L"This is not a NotNow settings file", L"Это не файл настроек NotNow");
            noticeBad = true;
            return;
        }
        if (auto bad = badValueIn(path); !bad.empty()) {
            notice = tr::pick(L"The file has a value NotNow does not accept: ", L"В файле значение, которое NotNow не принимает: ") + bad;
            noticeBad = true;
            return;
        }
        flush();
        auto backup = std::wstring(host.config) + L".before-load.bak";
        ConfigTransaction transaction(host.config);
        bool done = transaction.begin() && CopyFileW(host.config, backup.c_str(), FALSE) &&
                    CopyFileW(path.c_str(), transaction.workingPath().c_str(), FALSE) && iniunicode::ensure(transaction.workingPath()) && transaction.commit();
        noticeBad = !done;
        notice = done ? tr::pick(L"Settings loaded. The old ones are kept as notnow.ini.before-load.bak; the emergency shortcut changes after a restart",
                                 L"Настройки загружены. Прежние сохранены в notnow.ini.before-load.bak; аварийное сочетание сменится после перезапуска")
                      : tr::pick(L"Could not write the settings file", L"Не удалось записать файл настроек");
        if (done) {
            drafts.clear();
            PostMessageW(host.window, EV_COMMAND, ReloadConfig, 0);
        }
    }
    bool editor = false;
    int editIndex = -1;                  // index in ruleList, -1 for a new rule
    std::wstring notice;                 // a message that floats above the list (validation, hints, results)
    bool noticeBad = false;              // drawn as an error
    int workspaceCount() const { return number(host.config, L"windows", L"workspaces", 5, 1, 9); }
    int ruleIndex(const std::wstring& name) const {
        for (size_t index = 0; index < ruleList.size(); ++index)
            if (rules::sameName(ruleList[index].name, name)) return (int)index;
        return -1;
    }
    static std::wstring floatingWord(int floating) { return floating < 0 ? L"keep" : floating ? L"float" : L"tile"; }
    std::wstring ruleValue(const std::wstring& key) const {
        const auto& rule = ruleDraft;
        if (key == L"name") return rule.name;
        if (key == L"process") return rule.process;
        if (key == L"class") return rule.cls;
        if (key == L"title") return rule.title;
        if (key == L"floating") return floatingWord(rule.floating);
        if (key == L"workspace") return std::to_wstring(rule.workspace);
        if (key == L"monitor") return std::to_wstring(rule.monitor);
        if (key == L"width") return std::to_wstring(rule.width);
        if (key == L"height") return std::to_wstring(rule.height);
        if (key == L"pin") return rule.pin ? L"1" : L"0";
        if (key == L"ignore") return rule.ignore ? L"1" : L"0";
        return L"";
    }
    void setRuleValue(const std::wstring& key, const std::wstring& value) {
        auto& rule = ruleDraft;
        if (key == L"name") rule.name = value;
        else if (key == L"process") rule.process = value;
        else if (key == L"class") rule.cls = value;
        else if (key == L"title") rule.title = value;
        else if (key == L"floating") rule.floating = value == L"float" ? 1 : value == L"tile" ? 0 : -1;
        else if (key == L"workspace") rule.workspace = std::stoi(value);
        else if (key == L"monitor") rule.monitor = std::stoi(value);
        else if (key == L"width") rule.width = std::stoi(value);
        else if (key == L"height") rule.height = std::stoi(value);
        else if (key == L"pin") rule.pin = value == L"1";
        else if (key == L"ignore") rule.ignore = value == L"1";
    }
    // "notepad.exe · Notepad*  →  Floating · workspace 2 · 60×40 %"
    static std::wstring describeRule(const rules::Rule& rule) {
        std::wstring match;
        auto part = [&](const std::wstring& text) {
            if (text.empty() || text == L"*") return;
            if (!match.empty()) match += L" · ";
            match += text;
        };
        part(rule.process);
        part(rule.cls);
        part(rule.title.empty() || rule.title == L"*" ? L"" : L"“" + rule.title + L"”");
        std::wstring action;
        auto add = [&](const std::wstring& text) {
            if (!action.empty()) action += L" · ";
            action += text;
        };
        if (rule.ignore) add(tr::pick(L"ignored", L"пропускается"));
        else {
            if (rule.floating == 1) add(tr::pick(L"floating", L"плавающее"));
            if (rule.floating == 0) add(tr::pick(L"tiled", L"в авто-раскладке"));
            if (rule.workspace) add(tr::pick(L"desktop ", L"рабочий стол ") + std::to_wstring(rule.workspace));
            if (rule.monitor) add(tr::pick(L"monitor ", L"монитор ") + std::to_wstring(rule.monitor));
            if (rule.width || rule.height)
                add((rule.width ? std::to_wstring(rule.width) : std::wstring(L"–")) + L"×" +
                    (rule.height ? std::to_wstring(rule.height) : std::wstring(L"–")) + L" %");
            if (rule.pin) add(tr::pick(L"pinned", L"закреплено"));
        }
        if (match.empty()) match = L"*";
        return action.empty() ? match : match + L"  →  " + action;
    }
    std::wstring ruleSummary(const std::wstring& name) const {
        int index = ruleIndex(name);
        return index < 0 ? L"" : describeRule(ruleList[index]);
    }
    void rebuildRuleRows() {
        ruleRows.clear();
        auto row = [&](const wchar_t* section, const wchar_t* key, Kind kind, int low = 0, int high = 0,
                       std::vector<std::wstring> options = {}) {
            ruleRows.push_back({RulesGroup, section, key, L"", kind, low, high, std::move(options)});
        };
        if (!editor) {
            for (const auto& rule : ruleList) ruleRows.push_back({RulesGroup, L"@rules", rule.name, L"", Kind::Text});
            row(L"@rulesaction", L"add", Kind::Action);
            row(L"@rulesaction", L"test", Kind::Action);
            return;
        }
        row(L"@rule", L"name", Kind::Text);
        row(L"@rule", L"process", Kind::Text);
        row(L"@rule", L"class", Kind::Text);
        row(L"@rule", L"title", Kind::Text);
        row(L"@rule", L"capture", Kind::Action);
        row(L"@rule", L"floating", Kind::Choice, 0, 0, {L"keep", L"tile", L"float"});
        row(L"@rule", L"workspace", Kind::Number, 0, 9);
        row(L"@rule", L"monitor", Kind::Number, 0, 8);
        row(L"@rule", L"width", Kind::Number, 0, 100);
        row(L"@rule", L"height", Kind::Number, 0, 100);
        row(L"@rule", L"pin", Kind::Toggle);
        row(L"@rule", L"ignore", Kind::Toggle);
        row(L"@rule", L"save", Kind::Action);
        if (editIndex >= 0) row(L"@rule", L"delete", Kind::Action);
        row(L"@rule", L"cancel", Kind::Action);
    }
    void clearRuleDrafts() {
        for (auto item = drafts.begin(); item != drafts.end();) item = item->first.rfind(L"@rule/", 0) == 0 ? drafts.erase(item) : std::next(item);
        for (auto item = invalid.begin(); item != invalid.end();) item = item->first.rfind(L"@rule/", 0) == 0 ? invalid.erase(item) : std::next(item);
    }
    void reloadRules() {
        editor = false;
        editIndex = -1;
        ruleList = rules::load(host.config, workspaceCount());
        rebuildRuleRows();
    }
    void proposeRule(const Field& field, const std::wstring& value) {
        auto name = path(field.section, field.key);
        bool accepted = valid(field, value);
        if (accepted && field.key == L"name") accepted = value.empty() || rules::validName(value);
        if (accepted && (field.key == L"process" || field.key == L"class" || field.key == L"title")) accepted = rules::validPattern(value);
        notice.clear(); noticeBad = false;
        if (!accepted) {
            drafts[name] = value; // what was typed stays on screen, marked as wrong, until it is fixed or the editor closes
            invalid[name] = true;
        } else {
            drafts.erase(name);
            invalid.erase(name);
            setRuleValue(field.key, value);
        }
        changed();
    }
    void openEditor(int index) {
        cancelEdit();
        clearRuleDrafts();
        editor = true;
        editIndex = index;
        ruleDraft = index >= 0 && index < (int)ruleList.size() ? ruleList[index] : rules::Rule{};
        failed = false;
        notice.clear(); noticeBad = false;
        selected = scroll = 0;
        selection = scrollShown = 0;
        transition = 0;
        rebuildRuleRows();
        changed();
    }
    void closeEditor() {
        cancelEdit();
        clearRuleDrafts();
        editor = false;
        notice.clear(); noticeBad = false;
        rebuildRuleRows();
        selected = std::clamp(editIndex >= 0 ? editIndex : (int)ruleList.size(), 0, std::max(0, (int)ruleRows.size() - 1));
        editIndex = -1;
        selection = (float)selected;
        scroll = std::min(scroll, selected);
        ensureVisible();
        scrollShown = (float)scroll;
        transition = 0;
        changed();
    }
    // One atomic write of the whole list (rules_store.hpp); on failure the file is unchanged and the list is read back.
    bool commitRules(const std::vector<rules::Rule>& updated) {
        auto backup = std::wstring(host.config) + L".before-settings.bak";
        CopyFileW(host.config, backup.c_str(), FALSE);
        bool saved = rules::save(host.config, updated, workspaceCount());
        failed = !saved;
        ruleList = saved ? updated : rules::load(host.config, workspaceCount());
        if (saved) PostMessageW(host.window, EV_COMMAND, ReloadConfig, 0); // the windows module reloads the rules at once
        rebuildRuleRows();
        return saved;
    }
    void moveRule(int index, int direction) {
        auto updated = ruleList;
        if (!rules::move(updated, (size_t)index, direction)) return;
        if (commitRules(updated)) selected = index + direction;
        ensureVisible();
        changed();
    }
    void deleteRule(int index) {
        if (index < 0 || index >= (int)ruleList.size()) return;
        auto updated = ruleList;
        updated.erase(updated.begin() + index);
        bool wasEditing = editor;
        if (commitRules(updated)) {
            if (wasEditing) {
                editor = false;
                clearRuleDrafts();
                editIndex = -1;
                rebuildRuleRows();
            }
            selected = std::clamp(index, 0, std::max(0, (int)ruleRows.size() - 1));
        }
        ensureVisible();
        changed();
    }
    void confirmDelete(int index) {
        if (index < 0 || index >= (int)ruleList.size()) return;
        std::vector<ui::MenuItem> items(2);
        items[0].id = 1;
        items[0].label = tr::pick(L"Delete rule", L"Удалить правило");
        items[0].detail = ruleList[index].name;
        items[0].danger = true;
        items[1].id = 2;
        items[1].label = tr::get(tr::Cancel);
        RECT client = pane();
        auto row = rowBox(std::clamp(selected, 0, std::max(0, count() - 1)), client);
        POINT anchor{row.right, row.bottom};
        screenPoint(anchor);
        ui::MenuPlacement placement;
        placement.at = anchor;
        popupOpen = true;
        accessibilitySync();
        int result = ui::popup(*device, style, window, items, placement);
        popupOpen = false;
        SetForegroundWindow(window);
        SetFocus(window);
        if (result == 1) deleteRule(index);
        changed();
    }
    static const wchar_t* problemText(rules::Problem problem) {
        using rules::Problem;
        switch (problem) {
        case Problem::Name: return tr::pick(L"The name must be 1–64 characters, without [ ]", L"Название: 1–64 символа, без [ ]");
        case Problem::Duplicate: return tr::pick(L"A rule with this name already exists", L"Правило с таким названием уже есть");
        case Problem::Pattern: return tr::pick(L"A pattern has unusable characters", L"В шаблоне недопустимые символы");
        case Problem::Everything:
            return tr::pick(L"Name a program, a class or a title: a rule for everything is not allowed",
                            L"Укажите программу, класс или заголовок: правило для всего не допускается");
        case Problem::Number: return tr::pick(L"A number is out of range", L"Число вне допустимого диапазона");
        default: return L"";
        }
    }
    void saveEditor() {
        for (const auto& item : invalid)
            if (item.first.rfind(L"@rule/", 0) == 0) {
                notice = tr::pick(L"Fix the highlighted fields first", L"Сначала исправьте выделенные поля"); noticeBad = true;
                changed();
                return;
            }
        auto draft = ruleDraft;
        auto others = ruleList;
        if (editIndex >= 0 && editIndex < (int)others.size()) others.erase(others.begin() + editIndex);
        if (draft.name.empty())
            draft.name = rules::uniqueName(others, draft.process != L"*" && !draft.process.empty() ? draft.process
                                                   : draft.cls != L"*" && !draft.cls.empty() ? draft.cls : draft.title);
        auto problem = rules::check(draft, others, workspaceCount());
        if (problem != rules::Problem::None) {
            notice = problemText(problem); noticeBad = true;
            changed();
            return;
        }
        auto updated = ruleList;
        int where = editIndex;
        if (where >= 0 && where < (int)updated.size()) updated[where] = draft;
        else {
            where = (int)updated.size();
            updated.push_back(draft);
        }
        if (!commitRules(updated)) {
            changed(); // the failure pill says so; the editor stays open with the draft
            return;
        }
        editIndex = where;
        closeEditor();
    }
    // ---- Picking a window: press on "capture"/"check" and release over any window (the pointer is captured, so the press never
    // reaches the other program). Hooked up through beginDrag / endDrag.
    static std::wstring exeNameOf(DWORD pid) {
        std::wstring name;
        if (auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
            wchar_t file[MAX_PATH * 4];
            DWORD length = MAX_PATH * 4;
            if (QueryFullProcessImageNameW(process, 0, file, &length)) {
                name = file;
                auto slash = name.find_last_of(L"\\/");
                if (slash != std::wstring::npos) name.erase(0, slash + 1);
            }
            CloseHandle(process);
        }
        return name;
    }
    static bool pickRow(const Field& field) {
        return (field.section == L"@rule" && field.key == L"capture") || (field.section == L"@rulesaction" && field.key == L"test");
    }
    void finishPick() {
        POINT point{};
        GetCursorPos(&point);
        HWND target = GetAncestor(WindowFromPoint(point), GA_ROOT);
        DWORD pid = 0;
        if (target) GetWindowThreadProcessId(target, &pid);
        if (!target || !pid || pid == GetCurrentProcessId()) {
            notice = tr::pick(L"Release the button over another program's window", L"Отпустите кнопку над окном другой программы");
            changed();
            return;
        }
        auto process = exeNameOf(pid);
        wchar_t classText[256]{};
        GetClassNameW(target, classText, 256);
        auto text = title(target);
        if (editor) {
            if (!process.empty()) ruleDraft.process = process;
            ruleDraft.cls = classText;
            auto others = ruleList;
            if (editIndex >= 0 && editIndex < (int)others.size()) others.erase(others.begin() + editIndex);
            if (ruleDraft.name.empty()) ruleDraft.name = rules::uniqueName(others, process.empty() ? std::wstring(classText) : process);
            clearRuleDrafts();
            notice = tr::pick(L"Program and class filled in", L"Программа и класс заполнены"); noticeBad = false;
            changed();
            return;
        }
        // Check mode: every rule that matches this window, and which one acts.
        auto hits = rules::allMatches(ruleList, process, classText, text);
        std::vector<ui::MenuItem> items;
        ui::MenuItem head;
        head.id = 0;
        head.disabled = true;
        head.label = process.empty() ? std::wstring(classText) : process;
        head.detail = classText;
        head.description = text;
        items.push_back(head);
        items.push_back(ui::MenuItem::line());
        if (hits.empty()) {
            ui::MenuItem none;
            none.disabled = true;
            none.label = tr::pick(L"No rule matches this window", L"Ни одно правило не подходит к этому окну");
            items.push_back(none);
        }
        for (size_t n = 0; n < hits.size(); ++n) {
            ui::MenuItem hit;
            hit.disabled = true;
            hit.label = ruleList[hits[n]].name;
            hit.detail = n == 0 ? std::wstring(tr::pick(L"✓ applied", L"✓ применяется")) : std::wstring(tr::pick(L"covered by an earlier rule", L"перекрыто выше"));
            hit.description = describeRule(ruleList[hits[n]]);
            items.push_back(hit);
        }
        RECT client = pane();
        auto row = rowBox(std::clamp(selected, 0, std::max(0, count() - 1)), client);
        POINT anchor{row.right, row.bottom};
        screenPoint(anchor);
        ui::MenuPlacement placement;
        placement.at = anchor;
        popupOpen = true;
        accessibilitySync();
        ui::popup(*device, style, window, items, placement);
        popupOpen = false;
        SetForegroundWindow(window);
        SetFocus(window);
        changed();
    }
    // Enter / click on a row of the rules page.
    void ruleActivate(const Field& field) {
        notice.clear(); noticeBad = false;
        if (field.section == L"@rules") openEditor(ruleIndex(field.key));
        else if (field.section == L"@rulesaction" && field.key == L"add") openEditor(-1);
        else if (pickRow(field)) notice = tr::pick(L"Hold the mouse button on this row and release it over a window", L"Зажмите кнопку мыши на этой строке и отпустите над окном");
        else if (field.key == L"save") saveEditor();
        else if (field.key == L"cancel") closeEditor();
        else if (field.key == L"delete") confirmDelete(editIndex);
    }
    // A click on the arrows or the cross at the right end of a rule row; false when it was not on one.
    bool ruleRowClick(const Field& field, int x, const RECT& client) {
        if (field.section != L"@rules") return false;
        int index = ruleIndex(field.key);
        if (index < 0) return false;
        if (x > client.right - (int)style.px(52)) confirmDelete(index);
        else if (x > client.right - (int)style.px(92)) moveRule(index, 1);
        else if (x > client.right - (int)style.px(132)) moveRule(index, -1);
        else return false;
        return true;
    }
    bool ruleListKey(UINT key, bool ctrl) {
        if (editor || selected < 0 || selected >= (int)ruleList.size()) return false;
        if (key == VK_DELETE) { confirmDelete(selected); return true; }
        if (ctrl && (key == VK_UP || key == VK_DOWN)) { moveRule(selected, key == VK_UP ? -1 : 1); return true; }
        return false;
    }
    // One level up (Esc, Backspace, Alt+Left, the "‹" button): rule editor -> rule list -> sections -> out of settings.
    // Back on the section list the cursor stays on the section that was open.
    void back() {
        if (group == 0 && themeEditor) { closeThemeEditor(); return; }
        if (wide && !(group == RulesGroup && editor) && group != WallpapersGroup) return; // the sections are always listed: nothing above
        if (group == RulesGroup && editor) closeEditor();
        else if (group == WallpapersGroup) { // the sub-page goes back to Appearance, on the row that opened it
            selectGroup(0);
            auto rows = entries();
            selected = (int)(std::find(rows.begin(), rows.end(), &wallpapersRow) - rows.begin());
            if (selected >= (int)rows.size()) selected = 0;
            selection = (float)selected;
            ensureVisible(); changed();
        } else if (underMore(group)) { // a page behind "More" goes back to that list, on its own row
            int was = group;
            selectGroup(MoreGroup);
            auto rows = entries();
            for (int i = 0; i < (int)rows.size(); ++i)
                if (rows[i]->key == std::to_wstring(was)) selected = i;
            selection = (float)selected;
            ensureVisible(); changed();
        } else if (group >= 0) {
            int was = group;
            selectGroup(-1);
            selected = rootRow(was);
            selection = (float)selected;
            ensureVisible(); changed();
        } else leave();
    }
    bool bindingsValid() const {
        std::vector<std::pair<UINT, UINT>> used;
        UINT modifier = currentModifier();
        auto reserve = [&](const std::wstring& value, bool optional = false, bool safe = false) {
            if (optional && value.empty()) return true;
            UINT modifiers = 0, key = 0;
            if (!parseHotkey(value, modifiers, key, modifier)) return false;
            if ((optional || safe) && !safeOptionalHotkey(modifiers, key)) return false; // the emergency chord too: a bare key would be swallowed system-wide (R3)
            auto chord = std::make_pair(modifiers, key);
            if (std::find(used.begin(), used.end(), chord) != used.end()) return false;
            used.push_back(chord);
            return true;
        };
        for (auto& field : fields())
            if (field.kind == Kind::Hotkey && !reserve(read(field.section, field.key, field.fallback), field.fallback.empty(), field.key == L"emergency")) return false;
        int count = number(host.config, L"windows", L"workspaces", 5, 1, 9);
        auto candidate = read(L"windows", L"workspaces", L"5");
        if (integer(candidate, 1, 9)) count = std::stoi(candidate);
        for (int index = 1; index <= count; ++index) {
            auto number = std::to_wstring(index);
            if (!reserve(read(L"keys", L"workspace" + number, L"Mod+" + number)) ||
                !reserve(read(L"keys", L"move" + number, L"Mod+Shift+" + number))) return false;
        }
        return true;
    }
    void queue(const std::wstring& section, const std::wstring& key, const std::wstring& value,
               const std::wstring& origin = L"") {
        auto name = path(section, key);
        drafts[name] = value;
        pending[name] = {section, key, value, origin.empty() ? name : origin};
        invalid.erase(name);
        failed = false;
        SetTimer(window, WriteTimer, 300, nullptr);
    }
    void propose(const Field& field, const std::wstring& value) {
        if (field.section == L"@rule") { proposeRule(field, value); return; }
        if (field.section == L"@edit") { proposeEdit(field, value); return; }
        if (field.section == L"@sys") { proposeSys(field, value); return; }
        auto name = path(field.section, field.key);
        drafts[name] = value;
        bool accepted = valid(field, value);
        if (accepted && (field.kind == Kind::Hotkey || field.key == L"modifier" || field.key == L"workspaces"))
            accepted = bindingsValid();
        if (!accepted) {
            for (auto item = pending.begin(); item != pending.end();) {
                if (item->second.origin != name) { ++item; continue; }
                if (item->first != name) drafts.erase(item->first);
                item = pending.erase(item);
            }
            invalid[name] = true;
        } else {
            queue(field.section, field.key, value);
            if (field.section == L"keys" && field.key == L"emergency") // the watcher registers it once at start (R41)
                notice = tr::pick(L"The new emergency shortcut works after NotNow restarts.", L"Новое аварийное сочетание заработает после перезапуска NotNow.");
            if (field.section == L"ui" && field.key == L"language") {
                tr::setLanguage(value);
                flush();
            }
            if (field.section == L"appearance" && field.key == L"themeWindowsMode" && value == L"1") rememberWindowsMode(); // the mode before the first change
            // light, material and clarity colour themselves (skin.hpp): nothing is written to the four colour keys
            if (field.kind == Kind::Preset && field.section == L"appearance")
                for (auto& [key, setting] : themeBundle(value)) queue(L"appearance", key, setting, name);
            if (field.kind == Kind::Preset && field.section == L"appearance" && value == L"aether") {
                const wchar_t* palette[4] = {L"181B24", L"C6D0F5", L"8CAAEE", L"8B91AD"};
                const wchar_t* keys[] = {L"background", L"foreground", L"accent", L"muted"};
                for (int color = 0; color < 4; ++color) queue(L"appearance", keys[color], palette[color], name);
            }
            if (field.kind == Kind::Preset && field.section == L"windows" && value != L"manual") {
                auto preset = tilingPreset(value);
                queue(L"windows", L"layout", L"smart", name);
                queue(L"windows", L"gap", std::to_wstring(preset.gap), name);
                queue(L"windows", L"smartMinWidth", std::to_wstring(preset.width), name);
                queue(L"windows", L"smartMinHeight", std::to_wstring(preset.height), name);
                queue(L"windows", L"smartInsertion", L"auto", name);
            }
            if (field.section == L"windows" && (field.key == L"gap" || field.key == L"layout" ||
                field.key == L"smartMinWidth" || field.key == L"smartMinHeight" || field.key == L"smartInsertion"))
                queue(L"windows", L"preset", L"manual", name);
            if (field.kind == Kind::Color && baseColour(field)) queue(L"appearance", L"palette", L"custom", name); // danger/warning keep the palette
        }
        changed();
    }
    void cancelEdit() { captureHook.stop(); editing = capturing = replace = false; buffer.clear(); }
    void requestReset() {
        if (!resettable()) return;
        std::vector<ui::MenuItem> items(2);
        items[0].id = 1; items[0].label = tr::get(tr::SmartReset); items[0].danger = true;
        items[0].detail = tr::get(tr::SmartResetHint);
        items[1].id = 2; items[1].label = tr::get(tr::Cancel);
        RECT client = pane();
        POINT anchor{client.right - (LONG)style.px(12), (LONG)style.px(52)};
        screenPoint(anchor);
        ui::MenuPlacement placement;
        placement.at = anchor;
        popupOpen = true;
        accessibilitySync();
        int result = ui::popup(*device, style, window, items, placement);
        popupOpen = false;
        if (result == 1) resetSection();
        SetForegroundWindow(window);
        SetFocus(window);
        changed();
    }
    void selectGroup(int next) {
        if (next == ThemesGroup) next = 0; // the theme gallery is the top of Appearance now
        cancelEdit();
        clearRuleDrafts();
        editor = false;
        notice.clear(); noticeBad = false;
        // deeper: from the root into a page, from More into one of its pages, from Appearance into the wallpaper sub-page
        travel = next >= 0 && (group < 0 || (group == MoreGroup && underMore(next)) || next == WallpapersGroup) ? 1.f : -1.f;
        group = next;
        if (next == RulesGroup) reloadRules();
        else ruleRows.clear();
        if (next == DiagnosticsGroup) diagOpen();
        themeEditor = false;
        if (next == 0) reloadThemes();
        else { themeRows.clear(); gallery.clear(); }
        selected = scroll = 0;
        selection = scrollShown = 0;
        transition = 0;
        selectionShown = false;
        if (next == RestoreGroup) autostartKnown = autostart::enabled();
        changed();
    }
public:
    void ensureVisible() {
        int maxScroll = std::max(0, count() - visibleRows);
        if (selected < scroll) scroll = selected;
        if (selected >= scroll + visibleRows) scroll = selected - visibleRows + 1;
        scroll = std::clamp(scroll, 0, maxScroll);
        scrollShown = std::clamp(scrollShown, 0.f, (float)maxScroll);
    }
private:
    int at(int y) const {
        if (!heights.empty()) {
            float at = y - listTop() + scrollShown * rowHeight;
            for (int row = 0; row < (int)heights.size(); ++row) {
                if (at < heights[row]) return y >= listTop() && at >= 0 && row < count() ? row : -1;
                at -= heights[row];
            }
            return -1;
        }
        int index = (int)((y - listTop()) / (float)rowHeight + scrollShown);
        return y >= listTop() && index >= 0 && index < count() ? index : -1;
    }
    RECT rowBox(int index, const RECT& client) const {
        int inset = (int)style.px(ui::space::Small);
        int y = listTop() + (int)(offsetOf((float)index) - scrollShown * rowHeight);
        return {inset, y, client.right - inset, y + heightOf(index)};
    }
    // Theme-aware colour editor; no system common-dialog chrome over the settings page.
    bool pickColor(const Field& field) {
        auto text = value(field);
        filesdialog::Spec dialog{fieldName(field), tr::pick(L"Choose a colour or enter six hex digits.", L"Выберите цвет или введите шесть цифр hex."),
                                tr::pick(L"Apply", L"Применить"), tr::get(tr::Cancel), &text};
        popupOpen = true;
        bool chosen = filesdialog::ask(*device, style, window, dialog);
        popupOpen = false;
        if (chosen) propose(field, text);
        SetForegroundWindow(window);
        SetFocus(window);
        changed();
        return true;
    }
    void editSelected() {
        auto rows = entries();
        if (selected < 0 || selected >= (int)rows.size()) return;
        auto& field = *rows[selected];
        editing = true;
        capturing = field.kind == Kind::Hotkey;
        if (capturing) captureHook.start(window);
        replace = true;
        buffer = value(field);
        changed();
    }
    // The installed font families, asked once (DirectWrite); symbol fonts are left out, the list is sorted without regard to case.
    std::vector<std::wstring> fontFamilies() {
        if (!fontsLoaded) {
            fontsLoaded = true;
            IDWriteFontCollection* fonts = nullptr;
            if (device && device->write && SUCCEEDED(device->write->GetSystemFontCollection(&fonts, FALSE)) && fonts) {
                for (UINT32 index = 0; index < fonts->GetFontFamilyCount(); ++index) {
                    IDWriteFontFamily* family = nullptr;
                    if (FAILED(fonts->GetFontFamily(index, &family)) || !family) continue;
                    IDWriteFont* first = nullptr;
                    bool symbol = false;
                    if (SUCCEEDED(family->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, &first)) && first) {
                        symbol = first->IsSymbolFont() != FALSE;
                        render::release(first);
                    }
                    IDWriteLocalizedStrings* names = nullptr;
                    if (!symbol && SUCCEEDED(family->GetFamilyNames(&names)) && names) {
                        UINT32 at = 0;
                        BOOL has = FALSE;
                        if (FAILED(names->FindLocaleName(L"en-us", &at, &has)) || !has) at = 0;
                        UINT32 length = 0;
                        if (SUCCEEDED(names->GetStringLength(at, &length)) && length) {
                            std::wstring name(length + 1, L'\0');
                            if (SUCCEEDED(names->GetString(at, name.data(), length + 1))) {
                                name.resize(length);
                                fontNames.push_back(name);
                            }
                        }
                        render::release(names);
                    }
                    render::release(family);
                }
                render::release(fonts);
            }
            std::sort(fontNames.begin(), fontNames.end(), [](const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
            fontNames.erase(std::unique(fontNames.begin(), fontNames.end()), fontNames.end());
        }
        return fontNames;
    }
    static std::wstring fontLabel(const Field& field, const std::wstring& value) {
        if (value.empty() && field.key == L"monoFont") return tr::pick(L"Automatic", L"Автоматически");
        return value;
    }
    void choose(const Field& field, const RECT& client) {
        std::vector<ui::MenuItem> items;
        auto current = value(field);
        std::vector<std::wstring> options = field.options;
        if (field.kind == Kind::Font) {
            options = fontFamilies();
            if (field.key == L"monoFont") options.insert(options.begin(), L"");
            if (std::find(options.begin(), options.end(), current) == options.end()) options.push_back(current); // set by hand: still listed and ticked
        }
        bool layouts = field.section == L"windows" && field.key == L"layout"; // R7: the four simple layouts, the others only when already chosen
        if (layouts)
            options.erase(std::remove_if(options.begin(), options.end(), [&](const std::wstring& option) { return !simpleLayout(option) && option != current; }),
                          options.end());
        for (size_t index = 0; index < options.size(); ++index) {
            ui::MenuItem item;
            item.id = (int)index + 1;
            item.label = field.kind == Kind::Font ? fontLabel(field, options[index]) : choiceLabel(field, options[index]);
            if (options[index] == current) item.detail = L"✓";
            if (field.section == L"windows" && field.key == L"layout" && options[index] == L"ribbon") item.description = tr::get(tr::RibbonHint);
            if (field.section == L"windows" && field.key == L"layout" && options[index] == L"groups") item.description = tr::get(tr::GroupsHint);
            items.push_back(item);
        }
        auto row = rowBox(selected, client);
        POINT position{row.right, row.bottom};
        screenPoint(position);
        ui::MenuPlacement placement;
        placement.at = position;
        popupOpen = true;
        accessibilitySync();
        int result = ui::popup(*device, style, window, items, placement);
        popupOpen = false;
        if (result > 0 && result <= (int)options.size()) propose(field, options[result - 1]);
        SetForegroundWindow(window);
        SetFocus(window);
        changed();
    }

public:
    bool active = false, returning = false, popupOpen = false, dragging = false, picking = false;
    // The settings window (settings_window.hpp): the sections are listed beside the page, so there is no root list, no back
    // arrow and no folded "More settings". The page draws at `originX` and its `client` rectangles are `pane()` (the window
    // without the list); the host passes pointer x already minus `originX`.
    bool wide = false;
    int originX = 0;
    bool typing() const { return editing || capturing; }
    RECT pane() const {
        RECT client{};
        GetClientRect(window, &client);
        client.right = std::max<LONG>(0, client.right - originX);
        return client;
    }
    void screenPoint(POINT& point) const {
        point.x += originX;
        ClientToScreen(window, &point);
    }
    bool fontsLoaded = false;
    std::vector<std::wstring> fontNames;
    int group = -1, selected = 0, visibleRows = 9, top = 108, rowHeight = 50;
    bool cardDrawn = false; // set by the host: its target is a glass flyout with the card already drawn (style.glass can change live, the launcher target cannot)
    float transition = 1;
    float unfolding = 1; // 0..1 while the rows under "More settings" come in (Open, one group; block L5)
    float travel = 1; // +1: the new page came from deeper in the tree (slides in from the right), -1: one level up (from the left)
    ui::Style style;
    void init(const Host& owner, HWND target, render::Device& renderer, void (*animate)()) {
        host = owner; window = target; device = &renderer; wake = animate;
        accessible.attach(window);
        refresh();
    }
    void refresh() { style.init(host.config, GetDpiForWindow(window)); changed(); }
    std::vector<const Field*> entries() const {
        std::vector<const Field*> rows;
        if (group == RulesGroup) {
            for (auto& field : ruleRows) rows.push_back(&field);
            return rows;
        }
        if (group == 0 && themeEditor) { // the theme editor takes the whole page of Appearance while it is open
            rows = {&editNameRow, &editAuthorRow, &editDescriptionRow, &editSaveRow}; // Save sits above the colours: no scrolling to reach it
            if (themeConflict) rows.insert(rows.end(), {&editReplaceRow, &editKeepRow});
            for (auto key : {L"background", L"foreground", L"accent", L"muted", L"danger", L"warning"}) // what a theme saves (text size and density are not theme keys)
                if (auto field = appearanceField(key)) rows.push_back(field);
            bool ownWallpaper = !wallpaperSource().empty();
            for (int desktop = 1; desktop <= 9 && !ownWallpaper; ++desktop) ownWallpaper = !read(L"wallpapers", std::to_wstring(desktop), L"").empty();
            if (ownWallpaper) rows.push_back(&editWallpaperRow);
            rows.push_back(&editCancelRow);
            return rows;
        }
        if (group == 0) // the theme gallery first: the look is chosen, then fine-tuned with the settings below
            for (auto& field : themeRows) rows.push_back(&field);
        if (group == MoreGroup) {
            for (auto& field : moreRows)
                if (field.key != L"guide" || read(L"onboarding", L"enabled", L"1") == L"1") rows.push_back(&field);
            return rows;
        }
        if (group == RestoreGroup) { // what NotNow changed, a way back for each, and the way back for everything at once
            rows.push_back(&emergencyRow);
            if (!host.shell) rows.insert(rows.end(), {&sysTaskbarRow, &sysSnapRow, &sysAutostartRow});
            if (!host.shell && read(L"keys", L"modifier", L"win") == L"win") rows.push_back(&giveKeysRow);
            if (windowsModeRemembered()) rows.push_back(&giveModeRow);
            rows.push_back(&restoreRow);
            return rows;
        }
        auto fieldOf = [](const wchar_t* section, const wchar_t* key) -> const Field* {
            for (auto& field : fields()) if (field.section == section && field.key == key) return &field;
            return nullptr;
        };
        if (group == DiagnosticsGroup) {
            for (auto& field : diagRows) rows.push_back(&field);
            if (!gathered) rows.push_back(&diagCollectRow);
            return rows;
        }
        if (group == AboutGroup) {
            rows = {&aboutVersion, &aboutLicence};
            if (trialDays() > 0) { rows.push_back(&aboutTrial); rows.push_back(&aboutBuy); }
            if (auto language = fieldOf(L"ui", L"language")) rows.push_back(language); // moved here from Appearance (block K)
            rows.push_back(&aboutConfig);
            rows.push_back(&aboutHelp);
            if (read(L"onboarding", L"enabled", L"1") == L"1") rows.push_back(&learningRow);
            rows.push_back(&aboutPrivacy);
            rows.push_back(&aboutLicenses);
            rows.push_back(&aboutMine);
            rows.push_back(&aboutData);
            rows.push_back(&aboutSave);
            rows.push_back(&aboutLoad);
            return rows;
        }
        if (group == AdvancedGroup) // the switches that can take a whole part of the shell away moved here from Panel (block K)
            for (auto key : {std::make_pair(L"explorer", L"startMenu"), std::make_pair(L"modules", L"windows"), std::make_pair(L"modules", L"tray")})
                if (auto field = fieldOf(key.first, key.second)) rows.push_back(field);
        // The wallpaper sub-page lists as many desktops as there are.
        int desktops = group == WallpapersGroup ? number(host.config, L"windows", L"workspaces", 5, 1, 9) : 9;
        // Pinned icons hold internal ids (exe#id); they are managed from the tray itself, so the list is not shown.
        for (auto& field : fields()) {
            if (field.group != group || (field.section == L"tray" && field.key == L"pinned") || offPage(field)) continue;
            if (field.section == L"launcher" && field.key == L"webSearch" && read(L"launcher", L"webEngine", L"google") != L"custom") continue; // the address is only for "Custom"
            if (group == WallpapersGroup && field.key[0] - L'0' > desktops) continue;
            rows.push_back(&field);
            if (field.section == L"wallpapers" && field.key == L"fit") rows.push_back(&wallpapersRow); // right under the common wallpaper
            if (field.section == L"appearance" && field.key == L"panelHeight") rows.push_back(&panelEditRow); // the rest of the look is in the editor
        }
        if (group == safeRow.group && !host.shell) rows.push_back(&safeRow);
        if (group == 2) // the emergency exit is the first thing the Keys page says
            std::stable_partition(rows.begin(), rows.end(), [](const Field* field) { return field->key == L"emergency"; });
        if (group == 4) {
            auto order = indicators(read(L"tray", L"indicators", L"layout,network,sound,battery"));
            auto tiles = indicators(read(L"quick", L"tiles", QuickTilesAll));
            auto rank = [&](const Field* field) {
                if (quickTile(*field)) return 1000 + (int)(std::find(tiles.begin(), tiles.end(), field->key) - tiles.begin());
                auto found = std::find(order.begin(), order.end(), field->key);
                return field->kind != Kind::Indicator ? -1 : (int)(found - order.begin());
            };
            std::stable_sort(rows.begin(), rows.end(), [&](auto first, auto second) { return rank(first) < rank(second); });
        }
        return folded(rows);
    }
    // At most TopRows rows at the top of a page (the theme gallery is one block and is not counted); the rest wait under a
    // folded "More settings (N)" row. The rows named by preferences::secondary always go there; on the tray page (its icon
    // and tile lists are switched on and off as one list) only they do.
    std::vector<const Field*> folded(const std::vector<const Field*>& rows) const {
        if (wide || group < 0 || group == WallpapersGroup || group == RulesGroup) return rows; // the window has room: nothing is folded away
        std::vector<const Field*> top, more;
        int counted = 0;
        for (auto field : rows) {
            bool gallery = field->group == ThemesGroup || field->section == L"@theme" || field->section == L"@themes";
            bool aside = field == &wallpapersRow || (!gallery && secondary(*field)) ||
                         (group != 4 && !gallery && counted >= TopRows);
            if (aside) more.push_back(field);
            else {
                top.push_back(field);
                if (!gallery) ++counted;
            }
        }
        if (more.empty()) return rows;
        bool open = unfolded.count(group) != 0;
        foldRow.group = group;
        foldRow.key = open ? L"open" : L"closed";
        foldRow.fallback = std::to_wstring(more.size());
        top.push_back(&foldRow);
        if (open) top.insert(top.end(), more.begin(), more.end());
        return top;
    }
    int count() const { return group < 0 ? RootCount : (int)entries().size(); }
    static bool baseColour(const Field& field) { return field.section == L"appearance" && (field.key == L"background" || field.key == L"foreground" || field.key == L"accent" || field.key == L"muted"); }
    std::wstring value(const Field& field) const {
        if (field.kind == Kind::Indicator) {
            auto order = quickTile(field) ? indicators(read(L"quick", L"tiles", QuickTilesAll)) : indicators(read(L"tray", L"indicators", L"layout,network,sound,battery"));
            return std::find(order.begin(), order.end(), field.key) == order.end() ? L"0" : L"1";
        }
        // light / material / clarity compute the four colours themselves: show the ones really in use, not the old custom values
        // that stay in the INI (editing one of them still switches to palette=custom, see propose()).
        if (field.kind == Kind::Color && baseColour(field) && !drafts.count(path(field.section, field.key))) {
            auto palette = read(L"appearance", L"palette", L"aether");
            if (palette == L"light" || palette == L"material" || palette == L"clarity") {
                COLORREF used = field.key == L"background" ? style.bg : field.key == L"foreground" ? style.fg : field.key == L"accent" ? style.accent : style.muted;
                wchar_t hex[8];
                swprintf(hex, 8, L"%02X%02X%02X", GetRValue(used), GetGValue(used), GetBValue(used));
                return hex;
            }
        }
        if (glassRow(field)) // no key: the Liquid theme has the blur on, the others off (glass::setting)
            return read(field.section, field.key, read(L"appearance", L"palette", L"aether") == L"clarity" ? L"1" : L"0");
        return read(field.section, field.key, field.fallback);
    }
    static bool glassRow(const Field& field) { return field.section == L"appearance" && field.key == L"glass"; }
    // Why the blur switch is greyed (glass::available is false), said in its row instead of its name.
    static std::wstring glassBlockedReason() {
        return glass::highContrast() ? tr::pick(L"Blur: not available with high contrast", L"Размытие: недоступно при высокой контрастности")
                                     : tr::pick(L"Blur: transparency effects are off in Windows (open)", L"Размытие: в Windows выключены эффекты прозрачности (открыть)");
    }
    // The settings window: open on section `first` (any section of WideOrder, else Appearance).
    void enterWide(int first = -1) {
        wide = true;
        active = true; accessPaused = false; returning = false; failed = false; lookBefore.clear();
        selectGroup(wideRow(first) >= 0 ? first : 0);
    }
    // A found setting: its section opens with the row selected (the window's search box).
    void reveal(int target, const std::wstring& section, const std::wstring& key) {
        selectGroup(target);
        auto rows = entries();
        for (int index = 0; index < (int)rows.size(); ++index)
            if (rows[index]->section == section && rows[index]->key == key) selected = index;
        selection = (float)selected;
        ensureVisible();
        scrollShown = (float)scroll;
        changed();
    }
    void enter(int first = -1) {
        active = true; accessPaused = false; returning = false; failed = false; lookBefore.clear();
        if (first >= 0 && first < GroupCount) unfolded.insert(first); // opened for one setting (the launcher's search): nothing folded away
        selectGroup(first >= 0 && first < GroupCount ? first : -1);
    }
    void pause() {
        accessPaused = true;
        cancelEdit();
        dragging = false;
        if (GetCapture() == window) ReleaseCapture();
        accessibilitySync();
    }
    void resume() { accessPaused = false; accessibilitySync(); }
    void stop() { accessible.detach(); flush(); cancelEdit(); gallery.clear(); KillTimer(window, WriteTimer); }
    void leave() {
        flush();
        cancelEdit();
        drafts.clear(); invalid.clear();
        gallery.clear(); themeRows.clear();
        lookBefore.clear();
        active = false; returning = true; transition = 0;
        changed();
    }
    bool flush() {
        KillTimer(window, WriteTimer);
        if (pending.empty()) return true;
        auto backup = std::wstring(host.config) + L".before-settings.bak";
        ConfigTransaction transaction(host.config);
        bool success = transaction.begin() && CopyFileW(host.config, backup.c_str(), FALSE); // the backup inside the lock
        for (auto& item : pending)
            if (success) success = transaction.write(item.second.section.c_str(), item.second.key.c_str(), item.second.value);
        if (success) success = transaction.commit();
        for (auto& item : pending) drafts.erase(item.first);
        pending.clear();
        failed = !success;
        if (success) PostMessageW(host.window, EV_COMMAND, ReloadConfig, 0);
        changed();
        return success;
    }
    bool resetSection() {
        if (group < 0 || group >= GroupCount) return false;
        cancelEdit();
        auto previous = drafts;
        for (const auto& field : fields())
            if (field.group == group && field.kind != Kind::Indicator)
                drafts[path(field.section, field.key)] = field.fallback;
        if ((group == 1 || group == 2 || group == ExperimentalGroup || group == AdvancedGroup) && !bindingsValid()) {
            drafts = std::move(previous);
            invalid[L"reset"] = true;
            changed();
            return false;
        }
        auto origin = L"reset/" + std::to_wstring(group);
        invalid.erase(L"reset");
        for (const auto& field : fields())
            if (field.group == group && field.kind != Kind::Indicator)
                queue(field.section, field.key, field.fallback, origin);
        if (group == 4) queue(L"tray", L"indicators", L"layout,network,sound,battery", origin);
        if (group == 0) queue(L"appearance", L"palette", L"aether", origin); // the colour theme row lives on the Themes page now
        changed();
        return true;
    }
    bool timer(WPARAM id) {
        if (id == DiagTimer) { diagPoll(); return true; }
        if (id != WriteTimer) return false;
        flush();
        return true;
    }
    bool step(float dt) {
        bool busy = ui::approach(transition, 1.f, dt, ui::time::Close); // a page change: 120 ms, 8 DIP (block L1)
        busy |= ui::approach(unfolding, 1.f, dt, ui::time::Open);
        busy |= ui::approach(resetHot, hover == PressReset ? 1.f : 0.f, dt, ui::time::Hover);
        busy |= ui::approach(backHot, hover == PressBack ? 1.f : 0.f, dt, ui::time::Hover);
        busy |= press.step(dt, ui::reducedMotion());
        if (!active) return busy;
        hovered.resize(count(), 0.f);
        sliders.resize(count());
        for (int index = 0; index < count(); ++index)
            busy |= ui::approach(hovered[index], hover == index ? 1.f : 0.f, dt, ui::time::Hover);
        for (int index = 0; index < count(); ++index)
            busy |= sliders[index].animate(dt, hover == index, dragging && selected == index);
        auto chase = [&](float& value, float goal) {
            float blend = 0;
            ui::approach(blend, 1, dt, ui::time::Hover);
            value += (goal - value) * ui::ease(blend);
            if (fabsf(goal - value) < .005f) value = goal;
            busy |= value != goal;
        };
        chase(selection, (float)selected);
        chase(scrollShown, (float)scroll);
        return busy;
    }
    void adjust(int direction, bool activate = false) {
        if (group < 0) { selectGroup(rootGroup(selected)); return; }
        auto rows = entries();
        if (selected >= (int)rows.size()) return;
        const auto field = *rows[selected];
        if (field.section == L"@learning") { if (activate) command(host, ShowOnboarding); return; }
        if (field.section == L"@wallpapers") { if (activate) selectGroup(WallpapersGroup); return; }
        if (field.section == L"@go") {
            if (activate) {
                if (field.key == L"guide") command(host, ShowOnboarding);
                else selectGroup(_wtoi(field.key.c_str()));
            }
            return;
        }
        if (field.section == L"@more") { // fold or unfold the rest of the page; the cursor stays on this row
            if (!activate) return;
            if (!unfolded.erase(group)) {
                unfolded.insert(group);
                unfolding = ui::reducedMotion() ? 1.f : 0.f; // the window grows by itself (the host follows the row count)
            }
            ensureVisible();
            changed();
            return;
        }
        if (field.section == L"@paneledit") { // the panel's own editor (shape, opacity, clock, order of the parts)
            if (activate) {
                command(host, EditPanel);
                if (!wide) leave(); // the settings window stays open beside the panel editor
            }
            return;
        }
        if (field.section == L"@give") {
            if (!activate) return;
            if (field.key == L"keys") {
                if (auto modifier = std::find_if(fields().begin(), fields().end(), [](const Field& f) { return f.section == L"keys" && f.key == L"modifier"; });
                    modifier != fields().end())
                    propose(*modifier, L"winctrlalt");
            } else if (field.key == L"winmode") {
                restoreWindowsMode();
                notice = tr::pick(L"The Windows dark/light mode is back as it was", L"Режим Windows (тёмный/светлый) возвращён как был");
            }
            auto rows = entries();
            selected = std::min(selected, std::max(0, (int)rows.size() - 1));
            selection = (float)selected;
            changed();
            return;
        }
        if (field.section == L"@edit" && field.kind == Kind::Action) {
            if (activate) {
                if (field.key == L"save") saveTheme(SaveAsk);
                else if (field.key == L"replace") saveTheme(SaveReplace);
                else if (field.key == L"keep") saveTheme(SaveKeepBoth);
                else closeThemeEditor();
            }
            changed();
            return;
        }
        if (field.section == L"@theme" || field.section == L"@themes") {
            if (activate) themeActivate(field);
            ensureVisible();
            changed();
            return;
        }
        if (field.section == L"@diag") {
            if (activate && field.key == L"collect") diagCollect();
            changed();
            return;
        }
        if (field.section == L"@about") {
            notice.clear(); noticeBad = false;
            if (activate && field.kind == Kind::Action) openAbout(field.key);
            changed();
            return;
        }
        if (field.section == L"@safe") {
            if (activate) command(host, safemode::active() ? RestartNormal : RestartSafe);
            return;
        }
        if (field.section == L"@restore") {
            if (activate) {
                // What comes back, said before it happens; one button, then the shell closes and Explorer starts.
                auto text = tr::pick(L"This will close NotNow Shell and give Windows back as it was:\n\n"
                                     L"• the Windows taskbar and desktop area come back;\n"
                                     L"• window snapping (Snap) is turned on again;\n"
                                     L"• the sign-in shell setting returns to Explorer, if NotNow was set there;\n"
                                     L"• Explorer starts.\n\nYour settings are kept. Continue?",
                                     L"NotNow Shell закроется, и Windows вернётся как было:\n\n"
                                     L"• вернутся панель задач Windows и рабочая область;\n"
                                     L"• снова включится прилипание окон (Snap);\n"
                                     L"• вход в систему снова будет через Проводник, если там был NotNow;\n"
                                     L"• запустится Проводник.\n\nНастройки сохранятся. Продолжить?");
                std::wstring full = text;
                {
                    std::wstring extra = tr::pick(L"• NotNow no longer starts with Windows;\n", L"• NotNow больше не запускается вместе с Windows;\n");
                    full.insert(full.find(L"\n\n", 0) + 2, extra);
                }
                bool mode = windowsModeRemembered(); // a theme changed Windows' dark/light mode: it goes back too
                if (mode) {
                    std::wstring extra = tr::pick(L"• the Windows dark/light mode returns to what it was;\n", L"• вернётся прежний режим Windows (тёмный/светлый);\n");
                    auto at = full.find(L"\n\n", 0) + 2;
                    full.insert(at, extra);
                }
                if (MessageBoxW(GetActiveWindow(), full.c_str(), tr::pick(L"Give Windows back", L"Вернуть Windows как было"),
                                MB_YESNO | MB_ICONQUESTION) == IDYES) {
                    if (mode) restoreWindowsMode();
                    setAutostart(false); // the start with Windows goes too, and the INI says so: the next start does not switch it back on
                    flush(); // the shell closes next: the INI must already say the mode is given back
                    command(host, RestoreExplorer);
                }
            }
            return;
        }
        if (field.section == L"@rules" || field.section == L"@rulesaction" || (field.section == L"@rule" && field.kind == Kind::Action)) {
            if (activate) ruleActivate(field);
            ensureVisible();
            changed();
            return;
        }
        if (glassRow(field) && !glass::available()) { // the switch is greyed: a click opens the Windows page that brings the blur back
            if (activate && !glass::highContrast()) ShellExecuteW(nullptr, L"open", L"ms-settings:colors", nullptr, nullptr, SW_SHOWNORMAL);
            return;
        }
        auto current = value(field);
        if (field.kind == Kind::Indicator) {
            bool tile = quickTile(field);
            auto order = tile ? read(L"quick", L"tiles", QuickTilesAll) : read(L"tray", L"indicators", L"layout,network,sound,battery");
            order = activate ? toggleIndicator(order, field.key) : moveIndicator(order, field.key, direction);
            queue(tile ? L"quick" : L"tray", tile ? L"tiles" : L"indicators", order);
            if (!tile && !read(L"tray", L"widgetOrder", L"").empty()) queue(L"tray", L"widgetOrder", L""); // the order of the list is the wanted one now
            auto reordered = entries();
            for (size_t index = 0; index < reordered.size(); ++index)
                if (reordered[index]->key == field.key) selected = (int)index;
        } else if (field.kind == Kind::Toggle) propose(field, current == L"1" ? L"0" : L"1");
        else if (field.kind == Kind::Color && activate && pickColor(field)) {
        }
        else if (field.kind == Kind::Font) {
            if (activate) choose(field, pane());
        } else if (field.kind == Kind::Choice || field.kind == Kind::Preset) {
            auto found = std::find(field.options.begin(), field.options.end(), current);
            int index = found == field.options.end() ? 0 : (int)(found - field.options.begin());
            index = (index + direction + (int)field.options.size()) % (int)field.options.size();
            propose(field, field.options[index]);
        } else if (field.kind == Kind::Number && !activate) {
            int number = integer(current, field.low, field.high) ? std::stoi(current) : std::stoi(field.fallback);
            propose(field, std::to_wstring(std::clamp(number + direction, field.low, field.high)));
        } else editSelected();
        ensureVisible(); changed();
    }
    bool key(UINT key, UINT modifiers = UINT_MAX) {
        if (!active) return false;
        selectionShown = true;
        if (key == VK_LEFT && !capturing && !editing &&
            ((modifiers == UINT_MAX ? winkeys::currentMods() : modifiers) & MOD_ALT)) {
            back();
            return true;
        }
        bool ctrl = GetKeyState(VK_CONTROL) < 0;
        if (ctrl && key == 'R' && !capturing && !editing && group >= 0) { requestReset(); return true; }
        if (ctrl && key >= '1' && key <= '9' && !capturing) {
            if (wide) { if ((int)key - '1' < WideCount) selectGroup(WideOrder[key - '1']); }
            else selectGroup(rootGroup((int)key - '1'));
            return true;
        }
        if (capturing) {
            if (key == VK_ESCAPE && !((modifiers == UINT_MAX ? winkeys::currentMods() : modifiers) & (MOD_CONTROL | MOD_ALT | MOD_WIN))) { cancelEdit(); changed(); return true; } // Esc alone cancels; with Ctrl/Alt/Win it is the key of the chord (R47)
            if (key == VK_CONTROL || key == VK_SHIFT || key == VK_MENU || key == VK_LWIN || key == VK_RWIN) return true;
            std::wstring chord;
            if (modifiers == UINT_MAX) modifiers = winkeys::currentMods();
            auto field = entries()[selected];
            if ((key == VK_DELETE || key == VK_BACK) && !modifiers && field->fallback.empty()) {
                propose(*field, L""); cancelEdit(); changed(); return true;
            }
            if (modifiers & MOD_CONTROL) chord += L"Ctrl+";
            if (modifiers & MOD_ALT) chord += L"Alt+";
            if (modifiers & MOD_SHIFT) chord += L"Shift+";
            if (modifiers & MOD_WIN) chord += L"Win+";
            if ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9')) chord += (wchar_t)key;
            else if (key >= VK_F1 && key <= VK_F24) chord += L"F" + std::to_wstring(key - VK_F1 + 1);
            else if (key == VK_SPACE) chord += L"Space";
            else if (key == VK_TAB) chord += L"Tab";
            else if (key == VK_RETURN) chord += L"Enter";
            else if (key == VK_LEFT) chord += L"Left";
            else if (key == VK_RIGHT) chord += L"Right";
            else if (key == VK_UP) chord += L"Up";
            else if (key == VK_DOWN) chord += L"Down";
            else if (key == VK_OEM_3) chord += L"Grave";
            else if (key == VK_ESCAPE) chord += L"Escape";
            else return true;
            auto rows = entries();
            propose(*rows[selected], chord);
            cancelEdit(); changed(); return true;
        }
        if (editing) {
            if (key == VK_ESCAPE && group == RulesGroup) { cancelEdit(); changed(); return true; } // the draft stays; "Cancel" drops it
            if (key == VK_ESCAPE) {
                auto field = entries()[selected];
                auto name = path(field->section, field->key);
                for (auto item = pending.begin(); item != pending.end();) {
                    if (item->second.origin != name) { ++item; continue; }
                    drafts.erase(item->first);
                    item = pending.erase(item);
                }
                drafts.erase(name); invalid.erase(name);
                cancelEdit(); changed(); return true; // the edit is undone; the next Esc goes one level up
            }
            if (key == VK_RETURN) { cancelEdit(); changed(); return true; }
            if (ctrl && key == 'A') { replace = true; changed(); return true; }
            if (ctrl && key == 'V') {
                if (OpenClipboard(window)) {
                    auto data = GetClipboardData(CF_UNICODETEXT);
                    auto text = data ? (const wchar_t*)GlobalLock(data) : nullptr;
                    if (text) {
                        if (replace) buffer.clear();
                        replace = false;
                        size_t limit = GlobalSize(data) / sizeof(wchar_t), length = 0;
                        while (length < limit && text[length]) ++length;
                        buffer.append(text, std::min<size_t>(length, 4095 - buffer.size()));
                        GlobalUnlock(data);
                        propose(*entries()[selected], buffer);
                    }
                    CloseClipboard();
                }
                return true;
            }
            if (key == VK_BACK) {
                if (buffer.empty() && group != RulesGroup) { cancelEdit(); changed(); return true; }
                if (replace) buffer.clear();
                else if (!buffer.empty()) buffer.pop_back();
                replace = false;
                propose(*entries()[selected], buffer); return true;
            }
            if (key == VK_TAB) cancelEdit();
            else return true;
        }
        if (group == RulesGroup && ruleListKey(key, ctrl)) return true;
        if (key == VK_ESCAPE && wide && !(group == 0 && themeEditor) && !(group == RulesGroup && editor) && group != WallpapersGroup) {
            PostMessageW(GetAncestor(window, GA_ROOT), WM_CLOSE, 0, 0); // the sections are always listed: nothing above, so Esc leaves the window (R39)
            return true;
        }
        if (key == VK_ESCAPE || key == VK_BACK) { back(); return true; }
        if (key == VK_TAB && wide) { // the next section of the list
            int direction = GetKeyState(VK_SHIFT) < 0 ? -1 : 1;
            selectGroup(WideOrder[(wideRow(group == WallpapersGroup ? 0 : group) + direction + WideCount) % WideCount]);
            return true;
        }
        if (key == VK_TAB) {
            int direction = GetKeyState(VK_SHIFT) < 0 ? -1 : 1;
            selectGroup(rootGroup(group < 0 ? (direction > 0 ? 0 : RootCount - 1) : (rootRow(group == WallpapersGroup ? 0 : group) + direction + RootCount) % RootCount)); return true;
        }
        if (key == VK_UP || key == VK_DOWN) {
            hover = -1; selected = (selected + (key == VK_DOWN ? 1 : count() - 1)) % count();
            ensureVisible(); changed(); return true;
        }
        if (key == VK_HOME || key == VK_END || key == VK_PRIOR || key == VK_NEXT) {
            hover = -1;
            if (key == VK_HOME) selected = 0;
            else if (key == VK_END) selected = count() - 1;
            else selected = std::clamp(selected + (key == VK_NEXT ? visibleRows : -visibleRows), 0, count() - 1);
            ensureVisible(); changed(); return true;
        }
        if (key == VK_LEFT || key == VK_RIGHT) { adjust(key == VK_RIGHT ? 1 : -1); return true; }
        if (key == VK_RETURN || key == VK_SPACE) { adjust(1, true); return true; }
        return true;
    }
    void character(wchar_t character) {
        if (!editing || capturing || character < L' ' || character == 127) return;
        if (replace) buffer.clear();
        replace = false;
        if (buffer.size() < 4095) buffer += character;
        propose(*entries()[selected], buffer);
    }
    // A slider spans the width under its label; its value sits at the right end of the same line.
    float trackLeft() const { return style.px(20 + 8); } // 8 = the knob radius: at the low end the knob stays under its label's left edge
    float trackRight(const RECT& client) const { return client.right - style.px(76); }
    // Called when the button is released after a window pick started by beginDrag (the launcher forwards WM_LBUTTONUP).
    void endDrag() {
        if (!picking) return;
        picking = false;
        finishPick();
    }
    void drag(int x, const RECT& client) {
        auto rows = entries();
        if (picking || group < 0 || selected >= (int)rows.size()) return;
        auto field = rows[selected];
        if (field->kind != Kind::Number) return;
        float left = trackLeft(), right = trackRight(client);
        float amount = std::clamp((x - left) / (right - left), 0.f, 1.f);
        propose(*field, std::to_wstring(field->low + (int)std::lround(amount * (field->high - field->low))));
    }
    bool beginDrag(int x, int y, const RECT& client) {
        int index = at(y);
        if (group < 0 || index < 0 || y >= client.bottom - style.px(FooterDp)) return false;
        auto field = entries()[index];
        auto box = rowBox(index, client);
        if (pickRow(*field)) {
            cancelEdit();
            selected = index;
            picking = dragging = true;
            notice = tr::pick(L"Release the button over the window", L"Отпустите кнопку над нужным окном"); noticeBad = false;
            changed();
            return true;
        }
        if (field->kind != Kind::Number || x < trackLeft() - style.px(8) || y < box.top + rowHeight / 2) return false;
        cancelEdit(); selected = index; dragging = true;
        drag(x, client);
        return true;
    }
    void mouse(int x, int y, const RECT& client, bool click) {
        hover = at(y);
        if (hover >= 0) selectionShown = true;
        if (!wide && group > 0 && y < (int)style.px(64) && x < (int)style.px(56)) hover = PressBack;
        else if (resettable() && y < (int)style.px(64) && x > client.right - (int)style.px(132)) hover = PressReset;
        if (y >= client.bottom - (int)style.px(FooterDp)) hover = -1;
        if (!click) { if (hover >= 0 && hover != selected && !editing && !capturing) selected = hover; // one highlight: the pointer moves the selection
            changed(false); return; }
        if (resettable() && y < (int)style.px(64) && x > client.right - (int)style.px(132)) {
            requestReset(); return;
        }
        if (!wide && y < (int)style.px(64) && x < (int)style.px(56)) {
            back();
            return;
        }
        if (hover < 0) return;
        cancelEdit(); selected = hover;
        if (group >= 0) {
            auto field = entries()[selected];
            if (group == RulesGroup) {
                notice.clear(); noticeBad = false;
                if (ruleRowClick(*field, x, client)) return;
            }
            if (listed(field->kind)) { choose(*field, client); return; }
            if (field->kind == Kind::Indicator && x > client.right - (int)style.px(88)) {
                adjust(x > client.right - (int)style.px(48) ? 1 : -1); return;
            }
            if (field->kind == Kind::Number) return;
        }
        adjust(1, true);
    }
    void wheel(int direction) {
        cancelEdit(); hover = -1;
        selected = std::clamp(selected + direction, 0, count() - 1);
        ensureVisible(); changed();
    }
    void pointerLeave() { hover = -1; press.up(); changed(false); }
    LONG fieldIdentity(const Field& field) const {
        if (field.section == L"@learning") return 6001;
        if (field.section == L"@wallpapers") return 6002; // without its own id the whole accessible view of Appearance was rejected
        if (field.section == L"@safe") return 6000;
        if (field.section == L"@restore") return 6006;
        if (field.section == L"@more") return 6007;
        if (field.section == L"@paneledit") return 6008;
        if (field.section == L"@give") return field.key == L"keys" ? 6009 : 6011;
        if (field.section == L"@sys") return field.key == L"taskbar" ? 6012 : field.key == L"snap" ? 6013 : 6014;
        if (field.section == L"@go") return field.key == L"guide" ? 6020 : 6021 + _wtoi(field.key.c_str());
        if (field.section == L"@theme") {
            for (size_t index = 0; index < packs.size(); ++index) if (packs[index].id == field.key) return 6200 + (LONG)index;
            return 0;
        }
        if (field.section == L"@edit") return field.key == L"name" ? 6300 : field.key == L"author" ? 6301 : field.key == L"description" ? 6302 : field.key == L"wallpaper" ? 6303 : field.key == L"save" ? 6304 : field.key == L"replace" ? 6306 : field.key == L"keep" ? 6307 : 6305;
        if (field.section == L"@themes") return field.key == L"new" ? 6193 : field.key == L"undo" ? 6190 : field.key == L"default" ? 6191 : 6192;
        if (field.section == L"@diag") {
            for (size_t index = 0; index < diagRows.size(); ++index) if (diagRows[index].key == field.key) return 6400 + (LONG)index;
            return 6399; // the button
        }
        if (field.section == L"@about") return field.key == L"version" ? 6100 : field.key == L"config" ? 6101 : field.key == L"licenses" ? 6102 : field.key == L"emergency" ? 6104 : field.key == L"licence" ? 6105 : field.key == L"privacy" ? 6106 : field.key == L"save" ? 6107 : field.key == L"load" ? 6108 : field.key == L"h-help" ? 6109 : field.key == L"h-mine" ? 6110 : field.key == L"trial" ? 6111 : field.key == L"buy" ? 6112 : 6103;
        if (field.group == RulesGroup) {
            for (size_t index = 0; index < ruleRows.size(); ++index)
                if (ruleRows[index].section == field.section && ruleRows[index].key == field.key) return 5000 + (LONG)index;
            return 0;
        }
        for (size_t index = 0; index < fields().size(); ++index)
            if (fields()[index].section == field.section && fields()[index].key == field.key) return 100 + (LONG)index;
        return 0;
    }
    tr::Id statusLabel() const {
        return failed ? tr::PrefSaveFailed : !invalid.empty() ? tr::PrefInvalid : capturing ? tr::PrefCapture :
               editing ? tr::PrefEditing : !pending.empty() ? tr::PrefSaving : group >= 0 ? tr::SmartPageHints : tr::PrefHints;
    }
    void accessibilitySync() {
        if (!window) return;
        std::vector<a11y::Item> items;
        struct Text { std::wstring name, value, description, action, shortcut; };
        std::vector<Text> strings;
        strings.reserve(fields().size() + 12); items.reserve(fields().size() + 12);
        auto add = [&](LONG id, LONG role, LONG state, UINT actions, RECT bounds, Text text) {
            strings.push_back(std::move(text));
            bounds.left += originX; bounds.right += originX; // the pane sits right of the section list in the settings window
            auto& labels = strings.back();
            items.push_back({id, role, state, actions, bounds, labels.name.c_str(), labels.value.c_str(),
                             labels.description.c_str(), labels.action.c_str(), labels.shortcut.c_str()});
        };
        RECT client = pane();
        if (active) {
            if (!wide)
            add(1, ROLE_SYSTEM_PUSHBUTTON, 0, a11y::Activate,
                {0, 0, (LONG)style.px(56), (LONG)style.px(64)}, {tr::get(tr::FilesBack), L"", L"", tr::get(tr::FilesBack), L"Alt+Left"});
            if (resettable())
                add(2, ROLE_SYSTEM_PUSHBUTTON, 0, a11y::Activate,
                    {client.right - (LONG)style.px(132), 0, client.right, (LONG)style.px(64)},
                    {tr::get(tr::SmartReset), L"", tr::get(tr::SmartResetHint), tr::get(tr::SmartReset), L"Ctrl+R"});
            auto rows = entries();
            for (int index = 0; index < count(); ++index) {
                RECT bounds = rowBox(index, client);
                LONG state = STATE_SYSTEM_FOCUSABLE;
                if (bounds.top < listTop() || bounds.bottom > client.bottom - (LONG)style.px(FooterDp)) state |= STATE_SYSTEM_OFFSCREEN;
                if (group < 0) {
                    add(1000 + index, ROLE_SYSTEM_PUSHBUTTON, state, a11y::Focus | a11y::Activate, bounds,
                        {groupName(rootGroup(index)), L"", tr::get(tr::PrefRootHint), tr::get(tr::FilesOpen),
                         index < 9 ? L"Ctrl+" + std::to_wstring(index + 1) : std::wstring()});
                    continue;
                }
                const auto& field = *rows[index];
                auto name = path(field.section, field.key);
                auto current = value(field);
                LONG role = ROLE_SYSTEM_TEXT;
                UINT actions = a11y::Focus | a11y::Activate | a11y::SetValue;
                auto detail = std::wstring(tr::get(tr::SmartPageHints));
                if (field.section == L"windows" && field.key == L"layoutMemory") detail = tr::get(tr::LayoutMemoryHint);
                if (glassRow(field) && !glass::available()) detail = glassBlockedReason();
                if (field.kind == Kind::Toggle || field.kind == Kind::Indicator) {
                    role = ROLE_SYSTEM_CHECKBUTTON;
                    if (current == L"1") state |= STATE_SYSTEM_CHECKED;
                    current = tr::get(current == L"1" ? tr::PrefEnabled : tr::PrefDisabled);
                } else if (listed(field.kind)) {
                    role = ROLE_SYSTEM_COMBOBOX; state |= STATE_SYSTEM_HASPOPUP;
                    current = field.kind == Kind::Font ? fontLabel(field, current) : choiceLabel(field, current);
                    detail.clear();
                    for (const auto& option : field.options) {
                        if (!detail.empty()) detail += L", ";
                        detail += choiceLabel(field, option);
                    }
                } else if (field.kind == Kind::Number) {
                    role = ROLE_SYSTEM_SLIDER;
                    detail = std::to_wstring(field.low) + L"…" + std::to_wstring(field.high) + L". " + detail;
                }
                if (field.kind == Kind::Action) role = ROLE_SYSTEM_PUSHBUTTON;
                if ((field.section == L"@about" || field.section == L"@diag") && field.kind != Kind::Action) { role = ROLE_SYSTEM_STATICTEXT; state |= STATE_SYSTEM_READONLY; actions = a11y::Focus; }
                if (invalid.count(name)) { state |= STATE_SYSTEM_ALERT_HIGH; detail = tr::get(tr::PrefInvalid); }
                if (failed) detail = tr::get(tr::PrefSaveFailed);
                add(fieldIdentity(field), role, state, actions, bounds,
                    {fieldName(field), current, detail,
                     tr::get(listed(field.kind) ? tr::FilesOpen : tr::PrefAccessChange), L""});
            }
            add(3, ROLE_SYSTEM_STATICTEXT, STATE_SYSTEM_READONLY, 0,
                {0, client.bottom - (LONG)style.px(FooterDp), client.right, client.bottom}, {tr::get(statusLabel()), L"", L"", L"", L""});
        }
        a11y::View view;
        view.active = active && !accessPaused && !popupOpen;
        auto viewName = groupName(group);
        view.name = viewName.c_str(); view.description = tr::get(statusLabel());
        view.items = items.data(); view.count = (UINT)items.size();
        if (active && selected >= 0 && selected < count()) view.focus = group < 0 ? 1000 + selected : fieldIdentity(*entries()[selected]);
        accessible.update(view);
    }
    LRESULT accessibilityObject(WPARAM first, LPARAM second) {
        return active && !accessPaused ? accessible.object(first, second) : 0;
    }
    void accessibilityDetach() { accessible.detach(); }
    LRESULT accessibilityAction(WPARAM cookie, LPARAM token) {
        a11y::Request request;
        if (!active || accessPaused || popupOpen || dragging || !accessible.request(cookie, token, request)) return FALSE;
        if (!wide && request.child == 1 && request.action == a11y::Activate) {
            back(); return TRUE;
        }
        if (request.child == 2 && resettable() && request.action == a11y::Activate) { requestReset(); return TRUE; }
        int index = -1;
        auto rows = entries();
        if (group < 0 && request.child >= 1000 && request.child < 1000 + RootCount) index = request.child - 1000;
        if (group >= 0)
            for (size_t current = 0; current < rows.size(); ++current)
                if (fieldIdentity(*rows[current]) == request.child) index = (int)current;
        if (index < 0 || index >= count()) return FALSE;
        cancelEdit(); selected = index; ensureVisible(); selection = (float)selected; scrollShown = (float)scroll;
        SetFocus(window);
        if (request.action == a11y::Focus) { changed(); return TRUE; }
        if (request.action == a11y::Activate) {
            if (group < 0) selectGroup(rootGroup(index));
            else if (listed(rows[index]->kind)) {
                choose(*rows[index], pane());
            } else adjust(1, true);
            return TRUE;
        }
        if (request.action != a11y::SetValue || group < 0 || request.length > 4095 || rows[index]->kind == Kind::Action || rows[index]->section == L"@rules" || rows[index]->section == L"@about" || rows[index]->section == L"@diag") return FALSE;
        const auto& field = *rows[index];
        auto value = std::wstring(request.value ? request.value : L"", request.length);
        if (field.kind == Kind::Indicator) {
            if (value == tr::get(tr::PrefEnabled)) value = L"1";
            if (value == tr::get(tr::PrefDisabled)) value = L"0";
            if (value != L"0" && value != L"1") return FALSE;
            if (this->value(field) != value) adjust(1, true);
            changed(); return TRUE;
        }
        if (field.kind == Kind::Toggle) {
            if (value == tr::get(tr::PrefEnabled)) value = L"1";
            if (value == tr::get(tr::PrefDisabled)) value = L"0";
        }
        if (field.kind == Kind::Choice || field.kind == Kind::Preset)
            for (const auto& option : field.options) if (value == choiceLabel(field, option)) { value = option; break; }
        propose(field, value);
        return !invalid.count(path(field.section, field.key));
    }
    // "Mod+Space" shown the way the user types it: the real modifier name, spaced.
    // The modifier "Mod" stands for with the values on this page (a proposed change counts before it is saved).
    UINT currentModifier() const { return host.shell ? MOD_WIN : modifierFromName(read(L"keys", L"modifier", L"win")); }
    std::wstring readable(std::wstring text) const {
        std::wstring modifier = modifierName(currentModifier());
        for (size_t at = text.find(L"Mod"); at != std::wstring::npos; at = text.find(L"Mod", at + modifier.size())) text.replace(at, 3, modifier);
        std::wstring spaced;
        for (wchar_t letter : text) { if (letter == L'+') spaced += L" + "; else spaced += letter; }
        return spaced;
    }
    // ---- Page icons on the root list (4.11.2026, owner): the Windows icon font, looked up once; no icons without it.
    static const wchar_t* iconFace(IDWriteFactory* write) {
        static std::wstring face;
        static bool looked = false;
        if (looked || !write) return face.empty() ? nullptr : face.c_str();
        looked = true;
        IDWriteFontCollection* fonts = nullptr;
        if (SUCCEEDED(write->GetSystemFontCollection(&fonts, FALSE)) && fonts) {
            for (const wchar_t* name : {L"Segoe Fluent Icons", L"Segoe MDL2 Assets"}) {
                UINT32 index = 0;
                BOOL found = FALSE;
                if (SUCCEEDED(fonts->FindFamilyName(name, &index, &found)) && found) {
                    face = name;
                    break;
                }
            }
            render::release(fonts);
        }
        return face.empty() ? nullptr : face.c_str();
    }
    static const wchar_t* pageGlyph(int page) {
        switch (page) {
            case 0: return L"\uE790";                 // colour
            case ThemesGroup: return L"\uE771";       // personalize
            case 3: return L"\uE90E";                 // the panel (as in the guide)
            case 1: return L"\uE80A";                 // tiling
            case 2: return L"\uE765";                 // keyboard
            case 5: return L"\uE721";                 // search
            case 4: return L"\uEA8F";                 // bell
            case SnipGroup: return L"\uE722";         // camera
            case FilesGroup: return L"\uE838";        // folder
            case RulesGroup: return L"\uE9D5";        // check list
            case PrivacyGroup: return L"\uE72E";      // lock
            case AdvancedGroup: return L"\uE713";     // gear
            case DiagnosticsGroup: return L"\uE9D9";  // diagnostic
            case ExperimentalGroup: return L"\uE945"; // lightning bolt
            case RestoreGroup: return L"\uE7A7";      // undo
            case MoreGroup: return L"\uE712";         // more (three dots)
            default: return L"\uE946";                // info (About)
        }
    }
    // Current value of the most important setting of each section, shown on the root list.
    std::wstring summaryFor(int index) const {
        static const wchar_t* keys[GroupCount][2] = {{L"appearance", L"palette"}, {L"windows", L"layout"}, {L"keys", L"modifier"},
                                                     {L"appearance", L"panelPosition"}, {nullptr, nullptr}, {nullptr, nullptr}};
        if (index == AboutGroup) return product::Version;
        if (index == 5) // search and launch: whether files are searched too
            return read(L"launcher", L"fileIndex", L"1") == L"1" ? tr::pick(L"Programs and files", L"Программы и файлы") : tr::pick(L"Programs", L"Программы");
        if (index == 4) { // icons and notifications: how many icons the panel shows
            auto shown = indicators(read(L"tray", L"indicators", L"layout,network,sound,battery")).size();
            return std::to_wstring(shown) + tr::pick(L" on the panel", L" на панели");
        }
        if (index < 0 || index >= GroupCount || !keys[index][0]) return L"";
        for (const auto& field : fields())
            if (field.section == keys[index][0] && field.key == keys[index][1]) {
                auto current = value(field);
                return index == 2 ? std::wstring(modifierName(host.shell ? MOD_WIN : modifierFromName(current))) : choiceLabel(field, current);
            }
        return L"";
    }
    // One pack of the gallery: thumbnail (its preview.png, else a block of its background), author and description or the problem
    // under the name (the name itself is drawn by the caller), four colour dots and a "✓" at the right end.
    void drawThemeRow(ui::Canvas& canvas, ID2D1RenderTarget* rt, const Field& field, const RECT& box, const RECT& detail, int index) {
        (void)index;
        const auto* pack = packOf(field.key);
        if (!pack) return;
        auto colour = [&](const wchar_t* key, COLORREF fallback) {
            auto text = pack->value(L"appearance", key);
            if (text.size() != 6 || text.find_first_not_of(L"0123456789abcdefABCDEF") != std::wstring::npos) return fallback;
            unsigned long rgb = std::wcstoul(text.c_str(), nullptr, 16);
            return RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255);
        };
        auto thumb = D2D1::RectF(box.left + style.px(8), box.top + style.px(6), box.left + style.px(68), box.bottom - style.px(6));
        int budget = 2;
        if (auto* picture = gallery.bitmap(rt, pack->id, pack->preview, budget)) {
            auto size = picture->GetSize();
            float w = thumb.right - thumb.left, h = thumb.bottom - thumb.top, scale = std::min(w / size.width, h / size.height);
            float dw = size.width * scale, dh = size.height * scale, x = thumb.left + (w - dw) / 2, y = thumb.top + (h - dh) / 2;
            auto dest = D2D1::RectF(x, y, x + dw, y + dh);
            rt->DrawBitmap(picture, dest, 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            canvas.stroke(dest, ui::radius::Check, canvas.fg(ui::alpha::FieldBorder));
        } else {
            canvas.fill(thumb, ui::radius::Check, render::color(colour(L"background", style.field)));
            canvas.stroke(thumb, ui::radius::Check, canvas.fg(ui::alpha::FieldBorder));
            auto bar = D2D1::RectF(thumb.left + style.px(6), thumb.top + style.px(6), thumb.right - style.px(14), thumb.top + style.px(10));
            canvas.fill(bar, 2, render::color(colour(L"accent", style.accent)));
            if (gallery.pending(pack->id, pack->preview)) previewsPending = true;
        }
        std::wstring line;
        size_t packIndex = (size_t)(pack - packs.data());
        bool applied = packIndex < themeOn.size() && themeOn[packIndex]; // the first row of the list is "Create", so the row index is not the pack index
        bool bad = !pack->problem.empty();
        if (bad) line = tr::pick(L"Cannot be applied: ", L"Нельзя применить: ") + pack->problem;
        else {
            if (applied) line = tr::pick(L"✓ applied", L"✓ применена");
            auto who = pack->author.empty() ? std::wstring() : pack->author;
            if (pack->user) who = who.empty() ? std::wstring(tr::pick(L"yours", L"ваша")) : who + L" · " + tr::pick(L"yours", L"ваша");
            auto license = pack->license.empty() ? std::wstring() : tr::pick(L"licence: ", L"лицензия: ") + pack->license;
            for (const auto& part : {who, pack->shownDescription(tr::russian()), license})
                if (!part.empty()) line += (line.empty() ? L"" : L" · ") + part;
        }
        canvas.text(line, detail, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, bad ? render::color(style.danger) : applied ? canvas.accent() : canvas.fg(ui::alpha::TextDim));
        if (bad || pack->value(L"appearance", L"background").empty()) return; // dots only for a pack that names its colours
        const wchar_t* keys[] = {L"background", L"foreground", L"accent", L"muted"};
        float side = style.px(14), gap = style.px(6), right = (float)box.right - style.px(ui::space::Large), cy = (box.top + box.bottom) / 2.f;
        for (int dot = 3; dot >= 0; --dot) {
            auto rect = D2D1::RectF(right - side, cy - side / 2, right, cy + side / 2);
            canvas.fill(rect, 7, render::color(colour(keys[dot], style.field)));
            canvas.stroke(rect, 7, canvas.fg(ui::alpha::FieldBorder));
            right -= side + gap;
        }
    }
    void draw(ID2D1RenderTarget* rt, const RECT& client) {
        ui::Canvas canvas{rt, device->write, style};
        previewsPending = false;
        if (!cardDrawn && !wide) rt->Clear(render::color(style.bg)); // glass launcher: it already drew the card
        float shown = ui::ease(transition);
        rt->SetTransform(D2D1::Matrix3x2F::Translation((1 - shown) * style.px(ui::space::Small) * travel + originX, 0));
        rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                           D2D1::IdentityMatrix(), shown, nullptr, D2D1_LAYER_OPTIONS_INITIALIZE_FOR_CLEARTYPE), nullptr);
        RECT back{(LONG)style.px(ui::space::Small), 0, (LONG)style.px(52), (LONG)style.px(64)};
        if (wide) back.right = (LONG)style.px(ui::space::Small); // no arrow: the title starts at the edge
        float held = press.of(PressBack);
        auto backBox = ui::pressedBox(D2D1::RectF((float)back.left, style.px(12), (float)back.right, style.px(52)), held, style.s);
        if (!wide && (backHot > .001f || held > .001f))
            canvas.fill(backBox, ui::radius::Row, canvas.fg(ui::alpha::Hover * backHot));
        ui::pressShade(canvas, backBox, ui::radius::Row, held);
        RECT backText{(LONG)backBox.left, (LONG)back.top, (LONG)backBox.right, (LONG)back.bottom};
        const wchar_t* backFace = iconFace(canvas.write);
        if (wide) {
        } else if (backFace)
            render::text(canvas.rt, canvas.write, L"\uE72B", backText, backFace, ui::font::Heading * style.s,
                         DWRITE_FONT_WEIGHT_SEMI_BOLD, canvas.fg(), DWRITE_TEXT_ALIGNMENT_CENTER);
        else
            canvas.text(L"←", backText, ui::font::Heading, DWRITE_FONT_WEIGHT_SEMI_BOLD, canvas.fg(), DWRITE_TEXT_ALIGNMENT_CENTER);
        bool hasReset = resettable();
        RECT heading{back.right + (wide ? (LONG)style.px(ui::space::Large) : 0), 0, client.right - (LONG)style.px(hasReset ? 136 : ui::space::Large), back.bottom};
        canvas.text(group == RulesGroup && editor ? (editIndex >= 0 ? ruleDraft.name : std::wstring(tr::pick(L"New rule", L"Новое правило"))) : group == 0 && themeEditor ? std::wstring(tr::pick(L"New theme", L"Новая тема")) : groupName(group),
                    heading, ui::font::Title, DWRITE_FONT_WEIGHT_SEMI_BOLD, canvas.fg());
        if (hasReset) {
            auto reset = D2D1::RectF(client.right - style.px(128), style.px(16), client.right - style.px(12), style.px(48));
            ui::State resetState;
            resetState.hot = resetHot;
            resetState.pressed = press.of(PressReset);
            ui::button(canvas, reset, tr::get(tr::SmartReset), ui::Kind::Normal, resetState);
        }
        ui::divider(canvas, 0, (float)client.right, top - style.px(6));
        if (group == 0 && themeEditor) { // the card: a mock desktop in the colours being edited
            float height = (float)extraTop() - style.px(18), width = height * 16.f / 9.f, left = (client.right - width) / 2.f, cardTop = top + style.px(6);
            auto card = D2D1::RectF(left, cardTop, left + width, cardTop + height);
            themepreview::drawMock(rt, card, mockColours());
            canvas.stroke(card, ui::radius::Row, canvas.fg(ui::alpha::FieldBorder));
        }
        auto rows = entries();
        rt->PushAxisAlignedClip(D2D1::RectF(0, listTop() - style.px(5), (float)client.right,
                                          client.bottom - style.px(FooterDp)), D2D1_ANTIALIAS_MODE_ALIASED);
        auto highlight = rowBox(0, client);
        float highlightTop = listTop() + offsetOf(selection) - scrollShown * rowHeight;
        float highlightHeight = heights.empty() ? (float)rowHeight : heightOf((int)std::floor(selection)) + (heightOf((int)std::ceil(selection)) - heightOf((int)std::floor(selection))) * (selection - std::floor(selection));
        if (selectionShown || group < 0)
            canvas.fill(D2D1::RectF((float)highlight.left, highlightTop + style.px(2), (float)highlight.right, highlightTop + highlightHeight - style.px(2)),
                        ui::radius::Row, canvas.accent(ui::alpha::Selection));
        ui::FadeLayers unfoldFade(rt); // the rows under an opened "More settings" fade in together, not one by one
        int foldAt = -1;
        for (int index = 0; index < (int)rows.size(); ++index)
            if (rows[index] == &foldRow) foldAt = index;
        for (int index = 0; index < count(); ++index) {
            auto box = rowBox(index, client);
            if (box.bottom <= listTop() || box.top >= client.bottom - style.px(FooterDp)) continue;
            unfoldFade.row(foldAt >= 0 && index > foldAt ? ui::ease(unfolding) : 1.f, (float)originX, 0);
            ui::State state;
            state.hot = index < (int)hovered.size() ? hovered[index] : 0;
            state.pressed = press.of(index);
            if (group < 0) {
                int shown = rootGroup(index);
                auto face = iconFace(canvas.write);
                float plate = 26 * style.s;
                ui::row(canvas, render::rect(box), groupName(shown), L"", nullptr, false, pressState(index), false, face ? plate + style.px(ui::space::Medium) : 0.f);
                if (face) { // the page's symbol in the accent on a 12 % accent plaque: one colour for every page (owner, R5)
                    float left = box.left + style.px(ui::space::Medium), cy = (box.top + box.bottom) / 2.f;
                    auto square = D2D1::RectF(left, cy - plate / 2, left + plate, cy + plate / 2);
                    canvas.fill(square, ui::radius::Row, canvas.accent(ui::alpha::Selection));
                    RECT inner{(LONG)square.left, (LONG)square.top, (LONG)square.right, (LONG)square.bottom};
                    render::text(canvas.rt, canvas.write, pageGlyph(shown), inner, face, 14 * style.s, DWRITE_FONT_WEIGHT_NORMAL,
                                 canvas.accent(), DWRITE_TEXT_ALIGNMENT_CENTER);
                }
                auto summary = summaryFor(rootGroup(index));
                if (!summary.empty()) {
                    RECT label{box.left, box.top, box.right - (LONG)style.px(44), box.bottom};
                    canvas.text(summary, label, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, canvas.fg(ui::alpha::TextDim), DWRITE_TEXT_ALIGNMENT_TRAILING);
                }
                ui::chevron(canvas, box.right - style.px(ui::space::Large), (box.top + box.bottom) / 2.f, true, canvas.fg());
                if (index == RootSections) // the everyday sections above, the way back and the rest below
                    ui::divider(canvas, box.left + style.px(ui::space::Medium), box.right - style.px(ui::space::Medium), (float)box.top - style.px(2));
                continue;
            }
            const auto& field = *rows[index];
            auto text = value(field);
            auto name = path(field.section, field.key);
            bool error = invalid.count(name) != 0;
            if (field.section == L"keys" && field.key == L"emergency") { // the way out of everything: framed in the warning colour (block K)
                auto frame = D2D1::RectF((float)box.left, (float)box.top + style.px(2), (float)box.right, (float)box.bottom - style.px(2));
                canvas.fill(frame, ui::radius::Row, render::color(style.warning, ui::alpha::Selection));
                canvas.stroke(frame, ui::radius::Row, render::color(style.warning, .7f));
            }
            if (field.section == L"@about" && field.key.rfind(L"h-", 0) == 0) { // the heading of a group of buttons: small, no row of its own
                RECT heading{box.left + (LONG)style.px(ui::space::Medium), box.top + (LONG)style.px(ui::space::Medium), box.right, box.bottom};
                canvas.text(fieldName(field), heading, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, canvas.fg(ui::alpha::TextDim));
                continue;
            }
            if ((field.section == L"@about" || field.section == L"@learning") && field.kind == Kind::Action) { // the actions of About are buttons, as wide as their text
                auto name = fieldName(field);
                float widest = 0; // every button of the page is as wide as the longest (R106)
                for (auto other : rows)
                    if ((other->section == L"@about" || other->section == L"@learning") && other->kind == Kind::Action)
                        widest = std::max(widest, ui::measure(canvas.write, fieldName(*other), style.face, style.px(ui::font::Text)) + style.px(2 * ui::space::Large));
                float width = std::min(widest, (float)(box.right - box.left) - style.px(2 * ui::space::Medium));
                float left = box.left + style.px(ui::space::Medium);
                ui::State buttonState;
                buttonState.hot = state.hot;
                buttonState.pressed = state.pressed;
                ui::button(canvas, D2D1::RectF(left, box.top + style.px(5), left + width, box.bottom - style.px(5)), name, ui::Kind::Normal, buttonState);
                continue;
            }
            ui::row(canvas, render::rect(box), L"", L"", nullptr, false, pressState(index), error);
            if (error) canvas.stroke(render::rect(box), ui::radius::Row, render::color(style.danger));
            bool quiet = false; // toggles and sliders show their state in the control, no second line of text
            bool themeRow = field.section == L"@theme"; // a pack of the gallery: thumbnail, name, author, colour dots
            bool plainRow = !themeRow && (field.kind == Kind::Toggle || field.kind == Kind::Indicator || field.kind == Kind::Action);
            bool ruleRow = field.section == L"@rules"; // a rule of the list: name, summary, and ↑ ↓ ✕ at the right end
            RECT label{box.left + (LONG)style.px(ui::space::Medium), box.top,
                       box.right - (LONG)style.px(field.kind == Kind::Indicator || ruleRow ? 144 : themeRow ? 110 : 64),
                       plainRow ? box.bottom : box.top + rowHeight / 2};
            if (themeRow) label.left += (LONG)style.px(76);
            auto labelInk = field.kind != Kind::Action || themeRow ? canvas.fg()
                            : (field.section == L"@restore" || field.key == L"delete") ? render::color(style.danger) : canvas.accent();
            bool glassBlocked = glassRow(field) && !glass::available(); // greyed, with the reason in place of the name
            canvas.text(glassBlocked ? glassBlockedReason() : fieldName(field), label, ui::font::Text, DWRITE_FONT_WEIGHT_MEDIUM,
                        glassBlocked ? canvas.fg(ui::alpha::TextDim) : labelInk);
            RECT detail{label.left, label.bottom, box.right - (LONG)style.px(ruleRow ? 144 : themeRow ? 110 : ui::space::Large), box.bottom};
            if (themeRow) {
                drawThemeRow(canvas, rt, field, box, detail, index);
                continue;
            }
            if (ruleRow) {
                RECT up{box.right - (LONG)style.px(132), box.top, box.right - (LONG)style.px(92), box.bottom};
                RECT down{up.right, box.top, box.right - (LONG)style.px(52), box.bottom};
                RECT remove{down.right, box.top, box.right - (LONG)style.px(12), box.bottom};
                ui::icons::draw(canvas, ui::icons::Up, render::rect(up), canvas.accent(), L"↑", 14.f);
                ui::icons::draw(canvas, ui::icons::Down, render::rect(down), canvas.accent(), L"↓", 14.f);
                ui::icons::draw(canvas, ui::icons::Close, render::rect(remove), render::color(style.danger), L"✕", 14.f);
            }
            if (field.kind == Kind::Action) continue;
            if (field.section == L"windows" && field.key == L"layout") {
                RECT miniature{box.right - (LONG)style.px(92), box.top + (LONG)style.px(8),
                                box.right - (LONG)style.px(12), box.bottom - (LONG)style.px(8)};
                ui::drawTilingThumbnail(canvas, miniature, text);
                label.right = detail.right = miniature.left - (LONG)style.px(8);
            }
            bool input = editing && selected == index;
            if (field.kind == Kind::Toggle || field.kind == Kind::Indicator) {
                int inset = field.kind == Kind::Indicator ? 92 : 14;
                RECT toggle{box.right - (LONG)style.px(inset + 40), box.top + rowHeight / 2 - (LONG)style.px(10),
                            box.right - (LONG)style.px(inset), box.top + rowHeight / 2 + (LONG)style.px(10)};
                ui::State toggleState = state;
                toggleState.disabled = glassBlocked;
                ui::toggle(canvas, render::rect(toggle), text == L"1" && !glassBlocked, toggleState);
                quiet = true;
                if (field.kind == Kind::Indicator) {
                    RECT up{box.right - (LONG)style.px(88), box.top, box.right - (LONG)style.px(48), box.bottom};
                    RECT down{up.right, box.top, box.right - (LONG)style.px(8), box.bottom};
                    ui::icons::draw(canvas, ui::icons::Up, render::rect(up), canvas.accent(), L"↑", 14.f);
                    ui::icons::draw(canvas, ui::icons::Down, render::rect(down), canvas.accent(), L"↓", 14.f);
                }
            } else if (field.kind == Kind::Font) text = fontLabel(field, text);
            else if (field.kind == Kind::Choice || field.kind == Kind::Preset) text = choiceLabel(field, text);
            else if (field.kind == Kind::Number && !input) {
                float left = trackLeft(), right = trackRight(client);
                float y = (float)detail.top + (detail.bottom - detail.top) / 2.f;
                ui::SliderState slider = index < (int)sliders.size() ? sliders[index] : ui::SliderState{};
                float value = integer(text, field.low, field.high) ? (float)std::stoi(text) : (float)field.low;
                ui::slider(canvas, D2D1::RectF(left, y, right, y + style.px(ui::space::Tiny)),
                           (value - field.low) / (field.high - field.low), slider);
                RECT number{(LONG)right + (LONG)style.px(ui::space::Small), box.top + rowHeight / 2, box.right - (LONG)style.px(ui::space::Large), box.bottom};
                canvas.text(text, number, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM, canvas.fg(ui::alpha::TextDim), DWRITE_TEXT_ALIGNMENT_TRAILING);
                quiet = true;
            } else if (field.kind == Kind::Color && text.size() == 6 && text.find_first_not_of(L"0123456789abcdefABCDEF") == std::wstring::npos) {
                unsigned long rgb = std::wcstoul(text.c_str(), nullptr, 16);
                float side = style.px(14), cy = (detail.top + detail.bottom) / 2.f;
                auto swatch = D2D1::RectF((float)detail.left, cy - side / 2, detail.left + side, cy + side / 2);
                canvas.fill(swatch, ui::radius::Check, render::color(RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255)));
                canvas.stroke(swatch, ui::radius::Check, canvas.fg(ui::alpha::FieldBorder));
                detail.left += (LONG)(side + style.px(ui::space::Small));
            }
            if (input) {
                ui::field(canvas, render::rect(detail), true);
                detail.left += (LONG)style.px(ui::space::Tiny);
                text = capturing ? tr::get(tr::PrefCapture) : buffer + L"│";
                if (!capturing) {
                    size_t first = 0, last = text.size();
                    float width = (float)(detail.right - detail.left);
                    while (first < last) {
                        size_t middle = (first + last) / 2;
                        if (ui::measure(canvas.write, text.substr(middle), style.face, style.px(ui::font::Caption)) > width)
                            first = middle + 1;
                        else last = middle;
                    }
                    text = text.substr(first);
                }
            }
            if (auto separator = listSeparator(field); separator && !input && !text.empty()) {
                // Chips: one rounded label per entry, "+N" when the row is full.
                auto items = listItems(text, separator);
                float x = (float)detail.left, top = detail.top + style.px(3), bottom = detail.bottom - style.px(3);
                float pad = style.px(8), gap = style.px(4), limit = detail.right - style.px(44);
                for (size_t k = 0; k < items.size(); ++k) {
                    float width = ui::measure(canvas.write, items[k], style.face, style.px(ui::font::Caption)) + 2 * pad;
                    bool last = k + 1 == items.size();
                    if (x + width > (last ? (float)detail.right : limit)) {
                        auto more = L"+" + std::to_wstring(items.size() - k);
                        float moreWidth = ui::measure(canvas.write, more, style.face, style.px(ui::font::Caption)) + 2 * pad;
                        auto chip = D2D1::RectF(x, top, x + moreWidth, bottom);
                        canvas.fill(chip, ui::radius::Chip, canvas.accent(.14f));
                        canvas.text(more, RECT{(LONG)chip.left, (LONG)chip.top, (LONG)chip.right, (LONG)chip.bottom}, ui::font::Caption,
                                    DWRITE_FONT_WEIGHT_MEDIUM, canvas.accent(), DWRITE_TEXT_ALIGNMENT_CENTER);
                        break;
                    }
                    auto chip = D2D1::RectF(x, top, x + width, bottom);
                    canvas.fill(chip, ui::radius::Chip, render::color(style.field));
                    canvas.stroke(chip, ui::radius::Chip, canvas.fg(ui::alpha::FieldBorder));
                    canvas.text(items[k], RECT{(LONG)chip.left, (LONG)chip.top, (LONG)chip.right, (LONG)chip.bottom}, ui::font::Caption,
                                DWRITE_FONT_WEIGHT_NORMAL, canvas.fg(.9f), DWRITE_TEXT_ALIGNMENT_CENTER);
                    x += width + gap;
                }
                continue;
            }
            if (field.kind == Kind::Hotkey && !input) text = readable(text);
            if (quiet) continue;
            if (text.empty()) text = tr::get(tr::PrefEmpty);
            canvas.text(text, detail, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL,
                        error ? render::color(style.danger) : canvas.fg(ui::alpha::TextDim));
            if (listed(field.kind)) // a choice opens a list: the chevron says the row can be pressed (R48)
                ui::chevron(canvas, box.right - style.px(ui::space::Large), (box.top + box.bottom) / 2.f, true, canvas.fg(ui::alpha::TextDim));
        }
        unfoldFade.end();
        rt->SetTransform(D2D1::Matrix3x2F::Translation((float)originX, 0)); // (end() put the identity back)
        if (group == RulesGroup && !editor && ruleList.empty() && count() >= 2) { // an empty list says what it is for (R111)
            auto under = rowBox(count() - 1, client);
            RECT hint{under.left + (LONG)style.px(ui::space::Medium), under.bottom + (LONG)style.px(ui::space::Small), under.right - (LONG)style.px(ui::space::Medium),
                      under.bottom + (LONG)style.px(64)};
            canvas.text(tr::pick(L"No rules yet. A rule tells NotNow what to do with the windows of one program: float, pin on top, a desktop, a size.",
                                 L"Правил пока нет. Правило говорит NotNow, что делать с окнами одной программы: плавать, держать поверх, на каком столе быть, какого размера."),
                        hint, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, canvas.fg(ui::alpha::TextDim));
        }
        rt->PopAxisAlignedClip();
        if (count() > visibleRows) { // thin scroll thumb, only when the page is longer than the window
            float track = client.bottom - style.px(FooterDp) - listTop(), size = std::max(style.px(24), track * visibleRows / count());
            float offset = (track - size) * std::clamp(scrollShown / std::max(1, count() - visibleRows), 0.f, 1.f);
            float x = client.right - style.px(5);
            canvas.fill(D2D1::RectF(x, listTop() + offset + style.px(4), x + style.px(2), listTop() + offset + size - style.px(4)),
                        1, canvas.fg(.28f));
        }
        const wchar_t* message = failed ? tr::get(tr::PrefSaveFailed) : (invalid.count(L"modules/launcher") || invalid.count(L"modules/panel")) ? tr::get(tr::PrefLauncherRequired)
                       : !notice.empty() ? notice.c_str()
                       : !invalid.empty() ? tr::get(tr::PrefInvalid)
                       : capturing ? tr::get(entries()[selected]->fallback.empty() ? tr::SmartOptionalCapture : tr::PrefCapture)
                       : nullptr;
        if (message) { // status floats above the list: no permanent footer strip
            bool bad = failed || !invalid.empty() || (!notice.empty() && noticeBad);
            float width = std::min<float>(client.right - style.px(32),
                                          ui::measure(canvas.write, message, style.face, style.px(ui::font::Small)) + style.px(28));
            float height = style.px(30), cx = client.right / 2.f, y = client.bottom - style.px(FooterDp) - height - style.px(6);
            auto pill = D2D1::RectF(cx - width / 2, y, cx + width / 2, y + height);
            canvas.fill(pill, ui::radius::Base, render::color(style.field));
            canvas.stroke(pill, ui::radius::Base, bad ? render::color(style.danger) : canvas.fg(ui::alpha::FieldBorder));
            canvas.text(message, RECT{(LONG)pill.left, (LONG)pill.top, (LONG)pill.right, (LONG)pill.bottom}, ui::font::Small,
                        DWRITE_FONT_WEIGHT_NORMAL, bad ? render::color(style.danger) : canvas.fg(), DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        rt->PopLayer();
        rt->SetTransform(D2D1::Matrix3x2F::Identity());
        if (previewsPending) InvalidateRect(window, nullptr, FALSE); // more thumbnails to decode: two per frame
    }
};
}
