#pragma once
// Reading and writing a monitor's work area (SPI_SETWORKAREA). Every write in NotNow Shell goes through here.
// Tests must never touch the work area of the machine they run on (it is shared by every desktop of the session):
// with NOTNOW_FAKE_WORKAREA=<ini file> the values live in that file instead (section [work], key = device name,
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
    auto length = GetEnvironmentVariableW(L"NOTNOW_FAKE_WORKAREA", value, 1024);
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
// The work area of a monitor minus any visible NotNow panel on it (top, bottom or a side): the system value can be stale or
// not yet reserved (first start, a screen that just changed size), and a window placed under the panel loses its title bar.
// Only reads window rectangles (no messages to other threads). Used for placing NotNow's own windows.
inline void trimPanels(MONITORINFO& mi) {
    EnumWindows(
        [](HWND w, LPARAM value) -> BOOL {
            auto& m = *(MONITORINFO*)value;
            wchar_t name[32]{};
            RECT r{}, hit{};
            if (!IsWindowVisible(w) || !GetClassNameW(w, name, 32) || wcscmp(name, L"NotNow.Panel") != 0 || !GetWindowRect(w, &r)) return TRUE;
            if (!IntersectRect(&hit, &r, &m.rcMonitor)) return TRUE;
            LONG pw = hit.right - hit.left, ph = hit.bottom - hit.top, cx = (hit.left + hit.right) / 2, cy = (hit.top + hit.bottom) / 2;
            if (pw >= ph) {
                if (cy < (m.rcMonitor.top + m.rcMonitor.bottom) / 2) m.rcWork.top = std::max(m.rcWork.top, hit.bottom);
                else m.rcWork.bottom = std::min(m.rcWork.bottom, hit.top);
            } else if (cx < (m.rcMonitor.left + m.rcMonitor.right) / 2) m.rcWork.left = std::max(m.rcWork.left, hit.right);
            else m.rcWork.right = std::min(m.rcWork.right, hit.left);
            return TRUE;
        },
        (LPARAM)&mi);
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
