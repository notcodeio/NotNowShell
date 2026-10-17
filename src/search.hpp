#pragma once
#include <string>
#include <vector>
#include <algorithm>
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
inline bool wordStartAt(const std::wstring& text, size_t i) {
    return i == 0 || text[i - 1] == L' ' || text[i - 1] == L'-' || text[i - 1] == L'_' || text[i - 1] == L'.';
}
// Shared by scoring and highlighting. A substring always beats a fuzzy match; a fuzzy match must start each further
// letter at a word start or within three characters of the previous one, so "dota" does not pick up "Defender … Advanced".
// Returns -1 for no match; `positions` (optional) receives the matched character indexes.
inline int matchWalk(const std::wstring& text, const std::wstring& query, std::vector<size_t>* positions) {
    if (positions) positions->clear();
    if (query.empty()) return 1;
    size_t found = std::wstring::npos;
    for (auto p = text.find(query); p != std::wstring::npos; p = text.find(query, p + 1)) {
        if (found == std::wstring::npos) found = p;
        if (wordStartAt(text, p)) {
            found = p;
            break;
        }
    }
    if (found != std::wstring::npos) {
        if (positions)
            for (size_t k = 0; k < query.size(); ++k) positions->push_back(found + k);
        return 1000 + (found == 0 ? 200 : wordStartAt(text, found) ? 100 : 0) - (int)text.size() / 4;
    }
    int best = -1;
    std::vector<size_t> bestPositions;
    for (size_t start = 0; start < text.size(); ++start) {
        if (text[start] != query[0]) continue;
        std::vector<size_t> walk{start};
        int score = 10 + (wordStartAt(text, start) ? 12 : 0);
        size_t j = 1, last = start;
        for (size_t i = start + 1; i < text.size() && j < query.size(); ++i)
            if (text[i] == query[j] && (wordStartAt(text, i) || i - last <= 3)) {
                score += 10;
                if (i == last + 1) score += 8;
                if (wordStartAt(text, i)) score += 12;
                walk.push_back(i);
                last = i;
                ++j;
            }
        if (j < query.size()) continue;
        score = std::max(0, std::min(900, score - (int)text.size() / 4));
        if (score > best) {
            best = score;
            bestPositions = walk;
        }
    }
    if (best >= 0 && positions) *positions = bestPositions;
    return best;
}
inline int matchFolded(const std::wstring& text, const std::wstring& query) {
    return matchWalk(text, query, nullptr);
}
// Character positions matched by matchFolded, for highlighting.
inline std::vector<size_t> matchPositions(const std::wstring& text, const std::wstring& query) {
    std::vector<size_t> positions;
    matchWalk(text, query, &positions);
    return positions;
}
inline int matchScore(const std::wstring& text, const std::wstring& query) {
    return matchFolded(searchFold(text), searchFold(query));
}
