#pragma once
#include <string>
#include <cwctype>
#include <algorithm>
#include <vector>
// Case-insensitive wildcard matching without regex allocation or backtracking recursion.
inline bool wildcard(const std::wstring& pattern, const std::wstring& text) {
    size_t p = 0, t = 0, star = std::wstring::npos, retry = 0;
    while (t < text.size()) {
        if (p < pattern.size() && (pattern[p] == L'?' || towlower(pattern[p]) == towlower(text[t]))) {
            ++p;
            ++t;
        } else if (p < pattern.size() && pattern[p] == L'*') {
            star = p++;
            retry = t;
        } else if (star != std::wstring::npos) {
            p = star + 1;
            t = ++retry;
        } else
            return false;
    }
    while (p < pattern.size() && pattern[p] == L'*') ++p;
    return p == pattern.size();
}
inline bool matchesProcessList(const std::wstring& list, const std::wstring& process) {
    size_t begin = 0;
    while (begin < list.size()) {
        auto end = list.find(L';', begin);
        auto pattern = list.substr(begin, end == std::wstring::npos ? end : end - begin);
        while (!pattern.empty() && iswspace(pattern.front())) pattern.erase(pattern.begin());
        while (!pattern.empty() && iswspace(pattern.back())) pattern.pop_back();
        if (!pattern.empty() && wildcard(pattern, process)) return true;
        if (end == std::wstring::npos) break;
        begin = end + 1;
    }
    return false;
}
// Window rules (`[rule:<name>]` sections of the INI): pure matching, ordering and validation. Reading and writing the file
// is in rules_store.hpp so this header stays free of the Win32 headers.
namespace rules {
struct Rule {
    std::wstring name; // the part of the section name after "rule:"
    std::wstring process = L"*", cls = L"*", title = L"*";
    int floating = -1;         // -1 leave as is, 0 tile, 1 float
    int workspace = 0;         // 0 leave as is, else 1-based
    int monitor = 0;           // 0 leave as is, else 1-based
    std::wstring monitorKey;   // optional durable monitor identity ("device:..." / "gdi:...")
    int width = 0, height = 0; // percent of the work area for a floating window, 0 leave as is
    bool pin = false;          // keep above all windows on every workspace
    bool ignore = false;       // never manage the window at all
};
inline constexpr int MaxMonitors = 32;
inline bool matches(const Rule& rule, const std::wstring& process, const std::wstring& cls, const std::wstring& title) {
    return wildcard(rule.process, process) && wildcard(rule.cls, cls) && wildcard(rule.title, title);
}
// First matching rule wins (the order of the list is the order in the file); -1 when none matches.
inline int firstMatch(const std::vector<Rule>& list, const std::wstring& process, const std::wstring& cls,
                      const std::wstring& title) {
    for (size_t index = 0; index < list.size(); ++index)
        if (matches(list[index], process, cls, title)) return (int)index;
    return -1;
}
// Every rule that matches, in order: the debugging view ("which rules fire for this window"); only the first one acts.
inline std::vector<int> allMatches(const std::vector<Rule>& list, const std::wstring& process, const std::wstring& cls,
                                   const std::wstring& title) {
    std::vector<int> result;
    for (size_t index = 0; index < list.size(); ++index)
        if (matches(list[index], process, cls, title)) result.push_back((int)index);
    return result;
}
// A rule that names nothing would act on every window.
inline bool matchesEverything(const Rule& rule) {
    auto any = [](const std::wstring& pattern) { return pattern.empty() || pattern.find_first_not_of(L'*') == std::wstring::npos; };
    return any(rule.process) && any(rule.cls) && any(rule.title);
}
enum class Problem { None, Name, Duplicate, Pattern, Everything, Number };
inline bool sameName(const std::wstring& first, const std::wstring& second) {
    return first.size() == second.size() &&
           std::equal(first.begin(), first.end(), second.begin(), [](wchar_t a, wchar_t b) { return towlower(a) == towlower(b); });
}
inline bool validName(const std::wstring& name) {
    if (name.empty() || name.size() > 64 || iswspace(name.front()) || iswspace(name.back())) return false;
    return std::all_of(name.begin(), name.end(), [](wchar_t c) { return c >= L' ' && c != 127 && c != L'[' && c != L']'; });
}
inline bool validPattern(const std::wstring& pattern) {
    return pattern.size() <= 255 && std::all_of(pattern.begin(), pattern.end(), [](wchar_t c) { return c >= L' ' && c != 127; });
}
// `others` are the rest of the list (the rule being checked is not in it).
inline Problem check(const Rule& rule, const std::vector<Rule>& others, int workspaces) {
    if (!validName(rule.name)) return Problem::Name;
    for (const auto& other : others)
        if (sameName(other.name, rule.name)) return Problem::Duplicate;
    if (!validPattern(rule.process) || !validPattern(rule.cls) || !validPattern(rule.title)) return Problem::Pattern;
    if (matchesEverything(rule)) return Problem::Everything;
    auto percent = [](int value) { return value >= 0 && value <= 100; }; // below 10 % the window is sized to 10 %
    if (rule.floating < -1 || rule.floating > 1 || rule.workspace < 0 || rule.workspace > workspaces || rule.monitor < 0 ||
        rule.monitor > MaxMonitors || rule.monitorKey.size() > 255 || !percent(rule.width) || !percent(rule.height))
        return Problem::Number;
    return Problem::None;
}
// Moves a rule one place up (-1) or down (+1); false at either end.
inline bool move(std::vector<Rule>& list, size_t index, int direction) {
    if (index >= list.size() || (direction < 0 && index == 0) || (direction > 0 && index + 1 >= list.size())) return false;
    std::swap(list[index], list[index + direction]);
    return true;
}
// "notepad.exe" -> "notepad", then "notepad 2" when the name is taken.
inline std::wstring uniqueName(const std::vector<Rule>& list, std::wstring base) {
    auto dot = base.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0) base.resize(dot);
    base.erase(std::remove_if(base.begin(), base.end(),
                              [](wchar_t c) { return c < L' ' || c == L'[' || c == L']' || c == L'*' || c == L'?'; }),
               base.end());
    while (!base.empty() && iswspace(base.back())) base.pop_back();
    while (!base.empty() && iswspace(base.front())) base.erase(base.begin());
    if (base.empty()) base = L"rule";
    if (base.size() > 56) base.resize(56);
    auto taken = [&](const std::wstring& candidate) {
        return std::any_of(list.begin(), list.end(), [&](const Rule& rule) { return sameName(rule.name, candidate); });
    };
    auto candidate = base;
    for (int number = 2; taken(candidate); ++number) candidate = base + L" " + std::to_wstring(number);
    return candidate;
}
} // namespace rules
