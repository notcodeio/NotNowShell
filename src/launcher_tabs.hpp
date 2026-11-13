#pragma once
// Part of launcher.cpp: custom applications, tab management, chip editing and context menus
#include "panel_pins.hpp"
// ---- Own entries: add, pin, hide, remove -------------------------------------------------------------------------------
// What the panel pins for a launcher entry (panel_pins.hpp): a Store app by its id, a program by its executable, a shortcut by
// what it starts. "" for anything the panel cannot pin (links, scripts, files, built-in actions).
static std::wstring panelPinTarget(const App& app) {
    if (app.file || app.special != 0 || app.target.rfind(L"action:", 0) == 0) return L"";
    if (app.target.rfind(L"store:", 0) == 0) return std::wstring(pins::AppsFolder) + app.target.substr(6);
    auto dot = app.target.find_last_of(L'.');
    auto ext = dot == std::wstring::npos ? std::wstring() : pins::lower(app.target.substr(dot));
    if (ext == L".exe") return app.target;
    if (ext == L".lnk") return pins::shell::targetOfLink(app.target); // one small local file, read on a click
    return L"";
}
// Picks a program, shortcut or script and stores it as `[applications] Name=path`.
static void addApplication() {
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return;
    COMDLG_FILTERSPEC filters[] = {{tr::pick(L"Programs and shortcuts", L"Программы и ярлыки"), L"*.exe;*.lnk;*.url;*.bat;*.cmd"},
                                   {tr::pick(L"All files", L"Все файлы"), L"*.*"}};
    dialog->SetFileTypes(2, filters);
    dialog->SetTitle(tr::pick(L"Add application", L"Добавить приложение"));
    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_NODEREFERENCELINKS);
    menuOpen = true; // the dialog takes the focus: the launcher stays open
    HRESULT shown = dialog->Show(window);
    menuOpen = false;
    std::wstring path;
    IShellItem* item = nullptr;
    if (SUCCEEDED(shown) && SUCCEEDED(dialog->GetResult(&item))) {
        PWSTR text = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &text))) {
            path = text;
            CoTaskMemFree(text);
        }
        item->Release();
    }
    dialog->Release();
    SetForegroundWindow(window);
    focusQuery();
    if (path.empty()) return;
    auto name = path.substr(path.find_last_of(L"\\/") + 1);
    auto dot = name.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0) name.resize(dot);
    for (auto& c : name)
        if (c == L'=' || c == L'[' || c == L']') c = L' '; // would break the INI line
    auto unique = name;
    for (int n = 2; !ini(host.config, L"applications", unique.c_str()).empty(); ++n) unique = name + L" (" + std::to_wstring(n) + L")";
    if (!writeConfigValue(host.config, L"applications", unique.c_str(), path.c_str())) return;
    compose();
    setQuery(unique, true); // shows the new entry at once, selected
    filter();
}
// ---- tabs the user shapes: new, rename, move, hide, delete; programs are added from their own menu --------------------
static void storeTabs() {
    std::wstring list;
    for (size_t i = 1; i < tabs.size(); ++i) {
        list += list.empty() ? L"" : L"|";
        list += tabs[i].kind == CatCustom ? tabs[i].label : std::wstring(builtinTabId(tabs[i].kind));
        if (tabs[i].kind == CatCustom) {
            auto members = joinBar(tabs[i].members);
            writeConfigValue(host.config, L"launcherTabs", tabs[i].label.c_str(), members.empty() ? nullptr : members.c_str());
        }
    }
    writeConfigValue(host.config, L"launcher", L"tabs", list.empty() ? L"-" : list.c_str());
}
static std::wstring tabNameFrom(std::wstring text) {
    for (auto& c : text)
        if (c == L'=' || c == L'[' || c == L']' || c == L'|' || c == L';') c = L' ';
    while (!text.empty() && iswspace(text.back())) text.pop_back();
    while (!text.empty() && iswspace(text.front())) text.erase(0, 1);
    if (text.size() > 24) text.resize(24);
    if (text.empty()) text = tr::pick(L"New tab", L"Вкладка");
    auto taken = [&](const std::wstring& name) {
        if (name == L"-" || name == L"all" || name == L"apps" || name == L"games" || name == L"files") return true;
        for (auto& def : tabs)
            if (!_wcsicmp(def.label.c_str(), name.c_str())) return true;
        return false;
    };
    auto unique = text;
    for (int n = 2; taken(unique); ++n) unique = text + L" " + std::to_wstring(n);
    return unique;
}
static std::wstring tabsFullNote() {
    return std::wstring(tr::pick(L" (at most ", L" (помещается не больше ")) + std::to_wstring(tabCapacity()) +
           tr::pick(L" tabs fit)", L" вкладок)");
}
static void beginRename(int index) {
    if (index <= 0 || index >= (int)tabs.size()) return; // "All" keeps its name
    renameTab = index;
    tab = index;
    setQuery(tabs[index].label, true);
    focusQuery();
    filter();
    animKick();
}
static void cancelRename() {
    if (renameTab < 0) return;
    renameTab = -1;
    setQuery(L"");
    filter();
    animKick();
}
static void commitRename() {
    int index = renameTab;
    if (index <= 0 || index >= (int)tabs.size()) { cancelRename(); return; }
    auto typed = queryText();
    auto old = tabs[index].label;
    tabs[index].label.clear(); // its own name must not count as taken
    auto name = tabNameFrom(typed);
    if (typed.find_first_not_of(L" \t") == std::wstring::npos) name = old; // nothing typed: keep the name
    tabs[index].label = name;
    if (tabs[index].kind == CatCustom) {
        if (name != old) writeConfigValue(host.config, L"launcherTabs", old.c_str(), nullptr);
        storeTabs();
    } else { // a standard tab keeps its id; only the shown name is stored (the default name removes the override)
        auto id = builtinTabId(tabs[index].kind);
        writeConfigValue(host.config, L"launcherTabNames", id, name == builtinTabName(tabs[index].kind) ? nullptr : name.c_str());
    }
    renameTab = -1;
    setQuery(L"");
    filter();
    animKick();
}
static int addTab(const std::wstring& wanted, const std::wstring& firstMember = {}) {
    if (tabsFull()) return tab; // the menus disable "new tab" when there is no room; this is only a guard
    TabDef def;
    def.kind = CatCustom;
    def.label = tabNameFrom(wanted);
    if (!firstMember.empty()) def.members.push_back(firstMember);
    tabs.push_back(std::move(def));
    storeTabs();
    return (int)tabs.size() - 1;
}
// The footer "+" (click or Ctrl+T): a new tab that takes its name from the search box, right away.
static void plusPressed() {
    if (renameTab >= 0) commitRename();
    if (tabsFull()) return;
    tab = addTab(L"");
    beginRename(tab);
}
static void tabMenu(int index, POINT at) {
    if (menuOpen) return;
    auto typed = queryText();
    auto name = tabNameFrom(typed);
    bool onTab = index > 0 && index < (int)tabs.size();
    bool custom = onTab && tabs[index].kind == CatCustom;
    bool hiddenBuiltin = false;
    for (int k : {(int)CatApps, (int)CatGames, (int)CatFiles})
        if (std::none_of(tabs.begin(), tabs.end(), [&](const TabDef& def) { return def.kind == k; })) hiddenBuiltin = true;
    enum { NewTab = 1, Rename, Remove, Hide, Restore, Left, Right };
    auto item = [](int id, const std::wstring& label, bool danger = false) {
        ui::MenuItem entry;
        entry.id = id;
        entry.label = label;
        entry.danger = danger;
        return entry;
    };
    std::vector<ui::MenuItem> items;
    auto newLabel = typed.empty() ? std::wstring(tr::pick(L"New tab", L"Новая вкладка"))
                                  : std::wstring(tr::pick(L"New tab «", L"Новая вкладка «")) + name + L"»";
    bool full = tabsFull();
    if (full) newLabel = std::wstring(tr::pick(L"New tab", L"Новая вкладка")) + tabsFullNote();
    items.push_back(item(NewTab, newLabel));
    items.back().disabled = full;
    if (onTab) items.push_back(item(Rename, tr::pick(L"Rename (or double-click)", L"Переименовать (или двойной клик)")));
    if (onTab && index > 1) items.push_back(item(Left, tr::pick(L"Move left", L"Сдвинуть влево")));
    if (onTab && index + 1 < (int)tabs.size()) items.push_back(item(Right, tr::pick(L"Move right", L"Сдвинуть вправо")));
    if (custom) items.push_back(item(Remove, tr::pick(L"Delete tab", L"Удалить вкладку"), true));
    else if (onTab) items.push_back(item(Hide, tr::pick(L"Hide tab", L"Скрыть вкладку")));
    if (hiddenBuiltin) items.push_back(item(Restore, tr::pick(L"Bring back standard tabs", L"Вернуть стандартные вкладки")));
    ui::Style style;
    style.init(host.config, dpi);
    ui::MenuPlacement where;
    where.at = at;
    menuOpen = true;
    animKick();
    int id = ui::popup(device, style, window, items, where);
    menuOpen = false;
    animKick();
    SetForegroundWindow(window);
    focusQuery();
    if (!id) return;
    if (id == NewTab) {
        tab = addTab(typed);
        setQuery(L"");
    } else if (id == Rename) {
        beginRename(index);
        return;
    } else if (id == Left || id == Right) {
        int to = id == Left ? index - 1 : index + 1;
        std::swap(tabs[index], tabs[to]);
        if (tab == index) tab = to;
        storeTabs();
    } else if (id == Remove || id == Hide) {
        if (id == Remove) writeConfigValue(host.config, L"launcherTabs", tabs[index].label.c_str(), nullptr);
        tabs.erase(tabs.begin() + index);
        tab = 0;
        storeTabs();
    } else if (id == Restore) {
        for (int k : {(int)CatApps, (int)CatGames, (int)CatFiles})
            if (std::none_of(tabs.begin(), tabs.end(), [&](const TabDef& def) { return def.kind == k; })) tabs.push_back({k, builtinTabName(k), {}});
        storeTabs();
    }
    selected = 0;
    filter();
    animKick();
}
// Context menu of a result (index past the end: only "Add application…").
static void appMenu(size_t index, POINT at) {
    if (menuOpen) return;
    bool onApp = index < results.size();
    App app = onApp ? entry(results[index]) : App{}; // a copy: compose() rebuilds the list
    bool file = onApp && app.target.find(L'\\') != std::wstring::npos && app.target.rfind(L"store:", 0) != 0 &&
                app.target.rfind(L"action:", 0) != 0 && GetFileAttributesW(app.target.c_str()) != INVALID_FILE_ATTRIBUTES;
    enum { Open = 1, Pin, Hide, Locate, Remove, Add, CopyPath, PanelPin, RunAdmin };
    auto item = [](int id, const wchar_t* label, bool danger = false) {
        ui::MenuItem entry;
        entry.id = id;
        entry.label = label;
        entry.danger = danger;
        return entry;
    };
    std::vector<ui::MenuItem> items;
    if (onApp && app.special == 3) return;
    if (onApp && app.special != 0) {
        if (app.special == 1 || app.special == 6) {
            items.push_back(item(CopyPath, tr::pick(L"Copy result", L"Копировать результат")));
        } else if (app.special == 2) {
            items.push_back(item(Open, tr::pick(L"Open in browser", L"Открыть в браузере")));
            items.push_back(item(CopyPath, tr::pick(L"Copy URL", L"Копировать ссылку")));
        } else if (app.special == 4 || app.special == 5) {
            items.push_back(item(Open, tr::pick(L"Open", L"Открыть")));
        }
    } else if (onApp && app.file) {
        items.push_back(item(Open, tr::pick(L"Open", L"Открыть")));
        items.push_back(item(Locate, tr::pick(L"Show in folder", L"Показать в папке")));
        items.push_back(item(CopyPath, tr::pick(L"Copy path", L"Копировать путь")));
    } else if (onApp) {
        items.push_back(item(Open, tr::pick(L"Open", L"Открыть")));
        if (app.target.rfind(L"action:", 0) != 0 && app.target.rfind(L"store:", 0) != 0 && app.target.rfind(L"ms-settings:", 0) != 0 &&
            app.target.rfind(L"shell:", 0) != 0)
            items.push_back(item(RunAdmin, tr::pick(L"Run as administrator", L"Запуск от имени администратора"))); // Ctrl+Shift+Enter
        items.push_back(item(Pin, app.pinned ? tr::pick(L"Unpin from the top", L"Открепить") : tr::pick(L"Pin to the top", L"Закрепить вверху")));
        auto panelTarget = panelPinTarget(app);
        if (!panelTarget.empty()) {
            bool onPanel = pins::indexOf(pins::parse(ini(host.config, L"panel", L"pinned", L"")), panelTarget) >= 0;
            items.push_back(item(PanelPin, onPanel ? tr::pick(L"Unpin from the panel", L"Открепить от панели") : tr::pick(L"Pin to the panel", L"Закрепить на панели")));
        }
        items.push_back(item(Hide, app.hidden ? tr::pick(L"Show in the list", L"Показывать в списке") : tr::pick(L"Hide from the list", L"Скрыть из списка")));
        if (file) items.push_back(item(Locate, tr::pick(L"Open file location", L"Открыть расположение файла")));
        for (size_t t = 1; t < tabs.size(); ++t)
            if (tabs[t].kind == CatCustom) {
                auto label = (containsTarget(tabs[t].members, app.target) ? std::wstring(tr::pick(L"Remove from tab «", L"Убрать из вкладки «"))
                                                                          : std::wstring(tr::pick(L"Add to tab «", L"Добавить во вкладку «"))) +
                             tabs[t].label + L"»";
                items.push_back(item(100 + (int)t, label.c_str()));
            }
        items.push_back(item(99, tabsFull() ? std::wstring(std::wstring(tr::pick(L"Add to a new tab", L"Добавить в новую вкладку")) + tabsFullNote()).c_str()
                                            : tr::pick(L"Add to a new tab", L"Добавить в новую вкладку")));
        items.back().disabled = tabsFull();
        if (app.custom) items.push_back(item(Remove, tr::pick(L"Remove from the list", L"Удалить из списка"), true));
        items.push_back(ui::MenuItem::line());
    }
    if (!(onApp && (app.file || app.special != 0))) items.push_back(item(Add, tr::pick(L"Add application…", L"Добавить приложение…")));
    ui::Style menuStyle;
    menuStyle.init(host.config, dpi);
    ui::MenuPlacement where;
    where.at = at;
    menuOpen = true;
    animKick();
    int id = ui::popup(device, menuStyle, window, items, where);
    menuOpen = false;
    animKick();
    SetForegroundWindow(window);
    focusQuery();
    if (id == Open || id == RunAdmin) {
        // The list may have been replaced while the menu was open: the row is found again by what it is, not by its place.
        bool found = false;
        for (size_t i = 0; i < results.size() && onApp; ++i) {
            auto& now = entry(results[i]);
            if (now.target == app.target && now.special == app.special && now.file == app.file) { selected = (int)i; found = true; break; }
        }
        if (found) execute(id == RunAdmin);
    } else if (id == Pin || id == Hide) {
        auto key = id == Pin ? L"pinned" : L"hidden";
        bool on = id == Pin ? app.pinned : app.hidden;
        auto list = targetList(key);
        list.erase(std::remove(list.begin(), list.end(), app.target), list.end());
        if (!on) list.push_back(app.target);
        storeTargetList(key, list);
        compose();
    } else if (id == PanelPin) {
        auto target = panelPinTarget(app);
        auto list = pins::parse(ini(host.config, L"panel", L"pinned", L""));
        auto at = pins::indexOf(list, target);
        if (at >= 0) list.erase(list.begin() + at);
        else if (!target.empty()) list.push_back(pins::classify(target));
        if (writeConfigValue(host.config, L"panel", L"pinned", pins::format(list).c_str())) command(host, ReloadConfig); // the panel reads its pins again
    } else if (id == 99) {
        tab = addTab(tr::pick(L"New tab", L"Вкладка"), app.target);
        filter();
    } else if (id > 100 && id - 100 < (int)tabs.size() && tabs[id - 100].kind == CatCustom) {
        auto& members = tabs[id - 100].members;
        if (containsTarget(members, app.target)) members.erase(std::remove(members.begin(), members.end(), app.target), members.end());
        else members.push_back(app.target);
        storeTabs();
        filter(true);
    } else if (id == CopyPath) {
        copyText(app.target);
        hideWindow();
    } else if (id == Locate) {
        revealFile(app.target);
        hideWindow();
    } else if (id == Remove) {
        writeConfigValue(host.config, L"applications", app.name.c_str(), nullptr);
        for (auto key : {L"pinned", L"hidden"}) {
            auto list = targetList(key);
            auto before = list.size();
            list.erase(std::remove(list.begin(), list.end(), app.target), list.end());
            if (list.size() != before) storeTargetList(key, list);
        }
        compose();
    } else if (id == Add)
        addApplication();
}
