#pragma once
// Model of a one-line text field: text, caret, selection and the editing commands, with no window or drawing code
// (unit-tested). The glass launcher uses it instead of a native EDIT control, which cannot sit on a composition-only
// window. Indices are UTF-16 code units; the caret never splits a surrogate pair. `anchor` is the fixed end of the
// selection, `caret` the moving one (equal: no selection).
#include <algorithm>
#include <cwctype>
#include <string>
namespace textfield {
inline bool highSurrogate(wchar_t c) { return c >= 0xD800 && c <= 0xDBFF; }
inline bool lowSurrogate(wchar_t c) { return c >= 0xDC00 && c <= 0xDFFF; }
inline bool wordChar(wchar_t c) { return std::iswalnum(c) || c == L'_' || highSurrogate(c) || lowSurrogate(c); }
inline size_t previous(const std::wstring& t, size_t at) {
    if (at == 0) return 0;
    --at;
    if (at > 0 && lowSurrogate(t[at]) && highSurrogate(t[at - 1])) --at;
    return at;
}
inline size_t next(const std::wstring& t, size_t at) {
    if (at >= t.size()) return t.size();
    size_t n = at + 1;
    if (n < t.size() && highSurrogate(t[at]) && lowSurrogate(t[n])) ++n;
    return n;
}
// Start of the word before `at` (Ctrl+Left): skips spaces and punctuation, then the word.
inline size_t previousWord(const std::wstring& t, size_t at) {
    while (at > 0 && !wordChar(t[at - 1])) --at;
    while (at > 0 && wordChar(t[at - 1])) --at;
    return at;
}
// End of the word after `at` (Ctrl+Right, like the Windows edit control: past the word and the spaces behind it).
inline size_t nextWord(const std::wstring& t, size_t at) {
    while (at < t.size() && wordChar(t[at])) ++at;
    while (at < t.size() && !wordChar(t[at])) ++at;
    return at;
}
struct Field {
    std::wstring text;
    size_t caret = 0, anchor = 0;
    size_t limit = 1024; // characters; a paste beyond it is cut
    bool hasSelection() const { return caret != anchor; }
    size_t begin() const { return std::min(caret, anchor); }
    size_t end() const { return std::max(caret, anchor); }
    std::wstring selected() const { return text.substr(begin(), end() - begin()); }
    void setText(const std::wstring& value) {
        text = value.substr(0, limit);
        caret = anchor = text.size();
    }
    void clear() { text.clear(), caret = anchor = 0; }
    void selectAll() {
        anchor = 0;
        caret = text.size();
    }
    // Control characters have no place in a one-line field: line breaks and tabs become spaces, the rest is dropped.
    static std::wstring clean(const std::wstring& value) {
        std::wstring out;
        for (auto c : value) {
            if (c == L'\r' || c == L'\n' || c == L'\t') {
                if (!out.empty() && out.back() != L' ') out += L' ';
            } else if (c >= 32 && c != 0x7F)
                out += c;
        }
        return out;
    }
    // Replaces the selection (or inserts at the caret). Returns true when the text changed.
    bool insert(const std::wstring& value) {
        auto add = clean(value);
        size_t room = limit > text.size() - (end() - begin()) ? limit - (text.size() - (end() - begin())) : 0;
        if (add.size() > room) {
            add.resize(room);
            if (!add.empty() && highSurrogate(add.back())) add.pop_back(); // never end on half a pair
        }
        if (add.empty() && !hasSelection()) return false;
        size_t at = begin();
        text.replace(at, end() - at, add);
        caret = anchor = at + add.size();
        return true;
    }
    bool backspace(bool word = false) {
        if (hasSelection()) return insert(L"");
        if (caret == 0) return false;
        size_t to = word ? previousWord(text, caret) : previous(text, caret);
        text.erase(to, caret - to);
        caret = anchor = to;
        return true;
    }
    bool del(bool word = false) {
        if (hasSelection()) return insert(L"");
        if (caret >= text.size()) return false;
        size_t to = word ? nextWord(text, caret) : next(text, caret);
        text.erase(caret, to - caret);
        anchor = caret;
        return true;
    }
    // Moves the caret; `extend` (Shift) keeps the anchor. Without Shift a selection collapses to the edge in the move's direction.
    void moveTo(size_t at, bool extend) {
        caret = std::min(at, text.size());
        if (!extend) anchor = caret;
    }
    void left(bool extend, bool word) {
        if (!extend && hasSelection()) return moveTo(begin(), false);
        moveTo(word ? previousWord(text, caret) : previous(text, caret), extend);
    }
    void right(bool extend, bool word) {
        if (!extend && hasSelection()) return moveTo(end(), false);
        moveTo(word ? nextWord(text, caret) : next(text, caret), extend);
    }
    void home(bool extend) { moveTo(0, extend); }
    void finish(bool extend) { moveTo(text.size(), extend); }
    // Double click: the word under `at` (or the run of spaces/punctuation there).
    void selectWordAt(size_t at) {
        at = std::min(at, text.size());
        size_t from = at, to = at;
        bool inWord = at < text.size() && wordChar(text[at]);
        if (at == text.size() && at > 0) inWord = wordChar(text[at - 1]);
        while (from > 0 && wordChar(text[from - 1]) == inWord) --from;
        while (to < text.size() && wordChar(text[to]) == inWord) ++to;
        anchor = from;
        caret = to;
    }
};
} // namespace textfield
