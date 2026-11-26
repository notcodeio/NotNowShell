#pragma once
// Part of ui_settings_page.hpp: picking a window, back/propose/reset, selection, entries and lifecycle (included inside class Page)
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
        if (wide && !(group == RulesGroup && editor)) return; // the sections are always listed: nothing above
        if (group == RulesGroup && editor) closeEditor();
        else if (underMore(group)) { // a page behind "More" goes back to that list, on its own row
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
        // deeper: from the root into a page, from More into one of its pages
        travel = next >= 0 && (group < 0 || (group == MoreGroup && underMore(next))) ? 1.f : -1.f;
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
    static bool wallpaperField(const Field& field) { return field.section == L"appearance" && field.key == L"panelWallpaper"; }
    static std::wstring wallpaperLabel(const std::wstring& value) {
        if (value.empty()) return tr::pick(L"Off", L"Выкл");
        if (panelwallpaper::isDesktop(value)) return tr::pick(L"Desktop wallpaper", L"Обои рабочего стола");
        return panelwallpaper::displayName(value);
    }
    void chooseWallpaper(const Field& field, const RECT& client) {
        auto current = value(field);
        std::vector<ui::MenuItem> items;
        auto add = [&](int id, const wchar_t* label, bool checked, const wchar_t* desc = L"") {
            ui::MenuItem item;
            item.id = id;
            item.label = label;
            if (checked) item.detail = L"✓";
            if (desc && *desc) item.description = desc;
            items.push_back(item);
        };
        add(1, tr::pick(L"Off", L"Выкл"), current.empty());
        add(2, tr::pick(L"Desktop wallpaper", L"Обои рабочего стола"), panelwallpaper::isDesktop(current));
        add(3, tr::pick(L"Choose picture…", L"Выбрать картинку…"), !current.empty() && !panelwallpaper::isDesktop(current),
            (!current.empty() && !panelwallpaper::isDesktop(current)) ? current.c_str() : L"");
        auto row = rowBox(selected, client);
        POINT position{row.right, row.bottom};
        screenPoint(position);
        ui::MenuPlacement placement;
        placement.at = position;
        popupOpen = true;
        accessibilitySync();
        int result = ui::popup(*device, style, window, items, placement);
        popupOpen = false;
        if (result == 1) propose(field, L"");
        else if (result == 2) propose(field, L"desktop");
        else if (result == 3) {
            popupOpen = true;
            accessibilitySync();
            auto path = panelwallpaper::pickPicture(window, tr::pick(L"Panel wallpaper", L"Обои панели"), tr::pick(L"Pictures", L"Картинки"));
            popupOpen = false;
            if (!path.empty() && panelwallpaper::validSetting(path)) {
                UINT pw = 0, ph = 0; std::vector<uint8_t> pixels;
                if (panelwallpaper::load(path, 64, 64, pw, ph, pixels)) propose(field, path);
            }
        }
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
        // Pinned icons hold internal ids (exe#id); they are managed from the tray itself, so the list is not shown.
        for (auto& field : fields()) {
            if (field.group != group || (field.section == L"tray" && field.key == L"pinned") || offPage(field)) continue;
            if (field.section == L"launcher" && field.key == L"webSearch" && read(L"launcher", L"webEngine", L"google") != L"custom") continue; // the address is only for "Custom"
            rows.push_back(&field);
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
        if (wide || group < 0 || group == RulesGroup) return rows; // the window has room: nothing is folded away
        std::vector<const Field*> top, more;
        int counted = 0;
        for (auto field : rows) {
            bool gallery = field->group == ThemesGroup || field->section == L"@theme" || field->section == L"@themes";
            bool aside = (!gallery && secondary(*field)) ||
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
        return read(field.section, field.key, field.fallback);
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