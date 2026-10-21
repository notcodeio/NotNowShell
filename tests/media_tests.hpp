#pragma once
// Unit checks for media_model.hpp (which session is shown, names, times, progress).
#include "../src/media_model.hpp"
#include "../src/panel_layout.hpp"
template <class Check> void runMediaTests(Check check) {
    using namespace media;
    check(pick({}, -1) == -1, "no media session: nothing to pick");
    check(pick({Status::Paused, Status::Playing, Status::Playing}, 0) == 1, "the first playing session wins over the current one");
    check(pick({Status::Paused, Status::Stopped}, 1) == 1, "without a playing session Windows' current one is shown");
    check(pick({Status::Paused, Status::Stopped}, -1) == 0 && pick({Status::Paused}, 7) == 0, "a missing or bad current session falls back to the first");
    check(prettyApp(L"Spotify.exe") == L"Spotify" && prettyApp(L"chrome.exe") == L"Chrome", "program names come from the exe");
    check(prettyApp(L"SpotifyAB.SpotifyMusic_zpdnekdrzrea0!Spotify") == L"Spotify", "a Store id gives the app name after the bang");
    check(prettyApp(L"Microsoft.ZuneMusic_8wekyb3d8bbwe!Microsoft.ZuneMusic") == L"ZuneMusic", "a dotted Store name keeps its last part");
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
    check(parsePlacement(L"icon", false) == Placement::Icon && parsePlacement(L"", false) == Placement::Icon && parsePlacement(L"junk", false) == Placement::Icon, "the player is an icon by default");
    check(parsePlacement(L"Center", false) == Placement::Center && parsePlacement(L"off", false) == Placement::Off, "center and off are chosen by name");
    check(parsePlacement(L"center", true) == Placement::Icon && parsePlacement(L"off", true) == Placement::Off, "a vertical panel has no middle: the icon is used");
    Snapshot k1, k2;
    k1.app = k2.app = L"Brave";
    k1.title = L"A";
    k2.title = L"B";
    check(trackKey(k1) != trackKey(k2) && trackKey(k1) == trackKey(k1), "a closed player stays away until the track changes");
    {   // the mini player sits in the middle of the bar, the window icons stop before it
        panel::Metrics m;
        m.width = 1920;
        m.height = 46;
        m.tasks = 40;
        m.tray = 200;
        auto without = panel::compute(m);
        m.media = 290;
        auto with = panel::compute(m);
        check(IsRectEmpty(&without.media) && !IsRectEmpty(&with.media), "the mini player appears only when asked for");
        check(std::abs((with.media.left + with.media.right) / 2 - 960) <= 1 && with.media.right - with.media.left == 290, "the mini player is centred on the bar");
        check(with.tasks.back().right <= with.media.left, "window icons stop before the mini player");
        auto parts = panel::mediaParts(with.media, 96);
        check(parts.cover.right <= parts.text.left && parts.text.right <= parts.previous.left && parts.previous.right <= parts.play.left && parts.play.right <= parts.next.left && parts.next.right <= parts.close.left && parts.close.right <= with.media.right, "the parts of the mini player do not overlap");
        m.width = 700;
        auto narrow = panel::compute(m);
        check(IsRectEmpty(&narrow.media), "a bar too narrow for it drops the mini player");
    }
    Snapshot a, b;
    a.status = b.status = Status::Playing;
    check(a == b, "equal snapshots compare equal");
    b.title = L"x";
    check(!(a == b), "a changed title makes a new snapshot");
    a = b;
    b.position = 5;
    check(a == b, "the moving position alone is not a change");
}
