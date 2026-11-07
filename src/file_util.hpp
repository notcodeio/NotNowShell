#pragma once
// Small file helpers: existence check, safe directory creation, crash-safe copy.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <filesystem>
#include <string>
namespace fileutil {
namespace fs = std::filesystem;
inline bool present(const fs::path& path) {
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}
// No junctions/symlinks, including ancestors: a published file must not escape the selected root.
inline bool safe(const fs::path& path) {
    for (auto p = path; !p.empty(); p = p.parent_path()) {
        auto a = GetFileAttributesW(p.c_str());
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
        if (p == p.parent_path()) break;
    }
    return true;
}
inline bool directories(const fs::path& path) {
    if (!safe(path)) return false;
    std::error_code ec;
    fs::create_directories(path, ec);
    return !ec;
}
inline fs::path temporary(const fs::path& target) {
    static LONG serial = 0;
    return target.wstring() + L".copy-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
           std::to_wstring(InterlockedIncrement(&serial)) + L".tmp";
}
inline bool atomicCopy(const fs::path& from, const fs::path& to, bool replace = false) {
    if (!safe(from) || !safe(to) || !directories(to.parent_path())) return false;
    auto tmp = temporary(to);
    if (!CopyFileW(from.c_str(), tmp.c_str(), TRUE)) return false;
    auto attr = GetFileAttributesW(tmp.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES) SetFileAttributesW(tmp.c_str(), attr & ~FILE_ATTRIBUTE_READONLY);
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    bool ok = f != INVALID_HANDLE_VALUE && FlushFileBuffers(f);
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    if (ok) ok = MoveFileExW(tmp.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0));
    if (!ok) DeleteFileW(tmp.c_str());
    return ok;
}
} // namespace fileutil
