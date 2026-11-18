// Part of onboarding.cpp (included inside its unnamed namespace, after the shared state: config, root, parent, style, device).
// The first-run wizard (owner, 11.11.2026): five short steps instead of the fifteen-page guide on the very first start.
//   1 what changed (the panel replaced the Windows taskbar) and how to take everything back
//   2 the look: four themes, applied at once
//   3 windows arrange themselves, or stay as in Windows
//   4 the main key, with a "try it" that watches the launcher open
//   5 three shortcuts to start with, start with Windows, the guide
// Rules it follows: one decision per step, every choice applies at once and is visible on the real panel behind the
// window, Esc or the close button leaves with the defaults, nothing has to be read to get through (Enter five times).
// One window, one Direct2D target: the whole step slides and fades as a single picture (motion tokens Close/Open), the
// pictures are drawn from the theme's colours. Reduced motion: every transition and picture is in its final state at once.
// Test hooks: property NotNow.Onboarding.Wizard = step + 1, WM_APP + 95 (wParam: step) shows a step, WM_COMMAND with an
// element id presses it (12 closes, as in the guide).
namespace wizard {
enum Item { Next = 11, Close = 12, Guide = 13, Back = 20, Autostart = 21, Card = 100 }; // Card + n: the choices of a step
constexpr int Steps = 5;
constexpr UINT StepMessage = WM_APP + 95;
constexpr float Width = 780, Height = 590, Side = 48;
enum class Result { Closed, OpenGuide };

struct Element {
    int id;
    RECT box;
};
HWND wnd = nullptr;
render::HwndTarget target;
vsync::Pump pump;
double last = 0;
int step = 0, leaving = -1, direction = 1;
float change = 1.f;   // seconds since the step change started (the old step leaves in Close, the new one comes in Open)
float age = 0.f;      // seconds the current step has been shown: its picture plays once
std::vector<Element> elements;
std::map<int, float> hover;
int hot = 0, focus = 0;
bool focusShown = false; // the ring appears only after the keyboard was used
motion::Press press;
int theme = -1, packs = 0;
bool tilingOn = true, winKey = true, autostartOn = false, configGiven = false, autostartShown = false;
bool tried = false, finished = false; // finished: left through "Done" (only then the start-with-Windows box is applied)
float fit = 1.f; // < 1 on a small screen: the whole window is drawn smaller so the buttons stay on it (R2)
float triedAmount = 0.f, cardAge = 9.f;
Result result = Result::Closed;

int P(float dip) { return (int)lroundf(dip * style.s); }
bool still() { return ui::reducedMotion(); }
COLORREF hex(const wchar_t* text) { // "181B24" -> a colour, without a colour literal in the code
    unsigned long v = wcstoul(text, nullptr, 16);
    return (COLORREF)(((v >> 16) & 255) | (v & 0xFF00) | ((v & 255) << 16));
}
skin::Palette paletteOf(int index) {
    if (index == 1) return skin::light();
    if (index == 2) return skin::material(skin::readSeed(), skin::appsUseLight());
    if (index == 3) return skin::clarity(skin::appsUseLight());
    return {hex(L"181B24"), hex(L"C6D0F5"), hex(L"8CAAEE"), hex(L"8B91AD")};
}
std::wstring themeName(int index) {
    const wchar_t* en[] = {L"Dark", L"Light", L"From wallpaper", L"Liquid"};
    const wchar_t* ru[] = {L"Тёмная", L"Светлая", L"Под обои", L"Liquid"};
    return pick(en[index], ru[index]);
}
// The monitor the user is working on: under the pointer, else the main one (R45).
HMONITOR workMonitor() {
    POINT at{};
    return GetCursorPos(&at) ? MonitorFromPoint(at, MONITOR_DEFAULTTOPRIMARY) : MonitorFromWindow(nullptr, MONITOR_DEFAULTTOPRIMARY);
}
// Style for `dpi`, scaled down when the window would not fit the work area of `monitor` (1366x768 at 125 %, 1080p at 175 %).
void initStyle(int dpi, HMONITOR monitor, DWORD look) {
    style.init(config.c_str(), dpi);
    MONITORINFO mi{sizeof(mi)};
    fit = 1.f;
    if (GetMonitorInfoW(monitor, &mi)) {
        workarea::trimPanels(mi);
        float full = style.s;
        RECT b{0, 0, (LONG)lroundf(Width * full), (LONG)lroundf(Height * full)};
        AdjustWindowRectExForDpi(&b, look, FALSE, WS_EX_APPWINDOW, dpi);
        float ncW = (float)(b.right - b.left) - Width * full, ncH = (float)(b.bottom - b.top) - Height * full;
        float kw = ((mi.rcWork.right - mi.rcWork.left) - 16 - ncW) / (Width * full), kh = ((mi.rcWork.bottom - mi.rcWork.top) - 16 - ncH) / (Height * full);
        fit = std::clamp(std::min(kw, kh), .55f, 1.f);
    }
    style.s *= fit;
}
void readChoices() {
    auto palette = ini(config.c_str(), L"appearance", L"palette", L"aether");
    theme = palette == L"light" ? 1 : palette == L"material" ? 2 : palette == L"clarity" ? 3 : palette == L"aether" ? 0 : -1;
    tilingOn = GetPrivateProfileIntW(L"windows", L"tiling", 1, config.c_str()) != 0;
    winKey = ini(config.c_str(), L"keys", L"modifier", L"win") == L"win";
    if (storepkg::packaged()) { // the manifest StartupTask ships disabled: pre-selected "on" while it was never switched by anyone
        int state = autostart::taskState(), fromConfig = (int)GetPrivateProfileIntW(L"general", L"autostart", -1, config.c_str());
        autostartOn = fromConfig >= 0 ? fromConfig == 1 : (state == autostart::TaskDisabled || autostart::taskOn(state));
    } else
        autostartOn = configGiven ? GetPrivateProfileIntW(L"general", L"autostart", 0, config.c_str()) == 1 : autostart::enabled();
    packs = 0;
    for (auto& pack : availableThemePacks())
        if (pack.problem.empty() && !pack.changes.empty()) ++packs;
}
void wakeUp() {
    if (!pump.running()) pump.start(wnd, FrameMessage, 0);
    if (!last) last = vsync::nowMs();
    pump.enable(true);
}
void chrome() {
    BOOL dark = !skin::isLight(style.bg);
    COLORREF caption = style.chrome, ink = style.fg, border = style.chrome;
    DwmSetWindowAttribute(wnd, 20, &dark, sizeof(dark));
    DwmSetWindowAttribute(wnd, 35, &caption, sizeof(caption));
    DwmSetWindowAttribute(wnd, 36, &ink, sizeof(ink));
    DwmSetWindowAttribute(wnd, 34, &border, sizeof(border));
}
std::wstring keyOf(const wchar_t* name, const wchar_t* fallback) { return keyText(config.c_str(), Key{L"", L"", name, fallback}, shell); }

// ---- layout ---------------------------------------------------------------------------------------------------------
RECT box(float x, float y, float w, float h) { return RECT{P(x), P(y), P(x + w), P(y + h)}; }
void layout() {
    elements.clear();
    float inner = Width - 2 * Side;
    if (step == 1)
        for (int i = 0; i < 4; ++i) elements.push_back({Card + i, box(Side + i * (162 + 12), 152, 162, 236)});
    if (step == 2)
        for (int i = 0; i < 2; ++i) elements.push_back({Card + i, box(Side + i * (336 + 12), 156, 336, 244)});
    if (step == 3)
        for (int i = 0; i < 2; ++i) elements.push_back({Card + i, box(Side, 152 + i * 84.f, inner, 76)});
    if (step == 4) {
        elements.push_back({Autostart, box(Side - 12, 322, inner + 12, 44)});
        elements.push_back({Guide, box(Side - 12, 372, 262, 36)});
    }
    if (step < Steps - 1) elements.push_back({Close, box(Side - 12, Height - 54, 132, 36)}); // on the last step "Done" is the way out
    if (step > 0) elements.push_back({Back, box(Width - Side - 136 - 8 - 104, Height - 54, 104, 36)});
    elements.push_back({Next, box(Width - Side - 136, Height - 54, 136, 36)});
}
const Element* element(int id) {
    for (auto& e : elements)
        if (e.id == id) return &e;
    return nullptr;
}
int hit(POINT at) {
    for (auto& e : elements)
        if (PtInRect(&e.box, at)) return e.id;
    return 0;
}
ui::State stateOf(int id) {
    ui::State s;
    s.hot = hover[id];
    s.pressed = press.of(id);
    s.focus = focusShown && focus == id;
    return s;
}

// ---- pictures -------------------------------------------------------------------------------------------------------
float span(float t, float from, float length) { return still() ? 1.f : ui::ease(std::clamp((t - from) / length, 0.f, 1.f)); }
// A small desktop in the colours of `p`: the wallpaper, the panel at the top and two windows side by side.
void miniDesktop(const ui::Canvas& c, D2D1_RECT_F r, const skin::Palette& p, float rad) {
    float w = r.right - r.left, h = r.bottom - r.top, s = c.st.s;
    c.fill(r, rad, render::color(ui::blend(p.bg, p.accent, 22)));
    float bar = h * .13f, pad = w * .06f;
    c.fill(D2D1::RectF(r.left + w * .18f, r.top + pad * .6f, r.right - w * .18f, r.top + pad * .6f + bar), bar / 2 / s, render::color(p.bg));
    c.fill(D2D1::RectF(r.left + w * .24f, r.top + pad * .6f + bar * .34f, r.left + w * .34f, r.top + pad * .6f + bar * .66f), 1.f, render::color(p.accent));
    float top = r.top + pad * .6f + bar + pad * .7f, mid = r.left + w * .56f, gap = pad * .5f;
    auto pane = [&](float x0, float x1, bool front) {
        auto b = D2D1::RectF(x0, top, x1, r.bottom - pad);
        c.fill(b, 4.f, render::color(p.bg));
        if (front) c.stroke(b, 4.f, render::color(p.accent), 1.5f * s);
        c.fill(D2D1::RectF(b.left + 5 * s, b.top + 5 * s, b.left + (b.right - b.left) * .45f, b.top + 8 * s), 1.5f, render::color(front ? p.accent : p.muted));
        for (int i = 0; i < 2; ++i)
            c.fill(D2D1::RectF(b.left + 5 * s, b.top + (14 + i * 7) * s, b.right - (i ? 16 : 6) * s, b.top + (17 + i * 7) * s), 1.5f, render::color(p.fg, .28f));
    };
    pane(r.left + pad, mid - gap / 2, true);
    pane(mid + gap / 2, r.right - pad, false);
}
// Step 1: the Windows taskbar leaves at the bottom, the NotNow panel arrives at the top.
void heroChange(const ui::Canvas& c, const RECT& area, float t) {
    art::Scene sc{c, (float)area.left, (float)area.top, c.st.s};
    float w = (area.right - area.left) / c.st.s, h = (area.bottom - area.top) / c.st.s;
    sc.box(0, 0, w, h, 12, ui::blend(c.st.chrome, c.st.accent, 10));
    sc.outline(0, 0, w, h, 12, c.fg(ui::alpha::Border));
    float gone = span(t, .45f, .45f), come = span(t, .75f, .5f);
    float top = 38, tall = h - top - 14 - 20 * (1.f - gone); // the windows grow into the place the taskbar leaves
    sc.window(18, top, w * .5f - 24, tall, true, 5);
    sc.window(w * .5f + 6, top, w * .5f - 24, (tall - 6) / 2, false, 2);
    sc.window(w * .5f + 6, top + (tall - 6) / 2 + 6, w * .5f - 24, (tall - 6) / 2, false, 2);
    if (gone < .999f) { // the old taskbar: a full-width strip with a row of buttons
        float y = h - 20 + gone * 22;
        c.fill(sc.r(0, y, w, 20), 0, render::color(sc.tint(22), 1.f - gone));
        for (int i = 0; i < 7; ++i) sc.box(w / 2 - 56 + i * 16.f, y + 5, 10, 10, 3, sc.tint(46), 1.f - gone);
    }
    float y = 8 - (1.f - come) * 26;
    float pw = 300, px0 = (w - pw) / 2;
    c.fill(sc.r(px0, y, pw, 20), 10, render::color(c.st.bg, come));
    sc.outline(px0, y, pw, 20, 10, c.accent(.55f * come));
    sc.box(px0 + 10, y + 7, 26, 6, 3, c.st.accent, come);
    for (int i = 0; i < 4; ++i) sc.box(px0 + 52 + i * 14.f, y + 6, 8, 8, 2, sc.tint(i == 1 ? 60 : 34), come);
    sc.box(px0 + pw - 44, y + 7, 32, 6, 3, sc.tint(40), come);
}
// Step 3, left card: a second and a third window arrive and the others make room.
void heroTiles(const ui::Canvas& c, const RECT& area, float t, bool chosen) {
    art::Scene sc{c, (float)area.left, (float)area.top, c.st.s};
    float w = (area.right - area.left) / c.st.s, h = (area.bottom - area.top) / c.st.s, g = 6;
    float second = span(t, .5f, .32f), third = span(t, 1.25f, .32f);
    float aw = w - ((w - g) * .42f + g) * second; // the first window gives way to the second
    sc.window(0, 0, aw, h, chosen, 4);
    if (second > .01f) {
        float bx = aw + g, bw = w - bx, bh = h - (h - g) * .5f * third - g * third;
        c.rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), second, nullptr,
                                              D2D1_LAYER_OPTIONS_INITIALIZE_FOR_CLEARTYPE), nullptr);
        sc.window(bx, 0, bw, bh, false, 2);
        c.rt->PopLayer();
        if (third > .01f) {
            c.rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), third, nullptr,
                                                  D2D1_LAYER_OPTIONS_INITIALIZE_FOR_CLEARTYPE), nullptr);
            sc.window(bx, bh + g, bw, h - bh - g, false, 2);
            c.rt->PopLayer();
        }
    }
}
// Step 3, right card: windows as Windows leaves them, one over another.
void heroStack(const ui::Canvas& c, const RECT& area, bool chosen) {
    art::Scene sc{c, (float)area.left, (float)area.top, c.st.s};
    float w = (area.right - area.left) / c.st.s, h = (area.bottom - area.top) / c.st.s;
    sc.window(0, 10, w * .62f, h * .66f, false, 3);
    sc.window(w * .2f, 0, w * .62f, h * .7f, false, 3);
    c.fill(sc.r(w * .36f, h * .26f, w * .64f, h * .74f), 6, render::color(c.st.chrome));
    sc.window(w * .36f, h * .26f, w * .64f, h * .74f, chosen, 4);
}
// A tick that draws itself inside a filled circle (step 5 and the "it worked" mark of step 4).
void tick(const ui::Canvas& c, float cx, float cy, float radius, float amount) {
    if (amount <= 0.f) return;
    float r = radius * (.6f + .4f * amount);
    c.fill(D2D1::RectF(cx - r, cy - r, cx + r, cy + r), r / c.st.s, c.accent(amount));
    auto a = D2D1::Point2F(cx - radius * .42f, cy + radius * .02f), b = D2D1::Point2F(cx - radius * .1f, cy + radius * .34f),
         d = D2D1::Point2F(cx + radius * .44f, cy - radius * .3f);
    float first = std::clamp(amount / .45f, 0.f, 1.f), second = std::clamp((amount - .45f) / .55f, 0.f, 1.f);
    float width = std::max(2.f, radius * .16f);
    c.line(a, D2D1::Point2F(a.x + (b.x - a.x) * first, a.y + (b.y - a.y) * first), c.onAccent(), width);
    if (second > 0.f) c.line(b, D2D1::Point2F(b.x + (d.x - b.x) * second, b.y + (d.y - b.y) * second), c.onAccent(), width);
}

// ---- elements -------------------------------------------------------------------------------------------------------
// A choice: a card with a ring in the accent colour when it is the chosen one.
D2D1_RECT_F choice(const ui::Canvas& c, const Element& e, bool chosen) {
    auto s = stateOf(e.id);
    auto full = render::rect(e.box);
    auto b = ui::pressedBox(full, s.press(), c.st.s);
    c.fill(b, ui::radius::Card, render::color(ui::blend(c.st.bg, c.st.fg, (int)(3 + 5 * s.hot))));
    c.stroke(b, ui::radius::Card, chosen ? c.accent() : c.fg(ui::alpha::Border + .12f * s.hot), (chosen ? 2.f : 1.f) * c.st.s);
    ui::pressShade(c, b, ui::radius::Card, s.press());
    if (s.focus) ui::focusRing(c, b, ui::radius::Card);
    return b;
}
void radio(const ui::Canvas& c, float cx, float cy, bool on) {
    float r = 9 * c.st.s;
    c.stroke(D2D1::RectF(cx - r, cy - r, cx + r, cy + r), 9, on ? c.accent() : c.fg(ui::alpha::CheckBorder), 1.5f * c.st.s);
    if (on) c.fill(D2D1::RectF(cx - r * .5f, cy - r * .5f, cx + r * .5f, cy + r * .5f), 4.5f, c.accent());
}
void title(const ui::Canvas& c, const std::wstring& head, const std::wstring& sub) {
    c.text(head, box(Side, 50, Width - 2 * Side, 36), ui::font::Display, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg());
    look::wrap(c, sub, box(Side, 90, Width - 2 * Side, 44), ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
}

// ---- the five steps -------------------------------------------------------------------------------------------------
void drawStep(const ui::Canvas& c, int n, float t) {
    float inner = Width - 2 * Side;
    auto card = [&](int i) { return element(Card + i); };
    if (n == 0) {
        title(c, pick(L"NotNow replaced the taskbar", L"NotNow заменил панель задач"),
              pick(L"Windows itself is untouched. Three things work differently now:", L"Сам Windows остался прежним. По-другому теперь работают три вещи:"));
        heroChange(c, box(Side, 136, inner, 150), t);
        struct Row {
            const wchar_t *glyph, *en, *ru;
        } rows[] = {{L"", L"The Windows taskbar is hidden; the NotNow panel replaces it", L"Панель задач Windows спрятана, вместо неё панель NotNow"},
                    {L"", L"The Win key opens the search for programs and files", L"Клавиша Win открывает поиск программ и файлов"},
                    {L"", L"Windows take their places side by side by themselves", L"Окна сами встают рядом и не перекрывают друг друга"}};
        for (int i = 0; i < 3; ++i) {
            float y = 300 + i * 32.f, in = span(t, .15f + i * .08f, .3f);
            auto tile = box(Side, y + 2, 26, 26);
            c.fill(render::rect(tile), 7, c.accent(.16f * in));
            glyph(c, rows[i].glyph, tile, 14, c.accent(in));
            c.text(pick(rows[i].en, rows[i].ru), box(Side + 38, y, inner - 38, 30), ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(in));
        }
        auto safe = render::rect(box(Side, 408, inner, 84));
        c.fill(safe, ui::radius::Card, render::color(c.st.warning, .10f));
        c.stroke(safe, ui::radius::Card, render::color(c.st.warning, .45f));
        c.text(pick(L"Take everything back", L"Вернуть всё как было"), box(Side + 18, 418, 300, 26), ui::font::Title, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg());
        c.text(pick(L"at any moment, or right-click the panel and choose ", L"в любой момент, или правой кнопкой по панели и ") + L"«" + tr::get(tr::MenuQuit) + L"»",
               box(Side + 18, 452, inner - 36, 28), ui::font::Paragraph, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
        look::drawKeys(c, box(Side + 18, 414, inner - 36, 34), keyOf(L"emergency", L"Ctrl+Alt+Shift+Escape"));
    }
    if (n == 1) {
        title(c, pick(L"Choose a look", L"Выберите вид"),
              pick(L"The panel behind this window changes at once. You can pick another one at any time.", L"Панель позади этого окна меняется сразу. Сменить вид можно в любой момент."));
        for (int i = 0; i < 4; ++i) {
            auto e = card(i);
            if (!e) continue;
            auto b = choice(c, *e, theme == i);
            float pad = 8 * c.st.s;
            miniDesktop(c, D2D1::RectF(b.left + pad, b.top + pad, b.right - pad, b.bottom - 44 * c.st.s), paletteOf(i), 8);
            RECT name{(LONG)b.left, (LONG)(b.bottom - 42 * c.st.s), (LONG)b.right, (LONG)(b.bottom - 4 * c.st.s)};
            c.text(themeName(i), name, ui::font::Text, theme == i ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL, theme == i ? c.accent() : c.fg(),
                   DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        if (packs > 0)
            c.text(tr::format(pick(L"More themes (%s) are in Settings, Appearance.", L"Другие темы (%s): Настройки, Внешний вид.").c_str(), std::to_wstring(packs)), box(Side, 404, inner, 26),
                   ui::font::Paragraph, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::Hint));
    }
    if (n == 2) {
        title(c, pick(L"How should windows be arranged?", L"Как расставлять окна?"),
              pick(L"NotNow can put every new window next to the others, so nothing is hidden behind anything.", L"NotNow может сам ставить каждое новое окно рядом с остальными, чтобы ничего не пряталось."));
        const wchar_t* names[2][2] = {{L"Automatically", L"Автоматически"}, {L"As in Windows", L"Как в Windows"}};
        const wchar_t* notes[2][2] = {{L"Windows share the screen. Recommended", L"Окна делят экран сами. Рекомендуем"}, {L"I move and resize windows myself", L"Двигаю и растягиваю окна сам"}};
        for (int i = 0; i < 2; ++i) {
            auto e = card(i);
            if (!e) continue;
            bool chosen = tilingOn == (i == 0);
            auto b = choice(c, *e, chosen);
            float pad = 16 * c.st.s;
            RECT art{(LONG)(b.left + pad), (LONG)(b.top + pad), (LONG)(b.right - pad), (LONG)(b.bottom - 76 * c.st.s)};
            if (i == 0) heroTiles(c, art, std::min(t, cardAge), chosen);
            else heroStack(c, art, chosen);
            RECT name{(LONG)(b.left + pad), (LONG)(b.bottom - 66 * c.st.s), (LONG)(b.right - pad), (LONG)(b.bottom - 40 * c.st.s)};
            RECT note{name.left, name.bottom, name.right, (LONG)(b.bottom - 14 * c.st.s)};
            c.text(tr::pick(names[i][0], names[i][1]), name, ui::font::Title, DWRITE_FONT_WEIGHT_SEMI_BOLD, chosen ? c.accent() : c.fg());
            c.text(tr::pick(notes[i][0], notes[i][1]), note, ui::font::Paragraph, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
        }
        auto keys = keyOf(L"tile", L"Mod+T");
        int w = look::keysWidth(c.write, c.st, keys);
        auto line = box(Side, 420, inner, 34);
        c.text(pick(L"Switch it later with", L"Переключить потом:"), line, ui::font::Paragraph, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::Hint));
        int text = (int)ui::measure(c.write, pick(L"Switch it later with", L"Переключить потом:"), c.st.face, ui::font::Paragraph * c.st.s);
        look::drawKeys(c, RECT{line.left + text + P(10), line.top, line.left + text + P(10) + w, line.bottom}, keys);
    }
    if (n == 3) {
        title(c, pick(L"The main key", L"Главная клавиша"),
              pick(L"Every NotNow shortcut starts with it.", L"С неё начинаются все сочетания NotNow."));
        const wchar_t* names[2] = {L"Win", L"Win + Ctrl + Alt"};
        const wchar_t* notes[2][2] = {{L"Recommended. Short shortcuts: Win + Space opens the search, not the layout switch.", L"Рекомендуем. Короткие сочетания: Win + Пробел открывает поиск, а не смену раскладки."},
                                      {L"Nothing is taken from Windows; the shortcuts are longer.", L"У Windows ничего не забираем; сочетания длиннее."}};
        for (int i = 0; i < 2; ++i) {
            auto e = card(i);
            if (!e) continue;
            bool chosen = winKey == (i == 0);
            auto b = choice(c, *e, chosen);
            radio(c, b.left + 28 * c.st.s, (b.top + b.bottom) / 2, chosen);
            RECT name{(LONG)(b.left + 54 * c.st.s), (LONG)(b.top + 12 * c.st.s), (LONG)(b.right - 16 * c.st.s), (LONG)(b.top + 38 * c.st.s)};
            RECT note{name.left, name.bottom, name.right, (LONG)(b.bottom - 10 * c.st.s)};
            c.text(names[i], name, ui::font::Title, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg());
            c.text(tr::pick(notes[i][0], notes[i][1]), note, ui::font::Paragraph, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
        }
        auto tryBox = render::rect(box(Side, 336, inner, 132));
        c.fill(tryBox, ui::radius::Card, render::color(ui::blend(c.st.chrome, c.st.accent, (int)(6 + 8 * triedAmount))));
        c.stroke(tryBox, ui::radius::Card, tried ? c.accent(.7f) : c.fg(ui::alpha::Border));
        c.text(tried ? pick(L"It worked. Esc closes the search.", L"Получилось. Esc закрывает поиск.") : pick(L"Try it now: press", L"Попробуйте прямо сейчас: нажмите"),
               box(Side, 348, inner, 28), ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(tried ? 1.f : ui::alpha::TextDim), DWRITE_TEXT_ALIGNMENT_CENTER);
        look::drawKeys(c, box(Side, 384, inner, 44), keyOf(L"launcher", L"Mod+Space"), false);
        if (triedAmount > 0.f) tick(c, (float)P(Width - Side - 44), (float)P(402), 15 * c.st.s, triedAmount);
        else c.text(pick(L"This step can be skipped.", L"Этот шаг можно пропустить."), box(Side, 432, inner, 26), ui::font::Small, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f),
                    DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    if (n == 4) {
        title(c, pick(L"All set", L"Всё готово"), pick(L"Three things to start with:", L"Три вещи, с которых стоит начать:"));
        tick(c, (float)P(Width - Side - 22), (float)P(68), 18 * c.st.s, span(t, .1f, .45f));
        int spaces = std::clamp((int)GetPrivateProfileIntW(L"windows", L"workspaces", 5, config.c_str()), 1, 9);
        auto space = keyOf(L"workspace2", L"Mod+2");
        if (!space.empty() && space.back() == L'2') space = space.substr(0, space.size() - 1) + (spaces > 1 ? L"1…" + std::to_wstring(spaces) : L"1");
        struct Row {
            std::wstring keys;
            const wchar_t *en, *ru;
        } rows[] = {{keyOf(L"launcher", L"Mod+Space"), L"find and start anything", L"найти и запустить что угодно"},
                    {space, L"go to another desktop", L"перейти на другой рабочий стол"},
                    {keyOf(L"overview", L"Mod+Tab"), L"see every window at once", L"увидеть все окна сразу"}};
        for (int i = 0; i < 3; ++i) {
            float y = 150 + i * 52.f, in = span(t, .1f + i * .09f, .32f);
            auto row = render::rect(box(Side, y, inner, 44));
            c.fill(row, ui::radius::Row, render::color(ui::blend(c.st.bg, c.st.fg, 3), in));
            ui::FadeLayers layer(c.rt);
            if (in < .999f) layer.row(in, 0, 0);
            look::drawKeys(c, box(Side + 14, y, 172, 44), rows[i].keys);
            c.text(pick(rows[i].en, rows[i].ru), box(Side + 206, y, inner - 218, 44), ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg());
            layer.end();
        }
        if (auto e = element(Autostart)) {
            auto s = stateOf(e->id);
            auto b = render::rect(e->box);
            c.fill(b, ui::radius::Row, c.fg(ui::alpha::Hover * s.hot));
            if (s.focus) ui::focusRing(c, b, ui::radius::Row);
            float cy = (b.top + b.bottom) / 2, k = 10 * c.st.s, x = b.left + 12 * c.st.s;
            auto mark = D2D1::RectF(x, cy - k, x + 2 * k, cy + k);
            c.fill(mark, ui::radius::Check, autostartOn ? c.accent() : render::color(c.st.field));
            if (!autostartOn) c.stroke(mark, ui::radius::Check, c.fg(ui::alpha::CheckBorder));
            else {
                c.line(D2D1::Point2F(x + k * .5f, cy), D2D1::Point2F(x + k * .88f, cy + k * .38f), c.onAccent(), 2 * c.st.s);
                c.line(D2D1::Point2F(x + k * .88f, cy + k * .38f), D2D1::Point2F(x + k * 1.55f, cy - k * .36f), c.onAccent(), 2 * c.st.s);
            }
            c.text(pick(L"Start NotNow together with Windows", L"Запускать NotNow вместе с Windows"),
                   RECT{(LONG)(x + 2 * k + 12 * c.st.s), e->box.top, e->box.right, e->box.bottom}, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg());
        }
        if (auto e = element(Guide)) {
            auto s = stateOf(e->id);
            auto b = render::rect(e->box);
            c.fill(b, ui::radius::Button, c.fg(ui::alpha::Hover * s.hot));
            if (s.focus) ui::focusRing(c, b, ui::radius::Button);
            c.text(pick(L"Open the guide to everything  ›", L"Открыть справочник по всему  ›"), RECT{e->box.left + P(12), e->box.top, e->box.right, e->box.bottom}, ui::font::Text,
                   DWRITE_FONT_WEIGHT_NORMAL, c.accent());
        }
        c.text(pick(L"Settings and this guide: right-click the panel.", L"Настройки и справочник: правой кнопкой по панели."), box(Side, 424, inner, 26), ui::font::Small,
               DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f));
    }
}
void paint(ID2D1RenderTarget* rt) {
    ui::Canvas c{rt, device.write, style};
    rt->Clear(render::color(style.chrome));
    // progress: five dots, the current one a short bar in the accent colour
    float x = (float)P(Side), y = (float)P(26), dot = 8 * style.s, gapX = 8 * style.s;
    for (int i = 0; i < Steps; ++i) {
        float w = i == step ? dot * 3 : dot;
        c.fill(D2D1::RectF(x, y, x + w, y + dot), 4, i == step ? c.accent() : i < step ? c.accent(.45f) : c.fg(.18f));
        x += w + gapX;
    }
    c.text(std::to_wstring(step + 1) + L" / " + std::to_wstring(Steps), box(Width - Side - 80, 16, 80, 28), ui::font::Small, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f),
           DWRITE_TEXT_ALIGNMENT_TRAILING);
    float slide = 14 * style.s;
    bool moving = !still() && leaving >= 0 && change < ui::time::Close + ui::time::Open;
    if (moving && change < ui::time::Close) { // the old step leaves
        float out = ui::ease(change / ui::time::Close);
        ui::FadeLayers layer(rt);
        layer.row(1.f - out, -direction * out * slide, 0);
        drawStep(c, leaving, 99.f);
        layer.end();
    } else {
        float in = moving ? ui::ease((change - ui::time::Close) / ui::time::Open) : 1.f;
        ui::FadeLayers layer(rt);
        if (in < .999f) layer.row(in, direction * (1.f - in) * slide, 0);
        drawStep(c, step, age);
        layer.end();
    }
    // the footer stays in place while the steps change
    ui::divider(c, 0, (float)P(Width), (float)P(Height - 72));
    if (auto e = element(Close)) {
        auto s = stateOf(e->id);
        auto b = render::rect(e->box);
        c.fill(b, ui::radius::Button, c.fg(ui::alpha::Hover * s.hot));
        if (s.focus) ui::focusRing(c, b, ui::radius::Button);
        c.text(step == Steps - 1 ? pick(L"Close", L"Закрыть") : pick(L"Skip", L"Пропустить"), RECT{e->box.left + P(12), e->box.top, e->box.right, e->box.bottom}, ui::font::Text,
               DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
    }
    if (auto e = element(Back)) {
        ui::button(c, render::rect(e->box), pick(L"Back", L"Назад"), ui::Kind::Normal, stateOf(e->id));
        if (stateOf(e->id).focus) ui::focusRing(c, render::rect(e->box), ui::radius::Button);
    }
    if (auto e = element(Next)) {
        ui::button(c, render::rect(e->box), step == Steps - 1 ? pick(L"Done", L"Готово") : pick(L"Next", L"Далее"), ui::Kind::Primary, stateOf(e->id));
        if (stateOf(e->id).focus) ui::focusRing(c, render::rect(e->box), ui::radius::Button);
    }
}

// ---- actions --------------------------------------------------------------------------------------------------------
void publishStep() { SetPropW(wnd, L"NotNow.Onboarding.Wizard", (HANDLE)(UINT_PTR)(step + 1)); }
void go(int next) {
    next = std::clamp(next, 0, Steps - 1);
    if (next == step) return;
    direction = next > step ? 1 : -1;
    leaving = step;
    step = next;
    if (step == Steps - 1) autostartShown = true;
    change = 0.f;
    age = 0.f;
    cardAge = 9.f;
    hot = 0;
    focus = Next;
    layout();
    publishStep();
    InvalidateRect(wnd, nullptr, FALSE);
    wakeUp();
}
void applyTheme(int index) {
    if (index == 0) {
        const wchar_t* keys[] = {L"background", L"foreground", L"accent", L"muted"};
        const wchar_t* values[] = {L"181B24", L"C6D0F5", L"8CAAEE", L"8B91AD"};
        writeConfigValue(config.c_str(), L"appearance", L"palette", L"aether");
        for (int i = 0; i < 4; ++i) writeConfigValue(config.c_str(), L"appearance", keys[i], values[i]);
        writeConfigValue(config.c_str(), L"appearance", L"glass", L"0");
    } else {
        const wchar_t* names[] = {L"", L"light", L"material", L"clarity"};
        writeConfigValue(config.c_str(), L"appearance", L"palette", names[index]);
        if (index == 3) writeConfigValue(config.c_str(), L"appearance", L"glass", L"1"); // Liquid is glass: its blur is on
    }
    theme = index;
    notifyCore();
    style.init(config.c_str(), GetDpiForWindow(wnd));
    chrome();
}
void activateItem(int id) {
    if (id == Close) {
        result = Result::Closed;
        DestroyWindow(wnd);
    } else if (id == Next) {
        if (step == Steps - 1) {
            finished = true;
            result = Result::Closed;
            DestroyWindow(wnd);
        } else
            go(step + 1);
    } else if (id == Back)
        go(step - 1);
    else if (id == Guide) {
        result = Result::OpenGuide;
        DestroyWindow(wnd);
    } else if (id == Autostart && step == 4) {
        autostartOn = !autostartOn;
        if (storepkg::packaged()) writeConfigValue(config.c_str(), L"general", L"autostart", autostartOn ? L"1" : L"0"); // applied to the StartupTask when the wizard closes
        else if (configGiven) writeConfigValue(config.c_str(), L"general", L"autostart", autostartOn ? L"1" : L"0"); // a test or portable configuration: the Run key of the user is not ours to change
        else if (!autostart::apply(autostartOn, autostart::command(root + L"\\NotNow.exe", true, L""))) autostartOn = !autostartOn;
    } else if (id >= Card && id < Card + 4) {
        int n = id - Card;
        if (step == 1 && n < 4 && theme != n) applyTheme(n);
        if (step == 2 && n < 2) {
            tilingOn = n == 0;
            cardAge = n == 0 ? 0.f : 9.f; // the picture plays again for the choice just made
            writeConfigValue(config.c_str(), L"windows", L"tiling", tilingOn ? L"1" : L"0");
            writeConfigValue(config.c_str(), L"windows", L"disableSnap", tilingOn ? L"1" : L"0"); // "As in Windows" leaves Windows' Snap and Win+Tab alone (R24)
            notifyCore();
        }
        if (step == 3 && n < 2) {
            winKey = n == 0;
            writeConfigValue(config.c_str(), L"keys", L"modifier", winKey ? L"win" : L"winctrlalt");
            notifyCore();
        }
    }
    if (wnd) {
        InvalidateRect(wnd, nullptr, FALSE);
        wakeUp();
    }
}
void moveFocus(int delta) {
    if (elements.empty()) return;
    std::vector<int> order; // cards and controls first, then Next, Back, Skip
    for (auto& e : elements)
        if (e.id >= Card || e.id == Autostart || e.id == Guide) order.push_back(e.id);
    for (int id : {Next, Back, Close})
        if (element(id)) order.push_back(id);
    auto at = std::find(order.begin(), order.end(), focus);
    int index = at == order.end() ? (delta > 0 ? -1 : 0) : (int)(at - order.begin());
    focus = order[((index + delta) % (int)order.size() + (int)order.size()) % (int)order.size()];
    focusShown = true;
    InvalidateRect(wnd, nullptr, FALSE);
}
bool key(WPARAM code) {
    bool shift = GetKeyState(VK_SHIFT) < 0;
    if (code == VK_ESCAPE) activateItem(Close);
    else if (code == VK_RETURN) activateItem(focusShown && focus && focus != Close ? focus : Next);
    else if (code == VK_SPACE) activateItem(focusShown && focus ? focus : Next);
    else if (code == VK_TAB) moveFocus(shift ? -1 : 1);
    else if (code == VK_RIGHT || code == VK_DOWN || code == VK_LEFT || code == VK_UP) {
        bool forward = code == VK_RIGHT || code == VK_DOWN;
        if (focusShown && focus >= Card && element(focus + (forward ? 1 : -1))) { // inside a group of choices the arrows choose
            focus += forward ? 1 : -1;
            activateItem(focus);
        } else
            moveFocus(forward ? 1 : -1);
    } else
        return false;
    return true;
}
void frame() {
    double now = vsync::nowMs();
    float dt = (float)std::clamp((now - (last ? last : now)) / 1000.0, 0.0, .05);
    last = now;
    bool moving = false;
    if (leaving >= 0) {
        change += dt;
        if (change >= ui::time::Close + ui::time::Open || still()) leaving = -1;
        else moving = true;
    }
    if (leaving < 0 || change >= ui::time::Close) {
        age += dt;
        cardAge += dt;
    }
    if (age < 2.2f || cardAge < 2.2f) moving = true; // the pictures of a step play for about two seconds
    for (auto& e : elements) moving |= ui::approach(hover[e.id], hot == e.id ? 1.f : 0.f, dt, ui::time::Hover);
    moving |= press.step(dt, still());
    moving |= ui::approach(triedAmount, tried ? 1.f : 0.f, dt, ui::time::Slow * 1.5f);
    InvalidateRect(wnd, nullptr, FALSE);
    if (!moving) {
        pump.enable(false);
        last = 0;
    }
}
LRESULT CALLBACK procedure(HWND w, UINT m, WPARAM a, LPARAM b) {
    switch (m) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            if (auto rt = target.begin(device, w)) {
                paint(rt);
                target.end();
            }
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case FrameMessage:
            pump.ack();
            frame();
            return 0;
        case StepMessage: go((int)a); return 0;
        case WM_COMMAND:
            if (HIWORD(a) == BN_CLICKED) activateItem(LOWORD(a));
            return 0;
        case WM_TIMER:
            if (a == 1) {
                if (parent && WaitForSingleObject(parent, 0) == WAIT_OBJECT_0) DestroyWindow(w); // the guide never outlives the core that opened it
                else if (step == 3 && !tried) { // "try it": the launcher came up
                    auto launcher = FindWindowW(L"NotNow.Launcher", nullptr);
                    if (launcher && IsWindowVisible(launcher)) {
                        tried = true;
                        wakeUp();
                    }
                }
            }
            return 0;
        case WM_MOUSEMOVE: {
            POINT at{(short)LOWORD(b), (short)HIWORD(b)};
            int now = hit(at);
            if (now != hot) {
                hot = now;
                if (step == 2 && hot == Card && cardAge > 2.2f) cardAge = 0.f; // pointing at the card plays its picture again
                wakeUp();
            }
            SetCursor(LoadCursorW(nullptr, hot ? IDC_HAND : IDC_ARROW));
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            hot = 0;
            press.up();
            wakeUp();
            return 0;
        case WM_LBUTTONDOWN: {
            POINT at{(short)LOWORD(b), (short)HIWORD(b)};
            focusShown = false;
            if (int id = hit(at)) {
                press.down(id);
                SetCapture(w);
                wakeUp();
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            POINT at{(short)LOWORD(b), (short)HIWORD(b)};
            int held = press.held ? press.key : 0;
            press.up();
            if (GetCapture() == w) ReleaseCapture();
            wakeUp();
            if (held && hit(at) == held) { // the action runs on release over the same element (press rule)
                focus = held;
                activateItem(held);
            }
            return 0;
        }
        case WM_CAPTURECHANGED:
            press.up();
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(b) == HTCLIENT) return TRUE;
            break;
        case WM_DPICHANGED: {
            initStyle(HIWORD(a), MonitorFromRect((RECT*)b, MONITOR_DEFAULTTONEAREST), (DWORD)GetWindowLongPtrW(w, GWL_STYLE));
            auto r = (RECT*)b;
            RECT bounds{0, 0, P(Width), P(Height)};
            AdjustWindowRectExForDpi(&bounds, (DWORD)GetWindowLongPtrW(w, GWL_STYLE), FALSE, (DWORD)GetWindowLongPtrW(w, GWL_EXSTYLE), HIWORD(a));
            SetWindowPos(w, nullptr, r->left, r->top, bounds.right - bounds.left, bounds.bottom - bounds.top, SWP_NOZORDER | SWP_NOACTIVATE);
            layout();
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        }
        case WM_SETTINGCHANGE:
        case WM_THEMECHANGED:
            style.init(config.c_str(), GetDpiForWindow(w));
            style.s *= fit;
            chrome();
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        case WM_DESTROY:
            // A Store copy: the box the user was shown (ticked by default) becomes the StartupTask state now, however the wizard closes.
            if (storepkg::packaged() && finished && autostartShown && autostartOn != autostart::enabled()) autostart::apply(autostartOn, L"");
            pump.stop();
            KillTimer(w, 1);
            wnd = nullptr;
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
// Shows the wizard and returns when it is closed. The window class is the guide's own (one helper window per desktop, the
// tiler leaves it alone, the core finds it by that name); it is unregistered again so the guide can register its own.
Result run(HINSTANCE instance, bool explicitConfig) {
    configGiven = explicitConfig;
    result = Result::Closed;
    finished = false;
    step = 0, leaving = -1, change = 1.f, age = 0.f, focus = Next, focusShown = false, tried = false, triedAmount = 0.f;
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = procedure;
    wc.lpszClassName = onboarding::WindowClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));
    if (!RegisterClassW(&wc)) return Result::OpenGuide; // cannot show the wizard: the guide itself is the fallback
    DWORD look = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    wnd = CreateWindowExW(WS_EX_APPWINDOW, onboarding::WindowClass, pick(L"NotNow Shell · getting started", L"NotNow Shell · первые шаги").c_str(), look, CW_USEDEFAULT,
                          CW_USEDEFAULT, 780, 620, nullptr, nullptr, instance, nullptr);
    if (!wnd) {
        UnregisterClassW(onboarding::WindowClass, instance);
        return Result::OpenGuide;
    }
    auto monitorNow = workMonitor();
    initStyle(GetDpiForWindow(wnd), monitorNow, look);
    target.software = true;
    device.factories();
    findIcons();
    chrome();
    readChoices();
    layout();
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(monitorNow, &monitor);
    workarea::trimPanels(monitor);
    RECT bounds{0, 0, P(Width), P(Height)};
    AdjustWindowRectExForDpi(&bounds, look, FALSE, WS_EX_APPWINDOW, GetDpiForWindow(wnd));
    int width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
    SetWindowPos(wnd, nullptr, monitor.rcWork.left + (monitor.rcWork.right - monitor.rcWork.left - width) / 2,
                 monitor.rcWork.top + std::max(0L, (monitor.rcWork.bottom - monitor.rcWork.top - height) / 2), width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    publishStep();
    SetTimer(wnd, 1, 250, nullptr);
    BOOL cloak = TRUE;
    DwmSetWindowAttribute(wnd, 13, &cloak, sizeof(cloak)); // shown cloaked, painted, then revealed: no blank first frame
    ShowWindow(wnd, SW_SHOWNORMAL);
    UpdateWindow(wnd);
    cloak = FALSE;
    DwmSetWindowAttribute(wnd, 13, &cloak, sizeof(cloak));
    SetForegroundWindow(wnd);
    SetPropW(wnd, L"NotNow.Onboarding.Ready", (HANDLE)1);
    wakeUp();
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.hwnd == wnd && key(msg.wParam)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    render::release(target.target);
    UnregisterClassW(onboarding::WindowClass, instance);
    return result;
}
} // namespace wizard
