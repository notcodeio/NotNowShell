#pragma once
#include "brand_autostart.hpp"
#include "config_transaction.hpp"
namespace brandmigration {
inline std::wstring ownExecutable(const std::wstring& name) {
    for (auto suffix : {L"", L"Session", L"Files", L"Control", L"Mixer", L"Apps", L"Index", L"Quick", L"Clip",
                        L"Overview", L"Onboarding", L"Actions", L"Keys", L"Peek", L"Run", L"Snip", L"System"}) {
        auto old = std::wstring(LegacyName) + suffix + L".exe";
        if (!_wcsicmp(name.c_str(), old.c_str())) return std::wstring(L"NotNow") + suffix + L".exe";
    }
    return {};
}
inline std::wstring ownCommand(const std::wstring& value, const fs::path& installRoot) {
    int count = 0;
    auto argv = CommandLineToArgvW(value.c_str(), &count);
    if (!argv || !count) {
        if (argv) LocalFree(argv);
        return value;
    }
    fs::path original(argv[0]);
    auto name = ownExecutable(original.filename().wstring());
    bool own = !name.empty();
    if (own && original.has_parent_path()) {
        std::error_code ec;
        auto parent = fs::weakly_canonical(original.parent_path(), ec);
        auto installed = fs::weakly_canonical(installRoot, ec);
        own = !ec && (!_wcsicmp(parent.c_str(), installed.c_str()) || present(parent / LegacyExecutable));
    }
    if (!own) {
        LocalFree(argv);
        return value;
    }
    auto target = original.has_parent_path() ? installRoot / name : fs::path(name);
    auto command = count == 1 && !original.has_parent_path() ? target.wstring() : quoteArgument(target.wstring());
    for (int i = 1; i < count; ++i) command += L" " + quoteArgument(argv[i]);
    LocalFree(argv);
    return command;
}
// Only executable tokens and our own rule class prefix are translated. User labels, titles, history and clipboard stay
// exact.
inline bool settings(const std::wstring& path, const fs::path& installRoot) {
    wchar_t sections[65536]{};
    auto size = GetPrivateProfileSectionNamesW(sections, 65536, path.c_str());
    if (size >= 65534) return false;
    struct Change {
        std::wstring section, key, value;
    };
    std::vector<Change> changes;
    for (auto section = sections; *section; section += wcslen(section) + 1) {
        std::wstring name(section);
        bool commands =
            name == L"applications" || name == L"scratchpad" || name == L"scratchpad2" || name == L"scratchpad3";
        bool rule = name.compare(0, 5, L"rule:") == 0;
        bool theme = name == L"appearance";
        if (!commands && !rule && !theme) continue;
        wchar_t rows[65536]{};
        auto length = GetPrivateProfileSectionW(section, rows, 65536, path.c_str());
        if (length >= 65534) return false;
        for (auto row = rows; *row; row += wcslen(row) + 1) {
            std::wstring line(row);
            auto eq = line.find(L'=');
            if (eq == std::wstring::npos) continue;
            auto key = line.substr(0, eq), value = line.substr(eq + 1), updated = value;
            if (theme && key == L"palette" && !_wcsicmp(value.c_str(), L"shellarchy-dark")) updated = L"notnow-dark"; // the theme folder was renamed
            if (commands && (name == L"applications" || key == L"command")) updated = ownCommand(value, installRoot);
            if (rule && key == L"process") {
                auto exe = ownExecutable(value);
                if (!exe.empty()) updated = exe;
            }
            if (rule && key == L"class") {
                auto prefix = std::wstring(LegacyName) + L".";
                if (!_wcsnicmp(value.c_str(), prefix.c_str(), prefix.size()))
                    updated = L"NotNow." + value.substr(prefix.size());
            }
            if (updated != value) changes.push_back({name, key, updated});
        }
    }
    if (changes.empty()) return true;
    auto backup = path + L".before-notnow-settings.bak";
    if (!present(backup) && !atomicCopy(path, backup)) return false;
    ConfigTransaction transaction(path.c_str());
    if (!transaction.begin()) return false;
    for (const auto& c : changes)
        if (!transaction.write(c.section.c_str(), c.key.c_str(), c.value)) return false;
    return transaction.commit();
}
} // namespace brandmigration
