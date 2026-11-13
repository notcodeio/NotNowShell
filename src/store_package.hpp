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
} // namespace storepkg
