#pragma once
// Part of files.cpp: context menus, sort options, and view mode popups
static void showMenu(POINT point, bool sorting, bool viewMenu) {
    std::vector<ui::MenuItem> items;
    if (sorting) {
        for (int column = 0; column < (inBin() ? 4 : 3); ++column) {
            std::wstring label = column == 3 ? tr::pick(L"From", L"Откуда")
                                 : column == 2 && inBin() ? tr::pick(L"Deleted", L"Удалено")
                                 : tr::get(column == 0 ? tr::FilesName : column == 1 ? tr::FilesSize : tr::FilesModified);
            items.push_back({SortBase + column, label, sortColumn == column ? (descending ? L"↓" : L"↑") : L""});
        }
    } else {
        bool empty = ListView_GetSelectedCount(list) == 0;
        ui::MenuItem newFolder{NewFolder, tr::get(tr::FilesNewFolder), L"Ctrl+Shift+N"};
        ui::MenuItem newTab{NewTab, tr::get(tr::FilesNewTab), L"Ctrl+T", glyphs::Kind::None, false, tabs.size() >= 8};
        // Right click on an item: what can be done with it. The "…" button and right click on empty space: the view.
        ui::MenuItem copyPathItem{CopyPath, tr::pick(L"Copy path", L"Копировать путь"), L"Ctrl+Shift+C"};
        ui::MenuItem propertiesItem{Properties, tr::pick(L"Properties", L"Свойства"), L"Alt+Enter"};
        ui::MenuItem terminalItem{OpenTerminal, tr::pick(L"Open terminal here", L"Открыть терминал здесь"), L"Ctrl+Alt+T"};
        std::vector<ui::MenuItem> view = {{ShowHidden, tr::get(tr::FilesHidden), hidden ? L"✓  Ctrl+H" : L"Ctrl+H"},
                                          {ToggleDetails, tr::get(tr::FilesPreview), details ? L"✓" : L""},
                                          {ViewList, tr::get(tr::FilesListView), gridView ? L"" : L"✓"},
                                          {ViewGrid, tr::get(tr::FilesGridView), gridView ? L"✓" : L""}};
        ui::MenuItem emptyItem{EmptyBin, tr::pick(L"Empty Recycle Bin", L"Очистить корзину")};
        emptyItem.danger = true;
        emptyItem.disabled = inBin() && contents.empty();
        if (inBin() && !viewMenu && !empty) {
            items = {{Restore, tr::pick(L"Restore", L"Восстановить")},
                     {OpenOrigin, tr::pick(L"Open original folder", L"Открыть исходную папку")},
                     ui::MenuItem::line(),
                     {DeleteForever, tr::pick(L"Delete permanently", L"Удалить навсегда"), L"Del"},
                     emptyItem};
        } else if (inBin()) {
            items = {emptyItem, newTab, ui::MenuItem::line()};
            items.insert(items.end(), view.begin(), view.end());
        } else if (viewMenu || empty) {
            items = {{Paste, tr::get(tr::FilesPaste), L"Ctrl+V"}, newFolder, newTab, ui::MenuItem::line()};
            items.insert(items.end(), view.begin(), view.end());
            items.insert(items.end(), {ui::MenuItem::line(), terminalItem, copyPathItem, propertiesItem});
        } else {
            items = {{Open, tr::get(tr::FilesOpen), L"Enter", glyphs::Kind::Files},
                     {Copy, tr::get(tr::FilesCopy), L"Ctrl+C"},
                     copyPathItem,
                     terminalItem,
                     {Cut, tr::get(tr::FilesCut), L"Ctrl+X"},
                     {Paste, tr::get(tr::FilesPaste), L"Ctrl+V"},
                     {Rename, tr::get(tr::FilesRename), L"F2"},
                     {Delete, tr::get(tr::FilesToRecycle), L"Del"},
                     {DeleteForever, tr::pick(L"Delete permanently", L"Удалить навсегда"), L"Shift+Del"},
                     ui::MenuItem::line(),
                     newFolder,
                     propertiesItem};
        }
    }
    ui::MenuPlacement placement;
    placement.at = point;
    menuOpen = true; // the folder watcher waits until the menu is gone
    int result = ui::popup(device, style, window, items, placement);
    menuOpen = false;
    if (result) action(result);
}
