#pragma once
// Starts ShellarchyActions.exe with a list of files. The list goes through an anonymous pipe whose read end is the ONLY handle the
// child inherits (PROC_THREAD_ATTRIBUTE_HANDLE_LIST): no temp list file, nothing another process could open by name.
// The caller (Files menu, tests) must not block its UI thread: use launchAsync there.
#include <windows.h>
#include <string>
#include <thread>
#include <vector>
#include "actions_model.hpp"
namespace actionslaunch {
// `extra` are further arguments (already quoted), e.g. L"--config \"x.ini\" --convert jpeg". `desktop` is for tests (private desktop).
inline bool launch(const std::wstring& exe, const std::wstring& extra, const std::vector<std::wstring>& files, PROCESS_INFORMATION* out = nullptr, wchar_t* desktop = nullptr) {
    std::wstring blob = actions::joinList(files);
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE read = nullptr, write = nullptr;
    // the pipe buffer holds the whole list, so writing never waits for the child
    if (!CreatePipe(&read, &write, &sa, (DWORD)(blob.size() * sizeof(wchar_t) + 4096))) return false;
    SetHandleInformation(write, HANDLE_FLAG_INHERIT, 0);
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<char> storage(size);
    auto list = (LPPROC_THREAD_ATTRIBUTE_LIST)storage.data();
    bool ok = InitializeProcThreadAttributeList(list, 1, 0, &size) != 0;
    if (ok) ok = UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &read, sizeof(read), nullptr, nullptr) != 0;
    PROCESS_INFORMATION pi{};
    if (ok) {
        STARTUPINFOEXW si{};
        si.StartupInfo.cb = sizeof(si);
        si.StartupInfo.lpDesktop = desktop;
        si.lpAttributeList = list;
        std::wstring line = L"\"" + exe + L"\" " + extra + L" --list-pipe " + std::to_wstring((unsigned long long)(UINT_PTR)read);
        std::wstring folder = exe.substr(0, exe.find_last_of(L"\\/") == std::wstring::npos ? 0 : exe.find_last_of(L"\\/"));
        ok = CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT, nullptr, folder.empty() ? nullptr : folder.c_str(), &si.StartupInfo, &pi) != 0;
    }
    if (size) DeleteProcThreadAttributeList(list);
    CloseHandle(read);
    if (ok) {
        const char* data = (const char*)blob.data();
        size_t total = blob.size() * sizeof(wchar_t);
        for (size_t at = 0; at < total;) {
            DWORD put = 0;
            if (!WriteFile(write, data + at, (DWORD)std::min<size_t>(total - at, 1 << 16), &put, nullptr) || !put) break;
            at += put;
        }
    }
    CloseHandle(write); // end of list
    if (!ok) return false;
    if (out) *out = pi;
    else {
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    return true;
}
inline void launchAsync(std::wstring exe, std::wstring extra, std::vector<std::wstring> files) {
    try {
        std::thread([exe = std::move(exe), extra = std::move(extra), files = std::move(files)] { launch(exe, extra, files); }).detach();
    } catch (...) {}
}
} // namespace actionslaunch
namespace actionslaunch {
// The tar.exe that ships with Windows 10/11 (bsdtar = libarchive): 7z, TAR, TAR.GZ and RAR (read) without a library of ours. Empty when missing.
inline std::wstring tarExe() {
    wchar_t dir[MAX_PATH];
    UINT n = GetSystemDirectoryW(dir, MAX_PATH);
    if (!n || n >= MAX_PATH) return L"";
    std::wstring path = std::wstring(dir) + L"\\tar.exe";
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES ? path : L"";
}
// Media Foundation (video/audio actions): missing on Windows N editions without the Media Feature Pack. A file check only: the menu is built on the UI thread.
inline bool mediaAvailable() {
    wchar_t dir[MAX_PATH];
    UINT n = GetSystemDirectoryW(dir, MAX_PATH);
    return n && n < MAX_PATH && GetFileAttributesW((std::wstring(dir) + L"\\mfreadwrite.dll").c_str()) != INVALID_FILE_ATTRIBUTES;
}
} // namespace actionslaunch
