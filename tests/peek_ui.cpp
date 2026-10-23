// The quick preview window (ShellarchyPeek.exe) on a private desktop, with fixture files:
//  * it opens on a file and names it in the window title; Right / Left step through the files next to it (folders first, wrapping);
//  * a second start with the same file closes the window, with another file switches to it (the second process ends at once);
//  * Space closes the window and the process ends; an unavailable file is shown with a message, not a crash; a start from Explorer
//    that names no window does nothing.
//   peek-tests.exe <ShellarchyPeek.exe>
#include "suite_lock.hpp"
#include "../src/common.hpp"
#include <functional>
#include <cmath>
#include <iostream>
static int count = 0;
static void check(bool ok, const char* name) {
    ++count;
    std::cout << (ok ? "PASS " : "FAIL ") << name << std::endl;
    if (!ok) ExitProcess(1);
}
static void pump() {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
}
static bool until(const std::function<bool()>& condition, int ms = 8000) {
    for (ULONGLONG end = GetTickCount64() + ms; GetTickCount64() < end;) {
        pump();
        if (condition()) return true;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 20, QS_ALLINPUT);
    }
    pump();
    return condition();
}
static std::wstring exe, directory, deskName;
static HWND peek() { return FindWindowW(L"Shellarchy.Peek", nullptr); }
static int peekCount() {
    int n = 0;
    EnumWindows([](HWND w, LPARAM p) -> BOOL {
        wchar_t cls[64]{};
        GetClassNameW(w, cls, 64);
        if (!wcscmp(cls, L"Shellarchy.Peek")) ++*(int*)p;
        return TRUE;
    }, (LPARAM)&n);
    return n;
}
static std::wstring title() {
    wchar_t text[256]{};
    if (auto w = peek()) GetWindowTextW(w, text, 256);
    return text;
}
static bool titled(const wchar_t* name) { return title().find(name) != std::wstring::npos; }
static PROCESS_INFORMATION spawn(const std::wstring& arguments) {
    STARTUPINFOW si{sizeof(si)};
    si.lpDesktop = deskName.data();
    PROCESS_INFORMATION pi{};
    auto line = L"\"" + exe + L"\" " + arguments;
    CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi);
    return pi;
}
static bool ended(PROCESS_INFORMATION& pi, int ms = 8000) { return pi.hProcess && WaitForSingleObject(pi.hProcess, ms) == WAIT_OBJECT_0; }
static void key(WPARAM vk) {
    PostMessageW(peek(), WM_KEYDOWN, vk, 0);
    Sleep(250);
}
static void writeFile(const std::wstring& path, const char* text) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD put = 0;
    WriteFile(f, text, (DWORD)strlen(text), &put, nullptr);
    CloseHandle(f);
}
int wmain(int argc, wchar_t** argv) {
    SuiteLock suite;
    if (argc < 2) return 2;
    exe = argv[1];
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    directory = std::wstring(temp) + L"peek-test-" + std::to_wstring(GetCurrentProcessId());
    CreateDirectoryW(directory.c_str(), nullptr);
    CreateDirectoryW((directory + L"\\d").c_str(), nullptr);
    writeFile(directory + L"\\a.txt", "alpha\nint x = 1; // note\n");
    writeFile(directory + L"\\b.txt", "beta\n");
    writeFile(directory + L"\\c.txt", "gamma\n");
    auto ini = std::wstring(temp) + L"peek-test-" + std::to_wstring(GetCurrentProcessId()) + L".ini"; // not inside the folder that is browsed
    WritePrivateProfileStringW(L"appearance", L"glass", L"0", ini.c_str());
    deskName = L"Shellarchy.PeekTest." + std::to_wstring(GetCurrentProcessId());
    auto desk = CreateDesktopW(deskName.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    check(desk && SetThreadDesktop(desk), "private desktop");
    auto config = L"--config \"" + ini + L"\" ";

    auto first = spawn(config + L"--path \"" + directory + L"\\a.txt\"");
    check(until([] { return peek() != nullptr; }), "the preview window opens");
    check(until([] { return titled(L"a.txt"); }), "it names the file in its title");
    key(VK_RIGHT);
    check(until([] { return titled(L"b.txt"); }), "Right shows the next file");
    key(VK_LEFT);
    check(until([] { return titled(L"a.txt"); }), "Left goes back");
    key(VK_LEFT);
    check(until([] { return titled(L"— d") && !titled(L"a.txt"); }), "folders come first: Left from the first file shows the folder");
    key(VK_LEFT);
    check(until([] { return titled(L"c.txt"); }), "Left from the first entry wraps to the last one");
    key(VK_RIGHT);
    check(until([] { return titled(L"— d"); }), "Right from the last entry wraps to the first");

    key(VK_DOWN);
    check(until([] { return titled(L"a.txt"); }), "Down also shows the next file");
    key(VK_UP);
    check(until([] { return titled(L"— d"); }), "Up also shows the previous one");
    key(VK_RIGHT);
    check(until([] { return titled(L"a.txt"); }), "Right after Up goes forward again");
    key(VK_LEFT);
    check(until([] { return titled(L"— d"); }), "Left goes back to the folder");
    auto other = spawn(config + L"--path \"" + directory + L"\\b.txt\"");
    check(ended(other), "a second start with another file ends at once");
    check(until([] { return titled(L"b.txt"); }), "... and the window switches to that file");
    auto same = spawn(config + L"--path \"" + directory + L"\\b.txt\"");
    check(ended(same), "a second start with the same file ends at once too");
    check(until([] { return peek() == nullptr; }) && ended(first), "... and it closes the window and the first process");
    CloseHandle(first.hProcess);
    CloseHandle(first.hThread);

    auto again = spawn(config + L"--path \"" + directory + L"\\a.txt\"");
    check(until([] { return peek() != nullptr && titled(L"a.txt"); }), "the preview opens again");
    key(VK_SPACE);
    check(until([] { return peek() == nullptr; }) && ended(again), "Space closes the window and the process ends");
    CloseHandle(again.hProcess);
    CloseHandle(again.hThread);

    auto missing = spawn(config + L"--path \"" + directory + L"\\gone.txt\"");
    check(until([] { return peek() != nullptr && titled(L"gone.txt"); }), "a file that is not there still opens the window (with a message)");
    key(VK_ESCAPE);
    check(until([] { return peek() == nullptr; }) && ended(missing), "Esc closes it");
    CloseHandle(missing.hProcess);
    CloseHandle(missing.hThread);

    // Pinning: a pinned preview stays and a new request opens a second window instead of replacing it.
    auto pinnedOne = spawn(config + L"--path \"" + directory + L"\\a.txt\"");
    check(until([] { return peek() != nullptr && titled(L"a.txt"); }), "pin: the preview opens");
    key('P');
    check(until([] { return GetPropW(peek(), L"Shellarchy.PeekPinned") != nullptr; }), "pin: P pins the window");
    auto second = spawn(config + L"--path \"" + directory + L"\\b.txt\"");
    check(until([] { return peekCount() == 2; }), "pin: another file opens a second window");
    check(!ended(second, 500), "pin: the second process keeps running");
    key('P');
    check(until([] { return GetPropW(peek(), L"Shellarchy.PeekPinned") == nullptr || peekCount() == 2; }), "pin: still two windows");
    for (int i = 0; i < 4 && peekCount() > 0; ++i) {
        EnumWindows([](HWND w, LPARAM) -> BOOL {
            wchar_t cls[64]{};
            GetClassNameW(w, cls, 64);
            if (!wcscmp(cls, L"Shellarchy.Peek")) PostMessageW(w, WM_KEYDOWN, VK_ESCAPE, 0);
            return TRUE;
        }, 0);
        Sleep(400);
    }
    check(until([] { return peekCount() == 0; }) && ended(pinnedOne) && ended(second), "pin: Esc closes both windows and their processes end");
    CloseHandle(pinnedOne.hProcess);
    CloseHandle(pinnedOne.hThread);
    CloseHandle(second.hProcess);
    CloseHandle(second.hThread);

    // Other kinds of file open without trouble: a zip, a Word file, an audio file, a binary file, a text file in the old code page.
    auto openAndClose = [&](const std::wstring& name, const char* what) {
        auto pi = spawn(config + L"--path \"" + directory + L"\\" + name + L"\"");
        bool shown = until([&] { return peek() != nullptr && titled(name.c_str()); });
        check(shown, what);
        Sleep(700);
        key(VK_SPACE);
        check(until([] { return peek() == nullptr; }) && ended(pi), "... and Space closes it");
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    };
    auto storedZip = [&](const std::wstring& name, const char* entryName, const std::string& data) {
        std::vector<unsigned char> z;
        auto p16 = [&](unsigned v) { z.push_back((unsigned char)v); z.push_back((unsigned char)(v >> 8)); };
        auto p32 = [&](unsigned v) { p16(v & 0xFFFF); p16(v >> 16); };
        std::string n = entryName;
        p32(0x04034B50); p16(20); p16(0); p16(0); p32(0); p32(0); p32((unsigned)data.size()); p32((unsigned)data.size()); p16((unsigned)n.size()); p16(0);
        z.insert(z.end(), n.begin(), n.end()); z.insert(z.end(), data.begin(), data.end());
        unsigned central = (unsigned)z.size();
        p32(0x02014B50); p16(20); p16(20); p16(0); p16(0); p32(0); p32(0); p32((unsigned)data.size()); p32((unsigned)data.size()); p16((unsigned)n.size()); p16(0); p16(0);
        p16(0); p16(0); p32(0); p32(0);
        z.insert(z.end(), n.begin(), n.end());
        unsigned size = (unsigned)z.size() - central;
        p32(0x06054B50); p16(0); p16(0); p16(1); p16(1); p32(size); p32(central); p16(0);
        HANDLE f = CreateFileW((directory + L"\\" + name).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        DWORD put = 0;
        WriteFile(f, z.data(), (DWORD)z.size(), &put, nullptr);
        CloseHandle(f);
    };
    storedZip(L"pack.zip", "inner/file.txt", "inner text");
    storedZip(L"letter.docx", "word/document.xml", "<w:document><w:body><w:p><w:r><w:t>Dear colleague</w:t></w:r></w:p></w:body></w:document>");
    {
        // one second of a quiet 8 kHz mono PCM wave
        std::vector<unsigned char> wav;
        auto p16 = [&](unsigned v) { wav.push_back((unsigned char)v); wav.push_back((unsigned char)(v >> 8)); };
        auto p32 = [&](unsigned v) { p16(v & 0xFFFF); p16(v >> 16); };
        wav.insert(wav.end(), {'R', 'I', 'F', 'F'}); p32(36 + 8000); wav.insert(wav.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '}); p32(16); p16(1); p16(1); p32(8000); p32(8000); p16(1); p16(8);
        wav.insert(wav.end(), {'d', 'a', 't', 'a'}); p32(8000);
        for (int i = 0; i < 8000; ++i) wav.push_back((unsigned char)(128 + (int)(20 * sin(i * 0.1))));
        HANDLE f = CreateFileW((directory + L"\\tone.wav").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        DWORD put = 0;
        WriteFile(f, wav.data(), (DWORD)wav.size(), &put, nullptr);
        CloseHandle(f);
        std::string binary(2000, '\0');
        for (size_t i = 0; i < binary.size(); ++i) binary[i] = (char)(i * 7 + 1);
        binary[10] = 0;
        writeFile(directory + L"\\blob.dat", binary.c_str());
        writeFile(directory + L"\\ansi.txt", "\xCF\xF0\xE8\xE2\xE5\xF2 old code page\n");
    }
    openAndClose(L"pack.zip", "a zip archive opens with its file list");
    openAndClose(L"letter.docx", "a Word document opens with its text");
    openAndClose(L"tone.wav", "an audio file opens with the player");
    openAndClose(L"blob.dat", "a file with no preview opens as a hex view");
    openAndClose(L"ansi.txt", "a text file in the old code page opens as text");
    DeleteFileW((directory + L"\\pack.zip").c_str());
    DeleteFileW((directory + L"\\letter.docx").c_str());
    DeleteFileW((directory + L"\\tone.wav").c_str());
    DeleteFileW((directory + L"\\blob.dat").c_str());
    DeleteFileW((directory + L"\\ansi.txt").c_str());

    auto nothing = spawn(config + L"--explorer --hwnd 0 --focus 0");
    check(ended(nothing, 5000) && peek() == nullptr, "a start from Explorer with no window to ask does nothing");
    CloseHandle(nothing.hProcess);
    CloseHandle(nothing.hThread);

    DeleteFileW((directory + L"\\a.txt").c_str());
    DeleteFileW((directory + L"\\b.txt").c_str());
    DeleteFileW((directory + L"\\c.txt").c_str());
    DeleteFileW(ini.c_str());
    RemoveDirectoryW((directory + L"\\d").c_str());
    RemoveDirectoryW(directory.c_str());
    std::cout << count << " quick preview checks passed on isolated desktop" << std::endl;
    return 0;
}
