#pragma once
// Night light by the display gamma ramp: warms every monitor without a service or the undocumented Windows setting. The ramp
// stays until something resets it (display mode change, some games, sign-out), so the launcher module applies it again at
// start, on a reload and after a display change. Off writes the identity ramp.
#include "quick_model.hpp"
#include <vector>
namespace nightlight {
struct Screen {
    std::wstring device;
};
inline BOOL CALLBACK collect(HMONITOR monitor, HDC, LPRECT, LPARAM list) {
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(monitor, &info)) ((std::vector<Screen>*)list)->push_back({info.szDevice});
    return TRUE;
}
// True when at least one monitor accepted the ramp.
inline bool apply(bool on, int kelvin) {
    float r = 1, g = 1, b = 1;
    if (on) quick::nightMultipliers(kelvin, r, g, b);
    static WORD ramp[3][256];
    for (int i = 0; i < 256; ++i) {
        float v = i / 255.f * 65535.f;
        ramp[0][i] = (WORD)(v * r);
        ramp[1][i] = (WORD)(v * g);
        ramp[2][i] = (WORD)(v * b);
    }
    std::vector<Screen> screens;
    EnumDisplayMonitors(nullptr, nullptr, collect, (LPARAM)&screens);
    bool any = false;
    for (auto& s : screens) {
        HDC dc = CreateDCW(L"DISPLAY", s.device.c_str(), nullptr, nullptr);
        if (!dc) continue;
        any |= SetDeviceGammaRamp(dc, ramp) != 0;
        DeleteDC(dc);
    }
    return any;
}
} // namespace nightlight
