#pragma once
// In-memory file name index used by NotNowIndex.exe: a flat table of entries (name, parent, flags) over one string
// pool, searched with plain case-insensitive substring tests like Everything does. No Win32 calls here, so the whole
// thing is unit-tested. Not thread safe: the owner locks.
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cwchar>
#include <queue>
#include <unordered_map>
#include <string>
#include <vector>
namespace fileindex {
constexpr uint32_t None = 0xFFFFFFFFu;
constexpr uint16_t Dir = 1, Deleted = 2, Root = 4, Wide = 8; // Wide: the name has characters above 0xFF and lives in the wide pool
// One folding rule for names and queries: simple lower case, and "ё" is "е" (Russian users type either).
inline wchar_t fold(wchar_t c) {
    if (c < 128) return (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c;
    if (c == 0x0451 || c == 0x0401) return 0x0435;
    if (c >= 0x0410 && c <= 0x042F) return (wchar_t)(c + 32); // Cyrillic capitals
    if (c >= 0x00C0 && c <= 0x00DE && c != 0x00D7) return (wchar_t)(c + 32);
    if (c >= 0x0391 && c <= 0x03A9) return (wchar_t)(c + 32);
    if (c < 0x0100) return c;
    // Latin Extended-A (Polish, Czech, Turkish, Hungarian, Romanian...): upper and lower case alternate; a few break the pattern.
    if (c <= 0x017F) {
        if (c == 0x0130) return L'i'; // Turkish dotted capital I
        if (c == 0x0178) return 0x00FF;
        if (c == 0x0131 || c == 0x0138 || c == 0x0149 || c == 0x017F) return c;
        bool oddIsUpper = (c >= 0x0139 && c <= 0x0148) || (c >= 0x0179 && c <= 0x017E);
        return (wchar_t)((c & 1) == (oddIsUpper ? 1 : 0) ? c + 1 : c);
    }
    if (c == 0x01A0 || c == 0x01AF || c == 0x0218 || c == 0x021A) return (wchar_t)(c + 1); // Vietnamese Ơ Ư, Romanian Ș Ț
    if (c >= 0x0400 && c <= 0x040F) return (wchar_t)(c + 80); // Ukrainian, Serbian, Belarusian capitals (Ё is handled above)
    if (c >= 0x0490 && c <= 0x04BF) return (wchar_t)(c | 1); // Ґ and the rest of the extended Cyrillic pairs
    if (c >= 0x1EA0 && c <= 0x1EF9) return (wchar_t)(c | 1); // Vietnamese stacked marks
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
        e.length = (uint16_t)std::min<size_t>(name.size(), 0xFFFF);
        e.parent = parent;
        e.flags = (uint16_t)((directory ? Dir : 0) | (root ? Root : 0));
        store(e, name);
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
        e.length = (uint16_t)std::min<size_t>(name.size(), 0xFFFF);
        e.parent = parent;
        store(e, name);
    }
    void clear() {
        entries_.clear();
        std::string().swap(narrow_);
        std::wstring().swap(wide_);
        removed_ = 0;
    }
    void reserve(size_t entries, size_t characters) {
        entries_.reserve(entries);
        narrow_.reserve(characters);
    }
    bool valid(uint32_t id) const { return id < entries_.size() && !(entries_[id].flags & Deleted); }
    bool directory(uint32_t id) const { return id < entries_.size() && (entries_[id].flags & Dir); }
    uint32_t parent(uint32_t id) const { return id < entries_.size() ? entries_[id].parent : None; }
    std::wstring name(uint32_t id) const {
        if (id >= entries_.size()) return {};
        auto& e = entries_[id];
        if (e.flags & Wide) return wide_.substr(e.name, e.length);
        std::wstring text(e.length, L'\0');
        for (size_t i = 0; i < e.length; ++i) text[i] = (unsigned char)narrow_[e.name + i];
        return text;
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
            const bool wide = (e.flags & Wide) != 0;
            const wchar_t* wideText = wide ? wide_.data() + e.name : nullptr;
            const unsigned char* narrowText = wide ? nullptr : (const unsigned char*)narrow_.data() + e.name;
            int score = 0;
            bool all = true;
            for (size_t w = 0; w < words.size() && all; ++w) {
                int s = wide ? locate(wideText, e.length, words[w], w == 0) : locate(narrowText, e.length, words[w], w == 0);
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
    template <class Char>
    static int locate(const Char* text, size_t length, const std::wstring& word, bool ranked) {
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
    // A name is kept in one byte per character when none is above 0xFF (English and European names: most of a disk), else in two: the pool of
    // names was most of the memory of the index helper (66 MB for 1.2 million entries as wide characters).
    void store(Entry& e, const std::wstring& name) {
        bool narrow = true;
        for (size_t i = 0; i < e.length && narrow; ++i) narrow = name[i] <= 0xFF;
        if (narrow) {
            e.name = (uint32_t)narrow_.size();
            for (size_t i = 0; i < e.length; ++i) narrow_.push_back((char)name[i]);
            e.flags = (uint16_t)(e.flags & ~Wide);
        } else {
            e.name = (uint32_t)wide_.size();
            wide_.append(name, 0, e.length);
            e.flags = (uint16_t)(e.flags | Wide);
        }
    }
    std::string narrow_;
    std::wstring wide_;
    size_t removed_ = 0;
};
// How much a path deserves to be listed before another one with the same name match: the user's own folders and
// recently changed files first, system and tool folders last. `profile` is the folded user profile with a trailing
// backslash; `ageDays` the time since the last write (negative: unknown).
inline int pathBoost(const std::wstring& path, const std::wstring& profile, double ageDays) {
    auto folded = foldText(path);
    int boost = 0;
    if (!profile.empty() && folded.compare(0, profile.size(), profile) == 0) {
        boost += 300;
        auto rest = folded.substr(profile.size());
        if (rest.compare(0, 8, L"appdata\\") == 0) boost -= 700;
        else
            for (auto known : {L"desktop\\", L"documents\\", L"downloads\\", L"pictures\\", L"music\\", L"videos\\", L"onedrive\\"})
                if (rest.compare(0, wcslen(known), known) == 0) {
                    boost += 120;
                    break;
                }
    }
    for (auto noisy : {L"\\windows\\", L"\\program files\\", L"\\program files (x86)\\", L"\\programdata\\", L"\\$recycle.bin\\",
                       L"\\node_modules\\", L"\\.git\\", L"\\site-packages\\", L"\\winsxs\\"})
        if (folded.find(noisy) != std::wstring::npos) {
            boost -= 500;
            break;
        }
    if (folded.find(L"\\.") != std::wstring::npos) boost -= 300; // dot folders are tool caches and settings
    int depth = (int)std::count(folded.begin(), folded.end(), L'\\');
    boost -= std::max(0, depth - 4) * 20;
    if (ageDays >= 0) boost += ageDays < 1 ? 300 : ageDays < 7 ? 220 : ageDays < 30 ? 140 : ageDays < 180 ? 60 : 0;
    return boost;
}
// ---- Raw NTFS master file table records (FSCTL_ENUM_USN_DATA) turned into index entries --------------------------------
struct MftRecord {
    uint64_t frn = 0, parent = 0; // file reference numbers; only the low 48 bits identify a file (the rest is a sequence)
    std::wstring name;
    bool directory = false;
};
constexpr uint64_t FrnMask = 0x0000FFFFFFFFFFFFull;
// Adds a volume. A record joins the index when its whole chain of parents is known and none of them is excluded (by
// name, or a `$` entry in the root such as $Extend); children listed before their parents are fine. Returns the count.
template <class Excluded>
size_t addMftVolume(Index& index, const std::wstring& root, uint64_t rootFrn, const std::vector<MftRecord>& records, Excluded excluded) {
    const size_t none = (size_t)-1;
    auto rootId = index.add(None, root, true, true);
    std::unordered_map<uint64_t, size_t> byFrn;
    byFrn.reserve(records.size());
    for (size_t i = 0; i < records.size(); ++i) byFrn[records[i].frn & FrnMask] = i;
    std::vector<size_t> parentOf(records.size(), none);
    std::vector<char> orphan(records.size(), 0), bad(records.size(), 0), state(records.size(), 0);
    for (size_t i = 0; i < records.size(); ++i) {
        auto key = records[i].parent & FrnMask;
        bool atRoot = key == (rootFrn & FrnMask);
        if (!atRoot) {
            auto found = byFrn.find(key);
            if (found == byFrn.end()) orphan[i] = 1;
            else parentOf[i] = found->second;
        }
        bad[i] = records[i].directory && (excluded(records[i].name) || (atRoot && !records[i].name.empty() && records[i].name[0] == L'$'));
        if (!records[i].directory && atRoot && !records[i].name.empty() && records[i].name[0] == L'$') bad[i] = 1;
    }
    for (size_t i = 0; i < records.size(); ++i) {
        if (state[i]) continue;
        std::vector<size_t> chain;
        char result = 1;
        for (size_t j = i;;) {
            if (state[j]) {
                result = state[j];
                break;
            }
            chain.push_back(j);
            if (orphan[j] || bad[j] || chain.size() > 1024) {
                result = 2;
                break;
            }
            if (parentOf[j] == none) break;
            j = parentOf[j];
        }
        for (auto c : chain) state[c] = result;
    }
    std::vector<uint32_t> idOf(records.size(), None);
    size_t added = 0;
    // Parents may come later in the list: ids are assigned in list order first, so every parent id is known.
    uint32_t next = (uint32_t)index.slots();
    for (size_t i = 0; i < records.size(); ++i)
        if (state[i] == 1) idOf[i] = next++;
    for (size_t i = 0; i < records.size(); ++i) {
        if (state[i] != 1) continue;
        index.add(parentOf[i] == none ? rootId : idOf[parentOf[i]], records[i].name, records[i].directory);
        ++added;
    }
    return added;
}
// Wire format between NotNowIndex.exe and the launcher (one pipe message each way, UTF-16):
//   request : "Q\t<limit>\t<query>" names, "C\t<limit>\t<query>" file contents, "S" status only, "X" end the helper
//   response: "R\t<state>\t<count>\n" then one "D\t<path>[\t<detail>]" or "F\t<path>[\t<detail>]" line per hit
//   state: 0 off, 1 building, 2 ready
struct Found {
    bool directory = false;
    std::wstring path, detail; // detail: the matching line of a content search
};
struct Reply {
    int state = 0;
    unsigned long count = 0;
    std::vector<Found> hits;
};
inline std::wstring encodeRequest(const std::wstring& query, int limit, bool content = false) {
    std::wstring clean = query;
    for (auto& c : clean)
        if (c == L'\t' || c == L'\n' || c == L'\r') c = L' ';
    return std::wstring(content ? L"C\t" : L"Q\t") + std::to_wstring(limit) + L"\t" + clean;
}
inline bool decodeRequest(const std::wstring& text, std::wstring& query, int& limit, bool* content = nullptr) {
    if (content) *content = false;
    if (text == L"S") {
        query.clear();
        limit = 0;
        return true;
    }
    if (text.size() < 4 || (text[0] != L'Q' && text[0] != L'C') || text[1] != L'\t') return false;
    if (content) *content = text[0] == L'C';
    auto tab = text.find(L'\t', 2);
    if (tab == std::wstring::npos) return false;
    limit = std::clamp(_wtoi(text.substr(2, tab - 2).c_str()), 0, 500);
    query = text.substr(tab + 1);
    return true;
}
inline std::wstring encodeReply(int state, size_t count, const std::vector<Found>& hits) {
    std::wstring text = L"R\t" + std::to_wstring(state) + L"\t" + std::to_wstring(count) + L"\n";
    for (auto& h : hits) {
        text += h.directory ? L"D\t" : L"F\t";
        text += h.path;
        if (!h.detail.empty()) {
            text += L'\t';
            for (auto c : h.detail) text += (c == L'\t' || c == L'\n' || c == L'\r') ? L' ' : c;
        }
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
        if (end - at > 2 && text[at + 1] == L'\t' && (text[at] == L'D' || text[at] == L'F')) {
            auto body = text.substr(at + 2, end - at - 2);
            Found found;
            found.directory = text[at] == L'D';
            auto split = body.find(L'\t');
            found.path = body.substr(0, split);
            if (split != std::wstring::npos) found.detail = body.substr(split + 1);
            reply.hits.push_back(std::move(found));
        }
        at = end + 1;
    }
    return true;
}
// Which entry is the folder at a path (for the change watchers: a new file arrives with the path of its folder). It used to be a map from the
// folded full path (a string per folder: about 300 bytes each, tens of megabytes for a disk); now a 64-bit hash of that path -> entry, 40 bytes at
// most, and the answer is checked against the index itself (the folded path of the entry must equal the one asked for), so a hash that
// collides, or a folder that was renamed since, answers "not found" instead of the wrong folder.
class DirTable {
  public:
    static uint64_t hashOf(const std::wstring& foldedPath) {
        uint64_t h = 0xcbf29ce484222325ULL;
        size_t length = foldedPath.size();
        if (length > 3 && foldedPath[length - 1] == L'\\') --length; // a trailing backslash is not part of the folder name (only the root keeps it)
        for (size_t i = 0; i < length; ++i) {
            wchar_t c = foldedPath[i];
            h ^= (uint16_t)c;
            h *= 0x100000001b3ULL;
        }
        return h;
    }
    void set(const std::wstring& foldedPath, uint32_t id) { table_[hashOf(foldedPath)] = id; }
    bool find(const Index& index, const std::wstring& foldedPath, uint32_t& id) const {
        auto it = table_.find(hashOf(foldedPath));
        if (it == table_.end() || !index.valid(it->second)) return false;
        auto actual = foldText(index.path(it->second));
        auto wanted = foldedPath;
        auto trim = [](std::wstring& p) {
            while (p.size() > 3 && p.back() == L'\\') p.pop_back(); // "c:\sub\" and "c:\sub" are one folder; "c:\" stays
        };
        trim(actual);
        trim(wanted);
        if (actual != wanted) return false;
        id = it->second;
        return true;
    }
    size_t size() const { return table_.size(); }
    void clear() { std::unordered_map<uint64_t, uint32_t>().swap(table_); }
    void swap(DirTable& other) { table_.swap(other.table_); }

  private:
    std::unordered_map<uint64_t, uint32_t> table_;
};
} // namespace fileindex
