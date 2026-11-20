#pragma once
// Part of tray.cpp: icon arrangement editor window, drawing and interaction
// ---- Icon editor: order, panel/drawer and names of the application icons in one place -------------------------------
// Opened by a right click on the chevron (or on the free part of the tray). Rows follow the icon order; buttons move an
// icon within its strip, the switch moves it between the panel and the drawer, the pencil renames it.
// Keyboard: Up/Down select, Ctrl+Up/Down move, Space panel/drawer, F2 rename, Esc close.
static render::Surface editorSurface;
static vsync::Pump editorFrames;
static ui::Press editorPress;
static float editorOpen = 0;
static bool editorClosing = false;
static double editorLast = 0;
static std::map<std::pair<std::wstring, int>, float> editorHovers;
static std::map<std::pair<std::wstring, int>, int> editorIds;
static std::pair<std::wstring, int> editorHot;
static int editorId(const std::wstring& key, int part) {
    auto item = std::make_pair(key, part);
    auto found = editorIds.find(item);
    if (found != editorIds.end()) return found->second;
    int id = (int)editorIds.size() + 1;
    editorIds[item] = id;
    return id;
}
static void wakeEditor() {
    if (!editor) return;
    if (!editorLast) editorLast = vsync::nowMs();
    if (!editorFrames.running()) editorFrames.start(editor, WM_TIMER, 9001);
    editorFrames.enable(true);
}
static int editorSel = 0, editorHover = -1, editorHoverPart = -1;
static std::vector<std::wstring> editorKeys; // icon keys in row order, rebuilt on every paint
enum EditorPart { PartRow = 0, PartUp, PartDown, PartPin, PartRename };
struct EditorMetrics {
    float s, header, row, footer, width;
};
static EditorMetrics editorMetrics() {
    float s = GetDpiForWindow(editor ? editor : tray) / 96.f;
    return {s, 56 * s, 44 * s, 36 * s, 400 * s};
}
static std::vector<Icon*> editorIcons() {
    std::vector<Icon*> list;
    for (auto& i : icons)
        if (!i.hidden) list.push_back(&i);
    return list;
}
// Button boxes of one row, right to left: switch, pencil, down, up.
static D2D1_RECT_F editorPart(int row, int part) {
    auto m = editorMetrics();
    float top = m.header + row * m.row, cy = top + m.row / 2, right = m.width - 12 * m.s, size = 28 * m.s;
    float switchWidth = collapse ? 38 * m.s : 0;
    if (part == PartPin) return D2D1::RectF(right - switchWidth, cy - 10 * m.s, right, cy + 10 * m.s);
    float x = right - switchWidth - (collapse ? 10 * m.s : 0);
    int slot = part == PartRename ? 0 : part == PartDown ? 1 : 2;
    x -= (slot + 1) * size + slot * 2 * m.s;
    return D2D1::RectF(x, cy - size / 2, x + size, cy + size / 2);
}
static void editorHit(int x, int y, int& row, int& part) {
    auto m = editorMetrics();
    row = part = -1;
    auto list = editorIcons();
    if (y < m.header) return;
    int index = (int)((y - m.header) / m.row);
    if (index < 0 || index >= (int)list.size()) return;
    row = index;
    part = PartRow;
    for (int p : {PartUp, PartDown, PartPin, PartRename}) {
        if (p == PartPin && !collapse) continue;
        auto box = editorPart(index, p);
        if (x >= box.left && x < box.right && y >= box.top && y < box.bottom) part = p;
    }
}
static void editorResize() {
    if (!editor) return;
    auto m = editorMetrics();
    int rows = std::max<int>(1, (int)editorIcons().size());
    RECT bar{};
    GetWindowRect(tray, &bar);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(tray, MONITOR_DEFAULTTONEAREST), &mi);
    int width = (int)m.width, height = std::min((int)(m.header + rows * m.row + m.footer), (int)(mi.rcWork.bottom - mi.rcWork.top - 24));
    int x = std::clamp((int)bar.right - width, (int)mi.rcWork.left + 12, (int)mi.rcWork.right - width - 12);
    int y = panelEdge == panel::Edge::Bottom ? bar.top - height - (int)(8 * m.s) : bar.bottom + (int)(8 * m.s);
    if (vertical()) {
        x = panelEdge == panel::Edge::Left ? bar.right + (int)(8 * m.s) : bar.left - width - (int)(8 * m.s);
        y = std::clamp((int)bar.top, (int)mi.rcWork.top + 12, (int)mi.rcWork.bottom - height - 12);
    }
    y = std::clamp(y, (int)mi.rcWork.top + 12, std::max((int)mi.rcWork.top + 12, (int)mi.rcWork.bottom - height - 12));
    SetWindowPos(editor, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE);
}
static void drawEditor() {
    auto dc = acquire(editorSurface, editor);
    if (!dc) return;
    auto m = editorMetrics();
    float s = m.s;
    RECT r;
    GetClientRect(editor, &r);
    ui::Style st;
    st.init(host.config, GetDpiForWindow(editor));
    ui::Canvas c{dc, device.write, st};
    dc->Clear(render::color(theme.bg, 0));
    float visible = ui::ease(editorOpen), offset = ui::popupOffset(visible, s);
    dc->SetTransform(D2D1::Matrix3x2F::Translation(vertical() ? (panelEdge == panel::Edge::Left ? -offset : offset) : 0,
                                                vertical() ? 0 : panelEdge == panel::Edge::Bottom ? offset : -offset));
    dc->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                       D2D1::IdentityMatrix(), visible), nullptr);
    ui::card(c, render::rect(r), L"", skin::cardAlpha(st.popupOpacity));
    auto list = editorIcons();
    editorKeys.clear();
    RECT title{(LONG)(16 * s), (LONG)(8 * s), r.right - (LONG)(16 * s), (LONG)(32 * s)};
    c.text(tr::pick(L"Tray icons", L"Значки на панели"), title, ui::font::Title, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg());
    RECT sub{(LONG)(16 * s), (LONG)(30 * s), r.right - (LONG)(16 * s), (LONG)(50 * s)};
    c.text(collapse ? tr::pick(L"Order, names, and which icons stay on the panel", L"Порядок, имена и какие значки остаются на панели")
                    : tr::pick(L"Order and names of the icons", L"Порядок и имена значков"),
           sub, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
    ui::divider(c, 0, (float)r.right, m.header - 2 * s);
    if (list.empty()) {
        RECT none{(LONG)(16 * s), (LONG)m.header, r.right - (LONG)(16 * s), (LONG)(m.header + std::max((float)m.row, 64 * s))};
        ui::icons::emptyState(c, none, 0xE718, tr::pick(L"No application icons yet", L"Значков приложений пока нет"));
    }
    int size = iconpixels::crispSize(std::max(16, (int)(20 * s + .5f)));
    for (size_t k = 0; k < list.size(); ++k) {
        auto& icon = *list[k];
        editorKeys.push_back(icon.key);
        float top = m.header + k * m.row;
        if (top > r.bottom - m.footer) break;
        auto box = D2D1::RectF(6 * s, top + 2 * s, r.right - 6 * s, top + m.row - 2 * s);
        bool selected = (int)k == editorSel;
        float rowHot = editorHovers[{icon.key, PartRow}];
        float held = editorPress.of(editorId(icon.key, PartRow));
        box = ui::pressedBox(box, held, s);
        if (selected || rowHot > 0) c.fill(box, ui::radius::Row, c.fg(selected ? .10f : ui::alpha::Hover * rowHot));
        ui::pressShade(c, box, ui::radius::Row, held);
        if (auto bitmap = iconBitmap(dc, icon, size)) {
            float cy = top + m.row / 2;
            dc->DrawBitmap(bitmap, D2D1::RectF(16 * s, cy - size / 2.f, 16 * s + size, cy + size / 2.f), 1.f,
                           D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        }
        float textRight = editorPart((int)k, PartUp).left - 8 * s;
        RECT name{(LONG)(48 * s), (LONG)(top + 4 * s), (LONG)textRight, (LONG)(top + m.row / 2 + 2 * s)};
        RECT exe{(LONG)(48 * s), (LONG)(top + m.row / 2), (LONG)textRight, (LONG)(top + m.row - 4 * s)};
        auto shown = displayName(icon);
        c.text(shown.empty() ? icon.exe : shown, name, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.95f));
        c.text(icon.exe, exe, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
        auto button = [&](int part, wchar_t glyph, const wchar_t* fallback) { // icon buttons: the shared icon font, a text sign only without it
            auto b = editorPart((int)k, part);
            ui::State state;
            state.hot = editorHovers[{icon.key, part}];
            state.pressed = editorPress.of(editorId(icon.key, part));
            ui::button(c, b, L"", ui::Kind::Normal, state);
            ui::icons::draw(c, glyph, ui::pressedBox(b, state.press(), c.st.s), c.fg(.9f), fallback, 12.f);
        };
        button(PartUp, ui::icons::Up, L"↑");
        button(PartDown, ui::icons::Down, L"↓");
        button(PartRename, ui::icons::Rename, L"✎");
        if (collapse) {
            ui::State state;
            state.hot = editorHovers[{icon.key, PartPin}];
            state.pressed = editorPress.of(editorId(icon.key, PartPin));
            ui::toggle(c, editorPart((int)k, PartPin), !inDrawerIcon(icon), state);
        }
    }
    ui::divider(c, 0, (float)r.right, r.bottom - m.footer);
    RECT foot{(LONG)(16 * s), (LONG)(r.bottom - m.footer), r.right - (LONG)(16 * s), r.bottom};
    c.text(collapse ? tr::pick(L"Ctrl+↑↓ order · Space panel/drawer · F2 rename · Esc close", L"Ctrl+↑↓ порядок · Пробел панель/ящик · F2 имя · Esc закрыть")
                    : tr::pick(L"Ctrl+↑↓ order · F2 rename · Esc close", L"Ctrl+↑↓ порядок · F2 имя · Esc закрыть"),
           foot, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::Hint));
    dc->PopLayer();
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
    editorSurface.end();
    if (!editorSurface.ok()) dropBitmaps();
}
static Icon* editorIcon(int row) {
    auto list = editorIcons();
    return row >= 0 && row < (int)list.size() ? list[row] : nullptr;
}
static void editorApply(int row, int part) {
    auto icon = editorIcon(row);
    if (!icon) return;
    auto key = icon->key;
    if (part == PartUp || part == PartDown) moveIcon(*icon, part == PartUp ? -1 : 1);
    else if (part == PartPin && collapse) togglePin(*icon);
    else if (part == PartRename) {
        openRename(*icon);
        return;
    }
    auto list = editorIcons(); // the selection follows the moved icon
    for (size_t k = 0; k < list.size(); ++k)
        if (list[k]->key == key) editorSel = (int)k;
    editorResize();
    InvalidateRect(editor, nullptr, FALSE);
}
static void destroyEditor() {
    if (!editor) return;
    editorFrames.stop();
    auto window = editor;
    editor = nullptr;
    editorSurface.detach();
    DestroyWindow(window);
}
static void closeEditor() {
    if (!editor || editorClosing) return;
    editorClosing = true;
    editorPress.up();
    wakeEditor();
}
static LRESULT CALLBACK editorProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (editorClosing && (m == WM_LBUTTONDOWN || m == WM_LBUTTONUP || m == WM_LBUTTONDBLCLK || m == WM_KEYDOWN)) return 0;
    switch (m) {
        case WM_TIMER:
            if (a == 9001) {
                editorFrames.ack();
                double now = vsync::nowMs();
                float dt = (float)std::clamp((now - editorLast) / 1000, 0.0, .05);
                editorLast = now;
                bool moving = motion::popupStep(editorOpen, !editorClosing, dt, ui::reducedMotion());
                moving |= editorPress.step(dt, ui::reducedMotion());
                for (auto& item : editorHovers) moving |= ui::approach(item.second, item.first == editorHot ? 1.f : 0.f, dt, ui::time::Hover);
                if (editorClosing && editorOpen == 0) { destroyEditor(); return 0; }
                InvalidateRect(w, nullptr, FALSE);
                if (!moving) { editorFrames.enable(false); editorLast = 0; }
            }
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            drawEditor();
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_MOUSEMOVE: {
            int row, part;
            editorHit(GET_X_LPARAM(b), GET_Y_LPARAM(b), row, part);
            if (row != editorHover || part != editorHoverPart) {
                editorHover = row;
                editorHoverPart = part;
                auto icon = editorIcon(row);
                editorHot = {icon ? icon->key : L"", part};
                editorHovers[editorHot];
                wakeEditor();
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            editorHover = editorHoverPart = -1;
            editorHot = {};
            wakeEditor();
            return 0;
        case WM_LBUTTONDOWN: {
            int row, part; editorHit(GET_X_LPARAM(b), GET_Y_LPARAM(b), row, part);
            if (auto icon = editorIcon(row)) { editorPress.down(editorId(icon->key, part)); SetCapture(w); wakeEditor(); }
            return 0;
        }
        case WM_CAPTURECHANGED: editorPress.up(); wakeEditor(); return 0;
        case WM_LBUTTONUP: {
            int row, part;
            editorHit(GET_X_LPARAM(b), GET_Y_LPARAM(b), row, part);
            auto icon = editorIcon(row);
            bool apply = icon && editorPress.held && editorPress.key == editorId(icon->key, part);
            editorPress.up(); if (GetCapture() == w) ReleaseCapture(); wakeEditor();
            if (!apply) return 0;
            editorSel = row;
            if (part > PartRow) editorApply(row, part);
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        }
        case WM_LBUTTONDBLCLK: {
            int row, part;
            editorHit(GET_X_LPARAM(b), GET_Y_LPARAM(b), row, part);
            if (row >= 0 && part == PartRow) editorApply(row, PartRename);
            return 0;
        }
        case WM_KEYDOWN: {
            int count = (int)editorIcons().size();
            bool ctrl = GetKeyState(VK_CONTROL) < 0;
            if (a == VK_ESCAPE) closeEditor();
            else if ((a == VK_UP || a == VK_DOWN) && ctrl) editorApply(editorSel, a == VK_UP ? PartUp : PartDown);
            else if ((a == VK_UP || a == VK_DOWN) && count) {
                editorSel = (editorSel + (a == VK_UP ? count - 1 : 1)) % count;
                InvalidateRect(w, nullptr, FALSE);
            } else if (a == VK_SPACE) editorApply(editorSel, PartPin);
            else if (a == VK_F2 || a == VK_RETURN) editorApply(editorSel, PartRename);
            return 0;
        }
        case WM_ACTIVATE:
            // Losing the focus closes the editor, except to its own rename box.
            if (LOWORD(a) == WA_INACTIVE && !renaming) PostMessageW(w, WM_CLOSE, 0, 0);
            return 0;
        case WM_CLOSE: closeEditor(); return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
static void openEditor() {
    if (!trayDirect) return; // the editor draws with the tray's Direct2D device
    if (editor) {
        if (editorClosing) { editorClosing = false; wakeEditor(); }
        SetForegroundWindow(editor);
        return;
    }
    closeDrawer();
    tip.hideNow();
    if (!editorClass) {
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          reinterpret_cast<LPCWSTR>(&editorProc), &editorInstance);
        WNDCLASSW wc{};
        wc.hInstance = editorInstance;
        wc.lpfnWndProc = editorProc;
        wc.lpszClassName = L"NotNow.TrayEditor";
        wc.style = CS_DBLCLKS;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        editorClass = RegisterClassW(&wc) != 0;
    }
    editor = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOREDIRECTIONBITMAP, L"NotNow.TrayEditor",
                             tr::pick(L"Tray icons", L"Значки на панели"), WS_POPUP, 0, 0, 100, 100, nullptr, nullptr,
                             editorInstance, nullptr);
    if (!editor) return;
    DWORD corner = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(editor, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof(corner));
    editorSel = 0;
    editorOpen = ui::reducedMotion() ? 1.f : 0.f;
    editorClosing = false;
    editorLast = 0;
    editorPress = {};
    editorHovers.clear(); editorIds.clear(); editorHot = {};
    editorHover = editorHoverPart = -1;
    editorResize();
    ShowWindow(editor, SW_SHOW);
    wakeEditor();
    AllowSetForegroundWindow(ASFW_ANY);
    SetForegroundWindow(editor);
    SetFocus(editor);
}
