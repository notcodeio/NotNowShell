#pragma once
// Windows' own window arrangement (Snap) while NotNow Shell tiles: `[windows] disableSnap=1`. Four switches are taken out
// and given back:
//   arranging  SystemParametersInfo SPI_SETWINARRANGING ("Snap windows": drag to an edge, Win+Arrow, snap layouts).
//              Written WITHOUT SPIF_UPDATEINIFILE, so it is a session setting only: the registry value
//              HKCU\Control Panel\Desktop\WindowArrangementActive is never touched and a logoff undoes it by itself.
//   flyout     HKCU\...\Explorer\Advanced EnableSnapAssistFlyout (layout menu on the maximize button, Win+Z)
//   bar        ... EnableSnapBar (layouts bar when a window is dragged to the top of the screen)
//   assist     ... SnapAssist (the suggestion of what to snap next to a snapped window)
// Task View on Win+Tab has no switch of its own: the keyboard hook (winkeys, common.hpp) takes the chord.
// The first half is pure (planning: unit-tested); the second reads and writes the system or, for tests, a fake file.
#include "common.hpp"
#include "package_breakaway.hpp"
#include <cstdlib>
#include <string>
namespace snap {
constexpr int Unknown = -2; // could not be read: never touched
constexpr int Absent = -1;  // the registry value does not exist (Windows' default applies); restoring deletes it
struct Values {
    int arranging = Unknown, flyout = Unknown, bar = Unknown, assist = Unknown;
    bool operator==(const Values& o) const {
        return arranging == o.arranging && flyout == o.flyout && bar == o.bar && assist == o.assist;
    }
    bool operator!=(const Values& o) const { return !(*this == o); }
    bool any() const { return arranging != Unknown || flyout != Unknown || bar != Unknown || assist != Unknown; }
};
// What to write so that Snap is off, given what is there now. A value already 0 and an unreadable one need nothing.
inline Values planOff(const Values& now) {
    Values step;
    if (now.arranging != Unknown && now.arranging != 0) step.arranging = 0;
    if (now.flyout != Unknown && now.flyout != 0) step.flyout = 0;
    if (now.bar != Unknown && now.bar != 0) step.bar = 0;
    if (now.assist != Unknown && now.assist != 0) step.assist = 0;
    return step;
}
// What to write to give back `original`. Only a switch that still holds our 0 is touched: one the user changed in
// Settings since then stays as the user left it.
inline Values planBack(const Values& original, const Values& now) {
    Values step;
    auto one = [](int before, int current, int& out) {
        if (before != Unknown && before != 0 && current == 0) out = before; // Absent (-1) = delete the value
    };
    one(original.arranging, now.arranging, step.arranging);
    one(original.flyout, now.flyout, step.flyout);
    one(original.bar, now.bar, step.bar);
    one(original.assist, now.assist, step.assist);
    return step;
}

// ---- the system, or a fake file ----
// Tests never touch the Snap settings of the machine they run on: NOTNOW_FAKE_SNAP=<ini file> keeps them in [snap]
// (keys arranging, flyout, bar, assist; an absent flyout/bar/assist key = value absent, an absent arranging = 1).
inline std::wstring fakeStore() {
    wchar_t value[1024]{};
    auto length = GetEnvironmentVariableW(L"NOTNOW_FAKE_SNAP", value, 1024);
    return length && length < 1024 ? std::wstring(value) : std::wstring();
}
inline const wchar_t* advancedKey() {
    return L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced";
}
inline int readRegistry(const wchar_t* name) {
    DWORD value = 0, size = sizeof(value), type = 0;
    auto error = RegGetValueW(HKEY_CURRENT_USER, advancedKey(), name, RRF_RT_REG_DWORD, &type, &value, &size);
    if (error == ERROR_SUCCESS) return value > 1 ? 1 : (int)value;
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? Absent : Unknown;
}
inline bool writeRegistry(const wchar_t* name, int value) {
    // A Store copy: its own HKCU\Software writes land in the package's private registry, Explorer would never see them.
    if (storepkg::packaged()) return pkgbreak::setUserDword(advancedKey(), name, value == Absent ? -1 : value);
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, advancedKey(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) return false;
    LSTATUS error;
    if (value == Absent) {
        error = RegDeleteValueW(key, name);
        if (error == ERROR_FILE_NOT_FOUND) error = ERROR_SUCCESS;
    } else {
        DWORD data = (DWORD)value;
        error = RegSetValueExW(key, name, 0, REG_DWORD, (const BYTE*)&data, sizeof(data));
    }
    RegCloseKey(key);
    return error == ERROR_SUCCESS;
}
inline int readFake(const std::wstring& file, const wchar_t* key, int absent) {
    wchar_t text[16]{};
    GetPrivateProfileStringW(L"snap", key, L"", text, 16, file.c_str());
    return text[0] ? _wtoi(text) : absent;
}
inline void writeFake(const std::wstring& file, const wchar_t* key, int value) {
    if (value == Absent) WritePrivateProfileStringW(L"snap", key, nullptr, file.c_str());
    else WritePrivateProfileStringW(L"snap", key, std::to_wstring(value).c_str(), file.c_str());
}
inline Values read() {
    Values v;
    auto fake = fakeStore();
    if (!fake.empty()) {
        v.arranging = readFake(fake, L"arranging", 1);
        v.flyout = readFake(fake, L"flyout", Absent);
        v.bar = readFake(fake, L"bar", Absent);
        v.assist = readFake(fake, L"assist", Absent);
        return v;
    }
    BOOL on = FALSE;
    if (SystemParametersInfoW(SPI_GETWINARRANGING, 0, &on, 0)) v.arranging = on ? 1 : 0;
    v.flyout = readRegistry(L"EnableSnapAssistFlyout");
    v.bar = readRegistry(L"EnableSnapBar");
    v.assist = readRegistry(L"SnapAssist");
    return v;
}
// Writes every switch of `step` that is not Unknown. True when all of them were written.
inline bool write(const Values& step) {
    bool ok = true;
    auto fake = fakeStore();
    if (!fake.empty()) {
        if (step.arranging != Unknown) writeFake(fake, L"arranging", step.arranging);
        if (step.flyout != Unknown) writeFake(fake, L"flyout", step.flyout);
        if (step.bar != Unknown) writeFake(fake, L"bar", step.bar);
        if (step.assist != Unknown) writeFake(fake, L"assist", step.assist);
        return true;
    }
    if (step.arranging != Unknown) ok = SystemParametersInfoW(SPI_SETWINARRANGING, step.arranging ? 1 : 0, nullptr, 0) != FALSE && ok;
    if (step.flyout != Unknown) ok = writeRegistry(L"EnableSnapAssistFlyout", step.flyout) && ok;
    if (step.bar != Unknown) ok = writeRegistry(L"EnableSnapBar", step.bar) && ok;
    if (step.assist != Unknown) ok = writeRegistry(L"SnapAssist", step.assist) && ok;
    // Programs that cache these settings hear about it; a queued (not sent) message never waits for a hung window.
    if (step.flyout != Unknown || step.bar != Unknown || step.assist != Unknown || step.arranging != Unknown)
        SendNotifyMessageW(HWND_BROADCAST, WM_SETTINGCHANGE, SPI_SETWINARRANGING, 0);
    return ok;
}
// Snap off. Returns what was there before (the journal's original); `done` tells whether everything was written.
inline Values off(bool* done = nullptr) {
    auto before = read();
    bool ok = write(planOff(before));
    if (done) *done = ok;
    return before;
}
// Test programs (*tests.exe) must not change the Snap of the machine they run on. A fake store still records
// the pause, so the hold itself can be checked without touching Windows.
inline bool snapPauseAllowed() {
    if (!fakeStore().empty()) return true;
    wchar_t path[MAX_PATH]{};
    DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (!length || length >= MAX_PATH) return true;
    const wchar_t* base = path;
    for (const wchar_t* scan = path; *scan; ++scan)
        if (*scan == L'\\' || *scan == L'/') base = scan + 1;
    return wcsstr(base, L"tests") == nullptr;
}
// "Snap windows" only, for the length of one drag. The registry keys and the WM_SETTINGCHANGE broadcast stay
// untouched: a broadcast makes the shell lay the windows out again while the user is still holding one.
inline bool setArrangingQuiet(int value) {
    auto fake = fakeStore();
    if (!fake.empty()) {
        writeFake(fake, L"arranging", value);
        return true;
    }
    return SystemParametersInfoW(SPI_SETWINARRANGING, value ? 1 : 0, nullptr, 0) != FALSE;
}
// Turns arranging off when it is on. Returns the value that was there (1, 0 or Unknown).
inline int holdArranging() {
    int now = read().arranging;
    if (snapPauseAllowed() && now == 1) setArrangingQuiet(0);
    return now;
}
// Gives arranging back only when this drag turned it off and nothing else has changed it since.
inline void releaseArranging(int previous) {
    if (snapPauseAllowed() && previous == 1 && read().arranging == 0) setArrangingQuiet(1);
}
// Gives `original` back (see planBack). True when nothing is left to give back afterwards.
inline bool back(const Values& original) {
    auto step = planBack(original, read());
    if (!step.any()) return true;
    write(step);
    return !planBack(original, read()).any();
}
} // namespace snap
