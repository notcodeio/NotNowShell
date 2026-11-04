#pragma once
// Part of files.cpp: command actions, view modes, sidebar places, and window layout
static void action(int command) {
    if (command != BannerYes && command != BannerNo) { banner.clear(); bannerPaths.clear(); }
    if (command == BannerYes) { deleteConfirmed(); return; }
    if (command == BannerNo) { banner.clear(); bannerPaths.clear(); InvalidateRect(window, nullptr, FALSE); return; }
    auto& tab = tabs[activeTab];
    if (inBin()) { // the bin has no clipboard, new folders, renames or parent; Del deletes for good
        for (int folderOnly : {Copy, Cut, Paste, NewFolder, Rename, CopyPath, Properties, Up, OpenTerminal})
            if (command == folderOnly) return;
        if (command == Delete) command = DeleteForever;
    }
    if (command == Restore) restoreSelected();
    if (command == DeleteForever) deleteForever();
    if (command == EmptyBin) emptyBin();
    if (command == OpenOrigin) {
        int index = ListView_GetNextItem(list, -1, LVNI_SELECTED);
        if (inBin() && index >= 0 && index < (int)entries.size() && !entries[index].origin.empty())
            navigate(entries[index].origin);
    }
    if (command == Back) navigate(L"", Visit::Back);
    if (command == Forward) navigate(L"", Visit::Forward);
    if (command == Up) {
        auto path = tab.path; // where the tab is going: quick Up clicks climb from there, not from the folder still shown
        while (path.size() > 3 && (path.back() == L'\\' || path.back() == L'/')) path.pop_back();
        auto slash = path.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            path.resize(slash == 2 ? 3 : slash);
            navigate(path);
        }
    }
    if (command == Refresh) {
        if (renamedTo.empty()) refresh();
        else { // after an inline rename the renamed item stays selected under its new name
            View view;
            view.given = true;
            view.selection = {renamedTo};
            view.focus = renamedTo;
            view.top = ListView_GetTopIndex(list);
            renamedTo.clear();
            navigate(tab.path, Visit::Stay, view);
        }
    }
    if (command == ShowHidden) {
        hidden = !hidden;
        SetPropW(window, L"NotNow.Files.Hidden", (HANDLE)(UINT_PTR)hidden);
        refresh();
    }
    if (command == Open) openSelected();
    if (command == CopyPath) copyPath();
    if (command == OpenTerminal) openTerminalHere();
    if (command == Properties) properties();
    if (command == Copy) copy(false);
    if (command == Cut) copy(true);
    if (command == Paste) paste();
    if (command == Delete) removeSelected();
    if (command == Rename) {
        int i = ListView_GetNextItem(list, -1, LVNI_SELECTED);
        if (i >= 0) {
            SetFocus(list);
            startRename(i);
        }
    }
    if (command == SelectAll) ListView_SetItemState(list, -1, LVIS_SELECTED, LVIS_SELECTED);
    if (command == NewFolder) {
        SetWindowTextW(search, L"");
        for (int i = 1; i <= 100; ++i) {
            auto name = std::wstring(tr::get(tr::FilesNewFolder)) + (i == 1 ? L"" : L" (" + std::to_wstring(i) + L")");
            DWORD code = 0;
            if (files::createFolder(directory, name, code)) {
                View view; // select the new folder and open its name for editing once the listing arrives
                view.given = true;
                view.selection = {name};
                view.focus = name;
                view.top = ListView_GetTopIndex(list);
                navigate(directory, Visit::Stay, view, true, true);
                break;
            }
            if (code != ERROR_ALREADY_EXISTS) {
                error(tr::get(tr::FilesCreateError), code);
                break;
            }
            if (i == 100) error(tr::get(tr::FilesCreateError), ERROR_ALREADY_EXISTS);
        }
    }
    if (command == NewTab && tabs.size() < 8) {
        saveTab();
        Tab next;
        next.path = directory;
        tabs.push_back(std::move(next));
        activeTab = tabs.size() - 1;
        SetWindowTextW(search, L"");
        View fresh; // a new tab starts with nothing selected
        fresh.given = true;
        navigate(directory, Visit::Stay, fresh);
    }
    if (command == CloseTab) {
        if (tabs.size() == 1) { PostMessageW(window, WM_CLOSE, 0, 0); return; }
        size_t closing = activeTab, next = activeTab ? activeTab - 1 : 1;
        switchTab(next);
        tabs.erase(tabs.begin() + closing);
        if (activeTab > closing) --activeTab;
    }
    if (command >= TabBase && command < TabBase + (int)tabs.size()) {
        switchTab(command - TabBase);
    }
    if (command >= TabCloseBase && command < TabCloseBase + (int)tabs.size()) {
        size_t closing = command - TabCloseBase;
        if (closing == activeTab) action(CloseTab);
        else {
            tabs.erase(tabs.begin() + closing);
            if (activeTab > closing) --activeTab;
            SetPropW(window, L"NotNow.Files.Tabs", (HANDLE)(UINT_PTR)tabs.size());
            SetPropW(window, L"NotNow.Files.ActiveTab", (HANDLE)(UINT_PTR)(activeTab + 1));
            InvalidateRect(window, nullptr, FALSE);
        }
        return;
    }
    if (command >= PlaceBase && command < PlaceBase + (int)places.size()) navigate(places[command - PlaceBase].path);
    if (command >= CrumbBase && command < CrumbBase + (int)breadcrumbPaths.size()) navigate(breadcrumbPaths[command - CrumbBase]);
    if (command >= SortBase && command < SortBase + (inBin() ? 4 : 3)) { // the bin also sorts by "From" (3)
        int column = command - SortBase;
        descending = sortColumn == column ? !descending : false;
        sortColumn = column;
        populate();
    }
    if (command == FocusPath) {
        addressEditing = true;
        ShowWindow(address, SW_SHOW);
        SetFocus(address);
        SendMessageW(address, EM_SETSEL, 0, -1);
    }
    if (command == FocusSearch) { ShowWindow(search, SW_SHOW); SetFocus(search); }
    if (command == ToggleDetails) { details = !details; arrange(); }
    if (command == ToggleGrid || command == ViewList || command == ViewGrid)
        setView(command == ViewGrid || (command == ToggleGrid && !gridView));
    if (command == Minimize) ShowWindow(window, SW_MINIMIZE);
    if (command == Maximize) ShowWindow(window, IsZoomed(window) ? SW_RESTORE : SW_MAXIMIZE);
    if (command == ExitFiles) PostMessageW(window, WM_CLOSE, 0, 0);
    if (command == RecycleView) navigate(recycle::Location);
    if (command == Sort || command == More) {
        POINT point{};
        GetCursorPos(&point);
        showMenu(point, command == Sort, command == More);
    }
    InvalidateRect(window, nullptr, FALSE);
    SetPropW(window, L"NotNow.Files.Tabs", (HANDLE)(UINT_PTR)tabs.size());
    SetPropW(window, L"NotNow.Files.ActiveTab", (HANDLE)(UINT_PTR)(activeTab + 1));
    SetPropW(window, L"NotNow.Files.Details", (HANDLE)(UINT_PTR)details);
}
static void updateDetails() {
    if (refreshing) return;
    int index = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    std::wstring path;
    if (details && layout.right < layout.width && ListView_GetSelectedCount(list) == 1 && index >= 0 &&
        index < (int)entries.size() && !entries[index].directory()) path = pathOf(entries[index]);
    if (path != previewPath) {
        previewPath = path;
        preview = {};
        if (!path.empty()) preview.kind = previewStarted ? filepreview::Kind::Loading : filepreview::Kind::Unavailable;
        render::release(previewBitmap);
        render::release(previewText);
        previewScroll = previewScrollLimit = 0;
        previewWorker.request(path);
        SetPropW(window, L"NotNow.Files.Preview", (HANDLE)(UINT_PTR)preview.kind);
    }
    InvalidateRect(window, nullptr, FALSE);
}
static void startRename(int index) {
    ListView_EnsureVisible(list, index, FALSE);
    auto edit = ListView_EditLabel(list, index);
    RECT row{};
    if (!gridView && edit && ListView_GetItemRect(list, index, &row, LVIR_BOUNDS))
        SetWindowPos(edit, nullptr, px(44), row.top + px(6),
                     std::max(px(100), ListView_GetColumnWidth(list, 0) - px(50)), px(26), SWP_NOZORDER);
}
static void setView(bool grid) {
    gridView = grid;
    if (GetCapture() == list) ReleaseCapture();
    auto flags = GetWindowLongPtrW(list, GWL_STYLE);
    flags &= ~(LVS_TYPEMASK | LVS_OWNERDRAWFIXED);
    flags |= grid ? LVS_ICON | LVS_AUTOARRANGE : LVS_REPORT | LVS_OWNERDRAWFIXED;
    SetWindowLongPtrW(list, GWL_STYLE, flags);
    if (gridImages) {
        ListView_SetImageList(list, nullptr, LVSIL_NORMAL);
        ImageList_Destroy(gridImages);
    }
    gridImages = ImageList_Create(px(64), px(64), ILC_COLOR32, 1, 1);
    if (gridImages) ImageList_SetImageCount(gridImages, 1);
    ListView_SetImageList(list, gridImages, LVSIL_NORMAL);
    ListView_SetIconSpacing(list, px(146), px(126));
    SendMessageW(list, WM_SETFONT, (WPARAM)theme.font, TRUE);
    SetWindowPos(list, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    if (grid) ListView_Arrange(list, LVA_DEFAULT);
    SetPropW(window, L"NotNow.Files.Grid", (HANDLE)(UINT_PTR)grid);
    arrange();
}
static std::wstring leaf(const std::wstring& path) {
    if (recycle::is(path)) return tr::get(tr::FilesRecycle);
    auto clean = path;
    while (clean.size() > 3 && clean.back() == L'\\') clean.pop_back();
    auto offset = clean.find_last_of(L"\\/");
    return offset == std::wstring::npos || offset + 1 == clean.size() ? clean : clean.substr(offset + 1);
}
static void loadPlaces() {
    places.clear();
    const struct { tr::Id label; const KNOWNFOLDERID* folder; fileui::Icon icon; } folders[] = {
        {tr::FilesHome, &FOLDERID_Profile, fileui::Icon::Home},
        {tr::FilesDesktop, &FOLDERID_Desktop, fileui::Icon::Desktop},
        {tr::FilesDownloads, &FOLDERID_Downloads, fileui::Icon::Download},
        {tr::FilesDocuments, &FOLDERID_Documents, fileui::Icon::File},
        {tr::FilesPictures, &FOLDERID_Pictures, fileui::Icon::Picture},
        {tr::FilesMusic, &FOLDERID_Music, fileui::Icon::Music}};
    for (const auto& folder : folders) {
        PWSTR path = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(*folder.folder, KF_FLAG_DONT_VERIFY, nullptr, &path)))
            places.push_back({tr::get(folder.label), path, folder.icon});
        CoTaskMemFree(path);
    }
    wchar_t drives[256]{};
    GetLogicalDriveStringsW(256, drives);
    for (auto drive = drives; *drive; drive += wcslen(drive) + 1) {
        UINT driveType = GetDriveTypeW(drive);
        if (driveType != DRIVE_FIXED && driveType != DRIVE_REMOVABLE && driveType != DRIVE_REMOTE) continue; // internal, USB and network disks
        if (driveType == DRIVE_REMOVABLE && drive[0] <= L'B') continue; // floppy letters
        wchar_t label[256]{};
        GetVolumeInformationW(drive, label, 256, nullptr, nullptr, nullptr, nullptr, 0);
        Place place{std::wstring(label) + (label[0] ? L" (" : L"(") + std::wstring(drive, 2) + L")",
                    drive, fileui::Icon::Drive, true};
        ULARGE_INTEGER available{}, total{};
        if (GetDiskFreeSpaceExW(drive, &available, &total, nullptr)) {
            place.free = available.QuadPart;
            place.total = total.QuadPart;
        }
        places.push_back(std::move(place));
    }
}
static void arrange() {
    if (!list) return;
    RECT client{};
    GetClientRect(window, &client);
    layout.set(client.right, client.bottom, dpi, details, gridView);
    int shown = (int)(layout.list.right - layout.list.left), listHeight = (int)std::max(1L, layout.list.bottom - layout.list.top);
    MoveWindow(list, layout.list.left, layout.list.top, shown + nativeBarWidth(), listHeight, TRUE);
    SetWindowRgn(list, CreateRectRgn(0, 0, shown, listHeight), TRUE); // the native scrollbar lies in the cut-off strip
    MoveWindow(address, layout.address.left, layout.address.top, layout.address.right - layout.address.left,
               layout.address.bottom - layout.address.top, TRUE);
    MoveWindow(search, layout.search.left, layout.search.top, layout.search.right - layout.search.left,
               layout.search.bottom - layout.search.top, TRUE);
    RECT body{0, 0, shown, listHeight};
    ListView_SetColumnWidth(list, 0, std::max(px(140), (int)body.right - px(254)));
    ListView_SetColumnWidth(list, 1, px(84));
    ListView_SetColumnWidth(list, 2, px(162));
    if (gridView) { // spread the cards over the full width so the grid is centred instead of leaving a gap on the right
        int columns = std::max(1L, body.right / px(146));
        ListView_SetIconSpacing(list, (int)body.right / columns, px(126));
        ListView_Arrange(list, LVA_DEFAULT);
    }
    updateDetails();
    InvalidateRect(window, nullptr, FALSE);
    InvalidateRect(list, nullptr, FALSE);
}
static int hitCommand(POINT point) {
    for (auto hit = hits.rbegin(); hit != hits.rend(); ++hit)
        if (PtInRect(&hit->box, point)) return hit->command;
    return 0;
}
static void wake() {
    lastFrame = vsync::nowMs();
    if (!frames.running()) frames.start(window, WM_TIMER, 1);
    frames.enable(true);
}
