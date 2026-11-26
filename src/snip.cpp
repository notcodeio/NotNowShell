#include <winsock2.h>
#include "common.hpp"
#include "paths.hpp"
#include "strings.hpp"
#include "ui_kit.hpp"
#include "vsync.hpp"
#include "snip_model.hpp"
#include "record.hpp"
#include "record_dup.hpp"
#include "crash_handler.hpp"
#include <shellapi.h>
#include <shlobj.h>
#include <wincodec.h>
// The screenshot tool (Win+Shift+S, `[keys] snip=`): replaces the Windows Snipping Tool. The screen is captured first, then
// frozen under a dim layer; drag a rectangle, adjust it by its handles, mark it up (frame, arrow, mosaic, pen), then copy it
// (Enter, Ctrl+C), save it as a PNG (Ctrl+S) or pin it above all windows. Esc or a right click leaves. A second launch closes
// the layer; pinned pictures keep the process alive until they are closed (Esc, right click or a double click on them).
static std::wstring configPath;
static const wchar_t* OverlayClass = L"NotNow.Snip";
static const wchar_t* PinClass = L"NotNow.SnipPin";
enum : UINT_PTR { SaveTimer = 1, AnimTimer = 2, FocusTimer = 3 };
static HWND overlay;
static ui::Style style;
static render::Device device;
static render::HwndTarget target;
static render::BitmapOwner shotOwner;
static ID2D1Bitmap* shotBitmap = nullptr;
static int vx = 0, vy = 0, vw = 0, vh = 0, pinCount = 0;
static std::vector<uint32_t> shot; // the whole virtual screen, BGRA, alpha 255
static bool activated = false, closing = false;
static int reclaimed = 0; // how many times a window of ours took the activation away and the layer asked for it back
enum class Phase { Idle, Dragging, Selected };
enum class Tool { Select, Rectangle, Arrow, Blur, Pen };
static Phase phase = Phase::Idle;
static Tool tool = Tool::Select;
static RECT sel{};
static POINT startPoint{};
static snip::Handle grabbing = snip::Handle::None;
static RECT grabSel{};
struct Mark {
    Tool kind = Tool::Rectangle;
    std::vector<POINT> points; // rectangle / arrow / mosaic: two corners; pen: the path
    RECT box{};                // mosaic: the covered region
    std::vector<uint32_t> patch; // mosaic: the pixelated pixels of `box`
    ID2D1Bitmap* bitmap = nullptr;
    render::BitmapOwner owner;
};
static std::vector<Mark> marks;
static Mark drawing;
static bool drawingNow = false;
static ui::Press press;
static int hoverButton = 0;
static vsync::Pump frames;
static double lastTick = 0, toolbarAt = 0;
static float hotAmount[16]{}, activeAmount[16]{}, dimAmount = 0.f;
static double nowMs() { return vsync::nowMs(); }
static void wake() {
    if (!frames.running()) frames.start(overlay, WM_TIMER, AnimTimer);
    frames.enable(true);
}
static bool toolActive(int id) {
    return (id == 1 && tool == Tool::Rectangle) || (id == 2 && tool == Tool::Arrow) || (id == 3 && tool == Tool::Blur) || (id == 4 && tool == Tool::Pen);
}
// 0..1: the toolbar slides up and fades in when the selection is made (the popup rule of every window).
static float toolbarVisible() {
    if (ui::reducedMotion() || toolbarAt <= 0) return 1.f;
    return ui::ease(std::clamp((float)((nowMs() - toolbarAt) / (ui::time::Open * 1000.0)), 0.f, 1.f));
}
static void step() {
    double now = nowMs();
    float dt = lastTick ? (float)std::min((now - lastTick) / 1000.0, .05) : .016f;
    lastTick = now;
    bool busy = press.step(dt, ui::reducedMotion());
    for (int id = 1; id < 16; ++id) {
        busy |= ui::approach(hotAmount[id], hoverButton == id ? 1.f : 0.f, dt, ui::time::Hover);
        busy |= ui::approach(activeAmount[id], toolActive(id) ? 1.f : 0.f, dt, ui::time::Base);
    }
    busy |= ui::approach(dimAmount, 1.f, dt, ui::time::Open);
    if (toolbarVisible() < 1.f) busy = true;
    InvalidateRect(overlay, nullptr, FALSE);
    if (!busy) {
        frames.enable(false);
        lastTick = 0;
    }
}
static std::wstring toast;
static void invalidate();
// Recording mode (`--record`, the recording key): the same layer, but it only offers GIF / Video, and W picks a window.
static bool recordMode = false;
static bool picking = false;              // W: the window under the pointer is outlined, a click selects it
static HWND hoverWindow = nullptr;        // the outlined window
static RECT hoverRect{};                  // its visible frame, in layer coordinates
static HWND pickedWindow = nullptr;       // the selection is this window: the recording follows it when it moves
static int px(float n) { return (int)lroundf(n * style.s); }
static RECT bounds() { return RECT{0, 0, vw, vh}; }
// ---- Capture --------------------------------------------------------------------------------------------------------------
static bool captureScreen() {
    vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (vw <= 0 || vh <= 0) return false;
    HDC screen = GetDC(nullptr);
    HDC memory = CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), vw, -vh, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool ok = false;
    if (dib && bits) {
        auto old = SelectObject(memory, dib);
        ok = BitBlt(memory, 0, 0, vw, vh, screen, vx, vy, SRCCOPY | CAPTUREBLT) != 0;
        GdiFlush();
        if (ok) {
            shot.assign((uint32_t*)bits, (uint32_t*)bits + (size_t)vw * vh);
            for (auto& p : shot) p |= 0xFF000000u;
        }
        SelectObject(memory, old);
    }
    if (dib) DeleteObject(dib);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return ok;
}
// ---- Marks ----------------------------------------------------------------------------------------------------------------
static float markWidth() { return 3.f * style.s; }
static D2D1_COLOR_F markColor() { return render::color(style.danger); }
// Draws the marks (except mosaics, which are pixels) into `rt`, shifted by (dx, dy): to the overlay as it is, or into the
// cropped picture.
static void drawMarks(ID2D1RenderTarget* rt, ID2D1Factory* factory, const std::vector<Mark>& list, int dx, int dy) {
    (void)factory;
    ui::Canvas c{rt, device.write, style};
    for (auto& m : list) {
        if (m.points.empty()) continue;
        auto at = [&](const POINT& p) { return D2D1::Point2F((float)(p.x + dx), (float)(p.y + dy)); };
        if (m.kind == Tool::Rectangle && m.points.size() >= 2) {
            auto r = snip::normalized(m.points.front(), m.points.back());
            c.stroke(D2D1::RectF((float)(r.left + dx), (float)(r.top + dy), (float)(r.right + dx), (float)(r.bottom + dy)), 3, markColor(), markWidth());
        } else if (m.kind == Tool::Arrow && m.points.size() >= 2) {
            POINT barbs[2];
            snip::arrowHead(m.points.front(), m.points.back(), 16.0 * style.s, barbs);
            c.line(at(m.points.front()), at(m.points.back()), markColor(), markWidth());
            c.line(at(m.points.back()), at(barbs[0]), markColor(), markWidth());
            c.line(at(m.points.back()), at(barbs[1]), markColor(), markWidth());
        } else if (m.kind == Tool::Pen) {
            for (size_t i = 1; i < m.points.size(); ++i) c.line(at(m.points[i - 1]), at(m.points[i]), markColor(), markWidth());
        }
    }
}
static Mark finishMark(Mark m) {
    if (m.kind == Tool::Blur && m.points.size() >= 2) {
        m.box = snip::clampTo(snip::normalized(m.points.front(), m.points.back()), bounds());
        m.patch = snip::crop(shot, vw, vh, m.box);
        snip::pixelate(m.patch, snip::width(m.box), snip::height(m.box), RECT{0, 0, snip::width(m.box), snip::height(m.box)}, std::max(8, px(9)));
    }
    return m;
}
static bool markIsEmpty(const Mark& m) {
    if (m.kind == Tool::Blur) return m.points.size() < 2 || snip::width(snip::normalized(m.points.front(), m.points.back())) < 3 || snip::height(snip::normalized(m.points.front(), m.points.back())) < 3;
    if (m.kind == Tool::Pen) return m.points.size() < 2;
    if (m.points.size() < 2) return true;
    return abs(m.points.front().x - m.points.back().x) + abs(m.points.front().y - m.points.back().y) < 4;
}
// ---- The picture of the selection ----------------------------------------------------------------------------------------
// Pixels of the selection with the marks on top (mosaics copied in, the rest drawn by Direct2D on a memory DC).
static bool compose(std::vector<uint32_t>& out, int& w, int& h) {
    RECT r = snip::clampTo(sel, bounds());
    w = snip::width(r);
    h = snip::height(r);
    if (w <= 0 || h <= 0) return false;
    out = snip::crop(shot, vw, vh, r);
    for (auto& m : marks) {
        if (m.kind != Tool::Blur || m.patch.empty()) continue;
        int mw = snip::width(m.box), mh = snip::height(m.box);
        for (int y = 0; y < mh; ++y) {
            int oy = m.box.top + y - r.top;
            if (oy < 0 || oy >= h) continue;
            for (int x = 0; x < mw; ++x) {
                int ox = m.box.left + x - r.left;
                if (ox >= 0 && ox < w) out[(size_t)oy * w + ox] = m.patch[(size_t)y * mw + x];
            }
        }
    }
    bool drawn = false;
    for (auto& m : marks) drawn |= m.kind != Tool::Blur;
    if (!drawn || !device.factories()) return true;
    HDC screen = GetDC(nullptr);
    HDC memory = CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (dib && bits) {
        auto old = SelectObject(memory, dib);
        memcpy(bits, out.data(), out.size() * 4);
        ID2D1DCRenderTarget* rt = nullptr;
        auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.f, 96.f);
        RECT whole{0, 0, w, h};
        if (SUCCEEDED(device.d2dFactory->CreateDCRenderTarget(&props, &rt)) && SUCCEEDED(rt->BindDC(memory, &whole))) {
            rt->BeginDraw();
            rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
            drawMarks(rt, device.d2dFactory, marks, -(int)r.left, -(int)r.top);
            if (SUCCEEDED(rt->EndDraw())) { // a failed draw leaves the marks out, not half of them
                GdiFlush();
                memcpy(out.data(), bits, out.size() * 4);
            }
        }
        render::release(rt);
        SelectObject(memory, old);
    }
    if (dib) DeleteObject(dib);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    for (auto& p : out) p |= 0xFF000000u;
    return true;
}
static bool encodePng(const std::vector<uint32_t>& pixels, int w, int h, IStream* stream) {
    IWICImagingFactory* wic = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return false;
    IWICBitmapEncoder* encoder = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    IPropertyBag2* bag = nullptr;
    bool ok = SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) && SUCCEEDED(encoder->Initialize(stream, WICBitmapEncoderNoCache)) &&
              SUCCEEDED(encoder->CreateNewFrame(&frame, &bag)) && SUCCEEDED(frame->Initialize(bag)) && SUCCEEDED(frame->SetSize((UINT)w, (UINT)h));
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    ok = ok && SUCCEEDED(frame->SetPixelFormat(&format)) &&
         SUCCEEDED(frame->WritePixels((UINT)h, (UINT)w * 4, (UINT)(pixels.size() * 4), (BYTE*)pixels.data())) && SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
    render::release(bag);
    render::release(frame);
    render::release(encoder);
    render::release(wic);
    return ok;
}
static bool encodePngBytes(const std::vector<uint32_t>& pixels, int w, int h, std::vector<char>& png) {
    IStream* stream = nullptr;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream))) return false;
    bool ok = encodePng(pixels, w, h, stream);
    if (ok) {
        HGLOBAL mem = nullptr;
        STATSTG stat{};
        ok = SUCCEEDED(GetHGlobalFromStream(stream, &mem)) && SUCCEEDED(stream->Stat(&stat, STATFLAG_NONAME));
        if (ok) {
            if (auto p = (const char*)GlobalLock(mem)) {
                png.assign(p, p + stat.cbSize.LowPart);
                GlobalUnlock(mem);
            } else
                ok = false;
        }
    }
    stream->Release();
    return ok && !png.empty();
}
// ---- Actions --------------------------------------------------------------------------------------------------------------
static void startClose() {
    if (closing) return;
    closing = true;
    DestroyWindow(overlay);
}
static HGLOBAL moveable(const void* data, size_t size) {
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!h) return nullptr;
    if (auto p = GlobalLock(h)) {
        memcpy(p, data, size);
        GlobalUnlock(h);
        return h;
    }
    GlobalFree(h);
    return nullptr;
}
static bool copyToClipboard() {
    std::vector<uint32_t> pixels;
    int w = 0, h = 0;
    if (!compose(pixels, w, h)) return false;
    // CF_DIB: a bottom-up 32-bit bitmap; "PNG": what browsers, chat programs and editors prefer.
    std::vector<char> dib(sizeof(BITMAPINFOHEADER) + pixels.size() * 4);
    BITMAPINFOHEADER header{sizeof(header), w, h, 1, 32, BI_RGB, (DWORD)(pixels.size() * 4), 0, 0, 0, 0};
    memcpy(dib.data(), &header, sizeof(header));
    for (int y = 0; y < h; ++y) memcpy(dib.data() + sizeof(header) + (size_t)(h - 1 - y) * w * 4, &pixels[(size_t)y * w], (size_t)w * 4);
    std::vector<char> png;
    encodePngBytes(pixels, w, h, png);
    bool opened = false;
    for (int i = 0; i < 12 && !opened; ++i) {
        opened = OpenClipboard(overlay) != 0;
        if (!opened) Sleep(20);
    }
    if (!opened) return false;
    EmptyClipboard();
    bool ok = false;
    if (HGLOBAL h1 = moveable(dib.data(), dib.size())) {
        if (SetClipboardData(CF_DIB, h1)) ok = true;
        else GlobalFree(h1);
    }
    if (!png.empty())
        if (HGLOBAL h2 = moveable(png.data(), png.size())) {
            if (!SetClipboardData(RegisterClipboardFormatW(L"PNG"), h2)) GlobalFree(h2);
        }
    CloseClipboard();
    return ok;
}
static std::wstring saveFolder() {
    PWSTR pictures = nullptr;
    std::wstring folder;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &pictures))) folder = pictures;
    CoTaskMemFree(pictures);
    if (folder.empty()) return folder;
    folder += L"\\Screenshots";
    SHCreateDirectoryExW(nullptr, folder.c_str(), nullptr);
    return folder;
}
static bool saveToFile(std::wstring& saved) {
    std::vector<uint32_t> pixels;
    int w = 0, h = 0;
    auto folder = saveFolder();
    if (folder.empty() || !compose(pixels, w, h)) return false;
    SYSTEMTIME t;
    GetLocalTime(&t);
    auto name = snip::fileName(t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    std::vector<char> png;
    if (!encodePngBytes(pixels, w, h, png)) return false;
    // A second picture in the same second gets " (2)", " (3)"... instead of failing because the name is taken.
    HANDLE file = INVALID_HANDLE_VALUE;
    for (int n = 1; n <= 99 && file == INVALID_HANDLE_VALUE; ++n) {
        auto unique = n == 1 ? name : name.substr(0, name.size() - 4) + L" (" + std::to_wstring(n) + L").png";
        saved = folder + L"\\" + unique;
        file = CreateFileW(saved.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE && GetLastError() != ERROR_FILE_EXISTS && GetLastError() != ERROR_ALREADY_EXISTS) break;
    }
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD put = 0;
    bool ok = WriteFile(file, png.data(), (DWORD)png.size(), &put, nullptr) && put == png.size();
    CloseHandle(file);
    if (!ok) DeleteFileW(saved.c_str());
    return ok;
}
// ---- Pinned pictures ------------------------------------------------------------------------------------------------------
struct Pin {
    HBITMAP bitmap = nullptr;
    int w = 0, h = 0;
};
static LRESULT CALLBACK pinProc(HWND w, UINT message, WPARAM a, LPARAM b) {
    auto pin = (Pin*)GetWindowLongPtrW(w, GWLP_USERDATA);
    switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(w, &ps);
            if (pin && pin->bitmap) {
                HDC memory = CreateCompatibleDC(dc);
                auto old = SelectObject(memory, pin->bitmap);
                BitBlt(dc, 0, 0, pin->w, pin->h, memory, 0, 0, SRCCOPY);
                SelectObject(memory, old);
                DeleteDC(memory);
            }
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_NCHITTEST: return HTCAPTION; // the whole picture drags
        case WM_RBUTTONUP:
        case WM_NCRBUTTONUP:
        case WM_NCLBUTTONDBLCLK:
            DestroyWindow(w);
            return 0;
        case WM_KEYDOWN:
            if (a == VK_ESCAPE) DestroyWindow(w);
            return 0;
        case WM_MOUSEACTIVATE: return MA_ACTIVATE;
        case WM_DESTROY:
            if (pin) {
                if (pin->bitmap) DeleteObject(pin->bitmap);
                delete pin;
            }
            if (--pinCount == 0 && !overlay) PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(w, message, a, b);
}
static bool pinSelection() {
    std::vector<uint32_t> pixels;
    int w = 0, h = 0;
    if (!compose(pixels, w, h)) return false;
    HDC screen = GetDC(nullptr);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screen);
    if (!dib || !bits) return false;
    memcpy(bits, pixels.data(), pixels.size() * 4);
    auto pin = new Pin{dib, w, h};
    RECT r = snip::clampTo(sel, bounds());
    HWND window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, PinClass, tr::pick(L"NotNow Shell — pinned picture", L"NotNow Shell — закреплённый снимок"), WS_POPUP,
                                  vx + r.left, vy + r.top, w, h, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window) {
        DeleteObject(dib);
        delete pin;
        return false;
    }
    SetWindowLongPtrW(window, GWLP_USERDATA, (LONG_PTR)pin);
    DWORD corner = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(window, 33, &corner, sizeof(corner));
    COLORREF border = style.accent;
    DwmSetWindowAttribute(window, 34, &border, sizeof(border));
    ++pinCount;
    ShowWindow(window, SW_SHOWNA);
    return true;
}
// ---- Picking a window ---------------------------------------------------------------------------------------------------------
static RECT frameOf(HWND window) { // the visible frame (without the invisible resize margins Windows 11 adds)
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(window, 9 /* DWMWA_EXTENDED_FRAME_BOUNDS */, &r, sizeof(r)))) GetWindowRect(window, &r);
    return r;
}
// The top window under a screen point: visible, not minimised, not hidden by the system (cloaked), not the desktop or a window of ours.
static HWND windowAtScreen(POINT p) {
    struct Search {
        POINT point;
        HWND found;
    } search{p, nullptr};
    EnumWindows(
        [](HWND w, LPARAM l) -> BOOL {
            auto s = (Search*)l;
            if (w == overlay || !IsWindowVisible(w) || IsIconic(w)) return TRUE;
            DWORD cloaked = 0;
            DwmGetWindowAttribute(w, 14 /* DWMWA_CLOAKED */, &cloaked, sizeof(cloaked));
            if (cloaked) return TRUE;
            wchar_t cls[64]{};
            GetClassNameW(w, cls, 64);
            if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW") || !wcsncmp(cls, L"NotNow.", 7)) return TRUE;
            LONG ex = GetWindowLongW(w, GWL_EXSTYLE);
            if ((ex & WS_EX_TRANSPARENT) && (ex & WS_EX_LAYERED)) return TRUE; // click-through frames and overlays
            RECT r = frameOf(w);
            if (!PtInRect(&r, s->point)) return TRUE;
            s->found = w;
            return FALSE;
        },
        (LPARAM)&search);
    return search.found;
}
static void updateHoverWindow() {
    POINT cursor{};
    GetCursorPos(&cursor);
    HWND found = windowAtScreen(cursor);
    RECT r{};
    if (found) {
        r = frameOf(found);
        OffsetRect(&r, -vx, -vy);
        r = snip::clampTo(r, bounds());
    }
    if (found != hoverWindow || !EqualRect(&r, &hoverRect)) {
        hoverWindow = found;
        hoverRect = r;
        invalidate();
    }
}
// ---- Toolbar --------------------------------------------------------------------------------------------------------------
enum Button { BRectangle = 1, BArrow, BBlur, BPen, BPin = 10, BSave, BCopy, BGif, BVideo, BWindow };
struct Btn {
    int id;
    std::wstring label;
    RECT r;
    bool separatorBefore;
};
static std::vector<Btn> toolbar(SIZE& size) {
    struct Def {
        int id;
        std::wstring label;
        bool separator;
    };
    std::vector<Def> defs = {{BRectangle, tr::pick(L"Frame", L"Рамка"), false}, {BArrow, tr::pick(L"Arrow", L"Стрелка"), false},
                             {BBlur, tr::pick(L"Blur", L"Размыть"), false}, {BPen, tr::pick(L"Pen", L"Перо"), false},
                             {BPin, tr::pick(L"Pin", L"Закрепить"), true}, {BSave, tr::pick(L"Save", L"Сохранить"), false},
                             {BCopy, tr::pick(L"Copy", L"Копировать"), false},
                             {BGif, L"GIF", true}, {BVideo, tr::pick(L"Video", L"Видео"), false}};
    if (recordMode) // the recording key: nothing to mark up, only what is recorded and how
        defs = {{BWindow, tr::pick(L"Window", L"Окно"), false}, {BGif, L"GIF", true}, {BVideo, tr::pick(L"Video", L"Видео"), false}};
    std::vector<Btn> out;
    float pad = (float)px(8), x = pad, height = (float)px(44);
    for (auto& d : defs) {
        float w = ui::measure(device.write, d.label, style.face, ui::font::Text * style.s) + (float)px(26);
        if (d.separator) x += (float)px(10);
        out.push_back({d.id, d.label, RECT{(LONG)x, (LONG)(height - px(32)) / 2, (LONG)(x + w), (LONG)(height - px(32)) / 2 + px(32)}, d.separator});
        x += w + (float)px(4);
    }
    size = SIZE{(LONG)(x - px(4) + pad), (LONG)height};
    return out;
}
static POINT toolbarOrigin(SIZE size) { return snip::toolbarAt(sel, size, bounds(), px(10)); }
static int hitToolbar(POINT p) {
    if (phase != Phase::Selected || picking) return 0;
    SIZE size{};
    auto buttons = toolbar(size);
    auto origin = toolbarOrigin(size);
    if (p.x < origin.x || p.y < origin.y || p.x >= origin.x + size.cx || p.y >= origin.y + size.cy) return -1; // outside
    for (auto& b : buttons) {
        RECT r{b.r.left + origin.x, b.r.top + origin.y, b.r.right + origin.x, b.r.bottom + origin.y};
        if (PtInRect(&r, p)) return b.id;
    }
    return -2; // on the bar, between buttons
}
// ---- Drawing --------------------------------------------------------------------------------------------------------------
static ID2D1Bitmap* bitmapOf(ID2D1RenderTarget* rt, const std::vector<uint32_t>& pixels, int w, int h) {
    ID2D1Bitmap* bitmap = nullptr;
    rt->CreateBitmap(D2D1::SizeU((UINT)w, (UINT)h), pixels.data(), (UINT)w * 4,
                     D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.f, 96.f), &bitmap);
    return bitmap;
}
static void pill(const ui::Canvas& c, const D2D1_RECT_F& box, const std::wstring& text, float size) {
    c.fill(box, 8, render::color(style.bg, .96f));
    c.stroke(box, 8, c.fg(ui::alpha::Border));
    RECT r{(LONG)box.left, (LONG)box.top, (LONG)box.right, (LONG)box.bottom};
    c.text(text, r, size, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.9f), DWRITE_TEXT_ALIGNMENT_CENTER);
}
static void draw() {
    RECT client;
    GetClientRect(overlay, &client);
    auto rt = target.begin(device, overlay);
    if (!rt) return;
    rt->SetDpi(96.f, 96.f);
    if (!shotOwner.is(rt)) {
        render::release(shotBitmap);
        for (auto& m : marks) render::release(m.bitmap);
        shotBitmap = bitmapOf(rt, shot, vw, vh);
        shotOwner.take(rt);
    }
    ui::Canvas c{rt, device.write, style};
    float s = style.s;
    auto full = D2D1::RectF(0.f, 0.f, (float)vw, (float)vh);
    if (shotBitmap) rt->DrawBitmap(shotBitmap, full, 1.f, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    bool have = phase != Phase::Idle && snip::width(sel) > 0 && snip::height(sel) > 0;
    auto dim = D2D1::ColorF(0.f, 0.f, 0.f, .55f * (ui::reducedMotion() ? 1.f : ui::ease(dimAmount)));
    if (!have) {
        c.fill(full, 0, dim);
    } else {
        c.fill(D2D1::RectF(0.f, 0.f, (float)vw, (float)sel.top), 0, dim);
        c.fill(D2D1::RectF(0.f, (float)sel.bottom, (float)vw, (float)vh), 0, dim);
        c.fill(D2D1::RectF(0.f, (float)sel.top, (float)sel.left, (float)sel.bottom), 0, dim);
        c.fill(D2D1::RectF((float)sel.right, (float)sel.top, (float)vw, (float)sel.bottom), 0, dim);
    }
    if (picking && hoverWindow && shotBitmap) { // the window under the pointer is lit and outlined
        auto lit = D2D1::RectF((float)hoverRect.left, (float)hoverRect.top, (float)hoverRect.right, (float)hoverRect.bottom);
        rt->PushAxisAlignedClip(lit, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        rt->DrawBitmap(shotBitmap, full, 1.f, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
        c.fill(lit, 0, c.accent(.14f));
        rt->PopAxisAlignedClip();
        c.stroke(lit, 0, c.accent(), 3.f * s);
    }
    if (have) {
        auto box = D2D1::RectF((float)sel.left, (float)sel.top, (float)sel.right, (float)sel.bottom);
        rt->PushAxisAlignedClip(box, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        for (auto& m : marks)
            if (m.kind == Tool::Blur && !m.patch.empty()) {
                if (!m.bitmap) m.bitmap = bitmapOf(rt, m.patch, snip::width(m.box), snip::height(m.box));
                if (m.bitmap) rt->DrawBitmap(m.bitmap, D2D1::RectF((float)m.box.left, (float)m.box.top, (float)m.box.right, (float)m.box.bottom), 1.f, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
            }
        std::vector<Mark> visible = marks;
        if (drawingNow && !markIsEmpty(drawing)) {
            if (drawing.kind == Tool::Blur) { // a dashed frame while the region is dragged
                auto r = snip::normalized(drawing.points.front(), drawing.points.back());
                c.stroke(D2D1::RectF((float)r.left, (float)r.top, (float)r.right, (float)r.bottom), 2, c.accent(.9f), 1.5f * s);
            } else
                visible.push_back(drawing);
        }
        drawMarks(rt, device.d2dFactory, visible, 0, 0);
        rt->PopAxisAlignedClip();
        c.stroke(box, 0, c.accent(), 2.f * s);
        // handles
        POINT corners[8] = {{sel.left, sel.top}, {(sel.left + sel.right) / 2, sel.top}, {sel.right, sel.top}, {sel.right, (sel.top + sel.bottom) / 2},
                            {sel.right, sel.bottom}, {(sel.left + sel.right) / 2, sel.bottom}, {sel.left, sel.bottom}, {sel.left, (sel.top + sel.bottom) / 2}};
        if (phase == Phase::Selected)
            for (auto& p : corners) {
                float r = 4.5f * s;
                c.fill(D2D1::RectF(p.x - r, p.y - r, p.x + r, p.y + r), r / s, render::color(style.bg));
                c.stroke(D2D1::RectF(p.x - r, p.y - r, p.x + r, p.y + r), r / s, c.accent(), 1.5f * s);
            }
        // size badge
        std::wstring size = std::to_wstring(snip::width(sel)) + L" × " + std::to_wstring(snip::height(sel));
        float bw = ui::measure(device.write, size, style.face, ui::font::Caption * s) + (float)px(16), bh = (float)px(24);
        float bx = (float)sel.left, by = sel.top - bh - px(6) >= 0 ? sel.top - bh - px(6) : (float)sel.top + px(6);
        pill(c, D2D1::RectF(bx, by, bx + bw, by + bh), size, ui::font::Caption);
    }
    if (picking || !have) {
        std::wstring text = picking ? tr::pick(L"Click a window  ·  W back to an area  ·  Esc cancel", L"Нажмите на окно  ·  W вернуться к области  ·  Esc отмена")
                            : recordMode ? tr::pick(L"Select what to record  ·  drag an area  ·  F whole screen  ·  W window  ·  Esc cancel", L"Что записать  ·  выделите область  ·  F весь экран  ·  W окно  ·  Esc отмена")
                                         : tr::pick(L"Drag to select an area  ·  F whole screen  ·  W window  ·  Esc cancel", L"Выделите область  ·  F весь экран  ·  W окно  ·  Esc отмена");
        float w = ui::measure(device.write, text, style.face, ui::font::Text * s) + (float)px(32), h = (float)px(40);
        POINT cursor{};
        GetCursorPos(&cursor);
        float cx = std::clamp((float)(cursor.x - vx), w / 2 + px(8), (float)vw - w / 2 - px(8));
        pill(c, D2D1::RectF(cx - w / 2, (float)px(24), cx + w / 2, (float)px(24) + h), text, ui::font::Text);
    }
    if (phase == Phase::Selected && !picking) {
        SIZE size{};
        auto buttons = toolbar(size);
        auto origin = toolbarOrigin(size);
        auto bar = D2D1::RectF((float)origin.x, (float)origin.y, (float)(origin.x + size.cx), (float)(origin.y + size.cy));
        float shownBar = toolbarVisible();
        ui::FadeLayers layers(rt);
        layers.row(shownBar, 0.f, (1.f - shownBar) * 10.f * s, D2D1::RectF(bar.left - 24 * s, bar.top - 24 * s, bar.right + 24 * s, bar.bottom + 24 * s));
        ui::card(c, bar);
        for (auto& b : buttons) {
            auto r = D2D1::RectF((float)(b.r.left + origin.x), (float)(b.r.top + origin.y), (float)(b.r.right + origin.x), (float)(b.r.bottom + origin.y));
            if (b.separatorBefore) c.fill(D2D1::RectF(r.left - px(7), bar.top + px(10), r.left - px(7) + std::max(1.f, s), bar.bottom - px(10)), 0, c.fg(ui::alpha::Border));
            // Soft fill that grows into the accent for the chosen tool and for Copy; hover lightens, a press shrinks and darkens (the kit rules).
            float hot = hotAmount[b.id], pressed = press.of(b.id), accentShare = b.id == BCopy ? 1.f : activeAmount[b.id];
            auto box = ui::pressedBox(r, pressed, s);
            COLORREF soft = ui::blend(style.chrome, style.fg, (int)(10 + 6 * hot + .5f));
            COLORREF strong = ui::blend(style.accent, RGB(255, 255, 255), (int)(12 * hot + .5f));
            COLORREF fill = ui::blend(soft, strong, (int)(accentShare * 100 + .5f));
            c.fill(box, ui::radius::Button, render::color(fill));
            ui::pressShade(c, box, ui::radius::Button, pressed);
            RECT label{(LONG)box.left, (LONG)box.top, (LONG)box.right, (LONG)box.bottom};
            c.text(b.label, label, ui::font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(ui::blend(style.fg, style.bg, (int)(accentShare * 100 + .5f))), DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        layers.end();
    }
    if (!toast.empty()) {
        float w = ui::measure(device.write, toast, style.face, ui::font::Text * s) + (float)px(32), h = (float)px(40);
        pill(c, D2D1::RectF(vw / 2 - w / 2, (float)vh - px(90), vw / 2 + w / 2, (float)vh - px(90) + h), toast, ui::font::Text);
    }
    target.end();
}
// ---- Input ----------------------------------------------------------------------------------------------------------------
static void invalidate() { InvalidateRect(overlay, nullptr, FALSE); }
// ---- Recording ------------------------------------------------------------------------------------------------------------
// The "GIF" and "Video" buttons: the dim layer goes away, a 3 s countdown runs in a small pill and an outline marks the region, then
// record.hpp captures until the pill is clicked (or Win+Shift+S is pressed again). Both windows are excluded from the capture.
static const wchar_t* RecClass = L"NotNow.SnipRec";
static const wchar_t* RecFrameClass = L"NotNow.SnipRecFrame";
enum class RecState { Countdown, Recording, Saving, Saved, Failed };
constexpr UINT_PTR RecTimer = 7;
constexpr UINT RecDone = WM_APP + 20, RecStopRequest = WM_APP + 21;
static HWND recPill = nullptr, recFrame = nullptr;
static render::HwndTarget recTarget;
static rec::Recorder recorder;
static RecState recState = RecState::Countdown;
static RECT recRegion{}; // screen coordinates
static rec::Format recFormat = rec::Format::Mp4;
static std::wstring recFile;
static ULONGLONG recStateAt = 0;
static bool recPending = false, recSound = true, recMic = false; // [snip] recordSound / recordMic, read when the button is pressed
static int recHover = 0;       // the pill button under the pointer (see pillButtons)
static rec::Options recOptions; // what the recording is asked to do, read when the button is pressed
static HWND recFollow = nullptr; // the window whose rectangle is recorded
static std::wstring leafOf(const std::wstring& path) {
    auto cut = path.find_last_of(L'\\');
    return cut == std::wstring::npos ? path : path.substr(cut + 1);
}
static std::wstring recordingFolder() {
    // [snip] recordFolder (a path, %VARIABLES% allowed); empty or not usable: Videos\Recordings
    std::wstring folder = ini(configPath.c_str(), L"snip", L"recordFolder", L"");
    if (!folder.empty()) {
        wchar_t expanded[MAX_PATH]{};
        if (ExpandEnvironmentStringsW(folder.c_str(), expanded, MAX_PATH)) folder = expanded;
        while (folder.size() > 3 && (folder.back() == L'\\' || folder.back() == L'/')) folder.pop_back();
        int made = SHCreateDirectoryExW(nullptr, folder.c_str(), nullptr);
        if (made == ERROR_SUCCESS || made == ERROR_ALREADY_EXISTS || made == ERROR_FILE_EXISTS) return folder;
    }
    PWSTR videos = nullptr;
    folder.clear();
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Videos, 0, nullptr, &videos))) folder = videos;
    CoTaskMemFree(videos);
    if (folder.empty()) return folder;
    folder += L"\\Recordings";
    SHCreateDirectoryExW(nullptr, folder.c_str(), nullptr);
    return folder;
}
// "NotNow-<date>-<time>.mp4", or "... (2).mp4" when that name is taken (two recordings in one second cannot happen, but a copy can be there).
static std::wstring freeFile(const std::wstring& folder, const std::wstring& name) {
    for (int n = 1; n < 100; ++n) {
        auto full = folder + L"\\" + rec::withNumber(name, n);
        if (GetFileAttributesW(full.c_str()) == INVALID_FILE_ATTRIBUTES) return full;
    }
    return folder + L"\\" + name;
}
static void leaveIfIdle() {
    if (pinCount == 0 && !overlay && !recPill) PostQuitMessage(0);
}
static void closeRecording() {
    KillTimer(recPill, RecTimer);
    if (recFrame) DestroyWindow(recFrame);
    if (recPill) DestroyWindow(recPill);
    recFrame = recPill = nullptr;
    --pinCount;
    leaveIfIdle();
}
static void beginSaving() {
    if (recState != RecState::Recording) return;
    recState = RecState::Saving;
    HWND pill = recPill;
    std::thread([pill] {
        bool ok = recorder.stop(); // finishes the file: a second or two for a long video
        PostMessageW(pill, RecDone, ok, 0);
    }).detach();
    InvalidateRect(recPill, nullptr, FALSE);
}
static void recClicked() {
    switch (recState) {
        case RecState::Countdown:
        case RecState::Failed: closeRecording(); break;
        case RecState::Recording: beginSaving(); break;
        case RecState::Saved: {
            auto arguments = L"/select,\"" + recFile + L"\"";
            ShellExecuteW(nullptr, L"open", L"explorer.exe", arguments.c_str(), nullptr, SW_SHOWNORMAL);
            closeRecording();
            break;
        }
        case RecState::Saving: break;
    }
}
struct PillButton {
    int id; // 1: the main button (Cancel / Stop / Show / Close), 2: Pause / Resume
    RECT r;
    std::wstring label;
};
static std::vector<PillButton> pillButtons(int W, int H) {
    std::vector<PillButton> out;
    std::wstring main;
    switch (recState) {
        case RecState::Countdown: main = tr::pick(L"Cancel", L"Отмена"); break;
        case RecState::Recording: main = tr::pick(L"Stop", L"Стоп"); break;
        case RecState::Saved: main = tr::pick(L"Show", L"Показать"); break;
        case RecState::Failed: main = tr::pick(L"Close", L"Закрыть"); break;
        case RecState::Saving: break;
    }
    float x = (float)(W - px(8));
    auto add = [&](int id, const std::wstring& label) {
        float bw = ui::measure(device.write, label, style.face, ui::font::Text * style.s) + (float)px(28);
        out.push_back({id, RECT{(LONG)(x - bw), (LONG)px(8), (LONG)x, (LONG)(H - px(8))}, label});
        x -= bw + (float)px(6);
    };
    if (!main.empty()) add(1, main);
    if (recState == RecState::Recording) add(2, recorder.isPaused() ? tr::pick(L"Resume", L"Продолжить") : tr::pick(L"Pause", L"Пауза"));
    return out;
}
static int pillHit(HWND w, POINT p) {
    RECT client;
    GetClientRect(w, &client);
    for (auto& b : pillButtons(client.right, client.bottom))
        if (PtInRect(&b.r, p)) return b.id;
    return 0;
}
static void drawRec() {
    RECT client;
    GetClientRect(recPill, &client);
    auto rt = recTarget.begin(device, recPill);
    if (!rt) return;
    rt->SetDpi(96.f, 96.f);
    ui::Canvas c{rt, device.write, style};
    float s = style.s, W = (float)client.right, H = (float)client.bottom;
    c.fill(D2D1::RectF(0.f, 0.f, W, H), 0, render::color(style.bg));
    c.stroke(D2D1::RectF(.5f, .5f, W - .5f, H - .5f), 0, c.fg(ui::alpha::Border));
    ULONGLONG now = GetTickCount64();
    std::wstring label;
    bool dot = false, soundIcons = false, paused = recorder.isPaused();
    switch (recState) {
        case RecState::Countdown:
            label = std::wstring(tr::pick(L"Recording starts in ", L"Запись начнётся через ")) + std::to_wstring(std::max(1LL, 3 - (long long)(now - recStateAt) / 1000));
            break;
        case RecState::Recording:
            label = rec::clockText(recorder.seconds());
            if (paused) label += std::wstring(L"  ·  ") + tr::pick(L"Paused", L"Пауза");
            soundIcons = recFormat == rec::Format::Mp4 && !paused;
            dot = true;
            break;
        case RecState::Saving: label = tr::pick(L"Saving…", L"Сохранение…"); break;
        case RecState::Saved:
            label = std::wstring(tr::pick(L"Saved", L"Сохранено")) + L" · " + leafOf(recFile.substr(0, recFile.find_last_of(L'\\'))); // and where: the folder
            break;
        case RecState::Failed:
            if (recorder.why() == rec::Recorder::Why::DiskFull) label = tr::pick(L"The disk is full: free some space and try again", L"Диск заполнен: освободите место и повторите");
            else if (recorder.why() == rec::Recorder::Why::File || recFile.empty())
                label = tr::pick(L"Could not write the file: check the folder and access", L"Не удалось записать файл: проверьте папку и доступ");
            else if (recFormat == rec::Format::Mp4 && recorder.why() == rec::Recorder::Why::NoEncoder) label = tr::pick(L"No video encoder — try GIF", L"Нет видеокодека, попробуйте GIF");
            else label = tr::pick(L"Could not record", L"Не удалось записать");
            break;
    }
    float left = (float)px(16);
    if (dot) {
        float blink = paused ? .5f : .55f + .45f * std::fabs(std::sin((float)(now % 1000) / 1000.f * 3.14159f)), r = 5.f * s;
        c.fill(D2D1::RectF(left, H / 2 - r, left + 2 * r, H / 2 + r), r / s, paused ? c.fg(.6f) : render::color(style.danger, blink));
        left += 2 * r + (float)px(10);
    }
    float textRight = W - (float)px(8);
    for (auto& b : pillButtons(client.right, client.bottom)) {
        bool hot = recHover == b.id;
        c.fill(D2D1::RectF((float)b.r.left, (float)b.r.top, (float)b.r.right, (float)b.r.bottom), ui::radius::Button, c.accent(hot ? .38f : b.id == 1 ? .22f : .14f));
        c.text(b.label, b.r, ui::font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg(.95f), DWRITE_TEXT_ALIGNMENT_CENTER);
        textRight = std::min(textRight, (float)b.r.left - (float)px(8));
    }
    RECT text{(LONG)left, 0, (LONG)textRight, (LONG)H};
    c.text(label, text, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.92f));
    if (soundIcons) { // what goes into the file: the sound of the system (speaker) and the microphone
        float x = left + ui::measure(device.write, label, style.face, ui::font::Text * s) + (float)px(14);
        for (auto [on, glyph] : {std::pair<bool, wchar_t>{recSound, 0xE767}, std::pair<bool, wchar_t>{recMic, 0xE720}}) {
            if (!on || x + px(22) > textRight) continue;
            RECT icon{(LONG)x, 0, (LONG)(x + px(22)), (LONG)H};
            render::text(rt, device.write, std::wstring(1, glyph), icon, L"Segoe Fluent Icons", 15.f * s, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.7f), DWRITE_TEXT_ALIGNMENT_CENTER);
            x += (float)px(24);
        }
    }
    recTarget.end();
}
static void followFrame() { // the outline of a recorded window goes with the window
    if (!recFollow || !recFrame || !IsWindow(recFollow) || IsIconic(recFollow)) return;
    RECT screenBox{vx, vy, vx + vw, vy + vh};
    RECT now = rec::followWindow(frameOf(recFollow), recRegion.right - recRegion.left, recRegion.bottom - recRegion.top, screenBox);
    int border = std::max(2, px(3));
    SetWindowPos(recFrame, nullptr, now.left - border, now.top - border, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}
static LRESULT CALLBACK recProc(HWND w, UINT message, WPARAM a, LPARAM b) {
    switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            drawRec();
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_MOUSEMOVE: {
            int hit = pillHit(w, POINT{GET_X_LPARAM(b), GET_Y_LPARAM(b)});
            if (hit != recHover) {
                recHover = hit;
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
                TrackMouseEvent(&track);
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            recHover = 0;
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        case WM_LBUTTONUP:
            if (recState == RecState::Recording) { // only the buttons act while recording: a stray click on the time must not end it
                int hit = pillHit(w, POINT{GET_X_LPARAM(b), GET_Y_LPARAM(b)});
                if (hit == 1) recClicked();
                else if (hit == 2) {
                    recorder.pause(!recorder.isPaused());
                    if (recFrame) InvalidateRect(recFrame, nullptr, TRUE);
                    InvalidateRect(w, nullptr, FALSE);
                }
            } else
                recClicked();
            return 0;
        case RecStopRequest: // the chord pressed again
            if (recState == RecState::Recording) beginSaving();
            else if (recState == RecState::Countdown) closeRecording();
            return 0;
        case RecDone:
            recState = a ? RecState::Saved : RecState::Failed;
            recStateAt = GetTickCount64();
            if (!a) recFile.clear();
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        case WM_TIMER: {
            ULONGLONG now = GetTickCount64();
            if (recState == RecState::Countdown && now - recStateAt >= 3000) {
                if (!GetEnvironmentVariableW(L"NOTNOW_RECORD_GDI", nullptr, 0)) // the variable keeps the old GDI copy (comparisons, a driver in doubt)
                    recorder.useGrabber([] { return std::unique_ptr<rec::Grabber>(new rec::DesktopDup()); });
                if (recorder.start(recRegion, recFormat, recFile, recOptions)) {
                    recState = RecState::Recording;
                    recStateAt = now;
                    if (recFrame) InvalidateRect(recFrame, nullptr, TRUE);
                } else
                    recState = RecState::Failed;
            } else if (recState == RecState::Recording && recorder.finished()) {
                beginSaving(); // the GIF time limit or an encoder error
            } else if ((recState == RecState::Saved || recState == RecState::Failed) && now - recStateAt > 7000) {
                closeRecording();
                return 0;
            }
            if (recState == RecState::Recording || recState == RecState::Countdown) followFrame();
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        }
        case WM_DESTROY:
            recTarget.drop();
            return 0;
    }
    return DefWindowProcW(w, message, a, b);
}
static LRESULT CALLBACK recFrameProc(HWND w, UINT message, WPARAM a, LPARAM b) {
    if (message == WM_ERASEBKGND) {
        RECT r;
        GetClientRect(w, &r);
        HBRUSH brush = CreateSolidBrush(recState == RecState::Recording && !recorder.isPaused() ? style.danger : style.accent);
        FillRect((HDC)a, &r, brush);
        DeleteObject(brush);
        return 1;
    }
    if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(w, message, a, b);
}
static void excludeFromCapture(HWND w) { // WDA_EXCLUDEFROMCAPTURE (Windows 10 2004+); NOTNOW_RECORD_SHOW_UI lets a test screenshot see the windows
    if (!GetEnvironmentVariableW(L"NOTNOW_RECORD_SHOW_UI", nullptr, 0)) SetWindowDisplayAffinity(w, 0x11);
}
static void startRecordingWindows() {
    auto folder = recordingFolder();
    SYSTEMTIME t;
    GetLocalTime(&t);
    recFile = folder.empty() ? L"" : freeFile(folder, rec::fileName(t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, recFormat));
    if (!recFile.empty()) { // the file is tried now, not after the countdown: a folder that cannot be written says so at once
        HANDLE probe = CreateFileW(recFile.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (probe == INVALID_HANDLE_VALUE) recFile.clear();
        else {
            CloseHandle(probe);
            DeleteFileW(recFile.c_str());
        }
    }
    { // the pill and the outline follow the scale of the screen that is recorded, not of the one the layer started on
        POINT middle{(recRegion.left + recRegion.right) / 2, (recRegion.top + recRegion.bottom) / 2};
        if (auto shcore = LoadLibraryExW(L"shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
            using DpiFor = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
            UINT dx = 0, dy = 0;
            if (auto get = (DpiFor)GetProcAddress(shcore, "GetDpiForMonitor"); get && SUCCEEDED(get(MonitorFromPoint(middle, MONITOR_DEFAULTTONEAREST), 0 /* MDT_EFFECTIVE_DPI */, &dx, &dy)) && dx)
                style.init(configPath.c_str(), dx);
        }
        recOptions.scale = style.s;
    }
    HINSTANCE instance = GetModuleHandleW(nullptr);
    int border = std::max(2, px(3));
    RECT outer{recRegion.left - border, recRegion.top - border, recRegion.right + border, recRegion.bottom + border};
    int ow = outer.right - outer.left, oh = outer.bottom - outer.top;
    recFrame = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT, RecFrameClass, L"", WS_POPUP, outer.left, outer.top, ow, oh,
                               nullptr, nullptr, instance, nullptr);
    if (recFrame) {
        SetLayeredWindowAttributes(recFrame, 0, 255, LWA_ALPHA);
        HRGN ring = CreateRectRgn(0, 0, ow, oh), hole = CreateRectRgn(border, border, ow - border, oh - border);
        CombineRgn(ring, ring, hole, RGN_DIFF);
        SetWindowRgn(recFrame, ring, FALSE); // the window owns the region now
        DeleteObject(hole);
        excludeFromCapture(recFrame);
    }
    int pw = px(390), ph = px(52);
    int x = std::clamp((int)((recRegion.left + recRegion.right) / 2 - pw / 2), vx + px(8), vx + vw - pw - px(8));
    int y = recRegion.bottom + border + px(10);
    if (y + ph > vy + vh - px(8)) y = recRegion.top - border - px(10) - ph; // no room below: above
    if (y < vy + px(8)) y = recRegion.bottom - ph - px(16); // the region fills the screen: inside, at the bottom
    recTarget.software = true;
    recPill = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, RecClass, tr::pick(L"NotNow Shell — recording", L"NotNow Shell — запись экрана"), WS_POPUP, x, y, pw, ph,
                              nullptr, nullptr, instance, nullptr);
    if (!recPill) {
        if (recFrame) DestroyWindow(recFrame);
        recPill = recFrame = nullptr;
        --pinCount;
        leaveIfIdle();
        return;
    }
    DWORD corner = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(recPill, 33, &corner, sizeof(corner));
    excludeFromCapture(recPill);
    recState = recFile.empty() ? RecState::Failed : RecState::Countdown; // no file could be made: the pill says so instead of vanishing
    recStateAt = GetTickCount64();
    recHover = 0;
    if (recFrame) ShowWindow(recFrame, SW_SHOWNA);
    ShowWindow(recPill, SW_SHOWNA);
    SetTimer(recPill, RecTimer, 100, nullptr);
}
static void beginRecording(rec::Format format) {
    if (snip::width(sel) < 16 || snip::height(sel) < 16) {
        toast = tr::pick(L"Select a larger area to record", L"Выделите область побольше");
        SetTimer(overlay, SaveTimer, 1800, nullptr);
        invalidate();
        return;
    }
    recRegion = RECT{sel.left + vx, sel.top + vy, sel.right + vx, sel.bottom + vy};
    recFormat = format;
    recSound = GetPrivateProfileIntW(L"snip", L"recordSound", 1, configPath.c_str()) != 0;
    recMic = GetPrivateProfileIntW(L"snip", L"recordMic", 0, configPath.c_str()) != 0;
    recOptions = rec::Options{};
    recOptions.system = recSound;
    recOptions.microphone = recMic;
    recOptions.highQuality = ini(configPath.c_str(), L"snip", L"recordQuality", L"high") != L"normal";
    recOptions.fps = GetPrivateProfileIntW(L"snip", L"recordFps", 30, configPath.c_str()) >= 60 ? rec::Mp4FpsHigh : rec::Mp4Fps;
    recOptions.highlight = GetPrivateProfileIntW(L"snip", L"recordHighlight", 1, configPath.c_str()) != 0;
    recFollow = pickedWindow;
    recOptions.follow = pickedWindow;
    recPending = true;
    ++pinCount; // the process lives on while the pill does
    startClose();
}
static void act(int id) {
    if (id >= BRectangle && id <= BPen) {
        Tool picked = id == BRectangle ? Tool::Rectangle : id == BArrow ? Tool::Arrow : id == BBlur ? Tool::Blur : Tool::Pen;
        tool = tool == picked ? Tool::Select : picked; // a second press goes back to moving the selection
        invalidate();
        wake();
    } else if (id == BPin) {
        if (pinSelection()) startClose();
    } else if (id == BSave) {
        std::wstring saved;
        if (saveToFile(saved)) {
            auto where = saved.substr(0, saved.find_last_of(L'\\'));
            toast = tr::pick(L"Saved: ", L"Сохранено: ") + leafOf(where) + L"\\" + saved.substr(saved.find_last_of(L'\\') + 1); // the folder too
            SetTimer(overlay, SaveTimer, 2200, nullptr);
            invalidate();
        } else {
            toast = tr::pick(L"Couldn't save the picture", L"Не удалось сохранить снимок");
            SetTimer(overlay, SaveTimer, 1800, nullptr);
            invalidate();
        }
    } else if (id == BCopy) {
        if (copyToClipboard()) startClose();
    } else if (id == BGif || id == BVideo) {
        beginRecording(id == BGif ? rec::Format::Gif : rec::Format::Mp4);
    } else if (id == BWindow) {
        picking = true;
        updateHoverWindow();
        invalidate();
    }
}
static void selectMonitorAtCursor() {
    POINT cursor{};
    GetCursorPos(&cursor);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY), &mi);
    sel = RECT{mi.rcMonitor.left - vx, mi.rcMonitor.top - vy, mi.rcMonitor.right - vx, mi.rcMonitor.bottom - vy};
    pickedWindow = nullptr;
    picking = false;
    phase = Phase::Selected;
    toolbarAt = nowMs();
    marks.clear();
    invalidate();
    wake();
}
static void undo() {
    if (!marks.empty()) {
        render::release(marks.back().bitmap);
        marks.pop_back();
        invalidate();
    }
}
static LPCWSTR cursorFor(snip::Handle h) {
    switch (h) {
        case snip::Handle::TopLeft:
        case snip::Handle::BottomRight: return IDC_SIZENWSE;
        case snip::Handle::TopRight:
        case snip::Handle::BottomLeft: return IDC_SIZENESW;
        case snip::Handle::Top:
        case snip::Handle::Bottom: return IDC_SIZENS;
        case snip::Handle::Left:
        case snip::Handle::Right: return IDC_SIZEWE;
        case snip::Handle::Inside: return IDC_SIZEALL;
        default: return IDC_CROSS;
    }
}
static POINT cursorPoint() {
    POINT p{};
    GetCursorPos(&p);
    return POINT{p.x - vx, p.y - vy};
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
        case WM_APP + 9: // automation: press the toolbar button `a` (Button), or with a == 0 select the monitor under the cursor
            if (a == 0) selectMonitorAtCursor();
            else if (phase == Phase::Selected) act((int)a);
            return 0;
        case WM_TIMER:
            if (a == FocusTimer) {
                KillTimer(w, FocusTimer);
                if (closing) return 0;
                HWND front = GetForegroundWindow();
                if (front == w) return 0; // got it back already
                wchar_t cls[64]{};
                if (front) GetClassNameW(front, cls, 64);
                // Nobody (the flyout is still closing) or a window of ours: take the focus back. Anything else (Alt+Tab, another program) ends it.
                if ((!front || !wcsncmp(cls, L"NotNow Shell.", 11)) && reclaimed < 6) {
                    ++reclaimed;
                    DWORD frontThread = front ? GetWindowThreadProcessId(front, nullptr) : 0, mine = GetCurrentThreadId();
                    bool joined = frontThread && frontThread != mine && !IsHungAppWindow(front) && AttachThreadInput(mine, frontThread, TRUE);
                    BringWindowToTop(w);
                    SetForegroundWindow(w);
                    if (joined) AttachThreadInput(mine, frontThread, FALSE);
                    SetTimer(w, FocusTimer, 150, nullptr); // check again that it stayed
                } else
                    startClose();
                return 0;
            }
            if (a == AnimTimer) {
                frames.ack();
                step();
            } else if (a == SaveTimer) {
                KillTimer(w, SaveTimer);
                bool saved = toast.rfind(tr::pick(L"Saved: ", L"Сохранено: "), 0) == 0;
                toast.clear();
                if (saved) startClose();
                else invalidate();
            }
            return 0;
        case WM_SETCURSOR: {
            if (LOWORD(b) != HTCLIENT) break;
            POINT p = cursorPoint();
            LPCWSTR id = IDC_CROSS;
            if (picking) id = IDC_HAND;
            else if (phase == Phase::Selected) {
                int onBar = hitToolbar(p);
                if (onBar != -1) id = IDC_ARROW;
                else if (tool != Tool::Select && PtInRect(&sel, p)) id = IDC_CROSS;
                else id = cursorFor(snip::hit(sel, p, px(7)));
            }
            SetCursor(LoadCursorW(nullptr, id));
            return TRUE;
        }
        case WM_MOUSEMOVE: {
            POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            if (picking) updateHoverWindow();
            int over = hitToolbar(p);
            int hot = over > 0 ? over : 0;
            if (hot != hoverButton) {
                hoverButton = hot;
                invalidate();
                wake();
            }
            if (phase == Phase::Dragging) {
                sel = snip::clampTo(snip::normalized(startPoint, p), bounds());
                invalidate();
            } else if (drawingNow) {
                POINT clamped{std::clamp((int)p.x, (int)sel.left, (int)sel.right), std::clamp((int)p.y, (int)sel.top, (int)sel.bottom)};
                if (drawing.kind == Tool::Pen) {
                    if (drawing.points.empty() || abs(drawing.points.back().x - clamped.x) + abs(drawing.points.back().y - clamped.y) >= 2) drawing.points.push_back(clamped);
                } else if (drawing.points.size() >= 2)
                    drawing.points[1] = clamped;
                invalidate();
            } else if (grabbing != snip::Handle::None) {
                if (grabbing == snip::Handle::Inside) sel = snip::moved(grabSel, p.x - startPoint.x, p.y - startPoint.y, bounds());
                else sel = snip::resize(grabSel, grabbing, p, bounds());
                invalidate();
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            hoverButton = 0;
            invalidate();
            wake();
            return 0;
        case WM_LBUTTONDOWN: {
            POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            if (!toast.empty()) return 0;
            if (picking) { // a click on the lit window selects it
                updateHoverWindow();
                if (hoverWindow && snip::width(hoverRect) >= 8 && snip::height(hoverRect) >= 8) {
                    sel = hoverRect;
                    pickedWindow = hoverWindow;
                    picking = false;
                    phase = Phase::Selected;
                    marks.clear();
                    tool = Tool::Select;
                    toolbarAt = nowMs();
                    wake();
                    invalidate();
                }
                return 0;
            }
            int onBar = hitToolbar(p);
            if (onBar > 0) {
                press.down(onBar);
                SetCapture(w);
                invalidate();
                wake();
                return 0;
            }
            if (onBar == -2) return 0;
            if (phase == Phase::Selected) {
                if (tool != Tool::Select && PtInRect(&sel, p)) {
                    drawing = Mark{};
                    drawing.kind = tool;
                    drawing.points = {p, p};
                    if (tool == Tool::Pen) drawing.points = {p};
                    drawingNow = true;
                    SetCapture(w);
                    return 0;
                }
                auto h = snip::hit(sel, p, px(7));
                if (h != snip::Handle::None) {
                    pickedWindow = nullptr; // moved or resized by hand: a rectangle, not a window any more
                    grabbing = h;
                    grabSel = sel;
                    startPoint = p;
                    SetCapture(w);
                    return 0;
                }
            }
            pickedWindow = nullptr;
            phase = Phase::Dragging;
            marks.clear();
            tool = Tool::Select;
            startPoint = p;
            sel = RECT{p.x, p.y, p.x, p.y};
            SetCapture(w);
            invalidate();
            return 0;
        }
        case WM_LBUTTONUP: {
            POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            // ReleaseCapture sends WM_CAPTURECHANGED at once, which lets go of the press: read it first.
            bool pressed = press.held;
            int key = press.key;
            if (GetCapture() == w) ReleaseCapture();
            if (pressed) {
                press.up();
                invalidate();
                wake();
                if (key != ui::Press::None && hitToolbar(p) == key) act(key);
                return 0;
            }
            if (phase == Phase::Dragging) {
                phase = snip::width(sel) >= 4 && snip::height(sel) >= 4 ? Phase::Selected : Phase::Idle;
                if (phase == Phase::Idle) sel = RECT{};
                else {
                    toolbarAt = nowMs();
                    wake();
                }
            } else if (drawingNow) {
                drawingNow = false;
                if (!markIsEmpty(drawing)) marks.push_back(finishMark(drawing));
            }
            grabbing = snip::Handle::None;
            invalidate();
            return 0;
        }
        case WM_CAPTURECHANGED:
            press.up();
            wake();
            return 0;
        case WM_RBUTTONUP:
            if (picking) {
                picking = false;
                invalidate();
            } else if (phase == Phase::Idle) startClose();
            else {
                phase = Phase::Idle;
                sel = RECT{};
                marks.clear();
                tool = Tool::Select;
                invalidate();
            }
            return 0;
        case WM_KEYDOWN: {
            bool ctrl = GetKeyState(VK_CONTROL) < 0;
            if (a == VK_ESCAPE) {
                if (picking) {
                    picking = false;
                    invalidate();
                } else
                    startClose();
            } else if (a == VK_RETURN && phase == Phase::Selected && !picking) act(recordMode ? BVideo : BCopy); // the recording key: Enter records a video
            else if (ctrl && a == 'C' && phase == Phase::Selected && !recordMode) act(BCopy);
            else if (ctrl && a == 'S' && phase == Phase::Selected && !recordMode) act(BSave);
            else if (ctrl && a == 'Z') undo();
            else if (a == 'F' && !ctrl) selectMonitorAtCursor();
            else if (a == 'W' && !ctrl) {
                picking = !picking;
                if (picking) updateHoverWindow();
                invalidate();
            }
            return 0;
        }
        case WM_ACTIVATE:
            // Losing the activation closes the layer (Alt+Tab, another program), but one of our own flyouts or menus that closes
            // right now hands the focus back to its owner, and that took the layer away at once (quick settings with a menu open
            // and the notification centre: the hotkey only made them all collapse). So it is decided a moment later, when it is known
            // who got the focus.
            if (LOWORD(a) == WA_INACTIVE) {
                if (activated && !closing) SetTimer(w, FocusTimer, 150, nullptr);
            } else
                activated = true;
            return 0;

        case WM_MOUSEACTIVATE: return MA_ACTIVATE;
        case WM_CLOSE: startClose(); return 0;
        case WM_DESTROY:
            frames.stop();
            KillTimer(w, SaveTimer);
            render::release(shotBitmap);
            for (auto& m : marks) render::release(m.bitmap);
            render::release(target.target);
            overlay = nullptr;
            if (recPending) { // the Gif / Video button: the layer is gone, the recording windows take over
                recPending = false;
                startRecordingWindows();
            }
            if (pinCount == 0) PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(w, message, a, b);
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    crash::install(L"NotNowSnip", &configPath);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t path[32768];
    GetModuleFileNameW(nullptr, path, 32768);
    configPath = path;
    configPath.resize(configPath.find_last_of(L"\\/"));
    configPath += L"\\notnow.ini";
    int argc = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (args) {
        for (int i = 1; i < argc; ++i)
            if (!wcscmp(args[i], L"--config") && i + 1 < argc) configPath = args[++i];
            else if (!wcscmp(args[i], L"--record")) recordMode = true; // the recording key: the layer offers GIF / Video only
        LocalFree(args);
    }
    crash::testFault();
    if (auto recording = FindWindowW(RecClass, nullptr)) { // a second launch while recording stops it
        PostMessageW(recording, RecStopRequest, 0, 0);
        if (SUCCEEDED(com)) CoUninitialize();
        return 0;
    }
    if (auto open = FindWindowW(OverlayClass, nullptr)) { // a second launch closes the layer
        PostMessageW(open, WM_CLOSE, 0, 0);
        if (SUCCEEDED(com)) CoUninitialize();
        return 0;
    }
    if (!captureScreen()) {
        if (SUCCEEDED(com)) CoUninitialize();
        return 2;
    }
    tr::setLanguage(ini(configPath.c_str(), L"ui", L"language", L"auto"));
    WNDCLASSW wc{};
    wc.style = CS_DBLCLKS;
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = OverlayClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_CROSS);
    wc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)); // the program's own icon in the title bar, taskbar and Alt+Tab
    RegisterClassW(&wc);
    WNDCLASSW pc{};
    pc.hInstance = instance;
    pc.lpfnWndProc = pinProc;
    pc.lpszClassName = PinClass;
    pc.hCursor = LoadCursorW(nullptr, IDC_SIZEALL);
    pc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)); // the program's own icon in the title bar, taskbar and Alt+Tab
    RegisterClassW(&pc);
    WNDCLASSW rc{};
    rc.hInstance = instance;
    rc.lpfnWndProc = recProc;
    rc.lpszClassName = RecClass;
    rc.hCursor = LoadCursorW(nullptr, IDC_HAND);
    rc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)); // the program's own icon in the title bar, taskbar and Alt+Tab
    RegisterClassW(&rc);
    WNDCLASSW fc{};
    fc.hInstance = instance;
    fc.lpfnWndProc = recFrameProc;
    fc.lpszClassName = RecFrameClass;
    fc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)); // the program's own icon in the title bar, taskbar and Alt+Tab
    RegisterClassW(&fc);
    overlay = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, OverlayClass, tr::pick(L"NotNow Shell — screenshot", L"NotNow Shell — снимок экрана"), WS_POPUP, vx, vy, vw, vh,
                              nullptr, nullptr, instance, nullptr);
    if (!overlay) {
        if (SUCCEEDED(com)) CoUninitialize();
        return 1;
    }
    SetPropW(overlay, L"NotNow.Overlay", (HANDLE)1); // not a fullscreen game: the keyboard hooks stay on (common.hpp)
    UINT scale = GetDpiForWindow(overlay); // the overlay spans every screen: the bar and hints follow the scale of the screen the pointer is on
    if (auto shcore = LoadLibraryExW(L"shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        using DpiFor = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
        POINT here{};
        UINT dx = 0, dy = 0;
        if (auto get = (DpiFor)GetProcAddress(shcore, "GetDpiForMonitor"); get && GetCursorPos(&here) &&
                                                                         SUCCEEDED(get(MonitorFromPoint(here, MONITOR_DEFAULTTONEAREST), 0 /* MDT_EFFECTIVE_DPI */, &dx, &dy)) && dx)
            scale = dx;
    }
    style.init(configPath.c_str(), scale);
    ShowWindow(overlay, SW_SHOW);
    SetForegroundWindow(overlay);
    SetFocus(overlay);
    invalidate();
    wake(); // the dim layer fades in
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (SUCCEEDED(com)) CoUninitialize();
    return 0;
}
