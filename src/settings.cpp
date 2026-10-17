#include "common.hpp"
#include "config_transaction.hpp"
#include <map>
MODULE_ABI_EXPORT
static Host host;
static HWND window, sink;
static Theme theme;
static int dpi = 96;
static std::map<int, HWND> controls;
enum {
    Palette = 100,
    Position,
    Height,
    Gap,
    Ratio,
    Spaces,
    Layout,
    LauncherKey,
    TileKey,
    FloatKey,
    LayoutKey,
    Files,
    Wheel,
    Middle,
    History,
    Save = 150
};
static int px(int value) {
    return MulDiv(value, dpi, 96);
}
static HWND control(const wchar_t* cls, const wchar_t* text, int id, int x, int y, int width, int height,
                    DWORD style = 0) {
    auto w =
        CreateWindowExW(!wcscmp(cls, L"EDIT") ? WS_EX_CLIENTEDGE : 0, cls, text, WS_CHILD | WS_VISIBLE | style, px(x),
                        px(y), px(width), px(height), window, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(w, WM_SETFONT, (WPARAM)theme.font, TRUE);
    if (id) controls[id] = w;
    return w;
}
static void text(const wchar_t* label, int y) {
    control(L"STATIC", label, 0, 22, y, 230, 22);
}
static void edit(int id, const wchar_t* section, const wchar_t* key, const wchar_t* fallback, int y) {
    auto s = ini(host.config, section, key, fallback);
    control(L"EDIT", s.c_str(), id, 260, y, 330, 24, WS_TABSTOP | ES_AUTOHSCROLL);
}
static void combo(int id, int y, const std::vector<std::wstring>& items, int selected) {
    auto w = control(L"COMBOBOX", L"", id, 260, y, 330, 200, CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL);
    for (auto& item : items) SendMessageW(w, CB_ADDSTRING, 0, (LPARAM)item.c_str());
    SendMessageW(w, CB_SETCURSEL, selected, 0);
}
static bool integer(int id, int low, int high) {
    auto s = title(controls[id]);
    wchar_t* end = nullptr;
    long v = wcstol(s.c_str(), &end, 10);
    return !s.empty() && !*end && v >= low && v <= high;
}
static ConfigTransaction* transaction = nullptr;
static void write(const wchar_t* section, const wchar_t* key, const std::wstring& value) {
    if (!transaction || !transaction->write(section, key, value))
        throw std::wstring(L"Не удалось записать конфигурацию. Исходный INI не изменён.");
}
static void save() {
    if (!integer(Height, 28, 90) || !integer(Gap, 0, 100) || !integer(Ratio, 20, 80) || !integer(Spaces, 1, 9)) {
        MessageBoxW(window, L"Высота: 28–90; отступы: 0–100; master: 20–80%; пространства: 1–9.", L"Проверьте значения",
                    MB_ICONWARNING);
        return;
    }
    std::vector<std::pair<UINT, UINT>> used;
    auto reserve = [&](const wchar_t* name, const wchar_t* fallback) {
        UINT mods = 0, key = 0;
        if (parseHotkey(ini(host.config, L"keys", name, fallback), mods, key, shellModifier(host.shell)))
            used.push_back({mods, key});
    };
    reserve(L"emergency", L"Ctrl+Alt+Shift+Escape");
    reserve(L"settings", L"Mod+S");
    reserve(L"next", L"Mod+J");
    reserve(L"previous", L"Mod+K");
    reserve(L"growMaster", L"Mod+O");
    reserve(L"shrinkMaster", L"Mod+I");
    for (int i = 1; i <= _wtoi(title(controls[Spaces]).c_str()); ++i) {
        auto n = std::to_wstring(i);
        reserve((L"workspace" + n).c_str(), (L"Mod+" + n).c_str());
        reserve((L"move" + n).c_str(), (L"Mod+Shift+" + n).c_str());
    }
    for (int id : {LauncherKey, TileKey, FloatKey, LayoutKey}) {
        UINT mods = 0, key = 0;
        auto text = title(controls[id]);
        if (!parseHotkey(text, mods, key, shellModifier(host.shell)) ||
            std::find(used.begin(), used.end(), std::make_pair(mods, key)) != used.end()) {
            MessageBoxW(window,
                        L"Проверьте сочетания: например Mod+Space или Ctrl+Alt+F2 (Mod — Win без Explorer, Ctrl+Alt "
                        L"рядом с ним). Они не должны совпадать друг с "
                        L"другом, аварийной клавишей, настройками, переключением окон или пространств.",
                        L"Настройки", MB_ICONWARNING);
            return;
        }
        used.push_back({mods, key});
    }
    auto backup = std::wstring(host.config) + L".before-settings.bak";
    if (!CopyFileW(host.config, backup.c_str(), FALSE)) {
        MessageBoxW(window, L"Не удалось сохранить резервную копию INI. Настройки не изменены.", L"Настройки",
                    MB_ICONERROR);
        return;
    }
    ConfigTransaction staged(host.config);
    if (!staged.begin()) {
        MessageBoxW(window, L"Не удалось подготовить временный INI. Настройки не изменены.", L"Настройки",
                    MB_ICONERROR);
        return;
    }
    transaction = &staged;
    try {
        int palette = (int)SendMessageW(controls[Palette], CB_GETCURSEL, 0, 0);
        const wchar_t* values[][4] = {{L"181B24", L"C6D0F5", L"8CAAEE", L"737994"},
                                      {L"1A1B26", L"C0CAF5", L"7AA2F7", L"565F89"},
                                      {L"282828", L"EBDBB2", L"D79921", L"928374"},
                                      {L"2E3440", L"D8DEE9", L"88C0D0", L"81A1C1"}};
        if (palette > 0 && palette <= 4) {
            const wchar_t* keys[] = {L"background", L"foreground", L"accent", L"muted"};
            for (int i = 0; i < 4; ++i) write(L"appearance", keys[i], values[palette - 1][i]);
        }
        write(L"appearance", L"panelPosition",
              SendMessageW(controls[Position], CB_GETCURSEL, 0, 0) ? L"bottom" : L"top");
        write(L"appearance", L"panelHeight", title(controls[Height]));
        write(L"windows", L"gap", title(controls[Gap]));
        write(L"windows", L"masterPercent", title(controls[Ratio]));
        write(L"windows", L"workspaces", title(controls[Spaces]));
        const wchar_t* layouts[] = {L"master", L"grid", L"columns", L"monocle"};
        auto layout = (int)SendMessageW(controls[Layout], CB_GETCURSEL, 0, 0);
        write(L"windows", L"layout", layouts[std::clamp(layout, 0, 3)]);
        const wchar_t* keys[] = {L"launcher", L"tile", L"float", L"layout"};
        for (int i = 0; i < 4; ++i) write(L"keys", keys[i], title(controls[LauncherKey + i]));
        write(L"applications", L"File Manager", title(controls[Files]));
        write(L"mouse", L"workspaceWheel",
              SendMessageW(controls[Wheel], BM_GETCHECK, 0, 0) == BST_CHECKED ? L"1" : L"0");
        write(L"mouse", L"taskMiddleClose",
              SendMessageW(controls[Middle], BM_GETCHECK, 0, 0) == BST_CHECKED ? L"1" : L"0");
        write(L"launcher", L"history", SendMessageW(controls[History], BM_GETCHECK, 0, 0) == BST_CHECKED ? L"1" : L"0");
        const wchar_t* modules[] = {L"windows", L"panel", L"launcher", L"tray", L"settings"};
        for (int i = 0; i < 5; ++i)
            write(L"modules", modules[i],
                  SendMessageW(controls[200 + i], BM_GETCHECK, 0, 0) == BST_CHECKED ? L"1" : L"0");
        if (!staged.commit())
            throw std::wstring(L"Не удалось заменить INI. Исходные настройки не изменены; проверьте доступ к файлу.");
    } catch (const std::wstring& error) {
        transaction = nullptr;
        MessageBoxW(window, error.c_str(), L"Настройки", MB_ICONERROR);
        return;
    }
    transaction = nullptr;
    DestroyWindow(window);
    command(host, ReloadConfig);
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == WM_HOTKEY) {
        command(host, ShowSettings);
        return 0;
    }
    if (m == WM_COMMAND) {
        if (LOWORD(a) == Save) save();
        if (LOWORD(a) == IDCANCEL) DestroyWindow(w);
        return 0;
    }
    if (m == WM_CTLCOLORSTATIC || m == WM_CTLCOLOREDIT || m == WM_CTLCOLORLISTBOX || m == WM_CTLCOLORBTN) {
        SetTextColor((HDC)a, theme.fg);
        SetBkColor((HDC)a, theme.bg);
        return (LRESULT)theme.brush;
    }
    if (m == WM_ERASEBKGND) {
        RECT r;
        GetClientRect(w, &r);
        FillRect((HDC)a, &r, theme.brush);
        return 1;
    }
    if (m == WM_CLOSE) {
        DestroyWindow(w);
        return 0;
    }
    if (m == WM_DESTROY && w == window) {
        window = nullptr;
        controls.clear();
        theme.free();
        return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
static void open() {
    if (window) {
        ShowWindow(window, SW_SHOW);
        activate(window);
        return;
    }
    POINT point;
    GetCursorPos(&point);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST), &mi);
    dpi = GetDpiForWindow(host.window);
    theme.init(host.config, dpi, 14);
    RECT r{0, 0, px(620), px(665)};
    AdjustWindowRectExForDpi(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, FALSE, 0, dpi);
    window = CreateWindowExW(WS_EX_APPWINDOW, L"AetherUI.Settings", L"AetherUI — настройки",
                             WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, mi.rcWork.left + 30, mi.rcWork.top + 30,
                             r.right - r.left, r.bottom - r.top, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window) {
        theme.free();
        return;
    }
    text(L"Цветовая тема", 20);
    combo(Palette, 20, {L"Сохранить текущую", L"AetherUI", L"Tokyo Night", L"Gruvbox", L"Nord"}, 0);
    text(L"Положение панели", 54);
    combo(Position, 54, {L"Сверху", L"Снизу"}, ini(host.config, L"appearance", L"panelPosition", L"top") == L"bottom");
    text(L"Высота панели", 88);
    edit(Height, L"appearance", L"panelHeight", L"42", 88);
    text(L"Отступы между окнами", 122);
    edit(Gap, L"windows", L"gap", L"10", 122);
    text(L"Доля главного окна, %", 156);
    edit(Ratio, L"windows", L"masterPercent", L"58", 156);
    text(L"Рабочих пространств", 190);
    edit(Spaces, L"windows", L"workspaces", L"5", 190);
    auto mode = ini(host.config, L"windows", L"layout", L"master");
    text(L"Раскладка", 224);
    combo(Layout, 224, {L"Master / stack", L"Сетка", L"Колонки", L"Monocle"},
          mode == L"grid"      ? 1
          : mode == L"columns" ? 2
          : mode == L"monocle" ? 3
                               : 0);
    text(L"Открыть лаунчер", 258);
    edit(LauncherKey, L"keys", L"launcher", L"Mod+Space", 258);
    text(L"Вкл. / выкл. тайлинг", 292);
    edit(TileKey, L"keys", L"tile", L"Mod+T", 292);
    text(L"Плавающее окно", 326);
    edit(FloatKey, L"keys", L"float", L"Mod+F", 326);
    text(L"Следующая раскладка", 360);
    edit(LayoutKey, L"keys", L"layout", L"Mod+L", 360);
    text(L"Файловый менеджер: EXE", 394);
    edit(Files, L"applications", L"File Manager", L"", 394);
    control(L"BUTTON", L"Колесо переключает пространства", Wheel, 22, 432, 310, 24, BS_AUTOCHECKBOX | WS_TABSTOP);
    SendMessageW(controls[Wheel], BM_SETCHECK,
                 GetPrivateProfileIntW(L"mouse", L"workspaceWheel", 1, host.config) ? BST_CHECKED : BST_UNCHECKED, 0);
    control(L"BUTTON", L"История запуска", History, 350, 432, 240, 24, BS_AUTOCHECKBOX | WS_TABSTOP);
    SendMessageW(controls[History], BM_SETCHECK,
                 GetPrivateProfileIntW(L"launcher", L"history", 1, host.config) ? BST_CHECKED : BST_UNCHECKED, 0);
    control(L"BUTTON", L"Средняя кнопка закрывает задачу", Middle, 22, 460, 330, 24, BS_AUTOCHECKBOX | WS_TABSTOP);
    SendMessageW(controls[Middle], BM_SETCHECK,
                 GetPrivateProfileIntW(L"mouse", L"taskMiddleClose", 0, host.config) ? BST_CHECKED : BST_UNCHECKED, 0);
    const wchar_t* names[] = {L"windows", L"panel", L"launcher", L"tray", L"settings"};
    const wchar_t* captions[] = {L"Окна", L"Панель", L"Лаунчер", L"Трей", L"Настройки"};
    text(L"Загружаемые модули", 500);
    for (int i = 0; i < 5; ++i) {
        control(L"BUTTON", captions[i], 200 + i, 22 + i * 117, 528, 115, 24, BS_AUTOCHECKBOX | WS_TABSTOP);
        SendMessageW(controls[200 + i], BM_SETCHECK,
                     GetPrivateProfileIntW(L"modules", names[i], 1, host.config) ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    control(L"STATIC",
            L"Отключение модуля «Настройки» уберёт и это окно.\nПовторно включить его можно через INI. Explorer не "
            L"меняется.",
            0, 22, 565, 570, 40);
    control(L"BUTTON", L"Применить", Save, 350, 620, 115, 30, BS_DEFPUSHBUTTON | WS_TABSTOP);
    control(L"BUTTON", L"Отмена", IDCANCEL, 475, 620, 115, 30, WS_TABSTOP);
    ShowWindow(window, SW_SHOWNORMAL);
    ShowWindowAsync(window, SW_SHOW);
    SetForegroundWindow(window);
}
extern "C" __declspec(dllexport) BOOL Start(const Host* h) {
    if (!compatibleHost()) return FALSE;
    host = *h;
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"AetherUI.Settings";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    wc.lpszClassName = L"AetherUI.SettingsHost";
    RegisterClassW(&wc);
    sink = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                           wc.hInstance, nullptr);
    if (!sink) return FALSE;
    bind(sink, 1, h->config, L"settings", L"Mod+S", h->shell);
    return TRUE;
}
extern "C" __declspec(dllexport) void Event(UINT m, WPARAM a, LPARAM) {
    Activity active(host);
    if (m == EV_COMMAND && a == ShowSettings) open();
    if (m == EV_CONFIG) {
        UnregisterHotKey(sink, 1);
        bind(sink, 1, host.config, L"settings", L"Mod+S", host.shell);
    }
}
extern "C" __declspec(dllexport) BOOL Filter(MSG* message) {
    Activity active(host);
    return window && IsWindowVisible(window) && IsDialogMessageW(window, message);
}
extern "C" __declspec(dllexport) void Stop() {
    Activity active(host);
    if (window) DestroyWindow(window);
    UnregisterHotKey(sink, 1);
    DestroyWindow(sink);
    UnregisterClassW(L"AetherUI.Settings", GetModuleHandleW(nullptr));
    UnregisterClassW(L"AetherUI.SettingsHost", GetModuleHandleW(nullptr));
}
