#pragma once
// Unit checks for keyboard_model.hpp (the on-screen keyboard).
#include "../src/keyboard_model.hpp"

template <class Check> void runKeyboardTests(Check check) {
    using namespace osk;
    for (auto lang : {Lang::Ru, Lang::En}) {
        auto rows = grid(lang);
        bool ok = rows.size() == 5;
        for (auto& row : rows) {
            int edge = 0;
            for (auto& cell : row) {
                if (cell.key.stack == 2) { // the lower half stands under the upper one: same column, same width
                    ok = ok && &cell != &row.front() && (&cell - 1)->key.stack == 1 && (&cell - 1)->column == cell.column;
                    continue;
                }
                ok = ok && cell.column == edge && cell.key.span > 0;
                edge = cell.column + cell.key.span;
            }
            ok = ok && edge == Columns;
        }
        check(ok, "keyboard: every row of both layouts fills exactly the 60 grid columns, keys side by side without gaps");
        int characters = 0;
        for (auto& row : rows)
            for (auto& cell : row)
                if (cell.key.kind == Kind::Char) {
                    ++characters;
                    ok = ok && cell.key.base && cell.key.shifted && cell.key.vk;
                }
        check(ok && characters == 13 + 13 + 11 + 10, "keyboard: 47 character keys, each with a character, its shifted one and a physical key");
    }
    auto ru = grid(Lang::Ru), en = grid(Lang::En);
    check(ru[1][1].key.base == L'й' && ru[1][1].key.vk == 'Q' && en[1][1].key.base == L'q' && en[1][1].key.vk == 'Q',
          "keyboard: RU and EN put the same physical key in the same place");

    State s;
    Key a = ru[2][1].key; // ф
    auto plain = press(s, a);
    check(plain.size() == 2 && plain[0].unicode && plain[0].ch == L'ф' && !plain[0].up && plain[1].up && plain[1].ch == L'ф',
          "keyboard: a letter is typed as the character itself (Cyrillic needs no Windows layout switch)");
    Key shift = grid(Lang::Ru)[3][0].key;
    check(press(s, shift).empty() && s.shift && latched(shift, s), "keyboard: Shift is latched by a tap and sends nothing yet");
    auto upper = press(s, a);
    check(upper[0].ch == L'Ф' && !s.shift, "keyboard: one-shot Shift capitalises the next letter and lets go");
    Key caps = grid(Lang::Ru)[2][0].key;
    press(s, caps);
    Key one = ru[0][1].key; // 1
    check(press(s, a)[0].ch == L'Ф' && press(s, one)[0].ch == L'1' && s.caps, "keyboard: Caps capitalises letters only and stays on");
    press(s, shift);
    check(press(s, a)[0].ch == L'ф' && s.caps, "keyboard: Shift with Caps gives a small letter again");
    press(s, caps);
    press(s, shift);
    check(press(s, one)[0].ch == L'!' && press(s, ru[0][0].key)[0].ch == L'ё', "keyboard: Shift changes the digit row, the next press is plain again");

    State chord;
    Key ctrl = grid(Lang::En)[4][0].key;
    press(chord, ctrl);
    auto copy = press(chord, en[3][3].key); // C
    check(copy.size() == 4 && copy[0].vk == VK_CONTROL && !copy[0].up && copy[1].vk == 'C' && !copy[1].up && copy[2].vk == 'C' && copy[2].up &&
              copy[3].vk == VK_CONTROL && copy[3].up && !chord.ctrl,
          "keyboard: with Ctrl latched a key is sent as the physical key, so Ctrl+C works on a RU layout too");
    State win;
    press(win, grid(Lang::Ru)[4][1].key);
    auto start = press(win, en[2][3].key);
    check(start[0].vk == VK_LWIN && start[0].extended && start[1].vk == 'D', "keyboard: Win is an extended key");

    State arrows;
    Key left = grid(Lang::En)[4][6].key;
    check(left.vk == VK_LEFT && left.repeats && left.extended, "keyboard: the arrows repeat and are extended keys");
    press(arrows, shift);
    auto select = press(arrows, left);
    check(select.size() == 4 && select[0].vk == VK_SHIFT && select[1].vk == VK_LEFT && select[1].extended && select[3].vk == VK_SHIFT && select[3].up,
          "keyboard: Shift with an arrow selects");
    Key space = grid(Lang::En)[4][3].key, back = grid(Lang::En)[0][13].key;
    check(space.vk == VK_SPACE && space.span == 24 && press(arrows, space)[0].vk == VK_SPACE && back.vk == VK_BACK && back.repeats,
          "keyboard: Space and Backspace are keys of their own (Backspace repeats)");
}
