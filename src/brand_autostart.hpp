#pragma once
#include "brand_migration.hpp"
#include <shellapi.h>
namespace brandmigration {
struct RegistryValue {
    DWORD type = REG_NONE;
    std::vector<BYTE> bytes;
    bool present = false;
};
inline bool registryValue(HKEY key, const wchar_t* name, RegistryValue& value) {
    value = {};
    DWORD size = 0;
    auto status = RegQueryValueExW(key, name, nullptr, &value.type, nullptr, &size);
    if (status == ERROR_FILE_NOT_FOUND) return true;
    if (status != ERROR_SUCCESS || size > 1024 * 1024) return false;
    value.bytes.resize(size);
    status = RegQueryValueExW(key, name, nullptr, &value.type, value.bytes.data(), &size);
    value.present = status == ERROR_SUCCESS;
    return value.present;
}
inline bool setValue(HKEY key, const wchar_t* name, const RegistryValue& v) {
    auto status = v.present ? RegSetValueExW(key, name, 0, v.type, v.bytes.data(), DWORD(v.bytes.size()))
                            : RegDeleteValueW(key, name);
    return status == ERROR_SUCCESS || (!v.present && status == ERROR_FILE_NOT_FOUND);
}
inline std::wstring quoteArgument(const std::wstring& value) {
    std::wstring out = L"\"";
    unsigned slashes = 0;
    for (auto c : value) {
        if (c == L'\\') {
            ++slashes;
            continue;
        }
        if (c == L'"')
            out.append(slashes * 2 + 1, L'\\');
        else
            out.append(slashes, L'\\');
        slashes = 0;
        out += c;
    }
    out.append(slashes * 2, L'\\');
    return out + L"\"";
}
inline bool samePath(const std::wstring& left, const std::wstring& right) {
    wchar_t a[32768]{}, b[32768]{};
    auto x = GetFullPathNameW(left.c_str(), 32768, a, nullptr);
    auto y = GetFullPathNameW(right.c_str(), 32768, b, nullptr);
    if (!x || !y || x >= 32768 || y >= 32768) return false;
    return !_wcsicmp(a, b);
}
// The backup and pending flag live in a private subkey of the selected Run key, including under --autostart-key.
// A failed delete rolls the new value back. A process killed after writing it resumes the exact pending command.
inline Result autostart(const std::wstring& keyPath, const std::wstring& executable, const std::wstring& oldConfig,
                        const std::wstring& newConfig, bool disable = false) {
    Lock lock(L"Local\\Shellarchy.Autostart." + digest(keyPath));
    if (!lock.held) return failure(L"Autostart migration is busy");
    HKEY key = nullptr;
    auto opened = RegOpenKeyExW(HKEY_CURRENT_USER, keyPath.c_str(), 0,
                                KEY_QUERY_VALUE | KEY_SET_VALUE | KEY_CREATE_SUB_KEY, &key);
    if (opened == ERROR_FILE_NOT_FOUND) return {};
    if (opened != ERROR_SUCCESS) return failure(L"Cannot open autostart key");
    struct Close {
        HKEY key;
        ~Close() {
            if (key) RegCloseKey(key);
        }
    } close{key};
    RegistryValue old, current;
    if (!registryValue(key, LegacyName, old) || !registryValue(key, L"Shellarchy", current))
        return failure(L"Cannot read autostart values");
    if (!old.present) return {};
    if (old.type != REG_SZ && old.type != REG_EXPAND_SZ) return failure(L"Unsupported legacy autostart value type");
    if (old.bytes.size() % sizeof(wchar_t)) return failure(L"Invalid legacy autostart command");
    std::wstring line(reinterpret_cast<const wchar_t*>(old.bytes.data()), old.bytes.size() / sizeof(wchar_t));
    while (!line.empty() && !line.back()) line.pop_back();
    if (old.type == REG_EXPAND_SZ) {
        auto size = ExpandEnvironmentStringsW(line.c_str(), nullptr, 0);
        if (!size || size > 32768) return failure(L"Cannot expand legacy autostart command");
        std::wstring expanded(size, 0);
        if (!ExpandEnvironmentStringsW(line.c_str(), expanded.data(), size))
            return failure(L"Cannot expand legacy autostart command");
        expanded.resize(size - 1);
        line = expanded;
    }
    int count = 0;
    auto args = CommandLineToArgvW(line.c_str(), &count);
    if (!args || count < 1) {
        if (args) LocalFree(args);
        return failure(L"Cannot parse legacy autostart command");
    }
    std::wstring command = quoteArgument(executable);
    for (int i = 1; i < count; ++i) {
        std::wstring arg = args[i];
        if (i > 1 && std::wstring(args[i - 1]) == L"--config" && samePath(arg, oldConfig)) arg = newConfig;
        command += L" " + quoteArgument(arg);
    }
    LocalFree(args);
    if (!present(executable) && !disable) return failure(L"New autostart executable is missing");
    HKEY backup = nullptr;
    if (RegCreateKeyExW(key, L"ShellarchyMigration", 0, nullptr, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, nullptr, &backup,
                        nullptr) != ERROR_SUCCESS)
        return failure(L"Cannot back up autostart");
    Close closeBackup{backup};
    RegistryValue saved, pending;
    if (!registryValue(backup, L"Legacy", saved) || !registryValue(backup, L"Pending", pending))
        return failure(L"Cannot read autostart backup");
    if (!saved.present && (!setValue(backup, L"Legacy", old) || RegFlushKey(backup) != ERROR_SUCCESS))
        return failure(L"Cannot save autostart backup");
    RegistryValue wanted;
    wanted.present = !disable;
    wanted.type = REG_SZ;
    wanted.bytes.resize((command.size() + 1) * sizeof(wchar_t));
    std::copy_n(reinterpret_cast<const BYTE*>(command.c_str()), wanted.bytes.size(), wanted.bytes.data());
    // Existing new entries are authoritative unless this is the exact command of an interrupted transaction.
    bool resume = pending.present && current.present && pending.type == current.type && pending.bytes == current.bytes;
    bool publish = !current.present || resume || disable;
    if (publish) {
        if (wanted.present && (!setValue(backup, L"Pending", wanted) || RegFlushKey(backup) != ERROR_SUCCESS))
            return failure(L"Cannot prepare autostart migration");
        if (!setValue(key, L"Shellarchy", wanted) || RegFlushKey(key) != ERROR_SUCCESS) {
            setValue(key, L"Shellarchy", current);
            return failure(L"Cannot publish new autostart value");
        }
    }
    if (RegDeleteValueW(key, LegacyName) != ERROR_SUCCESS || RegFlushKey(key) != ERROR_SUCCESS) {
        setValue(key, LegacyName, old);
        if (publish) setValue(key, L"Shellarchy", current);
        RegFlushKey(key);
        return failure(L"Cannot retire legacy autostart value");
    }
    RegistryValue none;
    setValue(backup, L"Pending", none);
    RegFlushKey(backup);
    Result result;
    result.changed = true;
    result.conflicts = current.present && !resume ? 1 : 0;
    return result;
}
} // namespace brandmigration
