#pragma once
#include <filesystem>
#include <fstream>

static VARIANT accessibleChild(LONG id) { VARIANT child{}; child.vt = VT_I4; child.lVal = id; return child; }
static std::wstring accessibleText(IAccessible* object, LONG id, bool value = false) {
    BSTR text = nullptr;
    auto status = value ? object->get_accValue(accessibleChild(id), &text) : object->get_accName(accessibleChild(id), &text);
    std::wstring result = SUCCEEDED(status) && text ? std::wstring(text, SysStringLen(text)) : L"";
    SysFreeString(text); return result;
}
static HRESULT accessibleSet(IAccessible* object, LONG id, const std::wstring& value) {
    auto text = SysAllocStringLen(value.data(), (UINT)value.size());
    auto status = object->put_accValue(accessibleChild(id), text);
    SysFreeString(text); return status;
}
static void settingsAccessibilityChecks(const Host& host, HWND window, render::Device& device) {
    preferences::Page page;
    accessibilityPage = &page;
    page.init(host, window, device, nullptr);
    page.top = 80; page.rowHeight = 40;
    RECT client{}; GetClientRect(window, &client);
    page.visibleRows = std::max(1, (int)(client.bottom - page.top - page.style.px(40)) / page.rowHeight);
    page.enter();
    IAccessible* root = nullptr;
    check(SUCCEEDED(AccessibleObjectFromWindow(window, OBJID_CLIENT, IID_IAccessible, (void**)&root)) && root,
          "real WM_GETOBJECT exposes settings through MSAA");
    LONG count = 0;
    check(root->get_accChildCount(&count) == S_OK && count == preferences::RootCount + 2, "root exposes every section, back and status");
    std::vector<VARIANT> children(count);
    LONG received = 0;
    check(AccessibleChildren(root, 0, count, children.data(), &received) == S_OK && received == count &&
              children[1].vt == VT_I4 && children[1].lVal == 1000, "enumeration preserves stable non-positional section ids");
    for (auto& child : children) VariantClear(&child);
    auto originalLanguage = tr::forced();
    for (int language : {1, 2}) {
        tr::forced() = language; page.refresh();
        for (int group = 0; group <= preferences::MoreGroup; ++group) {
            if (group == preferences::ThemesGroup || group == preferences::FilesGroup || group == 12 || group == 14) continue; // 12 is a free id since the screenshots were removed (8.12.2026), 14 is a free id since the own wallpapers were removed (20.11.2026) // no root rows: Files moved to the Laboratory // the gallery is the top of Appearance, not a root row any more
            // ids follow the root order; the pages behind "More" are reached through its rows
            check(root->accDoDefaultAction(accessibleChild(1000 + preferences::rootRow(group))) == S_OK, "a root row opens its page");
            if (preferences::underMore(group))
                check(root->accDoDefaultAction(accessibleChild(6021 + group)) == S_OK, "the More list leads to each of its pages");
            check(page.group == group && accessibleText(root, 0) == preferences::groupName(group), "all section names follow active UI language");
            for (auto entry : page.entries())
                check(accessibleText(root, page.fieldIdentity(*entry)) == preferences::fieldName(*entry),
                      "every preference exposes its localized visible label");
            for (int up = 0; up < 2 && page.group != -1; ++up) root->accDoDefaultAction(accessibleChild(1));
            check(page.group == -1, "accessible section navigation returns to root");
        }
    }
    tr::forced() = originalLanguage; page.refresh();
    UINT information = 0;
    check(root->GetTypeInfoCount(&information) == S_OK && information == 1, "standard accessibility automation type information is available");
    LPOLESTR property = const_cast<LPOLESTR>(L"accName"); DISPID propertyId = 0;
    check(root->GetIDsOfNames(IID_NULL, &property, 1, 0, &propertyId) == S_OK && propertyId == DISPID_ACC_NAME,
          "IDispatch exposes standard MSAA property names");
    auto self = accessibleChild(0); DISPPARAMS parameters{&self, nullptr, 1, 0}; VARIANT dispatched{};
    check(root->Invoke(DISPID_ACC_NAME, IID_NULL, 0, DISPATCH_PROPERTYGET, &parameters, &dispatched, nullptr, nullptr) == S_OK &&
              dispatched.vt == VT_BSTR && std::wstring(dispatched.bstrVal) == tr::get(tr::ActSettings),
          "automation dispatch returns actual settings name");
    VariantClear(&dispatched);
    check(root->accDoDefaultAction(accessibleChild(1000 + preferences::rootRow(1))) == S_OK && page.group == 1,
          "accessible section action enters Windows settings");
    auto field = [&](const wchar_t* section, const wchar_t* key) {
        for (const auto& entry : preferences::fields()) if (entry.section == section && entry.key == key) return page.fieldIdentity(entry);
        check(false, "accessible test field exists"); return (LONG)0;
    };
    auto gap = field(L"windows", L"gap"), layout = field(L"windows", L"layout");
    VARIANT role{}, state{}, focus{};
    check(root->get_accRole(accessibleChild(gap), &role) == S_OK && role.lVal == ROLE_SYSTEM_SLIDER,
          "numeric preference exposes slider role");
    check(root->accSelect(SELFLAG_TAKEFOCUS, accessibleChild(gap)) == S_OK &&
              root->get_accFocus(&focus) == S_OK && focus.lVal == gap, "accessible focus selects and reveals actual row");
    LONG left = 0, top = 0, width = 0, height = 0;
    check(root->accLocation(&left, &top, &width, &height, accessibleChild(gap)) == S_OK && width > 0 && height == page.rowHeight,
          "accessible row geometry uses actual screen coordinates");
    VARIANT hit{};
    check(root->accHitTest(left + width / 2, top + height / 2, &hit) == S_OK && hit.lVal == gap,
          "MSAA hit test resolves visible preference");
    auto originalDpiContext = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_UNAWARE);
    LONG unawareLeft = 0, unawareTop = 0, unawareWidth = 0, unawareHeight = 0;
    auto unawareLocation = root->accLocation(&unawareLeft, &unawareTop, &unawareWidth, &unawareHeight, accessibleChild(gap));
    VARIANT unawareHit{};
    auto unawareHitStatus = root->accHitTest(left + width / 2, top + height / 2, &unawareHit);
    bool callerDpiRestored = AreDpiAwarenessContextsEqual(GetThreadDpiAwarenessContext(), DPI_AWARENESS_CONTEXT_UNAWARE);
    SetThreadDpiAwarenessContext(originalDpiContext);
    check(unawareLocation == S_OK && unawareLeft == left && unawareTop == top && unawareWidth == width && unawareHeight == height &&
              unawareHitStatus == S_OK && unawareHit.lVal == gap, "accessibility geometry stays physical under DPI-unaware COM caller context");
    check(callerDpiRestored, "accessibility geometry restores caller DPI context after physical query");
    check(accessibleSet(root, gap, L"12") == S_OK && page.flush() && ini(host.config, L"windows", L"gap") == L"12",
          "accessible value edit follows validated INI transaction");
    check(accessibleSet(root, gap, L"bad") == E_INVALIDARG && page.flush() && ini(host.config, L"windows", L"gap") == L"12",
          "invalid accessible input never reaches live INI");
    BSTR description = nullptr;
    check(root->get_accState(accessibleChild(gap), &state) == S_OK && (state.lVal & STATE_SYSTEM_ALERT_HIGH) &&
              root->get_accDescription(accessibleChild(gap), &description) == S_OK &&
              std::wstring(description) == tr::get(tr::PrefInvalid), "validation failure is exposed by state and description, not color alone");
    SysFreeString(description);
    check(accessibleSet(root, gap, L"9999") == E_INVALIDARG, "accessible numeric editing enforces field range");
    check(accessibleSet(root, gap, std::wstring(4096, L'1')) == E_INVALIDARG, "provider bounds oversized external BSTR before copying it");
    check(accessibleSet(root, gap, std::wstring(L"13\0x", 4)) == E_INVALIDARG, "embedded NUL is rejected rather than silently truncated");
    check(accessibleSet(root, gap, L"13") == S_OK && page.flush(), "accessible edit recovers after invalid draft");
    auto locked = CreateFileW(host.config, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    check(locked != INVALID_HANDLE_VALUE, "accessible rollback fixture locks private INI");
    check(accessibleSet(root, gap, L"14") == S_OK && !page.flush() && ini(host.config, L"windows", L"gap") == L"13",
          "accessible write failure rolls back through production transaction");
    description = nullptr;
    check(root->get_accDescription(accessibleChild(gap), &description) == S_OK && std::wstring(description) == tr::get(tr::PrefSaveFailed),
          "save failure is announced to accessibility clients");
    SysFreeString(description); CloseHandle(locked);
    check(accessibleSet(root, gap, L"15") == S_OK && page.flush(), "accessible settings recover once file lock is released");
    check(accessibleSet(root, layout, preferences::choiceLabel(L"smart")) == S_OK && page.flush() &&
              ini(host.config, L"windows", L"layout") == L"smart", "localized combo value maps to validated INI option");
    auto border = field(L"windows", L"activeBorder");
    check(accessibleSet(root, border, tr::get(tr::PrefDisabled)) == S_OK && page.flush() &&
              root->get_accState(accessibleChild(border), &state) == S_OK && !(state.lVal & STATE_SYSTEM_CHECKED),
          "checkbox exposes checked state and accepts localized setting");
    check(root->accDoDefaultAction(accessibleChild(border)) == S_OK && page.flush() &&
              ini(host.config, L"windows", L"activeBorder") == L"1", "checkbox default action uses actual toggle behavior");
    check(root->accSelect(SELFLAG_TAKEFOCUS, accessibleChild(border)) == S_OK &&
              root->get_accState(accessibleChild(border), &state) == S_OK && !(state.lVal & STATE_SYSTEM_OFFSCREEN),
          "offscreen accessible focus scrolls actual page into view");

    // `hintAt`: the menu row that must carry `hint` (an experimental layout listed because it is the one in force), 0 none;
    // `rows`: when not 0, the number of layouts the list offers (owner, R7: four, plus the one in force if it is not one of them).
    auto chooseMenu = [&](LONG target, bool expectedReset, LONG hintAt = 0, tr::Id hint = tr::RibbonHint, LONG rows = 0) {
        accessibilityMenuCheck = [&, target, expectedReset, hintAt, hint, rows] {
            auto menu = FindWindowW(L"NotNow.Menu", nullptr);
            IAccessible* options = nullptr;
            check(menu && SUCCEEDED(AccessibleObjectFromWindow(menu, OBJID_CLIENT, IID_IAccessible, (void**)&options)) && options,
                  "real kit popup exposes accessible options");
            check(options->get_accRole(accessibleChild(0), &role) == S_OK && role.lVal == ROLE_SYSTEM_MENUPOPUP,
                  "kit popup identifies menu semantics");
            check(!accessibleText(options, target).empty(), "popup action has localized accessible name");
            if (expectedReset) check(accessibleText(options, 1) == tr::get(tr::SmartReset), "reset action is inside actual confirmation menu");
            if (hintAt) {
                BSTR explanation = nullptr;
                check(options->get_accDescription(accessibleChild(hintAt), &explanation) == S_OK && explanation &&
                          std::wstring(explanation) == tr::get(hint), "an experimental layout in force is listed with its explanation");
                SysFreeString(explanation);
            }
            if (rows) check(!accessibleText(options, rows).empty() && accessibleText(options, rows + 1).empty(),
                            "the layout list offers the four simple layouts (and the one in force)");
            check(options->accDoDefaultAction(accessibleChild(target)) == S_OK, "accessible menu action selects actual popup option");
            options->Release();
        };
        PostMessageW(window, WM_APP + 81, 0, 0);
    };
    chooseMenu(1, false, 0, tr::RibbonHint, 5); // smart is in force: four simple layouts and smart
    check(root->accDoDefaultAction(accessibleChild(layout)) == S_OK && page.flush() &&
              ini(host.config, L"windows", L"layout") == L"master", "combo default action and popup selection apply real option");
    chooseMenu(2, false, 0, tr::RibbonHint, 4); // master in force: only the four simple layouts
    check(root->accDoDefaultAction(accessibleChild(layout)) == S_OK && page.flush() &&
              ini(host.config, L"windows", L"layout") == L"grid", "the short layout list applies a simple layout");
    check(accessibleSet(root, layout, preferences::choiceLabel(L"ribbon")) == S_OK && page.flush(), "ribbon can still be set by value");
    chooseMenu(5, false, 5, tr::RibbonHint, 5);
    check(root->accDoDefaultAction(accessibleChild(layout)) == S_OK && page.flush() &&
              ini(host.config,L"windows",L"layout") == L"ribbon", "a ribbon layout in force stays listed, ticked and explained");
    check(accessibleSet(root, layout, preferences::choiceLabel(L"groups")) == S_OK && page.flush(), "groups can still be set by value");
    chooseMenu(5, false, 5, tr::GroupsHint, 5);
    check(root->accDoDefaultAction(accessibleChild(layout)) == S_OK && page.flush() &&
              ini(host.config,L"windows",L"layout") == L"groups", "a groups layout in force stays listed, ticked and explained");
    chooseMenu(2, true);
    check(root->accDoDefaultAction(accessibleChild(2)) == S_OK && page.flush() && ini(host.config, L"windows", L"gap") == L"15",
          "accessible reset cancellation preserves section values");
    chooseMenu(1, true);
    check(root->accDoDefaultAction(accessibleChild(2)) == S_OK && page.flush() && ini(host.config, L"windows", L"gap") == L"10",
          "accessible reset requires confirmation before applying defaults");
    accessibilityMenuCheck = {};

    check(root->accDoDefaultAction(accessibleChild(1)) == S_OK && page.group == -1, "accessible back returns to section list");
    check(root->accDoDefaultAction(accessibleChild(1000 + preferences::rootRow(preferences::AdvancedGroup))) == S_OK &&
              root->accDoDefaultAction(accessibleChild(6021 + preferences::AdvancedGroup)) == S_OK && page.group == preferences::AdvancedGroup,
          "accessible Advanced section (focus keys) is reachable through More");
    check(root->accDoDefaultAction(accessibleChild(6007)) == S_OK && page.entries().size() > preferences::TopRows + 1,
          "the folded \"More settings\" row opens through accessibility");
    auto shortcut = field(L"keys", L"focusLeft");
    check(accessibleSet(root, shortcut, L"Ctrl+Alt+Left") == S_OK && page.flush(), "accessible hotkey edit uses safe binding validation");
    check(accessibleSet(root, shortcut, L"A") == E_INVALIDARG && page.flush() &&
              ini(host.config, L"keys", L"focusLeft") == L"Ctrl+Alt+Left", "accessible shortcut cannot steal normal typing key");
    check(accessibleSet(root, shortcut, L"") == S_OK && page.flush(), "accessible optional shortcut can be disabled");
    {   // window rules page: add, validate, save, reorder and delete through the accessibility interface and the keyboard
        for (int up = 0; up < 2 && page.group != -1; ++up) root->accDoDefaultAction(accessibleChild(1));
        check(root->accDoDefaultAction(accessibleChild(1000 + preferences::rootRow(preferences::RulesGroup))) == S_OK &&
                  root->accDoDefaultAction(accessibleChild(6021 + preferences::RulesGroup)) == S_OK &&
                  page.group == preferences::RulesGroup, "the window rules page is reachable through More");
        auto rows = page.entries();
        check(rows.size() == 2 && rows[0]->key == L"add" && rows[1]->key == L"test", "an empty rule list offers adding and checking");
        check(root->accDoDefaultAction(accessibleChild(page.fieldIdentity(*rows[0]))) == S_OK && page.entries().size() > 10,
              "adding a rule opens the editor");
        auto editorField = [&](const wchar_t* key) {
            for (auto entry : page.entries()) if (entry->key == key) return page.fieldIdentity(*entry);
            check(false, "rule editor field exists");
            return (LONG)0;
        };
        auto saved = [&](size_t count) { return rules::load(host.config, 5).size() == count; };
        check(root->accDoDefaultAction(accessibleChild(editorField(L"save"))) == S_OK && page.entries().size() > 10 && saved(0),
              "a rule that names nothing is refused and nothing is written");
        check(accessibleSet(root, editorField(L"process"), L"notepad.exe") == S_OK &&
                  accessibleSet(root, editorField(L"workspace"), L"99") == E_INVALIDARG, "a workspace beyond the range is not accepted");
        check(accessibleSet(root, editorField(L"workspace"), L"2") == S_OK &&
                  accessibleSet(root, editorField(L"floating"), preferences::choiceLabel(L"float")) == S_OK &&
                  accessibleSet(root, editorField(L"title"), L"*todo*") == S_OK, "rule fields take validated values");
        check(root->accDoDefaultAction(accessibleChild(editorField(L"save"))) == S_OK && saved(1) && page.entries().size() == 3,
              "saving writes the rule and returns to the list");
        auto stored = rules::load(host.config, 5);
        check(stored[0].name == L"notepad" && stored[0].process == L"notepad.exe" && stored[0].workspace == 2 && stored[0].floating == 1 &&
                  stored[0].title == L"*todo*", "the saved rule is named after its program and keeps every field");
        check(root->accDoDefaultAction(accessibleChild(page.fieldIdentity(*page.entries()[1]))) == S_OK && page.entries().size() > 10,
              "adding a second rule opens the editor again");
        check(accessibleSet(root, editorField(L"name"), L"notepad") == S_OK && accessibleSet(root, editorField(L"class"), L"Notepad*") == S_OK &&
                  root->accDoDefaultAction(accessibleChild(editorField(L"save"))) == S_OK && saved(1),
              "a duplicate rule name is refused");
        check(accessibleSet(root, editorField(L"name"), L"[x]") == E_INVALIDARG, "brackets are not accepted in a rule name");
        check(accessibleSet(root, editorField(L"name"), L"second") == S_OK &&
                  root->accDoDefaultAction(accessibleChild(editorField(L"save"))) == S_OK && saved(2),
              "a second rule is saved after the name is fixed");
        stored = rules::load(host.config, 5);
        check(stored[0].name == L"notepad" && stored[1].name == L"second" && stored[1].cls == L"Notepad*", "new rules go to the end of the list");
        auto confirmDelete = [&] {
            accessibilityMenuCheck = [&] {
                auto menu = FindWindowW(L"NotNow.Menu", nullptr);
                IAccessible* options = nullptr;
                check(menu && SUCCEEDED(AccessibleObjectFromWindow(menu, OBJID_CLIENT, IID_IAccessible, (void**)&options)) && options,
                      "the delete confirmation is a real popup");
                check(options->accDoDefaultAction(accessibleChild(1)) == S_OK, "the confirmation can be accepted");
                options->Release();
            };
            PostMessageW(window, WM_APP + 81, 0, 0);
        };
        page.selected = 0;
        confirmDelete();
        check(page.key(VK_DELETE, 0) && saved(1) && rules::load(host.config, 5)[0].name == L"second", "Delete removes the selected rule after confirmation");
        accessibilityMenuCheck = {};
        check(root->accDoDefaultAction(accessibleChild(1)) == S_OK && page.group == preferences::MoreGroup &&
                  root->accDoDefaultAction(accessibleChild(1)) == S_OK && page.group == -1, "back leaves the rules page through More");
    }
    {   // About page: version, language (moved here from Appearance, block K), settings file, the guide and two buttons; no Reset
        check(root->accDoDefaultAction(accessibleChild(1000 + preferences::rootRow(preferences::AboutGroup))) == S_OK &&
                  root->accDoDefaultAction(accessibleChild(6021 + preferences::AboutGroup)) == S_OK && page.group == preferences::AboutGroup,
              "the About page is reachable through More");
        auto rows = page.entries();
        check(rows.size() == 13 && rows[0]->key == L"version" && rows[1]->key == L"licence" && rows[2]->key == L"buy" && rows[3]->key == L"language" && rows[4]->key == L"config" &&
                  rows[5]->key == L"h-help" && rows[6]->section == L"@learning" && rows[7]->key == L"privacy" && rows[8]->key == L"licenses" &&
                  rows[9]->key == L"h-mine" && rows[10]->key == L"data" && rows[11]->key == L"save" && rows[12]->key == L"load",
              "About lists version, licence, support link, language, settings file, then two groups of buttons: Help (guide, privacy policy, licenses) and Your settings (data folder, save, load)");
        rows.erase(rows.begin() + 1, rows.begin() + 4); // the checks below read the version and the path
        check(accessibleText(root, page.fieldIdentity(*rows[0]), true) == std::wstring(product::Version) + L" · " + product::Copyright,
              "About shows the product version and the copyright");
        check(accessibleText(root, page.fieldIdentity(*rows[1]), true) == host.config, "About shows the settings file path");
        check(FAILED(accessibleSet(root, page.fieldIdentity(*rows[0]), L"9.9")) && FAILED(accessibleSet(root, page.fieldIdentity(*rows[1]), L"x")) && ini(host.config, L"ui", L"language") != L"9.9",
              "the version and path lines cannot be edited");
        check(!page.resettable(), "the About page has no Reset button");
        check(root->accDoDefaultAction(accessibleChild(1)) == S_OK && page.group == preferences::MoreGroup &&
                  root->accDoDefaultAction(accessibleChild(1)) == S_OK && page.group == -1, "back leaves the About page through More");
    }
    {   // Themes page: packs from the folder next to the INI, applied through the normal write path, undone, a broken one refused
        namespace fs = std::filesystem;
        auto themes = fs::path(host.config).parent_path() / L"themes";
        auto parked = fs::path(host.config).parent_path() / L"themes.parked-by-test";
        std::error_code ignored;
        fs::remove_all(parked, ignored);
        if (fs::exists(themes, ignored)) fs::rename(themes, parked, ignored); // the real packs of the build folder come back after the test
        fs::remove_all(themes, ignored);
        auto put = [&](const wchar_t* folder, const char* text) {
            fs::create_directories(themes / folder);
            std::ofstream out(themes / folder / L"theme.ini", std::ios::binary);
            out << text;
        };
        put(L"testpack", "[theme]\nname=Test pack\nauthor=tests\n[appearance]\nbackground=102030\nforeground=EEEEEE\naccent=33AAFF\nmuted=8899AA\npanelRadius=3\n");
        put(L"broken", "[appearance]\naccent=zzzzzz\n");
        put(L"lightpack", "[theme]\nname=Light pack\n[appearance]\npalette=light\n");
        put(L"panelonly", "[theme]\nname=Panel only\n[appearance]\npanelRadius=5\n");
        check(root->accDoDefaultAction(accessibleChild(1000 + preferences::rootRow(0))) == S_OK && page.group == 0, "the theme gallery is the top of the Appearance page");
        auto find = [&](const wchar_t* key) -> LONG {
            for (auto entry : page.entries()) if (entry->key == key) return page.fieldIdentity(*entry);
            return 0;
        };
        check(find(L"testpack") && find(L"broken") && find(L"default") && find(L"folder") && !find(L"undo"), "packs of the user folder and the buttons are listed, undo only after a theme");
        check(accessibleText(root, find(L"testpack")) == L"Test pack", "a pack is named after its theme.ini");
        auto before = ini(host.config, L"appearance", L"panelRadius"), beforeBackground = ini(host.config, L"appearance", L"background");
        check(root->accDoDefaultAction(accessibleChild(find(L"testpack"))) == S_OK && page.flush() && ini(host.config, L"appearance", L"background") == L"102030" &&
                  ini(host.config, L"appearance", L"panelRadius") == L"3" && ini(host.config, L"appearance", L"palette") == L"custom", "applying a pack writes its keys and palette=custom");
        check(find(L"undo") != 0, "undo appears after the first theme");
        check(root->accDoDefaultAction(accessibleChild(find(L"broken"))) == S_OK && page.flush() && ini(host.config, L"appearance", L"accent") == L"33AAFF", "a broken pack changes nothing");
        check(root->accDoDefaultAction(accessibleChild(find(L"undo"))) == S_OK && page.flush() && ini(host.config, L"appearance", L"background") == (beforeBackground.empty() ? L"181B24" : beforeBackground) &&
                  ini(host.config, L"appearance", L"panelRadius") == (before.empty() ? L"8" : before), "undo writes back the values from before the first theme");
        {   // the editor: name, a colour change, Save writes a pack with theme.ini and preview.png; an empty name writes nothing
            auto entry = [&](LONG id) { return root->accDoDefaultAction(accessibleChild(id)) == S_OK; };
            check(find(L"new") == 6193 && entry(6193) && page.entries().size() > 8 && page.entries()[0]->key == L"name" && page.entries()[3]->key == L"save",
                  "the Create row opens the theme editor with name, author, description and Save first");
            auto folders = [&] { size_t n = 0; for (auto& e : fs::directory_iterator(themes, ignored)) n += e.is_directory(); return n; };
            size_t before = folders();
            check(entry(6304) && folders() == before && page.entries()[0]->key == L"name", "Save with an empty name writes nothing and stays in the editor");
            check(accessibleSet(root, 6300, L"My editor theme") == S_OK && accessibleSet(root, 6301, L"tester") == S_OK && accessibleSet(root, 6302, L"made in the editor") == S_OK,
                  "name, author and description take text");
            check(accessibleSet(root, field(L"appearance", L"background"), L"102030") == S_OK && accessibleSet(root, field(L"appearance", L"accent"), L"FF8800") == S_OK && page.flush(),
                  "the colours of the editor are the Appearance fields");
            check(entry(6304), "Save runs");
            auto saved = themes / L"My editor theme";
            check(fs::exists(saved / L"theme.ini", ignored) && fs::exists(saved / L"preview.png", ignored), "the pack folder has theme.ini and preview.png");
            std::ifstream png(saved / L"preview.png", std::ios::binary);
            char head[8]{};
            png.read(head, 8);
            check(png.gcount() == 8 && (unsigned char)head[0] == 0x89 && head[1] == 'P' && head[2] == 'N' && head[3] == 'G', "preview.png is a PNG picture");
            png.close(); // an open file cannot be deleted: "Replace" removes the whole folder
            auto packs = themepack::scan({{themes, true}});
            const themepack::Pack* mine = nullptr;
            for (auto& pack : packs) if (pack.id == L"my editor theme") mine = &pack;
            check(mine && mine->problem.empty() && mine->name == L"My editor theme" && mine->author == L"tester" && mine->description == L"made in the editor" && !mine->preview.empty() &&
                      mine->value(L"appearance", L"background") == L"102030" && mine->value(L"appearance", L"accent") == L"FF8800" && mine->value(L"appearance", L"palette") == L"custom",
                  "the saved pack loads back with its name, colours and preview");
            check(page.entries()[0]->key == L"new", "after Save the editor is closed and the list shows the new pack");
            // The same name again asks; "keep both" numbers the new pack; "replace" overwrites; the order of the panel travels with the pack.
            WritePrivateProfileStringW(L"appearance", L"panelOrder", L"clock,logo,spaces,tasks,mode,tray", host.config);
            auto saveUnder = [&](const wchar_t* name) { return entry(6193) && accessibleSet(root, 6300, name) == S_OK && entry(6304); };
            size_t count = folders();
            check(saveUnder(L"My editor theme") && folders() == count && page.entries().size() > 6 && page.entries()[4]->key == L"replace" && page.entries()[5]->key == L"keep",
                  "Save under a name that is taken asks: nothing is written, Replace and Keep both appear");
            check(entry(6307) && folders() == count + 1 && fs::exists(themes / L"My editor theme-2" / L"theme.ini", ignored) && page.entries()[0]->key == L"new",
                  "Keep both saves the new pack under a numbered name");
            check(saveUnder(L"My editor theme") && entry(6306) && folders() == count + 1 && page.entries()[0]->key == L"new", "Replace overwrites the old pack without a new folder");
            auto again = themepack::scan({{themes, true}});
            const themepack::Pack* replaced = nullptr;
            for (auto& pack : again) if (pack.id == L"my editor theme") replaced = &pack;
            check(replaced && replaced->problem.empty() && replaced->value(L"appearance", L"panelOrder") == L"clock,logo,spaces,tasks,mode,tray",
                  "the saved pack carries the order of the panel parts");
            put(L"badorder", "[appearance]\npanelOrder=logo,logo\n");
            put(L"unknownpart", "[appearance]\npanelOrder=logo,widget\n");
            put(L"goodorder", "[appearance]\npanelOrder=tray,clock\n");
            bool refused = false, taken = false;
            for (auto& pack : themepack::scan({{themes, true}})) {
                if (pack.id == L"badorder" || pack.id == L"unknownpart") refused |= !pack.problem.empty();
                if (pack.id == L"goodorder") taken = pack.problem.empty() && pack.value(L"appearance", L"panelOrder") == L"tray,clock";
            }
            check(refused && taken, "a pack with a repeated or unknown panel part is refused, a short list is taken");
            WritePrivateProfileStringW(L"appearance", L"panelOrder", nullptr, host.config);
        }
        {   // Windows dark/light follows the theme only while the user's own switch is on; a test branch of the registry stands in
            const std::wstring branch = L"Software\\NotNowTest\\PersonalizeUi" + std::to_wstring(GetCurrentProcessId());
            SetEnvironmentVariableW(L"NOTNOW_FAKE_PERSONALIZE", branch.c_str());
            winmode::write(HKEY_CURRENT_USER, branch.c_str(), {0, 0}); // Windows is dark
            auto now = [&] { return winmode::read(HKEY_CURRENT_USER, branch.c_str()); };
            auto settles = [&](winmode::Snapshot want) {
                for (int wait = 0; wait < 300; ++wait) { if (now() == want) return true; Sleep(10); }
                return false;
            };
            // rows are pressed the way the keyboard does it (select, activate): the page group is switched under the accessibility tree below
            auto act = [&](const wchar_t* key) {
                auto rows = page.entries();
                bool found = false;
                for (size_t at = 0; at < rows.size(); ++at) if (rows[at]->key == key) { page.selected = (int)at; found = true; }
                if (found) page.adjust(1, true);
                return found && page.flush();
            };
            check(find(L"themeWindowsMode") != 0 && ini(host.config, L"appearance", L"themeWindowsMode", L"0") == L"0", "the Windows mode switch is on the Appearance page and starts off");
            check(act(L"lightpack") && now() == winmode::Snapshot{0, 0} && ini(host.config, L"appearance", L"palette") == L"light", "with the switch off a light theme leaves Windows alone");
            check(act(L"themeWindowsMode") && ini(host.config, L"appearance", L"themeWindowsMode") == L"1" &&
                      ini(host.config, L"appearance", L"windowsModeBefore") == L"0,0", "turning the switch on remembers the mode Windows has");
            check(act(L"lightpack") && settles({1, 1}), "with the switch on a light theme makes Windows light (apps and system)");
            check(act(L"testpack") && settles({0, 0}), "a dark theme makes Windows dark again");
            check(act(L"panelonly") && now() == winmode::Snapshot{0, 0}, "a theme with no colours leaves the mode alone");
            check(act(L"lightpack") && settles({1, 1}), "light again");
            check(ini(host.config, L"appearance", L"windowsModeBefore") == L"0,0", "the remembered mode is the first one, not the last");
            page.group = preferences::RestoreGroup;
            check(find(L"winmode") == 6011, "Give Windows back offers the mode while one is remembered");
            check(act(L"winmode") && settles({0, 0}) && ini(host.config, L"appearance", L"windowsModeBefore").empty(), "that row gives the remembered mode back and forgets it");
            check(!find(L"winmode"), "the row is gone once it is given back");
            page.group = 0;
            winmode::write(HKEY_CURRENT_USER, branch.c_str(), {1, -1}); // a light Windows with a missing system value
            check(act(L"themeWindowsMode") && act(L"themeWindowsMode"), "switch off and on");
            check(act(L"testpack") && settles({0, 0}) && ini(host.config, L"appearance", L"windowsModeBefore") == L"1,-1", "dark theme, the old mode (light, system missing) remembered");
            check(act(L"undo") && settles({1, -1}) && ini(host.config, L"appearance", L"windowsModeBefore").empty(), "going back before the themes also gives Windows its mode back, a missing value stays missing");
            check(act(L"themeWindowsMode") && ini(host.config, L"appearance", L"themeWindowsMode") == L"0", "the switch is off again");
            RegDeleteTreeW(HKEY_CURRENT_USER, branch.c_str());
            RegDeleteKeyW(HKEY_CURRENT_USER, L"Software\\NotNowTest"); // only when empty
            SetEnvironmentVariableW(L"NOTNOW_FAKE_PERSONALIZE", nullptr);
        }
        check(page.resettable(), "the Appearance page (with the gallery) has a Reset button");
        check(root->accDoDefaultAction(accessibleChild(1)) == S_OK && page.group == -1, "back leaves the Themes page");
        fs::remove_all(themes, ignored);
        if (fs::exists(parked, ignored)) fs::rename(parked, themes, ignored);
    }
    BSTR staleName = nullptr;
    check(root->get_accName(accessibleChild(gap), &staleName) == E_INVALIDARG, "retained child id cannot accidentally address a different section field");
    check(SendMessageW(window, a11y::ActionMessage, 999999, 0x1234) == FALSE, "forged action token is rejected without dereferencing message payload");
    page.stop();
    check(root->get_accName(accessibleChild(0), &staleName) == CO_E_OBJNOTCONNECTED &&
              root->accDoDefaultAction(accessibleChild(shortcut)) == CO_E_OBJNOTCONNECTED,
          "retained interface disconnects safely when Page stops");
    page.init(host, window, device, nullptr); page.enter();
    check(root->accDoDefaultAction(accessibleChild(1001)) == CO_E_OBJNOTCONNECTED && page.group == -1,
          "old interface cannot act on new Page lifetime reusing same HWND");
    root->Release();
    page.stop(); accessibilityPage = nullptr;
    check(a11y::providers.empty() && a11y::actions.empty(), "accessibility providers and action records are released after page lifecycle");
    check(DeleteFileW((std::wstring(host.config) + L".before-settings.bak").c_str()) != 0, "accessible private backup removed");
    pump();
}
