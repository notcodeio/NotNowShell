#pragma once
// Reading and writing a monitor's work area (SPI_SETWORKAREA). Every write in Shellarchy goes through here.
// Tests must never touch the work area of the machine they run on (it is shared by every desktop of the session):
// with SHELLARCHY_FAKE_WORKAREA=<ini file> the values live in that file instead (section [work], key = device name,
// value = left,top,right,bottom; a device without a key reports its real work area).
#include "recovery_journal.hpp"
namespace workarea {
struct Monitor {
    std::string device;
    RECT bounds{}, work{};
    bool primary = false;
};
inline std::wstring fakeStore() {
    wchar_t value[1024]{};
    auto length = GetEnvironmentVariableW(L"SHELLARCHY_FAKE_WORKAREA", value, 1024);
    return length && length < 1024 ? std::wstring(value) : std::wstring();
}
inline bool info(HMONITOR monitor, Monitor& out) {
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(monitor, &mi)) return false;
    out.device = journal::narrow(mi.szDevice);
    out.bounds = mi.rcMonitor;
    out.work = mi.rcWork;
    out.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
    auto store = fakeStore();
    if (!store.empty()) {
        wchar_t text[96]{};
        std::wstring key(out.device.begin(), out.device.end());
        GetPrivateProfileStringW(L"work", key.c_str(), L"", text, 96, store.c_str());
        long v[4];
        if (swscanf(text, L"%ld,%ld,%ld,%ld", v, v + 1, v + 2, v + 3) == 4) out.work = {v[0], v[1], v[2], v[3]};
    }
    return true;
}
inline std::vector<Monitor> all() {
    std::vector<Monitor> list;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR monitor, HDC, LPRECT, LPARAM value) -> BOOL {
            Monitor m;
            if (info(monitor, m)) ((std::vector<Monitor>*)value)->push_back(m);
            return TRUE;
        },
        (LPARAM)&list);
    return list;
}
// `notify` broadcasts WM_SETTINGCHANGE (SPIF_SENDCHANGE): that call can wait on every top-level window, so the
// responsive threads of the core leave it to the watcher or a worker.
inline bool set(const Monitor& monitor, const RECT& work, bool notify) {
    auto store = fakeStore();
    if (!store.empty()) {
        wchar_t text[96];
        swprintf(text, 96, L"%ld,%ld,%ld,%ld", work.left, work.top, work.right, work.bottom);
        std::wstring key(monitor.device.begin(), monitor.device.end());
        return WritePrivateProfileStringW(L"work", key.c_str(), text, store.c_str()) != FALSE;
    }
    RECT r = work;
    return SystemParametersInfoW(SPI_SETWORKAREA, 0, &r, notify ? SPIF_SENDCHANGE : 0) != FALSE;
}
} // namespace workarea
