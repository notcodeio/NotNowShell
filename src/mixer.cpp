// Volume mixer flyout: master volume plus one slider per program, drawn with Direct2D like the launcher.
// The window appears at once and is filled afterwards (sessions, icons), and every change eases in:
// open/close fade and slide, row hover, slider thumb, level and peak meter, mute, list height.
#include "audio.hpp"
#include "glyphs.hpp"
#include "strings.hpp"
#include "vsync.hpp"
#include <shobjidl.h>
#include <atomic>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
static HWND window;
static Theme theme;
static render::Device device;
static render::HwndTarget target;
static audio::Endpoint output;
static audio::Sessions sessions;
static std::wstring configPath, fontFace;
static int dpi = 96, hover = -1, hoverPart = 0, dragging = -1;
static bool activated = false, outputOk = false, tracking = false, hasAnchor = false, loaded = false, closing = false;
static int anchorX = 0, anchorY = 0;
static float outputLevel = 0;
static BOOL outputMuted = FALSE;
static std::vector<audio::AppVolume> apps;
constexpr int maxRows = 8, iconSize = 64;
enum Part { PartNone, PartIcon, PartSlider, PartSettings };
constexpr UINT Tick = 1, Populate = WM_APP + 1, IconReady = WM_APP + 2, FrameMsg = WM_APP + 3;
static vsync::Pump pump; // one frame per display refresh while animating, not a 15 ms timer

// ---- icons: loaded on pool threads, turned into Direct2D bitmaps on the UI thread ----
struct IconSlot {
    int state = 0; // 1 loading, 2 ready, 3 none
    bool retried = false;
    std::vector<uint8_t> pixels;
    ID2D1Bitmap* bitmap = nullptr;
};
static std::map<std::wstring, IconSlot> icons;
static std::mutex iconLock;
static std::atomic<int> iconJobs{0};
static ID2D1RenderTarget* bitmapOwner = nullptr;
static bool loadIconPixels(const std::wstring& path, std::vector<uint8_t>& out) {
    IShellItemImageFactory* factory = nullptr;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&factory)))) return false;
    HBITMAP bitmap = nullptr;
    auto result = factory->GetImage(SIZE{iconSize, iconSize}, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &bitmap);
    factory->Release();
    if (FAILED(result) || !bitmap) return false;
    BITMAP info{};
    GetObjectW(bitmap, sizeof(info), &info);
    if (info.bmWidth != iconSize || info.bmHeight != iconSize) {
        DeleteObject(bitmap);
        return false;
    }
    BITMAPINFO header{};
    header.bmiHeader = {sizeof(BITMAPINFOHEADER), iconSize, -iconSize, 1, 32, BI_RGB};
    out.assign((size_t)iconSize * iconSize * 4, 0);
    auto dc = GetDC(nullptr);
    bool ok = GetDIBits(dc, bitmap, 0, iconSize, out.data(), &header, DIB_RGB_COLORS) != 0;
    ReleaseDC(nullptr, dc);
    DeleteObject(bitmap);
    if (!ok) return false;
    bool anyAlpha = false;
    for (size_t i = 3; i < out.size(); i += 4) anyAlpha |= out[i] != 0;
    if (!anyAlpha)
        for (size_t i = 3; i < out.size(); i += 4) out[i] = 255;
    return true;
}
static void CALLBACK iconWork(PTP_CALLBACK_INSTANCE, void* context) {
    std::unique_ptr<std::wstring> path((std::wstring*)context);
    std::vector<uint8_t> pixels;
    auto co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); // shell icon handlers expect an STA
    bool ok = loadIconPixels(*path, pixels);
    if (SUCCEEDED(co)) CoUninitialize();
    {
        std::lock_guard<std::mutex> lock(iconLock);
        auto& slot = icons[*path];
        slot.pixels = std::move(pixels);
        slot.state = ok ? 2 : 3;
    }
    PostMessageW(window, IconReady, 0, 0);
    --iconJobs;
}
// The program's icon once it has loaded; nullptr while loading or when there is none.
static ID2D1Bitmap* iconFor(ID2D1RenderTarget* rt, const audio::AppVolume& app) {
    if (app.imagePath.empty()) return nullptr;
    std::lock_guard<std::mutex> lock(iconLock);
    if (bitmapOwner != rt) {
        for (auto& entry : icons) render::release(entry.second.bitmap);
        bitmapOwner = rt;
    }
    auto found = icons.find(app.imagePath);
    if (found == icons.end()) {
        icons[app.imagePath].state = 1;
        ++iconJobs;
        if (!TrySubmitThreadpoolCallback(iconWork, new std::wstring(app.imagePath), nullptr)) {
            --iconJobs;
            icons[app.imagePath].state = 3;
        }
        return nullptr;
    }
    auto& slot = found->second;
    if (slot.state == 3 && !slot.retried) { // some shell icon handlers only work on the UI thread: one more try there
        slot.retried = true;
        slot.state = loadIconPixels(app.imagePath, slot.pixels) ? 2 : 3;
    }
    if (slot.state != 2) return nullptr;
    if (!slot.bitmap)
        rt->CreateBitmap(D2D1::SizeU(iconSize, iconSize), slot.pixels.data(), iconSize * 4,
                         D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)),
                         &slot.bitmap);
    return slot.bitmap;
}

// ---- animation state ----
struct RowAnim {
    float hover = 0, appear = 0, level = 0, peak = 0, mute = 0, active = 0;
    bool fresh = true;
};
static std::map<std::wstring, RowAnim> anims; // by program key, "" is the master volume
static float linkHover = 0, heightShown = 0;
static double openedAt = 0, closingAt = 0, lastFrame = 0;
static int posX = 0, baseY = 0, shownX = INT_MIN, shownY = INT_MIN, shownH = -1, shownAlpha = -1;
static bool anchoredTop = true;
constexpr double openMs = 190, closeMs = 120;
static float lerp(float a, float b, float t) {
    return a + (b - a) * t;
}
static D2D1_COLOR_F mix(D2D1_COLOR_F a, D2D1_COLOR_F b, float t) {
    return D2D1::ColorF(lerp(a.r, b.r, t), lerp(a.g, b.g, t), lerp(a.b, b.b, t), lerp(a.a, b.a, t));
}

static float scale() {
    return dpi / 96.f;
}
static int px(int n) {
    return MulDiv(n, dpi, 96);
}
static int shownApps() {
    return std::min<int>((int)apps.size(), maxRows);
}
static int rowCount() {
    return 1 + shownApps();
}
// Row 0 is the master volume, rows 1.. are programs.
static int rowTop(int row) {
    return px(12) + (row == 0 ? 0 : px(56) + px(9) + (row - 1) * px(56));
}
static RECT rowRect(int row, int width) {
    return RECT{0, rowTop(row), width, rowTop(row) + px(56)};
}
static RECT iconRect(int row, int width) {
    auto r = rowRect(row, width);
    int size = px(36), y = (r.top + r.bottom - size) / 2;
    return RECT{px(16), y, px(16) + size, y + size};
}
static RECT trackRect(int row, int width) {
    auto r = rowRect(row, width);
    return RECT{px(16 + 36 + 14), r.top + px(36), width - px(16 + 46), r.top + px(36) + px(4)};
}
static RECT sliderHit(int row, int width) {
    auto t = trackRect(row, width);
    return RECT{t.left - px(8), t.top - px(10), t.right + px(8), t.bottom + px(10)};
}
static int clientHeight() {
    RECT r;
    GetClientRect(window, &r);
    return r.bottom;
}
static RECT footerRect(int width) {
    int height = clientHeight();
    return RECT{0, height - px(40), width, height};
}
static RECT settingsRect(int width) {
    auto f = footerRect(width);
    int half = px(110);
    return RECT{width / 2 - half, f.top, width / 2 + half, f.bottom};
}
static bool inside(const RECT& r, int x, int y) {
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}
static void hitTest(int x, int y, int width, int& row, int& part) {
    row = -1;
    part = PartNone;
    if (inside(settingsRect(width), x, y)) {
        part = PartSettings;
        return;
    }
    for (int i = 0; i < rowCount(); ++i) {
        if (!inside(rowRect(i, width), x, y)) continue;
        row = i;
        if (inside(iconRect(i, width), x, y))
            part = PartIcon;
        else if (inside(sliderHit(i, width), x, y))
            part = PartSlider;
        return;
    }
}
static std::wstring rowKey(int row) {
    return row == 0 ? std::wstring() : apps[row - 1].key;
}
static float rowLevel(int row) {
    return row == 0 ? outputLevel : apps[row - 1].level;
}
static bool rowMuted(int row) {
    return row == 0 ? outputMuted != FALSE : apps[row - 1].muted;
}
static float rowPeak(int row) {
    return row == 0 ? 0.f : apps[row - 1].peak;
}
static void setRowLevel(int row, float level) {
    level = std::clamp(level, 0.f, 1.f);
    if (row == 0) {
        if (output.setLevel(level)) outputLevel = level;
    } else {
        sessions.apply(apps[row - 1].key, level, -1);
        apps[row - 1].level = level;
        if (level > 0.f && apps[row - 1].muted) { // raising a muted program's slider un-mutes it, as Windows does
            sessions.apply(apps[row - 1].key, -1.f, 0);
            apps[row - 1].muted = false;
        }
    }
}
static void toggleMute(int row) {
    if (row == 0) {
        if (output.setMute(!outputMuted)) outputMuted = !outputMuted;
    } else {
        bool next = !apps[row - 1].muted;
        sessions.apply(apps[row - 1].key, -1.f, next ? 1 : 0);
        apps[row - 1].muted = next;
    }
}

// ---- window geometry and animation ----
static float openVisibility() {
    double now = vsync::nowMs();
    if (closing) {
        float p = (float)std::clamp((now - closingAt) / closeMs, 0.0, 1.0);
        return 1.f - p * p;
    }
    float p = (float)std::clamp((now - openedAt) / openMs, 0.0, 1.0);
    return 1.f - (1.f - p) * (1.f - p) * (1.f - p);
}
static void applyGeometry() {
    float visible = openVisibility();
    int width = px(360), height = (int)lroundf(heightShown);
    // The window slides in from the panel edge it hangs from.
    int slide = (int)lroundf((1.f - visible) * px(10)) * (anchoredTop ? -1 : 1);
    int y = (anchoredTop ? baseY : baseY - height) + slide;
    int alpha = (int)lroundf(std::clamp(visible, 0.f, 1.f) * 255.f);
    if (posX != shownX || y != shownY || height != shownH) {
        SetWindowPos(window, nullptr, posX, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
        shownX = posX;
        shownY = y;
        shownH = height;
    }
    if (alpha != shownAlpha) {
        SetLayeredWindowAttributes(window, 0, (BYTE)alpha, LWA_ALPHA);
        shownAlpha = alpha;
    }
}
// Eases every animated value toward its target; returns true while something is still moving.
static bool stepAnimations(float dt) {
    bool busy = false;
    auto approach = [&](float& value, float goal, float rate) {
        value += (goal - value) * (1.f - expf(-rate * dt));
        if (fabsf(value - goal) < .003f) value = goal;
        busy |= value != goal;
    };
    for (int i = 0; i < rowCount(); ++i) {
        auto key = rowKey(i);
        auto& a = anims[key];
        if (a.fresh) {
            a.fresh = false;
            a.appear = i == 0 ? 1.f : 0.f;
            a.level = rowLevel(i);
            a.mute = rowMuted(i) ? 1.f : 0.f;
        }
        // Rows come in one after another.
        bool turn = i <= 1 || anims[rowKey(i - 1)].appear > .35f;
        approach(a.appear, turn ? 1.f : 0.f, 12.f);
        approach(a.hover, hover == i ? 1.f : 0.f, 18.f);
        approach(a.active, (hover == i && hoverPart == PartSlider) || dragging == i ? 1.f : 0.f, 24.f);
        approach(a.mute, rowMuted(i) ? 1.f : 0.f, 16.f);
        if (dragging == i)
            a.level = rowLevel(i); // follows the mouse without lag
        else
            approach(a.level, rowLevel(i), 22.f);
        float peakGoal = rowPeak(i) * rowLevel(i);
        approach(a.peak, peakGoal, peakGoal > a.peak ? 45.f : 7.f);
    }
    approach(linkHover, hoverPart == PartSettings ? 1.f : 0.f, 18.f);
    float goalHeight = (float)px(mixer::windowHeight(loaded ? (int)apps.size() : 0, maxRows));
    approach(heightShown, goalHeight, 16.f);
    if (fabsf(heightShown - goalHeight) < .6f) heightShown = goalHeight;
    return busy || heightShown != goalHeight;
}
static void kick() {
    if (window) pump.enable(true);
}
static void startClose() {
    if (closing) return;
    closing = true;
    closingAt = vsync::nowMs();
    kick();
}
static void draw();
static void frame() {
    double now = vsync::nowMs();
    float dt = lastFrame ? (float)std::min((now - lastFrame) / 1000.0, .05) : .016f;
    lastFrame = now;
    bool busy = stepAnimations(dt);
    applyGeometry();
    draw(); // drawn right here so the frame lands on this vblank
    ValidateRect(window, nullptr);
    bool openRunning = closing || now - openedAt < openMs;
    if (closing && now - closingAt >= closeMs) {
        DestroyWindow(window);
        return;
    }
    if (!busy && !openRunning) {
        pump.enable(false);
        lastFrame = 0;
    }
}

// Re-reads devices and sessions; the row being dragged keeps the value under the mouse.
static void refresh() {
    std::wstring dragged = dragging > 0 && dragging <= (int)apps.size() ? apps[dragging - 1].key : L"";
    float draggedLevel = dragging >= 0 ? rowLevel(dragging) : 0;
    float level = 0;
    BOOL muted = FALSE;
    outputOk = output.read(level, muted);
    if (outputOk && dragging != 0) {
        outputLevel = level;
        outputMuted = muted;
    }
    std::vector<audio::AppVolume> next;
    sessions.snapshot(next);
    if (dragging > 0)
        for (auto& app : next)
            if (app.key == dragged) app.level = draggedLevel;
    apps = std::move(next);
    loaded = true;
    if (dragging > 0) { // rows may have shifted, or the dragged program may have disappeared
        int index = -1;
        for (int i = 0; i < (int)apps.size() && i < maxRows; ++i)
            if (apps[i].key == dragged) index = i + 1;
        dragging = index;
    }
    kick();
}
static std::wstring rowName(int row) {
    if (row == 0) return outputOk ? output.name : tr::get(tr::MixerNoDevice);
    auto& app = apps[row - 1];
    return app.system ? std::wstring(tr::get(tr::MixerSystem)) : app.name;
}
static void drawRow(ID2D1RenderTarget* rt, int row, int width, float s) {
    auto face = fontFace.c_str();
    auto line = rowRect(row, width);
    auto& a = anims[rowKey(row)];
    bool enabled = row > 0 || outputOk;
    float level = rowLevel(row), fade = a.appear;
    // Rows rise a few pixels into place while they fade in.
    rt->SetTransform(D2D1::Matrix3x2F::Translation(0, (1.f - a.appear) * 8 * s));
    auto fg = [&](float alpha) { return render::color(theme.fg, alpha * fade); };
    auto accent = [&](float alpha) { return render::color(theme.accent, alpha * fade); };
    if (enabled && a.hover > 0.f)
        render::fillRound(rt, D2D1::RectF(8 * s, line.top + 2 * s, width - 8 * s, line.bottom - 2 * s), 10 * s,
                          fg(.05f * a.hover));
    // Icon: the program's own, or the speaker glyph for the master volume and system sounds.
    auto icon = iconRect(row, width);
    auto box = render::rect(icon);
    ID2D1Bitmap* bitmap = row > 0 && !apps[row - 1].system ? iconFor(rt, apps[row - 1]) : nullptr;
    float dim = enabled ? 1.f - .6f * a.mute : .4f;
    if (bitmap) {
        float inset = 2 * s;
        rt->DrawBitmap(bitmap, D2D1::RectF(box.left + inset, box.top + inset, box.right - inset, box.bottom - inset),
                       dim * fade, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    } else {
        render::fillRound(rt, box, 9 * s, accent(.12f * dim));
        render::strokeRound(rt, box, 9 * s, fg(.10f), 1.f);
        glyphs::draw(rt, device.d2dFactory, glyphs::Kind::Sound, box, s, accent(dim));
    }
    if (a.mute > 0.f && enabled) { // slash drawn across the icon
        ID2D1SolidColorBrush* brush = nullptr;
        rt->CreateSolidColorBrush(fg(.85f * a.mute), &brush);
        if (brush) {
            auto cx = (box.left + box.right) / 2, cy = (box.top + box.bottom) / 2;
            float reach = 22 * s * a.mute; // the stroke grows from the top left corner
            glyphs::line(rt, device.d2dFactory, brush, D2D1::Point2F(cx - 11 * s, cy - 11 * s),
                         D2D1::Point2F(cx - 11 * s + reach, cy - 11 * s + reach), 2.f * s);
        }
        render::release(brush);
    }
    // Name above the slider.
    RECT name{px(16 + 36 + 14), line.top + px(8), width - px(16 + 46), line.top + px(30)};
    render::text(rt, device.write, rowName(row), name, face, 13.5f * s,
                 row == 0 ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_MEDIUM,
                 fg(enabled ? lerp(.95f, .55f, a.mute) : .5f));
    if (!enabled) {
        rt->SetTransform(D2D1::Matrix3x2F::Identity());
        return;
    }
    // Track, fill, level-meter sliver and thumb.
    auto track = trackRect(row, width);
    float radius = (track.bottom - track.top) / 2.f;
    int fillX = mixer::xAt(a.level, track.left, track.right);
    render::fillRound(rt, render::rect(track), radius, fg(.12f));
    if (fillX > track.left)
        render::fillRound(rt, D2D1::RectF((float)track.left, (float)track.top, (float)fillX, (float)track.bottom), radius,
                          mix(accent(1.f), fg(.30f), a.mute));
    if (row > 0 && a.peak > .004f) {
        int peakX = mixer::xAt(std::clamp(a.peak, 0.f, 1.f), track.left, track.right);
        float y = track.bottom + 5 * s;
        render::fillRound(rt, D2D1::RectF((float)track.left, y, (float)std::max<int>(peakX, track.left + 2), y + 2 * s), s,
                          accent(.55f * (1.f - a.mute)));
    }
    float thumb = (6.5f + 1.5f * a.active) * s;
    auto center = D2D1::Point2F((float)fillX, (track.top + track.bottom) / 2.f);
    if (a.active > 0.f) { // soft halo while the slider is hot
        float halo = thumb + 4.f * s * a.active;
        render::fillRound(rt, D2D1::RectF(center.x - halo, center.y - halo, center.x + halo, center.y + halo), halo,
                          accent(.18f * a.active * (1.f - a.mute)));
    }
    render::fillRound(rt, D2D1::RectF(center.x - thumb, center.y - thumb, center.x + thumb, center.y + thumb), thumb,
                      mix(fg(1.f), fg(.55f), a.mute));
    RECT percent{width - px(16 + 40), line.top + px(26), width - px(16), line.top + px(46)};
    render::text(rt, device.write, std::to_wstring(mixer::percent(level)), percent, L"Cascadia Mono", 11.5f * s,
                 DWRITE_FONT_WEIGHT_MEDIUM, fg(lerp(.7f, .4f, a.mute)), DWRITE_TEXT_ALIGNMENT_TRAILING);
    rt->SetTransform(D2D1::Matrix3x2F::Identity());
}
static void draw() {
    auto rt = target.begin(device, window);
    if (!rt) return;
    RECT r;
    GetClientRect(window, &r);
    float s = scale();
    rt->Clear(render::color(theme.bg));
    auto footer = footerRect(r.right);
    // Rows are clipped to the area above the footer while the window is still growing.
    rt->PushAxisAlignedClip(D2D1::RectF(0, 0, (float)r.right, (float)footer.top), D2D1_ANTIALIAS_MODE_ALIASED);
    drawRow(rt, 0, r.right, s);
    float dividerY = (float)rowTop(1) - 5 * s;
    render::fillRound(rt, D2D1::RectF(16 * s, dividerY, r.right - 16 * s, dividerY + 1.f), 0, render::color(theme.fg, .08f));
    if (loaded && apps.empty()) {
        RECT line{px(16), rowTop(1), r.right - px(16), rowTop(1) + px(56)};
        render::text(rt, device.write, tr::get(tr::MixerEmpty), line, fontFace.c_str(), 13.5f * s, DWRITE_FONT_WEIGHT_NORMAL,
                     render::color(theme.fg, .55f * std::clamp(openVisibility(), 0.f, 1.f)));
    }
    for (int i = 1; i < rowCount(); ++i) drawRow(rt, i, r.right, s);
    rt->PopAxisAlignedClip();
    render::fillRound(rt, D2D1::RectF(0, (float)footer.top, (float)r.right, footer.top + 1.f), 0, render::color(theme.fg, .08f));
    auto link = settingsRect(r.right);
    render::text(rt, device.write, tr::get(tr::MixerSettings), link, fontFace.c_str(), 12.f * s, DWRITE_FONT_WEIGHT_MEDIUM,
                 render::color(theme.accent, lerp(.8f, 1.f, linkHover)), DWRITE_TEXT_ALIGNMENT_CENTER);
    target.end();
}
static void place() {
    POINT cursor{};
    GetCursorPos(&cursor);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY), &mi);
    int width = px(360), margin = px(12);
    auto edge = ini(configPath.c_str(), L"appearance", L"panelPosition", L"top");
    bool leftPanel = !_wcsicmp(edge.c_str(), L"left"), rightPanel = !_wcsicmp(edge.c_str(), L"right");
    anchoredTop = !_wcsicmp(edge.c_str(), L"top");
    posX = mi.rcWork.right - width - margin;
    baseY = anchoredTop ? mi.rcWork.top + margin : mi.rcWork.bottom - margin;
    if (hasAnchor) { // centred under (or above) the panel button, kept on the screen
        POINT anchor{anchorX, anchorY};
        GetMonitorInfoW(MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST), &mi);
        posX = std::clamp(anchorX - width / 2, (int)mi.rcMonitor.left + margin, (int)mi.rcMonitor.right - width - margin);
        baseY = anchoredTop ? anchorY + px(6) : anchorY - px(6);
        // Beside a left/right panel the anchor is the bar's inner edge: open next to it, level with the screen bottom.
        if (leftPanel || rightPanel) {
            posX = leftPanel ? anchorX + px(6) : anchorX - width - px(6);
            posX = std::clamp(posX, (int)mi.rcMonitor.left + margin, (int)mi.rcMonitor.right - width - margin);
            baseY = mi.rcMonitor.bottom - margin;
        }
    }
}
static void mouseOver(int x, int y) {
    RECT r;
    GetClientRect(window, &r);
    int row, part;
    hitTest(x, y, r.right, row, part);
    if (dragging >= 0) {
        auto track = trackRect(dragging, r.right);
        setRowLevel(dragging, mixer::levelAt(x, track.left, track.right));
    }
    hover = row;
    hoverPart = part;
    if (!tracking) {
        TRACKMOUSEEVENT leave{sizeof(leave), TME_LEAVE, window, 0};
        tracking = TrackMouseEvent(&leave) != 0;
    }
    kick();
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
        case Populate:
            refresh();
            return 0;
        case IconReady:
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        case FrameMsg:
            pump.ack();
            if (IsWindow(w)) frame();
            return 0;
        case WM_TIMER:
            if (a == Tick) refresh();
            return 0;
        case WM_MOUSEMOVE:
            mouseOver(GET_X_LPARAM(b), GET_Y_LPARAM(b));
            return 0;
        case WM_MOUSELEAVE:
            tracking = false;
            if (dragging < 0) {
                hover = -1;
                hoverPart = PartNone;
                kick();
            }
            return 0;
        case WM_SETCURSOR:
            SetCursor(LoadCursorW(nullptr, hoverPart == PartNone ? IDC_ARROW : IDC_HAND));
            return TRUE;
        case WM_LBUTTONDOWN: {
            RECT r;
            GetClientRect(w, &r);
            int row, part;
            hitTest(GET_X_LPARAM(b), GET_Y_LPARAM(b), r.right, row, part);
            if (part == PartSlider && (row == 0 ? outputOk : true)) {
                dragging = row;
                SetCapture(w);
                mouseOver(GET_X_LPARAM(b), GET_Y_LPARAM(b));
            } else if (part == PartIcon && (row == 0 ? outputOk : true)) {
                toggleMute(row);
                kick();
            } else if (part == PartSettings) {
                run(w, L"ms-settings:sound");
                startClose();
            }
            return 0;
        }
        case WM_LBUTTONUP:
            if (dragging >= 0) {
                dragging = -1;
                ReleaseCapture();
                kick();
            }
            return 0;
        case WM_CAPTURECHANGED:
            dragging = -1;
            kick();
            return 0;
        case WM_MOUSEWHEEL: {
            POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            ScreenToClient(w, &p);
            RECT r;
            GetClientRect(w, &r);
            int row, part;
            hitTest(p.x, p.y, r.right, row, part);
            if (row >= 0 && (row > 0 || outputOk)) {
                setRowLevel(row, mixer::stepped(rowLevel(row), GET_WHEEL_DELTA_WPARAM(a) / WHEEL_DELTA));
                kick();
            }
            return 0;
        }
        case WM_ACTIVATE:
            if (LOWORD(a) == WA_INACTIVE) {
                if (activated && dragging < 0) startClose();
            } else
                activated = true;
            return 0;
        case WM_MOUSEACTIVATE: return MA_ACTIVATE;
        case WM_KEYDOWN:
            if (a == VK_ESCAPE) startClose();
            return 0;
        case WM_CLOSE: startClose(); return 0;
        case WM_DESTROY:
            KillTimer(w, Tick);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(w, message, a, b);
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t path[32768];
    GetModuleFileNameW(nullptr, path, 32768);
    configPath = path;
    configPath.resize(configPath.find_last_of(L"\\/"));
    configPath += L"\\aetherui.ini";
    int argc = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (args) {
        for (int i = 1; i < argc; ++i)
            if (!wcscmp(args[i], L"--config") && i + 1 < argc)
                configPath = args[++i];
            else if (!wcscmp(args[i], L"--anchor") && i + 2 < argc) {
                anchorX = _wtoi(args[++i]);
                anchorY = _wtoi(args[++i]);
                hasAnchor = true;
            }
        LocalFree(args);
    }
    fontFace = ini(configPath.c_str(), L"appearance", L"font", L"Segoe UI");
    tr::setLanguage(ini(configPath.c_str(), L"ui", L"language", L"auto"));
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"AetherUI.Mixer";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED, wc.lpszClassName, tr::get(tr::MixerTitle),
                             WS_POPUP, 0, 0, 100, 100, nullptr, nullptr, instance, nullptr);
    if (!window) {
        if (SUCCEEDED(com)) CoUninitialize();
        return 1;
    }
    dpi = GetDpiForWindow(window);
    theme.init(configPath.c_str(), dpi);
    DWORD corner = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(window, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof(corner));
    COLORREF border = RGB((GetRValue(theme.bg) * 4 + GetRValue(theme.fg)) / 5, (GetGValue(theme.bg) * 4 + GetGValue(theme.fg)) / 5,
                          (GetBValue(theme.bg) * 4 + GetBValue(theme.fg)) / 5);
    DwmSetWindowAttribute(window, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof(border));
    // Show the frame first (just the master row); sessions and icons are filled in a moment later.
    heightShown = (float)px(mixer::windowHeight(0, maxRows));
    place();
    openedAt = vsync::nowMs();
    applyGeometry();
    ShowWindow(window, SW_SHOWNA);
    SetForegroundWindow(window);
    PostMessageW(window, Populate, 0, 0);
    SetTimer(window, Tick, 100, nullptr);
    pump.start(window, FrameMsg);
    kick();
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    pump.stop();
    while (iconJobs.load() > 0) Sleep(5); // pool jobs post to the window
    for (auto& entry : icons) render::release(entry.second.bitmap);
    render::release(target.target);
    device.reset();
    theme.free();
    if (SUCCEEDED(com)) CoUninitialize();
    return 0;
}
