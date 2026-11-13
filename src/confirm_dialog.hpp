#pragma once
#include "ui_kit.hpp"
#include "vsync.hpp"

// The modal question of the app for what cannot be undone (empty the recycle bin, delete permanently).
// A card centred over Files: title, text, a destructive button and Cancel. Files is disabled while it is open (a
// real modal loop, like a system dialog), Enter presses the focused button (Cancel first: an irreversible action
// is never one stray Enter away), Tab/arrows move the focus, Esc cancels, the card can be dragged by its body.
// Opens with the popup rule (fade + 8 px slide, ui::time::Open; instant with reduced motion).
// Tests: class "NotNow.FilesDialog", WM_COMMAND IDOK / IDCANCEL answer it.
namespace filesdialog {
struct Spec {
    std::wstring title, text, confirm, cancel;
    std::wstring* color = nullptr; // optional colour editor; committed only by the affirmative answer
    std::wstring* input = nullptr;
    bool primary = false; // the confirm button is the accent one (a plain notice or question), not the red irreversible one
    // An empty `cancel` makes a one-button notice.
};
struct State {
    const Spec* spec = nullptr;
    ui::Style st;
    render::Device* device = nullptr;
    render::HwndTarget target;
    vsync::Pump frames;
    ui::Press press;
    RECT buttons[2]{}; // 0 = confirm, 1 = cancel
    float hot[2]{}, open = 0.f;
    int hover = -1, focus = 1, held = -1;
    bool done = false, result = false, closing = false, valid = true;
    HWND window = nullptr, edit = nullptr;
    HWND nativeButtons[2]{};
    HFONT editFont = nullptr;
    HBRUSH editBrush = nullptr;
    RECT rest{}, plane{}, hue{}, field{};
    float h = 0, saturation = 0, value = 0;
    std::wstring hex;
    double last = 0;
    int titleHeight = 0, textHeight = 0;
};
inline State* of(HWND window) { return (State*)GetWindowLongPtrW(window, GWLP_USERDATA); }
inline void wake(HWND window, State& d) {
    d.last = vsync::nowMs();
    if (!d.frames.running()) d.frames.start(window, WM_TIMER, 1);
    d.frames.enable(true);
}
inline void finish(State& d, bool yes) {
    if (d.closing || (yes && !d.valid)) return;
    d.result = yes;
    d.closing = true;
    d.press.up();
    wake(d.window, d);
}
// Colour-space arithmetic, rather than theme colours: HSV is the data being edited.
inline COLORREF hsv(float hue, float saturation, float value) {
    float sector = hue * 6, chroma = value * saturation;
    float x = chroma * (1 - std::fabs(std::fmod(sector, 2.f) - 1)), m = value - chroma;
    float r = 0, g = 0, b = 0;
    switch ((int)sector % 6) {
        case 0: r = chroma; g = x; break;
        case 1: r = x; g = chroma; break;
        case 2: g = chroma; b = x; break;
        case 3: g = x; b = chroma; break;
        case 4: r = x; b = chroma; break;
        case 5: r = chroma; b = x; break;
    }
    auto byte = [](float f) { return (DWORD)std::lround(std::clamp(f, 0.f, 1.f) * 255); };
    return byte(r + m) | (byte(g + m) << 8) | (byte(b + m) << 16);
}
inline bool readHex(State& d, const std::wstring& text) {
    d.valid = text.size() == 6 && text.find_first_not_of(L"0123456789abcdefABCDEF") == std::wstring::npos;
    if (!d.valid) return false;
    unsigned long rgb = std::wcstoul(text.c_str(), nullptr, 16);
    float r = ((rgb >> 16) & 255) / 255.f, g = ((rgb >> 8) & 255) / 255.f, b = (rgb & 255) / 255.f;
    float hi = std::max({r, g, b}), lo = std::min({r, g, b}), delta = hi - lo;
    d.value = hi;
    d.saturation = hi > 0 ? delta / hi : 0;
    if (delta > 0) {
        float h = hi == r ? (g - b) / delta : hi == g ? 2 + (b - r) / delta : 4 + (r - g) / delta;
        d.h = (h < 0 ? h + 6 : h) / 6;
    }
    d.hex = text;
    return true;
}
inline void colorAt(State& d, POINT p) {
    if (d.held == 2) {
        d.saturation = std::clamp((p.x - d.plane.left) / (float)std::max(1L, d.plane.right - d.plane.left), 0.f, 1.f);
        d.value = 1 - std::clamp((p.y - d.plane.top) / (float)std::max(1L, d.plane.bottom - d.plane.top), 0.f, 1.f);
    } else if (d.held == 3)
        d.h = std::clamp((p.y - d.hue.top) / (float)std::max(1L, d.hue.bottom - d.hue.top), 0.f, .99999f);
    else return;
    COLORREF value = hsv(d.h, d.saturation, d.value);
    wchar_t text[8];
    swprintf(text, 8, L"%02X%02X%02X", GetRValue(value), GetGValue(value), GetBValue(value));
    d.hex = text;
    d.valid = true;
    SetWindowTextW(d.edit, text);
    InvalidateRect(d.window, nullptr, FALSE);
}
inline void drawColor(const ui::Canvas& c, State& d) {
    // Temporary bitmaps belong to this render target, including after a device reset.
    for (int part = 0; part < 2; ++part) {
        constexpr int W = 128, H = 128;
        std::vector<DWORD> pixels(W * H);
        for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
            COLORREF color = part ? hsv(y / (float)H, 1, 1) : hsv(d.h, x / (float)(W - 1), 1 - y / (float)(H - 1));
            pixels[y * W + x] = 0xff000000u | (DWORD(GetRValue(color)) << 16) | (DWORD(GetGValue(color)) << 8) | GetBValue(color);
        }
        ID2D1Bitmap* bitmap = nullptr;
        c.rt->CreateBitmap(D2D1::SizeU(W, H), pixels.data(), W * 4,
            D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)), &bitmap);
        if (bitmap) c.rt->DrawBitmap(bitmap, render::rect(part ? d.hue : d.plane));
        render::release(bitmap);
    }
    float x = d.plane.left + d.saturation * (d.plane.right - d.plane.left);
    float y = d.plane.top + (1 - d.value) * (d.plane.bottom - d.plane.top), s = d.st.s;
    auto mark = D2D1::RectF(x - 5 * s, y - 5 * s, x + 5 * s, y + 5 * s);
    c.stroke(mark, 5, render::color(d.st.bg), 3 * s);
    c.stroke(mark, 5, c.fg(), s);
    y = d.hue.top + d.h * (d.hue.bottom - d.hue.top);
    c.stroke(D2D1::RectF(d.hue.left - 2 * s, y - 3 * s, d.hue.right + 2 * s, y + 3 * s), 2, c.fg(), 2 * s);
    ui::field(c, render::rect(d.field), GetFocus() == d.edit);
    c.fill(D2D1::RectF(d.plane.left, d.field.top, d.plane.left + 40 * s, d.field.bottom), ui::radius::Field,
           render::color(hsv(d.h, d.saturation, d.value)));
    c.stroke(D2D1::RectF(d.plane.left, d.field.top, d.plane.left + 40 * s, d.field.bottom), ui::radius::Field, c.fg(ui::alpha::CheckBorder));
    if (!d.valid) c.stroke(render::rect(d.field), ui::radius::Field, render::color(d.st.danger));
}
inline int hit(State& d, POINT point) {
    for (int index = 0; index < 2; ++index)
        if (PtInRect(&d.buttons[index], point)) return index;
    if (d.spec->color && PtInRect(&d.plane, point)) return 2;
    if (d.spec->color && PtInRect(&d.hue, point)) return 3;
    return -1;
}
inline void paint(HWND window, State& d) {
    PAINTSTRUCT paint{};
    BeginPaint(window, &paint);
    if (auto context = d.target.begin(*d.device, window)) {
        RECT client{};
        GetClientRect(window, &client);
        ui::Canvas canvas{context, d.device->write, d.st};
        context->Clear(render::color(d.st.bg));
        if (d.st.glass) // the same sheen and hairline as every glass card; the window stays opaque because its controls are native
            glass::decorate(context, D2D1::RectF(0, 0, (float)client.right, (float)client.bottom), glass::Radius * d.st.s, d.st.bg, d.st.s, 0.f);
        float s = d.st.s;
        int pad = (int)(ui::space::Large * s + .5f);
        canvas.text(d.spec->title, {pad, pad, client.right - pad, pad + d.titleHeight}, ui::font::Heading + 1,
                    DWRITE_FONT_WEIGHT_SEMI_BOLD, canvas.fg());
        int textTop = pad + d.titleHeight + (int)(8 * s + .5f);
        canvas.paragraph(d.spec->text, {pad, textTop, client.right - pad, textTop + d.textHeight}, ui::font::Paragraph,
                         canvas.fg(ui::alpha::TextDim));
        if (d.spec->color) drawColor(canvas, d);
        else if (d.spec->input) ui::field(canvas, render::rect(d.field), GetFocus() == d.edit);
        d.target.end();
    }
    EndPaint(window, &paint);
}
inline LRESULT CALLBACK proc(HWND window, UINT message, WPARAM first, LPARAM second) {
    auto d = of(window);
    if (!d) return DefWindowProcW(window, message, first, second);
    if (d->closing && (message == WM_COMMAND || message == WM_KEYDOWN || message == WM_LBUTTONDOWN || message == WM_LBUTTONUP)) return 0;
    switch (message) {
        case WM_PAINT: paint(window, *d); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_DRAWITEM: {
            auto item = reinterpret_cast<DRAWITEMSTRUCT*>(second);
            auto kind = item->CtlID == IDCANCEL ? ui::Kind::Normal : (d->spec->color || d->spec->input || d->spec->primary) ? ui::Kind::Primary : ui::Kind::Destructive;
            return ui::drawOwnerButton(*d->device, d->st, item, kind, false, d->st.bg);
        }
        case WM_CTLCOLOREDIT: {
            SetTextColor((HDC)first, d->st.fg);
            SetBkColor((HDC)first, d->st.field);
            return (LRESULT)d->editBrush;
        }
        case WM_COMMAND:
            if ((HWND)second == d->edit && (HIWORD(first) == EN_SETFOCUS || HIWORD(first) == EN_KILLFOCUS)) {
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            }
            if ((HWND)second == d->edit && HIWORD(first) == EN_CHANGE) {
                wchar_t text[256]{};
                GetWindowTextW(d->edit, text, 256);
                if (d->spec->color) readHex(*d, text);
                else d->hex = text;
                EnableWindow(d->nativeButtons[0], d->valid);
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            }
            if (LOWORD(first) == IDOK || LOWORD(first) == IDCANCEL) finish(*d, LOWORD(first) == IDOK);
            return 0;
        case WM_KEYDOWN:
            if (first == VK_ESCAPE) finish(*d, false);
            if (first == VK_RETURN || first == VK_SPACE) finish(*d, d->focus == 0);
            if (first == VK_TAB || first == VK_LEFT || first == VK_RIGHT) {
                if (d->nativeButtons[1]) {
                    d->focus = 1 - d->focus;
                SetFocus(d->nativeButtons[d->focus]);
                }
            }
            return 0;
        case WM_MOUSEMOVE: {
            if (d->held >= 2) colorAt(*d, {GET_X_LPARAM(second), GET_Y_LPARAM(second)});
            int over = hit(*d, {GET_X_LPARAM(second), GET_Y_LPARAM(second)});
            if (over != d->hover) { d->hover = over; wake(window, *d); }
            TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, window, 0};
            TrackMouseEvent(&tracking);
            return 0;
        }
        case WM_MOUSELEAVE: d->hover = -1; wake(window, *d); return 0;
        case WM_LBUTTONDOWN:
            d->held = hit(*d, {GET_X_LPARAM(second), GET_Y_LPARAM(second)});
            if (d->held >= 0) {
                SetCapture(window);
                d->press.down(d->held);
                if (d->held < 2) d->focus = d->held;
                SetFocus(window);
                wake(window, *d);
                colorAt(*d, {GET_X_LPARAM(second), GET_Y_LPARAM(second)});
            } else { // the card moves when dragged by its body
                ReleaseCapture();
                SendMessageW(window, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            }
            return 0;
        case WM_LBUTTONUP: {
            int over = hit(*d, {GET_X_LPARAM(second), GET_Y_LPARAM(second)}), held = d->held;
            d->held = -1;
            d->press.up();
            if (GetCapture() == window) ReleaseCapture();
            wake(window, *d);
            if (held >= 0 && held < 2 && over == held) finish(*d, held == 0);
            return 0;
        }
        case WM_CAPTURECHANGED: d->held = -1; d->press.up(); wake(window, *d); return 0;
        case WM_CLOSE: finish(*d, false); return 0;
        case WM_DESTROY: d->result = false; d->done = true; return 0;
        case WM_EXITSIZEMOVE: GetWindowRect(window, &d->rest); return 0;
        case WM_TIMER: {
            d->frames.ack();
            double now = vsync::nowMs();
            float elapsed = (float)std::min(.05, (now - d->last) / 1000.0);
            d->last = now;
            bool reduced = ui::reducedMotion(), moving = d->press.step(elapsed, reduced);
            for (int index = 0; index < 2; ++index)
                moving |= ui::approach(d->hot[index], index == d->hover ? 1.f : 0.f, elapsed, ui::time::Hover);
            if (d->open < 1.f || d->closing) {
                moving |= motion::popupStep(d->open, !d->closing, elapsed, reduced);
                float eased = motion::ease(d->open);
                SetLayeredWindowAttributes(window, 0, (BYTE)(255 * eased), LWA_ALPHA);
                SetWindowPos(window, nullptr, d->rest.left, d->rest.top + (int)ui::popupOffset(eased, d->st.s), 0, 0,
                             SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                if (d->closing && d->open == 0) d->done = true;
            }
            InvalidateRect(window, nullptr, FALSE);
            if (!moving) d->frames.enable(false);
            return 0;
        }
    }
    return DefWindowProcW(window, message, first, second);
}
// Asks and returns true for the destructive answer. The owner is disabled while the question is open.
inline bool ask(render::Device& device, const ui::Style& st, HWND owner, const Spec& spec) {
    if (!device.factories()) return false;
    HMODULE instance = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                      reinterpret_cast<LPCWSTR>(&proc), &instance);
    WNDCLASSW type{};
    type.lpfnWndProc = proc;
    type.hInstance = instance;
    type.lpszClassName = L"NotNow.FilesDialog";
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    bool registered = RegisterClassW(&type) != 0;
    State d;
    d.spec = &spec;
    d.st = st;
    d.st.text = 1.f; // this card uses font tokens throughout, including when opened by Files
    d.device = &device;
    d.target.software = true;
    float s = st.s;
    int width = (int)(420 * s + .5f), pad = (int)(ui::space::Large * s + .5f), inner = width - 2 * pad;
    d.titleHeight = (int)(std::max(26.f, ui::font::Heading * 1.4f) * s + .5f);
    d.textHeight = (int)(ui::font::Paragraph * 1.5f * s + 4 * s + .5f);
    IDWriteTextFormat* format = nullptr;
    IDWriteTextLayout* layout = nullptr;
    if (SUCCEEDED(device.write->CreateTextFormat(st.face.c_str(), nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                  DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, ui::font::Paragraph * s, L"", &format))) {
        format->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
        if (SUCCEEDED(device.write->CreateTextLayout(spec.text.c_str(), (UINT32)spec.text.size(), format,
                      (float)inner, 10000.f, &layout))) {
            DWRITE_TEXT_METRICS metrics{};
            if (SUCCEEDED(layout->GetMetrics(&metrics))) d.textHeight = (int)std::ceil(metrics.height + 4 * s);
        }
    }
    render::release(layout); render::release(format);
    if (spec.color) {
        int top = pad + d.titleHeight + (int)(8 * s) + d.textHeight;
        d.plane = {pad, top, width - pad - (int)(44 * s), top + (int)(180 * s)};
        d.hue = {width - pad - (int)(28 * s), top, width - pad, d.plane.bottom};
        d.field = {pad + (int)(56 * s), d.plane.bottom + (int)(16 * s), width - pad, d.plane.bottom + (int)(54 * s)};
        readHex(d, *spec.color);
        d.textHeight += (int)(242 * s);
    } else if (spec.input) {
        int top = pad + d.titleHeight + (int)(16 * s) + d.textHeight;
        d.field = {pad, top, width - pad, top + (int)(38 * s)};
        d.hex = *spec.input;
        d.textHeight += (int)(54 * s);
    }
    int buttonHeight = (int)(34 * s + .5f), buttonTop = pad + d.titleHeight + (int)(8 * s) + d.textHeight + (int)(20 * s);
    int height = buttonTop + buttonHeight + pad;
    const bool single = spec.cancel.empty();
    d.focus = single ? 0 : 1;
    int cancelWidth = single ? 0 : (int)(std::max(96 * s, ui::measure(device.write, spec.cancel, st.face, ui::font::Text * s) + 36 * s) + .5f);
    int confirmWidth = (int)(std::max(120 * s, ui::measure(device.write, spec.confirm, st.face, ui::font::Text * s) + 36 * s) + .5f);
    d.buttons[1] = {width - pad - cancelWidth, buttonTop, width - pad, buttonTop + buttonHeight};
    const int gap = single ? 0 : (int)(10 * s);
    d.buttons[0] = {d.buttons[1].left - gap - confirmWidth, buttonTop, d.buttons[1].left - gap,
                    buttonTop + buttonHeight};
    RECT area{};
    if (!owner || !GetWindowRect(owner, &area)) SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0); // no owner (a worker thread): the work area
    int x = (area.left + area.right - width) / 2, y = (area.top + area.bottom - height) / 2 - (int)(40 * s);
    auto window = CreateWindowExW(WS_EX_LAYERED, type.lpszClassName, spec.title.c_str(),
                                  WS_POPUP | WS_CLIPCHILDREN, x, y, width, height, owner, nullptr, instance, nullptr);
    if (!window) { if (registered) UnregisterClassW(type.lpszClassName, instance); return false; }
    d.window = window;
    d.rest = {x, y, x + width, y + height};
    SetWindowLongPtrW(window, GWLP_USERDATA, (LONG_PTR)&d);
    if (spec.color || spec.input) {
        d.editBrush = CreateSolidBrush(st.field);
        d.editFont = CreateFontW(-(int)(ui::font::Text * s), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, st.face.c_str());
        auto label = CreateWindowW(L"STATIC", spec.color ? L"Hex" : spec.title.c_str(), WS_CHILD, 0, 0, 0, 0, window, nullptr, instance, nullptr);
        (void)label; // labels the adjacent native edit for accessibility
        d.edit = CreateWindowW(L"EDIT", d.hex.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | (spec.color ? ES_UPPERCASE : 0),
                              d.field.left + (int)(10 * s), d.field.top + (int)(7 * s),
                              d.field.right - d.field.left - (int)(20 * s), (int)(24 * s), window, (HMENU)100, instance, nullptr);
        SendMessageW(d.edit, WM_SETFONT, (WPARAM)d.editFont, FALSE);
        SendMessageW(d.edit, EM_SETLIMITTEXT, spec.color ? 6 : 64, 0);
    }
    for (int index = 0; index < (single ? 1 : 2); ++index) {
        auto& box = d.buttons[index];
        d.nativeButtons[index] = CreateWindowW(L"BUTTON", (index ? spec.cancel : spec.confirm).c_str(),
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, box.left, box.top, box.right - box.left, box.bottom - box.top,
            window, (HMENU)(INT_PTR)(index ? IDCANCEL : IDOK), instance, nullptr);
        ui::NativeButton::attach(d.nativeButtons[index]);
    }
    EnableWindow(d.nativeButtons[0], d.valid);
    DWORD rounding = ui::radius::windowCorners(); // as round as the cards inside ([appearance] cornerRadius)
    DwmSetWindowAttribute(window, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &rounding, sizeof(rounding));
    COLORREF border = ui::blend(st.bg, st.fg, (int)(ui::alpha::Border * 100)); // the hairline every other window has
    if (st.glass) glass::noBorder(window); // glass: the card draws its own edge (no second, brighter system line)
    else DwmSetWindowAttribute(window, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof(border));
    SetLayeredWindowAttributes(window, 0, ui::reducedMotion() ? 255 : 0, LWA_ALPHA);
    if (ui::reducedMotion()) d.open = 1.f;
    EnableWindow(owner, FALSE);
    ShowWindow(window, SW_SHOW);
    SetForegroundWindow(window);
    SetFocus(d.nativeButtons[single ? 0 : 1]);
    // A picked colour is edited, not replaced: no system-blue selection over it.
    if (d.edit) { SetFocus(d.edit); SendMessageW(d.edit, EM_SETSEL, d.spec->color ? (WPARAM)d.hex.size() : 0, -1); }
    wake(window, d);
    MSG message{};
    while (!d.done) {
        BOOL got = GetMessageW(&message, nullptr, 0, 0);
        if (got <= 0) {
            if (got == 0) PostQuitMessage((int)message.wParam);
            break;
        }
        if (message.message == WM_KEYDOWN && (message.hwnd == window || IsChild(window, message.hwnd))) {
            if (message.wParam == VK_ESCAPE) { finish(d, false); continue; }
            if (message.wParam == VK_RETURN) {
                finish(d, message.hwnd == d.edit || message.hwnd == d.nativeButtons[0] || (message.hwnd == window && d.focus == 0));
                continue;
            }
        }
        if (IsDialogMessageW(window, &message)) continue;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    // Enable the owner and hand it the activation before the card goes, or Windows activates some other window.
    EnableWindow(owner, TRUE);
    SetActiveWindow(owner);
    d.frames.stop();
    SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    d.target.drop();
    if (IsWindow(window)) DestroyWindow(window);
    if (d.editFont) DeleteObject(d.editFont);
    if (d.editBrush) DeleteObject(d.editBrush);
    if (d.result && spec.color) *spec.color = d.hex;
    if (d.result && spec.input) *spec.input = d.hex;
    if (registered) UnregisterClassW(type.lpszClassName, instance);
    return d.result;
}
} // namespace filesdialog
