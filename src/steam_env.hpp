#pragma once
// Steam starts NotNow.exe with its own environment: the app ID (SteamAppId, SteamGameId, SteamOverlayGameId), the user,
// Steam Input and overlay switches. Every program NotNow Shell starts afterwards (launcher, panel pins, Files, the
// terminal) would inherit it: a Steam game started from its .exe then initialises the Steam API as NotNow Shell (wrong
// licence check, no achievements) and the overlay can follow the variables into it. The core drops them at start, before
// any helper or program is launched (review 6.11.2026). The process itself keeps running under Steam as before.
#include <windows.h>
namespace steamenv {
inline const wchar_t* const Names[] = {
    L"SteamAppId",          L"SteamGameId",       L"SteamOverlayGameId",         L"SteamClientLaunch", L"SteamEnv",
    L"SteamAppUser",        L"SteamUser",         L"SteamLauncherUI",            L"SteamPath",          L"SteamNoOverlayUIDrawing",
    L"EnableConfiguratorSupport", L"SteamStreamingForceWindowedD3D9", L"SteamCompatDataPath",
};
// SDL_* controller variables are left alone: a user may set them for themselves, and Steam Input sets them per game anyway.
// Removes the variables from this process's environment. Returns how many were present.
inline int drop() {
    int removed = 0;
    for (auto name : Names)
        if (GetEnvironmentVariableW(name, nullptr, 0) || GetLastError() != ERROR_ENVVAR_NOT_FOUND) {
            if (SetEnvironmentVariableW(name, nullptr)) ++removed;
        }
    return removed;
}
} // namespace steamenv
