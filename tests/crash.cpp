// Regressions for the crashes in the WER dumps of 19-21.10.2026, and the crash handler itself.
//   C1  a tooltip window outlived the DLL whose window procedure its class pointed to: every module registered the class
//       "NotNow.Tooltip" under the exe's instance, the first one (tray.dll) won, and the panel's tooltip kept calling into
//       tray.dll after the core unloaded it (4 of 5 NotNow.exe dumps, executing an unloaded tray.dll; the fifth
//       is the same call wrapped in 0xC000041D). Two stand-in modules (tooltip_module.cpp) are loaded like the core loads
//       its modules, the first is unloaded, the second one's card must still answer.
//   C2  NotNowClip.exe dereferenced a null `list` when the history shrank (Clear, a store rewritten by the watcher) while a row
//       was selected: relayout() read the old selection first (NotNowClip.exe.16788.dmp).
//   C3  crash_handler.hpp: both programs write a minidump + a log line with the module, keep the newest five.
// Everything runs on a private desktop and in a private TEMP folder.
//   crash-tests.exe <build folder with NotNow.exe, NotNowClip.exe, tip-a.dll, tip-b.dll>
#include <windows.h>
#include <dbghelp.h>
#include "../src/clip_model.hpp"
#include <algorithm>
#include <functional>
#include <iostream>
#include <string>
#include <vector>
static int count = 0;
static HANDLE child = nullptr; // a program under test: never left running when a check fails
static void check(bool ok, const char* name) {
    ++count;
    if (!ok) {
        std::cout << "FAIL " << name << std::endl;
        if (child) TerminateProcess(child, 98);
        ExitProcess(1);
    }
}
static LONG CALLBACK onException(EXCEPTION_POINTERS* p) {
    if (p->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION || p->ExceptionRecord->ExceptionCode == EXCEPTION_ILLEGAL_INSTRUCTION) {
        std::cout << "FAIL a tooltip card called into code that is gone (access violation at " << p->ExceptionRecord->ExceptionAddress << ")" << std::endl;
        ExitProcess(1);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
static bool until(const std::function<bool()>& condition, int ms = 20000) {
    for (ULONGLONG end = GetTickCount64() + ms; GetTickCount64() < end;) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        if (condition()) return true;
        Sleep(25);
    }
    return condition();
}
static std::wstring temp, folder;

// ---- C1 ----
static std::vector<HWND> cards() {
    std::vector<HWND> found;
    EnumThreadWindows(GetCurrentThreadId(),
                      [](HWND w, LPARAM out) -> BOOL {
                          wchar_t name[64]{};
                          GetClassNameW(w, name, 64);
                          if (!wcscmp(name, L"NotNow.Tooltip")) ((std::vector<HWND>*)out)->push_back(w);
                          return TRUE;
                      },
                      (LPARAM)&found);
    return found;
}
static HWND newCard(HMODULE module) {
    auto before = cards();
    ((void (*)())GetProcAddress(module, "Hover"))();
    for (auto w : cards())
        if (std::find(before.begin(), before.end(), w) == before.end()) return w;
    return nullptr;
}
static void tooltipModules() {
    auto a = LoadLibraryW((folder + L"\\tip-a.dll").c_str()), b = LoadLibraryW((folder + L"\\tip-b.dll").c_str());
    check(a && b, "C1: both stand-in modules load");
    HWND cardA = newCard(a), cardB = newCard(b);
    check(cardA && cardB, "C1: each module creates its tooltip card");
    ((void (*)())GetProcAddress(a, "Drop"))();
    check(!IsWindow(cardA), "C1: a module's Stop destroys its own card");
    check(FreeLibrary(a), "C1: the first module unloads (the core unloads the tray first)");
    auto handler = AddVectoredExceptionHandler(1, onException);
    check(SendMessageW(cardB, WM_NCHITTEST, 0, 0) == HTTRANSPARENT, "C1: the card of the module that stays answers after the other was unloaded");
    ((void (*)())GetProcAddress(b, "Drop"))();
    check(!IsWindow(cardB), "C1: the second module's Stop destroys its card");
    // The class went with the cards: a module loaded again registers a fresh one with its new window procedure.
    a = LoadLibraryW((folder + L"\\tip-a.dll").c_str());
    HWND again = a ? newCard(a) : nullptr;
    check(again && SendMessageW(again, WM_NCHITTEST, 0, 0) == HTTRANSPARENT, "C1: a module loaded again gets a working card");
    HWND other = newCard(b);
    check(other && GetClassLongPtrW(again, GCLP_WNDPROC) != GetClassLongPtrW(other, GCLP_WNDPROC), "C1: every module has its own window procedure for its cards");
    ((void (*)())GetProcAddress(a, "Drop"))();
    ((void (*)())GetProcAddress(b, "Drop"))();
    RemoveVectoredExceptionHandler(handler);
    FreeLibrary(a);
    FreeLibrary(b);
}

// ---- helpers for the processes ----
static std::wstring deskName;
static HDESK desk;
static bool run(const std::wstring& exe, const std::wstring& args, PROCESS_INFORMATION& pi) {
    STARTUPINFOW si{sizeof(si)};
    si.lpDesktop = (LPWSTR)deskName.c_str();
    auto command = L"\"" + folder + L"\\" + exe + L"\" " + args;
    return CreateProcessW((folder + L"\\" + exe).c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, folder.c_str(), &si, &pi) != 0;
}
static bool alive(HANDLE process) {
    DWORD code = 0;
    return GetExitCodeProcess(process, &code) && code == STILL_ACTIVE;
}
static void write(const std::wstring& path, const std::string& bytes) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD put = 0;
    if (f != INVALID_HANDLE_VALUE) {
        WriteFile(f, bytes.data(), (DWORD)bytes.size(), &put, nullptr);
        CloseHandle(f);
    }
}
static std::string slurp(const std::wstring& path) {
    std::string bytes;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return bytes;
    char chunk[4096];
    DWORD got = 0;
    while (ReadFile(f, chunk, sizeof(chunk), &got, nullptr) && got) bytes.append(chunk, got);
    CloseHandle(f);
    return bytes;
}

// ---- C2 ----
static std::vector<clip::Entry> history() {
    std::vector<clip::Entry> list;
    for (int i = 1; i <= 3; ++i) {
        clip::Entry e;
        e.id = i;
        e.text = L"entry " + std::to_wstring(i);
        e.time = 100 + i;
        clip::push(list, e);
    }
    return list;
}
// mode 0: the Clear button; mode 1: the store is replaced by an empty one (what the watcher does when the history expires)
static void clipSurvives(int mode) {
    auto ini = temp + L"\\clip" + std::to_wstring(mode) + L".ini";
    DeleteFileW(ini.c_str());
    WritePrivateProfileStringW(L"clipboard", L"enabled", L"0", ini.c_str()); // no watcher process
    write(ini + L".clipboard", clip::serialize(history()));
    PROCESS_INFORMATION pi{};
    check(run(L"NotNowClip.exe", L"--show --config \"" + ini + L"\"", pi), "C2: the clipboard window starts");
    child = pi.hProcess;
    HWND window = nullptr;
    check(until([&] { return (window = FindWindowW(L"NotNow.Clip", nullptr)) != nullptr; }), "C2: the clipboard window appears");
    Sleep(600);
    if (mode == 0) PostMessageW(window, WM_APP + 10, 0, 0);
    else write(ini + L".clipboard", clip::serialize(std::vector<clip::Entry>()));
    // The window reads the store once a second.
    Sleep(mode == 0 ? 1500 : 3500);
    check(alive(pi.hProcess) && IsWindow(window), mode == 0 ? "C2: Clear on a selected row does not crash the window" : "C2: a store that shrank under the open window does not crash it");
    PostMessageW(window, WM_CLOSE, 0, 0);
    if (WaitForSingleObject(pi.hProcess, 8000) != WAIT_OBJECT_0) TerminateProcess(pi.hProcess, 99);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    child = nullptr;
}

// Memory-only history ([clipboard] persist=0): the watcher clears what an earlier run left, holds its store as a
// delete-on-close file, and a kill (no clean exit) leaves nothing on disk (review 6.11.2026).
static void clipVolatile() {
    auto ini = temp + L"\\clipv.ini";
    DeleteFileW(ini.c_str());
    WritePrivateProfileStringW(L"clipboard", L"enabled", L"1", ini.c_str());
    WritePrivateProfileStringW(L"clipboard", L"persist", L"0", ini.c_str());
    auto store = ini + L".clipboard", blobs = ini + L".clipboard.d", leftover = blobs + L"\\7.bmp";
    write(store, clip::serialize(history()));
    CreateDirectoryW(blobs.c_str(), nullptr);
    write(leftover, "BM old picture");
    PROCESS_INFORMATION pi{};
    check(run(L"NotNowClip.exe", L"--watch --config \"" + ini + L"\"", pi), "C4: the clipboard watcher starts");
    check(until([&] { return GetFileAttributesW(leftover.c_str()) == INVALID_FILE_ATTRIBUTES; }, 8000),
          "C4: memory-only start removes images an earlier run left");
    check(until([&] { return clip::parse(slurp(store)).empty() && GetFileAttributesW(store.c_str()) != INVALID_FILE_ATTRIBUTES; }, 8000),
          "C4: memory-only start replaces the old history with an empty volatile store");
    WIN32_FILE_ATTRIBUTE_DATA info{};
    check(GetFileAttributesExW(store.c_str(), GetFileExInfoStandard, &info) && (info.dwFileAttributes & FILE_ATTRIBUTE_TEMPORARY),
          "C4: the store is a temporary (cache-only) file");
    check(alive(pi.hProcess), "C4: the watcher keeps running");
    TerminateProcess(pi.hProcess, 9); // no clean exit: only Windows closes the handles
    WaitForSingleObject(pi.hProcess, 8000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    check(until([&] { return GetFileAttributesW(store.c_str()) == INVALID_FILE_ATTRIBUTES; }, 5000),
          "C4: a killed watcher leaves no history on disk");
}

// ---- C3 ----
static std::vector<std::wstring> dumps(const std::wstring& dir, const wchar_t* prefix) {
    std::vector<std::wstring> found;
    WIN32_FIND_DATAW data;
    HANDLE find = FindFirstFileW((dir + L"\\*.dmp").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) return found;
    do
        if (!wcsncmp(data.cFileName, prefix, wcslen(prefix))) found.push_back(dir + L"\\" + data.cFileName);
    while (FindNextFileW(find, &data));
    FindClose(find);
    return found;
}
// Reads the exception and the module that holds its address from a minidump.
static bool readDump(const std::wstring& path, DWORD& code, std::wstring& module) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    HANDLE m = CreateFileMappingW(f, nullptr, PAGE_READONLY, 0, 0, nullptr);
    auto base = m ? MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0) : nullptr;
    bool ok = false;
    MINIDUMP_DIRECTORY* d;
    PVOID stream;
    ULONG size;
    if (base && MiniDumpReadDumpStream(base, ExceptionStream, &d, &stream, &size)) {
        auto e = (MINIDUMP_EXCEPTION_STREAM*)stream;
        code = e->ExceptionRecord.ExceptionCode;
        auto at = e->ExceptionRecord.ExceptionAddress;
        if (MiniDumpReadDumpStream(base, ModuleListStream, &d, &stream, &size)) {
            auto l = (MINIDUMP_MODULE_LIST*)stream;
            for (ULONG i = 0; i < l->NumberOfModules; ++i)
                if (at >= l->Modules[i].BaseOfImage && at < l->Modules[i].BaseOfImage + l->Modules[i].SizeOfImage) {
                    auto s = (const MINIDUMP_STRING*)((const char*)base + l->Modules[i].ModuleNameRva);
                    module.assign(s->Buffer, s->Length / 2);
                    ok = true;
                }
        }
    }
    if (base) UnmapViewOfFile(base);
    if (m) CloseHandle(m);
    CloseHandle(f);
    return ok;
}
static void crashHandler(const wchar_t* exe, const wchar_t* program, const wchar_t* extraArgs) {
    auto dir = temp + L"\\crashes-" + program;
    auto ini = temp + L"\\crash-" + program + L".ini";
    DeleteFileW(ini.c_str());
    DeleteFileW((ini + L".log").c_str());
    SetEnvironmentVariableW(L"NOTNOW_CRASH_DIR", dir.c_str());
    SetEnvironmentVariableW(L"NOTNOW_CRASH_TEST", L"1");
    for (int i = 0; i < 7; ++i) {
        PROCESS_INFORMATION pi{};
        check(run(exe, std::wstring(extraArgs) + L"--config \"" + ini + L"\"", pi), "C3: the program starts");
        check(WaitForSingleObject(pi.hProcess, 30000) == WAIT_OBJECT_0, "C3: the crashed program ends");
        DWORD code = 0;
        GetExitCodeProcess(pi.hProcess, &code);
        check(code == EXCEPTION_ACCESS_VIOLATION, "C3: it ends with the exception code (no error dialog, no hang)");
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        Sleep(1100); // dump names carry the second
    }
    SetEnvironmentVariableW(L"NOTNOW_CRASH_DIR", nullptr);
    SetEnvironmentVariableW(L"NOTNOW_CRASH_TEST", nullptr);
    auto found = dumps(dir, program);
    check(found.size() == (size_t)5, "C3: only the newest five dumps stay");
    std::sort(found.begin(), found.end());
    DWORD code = 0;
    std::wstring module;
    check(readDump(found.back(), code, module), "C3: the minidump has an exception and a module list");
    check(code == EXCEPTION_ACCESS_VIOLATION, "C3: the minidump holds the exception code");
    check(_wcsicmp(module.substr(module.find_last_of(L'\\') + 1).c_str(), exe) == 0, "C3: the faulting address is inside the program's own module");
    auto log = slurp(ini + L".log");
    std::string expect = "crash: code 0xc0000005 at 0x";
    check(log.find(expect) != std::string::npos, "C3: the log gets the crash line");
    std::string where = "(";
    for (auto c : std::wstring(exe)) where += (char)c;
    where += "+0x";
    check(log.find(where) != std::string::npos, "C3: the log line names the module and the offset");
    // wsprintf has no %llx: the line then read "at 0xlx (...+0xlx)" (5.11.2026). The numbers must be hex digits.
    auto hexAfter = [&](const std::string& prefix) {
        auto at = log.find(prefix);
        return at != std::string::npos && at + prefix.size() < log.size() && isxdigit((unsigned char)log[at + prefix.size()]);
    };
    check(hexAfter(expect) && hexAfter(where), "C3: the address and the offset are written as hex numbers");
    check(log.find("dump ") != std::string::npos && log.find(".dmp") != std::string::npos, "C3: the log line names the dump");
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) return 2;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    folder = argv[1];
    wchar_t buffer[MAX_PATH]{};
    GetTempPathW(MAX_PATH, buffer);
    temp = std::wstring(buffer) + L"aui-crash-" + std::to_wstring(GetCurrentProcessId());
    CreateDirectoryW(temp.c_str(), nullptr);
    bool only1 = argc > 2 && !wcscmp(argv[2], L"clip-store"); // debugging aid: just the store-rewrite case
    if (!only1) tooltipModules();
    auto original = GetThreadDesktop(GetCurrentThreadId());
    deskName = L"NotNow.Crash.Test." + std::to_wstring(GetCurrentProcessId());
    desk = CreateDesktopW(deskName.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    check(desk != nullptr && SetThreadDesktop(desk), "private desktop");
    if (!only1) clipSurvives(0);
    clipSurvives(1);
    if (!only1) clipVolatile();
    if (!only1) crashHandler(L"NotNowClip.exe", L"NotNowClip", L"--show ");
    if (!only1) crashHandler(L"NotNow.exe", L"NotNow", L"");
    CloseDesktop(desk);
    (void)original;
    std::cout << count << " crash checks passed" << std::endl;
    return 0;
}
