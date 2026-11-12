#pragma once
// Another program that lays windows out (FancyZones, GlazeWM, ...) next to NotNow's tiling makes windows jump, and the person
// blames NotNow. When tiling starts or is switched on, the running processes are looked at ONCE (never on a timer) and, if one
// of these is found, a single notice offers to switch NotNow's tiling off. NotNow never closes the other program and never
// touches its settings.
// To cover one more program add a line to programs() below: nothing else needs to change.
#include "game.hpp"
#include "rules.hpp"
#include <string>
#include <vector>

namespace layoutconflict {
struct Program {
    const wchar_t* id;   // stable key kept in the INI ("don't show again"), never translated
    const wchar_t* name; // shown in the notice
    const wchar_t* exe;  // process file names, ';' separated, '*' and '?' allowed, case does not matter
};
inline const std::vector<Program>& programs() {
    static const std::vector<Program> list = {
        {L"fancyzones", L"PowerToys FancyZones", L"PowerToys.FancyZones.exe"},
        {L"glazewm", L"GlazeWM", L"glazewm.exe;glazewm-watcher.exe"},
        {L"komorebi", L"komorebi", L"komorebi.exe"},
        {L"seelen", L"Seelen UI", L"seelen-ui.exe"},
        {L"aquasnap", L"AquaSnap", L"AquaSnap.exe"},
        {L"displayfusion", L"DisplayFusion", L"DisplayFusion.exe"},
    };
    return list;
}
constexpr const wchar_t* QuietKey = L"conflictQuiet"; // [windows] conflictQuiet=glazewm,komorebi

inline bool listed(const std::wstring& quiet, const std::wstring& id) {
    size_t begin = 0;
    while (begin <= quiet.size()) {
        auto end = quiet.find(L',', begin);
        auto part = quiet.substr(begin, end == std::wstring::npos ? end : end - begin);
        while (!part.empty() && iswspace(part.front())) part.erase(part.begin());
        while (!part.empty() && iswspace(part.back())) part.pop_back();
        if (!part.empty() && !_wcsicmp(part.c_str(), id.c_str())) return true;
        if (end == std::wstring::npos) break;
        begin = end + 1;
    }
    return false;
}
// The first program of the list that is running and was not silenced; -1 when there is none.
inline int find(const std::vector<std::wstring>& running, const std::wstring& quiet) {
    auto& list = programs();
    for (size_t i = 0; i < list.size(); ++i) {
        if (listed(quiet, list[i].id)) continue;
        for (auto& process : running)
            if (matchesProcessList(list[i].exe, process)) return (int)i;
    }
    return -1;
}
inline std::wstring withQuiet(const std::wstring& quiet, const std::wstring& id) {
    if (listed(quiet, id)) return quiet;
    return quiet.empty() ? id : quiet + L"," + id;
}
// The names of the running processes. NOTNOW_FAKE_PROCESSES (';' list) replaces the real list: tests and live checks do not
// need the real programs installed (same idea as the other NOTNOW_FAKE_* variables).
inline std::vector<std::wstring> runningNames() {
    std::vector<std::wstring> names;
    wchar_t fake[1024]{};
    if (GetEnvironmentVariableW(L"NOTNOW_FAKE_PROCESSES", fake, 1024)) {
        std::wstring all = fake;
        size_t begin = 0;
        while (begin <= all.size()) {
            auto end = all.find(L';', begin);
            auto part = all.substr(begin, end == std::wstring::npos ? end : end - begin);
            if (!part.empty()) names.push_back(part);
            if (end == std::wstring::npos) break;
            begin = end + 1;
        }
        return names;
    }
    for (auto& entry : game::snapshot()) names.push_back(entry.second.name);
    return names;
}
} // namespace layoutconflict
