#pragma once
// The on-screen keyboard (NotNowKeys.exe), pure part: the two layouts (RU and EN, six rows on a 60-column grid: Esc, F1-F12 and
// the Del/Home/End/PgUp/PgDn block on top; the second layout can take the letters of a Windows layout, see Latin), what a key
// press sends and how the one-shot modifiers behave. Nothing here talks to Windows except the VK_* names; tests/keyboard_tests.hpp
// covers it, src/keyboard.cpp draws it and calls SendInput with the strokes.
//   - A letter or a sign is typed as the character itself (KEYEVENTF_UNICODE): the layout of the keyboard shown does not depend on
//     the layout Windows has, and Cyrillic works without switching it.
//   - With Ctrl, Alt or Win latched the key is sent as its physical key (the US position), so Ctrl+C, Alt+Tab and Win+E work.
//   - Shift, Ctrl, Alt and Win are one-shot (they act on the next key and let go); Caps stays until pressed again.
#include <windows.h>
#include <cwctype>
#include <string>
#include <vector>
namespace osk {
enum class Lang { Ru, En };
// The characters and the physical keys of a Latin Windows layout (German, French...) at the 47 character positions of the keyboard
// (rows of 13, 13, 11 and 10 keys): the EN layout shows these instead of the US ones. keyboard.cpp fills it from the layout in use.
struct Latin {
    wchar_t base[4][13]{}, shifted[4][13]{};
    WORD vk[4][13]{};
    bool valid = false;
};
enum class Kind { Char, Special, Shift, Caps, Ctrl, Alt, Win };
constexpr int Columns = 60; // every row is exactly this many grid columns wide
struct Key {
    Kind kind = Kind::Char;
    int span = 4;
    int stack = 0; // 0 a whole-height key, 1 the upper and 2 the lower half of one column (the Up and Down arrows)
    WORD vk = 0;   // the physical key (US layout position)
    wchar_t base = 0, shifted = 0; // Char only
    const wchar_t* label = L"";    // everything that is no character
    bool extended = false;         // arrows and Win: KEYEVENTF_EXTENDEDKEY
    bool repeats = false;          // held down it repeats (Backspace, arrows)
    bool letter() const { return kind == Kind::Char && iswalpha(base); }
};
struct Cell {
    Key key;
    int column = 0;
};
using Row = std::vector<Cell>;
struct State {
    bool shift = false, caps = false, ctrl = false, alt = false, win = false;
    Lang lang = Lang::Ru;
    const Latin* latin = nullptr; // used by the EN layout when set and valid
};
// One input event: a virtual key, or (unicode) a character.
struct Stroke {
    WORD vk = 0;
    wchar_t ch = 0;
    bool up = false, unicode = false, extended = false;
};
inline const wchar_t* rows(Lang lang, bool shifted, int row) {
    static const wchar_t* ru[2][4] = {{L"ё1234567890-=", L"йцукенгшщзхъ\\", L"фывапролджэ", L"ячсмитьбю."},
                                      {L"Ё!\"№;%:?*()_+", L"ЙЦУКЕНГШЩЗХЪ/", L"ФЫВАПРОЛДЖЭ", L"ЯЧСМИТЬБЮ,"}};
    static const wchar_t* en[2][4] = {{L"`1234567890-=", L"qwertyuiop[]\\", L"asdfghjkl;'", L"zxcvbnm,./"},
                                      {L"~!@#$%^&*()_+", L"QWERTYUIOP{}|", L"ASDFGHJKL:\"", L"ZXCVBNM<>?"}};
    return (lang == Lang::Ru ? ru : en)[shifted ? 1 : 0][row];
}
inline Key special(const wchar_t* label, int span, WORD vk, bool extended = false, bool repeats = false) {
    Key k;
    k.kind = Kind::Special;
    k.label = label;
    k.span = span;
    k.vk = vk;
    k.extended = extended;
    k.repeats = repeats;
    return k;
}
inline Key modifier(Kind kind, const wchar_t* label, int span, WORD vk, bool extended = false) {
    Key k;
    k.kind = kind;
    k.label = label;
    k.span = span;
    k.vk = vk;
    k.extended = extended;
    return k;
}
// The five rows with their grid columns. A row of letters is laid out from the character strings, so RU and EN share the geometry.
inline std::vector<Row> grid(Lang lang, const Latin* latin = nullptr) {
    static const WORD vks[4][13] = {{VK_OEM_3, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', VK_OEM_MINUS, VK_OEM_PLUS},
                                    {'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', VK_OEM_4, VK_OEM_6, VK_OEM_5},
                                    {'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', VK_OEM_1, VK_OEM_7, 0, 0},
                                    {'Z', 'X', 'C', 'V', 'B', 'N', 'M', VK_OEM_COMMA, VK_OEM_PERIOD, VK_OEM_2, 0, 0, 0}};
    std::vector<Row> out(6);
    auto add = [&](int r, const Key& k) {
        int column = 0;
        for (auto& c : out[r]) column += c.key.span;
        out[r].push_back({k, column});
    };
    auto chars = [&](int r, int row, int span, bool lastWide) {
        auto base = rows(lang, false, row), shifted = rows(lang, true, row);
        int n = (int)wcslen(base);
        bool own = lang == Lang::En && latin && latin->valid;
        for (int i = 0; i < n; ++i) {
            Key k;
            k.kind = Kind::Char;
            k.span = (lastWide && i == n - 1) ? 6 : span;
            k.vk = own && latin->vk[row][i] ? latin->vk[row][i] : vks[row][i];
            k.base = own && latin->base[row][i] ? latin->base[row][i] : base[i];
            k.shifted = own && latin->shifted[row][i] ? latin->shifted[row][i] : shifted[i];
            add(r, k);
        }
    };
    // the top row: Esc, F1-F12 and the block that was missing for editing (Del, Home, End, PgUp, PgDn)
    add(0, special(L"Esc", 4, VK_ESCAPE));
    {
        static const wchar_t* names[12] = {L"F1", L"F2", L"F3", L"F4", L"F5", L"F6", L"F7", L"F8", L"F9", L"F10", L"F11", L"F12"};
        for (int i = 0; i < 12; ++i) add(0, special(names[i], 3, (WORD)(VK_F1 + i)));
    }
    add(0, special(L"Del", 4, VK_DELETE, true, true));
    add(0, special(L"Home", 4, VK_HOME, true));
    add(0, special(L"End", 4, VK_END, true));
    add(0, special(L"PgUp", 4, VK_PRIOR, true, true));
    add(0, special(L"PgDn", 4, VK_NEXT, true, true));
    chars(1, 0, 4, false);
    add(1, special(L"Backspace", 8, VK_BACK, false, true));
    add(2, special(L"Tab", 6, VK_TAB));
    chars(2, 1, 4, true);
    add(3, modifier(Kind::Caps, L"Caps", 5, VK_CAPITAL));
    chars(3, 2, 4, false);
    add(3, special(L"Enter", 11, VK_RETURN));
    add(4, modifier(Kind::Shift, L"Shift", 9, VK_LSHIFT));
    chars(4, 3, 4, false);
    add(4, modifier(Kind::Shift, L"Shift", 11, VK_RSHIFT));
    add(5, modifier(Kind::Ctrl, L"Ctrl", 6, VK_LCONTROL));
    add(5, modifier(Kind::Win, L"Win", 5, VK_LWIN, true));
    add(5, modifier(Kind::Alt, L"Alt", 5, VK_LMENU));
    add(5, special(L"", 24, VK_SPACE));
    add(5, modifier(Kind::Alt, L"Alt", 5, VK_RMENU, true));
    add(5, modifier(Kind::Ctrl, L"Ctrl", 6, VK_RCONTROL, true));
    add(5, special(L"←", 3, VK_LEFT, true, true));
    {
        auto up = special(L"↑", 3, VK_UP, true, true), down = special(L"↓", 3, VK_DOWN, true, true);
        up.stack = 1;
        down.stack = 2;
        add(5, up);
        out[5].push_back({down, out[5].back().column}); // the same column, the lower half
    }
    {
        int column = 0;
        for (auto& c : out[5])
            if (c.key.stack != 2) column += c.key.span;
        out[5].push_back({special(L"→", 3, VK_RIGHT, true, true), column});
    }
    return out;
}
// The character a Char key types in this state (Shift xor Caps for letters, Shift alone for the rest).
inline wchar_t character(const Key& k, const State& s) {
    bool upper = k.letter() ? (s.shift != s.caps) : s.shift;
    return upper ? k.shifted : k.base;
}
inline bool latched(const Key& k, const State& s) {
    switch (k.kind) {
        case Kind::Shift: return s.shift;
        case Kind::Caps: return s.caps;
        case Kind::Ctrl: return s.ctrl;
        case Kind::Alt: return s.alt;
        case Kind::Win: return s.win;
        default: return false;
    }
}
// A key goes down: a modifier only changes the state, anything else yields the strokes and lets the one-shot modifiers go.
inline std::vector<Stroke> press(State& s, const Key& k) {
    switch (k.kind) {
        case Kind::Shift: s.shift = !s.shift; return {};
        case Kind::Caps: s.caps = !s.caps; return {};
        case Kind::Ctrl: s.ctrl = !s.ctrl; return {};
        case Kind::Alt: s.alt = !s.alt; return {};
        case Kind::Win: s.win = !s.win; return {};
        default: break;
    }
    std::vector<Stroke> out;
    bool chord = s.ctrl || s.alt || s.win;
    if (k.kind == Kind::Char && !chord) {
        wchar_t ch = character(k, s);
        out.push_back({0, ch, false, true, false});
        out.push_back({0, ch, true, true, false});
    } else {
        std::vector<WORD> held;
        if (s.ctrl) held.push_back(VK_CONTROL);
        if (s.alt) held.push_back(VK_MENU);
        if (s.win) held.push_back(VK_LWIN);
        if (s.shift) held.push_back(VK_SHIFT);
        for (auto vk : held) out.push_back({vk, 0, false, false, vk == VK_LWIN});
        out.push_back({k.vk, 0, false, false, k.extended});
        out.push_back({k.vk, 0, true, false, k.extended});
        for (auto it = held.rbegin(); it != held.rend(); ++it) out.push_back({*it, 0, true, false, *it == VK_LWIN});
    }
    s.shift = s.ctrl = s.alt = s.win = false;
    return out;
}
} // namespace osk
