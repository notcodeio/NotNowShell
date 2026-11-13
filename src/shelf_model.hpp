#pragma once
// Pure part of the file shelf (NotNowShelf.exe, src/shelf.cpp): the list of files, the hot strip at the screen edge that
// catches a drag, where the card stands, the texts. No window and no file access: unit-tested in tests/unit.cpp.
// The shelf keeps references (paths), never copies: a file dragged out of it is delivered from where it lies.
#include <windows.h>
#include "strings.hpp"
#include <algorithm>
#include <cstdlib>
#include <cwctype>
#include <initializer_list>
#include <string>
#include <vector>
namespace shelf {
// Adds paths that are not on the shelf yet (case-insensitive, as Windows compares paths); returns how many were new.
inline int add(std::vector<std::wstring>& list, const std::vector<std::wstring>& paths, size_t limit = 200) {
    int added = 0;
    for (auto& p : paths) {
        if (p.empty() || list.size() >= limit) continue;
        bool known = std::any_of(list.begin(), list.end(), [&](const std::wstring& q) { return _wcsicmp(q.c_str(), p.c_str()) == 0; });
        if (!known) {
            list.push_back(p);
            ++added;
        }
    }
    return added;
}
inline std::wstring nameOf(const std::wstring& path) {
    auto end = path.find_last_not_of(L"\\/");
    if (end == std::wstring::npos) return path;
    auto slash = path.find_last_of(L"\\/", end);
    size_t from = slash == std::wstring::npos ? 0 : slash + 1;
    return path.substr(from, end - from + 1);
}
// The folder a path lies in ("C:\a\b.txt" -> "C:\a", "C:\b.txt" -> "C:\").
inline std::wstring folderOf(const std::wstring& path) {
    auto end = path.find_last_not_of(L"\\/");
    auto slash = end == std::wstring::npos ? std::wstring::npos : path.find_last_of(L"\\/", end);
    if (slash == std::wstring::npos) return L"";
    return path.substr(0, slash == 2 && path.size() > 1 && path[1] == L':' ? 3 : slash);
}
// Which glyph a row gets: 0 file, 1 folder, 2 picture, 3 video or sound, 4 archive, 5 document.
inline int kindOf(const std::wstring& path, bool directory) {
    if (directory) return 1;
    auto dot = path.find_last_of(L'.');
    auto slash = path.find_last_of(L"\\/");
    if (dot == std::wstring::npos || (slash != std::wstring::npos && slash > dot)) return 0;
    std::wstring ext = path.substr(dot + 1);
    for (auto& c : ext) c = (wchar_t)towlower(c);
    auto any = [&](std::initializer_list<const wchar_t*> list) { return std::any_of(list.begin(), list.end(), [&](const wchar_t* e) { return ext == e; }); };
    if (any({L"png", L"jpg", L"jpeg", L"gif", L"bmp", L"webp", L"heic", L"tif", L"tiff", L"svg", L"ico"})) return 2;
    if (any({L"mp4", L"mkv", L"mov", L"avi", L"webm", L"mp3", L"wav", L"flac", L"ogg", L"m4a"})) return 3;
    if (any({L"zip", L"7z", L"rar", L"tar", L"gz"})) return 4;
    if (any({L"pdf", L"doc", L"docx", L"xls", L"xlsx", L"ppt", L"pptx", L"txt", L"md", L"rtf", L"odt"})) return 5;
    return 0;
}
// "3 files" / "3 файла".
inline std::wstring countText(size_t n, bool russian) {
    if (!russian) return std::to_wstring(n) + (n == 1 ? tr::translate(L" file") : tr::translate(L" files"));
    size_t m10 = n % 10, m100 = n % 100;
    return std::to_wstring(n) + (m10 == 1 && m100 != 11 ? L" файл" : (m10 >= 2 && m10 <= 4 && (m100 < 12 || m100 > 14)) ? L" файла" : L" файлов");
}
// The hot strip: the middle 60 % of the right edge of `monitor` (the left edge when the panel stands on the right), `width` px.
inline RECT strip(const RECT& monitor, bool leftEdge, int width) {
    int h = monitor.bottom - monitor.top, top = monitor.top + h / 5, bottom = monitor.bottom - h / 5;
    return leftEdge ? RECT{monitor.left, top, monitor.left + width, bottom} : RECT{monitor.right - width, top, monitor.right, bottom};
}
// The card beside the strip: level with `cursorY`, kept inside the work area with `margin`.
inline RECT card(const RECT& work, bool leftEdge, int cursorY, int width, int height, int margin) {
    int x = leftEdge ? work.left + margin : work.right - width - margin;
    int y = std::clamp(cursorY - height / 2, (int)work.top + margin, std::max((int)work.top + margin, (int)work.bottom - height - margin));
    return {x, y, x + width, y + height};
}
// A held left button counts as a drag once the pointer moved this far from where it went down.
inline bool dragging(POINT down, POINT now, int threshold) { return std::abs(now.x - down.x) > threshold || std::abs(now.y - down.y) > threshold; }
} // namespace shelf
