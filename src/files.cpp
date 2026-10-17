#include "files_model.hpp"
#include <commctrl.h>
#include <cstring>
static HWND window, address, list, status;
static Theme theme;
static std::wstring directory, configPath;
static std::vector<files::Entry> entries;
static std::vector<std::wstring> history;
static bool hidden = false;
static int dpi = 96;
static std::vector<HWND> toolbar;
enum {
    Address = 10,
    List = 11,
    Back = 100,
    Up,
    Refresh,
    Copy,
    Cut,
    Paste,
    NewFolder,
    Rename,
    Delete,
    ShowHidden,
    Open,
    SelectAll
};
static int px(int n) {
    return MulDiv(n, dpi, 96);
}
static void error(const wchar_t* action, DWORD code = GetLastError()) {
    wchar_t* description = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                   code, 0, (wchar_t*)&description, 0, nullptr);
    auto message = std::wstring(action) + L"\n" + (description ? description : L"Операция не выполнена");
    if (description) LocalFree(description);
    MessageBoxW(window, message.c_str(), L"AetherUI Files", MB_ICONERROR);
}
static std::vector<std::wstring> selected() {
    std::vector<std::wstring> paths;
    int index = -1;
    while ((index = ListView_GetNextItem(list, index, LVNI_SELECTED)) != -1)
        if (index < (int)entries.size()) paths.push_back(directory + L"\\" + entries[index].name);
    return paths;
}
static bool navigate(std::wstring path, bool remember = true) {
    path = files::fullPath(path);
    DWORD code = 0;
    std::vector<files::Entry> next;
    if (path.empty() || !files::list(path, hidden, next, code)) {
        error(L"Не удалось открыть папку", code);
        return false;
    }
    if (remember && !directory.empty() && directory != path) history.push_back(directory);
    directory = path;
    entries = std::move(next);
    SetWindowTextW(address, directory.c_str());
    SetWindowTextW(window, (L"AetherUI Files — " + directory).c_str());
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(list);
    for (size_t i = 0; i < entries.size(); ++i) {
        auto& e = entries[i];
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = (int)i;
        item.pszText = (LPWSTR)e.name.c_str();
        ListView_InsertItem(list, &item);
        ListView_SetItemText(list, (int)i, 1, (LPWSTR)(e.directory() ? L"Папка" : L"Файл"));
        auto size = e.directory() ? L"" : std::to_wstring(e.size);
        ListView_SetItemText(list, (int)i, 2, (LPWSTR)size.c_str());
        FILETIME local;
        FileTimeToLocalFileTime(&e.modified, &local);
        SYSTEMTIME time;
        FileTimeToSystemTime(&local, &time);
        wchar_t date[64];
        swprintf(date, 64, L"%02d.%02d.%04d %02d:%02d", time.wDay, time.wMonth, time.wYear, time.wHour, time.wMinute);
        ListView_SetItemText(list, (int)i, 3, date);
    }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    SetWindowTextW(status, (std::to_wstring(entries.size()) + L" элементов").c_str());
    return true;
}
static void openSelected() {
    int i = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    if (i < 0 || i >= (int)entries.size()) return;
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
        error(L"Буфер обмена занят");
        return;
    }
    EmptyClipboard();
    if (!SetClipboardData(CF_HDROP, drop)) GlobalFree(drop);
    if (!SetClipboardData(RegisterClipboardFormatW(L"Preferred DropEffect"), effect)) GlobalFree(effect);
    CloseClipboard();
}
static void paste() {
    if (!OpenClipboard(window)) {
        error(L"Буфер обмена занят");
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
    if (result.code && !result.cancelled) error(L"Не удалось вставить файлы", result.code);
    navigate(directory, false);
    if (move && result.success() && clipboardSequence == GetClipboardSequenceNumber() && OpenClipboard(window)) {
        if (clipboardSequence == GetClipboardSequenceNumber()) EmptyClipboard();
        CloseClipboard();
    }
}
static void removeSelected() {
    auto paths = selected();
    if (paths.empty()) return;
    if (MessageBoxW(window,
                    (L"Переместить в корзину выбранные элементы: " + std::to_wstring(paths.size()) + L"?").c_str(),
                    L"AetherUI Files", MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES)
        return;
    auto from = files::doubleNull(paths);
    SHFILEOPSTRUCTW op{};
    op.hwnd = window;
    op.wFunc = FO_DELETE;
    op.pFrom = from.data();
    op.fFlags = FOF_ALLOWUNDO;
    int result = SHFileOperationW(&op);
    if (result && !op.fAnyOperationsAborted) error(L"Не удалось удалить файлы", result);
    navigate(directory, false);
}
static void action(int command) {
    if (command == Back && !history.empty()) {
        auto path = history.back();
        history.pop_back();
        navigate(path, false);
    }
    if (command == Up) {
        auto path = directory;
        while (path.size() > 3 && (path.back() == L'\\' || path.back() == L'/')) path.pop_back();
        auto slash = path.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            path.resize(slash == 2 ? 3 : slash);
            navigate(path);
        }
    }
    if (command == Refresh) navigate(directory, false);
    if (command == ShowHidden) {
        hidden = !hidden;
        navigate(directory, false);
    }
    if (command == Open) openSelected();
    if (command == Copy) copy(false);
    if (command == Cut) copy(true);
    if (command == Paste) paste();
    if (command == Delete) removeSelected();
    if (command == Rename) {
        int i = ListView_GetNextItem(list, -1, LVNI_SELECTED);
        if (i >= 0) {
            SetFocus(list);
            ListView_EditLabel(list, i);
        }
    }
    if (command == SelectAll) ListView_SetItemState(list, -1, LVIS_SELECTED, LVIS_SELECTED);
    if (command == NewFolder) {
        for (int i = 1; i <= 100; ++i) {
            auto name = L"Новая папка" + std::wstring(i == 1 ? L"" : L" (" + std::to_wstring(i) + L")");
            DWORD code = 0;
            if (files::createFolder(directory, name, code)) {
                navigate(directory, false);
                for (size_t j = 0; j < entries.size(); ++j)
                    if (entries[j].name == name) {
                        ListView_SetItemState(list, (int)j, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                        ListView_EditLabel(list, (int)j);
                    }
                break;
            }
            if (code != ERROR_ALREADY_EXISTS) {
                error(L"Не удалось создать папку", code);
                break;
            }
            if (i == 100) error(L"Не удалось выбрать свободное имя папки", ERROR_ALREADY_EXISTS);
        }
    }
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    switch (m) {
        case WM_SIZE: {
            int width = LOWORD(b), height = HIWORD(b);
            int columns = std::max(1, (width - px(24)) / px(86));
            int rows = ((int)toolbar.size() + columns - 1) / columns;
            for (size_t i = 0; i < toolbar.size(); ++i)
                MoveWindow(toolbar[i], px(12) + (int)(i % columns) * px(86), px(10) + (int)(i / columns) * px(36),
                           px(82), px(28), TRUE);
            int addressTop = px(12) + rows * px(36), listTop = addressTop + px(38);
            MoveWindow(address, px(12), addressTop, std::max(1, width - px(24)), px(28), TRUE);
            MoveWindow(list, px(12), listTop, std::max(1, width - px(24)), std::max(1, height - listTop - px(36)),
                       TRUE);
            MoveWindow(status, px(12), height - px(29), std::max(1, width - px(24)), px(22), TRUE);
            return 0;
        }
        case WM_GETMINMAXINFO: {
            auto limits = (MINMAXINFO*)b;
            limits->ptMinTrackSize = {px(430), px(320)};
            return 0;
        }
        case WM_DPICHANGED: {
            dpi = HIWORD(a);
            theme.free();
            theme.init(configPath.c_str(), dpi);
            EnumChildWindows(
                w,
                [](HWND c, LPARAM) -> BOOL {
                    SendMessageW(c, WM_SETFONT, (WPARAM)theme.font, TRUE);
                    return TRUE;
                },
                0);
            auto r = (RECT*)b;
            SetWindowPos(w, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_COMMAND: action(LOWORD(a)); return 0;
        case WM_NOTIFY: {
            auto info = (NMHDR*)b;
            if (info->hwndFrom != list) break;
            if (info->code == NM_DBLCLK) {
                openSelected();
                return 0;
            }
            if (info->code == LVN_ENDLABELEDITW) {
                auto change = (NMLVDISPINFOW*)b;
                if (!change->item.pszText || change->item.iItem < 0 || change->item.iItem >= (int)entries.size())
                    return FALSE;
                std::wstring name = change->item.pszText;
                if (!files::validLeaf(name)) {
                    error(L"Недопустимое имя", ERROR_INVALID_NAME);
                    return FALSE;
                }
                DWORD code = 0;
                if (!files::rename(directory, entries[change->item.iItem].name, name, code)) {
                    error(L"Не удалось переименовать", code);
                    return FALSE;
                }
                PostMessageW(w, WM_COMMAND, Refresh, 0);
                return TRUE;
            }
            if (info->code == LVN_KEYDOWN) {
                auto key = (NMLVKEYDOWN*)b;
                if (key->wVKey == VK_RETURN) openSelected();
                if (key->wVKey == VK_DELETE) removeSelected();
                return 0;
            }
            break;
        }
        case WM_CONTEXTMENU:
            if ((HWND)a == list) {
                auto menu = CreatePopupMenu();
                for (auto item : {std::pair<int, const wchar_t*>{Open, L"Открыть"},
                                  {Copy, L"Копировать"},
                                  {Cut, L"Вырезать"},
                                  {Paste, L"Вставить"},
                                  {Rename, L"Переименовать"},
                                  {Delete, L"В корзину"},
                                  {NewFolder, L"Новая папка"},
                                  {ShowHidden, L"Скрытые файлы"}})
                    AppendMenuW(menu, MF_STRING, item.first, item.second);
                POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
                if (p.x == -1) GetCursorPos(&p);
                int result = TrackPopupMenu(menu, TPM_RETURNCMD, p.x, p.y, 0, w, nullptr);
                DestroyMenu(menu);
                if (result) action(result);
                return 0;
            }
            break;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT:
            SetTextColor((HDC)a, theme.fg);
            SetBkColor((HDC)a, theme.bg);
            return (LRESULT)theme.brush;
        case WM_ERASEBKGND: {
            RECT r;
            GetClientRect(w, &r);
            FillRect((HDC)a, &r, theme.brush);
            return 1;
        }
        case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t executable[32768];
    GetModuleFileNameW(nullptr, executable, 32768);
    configPath = executable;
    configPath.resize(configPath.find_last_of(L"\\/"));
    configPath += L"\\aetherui.ini";
    wchar_t profile[32768]{};
    GetEnvironmentVariableW(L"USERPROFILE", profile, 32768);
    std::wstring initial = profile;
    int argc = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (args) {
        for (int i = 1; i < argc; ++i) {
            if (!wcscmp(args[i], L"--config") && i + 1 < argc)
                configPath = args[++i];
            else
                initial = args[i];
        }
        LocalFree(args);
    }
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&controls);
    theme.init(configPath.c_str());
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"AetherUI.Files";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    dpi = GetDpiForSystem();
    MONITORINFO mi{sizeof(mi)};
    POINT mouse;
    GetCursorPos(&mouse);
    GetMonitorInfoW(MonitorFromPoint(mouse, MONITOR_DEFAULTTONEAREST), &mi);
    window = CreateWindowExW(0, wc.lpszClassName, L"AetherUI Files", WS_OVERLAPPEDWINDOW, mi.rcWork.left + 12,
                             mi.rcWork.top + 12, std::min<int>(px(1100), mi.rcWork.right - mi.rcWork.left - 24),
                             std::min<int>(px(740), mi.rcWork.bottom - mi.rcWork.top - 24), nullptr, nullptr, instance,
                             nullptr);
    if (!window) return 1;
    dpi = GetDpiForWindow(window);
    theme.free();
    theme.init(configPath.c_str(), dpi);
    const std::pair<int, const wchar_t*> buttons[] = {{Back, L"Назад"},      {Up, L"Вверх"},     {Refresh, L"Обновить"},
                                                      {Copy, L"Копия"},      {Cut, L"Вырезать"}, {Paste, L"Вставить"},
                                                      {NewFolder, L"Папка"}, {Rename, L"Имя"},   {Delete, L"Корзина"}};
    int x = 12;
    for (auto button : buttons) {
        auto b = CreateWindowExW(0, L"BUTTON", button.second, WS_CHILD | WS_VISIBLE | WS_TABSTOP, px(x), px(10), px(82),
                                 px(28), window, (HMENU)(INT_PTR)button.first, instance, nullptr);
        toolbar.push_back(b);
        SendMessageW(b, WM_SETFONT, (WPARAM)theme.font, TRUE);
        x += 86;
    }
    address = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0,
                              0, 0, window, (HMENU)Address, instance, nullptr);
    SendMessageW(address, WM_SETFONT, (WPARAM)theme.font, TRUE);
    list = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_EDITLABELS | LVS_SHOWSELALWAYS, 0, 0,
                           0, 0, window, (HMENU)List, instance, nullptr);
    SendMessageW(list, WM_SETFONT, (WPARAM)theme.font, TRUE);
    ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    ListView_SetBkColor(list, theme.bg);
    ListView_SetTextBkColor(list, theme.bg);
    ListView_SetTextColor(list, theme.fg);
    const wchar_t* columns[] = {L"Имя", L"Тип", L"Размер, байт", L"Изменён"};
    int widths[] = {370, 90, 150, 180};
    for (int i = 0; i < 4; ++i) {
        LVCOLUMNW c{};
        c.mask = LVCF_TEXT | LVCF_WIDTH;
        c.pszText = (LPWSTR)columns[i];
        c.cx = px(widths[i]);
        ListView_InsertColumn(list, i, &c);
    }
    status = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, window, nullptr, instance, nullptr);
    SendMessageW(status, WM_SETFONT, (WPARAM)theme.font, TRUE);
    RECT r;
    GetClientRect(window, &r);
    SendMessageW(window, WM_SIZE, 0, MAKELPARAM(r.right, r.bottom));
    navigate(initial);
    ShowWindow(window, SW_SHOWNORMAL);
    ShowWindowAsync(window, SW_SHOW);
    ACCEL keys[] = {{FVIRTKEY | FCONTROL, 'C', Copy},  {FVIRTKEY | FCONTROL, 'X', Cut},
                    {FVIRTKEY | FCONTROL, 'V', Paste}, {FVIRTKEY | FCONTROL, 'A', SelectAll},
                    {FVIRTKEY, VK_F2, Rename},         {FVIRTKEY, VK_F5, Refresh},
                    {FVIRTKEY | FALT, VK_UP, Up},      {FVIRTKEY | FALT, VK_LEFT, Back}};
    auto accelerators = CreateAcceleratorTableW(keys, sizeof(keys) / sizeof(keys[0]));
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.hwnd == address && msg.wParam == VK_RETURN) {
            navigate(title(address));
            SetFocus(list);
            continue;
        }
        bool editing = GetFocus() == address || GetFocus() == ListView_GetEditControl(list);
        if (!editing && TranslateAcceleratorW(window, accelerators, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    DestroyAcceleratorTable(accelerators);
    theme.free();
    CoUninitialize();
    return 0;
}
