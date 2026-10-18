#pragma once
// In-memory file name index used by AetherUIIndex.exe: a flat table of entries (name, parent, flags) over one string
// pool, searched with plain case-insensitive substring tests like Everything does. No Win32 calls here, so the whole
// thing is unit-tested. Not thread safe: the owner locks.
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <queue>
#include <string>
#include <vector>
namespace fileindex {
constexpr uint32_t None = 0xFFFFFFFFu;
constexpr uint16_t Dir = 1, Deleted = 2, Root = 4;
// One folding rule for names and queries: simple lower case, and "ё" is "е" (Russian users type either).
inline wchar_t fold(wchar_t c) {
    if (c < 128) return (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c;
    if (c == 0x0451 || c == 0x0401) return 0x0435;
    if (c >= 0x0410 && c <= 0x042F) return (wchar_t)(c + 32); // Cyrillic capitals
    if (c >= 0x00C0 && c <= 0x00DE && c != 0x00D7) return (wchar_t)(c + 32);
    if (c >= 0x0391 && c <= 0x03A9) return (wchar_t)(c + 32);
    return c;
}
inline std::wstring foldText(const std::wstring& text) {
    std::wstring result = text;
    for (auto& c : result) c = fold(c);
    return result;
}
struct Hit {
    uint32_t id = 0;
    int score = 0;
};
class Index {
  public:
    struct Entry {
        uint32_t name = 0, parent = None;
        uint16_t length = 0, flags = 0;
    };
    size_t size() const { return entries_.size() - removed_; }
    size_t slots() const { return entries_.size(); }
    uint32_t add(uint32_t parent, const std::wstring& name, bool directory, bool root = false) {
        Entry e;
        e.name = (uint32_t)pool_.size();
        e.length = (uint16_t)std::min<size_t>(name.size(), 0xFFFF);
        e.parent = parent;
        e.flags = (uint16_t)((directory ? Dir : 0) | (root ? Root : 0));
        pool_.append(name, 0, e.length);
        entries_.push_back(e);
        return (uint32_t)entries_.size() - 1;
    }
    void remove(uint32_t id) {
        if (id < entries_.size() && !(entries_[id].flags & Deleted)) {
            entries_[id].flags |= Deleted;
            ++removed_;
        }
    }
    // A rename or move: the new name is appended, the old characters stay in the pool until the next full rebuild.
    void rename(uint32_t id, uint32_t parent, const std::wstring& name) {
        if (id >= entries_.size()) return;
        auto& e = entries_[id];
        if (e.flags & Deleted) {
            e.flags &= (uint16_t)~Deleted;
            --removed_;
        }
        e.name = (uint32_t)pool_.size();
        e.length = (uint16_t)std::min<size_t>(name.size(), 0xFFFF);
        e.parent = parent;
        pool_.append(name, 0, e.length);
    }
    void clear() {
        entries_.clear();
        pool_.clear();
        removed_ = 0;
    }
    void reserve(size_t entries, size_t characters) {
        entries_.reserve(entries);
        pool_.reserve(characters);
    }
    bool valid(uint32_t id) const { return id < entries_.size() && !(entries_[id].flags & Deleted); }
    bool directory(uint32_t id) const { return id < entries_.size() && (entries_[id].flags & Dir); }
    uint32_t parent(uint32_t id) const { return id < entries_.size() ? entries_[id].parent : None; }
    std::wstring name(uint32_t id) const {
        if (id >= entries_.size()) return {};
        auto& e = entries_[id];
        return pool_.substr(e.name, e.length);
    }
    // Full path; an entry whose chain is cut (parent deleted or looping) yields an empty string.
    std::wstring path(uint32_t id) const {
        std::vector<uint32_t> chain;
        for (uint32_t at = id; at != None; at = entries_[at].parent) {
            if (at >= entries_.size() || (entries_[at].flags & Deleted) || chain.size() > 512) return {};
            chain.push_back(at);
        }
        std::wstring result;
        for (size_t i = chain.size(); i-- > 0;) {
            auto part = name(chain[i]);
            if (!result.empty() && result.back() != L'\\') result += L'\\';
            result += part;
        }
        return result;
    }
    // All words must occur in the name (a word with a backslash is tested against the path instead).
    // Ranking: exact name, name prefix, word start, any substring; shorter names and folders first on a tie.
    std::vector<Hit> search(const std::wstring& query, size_t limit) const {
        std::vector<std::wstring> words, pathWords;
        size_t at = 0;
        while (at < query.size()) {
            auto end = query.find(L' ', at);
            if (end == std::wstring::npos) end = query.size();
            if (end > at) {
                auto word = foldText(query.substr(at, end - at));
                (word.find(L'\\') != std::wstring::npos || word.find(L'/') != std::wstring::npos ? pathWords : words)
                    .push_back(word);
            }
            at = end + 1;
        }
        for (auto& w : pathWords)
            for (auto& c : w)
                if (c == L'/') c = L'\\';
        if ((words.empty() && pathWords.empty()) || limit == 0) return {};
        auto worse = [](const Hit& a, const Hit& b) { return a.score > b.score; };
        std::priority_queue<Hit, std::vector<Hit>, decltype(worse)> best(worse);
        for (uint32_t id = 0; id < entries_.size(); ++id) {
            auto& e = entries_[id];
            if (e.flags & (Deleted | Root)) continue;
            const wchar_t* text = pool_.data() + e.name;
            int score = 0;
            bool all = true;
            for (size_t w = 0; w < words.size() && all; ++w) {
                int s = locate(text, e.length, words[w], w == 0);
                if (s < 0) all = false;
                else if (w == 0) score = s;
            }
            if (!all) continue;
            if (!pathWords.empty()) {
                auto folded = foldText(path(id));
                for (auto& w : pathWords)
                    if (folded.find(w) == std::wstring::npos) {
                        all = false;
                        break;
                    }
                if (!all) continue;
                if (words.empty()) score = 100;
            }
            score = score * 4 - std::min<int>(e.length, 200) + ((e.flags & Dir) ? 6 : 0);
            if (best.size() < limit)
                best.push({id, score});
            else if (score > best.top().score) {
                best.pop();
                best.push({id, score});
            }
        }
        std::vector<Hit> hits;
        while (!best.empty()) {
            hits.push_back(best.top());
            best.pop();
        }
        std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.score != b.score ? a.score > b.score : a.id < b.id; });
        return hits;
    }

  private:
    // Score of `word` inside the name (-1: absent). Only the first word is ranked by position.
    static int locate(const wchar_t* text, size_t length, const std::wstring& word, bool ranked) {
        size_t n = word.size();
        if (n > length) return -1;
        wchar_t first = word[0];
        int best = -1;
        for (size_t i = 0; i + n <= length; ++i) {
            if (fold(text[i]) != first) continue;
            size_t k = 1;
            while (k < n && fold(text[i + k]) == word[k]) ++k;
            if (k < n) continue;
            if (!ranked) return 0;
            int s = n == length ? 400 : i == 0 ? 300 : isBoundary(text[i - 1]) ? 200 : 100;
            if (s > best) best = s;
            if (best >= 300) break;
        }
        return best;
    }
    static bool isBoundary(wchar_t c) {
        return c == L' ' || c == L'-' || c == L'_' || c == L'.' || c == L'(' || c == L'[' || c == L'+';
    }
    std::vector<Entry> entries_;
    std::wstring pool_;
    size_t removed_ = 0;
};
// Wire format between AetherUIIndex.exe and the launcher (one pipe message each way, UTF-16):
//   request : "Q\t<limit>\t<query>"  (also "S" for the status only)
//   response: "R\t<state>\t<count>\n" then one "D\t<path>" or "F\t<path>" line per hit; state: 0 off, 1 building, 2 ready
struct Reply {
    int state = 0;
    unsigned long count = 0;
    std::vector<std::pair<bool, std::wstring>> hits; // directory?, path
};
inline std::wstring encodeRequest(const std::wstring& query, int limit) {
    std::wstring clean = query;
    for (auto& c : clean)
        if (c == L'\t' || c == L'\n' || c == L'\r') c = L' ';
    return L"Q\t" + std::to_wstring(limit) + L"\t" + clean;
}
inline bool decodeRequest(const std::wstring& text, std::wstring& query, int& limit) {
    if (text == L"S") {
        query.clear();
        limit = 0;
        return true;
    }
    if (text.size() < 4 || text[0] != L'Q' || text[1] != L'\t') return false;
    auto tab = text.find(L'\t', 2);
    if (tab == std::wstring::npos) return false;
    limit = std::clamp(_wtoi(text.substr(2, tab - 2).c_str()), 0, 500);
    query = text.substr(tab + 1);
    return true;
}
inline std::wstring encodeReply(int state, size_t count, const std::vector<std::pair<bool, std::wstring>>& hits) {
    std::wstring text = L"R\t" + std::to_wstring(state) + L"\t" + std::to_wstring(count) + L"\n";
    for (auto& h : hits) {
        text += h.first ? L"D\t" : L"F\t";
        text += h.second;
        text += L'\n';
    }
    return text;
}
inline bool decodeReply(const std::wstring& text, Reply& reply) {
    reply = {};
    if (text.size() < 5 || text[0] != L'R' || text[1] != L'\t') return false;
    size_t at = text.find(L'\n');
    if (at == std::wstring::npos) return false;
    auto header = text.substr(2, at - 2);
    auto tab = header.find(L'\t');
    if (tab == std::wstring::npos) return false;
    reply.state = _wtoi(header.substr(0, tab).c_str());
    reply.count = (unsigned long)_wtoi64(header.substr(tab + 1).c_str());
    for (++at; at < text.size();) {
        auto end = text.find(L'\n', at);
        if (end == std::wstring::npos) end = text.size();
        if (end - at > 2 && text[at + 1] == L'\t' && (text[at] == L'D' || text[at] == L'F'))
            reply.hits.push_back({text[at] == L'D', text.substr(at + 2, end - at - 2)});
        at = end + 1;
    }
    return true;
}
} // namespace fileindex
