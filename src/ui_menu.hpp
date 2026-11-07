#pragma once
// NotNow Shell popup menu: a Direct2D window that replaces TrackPopupMenu for the panel and task menus.
// Rows with a glyph, a right-aligned detail (hotkey), separators, one level of submenus, keyboard control
// (arrows, Home/End, Enter, Space, Right/Left, Esc), dismissal by a click outside, placement beside the panel
// bar on any edge. `popup()` runs its own message loop and returns the chosen id (0 = nothing chosen), like
// TrackPopupMenu with TPM_RETURNCMD. When Direct2D is unavailable it falls back to a native menu of the same items.
#include <functional>
#include "ui_kit.hpp"
#include "vsync.hpp"
#include "glyphs.hpp"
#include "accessibility_types.hpp"

namespace ui {
struct MenuItem {
    int id = 0;
    std::wstring label, detail;
    glyphs::Kind glyph = glyphs::Kind::None;
    bool separator = false, disabled = false, danger = false;
    bool info = false; // plain text in the card ("Why is this window here?"): drawn at full ink, never selectable
    bool stays = false; // with MenuPlacement::onStay: a click calls it and the menu stays open (a ticked list)
    std::vector<MenuItem> sub;
    std::wstring description;
    static MenuItem line() {
        MenuItem item;
        item.separator = true;
        return item;
    }
};
struct MenuPlacement {
    POINT at{};     // pointer position in screen pixels
    RECT avoid{};   // panel bar in screen pixels; the menu opens on the side facing the screen centre
    bool hasAvoid = false;
    RECT beside{};  // for submenus: the row in the parent; the menu opens to the right of the parent (left if it does not fit)
    RECT parent{};
    bool hasBeside = false;
    bool aboveRight = false; // `at` is the top-right corner of a button: the card opens above it, right edges aligned
    // A click on a `stays` row calls this with the row's id and the live list (change `detail`/`label` of rows here); the menu redraws and stays.
    std::function<void(int, std::vector<MenuItem>&)> onStay;
};
namespace menu_detail {
constexpr UINT_PTR Tick = 1;
struct Menu {
    const std::vector<MenuItem>* items = nullptr;
    std::vector<MenuItem> live; // copy of the list the caller may change through `onStay`
    std::function<void(int, std::vector<MenuItem>&)> onStay;
    Style st;
    render::Device* device = nullptr;
    render::Surface surface;
    HWND window = nullptr;
    std::vector<RECT> rows; // client coordinates
    std::vector<float> hot;
    Press press; // the row under the held button (the ui::press rule); the menu acts on release
    RECT card{};
    int sel = -1, margin = 0, result = 0;
    int scroll = 0, maxScroll = 0, viewTop = 0, viewBottom = 0; // a list taller than the screen scrolls inside the card (wheel, arrows)
    float open = 0.f;
    bool closing = false; // dismissed without a choice: the card fades out before the window goes
    bool done = false, closeAll = false, childOpen = false, indent = false, nested = false;
    bool anchorBottom = false, anchorRight = false; // corner of the card the animation grows from
    bool horizontal = false;
    double last = 0;
    vsync::Pump frames; // animation ticks at the display refresh rate (a 15 ms timer is capped at 64 Hz)
    // Submenus open on hover. A nested menu knows its parent and the row it came from: pointing at another row of
    // the parent closes it and hands that row back (`returnRow`), as in the Windows menus.
    Menu* parent = nullptr;
    int parentRow = -1, returnRow = -1, hoverRow = -1;
    POINT lastOnParentRow{-1, -1}; // screen: where the pointer last was on the parent row that opened this submenu (the safe triangle starts there)
    a11y::Bridge accessible;
    glass::Backdrop backdrop; // blur behind the card while Style::glass is on
};
inline bool selectable(const MenuItem& item) { return !item.separator && !item.disabled && !item.info; }
inline void accessibilitySync(Menu& menu) {
    std::vector<a11y::Item> items;
    for (size_t index = 0; index < menu.items->size(); ++index) {
        const auto& item = (*menu.items)[index];
        LONG state = selectable(item) ? STATE_SYSTEM_FOCUSABLE : STATE_SYSTEM_UNAVAILABLE;
        if (!item.sub.empty()) state |= STATE_SYSTEM_HASPOPUP;
        if (item.detail == L"✓") state |= STATE_SYSTEM_CHECKED;
        RECT shown = menu.rows[index];
        OffsetRect(&shown, 0, -menu.scroll);
        items.push_back({(LONG)index + 1, item.separator ? ROLE_SYSTEM_SEPARATOR : ROLE_SYSTEM_MENUITEM, state,
                         selectable(item) ? (UINT)(a11y::Focus | a11y::Activate) : 0, shown,
                         item.label.c_str(), item.detail.c_str(), (item.description.empty() ? item.detail : item.description).c_str(), item.label.c_str(), L""});
    }
    a11y::View view;
    view.active = !menu.done && !menu.childOpen; view.role = ROLE_SYSTEM_MENUPOPUP;
    view.name = L"NotNow Shell"; view.items = items.data(); view.count = (UINT)items.size(); view.focus = menu.sel + 1;
    menu.accessible.update(view);
}
inline void reveal(Menu& m) {
    if (m.maxScroll <= 0 || m.sel < 0 || m.sel >= (int)m.rows.size()) return;
    const RECT& r = m.rows[m.sel];
    if (r.top - m.scroll < m.viewTop) m.scroll = r.top - m.viewTop;
    else if (r.bottom - m.scroll > m.viewBottom) m.scroll = r.bottom - m.viewBottom;
    m.scroll = std::clamp(m.scroll, 0, m.maxScroll);
}
inline void step(Menu& m, int direction) {
    int n = (int)m.items->size();
    int i = m.sel;
    for (int k = 0; k < n; ++k) {
        i = i < 0 ? (direction > 0 ? 0 : n - 1) : (i + direction + n) % n;
        if (selectable((*m.items)[i])) {
            m.sel = i;
            reveal(m);
            return;
        }
    }
}
inline void wake(Menu& m) {
    accessibilitySync(m);
    m.last = vsync::nowMs();
    if (!m.frames.running()) m.frames.start(m.window, WM_TIMER, Tick);
    m.frames.enable(true);
}
inline void paint(Menu& m) {
    auto dc = m.surface.begin();
    if (!dc) return;
    Canvas c{dc, m.device->write, m.st};
    float s = m.st.s, shown = ease(m.open);
    auto card = render::rect(m.card);
    // The card fades in while sliding the shared distance from the edge it hangs from (below the anchor: from above).
    float offset = popupOffset(shown, s);
    dc->SetTransform(D2D1::Matrix3x2F::Translation(m.horizontal ? (m.anchorRight ? offset : -offset) : 0,
                                                m.horizontal ? 0 : (m.anchorBottom ? offset : -offset)));
    dc->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                         D2D1::IdentityMatrix(), shown),
                  nullptr);
    if (m.st.glass) {
        // The blur is a window of its own under this one (glass.hpp); it appears once the card is mostly visible and goes at once on close.
        if (shown > .5f && !m.closing) {
            RECT frame{};
            GetWindowRect(m.window, &frame);
            m.backdrop.place(m.window, RECT{frame.left + m.card.left, frame.top + m.card.top, frame.left + m.card.right, frame.top + m.card.bottom},
                             m.st.bg);
        } else
            m.backdrop.hide();
        glass::decorate(dc, card, glass::Radius * s, m.st.bg, s, .22f);
    } else {
        c.fill(card, radius::Card, render::color(m.st.bg, skin::cardAlpha(m.st.popupOpacity)));
        c.stroke(card, radius::Card, c.fg(alpha::Border));
    }
    float iconSize = 18 * s, pad = space::Medium * s;
    bool scrolls = m.maxScroll > 0;
    if (scrolls) dc->PushAxisAlignedClip(D2D1::RectF(card.left, (float)m.viewTop, card.right, (float)m.viewBottom), D2D1_ANTIALIAS_MODE_ALIASED);
    for (size_t i = 0; i < m.items->size(); ++i) {
        const auto& item = (*m.items)[i];
        auto r = render::rect(m.rows[i]);
        r.top -= (float)m.scroll;
        r.bottom -= (float)m.scroll;
        if (scrolls && (r.bottom < (float)m.viewTop || r.top > (float)m.viewBottom)) continue;
        if (item.separator) {
            divider(c, r.left + pad, r.right - pad, (r.top + r.bottom) / 2);
            continue;
        }
        State state;
        state.hot = m.hot[i];
        state.disabled = item.disabled;
        state.pressed = m.press.of((int)i);
        auto titleRow = r;
        // clarity fills the selected row with the accent: everything drawn on it takes the on-accent colour
        bool lit = m.st.filled((int)i == m.sel) && !item.danger && !item.disabled;
        if (!item.description.empty()) {
            row(c, r, L"", L"", nullptr, (int)i == m.sel, state, item.danger);
            titleRow.bottom = titleRow.top + 30 * s;
            state.hot = 0;
            state.pressed = 0.f;
        }
        // A "✓" detail marks an active option and is drawn as a vector tick; other details are hotkeys or values.
        bool ticked = item.detail == L"✓";
        row(c, titleRow, item.label, ticked ? std::wstring() : item.detail, nullptr,
            (item.description.empty() || lit) && (int)i == m.sel, state, item.danger, m.indent ? iconSize + pad * .5f : 0.f);
        if (!item.description.empty()) {
            RECT description{(LONG)(r.left + pad), (LONG)(titleRow.bottom), (LONG)(r.right - pad), (LONG)(r.bottom - 4*s)};
            c.paragraph(item.description, description, font::Caption, c.ink(c.fg(item.disabled ? .25f : alpha::Hint), lit));
        }
        if (item.glyph != glyphs::Kind::None) {
            auto ink = item.danger ? render::color(m.st.danger) : c.ink(c.fg(item.disabled ? .35f : .8f), lit);
            float cy = (titleRow.top + titleRow.bottom) / 2;
            glyphs::draw(dc, m.device->d2dFactory, item.glyph,
                         D2D1::RectF(r.left + pad, cy - iconSize / 2, r.left + pad + iconSize, cy + iconSize / 2), s * .8f, ink);
        }
        if (ticked) {
            float cx = r.right - pad - 6 * s, cy = (r.top + r.bottom) / 2;
            auto ink = lit ? c.onAccent() : c.accent(item.disabled ? .4f : 1.f);
            c.line(D2D1::Point2F(cx - 5 * s, cy), D2D1::Point2F(cx - 1.5f * s, cy + 3.5f * s), ink, 1.8f * s);
            c.line(D2D1::Point2F(cx - 1.5f * s, cy + 3.5f * s), D2D1::Point2F(cx + 5 * s, cy - 4 * s), ink, 1.8f * s);
        }
        if (!item.sub.empty()) chevron(c, r.right - pad - 2 * s, (r.top + r.bottom) / 2, true, c.ink(c.fg(.6f), lit));
    }
    if (scrolls) {
        dc->PopAxisAlignedClip();
        // A thin thumb on the right edge shows that the list goes on.
        float track = (float)(m.viewBottom - m.viewTop), content = track + (float)m.maxScroll;
        float thumb = std::max(24 * s, track * track / content);
        float top = (float)m.viewTop + (track - thumb) * (float)m.scroll / (float)m.maxScroll;
        c.fill(D2D1::RectF(card.right - 6 * s, top, card.right - 3 * s, top + thumb), 1.5f, c.fg(.35f));
    }
    dc->PopLayer();
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
    m.surface.end();
}
inline int rowAt(const Menu& m, int x, int y) {
    if (m.maxScroll > 0 && (y < m.viewTop || y > m.viewBottom)) return -1;
    POINT p{x, y + m.scroll};
    for (size_t i = 0; i < m.rows.size(); ++i)
        if (PtInRect(&m.rows[i], p) && selectable((*m.items)[i])) return (int)i;
    return -1;
}
inline int run(render::Device& device, const Style& st, HWND owner, const std::vector<MenuItem>& items,
               const MenuPlacement& where, bool* closeAll, Menu* parent = nullptr, int parentRow = -1);
constexpr UINT_PTR HoverTimer = 2;
constexpr UINT HoverDelayMs = 100; // short enough to feel immediate, long enough not to flash while passing over a row
// Selects `index` and, when it has a submenu, opens that after the hover delay.
inline void hoverRow(Menu& m, int index) {
    m.sel = index;
    m.hoverRow = index >= 0 && !(*m.items)[index].sub.empty() ? index : -1;
    if (m.hoverRow >= 0) SetTimer(m.window, HoverTimer, HoverDelayMs, nullptr);
    else KillTimer(m.window, HoverTimer);
    wake(m);
}
inline void activate(Menu& m, int index) {
    if (index < 0 || index >= (int)m.items->size()) return;
    const auto& item = (*m.items)[index];
    if (!selectable(item)) return;
    if (item.stays && m.onStay) {
        m.onStay(item.id, m.live);
        wake(m);
        return;
    }
    if (item.sub.empty()) {
        m.result = item.id;
        m.done = true;
        return;
    }
    // Submenu: its own loop on top of this one.
    RECT window{};
    GetWindowRect(m.window, &window);
    MenuPlacement where;
    where.hasBeside = true;
    where.beside = {window.left + m.rows[index].left, window.top + m.rows[index].top - m.scroll, window.left + m.rows[index].right,
                    window.top + m.rows[index].bottom - m.scroll};
    where.parent = {window.left + m.card.left, window.top + m.card.top, window.left + m.card.right, window.top + m.card.bottom};
    KillTimer(m.window, HoverTimer);
    m.hoverRow = -1;
    m.childOpen = true;
    m.returnRow = -1;
    accessibilitySync(m);
    bool all = false;
    int id = run(*m.device, m.st, m.window, item.sub, where, &all, &m, index);
    m.childOpen = false;
    if (id < 0) id = 0;
    if (id || all) {
        m.result = id;
        m.closeAll = all;
        m.done = true;
        return;
    }
    SetCapture(m.window);
    SetForegroundWindow(m.window);
    if (m.returnRow >= 0) hoverRow(m, m.returnRow); // the pointer moved to another row of this menu
    else wake(m);
}
// True while the pointer crosses the gap between the parent row and this submenu inside the triangle spanned by its last
// position on that row and the near edge of the submenu card, so a diagonal move towards the submenu does not close it.
inline bool towardsSubmenu(const Menu& m, POINT now) {
    if (m.lastOnParentRow.x < 0) return false;
    RECT window{};
    GetWindowRect(m.window, &window);
    LONG top = window.top + m.card.top, bottom = window.top + m.card.bottom;
    LONG edge = m.lastOnParentRow.x < window.left + m.card.left ? window.left + m.card.left : window.left + m.card.right;
    auto side = [](POINT a, POINT b, POINT c) { return (double)(b.x - a.x) * (c.y - a.y) - (double)(b.y - a.y) * (c.x - a.x); };
    POINT a = m.lastOnParentRow, b{edge, top}, c{edge, bottom};
    double d1 = side(now, a, b), d2 = side(now, b, c), d3 = side(now, c, a);
    bool negative = d1 < 0 || d2 < 0 || d3 < 0, positive = d1 > 0 || d2 > 0 || d3 > 0;
    return !(negative && positive);
}
inline LRESULT CALLBACK proc(HWND w, UINT msg, WPARAM a, LPARAM b) {
    auto* m = (Menu*)GetWindowLongPtrW(w, GWLP_USERDATA);
    if (!m) return DefWindowProcW(w, msg, a, b);
    if (msg == WM_GETOBJECT)
        if (auto object = m->accessible.object(a, b)) return object;
    if (msg == a11y::ActionMessage) {
        a11y::Request request;
        if (m->done || m->childOpen || !m->accessible.request(a, b, request) || request.child < 1 ||
            request.child > (LONG)m->items->size() || !selectable((*m->items)[request.child - 1])) return FALSE;
        if (request.action == a11y::Focus) { m->sel = request.child - 1; wake(*m); return TRUE; }
        if (request.action == a11y::Activate) { activate(*m, request.child - 1); return TRUE; }
        return FALSE;
    }
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            paint(*m);
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_TIMER: {
            if (a == HoverTimer) {
                KillTimer(w, HoverTimer);
                if (m->hoverRow >= 0 && m->hoverRow == m->sel && !m->childOpen && !m->done) activate(*m, m->hoverRow);
                return 0;
            }
            if (a != Tick) break;
            m->frames.ack();
            double now = vsync::nowMs();
            float dt = (float)std::min((now - m->last) / 1000.0, .05);
            m->last = now;
            bool moving = approach(m->open, m->closing ? 0.f : 1.f, dt, m->closing ? time::Close : time::Open);
            for (size_t i = 0; i < m->hot.size(); ++i) moving |= approach(m->hot[i], (int)i == m->sel ? 1.f : 0.f, dt, time::Hover);
            moving |= m->press.step(dt, reducedMotion());
            InvalidateRect(w, nullptr, FALSE);
            if (!moving) m->frames.enable(false);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (m->closing) return 0;
            int index = rowAt(*m, GET_X_LPARAM(b), GET_Y_LPARAM(b));
            if (index < 0 && m->parent) {
                // Outside this submenu: over another row of the parent, close and let the parent take that row.
                POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
                MapWindowPoints(w, m->parent->window, &p, 1);
                int row = rowAt(*m->parent, p.x, p.y);
                POINT screen{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
                ClientToScreen(w, &screen);
                if (row == m->parentRow) m->lastOnParentRow = screen;
                else if (row >= 0 && towardsSubmenu(*m, screen)) return 0; // heading diagonally for the submenu: keep it open
                if (row >= 0 && row != m->parentRow) {
                    m->parent->returnRow = row;
                    m->done = true;
                    return 0;
                }
            }
            if (index != m->sel && (index >= 0 || m->sel >= 0)) hoverRow(*m, index);
            return 0;
        }
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN: {
            RECT client;
            GetClientRect(w, &client);
            POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            if (!PtInRect(&m->card, p)) {
                m->done = true;
                m->closeAll = true;
            } else if (msg == WM_LBUTTONDOWN && !m->closing) {
                int index = rowAt(*m, p.x, p.y);
                if (index >= 0) {
                    m->press.down(index);
                    wake(*m);
                }
            }
            return 0;
        }
        case WM_LBUTTONUP:
        case WM_RBUTTONUP: {
            if (m->press.held) {
                m->press.up();
                wake(*m);
            }
            int index = rowAt(*m, GET_X_LPARAM(b), GET_Y_LPARAM(b));
            if (index >= 0) activate(*m, index);
            return 0;
        }
        case WM_KEYDOWN: {
            switch (a) {
                case VK_ESCAPE: m->done = true; break;
                case VK_DOWN: step(*m, 1); wake(*m); break;
                case VK_UP: step(*m, -1); wake(*m); break;
                case VK_HOME: m->sel = -1; step(*m, 1); wake(*m); break;
                case VK_END: m->sel = -1; step(*m, -1); wake(*m); break;
                case VK_RETURN:
                case VK_SPACE: activate(*m, m->sel); break;
                case VK_RIGHT:
                    if (m->sel >= 0 && !(*m->items)[m->sel].sub.empty()) activate(*m, m->sel);
                    break;
                case VK_LEFT:
                    if (m->nested) m->done = true;
                    break;
            }
            return 0;
        }
        case WM_MOUSEWHEEL: {
            if (m->maxScroll <= 0 || m->closing || m->rows.empty()) return 0;
            int rowStep = m->rows[0].bottom - m->rows[0].top;
            m->scroll = std::clamp(m->scroll - (int)((long long)GET_WHEEL_DELTA_WPARAM(a) * rowStep * 3 / WHEEL_DELTA), 0, m->maxScroll);
            POINT cursor{};
            GetCursorPos(&cursor);
            ScreenToClient(w, &cursor);
            int index = rowAt(*m, cursor.x, cursor.y);
            if (index != m->sel) hoverRow(*m, index);
            else wake(*m);
            return 0;
        }
        case WM_MOUSEACTIVATE: return MA_ACTIVATE;
        case WM_ACTIVATE:
            if (LOWORD(a) == WA_INACTIVE && !m->childOpen) {
                m->done = true;
                m->closeAll = true;
            }
            return 0;
        case WM_CAPTURECHANGED:
            m->press.up();
            // Losing the capture to someone else dismisses the whole chain. Once this menu is done it releases the
            // capture itself (run): a submenu closed by Esc, Left or a move back to the parent must not take the parent with it.
            if (!m->childOpen && !m->done && (HWND)b != w) {
                m->done = true;
                m->closeAll = true;
            }
            return 0;
        case WM_CLOSE: m->done = true; m->closeAll = true; return 0;
    }
    return DefWindowProcW(w, msg, a, b);
}
inline HINSTANCE menuInstance() {
    HMODULE module=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          reinterpret_cast<LPCWSTR>(&proc),&module))return nullptr;
    return module;
}
inline bool registerClass(HINSTANCE instance) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = proc;
    wc.hInstance = instance;
    wc.lpszClassName = L"NotNow.Menu";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if(RegisterClassW(&wc))return true;
    WNDCLASSW existing{};
    return GetClassInfoW(instance,wc.lpszClassName,&existing)&&existing.lpfnWndProc==proc;
}
inline int run(render::Device& device, const Style& st, HWND owner, const std::vector<MenuItem>& items,
               const MenuPlacement& where, bool* closeAll, Menu* parent, int parentRow) {
    if (items.empty() || !device.ready()) return -1;
    auto instance=menuInstance();
    if(!instance||!registerClass(instance))return -1;
    struct Registration {
        HINSTANCE instance;
        ~Registration(){UnregisterClassW(L"NotNow.Menu",instance);}
    } registration{instance};
    Menu m;
    m.items = &items;
    if (where.onStay) {
        m.live = items;
        m.items = &m.live;
        m.onStay = where.onStay;
    }
    m.st = st;
    m.device = &device;
    m.nested = where.hasBeside;
    m.parent = parent;
    m.parentRow = parentRow;
    float s = st.s;
    m.margin = (int)(2 * s + .5f); // no shadow any more: only a hair of room around the card
    int rowHeight = (int)(density::rows(30) * s + .5f), sepHeight = (int)(9 * s + .5f), padY = (int)(6 * s + .5f);
    bool anyGlyph = false;
    float widest = 0;
    for (auto& item : items) {
        if (item.glyph != glyphs::Kind::None) anyGlyph = true;
        float w = ui::measure(device.write, item.label, st.face, font::Text * s);
        if (!item.detail.empty() && item.sub.empty()) w += ui::measure(device.write, item.detail, st.face, font::Caption * s) + 24 * s;
        if (!item.description.empty()) w = std::max(w, std::min(360*s, ui::measure(device.write,item.description,st.face,font::Caption*s)));
        if (!item.sub.empty()) w += 20 * s;
        widest = std::max(widest, w);
    }
    m.indent = anyGlyph;
    // + 6 px: the label boxes are whole pixels and DirectWrite trims a line that is a fraction too wide ("…").
    int cardW = (int)(std::max(190 * s, std::ceil(widest) + 6 * s + 2 * space::Medium * s + (anyGlyph ? 18 * s + 6 * s : 0) + 12 * s) + .5f);
    int y = m.margin + padY, side = (int)(6 * s + .5f);
    for (auto& item : items) {
        int extra = 0;
        if (!item.description.empty()) { // the paragraph wraps inside the card: room for as many lines as it needs (two at least)
            float inner = (float)(cardW - 2 * side) - 2 * space::Medium * s;
            int lines = (int)std::ceil(ui::measure(device.write, item.description, st.face, font::Caption * s) * 1.12f / std::max(1.f, inner));
            extra = std::max((int)(36 * s + .5f), (int)(std::max(2, lines) * 17 * s + 6 * s + .5f));
        }
        int h = item.separator ? sepHeight : rowHeight + extra;
        m.rows.push_back({m.margin + side, y, m.margin + cardW - side, y + h});
        y += h;
    }
    int cardH = y + padY - m.margin;
    m.hot.assign(items.size(), 0.f);
    m.viewTop = m.margin + padY;
    // Placement in screen pixels: the card's top-left corner.
    POINT anchor = where.hasBeside ? POINT{where.beside.right, where.beside.top} : where.at;
    HMONITOR monitor = MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(monitor, &mi);
    RECT area = where.hasAvoid ? mi.rcMonitor : mi.rcWork;
    int gap = (int)(4 * s + .5f);
    // A list taller than the screen keeps the card on the screen and scrolls inside it.
    int limit = (int)(area.bottom - area.top) - 2 * gap - 2 * m.margin;
    if (cardH > limit && limit > 4 * rowHeight) {
        cardH = limit;
        m.viewBottom = m.margin + cardH - padY;
        m.maxScroll = y - m.viewBottom;
        for (size_t i = 0; i < items.size(); ++i)
            if (items[i].detail == L"✓" && selectable(items[i])) { // start at the ticked option, centred
                m.sel = (int)i;
                m.scroll = std::clamp((int)m.rows[i].top - (m.viewTop + m.viewBottom) / 2 + rowHeight / 2, 0, m.maxScroll);
                break;
            }
    }
    int x = where.at.x, top = where.at.y;
    if (where.hasBeside) {
        x = where.parent.right - gap;
        top = where.beside.top - padY;
        if (x + cardW > area.right) x = where.parent.left - cardW + gap;
        if (top + cardH > area.bottom) top = area.bottom - cardH;
    } else if (where.aboveRight) {
        x = where.at.x - cardW;
        top = where.at.y - cardH - gap;
    } else if (where.hasAvoid) {
        int cx = (area.left + area.right) / 2, cy = (area.top + area.bottom) / 2;
        const RECT& bar = where.avoid;
        if (bar.right - bar.left < bar.bottom - bar.top) { // vertical panel: open beside it
            x = (bar.left + bar.right) / 2 < cx ? bar.right + gap : bar.left - cardW - gap;
        } else {
            top = (bar.top + bar.bottom) / 2 < cy ? bar.bottom + gap : bar.top - cardH - gap;
        }
    } else {
        if (x + cardW > area.right) x -= cardW;
        if (top + cardH > area.bottom) top -= cardH;
    }
    x = std::clamp(x, (int)area.left, std::max((int)area.left, (int)area.right - cardW));
    top = std::clamp(top, (int)area.top, std::max((int)area.top, (int)area.bottom - cardH));
    m.card = {m.margin, m.margin, m.margin + cardW, m.margin + cardH};
    m.anchorBottom = !where.hasBeside && top + cardH <= where.at.y + 1 + gap;
    m.anchorRight = !where.hasBeside && x + cardW <= where.at.x + 1 + gap;
    m.horizontal = where.hasBeside || (where.hasAvoid && where.avoid.right - where.avoid.left < where.avoid.bottom - where.avoid.top);
    if (where.hasBeside) m.anchorRight = x < where.parent.left;
    m.window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP, L"NotNow.Menu", L"NotNow Shell Menu",
                               WS_POPUP, x - m.margin, top - m.margin, cardW + 2 * m.margin, cardH + 2 * m.margin, owner, nullptr,
                               instance, nullptr);
    if (!m.window) return -1;
    SetWindowLongPtrW(m.window, GWLP_USERDATA, (LONG_PTR)&m);
    if (!m.surface.attach(device, m.window)) {
        DestroyWindow(m.window);
        return -1;
    }
    m.accessible.attach(m.window);
    ShowWindow(m.window, SW_SHOW);
    SetForegroundWindow(m.window);
    SetFocus(m.window);
    SetCapture(m.window);
    wake(m);
    MSG msg;
    while (!m.done) {
        BOOL got = GetMessageW(&msg, nullptr, 0, 0);
        if (got <= 0) {
            if (got == 0) PostQuitMessage((int)msg.wParam);
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    ReleaseCapture();
    // Nothing chosen: fade out instead of vanishing (a chosen item acts at once).
    if (m.result == 0 && !reducedMotion()) {
        m.closing = true;
        wake(m);
        ULONGLONG until = GetTickCount64() + 260;
        bool quit = false;
        while (!quit && m.open > .01f && GetTickCount64() < until) {
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) {
                    PostQuitMessage((int)msg.wParam);
                    quit = true;
                    break;
                }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (!quit) MsgWaitForMultipleObjects(0, nullptr, FALSE, 8, QS_ALLINPUT);
        }
    }
    m.frames.stop();
    m.accessible.detach();
    m.surface.detach();
    SetWindowLongPtrW(m.window, GWLP_USERDATA, 0);
    m.backdrop.destroy();
    DestroyWindow(m.window);
    if (closeAll) *closeAll = m.closeAll;
    return m.result;
}
// Same items in a native menu, for machines where the Direct2D device cannot be created.
inline void fill(HMENU menu, const std::vector<MenuItem>& items) {
    for (auto& item : items) {
        if (item.separator)
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        else if (!item.sub.empty()) {
            auto sub = CreatePopupMenu();
            fill(sub, item.sub);
            AppendMenuW(menu, MF_POPUP | MF_STRING, (UINT_PTR)sub, item.label.c_str());
        } else
            AppendMenuW(menu, MF_STRING | (item.disabled || item.info ? MF_GRAYED : 0), item.id,
                        (item.label + (item.detail.empty() ? L"" : L"\t" + item.detail) +
                         (item.description.empty() ? L"" : L" — " + item.description)).c_str());
    }
}
} // namespace menu_detail
// Shows the menu and returns the chosen id, 0 when dismissed.
inline int popup(render::Device& device, const Style& st, HWND owner, const std::vector<MenuItem>& items,
                 const MenuPlacement& where) {
    int id = menu_detail::run(device, st, owner, items, where, nullptr);
    if (id >= 0) return id;
    auto native = CreatePopupMenu();
    menu_detail::fill(native, items);
    SetForegroundWindow(owner);
    int chosen = TrackPopupMenu(native, TPM_RETURNCMD | TPM_RIGHTBUTTON, where.at.x, where.at.y, 0, owner, nullptr);
    DestroyMenu(native);
    return chosen;
}
} // namespace ui
