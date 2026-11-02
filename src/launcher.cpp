#include "common.hpp"
#include "render.hpp"
#include "search.hpp"
#include "history.hpp"
#include "store_apps.hpp"
#include "strings.hpp"
#include "glyphs.hpp"
#include "ui_menu.hpp"
#include "ui_notice.hpp"
#include "vsync.hpp"
#include "ui_settings_page.hpp"
#include "ui_tiling_feedback.hpp"
#include "ui_tiling_frame.hpp"
#include "ui_tiling_groups.hpp"
#include "tiling_memory_options.hpp"
#include "file_index_client.hpp"
#include "launcher_query.hpp"
#include "launcher_smart.hpp"
#include "glass.hpp"
#include "text_field.hpp"
#include "night_light.hpp"
#include "actions_launch.hpp"
#include "actions_verb.hpp"
#include "desktop_selection.hpp"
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
    if (!GetPrivateProfileIntW(L"clipboard", L"enabled", 1, host.config)) return;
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
// [desktop] own=1: NotNowDesktop.exe is the desktop (icons, live wallpaper shows through); it ends with the core, one copy per
// user. Started at start and after a reload, closed when the setting goes back to 0 (it gives Explorer's icons back).
static void applyDesktop() {
    bool on = GetPrivateProfileIntW(L"desktop", L"own", 0, host.config) != 0;
    HWND existing = FindWindowW(L"NotNow.Desktop", nullptr);
    if (!on) {
        if (existing) PostMessageW(existing, WM_CLOSE, 0, 0);
        return;
    }
    if (existing) return;
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring directory = path;
    directory.resize(directory.find_last_of(L"\\/"));
    auto exe = directory + L"\\NotNowDesktop.exe";
    auto line = L"\"" + exe + L"\" --parent " + std::to_wstring(GetCurrentProcessId()) + L" --config \"" + host.config + L"\"";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, directory.c_str(), &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}
// [quick] nightLight / nightTemperature: the helper that keeps the warm colour effect is started at start and after a reload
// (it also re-applies itself after a display change) and closed when the light is off.
static void applyNightLight() {
    bool on = GetPrivateProfileIntW(L"quick", L"nightLight", 0, host.config) != 0;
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
static const App& entry(size_t i) {
    if (i < apps.size()) return apps[i];
    i -= apps.size();
    return i < hits.size() ? hits[i] : specials[i - hits.size()];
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
    if (natural <= room) { // stretch: the extra is split equally
        int extra = room - natural;
        for (int i = 0; i < n; ++i) width[i] += extra / n + (i < extra % n ? 1 : 0);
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
static bool indexed = false;
static bool memoryActionsIncluded = false;
static bool ribbonActionsIncluded = false;
static bool groupActionsIncluded = false;
static bool ribbonActionsEnabled() {
    return ini(host.config, L"windows", L"layout") == L"ribbon" && GetPrivateProfileIntW(L"modules", L"windows", 1, host.config);
}
static ULONGLONG builtAt = 0;
static std::vector<history::Record> recent;
static HANDLE storeProcess = nullptr, storeWait = nullptr, storeJob = nullptr;
static std::wstring storeOutput;
static UINT_PTR storeGeneration = 0;
static constexpr UINT StoreReady = WM_APP + 71;
static constexpr UINT ScanReady = WM_APP + 72;
// Start Menu shortcuts are scanned on a thread pool worker so the shared shell
// message loop (panel, tiling, tray) never blocks on the file system.
// The worker only touches `scanFound`; the UI thread reads it after ScanReady
// and always waits for the worker before starting a new scan or unloading.
static PTP_WORK scanWork = nullptr;
static std::atomic<bool> scanCancel{false};
static std::vector<App> scanFound, shortcuts, storeApps;
static UINT_PTR scanGeneration = 0;
static bool scanning = false;
static void compose();
static void filter(bool keepSelection = false);
static void CALLBACK storeFinished(void* generation, BOOLEAN timeout) {
    PostMessageW(window, StoreReady, timeout, (LPARAM)(UINT_PTR)generation);
}
static void stopStore() {
    ++storeGeneration;
    if (storeWait) {
        UnregisterWaitEx(storeWait, INVALID_HANDLE_VALUE);
        storeWait = nullptr;
    }
    if (storeJob) {
        CloseHandle(storeJob);
        storeJob = nullptr;
    }
    if (storeProcess) {
        if (WaitForSingleObject(storeProcess, 0) != WAIT_OBJECT_0) {
            TerminateProcess(storeProcess, 9);
            WaitForSingleObject(storeProcess, 2000);
        }
        CloseHandle(storeProcess);
        storeProcess = nullptr;
    }
    if (!storeOutput.empty()) {
        DeleteFileW(storeOutput.c_str());
        DeleteFileW((storeOutput + L".tmp").c_str());
    }
}
static void beginStore() {
    if (!GetPrivateProfileIntW(L"launcher", L"storeApps", 1, host.config) || storeProcess) return;
    wchar_t path[32768];
    GetModuleFileNameW(nullptr, path, 32768);
    std::wstring helper = path;
    helper.resize(helper.find_last_of(L"\\/"));
    helper += L"\\NotNowApps.exe";
    storeOutput = std::wstring(host.config) + L".store-" + std::to_wstring(GetCurrentProcessId()) + L".ini";
    auto args = L"\"" + helper + L"\" --index \"" + storeOutput + L"\"";
    PROCESS_INFORMATION child{};
    storeJob = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!storeJob || !SetInformationJobObject(storeJob, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
        stopStore();
        return;
    }
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    if (!bytes) {
        stopStore();
        return;
    }
    std::vector<BYTE> attributes(bytes);
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.lpAttributeList = (LPPROC_THREAD_ATTRIBUTE_LIST)attributes.data();
    if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &bytes)) {
        stopStore();
        return;
    }
    bool assigned = UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &storeJob,
                                              sizeof(storeJob), nullptr, nullptr) != FALSE;
    bool created = assigned && CreateProcessW(helper.c_str(), args.data(), nullptr, nullptr, FALSE,
                                              CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT,
                                              nullptr, nullptr, &startup.StartupInfo, &child);
    DeleteProcThreadAttributeList(startup.lpAttributeList);
    if (!created) {
        stopStore();
        return;
    }
    storeProcess = child.hProcess;
    auto resumed = ResumeThread(child.hThread);
    CloseHandle(child.hThread);
    if (resumed == DWORD(-1)) {
        stopStore();
        return;
    }
    ++storeGeneration;
    if (!RegisterWaitForSingleObject(&storeWait, storeProcess, storeFinished, (void*)storeGeneration, 60000,
                                     WT_EXECUTEONLYONCE))
        stopStore();
}
static void acceptStore(bool timeout) {
    if (storeWait) {
        UnregisterWaitEx(storeWait, INVALID_HANDLE_VALUE);
        storeWait = nullptr;
    }
    if (!storeProcess) return;
    DWORD exitCode = STILL_ACTIVE;
    GetExitCodeProcess(storeProcess, &exitCode);
    if (!timeout && exitCode == 0 && GetPrivateProfileIntW(L"launcher", L"storeApps", 1, host.config)) {
        storeApps.clear();
        for (auto& entry : store::load(storeOutput)) storeApps.push_back({entry.name, L"store:" + entry.id});
    }
    stopStore();
    compose();
}
static void scan(std::vector<App>& found, const std::wstring& dir, int depth = 0) {
    if (depth > 12 || found.size() > 10000 || scanCancel.load(std::memory_order_relaxed)) return;
    WIN32_FIND_DATAW data;
    auto h = FindFirstFileW((dir + L"\\*").c_str(), &data);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (data.cFileName[0] == L'.' || (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        auto path = dir + L"\\" + data.cFileName;
        if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            scan(found, path, depth + 1);
        else {
            std::wstring name = data.cFileName;
            auto dot = name.find_last_of(L'.');
            if (dot == std::wstring::npos) continue;
            auto ext = name.substr(dot);
            std::transform(ext.begin(), ext.end(), ext.begin(), towlower);
            if (ext == L".lnk" || ext == L".url" || ext == L".exe") {
                name.resize(dot);
                if (uninstaller(name)) continue; // "Uninstall X" shortcuts are not apps anyone looks for
                found.push_back({name, path});
                if (ext == L".url") {
                    wchar_t url[1024];
                    GetPrivateProfileStringW(L"InternetShortcut", L"URL", L"", url, 1024, path.c_str());
                    std::wstring u = url;
                    found.back().game = u.rfind(L"steam://", 0) == 0 || u.rfind(L"com.epicgames", 0) == 0 ||
                                        u.find(L"rungameid") != std::wstring::npos;
                }
            }
        }
    } while (FindNextFileW(h, &data));
    FindClose(h);
}
static void CALLBACK scanCallback(PTP_CALLBACK_INSTANCE, void* generation, PTP_WORK) {
    std::vector<App> found;
    for (auto id : {CSIDL_PROGRAMS, CSIDL_COMMON_PROGRAMS}) {
        wchar_t path[MAX_PATH];
        if (SUCCEEDED(SHGetFolderPathW(nullptr, id, nullptr, SHGFP_TYPE_CURRENT, path))) scan(found, path);
    }
    if (scanCancel.load()) return;
    scanFound = std::move(found);
    PostMessageW(window, ScanReady, 0, (LPARAM)generation);
}
static void stopScan() {
    if (!scanWork) return;
    scanCancel = true;
    WaitForThreadpoolWorkCallbacks(scanWork, FALSE);
    CloseThreadpoolWork(scanWork);
    scanWork = nullptr;
    scanning = false;
    ++scanGeneration;
}
static void startScan() {
    stopScan();
    scanCancel = false;
    scanFound.clear();
    scanWork = CreateThreadpoolWork(scanCallback, (void*)++scanGeneration, nullptr);
    if (!scanWork) return;
    scanning = true;
    SubmitThreadpoolWork(scanWork);
}
static void acceptScan(UINT_PTR generation) {
    if (generation != scanGeneration || !scanWork) return;
    WaitForThreadpoolWorkCallbacks(scanWork, FALSE);
    CloseThreadpoolWork(scanWork);
    scanWork = nullptr;
    scanning = false;
    shortcuts = std::move(scanFound);
    scanFound.clear();
    compose();
}
// Rebuilds the visible index from cached shortcuts, INI entries, built-in actions
// and the last Store index. Cheap: no file system scan.
static void compose() {
    apps = shortcuts;
    wchar_t entries[16384];
    GetPrivateProfileSectionW(L"applications", entries, 16384, host.config);
    for (auto p = entries; *p; p += wcslen(p) + 1) {
        std::wstring s = p;
        auto pos = s.find(L'=');
        if (pos != std::wstring::npos) {
            auto target = s.substr(pos + 1);
            if (s.substr(0, pos) == L"File Manager") // Explorer cannot be started as a plain app when it is not the shell
                if (target.empty() || (host.shell && !_wcsicmp(target.c_str(), L"explorer.exe"))) target = L"NotNowFiles.exe";
            if (!target.empty()) {
                apps.push_back({s.substr(0, pos), target});
                apps.back().custom = s.substr(0, pos) != L"File Manager"; // that key is also the file manager setting
            }
        }
    }
    // The configured "Settings=ms-settings:" entry is Windows' own settings app: localize it like the actions.
    for (auto& app : apps)
        if (app.target == L"ms-settings:" && _wcsicmp(app.name.c_str(), L"Settings") == 0) {
            app.name = tr::get(tr::WinSettings);
            app.alias = tr::get(tr::WinSettings, !tr::russian());
        }
    // NotNow Shell's own actions: shown in the UI language, still found by their name in the other one.
    const struct {
        const wchar_t* target;
        tr::Id id;
        // Sound, network and power are on the panel and in the quick settings: not repeated here. Settings and Windows settings
        // come from the gear in the footer; typing "settings" still finds both.
    } actions[] = {{L"action:files", tr::ActFiles}, {L"action:settings", tr::ActSettings}};
    for (auto& action : actions) {
        if (!wcscmp(action.target, L"action:settings") && !GetPrivateProfileIntW(L"modules", L"settings", 1, host.config)) continue;
        apps.push_back({tr::get(action.id), action.target});
        apps.back().alias = tr::get(action.id, !tr::russian());
    }
    memoryActionsIncluded = tilememory::enabled(host.config);
    ribbonActionsIncluded = ribbonActionsEnabled();
    groupActionsIncluded = ini(host.config,L"windows",L"layout")==L"groups" && GetPrivateProfileIntW(L"modules",L"windows",1,host.config);
    if(groupActionsIncluded){apps.push_back({tr::get(tr::GroupJoinWith),L"action:group-windows"});apps.back().alias=tr::get(tr::GroupJoinWith,!tr::russian());}
    if (ribbonActionsIncluded)
        for (auto action : {std::make_pair(L"action:ribbon-previous", tr::RibbonPrevious), std::make_pair(L"action:ribbon-next", tr::RibbonNext)}) {
            apps.push_back({tr::get(action.second), action.first});
            apps.back().alias = tr::get(action.second, !tr::russian());
        }
    if (memoryActionsIncluded)
        for (auto action : {std::make_pair(L"action:save-layout", tr::LayoutSave),
                             std::make_pair(L"action:restore-layout", tr::LayoutRestore)}) {
            apps.push_back({tr::get(action.second), action.first});
            apps.back().alias = tr::get(action.second, !tr::russian());
        }
    for (auto& app : storeApps)
        if (std::none_of(apps.begin(), apps.end(), [&](auto& existing) { return existing.target == app.target; }))
            apps.push_back(app);
    std::stable_sort(apps.begin(), apps.end(),
                     [](auto& a, auto& b) { return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0; });
    apps.erase(std::unique(apps.begin(), apps.end(),
                           [](auto& a, auto& b) { return a.name == b.name && a.target == b.target; }),
               apps.end());
    // The same app reached twice (user and common Start menu, or a shortcut and its Store entry) is listed once:
    // the first of a name wins, a Store entry gives way to a shortcut. Different programs rarely share a name exactly.
    {
        auto plain = [](const App& app) { return !app.custom && app.target.rfind(L"action:", 0) != 0; };
        std::vector<App> unique;
        for (auto& app : apps) {
            auto same = std::find_if(unique.begin(), unique.end(), [&](const App& other) {
                return plain(app) && plain(other) && !_wcsicmp(other.name.c_str(), app.name.c_str());
            });
            if (same == unique.end()) unique.push_back(app);
            else if (same->target.rfind(L"store:", 0) == 0 && app.target.rfind(L"store:", 0) != 0) *same = app;
        }
        apps = std::move(unique);
    }
    auto pinnedList = targetList(L"pinned"), hiddenList = targetList(L"hidden");
    for (auto& app : apps) {
        app.pinned = std::find(pinnedList.begin(), pinnedList.end(), app.target) != pinnedList.end();
        app.hidden = std::find(hiddenList.begin(), hiddenList.end(), app.target) != hiddenList.end();
    }
    // `[launcher] games=` is read and folded once, not once per app (an INI read opens the file each time).
    std::vector<std::wstring> games;
    {
        auto list = ini(host.config, L"launcher", L"games", L"");
        for (size_t p = 0; p < list.size();) {
            auto e = list.find(L';', p);
            auto token = searchFold(list.substr(p, e == std::wstring::npos ? e : e - p));
            if (!token.empty()) games.push_back(std::move(token));
            if (e == std::wstring::npos) break;
            p = e + 1;
        }
    }
    auto listedGame = [&](const std::wstring& folded) {
        return std::any_of(games.begin(), games.end(), [&](const std::wstring& token) { return folded.find(token) != std::wstring::npos; });
    };
    for (auto& app : apps) {
        app.folded = searchFold(app.name);
        app.aliasFolded = searchFold(app.alias);
        app.category = app.game || listedGame(app.folded) ? CatGames : CatApps;
        for (auto& entry : recent)
            if (app.target == entry.target) {
                app.uses = entry.uses;
                app.last = entry.last;
                break;
            }
    }
    filter();
}
static void indexApps() {
    if (indexed) return;
    stopStore();
    indexed = true;
    builtAt = GetTickCount64();
    recent.clear();
    if (GetPrivateProfileIntW(L"launcher", L"history", 1, host.config))
        recent = history::load(std::wstring(host.config) + L".history.ini");
    if (!GetPrivateProfileIntW(L"launcher", L"storeApps", 1, host.config)) storeApps.clear();
    compose();
    startScan();
    beginStore();
}
// App icons come from the shell (IShellItemImageFactory: .lnk/.url/.exe paths and shell:AppsFolder\<AUMID> for Store
// apps). Pixels are loaded on thread-pool workers; the UI thread turns them into Direct2D bitmaps while drawing.
struct Icon {
    int state = 0; // 1 loading, 2 ready, 3 unavailable
    int width = 0, height = 0;
    std::vector<BYTE> pixels;
    ID2D1Bitmap* bitmap = nullptr;
};
static constexpr UINT IconReady = WM_APP + 73;
static std::mutex iconLock;
static std::unordered_map<std::wstring, Icon> icons;
// Bumped by Stop() under iconLock: a worker that finishes after an unload (or after the reload that reused this pinned
// DLL) sees another generation and drops its result instead of writing into the cleared or newer map.
static unsigned iconGeneration = 0;
struct IconRequest {
    std::wstring key;
    unsigned generation;
};
static render::BitmapOwner iconOwner;
static void releaseIconBitmaps() {
    for (auto& entry : icons) render::release(entry.second.bitmap);
    iconOwner = {};
}
static std::wstring iconSource(const std::wstring& target) {
    if (target.rfind(L"store:", 0) == 0) return L"shell:AppsFolder\\" + target.substr(6);
    if (target.rfind(L"action:", 0) == 0 || target.rfind(L"ms-settings:", 0) == 0) return {};
    if (target.find(L'\\') != std::wstring::npos || target.find(L'/') != std::wstring::npos) {
        // Steam/Epic .url shortcuts name their icon file; the shell only shows a blank page for the .url itself.
        if (target.size() > 4 && _wcsicmp(target.c_str() + target.size() - 4, L".url") == 0) {
            wchar_t icon[MAX_PATH];
            GetPrivateProfileStringW(L"InternetShortcut", L"IconFile", L"", icon, MAX_PATH, target.c_str());
            if (*icon && GetFileAttributesW(icon) != INVALID_FILE_ATTRIBUTES) return icon;
        }
        return target;
    }
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring local = path;
    local.resize(local.find_last_of(L"\\/") + 1);
    local += target;
    if (GetFileAttributesW(local.c_str()) != INVALID_FILE_ATTRIBUTES) return local;
    wchar_t found[MAX_PATH];
    return SearchPathW(nullptr, target.c_str(), L".exe", MAX_PATH, found, nullptr) ? found : std::wstring();
}
static bool loadIconPixels(const std::wstring& source, Icon& icon) {
    if (source.empty()) return false;
    IShellItemImageFactory* factory = nullptr;
    if (FAILED(SHCreateItemFromParsingName(source.c_str(), nullptr, IID_PPV_ARGS(&factory)))) return false;
    HBITMAP bitmap = nullptr;
    auto result = factory->GetImage(SIZE{64, 64}, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &bitmap);
    factory->Release();
    if (FAILED(result) || !bitmap) return false;
    BITMAP info{};
    GetObjectW(bitmap, sizeof(info), &info);
    BITMAPINFO header{};
    header.bmiHeader = {sizeof(BITMAPINFOHEADER), info.bmWidth, -info.bmHeight, 1, 32, BI_RGB};
    icon.width = info.bmWidth;
    icon.height = info.bmHeight;
    icon.pixels.assign((size_t)icon.width * icon.height * 4, 0);
    auto dc = GetDC(nullptr);
    bool ok = GetDIBits(dc, bitmap, 0, icon.height, icon.pixels.data(), &header, DIB_RGB_COLORS) != 0;
    ReleaseDC(nullptr, dc);
    DeleteObject(bitmap);
    if (!ok || icon.width <= 0 || icon.height <= 0) return false;
    bool anyAlpha = false;
    for (size_t i = 3; i < icon.pixels.size(); i += 4) anyAlpha |= icon.pixels[i] != 0;
    if (!anyAlpha)
        for (size_t i = 3; i < icon.pixels.size(); i += 4) icon.pixels[i] = 255;
    return true;
}
static void CALLBACK iconWork(PTP_CALLBACK_INSTANCE, void* context) {
    std::unique_ptr<IconRequest> request((IconRequest*)context);
    Icon loaded;
    auto co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool ok = loadIconPixels(iconSource(request->key), loaded);
    if (SUCCEEDED(co)) CoUninitialize();
    HWND notify = nullptr;
    {
        std::lock_guard<std::mutex> lock(iconLock);
        if (request->generation != iconGeneration) return; // the module was stopped meanwhile
        auto& slot = icons[request->key];
        slot.pixels = std::move(loaded.pixels);
        slot.width = loaded.width;
        slot.height = loaded.height;
        slot.state = ok ? 2 : 3;
        notify = window;
    }
    PostMessageW(notify, IconReady, 0, 0);
}
static void requestIcon(const std::wstring& target) {
    unsigned generation = 0;
    {
        std::lock_guard<std::mutex> lock(iconLock);
        if (icons.size() > 300) {
            bool busy = false;
            for (auto& entry : icons) busy |= entry.second.state == 1;
            if (!busy) {
                releaseIconBitmaps();
                icons.clear();
            }
        }
        auto& slot = icons[target];
        if (slot.state) return;
        slot.state = 1;
        generation = iconGeneration;
    }
    // The environment pins this DLL in memory until the callback has really returned, so Stop() can unload safely.
    static TP_CALLBACK_ENVIRON environment = [] {
        TP_CALLBACK_ENVIRON value;
        InitializeThreadpoolEnvironment(&value);
        HMODULE module = nullptr;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(&iconWork), &module))
            SetThreadpoolCallbackLibrary(&value, module);
        return value;
    }();
    auto request = new IconRequest{target, generation};
    if (!TrySubmitThreadpoolCallback(iconWork, request, &environment)) {
        delete request;
        std::lock_guard<std::mutex> lock(iconLock);
        if (generation == iconGeneration) icons[target].state = 3;
    }
}
// Direct2D bitmap for a ready icon, or nullptr while it loads or when the app has none.
static ID2D1Bitmap* iconBitmap(ID2D1RenderTarget* rt, const std::wstring& target) {
    std::lock_guard<std::mutex> lock(iconLock);
    if (!iconOwner.is(rt)) {
        releaseIconBitmaps();
        iconOwner.take(rt);
    }
    auto found = icons.find(target);
    if (found == icons.end() || found->second.state != 2) return nullptr;
    auto& icon = found->second;
    if (!icon.bitmap)
        rt->CreateBitmap(D2D1::SizeU(icon.width, icon.height), icon.pixels.data(), icon.width * 4,
                         D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)),
                         &icon.bitmap);
    return icon.bitmap;
}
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
    bool explorer = !wcscmp(cls, L"CabinetWClass"), desktop = !wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW") || desktopsel::isHost(cls);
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
static bool peekSpaceWanted() {
    if (peekPlain && GetTickCount64() - winkeys::previousKeyAt() < 700) return false;
    return explorerListFocused();
}
// The Actions chord ([keys] actions) on the selection in Explorer / on the desktop: NotNowActions.exe reads the selection itself.
static void bindActions(HWND w, const wchar_t* config, BOOL shell) {
    unbind(w, 12);
    if (shell || safemode::active() || GetPrivateProfileIntW(L"actions", L"explorer", 1, config) == 0) return;
    UINT mods = 0, vk = 0;
    if (!parseHotkey(ini(config, L"keys", L"actions", L"Mod+Shift+A"), mods, vk, modifierFor(config, shell))) return;
    winkeys::add(w, 12, mods, vk, false, explorerListFocused);
}
static void openActionsForExplorer() {
    if (!peekTop) return;
    auto arguments = L"--explorer --hwnd " + std::to_wstring((unsigned long long)peekTop.load()) + L" --focus " + std::to_wstring((unsigned long long)peekFocus.load()) +
                     L" --config \"" + std::wstring(host.config) + L"\"";
    run(window, L"NotNowActions.exe", arguments.c_str());
}
// The classic Explorer menu item follows [actions] explorerMenu (off by default).
static void syncActionsVerb(const wchar_t* config) {
    wchar_t exe[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, exe, MAX_PATH * 2);
    std::wstring folder = exe;
    folder.resize(folder.find_last_of(L"\\/") + 1);
    actionsverb::sync(actionsverb::ProductRoot, GetPrivateProfileIntW(L"actions", L"explorerMenu", 0, config) != 0, folder + L"NotNowActions.exe", config,
                      tr::pick(L"NotNow Actions…", L"NotNow Shell — действия…"));
}
static void bindPeek(HWND w, const wchar_t* config, BOOL shell) {
    unbind(w, 11);
    if (shell || safemode::active() || GetPrivateProfileIntW(L"peek", L"enabled", 1, config) == 0 || GetPrivateProfileIntW(L"peek", L"explorer", 1, config) == 0) return;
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
        bool ok = bind(w, id, config, keys[id - 1].key, keys[id - 1].fallback, shell);
        if (id == 1) launcherKey = ok;
    }
    // Win+Tab opens Windows' Task View. With `[windows] disableSnap=1` it opens our overview whatever the overview chord is
    // (id 7); when the overview chord already is Win+Tab (Mod+Tab with modifier=win) there is nothing to add.
    unbind(w, 7);
    if (!safemode::active() && GetPrivateProfileIntW(L"windows", L"disableSnap", 0, config) != 0) {
        UINT mods = 0, vk = 0;
        bool covered = parseHotkey(ini(config, L"keys", L"overview", L"Mod+Tab"), mods, vk, modifierFor(config, shell)) && vk == VK_TAB &&
                       (mods & ~(UINT)MOD_NOREPEAT) == MOD_WIN;
        if (!covered && !(shell ? RegisterHotKey(w, 7, MOD_WIN | MOD_NOREPEAT, VK_TAB) : winkeys::add(w, 7, MOD_WIN, VK_TAB)))
            startupLog(Host{w, config, FALSE}, L"NotNow Shell: Win+Tab could not be taken from Task View");
    }
    unbind(w, 8);
    bind(w, 8, config, L"run", L"Mod+R", shell); // the Run window replaces Windows' own
    unbind(w, 9);
    bind(w, 9, config, L"snip", L"Mod+Shift+S", shell); // the screenshot tool replaces the Snipping Tool
    // The same tool on a key of its own (PrintScreen): an ordinary hotkey, no Win chord and no keyboard hook, so it also works where
    // the hook is off or blind: a fullscreen game (the hook is removed on purpose) and windows run as administrator.
    unbind(w, 13);
    bind(w, 13, config, L"snipKey", L"PrintScreen", shell);
    unbind(w, 14);
    bind(w, 14, config, L"terminal", L"Mod+Enter", shell); // NotNow Terminal
    unbind(w, 10);
    bind(w, 10, config, L"files", L"Mod+E", shell); // Win+E opens the chosen file manager, not Explorer
    bindBlocked(w, config, shell);
    bindPeek(w, config, shell);
    bindActions(w, config, shell);
    syncActionsVerb(config);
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
// ---- File search: NotNowIndex.exe answers over a pipe; replies arrive asynchronously ---------------------------------
static constexpr UINT FilesReady = WM_APP + 77;
static bool fileSearch = true;
static std::atomic<unsigned> fileGeneration{0};
static std::atomic<unsigned> helperGeneration{0};
static std::mutex fileReplyLock;
static ULONGLONG helperStarted = 0;
struct FileReply {
    HWND target = nullptr;
    std::wstring query;
    unsigned generation = 0;
    fileindex::Reply reply;
    bool answered = false, content = false;
};
static void cancelFileRequests() {
    std::lock_guard<std::mutex> lock(fileReplyLock);
    ++fileGeneration;
    ++helperGeneration;
    if (!window) return;
    MSG message;
    while (PeekMessageW(&message, window, FilesReady, FilesReady, PM_REMOVE)) delete (FileReply*)message.lParam;
}
struct HelperRequest {
    std::wstring config;
    unsigned generation;
};
static constexpr UINT_PTR ContentTimer = 8; // content search starts a moment after the last key
static std::wstring pendingContent;
static bool contentPending = false;
static std::vector<history::Record> recentFiles; // files opened from the launcher (own list: apps keep their history)
static bool recentFilesLoaded = false;
static std::wstring recentFilesPath() { return std::wstring(host.config) + L".files.history.ini"; }
static void loadRecentFiles() {
    if (recentFilesLoaded) return;
    recentFilesLoaded = true;
    recentFiles = history::load(recentFilesPath());
}
static int fileState = 0; // last state the helper reported: 0 unknown / off, 1 building, 2 ready
// Work for the thread pool; the environment pins this DLL until the callback has returned, so Stop() can unload safely.
static bool submitPinned(PTP_SIMPLE_CALLBACK callback, void* context) {
    static TP_CALLBACK_ENVIRON environment = [] {
        TP_CALLBACK_ENVIRON value;
        InitializeThreadpoolEnvironment(&value);
        HMODULE module = nullptr;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(&submitPinned), &module))
            SetThreadpoolCallbackLibrary(&value, module);
        return value;
    }();
    return TrySubmitThreadpoolCallback(callback, context, &environment) != 0;
}
static void ensureIndexHelper() {
    if (!fileSearch || GetTickCount64() - helperStarted < 30000) return;
    helperStarted = GetTickCount64();
    auto config = new HelperRequest{host.config, helperGeneration.load()};
    if (GetPrivateProfileIntW(L"launcher", L"fileIndexMft", 0, host.config)) config->config.insert(0, L"\x01"); // elevated start asked for
    if (!submitPinned([](PTP_CALLBACK_INSTANCE, void* context) {
            std::unique_ptr<HelperRequest> config((HelperRequest*)context);
            bool elevated = !config->config.empty() && config->config[0] == L'\x01';
            if (elevated) config->config.erase(0, 1);
            fileindex::Reply status;
            if (!fileindex::status(status, &helperGeneration, config->generation) && helperGeneration == config->generation) {
                wchar_t path[MAX_PATH];
                GetModuleFileNameW(nullptr, path, MAX_PATH);
                std::wstring directory = path;
                directory.resize(directory.find_last_of(L"\\/"));
                // Administrator rights read the master file table; declined at the prompt, a normal start follows.
                if (!(elevated && fileindex::start(directory, config->config, true))) fileindex::start(directory, config->config);
            }
        }, config))
        delete config;
}
static void requestFiles(const std::wstring& query, bool content = false) {
    auto work = new FileReply;
    work->target = window;
    work->query = query;
    work->content = content;
    work->generation = ++fileGeneration;
    if (!submitPinned([](PTP_CALLBACK_INSTANCE, void* context) {
            std::unique_ptr<FileReply> work((FileReply*)context);
            work->answered = fileindex::query(work->query, work->content ? 40 : 60, work->reply, work->content, 1500,
                                              &fileGeneration, work->generation);
            std::lock_guard<std::mutex> lock(fileReplyLock);
            if (work->generation == fileGeneration && work->target == window &&
                PostMessageW(work->target, FilesReady, 0, (LPARAM)work.get())) work.release();
        }, work))
        delete work;
}
static void filter(bool keepSelection) {
    if (settingsPage.active) { fitHeight(); return; }
    std::wstring preservedTarget;
    if (keepSelection && selected >= 0 && selected < (int)results.size())
        preservedTarget = entry(results[selected]).target;
    if (renameTab >= 0) { // the box holds a tab name, not a search
        ++fileGeneration;
        results.clear();
        hits.clear();
        specials.clear();
        selected = scroll = 0;
        InvalidateRect(window, nullptr, FALSE);
        return;
    }
    auto raw = queryText();
    // "? text" searches the web, "c text" the contents of text files.
    int only = 0;
    std::wstring fileText = raw;
    specials.clear();
    if (raw.size() >= 2 && (raw[0] == L'c' || raw[0] == L'C') && raw[1] == L' ') { // "c text": file contents
        only = 5;
        fileText = raw.substr(2);
    } else if (raw.size() > 2 && raw[0] == L'?' && raw[1] == L' ') { // "? text": web search only
        only = 4;
        fileText.clear();
        App web;
        web.special = 2;
        web.target = lq::webUrl(webPattern, raw.substr(2));
        web.name = std::wstring(tr::pick(L"Search the web for ", L"Искать в сети: ")) + raw.substr(2);
        web.folded = searchFold(web.name);
        web.detail = tr::pick(L"Web search · Enter opens the browser", L"Веб-поиск · Enter открывает браузер");
        if (!web.target.empty()) specials.push_back(std::move(web));
    } else if (calculatorOn && tabKind() == CatAll) {
        double value = 0;
        std::wstring converted, answer, note, emojiWords;
        SYSTEMTIME clock;
        GetLocalTime(&clock);
        lq::Civil now{clock.wYear, clock.wMonth, clock.wDay, clock.wHour, clock.wMinute};
        auto add = [&](int kind, std::wstring name, std::wstring target, std::wstring detail) {
            App row;
            row.special = kind;
            row.name = std::move(name);
            row.target = std::move(target);
            row.folded = searchFold(row.name);
            row.detail = std::move(detail);
            specials.push_back(std::move(row));
        };
        auto copies = [](const wchar_t* en, const wchar_t* ru) { return std::wstring(tr::pick(en, ru)) + tr::pick(L" · Enter copies the result", L" · Enter копирует результат"); };
        if (lq::convert(raw, converted)) add(1, L"= " + converted, converted, copies(L"Calculator", L"Калькулятор"));
        else if (lq::percent(raw, answer)) add(1, L"= " + answer, answer, copies(L"Percentage", L"Проценты"));
        else if (lq::whenIs(raw, now, tr::russian(), answer)) add(1, answer, answer, copies(L"Date", L"Дата"));
        else if (lq::Calculator::evaluate(raw, value)) {
            answer = lq::formatNumber(value);
            add(1, L"= " + answer, answer, copies(L"Calculator", L"Калькулятор"));
        }
        if (lq::emojiQuery(raw, emojiWords))
            for (auto* e : lq::emojiFind(emojiWords)) {
                std::wstring label; // the first key word in the script of the interface
                for (auto& w : lq::words(e->keys))
                    if ((w[0] >= 0x400 && w[0] < 0x500) == tr::russian()) { label = w; break; }
                add(6, label, e->glyph, copies(L"Emoji", L"Эмодзи"));
            }
        if (lq::noteText(raw, note))
            add(4, std::wstring(tr::pick(L"Save note: ", L"Сохранить заметку: ")) + note, note,
                tr::pick(L"Notes · Enter adds it to the notes file in Documents", L"Заметки · Enter добавляет в файл заметок в «Документах»"));
        else if (lq::notesOpen(raw))
            add(5, tr::pick(L"Open the notes file", L"Открыть файл заметок"), L"", tr::pick(L"Notes · Enter opens it", L"Заметки · Enter открывает файл"));
    }
    while (!fileText.empty() && iswspace(fileText.back())) fileText.pop_back();
    auto query = searchFold(only ? std::wstring() : raw);
    int tabNow = tabKind();
    bool filesAllowed = tabNow == CatAll || tabNow == CatFiles;
    bool wantFiles = fileSearch && !settingsPage.active && only != 4 && only != 5 && fileText.size() >= 2 && filesAllowed;
    bool wantContent = fileSearch && only == 5 && fileText.size() >= 2 && filesAllowed;
    bool recentView = false; // the Files tab with an empty box: files opened from here lately
    if (wantContent) {
        auto marker = L"\x01" + fileText;
        contentPending = hitsQuery != marker;
        if (contentPending) {
            pendingContent = fileText;
            SetTimer(window, ContentTimer, 350, nullptr);
        }
        if (hits.size() && !hits[0].file) hits.clear();
        App row;
        row.special = 3;
        row.name = contentPending ? std::wstring(tr::pick(L"Searching file contents…", L"Ищу в содержимом файлов…"))
                   : std::wstring(tr::pick(L"Nothing found in file contents", L"В содержимом файлов ничего не найдено"));
        row.detail = tr::pick(L"Text files in your folders · c text", L"Текстовые файлы в ваших папках · c текст");
        row.folded = searchFold(row.name);
        if (hits.empty()) specials.push_back(std::move(row));
    } else if (wantFiles) {
        contentPending = false;
        KillTimer(window, ContentTimer);
        if (hitsQuery != fileText) requestFiles(fileText);
    } else {
        contentPending = false;
        KillTimer(window, ContentTimer);
        if (only == 5) { // "c " alone: say what the prefix does
            App row;
            row.special = 3;
            row.name = tr::pick(L"Type text to look for inside files", L"Введите текст для поиска внутри файлов");
            row.detail = tr::pick(L"c text · text files in your folders", L"c текст · текстовые файлы в ваших папках");
            row.folded = searchFold(row.name);
            specials.push_back(std::move(row));
        }
        ++fileGeneration; // an answer still on its way is stale now
        hits.clear();
        hitsQuery.clear();
        if (tabNow == CatFiles && !only && raw.empty()) {
            recentView = true;
            loadRecentFiles();
            auto newest = recentFiles;
            std::stable_sort(newest.begin(), newest.end(), [](auto& a, auto& b) { return a.last > b.last; });
            for (auto& r : newest) {
                if (hits.size() >= 30) break;
                auto attributes = GetFileAttributesW(r.target.c_str());
                if (attributes == INVALID_FILE_ATTRIBUTES) continue;
                App hit;
                auto cut = r.target.find_last_of(L'\\');
                hit.name = r.target.substr(cut == std::wstring::npos ? 0 : cut + 1);
                hit.detail = cut == std::wstring::npos ? L"" : r.target.substr(0, cut == 2 ? 3 : cut);
                hit.target = r.target;
                hit.folded = searchFold(hit.name);
                hit.file = true;
                hit.dir = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                hit.last = r.last;
                hit.uses = r.uses;
                hits.push_back(std::move(hit));
            }
        }
    }
    std::vector<std::pair<int, size_t>> scored;
    bool browsing = query.empty();
    int kind = tabKind();
    // The empty "All" tab is a start page: what is pinned and what was used lately. The full list is the Programs tab.
    bool startPage = browsing && kind == CatAll;
    if (startPage) {
        startPage = false;
        for (auto& app : apps)
            if (!systemRow(app) && !app.hidden && (app.pinned || app.last)) startPage = true;
    }
    for (size_t i = 0; i < apps.size() && !only && kind != CatFiles; ++i) {
        if (!inTab(apps[i])) continue;
        if (browsing && apps[i].hidden) continue; // hidden apps only come back through search
        if (browsing && kind != CatCustom && systemRow(apps[i])) continue; // settings rows are for search and the gear
        if (startPage && !apps[i].pinned && !apps[i].last) continue;
        auto s = appMatch(apps[i].folded, query);
        if (!apps[i].aliasFolded.empty()) s = std::max(s, appMatch(apps[i].aliasFolded, query));
        // Programs and games come before NotNow Shell's own actions that match equally well.
        if (s >= 0 && !browsing && apps[i].target.rfind(L"action:", 0) == 0) s = std::max(0, s - 150);
        if (s >= 0) scored.push_back({s, i});
    }
    std::stable_sort(scored.begin(), scored.end(), [browsing](auto a, auto b) {
        if (a.first != b.first) return a.first > b.first;
        if (browsing && apps[a.second].pinned != apps[b.second].pinned) return apps[a.second].pinned;
        if (apps[a.second].last != apps[b.second].last) return apps[a.second].last > apps[b.second].last;
        return apps[a.second].uses > apps[b.second].uses;
    });
    results.clear();
    for (size_t i = 0; i < specials.size(); ++i) results.push_back(apps.size() + hits.size() + i);
    // With files on the way the apps keep the first rows (at most a handful) and the files follow.
    size_t appLimit = wantFiles && !only ? 8 : startPage ? 12 : 300;
    for (auto p : scored) {
        results.push_back(p.second);
        if (results.size() <= (size_t)maxResults) requestIcon(apps[p.second].target);
        if (results.size() >= appLimit + specials.size()) break;
    }
    if (wantFiles || wantContent || recentView)
        for (size_t i = 0; i < hits.size() && results.size() < 300; ++i) {
            results.push_back(apps.size() + i);
            if (results.size() <= (size_t)maxResults) requestIcon(hits[i].target);
        }
    if (keepSelection && !preservedTarget.empty()) {
        bool found = false;
        for (size_t i = 0; i < results.size(); ++i) {
            if (entry(results[i]).target == preservedTarget) {
                selected = (int)i;
                found = true;
                break;
            }
        }
        if (!found && selected >= (int)results.size()) selected = 0;
    } else if (!keepSelection || selected >= (int)results.size()) {
        selected = 0;
        scroll = 0;
    }
    ensureVisible();
    fitHeight();
    animKick();
    InvalidateRect(window, nullptr, FALSE);
}
static void revealFile(const std::wstring& path) {
    auto folder = path.substr(0, path.find_last_of(L'\\'));
    // Without Explorer as the shell explorer.exe would start a new desktop: NotNow Files opens the folder then.
    if (host.shell) run(window, L"NotNowFiles.exe", (L"--config \"" + std::wstring(host.config) + L"\" \"" + folder + L"\"").c_str());
    else run(window, L"explorer.exe", (L"/select,\"" + path + L"\"").c_str());
}
static void copyText(const std::wstring& text) {
    if (!OpenClipboard(window)) return;
    EmptyClipboard();
    if (auto memory = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t))) {
        if (auto data = (wchar_t*)GlobalLock(memory)) {
            memcpy(data, text.c_str(), (text.size() + 1) * sizeof(wchar_t));
            GlobalUnlock(memory);
            if (!SetClipboardData(CF_UNICODETEXT, memory)) GlobalFree(memory);
        } else
            GlobalFree(memory);
    }
    CloseClipboard();
}
// The notes file: one line per note, "[date time] text", in the user's Documents folder (the "note ..." row of the search box).
static std::wstring notesPath() {
    PWSTR folder = nullptr;
    std::wstring path;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &folder)) && folder) path = std::wstring(folder) + L"\\NotNow-notes.txt";
    CoTaskMemFree(folder);
    return path;
}
static void saveNote(const std::wstring& text) {
    auto path = notesPath();
    if (path.empty()) return;
    SYSTEMTIME clock;
    GetLocalTime(&clock);
    auto line = lq::noteLine({clock.wYear, clock.wMonth, clock.wDay, clock.wHour, clock.wMinute}, text);
    std::string utf8((size_t)WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int)line.size(), nullptr, 0, nullptr, nullptr), '\0');
    WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int)line.size(), utf8.data(), (int)utf8.size(), nullptr, nullptr);
    HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER size{};
    GetFileSizeEx(file, &size);
    DWORD put = 0;
    if (!size.QuadPart) WriteFile(file, "\xEF\xBB\xBF", 3, &put, nullptr); // a new file: UTF-8 with a BOM, so Notepad reads Cyrillic
    WriteFile(file, utf8.data(), (DWORD)utf8.size(), &put, nullptr);
    CloseHandle(file);
}
static void execute() {
    if (!results.empty() && entry(results[selected]).special) {
        auto row = entry(results[selected]); // a copy
        if (row.special == 3) return; // a status row
        if (row.special == 1 || row.special == 6) copyText(row.target);
        else if (row.special == 4) saveNote(row.target);
        else if (row.special == 5) {
            auto path = notesPath();
            if (!path.empty() && GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) saveNote(L"");
            if (!path.empty()) run(window, path);
        }
        else run(window, row.target);
        hideWindow();
        return;
    }
    if (!results.empty() && entry(results[selected]).file) {
        auto hit = entry(results[selected]); // a copy: filter() may replace the hits
        bool ctrl = GetKeyState(VK_CONTROL) < 0, alt = GetKeyState(VK_MENU) < 0;
        loadRecentFiles();
        history::record(recentFiles, hit.target);
        history::save(recentFilesPath(), recentFiles);
        if (alt) copyText(hit.target);
        else if (ctrl) revealFile(hit.target);
        else if (hit.dir && host.shell)
            run(window, L"NotNowFiles.exe", (L"--config \"" + std::wstring(host.config) + L"\" \"" + hit.target + L"\"").c_str());
        else
            run(window, hit.target); // worker thread; a failure comes back as EV_LAUNCH_FAILED
        hideWindow();
        return;
    }
    if (!results.empty()) {
        auto target = apps[results[selected]].target;
        if (target == L"action:settings") { openSettings(); return; }
        if (target == L"action:group-windows") {
            if(menuOpen)return;
            menuOpen=true;animKick();
            fallbackGroups.manage(device,host,window);
            menuOpen=false;hideWindow();return;
        }
        auto arguments = L"--config \"" + std::wstring(host.config) + L"\"";
        bool launched = false;
        if (target.rfind(L"action:", 0) == 0) {
            int action = target == L"action:ribbon-previous" ? FocusPrevious
                         : target == L"action:ribbon-next" ? FocusNext
                         : target == L"action:save-layout" ? SaveTilingLayout
                         : target == L"action:restore-layout" ? RestoreTilingLayout
                         : target == L"action:files"      ? OpenFiles
                         : target == L"action:sound"    ? OpenSound
                         : target == L"action:network"  ? OpenNetwork
                         : target == L"action:power"    ? OpenPower
                         : target == L"action:settings" ? ShowSettings
                                                        : 0;
            if (action) launched = PostMessageW(host.window, EV_COMMAND, action, 0) != 0;
        } else if (target.rfind(L"store:", 0) == 0) {
            auto activation = L"--activate \"" + target.substr(6) + L"\" --language " + (tr::russian() ? L"ru" : L"en");
            launched = run(window, L"NotNowApps.exe", activation.c_str());
        } else
            launched = run(window, target, target == L"NotNowFiles.exe" ? arguments.c_str() : nullptr);
        if (launched && GetPrivateProfileIntW(L"launcher", L"history", 1, host.config)) {
            history::record(recent, target);
            history::save(std::wstring(host.config) + L".history.ini", recent);
            for (auto& app : apps)
                if (app.target == target)
                    for (auto& entry : recent)
                        if (entry.target == target) {
                            app.uses = entry.uses;
                            app.last = entry.last;
                            break;
                        }
        }
    } else {
        auto s = queryText();
        if (!s.empty()) {
            // Explicit input may be a URL, executable, or quoted command with arguments.
            int argc = 0;
            auto argv = CommandLineToArgvW(s.c_str(), &argc);
            if (argv && argc) {
                auto file = std::wstring(argv[0]);
                std::wstring args;
                for (int i = 1; i < argc; ++i) {
                    if (i > 1) args += L" ";
                    args += quoteArgument(argv[i]);
                }
                run(window, file, args.empty() ? nullptr : args.c_str()); // worker thread; a failure comes back as EV_LAUNCH_FAILED
            }
            if (argv) LocalFree(argv);
        }
    }
    hideWindow();
}
static void open(bool force = false) {
    if (!force && settingsPage.active) {
        settingsPage.leave();
        showQuery(true);
        force = true;
    }
    if (IsWindowVisible(window) && wantShown && !force) {
        hideWindow();
        return;
    }
    if (GetTickCount64() - builtAt > (ULONGLONG)number(host.config, L"launcher", L"refreshSeconds", 60, 5, 3600) * 1000)
        indexed = false;
    if (indexed && (memoryActionsIncluded != tilememory::enabled(host.config) || ribbonActionsIncluded != ribbonActionsEnabled() ||
        groupActionsIncluded != (ini(host.config,L"windows",L"layout")==L"groups" && GetPrivateProfileIntW(L"modules",L"windows",1,host.config)))) compose();
    indexApps();
    ensureIndexHelper();
    POINT pt;
    GetCursorPos(&pt);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &mi);
    renameTab = -1;
    loadTabs();
    tab = 0;
    int width = MulDiv((int)(number(host.config, L"launcher", L"width", 560, 420, 900) * std::max(1.f, ui::font::Percent / 100.f)), dpi, 96), height = listTop() + maxResults * row + MulDiv(8, dpi, 96) + footerHeight();
    width = std::min<int>(width, mi.rcWork.right - mi.rcWork.left - 24);
    height = std::min<int>(height, mi.rcWork.bottom - mi.rcWork.top - 24);
    baseX = mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - width) / 2;
    baseY = mi.rcWork.top + std::max<int>(12, (mi.rcWork.bottom - mi.rcWork.top - height) / 3);
    if (!IsWindowVisible(window)) shown = 0;
    wantShown = true;
    applyWindowAnim();
    SetWindowPos(window, HWND_TOPMOST, baseX, baseY, width, height, SWP_SHOWWINDOW);
    applyWindowAnim();
    setQuery(L"");
    filter();
    animSnap();
    animKick();
    SetForegroundWindow(window);
    focusQuery();
}
static void openSettings(int group) {
    if (!device.factories()) {
        run(window, L"notepad.exe", (L"\"" + std::wstring(host.config) + L"\"").c_str());
        return;
    }
    settingsPage.enter(group);
    open(true);
    showQuery(false);
    SetFocus(window);
    fitHeight();
    animKick();
}
static void finishSettings() {
    showQuery(true);
    setQuery(L"");
    indexApps();
    filter();
    focusQuery();
    animKick();
}
// Footer: the keys that matter for the selected row.
static std::wstring hintText() {
    if (renameTab >= 0) return tr::pick(L"Type a name · Enter save · Esc cancel", L"Введите имя · Enter сохранить · Esc отмена");
    if (plusOver) return tabsFull() ? tr::pick(L"No room for more tabs", L"Для новых вкладок нет места") : tr::pick(L"New tab · Ctrl+T", L"Новая вкладка · Ctrl+T");
    if (terminalOver) return tr::pick(L"Terminal · Ctrl+Shift+T · right click: as administrator", L"Терминал · Ctrl+Shift+T · правый клик: от администратора");
    if (gearOver) return tr::pick(L"Settings · Ctrl+,", L"Настройки · Ctrl+,");
    if (powerOver) return tr::pick(L"Lock, sleep, restart, shut down · Ctrl+P", L"Блокировка, сон, перезагрузка, выключение · Ctrl+P");
    if (!results.empty() && selected >= 0 && selected < (int)results.size()) {
        auto& row = entry(results[selected]);
        if (row.file)
            return tr::pick(L"Enter open · Ctrl+Enter folder · Alt+Enter path · Esc close",
                            L"Enter открыть · Ctrl+Enter папка · Alt+Enter путь · Esc закрыть");
        if (row.special == 1 || row.special == 6) return tr::pick(L"Enter copies the result · Esc close", L"Enter копирует результат · Esc закрыть");
        if (row.special == 4) return tr::pick(L"Enter saves the note · Esc close", L"Enter сохраняет заметку · Esc закрыть");
        if (row.special == 5) return tr::pick(L"Enter opens the notes file · Esc close", L"Enter открывает файл заметок · Esc закрыть");
        if (row.file && !row.detail.empty() && !row.dir && hitsQuery.size() && hitsQuery[0] == L'\x01')
            return tr::pick(L"Enter open · Ctrl+Enter folder · Alt+Enter path · Esc close", L"Enter открыть · Ctrl+Enter папка · Alt+Enter путь · Esc закрыть");
    }
    if (queryEmpty())
        return tr::pick(L"? web search · c text in files · Tab category · Esc close", L"? — в сети · c — в файлах · Tab — вкладка · Esc — закрыть");
    return tr::get(tr::Hints);
}
static const wchar_t* kindOf(const std::wstring& target) {
    if (target.rfind(L"action:", 0) == 0) return tr::get(tr::KindAction);
    if (target.rfind(L"ms-settings:", 0) == 0) return tr::get(tr::KindWinSettings);
    if (target.rfind(L"store:", 0) == 0) return tr::get(tr::KindStore);
    auto dot = target.find_last_of(L'.');
    if (dot != std::wstring::npos && _wcsicmp(target.c_str() + dot, L".url") == 0) return tr::get(tr::KindLink);
    return tr::get(tr::KindApp);
}
static void drawName(ID2D1RenderTarget* rt, const std::wstring& name, const std::wstring& folded, const std::wstring& query,
                     const RECT& box, float size, D2D1_COLOR_F base, D2D1_COLOR_F highlight) {
    IDWriteTextFormat* format = nullptr;
    if (FAILED(device.write->CreateTextFormat(fontFace.c_str(), nullptr, DWRITE_FONT_WEIGHT_MEDIUM,
                                              DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"", &format)))
        return;
    format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    IDWriteTextLayout* layout = nullptr;
    device.write->CreateTextLayout(name.c_str(), (UINT32)name.size(), format, (float)(box.right - box.left),
                                   (float)(box.bottom - box.top), &layout);
    ID2D1SolidColorBrush *baseBrush = nullptr, *accentBrush = nullptr;
    rt->CreateSolidColorBrush(base, &baseBrush);
    rt->CreateSolidColorBrush(highlight, &accentBrush);
    if (layout && baseBrush && accentBrush) {
        // Folding keeps lengths for ordinary text; skip highlighting when it does not.
        if (folded.size() == name.size())
            for (auto position : matchPositions(folded, query)) {
                DWRITE_TEXT_RANGE range{(UINT32)position, 1};
                layout->SetDrawingEffect(accentBrush, range);
                layout->SetFontWeight(DWRITE_FONT_WEIGHT_SEMI_BOLD, range);
            }
        rt->DrawTextLayout(D2D1::Point2F((float)box.left, (float)box.top), layout, baseBrush,
                           D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    render::release(accentBrush);
    render::release(baseBrush);
    render::release(layout);
    render::release(format);
}
// Secondary text gets a little more ink on glass: the backdrop behind it is lighter and busier than a flat card.
static float soft(float alpha) { return flyout.on ? std::min(1.f, alpha + .2f) : alpha; }
static void endTarget() {
    if (flyout.on) flyout.end();
    else target.end();
}
// ---- the search box of the glass launcher (textfield::Field drawn with Direct2D/DirectWrite) --------------------------
// Same place the native EDIT occupies (see WM_SIZE).
static RECT fieldRect() {
    RECT r;
    GetClientRect(window, &r);
    int h = MulDiv(30, dpi, 96), left = MulDiv(52, dpi, 96);
    return {left, (headerHeight() - h) / 2, r.right - MulDiv(124, dpi, 96), (headerHeight() - h) / 2 + h};
}
static IDWriteTextLayout* fieldLayout(float s, float height) {
    IDWriteTextFormat* format = nullptr;
    IDWriteTextLayout* layout = nullptr;
    if (!device.write || FAILED(device.write->CreateTextFormat(fontFace.c_str(), nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                                               DWRITE_FONT_STRETCH_NORMAL, 18.f * s, L"", &format)))
        return nullptr;
    format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    device.write->CreateTextLayout(field.text.c_str(), (UINT32)field.text.size(), format, 100000.f, height, &layout);
    render::release(format);
    return layout;
}
// Caret position in UTF-16 units for a point in client coordinates.
static size_t fieldPositionAt(int x, int y) {
    RECT fr = fieldRect();
    float s = dpi / 96.f;
    auto layout = fieldLayout(s, (float)(fr.bottom - fr.top));
    if (!layout) return field.caret;
    BOOL trailing = FALSE, inside = FALSE;
    DWRITE_HIT_TEST_METRICS m{};
    layout->HitTestPoint((float)(x - fr.left) + fieldScroll, (float)(y - fr.top), &trailing, &inside, &m);
    render::release(layout);
    size_t at = m.textPosition + (trailing ? m.length : 0);
    return std::min(at, field.text.size());
}
static void drawField(ID2D1RenderTarget* rt, float s) {
    if (!glassOn || !fieldVisible) return;
    RECT fr = fieldRect();
    float width = (float)(fr.right - fr.left), height = (float)(fr.bottom - fr.top);
    auto layout = fieldLayout(s, height);
    if (!layout) return;
    float caretX = 0, caretY = 0;
    DWRITE_HIT_TEST_METRICS caret{};
    layout->HitTestTextPosition((UINT32)field.caret, FALSE, &caretX, &caretY, &caret);
    DWRITE_TEXT_METRICS total{};
    layout->GetMetrics(&total);
    float pad = 2 * s;
    if (total.widthIncludingTrailingWhitespace <= width - pad) fieldScroll = 0;
    else {
        if (caretX - fieldScroll > width - pad) fieldScroll = caretX - (width - pad);
        if (caretX - fieldScroll < 0) fieldScroll = caretX;
        fieldScroll = std::clamp(fieldScroll, 0.f, std::max(0.f, total.widthIncludingTrailingWhitespace - (width - pad)));
    }
    rt->PushAxisAlignedClip(D2D1::RectF((float)fr.left, (float)fr.top, (float)fr.right, (float)fr.bottom), D2D1_ANTIALIAS_MODE_ALIASED);
    float ox = fr.left - fieldScroll, oy = (float)fr.top;
    if (field.hasSelection()) {
        UINT32 count = 0;
        layout->HitTestTextRange((UINT32)field.begin(), (UINT32)(field.end() - field.begin()), 0, 0, nullptr, 0, &count);
        std::vector<DWRITE_HIT_TEST_METRICS> boxes(count);
        if (count && SUCCEEDED(layout->HitTestTextRange((UINT32)field.begin(), (UINT32)(field.end() - field.begin()), 0, 0, boxes.data(), count, &count)))
            for (auto& b : boxes)
                render::fillRound(rt, D2D1::RectF(ox + b.left, oy + b.top, ox + b.left + b.width, oy + b.top + b.height), 3 * s,
                                  render::color(theme.accent, .38f));
    }
    if (field.text.empty())
        render::text(rt, device.write, tr::get(tr::SearchPlaceholder), fr, fontFace.c_str(), ui::font::scaled(18) * s, DWRITE_FONT_WEIGHT_NORMAL, render::color(theme.fg, soft(.45f)));
    else {
        ID2D1SolidColorBrush* ink = nullptr;
        rt->CreateSolidColorBrush(render::color(theme.fg), &ink);
        if (ink) rt->DrawTextLayout(D2D1::Point2F(ox, oy), layout, ink, D2D1_DRAW_TEXT_OPTIONS_NONE);
        render::release(ink);
    }
    bool blinkOn = ((GetTickCount64() - fieldInput) / 530) % 2 == 0;
    if (blinkOn && GetFocus() == window && !field.hasSelection()) {
        float h = caret.height > 0 ? caret.height : 22 * s, y = caret.height > 0 ? caretY : (height - h) / 2;
        render::fillRound(rt, D2D1::RectF(ox + caretX, oy + y, ox + caretX + std::max(1.5f, 1.5f * s), oy + y + h), 0, render::color(theme.fg));
    }
    rt->PopAxisAlignedClip();
    render::release(layout);
}
static bool drawDirect() {
    ID2D1RenderTarget* rt = flyout.on ? (ID2D1RenderTarget*)flyout.begin(device, window, glassOpacity, theme.bg, dpi / 96.f) : target.begin(device, window);
    if (!rt) return false;
    RECT r;
    GetClientRect(window, &r);
    if (settingsPage.active) {
        settingsPage.cardDrawn = flyout.on;
        settingsPage.draw(rt, r);
        endTarget();
        return true;
    }
    bool returning = settingsPage.returning && settingsPage.transition < 1.f;
    if (returning) {
        auto amount = ui::ease(settingsPage.transition);
        rt->SetTransform(D2D1::Matrix3x2F::Translation((1 - amount) * ui::space::Large * dpi / 96.f, 0));
        rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                           D2D1::IdentityMatrix(), amount, nullptr, D2D1_LAYER_OPTIONS_INITIALIZE_FOR_CLEARTYPE), nullptr);
    }
    float s = dpi / 96.f;
    auto face = fontFace.c_str();
    auto write = device.write;
    if (!flyout.on) rt->Clear(render::color(theme.bg));
    // Search glyph left of the edit box, divider under the header.
    ID2D1SolidColorBrush* muted = nullptr;
    rt->CreateSolidColorBrush(render::color(theme.fg, .55f), &muted);
    if (muted) {
        float cx = 30 * s, cy = headerHeight() / 2.f - 1 * s;
        rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 7 * s, 7 * s), muted, 1.8f * s);
        rt->DrawLine(D2D1::Point2F(cx + 5 * s, cy + 5 * s), D2D1::Point2F(cx + 10 * s, cy + 10 * s), muted, 1.8f * s);
    }
    render::release(muted);
    drawField(rt, s);
    RECT badge{r.right - (LONG)(110 * s), (LONG)(20 * s), r.right - (LONG)(20 * s), headerHeight() - (LONG)(20 * s)};
    render::fillRound(rt, render::rect(badge), ui::radius::Chip * s, render::color(theme.fg, .06f));
    render::text(rt, write, hotkeyLabel, badge, monoFont.c_str(), ui::font::scaled(11) * s,
                 DWRITE_FONT_WEIGHT_MEDIUM, render::color(theme.fg, soft(.7f)), DWRITE_TEXT_ALIGNMENT_CENTER);
    render::fillRound(rt, D2D1::RectF(0, (float)headerHeight(), (float)r.right, headerHeight() + 1.f), 0,
                      render::color(theme.fg, .08f));
    auto shadeAt = [&](float amount, const D2D1_RECT_F& box, float rad) { // the dark layer of a held element
        if (amount > .001f) render::fillRound(rt, box, rad, render::color(RGB(0, 0, 0), motion::pressDark(amount)));
    };
    for (int i = 0; i < (int)tabs.size(); ++i) {
        auto chip = tabRect(i);
        bool on = i == tab;
        if (i == 0) // the pill glides between tabs
            render::fillRound(rt, ui::pressedBox(D2D1::RectF(tabX, (float)chip.top, tabX + tabW, (float)chip.bottom), press.of(tab), s),
                              ui::radius::Chip * s, render::color(theme.accent, .18f));
        shadeAt(press.of(i), ui::pressedBox(render::rect(chip), press.of(i), s), ui::radius::Chip * s);
        if (i == renameTab) // the name is being typed: the chip becomes an input
            render::strokeRound(rt, render::rect(chip), ui::radius::Chip * s, render::color(theme.accent, .8f), 1.5f * s);
        render::text(rt, write, tabShownLabel(i, chip.right - chip.left), chip, face, ui::font::scaled(12.5f) * s, on ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_MEDIUM,
                     on ? render::color(theme.accent) : render::color(theme.fg, soft(.72f)), DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    auto query = searchFold(queryText());
    int top = listTop();
    int scrolled = (int)lroundf(scrollPos * row);
    int listBottom = std::min<int>(top + maxResults * row, r.bottom - footerHeight());
    auto row_ = [&](int i) { return RECT{(LONG)(8 * s), top + i * row - scrolled, r.right - (LONG)(8 * s), top + (i + 1) * row - scrolled}; };
    // clarity: the selection bar is solid accent; `lit` (0..1, how much of the row it covers) turns that row's ink white
    float lit = 0.f;
    auto litInk = [&](D2D1_COLOR_F normal) -> D2D1_COLOR_F {
        if (lit <= 0.f) return normal;
        auto on = render::color(skin::onAccent(theme.accent), normal.a);
        return D2D1::ColorF(normal.r + (on.r - normal.r) * lit, normal.g + (on.g - normal.g) * lit, normal.b + (on.b - normal.b) * lit, normal.a);
    };
    auto icon = [&](const RECT& line, const std::wstring& glyph, bool action, const std::wstring& appTarget = {}) {
        float size = 36 * s, x = line.left + 12 * s, y = (line.top + line.bottom - size) / 2;
        auto box = D2D1::RectF(x, y, x + size, y + size);
        if (!appTarget.empty())
            if (auto bitmap = iconBitmap(rt, appTarget)) {
                // [launcher] iconShape: as they are, or clipped to a corner radius (round / square / custom). An icon with a solid
                // white or black square background is the usual reason to ask for it.
                ID2D1BitmapBrush* brush = nullptr;
                auto bitmapSize = bitmap->GetSize();
                if (iconCorner >= 0 && bitmapSize.width > 0 && bitmapSize.height > 0 &&
                    SUCCEEDED(rt->CreateBitmapBrush(bitmap, D2D1::BitmapBrushProperties(D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR), &brush)) && brush) {
                    brush->SetTransform(D2D1::Matrix3x2F::Scale((box.right - box.left) / bitmapSize.width, (box.bottom - box.top) / bitmapSize.height) *
                                        D2D1::Matrix3x2F::Translation(box.left, box.top));
                    rt->FillRoundedRectangle(D2D1::RoundedRect(box, iconCorner * size, iconCorner * size), brush);
                    brush->Release();
                } else
                    rt->DrawBitmap(bitmap, box, 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                return;
            }
        bool system = appTarget.rfind(L"ms-settings:", 0) == 0;
        float tile = iconCorner >= 0 ? iconCorner * size : ui::radius::Button * s; // the tiles without an icon follow the same shape
        render::fillRound(rt, box, tile, litInk(action ? render::color(theme.accent, .12f) : render::color(theme.fg, .05f)));
        render::strokeRound(rt, box, tile, litInk(render::color(theme.fg, .10f)), 1.f);
        // NotNow Shell's own actions get a vector glyph instead of a letter.
        if ((action || system) && glyphs::draw(rt, device.d2dFactory, glyphs::kindOf(appTarget), box, s,
                                                 litInk(action ? render::color(theme.accent) : render::color(theme.fg, .85f))))
            return;
        RECT g{(LONG)x, (LONG)y, (LONG)(x + size), (LONG)(y + size)};
        render::text(rt, write, glyph, g, face, ui::font::scaled(15) * s, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                     litInk(action ? render::color(theme.accent) : render::color(theme.fg, .85f)), DWRITE_TEXT_ALIGNMENT_CENTER);
    };
    rt->PushAxisAlignedClip(D2D1::RectF(0, (float)top, (float)r.right, (float)listBottom), D2D1_ANTIALIAS_MODE_ALIASED);
    float barTop = top + selY - scrolled;
    if (!results.empty()) // the selection bar glides between rows
        render::fillRound(rt, ui::pressedBox(D2D1::RectF(8 * s, barTop, r.right - 8 * s, barTop + row), press.of(PressResult + selected), s), ui::radius::Row * s,
                          render::color(theme.accent, clarityLook ? 1.f : .14f));
    for (size_t i = 0; i < results.size(); ++i) {
        auto& app = entry(results[i]);
        auto line = row_((int)i);
        if (line.bottom < top || line.top > listBottom) continue;
        { float held = press.of(PressResult + (int)i); shadeAt(held, ui::pressedBox(render::rect(line), held, s), ui::radius::Row * s); }
        lit = clarityLook ? std::clamp((std::min((float)line.bottom, barTop + row) - std::max((float)line.top, barTop)) / row, 0.f, 1.f) : 0.f;
        if (!app.special) requestIcon(app.target);
        bool action = app.special || app.target.rfind(L"action:", 0) == 0;
        icon(line, app.special == 1 ? L"=" : app.special == 2 ? L"↗" : app.special == 3 ? L"…" : app.special == 6 ? app.target : app.special >= 4 ? L"✎" : app.name.empty() ? L"?" : std::wstring(1, (wchar_t)towupper(app.name[0])), action,
             app.special ? std::wstring() : app.target);
        int textLeft = line.left + (LONG)(62 * s), textRight = line.right - (LONG)(16 * s);
        int middle = (line.top + line.bottom) / 2;
        RECT name{textLeft, line.top + (LONG)(7 * s), textRight, middle + (LONG)(3 * s)};
        RECT kind{textLeft, middle + (LONG)(1 * s), textRight, line.bottom - (LONG)(7 * s)};
        auto subtitle = (app.file || app.special) ? app.detail : std::wstring(app.pinned ? tr::pick(L"Pinned · ", L"Закреплено · ") : app.hidden ? tr::pick(L"Hidden · ", L"Скрыто · ") : L"") + (app.category == CatGames ? tr::get(tr::KindGame) : kindOf(app.target));
        // A plain "Application" under nearly every row says nothing: such a row shows its name alone, centred.
        bool plain = subtitle.empty() || subtitle == tr::get(tr::KindApp);
        if (plain) name = RECT{textLeft, line.top, textRight, line.bottom};
        drawName(rt, app.name, app.folded, query, name, ui::font::scaled(15) * s, litInk(render::color(theme.fg)), litInk(render::color(theme.accent)));
        if (!plain) render::text(rt, write, subtitle, kind, face, ui::font::scaled(12) * s, DWRITE_FONT_WEIGHT_NORMAL, litInk(render::color(theme.fg, soft(.7f))));
    }
    lit = 0.f;
    rt->PopAxisAlignedClip();
    if (results.empty()) {
        auto line = row_(0);
        auto typed = queryText();
        bool noMatch = tabKind() == CatAll && !typed.empty(); // the typed text can still be run as a command
        icon(line, noMatch ? L"∅" : tabKind() == CatAll ? L"›" : L"∅", false);
        RECT label{line.left + (LONG)(62 * s), line.top, line.right - (LONG)(12 * s), line.bottom};
        if (noMatch) {
            int middle = (line.top + line.bottom) / 2;
            RECT name{label.left, line.top + (LONG)(7 * s), label.right, middle + (LONG)(3 * s)};
            RECT kind{label.left, middle + (LONG)(1 * s), label.right, line.bottom - (LONG)(7 * s)};
            render::text(rt, write, tr::get(tr::NoMatchTitle), name, face, ui::font::scaled(15) * s, DWRITE_FONT_WEIGHT_MEDIUM, render::color(theme.fg, .9f));
            render::text(rt, write, tr::format(tr::get(tr::RunQuoted), typed), kind, face, ui::font::scaled(12) * s, DWRITE_FONT_WEIGHT_NORMAL,
                         render::color(theme.fg, soft(.65f)));
        } else
            render::text(rt, write,
                         tabKind() != CatAll ? emptyTabText()
                                       : std::wstring(scanning ? tr::get(tr::Indexing) : tr::get(tr::TypeToSearch)),
                         label, face, ui::font::scaled(15) * s, DWRITE_FONT_WEIGHT_MEDIUM, render::color(theme.fg, .8f));
    }
    RECT footer{(LONG)(20 * s), r.bottom - footerHeight(), r.right - (LONG)(20 * s), r.bottom};
    render::fillRound(rt, D2D1::RectF(0, (float)footer.top, (float)r.right, footer.top + 1.f), 0,
                      render::color(theme.fg, .08f));
    auto power = powerRect(r), gear = gearRect(r), terminal = terminalRect(r), plus = plusRect(r);
    footer.right = plus.left - (LONG)(8 * s);
    auto plusBox = ui::pressedBox(render::rect(plus), press.of(PressPlus), s);
    bool plusFull = tabsFull();
    render::fillRound(rt, plusBox, ui::radius::Button * s, render::color(theme.fg, plusFull ? .02f : .04f + .10f * plusHot));
    shadeAt(press.of(PressPlus), plusBox, ui::radius::Button * s);
    glyphs::draw(rt, device.d2dFactory, glyphs::Kind::Plus, plusBox, s * .8f,
                 plusFull ? render::color(theme.fg, .3f)
                 : plusHot > .01f ? render::color(theme.accent, .7f + .3f * plusHot) : render::color(theme.fg, soft(.72f)));
    auto tbox = ui::pressedBox(render::rect(terminal), press.of(PressTerminal), s);
    render::fillRound(rt, tbox, ui::radius::Button * s, render::color(theme.fg, .04f + .10f * terminalHot));
    shadeAt(press.of(PressTerminal), tbox, ui::radius::Button * s);
    glyphs::draw(rt, device.d2dFactory, glyphs::Kind::Terminal, tbox, s * .8f,
                 terminalHot > .01f ? render::color(theme.accent, .7f + .3f * terminalHot) : render::color(theme.fg, soft(.72f)));
    auto gbox = ui::pressedBox(render::rect(gear), press.of(PressGear), s);
    render::fillRound(rt, gbox, ui::radius::Button * s, render::color(theme.fg, .04f + .10f * gearHot));
    shadeAt(press.of(PressGear), gbox, ui::radius::Button * s);
    glyphs::draw(rt, device.d2dFactory, glyphs::Kind::Settings, gbox, s * .8f,
                 gearHot > .01f ? render::color(theme.accent, .7f + .3f * gearHot) : render::color(theme.fg, soft(.72f)));
    render::text(rt, write, hintText(), footer, face,
                 ui::font::scaled(12) * s, DWRITE_FONT_WEIGHT_NORMAL, render::color(theme.fg, soft(.7f)));
    // Power button: soft square that lights up under the pointer (and while its menu is open).
    auto pbox = ui::pressedBox(render::rect(power), press.of(PressPower), s);
    render::fillRound(rt, pbox, ui::radius::Button * s, render::color(theme.fg, .04f + .10f * powerHot));
    shadeAt(press.of(PressPower), pbox, ui::radius::Button * s);
    glyphs::draw(rt, device.d2dFactory, glyphs::Kind::Power, pbox, s * .8f,
                 powerHot > .01f ? render::color(theme.accent, .7f + .3f * powerHot) : render::color(theme.fg, soft(.72f)));
    if (returning) { rt->PopLayer(); rt->SetTransform(D2D1::Matrix3x2F::Identity()); }
    endTarget();
    return true;
}
// The launcher's own keys (category, close, run, result menu, refresh, selection): shared by the native EDIT and the glass search box.
static bool launcherKey(UINT a) {
    bool ctrl = GetKeyState(VK_CONTROL) < 0;
    if (renameTab >= 0) {
        if (a == VK_RETURN || a == VK_TAB) { commitRename(); return true; }
        if (a == VK_ESCAPE) { cancelRename(); return true; }
        if (a == VK_UP || a == VK_DOWN) return true;
    }
    int tabCount = (int)tabs.size();
    if (a == VK_TAB || (ctrl && a >= '1' && a < (UINT)('1' + tabCount))) {
        tab = a == VK_TAB ? (tab + (GetKeyState(VK_SHIFT) < 0 ? tabCount - 1 : 1)) % tabCount : (int)(a - '1');
        filter();
        return true;
    }
    if (a == VK_ESCAPE) {
        hideWindow();
        return true;
    }
    if (ctrl && (a == 'T' || a == VK_OEM_COMMA || a == 'P')) { // the footer buttons from the keyboard: +, terminal, gear, power
        RECT client;
        GetClientRect(window, &client);
        if (a == 'T' && GetKeyState(VK_SHIFT) < 0) openTerminal(false);
        else if (a == 'T') plusPressed();
        else if (a == 'P') powerMenu(powerRect(client));
        else settingsMenu(gearRect(client));
        return true;
    }
    if (a == VK_RETURN) {
        execute();
        return true;
    }
    if (a == VK_APPS || (a == VK_F10 && GetKeyState(VK_SHIFT) < 0)) { // the keyboard way to the result's menu
        RECT box{};
        GetWindowRect(window, &box);
        POINT at{box.left + MulDiv(60, dpi, 96), box.top + listTop() + (selected - scroll + 1) * row};
        appMenu(results.empty() ? SIZE_MAX : (size_t)selected, at);
        return true;
    }
    if (a == VK_F5) {
        indexed = false;
        indexApps();
        filter();
        return true;
    }
    if (a == VK_DOWN || a == VK_UP) {
        if (!results.empty())
            selected = (selected + (a == VK_DOWN ? 1 : (int)results.size() - 1)) % (int)results.size();
        ensureVisible();
        animKick();
        InvalidateRect(window, nullptr, FALSE);
        return true;
    }
    return false;
}
// ---- editing the glass search box (the window gets the keys itself; there is no EDIT control) --------------------------
static std::wstring clipboardText() {
    std::wstring text;
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || !OpenClipboard(window)) return text;
    if (auto memory = GetClipboardData(CF_UNICODETEXT))
        if (auto data = (const wchar_t*)GlobalLock(memory)) {
            text = data;
            GlobalUnlock(memory);
        }
    CloseClipboard();
    return text;
}
static void fieldTouched(bool textChanged) {
    fieldInput = GetTickCount64(); // the caret shows solid while typing
    if (textChanged) filter();
    InvalidateRect(window, nullptr, FALSE);
}
// Editing and moving keys; false: not ours (the launcher's own keys follow in launcherKey).
static bool fieldKey(UINT a) {
    bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0, changed = false;
    switch (a) {
        case VK_LEFT: field.left(shift, ctrl); break;
        case VK_RIGHT: field.right(shift, ctrl); break;
        case VK_HOME: field.home(shift); break;
        case VK_END: field.finish(shift); break;
        case VK_BACK: changed = field.backspace(ctrl); break;
        case VK_DELETE:
            if (shift && field.hasSelection()) { // Shift+Delete cuts, as in the Windows edit control
                copyText(field.selected());
                changed = field.insert(L"");
            } else
                changed = field.del(ctrl);
            break;
        case VK_INSERT:
            if (ctrl && field.hasSelection()) copyText(field.selected());
            else if (shift) changed = field.insert(clipboardText());
            else return false;
            break;
        case 'A':
            if (!ctrl) return false;
            field.selectAll();
            break;
        case 'C':
            if (!ctrl) return false;
            if (field.hasSelection()) copyText(field.selected());
            break;
        case 'X':
            if (!ctrl) return false;
            if (field.hasSelection()) {
                copyText(field.selected());
                changed = field.insert(L"");
            }
            break;
        case 'V':
            if (!ctrl) return false;
            changed = field.insert(clipboardText());
            break;
        default: return false;
    }
    fieldTouched(changed);
    return true;
}
static void fieldChar(wchar_t c) {
    if (c < 32 || c == 127) return; // Enter, Tab, Esc, Backspace and Ctrl+letter arrive as WM_CHAR too
    std::wstring text;
    if (textfield::highSurrogate(c)) {
        pendingHigh = c;
        return;
    }
    if (textfield::lowSurrogate(c)) {
        if (!pendingHigh) return;
        text = std::wstring{pendingHigh, c};
        pendingHigh = 0;
    } else {
        pendingHigh = 0;
        text = std::wstring(1, c);
    }
    fieldTouched(field.insert(text));
}
static LRESULT CALLBACK editProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (settingsPage.active && (m == WM_KEYDOWN || m == WM_CHAR)) {
        if (m == WM_KEYDOWN) settingsPage.key((UINT)a);
        else settingsPage.character((wchar_t)a);
        if (!settingsPage.active) finishSettings();
        fitHeight(); animKick();
        return 0;
    }
    if (m == WM_CHAR && (a == VK_TAB || a == 1 || a == 0x10 || a == 0x14)) return 0; // Ctrl+A, Ctrl+P, Ctrl+T: keys here, not characters
    if (m == WM_PAINT || m == WM_ERASEBKGND) { // placeholder while empty (the native cue banner needs visual styles)
        LRESULT result = CallWindowProcW(oldEdit, w, m, a, b);
        if (m == WM_PAINT && GetWindowTextLengthW(w) == 0) {
            HDC dc = GetDC(w);
            RECT area;
            SendMessageW(w, EM_GETRECT, 0, (LPARAM)&area);
            HGDIOBJ old = SelectObject(dc, theme.font);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, ui::blend(theme.bg, theme.fg, 45));
            DrawTextW(dc, tr::get(tr::SearchPlaceholder), -1, &area, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            SelectObject(dc, old);
            ReleaseDC(w, dc);
        }
        return result;
    }
    if (m == WM_KEYDOWN) {
        bool ctrl = GetKeyState(VK_CONTROL) < 0;
        if (ctrl && a == 'A') {
            SendMessageW(w, EM_SETSEL, 0, -1);
            return 0;
        }
        if (launcherKey(a)) return 0;
    }
    LRESULT result = CallWindowProcW(oldEdit, w, m, a, b);
    if ((m == WM_KEYDOWN || m == WM_CHAR || m == WM_CUT || m == WM_CLEAR || m == WM_PASTE || m == WM_UNDO) && GetWindowTextLengthW(w) == 0)
        InvalidateRect(w, nullptr, TRUE); // emptied: bring the placeholder back
    return result;
}
// Footer gear: the two settings places, named by what they configure.
// Footer terminal button and `[keys] terminal=`: `[launcher] terminal=` (a program name or path), else NotNow Terminal when it sits next to
// the core, else Windows Terminal, else PowerShell. Click (and Ctrl+Shift+T) opens it as the user; the right-click menu also runs it
// as administrator (the UAC prompt; "No" there is the user's answer, not a failure).
static std::wstring terminalProgram() {
    auto configured = ini(host.config, L"launcher", L"terminal", L"");
    if (!configured.empty()) return configured;
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring ours = self;
    ours.resize(ours.find_last_of(L"\\/") + 1);
    ours += L"NotNowTerminal.exe";
    if (GetFileAttributesW(ours.c_str()) != INVALID_FILE_ATTRIBUTES) return ours;
    wchar_t found[MAX_PATH];
    return SearchPathW(nullptr, L"wt.exe", nullptr, MAX_PATH, found, nullptr) ? L"wt.exe" : L"powershell.exe";
}
static void openTerminal(bool administrator) {
    auto program = terminalProgram();
    auto arguments = L"--config \"" + std::wstring(host.config) + L"\""; // only NotNow Terminal reads it; other programs get none
    bool ours = program.size() >= 18 && !_wcsicmp(program.c_str() + program.size() - 18, L"NotNowTerminal.exe");
    run(window, program, ours ? arguments.c_str() : nullptr, administrator ? L"runas" : L"open");
    hideWindow();
}
static void terminalMenu(const RECT& button) {
    if (menuOpen) return;
    auto item = [](int id, const std::wstring& label, const wchar_t* hint = L"") {
        ui::MenuItem entry;
        entry.id = id;
        entry.label = label;
        entry.detail = hint;
        return entry;
    };
    ui::Style style;
    style.init(host.config, dpi);
    ui::MenuPlacement where;
    where.at = POINT{button.right, button.top};
    ClientToScreen(window, &where.at);
    where.aboveRight = true;
    std::vector<ui::MenuItem> items{item(1, tr::pick(L"Open terminal", L"Открыть терминал"), L"Ctrl+Shift+T"),
                                    item(2, tr::pick(L"Run as administrator", L"Запустить от имени администратора"))};
    menuOpen = true;
    terminalMenuOpen = true;
    animKick();
    int id = ui::popup(device, style, window, items, where);
    menuOpen = false;
    terminalMenuOpen = false;
    animKick();
    if (id == 1 || id == 2) openTerminal(id == 2);
    else {
        SetForegroundWindow(window);
        focusQuery();
    }
}
static void settingsMenu(const RECT& button) {
    if (menuOpen) return;
    auto item = [](int id, const std::wstring& label) {
        ui::MenuItem entry;
        entry.id = id;
        entry.label = label;
        return entry;
    };
    ui::Style style;
    style.init(host.config, dpi);
    ui::MenuPlacement where;
    where.at = POINT{button.right, button.top};
    ClientToScreen(window, &where.at);
    where.aboveRight = true;
    bool own = GetPrivateProfileIntW(L"modules", L"settings", 1, host.config) != 0;
    std::vector<ui::MenuItem> items;
    if (own) items.push_back(item(1, tr::pick(L"NotNow Shell settings (panel, windows, keys)", L"Настройки оболочки (панель, окна, клавиши)")));
    items.push_back(item(2, tr::pick(L"Windows settings (network, display, accounts)", L"Параметры Windows (сеть, экран, учётные записи)")));
    menuOpen = true;
    animKick();
    int id = ui::popup(device, style, window, items, where);
    menuOpen = false;
    animKick();
    if (id == 1) {
        openSettings();
    } else if (id == 2) {
        run(window, L"ms-settings:");
        hideWindow();
    } else {
        SetForegroundWindow(window);
        focusQuery();
    }
}
// Footer power button: lock, sleep, sign out, restart, shut down. The last three ask once more in a second menu.
static void powerMenu(const RECT& button) {
    if (menuOpen) return;
    using ui::MenuItem;
    auto item = [](int id, tr::Id label, bool danger = false) {
        MenuItem entry;
        entry.id = id;
        entry.label = tr::get(label);
        entry.danger = danger;
        return entry;
    };
    enum { Lock = 1, Sleep, SignOut, Restart, Shutdown };
    ui::Style style;
    style.init(host.config, dpi);
    ui::MenuPlacement where;
    where.at = POINT{button.right, button.top};
    ClientToScreen(window, &where.at);
    where.aboveRight = true;
    menuOpen = true;
    animKick();
    int id = ui::popup(device, style, window,
                       {item(Lock, tr::PowerLock), item(Sleep, tr::PowerSleep), MenuItem::line(), item(SignOut, tr::PowerSignOut),
                        item(Restart, tr::PowerRestart, true), item(Shutdown, tr::PowerShutdown, true)},
                       where);
    if (id >= SignOut) {
        MenuItem question = item(0, id == Restart ? tr::ConfirmRestart : id == Shutdown ? tr::ConfirmShutdown : tr::ConfirmSignOut);
        question.disabled = true;
        if (ui::popup(device, style, window, {question, MenuItem::line(), item(1, tr::Confirm, true), item(2, tr::Cancel)}, where) != 1)
            id = 0;
    }
    menuOpen = false;
    animKick();
    if (!id) { // dismissed: the launcher stays open and takes the focus back
        SetForegroundWindow(window);
        focusQuery();
        return;
    }
    static const wchar_t* names[] = {L"", L"lock", L"sleep", L"signout", L"restart", L"shutdown"};
    auto arguments = std::wstring(L"--power-action ") + names[id] + L" --config \"" + host.config + L"\"";
    run(nullptr, L"NotNowControl.exe", arguments.c_str());
    hideWindow();
}
// ---- Own entries: add, pin, hide, remove -------------------------------------------------------------------------------
// Picks a program, shortcut or script and stores it as `[applications] Name=path`.
static void addApplication() {
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return;
    COMDLG_FILTERSPEC filters[] = {{tr::pick(L"Programs and shortcuts", L"Программы и ярлыки"), L"*.exe;*.lnk;*.url;*.bat;*.cmd"},
                                   {tr::pick(L"All files", L"Все файлы"), L"*.*"}};
    dialog->SetFileTypes(2, filters);
    dialog->SetTitle(tr::pick(L"Add application", L"Добавить приложение"));
    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_NODEREFERENCELINKS);
    menuOpen = true; // the dialog takes the focus: the launcher stays open
    HRESULT shown = dialog->Show(window);
    menuOpen = false;
    std::wstring path;
    IShellItem* item = nullptr;
    if (SUCCEEDED(shown) && SUCCEEDED(dialog->GetResult(&item))) {
        PWSTR text = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &text))) {
            path = text;
            CoTaskMemFree(text);
        }
        item->Release();
    }
    dialog->Release();
    SetForegroundWindow(window);
    focusQuery();
    if (path.empty()) return;
    auto name = path.substr(path.find_last_of(L"\\/") + 1);
    auto dot = name.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0) name.resize(dot);
    for (auto& c : name)
        if (c == L'=' || c == L'[' || c == L']') c = L' '; // would break the INI line
    auto unique = name;
    for (int n = 2; !ini(host.config, L"applications", unique.c_str()).empty(); ++n) unique = name + L" (" + std::to_wstring(n) + L")";
    if (!writeConfigValue(host.config, L"applications", unique.c_str(), path.c_str())) return;
    compose();
    setQuery(unique, true); // shows the new entry at once, selected
    filter();
}
// ---- tabs the user shapes: new, rename, move, hide, delete; programs are added from their own menu --------------------
static void storeTabs() {
    std::wstring list;
    for (size_t i = 1; i < tabs.size(); ++i) {
        list += list.empty() ? L"" : L"|";
        list += tabs[i].kind == CatCustom ? tabs[i].label : std::wstring(builtinTabId(tabs[i].kind));
        if (tabs[i].kind == CatCustom) {
            auto members = joinBar(tabs[i].members);
            writeConfigValue(host.config, L"launcherTabs", tabs[i].label.c_str(), members.empty() ? nullptr : members.c_str());
        }
    }
    writeConfigValue(host.config, L"launcher", L"tabs", list.empty() ? L"-" : list.c_str());
}
static std::wstring tabNameFrom(std::wstring text) {
    for (auto& c : text)
        if (c == L'=' || c == L'[' || c == L']' || c == L'|' || c == L';') c = L' ';
    while (!text.empty() && iswspace(text.back())) text.pop_back();
    while (!text.empty() && iswspace(text.front())) text.erase(0, 1);
    if (text.size() > 24) text.resize(24);
    if (text.empty()) text = tr::pick(L"New tab", L"Вкладка");
    auto taken = [&](const std::wstring& name) {
        if (name == L"-" || name == L"all" || name == L"apps" || name == L"games" || name == L"files") return true;
        for (auto& def : tabs)
            if (!_wcsicmp(def.label.c_str(), name.c_str())) return true;
        return false;
    };
    auto unique = text;
    for (int n = 2; taken(unique); ++n) unique = text + L" " + std::to_wstring(n);
    return unique;
}
static std::wstring tabsFullNote() {
    return std::wstring(tr::pick(L" (at most ", L" (помещается не больше ")) + std::to_wstring(tabCapacity()) +
           tr::pick(L" tabs fit)", L" вкладок)");
}
static void beginRename(int index) {
    if (index <= 0 || index >= (int)tabs.size()) return; // "All" keeps its name
    renameTab = index;
    tab = index;
    setQuery(tabs[index].label, true);
    focusQuery();
    filter();
    animKick();
}
static void cancelRename() {
    if (renameTab < 0) return;
    renameTab = -1;
    setQuery(L"");
    filter();
    animKick();
}
static void commitRename() {
    int index = renameTab;
    if (index <= 0 || index >= (int)tabs.size()) { cancelRename(); return; }
    auto typed = queryText();
    auto old = tabs[index].label;
    tabs[index].label.clear(); // its own name must not count as taken
    auto name = tabNameFrom(typed);
    if (typed.find_first_not_of(L" \t") == std::wstring::npos) name = old; // nothing typed: keep the name
    tabs[index].label = name;
    if (tabs[index].kind == CatCustom) {
        if (name != old) writeConfigValue(host.config, L"launcherTabs", old.c_str(), nullptr);
        storeTabs();
    } else { // a standard tab keeps its id; only the shown name is stored (the default name removes the override)
        auto id = builtinTabId(tabs[index].kind);
        writeConfigValue(host.config, L"launcherTabNames", id, name == builtinTabName(tabs[index].kind) ? nullptr : name.c_str());
    }
    renameTab = -1;
    setQuery(L"");
    filter();
    animKick();
}
static int addTab(const std::wstring& wanted, const std::wstring& firstMember = {}) {
    if (tabsFull()) return tab; // the menus disable "new tab" when there is no room; this is only a guard
    TabDef def;
    def.kind = CatCustom;
    def.label = tabNameFrom(wanted);
    if (!firstMember.empty()) def.members.push_back(firstMember);
    tabs.push_back(std::move(def));
    storeTabs();
    return (int)tabs.size() - 1;
}
// The footer "+" (click or Ctrl+T): a new tab that takes its name from the search box, right away.
static void plusPressed() {
    if (renameTab >= 0) commitRename();
    if (tabsFull()) return;
    tab = addTab(L"");
    beginRename(tab);
}
static void tabMenu(int index, POINT at) {
    if (menuOpen) return;
    auto typed = queryText();
    auto name = tabNameFrom(typed);
    bool onTab = index > 0 && index < (int)tabs.size();
    bool custom = onTab && tabs[index].kind == CatCustom;
    bool hiddenBuiltin = false;
    for (int k : {(int)CatApps, (int)CatGames, (int)CatFiles})
        if (std::none_of(tabs.begin(), tabs.end(), [&](const TabDef& def) { return def.kind == k; })) hiddenBuiltin = true;
    enum { NewTab = 1, Rename, Remove, Hide, Restore, Left, Right };
    auto item = [](int id, const std::wstring& label, bool danger = false) {
        ui::MenuItem entry;
        entry.id = id;
        entry.label = label;
        entry.danger = danger;
        return entry;
    };
    std::vector<ui::MenuItem> items;
    auto newLabel = typed.empty() ? std::wstring(tr::pick(L"New tab", L"Новая вкладка"))
                                  : std::wstring(tr::pick(L"New tab «", L"Новая вкладка «")) + name + L"»";
    bool full = tabsFull();
    if (full) newLabel = std::wstring(tr::pick(L"New tab", L"Новая вкладка")) + tabsFullNote();
    items.push_back(item(NewTab, newLabel));
    items.back().disabled = full;
    if (onTab) items.push_back(item(Rename, tr::pick(L"Rename (or double-click)", L"Переименовать (или двойной клик)")));
    if (onTab && index > 1) items.push_back(item(Left, tr::pick(L"Move left", L"Сдвинуть влево")));
    if (onTab && index + 1 < (int)tabs.size()) items.push_back(item(Right, tr::pick(L"Move right", L"Сдвинуть вправо")));
    if (custom) items.push_back(item(Remove, tr::pick(L"Delete tab", L"Удалить вкладку"), true));
    else if (onTab) items.push_back(item(Hide, tr::pick(L"Hide tab", L"Скрыть вкладку")));
    if (hiddenBuiltin) items.push_back(item(Restore, tr::pick(L"Bring back standard tabs", L"Вернуть стандартные вкладки")));
    ui::Style style;
    style.init(host.config, dpi);
    ui::MenuPlacement where;
    where.at = at;
    menuOpen = true;
    animKick();
    int id = ui::popup(device, style, window, items, where);
    menuOpen = false;
    animKick();
    SetForegroundWindow(window);
    focusQuery();
    if (!id) return;
    if (id == NewTab) {
        tab = addTab(typed);
        setQuery(L"");
    } else if (id == Rename) {
        beginRename(index);
        return;
    } else if (id == Left || id == Right) {
        int to = id == Left ? index - 1 : index + 1;
        std::swap(tabs[index], tabs[to]);
        if (tab == index) tab = to;
        storeTabs();
    } else if (id == Remove || id == Hide) {
        if (id == Remove) writeConfigValue(host.config, L"launcherTabs", tabs[index].label.c_str(), nullptr);
        tabs.erase(tabs.begin() + index);
        tab = 0;
        storeTabs();
    } else if (id == Restore) {
        for (int k : {(int)CatApps, (int)CatGames, (int)CatFiles})
            if (std::none_of(tabs.begin(), tabs.end(), [&](const TabDef& def) { return def.kind == k; })) tabs.push_back({k, builtinTabName(k), {}});
        storeTabs();
    }
    selected = 0;
    filter();
    animKick();
}
// Context menu of a result (index past the end: only "Add application…").
static void appMenu(size_t index, POINT at) {
    if (menuOpen) return;
    bool onApp = index < results.size();
    App app = onApp ? entry(results[index]) : App{}; // a copy: compose() rebuilds the list
    bool file = onApp && app.target.find(L'\\') != std::wstring::npos && app.target.rfind(L"store:", 0) != 0 &&
                app.target.rfind(L"action:", 0) != 0 && GetFileAttributesW(app.target.c_str()) != INVALID_FILE_ATTRIBUTES;
    enum { Open = 1, Pin, Hide, Locate, Remove, Add, CopyPath, Actions };
    auto item = [](int id, const wchar_t* label, bool danger = false) {
        ui::MenuItem entry;
        entry.id = id;
        entry.label = label;
        entry.danger = danger;
        return entry;
    };
    std::vector<ui::MenuItem> items;
    if (onApp && app.special == 3) return;
    if (onApp && app.special != 0) {
        if (app.special == 1 || app.special == 6) {
            items.push_back(item(CopyPath, tr::pick(L"Copy result", L"Копировать результат")));
        } else if (app.special == 2) {
            items.push_back(item(Open, tr::pick(L"Open in browser", L"Открыть в браузере")));
            items.push_back(item(CopyPath, tr::pick(L"Copy URL", L"Копировать ссылку")));
        } else if (app.special == 4 || app.special == 5) {
            items.push_back(item(Open, tr::pick(L"Open", L"Открыть")));
        }
    } else if (onApp && app.file) {
        items.push_back(item(Open, tr::pick(L"Open", L"Открыть")));
        items.push_back(item(Locate, tr::pick(L"Show in folder", L"Показать в папке")));
        items.push_back(item(CopyPath, tr::pick(L"Copy path", L"Копировать путь")));
        if (!app.dir) items.push_back(item(Actions, tr::pick(L"Actions…", L"Действия…")));
    } else if (onApp) {
        items.push_back(item(Open, tr::pick(L"Open", L"Открыть")));
        items.push_back(item(Pin, app.pinned ? tr::pick(L"Unpin from the top", L"Открепить") : tr::pick(L"Pin to the top", L"Закрепить вверху")));
        items.push_back(item(Hide, app.hidden ? tr::pick(L"Show in the list", L"Показывать в списке") : tr::pick(L"Hide from the list", L"Скрыть из списка")));
        if (file) items.push_back(item(Locate, tr::pick(L"Open file location", L"Открыть расположение файла")));
        for (size_t t = 1; t < tabs.size(); ++t)
            if (tabs[t].kind == CatCustom) {
                auto label = (containsTarget(tabs[t].members, app.target) ? std::wstring(tr::pick(L"Remove from tab «", L"Убрать из вкладки «"))
                                                                          : std::wstring(tr::pick(L"Add to tab «", L"Добавить во вкладку «"))) +
                             tabs[t].label + L"»";
                items.push_back(item(100 + (int)t, label.c_str()));
            }
        items.push_back(item(99, tabsFull() ? std::wstring(std::wstring(tr::pick(L"Add to a new tab", L"Добавить в новую вкладку")) + tabsFullNote()).c_str()
                                            : tr::pick(L"Add to a new tab", L"Добавить в новую вкладку")));
        items.back().disabled = tabsFull();
        if (app.custom) items.push_back(item(Remove, tr::pick(L"Remove from the launcher", L"Удалить из лаунчера"), true));
        items.push_back(ui::MenuItem::line());
    }
    if (!(onApp && (app.file || app.special != 0))) items.push_back(item(Add, tr::pick(L"Add application…", L"Добавить приложение…")));
    ui::Style menuStyle;
    menuStyle.init(host.config, dpi);
    ui::MenuPlacement where;
    where.at = at;
    menuOpen = true;
    animKick();
    int id = ui::popup(device, menuStyle, window, items, where);
    menuOpen = false;
    animKick();
    SetForegroundWindow(window);
    focusQuery();
    if (id == Open) {
        selected = (int)index;
        execute();
    } else if (id == Pin || id == Hide) {
        auto key = id == Pin ? L"pinned" : L"hidden";
        bool on = id == Pin ? app.pinned : app.hidden;
        auto list = targetList(key);
        list.erase(std::remove(list.begin(), list.end(), app.target), list.end());
        if (!on) list.push_back(app.target);
        storeTargetList(key, list);
        compose();
    } else if (id == 99) {
        tab = addTab(tr::pick(L"New tab", L"Вкладка"), app.target);
        filter();
    } else if (id > 100 && id - 100 < (int)tabs.size() && tabs[id - 100].kind == CatCustom) {
        auto& members = tabs[id - 100].members;
        if (containsTarget(members, app.target)) members.erase(std::remove(members.begin(), members.end(), app.target), members.end());
        else members.push_back(app.target);
        storeTabs();
        filter(true);
    } else if (id == Actions) {
        wchar_t exe[MAX_PATH * 2];
        GetModuleFileNameW(nullptr, exe, MAX_PATH * 2);
        std::wstring folder = exe;
        folder.resize(folder.find_last_of(L"\\/") + 1);
        actionslaunch::launchAsync(folder + L"NotNowActions.exe", L"--config \"" + std::wstring(host.config) + L"\"", {app.target});
        hideWindow();
    } else if (id == CopyPath) {
        copyText(app.target);
        hideWindow();
    } else if (id == Locate) {
        revealFile(app.target);
        hideWindow();
    } else if (id == Remove) {
        writeConfigValue(host.config, L"applications", app.name.c_str(), nullptr);
        for (auto key : {L"pinned", L"hidden"}) {
            auto list = targetList(key);
            auto before = list.size();
            list.erase(std::remove(list.begin(), list.end(), app.target), list.end());
            if (list.size() != before) storeTargetList(key, list);
        }
        compose();
    } else if (id == Add)
        addApplication();
}
// ---- Start menu watcher: an installed or removed program shows up without waiting for refreshSeconds ------------------
static constexpr UINT StartMenuChanged = WM_APP + 76; // 71..74 are taken above (74 = FrameMsg), 79 by shortcut capture
static constexpr UINT_PTR RescanTimer = 7;
static HANDLE startMenuChange[2]{}, startMenuWait[2]{};
static void CALLBACK startMenuSignalled(void* index, BOOLEAN) {
    PostMessageW(window, StartMenuChanged, (WPARAM)(UINT_PTR)index, 0);
}
static void armWatch(int index) {
    if (startMenuChange[index] &&
        !RegisterWaitForSingleObject(&startMenuWait[index], startMenuChange[index], startMenuSignalled, (void*)(UINT_PTR)index, INFINITE,
                                     WT_EXECUTEONLYONCE))
        startMenuWait[index] = nullptr;
}
static void startWatch() {
    const int folders[] = {CSIDL_PROGRAMS, CSIDL_COMMON_PROGRAMS};
    for (int index = 0; index < 2; ++index) {
        wchar_t path[MAX_PATH];
        if (FAILED(SHGetFolderPathW(nullptr, folders[index], nullptr, SHGFP_TYPE_CURRENT, path))) continue;
        auto change = FindFirstChangeNotificationW(path, TRUE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE);
        if (change == INVALID_HANDLE_VALUE) continue;
        startMenuChange[index] = change;
        armWatch(index);
    }
}
static void stopWatch() {
    for (int index = 0; index < 2; ++index) {
        if (startMenuWait[index]) UnregisterWaitEx(startMenuWait[index], INVALID_HANDLE_VALUE); // waits for a running callback
        startMenuWait[index] = nullptr;
        if (startMenuChange[index]) FindCloseChangeNotification(startMenuChange[index]);
        startMenuChange[index] = nullptr;
    }
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == StartMenuChanged) {
        int index = (int)a;
        if (index >= 0 && index < 2 && startMenuChange[index]) {
            if (startMenuWait[index]) UnregisterWaitEx(startMenuWait[index], nullptr); // the one-shot wait has fired
            startMenuWait[index] = nullptr;
            FindNextChangeNotification(startMenuChange[index]);
            armWatch(index);
        }
        SetTimer(w, RescanTimer, 1500, nullptr); // installers write many files: one rescan once they have settled
        return 0;
    }
    if (m == WM_TIMER && a == RescanTimer) {
        KillTimer(w, RescanTimer);
        indexed = false;
        if (IsWindowVisible(w)) {
            indexApps();
            filter();
        }
        return 0;
    }
    if (m == WM_RBUTTONUP && !settingsPage.active) {
        int y = GET_Y_LPARAM(b), i = (y - listTop()) / row + scroll;
        POINT at{GET_X_LPARAM(b), y};
        {
            RECT client;
            GetClientRect(w, &client);
            if (auto terminal = terminalRect(client); PtInRect(&terminal, at)) { // the footer terminal: open, or as administrator
                terminalMenu(terminal);
                return 0;
            }
        }
        if (y >= headerHeight() && y < listTop()) { // the tab strip
            int t = tabAt(at);
            ClientToScreen(w, &at);
            tabMenu(t, at);
            return 0;
        }
        ClientToScreen(w, &at);
        bool onRow = y >= listTop() && i - scroll < maxResults && i >= 0 && i < (int)results.size();
        if (onRow) {
            selected = i;
            InvalidateRect(w, nullptr, FALSE);
        }
        appMenu(onRow ? (size_t)i : SIZE_MAX, at);
        return 0;
    }
    if (m == StoreReady) {
        if ((UINT_PTR)b == storeGeneration) acceptStore(a != 0);
        return 0;
    }
    if (m == ScanReady) {
        acceptScan((UINT_PTR)b);
        return 0;
    }
    if (m == FilesReady) {
        std::unique_ptr<FileReply> work((FileReply*)b);
        if (work->generation != fileGeneration.load()) return 0; // typed on since
        fileState = work->answered ? work->reply.state : 0;
        hits.clear();
        loadRecentFiles();
        for (auto& h : work->reply.hits) {
            App hit;
            auto cut = h.path.find_last_of(L'\\');
            hit.name = h.path.substr(cut == std::wstring::npos ? 0 : cut + 1);
            hit.detail = !h.detail.empty() ? h.detail : cut == std::wstring::npos ? L"" : h.path.substr(0, cut == 2 ? 3 : cut);
            hit.target = h.path;
            hit.folded = searchFold(hit.name);
            hit.file = true;
            hit.dir = h.directory;
            for (auto& r : recentFiles)
                if (r.target == h.path) {
                    hit.last = r.last; // files opened from here come first, newest first
                    hit.uses = r.uses;
                }
            hits.push_back(std::move(hit));
        }
        if (!work->content)
            std::stable_sort(hits.begin(), hits.end(), [](const App& a, const App& b) { return a.last != b.last ? a.last > b.last : false; });
        hitsQuery = (work->content ? L"\x01" : L"") + work->query;
        contentPending = false;
        if (!work->answered) ensureIndexHelper();
        filter(true);
        return 0;
    }
    switch (m) {
        case WM_GETOBJECT:
            if (auto object = settingsPage.accessibilityObject(a, b)) return object;
            break;
        case WM_NCDESTROY:
            settingsPage.accessibilityDetach();
            break;
        case a11y::ActionMessage: {
            bool wasActive = settingsPage.active;
            auto accepted = settingsPage.accessibilityAction(a, b);
            if (accepted && wasActive) {
                if (!settingsPage.active) finishSettings();
                fitHeight(); animKick();
            }
            return accepted;
        }
        case WM_HOTKEY:
            if (a == 2) openSettings();
            else if (a == 3) openFlyout(L"NotNowQuick.exe", L"--quick", FlyoutQuick);
            else if (a == 4) openFlyout(L"NotNowQuick.exe", L"--center", FlyoutClock);
            else if (a == 5 || a == 7) openFlyout(L"NotNowOverview.exe", L"");
            else if (a == 6) openFlyout(L"NotNowClip.exe", L"--show"); // stands in the middle of the screen by design (clip.cpp centred())
            else if (a == 8) openFlyout(L"NotNowRun.exe", L"");
            else if (a == 9 || a == 13) openFlyout(L"NotNowSnip.exe", L"");
            else if (a == 14) openTerminal(false);
            else if (a == 10) command(host, OpenFiles);
            else if (a == 11) openPeekForExplorer();
            else if (a == 12) openActionsForExplorer();
            else open();
            return 0;
        case WM_DISPLAYCHANGE: // a mode change resets the gamma ramp: the night light comes back
            applyNightLight();
            return 0;
        case preferences::CaptureMessage:
            if (settingsPage.active) settingsPage.key((UINT)a, (UINT)b);
            return 0;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (settingsPage.active) {
                settingsPage.key((UINT)a);
                if (!settingsPage.active) finishSettings();
                fitHeight(); animKick();
                return 0;
            }
            if (glassOn && fieldVisible && (fieldKey((UINT)a) || launcherKey((UINT)a))) return 0;
            break;
        case WM_CHAR:
            if (settingsPage.active) { settingsPage.character((wchar_t)a); return 0; }
            if (glassOn && fieldVisible) {
                fieldChar((wchar_t)a);
                return 0;
            }
            break;
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
            if (glassOn) fieldTouched(false);
            settingsPage.accessibilitySync();
            break;
        case WM_ACTIVATE:
            if (LOWORD(a) != WA_INACTIVE) {
                if (IsWindowVisible(w) && !wantShown) { wantShown = true; animKick(); }
                if (settingsPage.active) settingsPage.resume();
            } else if (!menuOpen && !settingsPage.popupOpen) hideWindow();
            return 0;
        case WM_MOUSEMOVE: {
            RECT client;
            GetClientRect(w, &client);
            if (settingsPage.active) {
                if (settingsPage.dragging) settingsPage.drag(GET_X_LPARAM(b), client);
                else settingsPage.mouse(GET_X_LPARAM(b), GET_Y_LPARAM(b), client, false);
                return 0;
            }
            auto power = powerRect(client);
            POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            if (glassOn && fieldDragging) { // dragging out a selection in the search box
                field.moveTo(fieldPositionAt(p.x, p.y), true);
                fieldTouched(false);
                return 0;
            }
            if (glassOn && fieldVisible) {
                RECT fr = fieldRect();
                if (PtInRect(&fr, p)) SetCursor(LoadCursorW(nullptr, IDC_IBEAM));
            }
            bool over = PtInRect(&power, p) != 0, gear = false, plus = false, term = false;
            {
                auto g = gearRect(client), pl = plusRect(client), t = terminalRect(client);
                gear = PtInRect(&g, p) != 0;
                plus = PtInRect(&pl, p) != 0;
                term = PtInRect(&t, p) != 0;
            }
            if (over != powerOver || gear != gearOver || plus != plusOver || term != terminalOver) {
                powerOver = over;
                gearOver = gear;
                plusOver = plus;
                terminalOver = term;
                SetCursor(LoadCursorW(nullptr, over || gear || plus || term ? IDC_HAND : IDC_ARROW));
                animKick();
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            if (settingsPage.active) settingsPage.pointerLeave();
            if (press.held) {
                press.up();
                animKick();
            }
            if (powerOver || gearOver || plusOver || terminalOver) {
                powerOver = gearOver = plusOver = terminalOver = false;
                animKick();
            }
            return 0;
        case WM_SIZE:
            if (edit)
                MoveWindow(edit, MulDiv(52, dpi, 96), (headerHeight() - MulDiv(30, dpi, 96)) / 2,
                           LOWORD(b) - MulDiv(52 + 124, dpi, 96), MulDiv(30, dpi, 96), TRUE);
            settingsPage.accessibilitySync();
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        case WM_DPICHANGED:
            dpi = HIWORD(a);
            row = MulDiv(ui::density::rows(56), dpi, 96);
            theme.free();
            theme.init(host.config, dpi, (int)(18 * number(host.config, L"appearance", L"textScale", 100, 85, 130) / 100.f + .5f));
            themeChanged(host.config);
            settingsPage.refresh();
            SendMessageW(edit, WM_SETFONT, (WPARAM)theme.font, TRUE);
            {
                auto r = (RECT*)b;
                baseX = r->left;
                baseY = r->top;
                SetWindowPos(w, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            }
            if (settingsPage.active) fitHeight();
            return 0;
        case WM_CTLCOLOREDIT: {
            auto dc = (HDC)a;
            SetTextColor(dc, theme.fg);
            SetBkColor(dc, theme.bg);
            return (LRESULT)theme.brush;
        }
        case IconReady:
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        case FrameMsg:
            pump.ack();
            if (animRunning) animStep();
            return 0;
        case WM_TIMER:
            if (a == CaretTimer) { // blinking caret of the glass search box
                if (glassOn && fieldVisible && IsWindowVisible(w) && !settingsPage.active) InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            if (a == ContentTimer) {
                KillTimer(w, ContentTimer);
                if (contentPending && !pendingContent.empty()) requestFiles(pendingContent, true);
                return 0;
            }
            if (settingsPage.timer(a)) return 0;
            if (a == AnimTimer) animStep();
            return 0;
        case WM_COMMAND:
            if (HIWORD(a) == EN_CHANGE) filter();
            return 0;
        case WM_ERASEBKGND: return 1;
        case WM_LBUTTONDOWN:
            if (settingsPage.active) {
                RECT client;
                GetClientRect(w, &client);
                if (settingsPage.beginDrag(GET_X_LPARAM(b), GET_Y_LPARAM(b), client)) SetCapture(w);
                else settingsPage.holdAt(GET_X_LPARAM(b), GET_Y_LPARAM(b), client);
                return 0;
            }
            if (glassOn && fieldVisible) { // caret by click, a drag selects, a double click takes the word
                POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
                RECT fr = fieldRect();
                if (PtInRect(&fr, p)) {
                    ULONGLONG now = GetTickCount64();
                    bool twice = fieldClickAt && now - fieldClickAt <= GetDoubleClickTime() && abs(p.x - fieldClickPoint.x) < 5 && abs(p.y - fieldClickPoint.y) < 5;
                    fieldClickAt = twice ? 0 : now;
                    fieldClickPoint = p;
                    size_t at = fieldPositionAt(p.x, p.y);
                    if (twice) field.selectWordAt(at);
                    else field.moveTo(at, GetKeyState(VK_SHIFT) < 0);
                    fieldDragging = !twice;
                    SetCapture(w);
                    fieldTouched(false);
                    return 0;
                }
            }
            { // the element under the pointer is held until the button comes up (the actions below run on release)
                POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
                RECT client;
                GetClientRect(w, &client);
                int key = -1;
                if (auto atPower = powerRect(client); PtInRect(&atPower, p)) key = PressPower;
                else if (auto atPlus = plusRect(client); PtInRect(&atPlus, p)) key = tabsFull() ? -1 : PressPlus;
                else if (auto atGear = gearRect(client); PtInRect(&atGear, p)) key = PressGear;
                else if (auto atTerminal = terminalRect(client); PtInRect(&atTerminal, p)) key = PressTerminal;
                else if (int t = tabAt(p); t >= 0) key = t;
                else if (int i = (p.y - listTop()) / row + scroll; p.y >= listTop() && i - scroll < maxResults && i >= 0 && i < (int)results.size()) key = PressResult + i;
                if (key >= 0) {
                    press.down(key);
                    animKick();
                }
            }
            break;
        case WM_CAPTURECHANGED:
            settingsPage.dragging = false;
            settingsPage.picking = false;
            settingsPage.pressEnd();
            press.up();
            animKick();
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            auto dc = BeginPaint(w, &ps);
            if (drawDirect()) {
                EndPaint(w, &ps);
                return 0;
            }
            // GDI fallback (no Direct2D): the same tabs, rows and gliding selection, drawn flat. The animation values
            // (tabX, selY, scrollPos) are advanced by animStep for both renderers.
            RECT r;
            GetClientRect(w, &r);
            FillRect(dc, &r, theme.brush);
            auto font = SelectObject(dc, theme.font);
            auto solid = [&](RECT box, COLORREF colour) {
                auto brush = CreateSolidBrush(colour);
                FillRect(dc, &box, brush);
                DeleteObject(brush);
            };
            RECT rule{0, headerHeight(), r.right, headerHeight() + 1};
            solid(rule, ui::blend(theme.bg, theme.fg, 8));
            if (tabW > 0) {
                auto first = tabRect(0);
                solid(RECT{(LONG)tabX, first.top, (LONG)(tabX + tabW), first.bottom}, ui::blend(theme.bg, theme.accent, 18));
            }
            for (int t = 0; t < (int)tabs.size(); ++t)
                label(dc, tabRect(t), tabShownLabel(t, tabRect(t).right - tabRect(t).left), t == tab ? theme.accent : theme.muted, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            int top = listTop(), scrolled = (int)lroundf(scrollPos * row);
            int bottom = std::min<int>(top + maxResults * row, r.bottom - footerHeight());
            IntersectClipRect(dc, 0, top, r.right, bottom);
            if (!results.empty())
                solid(RECT{8, top + (LONG)selY - scrolled, r.right - 8, top + (LONG)selY - scrolled + row}, ui::blend(theme.bg, theme.accent, 16));
            for (size_t i = 0; i < results.size(); ++i) {
                RECT line{24, top + (int)i * row - scrolled, r.right - 24, top + ((int)i + 1) * row - scrolled};
                if (line.bottom < top || line.top > bottom) continue;
                auto& app = entry(results[i]);
                RECT name{line.left, line.top + row / 8, line.right, line.top + row / 2 + 2};
                RECT kind{line.left, line.top + row / 2, line.right, line.bottom - row / 8};
                label(dc, name, app.name, (int)i == selected ? theme.accent : theme.fg);
                label(dc, kind, (app.file || app.special) ? app.detail : std::wstring(app.pinned ? tr::pick(L"Pinned · ", L"Закреплено · ") : L"") +
                                    (app.category == CatGames ? tr::get(tr::KindGame) : kindOf(app.target)),
                      theme.muted);
            }
            SelectClipRgn(dc, nullptr);
            if (results.empty()) {
                RECT line{24, top, r.right - 24, top + row};
                auto typed = queryText();
                label(dc, line,
                      tabKind() == CatAll && !typed.empty() ? tr::format(tr::get(tr::RunQuoted), typed)
                      : tabKind() != CatAll                 ? emptyTabText()
                      : scanning                      ? std::wstring(tr::get(tr::Indexing))
                                                      : std::wstring(tr::get(tr::TypeToSearch)),
                      theme.muted);
            }
            RECT footer{24, r.bottom - footerHeight(), r.right - 24, r.bottom};
            solid(RECT{0, footer.top, r.right, footer.top + 1}, ui::blend(theme.bg, theme.fg, 8));
            label(dc, footer, hintText(), theme.muted);
            SelectObject(dc, font);
            EndPaint(w, &ps);
            return 0;
        }
        case WM_LBUTTONUP: {
            if (press.held) {
                press.up();
                animKick();
            }
            POINT click{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            RECT client;
            GetClientRect(w, &client);
            if (glassOn && (fieldDragging || GetCapture() == w) && !settingsPage.active) { // end of a drag in the search box
                bool inField = fieldDragging;
                fieldDragging = false;
                if (GetCapture() == w) ReleaseCapture();
                if (inField) return 0;
            }
            if (settingsPage.active) {
                settingsPage.pressEnd();
                if (settingsPage.dragging) {
                    settingsPage.drag(click.x, client);
                    settingsPage.endDrag(); // a window pick (rules page) ends where the button is released
                    settingsPage.dragging = false;
                    ReleaseCapture();
                    animKick();
                    return 0;
                }
                settingsPage.mouse(click.x, click.y, client, true);
                if (!settingsPage.active) finishSettings();
                fitHeight(); animKick();
                return 0;
            }
            auto power = powerRect(client);
            if (PtInRect(&power, click)) {
                powerMenu(power);
                return 0;
            }
            if (auto plus = plusRect(client); PtInRect(&plus, click)) {
                plusPressed();
                return 0;
            }
            if (auto gear = gearRect(client); PtInRect(&gear, click)) {
                settingsMenu(gear);
                return 0;
            }
            if (auto terminal = terminalRect(client); PtInRect(&terminal, click)) {
                openTerminal(false);
                return 0;
            }
            if (int t = tabAt(click); t >= 0) {
                auto now = GetTickCount64();
                bool twice = t == tabClickIndex && now - tabClickAt <= GetDoubleClickTime();
                tabClickIndex = t;
                tabClickAt = now;
                if (renameTab >= 0 && t == renameTab) return 0;
                if (renameTab >= 0) cancelRename();
                tab = t;
                if (twice && t > 0) beginRename(t); // double click: rename in place
                else filter();
                return 0;
            }
            int i = (GET_Y_LPARAM(b) - listTop()) / row + scroll;
            if (GET_Y_LPARAM(b) >= listTop() && i - scroll < maxResults && i >= 0 && i < (int)results.size()) {
                selected = i;
                execute();
            }
            return 0;
        }
        case WM_MOUSEWHEEL:
            if (settingsPage.active) { settingsPage.wheel(GET_WHEEL_DELTA_WPARAM(a) > 0 ? -1 : 1); return 0; }
            if (!results.empty()) {
                selected = std::clamp(selected + (GET_WHEEL_DELTA_WPARAM(a) > 0 ? -1 : 1), 0, (int)results.size() - 1);
                ensureVisible();
                animKick();
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        case WM_CLOSE: hideWindow(); return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
// The launcher window and everything bound to it. Glass or not is a property of the window itself (a composition window
// cannot become a layered one), so a change of [appearance] glass tears this down and builds it again (rebuildWindow).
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
    DWORD corner = 2; // DWMWCP_ROUND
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
    RegisterClassW(&wc);
    startupLog(host, L"Launcher: creating window");
    if (!createWindow(h->config)) return FALSE;
    startWatch(); // installs and uninstalls refresh the list
    if (!bindKeys(window, h->config, h->shell))
        OutputDebugStringW(L"NotNow Shell: launcher hotkey unavailable; open it from the panel.\n");
    applyNightLight();
    startClipboardWatcher();
    applyDesktop();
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
        applyDesktop();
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
