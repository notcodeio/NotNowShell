#pragma once
// Unit checks for text_field.hpp (the launcher's own search field).
#include "../src/text_field.hpp"

template <class Check> void runTextFieldTests(Check check) {
    using textfield::Field;
    {   // typing, caret, selection
        Field f;
        check(f.insert(L"hello") && f.text == L"hello" && f.caret == 5 && f.anchor == 5, "typing appends at the caret");
        f.left(false, false);
        f.left(false, false);
        f.insert(L"X");
        check(f.text == L"helXlo" && f.caret == 4, "typing inserts at the caret");
        f.home(true);
        check(f.hasSelection() && f.selected() == L"helX" && f.anchor == 4 && f.caret == 0, "Shift+Home selects to the start");
        f.insert(L"Y");
        check(f.text == L"Ylo" && f.caret == 1 && !f.hasSelection(), "typing replaces the selection");
        f.selectAll();
        check(f.selected() == L"Ylo", "select all");
        f.right(false, false);
        check(!f.hasSelection() && f.caret == 3, "Right collapses a selection to its end");
        f.selectAll();
        f.left(false, false);
        check(!f.hasSelection() && f.caret == 0, "Left collapses a selection to its start");
        check(!f.backspace(), "Backspace at the start is a no-op");
        check(f.del(false), "Delete removes the character after the caret");
        check(f.text == L"lo", "Delete removes the character after the caret");
    }
    {   // deleting
        Field f;
        f.setText(L"one two  three");
        check(f.caret == 14, "setText puts the caret at the end");
        f.backspace(true);
        check(f.text == L"one two  ", "Ctrl+Backspace deletes the word before");
        f.backspace(true);
        check(f.text == L"one ", "Ctrl+Backspace skips the spaces then the word");
        f.moveTo(0, false);
        f.del(true);
        check(f.text.empty(), "Ctrl+Delete removes the word and the spaces behind it");
        f.setText(L"abc");
        f.selectAll();
        check(f.backspace() && f.text.empty() && f.caret == 0, "Backspace on a selection deletes it");
        check(!f.backspace() && !f.del(), "empty field: nothing to delete");
    }
    {   // word moves
        Field f;
        f.setText(L"foo.bar baz");
        f.moveTo(0, false);
        f.right(false, true);
        check(f.caret == 3 + 1, "Ctrl+Right goes past the word and the punctuation behind it");
        f.right(false, true);
        check(f.caret == 8, "Ctrl+Right again");
        f.left(false, true);
        check(f.caret == 4, "Ctrl+Left goes to the start of the word");
        f.finish(true);
        check(f.selected() == L"bar baz", "Shift+End selects to the end");
        f.moveTo(5, false);
        f.selectWordAt(5);
        check(f.selected() == L"bar", "double click selects the word");
        f.selectWordAt(3);
        check(f.selected() == L".", "double click on punctuation selects the run of it");
        f.selectWordAt(11);
        check(f.selected() == L"baz", "double click at the end selects the last word");
    }
    {   // surrogate pairs and control characters
        Field f;
        std::wstring smile = L"a\xD83D\xDE00" L"b";
        f.setText(smile);
        f.left(false, false);
        f.left(false, false);
        check(f.caret == 1, "the caret never lands inside a surrogate pair (left)");
        f.right(false, false);
        check(f.caret == 3, "the caret jumps over a surrogate pair (right)");
        f.backspace();
        check(f.text == L"ab", "Backspace removes a whole pair");
        f.setText(L"x");
        f.insert(L"a\r\nb\tc\x01" L"d");
        check(f.text == L"xa b cd", "line breaks and tabs become spaces, control characters vanish");
        f.setText(L"");
        f.insert(L"\r\n");
        check(f.text.empty(), "a paste of only line breaks adds nothing");
    }
    {   // limit
        Field f;
        f.limit = 5;
        f.insert(L"abcdefgh");
        check(f.text == L"abcde", "the limit cuts a paste");
        check(!f.insert(L"z") && f.text == L"abcde", "no room: nothing is added");
        f.selectAll();
        check(f.insert(L"12") && f.text == L"12", "a selection frees room");
        f.limit = 2;
        f.setText(L"ab");
        f.selectAll();
        f.insert(L"\xD83D\xDE00" L"x"); // pair + x does not fit in 2 units after the pair: never half a pair
        check(f.text == L"\xD83D\xDE00", "a pair that just fits is kept whole");
        f.limit = 1;
        f.setText(L"");
        f.insert(L"\xD83D\xDE00");
        check(f.text.empty(), "half a pair is never inserted");
    }
}
