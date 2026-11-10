#define wWinMain filesUiEntry
#include "suite_lock.hpp"
#include "../src/files.cpp"
#undef wWinMain
#include <iostream>
#include <functional>

static int uiChecks = 0;
static HDESK uiDesktop = nullptr;
static HANDLE uiThread = nullptr;
static HWND uiBrowser = nullptr;
static std::wstring uiFixture;
static std::function<void()> uiCleanup; // runs on a failed check too (the recycle bin is the user's real one)
static void verify(bool ok, const char* label) {
    ++uiChecks;
    std::cout << (ok ? "PASS " : "FAIL ") << label << std::endl;
    if (!ok) {
        if (uiBrowser) PostMessageW(uiBrowser, WM_CLOSE, 0, 0);
        if (uiThread) WaitForSingleObject(uiThread, 5000);
        if (uiCleanup) uiCleanup();
        std::exit(1);
    }
}
static bool eventually(std::function<bool()> predicate) {
    auto deadline = GetTickCount64() + 10000;
    do {
        if (predicate()) return true;
        Sleep(20);
    } while (GetTickCount64() < deadline);
    return false;
}
static DWORD WINAPI openUi(void*) {
    if (!SetThreadDesktop(uiDesktop)) return 3;
    return runFiles(GetModuleHandleW(nullptr), uiFixture);
}
static bool writeFixture(const std::wstring& path, const void* bytes, DWORD length) {
    auto file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD count = 0;
    bool ok = WriteFile(file, bytes, length, &count, nullptr) && count == length;
    CloseHandle(file);
    return ok;
}
int wmain() {
    SuiteLock suiteLock; // one system-touching test run at a time (suite_lock.hpp)
    verify(filepreview::decodeText({239, 187, 191, 208, 175}, false).text == L"Я", "UTF-8 BOM preview decoded");
    verify(filepreview::decodeText({255, 254, 47, 4}, false).text == L"Я", "UTF-16 LE preview decoded");
    verify(filepreview::decodeText({254, 255, 4, 47}, false).text == L"Я", "UTF-16 BE preview decoded");
    verify(filepreview::decodeText({195, 40}, false).kind == filepreview::Kind::Unavailable, "invalid UTF-8 rejected");
    verify(filepreview::decodeText({97, 226, 130}, true).text == L"a", "UTF-8 truncation keeps complete characters");
    verify(filepreview::decodeText({255, 254, 0, 216}, true).text.empty(), "UTF-16 truncation drops incomplete surrogate");
    verify(filepreview::decodeText({97, 0, 98}, false).kind == filepreview::Kind::Unsupported, "binary NUL rejected as text");
    wchar_t temporary[MAX_PATH]{}, reserved[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temporary);
    verify(GetTempFileNameW(temporary, L"AFU", 0, reserved) != 0, "Files UI fixture path reserved");
    verify(DeleteFileW(reserved) && CreateDirectoryW(reserved, nullptr), "Files UI fixture directory created");
    std::wstring root = reserved;
    const char text[] = "Preview: UTF-8 text\r\nSecond line\r\n";
    verify(writeFixture(root + L"\\text.txt", text, sizeof(text) - 1), "text preview fixture written");
    std::vector<BYTE> longText(40000, 'a');
    verify(writeFixture(root + L"\\long.txt", longText.data(), (DWORD)longText.size()), "bounded text fixture written");
    const BYTE invalid[] = {0, 1, 2, 3, 255};
    verify(writeFixture(root + L"\\binary.txt", invalid, sizeof(invalid)), "binary masquerading as text fixture written");
    verify(writeFixture(root + L"\\unsupported.pdf", text, sizeof(text) - 1), "unsupported format fixture written");
    BITMAPFILEHEADER fileHeader{};
    fileHeader.bfType = 0x4D42;
    fileHeader.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    fileHeader.bfSize = fileHeader.bfOffBits + 16;
    BITMAPINFOHEADER bitmapHeader{};
    bitmapHeader.biSize = sizeof(bitmapHeader);
    bitmapHeader.biWidth = bitmapHeader.biHeight = 2;
    bitmapHeader.biPlanes = 1; bitmapHeader.biBitCount = 32; bitmapHeader.biSizeImage = 16;
    std::vector<BYTE> bitmap(fileHeader.bfSize, 255);
    memcpy(bitmap.data(), &fileHeader, sizeof(fileHeader));
    memcpy(bitmap.data() + sizeof(fileHeader), &bitmapHeader, sizeof(bitmapHeader));
    verify(writeFixture(root + L"\\image.bmp", bitmap.data(), (DWORD)bitmap.size()), "bitmap preview fixture written");
    for (int index = 0; index < 40; ++index)
        verify(writeFixture(root + L"\\item-" + std::to_wstring(index) + L".txt", text, sizeof(text) - 1),
               "grid scrolling fixture written");
    uiFixture = root;
    auto originalDesktop = GetThreadDesktop(GetCurrentThreadId());
    auto desktopName = L"NotNow.Files.UiTest." + std::to_wstring(GetCurrentProcessId());
    uiDesktop = CreateDesktopW(desktopName.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    verify(uiDesktop && SetThreadDesktop(uiDesktop), "Files UI tests isolated from interactive desktop");
    uiThread = CreateThread(nullptr, 0, openUi, nullptr, 0, nullptr);
    verify(uiThread != nullptr, "real Files UI thread started");
    verify(eventually([] {
               uiBrowser = FindWindowW(L"NotNow.Files", nullptr);
               return uiBrowser && SendMessageW(GetDlgItem(uiBrowser, 11), LVM_GETITEMCOUNT, 0, 0) == 45;
           }), "real Files UI populated isolated fixture");
    auto selectFile = [&](const wchar_t* name, filepreview::Kind expected) {
        LVFINDINFOW query{};
        query.flags = LVFI_STRING;
        query.psz = name;
        auto control = GetDlgItem(uiBrowser, 11);
        int index = ListView_FindItem(control, -1, &query);
        verify(index >= 0, "preview entry located through native list semantics");
        ListView_SetItemState(control, -1, 0, LVIS_SELECTED);
        ListView_SetItemState(control, index, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        verify(eventually([&] { return (UINT_PTR)GetPropW(uiBrowser, L"NotNow.Files.Preview") == (UINT_PTR)expected; }),
               "asynchronous preview completed with expected type");
    };
    for (int scale : {96, 144, 192, 120}) {
        for (int logicalWidth : {1320, 860}) {
            RECT bounds{0, 0, MulDiv(logicalWidth, scale, 96), MulDiv(820, scale, 96)};
            SendMessageW(uiBrowser, WM_DPICHANGED, MAKEWPARAM(scale, scale), (LPARAM)&bounds);
            verify((UINT_PTR)GetPropW(uiBrowser, L"NotNow.Files.Dpi") == (UINT_PTR)scale, "Files accepts DPI transition");
            for (int command : {ViewGrid, ViewList}) {
                SendMessageW(uiBrowser, WM_COMMAND, command, 0);
                auto control = GetDlgItem(uiBrowser, 11);
                RECT client{}, childBounds{}, row{};
                GetClientRect(uiBrowser, &client); GetWindowRect(control, &childBounds);
                MapWindowPoints(nullptr, uiBrowser, (POINT*)&childBounds, 2);
                { // the list is wider than what shows: the native scrollbar lies in a strip cut off by the window region
                    HRGN shown = CreateRectRgn(0, 0, 0, 0);
                    RECT cut{};
                    if (GetWindowRgn(control, shown) != ERROR && GetRgnBox(shown, &cut)) childBounds.right = childBounds.left + cut.right;
                    DeleteObject(shown);
                }
                verify(childBounds.left >= 0 && childBounds.right <= client.right && childBounds.bottom <= client.bottom,
                       "list/grid stays inside client bounds at each DPI and width");
                verify(ListView_GetItemRect(control, 0, &row, LVIR_BOUNDS) != FALSE && row.bottom > row.top,
                       "list/grid native item geometry remains available after DPI transition");
                if (command == ViewList)
                    verify(row.bottom - row.top == MulDiv(38, scale, 96), "list row height scales exactly once per DPI");
                else {
                    ListView_EnsureVisible(control, 44, FALSE);
                    verify(ListView_GetItemRect(control, 44, &row, LVIR_BOUNDS), "grid scrolls to final item after resize");
                    RECT viewport{};
                    GetClientRect(control, &viewport);
                    verify(row.top < viewport.bottom && row.bottom > 0, "final grid item is inside scrolled viewport");
                }
                SendMessageW(uiBrowser, WM_PAINT, 0, 0);
                SendMessageW(control, WM_PAINT, 0, 0);
            }
        }
    }
    { // rubber band: a press on empty space below the items drags a rectangle, the items it touches get selected
        RECT tall{0, 0, 1320, 2300};
        SendMessageW(uiBrowser, WM_DPICHANGED, MAKEWPARAM(96, 96), (LPARAM)&tall);
        auto sweep = [&](POINT from, POINT to) {
            auto control = GetDlgItem(uiBrowser, 11);
            ListView_SetItemState(control, -1, 0, LVIS_SELECTED);
            SendMessageW(control, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(from.x, from.y));
            SendMessageW(control, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM((from.x + to.x) / 2, (from.y + to.y) / 2));
            SendMessageW(control, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(to.x, to.y));
            int live = ListView_GetSelectedCount(control); // selected while the button is still down
            SendMessageW(control, WM_LBUTTONUP, 0, MAKELPARAM(to.x, to.y));
            return (UINT)live == ListView_GetSelectedCount(control) ? live : -1;
        };
        for (int command : {ViewList, ViewGrid}) {
            SendMessageW(uiBrowser, WM_COMMAND, command, 0);
            auto control = GetDlgItem(uiBrowser, 11);
            RECT last{}, other{}, view{};
            GetClientRect(control, &view);
            ListView_EnsureVisible(control, 0, FALSE);
            verify(ListView_GetItemRect(control, 44, &last, LVIR_BOUNDS) && last.bottom + 40 < view.bottom, "tall window leaves empty space below the last item");
            if (command == ViewList) {
                verify(ListView_GetItemRect(control, 40, &other, LVIR_BOUNDS), "list row 40 located");
                int picked = sweep({300, last.bottom + 20}, {300, (other.top + other.bottom) / 2});
                verify(picked == 5 && (ListView_GetItemState(control, 40, LVIS_SELECTED) & LVIS_SELECTED) && !(ListView_GetItemState(control, 39, LVIS_SELECTED) & LVIS_SELECTED),
                       "list: dragging a rectangle from empty space selects exactly the rows it touches");
            } else {
                verify(ListView_GetItemRect(control, 0, &other, LVIR_BOUNDS), "grid tile 0 located");
                int picked = sweep({view.right - 60, last.bottom + 40}, {(other.left + other.right) / 2, (other.top + other.bottom) / 2});
                verify(picked == 45, "grid: dragging a rectangle from empty space selects the tiles it touches");
            }
            ListView_SetItemState(control, -1, 0, LVIS_SELECTED);
        }
    }
    RECT previewSize{0, 0, 1980, 1230};
    SendMessageW(uiBrowser, WM_DPICHANGED, MAKEWPARAM(144, 144), (LPARAM)&previewSize);
    selectFile(L"text.txt", filepreview::Kind::Text);
    SendMessageW(uiBrowser, WM_PAINT, 0, 0);
    verify(preview.text.find(L"Second line") != std::wstring::npos, "text content reaches preview, not just metadata");
    selectFile(L"long.txt", filepreview::Kind::Text);
    verify(previewWorker.take().kind == filepreview::Kind::None, "completed preview result consumed only once");
    verify(preview.truncated && preview.text.size() <= 32768, "large text preview is bounded and marked truncated");
    selectFile(L"image.bmp", filepreview::Kind::Image);
    SendMessageW(uiBrowser, WM_PAINT, 0, 0);
    verify(preview.width == 2 && preview.height == 2 && preview.pixels.size() == 16, "WIC image pixels reach preview");
    selectFile(L"unsupported.pdf", filepreview::Kind::Unsupported);
    selectFile(L"binary.txt", filepreview::Kind::Unavailable);
    SendMessageW(uiBrowser, WM_COMMAND, ViewGrid, 0);
    SendMessageW(uiBrowser, WM_COMMAND, SelectAll, 0);
    verify(ListView_GetSelectedCount(GetDlgItem(uiBrowser, 11)) == 45, "grid preserves native multi-selection semantics");

    // Background listing and the folder watcher.
    SendMessageW(uiBrowser, WM_COMMAND, ViewList, 0);
    auto control = GetDlgItem(uiBrowser, 11);
    auto count = [&] { return (int)SendMessageW(control, LVM_GETITEMCOUNT, 0, 0); };
    auto settled = [&] {
        SendMessageW(uiBrowser, WM_NULL, 0, 0);
        return !GetPropW(uiBrowser, L"NotNow.Files.Loading");
    };
    auto itemName = [&](int index) {
        wchar_t name[MAX_PATH]{};
        ListView_GetItemText(control, index, 0, name, MAX_PATH);
        return std::wstring(name);
    };
    auto selectOnly = [&](const wchar_t* name) {
        LVFINDINFOW query{};
        query.flags = LVFI_STRING;
        query.psz = name;
        int index = ListView_FindItem(control, -1, &query);
        ListView_SetItemState(control, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
        if (index >= 0) ListView_SetItemState(control, index, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        return index;
    };
    std::vector<std::wstring> made;
    auto make = [&](const wchar_t* name) {
        made.push_back(root + L"\\" + name);
        return writeFixture(made.back(), text, sizeof(text) - 1);
    };
    verify(make(L"fresh.txt"), "file created outside Files");
    verify(eventually([&] { return settled() && count() == 46; }), "a file created outside appears without F5");
    verify(DeleteFileW(made.back().c_str()), "file deleted outside Files");
    made.pop_back();
    verify(eventually([&] { return settled() && count() == 45; }), "a file deleted outside disappears without F5");

    int selectedIndex = selectOnly(L"item-30.txt");
    ListView_EnsureVisible(control, 44, FALSE);
    ListView_EnsureVisible(control, selectedIndex, FALSE);
    int topBefore = ListView_GetTopIndex(control);
    verify(selectedIndex >= 0 && topBefore > 0, "selection and scroll position prepared");
    verify(make(L"aaa.txt"), "item sorted above the selection created outside");
    verify(eventually([&] { return settled() && count() == 46; }), "watched folder re-read after outside change");
    int selectedAfter = ListView_GetNextItem(control, -1, LVNI_SELECTED);
    verify(ListView_GetSelectedCount(control) == 1 && itemName(selectedAfter) == L"item-30.txt",
           "outside change keeps the selection by name");
    verify(std::abs(ListView_GetTopIndex(control) - topBefore) <= 1, "outside change keeps the scroll position");

    selectOnly(L"text.txt");
    SendMessageW(uiBrowser, WM_COMMAND, Rename, 0);
    verify(IsWindow(ListView_GetEditControl(control)), "inline rename editor open");
    verify(make(L"bbb.txt"), "file created while renaming");
    Sleep(800);
    verify(IsWindow(ListView_GetEditControl(control)) && count() == 46, "outside change waits for the open name editor");
    ListView_EditLabel(control, -1); // -1 cancels the edit (LVM_CANCELEDITLABEL needs comctl32 v6)
    verify(eventually([&] { return settled() && count() == 47; }), "postponed re-read runs once the editor closes");

    verify(make(L"secret.txt") && SetFileAttributesW(made.back().c_str(), FILE_ATTRIBUTE_HIDDEN), "hidden file created");
    Sleep(800);
    verify(settled() && count() == 47, "hidden file stays out of the list");
    selectOnly(L"item-7.txt");
    SendMessageW(uiBrowser, WM_COMMAND, ShowHidden, 0);
    verify(eventually([&] { return settled() && count() == 48; }) && GetPropW(uiBrowser, L"NotNow.Files.Hidden"),
           "Ctrl+H command shows hidden files");
    verify(itemName(ListView_GetNextItem(control, -1, LVNI_SELECTED)) == L"item-7.txt", "Ctrl+H keeps the selection");
    SendMessageW(uiBrowser, WM_COMMAND, ShowHidden, 0);
    verify(eventually([&] { return settled() && count() == 47; }), "Ctrl+H again hides them");

    // Quick navigation: every request moves the history at once, superseded listings are dropped.
    auto sub = root + L"\\sub";
    verify(CreateDirectoryW(sub.c_str(), nullptr) != 0, "subfolder created");
    verify(eventually([&] { return settled() && count() == 48; }), "new subfolder listed");
    SendMessageW(address, WM_SETTEXT, 0, (LPARAM)sub.c_str());
    PostMessageW(address, WM_KEYDOWN, VK_RETURN, 0);
    verify(eventually([&] { return settled() && count() == 0 && title(address) == sub; }), "navigated into subfolder");
    for (int round = 0; round < 20; ++round) SendMessageW(uiBrowser, WM_COMMAND, round % 2 ? Forward : Back, 0);
    verify(eventually([&] { return settled() && count() == 0; }) && title(address) == sub && tabs[activeTab].back.size() == 1 &&
               tabs[activeTab].back[0] == root && tabs[activeTab].forward.empty() && directory == sub,
           "20 quick Back/Forward clicks end in the right folder with an intact history");
    SendMessageW(uiBrowser, WM_COMMAND, Up, 0);
    SendMessageW(uiBrowser, WM_COMMAND, Up, 0);
    auto parent = files::fullPath(root + L"\\..");
    verify(title(address) == parent, "two quick Up clicks climb two levels");
    SendMessageW(uiBrowser, WM_COMMAND, Back, 0);
    SendMessageW(uiBrowser, WM_COMMAND, Back, 0);
    verify(eventually([&] { return settled() && directory == sub; }) && count() == 0 && tabs[activeTab].forward.size() == 2,
           "two quick Back clicks return through both steps");
    auto stale = new files::ListJob;
    stale->path = root;
    stale->ok = true;
    stale->generation = files::listGeneration.load() - 1;
    PostMessageW(uiBrowser, ListReady, 0, (LPARAM)stale);
    Sleep(200);
    verify(settled() && directory == sub && count() == 0, "a superseded listing result is ignored");
    SendMessageW(address, WM_SETTEXT, 0, (LPARAM)(root + L"\\missing-folder").c_str());
    PostMessageW(address, WM_KEYDOWN, VK_RETURN, 0);
    verify(eventually([&] { return settled() && title(address) == sub; }) && directory == sub && tabs[activeTab].path == sub &&
               tabs[activeTab].back.size() == 1,
           "a failed navigation restores the address and history");

    // The shown folder is deleted outside: the watcher lets it go and Files climbs to the parent.
    verify(RemoveDirectoryW(sub.c_str()) != 0, "watched folder can be deleted outside Files");
    verify(eventually([&] { return settled() && directory == root && count() == 47; }), "deleted folder: Files moves to its parent");
    verify(eventually([&] { return GetFileAttributesW(sub.c_str()) == INVALID_FILE_ATTRIBUTES; }),
           "the watcher does not keep the deleted folder alive");

    // The recycle bin inside Files and the modal question. Only this test's own file goes through the real bin;
    // "Empty" is only ever cancelled.
    auto binName = L"aui-bin-" + std::to_wstring(GetCurrentProcessId()) + L".txt";
    auto binFile = root + L"\\" + binName;
    auto toBin = [&] {
        auto from = files::doubleNull({binFile});
        SHFILEOPSTRUCTW operation{};
        operation.wFunc = FO_DELETE;
        operation.pFrom = from.data();
        operation.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
        return SHFileOperationW(&operation) == 0 && GetFileAttributesW(binFile.c_str()) == INVALID_FILE_ATTRIBUTES;
    };
    auto binIndex = [&] {
        for (size_t index = 0; index < entries.size(); ++index)
            if (entries[index].name.rfind(L"aui-bin-" + std::to_wstring(GetCurrentProcessId()), 0) == 0 &&
                samePath(entries[index].origin, root))
                return (int)index;
        return -1;
    };
    auto dialog = [&] { return FindWindowW(L"NotNow.FilesDialog", nullptr); };
    uiCleanup = [root, binFile] { // whatever happened: this test's file leaves the user's bin
        HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        std::vector<files::Entry> inside;
        DWORD code = 0;
        recycle::Items ours;
        if (recycle::list(inside, code))
            for (auto& entry : inside)
                if (entry.name.rfind(L"aui-bin-", 0) == 0 && !_wcsicmp(entry.origin.c_str(), root.c_str())) ours.push_back(entry.item);
        if (!ours.empty()) recycle::erase(nullptr, ours);
        DeleteFileW(binFile.c_str());
        if (SUCCEEDED(com)) CoUninitialize();
    };
    verify(writeFixture(binFile, text, sizeof(text) - 1) && toBin(), "test file moved to the recycle bin");
    SendMessageW(uiBrowser, WM_COMMAND, RecycleView, 0);
    verify(eventually([&] { return settled() && inBin() && binIndex() >= 0; }), "Files shows the recycle bin with the deleted file");
    verify(entries[binIndex()].name == binName, "bin shows the full name with its extension");
    verify(title(address) == recycle::Location && entries[binIndex()].deleted.dwHighDateTime != 0,
           "bin entry knows where it came from and when it was deleted");
    ListView_SetItemState(control, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_SetItemState(control, binIndex(), LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    SendMessageW(uiBrowser, WM_COMMAND, Restore, 0);
    verify(eventually([&] { return GetFileAttributesW(binFile.c_str()) != INVALID_FILE_ATTRIBUTES; }),
           "Restore puts the file back where it was deleted from");
    verify(eventually([&] { return settled() && binIndex() < 0; }), "restored file leaves the bin view");

    verify(toBin(), "test file deleted again");
    verify(eventually([&] { return settled() && binIndex() >= 0; }), "the bin view follows deletions made outside Files");
    ListView_SetItemState(control, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_SetItemState(control, binIndex(), LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    PostMessageW(uiBrowser, WM_COMMAND, DeleteForever, 0);
    verify(eventually([&] { return dialog() != nullptr; }) && !IsWindowEnabled(uiBrowser),
           "Delete permanently asks in a modal card and blocks the window");
    PostMessageW(dialog(), WM_COMMAND, IDCANCEL, 0);
    verify(eventually([&] { return dialog() == nullptr; }) && IsWindowEnabled(uiBrowser) && settled() && binIndex() >= 0,
           "Cancel keeps the item in the bin");
    PostMessageW(uiBrowser, WM_COMMAND, DeleteForever, 0);
    verify(eventually([&] { return dialog() != nullptr; }), "modal question opens again");
    PostMessageW(dialog(), WM_COMMAND, IDOK, 0);
    verify(eventually([&] { return dialog() == nullptr && settled() && binIndex() < 0; }) &&
               GetFileAttributesW(binFile.c_str()) == INVALID_FILE_ATTRIBUTES,
           "Delete permanently removes the item from the bin");
    PostMessageW(uiBrowser, WM_COMMAND, EmptyBin, 0);
    if (binKnown && binItems) { // with an empty bin there is nothing to ask
        verify(eventually([&] { return dialog() != nullptr; }), "Empty bin asks first");
        PostMessageW(dialog(), WM_COMMAND, IDCANCEL, 0);
        verify(eventually([&] { return dialog() == nullptr; }) && IsWindowEnabled(uiBrowser), "Empty bin cancelled");
    }

    SendMessageW(uiBrowser, WM_COMMAND, Back, 0);
    verify(eventually([&] { return settled() && directory == root && GetPropW(uiBrowser, L"NotNow.Files.Watching"); }), "Back leaves the bin");
    verify(make(L"forever.txt"), "file for Shift+Del created");
    verify(eventually([&] { return settled() && selectOnly(L"forever.txt") >= 0; }), "file for Shift+Del listed");
    PostMessageW(uiBrowser, WM_COMMAND, DeleteForever, 0);
    verify(eventually([&] { return dialog() != nullptr; }), "Shift+Del asks in the modal card");
    PostMessageW(dialog(), WM_COMMAND, IDOK, 0);
    verify(eventually([&] { return GetFileAttributesW(made.back().c_str()) == INVALID_FILE_ATTRIBUTES; }),
           "Shift+Del deletes past the bin");
    uiCleanup = nullptr; // the bin part passed: nothing of ours is left in it
    PostMessageW(uiBrowser, WM_CLOSE, 0, 0);
    verify(WaitForSingleObject(uiThread, 10000) == WAIT_OBJECT_0, "Files preview worker shuts down with UI");
    DWORD code = 1;
    GetExitCodeThread(uiThread, &code);
    verify(code == 0, "Files UI exits cleanly");
    CloseHandle(uiThread); uiThread = nullptr; uiBrowser = nullptr;
    SetThreadDesktop(originalDesktop); CloseDesktop(uiDesktop);
    for (auto name : {L"text.txt", L"long.txt", L"binary.txt", L"unsupported.pdf", L"image.bmp"})
        verify(DeleteFileW((root + L"\\" + name).c_str()), "preview fixture removed");
    for (int index = 0; index < 40; ++index) DeleteFileW((root + L"\\item-" + std::to_wstring(index) + L".txt").c_str());
    for (auto& path : made) {
        SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
        DeleteFileW(path.c_str());
    }
    verify(RemoveDirectoryW(root.c_str()), "Files UI fixture directory removed");
    std::cout << uiChecks << " Files UI/preview/DPI checks passed on isolated desktop" << std::endl;
    return 0;
}
