#pragma once
// "Show the panel on this screen" (owner, 12.11.2026): the list of monitors without a bar, [appearance] panelOffMonitors.
#include "../src/panel_layout.hpp"
#include "../src/tray_screen.hpp"
template<class Check> void runPanelScreensTests(Check check) {
    using namespace panel;
    auto keys = parseOffMonitors(L"device:\\\\?\\DISPLAY#GSM5B7F#5&1#{e6f07b5f}|gdi:\\\\.\\display2||DEVICE:\\\\?\\display#gsm5b7f#5&1#{E6F07B5F}");
    check(keys.size() == 2 && keys[0] == L"device:\\\\?\\display#gsm5b7f#5&1#{e6f07b5f}" && keys[1] == L"gdi:\\\\.\\display2",
          "screens: the keys are lower-case, empty parts and the same monitor twice are dropped");
    check(parseOffMonitors(formatOffMonitors(keys)) == keys, "screens: the list survives a round trip through the INI text");
    check(parseOffMonitors(L"").empty() && parseOffMonitors(L"|").empty() && formatOffMonitors({}).empty(),
          "screens: every monitor with a bar is an empty list");
    check(offMonitor(keys, L"gdi:\\\\.\\display2") && !offMonitor(keys, L"gdi:\\\\.\\display1") && !offMonitor(keys, L""),
          "screens: a monitor is off only when its key is in the list (an unknown key keeps the bar)");
    // [tray] monitor (tray_screen.hpp): the icons follow the chosen monitor while it is there and has a bar.
    std::vector<std::wstring> connected{L"device:a", L"device:b", L"device:c"}, none;
    check(trayscreen::choose(L"device:b", connected, none, L"device:a") == L"device:b", "tray screen: the chosen monitor holds the icons");
    check(trayscreen::choose(L"", connected, none, L"device:a") == L"device:a", "tray screen: nothing chosen is the primary monitor");
    check(trayscreen::choose(L"device:z", connected, none, L"device:a") == L"device:a", "tray screen: an unplugged monitor gives them to the primary one");
    check(trayscreen::choose(L"device:b", connected, {L"device:b"}, L"device:a") == L"device:a",
          "tray screen: a monitor without a bar gives them to the primary one");
    check(trayscreen::choose(L"device:b", connected, {L"device:a", L"device:b"}, L"device:a") == L"device:c",
          "tray screen: with the primary bar off too, the first monitor that has a bar");
}
