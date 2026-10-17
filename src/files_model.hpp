#pragma once
#include "common.hpp"
namespace files {
struct Entry {
    std::wstring name;
    DWORD attributes;
    ULONGLONG size;
    FILETIME modified;
    bool directory() const { return (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0; }
};
inline std::wstring fullPath(const std::wstring& path) {
    DWORD n = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    if (!n) return {};
    std::vector<wchar_t> buffer(n);
    if (!GetFullPathNameW(path.c_str(), n, buffer.data(), nullptr)) return {};
    return buffer.data();
}
inline bool validLeaf(const std::wstring& name) {
    if (name.empty() || name.size() > 255 || name == L"." || name == L".." ||
        name.find_first_of(L"\\/:*?\"<>|") != std::wstring::npos || name.back() == L'.' || name.back() == L' ')
        return false;
    for (auto c : name)
        if (c < 32) return false;
    auto stem = name.substr(0, name.find(L'.'));
    while (!stem.empty() && stem.back() == L' ') stem.pop_back();
    for (auto device : {L"CON", L"PRN", L"AUX", L"NUL", L"CONIN$", L"CONOUT$"})
        if (!_wcsicmp(stem.c_str(), device)) return false;
    if (stem.size() == 4 && (!_wcsnicmp(stem.c_str(), L"COM", 3) || !_wcsnicmp(stem.c_str(), L"LPT", 3))) {
        auto c = stem[3];
        if ((c >= L'1' && c <= L'9') || c == L'¹' || c == L'²' || c == L'³') return false;
    }
    return true;
}
inline bool createFolder(const std::wstring& directory, const std::wstring& name, DWORD& error) {
    if (!validLeaf(name)) {
        error = ERROR_INVALID_NAME;
        return false;
    }
    if (!CreateDirectoryW((directory + L"\\" + name).c_str(), nullptr)) {
        error = GetLastError();
        return false;
    }
    error = 0;
    return true;
}
inline bool rename(const std::wstring& directory, const std::wstring& oldName, const std::wstring& newName,
                   DWORD& error) {
    if (!validLeaf(oldName) || !validLeaf(newName)) {
        error = ERROR_INVALID_NAME;
        return false;
    }
    if (!MoveFileW((directory + L"\\" + oldName).c_str(), (directory + L"\\" + newName).c_str())) {
        error = GetLastError();
        return false;
    }
    error = 0;
    return true;
}
inline bool list(const std::wstring& dir, bool hidden, std::vector<Entry>& entries, DWORD& error) {
    entries.clear();
    error = 0;
    auto attr = GetFileAttributesW(dir.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) {
        error = GetLastError();
        return false;
    }
    if (!(attr & FILE_ATTRIBUTE_DIRECTORY)) {
        error = ERROR_DIRECTORY;
        return false;
    }
    WIN32_FIND_DATAW d;
    auto h = FindFirstFileW((dir + L"\\*").c_str(), &d);
    if (h == INVALID_HANDLE_VALUE) {
        error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND;
    }
    do {
        std::wstring name = d.cFileName;
        if (name == L"." || name == L".." ||
            (!hidden && (d.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))))
            continue;
        entries.push_back(
            {name, d.dwFileAttributes, ((ULONGLONG)d.nFileSizeHigh << 32) | d.nFileSizeLow, d.ftLastWriteTime});
    } while (FindNextFileW(h, &d));
    error = GetLastError();
    FindClose(h);
    if (error == ERROR_NO_MORE_FILES) error = 0;
    std::sort(entries.begin(), entries.end(), [](auto& a, auto& b) {
        if (a.directory() != b.directory()) return a.directory();
        return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    return !error;
}
inline std::vector<wchar_t> doubleNull(const std::vector<std::wstring>& paths) {
    std::vector<wchar_t> data;
    for (auto& path : paths) {
        data.insert(data.end(), path.begin(), path.end());
        data.push_back(0);
    }
    data.push_back(0);
    if (paths.empty()) data.push_back(0);
    return data;
}
struct OperationResult {
    int code = 0;
    bool cancelled = false;
    bool success() const { return !code && !cancelled; }
};
inline OperationResult transfer(HWND owner, const std::vector<std::wstring>& paths, const std::wstring& directory,
                                bool move) {
    if (paths.empty() || directory.empty() || directory.find(L'\0') != std::wstring::npos)
        return {ERROR_INVALID_PARAMETER, false};
    auto attr = GetFileAttributesW(directory.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) return {(int)GetLastError(), false};
    if (!(attr & FILE_ATTRIBUTE_DIRECTORY)) return {ERROR_DIRECTORY, false};
    for (auto& path : paths) {
        if (path.empty() || path.find(L'\0') != std::wstring::npos) return {ERROR_INVALID_PARAMETER, false};
        if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return {(int)GetLastError(), false};
    }
    auto from = doubleNull(paths), to = doubleNull({directory});
    SHFILEOPSTRUCTW op{};
    op.hwnd = owner;
    op.wFunc = move ? FO_MOVE : FO_COPY;
    op.pFrom = from.data();
    op.pTo = to.data();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMMKDIR;
    int result = SHFileOperationW(&op);
    return {result, op.fAnyOperationsAborted != FALSE};
}
} // namespace files
