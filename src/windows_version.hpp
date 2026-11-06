#pragma once
// Windows 10 is not officially supported (owner, 6.11.2026: "warn, but run"). The core shows one notice per user and then
// runs as usual. NOTNOW_FAKE_WINDOWS_BUILD=<build> pretends another Windows build (tests, screenshots).
#include <windows.h>
#include <cstdlib>
#include "strings.hpp"
namespace winversion {
inline DWORD build() {
    wchar_t fake[16]{};
    if (GetEnvironmentVariableW(L"NOTNOW_FAKE_WINDOWS_BUILD", fake, 16)) return (DWORD)wcstoul(fake, nullptr, 10);
    using Fn = LONG(WINAPI*)(OSVERSIONINFOW*);
    OSVERSIONINFOW info{sizeof(info)};
    auto get = (Fn)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"); // the real version, whatever the manifest says
    return get && get(&info) == 0 ? info.dwBuildNumber : 0;
}
// Windows 11 starts at build 22000.
inline bool windows10() {
    auto b = build();
    return b && b < 22000;
}
inline const wchar_t* noticeText() {
    return tr::pick(L"NotNow Shell is made and tested for Windows 11.\n\nOn Windows 10 it will run, but some things may look or work "
                    L"differently (rounded corners, blur, the notification area). If something goes wrong, you can always quit it: "
                    L"Windows gets its own taskbar back.",
                    L"NotNow Shell сделана и проверена для Windows 11.\n\nНа Windows 10 она запустится, но что-то может выглядеть или "
                    L"работать иначе (скруглённые углы, размытие, область уведомлений). Если что-то пойдёт не так, её всегда можно "
                    L"закрыть — Windows вернёт свою панель задач.");
}
// Shown on a thread of its own: the shell starts meanwhile.
inline void showNotice(bool wait = false) {
    auto run = [](void*) -> DWORD {
        MessageBoxW(nullptr, noticeText(), tr::pick(L"NotNow Shell on Windows 10", L"NotNow Shell на Windows 10"),
                    MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND | MB_TOPMOST);
        return 0;
    };
    if (wait) {
        run(nullptr);
        return;
    }
    if (auto thread = CreateThread(nullptr, 0, run, nullptr, 0, nullptr)) CloseHandle(thread);
}
} // namespace winversion
