#pragma once
// Test programs that start a shell, hook the keyboard, register hotkeys or move the work area share one machine: two of them
// running at once (agents in parallel sessions, a second build.ps1) disturb each other and fail at random. Every such program
// takes this named mutex first and waits for the run that holds it.
#include <windows.h>
#include <cstdio>
struct SuiteLock {
    HANDLE mutex = nullptr;
    SuiteLock() {
        mutex = CreateMutexW(nullptr, FALSE, L"Local\AetherUI.TestSuite");
        if (!mutex) return;
        if (WaitForSingleObject(mutex, 0) == WAIT_TIMEOUT) {
            fputs("waiting for another AetherUI test run to finish...\n", stderr);
            fflush(stderr);
            WaitForSingleObject(mutex, 45 * 60 * 1000); // a run that died leaves the mutex abandoned, which also wakes us
        }
    }
    ~SuiteLock() {
        if (!mutex) return;
        ReleaseMutex(mutex);
        CloseHandle(mutex);
    }
    SuiteLock(const SuiteLock&) = delete;
    SuiteLock& operator=(const SuiteLock&) = delete;
};
