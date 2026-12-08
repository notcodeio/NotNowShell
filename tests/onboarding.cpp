#include "../src/onboarding_state.hpp"
#include "../src/onboarding_look.hpp"
#include "../src/common.hpp"
#include "suite_lock.hpp"
#include <iostream>
#include <stdexcept>
#include <functional>

static unsigned checks = 0;
static void check(bool ok, const char* what) {
    ++checks;
    if (!ok) throw std::runtime_error(what);
}
static std::wstring tempFile(const std::wstring& name) {
    wchar_t dir[MAX_PATH]{};
    GetTempPathW(MAX_PATH, dir);
    return std::wstring(dir) + L"aui-guide-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" + name;
}
static void writeBytes(const std::wstring& path, const std::string& bytes) {
    auto file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    check(file != INVALID_HANDLE_VALUE, "fixture file created");
    DWORD wrote = 0;
    WriteFile(file, bytes.data(), (DWORD)bytes.size(), &wrote, nullptr);
    CloseHandle(file);
}
static void state() {
    using namespace onboarding;
    Progress p, read;
    check(parse(serialize(p), read) && !read.seen && read.news == 0, "new progress round trip");
    p.seen = true;
    p.news = 7;
    check(parse(serialize(p), read) && read.seen && read.news == 7, "progress with a read release round trip");
    // the old lesson course: anyone with a trace of it has seen the guide
    check(parse("NotNow-onboarding 1\n1 1 7 63 0\n", read) && read.seen && read.news == 0, "finished progress counts as seen");
    check(parse("NotNow-onboarding 1\n1 0 3 5 0\n", read) && read.seen, "partial progress counts as seen");
    check(parse("NotNow-onboarding 1\n0 0 0 0 0\n", read) && !read.seen, "an untouched progress file does not count");
    for (const char* bytes : {"", "NotNow-onboarding 3\n1 0\n", "NotNow-onboarding 2\n2 0\n", "NotNow-onboarding 2\n1 -1\n",
                              "NotNow-onboarding 2\n1 0 trailing", "NotNow-onboarding 1\n1 0 8 0 0\n", "NotNow-onboarding 1\n1 0 1 64 0\n",
                              "NotNow-onboarding 1\n1 0 1 1 1\n", "torn"})
        check(!parse(bytes, read), "invalid, future or torn progress is rejected");
    auto config = tempFile(L"state.ini");
    DeleteFileW(progressPath(config).c_str());
    check(due(config, 1) == Due::Welcome, "no file: the welcome page is due");
    writeBytes(progressPath(config), "NotNow-onboarding 1\n1 1 7 63 0\n");
    check(due(config, 0) == Due::No, "an old finished course with no news is not shown again");
    check(due(config, 1) == Due::News, "an old finished course sees the news once");
    Progress loaded;
    check(load(config, loaded) == Load::Ok && loaded.seen, "legacy file loads");
    loaded.news = 1;
    check(store(config, loaded) && due(config, 1) == Due::No, "news read once is not shown again");
    check(due(config, 2) == Due::News, "a newer release shows the news again");
    writeBytes(progressPath(config), "torn");
    check(due(config, 5) == Due::No, "a damaged file never opens the window by itself");
    DeleteFileW(progressPath(config).c_str());
}
static void news() {
    using namespace onboarding;
    auto releases = parseNews(L"# comment\nrelease 2 0.9.1\nen Second | b\nru Второе | в\nrelease 1 0.9.0\nen First | a\nru Первое | а\nen Only English |\n");
    check(releases.size() == 2 && latestRelease(releases) == 2, "releases and the newest number");
    check(releases[1].items.size() == 2 && releases[1].items[0].titleRu == L"Первое" && releases[1].items[0].textEn == L"a", "both languages pair up");
    check(releases[1].items[1].titleEn == L"Only English" && releases[1].items[1].titleRu.empty(), "an item without Russian keeps English");
    check(parseNews(L"").empty() && latestRelease({}) == 0, "no file, no news");
}
static void pages(const std::wstring& exeFolder) {
    using namespace onboarding;
    check(pageCount() == FirstSection + 10, "ten sections after the welcome and news pages (looks added 7.11.2026, files/terminal removed 10.11.2026, safe removed 27.11.2026, snip and overview removed 8.12.2026)");
    for (int p = FirstSection; p < pageCount(); ++p) {
        auto s = sectionOf(p);
        check(s && pageOfId(s->id) == p && !pageName(p).empty(), "every section is reachable by its id");
        for (auto& setting : s->fields) check(fieldOf(setting) != nullptr, "every setting a page shows exists in the settings model");
        check(s->fields.size() <= 8, "a page fits the controls the window creates");
        for (auto& key : s->keys) {
            bool found = false;
            for (auto& f : preferences::fields()) found |= f.section == L"keys" && f.key == key.key;
            check(found || !wcscmp(key.key, L"workspace2") || !wcscmp(key.key, L"move2"), "every key a page shows is a known [keys] name");
        }
    }
    auto tiling = sectionOf(pageOfId(L"tiling"));
    check(matches(*tiling, L"Tiling") && matches(*tiling, L"авто-раскладк") && matches(*tiling, L"  ") && !matches(*tiling, L"launcher"), "search finds a page in both languages");
    check(effectiveKey(L"Win+L") == L"Ctrl+Alt+L" && effectiveKey(L"Win + l") == L"Ctrl+Alt+L" && effectiveKey(L"Win+T") == L"Win+T" && effectiveKey(L"Ctrl+Alt+L") == L"Ctrl+Alt+L", "Win+L is shown as the Ctrl+Alt+L the core really binds");
    // a setting written from the window goes to the INI through the shared model, validated
    auto config = tempFile(L"settings.ini");
    DeleteFileW(config.c_str());
    auto gap = fieldOf({L"windows", L"gap"}), toggle = fieldOf({L"windows", L"tiling"}), layout = fieldOf({L"windows", L"layout"});
    check(gap && toggle && layout, "tiling fields exist");
    check(apply(config.c_str(), *toggle, L"0") && ini(config.c_str(), L"windows", L"tiling", L"1") == L"0", "a switch is written to the INI");
    check(apply(config.c_str(), *layout, L"grid") && valueOf(config.c_str(), *layout) == L"grid", "a choice is written to the INI");
    check(!apply(config.c_str(), *layout, L"nonsense") && valueOf(config.c_str(), *layout) == L"grid", "a value outside the choices is refused");
    check(!apply(config.c_str(), *gap, L"9999") && valueOf(config.c_str(), *gap) == gap->fallback, "a number outside its range is refused");
    check(stepped(*gap, L"10", 1) == L"11" && stepped(*gap, L"1", -1) == L"0" && stepped(*gap, L"0", -1) == L"0" && stepped(*gap, L"100", 1) == L"100", "a number steps and stays in range");
    check(apply(config.c_str(), *gap, stepped(*gap, valueOf(config.c_str(), *gap), 1)) && ini(config.c_str(), L"windows", L"gap", L"") == L"11", "a stepped number is written");
    DeleteFileW(config.c_str());
    // colours: one system colour for every plaque in high contrast
    ui::Style st;
    st.accent = RGB(1, 2, 3);
    st.contrast = true;
    for (int p = 0; p < pageCount(); ++p) check(look::plaque(st, p) == st.accent, "high contrast uses one colour for every plaque");
    st.contrast = false;
    st.accent = RGB(10, 20, 30);
    st.switchOn = RGB(40, 50, 60);
    check(look::plaque(st, 2) == st.accent && look::plaque(st, 3) == st.accent, "every plaque uses the theme accent (as the settings window)");
    // the news file ships next to the exe
    auto text = readText(newsPath(exeFolder));
    check(!parseNews(text).empty(), "the shipped what's-new file has a release");
}
struct Guide {
    PROCESS_INFORMATION process{};
    HWND window = nullptr;
    ~Guide() {
        if (process.hProcess) {
            if (window) PostMessageW(window, WM_CLOSE, 0, 0);
            if (WaitForSingleObject(process.hProcess, 4000) != WAIT_OBJECT_0) TerminateProcess(process.hProcess, 9);
            CloseHandle(process.hThread);
            CloseHandle(process.hProcess);
        }
    }
};
static bool until(const std::function<bool()>& predicate, DWORD limit = 8000) {
    auto end = GetTickCount64() + limit;
    do {
        if (predicate()) return true;
        Sleep(20);
    } while (GetTickCount64() < end);
    return false;
}
static LRESULT send(HWND w, UINT message, WPARAM a = 0, LPARAM b = 0) {
    DWORD_PTR reply = 0;
    if (!SendMessageTimeoutW(w, message, a, b, SMTO_ABORTIFHUNG | SMTO_BLOCK, 3000, &reply)) throw std::runtime_error("guide did not answer a bounded UI message");
    return (LRESULT)reply;
}
static void click(HWND w, int id) {
    send(w, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), 0);
}
static UINT_PTR prop(HWND w, const wchar_t* name) {
    return (UINT_PTR)GetPropW(w, (std::wstring(L"NotNow.Onboarding.") + name).c_str());
}
static void start(Guide& g, const std::wstring& exe, const std::wstring& config, const wchar_t* language, const std::wstring& shots, const std::wstring& desk,
                  const wchar_t* extra = L"") {
    auto line = L"\"" + exe + L"\" --config \"" + config + L"\" --language " + language + L" --capture-directory \"" + shots + L"\" " + extra;
    STARTUPINFOW si{sizeof(si)};
    si.lpDesktop = (LPWSTR)desk.c_str();
    check(CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &g.process) != FALSE, "real guide starts on isolated desktop");
    check(until([&] {
              g.window = FindWindowW(onboarding::WindowClass, nullptr);
              return g.window && prop(g.window, L"Ready");
          },
          20000),
          "guide and native controls become ready");
}
static HWND child(HWND parent, int id) {
    HWND found = nullptr;
    struct Search {
        int id;
        HWND* found;
    } search{id, &found};
    EnumChildWindows(
        parent,
        [](HWND h, LPARAM l) -> BOOL {
            auto s = (Search*)l;
            if (GetDlgCtrlID(h) == s->id && !*s->found) *s->found = h;
            return TRUE;
        },
        (LPARAM)&search);
    return found;
}
static RECT inside(HWND w, HWND of) {
    RECT r{};
    GetWindowRect(w, &r);
    MapWindowPoints(nullptr, of, (POINT*)&r, 2);
    return r;
}
// every visible footer/list control lies inside the window, none of the footer buttons overlap
// The guide lays a resize out at most once in 50 ms (the last size by its timer): wait for that layout, do not catch the
// buttons of the previous size.
static void fits(HWND g, const char* what) {
    bool inside_ = false, apart = false;
    until([&] {
        RECT client{};
        GetClientRect(g, &client);
        RECT shown[2]{};
        int count = 0;
        inside_ = true;
        for (int id : {10, 11, 12, 13}) {
            auto b = child(g, id);
            if (!b || !IsWindowVisible(b)) continue;
            auto r = inside(b, g);
            inside_ = inside_ && r.left >= 0 && r.top >= 0 && r.right <= client.right && r.bottom <= client.bottom;
            if (id != 13 && count < 2) shown[count++] = r;
        }
        RECT overlap{};
        apart = count < 2 || !IntersectRect(&overlap, &shown[0], &shown[1]);
        return inside_ && apart;
    });
    check(inside_, what);
    check(apart, "footer buttons never overlap");
}
static void guideUi(const std::wstring& exe, const std::wstring& folder, const std::wstring& desk) {
    using namespace onboarding;
    auto config = folder + L"\\guide.ini";
    WritePrivateProfileStringW(L"ui", L"language", L"ru", config.c_str());
    check(due(config, 1) == Due::Welcome, "new user is offered the guide");
    {
        Guide g;
        start(g, exe, config, L"ru", folder, desk);
        check(until([&] {
                  Progress p;
                  return load(config, p) == Load::Ok && p.seen;
              }),
              "first display stores the seen marker");
        check(due(config, 1) == Due::No, "a new user is not shown the news they never missed");
        check(prop(g.window, L"Page") == (UINT_PTR)WelcomePage + 1, "the guide opens on the welcome page");
        int dpi0 = (int)GetDpiForWindow(g.window);
        SetWindowPos(g.window, nullptr, 0, 0, 1500 * dpi0 / 96, 900 * dpi0 / 96, SWP_NOZORDER | SWP_NOACTIVATE);
        fits(g.window, "controls fit wide window");
        check(send(g.window, WM_APP + 92) != 0, "wide welcome exports a UI image");
        click(g.window, 11); // Start
        check(prop(g.window, L"Page") == (UINT_PTR)FirstSection + 1, "Start opens the first section");
        check(prop(g.window, L"Visited") == 1, "an opened section is marked visited");
        click(g.window, 11); // Next
        check(prop(g.window, L"Page") == (UINT_PTR)FirstSection + 2 && prop(g.window, L"Visited") == 3, "Next walks on to the following section");
        click(g.window, 100 + pageOfId(L"launcher"));
        check(prop(g.window, L"Page") == (UINT_PTR)pageOfId(L"launcher") + 1, "the list opens a chosen section");
        check(send(g.window, WM_APP + 92) != 0, "a section page exports a UI image");
        click(g.window, 100 + pageOfId(L"appearance"));
        check(prop(g.window, L"Page") == (UINT_PTR)pageOfId(L"appearance") + 1, "appearance section opens by id");
        check(prop(g.window, L"Settings") == 4, "the appearance page lists its four settings");
        check(send(g.window, WM_APP + 92) != 0, "appearance page exports a UI image");
        // settings: switch, stepper and choice change the INI at once
        click(g.window, 100 + pageOfId(L"tiling"));
        check(prop(g.window, L"Settings") == 5, "the tiling page lists its five settings");
        auto saves = prop(g.window, L"Saves");
        send(g.window, WM_APP + 94, 300, 0); // tiling switch
        check(ini(config.c_str(), L"windows", L"tiling", L"1") == L"0" && prop(g.window, L"Saves") == saves + 1, "a switch in the window writes the INI");
        send(g.window, WM_APP + 94, 300, 0);
        check(ini(config.c_str(), L"windows", L"tiling", L"0") == L"1", "and writes it back");
        send(g.window, WM_APP + 94, 301, 3); // layout, third option
        check(ini(config.c_str(), L"windows", L"layout", L"") == L"columns", "a choice in the window writes the INI");
        send(g.window, WM_APP + 94, 302, 1); // gap +1
        check(ini(config.c_str(), L"windows", L"gap", L"") == L"11", "a stepper in the window writes the INI");
        for (int press = 0; press < 12; ++press) send(g.window, WM_APP + 94, 302, -1); // 11 down to 0 in steps of one
        check(ini(config.c_str(), L"windows", L"gap", L"") == L"0", "the stepper stops at its lower limit");
        check(prop(g.window, L"Failed") == 0, "no save failed");
        // search narrows the list
        send(child(g.window, 200), WM_SETTEXT, 0, (LPARAM)L"клав");
        check(until([&] { return IsWindowVisible(child(g.window, 100 + pageOfId(L"keyboard"))) && !IsWindowVisible(child(g.window, 100 + pageOfId(L"tiling"))); }),
              "search filters the list");
        send(child(g.window, 200), WM_SETTEXT, 0, (LPARAM)L"");
        check(until([&] { return IsWindowVisible(child(g.window, 100 + pageOfId(L"tiling"))); }), "an empty search shows the whole list");
        // the smallest window: controls stay inside, also with large text
        int dpi = (int)GetDpiForWindow(g.window);
        SetWindowPos(g.window, nullptr, 0, 0, 900 * dpi / 96, 600 * dpi / 96, SWP_NOZORDER | SWP_NOACTIVATE);
        click(g.window, 100 + pageOfId(L"panel"));
        fits(g.window, "controls fit the smallest window");
        check(send(g.window, WM_APP + 92) != 0, "smallest window exports a UI image");
        click(g.window, 100 + NewsPage);
        check(prop(g.window, L"Page") == (UINT_PTR)NewsPage + 1, "the news page opens from the list");
        click(g.window, 12);
        check(WaitForSingleObject(g.process.hProcess, 4000) == WAIT_OBJECT_0, "Close ends the guide");
        g.window = nullptr;
    }
    // English, large text: still fits, exports
    auto big = folder + L"\\big.ini";
    WritePrivateProfileStringW(L"appearance", L"textScale", L"130", big.c_str());
    {
        Guide g;
        start(g, exe, big, L"en", folder, desk, L"--page panel");
        check(prop(g.window, L"Page") == (UINT_PTR)pageOfId(L"panel") + 1, "--page opens a section by name");
        int dpi = (int)GetDpiForWindow(g.window);
        SetWindowPos(g.window, nullptr, 0, 0, 900 * dpi / 96, 600 * dpi / 96, SWP_NOZORDER | SWP_NOACTIVATE);
        fits(g.window, "controls fit the smallest window with 130% text");
        check(send(g.window, WM_APP + 92) != 0, "large text exports a UI image");
    }
}
// The first-run wizard (--wizard, onboarding_wizard.hpp): five steps, every choice written at once, the guide only on request.
static void wizardUi(const std::wstring& exe, const std::wstring& folder, const std::wstring& desk) {
    using namespace onboarding;
    auto config = folder + L"\\wizard.ini";
    WritePrivateProfileStringW(L"ui", L"language", L"en", config.c_str());
    auto step = [](HWND w) { return prop(w, L"Wizard"); };
    {
        Guide g;
        start(g, exe, config, L"en", folder, desk, L"--wizard");
        check(step(g.window) == 1, "the wizard opens on its first step");
        Progress p;
        check(load(config, p) == Load::Ok && p.seen, "the wizard is not offered a second time");
        click(g.window, 11);
        check(until([&] { return step(g.window) == 2; }), "Next goes to the look");
        click(g.window, 101);
        check(until([&] { return ini(config.c_str(), L"appearance", L"palette", L"") == L"light"; }), "a theme card writes the palette at once");
        click(g.window, 11);
        click(g.window, 101);
        check(until([&] { return ini(config.c_str(), L"windows", L"tiling", L"") == L"0"; }), "\"As in Windows\" switches tiling off");
        click(g.window, 100);
        check(until([&] { return ini(config.c_str(), L"windows", L"tiling", L"") == L"1"; }), "\"Automatically\" switches it on again");
        click(g.window, 20);
        check(until([&] { return step(g.window) == 2; }), "Back returns to the step before");
        send(g.window, WM_APP + 95, 3);
        click(g.window, 101);
        check(until([&] { return ini(config.c_str(), L"keys", L"modifier", L"") == L"winctrlalt"; }), "the main key is written");
        click(g.window, 100);
        check(until([&] { return ini(config.c_str(), L"keys", L"modifier", L"") == L"win"; }), "and written back");
        send(g.window, WM_APP + 95, 4);
        click(g.window, 21);
        check(until([&] { return ini(config.c_str(), L"general", L"autostart", L"") == L"1"; }), "with a test configuration \"start with Windows\" goes to the settings file, not the registry");
        click(g.window, 21);
        check(until([&] { return ini(config.c_str(), L"general", L"autostart", L"") == L"0"; }), "and can be taken back");
        HWND wizardWindow = g.window;
        click(g.window, 13);
        check(until([&] {
                  g.window = FindWindowW(onboarding::WindowClass, nullptr);
                  return g.window && g.window != wizardWindow && prop(g.window, L"Ready") && prop(g.window, L"Page") >= (UINT_PTR)FirstSection + 1;
              }),
              "the link on the last step opens the guide on its first section");
    }
    {
        Guide g;
        start(g, exe, config, L"en", folder, desk, L"--wizard");
        send(g.window, WM_APP + 95, 4);
        check(until([&] { return step(g.window) == 5; }), "a step can be shown directly");
        click(g.window, 11);
        check(WaitForSingleObject(g.process.hProcess, 5000) == WAIT_OBJECT_0, "Done on the last step ends the helper without opening the guide");
        g.window = nullptr;
    }
}
static void legacyAndNews(const std::wstring& exe, const std::wstring& folder, const std::wstring& desk) {
    using namespace onboarding;
    // someone who finished the old course sees the news once, then the welcome page
    auto config = folder + L"\\finished.ini";
    writeBytes(progressPath(config), "NotNow-onboarding 1\n1 1 7 63 0\n");
    {
        Guide g;
        start(g, exe, config, L"en", folder, desk);
        check(prop(g.window, L"Page") == (UINT_PTR)NewsPage + 1, "an update with news opens the news page");
        check(prop(g.window, L"News") >= 1, "opening the news marks it read");
        Progress p;
        check(load(config, p) == Load::Ok && p.seen && p.news >= 1, "the read release is stored");
    }
    {
        Guide g;
        start(g, exe, config, L"en", folder, desk);
        check(prop(g.window, L"Page") == (UINT_PTR)WelcomePage + 1, "news already read: a manual open starts on the welcome page");
    }
    auto broken = folder + L"\\broken.ini";
    writeBytes(progressPath(broken), "torn");
    check(due(broken, 1) == Due::No, "damaged state never creates a sign-in popup loop");
    {
        Guide g;
        start(g, exe, broken, L"en", folder, desk);
        Progress p;
        check(prop(g.window, L"Page") == (UINT_PTR)WelcomePage + 1 && load(broken, p) == Load::Ok && p.seen, "manual open repairs damaged state and stays usable");
    }
}
struct TestJob {
    HANDLE handle = CreateJobObjectW(nullptr, nullptr);
    TestJob() {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        check(handle && SetInformationJobObject(handle, JobObjectExtendedLimitInformation, &limits, sizeof(limits)), "own core/watchers have bounded cleanup");
    }
    ~TestJob() {
        if (handle) CloseHandle(handle);
    }
};
static void startCore(Guide& core, TestJob& job, const std::wstring& exe, const std::wstring& args, const std::wstring& desk) {
    STARTUPINFOW si{sizeof(si)};
    si.lpDesktop = (LPWSTR)desk.c_str();
    auto line = L"\"" + exe + L"\" " + args + L" --autostart-key Software\\NotNow.Tests\\Onboarding." + std::to_wstring(GetCurrentProcessId());
    check(CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED, nullptr, nullptr, &si, &core.process) != FALSE, "isolated first-run core starts");
    check(AssignProcessToJobObject(job.handle, core.process.hProcess) != FALSE, "cleanup job contains only this test core and descendants");
    ResumeThread(core.process.hThread);
    check(until(
              [&] {
                  core.window = FindWindowW(L"NotNow.Controller", nullptr);
                  return core.window && GetPropW(core.window, L"NotNow.ConfigRevision");
              },
              12000),
          "first-run core reaches ready state");
}
static void firstLaunch(const std::wstring& exe, const std::wstring& folder, const std::wstring& desk) {
    using namespace onboarding;
    auto profile = folder + L"\\profile";
    CreateDirectoryW(profile.c_str(), nullptr);
    CreateDirectoryW((profile + L"\\NotNow").c_str(), nullptr);
    SetEnvironmentVariableW(L"APPDATA", profile.c_str());
    SetEnvironmentVariableW(L"LOCALAPPDATA", profile.c_str());
    SetEnvironmentVariableW(L"NOTNOW_SAFE", nullptr);
    SetEnvironmentVariableW(L"NOTNOW_FAKE_WORKAREA", (folder + L"\\workarea.ini").c_str());
    SetEnvironmentVariableW(L"NOTNOW_FAKE_TASKBAR", (folder + L"\\taskbar.ini").c_str());
    auto config = profile + L"\\NotNow\\notnow.ini";
    for (auto name : {L"windows", L"panel", L"launcher", L"tray"}) WritePrivateProfileStringW(L"modules", name, L"0", config.c_str());
    WritePrivateProfileStringW(L"keys", L"emergency", L"Ctrl+Alt+Shift+F6", config.c_str());
    WritePrivateProfileStringW(L"appearance", L"palette", L"dark", config.c_str());
    WritePrivateProfileStringW(L"explorer", L"hideTaskbar", L"0", config.c_str());
    WritePrivateProfileStringW(L"recovery", L"explorerOnCrash", L"0", config.c_str());
    WritePrivateProfileStringW(L"onboarding", L"enabled", L"1", config.c_str()); // on by default since 4.11.2026; written to be explicit
    TestJob job;
    {
        Guide core;
        startCore(core, job, exe, L"--user-config --no-safe", desk);
        HWND guide = nullptr;
        check(until(
                  [&] {
                      guide = FindWindowW(WindowClass, nullptr);
                      return guide && prop(guide, L"Ready");
                  },
                  9000),
              "first ordinary launch automatically opens the guide");
        click(guide, 12);
        check(until([&] { return !IsWindow(guide); }), "closing the guide leaves NotNow Shell running");
        check(WaitForSingleObject(core.process.hProcess, 0) == WAIT_TIMEOUT, "dismissing the first-run guide keeps NotNow Shell running");
    }
    {
        Guide core;
        startCore(core, job, exe, L"--user-config --no-safe", desk);
        Sleep(2400);
        check(!FindWindowW(WindowClass, nullptr), "second normal launch does not repeat the guide");
        send(core.window, EV_COMMAND, ShowOnboarding);
        HWND guide = nullptr;
        check(until([&] {
                  guide = FindWindowW(WindowClass, nullptr);
                  return guide && prop(guide, L"Ready");
              }),
              "panel/preferences command reopens the helper from the core");
        DWORD pid = 0;
        GetWindowThreadProcessId(guide, &pid);
        HANDLE childProcess = OpenProcess(SYNCHRONIZE, FALSE, pid);
        check(childProcess != nullptr, "parent lifetime can be observed");
        send(core.window, WM_CLOSE);
        check(WaitForSingleObject(core.process.hProcess, 7000) == WAIT_OBJECT_0, "test core closes cleanly");
        core.window = nullptr;
        bool ended = WaitForSingleObject(childProcess, 5000) == WAIT_OBJECT_0;
        CloseHandle(childProcess);
        check(ended, "the guide exits when its parent core exits");
    }
    DeleteFileW(progressPath(config).c_str());
    for (auto args : {L"--user-config --no-safe --no-onboarding", L"--user-config --safe"}) {
        Guide core;
        startCore(core, job, exe, args, desk);
        Sleep(2400);
        check(!FindWindowW(WindowClass, nullptr) && due(config, 1) == Due::Welcome, "safe/suppressed start never consumes the first-run guide");
    }
}
int wmain(int argc, wchar_t** argv) {
    SuiteLock suiteLock;
    HDESK original = GetThreadDesktop(GetCurrentThreadId()), desktop = nullptr;
    try {
        if (argc < 2) throw std::runtime_error("pass the built NotNowOnboarding.exe");
        std::wstring exe = argv[1], exeFolder = exe.substr(0, exe.find_last_of(L"\\/"));
        state();
        news();
        pages(exeFolder);
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        auto name = L"NotNow.Onboarding.Test." + std::to_wstring(GetCurrentProcessId());
        desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
        check(desktop && SetThreadDesktop(desktop), "UI tests use private desktop without switching user desktop");
        // The folder stays after the run (QA material), so the process number alone repeats sooner or later and the next run
        // fails on a folder that exists (19.11.2026): the time of the start makes the name unique.
        std::wstring folder = exeFolder + L"\\onboarding-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
        check(CreateDirectoryW(folder.c_str(), nullptr) != FALSE, "unique test data/QA folder created");
        guideUi(exe, folder, name);
        wizardUi(exe, folder, name);
        legacyAndNews(exe, folder, name);
        if (argc >= 3) firstLaunch(argv[2], folder, name);
        std::wcout << L"QA: " << folder << L"\n";
        SetThreadDesktop(original);
        CloseDesktop(desktop);
        desktop = nullptr;
        std::cout << checks << " onboarding checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        if (desktop) {
            SetThreadDesktop(original);
            CloseDesktop(desktop);
        }
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
}
