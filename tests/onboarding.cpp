#include "../src/onboarding_state.hpp"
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
static void models() {
    using namespace onboarding;
    Progress p, read;
    check(parse("Aether-onboarding 1\n1 1 7 63 0\n", read) && read.seen && read.finished &&
              read.completed == AllLessons,
          "completed legacy progress remains complete after rename");
    check(parse(serialize(p), read) && read.page == 0 && !read.seen, "new progress round trip");
    for (int page = 0; page <= FinishPage; ++page)
        for (unsigned bits = 0; bits <= AllLessons; ++bits) {
            Progress source;
            source.seen = true;
            source.page = page;
            source.completed = bits;
            source.skipped = AllLessons ^ bits;
            check(parse(serialize(source), read) && read.completed == bits && read.skipped == (AllLessons ^ bits) &&
                      read.page == page,
                  "every lesson mask survives persistence");
        }
    for (const char* bytes : {"", "Shellarchy-onboarding 2\n1 0 0 0 0\n", "Shellarchy-onboarding 1\n1 0 8 0 0\n",
                              "Shellarchy-onboarding 1\n1 1 7 0 0\n", "Shellarchy-onboarding 1\n1 0 1 64 0\n",
                              "Shellarchy-onboarding 1\n1 0 1 1 1\n", "Shellarchy-onboarding 1\n1 0 1 0 0 trailing"})
        check(!parse(bytes, read), "invalid/future/torn progress rejected");
    p.page = 1;
    check(!p.advance() && p.page == 1, "cannot claim an unperformed exercise");
    p.skip();
    check(p.advance() && p.page == 2 && !p.done(1) && p.covered(1), "skip is separate from completion");
    p.complete(1);
    check(p.done(1) && !(p.skipped & 1), "completion clears a previous skip");
    p.page = FinishPage;
    check(!p.advance(), "finish cannot silently complete unseen lessons");
    Desktop d;
    check(!d.perform(1, Action::LaunchNotes), "cannot launch result before opening search");
    d.perform(1, Action::OpenLauncher);
    check(d.perform(1, Action::LaunchNotes) && d.windows == 2 && !d.launcher,
          "launcher exercise observes actual transition");
    d = {};
    check(!d.perform(2, Action::ResizeSplit, 40), "cannot resize a missing split");
    d.perform(2, Action::AddWindow);
    check(!d.perform(2, Action::ResizeSplit, 58), "unchanged ratio is not a completed gesture");
    check(d.perform(2, Action::ResizeSplit, 44) && d.ratio == 44,
          "tiling exercise requires second window and a changed split");
    d = {};
    check(!d.perform(3, Action::TileWindow), "cannot pass floating without practising it");
    d.perform(3, Action::FloatWindow);
    check(!d.perform(3, Action::TileWindow), "returning too early does not pass floating");
    d.perform(3, Action::MoveWindow);
    check(d.perform(3, Action::TileWindow) && !d.floating, "floating exercise includes move and return");
    d = {};
    check(!d.moveFloating(420, 150), "a tiled window cannot be dragged as a floating one");
    d.perform(3, Action::FloatWindow);
    check(!d.moveFloating(336, 112), "a click without movement does not pass dragging");
    d.moveFloating(-1000, 1000);
    check(d.moved && d.floatX == 24 && d.floatY == 192, "floating drag stays inside the teaching desktop");
    d = {};
    d.perform(4, Action::VisitSecond);
    check(!d.perform(4, Action::ReturnFirst), "visiting before moving does not pass workspace exercise");
    d.perform(4, Action::MoveToSecond);
    d.perform(4, Action::VisitSecond);
    check(d.perform(4, Action::ReturnFirst) && d.notesWorkspace == 2 && d.workspace == 1,
          "window survives a workspace round trip");
    d = {};
    check(d.perform(5, Action::ChooseTheme, 1) && d.light, "appearance is a preview-only model");
    d = {};
    check(!d.perform(6, Action::RestoreDesktop), "exit rehearsal requires discovering the menu");
    d.perform(6, Action::OpenExitMenu);
    check(d.perform(6, Action::RestoreDesktop) && d.restored, "exit rehearsal restores only its model");
    for (int lesson = 1; lesson <= 4; ++lesson) {
        auto start = demonstration(lesson, 0), end = demonstration(lesson, 1);
        check(!start.tasks && end.tasks, "video timeline uses the same exercise transitions");
    }
    for (int width : {640, 960, 1440})
        for (int height : {360, 480, 800})
            for (int ratio : {35, 58, 70}) {
                auto tiles = layout::tile({0, 0, width, height}, 2, 10, ratio);
                check(tiles.size() == 2 && tiles[0].x + tiles[0].w < tiles[1].x && tiles[1].x + tiles[1].w <= width,
                      "teaching layout never overlaps or leaves its sandbox");
            }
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
static bool until(const std::function<bool()>& predicate, DWORD limit = 5000) {
    auto end = GetTickCount64() + limit;
    do {
        if (predicate()) return true;
        Sleep(20);
    } while (GetTickCount64() < end);
    return false;
}
static LRESULT send(HWND w, UINT message, WPARAM a = 0, LPARAM b = 0) {
    DWORD_PTR reply = 0;
    if (!SendMessageTimeoutW(w, message, a, b, SMTO_ABORTIFHUNG | SMTO_BLOCK, 3000, &reply))
        throw std::runtime_error("guide did not answer a bounded UI message");
    return (LRESULT)reply;
}
static void click(HWND w, int id) {
    send(w, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), (LPARAM)GetDlgItem(w, id));
}
static LPARAM scenePoint(HWND guide, int x, int y) {
    RECT area{};
    auto preview = FindWindowExW(guide, nullptr, L"Shellarchy.Onboarding.Video", nullptr);
    GetWindowRect(preview, &area);
    MapWindowPoints(nullptr, guide, (POINT*)&area, 2);
    return MAKELPARAM(area.left + x * (area.right - area.left) / 960, area.top + y * (area.bottom - area.top) / 480);
}
static void start(Guide& g, const std::wstring& exe, const std::wstring& config, const wchar_t* language,
                  const std::wstring& shots, const std::wstring& desk) {
    auto line = L"\"" + exe + L"\" --config \"" + config + L"\" --language " + language + L" --capture-directory \"" +
                shots + L"\"";
    STARTUPINFOW si{sizeof(si)};
    si.lpDesktop = (LPWSTR)desk.c_str();
    check(CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &g.process) !=
              FALSE,
          "real guide starts on isolated desktop");
    check(until([&] {
              g.window = FindWindowW(onboarding::WindowClass, nullptr);
              return g.window && GetPropW(g.window, L"Shellarchy.Onboarding.Ready");
          }),
          "guide and native controls become ready");
}
static void ui(const std::wstring& exe, const std::wstring& folder, const std::wstring& desk) {
    using namespace onboarding;
    auto config = folder + L"\\teaching.ini";
    WritePrivateProfileStringW(L"ui", L"language", L"ru", config.c_str());
    check(firstRun(config), "new user is offered learning");
    Guide g;
    start(g, exe, config, L"ru", folder, desk);
    check(until([&] {
              Progress p;
              return load(config, p) == Load::Ok && p.seen;
          }),
          "first display stores seen marker");
    check(!firstRun(config), "later sign-in does not show the course again");
    check((UINT_PTR)GetPropW(g.window, L"Shellarchy.Onboarding.Page") == 1, "welcome comes before lessons");
    check(send(g.window, WM_APP + 92) != 0, "welcome renderer exports a real UI QA image");
    click(g.window, 11);
    check((UINT_PTR)GetPropW(g.window, L"Shellarchy.Onboarding.Page") == 2, "start opens launcher lesson");
    check(!IsWindowEnabled(GetDlgItem(g.window, 11)), "next is disabled until practice or explicit skip");
    click(g.window, 16);
    Sleep(350);
    // The successful playback path must really enter PLAYING and advance its media position; fallback is tested
    // separately.
    bool played = until([&] { return (UINT_PTR)GetPropW(g.window, L"Shellarchy.Onboarding.VideoState") == 2; });
    if (!played)
        std::cerr << "Video state=" << (UINT_PTR)GetPropW(g.window, L"Shellarchy.Onboarding.VideoState")
                  << " failed=" << (UINT_PTR)GetPropW(g.window, L"Shellarchy.Onboarding.VideoFailed")
                  << " error=" << std::hex << (UINT_PTR)GetPropW(g.window, L"Shellarchy.Onboarding.VideoError")
                  << std::dec << "\n";
    check(played, "local MP4 really plays through Windows media services");
    check(until([&] { return (UINT_PTR)GetPropW(g.window, L"Shellarchy.Onboarding.VideoPosition") > 20; }),
          "video presentation clock advances");
    click(g.window, 16);
    check(until([&] { return (UINT_PTR)GetPropW(g.window, L"Shellarchy.Onboarding.VideoState") == 3; }),
          "pause really pauses the media player");
    click(g.window, 15);
    click(g.window, 18);
    auto edit = GetDlgItem(g.window, 200);
    send(edit, WM_SETTEXT, 0, (LPARAM)L"something else");
    check(!IsWindowEnabled(GetDlgItem(g.window, 18)), "wrong search does not create a successful exercise");
    send(edit, WM_SETTEXT, 0, (LPARAM)L"Заметки");
    click(g.window, 18);
    check((UINT_PTR)GetPropW(g.window, L"Shellarchy.Onboarding.Completed") == 1,
          "actual launcher result completes first exercise");
    click(g.window, 11);
    click(g.window, 15);
    click(g.window, 18);
    click(g.window, 19);
    check((UINT_PTR)GetPropW(g.window, L"Shellarchy.Onboarding.Completed") == 3,
          "second window and changed divider complete tiling");
    check(send(g.window, WM_APP + 92) != 0, "tiling practice exports for visual QA");
    click(g.window, 11);
    click(g.window, 15);
    click(g.window, 18);
    click(g.window, 19);
    click(g.window, 20);
    check((UINT_PTR)GetPropW(g.window, L"Shellarchy.Onboarding.Completed") == 7,
          "float move and tile exercise completes");
    click(g.window, 11);
    click(g.window, 15);
    click(g.window, 18);
    click(g.window, 19);
    click(g.window, 20);
    check((UINT_PTR)GetPropW(g.window, L"Shellarchy.Onboarding.Completed") == 15, "workspace round trip completes");
    click(g.window, 11);
    click(g.window, 15);
    click(g.window, 19);
    check((UINT_PTR)GetPropW(g.window, L"Shellarchy.Onboarding.Completed") == 31,
          "theme preview completes without changing user theme");
    check(ini(config.c_str(), L"appearance", L"palette", L"unchanged") == L"unchanged",
          "appearance practice does not write real settings");
    click(g.window, 11);
    click(g.window, 15);
    click(g.window, 18);
    click(g.window, 19);
    check((UINT_PTR)GetPropW(g.window, L"Shellarchy.Onboarding.Completed") == 63, "all six exercises are checked");
    check(WaitForSingleObject(g.process.hProcess, 0) == WAIT_TIMEOUT,
          "rehearsing exit never exits real Shellarchy or guide");
    check(send(g.window, WM_APP + 92) != 0, "recovery rehearsal exports for visual QA");
    click(g.window, 11);
    click(g.window, 11);
    check(WaitForSingleObject(g.process.hProcess, 4000) == WAIT_OBJECT_0, "finish exits the guide process");
    g.window = nullptr;
    Progress persisted;
    check(load(config, persisted) == Load::Ok && persisted.finished && persisted.completed == AllLessons,
          "course completion survives process exit");
    Guide again;
    start(again, exe, config, L"en", folder, desk);
    check((UINT_PTR)GetPropW(again.window, L"Shellarchy.Onboarding.Page") == 8,
          "manual replay opens completed overview");
    check(send(again.window, WM_APP + 92) != 0, "English completion page exports for QA");
    click(again.window, 22);
    check((UINT_PTR)GetPropW(again.window, L"Shellarchy.Onboarding.Page") == 1, "explicit restart resets the course");
    click(again.window, 11);
    click(again.window, 12);
    check((UINT_PTR)GetPropW(again.window, L"Shellarchy.Onboarding.Completed") == 0,
          "skip never claims completed practice");
    check(send(again.window, WM_APP + 92) != 0, "English demonstration page exports for QA");
}
static void resumeAndFallback(const std::wstring& exe, const std::wstring& folder, const std::wstring& desk) {
    using namespace onboarding;
    auto config = folder + L"\\resume.ini";
    {
        Guide g;
        start(g, exe, config, L"ru", folder, desk);
        click(g.window, 101);
        click(g.window, 15);
        click(g.window, 18);
        send(GetDlgItem(g.window, 200), WM_SETTEXT, 0, (LPARAM)L"ЗАМЕТКИ");
        click(g.window, 18);
        click(g.window, 11);
        click(g.window, 13);
        check(WaitForSingleObject(g.process.hProcess, 4000) == WAIT_OBJECT_0, "continue later closes cleanly");
        g.window = nullptr;
    }
    {
        Guide g;
        start(g, exe, config, L"ru", folder, desk);
        check((UINT_PTR)GetPropW(g.window, L"Shellarchy.Onboarding.Page") == 3 &&
                  (UINT_PTR)GetPropW(g.window, L"Shellarchy.Onboarding.Completed") == 1,
              "partial course resumes at its saved lesson with completed exercise");
        check(!IsWindowEnabled(GetDlgItem(g.window, 11)), "resuming does not pass the next exercise");
        int dpi = (int)GetDpiForWindow(g.window);
        SetWindowPos(g.window, nullptr, 0, 0, 800 * dpi / 96, 650 * dpi / 96, SWP_NOZORDER | SWP_NOACTIVATE);
        RECT client{};
        GetClientRect(g.window, &client);
        for (int id : {10, 11, 12, 13, 14, 15, 16, 17, 101, 102, 103, 104, 105, 106}) {
            auto button = GetDlgItem(g.window, id);
            if (!IsWindowVisible(button)) continue;
            RECT bounds{};
            GetWindowRect(button, &bounds);
            MapWindowPoints(nullptr, g.window, (POINT*)&bounds, 2);
            check(bounds.left >= 0 && bounds.top >= 0 && bounds.right <= client.right && bounds.bottom <= client.bottom,
                  "native controls fit the minimum learning window");
        }
        check(send(g.window, WM_APP + 92) != 0, "minimum-size learning window exports for QA");
        click(g.window, 15);
        click(g.window, 18);
        auto outside = scenePoint(g.window, 150, 200), destination = scenePoint(g.window, 400, 254);
        send(g.window, WM_LBUTTONDOWN, MK_LBUTTON, outside);
        send(g.window, WM_MOUSEMOVE, MK_LBUTTON, destination);
        send(g.window, WM_LBUTTONUP, 0, destination);
        check((UINT_PTR)GetPropW(g.window, L"Shellarchy.Onboarding.Completed") == 1,
              "dragging inside a tile does not accidentally resize the divider");
        auto tiles = layout::tile({14, 68, 932, 392}, 2, 10, 58);
        auto divider = scenePoint(g.window, tiles[0].x + tiles[0].w + 5, 254);
        send(g.window, WM_LBUTTONDOWN, MK_LBUTTON, divider);
        send(g.window, WM_MOUSEMOVE, MK_LBUTTON, destination);
        send(g.window, WM_LBUTTONUP, 0, destination);
        check((UINT_PTR)GetPropW(g.window, L"Shellarchy.Onboarding.Completed") == 3,
              "real pointer drag on the divider completes the tiling exercise");
        click(g.window, 103);
        click(g.window, 15);
        click(g.window, 18);
        auto title = scenePoint(g.window, 400, 130), moved = scenePoint(g.window, 480, 170);
        send(g.window, WM_LBUTTONDOWN, MK_LBUTTON, title);
        send(g.window, WM_MOUSEMOVE, MK_LBUTTON, moved);
        send(g.window, WM_LBUTTONUP, 0, moved);
        click(g.window, 20);
        check((UINT_PTR)GetPropW(g.window, L"Shellarchy.Onboarding.Completed") == 7,
              "real title-bar drag and return complete floating practice");
    }
    auto without = folder + L"\\without-media";
    check(CreateDirectoryW(without.c_str(), nullptr) != FALSE, "missing media fixture folder");
    auto copy = without + L"\\ShellarchyOnboarding.exe";
    check(CopyFileW(exe.c_str(), copy.c_str(), TRUE) != FALSE, "standalone media-free helper fixture");
    {
        Guide g;
        start(g, copy, without + L"\\local.ini", L"en", folder, desk);
        click(g.window, 101);
        click(g.window, 16);
        check((UINT_PTR)GetPropW(g.window, L"Shellarchy.Onboarding.VideoFailed") != 0,
              "missing MP4 produces a recoverable media fallback");
        click(g.window, 15);
        click(g.window, 18);
        send(GetDlgItem(g.window, 200), WM_SETTEXT, 0, (LPARAM)L"NOTES");
        click(g.window, 18);
        check((UINT_PTR)GetPropW(g.window, L"Shellarchy.Onboarding.Completed") == 1,
              "practice works with neither MP4 nor poster installed");
    }
    auto broken = folder + L"\\broken.ini";
    auto file = CreateFileW(progressPath(broken).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL,
                            nullptr);
    check(file != INVALID_HANDLE_VALUE, "damaged state fixture created");
    DWORD wrote = 0;
    WriteFile(file, "torn", 4, &wrote, nullptr);
    CloseHandle(file);
    check(!firstRun(broken), "damaged state never creates a sign-in popup loop");
    {
        Guide g;
        start(g, exe, broken, L"en", folder, desk);
        Progress p;
        check(load(broken, p) == Load::Ok && p.seen && p.page == 0,
              "manual learning repairs damaged state and remains usable");
    }
}
struct TestJob {
    HANDLE handle = CreateJobObjectW(nullptr, nullptr);
    TestJob() {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        check(handle && SetInformationJobObject(handle, JobObjectExtendedLimitInformation, &limits, sizeof(limits)),
              "own core/watchers have bounded cleanup");
    }
    ~TestJob() {
        if (handle) CloseHandle(handle);
    }
};
static void startCore(Guide& core, TestJob& job, const std::wstring& exe, const std::wstring& args,
                      const std::wstring& desk) {
    STARTUPINFOW si{sizeof(si)};
    si.lpDesktop = (LPWSTR)desk.c_str();
    auto line = L"\"" + exe + L"\" " + args + L" --autostart-key Software\\Shellarchy.Tests\\Onboarding." +
                std::to_wstring(GetCurrentProcessId());
    check(CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED, nullptr, nullptr, &si,
                         &core.process) != FALSE,
          "isolated first-run core starts");
    check(AssignProcessToJobObject(job.handle, core.process.hProcess) != FALSE,
          "cleanup job contains only this test core and descendants");
    ResumeThread(core.process.hThread);
    check(until(
              [&] {
                  core.window = FindWindowW(L"Shellarchy.Controller", nullptr);
                  return core.window && GetPropW(core.window, L"Shellarchy.ConfigRevision");
              },
              12000),
          "first-run core reaches ready state");
}
static void firstLaunch(const std::wstring& exe, const std::wstring& folder, const std::wstring& desk) {
    using namespace onboarding;
    auto profile = folder + L"\\profile";
    CreateDirectoryW(profile.c_str(), nullptr);
    CreateDirectoryW((profile + L"\\Shellarchy").c_str(), nullptr);
    SetEnvironmentVariableW(L"APPDATA", profile.c_str());
    SetEnvironmentVariableW(L"LOCALAPPDATA", profile.c_str());
    SetEnvironmentVariableW(L"SHELLARCHY_SAFE", nullptr);
    SetEnvironmentVariableW(L"SHELLARCHY_FAKE_FOREGROUND", L"Shellarchy.Onboarding");
    SetEnvironmentVariableW(L"SHELLARCHY_FAKE_WORKAREA", (folder + L"\\workarea.ini").c_str());
    SetEnvironmentVariableW(L"SHELLARCHY_FAKE_TASKBAR", (folder + L"\\taskbar.ini").c_str());
    auto config = profile + L"\\Shellarchy\\shellarchy.ini";
    for (auto name : {L"windows", L"panel", L"launcher", L"tray"})
        WritePrivateProfileStringW(L"modules", name, L"0", config.c_str());
    WritePrivateProfileStringW(L"keys", L"emergency", L"Ctrl+Alt+Shift+F6", config.c_str());
    WritePrivateProfileStringW(L"appearance", L"palette", L"dark", config.c_str());
    WritePrivateProfileStringW(L"explorer", L"hideTaskbar", L"0", config.c_str());
    WritePrivateProfileStringW(L"recovery", L"explorerOnCrash", L"0", config.c_str());
    WritePrivateProfileStringW(L"onboarding", L"enabled", L"1", config.c_str()); // hidden by default for now
    TestJob job;
    {
        Guide core;
        startCore(core, job, exe, L"--user-config --no-safe", desk);
        HWND guide = nullptr;
        check(until(
                  [&] {
                      guide = FindWindowW(WindowClass, nullptr);
                      return guide && GetPropW(guide, L"Shellarchy.Onboarding.Ready");
                  },
                  9000),
              "first ordinary launch automatically opens real learning centre");
        click(guide, 11);
        click(guide, 13);
        check(until([&] { return !IsWindow(guide); }), "later dismisses only learning centre");
        check(WaitForSingleObject(core.process.hProcess, 0) == WAIT_TIMEOUT,
              "dismissing first-run learning keeps Shellarchy running");
    }
    {
        Guide core;
        startCore(core, job, exe, L"--user-config --no-safe", desk);
        Sleep(2400);
        check(!FindWindowW(WindowClass, nullptr), "second normal launch does not repeat automatic onboarding");
        send(core.window, EV_COMMAND, ShowOnboarding);
        HWND guide = nullptr;
        check(until([&] {
                  guide = FindWindowW(WindowClass, nullptr);
                  return guide && GetPropW(guide, L"Shellarchy.Onboarding.Ready");
              }),
              "panel/preferences command reopens real helper from core");
        check((UINT_PTR)GetPropW(guide, L"Shellarchy.Onboarding.Page") == 2,
              "manual core entry resumes postponed lesson");
        DWORD pid = 0;
        GetWindowThreadProcessId(guide, &pid);
        HANDLE child = OpenProcess(SYNCHRONIZE, FALSE, pid);
        check(child != nullptr, "parent lifetime can be observed");
        send(core.window, WM_CLOSE);
        check(WaitForSingleObject(core.process.hProcess, 7000) == WAIT_OBJECT_0, "test core closes cleanly");
        core.window = nullptr;
        bool ended = WaitForSingleObject(child, 5000) == WAIT_OBJECT_0;
        CloseHandle(child);
        check(ended, "learning helper exits when its parent core exits");
    }
    DeleteFileW(progressPath(config).c_str());
    for (auto args : {L"--user-config --no-safe --no-onboarding", L"--user-config --safe"}) {
        Guide core;
        startCore(core, job, exe, args, desk);
        Sleep(2400);
        check(!FindWindowW(WindowClass, nullptr) && firstRun(config),
              "safe/explicitly suppressed start never consumes first-run learning");
    }
    {
        Guide core;
        startCore(core, job, exe, L"--config \"" + config + L"\" --no-safe", desk);
        Sleep(2400);
        check(!FindWindowW(WindowClass, nullptr) && firstRun(config),
              "developer config never opens unsolicited learning");
    }
    WritePrivateProfileStringW(L"modules", L"windows", L"1", config.c_str());
    WritePrivateProfileStringW(L"windows", L"motion", L"off", config.c_str());
    {
        Guide core;
        startCore(core, job, exe, L"--config \"" + config + L"\" --no-safe", desk);
        auto manager = FindWindowW(L"Shellarchy.Windows", nullptr);
        check(manager && until([&] { return (UINT_PTR)GetPropW(core.window, L"Shellarchy.CurrentSpace") == 1; }),
              "real window manager starts in the first workspace");
        send(core.window, EV_COMMAND, ShowOnboarding);
        HWND guide = nullptr;
        check(until([&] {
                  guide = FindWindowW(WindowClass, nullptr);
                  return guide && GetPropW(guide, L"Shellarchy.Onboarding.Ready");
              }),
              "learning opens beside the real window manager");
        click(guide, 104);
        click(guide, 15);
        click(guide, 18);
        SetForegroundWindow(guide);
        // Some Windows sessions expose no foreground on an inactive desktop. Never SwitchDesktop just to test a chord.
        { // The production foreground seam points at this real guide window on the inactive private desktop.
            PostMessageW(manager, WM_HOTKEY, Workspace + 1, 0);
            Sleep(200);
            click(guide, 20);
            check((UINT_PTR)GetPropW(guide, L"Shellarchy.Onboarding.Completed") == 8,
                  "posted global-hotkey message reaches the practice workspace exercise");
            check((UINT_PTR)GetPropW(core.window, L"Shellarchy.CurrentSpace") == 1,
                  "practice hotkey never switches the real window-manager workspace");
            click(guide, 14);
            PostMessageW(manager, WM_HOTKEY, Workspace + 1, 0);
            Sleep(200);
            check((UINT_PTR)GetPropW(core.window, L"Shellarchy.CurrentSpace") == 1,
                  "watching a demonstration also protects real workspaces from guide hotkeys");
        }
    }
}
int wmain(int argc, wchar_t** argv) {
    SuiteLock suiteLock;
    HDESK original = GetThreadDesktop(GetCurrentThreadId()), desktop = nullptr;
    try {
        models();
        if (argc < 2) throw std::runtime_error("pass the built ShellarchyOnboarding.exe");
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        auto name = L"Shellarchy.Onboarding.Test." + std::to_wstring(GetCurrentProcessId());
        desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
        check(desktop && SetThreadDesktop(desktop), "UI tests use private desktop without switching user desktop");
        std::wstring exe = argv[1], folder = exe.substr(0, exe.find_last_of(L"\\/")) + L"\\onboarding-test-" +
                                             std::to_wstring(GetCurrentProcessId());
        check(CreateDirectoryW(folder.c_str(), nullptr) != FALSE, "unique test data/QA folder created");
        ui(exe, folder, name);
        resumeAndFallback(exe, folder, name);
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
