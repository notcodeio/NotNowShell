#pragma once
// Rules in the INI: `[rule:<name>]` sections in file order. The windows module reads them (hot reload on EV_CONFIG), the
// settings page edits them; every write goes through one ConfigTransaction so a failure leaves the file untouched.
#include "config_transaction.hpp"
#include "rules.hpp"
namespace rules {
inline constexpr const wchar_t* Prefix = L"rule:";
inline std::vector<std::wstring> sectionNames(const wchar_t* file) {
    std::vector<wchar_t> buffer(32768);
    for (;;) {
        DWORD length = GetPrivateProfileSectionNamesW(buffer.data(), (DWORD)buffer.size(), file);
        if (length + 2 < buffer.size() || buffer.size() >= (1u << 20)) break;
        buffer.resize(buffer.size() * 4);
    }
    std::vector<std::wstring> names;
    for (auto section = buffer.data(); *section; section += wcslen(section) + 1) names.push_back(section);
    return names;
}
inline std::vector<Rule> load(const wchar_t* file, int workspaces) {
    std::vector<Rule> list;
    for (const auto& section : sectionNames(file)) {
        if (_wcsnicmp(section.c_str(), Prefix, 5)) continue;
        Rule rule;
        rule.name = section.substr(5);
        rule.process = ini(file, section.c_str(), L"process", L"*");
        rule.cls = ini(file, section.c_str(), L"class", L"*");
        rule.title = ini(file, section.c_str(), L"title", L"*");
        rule.floating = number(file, section.c_str(), L"floating", -1, -1, 1);
        rule.workspace = number(file, section.c_str(), L"workspace", 0, 0, workspaces);
        auto rawMonitor = ini(file, section.c_str(), L"monitor", L"0");
        if (!rawMonitor.empty() && std::all_of(rawMonitor.begin(), rawMonitor.end(), [](wchar_t ch) { return iswdigit(ch); }))
            rule.monitor = number(file, section.c_str(), L"monitor", 0, 0, MaxMonitors);
        else if (!rawMonitor.empty() && rawMonitor != L"0" && rawMonitor.size() <= 255)
            rule.monitorKey = rawMonitor;
        rule.width = number(file, section.c_str(), L"width", 0, 0, 100);
        rule.height = number(file, section.c_str(), L"height", 0, 0, 100);
        rule.pin = number(file, section.c_str(), L"pin", 0, 0, 1) != 0;
        rule.ignore = number(file, section.c_str(), L"ignore", 0, 0, 1) != 0;
        list.push_back(std::move(rule));
    }
    return list;
}
// Replaces every rule section with `list`, in order. Keys at their default are not written. The file is untouched on failure.
inline bool save(const wchar_t* file, const std::vector<Rule>& list, int workspaces) {
    for (size_t index = 0; index < list.size(); ++index) {
        auto others = list;
        others.erase(others.begin() + index);
        if (check(list[index], others, workspaces) != Problem::None) return false;
    }
    ConfigTransaction transaction(file);
    if (!transaction.begin()) return false;
    for (const auto& section : sectionNames(transaction.workingPath().c_str()))
        if (!_wcsnicmp(section.c_str(), Prefix, 5) && !transaction.removeSection(section.c_str())) return false;
    for (const auto& rule : list) {
        auto section = std::wstring(Prefix) + rule.name;
        bool ok = transaction.write(section.c_str(), L"process", rule.process.empty() ? L"*" : rule.process) &&
                  transaction.write(section.c_str(), L"class", rule.cls.empty() ? L"*" : rule.cls);
        if (rule.title != L"*" && !rule.title.empty()) ok = ok && transaction.write(section.c_str(), L"title", rule.title);
        if (rule.floating >= 0) ok = ok && transaction.write(section.c_str(), L"floating", std::to_wstring(rule.floating));
        if (rule.workspace) ok = ok && transaction.write(section.c_str(), L"workspace", std::to_wstring(rule.workspace));
        if (!rule.monitorKey.empty()) ok = ok && transaction.write(section.c_str(), L"monitor", rule.monitorKey);
        else if (rule.monitor) ok = ok && transaction.write(section.c_str(), L"monitor", std::to_wstring(rule.monitor));
        if (rule.width) ok = ok && transaction.write(section.c_str(), L"width", std::to_wstring(rule.width));
        if (rule.height) ok = ok && transaction.write(section.c_str(), L"height", std::to_wstring(rule.height));
        if (rule.pin) ok = ok && transaction.write(section.c_str(), L"pin", L"1");
        if (rule.ignore) ok = ok && transaction.write(section.c_str(), L"ignore", L"1");
        if (!ok) return false;
    }
    return transaction.commit();
}
} // namespace rules
