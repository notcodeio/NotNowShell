#include <winsock2.h>
#include "common.hpp"
#include "paths.hpp"
#include "strings.hpp"
#include "ui_kit.hpp"
#include "ui_icons.hpp"
#include "vsync.hpp"
#include "flyout_frame.hpp"
#include "config_transaction.hpp"
#include "crash_handler.hpp"
#include "keyboard_model.hpp"
#include "uipi.hpp"
// The on-screen keyboard (the "Keyboard" tile of quick settings, `NotNowKeys.exe`): replaces osk.exe. A card with the five rows of
// keyboard_model.hpp, RU and EN, one-shot Shift/Ctrl/Alt/Win, Caps, hold-to-repeat on Backspace and the arrows. The window never takes
// the focus (WS_EX_NOACTIVATE, MA_NOACTIVATE): every key goes to the program the user was typing in, as SendInput. It opens at the bottom
// of the monitor under the cursor and remembers where it was dragged (`[keyboard] x=`, `y=`, `layout=`). "Minimize" leaves a button for it on the panel (the window becomes an ordinary minimized
// application: no tool-window and no-activate styles meanwhile); a click on it, or a second launch (the tile again), brings it back, and a
// second launch closes a visible one. The cross closes it for good.
static std::wstring configPath;
static const wchar_t* KeysClass = L"NotNow.Keys";
enum : UINT { WM_RESTORE = WM_APP + 1 };
enum : UINT_PTR { AnimTimer = 1, RepeatTimer = 2 };
static HWND window;
static HWND returnTo; // the program that had the focus when the keyboard was minimized: it gets the focus back on restore
static ui::Style style;
static render::Device device;
static render::HwndTarget target;
static flyouts::Placement placement;
static flyouts::Shown frameShown;
static vsync::Pump frames;
static int dpi = 96, panelWidth = 0, panelHeight = 0;
static bool closing = false, moving = false, minimized = false;
static double openedAt = 0, closingAt = 0, lastTick = 0;
static osk::State state;
static osk::Latin latin;            // the characters of the Windows layout behind the "EN" chip (filled by loadLatin)
static std::wstring latinName = L"EN"; // what that chip says: EN, DE, FR...
static bool adminNote = false;      // the program in front runs as administrator: Windows blocks our keys
static ui::Press press;
static int px(int n) { return MulDiv(n, dpi, 96); }
// The keyboard scales as a whole (keys, text, header): `zoom` is the width against the default width, the shape never changes.
static int baseDp = 1000;
static double zoom = 1.0;
constexpr double MinZoom = .6, MaxZoom = 2.0;
static int baseHeight = 0; // at zoom 1, in pixels of the current dpi
static int sc(int n) { return (int)lround(px(n) * zoom); }
static double nowMs() { return vsync::nowMs(); }
constexpr int Pad = 12, HeaderH = 34, HeaderGap = 8, KeyH = 42, Gap = 6, ButtonSide = 30, ChipW = 44;
// ---- Layout ---------------------------------------------------------------------------------------------------------------
struct Placed {
    osk::Key key;
    RECT box;
};
static std::vector<Placed> keys;
static std::vector<float> hot;
enum Target { None = -1, Ru = 1000, En, Minimize, Close };
static int hover = None, pressedTarget = None;
static float openVisibility() { return ui::popupVisible(openedAt, closingAt, closing, nowMs()); }
static void wake() {
    if (!frames.running()) frames.start(window, WM_TIMER, AnimTimer);
    frames.enable(true);
}
static void startClose() {
    if (closing) return;
    closing = true;
    closingAt = nowMs();
    wake();
}
// A Latin layout for the second chip: the layout of the program in front, else any installed Latin one (a Russian one cannot be it).
// The letters and the physical keys of its 47 positions are read with ToUnicodeEx, so German, French, Spanish... show their own keys.
static bool latinFrom(HKL layout, osk::Latin& out) {
    static const int firsts[4] = {0x29, 0x10, 0x1E, 0x2C}, counts[4] = {13, 13, 11, 10};
    auto scanAt = [&](int row, int i) { return row == 0 ? (i == 0 ? 0x29 : 1 + i) : row == 1 ? (i < 12 ? 0x10 + i : 0x2B) : firsts[row] + i; };
    bool latinLetters = false;
    out = osk::Latin{};
    for (int row = 0; row < 4; ++row)
        for (int i = 0; i < counts[row]; ++i) {
            UINT scan = (UINT)scanAt(row, i);
            UINT vk = MapVirtualKeyExW(scan, MAPVK_VSC_TO_VK, layout);
            out.vk[row][i] = (WORD)vk;
            for (int shifted = 0; shifted < 2; ++shifted) {
                BYTE state[256]{};
                if (shifted) state[VK_SHIFT] = 0x80;
                wchar_t text[8]{};
                int got = vk ? ToUnicodeEx(vk, scan, state, text, 8, 4, layout) : 0;
                if (got < 0) { // a dead key: read again to clear it, keep the US character
                    ToUnicodeEx(vk, scan, state, text, 8, 4, layout);
                    got = 0;
                }
                wchar_t ch = got == 1 && text[0] >= 32 ? text[0] : 0;
                (shifted ? out.shifted : out.base)[row][i] = ch;
                if (row >= 1 && row <= 3 && !shifted && ch && ch < 0x250 && iswalpha(ch)) latinLetters = true;
            }
        }
    out.valid = latinLetters;
    return latinLetters;
}
static void loadLatin() {
    HWND front = GetForegroundWindow();
    DWORD thread = front ? GetWindowThreadProcessId(front, nullptr) : 0;
    std::vector<HKL> candidates{GetKeyboardLayout(thread)};
    HKL list[32];
    int n = GetKeyboardLayoutList(32, list);
    for (int i = 0; i < n; ++i) candidates.push_back(list[i]);
    latin = osk::Latin{};
    latinName = L"EN";
    for (HKL layout : candidates) {
        osk::Latin found;
        if (!latinFrom(layout, found)) continue;
        latin = found;
        wchar_t code[16]{};
        if (GetLocaleInfoW(LOWORD((UINT_PTR)layout), LOCALE_SISO639LANGNAME, code, 16) && code[0]) {
            latinName = code;
            for (auto& c : latinName) c = (wchar_t)towupper(c);
        }
        break;
    }
    state.latin = latin.valid ? &latin : nullptr;
}
static void relayout() {
    keys.clear();
    int rowWidth = panelWidth - 2 * sc(Pad);
    int g = sc(Gap);
    double unit = (rowWidth - (osk::Columns - 1) * (double)g) / osk::Columns;
    int top = sc(Pad + HeaderH + HeaderGap);
    auto rows = osk::grid(state.lang, state.latin);
    for (int r = 0; r < (int)rows.size(); ++r) {
        int y = top + r * (sc(KeyH) + g);
        for (auto& cell : rows[r]) {
            int x = sc(Pad) + (int)lround(cell.column * (unit + g));
            int w = (int)lround(cell.key.span * unit + (cell.key.span - 1) * g);
            int h = sc(KeyH), yy = y;
            if (cell.key.stack) {
                h = (sc(KeyH) - g) / 2;
                if (cell.key.stack == 2) yy = y + h + g;
            }
            keys.push_back({cell.key, RECT{x, yy, x + w, yy + h}});
        }
    }
    hot.assign(keys.size(), 0.f);
    panelHeight = top + (int)rows.size() * sc(KeyH) + ((int)rows.size() - 1) * g + sc(Pad);
}
struct Header {
    RECT ru, en, minimize, close;
};
static Header header() {
    int right = panelWidth - sc(Pad);
    int top = sc(Pad) + (sc(HeaderH) - sc(ButtonSide)) / 2, bottom = top + sc(ButtonSide);
    Header h;
    h.close = {right - sc(ButtonSide), top, right, bottom};
    h.minimize = {h.close.left - sc(6) - sc(ButtonSide), top, h.close.left - sc(6), bottom};
    int chips = h.minimize.left - sc(12);
    h.en = {chips - sc(ChipW), top + sc(2), chips, bottom - sc(2)};
    h.ru = {h.en.left - sc(ChipW), top + sc(2), h.en.left, bottom - sc(2)};
    return h;
}
static int hit(int x, int y) {
    POINT p{x, y};
    auto h = header();
    if (PtInRect(&h.ru, p)) return Ru;
    if (PtInRect(&h.en, p)) return En;
    if (PtInRect(&h.minimize, p)) return Minimize;
    if (PtInRect(&h.close, p)) return Close;
    for (int i = 0; i < (int)keys.size(); ++i)
        if (PtInRect(&keys[i].box, p)) return i;
    return None;
}
static void applyGeometry() {
    if (moving || minimized) return;
    float visible = openVisibility();
    frameShown.apply(window, flyouts::frame(placement, visible, panelWidth, panelHeight, panelHeight, dpi), visible, true);
}
// ---- Sending ----------------------------------------------------------------------------------------------------------------
static void send(const std::vector<osk::Stroke>& strokes) {
    std::vector<INPUT> input;
    for (auto& s : strokes) {
        INPUT in{};
        in.type = INPUT_KEYBOARD;
        if (s.unicode) {
            in.ki.wScan = (WORD)s.ch;
            in.ki.dwFlags = KEYEVENTF_UNICODE | (s.up ? KEYEVENTF_KEYUP : 0);
        } else {
            in.ki.wVk = s.vk;
            in.ki.wScan = (WORD)MapVirtualKeyW(s.vk, MAPVK_VK_TO_VSC);
            in.ki.dwFlags = (s.extended ? KEYEVENTF_EXTENDEDKEY : 0) | (s.up ? KEYEVENTF_KEYUP : 0);
        }
        input.push_back(in);
    }
    if (input.empty()) return;
    bool blocked = uipi::blocksInput(GetForegroundWindow()); // a program run as administrator ignores our keys: say so in the title
    if (blocked != adminNote) {
        adminNote = blocked;
        InvalidateRect(window, nullptr, FALSE);
    }
    if (!blocked) SendInput((UINT)input.size(), input.data(), sizeof(INPUT));
}
static void tap(int index) {
    if (index < 0 || index >= (int)keys.size()) return;
    send(osk::press(state, keys[index].key));
    InvalidateRect(window, nullptr, FALSE);
}
static void setLanguage(osk::Lang lang) {
    if (state.lang == lang) return;
    state.lang = lang;
    relayout();
    writeConfigValue(configPath.c_str(), L"keyboard", L"layout", lang == osk::Lang::Ru ? L"ru" : L"en");
    InvalidateRect(window, nullptr, FALSE);
}
static void savePosition() {
    RECT r;
    if (!GetWindowRect(window, &r)) return;
    placement.x = r.left;
    placement.y = r.bottom;
    ConfigTransaction tx(configPath.c_str());
    if (tx.begin() && tx.write(L"keyboard", L"x", std::to_wstring(r.left)) && tx.write(L"keyboard", L"y", std::to_wstring(r.top)) &&
        tx.write(L"keyboard", L"scale", std::to_wstring((int)lround(zoom * 100))))
        tx.commit();
}
// ---- Drawing ----------------------------------------------------------------------------------------------------------------
static void headerButton(const ui::Canvas& c, const RECT& r, int id, wchar_t glyph, const wchar_t* fallback) {
    float s = style.s * (float)zoom;
    auto box = ui::pressedBox(render::rect(r), press.of(id), s);
    float amount = hover == id ? 1.f : 0.f;
    c.fill(box, ui::radius::Button, c.fg(.06f + .06f * amount));
    ui::pressShade(c, box, ui::radius::Button, press.of(id));
    auto ink = render::color(style.muted);
    RECT cell = r;
    ui::icons::draw(c, glyph, render::rect(cell), ink, fallback, 12.f * (float)zoom);
}
static void drawContent(ID2D1RenderTarget* rt) {
    ui::Canvas c{rt, device.write, style};
    float s = style.s * (float)zoom;
    // title: the diamond of the panel and the name in the accent
    float cy = (float)(sc(Pad) + sc(HeaderH) / 2);
    float cx = (float)sc(Pad + 12);
    ID2D1SolidColorBrush* brush = nullptr;
    rt->CreateSolidColorBrush(c.accent(), &brush);
    if (brush) {
        rt->SetTransform(D2D1::Matrix3x2F::Rotation(45.f, D2D1::Point2F(cx, cy)));
        float outer = 4.6f * s, inner = 2.1f * s;
        rt->DrawRectangle(D2D1::RectF(cx - outer, cy - outer, cx + outer, cy + outer), brush, 1.6f * s);
        rt->FillRectangle(D2D1::RectF(cx - inner, cy - inner, cx + inner, cy + inner), brush);
        rt->SetTransform(D2D1::Matrix3x2F::Identity());
        render::release(brush);
    }
    RECT title{sc(Pad + 28), sc(Pad), sc(Pad + 200), sc(Pad + HeaderH)};
    if (adminNote)
        c.text(tr::pick(L"Admin window: keys are blocked", L"Окно от администратора: клавиши заблокированы"), RECT{title.left, title.top, title.right + sc(100), title.bottom}, 12.f * (float)zoom,
               DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(style.warning));
    else c.text(tr::pick(L"Keyboard", L"Клавиатура"), title, 14.f * (float)zoom, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.accent());
    // RU | EN
    auto h = header();
    RECT group{h.ru.left - sc(3), h.ru.top - sc(3), h.en.right + sc(3), h.en.bottom + sc(3)};
    c.fill(render::rect(group), ui::radius::Button + 1, c.fg(.06f));
    for (auto [r, id, lang, name] : {std::make_tuple(h.ru, (int)Ru, osk::Lang::Ru, L"RU"), std::make_tuple(h.en, (int)En, osk::Lang::En, latinName.c_str())}) {
        bool on = state.lang == lang;
        auto box = ui::pressedBox(render::rect(r), press.of(id), s);
        if (on) c.fill(box, ui::radius::Button, c.accent(.22f));
        else if (hover == id) c.fill(box, ui::radius::Button, c.fg(.06f));
        ui::pressShade(c, box, ui::radius::Button, press.of(id));
        c.text(name, r, 12.f * (float)zoom, DWRITE_FONT_WEIGHT_NORMAL, on ? c.accent() : render::color(style.muted), DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    headerButton(c, h.minimize, Minimize, ui::icons::Minimize, L"–");
    headerButton(c, h.close, Close, ui::icons::CloseWindow, L"×");
    { // the corner that resizes (all edges do): three short strokes, as on any resizable window
        RECT cr;
        GetClientRect(window, &cr);
        float gx = (float)cr.right - 5 * s, gy = (float)cr.bottom - 5 * s;
        for (int i = 1; i <= 3; ++i)
            c.line(D2D1::Point2F(gx - i * 3.5f * s, gy), D2D1::Point2F(gx, gy - i * 3.5f * s), c.fg(.22f), std::max(1.f, s * .8f));
    }
    // keys
    for (int i = 0; i < (int)keys.size(); ++i) {
        auto& k = keys[i].key;
        bool on = osk::latched(k, state);
        bool plain = k.kind == osk::Kind::Char || (k.kind == osk::Kind::Special && k.vk == VK_SPACE);
        bool enter = k.kind == osk::Kind::Special && k.vk == VK_RETURN;
        float held = press.of(i);
        auto box = ui::pressedBox(render::rect(keys[i].box), held, s);
        D2D1_COLOR_F fillColor = on ? c.accent(.22f) : enter ? c.accent(.20f) : c.fg((plain ? .07f : .11f) + .06f * hot[i]);
        c.fill(box, ui::radius::Button, fillColor);
        c.stroke(box, ui::radius::Button, on ? c.accent(.5f) : c.fg(.07f));
        ui::pressShade(c, box, ui::radius::Button, held);
        std::wstring label = k.kind == osk::Kind::Char ? std::wstring(1, osk::character(k, state)) : std::wstring(k.label);
        float size = (plain ? 15.f : enter ? 13.f : 12.f) * (float)zoom;
        D2D1_COLOR_F ink = on || enter ? c.accent() : plain ? c.fg() : render::color(style.muted);
        if (!label.empty()) c.text(label, keys[i].box, size, DWRITE_FONT_WEIGHT_NORMAL, ink, DWRITE_TEXT_ALIGNMENT_CENTER);
        if (on) { // latched: the same mark as the current workspace on the panel
            float mid = (box.left + box.right) / 2, w = 6 * s;
            c.fill(D2D1::RectF(mid - w, box.bottom - 5 * s, mid + w, box.bottom - 3 * s), 1.f, c.accent());
        }
    }
}
static void draw() {
    RECT r;
    GetClientRect(window, &r);
    auto rt = target.begin(device, window);
    if (!rt) return;
    ui::Canvas c{rt, device.write, style};
    rt->Clear(render::color(style.bg));
    ui::card(c, render::rect(r));
    drawContent(rt);
    target.end();
}
static void step() {
    double now = nowMs();
    float dt = lastTick ? (float)std::min((now - lastTick) / 1000.0, .05) : .016f;
    lastTick = now;
    bool busy = ui::popupMoving(openedAt, closingAt, closing, now);
    for (int i = 0; i < (int)hot.size(); ++i) busy |= ui::approach(hot[i], hover == i ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= press.step(dt, ui::reducedMotion());
    applyGeometry();
    InvalidateRect(window, nullptr, FALSE);
    if (ui::popupGone(openedAt, closingAt, closing, now)) {
        DestroyWindow(window);
        return;
    }
    if (!busy) {
        frames.enable(false);
        lastTick = 0;
    }
}
// ---- Window -----------------------------------------------------------------------------------------------------------------
static void setHover(int now) {
    if (hover == now) return;
    hover = now;
    wake();
}
static void minimizeWindow() {
    minimized = true;
    KillTimer(window, RepeatTimer);
    returnTo = GetForegroundWindow();
    if (returnTo == window) returnTo = nullptr;
    ShowWindow(window, SW_HIDE);
    auto ex = GetWindowLongPtrW(window, GWL_EXSTYLE); // a listed application meanwhile, so the panel shows a button
    SetWindowLongPtrW(window, GWL_EXSTYLE, (ex & ~(LONG_PTR)(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) | WS_EX_APPWINDOW);
    ShowWindow(window, SW_SHOWMINNOACTIVE);
}
static void restoreWindow() {
    bool wasMinimized = minimized;
    minimized = false;
    if (IsIconic(window)) ShowWindow(window, SW_SHOWNOACTIVATE); // a second launch: not yet restored by the panel
    ShowWindow(window, SW_HIDE); // the styles go back while it is hidden, so the panel button goes too
    auto ex = GetWindowLongPtrW(window, GWL_EXSTYLE);
    SetWindowLongPtrW(window, GWL_EXSTYLE, (ex & ~(LONG_PTR)WS_EX_APPWINDOW) | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE);
    closing = false;
    openedAt = nowMs();
    frameShown = {};
    applyGeometry();
    ShowWindow(window, SW_SHOWNA);
    SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    if (wasMinimized && returnTo && IsWindow(returnTo)) SetForegroundWindow(returnTo); // the panel button activated us: typing goes on where it was
    wake();
}
static LRESULT CALLBACK proc(HWND w, UINT message, WPARAM a, LPARAM b) {
    switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            draw();
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE; // typing goes on in the program the keys are for
        case WM_NCCALCSIZE:
            if (a) return 0; // the whole window is client; the thick frame only gives the resize borders
            break;
        case WM_NCHITTEST: {
            POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            RECT wr;
            GetWindowRect(w, &wr);
            int edge = px(6);
            bool left = p.x < wr.left + edge, right = p.x >= wr.right - edge, top = p.y < wr.top + edge, bottom = p.y >= wr.bottom - edge;
            if (top && left) return HTTOPLEFT;
            if (top && right) return HTTOPRIGHT;
            if (bottom && left) return HTBOTTOMLEFT;
            if (bottom && right) return HTBOTTOMRIGHT;
            if (left) return HTLEFT;
            if (right) return HTRIGHT;
            if (top) return HTTOP;
            if (bottom) return HTBOTTOM;
            ScreenToClient(w, &p);
            if (p.y >= 0 && p.y < sc(Pad + HeaderH) && hit(p.x, p.y) == None) return HTCAPTION; // the empty part of the title row moves it
            return HTCLIENT;
        }
        case WM_GETMINMAXINFO: {
            auto info = (MINMAXINFO*)b;
            info->ptMinTrackSize.x = (int)lround(px(baseDp) * MinZoom);
            info->ptMinTrackSize.y = (int)lround(baseHeight * MinZoom);
            return 0;
        }
        case WM_SIZING: { // the shape stays: the width (or, on the top and bottom edges, the height) sets the size of the whole keyboard
            auto r = (RECT*)b;
            MONITORINFO mi{sizeof(mi)};
            GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &mi);
            double wanted = (a == WMSZ_TOP || a == WMSZ_BOTTOM) ? (r->bottom - r->top) * (double)px(baseDp) / std::max(1, baseHeight) : (double)(r->right - r->left);
            double most = std::min(px(baseDp) * MaxZoom, (double)(mi.rcWork.right - mi.rcWork.left));
            panelWidth = (int)lround(std::clamp(wanted, px(baseDp) * MinZoom, most));
            zoom = panelWidth / (double)px(baseDp);
            relayout();
            bool atLeft = a == WMSZ_LEFT || a == WMSZ_TOPLEFT || a == WMSZ_BOTTOMLEFT, atTop = a == WMSZ_TOP || a == WMSZ_TOPLEFT || a == WMSZ_TOPRIGHT;
            if (atLeft) r->left = r->right - panelWidth; else r->right = r->left + panelWidth;
            if (atTop) r->top = r->bottom - panelHeight; else r->bottom = r->top + panelHeight;
            InvalidateRect(w, nullptr, FALSE);
            return TRUE;
        }
        case WM_ENTERSIZEMOVE: moving = true; return 0;
        case WM_EXITSIZEMOVE:
            moving = false;
            frameShown = {}; // what was given to Windows is stale now
            savePosition();
            return 0;
        case WM_DPICHANGED: {
            dpi = HIWORD(a);
            style.init(configPath.c_str(), dpi);
            panelWidth = (int)lround(px(baseDp) * zoom);
            relayout();
            frameShown = {};
            if (auto r = (RECT*)b) SetWindowPos(w, nullptr, r->left, r->top, panelWidth, panelHeight, SWP_NOZORDER | SWP_NOACTIVATE);
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        }
        case WM_TIMER:
            if (a == AnimTimer) {
                frames.ack();
                step();
            } else if (a == RepeatTimer) {
                SetTimer(w, RepeatTimer, 40, nullptr);
                if (pressedTarget >= 0) tap(pressedTarget);
            }
            return 0;
        case WM_RESTORE: restoreWindow(); return 0;
        case WM_SIZE:
            if (minimized && a == SIZE_RESTORED) PostMessageW(w, WM_RESTORE, 0, 0); // the panel button restored it
            break;
        case WM_MOUSEMOVE: {
            setHover(hit(GET_X_LPARAM(b), GET_Y_LPARAM(b)));
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            setHover(None);
            return 0;
        case WM_LBUTTONDOWN: {
            int t = hit(GET_X_LPARAM(b), GET_Y_LPARAM(b));
            if (t == None) return 0;
            pressedTarget = t;
            press.down(t);
            SetCapture(w);
            if (t >= 0 && t < (int)keys.size()) {
                tap(t);
                if (keys[t].key.repeats) SetTimer(w, RepeatTimer, 450, nullptr);
            }
            wake();
            return 0;
        }
        case WM_LBUTTONUP: {
            KillTimer(w, RepeatTimer);
            int released = hit(GET_X_LPARAM(b), GET_Y_LPARAM(b)), t = pressedTarget;
            pressedTarget = None;
            press.up();
            if (GetCapture() == w) ReleaseCapture();
            if (t == None || t < (int)keys.size() || released != t) { wake(); return 0; } // a key acted when it went down
            if (t == Ru) setLanguage(osk::Lang::Ru);
            else if (t == En) {
                loadLatin(); // the layout in front may have changed since the keyboard opened
                state.lang == osk::Lang::En ? relayout() : setLanguage(osk::Lang::En);
            }
            else if (t == Minimize) minimizeWindow();
            else if (t == Close) startClose();
            wake();
            return 0;
        }
        case WM_CAPTURECHANGED:
            KillTimer(w, RepeatTimer);
            pressedTarget = None;
            press.up();
            return 0;
        case WM_CLOSE: startClose(); return 0;
        case WM_DESTROY:
            frames.stop();
            KillTimer(w, RepeatTimer);
            render::release(target.target);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(w, message, a, b);
}
// Where it opens: the place it was dragged to if that is still on a screen, else the bottom middle of the work area under the cursor.
static flyouts::Placement openingPlace(const MONITORINFO& work) {
    flyouts::Placement p;
    p.anchoredTop = false;
    int workW = work.rcWork.right - work.rcWork.left;
    p.x = work.rcWork.left + (workW - panelWidth) / 2;
    p.y = work.rcWork.bottom - px(12);
    auto sx = ini(configPath.c_str(), L"keyboard", L"x", L""), sy = ini(configPath.c_str(), L"keyboard", L"y", L"");
    if (!sx.empty() && !sy.empty()) {
        int x = (int)wcstol(sx.c_str(), nullptr, 10), y = (int)wcstol(sy.c_str(), nullptr, 10);
        RECT r{x, y, x + panelWidth, y + panelHeight};
        MONITORINFO saved{sizeof(saved)};
        HMONITOR monitor = MonitorFromRect(&r, MONITOR_DEFAULTTONULL);
        RECT header{x, y, x + panelWidth, y + px(Pad + HeaderH)};
        if (monitor && GetMonitorInfoW(monitor, &saved) && MonitorFromRect(&header, MONITOR_DEFAULTTONULL)) {
            p.x = x;
            p.y = y + panelHeight;
        }
    }
    return p;
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    crash::install(L"NotNowKeys", &configPath);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t path[32768];
    GetModuleFileNameW(nullptr, path, 32768);
    configPath = path;
    configPath.resize(configPath.find_last_of(L"\\/"));
    configPath += L"\\notnow.ini";
    int argc = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (args) {
        for (int i = 1; i < argc; ++i)
            if (!wcscmp(args[i], L"--config") && i + 1 < argc) configPath = args[++i];
        LocalFree(args);
    }
    crash::testFault();
    if (auto open = FindWindowW(KeysClass, nullptr)) { // a second launch: a minimized keyboard comes back, an open one closes
        PostMessageW(open, IsWindowVisible(open) && !IsIconic(open) ? WM_CLOSE : WM_RESTORE, 0, 0);
        if (SUCCEEDED(com)) CoUninitialize();
        return 0;
    }
    tr::setLanguage(ini(configPath.c_str(), L"ui", L"language", L"auto"));
    target.software = true;
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = KeysClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)); // the program's own icon in the title bar, taskbar and Alt+Tab
    RegisterClassW(&wc);
    POINT cursor{};
    GetCursorPos(&cursor);
    MONITORINFO work{sizeof(work)};
    GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY), &work);
    window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED, KeysClass,
                             tr::pick(L"NotNow Shell — keyboard", L"NotNow Shell — клавиатура"), WS_POPUP | WS_THICKFRAME, work.rcWork.left, work.rcWork.top, 100, 100,
                             nullptr, nullptr, instance, nullptr);
    if (!window) {
        if (SUCCEEDED(com)) CoUninitialize();
        return 1;
    }
    dpi = GetDpiForWindow(window);
    style.init(configPath.c_str(), dpi);
    baseDp = std::clamp(MulDiv((int)(work.rcWork.right - work.rcWork.left), 96, dpi) / 2, 760, 1000);
    zoom = 1.0;
    panelWidth = px(baseDp);
    loadLatin();
    relayout();
    baseHeight = panelHeight; // the shape every size keeps
    // The size the user gave it last time (percent of the default width), never wider than the screen.
    zoom = std::clamp(wcstol(ini(configPath.c_str(), L"keyboard", L"scale", L"100").c_str(), nullptr, 10) / 100.0, MinZoom, MaxZoom);
    zoom = std::min(zoom, (work.rcWork.right - work.rcWork.left) / (double)px(baseDp));
    panelWidth = (int)lround(px(baseDp) * zoom);
    state.lang = ini(configPath.c_str(), L"keyboard", L"layout", tr::russian() ? L"ru" : L"en") == L"en" ? osk::Lang::En : osk::Lang::Ru;
    relayout();
    DWORD corner = ui::radius::windowCorners(); // as round as the cards inside ([appearance] cornerRadius)
    DwmSetWindowAttribute(window, 33, &corner, sizeof(corner));
    COLORREF border = ui::blend(style.bg, style.fg, (int)(ui::alpha::Border * 100));
    DwmSetWindowAttribute(window, 34, &border, sizeof(border));
    placement = openingPlace(work);
    openedAt = nowMs();
    applyGeometry();
    ShowWindow(window, SW_SHOWNA);
    wake();
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (SUCCEEDED(com)) CoUninitialize();
    return 0;
}
