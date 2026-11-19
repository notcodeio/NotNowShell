#pragma once
// Pure logic of the clipboard history (NotNowClip.exe): entries, de-duplication, pinning, limits, search, the file format.
// No clipboard or window calls, so the unit tests cover it. An entry is text, a list of files or an image (a bitmap file
// kept next to the history; the entry only names it).
#include <algorithm>
#include <cstdio>
#include <cwctype>
#include <string>
#include <vector>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
namespace clip {
enum class Type : char { Text = 't', Files = 'f', Image = 'i' };
// What the row shows (icon and colour); derived from the entry, never stored.
enum class Kind { Text, Link, Path, Code, Mail, Files, Image };
// A text keeps the formatting it was copied with (R53): the bits say which files <id>.rtf / <id>.htm sit next to the history. The plain
// text stays in the record whatever else is kept, and is what search and the list use.
constexpr int FormatRtf = 1, FormatHtml = 2;
struct Entry {
    unsigned long long id = 0;   // unique and growing: also the name of an image blob (<id>.bmp)
    Type type = Type::Text;
    bool pinned = false;
    unsigned long long time = 0; // FILETIME (100 ns since 1601) of the last copy
    std::wstring text;           // Text: the text. Files: one path per line. Image: "<width>x<height>"
    int count = 1;               // Files: number of paths
    int formats = 0;             // Text: FormatRtf | FormatHtml
};
inline std::string utf8(const std::wstring& text) {
    if (text.empty()) return {};
    int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    std::string out((size_t)std::max(size, 0), '\0');
    if (size > 0) WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), out.data(), size, nullptr, nullptr);
    return out;
}
inline std::wstring wide(const std::string& text) {
    if (text.empty()) return {};
    int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0);
    std::wstring out((size_t)std::max(size, 0), L'\0');
    if (size > 0) MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), out.data(), size);
    return out;
}
inline std::wstring trimmed(const std::wstring& text) {
    size_t a = 0, b = text.size();
    while (a < b && iswspace(text[a])) ++a;
    while (b > a && iswspace(text[b - 1])) --b;
    return text.substr(a, b - a);
}
inline bool startsWith(const std::wstring& text, const wchar_t* prefix) { return _wcsnicmp(text.c_str(), prefix, wcslen(prefix)) == 0; }
inline Kind kindOf(const Entry& e) {
    if (e.type == Type::Files) return Kind::Files;
    if (e.type == Type::Image) return Kind::Image;
    auto t = trimmed(e.text);
    bool oneLine = t.find(L'\n') == std::wstring::npos && t.find(L' ') == std::wstring::npos;
    if (oneLine && (startsWith(t, L"http://") || startsWith(t, L"https://") || startsWith(t, L"www."))) return Kind::Link;
    if (oneLine && t.find(L'@') != std::wstring::npos && t.find(L'@') > 0 && t.find(L'.', t.find(L'@')) != std::wstring::npos &&
        t.find(L'\\') == std::wstring::npos && t.find(L'/') == std::wstring::npos)
        return Kind::Mail;
    bool drive = t.size() > 2 && iswalpha(t[0]) && t[1] == L':' && (t[2] == L'\\' || t[2] == L'/');
    if (t.find(L'\n') == std::wstring::npos && (drive || startsWith(t, L"\\\\"))) return Kind::Path;
    int marks = 0; // braces, semicolons, arrows and the like: source code more than prose
    for (wchar_t c : t)
        if (c == L'{' || c == L'}' || c == L';' || c == L'<' || c == L'>' || c == L'=' || c == L'(' || c == L')') ++marks;
    if (t.size() > 8 && marks * 12 > (int)t.size() && t.find(L'\n') != std::wstring::npos) return Kind::Code;
    return Kind::Text;
}
// One line for the row: whitespace runs become single spaces, cut at `limit` characters.
inline std::wstring preview(const Entry& e, size_t limit = 200) {
    std::wstring source = e.type == Type::Files ? e.text : e.text, out;
    if (e.type == Type::Image) return source;
    bool space = false;
    for (wchar_t c : source) {
        if (iswspace(c) || c < 32) {
            space = !out.empty();
            continue;
        }
        if (space) out += L' ';
        space = false;
        out += c;
        if (out.size() >= limit) break;
    }
    return out;
}
// A new copy goes to the front. The same content that is already there moves up instead of repeating (keeping its pin);
// images are never compared (each copy is its own file).
inline void push(std::vector<Entry>& list, Entry entry) {
    if (entry.type != Type::Image) {
        auto same = std::find_if(list.begin(), list.end(), [&](const Entry& e) { return e.type == entry.type && e.text == entry.text; });
        if (same != list.end()) {
            entry.pinned = same->pinned;
            entry.id = same->id;
            list.erase(same);
        }
    }
    list.insert(list.begin(), std::move(entry));
}
// Drops what is over `limit` (unpinned entries only, oldest first) or older than `days`. Returns the dropped entries so the
// caller can delete image files.
inline std::vector<Entry> prune(std::vector<Entry>& list, size_t limit, unsigned days, unsigned long long now) {
    std::vector<Entry> dropped;
    const unsigned long long span = (unsigned long long)days * 86400ull * 10000000ull;
    size_t kept = 0;
    std::vector<Entry> out;
    for (auto& e : list) {
        bool old = days > 0 && now > e.time && now - e.time > span;
        if (!e.pinned && (old || kept >= limit)) {
            dropped.push_back(std::move(e));
            continue;
        }
        if (!e.pinned) ++kept;
        out.push_back(std::move(e));
    }
    list = std::move(out);
    return dropped;
}
inline bool togglePin(std::vector<Entry>& list, unsigned long long id) {
    for (auto& e : list)
        if (e.id == id) return e.pinned = !e.pinned, true;
    return false;
}
inline bool remove(std::vector<Entry>& list, unsigned long long id, Entry* removed = nullptr) {
    auto at = std::find_if(list.begin(), list.end(), [&](const Entry& e) { return e.id == id; });
    if (at == list.end()) return false;
    if (removed) *removed = *at;
    list.erase(at);
    return true;
}
inline std::vector<Entry> clearUnpinned(std::vector<Entry>& list) {
    std::vector<Entry> dropped, kept;
    for (auto& e : list) (e.pinned ? kept : dropped).push_back(std::move(e));
    list = std::move(kept);
    return dropped;
}
// Moves an entry to the front (it was just pasted); false when it is not there.
inline bool promote(std::vector<Entry>& list, unsigned long long id, unsigned long long now) {
    auto at = std::find_if(list.begin(), list.end(), [&](const Entry& e) { return e.id == id; });
    if (at == list.end()) return false;
    Entry e = *at;
    e.time = now;
    list.erase(at);
    list.insert(list.begin(), std::move(e));
    return true;
}
// The tabs of the window (R54). Text holds plain text, code, paths and mail addresses; links have a tab of their own.
enum class Tab { All, Text, Links, Images, Files, Pinned };
constexpr int TabCount = 6;
inline bool inTab(const Entry& e, Tab tab) {
    switch (tab) {
        case Tab::All: return true;
        case Tab::Pinned: return e.pinned;
        case Tab::Images: return e.type == Type::Image;
        case Tab::Files: return e.type == Type::Files;
        case Tab::Links: return kindOf(e) == Kind::Link;
        case Tab::Text: return e.type == Type::Text && kindOf(e) != Kind::Link;
    }
    return true;
}
// What the window lists: pinned entries first (in their order), then the rest, both newest first; `query` keeps entries
// that contain every word of it (any case); `tab` keeps the entries that belong to that tab.
inline std::vector<size_t> view(const std::vector<Entry>& list, const std::wstring& query, Tab tab = Tab::All) {
    std::vector<std::wstring> words;
    for (size_t p = 0; p < query.size();) {
        while (p < query.size() && iswspace(query[p])) ++p;
        size_t q = p;
        while (q < query.size() && !iswspace(query[q])) ++q;
        if (q > p) {
            std::wstring w = query.substr(p, q - p);
            std::transform(w.begin(), w.end(), w.begin(), towlower);
            words.push_back(w);
        }
        p = q;
    }
    std::vector<size_t> pinned, rest;
    for (size_t i = 0; i < list.size(); ++i) {
        if (!inTab(list[i], tab)) continue;
        std::wstring low = list[i].text;
        std::transform(low.begin(), low.end(), low.begin(), towlower);
        bool all = true;
        for (auto& w : words)
            if (low.find(w) == std::wstring::npos) all = false;
        if (!all) continue;
        (list[i].pinned ? pinned : rest).push_back(i);
    }
    pinned.insert(pinned.end(), rest.begin(), rest.end());
    return pinned;
}
// ---- File format: "AUI-CLIP 2\n" then records "<id> <type> <pinned> <time> <count> <bytes> <formats>\n<payload bytes>\n" ----------------
// Version 1 (before the formatting: no <formats>) is still read; a file is always written as version 2 (docs/DECISIONS.md).
inline std::string serialize(const std::vector<Entry>& list) {
    std::string out = "AUI-CLIP 2\n";
    for (auto& e : list) {
        auto payload = utf8(e.text);
        out += std::to_string(e.id) + " " + (char)e.type + " " + (e.pinned ? "1" : "0") + " " + std::to_string(e.time) + " " +
               std::to_string(e.count) + " " + std::to_string(payload.size()) + " " + std::to_string(e.formats) + "\n" + payload + "\n";
    }
    return out;
}
// Reads records until the data stops making sense (a torn last record is dropped, the earlier ones stay).
inline std::vector<Entry> parse(const std::string& bytes) {
    std::vector<Entry> list;
    static const std::string headerV1 = "AUI-CLIP 1\n", header = "AUI-CLIP 2\n";
    bool version2 = bytes.compare(0, header.size(), header) == 0;
    if (!version2 && bytes.compare(0, headerV1.size(), headerV1) != 0) return list;
    size_t at = header.size();
    while (at < bytes.size()) {
        size_t eol = bytes.find('\n', at);
        if (eol == std::string::npos) break;
        unsigned long long id = 0, time = 0, size = 0;
        int count = 1;
        char type = 0;
        int pinned = 0, formats = 0;
        if (sscanf(bytes.substr(at, eol - at).c_str(), "%llu %c %d %llu %d %llu %d", &id, &type, &pinned, &time, &count, &size, &formats) != (version2 ? 7 : 6)) break;
        if ((type != 't' && type != 'f' && type != 'i') || eol + 1 + size + 1 > bytes.size() || bytes[eol + 1 + size] != '\n') break;
        Entry e;
        e.id = id;
        e.type = (Type)type;
        e.pinned = pinned != 0;
        e.time = time;
        e.count = std::max(count, 1);
        e.formats = type == 't' ? (formats & (FormatRtf | FormatHtml)) : 0;
        e.text = wide(bytes.substr(eol + 1, (size_t)size));
        list.push_back(std::move(e));
        at = eol + 1 + (size_t)size + 1;
    }
    return list;
}
inline unsigned long long nextId(const std::vector<Entry>& list) {
    unsigned long long id = 0;
    for (auto& e : list) id = std::max(id, e.id);
    return id + 1;
}
} // namespace clip
