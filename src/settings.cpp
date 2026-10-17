#include "common.hpp"
#include "config_transaction.hpp"
#include "render.hpp"
#include "ui_kit.hpp"
#include "strings.hpp"
#include <uxtheme.h>
#include <map>
#include <d2d1.h>
MODULE_ABI_EXPORT
static Host host;
static HWND window, sink;
static Theme theme;
static ui::Style style;
static int dpi = 96;
static std::map<int, HWND> controls;
// The window is painted with Direct2D: rounded cards, captions and labels. The editable controls stay native
// children (EDIT, COMBOBOX, checkboxes) laid out on top of the cards. All coordinates are unscaled pixels.
struct Label {
    std::wstring text;
    RECT box;
    bool wrap = false;
};
struct Card {
    std::wstring title;
    RECT box;
};
// Rounded field drawn behind a native EDIT (the edit itself is borderless and fills the same colour).
struct Field {
    int id;
    RECT box;
};
static std::vector<Label> labels;
static std::vector<Card> cards;
static std::vector<Field> fields;
// Checkboxes and push buttons are owner-drawn, so their state lives here instead of in the BUTTON control.
static std::map<int, bool> checks;
static HWND hot = nullptr;
static int focusedEdit = 0;
static HBRUSH fieldBrush = nullptr, windowBrush = nullptr;
static COLORREF fieldColor = 0;
static WNDPROC baseButton = nullptr;
static render::Device device;
static render::HwndTarget target;
constexpr int ColumnWidth = 440, LabelWidth = 170, FieldOffset = 190, FieldWidth = 234, RowPitch = 34, CardHeader = 38;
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
static LRESULT CALLBACK buttonProc(HWND w, UINT m, WPARAM a, LPARAM b);
static HWND control(const wchar_t* cls, const wchar_t* text, int id, int x, int y, int width, int height,
                    DWORD style = 0) {
    auto w = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, px(x), px(y), px(width), px(height), window,
                             (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(w, WM_SETFONT, (WPARAM)theme.font, TRUE);
    // The palettes are dark, so use the system dark visual style for native controls.
    SetWindowTheme(w, !wcscmp(cls, L"BUTTON") ? L"DarkMode_Explorer" : L"DarkMode_CFD", nullptr);
    if (!wcscmp(cls, L"BUTTON")) {
        // Buttons are owner-drawn; the subclass only tracks the hover state.
        auto previous = (WNDPROC)SetWindowLongPtrW(w, GWLP_WNDPROC, (LONG_PTR)buttonProc);
        if (!baseButton) baseButton = previous;
    }
    if (id) controls[id] = w;
    return w;
}
// `x` is the left edge of the card the row sits in.
static void text(const wchar_t* caption, int x, int y) {
    labels.push_back({caption, {x + 16, y, x + 16 + LabelWidth, y + 24}});
}
static void edit(int id, const wchar_t* section, const wchar_t* key, const wchar_t* fallback, int x, int y) {
    auto s = ini(host.config, section, key, fallback);
    fields.push_back({id, {x + FieldOffset, y, x + FieldOffset + FieldWidth, y + 24}});
    control(L"EDIT", s.c_str(), id, x + FieldOffset + 9, y + 3, FieldWidth - 18, 19, WS_TABSTOP | ES_AUTOHSCROLL);
}
static void combo(int id, int x, int y, const std::vector<std::wstring>& items, int selected) {
    auto w = control(L"COMBOBOX", L"", id, x + FieldOffset, y, FieldWidth, 200,
                     CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_TABSTOP | WS_VSCROLL);
    SendMessageW(w, CB_SETITEMHEIGHT, (WPARAM)-1, px(18));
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
        throw std::wstring(tr::get(tr::SettingsWriteError));
}
static void save() {
    if (!integer(Height, 28, 90) || !integer(Gap, 0, 100) || !integer(Ratio, 20, 80) || !integer(Spaces, 1, 9)) {
        MessageBoxW(window, tr::get(tr::SettingsValueRanges), tr::get(tr::SettingsCheckValues),
                    MB_ICONWARNING);
        return;
    }
    std::vector<std::pair<UINT, UINT>> used;
    auto reserve = [&](const wchar_t* name, const wchar_t* fallback) {
        UINT mods = 0, key = 0;
        if (parseHotkey(ini(host.config, L"keys", name, fallback), mods, key, modifierFor(host.config, host.shell)))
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
        if (!parseHotkey(text, mods, key, modifierFor(host.config, host.shell)) ||
            std::find(used.begin(), used.end(), std::make_pair(mods, key)) != used.end()) {
            MessageBoxW(window, tr::get(tr::SettingsHotkeysError), tr::get(tr::SettingsDialogTitle), MB_ICONWARNING);
            return;
        }
        used.push_back({mods, key});
    }
    auto backup = std::wstring(host.config) + L".before-settings.bak";
    if (!CopyFileW(host.config, backup.c_str(), FALSE)) {
        MessageBoxW(window, tr::get(tr::SettingsBackupError), tr::get(tr::SettingsDialogTitle),
                    MB_ICONERROR);
        return;
    }
    ConfigTransaction staged(host.config);
    if (!staged.begin()) {
        MessageBoxW(window, tr::get(tr::SettingsStageError), tr::get(tr::SettingsDialogTitle),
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
        {
            const wchar_t* edges[] = {L"top", L"bottom", L"left", L"right"};
            auto edge = (int)SendMessageW(controls[Position], CB_GETCURSEL, 0, 0);
            write(L"appearance", L"panelPosition", edges[std::clamp(edge, 0, 3)]);
        }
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
              checks[Wheel] ? L"1" : L"0");
        write(L"mouse", L"taskMiddleClose",
              checks[Middle] ? L"1" : L"0");
        write(L"launcher", L"history", checks[History] ? L"1" : L"0");
        const wchar_t* modules[] = {L"windows", L"panel", L"launcher", L"tray", L"settings"};
        for (int i = 0; i < 5; ++i)
            write(L"modules", modules[i],
                  checks[200 + i] ? L"1" : L"0");
        if (!staged.commit())
            throw std::wstring(tr::get(tr::SettingsCommitError));
    } catch (const std::wstring& error) {
        transaction = nullptr;
        MessageBoxW(window, error.c_str(), tr::get(tr::SettingsDialogTitle), MB_ICONERROR);
        return;
    }
    transaction = nullptr;
    DestroyWindow(window);
    command(host, ReloadConfig);
}
static RECT scaled(const RECT& r) {
    return {px(r.left), px(r.top), px(r.right), px(r.bottom)};
}
using ui::blend;
using ui::shade;
static bool drawDirect() {
    auto rt = target.begin(device, window);
    if (!rt) return false;
    ui::Canvas canvas{rt, device.write, style};
    rt->Clear(render::color(style.chrome));
    for (auto& card : cards) ui::card(canvas, render::rect(scaled(card.box)), card.title);
    for (auto& f : fields) ui::field(canvas, render::rect(scaled(f.box)), f.id == focusedEdit);
    for (auto& l : labels) {
        if (l.wrap)
            canvas.paragraph(l.text, scaled(l.box), ui::font::Paragraph, canvas.fg(ui::alpha::TextDim));
        else {
            auto box = render::rect(scaled(l.box));
            box.left -= style.px(ui::space::Medium);
            box.right += style.px(ui::space::Medium);
            ui::row(canvas, box, l.text, L"", nullptr, false, {});
        }
    }
    target.end();
    return true;
}
// Plain GDI version of the same layout for machines without Direct2D.
static void drawGdi(HDC dc) {
    SetBkMode(dc, TRANSPARENT);
    auto old = SelectObject(dc, theme.font);
    for (auto& card : cards) {
        auto box = scaled(card.box);
        FrameRect(dc, &box, (HBRUSH)GetStockObject(GRAY_BRUSH));
        label(dc, scaled({card.box.left + 16, card.box.top + 8, card.box.right - 16, card.box.top + 32}), card.title,
              theme.accent);
    }
    for (auto& l : labels)
        label(dc, scaled(l.box), l.text, theme.fg, l.wrap ? DT_WORDBREAK : DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    SelectObject(dc, old);
}
static LRESULT CALLBACK buttonProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == WM_MOUSEMOVE && hot != w) {
        auto old = hot;
        hot = w;
        if (old) InvalidateRect(old, nullptr, FALSE);
        InvalidateRect(w, nullptr, FALSE);
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
        TrackMouseEvent(&track);
    }
    if (m == WM_MOUSELEAVE && hot == w) {
        hot = nullptr;
        InvalidateRect(w, nullptr, FALSE);
    }
    return CallWindowProcW(baseButton, w, m, a, b);
}
// Checkbox or push button painted with the kit's Direct2D elements on the control's own DC.
static void drawButton(const DRAWITEMSTRUCT* d) {
    RECT r = d->rcItem;
    bool check = checks.count(d->CtlID) != 0, on = check && checks[d->CtlID];
    FillRect(d->hDC, &r, check ? theme.brush : windowBrush);
    auto kind = d->CtlID == Save ? ui::Kind::Primary : ui::Kind::Normal;
    if (ui::drawOwnerButton(device, style, d, kind, d->hwndItem == hot, check ? theme.bg : style.chrome, check, on)) return;
    // Plain GDI fallback.
    wchar_t caption[128];
    GetWindowTextW(d->hwndItem, caption, 128);
    DrawFrameControl(d->hDC, &r, DFC_BUTTON,
                     (check ? DFCS_BUTTONCHECK | (on ? DFCS_CHECKED : 0) : DFCS_BUTTONPUSH) |
                         ((d->itemState & ODS_SELECTED) ? DFCS_PUSHED : 0));
    label(d->hDC, r, caption, theme.fg, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
}
// Item of an owner-drawn combo box: the closed field and the drop-down rows share the app palette.
static void drawComboItem(const DRAWITEMSTRUCT* d) {
    if ((int)d->itemID < 0) return;
    bool field = (d->itemState & ODS_COMBOBOXEDIT) != 0, selected = (d->itemState & ODS_SELECTED) != 0 && !field;
    wchar_t text[128]{};
    SendMessageW(d->hwndItem, CB_GETLBTEXT, d->itemID, (LPARAM)text);
    ID2D1DCRenderTarget* rt = nullptr;
    auto properties = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.f, 96.f);
    if (device.factories() && SUCCEEDED(device.d2dFactory->CreateDCRenderTarget(&properties, &rt)) &&
        SUCCEEDED(rt->BindDC(d->hDC, &d->rcItem))) {
        rt->BeginDraw();
        rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
        rt->Clear(render::color(style.field));
        ui::Canvas canvas{rt, device.write, style};
        ui::State state;
        state.disabled = (d->itemState & ODS_DISABLED) != 0;
        auto box = D2D1::RectF(0, 0, (float)(d->rcItem.right - d->rcItem.left),
                               (float)(d->rcItem.bottom - d->rcItem.top));
        ui::row(canvas, box, text, L"", nullptr, selected, state);
        auto result = rt->EndDraw();
        render::release(rt);
        if (SUCCEEDED(result)) return;
    }
    render::release(rt);
    auto background = CreateSolidBrush(selected ? blend(style.field, style.fg, (int)(ui::alpha::Selection * 100))
                                                : style.field);
    FillRect(d->hDC, &d->rcItem, background);
    DeleteObject(background);
    auto old = SelectObject(d->hDC, theme.font);
    RECT r = d->rcItem;
    r.left += px(9);
    label(d->hDC, r, text, theme.fg);
    SelectObject(d->hDC, old);
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == WM_DRAWITEM) {
        auto d = (const DRAWITEMSTRUCT*)b;
        if (d->CtlType == ODT_BUTTON) drawButton(d);
        if (d->CtlType == ODT_COMBOBOX) drawComboItem(d);
        return TRUE;
    }
    if (m == WM_MEASUREITEM) {
        auto item = (MEASUREITEMSTRUCT*)b;
        if (item->CtlType == ODT_COMBOBOX) {
            item->itemHeight = px(24);
            return TRUE;
        }
    }
    if (m == DM_GETDEFID) return MAKELRESULT(Save, DC_HASDEFID);
    if (m == WM_PAINT && w == window) {
        PAINTSTRUCT ps;
        auto dc = BeginPaint(w, &ps);
        if (!drawDirect()) {
            RECT r;
            GetClientRect(w, &r);
            FillRect(dc, &r, theme.brush);
            drawGdi(dc);
        }
        EndPaint(w, &ps);
        return 0;
    }
    if (m == WM_HOTKEY) {
        command(host, ShowSettings);
        return 0;
    }
    if (m == WM_COMMAND) {
        int id = LOWORD(a), code = HIWORD(a);
        if (code == EN_SETFOCUS || code == EN_KILLFOCUS) {
            focusedEdit = code == EN_SETFOCUS ? id : 0;
            InvalidateRect(window, nullptr, FALSE);
        }
        if (code == BN_CLICKED && checks.count(id)) {
            checks[id] = !checks[id];
            InvalidateRect(controls[id], nullptr, FALSE);
        }
        if (LOWORD(a) == Save) save();
        if (LOWORD(a) == IDCANCEL) DestroyWindow(w);
        return 0;
    }
    if (m == WM_CTLCOLOREDIT) {
        SetTextColor((HDC)a, theme.fg);
        SetBkColor((HDC)a, fieldColor);
        return (LRESULT)fieldBrush;
    }
    if (m == WM_CTLCOLORSTATIC || m == WM_CTLCOLORLISTBOX || m == WM_CTLCOLORBTN) {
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
        labels.clear();
        cards.clear();
        fields.clear();
        checks.clear();
        hot = nullptr;
        focusedEdit = 0;
        if (fieldBrush) DeleteObject(fieldBrush);
        if (windowBrush) DeleteObject(windowBrush);
        fieldBrush = windowBrush = nullptr;
        render::release(target.target);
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
    tr::setLanguage(ini(host.config, L"ui", L"language", L"auto"));
    theme.init(host.config, dpi, (int)ui::font::Text);
    RECT r{0, 0, px(928), px(632)};
    AdjustWindowRectExForDpi(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, FALSE, 0, dpi);
    int opacity = number(host.config, L"appearance", L"settingsOpacity", 96, 60, 100);
    window = CreateWindowExW(WS_EX_APPWINDOW | (opacity < 100 ? WS_EX_LAYERED : 0), L"AetherUI.Settings", tr::get(tr::SettingsTitle),
                             WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, mi.rcWork.left + 30,
                             mi.rcWork.top + 30, r.right - r.left, r.bottom - r.top, nullptr, nullptr,
                             GetModuleHandleW(nullptr), nullptr);
    if (!window) {
        theme.free();
        return;
    }
    if (opacity < 100) SetLayeredWindowAttributes(window, 0, (BYTE)(opacity * 255 / 100), LWA_ALPHA);
    style.init(host.config, dpi);
    fieldColor = style.field;
    fieldBrush = CreateSolidBrush(fieldColor);
    windowBrush = CreateSolidBrush(style.chrome);
    BOOL dark = TRUE;
    DwmSetWindowAttribute(window, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    labels.clear();
    cards.clear();
    fields.clear();
    checks.clear();
    const int left = 16, right = left + ColumnWidth + 16;
    // A card is a captioned group; its rows start CardHeader below the top edge.
    auto card = [&](const wchar_t* title, int x, int y, int rows, int pitch) {
        cards.push_back({title, {x, y, x + ColumnWidth, y + CardHeader + rows * pitch + 4}});
        return y + CardHeader;
    };
    int y = card(tr::get(tr::SettingsAppearance), left, 14, 3, RowPitch);
    text(tr::get(tr::SettingsTheme), left, y);
    combo(Palette, left, y, {tr::get(tr::SettingsKeepTheme), L"AetherUI", L"Tokyo Night", L"Gruvbox", L"Nord"}, 0);
    text(tr::get(tr::SettingsPanelPosition), left, y + RowPitch);
    auto edge = ini(host.config, L"appearance", L"panelPosition", L"top");
    combo(Position, left, y + RowPitch, {tr::get(tr::SettingsTop), tr::get(tr::SettingsBottom),
                                        tr::get(tr::SettingsLeft), tr::get(tr::SettingsRight)},
          !_wcsicmp(edge.c_str(), L"bottom") ? 1 : !_wcsicmp(edge.c_str(), L"left") ? 2 : !_wcsicmp(edge.c_str(), L"right") ? 3 : 0);
    text(tr::get(tr::SettingsPanelHeight), left, y + 2 * RowPitch);
    edit(Height, L"appearance", L"panelHeight", L"42", left, y + 2 * RowPitch);
    y = card(tr::get(tr::SettingsWindows), left, 170, 4, RowPitch);
    text(tr::get(tr::SettingsGap), left, y);
    edit(Gap, L"windows", L"gap", L"10", left, y);
    text(tr::get(tr::SettingsMasterRatio), left, y + RowPitch);
    edit(Ratio, L"windows", L"masterPercent", L"58", left, y + RowPitch);
    text(tr::get(tr::SettingsWorkspaces), left, y + 2 * RowPitch);
    edit(Spaces, L"windows", L"workspaces", L"5", left, y + 2 * RowPitch);
    auto mode = ini(host.config, L"windows", L"layout", L"master");
    text(tr::get(tr::MenuLayout), left, y + 3 * RowPitch);
    combo(Layout, left, y + 3 * RowPitch, {tr::get(tr::MenuLayoutMaster), tr::get(tr::MenuLayoutGrid),
                                         tr::get(tr::MenuLayoutColumns), tr::get(tr::MenuLayoutMonocle)},
          mode == L"grid"      ? 1
          : mode == L"columns" ? 2
          : mode == L"monocle" ? 3
                               : 0);
    y = card(tr::get(tr::SettingsKeysApps), left, 360, 5, RowPitch);
    text(tr::get(tr::SettingsOpenLauncher), left, y);
    edit(LauncherKey, L"keys", L"launcher", L"Mod+Space", left, y);
    text(tr::get(tr::SettingsToggleTiling), left, y + RowPitch);
    edit(TileKey, L"keys", L"tile", L"Mod+T", left, y + RowPitch);
    text(tr::get(tr::SettingsFloating), left, y + 2 * RowPitch);
    edit(FloatKey, L"keys", L"float", L"Mod+F", left, y + 2 * RowPitch);
    text(tr::get(tr::SettingsNextLayout), left, y + 3 * RowPitch);
    edit(LayoutKey, L"keys", L"layout", L"Mod+L", left, y + 3 * RowPitch);
    text(tr::get(tr::SettingsFileManager), left, y + 4 * RowPitch);
    edit(Files, L"applications", L"File Manager", L"", left, y + 4 * RowPitch);
    constexpr int CheckPitch = 30;
    auto check = [&](int id, const wchar_t* caption, const wchar_t* section, const wchar_t* key, int fallback, int x, int top) {
        control(L"BUTTON", caption, id, x + 16, top, ColumnWidth - 32, 24, BS_OWNERDRAW | WS_TABSTOP);
        checks[id] = GetPrivateProfileIntW(section, key, fallback, host.config) != 0;
    };
    y = card(tr::get(tr::SettingsBehavior), right, 14, 3, CheckPitch);
    check(Wheel, tr::get(tr::SettingsWheel), L"mouse", L"workspaceWheel", 1, right, y);
    check(Middle, tr::get(tr::SettingsMiddle), L"mouse", L"taskMiddleClose", 0, right, y + CheckPitch);
    check(History, tr::get(tr::SettingsHistory), L"launcher", L"history", 1, right, y + 2 * CheckPitch);
    const wchar_t* names[] = {L"windows", L"panel", L"launcher", L"tray", L"settings"};
    const wchar_t* captions[] = {tr::get(tr::SettingsWindowsModule), tr::get(tr::SettingsPanelModule),
                                 tr::get(tr::SettingsLauncherModule), tr::get(tr::SettingsTrayModule),
                                 tr::get(tr::SettingsDialogTitle)};
    y = card(tr::get(tr::SettingsModules), right, 158, 5, CheckPitch);
    for (int i = 0; i < 5; ++i) check(200 + i, captions[i], L"modules", names[i], 1, right, y + i * CheckPitch);
    y = card(tr::get(tr::SettingsNote), right, 362, 2, CheckPitch);
    labels.push_back({tr::get(tr::SettingsModuleWarning),
                      {right + 16, y, right + ColumnWidth - 16, y + 2 * CheckPitch},
                      true});
    control(L"BUTTON", tr::get(tr::SettingsApply), Save, right + ColumnWidth - 240, 584, 115, 30, BS_OWNERDRAW | WS_TABSTOP);
    control(L"BUTTON", tr::get(tr::Cancel), IDCANCEL, right + ColumnWidth - 115, 584, 115, 30, BS_OWNERDRAW | WS_TABSTOP);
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
        unbind(sink, 1);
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
    unbind(sink, 1);
    DestroyWindow(sink);
    UnregisterClassW(L"AetherUI.Settings", GetModuleHandleW(nullptr));
    UnregisterClassW(L"AetherUI.SettingsHost", GetModuleHandleW(nullptr));
    device.reset();
    device.failed = false;
}
