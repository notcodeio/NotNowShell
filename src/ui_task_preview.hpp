#pragma once
// Window previews over a task button of the panel: one live thumbnail (DWM) per window of the button, with the title and a
// close button. A button of one window shows one thumbnail, a button of a group shows them side by side, like the Windows
// taskbar. The card opens after a short hover, follows the pointer from button to button, stays while the pointer is on it
// and folds shortly after the pointer has left both. A click on a thumbnail activates the window, the middle button closes it.
#include "ui_kit.hpp"
#include "ui_tooltip.hpp" // TipSide
#include "vsync.hpp"
#include <dwmapi.h>
#include <string>
#include <vector>

namespace ui {
// How a click on a thumbnail brings its window up; the panel sets one that also visits the workspace of a hidden window.
inline void (*taskActivate)(HWND) = nullptr;
class TaskPreview {
  public:
    struct Item {
        HWND window = nullptr;
        std::wstring title;
        bool active = false;
    };
    // `anchor`: the hovered button in screen pixels; the card opens on `side` of it (Below/Above/Left/Right), centred.
    void hover(render::Device& device, const Style& style, const std::vector<Item>& items, const RECT& anchor, TipSide side) {
        if (items.empty()) { leave(); return; }
        device_ = &device;
        style_ = style;
        if (!ensure()) return;
        KillTimer(window_, HideTimer);
        bool same = sameItems(items) && EqualRect(&anchor, &anchor_);
        if (same && (want_ || pending_)) return;
        items_ = items; anchor_ = anchor; side_ = side;
        if (visible_) { // already open: follow the pointer to the new button at once
            want_ = true;
            rebuild();
            return;
        }
        pending_ = true;
        SetTimer(window_, DelayTimer, delayMs_, nullptr);
    }
    // Opens at once (a click on a button of several windows), without the hover delay.
    void open(render::Device& device, const Style& style, const std::vector<Item>& items, const RECT& anchor, TipSide side) {
        hover(device, style, items, anchor, side);
        if (pending_ && window_) {
            KillTimer(window_, DelayTimer);
            commitOpen();
        }
    }
    // The pointer left the button: fold unless it has moved onto the card (the card cancels this timer).
    void leave() {
        if (!window_) return;
        pending_ = false;
        KillTimer(window_, DelayTimer);
        if (visible_ && want_) SetTimer(window_, HideTimer, 260, nullptr);
    }
    void hideNow() {
        if (!window_) return;
        pending_ = false;
        KillTimer(window_, DelayTimer);
        KillTimer(window_, HideTimer);
        fold(true);
    }
    bool visible() const { return visible_ && want_; }
    bool shows(HWND w) const {
        for (auto& item : items_) if (item.window == w) return true;
        return false;
    }
    void destroy() {
        frames_.stop();
        releaseThumbs();
        if (window_) {
            target_.drop();
            SetWindowLongPtrW(window_, GWLP_USERDATA, 0);
            DestroyWindow(window_);
            if (--live() == 0) UnregisterClassW(L"Shellarchy.TaskPreview", classInstance());
        }
        window_ = nullptr;
        visible_ = want_ = pending_ = false;
    }
    ~TaskPreview() { destroy(); }

  private:
    static constexpr UINT_PTR DelayTimer = 1, AnimTimer = 2, HideTimer = 3;
    struct Tile {
        RECT box{}, thumb{}, close{};
        HTHUMBNAIL handle = nullptr;
        float hot = 0.f, closeHot = 0.f;
    };
    render::Device* device_ = nullptr;
    Style style_;
    render::HwndTarget target_;
    HWND window_ = nullptr;
    std::vector<Item> items_;
    std::vector<Tile> tiles_;
    RECT anchor_{}, rest_{};
    TipSide side_ = TipSide::Above;
    bool want_ = false, pending_ = false, visible_ = false;
    int hover_ = -1, hoverClose_ = -1, pressed_ = -1;
    float open_ = 0.f;
    double last_ = 0;
    int delayMs_ = 350;
    vsync::Pump frames_;
    static int& live() { static int count = 0; return count; }
    static HINSTANCE classInstance() {
        HMODULE module = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&classInstance, &module);
        return module;
    }
    bool sameItems(const std::vector<Item>& other) const {
        if (other.size() != items_.size()) return false;
        for (size_t i = 0; i < other.size(); ++i)
            if (other[i].window != items_[i].window || other[i].title != items_[i].title || other[i].active != items_[i].active) return false;
        return true;
    }
    bool ensure() {
        if (window_) return true;
        auto instance = classInstance();
        WNDCLASSW wc{};
        wc.lpfnWndProc = proc;
        wc.hInstance = instance;
        wc.lpszClassName = L"Shellarchy.TaskPreview";
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
        window_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_LAYERED, wc.lpszClassName, L"", WS_POPUP, 0, 0, 10, 10,
                                  nullptr, nullptr, instance, nullptr);
        if (!window_) return false;
        ++live();
        SetWindowLongPtrW(window_, GWLP_USERDATA, (LONG_PTR)this);
        target_.software = true;
        DWORD corner = 2;
        DwmSetWindowAttribute(window_, 33, &corner, sizeof(corner));
        return true;
    }
    void commitOpen() {
        pending_ = false;
        want_ = true;
        open_ = 0.f;
        visible_ = true;
        SetLayeredWindowAttributes(window_, 0, 0, LWA_ALPHA);
        rebuild();
    }
    void wake() {
        last_ = vsync::nowMs();
        if (!frames_.running()) frames_.start(window_, WM_TIMER, AnimTimer);
        frames_.enable(true);
    }
    void releaseThumbs() {
        for (auto& tile : tiles_)
            if (tile.handle) { DwmUnregisterThumbnail(tile.handle); tile.handle = nullptr; }
    }
    // Sizes and places the card and the tiles for `items_`, registers one thumbnail per window.
    void rebuild() {
        releaseThumbs();
        float s = style_.s;
        int pad = (int)(10 * s), gap = (int)(8 * s), inner = (int)(8 * s), header = (int)(26 * s);
        int thumbW = (int)(208 * s), thumbH = (int)(117 * s);
        int tileW = thumbW + 2 * inner, tileH = header + thumbH + 2 * inner;
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(MonitorFromRect(&anchor_, MONITOR_DEFAULTTONEAREST), &mi);
        int usable = (mi.rcWork.right - mi.rcWork.left) - 2 * pad - (int)(24 * s);
        int perRow = std::max(1, (usable + gap) / (tileW + gap));
        int count = (int)items_.size(), cols = std::min(perRow, count), rows = (count + cols - 1) / cols;
        int width = 2 * pad + cols * tileW + (cols - 1) * gap, height = 2 * pad + rows * tileH + (rows - 1) * gap;
        tiles_.assign(count, Tile{});
        for (int i = 0; i < count; ++i) {
            int c = i % cols, r = i / cols;
            auto& tile = tiles_[i];
            tile.box = {pad + c * (tileW + gap), pad + r * (tileH + gap), 0, 0};
            tile.box.right = tile.box.left + tileW;
            tile.box.bottom = tile.box.top + tileH;
            tile.thumb = {tile.box.left + inner, tile.box.top + inner + header, tile.box.right - inner, tile.box.bottom - inner};
            int side = (int)(20 * s);
            tile.close = {tile.box.right - inner - side, tile.box.top + inner + (header - side) / 2, tile.box.right - inner, tile.box.top + inner + (header - side) / 2 + side};
            // fit the window into the thumbnail area, keeping its shape
            SIZE source{};
            auto handle = HTHUMBNAIL(nullptr);
            if (SUCCEEDED(DwmRegisterThumbnail(window_, items_[i].window, &handle)) && handle) {
                if (SUCCEEDED(DwmQueryThumbnailSourceSize(handle, &source)) && source.cx > 0 && source.cy > 0) {
                    double k = std::min((double)(thumbW) / source.cx, (double)(thumbH) / source.cy);
                    int w = std::max(1, (int)(source.cx * k)), h = std::max(1, (int)(source.cy * k));
                    RECT fit{tile.thumb.left + (thumbW - w) / 2, tile.thumb.top + (thumbH - h) / 2, 0, 0};
                    fit.right = fit.left + w;
                    fit.bottom = fit.top + h;
                    DWM_THUMBNAIL_PROPERTIES props{};
                    props.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY;
                    props.rcDestination = fit;
                    props.fVisible = TRUE;
                    props.opacity = 255;
                    DwmUpdateThumbnailProperties(handle, &props);
                    tile.handle = handle;
                } else { // nothing to show (minimized, or on another workspace): the icon stands in
                    DwmUnregisterThumbnail(handle);
                }
            }
        }
        RECT rect{};
        int gapToButton = (int)(8 * s);
        int cx = (anchor_.left + anchor_.right) / 2, cy = (anchor_.top + anchor_.bottom) / 2;
        int x = cx - width / 2, y = cy - height / 2;
        switch (side_) {
            case TipSide::Above: y = anchor_.top - gapToButton - height; break;
            case TipSide::Below: y = anchor_.bottom + gapToButton; break;
            case TipSide::Left: x = anchor_.left - gapToButton - width; break;
            case TipSide::Right: x = anchor_.right + gapToButton; break;
        }
        x = std::clamp(x, (int)mi.rcWork.left + (int)(6 * s), std::max((int)mi.rcWork.left + (int)(6 * s), (int)mi.rcWork.right - width - (int)(6 * s)));
        y = std::clamp(y, (int)mi.rcWork.top + (int)(6 * s), std::max((int)mi.rcWork.top + (int)(6 * s), (int)mi.rcWork.bottom - height - (int)(6 * s)));
        rect = {x, y, x + width, y + height};
        rest_ = rect;
        COLORREF border = blend(style_.bg, style_.fg, (int)(alpha::Border * 100));
        if (style_.glass) glass::noBorder(window_); else DwmSetWindowAttribute(window_, 34, &border, sizeof(border));
        SetWindowPos(window_, HWND_TOPMOST, x, y + (int)popupOffsetFor(open_), width, height, SWP_NOACTIVATE | (IsWindowVisible(window_) ? 0 : SWP_SHOWWINDOW));
        InvalidateRect(window_, nullptr, FALSE);
        wake();
    }
    int popupOffsetFor(float shown) const {
        float off = popupOffset(motion::ease(shown), style_.s);
        return (int)((side_ == TipSide::Above || side_ == TipSide::Left) ? off : -off);
    }
    void fold(bool now) {
        want_ = false;
        if (!visible_) return;
        if (now || ui::reducedMotion()) {
            visible_ = false;
            open_ = 0.f;
            frames_.enable(false);
            ShowWindow(window_, SW_HIDE);
            releaseThumbs();
            hover_ = hoverClose_ = pressed_ = -1;
            return;
        }
        wake();
    }
    int tileAt(POINT p, bool* onClose = nullptr) const {
        if (onClose) *onClose = false;
        for (int i = 0; i < (int)tiles_.size(); ++i)
            if (PtInRect(&tiles_[i].box, p)) {
                if (onClose) *onClose = PtInRect(&tiles_[i].close, p) != 0;
                return i;
            }
        return -1;
    }
    void paint() {
        RECT client{};
        GetClientRect(window_, &client);
        auto context = target_.begin(*device_, window_);
        if (!context) return;
        Canvas c{context, device_->write, style_};
        context->Clear(render::color(style_.bg));
        if (style_.glass) glass::decorate(context, D2D1::RectF(0, 0, (float)client.right, (float)client.bottom), glass::Radius * style_.s, style_.bg, style_.s, 0.f);
        float s = style_.s;
        for (int i = 0; i < (int)tiles_.size() && i < (int)items_.size(); ++i) {
            auto& t = tiles_[i];
            auto box = render::rect(t.box);
            c.fill(box, radius::Button, c.fg(.05f + alpha::Hover * t.hot));
            if (items_[i].active) c.stroke(box, radius::Button, c.accent(.55f));
            int inner = (int)(8 * s), header = (int)(26 * s), iconSize = (int)(16 * s);
            RECT title{t.box.left + inner + iconSize + (int)(6 * s), t.box.top + inner, t.close.left - (int)(4 * s), t.box.top + inner + header};
            c.text(items_[i].title, title, font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(items_[i].active ? 1.f : .85f));
            if (t.hot > .02f || t.closeHot > .02f) {
                auto cb = render::rect(t.close);
                c.fill(cb, radius::Button, c.fg(.10f * t.closeHot));
                RECT x{t.close.left, t.close.top, t.close.right, t.close.bottom};
                c.text(L"×", x, font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.5f + .5f * t.closeHot), DWRITE_TEXT_ALIGNMENT_CENTER);
            }
            if (HICON icon = iconOf(items_[i].window)) {
                if (auto bitmap = render::iconBitmapOn(context, icon, iconSize, render::rgbOf(style_.bg), 0)) {
                    float ix = (float)(t.box.left + inner), iy = (float)(t.box.top + inner + (header - iconSize) / 2);
                    context->DrawBitmap(bitmap, D2D1::RectF(ix, iy, ix + iconSize, iy + iconSize), 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                    render::release(bitmap);
                }
                // an icon standing in for a missing thumbnail
                if (!t.handle) {
                    int big = (int)(48 * s);
                    if (auto bitmap = render::iconBitmapOn(context, icon, big, render::rgbOf(style_.bg), 0)) {
                        float ix = (float)((t.thumb.left + t.thumb.right - big) / 2), iy = (float)((t.thumb.top + t.thumb.bottom - big) / 2);
                        context->DrawBitmap(bitmap, D2D1::RectF(ix, iy, ix + big, iy + big), 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                        render::release(bitmap);
                    }
                }
            }
        }
        target_.end();
    }
    static HICON iconOf(HWND w) {
        DWORD_PTR icon = 0;
        if (!SendMessageTimeoutW(w, WM_GETICON, ICON_SMALL2, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 20, &icon) || !icon)
            SendMessageTimeoutW(w, WM_GETICON, ICON_BIG, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 20, &icon);
        if (!icon) icon = GetClassLongPtrW(w, GCLP_HICONSM);
        if (!icon) icon = GetClassLongPtrW(w, GCLP_HICON);
        return (HICON)icon;
    }
    void step() {
        double now = vsync::nowMs();
        float dt = (float)std::min((now - last_) / 1000.0, .05);
        last_ = now;
        bool reduced = ui::reducedMotion(), moving = motion::popupStep(open_, want_, dt, reduced);
        for (int i = 0; i < (int)tiles_.size(); ++i) {
            moving |= approach(tiles_[i].hot, hover_ == i ? 1.f : 0.f, dt, time::Hover);
            moving |= approach(tiles_[i].closeHot, hoverClose_ == i ? 1.f : 0.f, dt, time::Hover);
        }
        float eased = motion::ease(open_);
        SetLayeredWindowAttributes(window_, 0, (BYTE)(255 * eased), LWA_ALPHA);
        SetWindowPos(window_, nullptr, rest_.left, rest_.top + popupOffsetFor(open_), 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        InvalidateRect(window_, nullptr, FALSE);
        if (!want_ && open_ <= 0.f) {
            visible_ = false;
            ShowWindow(window_, SW_HIDE);
            releaseThumbs();
            hover_ = hoverClose_ = pressed_ = -1;
            frames_.enable(false);
            return;
        }
        if (!moving) frames_.enable(false);
    }
    static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
        auto* self = (TaskPreview*)GetWindowLongPtrW(w, GWLP_USERDATA);
        if (!self) return DefWindowProcW(w, m, a, b);
        switch (m) {
            case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
            case WM_ERASEBKGND: return 1;
            case WM_PAINT: {
                PAINTSTRUCT ps;
                BeginPaint(w, &ps);
                self->paint();
                EndPaint(w, &ps);
                return 0;
            }
            case WM_TIMER:
                if (a == DelayTimer) {
                    KillTimer(w, DelayTimer);
                    if (self->pending_) self->commitOpen();
                } else if (a == HideTimer) {
                    KillTimer(w, HideTimer);
                    self->fold(false);
                } else if (a == AnimTimer) {
                    self->frames_.ack();
                    self->step();
                }
                return 0;
            case WM_MOUSEMOVE: {
                KillTimer(w, HideTimer); // the pointer is on the card: it stays
                POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
                bool onClose = false;
                int index = self->tileAt(p, &onClose);
                if (index != self->hover_ || (onClose ? index : -1) != self->hoverClose_) {
                    self->hover_ = index;
                    self->hoverClose_ = onClose ? index : -1;
                    self->wake();
                }
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
                TrackMouseEvent(&track);
                return 0;
            }
            case WM_MOUSELEAVE:
                self->hover_ = self->hoverClose_ = -1;
                self->wake();
                SetTimer(w, HideTimer, 260, nullptr);
                return 0;
            case WM_LBUTTONDOWN: case WM_MBUTTONDOWN: {
                POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
                self->pressed_ = self->tileAt(p);
                return 0;
            }
            case WM_LBUTTONUP: case WM_MBUTTONUP: {
                POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
                bool onClose = false;
                int index = self->tileAt(p, &onClose);
                int down = self->pressed_;
                self->pressed_ = -1;
                if (index < 0 || index != down || index >= (int)self->items_.size()) return 0;
                HWND target = self->items_[index].window;
                if (m == WM_MBUTTONUP || onClose) {
                    PostMessageW(target, WM_CLOSE, 0, 0);
                    self->items_.erase(self->items_.begin() + index);
                    if (self->items_.empty()) self->fold(true);
                    else self->rebuild();
                } else {
                    self->fold(true);
                    if (taskActivate) taskActivate(target);
                    else {
                        if (IsIconic(target)) ShowWindowAsync(target, SW_RESTORE);
                        SetForegroundWindow(target);
                    }
                }
                return 0;
            }
        }
        return DefWindowProcW(w, m, a, b);
    }
};
} // namespace ui
