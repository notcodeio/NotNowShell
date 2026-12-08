#pragma once
// "Now playing": the pure part (no Win32, unit-tested in tests/media_tests.hpp). media.hpp reads the system media sessions
// (SMTC) and fills a Snapshot; the notification centre card and the panel module only look at the Snapshot.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cwchar>
#include <cwctype>
#include <string>
#include <vector>
namespace media {
enum class Status { None = 0, Stopped, Playing, Paused }; // None: no session at all
enum class Command { PlayPause, Next, Previous };
// What the player of the current session shows and allows.
struct Snapshot {
    Status status = Status::None;
    std::wstring app;             // readable name of the program ("Spotify", "Chrome")
    std::wstring title, artist;
    bool canPlayPause = false, canNext = false, canPrevious = false;
    double position = 0, duration = 0; // seconds, as of `stamp`
    uint64_t stamp = 0;                // FILETIME ticks (100 ns) at which `position` was true
    int artWidth = 0, artHeight = 0;
    std::vector<uint32_t> art; // premultiplied BGRA, artWidth x artHeight, empty without a picture
    bool present() const { return status != Status::None; }
    bool playing() const { return status == Status::Playing; }
    // Equal also in position: a snapshot whose position is off the forecast of this one by more than 2 s (a seek in the player,
    // the same track started again) is a different one, so the window and the panel hear of it.
    bool operator==(const Snapshot& o) const;
};
// Picks the session to show out of `statuses` (as listed by Windows): the first one that is playing, else the one Windows calls
// current (`current`, -1 = none), else the first. -1 when the list is empty.
inline int pick(const std::vector<Status>& statuses, int current) {
    for (size_t i = 0; i < statuses.size(); ++i)
        if (statuses[i] == Status::Playing) return (int)i;
    if (current >= 0 && current < (int)statuses.size()) return current;
    return statuses.empty() ? -1 : 0;
}
// A readable program name out of an application user model id: "Spotify.exe" -> "Spotify", "chrome.exe" -> "Chrome",
// "SpotifyAB.SpotifyMusic_zpdnekdrzrea0!Spotify" -> "Spotify", "Microsoft.ZuneMusic_8wekyb3d8bbwe!Microsoft.ZuneMusic" -> "ZuneMusic".
inline std::wstring prettyApp(std::wstring id) {
    if (id.empty()) return id;
    if (auto bang = id.find(L'!'); bang != std::wstring::npos) id = id.substr(bang + 1);
    else if (auto underscore = id.find(L'_'); underscore != std::wstring::npos) id = id.substr(0, underscore);
    if (auto slash = id.find_last_of(L"\\/"); slash != std::wstring::npos) id = id.substr(slash + 1);
    if (id.size() > 4 && !_wcsicmp(id.c_str() + id.size() - 4, L".exe")) id.resize(id.size() - 4);
    if (auto dot = id.find_last_of(L'.'); dot != std::wstring::npos && dot + 1 < id.size()) id = id.substr(dot + 1);
    // An id that is only a hash (Windows hands out "308046B0AF4A39CB" for some apps) is no name: show nothing.
    if (id.size() >= 8 && std::all_of(id.begin(), id.end(), [](wchar_t c) { return (c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'F') || (c >= L'a' && c <= L'f'); }))
        return L"";
    if (!_wcsicmp(id.c_str(), L"msedge")) return L"Edge";
    if (!_wcsicmp(id.c_str(), L"vlc")) return L"VLC";
    if (!id.empty()) id[0] = (wchar_t)std::towupper(id[0]);
    return id;
}
// "3:07", "1:02:09"; negative or absurd values read as 0:00.
inline std::wstring timeText(double seconds) {
    if (!(seconds > 0) || seconds > 99.0 * 3600) seconds = 0;
    long total = (long)seconds, h = total / 3600, m = total / 60 % 60, s = total % 60;
    wchar_t text[32];
    if (h) swprintf(text, 32, L"%ld:%02ld:%02ld", h, m, s);
    else swprintf(text, 32, L"%ld:%02ld", m, s);
    return text;
}
// The position now: `position` moves on with the clock while the track plays (Windows reports it only when it changes).
inline double positionAt(const Snapshot& s, uint64_t nowStamp) {
    double position = s.position;
    if (s.playing() && s.stamp && nowStamp > s.stamp) position += (double)(nowStamp - s.stamp) / 1e7;
    if (s.duration > 0) position = std::min(position, s.duration);
    return std::max(0.0, position);
}
inline bool Snapshot::operator==(const Snapshot& o) const {
    return status == o.status && app == o.app && title == o.title && artist == o.artist && canPlayPause == o.canPlayPause &&
           canNext == o.canNext && canPrevious == o.canPrevious && duration == o.duration && artWidth == o.artWidth &&
           artHeight == o.artHeight && art == o.art && std::abs(positionAt(*this, o.stamp) - positionAt(o, o.stamp)) <= 2.0;
}
// 0..1 of the track that has been played (0 when the length is unknown).
inline float progress(const Snapshot& s, uint64_t nowStamp) {
    if (!(s.duration > 0)) return 0.f;
    return (float)std::clamp(positionAt(s, nowStamp) / s.duration, 0.0, 1.0);
}
// Where the player lives (`[media] mode=`): an icon among the panel icons with a flyout, or nowhere.
enum class Placement { Icon, Off };
// The mini player in the middle of the panel (`center`) was removed on 22.10.2026 (owner decision): an INI that still says
// so gets the tray icon, like anything else that is not `off`.
inline Placement parsePlacement(const std::wstring& text) {
    return !_wcsicmp(text.c_str(), L"off") ? Placement::Off : Placement::Icon;
}
// "Artist — Title", or just the title; the tooltip of the panel module.
inline std::wstring headline(const Snapshot& s) {
    if (s.title.empty()) return s.app;
    return s.artist.empty() ? s.title : s.artist + L" — " + s.title;
}
// The line drawn as the track name: the title, or the program when the title is empty. Nothing, when no session.
inline std::wstring coverTitle(const Snapshot& s) {
    if (!s.present()) return L"";
    return s.title.empty() ? s.app : s.title;
}
// True when the cover or the captions the card draws would change. The seek bar is not part of this.
inline bool coverChanged(const Snapshot& a, const Snapshot& b) {
    if (a.present() != b.present()) return true;
    if (!a.present()) return false;
    return coverTitle(a) != coverTitle(b) || a.artist != b.artist || a.artWidth != b.artWidth || a.artHeight != b.artHeight || a.art != b.art;
}
// The snapshot the card keeps. A new picture of the same track must not pull the seek bar backwards: while the names
// stay and the new position is at most 2 s behind the forecast, the further position wins. A different track takes
// the new position at once (the bar is not part of the dissolve).
inline Snapshot adopt(const Snapshot& current, Snapshot next) {
    if (current.present() && next.present() && current.title == next.title && current.artist == next.artist && current.app == next.app) {
        uint64_t now = next.stamp ? next.stamp : current.stamp;
        double kept = positionAt(current, now), reported = positionAt(next, now);
        if (kept > reported && kept - reported <= 2.0) {
            next.position = current.position;
            next.stamp = current.stamp;
        }
    }
    return next;
}
// Cover and captions dissolve over 180 ms (the open token). `progress` 0 is the previous track, 1 is the new one.
// `shown()` is how much of the new cover and captions is visible (ease-out cubic, the same curve as motion::ease).
// Reduced motion finishes at 1 immediately.
struct CoverCrossfade {
    static constexpr float Duration = .18f;
    float progress = 1.f;
    void begin(bool reduced) { progress = reduced ? 1.f : 0.f; }
    bool moving() const { return progress < 1.f; }
    float shown() const {
        float t = progress < 0.f ? 0.f : progress > 1.f ? 1.f : progress;
        float u = 1.f - t;
        return 1.f - u * u * u;
    }
    bool step(float dt, bool reduced, float duration = Duration) {
        if (reduced || !(duration > 0.f)) {
            progress = 1.f;
            return false;
        }
        if (progress >= 1.f) return false;
        progress += dt / duration;
        if (progress >= 1.f) {
            progress = 1.f;
            return false;
        }
        return true;
    }
};
} // namespace media
