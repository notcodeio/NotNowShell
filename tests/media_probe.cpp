// Run by hand: prints what the system media controls (SMTC) report right now. `media_probe.exe [--toggle]` also sends PlayPause.
#include "../src/media.hpp"
#include <cstdio>
int wmain(int argc, wchar_t** argv) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    media::Reader reader;
    media::Snapshot s;
    bool ok = reader.read(s, 128);
    wprintf(L"read=%d status=%d app=[%ls] title=[%ls] artist=[%ls]\n", ok, (int)s.status, s.app.c_str(), s.title.c_str(), s.artist.c_str());
    wprintf(L"can: play=%d next=%d prev=%d  pos=%.1f dur=%.1f  art=%dx%d\n", s.canPlayPause, s.canNext, s.canPrevious, s.position, s.duration, s.artWidth, s.artHeight);
    if (argc > 1 && !wcscmp(argv[1], L"--toggle")) wprintf(L"sent=%d\n", reader.send(media::Command::PlayPause));
    Sleep(500);
    reader.read(s, 0);
    wprintf(L"after: status=%d\n", (int)s.status);
    return 0;
}
