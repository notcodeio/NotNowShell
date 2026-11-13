#include "common.hpp"
#include "render.hpp"
#include "search.hpp"
#include "history.hpp"
#include "store_apps.hpp"
#include "strings.hpp"
#include "glyphs.hpp"
#include "ui_menu.hpp"
#include "ui_notice.hpp"
#include "ui_tooltip.hpp"
#include "vsync.hpp"
#include "ui_settings_page.hpp"
#include "ui_tiling_feedback.hpp"
#include "ui_tiling_frame.hpp"
#include "ui_tiling_groups.hpp"
#include "tiling_memory_options.hpp"
#include "file_index_client.hpp"
#include "launcher_query.hpp"
#include "winsettings_pages.hpp"
#include "launcher_smart.hpp"
#include "glass.hpp"
#include "text_field.hpp"
#include "night_light.hpp"
#include <atomic>
#include <cmath>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <shobjidl.h>
MODULE_ABI_EXPORT
struct App {
    std::wstring name, target;
    unsigned uses = 0;
    ULONGLONG last = 0;
    std::wstring folded;
    int category = 0;
    bool game = false; // Steam/Epic shortcut, set by the scanner
    std::wstring alias, aliasFolded; // the same name in the other UI language (launcher actions only)
    bool custom = false; // an [applications] entry: the user may remove it from the launcher
    bool pinned = false; // [launcher] pinned: listed first while nothing is typed
    bool hidden = false; // [launcher] hidden: left out of the list, still found by search (to show it again)
    bool file = false, dir = false; // a hit from the file index (target = full path)
    int special = 0; // 1: calculator / unit / percentage / date / emoji result (target = text to copy), 2: web search (target = URL), 4: save a note (target = its text), 5: open the notes file, 6: an emoji (target = the glyph to copy, drawn in the round icon)
    std::wstring detail; // second line instead of the kind (file hits: the folder)
};
// Built-in tabs and the user's own (`[launcher] tabs=`, members in `[launcherTabs]`).
enum Category { CatAll, CatApps, CatGames, CatFiles, CatCustom };
static Host host;
static HWND window, edit;
static WNDPROC oldEdit;
// [appearance] glass=1 (experimental): a translucent window over a blurred backdrop. A native EDIT cannot sit on a
// composition-only window, so then the search box is `field`, drawn and edited by the launcher itself (`edit` stays null).
static bool glassOn = false;
static textfield::Field field;
static glass::Flyout flyout;
static float glassOpacity = 1.f, fieldScroll = 0.f;
static bool fieldDragging = false, fieldVisible = true;
static ULONGLONG fieldInput = 0, fieldClickAt = 0;
static POINT fieldClickPoint{};
static wchar_t pendingHigh = 0; // first half of a surrogate pair typed as two WM_CHAR
static constexpr UINT_PTR CaretTimer = 9;
static std::wstring queryText() { return glassOn ? field.text : title(edit); }
static bool queryEmpty() { return glassOn ? field.text.empty() : GetWindowTextLengthW(edit) == 0; }
static void setQuery(const std::wstring& text, bool select = false) {
    if (glassOn) {
        field.setText(text);
        if (select) field.selectAll();
        fieldScroll = 0;
        fieldInput = GetTickCount64();
        return;
    }
    SetWindowTextW(edit, text.c_str());
    if (select) SendMessageW(edit, EM_SETSEL, 0, -1);
}
static void focusQuery() { SetFocus(glassOn ? window : edit); }
static void showQuery(bool visible) {
    if (glassOn) fieldVisible = visible;
    else ShowWindow(edit, visible ? SW_SHOW : SW_HIDE);
}
static Theme theme;
static bool clarityLook = false; // palette=clarity: solid accent selection bar (themeChanged)
// After every theme.init: the list draws with the kit radii before any ui::Style of this module exists.
static void themeChanged(const wchar_t* config) {
    ui::follow(config);
    clarityLook = ui::clarity(config);
    if (window) { // the launcher lives for the whole session: its corners follow `cornerRadius` on every reload, not only when created
        DWORD corner = ui::radius::windowCorners();
        DwmSetWindowAttribute(window, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof(corner));
    }
}
static std::vector<App> apps;
static std::vector<size_t> results; // index into apps, then (>= apps.size()) into hits
static std::vector<App> hits; // file index results for hitsQuery
static std::vector<App> specials; // calculator, unit conversion and web search rows (listed first)
static bool calculatorOn = true;
static std::wstring webPattern = L"https://www.google.com/search?q=%s";
static std::wstring hitsQuery;
static int maxResults = 9, dpi = 96;
static render::Device device;
static ui::TilingNotice fallbackNotice{L"NotNow.LauncherTilingNotice"};
static ui::TilingFrame fallbackFrame{L"NotNow.LauncherTilingFrame"};
static ui::TilingGroups fallbackGroups{L"NotNow.LauncherGroupTabs"};
static render::HwndTarget target;
static std::wstring fontFace = L"Segoe UI";
static std::wstring monoFont = L"Cascadia Mono"; // [appearance] monoFont: the hotkey badge
static preferences::Page settingsPage;
static int launcherOpacity = 100;
// [launcher] iconShape=original|round|square|custom, iconRadius=0..50 (% of the icon size, custom only): corner radius as a fraction of the
// icon edge, -1 = the icon as it is.
static float iconCorner = -1.f;
static void loadIconShape() {
    auto shape = ini(host.config, L"launcher", L"iconShape", L"original");
    iconCorner = shape == L"round" ? .5f : shape == L"square" ? 0.f : shape == L"custom" ? number(host.config, L"launcher", L"iconRadius", 25, 0, 50) / 100.f : -1.f;
}
static void openSettings(int group = -1);
// Quick settings, notification centre and the window overview are their own processes; a second launch closes the flyout.
// `kind`: the panel element the flyout hangs on (a hotkey opens it where a click on that element would).
static void openFlyout(const wchar_t* exe, const wchar_t* option, FlyoutKind kind = (FlyoutKind)0) {
    auto arguments = std::wstring(option) + (*option ? L" " : L"") + L"--config \"" + host.config + L"\"";
    POINT anchor{};
    if (kind && flyoutAnchor(kind, anchor)) arguments += L" --anchor " + std::to_wstring(anchor.x) + L" " + std::to_wstring(anchor.y);
    run(window, exe, arguments.c_str());
}
// The clipboard history watcher (NotNowClip.exe --watch) runs while the core does; it ends with the core. One copy per user.
static void startClipboardWatcher() {
    if (!GetPrivateProfileIntW(L"clipboard", L"enabled", 0, host.config)) return;
    if (FindWindowExW(HWND_MESSAGE, nullptr, L"NotNow.ClipWatch", nullptr)) return;
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring directory = path;
    directory.resize(directory.find_last_of(L"\\/"));
    auto exe = directory + L"\\NotNowClip.exe";
    auto line = L"\"" + exe + L"\" --watch --parent " + std::to_wstring(GetCurrentProcessId()) + L" --config \"" + host.config + L"\"";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, directory.c_str(), &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}
// The Alt+Tab strip (NotNowOverview.exe --switch --standby) waits hidden so the chord shows it at once; it ends with the core.
static void startSwitcher() {
    if (FindWindowW(L"NotNow.Switcher", nullptr)) return;
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring directory = path;
    directory.resize(directory.find_last_of(L"\\/"));
    auto exe = directory + L"\\NotNowOverview.exe";
    auto line = L"\"" + exe + L"\" --switch --standby --parent " + std::to_wstring(GetCurrentProcessId()) + L" --config \"" + host.config + L"\"";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, directory.c_str(), &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}
// [quick] nightLight / nightTemperature / colorFilter: the helper that keeps the colour effect (warmth, grey, invert) is started
// at start and after a reload (it also re-applies itself after a display change) and closed when the light and the filter are off.
static void applyNightLight() {
    bool on = nightlight::wanted(host.config).any();
    static bool applied = false;
    if (!on && !applied) return; // never touch a screen that was not warmed by us
    applied = on;
    nightlight::apply(host.config, on);
}
static void appMenu(size_t index, POINT at);
// "Uninstall X" / "Удалить X" shortcuts that installers drop into the Start menu.
static bool uninstaller(const std::wstring& name) {
    auto lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), towlower);
    for (auto prefix : {L"uninstall", L"удалить", L"удаление", L"деинсталл"})
        if (lower.rfind(prefix, 0) == 0) return true;
    return lower.find(L" uninstall") != std::wstring::npos || lower.find(L"uninstaller") != std::wstring::npos;
}
// `[launcher] pinned=` and `hidden=` hold launch targets separated by '|' (a character no path or command contains).
static std::vector<std::wstring> targetList(const wchar_t* key) {
    std::vector<std::wstring> list;
    auto text = ini(host.config, L"launcher", key, L"");
    for (size_t p = 0; p < text.size();) {
        auto e = text.find(L'|', p);
        auto item = text.substr(p, e == std::wstring::npos ? e : e - p);
        if (!item.empty()) list.push_back(item);
        if (e == std::wstring::npos) break;
        p = e + 1;
    }
    return list;
}
static bool storeTargetList(const wchar_t* key, const std::vector<std::wstring>& list) {
    std::wstring text;
    for (auto& item : list) text += (text.empty() ? L"" : L"|") + item;
    return writeConfigValue(host.config, L"launcher", key, text.empty() ? nullptr : text.c_str());
}
// Launcher geometry (physical pixels): search header, result rows, key hints footer.
static int headerHeight() { return MulDiv(64, dpi, 96); }
static int tabsHeight() { return MulDiv(44, dpi, 96); }
static int listTop() { return headerHeight() + tabsHeight(); }
static int footerHeight() { return MulDiv(40, dpi, 96); }
// The element under the held button (ui::press rule): a tab t, a result 1000 + i, the footer buttons below. The launcher acts on release.
static ui::Press press;
constexpr int PressResult = 1000, PressPlus = 900, PressGear = 901, PressPower = 902, PressTerminal = 903;
// Power button in the footer, right end; the hints text stops before it.
static float powerHot = 0;
static bool powerOver = false, menuOpen = false;
static RECT powerRect(const RECT& client) {
    int side = MulDiv(28, dpi, 96), right = client.right - MulDiv(16, dpi, 96);
    int top = client.bottom - footerHeight() + (footerHeight() - side) / 2;
    return RECT{right - side, top, right, top + side};
}
// Gear button left of the power button: NotNow Shell settings and Windows settings in one place.
static float gearHot = 0;
static bool gearOver = false;
static RECT gearRect(const RECT& client) {
    auto power = powerRect(client);
    int gap = MulDiv(6, dpi, 96);
    return RECT{power.left - gap - (power.right - power.left), power.top, power.left - gap, power.bottom};
}
// Terminal button left of the gear: a click (or Ctrl+Shift+T) opens the terminal, its right-click menu also runs it as administrator.
static float terminalHot = 0;
static bool terminalOver = false, terminalMenuOpen = false;
static RECT terminalRect(const RECT& client) {
    auto gear = gearRect(client);
    int gap = MulDiv(6, dpi, 96);
    return RECT{gear.left - gap - (gear.right - gear.left), gear.top, gear.left - gap, gear.bottom};
}
// Plus button left of the terminal: a new tab, named in place.
static float plusHot = 0;
static bool plusOver = false;
static RECT plusRect(const RECT& client) {
    auto terminal = terminalRect(client);
    int gap = MulDiv(6, dpi, 96);
    return RECT{terminal.left - gap - (terminal.right - terminal.left), terminal.top, terminal.left - gap, terminal.bottom};
}
// The names of the four footer buttons on hover (an icon alone does not say what it does): footerHint in launcher_proc.hpp.
static ui::Tooltip footerTip;
static int footerTipOn = -1; // which button the card names, -1 none
static int tab = 0; // index into tabs
struct TabDef {
    int kind = CatAll;        // Category; CatCustom: the user's own tab
    std::wstring label;       // shown name (custom: also its key in [launcherTabs])
    std::vector<std::wstring> members; // custom tab: launch targets
};
static std::vector<TabDef> tabs;
static int tabKind() { return tabs.empty() ? (int)CatAll : tabs[std::min<size_t>(tab, tabs.size() - 1)].kind; }
static const wchar_t* builtinTabId(int kind) {
    return kind == CatAll ? L"all" : kind == CatApps ? L"apps" : kind == CatGames ? L"games" : L"files";
}
static std::wstring builtinTabName(int kind) {
    return kind == CatAll    ? std::wstring(tr::pick(L"All", L"Все"))
           : kind == CatApps ? std::wstring(tr::pick(L"Programs", L"Программы"))
           : kind == CatGames ? std::wstring(tr::pick(L"Games", L"Игры"))
                              : std::wstring(tr::pick(L"Files", L"Файлы"));
}
static bool containsTarget(const std::vector<std::wstring>& list, const std::wstring& target) {
    return std::find(list.begin(), list.end(), target) != list.end();
}
static std::vector<std::wstring> splitBar(const std::wstring& text) {
    std::vector<std::wstring> list;
    for (size_t p = 0; p < text.size();) {
        auto e = text.find(L'|', p);
        auto item = text.substr(p, e == std::wstring::npos ? e : e - p);
        if (!item.empty()) list.push_back(item);
        if (e == std::wstring::npos) break;
        p = e + 1;
    }
    return list;
}
static std::wstring joinBar(const std::vector<std::wstring>& list) {
    std::wstring text;
    for (auto& item : list) text += (text.empty() ? L"" : L"|") + item;
    return text;
}
// `[launcher] tabs=all|apps|games|files|My tab`: order and content of the chips ("all" is always first). Members of a
// custom tab live in `[launcherTabs] My tab=target|target`.
static void loadTabs() {
    auto selectedLabel = tab < (int)tabs.size() ? tabs[tab].label : std::wstring();
    tabs.clear();
    tabs.push_back({CatAll, builtinTabName(CatAll), {}});
    for (auto& token : splitBar(ini(host.config, L"launcher", L"tabs", L"all|apps|games|files"))) {
        int kind = CatCustom;
        for (int k : {(int)CatApps, (int)CatGames, (int)CatFiles})
            if (token == builtinTabId(k)) kind = k;
        if (token == L"all" || token == L"-") continue; // "-" = every optional tab hidden
        TabDef def;
        def.kind = kind;
        def.label = kind == CatCustom ? token : builtinTabName(kind);
        if (kind != CatCustom) // a renamed standard tab: [launcherTabNames] apps=My programs
            if (auto renamed = ini(host.config, L"launcherTabNames", token.c_str(), L""); !renamed.empty()) def.label = renamed;
        if (kind == CatCustom) def.members = splitBar(ini(host.config, L"launcherTabs", token.c_str(), L""));
        tabs.push_back(std::move(def));
    }
    tab = 0;
    for (size_t i = 0; i < tabs.size(); ++i)
        if (tabs[i].label == selectedLabel) tab = (int)i;
}
static bool systemRow(const App& app) { // NotNow Shell's own actions and Windows settings
    return app.target.rfind(L"action:", 0) == 0 || app.target.rfind(L"ms-settings:", 0) == 0;
}
static std::wstring emptyTabText() {
    int kind = tabKind();
    if (kind == CatFiles) return tr::pick(L"Type a file or folder name", L"Введите имя файла или папки");
    if (kind == CatCustom) return tr::pick(L"Empty tab: right-click a program and add it here", L"Вкладка пуста: правый клик по программе, «Добавить во вкладку»");
    return tr::get(tr::NothingHere);
}
static bool inTab(const App& app) {
    if (tabs.empty()) return true;
    auto& def = tabs[std::min<size_t>(tab, tabs.size() - 1)];
    switch (def.kind) {
        case CatAll: return true;
        case CatApps: return !systemRow(app) && app.category == CatApps;
        case CatGames: return app.category == CatGames;
        case CatCustom: return containsTarget(def.members, app.target);
    }
    return false;
}
// `results` holds indexes into apps + hits + specials. A late file-search answer (FilesReady) replaces `hits` before filter()
// rebuilds `results`, so an old index can point past the end: the row is empty then (crash dumps 5.11.2026: specials[0] of an
// empty vector, null + 0x18 in filter()).
static const App& entry(size_t i) {
    static const App none;
    if (i < apps.size()) return apps[i];
    i -= apps.size();
    if (i < hits.size()) return hits[i];
    i -= hits.size();
    return i < specials.size() ? specials[i] : none;
}
static int renameTab = -1; // a custom tab whose name is being typed into the search box
static int tabClickIndex = -1;
static ULONGLONG tabClickAt = 0;
static void beginRename(int index);
static void commitRename();
static void plusPressed();
static void settingsMenu(const RECT& button);
static void terminalMenu(const RECT& button);
static void openTerminal(bool administrator);
static void powerMenu(const RECT& button);
static void cancelRename();
static int tabMinWidth() { return MulDiv(56, dpi, 96); }
static int tabStripWidth() {
    RECT client{};
    if (window) GetClientRect(window, &client);
    return std::max<int>(0, client.right - 2 * MulDiv(16, dpi, 96));
}
// How many tabs fit when every chip is at its narrowest.
static int tabCapacity() {
    int gap = MulDiv(6, dpi, 96);
    return std::max(4, (tabStripWidth() + gap) / (tabMinWidth() + gap));
}
static bool tabsFull() { return (int)tabs.size() >= tabCapacity(); }
// The strip is elastic: chips share the whole row. Short labels grow evenly to fill it; when the row is too full the longest
// chips shrink first (never below tabMinWidth), and the label is cut with an ellipsis.
static std::vector<int> tabWidths() {
    int n = (int)tabs.size(), gap = MulDiv(6, dpi, 96), room = tabStripWidth() - gap * (n - 1);
    std::vector<int> width(n);
    int natural = 0;
    for (int i = 0; i < n; ++i) natural += width[i] = MulDiv((int)tabs[i].label.size() * 8 + 28, dpi, 96);
    if (natural <= room) { // every label fits: all chips are as equal as the labels allow (a long label keeps its width, the others level up to one size)
        int low = 0, high = room;
        while (low < high) {
            int middle = (low + high + 1) / 2, sum = 0;
            for (int i = 0; i < n; ++i) sum += std::max(width[i], middle);
            if (sum <= room) low = middle;
            else high = middle - 1;
        }
        int used = 0;
        for (int i = 0; i < n; ++i) used += width[i] = std::max(width[i], low);
        for (int i = 0; i < n && used < room; ++i)
            if (width[i] == low) ++width[i], ++used;
        return width;
    }
    int minimum = tabMinWidth();
    for (int excess = natural - room; excess > 0;) { // trim the widest chip, one pixel step at a time
        int widest = 0;
        for (int i = 1; i < n; ++i)
            if (width[i] > width[widest]) widest = i;
        if (width[widest] <= minimum) break;
        int cut = std::min(excess, std::max(1, width[widest] - std::max(minimum, width[widest] - 4)));
        width[widest] -= cut;
        excess -= cut;
    }
    return width;
}
// Chip row under the search header; one geometry for drawing and hit testing.
static RECT tabRect(int i) {
    auto width = tabWidths();
    int x = MulDiv(16, dpi, 96);
    for (int k = 0; k < i; ++k) x += width[k] + MulDiv(6, dpi, 96);
    int y = headerHeight() + MulDiv(8, dpi, 96);
    return RECT{x, y, x + width[i], y + MulDiv(28, dpi, 96)};
}
// The label that fits a chip of this width (about 8 px per character at 96 dpi).
static std::wstring tabShownLabel(int i, int width) {
    auto text = i == renameTab ? queryText() : tabs[i].label;
    size_t fit = (size_t)std::max(1, (width * 96 / dpi - 16) / 8);
    if (text.size() > fit) text = text.substr(0, fit > 1 ? fit - 1 : 1) + L"…";
    return text;
}
static int tabAt(POINT p) {
    for (int t = 0; t < (int)tabs.size(); ++t) {
        auto chip = tabRect(t);
        if (PtInRect(&chip, p)) return t;
    }
    return -1;
}
// Animation: the window fades/slides, the tab pill and the selection bar chase their targets. One 15 ms timer runs
// only while something is still moving, so an idle launcher costs nothing.
static constexpr UINT_PTR AnimTimer = 1;
static int selected = 0, scroll = 0, row = 56;
static float shown = 0, tabX = 0, tabW = 0, selY = 0, scrollPos = 0;
static bool wantShown = false, animRunning = false;
static int baseX = 0, baseY = 0;
static double animLast = 0;
static vsync::Pump pump; // one frame per display refresh while animating
static constexpr UINT FrameMsg = WM_APP + 74;
static void animTargets(float& x, float& w, float& y) {
    auto chip = tabRect(tab);
    x = (float)chip.left;
    w = (float)(chip.right - chip.left);
    y = (float)(selected * row);
}
static void animSnap() {
    animTargets(tabX, tabW, selY);
    scrollPos = (float)scroll;
}
// Keeps the selected row inside the `maxResults` visible rows; the list itself glides there via scrollPos.
static void ensureVisible() {
    if (selected < scroll)
        scroll = selected;
    else if (selected >= scroll + maxResults)
        scroll = selected - maxResults + 1;
    scroll = std::max(0, scroll);
}
static void applyWindowAnim() {
    float e = ui::ease(shown); // one curve both ways
    // The same opacity everywhere, settings included: the slider lives on that page and must show its effect there
    // (the range stops at 85 %, so text stays readable over the windows behind).
    int opacity = launcherOpacity;
    if (flyout.on) { // glass: no layered alpha, the frame fades with a layer opacity
        glassOpacity = e * opacity / 100.f;
        InvalidateRect(window, nullptr, FALSE);
    } else
        SetLayeredWindowAttributes(window, 0, (BYTE)(255 * e * opacity / 100.f + .5f), LWA_ALPHA);
    SetWindowPos(window, nullptr, baseX, baseY + (int)lroundf(ui::popupOffset(e, dpi / 96.f)), 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}
static void animStep() {
    double now = vsync::nowMs();
    float dt = (float)std::min(now - animLast, 50.0) / 1000.f;
    animLast = now;
    bool busy = false;
    busy |= settingsPage.step(dt);
    float goal = wantShown ? 1.f : 0.f;
    if (shown != goal) {
        motion::popupStep(shown, wantShown, dt, ui::reducedMotion()); // shared with every popup
        applyWindowAnim();
        busy = shown != goal;
    }
    float gx, gw, gy, k = 1 - expf(-dt * 22.f);
    animTargets(gx, gw, gy);
    auto chase = [&](float& value, float goalValue) {
        value += (goalValue - value) * k;
        if (fabsf(goalValue - value) < .5f)
            value = goalValue;
        else
            busy = true;
    };
    chase(tabX, gx);
    chase(tabW, gw);
    chase(selY, gy);
    chase(scrollPos, (float)scroll);
    if (ui::approach(powerHot, powerOver || menuOpen ? 1.f : 0.f, dt, ui::time::Hover)) busy = true;
    if (ui::approach(gearHot, gearOver ? 1.f : 0.f, dt, ui::time::Hover)) busy = true;
    if (ui::approach(terminalHot, terminalOver || terminalMenuOpen ? 1.f : 0.f, dt, ui::time::Hover)) busy = true;
    if (ui::approach(plusHot, plusOver ? 1.f : 0.f, dt, ui::time::Hover)) busy = true;
    if (press.step(dt, ui::reducedMotion())) busy = true;
    if (!wantShown && shown <= 0) {
        ShowWindow(window, SW_HIDE);
        busy = false;
    }
    InvalidateRect(window, nullptr, FALSE);
    if (!busy) {
        pump.enable(false);
        animRunning = false;
    }
}
static void animKick() {
    if (animRunning) return;
    animRunning = true;
    animLast = vsync::nowMs();
    pump.enable(true);
}
static void hideWindow() {
    if (!IsWindowVisible(window) || !wantShown) return;
    footerTip.hideNow();
    footerTipOn = -1;
    settingsPage.flush();
    settingsPage.pause();
    wantShown = false;
    animKick();
}
static void hideNow() {
    settingsPage.pause();
    wantShown = false;
    shown = 0;
    if (animRunning) {
        pump.enable(false);
        animRunning = false;
    }
    ShowWindow(window, SW_HIDE);
}
#include "launcher_apps.hpp"
#include "launcher_icons.hpp"
// Space on a file in Windows Explorer or on the desktop opens the quick preview (NotNowPeek.exe --explorer). The keyboard hook
// asks this on its own thread, so it only looks at classes: the foreground window is a file manager window, the focus is its file
// list (not a rename box, the address bar or the search box), and no other key came just before (typing to find a file).
static std::atomic<UINT_PTR> peekTop{0}, peekFocus{0};
static std::atomic<bool> peekPlain{true};
static bool explorerListFocused() {
    HWND top = GetForegroundWindow();
    if (!top) return false;
    wchar_t cls[64]{};
    GetClassNameW(top, cls, 64);
    bool explorer = !wcscmp(cls, L"CabinetWClass"), desktop = !wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW");
    if (!explorer && !desktop) return false;
    GUITHREADINFO info{sizeof(info)};
    if (!GetGUIThreadInfo(GetWindowThreadProcessId(top, nullptr), &info) || !info.hwndFocus) return false;
    wchar_t focusClass[64]{};
    GetClassNameW(info.hwndFocus, focusClass, 64);
    if (wcscmp(focusClass, explorer ? L"DirectUIHWND" : L"SysListView32")) return false;
    peekTop = (UINT_PTR)top;
    peekFocus = (UINT_PTR)info.hwndFocus;
    return true;
}
static bool altTabWanted() { return !gameInFront(); } // a fullscreen game keeps the system Alt+Tab
static bool peekSpaceWanted() {
    if (peekPlain && GetTickCount64() - winkeys::previousKeyAt() < 700) return false;
    return explorerListFocused();
}
static void bindPeek(HWND w, const wchar_t* config, BOOL shell) {
    unbind(w, 11);
    // Space in Explorer is caught by the keyboard hook: only when the user let NotNow take keys from Windows (modifier=win).
    if (shell || !keyboardHookAllowed(config, shell) || GetPrivateProfileIntW(L"peek", L"enabled", 0, config) == 0 ||
        GetPrivateProfileIntW(L"peek", L"explorer", 0, config) == 0)
        return;
    UINT mods = 0, vk = 0;
    if (!parseHotkey(ini(config, L"keys", L"peek", L"Space"), mods, vk, modifierFor(config, shell))) mods = 0, vk = VK_SPACE;
    peekPlain = (mods & ~(UINT)MOD_NOREPEAT) == 0; // a plain key only counts when no other key came just before (typing to find)
    winkeys::add(w, 11, mods, vk, false, peekSpaceWanted);
}
static void openPeekForExplorer() {
    if (!peekTop) return;
    auto arguments = L"--explorer --hwnd " + std::to_wstring((unsigned long long)peekTop.load()) + L" --focus " + std::to_wstring((unsigned long long)peekFocus.load()) +
                     L" --config \"" + std::wstring(host.config) + L"\"";
    run(window, L"NotNowPeek.exe", arguments.c_str());
}
static std::wstring hotkeyLabel;
static void updateHotkeyLabel() { hotkeyLabel = hotkeyText(host.config, L"launcher", L"Mod+Space", host.shell); }
// The launcher module's own hotkeys (WM_HOTKEY ids 1..6). False when the launcher chord itself could not be had.
static bool bindKeys(HWND w, const wchar_t* config, BOOL shell) {
    static const struct {
        const wchar_t *key, *fallback;
    } keys[] = {{L"launcher", L"Mod+Space"}, {L"settings", L"Mod+S"}, {L"quick", L"Mod+A"}, {L"center", L"Mod+N"}, {L"overview", L"Mod+Tab"}, {L"clipboard", L"Mod+V"}};
    bool launcherKey = true;
    for (int id = 1; id <= 6; ++id) {
        unbind(w, id);
        if (id == 6 && GetPrivateProfileIntW(L"clipboard", L"enabled", 0, config) == 0) continue; // history off: Win+V stays Windows' own
        bool ok = bind(w, id, config, keys[id - 1].key, keys[id - 1].fallback, shell);
        if (id == 1) launcherKey = ok;
    }
    // Win+Tab opens Windows' Task View. With `[windows] disableSnap=1` it opens our overview whatever the overview chord is
    // (id 7); when the overview chord already is Win+Tab (Mod+Tab with modifier=win) there is nothing to add.
    unbind(w, 7);
    // Next to Explorer this needs the keyboard hook (Win+Tab is Windows' own), so only with modifier=win.
    if (keyboardHookAllowed(config, shell) && GetPrivateProfileIntW(L"windows", L"disableSnap", 0, config) != 0) {
        UINT mods = 0, vk = 0;
        bool covered = parseHotkey(ini(config, L"keys", L"overview", L"Mod+Tab"), mods, vk, modifierFor(config, shell)) && vk == VK_TAB &&
                       (mods & ~(UINT)MOD_NOREPEAT) == MOD_WIN;
        if (!covered && !(shell ? RegisterHotKey(w, 7, MOD_WIN | MOD_NOREPEAT, VK_TAB) : winkeys::add(w, 7, MOD_WIN, VK_TAB)))
            startupLog(Host{w, config, FALSE}, L"NotNow Shell: Win+Tab could not be taken from Task View");
    }
    // Alt+Tab and Alt+Shift+Tab open our window strip (NotNowOverview.exe --switch). Windows owns these chords: only the keyboard hook can take
    // them, so only with modifier=win; `[keys] altTab=0` leaves Alt+Tab to Windows. Not over a fullscreen game.
    unbind(w, 15);
    unbind(w, 16);
    if (keyboardHookAllowed(config, shell) && GetPrivateProfileIntW(L"keys", L"altTab", 1, config) != 0) {
        winkeys::add(w, 15, MOD_ALT, VK_TAB, false, altTabWanted);
        winkeys::add(w, 16, MOD_ALT | MOD_SHIFT, VK_TAB, false, altTabWanted);
        startSwitcher();
    }
    unbind(w, 8);
    bind(w, 8, config, L"run", L"Mod+R", shell); // opens the launcher: type a command or a program and press Enter
    // [snip] hotkeys=1 hands Win+Shift+S and PrintScreen to NotNow's screenshot tool (off by default: they stay Windows' own).
    bool snipKeys = GetPrivateProfileIntW(L"snip", L"hotkeys", 0, config) != 0;
    unbind(w, 9);
    if (snipKeys) bind(w, 9, config, L"snip", L"Mod+Shift+S", shell);
    // The same tool on a key of its own (PrintScreen): an ordinary hotkey, no Win chord and no keyboard hook, so it also works where
    // the hook is off or blind: a fullscreen game (the hook is removed on purpose) and windows run as administrator.
    unbind(w, 13);
    if (snipKeys) bind(w, 13, config, L"snipKey", L"PrintScreen", shell);
    unbind(w, 14);
    bind(w, 14, config, L"terminal", L"Mod+Enter", shell); // Windows Terminal / PowerShell
    unbind(w, 10);
    bind(w, 10, config, L"files", L"Mod+E", shell); // Win+E opens the chosen file manager, not Explorer
    bindBlocked(w, config, shell);
    bindPeek(w, config, shell);
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\SystemFileAssociations\\image\\shell\\NotNowActions"); // the removed Actions tool left a menu item in early builds
    return launcherKey;
}
// Keep the top edge fixed and shrink the list to the rows actually shown.
static void fitHeight() {
    if (!IsWindowVisible(window)) return;
    RECT r;
    GetWindowRect(window, &r);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &mi);
    bool page = settingsPage.active;
    int pageTop = MulDiv(preferences::Page::TopDp, dpi, 96), pageFooter = MulDiv(preferences::Page::FooterDp, dpi, 96);
    int rows = page ? std::max(maxResults, 11) : std::max<int>(1, std::min<int>((int)results.size(), maxResults));
    int top = page ? pageTop + settingsPage.editorExtra() : listTop(), footer = page ? pageFooter : footerHeight();
    int rowPx = page ? MulDiv(ui::density::rows(50), dpi, 96) : row; // settings rows are denser than launcher results
    int height = top + rows * rowPx + MulDiv(8, dpi, 96) + footer;
    height = std::min<int>(height, mi.rcWork.bottom - r.top - 12);
    settingsPage.top = pageTop;
    settingsPage.rowHeight = page ? rowPx : row;
    settingsPage.visibleRows = std::max(1, (height - pageTop - settingsPage.editorExtra() - pageFooter) / rowPx);
    if (page) settingsPage.ensureVisible();
    int width = r.right - r.left;
    if (settingsPage.active) {
        int requested = std::min<int>(MulDiv((int)(number(host.config, L"launcher", L"width", 560, 420, 900) * std::max(1.f, ui::font::Percent / 100.f)), dpi, 96),
                                      mi.rcWork.right - mi.rcWork.left - 24);
        baseX += (width - requested) / 2;
        width = requested;
    }
    SetWindowPos(window, nullptr, settingsPage.active ? baseX : r.left, r.top, width, height,
                 SWP_NOZORDER | SWP_NOACTIVATE);
}
#include "launcher_filter.hpp"
#include "launcher_actions.hpp"
#include "launcher_draw.hpp"
#include "launcher_input.hpp"
#include "launcher_tabs.hpp"
#include "launcher_proc.hpp"
static bool createWindow(const wchar_t* config) {
    auto instance = GetModuleHandleW(nullptr);
    glassOn = glass::Flyout::want(config) && device.ready(); // glass: composition window with its own search box
    window = CreateWindowExW(WS_EX_APPWINDOW | WS_EX_TOPMOST | (glassOn ? WS_EX_NOREDIRECTIONBITMAP : WS_EX_LAYERED), L"NotNow.Launcher", L"NotNow Shell Launcher",
                             WS_POPUP | WS_CLIPCHILDREN, 0, 0, 680, 480, nullptr, nullptr, instance, nullptr);
    if (!window) return false;
    loadTabs();
    pump.start(window, FrameMsg);
    if (!glassOn) SetLayeredWindowAttributes(window, 0, 255, LWA_ALPHA);
    // Windows 11 rounds the corners and draws a soft shadow; earlier versions ignore these attributes.
    DWORD corner = ui::radius::windowCorners(); // as round as the cards inside ([appearance] cornerRadius)
    DwmSetWindowAttribute(window, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof(corner));
    fontFace = ini(config, L"appearance", L"font", L"Segoe UI");
    monoFont = monoFontName(config);
    tr::setLanguage(ini(config, L"ui", L"language", L"auto"));
    startupLog(host, L"Launcher: creating font");
    dpi = GetDpiForWindow(window);
    row = MulDiv(ui::density::rows(56), dpi, 96);
    theme.free();
    theme.init(config, dpi, (int)(18 * number(config, L"appearance", L"textScale", 100, 85, 130) / 100.f + .5f));
    themeChanged(config);
    row = MulDiv(ui::density::rows(56), dpi, 96); // density may have changed with the theme
    launcherOpacity = ui::highContrast() ? 100 : number(host.config, L"appearance", L"settingsOpacity", 100, 85, 100);
    loadIconShape();
    settingsPage.init(host, window, device, animKick);
    if (glassOn) {
        flyout.enable(window, theme.bg);
        glassOpacity = 0.f;
        SetTimer(window, CaretTimer, 265, nullptr);
    }
    COLORREF border = RGB((GetRValue(theme.bg) * 4 + GetRValue(theme.fg)) / 5, (GetGValue(theme.bg) * 4 + GetGValue(theme.fg)) / 5,
                          (GetBValue(theme.bg) * 4 + GetBValue(theme.fg)) / 5);
    if (!glassOn) DwmSetWindowAttribute(window, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof(border)); // glass: the card draws its own edge
    startupLog(host, L"Launcher: creating edit");
    edit = nullptr;
    if (!glassOn) {
        edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 22, 24, 596, 30, window, (HMENU)1, instance, nullptr);
        SendMessageW(edit, WM_SETFONT, (WPARAM)theme.font, TRUE);
        oldEdit = (WNDPROC)SetWindowLongPtrW(edit, GWLP_WNDPROC, (LONG_PTR)editProc);
    }
    return true;
}
static void destroyWindow() {
    cancelFileRequests();
    settingsPage.stop();
    unbindAll(window);
    if (glassOn) KillTimer(window, CaretTimer);
    flyout.detach();
    flyout.on = false;
    glassOn = false;
    target.drop();
    pump.stop();
    animRunning = false;
    DestroyWindow(window);
    window = nullptr;
    edit = nullptr;
}
// [appearance] glass changed while the launcher lives: same state, new window. The query, the open settings page and the
// visible/hidden state carry over.
static void rebuildWindow() {
    bool visible = IsWindowVisible(window) && wantShown, page = settingsPage.active;
    auto query = queryText();
    RECT where;
    GetWindowRect(window, &where);
    settingsPage.pause();
    destroyWindow();
    field.clear();
    if (!createWindow(host.config)) return;
    bindKeys(window, host.config, host.shell);
    shown = 0;
    if (visible) {
        SetWindowPos(window, HWND_TOPMOST, where.left, where.top, where.right - where.left, where.bottom - where.top, SWP_NOACTIVATE);
        baseX = where.left;
        baseY = where.top;
        wantShown = true;
        shown = 1; // no fade-in again: the user is looking at it
        showQuery(!page);
        setQuery(query);
        applyWindowAnim();
        ShowWindow(window, SW_SHOWNA);
        settingsPage.resume();
        if (page) fitHeight();
        SetForegroundWindow(window);
        page ? (void)SetFocus(window) : focusQuery();
        animKick();
    } else {
        wantShown = false;
        showQuery(true);
    }
}
static bool launchNotice(const std::wstring& text) {
    return ui::notice(host.config, nullptr, text, tr::pick(L"OK", L"ОК")), true;
}
extern "C" __declspec(dllexport) BOOL Start(const Host* h) {
    if (!compatibleHost()) return FALSE;
    host = *h;
    launchFailureNotice = launchNotice;
    fallbackFrame.configure(host);
    maxResults = number(h->config, L"launcher", L"maxResults", 9, 3, 15);
    updateHotkeyLabel();
    startupLog(host, L"Launcher: registering class");
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"NotNow.Launcher";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)); // the program's own icon in the title bar, taskbar and Alt+Tab
    RegisterClassW(&wc);
    startupLog(host, L"Launcher: creating window");
    if (!createWindow(h->config)) return FALSE;
    startWatch(); // installs and uninstalls refresh the list
    if (!bindKeys(window, h->config, h->shell))
        OutputDebugStringW(L"NotNow Shell: launcher hotkey unavailable; open it from the panel.\n");
    applyNightLight();
    startClipboardWatcher();
    return TRUE;
}
extern "C" __declspec(dllexport) void Event(UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == EV_GAME) {
        // A game in front: the GPU device goes back (a launcher that is open stays as it is and keeps its device).
        if (a && !(wantShown && IsWindowVisible(window))) {
            {
                std::lock_guard<std::mutex> lock(iconLock);
                releaseIconBitmaps();
            }
            footerTip.destroy();
            auto left = render::park(device);
            startupLog(host, (L"launcher: GPU given back, references left " + std::to_wstring(left)).c_str());
        }
        return;
    }
    if (m == EV_TILING_NOTICE) fallbackNotice.show(device, host, a, (HWND)b);
    if (m == EV_TILING_FRAME) fallbackFrame.update(a != 0, (HWND)b);
    if (m == EV_GROUPS)fallbackGroups.update(device,host);
    if (m == EV_DRAG && a == EVENT_SYSTEM_MOVESIZESTART)fallbackGroups.destroy();
    if (m == EV_DISPLAY || (m == EV_STATUS && !b)) fallbackNotice.destroy();
    if (m == EV_DISPLAY || (m == EV_STATUS && !b)) fallbackFrame.hide();
    if (m == EV_COMMAND && a == Launch)
        open();
    else if (m == EV_COMMAND && a == ShowSettings)
        openSettings(b > 0 && b <= 12 ? (int)b - 1 : -1); // the learning window opens the page of its section
    else if (m == EV_CONFIG) {
        cancelFileRequests();
        if ((glass::Flyout::want(host.config) && device.ready()) != glassOn) rebuildWindow(); // glass toggled in the preferences: the window kind changes
        fallbackGroups.destroy();
        fallbackFrame.configure(host);
        stopStore();
        fontFace = ini(host.config, L"appearance", L"font", L"Segoe UI");
        monoFont = monoFontName(host.config);
        tr::setLanguage(ini(host.config, L"ui", L"language", L"auto"));
        if (ini(host.config, L"windows", L"layout") == L"smart" || ini(host.config, L"windows", L"layout") == L"ribbon") fallbackNotice.refresh(device, host);
        else fallbackNotice.destroy();
        theme.free();
        theme.init(host.config, dpi, (int)(18 * number(host.config, L"appearance", L"textScale", 100, 85, 130) / 100.f + .5f));
        themeChanged(host.config);
        row = MulDiv(ui::density::rows(56), dpi, 96);
        launcherOpacity = ui::highContrast() ? 100 : number(host.config, L"appearance", L"settingsOpacity", 100, 85, 100);
        loadIconShape();
        settingsPage.refresh();
        if (IsWindowVisible(window) && wantShown) applyWindowAnim(); // a new opacity applies at once, not on the next open
        SendMessageW(edit, WM_SETFONT, (WPARAM)theme.font, TRUE);
        bindKeys(window, host.config, host.shell);
        applyNightLight();
        updateHotkeyLabel();
        apps.clear();
        hits.clear();
        hitsQuery.clear();
        results.clear();
        recent.clear();
        indexed = false;
        fileSearch = GetPrivateProfileIntW(L"launcher", L"fileIndex", 1, host.config) != 0;
        calculatorOn = GetPrivateProfileIntW(L"launcher", L"calculator", 1, host.config) != 0;
        recentFilesLoaded = false;
        {
            // The helper reads these only at start: a change ends it, the next search starts a fresh one.
            static std::wstring indexSignature;
            auto signature = std::to_wstring(fileSearch) + L"|" + ini(host.config, L"launcher", L"fileIndexDrives", L"") + L"|" +
                             ini(host.config, L"launcher", L"fileIndexExclude", L"") + L"|" + ini(host.config, L"launcher", L"fileContentFolders", L"") +
                             L"|" + ini(host.config, L"launcher", L"fileIndexMft", L"0");
            if (!indexSignature.empty() && signature != indexSignature && submitPinned([](PTP_CALLBACK_INSTANCE, void*) { fileindex::quit(); }, nullptr))
                helperStarted = GetTickCount64() - 28000;
            indexSignature = signature;
        }
        webPattern = ini(host.config, L"launcher", L"webSearch", L"https://www.google.com/search?q=%s");
        maxResults = number(host.config, L"launcher", L"maxResults", 9, 3, 15);
        if (wantShown && IsWindowVisible(window)) {
            if (!settingsPage.active) { indexApps(); filter(); }
            fitHeight();
            applyWindowAnim();
            InvalidateRect(window, nullptr, FALSE);
        } else hideNow();
    }
}
extern "C" __declspec(dllexport) BOOL Filter(MSG* message) {
    Activity active(host);
    return fallbackNotice.filter(message);
}
extern "C" __declspec(dllexport) void Stop() {
    Activity active(host);
    cancelFileRequests();
    stopWatch();
    fallbackGroups.destroy();
    fallbackNotice.destroy();
    fallbackFrame.destroy();
    footerTip.destroy();
    settingsPage.stop();
    stopScan();
    stopStore();
    unbindAll(window);
    // Icon workers are not waited for (a stuck shell icon handler must not freeze the shell): the DLL stays pinned until
    // they return, and the new generation makes them drop their result.
    {
        std::lock_guard<std::mutex> lock(iconLock);
        ++iconGeneration;
        releaseIconBitmaps();
        icons.clear();
    }
    if (glassOn) KillTimer(window, CaretTimer);
    flyout.detach();
    flyout.on = false;
    glassOn = false;
    field.clear();
    target.drop();
    pump.stop();
    DestroyWindow(window);
    device.reset();
    device.failed = false;
    theme.free();
    // Icon workers can keep this DLL resident after Stop. Its cleared cache must be rebuilt on the next Start/open.
    indexed = false;
    apps.clear();
    hits.clear();
    results.clear();
    recent.clear();
    shortcuts.clear();
    storeApps.clear();
    scanFound.clear();
    UnregisterClassW(L"NotNow.Launcher", GetModuleHandleW(nullptr));
}
