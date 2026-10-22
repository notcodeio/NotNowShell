#pragma once
#include "ui_kit.hpp"
#include "vsync.hpp"

// The modal question of Shellarchy Files for what cannot be undone (empty the recycle bin, delete permanently).
// A card centred over Files: title, text, a destructive button and Cancel. Files is disabled while it is open (a
// real modal loop, like a system dialog), Enter presses the focused button (Cancel first: an irreversible action
// is never one stray Enter away), Tab/arrows move the focus, Esc cancels, the card can be dragged by its body.
// Opens with the popup rule (fade + 8 px slide, ui::time::Open; instant with reduced motion).
// Tests: class "Shellarchy.FilesDialog", WM_COMMAND IDOK / IDCANCEL answer it.
namespace filesdialog {
struct Spec {
    std::wstring title, text, confirm, cancel;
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
    bool done = false, result = false;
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
    d.result = yes;
    d.done = true;
}
inline int hit(State& d, POINT point) {
    for (int index = 0; index < 2; ++index)
        if (PtInRect(&d.buttons[index], point)) return index;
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
        float s = d.st.s;
        int pad = (int)(22 * s + .5f);
        canvas.text(d.spec->title, {pad, pad, client.right - pad, pad + d.titleHeight}, ui::font::Heading + 1,
                    DWRITE_FONT_WEIGHT_SEMI_BOLD, canvas.fg());
        int textTop = pad + d.titleHeight + (int)(8 * s + .5f);
        canvas.paragraph(d.spec->text, {pad, textTop, client.right - pad, textTop + d.textHeight}, ui::font::Paragraph,
                         canvas.fg(ui::alpha::TextDim));
        for (int index = 0; index < 2; ++index) {
            ui::State state;
            state.hot = d.hot[index];
            state.pressed = d.press.of(index);
            state.focus = d.focus == index;
            ui::button(canvas, render::rect(d.buttons[index]), index ? d.spec->cancel : d.spec->confirm,
                       index ? ui::Kind::Normal : ui::Kind::Destructive, state);
        }
        d.target.end();
    }
    EndPaint(window, &paint);
}
inline LRESULT CALLBACK proc(HWND window, UINT message, WPARAM first, LPARAM second) {
    auto d = of(window);
    if (!d) return DefWindowProcW(window, message, first, second);
    switch (message) {
        case WM_PAINT: paint(window, *d); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_COMMAND:
            if (LOWORD(first) == IDOK || LOWORD(first) == IDCANCEL) finish(*d, LOWORD(first) == IDOK);
            return 0;
        case WM_KEYDOWN:
            if (first == VK_ESCAPE) finish(*d, false);
            if (first == VK_RETURN || first == VK_SPACE) finish(*d, d->focus == 0);
            if (first == VK_TAB || first == VK_LEFT || first == VK_RIGHT) {
                d->focus = 1 - d->focus;
                InvalidateRect(window, nullptr, FALSE);
            }
            return 0;
        case WM_MOUSEMOVE: {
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
                d->focus = d->held;
                wake(window, *d);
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
            if (held >= 0 && over == held) finish(*d, held == 0);
            return 0;
        }
        case WM_CAPTURECHANGED: d->held = -1; d->press.up(); wake(window, *d); return 0;
        case WM_CLOSE: finish(*d, false); return 0;
        case WM_TIMER: {
            d->frames.ack();
            double now = vsync::nowMs();
            float elapsed = (float)std::min(.05, (now - d->last) / 1000.0);
            d->last = now;
            bool reduced = ui::reducedMotion(), moving = d->press.step(elapsed, reduced);
            for (int index = 0; index < 2; ++index)
                moving |= ui::approach(d->hot[index], index == d->hover ? 1.f : 0.f, elapsed, ui::time::Hover);
            if (d->open < 1.f) {
                d->open = reduced ? 1.f : std::min(1.f, d->open + elapsed / ui::time::Open);
                float eased = motion::ease(d->open);
                SetLayeredWindowAttributes(window, 0, (BYTE)(255 * eased), LWA_ALPHA);
                moving |= d->open < 1.f;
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
    auto instance = GetModuleHandleW(nullptr);
    WNDCLASSW type{};
    type.lpfnWndProc = proc;
    type.hInstance = instance;
    type.lpszClassName = L"Shellarchy.FilesDialog";
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&type); // fails harmlessly when already registered
    State d;
    d.spec = &spec;
    d.st = st;
    d.device = &device;
    float s = st.s;
    int width = (int)(420 * s + .5f), pad = (int)(22 * s + .5f), inner = width - 2 * pad;
    d.titleHeight = (int)(26 * s + .5f);
    int lines = (int)std::ceil(ui::measure(device.write, spec.text, st.face, ui::font::Paragraph * s) * 1.1f / std::max(1, inner));
    d.textHeight = (int)(std::max(1, lines) * 19 * s + 4 * s + .5f);
    int buttonHeight = (int)(34 * s + .5f), buttonTop = pad + d.titleHeight + (int)(8 * s) + d.textHeight + (int)(20 * s);
    int height = buttonTop + buttonHeight + pad;
    int cancelWidth = (int)(std::max(96 * s, ui::measure(device.write, spec.cancel, st.face, ui::font::Text * s) + 36 * s) + .5f);
    int confirmWidth = (int)(std::max(120 * s, ui::measure(device.write, spec.confirm, st.face, ui::font::Text * s) + 36 * s) + .5f);
    d.buttons[1] = {width - pad - cancelWidth, buttonTop, width - pad, buttonTop + buttonHeight};
    d.buttons[0] = {d.buttons[1].left - (int)(10 * s) - confirmWidth, buttonTop, d.buttons[1].left - (int)(10 * s),
                    buttonTop + buttonHeight};
    RECT area{};
    GetWindowRect(owner, &area);
    int x = (area.left + area.right - width) / 2, y = (area.top + area.bottom - height) / 2 - (int)(40 * s);
    auto window = CreateWindowExW(WS_EX_LAYERED | WS_EX_DLGMODALFRAME, type.lpszClassName, spec.title.c_str(),
                                  WS_POPUP | WS_CLIPCHILDREN, x, y, width, height, owner, nullptr, instance, nullptr);
    if (!window) return false;
    SetWindowLongPtrW(window, GWLP_USERDATA, (LONG_PTR)&d);
    DWORD rounding = 2;
    DwmSetWindowAttribute(window, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &rounding, sizeof(rounding));
    COLORREF border = ui::blend(st.bg, st.fg, (int)(ui::alpha::Border * 200));
    DwmSetWindowAttribute(window, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof(border));
    SetLayeredWindowAttributes(window, 0, ui::reducedMotion() ? 255 : 0, LWA_ALPHA);
    if (ui::reducedMotion()) d.open = 1.f;
    EnableWindow(owner, FALSE);
    ShowWindow(window, SW_SHOW);
    SetForegroundWindow(window);
    SetFocus(window);
    wake(window, d);
    MSG message{};
    while (!d.done) {
        BOOL got = GetMessageW(&message, nullptr, 0, 0);
        if (got <= 0) {
            if (got == 0) PostQuitMessage((int)message.wParam);
            break;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    // Enable the owner and hand it the activation before the card goes, or Windows activates some other window.
    EnableWindow(owner, TRUE);
    SetActiveWindow(owner);
    d.frames.stop();
    SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    d.target.drop();
    DestroyWindow(window);
    return d.result;
}
} // namespace filesdialog
