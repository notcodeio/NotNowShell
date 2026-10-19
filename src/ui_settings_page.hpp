#pragma once
#include "ui_settings_model.hpp"
#include "ui_slider.hpp"
#include "ui_menu.hpp"
#include "config_transaction.hpp"
#include "strings.hpp"
#include "ui_settings_capture.hpp"
#include "ui_tiling_preview.hpp"
#include "accessibility_types.hpp"
#include <commdlg.h>
#include <cmath>
#include <map>

namespace preferences {
// Sections of the settings page. Language (a single choice) lives in Appearance.
inline constexpr int GroupCount = 6;
inline tr::Id groupLabel(int group) {
    const tr::Id labels[] = {tr::SettingsAppearance, tr::PrefWindows, tr::PrefKeys, tr::PrefPanelModules,
                            tr::PrefTray, tr::PrefLauncher};
    return group >= 0 && group < GroupCount ? labels[group] : tr::ActSettings;
}
inline tr::Id fieldLabel(const Field& field) {
    static const std::map<std::wstring, tr::Id> labels = {
        {L"appearance/palette", tr::SettingsTheme}, {L"appearance/background", tr::PrefBackground},
        {L"appearance/foreground", tr::PrefForeground}, {L"appearance/accent", tr::PrefAccent},
        {L"appearance/muted", tr::PrefMuted}, {L"appearance/font", tr::PrefFont},
        {L"appearance/panelOpacity", tr::PrefPanelOpacity}, {L"appearance/popupOpacity", tr::PrefPopupOpacity},
        {L"appearance/settingsOpacity", tr::PrefLauncherOpacity}, {L"windows/tiling", tr::PrefTiling},
        {L"windows/gap", tr::SettingsGap}, {L"windows/masterPercent", tr::SettingsMasterRatio},
        {L"windows/workspaces", tr::SettingsWorkspaces}, {L"windows/layout", tr::MenuLayout},
        {L"windows/gameFloat", tr::PrefGameFloat}, {L"keys/modifier", tr::PrefModifier},
        {L"windows/smartMinWidth", tr::SmartMinWidth}, {L"windows/smartMinHeight", tr::SmartMinHeight},
        {L"windows/preset", tr::SmartPreset}, {L"windows/smartInsertion", tr::SmartInsertion},
        {L"windows/includeProcesses", tr::SmartInclude}, {L"windows/excludeProcesses", tr::SmartExclude},
        {L"windows/activeBorder", tr::SmartActiveBorder}, {L"windows/borderWidth", tr::SmartBorderWidth},
        {L"windows/motion", tr::SmartMotion},
        {L"windows/layoutMemory", tr::LayoutMemory},
        {L"windows/ribbonPercent", tr::RibbonWidth},
        {L"keys/launcher", tr::SettingsOpenLauncher}, {L"keys/settings", tr::ActSettings},
        {L"keys/tile", tr::SettingsToggleTiling}, {L"keys/float", tr::SettingsFloating},
        {L"keys/layout", tr::SettingsNextLayout}, {L"keys/next", tr::PrefNext},
        {L"keys/previous", tr::PrefPrevious}, {L"keys/growMaster", tr::PrefGrow},
        {L"keys/shrinkMaster", tr::PrefShrink}, {L"keys/emergency", tr::PrefEmergency},
        {L"keys/focusLeft", tr::SmartFocusLeft}, {L"keys/focusRight", tr::SmartFocusRight},
        {L"keys/focusUp", tr::SmartFocusUp}, {L"keys/focusDown", tr::SmartFocusDown},
        {L"keys/swapLeft", tr::SmartSwapLeft}, {L"keys/swapRight", tr::SmartSwapRight},
        {L"keys/swapUp", tr::SmartSwapUp}, {L"keys/swapDown", tr::SmartSwapDown}, {L"keys/undoTiling", tr::SmartUndo},
        {L"appearance/panelPosition", tr::SettingsPanelPosition}, {L"appearance/panelHeight", tr::SettingsPanelHeight},
        {L"appearance/panelMargin", tr::PrefMargin}, {L"appearance/panelRadius", tr::PrefRadius},
        {L"modules/windows", tr::SettingsWindowsModule}, {L"modules/panel", tr::SettingsPanelModule},
        {L"modules/launcher", tr::SettingsLauncherModule}, {L"modules/tray", tr::SettingsTrayModule},
        {L"mouse/workspaceWheel", tr::SettingsWheel}, {L"mouse/taskMiddleClose", tr::SettingsMiddle},
        {L"tray/collapse", tr::PrefCollapse}, {L"tray/takeover", tr::PrefTakeover},
        {L"tray/pinned", tr::PrefPinned}, {L"tray/layout", tr::PrefKeyboard},
        {L"tray/network", tr::MenuNetwork}, {L"tray/sound", tr::MenuSound},
        {L"tray/battery", tr::PrefBattery}, {L"tray/files", tr::MenuFiles}, {L"tray/quick", tr::PrefQuickSettings},
        {L"keys/quick", tr::PrefQuickHotkey}, {L"keys/center", tr::PrefCenterHotkey}, {L"keys/overview", tr::PrefOverviewHotkey},
        {L"launcher/ai", tr::PrefAi}, {L"launcher/games", tr::PrefGames},
        {L"launcher/history", tr::SettingsHistory}, {L"launcher/storeApps", tr::PrefStoreApps},
        {L"launcher/width", tr::PrefWidth}, {L"launcher/maxResults", tr::PrefMaxResults},
        {L"launcher/refreshSeconds", tr::PrefRefreshSeconds},
        {L"launcher/fileIndex", tr::PrefFileSearch}, {L"launcher/fileIndexDrives", tr::PrefFileDrives},
        {L"launcher/fileIndexExclude", tr::PrefFileExclude}, {L"launcher/calculator", tr::PrefCalculator},
        {L"launcher/fileIndexMft", tr::PrefFileMft}, {L"launcher/fileContentFolders", tr::PrefFileContent},
        {L"launcher/webSearch", tr::PrefWebSearch}, {L"applications/File Manager", tr::SettingsFileManager},
        {L"ui/language", tr::PrefLanguage}
    };
    auto found = labels.find(field.section + L"/" + field.key);
    return found == labels.end() ? tr::ActSettings : found->second;
}
inline std::wstring choiceLabel(const std::wstring& value) {
    static const std::map<std::wstring, tr::Id> labels = {
        {L"custom", tr::SettingsKeepTheme}, {L"master", tr::MenuLayoutMaster}, {L"grid", tr::MenuLayoutGrid},
        {L"smart", tr::MenuLayoutSmart},
        {L"ribbon", tr::RibbonLayout},
        {L"groups",tr::GroupsLayout},
        {L"manual", tr::SmartManual}, {L"comfortable", tr::SmartComfortable}, {L"compact", tr::SmartCompact},
        {L"spacious", tr::SmartSpacious}, {L"horizontal", tr::SmartHorizontal}, {L"vertical", tr::SmartVertical},
        {L"columns", tr::MenuLayoutColumns}, {L"monocle", tr::MenuLayoutMonocle}, {L"top", tr::SettingsTop},
        {L"bottom", tr::SettingsBottom}, {L"left", tr::SettingsLeft}, {L"right", tr::SettingsRight},
        {L"auto", tr::PrefAuto}, {L"en", tr::PrefEnglish}, {L"ru", tr::PrefRussian},
        {L"AetherUIFiles.exe", tr::FilesManagerAether}, {L"explorer.exe", tr::FilesManagerExplorer}
    };
    auto found = labels.find(value);
    if (found != labels.end()) return tr::get(found->second);
    if (value == L"aether") return L"AetherUI";
    if (value == L"tokyo") return L"Tokyo Night";
    if (value == L"gruvbox") return L"Gruvbox";
    if (value == L"nord") return L"Nord";
    if (value == L"light") return tr::pick(L"Light", L"Светлая");
    if (value == L"material") return tr::pick(L"Wallpaper (Material)", L"По обоям (Material)");
    if (value == L"ctrlalt") return L"Ctrl+Alt";
    if (value == L"win") return L"Win";
    return value;
}
inline std::wstring choiceLabel(const Field& field, const std::wstring& value) {
    if (field.section == L"windows" && field.key == L"motion")
        return tr::get(value == L"off" ? tr::SmartMotionOff : tr::SmartMotionSystem);
    return field.section == L"windows" && field.key == L"smartInsertion" && value == L"auto"
               ? tr::get(tr::SmartAdaptive) : choiceLabel(value);
}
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
    float resetHot = 0;
    a11y::Bridge accessible;
    bool accessPaused = false;
    static constexpr UINT_PTR WriteTimer = 77;
public:
    // Header and bottom padding in DIP; status messages float above the list instead of owning a footer strip.
    static constexpr int TopDp = 72, FooterDp = 12;
private:
    static std::wstring path(const std::wstring& section, const std::wstring& key) { return section + L"/" + key; }
    void changed(bool publish = true) {
        SetPropW(window, L"AetherUI.SettingsMode", (HANDLE)(UINT_PTR)(active ? 1 : 0));
        SetPropW(window, L"AetherUI.SettingsPage", (HANDLE)(UINT_PTR)(group + 2));
        SetPropW(window, L"AetherUI.SettingsSelected", (HANDLE)(UINT_PTR)(selected + 1));
        SetPropW(window, L"AetherUI.SettingsInvalid", (HANDLE)(UINT_PTR)(!invalid.empty() || failed));
        SetPropW(window, L"AetherUI.SettingsPending", (HANDLE)(UINT_PTR)pending.size());
        if (publish) accessibilitySync();
        if (wake) wake();
        InvalidateRect(window, nullptr, FALSE);
    }
    std::wstring read(const std::wstring& section, const std::wstring& key, const std::wstring& fallback) const {
        auto found = drafts.find(path(section, key));
        return found == drafts.end() ? ini(host.config, section.c_str(), key.c_str(), fallback.c_str()) : found->second;
    }
    bool bindingsValid() const {
        std::vector<std::pair<UINT, UINT>> used;
        UINT modifier = read(L"keys", L"modifier", host.shell ? L"win" : L"ctrlalt") == L"win"
                            ? MOD_WIN : MOD_CONTROL | MOD_ALT;
        auto reserve = [&](const std::wstring& value, bool optional = false) {
            if (optional && value.empty()) return true;
            UINT modifiers = 0, key = 0;
            if (!parseHotkey(value, modifiers, key, modifier)) return false;
            if (optional && !safeOptionalHotkey(modifiers, key)) return false;
            auto chord = std::make_pair(modifiers, key);
            if (std::find(used.begin(), used.end(), chord) != used.end()) return false;
            used.push_back(chord);
            return true;
        };
        for (auto& field : fields())
            if (field.kind == Kind::Hotkey && !reserve(read(field.section, field.key, field.fallback), field.fallback.empty())) return false;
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
            // light and material colour themselves (skin.hpp): nothing is written to the four colour keys
            if (field.kind == Kind::Preset && field.section == L"appearance" && value != L"custom" && value != L"light" &&
                value != L"material") {
                const wchar_t* palettes[][4] = {{L"181B24", L"C6D0F5", L"8CAAEE", L"8B91AD"},
                    {L"1A1B26", L"C0CAF5", L"7AA2F7", L"565F89"}, {L"282828", L"EBDBB2", L"D79921", L"928374"},
                    {L"2E3440", L"D8DEE9", L"88C0D0", L"81A1C1"}};
                auto index = std::find(field.options.begin(), field.options.end(), value) - field.options.begin() - 1;
                const wchar_t* keys[] = {L"background", L"foreground", L"accent", L"muted"};
                for (int color = 0; color < 4; ++color) queue(L"appearance", keys[color], palettes[index][color], name);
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
            if (field.kind == Kind::Color) queue(L"appearance", L"palette", L"custom", name);
        }
        changed();
    }
    void cancelEdit() { captureHook.stop(); editing = capturing = replace = false; buffer.clear(); }
    void requestReset() {
        if (group < 0) return;
        std::vector<ui::MenuItem> items(2);
        items[0].id = 1; items[0].label = tr::get(tr::SmartReset); items[0].danger = true;
        items[0].detail = tr::get(tr::SmartResetHint);
        items[1].id = 2; items[1].label = tr::get(tr::Cancel);
        RECT client{};
        GetClientRect(window, &client);
        POINT anchor{client.right - (LONG)style.px(12), (LONG)style.px(52)};
        ClientToScreen(window, &anchor);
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
        cancelEdit();
        group = next;
        selected = scroll = 0;
        selection = scrollShown = 0;
        transition = 0;
        changed();
    }
    void ensureVisible() {
        if (selected < scroll) scroll = selected;
        if (selected >= scroll + visibleRows) scroll = selected - visibleRows + 1;
    }
    int at(int y) const {
        int index = (int)((y - top) / (float)rowHeight + scrollShown);
        return y >= top && index >= 0 && index < count() ? index : -1;
    }
    RECT rowBox(int index, const RECT& client) const {
        int inset = (int)style.px(ui::space::Small);
        int y = top + (int)((index - scrollShown) * rowHeight);
        return {inset, y, client.right - inset, y + rowHeight};
    }
    // Windows' colour dialog for colour fields (typing a hex value still works); comdlg32 is loaded only when needed.
    bool pickColor(const Field& field) {
        using Choose = BOOL(WINAPI*)(LPCHOOSECOLORW);
        static auto choose = (Choose)GetProcAddress(LoadLibraryExW(L"comdlg32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32), "ChooseColorW");
        if (!choose) return false;
        auto hex = [](const std::wstring& text, COLORREF fallback) {
            if (text.size() != 6 || text.find_first_not_of(L"0123456789abcdefABCDEF") != std::wstring::npos) return fallback;
            unsigned long rgb = std::wcstoul(text.c_str(), nullptr, 16);
            return RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255);
        };
        static COLORREF custom[16]{};
        const wchar_t* palette[] = {L"background", L"foreground", L"accent", L"muted"};
        for (int index = 0; index < 4; ++index) custom[index] = hex(read(L"appearance", palette[index], L""), RGB(0, 0, 0));
        CHOOSECOLORW dialog{};
        dialog.lStructSize = sizeof(dialog);
        dialog.hwndOwner = window;
        dialog.rgbResult = hex(value(field), RGB(128, 128, 128));
        dialog.lpCustColors = custom;
        dialog.Flags = CC_RGBINIT | CC_FULLOPEN | CC_ANYCOLOR;
        popupOpen = true; // the dialog takes the focus: the launcher stays open
        BOOL chosen = choose(&dialog);
        popupOpen = false;
        if (chosen) {
            wchar_t text[8];
            swprintf(text, 8, L"%02X%02X%02X", GetRValue(dialog.rgbResult), GetGValue(dialog.rgbResult), GetBValue(dialog.rgbResult));
            propose(field, text);
        }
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
    void choose(const Field& field, const RECT& client) {
        std::vector<ui::MenuItem> items;
        auto current = value(field);
        for (size_t index = 0; index < field.options.size(); ++index) {
            ui::MenuItem item;
            item.id = (int)index + 1;
            item.label = choiceLabel(field, field.options[index]);
            if (field.options[index] == current) item.detail = L"✓";
            if (field.section == L"windows" && field.key == L"layout" && field.options[index] == L"ribbon") item.description = tr::get(tr::RibbonHint);
            if (field.section == L"windows" && field.key == L"layout" && field.options[index] == L"groups") item.description = tr::get(tr::GroupsHint);
            items.push_back(item);
        }
        auto row = rowBox(selected, client);
        POINT position{row.right, row.bottom};
        ClientToScreen(window, &position);
        ui::MenuPlacement placement;
        placement.at = position;
        popupOpen = true;
        accessibilitySync();
        int result = ui::popup(*device, style, window, items, placement);
        popupOpen = false;
        if (result > 0 && result <= (int)field.options.size()) propose(field, field.options[result - 1]);
        SetForegroundWindow(window);
        SetFocus(window);
        changed();
    }

public:
    bool active = false, returning = false, popupOpen = false, dragging = false;
    int group = -1, selected = 0, visibleRows = 9, top = 108, rowHeight = 50;
    float transition = 1;
    ui::Style style;
    void init(const Host& owner, HWND target, render::Device& renderer, void (*animate)()) {
        host = owner; window = target; device = &renderer; wake = animate;
        accessible.attach(window);
        refresh();
    }
    void refresh() { style.init(host.config, GetDpiForWindow(window)); changed(); }
    std::vector<const Field*> entries() const {
        std::vector<const Field*> rows;
        // Pinned icons hold internal ids (exe#id); they are managed from the tray itself, so the list is not shown.
        for (auto& field : fields())
            if (field.group == group && !(field.section == L"tray" && field.key == L"pinned")) rows.push_back(&field);
        if (group == 4) {
            auto order = indicators(read(L"tray", L"indicators", L"layout,network,sound,battery,files"));
            auto rank = [&](const Field* field) {
                auto found = std::find(order.begin(), order.end(), field->key);
                return field->kind != Kind::Indicator ? -1 : (int)(found - order.begin());
            };
            std::stable_sort(rows.begin(), rows.end(), [&](auto first, auto second) { return rank(first) < rank(second); });
        }
        return rows;
    }
    int count() const { return group < 0 ? GroupCount : (int)entries().size(); }
    std::wstring value(const Field& field) const {
        if (field.kind == Kind::Indicator) {
            auto order = indicators(read(L"tray", L"indicators", L"layout,network,sound,battery,files"));
            return std::find(order.begin(), order.end(), field.key) == order.end() ? L"0" : L"1";
        }
        return read(field.section, field.key, field.fallback);
    }
    void enter() { active = true; accessPaused = false; returning = false; failed = false; selectGroup(-1); }
    void pause() {
        accessPaused = true;
        cancelEdit();
        dragging = false;
        if (GetCapture() == window) ReleaseCapture();
        accessibilitySync();
    }
    void resume() { accessPaused = false; accessibilitySync(); }
    void stop() { accessible.detach(); flush(); cancelEdit(); KillTimer(window, WriteTimer); }
    void leave() {
        flush();
        cancelEdit();
        drafts.clear(); invalid.clear();
        active = false; returning = true; transition = 0;
        changed();
    }
    bool flush() {
        KillTimer(window, WriteTimer);
        if (pending.empty()) return true;
        auto backup = std::wstring(host.config) + L".before-settings.bak";
        ConfigTransaction transaction(host.config);
        bool success = CopyFileW(host.config, backup.c_str(), FALSE) && transaction.begin();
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
        if ((group == 1 || group == 2) && !bindingsValid()) {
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
        if (group == 4) queue(L"tray", L"indicators", L"layout,network,sound,battery,files", origin);
        changed();
        return true;
    }
    bool timer(WPARAM id) { if (id != WriteTimer) return false; flush(); return true; }
    bool step(float dt) {
        bool busy = ui::approach(transition, 1.f, dt, ui::time::Open);
        busy |= ui::approach(resetHot, hover == -2 ? 1.f : 0.f, dt, ui::time::Hover);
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
        if (group < 0) { selectGroup(selected); return; }
        auto rows = entries();
        if (selected >= (int)rows.size()) return;
        const auto field = *rows[selected];
        auto current = value(field);
        if (field.kind == Kind::Indicator) {
            auto order = read(L"tray", L"indicators", L"layout,network,sound,battery,files");
            order = activate ? toggleIndicator(order, field.key) : moveIndicator(order, field.key, direction);
            queue(L"tray", L"indicators", order);
            auto reordered = entries();
            for (size_t index = 0; index < reordered.size(); ++index)
                if (reordered[index]->key == field.key) selected = (int)index;
        } else if (field.kind == Kind::Toggle) propose(field, current == L"1" ? L"0" : L"1");
        else if (field.kind == Kind::Color && activate && pickColor(field)) {
        }
        else if (field.kind == Kind::Choice || field.kind == Kind::Preset) {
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
        if (key == VK_LEFT && !capturing && !editing &&
            ((modifiers == UINT_MAX ? winkeys::currentMods() : modifiers) & MOD_ALT)) {
            if (group >= 0) selectGroup(-1); else leave();
            return true;
        }
        bool ctrl = GetKeyState(VK_CONTROL) < 0;
        if (ctrl && key == 'R' && !capturing && !editing && group >= 0) { requestReset(); return true; }
        if (ctrl && key >= '1' && key < (UINT)('1' + GroupCount) && !capturing) { selectGroup((int)key - '1'); return true; }
        if (capturing) {
            if (key == VK_ESCAPE) { cancelEdit(); changed(); return true; }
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
            else return true;
            auto rows = entries();
            propose(*rows[selected], chord);
            cancelEdit(); changed(); return true;
        }
        if (editing) {
            if (key == VK_ESCAPE) {
                auto field = entries()[selected];
                auto name = path(field->section, field->key);
                for (auto item = pending.begin(); item != pending.end();) {
                    if (item->second.origin != name) { ++item; continue; }
                    drafts.erase(item->first);
                    item = pending.erase(item);
                }
                drafts.erase(name); invalid.erase(name);
                cancelEdit(); leave(); return true;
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
                if (buffer.empty()) { leave(); return true; }
                if (replace) buffer.clear();
                else if (!buffer.empty()) buffer.pop_back();
                replace = false;
                propose(*entries()[selected], buffer); return true;
            }
            if (key == VK_TAB) cancelEdit();
            else return true;
        }
        if (key == VK_ESCAPE || key == VK_BACK) { leave(); return true; }
        if (key == VK_TAB) {
            int direction = GetKeyState(VK_SHIFT) < 0 ? -1 : 1;
            selectGroup(group < 0 ? (direction > 0 ? 0 : GroupCount - 1) : (group + direction + GroupCount) % GroupCount); return true;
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
    float trackLeft() const { return style.px(20); }
    float trackRight(const RECT& client) const { return client.right - style.px(76); }
    void drag(int x, const RECT& client) {
        auto rows = entries();
        if (group < 0 || selected >= (int)rows.size()) return;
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
        if (field->kind != Kind::Number || x < trackLeft() || y < box.top + rowHeight / 2) return false;
        cancelEdit(); selected = index; dragging = true;
        drag(x, client);
        return true;
    }
    void mouse(int x, int y, const RECT& client, bool click) {
        hover = at(y);
        if (group >= 0 && y < (int)style.px(64) && x > client.right - (int)style.px(132)) hover = -2;
        if (y >= client.bottom - (int)style.px(FooterDp)) hover = -1;
        if (!click) { if (hover >= 0 && hover != selected && !editing && !capturing) selected = hover; // one highlight: the pointer moves the selection
            changed(false); return; }
        if (group >= 0 && y < (int)style.px(64) && x > client.right - (int)style.px(132)) {
            requestReset(); return;
        }
        if (y < (int)style.px(64) && x < (int)style.px(56)) {
            if (group < 0) leave(); else selectGroup(-1);
            return;
        }
        if (hover < 0) return;
        cancelEdit(); selected = hover;
        if (group >= 0) {
            auto field = entries()[selected];
            if (field->kind == Kind::Choice || field->kind == Kind::Preset) { choose(*field, client); return; }
            if (field->kind == Kind::Indicator && x > client.right - (int)style.px(88)) {
                adjust(x > client.right - (int)style.px(48) ? 1 : -1); return;
            }
        }
        adjust(1, true);
    }
    void wheel(int direction) {
        cancelEdit(); hover = -1;
        selected = std::clamp(selected + direction, 0, count() - 1);
        ensureVisible(); changed();
    }
    void pointerLeave() { hover = -1; changed(false); }
    static LONG fieldIdentity(const Field& field) {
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
            auto& labels = strings.back();
            items.push_back({id, role, state, actions, bounds, labels.name.c_str(), labels.value.c_str(),
                             labels.description.c_str(), labels.action.c_str(), labels.shortcut.c_str()});
        };
        RECT client{}; GetClientRect(window, &client);
        if (active) {
            add(1, ROLE_SYSTEM_PUSHBUTTON, 0, a11y::Activate,
                {0, 0, (LONG)style.px(56), (LONG)style.px(64)}, {tr::get(tr::FilesBack), L"", L"", tr::get(tr::FilesBack), L"Alt+Left"});
            if (group >= 0)
                add(2, ROLE_SYSTEM_PUSHBUTTON, 0, a11y::Activate,
                    {client.right - (LONG)style.px(132), 0, client.right, (LONG)style.px(64)},
                    {tr::get(tr::SmartReset), L"", tr::get(tr::SmartResetHint), tr::get(tr::SmartReset), L"Ctrl+R"});
            auto rows = entries();
            for (int index = 0; index < count(); ++index) {
                RECT bounds{(LONG)style.px(8), top + (index - scroll) * rowHeight, client.right - (LONG)style.px(8),
                            top + (index - scroll + 1) * rowHeight};
                LONG state = STATE_SYSTEM_FOCUSABLE;
                if (bounds.top < top || bounds.bottom > client.bottom - (LONG)style.px(FooterDp)) state |= STATE_SYSTEM_OFFSCREEN;
                if (group < 0) {
                    add(1000 + index, ROLE_SYSTEM_PUSHBUTTON, state, a11y::Focus | a11y::Activate, bounds,
                        {tr::get(groupLabel(index)), L"", tr::get(tr::PrefRootHint), tr::get(tr::FilesOpen),
                         L"Ctrl+" + std::to_wstring(index + 1)});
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
                } else if (field.kind == Kind::Choice || field.kind == Kind::Preset) {
                    role = ROLE_SYSTEM_COMBOBOX; state |= STATE_SYSTEM_HASPOPUP;
                    current = choiceLabel(field, current);
                    detail.clear();
                    for (const auto& option : field.options) {
                        if (!detail.empty()) detail += L", ";
                        detail += choiceLabel(field, option);
                    }
                } else if (field.kind == Kind::Number) {
                    role = ROLE_SYSTEM_SLIDER;
                    detail = std::to_wstring(field.low) + L"…" + std::to_wstring(field.high) + L". " + detail;
                }
                if (invalid.count(name)) { state |= STATE_SYSTEM_ALERT_HIGH; detail = tr::get(tr::PrefInvalid); }
                if (failed) detail = tr::get(tr::PrefSaveFailed);
                add(fieldIdentity(field), role, state, actions, bounds,
                    {tr::get(fieldLabel(field)), current, detail,
                     tr::get(field.kind == Kind::Choice || field.kind == Kind::Preset ? tr::FilesOpen : tr::PrefAccessChange), L""});
            }
            add(3, ROLE_SYSTEM_STATICTEXT, STATE_SYSTEM_READONLY, 0,
                {0, client.bottom - (LONG)style.px(FooterDp), client.right, client.bottom}, {tr::get(statusLabel()), L"", L"", L"", L""});
        }
        a11y::View view;
        view.active = active && !accessPaused && !popupOpen;
        view.name = tr::get(groupLabel(group)); view.description = tr::get(statusLabel());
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
        if (request.child == 1 && request.action == a11y::Activate) {
            if (group >= 0) selectGroup(-1); else leave(); return TRUE;
        }
        if (request.child == 2 && group >= 0 && request.action == a11y::Activate) { requestReset(); return TRUE; }
        int index = -1;
        auto rows = entries();
        if (group < 0 && request.child >= 1000 && request.child < 1007) index = request.child - 1000;
        if (group >= 0)
            for (size_t current = 0; current < rows.size(); ++current)
                if (fieldIdentity(*rows[current]) == request.child) index = (int)current;
        if (index < 0 || index >= count()) return FALSE;
        cancelEdit(); selected = index; ensureVisible(); selection = (float)selected; scrollShown = (float)scroll;
        SetFocus(window);
        if (request.action == a11y::Focus) { changed(); return TRUE; }
        if (request.action == a11y::Activate) {
            if (group < 0) selectGroup(index);
            else if (rows[index]->kind == Kind::Choice || rows[index]->kind == Kind::Preset) {
                RECT client{}; GetClientRect(window, &client); choose(*rows[index], client);
            } else adjust(1, true);
            return TRUE;
        }
        if (request.action != a11y::SetValue || group < 0 || request.length > 4095) return FALSE;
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
    std::wstring readable(std::wstring text) const {
        auto modifier = read(L"keys", L"modifier", host.shell ? L"win" : L"ctrlalt") == L"win" ? std::wstring(L"Win") : std::wstring(L"Ctrl+Alt");
        for (size_t at = text.find(L"Mod"); at != std::wstring::npos; at = text.find(L"Mod", at + modifier.size())) text.replace(at, 3, modifier);
        std::wstring spaced;
        for (wchar_t letter : text) { if (letter == L'+') spaced += L" + "; else spaced += letter; }
        return spaced;
    }
    // Current value of the most important setting of each section, shown on the root list.
    std::wstring summaryFor(int index) const {
        static const wchar_t* keys[GroupCount][2] = {{L"appearance", L"palette"}, {L"windows", L"layout"}, {L"keys", L"modifier"},
                                                     {L"appearance", L"panelPosition"}, {nullptr, nullptr}, {nullptr, nullptr}};
        if (index < 0 || index >= GroupCount || !keys[index][0]) return L"";
        for (const auto& field : fields())
            if (field.section == keys[index][0] && field.key == keys[index][1]) {
                auto current = value(field);
                return index == 2 ? std::wstring(current == L"win" ? L"Win" : L"Ctrl+Alt") : choiceLabel(field, current);
            }
        return L"";
    }
    void draw(ID2D1RenderTarget* rt, const RECT& client) {
        ui::Canvas canvas{rt, device->write, style};
        rt->Clear(render::color(style.bg));
        float shown = ui::ease(transition);
        rt->SetTransform(D2D1::Matrix3x2F::Translation((1 - shown) * style.px(ui::space::Large), 0));
        rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                           D2D1::IdentityMatrix(), shown, nullptr, D2D1_LAYER_OPTIONS_INITIALIZE_FOR_CLEARTYPE), nullptr);
        RECT back{(LONG)style.px(ui::space::Small), 0, (LONG)style.px(52), (LONG)style.px(64)};
        canvas.text(L"‹", back, ui::font::Title, DWRITE_FONT_WEIGHT_SEMI_BOLD, canvas.accent(), DWRITE_TEXT_ALIGNMENT_CENTER);
        RECT heading{back.right, 0, client.right - (LONG)style.px(group >= 0 ? 136 : ui::space::Large), back.bottom};
        canvas.text(tr::get(groupLabel(group)), heading, ui::font::Title, DWRITE_FONT_WEIGHT_SEMI_BOLD, canvas.fg());
        if (group >= 0) {
            auto reset = D2D1::RectF(client.right - style.px(128), style.px(16), client.right - style.px(12), style.px(48));
            ui::State resetState;
            resetState.hot = resetHot;
            ui::button(canvas, reset, tr::get(tr::SmartReset), ui::Kind::Normal, resetState);
        }
        ui::divider(canvas, 0, (float)client.right, top - style.px(6));
        auto rows = entries();
        rt->PushAxisAlignedClip(D2D1::RectF(0, top - style.px(5), (float)client.right,
                                          client.bottom - style.px(FooterDp)), D2D1_ANTIALIAS_MODE_ALIASED);
        auto highlight = rowBox(0, client);
        float highlightTop = top + (selection - scrollShown) * rowHeight;
        canvas.fill(D2D1::RectF((float)highlight.left, highlightTop + style.px(2), (float)highlight.right, highlightTop + rowHeight - style.px(2)),
                    ui::radius::Row, canvas.accent(ui::alpha::Selection));
        for (int index = 0; index < count(); ++index) {
            auto box = rowBox(index, client);
            if (box.bottom <= top || box.top >= client.bottom - style.px(FooterDp)) continue;
            ui::State state;
            state.hot = index < (int)hovered.size() ? hovered[index] : 0;
            if (group < 0) {
                ui::row(canvas, render::rect(box), tr::get(groupLabel(index)), L"", nullptr, false, ui::State{});
                auto summary = summaryFor(index);
                if (!summary.empty()) {
                    RECT label{box.left, box.top, box.right - (LONG)style.px(44), box.bottom};
                    canvas.text(summary, label, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, canvas.fg(ui::alpha::TextDim), DWRITE_TEXT_ALIGNMENT_TRAILING);
                }
                ui::chevron(canvas, box.right - style.px(ui::space::Large), (box.top + box.bottom) / 2.f, true, canvas.fg());
                continue;
            }
            const auto& field = *rows[index];
            auto text = value(field);
            auto name = path(field.section, field.key);
            bool error = invalid.count(name) != 0;
            ui::row(canvas, render::rect(box), L"", L"", nullptr, false, ui::State{}, error);
            if (error) canvas.stroke(render::rect(box), ui::radius::Row, render::color(style.danger));
            bool quiet = false; // toggles and sliders show their state in the control, no second line of text
            bool plainRow = field.kind == Kind::Toggle || field.kind == Kind::Indicator;
            RECT label{box.left + (LONG)style.px(ui::space::Medium), box.top,
                       box.right - (LONG)style.px(field.kind == Kind::Indicator ? 144 : 64),
                       plainRow ? box.bottom : box.top + rowHeight / 2};
            canvas.text(tr::get(fieldLabel(field)), label, ui::font::Text, DWRITE_FONT_WEIGHT_MEDIUM, canvas.fg());
            RECT detail{label.left, label.bottom, box.right - (LONG)style.px(ui::space::Large), box.bottom};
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
                ui::toggle(canvas, render::rect(toggle), text == L"1", state);
                quiet = true;
                if (field.kind == Kind::Indicator) {
                    RECT up{box.right - (LONG)style.px(88), box.top, box.right - (LONG)style.px(48), box.bottom};
                    RECT down{up.right, box.top, box.right - (LONG)style.px(8), box.bottom};
                    canvas.text(L"↑", up, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, canvas.accent(), DWRITE_TEXT_ALIGNMENT_CENTER);
                    canvas.text(L"↓", down, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, canvas.accent(), DWRITE_TEXT_ALIGNMENT_CENTER);
                }
            } else if (field.kind == Kind::Choice || field.kind == Kind::Preset) text = choiceLabel(field, text);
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
        }
        rt->PopAxisAlignedClip();
        if (count() > visibleRows) { // thin scroll thumb, only when the page is longer than the window
            float track = client.bottom - style.px(FooterDp) - top, size = std::max(style.px(24), track * visibleRows / count());
            float offset = (track - size) * std::clamp(scrollShown / std::max(1, count() - visibleRows), 0.f, 1.f);
            float x = client.right - style.px(5);
            canvas.fill(D2D1::RectF(x, top + offset + style.px(4), x + style.px(2), top + offset + size - style.px(4)),
                        1, canvas.fg(.28f));
        }
        const wchar_t* message = failed ? tr::get(tr::PrefSaveFailed) : (invalid.count(L"modules/launcher") || invalid.count(L"modules/panel")) ? tr::get(tr::PrefLauncherRequired)
                       : !invalid.empty() ? tr::get(tr::PrefInvalid)
                       : capturing ? tr::get(entries()[selected]->fallback.empty() ? tr::SmartOptionalCapture : tr::PrefCapture)
                       : nullptr;
        if (message) { // status floats above the list: no permanent footer strip
            bool bad = failed || !invalid.empty();
            float width = std::min<float>(client.right - style.px(32),
                                          ui::measure(canvas.write, message, style.face, style.px(ui::font::Small)) + style.px(28));
            float height = style.px(30), cx = client.right / 2.f, y = client.bottom - style.px(FooterDp) - height - style.px(6);
            auto pill = D2D1::RectF(cx - width / 2, y, cx + width / 2, y + height);
            canvas.fill(pill, 15, render::color(style.field));
            canvas.stroke(pill, 15, bad ? render::color(style.danger) : canvas.fg(ui::alpha::FieldBorder));
            canvas.text(message, RECT{(LONG)pill.left, (LONG)pill.top, (LONG)pill.right, (LONG)pill.bottom}, ui::font::Small,
                        DWRITE_FONT_WEIGHT_NORMAL, bad ? render::color(style.danger) : canvas.fg(), DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        rt->PopLayer();
        rt->SetTransform(D2D1::Matrix3x2F::Identity());
    }
};
}
