#pragma once
// Part of ui_settings_page.hpp: keys, mouse, accessibility (included inside class Page)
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