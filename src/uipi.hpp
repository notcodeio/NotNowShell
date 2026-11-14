#pragma once
// Windows does not let a normal program send keys to a window that runs as administrator (UIPI): SendInput looks like it worked
// and nothing arrives. The clipboard history and the on-screen keyboard ask this first and tell the user what to do instead.
#include <windows.h>
namespace uipi {
// True when `window` belongs to a process with a higher integrity level than ours: we are not elevated and cannot even read its token.
inline bool blocksInput(HWND window) {
    if (!window) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (!pid || pid == GetCurrentProcessId()) return false;
    HANDLE self = nullptr;
    bool selfElevated = false;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &self)) {
        TOKEN_ELEVATION e{};
        DWORD got = 0;
        if (GetTokenInformation(self, TokenElevation, &e, sizeof(e), &got)) selfElevated = e.TokenIsElevated != 0;
        CloseHandle(self);
    }
    if (selfElevated) return false;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return GetLastError() == ERROR_ACCESS_DENIED;
    HANDLE token = nullptr;
    bool denied = false;
    if (OpenProcessToken(process, TOKEN_QUERY, &token)) CloseHandle(token);
    else denied = GetLastError() == ERROR_ACCESS_DENIED;
    CloseHandle(process);
    return denied;
}
} // namespace uipi
