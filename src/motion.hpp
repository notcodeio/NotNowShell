#pragma once
// Motion rules shared by every NotNow Shell window, as pure arithmetic (no Win32, unit-tested in tests/unit.cpp).
//  * Popups: one curve (ease-out cubic) in both directions; opening takes Open, closing takes Close. Closing a popup
//    that is still opening starts from the amount already reached, so a quick open/close never jumps.
//  * Tiling: windows glide to a new layout in 120..180 ms along the same curve; a new target given mid-flight continues
//    from the position reached; the default budget includes a whole ordinary layout.
// ui_kit.hpp re-exports the constants as ui::time / ui::popup, tile_motion glue lives in windows.cpp.
#include <algorithm>
#include <cmath>
#include <climits>
#include <cstdint>
#include <string>
#include <vector>
#include <windows.h>

namespace motion {
// "Show animations in Windows" off: every window drops its animations (checked at most every 2 s).
inline bool reducedMotion() {
    static ULONGLONG checked = 0;
    static bool reduced = false;
    ULONGLONG now = GetTickCount64();
    if (!checked || now - checked > 2000) {
        BOOL animations = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0);
        reduced = !animations;
        checked = now ? now : 1;
    }
    return reduced;
}
// ---- Speeds (seconds) -----------------------------------------------------------------------------------------
// `[appearance] motionSpeed=calm|normal|snappy` (13.11.2026, customization plan item 10) scales the three speeds and the
// tiling glide (useSpeed, called by ui::follow and the windows module); press feedback keep theirs.
// Per module (inline variables of a header, like ui::radius): each one sets them from the INI on start and on reload.
inline float Fast = .12f, Base = .18f, Slow = .24f; // hover, open, large moves
inline float Open = Base, Close = Fast;
// ---- Curve ----------------------------------------------------------------------------------------------------
inline float ease(float t) {
    t = std::clamp(t, 0.f, 1.f);
    return 1.f - (1.f - t) * (1.f - t) * (1.f - t);
}
inline float lerp(float a, float b, float t) { return a + (b - a) * t; }
// A bounded stagger: even an arbitrarily long list finishes within its parent's opening.
inline float staggerProgress(float progress, int index) {
    float delay = std::min(.4f, std::max(0, index) * .035f);
    return std::clamp((progress - delay) / (1.f - delay), 0.f, 1.f);
}
// ---- Press ----------------------------------------------------------------------------------------------------
// One rule for every clickable element: while the button is held the element shrinks by Scale and a dark layer of
// strength Dark lies over its backing; pressing and letting go both take PressTime (reduced motion: instant).
constexpr float PressTime = .06f, PressScale = .03f, PressDark = .10f;
constexpr float PressMaxShrink = 4.f; // px at 96 dpi: a wide row must not lose ten pixels
// Moves the press amount 0..1 towards `down`; true while still moving.
inline bool pressStep(float& amount, bool down, float dt, bool reduced = false) {
    float goal = down ? 1.f : 0.f;
    if (amount == goal) return false;
    if (reduced) {
        amount = goal;
        return false;
    }
    float step = dt / PressTime;
    amount = down ? std::min(goal, amount + step) : std::max(goal, amount - step);
    return amount != goal;
}
// Pixels each side of a w x h element moves in at press amount `amount` (Scale of the size, at most PressMaxShrink * scale).
inline float pressInset(float w, float h, float amount, float scale = 1.f) {
    float side = std::min(w, h) * PressScale / 2.f;
    return std::min(side, PressMaxShrink * scale) * std::clamp(amount, 0.f, 1.f);
}
// Darkness (0..PressDark) of the layer over a pressed element.
inline float pressDark(float amount) { return PressDark * std::clamp(amount, 0.f, 1.f); }
// Which element of a window is held right now. `key` is whatever the window uses to name its elements (item id, index);
// the amount of the held element grows while the button is down and falls when it is let go, so the last held element
// keeps its key until the fade ends. One pointer: one held element.
struct Press {
    static constexpr int None = INT_MIN; // any other int may name an element, negative ones included
    int key = None;
    bool held = false;
    float amount = 0.f;
    void down(int k) {
        if (k != key) amount = 0.f;
        key = k;
        held = true;
    }
    void up() { held = false; }
    float of(int k) const { return k == key ? amount : 0.f; }
    bool active() const { return held || amount > 0.f; }
    // Advances the animation; true while a frame is still needed.
    bool step(float dt, bool reduced = false) {
        if (key == None) return false;
        bool moving = pressStep(amount, held, dt, reduced);
        if (!held && amount <= 0.f) key = None;
        return moving;
    }
};
// ---- Popups ---------------------------------------------------------------------------------------------------
constexpr float Slide = 8.f; // px at 96 dpi, within the 6..10 px rule; the popup starts this far towards its edge
// Progress 0..1 of the open/close curve at `now` (all times in milliseconds). Opening runs 0 -> 1 over Open; a close
// that starts at progress p0 runs p0 -> 0 over p0 * Close, i.e. at the speed of a full close.
inline float popupProgress(double openedAt, double closingAt, bool closing, double now) {
    double open = Open * 1000.0, close = Close * 1000.0;
    if (!closing) return (float)std::clamp((now - openedAt) / open, 0.0, 1.0);
    double p0 = std::clamp((closingAt - openedAt) / open, 0.0, 1.0);
    return (float)std::clamp(p0 - (now - closingAt) / close, 0.0, 1.0);
}
// Visible amount (opacity and slide) for that progress.
inline float popupVisible(double openedAt, double closingAt, bool closing, double now) {
    return ease(popupProgress(openedAt, closingAt, closing, now));
}
// True once a closing popup has fully faded out and its window can go.
inline bool popupGone(double openedAt, double closingAt, bool closing, double now) {
    return closing && popupProgress(openedAt, closingAt, closing, now) <= 0.f;
}
// Whether the popup still needs frames.
inline bool popupMoving(double openedAt, double, bool closing, double now) {
    return closing || now - openedAt < Open * 1000.0;
}
// Distance in px the popup is still offset from its resting place, for the given scale.
inline float popupOffset(float visible, float scale) { return (1.f - std::clamp(visible, 0.f, 1.f)) * Slide * scale; }
// Step form for windows that keep a progress value instead of timestamps: moves `progress` towards `open ? 1 : 0` by `dt`
// seconds, taking Open to rise and Close to fall. Returns true while still moving.
inline bool popupStep(float& progress, bool open, float dt, bool reduced = false) {
    float goal = open ? 1.f : 0.f;
    if (progress == goal) return false;
    if (reduced) {
        progress = goal;
        return false;
    }
    float step = dt / (open ? Open : Close);
    progress = open ? std::min(goal, progress + step) : std::max(goal, progress - step);
    return progress != goal;
}

// A directed slide always starts at the last displayed value, including reversals. Reusing a linear progress
// with a different easing formula on reversal changes the displayed coordinate before any time has passed.
struct DirectedSlide {
    float from = 0.f, to = 0.f;
    double started = 0, duration = 0;
    void begin(float current, float target, double now, float seconds) {
        from = current; to = target; started = now;
        duration = std::abs(to - from) * std::max(0.f, seconds) * 1000.0;
    }
    bool moving(double now) const { return duration > 0 && now - started < duration; }
    float value(double now) const {
        if (!moving(now)) return to;
        return lerp(from, to, ease((float)std::clamp((now - started) / duration, 0.0, 1.0)));
    }
};

// ---- Tiling ---------------------------------------------------------------------------------------------------
inline double TileMinMs = 120, TileMaxMs = 180;
inline float speedFactor(const std::wstring& name) { return name == L"calm" ? 1.35f : name == L"snappy" ? .7f : 1.f; }
inline void useSpeed(const std::wstring& name) {
    float k = speedFactor(name);
    Fast = .12f * k, Base = .18f * k, Slow = .24f * k;
    Open = Base, Close = Fast;
    TileMinMs = 120 * k, TileMaxMs = 180 * k;
}
constexpr int DefaultLimit = 64;    // animate a whole layout; an explicit lower motionLimit remains supported
constexpr int NoticeablePx = 3;     // a move shorter than this on every edge is not worth animating
struct Edges {
    int left = 0, top = 0, right = 0, bottom = 0;
    bool operator==(const Edges& o) const { return left == o.left && top == o.top && right == o.right && bottom == o.bottom; }
    bool operator!=(const Edges& o) const { return !(*this == o); }
};
inline int distance(const Edges& a, const Edges& b) {
    return std::max({std::abs(a.left - b.left), std::abs(a.top - b.top), std::abs(a.right - b.right), std::abs(a.bottom - b.bottom)});
}
// Longer moves take a little longer: 120 ms up to 180 ms for 600 px and more.
inline double tileDuration(int distancePx) {
    return TileMinMs + (TileMaxMs - TileMinMs) * std::min(1.0, std::max(0, distancePx) / 600.0);
}
inline Edges blendEdges(const Edges& a, const Edges& b, float t) {
    auto mix = [&](int x, int y) { return (int)std::lround(lerp((float)x, (float)y, t)); };
    return {mix(a.left, b.left), mix(a.top, b.top), mix(a.right, b.right), mix(a.bottom, b.bottom)};
}
// ---- Glide styles ([windows] motionStyle=smooth|spring|snap) ------------------------------------------------------------
// smooth: the ease-out curve above (the default). spring: a little past the target, then back (about 4 %), a bit slower.
// snap: a sharp start and a quick stop, about a third faster. Every style ends exactly on the target.
enum class TileStyle { Smooth, Spring, Snap };
inline TileStyle parseTileStyle(const std::wstring& name) { return name == L"spring" ? TileStyle::Spring : name == L"snap" ? TileStyle::Snap : TileStyle::Smooth; }
inline float styleCurve(TileStyle style, float t) {
    t = std::clamp(t, 0.f, 1.f);
    if (style == TileStyle::Spring) {
        constexpr float c1 = 1.2f, c3 = c1 + 1.f; // ease-out-back
        float u = t - 1.f;
        return 1.f + c3 * u * u * u + c1 * u * u;
    }
    if (style == TileStyle::Snap) {
        float u = 1.f - t;
        return 1.f - u * u * u * u * u;
    }
    return ease(t);
}
inline double styleDurationScale(TileStyle style) { return style == TileStyle::Spring ? 1.4 : style == TileStyle::Snap ? .65 : 1.0; }
struct TilePolicy {
    bool enabled = true; // false for [windows] motion=off, reduced motion and high contrast
    int limit = DefaultLimit;
    TileStyle style = TileStyle::Smooth;
};
struct TileTrack {
    uintptr_t id = 0;
    Edges from, to;
    double start = 0, ms = 0;
    TileStyle style = TileStyle::Smooth;
};
struct TileFrame {
    uintptr_t id;
    Edges at;
    bool done;
    Edges to; // where the glide ends (a window that cannot follow every resize jumps to this size once)
};
class TileMotion {
  public:
    // Starts (or redirects) the glide of `id` from where it is now (`current`) to `target`. False = the caller moves the
    // window at once (animation off, tiny move, or too many windows already gliding); any older glide of `id` is dropped.
    bool begin(uintptr_t id, const Edges& current, const Edges& target, double now, const TilePolicy& policy) {
        auto it = find(id);
        if (!policy.enabled || distance(current, target) < NoticeablePx) {
            if (it != tracks_.end()) tracks_.erase(it);
            return false;
        }
        if (it == tracks_.end() && (int)tracks_.size() >= std::max(0, policy.limit)) return false;
        TileTrack track{id, current, target, now, tileDuration(distance(current, target)) * styleDurationScale(policy.style), policy.style};
        if (it == tracks_.end())
            tracks_.push_back(track);
        else
            *it = track;
        return true;
    }
    bool active(uintptr_t id) const { return find(id) != tracks_.end(); }
    bool headingTo(uintptr_t id, const Edges& target) const {
        auto it = find(id);
        return it != tracks_.end() && it->to == target;
    }
    size_t count() const { return tracks_.size(); }
    bool empty() const { return tracks_.empty(); }
    void cancel(uintptr_t id) {
        auto it = find(id);
        if (it != tracks_.end()) tracks_.erase(it);
    }
    void clear() { tracks_.clear(); }
    // Positions of every gliding window at `now`; finished glides are reported once (done = true, at = target) and dropped.
    std::vector<TileFrame> sample(double now) {
        std::vector<TileFrame> frames;
        for (auto it = tracks_.begin(); it != tracks_.end();) {
            float t = it->ms > 0 ? (float)std::clamp((now - it->start) / it->ms, 0.0, 1.0) : 1.f;
            if (t >= 1.f) {
                frames.push_back({it->id, it->to, true, it->to});
                it = tracks_.erase(it);
            } else {
                frames.push_back({it->id, blendEdges(it->from, it->to, styleCurve(it->style, t)), false, it->to});
                ++it;
            }
        }
        return frames;
    }

  private:
    std::vector<TileTrack>::iterator find(uintptr_t id) {
        return std::find_if(tracks_.begin(), tracks_.end(), [&](const TileTrack& t) { return t.id == id; });
    }
    std::vector<TileTrack>::const_iterator find(uintptr_t id) const {
        return std::find_if(tracks_.begin(), tracks_.end(), [&](const TileTrack& t) { return t.id == id; });
    }
    std::vector<TileTrack> tracks_;
};
// Running cost of the glides, logged when they end (milliseconds spent in the move calls, frames, windows moved).
struct TileCost {
    int frames = 0, moves = 0, runs = 0;
    double totalMs = 0, worstMs = 0;
    void add(double ms, int windows) {
        ++frames;
        moves += windows;
        totalMs += ms;
        worstMs = std::max(worstMs, ms);
    }
    double averageMs() const { return frames ? totalMs / frames : 0.0; }
};
} // namespace motion
