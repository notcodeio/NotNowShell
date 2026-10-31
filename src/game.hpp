#pragma once
#include "rules.hpp"
#include <unordered_map>
#include <string>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <tlhelp32.h>
// Game detection without touching the game process: only the process tree is
// inspected (no injection, no handles to the game beyond Toolhelp), which keeps
// anti-cheat software out of the picture.
namespace game {
struct Process {
    DWORD parent = 0;
    std::wstring name;
};
using Table = std::unordered_map<DWORD, Process>;
inline const wchar_t* defaultLaunchers =
    L"steam.exe;EpicGamesLauncher.exe;GalaxyClient.exe;Battle.net.exe;EADesktop.exe;upc.exe;RiotClientServices.exe";
// Launcher UI and service processes are children of launchers but are not games.
inline const wchar_t* defaultHelpers =
    L"steamwebhelper.exe;steamservice.exe;steamerrorreporter*.exe;gameoverlayui*.exe;EpicWebHelper.exe;"
    L"GalaxyClient Helper.exe;CrashReportClient.exe;UnityCrashHandler*.exe;Battle.net "
    L"Helper.exe;EABackgroundService.exe";
inline Table snapshot() {
    Table table;
    auto handle = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (handle == INVALID_HANDLE_VALUE) return table;
    PROCESSENTRY32W entry{sizeof(entry)};
    if (Process32FirstW(handle, &entry)) do
            table[entry.th32ProcessID] = {entry.th32ParentProcessID, entry.szExeFile};
        while (Process32NextW(handle, &entry));
    CloseHandle(handle);
    return table;
}
// True when an ancestor of `pid` is a launcher and `pid` itself is not a helper.
// The walk stops at `shell` (NotNow Shell itself): when NotNow Shell is started from
// Steam, everything launched from NotNow Shell also descends from steam.exe.
inline bool launchedBy(DWORD pid, const Table& table, const std::wstring& launchers, const std::wstring& helpers,
                       DWORD shell = 0) {
    auto self = table.find(pid);
    if (self == table.end() || matchesProcessList(helpers, self->second.name) ||
        matchesProcessList(launchers, self->second.name))
        return false;
    DWORD current = self->second.parent;
    for (int depth = 0; depth < 8 && current && current != pid; ++depth) {
        if (shell && current == shell) return false;
        auto it = table.find(current);
        if (it == table.end()) return false;
        if (matchesProcessList(launchers, it->second.name)) return true;
        if (it->second.parent == current) return false;
        current = it->second.parent;
    }
    return false;
}
} // namespace game
