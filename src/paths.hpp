#pragma once
#include <string>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <filesystem>
#include "file_util.hpp"
namespace paths {
inline std::wstring migrationError;
inline std::wstring defaultConfig(const std::wstring& installRoot) {
    return installRoot + L"\\notnow.ini";
}
// Per-user configuration for installs whose folder is managed by someone else
// (Steam overwrites files in the app folder on update and "verify files").
// The shipped notnow.ini only seeds the user copy and is never modified.
inline std::wstring userConfig(const std::wstring& installRoot, const std::wstring& userRoot) {
    if (userRoot.empty()) return defaultConfig(installRoot);
    auto folder = userRoot + L"\\NotNow";
    if (!fileutil::directories(folder)) { migrationError = L"Cannot create per-user configuration directory"; return {}; }
    auto config = folder + L"\\notnow.ini";
    if (!fileutil::present(config)) {
        auto seed = defaultConfig(installRoot);
        if (seed.empty() || !fileutil::atomicCopy(seed, config)) {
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
