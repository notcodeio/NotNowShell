#pragma once
// "Sort into folders" job of Shellarchy Actions (the folder choice is pure, in actions_model.hpp): MOVES a file into a sub-folder of its own folder
// (or of the chosen folder) and never overwrites: a taken name becomes "name (2)". The move is a rename on one disk; across disks Windows copies and
// deletes. Undo puts the files back only where the old name is still free. No window code.
#include "actions_image.hpp"
namespace actionsorganize {
using actionsimage::Result;
using actionsimage::fail;
using actionsimage::longPath;
inline uint64_t localTicks(const FILETIME& utc) {
    FILETIME local = utc;
    FileTimeToLocalFileTime(&utc, &local);
    return (uint64_t)local.dwHighDateTime << 32 | local.dwLowDateTime;
}
inline Result sort(const std::wstring& source, int mode, const std::wstring& outFolder, const std::atomic<bool>& cancel) {
    Result result;
    if (cancel) { result.cancelled = true; return result; }
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(longPath(source).c_str(), GetFileExInfoStandard, &data) || (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        return fail(tr::pick(L"The file is not there any more", L"Файла больше нет"));
    auto leaf = actions::leafOf(source);
    std::wstring base = actionsimage::folderFor(source, outFolder), name = actions::organizeFolder(mode, leaf, localTicks(data.ftLastWriteTime), tr::russian()), dir = base + L"\\" + name;
    // already in a folder of that name next to where the sub-folders would be made (sorting a sorted folder again changes nothing)
    if (actions::lowerAscii(actionsimage::parentOf(source)) == actions::lowerAscii(dir) || (outFolder.empty() && actions::lowerAscii(actions::leafOf(actionsimage::parentOf(source))) == actions::lowerAscii(name))) {
        result.skipped = true;
        result.error = tr::pick(L"Already in the right folder", L"Уже в нужной папке");
        return result;
    }
    if (!CreateDirectoryW(longPath(dir).c_str(), nullptr)) {
        DWORD attributes = GetFileAttributesW(longPath(dir).c_str());
        if (GetLastError() != ERROR_ALREADY_EXISTS || attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY))
            return fail(tr::pick(L"Cannot create the folder (a file has its name, or no access)", L"Не удалось создать папку (имя занято файлом или нет доступа)"));
    }
    auto stem = actions::stemOf(leaf), ext = leaf.substr(stem.size());
    std::set<std::wstring> tried; // names that turned out to be taken between the check and the move
    for (int attempt = 0; attempt < 10000; ++attempt) {
        if (cancel) { result.cancelled = true; return result; }
        auto name = actions::planOutputName(stem, ext, [&](const std::wstring& n) { return tried.count(n) || actionsimage::exists(dir + L"\\" + n); });
        if (name.empty()) break;
        auto target = dir + L"\\" + name;
        if (MoveFileExW(longPath(source).c_str(), longPath(target).c_str(), MOVEFILE_COPY_ALLOWED)) {
            result.ok = true;
            result.output = target;
            result.before = result.after = (uint64_t)data.nFileSizeHigh << 32 | data.nFileSizeLow;
            return result;
        }
        DWORD code = GetLastError();
        if (code != ERROR_ALREADY_EXISTS && code != ERROR_FILE_EXISTS) return fail(code == ERROR_SHARING_VIOLATION || code == ERROR_ACCESS_DENIED ? tr::pick(L"Cannot move the file (in use or no access)", L"Не удалось переместить файл (занят или нет доступа)") : actionsimage::writeError(code));
        tried.insert(name);
    }
    return fail(tr::pick(L"Cannot put the file in place", L"Не удалось положить файл на место"));
}
// Back to the old place, only when nothing is there now; the sub-folder is removed when it ends up empty.
inline bool undo(const std::wstring& original, const std::wstring& moved) {
    if (actionsimage::exists(original) || !actionsimage::exists(moved)) return false;
    bool ok = MoveFileExW(longPath(moved).c_str(), longPath(original).c_str(), MOVEFILE_COPY_ALLOWED) != 0;
    if (ok) RemoveDirectoryW(longPath(actionsimage::parentOf(moved)).c_str());
    return ok;
}
} // namespace actionsorganize
