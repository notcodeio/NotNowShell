#pragma once
#include "common.hpp"
#include "brand_migration.hpp"
namespace legacyrecovery {
inline bool activeHelper() {
    if (FindWindowW(L"Shellarchy.Onboarding", nullptr)) return true;
    // Never wait indefinitely for an old helper or send it a new protocol. Its owner must finish first.
    for (auto name : {L"Shellarchy.Files", L"Shellarchy.Mixer", L"Shellarchy.Control", L"Shellarchy.Quick", L"Shellarchy.Center",
                      L"Shellarchy.Player", L"Shellarchy.Clip", L"Shellarchy.Overview"})
        if (FindWindowW(name, nullptr)) return true;
    return FindWindowW(L"Shellarchy.Recovery", nullptr) || FindWindowW(brandmigration::LegacyController, nullptr) ||
           FindWindowExW(HWND_MESSAGE, nullptr, L"Shellarchy.ClipWatch", nullptr) ||
           FindWindowExW(HWND_MESSAGE, nullptr, L"Shellarchy.NightLight", nullptr);
}
inline void restoreOrphan(HWND window) {
    DWORD pid = (DWORD)(UINT_PTR)GetPropW(window, L"Shellarchy.Managed");
    if (!pid || pid == GetCurrentProcessId()) return;
    HANDLE owner = OpenProcess(SYNCHRONIZE, FALSE, pid);
    bool alive = owner ? WaitForSingleObject(owner, 0) == WAIT_TIMEOUT : GetLastError() == ERROR_ACCESS_DENIED;
    if (owner) CloseHandle(owner);
    if (alive) return;
    const wchar_t* keys[] = {L"Shellarchy.X", L"Shellarchy.Y", L"Shellarchy.W", L"Shellarchy.H", L"Shellarchy.Show"};
    WINDOWPLACEMENT placement{sizeof(placement)};
    if (GetWindowPlacement(window, &placement)) {
        int v[5];
        for (int i = 0; i < 5; ++i) v[i] = (int)(INT_PTR)GetPropW(window, keys[i]) - 1;
        if (v[2] > 0 && v[3] > 0) {
            placement.rcNormalPosition = {v[0], v[1], v[0] + v[2], v[1] + v[3]};
            placement.showCmd = v[4];
            if (!IsWindowVisible(window) && !GetPropW(window, L"Shellarchy.Hidden")) placement.showCmd = SW_HIDE; // closed to the tray
            restorePlacement(window, placement);
        }
    }
    if (GetPropW(window, L"Shellarchy.Hidden")) ShowWindowAsync(window, SW_SHOWNA);
    for (auto key : keys) RemovePropW(window, key);
    for (auto key : {L"Shellarchy.Managed", L"Shellarchy.Generation", L"Shellarchy.Floating", L"Shellarchy.Hidden",
                     L"Shellarchy.RibbonParked", L"Shellarchy.Pinned", L"Shellarchy.FullTile", L"Shellarchy.Workspace",
                     L"Shellarchy.Scratchpad"})
        RemovePropW(window, key);
}
} // namespace legacyrecovery
