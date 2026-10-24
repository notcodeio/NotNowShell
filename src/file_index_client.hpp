#pragma once
// Pipe name shared by ShellarchyIndex.exe and the launcher, bounded worker queries and helper start-up.
#include "file_index.hpp"
#include "file_index_pipe.hpp"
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
inline bool query(const std::wstring& text, int limit, Reply& reply, bool content = false, DWORD timeout = 1500,
                  const std::atomic<unsigned>* generation = nullptr, unsigned expected = 0) {
    auto request = encodeRequest(text, limit, content);
    if (request.size() > 1023) return false;
    PipeDeadline deadline(timeout, generation, expected);
    std::wstring response;
    return pipeExchange(pipeName(), request, response, 1 << 17, deadline) && decodeReply(response, reply);
}
inline bool status(Reply& reply, const std::atomic<unsigned>* generation = nullptr, unsigned expected = 0) {
    PipeDeadline deadline(300, generation, expected);
    std::wstring response;
    return pipeExchange(pipeName(), L"S", response, 256, deadline) && decodeReply(response, reply);
}
// Asks a running helper to end (settings changed; the launcher starts a fresh one).
inline void quit() {
    PipeDeadline deadline(300);
    std::wstring response;
    pipeExchange(pipeName(), L"X", response, 64, deadline);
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
