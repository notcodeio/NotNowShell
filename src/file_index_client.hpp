#pragma once
// Pipe name shared by ShellarchyIndex.exe and the launcher, a blocking query and the helper start-up.
#include "file_index.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <sddl.h>
#include <shellapi.h>
namespace fileindex {
inline std::wstring userSid() {
    std::wstring result;
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return result;
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    std::vector<char> buffer(size ? size : 1);
    if (size && GetTokenInformation(token, TokenUser, buffer.data(), size, &size)) {
        wchar_t* text = nullptr;
        if (ConvertSidToStringSidW(((TOKEN_USER*)buffer.data())->User.Sid, &text)) {
            result = text;
            LocalFree(text);
        }
    }
    CloseHandle(token);
    return result;
}
inline std::wstring pipeName() { return L"\\\\.\\pipe\\Shellarchy.Index." + userSid(); }
// One request/reply over the message pipe. False: the helper is not running (or did not answer in `timeout` ms).
inline bool query(const std::wstring& text, int limit, Reply& reply, bool content = false, DWORD timeout = 1500) {
    auto request = encodeRequest(text, limit, content);
    std::vector<wchar_t> buffer(1 << 17);
    DWORD got = 0;
    if (!CallNamedPipeW(pipeName().c_str(), (void*)request.c_str(), (DWORD)(request.size() * sizeof(wchar_t)), buffer.data(),
                        (DWORD)(buffer.size() * sizeof(wchar_t)), &got, timeout))
        return false;
    return decodeReply(std::wstring(buffer.data(), got / sizeof(wchar_t)), reply);
}
inline bool status(Reply& reply) {
    auto request = std::wstring(L"S");
    std::vector<wchar_t> buffer(256);
    DWORD got = 0;
    if (!CallNamedPipeW(pipeName().c_str(), (void*)request.c_str(), (DWORD)(request.size() * sizeof(wchar_t)), buffer.data(),
                        (DWORD)(buffer.size() * sizeof(wchar_t)), &got, 300))
        return false;
    return decodeReply(std::wstring(buffer.data(), got / sizeof(wchar_t)), reply);
}
// Asks a running helper to end (settings changed; the launcher starts a fresh one).
inline void quit() {
    auto request = std::wstring(L"X");
    std::vector<wchar_t> buffer(64);
    DWORD got = 0;
    CallNamedPipeW(pipeName().c_str(), (void*)request.c_str(), (DWORD)(request.size() * sizeof(wchar_t)), buffer.data(),
                   (DWORD)(buffer.size() * sizeof(wchar_t)), &got, 300);
}
// Starts ShellarchyIndex.exe from `directory` (the helper exits by itself when `parent` ends or another copy runs).
// `elevated` asks Windows for administrator rights (a UAC prompt) so the helper can read the NTFS master file table.
inline bool start(const std::wstring& directory, const std::wstring& config, bool elevated = false) {
    auto exe = directory + L"\\ShellarchyIndex.exe";
    if (elevated) {
        auto parameters = L"--mft --parent " + std::to_wstring(GetCurrentProcessId()) + L" --config \"" + config + L"\"";
        SHELLEXECUTEINFOW info{sizeof(info)};
        info.fMask = SEE_MASK_NOCLOSEPROCESS;
        info.lpVerb = L"runas";
        info.lpFile = exe.c_str();
        info.lpParameters = parameters.c_str();
        info.lpDirectory = directory.c_str();
        info.nShow = SW_HIDE;
        if (!ShellExecuteExW(&info)) return false; // declined at the prompt: the caller falls back to a normal start
        if (info.hProcess) CloseHandle(info.hProcess);
        return true;
    }
    auto line = L"\"" + exe + L"\" --parent " + std::to_wstring(GetCurrentProcessId()) + L" --config \"" + config + L"\"";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, nullptr,
                        directory.c_str(), &si, &pi))
        return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}
} // namespace fileindex
