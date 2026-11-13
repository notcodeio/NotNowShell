#pragma once
// A theme may also switch Windows between its dark and light mode (Settings > Appearance > "Change the Windows mode too").
// The switch is the user's own setting (`[appearance] themeWindowsMode`), never part of a theme pack: a downloaded theme
// cannot change Windows by itself.
//   - modeOf(): which mode the colours of a theme ask for (pure, unit-tested);
//   - Snapshot: the two Windows values (apps, system), read, written and given back; the place in the registry can be moved
//     to a test branch (NOTNOW_FAKE_PERSONALIZE=<subkey of HKEY_CURRENT_USER>), so tests never touch the real one;
//   - applyAsync(): the write plus the system broadcast on a worker thread (the broadcast waits for slow windows);
//   - the previous mode is remembered in the INI as text (`[appearance] windowsModeBefore`, "apps,system") so
//     "Give Windows back" and "Go back to the look before the themes" can return it.
#include <windows.h>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>
#include "package_breakaway.hpp"
#include "skin.hpp"
namespace winmode {
enum class Mode { Keep, Light, Dark };
// What the palette and background of a theme ask for. `palette` and `background` are the values the theme writes (empty = it
// does not set them). material and clarity colour themselves from the Windows mode, so they leave it alone.
inline Mode modeOf(const std::wstring& palette, const std::wstring& background) {
    if (palette == L"light") return Mode::Light;
    if (palette == L"aether") return Mode::Dark;
    if (palette == L"material" || palette == L"clarity") return Mode::Keep;
    if (background.size() != 6) return Mode::Keep; // a theme without colours leaves Windows alone
    wchar_t* end = nullptr;
    unsigned long rgb = wcstoul(background.c_str(), &end, 16);
    if (!end || *end) return Mode::Keep;
    return skin::isLight(RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255)) ? Mode::Light : Mode::Dark;
}
// -1 = the value is missing (Windows then treats it as light).
struct Snapshot {
    int apps = -1, system = -1;
    bool operator==(const Snapshot& o) const { return apps == o.apps && system == o.system; }
};
inline const wchar_t* realKey() { return L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize"; }
// The registry place to use: the real one, or a test branch named by the environment.
inline std::wstring key() {
    wchar_t buffer[260]{};
    DWORD got = GetEnvironmentVariableW(L"NOTNOW_FAKE_PERSONALIZE", buffer, 260);
    return got > 0 && got < 260 ? std::wstring(buffer) : std::wstring(realKey());
}
inline int readValue(HKEY root, const wchar_t* subkey, const wchar_t* name) {
    DWORD value = 0, size = sizeof(value);
    if (RegGetValueW(root, subkey, name, RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS) return -1;
    return value ? 1 : 0;
}
inline Snapshot read(HKEY root, const wchar_t* subkey) {
    return {readValue(root, subkey, L"AppsUseLightTheme"), readValue(root, subkey, L"SystemUsesLightTheme")};
}
inline bool writeValue(HKEY handle, const wchar_t* name, int value) {
    if (value < 0) { // missing before: missing again
        LSTATUS gone = RegDeleteValueW(handle, name);
        return gone == ERROR_SUCCESS || gone == ERROR_FILE_NOT_FOUND;
    }
    DWORD data = (DWORD)value;
    return RegSetValueExW(handle, name, 0, REG_DWORD, (const BYTE*)&data, sizeof(data)) == ERROR_SUCCESS;
}
inline bool write(HKEY root, const wchar_t* subkey, const Snapshot& state) {
    // A Store copy: its own HKCU\Software writes land in the package's private registry, Windows would never see them.
    if (storepkg::packaged() && root == HKEY_CURRENT_USER && !wcscmp(subkey, realKey())) {
        bool ok = pkgbreak::setUserDword(subkey, L"AppsUseLightTheme", state.apps);
        return pkgbreak::setUserDword(subkey, L"SystemUsesLightTheme", state.system) && ok;
    }
    HKEY handle = nullptr;
    if (RegCreateKeyExW(root, subkey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &handle, nullptr) != ERROR_SUCCESS) return false;
    bool ok = writeValue(handle, L"AppsUseLightTheme", state.apps);
    ok = writeValue(handle, L"SystemUsesLightTheme", state.system) && ok;
    RegCloseKey(handle);
    return ok;
}
inline Snapshot forMode(Mode mode, const Snapshot& current) {
    if (mode == Mode::Keep) return current;
    int light = mode == Mode::Light ? 1 : 0;
    return {light, light};
}
// "apps,system" with -1 for missing; "" is "nothing remembered".
inline std::wstring format(const Snapshot& state) { return std::to_wstring(state.apps) + L"," + std::to_wstring(state.system); }
inline bool parse(const std::wstring& text, Snapshot& out) {
    auto comma = text.find(L',');
    if (comma == std::wstring::npos) return false;
    auto one = [](const std::wstring& part, int& value) {
        if (part != L"-1" && part != L"0" && part != L"1") return false;
        value = part == L"-1" ? -1 : part == L"1" ? 1 : 0;
        return true;
    };
    Snapshot parsed;
    if (!one(text.substr(0, comma), parsed.apps) || !one(text.substr(comma + 1), parsed.system)) return false;
    out = parsed;
    return true;
}
// Tells every program the colours changed (they repaint without a restart). Waits for slow windows: worker thread only.
// Our own windows hear it first (the core recolours the bar, the flyout its card): the broadcast goes window by window and
// a slow program in front of them made the bar follow a second late (owner, 12.11.2026: "fast").
inline void announce() {
    DWORD_PTR result = 0;
    // The core first (it recolours the bar), then the rest of our windows (the flyout's card).
    for (HWND core = FindWindowW(L"NotNow.Controller", nullptr); core; core = FindWindowExW(nullptr, core, L"NotNow.Controller", nullptr))
        SendMessageTimeoutW(core, WM_SETTINGCHANGE, 0, (LPARAM)L"ImmersiveColorSet", SMTO_ABORTIFHUNG, 300, &result);
    EnumWindows(
        [](HWND w, LPARAM) -> BOOL {
            wchar_t name[64]{};
            GetClassNameW(w, name, 64);
            DWORD_PTR answer = 0;
            if (!wcsncmp(name, L"NotNow.", 7) && wcscmp(name, L"NotNow.Controller"))
                SendMessageTimeoutW(w, WM_SETTINGCHANGE, 0, (LPARAM)L"ImmersiveColorSet", SMTO_ABORTIFHUNG, 300, &answer);
            return TRUE;
        },
        0);
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)L"ImmersiveColorSet", SMTO_ABORTIFHUNG, 2000, &result);
}
// Writes `target` (to the key named by the environment, else the real one) and broadcasts, on a worker thread. A newer
// request replaces one that has not started yet, so quick repeated clicks end on the last one.
inline void applyAsync(const Snapshot& target) {
    struct Slot {
        std::mutex lock;
        Snapshot next;
        bool waiting = false, running = false;
    };
    static Slot slot;
    {
        std::lock_guard<std::mutex> guard(slot.lock);
        slot.next = target;
        slot.waiting = true;
        if (slot.running) return;
        slot.running = true;
    }
    std::thread([] {
        for (;;) {
            Snapshot job;
            {
                std::lock_guard<std::mutex> guard(slot.lock);
                if (!slot.waiting) { slot.running = false; return; }
                job = slot.next;
                slot.waiting = false;
            }
            auto place = key();
            write(HKEY_CURRENT_USER, place.c_str(), job);
            if (place == realKey()) announce(); // a test branch changes nothing the programs show
        }
    }).detach();
}
} // namespace winmode
