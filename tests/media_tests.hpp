#pragma once
// Unit checks for media_model.hpp (which session is shown, names, times, progress).
#include "../src/media_model.hpp"
template <class Check> void runMediaTests(Check check) {
    using namespace media;
    check(pick({}, -1) == -1, "no media session: nothing to pick");
    check(pick({Status::Paused, Status::Playing, Status::Playing}, 0) == 1, "the first playing session wins over the current one");
    check(pick({Status::Paused, Status::Stopped}, 1) == 1, "without a playing session Windows' current one is shown");
    check(pick({Status::Paused, Status::Stopped}, -1) == 0 && pick({Status::Paused}, 7) == 0, "a missing or bad current session falls back to the first");
    check(prettyApp(L"Spotify.exe") == L"Spotify" && prettyApp(L"chrome.exe") == L"Chrome", "program names come from the exe");
    check(prettyApp(L"SpotifyAB.SpotifyMusic_zpdnekdrzrea0!Spotify") == L"Spotify", "a Store id gives the app name after the bang");
    check(prettyApp(L"Microsoft.ZuneMusic_8wekyb3d8bbwe!Microsoft.ZuneMusic") == L"ZuneMusic", "a dotted Store name keeps its last part");
    check(prettyApp(L"308046B0AF4A39CB") == L"" && prettyApp(L"deadbeef.exe") == L"", "a bare hash id is never shown as a name");
    check(prettyApp(L"msedge.exe") == L"Edge" && prettyApp(L"") == L"", "Edge reads as Edge, an empty id as nothing");
    check(timeText(0) == L"0:00" && timeText(187.9) == L"3:07" && timeText(3729) == L"1:02:09", "track times read as m:ss and h:mm:ss");
    check(timeText(-5) == L"0:00" && timeText(1e12) == L"0:00", "absurd times read as 0:00");
    Snapshot s;
    check(!s.present() && !s.playing() && s.status == Status::None, "an empty snapshot shows no player");
    s.status = Status::Playing;
    s.position = 10;
    s.duration = 100;
    s.stamp = 1000000000ull;
    check(positionAt(s, s.stamp + 50000000ull) == 15.0, "a playing track moves on with the clock");
    check(positionAt(s, s.stamp + 5000000000ull) == 100.0, "the position stops at the end of the track");
    check(positionAt(s, s.stamp - 1) == 10.0, "a clock behind the stamp does not move the position back");
    s.status = Status::Paused;
    check(positionAt(s, s.stamp + 50000000ull) == 10.0, "a paused track stays where it is");
    check(progress(s, s.stamp) == .1f && progress(Snapshot{}, 0) == 0.f, "progress is the played share, 0 without a length");
    s.title = L"Song";
    check(headline(s) == L"Song", "no artist: the headline is the title");
    s.artist = L"Band";
    s.app = L"Spotify";
    check(headline(s) == L"Band — Song", "artist and title make the headline");
    s.title.clear();
    check(headline(s) == L"Spotify", "no title: the program name");
    check(parsePlacement(L"icon") == Placement::Icon && parsePlacement(L"") == Placement::Icon && parsePlacement(L"junk") == Placement::Icon, "the player is an icon by default");
    check(parsePlacement(L"off") == Placement::Off && parsePlacement(L"OFF") == Placement::Off, "off is chosen by name");
    check(parsePlacement(L"center") == Placement::Icon && parsePlacement(L"Center") == Placement::Icon, "the removed mini player (center) falls back to the icon");
    Snapshot a, b;
    a.status = b.status = Status::Playing;
    check(a == b, "equal snapshots compare equal");
    b.title = L"x";
    check(!(a == b), "a changed title makes a new snapshot");
    a = b;
    b.position = 1.5;
    check(a == b, "a small drift of the position is not a change");
    b.position = 5;
    check(!(a == b), "a seek (position far from the forecast) is a new snapshot, so the window hears of it");
    a.status = b.status = Status::Playing;
    a.position = 10;
    a.stamp = 1000000000ull;
    b.position = 15;
    b.stamp = a.stamp + 50000000ull; // five seconds later, five seconds further: as forecast
    check(a == b, "a track that simply played on is not a change");
    b.position = 40;
    check(!(a == b), "a jump forward while playing is a change");
}
