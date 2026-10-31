#pragma once
// Pure part of NotNow Terminal (NotNowTerminal.exe, src/terminal.cpp): the screen model that a stream of VT bytes (what ConPTY
// writes) is fed into, and the bytes a key or a mouse event turns into. No window, no Windows calls: tests/terminal.cpp runs it.
// A cell is 12 bytes: the character and its flags share one word (a code point needs 21 bits), the colours are tagged words.
// Shortcuts (each is a known limit): tab stops are fixed every 8 columns; no reflow of wrapped lines on resize (ConPTY repaints
// the screen itself); a zero-width character (combining mark, joiner) is dropped instead of being joined to its base cell.
#include <algorithm>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>
namespace tvt {
constexpr uint32_t CharMask = 0x1FFFFF, Bold = 1u << 21, Italic = 1u << 22, Underline = 1u << 23, Inverse = 1u << 24, Wide = 1u << 25,
                   Tail = 1u << 26, Strike = 1u << 27, Dim = 1u << 28, Wrapped = 1u << 29;
constexpr uint32_t PaletteTag = 0x01000000, RgbTag = 0x02000000; // fg/bg: 0 = the theme's colour, tag|index, tag|0xRRGGBB
struct Cell {
    uint32_t ch = ' ', fg = 0, bg = 0;
};
// Columns a character takes: 0 (combining), 2 (CJK, emoji) or 1.
inline int width(uint32_t c) {
    if (c < 0x300) return 1;
    if ((c <= 0x36F) || (c >= 0x200B && c <= 0x200F) || (c >= 0xFE00 && c <= 0xFE0F) || c == 0xFEFF || (c >= 0x20D0 && c <= 0x20FF)) return 0;
    if ((c >= 0x1100 && c <= 0x115F) || (c >= 0x2E80 && c <= 0xA4CF && c != 0x303F) || (c >= 0xAC00 && c <= 0xD7A3) ||
        (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFE30 && c <= 0xFE6F) || (c >= 0xFF00 && c <= 0xFF60) || (c >= 0xFFE0 && c <= 0xFFE6) ||
        (c >= 0x1F300 && c <= 0x1F64F) || (c >= 0x1F680 && c <= 0x1F6FF) || (c >= 0x1F900 && c <= 0x1F9FF) ||
        (c >= 0x1FA70 && c <= 0x1FAFF) || (c >= 0x20000 && c <= 0x3FFFD))
        return 2;
    static const uint16_t emoji[] = {0x231A, 0x231B, 0x23E9, 0x23EA, 0x23EB, 0x23EC, 0x23F0, 0x23F3, 0x25FD, 0x25FE, 0x2614, 0x2615, 0x267F, 0x2693,
                                     0x26A1, 0x26AA, 0x26AB, 0x26BD, 0x26BE, 0x26C4, 0x26C5, 0x26CE, 0x26D4, 0x26EA, 0x26F2, 0x26F3, 0x26F5, 0x26FA,
                                     0x26FD, 0x2705, 0x270A, 0x270B, 0x2728, 0x274C, 0x274E, 0x2753, 0x2754, 0x2755, 0x2757, 0x2795, 0x2796, 0x2797,
                                     0x27B0, 0x27BF, 0x2B1B, 0x2B1C, 0x2B50, 0x2B55};
    if (c <= 0xFFFF && ((c >= 0x2648 && c <= 0x2653) || std::binary_search(std::begin(emoji), std::end(emoji), (uint16_t)c))) return 2;
    return 1;
}
class Screen {
public:
    int cols, rows;
    std::vector<Cell> cells;           // the visible grid, rows * cols
    std::deque<std::vector<Cell>> history; // scrolled-off lines of the main screen, trailing blanks cut
    size_t maxHistory = 5000;
    size_t added = 0;                  // lines that went to history since the window last looked (it keeps a scrolled view still)
    int cx = 0, cy = 0, cursorStyle = 0;
    bool wrapNext = false, autowrap = true, cursorVisible = true, appCursor = false, bracketed = false, alt = false, mouseSgr = false;
    int mouse = 0;                     // 0 off, 1000 press and release, 1002 plus drag, 1003 plus all motion
    std::string title, reply;          // reply: answers to queries (cursor position, device attributes) for the window to send back
    bool titleChanged = false;
    Screen(int c, int r) : cols(std::max(c, 1)), rows(std::max(r, 1)), bot(std::max(r, 1) - 1) { cells.assign((size_t)cols * rows, Cell{}); }
    void feed(const char* p, size_t n) {
        for (size_t i = 0; i < n; ++i) byte((unsigned char)p[i]);
    }
    // Line `abs` counted from the oldest history line; the grid starts at history.size(). `len` = cells it has.
    const Cell* row(size_t abs, int& len) const {
        if (abs < history.size()) {
            len = (int)history[abs].size();
            return history[abs].data();
        }
        len = cols;
        return &cells[std::min(abs - history.size(), (size_t)rows - 1) * cols];
    }
    void resize(int nc, int nr) {
        nc = std::max(nc, 1);
        nr = std::max(nr, 1);
        if (nc == cols && nr == rows) return;
        int shift = 0, pull = 0;
        if (nr < rows) {
            shift = std::max(0, cy - (nr - 1));
            for (int y = 0; y < shift; ++y)
                if (!alt) pushHistory(&cells[(size_t)y * cols]);
        } else if (nr > rows && !alt)
            pull = (int)std::min<size_t>(history.size(), (size_t)(nr - rows));
        std::vector<Cell> grid((size_t)nc * nr, Cell{});
        for (int k = 0; k < pull; ++k) { // lines come back from history above the old rows
            auto& line = history[history.size() - pull + k];
            std::copy(line.begin(), line.begin() + std::min<size_t>(line.size(), nc), grid.begin() + (size_t)k * nc);
        }
        for (int y = 0; y < std::min(rows - shift, nr - pull); ++y)
            std::copy_n(cells.begin() + (size_t)(y + shift) * cols, std::min(cols, nc), grid.begin() + (size_t)(y + pull) * nc);
        for (int k = 0; k < pull; ++k) history.pop_back();
        if (!other.empty()) { // the grid that is not shown (the main screen while an application owns the alternate one)
            std::vector<Cell> o((size_t)nc * nr, Cell{});
            for (int y = 0; y < std::min(rows, nr); ++y) std::copy_n(other.begin() + (size_t)y * cols, std::min(cols, nc), o.begin() + (size_t)y * nc);
            other.swap(o);
        }
        cells.swap(grid);
        cy = std::min(cy - shift + pull, nr - 1);
        cx = std::min(cx, nc - 1);
        cols = nc;
        rows = nr;
        top = 0;
        bot = nr - 1;
        wrapNext = false;
    }

private:
    enum State { Ground, Esc, EscSkip, Csi, Osc, OscEsc, Str, StrEsc } state = Ground;
    int top = 0, bot;
    uint32_t flags = 0, fg = 0, bg = 0;
    int savedX = 0, savedY = 0;
    uint32_t savedFlags = 0, savedFg = 0, savedBg = 0;
    std::vector<Cell> other;
    int need = 0;
    uint32_t cp = 0;
    std::vector<int> params;
    int cur = -1;
    unsigned char priv = 0, inter = 0;
    std::string str;

    Cell blank() const { return Cell{' ', 0, bg}; }
    Cell& at(int x, int y) { return cells[(size_t)y * cols + x]; }
    Cell* rowp(int y) { return cells.data() + (size_t)y * cols; }
    int arg(size_t i, int def) const { return i < params.size() && params[i] > 0 ? params[i] : def; }
    int raw(size_t i) const { return i < params.size() ? std::max(params[i], 0) : 0; }
    void fill(int x0, int x1, int y) { // [x0, x1) of row y
        for (int x = std::max(x0, 0); x < std::min(x1, cols); ++x) at(x, y) = blank();
    }
    void pushHistory(const Cell* line) {
        int n = cols;
        while (n > 0 && line[n - 1].ch == ' ' && line[n - 1].bg == 0) --n;
        history.emplace_back(line, line + n);
        ++added;
        if (history.size() > maxHistory) history.pop_front();
    }
    void scrollUp(int n) {
        n = std::min(n, bot - top + 1);
        for (int i = 0; i < n; ++i) {
            if (!alt && top == 0) pushHistory(&at(0, 0));
            std::move(cells.begin() + (size_t)(top + 1) * cols, cells.begin() + (size_t)(bot + 1) * cols, cells.begin() + (size_t)top * cols);
            fill(0, cols, bot);
        }
    }
    void scrollDown(int n) {
        n = std::min(n, bot - top + 1);
        for (int i = 0; i < n; ++i) {
            std::move_backward(cells.begin() + (size_t)top * cols, cells.begin() + (size_t)bot * cols, cells.begin() + (size_t)(bot + 1) * cols);
            fill(0, cols, top);
        }
    }
    void lineFeed() {
        if (cy == bot) scrollUp(1);
        else if (cy < rows - 1) ++cy;
    }
    void reverseIndex() {
        if (cy == top) scrollDown(1);
        else if (cy > 0) --cy;
    }
    void saveCursor() { savedX = cx, savedY = cy, savedFlags = flags, savedFg = fg, savedBg = bg; }
    void restoreCursor() {
        cx = std::min(savedX, cols - 1), cy = std::min(savedY, rows - 1), flags = savedFlags, fg = savedFg, bg = savedBg;
        wrapNext = false;
    }
    void reset() {
        flags = fg = bg = 0;
        top = 0, bot = rows - 1, cx = cy = 0, wrapNext = false;
        autowrap = cursorVisible = true;
        appCursor = bracketed = mouseSgr = false;
        mouse = 0;
        cursorStyle = 0;
        if (alt) leaveAlt(false);
        cells.assign((size_t)cols * rows, Cell{});
    }
    void enterAlt(bool save) {
        if (alt) return;
        if (save) saveCursor();
        alt = true;
        other = std::move(cells);
        cells.assign((size_t)cols * rows, blank());
    }
    void leaveAlt(bool restore) {
        if (!alt) return;
        alt = false;
        cells = std::move(other);
        other = {};
        if (restore) restoreCursor();
    }
    // Writing over half of a wide character blanks the other half.
    void clearWideAt(int x, int y) {
        Cell& c = at(x, y);
        if ((c.ch & Tail) && x > 0) at(x - 1, y) = blank();
        if ((c.ch & Wide) && x + 1 < cols) at(x + 1, y) = blank();
    }
    void put(uint32_t c) {
        int w = width(c);
        if (!w) return;
        if (wrapNext) {
            if (autowrap) {
                at(cols - 1, cy).ch |= Wrapped;
                cx = 0;
                lineFeed();
            }
            wrapNext = false;
        }
        if (w == 2 && cx == cols - 1) { // a wide character does not fit in the last column
            if (!autowrap) return;
            clearWideAt(cx, cy);
            at(cx, cy) = blank();
            at(cx, cy).ch |= Wrapped;
            cx = 0;
            lineFeed();
        }
        clearWideAt(cx, cy);
        uint32_t f = flags & ~(Wide | Tail | Wrapped);
        at(cx, cy) = Cell{c | f | (w == 2 ? Wide : 0u), fg, bg};
        if (w == 2) {
            clearWideAt(cx + 1, cy);
            at(cx + 1, cy) = Cell{' ' | f | Tail, fg, bg};
        }
        cx += w;
        if (cx >= cols) cx = cols - 1, wrapNext = true;
    }
    void control(unsigned char c) {
        switch (c) {
        case 0x1B: state = Esc; break;
        case 0x08: if (cx > 0) --cx; wrapNext = false; break;
        case 0x09: cx = std::min(cols - 1, (cx / 8 + 1) * 8); wrapNext = false; break;
        case 0x0A: case 0x0B: case 0x0C: lineFeed(); wrapNext = false; break;
        case 0x0D: cx = 0; wrapNext = false; break;
        }
    }
    void byte(unsigned char c) {
        switch (state) {
        case Ground: ground(c); break;
        case Esc: esc(c); break;
        case EscSkip: state = Ground; break;
        case Csi: csi(c); break;
        case Osc:
            if (c == 0x07) endOsc();
            else if (c == 0x1B) state = OscEsc;
            else if (str.size() < 2048) str += (char)c;
            break;
        case OscEsc:
            if (c == '\\') endOsc();
            else state = Ground;
            break;
        case Str: state = c == 0x1B ? StrEsc : c == 0x07 ? Ground : Str; break;
        case StrEsc: state = c == '\\' ? Ground : c == 0x1B ? StrEsc : Str; break;
        }
    }
    void ground(unsigned char c) {
        if (need) {
            if ((c & 0xC0) == 0x80) {
                cp = (cp << 6) | (c & 0x3F);
                if (!--need) put(cp > 0x10FFFF || (cp >= 0xD800 && cp < 0xE000) ? 0xFFFD : cp);
                return;
            }
            need = 0;
            put(0xFFFD);
        }
        if (c < 0x20) control(c);
        else if (c < 0x7F) put(c);
        else if (c == 0x7F) return;
        else if (c >= 0xC2 && c <= 0xDF) need = 1, cp = c & 0x1F;
        else if (c >= 0xE0 && c <= 0xEF) need = 2, cp = c & 0x0F;
        else if (c >= 0xF0 && c <= 0xF4) need = 3, cp = c & 0x07;
        else put(0xFFFD);
    }
    void esc(unsigned char c) {
        state = Ground;
        switch (c) {
        case '[': state = Csi; params.clear(); cur = -1; priv = inter = 0; break;
        case ']': state = Osc; str.clear(); break;
        case 'P': case 'X': case '^': case '_': state = Str; break;
        case '7': saveCursor(); break;
        case '8': restoreCursor(); break;
        case 'D': lineFeed(); break;
        case 'E': cx = 0; lineFeed(); break;
        case 'M': reverseIndex(); break;
        case 'c': reset(); break;
        case '(': case ')': case '*': case '+': case '#': case '%': case ' ': state = EscSkip; break; // charset and similar: one more byte
        case 0x1B: state = Esc; break;
        }
    }
    void endOsc() {
        state = Ground;
        if (str.size() > 2 && (str[0] == '0' || str[0] == '2') && str[1] == ';') title = str.substr(2), titleChanged = true;
    }
    void csi(unsigned char c) {
        if (c >= '0' && c <= '9') cur = std::min((cur < 0 ? 0 : cur) * 10 + (c - '0'), 65535);
        else if (c == ';' || c == ':') {
            if (params.size() < 32) params.push_back(cur);
            cur = -1;
        } else if (c >= 0x3C && c <= 0x3F) priv = c;
        else if (c >= 0x20 && c <= 0x2F) inter = c;
        else if (c >= 0x40 && c <= 0x7E) {
            if ((cur >= 0 || !params.empty()) && params.size() < 32) params.push_back(cur);
            state = Ground;
            dispatch(c);
        } else if (c == 0x1B) state = Esc;
        else if (c < 0x20) control(c);
    }
    void setMode(int mode, bool on) {
        switch (mode) {
        case 1: appCursor = on; break;
        case 7: autowrap = on; break;
        case 25: cursorVisible = on; break;
        case 47: case 1047: on ? enterAlt(false) : leaveAlt(false); break;
        case 1049: on ? enterAlt(true) : leaveAlt(true); break;
        case 2004: bracketed = on; break;
        case 1000: case 1002: case 1003: mouse = on ? mode : (mouse == mode ? 0 : mouse); break;
        case 1006: mouseSgr = on; break;
        }
    }
    void sgr() {
        if (params.empty()) params.push_back(0);
        for (size_t i = 0; i < params.size(); ++i) {
            int v = std::max(params[i], 0);
            auto extended = [&](uint32_t& target) {
                int kind = i + 1 < params.size() ? params[i + 1] : 0;
                if (kind == 5 && i + 2 < params.size()) target = PaletteTag | (uint32_t)(params[i + 2] & 255), i += 2;
                else if (kind == 2) {
                    if (i + 5 < params.size() && params[i + 2] < 0) ++i; // 38:2::r:g:b carries an empty colour-space slot
                    if (i + 4 < params.size())
                        target = RgbTag | ((uint32_t)(params[i + 2] & 255) << 16) | ((uint32_t)(params[i + 3] & 255) << 8) | (uint32_t)(params[i + 4] & 255), i += 4;
                    else i = params.size();
                } else i = params.size();
            };
            if (v == 0) flags = fg = bg = 0;
            else if (v == 1) flags |= Bold;
            else if (v == 2) flags |= Dim;
            else if (v == 3) flags |= Italic;
            else if (v == 4) flags |= Underline;
            else if (v == 7) flags |= Inverse;
            else if (v == 9) flags |= Strike;
            else if (v == 22) flags &= ~(Bold | Dim);
            else if (v == 23) flags &= ~Italic;
            else if (v == 24) flags &= ~Underline;
            else if (v == 27) flags &= ~Inverse;
            else if (v == 29) flags &= ~Strike;
            else if (v >= 30 && v <= 37) fg = PaletteTag | (uint32_t)(v - 30);
            else if (v == 38) extended(fg);
            else if (v == 39) fg = 0;
            else if (v >= 40 && v <= 47) bg = PaletteTag | (uint32_t)(v - 40);
            else if (v == 48) extended(bg);
            else if (v == 49) bg = 0;
            else if (v >= 90 && v <= 97) fg = PaletteTag | (uint32_t)(v - 90 + 8);
            else if (v >= 100 && v <= 107) bg = PaletteTag | (uint32_t)(v - 100 + 8);
        }
    }
    void dispatch(unsigned char c) {
        if (priv == '?') {
            if (c == 'h' || c == 'l')
                for (int p : params) setMode(p, c == 'h');
            return;
        }
        if (priv == '>') {
            if (c == 'c') reply += "\x1b[>0;10;1c";
            return;
        }
        if (priv) return;
        if (inter == ' ') {
            if (c == 'q') cursorStyle = raw(0);
            return;
        }
        if (inter == '!') {
            if (c == 'p') reset();
            return;
        }
        if (inter) return;
        if (c == 'm') return sgr();
        wrapNext = false;
        int n = arg(0, 1);
        switch (c) {
        case 'A': cy = std::max(cy - n, cy >= top ? top : 0); break;
        case 'B': case 'e': cy = std::min(cy + n, cy <= bot ? bot : rows - 1); break;
        case 'C': case 'a': cx = std::min(cols - 1, cx + n); break;
        case 'D': cx = std::max(0, cx - n); break;
        case 'E': cy = std::min(cy + n, cy <= bot ? bot : rows - 1); cx = 0; break;
        case 'F': cy = std::max(cy - n, cy >= top ? top : 0); cx = 0; break;
        case 'G': case '`': cx = std::min(n, cols) - 1; break;
        case 'd': cy = std::min(n, rows) - 1; break;
        case 'H': case 'f': cy = std::min(n, rows) - 1; cx = std::min(arg(1, 1), cols) - 1; break;
        case 'I': for (int i = 0; i < n; ++i) cx = std::min(cols - 1, (cx / 8 + 1) * 8); break;
        case 'Z': for (int i = 0; i < n; ++i) cx = cx % 8 ? cx / 8 * 8 : std::max(0, cx - 8); break;
        case 'J': {
            int m = raw(0);
            if (m == 0) {
                fill(cx, cols, cy);
                for (int y = cy + 1; y < rows; ++y) fill(0, cols, y);
            } else if (m == 1) {
                fill(0, cx + 1, cy);
                for (int y = 0; y < cy; ++y) fill(0, cols, y);
            } else {
                for (int y = 0; y < rows; ++y) fill(0, cols, y);
                if (m == 3 && !alt) history.clear();
            }
            break;
        }
        case 'K': {
            int m = raw(0);
            if (m == 0) fill(cx, cols, cy);
            else if (m == 1) fill(0, cx + 1, cy);
            else fill(0, cols, cy);
            break;
        }
        case 'L':
            if (cy >= top && cy <= bot) {
                n = std::min(n, bot - cy + 1);
                std::move_backward(cells.begin() + (size_t)cy * cols, cells.begin() + (size_t)(bot + 1 - n) * cols, cells.begin() + (size_t)(bot + 1) * cols);
                for (int y = cy; y < cy + n; ++y) fill(0, cols, y);
                cx = 0;
            }
            break;
        case 'M':
            if (cy >= top && cy <= bot) {
                n = std::min(n, bot - cy + 1);
                std::move(cells.begin() + (size_t)(cy + n) * cols, cells.begin() + (size_t)(bot + 1) * cols, cells.begin() + (size_t)cy * cols);
                for (int y = bot + 1 - n; y <= bot; ++y) fill(0, cols, y);
                cx = 0;
            }
            break;
        case '@':
            n = std::min(n, cols - cx);
            std::move_backward(rowp(cy) + cx, rowp(cy) + cols - n, rowp(cy) + cols);
            fill(cx, cx + n, cy);
            break;
        case 'P':
            n = std::min(n, cols - cx);
            std::move(rowp(cy) + cx + n, rowp(cy) + cols, rowp(cy) + cx);
            fill(cols - n, cols, cy);
            break;
        case 'X': fill(cx, cx + n, cy); break;
        case 'S': scrollUp(n); break;
        case 'T': scrollDown(n); break;
        case 'n':
            if (raw(0) == 5) reply += "\x1b[0n";
            else if (raw(0) == 6) reply += "\x1b[" + std::to_string(cy + 1) + ";" + std::to_string(cx + 1) + "R";
            break;
        case 'c':
            if (!raw(0)) reply += "\x1b[?61;6;22c";
            break;
        case 'r': {
            int t = arg(0, 1) - 1, b = arg(1, rows) - 1;
            if (t < b && b < rows) top = t, bot = b, cx = cy = 0;
            break;
        }
        case 's': saveCursor(); break;
        case 'u': restoreCursor(); break;
        }
    }
};
// ---- Input --------------------------------------------------------------------------------------------------------------
// The bytes of a special key (arrows, Home/End, Insert/Delete, PageUp/Down, F1-F12, Shift+Tab); empty for any other key.
inline std::string keyBytes(unsigned vk, bool shift, bool ctrl, bool alt, bool appCursor) {
    int mod = 1 + (shift ? 1 : 0) + (alt ? 2 : 0) + (ctrl ? 4 : 0);
    auto letter = [&](char c, bool ss3) {
        if (mod > 1) return std::string("\x1b[1;") + std::to_string(mod) + c;
        return std::string(ss3 ? "\x1bO" : "\x1b[") + c;
    };
    auto tilde = [&](int n) { return "\x1b[" + std::to_string(n) + (mod > 1 ? ";" + std::to_string(mod) : std::string()) + "~"; };
    switch (vk) {
    case 0x26: return letter('A', appCursor);
    case 0x28: return letter('B', appCursor);
    case 0x27: return letter('C', appCursor);
    case 0x25: return letter('D', appCursor);
    case 0x24: return letter('H', appCursor);
    case 0x23: return letter('F', appCursor);
    case 0x2D: return tilde(2);
    case 0x2E: return tilde(3);
    case 0x21: return tilde(5);
    case 0x22: return tilde(6);
    case 0x70: return letter('P', true);
    case 0x71: return letter('Q', true);
    case 0x72: return letter('R', true);
    case 0x73: return letter('S', true);
    case 0x09: return shift && !ctrl ? "\x1b[Z" : "";
    }
    static const int f[] = {15, 17, 18, 19, 20, 21, 23, 24}; // F5..F12
    if (vk >= 0x74 && vk <= 0x7B) return tilde(f[vk - 0x74]);
    return "";
}
// A mouse report. button: 0 left, 1 middle, 2 right, 64/65 wheel up/down; motion: the button is held and the pointer moved.
inline std::string mouseBytes(bool sgr, int button, bool release, bool motion, bool shift, bool alt, bool ctrl, int col, int row) {
    int b = button + (shift ? 4 : 0) + (alt ? 8 : 0) + (ctrl ? 16 : 0) + (motion ? 32 : 0);
    if (sgr) return "\x1b[<" + std::to_string(b) + ";" + std::to_string(col + 1) + ";" + std::to_string(row + 1) + (release ? "m" : "M");
    if (release) b = 3 + (b & ~3);
    if (col > 222 || row > 222) return "";
    return std::string("\x1b[M") + (char)(32 + b) + (char)(33 + col) + (char)(33 + row);
}
} // namespace tvt
