#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <atomic>
#include <algorithm>
#include <string>
#include <vector>
#define SHELLARCHY_INDEX_DEADLINES 1
namespace fileindex {
constexpr unsigned PipeClients = 4;
// The same deadline spans connect, write and read; cancellation is polled only
// on workers. No OVERLAPPED or buffer is released before cancellation completes.
struct PipeDeadline {
    ULONGLONG end;
    const std::atomic<unsigned>* generation;
    unsigned expected;
    explicit PipeDeadline(DWORD timeout, const std::atomic<unsigned>* value = nullptr, unsigned mine = 0)
        : end(GetTickCount64() + std::min<DWORD>(timeout, 2000)), generation(value), expected(mine) {}
    DWORD left() const {
        if (generation && generation->load() != expected) return 0;
        auto now = GetTickCount64();
        return now < end ? (DWORD)(end - now) : 0;
    }
};
struct PipeHandle {
    HANDLE value = INVALID_HANDLE_VALUE;
    explicit PipeHandle(HANDLE handle = INVALID_HANDLE_VALUE) : value(handle) {}
    ~PipeHandle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
    PipeHandle(const PipeHandle&) = delete;
    PipeHandle& operator=(const PipeHandle&) = delete;
};
inline bool pipeComplete(HANDLE pipe, BOOL started, OVERLAPPED& op, DWORD& bytes, PipeDeadline& deadline) {
    if (started) return true;
    if (GetLastError() != ERROR_IO_PENDING) return false;
    while (DWORD left = deadline.left()) {
        DWORD wait = WaitForSingleObject(op.hEvent, std::min<DWORD>(left, 20));
        if (wait == WAIT_OBJECT_0) return GetOverlappedResult(pipe, &op, &bytes, FALSE) != FALSE;
        if (wait != WAIT_TIMEOUT) break;
    }
    CancelIoEx(pipe, &op);
    DWORD ignored = 0;
    GetOverlappedResult(pipe, &op, &ignored, TRUE);
    return false;
}
inline bool pipeTransfer(HANDLE pipe, bool writing, void* buffer, DWORD size, DWORD& bytes, PipeDeadline& deadline) {
    bytes = 0;
    if (!deadline.left()) return false;
    PipeHandle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!event.value) return false;
    OVERLAPPED op{};
    op.hEvent = event.value;
    BOOL started = writing ? WriteFile(pipe, buffer, size, &bytes, &op) : ReadFile(pipe, buffer, size, &bytes, &op);
    return pipeComplete(pipe, started, op, bytes, deadline);
}
inline bool pipeConnect(HANDLE pipe, PipeDeadline& deadline) {
    PipeHandle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!event.value || !deadline.left()) return false;
    OVERLAPPED op{};
    op.hEvent = event.value;
    BOOL connected = ConnectNamedPipe(pipe, &op);
    if (!connected && GetLastError() == ERROR_PIPE_CONNECTED) return true;
    DWORD bytes = 0;
    return pipeComplete(pipe, connected, op, bytes, deadline);
}
inline bool pipeExchange(const std::wstring& name, const std::wstring& request, std::wstring& response,
                         size_t capacity, PipeDeadline& deadline) {
    PipeHandle pipe;
    while (DWORD left = deadline.left()) {
        pipe.value = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                 FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (pipe.value != INVALID_HANDLE_VALUE) break;
        DWORD error = GetLastError();
        // Fixed workers briefly close/recreate their instances after a client.
        // A missing/closing instance during that hand-off is not a fatal reply.
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_NO_DATA) {
            Sleep(std::min<DWORD>(left, 10));
            continue;
        }
        if (error != ERROR_PIPE_BUSY) return false;
        // A zero WaitNamedPipe timeout has special semantics; never pass zero.
        WaitNamedPipeW(name.c_str(), std::min<DWORD>(left, 20));
    }
    if (pipe.value == INVALID_HANDLE_VALUE || !deadline.left()) return false;
    DWORD mode = PIPE_READMODE_MESSAGE;
    if (!SetNamedPipeHandleState(pipe.value, &mode, nullptr, nullptr)) return false;
    DWORD bytes = 0, size = (DWORD)(request.size() * sizeof(wchar_t));
    if (!pipeTransfer(pipe.value, true, (void*)request.data(), size, bytes, deadline) || bytes != size) return false;
    std::vector<wchar_t> buffer(capacity);
    if (!pipeTransfer(pipe.value, false, buffer.data(), (DWORD)(buffer.size() * sizeof(wchar_t)), bytes, deadline) ||
        bytes % sizeof(wchar_t)) return false;
    response.assign(buffer.data(), bytes / sizeof(wchar_t));
    return deadline.left() != 0;
}
} // namespace fileindex
