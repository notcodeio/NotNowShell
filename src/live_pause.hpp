#pragma once
// Wallpaper Engine next to NotNow Shell: pauses the live wallpaper while tiled windows hide it.
//  * Wallpaper Engine pauses itself only for a MAXIMIZED or fullscreen window (its "playbackmaximized/fullscreen" rules); tiled
//    windows with gaps are neither, so a video or scene wallpaper kept rendering (about 11 % of a GPU engine on the owner's PC
//    for a 1080p video) behind two or three tiles that cover the whole screen.
//  * Here: once the windows cover at least 90 % of the work area of EVERY monitor for two seconds, `wallpaper64.exe -control
//    pause` is sent; below 86 % (a window closed, an empty workspace, a window moved away) `-control play` follows at the next
//    tick. We only send "play" for a pause we sent ourselves, so a wallpaper the user paused by hand stays paused. A marker file
//    (`<ini>.live-paused`) remembers our pause: a crashed shell cannot leave the wallpaper frozen (the next start plays it).
//  * Everything runs on one thread of its own (window enumeration, process snapshot, starting the helper), never on the UI thread.
//  * `[wallpapers] livePause=auto|off` (default auto). A fullscreen game in front changes nothing here (Wallpaper Engine has its own
//    fullscreen rule and the shell is parked).
#include <windows.h>
#include <dwmapi.h>
#include <tlhelp32.h>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
namespace livepause {
inline constexpr double CoverOn = 0.90, CoverOff = 0.86; // pause from 90 %, play again below 86 %
inline constexpr int StableTicks = 2;                    // ticks (1 s each) above CoverOn before the pause
inline constexpr int RepeatTicks = 30;                   // a pause is sent again every 30 s (a resume from sleep can undo it)
// Share (0..1) of `area` hidden by the union of `windows`, sampled on a 64 x 36 grid.
inline double coverage(const std::vector<RECT>& windows, const RECT& area) {
    int width = area.right - area.left, height = area.bottom - area.top;
    if (width <= 0 || height <= 0) return 0;
    const int columns = 64, rows = 36;
    int covered = 0;
    for (int row = 0; row < rows; ++row)
        for (int column = 0; column < columns; ++column) {
            POINT point{area.left + (int)((column + .5) * width / columns), area.top + (int)((row + .5) * height / rows)};
            for (const auto& window : windows)
                if (PtInRect(&window, point)) {
                    ++covered;
                    break;
                }
        }
    return (double)covered / (columns * rows);
}
enum class Act { None, Pause, Play };
// The pause/play decision; `lowest` is the smallest coverage over all monitors.
struct Decider {
    bool pausedByUs = false;
    int covered = 0, sincePause = 0;
    Act step(bool engineRunning, bool enabled, bool game, double lowest) {
        if (!engineRunning || !enabled) {
            covered = 0;
            if (!pausedByUs) return Act::None;
            pausedByUs = false;
            return engineRunning ? Act::Play : Act::None; // the engine is gone: nothing to resume
        }
        if (game) return Act::None;
        if (pausedByUs) {
            if (lowest < CoverOff) {
                pausedByUs = false;
                covered = 0;
                return Act::Play;
            }
            return ++sincePause >= RepeatTicks ? (sincePause = 0, Act::Pause) : Act::None;
        }
        covered = lowest >= CoverOn ? covered + 1 : 0;
        if (covered < StableTicks) return Act::None;
        pausedByUs = true;
        sincePause = 0;
        return Act::Pause;
    }
};
// Windows that really hide the desktop: visible, not minimized, not cloaked, no tool/overlay styles, on the desktop's own level.
inline std::vector<RECT> hidingWindows() {
    std::vector<RECT> list;
    EnumWindows(
        [](HWND window, LPARAM param) -> BOOL {
            if (!IsWindowVisible(window) || IsIconic(window)) return TRUE;
            LONG_PTR style = GetWindowLongPtrW(window, GWL_EXSTYLE);
            if (style & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT)) return TRUE;
            DWORD cloaked = 0;
            if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return TRUE;
            wchar_t name[64]{};
            GetClassNameW(window, name, 64);
            if (!wcscmp(name, L"Progman") || !wcscmp(name, L"WorkerW") || !wcscmp(name, L"Shell_TrayWnd") || !wcscmp(name, L"Shell_SecondaryTrayWnd")) return TRUE;
            RECT frame{};
            if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame)))) GetWindowRect(window, &frame);
            if (frame.right - frame.left < 100 || frame.bottom - frame.top < 60) return TRUE;
            ((std::vector<RECT>*)param)->push_back(frame);
            return TRUE;
        },
        (LPARAM)&list);
    return list;
}
inline double lowestCoverage() {
    auto windows = hidingWindows();
    std::vector<RECT> areas;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR monitor, HDC, LPRECT, LPARAM param) -> BOOL {
            MONITORINFO info{sizeof(info)};
            if (GetMonitorInfoW(monitor, &info)) ((std::vector<RECT>*)param)->push_back(info.rcWork);
            return TRUE;
        },
        (LPARAM)&areas);
    double lowest = 1;
    for (const auto& area : areas) lowest = std::min(lowest, coverage(windows, area));
    return areas.empty() ? 0 : lowest;
}
struct Engine {
    DWORD pid = 0;
    std::wstring exe;
};
// wallpaper64.exe / wallpaper32.exe of this user session (the executable path is where `-control` is sent).
inline Engine findEngine() {
    Engine found;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return found;
    PROCESSENTRY32W entry{sizeof(entry)};
    for (BOOL ok = Process32FirstW(snapshot, &entry); ok && !found.pid; ok = Process32NextW(snapshot, &entry)) {
        if (_wcsicmp(entry.szExeFile, L"wallpaper64.exe") && _wcsicmp(entry.szExeFile, L"wallpaper32.exe")) continue;
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
        if (!process) continue;
        wchar_t path[MAX_PATH * 2]{};
        DWORD size = MAX_PATH * 2;
        if (QueryFullProcessImageNameW(process, 0, path, &size)) found = {entry.th32ProcessID, path};
        CloseHandle(process);
    }
    CloseHandle(snapshot);
    return found;
}
inline bool alive(DWORD pid) {
    HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!process) return false;
    bool running = WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    CloseHandle(process);
    return running;
}
// `wallpaper64.exe -control pause|play`: a short-lived helper that hands the command to the running engine. Not waited for.
inline bool sendControl(const std::wstring& exe, const wchar_t* verb) {
    std::wstring command = L"\"" + exe + L"\" -control " + verb;
    std::wstring folder = exe.substr(0, exe.find_last_of(L"\\/"));
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, nullptr, folder.c_str(), &startup, &info)) return false;
    CloseHandle(info.hThread);
    CloseHandle(info.hProcess);
    return true;
}
// Only the real desktop is looked after: a test core on a private desktop (CreateDesktop) must never pause the user's wallpaper.
inline bool interactiveDesktop() {
    HDESK desktop = GetThreadDesktop(GetCurrentThreadId());
    wchar_t name[64]{};
    DWORD needed = 0;
    return desktop && GetUserObjectInformationW(desktop, UOI_NAME, name, sizeof(name), &needed) && _wcsicmp(name, L"Default") == 0;
}
class Service {
  public:
    using Log = std::function<void(const std::wstring&)>;
    ~Service() { stop(); }
    // Starts the thread once; later calls only change the config path/log (the ini is read again at every tick).
    void start(const std::wstring& config, Log log) {
        {
            std::lock_guard<std::mutex> guard(lock_);
            config_ = config;
            log_ = std::move(log);
        }
        if (thread_.joinable()) return;
        quit_ = false;
        thread_ = std::thread([this] { run(); });
    }
    void stop() {
        if (!thread_.joinable()) return;
        {
            std::lock_guard<std::mutex> guard(lock_);
            quit_ = true;
        }
        wake_.notify_all();
        thread_.join();
    }
    void game(bool on) { game_ = on; }

  private:
    std::thread thread_;
    std::mutex lock_;
    std::condition_variable wake_;
    bool quit_ = false;
    std::atomic<bool> game_{false};
    std::wstring config_;
    Log log_;
    void say(const std::wstring& text) {
        Log log;
        {
            std::lock_guard<std::mutex> guard(lock_);
            log = log_;
        }
        if (log) log(text);
    }
    static std::wstring markerOf(const std::wstring& config) { return config + L".live-paused"; }
    void run() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        Decider decider;
        Engine engine;
        int tick = 0;
        const bool interactive = interactiveDesktop();
        std::wstring config;
        bool recovered = false;
        for (;; ++tick) {
            {
                std::unique_lock<std::mutex> guard(lock_);
                if (wake_.wait_for(guard, std::chrono::seconds(1), [&] { return quit_; })) break;
                config = config_;
            }
            wchar_t mode[16]{};
            GetPrivateProfileStringW(L"wallpapers", L"livePause", L"auto", mode, 16, config.c_str());
            bool enabled = interactive && _wcsicmp(mode, L"off") != 0;
            if (engine.pid && !alive(engine.pid)) engine = {};
            if (!engine.pid && (tick % 4 == 0 || decider.pausedByUs)) engine = findEngine(); // looking for a newly started engine every 4 s
            if (engine.pid && !recovered && interactive) {
                recovered = true;
                auto marker = markerOf(config);
                if (GetFileAttributesW(marker.c_str()) != INVALID_FILE_ATTRIBUTES) { // an earlier run paused it and never played it
                    sendControl(engine.exe, L"play");
                    DeleteFileW(marker.c_str());
                    say(L"live pause: played a wallpaper left paused by an earlier run");
                }
            }
            double lowest = engine.pid && enabled && !game_ ? lowestCoverage() : 0;
            switch (decider.step(engine.pid != 0, enabled, game_, lowest)) {
                case Act::Pause: {
                    bool first = GetFileAttributesW(markerOf(config).c_str()) == INVALID_FILE_ATTRIBUTES;
                    if (first) {
                        HANDLE marker = CreateFileW(markerOf(config).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_HIDDEN, nullptr);
                        if (marker != INVALID_HANDLE_VALUE) CloseHandle(marker);
                    }
                    sendControl(engine.exe, L"pause");
                    if (first) say(L"live pause: wallpaper paused, windows cover " + std::to_wstring((int)(lowest * 100)) + L" % of the screen");
                    break;
                }
                case Act::Play:
                    sendControl(engine.exe, L"play");
                    DeleteFileW(markerOf(config).c_str());
                    say(L"live pause: wallpaper playing, windows cover " + std::to_wstring((int)(lowest * 100)) + L" %");
                    break;
                case Act::None:
                    if (!decider.pausedByUs && !engine.pid && GetFileAttributesW(markerOf(config).c_str()) != INVALID_FILE_ATTRIBUTES)
                        DeleteFileW(markerOf(config).c_str()); // the engine ended while paused: nothing left to undo
                    break;
            }
        }
        // Shutting down: never leave the user's wallpaper frozen by us.
        if (decider.pausedByUs && engine.pid && alive(engine.pid)) {
            sendControl(engine.exe, L"play");
            say(L"live pause: wallpaper played on exit");
        }
        if (decider.pausedByUs) DeleteFileW(markerOf(config).c_str());
    }
};
} // namespace livepause
