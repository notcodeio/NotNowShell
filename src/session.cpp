#include <windows.h>
#include <shellapi.h>
#include <string>
#include <vector>
#include <cstdio>
#include <ctime>
#include "boot_log.hpp"
#include "startup_apps.hpp"
// The logon entry point (HKCU Winlogon\Shell points here). It starts the core with --shell, runs the sign-in programs
// Explorer would have started, and is the safety net: three failed starts within ten minutes (or Shift held at sign-in, or a
// missing core) hand this and every later sign-in to Explorer until `shell.ps1 -Action Enable` clears session-tripped.txt.
static constexpr int FailureLimit = 3, FailureWindowSeconds = 600, AutostartDelayMs = 2000;
static int stableSeconds() {
    wchar_t env[32]{};
    if (GetEnvironmentVariableW(L"NOTNOW_SESSION_STABLE_SECONDS", env, 32) > 0) {
        int v = _wtoi(env);
        if (v > 0) return v;
    }
    return 4;
}
static std::wstring stateDirectory() {
    wchar_t local[32768]{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", local, 32768);
    return std::wstring(local) + L"\\NotNow";
}
static void log(const std::wstring& path, const wchar_t* event, DWORD detail) {
    auto file = _wfopen(path.c_str(), L"a");
    if (!file) return;
    SYSTEMTIME time;
    GetSystemTime(&time);
    fwprintf(file, L"%04u-%02u-%02uT%02u:%02u:%02uZ pid=%lu %ls=%lu\n", time.wYear, time.wMonth, time.wDay, time.wHour,
             time.wMinute, time.wSecond, GetCurrentProcessId(), event, detail);
    fclose(file);
}
static std::vector<long long> failures(const std::wstring& path) {
    std::vector<long long> result;
    if (auto file = _wfopen(path.c_str(), L"r")) {
        long long value;
        while (fwscanf(file, L"%lld", &value) == 1) result.push_back(value);
        fclose(file);
    }
    return result;
}
// Explorer is started only when nobody else did (the core's watcher may have): a second explorer.exe would open a folder window.
static void explorer() {
    Sleep(2000);
    if (!FindWindowW(L"Shell_TrayWnd", nullptr)) ShellExecuteW(nullptr, L"open", L"explorer.exe", nullptr, nullptr, SW_SHOWNORMAL);
}
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    writeBootEarly();
    wchar_t path[32768];
    GetModuleFileNameW(nullptr, path, 32768);
    std::wstring root = path;
    root.resize(root.find_last_of(L"\\/"));
    auto report = root + L"\\session-start.log";
    auto state = stateDirectory(), failureFile = state + L"\\session-failures.txt", trippedFile = state + L"\\session-tripped.txt";
    CreateDirectoryW(state.c_str(), nullptr);
    log(report, L"entry", 0);
    auto core = root + L"\\NotNow.exe", command = L"\"" + core + L"\" --shell";
    auto now = (long long)time(nullptr);
    std::vector<long long> recent;
    for (auto stamp : failures(failureFile))
        if (now - stamp < FailureWindowSeconds) recent.push_back(stamp);
    bool tripped = GetFileAttributesW(trippedFile.c_str()) != INVALID_FILE_ATTRIBUTES;
    if (!tripped && (int)recent.size() >= FailureLimit) {
        if (auto file = _wfopen(trippedFile.c_str(), L"w")) fclose(file);
        tripped = true;
        log(report, L"tripped", (DWORD)recent.size());
    }
    if (tripped || (GetAsyncKeyState(VK_SHIFT) & 0x8000) ||
        GetFileAttributesW(core.c_str()) == INVALID_FILE_ATTRIBUTES) {
        log(report, L"explorerInstead", tripped);
        explorer();
        return 0;
    }
    auto fail = [&](DWORD code) {
        if (auto file = _wfopen(failureFile.c_str(), L"a")) {
            fwprintf(file, L"%lld\n", now);
            fclose(file);
        }
        log(report, L"failure", code);
        explorer();
    };
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(core.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, root.c_str(), &startup,
                        &process)) {
        auto error = GetLastError();
        log(report, L"CreateProcessError", error);
        fail(error);
        return (int)error;
    }
    log(report, L"corePID", process.dwProcessId);
    CloseHandle(process.hThread);
    // Stay while the start is young: an early nonzero exit is a failure, a core that lives StableSeconds clears the count.
    // After that the core's own watcher owns recovery, so this process is not a resident service.
    DWORD code = 0, wait = WaitForSingleObject(process.hProcess, AutostartDelayMs);
    int stable = stableSeconds();
    if (wait == WAIT_TIMEOUT) {
        log(report, L"startupRunning", 0);
        log(report, L"autostarted", startupapps::runAll(L"NotNow"));
        int remainingMs = (stable * 1000) - AutostartDelayMs;
        if (remainingMs > 0) wait = WaitForSingleObject(process.hProcess, remainingMs);
    }
    if (wait == WAIT_OBJECT_0) {
        GetExitCodeProcess(process.hProcess, &code);
        log(report, L"earlyExit", code);
        if (code) fail(code);
    } else
        DeleteFileW(failureFile.c_str());
    CloseHandle(process.hProcess);
    return 0;
}
