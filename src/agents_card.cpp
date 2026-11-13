#include <winsock2.h>
#include "common.hpp"
#include "strings.hpp"
#include "ui_kit.hpp"
#include "ui_icons.hpp"
#include "vsync.hpp"
#include "flyout_frame.hpp"
#include "crash_handler.hpp"
#include "agents_install.hpp"
#include "config_transaction.hpp"
#include "ui_tooltip.hpp"
#include <shellapi.h>
#include <cmath>
// The AI agents card (NotNowAgents.exe): opened by the agents icon of the panel (`--anchor x y`), it hangs under the icon,
// centred on it, like the other flyouts. Rows, in this order: sessions waiting for you (warning tint, what they ask, "Open"),
// working ones (a turning ring, what they do, for how long), finished and ready ones. A row click brings the session's window
// forward. The footer lists the agents installed on this PC with "Connect" / "Disconnect" (agents_install.hpp). The card
// closes when it loses the focus, on Esc, or when the icon is clicked again (a second launch closes the first).
static std::wstring configPath;
static HWND window = nullptr;
static ui::Style style;
static render::Device device;
static render::HwndTarget target;
static glass::Flyout flyout;
static flyouts::Placement placement;
static flyouts::Shown frameShown;
static vsync::Pump frames;
static int dpi = 96, cardWidth = 0, anchorX = 0, anchorY = 0;
static bool anchored = false, closing = false, activated = false;
static double openedAt = 0, closingAt = 0, lastTick = 0;
static float heightShown = 0;
static int contentHeight = 0;
enum : UINT_PTR { AnimTimer = 1, DataTimer = 2 };
// Layout in DIP. Text and controls sit on one left/right edge (Side = the Large spacing token); the hover boxes of session rows
// reach Bleed (Small) from the card edge, so a row's content lines up with the header, the divider and the add bar.
constexpr int CardW = 400, Side = 16, Bleed = 8, HeaderH = 52, RowDip = 58, ConnRowDip = 44, NoteDip = 16, MaxRows = 6, EmptyH = 96;
constexpr int ButtonW = 96, ButtonH = 28, PinSize = 28, Gap = 8, StatusW = 64, OpenW = 80;
static int px(int n) { return MulDiv(n, dpi, 96); }
static double nowMs() { return vsync::nowMs(); }
static std::vector<agents::Record> records; // what the card lists: all sessions, or only those of `filterAgent`
static std::string filterAgent;             // `--agent <id>`: the card of one pinned agent (title = its name, "Show all" link)
static std::vector<std::string> pins;       // `[agents] pinned=`
static std::vector<std::string> hiddenAgents; // `[agents] hidden=`: built-in agents the user removed from the list
static ui::Tooltip tip;
struct Connection {
    bool isCustom = false;
    agents::Agent agent = agents::Agent::Claude;
    std::string customId;
    std::string customName;
    bool on = false;
    std::wstring note; // after connecting Codex: how to trust the hooks; after a failure: what went wrong
};
static std::vector<Connection> connections;
static bool addingAgent = false;
static float addHot = 0.f;
static float presetHot[5] = {0.f};
static float showAllHot = 0.f, restoreHot = 0.f;

// Hit targets: rows of sessions, the "Open" button of a waiting row, the connect switches.
enum class Part { None, Row, Open, Connect, Pin, Hide, Restore, CustomRow, AddBar, Preset, CancelAdd, ShowAll };
static Part hoverPart = Part::None, pressPart = Part::None;
static int hoverIndex = -1, pressIndex = -1;
static std::vector<float> rowHot, linkHot, pinHot;
static float spin = 0; // the ring of working rows, in turns
static void copyToClipboard(HWND owner, const std::wstring& text) {
    if (OpenClipboard(owner)) {
        EmptyClipboard();
        HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t));
        if (h) {
            auto ptr = (wchar_t*)GlobalLock(h);
            if (ptr) {
                wcscpy(ptr, text.c_str());
                GlobalUnlock(h);
                SetClipboardData(CF_UNICODETEXT, h);
            }
        }
        CloseClipboard();
    }
}
static std::string idOf(const Connection& c) { return c.isCustom ? c.customId : std::string(agents::specOf(c.agent).id); }
static std::wstring nameOfConnection(const Connection& c) { return c.isCustom ? agentfiles::wide(c.customName) : agentfiles::wide(agents::specOf(c.agent).name); }
static void readPins() {
    wchar_t value[1024]{};
    GetPrivateProfileStringW(L"agents", L"pinned", L"", value, 1024, configPath.c_str());
    pins = agents::parsePins(agentfiles::utf8(value));
    wchar_t hidden[1024]{};
    GetPrivateProfileStringW(L"agents", L"hidden", L"", hidden, 1024, configPath.c_str());
    hiddenAgents = agents::parsePins(agentfiles::utf8(hidden));
}
static bool saveList(const wchar_t* key, const std::vector<std::string>& list) {
    auto value = agents::formatPins(list);
    return writeConfigValue(configPath.c_str(), L"agents", key, value.empty() ? nullptr : agentfiles::wide(value).c_str());
}
static bool filtered() { return !filterAgent.empty(); }
static void load() {
    records = agentfiles::readRecords();
    if (filtered())
        records.erase(std::remove_if(records.begin(), records.end(), [](const agents::Record& r) { return r.agent != filterAgent; }), records.end());
    readPins();
    std::vector<Connection> next;
    for (auto& s : agents::agentSpecs())
        if (agentfiles::present(s.agent) && !agents::isPinned(hiddenAgents, s.id)) {
            Connection c;
            c.isCustom = false;
            c.agent = s.agent;
            c.on = agentfiles::connected(s.agent);
            for (auto& old : connections)
                if (!old.isCustom && old.agent == s.agent) c.note = old.note;
            next.push_back(c);
        }
    auto all = filtered() ? agentfiles::readRecords() : records;
    for (auto& ca : agentfiles::readCustomAgents()) {
        Connection c;
        c.isCustom = true;
        c.customId = ca.id;
        c.customName = ca.name;
        c.on = std::any_of(all.begin(), all.end(), [&](const agents::Record& r) { return r.agent == ca.id; });
        for (auto& old : connections)
            if (old.isCustom && old.customId == ca.id) c.note = old.note;
        next.push_back(c);
    }
    connections = next;
    rowHot.resize(std::min<size_t>(records.size(), MaxRows), 0.f);
    linkHot.resize(connections.size(), 0.f);
    pinHot.resize(connections.size(), 0.f);
}
static int listHeight() { return records.empty() ? px(EmptyH) : px(RowDip) * (int)std::min<size_t>(records.size(), MaxRows); }
static int footerTop() { return px(HeaderH) + listHeight() + px(Gap); }
static int connectionHeight(const Connection& c) { return px(ConnRowDip) + (c.note.empty() ? 0 : px(NoteDip)); }
static int addBarTop() {
    int y = footerTop() + px(Gap);
    for (auto& c : connections) y += connectionHeight(c);
    if (connections.empty()) y += px(ConnRowDip);
    return y + px(Gap);
}
static RECT addBarRect() {
    int y = addBarTop();
    return {px(Side), y, cardWidth - px(Side), y + px(32)};
}
static RECT presetRect(int index) {
    int y = addBarTop() + px(24);
    static const int widths[] = {56, 56, 58, 68, 28};
    int x = px(Side);
    for (int i = 0; i < index && i < 5; ++i) x += px(widths[i]) + px(6);
    return {x, y, x + px(widths[index]), y + px(28)};
}
static int addHeight() { return px(addingAgent ? (hiddenAgents.empty() ? 56 : 92) : 32); }
static int measureHeight() {
    if (filtered()) return px(HeaderH) + listHeight() + px(Gap + 4);
    return addBarTop() + addHeight() + px(14);
}
static RECT rowRect(int k) { return {px(Bleed), px(HeaderH) + k * px(RowDip), cardWidth - px(Bleed), px(HeaderH) + (k + 1) * px(RowDip)}; }
static RECT openRect(int k) {
    auto r = rowRect(k);
    int cy = (r.top + r.bottom) / 2, right = cardWidth - px(Side);
    return {right - px(OpenW), cy - px(ButtonH) / 2, right, cy + px(ButtonH) / 2};
}
static RECT connectionRect(int k) {
    int y = footerTop() + px(Gap);
    for (int i = 0; i < k; ++i) y += connectionHeight(connections[i]);
    return {px(Bleed), y, cardWidth - px(Bleed), y + connectionHeight(connections[k])};
}
static int connectionCenter(int k) { return connectionRect(k).top + px(ConnRowDip) / 2; }
static RECT linkRect(int k) { // the action button, the same size in every row
    int cy = connectionCenter(k), right = cardWidth - px(Side);
    return {right - px(ButtonW), cy - px(ButtonH) / 2, right, cy + px(ButtonH) / 2};
}
static RECT pinRect(int k) {
    auto l = linkRect(k);
    int cy = connectionCenter(k);
    return {l.left - px(6) - px(PinSize), cy - px(PinSize) / 2, l.left - px(6), cy + px(PinSize) / 2};
}
static bool pinnable(const Connection& c) { return c.isCustom || c.on; }
static bool hideable(const Connection& c) { return !c.isCustom && !c.on; } // a connected built-in is removed by its own button (disconnect + hide)
static RECT restoreRect() {
    int y = addBarTop() + px(24) + px(28) + px(8);
    return {px(Side), y, px(Side) + px(150), y + px(28)};
}
static RECT showAllRect() { return {cardWidth - px(Side) - px(110), px(12), cardWidth - px(Side), px(HeaderH) - px(12)}; }
static bool inside(const RECT& r, int x, int y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }
static void hitTest(int x, int y, Part& part, int& index) {
    part = Part::None;
    index = -1;
    if (filtered() && inside(showAllRect(), x, y)) {
        part = Part::ShowAll;
        return;
    }
    for (int k = 0; k < (int)rowHot.size(); ++k)
        if (inside(rowRect(k), x, y)) {
            index = k;
            part = records[k].state == agents::State::Waiting && inside(openRect(k), x, y) ? Part::Open : Part::Row;
            return;
        }
    if (filtered()) return;
    for (int k = 0; k < (int)connections.size(); ++k) {
        if (inside(linkRect(k), x, y)) {
            index = k;
            part = Part::Connect;
            return;
        }
        if (pinnable(connections[k]) && inside(pinRect(k), x, y)) {
            index = k;
            part = Part::Pin;
            return;
        }
        if (hideable(connections[k]) && inside(pinRect(k), x, y)) {
            index = k;
            part = Part::Hide;
            return;
        }
        if (connections[k].isCustom && inside(connectionRect(k), x, y)) {
            index = k;
            part = Part::CustomRow;
            return;
        }
    }
    if (!addingAgent) {
        if (inside(addBarRect(), x, y)) {
            part = Part::AddBar;
            return;
        }
    } else {
        for (int p = 0; p < 4; ++p) {
            if (inside(presetRect(p), x, y)) {
                part = Part::Preset;
                index = p;
                return;
            }
        }
        if (inside(presetRect(4), x, y)) {
            part = Part::CancelAdd;
            return;
        }
        if (!hiddenAgents.empty() && inside(restoreRect(), x, y)) {
            part = Part::Restore;
            return;
        }
    }
}
static float openVisibility() { return ui::popupVisible(openedAt, closingAt, closing, nowMs()); }
static void applyGeometry() {
    float visible = openVisibility();
    int height = std::max(1, heightShown > 0 ? (int)lroundf(heightShown) : contentHeight);
    frameShown.apply(window, flyouts::frame(placement, visible, cardWidth, height, contentHeight, dpi), visible, !flyout.on);
}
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
static void relayout() {
    contentHeight = measureHeight();
    InvalidateRect(window, nullptr, FALSE);
    wake();
}
// ---- Drawing ----------------------------------------------------------------------------------------------------------
static void glyph(const ui::Canvas& c, wchar_t code, float cx, float cy, float size, D2D1_COLOR_F ink) {
    const wchar_t* face = ui::icons::family(c.write);
    if (!face) return;
    float half = size * 1.3f;
    RECT box{(LONG)lroundf(cx - half), (LONG)lroundf(cy - half), (LONG)lroundf(cx + half), (LONG)lroundf(cy + half)};
    render::text(c.rt, c.write, std::wstring(1, code), box, face, size, DWRITE_FONT_WEIGHT_NORMAL, ink, DWRITE_TEXT_ALIGNMENT_CENTER);
}
static D2D1_COLOR_F mix(D2D1_COLOR_F a, D2D1_COLOR_F b, float t) {
    return D2D1::ColorF(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t);
}
// Eight dots on a circle with the brightest one going round: the same ring as the panel icon.
static void ring(const ui::Canvas& c, float cx, float cy, float radius, float turns) {
    ID2D1SolidColorBrush* dot = nullptr;
    c.rt->CreateSolidColorBrush(c.accent(), &dot);
    if (!dot) return;
    int head = (int)(turns * 8.f) % 8;
    for (int k = 0; k < 8; ++k) {
        int behind = (head - k + 8) % 8;
        dot->SetOpacity(behind == 0 ? 1.f : std::max(.12f, .85f - behind * .14f));
        float angle = (float)k / 8.f * 6.2831853f - 1.5707963f;
        c.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + cosf(angle) * radius, cy + sinf(angle) * radius), 1.6f * style.s, 1.6f * style.s), dot);
    }
    render::release(dot);
}
static std::wstring agentName(const std::string& id) { return agentfiles::agentDisplayName(id); }
// A glued fragment ("Asks: " + text): a translation may have lost its trailing space.
static std::wstring spaced(std::wstring s) {
    if (!s.empty() && s.back() != L' ') s += L' ';
    return s;
}
static std::wstring trimmed(std::wstring s) {
    while (!s.empty() && s.front() == L' ') s.erase(0, 1);
    return s;
}
// `text` cut with an ellipsis so it fits `width` pixels (long names in German or custom agents never run into the next column).
static std::wstring fit(const ui::Canvas& c, std::wstring text, float dip, float width) {
    float size = dip * style.s * style.text;
    if (ui::measure(c.write, text, style.face, size) <= width) return text;
    while (text.size() > 1) {
        text.pop_back();
        if (ui::measure(c.write, text + L"…", style.face, size) <= width) break;
    }
    return text + L"…";
}
enum class Role { Ghost, Accent, Danger };
// The one button of this card: the same height everywhere, drawn by role (Disconnect = ghost, Connect = accent, Remove = danger outline).
static void actionButton(const ui::Canvas& c, const RECT& r, const std::wstring& caption, Role role, float hot, bool down) {
    float s = style.s;
    auto full = D2D1::RectF((float)r.left, (float)r.top, (float)r.right, (float)r.bottom);
    auto box = ui::pressedBox(full, down ? 1.f : 0.f, s);
    D2D1_COLOR_F ink;
    if (role == Role::Accent) {
        c.fill(box, ui::radius::Button, c.accent(.88f + .12f * hot));
        ink = render::color(skin::onAccent(style.accent));
    } else if (role == Role::Danger) {
        c.fill(box, ui::radius::Button, render::color(style.danger, .08f + .14f * hot));
        c.stroke(box, ui::radius::Button, render::color(style.danger, .45f));
        ink = render::color(style.danger);
    } else {
        c.fill(box, ui::radius::Button, c.fg(ui::alpha::Hover * hot));
        c.stroke(box, ui::radius::Button, c.fg(ui::alpha::FieldBorder));
        ink = c.fg(.8f);
    }
    ui::pressShade(c, box, ui::radius::Button, down ? 1.f : 0.f);
    RECT label{r.left + px(6), r.top, r.right - px(6), r.bottom};
    c.text(fit(c, caption, ui::font::Caption, (float)(label.right - label.left)), label, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, ink, DWRITE_TEXT_ALIGNMENT_CENTER);
}
static void drawRow(const ui::Canvas& c, int k, unsigned long long now) {
    auto& r = records[k];
    auto row = rowRect(k);
    float s = style.s, amount = rowHot[k];
    auto box = D2D1::RectF((float)row.left, (float)row.top + 2, (float)row.right, (float)row.bottom - 2);
    bool waiting = r.state == agents::State::Waiting, working = r.state == agents::State::Working, done = r.state == agents::State::Done;
    auto warn = render::color(style.warning);
    if (waiting) c.fill(box, ui::radius::Base, render::color(style.warning, .16f + .06f * amount));
    else if (amount > .01f) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Hover * amount));
    float cy = (box.top + box.bottom) / 2, ix = (float)px(Side + 10), left = (float)px(Side + 28), edge = (float)(cardWidth - px(Side));
    if (waiting) glyph(c, 0xE7BA, ix, cy, 16 * s, warn);
    else if (working) ring(c, ix, cy, 7.5f * s, spin);
    else if (done) glyph(c, 0xE930, ix, cy, 16 * s, c.accent());
    else glyph(c, 0xE99A, ix, cy, 16 * s, c.fg(.55f));
    bool ru = tr::russian();
    // the right column: the "Open" button of a waiting row, else a pill (how long it works, or that it is done); both centred on the row
    std::wstring pill = working ? agents::durationText(r.since, now, ru) : done ? tr::pick(L"done", L"готово") : tr::pick(L"ready", L"готов");
    float pillW = ui::measure(c.write, pill, style.face, ui::font::Caption * s * style.text) + px(4);
    float rightLimit = waiting ? (float)(edge - px(OpenW)) : edge - pillW;
    float textRight = rightLimit - px(Gap);
    RECT title{(LONG)left, (LONG)cy - px(19), (LONG)textRight, (LONG)cy + px(1)};
    RECT line{(LONG)left, (LONG)cy + px(1), (LONG)textRight, (LONG)cy + px(19)};
    auto ink = waiting ? mix(c.fg(), warn, .55f) : c.fg(.95f);
    float width = textRight - left;
    c.text(fit(c, agentfiles::nameOf(r) + L"  ·  " + agentName(r.agent), ui::font::Paragraph, width), title, ui::font::Paragraph, DWRITE_FONT_WEIGHT_MEDIUM, ink);
    std::wstring second = agentfiles::wide(r.detail);
    if (done) {
        std::wstring took = agents::durationText(r.since, now, ru);
        bool justNow = took == agents::durationText(0, 0, ru); // "now" in whatever language
        second = spaced(tr::pick(L"Finished ", L"Закончил ")) + took + (justNow ? L"" : tr::pick(L" ago", L" назад"));
    }
    else if (second.empty()) second = waiting ? tr::pick(L"Waiting for your answer", L"Ждёт вашего ответа") : working ? tr::pick(L"Thinking", L"Думает") : tr::pick(L"Ready for a task", L"Готов к задаче");
    else if (waiting) second = spaced(tr::pick(L"Asks: ", L"Спрашивает: ")) + second;
    c.text(fit(c, second, ui::font::Label, width), line, ui::font::Label, DWRITE_FONT_WEIGHT_NORMAL, waiting ? mix(c.fg(.7f), warn, .5f) : c.fg(.6f));
    if (waiting) {
        auto o = openRect(k);
        auto ob = D2D1::RectF((float)o.left, (float)o.top, (float)o.right, (float)o.bottom);
        bool hot = hoverPart == Part::Open && hoverIndex == k, down = pressPart == Part::Open && pressIndex == k;
        auto pressed = ui::pressedBox(ob, down ? 1.f : 0.f, s);
        c.fill(pressed, ui::radius::Button, render::color(style.warning, hot ? 1.f : .85f));
        ui::pressShade(c, pressed, ui::radius::Button, down ? 1.f : 0.f);
        c.text(tr::pick(L"Open", L"Открыть"), o, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(skin::onAccent(style.warning)), DWRITE_TEXT_ALIGNMENT_CENTER);
    } else {
        // plain caption, right-aligned on the card edge: no filled oval (it looked foreign next to the buttons)
        RECT label{(LONG)(edge - pillW), (LONG)cy - px(11), (LONG)edge, (LONG)cy + px(11)};
        c.text(pill, label, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, done ? c.accent() : c.fg(.6f), DWRITE_TEXT_ALIGNMENT_TRAILING);
    }
}
static void drawConnection(const ui::Canvas& c, int k) {
    auto& cn = connections[k];
    auto row = connectionRect(k);
    float s = style.s, cy = (float)connectionCenter(k);
    float nameLeft = (float)px(Side + 18);
    auto pr = pinRect(k);
    float statusRight = (float)pr.left - px(Gap), statusLeft = statusRight - px(StatusW);
    // dot | name | status (muted caption column, the same place in every row) | pin | action button
    auto dot = render::color(cn.on ? style.accent : style.fg, cn.on ? 1.f : .3f);
    c.fill(D2D1::RectF((float)px(Side), cy - px(4), (float)px(Side + 8), cy + px(4)), 99, dot);
    RECT name{(LONG)nameLeft, (LONG)cy - px(12), (LONG)statusLeft - px(Gap), (LONG)cy + px(12)};
    c.text(fit(c, nameOfConnection(cn), ui::font::Paragraph, (float)(name.right - name.left)), name, ui::font::Paragraph, DWRITE_FONT_WEIGHT_NORMAL, cn.on ? c.fg(.9f) : c.fg(.6f));
    std::wstring status = cn.on ? trimmed(tr::pick(L"  active", L"  активен")) : cn.isCustom ? trimmed(tr::pick(L"  custom", L"  свой")) : L"";
    RECT st{(LONG)statusLeft, (LONG)cy - px(12), (LONG)statusRight, (LONG)cy + px(12)};
    c.text(fit(c, status, ui::font::Caption, (float)(st.right - st.left)), st, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.5f));
    if (pinnable(cn)) {
        bool pinned = agents::isPinned(pins, idOf(cn));
        float hot = k < (int)pinHot.size() ? pinHot[k] : 0.f;
        bool down = pressPart == Part::Pin && pressIndex == k;
        auto full = D2D1::RectF((float)pr.left, (float)pr.top, (float)pr.right, (float)pr.bottom);
        auto box = ui::pressedBox(full, down ? 1.f : 0.f, s);
        if (pinned) c.fill(box, ui::radius::Button, c.accent(.16f + .12f * hot));
        else if (hot > .01f) c.fill(box, ui::radius::Button, c.fg(ui::alpha::Hover * hot));
        glyph(c, pinned ? 0xE842 : 0xE718, (pr.left + pr.right) / 2.f, (pr.top + pr.bottom) / 2.f, 14 * s, pinned ? c.accent() : c.fg(.55f + .3f * hot));
    }
    if (hideable(cn)) { // not connected: a small cross takes the place of the pin
        float hotX = k < (int)pinHot.size() ? pinHot[k] : 0.f;
        bool downX = pressPart == Part::Hide && pressIndex == k;
        auto boxX = ui::pressedBox(D2D1::RectF((float)pr.left, (float)pr.top, (float)pr.right, (float)pr.bottom), downX ? 1.f : 0.f, s);
        if (hotX > .01f) c.fill(boxX, ui::radius::Button, c.fg(ui::alpha::Hover * hotX));
        glyph(c, 0xE711, (pr.left + pr.right) / 2.f, (pr.top + pr.bottom) / 2.f, 12 * s, c.fg(.5f + .3f * hotX));
    }
    auto l = linkRect(k);
    float hot = k < (int)linkHot.size() ? linkHot[k] : 0.f;
    bool down = pressPart == Part::Connect && pressIndex == k;
    if (cn.isCustom || cn.on) actionButton(c, l, tr::pick(L"Remove", L"Удалить"), Role::Danger, hot, down); // one button: disconnects and removes
    else actionButton(c, l, tr::pick(L"Connect", L"Подключить"), Role::Accent, hot, down);
    if (!cn.note.empty()) {
        RECT note{(LONG)nameLeft, row.top + px(ConnRowDip) - px(6), cardWidth - px(Side), row.top + px(ConnRowDip) + px(NoteDip) - px(2)};
        c.text(fit(c, cn.note, ui::font::Label, (float)(note.right - note.left)), note, ui::font::Label, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f));
    }
}
static void drawContent(ID2D1RenderTarget* rt, const RECT& r) {
    ui::Canvas c{rt, device.write, style};
    float s = style.s;
    auto now = agentfiles::fileTimeNow();
    int side = px(Side);
    std::wstring heading = filtered() ? agentName(filterAgent) : tr::pick(L"AI agents", L"ИИ-агенты");
    RECT title{side, px(2), r.right - side - px(filtered() ? 112 : 130), px(HeaderH)};
    c.text(fit(c, heading, ui::font::Heading, (float)(title.right - title.left)), title, ui::font::Heading, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg());
    int waiting = agents::waitingCount(records);
    if (filtered()) {
        auto sa = showAllRect();
        c.text(tr::pick(L"Show all", L"Показать все"), sa, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM, c.accent(.75f + .25f * showAllHot), DWRITE_TEXT_ALIGNMENT_TRAILING);
    } else {
        std::wstring count = records.empty() ? L""
                             : waiting ? tr::pick(L"waiting: ", L"ждут: ") + std::to_wstring(waiting)
                                       : std::to_wstring(records.size()) + (records.size() == 1 ? tr::pick(L" session", L" сессия")
                                                                            : records.size() < 5 ? tr::pick(L" sessions", L" сессии") : tr::pick(L" sessions", L" сессий"));
        RECT side2{r.right - side - px(130), px(2), r.right - side, px(HeaderH)};
        c.text(count, side2, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, waiting ? render::color(style.warning) : c.fg(.5f), DWRITE_TEXT_ALIGNMENT_TRAILING);
    }
    if (records.empty()) {
        RECT head{side, px(HeaderH) + px(14), r.right - side, px(HeaderH) + px(40)};
        RECT hint{side, px(HeaderH) + px(40), r.right - side, px(HeaderH) + px(EmptyH) - px(8)};
        bool any = filtered() || std::any_of(connections.begin(), connections.end(), [](const Connection& x) { return x.on; });
        c.text(any ? tr::pick(L"No sessions right now", L"Сейчас сессий нет") : tr::pick(L"Connect an agent below", L"Подключите агента ниже"), head,
               ui::font::Paragraph, DWRITE_FONT_WEIGHT_MEDIUM, c.fg(.85f), DWRITE_TEXT_ALIGNMENT_CENTER);
        c.text(any ? tr::pick(L"Start a task in a connected agent: it shows here.", L"Начните задачу в подключённом агенте — она появится здесь.")
                   : tr::pick(L"Then you see here what it does and when it needs you.", L"Тогда здесь будет видно, что он делает и когда ждёт вас."),
               hint, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f), DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    for (int k = 0; k < (int)rowHot.size(); ++k) drawRow(c, k, now);
    if (filtered()) return;
    float ft = (float)footerTop();
    ui::divider(c, (float)side, (float)(r.right - side), ft);
    if (connections.empty()) {
        RECT none{side, (LONG)ft + px(Gap), r.right - side, (LONG)ft + px(Gap + ConnRowDip)};
        c.text(tr::pick(L"No supported agent found on this PC", L"На этом ПК нет поддерживаемых агентов"), none, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.5f));
    }
    for (int k = 0; k < (int)connections.size(); ++k) drawConnection(c, k);
    // Add agent section
    if (!addingAgent) {
        auto ab = addBarRect();
        auto box = D2D1::RectF((float)ab.left, (float)ab.top, (float)ab.right, (float)ab.bottom);
        bool hot = hoverPart == Part::AddBar, down = pressPart == Part::AddBar;
        auto pressed = ui::pressedBox(box, down ? 1.f : 0.f, s);
        if (addHot > .01f) c.fill(pressed, ui::radius::Button, c.fg(ui::alpha::Hover * addHot));
        c.stroke(pressed, ui::radius::Button, c.fg(ui::alpha::Border));
        c.text(tr::pick(L"+ Add agent", L"+ Добавить агента"), ab, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM,
               hot ? c.accent() : c.fg(.7f), DWRITE_TEXT_ALIGNMENT_CENTER);
    } else {
        int y = addBarTop();
        RECT hintRect{side, y, cardWidth - side, y + px(20)};
        c.text(tr::pick(L"Add preset or custom agent:", L"Выберите или добавьте свой:"), hintRect, ui::font::Label, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.6f));
        static const wchar_t* const labelsRu[] = {L"+ Aider", L"+ Goose", L"+ Cursor", L"+ Свой", L"✕"};
        static const wchar_t* const labelsEn[] = {L"+ Aider", L"+ Goose", L"+ Cursor", L"+ Custom", L"✕"};
        if (!hiddenAgents.empty()) {
            auto rr = restoreRect();
            auto box = D2D1::RectF((float)rr.left, (float)rr.top, (float)rr.right, (float)rr.bottom);
            auto pressed = ui::pressedBox(box, pressPart == Part::Restore ? 1.f : 0.f, s);
            c.fill(pressed, ui::radius::Button, c.fg(.08f + .1f * restoreHot));
            c.stroke(pressed, ui::radius::Button, c.fg(ui::alpha::Border));
            c.text(tr::pick(L"Restore removed", L"Вернуть убранных"), rr, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg(.7f), DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        for (int p = 0; p < 5; ++p) {
            auto pr = presetRect(p);
            auto box = D2D1::RectF((float)pr.left, (float)pr.top, (float)pr.right, (float)pr.bottom);
            float hot = presetHot[p];
            bool down = (p < 4 && pressPart == Part::Preset && pressIndex == p) || (p == 4 && pressPart == Part::CancelAdd);
            auto pressed = ui::pressedBox(box, down ? 1.f : 0.f, s);
            c.fill(pressed, ui::radius::Button, p == 4 ? c.fg(.08f + .1f * hot) : c.accent(.12f + .15f * hot));
            c.stroke(pressed, ui::radius::Button, p == 4 ? c.fg(ui::alpha::Border) : c.accent(.3f));
            c.text(tr::pick(labelsEn[p], labelsRu[p]), pr, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, p == 4 ? c.fg(.7f) : c.accent(), DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    }
}
static void draw() {
    RECT r;
    GetClientRect(window, &r);
    if (flyout.on) {
        auto rt = flyout.begin(device, window, std::clamp(openVisibility(), 0.f, 1.f), style.bg, style.s);
        if (!rt) return;
        drawContent(rt, r);
        flyout.end();
        return;
    }
    auto rt = target.begin(device, window);
    if (!rt) return;
    ui::Canvas c{rt, device.write, style};
    rt->Clear(render::color(style.bg));
    ui::card(c, render::rect(r));
    drawContent(rt, r);
    target.end();
}
static void step() {
    double now = nowMs();
    float dt = lastTick ? (float)std::min((now - lastTick) / 1000.0, .05) : .016f;
    lastTick = now;
    bool busy = ui::popupMoving(openedAt, closingAt, closing, now);
    for (int k = 0; k < (int)rowHot.size(); ++k)
        busy |= ui::approach(rowHot[k], (hoverPart == Part::Row || hoverPart == Part::Open) && hoverIndex == k ? 1.f : 0.f, dt, ui::time::Hover);
    for (int k = 0; k < (int)linkHot.size(); ++k) busy |= ui::approach(linkHot[k], hoverPart == Part::Connect && hoverIndex == k ? 1.f : 0.f, dt, ui::time::Hover);
    for (int k = 0; k < (int)pinHot.size(); ++k) busy |= ui::approach(pinHot[k], (hoverPart == Part::Pin || hoverPart == Part::Hide) && hoverIndex == k ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= ui::approach(restoreHot, hoverPart == Part::Restore ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= ui::approach(showAllHot, hoverPart == Part::ShowAll ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= ui::approach(addHot, hoverPart == Part::AddBar ? 1.f : 0.f, dt, ui::time::Hover);
    for (int i = 0; i < 5; ++i) {
        bool hover = (i < 4 && hoverPart == Part::Preset && hoverIndex == i) || (i == 4 && hoverPart == Part::CancelAdd);
        busy |= ui::approach(presetHot[i], hover ? 1.f : 0.f, dt, ui::time::Hover);
    }
    bool anyWorking = std::any_of(records.begin(), records.end(), [](const agents::Record& r) { return r.state == agents::State::Working; });
    if (anyWorking && !ui::reducedMotion()) {
        spin += dt * .9f;
        busy = true;
    }
    float goal = (float)contentHeight;
    heightShown = ui::reducedMotion() ? goal : heightShown + (goal - heightShown) * (1.f - expf(-16.f * dt));
    if (fabsf(heightShown - goal) < .6f) heightShown = goal;
    busy |= heightShown != goal;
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
static void activate(Part part, int index) {
    if ((part == Part::Row || part == Part::Open) && index >= 0 && index < (int)records.size()) {
        agentfiles::show(records[index]);
        startClose();
    } else if (part == Part::ShowAll) {
        filterAgent.clear();
        load();
        relayout();
    } else if (part == Part::Pin && index >= 0 && index < (int)connections.size()) {
        auto next = agents::togglePin(pins, idOf(connections[index]));
        if (saveList(L"pinned", next)) pins = next;
        wake();
    } else if (part == Part::Hide && index >= 0 && index < (int)connections.size()) {
        hiddenAgents = agents::togglePin(hiddenAgents, idOf(connections[index]));
        saveList(L"hidden", hiddenAgents);
        load();
        relayout();
    } else if (part == Part::Restore) {
        hiddenAgents.clear();
        saveList(L"hidden", hiddenAgents);
        load();
        relayout();
    } else if (part == Part::CustomRow && index >= 0 && index < (int)connections.size()) {
        auto& cn = connections[index];
        std::wstring cmd = L"notnow-agent.exe report --agent " + agentfiles::wide(cn.customId) + L" --status working";
        copyToClipboard(window, cmd);
        cn.note = tr::pick(L"Copied: ", L"Скопировано: ") + cmd;
        relayout();
    } else if (part == Part::Connect && index >= 0 && index < (int)connections.size()) {
        auto& cn = connections[index];
        if (cn.isCustom) {
            agentfiles::removeCustomAgent(cn.customId);
            load();
            relayout();
            return;
        }
        bool on = !cn.on;
        bool ok = agentfiles::connect(cn.agent, on, agentfiles::hookProgram((const void*)&configPath));
        if (ok && !on) { // "Remove": the hooks are off; the agent leaves the list and the panel
            hiddenAgents = agents::togglePin(hiddenAgents, idOf(cn));
            saveList(L"hidden", hiddenAgents);
            if (agents::isPinned(pins, idOf(cn))) {
                pins = agents::togglePin(pins, idOf(cn));
                saveList(L"pinned", pins);
            }
            load();
            relayout();
            return;
        }
        cn.on = agentfiles::connected(cn.agent);
        if (!ok) cn.note = tr::pick(L"Could not change its settings file", L"Не удалось изменить файл настроек");
        else if (on && cn.agent == agents::Agent::Codex) cn.note = tr::pick(L"Codex asks once to trust the hooks: confirm in /hooks", L"Codex один раз спросит, доверять ли хукам: подтвердите в /hooks");
        else if (on) cn.note = tr::pick(L"Works for sessions started from now on", L"Работает для сессий, начатых с этого момента");
        else cn.note.clear();
        relayout();
    } else if (part == Part::AddBar) {
        addingAgent = true;
        relayout();
    } else if (part == Part::CancelAdd) {
        addingAgent = false;
        relayout();
    } else if (part == Part::Preset) {
        addingAgent = false;
        if (index == 0) agentfiles::addCustomAgent("aider", "Aider");
        else if (index == 1) agentfiles::addCustomAgent("goose", "Goose");
        else if (index == 2) agentfiles::addCustomAgent("cursor", "Cursor");
        else if (index == 3) {
            auto list = agentfiles::readCustomAgents();
            int n = 1;
            while (true) {
                std::string id = "agent" + std::to_string(n);
                if (std::none_of(list.begin(), list.end(), [&](const agents::CustomAgent& ca) { return ca.id == id; })) {
                    std::string name = tr::russian() ? "Мой агент " + std::to_string(n) : "Custom Agent " + std::to_string(n);
                    agentfiles::addCustomAgent(id, name);
                    std::wstring cmd = L"notnow-agent.exe report --agent " + agentfiles::wide(id) + L" --status working";
                    copyToClipboard(window, cmd);
                    break;
                }
                ++n;
            }
        }
        load();
        relayout();
    }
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
        case WM_TIMER:
            if (a == AnimTimer) {
                frames.ack();
                step();
            } else if (a == DataTimer && !closing) {
                load();
                relayout();
            }
            return 0;
        case WM_MOUSEMOVE: {
            Part part;
            int index;
            hitTest(GET_X_LPARAM(b), GET_Y_LPARAM(b), part, index);
            if (part != hoverPart || index != hoverIndex) {
                hoverPart = part;
                hoverIndex = index;
                if ((part == Part::Pin || part == Part::Hide) && index >= 0 && index < (int)connections.size()) {
                    POINT origin{0, 0};
                    ClientToScreen(w, &origin);
                    auto pr = pinRect(index);
                    RECT anchor{pr.left + origin.x, pr.top + origin.y, pr.right + origin.x, pr.bottom + origin.y};
                    tip.hover(device, style,
                              part == Part::Hide ? tr::pick(L"Remove from the list", L"Удалить из списка") :
                              agents::isPinned(pins, idOf(connections[index])) ? tr::pick(L"Unpin from panel", L"Открепить от панели") : tr::pick(L"Pin to panel", L"Закрепить на панели"),
                              anchor, ui::TipSide::Above);
                } else
                    tip.leave();
                SetCursor(LoadCursorW(nullptr, part == Part::None ? IDC_ARROW : IDC_HAND));
                wake();
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_SETCURSOR:
            if (LOWORD(b) == HTCLIENT) {
                SetCursor(LoadCursorW(nullptr, hoverPart == Part::None ? IDC_ARROW : IDC_HAND));
                return TRUE;
            }
            break;
        case WM_MOUSELEAVE:
            tip.leave();
            hoverPart = Part::None;
            hoverIndex = -1;
            wake();
            return 0;
        case WM_LBUTTONDOWN:
            tip.hideNow();
            hitTest(GET_X_LPARAM(b), GET_Y_LPARAM(b), pressPart, pressIndex);
            SetCapture(w);
            wake();
            return 0;
        case WM_LBUTTONUP: {
            if (GetCapture() == w) ReleaseCapture();
            Part part;
            int index;
            hitTest(GET_X_LPARAM(b), GET_Y_LPARAM(b), part, index);
            bool same = part == pressPart && index == pressIndex;
            pressPart = Part::None;
            pressIndex = -1;
            wake();
            if (same) activate(part, index); // the press rule: acts on release over the same target
            return 0;
        }
        case WM_KEYDOWN:
            if (a == VK_ESCAPE) startClose();
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(a) == WA_INACTIVE) {
                if (activated) startClose();
            } else
                activated = true;
            return 0;
        case WM_MOUSEACTIVATE: return MA_ACTIVATE;
        case WM_CLOSE: startClose(); return 0;
        case WM_DESTROY:
            frames.stop();
            tip.destroy();
            KillTimer(w, DataTimer);
            flyout.detach();
            render::release(target.target);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(w, message, a, b);
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    crash::install(L"NotNowAgents", &configPath);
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
        for (int i = 1; i < argc; ++i) {
            if (!wcscmp(args[i], L"--config") && i + 1 < argc) configPath = args[++i];
            else if (!wcscmp(args[i], L"--agent") && i + 1 < argc) filterAgent = agentfiles::utf8(args[++i]);
            else if (!wcscmp(args[i], L"--anchor") && i + 2 < argc) {
                anchorX = _wtoi(args[++i]);
                anchorY = _wtoi(args[++i]);
                anchored = true;
            }
        }
        LocalFree(args);
    }
    if (auto open = FindWindowW(L"NotNow.AgentsCard", nullptr)) { // a second click on the icon closes the card
        PostMessageW(open, WM_CLOSE, 0, 0);
        if (SUCCEEDED(com)) CoUninitialize();
        return 0;
    }
    tr::setLanguage(ini(configPath.c_str(), L"ui", L"language", L"auto"));
    target.software = true;
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"NotNow.AgentsCard";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    bool glassOn = glass::Flyout::want(configPath.c_str()) && device.ready();
    window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | (glassOn ? WS_EX_NOREDIRECTIONBITMAP : WS_EX_LAYERED), wc.lpszClassName,
                             tr::pick(L"NotNow Shell — AI agents", L"NotNow Shell — ИИ-агенты"), WS_POPUP, 0, 0, 100, 100, nullptr, nullptr, instance, nullptr);
    if (!window) {
        if (SUCCEEDED(com)) CoUninitialize();
        return 1;
    }
    dpi = GetDpiForWindow(window);
    style.init(configPath.c_str(), dpi);
    if (glassOn) flyout.enable(window, style.bg);
    cardWidth = px(CardW);
    DWORD corner = ui::radius::windowCorners();
    DwmSetWindowAttribute(window, 33, &corner, sizeof(corner));
    COLORREF border = ui::blend(style.bg, style.fg, (int)(ui::alpha::Border * 100));
    if (!glassOn) DwmSetWindowAttribute(window, 34, &border, sizeof(border));
    load();
    contentHeight = measureHeight();
    heightShown = (float)contentHeight;
    placement = flyouts::placeNow(configPath.c_str(), anchored, POINT{anchorX, anchorY}, cardWidth, dpi);
    openedAt = nowMs();
    applyGeometry();
    ShowWindow(window, SW_SHOWNA);
    SetForegroundWindow(window);
    SetTimer(window, DataTimer, 1000, nullptr);
    wake();
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (SUCCEEDED(com)) CoUninitialize();
    return 0;
}
