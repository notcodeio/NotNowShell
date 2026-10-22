#pragma once
// Own crash handler (21.10.2026). Until now a crash left only what Windows Error Reporting kept in
// %LOCALAPPDATA%\CrashDumps: no module names for the DLLs of the core, nothing in Shellarchy's own log, and nothing at all when
// WER's dump collection is off (Steam players). `crash::install()` sets an unhandled-exception filter that
//   * writes a minidump to %LOCALAPPDATA%\Shellarchy\crashes\<program>-<date>-<time>-<pid>.dmp (the newest `Keep` stay),
//   * adds a line "crash: code 0x... at 0x... (module+0xoffset), thread N, dump <path>" to `<ini>.log`,
// then ends the process quietly (no Windows error dialog, no second 35 MB dump from WER; when our own dump could not be
// written the exception goes on to WER as before). The dump is written by a fresh thread:
// after a stack overflow the faulting thread has no room left for dbghelp. `dbghelp.dll` is loaded from System32 only when
// a crash happens. An address in no module (a DLL that was unloaded while one of its windows lived on: the crashes of
// 19-21.10.2026) is named as such; the dump's unloaded-module list still has the name.
// Read dumps with dev/dumpinfo.cpp and a build made with `./build.ps1 -DebugInfo` (the .pdb files are the symbols).
// Tests: SHELLARCHY_CRASH_DIR replaces the folder; SHELLARCHY_CRASH_TEST=1 (only together with that variable) makes
// `testFault()` crash the process on purpose.
#include <windows.h>
#include <algorithm>
#include <exception>
#include <string>
#include <vector>

namespace crash {
constexpr int Keep = 5;
constexpr DWORD TerminateCode = 0xE0A37E01; // std::terminate / an uncaught C++ exception
struct State {
    const std::wstring* config = nullptr; // the ini path the log line goes next to; read when the crash happens
    wchar_t program[64]{};
    volatile LONG inside = 0;
};
inline State& state() {
    static State s;
    return s;
}
inline std::wstring folder() {
    wchar_t buffer[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"SHELLARCHY_CRASH_DIR", buffer, MAX_PATH) && buffer[0]) return buffer;
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buffer, MAX_PATH);
    if (!n || n >= MAX_PATH) return L"";
    return std::wstring(buffer) + L"\\Shellarchy\\crashes";
}
inline bool makeFolders(const std::wstring& path) {
    for (size_t at = path.find(L'\\', 3); at != std::wstring::npos; at = path.find(L'\\', at + 1))
        CreateDirectoryW(path.substr(0, at).c_str(), nullptr);
    return CreateDirectoryW(path.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
}
// "Shellarchy.exe+0x1234", or the address alone when no loaded module holds it.
inline std::wstring describe(const void* address) {
    HMODULE module = nullptr;
    wchar_t text[64]{};
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)address, &module) && module) {
        wchar_t file[MAX_PATH]{};
        GetModuleFileNameW(module, file, MAX_PATH);
        std::wstring name = file;
        name = name.substr(name.find_last_of(L"\\/") + 1);
        wsprintfW(text, L"+0x%llx", (unsigned long long)((const char*)address - (const char*)module));
        return name + text;
    }
    return L"no loaded module (unloaded DLL?)";
}
// Deletes the oldest dumps so that `keep` remain.
inline void prune(const std::wstring& dir, int keep) {
    struct Item {
        std::wstring path;
        ULONGLONG time;
    };
    std::vector<Item> items;
    WIN32_FIND_DATAW data;
    HANDLE find = FindFirstFileW((dir + L"\\*.dmp").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) return;
    do items.push_back({dir + L"\\" + data.cFileName, ((ULONGLONG)data.ftLastWriteTime.dwHighDateTime << 32) | data.ftLastWriteTime.dwLowDateTime});
    while (FindNextFileW(find, &data));
    FindClose(find);
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.time > b.time; });
    for (size_t i = (size_t)keep; i < items.size(); ++i) DeleteFileW(items[i].path.c_str());
}
inline void log(const std::wstring& text) {
    auto& s = state();
    if (!s.config || s.config->empty()) return;
    HANDLE f = CreateFileW((*s.config + L".log").c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    auto line = std::to_wstring(GetCurrentProcessId()) + L" " + text + L"\r\n";
    char bytes[2048];
    int n = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int)line.size(), bytes, sizeof(bytes), nullptr, nullptr);
    DWORD put = 0;
    if (n > 0) WriteFile(f, bytes, (DWORD)n, &put, nullptr);
    CloseHandle(f);
}
struct Job {
    EXCEPTION_POINTERS* pointers;
    DWORD thread;
    bool dumped = false;
};
inline DWORD WINAPI work(void* argument) {
    auto* job = (Job*)argument;
    auto& s = state();
    auto* record = job->pointers->ExceptionRecord;
    auto where = describe(record->ExceptionAddress);
    wchar_t head[160];
    wsprintfW(head, L"crash: code 0x%08lx at 0x%llx (", record->ExceptionCode, (unsigned long long)(ULONG_PTR)record->ExceptionAddress);
    std::wstring line = std::wstring(head) + where + L")";
    if (record->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record->NumberParameters >= 2) {
        wchar_t extra[96];
        wsprintfW(extra, L", %ls 0x%llx", record->ExceptionInformation[0] == 8 ? L"executes" : record->ExceptionInformation[0] ? L"writes" : L"reads",
                  (unsigned long long)record->ExceptionInformation[1]);
        line += extra;
    }
    line += L", thread " + std::to_wstring(job->thread) + L", program " + s.program;
    auto dir = folder();
    std::wstring dump;
    if (!dir.empty() && makeFolders(dir)) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        wchar_t stamp[64];
        wsprintfW(stamp, L"-%04u%02u%02u-%02u%02u%02u-%lu.dmp", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, GetCurrentProcessId());
        dump = dir + L"\\" + s.program + stamp;
        using WriteFn = BOOL(WINAPI*)(HANDLE, DWORD, HANDLE, int, void*, void*, void*);
        HMODULE help = LoadLibraryExW(L"dbghelp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        auto write = help ? (WriteFn)GetProcAddress(help, "MiniDumpWriteDump") : nullptr;
        HANDLE file = write ? CreateFileW(dump.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr) : INVALID_HANDLE_VALUE;
        bool ok = false;
        if (file != INVALID_HANDLE_VALUE) {
            struct {
                DWORD thread;
                EXCEPTION_POINTERS* pointers;
                BOOL clientPointers;
            } __attribute__((packed)) info{job->thread, job->pointers, FALSE}; // MINIDUMP_EXCEPTION_INFORMATION is packed
            // DataSegs | IndirectlyReferencedMemory | UnloadedModules | ThreadInfo | ProcessThreadData
            const int type = 0x1 | 0x40 | 0x20 | 0x1000 | 0x100;
            ok = write(GetCurrentProcess(), GetCurrentProcessId(), file, type, &info, nullptr, nullptr) != FALSE;
            CloseHandle(file);
            if (!ok) DeleteFileW(dump.c_str());
        }
        if (help) FreeLibrary(help);
        job->dumped = ok;
        if (ok) prune(dir, Keep);
        line += ok ? L", dump " + dump : L", the minidump could not be written";
    } else
        line += L", no crash folder";
    log(line);
    return 0;
}
inline LONG WINAPI filter(EXCEPTION_POINTERS* pointers) {
    if (InterlockedExchange(&state().inside, 1)) return EXCEPTION_CONTINUE_SEARCH; // a crash inside the handler
    Job job{pointers, GetCurrentThreadId()};
    HANDLE worker = CreateThread(nullptr, 0, work, &job, 0, nullptr);
    if (worker) {
        WaitForSingleObject(worker, 30000);
        CloseHandle(worker);
    }
    return job.dumped ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
}
// `config`: the ini path (read when the crash happens, so it may be filled in later); the log is `<config>.log`.
inline void install(const wchar_t* program, const std::wstring* config) {
    auto& s = state();
    s.config = config;
    lstrcpynW(s.program, program, 64);
    SetUnhandledExceptionFilter(filter);
    std::set_terminate([] { RaiseException(TerminateCode, EXCEPTION_NONCONTINUABLE, 0, nullptr); });
}
// For the tests: crashes on purpose when both variables are set (never in a normal start).
inline void testFault() {
    wchar_t value[8]{}, dir[8]{};
    if (GetEnvironmentVariableW(L"SHELLARCHY_CRASH_TEST", value, 8) && value[0] == L'1' && GetEnvironmentVariableW(L"SHELLARCHY_CRASH_DIR", dir, 8))
        *(volatile int*)nullptr = 1;
}
} // namespace crash
