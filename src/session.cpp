#include <windows.h>
#include <shellapi.h>
#include <string>
#include <cstdio>
#include "boot_log.hpp"
static void log(const std::wstring& path, const wchar_t* event, DWORD detail) {
    auto file = _wfopen(path.c_str(), L"a");
    if (!file) return;
    SYSTEMTIME time;
    GetSystemTime(&time);
    fwprintf(file, L"%04u-%02u-%02uT%02u:%02u:%02uZ pid=%lu %ls=%lu\n", time.wYear, time.wMonth, time.wDay, time.wHour,
             time.wMinute, time.wSecond, GetCurrentProcessId(), event, detail);
    fclose(file);
}
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    writeBootEarly();
    wchar_t path[32768];
    GetModuleFileNameW(nullptr, path, 32768);
    std::wstring root = path;
    root.resize(root.find_last_of(L"\\/"));
    auto report = root + L"\\session-start.log";
    log(report, L"entry", 0);
    auto core = root + L"\\Shellarchy.exe", command = L"\"" + core + L"\" --shell";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(core.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, root.c_str(), &startup,
                        &process)) {
        auto error = GetLastError();
        log(report, L"CreateProcessError", error);
        ShellExecuteW(nullptr, L"open", L"explorer.exe", nullptr, nullptr, SW_SHOWNORMAL);
        return (int)error;
    }
    log(report, L"corePID", process.dwProcessId);
    CloseHandle(process.hThread);
    // Stay only through early startup. The core's independent watcher owns
    // long-term recovery, so this entrypoint is not another resident service.
    auto state = WaitForSingleObject(process.hProcess, 3000);
    if (state == WAIT_OBJECT_0) {
        DWORD code = 0;
        GetExitCodeProcess(process.hProcess, &code);
        log(report, L"earlyExit", code);
        if (code) ShellExecuteW(nullptr, L"open", L"explorer.exe", nullptr, nullptr, SW_SHOWNORMAL);
    } else
        log(report, L"startupRunning", 0);
    CloseHandle(process.hProcess);
    return 0;
}
