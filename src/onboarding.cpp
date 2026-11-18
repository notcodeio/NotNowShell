// The guide: a list of pages on the left, the chosen page on the right (what it is, the keys, a picture, and the settings of
// that feature, which change right here). Nothing is rehearsed on a teaching desktop; settings go through the same model
// and the same INI write as the settings window.
#include "workarea.hpp"
#include "onboarding_art.hpp"
#include "onboarding_state.hpp"
#include "onboarding_media.hpp"
#include "autostart.hpp"
#include "paths.hpp"
#include "ui_menu.hpp"
#include "vsync.hpp"
#include "theme_pack.hpp"
#include <commctrl.h>
#include <uxtheme.h>
#include <map>

namespace {
using namespace onboarding;
enum Id { FooterNext = 11, FooterClose = 12, AllSettings = 13, PageSettings = 15, NavBase = 100, Search = 200, SettingBase = 300 };
constexpr int MaxSettings = 8;
constexpr UINT FrameMessage = WM_APP + 60, CaptureMessage = WM_APP + 92, SettingMessage = WM_APP + 94;
constexpr const wchar_t *NavClass = L"NotNow.Onboarding.Nav", *BodyClass = L"NotNow.Onboarding.Body";

HWND window = nullptr, navView = nullptr, bodyView = nullptr, searchBox = nullptr;
std::map<int, HWND> buttons;
std::map<int, render::HwndTarget> buttonTargets;
std::wstring config, root, captureDirectory, query;
BOOL shell = FALSE;
HANDLE parent = nullptr;
Progress progress;
std::vector<Release> releases;
int latestNews = 0;
ui::Style style;
render::Device device;
render::HwndTarget mainTarget, navTarget, bodyTarget;
HFONT controlFont = nullptr;
HBRUSH controlBrush = nullptr;
vsync::Pump frames;
double lastFrame = 0;
float pageAge = 99.f; // seconds since the welcome page was shown: its parts arrive one after another (Reveal in flow)
bool recordReveal = false;
std::vector<std::pair<int, RECT>> revealRects;
ID2D1Bitmap* revealBitmap = nullptr;
constexpr float RevealSpan = 1.0f;
float revealStep = .055f, revealEnd = RevealSpan; // seconds between pieces, and when the last one is in
float fade = 1.f; // page change 0..1: the old page (a picture) leaves, the new one comes in (reduced motion: at once)
ID2D1Bitmap* oldPage = nullptr; // the page that is leaving, drawn once into a bitmap when the change starts
int slideDir = 1;               // +1 forward (the new page comes from the right), -1 back
bool buttonsHeld = false;       // the setting controls wait until the old page is gone
float navAmount[64] = {}, tileAmount[64] = {}; // the chosen page in the list, the hover of the welcome tiles: animated 0..1
motion::Press tilePress;
int tileDown = -1;               // the tile the mouse button went down on
float bodyGoal = 0, navGoal = 0; // where the wheel scrolled to; bodyScroll / navScroll glide towards it
int page = WelcomePage, navScroll = 0, bodyScroll = 0, navContent = 0, bodyContent = 0, saves = 0;
std::vector<std::pair<RECT, int>> tiles; // the section tiles of the welcome page in content coordinates, and the page each opens
int tileHot = -1;                       // the tile under the mouse (a page number), -1 for none
bool saveFailed = false, iconsKnown = false;
std::wstring iconFace = L"Segoe Fluent Icons";
unsigned visited = 0;
std::vector<const preferences::Field*> fields; // the settings of the open page, in row order
std::vector<std::wstring> values;
std::vector<RECT> controlRects; // content coordinates of the controls, from the last layout
RECT openRect{};                // the "Open the settings" button of the page (content coordinates), when the page has one
bool openShown = false;
struct NavEntry {
    int page; // -1: a group heading
    std::wstring text;
    int y, h;
};
std::vector<NavEntry> nav;

int px(float value) { return (int)lroundf(value * style.s); }
std::wstring pick(const wchar_t* en, const wchar_t* ru) { return tr::pick(en, ru); }
RECT shifted(RECT r, int dy) {
    OffsetRect(&r, 0, dy);
    return r;
}
int navWidth() { return px(264); } // as the settings window
int footerHeight() { return px(60); }
bool isSetting(int id) { return id >= SettingBase && id < SettingBase + MaxSettings; }
bool unreadNews() { return progress.news < latestNews; }
const Action* pageAction(); // what the open page can switch on (defined with the footer)

constexpr float SlideDip = 14.f;
float incoming() { return ui::ease(std::clamp((fade - .25f) / .75f, 0.f, 1.f)); }
float outgoingLeft() { return 1.f - ui::ease(std::clamp(fade / .45f, 0.f, 1.f)); }
void releaseOld() { render::release(oldPage); }
void wake() { // the frame pump runs while anything moves
    if (!frames.running()) frames.start(window, FrameMessage, 0);
    frames.enable(true);
}
void requestClose() { PostMessageW(window, WM_CLOSE, 0, 0); }
void applyChrome() { // title bar in the page colours (dark mode, caption/text/border colours: Windows 11)
    BOOL dark = !skin::isLight(style.bg);
    COLORREF caption = style.chrome, ink = style.fg, border = style.chrome;
    DwmSetWindowAttribute(window, 20, &dark, sizeof(dark));
    DwmSetWindowAttribute(window, 35, &caption, sizeof(caption));
    DwmSetWindowAttribute(window, 36, &ink, sizeof(ink));
    DwmSetWindowAttribute(window, 34, &border, sizeof(border));
}
void findIcons() {
    iconsKnown = false;
    IDWriteFontCollection* fonts = nullptr;
    if (!device.factories() || FAILED(device.write->GetSystemFontCollection(&fonts, FALSE)) || !fonts) return;
    UINT32 index = 0;
    BOOL found = FALSE;
    for (const wchar_t* face : {L"Segoe Fluent Icons", L"Segoe MDL2 Assets"}) {
        found = FALSE;
        if (SUCCEEDED(fonts->FindFamilyName(face, &index, &found)) && found) {
            iconFace = face;
            iconsKnown = true;
            break;
        }
    }
    render::release(fonts);
}
void glyph(const ui::Canvas& c, const std::wstring& code, const RECT& box, float size, D2D1_COLOR_F ink) {
    if (iconsKnown) render::text(c.rt, c.write, code, box, iconFace.c_str(), size * c.st.s, DWRITE_FONT_WEIGHT_NORMAL, ink, DWRITE_TEXT_ALIGNMENT_CENTER);
}
std::vector<std::wstring> fontFamilies() {
    static std::vector<std::wstring> names;
    if (!names.empty()) return names;
    if (!device.factories() || !device.write) return names;
    IDWriteFontCollection* fonts = nullptr;
    if (SUCCEEDED(device.write->GetSystemFontCollection(&fonts, FALSE)) && fonts) {
        for (UINT32 index = 0; index < fonts->GetFontFamilyCount(); ++index) {
            IDWriteFontFamily* family = nullptr;
            if (FAILED(fonts->GetFontFamily(index, &family)) || !family) continue;
            IDWriteFont* first = nullptr;
            bool symbol = false;
            if (SUCCEEDED(family->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, &first)) && first) {
                symbol = first->IsSymbolFont() != FALSE;
                render::release(first);
            }
            IDWriteLocalizedStrings* localized = nullptr;
            if (!symbol && SUCCEEDED(family->GetFamilyNames(&localized)) && localized) {
                UINT32 at = 0;
                BOOL has = FALSE;
                if (FAILED(localized->FindLocaleName(L"en-us", &at, &has)) || !has) at = 0;
                UINT32 length = 0;
                if (SUCCEEDED(localized->GetStringLength(at, &length)) && length) {
                    std::wstring name(length + 1, L'\0');
                    if (SUCCEEDED(localized->GetString(at, name.data(), length + 1))) {
                        name.resize(length);
                        names.push_back(name);
                    }
                }
                render::release(localized);
            }
            render::release(family);
        }
        render::release(fonts);
    }
    std::sort(names.begin(), names.end(), [](const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
    names.erase(std::unique(names.begin(), names.end()), names.end());
    return names;
}
std::vector<themepack::Pack> availableThemePacks() {
    std::vector<std::pair<std::filesystem::path, bool>> roots;
    roots.push_back({root + L"\\themes", false});
    roots.push_back({root + L"\\config\\themes", false});
    roots.push_back({root + L"\\..\\config\\themes", false});
    auto userThemes = std::filesystem::path(config).parent_path() / L"themes";
    roots.push_back({userThemes, true});
    return themepack::scan(roots);
}
std::wstring activeThemeName() {
    auto packs = availableThemePacks();
    for (const auto& pack : packs) {
        if (!pack.problem.empty() || pack.changes.empty()) continue;
        bool all = true;
        for (const auto& c : pack.changes) {
            auto val = ini(config.c_str(), c.section.c_str(), c.key.c_str(), L"");
            if (!themepack::sameAsTheme(c.section, c.key, val, c.value)) {
                all = false;
                break;
            }
        }
        if (all) return pack.shownName(tr::russian());
    }
    return L"";
}
std::wstring settingTitle(const preferences::Field& f) { return preferences::fieldName(f); }
std::wstring shown(const preferences::Field& f, const std::wstring& value) {
    if (f.section == L"appearance" && f.key == L"palette") {
        auto name = activeThemeName();
        if (!name.empty()) return name;
    }
    if (f.kind == preferences::Kind::Choice || f.kind == preferences::Kind::Preset) return preferences::choiceLabel(f, value);
    if (f.kind == preferences::Kind::Font) return value.empty() ? L"Segoe UI" : value;
    return value;
}
void loadValues() {
    fields.clear();
    values.clear();
    if (auto s = sectionOf(page))
        for (auto& setting : s->fields)
            if (auto f = fieldOf(setting)) {
                fields.push_back(f);
                values.push_back(valueOf(config.c_str(), *f));
            }
}
void notifyCore() {
    if (auto core = FindWindowW(L"NotNow.Controller", nullptr)) PostMessageW(core, EV_COMMAND, ReloadConfig, 0);
}
void publish() {
    SetPropW(window, L"NotNow.Onboarding.Page", (HANDLE)(UINT_PTR)(page + 1));
    SetPropW(window, L"NotNow.Onboarding.Visited", (HANDLE)(UINT_PTR)visited);
    SetPropW(window, L"NotNow.Onboarding.Settings", (HANDLE)(UINT_PTR)fields.size());
    SetPropW(window, L"NotNow.Onboarding.Saves", (HANDLE)(UINT_PTR)saves);
    SetPropW(window, L"NotNow.Onboarding.Failed", (HANDLE)(UINT_PTR)saveFailed);
    SetPropW(window, L"NotNow.Onboarding.News", (HANDLE)(UINT_PTR)progress.news);
}
void store() { onboarding::store(config, progress); }

// ---- the page ---------------------------------------------------------------------------------------------------------
struct Out {
    int height = 0;
    std::vector<RECT> controls;
    RECT open{}; // the "Open the settings" button of a section page, content coordinates
    bool hasOpen = false;
};
RECT bodyClient() {
    RECT r{};
    if (bodyView) GetClientRect(bodyView, &r);
    return r;
}
std::wstring newsTitle(const NewsItem& item) { return std::wstring(tr::pick(L"en", L"ru")) == L"ru" && !item.titleRu.empty() ? item.titleRu : item.titleEn; }
std::wstring newsText(const NewsItem& item) { return std::wstring(tr::pick(L"en", L"ru")) == L"ru" && !item.titleRu.empty() ? item.textRu : item.textEn; }
// Lays the open page out and, when `c` is given, draws it (scrolled by bodyScroll). One code path, so the controls sit
// exactly where the text says they do.
Out flow(const ui::Canvas* c) {
    using namespace look;
    Out out;
    // The page starts right next to the menu (4.11.2026, owner: a centred column left an empty strip on a wide window).
    // The welcome page fills the whole available width with a responsive 2, 3 or 4-column grid.
    int W = bodyClient().right, m = px(32);
    int maxW = std::max(px(480), W - 2 * m); // every page fills the window (a full-screen window had an empty strip on the right)
    int cw = std::clamp(W - 2 * m, px(480), maxW), x0 = m, y = px(22), dy = -bodyScroll;
    // Every page arrives piece by piece (the fade-in of the guide): while `recordReveal` is on, each block of the page reports its rectangle here and the
    // page is drawn once into a picture; paintBody then fades those pieces in one after another (cheap: no Direct2D layers, they made a full-screen window lag).
    struct Reveal {
        bool begin(int index, RECT area) {
            if (recordReveal) revealRects.push_back({index, area});
            return false;
        }
        void end(bool) {}
    } reveal;
    int blockIndex = 0;
    const bool autoMark = page != WelcomePage; // the welcome page numbers its blocks itself
    auto mark = [&](RECT area) {
        if (autoMark) reveal.begin(blockIndex++, area);
    };
    auto height = [&](const std::wstring& t, int w, float size, DWRITE_FONT_WEIGHT wt) {
        return textHeight(device.write, style.face, t, w, size * style.s, wt);
    };
    auto para = [&](const std::wstring& t, int x, int w, float size, DWRITE_FONT_WEIGHT wt, float alpha) {
        int h = height(t, w, size, wt);
        mark(RECT{x, y, x + w, y + h});
        if (c) wrap(*c, t, shifted(RECT{x, y, x + w, y + h}, dy), size, wt, c->fg(alpha));
        y += h;
        return h;
    };
    auto caption = [&](const std::wstring& t) {
        mark(RECT{x0, y, x0 + cw, y + px(24)});
        if (c) c->text(t, shifted(RECT{x0 + px(4), y, x0 + cw, y + px(16)}, dy), ui::font::Label, DWRITE_FONT_WEIGHT_SEMI_BOLD, c->fg(.6f));
        y += px(24);
    };
    auto art = [&](Art kind) {
        RECT card{x0, y, x0 + cw, y + px(176)};
        mark(card);
        if (c) {
            RECT at = shifted(card, dy);
            ui::card(*c, render::rect(at));
            art::draw(*c, at, kind);
        }
        y += px(176) + px(16);
    };
    auto heading = [&](const std::wstring& t) {
        float size = ui::font::scaled(28);
        int h = height(t, cw, size, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        mark(RECT{x0, y, x0 + cw, y + h});
        if (c) wrap(*c, t, shifted(RECT{x0, y, x0 + cw, y + h}, dy), size, DWRITE_FONT_WEIGHT_SEMI_BOLD, c->fg());
        y += h + px(12);
    };
    struct Row {
        std::wstring label, keys;
        int h;
        bool bullet;
    };
    auto rows = [&](const std::vector<Row>& list, int pad) {
        int total = 0;
        for (auto& r : list) total += r.h;
        RECT card{x0, y, x0 + cw, y + total};
        mark(card);
        if (c) ui::card(*c, render::rect(shifted(card, dy)));
        int top = y;
        for (size_t i = 0; i < list.size(); ++i) {
            auto& r = list[i];
            if (c) {
                if (i) ui::divider(*c, (float)(x0 + pad), (float)(x0 + cw - pad), (float)(top + dy));
                int capsW = r.keys.empty() ? 0 : keysWidth(device.write, style, r.keys), left = x0 + pad + (r.bullet ? px(16) : 0);
                if (r.bullet) c->fill(render::rect(shifted(RECT{x0 + pad + px(2), top + r.h / 2 - px(3), x0 + pad + px(8), top + r.h / 2 + px(3)}, dy)), 3.f, c->accent());
                wrap(*c, r.label, shifted(RECT{left, top, x0 + cw - pad - capsW - (capsW ? px(12) : 0), top + r.h}, dy), ui::font::Text,
                     DWRITE_FONT_WEIGHT_NORMAL, c->fg(r.bullet ? .8f : .95f), DWRITE_TEXT_ALIGNMENT_LEADING, true);
                if (capsW) drawKeys(*c, shifted(RECT{x0 + cw - pad - capsW, top, x0 + cw - pad, top + r.h}, dy), r.keys);
            }
            top += r.h;
        }
        y += total + px(18);
    };

    if (page == WelcomePage) {
        {
            bool shown = reveal.begin(0, RECT{x0, y, x0 + cw, y + px(96)});
            heading(pick(L"Welcome to NotNow Shell", L"Добро пожаловать в NotNow Shell"));
            para(pick(L"A shell that adapts to you: windows settle into place on their own, and everything you need is one key away.",
                      L"Оболочка, которая подстраивается под вас: окна встают на места сами, а всё нужное лежит в одной клавише от вас."),
                 x0, cw, ui::font::Paragraph + 1, DWRITE_FONT_WEIGHT_NORMAL, .8f);
            reveal.end(shown);
        }
        y += px(22);
        // Four cards that say what NotNow is for (a click opens the section), then a tile for every section: the page is a map, not a wall of text.
        tiles.clear();
        struct Intro {
            const wchar_t *page, *titleEn, *titleRu, *bodyEn, *bodyRu, *badgeEn, *badgeRu;
            bool chord;
        };
        const Intro intros[] = {
            {L"launcher", L"Search", L"Поиск и запуск", L"Start typing and find anything: programs and files.",
             L"Начните печатать — и найдётся всё: программы и файлы.", nullptr, nullptr, true},
            {L"panel", L"Panel", L"Панель", L"Your panel, your rules: move it to any edge, stretch it, hide icons, group them into islands, pick your own font and colours.",
             L"Ваша панель — ваши правила: переносите к любому краю, растягивайте, прячьте значки, собирайте их в острова, выбирайте свой шрифт и цвета.", L"Right-click → Edit panel", L"Правый клик → Редактировать панель", false},
            {L"looks", L"Themes", L"Темы", L"Recolour everything in one click: ready-made themes or the colours of your wallpaper.",
             L"Перекрасьте всё одним щелчком: готовые темы или цвета ваших обоев.", L"Settings → Appearance", L"Настройки → Внешний вид", false},
            {L"snip", L"Always at hand", L"Всё под рукой", L"Scissors: screenshots, GIFs and screen recording.",
             L"Ножницы: снимок, GIF и запись экрана.", L"Settings → Laboratory", L"Настройки → Лаборатория", false}};
        int gap = px(10), icols = cw >= px(1000) ? 4 : 2, introW = (cw - (icols - 1) * gap) / icols, innerW = introW - px(28);
        int introH = 0;
        for (auto& in : intros) { // every card is as tall as the tallest one
            int h = px(14) + px(34) + px(10) + px(22) + (in.badgeEn || in.chord ? px(30) : px(4)) + height(pick(in.bodyEn, in.bodyRu), innerW, ui::font::Small, DWRITE_FONT_WEIGHT_NORMAL) + px(14);
            introH = std::max(introH, h);
        }
        Key launcherKey{L"Find and start anything", L"Найти и запустить что угодно", L"launcher", L"Mod+Space"};
        for (int i = 0; i < 4; ++i) {
            auto& in = intros[i];
            int row = i / icols, col = i % icols;
            RECT card{x0 + col * (introW + gap), y + row * (introH + gap), 0, 0};
            card.right = card.left + introW;
            card.bottom = card.top + introH;
            int target = pageOfId(in.page);
            if (target >= 0) tiles.push_back({card, target});
            if (!c) continue;
            bool shown = reveal.begin(1 + i, card);
            float press = target >= 0 ? tilePress.of(target) : 0.f;
            auto lifted = ui::pressedBox(render::rect(shifted(card, dy)), press, style.s);
            RECT at{(LONG)lifted.left, (LONG)lifted.top, (LONG)lifted.right, (LONG)lifted.bottom};
            ui::card(*c, lifted);
            if (target >= 0 && tileAmount[target] > .01f) c->fill(lifted, ui::radius::Row, c->accent(ui::alpha::Selection * tileAmount[target]));
            c->stroke(lifted, ui::radius::Card, target >= 0 && tileHot == target ? c->accent(.45f) : c->fg(ui::alpha::Border + .03f));
            if (target >= 0) ui::pressShade(*c, lifted, ui::radius::Card, press);
            RECT plate{at.left + px(14), at.top + px(14), at.left + px(14) + px(34), at.top + px(14) + px(34)};
            COLORREF fill = target >= 0 ? plaque(style, target) : style.accent;
            c->fill(render::rect(plate), 9.f, render::color(fill));
            auto section = target >= 0 ? sectionOf(target) : nullptr;
            if (iconsKnown && section) glyph(*c, section->glyph, plate, 18, render::color(skin::onAccent(fill)));
            int ty = plate.bottom + px(10);
            c->text(pick(in.titleEn, in.titleRu), RECT{at.left + px(14), ty, at.right - px(12), ty + px(22)}, ui::font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD, c->fg());
            ty += px(24);
            if (in.chord) {
                auto caps = keyText(config.c_str(), launcherKey, shell);
                drawKeys(*c, RECT{at.left + px(14), ty, at.left + px(14) + keysWidth(device.write, style, caps), ty + px(24)}, caps);
                ty += px(30);
            } else if (in.badgeEn) {
                std::wstring badge = pick(in.badgeEn, in.badgeRu);
                int bw = std::min(innerW, (int)(badge.size() * 6.4f * style.s) + px(16));
                RECT pill{at.left + px(14), ty, at.left + px(14) + bw, ty + px(22)};
                c->fill(render::rect(pill), 6.f, c->fg(.07f));
                c->text(badge, pill, ui::font::Small, DWRITE_FONT_WEIGHT_NORMAL, c->fg(.75f), DWRITE_TEXT_ALIGNMENT_CENTER);
                ty += px(30);
            } else
                ty += px(4);
            wrap(*c, pick(in.bodyEn, in.bodyRu), RECT{at.left + px(14), ty, at.right - px(12), at.bottom - px(8)}, ui::font::Small, DWRITE_FONT_WEIGHT_NORMAL, c->fg(.72f));
            reveal.end(shown);
        }
        y += ((4 + icols - 1) / icols) * (introH + gap) + px(14);
        {
            bool shown = reveal.begin(5, RECT{x0, y, x0 + cw, y + px(24)});
            caption(pick(L"WHAT NOTNOW CAN DO", L"ЧТО УМЕЕТ NOTNOW"));
            reveal.end(shown);
        }
        int cols = cw >= px(1320) ? 4 : (cw >= px(840) ? 3 : (cw >= px(520) ? 2 : 1)), tileW = (cw - (cols - 1) * gap) / cols, tileH = px(76), count = pageCount() - FirstSection;
        for (int i = 0; i < count; ++i) {
            int p = FirstSection + i;
            auto s = sectionOf(p);
            RECT tile{x0 + (i % cols) * (tileW + gap), y + (i / cols) * (tileH + gap), 0, 0};
            tile.right = tile.left + tileW;
            tile.bottom = tile.top + tileH;
            tiles.push_back({tile, p});
            if (!c) continue;
            bool shownTile = reveal.begin(6 + i / cols, tile);
            float press = tilePress.of(p);
            auto lifted = ui::pressedBox(render::rect(shifted(tile, dy)), press, style.s); // the press rule: smaller and darker while held
            RECT at{(LONG)lifted.left, (LONG)lifted.top, (LONG)lifted.right, (LONG)lifted.bottom};
            ui::card(*c, lifted);
            if (tileAmount[p] > .01f) c->fill(lifted, ui::radius::Row, c->accent(ui::alpha::Selection * tileAmount[p]));
            c->stroke(lifted, ui::radius::Card, tileHot == p ? c->accent(.45f) : c->fg(ui::alpha::Border));
            ui::pressShade(*c, lifted, ui::radius::Card, press);
            RECT plate{at.left + px(14), at.top + ((at.bottom - at.top) - px(38)) / 2, at.left + px(52), at.top + ((at.bottom - at.top) - px(38)) / 2 + px(38)};
            COLORREF fill = plaque(style, p);
            c->fill(render::rect(plate), 10.f, render::color(fill));
            if (iconsKnown) glyph(*c, s->glyph, plate, 19, render::color(skin::onAccent(fill)));
            else c->text(pick(s->name).substr(0, 1), plate, ui::font::scaled(17), DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(skin::onAccent(fill)), DWRITE_TEXT_ALIGNMENT_CENTER);
            int textRight = at.right - px(24);
            c->text(pick(s->name), RECT{plate.right + px(12), at.top + px(12), textRight, at.top + px(32)}, ui::font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD, c->fg());
            wrap(*c, pick(s->gives), RECT{plate.right + px(12), at.top + px(32), textRight, at.bottom - px(6)}, ui::font::Small, DWRITE_FONT_WEIGHT_NORMAL, c->fg(.65f));
            float arrX = (float)at.right - px(13), arrY = (at.top + at.bottom) / 2.f, a = 3.f * style.s;
            float chevronAlpha = tileHot == p ? .9f : .28f;
            D2D1_COLOR_F arrColor = tileHot == p ? c->accent(chevronAlpha) : c->fg(chevronAlpha);
            c->line(D2D1::Point2F(arrX - a, arrY - a), D2D1::Point2F(arrX, arrY), arrColor, 1.3f * style.s);
            c->line(D2D1::Point2F(arrX, arrY), D2D1::Point2F(arrX - a, arrY + a), arrColor, 1.3f * style.s);
            reveal.end(shownTile);
        }
        y += ((count + cols - 1) / cols) * (tileH + gap) + px(8);
        {
            bool shownNote = reveal.begin(6 + (count + cols - 1) / cols, RECT{x0, y, x0 + cw, y + px(30)});
        para(pick(L"Nothing in the guide touches your files or windows. Open it again from the panel menu or from Settings, About.",
                  L"Обучение ничего не меняет в ваших файлах и окнах. Открыть его снова можно из меню панели или в настройках, «О программе»."),
             x0, cw, ui::font::Small, DWRITE_FONT_WEIGHT_NORMAL, .6f);
            reveal.end(shownNote);
        }
    } else if (page == NewsPage) {
        heading(pick(L"What's new", L"Что нового"));
        art(Art::News);
        if (releases.empty()) {
            std::vector<Row> none = {{pick(L"Nothing new yet.", L"Пока ничего нового нет."), L"", px(52), false}};
            rows(none, px(16));
        }
        std::vector<const Release*> order;
        for (auto& r : releases) order.push_back(&r);
        std::sort(order.begin(), order.end(), [](auto a, auto b) { return a->id > b->id; });
        for (auto r : order) {
            caption(pick(L"VERSION ", L"ВЕРСИЯ ") + r->version);
            int pad = px(16), w = cw - 2 * pad, total = 0;
            std::vector<std::pair<int, int>> heights;
            for (auto& item : r->items) {
                int th = height(newsTitle(item), w, ui::font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD),
                    xh = newsText(item).empty() ? 0 : height(newsText(item), w, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL);
                heights.push_back({th, xh});
                total += th + xh + 2 * px(12) + (xh ? px(2) : 0);
            }
            RECT card{x0, y, x0 + cw, y + total};
            mark(card);
            if (c) ui::card(*c, render::rect(shifted(card, dy)));
            int top = y;
            for (size_t i = 0; i < r->items.size(); ++i) {
                int rowH = heights[i].first + heights[i].second + 2 * px(12) + (heights[i].second ? px(2) : 0);
                if (c) {
                    if (i) ui::divider(*c, (float)(x0 + pad), (float)(x0 + cw - pad), (float)(top + dy));
                    wrap(*c, newsTitle(r->items[i]), shifted(RECT{x0 + pad, top + px(12), x0 + cw - pad, top + px(12) + heights[i].first}, dy), ui::font::Text,
                         DWRITE_FONT_WEIGHT_SEMI_BOLD, c->fg());
                    if (heights[i].second)
                        wrap(*c, newsText(r->items[i]), shifted(RECT{x0 + pad, top + px(14) + heights[i].first, x0 + cw - pad, top + rowH - px(12)}, dy),
                             ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c->fg(ui::alpha::Hint));
                }
                top += rowH;
            }
            y += total + px(18);
        }
    } else if (auto s = sectionOf(page)) {
        int icon = px(44), titleH = (int)(ui::font::scaled(21) * style.s * 1.35f), givesH = (int)(ui::font::Text * style.s * 1.45f), block = std::max(icon, titleH + givesH);
        mark(RECT{x0, y, x0 + cw, y + block});
        int openW = std::max(px(120), (int)ceilf(ui::measure(device.write, title(buttons[PageSettings]), style.face, ui::font::Text * style.s)) + px(36)), textRight = x0 + cw - openW - px(16);
        out.open = RECT{x0 + cw - openW, y + (block - px(36)) / 2, x0 + cw, y + (block - px(36)) / 2 + px(36)};
        out.hasOpen = true;
        if (c) {
            RECT plate = shifted(RECT{x0, y, x0 + icon, y + icon}, dy);
            COLORREF fill = plaque(style, page);
            c->fill(render::rect(plate), 11.f, render::color(fill));
            if (iconsKnown) glyph(*c, s->glyph, plate, 22, render::color(skin::onAccent(fill)));
            else c->text(pick(s->name.en, s->name.ru).substr(0, 1), plate, ui::font::scaled(20), DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(skin::onAccent(fill)), DWRITE_TEXT_ALIGNMENT_CENTER);
            c->text(pick(s->name), shifted(RECT{x0 + icon + px(14), y, textRight, y + titleH}, dy), ui::font::scaled(21), DWRITE_FONT_WEIGHT_SEMI_BOLD, c->fg());
            c->text(pick(s->gives), shifted(RECT{x0 + icon + px(14), y + titleH, textRight, y + titleH + givesH}, dy), ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c->fg(.7f));
        }
        y += block + px(16);
        art(s->art);
        para(pick(s->what), x0 + px(4), cw - px(8), ui::font::Paragraph, DWRITE_FONT_WEIGHT_NORMAL, .8f);
        if (pageAction()) { // the feature is off for now: say how to turn it on
            y += px(8);
            para(pick(L"Off for now: turn it on with the button below or in Settings → Laboratory.", L"Сейчас выключено: включите кнопкой внизу или в «Настройки → Лаборатория»."), x0 + px(4), cw - px(8), ui::font::Text,
                 DWRITE_FONT_WEIGHT_SEMI_BOLD, .7f);
        }
        y += px(20);
        int pad = px(16);
        std::vector<Row> list;
        for (auto& key : s->keys) {
            auto label = pick(key.en, key.ru);
            auto caps = keyText(config.c_str(), key, shell);
            int labelW = cw - 2 * pad - keysWidth(device.write, style, caps) - px(12);
            list.push_back({label, caps, std::max(px(48), height(label, labelW, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL) + px(20)), false});
        }
        for (auto& g : s->gestures) {
            auto label = pick(g);
            list.push_back({label, L"", std::max(px(48), height(label, cw - 2 * pad - px(16), ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL) + px(20)), true});
        }
        if (!s->ownWay.empty()) { // the panel page: what can be changed, in plain words
            std::vector<Row> own;
            for (auto& g : s->ownWay) {
                auto label = pick(g);
                own.push_back({label, L"", std::max(px(48), height(label, cw - 2 * pad - px(16), ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL) + px(20)), true});
            }
            caption(pick(L"YOUR PANEL, YOUR WAY", L"ВАША ПАНЕЛЬ — КАК ВАМ УДОБНО"));
            rows(own, pad);
        }
        if (!list.empty()) {
            caption(s->keys.empty() ? pick(L"GESTURES", L"ЖЕСТЫ") : pick(L"KEYS", L"КЛАВИШИ"));
            rows(list, pad);
        }
        if (!fields.empty()) {
            caption(pick(L"SETTINGS", L"НАСТРОЙКИ"));
            struct Setting {
                int h, cw, ch;
            };
            int total = 0;
            std::vector<Setting> sizes;
            for (size_t i = 0; i < fields.size(); ++i) {
                bool toggle = fields[i]->kind == preferences::Kind::Toggle;
                int ctlW = toggle ? px(44) : fields[i]->kind == preferences::Kind::Number ? px(150) : px(220), ctlH = toggle ? px(24) : px(34);
                int textW = cw - 2 * pad - ctlW - px(20);
                int h = height(settingTitle(*fields[i]), textW, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL) +
                        height(pick(s->fields[i].hintEn, s->fields[i].hintRu), textW, ui::font::Small, DWRITE_FONT_WEIGHT_NORMAL) + px(24);
                sizes.push_back({std::max(h, px(60)), ctlW, ctlH});
                total += sizes.back().h;
            }
            RECT card{x0, y, x0 + cw, y + total};
            mark(card);
            if (c) ui::card(*c, render::rect(shifted(card, dy)));
            int top = y;
            for (size_t i = 0; i < fields.size(); ++i) {
                int textW = cw - 2 * pad - sizes[i].cw - px(20);
                if (c) {
                    if (i) ui::divider(*c, (float)(x0 + pad), (float)(x0 + cw - pad), (float)(top + dy));
                    int th = height(settingTitle(*fields[i]), textW, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL);
                    wrap(*c, settingTitle(*fields[i]), shifted(RECT{x0 + pad, top + px(12), x0 + pad + textW, top + px(12) + th}, dy), ui::font::Text,
                         DWRITE_FONT_WEIGHT_NORMAL, c->fg(.95f));
                    wrap(*c, pick(s->fields[i].hintEn, s->fields[i].hintRu), shifted(RECT{x0 + pad, top + px(14) + th, x0 + pad + textW, top + sizes[i].h - px(8)}, dy),
                         ui::font::Small, DWRITE_FONT_WEIGHT_NORMAL, c->fg(ui::alpha::Hint));
                }
                int cy = top + (sizes[i].h - sizes[i].ch) / 2;
                out.controls.push_back(RECT{x0 + cw - pad - sizes[i].cw, cy, x0 + cw - pad, cy + sizes[i].ch});
                top += sizes[i].h;
            }
            y += total + px(18);
        }
    }
    out.height = y + px(6);
    return out;
}

// ---- layout of the window ---------------------------------------------------------------------------------------------
RECT searchRect() { return RECT{px(12), px(12), navWidth() - px(12), px(48)}; } // as the search box of the settings window
// The text line is as tall as the font (a single-line EDIT puts its text at the top, spare height would show as text sitting high); it
// starts right of the magnifier and is centred in the box.
void placeSearch() {
    auto s = searchRect();
    int editH = px(22);
    if (controlFont) {
        HDC dc = GetDC(searchBox);
        HGDIOBJ old = SelectObject(dc, controlFont);
        TEXTMETRICW metrics{};
        if (GetTextMetricsW(dc, &metrics)) editH = metrics.tmHeight;
        SelectObject(dc, old);
        ReleaseDC(searchBox, dc);
    }
    SetWindowPos(searchBox, nullptr, s.left + px(36), s.top + (s.bottom - s.top - editH) / 2, s.right - s.left - px(36) - px(10), editH, SWP_NOZORDER | SWP_NOACTIVATE);
}
void placeButton(int id, int x, int y, int w, int h, bool visible) {
    SetWindowPos(buttons[id], nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE | (visible ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
}
int clampScroll(int value, int content, int view) { return std::clamp(value, 0, std::max(0, content - view)); }
void placeNav() {
    RECT r{};
    GetClientRect(navView, &r);
    navScroll = clampScroll(navScroll, navContent, r.bottom);
    navGoal = (float)clampScroll((int)navGoal, navContent, r.bottom);
    std::vector<bool> shownPage(pageCount(), false);
    for (auto& e : nav)
        if (e.page >= 0) {
            shownPage[e.page] = true;
            placeButton(NavBase + e.page, px(8), e.y - navScroll, r.right - px(16), e.h, true);
        }
    for (int p = 0; p < pageCount(); ++p)
        if (!shownPage[p]) placeButton(NavBase + p, 0, 0, 1, 1, false);
    InvalidateRect(navView, nullptr, FALSE);
    for (int p = 0; p < pageCount(); ++p) InvalidateRect(buttons[NavBase + p], nullptr, FALSE); // the buttons repaint themselves: the selection and ticks live there
}
void rebuildNav() {
    nav.clear();
    int y = px(4), itemH = px((float)ui::density::rows(36));
    bool filtering = false;
    for (auto ch : query) filtering |= !iswspace(ch);
    auto item = [&](int p) {
        nav.push_back({p, pageName(p), y, itemH});
        y += itemH + px(2);
    };
    if (!filtering) {
        item(WelcomePage);
        item(NewsPage);
    }
    bool any = false;
    for (int g = 0; g < 3; ++g) {
        bool first = true;
        for (size_t i = 0; i < sections().size(); ++i)
            if (sections()[i].group == g && matches(sections()[i], query)) {
                if (first) {
                    y += px(first && (!nav.empty()) ? 12 : 0);
                    nav.push_back({-1, groupName(g), y, px(24)});
                    y += px(26);
                    first = false;
                }
                item(FirstSection + (int)i);
                any = true;
            }
    }
    if (filtering && !any) nav.push_back({-1, pick(L"Nothing found", L"Ничего не найдено"), y, px(24)}), y += px(26);
    navContent = y + px(6);
    placeNav();
}
void placeBody() {
    RECT r = bodyClient();
    bodyScroll = clampScroll(bodyScroll, bodyContent, r.bottom);
    bodyGoal = (float)clampScroll((int)bodyGoal, bodyContent, r.bottom);
    for (int j = 0; j < MaxSettings; ++j) {
        bool on = j < (int)fields.size() && j < (int)controlRects.size() && !buttonsHeld && pageAge >= revealEnd - .5f; // the controls wait for their page: no empty boxes on a card that is still fading in
        if (on) {
            RECT b = shifted(controlRects[j], -bodyScroll);
            placeButton(SettingBase + j, b.left, b.top, b.right - b.left, b.bottom - b.top, true);
        } else
            placeButton(SettingBase + j, 0, 0, 1, 1, false);
    }
    if (openShown && !buttonsHeld) {
        RECT b = shifted(openRect, -bodyScroll);
        placeButton(PageSettings, b.left, b.top, b.right - b.left, b.bottom - b.top, true);
    } else
        placeButton(PageSettings, 0, 0, 1, 1, false);
    InvalidateRect(bodyView, nullptr, FALSE);
}
void layoutBody() {
    auto out = flow(nullptr);
    bodyContent = out.height;
    controlRects = out.controls;
    openRect = out.open;
    openShown = out.hasOpen;
    placeBody();
}
// The primary button of the footer: what the page can switch on for you (only while it is off), else the way on.
const Action* pageAction() {
    auto s = sectionOf(page);
    auto action = s ? actionOf(s->id) : nullptr;
    if (!action) return nullptr;
    auto field = fieldOf(Setting{action->section, action->key, nullptr, nullptr});
    return field && valueOf(config.c_str(), *field) == L"0" ? action : nullptr;
}
std::wstring primaryText() {
    if (auto action = pageAction()) return pick(action->label);
    if (!sectionOf(page)) return pick(L"Start", L"Начать");
    if (page + 1 < pageCount()) return pick(L"Next: ", L"Дальше: ") + pageName(page + 1);
    return pick(L"Done", L"Готово");
}
// Two buttons, one primary: the page's action (or "Start" / "Next: ...") and a plain "Close"; the way to the settings of a page is the
// button in the page itself, "All settings" stays under the list.
void updateFooter() {
    RECT r{};
    GetClientRect(window, &r);
    SetWindowTextW(buttons[FooterNext], primaryText().c_str());
    SetWindowTextW(buttons[FooterClose], pick(L"Close", L"Закрыть").c_str());
    int h = px(36), y = r.bottom - footerHeight() + (footerHeight() - h) / 2, right = r.right - px(24), gap = px(8);
    // The widths do not depend on the page: the buttons stay where they are while the text changes.
    auto textWidth = [&](const std::wstring& t) { return (int)ceilf(ui::measure(device.write, t, style.face, ui::font::Text * style.s)) + px(36); };
    int w = std::max(px(96), textWidth(pick(L"Start", L"Начать")));
    w = std::max(w, textWidth(pick(L"Done", L"Готово")));
    for (int p = 1; p < pageCount(); ++p) w = std::max(w, textWidth(pick(L"Next: ", L"Дальше: ") + pageName(p)));
    for (auto id : {L"tiling", L"snip", L"clipboard"}) w = std::max(w, textWidth(pick(actionOf(id)->label)));
    int closeW = std::max(px(96), textWidth(pick(L"Close", L"Закрыть")));
    // Large text in the smallest window: the primary button gives up the rest (its text is clipped, the page name is in the list anyway).
    int room = right - (navWidth() + px(16));
    if (w + gap + closeW > room) w = std::max(px(96), room - gap - closeW);
    placeButton(FooterNext, right - w, y, w, h, true);
    placeButton(FooterClose, right - w - gap - closeW, y, closeW, h, true);
}
void arrange() {
    if (!window) return;
    RECT r{};
    GetClientRect(window, &r);
    int navW = navWidth(), bottom = px(56);
    auto s = searchRect();
    placeSearch();
    SetWindowPos(navView, nullptr, 0, s.bottom + px(8), navW, std::max(10L, r.bottom - (s.bottom + px(8)) - bottom), SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(bodyView, nullptr, navW, 0, std::max(10L, r.right - navW), std::max(10L, r.bottom - footerHeight()), SWP_NOZORDER | SWP_NOACTIVATE);
    placeButton(AllSettings, px(12), r.bottom - bottom + px(10), navW - px(24), px(36), true);
    rebuildNav();
    layoutBody();
    updateFooter();
    InvalidateRect(window, nullptr, FALSE);
}
// Draws the open page (as it is now) into a bitmap: it fades out while the new one comes in.
[[maybe_unused]] void snapshotPage() {
    releaseOld();
    RECT r = bodyClient();
    if (!bodyTarget.target || r.right <= 0 || r.bottom <= 0) return;
    ID2D1BitmapRenderTarget* offscreen = nullptr;
    if (FAILED(bodyTarget.target->CreateCompatibleRenderTarget(D2D1::SizeF((float)r.right, (float)r.bottom), &offscreen)) || !offscreen) return;
    offscreen->BeginDraw();
    offscreen->Clear(render::color(style.chrome));
    ui::Canvas c{offscreen, device.write, style};
    flow(&c);
    if (SUCCEEDED(offscreen->EndDraw())) offscreen->GetBitmap(&oldPage);
    render::release(offscreen);
}
// The page, drawn once as it will stand, to be faded in piece by piece (revealRects are the pieces; see Reveal in flow).
void snapshotReveal(ID2D1RenderTarget* rt) {
    render::release(revealBitmap);
    RECT r = bodyClient();
    if (!rt || r.right <= 0 || r.bottom <= 0) return;
    ID2D1BitmapRenderTarget* offscreen = nullptr;
    if (FAILED(rt->CreateCompatibleRenderTarget(D2D1::SizeF((float)r.right, (float)r.bottom), &offscreen)) || !offscreen) return;
    float savedAge = pageAge;
    pageAge = 99.f;
    recordReveal = true;
    revealRects.clear();
    offscreen->BeginDraw();
    offscreen->Clear(render::color(style.chrome));
    ui::Canvas c{offscreen, device.write, style};
    flow(&c);
    HRESULT hr = offscreen->EndDraw();
    recordReveal = false;
    pageAge = savedAge;
    if (SUCCEEDED(hr)) offscreen->GetBitmap(&revealBitmap);
    render::release(offscreen);
    int last = 0;
    for (auto& piece : revealRects) last = std::max(last, piece.first);
    revealStep = std::min(.055f, .5f / (float)std::max(1, last));
    revealEnd = last * revealStep + .45f;
}
// One frame of the fade-in: every piece comes up from nothing, lifting and growing a little into place.
void drawRevealPieces(ID2D1RenderTarget* rt) {
    D2D1_SIZE_F size = revealBitmap->GetSize();
    for (auto& [index, area] : revealRects) {
        float t = ui::ease(std::clamp((pageAge - index * revealStep) / .4f, 0.f, 1.f));
        if (t <= .002f) continue;
        D2D1_RECT_F source = D2D1::RectF((float)std::max<LONG>(0, area.left), (float)std::max<LONG>(0, area.top), std::min((float)area.right, size.width), std::min((float)area.bottom, size.height));
        if (source.right <= source.left || source.bottom <= source.top) continue;
        float w = source.right - source.left, h = source.bottom - source.top, k = .97f + .03f * t, cx = (source.left + source.right) / 2, cy = (source.top + source.bottom) / 2 + (1.f - t) * 12.f * style.s;
        rt->DrawBitmap(revealBitmap, D2D1::RectF(cx - w * k / 2, cy - h * k / 2, cx + w * k / 2, cy + h * k / 2), t, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, source);
    }
}
void startFade(int from) {
    buttonsHeld = false;
    if (!oldPage || ui::reducedMotion() || from == page || !IsWindowVisible(window)) {
        releaseOld();
        fade = 1.f;
        return;
    }
    fade = 0.f;
    lastFrame = 0;
    slideDir = page > from ? 1 : -1;
    buttonsHeld = true;
    wake();
}
void showPage(int next) {
    next = std::clamp(next, 0, pageCount() - 1);
    int from = page;
    releaseOld();
    page = next;
    if (page >= FirstSection) visited |= 1u << (page - FirstSection);
    if (page == NewsPage && progress.news != latestNews) {
        progress.news = latestNews;
        store();
    }
    bodyScroll = 0;
    bodyGoal = 0;
    loadValues();
    for (size_t j = 0; j < fields.size(); ++j) {
        auto label = settingTitle(*fields[j]) + L": " + (fields[j]->kind == preferences::Kind::Toggle ? (values[j] == L"1" ? pick(L"on", L"включено") : pick(L"off", L"выключено")) : shown(*fields[j], values[j]));
        SetWindowTextW(buttons[SettingBase + (int)j], label.c_str());
    }
    SetWindowTextW(bodyView, (pageName(page) + L". " + (sectionOf(page) ? pick(sectionOf(page)->gives) : std::wstring())).c_str());
    pageAge = 99.f; // the page appears at once (the piece-by-piece fade-in was taken out: it showed late and lagged)
    startFade(from);
    rebuildNav();
    layoutBody();
    updateFooter();
    publish();
    InvalidateRect(window, nullptr, FALSE);
    for (int j = 0; j < MaxSettings; ++j) InvalidateRect(buttons[SettingBase + j], nullptr, FALSE);
}
void ensureVisible(HWND control) {
    RECT view = bodyClient(), at{};
    GetWindowRect(control, &at);
    MapWindowPoints(nullptr, bodyView, (POINT*)&at, 2);
    int margin = px(16);
    int delta;
    if (at.top < margin) delta = at.top - margin;
    else if (at.bottom > view.bottom - margin) delta = at.bottom - (view.bottom - margin);
    else return;
    bodyGoal = (float)clampScroll(bodyScroll + delta, bodyContent, view.bottom);
    wake();
}

static UINT_PTR lastConfigRev = 0;
static std::filesystem::file_time_type lastConfigTime{};

void retheme() {
    releaseOld();
    style.init(config.c_str(), GetDpiForWindow(window));
    applyChrome();
    if (controlBrush) DeleteObject(controlBrush);
    controlBrush = CreateSolidBrush(style.field);
    if (controlFont) DeleteObject(controlFont);
    controlFont = CreateFontW(-px(ui::font::Text), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH, style.face.c_str());
    SendMessageW(searchBox, WM_SETFONT, (WPARAM)controlFont, TRUE);
    placeSearch();
    loadValues();
    for (size_t j = 0; j < fields.size(); ++j) {
        auto label = settingTitle(*fields[j]) + L": " + (fields[j]->kind == preferences::Kind::Toggle ? (values[j] == L"1" ? pick(L"on", L"включено") : pick(L"off", L"выключено")) : shown(*fields[j], values[j]));
        SetWindowTextW(buttons[SettingBase + (int)j], label.c_str());
    }
    rebuildNav();
    layoutBody();
    updateFooter();
    std::error_code ec;
    auto curTime = std::filesystem::last_write_time(config, ec);
    if (!ec) lastConfigTime = curTime;
    if (auto core = FindWindowW(L"NotNow.Controller", nullptr)) {
        lastConfigRev = (UINT_PTR)GetPropW(core, L"NotNow.ConfigRevision");
    }
    InvalidateRect(window, nullptr, FALSE);
    InvalidateRect(navView, nullptr, FALSE);
    InvalidateRect(bodyView, nullptr, FALSE);
    for (auto& b : buttons) InvalidateRect(b.second, nullptr, FALSE);
    wake();
}

void checkConfigChanged() {
    bool changed = false;
    if (auto core = FindWindowW(L"NotNow.Controller", nullptr)) {
        UINT_PTR rev = (UINT_PTR)GetPropW(core, L"NotNow.ConfigRevision");
        if (rev != 0) {
            if (lastConfigRev == 0) lastConfigRev = rev;
            else if (rev != lastConfigRev) {
                lastConfigRev = rev;
                changed = true;
            }
        }
    }
    std::error_code ec;
    auto curTime = std::filesystem::last_write_time(config, ec);
    if (!ec) {
        if (lastConfigTime == std::filesystem::file_time_type{}) {
            lastConfigTime = curTime;
        } else if (curTime != lastConfigTime) {
            lastConfigTime = curTime;
            changed = true;
        }
    }
    if (changed) {
        retheme();
    }
}

// ---- settings ---------------------------------------------------------------------------------------------------------
void writeSetting(size_t j, const std::wstring& value) {
    if (j >= fields.size() || value == values[j]) return;
    if (onboarding::apply(config.c_str(), *fields[j], value)) {
        values[j] = value;
        saveFailed = false;
        ++saves;
        notifyCore();
        auto label = settingTitle(*fields[j]) + L": " + (fields[j]->kind == preferences::Kind::Toggle ? (value == L"1" ? pick(L"on", L"включено") : pick(L"off", L"выключено")) : shown(*fields[j], value));
        SetWindowTextW(buttons[SettingBase + (int)j], label.c_str());
        if (fields[j]->section == L"appearance" || fields[j]->section == L"windows") retheme();
    } else
        saveFailed = true;
    publish();
    InvalidateRect(buttons[SettingBase + (int)j], nullptr, FALSE);
    InvalidateRect(window, nullptr, FALSE);
}
// `arg`: number: +1 / -1; choice: option index + 1 (0 opens the list, which is what a click does).
void activate(int id, int arg) {
    size_t j = id - SettingBase;
    if (j >= fields.size()) return;
    auto& f = *fields[j];
    if (f.kind == preferences::Kind::Toggle)
        writeSetting(j, values[j] == L"1" ? L"0" : L"1");
    else if (f.kind == preferences::Kind::Number) {
        if (arg) writeSetting(j, stepped(f, values[j], arg > 0 ? 1 : -1));
    } else if (f.kind == preferences::Kind::Font) {
        if (arg) return;
        auto fonts = fontFamilies();
        auto current = values[j].empty() ? L"Segoe UI" : values[j];
        if (std::find(fonts.begin(), fonts.end(), current) == fonts.end()) fonts.push_back(current);
        std::vector<ui::MenuItem> items;
        for (size_t i = 0; i < fonts.size(); ++i) {
            ui::MenuItem item;
            item.id = (int)i + 1;
            item.label = fonts[i];
            if (fonts[i] == current) item.detail = L"✓";
            items.push_back(item);
        }
        RECT at{};
        GetWindowRect(buttons[id], &at);
        ui::MenuPlacement where;
        where.at = POINT{at.left, at.bottom + px(4)};
        int chosen = ui::popup(device, style, window, items, where);
        if (chosen > 0 && chosen <= (int)fonts.size()) {
            writeSetting(j, fonts[chosen - 1]);
        }
    } else if (f.section == L"appearance" && f.key == L"palette") {
        if (arg) return;
        auto packs = availableThemePacks();
        int activePack = -1;
        for (size_t i = 0; i < packs.size(); ++i) {
            if (!packs[i].problem.empty() || packs[i].changes.empty()) continue;
            bool all = true;
            for (const auto& c : packs[i].changes) {
                auto val = ini(config.c_str(), c.section.c_str(), c.key.c_str(), L"");
                if (!themepack::sameAsTheme(c.section, c.key, val, c.value)) { all = false; break; }
            }
            if (all) { activePack = (int)i; break; }
        }

        struct ThemeOption {
            bool isPack = false;
            std::wstring preset;
            size_t packIndex = 0;
        };
        std::vector<ThemeOption> themeOpts;
        std::vector<ui::MenuItem> items;

        auto addPreset = [&](const wchar_t* code, const std::wstring& name) {
            ThemeOption opt;
            opt.isPack = false;
            opt.preset = code;
            themeOpts.push_back(opt);
            ui::MenuItem it;
            it.id = (int)themeOpts.size();
            it.label = name;
            if (activePack < 0 && values[j] == code) it.detail = L"✓";
            items.push_back(it);
        };

        addPreset(L"aether", L"NotNow Shell Dark");
        addPreset(L"light", L"NotNow Shell Light");
        addPreset(L"material", tr::pick(L"Material (wallpaper)", L"Material (по обоям)"));
        addPreset(L"clarity", L"Liquid");

        for (size_t i = 0; i < packs.size(); ++i) {
            if (!packs[i].problem.empty() || packs[i].changes.empty()) continue;
            ThemeOption opt;
            opt.isPack = true;
            opt.packIndex = i;
            themeOpts.push_back(opt);
            ui::MenuItem it;
            it.id = (int)themeOpts.size();
            it.label = packs[i].shownName(tr::russian());
            if (activePack == (int)i) it.detail = L"✓";
            items.push_back(it);
        }

        RECT at{};
        GetWindowRect(buttons[id], &at);
        ui::MenuPlacement where;
        where.at = POINT{at.left, at.bottom + px(4)};
        int chosen = ui::popup(device, style, window, items, where);
        if (chosen > 0 && chosen <= (int)themeOpts.size()) {
            const auto& opt = themeOpts[chosen - 1];
            if (!opt.isPack) {
                if (opt.preset == L"aether") {
                    writeConfigValue(config.c_str(), L"appearance", L"palette", L"aether");
                    writeConfigValue(config.c_str(), L"appearance", L"background", L"181B24");
                    writeConfigValue(config.c_str(), L"appearance", L"foreground", L"C6D0F5");
                    writeConfigValue(config.c_str(), L"appearance", L"accent", L"8CAAEE");
                    writeConfigValue(config.c_str(), L"appearance", L"muted", L"8B91AD");
                    writeConfigValue(config.c_str(), L"appearance", L"glass", L"0");
                } else {
                    writeConfigValue(config.c_str(), L"appearance", L"palette", opt.preset.c_str());
                    if (opt.preset == L"clarity") { // Liquid is glass: its blur is on (glass=0 here left it flat, 18.11.2026)
                        writeConfigValue(config.c_str(), L"appearance", L"glass", L"1");
                    }
                }
            } else {
                const auto& pack = packs[opt.packIndex];
                auto current = [&](const wchar_t* section, const wchar_t* key) { return ini(config.c_str(), section, key, L""); };
                for (const auto& ch : themepack::forCurrent(pack.changes, current)) { // the user's tray widgets on the bar stay
                    writeConfigValue(config.c_str(), ch.section.c_str(), ch.key.c_str(), ch.value.c_str());
                }
            }
            values[j] = opt.isPack ? L"custom" : opt.preset;
            saveFailed = false;
            ++saves;
            notifyCore();
            retheme();
            publish();
        }
    } else if (f.kind == preferences::Kind::Choice || f.kind == preferences::Kind::Preset) {
        if (arg > 0 && arg <= (int)f.options.size()) {
            writeSetting(j, f.options[arg - 1]);
            return;
        }
        if (arg) return;
        std::vector<ui::MenuItem> items;
        for (size_t i = 0; i < f.options.size(); ++i) {
            ui::MenuItem item;
            item.id = (int)i + 1;
            item.label = preferences::choiceLabel(f, f.options[i]);
            if (f.options[i] == values[j]) item.detail = L"✓";
            items.push_back(item);
        }
        RECT at{};
        GetWindowRect(buttons[id], &at);
        ui::MenuPlacement where;
        where.at = POINT{at.left, at.bottom + px(4)};
        int chosen = ui::popup(device, style, window, items, where);
        if (chosen > 0 && chosen <= (int)f.options.size()) writeSetting(j, f.options[chosen - 1]);
    }
}
void openSettings(int group) {
    if (auto core = FindWindowW(L"NotNow.Controller", nullptr)) PostMessageW(core, EV_COMMAND, ShowSettings, group >= 0 ? group + 1 : 0);
}
void command(int id) {
    if (id >= NavBase && id < NavBase + pageCount()) {
        showPage(id - NavBase);
        return;
    }
    if (isSetting(id)) {
        int arg = 0;
        size_t j = id - SettingBase;
        if (j < fields.size() && fields[j]->kind == preferences::Kind::Number) { // a click on the left or right part of the stepper
            POINT at{};
            RECT r{};
            GetCursorPos(&at);
            GetWindowRect(buttons[id], &r);
            arg = at.x < r.left + (r.right - r.left) / 3 ? -1 : at.x > r.right - (r.right - r.left) / 3 ? 1 : 0;
        }
        activate(id, arg);
        return;
    }
    switch (id) {
        case FooterNext:
            if (auto action = pageAction()) { // the switch of the page, then the button becomes "Next"
                for (size_t j = 0; j < fields.size(); ++j)
                    if (fields[j]->section == action->section && fields[j]->key == action->key) writeSetting(j, L"1");
                updateFooter();
                InvalidateRect(buttons[FooterNext], nullptr, FALSE);
            } else if (!sectionOf(page)) showPage(FirstSection);
            else if (page + 1 < pageCount()) showPage(page + 1);
            else requestClose();
            break;
        case FooterClose: requestClose(); break;
        case PageSettings:
            if (auto s = sectionOf(page)) openSettings(s->settings);
            break;
        case AllSettings: openSettings(-1); break;
    }
}

// ---- painting ---------------------------------------------------------------------------------------------------------
void drawScrollbar(const ui::Canvas& c, const RECT& view, int scroll, int content) {
    if (content <= view.bottom) return;
    float track = (float)view.bottom - 2 * px(4), thumb = std::max((float)px(24), track * view.bottom / content);
    float top = px(4) + (track - thumb) * scroll / std::max(1, content - (int)view.bottom);
    c.fill(D2D1::RectF((float)view.right - px(6), top, (float)view.right - px(2), top + thumb), 2.f, c.fg(.28f));
}
// A row of the page list: the same row as in the settings window (fill and a short accent bar on the chosen one, an accent-tinted plaque).
void drawNavButton(const ui::Canvas& c, int p, D2D1_RECT_F full, const ui::State& state) {
    bool active = p == page;
    float plate = 26 * style.s, pad = style.px(ui::space::Medium);
    ui::row(c, full, pageName(p), L"", nullptr, active, state, false, plate + pad);
    auto box = ui::pressedBox(full, state.press(), style.s);
    float cy = (box.top + box.bottom) / 2.f, left = box.left + pad;
    auto square = D2D1::RectF(left, cy - plate / 2, left + plate, cy + plate / 2);
    bool solid = style.filled(active); // clarity: the chosen row is a solid accent bar, its symbol is drawn in the on-accent colour
    c.fill(square, ui::radius::Row, solid ? c.onAccent(ui::alpha::OnAccentTile) : c.accent(ui::alpha::Selection));
    RECT inner{(LONG)square.left, (LONG)square.top, (LONG)square.right, (LONG)square.bottom};
    D2D1_COLOR_F ink = solid ? c.onAccent() : c.accent();
    std::wstring code = p == WelcomePage ? L"" : p == NewsPage ? L"" : sectionOf(p)->glyph;
    if (iconsKnown && !code.empty()) render::text(c.rt, c.write, code, inner, iconFace.c_str(), 14 * style.s, DWRITE_FONT_WEIGHT_NORMAL, ink, DWRITE_TEXT_ALIGNMENT_CENTER);
    else render::text(c.rt, c.write, pageName(p).substr(0, 1), inner, style.face.c_str(), 12 * style.s, DWRITE_FONT_WEIGHT_SEMI_BOLD, ink, DWRITE_TEXT_ALIGNMENT_CENTER);
    if (active && !style.filled(true)) { // Windows 11: a short accent bar at the left edge of the chosen row
        float bar = style.px(3), height = style.px(16), edge = box.left + style.px(1);
        c.fill(D2D1::RectF(edge, cy - height / 2, edge + bar, cy + height / 2), 2, c.accent());
    }
    if (p == NewsPage && unreadNews())
        render::fillRound(c.rt, D2D1::RectF(box.right - px(20), cy - px(4), box.right - px(12), cy + px(4)), px(4), c.accent());
    if (state.focus) c.stroke(box, ui::radius::Row, render::color(style.accent, .9f), 1.5f);
}
void drawSetting(const ui::Canvas& c, size_t j, D2D1_RECT_F box, const ui::State& state) {
    if (j >= fields.size()) return;
    auto& f = *fields[j];
    if (f.kind == preferences::Kind::Toggle) {
        ui::toggle(c, box, values[j] == L"1", state);
        return;
    }
    auto edge = state.focus ? c.accent(.9f) : c.fg(ui::alpha::FieldBorder + .1f * state.hot);
    c.fill(box, ui::radius::Field, render::color(style.field));
    c.stroke(box, ui::radius::Field, edge, state.focus ? 1.5f : 1.f);
    float cy = (box.top + box.bottom) / 2, pad = px(14);
    if (f.kind == preferences::Kind::Number) {
        int low = f.low, high = f.high, now = _wtoi(values[j].c_str());
        ui::chevron(c, box.left + pad, cy, false, c.fg(now > low ? .8f : .25f));
        ui::chevron(c, box.right - pad, cy, true, c.fg(now < high ? .8f : .25f));
        c.text(values[j], RECT{(LONG)box.left, (LONG)box.top, (LONG)box.right, (LONG)box.bottom}, ui::font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg(), DWRITE_TEXT_ALIGNMENT_CENTER);
        return;
    }
    c.text(shown(f, values[j]), RECT{(LONG)(box.left + px(12)), (LONG)box.top, (LONG)(box.right - px(32)), (LONG)box.bottom}, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg());
    float cx = box.right - px(16), a = 3.5f * style.s; // a small down chevron
    c.line(D2D1::Point2F(cx - a, cy - a * .5f), D2D1::Point2F(cx, cy + a * .5f), c.fg(.7f), 1.5f * style.s);
    c.line(D2D1::Point2F(cx, cy + a * .5f), D2D1::Point2F(cx + a, cy - a * .5f), c.fg(.7f), 1.5f * style.s);
}
void drawButton(ID2D1RenderTarget* rt, int id, RECT bounds, bool focus) {
    ui::Canvas c{rt, device.write, style};
    HWND h = buttons[id];
    ui::State state = ui::NativeButton::read(h, focus, !IsWindowEnabled(h));
    auto box = render::rect(bounds);
    c.fill(box, 0, render::color(isSetting(id) ? style.bg : style.chrome)); // the colour behind the control: a setting sits on a card, the rest on the window (a different one shows as a box around it)
    ui::FadeLayers layers(rt);
    if ((isSetting(id) || id == PageSettings) && fade < .999f) layers.row(incoming(), 0, 0); // row() also sets the transform: only when there is something to fade
    else if ((isSetting(id) || id == PageSettings) && pageAge < revealEnd) layers.row(ui::ease(std::clamp((pageAge - (revealEnd - .5f)) / .35f, 0.f, 1.f)), 0, 0); // the controls come in with the last pieces of their page
    if (id >= NavBase && id < NavBase + pageCount()) drawNavButton(c, id - NavBase, box, state);
    else if (isSetting(id)) drawSetting(c, id - SettingBase, box, state);
    else ui::button(c, box, title(h), id == FooterNext ? ui::Kind::Primary : ui::Kind::Normal, state);
    layers.end();
}
void paintNav(ID2D1RenderTarget* rt) {
    RECT r{};
    GetClientRect(navView, &r);
    ui::Canvas c{rt, device.write, style};
    rt->Clear(render::color(style.chrome));
    for (auto& e : nav)
        if (e.page < 0)
            c.text(e.text, RECT{px(8) + (int)style.px(ui::space::Medium), e.y - navScroll, r.right - px(10), e.y - navScroll + e.h}, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg(ui::alpha::TextDim));
    drawScrollbar(c, r, navScroll, navContent);
}
void paintBody(ID2D1RenderTarget* rt) {
    ui::Canvas c{rt, device.write, style};
    rt->Clear(render::color(style.chrome));
    if (oldPage && fade < .999f) { // the leaving page: fades and drifts away
        float left = outgoingLeft();
        if (left > .01f) {
            D2D1_SIZE_F size = oldPage->GetSize();
            float dx = -slideDir * (1.f - left) * SlideDip * style.s;
            rt->DrawBitmap(oldPage, D2D1::RectF(dx, 0, dx + size.width, size.height), left);
        }
    }
    ui::FadeLayers layers(rt);
    if (fade < .999f) layers.row(incoming(), slideDir * (1.f - incoming()) * SlideDip * style.s, 0);
    bool pieces = pageAge < revealEnd && !ui::reducedMotion() && bodyScroll == 0;
    if (pieces && !revealBitmap) snapshotReveal(rt);
    if (pieces && revealBitmap && !revealRects.empty()) drawRevealPieces(rt);
    else flow(&c);
    layers.end();
    drawScrollbar(c, bodyClient(), bodyScroll, bodyContent);
}
void paintMain(ID2D1RenderTarget* rt) {
    RECT r{};
    GetClientRect(window, &r);
    ui::Canvas c{rt, device.write, style};
    rt->Clear(render::color(style.chrome));
    auto s = searchRect();
    ui::field(c, render::rect(s), GetFocus() == searchBox);
    if (iconsKnown) // the magnifier left of the text, as in the settings window
        render::text(c.rt, c.write, L"", RECT{s.left + px(6), s.top, s.left + px(34), s.bottom}, iconFace.c_str(), 13 * style.s, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim), DWRITE_TEXT_ALIGNMENT_CENTER);
    c.fill(D2D1::RectF((float)navWidth() - 1, 0, (float)navWidth(), (float)r.bottom), 0, c.fg(ui::alpha::Border));
    int base = r.bottom - footerHeight(), left = navWidth() + px(24);
    ui::divider(c, (float)navWidth(), (float)r.right, (float)base);
    std::wstring note;
    D2D1_COLOR_F ink = c.fg(ui::alpha::Hint);
    if (saveFailed) {
        note = pick(L"Could not save the setting. Check access to the settings folder.", L"Не удалось сохранить настройку. Проверьте доступ к папке настроек.");
        ink = render::color(style.danger);
    } else if (!fields.empty())
        note = pick(L"Changes apply at once.", L"Изменения применяются сразу.");
    if (!note.empty()) {
        RECT other{};
        GetWindowRect(buttons[FooterClose], &other);
        MapWindowPoints(nullptr, window, (POINT*)&other, 2);
        c.text(note, RECT{left, base, other.left - px(12), r.bottom}, ui::font::Small, DWRITE_FONT_WEIGHT_NORMAL, ink);
    }
}
bool captureUi() {
    if (captureDirectory.empty()) return false;
    RECT client{};
    GetClientRect(window, &client);
    IWICImagingFactory* factory = nullptr;
    IWICBitmap* bitmap = nullptr;
    ID2D1RenderTarget* rt = nullptr;
    bool ok = device.factories() && SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
    if (ok) ok = SUCCEEDED(factory->CreateBitmap(client.right, client.bottom, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap));
    auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
    if (ok) ok = SUCCEEDED(device.d2dFactory->CreateWicBitmapRenderTarget(bitmap, props, &rt));
    if (ok) {
        float savedAge = pageAge;
        pageAge = 99.f;
        float savedFade = fade;
        fade = 1.f;
        if (buttonsHeld) { // a picture of the finished page, not of the change
            buttonsHeld = false;
            placeBody();
        }
        rt->BeginDraw();
        paintMain(rt);
        auto view = [&](HWND v, void (*paint)(ID2D1RenderTarget*)) {
            RECT at{};
            GetWindowRect(v, &at);
            MapWindowPoints(nullptr, window, (POINT*)&at, 2);
            rt->SetTransform(D2D1::Matrix3x2F::Translation((float)at.left, (float)at.top));
            rt->PushAxisAlignedClip(D2D1::RectF(0, 0, (float)(at.right - at.left), (float)(at.bottom - at.top)), D2D1_ANTIALIAS_MODE_ALIASED);
            paint(rt);
            rt->PopAxisAlignedClip();
            rt->SetTransform(D2D1::Matrix3x2F::Identity());
        };
        view(navView, paintNav);
        view(bodyView, paintBody);
        for (auto& button : buttons)
            if (IsWindowVisible(button.second)) {
                RECT at{};
                GetWindowRect(button.second, &at);
                MapWindowPoints(nullptr, window, (POINT*)&at, 2);
                RECT clip{};
                GetWindowRect(GetParent(button.second), &clip);
                MapWindowPoints(nullptr, window, (POINT*)&clip, 2);
                rt->PushAxisAlignedClip(render::rect(clip), D2D1_ANTIALIAS_MODE_ALIASED);
                rt->SetTransform(D2D1::Matrix3x2F::Translation((float)at.left, (float)at.top));
                drawButton(rt, button.first, RECT{0, 0, at.right - at.left, at.bottom - at.top}, false);
                rt->SetTransform(D2D1::Matrix3x2F::Identity());
                rt->PopAxisAlignedClip();
            }
        ok = SUCCEEDED(rt->EndDraw());
        fade = savedFade;
        pageAge = savedAge;
        if (ok) {
            std::wstring id = sectionOf(page) ? sectionOf(page)->id : page == NewsPage ? L"news" : L"welcome";
            ok = onboarding::png(factory, bitmap, captureDirectory + L"\\guide-" + tr::pick(L"en-", L"ru-") + id + L".png");
        }
    }
    render::release(rt);
    render::release(bitmap);
    render::release(factory);
    return ok;
}

// ---- windows ----------------------------------------------------------------------------------------------------------
LRESULT drawItem(LPARAM b) {
    auto draw = (DRAWITEMSTRUCT*)b;
    auto& buttonTarget = buttonTargets[draw->CtlID];
    buttonTarget.software = true;
    auto rt = buttonTarget.begin(device, draw->hwndItem);
    if (!rt) return TRUE;
    rt->PushAxisAlignedClip(render::rect(draw->rcItem), D2D1_ANTIALIAS_MODE_ALIASED);
    drawButton(rt, (int)draw->CtlID, draw->rcItem, (draw->itemState & ODS_FOCUS) != 0);
    rt->PopAxisAlignedClip();
    buttonTarget.end();
    return TRUE;
}
// Both child views forward what their buttons send to the same handlers.
LRESULT common(UINT m, WPARAM a, LPARAM b, bool& handled) {
    handled = true;
    switch (m) {
        case WM_DRAWITEM: return drawItem(b);
        case WM_COMMAND:
            if (HIWORD(a) == BN_CLICKED) {
                command(LOWORD(a));
                return 0;
            }
            if (HIWORD(a) == BN_SETFOCUS && isSetting(LOWORD(a))) ensureVisible((HWND)b);
            return 0;
        case WM_ERASEBKGND: return 1;
    }
    handled = false;
    return 0;
}
// The wheel moves the goal; the frame pump glides the view to it (at once with reduced motion).
void scrollBy(float& goal, int& scroll, int content, HWND view, int delta, void (*place)()) {
    RECT r{};
    GetClientRect(view, &r);
    goal = (float)clampScroll((int)lroundf(goal) + delta, content, r.bottom);
    if (ui::reducedMotion()) {
        if ((int)goal != scroll) {
            scroll = (int)goal;
            place();
        }
    } else
        wake();
}
LRESULT CALLBACK navProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    bool handled = false;
    auto result = common(m, a, b, handled);
    if (handled) return result;
    switch (m) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            if (auto rt = navTarget.begin(device, w)) {
                paintNav(rt);
                navTarget.end();
            }
            EndPaint(w, &ps);
            return 0;
        }
        case WM_MOUSEWHEEL: scrollBy(navGoal, navScroll, navContent, w, -GET_WHEEL_DELTA_WPARAM(a) * px(60) / WHEEL_DELTA, placeNav); return 0;
        case WM_SIZE: InvalidateRect(w, nullptr, FALSE); break;
    }
    return DefWindowProcW(w, m, a, b);
}
LRESULT CALLBACK bodyProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    bool handled = false;
    auto result = common(m, a, b, handled);
    if (handled) return result;
    switch (m) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            if (auto rt = bodyTarget.begin(device, w)) {
                paintBody(rt);
                bodyTarget.end();
            }
            EndPaint(w, &ps);
            return 0;
        }
        case WM_MOUSEWHEEL: scrollBy(bodyGoal, bodyScroll, bodyContent, w, -GET_WHEEL_DELTA_WPARAM(a) * px(60) / WHEEL_DELTA, placeBody); return 0;
        case WM_SIZE:
            if (window) layoutBody();
            break;
        // The section tiles of the welcome page: highlight under the mouse, open the section on release (press rule).
        case WM_MOUSEMOVE: {
            POINT at{(short)LOWORD(b), (short)HIWORD(b) + bodyScroll};
            int hot = -1;
            if (page == WelcomePage)
                for (auto& [box, target] : tiles)
                    if (PtInRect(&box, at)) hot = target;
            if (hot != tileHot) {
                tileHot = hot;
                wake();
            }
            if (tileDown >= 0) { // held: the tile is pressed only while the pointer is over it
                if (hot == tileDown && !tilePress.held) tilePress.down(tileDown);
                else if (hot != tileDown && tilePress.held) tilePress.up();
                wake();
            }
            if (hot >= 0) {
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
                TrackMouseEvent(&track);
            }
            break;
        }
        case WM_MOUSELEAVE:
            if (tileHot >= 0) {
                tileHot = -1;
                wake();
            }
            break;
        case WM_LBUTTONDOWN:
            if (tileHot >= 0 && page == WelcomePage) {
                tileDown = tileHot;
                tilePress.down(tileDown);
                SetCapture(w);
                wake();
                return 0;
            }
            break;
        case WM_CAPTURECHANGED:
            if (tileDown >= 0) {
                tileDown = -1;
                tilePress.up();
                wake();
            }
            break;
        case WM_SETCURSOR:
            if (tileHot >= 0 && LOWORD(b) == HTCLIENT) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            break;
        case WM_LBUTTONUP:
            if (tileDown >= 0) {
                int target = tileHot == tileDown && page == WelcomePage ? tileDown : -1;
                tileDown = -1;
                tilePress.up();
                ReleaseCapture();
                if (target >= 0) {
                    tileHot = -1;
                    showPage(target);
                } else
                    wake();
                return 0;
            }
            break;
    }
    return DefWindowProcW(w, m, a, b);
}
LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    bool handled = false;
    if (m == WM_COMMAND && LOWORD(a) == Search) {
        if (HIWORD(a) == EN_CHANGE) {
            wchar_t value[128]{};
            GetWindowTextW(searchBox, value, 128);
            query = value;
            navScroll = 0;
            rebuildNav();
            InvalidateRect(window, nullptr, FALSE);
        }
        return 0;
    }
    if (m != WM_ERASEBKGND) {
        auto result = common(m, a, b, handled);
        if (handled) return result;
    }
    switch (m) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            if (auto rt = mainTarget.begin(device, w)) {
                paintMain(rt);
                mainTarget.end();
            }
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case CaptureMessage: return captureUi();
        case SettingMessage: activate((int)a, (int)b); return 0;
        case FrameMessage: {
            frames.ack();
            double now = vsync::nowMs();
            float dt = (float)std::clamp((now - (lastFrame ? lastFrame : now)) / 1000.0, 0.0, .05);
            lastFrame = now;
            bool red = ui::reducedMotion(), moving = false, redraw = false;
            if (fade < 1.f) {
                moving |= ui::approach(fade, 1.f, dt, ui::time::Slow);
                redraw = true;
                if (buttonsHeld && fade >= .25f) { // the old page is mostly gone: the setting controls come in with the new one
                    buttonsHeld = false;
                    placeBody();
                }
                if (fade >= 1.f) {
                    buttonsHeld = false;
                    releaseOld();
                    placeBody();
                }
                for (int j = 0; j < (int)fields.size(); ++j) InvalidateRect(buttons[SettingBase + j], nullptr, FALSE);
            }
            for (int p = 0; p < pageCount() && p < 64; ++p) { // the chosen row of the list, the hover of the tiles
                float before = navAmount[p];
                moving |= ui::approach(navAmount[p], p == page ? 1.f : 0.f, dt, ui::time::Hover);
                if (navAmount[p] != before) InvalidateRect(buttons[NavBase + p], nullptr, FALSE);
                before = tileAmount[p];
                moving |= ui::approach(tileAmount[p], tileHot == p ? 1.f : 0.f, dt, ui::time::Hover);
                redraw |= tileAmount[p] != before;
            }
            if (tilePress.active()) {
                moving |= tilePress.step(dt, red);
                redraw = true;
            }
            auto glide = [&](float goal, int& pos, void (*place)()) {
                float diff = goal - pos;
                if (std::fabs(diff) < 1.f) return false;
                int step = red ? (int)diff : (int)lroundf(diff * (1.f - expf(-dt / .06f)));
                if (!step) step = diff > 0 ? 1 : -1;
                pos += step;
                place();
                return true;
            };
            if (glide(bodyGoal, bodyScroll, placeBody)) moving = true;
            if (glide(navGoal, navScroll, placeNav)) moving = true;
            if (redraw) InvalidateRect(bodyView, nullptr, FALSE);
            if (!moving) {
                frames.enable(false);
                lastFrame = 0;
            }
            return 0;
        }
        case WM_CTLCOLOREDIT:
            SetTextColor((HDC)a, style.fg);
            SetBkColor((HDC)a, style.field);
            return (LRESULT)controlBrush;
        case WM_SIZE: {
            // A resize arrives in bursts (a tiling glide, a drag of the border) and each full layout measures the whole page: at most one in 50 ms,
            // the last size is always laid out by the timer. The picture the fade-in was drawn from is of the old size.
            static ULONGLONG lastLayout = 0;
            render::release(revealBitmap);
            ULONGLONG now = GetTickCount64();
            if (!lastLayout || now - lastLayout >= 50) {
                lastLayout = now;
                KillTimer(w, 3);
                arrange();
            } else
                SetTimer(w, 3, 50, nullptr);
            return 0;
        }
        case WM_THEMECHANGED:
            retheme();
            arrange();
            return 0;
        case WM_DPICHANGED: {
            style.init(config.c_str(), HIWORD(a));
            if (controlFont) DeleteObject(controlFont);
            controlFont = CreateFontW(-px(ui::font::Text), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                      CLEARTYPE_QUALITY, DEFAULT_PITCH, style.face.c_str());
            SendMessageW(searchBox, WM_SETFONT, (WPARAM)controlFont, TRUE);
            auto rect = (RECT*)b;
            SetWindowPos(w, nullptr, rect->left, rect->top, rect->right - rect->left, rect->bottom - rect->top, SWP_NOZORDER | SWP_NOACTIVATE);
            arrange();
            return 0;
        }
        case WM_GETMINMAXINFO: {
            auto limits = (MINMAXINFO*)b;
            MONITORINFO work{sizeof(work)};
            GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &work), workarea::trimPanels(work); // never taller than the screen: the buttons stay reachable (R2)
            limits->ptMinTrackSize = {std::min((LONG)px(900), (work.rcWork.right - work.rcWork.left) - (LONG)px(24)),
                                      std::min((LONG)px(600), (work.rcWork.bottom - work.rcWork.top) - (LONG)px(24))};
            return 0;
        }
        case WM_TIMER:
            if (a == 1) {
                if (parent && WaitForSingleObject(parent, 0) != WAIT_TIMEOUT) DestroyWindow(w);
                checkConfigChanged();
            } else if (a == 3) {
                KillTimer(w, 3);
                arrange();
            }
            return 0;
        case WM_CLOSE: DestroyWindow(w); return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
// A BUTTON erases itself white before WM_DRAWITEM; moved while scrolling that shows as a flash.
LRESULT CALLBACK noErase(HWND w, UINT m, WPARAM a, LPARAM b, UINT_PTR, DWORD_PTR) {
    return m == WM_ERASEBKGND ? 1 : DefSubclassProc(w, m, a, b);
}
// The cue text of the search box: the system one (EM_SETCUEBANNER) needs a manifest this exe does not have.
LRESULT CALLBACK searchProc(HWND w, UINT m, WPARAM a, LPARAM b, UINT_PTR, DWORD_PTR) {
    LRESULT result = DefSubclassProc(w, m, a, b);
    if (m == WM_SETFOCUS || m == WM_KILLFOCUS) InvalidateRect(w, nullptr, TRUE);
    if (m == WM_PAINT && !GetWindowTextLengthW(w) && GetFocus() != w) {
        HDC dc = GetDC(w);
        RECT r{};
        GetClientRect(w, &r);
        SelectObject(dc, controlFont);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, ui::blend(style.field, style.fg, 50));
        auto cue = pick(L"Find a feature", L"Найти возможность");
        DrawTextW(dc, cue.c_str(), -1, &r, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
        ReleaseDC(w, dc);
    }
    return result;
}
HWND makeButton(HWND owner, int id, HINSTANCE instance) {
    auto h = CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_TABSTOP | BS_OWNERDRAW | BS_NOTIFY, 0, 0, 1, 1, owner, (HMENU)(INT_PTR)id, instance, nullptr);
    ui::NativeButton::attach(h);
    SetWindowSubclass(h, noErase, 2, 0);
    buttons[id] = h;
    return h;
}
// Arrow keys: up and down walk the page list, left and right change a number.
bool arrowKey(const MSG& msg) {
    int id = GetDlgCtrlID(msg.hwnd);
    auto it = buttons.find(id);
    if (it == buttons.end() || it->second != msg.hwnd) return false;
    if (id >= NavBase && id < NavBase + pageCount() && (msg.wParam == VK_UP || msg.wParam == VK_DOWN)) {
        std::vector<int> order;
        for (auto& e : nav)
            if (e.page >= 0) order.push_back(NavBase + e.page);
        auto at = std::find(order.begin(), order.end(), id);
        if (at == order.end()) return true;
        int target = msg.wParam == VK_UP ? (at == order.begin() ? *at : *(at - 1)) : (at + 1 == order.end() ? *at : *(at + 1));
        SetFocus(buttons[target]);
        return true;
    }
    if (isSetting(id) && (size_t)(id - SettingBase) < fields.size()) {
        auto& f = *fields[id - SettingBase];
        if (f.kind == preferences::Kind::Number && (msg.wParam == VK_LEFT || msg.wParam == VK_DOWN || msg.wParam == VK_RIGHT || msg.wParam == VK_UP)) {
            activate(id, msg.wParam == VK_LEFT || msg.wParam == VK_DOWN ? -1 : 1);
            return true;
        }
        if (f.kind == preferences::Kind::Choice && msg.wParam == VK_DOWN) {
            activate(id, 0);
            return true;
        }
    }
    return false;
}
#include "onboarding_wizard.hpp" // the first-run wizard: uses the state above
#include "trial_window.hpp"       // --trial-ended: the card of an expired Store trial
} // namespace
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(com)) return 2;
    wchar_t self[32768]{};
    GetModuleFileNameW(nullptr, self, 32768);
    root = self;
    root.resize(root.find_last_of(L"\\/"));
    config = root + L"\\notnow.ini";
    int argc = 0;
    auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring language, startPage;
    DWORD parentId = 0;
    bool configExplicit = false, wizardFirst = false, trialEnded = false;
    for (int i = 1; argv && i < argc; ++i) {
        if (!wcscmp(argv[i], L"--config") && i + 1 < argc) {
            config = argv[++i];
            configExplicit = true;
        }
        else if (!wcscmp(argv[i], L"--user-config"))
            config = paths::userConfig(root, paths::roamingAppData());
        else if (!wcscmp(argv[i], L"--language") && i + 1 < argc)
            language = argv[++i];
        else if (!wcscmp(argv[i], L"--page") && i + 1 < argc)
            startPage = argv[++i];
        else if (!wcscmp(argv[i], L"--capture-directory") && i + 1 < argc)
            captureDirectory = argv[++i];
        else if (!wcscmp(argv[i], L"--parent") && i + 1 < argc)
            parentId = (DWORD)wcstoul(argv[++i], nullptr, 10);
        else if (!wcscmp(argv[i], L"--shell-mode"))
            shell = TRUE;
        else if (!wcscmp(argv[i], L"--wizard")) // the first-run wizard before the guide (the core passes it on the very first start)
            wizardFirst = true;
        else if (!wcscmp(argv[i], L"--trial-ended")) // the core: the Store trial is over (trial_window.hpp)
            trialEnded = true;
    }
    if (argv) LocalFree(argv);
    // A Store copy keeps its template in the read-only package folder: a manual start without --config works on the per-user copy (the
    // core passes --config, so only a hand start gets here).
    if (!configExplicit && (storepkg::packaged() || !std::filesystem::exists(config))) {
        auto user = paths::userConfig(root, paths::roamingAppData());
        if (!user.empty() && std::filesystem::exists(user)) config = user;
    }
    tr::setLanguage(language.empty() ? ini(config.c_str(), L"ui", L"language", L"auto") : language);
    if (trialEnded) {
        int code = trialwindow::run(config);
        CoUninitialize();
        return code;
    }
    if (parentId) {
        parent = OpenProcess(SYNCHRONIZE, FALSE, parentId);
        if (!parent) {
            CoUninitialize();
            return 3;
        }
    }
    // One guide per desktop. A second invocation focuses it instead of launching a competing state writer.
    wchar_t desktopName[256]{};
    DWORD desktopBytes = 0;
    GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, desktopName, sizeof(desktopName), &desktopBytes);
    auto mutexName = L"Local\\NotNow.Onboarding." + std::wstring(desktopName);
    HANDLE mutex = CreateMutexW(nullptr, FALSE, mutexName.c_str());
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (auto existing = FindWindowW(onboarding::WindowClass, nullptr)) {
            ShowWindow(existing, SW_RESTORE);
            SetForegroundWindow(existing);
        }
        if (mutex) CloseHandle(mutex);
        if (parent) CloseHandle(parent);
        CoUninitialize();
        return 0;
    }
    releases = parseNews(readText(newsPath(root)));
    latestNews = latestRelease(releases);
    auto read = load(config, progress);
    bool firstTime = read == Load::Missing || (read == Load::Ok && !progress.seen);
    if (firstTime || read == Load::Invalid) progress.news = latestNews; // a new user has nothing "new"; a damaged file never repeats old news
    progress.seen = true;
    store();
    style.init(config.c_str(), 96);
    if (wizardFirst) { // five short steps; the guide follows only when the user asks for it on the last one
        if (wizard::run(instance, configExplicit) == wizard::Result::Closed) {
            device.reset();
            if (parent) CloseHandle(parent);
            CloseHandle(mutex);
            CoUninitialize();
            return 0;
        }
        startPage = L"tiling";
    }
    mainTarget.software = navTarget.software = bodyTarget.software = true;
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = onboarding::WindowClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)); // the program's own icon in the title bar, taskbar and Alt+Tab
    RegisterClassW(&wc);
    wc.lpfnWndProc = navProc;
    wc.lpszClassName = NavClass;
    wc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)); // the program's own icon in the title bar, taskbar and Alt+Tab
    RegisterClassW(&wc);
    wc.lpfnWndProc = bodyProc;
    wc.lpszClassName = BodyClass;
    wc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)); // the program's own icon in the title bar, taskbar and Alt+Tab
    RegisterClassW(&wc);
    // The native caption keeps the window familiar, movable and resizable; its colours follow the theme (applyChrome).
    window = CreateWindowExW(WS_EX_APPWINDOW, onboarding::WindowClass, pick(L"NotNow Shell · getting started", L"NotNow Shell · первые шаги").c_str(),
                             WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, 1040, 820, nullptr, nullptr, instance, nullptr);
    if (!window) {
        CloseHandle(mutex);
        if (parent) CloseHandle(parent);
        CoUninitialize();
        return 4;
    }
    style.init(config.c_str(), GetDpiForWindow(window));
    device.factories();
    findIcons();
    applyChrome();
    controlBrush = CreateSolidBrush(style.field);
    searchBox = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 1, 1, window, (HMENU)Search, instance, nullptr);
    SendMessageW(searchBox, EM_SETLIMITTEXT, 60, 0);
    SetWindowSubclass(searchBox, searchProc, 3, 0);
    controlFont = CreateFontW(-px(ui::font::Text), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH, style.face.c_str());
    SendMessageW(searchBox, WM_SETFONT, (WPARAM)controlFont, TRUE);
    navView = CreateWindowExW(WS_EX_CONTROLPARENT, NavClass, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, 1, 1, window, nullptr, instance, nullptr);
    bodyView = CreateWindowExW(WS_EX_CONTROLPARENT, BodyClass, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, 1, 1, window, nullptr, instance, nullptr);
    for (int p = 0; p < pageCount(); ++p) makeButton(navView, NavBase + p, instance);
    for (int j = 0; j < MaxSettings; ++j) makeButton(bodyView, SettingBase + j, instance);
    for (int id : {FooterNext, FooterClose, AllSettings}) makeButton(window, id, instance);
    makeButton(bodyView, PageSettings, instance);
    SetWindowTextW(buttons[PageSettings], pick(L"Open the settings", L"Открыть настройки").c_str());
    SetWindowTextW(buttons[AllSettings], pick(L"All settings", L"Все настройки").c_str());
    MONITORINFO monitor{sizeof(monitor)};
    POINT pointer{};
    GetCursorPos(&pointer); // the screen the user works on, not always the main one (R45)
    GetMonitorInfoW(MonitorFromPoint(pointer, MONITOR_DEFAULTTOPRIMARY), &monitor);
    workarea::trimPanels(monitor);
    RECT bounds{0, 0, px(1140), px(800)};
    AdjustWindowRectExForDpi(&bounds, WS_OVERLAPPEDWINDOW, FALSE, WS_EX_APPWINDOW, GetDpiForWindow(window));
    int width = std::min((int)(bounds.right - bounds.left), (int)(monitor.rcWork.right - monitor.rcWork.left) - px(24));
    int height = std::min((int)(bounds.bottom - bounds.top), (int)(monitor.rcWork.bottom - monitor.rcWork.top) - px(24));
    SetWindowPos(window, nullptr, monitor.rcWork.left + (monitor.rcWork.right - monitor.rcWork.left - width) / 2,
                 monitor.rcWork.top + (monitor.rcWork.bottom - monitor.rcWork.top - height) / 2, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    int first = startPage.empty() ? -1 : pageOfId(startPage);
    if (first < 0) first = !firstTime && read == Load::Ok && progress.news < latestNews ? NewsPage : WelcomePage;
    if (first == NewsPage || first >= FirstSection) { /* opened by name or by an update */ }
    arrange();
    showPage(first);
    SetTimer(window, 1, 250, nullptr);
    // The window opens with the system's own fade (and closes with it): the first Direct2D paint of the three views takes a
    // while, so it is shown cloaked, painted, and only then revealed; a fade of our own on a layered window of this size was slow.
    BOOL cloak = TRUE;
    DwmSetWindowAttribute(window, 13, &cloak, sizeof(cloak)); // DWMWA_CLOAK
    ShowWindow(window, SW_SHOWNORMAL);
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
    UpdateWindow(window);
    cloak = FALSE;
    DwmSetWindowAttribute(window, 13, &cloak, sizeof(cloak));
    SetPropW(window, L"NotNow.Onboarding.Ready", (HANDLE)1);
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN) {
            if (msg.wParam == VK_ESCAPE) {
                if (msg.hwnd == searchBox && !query.empty()) SetWindowTextW(searchBox, L"");
                else PostMessageW(window, WM_CLOSE, 0, 0);
                continue;
            }
            if (msg.wParam == VK_RETURN) {
                if (msg.hwnd == searchBox) {
                    for (auto& e : nav)
                        if (e.page >= FirstSection) {
                            showPage(e.page);
                            SetFocus(buttons[NavBase + e.page]);
                            break;
                        }
                    continue;
                }
                auto it = buttons.find(GetDlgCtrlID(msg.hwnd));
                if (it != buttons.end() && it->second == msg.hwnd && IsWindowEnabled(msg.hwnd)) {
                    command(it->first);
                    continue;
                }
            }
            if (arrowKey(msg)) continue;
        }
        if (!IsDialogMessageW(window, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    frames.stop();
    releaseOld();
    render::release(mainTarget.target);
    render::release(navTarget.target);
    render::release(bodyTarget.target);
    for (auto& entry : buttonTargets) render::release(entry.second.target);
    device.reset();
    if (controlFont) DeleteObject(controlFont);
    if (controlBrush) DeleteObject(controlBrush);
    if (parent) CloseHandle(parent);
    CloseHandle(mutex);
    CoUninitialize();
    return 0;
}
