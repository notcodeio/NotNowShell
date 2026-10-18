#pragma once
#include <string>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
namespace paths {
// Per-user configuration for installs whose folder is managed by someone else
// (Steam overwrites files in the app folder on update and "verify files").
// The shipped aetherui.ini only seeds the user copy and is never modified.
inline std::wstring userConfig(const std::wstring& installRoot, const std::wstring& userRoot) {
    if (userRoot.empty()) return installRoot + L"\\aetherui.ini";
    auto folder = userRoot + L"\\AetherUI";
    CreateDirectoryW(folder.c_str(), nullptr);
    auto config = folder + L"\\aetherui.ini";
    if (GetFileAttributesW(config.c_str()) == INVALID_FILE_ATTRIBUTES &&
        CopyFileW((installRoot + L"\\aetherui.ini").c_str(), config.c_str(), TRUE)) {
        // A read-only seed (depot files) must not make the user copy read-only: every later write would fail.
        auto attributes = GetFileAttributesW(config.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY))
            SetFileAttributesW(config.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY);
    }
    return config;
}
inline std::wstring roamingAppData() {
    wchar_t value[32768]{};
    auto length = GetEnvironmentVariableW(L"APPDATA", value, 32768);
    return length && length < 32768 ? std::wstring(value) : std::wstring();
}
} // namespace paths
