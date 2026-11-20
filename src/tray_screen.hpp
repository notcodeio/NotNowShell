#pragma once
// The monitor whose bar holds the tray icons (owner, 13.11.2026): `[tray] monitor=<identity key>` (monitor_identity.hpp).
// Empty means the primary monitor. A monitor that is unplugged or has its bar switched off ([appearance] panelOffMonitors)
// gives the icons to the primary monitor, else to the first monitor that has a bar. Read by the tray (where it stands) and by
// the panel (which bar keeps a slot for it and cannot be switched off).
#include "monitor_identity.hpp"
#include "panel_layout.hpp"

namespace trayscreen {
// The bar slides in and out when it auto-hides, and the tray and the widgets on it slide with it: the panel keeps the offset
// of its window from its resting place in the property below (cleared when it is in place), marks a slide in progress with
// `NotNow.Sliding`, and posts this message to the tray window on every step. Without it the tray stayed hidden for the whole
// slide and appeared after the bar (owner's video, 20.11.2026).
inline UINT slideMessage() {
    static const UINT message = RegisterWindowMessageW(L"NotNow.TraySlide");
    return message;
}
inline POINT slideOffset(HWND panel) {
    auto packed = panel ? (ULONG_PTR)GetPropW(panel, L"NotNow.SlideBy") : 0;
    return {(LONG)(INT)(UINT)(packed & 0xFFFFFFFF), (LONG)(INT)(UINT)(packed >> 32)};
}
// The bar is hidden away (not sliding): the tray and the widgets are hidden with it.
inline bool hiddenByPanel(HWND panel) {
    return GetPropW(panel, L"NotNow.Concealed") != nullptr && GetPropW(panel, L"NotNow.Sliding") == nullptr;
}
// The pure choice: `connected` are the keys of the monitors there are now, `primaryKey` the primary one's.
inline std::wstring choose(const std::wstring& wanted, const std::vector<std::wstring>& connected, const std::vector<std::wstring>& off,
                           const std::wstring& primaryKey) {
    auto usable = [&](const std::wstring& key) {
        return !key.empty() && std::find(connected.begin(), connected.end(), key) != connected.end() && !panel::offMonitor(off, key);
    };
    if (usable(wanted)) return wanted;
    if (usable(primaryKey)) return primaryKey;
    for (const auto& key : connected)
        if (usable(key)) return key;
    return primaryKey;
}
inline std::wstring normalized(std::wstring key) {
    std::transform(key.begin(), key.end(), key.begin(), [](wchar_t c) { return (wchar_t)towlower(c); });
    return key;
}
inline BOOL CALLBACK collect(HMONITOR monitor, HDC, LPRECT, LPARAM list) {
    ((std::vector<HMONITOR>*)list)->push_back(monitor);
    return TRUE;
}
// The monitor the tray stands on now; `registry` is the caller's (refreshed here, cheap when nothing changed).
inline HMONITOR resolve(monitorid::Registry& registry, const std::wstring& wanted, const std::vector<std::wstring>& off) {
    HMONITOR primary = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    if (wanted.empty() && off.empty()) return primary; // the usual case asks nothing of Windows
    std::vector<HMONITOR> all;
    EnumDisplayMonitors(nullptr, nullptr, collect, (LPARAM)&all);
    registry.refresh(all);
    std::vector<std::wstring> keys;
    for (auto monitor : all) keys.push_back(registry.key(monitor));
    auto key = choose(normalized(wanted), keys, off, registry.key(primary));
    HMONITOR chosen = key.empty() ? nullptr : registry.resolve(key);
    return chosen ? chosen : primary;
}
}
