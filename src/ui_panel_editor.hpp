#pragma once
// The card beside the panel while its bar is edited. Three tabs (owner, 5.11.2026):
//   Look      - thickness, length, corners, opacity, distance from the edge, auto-hide;
//   Place and parts - the side of the screen, a chip per part of the bar (show or hide) and where a short panel sits;
//   Functions - desktops, windows on the panel, tray and clock.
// Reset / Cancel / Done stay under every tab. The card only shows and changes numbers: the panel owns the draft and
// passes the changes through `Actions` (a drag of a slider is one undo step: `first` marks its first change). The card has
// the height of its tallest tab, so it does not jump when the tab changes. It opens with a short fade and slide like every
// popup of the app, hover and press follow the UI kit.
#include "ui_kit.hpp"
#include "ui_slider.hpp"
#include "ui_tooltip.hpp" // TipSide
#include "vsync.hpp"
#include <dwmapi.h>
#include <string>
#include <vector>

namespace ui {
class PanelEditorCard {
  public:
    static constexpr int PartCount = 7;
    // Settings the card changes besides the shape of the bar; the panel maps them to INI keys.
    enum Option {
        OptOpacity,      // 40..100 %
        OptMargin,       // 0..24 px from the screen edge
        OptAutoHide,     // 0 never, 1 when a window is maximized, 2 always
        OptDesktops,     // 1..9
        OptWheel,        // the wheel over the panel switches desktops
        OptGroup,        // the windows of one program share a button
        OptAllSpaces,    // buttons of the windows of every desktop
        OptPreview,      // a thumbnail on hover
        OptMiddleClose,  // the middle button closes a window
        OptTrayCollapse, // tray icons in a drawer
        OptClockSeconds,
        OptClockDate,
        OptIslands,      // the bar as separate floating plates
        OptWidgetLayout, // the modules beside the tray (`[tray] indicators=`): each is a toggle on the Widgets tab
        OptWidgetNetwork,
        OptWidgetSpeed,
        OptWidgetSound,
        OptWidgetBattery,
        OptWidgetQuick,
        OptWidgetSystem,
        OptClock12,      // settings of one part, shown on the Parts tab while that part is picked on the bar
        OptTitleWidth,   // 120..400 dp
        OptTitleColor,   // 0 text, 1 accent, 2 muted
        OptClockColor,
        OptWidgetColorFirst, // the colour of each tray widget (7 of them, in the order of the Widgets tab): 0 normal, 1 accent, 2 muted
        OptWidgetColorLast = OptWidgetColorFirst + 6,
        OptDesktopButton, // the show-desktop corner of the bar: a part in `panelOrder` (the order is the draft), not a key of its own
        OptAgents,        // `[tray] agents`: the AI agent status icon (tray_agents.hpp)
        OptShelf,         // `[shelf] enabled`: the file shelf at the screen edge (NotNowShelf.exe)
        OptWallpaperDim,  // `[appearance] panelWallpaperDim`: readability scrim over the panel background picture (0..90 %)
        OptionCount
    };
    struct Values {
        int height = 44;           // 28..90 px
        std::wstring themeName;    // the colour theme picked on the Style tab (empty = the one in use)
        bool content = false;      // the length follows the content
        int percent = 100;         // 30..100 % of the edge
        int align = 1;             // 0 start, 1 middle, 2 end
        int edge = 0;              // the screen edge: 0 top, 1 bottom, 2 left, 3 right
        int radius = 8;            // 0..100
        int wallpaperMode = 0;     // 0 off, 1 desktop wallpaper, 2 custom picture
        unsigned hidden = 0;       // bit per part: not shown on the bar
        int selected = -1;         // the part held or picked on the bar (a Block), -1 = none
        int chipWidget = -1;       // the tray widget picked in the Tray frame (0..6, the Widgets tab order), -1 = none
        int option[OptionCount]{88, 8, 0, 0, 5, 1, 1, 0, 1, 0, 1, 0, 1, 0};
        std::wstring parts[PartCount];
        int screens = 1;           // monitors with a bar (shown or switched off): the screen switch shows from two on
        bool screenShown = true;   // "show the panel on this screen", for the bar being edited
        bool screenLocked = false; // the bar holds the tray icons and cannot be switched off
        bool trayHere = false;     // the tray icons are (in the draft) on this screen
        bool trayLocked = false;   // the switch cannot be used: the icons are here already, or the bar here is switched off
    };
    struct Actions {
        void (*height)(int value, bool first) = nullptr;
        void (*length)(bool content, int percent, bool first) = nullptr;
        void (*align)(int value) = nullptr;
        void (*edge)(int value) = nullptr;
        void (*radius)(int value, bool first) = nullptr;
        void (*option)(int which, int value, bool first) = nullptr;
        void (*togglePart)(int part) = nullptr;
        void (*screen)(bool shown) = nullptr; // the screen switch
        void (*trayHere)() = nullptr;          // "tray icons on this screen" switched on (they leave the other screen)
        void (*theme)(int direction) = nullptr; // -1 the previous colour theme, 1 the next
        void (*wallpaper)(int mode) = nullptr; // 0 off, 1 desktop wallpaper, 2 choose picture
        void (*reset)() = nullptr;
        void (*cancel)() = nullptr;
        void (*done)() = nullptr;
    };
    // `bar`: the panel bar in screen pixels when the editing started; the card stands on `side` of it at a fixed distance (the
    // bar grows and shrinks while the height slider moves, the card must not run away from the pointer).
    void show(render::Device& device, const Style& style, const Values& values, const RECT& bar, TipSide side, const Actions& actions) {
        device_ = &device;
        style_ = style;
        actions_ = actions;
        values_ = values;
        if (!ensure()) return;
        bar_ = bar;
        side_ = side;
        if (!visible_) tab_ = 0; // a new editing session starts on Look
        build();
        want_ = true;
        if (!visible_) {
            visible_ = true;
            open_ = 0.f;
            SetLayeredWindowAttributes(window_, 0, 0, LWA_ALPHA);
            COLORREF border = blend(style_.bg, style_.fg, (int)(alpha::Border * 100));
            DwmSetWindowAttribute(window_, 34, &border, sizeof(border));
        }
        SetWindowPos(window_, HWND_TOPMOST, rest_.left, rest_.top + offsetFor(open_), rest_.right - rest_.left, rest_.bottom - rest_.top,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
        InvalidateRect(window_, nullptr, FALSE);
        wake();
    }
    // The panel changed the draft (undo, reset, the keyboard, another slider): follow it.
    void update(const Values& values) {
        if (!window_ || !visible_) return;
        bool another = (values.selected != values_.selected && (values.selected == TitlePart || values.selected == ClockPart ||
                                                                 values_.selected == TitlePart || values_.selected == ClockPart)) ||
                       (values.chipWidget >= 0) != (values_.chipWidget >= 0) || values.chipWidget != values_.chipWidget ||
                       values.trayHere != values_.trayHere || values.screenShown != values_.screenShown; // the screen hint changes
        values_ = values;
        if (another) relayout(); // the part picked on the bar has other settings
        InvalidateRect(window_, nullptr, FALSE);
    }
    // A part was picked on the bar: its settings are on the Parts tab.
    void showParts() {
        if (!window_ || !visible_ || tab_ == 1) return;
        tab_ = 1;
        relayout();
        InvalidateRect(window_, nullptr, FALSE);
    }
    void hide(bool now = false) {
        if (!window_ || !visible_) return;
        want_ = false;
        drag_ = -1;
        if (GetCapture() == window_) ReleaseCapture();
        if (now || reducedMotion()) {
            visible_ = false;
            open_ = 0.f;
            frames_.enable(false);
            ShowWindow(window_, SW_HIDE);
            return;
        }
        wake();
    }
    bool visible() const { return visible_ && want_; }
    HWND window() const { return window_; }
    void destroy() {
        frames_.stop();
        if (window_) {
            target_.drop();
            SetWindowLongPtrW(window_, GWLP_USERDATA, 0);
            DestroyWindow(window_);
            if (--live() == 0) UnregisterClassW(L"NotNow.PanelEditor", classInstance());
        }
        window_ = nullptr;
        visible_ = want_ = false;
    }
    ~PanelEditorCard() { destroy(); }

  private:
    enum Role { Slider, Toggle, Choice, Part, Tab, Caption, Hint, BtnReset, BtnCancel, BtnDone };
    enum SliderId { SlHeight, SlLength, SlRadius, SlOpacity, SlMargin, SlDesktops, SlTitleWidth, SlWallpaperDim };
    enum ChoiceId { ChEdge, ChPlace, ChAutoHide, ChTitleColor, ChClockColor, ChWidgetColor, ChTheme, ChWallpaper };
    static constexpr int ClockPart = 5, TitlePart = 6; // panel::Block values of the parts that have settings of their own
    static constexpr int ToggleContent = 100; // the "length follows the content" switch; other toggles carry an Option
    static constexpr int ToggleScreen = 101;  // "show the panel on this screen"
    static constexpr int ToggleTray = 102;    // "tray icons on this screen"
    struct Ctl {
        Role kind;
        int index = 0;      // Slider: SliderId; Toggle: Option or ToggleContent; Choice: the value; Part: 0..5; Tab: 0..2
        int group = 0;      // Choice: ChoiceId
        RECT box{};         // the clickable area (or the text box of a caption)
        RECT track{};       // sliders: the line itself; toggles: the switch
        RECT label{}, value{};
        std::wstring text;  // captions and hints
        float hot = 0.f, pressed = 0.f;
        SliderState slider;
    };
    static constexpr UINT_PTR AnimTimer = 2;
    render::Device* device_ = nullptr;
    Style style_;
    Values values_;
    Actions actions_;
    render::HwndTarget target_;
    HWND window_ = nullptr;
    RECT bar_{}, rest_{}, titleBox_{};
    TipSide side_ = TipSide::Below;
    std::vector<Ctl> ctls_;
    int tab_ = 0, height_ = 0;
    bool want_ = false, visible_ = false;
    int hover_ = -1, down_ = -1, drag_ = -1;
    bool dragFirst_ = true;
    float open_ = 0.f;
    double last_ = 0;
    vsync::Pump frames_;
    static int& live() { static int count = 0; return count; }
    static HINSTANCE classInstance() {
        HMODULE module = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&classInstance, &module);
        return module;
    }
    bool ensure() {
        if (window_) return true;
        auto instance = classInstance();
        WNDCLASSW wc{};
        wc.lpfnWndProc = proc;
        wc.hInstance = instance;
        wc.lpszClassName = L"NotNow.PanelEditor";
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
        window_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_LAYERED, wc.lpszClassName, L"", WS_POPUP, 0, 0, 10, 10,
                                  nullptr, nullptr, instance, nullptr);
        if (!window_) return false;
        ++live();
        SetWindowLongPtrW(window_, GWLP_USERDATA, (LONG_PTR)this);
        target_.software = true;
        DWORD corner = 2;
        DwmSetWindowAttribute(window_, 33, &corner, sizeof(corner));
        return true;
    }
    void wake() {
        last_ = vsync::nowMs();
        if (!frames_.running()) frames_.start(window_, WM_TIMER, AnimTimer);
        frames_.enable(true);
    }
    int offsetFor(float shown) const {
        float off = popupOffset(motion::ease(shown), style_.s);
        return (int)((side_ == TipSide::Above || side_ == TipSide::Left) ? off : -off);
    }
    int D(float dp) const { return (int)(dp * style_.s + .5f); }
    int width() const { return D(360); }
    // ---- layout (in pixels, from dp) ----
    // Lays out one tab into `out`; the buttons stand at `bottom` when it is given, else right under the content.
    // Returns the height the tab needs.
    int layout(int tab, std::vector<Ctl>& out, int bottom) const {
        int w = width(), pad = D(16), inner = w - 2 * pad;
        int y = pad + D(30); // under the title
        {   // the tabs
            int gap = D(6), each = (inner - 3 * gap) / 4;
            for (int i = 0; i < 4; ++i) {
                Ctl c{Tab, i};
                c.box = {pad + i * (each + gap), y, pad + i * (each + gap) + each, y + D(30)};
                out.push_back(c);
            }
            y += D(44);
        }
        auto caption = [&](const std::wstring& text) {
            Ctl c{Caption};
            c.text = text;
            c.box = {pad, y, w - pad, y + D(20)};
            out.push_back(c);
            y += D(24);
        };
        auto slider = [&](int id) {
            Ctl c{Slider, id};
            c.label = {pad, y, pad + inner * 2 / 3, y + D(20)};
            c.value = {pad + inner / 2, y, w - pad, y + D(20)};
            y += D(22);
            c.track = {pad + D(8), y + D(8), w - pad - D(8), y + D(14)}; // inset by the thumb radius: the knob stays inside the card margins
            c.box = {pad - D(6), y, w - pad + D(6), y + D(22)};
            y += D(28);
            out.push_back(c);
        };
        auto toggle = [&](int id) {
            Ctl c{Toggle, id};
            c.box = {pad - D(6), y, w - pad + D(6), y + D(30)};
            c.label = {pad, y, w - pad - D(48), y + D(30)};
            c.track = {w - pad - D(38), y + D(6), w - pad, y + D(24)};
            out.push_back(c);
            y += D(32);
        };
        // chips in a row; `weights` gives each its share of the width
        auto chips = [&](Role kind, int group, std::initializer_list<int> weights) {
            int gap = D(6), count = (int)weights.size(), total = 0;
            for (int weight : weights) total += weight;
            int free = inner - (count - 1) * gap, x = pad, i = 0;
            for (int weight : weights) {
                int each = i == count - 1 ? pad + inner - x : free * weight / total;
                Ctl c{kind, i, group};
                c.box = {x, y, x + each, y + D(30)};
                out.push_back(c);
                x += each + gap;
                ++i;
            }
            y += D(40);
        };
        if (tab == 0) {
            slider(SlHeight);
            slider(SlLength);
            toggle(ToggleContent);
            slider(SlMargin);
            y += D(4);
            slider(SlRadius);
            slider(SlOpacity);
            toggle(OptIslands);
            y += D(4);
            caption(tr::pick(L"Theme: ", L"Тема: ") + (values_.themeName.empty() ? std::wstring(L"—") : values_.themeName));
            chips(Choice, ChTheme, {1, 1});
            y += D(4);
            caption(tr::pick(L"Panel wallpaper", L"Обои панели"));
            chips(Choice, ChWallpaper, {1, 1, 1});
            slider(SlWallpaperDim);
            y += D(4);
            caption(tr::pick(L"Auto-hide the panel", L"Автоскрытие панели"));
            chips(Choice, ChAutoHide, {1, 2, 1});
        } else if (tab == 1) {
            if (values_.screens > 1) { // a switch per monitor (owner, 12.11.2026); the layout of the bar is the same on all of them
                toggle(ToggleScreen);
                toggle(ToggleTray);
                Ctl hint{Hint};
                hint.text = values_.trayHere ? tr::pick(L"The tray icons live here, so this panel stays. To move them, switch them on for another screen.",
                                                        L"Здесь живут значки программ, поэтому панель остаётся. Чтобы перенести их, включите их на другом экране.")
                            : !values_.screenShown ? tr::pick(L"Off: this screen stays clear. Other settings are shared by all screens.",
                                                              L"Выключено — экран остаётся чистым. Остальное общее для всех экранов.")
                                                   : tr::pick(L"Tray icons live on one screen only and move after Done. Other settings are shared.",
                                                              L"Значки программ — только на одном экране, переедут после «Готово». Остальное общее.");
                hint.box = {pad, y - D(2), w - pad, y + D(32)};
                out.push_back(hint);
                y += D(40);
            }
            caption(tr::pick(L"Side of the screen", L"Сторона экрана"));
            chips(Choice, ChEdge, {1, 1, 1, 1});
            Ctl hint{Hint};
            hint.text = tr::pick(L"Drag the elements along the bar. Logo: click = picture or name, drag = place.",
                                 L"Тяните элементы по панели. Логотип: клик — картинка или имя, тяните — место.");
            hint.box = {pad, y, w - pad, y + D(36)};
            out.push_back(hint);
            y += D(42);
            caption(tr::pick(L"Elements on the bar: click to show or hide", L"Элементы панели: нажмите, чтобы показать или скрыть"));
            {
                int gap = D(8), each = (inner - gap) / 2;
                for (int i = 0; i < PartCount; ++i) {
                    Ctl c{Part, i};
                    int col = i % 2, row = i / 2;
                    c.box = {pad + col * (each + gap), y + row * D(38), pad + col * (each + gap) + each, y + row * D(38) + D(30)};
                    out.push_back(c);
                }
                y += D(38) * ((PartCount + 1) / 2) + D(6);
            }
            if (values_.chipWidget >= 0) {
                caption(tr::pick(L"Colour: ", L"Цвет: ") + widgetShortName(values_.chipWidget));
                chips(Choice, ChWidgetColor, {1, 1, 1});
            } else if (values_.selected == TitlePart) {
                caption(tr::pick(L"Window title: width and colour", L"Заголовок окна: ширина и цвет"));
                slider(SlTitleWidth);
                chips(Choice, ChTitleColor, {1, 1, 1});
            } else if (values_.selected == ClockPart) {
                caption(tr::pick(L"Clock: time format and colour", L"Часы: формат времени и цвет"));
                toggle(OptClock12);
                chips(Choice, ChClockColor, {1, 1, 1});
            }
            caption(tr::pick(L"Where a shorter panel sits", L"Где стоит короткая панель"));
            chips(Choice, ChPlace, {1, 1, 1});
        } else if (tab == 3) {
            caption(tr::pick(L"Widgets beside the tray icons: switch on what you want", L"Виджеты рядом со значками: включите нужные"));
            { // the order is set on the bar
                Ctl hint{Hint};
                hint.text = tr::pick(L"The order: drag them inside the Tray icons frame on the bar.", L"Порядок: тяните их внутри рамки «Значки» на панели.");
                hint.box = {pad, y, w - pad, y + D(20)};
                out.push_back(hint);
                y += D(28);
            }
            for (int id : {OptWidgetLayout, OptWidgetNetwork, OptWidgetSpeed, OptWidgetSound, OptWidgetBattery, OptWidgetQuick, OptWidgetSystem})
                toggle(id);
            y += D(8);
            caption(tr::pick(L"Tools", L"Инструменты"));
            toggle(OptAgents);
            toggle(OptShelf);
        } else {
            caption(tr::pick(L"Desktops", L"Рабочие столы"));
            slider(SlDesktops);
            toggle(OptWheel);
            y += D(8);
            caption(tr::pick(L"Windows on the panel", L"Окна на панели"));
            toggle(OptGroup);
            toggle(OptAllSpaces);
            toggle(OptPreview);
            toggle(OptMiddleClose);
            toggle(OptDesktopButton);
            y += D(8);
            caption(tr::pick(L"Tray icons and clock", L"Значки и часы"));
            toggle(OptTrayCollapse);
            toggle(OptClockSeconds);
            toggle(OptClockDate);
        }
        y += D(4);
        {   // what Done does: everything shows live, two settings wait for Done (panel_edit.hpp, applyEditOptions)
            Ctl note{Hint};
            note.text = tr::pick(L"Changes show on the panel at once and are saved by Done. Hiding, the tray drawer and the widgets start after Done.",
                                 L"Изменения сразу видны на панели, сохраняет их «Готово». Автоскрытие, ящик значков и виджеты заработают после «Готово».");
            int top = bottom ? bottom - pad - D(34) - D(46) : y;
            note.box = {pad, top, w - pad, top + D(36)};
            out.push_back(note);
            y = top + D(46);
        }
        {
            int gap = D(8), each = (inner - 2 * gap) / 3;
            Role kinds[3] = {BtnReset, BtnCancel, BtnDone};
            for (int i = 0; i < 3; ++i) {
                Ctl c{kinds[i]};
                c.box = {pad + i * (each + gap), y, pad + i * (each + gap) + each, y + D(34)};
                out.push_back(c);
            }
            y += D(34);
        }
        return y + pad;
    }
    void build() {
        std::vector<Ctl> scratch;
        int tallest = 0;
        int picked = values_.selected, pickedChip = values_.chipWidget;
        for (int tab = 0; tab < 4; ++tab)
            for (int part : {-1, ClockPart, TitlePart, 100}) { // the Parts tab is taller while a part (or a tray widget: 100) with settings is picked
                if (tab != 1 && part != -1) continue;
                values_.selected = part == 100 ? -1 : part;
                values_.chipWidget = part == 100 ? 0 : -1;
                scratch.clear();
                tallest = std::max(tallest, layout(tab, scratch, 0));
            }
        values_.selected = picked;
        values_.chipWidget = pickedChip;
        height_ = tallest;
        place();
        relayout();
    }
    void relayout() {
        ctls_.clear();
        layout(tab_, ctls_, height_);
        int pad = D(16);
        titleBox_ = {pad, pad, width() - pad, pad + D(24)};
        hover_ = down_ = drag_ = -1;
    }
    void place() {
        int w = width(), height = height_;
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(MonitorFromRect(&bar_, MONITOR_DEFAULTTONEAREST), &mi);
        // a fixed distance from the edge the bar lives on, as far as the thickest bar with the widest margin reaches
        int reach = D(90 + 2 * 24 + 12);
        int cx = (bar_.left + bar_.right) / 2, cy = (bar_.top + bar_.bottom) / 2;
        int x = cx - w / 2, top = cy - height / 2;
        switch (side_) {
            case TipSide::Below: top = mi.rcMonitor.top + reach; break;
            case TipSide::Above: top = mi.rcMonitor.bottom - reach - height; break;
            case TipSide::Right: x = mi.rcMonitor.left + reach; break;
            case TipSide::Left: x = mi.rcMonitor.right - reach - w; break;
        }
        int m = D(8);
        x = std::clamp(x, (int)mi.rcWork.left + m, std::max((int)mi.rcWork.left + m, (int)mi.rcWork.right - w - m));
        top = std::clamp(top, (int)mi.rcWork.top + m, std::max((int)mi.rcWork.top + m, (int)mi.rcWork.bottom - height - m));
        rest_ = {x, top, x + w, top + height};
    }
    // ---- values ----
    // Corners have five steps (owner, 5.11.2026). A radius above half the bar thickness changes nothing (the bar is a
    // capsule already), so the steps are quarters of that half: square, 1/4, 1/2, 3/4, capsule (stored as 100, which
    // stays a capsule when the panel gets thicker).
    static int radiusFor(const Values& v, int step) {
        if (step <= 0) return 0;
        if (step >= 4) return 100;
        return std::max(1, (v.height * step + 4) / 8);
    }
    static int radiusStep(const Values& v) {
        if (v.radius <= 0) return 0;
        if (v.radius * 2 >= v.height) return 4;
        int best = 1;
        for (int k = 2; k <= 3; ++k)
            if (std::abs(radiusFor(v, k) - v.radius) < std::abs(radiusFor(v, best) - v.radius)) best = k;
        return best;
    }
    float sliderValue(int id) const {
        const auto& v = values_;
        switch (id) {
            case SlHeight: return (v.height - 28) / 62.f;
            case SlLength: return (v.percent - 30) / 70.f;
            case SlRadius: return radiusStep(v) / 4.f;
            case SlOpacity: return (v.option[OptOpacity] - 40) / 60.f;
            case SlMargin: return v.option[OptMargin] / 24.f;
            case SlTitleWidth: return (v.option[OptTitleWidth] - 120) / 280.f;
            case SlWallpaperDim: return v.option[OptWallpaperDim] / 90.f;
            default: return (v.option[OptDesktops] - 1) / 8.f;
        }
    }
    std::wstring valueText(int id) const {
        const auto& v = values_;
        switch (id) {
            case SlHeight: return std::to_wstring(v.height) + L" px";
            case SlLength: return v.content ? tr::pick(L"Fits the content", L"По содержимому") : v.percent >= 100 ? tr::pick(L"Whole edge", L"Весь край") : std::to_wstring(v.percent) + L" %";
            case SlRadius:
                switch (radiusStep(v)) {
                    case 0: return tr::pick(L"Square", L"Прямые");
                    case 1: return tr::pick(L"Minimal", L"Минимальное");
                    case 2: return tr::pick(L"Standard", L"Стандартное");
                    case 3: return tr::pick(L"Round", L"Круглое");
                    default: return tr::pick(L"Capsule", L"Капсула");
                }
            case SlOpacity: return v.option[OptOpacity] >= 100 ? tr::pick(L"Solid", L"Сплошная") : std::to_wstring(v.option[OptOpacity]) + L" %";
            case SlMargin: return v.option[OptMargin] <= 0 ? tr::pick(L"At the edge", L"Вплотную") : std::to_wstring(v.option[OptMargin]) + L" px";
            case SlTitleWidth: return std::to_wstring(v.option[OptTitleWidth]) + L" px";
            case SlWallpaperDim: return std::to_wstring(v.option[OptWallpaperDim]) + L" %";
            default: return std::to_wstring(v.option[OptDesktops]);
        }
    }
    static std::wstring sliderName(int id) {
        switch (id) {
            case SlHeight: return tr::pick(L"Panel height", L"Высота панели");
            case SlLength: return tr::pick(L"Panel width", L"Ширина панели");
            case SlRadius: return tr::pick(L"Corner radius", L"Скругление углов");
            case SlOpacity: return tr::pick(L"Opacity", L"Прозрачность");
            case SlMargin: return tr::pick(L"Distance from edge", L"Отступ от края");
            case SlTitleWidth: return tr::pick(L"Width", L"Ширина");
            case SlWallpaperDim: return tr::pick(L"Wallpaper dim", L"Затемнение обоев");
            default: return tr::pick(L"How many desktops", L"Сколько рабочих столов");
        }
    }
    static std::wstring widgetShortName(int k) {
        static const wchar_t* ru[7] = {L"Раскладка", L"Сеть", L"Скорость сети", L"Звук", L"Батарея", L"Быстрые настройки", L"Нагрузка"};
        static const wchar_t* en[7] = {L"Keyboard layout", L"Network", L"Network speed", L"Sound", L"Battery", L"Quick settings", L"System load"};
        return tr::pick(en[std::clamp(k, 0, 6)], ru[std::clamp(k, 0, 6)]);
    }
    static std::wstring toggleName(int id) {
        switch (id) {
            case ToggleContent: return tr::pick(L"Fit content width", L"По ширине содержимого");
            case ToggleScreen: return tr::pick(L"Show the panel on this screen", L"Показывать панель на этом экране");
            case ToggleTray: return tr::pick(L"Tray icons on this screen", L"Значки программ на этом экране");
            case OptIslands: return tr::pick(L"Floating islands", L"Раздельные островки");
            case OptWheel: return tr::pick(L"Wheel over the panel switches desktops", L"Колесо над панелью листает столы");
            case OptGroup: return tr::pick(L"Windows of one program share a button", L"Окна одной программы — одной кнопкой");
            case OptAllSpaces: return tr::pick(L"Windows of every desktop", L"Окна со всех рабочих столов");
            case OptPreview: return tr::pick(L"Window thumbnail on hover", L"Миниатюра окна при наведении");
            case OptMiddleClose: return tr::pick(L"The middle mouse button closes a window", L"Средняя кнопка мыши закрывает окно");
            case OptDesktopButton: return tr::pick(L"Show desktop button in the corner", L"Кнопка «Показать рабочий стол» в углу");
            case OptAgents: return tr::pick(L"AI agents: what your assistants are doing", L"ИИ-агенты: чем заняты ваши помощники");
            case OptShelf: return tr::pick(L"File shelf: an icon on the panel", L"Полка для файлов: значок на панели");
            case OptTrayCollapse: return tr::pick(L"Tray icons in a drawer", L"Прятать значки в ящик");
            case OptClock12: return tr::pick(L"12-hour time (AM / PM)", L"12-часовое время (AM / PM)");
            case OptWidgetLayout: return tr::pick(L"Keyboard layout (EN / RU)", L"Раскладка клавиатуры (EN / RU)");
            case OptWidgetNetwork: return tr::pick(L"Network (Wi-Fi / Ethernet)", L"Сеть (Wi-Fi / Ethernet)");
            case OptWidgetSpeed: return tr::pick(L"Network speed (down / up)", L"Скорость сети (загрузка / отдача)");
            case OptWidgetSound: return tr::pick(L"Sound volume", L"Громкость звука");
            case OptWidgetBattery: return tr::pick(L"Battery", L"Батарея");
            case OptWidgetQuick: return tr::pick(L"Quick settings", L"Быстрые настройки");
            case OptWidgetSystem: return tr::pick(L"System load (CPU, memory, GPU)", L"Нагрузка (процессор, память, GPU)");
            case OptClockSeconds: return tr::pick(L"Seconds on the clock", L"Секунды в часах");
            default: return tr::pick(L"Date under the clock", L"Дата под часами");
        }
    }
    bool toggleOn(int id) const {
        if (id == ToggleScreen) return values_.screenShown;
        if (id == ToggleTray) return values_.trayHere;
        return id == ToggleContent ? values_.content : values_.option[id] != 0;
    }
    std::wstring choiceName(const Ctl& c) const {
        static const wchar_t* edgesEn[4] = {L"Top", L"Bottom", L"Left", L"Right"};
        static const wchar_t* edgesRu[4] = {L"Сверху", L"Снизу", L"Слева", L"Справа"};
        if (c.group == ChEdge) return tr::pick(edgesEn[c.index], edgesRu[c.index]);
        if (c.group == ChTitleColor || c.group == ChClockColor || c.group == ChWidgetColor) return c.index == 0 ? tr::pick(L"Normal", L"Обычный") : c.index == 1 ? tr::pick(L"Accent", L"Акцент") : tr::pick(L"Muted", L"Приглушённый");
        if (c.group == ChTheme) return c.index == 0 ? tr::pick(L"‹ Previous", L"‹ Предыдущая") : tr::pick(L"Next ›", L"Следующая ›");
        if (c.group == ChWallpaper) return c.index == 0 ? tr::pick(L"Off", L"Выкл") : c.index == 1 ? tr::pick(L"Desktop", L"Стол") : tr::pick(L"File…", L"Файл…");
        if (c.group == ChPlace) return c.index == 0 ? tr::pick(L"Start", L"Начало") : c.index == 1 ? tr::pick(L"Middle", L"Центр") : tr::pick(L"End", L"Конец");
        return c.index == 0 ? tr::pick(L"Disabled", L"Выключено") : c.index == 1 ? tr::pick(L"When window maximized", L"При развёрнутом окне") : tr::pick(L"Always", L"Всегда");
    }
    bool choiceOn(const Ctl& c) const {
        if (c.group == ChEdge) return values_.edge == c.index;
        if (c.group == ChTheme) return false;
        if (c.group == ChWallpaper) return values_.wallpaperMode == c.index;
        if (c.group == ChTitleColor) return values_.option[OptTitleColor] == c.index;
        if (c.group == ChClockColor) return values_.option[OptClockColor] == c.index;
        if (c.group == ChWidgetColor) return values_.chipWidget >= 0 && values_.option[OptWidgetColorFirst + values_.chipWidget] == c.index;
        if (c.group == ChPlace) return values_.align == c.index;
        return values_.option[OptAutoHide] == c.index;
    }
    int ctlAt(POINT p) const {
        for (int i = (int)ctls_.size() - 1; i >= 0; --i)
            if (ctls_[i].kind != Caption && ctls_[i].kind != Hint && PtInRect(&ctls_[i].box, p)) return i;
        return -1;
    }
    bool enabled(const Ctl& c) const {
        if (c.kind == Slider && c.index == SlLength) return !values_.content;
        if (c.kind == Slider && c.index == SlWallpaperDim) return values_.wallpaperMode != 0;
        if (c.kind == Toggle && c.index == ToggleScreen) return !values_.screenLocked;
        if (c.kind == Toggle && c.index == ToggleTray) return !values_.trayLocked;
        if (c.kind == Choice && c.group == ChPlace) return values_.content || values_.percent < 100;
        return true;
    }
    // ---- drawing ----
    void chip(Canvas& c, const Ctl& t, const std::wstring& label, bool selected, bool on) {
        float lit = on ? 1.f : alpha::TextDim;
        auto box = render::rect(t.box);
        c.fill(box, radius::Button, selected ? c.accent(.20f * lit) : c.fg((.06f + alpha::Hover * t.hot) * lit));
        c.stroke(box, radius::Button, selected ? c.accent(.75f * lit) : c.fg(.14f * lit));
        c.text(label, t.box, font::Caption, selected ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
               selected ? c.fg(lit) : c.fg(.62f * lit), DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    void paint() {
        RECT client{};
        GetClientRect(window_, &client);
        auto context = target_.begin(*device_, window_);
        if (!context) return;
        Canvas c{context, device_->write, style_};
        context->Clear(render::color(style_.bg));
        c.text(tr::pick(L"Edit the panel", L"Редактор панели"), titleBox_, font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg());
        for (int i = 0; i < (int)ctls_.size(); ++i) {
            auto& t = ctls_[i];
            bool on = enabled(t);
            switch (t.kind) {
                case Caption:
                    c.text(t.text, t.box, font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.7f));
                    break;
                case Hint:
                    c.paragraph(t.text, t.box, font::Caption, c.fg(.55f));
                    break;
                case Slider: {
                    float opacity = on ? 1.f : alpha::TextDim;
                    c.text(sliderName(t.index), t.label, font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.9f * opacity));
                    c.text(valueText(t.index), t.value, font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.accent(opacity), DWRITE_TEXT_ALIGNMENT_TRAILING);
                    SliderState state = t.slider;
                    state.disabled = !on;
                    // the track is thin; the thumb is drawn on the same line
                    slider(c, render::rect(t.track), std::clamp(sliderValue(t.index), 0.f, 1.f), state);
                    break;
                }
                case Toggle: {
                    c.text(toggleName(t.index), t.label, font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.9f * (on ? 1.f : alpha::TextDim)));
                    State state;
                    state.hot = on ? t.hot : 0.f;
                    state.pressed = t.pressed;
                    state.disabled = !on;
                    toggle(c, render::rect(t.track), toggleOn(t.index), state);
                    break;
                }
                case Choice: chip(c, t, choiceName(t), choiceOn(t), on); break;
                case Part: chip(c, t, values_.parts[t.index], !(values_.hidden & (1u << t.index)), on); break;
                case Tab: {
                    static const wchar_t* en[4] = {L"Style", L"Elements", L"Behavior", L"Widgets"};
                    static const wchar_t* ru[4] = {L"Стиль", L"Элементы", L"Поведение", L"Виджеты"};
                    chip(c, t, tr::pick(en[t.index], ru[t.index]), tab_ == t.index, true);
                    break;
                }
                default: {
                    State state;
                    state.hot = t.hot;
                    state.pressed = t.pressed;
                    state.disabled = !on;
                    std::wstring label = t.kind == BtnReset ? tr::pick(L"Reset", L"Сброс")
                                         : t.kind == BtnCancel ? tr::pick(L"Cancel", L"Отмена") : tr::pick(L"Done", L"Готово");
                    button(c, render::rect(t.box), label, t.kind == BtnDone ? Kind::Primary : Kind::Normal, state);
                    break;
                }
            }
        }
        target_.end();
    }
    void step() {
        double now = vsync::nowMs();
        float dt = (float)std::min((now - last_) / 1000.0, .05);
        last_ = now;
        bool reduced = reducedMotion(), moving = motion::popupStep(open_, want_, dt, reduced);
        for (int i = 0; i < (int)ctls_.size(); ++i) {
            auto& t = ctls_[i];
            bool over = hover_ == i && enabled(t), held = down_ == i && enabled(t);
            moving |= approach(t.hot, over ? 1.f : 0.f, dt, time::Hover);
            moving |= approach(t.pressed, held ? 1.f : 0.f, dt, time::Press);
            if (t.kind == Slider) moving |= t.slider.animate(dt, over || drag_ == i, drag_ == i);
        }
        float eased = motion::ease(open_);
        SetLayeredWindowAttributes(window_, 0, (BYTE)(255 * eased), LWA_ALPHA);
        SetWindowPos(window_, nullptr, rest_.left, rest_.top + offsetFor(open_), 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        InvalidateRect(window_, nullptr, FALSE);
        if (!want_ && open_ <= 0.f) {
            visible_ = false;
            ShowWindow(window_, SW_HIDE);
            frames_.enable(false);
            return;
        }
        if (!moving) frames_.enable(false);
    }
    // ---- input ----
    void setOption(int which, int value, bool first) {
        if (values_.option[which] == value) { dragFirst_ = first; return; }
        values_.option[which] = value;
        if (actions_.option) actions_.option(which, value, first); else dragFirst_ = first;
    }
    void sliderTo(int index, LONG x) {
        auto& t = ctls_[index];
        float v = std::clamp((float)(x - t.track.left) / std::max(1L, t.track.right - t.track.left), 0.f, 1.f);
        bool first = dragFirst_;
        dragFirst_ = false;
        switch (t.index) {
            case SlHeight: {
                int value = 28 + (int)(v * 62.f + .5f);
                if (value != values_.height) { values_.height = value; if (actions_.height) actions_.height(value, first); else dragFirst_ = first; }
                else dragFirst_ = first;
                break;
            }
            case SlLength: {
                int value = 30 + (int)(v * 70.f + .5f);
                if (value != values_.percent) { values_.percent = value; if (actions_.length) actions_.length(false, value, first); else dragFirst_ = first; }
                else dragFirst_ = first;
                break;
            }
            case SlRadius: {
                int value = radiusFor(values_, (int)(v * 4.f + .5f));
                if (value != values_.radius) { values_.radius = value; if (actions_.radius) actions_.radius(value, first); else dragFirst_ = first; }
                else dragFirst_ = first;
                break;
            }
            case SlOpacity: setOption(OptOpacity, 40 + (int)(v * 60.f + .5f), first); break;
            case SlMargin: setOption(OptMargin, (int)(v * 24.f + .5f), first); break;
            case SlTitleWidth: setOption(OptTitleWidth, 120 + 10 * (int)(v * 28.f + .5f), first); break;
            case SlWallpaperDim: setOption(OptWallpaperDim, (int)(v * 90.f + .5f), first); break;
            default: setOption(OptDesktops, 1 + (int)(v * 8.f + .5f), first); break;
        }
        wake();
    }
    void click(int index) {
        auto& t = ctls_[index];
        if (!enabled(t)) return;
        switch (t.kind) {
            case Tab:
                if (tab_ != t.index) { tab_ = t.index; relayout(); InvalidateRect(window_, nullptr, FALSE); }
                break;
            case Toggle:
                if (t.index == ToggleContent) {
                    values_.content = !values_.content;
                    if (actions_.length) actions_.length(values_.content, values_.percent, true);
                } else if (t.index == ToggleScreen) {
                    values_.screenShown = !values_.screenShown;
                    if (actions_.screen) actions_.screen(values_.screenShown);
                    relayout(); // the hint under the screen switches says something else now
                } else if (t.index == ToggleTray) {
                    values_.trayHere = true;
                    if (actions_.trayHere) actions_.trayHere();
                    relayout();
                } else setOption(t.index, values_.option[t.index] ? 0 : 1, true);
                break;
            case Choice:
                if (t.group == ChEdge) { if (actions_.edge) actions_.edge(t.index); }
                else if (t.group == ChTheme) { if (actions_.theme) actions_.theme(t.index == 0 ? -1 : 1); }
                else if (t.group == ChWallpaper) { if (actions_.wallpaper) actions_.wallpaper(t.index); }
                else if (t.group == ChPlace) { if (actions_.align) actions_.align(t.index); }
                else if (t.group == ChTitleColor) setOption(OptTitleColor, t.index, true);
                else if (t.group == ChClockColor) setOption(OptClockColor, t.index, true);
                else if (t.group == ChWidgetColor) { if (values_.chipWidget >= 0) setOption(OptWidgetColorFirst + values_.chipWidget, t.index, true); }
                else setOption(OptAutoHide, t.index, true);
                break;
            case Part:
                if (actions_.togglePart) actions_.togglePart(t.index);
                break;
            case BtnReset: if (actions_.reset) actions_.reset(); break;
            case BtnCancel: if (actions_.cancel) actions_.cancel(); break;
            case BtnDone: if (actions_.done) actions_.done(); break;
            default: break;
        }
        wake();
    }
    static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
        auto* self = (PanelEditorCard*)GetWindowLongPtrW(w, GWLP_USERDATA);
        if (!self) return DefWindowProcW(w, m, a, b);
        switch (m) {
            case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
            case WM_ERASEBKGND: return 1;
            case WM_PAINT: {
                PAINTSTRUCT ps;
                BeginPaint(w, &ps);
                self->paint();
                EndPaint(w, &ps);
                return 0;
            }
            case WM_TIMER:
                if (a == AnimTimer) {
                    self->frames_.ack();
                    self->step();
                }
                return 0;
            case WM_MOUSEMOVE: {
                POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
                if (self->drag_ >= 0) {
                    self->sliderTo(self->drag_, p.x);
                    return 0;
                }
                int index = self->ctlAt(p);
                if (index != self->hover_) {
                    self->hover_ = index;
                    self->wake();
                }
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
                TrackMouseEvent(&track);
                return 0;
            }
            case WM_MOUSELEAVE:
                if (self->drag_ < 0) { self->hover_ = -1; self->wake(); }
                return 0;
            case WM_LBUTTONDOWN: {
                POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
                int index = self->ctlAt(p);
                self->down_ = index;
                if (index >= 0 && self->ctls_[index].kind == Slider && self->enabled(self->ctls_[index])) {
                    self->drag_ = index;
                    self->dragFirst_ = true;
                    SetCapture(w);
                    self->sliderTo(index, p.x);
                }
                self->wake();
                return 0;
            }
            case WM_LBUTTONUP: {
                POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
                int down = self->down_;
                self->down_ = -1;
                if (self->drag_ >= 0) {
                    self->drag_ = -1;
                    if (GetCapture() == w) ReleaseCapture();
                    self->wake();
                    return 0;
                }
                if (down >= 0 && self->ctlAt(p) == down) self->click(down);
                self->wake();
                return 0;
            }
            case WM_CAPTURECHANGED:
                self->drag_ = -1;
                self->down_ = -1;
                return 0;
        }
        return DefWindowProcW(w, m, a, b);
    }
};
} // namespace ui
