#pragma once
#include "ui_kit.hpp"
#include "config_transaction.hpp"
#include "layout_conflict.hpp"
#include "strings.hpp"
#include "vsync.hpp"

namespace ui {
inline tr::Id dropLabel(tiletree::DropZone zone) {
    switch (zone) {
        case tiletree::DropZone::Left: return tr::SettingsLeft;
        case tiletree::DropZone::Right: return tr::SettingsRight;
        case tiletree::DropZone::Top: return tr::SettingsTop;
        case tiletree::DropZone::Bottom: return tr::SettingsBottom;
        case tiletree::DropZone::Fill: return tr::SmartFill;
        case tiletree::DropZone::None: return tr::TileHere; // a floating window dragged to an edge joins the layout
        default: return tr::SmartSwap;
    }
}
inline std::wstring dropText(tiletree::DropZone zone) {
    if (zone == tiletree::DropZone::Tab) return std::wstring(tr::pick(L"Add to group", L"Добавить в группу"));
    return std::wstring(tr::get(dropLabel(zone)));
}

class TilingOverlay {
    HWND window_ = nullptr, source_ = nullptr;
    std::uint64_t generation_ = 0;
    Host host_{};
    render::Device* device_ = nullptr;
    render::Surface surface_;
    Style style_;
    TilingPreview preview_;
    float open_ = 0;
    double animationAt_ = 0;
    vsync::Pump frames_; // follows the pointer and animates once per display refresh while dragging
    bool direct_ = false;

    static HMODULE module() {
        HMODULE result = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&proc), &result);
        return result;
    }

    bool ensure() {
        if (window_) return true;
        WNDCLASSW definition{};
        definition.hInstance = module();
        definition.lpfnWndProc = proc;
        definition.lpszClassName = L"NotNow.TilingDrop";
        RegisterClassW(&definition);
        window_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT |
                                     WS_EX_NOREDIRECTIONBITMAP,
                                  definition.lpszClassName, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr,
                                  definition.hInstance, this);
        if (!window_) return false;
        direct_ = surface_.attach(*device_, window_);
        if (!direct_) {
            auto extended = GetWindowLongPtrW(window_, GWL_EXSTYLE);
            SetWindowLongPtrW(window_, GWL_EXSTYLE, (extended & ~WS_EX_NOREDIRECTIONBITMAP) | WS_EX_LAYERED);
            SetLayeredWindowAttributes(window_, RGB(1, 2, 3), 100, LWA_ALPHA | LWA_COLORKEY);
        }
        return true;
    }

    void paint(HDC fallback) {
        RECT client{};
        GetClientRect(window_, &client);
        RECT windowBounds{};
        GetWindowRect(window_, &windowBounds);
        auto highlight = preview_.bounds;
        OffsetRect(&highlight, -windowBounds.left, -windowBounds.top);
        auto target = preview_.targetBounds;
        OffsetRect(&target, -windowBounds.left, -windowBounds.top);
        auto context = direct_ ? surface_.begin() : nullptr;
        auto ink = preview_.allowed ? style_.accent : style_.danger;
        auto textStr = preview_.allowed ? dropText(preview_.zone) : std::wstring(tr::get(tr::SmartCannotFit));
        const wchar_t* text = textStr.c_str();
        if (context) {
            Canvas canvas{context, device_->write, style_};
            float shown = ease(open_);
            auto box = D2D1::RectF((float)highlight.left + 2, (float)highlight.top + 2,
                                  (float)highlight.right - 2, (float)highlight.bottom - 2);
            canvas.fill(box, radius::Card, render::color(ink, .14f * shown));
            canvas.stroke(box, radius::Card, render::color(ink, .85f * shown), style_.px(2));
            if (preview_.zone != tiletree::DropZone::Fill && target.right > target.left && target.bottom > target.top) {
                canvas.stroke(render::rect(target), radius::Card, canvas.fg(.2f * shown));
                float middleX = (target.left + target.right) / 2.f, middleY = (target.top + target.bottom) / 2.f;
                float inset = style_.px(26), half = style_.px(14);
                D2D1_POINT_2F positions[] = {{target.left + inset, middleY}, {target.right - inset, middleY},
                                            {middleX, target.top + inset}, {middleX, target.bottom - inset}, {middleX, middleY}};
                const wchar_t* labels[] = {L"←", L"→", L"↑", L"↓", L"⇄"};
                for (int index = 0; index < 5; ++index) {
                    auto position = positions[index];
                    bool selected = (int)preview_.zone == index + 1;
                    auto marker = D2D1::RectF(position.x - half, position.y - half, position.x + half, position.y + half);
                    canvas.fill(marker, radius::Chip, render::color(selected ? ink : style_.bg, .94f * shown));
                    RECT caption{(LONG)marker.left, (LONG)marker.top, (LONG)marker.right, (LONG)marker.bottom};
                    canvas.text(labels[index], caption, font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                render::color(selected ? style_.bg : style_.fg, shown), DWRITE_TEXT_ALIGNMENT_CENTER);
                }
            }
            float width = std::min((float)(highlight.right - highlight.left) - style_.px(12),
                                   measure(device_->write, text, style_.face, font::Caption * style_.s) + style_.px(32));
            float centerX = (highlight.left + highlight.right) / 2.f, centerY = (highlight.top + highlight.bottom) / 2.f;
            auto pill = D2D1::RectF(centerX - width / 2, centerY - style_.px(16),
                                   centerX + width / 2, centerY + style_.px(16));
            canvas.fill(pill, radius::Chip, render::color(style_.bg, .95f * shown));
            RECT caption{(LONG)pill.left, (LONG)pill.top, (LONG)pill.right, (LONG)pill.bottom};
            canvas.text(text, caption, font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                        render::color(ink, shown), DWRITE_TEXT_ALIGNMENT_CENTER);
            if (preview_.zone != tiletree::DropZone::Fill && target.right > target.left && client.right >= style_.px(300) && client.bottom >= style_.px(180)) { // the hint explains the zone markers: only where there are some
                auto hintWidth = std::min((float)client.right - style_.px(20),
                                          measure(device_->write, tr::get(tr::SmartDropHint), style_.face,
                                                   font::Small * style_.s) + style_.px(24));
                auto hintBox = D2D1::RectF((client.right - hintWidth) / 2, client.bottom - style_.px(66),
                                          (client.right + hintWidth) / 2, client.bottom - style_.px(42));
                canvas.fill(hintBox, radius::Chip, render::color(style_.bg, .9f * shown));
                RECT hint{(LONG)hintBox.left, (LONG)hintBox.top, (LONG)hintBox.right, (LONG)hintBox.bottom};
                canvas.text(tr::get(tr::SmartDropHint), hint, font::Small, DWRITE_FONT_WEIGHT_NORMAL,
                            canvas.fg(.85f * shown), DWRITE_TEXT_ALIGNMENT_CENTER);
            }
            surface_.end();
        } else {
            auto clear = CreateSolidBrush(RGB(1, 2, 3));
            FillRect(fallback, &client, clear);
            DeleteObject(clear);
            auto brush = CreateSolidBrush(ink);
            FillRect(fallback, &highlight, brush);
            DeleteObject(brush);
            SetBkMode(fallback, TRANSPARENT);
            SetTextColor(fallback, style_.fg);
            DrawTextW(fallback, text, -1, &highlight, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }

    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM first, LPARAM second) {
        auto self = (TilingOverlay*)GetWindowLongPtrW(window, GWLP_USERDATA);
        if (message == WM_NCCREATE) {
            self = (TilingOverlay*)((CREATESTRUCTW*)second)->lpCreateParams;
            SetWindowLongPtrW(window, GWLP_USERDATA, (LONG_PTR)self);
        }
        if (!self) return DefWindowProcW(window, message, first, second);
        Activity active(self->host_);
        if (message == WM_NCHITTEST) return HTTRANSPARENT;
        if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        if (message == WM_ERASEBKGND) return 1;
        if (message == WM_TIMER && first == 1) {
            self->frames_.ack();
            double began = vsync::nowMs();
            self->tick();
            self->slow("tick", began);
            if (self->open_ < 1) {
                double now = vsync::nowMs();
                approach(self->open_, 1, (float)std::min((now - self->animationAt_) / 1000.0, .05), time::Open);
                self->animationAt_ = now;
                if (self->window_) InvalidateRect(self->window_, nullptr, FALSE);
            }
            return 0;
        }
        if (message == WM_PAINT) {
            PAINTSTRUCT painting{};
            double began = vsync::nowMs();
            auto target = BeginPaint(window, &painting);
            self->paint(target);
            EndPaint(window, &painting);
            self->slow("paint", began);
            return 0;
        }
        if (message == WM_DPICHANGED) {
            self->style_.init(self->host_.config, HIWORD(first));
            return 0;
        }
        return DefWindowProcW(window, message, first, second);
    }

    // A step of the overlay that takes long makes the pointer show the busy ring over it: one log line each time.
    void slow(const char* what, double began) {
        double spent = vsync::nowMs() - began;
        if (spent < 8) return;
        wchar_t line[120];
        swprintf(line, 120, L"drop overlay: %hs took %.1f ms", what, spent);
        startupLog(host_, line);
    }

public:
    void start(render::Device& device, const Host& host, HWND source) {
        end();
        if (!source || !GetPropW(source, L"NotNow.Generation")) return;
        host_ = host;
        device_ = &device;
        source_ = source;
        generation_ = (std::uint64_t)(UINT_PTR)GetPropW(source, L"NotNow.Generation");
        style_.init(host.config, GetDpiForWindow(source));
        if (ensure()) {
            if (!frames_.running()) frames_.start(window_, WM_TIMER, 1);
            frames_.enable(true);
        }
    }

    void tick() {
        if (!source_ || !IsWindow(source_) ||
            (std::uint64_t)(UINT_PTR)GetPropW(source_, L"NotNow.Generation") != generation_) {
            end();
            return;
        }
        POINT point{};
        GetCursorPos(&point);
        auto module = GetModuleHandleW(L"windows.dll");
        auto query = module ? (TilingPreviewFn)GetProcAddress(module, "QueryTilingPreview") : nullptr;
        TilingPreview next;
        if (!query || !query(source_, point, &next)) {
            if (window_) ShowWindow(window_, SW_HIDE);
            return;
        }
        present(next);
    }

    void present(const TilingPreview& next) {
        if (!window_) return;
        bool opening = !IsWindowVisible(window_);
        bool changed = opening || !EqualRect(&next.bounds, &preview_.bounds) ||
                       !EqualRect(&next.targetBounds, &preview_.targetBounds) ||
                       next.zone != preview_.zone || next.allowed != preview_.allowed;
        if (!changed) return;
        preview_ = next;
        auto bounds = next.bounds;
        if (!IsRectEmpty(&next.targetBounds)) UnionRect(&bounds, &next.bounds, &next.targetBounds);
        SetWindowPos(window_, HWND_TOPMOST, bounds.left, bounds.top, bounds.right - bounds.left,
                     bounds.bottom - bounds.top, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        style_.init(host_.config, GetDpiForWindow(window_));
        auto accessibleName = next.allowed ? dropText(next.zone) : std::wstring(tr::get(tr::SmartCannotFit));
        SetWindowTextW(window_, accessibleName.c_str());
        SetPropW(window_, L"NotNow.Drop.Allowed", (HANDLE)(UINT_PTR)(next.allowed ? 1 : 2));
        SetPropW(window_, L"NotNow.Drop.Zone", (HANDLE)(UINT_PTR)(int)next.zone);
        BOOL animations = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0);
        if (ini(host_.config, L"windows", L"motion", L"system") == L"off") animations = FALSE;
        if (opening && animations) {
            open_ = 0;
            animationAt_ = vsync::nowMs();
        } else open_ = 1;
        InvalidateRect(window_, nullptr, FALSE);
    }

    void end() {
        source_ = nullptr;
        frames_.enable(false);
        if (window_) {
            ShowWindow(window_, SW_HIDE);
        }
    }

    void destroy() {
        end();
        frames_.stop();
        surface_.detach();
        if (window_) DestroyWindow(window_);
        window_ = nullptr;
        UnregisterClassW(L"NotNow.TilingDrop", module());
    }
};

class TilingNotice {
    std::wstring className_;
    HWND window_ = nullptr, target_ = nullptr;
    std::uint64_t generation_ = 0;
    int reason_ = 0;
    Host host_{};
    Style style_;
    render::Device* device_ = nullptr;
    render::HwndTarget surface_;
    HFONT font_ = nullptr, titleFont_ = nullptr;
    HBRUSH background_ = nullptr;
    bool direct_ = false;
    vsync::Pump frames_;
    float open_ = 0;
    double last_ = 0;
    RECT rest_{};
    bool closing_ = false;
    static HMODULE module() {
        HMODULE result = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          reinterpret_cast<LPCWSTR>(&proc), &result);
        return result;
    }
    void wake() {
        if (!frames_.running()) frames_.start(window_, WM_TIMER, 2);
        last_ = vsync::nowMs();
        frames_.enable(true);
    }

    // Reason 16 (another layout program is running): `generation_` carries the program's number + 1 in layoutconflict::programs().
    bool conflictProgram() const {
        return reason_ == 16 && generation_ >= 1 && generation_ <= layoutconflict::programs().size();
    }
    std::wstring conflictText() const {
        std::wstring name = layoutconflict::programs()[(size_t)generation_ - 1].name;
        return tr::pick(L"NotNow is running alongside ", L"Вместе с NotNow работает ") + name +
               tr::pick(L". Windows may jump around. Turn off tiling in one of the programs.",
                        L". Окна могут прыгать. Выключите раскладку в одной из программ.");
    }
    bool validTarget() const {
        if (reason_ == 16) return conflictProgram() && !target_;
        if (reason_ >= 3 && reason_ <= 15 && !target_ && !generation_) return true;
        return IsWindow(target_) && generation_ &&
               (std::uint64_t)(UINT_PTR)GetPropW(target_, L"NotNow.Generation") == generation_;
    }

    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM first, LPARAM second) {
        auto self = (TilingNotice*)GetWindowLongPtrW(window, GWLP_USERDATA);
        if (message == WM_NCCREATE) {
            self = (TilingNotice*)((CREATESTRUCTW*)second)->lpCreateParams;
            SetWindowLongPtrW(window, GWLP_USERDATA, (LONG_PTR)self);
        }
        if (!self) return DefWindowProcW(window, message, first, second);
        Activity active(self->host_);
        if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        if (message == WM_ERASEBKGND) return 1;
        if (message == WM_CTLCOLORSTATIC) {
            SetTextColor((HDC)first, self->style_.fg);
            SetBkColor((HDC)first, self->style_.bg);
            return (LRESULT)self->background_;
        }
        if (message == WM_COMMAND && HIWORD(first) == BN_CLICKED) {
            if (self->closing_) return 0;
            int action = LOWORD(first);
            if (self->reason_ == 16) { // NotNow only switches its own tiling off or stays quiet; the other program is never touched
                if (action == 1) command(self->host_, DisableTiling);
                if (action == 2 && self->conflictProgram()) {
                    auto id = layoutconflict::programs()[(size_t)self->generation_ - 1].id;
                    auto quiet = ini(self->host_.config, L"windows", layoutconflict::QuietKey);
                    writeConfigValue(self->host_.config, L"windows", layoutconflict::QuietKey,
                                     layoutconflict::withQuiet(quiet, id).c_str());
                }
                self->hide();
                return 0;
            }
            if (action == 1 && self->reason_ <= 2 && self->validTarget())
                command(self->host_, RetryTiling, (LPARAM)self->target_);
            if (action == 2) command(self->host_, ShowSettings);
            self->hide();
            return 0;
        }
        if (message == WM_CLOSE) { self->hide(); return 0; }
        if (message == WM_TIMER && first == 2) {
            self->frames_.ack();
            double now = vsync::nowMs();
            float dt = (float)std::clamp((now - self->last_) / 1000, 0.0, .05);
            self->last_ = now;
            bool moving = motion::popupStep(self->open_, !self->closing_, dt, reducedMotion());
            float visible = ease(self->open_);
            SetLayeredWindowAttributes(window, 0, (BYTE)(255 * visible), LWA_ALPHA);
            SetWindowPos(window, nullptr, self->rest_.left, self->rest_.top + (int)popupOffset(visible, self->style_.s),
                         0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            if (self->closing_ && self->open_ == 0) ShowWindow(window, SW_HIDE);
            if (!moving) self->frames_.enable(false);
            return 0;
        }
        if (message == WM_TIMER && first == 1) {
            POINT point{};
            RECT bounds{};
            GetCursorPos(&point);
            GetWindowRect(window, &bounds);
            if (PtInRect(&bounds, point) || IsChild(window, GetFocus())) SetTimer(window, 1, 5000, nullptr);
            else self->hide();
            return 0;
        }
        if (message == WM_DRAWITEM) {
            auto item = (DRAWITEMSTRUCT*)second;
            if (item->CtlType != ODT_BUTTON) return FALSE;
            if (drawOwnerButton(*self->device_, self->style_, item, item->CtlID == 1 ? Kind::Primary : Kind::Normal, false, self->style_.bg)) return TRUE;
            bool primary = item->CtlID == 1;
            FillRect(item->hDC, &item->rcItem, self->background_);
            auto ink = primary ? self->style_.accent : blend(self->style_.bg, self->style_.fg, 10);
            if (item->itemState & ODS_SELECTED) ink = shade(ink, 80);
            auto brush = CreateSolidBrush(ink);
            auto pen = CreatePen(PS_SOLID, 1, ink);
            auto oldBrush = SelectObject(item->hDC, brush);
            auto oldPen = SelectObject(item->hDC, pen);
            RoundRect(item->hDC, item->rcItem.left, item->rcItem.top, item->rcItem.right, item->rcItem.bottom,
                      (int)self->style_.px(2 * ui::radius::Button), (int)self->style_.px(2 * ui::radius::Button));
            SelectObject(item->hDC, oldBrush);
            SelectObject(item->hDC, oldPen);
            DeleteObject(brush);
            DeleteObject(pen);
            auto oldFont = SelectObject(item->hDC, self->font_);
            SetBkMode(item->hDC, TRANSPARENT);
            SetTextColor(item->hDC, primary ? self->style_.bg : self->style_.fg);
            wchar_t text[128]{};
            GetWindowTextW(item->hwndItem, text, 128);
            DrawTextW(item->hDC, text, -1, &item->rcItem, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            if (item->itemState & ODS_FOCUS) {
                auto focus = item->rcItem;
                InflateRect(&focus, -3, -3);
                DrawFocusRect(item->hDC, &focus);
            }
            SelectObject(item->hDC, oldFont);
            return TRUE;
        }
        if (message == WM_PAINT) {
            PAINTSTRUCT painting{};
            auto fallback = BeginPaint(window, &painting);
            RECT client{};
            GetClientRect(window, &client);
            auto context = self->surface_.begin(*self->device_, window);
            if (context) {
                Canvas canvas{context, self->device_->write, self->style_};
                canvas.fill(render::rect(client), radius::Card, render::color(self->style_.bg));
                canvas.stroke(render::rect(client), radius::Card, canvas.fg(alpha::Border));
                self->surface_.end();
            } else FillRect(fallback, &client, self->background_);
            EndPaint(window, &painting);
            return 0;
        }
        return DefWindowProcW(window, message, first, second);
    }

public:
    explicit TilingNotice(std::wstring className = L"NotNow.TilingNotice") : className_(std::move(className)) {}
    void show(render::Device& device, const Host& host, WPARAM packet, HWND target) {
        destroy();
        generation_ = (std::uint64_t)(packet >> 8);
        reason_ = (int)(packet & 255);
        target_ = target;
        if (!validTarget() || reason_ < 1 || reason_ > 16) return;
        host_ = host;
        device_ = &device;
        WNDCLASSW definition{};
        definition.hInstance = module();
        definition.lpfnWndProc = proc;
        definition.lpszClassName = className_.c_str();
        definition.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        RegisterClassW(&definition);
        const tr::Id messages[] = {tr::SmartNoSpace, tr::SmartRefused, tr::SmartMoveRejected, tr::SmartKeysUnavailable,
            tr::SmartUndoConflict, tr::LayoutSaved, tr::LayoutRestored, tr::LayoutWriteFailed, tr::LayoutMatchFailed,
            tr::LayoutFitFailed, tr::LayoutUnavailable, tr::RibbonUnavailable, tr::GroupUnavailable, tr::GroupRejected};
        std::wstring text = reason_ == 15 ? std::wstring(tr::pick(L"This window belongs to a program running as administrator, and Windows does not let NotNow change it. To keep it on top, start NotNow as administrator too.",
                                             L"Это окно принадлежит программе, запущенной от имени администратора, и Windows не разрешает NotNow им управлять. Чтобы закрепить такое окно, запустите NotNow тоже от имени администратора."))
                                        : reason_ == 16 ? conflictText()
                                        : std::wstring(tr::get(messages[reason_ - 1]));
        window_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE |
                                     WS_EX_CONTROLPARENT,
                                  definition.lpszClassName, text.c_str(), WS_POPUP | WS_CLIPCHILDREN, 0, 0, 1, 1,
                                  nullptr, nullptr, definition.hInstance, this);
        if (!window_) return;
        MONITORINFO monitor{sizeof(monitor)};
        GetMonitorInfoW(MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST), &monitor);
        SetWindowPos(window_, nullptr, monitor.rcWork.left, monitor.rcWork.top, 1, 1, SWP_NOACTIVATE | SWP_NOZORDER);
        auto dpi = GetDpiForWindow(window_);
        style_.init(host.config, dpi);
        background_ = CreateSolidBrush(style_.bg);
        font_ = CreateFontW(-(int)style_.px(font::Paragraph), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, style_.face.c_str());
        titleFont_ = CreateFontW(-(int)style_.px(font::Title), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, style_.face.c_str());
        int width = std::min(MulDiv(reason_ == 16 ? 540 : 440, dpi, 96), (int)(monitor.rcWork.right - monitor.rcWork.left) - MulDiv(24, dpi, 96));
        int height = MulDiv(206, dpi, 96);
        int padding = MulDiv(18, dpi, 96);
        auto control = [&](const wchar_t* type, const wchar_t* caption, DWORD style, int id, int left, int top, int extent, int band) {
            auto child = CreateWindowExW(0, type, caption, WS_CHILD | WS_VISIBLE | style, left, top, extent, band,
                                          window_, (HMENU)(INT_PTR)id, definition.hInstance, nullptr);
            SendMessageW(child, WM_SETFONT, (WPARAM)(id == 10 ? titleFont_ : font_), TRUE);
            if (id >= 1 && id <= 3) NativeButton::attach(child);
        };
        control(L"STATIC", reason_ == 16 ? tr::pick(L"Another window layout", L"Другая раскладка окон") : reason_ == 15 ? tr::pick(L"Pin on top", L"Поверх всех окон") : tr::get(reason_ == 4 ? tr::PrefKeys : reason_ >= 13 || ini(host.config, L"windows", L"layout") == L"groups" ? tr::GroupsLayout : reason_ == 12 || ini(host.config, L"windows", L"layout") == L"ribbon" ?
            tr::RibbonLayout : tr::MenuLayoutSmart), SS_LEFT, 10, padding, padding, width - 2 * padding, MulDiv(24, dpi, 96));
        control(L"STATIC", text.c_str(), SS_LEFT, 11, padding, MulDiv(49, dpi, 96), width - 2 * padding, MulDiv(88, dpi, 96));
        int spacing = MulDiv(8, dpi, 96), buttonWidth = (width - 2 * padding - 2 * spacing) / 3;
        if (reason_ == 16) buttonWidth = (width - 2 * padding - spacing) / 2; // two long captions
        for (int index = 0; index < (reason_ == 16 ? 2 : 3); ++index) {
            auto caption = reason_ == 16 ? (index == 0 ? tr::pick(L"Turn off NotNow tiling", L"Выключить раскладку NotNow")
                                                       : tr::pick(L"Don't show again", L"Больше не показывать")) :
                           index == 0 ? tr::get(reason_ >= 3 ? tr::SmartAcknowledge : tr::SmartRetry) :
                           index == 1 ? tr::pick(L"Settings", L"Настройки") : tr::get(tr::TaskClose);
            control(L"BUTTON", caption, BS_OWNERDRAW | WS_TABSTOP, index + 1,
                     padding + index * (buttonWidth + spacing), MulDiv(152, dpi, 96), buttonWidth, MulDiv(34, dpi, 96));
        }
        direct_ = false;
        surface_.software = true;
        if (!direct_) {
            SetWindowLongPtrW(window_, GWL_EXSTYLE, GetWindowLongPtrW(window_, GWL_EXSTYLE) & ~WS_EX_NOREDIRECTIONBITMAP);
            SetWindowRgn(window_, CreateRoundRectRgn(0, 0, width + 1, height + 1, MulDiv((int)(2 * ui::radius::Card), dpi, 96), MulDiv((int)(2 * ui::radius::Card), dpi, 96)), FALSE); // the card drawn in it
        }
        SetPropW(window_, L"NotNow.TilingNoticeReason", (HANDLE)(UINT_PTR)reason_);
        SetPropW(window_, L"NotNow.TilingNoticeTarget", target_);
        closing_ = false;
        open_ = reducedMotion() ? 1.f : 0.f;
        rest_ = {monitor.rcWork.right - width - padding, monitor.rcWork.bottom - height - padding, 0, 0};
        SetLayeredWindowAttributes(window_, 0, reducedMotion() ? 255 : 0, LWA_ALPHA);
        SetWindowPos(window_, HWND_TOPMOST, monitor.rcWork.right - width - padding,
                     monitor.rcWork.bottom - height - padding, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        SetTimer(window_, 1, 12000, nullptr);
        wake();
        NotifyWinEvent(EVENT_SYSTEM_ALERT, window_, OBJID_CLIENT, CHILDID_SELF);
    }

    BOOL filter(MSG* message) {
        if (!window_ || !IsWindowVisible(window_) || (message->hwnd != window_ && !IsChild(window_, message->hwnd))) return FALSE;
        if (message->message == WM_KEYDOWN && message->wParam == VK_ESCAPE) { hide(); return TRUE; }
        return IsDialogMessageW(window_, message);
    }

    void refresh(render::Device& device, const Host& host) {
        if (window_ && IsWindowVisible(window_)) show(device, host, ((WPARAM)generation_ << 8) | reason_, target_);
    }

    void hide() {
        if (window_ && IsWindowVisible(window_) && !closing_) { KillTimer(window_, 1); closing_ = true; wake(); }
    }

    void destroy() {
        frames_.stop();
        surface_.drop();
        if (window_) DestroyWindow(window_);
        window_ = nullptr;
        if (font_) DeleteObject(font_);
        if (titleFont_) DeleteObject(titleFont_);
        if (background_) DeleteObject(background_);
        font_ = titleFont_ = nullptr;
        background_ = nullptr;
        UnregisterClassW(className_.c_str(), module());
    }
};
}
