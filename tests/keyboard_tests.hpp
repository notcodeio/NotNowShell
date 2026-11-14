#pragma once
// Unit checks for keyboard_model.hpp (the on-screen keyboard).
#include "../src/keyboard_model.hpp"

template <class Check> void runKeyboardTests(Check check) {
    using namespace osk;
    for (auto lang : {Lang::Ru, Lang::En}) {
        auto rows = grid(lang);
        bool ok = rows.size() == 6;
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
    check(ru[2][1].key.base == L'й' && ru[2][1].key.vk == 'Q' && en[2][1].key.base == L'q' && en[2][1].key.vk == 'Q',
          "keyboard: RU and EN put the same physical key in the same place");

    State s;
    Key a = ru[3][1].key; // ф
    auto plain = press(s, a);
    check(plain.size() == 2 && plain[0].unicode && plain[0].ch == L'ф' && !plain[0].up && plain[1].up && plain[1].ch == L'ф',
          "keyboard: a letter is typed as the character itself (Cyrillic needs no Windows layout switch)");
    Key shift = grid(Lang::Ru)[4][0].key;
    check(press(s, shift).empty() && s.shift && latched(shift, s), "keyboard: Shift is latched by a tap and sends nothing yet");
    auto upper = press(s, a);
    check(upper[0].ch == L'Ф' && !s.shift, "keyboard: one-shot Shift capitalises the next letter and lets go");
    Key caps = grid(Lang::Ru)[3][0].key;
    press(s, caps);
    Key one = ru[1][1].key; // 1
    check(press(s, a)[0].ch == L'Ф' && press(s, one)[0].ch == L'1' && s.caps, "keyboard: Caps capitalises letters only and stays on");
    press(s, shift);
    check(press(s, a)[0].ch == L'ф' && s.caps, "keyboard: Shift with Caps gives a small letter again");
    press(s, caps);
    press(s, shift);
    check(press(s, one)[0].ch == L'!' && press(s, ru[1][0].key)[0].ch == L'ё', "keyboard: Shift changes the digit row, the next press is plain again");

    State chord;
    Key ctrl = grid(Lang::En)[5][0].key;
    press(chord, ctrl);
    auto copy = press(chord, en[4][3].key); // C
    check(copy.size() == 4 && copy[0].vk == VK_CONTROL && !copy[0].up && copy[1].vk == 'C' && !copy[1].up && copy[2].vk == 'C' && copy[2].up &&
              copy[3].vk == VK_CONTROL && copy[3].up && !chord.ctrl,
          "keyboard: with Ctrl latched a key is sent as the physical key, so Ctrl+C works on a RU layout too");
    State win;
    press(win, grid(Lang::Ru)[5][1].key);
    auto start = press(win, en[3][3].key);
    check(start[0].vk == VK_LWIN && start[0].extended && start[1].vk == 'D', "keyboard: Win is an extended key");

    State arrows;
    Key left = grid(Lang::En)[5][6].key;
    check(left.vk == VK_LEFT && left.repeats && left.extended, "keyboard: the arrows repeat and are extended keys");
    press(arrows, shift);
    auto select = press(arrows, left);
    check(select.size() == 4 && select[0].vk == VK_SHIFT && select[1].vk == VK_LEFT && select[1].extended && select[3].vk == VK_SHIFT && select[3].up,
          "keyboard: Shift with an arrow selects");
    Key space = grid(Lang::En)[5][3].key, back = grid(Lang::En)[1][13].key;
    check(space.vk == VK_SPACE && space.span == 24 && press(arrows, space)[0].vk == VK_SPACE && back.vk == VK_BACK && back.repeats,
          "keyboard: Space and Backspace are keys of their own (Backspace repeats)");

    // the top row: Esc, F1-F12 and the editing block
    auto top = grid(Lang::En)[0];
    bool all = top.size() == 18 && top[0].key.vk == VK_ESCAPE;
    for (int i = 0; i < 12; ++i) all = all && top[1 + i].key.vk == VK_F1 + i;
    check(all && top[13].key.vk == VK_DELETE && top[14].key.vk == VK_HOME && top[15].key.vk == VK_END && top[16].key.vk == VK_PRIOR &&
              top[17].key.vk == VK_NEXT && top[13].key.extended && top[0].key.kind == Kind::Special,
          "keyboard: Esc, F1-F12, Del, Home, End, PgUp and PgDn are keys (the editing block is extended keys)");
    auto home = press(arrows, top[14].key);
    check(home.size() == 2 && home[0].vk == VK_HOME && home[0].extended && !home[0].unicode, "keyboard: Home is sent as the key itself");
    // a Latin Windows layout (German): the EN layout takes its characters and the physical keys of its positions
    Latin german;
    german.valid = true;
    german.base[1][5] = L'z';
    german.shifted[1][5] = L'Z';
    german.vk[1][5] = 'Z';
    State de;
    de.lang = Lang::En;
    de.latin = &german;
    auto deRows = grid(Lang::En, &german);
    check(deRows[2][6].key.base == L'z' && deRows[2][6].key.shifted == L'Z' && deRows[2][6].key.vk == 'Z' && deRows[2][1].key.base == L'q' &&
              grid(Lang::Ru, &german)[2][6].key.base == L'н',
          "keyboard: the EN layout takes the letters of a Windows layout where it knows them (Y and Z swapped on German), RU is unchanged");
}
