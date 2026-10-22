#include <winsock2.h>
#include "common.hpp"
#include "paths.hpp"
#include "strings.hpp"
#include "ui_kit.hpp"
#include "vsync.hpp"
#include "sysmon.hpp"
#include "flyout_frame.hpp"
#include "crash_handler.hpp"
#include <shellapi.h>
// The system load flyout (`ShellarchySystem.exe --anchor x y`, opened by a click on the CPU / memory / GPU module of the panel):
// three meters and a button that starts the system Task Manager (Ctrl+Shift+Esc stays Windows' own). A second launch closes it.
static std::wstring configPath;
static const wchar_t* SystemClass = L"Shellarchy.System";
enum : UINT_PTR { AnimTimer = 1, DataTimer = 2 };
static HWND window;
static ui::Style style;
static render::Device device;
static render::HwndTarget target;
static glass::Flyout flyout;
static flyouts::Placement placement;
static flyouts::Shown frameShown;
static vsync::Pump frames;
static sysmon::Sampler sampler;
static sysmon::Snapshot now;
static int dpi = 96, panelWidth = 0, anchorX = 0, anchorY = 0;
static bool anchored = false, closing = false, activated = false, buttonHot = false, fastData = true;
static double openedAt = 0, closingAt = 0, lastTick = 0;
static float shown[3]{}, buttonAmount = 0.f;
static ui::Press press;
static int px(int n) { return MulDiv(n, dpi, 96); }
static double nowMs() { return vsync::nowMs(); }
constexpr int Pad = 16, HeaderH = 32, MeterH = 52, FooterH = 52;
static int contentHeight() { return px(Pad + HeaderH + MeterH * 3 + 6 + FooterH); }
static float openVisibility() { return ui::popupVisible(openedAt, closingAt, closing, nowMs()); }
static void wake() {
    if (!frames.running()) frames.start(window, WM_TIMER, AnimTimer);
    frames.enable(true);
}
static void startClose() {
    if (closing) return;
    closing = true;
    closingAt = nowMs();
    wake();
}
static void applyGeometry() {
    float visible = openVisibility();
    int height = contentHeight();
    frameShown.apply(window, flyouts::frame(placement, visible, panelWidth, height, height, dpi), visible, !flyout.on);
}
static RECT buttonRect() {
    int w = px(150), h = px(32), right = panelWidth - px(Pad), top = contentHeight() - px(FooterH) + (px(FooterH) - h) / 2;
    return RECT{right - w, top, right, top + h};
}
static void openTaskManager() {
    ShellExecuteW(nullptr, L"open", L"taskmgr.exe", nullptr, nullptr, SW_SHOWNORMAL);
    startClose();
}
static void drawContent(ID2D1RenderTarget* rt, const RECT& r) {
    ui::Canvas c{rt, device.write, style};
    float s = style.s;
    RECT title{px(Pad), px(Pad - 2), r.right / 2, px(Pad + HeaderH)};
    c.text(tr::pick(L"System", L"Система"), title, ui::font::Heading, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg());
    RECT sub{r.right / 2, px(Pad - 2), r.right - px(Pad), px(Pad + HeaderH)};
    c.text(tr::pick(L"every second", L"каждую секунду"), sub, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.5f), DWRITE_TEXT_ALIGNMENT_TRAILING);
    struct Meter {
        std::wstring name, value;
        bool known;
    } meters[3] = {
        {tr::pick(L"Processor", L"Процессор"), std::to_wstring(now.cpu) + L"%", true},
        {tr::pick(L"Memory", L"Память"), sysmon::memoryText(now.memoryUsed, now.memoryTotal, tr::russian()), now.memoryTotal != 0},
        {tr::pick(L"Graphics card", L"Видеокарта"), std::to_wstring(now.gpu) + L"%", now.gpuKnown}};
    for (int i = 0; i < 3; ++i) {
        float top = (float)px(Pad + HeaderH + MeterH * i);
        RECT name{px(Pad), (LONG)top, r.right / 2, (LONG)top + px(24)};
        RECT value{r.right / 2, (LONG)top, r.right - px(Pad), (LONG)top + px(24)};
        c.text(meters[i].name, name, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.9f));
        bool waiting = now.memoryTotal == 0; // the first reading has not arrived yet
        c.text(waiting ? L"…" : meters[i].known ? meters[i].value : L"—", value, ui::font::Text, DWRITE_FONT_WEIGHT_MEDIUM, meters[i].known && !waiting ? c.accent() : c.fg(.4f), DWRITE_TEXT_ALIGNMENT_TRAILING);
        auto track = D2D1::RectF((float)px(Pad), top + px(30), (float)(r.right - px(Pad)), top + px(36));
        c.fill(track, 3, c.fg(.14f));
        float width = (track.right - track.left) * std::clamp(shown[i], 0.f, 1.f);
        if (width > 0.5f) c.fill(D2D1::RectF(track.left, track.top, track.left + std::max(width, 6.f * s), track.bottom), 3, c.accent());
    }
    float footerTop = (float)(contentHeight() - px(FooterH));
    ui::divider(c, (float)px(Pad), (float)(r.right - px(Pad)), footerTop);
    RECT hint{px(Pad), (LONG)footerTop, r.right / 2, (LONG)footerTop + px(FooterH)};
    c.text(L"Ctrl+Shift+Esc", hint, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.5f));
    auto button = render::rect(buttonRect());
    ui::State state;
    state.hot = buttonAmount;
    state.pressed = press.of(1);
    ui::button(c, button, tr::pick(L"Task Manager", L"Диспетчер задач"), ui::Kind::Normal, state);
}
static void draw() {
    RECT r;
    GetClientRect(window, &r);
    if (flyout.on) {
        auto rt = flyout.begin(device, window, std::clamp(openVisibility(), 0.f, 1.f), style.bg, style.s);
        if (!rt) return;
        drawContent(rt, r);
        flyout.end();
        return;
    }
    auto rt = target.begin(device, window);
    if (!rt) return;
    ui::Canvas c{rt, device.write, style};
    rt->Clear(render::color(style.bg));
    ui::card(c, render::rect(r));
    drawContent(rt, r);
    target.end();
}
static void step() {
    double t = nowMs();
    float dt = lastTick ? (float)std::min((t - lastTick) / 1000.0, .05) : .016f;
    lastTick = t;
    bool busy = ui::popupMoving(openedAt, closingAt, closing, t);
    float goals[3] = {now.cpu / 100.f, now.memory / 100.f, now.gpuKnown ? now.gpu / 100.f : 0.f};
    for (int i = 0; i < 3; ++i) busy |= ui::approach(shown[i], goals[i], dt, .45f);
    busy |= ui::approach(buttonAmount, buttonHot ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= press.step(dt, ui::reducedMotion());
    applyGeometry();
    InvalidateRect(window, nullptr, FALSE);
    if (ui::popupGone(openedAt, closingAt, closing, t)) {
        DestroyWindow(window);
        return;
    }
    if (!busy) {
        frames.enable(false);
        lastTick = 0;
    }
}
static bool overButton(LPARAM l) {
    auto r = buttonRect();
    POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    return PtInRect(&r, p) != 0;
}
static LRESULT CALLBACK proc(HWND w, UINT message, WPARAM a, LPARAM b) {
    switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            draw();
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_TIMER:
            if (a == AnimTimer) {
                frames.ack();
                step();
            } else if (a == DataTimer && !closing) {
                now = sampler.snapshot();
                if (now.memoryTotal != 0 && fastData) { // the first reading is in: back to the calm one-second beat
                    fastData = false;
                    SetTimer(w, DataTimer, 1000, nullptr);
                }
                wake();
            }
            return 0;
        case WM_MOUSEMOVE: {
            bool over = overButton(b);
            if (over != buttonHot) {
                buttonHot = over;
                wake();
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            buttonHot = false;
            press.up();
            wake();
            return 0;
        case WM_LBUTTONDOWN:
            if (overButton(b)) {
                press.down(1);
                SetCapture(w);
                wake();
            }
            return 0;
        case WM_LBUTTONUP: {
            bool held = press.held;
            press.up();
            if (GetCapture() == w) ReleaseCapture();
            wake();
            if (held && overButton(b)) openTaskManager();
            return 0;
        }
        case WM_CAPTURECHANGED:
            press.up();
            wake();
            return 0;
        case WM_KEYDOWN:
            if (a == VK_ESCAPE) startClose();
            else if (a == VK_RETURN) openTaskManager();
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(a) == WA_INACTIVE) {
                if (activated) startClose();
            } else
                activated = true;
            return 0;
        case WM_MOUSEACTIVATE: return MA_ACTIVATE;
        case WM_CLOSE: startClose(); return 0;
        case WM_DESTROY:
            frames.stop();
            KillTimer(w, DataTimer);
            flyout.detach();
            render::release(target.target);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(w, message, a, b);
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    crash::install(L"ShellarchySystem", &configPath);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t path[32768];
    GetModuleFileNameW(nullptr, path, 32768);
    configPath = path;
    configPath.resize(configPath.find_last_of(L"\\/"));
    configPath += L"\\shellarchy.ini";
    int argc = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (args) {
        for (int i = 1; i < argc; ++i) {
            if (!wcscmp(args[i], L"--config") && i + 1 < argc) configPath = args[++i];
            else if (!wcscmp(args[i], L"--anchor") && i + 2 < argc) {
                anchorX = _wtoi(args[++i]);
                anchorY = _wtoi(args[++i]);
                anchored = true;
            }
        }
        LocalFree(args);
    }
    if (!paths::prepareStandalone(configPath)) return 15;
    crash::testFault();
    if (auto open = FindWindowW(SystemClass, nullptr)) { // a second launch closes the window
        PostMessageW(open, WM_CLOSE, 0, 0);
        if (SUCCEEDED(com)) CoUninitialize();
        return 0;
    }
    tr::setLanguage(ini(configPath.c_str(), L"ui", L"language", L"auto"));
    target.software = true;
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = SystemClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    bool glassOn = glass::Flyout::want(configPath.c_str()) && device.ready();
    window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | (glassOn ? WS_EX_NOREDIRECTIONBITMAP : WS_EX_LAYERED), SystemClass,
                             tr::pick(L"Shellarchy — system", L"Shellarchy — система"), WS_POPUP, 0, 0, 100, 100, nullptr, nullptr, instance, nullptr);
    if (!window) {
        if (SUCCEEDED(com)) CoUninitialize();
        return 1;
    }
    dpi = GetDpiForWindow(window);
    style.init(configPath.c_str(), dpi);
    if (glassOn) flyout.enable(window, style.bg);
    panelWidth = px(320);
    DWORD corner = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(window, 33, &corner, sizeof(corner));
    COLORREF border = ui::blend(style.bg, style.fg, (int)(ui::alpha::Border * 100));
    if (!glassOn) DwmSetWindowAttribute(window, 34, &border, sizeof(border));
    sampler.start(); // the window does not wait for it: the meters fill in as the first reading arrives
    placement = flyouts::placeNow(configPath.c_str(), anchored, POINT{anchorX, anchorY}, panelWidth, dpi);
    openedAt = nowMs();
    applyGeometry();
    ShowWindow(window, SW_SHOWNA);
    SetForegroundWindow(window);
    SetTimer(window, DataTimer, 200, nullptr); // until the first reading arrives (a cold start of the counters can take a second)
    wake();
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    sampler.stop();
    if (SUCCEEDED(com)) CoUninitialize();
    return 0;
}
