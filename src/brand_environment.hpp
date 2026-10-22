#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <string>
namespace brandenv {
inline void clearSafe() {
    SetEnvironmentVariableW(L"SHELLARCHY_SAFE", nullptr);
    SetEnvironmentVariableW(L"AETHERUI_SAFE", nullptr);
}
// Set only absent canonical values, so an explicit SHELLARCHY_* always wins (also for fake-system test stores).
// Kept in one compatibility boundary; no legacy prefix is used by the rest of the new runtime.
inline void inheritLegacy() {
    for (const auto* suffix : {L"SAFE", L"FAKE_WORKAREA", L"FAKE_TASKBAR", L"FAKE_SNAP", L"FAKE_FOREGROUND",
                               L"WALLPAPER_FADE_SPEED", L"CRASH_DIR", L"CRASH_TEST"}) {
        auto current = std::wstring(L"SHELLARCHY_") + suffix;
        SetLastError(ERROR_SUCCESS);
        if (GetEnvironmentVariableW(current.c_str(), nullptr, 0) || GetLastError() != ERROR_ENVVAR_NOT_FOUND) continue;
        auto old = std::wstring(L"AETHERUI_") + suffix;
        auto size = GetEnvironmentVariableW(old.c_str(), nullptr, 0);
        if (!size) continue;
        std::wstring value(size, 0);
        auto n = GetEnvironmentVariableW(old.c_str(), value.data(), size);
        if (n && n < size) SetEnvironmentVariableW(current.c_str(), value.c_str());
    }
}
struct Inherit {
    Inherit() { inheritLegacy(); }
};
inline Inherit atProcessStart;
} // namespace brandenv
