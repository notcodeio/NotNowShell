#include "suite_lock.hpp"
#include "../src/files_model.hpp"
#include <commctrl.h>
#include <functional>
#include <iostream>
#include <cstring>
static PROCESS_INFORMATION child{};
static int checks = 0;
static void check(bool ok, const char* name) {
    auto error = GetLastError();
    ++checks;
    std::cout << (ok ? "PASS " : "FAIL ") << name << std::endl;
    if (!ok) {
        std::cout << "Win32 error: " << error << std::endl;
        if (child.hProcess) TerminateProcess(child.hProcess, 99);
        std::exit(1);
    }
}
static bool until(std::function<bool()> predicate) {
    auto deadline = GetTickCount64() + 15000;
    do {
        if (predicate()) return true;
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(25);
    } while (GetTickCount64() < deadline);
    return false;
}
struct Context {
    HDESK desktop;
    HWINSTA originalStation;
    std::wstring executable, stationName;
};
static DWORD WINAPI runClipboard(void* parameter) {
    auto& context = *(Context*)parameter;
    check(SetThreadDesktop(context.desktop) != FALSE, "fresh test thread attached to private desktop");
    auto& executable = context.executable;
    auto& stationName = context.stationName;
    check(GetProcessWindowStation() != context.originalStation, "clipboard tests cannot target interactive station");
    check(OpenClipboard(nullptr) != FALSE, "private clipboard opens");
    check(CountClipboardFormats() == 0, "new station has independent empty clipboard");
    CloseClipboard();
    wchar_t temp[MAX_PATH], reserved[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    check(GetTempFileNameW(temp, L"WOC", 0, reserved) != 0, "clipboard file fixture path reserved");
    DeleteFileW(reserved);
    check(CreateDirectoryW(reserved, nullptr) != FALSE, "clipboard file fixture root created");
    std::wstring root = reserved;
    auto source = root + L"\\source", copyFolder = root + L"\\copy", moveFolder = root + L"\\move";
    check(CreateDirectoryW(source.c_str(), nullptr) && CreateDirectoryW(copyFolder.c_str(), nullptr) &&
              CreateDirectoryW(moveFolder.c_str(), nullptr),
          "clipboard source and destination folders created");
    auto leaf = L"Пример.txt";
    auto sourceFile = source + L"\\" + leaf;
    const char payload[] = "clipboard fixture\r\nexact bytes\0tail";
    DWORD written = 0;
    auto file = CreateFileW(sourceFile.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    check(file != INVALID_HANDLE_VALUE && WriteFile(file, payload, sizeof(payload), &written, nullptr) &&
              written == sizeof(payload),
          "clipboard source bytes written");
    CloseHandle(file);
    auto matches = [&](const std::wstring& path) {
        auto input = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                 FILE_ATTRIBUTE_NORMAL, nullptr);
        if (input == INVALID_HANDLE_VALUE) return false;
        char bytes[128]{};
        DWORD read = 0;
        bool ok = ReadFile(input, bytes, sizeof(bytes), &read, nullptr) && read == sizeof(payload) &&
                  !memcmp(bytes, payload, sizeof(payload));
        CloseHandle(input);
        return ok;
    };
    STARTUPINFOW startup{sizeof(startup)};
    auto targetDesktop = stationName + L"\\Default";
    startup.lpDesktop = targetDesktop.data();
    auto command = L"\"" + executable + L"\" \"" + source + L"\"";
    check(CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup,
                         &child) != FALSE,
          "file manager starts in private clipboard station");
    HWND browser = nullptr;
    check(until([&] {
              browser = FindWindowW(L"Shellarchy.Files", nullptr);
              return browser && SendMessageW(GetDlgItem(browser, 11), LVM_GETITEMCOUNT, 0, 0) == 1;
          }),
          "file manager source list ready");
    auto clipboardContains = [&](const std::wstring& path, DWORD desired) {
        if (!OpenClipboard(nullptr)) return false;
        auto drop = (HDROP)GetClipboardData(CF_HDROP);
        wchar_t text[32768]{};
        bool ok = drop && DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0) == 1 && DragQueryFileW(drop, 0, text, 32768) &&
                  path == text;
        auto effect = GetClipboardData(RegisterClipboardFormatW(L"Preferred DropEffect"));
        auto value = effect && GlobalSize(effect) >= sizeof(DWORD) ? (DWORD*)GlobalLock(effect) : nullptr;
        ok = ok && value && *value == desired;
        if (value) GlobalUnlock(effect);
        CloseClipboard();
        return ok;
    };
    auto navigate = [&](const std::wstring& path, int count) {
        SendMessageW(GetDlgItem(browser, 10), WM_SETTEXT, 0, (LPARAM)path.c_str());
        PostMessageW(GetDlgItem(browser, 10), WM_KEYDOWN, VK_RETURN, 0);
        return until([&] { return SendMessageW(GetDlgItem(browser, 11), LVM_GETITEMCOUNT, 0, 0) == count; });
    };
    SendMessageW(browser, WM_COMMAND, 111, 0);
    SendMessageW(browser, WM_COMMAND, 103, 0);
    check(until([&] { return clipboardContains(sourceFile, DROPEFFECT_COPY); }),
          "actual Copy command publishes Unicode CF_HDROP and COPY effect");
    check(navigate(copyFolder, 0), "file manager navigates to empty copy destination");
    PostMessageW(browser, WM_COMMAND, 105, 0);
    auto copied = copyFolder + L"\\" + leaf;
    check(until([&] { return matches(copied); }) && matches(sourceFile),
          "actual Paste command copies exact bytes and preserves original");
    check(clipboardContains(sourceFile, DROPEFFECT_COPY), "copy paste preserves clipboard for another paste");
    check(until([&] { return SendMessageW(GetDlgItem(browser, 11), LVM_GETITEMCOUNT, 0, 0) == 1; }),
          "destination list refreshes after paste");
    SendMessageW(browser, WM_COMMAND, 111, 0);
    SendMessageW(browser, WM_COMMAND, 104, 0);
    check(until([&] { return clipboardContains(copied, DROPEFFECT_MOVE); }),
          "actual Cut command publishes MOVE effect");
    check(matches(copied), "Cut leaves source intact until Paste");
    check(navigate(moveFolder, 0), "file manager navigates to move destination");
    PostMessageW(browser, WM_COMMAND, 105, 0);
    auto moved = moveFolder + L"\\" + leaf;
    check(until([&] { return matches(moved) && GetFileAttributesW(copied.c_str()) == INVALID_FILE_ATTRIBUTES; }),
          "cut and paste moves exact bytes and removes selected source");
    check(until([] { return !IsClipboardFormatAvailable(CF_HDROP); }),
          "successful move clears consumed private clipboard");
    check(matches(sourceFile), "cut and paste does not touch original copied file");
    auto clipboardText = [] {
        std::wstring value;
        if (!OpenClipboard(nullptr)) return value;
        auto data = GetClipboardData(CF_UNICODETEXT);
        auto text = data ? (const wchar_t*)GlobalLock(data) : nullptr;
        if (text) value = text;
        if (text) GlobalUnlock(data);
        CloseClipboard();
        return value;
    };
    check(until([&] { return SendMessageW(GetDlgItem(browser, 11), LVM_GETITEMCOUNT, 0, 0) == 1; }),
          "move destination lists the moved file");
    SendMessageW(browser, WM_COMMAND, 111, 0);
    SendMessageW(browser, WM_COMMAND, 127, 0);
    check(until([&] { return clipboardText() == moved; }), "Copy path puts the selected full path as plain text");
    PostMessageW(browser, WM_CLOSE, 0, 0);
    check(until([] { return WaitForSingleObject(child.hProcess, 0) == WAIT_OBJECT_0; }),
          "file manager exits after clipboard operations");
    DWORD code = 99;
    GetExitCodeProcess(child.hProcess, &code);
    check(code == 0, "file manager clipboard test exit is clean");
    CloseHandle(child.hProcess);
    CloseHandle(child.hThread);
    child = {};
    check(DeleteFileW(sourceFile.c_str()) && DeleteFileW(moved.c_str()) && RemoveDirectoryW(source.c_str()) &&
              RemoveDirectoryW(copyFolder.c_str()) && RemoveDirectoryW(moveFolder.c_str()) &&
              RemoveDirectoryW(root.c_str()),
          "clipboard temporary files removed");
    std::cout << checks << " clipboard checks passed in private window station" << std::endl;
    return 0;
}
int wmain(int argc, wchar_t** argv) {
    SuiteLock suiteLock; // one system-touching test run at a time (suite_lock.hpp)
    if (argc < 2 || argc > 3) return 2;
    if (argc == 3 && !_wfreopen(argv[2], L"w", stdout)) return 3;
    auto originalStation = GetProcessWindowStation();
    auto stationName = L"Shellarchy.ClipboardTest." + std::to_wstring(GetCurrentProcessId());
    auto station = CreateWindowStationW(stationName.c_str(), 0, WINSTA_ALL_ACCESS, nullptr);
    if (!station && GetLastError() == ERROR_ACCESS_DENIED) {
        // Creating a window station needs rights a standard user token usually lacks.
        std::cout << "SKIP clipboard tests: private window station requires an elevated run" << std::endl;
        return 0;
    }
    check(station != nullptr, "private clipboard window station created");
    check(SetProcessWindowStation(station) != FALSE, "test process attached to private window station");
    auto desktop = CreateDesktopW(L"Default", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    check(desktop != nullptr, "private clipboard desktop created");
    Context context{desktop, originalStation, argv[1], stationName};
    auto thread = CreateThread(nullptr, 0, runClipboard, &context, 0, nullptr);
    check(thread != nullptr, "fresh clipboard test thread created");
    WaitForSingleObject(thread, INFINITE);
    DWORD code = 99;
    GetExitCodeThread(thread, &code);
    CloseHandle(thread);
    check(SetProcessWindowStation(originalStation) != FALSE, "test restores original station binding");
    CloseDesktop(desktop);
    CloseWindowStation(station);
    return (int)code;
}
