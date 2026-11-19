#pragma once
// The programs of the phone link: which ones a phone may start, and which of them it shows. Plain Win32, no network code, so both the
// phone server (NotNowPhone.exe) and the quick settings (the "Programs on the phone" page) use it.
//   candidates : the user's [applications] first, then the Start menu shortcuts (what is installed)
//   chosen     : `[phone] apps=Name|Name` (the page ticks them); before the first choice the [applications] ones
// The phone only ever sends a name of the chosen list back and the PC opens its own entry: nothing the phone types is run.
#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <mutex>
#include <string>
#include <vector>
#include "config_transaction.hpp"
#include "store_apps.hpp"

namespace phoneprograms {

using List = std::vector<std::pair<std::wstring, std::wstring>>; // name, what to open
constexpr size_t MaxCandidates = 800;

// A drive path must be a file; an address (`ms-settings:`) is taken as it is; a bare program name must be found next to us or on PATH.
inline bool exists(const std::wstring& target) {
    if (target.size() > 2 && target[1] == L':' && (target[2] == L'\\' || target[2] == L'/')) return GetFileAttributesW(target.c_str()) != INVALID_FILE_ATTRIBUTES;
    if (target.find(L':') != std::wstring::npos) return true;
    wchar_t found[MAX_PATH];
    return SearchPathW(nullptr, target.c_str(), L".exe", MAX_PATH, found, nullptr) > 0;
}
inline List configured(const std::wstring& config) {
    List out;
    std::vector<wchar_t> entries(16384);
    GetPrivateProfileSectionW(L"applications", entries.data(), (DWORD)entries.size(), config.c_str());
    for (auto p = entries.data(); *p; p += wcslen(p) + 1) {
        std::wstring s = p;
        auto pos = s.find(L'=');
        if (pos == std::wstring::npos || pos == 0 || pos + 1 >= s.size()) continue;
        auto name = s.substr(0, pos);
        if (name == L"File Manager") continue; // that key is the file manager setting, not a program
        auto target = s.substr(pos + 1);
        if (!exists(target)) continue; // an entry of a program that is not there (old or removed) would only fail on the phone
        out.push_back({name, target});
    }
    return out;
}
inline void scanStartMenu(const std::wstring& folder, int depth, List& out) {
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileW((folder + L"\\*").c_str(), &f);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        std::wstring name = f.cFileName;
        if (name == L"." || name == L"..") continue;
        std::wstring path = folder + L"\\" + name;
        if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (depth < 4 && !(f.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) scanStartMenu(path, depth + 1, out);
            continue;
        }
        if (name.size() < 5 || (_wcsicmp(name.c_str() + name.size() - 4, L".lnk") != 0 && _wcsicmp(name.c_str() + name.size() - 4, L".url") != 0)) continue; // .url: Steam games and the like
        std::wstring stem = name.substr(0, name.size() - 4);
        std::wstring lower = stem;
        for (auto& c : lower) c = (wchar_t)towlower(c);
        if (lower.find(L"uninstall") != std::wstring::npos || lower.find(L"удалить") != std::wstring::npos || lower.find(L"удаление") != std::wstring::npos) continue;
        out.push_back({stem, path});
    } while (FindNextFileW(h, &f));
    FindClose(h);
}
// Every program that can be offered, a minute of memory (the Start menu is read from disk).
inline List candidates(const std::wstring& config) {
    static std::mutex lock;
    static List cache;
    static ULONGLONG at = 0;
    static std::wstring cachedFor;
    std::lock_guard<std::mutex> l(lock);
    if (!cache.empty() && cachedFor == config && GetTickCount64() - at < 60000) return cache;
    auto out = configured(config);
    List installed;
    for (const KNOWNFOLDERID* id : {&FOLDERID_CommonPrograms, &FOLDERID_Programs}) {
        PWSTR folder = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(*id, 0, nullptr, &folder)) && folder) scanStartMenu(folder, 0, installed);
        CoTaskMemFree(folder);
    }
    // Store apps (Claude, Calculator, ...) have no shortcut in the Start menu folders: the shell lists them, and Explorer opens them by id
    {
        HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        std::vector<store::App> packaged;
        store::enumerate(packaged);
        for (auto& app : packaged) installed.push_back({app.name, L"shell:AppsFolder\\" + app.id});
        if (SUCCEEDED(co)) CoUninitialize();
    }
    std::sort(installed.begin(), installed.end(), [](const auto& a, const auto& b) { return _wcsicmp(a.first.c_str(), b.first.c_str()) < 0; });
    for (auto& p : installed) {
        bool have = false;
        for (auto& o : out)
            if (_wcsicmp(o.first.c_str(), p.first.c_str()) == 0) { have = true; break; }
        if (!have && out.size() < MaxCandidates) out.push_back(p);
    }
    cache = out;
    cachedFor = config;
    at = GetTickCount64();
    return out;
}
inline std::vector<std::wstring> chosenNames(const std::wstring& config) {
    wchar_t value[32768];
    GetPrivateProfileStringW(L"phone", L"apps", L"*unset*", value, 32768, config.c_str());
    std::vector<std::wstring> names;
    if (!wcscmp(value, L"*unset*")) {
        for (auto& p : configured(config)) names.push_back(p.first);
        return names;
    }
    std::wstring one;
    for (wchar_t c : std::wstring(value) + L"|") {
        if (c == L'|') {
            if (!one.empty()) names.push_back(one);
            one.clear();
        } else
            one.push_back(c);
    }
    return names;
}
// The chosen programs that are still there, in the order they were chosen.
inline List chosen(const std::wstring& config) {
    List out;
    auto all = candidates(config);
    for (auto& name : chosenNames(config))
        for (auto& p : all)
            if (_wcsicmp(p.first.c_str(), name.c_str()) == 0) {
                out.push_back(p);
                break;
            }
    return out;
}
inline void saveChosen(const std::wstring& config, const std::vector<std::wstring>& names) {
    std::wstring joined;
    for (auto& n : names) joined += (joined.empty() ? L"" : L"|") + n;
    writeConfigValue(config.c_str(), L"phone", L"apps", joined.c_str());
}

} // namespace phoneprograms
