// Volume mixer flyout: master volume plus one slider per program, drawn with Direct2D like the launcher.
// The window appears at once and is filled afterwards (sessions, icons), and every change eases in:
// open/close fade and slide, row hover, slider thumb, level and peak meter, mute, list height.
#include "audio.hpp"
#include "mic_worker.hpp"
#include "paths.hpp"
#include "glyphs.hpp"
#include "strings.hpp"
#include "vsync.hpp"
#include "ui_slider.hpp"
#include "ui_menu.hpp"
#include "ui_icons.hpp"
#include "accessibility_provider.hpp"
#include "flyout_frame.hpp"
#include <shobjidl.h>
#include <atomic>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
static HWND window;
static ui::Style style;
static render::Device device;
static render::HwndTarget target;
static glass::Flyout flyout; // [appearance] glass=1 (experimental): translucent card over a blurred backdrop
static audio::Endpoint output;
static audio::Sessions sessions;
static std::wstring configPath;
static int dpi = 96, hover = -1, hoverPart = 0, dragging = -1;
static bool activated = false, outputOk = false, tracking = false, hasAnchor = false, loaded = false, closing = false;
static int anchorX = 0, anchorY = 0;
static float outputLevel = 0;
static BOOL outputMuted = FALSE;
static std::vector<audio::AppVolume> apps;
static int deviceCount = 0; // active outputs; the master row offers a device list when there is more than one
static int focusRow = -1;
// Keyboard focus ring (design system, section 7): shown only after a key moved the selection, gone with the mouse.
static bool keyed = false;
constexpr int iconSize = 64;
enum Part { PartNone, PartIcon, PartSlider, PartSettings, PartSoundLink };
constexpr UINT Populate = WM_APP + 1, IconReady = WM_APP + 2, FrameMsg = WM_APP + 3, MicMsg = WM_APP + 4;
// ---- "Input" section: the default microphone, read and changed by a worker thread (mic_worker.hpp) ----
// The section's row comes after the program rows (row index rowCount()). The window keeps its own level and mute, moved at
// once by the slider, the wheel and the icon, and takes the worker's reading only when no newer request is pending.
static mic::Worker micWorker;
static mic::State micState;
static bool micLoaded = false;
static mic::Switch micSwitch = mic::Switch::Idle;
static const std::wstring micKey = L"\x1mic";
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
static render::BitmapOwner bitmapOwner;
// The icon straight from the program's own resources: unlike the shell's thumbnail cache it never answers with the blank-document icon
// while the cache is still being filled (seen as a white sheet for a browser's row).
static bool loadResourceIcon(const std::wstring& path, std::vector<uint8_t>& out) {
    HICON icon = nullptr;
    if (PrivateExtractIconsW(path.c_str(), 0, iconSize, iconSize, &icon, nullptr, 1, 0) != 1 || !icon) return false;
    BITMAPINFO header{};
    header.bmiHeader = {sizeof(BITMAPINFOHEADER), iconSize, -iconSize, 1, 32, BI_RGB};
    void* bits = nullptr;
    auto dc = CreateCompatibleDC(nullptr);
    HBITMAP section = CreateDIBSection(dc, &header, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool ok = section && bits;
    if (ok) {
        auto old = SelectObject(dc, section);
        memset(bits, 0, (size_t)iconSize * iconSize * 4);
        ok = DrawIconEx(dc, 0, 0, icon, iconSize, iconSize, 0, nullptr, DI_NORMAL) != 0;
        if (ok) out.assign((uint8_t*)bits, (uint8_t*)bits + (size_t)iconSize * iconSize * 4);
        SelectObject(dc, old);
    }
    if (section) DeleteObject(section);
    DeleteDC(dc);
    DestroyIcon(icon);
    if (!ok) return false;
    bool anyAlpha = false;
    for (size_t i = 3; i < out.size(); i += 4) anyAlpha |= out[i] != 0;
    return anyAlpha; // an old icon without alpha channel: the shell path below renders it properly
}
static bool loadIconPixels(const std::wstring& path, std::vector<uint8_t>& out) {
    if (loadResourceIcon(path, out)) return true;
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
    if (!bitmapOwner.is(rt)) {
        for (auto& entry : icons) render::release(entry.second.bitmap);
        bitmapOwner.take(rt);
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
    float hover = 0, appear = 0, level = 0, peak = 0, mute = 0;
    ui::SliderState slider;
    bool fresh = true;
};
static std::map<std::wstring, RowAnim> anims; // by program key, "" is the master volume
static float linkHover = 0, soundLinkHover = 0, heightShown = 0;
static ui::Press press; // held element: pressKey(row, PartIcon) = the mute icon, pressKey(row, PartNone) = the device name, SettingsKey = the link
static int pressKey(int row, int part) { return row * 8 + part; }
constexpr int SettingsKey = 1000, SoundLinkKey = 1001;
static double openedAt = 0, closingAt = 0, lastFrame = 0;
static flyouts::Placement placement; // under the panel button, or beside a left/right panel (flyout_frame.hpp)
static flyouts::Shown frameShown;
using motion::lerp;
static float scale() {
    return style.s;
}
static int px(int n) {
    return MulDiv(n, dpi, 96);
}
static HMONITOR flyMonitor = nullptr; // the monitor the window stands on (the anchor's, else the one under the pointer)
// How many program rows fit under the work area of the monitor (at least 3, at most 12); the rest is "N more" in the footer.
static int maxShown() {
    MONITORINFO mi{sizeof(mi)};
    if (!flyMonitor || !GetMonitorInfoW(flyMonitor, &mi)) return 8;
    int work = MulDiv((int)(mi.rcWork.bottom - mi.rcWork.top), 96, std::max(1, (int)dpi)) - 36;
    int fixed = mixer::windowHeight(1, 8) - 56 + mic::sectionHeight(false); // everything but the program rows
    return std::clamp((work - fixed) / 56, 3, 12);
}
static int shownApps() {
    return std::min<int>((int)apps.size(), maxShown());
}
static int hiddenApps() { return std::max(0, (int)apps.size() - maxShown()); }
static int rowCount() {
    return 1 + shownApps();
}
// Row 0 is the master volume, rows 1.. are programs, and the last row (micRow) is the microphone in the "Input" section.
static int micRow() { return rowCount(); }
static int allRows() { return rowCount() + 1; }
static bool isMic(int row) { return row == micRow(); }
static int clientHeight();
static bool micNotice() { return micSwitch == mic::Switch::Failed; }
// The section stands on the footer, so it follows the window while the program list grows or shrinks.
static int sectionTop() { return clientHeight() - px(40) - px(mic::sectionHeight(micNotice())); }
static int goalHeight() { return px(mixer::windowHeight(loaded ? (int)apps.size() : 0, maxShown()) + mic::sectionHeight(micNotice())); }
static int rowTop(int row) {
    if (isMic(row)) return sectionTop() + px(mic::SectionCaption);
    return px(52) + px(12) + (row == 0 ? 0 : px(56) + px(9) + (row - 1) * px(56)); // below the 52 dp header band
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
// With more programs than rows the footer says so and opens Windows' own volume mixer, which lists them all.
static std::wstring footerText() {
    return L"+" + std::to_wstring(hiddenApps()) + tr::pick(L" more — Windows mixer", L" ещё — микшер Windows");
}
static RECT settingsRect(int width) {
    auto f = footerRect(width);
    int half = px(110);
    return RECT{width / 2 - half, f.top, width / 2 + half, f.bottom};
}
static bool inside(const RECT& r, int x, int y) {
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}
// The notice under the microphone after a refused switch: what happened, and a link to Windows' own sound settings.
static RECT noticeRect(int width) {
    int top = rowTop(micRow()) + px(56);
    return RECT{px(16 + 36 + 14), top, width - px(16), top + px(mic::Notice)};
}
static RECT soundLinkRect(int width) {
    auto n = noticeRect(width);
    return RECT{n.left - px(4), n.top + px(20), n.right, n.top + px(40)};
}
static void hitTest(int x, int y, int width, int& row, int& part) {
    row = -1;
    part = PartNone;
    if (inside(settingsRect(width), x, y)) {
        part = PartSettings;
        return;
    }
    if (micNotice() && inside(soundLinkRect(width), x, y)) {
        part = PartSoundLink;
        return;
    }
    for (int k = 0; k < allRows(); ++k) {
        int i = k == 0 ? micRow() : k - 1; // the microphone first: a program row still sliding away may lie under it
        if (!isMic(i) && rowRect(i, width).bottom > sectionTop()) continue;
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
    if (isMic(row)) return micKey;
    return row == 0 ? std::wstring() : apps[row - 1].key;
}
static float rowLevel(int row) {
    if (isMic(row)) return micState.level;
    return row == 0 ? outputLevel : apps[row - 1].level;
}
static bool rowMuted(int row) {
    if (isMic(row)) return micState.muted;
    return row == 0 ? outputMuted != FALSE : apps[row - 1].muted;
}
static float rowPeak(int row) {
    if (isMic(row)) return micState.peak;
    return row == 0 ? 0.f : apps[row - 1].peak;
}
static bool rowEnabled(int row) {
    if (isMic(row)) return micLoaded && micState.known;
    return row > 0 || outputOk;
}
static void setRowLevel(int row, float level) {
    level = std::clamp(level, 0.f, 1.f);
    if (isMic(row)) { // the worker applies it; a muted microphone stays muted (the mute is a deliberate choice)
        micState.level = level;
        micWorker.setLevel(level);
    } else if (row == 0) {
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
    if (isMic(row)) {
        micState.muted = !micState.muted;
        micWorker.setMute(micState.muted);
    } else if (row == 0) {
        if (output.setMute(!outputMuted)) outputMuted = !outputMuted;
    } else {
        bool next = !apps[row - 1].muted;
        sessions.apply(apps[row - 1].key, -1.f, next ? 1 : 0);
        apps[row - 1].muted = next;
    }
}

// ---- window geometry and animation ----
static float openVisibility() { return ui::popupVisible(openedAt, closingAt, closing, vsync::nowMs()); }
static void applyGeometry() {
    float visible = openVisibility();
    int height = (int)lroundf(heightShown);
    int goal = goalHeight();
    frameShown.apply(window, flyouts::frame(placement, visible, px(360), height, std::max(goal, height), dpi), visible, !flyout.on);
}
// Eases every animated value toward its target; returns true while something is still moving.
static bool stepAnimations(float dt) {
    bool busy = false;
    auto approach = [&](float& value, float goal, float rate) {
        value = ui::reducedMotion() ? goal : value + (goal - value) * (1.f - expf(-rate * dt));
        if (fabsf(value - goal) < .003f) value = goal;
        busy |= value != goal;
    };
    for (int i = 0; i < allRows(); ++i) {
        auto key = rowKey(i);
        auto& a = anims[key];
        if (a.fresh) {
            a.fresh = false;
            a.appear = i == 0 || isMic(i) ? 1.f : 0.f; // the master and the microphone are there from the start
            a.level = rowLevel(i);
            a.mute = rowMuted(i) ? 1.f : 0.f;
        }
        // Rows come in one after another. Transitions use the kit's shared curve and speeds (ui::approach + ui::ease
        // when drawn); level and peak below track live values and keep their smoothing.
        bool turn = i <= 1 || isMic(i) || anims[rowKey(i - 1)].appear > .35f;
        busy |= ui::approach(a.appear, turn ? 1.f : 0.f, dt, ui::time::Open);
        busy |= ui::approach(a.hover, hover == i ? 1.f : 0.f, dt, ui::time::Hover);
        busy |= a.slider.animate(dt, hover == i && hoverPart == PartSlider, dragging == i);
        busy |= ui::approach(a.mute, rowMuted(i) ? 1.f : 0.f, dt, ui::time::Fast);
        if (dragging == i)
            a.level = rowLevel(i); // follows the mouse without lag
        else
            approach(a.level, rowLevel(i), 22.f);
        if (isMic(i)) // the microphone's own input level (mic_model.hpp), not scaled by the slider
            a.peak = mic::meterStep(a.peak, rowMuted(i) ? 0.f : rowPeak(i), dt), busy |= a.peak != (rowMuted(i) ? 0.f : std::clamp(rowPeak(i), 0.f, 1.f));
        else {
            float peakGoal = rowPeak(i) * rowLevel(i);
            approach(a.peak, peakGoal, peakGoal > a.peak ? 45.f : 7.f);
        }
    }
    busy |= ui::approach(linkHover, hoverPart == PartSettings ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= ui::approach(soundLinkHover, hoverPart == PartSoundLink ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= press.step(dt, ui::reducedMotion());
    float goal = (float)goalHeight();
    approach(heightShown, goal, 16.f);
    if (fabsf(heightShown - goal) < .6f) heightShown = goal;
    return busy || heightShown != goal;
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
static bool draw();
static void frame() {
    double now = vsync::nowMs();
    float dt = lastFrame ? (float)std::min((now - lastFrame) / 1000.0, .05) : .016f;
    lastFrame = now;
    bool busy = stepAnimations(dt);
    applyGeometry();
    if (draw()) ValidateRect(window, nullptr); // drawn right here so the frame lands on this vblank
    else InvalidateRect(window, nullptr, FALSE); // no Direct2D: WM_PAINT draws with GDI
    bool openRunning = ui::popupMoving(openedAt, closingAt, closing, now);
    if (ui::popupGone(openedAt, closingAt, closing, now)) {
        DestroyWindow(window);
        return;
    }
    if (!busy && !openRunning) {
        pump.enable(false);
        lastFrame = 0;
    }
}

static void accessibilitySync();
// The sound service is asked on a thread of its own (a service that hangs or restarts must not freeze the window): it reads the
// output and the sessions every 100 ms and leaves the latest reading here; the window takes it when ReadMsg arrives.
struct Reading {
    bool ready = false, outputOk = false;
    float level = 0;
    BOOL muted = FALSE;
    std::wstring name;
    std::vector<audio::AppVolume> apps;
};
struct Reader {
    std::mutex lock;
    Reading latest;
    std::atomic<bool> stop{false}, posted{false};
};
static Reader* reader = new Reader; // never freed: the thread may still be inside the service when the process ends
constexpr UINT ReadMsg = WM_APP + 5;
static void readerThread(HWND target) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    {
        audio::Endpoint endpoint;
        audio::Sessions sessionList;
        while (!reader->stop) {
            Reading now;
            now.outputOk = endpoint.read(now.level, now.muted);
            now.name = endpoint.name;
            sessionList.snapshot(now.apps);
            now.ready = true;
            {
                std::lock_guard<std::mutex> guard(reader->lock);
                reader->latest = std::move(now);
            }
            if (!reader->posted.exchange(true) && !PostMessageW(target, ReadMsg, 0, 0)) break;
            Sleep(100);
        }
    }
    CoUninitialize();
}
static std::wstring outputName;
// Takes the latest reading; the row being dragged keeps the value under the mouse.
static void refresh() {
    bool draggingMic = isMic(dragging); // its index moves with the number of program rows
    std::wstring dragged = !draggingMic && dragging > 0 && dragging <= (int)apps.size() ? apps[dragging - 1].key : L"";
    float draggedLevel = dragging >= 0 ? rowLevel(dragging) : 0;
    float level = 0;
    BOOL muted = FALSE;
    Reading reading;
    {
        std::lock_guard<std::mutex> guard(reader->lock);
        reading = reader->latest;
    }
    if (!reading.ready) return;
    outputOk = reading.outputOk;
    level = reading.level;
    muted = reading.muted;
    outputName = reading.name;
    if (outputOk && dragging != 0) {
        outputLevel = level;
        outputMuted = muted;
    }
    std::vector<audio::AppVolume> next = std::move(reading.apps);
    if (dragging > 0 && !draggingMic)
        for (auto& app : next)
            if (app.key == dragged) app.level = draggedLevel;
    apps = std::move(next);
    loaded = true;
    if (draggingMic)
        dragging = micRow();
    else if (dragging > 0) { // rows may have shifted, or the dragged program may have disappeared
        int index = -1;
        for (int i = 0; i < (int)apps.size() && i < maxShown(); ++i)
            if (apps[i].key == dragged) index = i + 1;
        dragging = index;
    }
    accessibilitySync();
    kick();
}
static std::wstring rowName(int row) {
    if (isMic(row)) return !micLoaded ? L"" : micState.known ? micState.name : tr::pick(L"No microphone found", L"Микрофон не найден");
    if (row == 0) return outputOk ? outputName : std::wstring(tr::get(tr::MixerNoDevice));
    auto& app = apps[row - 1];
    return app.system ? std::wstring(tr::get(tr::MixerSystem)) : app.name;
}
static void drawRow(ID2D1RenderTarget* rt, int row, int width, float s) {
    auto line = rowRect(row, width);
    auto& a = anims[rowKey(row)];
    bool enabled = rowEnabled(row);
    float level = rowLevel(row), fade = ui::ease(a.appear);
    ui::Canvas canvas{rt, device.write, style};
    // Rows rise a few pixels into place while they fade in.
    ui::FadeLayers fading(rt); // a layer only while the row is still fading in
    fading.row(fade, 0, (1.f - fade) * 8 * s);
    ui::State rowState;
    rowState.hot = a.hover;
    rowState.disabled = !enabled;
    rowState.pressed = press.of(pressKey(row, PartNone));
    ui::row(canvas, D2D1::RectF(ui::space::Small * s, line.top + 2 * s,
                               width - ui::space::Small * s, line.bottom - 2 * s),
            L"", L"", nullptr, false, rowState);
    // Icon: the program's own, or the speaker glyph for the master volume and system sounds.
    auto icon = iconRect(row, width);
    auto box = ui::pressedBox(render::rect(icon), press.of(pressKey(row, PartIcon)), s);
    ui::pressShade(canvas, box, ui::radius::Button, press.of(pressKey(row, PartIcon)));
    ID2D1Bitmap* bitmap = row > 0 && !isMic(row) && !apps[row - 1].system ? iconFor(rt, apps[row - 1]) : nullptr;
    float dim = enabled ? 1.f - (1.f - ui::alpha::Hint) * a.mute : ui::alpha::TextDim;
    if (isMic(row)) { // the microphone glyph in the same accent tile as the speaker of the master row
        canvas.fill(box, ui::radius::Button, canvas.accent(ui::alpha::Selection * dim));
        canvas.stroke(box, ui::radius::Button, canvas.fg(ui::alpha::Border));
        ui::icons::draw(canvas, ui::icons::Microphone, box, canvas.accent(dim), L"", 18.f);
    } else if (bitmap) {
        float inset = 2 * s;
        rt->DrawBitmap(bitmap, D2D1::RectF(box.left + inset, box.top + inset, box.right - inset, box.bottom - inset),
                       dim, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    } else {
        canvas.fill(box, ui::radius::Button, canvas.accent(ui::alpha::Selection * dim));
        canvas.stroke(box, ui::radius::Button, canvas.fg(ui::alpha::Border));
        glyphs::draw(rt, device.d2dFactory, glyphs::Kind::Sound, box, s, canvas.accent(dim));
    }
    if (a.mute > 0.f && enabled) { // slash drawn across the icon
        ID2D1SolidColorBrush* brush = nullptr;
        rt->CreateSolidColorBrush(canvas.fg(a.mute), &brush);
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
    auto nameInk = canvas.fg(enabled ? lerp(1.f, ui::alpha::TextDim, a.mute) : ui::alpha::TextDim);
    auto nameWeight = row == 0 || isMic(row) ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_MEDIUM;
    canvas.text(rowName(row), name, ui::font::Text, nameWeight, nameInk);
    bool choice = row == 0 ? deviceCount > 1 : isMic(row) && enabled && mic::menuWanted(micState.devices);
    if (choice) { // more than one device: a chevron after the name says the name opens a list
        float after = name.left + std::min((float)(name.right - name.left) - 16 * s,
                                           ui::measure(device.write, rowName(row), style.face, ui::font::Text * s) * 1.05f + 8 * s); // measured regular, drawn semibold
        float cy = (name.top + name.bottom) / 2.f;
        ui::icons::draw(canvas, ui::icons::ChevronDown, D2D1::RectF(after, cy - 6 * s, after + 12 * s, cy + 6 * s), nameInk, L"▾", 11.f);
    }
    if (!enabled) return;
    // Track, fill, level-meter sliver and thumb.
    auto track = trackRect(row, width);
    a.slider.muted = a.mute;
    a.slider.disabled = !enabled;
    ui::slider(canvas, render::rect(track), a.level, a.slider);
    if (row > 0 && a.peak > .004f) {
        int peakX = mixer::xAt(std::clamp(a.peak, 0.f, 1.f), track.left, track.right);
        float y = track.bottom + 5 * s;
        canvas.fill(D2D1::RectF((float)track.left, y, (float)std::max<int>(peakX, track.left + 2), y + 2 * s),
                    ui::space::Tiny / 4, canvas.accent(ui::alpha::CheckBorderHot * (1.f - a.mute)));
    }
    RECT percent{width - px(16 + 40), line.top + px(26), width - px(16), line.top + px(46)};
    canvas.text(std::to_wstring(mixer::percent(level)) + L"%", percent, ui::font::Caption,
                DWRITE_FONT_WEIGHT_MEDIUM, canvas.fg(ui::alpha::TextDim), DWRITE_TEXT_ALIGNMENT_TRAILING);
}
static bool draw() {
    ID2D1RenderTarget* rt = flyout.on ? (ID2D1RenderTarget*)flyout.begin(device, window, std::clamp(openVisibility(), 0.f, 1.f), style.bg, style.s) : target.begin(device, window);
    if (!rt) return false;
    RECT r;
    GetClientRect(window, &r);
    float s = scale();
    ui::Canvas canvas{rt, device.write, style};
    if (!flyout.on) rt->Clear(render::color(style.bg));
    if (!flyout.on) ui::card(canvas, render::rect(r));
    auto footer = footerRect(r.right);
    // Rows are clipped to the area above the "Input" section while the window is still growing.
    int inputTop = sectionTop();
    RECT title{px(16), 0, r.right - px(16), px(52)}; // the same header band as the network and power windows
    canvas.text(tr::pick(L"Sound", L"Звук"), title, ui::font::Heading, DWRITE_FONT_WEIGHT_SEMI_BOLD, canvas.fg());
    ui::divider(canvas, 0, (float)r.right, (float)px(52));
    rt->PushAxisAlignedClip(D2D1::RectF(0, (float)px(52), (float)r.right, (float)std::max(px(52), inputTop)), D2D1_ANTIALIAS_MODE_ALIASED);
    drawRow(rt, 0, r.right, s);
    float dividerY = (float)rowTop(1) - 5 * s;
    ui::divider(canvas, ui::space::Large * s, r.right - ui::space::Large * s, dividerY);
    if (loaded && apps.empty()) {
        RECT line{px(16), rowTop(1), r.right - px(16), rowTop(1) + px(64)};
        ui::icons::emptyState(canvas, line, 0xE767, tr::get(tr::MixerEmpty), std::clamp(openVisibility(), 0.f, 1.f));
    }
    for (int i = 1; i < rowCount(); ++i) drawRow(rt, i, r.right, s);
    rt->PopAxisAlignedClip();
    // "Input": a caption, the microphone row and, after a refused switch, what happened and where to do it instead.
    rt->PushAxisAlignedClip(D2D1::RectF(0, (float)px(52), (float)r.right, (float)footer.top), D2D1_ANTIALIAS_MODE_ALIASED);
    ui::divider(canvas, ui::space::Large * s, r.right - ui::space::Large * s, (float)inputTop);
    RECT caption{px(16), inputTop + px(8), r.right - px(16), inputTop + px(mic::SectionCaption)};
    canvas.text(tr::pick(L"Input", L"Вход"), caption, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, canvas.fg(ui::alpha::TextDim));
    drawRow(rt, micRow(), r.right, s);
    if (micNotice()) {
        auto notice = noticeRect(r.right);
        RECT what{notice.left, notice.top, notice.right, notice.top + px(20)};
        canvas.text(tr::pick(L"Could not switch the microphone.", L"Не удалось сменить устройство."), what, ui::font::Caption,
                    DWRITE_FONT_WEIGHT_MEDIUM, render::color(style.danger));
        auto link = soundLinkRect(r.right);
        float held = press.of(SoundLinkKey);
        ui::pressShade(canvas, ui::pressedBox(render::rect(link), held, s), ui::radius::Base, held);
        RECT label{link.left + px(4), link.top, link.right, link.bottom};
        canvas.text(tr::pick(L"Open Windows sound settings", L"Открыть настройки звука Windows"), label, ui::font::Caption,
                    DWRITE_FONT_WEIGHT_MEDIUM, canvas.accent(lerp(ui::alpha::TextDim, 1.f, soundLinkHover)));
    }
    if (keyed && focusRow >= 0 && focusRow < allRows()) {
        auto line = rowRect(focusRow, r.right);
        ui::focusRing(canvas, D2D1::RectF(ui::space::Small * s, line.top + 2 * s, r.right - ui::space::Small * s, line.bottom - 2 * s), ui::radius::Row);
    }
    rt->PopAxisAlignedClip();
    ui::divider(canvas, 0, (float)r.right, (float)footer.top);
    auto link = settingsRect(r.right);
    float linkHeld = press.of(SettingsKey);
    ui::pressShade(canvas, ui::pressedBox(render::rect(link), linkHeld, s), ui::radius::Base, linkHeld);
    canvas.text(hiddenApps() ? footerText() : std::wstring(tr::get(tr::MixerSettings)), link, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM,
                canvas.accent(lerp(ui::alpha::TextDim, 1.f, linkHover)), DWRITE_TEXT_ALIGNMENT_CENTER);
    if (flyout.on) flyout.end();
    else target.end();
    return true;
}
static void place() { placement = flyouts::placeNow(configPath.c_str(), hasAnchor, POINT{anchorX, anchorY}, px(360), dpi); }
static void mouseOver(int x, int y) {
    RECT r;
    GetClientRect(window, &r);
    int row, part;
    hitTest(x, y, r.right, row, part);
    if (dragging >= 0) {
        auto track = trackRect(dragging, r.right);
        setRowLevel(dragging, mixer::levelAt(x, track.left, track.right));
    }
    if (row != hover) keyed = false;
    hover = row;
    hoverPart = part;
    if (!tracking) {
        TRACKMOUSEEVENT leave{sizeof(leave), TME_LEAVE, window, 0};
        tracking = TrackMouseEvent(&leave) != 0;
    }
    kick();
}
// ---- Output device ----------------------------------------------------------------------------------------------------

static RECT deviceNameRect(int width, int row = 0) {
    auto line = rowRect(row, width);
    return RECT{px(16 + 36 + 14), line.top + px(6), width - px(16 + 46), line.top + px(32)};
}
static bool menuOpen = false;
static void deviceMenu() {
    auto devices = audio::outputs();
    deviceCount = (int)devices.size();
    if (devices.size() < 2) return;
    std::vector<ui::MenuItem> items;
    for (size_t k = 0; k < devices.size() && k < 32; ++k) {
        ui::MenuItem entry;
        entry.id = (int)k + 1;
        entry.label = devices[k].name;
        entry.detail = devices[k].current ? L"✓" : L"";
        items.push_back(entry);
    }
    RECT client{};
    GetClientRect(window, &client);
    auto name = deviceNameRect(client.right);
    ui::MenuPlacement where;
    where.at = POINT{name.left, name.bottom};
    ClientToScreen(window, &where.at);
    menuOpen = true;
    int id = ui::popup(device, style, window, items, where);
    menuOpen = false;
    SetForegroundWindow(window);
    if (id > 0 && id <= (int)devices.size() && !devices[id - 1].current && audio::setDefaultOutput(devices[id - 1].id)) {
        anims.clear(); // a new device: sessions and levels are read again from scratch
        refresh();
    }
}
// ---- Microphone -------------------------------------------------------------------------------------------------------
// The list comes from the worker's last reading; the switch itself runs on the worker, its answer arrives as MicMsg.
static void micMenu() {
    auto devices = micState.devices;
    if (!micLoaded || !mic::menuWanted(devices)) return;
    std::vector<ui::MenuItem> items;
    for (size_t k = 0; k < devices.size() && k < 32; ++k) {
        ui::MenuItem entry;
        entry.id = (int)k + 1;
        entry.label = devices[k].name;
        entry.detail = devices[k].current ? L"✓" : L"";
        items.push_back(entry);
    }
    RECT client{};
    GetClientRect(window, &client);
    auto line = rowRect(micRow(), client.right);
    ui::MenuPlacement where;
    where.at = POINT{px(16 + 36 + 14), line.top + px(32)};
    ClientToScreen(window, &where.at);
    menuOpen = true;
    int id = ui::popup(device, style, window, items, where);
    menuOpen = false;
    SetForegroundWindow(window);
    auto target = mic::switchTarget(devices, id - 1);
    if (target.empty()) return;
    micSwitch = mic::Switch::Pending;
    micWorker.select(target);
    kick();
}
static void takeMic(unsigned applied, LPARAM event) {
    auto next = micWorker.read();
    bool keep = micLoaded && !mic::takeReading(applied, micWorker.requests(), isMic(dragging)); // a newer request is on its way
    if (keep) {
        next.level = micState.level;
        next.muted = micState.muted;
    }
    if (event == mic::SwitchDone || event == mic::SwitchFailed) {
        micSwitch = mic::afterSwitch(event == mic::SwitchDone);
        if (event == mic::SwitchDone) anims.erase(micKey); // another device: its level eases in from its own value
    }
    micState = std::move(next);
    micLoaded = true;
    accessibilitySync();
    kick();
}
// ---- Keyboard and accessibility -----------------------------------------------------------------------------------
// The row with the keyboard focus is shown like the hovered one; the arrows move it, change the level and mute.
static a11y::Bridge accessible;
static std::vector<std::wstring> accessNames, accessValues;
static std::vector<a11y::Item> accessItems;
static void accessibilitySync() {
    RECT client{};
    GetClientRect(window, &client);
    accessNames.clear();
    accessValues.clear();
    accessItems.clear();
    for (int row = 0; row < allRows(); ++row) {
        accessNames.push_back(isMic(row) ? tr::pick(L"Microphone: ", L"Микрофон: ") + rowName(row) : rowName(row));
        accessValues.push_back(std::to_wstring(mixer::percent(rowLevel(row))) + L"%" +
                               (!rowMuted(row) ? L"" : isMic(row) ? tr::pick(L", off", L", выключен") : tr::pick(L", muted", L", без звука")));
    }
    for (int row = 0; row < allRows(); ++row) {
        bool enabled = rowEnabled(row);
        LONG state = enabled ? STATE_SYSTEM_FOCUSABLE : STATE_SYSTEM_UNAVAILABLE;
        if (row == focusRow) state |= STATE_SYSTEM_FOCUSED;
        accessItems.push_back({row + 1, ROLE_SYSTEM_SLIDER, state, enabled ? (UINT)(a11y::Focus | a11y::Activate | a11y::SetValue) : 0u,
                               rowRect(row, client.right), accessNames[row].c_str(), accessValues[row].c_str(),
                               tr::pick(L"Arrow keys change the volume, M mutes", L"Стрелки меняют громкость, M выключает звук"),
                               tr::pick(L"Mute or unmute", L"Выключить или включить звук"), L""});
    }
    a11y::View view;
    view.active = TRUE;
    view.focus = focusRow >= 0 ? focusRow + 1 : 0;
    view.role = ROLE_SYSTEM_DIALOG;
    view.name = tr::get(tr::MixerTitle);
    view.items = accessItems.data();
    view.count = (UINT)accessItems.size();
    accessible.update(view);
}
static void focusOn(int row) {
    focusRow = std::clamp(row, 0, allRows() - 1);
    hover = focusRow;
    keyed = true;
    hoverPart = PartSlider;
    accessibilitySync();
    kick();
}
static bool keyboard(WPARAM key) {
    int count = allRows();
    bool shift = GetKeyState(VK_SHIFT) < 0;
    if (key == VK_DOWN || (key == VK_TAB && !shift)) focusOn(focusRow < 0 ? 0 : (focusRow + 1) % count);
    else if (key == VK_UP || (key == VK_TAB && shift)) focusOn(focusRow < 0 ? count - 1 : (focusRow + count - 1) % count);
    else if (focusRow < 0 || focusRow >= count || !rowEnabled(focusRow)) return false;
    else if (key == VK_LEFT || key == VK_RIGHT) setRowLevel(focusRow, mixer::stepped(rowLevel(focusRow), key == VK_RIGHT ? 1 : -1, shift ? 10 : 2));
    else if (key == VK_PRIOR || key == VK_NEXT) setRowLevel(focusRow, mixer::stepped(rowLevel(focusRow), key == VK_PRIOR ? 1 : -1, 10));
    else if (key == VK_HOME || key == VK_END) setRowLevel(focusRow, key == VK_END ? 1.f : 0.f);
    else if (key == 'M' || key == VK_SPACE) toggleMute(focusRow);
    else if (key == VK_RETURN && focusRow == 0) deviceMenu();
    else if (key == VK_RETURN && isMic(focusRow)) micMenu();
    else return false;
    accessibilitySync();
    kick();
    return true;
}
// ---- GDI fallback (no Direct2D): names, levels and bars, no animation --------------------------------------------
static void drawGdi(HDC dc) {
    RECT r;
    GetClientRect(window, &r);
    auto background = CreateSolidBrush(style.bg);
    FillRect(dc, &r, background);
    DeleteObject(background);
    auto font = CreateFontW(-px(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                            CLEARTYPE_QUALITY, DEFAULT_PITCH, style.face.c_str());
    auto old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    auto track = CreateSolidBrush(style.field), fill = CreateSolidBrush(style.accent), dim = CreateSolidBrush(style.muted);
    for (int row = 0; row < allRows(); ++row) {
        auto line = rowRect(row, r.right);
        if (row == focusRow || row == hover) {
            auto selection = CreateSolidBrush(ui::blend(style.bg, style.fg, 8));
            FillRect(dc, &line, selection);
            DeleteObject(selection);
        }
        RECT name{px(16), line.top + px(6), r.right - px(64), line.top + px(28)};
        SetTextColor(dc, rowMuted(row) ? style.muted : style.fg);
        DrawTextW(dc, rowName(row).c_str(), -1, &name, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
        RECT value{r.right - px(60), line.top + px(6), r.right - px(16), line.top + px(28)};
        DrawTextW(dc, (std::to_wstring(mixer::percent(rowLevel(row))) + L"%").c_str(), -1, &value, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
        RECT bar{px(16), line.top + px(34), r.right - px(16), line.top + px(38)};
        FillRect(dc, &bar, track);
        bar.right = bar.left + (LONG)((bar.right - bar.left) * std::clamp(rowLevel(row), 0.f, 1.f));
        FillRect(dc, &bar, rowMuted(row) ? dim : fill);
    }
    auto footer = footerRect(r.right);
    SetTextColor(dc, style.accent);
    DrawTextW(dc, (hiddenApps() ? footerText() : std::wstring(tr::get(tr::MixerSettings))).c_str(), -1, &footer, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    for (auto brush : {track, fill, dim}) DeleteObject(brush);
    SelectObject(dc, old);
    DeleteObject(font);
}
static LRESULT CALLBACK proc(HWND w, UINT message, WPARAM a, LPARAM b) {
    if (message == WM_GETOBJECT)
        if (auto object = accessible.object(a, b)) return object;
    if (message == a11y::ActionMessage) {
        a11y::Request request;
        if (!accessible.request(a, b, request) || request.child < 1 || request.child > allRows()) return FALSE;
        int row = request.child - 1;
        if (request.action == a11y::Focus) focusOn(row);
        else if (request.action == a11y::Activate) {
            toggleMute(row);
            focusOn(row);
        } else if (request.action == a11y::SetValue && request.value) {
            setRowLevel(row, std::clamp((float)_wtoi(request.value), 0.f, 100.f) / 100.f);
            focusOn(row);
        }
        return TRUE;
    }
    switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            auto dc = BeginPaint(w, &ps);
            if (!draw()) drawGdi(dc);
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case Populate:
            deviceCount = (int)audio::outputs().size();
            refresh();
            return 0;
        case IconReady:
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        case MicMsg:
            takeMic((unsigned)a, b);
            return 0;
        case FrameMsg:
            pump.ack();
            if (IsWindow(w)) frame();
            return 0;
        case ReadMsg:
            reader->posted = false;
            refresh();
            return 0;
        case WM_MOUSEMOVE:
            mouseOver(GET_X_LPARAM(b), GET_Y_LPARAM(b));
            return 0;
        case WM_MOUSELEAVE:
            tracking = false;
            if (press.held && dragging < 0) {
                press.up();
                kick();
            }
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
            if (part == PartSlider && rowEnabled(row)) {
                dragging = row;
                SetCapture(w);
                mouseOver(GET_X_LPARAM(b), GET_Y_LPARAM(b));
            } else if (row == 0 && deviceCount > 1 && inside(deviceNameRect(r.right), GET_X_LPARAM(b), GET_Y_LPARAM(b))) {
                press.down(pressKey(0, PartNone));
                kick();
                deviceMenu();
            } else if (isMic(row) && part == PartNone && rowEnabled(row) && mic::menuWanted(micState.devices) &&
                       inside(deviceNameRect(r.right, row), GET_X_LPARAM(b), GET_Y_LPARAM(b))) {
                press.down(pressKey(row, PartNone));
                kick();
                micMenu();
            } else if (part == PartIcon && rowEnabled(row)) {
                press.down(pressKey(row, PartIcon));
                toggleMute(row);
                kick();
            } else if (part == PartSoundLink) { // after a refused switch: Windows' own page can choose the microphone
                press.down(SoundLinkKey);
                launchNow(nullptr, L"ms-settings:sound");
                startClose();
            } else if (part == PartSettings) {
                press.down(SettingsKey);
                // This process exits right after the click: a queued launch (run) could be cut off before the shell took it.
                launchNow(nullptr, hiddenApps() ? L"ms-settings:apps-volume" : L"ms-settings:sound");
                startClose();
            }
            return 0;
        }
        case WM_LBUTTONUP:
            if (press.held) {
                press.up();
                kick();
            }
            if (dragging >= 0) {
                dragging = -1;
                ReleaseCapture();
                kick();
            }
            return 0;
        case WM_CAPTURECHANGED:
            dragging = -1;
            press.up();
            kick();
            return 0;
        case WM_MOUSEWHEEL: {
            POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            ScreenToClient(w, &p);
            RECT r;
            GetClientRect(w, &r);
            int row, part;
            hitTest(p.x, p.y, r.right, row, part);
            if (row >= 0 && rowEnabled(row)) {
                setRowLevel(row, mixer::stepped(rowLevel(row), GET_WHEEL_DELTA_WPARAM(a) / WHEEL_DELTA));
                kick();
            }
            return 0;
        }
        case WM_ACTIVATE:
            if (LOWORD(a) == WA_INACTIVE) {
                if (activated && dragging < 0 && !menuOpen) startClose(); // the device menu takes the activation while it is open
            } else
                activated = true;
            return 0;
        case WM_MOUSEACTIVATE: return MA_ACTIVATE;
        case WM_KEYDOWN:
            if (a == VK_ESCAPE) startClose();
            else keyboard(a);
            return 0;
        case WM_RBUTTONUP: {
            RECT r;
            GetClientRect(w, &r);
            int row, part;
            hitTest(GET_X_LPARAM(b), GET_Y_LPARAM(b), r.right, row, part);
            if (row == 0) deviceMenu();
            else if (isMic(row)) micMenu();
            return 0;
        }
        case WM_CLOSE: startClose(); return 0;
        case WM_DESTROY:
            accessible.detach();
            reader->stop = true;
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
    configPath += L"\\notnow.ini";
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
    target.software = true; // opens ~190 ms faster than loading the GPU driver in a fresh process
    tr::setLanguage(ini(configPath.c_str(), L"ui", L"language", L"auto"));
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"NotNow.Mixer";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)); // the program's own icon in the title bar, taskbar and Alt+Tab
    RegisterClassW(&wc);
    bool glassOn = glass::Flyout::want(configPath.c_str()) && device.ready(); // glass: composition window, no layered alpha
    // The window is made on the monitor it will stand on: its scale (GetDpiForWindow) is that monitor's, not the primary one's.
    POINT where{anchorX, anchorY};
    if (!hasAnchor) GetCursorPos(&where);
    flyMonitor = MonitorFromPoint(where, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO home{sizeof(home)};
    GetMonitorInfoW(flyMonitor, &home);
    window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | (glassOn ? WS_EX_NOREDIRECTIONBITMAP : WS_EX_LAYERED), wc.lpszClassName, tr::get(tr::MixerTitle),
                             WS_POPUP, home.rcMonitor.left, home.rcMonitor.top, 100, 100, nullptr, nullptr, instance, nullptr);
    if (!window) {
        if (SUCCEEDED(com)) CoUninitialize();
        return 1;
    }
    dpi = GetDpiForWindow(window);
    style.init(configPath.c_str(), dpi);
    if (glassOn) flyout.enable(window, style.bg);
    DWORD corner = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(window, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof(corner));
    COLORREF border = ui::blend(style.bg, style.fg, (int)(ui::alpha::Border * 100));
    if (!glassOn) DwmSetWindowAttribute(window, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof(border)); // glass: the card draws its own edge
    // Show the frame first (just the master row); sessions and icons are filled in a moment later.
    heightShown = (float)px(mixer::windowHeight(0, maxShown()));
    place();
    openedAt = vsync::nowMs();
    applyGeometry();
    accessible.attach(window);
    ShowWindow(window, SW_SHOWNA);
    SetForegroundWindow(window);
    PostMessageW(window, Populate, 0, 0);
    std::thread(readerThread, window).detach();
    micWorker.start(window, MicMsg, true, true); // the level meter runs only while this window is open
    pump.start(window, FrameMsg);
    kick();
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    pump.stop();
    micWorker.stop();
    while (iconJobs.load() > 0) Sleep(5); // pool jobs post to the window
    for (auto& entry : icons) render::release(entry.second.bitmap);
    flyout.detach();
    render::release(target.target);
    device.reset();
    if (SUCCEEDED(com)) CoUninitialize();
    return 0;
}
