#pragma once
#include "../src/panel_pins.hpp"
template<class Check> void runPanelPinsMergeTests(Check check);
template<class Check> void runPanelPinsTests(Check check) {
    using namespace pins;
    auto list = parse(L"C:\\Apps\\Brave\\brave.exe|shell:AppsFolder\\Microsoft.WindowsCalculator_8wekyb3d8bbwe!App| C:\\Apps\\Brave\\BRAVE.exe |");
    check(list.size() == 2, "pins: empty parts and the same program twice (any letter case) are dropped");
    check(list.size() == 2 && list[0].exe == L"c:\\apps\\brave\\brave.exe" && list[0].aumid.empty(), "pins: an executable path is kept lower-case as the match key");
    check(list.size() == 2 && list[1].aumid == L"Microsoft.WindowsCalculator_8wekyb3d8bbwe!App" && list[1].exe.empty(), "pins: a Store app is matched by its application id");
    check(parse(format(list)).size() == 2 && format(list) == L"C:\\Apps\\Brave\\brave.exe|shell:AppsFolder\\Microsoft.WindowsCalculator_8wekyb3d8bbwe!App", "pins: the list survives a round trip through the INI text");
    check(parse(L"").empty() && parse(L"|||").empty(), "pins: nothing pinned is an empty list");
    check(matches(list[0], L"c:\\apps\\brave\\brave.exe", L"Brave.SomeId"), "pins: a window of the same executable belongs to the pin whatever its application id");
    check(!matches(list[0], L"c:\\apps\\other.exe", L""), "pins: another executable does not");
    check(matches(list[1], L"c:\\windows\\system32\\applicationframehost.exe", L"microsoft.windowscalculator_8wekyb3d8bbwe!app"), "pins: a Store app matches by id in any letter case, not by the frame host that shows it");
    check(!matches(list[1], L"c:\\windows\\system32\\applicationframehost.exe", L"Other.App!App"), "pins: another Store app sharing the frame host is not the pin");
    check(!matches(list[1], L"c:\\windows\\system32\\applicationframehost.exe", L""), "pins: a Store pin without an id on the window never matches by image");
    check(indexOf(list, L"c:\\APPS\\brave\\Brave.exe") == 0 && indexOf(list, L"nothing") == -1, "pins: a target is found without caring for letter case");
    check(targetFor(L"C:\\Apps\\x.exe", L"Vendor.Id") == L"C:\\Apps\\x.exe", "pins: a classic program with a named id is still pinned by its executable");
    check(targetFor(L"C:\\Windows\\ApplicationFrameHost.exe", L"Pkg_abc!App") == L"shell:AppsFolder\\Pkg_abc!App", "pins: a packaged app is pinned by its application id");
    runPanelPinsMergeTests(check);
}
template<class Check> void runPanelPinsMergeTests(Check check) {
    using namespace pins;
    std::vector<Pin> list = parse(L"C:/Apps/a.exe"), seen = parse(L"C:/Apps/a.exe");
    check(!mergeWindowsPins(list, seen, {L"C:/APPS/A.exe"}, false) && list.size() == 1, "pins: a Windows pin already seen changes nothing");
    check(mergeWindowsPins(list, seen, {L"C:/Apps/a.exe", L"C:/Hermes/hermes.exe"}, false) && list.size() == 2 && seen.size() == 2 &&
              list[1].target == L"C:/Hermes/hermes.exe", "pins: a new Windows pin joins the panel at the end and is remembered");
    list.pop_back(); // the user unpins it from the panel
    check(!mergeWindowsPins(list, seen, {L"C:/Hermes/hermes.exe"}, false) && list.size() == 1, "pins: a program unpinned from the panel does not come back");
    std::vector<Pin> empty, none;
    check(mergeWindowsPins(empty, none, {L"C:/Apps/b.exe"}, true) && empty.empty() && none.size() == 1, "pins: the first look only remembers what is pinned in Windows");
    list = parse(L"C:/Apps/c.exe"); seen.clear();
    check(mergeWindowsPins(list, seen, {L"C:/APPS/C.exe"}, false) && list.size() == 1 && seen.size() == 1, "pins: a Windows pin that is already on the panel is not added twice");
}
