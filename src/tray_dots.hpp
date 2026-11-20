#pragma once
// A program closed to the tray has no window, so a pinned button for it cannot show the program's own badge. What it
// still has is its tray icon, and messengers redraw that icon when something new arrives. Two signs light the dot:
//  - a small red badge on the picture (Telegram and most messengers draw their unread count that way): the program may
//    even have started with unread messages, so no quiet picture was ever seen;
//  - a picture different from the quiet one, the first picture seen without a red badge (for badges of another colour).
// A red picture that fills most of the icon is the program's own logo, not a badge, and is ignored.
// The tray publishes the answer as a property named after the program on its window, the panel reads it.
// Pure rules, covered by unit tests; the Windows parts (picture read, property) are in tray_icons.hpp and panel_taskbuttons.hpp.
#include <cstddef>
#include <cstdint>
#include <string>
namespace traydots {
struct Watch {
    bool known = false, badge = false;
    uint64_t calm = 0, now = 0;
};
// FNV-1a over the picture's bytes.
inline uint64_t hash(const uint8_t* bytes, size_t count) {
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < count; ++i) h = (h ^ bytes[i]) * 1099511628211ull;
    return h;
}
// `count` BGRA pixels: is a small part of them (2..30 %) clearly red, like an unread-count badge?
inline bool redBadge(const uint8_t* bgra, size_t count) {
    size_t red = 0;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t* p = bgra + i * 4;
        if (p[2] >= 190 && p[1] <= 80 && p[0] <= 80) ++red;
    }
    return count && red * 100 >= count * 2 && red * 100 <= count * 30;
}
inline void see(Watch& w, uint64_t picture, bool badge) {
    if (!w.known && !badge) {
        w.known = true;
        w.calm = picture;
    }
    w.now = picture;
    w.badge = badge;
}
inline bool lit(const Watch& w) { return w.badge || (w.known && w.now != w.calm); }
// "C:\Apps\Telegram.exe" or "Telegram.exe" -> "NotNow.TrayDot.telegram.exe"; "" when there is no program name.
inline std::wstring property(const std::wstring& exe) {
    auto slash = exe.find_last_of(L"\\/");
    std::wstring name = slash == std::wstring::npos ? exe : exe.substr(slash + 1);
    if (name.empty()) return L"";
    for (auto& c : name)
        if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
    if (name.size() > 120) name.resize(120); // a window property name is an atom: bounded
    return L"NotNow.TrayDot." + name;
}
} // namespace traydots
