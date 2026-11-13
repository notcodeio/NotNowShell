#pragma once
// The date line of the panel clock (13.11.2026, customization plan item 6): `[clock] dateFormat=` is a Windows date picture
// (GetDateFormatEx): d dd ddd dddd (day), M MM MMM MMMM (month), y yy yyyy (year), g (era); text in single quotes is
// written as it is ('week' or a dot between), spaces and the usual punctuation pass. The time line keeps its switches
// (seconds, 12-hour). Default "ddd d MMM" ("Fri 13 Nov"). Pure part, unit-tested.
#include <string>

namespace clockformat {
inline constexpr size_t MaxLength = 32;
// Presets offered by the settings (the value is the picture itself, any valid picture may be typed instead).
inline const wchar_t* const* presets() {
    static const wchar_t* list[] = {L"ddd d MMM", L"d MMMM", L"dddd", L"dd.MM", L"dd.MM.yyyy", L"MMM d", L"ddd dd.MM", nullptr};
    return list;
}
inline bool valid(const std::wstring& picture) {
    if (picture.size() > MaxLength || picture.find_first_of(L"\r\n\t") != std::wstring::npos) return false;
    bool quoted = false;
    for (auto c : picture) {
        if (c == L'\'') { quoted = !quoted; continue; }
        if (quoted) continue;
        bool letter = (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z');
        if (letter && c != L'd' && c != L'M' && c != L'y' && c != L'g') return false; // h, m, s, t belong to the time line
    }
    return !quoted;
}
} // namespace clockformat
