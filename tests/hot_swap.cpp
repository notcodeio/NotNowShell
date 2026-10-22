#include "suite_lock.hpp"
#include "../src/common.hpp"
#include <iostream>
static int checks = 0;
static void check(bool ok, const char* name) {
    ++checks;
    std::cout << (ok ? "PASS " : "FAIL ") << name << std::endl;
    if (!ok) ExitProcess(1);
}
int wmain(int argc, wchar_t** argv) {
    SuiteLock suiteLock; // one system-touching test run at a time (suite_lock.hpp)
    if (argc < 2) return 2;
    if (argc > 1) {
        wchar_t temp[MAX_PATH]{};
        GetTempPathW(MAX_PATH, temp);
        auto config = std::wstring(temp) + L"Shellarchy.HotSwap." + std::to_wstring(GetCurrentProcessId()) + L".ini";
        check(WritePrivateProfileStringW(L"modules", L"panel", L"0", config.c_str()) != 0,
              "hot swap refusal fixture configured without panel");
        auto desktopName = L"Shellarchy.HotSwap.Test." + std::to_wstring(GetCurrentProcessId());
        auto desktop = CreateDesktopW(desktopName.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
        check(desktop != nullptr, "hot swap refusal uses a private desktop");
        STARTUPINFOW startup{sizeof(startup)};
        startup.lpDesktop = desktopName.data();
        PROCESS_INFORMATION child{};
        auto command = L"\"" + std::wstring(argv[1]) + L"\" --hot-swap --config \"" + config + L"\"";
        check(CreateProcessW(argv[1], command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                             &startup, &child) != 0,
              "hot swap refusal starts real core");
        auto exited = WaitForSingleObject(child.hProcess, 5000) == WAIT_OBJECT_0;
        if (!exited) TerminateProcess(child.hProcess, 99);
        DWORD code = 99;
        GetExitCodeProcess(child.hProcess, &code);
        check(exited && code == 11, "missing required panel rejects hot swap before registry writes or termination");
        CloseHandle(child.hThread);
        CloseHandle(child.hProcess);
        CloseDesktop(desktop);
        DeleteFileW(config.c_str());
    }
    std::cout << checks << " hot swap precondition checks passed" << std::endl;
}
