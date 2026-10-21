#pragma once
// Gives back what the journal (recovery_journal.hpp) lists: Explorer's taskbar state, the work areas of monitors we cut,
// the tray takeover. Used by the recovery watcher after the core is gone, by the next start when it finds a journal whose
// owner died (the watcher itself may not have survived, for example a power cut), and by `--recover`.
// The core never calls restoreJournal on its UI thread directly: healBounded gives up waiting after a limit.
#include "recovery_journal.hpp"
#include "taskbar.hpp"
#include "workarea.hpp"
namespace recovery {
struct Outcome {
    bool found = false;       // a readable journal was there
    bool taskbar = false;     // Explorer's taskbar state was written back
    int workAreas = 0;        // monitors whose work area was written back
    bool snap = false;        // Windows' Snap switches were given back
    bool rebroadcast = false; // TaskbarCreated was sent
    bool leftover = false;    // something could not be given back: it stays in the journal
    bool timedOut = false;    // healBounded stopped waiting; the restore goes on in the background
};
inline void announceTaskbar() {
    PostMessageW(HWND_BROADCAST, RegisterWindowMessageW(L"TaskbarCreated"), 0, 0); // posted: a hung window cannot stall the caller
}
// Another program's window flush against the band: an appbar of its own reserves that strip, it is not ours to give back.
inline bool foreignAppbarIn(const journal::Box& band) {
    struct Search {
        journal::Box band;
        bool found = false;
    } search{band};
    EnumWindows(
        [](HWND window, LPARAM value) -> BOOL {
            auto s = (Search*)value;
            DWORD pid = 0;
            GetWindowThreadProcessId(window, &pid);
            RECT r;
            if (pid == GetCurrentProcessId() || !IsWindowVisible(window) || !GetWindowRect(window, &r)) return TRUE;
            if (journal::fillsBand(journal::box(r), s->band)) {
                s->found = true;
                return FALSE;
            }
            return TRUE;
        },
        (LPARAM)&search);
    return search.found;
}
// Writes the flags until Explorer reports them back (a taskbar that is busy right now misses the first message).
inline bool ensureTaskbar(int flags) {
    const int mask = ABS_AUTOHIDE | ABS_ALWAYSONTOP;
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (taskbar::set(flags, true)) {
            taskbar::reveal();
            int now = taskbar::state();
            if (now >= 0 && (now & mask) == (flags & mask)) return true;
        }
        Sleep(200);
    }
    return false;
}
// `expectPid` (non-zero): only a journal of that owner, so a watcher cannot undo what a newer core has set up.
// The lock is held only to read and to settle the file, not across the calls to Explorer (they can take seconds):
// a new core that stopped waiting for this restore must be able to begin its own journal meanwhile (see settle()).
inline Outcome restoreJournal(const std::wstring& file, DWORD expectPid, bool notify) {
    Outcome outcome;
    journal::State s;
    {
        journal::Lock lock(file);
        if (journal::read(file, s) != journal::Load::Ok) return outcome;
    }
    if (expectPid && s.pid != expectPid) return outcome;
    outcome.found = true;
    if (s.taskbarChanged && s.taskbar >= 0 && ensureTaskbar(s.taskbar)) {
        s.taskbarChanged = false;
        outcome.taskbar = true;
        Sleep(150); // Explorer reserves its own area again on a visible taskbar: compare after it did
    }
    auto monitors = workarea::all();
    std::vector<journal::Current> now;
    for (auto& m : monitors) now.push_back({m.device, journal::box(m.bounds), journal::box(m.work)});
    std::vector<std::string> handled;
    for (auto& step : journal::planWork(s, now, &handled))
        for (auto& m : monitors) {
            if (m.device != step.device) continue;
            if (step.unknown) { // the screen changed since: only widen a thin band nobody else reserves
                journal::Box band;
                if (!journal::bandOf(journal::box(m.bounds), journal::box(m.work), band) || foreignAppbarIn(band)) {
                    handled.push_back(step.device);
                    break;
                }
            }
            if (workarea::set(m, journal::rect(step.target), notify)) {
                workarea::Monitor again;
                for (auto& n : workarea::all())
                    if (n.device == m.device) again = n;
                if (journal::box(again.work) == step.target) {
                    handled.push_back(step.device);
                    ++outcome.workAreas;
                }
            }
            break;
        }
    for (auto& device : handled)
        if (auto m = journal::find(s, device)) m->cut = false;
    if (s.snapChanged) {
        if (snap::back(s.snap)) {
            s.snapChanged = false;
            outcome.snap = true;
        }
    }
    if (s.trayTaken) {
        announceTaskbar();
        s.trayTaken = false;
        outcome.rebroadcast = true;
    }
    // Something that did not go back (Explorer not running) stays in the file: the next start takes it over.
    outcome.leftover = journal::needsRestore(s);
    journal::settle(file, s);
    return outcome;
}
// No journal, but a thin strip is missing from the work area of a monitor: a run of an older version or a lost file.
// Not guessing means: only when nobody else could own the strip (no visible Explorer taskbar, no appbar window there).
inline int healUnknown() {
    int taskbarFlags = taskbar::state();
    if (taskbarFlags >= 0 && !taskbar::hidden(taskbarFlags)) return 0; // a docked Windows taskbar explains the strip
    int fixed = 0;
    for (auto& m : workarea::all()) {
        journal::Box band;
        if (!journal::bandOf(journal::box(m.bounds), journal::box(m.work), band) || foreignAppbarIn(band)) continue;
        if (workarea::set(m, m.bounds, true)) ++fixed;
    }
    return fixed;
}
// Start of the core, before it changes anything. `cutting`: this configuration cuts the work area itself.
inline Outcome healStale(const std::wstring& file, bool cutting) {
    Outcome outcome;
    journal::State s;
    auto load = journal::read(file, s);
    if (load == journal::Load::Ok) {
        if (journal::ownerAlive(s)) return outcome;
        return restoreJournal(file, 0, true); // a leftover stays in the file; begin() takes it over
    }
    if (load == journal::Load::Corrupt) journal::remove(file);
    if (cutting) outcome.workAreas += healUnknown();
    return outcome;
}
struct HealJob {
    std::wstring file;
    bool cutting;
    Outcome outcome;
    HANDLE done;
    LONG references;
};
inline void releaseJob(HealJob* job) {
    if (InterlockedDecrement(&job->references) == 0) {
        CloseHandle(job->done);
        delete job;
    }
}
// A broadcast to a hung window or an Explorer that does not answer can take seconds: the start waits `limit` at most.
inline Outcome healBounded(const std::wstring& file, bool cutting, DWORD limit = 6000) {
    auto job = new HealJob{file, cutting, {}, CreateEventW(nullptr, TRUE, FALSE, nullptr), 2};
    auto thread = CreateThread(
        nullptr, 0,
        [](void* value) -> DWORD {
            auto j = (HealJob*)value;
            j->outcome = healStale(j->file, j->cutting);
            SetEvent(j->done);
            releaseJob(j);
            return 0;
        },
        job, 0, nullptr);
    Outcome outcome;
    if (!thread) {
        releaseJob(job);
        releaseJob(job);
        return outcome;
    }
    CloseHandle(thread);
    if (WaitForSingleObject(job->done, limit) == WAIT_OBJECT_0) outcome = job->outcome;
    else outcome.timedOut = true;
    releaseJob(job);
    return outcome;
}
} // namespace recovery
