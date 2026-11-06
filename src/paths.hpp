#pragma once
#include <string>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "brand_migration.hpp"
#include "brand_settings.hpp"
#include "brand_legacy_recovery.hpp"
namespace paths {
inline std::wstring migrationError;
inline void recordMigration(const brandmigration::Result& result, const std::wstring& config) {
    if (!result.changed) return;
    Host log{}; log.config = config.c_str();
    auto message = L"Brand migration committed; conflicts=" + std::to_wstring(result.conflicts) + L"; original backup=" + result.backup;
    startupLog(log, message.c_str());
}
inline std::wstring migrateConfig(const std::wstring& target) {
    migrationError.clear();
    std::error_code ec;
    auto file = std::filesystem::absolute(target, ec);
    if (ec) { migrationError = L"Cannot resolve configuration path"; return {}; }
    auto name = file.filename().wstring();
    if (_wcsicmp(name.c_str(), brandmigration::LegacyIni) && _wcsicmp(name.c_str(), L"notnow.ini")) return target;
    auto oldFile = file.parent_path() / brandmigration::LegacyIni;
    auto newFile = file.parent_path() / L"notnow.ini";
    auto result = brandmigration::config(oldFile.wstring(), newFile.wstring());
    if (!result.ok) { migrationError = result.error; return {}; }
    recordMigration(result, newFile.wstring());
    return newFile.wstring();
}
inline std::wstring defaultConfig(const std::wstring& installRoot) {
    return migrateConfig(installRoot + L"\\notnow.ini");
}
inline bool prepareStandalone(std::wstring& config) {
    if (legacyrecovery::activeHelper()) return false;
    config = migrateConfig(config);
    if (config.empty()) return false;
    wchar_t self[32768]{}; GetModuleFileNameW(nullptr, self, 32768);
    return brandmigration::settings(config, std::filesystem::path(self).parent_path());
}
// Per-user configuration for installs whose folder is managed by someone else
// (Steam overwrites files in the app folder on update and "verify files").
// The shipped notnow.ini only seeds the user copy and is never modified.
inline std::wstring userConfig(const std::wstring& installRoot, const std::wstring& userRoot) {
    if (userRoot.empty()) return defaultConfig(installRoot);
    auto folder = userRoot + L"\\NotNow";
    auto moved = brandmigration::config(userRoot + L"\\" + brandmigration::LegacyName + L"\\" + brandmigration::LegacyIni,
                                       folder + L"\\notnow.ini");
    if (!moved.ok) { migrationError = moved.error; return {}; }
    recordMigration(moved, folder + L"\\notnow.ini");
    if (!brandmigration::directories(folder)) { migrationError = L"Cannot create per-user configuration directory"; return {}; }
    auto config = folder + L"\\notnow.ini";
    if (!brandmigration::present(config)) {
        auto seed = defaultConfig(installRoot);
        if (seed.empty() || !brandmigration::atomicCopy(seed, config)) {
            migrationError = L"Cannot seed per-user configuration; existing settings were preserved"; return {};
        }
    }
    return config;
}
// True when `notnow.package` (config/notnow.package, shipped by package-steam.ps1 and the installer) sits beside the program.
inline bool packagedInstall() {
    wchar_t self[32768]{};
    auto length = GetModuleFileNameW(nullptr, self, 32768);
    if (!length || length >= 32768) return false;
    std::wstring marker = self;
    marker.resize(marker.find_last_of(L"\\/") + 1);
    marker += L"notnow.package";
    auto attributes = GetFileAttributesW(marker.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}
inline std::wstring roamingAppData() {
    wchar_t value[32768]{};
    auto length = GetEnvironmentVariableW(L"APPDATA", value, 32768);
    return length && length < 32768 ? std::wstring(value) : std::wstring();
}
} // namespace paths
