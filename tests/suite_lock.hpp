#pragma once
// Serialize with new suites and both spellings used by older suites (including the old escaped-string mistake).
#include <windows.h>
#include <cstdio>
#include <vector>
struct SuiteLock {
    std::vector<HANDLE> mutexes;
    SuiteLock() {
        for (auto name : {L"LocalAetherUI.TestSuite", L"Local\\AetherUI.TestSuite", L"Local\\Shellarchy.TestSuite"}) {
            auto mutex = CreateMutexW(nullptr, FALSE, name);
            if (!mutex) { fputs("FAIL: cannot create test suite lock\n", stderr); ExitProcess(1); }
            auto result = WaitForSingleObject(mutex, 0);
            if (result == WAIT_TIMEOUT) {
                fputs("waiting for another shell test run to finish...\n", stderr); fflush(stderr);
                result = WaitForSingleObject(mutex, 45 * 60 * 1000);
            }
            if (result != WAIT_OBJECT_0 && result != WAIT_ABANDONED) { CloseHandle(mutex); ExitProcess(1); }
            mutexes.push_back(mutex);
        }
    }
    ~SuiteLock() { for (auto mutex : mutexes) { ReleaseMutex(mutex); CloseHandle(mutex); } }
    SuiteLock(const SuiteLock&) = delete;
    SuiteLock& operator=(const SuiteLock&) = delete;
};
