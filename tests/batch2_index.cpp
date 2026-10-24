#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <atomic>
#include <thread>
#include <cstdio>
#include <string>
#include <tlhelp32.h>
static std::wstring testPipe;
static HANDLE WINAPI isolatedCreate(LPCWSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES security,
                                    DWORD disposition, DWORD flags, HANDLE model) {
    if (std::wstring(name).find(L"\\\\.\\pipe\\Shellarchy.Index.") == 0) name = testPipe.c_str();
    return CreateFileW(name, access, share, security, disposition, flags, model);
}
static BOOL WINAPI isolatedCall(LPCWSTR, LPVOID request, DWORD length, LPVOID reply, DWORD capacity, LPDWORD got, DWORD timeout) {
    return CallNamedPipeW(testPipe.c_str(), request, length, reply, capacity, got, timeout);
}
#define CreateFileW isolatedCreate
#define CallNamedPipeW isolatedCall
#include "../src/file_index_client.hpp"
#undef CreateFileW
#undef CallNamedPipeW
static unsigned threads() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 entry{sizeof(entry)};
    unsigned n = 0;
    if (Thread32First(snap, &entry)) do { if (entry.th32OwnerProcessID == GetCurrentProcessId()) ++n; } while (Thread32Next(snap, &entry));
    CloseHandle(snap);
    return n;
}
int main() {
    testPipe = L"\\\\.\\pipe\\Shellarchy.Batch2.Index." + std::to_wstring(GetCurrentProcessId());
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::atomic<unsigned> accepted{0};
    std::thread server([&] {
        while (WaitForSingleObject(stop, 0) != WAIT_OBJECT_0) {
            HANDLE pipe = CreateNamedPipeW(testPipe.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
                                           PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT, 1, 8192, 8192, 0, nullptr);
            if (pipe == INVALID_HANDLE_VALUE) return;
            OVERLAPPED op{};
            op.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            BOOL connected = ConnectNamedPipe(pipe, &op);
            DWORD error = connected ? ERROR_SUCCESS : GetLastError();
            SetEvent(ready);
            HANDLE wait[] = {stop, op.hEvent};
            if (connected || error == ERROR_PIPE_CONNECTED ||
                (error == ERROR_IO_PENDING && WaitForMultipleObjects(2, wait, FALSE, 3000) == WAIT_OBJECT_0 + 1)) {
                ++accepted;
                wchar_t data[4096];
                DWORD got = 0;
                ResetEvent(op.hEvent);
                if (!ReadFile(pipe, data, sizeof(data), &got, &op) && GetLastError() == ERROR_IO_PENDING)
                    WaitForMultipleObjects(2, wait, FALSE, 2250);
                // Read a second message without replying. A cancelled/closed client
                // wakes this read; the old blocking client stays stuck for 2250 ms.
                ResetEvent(op.hEvent);
                if (!ReadFile(pipe, data, sizeof(data), &got, &op) && GetLastError() == ERROR_IO_PENDING)
                    WaitForMultipleObjects(2, wait, FALSE, 2250);
            }
            CancelIoEx(pipe, &op);
            DWORD ignored = 0;
            GetOverlappedResult(pipe, &op, &ignored, TRUE);
            DisconnectNamedPipe(pipe);
            CloseHandle(pipe);
            CloseHandle(op.hEvent);
        }
    });
    WaitForSingleObject(ready, 3000);
    std::atomic<bool> done{false};
    ULONGLONG elapsed = 0, heartbeat = 0;
    std::thread client([&] {
        fileindex::Reply reply;
        auto start = GetTickCount64();
        fileindex::query(L"test", 10, reply, false, 1500);
        elapsed = GetTickCount64() - start;
        done = true;
    });
    auto last = GetTickCount64();
    while (!done) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
        auto now = GetTickCount64();
        heartbeat = std::max(heartbeat, now - last);
        last = now;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
    }
    client.join();
    int checks = 0, failed = 0;
    auto check = [&](bool ok, const char* text) { ++checks; if (!ok) { ++failed; printf("FAIL %s\n", text); } };
    printf("silent pipe: %llu ms; UI heartbeat max: %llu ms\n", elapsed, heartbeat);
    check(accepted > 0, "silent test server was connected");
    check(elapsed <= 2000, "whole transaction deadline releases client within 2 seconds");
    check(heartbeat <= 100, "UI heartbeat stays within 100 ms");
#ifdef SHELLARCHY_INDEX_DEADLINES
    DWORD handlesBefore = 0, handlesAfter = 0;
    GetProcessHandleCount(GetCurrentProcess(), &handlesBefore);
    unsigned threadsBefore = threads();
    unsigned connectedBefore = accepted;
    std::atomic<unsigned> generation{0};
    std::atomic<bool> cancelling{true};
    std::thread canceller([&] {
        unsigned seen = connectedBefore;
        while (cancelling) {
            if (accepted > seen) { seen = accepted; ++generation; }
            Sleep(1);
        }
    });
    unsigned cancelled = 0;
    for (int i = 0; i < 100; ++i) {
        for (auto end = GetTickCount64() + 1000; !WaitNamedPipeW(testPipe.c_str(), 20) && GetTickCount64() < end;) Sleep(1);
        fileindex::Reply reply;
        auto start = GetTickCount64();
        unsigned mine = generation;
        bool answered = fileindex::query(L"cancel", 10, reply, false, 1500, &generation, mine);
        if (!answered && GetTickCount64() - start < 500) ++cancelled;
    }
    cancelling = false;
    canceller.join();
    GetProcessHandleCount(GetCurrentProcess(), &handlesAfter);
    printf("cancelled=%u connected=%u handles=%lu->%lu threads=%u->%u\n", cancelled,
           accepted.load() - connectedBefore, handlesBefore, handlesAfter, threadsBefore, threads());
    check(accepted - connectedBefore == 100 && cancelled == 100, "100 connected operations cancel promptly");
    check(handlesAfter <= handlesBefore + 2, "100 cancels do not leak handles");
    check(threads() == threadsBefore, "100 cancels do not retain threads");
#endif
    SetEvent(stop);
    server.join();
    CloseHandle(ready);
    CloseHandle(stop);
    printf("%d/%d batch2 index checks passed\n", checks - failed, checks);
    return failed ? 1 : 0;
}
