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
static void verify(bool ok, const char* label) {
    ++uiChecks;
    std::cout << (ok ? "PASS " : "FAIL ") << label << std::endl;
    if (!ok) {
        if (uiBrowser) PostMessageW(uiBrowser, WM_CLOSE, 0, 0);
        if (uiThread) WaitForSingleObject(uiThread, 5000);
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
    auto desktopName = L"Shellarchy.Files.UiTest." + std::to_wstring(GetCurrentProcessId());
    uiDesktop = CreateDesktopW(desktopName.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    verify(uiDesktop && SetThreadDesktop(uiDesktop), "Files UI tests isolated from interactive desktop");
    uiThread = CreateThread(nullptr, 0, openUi, nullptr, 0, nullptr);
    verify(uiThread != nullptr, "real Files UI thread started");
    verify(eventually([] {
               uiBrowser = FindWindowW(L"Shellarchy.Files", nullptr);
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
        verify(eventually([&] { return (UINT_PTR)GetPropW(uiBrowser, L"Shellarchy.Files.Preview") == (UINT_PTR)expected; }),
               "asynchronous preview completed with expected type");
    };
    for (int scale : {96, 144, 192, 120}) {
        for (int logicalWidth : {1320, 860}) {
            RECT bounds{0, 0, MulDiv(logicalWidth, scale, 96), MulDiv(820, scale, 96)};
            SendMessageW(uiBrowser, WM_DPICHANGED, MAKEWPARAM(scale, scale), (LPARAM)&bounds);
            verify((UINT_PTR)GetPropW(uiBrowser, L"Shellarchy.Files.Dpi") == (UINT_PTR)scale, "Files accepts DPI transition");
            for (int command : {ViewGrid, ViewList}) {
                SendMessageW(uiBrowser, WM_COMMAND, command, 0);
                auto control = GetDlgItem(uiBrowser, 11);
                RECT client{}, childBounds{}, row{};
                GetClientRect(uiBrowser, &client); GetWindowRect(control, &childBounds);
                MapWindowPoints(nullptr, uiBrowser, (POINT*)&childBounds, 2);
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
    verify(RemoveDirectoryW(root.c_str()), "Files UI fixture directory removed");
    std::cout << uiChecks << " Files UI/preview/DPI checks passed on isolated desktop" << std::endl;
    return 0;
}
