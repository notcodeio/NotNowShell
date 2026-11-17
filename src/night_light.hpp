#pragma once
// Night light. Two ways to warm the picture, both kept alive by one small hidden helper
// (`NotNowQuick.exe --night-hold`, message window `NotNow.NightLight`, one per user):
//   - per monitor: the display's gamma ramp (SetDeviceGammaRamp on a DC of that display). Each monitor has its own switch and
//     warmth (`[night] <device instance>=on,kelvin`), nothing of the monitor's own settings is touched and the change is a
//     glide, not a jump. Checked by eye on the owner's two monitors, one at a time (12.11.2026; the same call "changed nothing"
//     on 22.10.2026, when HDR was on). Windows refuses a ramp below half of the straight one: nightMultipliers stops at 0.5.
//   - the whole desktop: a Magnification colour matrix (MagSetFullscreenColorEffect), applied by the compositor to every
//     monitor. It is the fallback for a monitor whose ramp is refused or which has HDR on (the ramp is ignored there), for the
//     old global switch (`[quick] nightLight` before `[night] started=1`), and it carries the colour filter (grey, invert).
// `apply()` starts the helper or tells the running one to read the settings again; the helper ends by itself when nothing is
// wanted. The matrix lives exactly as long as the process that set it; a ramp stays, so the helper sets the straight ramp
// back when it ends and leaves a marker file while a ramp is its own: after a crash the next `apply()` cleans up.
#include "quick_model.hpp"
#include "motion.hpp"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>
namespace nightlight {
constexpr const wchar_t* HelperClass = L"NotNow.NightLight";
constexpr const wchar_t* WholeProperty = L"NotNow.NightWhole"; // on the helper window: the whole-desktop light is on
// On the helper window: this helper reads night-config.txt (the latest asker's settings). A helper without it is an older
// build that keeps the settings file it was started with (a test copy's temp ini): apply() replaces it.
constexpr const wchar_t* ObeysProperty = L"NotNow.NightObeys";
constexpr UINT ReloadMessage = WM_APP + 1;
struct ColorEffect {
    float transform[5][5];
};
using InitializeFunction = BOOL(WINAPI*)();
using EffectFunction = BOOL(WINAPI*)(const ColorEffect*);
// The one matrix of the screen: the colour filter (grey, invert) first, the warmth of the night light over it
// (quick::colorMatrix, covered by the unit tests). Night light off and no filter = the identity.
inline ColorEffect matrix(bool night, int kelvin, int filter = quick::FilterNone) {
    quick::Matrix product = quick::colorMatrix(night, kelvin, filter);
    ColorEffect effect{};
    for (int i = 0; i < 5; ++i)
        for (int j = 0; j < 5; ++j) effect.transform[i][j] = product.m[i][j];
    return effect;
}
// ---- Settings -------------------------------------------------------------------------------------------------------------
// A line of [night] that is a monitor's own switch: "<key>=1,3400". The other keys of the section carry a suffix
// (".orig", ".user", ".noGains", ".follows": the retired DDC/CI warming) or are plain flags ("started").
inline bool monitorLine(const std::wstring& line, std::wstring& key, quick::screens::NightSetting& setting) {
    auto eq = line.find(L'=');
    if (eq == std::wstring::npos || eq == 0) return false;
    key = line.substr(0, eq);
    for (auto suffix : {L".orig", L".user", L".noGains", L".follows"}) {
        size_t n = wcslen(suffix);
        if (key.size() >= n && !key.compare(key.size() - n, n, suffix)) return false;
    }
    auto value = line.substr(eq + 1);
    if (value.size() < 3 || (value[0] != L'0' && value[0] != L'1') || value[1] != L',') return false;
    setting = quick::screens::parseNight(value, {});
    return true;
}
// What the settings ask for. `night`: the old global switch ([quick] nightLight, until the Display page has taken over with
// [night] started=1); `screens`: some monitor has its own light on.
struct Wanted {
    bool night = false, screens = false;
    int kelvin = 3400, filter = quick::FilterNone;
    bool any() const { return night || screens || filter != quick::FilterNone; }
};
inline Wanted wanted(const wchar_t* config) {
    Wanted w;
    bool started = GetPrivateProfileIntW(L"night", L"started", 0, config) != 0;
    w.night = !started && GetPrivateProfileIntW(L"quick", L"nightLight", 0, config) != 0;
    w.kelvin = std::clamp((int)GetPrivateProfileIntW(L"quick", L"nightTemperature", 3400, config), 2000, 6000);
    wchar_t name[32]{};
    GetPrivateProfileStringW(L"quick", L"colorFilter", L"none", name, 32, config);
    w.filter = quick::filterOf(name);
    if (started) {
        std::vector<wchar_t> section(16384);
        DWORD size = GetPrivateProfileSectionW(L"night", section.data(), (DWORD)section.size(), config);
        for (size_t p = 0; p < size && section[p];) {
            std::wstring line = section.data() + p, key;
            p += line.size() + 1;
            quick::screens::NightSetting setting;
            if (monitorLine(line, key, setting) && setting.on) w.screens = true;
        }
    }
    return w;
}
// ---- Monitors ---------------------------------------------------------------------------------------------------------------
struct Screen {
    std::wstring device, key; // "\\.\DISPLAY2", and its [night] key
    quick::screens::NightSetting night;
    bool hdr = false; // HDR (advanced colour) is on: Windows ignores the gamma ramp there
};
// Every active display with its [night] setting. A duplicated screen is listed once.
inline std::vector<Screen> screensOf(const wchar_t* config) {
    std::vector<Screen> out;
    bool started = GetPrivateProfileIntW(L"night", L"started", 0, config) != 0;
    UINT32 pathCount = 0, modeCount = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS) return out;
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr) != ERROR_SUCCESS) return out;
    for (UINT32 i = 0; i < pathCount; ++i) {
        auto& p = paths[i];
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
        source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        source.header.size = sizeof(source);
        source.header.adapterId = p.sourceInfo.adapterId;
        source.header.id = p.sourceInfo.id;
        DISPLAYCONFIG_TARGET_DEVICE_NAME target{};
        target.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        target.header.size = sizeof(target);
        target.header.adapterId = p.targetInfo.adapterId;
        target.header.id = p.targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS || DisplayConfigGetDeviceInfo(&target.header) != ERROR_SUCCESS) continue;
        Screen s;
        s.device = source.viewGdiDeviceName;
        if (std::any_of(out.begin(), out.end(), [&](const Screen& o) { return o.device == s.device; })) continue;
        s.key = quick::screens::nightKey(target.monitorDevicePath);
        // DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO (type 9): bit 1 of the value = advanced colour is on.
        struct {
            DISPLAYCONFIG_DEVICE_INFO_HEADER header;
            UINT32 value;
            UINT32 colorEncoding, bitsPerColorChannel;
        } colour{};
        colour.header.type = (DISPLAYCONFIG_DEVICE_INFO_TYPE)9;
        colour.header.size = sizeof(colour);
        colour.header.adapterId = p.targetInfo.adapterId;
        colour.header.id = p.targetInfo.id;
        s.hdr = DisplayConfigGetDeviceInfo(&colour.header) == ERROR_SUCCESS && (colour.value & 2) != 0;
        if (started && !s.key.empty()) {
            wchar_t text[64]{};
            GetPrivateProfileStringW(L"night", s.key.c_str(), L"", text, 64, config);
            s.night = quick::screens::parseNight(text, {});
        }
        out.push_back(s);
    }
    return out;
}
// The gamma ramp of one display: the straight ramp with each channel scaled (1,1,1 = untouched).
inline void fillRamp(WORD ramp[3][256], const float scale[3]) {
    for (int c = 0; c < 3; ++c)
        for (int i = 0; i < 256; ++i) ramp[c][i] = (WORD)std::clamp((int)std::lround(i * 257.0 * scale[c]), 0, 65535);
}
inline bool setRamp(const std::wstring& device, const float scale[3]) {
    HDC dc = CreateDCW(device.c_str(), device.c_str(), nullptr, nullptr);
    if (!dc) return false;
    WORD ramp[3][256];
    fillRamp(ramp, scale);
    bool ok = SetDeviceGammaRamp(dc, ramp) != FALSE;
    DeleteDC(dc);
    return ok;
}
// Is the ramp of the display still the one we set? (A new mode, sleep, the secure desktop or a game can put the straight one back.)
inline bool rampIs(const std::wstring& device, const float scale[3]) {
    HDC dc = CreateDCW(device.c_str(), device.c_str(), nullptr, nullptr);
    if (!dc) return true; // the display is gone: nothing to put back
    WORD now[3][256], want[3][256];
    bool read = GetDeviceGammaRamp(dc, now) != FALSE;
    DeleteDC(dc);
    if (!read) return true;
    fillRamp(want, scale);
    for (int c = 0; c < 3; ++c)
        for (int i : {64, 128, 255})
            if (std::abs((int)now[c][i] - (int)want[c][i]) > 600) return false;
    return true;
}
// While a ramp is ours this file exists: a helper that was killed could not set the straight ramp back.
inline std::wstring markerPath() {
    wchar_t base[MAX_PATH]{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    return std::wstring(base) + L"\\NotNow\\night-ramp.held";
}
inline bool markerSet() { return GetFileAttributesW(markerPath().c_str()) != INVALID_FILE_ATTRIBUTES; }
inline void mark(bool held) {
    auto path = markerPath();
    if (!held) {
        DeleteFileW(path.c_str());
        return;
    }
    CreateDirectoryW(path.substr(0, path.find_last_of(L'\\')).c_str(), nullptr);
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
}
// The helper is one per user, but every NotNow that asks for a light has its own settings file (the owner's, a test copy, a
// second core). The asker writes its file's path here before it wakes the helper, and the helper reads the settings from that
// file: the latest asker is obeyed. (A helper that kept the file it was started with ignored the owner's switch off while a
// test instance's copy still said on.)
inline std::wstring configNotePath() {
    auto path = markerPath();
    return path.substr(0, path.find_last_of(L'\\')) + L"\\night-config.txt";
}
inline void noteConfig(const wchar_t* config) {
    auto path = configNotePath();
    CreateDirectoryW(path.substr(0, path.find_last_of(L'\\')).c_str(), nullptr);
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(file, config, (DWORD)(wcslen(config) * sizeof(wchar_t)), &written, nullptr);
    CloseHandle(file);
}
inline std::wstring notedConfig() {
    HANDLE file = CreateFileW(configNotePath().c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return L"";
    wchar_t text[2048]{};
    DWORD got = 0;
    ReadFile(file, text, sizeof(text) - sizeof(wchar_t), &got, nullptr);
    CloseHandle(file);
    return text;
}
inline HWND helper() { return FindWindowExW(HWND_MESSAGE, nullptr, HelperClass, nullptr); }
// The whole-desktop light is on (a monitor could not be warmed by itself): the Display page says so in that monitor's row.
inline bool wholeDesktop() {
    HWND running = helper();
    return running && GetPropW(running, WholeProperty) != nullptr;
}
inline std::wstring pathOfThisModule() {
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&matrix,
                       &module);
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(module, path, MAX_PATH);
    std::wstring directory = path;
    auto cut = directory.find_last_of(L"\\/");
    return cut == std::wstring::npos ? L"" : directory.substr(0, cut);
}
// Starts the helper, or wakes the running one, or lets it end. `on`: a night light or a colour filter is wanted (the helper
// lives while any is on). Returns false only when the helper could not be started.
inline bool apply(const wchar_t* config, bool on) {
    noteConfig(config);
    HWND running = helper();
    if (running && !GetPropW(running, ObeysProperty)) { // an older helper (a test build) that would ignore this asker: it goes
        DWORD pid = 0;
        GetWindowThreadProcessId(running, &pid);
        if (HANDLE old = pid ? OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid) : nullptr) {
            TerminateProcess(old, 0); // its ramps stay; the marker it left makes the new helper straighten them first
            WaitForSingleObject(old, 2000);
            CloseHandle(old);
        }
        running = helper();
    }
    if (running) { // it reads the settings itself and glides out when nothing is wanted any more
        PostMessageW(running, ReloadMessage, 0, 0);
        return true;
    }
    if (!on && !markerSet()) return true; // nothing to do, and no ramp left behind by a helper that was killed
    auto directory = pathOfThisModule();
    auto exe = directory + L"\\NotNowQuick.exe";
    auto line = L"\"" + exe + L"\" --night-hold --config \"" + config + L"\"";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, directory.c_str(), &si, &pi))
        return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}
// ---- The helper process ----------------------------------------------------------------------------------------------------
struct Hold {
    HMODULE library = nullptr;
    InitializeFunction initialize = nullptr, finish = nullptr;
    EffectFunction set = nullptr;
    std::wstring config;
    HANDLE parent = nullptr;
    DWORD parentPid = 0;
    // The helper belongs to the running core: it follows the core that exists now and ends with the last one. No core at all
    // (a standalone flyout, tests) = it runs until it is told to close.
    void follow() {
        HWND controller = FindWindowW(L"NotNow.Controller", nullptr);
        DWORD pid = 0;
        if (controller) GetWindowThreadProcessId(controller, &pid);
        if (!pid || pid == parentPid) return;
        if (parent) CloseHandle(parent);
        parent = OpenProcess(SYNCHRONIZE, FALSE, pid);
        parentPid = parent ? pid : 0;
    }
    bool orphaned() {
        if (!parent || WaitForSingleObject(parent, 0) != WAIT_OBJECT_0) return false;
        CloseHandle(parent);
        parent = nullptr;
        parentPid = 0;
        follow(); // a restarted core
        return !parent;
    }
    // The colours never jump (owner, 12.11.2026: "smooth and fast"): the matrix and every ramp on screen glide to the wanted
    // ones in FadeMs, from wherever they are now (switching on or off, a new warmth while the slider is dragged, a filter).
    // With nothing wanted they glide to the plain picture and the helper ends there. "Show animations in Windows" off: the new
    // colours are simply there.
    double FadeMs = 280.0; // scaled by [appearance] motionSpeed when a fade starts
    static constexpr UINT_PTR FadeTimer = 2;
    struct Ramp {
        std::wstring device;
        float shown[3]{1, 1, 1}, from[3]{1, 1, 1}, to[3]{1, 1, 1};
        bool refused = false; // Windows would not take a ramp for this display: the whole-desktop light warms it instead
        static bool plain(const float* v) { return v[0] >= .999f && v[1] >= .999f && v[2] >= .999f; }
    };
    std::vector<Ramp> ramps;
    ColorEffect shown = matrix(false, 6500), from = shown, target = shown;
    double fadeStart = 0;
    bool fading = false, leaving = false, held = false;
    static double nowMs() {
        LARGE_INTEGER count, frequency;
        QueryPerformanceCounter(&count);
        QueryPerformanceFrequency(&frequency);
        return count.QuadPart * 1000.0 / frequency.QuadPart;
    }
    static bool reduced() {
        BOOL animations = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0);
        return !animations;
    }
    static bool same(const ColorEffect& a, const ColorEffect& b) {
        for (int i = 0; i < 5; ++i)
            for (int j = 0; j < 5; ++j)
                if (std::fabs(a.transform[i][j] - b.transform[i][j]) > .0005f) return false;
        return true;
    }
    Ramp& rampOf(const std::wstring& device) {
        for (auto& r : ramps)
            if (r.device == device) return r;
        ramps.push_back({});
        ramps.back().device = device;
        return ramps.back();
    }
    // Without the Magnification API there is no matrix to show (the ramps still work).
    void show(const ColorEffect& effect) {
        if (same(effect, shown)) return;
        shown = effect;
        if (set) set(&effect);
    }
    // Puts the mix at `k` (0 = where the glide started, 1 = the wanted colours) on screen. False when a ramp was refused.
    bool put(float k) {
        ColorEffect mixed{};
        for (int i = 0; i < 5; ++i)
            for (int j = 0; j < 5; ++j) mixed.transform[i][j] = from.transform[i][j] + (target.transform[i][j] - from.transform[i][j]) * k;
        show(k >= 1.f ? target : mixed);
        bool taken = true;
        for (auto& r : ramps) {
            float next[3];
            bool moved = false;
            for (int c = 0; c < 3; ++c) {
                next[c] = k >= 1.f ? r.to[c] : r.from[c] + (r.to[c] - r.from[c]) * k;
                moved = moved || (k >= 1.f ? next[c] != r.shown[c] : std::fabs(next[c] - r.shown[c]) > .0005f); // the last step lands exactly
            }
            if (!moved) continue;
            if (setRamp(r.device, next)) {
                for (int c = 0; c < 3; ++c) r.shown[c] = next[c];
            } else if (!Ramp::plain(r.to)) {
                r.refused = true;
                taken = false;
            }
        }
        return taken;
    }
    // Reads the settings and starts the glide to them. With nothing wanted the helper ends when the picture is plain again.
    void read(HWND window) {
        auto noted = notedConfig(); // the settings of whoever asked last
        if (!noted.empty()) config = noted;
        Wanted w = wanted(config.c_str());
        auto screens = screensOf(config.c_str());
        // Displays that are gone are forgotten; a new one starts from the straight ramp.
        ramps.erase(std::remove_if(ramps.begin(), ramps.end(),
                                   [&](const Ramp& r) {
                                       return std::none_of(screens.begin(), screens.end(), [&](const Screen& s) { return s.device == r.device; });
                                   }),
                    ramps.end());
        // One monitor that cannot be warmed by its ramp makes the light a whole-desktop one, at that monitor's warmth; the
        // ramps then stay straight so nothing is warmed twice.
        bool whole = w.night;
        int kelvin = w.kelvin;
        for (auto& s : screens)
            if (s.night.on && (s.hdr || rampOf(s.device).refused)) {
                whole = true;
                kelvin = s.night.kelvin;
            }
        if (whole && !set) whole = false; // no Magnification API: nothing to fall back to
        bool own = false;
        for (auto& s : screens) {
            auto& r = rampOf(s.device);
            float scale[3]{1, 1, 1};
            if (s.night.on && !whole && !s.hdr && !r.refused) quick::nightMultipliers(s.night.kelvin, scale[0], scale[1], scale[2]);
            for (int c = 0; c < 3; ++c) r.from[c] = r.shown[c], r.to[c] = scale[c];
            own = own || !Ramp::plain(r.to);
        }
        from = shown;
        target = matrix(whole, kelvin, w.filter);
        leaving = !own && !whole && w.filter == quick::FilterNone;
        if (whole) SetPropW(window, WholeProperty, (HANDLE)1);
        else RemovePropW(window, WholeProperty);
        if (own && !held) mark(held = true);
        {
            wchar_t speed[16]{};
            GetPrivateProfileStringW(L"appearance", L"motionSpeed", L"normal", speed, 16, config.c_str());
            FadeMs = 280.0 * motion::speedFactor(speed);
        }
        fadeStart = nowMs();
        if (reduced()) fadeStart -= FadeMs; // the first step is the last
        fading = true;
        SetTimer(window, FadeTimer, 10, nullptr);
        step(window);
    }
    void step(HWND window) {
        if (!fading) return;
        float t = (float)std::clamp((nowMs() - fadeStart) / FadeMs, 0.0, 1.0);
        if (!put(t * t * (3.f - 2.f * t))) { // ease in and out; a refused ramp: decide again (the whole-desktop light takes over)
            read(window);
            return;
        }
        if (t < 1.f) return;
        fading = false;
        KillTimer(window, FadeTimer);
        if (leaving) DestroyWindow(window);
    }
    // Every two seconds: a ramp Windows put back (new mode, sleep, the secure desktop) is set again, a display that came or
    // went is taken into account.
    void watch(HWND window) {
        if (fading) return;
        auto screens = screensOf(config.c_str());
        bool changed = screens.size() != ramps.size();
        for (auto& s : screens)
            changed = changed || std::none_of(ramps.begin(), ramps.end(), [&](const Ramp& r) { return r.device == s.device; });
        if (changed) {
            read(window);
            return;
        }
        for (auto& r : ramps)
            if (!Ramp::plain(r.shown) && !rampIs(r.device, r.shown)) setRamp(r.device, r.shown);
        if (set && !same(shown, matrix(false, 6500))) set(&shown); // a new mode drops the matrix too
    }
    // The helper ends: every display gets the straight ramp back.
    void release() {
        const float plain[3]{1, 1, 1};
        for (auto& r : ramps)
            if (!Ramp::plain(r.shown)) setRamp(r.device, plain);
        ramps.clear();
        if (held) mark(held = false);
    }
};
inline Hold* hold = nullptr;
inline LRESULT CALLBACK holdProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    switch (m) {
        case ReloadMessage:
        case WM_CLOSE: // the helper reads what is wanted itself; with nothing wanted it glides out and ends
            if (hold) hold->read(w);
            else DestroyWindow(w);
            return 0;
        case WM_TIMER:
            if (a == Hold::FadeTimer) {
                if (hold) hold->step(w);
                return 0;
            }
            if (hold && hold->orphaned()) DestroyWindow(w);
            else if (hold) hold->watch(w);
            return 0;
        case WM_DESTROY:
            RemovePropW(w, ObeysProperty);
            RemovePropW(w, WholeProperty);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
// Runs until no light and no filter is wanted. Exit code 0 = ran, 1 = nothing to do or no window.
inline int runHold(const wchar_t* config) {
    if (helper()) return 0; // one helper per user
    noteConfig(config);     // started by hand with a file: that file is the one to obey
    if (!wanted(config).any()) { // started only to clean up after a helper that was killed with a ramp set
        if (markerSet()) {
            const float plain[3]{1, 1, 1};
            for (auto& s : screensOf(config)) setRamp(s.device, plain);
            mark(false);
        }
        return 1;
    }
    if (markerSet()) { // a helper that was killed left its ramps (a monitor whose switch is off now would stay warm): straight first
        const float plain[3]{1, 1, 1};
        for (auto& s : screensOf(config)) setRamp(s.device, plain);
        mark(false);
    }
    Hold state;
    state.config = config;
    state.library = LoadLibraryExW(L"Magnification.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (state.library) {
        state.initialize = (InitializeFunction)GetProcAddress(state.library, "MagInitialize");
        state.finish = (InitializeFunction)GetProcAddress(state.library, "MagUninitialize");
        state.set = (EffectFunction)GetProcAddress(state.library, "MagSetFullscreenColorEffect");
        if (!state.initialize || !state.finish || !state.set || !state.initialize()) state.set = nullptr, state.finish = nullptr;
    }
    hold = &state;
    WNDCLASSW wc{};
    wc.lpfnWndProc = holdProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = HelperClass;
    RegisterClassW(&wc);
    HWND window = CreateWindowExW(0, HelperClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    if (window) SetPropW(window, ObeysProperty, (HANDLE)1); // at once: an asker must never take a new helper for an old one
    int result = window ? 0 : 1;
    state.follow();
    if (window) {
        state.read(window);
        SetTimer(window, 1, 2000, nullptr);
        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);
    }
    hold = nullptr;
    state.release();
    if (state.parent) CloseHandle(state.parent);
    if (state.set) {
        ColorEffect identity = matrix(false, 6500); // identity, then the API lets go of the screen
        state.set(&identity);
    }
    if (state.finish) state.finish();
    return result;
}
} // namespace nightlight
