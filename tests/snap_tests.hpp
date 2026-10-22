#pragma once
// Unit checks for snap.hpp (which Snap switches are turned off and given back) and its place in the recovery journal.
// The fake store (SHELLARCHY_FAKE_SNAP) keeps every check away from the Snap settings of the machine.
#include "../src/recovery_journal.hpp"
#include "../src/snap.hpp"

template <class Check> void runSnapTests(Check check) {
    using snap::Values;
    const int A = snap::Absent, U = snap::Unknown;
    // ---- planning
    auto off = snap::planOff({1, A, 1, 0});
    check(off == Values{0, 0, 0, U}, "turning Snap off writes every switch that is on or missing, and leaves one that is off");
    check(!snap::planOff({0, 0, 0, 0}).any(), "Snap that is already off needs no write");
    check(snap::planOff({U, A, U, U}) == Values{U, 0, U, U}, "a switch that cannot be read is never written");
    check(snap::planBack({1, A, 1, 0}, {0, 0, 0, 0}) == Values{1, A, 1, U}, "giving back restores what was on and deletes what was missing");
    check(!snap::planBack({0, 0, 0, 0}, {0, 0, 0, 0}).any(), "a switch that was off before stays off");
    check(snap::planBack({1, A, 1, 0}, {0, 1, 0, 0}) == Values{1, U, 1, U}, "a switch the user changed meanwhile is not overwritten");
    check(!snap::planBack({1, A, 1, 0}, {1, A, 1, 0}).any(), "giving back twice changes nothing more");
    check(!snap::planBack({U, U, U, U}, {0, 0, 0, 0}).any(), "an unknown original is never written");

    // ---- the fake store
    wchar_t temp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp);
    auto store = std::wstring(temp) + L"aui-snap-unit-" + std::to_wstring(GetCurrentProcessId()) + L".ini";
    DeleteFileW(store.c_str());
    SetEnvironmentVariableW(L"SHELLARCHY_FAKE_SNAP", store.c_str());
    check(snap::read() == Values{1, A, A, A}, "an empty fake store reads as Windows' defaults");
    snap::write({1, 1, A, 0});
    bool done = false;
    auto before = snap::off(&done);
    check(done && before == Values{1, 1, A, 0} && snap::read() == Values{0, 0, 0, 0}, "off() returns the original and turns every switch off");
    check(snap::back(before) && snap::read() == Values{1, 1, A, 0}, "back() restores the original, a missing value is deleted again");
    check(snap::back(before), "back() is idempotent");
    DeleteFileW(store.c_str());
    SetEnvironmentVariableW(L"SHELLARCHY_FAKE_SNAP", nullptr);

    // ---- the journal
    journal::State s;
    s.pid = 4242;
    s.started = 77;
    s.snap = {1, A, 1, 0};
    s.snapChanged = true;
    journal::State back;
    check(journal::parse(journal::serialize(s), back) && back.snapChanged && back.snap == s.snap, "the journal keeps the original Snap switches");
    check(journal::needsRestore(back), "Snap that is off makes a journal worth restoring");
    back.snapChanged = false;
    check(!journal::needsRestore(back), "Snap given back leaves nothing to restore");
    journal::State plain;
    plain.pid = 1;
    check(journal::parse(journal::serialize(plain), back) && !back.snapChanged && !back.snap.any(), "a journal without Snap data has none");
    // A journal written before Snap existed (no snap lines) still reads.
    std::string old = "Shellarchy-journal 1\npid=9\nstarted=3\ntaskbar=2\ntaskbarChanged=1\ntrayTaken=0\n";
    old += "check=" + journal::hex(journal::hash(old.substr(0, old.size()))) + "\n";
    check(journal::parse(old, back) && back.taskbarChanged && !back.snapChanged, "a journal of an older version without Snap lines still reads");
    auto text = journal::serialize(s);
    text.replace(text.find("snap="), 5, "snaq=");
    check(!journal::parse(text, back), "an edited Snap line fails the checksum");
}
