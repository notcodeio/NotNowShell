#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include <string>
#include <cstdio>
struct Batch2ChildResult { bool exited = false; DWORD code = 0; SIZE_T peakBytes = 0; ULONGLONG elapsed = 0; };
inline Batch2ChildResult batch2Child(const std::wstring& arguments, DWORD deadline = 2000) {
    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    auto command = L"\"" + std::wstring(exe) + L"\" " + arguments;
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_PROCESS_MEMORY | JOB_OBJECT_LIMIT_JOB_MEMORY | JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    limits.ProcessMemoryLimit = 256u << 20;
    limits.JobMemoryLimit = 256u << 20;
    if (!job || !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) return {};
    STARTUPINFOW si{sizeof(si)};
    HANDLE readLog = nullptr, writeLog = nullptr;
    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    if (!CreatePipe(&readLog, &writeLog, &security, 0)) { CloseHandle(job); return {}; }
    SetHandleInformation(readLog, HANDLE_FLAG_INHERIT, 0);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = writeLog;
    si.hStdError = writeLog;
    PROCESS_INFORMATION pi{};
    Batch2ChildResult result;
    auto start = GetTickCount64();
    if (CreateProcessW(exe, command.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED | CREATE_NO_WINDOW,
                        nullptr, nullptr, &si, &pi)) {
        if (AssignProcessToJobObject(job, pi.hProcess)) {
            ResumeThread(pi.hThread);
            result.exited = WaitForSingleObject(pi.hProcess, deadline) == WAIT_OBJECT_0;
            PROCESS_MEMORY_COUNTERS_EX memory{};
            memory.cb = sizeof(memory);
            if (GetProcessMemoryInfo(pi.hProcess, (PROCESS_MEMORY_COUNTERS*)&memory, sizeof(memory)))
                result.peakBytes = memory.PeakPagefileUsage;
            if (result.exited) GetExitCodeProcess(pi.hProcess, &result.code);
        }
        // Closing the job only terminates our suspended/timed-out test child.
        if (!result.exited) TerminateProcess(pi.hProcess, 124);
        WaitForSingleObject(pi.hProcess, 1000);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    result.elapsed = GetTickCount64() - start;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION measured{};
    if (QueryInformationJobObject(job, JobObjectExtendedLimitInformation, &measured, sizeof(measured), nullptr))
        result.peakBytes = std::max<SIZE_T>(result.peakBytes, measured.PeakJobMemoryUsed);
    CloseHandle(writeLog);
    char log[8192];
    DWORD read = 0;
    while (ReadFile(readLog, log, sizeof(log), &read, nullptr) && read) fwrite(log, 1, read, stdout);
    CloseHandle(readLog);
    CloseHandle(job);
    return result;
}
