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
inline bool write(const std::wstring& path, const Document& document, decltype(&ReplaceFileW) replace = ReplaceFileW) {
    auto bytes = encode(document);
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
