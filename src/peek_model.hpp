#pragma once
// Pure part of the quick preview (NotNowPeek.exe, Space on a file): what kind of preview a file gets, the texts of its
// header, light syntax colouring of text and code, the order of the files next to it, the fit of a picture. No window and no
// file access here: unit-tested in tests/unit.cpp. Written from scratch on top of the Windows APIs only.
#include <algorithm>
#include <cwctype>
#include <string>
#include <vector>
#include "strings.hpp"

namespace peek {
enum class Kind { Image, Text, Pdf, Folder, Media, Archive, Document, Other };
inline std::wstring lower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), towlower);
    return s;
}
inline std::wstring leaf(const std::wstring& path) {
    auto end = path.find_last_not_of(L"\\/");
    if (end == std::wstring::npos) return path;
    auto start = path.find_last_of(L"\\/", end);
    return path.substr(start == std::wstring::npos ? 0 : start + 1, end - (start == std::wstring::npos ? 0 : start + 1) + 1);
}
inline std::wstring parent(const std::wstring& path) {
    auto end = path.find_last_not_of(L"\\/");
    if (end == std::wstring::npos) return L"";
    auto cut = path.find_last_of(L"\\/", end);
    return cut == std::wstring::npos ? L"" : path.substr(0, cut + 1);
}
inline std::wstring extension(const std::wstring& path) {
    auto name = leaf(path);
    auto dot = name.find_last_of(L'.');
    return dot == std::wstring::npos || dot == 0 ? L"" : lower(name.substr(dot));
}
inline bool oneOf(const std::wstring& ext, std::initializer_list<const wchar_t*> list) {
    for (auto item : list)
        if (ext == item) return true;
    return false;
}
inline bool imageExt(const std::wstring& e) {
    return oneOf(e, {L".png", L".jpg", L".jpeg", L".jfif", L".bmp", L".gif", L".tif", L".tiff", L".ico", L".webp", L".heic", L".heif", L".avif", L".jxr", L".dds",
                     L".dng", L".raw", L".cr2", L".cr3", L".nef", L".arw", L".orf", L".rw2", L".pef", L".raf", L".crw", L".nrw", L".sr2", L".srf"});
}
inline bool textExt(const std::wstring& e) {
    return oneOf(e, {L".txt", L".md", L".markdown", L".log", L".ini", L".cfg", L".conf", L".toml", L".json", L".jsonc", L".yaml", L".yml", L".xml", L".csv", L".tsv",
                     L".cpp", L".cc", L".cxx", L".c", L".h", L".hpp", L".hh", L".inl", L".cs", L".java", L".kt", L".go", L".rs", L".swift", L".js", L".mjs", L".ts", L".tsx",
                     L".jsx", L".py", L".rb", L".php", L".lua", L".sh", L".bat", L".cmd", L".ps1", L".psm1", L".sql", L".html", L".htm", L".css", L".scss", L".svg", L".rc",
                     L".cmake", L".gitignore", L".gitattributes", L".editorconfig", L".reg", L".vbs", L".tex", L".srt", L".nfo"});
}
inline bool mediaExt(const std::wstring& e) {
    return oneOf(e, {L".mp4", L".mkv", L".avi", L".mov", L".wmv", L".webm", L".m4v", L".flv", L".mpg", L".mpeg", L".ts", L".m2ts", L".mp3", L".flac", L".wav", L".ogg", L".m4a", L".aac", L".wma", L".opus"});
}
inline bool archiveExt(const std::wstring& e) {
    return oneOf(e, {L".zip", L".7z", L".rar", L".tar", L".gz", L".tgz", L".bz2", L".xz", L".cab", L".iso", L".jar", L".apk", L".epub", L".cbz", L".vsix", L".nupkg", L".whl"});
}
// Documents whose text we read ourselves: Office Open XML, OpenDocument and RTF.
inline bool documentExt(const std::wstring& e) { return oneOf(e, {L".docx", L".docm", L".dotx", L".xlsx", L".xlsm", L".pptx", L".pptm", L".odt", L".ods", L".odp", L".rtf"}); }
// `.ts` is both TypeScript and a video container: text wins, a video of that name is rare and its thumbnail is not needed.
inline Kind classify(const std::wstring& path, bool isDirectory) {
    if (isDirectory) return Kind::Folder;
    auto e = extension(path);
    if (e == L".pdf") return Kind::Pdf;
    if (documentExt(e)) return Kind::Document;
    if (imageExt(e)) return Kind::Image;
    if (textExt(e) || leaf(path) == L"Makefile" || leaf(path) == L"CMakeLists.txt" || leaf(path) == L"LICENSE") return Kind::Text;
    if (mediaExt(e)) return Kind::Media;
    if (archiveExt(e)) return Kind::Archive;
    return Kind::Other;
}
// A short name for the header: "PNG", "C++", "PDF", "Folder".
inline std::wstring typeName(const std::wstring& path, Kind kind, bool russian) {
    if (kind == Kind::Folder) return russian ? L"Папка" : tr::translate(L"Folder");
    auto e = extension(path);
    struct Pair {
        const wchar_t* ext;
        const wchar_t* name;
    };
    static const Pair names[] = {{L".cpp", L"C++"}, {L".cc", L"C++"}, {L".cxx", L"C++"}, {L".hpp", L"C++"}, {L".hh", L"C++"}, {L".h", L"C/C++"}, {L".c", L"C"},
                                 {L".cs", L"C#"}, {L".js", L"JavaScript"}, {L".mjs", L"JavaScript"}, {L".ts", L"TypeScript"}, {L".tsx", L"TypeScript"},
                                 {L".py", L"Python"}, {L".ps1", L"PowerShell"}, {L".json", L"JSON"}, {L".md", L"Markdown"}, {L".html", L"HTML"},
                                 {L".htm", L"HTML"}, {L".css", L"CSS"}, {L".xml", L"XML"}, {L".yaml", L"YAML"}, {L".yml", L"YAML"}, {L".ini", L"INI"},
                                 {L".sh", L"Shell"}, {L".bat", L"Batch"}, {L".cmd", L"Batch"}, {L".sql", L"SQL"}, {L".rs", L"Rust"}, {L".go", L"Go"},
                                 {L".java", L"Java"}, {L".txt", russian ? L"Текст" : tr::translate(L"Text")}, {L".log", russian ? L"Журнал" : tr::translate(L"Log")}, {L".csv", L"CSV"},
                                 {L".docx", L"Word"}, {L".docm", L"Word"}, {L".dotx", L"Word"}, {L".xlsx", L"Excel"}, {L".xlsm", L"Excel"}, {L".pptx", L"PowerPoint"},
                                 {L".pptm", L"PowerPoint"}, {L".odt", L"OpenDocument"}, {L".ods", L"OpenDocument"}, {L".odp", L"OpenDocument"}, {L".rtf", L"RTF"},
                                 {L".zip", L"ZIP"}, {L".rar", L"RAR"}, {L".7z", L"7-Zip"}, {L".tar", L"TAR"}, {L".gz", L"GZIP"}, {L".tgz", L"TAR.GZ"}, {L".iso", L"ISO"},
                                 {L".epub", L"EPUB"}, {L".jar", L"JAR"}, {L".apk", L"APK"}, {L".cab", L"CAB"},
                                 {L".pdf", L"PDF"}, {L".jpg", L"JPEG"}, {L".jpeg", L"JPEG"}, {L".png", L"PNG"}, {L".gif", L"GIF"}, {L".bmp", L"BMP"},
                                 {L".webp", L"WebP"}, {L".ico", russian ? L"Значок" : tr::translate(L"Icon")}, {L".tif", L"TIFF"}, {L".tiff", L"TIFF"},
                                 {L".dng", L"DNG"}, {L".raw", L"RAW"}, {L".cr2", L"Canon RAW"}, {L".cr3", L"Canon RAW"}, {L".nef", L"Nikon RAW"},
                                 {L".arw", L"Sony RAW"}, {L".orf", L"Olympus RAW"}, {L".rw2", L"Panasonic RAW"}, {L".raf", L"Fujifilm RAW"}, {L".pef", L"Pentax RAW"}};
    for (auto& n : names)
        if (e == n.ext) return n.name;
    if (e.empty()) return russian ? L"Файл" : tr::translate(L"File");
    std::wstring upper = e.substr(1);
    std::transform(upper.begin(), upper.end(), upper.begin(), towupper);
    return upper;
}
inline std::wstring sizeText(unsigned long long bytes, bool russian) {
    const wchar_t* units[] = {L"Б", L"КБ", L"МБ", L"ГБ", L"ТБ"};
    const wchar_t* unitsEn[] = {L"B", L"KB", L"MB", L"GB", L"TB"};
    double value = (double)bytes;
    int unit = 0;
    while (value >= 1024.0 && unit < 4) {
        value /= 1024.0;
        ++unit;
    }
    wchar_t text[48];
    if (unit == 0) swprintf(text, 48, L"%llu %ls", bytes, russian ? units[0] : unitsEn[0]);
    else swprintf(text, 48, value >= 100 ? L"%.0f %ls" : L"%.1f %ls", value, russian ? units[unit] : unitsEn[unit]);
    std::wstring out = text;
    if (russian) std::replace(out.begin(), out.end(), L'.', L',');
    return out;
}
// "3 files", "1 file", "2 файла", "5 файлов" ...
inline std::wstring countText(unsigned long long n, bool russian, const wchar_t* one, const wchar_t* few, const wchar_t* many, const wchar_t* oneEn, const wchar_t* manyEn) {
    if (!russian) return std::to_wstring(n) + L" " + (n == 1 ? tr::translate(oneEn) : tr::translate(manyEn));
    unsigned long long m10 = n % 10, m100 = n % 100;
    return std::to_wstring(n) + L" " + (m10 == 1 && m100 != 11 ? one : (m10 >= 2 && m10 <= 4 && (m100 < 12 || m100 > 14)) ? few : many);
}
inline std::wstring filesText(unsigned long long n, bool russian) { return countText(n, russian, L"файл", L"файла", L"файлов", L"file", L"files"); }
// ---- Light syntax colouring ----------------------------------------------------------------------------------------------
enum class Family { Plain, CLike, Hash, Markup, Json };
inline Family familyOf(const std::wstring& path) {
    auto e = extension(path);
    if (oneOf(e, {L".cpp", L".cc", L".cxx", L".c", L".h", L".hpp", L".hh", L".inl", L".cs", L".java", L".kt", L".go", L".rs", L".swift", L".js", L".mjs", L".ts",
                  L".tsx", L".jsx", L".php", L".css", L".scss", L".rc"}))
        return Family::CLike;
    if (oneOf(e, {L".py", L".rb", L".sh", L".ps1", L".psm1", L".yaml", L".yml", L".toml", L".ini", L".cfg", L".conf", L".cmake", L".gitignore", L".reg"}) || leaf(path) == L"CMakeLists.txt" || leaf(path) == L"Makefile")
        return Family::Hash;
    if (oneOf(e, {L".json", L".jsonc"})) return Family::Json;
    if (oneOf(e, {L".html", L".htm", L".xml", L".svg"})) return Family::Markup;
    return Family::Plain;
}
enum class Token { Plain, Keyword, String, Comment, Number };
struct Span {
    size_t start, length;
    Token token;
};
inline bool keyword(Family family, const std::wstring& word) {
    static const wchar_t* clike[] = {L"if", L"else", L"for", L"while", L"do", L"switch", L"case", L"break", L"continue", L"return", L"class", L"struct", L"enum", L"namespace",
                                     L"using", L"typedef", L"template", L"typename", L"const", L"constexpr", L"static", L"inline", L"virtual", L"override", L"public",
                                     L"private", L"protected", L"new", L"delete", L"try", L"catch", L"throw", L"auto", L"void", L"bool", L"int", L"long", L"short",
                                     L"char", L"float", L"double", L"unsigned", L"signed", L"true", L"false", L"nullptr", L"null", L"this", L"function", L"var", L"let",
                                     L"fn", L"pub", L"mut", L"impl", L"trait", L"import", L"export", L"from", L"extends", L"interface", L"package", L"func", L"go",
                                     L"defer", L"async", L"await", L"yield", L"default", L"include", L"define", L"pragma", L"ifdef", L"endif", L"ifndef", L"extern"};
    static const wchar_t* hash[] = {L"if", L"elif", L"else", L"fi", L"then", L"for", L"foreach", L"while", L"do", L"done", L"def", L"class", L"return", L"import",
                                    L"from", L"as", L"with", L"try", L"except", L"finally", L"raise", L"lambda", L"in", L"not", L"and", L"or", L"is", L"None", L"True",
                                    L"False", L"function", L"param", L"switch", L"case", L"esac", L"set", L"export", L"local", L"echo", L"true", L"false", L"null"};
    if (family == Family::CLike || family == Family::Json) {
        for (auto k : clike)
            if (word == k) return family == Family::CLike || word == L"true" || word == L"false" || word == L"null";
    } else if (family == Family::Hash) {
        for (auto k : hash)
            if (word == k) return true;
    }
    return false;
}
// Colours one line. `inBlock` carries a /* ... */ comment across lines (C-like only).
inline std::vector<Span> highlight(Family family, const std::wstring& line, bool& inBlock) {
    std::vector<Span> spans;
    auto push = [&](size_t start, size_t length, Token t) {
        if (length) spans.push_back({start, length, t});
    };
    size_t i = 0, n = line.size();
    if (family == Family::Plain) {
        push(0, n, Token::Plain);
        return spans;
    }
    if (family == Family::Markup) {
        while (i < n) {
            if (line.compare(i, 4, L"<!--") == 0) {
                auto end = line.find(L"-->", i + 4);
                size_t stop = end == std::wstring::npos ? n : end + 3;
                push(i, stop - i, Token::Comment);
                i = stop;
            } else if (line[i] == L'<') {
                auto end = line.find(L'>', i);
                size_t stop = end == std::wstring::npos ? n : end + 1;
                push(i, stop - i, Token::Keyword);
                i = stop;
            } else {
                size_t stop = line.find(L'<', i);
                if (stop == std::wstring::npos) stop = n;
                push(i, stop - i, Token::Plain);
                i = stop;
            }
        }
        return spans;
    }
    while (i < n) {
        if (inBlock) {
            auto end = line.find(L"*/", i);
            size_t stop = end == std::wstring::npos ? n : end + 2;
            if (end != std::wstring::npos) inBlock = false;
            push(i, stop - i, Token::Comment);
            i = stop;
            continue;
        }
        wchar_t c = line[i];
        bool comment = (family == Family::CLike && c == L'/' && i + 1 < n && line[i + 1] == L'/') || (family == Family::Hash && (c == L'#' || (c == L';' && i == 0)));
        if (comment) {
            push(i, n - i, Token::Comment);
            break;
        }
        if (family == Family::CLike && c == L'/' && i + 1 < n && line[i + 1] == L'*') {
            auto end = line.find(L"*/", i + 2);
            if (end != std::wstring::npos) {
                push(i, end + 2 - i, Token::Comment);
                i = end + 2;
            } else {
                inBlock = true;
                push(i, n - i, Token::Comment);
                i = n;
            }
            continue;
        }
        if (c == L'"' || c == L'\'' || (c == L'`' && family == Family::CLike)) {
            size_t j = i + 1;
            while (j < n && line[j] != c) j += line[j] == L'\\' ? 2 : 1;
            size_t stop = std::min(n, j + 1);
            push(i, stop - i, Token::String);
            i = stop;
            continue;
        }
        if (iswdigit(c) || (c == L'-' && i + 1 < n && iswdigit(line[i + 1]) && (i == 0 || !iswalnum(line[i - 1])))) {
            size_t j = i + 1;
            while (j < n && (iswalnum(line[j]) || line[j] == L'.' || line[j] == L'_')) ++j;
            push(i, j - i, Token::Number);
            i = j;
            continue;
        }
        if (iswalpha(c) || c == L'_' || c == L'#' || c == L'$') {
            size_t j = i + 1;
            while (j < n && (iswalnum(line[j]) || line[j] == L'_')) ++j;
            auto word = line.substr(i, j - i);
            if (word[0] == L'#' || word[0] == L'$') word = word.substr(1);
            push(i, j - i, keyword(family, word) ? Token::Keyword : Token::Plain);
            i = j;
            continue;
        }
        size_t j = i + 1;
        while (j < n && !iswalnum(line[j]) && line[j] != L'_' && line[j] != L'"' && line[j] != L'\'' && line[j] != L'/' && line[j] != L'#') ++j;
        push(i, j - i, Token::Plain);
        i = j;
    }
    return spans;
}
// ---- Hex view and RTF ------------------------------------------------------------------------------------------------------
// "00000010  48 65 6C 6C 6F 20 77 6F  72 6C 64 0A 00 01 02 03  |Hello world.....|": what a file with no preview shows.
inline std::vector<std::wstring> hexLines(const unsigned char* data, size_t count, size_t baseOffset = 0) {
    std::vector<std::wstring> lines;
    for (size_t row = 0; row < count; row += 16) {
        wchar_t head[24];
        swprintf(head, 24, L"%08llX  ", (unsigned long long)(baseOffset + row));
        std::wstring line = head, ascii;
        for (size_t i = 0; i < 16; ++i) {
            if (row + i < count) {
                wchar_t cell[8];
                swprintf(cell, 8, L"%02X ", data[row + i]);
                line += cell;
                ascii += data[row + i] >= 32 && data[row + i] < 127 ? (wchar_t)data[row + i] : L'.';
            } else
                line += L"   ";
            if (i == 7) line += L' ';
        }
        lines.push_back(line + L" |" + ascii + L"|");
    }
    return lines;
}
// Plain text of an RTF document: control words dropped, \par and \line become line ends, \'hh and \uN are decoded (Windows-1251 when
// the document says \ansicpg1251, else Latin-1); the groups of fonts, colours, pictures and \* destinations are skipped.
inline std::wstring rtfText(const std::string& rtf) {
    std::wstring out;
    int depth = 0, skipDepth = -1, skipChars = 1;
    bool cyrillic = rtf.find("\\ansicpg1251") != std::string::npos;
    for (size_t i = 0; i < rtf.size(); ++i) {
        char c = rtf[i];
        if (c == '{') {
            ++depth;
            if (skipDepth < 0 && i + 1 < rtf.size() && rtf[i + 1] == '\\') {
                std::string word;
                if (i + 2 < rtf.size() && rtf[i + 2] == '*') word = "*";
                else {
                    size_t e = i + 2;
                    while (e < rtf.size() && isalpha((unsigned char)rtf[e])) ++e;
                    word = rtf.substr(i + 2, e - i - 2);
                }
                if (word == "*" || word == "fonttbl" || word == "colortbl" || word == "stylesheet" || word == "info" || word == "pict" || word == "header" || word == "footer" || word == "themedata")
                    skipDepth = depth;
            }
        } else if (c == '}') {
            if (depth == skipDepth) skipDepth = -1;
            if (depth > 0) --depth;
        } else if (c == '\\') {
            if (i + 1 >= rtf.size()) break;
            char n = rtf[i + 1];
            if (n == '\\' || n == '{' || n == '}') {
                if (skipDepth < 0) out += (wchar_t)n;
                ++i;
            } else if (n == '\'') {
                if (i + 3 < rtf.size() && skipDepth < 0) {
                    unsigned code = (unsigned)strtoul(rtf.substr(i + 2, 2).c_str(), nullptr, 16);
                    out += code >= 0xC0 && cyrillic ? (wchar_t)(0x410 + code - 0xC0) : (wchar_t)code;
                }
                i += 3;
            } else if (n == '~') {
                if (skipDepth < 0) out += L' ';
                ++i;
            } else if (n == '-' || n == '_' || n == '*') {
                ++i;
            } else if (isalpha((unsigned char)n)) {
                size_t j = i + 1;
                while (j < rtf.size() && isalpha((unsigned char)rtf[j])) ++j;
                std::string word = rtf.substr(i + 1, j - i - 1);
                bool negative = j < rtf.size() && rtf[j] == '-';
                if (negative) ++j;
                long number = 0;
                bool hasNumber = false;
                while (j < rtf.size() && isdigit((unsigned char)rtf[j])) {
                    number = number * 10 + (rtf[j] - '0');
                    hasNumber = true;
                    ++j;
                }
                if (negative) number = -number;
                if (j < rtf.size() && rtf[j] == ' ') ++j; // the delimiter space belongs to the word
                if (skipDepth < 0) {
                    if (word == "par" || word == "line" || word == "sect" || word == "page") out += L'\n';
                    else if (word == "tab") out += L'\t';
                    else if (word == "u" && hasNumber) {
                        out += (wchar_t)(number < 0 ? number + 65536 : number);
                        j = std::min(rtf.size(), j + (size_t)std::max(skipChars, 0)); // the ANSI stand-in that follows
                    } else if (word == "uc" && hasNumber)
                        skipChars = (int)number;
                }
                i = j - 1;
            } else
                ++i;
        } else if (c != '\r' && c != '\n' && skipDepth < 0)
            out += (wchar_t)(unsigned char)c;
    }
    return out;
}
// ---- Neighbours -----------------------------------------------------------------------------------------------------------
// Natural order of names ("file2" before "file10"), ignoring case.
inline bool naturalLess(const std::wstring& a, const std::wstring& b) {
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (iswdigit(a[i]) && iswdigit(b[j])) {
            size_t si = i, sj = j;
            while (si < a.size() && a[si] == L'0') ++si;
            while (sj < b.size() && b[sj] == L'0') ++sj;
            size_t ei = si, ej = sj;
            while (ei < a.size() && iswdigit(a[ei])) ++ei;
            while (ej < b.size() && iswdigit(b[ej])) ++ej;
            if (ei - si != ej - sj) return ei - si < ej - sj;
            int cmp = a.compare(si, ei - si, b, sj, ej - sj);
            if (cmp) return cmp < 0;
            i = ei;
            j = ej;
        } else {
            wchar_t x = towlower(a[i]), y = towlower(b[j]);
            if (x != y) return x < y;
            ++i;
            ++j;
        }
    }
    return a.size() - i < b.size() - j;
}
struct Neighbour {
    std::wstring name;
    bool directory = false;
};
// Folders first, then files, each in natural order: what the user sees in a file manager sorted by name.
inline void sortNeighbours(std::vector<Neighbour>& list) {
    std::sort(list.begin(), list.end(), [](const Neighbour& a, const Neighbour& b) {
        if (a.directory != b.directory) return a.directory;
        return naturalLess(a.name, b.name);
    });
}
// The position of `name` in the sorted list and the position `step` away (wrapping), -1 when not found.
inline int indexOf(const std::vector<Neighbour>& list, const std::wstring& name) {
    for (size_t i = 0; i < list.size(); ++i)
        if (lower(list[i].name) == lower(name)) return (int)i;
    return -1;
}
inline int stepped(int index, int step, int count) {
    if (count <= 0 || index < 0) return -1;
    return ((index + step) % count + count) % count;
}
// ---- Picture fit ----------------------------------------------------------------------------------------------------------
// Scale that fits a picture into a box (never above 1:1 unless zoomed in); `zoom` is a multiplier of the fitted size.
inline double fitScale(int imageW, int imageH, int boxW, int boxH, double zoom = 1.0) {
    if (imageW <= 0 || imageH <= 0 || boxW <= 0 || boxH <= 0) return 1.0;
    double fit = std::min((double)boxW / imageW, (double)boxH / imageH);
    return std::min(fit, 1.0) * std::clamp(zoom, 0.25, 8.0);
}
} // namespace peek
