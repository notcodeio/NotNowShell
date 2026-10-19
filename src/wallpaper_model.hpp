#pragma once
// Per-workspace wallpapers, pure part (no Win32): which picture belongs to a workspace, how a picture is sized for a monitor,
// the cache that keeps at most a few decoded pictures, and the crossfade between two pictures. Unit-tested in tests/unit.cpp;
// wallpaper_host.hpp owns the window, the decoding thread and the drawing.
//   [wallpapers]
//   1=C:\Pictures\one.jpg      ; picture of workspace 1 (1..9)
//   default=C:\Pictures\all.png ; every workspace without its own entry; no entry and no default = Windows' wallpaper
//   fit=fill                   ; fill (cover, cropped), fit (whole picture), stretch, center
//   liveWallpaper=below        ; below = under Wallpaper Engine's picture (never hides it), off = no own wallpaper while it runs
#include "motion.hpp"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace wallpaper {
enum class Fit { Fill, Fit, Stretch, Center };
inline Fit parseFit(const std::wstring& text) {
    if (text == L"fit") return Fit::Fit;
    if (text == L"stretch") return Fit::Stretch;
    if (text == L"center") return Fit::Center;
    return Fit::Fill;
}
// The picture of workspace `space` (0-based) given the entries 1..9 and the default; empty = leave Windows' wallpaper.
inline std::wstring pick(const std::vector<std::wstring>& perSpace, const std::wstring& fallback, int space) {
    if (space >= 0 && space < (int)perSpace.size() && !perSpace[space].empty()) return perSpace[space];
    return fallback;
}
struct Size {
    int w = 0, h = 0;
};
struct Place {
    float x = 0, y = 0, w = 0, h = 0; // where the whole decoded bitmap lands inside the monitor (may overhang when cropped)
};
// Size to decode a picture at. Never above the source (D2D enlarges when drawing) and never more than the monitor needs,
// so a 8K photo costs a monitor-sized bitmap.
inline Size decodeSize(Size source, Size monitor, Fit fit) {
    if (source.w <= 0 || source.h <= 0 || monitor.w <= 0 || monitor.h <= 0) return {};
    double cover = std::max(monitor.w / (double)source.w, monitor.h / (double)source.h);
    double contain = std::min(monitor.w / (double)source.w, monitor.h / (double)source.h);
    double scale = fit == Fit::Fit ? contain : fit == Fit::Center ? 1.0 : cover; // stretch needs the cover size on both axes
    scale = std::min(1.0, scale);
    return {std::max(1, (int)std::lround(source.w * scale)), std::max(1, (int)std::lround(source.h * scale))};
}
// Placement of a decoded bitmap on a monitor.
inline Place place(Size bitmap, Size monitor, Fit fit) {
    if (bitmap.w <= 0 || bitmap.h <= 0) return {};
    float mw = (float)monitor.w, mh = (float)monitor.h, bw = (float)bitmap.w, bh = (float)bitmap.h;
    float w = mw, h = mh;
    if (fit == Fit::Fill || fit == Fit::Fit) {
        float scale = fit == Fit::Fill ? std::max(mw / bw, mh / bh) : std::min(mw / bw, mh / bh);
        w = bw * scale;
        h = bh * scale;
    } else if (fit == Fit::Center) {
        w = bw;
        h = bh;
    }
    return {(mw - w) / 2, (mh - h) / 2, w, h};
}
// ---- Cache ----------------------------------------------------------------------------------------------------
// Least-recently-used list of keys; `touch` returns the keys that fell out and must be released.
constexpr size_t CacheLimit = 3;
class Lru {
  public:
    explicit Lru(size_t limit = CacheLimit) : limit_(limit) {}
    std::vector<std::wstring> touch(const std::wstring& key) {
        auto it = std::find(keys_.begin(), keys_.end(), key);
        if (it != keys_.end()) keys_.erase(it);
        keys_.insert(keys_.begin(), key);
        std::vector<std::wstring> dropped;
        while (keys_.size() > limit_) {
            dropped.push_back(keys_.back());
            keys_.pop_back();
        }
        return dropped;
    }
    bool has(const std::wstring& key) const { return std::find(keys_.begin(), keys_.end(), key) != keys_.end(); }
    void drop(const std::wstring& key) {
        keys_.erase(std::remove(keys_.begin(), keys_.end(), key), keys_.end());
    }
    size_t size() const { return keys_.size(); }
    void clear() { keys_.clear(); }

  private:
    size_t limit_;
    std::vector<std::wstring> keys_; // most recent first
};
// ---- Crossfade ------------------------------------------------------------------------------------------------
// Two layers, `back` and `front` (picture ids, -1 = nothing: Windows' wallpaper shows). `amount` is how far the front layer
// has faded in. Showing another picture while a fade runs keeps the more visible layer as the back one, so the screen never
// goes through an empty frame.
struct Fade {
    int back = -1, front = -1;
    float amount = 1.f;
    void show(int id) {
        if (id == front) return;
        if (amount >= .5f) back = front;
        front = id;
        amount = 0.f;
    }
    bool moving() const { return amount < 1.f; }
    void step(float dt, bool reduced) {
        if (!moving()) return;
        amount = reduced ? 1.f : std::min(1.f, amount + dt / motion::WallpaperFade);
        if (amount >= 1.f) back = -1;
    }
    // How strongly the front picture is drawn over the back one (eased).
    float frontDraw() const { return back < 0 ? 1.f : motion::ease(amount); }
    // Opacity of the whole wallpaper window: below 1 only while fading from or to Windows' wallpaper.
    float coverage() const {
        float e = motion::ease(amount);
        if (back < 0 && front < 0) return 0.f;
        if (back < 0) return e;
        if (front < 0) return 1.f - e;
        return 1.f;
    }
};
} // namespace wallpaper
