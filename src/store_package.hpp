#pragma once
// Running as a Microsoft Store (MSIX) package. Such a copy lives in a read-only, versioned folder under WindowsApps:
//  * sign-in start is the package's StartupTask (packaging/msix/AppxManifest.xml), not the per-user Run key (autostart.hpp
//    leaves the registry alone; the user switches it in Windows Settings > Apps > Startup);
//  * other programs reach our hook program through its execution alias `notnow-agent.exe`, which keeps one path across
//    updates (agents_install.hpp).
// Not to be confused with paths::packagedInstall(), which is a Steam/installer folder marked by config/notnow.package.
#include <windows.h>
#include <string>
namespace storepkg {
inline bool packaged() {
    static int known = -1;
    if (known < 0) {
        using Fn = LONG(WINAPI*)(UINT32*, PWSTR);
        auto fn = (Fn)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetCurrentPackageFullName");
        UINT32 length = 0;
        known = fn && fn(&length, nullptr) == ERROR_INSUFFICIENT_BUFFER ? 1 : 0; // APPMODEL_ERROR_NO_PACKAGE (15700) otherwise
    }
    return known == 1;
}
// %LOCALAPPDATA%\Microsoft\WindowsApps\<alias>: the stable path of an execution alias of this package.
inline std::wstring aliasPath(const wchar_t* alias) {
    wchar_t base[MAX_PATH]{};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH)) return L"";
    return std::wstring(base) + L"\\Microsoft\\WindowsApps\\" + alias;
}
// The folder a Store copy really keeps under %APPDATA% / %LOCALAPPDATA%: the package redirects those writes to
// %LOCALAPPDATA%\Packages\<family name>\LocalCache\Roaming|Local (measured 13.11.2026), and Explorer shows only that folder.
// `path` is what the program itself uses (the virtual name). Not packaged, or a path elsewhere: returned unchanged.
inline std::wstring realFolder(const std::wstring& path) {
    if (!packaged()) return path;
    using Fn = LONG(WINAPI*)(UINT32*, PWSTR);
    auto fn = (Fn)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetCurrentPackageFamilyName");
    wchar_t family[256]{};
    UINT32 length = 256;
    if (!fn || fn(&length, family) != ERROR_SUCCESS) return path;
    wchar_t local[MAX_PATH]{};
    DWORD localLength = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    if (!localLength || localLength >= MAX_PATH) return path;
    auto under = [&](const wchar_t* variable, const wchar_t* inside, std::wstring& out) {
        wchar_t base[MAX_PATH]{};
        DWORD got = GetEnvironmentVariableW(variable, base, MAX_PATH);
        if (!got || got >= MAX_PATH) return false;
        std::wstring root = base;
        if (path.size() < root.size() || _wcsnicmp(path.c_str(), root.c_str(), root.size()) != 0 ||
            (path.size() > root.size() && path[root.size()] != L'\\')) return false;
        out = std::wstring(local) + L"\\Packages\\" + family + L"\\LocalCache\\" + inside + path.substr(root.size());
        return true;
    };
    std::wstring result;
    // %LOCALAPPDATA% is checked first: Roaming is a sibling of Local, never inside it, so the order does not matter for a match.
    if (under(L"APPDATA", L"Roaming", result) || under(L"LOCALAPPDATA", L"Local", result)) return result;
    return path;
}
} // namespace storepkg
