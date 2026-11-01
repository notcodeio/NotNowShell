#pragma once
// Panel auto-hide (owner decision 21.10.2026): `[appearance] panelAutoHide=off|maximized|always`.
//  * maximized: ordinary tiles keep a band, but native work area stays full. A real maximized window keeps its native
//    state/restore rectangle and the panel slides away over it. Revealing the panel never resizes that window.
//  * always: no band at all, tiles and maximized windows use the whole monitor; the panel only slides in on demand.
// In both modes the panel comes back over the windows while the pointer presses against its edge (RevealDelay) or the
// Win key is held alone (HoldDelay), and slides away again once the pointer has left it for LeaveDelay. The Windows work
// area is never changed to show or hide it: every change resizes maximized windows and makes applications relayout.
// Pure part: no Win32 beyond basic types, unit-tested in tests/unit.cpp.
#include <cwchar>
#include <string>

namespace autohide {
enum class Mode { Off, Maximized, Always };
constexpr unsigned long long RevealDelay = 300, HoldDelay = 400, LeaveDelay = 800;
constexpr unsigned long long InitialHideDelay = 0; // initial maximize, not the grace after a user reveal
constexpr int EdgeSlack = 2; // pixels from the monitor edge that count as "pressing against it"

inline Mode parse(const std::wstring& value) {
    if (!_wcsicmp(value.c_str(), L"maximized")) return Mode::Maximized;
    if (!_wcsicmp(value.c_str(), L"always")) return Mode::Always;
    return Mode::Off;
}
inline const wchar_t* name(Mode mode) { return mode == Mode::Maximized ? L"maximized" : mode == Mode::Always ? L"always" : L"off"; }
// Tiling geometry and native work area are separate: the tile band is stable across hide/reveal transitions.
inline bool reservesBand(Mode mode) { return mode != Mode::Always; }
inline bool reservesWorkArea(Mode mode) { return mode == Mode::Off; }

// What the panel sees on one check (timer or event).
struct Input {
    Mode mode = Mode::Off;
    bool fullscreenInFront = false; // fullscreen also auto-hides in Off mode, but can be revealed at the edge
    bool maximizedInFront = false; // the foreground window of this monitor is maximized (not a fullscreen game)
    bool pointerAtEdge = false;    // within EdgeSlack of the monitor edge the panel lives on, inside the band's span
    bool pointerOverPanel = false; // inside the band (the panel, its tray, its open menu)
    bool winHeld = false;          // a Win key is down and no other key was pressed with it
    bool gameInFront = false;      // a fullscreen game: its pointer lives at the edges (camera panning), only Win reveals
    bool popupOpen = false;        // a menu, flyout or the launcher opened from the panel is up
    unsigned long long now = 0;
};
// Remembers since when a reveal condition holds and when the pointer left; `shown` is the decision.
struct State {
    bool shown = true;
    bool fullscreen = false;
    unsigned long long edgeSince = 0, holdSince = 0, leftAt = 0;
    bool requested = false;
};
// True when the mode may hide the panel at all in this situation.
inline bool wantsHidden(const Input& in) {
    return in.fullscreenInFront || in.mode == Mode::Always || (in.mode == Mode::Maximized && in.maximizedInFront);
}
// One step of the state machine; returns the new `shown`.
inline bool step(State& s, const Input& in) {
    if (in.fullscreenInFront && !s.fullscreen) {
        // Entering fullscreen is not a previous edge/menu reveal. Hide first; start a fresh edge hold afterwards.
        s = State{};
        s.fullscreen = true;
        return s.shown = false;
    }
    s.fullscreen = in.fullscreenInFront;
    if (!wantsHidden(in)) {
        s = State{};
        return s.shown = true;
    }
    bool edge = in.pointerAtEdge && !in.gameInFront; // owner, 01.11.2026: the panel slid over Dota on edge panning
    s.edgeSince = edge ? (s.edgeSince ? s.edgeSince : in.now) : 0;
    s.holdSince = in.winHeld ? (s.holdSince ? s.holdSince : in.now) : 0;
    bool reveal = (s.edgeSince && in.now - s.edgeSince >= RevealDelay) || (s.holdSince && in.now - s.holdSince >= HoldDelay);
    if (!s.shown) {
        if (reveal) {
            s.shown = true;
            s.leftAt = 0;
            s.requested = true;
        }
        return s.shown;
    }
    // Shown on demand: stays while the pointer is on it, a popup is open or Win is held, leaves LeaveDelay after that.
    bool keep = in.pointerOverPanel || edge || in.popupOpen || in.winHeld;
    if (keep) {
        s.leftAt = 0;
        s.requested = true;
        return true;
    }
    if (!s.leftAt) s.leftAt = in.now;
    if (in.now - s.leftAt >= (s.requested ? LeaveDelay : InitialHideDelay)) {
        s.shown = false;
        s.leftAt = 0;
    }
    return s.shown;
}
} // namespace autohide
