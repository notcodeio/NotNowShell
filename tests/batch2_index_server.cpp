#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <string>
#include <cstdio>
#include <tlhelp32.h>
static std::wstring isolatedName;
static HANDLE WINAPI isolatedPipe(LPCWSTR, DWORD access, DWORD mode, DWORD instances, DWORD outSize, DWORD inSize,
                                  DWORD timeout, LPSECURITY_ATTRIBUTES security) {
    return CreateNamedPipeW(isolatedName.c_str(), access, mode, instances, outSize, inSize, timeout, security);
}
#define CreateNamedPipeW isolatedPipe
#include "../src/index.cpp"
#undef CreateNamedPipeW
static unsigned threadCount(DWORD pid) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 entry{sizeof(entry)};
    unsigned count = 0;
    if (Thread32First(snapshot, &entry)) do { if (entry.th32OwnerProcessID == pid) ++count; } while (Thread32Next(snapshot, &entry));
    CloseHandle(snapshot);
    return count;
}
int wmain(int argc, wchar_t** argv) {
    if (argc > 1) { isolatedName = argv[1]; serve(); return 0; }
    isolatedName = L"\\\\.\\pipe\\Shellarchy.Batch2.Server." + std::to_wstring(GetCurrentProcessId());
    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    auto command = L"\"" + std::wstring(exe) + L"\" " + isolatedName;
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION child{};
    if (!CreateProcessW(exe, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &child)) return 2;
    for (auto end = GetTickCount64() + 3000; !WaitNamedPipeW(isolatedName.c_str(), 20) && GetTickCount64() < end;) Sleep(5);
    unsigned initialThreads = threadCount(child.dwProcessId);
    std::vector<HANDLE> clients;
    for (int i = 0; i < 12; ++i) {
        HANDLE client = CreateFileW(isolatedName.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (client != INVALID_HANDLE_VALUE) clients.push_back(client);
        Sleep(15);
    }
    unsigned threads = threadCount(child.dwProcessId);
    bool bounded = clients.size() <= 4 && threads <= initialThreads + 1;
    printf("server: held clients=%zu threads=%u->%u\n", clients.size(), initialThreads, threads);
    if (!bounded) printf("FAIL server rejects clients above its fixed capacity\n");
    for (HANDLE client : clients) CloseHandle(client);
    fileindex::PipeDeadline deadline(1500);
    std::wstring response;
    fileindex::Reply status;
    bool healthy = fileindex::pipeExchange(isolatedName, L"S", response, 256, deadline) &&
                   fileindex::decodeReply(response, status) && status.state == 1;
    if (!healthy) printf("FAIL real client reads a valid response from bounded server (error=%lu response=%zu state=%d)\n",
                         GetLastError(), response.size(), status.state);
    bool quit = false;
    for (auto end = GetTickCount64() + 3000; !quit && GetTickCount64() < end;) {
        wchar_t reply[32]{};
        DWORD got = 0;
        quit = CallNamedPipeW(isolatedName.c_str(), (void*)L"X", sizeof(wchar_t), reply, sizeof(reply), &got, 50) != FALSE;
        if (!quit) Sleep(10);
    }
    bool closed = WaitForSingleObject(child.hProcess, 3000) == WAIT_OBJECT_0;
    if (!closed) printf("FAIL own server fixture did not exit after quit request\n");
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    printf("%d/3 batch2 index server checks passed\n", (int)bounded + (int)healthy + (int)closed);
    return bounded && healthy && closed ? 0 : 1;
}
