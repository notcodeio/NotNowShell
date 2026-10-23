#pragma once
// Pure part of Shellarchy Actions (ShellarchyActions.exe, "Actions" in the Files context menu): what a file is (by its first bytes),
// which actions apply to a selection, how the result is named, the state of one job, the list handed over a pipe. No window and no
// file access here: unit-tested in tests/unit.cpp (tests/actions_tests.hpp).
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <functional>
#include <string>
#include <utility>
#include <vector>
namespace actions {
enum class FileKind { Unknown, Png, Jpeg, Gif, Bmp, Tiff, WebP, Pdf, Zip, Archive, Video };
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
    if (same(0, "%PDF-", 5)) return FileKind::Pdf;
    if (same(0, "PK\x03\x04", 4) || same(0, "PK\x05\x06", 4)) return FileKind::Zip;
    // 7z, RAR, gzip, xz, zstd; bzip2 needs "BZh" and a level digit. A plain .tar has no magic in the first bytes: it is told by its extension.
    if (same(0, "7z\xBC\xAF\x27\x1C", 6) || same(0, "Rar!\x1A\x07", 6) || same(0, "\x1F\x8B\x08", 3) || same(0, "\xFD" "7zXZ\0", 6) || same(0, "\x28\xB5\x2F\xFD", 4)) return FileKind::Archive;
    if (n >= 4 && same(0, "BZh", 3) && d[3] >= '1' && d[3] <= '9') return FileKind::Archive;
    // video containers: MP4/MOV ("ftyp" at 4), Matroska/WebM (EBML), ASF/WMV, AVI (RIFF....AVI )
    bool stillPicture = same(8, "heic", 4) || same(8, "heix", 4) || same(8, "heim", 4) || same(8, "heis", 4) || same(8, "mif1", 4) || same(8, "msf1", 4) || same(8, "avif", 4) || same(8, "avis", 4);
    if ((same(4, "ftyp", 4) && !stillPicture) || same(0, "\x1A\x45\xDF\xA3", 4) || same(0, "\x30\x26\xB2\x75\x8E\x66\xCF\x11", 8) || (same(0, "RIFF", 4) && same(8, "AVI ", 4))) return FileKind::Video;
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
    if (e == L".pdf") return FileKind::Pdf;
    if (e == L".zip") return FileKind::Zip;
    for (auto* a : {L".mp4", L".mov", L".mkv", L".avi", L".wmv", L".webm", L".m4v", L".mpg", L".mpeg", L".ts", L".3gp", L".flv"})
        if (e == a) return FileKind::Video;
    for (auto* a : {L".7z", L".rar", L".tar", L".tgz", L".gz", L".xz", L".bz2", L".zst", L".txz", L".tbz2", L".tbz"})
        if (e == a) return FileKind::Archive;
    return FileKind::Unknown;
}
// shortcut: stage 0 reads only the formats Windows always has a codec for; WebP is recognised but not accepted yet (needs libwebp or the Store
// extension), HEIC/AVIF/PDF/ZIP are "unknown". Upgrade when those workers exist.
inline bool readable(FileKind k) {
    return k == FileKind::Png || k == FileKind::Jpeg || k == FileKind::Gif || k == FileKind::Bmp || k == FileKind::Tiff;
}
// ---- Action registry ------------------------------------------------------------------------------------------------
// Convert writes `output`; Compress keeps the format (JPEG at a lower quality, PNG re-packed losslessly); Resize keeps the format too
// (GIF becomes PNG: Windows' GIF encoder would reduce the colours).
enum class Op { Convert, Compress, Resize, Pdf, Merge, Extract, Split, Zip, Unzip, Pack, Untar, Clean, Inspect, Organize, Video, Audio, Trim, Ocr, Qr, Rename };
struct Action {
    const wchar_t* id; // "convert.jpeg"
    const wchar_t* en; // the full label
    const wchar_t* ru;
    Op op;
    FileKind output; // Convert only
    const wchar_t* ext; // Convert only, with the dot
};
inline const std::vector<Action>& registry() {
    static const std::vector<Action> all = {
        {L"convert.png", L"Convert to PNG", L"Конвертировать в PNG", Op::Convert, FileKind::Png, L".png"},
        {L"convert.jpeg", L"Convert to JPEG", L"Конвертировать в JPEG", Op::Convert, FileKind::Jpeg, L".jpg"},
        {L"convert.webp", L"Convert to WebP", L"Конвертировать в WebP", Op::Convert, FileKind::WebP, L".webp"},
        {L"convert.bmp", L"Convert to BMP", L"Конвертировать в BMP", Op::Convert, FileKind::Bmp, L".bmp"},
        {L"convert.tiff", L"Convert to TIFF", L"Конвертировать в TIFF", Op::Convert, FileKind::Tiff, L".tiff"},
        {L"compress", L"Compress…", L"Сжать…", Op::Compress, FileKind::Unknown, L""},
        {L"resize", L"Resize…", L"Изменить размер…", Op::Resize, FileKind::Unknown, L""},
        {L"pdf", L"Combine into PDF", L"Собрать в PDF", Op::Pdf, FileKind::Unknown, L".pdf"},
        {L"pdf.merge", L"Merge PDFs", L"Объединить PDF", Op::Merge, FileKind::Unknown, L".pdf"},
        {L"pdf.extract", L"Extract pages…", L"Извлечь страницы…", Op::Extract, FileKind::Unknown, L".pdf"},
        {L"pdf.split", L"Split into pages", L"Разделить на страницы", Op::Split, FileKind::Unknown, L".pdf"},
        {L"zip", L"Add to ZIP", L"Добавить в ZIP", Op::Zip, FileKind::Unknown, L".zip"},
        {L"zip.extract", L"Extract ZIP", L"Распаковать ZIP", Op::Unzip, FileKind::Unknown, L""},
        {L"pack.7z", L"Add to 7z", L"Добавить в 7z", Op::Pack, FileKind::Unknown, L".7z"},
        {L"pack.targz", L"Add to TAR.GZ", L"Добавить в TAR.GZ", Op::Pack, FileKind::Unknown, L".tar.gz"},
        {L"archive.extract", L"Extract archive", L"Распаковать архив", Op::Untar, FileKind::Unknown, L""},
        {L"clean", L"Remove photo metadata", L"Удалить данные из фото", Op::Clean, FileKind::Unknown, L""},
        {L"ocr", L"Recognize text (OCR)", L"Распознать текст (OCR)", Op::Ocr, FileKind::Unknown, L".txt"},
        {L"qr", L"Read QR code", L"Прочитать QR-код", Op::Qr, FileKind::Unknown, L".txt"},
        {L"inspect", L"File info and SHA-256", L"Свойства и SHA-256", Op::Inspect, FileKind::Unknown, L""},
        {L"organize", L"Sort into folders…", L"Разложить по папкам…", Op::Organize, FileKind::Unknown, L""},
        {L"video.mp4", L"Convert to MP4 (H.264)", L"Конвертировать в MP4 (H.264)", Op::Video, FileKind::Unknown, L".mp4"},
        {L"video.audio", L"Extract audio (M4A)", L"Извлечь звук (M4A)", Op::Audio, FileKind::Unknown, L".m4a"},
        {L"video.trim", L"Trim video…", L"Обрезать видео…", Op::Trim, FileKind::Unknown, L".mp4"},
        {L"rename", L"Rename…", L"Переименовать…", Op::Rename, FileKind::Unknown, L""},
    };
    return all;
}
// Only what can really be done to ALL of the selected files: every file must be readable, and a target equal to the kind of
// all of them is left out (converting PNG to PNG is not an action). Compress takes JPEG and PNG only. An empty selection has no actions.
inline std::vector<const Action*> availableActions(const std::vector<FileKind>& kinds, bool tarTool = true, bool mediaTool = true) {
    std::vector<const Action*> out;
    if (kinds.empty()) return out;
    bool pictures = true, pdfs = true, zips = true, archives = true;
    bool stripable = true;
    bool videos = true;
    for (auto k : kinds) pictures = pictures && readable(k), pdfs = pdfs && k == FileKind::Pdf, zips = zips && k == FileKind::Zip, archives = archives && k == FileKind::Archive;
    for (auto k : kinds) stripable = stripable && (k == FileKind::Jpeg || k == FileKind::Png);
    for (auto k : kinds) videos = videos && k == FileKind::Video;
    for (const auto& action : registry()) {
        if (action.op == Op::Inspect) { out.push_back(&action); continue; } // any files
        if (action.op == Op::Video || action.op == Op::Audio || action.op == Op::Trim) { if (mediaTool && videos) out.push_back(&action); continue; }
        if (action.op == Op::Organize) { if (kinds.size() > 1) out.push_back(&action); continue; } // sorting one file is pointless
        if (action.op == Op::Clean) { if (stripable) out.push_back(&action); continue; } // JPEG and PNG only: they are cleaned without re-encoding
        if (action.op == Op::Ocr || action.op == Op::Qr) { if (pictures) out.push_back(&action); continue; } // any picture Windows can read
        if (action.op == Op::Zip) { out.push_back(&action); continue; } // any files
        if (action.op == Op::Unzip) { if (zips) out.push_back(&action); continue; }
        if (action.op == Op::Pack) { if (tarTool) out.push_back(&action); continue; }
        if (action.op == Op::Untar) { if (tarTool && archives) out.push_back(&action); continue; }
        if (action.op == Op::Rename) { out.push_back(&action); continue; } // any files
        bool pdfAction = action.op == Op::Merge || action.op == Op::Extract || action.op == Op::Split;
        if (pdfAction) { if (pdfs && (action.op != Op::Merge || kinds.size() > 1)) out.push_back(&action); continue; }
        if (!pictures) continue;
        bool allSame = true, compressible = true;
        for (auto k : kinds) {
            allSame = allSame && k == action.output;
            compressible = compressible && (k == FileKind::Jpeg || k == FileKind::Png);
        }
        if (action.op == Op::Convert ? !allSame : action.op == Op::Compress ? compressible : true) out.push_back(&action);
    }
    return out;
}
inline const Action* byId(const std::wstring& id) {
    for (const auto& action : registry())
        if (id == action.id) return &action;
    return nullptr;
}
// "jpg", ".JPEG", "tif" -> the convert action with that output (nullptr when none).
inline const Action* convertByExtension(std::wstring ext) {
    ext = lowerAscii(ext);
    if (!ext.empty() && ext[0] == L'.') ext.erase(0, 1);
    if (ext == L"jpeg") ext = L"jpg";
    if (ext == L"tif") ext = L"tiff";
    for (const auto& action : registry())
        if (action.op == Op::Convert && ext == action.ext + 1) return &action;
    return nullptr;
}
// What a file of kind `input` becomes.
inline FileKind outputKind(const Action& action, FileKind input) {
    if (action.op == Op::Convert) return action.output;
    if (action.op == Op::Pdf) return input == FileKind::Jpeg ? FileKind::Jpeg : FileKind::Png; // the page picture: a JPEG stays one, the rest is lossless
    return input == FileKind::Gif ? FileKind::Png : input;
}
inline const wchar_t* extensionFor(FileKind kind) {
    switch (kind) {
        case FileKind::Jpeg: return L".jpg";
        case FileKind::Bmp: return L".bmp";
        case FileKind::Tiff: return L".tiff";
        case FileKind::WebP: return L".webp";
        case FileKind::Pdf: return L".pdf";
        case FileKind::Zip: return L".zip";
        default: return L".png";
    }
}
// ---- Parameters of Compress and Resize -------------------------------------------------------------------------------------
// Compress: JPEG quality per preset (PNG ignores it: lossless). Resize: the long side in pixels, a negative value is a percentage.
constexpr int CompressQuality[3] = {90, 80, 65};
constexpr int ResizeTarget[4] = {1920, 1280, 800, -50};
// The new size; never larger than the original (the same size means "nothing to do").
inline void resized(uint32_t w, uint32_t h, int target, uint32_t& outW, uint32_t& outH) {
    outW = w;
    outH = h;
    if (!w || !h || !target) return;
    double scale = target < 0 ? -target / 100.0 : (double)target / std::max(w, h);
    if (scale >= 1) return;
    outW = std::max<uint32_t>(1, (uint32_t)(w * scale + .5));
    outH = std::max<uint32_t>(1, (uint32_t)(h * scale + .5));
}
// "photo" -> "photo-min" / "photo-1920px" / "photo-50%"; Convert changes the extension and keeps the stem.
inline std::wstring outputStem(const std::wstring& stem, const Action& action, int target) {
    if (action.op == Op::Compress) return stem + L"-min";
    if (action.op == Op::Resize) return stem + L"-" + (target < 0 ? std::to_wstring(-target) + L"%" : std::to_wstring(target) + L"px");
    return stem;
}
// "980 B", "12.4 MB" / "12,4 МБ"
inline std::wstring sizeText(uint64_t bytes, bool russian) {
    const wchar_t* units[2][4] = {{L"B", L"KB", L"MB", L"GB"}, {L"Б", L"КБ", L"МБ", L"ГБ"}};
    double value = (double)bytes;
    int unit = 0;
    while (value >= 1024 && unit < 3) value /= 1024, ++unit;
    wchar_t text[32];
    if (unit == 0 || value >= 100) swprintf(text, 32, L"%.0f %ls", value, units[russian][unit]);
    else swprintf(text, 32, L"%.1f %ls", value, units[russian][unit]);
    std::wstring out = text;
    if (russian) std::replace(out.begin(), out.end(), L'.', L',');
    return out;
}
// The whole selection after the action, from a sample that was really encoded: the same ratio for the rest.
inline uint64_t estimateTotal(uint64_t sampleBefore, uint64_t sampleAfter, uint64_t totalBefore) {
    if (!sampleBefore) return totalBefore;
    return (uint64_t)((double)totalBefore * sampleAfter / sampleBefore + .5);
}
// ---- Page lists of "Extract pages" -----------------------------------------------------------------------------------------------
// "1-3, 5, 8-" -> 1..3, 5, 8..last (separators , ; and spaces). A part is {from, to}; to == 0 means "to the last page". Order and repeats are kept.
struct PageRanges {
    bool ok = false;
    std::vector<std::pair<int, int>> parts;
};
inline PageRanges parsePageRanges(const std::wstring& text) {
    PageRanges r;
    std::wstring token;
    auto number = [](const std::wstring& s, int& v) {
        if (s.empty() || s.size() > 6 || s.find_first_not_of(L"0123456789") != std::wstring::npos) return false;
        v = _wtoi(s.c_str());
        return v >= 1;
    };
    auto flush = [&]() {
        if (token.empty()) return true;
        auto dash = token.find(L'-');
        int a = 0, b = 0;
        bool ok = dash == std::wstring::npos ? number(token, a) && (b = a) : number(token.substr(0, dash), a) && (dash + 1 == token.size() ? (b = 0, true) : number(token.substr(dash + 1), b) && b >= a);
        if (ok) r.parts.emplace_back(a, b);
        token.clear();
        return ok;
    };
    for (wchar_t c : text) {
        if (c == L',' || c == L';') { if (!flush()) return PageRanges(); }
        else if (c != L' ' && c != L'\t') token.push_back(c);
    }
    if (!flush() || r.parts.empty()) return PageRanges();
    r.ok = true;
    return r;
}
// The page numbers for a document of `total` pages; false when a part reaches past the last page.
inline bool resolvePages(const PageRanges& r, int total, std::vector<int>& pages) {
    pages.clear();
    if (!r.ok || total < 1) return false;
    for (auto [a, b] : r.parts) {
        if (b == 0) b = total;
        if (a > total || b > total) return false;
        for (int p = a; p <= b; ++p) pages.push_back(p);
    }
    return true;
}
// ---- Names inside a ZIP ------------------------------------------------------------------------------------------------------
// The path of an archive entry made safe to create under a fresh folder: "/" becomes "\", "." parts and empty parts go, a trailing slash marks
// a folder. Refused (false): an absolute or drive path, "..", a stream (":"), characters Windows forbids, device names (CON, NUL…), a part ending in
// a dot or a space, a part over 255 characters. This is what stops a "zip slip" archive from writing outside the target folder.
inline bool safeEntryPath(const std::wstring& raw, std::wstring& out, bool& folder) {
    out.clear();
    folder = !raw.empty() && (raw.back() == L'/' || raw.back() == L'\\');
    if (raw.empty() || raw[0] == L'/' || raw[0] == L'\\' || raw.size() > 30000) return false;
    size_t at = 0;
    while (at <= raw.size()) {
        size_t end = raw.find_first_of(L"/\\", at);
        if (end == std::wstring::npos) end = raw.size();
        auto part = raw.substr(at, end - at);
        at = end + 1;
        if (part.empty() || part == L".") continue;
        if (part == L".." || part.size() > 255 || part.back() == L'.' || part.back() == L' ') return false;
        for (wchar_t c : part)
            if (c < 32 || wcschr(L"<>:\"|?*", c)) return false;
        auto stem = lowerAscii(part.substr(0, part.find(L'.')));
        while (!stem.empty() && stem.back() == L' ') stem.pop_back();
        bool device = stem == L"con" || stem == L"prn" || stem == L"aux" || stem == L"nul" || stem == L"conin$" || stem == L"conout$";
        if (stem.size() == 4 && (stem.compare(0, 3, L"com") == 0 || stem.compare(0, 3, L"lpt") == 0) && stem[3] >= L'1' && stem[3] <= L'9') device = true;
        if (device) return false;
        if (!out.empty()) out.push_back(L'\\');
        out += part;
    }
    return !out.empty();
}
// A huge result from a tiny archive ("zip bomb"): over 1 GB unpacked at more than 1000 times the packed size, or over 16 GB at all.
inline bool zipBomb(uint64_t packed, uint64_t unpacked) { return unpacked > (16ull << 30) || (unpacked > (1ull << 30) && unpacked / std::max<uint64_t>(1, packed) > 1000); }
// ---- Time ranges of "Trim video" ---------------------------------------------------------------------------------------------------
// "0:10-0:25", "10-25", "1:02:03.5-", "-30": from-to in [[h:]m:]s[.fraction]; no start means 0, no end means the end of the file (endMs -1).
struct TimeRange {
    bool ok = false;
    long long startMs = 0, endMs = -1;
};
inline bool parseClock(const std::wstring& text, long long& ms) {
    if (text.empty() || text.size() > 14) return false;
    long long total = 0, part = 0, fraction = 0, scale = 1000;
    int parts = 0;
    bool digits = false, dot = false;
    for (wchar_t c : text) {
        if (c >= L'0' && c <= L'9') {
            digits = true;
            if (dot) { scale /= 10; fraction += (c - L'0') * scale; }
            else part = part * 10 + (c - L'0');
        } else if (c == L':' && !dot && digits && parts < 2) { total = total * 60 + part; part = 0; ++parts; digits = false; }
        else if ((c == L'.' || c == L',') && !dot && digits) dot = true;
        else return false;
    }
    if (!digits) return false;
    ms = ((total * 60 + part) * 1000) + fraction;
    return true;
}
inline TimeRange parseTimeRange(const std::wstring& raw) {
    TimeRange r;
    std::wstring text;
    for (wchar_t c : raw)
        if (c != L' ' && c != L'\t') text.push_back(c);
    auto dash = text.find(L'-');
    if (dash == std::wstring::npos) return r;
    auto from = text.substr(0, dash), to = text.substr(dash + 1);
    if (!from.empty() && !parseClock(from, r.startMs)) return TimeRange();
    if (!to.empty() && !parseClock(to, r.endMs)) return TimeRange();
    if (from.empty() && to.empty()) return TimeRange();
    r.ok = r.endMs < 0 || r.endMs > r.startMs;
    return r;
}
// ---- Smart Organizer ---------------------------------------------------------------------------------------------------------------
// "Sort into folders": the files are moved into sub-folders of the folder they are in (or of the chosen folder). Mode 0: by kind of file (from the
// extension), 1: by month of the last change ("2024-05"), 2: by extension ("PNG").
constexpr int OrganizeModes = 3;
inline int categoryOf(const std::wstring& ext) { // ext: lower case, with the dot
    static const std::vector<std::vector<std::wstring>> lists = {
        {L".png", L".jpg", L".jpeg", L".jpe", L".jfif", L".gif", L".bmp", L".dib", L".tif", L".tiff", L".webp", L".heic", L".heif", L".avif", L".svg", L".ico", L".psd", L".raw", L".cr2", L".nef", L".arw", L".dng"},
        {L".mp4", L".mkv", L".avi", L".mov", L".wmv", L".flv", L".webm", L".m4v", L".mpg", L".mpeg"},
        {L".mp3", L".wav", L".flac", L".ogg", L".m4a", L".aac", L".wma", L".opus", L".mid"},
        {L".pdf", L".doc", L".docx", L".xls", L".xlsx", L".ppt", L".pptx", L".txt", L".rtf", L".odt", L".ods", L".odp", L".csv", L".md", L".epub", L".fb2", L".djvu"},
        {L".zip", L".7z", L".rar", L".tar", L".gz", L".tgz", L".xz", L".bz2", L".zst", L".iso"},
        {L".exe", L".msi", L".bat", L".cmd", L".ps1", L".apk"}};
    for (size_t i = 0; i < lists.size(); ++i)
        if (std::find(lists[i].begin(), lists[i].end(), ext) != lists[i].end()) return (int)i;
    return (int)lists.size(); // other
}
inline const wchar_t* categoryName(int c, bool russian) {
    static const wchar_t* names[7][2] = {{L"Pictures", L"Изображения"}, {L"Video", L"Видео"}, {L"Audio", L"Аудио"}, {L"Documents", L"Документы"}, {L"Archives", L"Архивы"}, {L"Programs", L"Программы"}, {L"Other", L"Прочее"}};
    return names[std::clamp(c, 0, 6)][russian];
}
// Year and month from FILETIME ticks (100 ns since 1601), local time already applied by the caller.
inline void monthOfTicks(uint64_t ticks, int& year, int& month) {
    int64_t z = (int64_t)(ticks / 864000000000ull) - 134774 + 719468; // days since 1970, shifted to 0000-03-01
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int64_t doe = z - era * 146097, yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    month = (int)(mp < 10 ? mp + 3 : mp - 9);
    year = (int)(yoe + era * 400 + (month <= 2));
}
// The sub-folder a file goes to; ticks are only used by mode 1.
inline std::wstring organizeFolder(int mode, const std::wstring& leaf, uint64_t ticks, bool russian) {
    if (mode == 1) {
        int y, m;
        monthOfTicks(ticks, y, m);
        wchar_t text[16];
        swprintf(text, 16, L"%04d-%02d", y, m);
        return text;
    }
    auto ext = extensionOf(leaf);
    if (mode == 2) {
        while (!ext.empty() && (ext.back() == L' ' || ext.back() == L'.')) ext.pop_back();
        if (ext.size() < 2) return russian ? L"Без расширения" : L"No extension";
        std::wstring up = ext.substr(1);
        for (auto& c : up)
            if (c >= L'a' && c <= L'z') c = (wchar_t)(c - L'a' + L'A');
        return up;
    }
    return categoryName(categoryOf(ext), russian);
}
struct OrganizeCount {
    std::wstring folder;
    int count = 0;
};
// The folders a selection would make, biggest first (the preview of the Options page).
inline std::vector<OrganizeCount> organizeCounts(int mode, const std::vector<std::wstring>& leaves, const std::vector<uint64_t>& ticks, bool russian) {
    std::vector<OrganizeCount> out;
    for (size_t i = 0; i < leaves.size(); ++i) {
        auto folder = organizeFolder(mode, leaves[i], i < ticks.size() ? ticks[i] : 0, russian);
        auto at = std::find_if(out.begin(), out.end(), [&](const OrganizeCount& o) { return lowerAscii(o.folder) == lowerAscii(folder); });
        if (at == out.end()) out.push_back({folder, 1});
        else ++at->count;
    }
    std::stable_sort(out.begin(), out.end(), [](const OrganizeCount& a, const OrganizeCount& b) { return a.count > b.count; });
    return out;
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
// A ceiling per image (a picture over it is refused with a clear error) and a budget shared by all workers.
constexpr uint64_t MaxImageBytes = 1ull << 30;
inline bool tooLarge(uint64_t width, uint64_t height) { return !width || !height || estimateBytes(width, height) > MaxImageBytes; }
// min(25% of the free RAM, 2 GB, [actions] memoryMb when set); at least 64 MB.
inline uint64_t budgetBytes(uint64_t freeRam, int memoryMb) {
    uint64_t budget = std::min<uint64_t>(freeRam / 4, 2ull << 30);
    if (memoryMb > 0) budget = std::min<uint64_t>(budget, (uint64_t)memoryMb << 20);
    return std::max<uint64_t>(budget, 64ull << 20);
}
// A job starts when it fits next to the running ones; one that does not fit even alone runs alone.
inline bool admit(uint64_t inUse, uint64_t want, uint64_t budget, int running) { return running == 0 || inUse + want <= budget; }
// min(cores / 2, 4) background workers, at least one, never more than there are files.
inline int workerCount(unsigned cores, size_t files) { return (int)std::max<size_t>(1, std::min<size_t>({std::max(1u, cores / 2), 4, files})); }
// ---- Favorites, hidden actions, history ---------------------------------------------------------------------------------------
// [actions] <id>=normal|favorite|hidden (settings, Launcher page): favorites go first, hidden ones are not offered in the menus.
enum class Pin { Normal, Favorite, Hidden };
inline Pin pinFrom(const std::wstring& value) { return value == L"favorite" ? Pin::Favorite : value == L"hidden" ? Pin::Hidden : Pin::Normal; }
inline std::vector<const Action*> arrange(const std::vector<const Action*>& list, const std::function<Pin(const Action&)>& pinOf) {
    std::vector<const Action*> out;
    for (auto* a : list)
        if (pinOf(*a) == Pin::Favorite) out.push_back(a);
    for (auto* a : list)
        if (pinOf(*a) == Pin::Normal) out.push_back(a);
    return out;
}
// One finished run, kept as a tab-separated line in %APPDATA%\Shellarchy\actions-history (newest first, 50 at most).
struct HistoryEntry {
    uint64_t when = 0; // seconds since 1970
    std::wstring id, first; // action id, name of the first file
    int count = 0, ok = 0, failed = 0;
};
constexpr size_t HistoryLimit = 50;
inline std::wstring historyLine(const HistoryEntry& e) {
    return std::to_wstring(e.when) + L"\t" + e.id + L"\t" + std::to_wstring(e.count) + L"\t" + std::to_wstring(e.ok) + L"\t" + std::to_wstring(e.failed) + L"\t" + e.first;
}
inline bool parseHistoryLine(const std::wstring& line, HistoryEntry& e) {
    std::vector<std::wstring> part;
    for (size_t at = 0; part.size() < 6;) {
        auto tab = line.find(L'\t', at);
        if (part.size() == 5 || tab == std::wstring::npos) { part.push_back(line.substr(at)); break; }
        part.push_back(line.substr(at, tab - at));
        at = tab + 1;
    }
    if (part.size() != 6 || part[1].empty() || part[0].find_first_not_of(L"0123456789") != std::wstring::npos || part[0].empty()) return false;
    e.when = _wcstoui64(part[0].c_str(), nullptr, 10);
    e.id = part[1];
    e.count = _wtoi(part[2].c_str());
    e.ok = _wtoi(part[3].c_str());
    e.failed = _wtoi(part[4].c_str());
    e.first = part[5];
    return true;
}
inline std::vector<HistoryEntry> addHistory(std::vector<HistoryEntry> list, const HistoryEntry& e) {
    list.insert(list.begin(), e);
    if (list.size() > HistoryLimit) list.resize(HistoryLimit);
    return list;
}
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
