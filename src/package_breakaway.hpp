#pragma once
// Registry writes that must reach the REAL HKCU from a Store (MSIX) copy (review 13.11.2026, item 3).
// Measured on a locally registered package (Windows 11 26300, 13.11.2026, probe in %TEMP%\pkgprobe, not a Store install):
//   * HKCU\Software and %APPDATA%/%LOCALAPPDATA% writes of the package's own process go to a private copy (LocalCache, package
//     hive) that Windows, Explorer and other programs never see; a child .exe of the package inherits the same view (the helper
//     programs and the recovery watcher therefore see what the core wrote);
//   * a child that is NOT part of the package (reg.exe, cmd.exe, any user program) writes to the real registry and real folders.
// So the Windows dark/light mode and the Snap switches (read by Windows itself) are written by `reg.exe`. The policy attribute
// BREAKAWAY_ENABLE_PROCESS_TREE ("children outside the runtime") is passed as the documented way; the probe showed the same
// result without it. Item 8 (programs started by the ShellExecuteEx fallback): such programs are foreign exes and stay outside,
// so nothing is done for them.
#include <windows.h>
#include <string>
#include <vector>
#include "store_package.hpp"
namespace pkgbreak {
inline constexpr DWORD DesktopAppPolicyAttribute = 0x00020012; // ProcThreadAttributeValue(ProcThreadAttributeDesktopAppPolicy = 18, input)
inline constexpr DWORD BreakawayEnableProcessTree = 0x01;      // PROCESS_CREATION_DESKTOP_APP_BREAKAWAY_ENABLE_PROCESS_TREE

inline std::wstring systemFile(const wchar_t* name) {
    wchar_t folder[MAX_PATH]{};
    UINT length = GetSystemDirectoryW(folder, MAX_PATH);
    return (length && length < MAX_PATH ? std::wstring(folder) : std::wstring(L"C:\\Windows\\System32")) + L"\\" + name;
}
// Starts `commandLine` outside the package. `application` is the program file (or empty: taken from the command line).
// timeoutMs 0 = do not wait; otherwise waits and returns the exit code through `exitCode`. False when it could not be started
// (the caller then falls back to the normal way). `hidden`: no console window.
inline bool spawn(const std::wstring& application, const std::wstring& commandLine, const wchar_t* directory = nullptr, DWORD timeoutMs = 0,
                  DWORD* exitCode = nullptr, bool hidden = true, DWORD policy = BreakawayEnableProcessTree) {
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    if (!size) return false;
    std::vector<char> storage(size);
    auto list = (LPPROC_THREAD_ATTRIBUTE_LIST)storage.data();
    if (!InitializeProcThreadAttributeList(list, 1, 0, &size)) return false;
    bool ok = UpdateProcThreadAttribute(list, 0, DesktopAppPolicyAttribute, &policy, sizeof(policy), nullptr, nullptr) != FALSE;
    PROCESS_INFORMATION pi{};
    if (ok) {
        STARTUPINFOEXW startup{};
        startup.StartupInfo.cb = sizeof(startup);
        startup.lpAttributeList = list;
        std::wstring line = commandLine; // CreateProcess may edit the buffer
        line.push_back(L'\0');
        ok = CreateProcessW(application.empty() ? nullptr : application.c_str(), &line[0], nullptr, nullptr, FALSE,
                            EXTENDED_STARTUPINFO_PRESENT | (hidden ? CREATE_NO_WINDOW : 0), nullptr, directory,
                            &startup.StartupInfo, &pi) != FALSE;
    }
    DeleteProcThreadAttributeList(list);
    if (!ok) return false;
    if (timeoutMs) {
        if (WaitForSingleObject(pi.hProcess, timeoutMs) == WAIT_OBJECT_0) {
            if (exitCode) GetExitCodeProcess(pi.hProcess, exitCode);
        } else {
            ok = false; // still running: do not report success
        }
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return ok;
}
// One DWORD value of HKCU (or none: `value` < 0 deletes it) written by reg.exe outside the package. False when it failed.
inline bool setUserDword(const std::wstring& subkey, const wchar_t* name, int value) {
    auto reg = systemFile(L"reg.exe");
    std::wstring key = L"HKCU\\" + subkey;
    std::wstring line = L"\"" + reg + L"\" " + (value < 0 ? L"delete" : L"add") + L" \"" + key + L"\" /v \"" + name + L"\"";
    if (value >= 0) line += L" /t REG_DWORD /d " + std::to_wstring(value);
    line += L" /f";
    DWORD code = 1;
    if (!spawn(reg, line, nullptr, 8000, &code, true)) return false;
    return code == 0 || (value < 0 && code == 1); // delete of a value that is not there answers 1
}
} // namespace pkgbreak
