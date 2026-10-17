#pragma once
#include "ui_settings_model.hpp"
#include "ui_slider.hpp"
#include "ui_menu.hpp"
#include "config_transaction.hpp"
#include "strings.hpp"
#include "ui_settings_capture.hpp"
#include <cmath>
#include <map>

namespace preferences {
inline tr::Id groupLabel(int group) {
    const tr::Id labels[] = {tr::SettingsAppearance, tr::PrefWindows, tr::PrefKeys, tr::PrefPanelModules,
                            tr::PrefTray, tr::PrefLauncher, tr::PrefLanguage};
    return group >= 0 && group < 7 ? labels[group] : tr::ActSettings;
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
        {L"keys/launcher", tr::SettingsOpenLauncher}, {L"keys/settings", tr::ActSettings},
        {L"keys/tile", tr::SettingsToggleTiling}, {L"keys/float", tr::SettingsFloating},
        {L"keys/layout", tr::SettingsNextLayout}, {L"keys/next", tr::PrefNext},
        {L"keys/previous", tr::PrefPrevious}, {L"keys/growMaster", tr::PrefGrow},
        {L"keys/shrinkMaster", tr::PrefShrink}, {L"keys/emergency", tr::PrefEmergency},
        {L"appearance/panelPosition", tr::SettingsPanelPosition}, {L"appearance/panelHeight", tr::SettingsPanelHeight},
        {L"appearance/panelMargin", tr::PrefMargin}, {L"appearance/panelRadius", tr::PrefRadius},
        {L"modules/windows", tr::SettingsWindowsModule}, {L"modules/panel", tr::SettingsPanelModule},
        {L"modules/launcher", tr::SettingsLauncherModule}, {L"modules/tray", tr::SettingsTrayModule},
        {L"mouse/workspaceWheel", tr::SettingsWheel}, {L"mouse/taskMiddleClose", tr::SettingsMiddle},
        {L"tray/collapse", tr::PrefCollapse}, {L"tray/takeover", tr::PrefTakeover},
        {L"tray/pinned", tr::PrefPinned}, {L"tray/layout", tr::PrefKeyboard},
        {L"tray/network", tr::MenuNetwork}, {L"tray/sound", tr::MenuSound},
        {L"tray/battery", tr::PrefBattery}, {L"tray/files", tr::MenuFiles},
        {L"launcher/ai", tr::PrefAi}, {L"launcher/games", tr::PrefGames},
        {L"launcher/history", tr::SettingsHistory}, {L"launcher/storeApps", tr::PrefStoreApps},
        {L"launcher/width", tr::PrefWidth}, {L"launcher/maxResults", tr::PrefMaxResults},
        {L"launcher/refreshSeconds", tr::PrefRefreshSeconds}, {L"applications/File Manager", tr::SettingsFileManager},
        {L"ui/language", tr::PrefLanguage}
    };
    auto found = labels.find(field.section + L"/" + field.key);
    return found == labels.end() ? tr::ActSettings : found->second;
}
inline std::wstring choiceLabel(const std::wstring& value) {
    static const std::map<std::wstring, tr::Id> labels = {
        {L"custom", tr::SettingsKeepTheme}, {L"master", tr::MenuLayoutMaster}, {L"grid", tr::MenuLayoutGrid},
        {L"columns", tr::MenuLayoutColumns}, {L"monocle", tr::MenuLayoutMonocle}, {L"top", tr::SettingsTop},
        {L"bottom", tr::SettingsBottom}, {L"left", tr::SettingsLeft}, {L"right", tr::SettingsRight},
        {L"auto", tr::PrefAuto}, {L"en", tr::PrefEnglish}, {L"ru", tr::PrefRussian}
    };
    auto found = labels.find(value);
    if (found != labels.end()) return tr::get(found->second);
    if (value == L"aether") return L"AetherUI";
    if (value == L"tokyo") return L"Tokyo Night";
    if (value == L"gruvbox") return L"Gruvbox";
    if (value == L"nord") return L"Nord";
    if (value == L"ctrlalt") return L"Ctrl+Alt";
    if (value == L"win") return L"Win";
    return value;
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
    static constexpr UINT_PTR WriteTimer = 77;
    static std::wstring path(const std::wstring& section, const std::wstring& key) { return section + L"/" + key; }
    void changed() {
        SetPropW(window, L"AetherUI.SettingsMode", (HANDLE)(UINT_PTR)(active ? 1 : 0));
        SetPropW(window, L"AetherUI.SettingsPage", (HANDLE)(UINT_PTR)(group + 2));
        SetPropW(window, L"AetherUI.SettingsSelected", (HANDLE)(UINT_PTR)(selected + 1));
        SetPropW(window, L"AetherUI.SettingsInvalid", (HANDLE)(UINT_PTR)(!invalid.empty() || failed));
        SetPropW(window, L"AetherUI.SettingsPending", (HANDLE)(UINT_PTR)pending.size());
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
        auto reserve = [&](const std::wstring& value) {
            UINT modifiers = 0, key = 0;
            if (!parseHotkey(value, modifiers, key, modifier)) return false;
            auto chord = std::make_pair(modifiers, key);
            if (std::find(used.begin(), used.end(), chord) != used.end()) return false;
            used.push_back(chord);
            return true;
        };
        for (auto& field : fields())
            if (field.kind == Kind::Hotkey && !reserve(read(field.section, field.key, field.fallback))) return false;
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
            if (field.kind == Kind::Preset && value != L"custom") {
                const wchar_t* palettes[][4] = {{L"181B24", L"C6D0F5", L"8CAAEE", L"737994"},
                    {L"1A1B26", L"C0CAF5", L"7AA2F7", L"565F89"}, {L"282828", L"EBDBB2", L"D79921", L"928374"},
                    {L"2E3440", L"D8DEE9", L"88C0D0", L"81A1C1"}};
                auto index = std::find(field.options.begin(), field.options.end(), value) - field.options.begin() - 1;
                const wchar_t* keys[] = {L"background", L"foreground", L"accent", L"muted"};
                for (int color = 0; color < 4; ++color) queue(L"appearance", keys[color], palettes[index][color], name);
            }
            if (field.kind == Kind::Color) queue(L"appearance", L"palette", L"custom", name);
        }
        changed();
    }
    void cancelEdit() { captureHook.stop(); editing = capturing = replace = false; buffer.clear(); }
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
            item.label = choiceLabel(field.options[index]);
            if (field.options[index] == current) item.detail = L"✓";
            items.push_back(item);
        }
        auto row = rowBox(selected, client);
        POINT position{row.right, row.bottom};
        ClientToScreen(window, &position);
        ui::MenuPlacement placement;
        placement.at = position;
        popupOpen = true;
        int result = ui::popup(*device, style, window, items, placement);
        popupOpen = false;
        if (result > 0 && result <= (int)field.options.size()) propose(field, field.options[result - 1]);
        SetForegroundWindow(window);
        SetFocus(window);
        changed();
    }

public:
    bool active = false, returning = false, popupOpen = false, dragging = false;
    int group = -1, selected = 0, visibleRows = 9, top = 108, rowHeight = 56;
    float transition = 1;
    ui::Style style;
    void init(const Host& owner, HWND target, render::Device& renderer, void (*animate)()) {
        host = owner; window = target; device = &renderer; wake = animate;
        refresh();
    }
    void refresh() { style.init(host.config, GetDpiForWindow(window)); changed(); }
    std::vector<const Field*> entries() const {
        std::vector<const Field*> rows;
        for (auto& field : fields()) if (field.group == group) rows.push_back(&field);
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
    int count() const { return group < 0 ? 7 : (int)entries().size(); }
    std::wstring value(const Field& field) const {
        if (field.kind == Kind::Indicator) {
            auto order = indicators(read(L"tray", L"indicators", L"layout,network,sound,battery,files"));
            return std::find(order.begin(), order.end(), field.key) == order.end() ? L"0" : L"1";
        }
        return read(field.section, field.key, field.fallback);
    }
    void enter() { active = true; returning = false; failed = false; selectGroup(-1); }
    void pause() {
        cancelEdit();
        dragging = false;
        if (GetCapture() == window) ReleaseCapture();
    }
    void stop() { flush(); cancelEdit(); KillTimer(window, WriteTimer); }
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
    bool timer(WPARAM id) { if (id != WriteTimer) return false; flush(); return true; }
    bool step(float dt) {
        bool busy = ui::approach(transition, 1.f, dt, ui::time::Open);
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
        bool ctrl = GetKeyState(VK_CONTROL) < 0;
        if (ctrl && key >= '1' && key <= '7' && !capturing) { selectGroup((int)key - '1'); return true; }
        if (capturing) {
            if (key == VK_ESCAPE) { cancelEdit(); changed(); return true; }
            if (key == VK_CONTROL || key == VK_SHIFT || key == VK_MENU || key == VK_LWIN || key == VK_RWIN) return true;
            std::wstring chord;
            if (modifiers == UINT_MAX) modifiers = winkeys::currentMods();
            if (modifiers & MOD_CONTROL) chord += L"Ctrl+";
            if (modifiers & MOD_ALT) chord += L"Alt+";
            if (modifiers & MOD_SHIFT) chord += L"Shift+";
            if (modifiers & MOD_WIN) chord += L"Win+";
            if ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9')) chord += (wchar_t)key;
            else if (key >= VK_F1 && key <= VK_F24) chord += L"F" + std::to_wstring(key - VK_F1 + 1);
            else if (key == VK_SPACE) chord += L"Space";
            else if (key == VK_TAB) chord += L"Tab";
            else if (key == VK_RETURN) chord += L"Enter";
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
            selectGroup(group < 0 ? (direction > 0 ? 0 : 6) : (group + direction + 7) % 7); return true;
        }
        if (key == VK_UP || key == VK_DOWN) {
            selected = (selected + (key == VK_DOWN ? 1 : count() - 1)) % count();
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
    void drag(int x, const RECT& client) {
        auto rows = entries();
        if (group < 0 || selected >= (int)rows.size()) return;
        auto field = rows[selected];
        if (field->kind != Kind::Number) return;
        float left = client.right * .55f, right = client.right - style.px(ui::space::Large * 2);
        float amount = std::clamp((x - left) / (right - left), 0.f, 1.f);
        propose(*field, std::to_wstring(field->low + (int)std::lround(amount * (field->high - field->low))));
    }
    bool beginDrag(int x, int y, const RECT& client) {
        int index = at(y);
        if (group < 0 || index < 0 || y >= client.bottom - style.px(40)) return false;
        auto field = entries()[index];
        auto box = rowBox(index, client);
        if (field->kind != Kind::Number || x < client.right * .55f || y < box.top + rowHeight / 2) return false;
        cancelEdit(); selected = index; dragging = true;
        drag(x, client);
        return true;
    }
    void mouse(int x, int y, const RECT& client, bool click) {
        hover = at(y);
        if (y >= client.bottom - (int)style.px(40)) hover = -1;
        if (!click) { changed(); return; }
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
        cancelEdit();
        selected = std::clamp(selected + direction, 0, count() - 1);
        ensureVisible(); changed();
    }
    void pointerLeave() { hover = -1; changed(); }
    void draw(ID2D1RenderTarget* rt, const RECT& client) {
        ui::Canvas canvas{rt, device->write, style};
        rt->Clear(render::color(style.bg));
        float shown = ui::ease(transition);
        rt->SetTransform(D2D1::Matrix3x2F::Translation((1 - shown) * style.px(ui::space::Large), 0));
        rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                           D2D1::IdentityMatrix(), shown), nullptr);
        RECT back{(LONG)style.px(ui::space::Small), 0, (LONG)style.px(52), (LONG)style.px(64)};
        canvas.text(L"‹", back, ui::font::Title, DWRITE_FONT_WEIGHT_SEMI_BOLD, canvas.accent(), DWRITE_TEXT_ALIGNMENT_CENTER);
        RECT heading{back.right, 0, client.right - (LONG)style.px(ui::space::Large), back.bottom};
        canvas.text(tr::get(groupLabel(group)), heading, ui::font::Title, DWRITE_FONT_WEIGHT_SEMI_BOLD, canvas.fg());
        RECT tip{(LONG)style.px(ui::space::Large), back.bottom, client.right - (LONG)style.px(ui::space::Large), top};
        ui::hint(canvas, tr::get(group == 4 ? tr::PrefOrderHint : tr::PrefRootHint), tip);
        ui::divider(canvas, 0, (float)client.right, (float)top);
        auto rows = entries();
        rt->PushAxisAlignedClip(D2D1::RectF(0, (float)top, (float)client.right,
                                          client.bottom - style.px(40)), D2D1_ANTIALIAS_MODE_ALIASED);
        auto highlight = rowBox(0, client);
        float highlightTop = top + (selection - scrollShown) * rowHeight;
        canvas.fill(D2D1::RectF((float)highlight.left, highlightTop, (float)highlight.right, highlightTop + rowHeight),
                    ui::radius::Row, canvas.accent(ui::alpha::Selection));
        for (int index = 0; index < count(); ++index) {
            auto box = rowBox(index, client);
            if (box.bottom <= top || box.top >= client.bottom - style.px(40)) continue;
            ui::State state;
            state.hot = index < (int)hovered.size() ? hovered[index] : 0;
            if (group < 0) {
                ui::row(canvas, render::rect(box), tr::get(groupLabel(index)), L"", nullptr, false, state);
                ui::chevron(canvas, box.right - style.px(ui::space::Large), (box.top + box.bottom) / 2.f, true, canvas.fg());
                continue;
            }
            const auto& field = *rows[index];
            auto text = value(field);
            auto name = path(field.section, field.key);
            bool error = invalid.count(name) != 0;
            ui::row(canvas, render::rect(box), L"", L"", nullptr, false, state, error);
            if (error) canvas.stroke(render::rect(box), ui::radius::Row, render::color(style.danger));
            RECT label{box.left + (LONG)style.px(ui::space::Medium), box.top,
                       box.right - (LONG)style.px(field.kind == Kind::Indicator ? 144 : 64),
                       box.top + rowHeight / 2};
            canvas.text(tr::get(fieldLabel(field)), label, ui::font::Text, DWRITE_FONT_WEIGHT_MEDIUM, canvas.fg());
            RECT detail{label.left, label.bottom, box.right - (LONG)style.px(ui::space::Large), box.bottom};
            bool input = editing && selected == index;
            if (field.kind == Kind::Toggle || field.kind == Kind::Indicator) {
                int inset = field.kind == Kind::Indicator ? 92 : 14;
                RECT toggle{box.right - (LONG)style.px(inset + 40), box.top + rowHeight / 2 - (LONG)style.px(10),
                            box.right - (LONG)style.px(inset), box.top + rowHeight / 2 + (LONG)style.px(10)};
                ui::toggle(canvas, render::rect(toggle), text == L"1", state);
                text = tr::get(text == L"1" ? tr::PrefEnabled : tr::PrefDisabled);
                if (field.kind == Kind::Indicator) {
                    RECT up{box.right - (LONG)style.px(88), box.top, box.right - (LONG)style.px(48), box.bottom};
                    RECT down{up.right, box.top, box.right - (LONG)style.px(8), box.bottom};
                    canvas.text(L"↑", up, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, canvas.accent(), DWRITE_TEXT_ALIGNMENT_CENTER);
                    canvas.text(L"↓", down, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, canvas.accent(), DWRITE_TEXT_ALIGNMENT_CENTER);
                }
            } else if (field.kind == Kind::Choice || field.kind == Kind::Preset) text = choiceLabel(text);
            else if (field.kind == Kind::Number && !input) {
                float left = client.right * .55f, right = client.right - style.px(ui::space::Large * 2);
                float y = (float)detail.top + (detail.bottom - detail.top) / 2.f;
                ui::SliderState slider = index < (int)sliders.size() ? sliders[index] : ui::SliderState{};
                float value = integer(text, field.low, field.high) ? (float)std::stoi(text) : (float)field.low;
                ui::slider(canvas, D2D1::RectF(left, y, right, y + style.px(ui::space::Tiny)),
                           (value - field.low) / (field.high - field.low), slider);
                detail.right = (LONG)left - (LONG)style.px(ui::space::Medium);
                text += L" · " + std::to_wstring(field.low) + L"…" + std::to_wstring(field.high);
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
            if (text.empty()) text = tr::get(tr::PrefEmpty);
            canvas.text(text, detail, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL,
                        error ? render::color(style.danger) : canvas.fg(ui::alpha::TextDim));
        }
        rt->PopAxisAlignedClip();
        RECT footer{(LONG)style.px(ui::space::Large), client.bottom - (LONG)style.px(40),
                    client.right - (LONG)style.px(ui::space::Large), client.bottom};
        ui::divider(canvas, 0, (float)client.right, (float)footer.top);
        auto message = failed ? tr::PrefSaveFailed : invalid.count(L"modules/launcher") ? tr::PrefLauncherRequired
                       : !invalid.empty() ? tr::PrefInvalid
                       : capturing ? tr::PrefCapture : editing ? tr::PrefEditing
                       : !pending.empty() ? tr::PrefSaving : tr::PrefHints;
        canvas.text(tr::get(message), footer, ui::font::Small, DWRITE_FONT_WEIGHT_NORMAL,
                    failed || !invalid.empty() ? render::color(style.danger) : canvas.fg(ui::alpha::Hint));
        rt->PopLayer();
        rt->SetTransform(D2D1::Matrix3x2F::Identity());
    }
};
}
