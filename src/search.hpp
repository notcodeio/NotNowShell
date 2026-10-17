#pragma once
#include <string>
#include <vector>
#include <cwctype>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
inline std::wstring searchFold(const std::wstring& text) {
    if (text.empty()) return {};
    int size = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, text.data(), (int)text.size(), nullptr, 0, nullptr,
                             nullptr, 0);
    if (size <= 0) return text;
    std::wstring result(size, L'\0');
    if (!LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, text.data(), (int)text.size(), result.data(), size,
                       nullptr, nullptr, 0))
        return text;
    return result;
}
inline int matchFolded(const std::wstring& text, const std::wstring& query) {
    if (query.empty()) return 1;
    size_t j = 0;
    int score = 0, last = -2;
    for (size_t i = 0; i < text.size() && j < query.size(); ++i)
        if (text[i] == query[j]) {
            score += 10;
            if ((int)i == last + 1) score += 8;
            if (i == 0 || text[i - 1] == L' ' || text[i - 1] == L'-') score += 12;
            last = (int)i;
            ++j;
        }
    return j == query.size() ? score - (int)text.size() / 4 : -1;
}
// Character positions matched by matchFolded (same greedy walk) for highlighting.
inline std::vector<size_t> matchPositions(const std::wstring& text, const std::wstring& query) {
    std::vector<size_t> positions;
    size_t j = 0;
    for (size_t i = 0; i < text.size() && j < query.size(); ++i)
        if (text[i] == query[j]) {
            positions.push_back(i);
            ++j;
        }
    if (j < query.size()) positions.clear();
    return positions;
}
inline int matchScore(const std::wstring& text, const std::wstring& query) {
    return matchFolded(searchFold(text), searchFold(query));
}
