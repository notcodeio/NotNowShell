#pragma once
// How the desktops look on the panel (owner, 12.11.2026, customization plan item 5). Pure part, unit-tested.
//   [appearance] panelSpaces=numbers   1 2 3 in cells, the current one tinted (the classic look)
//                            dots      a small circle per desktop: the current one in the accent, ones with windows filled
//                            pills     like dots, the current desktop a wider accent pill (it glides between desktops)
//                            labels    the words of panelSpaceLabels instead of numbers
//   [appearance] panelSpaceLabels=W,C,一   one label per desktop, at most 2 characters each (a letter pair, a kanji, an emoji):
//                the cells of the bar are square, as for the numbers
// Theme keys: [panel] spaces= and spaceLabels= in format 2 (theme_pack.hpp).
#include <string>
#include <vector>

namespace panelspaces {
enum class Style { Numbers, Dots, Pills, Labels };
inline Style parse(const std::wstring& text) {
    if (text == L"dots") return Style::Dots;
    if (text == L"pills") return Style::Pills;
    if (text == L"labels") return Style::Labels;
    return Style::Numbers;
}
inline constexpr size_t MaxLabels = 9, MaxLabel = 3; // UTF-16 units: two letters, or an emoji (two units) with a variation selector
// "W, C ,一" -> {"W", "C", "一"}; empty items stay (desktop 2 keeps its number in "W,,一").
inline std::vector<std::wstring> labels(const std::wstring& text) {
    std::vector<std::wstring> out;
    if (text.empty()) return out;
    for (size_t from = 0; from <= text.size() && out.size() < MaxLabels;) {
        size_t comma = text.find(L',', from);
        if (comma == std::wstring::npos) comma = text.size();
        auto item = text.substr(from, comma - from);
        while (!item.empty() && item.front() == L' ') item.erase(item.begin());
        while (!item.empty() && item.back() == L' ') item.pop_back();
        out.push_back(item.substr(0, MaxLabel));
        from = comma + 1;
    }
    return out;
}
// Valid as a setting: at most 9 items of at most MaxLabel units, no line breaks.
inline bool labelsValid(const std::wstring& text) {
    if (text.find_first_of(L"\r\n\t") != std::wstring::npos) return false;
    size_t count = 1, length = 0;
    for (auto c : text) {
        if (c == L',') { ++count; length = 0; continue; }
        if (c != L' ' && ++length > MaxLabel) return false;
    }
    return count <= MaxLabels;
}
// The text of desktop `index` (0-based): its label in the labels style, else its number; dots and pills show none.
inline std::wstring text(Style style, const std::vector<std::wstring>& names, size_t index) {
    if (style == Style::Dots || style == Style::Pills) return L"";
    if (style == Style::Labels && index < names.size() && !names[index].empty()) return names[index];
    return std::to_wstring(index + 1);
}
} // namespace panelspaces
