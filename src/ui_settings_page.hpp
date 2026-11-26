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
#include "panel_wallpaper.hpp"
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
        if (section == L"@edit") return key == L"name" ? editName : key == L"author" ? editAuthor : key == L"description" ? editDescription : std::wstring();
        if (section == L"@rules") return ruleSummary(key);
        if (section == L"@rule") return ruleValue(key);
        return ini(host.config, section.c_str(), key.c_str(), fallback.c_str());
    }
#include "ui_settings_page_pages.hpp"
#include "ui_settings_page_logic.hpp"
#include "ui_settings_page_input.hpp"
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
        if (!wide) rt->Clear(render::color(style.bg));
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
            canvas.text(fieldName(field), label, ui::font::Text, DWRITE_FONT_WEIGHT_MEDIUM, labelInk);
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
                ui::toggle(canvas, render::rect(toggle), text == L"1", state);
                quiet = true;
                if (field.kind == Kind::Indicator) {
                    RECT up{box.right - (LONG)style.px(88), box.top, box.right - (LONG)style.px(48), box.bottom};
                    RECT down{up.right, box.top, box.right - (LONG)style.px(8), box.bottom};
                    ui::icons::draw(canvas, ui::icons::Up, render::rect(up), canvas.accent(), L"↑", 14.f);
                    ui::icons::draw(canvas, ui::icons::Down, render::rect(down), canvas.accent(), L"↓", 14.f);
                }
            } else if (field.kind == Kind::Font) text = fontLabel(field, text);
            else if (field.kind == Kind::Choice || field.kind == Kind::Preset) text = choiceLabel(field, text);
            else if (wallpaperField(field)) text = wallpaperLabel(text);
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
            if (listed(field.kind) || wallpaperField(field)) // a choice opens a list: the chevron says the row can be pressed (R48)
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
