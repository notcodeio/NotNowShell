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

#include "onboarding_page.hpp"
#include "onboarding_actions.hpp"
#include "onboarding_windows.hpp"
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
