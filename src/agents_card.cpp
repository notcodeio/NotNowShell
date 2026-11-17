#include <winsock2.h>
#include "common.hpp"
#include "strings.hpp"
#include "ui_kit.hpp"
#include "ui_icons.hpp"
#include "vsync.hpp"
#include "flyout_frame.hpp"
#include "crash_handler.hpp"
#include "agents_install.hpp"
#include "agents_show.hpp"
#include "config_transaction.hpp"
#include "ui_tooltip.hpp"
#include "confirm_dialog.hpp"
#include <shellapi.h>
#include <cmath>
#include <map>
// The AI agents card (NotNowAgents.exe, docs/qa/agents-redesign.md, owner decisions of 17.11.2026). Opened by the agents icon of
// the panel (`--anchor x y`), it hangs under the icon like the other flyouts. Two pages:
//  * Sessions: who waits for you (warning tint, "Go to"), who works (ring of dots, tool, minutes), who finished, who has been
//    silent long, who waits for a task; a row click brings the session's window forward; finished rows can be removed (cross on
//    hover, "Clear finished" from two on). The footer lists the connected agents with their link state and leads to Connections.
//  * Connections: one tile per agent found on this PC with a switch. Switching on asks once (what file gets how many commands, a
//    copy is kept) and connects on "Connect"; switching off disconnects at once. The tile tells the live state: not connected /
//    connected, no signal yet (Codex: trust the hooks in /hooks) / working, last signal N min ago / could not change the file. A
//    connected tile has "Test connection" (runs our command from the agent's file with a test event), "What changed" and the
//    "Own icon on the panel" box. Below: agents not found, a folded block for scripts of your own (with an explicit Copy
//    button) and "Disconnect all".
// While no agent is connected (and nothing runs) the card opens on Connections. `--agent <id>` is the card of one pinned agent
// (its sessions only, "Show all"); `--page sessions|connections` picks the page. Only the state and the tool name of a
// session are ever shown, never prompt or command text. The card closes when it loses the focus, on Esc, or when the icon is
// clicked again (a second launch closes the first).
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
static bool anchored = false, closing = false, activated = false, modalOpen = false; // modalOpen: the name dialog has the focus
static double openedAt = 0, closingAt = 0, lastTick = 0;
static float heightShown = 0;
static int contentHeight = 0;
enum : UINT_PTR { AnimTimer = 1, DataTimer = 2 };
constexpr UINT TestDone = WM_APP + 7; // wParam = agents::Agent, lParam = 1 when the test signal came back
// Layout in DIP (grid of 4: docs/qa/agents-redesign.md 3.5). Text sits on the Side edge; hover boxes of rows reach Bleed.
constexpr int CardW = 400, Side = 16, Bleed = 8, HeaderH = 48, RowH = 56, FooterH = 40, MaxRows = 6, MaxExpanded = 20;
constexpr int Pad = 12, TileGap = 8, LinkH = 24, ButtonH = 32, SmallButtonH = 28, IconButton = 32, OpenW = 88, CheckH = 28;
static int px(float n) { return (int)lroundf(n * dpi / 96.f); }
static double nowMs() { return vsync::nowMs(); }

enum class Page { Sessions, Connections };
static Page page = Page::Sessions;
static double pageAt = 0; // when the page now shown appeared (its fade and the row stagger)
static int pageDir = 1;   // +1: towards Connections, -1: back
static std::vector<agents::Record> records; // the sessions listed: all, or only those of `filterAgent`
static std::string filterAgent;             // `--agent <id>`
static std::vector<std::string> pins;       // `[agents] pinned=`
static bool moreOpen = false, devOpen = false;
static ui::Tooltip tip;
// One built-in agent: what the file says, plus what the tile shows of the user's last action.
struct Tile {
    agents::Agent agent = agents::Agent::Claude;
    bool present = false, on = false;
    bool confirming = false; // the switch was turned on: the tile asks before writing the file
    bool details = false;    // "What changed" is open
    bool failed = false;     // the last connect or disconnect could not change the file
    enum Test { None, Running, Ok, Fail } test = None;
    unsigned long long signal = 0; // file time of the last signal (0 = none since it was connected)
};
static std::vector<Tile> tiles;
struct Custom {
    std::string id, name;
    double copiedAt = 0;
};
static std::vector<Custom> customs;

// Hit targets, collected by every layout pass: the last one that contains the point wins (children come after their row).
enum class Part { None, Row, Open, Dismiss, ClearDone, ShowAll, Gear, More, Footer, Back, Toggle, Cancel, Confirm, TestLink, DetailsLink,
                  OpenFolder, PinCheck, DevToggle, AddCustom, CopyCustom, RemoveCustom, PinCustom, DisconnectAll };
struct Target {
    Part part;
    int index;
    RECT r;
};
static std::vector<Target> targets;
static Part hoverPart = Part::None, pressPart = Part::None;
static int hoverIndex = -1, pressIndex = -1;
static std::map<long long, float> hot; // hover amounts, by part and index
static long long keyOf(Part p, int i) { return ((long long)p << 32) | (unsigned)(i + 1); }
static float hotOf(Part p, int i = -1) {
    auto it = hot.find(keyOf(p, i));
    return it == hot.end() ? 0.f : it->second;
}
static bool hovered(Part p, int i) {
    if (p == Part::Row) return hoverIndex == i && (hoverPart == Part::Row || hoverPart == Part::Open || hoverPart == Part::Dismiss);
    return hoverPart == p && hoverIndex == i;
}
static ui::State stateOf(Part p, int i = -1) {
    ui::State s;
    s.hot = hotOf(p, i);
    s.down = pressPart == p && pressIndex == i;
    return s;
}
static float spin = 0; // the ring of working rows, in turns

static void copyToClipboard(HWND owner, const std::wstring& text) {
    if (!OpenClipboard(owner)) return;
    EmptyClipboard();
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t));
    if (h) {
        if (auto ptr = (wchar_t*)GlobalLock(h)) {
            wcscpy(ptr, text.c_str());
            GlobalUnlock(h);
            if (!SetClipboardData(CF_UNICODETEXT, h)) GlobalFree(h);
        } else
            GlobalFree(h);
    }
    CloseClipboard();
}
static void readPins() {
    wchar_t value[1024]{};
    GetPrivateProfileStringW(L"agents", L"pinned", L"", value, 1024, configPath.c_str()); // `[agents] hidden=` of older versions is ignored
    pins = agents::parsePins(agentfiles::utf8(value));
}
static void savePins(const std::vector<std::string>& next) {
    auto value = agents::formatPins(next);
    if (writeConfigValue(configPath.c_str(), L"agents", L"pinned", value.empty() ? nullptr : agentfiles::wide(value).c_str())) pins = next;
}
static void unpin(const std::string& id) {
    if (agents::isPinned(pins, id)) savePins(agents::togglePin(pins, id));
}
// The command a script runs to report the state of an agent of your own: the Store alias `notnow-agent.exe`, else the full path of
// NotNowAgent.exe next to this program (a path with spaces needs quotes and, in PowerShell, the call operator).
static std::wstring reportCommand(const std::string& id) {
    auto program = agentfiles::hookProgram((const void*)&configPath);
    auto slash = program.find_last_of(L"\\/");
    std::wstring shown = program.substr(slash == std::wstring::npos ? 0 : slash + 1) == L"notnow-agent.exe" ? L"notnow-agent.exe"
                         : program.find(L' ') == std::wstring::npos                                     ? program
                                                                                                         : L"& \"" + program + L"\"";
    return shown + L" report --agent " + agentfiles::wide(id) + L" --status working";
}
static bool filtered() { return !filterAgent.empty(); }
static bool anyOn() {
    return std::any_of(tiles.begin(), tiles.end(), [](const Tile& t) { return t.present && t.on; });
}
static void load() {
    records = agentfiles::readRecords();
    if (filtered())
        records.erase(std::remove_if(records.begin(), records.end(), [](const agents::Record& r) { return r.agent != filterAgent; }), records.end());
    readPins();
    std::vector<Tile> next;
    for (auto& s : agents::agentSpecs()) {
        Tile t;
        for (auto& old : tiles)
            if (old.agent == s.agent) t = old;
        t.agent = s.agent;
        t.present = agentfiles::present(s.agent);
        t.on = t.present && agentfiles::connected(s.agent);
        t.signal = t.on ? agentfiles::lastSignal(s.id) : 0;
        if (!t.on) t.details = false, t.test = Tile::None;
        if (t.on) t.confirming = false;
        next.push_back(t);
    }
    tiles = next;
    std::vector<Custom> list;
    for (auto& ca : agentfiles::readCustomAgents()) {
        Custom c{ca.id, ca.name};
        for (auto& old : customs)
            if (old.id == ca.id) c.copiedAt = old.copiedAt;
        list.push_back(c);
    }
    customs = list;
}
static void wake() {
    if (!frames.running()) frames.start(window, WM_TIMER, AnimTimer);
    frames.enable(true);
}
static int measureHeight();
static void relayout() {
    contentHeight = measureHeight();
    InvalidateRect(window, nullptr, FALSE);
    wake();
}
static void goPage(Page p) {
    if (page == p) return;
    pageDir = p == Page::Connections ? 1 : -1;
    page = p;
    pageAt = nowMs();
    hoverPart = Part::None;
    hoverIndex = -1;
    tip.leave();
    relayout();
}

// ---- Text helpers -------------------------------------------------------------------------------------------------------
static float fontPx(float dip) { return dip * style.s * style.text; }
static float textW(const std::wstring& text, float dip) { return ui::measure(device.write, text, style.face, fontPx(dip)); }
// Height of word-wrapped text in `width` pixels. `breakAnywhere`: a path or a command, which may break inside a word.
static int wrapHeight(const std::wstring& text, float dip, int width, DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL, bool mono = false,
                      bool breakAnywhere = false) {
    int line = (int)ceilf(fontPx(dip) * 1.34f);
    if (!device.write || text.empty() || width <= 0) return line;
    IDWriteTextFormat* format = nullptr;
    if (FAILED(device.write->CreateTextFormat((mono ? style.mono : style.face).c_str(), nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                              DWRITE_FONT_STRETCH_NORMAL, fontPx(dip), L"", &format)))
        return line;
    format->SetWordWrapping(breakAnywhere ? (DWRITE_WORD_WRAPPING)2 /* EMERGENCY_BREAK */ : DWRITE_WORD_WRAPPING_WRAP);
    IDWriteTextLayout* layout = nullptr;
    int height = line;
    if (SUCCEEDED(device.write->CreateTextLayout(text.c_str(), (UINT32)text.size(), format, (float)width, 100000.f, &layout)) && layout) {
        DWRITE_TEXT_METRICS m{};
        if (SUCCEEDED(layout->GetMetrics(&m))) height = (int)ceilf(m.height);
    }
    render::release(layout);
    render::release(format);
    return std::max(height, line);
}
static void paragraph(const ui::Canvas& c, const std::wstring& text, const RECT& box, float dip, D2D1_COLOR_F ink,
                      DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL, bool mono = false, bool breakAnywhere = false,
                      DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING) {
    IDWriteTextFormat* format = nullptr;
    if (FAILED(c.write->CreateTextFormat((mono ? style.mono : style.face).c_str(), nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                         DWRITE_FONT_STRETCH_NORMAL, fontPx(dip), L"", &format)))
        return;
    format->SetWordWrapping(breakAnywhere ? (DWRITE_WORD_WRAPPING)2 : DWRITE_WORD_WRAPPING_WRAP);
    format->SetTextAlignment(align);
    ID2D1SolidColorBrush* brush = nullptr;
    c.rt->CreateSolidColorBrush(ink, &brush);
    if (brush) c.rt->DrawText(text.c_str(), (UINT32)text.size(), format, render::rect(box), brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    render::release(brush);
    render::release(format);
}
// `text` cut with an ellipsis so it fits `width` pixels.
static std::wstring fit(std::wstring text, float dip, float width) {
    if (textW(text, dip) <= width) return text;
    while (text.size() > 1) {
        text.pop_back();
        if (textW(text + L"…", dip) <= width) break;
    }
    return text + L"…";
}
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
static void ring(const ui::Canvas& c, float cx, float cy, float radius, float turns, float dotDip = 1.6f) {
    ID2D1SolidColorBrush* dot = nullptr;
    c.rt->CreateSolidColorBrush(c.accent(), &dot);
    if (!dot) return;
    int head = (int)(turns * 8.f) % 8;
    for (int k = 0; k < 8; ++k) {
        int behind = (head - k + 8) % 8;
        dot->SetOpacity(behind == 0 ? 1.f : std::max(.12f, .85f - behind * .14f));
        float angle = (float)k / 8.f * 6.2831853f - 1.5707963f;
        c.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + cosf(angle) * radius, cy + sinf(angle) * radius), dotDip * style.s, dotDip * style.s), dot);
    }
    render::release(dot);
}
static D2D1_RECT_F rf(const RECT& r) { return render::rect(r); }
static void hit(Part p, int i, const RECT& r) { targets.push_back({p, i, r}); }
// A square ghost button with one glyph (settings, back).
static void iconButton(const ui::Canvas& c, const RECT& r, wchar_t code, Part p) {
    auto st = stateOf(p);
    auto box = ui::pressedBox(rf(r), st.press(), style.s);
    if (st.hot > .01f) c.fill(box, ui::radius::Button, c.fg(ui::alpha::Hover * st.hot));
    ui::pressShade(c, box, ui::radius::Button, st.press());
    glyph(c, code, (r.left + r.right) / 2.f, (r.top + r.bottom) / 2.f, 16 * style.s, c.fg(.75f + .25f * st.hot));
}
// A text link (accent, Caption SemiBold) that brightens on hover.
static void link(const ui::Canvas& c, const RECT& r, const std::wstring& caption, Part p, int i, DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING) {
    float h = hotOf(p, i);
    c.text(caption, r, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.accent(.8f + .2f * h), align);
    if (h > .01f) {
        float w = std::min((float)(r.right - r.left), textW(caption, ui::font::Caption));
        float x0 = align == DWRITE_TEXT_ALIGNMENT_TRAILING ? r.right - w : (float)r.left, y = (r.top + r.bottom) / 2.f + fontPx(ui::font::Caption) * .62f;
        c.fill(D2D1::RectF(x0, y, x0 + w, y + std::max(1.f, style.s)), 0, c.accent(.6f * h));
    }
}
static int buttonWidth(const std::wstring& caption, int min = 88) { return std::max(px((float)min), (int)textW(caption, ui::font::Text) + px(28)); }
// Russian plurals: 1 / 2-4 / 5+.
static int ruForm(int n) {
    int a = n % 100, b = n % 10;
    return a >= 11 && a <= 14 ? 2 : b == 1 ? 0 : b >= 2 && b <= 4 ? 1 : 2;
}
static std::wstring agentName(const std::string& id) { return agentfiles::agentDisplayName(id); }
static std::wstring specName(agents::Agent a) { return agentfiles::wide(agents::specOf(a).name); }
// The settings file as shown: the user's own folder name is left out ("C:\Users\…\.claude\settings.json").
static std::wstring shownPath(const std::wstring& path) {
    auto home = agentfiles::home();
    if (!home.empty() && path.size() > home.size() && !_wcsnicmp(path.c_str(), home.c_str(), home.size())) {
        auto slash = home.find_last_of(L"\\/");
        if (slash != std::wstring::npos) return home.substr(0, slash + 1) + L"…" + path.substr(home.size());
    }
    return path;
}
static std::wstring fileName(const std::wstring& path) {
    auto slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}
static std::wstring formatted(const wchar_t* pattern, int n) {
    wchar_t out[512];
    swprintf(out, 512, pattern, n);
    return out;
}
static std::wstring formatted(const wchar_t* pattern, const std::wstring& s) { return tr::format(pattern, s); }

// ---- Page fade --------------------------------------------------------------------------------------------------------
// The page fades in and slides 8 DIP (Slow); its blocks follow 35 ms apart (Base). Reduced motion: at once.
static ui::FadeLayers* fade = nullptr;
static float progress(double since, float seconds) {
    if (ui::reducedMotion() || seconds <= 0) return 1.f;
    return ui::ease(std::clamp((float)((nowMs() - since) / (seconds * 1000.0)), 0.f, 1.f));
}
static void block(const ui::Canvas* c, int k) {
    if (!c || !fade) return;
    float pageT = progress(pageAt, ui::time::Slow), rowT = progress(pageAt + 35.0 * k, ui::time::Base);
    fade->row(std::min(pageT, rowT), lroundf((1.f - pageT) * px(8) * pageDir), 0.f);
}
static bool fadeRunning() { return !ui::reducedMotion() && nowMs() - pageAt < ui::time::Slow * 1000.0 + 35.0 * 24 + ui::time::Base * 1000.0; }

// ---- Sessions page ------------------------------------------------------------------------------------------------------
static bool clearShown() { return agents::removableCount(records) >= 2; }
static std::wstring summaryText() {
    int waiting = agents::waitingCount(records);
    int working = (int)std::count_if(records.begin(), records.end(), [](const agents::Record& r) { return r.state == agents::State::Working; });
    bool ru = tr::russian();
    if (waiting) return std::to_wstring(waiting) + (ru ? (ruForm(waiting) == 0 ? L" ждёт вас" : L" ждут вас") : tr::pick(L" waiting for you", L" ждёт вас"));
    if (working) return std::to_wstring(working) + (ru ? (ruForm(working) == 0 ? L" работает" : L" работают") : tr::pick(L" working", L" работает"));
    return L"";
}
// The second line of a session: agent · state · tool. Never prompt or command text (only a tool name is ever recorded).
static std::wstring stateLine(const agents::Record& r) {
    std::wstring agent = agentName(r.agent) + L" · ", tool = agentfiles::wide(r.detail);
    switch (r.state) {
        case agents::State::Waiting:
            return agent + (tool.empty() ? std::wstring(tr::pick(L"waiting for your answer", L"ждёт вашего ответа"))
                                         : std::wstring(tr::pick(L"needs permission: ", L"ждёт разрешения: ")) + tool);
        case agents::State::Working:
            return agent + (tool.empty() ? std::wstring(tr::pick(L"thinking", L"думает")) : std::wstring(tr::pick(L"working", L"работает")) + L" · " + tool);
        case agents::State::Done: return agent + tr::pick(L"done", L"готово");
        default: return agent + (r.quiet ? tr::pick(L"no news for a while", L"давно нет новостей") : tr::pick(L"waiting for a task", L"ждёт задачу"));
    }
}
static void drawRow(const ui::Canvas& c, int k, const RECT& row, unsigned long long now) {
    auto& r = records[k];
    float s = style.s, amount = hotOf(Part::Row, k);
    auto box = D2D1::RectF((float)row.left, (float)row.top + 2 * s, (float)row.right, (float)row.bottom - 2 * s);
    bool waiting = r.state == agents::State::Waiting, working = r.state == agents::State::Working, done = r.state == agents::State::Done;
    auto warn = render::color(style.warning);
    if (waiting) c.fill(box, ui::radius::Base, render::color(style.warning, .16f + .06f * amount));
    else if (amount > .01f) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Hover * amount));
    float cy = (box.top + box.bottom) / 2, ix = (float)px(Side + 8), left = (float)px(Side + 24), edge = (float)(cardWidth - px(Side));
    if (waiting) glyph(c, 0xE7BA, ix, cy, 16 * s, warn);
    else if (working) ring(c, ix, cy, 7.5f * s, spin);
    else if (done) glyph(c, 0xE930, ix, cy, 16 * s, c.accent());
    else if (r.quiet) glyph(c, 0xE916, ix, cy, 16 * s, c.fg(.55f));
    else glyph(c, 0xE99A, ix, cy, 16 * s, c.fg(.55f));
    bool ru = tr::russian();
    std::wstring right = working ? agents::durationText(r.since, now, ru) : done ? agents::agoText(r.since, now, ru) : r.quiet ? agents::durationText(r.time, now, ru) : L"";
    float rightW = waiting ? (float)px(OpenW) : right.empty() ? 0.f : textW(right, ui::font::Caption) + px(4);
    float textRight = edge - rightW - (rightW > 0 ? px(8) : 0);
    RECT title{(LONG)left, (LONG)(cy - px(19)), (LONG)textRight, (LONG)(cy + px(1))};
    RECT line{(LONG)left, (LONG)(cy + px(1)), (LONG)textRight, (LONG)(cy + px(19))};
    float width = textRight - left;
    c.text(fit(agentfiles::nameOf(r), ui::font::Title, width), title, ui::font::Title, DWRITE_FONT_WEIGHT_SEMI_BOLD, waiting ? mix(c.fg(), warn, .45f) : c.fg(.95f));
    c.text(fit(stateLine(r), ui::font::Caption, width), line, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL,
           waiting ? mix(c.fg(ui::alpha::TextDim), warn, .5f) : c.fg(ui::alpha::TextDim));
    if (waiting) {
        RECT o{(LONG)(edge - px(OpenW)), (LONG)(cy - px(14)), (LONG)edge, (LONG)(cy + px(14))};
        auto st = stateOf(Part::Open, k);
        auto pressed = ui::pressedBox(rf(o), st.press(), s);
        c.fill(pressed, ui::radius::Button, render::color(style.warning, .85f + .15f * st.hot));
        ui::pressShade(c, pressed, ui::radius::Button, st.press());
        c.text(tr::pick(L"Go to", L"Перейти"), o, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(skin::onAccent(style.warning)), DWRITE_TEXT_ALIGNMENT_CENTER);
        return;
    }
    // A removable row trades its caption for a small cross while the pointer is on it (removing hides, never deletes work).
    float cross = agents::removable(r) ? amount : 0.f;
    if (!right.empty() && cross < .99f) {
        auto ink = done ? c.accent() : c.fg(.6f);
        ink.a *= 1.f - cross;
        RECT label{(LONG)(edge - rightW), (LONG)(cy - px(11)), (LONG)edge, (LONG)(cy + px(11))};
        c.text(right, label, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, ink, DWRITE_TEXT_ALIGNMENT_TRAILING);
    }
    if (cross > .01f) {
        RECT x{(LONG)(edge + px(4) - px(28)), (LONG)(cy - px(14)), (LONG)(edge + px(4)), (LONG)(cy + px(14))};
        auto st = stateOf(Part::Dismiss, k);
        bool hotX = hoverPart == Part::Dismiss && hoverIndex == k;
        auto xb = ui::pressedBox(rf(x), st.press(), s);
        if (hotX) c.fill(xb, ui::radius::Button, c.fg(ui::alpha::Hover * cross));
        ui::pressShade(c, xb, ui::radius::Button, st.press());
        glyph(c, 0xE711, (x.left + x.right) / 2.f, (x.top + x.bottom) / 2.f, 12 * s, c.fg((hotX ? .85f : .55f) * cross));
    }
}
static int walkSessions(const ui::Canvas* c, unsigned long long now) {
    int W = cardWidth, side = px(Side), blocks = 0;
    block(c, blocks++);
    int right = W - px(12), cy = px(HeaderH) / 2;
    if (!filtered()) {
        RECT gear{right - px(IconButton), cy - px(16), right, cy + px(16)};
        hit(Part::Gear, -1, gear);
        if (c) iconButton(*c, gear, 0xE713, Part::Gear);
        right = gear.left - px(4);
    } else {
        std::wstring all = tr::pick(L"Show all", L"Показать все");
        RECT sa{right - (int)textW(all, ui::font::Caption) - px(8), cy - px(14), right - px(4), cy + px(14)};
        hit(Part::ShowAll, -1, sa);
        if (c) link(*c, sa, all, Part::ShowAll, -1, DWRITE_TEXT_ALIGNMENT_TRAILING);
        right = sa.left - px(8);
    }
    auto summary = filtered() ? std::wstring() : summaryText();
    if (!summary.empty()) {
        RECT r{right - (int)textW(summary, ui::font::Caption) - px(4), 0, right, px(HeaderH)};
        if (c) c->text(summary, r, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, agents::waitingCount(records) ? render::color(style.warning) : c->fg(.6f), DWRITE_TEXT_ALIGNMENT_TRAILING);
        right = r.left - px(8);
    }
    if (clearShown()) {
        std::wstring caption = tr::pick(L"Clear finished", L"Убрать готовые");
        RECT cr{right - (int)textW(caption, ui::font::Caption) - px(24), cy - px(14), right, cy + px(14)};
        hit(Part::ClearDone, -1, cr);
        if (c) {
            auto st = stateOf(Part::ClearDone);
            auto box = ui::pressedBox(rf(cr), st.press(), style.s);
            c->fill(box, ui::radius::Button, c->fg(ui::alpha::Hover * st.hot));
            c->stroke(box, ui::radius::Button, c->fg(ui::alpha::FieldBorder));
            ui::pressShade(*c, box, ui::radius::Button, st.press());
            c->text(caption, cr, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, c->fg(.8f), DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        right = cr.left - px(8);
    }
    if (c) {
        std::wstring heading = filtered() ? agentName(filterAgent) : tr::pick(L"AI agents", L"ИИ-агенты");
        RECT title{side, 0, right, px(HeaderH)};
        c->text(fit(heading, ui::font::Title, (float)(right - side)), title, ui::font::Title, DWRITE_FONT_WEIGHT_SEMI_BOLD, c->fg());
    }
    int y = px(HeaderH);
    int n = (int)records.size(), shown = std::min(n, moreOpen ? MaxExpanded : MaxRows);
    for (int k = 0; k < shown; ++k) {
        block(c, blocks++);
        RECT row{px(Bleed), y, W - px(Bleed), y + px(RowH)};
        hit(Part::Row, k, row);
        int rcy = (row.top + row.bottom) / 2;
        if (records[k].state == agents::State::Waiting) hit(Part::Open, k, {W - side - px(OpenW), rcy - px(14), W - side, rcy + px(14)});
        else if (agents::removable(records[k])) hit(Part::Dismiss, k, {W - side + px(4) - px(28), rcy - px(14), W - side + px(4), rcy + px(14)});
        if (c) drawRow(*c, k, row, now);
        y += px(RowH);
    }
    if (n > shown && !moreOpen) {
        block(c, blocks++);
        RECT more{px(Bleed), y, W - px(Bleed), y + px(32)};
        hit(Part::More, -1, more);
        if (c) {
            float h = hotOf(Part::More);
            if (h > .01f) c->fill(rf(more), ui::radius::Base, c->fg(ui::alpha::Hover * h));
            RECT label{side + px(24), y, W - side, y + px(32)};
            link(*c, label, formatted(tr::pick(L"%d more", L"Ещё %d"), n - shown), Part::More, -1);
        }
        y += px(32);
    }
    if (n == 0) {
        block(c, blocks++);
        y += px(16);
        if (c) glyph(*c, 0xE99A, W / 2.f, y + px(12), 24 * style.s, c->fg(.45f));
        y += px(32);
        RECT head{side, y, W - side, y + px(24)};
        if (c) c->text(filtered() ? tr::pick(L"No sessions right now", L"Сейчас сессий нет") : tr::pick(L"Nobody is working right now", L"Сейчас никто не работает"), head,
                       ui::font::Title, DWRITE_FONT_WEIGHT_SEMI_BOLD, c->fg(.85f), DWRITE_TEXT_ALIGNMENT_CENTER);
        y += px(24);
        std::wstring names;
        std::vector<std::wstring> on;
        for (auto& t : tiles)
            if (t.on && (!filtered() || filterAgent == agents::specOf(t.agent).id)) on.push_back(specName(t.agent));
        for (size_t k = 0; k < on.size(); ++k) names += (k == 0 ? L"" : k + 1 == on.size() ? std::wstring(tr::pick(L" or ", L" или ")) : L", ") + on[k];
        std::wstring hint = filtered() && names.empty() ? agentName(filterAgent) : names;
        hint = hint.empty() ? std::wstring(tr::pick(L"Connect an agent on the Connections page.", L"Подключите агента на странице «Подключения»."))
                            : formatted(tr::pick(L"Start a task in %s: it shows up here.", L"Начните задачу в %s — она появится здесь."), hint);
        int h = wrapHeight(hint, ui::font::Caption, W - 2 * px(32));
        if (c) paragraph(*c, hint, {px(32), y + px(4), W - px(32), y + px(4) + h + px(2)}, ui::font::Caption, c->fg(.6f), DWRITE_FONT_WEIGHT_NORMAL, false, false, DWRITE_TEXT_ALIGNMENT_CENTER);
        y += px(4) + h + px(20);
    }
    if (!filtered()) {
        block(c, blocks++);
        y += px(4);
        if (c) ui::divider(*c, (float)side, (float)(W - side), (float)y);
        RECT foot{0, y, W, y + px(FooterH)};
        hit(Part::Footer, -1, foot);
        if (c) {
            float h = hotOf(Part::Footer);
            if (h > .01f) c->fill(D2D1::RectF((float)px(Bleed), y + 4.f * style.s, (float)(W - px(Bleed)), y + px(FooterH) - 4.f * style.s), ui::radius::Base, c->fg(ui::alpha::Hover * h));
            std::wstring more = tr::pick(L"Connections ›", L"Подключения ›");
            float linkW = textW(more, ui::font::Caption) + px(6);
            RECT lr{(LONG)(W - side - linkW), y, W - side, y + px(FooterH)};
            c->text(more, lr, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, c->accent(.8f + .2f * h), DWRITE_TEXT_ALIGNMENT_TRAILING);
            float x = (float)side, fcy = y + px(FooterH) / 2.f, limit = lr.left - (float)px(8);
            for (auto& t : tiles) {
                if (!t.on) continue;
                auto name = specName(t.agent);
                float w = textW(name, ui::font::Caption) + px(4);
                if (x + px(14) + w > limit) break;
                if (t.signal) c->fill(D2D1::RectF(x + 1 * style.s, fcy - 4 * style.s, x + 9 * style.s, fcy + 4 * style.s), 99, c->accent());
                else glyph(*c, 0xE7BA, x + 5 * style.s, fcy, 11 * style.s, render::color(style.warning));
                RECT nr{(LONG)(x + px(14)), y, (LONG)(x + px(14) + w), y + px(FooterH)};
                c->text(name, nr, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c->fg(ui::alpha::TextDim));
                x += px(14) + w + px(12);
            }
        }
        y += px(FooterH);
    }
    return y + px(4);
}

// ---- Connections page ---------------------------------------------------------------------------------------------------
enum class Link { Off, NoSignal, NoSignalCodex, Working, Error };
static Link linkOf(const Tile& t) {
    if (t.failed) return Link::Error;
    if (!t.on) return Link::Off;
    if (!t.signal) return t.agent == agents::Agent::Codex ? Link::NoSignalCodex : Link::NoSignal;
    return Link::Working;
}
static std::wstring linkText(const Tile& t, unsigned long long now) {
    switch (linkOf(t)) {
        case Link::Off: return tr::pick(L"Not connected", L"Не подключён");
        case Link::NoSignal: return tr::pick(L"Connected. Open a new session: it shows up here", L"Подключён. Откройте новую сессию — она появится здесь");
        case Link::NoSignalCodex: return tr::pick(L"Connected. Codex asks about the hooks: type /hooks and choose Trust", L"Подключён. Codex спросит про хуки — введите /hooks и выберите «Trust»");
        case Link::Working: return formatted(tr::pick(L"Working · last signal %s", L"Работает · последний сигнал %s"), agents::agoText(t.signal, now, tr::russian()));
        default: return tr::pick(L"Could not change the settings file: it is busy or damaged", L"Не удалось изменить файл настроек: он занят или повреждён");
    }
}
// A status line: a glyph (never colour alone) and wrapped text. Returns its height.
enum class Mark { Hollow, Warning, Check, Cross, Spinner };
static int statusLine(const ui::Canvas* c, int x, int y, int right, Mark mark, const std::wstring& text, D2D1_COLOR_F ink, D2D1_COLOR_F markInk) {
    int textLeft = x + px(20), h = wrapHeight(text, ui::font::Caption, right - textLeft);
    if (c) {
        float cy = y + fontPx(ui::font::Caption) * .67f, cx = x + 6 * style.s;
        switch (mark) {
            case Mark::Hollow: c->stroke(D2D1::RectF(cx - 5 * style.s, cy - 5 * style.s, cx + 5 * style.s, cy + 5 * style.s), 99, markInk, 1.2f * style.s); break;
            case Mark::Warning: glyph(*c, 0xE7BA, cx, cy, 12 * style.s, markInk); break;
            case Mark::Check: glyph(*c, 0xE73E, cx, cy, 12 * style.s, markInk); break;
            case Mark::Cross: glyph(*c, 0xE711, cx, cy, 10 * style.s, markInk); break;
            case Mark::Spinner: ring(*c, cx, cy, 5.f * style.s, spin, 1.1f); break;
        }
        paragraph(*c, text, {textLeft, y, right, y + h + px(2)}, ui::font::Caption, ink);
    }
    return h;
}
// The help shared by the confirmation and "What changed": how many commands go into which file, and the copy.
static int fileHelp(const ui::Canvas* c, const Tile& t, int x, int y, int right, bool done) {
    auto file = agentfiles::hooksFile(t.agent);
    int n = (int)agents::specOf(t.agent).events.size();
    bool ru = tr::russian();
    std::wstring first = done ? (ru ? formatted(ruForm(n) == 0 ? L"NotNow добавил %d команду в файл" : ruForm(n) == 1 ? L"NotNow добавил %d команды в файл" : L"NotNow добавил %d команд в файл", n)
                                    : formatted(tr::pick(L"NotNow added %d commands to the file", L"NotNow добавил %d команд в файл"), n))
                              : (ru ? formatted(ruForm(n) == 0 ? L"NotNow добавит %d команду в файл" : ruForm(n) == 1 ? L"NotNow добавит %d команды в файл" : L"NotNow добавит %d команд в файл", n)
                                    : formatted(tr::pick(L"NotNow adds %d commands to the file", L"NotNow добавит %d команд в файл"), n));
    auto path = shownPath(file);
    auto backup = fileName(file) + L".notnow-backup";
    std::wstring last = done ? formatted(tr::pick(L"A copy from before the change: %s", L"Копия файла до изменения: %s"), backup)
                             : formatted(tr::pick(L"Other settings stay as they are. A copy of the file is kept: %s", L"Другие настройки не меняются. Копия файла сохранится: %s"), backup);
    int w = right - x, top = y;
    int h1 = wrapHeight(first, ui::font::Caption, w);
    if (c) paragraph(*c, first, {x, y, right, y + h1 + px(2)}, ui::font::Caption, c->fg(.9f));
    y += h1 + px(2);
    int h2 = wrapHeight(path, ui::font::Caption, w, DWRITE_FONT_WEIGHT_NORMAL, true, true);
    if (c) paragraph(*c, path, {x, y, right, y + h2 + px(2)}, ui::font::Caption, c->fg(.9f), DWRITE_FONT_WEIGHT_NORMAL, true, true);
    y += h2 + px(4);
    int h3 = wrapHeight(last, ui::font::Caption, w);
    if (c) paragraph(*c, last, {x, y, right, y + h3 + px(2)}, ui::font::Caption, c->fg(ui::alpha::TextDim));
    y += h3;
    return y - top;
}
static int walkTile(const ui::Canvas* c, int k, int y, unsigned long long now) {
    auto& t = tiles[k];
    int W = cardWidth, left = px(Side), right = W - px(Side), x = left + px(Pad), inner = right - px(Pad);
    int top = y;
    y += px(Pad);
    // name and switch
    RECT sw{inner - px(40), y + px(2), inner, y + px(22)};
    hit(Part::Toggle, k, {sw.left - px(8), y - px(4), sw.right + px(6), y + px(28)});
    int nameH = px(24);
    int startY = y;
    y += nameH + px(4);
    int bodyTop = y;
    // body (measured here, drawn after the tile background below)
    auto body = [&](const ui::Canvas* cc) {
        int yy = bodyTop;
        if (t.confirming) {
            yy += fileHelp(cc, t, x, yy, inner, false) + px(12);
            std::wstring connect = tr::pick(L"Connect", L"Подключить"), cancel = tr::get(tr::Cancel);
            int cw = buttonWidth(connect, 104), nw = buttonWidth(cancel);
            RECT ok{inner - cw, yy, inner, yy + px(ButtonH)}, no{ok.left - px(8) - nw, yy, ok.left - px(8), yy + px(ButtonH)};
            if (!cc) {
                hit(Part::Cancel, k, no);
                hit(Part::Confirm, k, ok);
            } else {
                ui::button(*cc, rf(no), cancel, ui::Kind::Normal, stateOf(Part::Cancel, k));
                ui::button(*cc, rf(ok), connect, ui::Kind::Primary, stateOf(Part::Confirm, k));
            }
            return yy + px(ButtonH) - bodyTop;
        }
        auto l = linkOf(t);
        Mark mark = l == Link::Off ? Mark::Hollow : l == Link::Working ? Mark::Check : l == Link::Error ? Mark::Cross : Mark::Warning;
        D2D1_COLOR_F ink{}, markInk{};
        if (cc) {
            ink = l == Link::Error ? render::color(style.danger) : l == Link::Off ? cc->fg(.6f) : cc->fg(.88f);
            markInk = l == Link::Error ? render::color(style.danger) : l == Link::Off ? cc->fg(.45f) : l == Link::Working ? cc->accent() : render::color(style.warning);
        }
        yy += statusLine(cc, x, yy, inner, mark, linkText(t, now), ink, markInk);
        if (!t.on) return yy - bodyTop;
        yy += px(4);
        std::wstring test = tr::pick(L"Test connection", L"Проверить связь"), what = tr::pick(L"What changed", L"Что изменено");
        RECT tl{x, yy, x + (int)textW(test, ui::font::Caption) + px(4), yy + px(LinkH)};
        RECT wl{tl.right + px(16), yy, tl.right + px(16) + (int)textW(what, ui::font::Caption) + px(4), yy + px(LinkH)};
        if (!cc) {
            if (t.test != Tile::Running) hit(Part::TestLink, k, tl);
            hit(Part::DetailsLink, k, wl);
        } else {
            if (t.test == Tile::Running) cc->text(test, tl, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, cc->fg(.45f));
            else link(*cc, tl, test, Part::TestLink, k);
            link(*cc, wl, what, Part::DetailsLink, k);
        }
        yy += px(LinkH);
        if (t.test != Tile::None) {
            yy += px(2);
            std::wstring line = t.test == Tile::Running ? tr::pick(L"Checking…", L"Проверяю…")
                                : t.test == Tile::Ok    ? tr::pick(L"NotNow receives signals. Now start a session in the agent", L"NotNow принимает сигналы. Осталось начать сессию в агенте")
                                                        : tr::pick(L"NotNow's helper did not answer. Turn the switch off and on", L"Программа NotNow не отвечает. Выключите и включите переключатель");
            Mark m = t.test == Tile::Running ? Mark::Spinner : t.test == Tile::Ok ? Mark::Check : Mark::Cross;
            D2D1_COLOR_F li{}, lm{};
            if (cc) {
                li = t.test == Tile::Fail ? render::color(style.danger) : cc->fg(.85f);
                lm = t.test == Tile::Fail ? render::color(style.danger) : cc->accent();
            }
            yy += statusLine(cc, x, yy, inner, m, line, li, lm) + px(4);
        }
        if (t.details) {
            yy += px(6);
            if (cc) ui::divider(*cc, (float)x, (float)inner, (float)yy);
            yy += px(8);
            yy += fileHelp(cc, t, x, yy, inner, true) + px(8);
            std::wstring open = tr::pick(L"Open folder", L"Открыть папку");
            RECT ob{x, yy, x + buttonWidth(open), yy + px(SmallButtonH)};
            if (!cc) hit(Part::OpenFolder, k, ob);
            else ui::button(*cc, rf(ob), open, ui::Kind::Normal, stateOf(Part::OpenFolder, k));
            yy += px(SmallButtonH) + px(6);
        }
        std::wstring own = tr::pick(L"Own icon on the panel", L"Отдельный значок на панели");
        RECT cb{x, yy, inner, yy + px(CheckH)};
        if (!cc) hit(Part::PinCheck, k, cb);
        else ui::check(*cc, rf(cb), own, agents::isPinned(pins, agents::specOf(t.agent).id), stateOf(Part::PinCheck, k), ui::font::Caption);
        yy += px(CheckH);
        return yy - bodyTop;
    };
    int bodyH = body(nullptr);
    y = bodyTop + bodyH + px(Pad);
    if (c) {
        RECT tile{left, top, right, y};
        c->fill(rf(tile), ui::radius::Card, c->fg(.035f));
        c->stroke(rf(tile), ui::radius::Card, t.confirming ? c->accent(.55f) : c->fg(ui::alpha::Border));
        RECT name{x, startY, sw.left - px(8), startY + nameH};
        c->text(fit(specName(t.agent), ui::font::Title, (float)(name.right - name.left)), name, ui::font::Title, DWRITE_FONT_WEIGHT_SEMI_BOLD, c->fg(.95f));
        ui::toggle(*c, rf(sw), t.on || t.confirming, stateOf(Part::Toggle, k));
        body(c);
    }
    return y - top;
}
static int walkConnections(const ui::Canvas* c, unsigned long long now) {
    int W = cardWidth, side = px(Side), blocks = 0;
    block(c, blocks++);
    int cy = px(HeaderH) / 2;
    RECT back{px(8), cy - px(16), px(8) + px(IconButton), cy + px(16)};
    hit(Part::Back, -1, back);
    if (c) {
        iconButton(*c, back, 0xE72B, Part::Back);
        RECT title{back.right + px(6), 0, W - side, px(HeaderH)};
        c->text(tr::pick(L"Connections", L"Подключения"), title, ui::font::Title, DWRITE_FONT_WEIGHT_SEMI_BOLD, c->fg());
    }
    int y = px(HeaderH);
    std::wstring about = tr::pick(L"NotNow learns what an agent is doing through its hooks: short commands the agent runs itself. Prompt and command text is never stored or shown.",
                                  L"NotNow узнаёт, чем занят агент, через его хуки — короткие команды, которые агент запускает сам. Тексты запросов и команд не сохраняются и не показываются.");
    int h = wrapHeight(about, ui::font::Caption, W - 2 * side);
    if (c) paragraph(*c, about, {side, y, W - side, y + h + px(2)}, ui::font::Caption, c->fg(ui::alpha::TextDim));
    y += h + px(12);
    block(c, blocks++);
    bool anyPresent = std::any_of(tiles.begin(), tiles.end(), [](const Tile& t) { return t.present; });
    RECT group{side, y, W - side, y + px(24)};
    if (c) c->text(anyPresent ? tr::pick(L"Found on this PC", L"Найдены на этом ПК") : tr::pick(L"No supported agent found on this PC", L"На этом ПК нет поддерживаемых агентов"),
                   group, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, c->fg(.6f));
    y += px(24) + px(4);
    std::wstring missing;
    for (int k = 0; k < (int)tiles.size(); ++k) {
        if (!tiles[k].present) {
            missing += (missing.empty() ? L"" : L", ") + specName(tiles[k].agent);
            continue;
        }
        block(c, blocks++);
        y += walkTile(c, k, y, now) + px(TileGap);
    }
    if (!missing.empty()) {
        block(c, blocks++);
        auto line = formatted(tr::pick(L"Not found on this PC: %s", L"Не найдены на этом ПК: %s"), missing);
        int mh = wrapHeight(line, ui::font::Caption, W - 2 * side);
        if (c) paragraph(*c, line, {side, y + px(6), W - side, y + px(6) + mh + px(2)}, ui::font::Caption, c->fg(.55f));
        y += mh + px(12);
    }
    // scripts of your own: folded, for developers
    block(c, blocks++);
    RECT dev{px(Bleed), y, W - px(Bleed), y + px(32)};
    hit(Part::DevToggle, -1, dev);
    if (c) {
        float dh = hotOf(Part::DevToggle);
        if (dh > .01f) c->fill(rf(dev), ui::radius::Base, c->fg(ui::alpha::Hover * dh));
        std::wstring caption = tr::pick(L"Your own script or program", L"Свой скрипт или программа");
        RECT label{side, y, W - side, y + px(32)};
        c->text(caption, label, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, c->fg(.85f));
        float ax = side + textW(caption, ui::font::Caption) + px(10), ay = y + px(16), a = 3.5f * style.s;
        auto ink = c->fg(.6f + .3f * dh);
        if (devOpen) {
            c->line(D2D1::Point2F(ax - a, ay - a * .5f), D2D1::Point2F(ax, ay + a * .5f), ink, 1.5f * style.s);
            c->line(D2D1::Point2F(ax, ay + a * .5f), D2D1::Point2F(ax + a, ay - a * .5f), ink, 1.5f * style.s);
        } else
            ui::chevron(*c, ax, ay, true, ink);
    }
    y += px(32);
    if (devOpen) {
        int x = side, right = W - side;
        std::wstring help = tr::pick(L"For scripts of your own: add a name, then the script reports its state with the command below. Only the state is recorded.",
                                     L"Для своих скриптов: добавьте название — скрипт будет сообщать своё состояние командой ниже. Записывается только состояние.");
        int hh = wrapHeight(help, ui::font::Caption, right - x);
        if (c) paragraph(*c, help, {x, y + px(2), right, y + px(2) + hh + px(2)}, ui::font::Caption, c->fg(ui::alpha::TextDim));
        y += hh + px(10);
        for (int k = 0; k < (int)customs.size(); ++k) {
            auto& cu = customs[k];
            std::wstring copy = nowMs() - cu.copiedAt < 2000 ? tr::pick(L"Copied", L"Скопировано") : tr::pick(L"Copy", L"Копировать");
            std::wstring remove = tr::pick(L"Remove", L"Удалить");
            int rw = buttonWidth(remove, 72), cw = std::max(buttonWidth(tr::pick(L"Copy", L"Копировать"), 72), buttonWidth(tr::pick(L"Copied", L"Скопировано"), 72));
            RECT rb{right - rw, y, right, y + px(SmallButtonH)}, cb{rb.left - px(8) - cw, y, rb.left - px(8), y + px(SmallButtonH)};
            hit(Part::CopyCustom, k, cb);
            hit(Part::RemoveCustom, k, rb);
            if (c) {
                RECT name{x, y, cb.left - px(8), y + px(SmallButtonH)};
                c->text(fit(agentfiles::wide(cu.name), ui::font::Caption, (float)(name.right - name.left)), name, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, c->fg(.9f));
                ui::button(*c, rf(cb), copy, ui::Kind::Normal, stateOf(Part::CopyCustom, k));
                ui::button(*c, rf(rb), remove, ui::Kind::Normal, stateOf(Part::RemoveCustom, k));
            }
            y += px(SmallButtonH) + px(4);
            auto cmd = reportCommand(cu.id);
            int ch = wrapHeight(cmd, ui::font::Caption, right - x - px(16), DWRITE_FONT_WEIGHT_NORMAL, true, true);
            if (c) {
                c->fill(D2D1::RectF((float)x, (float)y, (float)right, (float)(y + ch + px(12))), ui::radius::Field, c->fg(.05f));
                paragraph(*c, cmd, {x + px(8), y + px(6), right - px(8), y + px(6) + ch + px(2)}, ui::font::Caption, c->fg(.85f), DWRITE_FONT_WEIGHT_NORMAL, true, true);
            }
            y += ch + px(12) + px(2);
            std::wstring own = tr::pick(L"Own icon on the panel", L"Отдельный значок на панели");
            RECT pb{x, y, right, y + px(CheckH)};
            hit(Part::PinCustom, k, pb);
            if (c) ui::check(*c, rf(pb), own, agents::isPinned(pins, cu.id), stateOf(Part::PinCustom, k), ui::font::Caption);
            y += px(CheckH) + px(8);
        }
        RECT add{x, y, right, y + px(32)};
        hit(Part::AddCustom, -1, add);
        if (c) {
            auto st = stateOf(Part::AddCustom);
            auto box = ui::pressedBox(rf(add), st.press(), style.s);
            if (st.hot > .01f) c->fill(box, ui::radius::Button, c->fg(ui::alpha::Hover * st.hot));
            c->stroke(box, ui::radius::Button, c->fg(ui::alpha::Border));
            ui::pressShade(*c, box, ui::radius::Button, st.press());
            c->text(tr::pick(L"+ Add agent", L"+ Добавить агента"), add, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, st.hot > .5f ? c->accent() : c->fg(.75f), DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        y += px(32) + px(4);
    }
    if (anyOn()) {
        block(c, blocks++);
        y += px(12);
        std::wstring all = tr::pick(L"Disconnect all", L"Отключить всех");
        std::wstring why = tr::pick(L"Do this before you uninstall NotNow", L"Сделайте это перед удалением NotNow");
        int bw = buttonWidth(all), right = W - side;
        RECT b{right - bw, y, right, y + px(ButtonH)};
        int wh = wrapHeight(why, ui::font::Caption, b.left - px(12) - side);
        int rowH = std::max(px(ButtonH), wh);
        b.top = y + (rowH - px(ButtonH)) / 2;
        b.bottom = b.top + px(ButtonH);
        hit(Part::DisconnectAll, -1, b);
        if (c) {
            paragraph(*c, why, {side, y + (rowH - wh) / 2, b.left - px(12), y + (rowH - wh) / 2 + wh + px(2)}, ui::font::Caption, c->fg(.6f));
            ui::button(*c, rf(b), all, ui::Kind::Normal, stateOf(Part::DisconnectAll), ui::font::Caption);
        }
        y += rowH;
    }
    return y + px(12);
}
static int walk(const ui::Canvas* c) {
    targets.clear();
    auto now = agentfiles::fileTimeNow();
    return page == Page::Sessions ? walkSessions(c, now) : walkConnections(c, now);
}
static int measureHeight() { return walk(nullptr); }
static void hitTest(int x, int y, Part& part, int& index) {
    part = Part::None;
    index = -1;
    for (auto& t : targets)
        if (x >= t.r.left && x < t.r.right && y >= t.r.top && y < t.r.bottom) part = t.part, index = t.index;
}
static RECT targetRect(Part p, int i) {
    for (auto& t : targets)
        if (t.part == p && t.index == i) return t.r;
    return {};
}

// ---- Window -------------------------------------------------------------------------------------------------------------
static float openVisibility() { return ui::popupVisible(openedAt, closingAt, closing, nowMs()); }
static void applyGeometry() {
    float visible = openVisibility();
    int height = std::max(1, heightShown > 0 ? (int)lroundf(heightShown) : contentHeight);
    frameShown.apply(window, flyouts::frame(placement, visible, cardWidth, height, contentHeight, dpi), visible, !flyout.on);
}
static void startClose() {
    if (closing) return;
    closing = true;
    closingAt = nowMs();
    wake();
}
static void drawContent(ID2D1RenderTarget* rt) {
    ui::Canvas c{rt, device.write, style};
    ui::FadeLayers layers(rt);
    fade = &layers;
    walk(&c);
    layers.end();
    fade = nullptr;
}
static void draw() {
    RECT r;
    GetClientRect(window, &r);
    if (flyout.on) {
        auto rt = flyout.begin(device, window, std::clamp(openVisibility(), 0.f, 1.f), style.bg, style.s);
        if (!rt) return;
        drawContent(rt);
        flyout.end();
        return;
    }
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
    bool busy = ui::popupMoving(openedAt, closingAt, closing, now) || fadeRunning();
    if (hoverPart != Part::None) hot.emplace(keyOf(hoverPart, hoverIndex), 0.f);
    if (hoverPart == Part::Open || hoverPart == Part::Dismiss) hot.emplace(keyOf(Part::Row, hoverIndex), 0.f);
    for (auto it = hot.begin(); it != hot.end();) {
        Part p = (Part)(it->first >> 32);
        int i = (int)(it->first & 0xFFFFFFFF) - 1;
        bool want = hovered(p, i);
        busy |= ui::approach(it->second, want ? 1.f : 0.f, dt, ui::time::Hover);
        if (!want && it->second <= 0.f) it = hot.erase(it);
        else ++it;
    }
    bool anyWorking = page == Page::Sessions && std::any_of(records.begin(), records.end(), [](const agents::Record& r) { return r.state == agents::State::Working; });
    bool testing = page == Page::Connections && std::any_of(tiles.begin(), tiles.end(), [](const Tile& t) { return t.test == Tile::Running; });
    if ((anyWorking || testing) && !ui::reducedMotion()) {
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
struct TestJob {
    HWND window;
    agents::Agent agent;
};
static void startTest(Tile& t) {
    t.test = Tile::Running;
    auto job = new TestJob{window, t.agent};
    HANDLE thread = CreateThread(nullptr, 0, [](void* arg) -> DWORD {
        auto job = (TestJob*)arg;
        bool ok = agentfiles::testHook(job->agent);
        PostMessageW(job->window, TestDone, (WPARAM)job->agent, ok ? 1 : 0);
        delete job;
        return 0;
    }, job, 0, nullptr);
    if (thread) CloseHandle(thread);
    else {
        delete job;
        t.test = Tile::Fail;
    }
}
static void connectTile(Tile& t, bool on) {
    bool ok = agentfiles::connect(t.agent, on, agentfiles::hookProgram((const void*)&configPath));
    t.failed = !ok;
    t.confirming = false;
    t.details = false;
    t.test = Tile::None;
    if (ok && !on) unpin(agents::specOf(t.agent).id); // a disconnected agent leaves the panel too
}
static void addCustom() { // ask for a name, then make the agent; its command is shown with a Copy button (nothing is copied silently)
    auto list = agentfiles::readCustomAgents();
    int n = 1;
    while (std::any_of(list.begin(), list.end(), [&](const agents::CustomAgent& ca) { return ca.id == "agent" + std::to_string(n); })) ++n;
    std::wstring name = tr::pick(L"Custom agent ", L"Мой агент ") + std::to_wstring(n);
    filesdialog::Spec spec{tr::pick(L"Agent name", L"Название агента"), tr::pick(L"How the card and the panel call it", L"Так его будет видно в карточке и на панели"),
                           tr::pick(L"Add", L"Добавить"), tr::get(tr::Cancel)};
    spec.input = &name;
    spec.primary = true;
    tip.hideNow();
    modalOpen = true;
    bool accepted = filesdialog::ask(device, style, window, spec);
    modalOpen = false;
    SetForegroundWindow(window);
    for (auto& ch : name)
        if (ch == L'\t' || ch == L'\r' || ch == L'\n') ch = L' ';
    while (!name.empty() && name.back() == L' ') name.pop_back();
    while (!name.empty() && name.front() == L' ') name.erase(0, 1);
    if (accepted && !name.empty()) {
        std::string id = agents::slugOf(agentfiles::utf8(name));
        if (id.empty() || agents::specById(id)) id = "agent" + std::to_string(n);
        for (int k = 2; std::any_of(list.begin(), list.end(), [&](const agents::CustomAgent& ca) { return ca.id == id; }); ++k) id = id.substr(0, id.find_last_of('-')) + "-" + std::to_string(k);
        agentfiles::addCustomAgent(id, agentfiles::utf8(name));
    }
    load();
    relayout();
}
static void activate(Part part, int index) {
    bool tile = index >= 0 && index < (int)tiles.size(), custom = index >= 0 && index < (int)customs.size();
    bool row = index >= 0 && index < (int)records.size();
    switch (part) {
        case Part::Row:
        case Part::Open:
            if (row) {
                agentfiles::show(records[index]);
                startClose();
            }
            return;
        case Part::Dismiss:
            if (row && agents::removable(records[index])) agentfiles::dismiss(records[index]);
            hoverPart = Part::None;
            hoverIndex = -1;
            tip.leave();
            break;
        case Part::ClearDone:
            for (auto& r : records)
                if (agents::removable(r)) agentfiles::dismiss(r);
            hoverPart = Part::None;
            break;
        case Part::ShowAll: filterAgent.clear(); break;
        case Part::Gear:
        case Part::Footer: load(); goPage(Page::Connections); return;
        case Part::Back: load(); goPage(Page::Sessions); return;
        case Part::More: moreOpen = true; break;
        case Part::Toggle:
            if (!tile) return;
            if (tiles[index].confirming) tiles[index].confirming = false;
            else if (tiles[index].on) connectTile(tiles[index], false); // switching off: at once, nothing to ask
            else {
                tiles[index].confirming = true; // switching on: say what changes first
                tiles[index].failed = false;
            }
            break;
        case Part::Cancel:
            if (tile) tiles[index].confirming = false;
            break;
        case Part::Confirm:
            if (tile) connectTile(tiles[index], true);
            break;
        case Part::TestLink:
            if (tile && tiles[index].test != Tile::Running) startTest(tiles[index]);
            break;
        case Part::DetailsLink:
            if (tile) tiles[index].details = !tiles[index].details;
            break;
        case Part::OpenFolder:
            if (tile) {
                auto args = L"/select,\"" + agentfiles::hooksFile(tiles[index].agent) + L"\"";
                ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
            }
            break;
        case Part::PinCheck:
            if (tile) savePins(agents::togglePin(pins, agents::specOf(tiles[index].agent).id));
            break;
        case Part::DevToggle: devOpen = !devOpen; break;
        case Part::AddCustom: addCustom(); return;
        case Part::CopyCustom:
            if (custom) {
                copyToClipboard(window, reportCommand(customs[index].id));
                customs[index].copiedAt = nowMs();
            }
            break;
        case Part::RemoveCustom:
            if (custom) {
                unpin(customs[index].id);
                agentfiles::removeCustomAgent(customs[index].id);
            }
            break;
        case Part::PinCustom:
            if (custom) savePins(agents::togglePin(pins, customs[index].id));
            break;
        case Part::DisconnectAll:
            for (auto& t : tiles)
                if (t.on) connectTile(t, false);
            break;
        default: return;
    }
    load();
    relayout();
}
static void hoverTip(HWND w, Part part, int index) {
    const wchar_t* text = part == Part::Gear ? tr::pick(L"Connections", L"Подключения")
                          : part == Part::Back ? tr::pick(L"Back", L"Назад")
                          : part == Part::Dismiss ? tr::pick(L"Remove from the list", L"Убрать из списка")
                                                  : nullptr;
    if (!text) {
        tip.leave();
        return;
    }
    POINT origin{0, 0};
    ClientToScreen(w, &origin);
    auto r = targetRect(part, index);
    RECT anchor{r.left + origin.x, r.top + origin.y, r.right + origin.x, r.bottom + origin.y};
    tip.hover(device, style, text, anchor, ui::TipSide::Above);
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
        case TestDone:
            for (auto& t : tiles)
                if ((WPARAM)t.agent == a && t.test == Tile::Running) t.test = b ? Tile::Ok : Tile::Fail;
            load();
            relayout();
            return 0;
        case WM_MOUSEMOVE: {
            Part part;
            int index;
            hitTest(GET_X_LPARAM(b), GET_Y_LPARAM(b), part, index);
            if (part != hoverPart || index != hoverIndex) {
                hoverPart = part;
                hoverIndex = index;
                hoverTip(w, part, index);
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
            if (a == VK_ESCAPE) {
                if (page == Page::Connections && !filtered() && (anyOn() || !records.empty())) activate(Part::Back, -1); // Esc: back, then close
                else startClose();
            } else if (a == VK_DELETE && page == Page::Sessions && agents::removableCount(records) > 0)
                activate(Part::ClearDone, -1); // the keyboard way to "Clear finished"
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(a) == WA_INACTIVE) {
                if (activated && !modalOpen) startClose();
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
    std::wstring pageArg;
    int argc = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (args) {
        for (int i = 1; i < argc; ++i) {
            if (!wcscmp(args[i], L"--config") && i + 1 < argc) configPath = args[++i];
            else if (!wcscmp(args[i], L"--agent") && i + 1 < argc) filterAgent = agentfiles::utf8(args[++i]);
            else if (!wcscmp(args[i], L"--page") && i + 1 < argc) pageArg = args[++i];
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
    if (!device.write) device.factories(); // text is measured before the first frame
    if (glassOn) flyout.enable(window, style.bg);
    cardWidth = px(CardW);
    DWORD corner = ui::radius::windowCorners();
    DwmSetWindowAttribute(window, 33, &corner, sizeof(corner));
    COLORREF border = ui::blend(style.bg, style.fg, (int)(ui::alpha::Border * 100));
    if (!glassOn) DwmSetWindowAttribute(window, 34, &border, sizeof(border));
    load();
    // Nothing connected and nothing running: the card is where an agent gets connected.
    if (pageArg == L"connections") page = Page::Connections;
    else if (pageArg != L"sessions" && !filtered() && !anyOn() && records.empty()) page = Page::Connections;
    openedAt = nowMs();
    pageAt = openedAt;
    contentHeight = measureHeight();
    heightShown = (float)contentHeight;
    placement = flyouts::placeNow(configPath.c_str(), anchored, POINT{anchorX, anchorY}, cardWidth, dpi);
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
