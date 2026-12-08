#pragma once
// How the desktops look on the panel (owner, 12.11.2026, customization plan item 5). Pure part, unit-tested.
//   [appearance] panelSpaces=numbers   1 2 3 in cells, the current one tinted (the classic look)
//                            dots      a small circle per desktop: the current one in the accent, ones with windows filled
//                            pills     like dots, the current desktop a wider accent pill (it glides between desktops)
//                            labels    the words of panelSpaceLabels instead of numbers
//   [appearance] panelSpaceLabels=W,C,一   one label per desktop, at most 2 characters each (a letter pair, a kanji, an emoji):
//                the cells of the bar are square, as for the numbers
// Theme keys: [panel] spaces= and spaceLabels= in format 2 (theme_pack.hpp).
#include <algorithm>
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
// Pictures of the windows on a desktop, drawn in its cell (about 10 dp). At most three; the rest is "+N", not a fourth picture.
inline constexpr int MaxIcons = 3;
struct IconFit {
    int shown = 0;
    int more = 0;  // windows that did not get a picture
    float side = 0; // picture side in px; 0 means this cell cannot hold them (it stays as it is)
};
// Number and label cells: the pictures sit under the digit, which keeps its own band. A short cell returns a zero side.
inline IconFit fitUnderNumber(float cellW, float cellH, float s, int windows) {
    IconFit out;
    if (windows <= 0 || s <= 0.f || cellW <= 0.f || cellH <= 0.f) return out;
    int shown = std::min(windows, MaxIcons);
    float pad = 2.f * s, gap = 1.f * s, want = 10.f * s, minSide = 7.f * s;
    float roomH = cellH - 15.f * s - 5.f * s; // the digit's band, then the current-desktop mark along the bottom
    float roomW = cellW - 2.f * pad - (shown - 1) * gap;
    if (roomH < minSide || roomW <= 0.f) return out;
    float side = std::min(want, roomH);
    side = std::min(side, roomW / shown);
    if (side < minSide) return out;
    out.shown = shown;
    out.more = windows - shown;
    out.side = side;
    return out;
}
// Dots and pills keep their mark. Pictures are added only when one side of the mark has room for the whole row at 10 dp.
inline bool fitsBesideMark(float cellAlong, float markAlong, float s, int windows) {
    if (windows <= 0 || s <= 0.f || !(cellAlong > markAlong)) return false;
    int shown = std::min(windows, MaxIcons);
    int more = windows - shown;
    float gap = 1.f * s;
    float row = shown * 10.f * s + (shown - 1) * gap;
    if (more > 0) row += gap + 12.f * s;
    return (cellAlong - markAlong) * 0.5f >= row + 2.f * s;
}
// "Document - Notepad" and "Документ — Блокнот" name the program after the last dash. A title without one is already the name.
inline std::wstring programName(const std::wstring& title) {
    size_t at = std::wstring::npos, length = 0;
    auto consider = [&](const wchar_t* sep, size_t sepLength) {
        auto found = title.rfind(sep);
        if (found == std::wstring::npos || (at != std::wstring::npos && found <= at)) return;
        at = found;
        length = sepLength;
    };
    consider(L" — ", 3);
    consider(L" - ", 3);
    if (at == std::wstring::npos) return title;
    auto name = title.substr(at + length);
    while (!name.empty() && name.front() == L' ') name.erase(name.begin());
    while (!name.empty() && name.back() == L' ') name.pop_back();
    return name.empty() ? title : name;
}
inline void rememberProgram(std::vector<std::wstring>& names, const std::wstring& name) {
    if (name.empty()) return;
    for (const auto& have : names)
        if (have == name) return;
    names.push_back(name);
}
// "Workspace 2: Notepad, Calculator" — the desktop, then the program names. No names: the desktop alone.
inline std::wstring tipLine(const std::wstring& desktop, const std::vector<std::wstring>& programs) {
    if (programs.empty()) return desktop;
    std::wstring out = desktop + L": ";
    for (size_t i = 0; i < programs.size(); ++i) {
        if (i) out += L", ";
        out += programs[i];
    }
    return out;
}
} // namespace panelspaces
