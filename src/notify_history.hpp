#pragma once
// File side of the notification history (`<ini>.notifications.log`, see quick_model.hpp): the tray appends, the notification
// centre reads, deletes and clears. Small files, written whole through a temporary file and a rename.
#include "quick_model.hpp"
namespace quick {
inline std::string readHistory(const std::wstring& path) {
    std::string bytes;
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return bytes;
    LARGE_INTEGER size{};
    if (GetFileSizeEx(file, &size) && size.QuadPart < (8 << 20)) {
        bytes.resize((size_t)size.QuadPart);
        DWORD got = 0;
        if (!ReadFile(file, bytes.data(), (DWORD)bytes.size(), &got, nullptr)) got = 0;
        bytes.resize(got);
    }
    CloseHandle(file);
    return bytes;
}
// `entries` newest first (as parseAll returns them); the file keeps the oldest line first.
inline bool writeHistory(const std::wstring& path, const std::vector<Entry>& entries) {
    std::string out;
    for (auto it = entries.rbegin(); it != entries.rend(); ++it) out += it->raw + "\n";
    auto temp = path + L".tmp";
    HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = out.empty() || WriteFile(file, out.data(), (DWORD)out.size(), &written, nullptr);
    CloseHandle(file);
    if (ok) ok = MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
    if (!ok) DeleteFileW(temp.c_str());
    return ok;
}
// Appends one line; once the file passes 96 KiB only the newest 150 notifications are kept.
inline void appendHistory(const std::wstring& path, const std::string& line) {
    HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    auto text = line + "\n";
    DWORD written = 0;
    WriteFile(file, text.data(), (DWORD)text.size(), &written, nullptr);
    LARGE_INTEGER size{};
    bool big = GetFileSizeEx(file, &size) && size.QuadPart > 96 * 1024;
    CloseHandle(file);
    if (big) writeHistory(path, parseAll(readHistory(path), 150));
}
// Deletes one entry, found by its exact line, from the file as it is now (not from a snapshot the centre read earlier): lines the
// tray added since stay, and entries past the 100 shown stay too. The file is read and written at once to keep the gap short.
inline bool removeHistoryEntry(const std::wstring& path, const std::string& raw) {
    auto bytes = readHistory(path);
    auto entries = parseAll(bytes, (size_t)-1);
    auto it = std::find_if(entries.begin(), entries.end(), [&](const Entry& e) { return e.raw == raw; });
    if (it == entries.end()) return true;
    entries.erase(it);
    return writeHistory(path, entries);
}
} // namespace quick
