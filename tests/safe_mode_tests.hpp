#pragma once
// Unit checks for safe_mode.hpp: which mode a start uses, the crash history and the session file.
#include "../src/safe_mode.hpp"

template <class Check> void runSafeModeTests(Check check) {
    using namespace safemode;
    const unsigned long long now = 100000;
    History none, two, three, old;
    two.crashes = {now - 100, now - 50};
    three.crashes = {now - 300, now - 100, now - 50};
    old.crashes = {now - 5000, now - 4000, now - 3000}; // all outside the 10 minute window
    Request normal;
    normal.offerAllowed = true;
    // ---- the decision
    check(decide(normal, none, now) == Mode::Normal, "a plain start is a normal start");
    Request flagged = normal;
    flagged.flag = true;
    check(decide(flagged, none, now) == Mode::Safe, "--safe starts safe mode");
    Request shifted = normal;
    shifted.shift = true;
    check(decide(shifted, none, now) == Mode::Safe, "Shift held at start starts safe mode");
    check(decide(normal, two, now) == Mode::Normal, "two crashes are not enough to offer safe mode");
    check(decide(normal, three, now) == Mode::Ask, "three crashes within ten minutes make the offer");
    check(decide(normal, old, now) == Mode::Normal, "crashes older than ten minutes do not count");
    Request quiet = normal;
    quiet.offerAllowed = false;
    check(decide(quiet, three, now) == Mode::Normal, "an explicit --config run (developers, tests) is never offered safe mode");
    check(decide(quiet, three, now) == Mode::Normal && decide({true, false, false, false, true}, three, now) == Mode::Safe,
          "but --safe still works there");
    Request leave = flagged;
    leave.forceNormal = true;
    check(decide(leave, three, now) == Mode::Normal, "--no-safe (the exit restart) wins over everything");
    Request shell = flagged;
    shell.overlay = false;
    check(decide(shell, three, now) == Mode::Normal, "the standalone shell and hot swap have no safe mode");
    // ---- the history
    History h;
    for (int i = 0; i < 12; ++i) addCrash(h, 1000 + i);
    check(h.crashes.size() == 8 && h.crashes.back() == 1011 && h.crashes.front() == 1004, "the history keeps the 8 newest crashes");
    addCrash(h, 1000 + 7200);
    check(h.crashes.size() == 1, "crashes more than an hour old are forgotten");
    check(recentCrashes(three, now) == 3 && recentCrashes(three, now + 400) == 2 && recentCrashes(three, now + 2000) == 0,
          "crashes age out of the window");
    check(recentCrashes(three, now - 400) == 0, "entries from the future (clock change) do not count");
    // ---- the session file
    Session session;
    session.history = three;
    session.pid = 4242;
    session.created = 133000000000000000ull;
    auto text = serialize(session);
    auto back = parse(text);
    check(back.history.crashes == three.crashes && back.pid == 4242 && back.created == session.created, "the session file round-trips");
    Session idle;
    idle.history = two;
    check(parse(serialize(idle)).pid == 0 && parse(serialize(idle)).history.crashes == two.crashes, "no running entry when the run ended cleanly");
    auto damaged = parse("Shellarchy-session 1\ncrash 12x\ncrash 77\nrunning abc def\nrunning 12 34\ngarbage\ncrash \n");
    check(damaged.history.crashes == std::vector<unsigned long long>{77} && damaged.pid == 12 && damaged.created == 34,
          "a damaged line is skipped, the rest is used");
    check(parse("").history.crashes.empty() && parse("").pid == 0, "an empty file is an empty history");
    std::string flood = "Shellarchy-session 1\n";
    for (int i = 0; i < 500; ++i) flood += "crash " + std::to_string(i) + "\n";
    check(parse(flood).history.crashes.size() == 64, "a huge file cannot grow the history without limit");
    // ---- files and processes
    wchar_t temp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp);
    auto path = std::wstring(temp) + L"aui-safe-unit-" + std::to_wstring(GetCurrentProcessId()) + L".session";
    check(safemode::store(path, session) && safemode::load(path).pid == 4242 && safemode::load(path).history.crashes == three.crashes, "the session file is written and read back");
    session.pid = 0;
    check(safemode::store(path, session) && safemode::load(path).pid == 0, "a rewrite replaces it");
    DeleteFileW(path.c_str());
    check(safemode::load(path).pid == 0 && safemode::load(path).history.crashes.empty(), "a missing file is an empty session");
    check(alive(GetCurrentProcessId(), createdOfSelf()) && !alive(GetCurrentProcessId(), createdOfSelf() + 1),
          "a running process is alive, the same pid with another start time is not");
    check(!alive(0xFFFFFFF0u, 0), "a pid that does not exist is not alive");
    SetEnvironmentVariableW(L"SHELLARCHY_SAFE", nullptr);
    check(!active(), "safe mode is off without the environment variable");
    SetEnvironmentVariableW(L"SHELLARCHY_SAFE", L"1");
    check(active(), "the environment variable the core sets turns it on for the modules");
    SetEnvironmentVariableW(L"SHELLARCHY_SAFE", nullptr);
}
