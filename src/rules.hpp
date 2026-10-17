#pragma once
#include <string>
#include <cwctype>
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
