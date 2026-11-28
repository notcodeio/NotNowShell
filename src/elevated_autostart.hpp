#pragma once
// Optional elevated startup via Windows Task Scheduler (/RL HIGHEST) for desktop (non-Store) builds.
// Allows NotNow Shell to tile and manage administrator windows (UIPI) without UAC prompts at logon.
// Store (MSIX) packages never register elevated scheduled tasks.

#include "store_package.hpp"
#include <sddl.h>
#include <string>
#include <vector>

namespace elevated_autostart {

inline constexpr const wchar_t* TaskName = L"NotNowShellElevated";

inline bool isElevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    bool elevated = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size) && elevation.TokenIsElevated != 0;
    CloseHandle(token);
    return elevated;
}

inline std::wstring escapeXml(const std::wstring& value) {
    std::wstring out;
    out.reserve(value.size());
    for (wchar_t ch : value) {
        if (ch == L'&') out += L"&amp;";
        else if (ch == L'<') out += L"&lt;";
        else if (ch == L'>') out += L"&gt;";
        else if (ch == L'"') out += L"&quot;";
        else if (ch == L'\'') out += L"&apos;";
        else out.push_back(ch);
    }
    return out;
}

inline std::wstring currentUserSid() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return {};
    DWORD needed = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &needed);
    std::vector<BYTE> buffer(needed);
    std::wstring sidText;
    if (needed && GetTokenInformation(token, TokenUser, buffer.data(), needed, &needed)) {
        auto* user = reinterpret_cast<const TOKEN_USER*>(buffer.data());
        LPWSTR raw = nullptr;
        if (ConvertSidToStringSidW(user->User.Sid, &raw) && raw) {
            sidText = raw;
            LocalFree(raw);
        }
    }
    CloseHandle(token);
    return sidText;
}

inline std::wstring buildTaskXml(const std::wstring& exe, const std::wstring& args, const std::wstring& userSid) {
    std::wstring xml = L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>\r\n"
                       L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\r\n"
                       L"  <Triggers><LogonTrigger><Enabled>true</Enabled>";
    if (!userSid.empty()) xml += L"<UserId>" + escapeXml(userSid) + L"</UserId>";
    xml += L"</LogonTrigger></Triggers>\r\n"
           L"  <Principals><Principal id=\"Author\">";
    if (!userSid.empty()) xml += L"<UserId>" + escapeXml(userSid) + L"</UserId>";
    xml += L"<LogonType>InteractiveToken</LogonType><RunLevel>HighestAvailable</RunLevel></Principal></Principals>\r\n"
           L"  <Settings><MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>"
           L"<DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>"
           L"<StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>"
           L"<AllowHardTerminate>false</AllowHardTerminate>"
           L"<ExecutionTimeLimit>PT0S</ExecutionTimeLimit>"
           L"<Priority>7</Priority></Settings>\r\n"
           L"  <Actions Context=\"Author\"><Exec><Command>" + escapeXml(exe) + L"</Command>";
    if (!args.empty()) xml += L"<Arguments>" + escapeXml(args) + L"</Arguments>";
    xml += L"</Exec></Actions>\r\n</Task>\r\n";
    return xml;
}

inline bool runSchtasks(const std::wstring& arguments, DWORD* exitCode = nullptr) {
    wchar_t sysDir[MAX_PATH]{};
    GetSystemDirectoryW(sysDir, MAX_PATH);
    std::wstring exe = std::wstring(sysDir) + L"\\schtasks.exe";
    std::wstring cmd = L"\"" + exe + L"\" " + arguments;
    STARTUPINFOW si{sizeof(si)};
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
        return false;
    DWORD wait = WaitForSingleObject(pi.hProcess, 10000);
    DWORD code = 1;
    bool ok = wait == WAIT_OBJECT_0 && GetExitCodeProcess(pi.hProcess, &code);
    if (exitCode) *exitCode = code;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return ok && code == 0;
}

inline bool writeUtf16File(const std::wstring& path, const std::wstring& content) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    const WORD bom = 0xFEFF;
    DWORD written = 0;
    bool ok = WriteFile(file, &bom, sizeof(bom), &written, nullptr) &&
              (content.empty() || WriteFile(file, content.data(), (DWORD)(content.size() * sizeof(wchar_t)), &written, nullptr));
    CloseHandle(file);
    return ok;
}

inline bool enabled(const wchar_t* taskName = TaskName, bool packaged = storepkg::packaged()) {
    if (packaged) return false;
    DWORD code = 1;
    return runSchtasks(std::wstring(L"/Query /TN \"") + taskName + L"\"", &code);
}

inline bool applyDirect(bool enable, const std::wstring& exe, const std::wstring& args, const wchar_t* taskName = TaskName,
                        bool packaged = storepkg::packaged()) {
    if (packaged) return false;
    if (!enable) {
        DWORD code = 1;
        if (runSchtasks(std::wstring(L"/Delete /TN \"") + taskName + L"\" /F", &code)) return true;
        return !enabled(taskName, packaged);
    }
    wchar_t tempDir[MAX_PATH]{}, tempFile[MAX_PATH]{};
    if (!GetTempPathW(MAX_PATH, tempDir) || !GetTempFileNameW(tempDir, L"nnw", 0, tempFile)) return false;
    std::wstring xmlPath = std::wstring(tempFile) + L".xml";
    DeleteFileW(tempFile);
    auto xml = buildTaskXml(exe, args, currentUserSid());
    bool ok = writeUtf16File(xmlPath, xml) &&
              runSchtasks(std::wstring(L"/Create /TN \"") + taskName + L"\" /XML \"" + xmlPath + L"\" /F");
    DeleteFileW(xmlPath.c_str());
    return ok;
}

inline bool apply(bool enable, const std::wstring& exe, const std::wstring& args, bool allowPrompt,
                  const wchar_t* taskName = TaskName, bool packaged = storepkg::packaged()) {
    if (packaged) return false;
    if (isElevated()) return applyDirect(enable, exe, args, taskName, packaged);
    if (!allowPrompt) return false;
    std::wstring params = std::wstring(L"--elevated-autostart ") + (enable ? L"on" : L"off");
    SHELLEXECUTEINFOW info{sizeof(info)};
    info.fMask = SEE_MASK_NOCLOSEPROCESS;
    info.lpVerb = L"runas";
    info.lpFile = exe.c_str();
    info.lpParameters = params.c_str();
    info.nShow = SW_HIDE;
    if (!ShellExecuteExW(&info)) return false;
    DWORD code = 1;
    bool exited = false;
    if (info.hProcess) {
        ULONGLONG start = GetTickCount64();
        for (;;) {
            ULONGLONG elapsed = GetTickCount64() - start;
            if (elapsed >= 15000) break;
            DWORD wait = MsgWaitForMultipleObjects(1, &info.hProcess, FALSE, (DWORD)(15000 - elapsed), QS_SENDMESSAGE);
            if (wait == WAIT_OBJECT_0) { exited = true; break; }
            if (wait != WAIT_OBJECT_0 + 1) break;
            MSG msg{};
            PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
        }
    }
    bool ok = exited && GetExitCodeProcess(info.hProcess, &code) && code == 0;
    if (info.hProcess) CloseHandle(info.hProcess);
    return ok;
}

} // namespace elevated_autostart
