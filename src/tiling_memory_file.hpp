#pragma once
#include "tiling_memory.hpp"
#include <windows.h>

namespace tilememory {
inline bool regularFile(const std::wstring& path, bool allowMissing) {
    auto attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
        return allowMissing && (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND);
    return !(attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
}
inline std::optional<Document> read(const std::wstring& path) {
    auto file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                            FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) return {};
    BY_HANDLE_FILE_INFORMATION information{};
    LARGE_INTEGER length{};
    bool validFile = GetFileInformationByHandle(file, &information) &&
        !(information.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
        GetFileSizeEx(file, &length) && length.QuadPart > 0 && length.QuadPart <= LONGLONG(limitBytes);
    Bytes bytes(validFile ? std::size_t(length.QuadPart) : 0);
    DWORD received = 0;
    bool loaded = validFile && ReadFile(file, bytes.data(), DWORD(bytes.size()), &received, nullptr) && received == bytes.size();
    CloseHandle(file);
    return loaded ? decode(bytes) : std::nullopt;
}
// A process killed between creating and replacing leaves `<file>.write-PID-N.tmp`; remove those older than a day.
inline void removeStaleTemporaries(const std::wstring& path) {
    auto slash = path.find_last_of(L"\\/");
    auto folder = slash == std::wstring::npos ? std::wstring(L".") : path.substr(0, slash);
    auto leaf = slash == std::wstring::npos ? path : path.substr(slash + 1);
    WIN32_FIND_DATAW data;
    auto search = FindFirstFileW((folder + L"\\" + leaf + L".write-*.tmp").c_str(), &data);
    if (search == INVALID_HANDLE_VALUE) return;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    auto ticks = [](const FILETIME& time) { return (ULONGLONG(time.dwHighDateTime) << 32) | time.dwLowDateTime; };
    do {
        if (!(data.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
            ticks(now) > ticks(data.ftLastWriteTime) && ticks(now) - ticks(data.ftLastWriteTime) > 24ULL * 3600 * 10000000)
            DeleteFileW((folder + L"\\" + data.cFileName).c_str());
    } while (FindNextFileW(search, &data));
    FindClose(search);
}
inline bool write(const std::wstring& path, const Document& document, decltype(&ReplaceFileW) replace = ReplaceFileW) {
    auto bytes = encode(document);
    removeStaleTemporaries(path);
    auto backup = path + L".bak";
    if (!bytes || !regularFile(path, true) || !regularFile(backup, true)) return false;
    static LONG sequence = 0;
    auto temporary = path + L".write-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                     std::to_wstring(InterlockedIncrement(&sequence)) + L".tmp";
    auto file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool stored = WriteFile(file, bytes->data(), DWORD(bytes->size()), &written, nullptr) && written == bytes->size() &&
                  FlushFileBuffers(file);
    CloseHandle(file);
    if (stored) {
        if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
            stored = MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH) != FALSE;
        else {
            stored = replace(path.c_str(), temporary.c_str(), backup.c_str(), 0, nullptr, nullptr) != FALSE;
            auto error = GetLastError();
            if (!stored && error == ERROR_UNABLE_TO_MOVE_REPLACEMENT_2 &&
                GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND &&
                regularFile(backup, false)) MoveFileExW(backup.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH);
        }
    }
    if (!stored) DeleteFileW(temporary.c_str());
    return stored;
}
}
