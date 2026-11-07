#pragma once
// Per-workspace wallpapers drawn by NotNow Shell itself (rules and pure parts: wallpaper_model.hpp, docs/UI-SYSTEM.md).
//  * Our own windows sit in Explorer's desktop host, below the icon layer: a child of the WorkerW that Progman spawns after
//    0x052C (Windows 11 24H2+: a child of Progman; older builds: the WorkerW after the one holding SHELLDLL_DefView), at the
//    bottom of its z-order, so Wallpaper Engine's window (same parent) always covers ours. They draw through a flip-model
//    DXGI swap chain: Progman has no redirection bitmap on Windows 11 24H2+, so GDI and Direct2D HWND-target windows below it
//    are never composed (checked on a real desktop, build 26300), a swap chain is. Windows' wallpaper is never changed
//    (SystemParametersInfo is slow and flashes); a workspace without a picture hides our windows and Windows' own shows.
//  * Everything that touches those windows lives on one private thread: a window attached to Explorer's input queue must
//    never share a thread with the shell core. Pictures are decoded with WIC on a second, low-priority thread, shrunk to the
//    monitor, and at most `CacheLimit` pictures are kept.
//  * Switching workspaces crossfades the two pictures in 140 ms (instant with reduced motion).
#include "render.hpp"
#include "wallpaper_model.hpp"
#include "wallpaper_art.hpp"
#include "wallpaper_live.hpp"
#include "peek_media.hpp"
#include <wincodec.h>
#include <tlhelp32.h>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

namespace wallpaper {
struct Pixels {
    Size size;
    std::vector<unsigned char> data; // premultiplied BGRA, size.w * size.h * 4
};
struct Image {
    std::map<unsigned long long, Pixels> bySize; // key: monitor size
};
inline unsigned long long sizeKey(Size s) { return ((unsigned long long)(unsigned)s.w << 32) | (unsigned)s.h; }
struct Config {
    std::vector<std::wstring> perSpace = std::vector<std::wstring>(9);
    std::wstring fallback;
    Fit fit = Fit::Fill;
    bool belowLive = true; // liveWallpaper=below; off = hide ours while Wallpaper Engine runs
    bool any() const {
        return !fallback.empty() || std::any_of(perSpace.begin(), perSpace.end(), [](auto& s) { return !s.empty(); });
    }
};
inline std::wstring expand(const std::wstring& text) {
    if (text.find(L'%') == std::wstring::npos) return text;
    wchar_t out[MAX_PATH * 2];
    DWORD n = ExpandEnvironmentStringsW(text.c_str(), out, (DWORD)(sizeof(out) / sizeof(out[0])));
    return n && n <= sizeof(out) / sizeof(out[0]) ? std::wstring(out) : text;
}
inline Config readConfig(const wchar_t* ini) {
    Config c;
    auto text = [&](const wchar_t* key, const wchar_t* fallback) {
        wchar_t buffer[MAX_PATH * 2]{};
        GetPrivateProfileStringW(L"wallpapers", key, fallback, buffer, (DWORD)(sizeof(buffer) / sizeof(buffer[0])), ini);
        std::wstring value = buffer;
        while (!value.empty() && iswspace(value.back())) value.pop_back();
        while (!value.empty() && iswspace(value.front())) value.erase(value.begin());
        if (value.size() >= 2 && value.front() == L'"' && value.back() == L'"') value = value.substr(1, value.size() - 2);
        return expand(value);
    };
    for (int i = 0; i < 9; ++i) c.perSpace[i] = text(std::to_wstring(i + 1).c_str(), L"");
    c.fallback = text(L"default", L"");
    // `ascii-video:<path>` (wallpaper_live.hpp): a video played as live ASCII; the key carries the theme colours and the colour
    // choice, so a theme change rebuilds it.
    wallart::Colors colors{color(ini, L"background", L"181B24"), color(ini, L"foreground", L"C6D0F5"), color(ini, L"accent", L"8CAAEE"),
                           color(ini, L"muted", L"8B91AD")};
    bool pictureColours = GetPrivateProfileIntW(L"wallart", L"pictureColours", 1, ini) != 0;
    auto art = [&](std::wstring& value) {
        if (liveart::videoSpec(value)) value = liveart::videoKey(value, colors, pictureColours);
    };
    for (auto& value : c.perSpace) art(value);
    art(c.fallback);
    c.fit = parseFit(text(L"fit", L"fill"));
    c.belowLive = text(L"liveWallpaper", L"below") != L"off";
    return c;
}
inline bool liveWallpaperRunning() {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W entry{sizeof(entry)};
    bool found = false;
    for (BOOL ok = Process32FirstW(snapshot, &entry); ok && !found; ok = Process32NextW(snapshot, &entry))
        found = _wcsicmp(entry.szExeFile, L"wallpaper64.exe") == 0 || _wcsicmp(entry.szExeFile, L"wallpaper32.exe") == 0;
    CloseHandle(snapshot);
    return found;
}
// The window the wallpaper layer lives in: Explorer's wallpaper host, below the desktop icons.
inline HWND desktopHost(bool poke) {
    HWND progman = FindWindowW(L"Progman", nullptr);
    if (!progman) return nullptr;
    if (poke) {
        DWORD_PTR ignored = 0;
        SendMessageTimeoutW(progman, 0x052C, 0xD, 1, SMTO_NORMAL | SMTO_ABORTIFHUNG, 500, &ignored); // what Wallpaper Engine sends
    }
    if (HWND worker = FindWindowExW(progman, nullptr, L"WorkerW", nullptr)) return worker; // Windows 11 24H2 and later
    HWND found = nullptr;
    struct Search {
        HWND result;
    } search{};
    EnumWindows(
        [](HWND top, LPARAM l) -> BOOL {
            if (FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr)) {
                ((Search*)l)->result = FindWindowExW(nullptr, top, L"WorkerW", nullptr);
                return FALSE;
            }
            return TRUE;
        },
        (LPARAM)&search);
    found = search.result;
    return found;
}

class Service {
  public:
    ~Service() { stop(); }
    // Reads `[wallpapers]` and starts (or reconfigures, or stops) the layer. Call on module start and on every config change.
    void configure(const Host& host, int space) {
        host_ = host;
        space_ = space;
        auto config = readConfig(host.config);
        {
            std::lock_guard<std::mutex> guard(lock_);
            config_ = config;
        }
        if (!config.any() && !thread_.joinable()) return; // nothing to show and nothing to undo
        start();
        if (control_) PostMessageW(control_, MsgConfig, 0, 0);
    }
    void setSpace(int space) {
        space_ = space;
        if (control_) PostMessageW(control_, MsgSpace, 0, 0);
    }
    void displayChanged() {
        if (control_) PostMessageW(control_, MsgConfig, 0, 0);
    }
    // A fullscreen game is in front: no 2 s look at the desktop host and Wallpaper Engine, and the GPU device goes back (the
    // layer is rebuilt by the next frame). Leaving repaints at once.
    void pause(bool on) {
        paused_ = on;
        if (control_) PostMessageW(control_, MsgPause, on ? 1 : 0, 0);
    }
    void stop() {
        if (thread_.joinable()) {
            quit_ = true;
            if (control_) PostMessageW(control_, WM_CLOSE, 0, 0);
            thread_.join();
        }
        {
            std::lock_guard<std::mutex> guard(jobLock_);
            quitDecode_ = true;
        }
        jobWake_.notify_all();
        if (decoder_.joinable()) decoder_.join();
        control_ = nullptr;
        quit_ = false;
        quitDecode_ = false;
        jobs_.clear();
    }
    // Test hooks: the layer publishes its state as properties of its control window (class NotNow.WallpaperControl).
  private:
    static constexpr UINT MsgSpace = WM_APP + 1, MsgConfig = WM_APP + 2, MsgDecoded = WM_APP + 3, MsgSample = WM_APP + 4, MsgPause = WM_APP + 5,
                          MsgVideo = WM_APP + 6;
    static constexpr UINT_PTR FrameTimer = 1, KeepTimer = 2, LiveTimer = 3;
    // A live ASCII wallpaper per layer window (wallpaper_live.hpp): its scene and its device-bound painter.
    struct Live {
        std::wstring key;
        Size size;
        bool ownColours = false; // a video keeps its own colours
        liveart::Scene scene;
        liveart::Painter painter;
    };
    std::map<HWND, std::unique_ptr<Live>> live_;
    std::vector<liveart::Scene::Lit> lit_;
    double liveLast_ = 0;
    bool liveTimerOn_ = false;
    // An ASCII video (liveart::videoSpec): one player for all monitors, muted and looping; frames come back already scaled
    // to the character grid by the GPU (peek_media.hpp), so the CPU only reads a few thousand pixels per frame.
    std::unique_ptr<peekmedia::Player> video_;
    std::wstring videoPath_;
    std::vector<std::uint32_t> videoPixels_;
    void closeVideo() {
        video_.reset();
        videoPath_.clear();
    }
    struct Win {
        HWND hwnd = nullptr;
        RECT monitor{};
        Size size;
        IDXGISwapChain1* chain = nullptr;
        std::map<int, ID2D1Bitmap*> bitmaps;
        float alpha = -1.f;
    };
    struct Job {
        std::wstring path;
        std::vector<Size> monitors;
        Fit fit;
    };
    struct Decoded {
        std::wstring path;
        Fit fit;
        std::shared_ptr<Image> image; // null = failed
    };

    void start() {
        if (thread_.joinable()) return;
        quit_ = false;
        ready_ = false;
        thread_ = std::thread([this] { run(); });
        for (int i = 0; i < 200 && !ready_; ++i) Sleep(5); // the control window exists after this
    }
    void log(const std::wstring& line) {
        if (host_.config) startupLog(host_, (L"wallpaper: " + line).c_str());
    }

    // ---- wallpaper thread --------------------------------------------------------------------------------------
    std::atomic<HWND> control_{nullptr};
    std::thread thread_, decoder_;
    std::atomic<bool> quit_{false}, ready_{false}, paused_{false};
    std::atomic<int> space_{0};
    Host host_{};
    std::mutex lock_;
    Config config_;
    // State below belongs to the wallpaper thread.
    Config cfg_;
    std::vector<Win> wins_;
    HWND parent_ = nullptr;
    render::Device device_;
    ID2D1Factory* factory_ = nullptr;
    std::map<std::wstring, std::shared_ptr<Image>> images_;
    std::vector<std::wstring> ids_;
    Lru lru_;
    Fade fade_;
    std::wstring wanted_, shownPath_, signature_;
    bool layeredOk_ = false, liveRunning_ = false, timerOn_ = false, failureLogged_ = false;
    double lastFrame_ = 0;

    static LRESULT CALLBACK controlProc(HWND w, UINT m, WPARAM a, LPARAM b) {
        auto self = (Service*)GetWindowLongPtrW(w, GWLP_USERDATA);
        if (m == WM_NCCREATE) {
            self = (Service*)((CREATESTRUCTW*)b)->lpCreateParams;
            SetWindowLongPtrW(w, GWLP_USERDATA, (LONG_PTR)self);
        }
        if (!self) return DefWindowProcW(w, m, a, b);
        switch (m) {
        case MsgSpace: self->applySpace(); return 0;
        case MsgConfig: self->reconfigure(); return 0;
        case MsgDecoded: self->decoded((Decoded*)b); return 0;
        case MsgPause: self->pauseNow(a != 0); return 0;
        case MsgVideo: return 0; // the player's events: looping and muting are set up front, nothing to answer
        case MsgSample: return (LRESULT)self->sampleCenter(); // test hook: the colour in the middle of the first monitor, as drawn now
        case WM_TIMER:
            if (a == FrameTimer) self->frame();
            if (a == KeepTimer) self->keep();
            if (a == LiveTimer) self->liveFrame();
            return 0;
        case WM_CLOSE: DestroyWindow(w); return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
        }
        return DefWindowProcW(w, m, a, b);
    }
    static LRESULT CALLBACK layerProc(HWND w, UINT m, WPARAM a, LPARAM b) {
        if (m == WM_ERASEBKGND) return 1;
        if (m == WM_PAINT) {
            auto self = (Service*)GetWindowLongPtrW(w, GWLP_USERDATA);
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            EndPaint(w, &ps);
            if (self) self->paintWindow(w);
            return 0;
        }
        if (m == WM_PRINT || m == WM_PRINTCLIENT) {
            if (auto self = (Service*)GetWindowLongPtrW(w, GWLP_USERDATA)) self->printWindow(w, (HDC)a);
            return 0;
        }
        if (m == WM_NCHITTEST) return HTTRANSPARENT;
        if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        return DefWindowProcW(w, m, a, b);
    }
    void run() {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        D2D1_FACTORY_OPTIONS options{};
        D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), &options, (void**)&factory_);
        WNDCLASSW wc{};
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpfnWndProc = controlProc;
        wc.lpszClassName = L"NotNow.WallpaperControl";
        RegisterClassW(&wc);
        wc.lpfnWndProc = layerProc;
        wc.lpszClassName = L"NotNow.Wallpaper";
        RegisterClassW(&wc);
        HWND control = CreateWindowExW(0, L"NotNow.WallpaperControl", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, this);
        control_ = control;
        ready_ = true;
        if (control && factory_) {
            SetTimer(control, KeepTimer, 2000, nullptr);
            reconfigure();
            MSG msg;
            while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
        destroyWindows();
        images_.clear();
        device_.reset();
        render::release(factory_);
        UnregisterClassW(L"NotNow.Wallpaper", wc.hInstance);
        UnregisterClassW(L"NotNow.WallpaperControl", wc.hInstance);
        control_ = nullptr;
        CoUninitialize();
    }
    static BOOL CALLBACK collect(HMONITOR monitor, HDC, LPRECT, LPARAM l) {
        MONITORINFO mi{sizeof(mi)};
        if (GetMonitorInfoW(monitor, &mi)) ((std::vector<RECT>*)l)->push_back(mi.rcMonitor);
        return TRUE;
    }
    std::wstring signatureNow(HWND parent) {
        std::vector<RECT> monitors;
        EnumDisplayMonitors(nullptr, nullptr, collect, (LPARAM)&monitors);
        std::wstring s = std::to_wstring((UINT_PTR)parent);
        for (auto& r : monitors) s += L"|" + std::to_wstring(r.left) + L"," + std::to_wstring(r.top) + L"," + std::to_wstring(r.right) + L"," + std::to_wstring(r.bottom);
        return s;
    }
    void destroyWindows() {
        for (auto& w : wins_) {
            for (auto& b : w.bitmaps) render::release(b.second);
            render::release(w.chain);
            if (w.hwnd && IsWindow(w.hwnd)) DestroyWindow(w.hwnd);
        }
        wins_.clear();
        closeVideo();
        live_.clear();
    }
    // (Re)creates one window per monitor inside the desktop host. False when there is no host to live in.
    bool buildWindows(bool poke) {
        destroyWindows();
        parent_ = desktopHost(poke);
        signature_ = signatureNow(parent_);
        if (!parent_) {
            log(L"no desktop host (Progman) to draw in; Windows' wallpaper stays");
            return false;
        }
        std::vector<RECT> monitors;
        EnumDisplayMonitors(nullptr, nullptr, collect, (LPARAM)&monitors);
        for (auto& r : monitors) {
            POINT origin{r.left, r.top};
            ScreenToClient(parent_, &origin);
            Win win;
            win.monitor = r;
            win.size = {r.right - r.left, r.bottom - r.top};
            for (int attempt = 0; attempt < 2 && !win.hwnd; ++attempt) {
                // A child window may be layered only when the process declares Windows 8 support; without it creation fails.
                win.hwnd = CreateWindowExW((layeredOk_ ? WS_EX_LAYERED : 0) | WS_EX_NOACTIVATE | WS_EX_NOPARENTNOTIFY | WS_EX_NOREDIRECTIONBITMAP, L"NotNow.Wallpaper", L"NotNow Shell wallpaper",
                                           WS_CHILD | WS_CLIPSIBLINGS, origin.x, origin.y, win.size.w, win.size.h, parent_, nullptr,
                                           GetModuleHandleW(nullptr), nullptr);
                if (!win.hwnd && layeredOk_) {
                    layeredOk_ = false;
                    log(L"child layered windows unavailable: fades to Windows' wallpaper are cuts");
                }
            }
            if (!win.hwnd) {
                if (!failureLogged_) log(L"cannot create the wallpaper window (error " + std::to_wstring(GetLastError()) + L")");
                failureLogged_ = true;
                continue;
            }
            SetWindowLongPtrW(win.hwnd, GWLP_USERDATA, (LONG_PTR)this);
            if (layeredOk_ && !SetLayeredWindowAttributes(win.hwnd, 0, 255, LWA_ALPHA)) {
                // Child layered windows need a Windows 8 manifest: without it the fade to Windows' wallpaper becomes a cut.
                layeredOk_ = false;
                SetWindowLongPtrW(win.hwnd, GWL_EXSTYLE, GetWindowLongPtrW(win.hwnd, GWL_EXSTYLE) & ~WS_EX_LAYERED);
                log(L"child layered windows unavailable: fades to Windows' wallpaper are cuts");
            }
            SetWindowPos(win.hwnd, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            wins_.push_back(std::move(win));
        }
        return !wins_.empty();
    }
    void reconfigure() {
        Config next;
        {
            std::lock_guard<std::mutex> guard(lock_);
            next = config_;
        }
        bool unchanged = !wins_.empty() && next.perSpace == cfg_.perSpace && next.fallback == cfg_.fallback && next.fit == cfg_.fit;
        cfg_ = next;
        if (unchanged) { // any other setting was saved: keep what is on screen (a changed liveWallpaper mode applies at once)
            applySpace();
            kick();
            return;
        }
        liveRunning_ = liveWallpaperRunning();
        images_.clear(); // fit or paths may have changed; decoded pictures are cheap to rebuild
        ids_.clear();
        lru_.clear();
        fade_ = Fade();
        wanted_.clear();
        shownPath_.clear();
        if (!cfg_.any()) {
            destroyWindows();
            publish();
            return;
        }
        if (!buildWindows(true)) return;
        applySpace();
    }
    int idOf(const std::wstring& path) {
        auto it = std::find(ids_.begin(), ids_.end(), path);
        if (it != ids_.end()) return (int)(it - ids_.begin());
        ids_.push_back(path);
        return (int)ids_.size() - 1;
    }
    bool hidden() const { return liveRunning_ && !cfg_.belowLive; }
    void applySpace() {
        if (wins_.empty()) return;
        auto path = pick(cfg_.perSpace, cfg_.fallback, space_);
        if (path == shownPath_ && wanted_.empty()) return;
        if (path.empty()) {
            wanted_.clear();
            shownPath_.clear();
            fade_.show(-1);
            kick();
            return;
        }
        wanted_ = path;
        auto it = images_.find(path);
        if (it != images_.end() && haveAllSizes(*it->second)) {
            lru_.touch(path);
            wanted_.clear();
            shownPath_ = path;
            fade_.show(idOf(path));
            kick();
            return;
        }
        request(path);
    }
    bool haveAllSizes(const Image& image) const {
        for (auto& w : wins_)
            if (!image.bySize.count(sizeKey(w.size))) return false;
        return true;
    }
    void request(const std::wstring& path) {
        Job job{path, {}, cfg_.fit};
        for (auto& w : wins_)
            if (std::none_of(job.monitors.begin(), job.monitors.end(), [&](Size s) { return s.w == w.size.w && s.h == w.size.h; })) job.monitors.push_back(w.size);
        {
            std::lock_guard<std::mutex> guard(jobLock_);
            jobs_.erase(std::remove_if(jobs_.begin(), jobs_.end(), [&](const Job& j) { return j.path == path; }), jobs_.end());
            jobs_.push_back(std::move(job));
        }
        if (!decoder_.joinable()) decoder_ = std::thread([this] { decodeLoop(); });
        jobWake_.notify_one();
    }
    void decoded(Decoded* result) {
        std::unique_ptr<Decoded> owned(result);
        if (!owned || owned->fit != cfg_.fit) return;
        if (!owned->image) {
            log(L"cannot load " + owned->path + L"; Windows' wallpaper stays for this workspace");
            if (owned->path == wanted_) {
                wanted_.clear();
                shownPath_ = owned->path; // do not retry on every switch; a config reload retries
                fade_.show(-1);
                kick();
            }
            return;
        }
        images_[owned->path] = owned->image;
        for (auto& dropped : lru_.touch(owned->path)) {
            int id = idOf(dropped);
            if (id == fade_.back || id == fade_.front) { // still on screen: keep it one more round
                lru_.touch(dropped);
                continue;
            }
            images_.erase(dropped);
            for (auto& w : wins_) {
                auto b = w.bitmaps.find(id);
                if (b != w.bitmaps.end()) {
                    render::release(b->second);
                    w.bitmaps.erase(b);
                }
            }
        }
        if (owned->path == wanted_) {
            if (!haveAllSizes(*owned->image)) { // monitors changed while decoding
                request(owned->path);
                return;
            }
            wanted_.clear();
            shownPath_ = owned->path;
            fade_.show(idOf(owned->path));
            kick();
        }
    }
    // Test hooks: the state of the layer as properties of the control window (message-only, class NotNow.WallpaperControl).
    void publish() {
        if (!control_) return;
        HWND c = control_;
        auto put = [&](const wchar_t* name, int value) { SetPropW(c, name, (HANDLE)(INT_PTR)value); };
        put(L"NotNow.Wallpaper.Windows", (int)wins_.size());
        put(L"NotNow.Wallpaper.Front", fade_.front + 1);
        put(L"NotNow.Wallpaper.Back", fade_.back + 1);
        put(L"NotNow.Wallpaper.Amount", (int)lroundf(fade_.amount * 1000.f));
        put(L"NotNow.Wallpaper.Coverage", (int)lroundf(fade_.coverage() * 1000.f));
        put(L"NotNow.Wallpaper.Images", (int)images_.size());
        put(L"NotNow.Wallpaper.Layered", layeredOk_ ? 1 : 0);
    }
    void kick() {
        lastFrame_ = nowMs();
        if (!timerOn_) {
            SetTimer(control_, FrameTimer, 6, nullptr);
            timerOn_ = true;
        }
        frame();
    }
    // Test hook: NOTNOW_WALLPAPER_FADE_SPEED (0.01..1) slows the crossfade so a test on a loaded machine can still see
    // the state where both pictures are drawn. Unset = 1 (the 140 ms of motion::WallpaperFade).
    static float fadeSpeed() {
        static float speed = [] {
            wchar_t value[16]{};
            if (!GetEnvironmentVariableW(L"NOTNOW_WALLPAPER_FADE_SPEED", value, 16)) return 1.f;
            float v = (float)_wtof(value);
            return v >= .01f && v <= 1.f ? v : 1.f;
        }();
        return speed;
    }
    static double nowMs() {
        static LARGE_INTEGER frequency{};
        if (!frequency.QuadPart) QueryPerformanceFrequency(&frequency);
        LARGE_INTEGER counter;
        QueryPerformanceCounter(&counter);
        return counter.QuadPart * 1000.0 / frequency.QuadPart;
    }
    void frame() {
        double now = nowMs();
        float dt = (float)std::min(now - lastFrame_, 50.0) / 1000.f * fadeSpeed();
        lastFrame_ = now;
        fade_.step(dt, motion::reducedMotion());
        for (auto& w : wins_) paintWindow(w.hwnd);
        publish();
        if (!fade_.moving() && timerOn_) {
            KillTimer(control_, FrameTimer);
            timerOn_ = false;
        }
        liveTimer(!fade_.moving() && liveKey() != nullptr && !paused_ && !hidden());
    }
    // ---- live ASCII (wallpaper_live.hpp) ---------------------------------------------------------------------------
    const std::wstring* liveKey() const {
        if (fade_.front < 0 || fade_.front >= (int)ids_.size()) return nullptr;
        auto& key = ids_[fade_.front];
        return key.find(L"~live") != std::wstring::npos ? &key : nullptr;
    }
    void liveTimer(bool on) {
        if (on == liveTimerOn_) return;
        if (on) {
            liveLast_ = nowMs();
            SetTimer(control_, LiveTimer, 1000 / liveart::FramesPerSecond, nullptr);
        } else
            KillTimer(control_, LiveTimer);
        liveTimerOn_ = on;
    }
    // Is the desktop of this monitor hidden by a maximized or fullscreen window in front? Then there is nothing to animate.
    static bool covered(const RECT& monitor) {
        HWND front = GetForegroundWindow();
        if (!front || !IsWindowVisible(front)) return false;
        RECT box{};
        if (!GetWindowRect(front, &box)) return false;
        RECT overlap{};
        if (!IntersectRect(&overlap, &box, &monitor)) return false;
        bool fills = box.left <= monitor.left && box.top <= monitor.top && box.right >= monitor.right && box.bottom >= monitor.bottom;
        return IsZoomed(front) || fills;
    }
    void liveFrame() {
        auto key = liveKey();
        std::wstring video;
        if (!key || !liveart::videoSpec(*key, &video)) closeVideo();
        if (!key || paused_ || hidden() || fade_.moving()) {
            if (video_) video_->pause();
            liveTimer(false);
            return;
        }
        bool anyShown = false;
        for (auto& w : wins_) anyShown |= !covered(w.monitor);
        if (!video.empty()) {
            if (!video_ || videoPath_ != video) {
                closeVideo();
                video_ = std::make_unique<peekmedia::Player>();
                if (!video_->open(video, control_, MsgVideo, true)) {
                    log(L"cannot play " + video + L" as ASCII");
                    video_.reset();
                } else {
                    video_->setMuted(true);
                    video_->loop(true);
                    videoPath_ = video;
                }
            }
            if (video_) {
                if (!anyShown) video_->pause(); // nothing of the desktop to see: the video waits
                else if (!video_->playing()) video_->play();
                auto first = live_.empty() ? nullptr : live_.begin()->second.get();
                int width = 0, height = 0;
                if (first && first->scene.columns && video_->frame(videoPixels_, width, height, first->scene.columns, first->scene.rows))
                    for (auto& entry : live_) entry.second->scene.setFrame(videoPixels_, width, height, entry.second->ownColours);
            }
        }
        for (auto& w : wins_) {
            if (!covered(w.monitor)) paintWindow(w.hwnd);
        }
    }
    ID2D1Bitmap* bitmapFor(ID2D1RenderTarget* target, Win& win, std::map<int, ID2D1Bitmap*>& cache, int id) {
        auto found = cache.find(id);
        if (found != cache.end()) return found->second;
        if (id < 0 || id >= (int)ids_.size() || !target) return nullptr;
        auto image = images_.find(ids_[id]);
        if (image == images_.end()) return nullptr;
        auto pixels = image->second->bySize.find(sizeKey(win.size));
        if (pixels == image->second->bySize.end()) return nullptr;
        ID2D1Bitmap* bitmap = nullptr;
        target->CreateBitmap(D2D1::SizeU(pixels->second.size.w, pixels->second.size.h), pixels->second.data.data(),
                                 (UINT32)pixels->second.size.w * 4,
                                 D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)), &bitmap);
        cache[id] = bitmap;
        return bitmap;
    }
    // Black background, the back picture, the front picture at its fade amount.
    void drawLayers(ID2D1RenderTarget* target, Win& win, std::map<int, ID2D1Bitmap*>& cache, Live* live = nullptr) {
        target->Clear(D2D1::ColorF(0, 0, 0));
        auto draw = [&](int id, float opacity) {
            auto bitmap = bitmapFor(target, win, cache, id);
            if (!bitmap) return;
            auto size = bitmap->GetPixelSize();
            auto p = place({(int)size.width, (int)size.height}, win.size, cfg_.fit);
            target->DrawBitmap(bitmap, D2D1::RectF(p.x, p.y, p.x + p.w, p.y + p.h), opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        };
        if (fade_.back >= 0) draw(fade_.back, 1.f);
        if (fade_.front >= 0) draw(fade_.front, fade_.frontDraw());
        if (live) { // the live characters over their still background, faded with it
            live->scene.cells(lit_);
            live->painter.draw(live->scene, lit_, fade_.frontDraw());
        }
    }
    // The live scene of this window for the key in front, built or rebuilt when the key or the size changed; null when the
    // front picture is not live or the device cannot draw sprite batches.
    Live* liveFor(Win& win) {
        auto key = liveKey();
        if (!key) {
            live_.erase(win.hwnd);
            return nullptr;
        }
        auto& slot = live_[win.hwnd];
        if (!slot) slot = std::make_unique<Live>();
        if (slot->key != *key || slot->size.w != win.size.w || slot->size.h != win.size.h) {
            wallart::Colors colors;
            std::wstring video;
            if (!liveart::parseVideoKey(*key, video, colors, slot->ownColours)) return nullptr;
            slot->scene.reset(colors, win.size.w, win.size.h);
            slot->key = *key;
            slot->size = win.size;
        }
        return slot->painter.prepare(device_.dc, device_.write, slot->scene.cellWidth, slot->scene.cellHeight) ? slot.get() : nullptr;
    }
    // The middle pixel of the first monitor as the layers compose it now (back picture, front picture at its fade amount);
    // CLR_INVALID when nothing is drawn. Lets tests check what is shown without a screen capture.
    COLORREF sampleCenter() {
        if (wins_.empty() || (fade_.back < 0 && fade_.front < 0)) return CLR_INVALID;
        auto centre = [&](int id, int& r, int& g, int& b) {
            if (id < 0 || id >= (int)ids_.size()) return false;
            auto image = images_.find(ids_[id]);
            if (image == images_.end()) return false;
            auto pixels = image->second->bySize.find(sizeKey(wins_[0].size));
            if (pixels == image->second->bySize.end()) return false;
            size_t at = ((size_t)(pixels->second.size.h / 2) * pixels->second.size.w + pixels->second.size.w / 2) * 4;
            b = pixels->second.data[at];
            g = pixels->second.data[at + 1];
            r = pixels->second.data[at + 2];
            return true;
        };
        int fr = 0, fg = 0, fb = 0, br = 0, bg = 0, bb = 0;
        bool front = centre(fade_.front, fr, fg, fb), back = centre(fade_.back, br, bg, bb);
        if (!front && !back) return CLR_INVALID;
        if (!back) return RGB(fr, fg, fb);
        if (!front) return RGB(br, bg, bb);
        float t = fade_.frontDraw();
        return RGB((int)lroundf(br + (fr - br) * t), (int)lroundf(bg + (fg - bg) * t), (int)lroundf(bb + (fb - bb) * t));
    }
    // WM_PRINT / PrintWindow: the same picture into the caller's DC (screenshots, tests; works without a composed desktop).
    void printWindow(HWND hwnd, HDC dc) {
        auto it = std::find_if(wins_.begin(), wins_.end(), [&](const Win& w) { return w.hwnd == hwnd; });
        if (it == wins_.end() || !factory_) return;
        ID2D1DCRenderTarget* target = nullptr;
        auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.f, 96.f,
                                                  D2D1_RENDER_TARGET_USAGE_GDI_COMPATIBLE);
        RECT r{0, 0, it->size.w, it->size.h};
        HRESULT created = factory_->CreateDCRenderTarget(&props, &target), bound = SUCCEEDED(created) ? target->BindDC(dc, &r) : created;
        if (FAILED(bound)) {
            log(L"print: cannot bind the device context (0x" + std::to_wstring((unsigned)bound) + L", bitmap object type " +
                std::to_wstring(GetObjectType(GetCurrentObject(dc, OBJ_BITMAP))) + L", dc type " + std::to_wstring(GetObjectType(dc)) + L", bits " + std::to_wstring(GetDeviceCaps(dc, BITSPIXEL)) + L", rect " + std::to_wstring(r.right) + L"x" + std::to_wstring(r.bottom) + L")");
            render::release(target);
            return;
        }
        std::map<int, ID2D1Bitmap*> cache;
        target->BeginDraw();
        drawLayers(target, *it, cache);
        HRESULT drawn = target->EndDraw();
        if (FAILED(drawn)) log(L"print: EndDraw failed " + std::to_wstring((unsigned)drawn));
        for (auto& b : cache) render::release(b.second);
        render::release(target);
    }
    void paintWindow(HWND hwnd) {
        auto it = std::find_if(wins_.begin(), wins_.end(), [&](const Win& w) { return w.hwnd == hwnd; });
        if (it == wins_.end()) return;
        Win& win = *it;
        float coverage = fade_.coverage();
        bool show = coverage > 0.f && !hidden();
        if (!show) {
            if (IsWindowVisible(win.hwnd)) ShowWindow(win.hwnd, SW_HIDE);
            return;
        }
        if (layeredOk_) {
            if (fabsf(win.alpha - coverage) > .002f) {
                SetLayeredWindowAttributes(win.hwnd, 0, (BYTE)lroundf(coverage * 255.f), LWA_ALPHA);
                win.alpha = coverage;
            }
        } else if (coverage < .5f) {
            if (IsWindowVisible(win.hwnd)) ShowWindow(win.hwnd, SW_HIDE);
            return;
        }
        if (!IsWindowVisible(win.hwnd)) ShowWindow(win.hwnd, SW_SHOWNA);
        if (!device_.ready()) return;
        if (!win.chain) {
            DXGI_SWAP_CHAIN_DESC1 desc{};
            desc.Width = (UINT)win.size.w;
            desc.Height = (UINT)win.size.h;
            desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            desc.BufferCount = 2;
            desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
            HRESULT created = device_.factory->CreateSwapChainForHwnd(device_.d3d, win.hwnd, &desc, nullptr, nullptr, &win.chain);
            if (FAILED(created)) {
                if (!failureLogged_) log(L"cannot create the swap chain (0x" + std::to_wstring((unsigned)created) + L")");
                failureLogged_ = true;
                return;
            }
        }
        IDXGISurface* buffer = nullptr;
        ID2D1Bitmap1* target = nullptr;
        auto props = D2D1::BitmapProperties1((D2D1_BITMAP_OPTIONS)(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW),
                                             D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
        HRESULT hr = win.chain->GetBuffer(0, __uuidof(IDXGISurface), (void**)&buffer);
        if (SUCCEEDED(hr)) hr = device_.dc->CreateBitmapFromDxgiSurface(buffer, &props, &target);
        render::release(buffer);
        if (FAILED(hr)) {
            render::release(target);
            if (render::deviceGone(hr) || device_.removed()) dropDevice();
            return;
        }
        auto live = liveFor(win); // builds its atlas before this frame's BeginDraw
        device_.dc->SetTarget(target);
        render::release(target);
        device_.dc->BeginDraw();
        drawLayers(device_.dc, win, win.bitmaps, live);
        hr = device_.dc->EndDraw();
        device_.dc->SetTarget(nullptr);
        if (!render::deviceGone(hr)) hr = win.chain->Present(0, 0);
        if (render::deviceGone(hr)) dropDevice();
    }
    // The GPU device went away: everything built on it is rebuilt at the next frame.
    void dropDevice() {
        for (auto& entry : live_) entry.second->painter.release();
        for (auto& w : wins_) {
            for (auto& b : w.bitmaps) render::release(b.second);
            w.bitmaps.clear();
            render::release(w.chain);
        }
        device_.lost();
    }
    // Every two seconds: the desktop host or a monitor changed (Explorer restarted, display plugged), Wallpaper Engine started.
    void pauseNow(bool on) {
        if (on) {
            if (video_) video_->pause();
            liveTimer(false);
            dropDevice();
            if (timerOn_) {
                KillTimer(control_, FrameTimer);
                timerOn_ = false;
            }
            return;
        }
        keep(); // the desktop may have changed meanwhile
        if (cfg_.any() && !wins_.empty()) kick();
    }
    void keep() {
        if (!cfg_.any() || paused_) return;
        bool live = liveWallpaperRunning();
        bool alive = parent_ && IsWindow(parent_) && !wins_.empty() &&
                     std::all_of(wins_.begin(), wins_.end(), [](const Win& w) { return IsWindow(w.hwnd) != FALSE; });
        HWND current = alive ? parent_ : desktopHost(false);
        if (!alive || signatureNow(current) != signature_) {
            if (current && buildWindows(false)) {
                images_.clear();
                ids_.clear();
                lru_.clear();
                fade_ = Fade();
                shownPath_.clear();
                wanted_.clear();
                applySpace();
            }
        }
        if (live != liveRunning_) {
            liveRunning_ = live;
            log(live ? L"A live-wallpaper program is running" : L"The live-wallpaper program ended");
            for (auto& w : wins_) SetWindowPos(w.hwnd, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            kick();
        }
    }

    // ---- decoding thread ---------------------------------------------------------------------------------------
    std::mutex jobLock_;
    std::condition_variable jobWake_;
    std::deque<Job> jobs_;
    bool quitDecode_ = false;
    void decodeLoop() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        IWICImagingFactory* factory = nullptr;
        CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
        for (;;) {
            Job job;
            {
                std::unique_lock<std::mutex> guard(jobLock_);
                jobWake_.wait(guard, [&] { return quitDecode_ || !jobs_.empty(); });
                if (quitDecode_) break;
                job = std::move(jobs_.back()); // the newest request first: the user is looking at that workspace
                jobs_.pop_back();
            }
            auto result = new Decoded{job.path, job.fit, nullptr};
            if (factory) {
                auto image = std::make_shared<Image>();
                bool ok = true;
                for (auto& monitor : job.monitors) {
                    Pixels pixels;
                    if (!decode(factory, job.path, monitor, job.fit, pixels)) {
                        ok = false;
                        break;
                    }
                    image->bySize[sizeKey(monitor)] = std::move(pixels);
                    (void)0;
                }
                if (ok) result->image = image;
            }
            if (quitDecode_ || !control_ || !PostMessageW(control_, MsgDecoded, 0, (LPARAM)result)) delete result;
        }
        render::release(factory);
        CoUninitialize();
    }
    // `bySize` is keyed by the monitor size the picture was shrunk for.
    bool decode(IWICImagingFactory* factory, const std::wstring& path, Size monitor, Fit fit, Pixels& out) {
        wallart::Request art;
        std::wstring video;
        bool ownColours = false;
        if (liveart::parseVideoKey(path, video, art.colors, ownColours)) { // the still part of a video: the plain background
            art.width = monitor.w;
            art.height = monitor.h;
            std::vector<std::uint32_t> pixels;
            if (quitDecode_ || !wallart::render(art, pixels)) return false;
            out.size = monitor;
            out.data.resize(pixels.size() * 4);
            memcpy(out.data.data(), pixels.data(), out.data.size());
            return true;
        }
        IWICBitmapDecoder* decoder = nullptr;
        IWICBitmapFrameDecode* frame = nullptr;
        IWICBitmapScaler* scaler = nullptr;
        IWICFormatConverter* converter = nullptr;
        bool ok = false;
        UINT w = 0, h = 0;
        if (SUCCEEDED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) &&
            SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(frame->GetSize(&w, &h)) && w && h && (unsigned long long)w * h <= 400000000ull) {
            Size target = decodeSize({(int)w, (int)h}, monitor, fit);
            IWICBitmapSource* source = frame;
            if (target.w != (int)w || target.h != (int)h) {
                if (SUCCEEDED(factory->CreateBitmapScaler(&scaler)) &&
                    SUCCEEDED(scaler->Initialize(frame, (UINT)target.w, (UINT)target.h, WICBitmapInterpolationModeFant)))
                    source = scaler;
                else
                    target = {(int)w, (int)h};
            }
            if (!quitDecode_ && SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
                SUCCEEDED(converter->Initialize(source, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
                out.size = target;
                out.data.resize((size_t)target.w * target.h * 4);
                ok = SUCCEEDED(converter->CopyPixels(nullptr, (UINT)target.w * 4, (UINT)out.data.size(), out.data.data()));
            }
        }
        render::release(converter);
        render::release(scaler);
        render::release(frame);
        render::release(decoder);
        return ok;
    }
};
} // namespace wallpaper
