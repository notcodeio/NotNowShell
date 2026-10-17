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
// A pin entry is either a bare exe name (every icon of that program, the old format) or a full icon key
// "exe#id" that targets one icon of a program that owns several.
inline std::wstring key(const std::wstring& exe, const std::wstring& id) {
    return lower(exe) + L"#" + id;
}
inline bool pinnedKey(const std::vector<std::wstring>& names, const std::wstring& exe, const std::wstring& key) {
    return pinned(names, key) || pinned(names, exe);
}
// Flips the pin state of one icon; an old bare-exe entry is dropped when the icon is unpinned.
inline bool toggleKey(std::vector<std::wstring>& names, const std::wstring& exe, const std::wstring& key) {
    if (key.empty()) return false;
    if (pinned(names, key) || pinned(names, exe)) {
        names.erase(std::remove_if(names.begin(), names.end(),
                                   [&](const std::wstring& n) { return n == lower(key) || n == lower(exe); }),
                    names.end());
        return true;
    }
    names.push_back(lower(key));
    return true;
}
inline bool inDrawerKey(bool collapse, bool hidden, const std::vector<std::wstring>& names, const std::wstring& exe,
                        const std::wstring& key) {
    return collapse && !hidden && !pinnedKey(names, exe, key);
}
// Position of an icon in the saved order; icons that are not listed keep their arrival order after the listed ones.
inline size_t rank(const std::vector<std::wstring>& order, const std::wstring& key) {
    auto it = std::find(order.begin(), order.end(), lower(key));
    return it == order.end() ? order.size() : (size_t)(it - order.begin());
}
// Moves `key` one step towards the front (delta < 0) or the back (delta > 0) among `group`, the keys that
// share the strip it sits in, and rewrites `all` (every icon key, current order) accordingly.
inline bool move(std::vector<std::wstring>& all, const std::vector<std::wstring>& group, const std::wstring& key,
                 int delta) {
    auto it = std::find(group.begin(), group.end(), key);
    if (it == group.end()) return false;
    auto neighbour = (it - group.begin()) + (delta < 0 ? -1 : 1);
    if (neighbour < 0 || neighbour >= (long)group.size()) return false;
    auto a = std::find(all.begin(), all.end(), key), b = std::find(all.begin(), all.end(), group[neighbour]);
    if (a == all.end() || b == all.end()) return false;
    std::iter_swap(a, b);
    return true;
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
