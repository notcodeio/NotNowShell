#pragma once
// Journal of the system state NotNow Shell changes and must give back: Explorer's taskbar state (auto-hide), the work area
// of a monitor cut by our own panel, and the Shell_TrayWnd takeover (applications need a TaskbarCreated broadcast to
// come back to Explorer's tray). The file is written BEFORE the change and removed once everything is back.
// Whoever finds it with a dead owner (the recovery watcher after a crash, the next start after a power loss) restores
// the listed state. Every restore step is idempotent: running it twice, or from two processes, changes nothing more.
//
// The first half is pure (format, checksum, planning: unit-tested). The second half is file and process plumbing.
// File format: ASCII lines `key=value`, the last line `check=<FNV-1a of every byte before it>`. A file torn by a
// power cut fails the checksum and is treated as absent. Replacement is atomic (temporary file + MoveFileEx).
#include "common.hpp"
#include "snap.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>
namespace journal {
struct Box {
    long left = 0, top = 0, right = 0, bottom = 0;
    bool operator==(const Box& o) const {
        return left == o.left && top == o.top && right == o.right && bottom == o.bottom;
    }
    bool operator!=(const Box& o) const { return !(*this == o); }
};
inline Box box(const RECT& r) {
    return {r.left, r.top, r.right, r.bottom};
}
inline RECT rect(const Box& b) {
    return {b.left, b.top, b.right, b.bottom};
}
struct Monitor {
    std::string device; // \\.\DISPLAYn, narrowed (see narrow())
    Box bounds;         // rcMonitor when the area was cut
    Box original;       // rcWork before our first change
    Box ours;           // the rectangle we wrote
    bool cut = false;   // true while the area is ours to give back
};
struct State {
    DWORD pid = 0;         // owner (the core process)
    ULONGLONG started = 0; // its creation time: a reused pid is not the owner
    int taskbar = -1;      // ABS_* flags of Explorer's taskbar before we touched it, -1 unknown
    bool taskbarChanged = false;
    snap::Values snap;      // Windows' Snap switches before we turned them off (snap.hpp)
    bool snapChanged = false;
    bool trayTaken = false; // our Shell_TrayWnd stands in for Explorer's: TaskbarCreated is due after we are gone
    std::vector<Monitor> monitors;
};
inline std::string narrow(const wchar_t* text) {
    std::string out;
    for (; text && *text; ++text) out += (*text > 32 && *text < 127 && *text != L'|' && *text != L'=') ? (char)*text : '_';
    return out;
}
inline uint64_t hash(const std::string& text) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : text) h = (h ^ c) * 1099511628211ull;
    return h;
}
inline std::string hex(uint64_t value) {
    char text[24];
    snprintf(text, sizeof(text), "%016llx", (unsigned long long)value);
    return text;
}
inline std::string boxText(const Box& b) {
    return std::to_string(b.left) + "," + std::to_string(b.top) + "," + std::to_string(b.right) + "," + std::to_string(b.bottom);
}
inline bool parseBox(const std::string& text, Box& out) {
    long v[4];
    const char* p = text.c_str();
    for (int i = 0; i < 4; ++i) {
        char* end = nullptr;
        v[i] = strtol(p, &end, 10);
        if (end == p || (i < 3 && *end != ',') || (i == 3 && *end)) return false;
        p = end + 1;
    }
    out = {v[0], v[1], v[2], v[3]};
    return true;
}
inline std::string serialize(const State& s) {
    std::string text = "NotNow-journal 1\n";
    text += "pid=" + std::to_string(s.pid) + "\n";
    text += "started=" + std::to_string(s.started) + "\n";
    text += "taskbar=" + std::to_string(s.taskbar) + "\n";
    text += std::string("taskbarChanged=") + (s.taskbarChanged ? "1" : "0") + "\n";
    text += "snap=" + std::to_string(s.snap.arranging) + "|" + std::to_string(s.snap.flyout) + "|" + std::to_string(s.snap.bar) + "|" +
            std::to_string(s.snap.assist) + "\n";
    text += std::string("snapChanged=") + (s.snapChanged ? "1" : "0") + "\n";
    text += std::string("trayTaken=") + (s.trayTaken ? "1" : "0") + "\n";
    for (auto& m : s.monitors)
        text += "monitor=" + m.device + "|" + boxText(m.bounds) + "|" + boxText(m.original) + "|" + (m.cut ? "cut" : "free") +
                "|" + boxText(m.ours) + "\n";
    return text + "check=" + hex(hash(text)) + "\n";
}
// False for anything that is not a complete journal (empty, torn, edited, foreign).
inline bool parse(const std::string& text, State& out) {
    const std::string header = "NotNow-journal 1\n", legacyHeader = "Shellarchy-journal 1\n", tail = "check=";
    auto at = text.rfind("\n" + tail);
    bool legacy = text.compare(0, legacyHeader.size(), legacyHeader) == 0;
    if (at == std::string::npos || (!legacy && text.compare(0, header.size(), header) != 0)) return false;
    auto body = text.substr(0, at + 1);
    auto end = text.find('\n', at + 1);
    if (end == std::string::npos || end + 1 != text.size()) return false;
    if (text.substr(at + 1 + tail.size(), end - at - 1 - tail.size()) != hex(hash(body))) return false;
    State s;
    bool pid = false;
    size_t pos = legacy ? legacyHeader.size() : header.size();
    while (pos < body.size()) {
        auto stop = body.find('\n', pos);
        auto line = body.substr(pos, stop - pos);
        pos = stop + 1;
        auto eq = line.find('=');
        if (eq == std::string::npos) return false;
        auto key = line.substr(0, eq), value = line.substr(eq + 1);
        if (key == "pid") {
            s.pid = (DWORD)strtoul(value.c_str(), nullptr, 10);
            pid = true;
        } else if (key == "started")
            s.started = strtoull(value.c_str(), nullptr, 10);
        else if (key == "taskbar")
            s.taskbar = atoi(value.c_str());
        else if (key == "taskbarChanged")
            s.taskbarChanged = value == "1";
        else if (key == "snap") {
            int v[4];
            if (sscanf(value.c_str(), "%d|%d|%d|%d", v, v + 1, v + 2, v + 3) != 4) return false;
            s.snap = {v[0], v[1], v[2], v[3]};
        } else if (key == "snapChanged")
            s.snapChanged = value == "1";
        else if (key == "trayTaken")
            s.trayTaken = value == "1";
        else if (key == "monitor") {
            std::vector<std::string> part;
            size_t from = 0;
            for (int i = 0; i < 5; ++i) {
                auto bar = value.find('|', from);
                part.push_back(value.substr(from, bar == std::string::npos ? std::string::npos : bar - from));
                if (bar == std::string::npos) break;
                from = bar + 1;
            }
            Monitor m;
            if (part.size() != 5 || !parseBox(part[1], m.bounds) || !parseBox(part[2], m.original) ||
                !parseBox(part[4], m.ours) || (part[3] != "cut" && part[3] != "free"))
                return false;
            m.device = part[0];
            m.cut = part[3] == "cut";
            s.monitors.push_back(m);
        } // unknown keys are ignored: a newer version may add some
    }
    if (!pid) return false;
    out = s;
    return true;
}
// Something is still ours to give back.
inline bool needsRestore(const State& s) {
    if ((s.taskbarChanged && s.taskbar >= 0) || s.trayTaken || (s.snapChanged && s.snap.any())) return true;
    for (auto& m : s.monitors)
        if (m.cut) return true;
    return false;
}
inline Monitor* find(State& s, const std::string& device) {
    for (auto& m : s.monitors)
        if (m.device == device) return &m;
    return nullptr;
}
// First change of a monitor's work area: remember what it was. Later calls (a re-assert, a new panel after a reload)
// keep the original while the area is still cut.
inline void markCut(State& s, const std::string& device, const Box& bounds, const Box& before, const Box& ours) {
    auto m = find(s, device);
    if (!m) {
        s.monitors.push_back({});
        m = &s.monitors.back();
        m->device = device;
    }
    if (!m->cut || m->bounds != bounds) m->original = before;
    m->bounds = bounds;
    m->ours = ours;
    m->cut = true;
}
struct Current {
    std::string device;
    Box bounds, work;
};
struct Step {
    std::string device;
    Box target;
    bool unknown = false; // the screen changed since the journal was written: `target` is the whole monitor, a guess
};
// What has to be written to bring the journaled monitors back. A monitor whose work area already is the original needs
// nothing (that is what makes a second run harmless). `handled` lists the devices that need no further attention.
inline std::vector<Step> planWork(const State& s, const std::vector<Current>& now, std::vector<std::string>* handled = nullptr) {
    std::vector<Step> steps;
    for (auto& m : s.monitors) {
        if (!m.cut) continue;
        const Current* c = nullptr;
        for (auto& n : now)
            if (n.device == m.device) c = &n;
        if (!c) { // unplugged since: nothing to write
            if (handled) handled->push_back(m.device);
            continue;
        }
        if (c->bounds == m.bounds) {
            if (c->work == m.original) {
                if (handled) handled->push_back(m.device);
            } else
                steps.push_back({m.device, m.original, false});
        } else if (c->work == c->bounds) {
            if (handled) handled->push_back(m.device);
        } else
            steps.push_back({m.device, c->bounds, true});
    }
    return steps;
}
// `work` is `bounds` with one thin band taken off one side (the shape of our own panel's cut, or any appbar's).
inline bool bandOf(const Box& bounds, const Box& work, Box& band) {
    if (work == bounds || work.left < bounds.left || work.top < bounds.top || work.right > bounds.right || work.bottom > bounds.bottom ||
        work.right <= work.left || work.bottom <= work.top)
        return false;
    int sides = (work.left != bounds.left) + (work.top != bounds.top) + (work.right != bounds.right) + (work.bottom != bounds.bottom);
    if (sides != 1) return false;
    long limit = std::min(bounds.right - bounds.left, bounds.bottom - bounds.top) / 3;
    if (work.left != bounds.left) band = {bounds.left, bounds.top, work.left, bounds.bottom};
    else if (work.right != bounds.right) band = {work.right, bounds.top, bounds.right, bounds.bottom};
    else if (work.top != bounds.top) band = {bounds.left, bounds.top, bounds.right, work.top};
    else band = {bounds.left, work.bottom, bounds.right, bounds.bottom};
    return std::min(band.right - band.left, band.bottom - band.top) <= limit; // thicker than a third of the screen is no panel
}
// A window of another program that sits flush in `band` (within `slack` pixels) is an appbar reserving it.
inline bool fillsBand(const Box& window, const Box& band, long slack = 2) {
    return window.left >= band.left - slack && window.top >= band.top - slack && window.right <= band.right + slack &&
           window.bottom <= band.bottom + slack && window.right > window.left && window.bottom > window.top;
}

// ---- files and processes ----
inline std::wstring path(const std::wstring& config) {
    return config + L".recovery";
}
enum class Load { Missing, Corrupt, Ok };
inline Load read(const std::wstring& file, State& out) {
    auto h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND ? Load::Missing : Load::Corrupt;
    std::string text;
    char buffer[4096];
    DWORD got = 0;
    while (text.size() < (1u << 20) && ReadFile(h, buffer, sizeof(buffer), &got, nullptr) && got) text.append(buffer, got);
    CloseHandle(h);
    return parse(text, out) ? Load::Ok : Load::Corrupt;
}
inline bool write(const std::wstring& file, const State& s) {
    auto temporary = file + L".tmp";
    auto h = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    auto text = serialize(s);
    DWORD wrote = 0;
    bool ok = WriteFile(h, text.data(), (DWORD)text.size(), &wrote, nullptr) && wrote == text.size() && FlushFileBuffers(h);
    CloseHandle(h);
    // A power cut before this line leaves the previous journal untouched (and a torn temporary file nobody reads).
    // Replacing fails while another process has the journal open this very moment (the watcher or a test reading it, an
    // antivirus scan): a lost Snap entry on 6.11.2026 (Snap off, journal silent). A short retry rides it out.
    if (ok) {
        ok = false;
        for (int attempt = 0; attempt < 40 && !ok; ++attempt) {
            if (attempt) Sleep(25);
            ok = MoveFileExW(temporary.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
        }
    }
    if (!ok) DeleteFileW(temporary.c_str());
    return ok;
}
inline void remove(const std::wstring& file) {
    DeleteFileW(file.c_str());
    DeleteFileW((file + L".tmp").c_str());
}
// One writer at a time across processes (the core, the panel and tray modules inside it, the watcher).
struct Lock {
    HANDLE mutex = nullptr;
    bool owned = false;
    explicit Lock(const std::wstring& file) {
        std::wstring lower = file;
        for (auto& c : lower) c = (wchar_t)towlower(c);
        std::string bytes((const char*)lower.data(), lower.size() * sizeof(wchar_t));
        auto digest = hex(hash(bytes));
        auto name = L"Local\\NotNow.Journal." + std::wstring(digest.begin(), digest.end());
        mutex = CreateMutexW(nullptr, FALSE, name.c_str());
        if (mutex) {
            auto r = WaitForSingleObject(mutex, 3000); // a stuck holder must not stop a recovery: go on without the lock
            owned = r == WAIT_OBJECT_0 || r == WAIT_ABANDONED;
        }
    }
    ~Lock() {
        if (mutex) {
            if (owned) ReleaseMutex(mutex);
            CloseHandle(mutex);
        }
    }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
};
inline ULONGLONG startTime(HANDLE process) {
    FILETIME created, exited, kernel, user;
    if (!GetProcessTimes(process, &created, &exited, &kernel, &user)) return 0;
    return ((ULONGLONG)created.dwHighDateTime << 32) | created.dwLowDateTime;
}
inline bool ownerAlive(const State& s) {
    if (!s.pid) return false;
    auto h = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, s.pid);
    if (!h) return GetLastError() == ERROR_ACCESS_DENIED; // cannot look: assume it lives rather than undo a live session
    bool alive = WaitForSingleObject(h, 0) == WAIT_TIMEOUT && (!s.started || startTime(h) == s.started);
    CloseHandle(h);
    return alive;
}
// Read, change, write under the lock. A missing or torn journal starts a fresh one owned by the calling process.
inline bool update(const std::wstring& file, const std::function<void(State&)>& change) {
    Lock lock(file);
    State s;
    if (read(file, s) != Load::Ok) {
        s = State{};
        s.pid = GetCurrentProcessId();
        s.started = startTime(GetCurrentProcess());
    }
    change(s);
    return write(file, s);
}
// A new run. What a dead owner left that could not be given back (Explorer was not answering, a work-area write failed,
// or the start stopped waiting for the restore) is not forgotten: this run takes those entries over, so they are
// restored when it ends. Returns the taskbar flags to give back at the end: the inherited original while the earlier
// run still has the taskbar changed (the flags read now are then the changed ones), otherwise `taskbarNow`.
inline int begin(const std::wstring& file, int taskbarNow) {
    Lock lock(file);
    State old, s;
    if (read(file, old) == Load::Ok && !ownerAlive(old) && needsRestore(old)) s = old;
    s.pid = GetCurrentProcessId();
    s.started = startTime(GetCurrentProcess());
    if (!s.taskbarChanged || s.taskbar < 0) {
        s.taskbar = taskbarNow;
        s.taskbarChanged = false;
    }
    write(file, s);
    return s.taskbar;
}
// The end of a restore of `restored` (read earlier, then given back without holding the lock): keep what did not go
// back, drop the file when everything did. Only while the file still is that journal: a new core may have begun its
// own meanwhile (it took the leftovers over in begin()), and that one must not be overwritten or removed.
inline bool settle(const std::wstring& file, const State& restored) {
    Lock lock(file);
    State now;
    if (read(file, now) != Load::Ok || now.pid != restored.pid || now.started != restored.started) return false;
    if (needsRestore(restored)) return write(file, restored);
    remove(file);
    return true;
}
inline bool markCutFile(const std::wstring& file, const std::string& device, const Box& bounds, const Box& before, const Box& ours) {
    return update(file, [&](State& s) { markCut(s, device, bounds, before, ours); });
}
inline void clearCutFile(const std::wstring& file, const std::string& device) {
    Lock lock(file);
    State s;
    if (read(file, s) != Load::Ok) return;
    if (auto m = find(s, device)) m->cut = false;
    write(file, s);
}
// The work area a monitor had before we cut it; false when the journal does not say.
inline bool originalOf(const std::wstring& file, const std::string& device, Box& bounds, Box& original) {
    Lock lock(file);
    State s;
    if (read(file, s) != Load::Ok) return false;
    auto m = find(s, device);
    if (!m || !m->cut) return false;
    bounds = m->bounds;
    original = m->original;
    return true;
}
inline void setTaskbarChanged(const std::wstring& file, bool changed) {
    update(file, [&](State& s) { s.taskbarChanged = changed; });
}
// The original is written BEFORE the switches change; `changed` false once they are back.
inline bool setSnap(const std::wstring& file, const snap::Values& original, bool changed) {
    return update(file, [&](State& s) {
        if (changed) s.snap = original;
        s.snapChanged = changed;
    });
}
inline void setTrayTaken(const std::wstring& file, bool taken) {
    update(file, [&](State& s) { s.trayTaken = taken; });
}
} // namespace journal
