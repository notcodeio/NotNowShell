#pragma once
// Pure part of Shellarchy Actions (ShellarchyActions.exe, "Actions" in the Files context menu): what a file is (by its first bytes),
// which actions apply to a selection, how the result is named, the state of one job, the list handed over a pipe. No window and no
// file access here: unit-tested in tests/unit.cpp (tests/actions_tests.hpp).
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
namespace actions {
enum class FileKind { Unknown, Png, Jpeg, Gif, Bmp, Tiff, WebP };
// The kind of a file from its first bytes (at least 16 are needed for WebP; 12 is enough for the others, 4 for most).
inline FileKind detectKind(const unsigned char* d, size_t n) {
    auto same = [&](size_t at, const char* text, size_t len) { return at + len <= n && memcmp(d + at, text, len) == 0; };
    if (!d) return FileKind::Unknown;
    if (n >= 8 && same(0, "\x89PNG\r\n\x1a\n", 8)) return FileKind::Png;
    if (n >= 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF) return FileKind::Jpeg;
    if (same(0, "GIF87a", 6) || same(0, "GIF89a", 6)) return FileKind::Gif;
    if (same(0, "BM", 2) && n >= 14) return FileKind::Bmp;
    if (same(0, "II*\0", 4) || same(0, "MM\0*", 4)) return FileKind::Tiff;
    if (n >= 12 && same(0, "RIFF", 4) && same(8, "WEBP", 4)) return FileKind::WebP;
    return FileKind::Unknown;
}
inline std::wstring lowerAscii(std::wstring value) {
    for (auto& c : value)
        if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
    return value;
}
inline std::wstring leafOf(const std::wstring& path) {
    auto at = path.find_last_of(L"\\/");
    return at == std::wstring::npos ? path : path.substr(at + 1);
}
// The extension with its dot, lower case ("" for none or a dot file).
inline std::wstring extensionOf(const std::wstring& path) {
    auto name = leafOf(path);
    auto dot = name.find_last_of(L'.');
    return dot == std::wstring::npos || dot == 0 ? std::wstring() : lowerAscii(name.substr(dot));
}
// "photo.final.png" -> "photo.final"
inline std::wstring stemOf(const std::wstring& name) {
    auto dot = name.find_last_of(L'.');
    return dot == std::wstring::npos || dot == 0 ? name : name.substr(0, dot);
}
// A guess without touching the file (the Files menu is built on the UI thread, which must not read files).
inline FileKind kindFromExtension(const std::wstring& path) {
    auto e = extensionOf(path);
    if (e == L".png") return FileKind::Png;
    if (e == L".jpg" || e == L".jpeg" || e == L".jpe" || e == L".jfif") return FileKind::Jpeg;
    if (e == L".gif") return FileKind::Gif;
    if (e == L".bmp" || e == L".dib") return FileKind::Bmp;
    if (e == L".tif" || e == L".tiff") return FileKind::Tiff;
    if (e == L".webp") return FileKind::WebP;
    return FileKind::Unknown;
}
// shortcut: stage 0 reads only the formats Windows always has a codec for; WebP is recognised but not accepted yet (needs libwebp or the Store
// extension), HEIC/AVIF/PDF/ZIP are "unknown". Upgrade when those workers exist.
inline bool readable(FileKind k) {
    return k == FileKind::Png || k == FileKind::Jpeg || k == FileKind::Gif || k == FileKind::Bmp || k == FileKind::Tiff;
}
// ---- Action registry ------------------------------------------------------------------------------------------------
struct Action {
    const wchar_t* id; // "convert.jpeg"
    const wchar_t* en;
    const wchar_t* ru;
    FileKind output;
    const wchar_t* ext; // with the dot
};
inline const std::vector<Action>& registry() {
    static const std::vector<Action> all = {
        {L"convert.png", L"PNG", L"PNG", FileKind::Png, L".png"},
        {L"convert.jpeg", L"JPEG", L"JPEG", FileKind::Jpeg, L".jpg"},
        {L"convert.bmp", L"BMP", L"BMP", FileKind::Bmp, L".bmp"},
        {L"convert.tiff", L"TIFF", L"TIFF", FileKind::Tiff, L".tiff"},
    };
    return all;
}
// Only what can really be done to ALL of the selected files: every file must be readable, and a target equal to the kind of
// all of them is left out (converting PNG to PNG is not an action). An empty selection has no actions.
inline std::vector<const Action*> availableActions(const std::vector<FileKind>& kinds) {
    std::vector<const Action*> out;
    if (kinds.empty()) return out;
    for (auto k : kinds)
        if (!readable(k)) return out;
    for (const auto& action : registry()) {
        bool allSame = true;
        for (auto k : kinds) allSame = allSame && k == action.output;
        if (!allSame) out.push_back(&action);
    }
    return out;
}
// "jpg", ".JPEG", "tif" -> the convert action with that output (nullptr when none).
inline const Action* convertByExtension(std::wstring ext) {
    ext = lowerAscii(ext);
    if (!ext.empty() && ext[0] == L'.') ext.erase(0, 1);
    if (ext == L"jpeg") ext = L"jpg";
    if (ext == L"tif") ext = L"tiff";
    for (const auto& action : registry())
        if (ext == action.ext + 1 || (ext == L"jpg" && action.output == FileKind::Jpeg) || (ext == L"tiff" && action.output == FileKind::Tiff)) return &action;
    return nullptr;
}
// ---- Output names ----------------------------------------------------------------------------------------------------
// "name.jpg" for n <= 1, "name (2).jpg", "name (3).jpg" ...
inline std::wstring candidateName(const std::wstring& stem, const std::wstring& ext, int n) {
    return n <= 1 ? stem + ext : stem + L" (" + std::to_wstring(n) + L")" + ext;
}
// The first free name; `exists` is asked with a bare file name (the caller knows the folder). Empty when 9999 are taken.
inline std::wstring planOutputName(const std::wstring& stem, const std::wstring& ext, const std::function<bool(const std::wstring&)>& exists, int first = 1) {
    for (int n = std::max(1, first); n < 10000; ++n) {
        auto name = candidateName(stem, ext, n);
        if (!exists(name)) return name;
    }
    return L"";
}
// ---- Jobs ------------------------------------------------------------------------------------------------------------
enum class JobState { Queued, Running, Cancelling, Done, Failed, Cancelled, Skipped };
inline bool finished(JobState s) { return s == JobState::Done || s == JobState::Failed || s == JobState::Cancelled || s == JobState::Skipped; }
inline bool canMove(JobState from, JobState to) {
    switch (from) {
        case JobState::Queued: return to == JobState::Running || to == JobState::Cancelled || to == JobState::Skipped;
        case JobState::Running: return to == JobState::Cancelling || to == JobState::Done || to == JobState::Failed || to == JobState::Cancelled || to == JobState::Skipped;
        case JobState::Cancelling: return to == JobState::Cancelled || to == JobState::Done || to == JobState::Failed;
        default: return false;
    }
}
// The pixel estimate before decoding: width x height x 4 bytes x 2.5 (decoded copy, converted copy, encoder state).
inline uint64_t estimateBytes(uint64_t width, uint64_t height) { return width * height * 4 * 5 / 2; }
// shortcut: one fixed ceiling per image, no shared memory budget (one worker at a time), upgrade with the worker pool (stage 1).
constexpr uint64_t MaxImageBytes = 1ull << 30;
inline bool tooLarge(uint64_t width, uint64_t height) { return !width || !height || estimateBytes(width, height) > MaxImageBytes; }
// ---- The file list over the pipe ---------------------------------------------------------------------------------------
// UTF-16, every path ended by a NUL.
inline std::wstring joinList(const std::vector<std::wstring>& paths) {
    std::wstring out;
    for (const auto& p : paths) {
        if (p.empty()) continue;
        out += p;
        out.push_back(L'\0');
    }
    return out;
}
inline std::vector<std::wstring> splitList(const std::wstring& blob) {
    std::vector<std::wstring> out;
    size_t at = 0;
    while (at < blob.size()) {
        size_t end = blob.find(L'\0', at);
        if (end == std::wstring::npos) end = blob.size();
        if (end > at) out.emplace_back(blob.substr(at, end - at));
        at = end + 1;
    }
    return out;
}
// "1 image", "5 images" / "1 изображение", "3 изображения", "11 изображений"; `files` for a mixed selection.
inline std::wstring countText(size_t n, bool images, bool russian) {
    if (!russian) return std::to_wstring(n) + (images ? (n == 1 ? L" image" : L" images") : (n == 1 ? L" file" : L" files"));
    size_t last = n % 10, tens = n % 100;
    bool one = last == 1 && tens != 11, few = last >= 2 && last <= 4 && (tens < 12 || tens > 14);
    if (images) return std::to_wstring(n) + (one ? L" изображение" : few ? L" изображения" : L" изображений");
    return std::to_wstring(n) + (one ? L" файл" : few ? L" файла" : L" файлов");
}
} // namespace actions
