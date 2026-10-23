#pragma once
// Batch rename of Shellarchy Actions: the new name of every file from a template and an optional regular expression, checked before
// anything is touched. Pure logic (the caller says which files exist); unit-tested in tests/actions_tests.hpp.
//   template: {name} = the old name without extension, {n} = the counter, {n:3} = the counter padded to 3 digits. The extension is kept.
//   find / replace: an ECMAScript regular expression applied to the old name first ("$1" works in the replacement).
#include <regex>
#include "actions_model.hpp"
namespace actions {
struct RenameSpec {
    std::wstring tmpl = L"{name}", find, replace;
    int start = 1;
};
enum class RenameStatus { Ok, Same, Empty, Invalid, Duplicate, Exists, BadPattern };
struct RenameEntry {
    std::wstring from, to; // full paths
    RenameStatus status = RenameStatus::Ok;
};
inline bool renameError(RenameStatus s) { return s != RenameStatus::Ok && s != RenameStatus::Same; }
// "photo_{n:3}" with n = 7 -> "photo_007". An unknown or unclosed brace stays as typed.
inline std::wstring applyTemplate(const std::wstring& tmpl, const std::wstring& stem, int n) {
    std::wstring out;
    for (size_t i = 0; i < tmpl.size();) {
        auto close = tmpl[i] == L'{' ? tmpl.find(L'}', i) : std::wstring::npos;
        std::wstring token = close == std::wstring::npos ? L"" : tmpl.substr(i + 1, close - i - 1);
        if (token == L"name") out += stem;
        else if (token == L"n" || (token.rfind(L"n:", 0) == 0 && token.size() > 2 && token.size() <= 4 && token.find_first_not_of(L"0123456789", 2) == std::wstring::npos)) {
            size_t width = token == L"n" ? 0 : (size_t)std::min(9, _wtoi(token.c_str() + 2));
            auto digits = std::to_wstring(n);
            out += std::wstring(width > digits.size() ? width - digits.size() : 0, L'0') + digits;
        } else {
            out += tmpl[i++];
            continue;
        }
        i = close + 1;
    }
    return out;
}
// A name Windows accepts for a file: no \ / : * ? " < > | or control characters, no trailing dot or space, not a device name, at most 255.
inline bool validFileName(const std::wstring& name) {
    if (name.empty() || name.size() > 255 || name.back() == L'.' || name.back() == L' ') return false;
    for (auto c : name)
        if (c < 32 || wcschr(L"\\/:*?\"<>|", c)) return false;
    auto stem = lowerAscii(stemOf(name));
    while (!stem.empty() && stem.back() == L' ') stem.pop_back();
    if (stem == L"con" || stem == L"prn" || stem == L"aux" || stem == L"nul") return false;
    return !((stem.rfind(L"com", 0) == 0 || stem.rfind(L"lpt", 0) == 0) && stem.size() == 4 && stem[3] >= L'1' && stem[3] <= L'9');
}
inline std::wstring parentOf(const std::wstring& path) {
    auto at = path.find_last_of(L"\\/");
    return at == std::wstring::npos ? std::wstring() : path.substr(0, at + 1);
}
// The plan for the whole selection, in the given order (the counter follows it). `exists(fullPath)` tells whether a file is on disk.
inline std::vector<RenameEntry> planRename(const std::vector<std::wstring>& paths, const RenameSpec& spec, const std::function<bool(const std::wstring&)>& exists) {
    std::vector<RenameEntry> plan;
    bool badPattern = false;
    std::wregex pattern;
    if (!spec.find.empty()) try {
            pattern = std::wregex(spec.find, std::regex::ECMAScript);
        } catch (const std::regex_error&) { badPattern = true; }
    int n = spec.start;
    for (const auto& path : paths) {
        RenameEntry e;
        e.from = path;
        auto leaf = leafOf(path);
        auto stem = stemOf(leaf);
        auto realExt = leaf.substr(stem.size()); // keeps the original case of the extension
        if (badPattern) e.status = RenameStatus::BadPattern;
        else {
            if (!spec.find.empty()) try {
                    stem = std::regex_replace(stem, pattern, spec.replace);
                } catch (const std::regex_error&) { e.status = RenameStatus::BadPattern; }
            auto name = applyTemplate(spec.tmpl, stem, n++) + realExt;
            e.to = parentOf(path) + name;
            if (e.status == RenameStatus::Ok) e.status = stemOf(name).empty() ? RenameStatus::Empty : !validFileName(name) ? RenameStatus::Invalid : name == leaf ? RenameStatus::Same : RenameStatus::Ok;
        }
        plan.push_back(std::move(e));
    }
    // two files to one name; a name taken by a file that is not itself being renamed away
    std::vector<std::wstring> sources;
    for (const auto& e : plan) sources.push_back(lowerAscii(e.from));
    std::vector<std::wstring> seen;
    for (auto& e : plan) {
        if (e.status != RenameStatus::Ok && e.status != RenameStatus::Same) continue;
        auto key = lowerAscii(e.to);
        if (std::find(seen.begin(), seen.end(), key) != seen.end()) e.status = RenameStatus::Duplicate;
        else seen.push_back(key);
        if (e.status == RenameStatus::Ok && key != lowerAscii(e.from) && exists(e.to) &&
            std::none_of(plan.begin(), plan.end(), [&](const RenameEntry& o) { return lowerAscii(o.from) == key && o.status == RenameStatus::Ok && lowerAscii(o.to) != key; }))
            e.status = RenameStatus::Exists;
    }
    return plan;
}
inline bool renameStartable(const std::vector<RenameEntry>& plan) {
    bool any = false;
    for (const auto& e : plan) {
        if (renameError(e.status)) return false;
        any = any || e.status == RenameStatus::Ok;
    }
    return any;
}
} // namespace actions
