#pragma once
// Part of files.cpp: file commands, clipboard transfer, deletion, and shell properties
static void openSelected() {
    int i = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    if (i < 0 || i >= (int)entries.size() || inBin()) return; // a deleted item is restored first, not opened
    auto path = directory + L"\\" + entries[i].name;
    if (entries[i].directory())
        navigate(path);
    else
        run(window, path);
}
static void copy(bool cut) {
    auto paths = selected();
    if (paths.empty()) return;
    auto text = files::doubleNull(paths);
    size_t bytes = sizeof(DROPFILES) + text.size() * sizeof(wchar_t);
    auto drop = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
    auto effect = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD));
    if (!drop || !effect) {
        if (drop) GlobalFree(drop);
        if (effect) GlobalFree(effect);
        return;
    }
    auto info = (DROPFILES*)GlobalLock(drop);
    if (!info) {
        GlobalFree(drop);
        GlobalFree(effect);
        return;
    }
    info->pFiles = sizeof(DROPFILES);
    info->fWide = TRUE;
    memcpy((BYTE*)info + sizeof(DROPFILES), text.data(), text.size() * sizeof(wchar_t));
    GlobalUnlock(drop);
    auto value = (DWORD*)GlobalLock(effect);
    if (!value) {
        GlobalFree(drop);
        GlobalFree(effect);
        return;
    }
    *value = cut ? DROPEFFECT_MOVE : DROPEFFECT_COPY;
    GlobalUnlock(effect);
    if (!OpenClipboard(window)) {
        GlobalFree(drop);
        GlobalFree(effect);
        error(tr::get(tr::FilesClipboardError));
        return;
    }
    EmptyClipboard();
    if (!SetClipboardData(CF_HDROP, drop)) GlobalFree(drop);
    if (!SetClipboardData(RegisterClipboardFormatW(L"Preferred DropEffect"), effect)) GlobalFree(effect);
    CloseClipboard();
}
static void paste() {
    if (!OpenClipboard(window)) {
        error(tr::get(tr::FilesClipboardError));
        return;
    }
    std::vector<std::wstring> paths;
    bool move = false;
    auto drop = (HDROP)GetClipboardData(CF_HDROP);
    if (drop) {
        UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < count; ++i) {
            UINT n = DragQueryFileW(drop, i, nullptr, 0);
            std::vector<wchar_t> path(n + 1);
            DragQueryFileW(drop, i, path.data(), n + 1);
            paths.emplace_back(path.data());
        }
    }
    auto effect = GetClipboardData(RegisterClipboardFormatW(L"Preferred DropEffect"));
    if (effect && GlobalSize(effect) >= sizeof(DWORD)) {
        auto data = (DWORD*)GlobalLock(effect);
        if (data) {
            move = (*data & DROPEFFECT_MOVE) != 0;
            GlobalUnlock(effect);
        }
    }
    auto clipboardSequence = GetClipboardSequenceNumber();
    CloseClipboard();
    if (paths.empty()) return;
    auto result = files::transfer(window, paths, directory, move);
    if (result.code && !result.cancelled) error(tr::get(tr::FilesPasteError), result.code);
    refresh();
    if (move && result.success() && clipboardSequence == GetClipboardSequenceNumber() && OpenClipboard(window)) {
        if (clipboardSequence == GetClipboardSequenceNumber()) EmptyClipboard();
        CloseClipboard();
    }
}
// Full paths of the selection (or the folder itself when nothing is selected), one per line, without quotes so
// they paste straight into an address bar or a terminal.
// NotNow Terminal next to this exe, started in the selected folder (or the one on screen).
static void openTerminalHere() {
    auto paths = selected();
    auto folder = paths.size() == 1 && GetFileAttributesW(paths[0].c_str()) != INVALID_FILE_ATTRIBUTES &&
                          (GetFileAttributesW(paths[0].c_str()) & FILE_ATTRIBUTE_DIRECTORY) ? paths[0] : directory;
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring exe = self;
    exe.resize(exe.find_last_of(L"\\/") + 1);
    exe += L"NotNowTerminal.exe";
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) exe = L"wt.exe"; // a Files without its terminal beside it
    run(window, exe, (L"--cwd \"" + folder + L"\" --config \"" + configPath + L"\"").c_str());
}
static void copyPath() {
    auto paths = selected();
    if (paths.empty()) paths.push_back(directory);
    std::wstring text;
    for (auto& path : paths) text += (text.empty() ? L"" : L"\r\n") + path;
    auto memory = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t));
    auto data = memory ? (wchar_t*)GlobalLock(memory) : nullptr;
    if (!data) {
        if (memory) GlobalFree(memory);
        error(tr::get(tr::FilesClipboardError));
        return;
    }
    memcpy(data, text.c_str(), (text.size() + 1) * sizeof(wchar_t));
    GlobalUnlock(memory);
    if (!OpenClipboard(window)) {
        GlobalFree(memory);
        error(tr::get(tr::FilesClipboardError));
        return;
    }
    EmptyClipboard();
    if (!SetClipboardData(CF_UNICODETEXT, memory)) GlobalFree(memory);
    CloseClipboard();
}
// Keeps the process alive while a shell window it hosts (a Properties sheet) is open, as Explorer does: the shell
// holds a reference through SHSetInstanceExplorer and runs the sheet on its own thread in this process.
struct ProcessReference : IUnknown {
    std::atomic<ULONG> count{1};
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (!out) return E_POINTER;
        if (IsEqualIID(id, IID_IUnknown)) { *out = static_cast<IUnknown*>(this); AddRef(); return S_OK; }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++count; }
    ULONG STDMETHODCALLTYPE Release() override { return --count; }
};
static ProcessReference processReference;
// The system Properties sheet of the selection (several items: one combined sheet), or of the folder itself.
static void properties() {
    auto paths = selected();
    if (paths.size() <= 1) {
        auto path = paths.empty() ? directory : paths[0];
        if (!SHObjectProperties(window, SHOP_FILEPATH, path.c_str(), nullptr)) error(tr::get(tr::FilesUnavailable));
        return;
    }
    std::vector<PIDLIST_ABSOLUTE> items;
    for (auto& path : paths) {
        PIDLIST_ABSOLUTE item = nullptr;
        if (SUCCEEDED(SHParseDisplayName(path.c_str(), nullptr, &item, 0, nullptr))) items.push_back(item);
    }
    IShellItemArray* array = nullptr;
    IDataObject* data = nullptr;
    HRESULT result = items.empty() ? E_FAIL :
        SHCreateShellItemArrayFromIDLists((UINT)items.size(), (PCIDLIST_ABSOLUTE_ARRAY)items.data(), &array);
    if (SUCCEEDED(result)) result = array->BindToHandler(nullptr, BHID_DataObject, IID_IDataObject, (void**)&data);
    if (SUCCEEDED(result)) result = SHMultiFileProperties(data, 0);
    if (FAILED(result)) error(tr::get(tr::FilesUnavailable), (DWORD)result);
    if (data) data->Release();
    if (array) array->Release();
    for (auto item : items) CoTaskMemFree(item);
}
static void removeSelected() {
    auto paths = selected();
    if (paths.empty()) return;
    banner = tr::format(tr::get(tr::FilesDeleteAsk), std::to_wstring(paths.size()));
    bannerPaths = std::move(paths);
    InvalidateRect(window, nullptr, FALSE);
}
static void deleteConfirmed() {
    auto paths = std::move(bannerPaths);
    bannerPaths.clear();
    banner.clear();
    auto from = files::doubleNull(paths);
    SHFILEOPSTRUCTW op{};
    op.hwnd = window;
    op.wFunc = FO_DELETE;
    op.pFrom = from.data();
    op.fFlags = FOF_ALLOWUNDO;
    int result = SHFileOperationW(&op);
    if (result && !op.fAnyOperationsAborted) error(tr::get(tr::FilesDeleteError), result);
    refresh();
}
// What cannot be undone asks in a modal card (filesdialog); moving to the bin keeps the quick status-bar question.
static bool confirm(const std::wstring& title, const std::wstring& text, const std::wstring& yes) {
    filesdialog::Spec spec{title, text, yes, tr::get(tr::Cancel)};
    tooltip.leave();
    menuOpen = true; // the folder watcher waits while the question is open
    bool answer = filesdialog::ask(device, style, window, spec);
    menuOpen = false;
    return answer;
}
static std::wstring selectionSummary() {
    ULONGLONG bytes = 0;
    int count = 0;
    bool folders = false;
    for (int index = -1; (index = ListView_GetNextItem(list, index, LVNI_SELECTED)) != -1;)
        if (index < (int)entries.size()) {
            ++count;
            bytes += entries[index].size;
            folders |= entries[index].directory() && !inBin(); // a folder outside the bin has no size here
        }
    std::wstring text = tr::pick(L"Items: ", L"Объектов: ") + std::to_wstring(count);
    if (!folders) text += L" (" + fileui::size(bytes) + L")";
    return text;
}
// Shift+Del in a folder, Del or "Delete permanently" in the bin.
static void deleteForever() {
    if (!ListView_GetSelectedCount(list)) return;
    std::wstring text = selectionSummary() + L". " + tr::pick(L"They will not go to the Recycle Bin and cannot be restored.",
                                                      L"Они не попадут в корзину, и вернуть их будет нельзя.");
    if (inBin()) text = selectionSummary() + L". " + tr::pick(L"They will be removed from the Recycle Bin for good.",
                                                              L"Они будут удалены из корзины без возможности вернуть.");
    if (!confirm(tr::pick(L"Delete permanently?", L"Удалить навсегда?"), text, tr::pick(L"Delete", L"Удалить"))) return;
    if (inBin()) {
        HRESULT result = recycle::erase(window, selectedItems());
        if (FAILED(result)) error(tr::get(tr::FilesDeleteError), (DWORD)result);
    } else {
        auto from = files::doubleNull(selected());
        SHFILEOPSTRUCTW op{};
        op.hwnd = window;
        op.wFunc = FO_DELETE;
        op.pFrom = from.data();
        op.fFlags = FOF_NOCONFIRMATION; // asked above; no FOF_ALLOWUNDO: past the bin
        int result = SHFileOperationW(&op);
        if (result && !op.fAnyOperationsAborted) error(tr::get(tr::FilesDeleteError), result);
    }
    refresh();
    countBin();
}
static void emptyBin() {
    if (binKnown && !binItems && !(inBin() && !contents.empty())) return;
    std::wstring text = tr::pick(L"Everything in the Recycle Bin", L"Всё содержимое корзины");
    if (binItems)
        text += std::wstring(L" (") + tr::pick(L"items: ", L"объектов: ") + std::to_wstring(binItems) + L", " + fileui::size(binBytes) + L")";
    text += tr::pick(L" will be deleted for good. This cannot be undone.", L" будет удалено навсегда. Это нельзя отменить.");
    if (!confirm(tr::pick(L"Empty the Recycle Bin?", L"Очистить корзину?"), text, tr::pick(L"Empty", L"Очистить"))) return;
    HRESULT result = recycle::empty(window);
    if (FAILED(result) && result != E_UNEXPECTED) error(tr::get(tr::FilesDeleteError), (DWORD)result); // E_UNEXPECTED: already empty
    if (inBin()) refresh();
    countBin();
}
static void restoreSelected() {
    auto names = selectedItems();
    if (names.empty()) return;
    HRESULT result = recycle::restore(window, names);
    if (FAILED(result)) error(tr::pick(L"Could not restore", L"Не удалось восстановить"), (DWORD)result);
    refresh();
    countBin();
}
