#pragma once
// DWM's visible bounds can trail GetWindowRect during a move/resize. Capture bounded resize insets once per
// style/DPI epoch; never turn that temporal difference into a new animation target on every refresh.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
namespace framebounds {
struct Insets {
    LONG left=0, top=0, right=0, bottom=0;
    RECT outside(const RECT& visible) const {
        return {visible.left-left,visible.top-top,visible.right+right,visible.bottom+bottom};
    }
};
inline RECT workspacePosition(RECT outer, const RECT& monitor, const RECT& work, bool toolWindow) {
    if (!toolWindow) {
        auto dx = work.left - monitor.left, dy = work.top - monitor.top;
        outer.left -= dx; outer.right -= dx;
        outer.top -= dy; outer.bottom -= dy;
    }
    return outer;
}
class Cache {
    Insets value{};
    LONG_PTR style=0, extended=0;
    UINT dpi=0;
    bool valid=false;
  public:
    void clear() { valid=false; value={}; dpi=0; }
    bool matches(LONG_PTR s,LONG_PTR ex,UINT d) const { return valid&&s==style&&ex==extended&&d==dpi; }
    bool capture(const RECT& outer,const RECT& visible,LONG_PTR s,LONG_PTR ex,UINT d) {
        Insets next{visible.left-outer.left,visible.top-outer.top,outer.right-visible.right,outer.bottom-visible.bottom};
        auto limit=std::max(16,MulDiv(32,d?d:96,96));
        for(auto n:{next.left,next.top,next.right,next.bottom}) if(n<0||n>limit)return false;
        value=next;style=s;extended=ex;dpi=d;valid=true;return true;
    }
    Insets get() const { return valid?value:Insets{}; }
    bool normalTarget(const RECT& visible, LONG_PTR s, LONG_PTR ex, UINT d, RECT& outer) const {
        // A maximized frame has different top insets. Reuse only a verified normal frame at this style/DPI.
        if (!matches(s & ~WS_MAXIMIZE, ex, d)) return false;
        outer = value.outside(visible);
        return true;
    }
};
} // namespace framebounds
