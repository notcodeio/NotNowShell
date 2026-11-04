#pragma once
// Part of files.cpp: folder navigation, directory listing, and recycle bin loading
// The file behind an entry: in the bin that is the deleted file itself (preview, copy path), not a name in a folder.
static std::wstring pathOf(const files::Entry& entry) {
    return inBin() ? entry.path : directory + L"\\" + entry.name;
}
static std::vector<std::wstring> selected() {
    std::vector<std::wstring> paths;
    int index = -1;
    while ((index = ListView_GetNextItem(list, index, LVNI_SELECTED)) != -1)
        if (index < (int)entries.size() && !pathOf(entries[index]).empty()) paths.push_back(pathOf(entries[index]));
    return paths;
}
// The shell names of the selected bin items (restore / delete for good).
static recycle::Items selectedItems() {
    recycle::Items names;
    for (int index = -1; (index = ListView_GetNextItem(list, index, LVNI_SELECTED)) != -1;)
        if (index < (int)entries.size() && !entries[index].item.empty()) names.push_back(entries[index].item);
    return names;
}
// Space: the quick preview of the selected item (NotNowPeek.exe, next to this exe); `[peek] enabled=0` keeps the old
// meaning, the preview pane. The preview window takes the focus; Space or Esc there brings it back to the list.
static void openPeek() {
    auto paths = selected();
    if (paths.empty()) return;
    wchar_t exe[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, exe, MAX_PATH * 2);
    std::wstring folder = exe;
    folder.resize(folder.find_last_of(L"\\/") + 1);
    auto arguments = L"--path \"" + paths.front() + L"\" --owner " + std::to_wstring((unsigned long long)(UINT_PTR)window) + L" --config \"" + configPath + L"\"";
    ShellExecuteW(nullptr, L"open", (folder + L"NotNowPeek.exe").c_str(), arguments.c_str(), folder.c_str(), SW_SHOWNORMAL);
}
static void populate() {
    auto query = lower(tabs[activeTab].query);
    entries.clear();
    for (const auto& entry : contents)
        if (query.empty() || lower(entry.name).find(query) != std::wstring::npos) entries.push_back(entry);
    bool bin = inBin(); // the bin is one list by deletion time (folders are not put first) and has the column "From"
    std::stable_sort(entries.begin(), entries.end(), [bin](const auto& left, const auto& right) {
        if (!bin && left.directory() != right.directory()) return left.directory();
        int order = 0;
        if (sortColumn == 1) order = left.size < right.size ? -1 : left.size > right.size ? 1 : 0;
        else if (sortColumn == 2) order = bin ? CompareFileTime(&left.deleted, &right.deleted) : CompareFileTime(&left.modified, &right.modified);
        else if (sortColumn == 3) order = _wcsicmp(left.origin.c_str(), right.origin.c_str());
        if (!order) order = _wcsicmp(left.name.c_str(), right.name.c_str());
        return descending ? order > 0 : order < 0;
    });
    refreshing = true;
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(list);
    for (size_t index = 0; index < entries.size(); ++index) {
        LVITEMW item{};
        item.mask = LVIF_TEXT | LVIF_IMAGE;
        item.iImage = 0;
        item.iItem = (int)index;
        item.pszText = entries[index].name.data();
        ListView_InsertItem(list, &item);
    }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    refreshing = false;
    if (gridView) ListView_Arrange(list, LVA_DEFAULT);
    hoveredRow = -1;
    InvalidateRect(list, nullptr, FALSE);
    updateDetails();
}
static bool samePath(const std::wstring& left, const std::wstring& right) {
    return !_wcsicmp(left.c_str(), right.c_str());
}
static void showAddress(const std::wstring& path) {
    SetWindowTextW(address, path.c_str());
    SetWindowTextW(window, (L"NotNow Files — " + path).c_str());
}
static void settle() {
    KillTimer(window, LoadingTimer);
    loadingShown = false;
    RemovePropW(window, L"NotNow.Files.Loading");
}
// The recycle bin's listing, same contract as files::listWorker (COM for the shell on this thread).
static DWORD WINAPI binWorker(void* parameter) {
    auto job = (files::ListJob*)parameter;
    HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (files::listGeneration.load() == job->generation) job->ok = recycle::list(job->entries, job->error);
    else job->error = ERROR_CANCELLED;
    if (SUCCEEDED(com)) CoUninitialize();
    if (!PostMessageW(job->owner, job->message, 0, (LPARAM)job)) delete job;
    return 0;
}
// The bin's size for the sidebar, off the UI thread (SHQueryRecycleBin walks every drive's bin).
static DWORD WINAPI binCountWorker(void* parameter) {
    auto owner = (HWND)parameter;
    ULONGLONG count = 0, bytes = 0;
    if (recycle::query(count, bytes)) {
        auto result = new ULONGLONG[2]{count, bytes};
        if (!PostMessageW(owner, BinCount, 0, (LPARAM)result)) delete[] result;
    }
    return 0;
}
static void countBin() {
    if (auto thread = CreateThread(nullptr, 0, binCountWorker, window, 0, nullptr)) CloseHandle(thread);
}
// Asks for a folder listing on a worker thread; the window keeps showing the current folder until it arrives
// (ListReady -> applyList). Back/Forward take the path from the tab's history.
static void navigate(std::wstring path, Visit visit, View view, bool focus, bool rename, bool initial) {
    auto& tab = tabs[activeTab];
    Pending next;
    next.back = tab.back;
    next.forward = tab.forward;
    next.intended = tab.path;
    if (visit == Visit::Back || visit == Visit::Forward) {
        auto& from = visit == Visit::Back ? tab.back : tab.forward;
        auto& to = visit == Visit::Back ? tab.forward : tab.back;
        if (from.empty()) return;
        path = from.back();
        from.pop_back();
        to.push_back(tab.path);
    }
    path = recycle::is(path) ? std::wstring(recycle::Location) : files::fullPath(path);
    if (path.empty()) {
        tab.back = std::move(next.back);
        tab.forward = std::move(next.forward);
        error(tr::get(tr::FilesOpenError), ERROR_INVALID_NAME);
        return;
    }
    if (visit == Visit::Push) {
        if (samePath(path, tab.path)) visit = Visit::Stay; // a click on the folder already shown re-reads it
        else if (!tab.path.empty()) {
            tab.back.push_back(tab.path);
            tab.forward.clear();
        }
    }
    tab.path = path;
    next.visit = visit;
    next.view = std::move(view);
    next.focus = focus;
    next.rename = rename;
    next.initial = initial;
    pending = std::move(next);
    unsigned generation = ++files::listGeneration;
    showAddress(path);
    SetPropW(window, L"NotNow.Files.Loading", (HANDLE)1);
    SetTimer(window, LoadingTimer, 200, nullptr);
    if (!files::startList(window, ListReady, path, hidden, generation, recycle::is(path) ? binWorker : files::listWorker)) {
        auto job = new files::ListJob;
        job->path = path;
        job->generation = generation;
        job->error = GetLastError();
        PostMessageW(window, ListReady, 0, (LPARAM)job);
    }
    InvalidateRect(window, nullptr, FALSE);
}
// Re-reads the folder the tab is in, keeping selection, focus and scroll (captured when the listing arrives).
static void refresh(bool focus = true) {
    navigate(tabs[activeTab].path, Visit::Stay, {}, focus);
}
static bool sameContents(const std::vector<files::Entry>& left, const std::vector<files::Entry>& right) {
    if (left.size() != right.size()) return false;
    for (size_t index = 0; index < left.size(); ++index) {
        const auto &a = left[index], &b = right[index];
        if (a.name != b.name || a.item != b.item || a.size != b.size || a.attributes != b.attributes ||
            CompareFileTime(&a.modified, &b.modified))
            return false;
    }
    return true;
}
static void applyList(files::ListJob& job) {
    if (job.generation != files::listGeneration.load()) return; // a newer request superseded this one
    settle();
    auto request = std::move(pending);
    pending = {};
    auto& tab = tabs[activeTab];
    if (!job.ok) {
        if (request.initial && !samePath(job.path, profileFolder)) {
            navigate(profileFolder, Visit::Stay, {}, true, false, true);
            return;
        }
        tab.back = std::move(request.back);
        tab.forward = std::move(request.forward);
        tab.path = request.intended;
        error(tr::get(tr::FilesOpenError), job.error);
        // The request before this one was superseded and never shown: go there instead (once; it does not chain,
        // because its own fallback is the folder on screen).
        if (!directory.empty() && !samePath(tab.path, directory) && !samePath(tab.path, job.path)) {
            navigate(tab.path, Visit::Stay, {}, request.focus);
            return;
        }
        if (!directory.empty()) tab.path = directory;
        showAddress(directory);
        InvalidateRect(window, nullptr, FALSE);
        return;
    }
    bool changed = !samePath(directory, job.path);
    View view = request.view;
    if (!view.given && !changed) {
        if (!request.rename && sameContents(contents, job.entries)) { // nothing changed: keep the list as it is
            showAddress(directory);
            InvalidateRect(window, nullptr, FALSE);
            return;
        }
        view = captureView();
    }
    if (changed && request.visit == Visit::Push) SetWindowTextW(search, L"");
    if (changed && recycle::is(job.path) != inBin()) { // the bin sorts by deletion time, newest first; folders keep theirs
        std::swap(sortColumn, savedSort);
        std::swap(descending, savedDescending);
        if (recycle::is(job.path) && !binKnown) {
            sortColumn = 2;
            descending = true;
            binKnown = true;
        }
    }
    directory = job.path;
    tab.path = directory;
    contents = std::move(job.entries);
    showAddress(directory);
    populate();
    restoreView(view);
    if (request.rename && !view.focus.empty())
        for (size_t index = 0; index < entries.size(); ++index)
            if (entries[index].name == view.focus) {
                SetFocus(list);
                startRename((int)index);
                break;
            }
    if (changed) {
        if (inBin()) watcher.stop(); // the bin is watched through the shell (BinChanged)
        else watcher.watch(directory, window, DirChanged, DirGone);
        changeFirst = 0;
        KillTimer(window, RefreshTimer);
    }
    if (request.focus && GetFocus() != ListView_GetEditControl(list)) SetFocus(list);
    updateDetails();
    InvalidateRect(window, nullptr, FALSE);
}
