#pragma once
// Pure part of the Run window (ShellarchyRun.exe, Win+R): what a typed line means, the history of started commands and the
// list of suggestions under the field. No window, registry or file access here: the exe gives programs and directory
// listings in (unit-tested in tests/unit.cpp).
#include <algorithm>
#include <cwctype>
#include <functional>
#include <string>
#include <vector>

namespace runcmd {
inline std::wstring trim(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && iswspace(s[a])) ++a;
    while (b > a && iswspace(s[b - 1])) --b;
    return s.substr(a, b - a);
}
inline std::wstring lower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), towlower);
    return s;
}
inline bool startsWith(const std::wstring& text, const std::wstring& prefix) {
    return text.size() >= prefix.size() && lower(text.substr(0, prefix.size())) == lower(prefix);
}
inline bool contains(const std::wstring& text, const std::wstring& part) { return lower(text).find(lower(part)) != std::wstring::npos; }
// "brave://settings", "ms-settings:", "https://x": a scheme of two or more characters ("C:" is a drive).
inline bool isUrl(const std::wstring& t) {
    size_t i = 0;
    while (i < t.size() && (iswalnum(t[i]) || t[i] == L'+' || t[i] == L'-' || t[i] == L'.')) ++i;
    return i >= 2 && i < t.size() && t[i] == L':' && iswalpha(t[0]);
}
inline bool looksLikePath(const std::wstring& t) {
    if (t.empty() || isUrl(t)) return false;
    return t.find_first_of(L"\\/") != std::wstring::npos || (t.size() >= 2 && t[1] == L':' && iswalpha(t[0])) || t[0] == L'%';
}
struct Parsed {
    std::wstring file, args;
};
// The program part and the arguments of a typed line: a quoted first part may hold spaces ("C:\Program Files\x.exe" -v).
// A line whose whole text is a path with spaces is for the caller to recognise (it knows the file system).
inline Parsed split(const std::wstring& line) {
    auto text = trim(line);
    Parsed p;
    if (text.empty()) return p;
    if (text[0] == L'"') {
        auto end = text.find(L'"', 1);
        if (end == std::wstring::npos) {
            p.file = text.substr(1);
        } else {
            p.file = text.substr(1, end - 1);
            p.args = trim(text.substr(end + 1));
        }
        return p;
    }
    auto space = text.find_first_of(L" \t");
    p.file = text.substr(0, space);
    if (space != std::wstring::npos) p.args = trim(text.substr(space));
    return p;
}
// ---- History: one command per line, newest first ------------------------------------------------------------------------
inline std::vector<std::wstring> parseHistory(const std::wstring& text) {
    std::vector<std::wstring> list;
    size_t at = 0;
    while (at <= text.size()) {
        auto end = text.find(L'\n', at);
        auto line = trim(text.substr(at, end == std::wstring::npos ? end : end - at));
        if (!line.empty() && std::find_if(list.begin(), list.end(), [&](auto& e) { return lower(e) == lower(line); }) == list.end())
            list.push_back(line);
        if (end == std::wstring::npos) break;
        at = end + 1;
    }
    return list;
}
inline std::wstring formatHistory(const std::vector<std::wstring>& list) {
    std::wstring text;
    for (auto& line : list) text += line + L"\n";
    return text;
}
constexpr size_t HistoryLimit = 30;
inline void remember(std::vector<std::wstring>& list, const std::wstring& command) {
    auto line = trim(command);
    if (line.empty()) return;
    list.erase(std::remove_if(list.begin(), list.end(), [&](auto& e) { return lower(e) == lower(line); }), list.end());
    list.insert(list.begin(), line);
    if (list.size() > HistoryLimit) list.resize(HistoryLimit);
}
inline void forget(std::vector<std::wstring>& list, const std::wstring& command) {
    list.erase(std::remove_if(list.begin(), list.end(), [&](auto& e) { return lower(e) == lower(trim(command)); }), list.end());
}
// ---- Suggestions --------------------------------------------------------------------------------------------------------
enum class Kind { History, Program, Folder, File, Url };
struct Item {
    Kind kind = Kind::History;
    std::wstring run;    // what Enter starts
    std::wstring fill;   // what Tab puts into the field
    std::wstring title, detail;
};
struct Program {
    std::wstring name, dir; // "brave.exe", "C:\Program Files\BraveSoftware\..."
    int rank = 0;           // 0 registered application (App Paths), 1 Windows' own folders, 2 any other folder of PATH
};
struct Entry {
    std::wstring name;
    bool dir = false;
};
inline std::wstring stem(const std::wstring& name) {
    auto dot = name.find_last_of(L'.');
    return dot == std::wstring::npos || dot == 0 ? name : name.substr(0, dot);
}
constexpr size_t SuggestLimit = 6;
// `listDir` lists a directory by the text the user typed ("C:\Users\", "%APPDATA%\"; empty = the current directory).
inline std::vector<Item> suggest(const std::wstring& typed, const std::vector<std::wstring>& history, const std::vector<Program>& programs,
                                 const std::function<std::vector<Entry>(const std::wstring&)>& listDir, size_t limit = SuggestLimit) {
    std::vector<Item> out;
    auto add = [&](Item item) {
        if (out.size() >= limit) return;
        auto key = lower(item.run);
        if (std::any_of(out.begin(), out.end(), [&](const Item& e) { return lower(e.run) == key; })) return;
        out.push_back(std::move(item));
    };
    auto historyItem = [](const std::wstring& line) {
        Item item;
        item.kind = isUrl(line) ? Kind::Url : Kind::History;
        item.run = item.fill = item.title = line;
        return item;
    };
    auto t = trim(typed);
    if (t.empty()) {
        for (auto& line : history) add(historyItem(line));
        return out;
    }
    if (looksLikePath(t)) {
        auto cut = t.find_last_of(L"\\/");
        std::wstring dir = cut == std::wstring::npos ? L"" : t.substr(0, cut + 1), prefix = cut == std::wstring::npos ? t : t.substr(cut + 1);
        if (listDir && (cut != std::wstring::npos)) {
            auto entries = listDir(dir);
            std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
                return a.dir != b.dir ? a.dir : lower(a.name) < lower(b.name);
            });
            for (auto& e : entries) {
                if (!prefix.empty() && !startsWith(e.name, prefix)) continue;
                Item item;
                item.kind = e.dir ? Kind::Folder : Kind::File;
                item.run = item.fill = dir + e.name + (e.dir ? L"\\" : L"");
                item.title = e.name + (e.dir ? L"\\" : L"");
                item.detail = dir;
                add(std::move(item));
            }
        }
        for (auto& line : history)
            if (startsWith(line, t)) add(historyItem(line));
        return out;
    }
    std::vector<const Program*> prefixHits, partHits;
    for (auto& p : programs) {
        if (startsWith(p.name, t) || startsWith(stem(p.name), t)) prefixHits.push_back(&p);
        else if (contains(p.name, t)) partHits.push_back(&p);
    }
    auto order = [](const Program* a, const Program* b) {
        if (a->rank != b->rank) return a->rank < b->rank;
        return a->name.size() != b->name.size() ? a->name.size() < b->name.size() : lower(a->name) < lower(b->name);
    };
    std::sort(prefixHits.begin(), prefixHits.end(), order);
    std::sort(partHits.begin(), partHits.end(), order);
    auto programItem = [](const Program& p) {
        Item item;
        item.kind = Kind::Program;
        item.run = item.fill = item.title = p.name;
        item.detail = p.dir;
        return item;
    };
    // Registered applications and Windows' own tools first, then what the user ran before, then the rest of PATH (a Git
    // install alone brings hundreds of tools that start with any two letters).
    size_t programRows = 0;
    while (programRows < prefixHits.size() && prefixHits[programRows]->rank <= 1) ++programRows;
    programRows = std::min<size_t>(programRows, limit > 2 ? limit - 2 : 1);
    for (size_t i = 0; i < programRows; ++i) add(programItem(*prefixHits[i]));
    for (auto& line : history)
        if (startsWith(line, t)) add(historyItem(line));
    for (auto& line : history)
        if (contains(line, t)) add(historyItem(line));
    for (size_t i = programRows; i < prefixHits.size(); ++i) add(programItem(*prefixHits[i]));
    for (auto* p : partHits) add(programItem(*p));
    return out;
}
} // namespace runcmd
