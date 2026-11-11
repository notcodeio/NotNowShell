#pragma once
// Night light by the Magnification API (MagSetFullscreenColorEffect): a colour matrix applied by the compositor to every
// monitor. The old gamma ramp (SetDeviceGammaRamp) was accepted and read back by the NVIDIA driver on the owner's PC but changed
// nothing on screen. The effect lives exactly as long as the process that set it, so a small hidden helper
// (`NotNowQuick.exe --night-hold`, message window `NotNow.NightLight`, one per user) keeps it: `apply()` starts the helper
// or tells the running one to read the settings again, and closes it when the light goes off. Ending the helper (or its crash)
// gives the colours back by itself. The colour filter of the Display page (grey, invert) rides on the same matrix and the same
// helper: it lives while the night light or a filter is on.
#include "quick_model.hpp"
#include <algorithm>
#include <string>
namespace nightlight {
constexpr const wchar_t* HelperClass = L"NotNow.NightLight";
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
// What the settings ask for: [quick] nightLight, nightTemperature and colorFilter.
struct Wanted {
    bool night = false;
    int kelvin = 3400, filter = quick::FilterNone;
    bool any() const { return night || filter != quick::FilterNone; }
};
inline Wanted wanted(const wchar_t* config) {
    Wanted w;
    w.night = GetPrivateProfileIntW(L"quick", L"nightLight", 0, config) != 0;
    w.kelvin = std::clamp((int)GetPrivateProfileIntW(L"quick", L"nightTemperature", 3400, config), 2000, 6000);
    wchar_t name[32]{};
    GetPrivateProfileStringW(L"quick", L"colorFilter", L"none", name, 32, config);
    w.filter = quick::filterOf(name);
    return w;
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
// Starts the helper, or wakes the running one, or closes it. `on`: the night light or a colour filter is wanted (the helper
// lives while either is on). Returns false only when the helper could not be started.
inline bool apply(const wchar_t* config, bool on) {
    HWND running = FindWindowExW(HWND_MESSAGE, nullptr, HelperClass, nullptr);
    if (!on) {
        if (running) PostMessageW(running, WM_CLOSE, 0, 0);
        return true;
    }
    if (running) {
        PostMessageW(running, ReloadMessage, 0, 0);
        return true;
    }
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
    bool read() {
        Wanted w = wanted(config.c_str());
        if (!w.any() || !set) return false;
        ColorEffect effect = matrix(w.night, w.kelvin, w.filter);
        return set(&effect) != 0;
    }
};
inline Hold* hold = nullptr;
inline LRESULT CALLBACK holdProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    switch (m) {
        case ReloadMessage:
        case WM_DISPLAYCHANGE: // a new mode or a monitor: the effect is set again
            if (hold && !hold->read()) DestroyWindow(w); // the light and the filter were switched off (or cannot be applied)
            return 0;
        case WM_TIMER:
            if (hold && hold->orphaned()) DestroyWindow(w);
            return 0;
        case WM_CLOSE:
            DestroyWindow(w);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
// Runs until the light and the filter are off. Exit code 0 = ran, 1 = the Magnification API is unavailable.
inline int runHold(const wchar_t* config) {
    if (FindWindowExW(HWND_MESSAGE, nullptr, HelperClass, nullptr)) return 0; // one helper per user
    Hold state;
    state.config = config;
    state.library = LoadLibraryExW(L"Magnification.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!state.library) return 1;
    state.initialize = (InitializeFunction)GetProcAddress(state.library, "MagInitialize");
    state.finish = (InitializeFunction)GetProcAddress(state.library, "MagUninitialize");
    state.set = (EffectFunction)GetProcAddress(state.library, "MagSetFullscreenColorEffect");
    if (!state.initialize || !state.finish || !state.set || !state.initialize()) return 1;
    hold = &state;
    WNDCLASSW wc{};
    wc.lpfnWndProc = holdProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = HelperClass;
    RegisterClassW(&wc);
    HWND window = CreateWindowExW(0, HelperClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    int result = 0;
    state.follow();
    if (!window || !state.read()) result = 1;
    else {
        SetTimer(window, 1, 2000, nullptr);
        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);
    }
    hold = nullptr;
    if (state.parent) CloseHandle(state.parent);
    ColorEffect identity = matrix(false, 6500); // identity, then the API lets go of the screen
    state.set(&identity);
    state.finish();
    return result;
}
} // namespace nightlight
