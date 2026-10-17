#pragma once
#include "common.hpp"
namespace history {
struct Record {
    std::wstring target;
    unsigned uses = 0;
    ULONGLONG last = 0;
};
inline std::vector<Record> load(const std::wstring& path) {
    std::vector<Record> records;
    int count = number(path.c_str(), L"history", L"count", 0, 0, 50);
    for (int i = 0; i < count; ++i) {
        auto section = L"entry:" + std::to_wstring(i);
        auto target = ini(path.c_str(), section.c_str(), L"target");
        if (target.empty()) continue;
        auto last = ini(path.c_str(), section.c_str(), L"last", L"0");
        records.push_back({target, (unsigned)number(path.c_str(), section.c_str(), L"uses", 0, 0, 999999),
                           _wcstoui64(last.c_str(), nullptr, 10)});
    }
    return records;
}
inline void record(std::vector<Record>& entries, const std::wstring& target) {
    if (target.empty() || target.find_first_of(L"\r\n") != std::wstring::npos) return;
    FILETIME time;
    GetSystemTimePreciseAsFileTime(&time);
    ULONGLONG now = ((ULONGLONG)time.dwHighDateTime << 32) | time.dwLowDateTime;
    auto found = std::find_if(entries.begin(), entries.end(), [&](auto& e) { return e.target == target; });
    if (found == entries.end())
        entries.push_back({target, 1, now});
    else {
        found->uses = std::min(found->uses + 1, 999999u);
        found->last = now;
    }
    std::stable_sort(entries.begin(), entries.end(), [](auto& a, auto& b) { return a.last > b.last; });
    if (entries.size() > 50) entries.resize(50);
}
inline bool save(const std::wstring& path, const std::vector<Record>& entries) {
    auto temp = path + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    auto file = _wfopen(temp.c_str(), L"wb");
    if (!file) return false;
    std::wstring text = L"\xFEFF[history]\r\ncount=" + std::to_wstring(entries.size()) + L"\r\n";
    for (size_t i = 0; i < entries.size(); ++i) {
        auto& e = entries[i];
        text += L"[entry:" + std::to_wstring(i) + L"]\r\ntarget=" + e.target + L"\r\nuses=" + std::to_wstring(e.uses) +
                L"\r\nlast=" + std::to_wstring(e.last) + L"\r\n";
    }
    bool ok = fwrite(text.data(), sizeof(wchar_t), text.size(), file) == text.size();
    if (fclose(file) != 0) ok = false;
    if (ok) ok = MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    if (!ok) DeleteFileW(temp.c_str());
    return ok;
}
} // namespace history
