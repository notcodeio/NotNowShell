#pragma once
// Pure rules for the tray drawer (hidden icons), covered by unit tests.
// With `collapse` on, only icons whose owner exe is pinned stay on the panel;
// every other icon lives in the drawer opened by the chevron.
#include <string>
#include <vector>
#include <algorithm>
#include <cwctype>
namespace traylayout {
inline std::wstring lower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return (wchar_t)towlower(c); });
    return s;
}
// "Discord.exe, steam.exe" -> {"discord.exe", "steam.exe"}
inline std::vector<std::wstring> parse(const std::wstring& list) {
    std::vector<std::wstring> out;
    size_t p = 0;
    while (p <= list.size()) {
        auto e = list.find(L',', p);
        auto t = list.substr(p, e == std::wstring::npos ? e : e - p);
        while (!t.empty() && iswspace(t.front())) t.erase(t.begin());
        while (!t.empty() && iswspace(t.back())) t.pop_back();
        t = lower(t);
        if (!t.empty() && std::find(out.begin(), out.end(), t) == out.end()) out.push_back(t);
        if (e == std::wstring::npos) break;
        p = e + 1;
    }
    return out;
}
inline std::wstring join(const std::vector<std::wstring>& names) {
    std::wstring out;
    for (auto& n : names) out += (out.empty() ? L"" : L", ") + n;
    return out;
}
inline bool pinned(const std::vector<std::wstring>& names, const std::wstring& exe) {
    return !exe.empty() && std::find(names.begin(), names.end(), lower(exe)) != names.end();
}
// Flips the pin state; returns false when the icon has no usable owner name.
inline bool toggle(std::vector<std::wstring>& names, const std::wstring& exe) {
    if (exe.empty()) return false;
    auto name = lower(exe);
    auto it = std::find(names.begin(), names.end(), name);
    if (it == names.end())
        names.push_back(name);
    else
        names.erase(it);
    return true;
}
inline bool inDrawer(bool collapse, bool hidden, const std::vector<std::wstring>& names, const std::wstring& exe) {
    return collapse && !hidden && !pinned(names, exe);
}
struct Grid {
    int columns = 0, rows = 0;
};
inline Grid grid(int count, int maxColumns = 6) {
    Grid g;
    if (count <= 0) return g;
    g.columns = std::min(count, maxColumns);
    g.rows = (count + g.columns - 1) / g.columns;
    return g;
}
} // namespace traylayout
