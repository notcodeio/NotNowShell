// NotNow Terminal: the screen model (src/terminal_vt.hpp) against byte streams, and a smoke run of NotNowTerminal.exe.
// Usage: terminal-tests.exe [path\to\NotNowTerminal.exe]
#include <windows.h>
#include <cstdio>
#include <string>
#include "../src/terminal_vt.hpp"
using namespace tvt;
static int failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)
static std::string line(const Screen& s, int y) {
    std::string out;
    for (int x = 0; x < s.cols; ++x) {
        auto& c = s.cells[(size_t)y * s.cols + x];
        if (c.ch & Tail) continue;
        out += (char)((c.ch & CharMask) < 0x80 ? (c.ch & CharMask) : 63);
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}
static void feed(Screen& s, const std::string& text) { s.feed(text.data(), text.size()); }
static void smoke(const wchar_t* exe) {
    // --command runs one command line in the first tab; the window must appear and close on WM_CLOSE without leaving the process.
    std::wstring line = L"\"" + std::wstring(exe) + L"\" --command \"cmd.exe /c ping -n 3 127.0.0.1\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    CHECK(CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi));
    if (!pi.hProcess) return;
    HWND window = nullptr;
    for (int i = 0; i < 100 && !window; ++i) {
        Sleep(50);
        window = FindWindowW(L"NotNow.Terminal", nullptr);
    }
    CHECK(window != nullptr);
    CHECK(WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT);
    if (window) PostMessageW(window, WM_CLOSE, 0, 0);
    if (WaitForSingleObject(pi.hProcess, 5000) != WAIT_OBJECT_0) {
        CHECK(!"terminal did not close on WM_CLOSE");
        TerminateProcess(pi.hProcess, 1);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}
int wmain(int argc, wchar_t** argv) {
    {
        Screen s(10, 3);
        feed(s, "hello\r\nworld");
        CHECK(line(s, 0) == "hello" && line(s, 1) == "world" && s.cy == 1 && s.cx == 5);
        feed(s, "\x1b[2J\x1b[H");
        CHECK(line(s, 0).empty() && s.cx == 0 && s.cy == 0);
    }
    { // colours: 16, 256, truecolor, reset
        Screen s(10, 2);
        feed(s, "\x1b[31ma\x1b[38;5;200mb\x1b[38;2;1;2;3mc\x1b[0md\x1b[1;44me");
        CHECK(s.cells[0].fg == (PaletteTag | 1));
        CHECK(s.cells[1].fg == (PaletteTag | 200));
        CHECK(s.cells[2].fg == (RgbTag | 0x010203));
        CHECK(s.cells[3].fg == 0 && s.cells[3].bg == 0);
        CHECK((s.cells[4].ch & Bold) && s.cells[4].bg == (PaletteTag | 4));
    }
    { // wrapping, scroll into history, wrapped flag
        Screen s(4, 2);
        feed(s, "abcdefgh\r\nxy\r\nz");
        CHECK(line(s, 0) == "xy" && line(s, 1) == "z");
        CHECK(s.history.size() == 2 && s.added == 2);
        int len = 0;
        auto first = s.row(0, len);
        CHECK(len == 4 && (first[3].ch & Wrapped));
    }
    { // cursor movement, erase in line, scroll region
        Screen s(10, 5);
        feed(s, "\x1b[3;4Hx\x1b[1;2r");
        CHECK(s.cy == 0 && s.cx == 0);
        feed(s, "\x1b[2;1Haaa\r\n");
        feed(s, "b");
        CHECK(line(s, 0) == "aaa" && line(s, 1) == "b" && line(s, 2) == "   x");
        feed(s, "\x1b[r\x1b[3;1H\x1b[K\x1b[3;1Habc\x1b[2D\x1b[K");
        CHECK(line(s, 2) == "a");
    }
    { // UTF-8: Cyrillic, wide CJK, emoji (two columns), a split sequence across feeds
        Screen s(10, 2);
        feed(s, "\xD0\x9F\xD1\x80\xD0");
        feed(s, "\xB8");
        CHECK((s.cells[0].ch & CharMask) == 0x41F && (s.cells[1].ch & CharMask) == 0x440 && (s.cells[2].ch & CharMask) == 0x438 && s.cx == 3);
        feed(s, "\xE4\xB8\xAD\xF0\x9F\x98\x80");
        CHECK((s.cells[3].ch & Wide) && (s.cells[4].ch & Tail) && (s.cells[5].ch & Wide) && (s.cells[5].ch & CharMask) == 0x1F600 && s.cx == 7);
        feed(s, "\xFF");
        CHECK((s.cells[7].ch & CharMask) == 0xFFFD);
    }
    { // alternate screen keeps the main one; history is not fed from it
        Screen s(5, 2);
        feed(s, "main\x1b[?1049h");
        CHECK(s.alt && line(s, 0).empty());
        feed(s, "alt\r\n1\r\n2\r\n3");
        CHECK(s.history.empty());
        feed(s, "\x1b[?1049l");
        CHECK(!s.alt && line(s, 0) == "main");
    }
    { // modes and queries
        Screen s(10, 3);
        feed(s, "\x1b[?25l\x1b[?1h\x1b[?2004h\x1b[?1002h\x1b[?1006h");
        CHECK(!s.cursorVisible && s.appCursor && s.bracketed && s.mouse == 1002 && s.mouseSgr);
        feed(s, "\x1b[?1002l");
        CHECK(s.mouse == 0);
        feed(s, "\x1b[2;3H\x1b[6n\x1b[c");
        CHECK(s.reply.find("\x1b[2;3R") == 0 && s.reply.find("\x1b[?61") != std::string::npos);
        feed(s, "\x1b]0;my title\x07");
        CHECK(s.title == "my title" && s.titleChanged);
        feed(s, "\x1b]2;second\x1b\\");
        CHECK(s.title == "second");
    }
    { // insert/delete characters and lines
        Screen s(6, 3);
        feed(s, "abcdef\x1b[1;3H\x1b[2@");
        CHECK(line(s, 0) == "ab  cd");
        feed(s, "\x1b[2P");
        CHECK(line(s, 0) == "abcd");
        feed(s, "\x1b[2;1Hrow2\x1b[1;1H\x1b[L");
        CHECK(line(s, 0).empty() && line(s, 1) == "abcd" && line(s, 2) == "row2");
        feed(s, "\x1b[M");
        CHECK(line(s, 0) == "abcd" && line(s, 1) == "row2");
    }
    { // resize keeps the cursor line, pulls history back when it grows
        Screen s(5, 4);
        feed(s, "1\r\n2\r\n3\r\n4\r\n5");
        CHECK(s.history.size() == 1);
        s.resize(5, 2);
        CHECK(line(s, 1) == "5" && line(s, 0) == "4" && s.history.size() == 3);
        s.resize(5, 4);
        CHECK(line(s, 3) == "5" && line(s, 0) == "2" && s.history.size() == 1);
        s.resize(3, 4);
        CHECK(s.cols == 3 && s.cx <= 2);
    }
    { // keys
        CHECK(keyBytes(0x26, false, false, false, false) == "\x1b[A");
        CHECK(keyBytes(0x26, false, false, false, true) == "\x1bOA");
        CHECK(keyBytes(0x27, false, true, false, false) == "\x1b[1;5C");
        CHECK(keyBytes(0x2E, true, false, false, false) == "\x1b[3;2~");
        CHECK(keyBytes(0x70, false, false, false, false) == "\x1bOP");
        CHECK(keyBytes(0x7B, false, false, false, false) == "\x1b[24~");
        CHECK(keyBytes(0x09, true, false, false, false) == "\x1b[Z");
        CHECK(keyBytes('A', false, false, false, false).empty());
        CHECK(mouseBytes(true, 0, false, false, false, false, false, 4, 9) == "\x1b[<0;5;10M");
        CHECK(mouseBytes(true, 0, true, false, false, false, false, 4, 9) == "\x1b[<0;5;10m");
        CHECK(mouseBytes(false, 64, false, false, false, false, false, 0, 0) == std::string("\x1b[M") + (char)96 + '!' + '!');
    }
    if (argc > 1) smoke(argv[1]);
    std::printf("terminal: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
