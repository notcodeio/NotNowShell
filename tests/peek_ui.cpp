// The quick preview window (ShellarchyPeek.exe) on a private desktop, with fixture files:
//  * it opens on a file and names it in the window title; Right / Left step through the files next to it (folders first, wrapping);
//  * a second start with the same file closes the window, with another file switches to it (the second process ends at once);
//  * Space closes the window and the process ends; an unavailable file is shown with a message, not a crash; a start from Explorer
//    that names no window does nothing.
//   peek-tests.exe <ShellarchyPeek.exe>
#include "suite_lock.hpp"
#include "../src/common.hpp"
#include <functional>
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
