#pragma once
#include <windows.h>
#include <tlhelp32.h>
#include <string>
inline void writeBootEarly() {
    wchar_t local[32768]{};
    auto length = GetEnvironmentVariableW(L"LOCALAPPDATA", local, 32768);
    if (!length || length >= 32768) return;
    auto folder = std::wstring(local) + L"\\Shellarchy";
    CreateDirectoryW(folder.c_str(), nullptr);
    DWORD parent = 0;
    auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W entry{sizeof(entry)};
        if (Process32FirstW(snapshot, &entry)) do {
                if (entry.th32ProcessID == GetCurrentProcessId()) {
                    parent = entry.th32ParentProcessID;
                    break;
                }
            } while (Process32NextW(snapshot, &entry));
        CloseHandle(snapshot);
    }
    wchar_t parentPath[32768]{};
    auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, parent);
    if (process) {
        DWORD size = 32768;
        QueryFullProcessImageNameW(process, 0, parentPath, &size);
        CloseHandle(process);
    }
    SYSTEMTIME now;
    GetSystemTime(&now);
    wchar_t prefix[160];
    swprintf(prefix, 160, L"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ PID=%lu PPID=%lu parent=", now.wYear, now.wMonth,
             now.wDay, now.wHour, now.wMinute, now.wSecond, now.wMilliseconds, GetCurrentProcessId(), parent);
    auto text = std::wstring(prefix) + parentPath + L" command=" + GetCommandLineW() + L"\r\n";
    auto size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    std::string bytes(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), bytes.data(), size, nullptr, nullptr);
    auto file = CreateFileW((folder + L"\\boot-early.log").c_str(), FILE_APPEND_DATA,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(file, bytes.data(), (DWORD)bytes.size(), &written, nullptr);
        FlushFileBuffers(file);
        CloseHandle(file);
    }
}
