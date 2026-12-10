#pragma once
// Part of ui_settings_page.hpp: about, diagnostics, theme editor, window mode, settings file and window rules (included inside class Page)
    // ---- Window rules page (group RulesGroup): a list of rules, and an editor for one of them. Rows are Field objects the
    // page builds itself (sections starting with '@'), so selection, scrolling, drawing and accessibility are shared.
    std::vector<rules::Rule> ruleList;   // what the INI holds (also after a failed write: reloaded)
    rules::Rule ruleDraft;               // the rule being edited; written only by "Save rule"
    std::vector<Field> ruleRows;
    Field safeRow{AdvancedGroup, L"@safe", L"restart", L"", Kind::Action}; // "Restart in safe mode" (or leave it): last row of Advanced
    Field restoreRow{RestoreGroup, L"@restore", L"explorer", L"", Kind::Action}; // "Give everything back and exit": last row of "Give Windows back"
    Field learningRow{AboutGroup, L"@learning", L"open", L"", Kind::Action}; // "Show the guide", on the About page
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
        sysAutostartRow{RestoreGroup, L"@sys", L"autostart", L"", Kind::Toggle},
        sysElevatedAutostartRow{RestoreGroup, L"@sys", L"elevatedAutostart", L"", Kind::Toggle};
    bool selectionShown = false; // the highlighted row appears once the pointer or the keyboard picked one: a fresh page highlights nothing (R110)
    bool autostartKnown = false; // asked once when the page opens and after a change (the Store build asks WinRT: never per frame, R43)
    bool elevatedAutostartKnown = false;
    Field giveModeRow{RestoreGroup, L"@give", L"winmode", L"", Kind::Action}; // only while a theme changed the Windows dark/light mode
    Field emergencyRow{RestoreGroup, L"@about", L"emergency", L"", Kind::Text};
    std::set<int> unfolded; // pages whose "More settings" are open; kept while the shell runs
    // The About page: two read-only lines (Text kind, never edited), the language choice (the Appearance field itself) and two buttons.
    Field aboutVersion{AboutGroup, L"@about", L"version", L"", Kind::Text}, aboutConfig{AboutGroup, L"@about", L"config", L"", Kind::Text};
    Field aboutLicenses{AboutGroup, L"@about", L"licenses", L"", Kind::Action}, aboutData{AboutGroup, L"@about", L"data", L"", Kind::Action};
    Field aboutSave{AboutGroup, L"@about", L"save", L"", Kind::Action}, aboutLoad{AboutGroup, L"@about", L"load", L"", Kind::Action}; // a copy of the ini to and from a file (the Store build removes its settings with the app)
    Field aboutHelp{AboutGroup, L"@about", L"h-help", L"", Kind::Text}, aboutMine{AboutGroup, L"@about", L"h-mine", L"", Kind::Text}; // headings of the two groups of buttons
    Field aboutLicence{AboutGroup, L"@about", L"licence", L"", Kind::Text}, aboutPrivacy{AboutGroup, L"@about", L"privacy", L"", Kind::Action};
    Field aboutBuy{AboutGroup, L"@about", L"buy", L"", Kind::Action}; // optional donation link (support_link.hpp / buyUrl)
    static std::wstring parentFolder(const std::wstring& file) { return file.substr(0, file.find_last_of(L"\\/")); }
    std::wstring aboutValue(const std::wstring& key) const {
        if (key == L"version") return std::wstring(product::Version) + L" · " + product::Copyright;
        if (key == L"emergency") return ini(host.config, L"keys", L"emergency", L"Ctrl+Alt+Shift+Escape");
        if (key == L"licence") return tr::pick(L"Open source (MIT License)", L"Открытый исходный код (лицензия MIT)");
        return key == L"config" ? storepkg::realFolder(host.config) : L""; // the real place, as Explorer shows it
    }
    std::wstring sysValue(const std::wstring& key) const {
        if (key == L"taskbar") return read(L"explorer", L"hideTaskbar", L"0") == L"0" ? L"1" : L"0"; // on = the Windows taskbar is shown
        if (key == L"snap") return read(L"windows", L"disableSnap", L"1") == L"0" ? L"1" : L"0";     // on = Windows Snap is left on
        if (key == L"elevatedAutostart") return elevatedAutostartKnown ? L"1" : L"0";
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
        } else if (field.key == L"elevatedAutostart") {
            wchar_t module[32768]{};
            GetModuleFileNameW(nullptr, module, 32768);
            if (elevated_autostart::apply(on, module, L"--user-config", !storepkg::packaged())) {
                elevatedAutostartKnown = elevated_autostart::enabled();
                if (on && autostart::enabled()) setAutostart(false);
            } else {
                noticeBad = true;
                notice = tr::pick(L"Administrator confirmation is needed to change elevated startup.",
                                  L"Для изменения повышенного автозапуска требуется подтверждение администратора.");
            }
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
    // theme.ini and preview.png in the user's themes folder).
    bool themeEditor = false;
    std::wstring editName, editAuthor, editDescription;
    Field editNameRow{ThemesGroup, L"@edit", L"name", L"", Kind::Text}, editAuthorRow{ThemesGroup, L"@edit", L"author", L"", Kind::Text},
        editDescriptionRow{ThemesGroup, L"@edit", L"description", L"", Kind::Text},
        editSaveRow{ThemesGroup, L"@edit", L"save", L"", Kind::Action}, editCancelRow{ThemesGroup, L"@edit", L"cancel", L"", Kind::Action},
        editReplaceRow{ThemesGroup, L"@edit", L"replace", L"", Kind::Action}, editKeepRow{ThemesGroup, L"@edit", L"keep", L"", Kind::Action};
    bool themeConflict = false; // Save found a pack of the same name: the two rows below Save ask "replace" or "keep both"
    static const Field* appearanceField(const wchar_t* key) {
        for (const auto& field : fields())
            if (field.section == L"appearance" && field.key == key) return &field;
        return nullptr;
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
    // Writes <user themes>\<name>\theme.ini (+ preview.png). Only what makes the look differ is written: the four colours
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
                                                                   {L"launcher", ""}, {L"windows", ""}};
        auto put = [&](const std::wstring& section, const std::wstring& key, const std::wstring& value) {
            for (auto& [part, lines] : parts)
                if (part == section) lines += utf8(key) + "=" + utf8(value) + "\n";
        };
        put(L"colors", L"palette", builtIn ? palette : std::wstring(L"custom"));
        for (const auto& [section, key] : themepack::allowedKeys()) {
            std::wstring sectionName = section, keyName = key;
            if (keyName == L"palette") continue; // below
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
                 (preview ? L"" : tr::pick(L" (no preview picture)", L" (без картинки-превью)"));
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
        themeRows.push_back({ThemesGroup, L"@themes", L"wallpaper", L"", Kind::Action});
        themeRows.push_back({ThemesGroup, L"@themes", L"picture", L"", Kind::Action});
        for (const auto& pack : packs) themeRows.push_back({ThemesGroup, L"@theme", pack.id, pack.shownName(tr::russian()), Kind::Action});
        for (auto key : {L"themeKeepPanel", L"themeKeepFont"}) // the locks: ordinary switches of the INI, shown in the gallery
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
    // A picture for "make a theme from a picture". Empty when the dialog is cancelled or cannot open.
    std::wstring askPicture() {
        IFileDialog* dialog = nullptr;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return L"";
        COMDLG_FILTERSPEC filters[] = {{L"Pictures", L"*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.tiff;*.webp;*.jfif"}};
        dialog->SetFileTypes(1, filters);
        dialog->SetTitle(tr::pick(L"Make a theme from a picture…", L"Сделать тему из картинки…"));
        FILEOPENDIALOGOPTIONS options = 0;
        dialog->GetOptions(&options);
        dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | FOS_FILEMUSTEXIST);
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
    // Following the desktop would replace a theme the user just chose. The switch is theirs, not a theme key.
    void stopFollowingWallpaper() {
        if (read(L"appearance", L"wallpaperTheme", L"0") == L"1") queue(L"appearance", L"wallpaperTheme", L"0");
    }
    // Builds a theme from the current wallpaper, or from a picture the user picks, saves it as the
    // `from-wallpaper` pack and applies it. A picked picture turns following off so the desktop does not replace it.
    void makeWallpaperTheme(bool picture) {
        notice.clear();
        noticeBad = false;
        std::wstring path = picture ? askPicture() : wallpaperseed::currentPath();
        if (picture && path.empty()) return; // the dialog was cancelled
        auto scheme = palettegen::schemeOf(read(L"appearance", L"wallpaperThemeScheme", L"auto"));
        auto theme = path.empty() ? palettegen::Result{} : wallpapertheme::fromFile(path, scheme);
        if (!theme.ok) {
            noticeBad = true;
            notice = picture ? tr::pick(L"That picture could not be read.", L"Эту картинку не удалось прочитать.")
                             : tr::pick(L"Windows has no wallpaper picture to read.", L"У Windows нет картинки обоев, которую можно прочитать.");
            changed();
            return;
        }
        auto folder = wallpapertheme::packFolder(host.config);
        if (!wallpapertheme::savePack(folder, theme)) {
            noticeBad = true;
            notice = tr::pick(L"The theme could not be saved.", L"Тему не удалось сохранить.");
            changed();
            return;
        }
        if (device && device->factories())
            themepreview::savePng(device->d2dFactory, std::filesystem::path(folder) / L"preview.png",
                                  themepreview::Mock{theme.background, theme.foreground, theme.accent, theme.muted});
        rememberLook();
        std::vector<themepack::Change> changes;
        for (const auto& item : palettegen::assignments(theme, false)) changes.push_back({item.section, item.key, item.value});
        applyChanges(changes, L"theme/from-wallpaper");
        if (picture) stopFollowingWallpaper();
        else queue(L"appearance", L"wallpaperThemeKey", wallpaperseed::keyFor(path) + L"|" + palettegen::schemeName(scheme));
        reloadThemes();
        for (int index = 0; index < (int)themeRows.size(); ++index)
            if (themeRows[index].section == L"@theme" && themeRows[index].key == wallpapertheme::PackId) selected = index;
        ensureVisible();
        notice = picture ? tr::pick(L"A theme was made from the picture and saved with your themes. You can edit it.",
                                    L"Тема собрана из картинки и сохранена среди ваших тем. Её можно править.")
                         : tr::pick(L"A theme was made from the wallpaper and saved with your themes. You can edit it.",
                                    L"Тема собрана из обоев и сохранена среди ваших тем. Её можно править.");
        changed();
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
            stopFollowingWallpaper();
            auto back = lookBefore;
            lookBefore.clear();
            applyChanges(back, L"theme/undo");
            restoreWindowsMode();
            rebuildRows();
            notice = tr::pick(L"The look before the themes is back", L"Прежнее оформление возвращено");
            return;
        }
        if (field.section == L"@themes" && field.key == L"default") {
            stopFollowingWallpaper();
            rememberLook();
            applyChanges(themepack::defaultLook(), L"theme/default");
            applyWindowsMode(themepack::defaultLook());
            notice = tr::pick(L"Default look applied", L"Оформление по умолчанию применено");
            return;
        }
        if (field.section == L"@themes" && field.key == L"new") { openThemeEditor(); return; }
        if (field.section == L"@themes" && (field.key == L"wallpaper" || field.key == L"picture")) {
            makeWallpaperTheme(field.key == L"picture");
            return;
        }
        const auto* pack = packOf(field.key);
        if (!pack) return;
        if (!pack->problem.empty()) {
            notice = tr::pick(L"This theme cannot be applied: ", L"Эту тему нельзя применить: ") + pack->problem;
            noticeBad = true;
            return;
        }
        if (pack->id != wallpapertheme::PackId) stopFollowingWallpaper();
        rememberLook();
        applyChanges(pack->changes, L"theme/" + pack->id);
        applyWindowsMode(pack->changes);
        notice = tr::pick(L"Theme applied: ", L"Тема применена: ") + pack->name;
    }
    // "licenses" sits next to the program in the shipped package; a development build has none.
    void openAbout(const std::wstring& key) {
        std::wstring target;
        if (key == L"privacy") target = L"https://marksheindes.github.io/notnow-privacy/";
        else if (key == L"buy") target = supportUrl(host.config);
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
        else if (key == L"monitor") {
            int n = std::stoi(value);
            if (n != rule.monitor) rule.monitorKey.clear();
            rule.monitor = n;
        }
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
            else if (!rule.monitorKey.empty()) add(tr::pick(L"monitor (ID)", L"монитор (по ID)"));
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