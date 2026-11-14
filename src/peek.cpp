#include <winsock2.h>
#include "common.hpp"
#include "paths.hpp"
#include "config_transaction.hpp"
#include "strings.hpp"
#include "ui_kit.hpp"
#include "ui_slider.hpp"
#include "vsync.hpp"
#include "peek_model.hpp"
#include "files_preview.hpp"
#include "pdf_render.hpp"
#include "archive_read.hpp"
#include "peek_media.hpp"
#include "flyout_frame.hpp"
#include "crash_handler.hpp"
#include <exdisp.h>
#include <shellapi.h>
#include <shlguid.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wincodec.h>
#include <mutex>
#include <thread>
// Quick preview (Space on a file; `[peek]` in the INI). One exe, one window, written on top of Windows APIs only:
//   NotNowPeek.exe --path <file or folder>
//   NotNowPeek.exe --explorer --hwnd <window> --focus <control>  the Space key in Windows Explorer / on the desktop (the launcher
//                                                                   module's keyboard hook starts it; the selected item is asked
//                                                                   from the shell window it names)
// Pictures (WIC), text and code (first 64 KB, light colouring), folders (their content), and everything else (PDF, video, Office,
// archives ...) as the picture the Windows shell makes for the file. Left / Right step through the files next to it, Enter opens
// it, Space or Esc leaves. A second start with the same file closes the window, with another one switches to it.
static std::wstring configPath;
static const wchar_t* PeekClass = L"NotNow.Peek";
enum : UINT { WM_LOADED = WM_APP + 4, WM_MEDIA = WM_APP + 5 };
enum : UINT_PTR { AnimTimer = 1 };
using peek::Kind;
struct Entry {
    std::wstring name;
    bool dir = false;
    unsigned long long size = 0;
};
struct Content {
    Kind kind = Kind::Other;
    std::wstring path, name, meta, note;
    bool failed = false, thumbnail = false, truncated = false;
    UINT32 page = 0, pages = 0; // a PDF: the page shown and how many there are
    std::vector<uint32_t> pixels;
    int width = 0, height = 0;
    std::vector<std::wstring> lines;
    std::vector<std::vector<peek::Span>> spans;
    std::vector<Entry> entries;
};
static HWND window, explorerWindow, explorerFocus, ownerFiles; // the file manager window the preview follows (Explorer: top-level and list; Files: its window)
static bool firstShow = true;
static void followInFileManager(const std::wstring& path);
static ui::Style style;
static render::Device device;
static render::HwndTarget target;
static render::BitmapOwner pictureOwner;
static ID2D1Bitmap* picture = nullptr;
static glass::Flyout flyout;
static flyouts::Placement placement;
static flyouts::Shown frameShown;
static vsync::Pump frames;
static ui::Press press;
static int dpi = 96, panelWidth = 0, panelHeight = 0;
static bool closing = false, activated = false, openHot = false, playHot = false;
static double openedAt = 0, closingAt = 0, lastTick = 0;
static float openAmount = 0.f, contentAmount = 1.f;
static float pinAmount = 0.f, playAmount = 0.f, muteAmount = 0.f;
static float maxAmount = 0.f, closeAmount = 0.f, rotateAmount = 0.f;
static bool pinHot = false, maxHot = false, closeHot = false, rotateHot = false;
static bool muteHot = false, seekHot = false, volumeHot = false;
static int rotationAngle = 0;
static ui::SliderState seekState, volumeState;
static Content content;
static peekmedia::Player player;
static bool mediaPending = false, mediaFailed = false, seekDrag = false, volumeDrag = false;
static std::vector<uint32_t> framePixels;
static std::wstring currentPath, pendingPath;
static std::vector<peek::Neighbour> neighbours;
static int neighbourIndex = -1;
static std::mutex lock;
static Content ready;
static bool haveReady = false;
static unsigned long long generation = 0;
static int scrollLine = 0, scrollRow = 0;
static double zoom = 1.0;
static float panX = 0.f, panY = 0.f;
static POINT dragFrom{};
static bool dragging = false;
static bool pinned = false, sizing = false, maximized = false;
static RECT restoreRect{};
static int px(int n) { return MulDiv(n, dpi, 96); }
static double nowMs() { return vsync::nowMs(); }
constexpr int HeaderH = 32;
static bool russian() { return tr::russian(); }
static std::wstring either(const wchar_t* english, const wchar_t* russianText) { return tr::pick(english, russianText); }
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
    frameShown.apply(window, flyouts::frame(placement, visible, panelWidth, panelHeight, panelHeight, dpi), visible, !flyout.on);
}
static UINT closeKey = VK_SPACE; // the key of `[keys] peek` closes the window too (when it is a plain key)
static std::wstring defaultAppName(const std::wstring& path) {
    auto ext = peek::extension(path);
    if (ext.empty()) return L"";
    typedef HRESULT (WINAPI *AssocQueryStringW_fn)(DWORD, DWORD, LPCWSTR, LPCWSTR, LPWSTR, DWORD*);
    static auto fn = (AssocQueryStringW_fn)GetProcAddress(GetModuleHandleW(L"shlwapi.dll") ? GetModuleHandleW(L"shlwapi.dll") : LoadLibraryW(L"shlwapi.dll"), "AssocQueryStringW");
    if (!fn) return L"";
    wchar_t name[256]{};
    DWORD len = 256;
    if (SUCCEEDED(fn(0, 4, ext.c_str(), nullptr, name, &len)) && len > 0) {
        return name;
    }
    return L"";
}
static RECT closeRect() {
    int w = px(45);
    return RECT{panelWidth - w, 0, panelWidth, px(HeaderH)};
}
static RECT maxRect() {
    auto c = closeRect();
    int w = px(45);
    return RECT{c.left - w, 0, c.left, px(HeaderH)};
}
static RECT openRect() {
    auto m = maxRect();
    auto app = defaultAppName(currentPath);
    int h = px(24);
    int top = (px(HeaderH) - h) / 2;
    if (panelWidth >= px(520) && !app.empty()) {
        int maxTextW = px(120);
        int w = std::min(px(32) + (int)(app.size() * px(7)), maxTextW + px(32));
        return RECT{m.left - px(6) - w, top, m.left - px(6), top + h};
    }
    int w = px(36);
    return RECT{m.left - px(4) - w, top, m.left - px(4), top + h};
}
static RECT pinRect() {
    int w = px(36), h = px(24);
    int top = (px(HeaderH) - h) / 2;
    return RECT{px(6), top, px(6) + w, top + h};
}
static RECT rotateRect() {
    if (content.kind != Kind::Image && content.kind != Kind::Media) return RECT{0, 0, 0, 0};
    auto pin = pinRect();
    int w = px(36), h = px(24);
    int top = (px(HeaderH) - h) / 2;
    int left = pin.right + px(4);
    return RECT{left, top, left + w, top + h};
}
static RECT titleRect() {
    auto pin = pinRect();
    auto rot = rotateRect();
    auto open = openRect();
    int leftBound = (rot.right > rot.left ? rot.right : pin.right) + px(8);
    int rightBound = open.left - px(8);
    int midX = panelWidth / 2;
    int avail = std::min(midX - leftBound, rightBound - midX);
    if (avail > px(30)) {
        return RECT{midX - avail, 0, midX + avail, px(HeaderH)};
    }
    return RECT{leftBound, 0, std::max(leftBound, rightBound), px(HeaderH)};
}
static void fitToContent(bool force = false);
static void rotateBy(int delta) {
    if (content.kind != Kind::Image && content.kind != Kind::Media) return;
    rotationAngle = (rotationAngle + delta) % 360;
    if (rotationAngle < 0) rotationAngle += 360;
    panX = panY = 0.f;
    fitToContent(true);
    wake();
    InvalidateRect(window, nullptr, FALSE);
}
static void setPinned(bool on) {
    pinned = on;
    if (on) SetPropW(window, L"NotNow.PeekPinned", (HANDLE)1);
    else RemovePropW(window, L"NotNow.PeekPinned");
}
static void toggleMaximize() {
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY), &mi)) return;
    if (!maximized) {
        restoreRect = RECT{placement.x, placement.y, placement.x + panelWidth, placement.y + panelHeight};
        placement.x = mi.rcWork.left;
        placement.y = mi.rcWork.top;
        panelWidth = mi.rcWork.right - mi.rcWork.left;
        panelHeight = mi.rcWork.bottom - mi.rcWork.top;
        maximized = true;
    } else {
        placement.x = restoreRect.left;
        placement.y = restoreRect.top;
        panelWidth = std::max(px(400), (int)(restoreRect.right - restoreRect.left));
        panelHeight = std::max(px(220), (int)(restoreRect.bottom - restoreRect.top));
        maximized = false;
    }
    frameShown = flyouts::Shown{};
    applyGeometry();
    InvalidateRect(window, nullptr, FALSE);
}
static RECT bodyRect() { return RECT{0, px(HeaderH), panelWidth, panelHeight}; }
// ---- Loading (worker thread) ---------------------------------------------------------------------------------------------
static std::wstring dateText(const FILETIME& ft) {
    FILETIME local;
    SYSTEMTIME st, now;
    if (!FileTimeToLocalFileTime(&ft, &local) || !FileTimeToSystemTime(&local, &st)) return L"";
    GetLocalTime(&now);
    wchar_t time[16];
    swprintf(time, 16, L"%02d:%02d", st.wHour, st.wMinute);
    if (st.wYear == now.wYear && st.wMonth == now.wMonth && st.wDay == now.wDay) return either(L"today at ", L"сегодня в ") + time;
    wchar_t day[64]{};
    if (!GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &st, nullptr, day, 64, nullptr)) swprintf(day, 64, L"%02d.%02d.%04d", st.wDay, st.wMonth, st.wYear);
    return std::wstring(day) + L" " + time;
}
static int readExifOrientation(IWICBitmapFrameDecode* frame) {
    if (!frame) return 1;
    IWICMetadataQueryReader* reader = nullptr;
    if (FAILED(frame->GetMetadataQueryReader(&reader)) || !reader) return 1;
    PROPVARIANT val;
    PropVariantInit(&val);
    int orientation = 1;
    const wchar_t* queries[] = {
        L"/ifd/{ushort=274}",
        L"/app1/ifd/{ushort=274}",
        L"/ifd/exif/{ushort=274}",
        L"/app1/ifd/exif/{ushort=274}",
        L"/[0]ifd/{ushort=274}",
        L"/{ushort=274}",
        L"System.Photo.Orientation"
    };
    for (auto q : queries) {
        if (SUCCEEDED(reader->GetMetadataByName(q, &val))) {
            if (val.vt == VT_UI2) orientation = val.uiVal;
            else if (val.vt == VT_I4 || val.vt == VT_UI4) orientation = (int)val.lVal;
            PropVariantClear(&val);
            if (orientation > 1) break;
        }
    }
    reader->Release();
    return orientation;
}
static int detectFileOrientation(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return 1;
    BYTE buf[16384];
    DWORD got = 0;
    if (!ReadFile(f, buf, sizeof(buf), &got, nullptr) || got < 16) { CloseHandle(f); return 1; }
    CloseHandle(f);

    size_t tiffStart = 0;
    bool found = false;
    if ((buf[0] == 0x49 && buf[1] == 0x49 && buf[2] == 0x2A && buf[3] == 0x00) ||
        (buf[0] == 0x4D && buf[1] == 0x4D && buf[2] == 0x00 && buf[3] == 0x2A)) {
        tiffStart = 0;
        found = true;
    } else {
        for (size_t i = 0; i + 14 < got; ++i) {
            if (buf[i] == 0xFF && buf[i + 1] == 0xE1) {
                if (buf[i + 4] == 'E' && buf[i + 5] == 'x' && buf[i + 6] == 'i' && buf[i + 7] == 'f' &&
                    buf[i + 8] == 0 && buf[i + 9] == 0) {
                    tiffStart = i + 10;
                    found = true;
                    break;
                }
            }
        }
    }
    if (!found || tiffStart + 8 > got) return 1;

    bool le = (buf[tiffStart] == 0x49 && buf[tiffStart + 1] == 0x49 && buf[tiffStart + 2] == 0x2A && buf[tiffStart + 3] == 0x00);
    bool be = (buf[tiffStart] == 0x4D && buf[tiffStart + 1] == 0x4D && buf[tiffStart + 2] == 0x00 && buf[tiffStart + 3] == 0x2A);
    if (!le && !be) return 1;

    auto u16 = [&](size_t off) -> uint16_t {
        if (off + 2 > got) return 0;
        return le ? (uint16_t)(buf[off] | (buf[off + 1] << 8)) : (uint16_t)((buf[off] << 8) | buf[off + 1]);
    };
    auto u32 = [&](size_t off) -> uint32_t {
        if (off + 4 > got) return 0;
        return le ? (uint32_t)(buf[off] | (buf[off + 1] << 8) | (buf[off + 2] << 16) | (buf[off + 3] << 24))
                  : (uint32_t)((buf[off] << 24) | (buf[off + 1] << 16) | (buf[off + 2] << 8) | buf[off + 3]);
    };

    uint32_t ifdRel = u32(tiffStart + 4);
    size_t ifdOff = tiffStart + ifdRel;
    if (ifdOff + 2 > got) return 1;
    uint16_t count = u16(ifdOff);
    size_t tagOff = ifdOff + 2;
    for (uint16_t i = 0; i < count && tagOff + 12 <= got; ++i, tagOff += 12) {
        uint16_t tag = u16(tagOff);
        if (tag == 0x0112) {
            uint16_t val = u16(tagOff + 8);
            return (val >= 1 && val <= 8) ? (int)val : 1;
        }
    }
    return 1;
}
static int detectVideoRotation(const std::wstring& path) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return 0;
    std::vector<BYTE> buf(262144);
    DWORD got = 0;
    if (!ReadFile(file, buf.data(), (DWORD)buf.size(), &got, nullptr) || got < 128) {
        CloseHandle(file);
        return 0;
    }
    CloseHandle(file);
    buf.resize(got);

    for (size_t i = 0; i + 84 < buf.size(); ++i) {
        if (buf[i] == 't' && buf[i + 1] == 'k' && buf[i + 2] == 'h' && buf[i + 3] == 'd') {
            size_t pos = i + 4;
            BYTE version = buf[pos];
            size_t matrixOffset = (version == 1) ? (pos + 4 + 32 + 16) : (pos + 4 + 20 + 16);
            if (matrixOffset + 36 <= buf.size()) {
                auto readI32 = [&](size_t off) -> int32_t {
                    return (int32_t)((uint32_t)buf[off] << 24 | (uint32_t)buf[off + 1] << 16 | (uint32_t)buf[off + 2] << 8 | (uint32_t)buf[off + 3]);
                };
                int32_t a = readI32(matrixOffset);
                int32_t b = readI32(matrixOffset + 4);
                int32_t c = readI32(matrixOffset + 12);
                int32_t d = readI32(matrixOffset + 16);
                if (b == 0x00010000 && c == (int32_t)0xFFFF0000) return 90;
                if (a == (int32_t)0xFFFF0000 && d == (int32_t)0xFFFF0000) return 180;
                if (b == (int32_t)0xFFFF0000 && c == 0x00010000) return 270;
            }
        }
    }
    return 0;
}
static bool decodeFile(const std::wstring& path, Content& out) {
    IWICImagingFactory* factory = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    IWICFormatConverter* converter = nullptr;
    IWICBitmapFlipRotator* rotator = nullptr;
    HRESULT code = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (SUCCEEDED(code)) code = factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder);
    if (SUCCEEDED(code)) code = decoder->GetFrame(0, &frame);
    IWICBitmapSource* source = frame;
    if (SUCCEEDED(code)) {
        int orientation = readExifOrientation(frame);
        if (orientation <= 1) orientation = detectFileOrientation(path);
        WICBitmapTransformOptions transformOpt = WICBitmapTransformRotate0;
        if (orientation == 3) transformOpt = WICBitmapTransformRotate180;
        else if (orientation == 6) transformOpt = WICBitmapTransformRotate90;
        else if (orientation == 8) transformOpt = WICBitmapTransformRotate270;
        else if (orientation == 2) transformOpt = WICBitmapTransformFlipHorizontal;
        else if (orientation == 4) transformOpt = WICBitmapTransformFlipVertical;
        if (transformOpt != WICBitmapTransformRotate0) {
            if (SUCCEEDED(factory->CreateBitmapFlipRotator(&rotator))) {
                if (SUCCEEDED(rotator->Initialize(frame, transformOpt))) {
                    source = rotator;
                }
            }
        }
    }
    UINT w = 0, h = 0;
    if (SUCCEEDED(code)) code = source->GetSize(&w, &h);
    if (SUCCEEDED(code) && (!w || !h || (uint64_t)w * h > 120000000ull)) code = E_INVALIDARG;
    UINT shownW = w, shownH = h;
    if (SUCCEEDED(code)) {
        double scale = std::min(1.0, 2560.0 / std::max(w, h));
        shownW = std::max(1U, (UINT)(w * scale));
        shownH = std::max(1U, (UINT)(h * scale));
        code = factory->CreateBitmapScaler(&scaler);
    }
    if (SUCCEEDED(code)) code = scaler->Initialize(source, shownW, shownH, WICBitmapInterpolationModeFant);
    if (SUCCEEDED(code)) code = factory->CreateFormatConverter(&converter);
    if (SUCCEEDED(code)) code = converter->Initialize(scaler, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
    if (SUCCEEDED(code)) {
        out.pixels.resize((size_t)shownW * shownH);
        code = converter->CopyPixels(nullptr, shownW * 4, (UINT)(out.pixels.size() * 4), (BYTE*)out.pixels.data());
    }
    if (SUCCEEDED(code)) {
        out.width = (int)shownW;
        out.height = (int)shownH;
        out.meta = std::to_wstring(w) + L" × " + std::to_wstring(h);
    } else
        out.pixels.clear();
    if (converter) converter->Release();
    if (scaler) scaler->Release();
    if (rotator) rotator->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (factory) factory->Release();
    return SUCCEEDED(code);
}
// The picture the shell makes for any file (PDF first page, video frame, Office document, archive icon ...).
static bool shellPicture(const std::wstring& path, Content& out, bool thumbnailOnly = false) {
    IShellItemImageFactory* factory = nullptr;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&factory)))) return false;
    HBITMAP bitmap = nullptr;
    HRESULT hr = factory->GetImage(SIZE{2560, 2560}, SIIGBF_BIGGERSIZEOK | (thumbnailOnly ? SIIGBF_THUMBNAILONLY : 0), &bitmap);
    factory->Release();
    if (FAILED(hr) || !bitmap) return false;
    BITMAP info{};
    bool ok = GetObjectW(bitmap, sizeof(info), &info) && info.bmWidth > 0 && info.bmHeight > 0;
    if (ok) {
        BITMAPINFO bi{};
        bi.bmiHeader = {sizeof(BITMAPINFOHEADER), info.bmWidth, -info.bmHeight, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
        out.pixels.resize((size_t)info.bmWidth * info.bmHeight);
        HDC dc = GetDC(nullptr);
        ok = GetDIBits(dc, bitmap, 0, info.bmHeight, out.pixels.data(), &bi, DIB_RGB_COLORS) == info.bmHeight;
        ReleaseDC(nullptr, dc);
        if (ok) {
            bool anyAlpha = false;
            for (auto p : out.pixels) anyAlpha |= (p >> 24) != 0;
            if (!anyAlpha) for (auto& p : out.pixels) p |= 0xFF000000u; // an opaque bitmap with no alpha channel
            out.width = info.bmWidth;
            out.height = info.bmHeight;
            out.thumbnail = true;
            if (out.meta.empty()) out.meta = std::to_wstring(info.bmWidth) + L" × " + std::to_wstring(info.bmHeight);
        }
    }
    DeleteObject(bitmap);
    return ok;
}
// Direct extraction of embedded JPEG preview from RAW camera files (CR2, CR3, NEF, ARW, DNG, ORF, RW2, RAF, PEF)
static bool decodeEmbeddedJpeg(const std::wstring& path, Content& out) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER fs{};
    if (!GetFileSizeEx(file, &fs) || fs.QuadPart < 1024) {
        CloseHandle(file);
        return false;
    }
    size_t readLen = (size_t)std::min<uint64_t>((uint64_t)fs.QuadPart, 32ull * 1024 * 1024);
    std::vector<BYTE> buf(readLen);
    DWORD got = 0;
    if (!ReadFile(file, buf.data(), (DWORD)readLen, &got, nullptr) || got < 1024) {
        CloseHandle(file);
        return false;
    }
    CloseHandle(file);
    buf.resize(got);

    size_t bestStart = 0, bestLen = 0;
    for (size_t i = 0; i + 4 < buf.size(); ++i) {
        if (buf[i] == 0xFF && buf[i + 1] == 0xD8 && buf[i + 2] == 0xFF) {
            for (size_t j = i + 2; j + 1 < buf.size(); ++j) {
                if (buf[j] == 0xFF && buf[j + 1] == 0xD9) {
                    size_t len = (j + 2) - i;
                    if (len > bestLen && len >= 32768) {
                        bestLen = len;
                        bestStart = i;
                    }
                    i = j + 1;
                    break;
                }
            }
        }
    }
    if (bestLen == 0) return false;

    IWICImagingFactory* factory = nullptr;
    IWICStream* stream = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    IWICFormatConverter* converter = nullptr;
    IWICBitmapFlipRotator* rotator = nullptr;
    HRESULT code = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (SUCCEEDED(code)) code = factory->CreateStream(&stream);
    if (SUCCEEDED(code)) code = stream->InitializeFromMemory(buf.data() + bestStart, (DWORD)bestLen);
    if (SUCCEEDED(code)) code = factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder);
    if (SUCCEEDED(code)) code = decoder->GetFrame(0, &frame);
    IWICBitmapSource* source = frame;
    if (SUCCEEDED(code)) {
        int orientation = readExifOrientation(frame);
        WICBitmapTransformOptions transformOpt = WICBitmapTransformRotate0;
        if (orientation == 3) transformOpt = WICBitmapTransformRotate180;
        else if (orientation == 6) transformOpt = WICBitmapTransformRotate90;
        else if (orientation == 8) transformOpt = WICBitmapTransformRotate270;
        else if (orientation == 2) transformOpt = WICBitmapTransformFlipHorizontal;
        else if (orientation == 4) transformOpt = WICBitmapTransformFlipVertical;
        if (transformOpt != WICBitmapTransformRotate0) {
            if (SUCCEEDED(factory->CreateBitmapFlipRotator(&rotator))) {
                if (SUCCEEDED(rotator->Initialize(frame, transformOpt))) {
                    source = rotator;
                }
            }
        }
    }
    UINT w = 0, h = 0;
    if (SUCCEEDED(code)) code = source->GetSize(&w, &h);
    if (SUCCEEDED(code) && (!w || !h || (uint64_t)w * h > 120000000ull)) code = E_INVALIDARG;
    UINT shownW = w, shownH = h;
    if (SUCCEEDED(code)) {
        double scale = std::min(1.0, 2560.0 / std::max(w, h));
        shownW = std::max(1U, (UINT)(w * scale));
        shownH = std::max(1U, (UINT)(h * scale));
        code = factory->CreateBitmapScaler(&scaler);
    }
    if (SUCCEEDED(code)) code = scaler->Initialize(source, shownW, shownH, WICBitmapInterpolationModeFant);
    if (SUCCEEDED(code)) code = factory->CreateFormatConverter(&converter);
    if (SUCCEEDED(code)) code = converter->Initialize(scaler, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
    if (SUCCEEDED(code)) {
        out.pixels.resize((size_t)shownW * shownH);
        code = converter->CopyPixels(nullptr, shownW * 4, (UINT)(out.pixels.size() * 4), (BYTE*)out.pixels.data());
    }
    if (SUCCEEDED(code)) {
        out.width = (int)shownW;
        out.height = (int)shownH;
        out.thumbnail = false;
        out.meta = std::to_wstring(w) + L" × " + std::to_wstring(h);
    } else
        out.pixels.clear();
    if (converter) converter->Release();
    if (scaler) scaler->Release();
    if (rotator) rotator->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (stream) stream->Release();
    if (factory) factory->Release();
    return SUCCEEDED(code);
}
// A file as a reader of bytes for archive_read.hpp.
struct FileReader {
    HANDLE handle = INVALID_HANDLE_VALUE;
    archive::Source source;
    bool open(const std::wstring& path) {
        handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        LARGE_INTEGER length{};
        if (handle == INVALID_HANDLE_VALUE || !GetFileSizeEx(handle, &length)) return false;
        HANDLE h = handle;
        source.size = (uint64_t)length.QuadPart;
        source.read = [h](uint64_t at, uint8_t* buffer, size_t count) {
            LARGE_INTEGER to;
            to.QuadPart = (LONGLONG)at;
            DWORD got = 0;
            return SetFilePointerEx(h, to, nullptr, FILE_BEGIN) && ReadFile(h, buffer, (DWORD)count, &got, nullptr) && got == count;
        };
        return true;
    }
    ~FileReader() {
        if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
    }
};
// Lines of plain text (tabs expanded) with one plain span each.
static void setPlainLines(Content& c, const std::wstring& text, size_t maxLines = 3000) {
    std::wstring line;
    auto flush = [&] {
        std::wstring expanded;
        for (auto ch : line) {
            if (ch == L'\t') expanded.append(4 - expanded.size() % 4, L' ');
            else expanded += ch;
        }
        c.spans.push_back({{0, expanded.size(), peek::Token::Plain}});
        c.lines.push_back(std::move(expanded));
        line.clear();
    };
    for (auto ch : text) {
        if (ch == L'\n') flush();
        else if (ch != L'\r') line += ch;
        if (c.lines.size() >= maxLines) break;
    }
    if (c.lines.size() < maxLines && (!line.empty() || c.lines.empty())) flush();
}
// The file list of an archive (ZIP family, TAR, TAR.GZ, GZ, RAR, 7z). False when the format has no reader here.
static bool listArchive(const std::wstring& path, Content& c, std::wstring& note) {
    FileReader file;
    if (!file.open(path)) return false;
    auto ext = peek::extension(path);
    std::vector<archive::Item> items;
    bool ok = false;
    if (ext == L".rar") ok = archive::listRar(file.source, items);
    else if (ext == L".7z") {
        bool compressedHeader = false;
        ok = archive::listSevenZip(file.source, items, &compressedHeader);
        if (!ok && compressedHeader) note = either(L"The list of files in this 7-Zip archive uses a header layout that cannot be read: not shown.", L"Список файлов этого 7-Zip архива устроен так, что прочитать его не удалось: не показан.");
    } else if (ext == L".tar") ok = archive::listTar(file.source, items);
    else if (ext == L".gz" || ext == L".tgz") {
        std::vector<uint8_t> packed((size_t)std::min<uint64_t>(file.source.size, 8u << 20)), plain;
        std::wstring original;
        if (!packed.empty() && file.source.at(0, packed.data(), packed.size()) && archive::gunzip(packed.data(), packed.size(), 24u << 20, plain, &original)) {
            archive::Source memory;
            memory.size = plain.size();
            memory.read = [&plain](uint64_t at, uint8_t* buffer, size_t count) {
                if (at + count > plain.size()) return false;
                memcpy(buffer, plain.data() + at, count);
                return true;
            };
            ok = archive::listTar(memory, items);
            if (!ok) { // a single compressed file
                archive::Item item;
                item.name = original.empty() ? peek::leaf(path).substr(0, peek::leaf(path).size() - peek::extension(path).size()) : original;
                item.size = plain.size();
                items.push_back(item);
                ok = true;
            }
        }
    } else if (ext == L".zip" || ext == L".jar" || ext == L".apk" || ext == L".epub" || ext == L".cbz" || ext == L".vsix" || ext == L".nupkg" || ext == L".whl")
        ok = archive::listZip(file.source, items);
    if (!ok) return false;
    unsigned long long files = 0, folders = 0, total = 0;
    for (auto& item : items) {
        c.entries.push_back({item.name, item.directory, item.size});
        (item.directory ? folders : files) += 1;
        total += item.size;
    }
    c.meta = peek::filesText(files, russian()) + (folders ? L" · " + peek::countText(folders, russian(), L"папка", L"папки", L"папок", tr::pick(L"folder", L"папка"), tr::pick(L"folders", L"папок")) : L"") + L" · " + peek::sizeText(total, russian());
    return true;
}
// The text of a Word / Excel / PowerPoint / OpenDocument / RTF file.
static std::wstring documentText(const std::wstring& path) {
    auto ext = peek::extension(path);
    FileReader file;
    if (!file.open(path)) return L"";
    if (ext == L".rtf") {
        std::vector<uint8_t> bytes((size_t)std::min<uint64_t>(file.source.size, 2u << 20));
        if (bytes.empty() || !file.source.at(0, bytes.data(), bytes.size())) return L"";
        return peek::rtfText(std::string((const char*)bytes.data(), bytes.size()));
    }
    std::vector<archive::Item> items;
    if (!archive::listZip(file.source, items)) return L"";
    if (ext == L".xlsx" || ext == L".xlsm") return archive::xlsxText(file.source, items);
    if (ext == L".pptx" || ext == L".pptm") return archive::pptxText(file.source, items, russian());
    if (ext == L".odt" || ext == L".ods" || ext == L".odp") return archive::odfText(file.source, items);
    return archive::docxText(file.source, items);
}
// The first bytes of a file as a hex dump (what a file with no better preview shows).
static void hexFallback(const std::wstring& path, Content& c, unsigned long long size) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    std::vector<unsigned char> bytes(4096);
    DWORD got = 0;
    if (file != INVALID_HANDLE_VALUE) {
        ReadFile(file, bytes.data(), (DWORD)bytes.size(), &got, nullptr);
        CloseHandle(file);
    }
    bytes.resize(got);
    if (bytes.empty()) {
        c.failed = true;
        c.note = either(L"The file is empty.", L"Файл пуст.");
        return;
    }
    for (auto& l : peek::hexLines(bytes.data(), bytes.size())) {
        c.spans.push_back({{0, l.size(), peek::Token::Plain}});
        c.lines.push_back(l);
    }
    c.truncated = size > bytes.size();
}
static Content load(const std::wstring& path, UINT32 pageIndex) {
    Content c;
    c.path = path;
    c.name = peek::leaf(path);
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) {
        c.failed = true;
        c.note = either(L"The file is not available.", L"Файл недоступен.");
        return c;
    }
    bool dir = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    c.kind = peek::classify(path, dir);
    unsigned long long size = ((unsigned long long)data.nFileSizeHigh << 32) | data.nFileSizeLow;
    auto type = peek::typeName(path, c.kind, russian());
    auto when = dateText(data.ftLastWriteTime);
    std::wstring extra;
    if (c.kind == Kind::Folder) {
        std::vector<Entry> list;
        unsigned long long files = 0, total = 0, folders = 0;
        WIN32_FIND_DATAW f;
        HANDLE h = FindFirstFileExW((path + (path.back() == L'\\' ? L"*" : L"\\*")).c_str(), FindExInfoBasic, &f, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (!wcscmp(f.cFileName, L".") || !wcscmp(f.cFileName, L"..")) continue;
                if (f.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
                bool isDir = (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                unsigned long long s = ((unsigned long long)f.nFileSizeHigh << 32) | f.nFileSizeLow;
                (isDir ? folders : files) += 1;
                if (!isDir) total += s;
                if (list.size() < 300) list.push_back({f.cFileName, isDir, s});
            } while (files + folders < 20000 && FindNextFileW(h, &f));
            FindClose(h);
        }
        std::vector<peek::Neighbour> order;
        for (auto& e : list) order.push_back({e.name, e.dir});
        peek::sortNeighbours(order);
        std::vector<Entry> sorted;
        for (auto& o : order)
            for (auto& e : list)
                if (e.name == o.name) {
                    sorted.push_back(e);
                    break;
                }
        c.entries = std::move(sorted);
        extra = peek::filesText(files, russian()) + (folders ? L" · " + peek::countText(folders, russian(), L"папка", L"папки", L"папок", tr::pick(L"folder", L"папка"), tr::pick(L"folders", L"папок")) : L"") + L" · " + peek::sizeText(total, russian());
    } else if (c.kind == Kind::Image) {
        if (!decodeFile(path, c) && !shellPicture(path, c) && !decodeEmbeddedJpeg(path, c)) {
            c.failed = true;
            c.note = either(L"This picture can't be shown.", L"Не удаётся показать это изображение.");
        }
        extra = c.meta.empty() ? L"" : c.meta + L" · " + peek::sizeText(size, russian());
        if (extra.empty()) extra = peek::sizeText(size, russian());
    } else if (c.kind == Kind::Text) {
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        std::vector<BYTE> bytes;
        if (file != INVALID_HANDLE_VALUE) {
            bytes.resize((size_t)std::min<unsigned long long>(size, 65536));
            DWORD got = 0;
            if (!bytes.empty()) ReadFile(file, bytes.data(), (DWORD)bytes.size(), &got, nullptr);
            bytes.resize(got);
            CloseHandle(file);
        }
        auto decoded = filepreview::decodeText(bytes, size > 65536);
        if (decoded.kind == filepreview::Kind::Unavailable && !bytes.empty() && std::find(bytes.begin(), bytes.end(), 0) == bytes.end()) {
            // not UTF-8 and no binary zeros: text in the old code page of this PC (Windows-1251 and the like)
            int n = MultiByteToWideChar(CP_ACP, 0, (const char*)bytes.data(), (int)bytes.size(), nullptr, 0);
            if (n > 0) {
                decoded.text.resize((size_t)n);
                MultiByteToWideChar(CP_ACP, 0, (const char*)bytes.data(), (int)bytes.size(), decoded.text.data(), n);
                decoded.kind = filepreview::Kind::Text;
                decoded.truncated = size > 65536;
            }
        }
        if (decoded.kind != filepreview::Kind::Text) {
            hexFallback(path, c, size); // a "text" file that is binary: show its bytes
        } else {
            c.truncated = decoded.truncated;
            auto family = peek::familyOf(path);
            bool block = false;
            std::wstring line;
            auto flush = [&] {
                std::wstring expanded;
                for (auto ch : line) {
                    if (ch == L'\t') expanded.append(4 - expanded.size() % 4, L' ');
                    else expanded += ch;
                }
                c.spans.push_back(peek::highlight(family, expanded, block));
                c.lines.push_back(std::move(expanded));
                line.clear();
            };
            for (auto ch : decoded.text) {
                if (ch == L'\n') flush();
                else if (ch != L'\r') line += ch;
                if (c.lines.size() >= 3000) break;
            }
            if (!line.empty() || c.lines.empty()) flush();
            extra = std::to_wstring(c.lines.size()) + (c.truncated ? tr::pick(L"+ lines", L"+ строк") : tr::pick(L" lines", L" строк")) + L" · " + peek::sizeText(size, russian());
        }
    } else if (c.kind == Kind::Pdf) {
        // Windows.Data.Pdf completes its asynchronous calls on the multithreaded apartment: a thread of its own (the loader is STA for the shell).
        bool rendered = false;
        std::thread([&] {
            auto mta = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            pdfrender::Document doc;
            if (pdfrender::open(path, doc) && pdfrender::render(doc, std::min<UINT32>(pageIndex, doc.pages - 1), 1700, c.pixels, c.width, c.height)) {
                c.pages = doc.pages;
                c.page = std::min<UINT32>(pageIndex, doc.pages - 1);
                rendered = true;
            }
            if (SUCCEEDED(mta)) CoUninitialize();
        }).join();
        if (!rendered && !shellPicture(path, c)) {
            c.failed = true;
            c.note = either(L"This PDF can't be shown (it may be protected).", L"Не удаётся показать этот PDF (возможно, он защищён).");
        }
        extra = (c.pages ? std::to_wstring(c.pages) + either(c.pages == 1 ? L" page" : L" pages", L" стр.") + L" · " : L"") + peek::sizeText(size, russian());
    } else if (c.kind == Kind::Document) {
        auto text = documentText(path);
        if (!text.empty()) setPlainLines(c, text);
        else if (!shellPicture(path, c)) {
            c.failed = true;
            c.note = either(L"No text could be read from this document.", L"Из этого документа не удалось прочитать текст.");
        }
        extra = peek::sizeText(size, russian());
    } else if (c.kind == Kind::Archive) {
        std::wstring note;
        if (listArchive(path, c, note)) {
            extra = c.meta;
            c.meta.clear();
        } else {
            if (!shellPicture(path, c)) {
                c.failed = true;
                c.note = note.empty() ? either(L"The contents of this archive can't be listed.", L"Состав этого архива показать нельзя.") : note;
            } else if (!note.empty())
                c.note = note;
            extra = peek::sizeText(size, russian());
        }
    } else if (c.kind == Kind::Other) {
        // A picture only when the shell has a real one; else the bytes (an executable or a shortcut gets its icon).
        auto e = peek::extension(path);
        bool icon = peek::oneOf(e, {L".exe", L".dll", L".msi", L".lnk", L".url", L".sys", L".scr", L".cur", L".ani"});
        if (!(icon ? shellPicture(path, c) : shellPicture(path, c, true))) hexFallback(path, c, size);
        extra = peek::sizeText(size, russian());
    } else if (c.kind == Kind::Media) {
        shellPicture(path, c, true); // the cover or a frame, as a poster until the player has its own; none (not the generic icon) is no failure
        extra = peek::sizeText(size, russian());
    } else {
        if (!shellPicture(path, c)) {
            c.failed = true;
            c.note = either(L"There is no preview for this file.", L"Для этого файла нет предпросмотра.");
        }
        extra = peek::sizeText(size, russian());
    }
    c.meta = type + (extra.empty() ? L"" : L" · " + extra) + (when.empty() ? L"" : L" · " + when);
    return c;
}
static UINT32 pdfPage = 0;
static void requestLoad(const std::wstring& path) {
    unsigned long long mine;
    {
        std::lock_guard<std::mutex> guard(lock);
        mine = ++generation;
        haveReady = false;
    }
    pendingPath = path;
    UINT32 page = pdfPage;
    std::thread([path, mine, page] {
        auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        auto result = load(path, page);
        if (SUCCEEDED(com)) CoUninitialize();
        {
            std::lock_guard<std::mutex> guard(lock);
            if (mine != generation) return; // another file was asked for meanwhile
            ready = std::move(result);
            haveReady = true;
        }
        if (IsWindow(window)) PostMessageW(window, WM_LOADED, 0, 0);
    }).detach();
}
static void listNeighbours(const std::wstring& path) {
    auto dir = peek::parent(path);
    neighbours.clear();
    neighbourIndex = -1;
    if (dir.empty()) return;
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileExW((dir + L"*").c_str(), FindExInfoBasic, &f, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!wcscmp(f.cFileName, L".") || !wcscmp(f.cFileName, L"..")) continue;
        if (f.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
        neighbours.push_back({f.cFileName, (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0});
    } while (neighbours.size() < 5000 && FindNextFileW(h, &f));
    FindClose(h);
    peek::sortNeighbours(neighbours);
    neighbourIndex = peek::indexOf(neighbours, peek::leaf(path));
}
static bool isAudioPath(const std::wstring& p) {
    return peek::oneOf(peek::extension(p), {L".mp3", L".flac", L".wav", L".ogg", L".m4a", L".aac", L".wma", L".opus"});
}
static bool audioFile() { return isAudioPath(currentPath); }
static void show(const std::wstring& path) {
    player.close();
    mediaPending = mediaFailed = false;
    currentPath = path;
    rotationAngle = 0;
    if (peek::classify(path, false) == Kind::Media && !audioFile()) {
        rotationAngle = detectVideoRotation(path);
    }
    followInFileManager(path);
    if (window) SetWindowTextW(window, (std::wstring(L"NotNow Shell — ") + peek::leaf(path)).c_str());
    listNeighbours(path);
    scrollLine = scrollRow = 0;
    pdfPage = 0;
    zoom = 1.0;
    panX = panY = 0.f;
    requestLoad(path);
    wake();
}
static void step(int direction) {
    if (neighbourIndex < 0 || neighbours.size() < 2) return;
    int next = peek::stepped(neighbourIndex, direction, (int)neighbours.size());
    if (next < 0) return;
    show(peek::parent(currentPath) + neighbours[next].name);
}
// ---- Drawing -------------------------------------------------------------------------------------------------------------
static bool iconFontPresent(IDWriteFactory* write) {
    static int state = -1;
    if (state < 0) {
        state = 0;
        IDWriteFontCollection* fonts = nullptr;
        BOOL found = FALSE;
        UINT32 index = 0;
        if (SUCCEEDED(write->GetSystemFontCollection(&fonts, FALSE))) {
            if (SUCCEEDED(fonts->FindFamilyName(L"Segoe Fluent Icons", &index, &found)) && found) state = 1;
            fonts->Release();
        }
    }
    return state == 1;
}
static void icon(const ui::Canvas& c, wchar_t code, float cx, float cy, float size, D2D1_COLOR_F ink) {
    if (!iconFontPresent(c.write)) return;
    float half = size * 1.3f;
    RECT box{(LONG)lroundf(cx - half), (LONG)lroundf(cy - half), (LONG)lroundf(cx + half), (LONG)lroundf(cy + half)};
    render::text(c.rt, c.write, std::wstring(1, code), box, L"Segoe Fluent Icons", size, DWRITE_FONT_WEIGHT_NORMAL, ink, DWRITE_TEXT_ALIGNMENT_CENTER);
}
static wchar_t glyphOf(Kind kind) {
    switch (kind) {
        case Kind::Image: return 0xEB9F;
        case Kind::Text: return 0xE943;
        case Kind::Pdf: return 0xEA90;
        case Kind::Folder: return 0xE8B7;
        case Kind::Document: return 0xE8A5;
        case Kind::Media: return 0xE714;
        case Kind::Archive: return 0xF012;
        default: return 0xE8A5;
    }
}
static COLORREF warm() { return style.warning; } // the theme's warning colour (readable on its background, high contrast too)
static COLORREF tokenColor(peek::Token t) {
    switch (t) {
        case peek::Token::Keyword: return style.accent;
        case peek::Token::String: return warm();
        case peek::Token::Number: return ui::blend(warm(), style.fg, 25);
        case peek::Token::Comment: return ui::blend(style.bg, style.fg, 45);
        default: return style.fg;
    }
}
static const wchar_t* monoFace(IDWriteFactory* write) {
    static std::wstring chosen; // `[appearance] monoFont=` when installed, else Cascadia Mono, else Consolas
    if (!chosen.empty()) return chosen.c_str();
    chosen = L"Consolas";
    IDWriteFontCollection* fonts = nullptr;
    if (SUCCEEDED(write->GetSystemFontCollection(&fonts, FALSE))) {
        auto installed = [&](const std::wstring& name) {
            BOOL found = FALSE;
            UINT32 index = 0;
            return !name.empty() && SUCCEEDED(fonts->FindFamilyName(name.c_str(), &index, &found)) && found;
        };
        auto wanted = ini(configPath.c_str(), L"appearance", L"monoFont", L"");
        if (installed(wanted)) chosen = wanted;
        else if (installed(L"Cascadia Mono")) chosen = L"Cascadia Mono";
        fonts->Release();
    }
    return chosen.c_str();
}
static int visibleLines() {
    float s = style.s;
    return std::max(1, (int)((bodyRect().bottom - bodyRect().top - 16 * s) / (19 * s)));
}
static int visibleRows() { return std::max<int>(1, (int)(bodyRect().bottom - bodyRect().top - px(16)) / px(34)); }
static void saveAudio() {
    writeConfigValue(configPath.c_str(), L"peek", L"volume", std::to_wstring((int)lround(player.volume() * 100)).c_str());
    writeConfigValue(configPath.c_str(), L"peek", L"muted", player.muted() ? L"1" : L"0");
}
static void changeVolume(double delta) {
    player.setVolume(player.volume() + delta);
    if (player.muted() && delta > 0) player.setMuted(false);
    saveAudio();
    InvalidateRect(window, nullptr, FALSE);
}
// ---- Player controls ----------------------------------------------------------------------------------------------------
enum class Part { None, Play, Seek, Mute, Volume };
static bool showControls() { return content.kind == Kind::Media && player.active() && !mediaFailed; }
struct Bar {
    RECT whole, play, seek, mute, volume;
};
static Bar mediaBar() {
    auto body = bodyRect();
    Bar b{};
    int h = px(44), margin = px((int)ui::space::Medium), side = px((int)ui::space::Medium);
    b.whole = RECT{body.left + side, body.bottom - h - margin, body.right - side, body.bottom - margin};
    int wholeW = b.whole.right - b.whole.left;
    int mid = (b.whole.top + b.whole.bottom) / 2, pad = px(8);
    b.play = RECT{b.whole.left + pad, mid - px(16), b.whole.left + pad + px(32), mid + px(16)};
    int volW = wholeW < px(380) ? px(52) : px(70);
    b.volume = RECT{b.whole.right - pad - volW, mid - px(10), b.whole.right - pad, mid + px(10)};
    b.mute = RECT{b.volume.left - px(30), mid - px(14), b.volume.left - px(6), mid + px(14)};
    b.seek = RECT{b.play.right + px(60), mid - px(10), b.mute.left - px(50), mid + px(10)};
    return b;
}
static Part partAt(POINT p) {
    if (!showControls()) return Part::None;
    auto b = mediaBar();
    if (PtInRect(&b.play, p)) return Part::Play;
    if (PtInRect(&b.mute, p)) return Part::Mute;
    RECT seekZone{b.seek.left - px(4), b.seek.top - px(6), b.seek.right + px(4), b.seek.bottom + px(6)};
    RECT volumeZone{b.volume.left - px(4), b.volume.top - px(6), b.volume.right + px(4), b.volume.bottom + px(6)};
    if (PtInRect(&seekZone, p)) return Part::Seek;
    if (PtInRect(&volumeZone, p)) return Part::Volume;
    return Part::None;
}
static std::wstring clock(double seconds) {
    int total = (int)(seconds + .5), h = total / 3600, m = total / 60 % 60, s = total % 60;
    wchar_t text[24];
    if (h) swprintf(text, 24, L"%d:%02d:%02d", h, m, s);
    else swprintf(text, 24, L"%d:%02d", m, s);
    return text;
}
static void seekTo(int x) {
    auto b = mediaBar();
    double fraction = std::clamp((double)(x - b.seek.left) / std::max<long>(1, b.seek.right - b.seek.left), 0.0, 1.0);
    player.seek(fraction * player.duration());
    wake();
}
static void volumeTo(int x) {
    auto b = mediaBar();
    player.setVolume((double)(x - b.volume.left) / std::max<long>(1, b.volume.right - b.volume.left));
    if (player.muted()) player.setMuted(false);
    wake();
    InvalidateRect(window, nullptr, FALSE);
}
static void drawControls(const ui::Canvas& c) {
    float s = style.s;
    auto b = mediaBar();
    c.fill(render::rect(b.whole), ui::radius::Card, render::color(style.bg, .90f)); // floating card over video
    c.stroke(render::rect(b.whole), ui::radius::Card, c.fg(ui::alpha::Border));
    float cy = (b.whole.top + b.whole.bottom) / 2.f;
    auto play = ui::pressedBox(render::rect(b.play), press.of(3), s);
    c.fill(play, ui::radius::Button, c.accent(.9f + .1f * playAmount));
    ui::pressShade(c, play, ui::radius::Button, press.of(3));
    if (player.playing()) {
        float barW = 3.2f * s;
        float barH = 12.0f * s;
        float gap = 3.5f * s;
        float pcx = (play.left + play.right) / 2.f;
        float pcy = cy;
        D2D1_RECT_F bar1 = {pcx - gap / 2.f - barW, pcy - barH / 2.f, pcx - gap / 2.f, pcy + barH / 2.f};
        D2D1_RECT_F bar2 = {pcx + gap / 2.f, pcy - barH / 2.f, pcx + gap / 2.f + barW, pcy + barH / 2.f};
        c.fill(bar1, 1.2f * s, c.onAccent());
        c.fill(bar2, 1.2f * s, c.onAccent());
    } else {
        icon(c, 0xE768, (play.left + play.right) / 2.f, cy, 14 * s, c.onAccent());
    }
    double total = player.duration(), now = player.position();
    RECT time{(LONG)(b.play.right + px(8)), (LONG)(cy - px(10)), (LONG)(b.seek.left - px(4)), (LONG)(cy + px(10))};
    c.text(clock(now), time, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.8f));
    if (b.seek.right > b.seek.left) {
        auto track = D2D1::RectF((float)b.seek.left, cy - 2 * s, (float)b.seek.right, cy + 2 * s);
        float done = total > 0 ? (float)std::clamp(now / total, 0.0, 1.0) : 0.f;
        seekState.disabled = total <= 0;
        ui::slider(c, track, done, seekState);
    }
    if (total > 0 && b.mute.left - px(4) > b.seek.right + px(8)) {
        RECT length{(LONG)(b.seek.right + px(8)), (LONG)(cy - px(10)), (LONG)(b.mute.left - px(4)), (LONG)(cy + px(10))};
        c.text(clock(total), length, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f));
    }
    float level = player.muted() ? 0.f : (float)player.volume();
    auto mute = ui::pressedBox(render::rect(b.mute), press.of(4), s);
    c.fill(mute, ui::radius::Button, c.fg(ui::alpha::Hover * muteAmount));
    ui::pressShade(c, mute, ui::radius::Button, press.of(4));
    icon(c, level <= 0.f ? 0xE74F : level < .4f ? 0xE993 : 0xE767, (b.mute.left + b.mute.right) / 2.f, cy, 15 * s, c.fg(.85f));
    auto vt = D2D1::RectF((float)b.volume.left, cy - 2 * s, (float)b.volume.right, cy + 2 * s);
    volumeState.muted = player.muted() ? 1.f : 0.f;
    ui::slider(c, vt, level, volumeState);
}
static void drawBody(const ui::Canvas& c, ID2D1RenderTarget* rt) {
    float s = style.s;
    auto body = bodyRect();
    auto box = D2D1::RectF((float)body.left, (float)body.top, (float)body.right, (float)body.bottom);
    rt->PushAxisAlignedClip(box, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    if (content.failed && content.pixels.empty()) {
        icon(c, glyphOf(content.kind), (box.left + box.right) / 2, (box.top + box.bottom) / 2 - 18 * s, 30 * s, c.fg(.45f));
        RECT note{(LONG)box.left, (LONG)((box.top + box.bottom) / 2 + 6 * s), (LONG)box.right, (LONG)box.bottom};
        c.text(content.note, note, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.6f), DWRITE_TEXT_ALIGNMENT_CENTER);
    } else if (!content.pixels.empty()) {
        if (!pictureOwner.is(rt)) {
            render::release(picture);
            pictureOwner.take(rt);
        }
        if (!picture)
            rt->CreateBitmap(D2D1::SizeU((UINT)content.width, (UINT)content.height), content.pixels.data(), (UINT)content.width * 4,
                             D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.f, 96.f), &picture);
        if (picture) {
            float boxW = box.right - box.left, boxH = box.bottom - box.top;
            int effW = (rotationAngle % 180 == 0) ? content.width : content.height;
            int effH = (rotationAngle % 180 == 0) ? content.height : content.width;
            double scale = content.thumbnail ? std::min((double)boxW / effW, (double)boxH / effH) * (zoom > 1 ? zoom : 1.0)
                                             : peek::fitScale(effW, effH, (int)boxW, (int)boxH, zoom);
            if (content.kind != Kind::Media && content.thumbnail && scale > 1.0 && zoom <= 1.0) scale = std::min(scale, 1.0);
            float rawW = (float)(content.width * scale), rawH = (float)(content.height * scale);
            float cx = (box.left + box.right) / 2.f + panX, cy = (box.top + box.bottom) / 2.f + panY;
            auto mode = scale < 1.0 ? D2D1_BITMAP_INTERPOLATION_MODE_LINEAR : D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR;
            if (rotationAngle != 0) {
                D2D1_MATRIX_3X2_F oldXf;
                rt->GetTransform(&oldXf);
                auto localDest = D2D1::RectF(-rawW / 2.f, -rawH / 2.f, rawW / 2.f, rawH / 2.f);
                auto xf = D2D1::Matrix3x2F::Rotation((float)rotationAngle, D2D1::Point2F(0.f, 0.f)) *
                          D2D1::Matrix3x2F::Translation(cx, cy);
                rt->SetTransform(xf * oldXf);
                rt->DrawBitmap(picture, localDest, std::clamp(contentAmount, 0.f, 1.f), mode);
                rt->SetTransform(oldXf);
            } else {
                auto dest = D2D1::RectF(cx - rawW / 2.f, cy - rawH / 2.f, cx + rawW / 2.f, cy + rawH / 2.f);
                if (content.kind == Kind::Pdf && !content.thumbnail) c.fill(dest, 2, D2D1::ColorF(1.f, 1.f, 1.f, std::clamp(contentAmount, 0.f, 1.f)));
                rt->DrawBitmap(picture, dest, std::clamp(contentAmount, 0.f, 1.f), mode);
            }
        }
    } else if (content.kind == Kind::Media) {
        icon(c, audioFile() ? 0xE8D6 : 0xE714, (box.left + box.right) / 2, (box.top + box.bottom) / 2 - 40 * s, 42 * s, c.fg(.4f));
        if (mediaFailed) {
            RECT note{(LONG)box.left, (LONG)((box.top + box.bottom) / 2 + 4 * s), (LONG)box.right, (LONG)box.bottom};
            c.text(either(L"Windows can't play this file here. Enter opens it in your player.", L"Windows не может проиграть этот файл здесь. Enter откроет его в вашем проигрывателе."), note, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.6f), DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    } else if (!content.lines.empty()) {
        auto face = monoFace(c.write);
        float size = 12.5f * s, lineH = 19 * s, charW = ui::measure(c.write, L"0", face, size);
        int digits = (int)std::to_wstring(content.lines.size()).size();
        float gutter = (digits + 1) * charW + 18 * s, y = box.top + 6 * s;
        int total = (int)content.lines.size(), first = std::clamp(scrollLine, 0, std::max(0, total - 1));
        for (int i = first; i < total && y < box.bottom; ++i, y += lineH) {
            RECT number{(LONG)(box.left + 8 * s), (LONG)y, (LONG)(box.left + gutter - 8 * s), (LONG)(y + lineH)};
            render::text(rt, c.write, std::to_wstring(i + 1), number, face, size, DWRITE_FONT_WEIGHT_NORMAL, render::color(ui::blend(style.bg, style.fg, 35)), DWRITE_TEXT_ALIGNMENT_TRAILING);
            const auto& line = content.lines[i];
            for (auto& span : content.spans[i]) {
                if (span.start >= line.size()) continue;
                auto part = line.substr(span.start, span.length);
                RECT r{(LONG)(box.left + gutter + span.start * charW), (LONG)y, (LONG)box.right, (LONG)(y + lineH)};
                if (r.left > box.right) break;
                render::text(rt, c.write, part, r, face, size, DWRITE_FONT_WEIGHT_NORMAL, render::color(tokenColor(span.token), std::clamp(contentAmount, 0.f, 1.f)));
            }
        }
        if (content.truncated && first + visibleLines() >= total) {
            RECT note{(LONG)(box.left + gutter), (LONG)(box.bottom - 26 * s), (LONG)box.right, (LONG)box.bottom};
            c.text(either(L"… the first 64 KB are shown", L"… показаны первые 64 КБ"), note, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.5f));
        }
    } else if (content.kind == Kind::Folder || content.kind == Kind::Archive) {
        int rows = (int)content.entries.size();
        if (rows == 0) {
            RECT note{(LONG)box.left, (LONG)((box.top + box.bottom) / 2 - 12 * s), (LONG)box.right, (LONG)box.bottom};
            c.text(either(L"The folder is empty.", L"Папка пуста."), note, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f), DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        float y = box.top + 6 * s;
        for (int i = std::clamp(scrollRow, 0, std::max(0, rows - 1)); i < rows && y < box.bottom; ++i, y += px(34)) {
            auto r = D2D1::RectF(box.left + 8 * s, y, box.right - 8 * s, y + px(34));
            ui::State state;
            const auto& e = content.entries[i];
            std::wstring detail = e.dir ? L"" : peek::sizeText(e.size, russian());
            ui::row(c, r, e.name, detail, nullptr, false, state, false, (float)px(26));
            icon(c, e.dir ? 0xE8B7 : glyphOf(peek::classify(e.name, false)), r.left + px(12) + px(8), (r.top + r.bottom) / 2, 14 * s, c.fg(.65f));
        }
    } else {
        RECT note{(LONG)box.left, (LONG)((box.top + box.bottom) / 2 - 12 * s), (LONG)box.right, (LONG)box.bottom};
        c.text(either(L"Loading…", L"Загрузка…"), note, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.5f), DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    rt->PopAxisAlignedClip();
    if (showControls()) drawControls(c);
}
static void drawContent(ID2D1RenderTarget* rt, const RECT& r) {
    (void)r;
    ui::Canvas c{rt, device.write, style};
    float s = style.s;
    float cy = px(HeaderH) / 2.f;

    // Header buttons (QuickLook layout: Pin on Left; Title in Center; Open, Maximize, Close on Right)
    auto pin = pinRect();
    auto open = openRect();
    auto maxBox = maxRect();
    auto close = closeRect();

    // 1. Pin button (Left: "Stay on Top" / "Prevent Closing")
    auto pinPressed = ui::pressedBox(render::rect(pin), press.of(2), s);
    c.fill(pinPressed, ui::radius::Button, pinned ? c.accent(0.22f + 0.08f * pinAmount) : c.fg(ui::alpha::Hover * pinAmount));
    ui::pressShade(c, pinPressed, ui::radius::Button, press.of(2));
    icon(c, pinned ? (wchar_t)0xE77A : (wchar_t)0xE718, (pin.left + pin.right) / 2.f, cy, 12.f * s, pinned ? c.accent() : c.fg(0.75f));

    // 2. Rotate button (Left: next to Pin, for images and media)
    auto rot = rotateRect();
    if (rot.right > rot.left) {
        auto rotPressed = ui::pressedBox(render::rect(rot), press.of(7), s);
        c.fill(rotPressed, ui::radius::Button, c.fg(ui::alpha::Hover * rotateAmount));
        ui::pressShade(c, rotPressed, ui::radius::Button, press.of(7));
        icon(c, 0xE7AD, (rot.left + rot.right) / 2.f, cy, 12.f * s, c.fg(0.85f));
    }

    // 3. Title (Center: clean filename, with natural dimensions for images)
    std::wstring name = content.name.empty() ? peek::leaf(currentPath) : content.name;
    std::wstring titleText;
    int effW = (rotationAngle % 180 == 0) ? content.width : content.height;
    int effH = (rotationAngle % 180 == 0) ? content.height : content.width;
    if ((content.kind == Kind::Image || content.kind == Kind::Media) && effW > 0 && effH > 0 && !(content.kind == Kind::Media && audioFile())) {
        titleText = std::to_wstring(effW) + L"×" + std::to_wstring(effH) + L": " + name;
    } else {
        titleText = name;
    }
    auto tRect = titleRect();
    if (tRect.right > tRect.left) {
        c.text(titleText, tRect, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg(0.9f), DWRITE_TEXT_ALIGNMENT_CENTER);
    }

    // 4. Open button ("Open with [App]")
    auto openPressed = ui::pressedBox(render::rect(open), press.of(1), s);
    c.fill(openPressed, ui::radius::Button, c.fg(ui::alpha::Hover * openAmount));
    c.stroke(openPressed, ui::radius::Button, c.fg(ui::alpha::Border));
    ui::pressShade(c, openPressed, ui::radius::Button, press.of(1));

    std::wstring appName = defaultAppName(currentPath);
    if (open.right - open.left > px(42) && !appName.empty()) {
        icon(c, 0xE8E5, (float)open.left + px(12), cy, 11.f * s, c.fg(0.85f));
        RECT openTextRect{open.left + px(22), open.top, open.right - px(6), open.bottom};
        c.text(appName, openTextRect, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(0.85f), DWRITE_TEXT_ALIGNMENT_LEADING);
    } else {
        icon(c, 0xE8E5, (open.left + open.right) / 2.f, cy, 12.f * s, c.fg(0.85f));
    }

    // 5. Maximize / Restore button
    auto maxPressed = ui::pressedBox(render::rect(maxBox), press.of(5), s);
    c.fill(maxPressed, ui::radius::Button, c.fg(ui::alpha::Hover * maxAmount));
    ui::pressShade(c, maxPressed, ui::radius::Button, press.of(5));
    icon(c, maximized ? (wchar_t)0xE923 : (wchar_t)0xE922, (maxBox.left + maxBox.right) / 2.f, cy, 10.f * s, c.fg(0.85f));

    // 6. Close button ('✕')
    auto closeBox = ui::pressedBox(render::rect(close), press.of(6), s);
    if (closeAmount > 0.f) {
        c.fill(closeBox, ui::radius::Button, render::color(style.danger, 0.92f * closeAmount));
    }
    ui::pressShade(c, closeBox, ui::radius::Button, press.of(6));
    icon(c, 0xE8BB, (close.left + close.right) / 2.f, cy, 10.f * s, closeAmount > 0.5f ? c.onAccent() : c.fg(0.85f));

    drawBody(c, rt);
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
// Adapts the window size to match the natural aspect ratio and dimensions of the content (like QuickLook).
static std::wstring fittedPath;
static void fitToContent(bool force) {
    if (sizing || maximized || !IsWindow(window)) return;
    if (!force && fittedPath == currentPath) return;
    fittedPath = currentPath;
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY), &mi)) return;
    int workW = (int)(mi.rcWork.right - mi.rcWork.left);
    int workH = (int)(mi.rcWork.bottom - mi.rcWork.top);
    int maxW = std::max(px(400), (int)(workW * 0.82));
    int maxH = std::max(px(240), (int)(workH * 0.82));
    int minW = px(360);
    int minH = px(220);
    int titleH = px(HeaderH);

    int targetW = panelWidth;
    int targetH = panelHeight;

    int effW = (rotationAngle % 180 == 0) ? content.width : content.height;
    int effH = (rotationAngle % 180 == 0) ? content.height : content.width;

    if ((content.kind == Kind::Image || content.kind == Kind::Media) && effW > 0 && effH > 0 && !(content.kind == Kind::Media && audioFile())) {
        double availW = maxW;
        double availH = maxH - titleH;
        double scale = std::min({1.0, availW / effW, availH / effH});
        int fitW = std::max(1, (int)std::round(effW * scale));
        int fitH = std::max(1, (int)std::round(effH * scale));
        if (fitW < minW) {
            fitW = minW;
            fitH = std::min((int)std::round(minW * ((double)effH / effW)), (int)availH);
        }
        if (fitH < minH - titleH) {
            fitH = minH - titleH;
            fitW = std::min((int)std::round((minH - titleH) * ((double)effW / effH)), (int)availW);
        }
        targetW = std::clamp(fitW, minW, maxW);
        targetH = std::clamp(fitH + titleH, minH, maxH);
    } else if (content.kind == Kind::Media && audioFile()) {
        targetW = std::clamp(px(560), minW, maxW);
        targetH = std::clamp(px(260), minH, maxH);
    } else if (content.kind == Kind::Pdf) {
        targetW = std::clamp(px(720), minW, maxW);
        targetH = std::clamp(px(800), minH, maxH);
    } else if (content.kind == Kind::Document) {
        targetW = std::clamp(px(760), minW, maxW);
        targetH = std::clamp(px(600), minH, maxH);
    } else if (content.kind == Kind::Text) {
        targetW = std::clamp(px(760), minW, maxW);
        targetH = std::clamp(px(520), minH, maxH);
    } else if (content.kind == Kind::Folder || content.kind == Kind::Archive) {
        targetW = std::clamp(px(640), minW, maxW);
        targetH = std::clamp(px(460), minH, maxH);
    } else {
        targetW = std::clamp(px(600), minW, maxW);
        targetH = std::clamp(px(420), minH, maxH);
    }

    if (!force && targetW == panelWidth && targetH == panelHeight) return;

    int cx = placement.x + panelWidth / 2;
    int cy = placement.y + panelHeight / 2;
    int newX = cx - targetW / 2;
    int newY = cy - targetH / 2;
    newX = std::clamp(newX, (int)mi.rcWork.left + px(12), (int)mi.rcWork.right - targetW - px(12));
    newY = std::clamp(newY, (int)mi.rcWork.top + px(12), (int)mi.rcWork.bottom - targetH - px(12));

    panelWidth = targetW;
    panelHeight = targetH;
    placement.x = newX;
    placement.y = newY;
    frameShown = flyouts::Shown{};
    applyGeometry();
}
static void tick() {
    double now = nowMs();
    float dt = lastTick ? (float)std::min((now - lastTick) / 1000.0, .05) : .016f;
    lastTick = now;
    bool busy = ui::popupMoving(openedAt, closingAt, closing, now);
    if (player.active()) {
        std::vector<uint32_t> pixels;
        int w = 0, h = 0;
        if (player.frame(pixels, w, h)) {
            bool firstFrame = content.pixels.empty() || content.thumbnail;
            content.pixels = std::move(pixels);
            content.width = w;
            content.height = h;
            content.thumbnail = false;
            render::release(picture);
            if (firstFrame) fitToContent(true);
        }
        busy |= player.playing() || seekDrag;
    }
    busy |= ui::approach(openAmount, openHot ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= ui::approach(pinAmount, pinHot ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= ui::approach(maxAmount, maxHot ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= ui::approach(closeAmount, closeHot ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= ui::approach(rotateAmount, rotateHot ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= ui::approach(playAmount, playHot ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= ui::approach(muteAmount, muteHot ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= seekState.animate(dt, seekHot, seekDrag);
    busy |= volumeState.animate(dt, volumeHot, volumeDrag);
    busy |= ui::approach(contentAmount, 1.f, dt, ui::time::Base);
    busy |= press.step(dt, ui::reducedMotion());
    if (!sizing) applyGeometry();
    InvalidateRect(window, nullptr, FALSE);
    if (ui::popupGone(openedAt, closingAt, closing, now)) {
        DestroyWindow(window);
        return;
    }
    if (!busy) {
        frames.enable(false);
        lastTick = 0;
    }
}
// ---- Actions and input ----------------------------------------------------------------------------------------------------
static void openCurrent() {
    if (currentPath.empty()) return;
    // through Explorer when it runs, so the opened program is not our child (explorer_launch.hpp)
    if (!launchNow(nullptr, currentPath)) ShellExecuteW(nullptr, L"open", currentPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    startClose();
}
static void copyPath() {
    if (currentPath.empty() || !OpenClipboard(window)) return;
    EmptyClipboard();
    if (HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (currentPath.size() + 1) * sizeof(wchar_t))) {
        if (auto p = (wchar_t*)GlobalLock(h)) {
            memcpy(p, currentPath.c_str(), (currentPath.size() + 1) * sizeof(wchar_t));
            GlobalUnlock(h);
            if (!SetClipboardData(CF_UNICODETEXT, h)) GlobalFree(h);
        } else
            GlobalFree(h);
    }
    CloseClipboard();
}
static void scrollBy(int lines) {
    if (content.kind == Kind::Pdf && content.pages > 1) { // arrows turn the pages
        UINT32 target = (UINT32)std::clamp<long long>((long long)content.page + (lines > 0 ? 1 : -1) * std::max(1, std::abs(lines) > 50 ? 1000000 : 1), 0, (long long)content.pages - 1);
        if (target != content.page) {
            pdfPage = target;
            zoom = 1.0;
            panX = panY = 0.f;
            requestLoad(currentPath);
        }
        return;
    }
    if (!content.lines.empty()) scrollLine = std::clamp(scrollLine + lines, 0, std::max(0, (int)content.lines.size() - 1));
    else if (content.kind == Kind::Folder || content.kind == Kind::Archive) scrollRow = std::clamp(scrollRow + lines, 0, std::max(0, (int)content.entries.size() - 1));
    InvalidateRect(window, nullptr, FALSE);
}
static void zoomBy(double factor) {
    if (content.pixels.empty()) return;
    zoom = std::clamp(zoom * factor, 0.25, 8.0);
    if (zoom <= 1.0) panX = panY = 0.f;
    InvalidateRect(window, nullptr, FALSE);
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
                tick();
            }
            return 0;
        case WM_LOADED: {
            std::lock_guard<std::mutex> guard(lock);
            if (haveReady) {
                content = std::move(ready);
                haveReady = false;
                render::release(picture);
                pictureOwner = {};
                if (content.kind == Kind::Media && !content.failed) {
                    mediaPending = player.open(currentPath, w, WM_MEDIA, !audioFile());
                    mediaFailed = !mediaPending;
                }
                contentAmount = ui::reducedMotion() ? 1.f : 0.f;
                fitToContent(true);
                wake();
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MEDIA: {
            if (a == MF_MEDIA_ENGINE_EVENT_CANPLAY && mediaPending) {
                mediaPending = false;
                player.play();
            } else if (a == MF_MEDIA_ENGINE_EVENT_ERROR)
                mediaFailed = true;
            wake();
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        }
        case WM_COPYDATA: { // a second start: the same file closes the window, another one switches to it
            auto data = (COPYDATASTRUCT*)b;
            if (data && data->lpData && data->cbData >= sizeof(wchar_t)) {
                std::wstring path((const wchar_t*)data->lpData, data->cbData / sizeof(wchar_t));
                while (!path.empty() && path.back() == L'\0') path.pop_back();
                if (!_wcsicmp(path.c_str(), currentPath.c_str())) startClose();
                else if (!path.empty()) show(path);
            }
            return TRUE;
        }
        case WM_MOUSEMOVE: {
            POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            auto close = closeRect();
            auto maxBox = maxRect();
            auto pinBox = pinRect();
            auto rotBox = rotateRect();
            auto open = openRect();
            bool overClose = PtInRect(&close, p) != 0;
            bool overMax = PtInRect(&maxBox, p) != 0;
            bool overPin = PtInRect(&pinBox, p) != 0;
            bool overRot = (rotBox.right > rotBox.left) && (PtInRect(&rotBox, p) != 0);
            bool overOpen = PtInRect(&open, p) != 0;
            if (overClose != closeHot || overMax != maxHot || overPin != pinHot || overRot != rotateHot || overOpen != openHot) {
                closeHot = overClose; maxHot = overMax; pinHot = overPin; rotateHot = overRot; openHot = overOpen;
                wake();
            }
            bool overPlay = partAt(p) == Part::Play;
            if (overPlay != playHot) {
                playHot = overPlay;
                wake();
            }
            bool overMute = partAt(p) == Part::Mute, overSeek = partAt(p) == Part::Seek, overVolume = partAt(p) == Part::Volume;
            if (muteHot != overMute || seekHot != overSeek || volumeHot != overVolume) {
                muteHot = overMute; seekHot = overSeek; volumeHot = overVolume;
                wake();
            }
            if (seekDrag) seekTo(p.x);
            if (volumeDrag) volumeTo(p.x);
            if (dragging && (a & MK_LBUTTON)) {
                panX += (float)(p.x - dragFrom.x);
                panY += (float)(p.y - dragFrom.y);
                dragFrom = p;
                InvalidateRect(w, nullptr, FALSE);
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            closeHot = maxHot = pinHot = rotateHot = openHot = playHot = false;
            muteHot = seekHot = volumeHot = false;
            press.up();
            wake();
            return 0;
        case WM_LBUTTONDOWN: {
            POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            auto close = closeRect();
            auto maxBox = maxRect();
            auto pinBox = pinRect();
            auto rotBox = rotateRect();
            auto open = openRect();
            auto part = partAt(p);
            if (PtInRect(&close, p)) {
                press.down(6);
                SetCapture(w);
                wake();
            } else if (PtInRect(&maxBox, p)) {
                press.down(5);
                SetCapture(w);
                wake();
            } else if (PtInRect(&pinBox, p)) {
                press.down(2);
                SetCapture(w);
                wake();
            } else if (rotBox.right > rotBox.left && PtInRect(&rotBox, p)) {
                press.down(7);
                SetCapture(w);
                wake();
            } else if (PtInRect(&open, p)) {
                press.down(1);
                SetCapture(w);
                wake();
            } else if (part == Part::Play) {
                press.down(3);
                SetCapture(w);
                wake();
            } else if (part == Part::Mute) {
                press.down(4);
                SetCapture(w);
                wake();
            } else if (part == Part::Seek) {
                seekDrag = true;
                SetCapture(w);
                seekTo(p.x);
            } else if (part == Part::Volume) {
                volumeDrag = true;
                SetCapture(w);
                volumeTo(p.x);
            } else if (RECT barRect = mediaBar().whole; showControls() && content.pixels.size() && !PtInRect(&barRect, p) && p.y > px(HeaderH) && p.y < panelHeight) {
                player.toggle(); // a click on the picture
                wake();
            } else if (zoom > 1.0 && !content.pixels.empty()) {
                dragging = true;
                dragFrom = p;
                SetCapture(w);
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            bool held = press.held; // ReleaseCapture lets go of the press at once: read it first
            int key = press.key;
            press.up();
            if (volumeDrag) saveAudio(); // the level is kept for the next preview
            dragging = seekDrag = volumeDrag = false;
            if (GetCapture() == w) ReleaseCapture();
            wake();
            auto close = closeRect();
            auto maxBox = maxRect();
            auto pin = pinRect();
            auto rot = rotateRect();
            auto open = openRect();
            if (held && key == 6 && PtInRect(&close, p)) startClose();
            if (held && key == 5 && PtInRect(&maxBox, p)) toggleMaximize();
            if (held && key == 2 && PtInRect(&pin, p)) setPinned(!pinned);
            if (held && key == 7 && rot.right > rot.left && PtInRect(&rot, p)) rotateBy(90);
            if (held && key == 1 && PtInRect(&open, p)) openCurrent();
            if (held && key == 3 && partAt(p) == Part::Play) player.toggle();
            if (held && key == 4 && partAt(p) == Part::Mute) { player.setMuted(!player.muted()); saveAudio(); }
            return 0;
        }
        case WM_CAPTURECHANGED:
            press.up();
            if (volumeDrag) saveAudio();
            dragging = seekDrag = volumeDrag = false;
            wake();
            return 0;
        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(a);
            if (showControls() && !(GET_KEYSTATE_WPARAM(a) & MK_CONTROL)) {
                changeVolume(delta > 0 ? 0.05 : -0.05);
            } else if ((GET_KEYSTATE_WPARAM(a) & MK_CONTROL) && !content.pixels.empty()) {
                zoomBy(delta > 0 ? 1.15 : 1 / 1.15);
            } else {
                scrollBy(delta > 0 ? -3 : 3);
            }
            return 0;
        }
        case WM_KEYDOWN: {
            bool ctrl = GetKeyState(VK_CONTROL) < 0;
            switch (a) {
                case VK_ESCAPE:
                case VK_SPACE: startClose(); break;
                case 'P':
                    if (a == closeKey) startClose();
                    else setPinned(!pinned);
                    InvalidateRect(w, nullptr, FALSE);
                    break;
                case 'R':
                    if (GetKeyState(VK_SHIFT) < 0) rotateBy(-90);
                    else rotateBy(90);
                    break;
                case 'F':
                case VK_F11:
                    toggleMaximize();
                    break;
                case VK_RETURN: openCurrent(); break;
                case VK_LEFT: step(-1); break;
                case VK_RIGHT: step(1); break;
                case VK_UP:
                    if (ctrl && showControls()) changeVolume(.05);
                    else step(-1);
                    break;
                case VK_DOWN:
                    if (ctrl && showControls()) changeVolume(-.05);
                    else step(1);
                    break;
                case 'K':
                    if (showControls()) player.toggle(), wake();
                    break;
                case 'J':
                    if (showControls()) player.seek(player.position() - (GetKeyState(VK_SHIFT) < 0 ? 30 : 5)), wake();
                    break;
                case 'L':
                    if (showControls()) player.seek(player.position() + (GetKeyState(VK_SHIFT) < 0 ? 30 : 5)), wake();
                    break;
                case 'M':
                    if (showControls()) player.setMuted(!player.muted()), saveAudio(), InvalidateRect(w, nullptr, FALSE);
                    break;
                case VK_PRIOR: scrollBy(-(content.lines.empty() ? visibleRows() : visibleLines()) + 1); break;
                case VK_NEXT: scrollBy((content.lines.empty() ? visibleRows() : visibleLines()) - 1); break;
                case VK_HOME: scrollBy(-100000); break;
                case VK_END: scrollBy(100000); break;
                case VK_ADD:
                case VK_OEM_PLUS: zoomBy(1.25); break;
                case VK_SUBTRACT:
                case VK_OEM_MINUS: zoomBy(0.8); break;
                case '0': zoom = 1.0; panX = panY = 0.f; InvalidateRect(w, nullptr, FALSE); break;
                case 'C':
                    if (ctrl) copyPath();
                    break;
            }
            return 0;
        }
        case WM_ACTIVATE:
            if (LOWORD(a) == WA_INACTIVE) {
                if (activated && !pinned) startClose(); // a pinned preview stays where it is
            } else
                activated = true;
            return 0;
        case WM_MOUSEACTIVATE: return MA_ACTIVATE;
        case WM_NCCALCSIZE:
            if (a) return 0; // no frame: the whole window is the client area, the thick frame only gives the resize borders
            break;
        case WM_NCHITTEST: {
            POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            RECT r;
            GetWindowRect(w, &r);
            if (!maximized) {
                int edge = px(6);
                bool left = p.x < r.left + edge, right = p.x >= r.right - edge, top = p.y < r.top + edge, bottom = p.y >= r.bottom - edge;
                if (top && left) return HTTOPLEFT;
                if (top && right) return HTTOPRIGHT;
                if (bottom && left) return HTBOTTOMLEFT;
                if (bottom && right) return HTBOTTOMRIGHT;
                if (left) return HTLEFT;
                if (right) return HTRIGHT;
                if (top) return HTTOP;
                if (bottom) return HTBOTTOM;
            }
            POINT inside{p.x - r.left, p.y - r.top};
            auto close = closeRect();
            auto maxBox = maxRect();
            auto pin = pinRect();
            auto open = openRect();
            if (inside.y < px(HeaderH) && !PtInRect(&close, inside) && !PtInRect(&maxBox, inside) && !PtInRect(&pin, inside) && !PtInRect(&open, inside)) {
                return HTCAPTION; // the header drags the window
            }
            return HTCLIENT;
        }
        case WM_NCLBUTTONDBLCLK: {
            POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            RECT r;
            GetWindowRect(w, &r);
            POINT inside{p.x - r.left, p.y - r.top};
            auto close = closeRect();
            auto maxBox = maxRect();
            auto pin = pinRect();
            auto open = openRect();
            if (inside.y < px(HeaderH) && !PtInRect(&close, inside) && !PtInRect(&maxBox, inside) && !PtInRect(&pin, inside) && !PtInRect(&open, inside)) {
                toggleMaximize();
            }
            return 0;
        }
        case WM_GETMINMAXINFO: {
            auto info = (MINMAXINFO*)b;
            info->ptMinTrackSize.x = px(400);
            info->ptMinTrackSize.y = px(220);
            return 0;
        }
        case WM_SIZE:
            if (a != SIZE_MINIMIZED) {
                panelWidth = LOWORD(b);
                panelHeight = HIWORD(b);
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        case WM_ENTERSIZEMOVE:
            sizing = true;
            return 0;
        case WM_EXITSIZEMOVE: {
            sizing = false;
            RECT r;
            GetWindowRect(w, &r);
            placement.x = r.left;
            placement.y = r.top;
            panelWidth = r.right - r.left;
            panelHeight = r.bottom - r.top;
            frameShown = flyouts::Shown{}; // what was given to Windows is stale now
            writeConfigValue(configPath.c_str(), L"peek", L"width", std::to_wstring(MulDiv(panelWidth, 96, dpi)).c_str());
            writeConfigValue(configPath.c_str(), L"peek", L"height", std::to_wstring(MulDiv(panelHeight, 96, dpi)).c_str());
            return 0;
        }
        case WM_CLOSE: startClose(); return 0;
        case WM_DESTROY:
            player.close();
            frames.stop();
            flyout.detach();
            render::release(picture);
            render::release(target.target);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(w, message, a, b);
}
// ---- Windows Explorer ------------------------------------------------------------------------------------------------------
static std::wstring firstSelected(IShellView* view) {
    std::wstring path;
    IFolderView* folder = nullptr;
    if (FAILED(view->QueryInterface(IID_PPV_ARGS(&folder)))) return path;
    IShellItemArray* items = nullptr;
    if (SUCCEEDED(folder->Items(SVGIO_SELECTION, IID_PPV_ARGS(&items))) && items) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(items->GetItemAt(0, &item)) && item) {
            PWSTR name = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &name)) && name) path = name;
            CoTaskMemFree(name);
            item->Release();
        }
        items->Release();
    }
    folder->Release();
    return path;
}
static std::wstring viewSelection(IDispatch* dispatch, HWND focus) {
    std::wstring path;
    IServiceProvider* services = nullptr;
    if (FAILED(dispatch->QueryInterface(IID_PPV_ARGS(&services)))) return path;
    IShellBrowser* browser = nullptr;
    if (SUCCEEDED(services->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser))) && browser) {
        IShellView* view = nullptr;
        if (SUCCEEDED(browser->QueryActiveShellView(&view)) && view) {
            HWND viewWindow = nullptr;
            // Tabs of one Explorer window share its top-level window: the tab that owns the focused control is the one.
            if (SUCCEEDED(view->GetWindow(&viewWindow)) && viewWindow && (viewWindow == focus || IsChild(viewWindow, focus))) path = firstSelected(view);
            view->Release();
        }
        browser->Release();
    }
    services->Release();
    return path;
}
static std::wstring explorerSelection(HWND top, HWND focus) {
    std::wstring path;
    IShellWindows* shell = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&shell)))) return path;
    wchar_t cls[64]{};
    GetClassNameW(top, cls, 64);
    if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW")) { // the desktop
        VARIANT location, root;
        VariantInit(&location);
        VariantInit(&root);
        location.vt = VT_I4;
        location.lVal = CSIDL_DESKTOP;
        long found = 0;
        IDispatch* dispatch = nullptr;
        if (SUCCEEDED(shell->FindWindowSW(&location, &root, SWC_DESKTOP, &found, SWFO_NEEDDISPATCH, &dispatch)) && dispatch) {
            path = viewSelection(dispatch, focus);
            dispatch->Release();
        }
    } else {
        long count = 0;
        shell->get_Count(&count);
        for (long i = 0; i < count && path.empty(); ++i) {
            VARIANT index;
            VariantInit(&index);
            index.vt = VT_I4;
            index.lVal = i;
            IDispatch* dispatch = nullptr;
            if (FAILED(shell->Item(index, &dispatch)) || !dispatch) continue;
            IWebBrowser2* browser = nullptr;
            if (SUCCEEDED(dispatch->QueryInterface(IID_PPV_ARGS(&browser)))) {
                SHANDLE_PTR handle = 0;
                if (SUCCEEDED(browser->get_HWND(&handle)) && (HWND)handle == top) path = viewSelection(dispatch, focus);
                browser->Release();
            }
            dispatch->Release();
        }
    }
    shell->Release();
    return path;
}
// The file manager follows the preview: the item that is shown is selected there, so closing the preview leaves the selection where
// the user browsed to. Explorer is asked on a thread of its own (a stalled Explorer must not stall the preview).
static void selectInExplorer(HWND top, HWND focus, std::wstring path) {
    auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IShellWindows* shell = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&shell)))) {
        auto trySelect = [&](IDispatch* dispatch) {
            IServiceProvider* services = nullptr;
            bool done = false;
            if (SUCCEEDED(dispatch->QueryInterface(IID_PPV_ARGS(&services)))) {
                IShellBrowser* browser = nullptr;
                if (SUCCEEDED(services->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser))) && browser) {
                    IShellView* view = nullptr;
                    HWND viewWindow = nullptr;
                    if (SUCCEEDED(browser->QueryActiveShellView(&view)) && view) {
                        if (SUCCEEDED(view->GetWindow(&viewWindow)) && viewWindow && (viewWindow == focus || IsChild(viewWindow, focus))) {
                            PIDLIST_ABSOLUTE full = nullptr;
                            if (SUCCEEDED(SHParseDisplayName(path.c_str(), nullptr, &full, 0, nullptr)) && full) {
                                if (auto child = ILFindLastID(full))
                                    done = SUCCEEDED(view->SelectItem(child, SVSI_SELECT | SVSI_DESELECTOTHERS | SVSI_ENSUREVISIBLE | SVSI_FOCUSED));
                                CoTaskMemFree(full);
                            }
                        }
                        view->Release();
                    }
                    browser->Release();
                }
                services->Release();
            }
            return done;
        };
        wchar_t cls[64]{};
        GetClassNameW(top, cls, 64);
        if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW")) {
            VARIANT location, root;
            VariantInit(&location);
            VariantInit(&root);
            location.vt = VT_I4;
            location.lVal = CSIDL_DESKTOP;
            long found = 0;
            IDispatch* dispatch = nullptr;
            if (SUCCEEDED(shell->FindWindowSW(&location, &root, SWC_DESKTOP, &found, SWFO_NEEDDISPATCH, &dispatch)) && dispatch) {
                trySelect(dispatch);
                dispatch->Release();
            }
        } else {
            long count = 0;
            shell->get_Count(&count);
            for (long i = 0; i < count; ++i) {
                VARIANT index;
                VariantInit(&index);
                index.vt = VT_I4;
                index.lVal = i;
                IDispatch* dispatch = nullptr;
                if (FAILED(shell->Item(index, &dispatch)) || !dispatch) continue;
                bool done = false;
                IWebBrowser2* browser = nullptr;
                if (SUCCEEDED(dispatch->QueryInterface(IID_PPV_ARGS(&browser)))) {
                    SHANDLE_PTR handle = 0;
                    if (SUCCEEDED(browser->get_HWND(&handle)) && (HWND)handle == top) done = trySelect(dispatch);
                    browser->Release();
                }
                dispatch->Release();
                if (done) break;
            }
        }
        shell->Release();
    }
    if (SUCCEEDED(com)) CoUninitialize();
}
static void followInFileManager(const std::wstring& path) {
    if (firstShow) {
        firstShow = false; // the file that was asked for is already the selected one
        return;
    }
    if (ownerFiles && IsWindow(ownerFiles)) {
        COPYDATASTRUCT data{0x4B454550 /* "PEEK" */, (DWORD)((path.size() + 1) * sizeof(wchar_t)), (PVOID)path.c_str()};
        DWORD_PTR result = 0;
        SendMessageTimeoutW(ownerFiles, WM_COPYDATA, (WPARAM)window, (LPARAM)&data, SMTO_ABORTIFHUNG, 300, &result);
    } else if (explorerWindow && IsWindow(explorerWindow)) {
        std::thread(selectInExplorer, explorerWindow, explorerFocus ? explorerFocus : explorerWindow, path).detach();
    }
}
static bool sendToOpenWindow(const std::wstring& path) {
    HWND open = nullptr;
    for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, PeekClass, nullptr)) != nullptr;)
        if (!GetPropW(w, L"NotNow.PeekPinned")) {
            open = w;
            break;
        }
    if (!open) return false;
    COPYDATASTRUCT data{1, (DWORD)((path.size() + 1) * sizeof(wchar_t)), (PVOID)path.c_str()};
    // never a plain SendMessage: a busy or hung viewer would hold this process (the hotkey) for seconds; on a timeout a new window opens
    DWORD_PTR result = 0;
    return SendMessageTimeoutW(open, WM_COPYDATA, 0, (LPARAM)&data, SMTO_ABORTIFHUNG | SMTO_NORMAL, 400, &result) != 0;
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    crash::install(L"NotNowPeek", &configPath);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t path[32768];
    GetModuleFileNameW(nullptr, path, 32768);
    configPath = path;
    configPath.resize(configPath.find_last_of(L"\\/"));
    configPath += L"\\notnow.ini";
    std::wstring file;
    bool fromExplorer = false;
    HWND top = nullptr, focus = nullptr;
    int argc = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (args) {
        for (int i = 1; i < argc; ++i) {
            if (!wcscmp(args[i], L"--config") && i + 1 < argc) configPath = args[++i];
            else if (!wcscmp(args[i], L"--path") && i + 1 < argc) file = args[++i];
            else if (!wcscmp(args[i], L"--explorer")) fromExplorer = true;
            else if (!wcscmp(args[i], L"--owner") && i + 1 < argc) ownerFiles = (HWND)(UINT_PTR)_wcstoui64(args[++i], nullptr, 10);
            else if (!wcscmp(args[i], L"--hwnd") && i + 1 < argc) top = (HWND)(UINT_PTR)_wcstoui64(args[++i], nullptr, 10);
            else if (!wcscmp(args[i], L"--focus") && i + 1 < argc) focus = (HWND)(UINT_PTR)_wcstoui64(args[++i], nullptr, 10);
        }
        LocalFree(args);
    }
    crash::testFault();
    if (fromExplorer) {
        if (!top || !IsWindow(top)) return 0;
        file = explorerSelection(top, focus ? focus : top);
        explorerWindow = top;
        explorerFocus = focus;
    }
    if (file.empty()) {
        if (fromExplorer) {
            for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, PeekClass, nullptr)) != nullptr;) {
                if (!GetPropW(w, L"NotNow.PeekPinned")) {
                    PostMessageW(w, WM_CLOSE, 0, 0);
                    break;
                }
            }
        }
        if (SUCCEEDED(com)) CoUninitialize();
        return 0; // nothing is selected
    }
    if (sendToOpenWindow(file)) {
        if (SUCCEEDED(com)) CoUninitialize();
        return 0;
    }
    tr::setLanguage(ini(configPath.c_str(), L"ui", L"language", L"auto"));
    {
        UINT mods = 0, vk = 0;
        if (parseHotkey(ini(configPath.c_str(), L"keys", L"peek", L"Space"), mods, vk) && (mods & ~(UINT)MOD_NOREPEAT) == 0) closeKey = vk;
    }
    target.software = true;
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = PeekClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)); // the program's own icon in the title bar, taskbar and Alt+Tab
    RegisterClassW(&wc);
    bool glassOn = glass::Flyout::want(configPath.c_str()) && device.ready();
    // Made on the monitor of the file manager, so the window's scale is that monitor's and not the primary one's.
    MONITORINFO home{sizeof(home)};
    GetMonitorInfoW(MonitorFromWindow(explorerWindow ? explorerWindow : GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY), &home);
    window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | (glassOn ? WS_EX_NOREDIRECTIONBITMAP : WS_EX_LAYERED), PeekClass,
                             tr::pick(L"NotNow Shell — preview", L"NotNow Shell — предпросмотр"), WS_POPUP | WS_THICKFRAME, home.rcMonitor.left, home.rcMonitor.top, 100, 100, nullptr, nullptr, instance, nullptr);
    if (!window) {
        if (SUCCEEDED(com)) CoUninitialize();
        return 1;
    }
    dpi = GetDpiForWindow(window);
    style.init(configPath.c_str(), dpi);
    if (glassOn) flyout.enable(window, style.bg);
    panelWidth = px(700);
    panelHeight = px(540);
    {
        // the size the user last gave the window, and the volume they last chose
        int savedW = (int)GetPrivateProfileIntW(L"peek", L"width", 700, configPath.c_str()), savedH = (int)GetPrivateProfileIntW(L"peek", L"height", 540, configPath.c_str());
        panelWidth = px(std::clamp(savedW, 480, 4000));
        panelHeight = px(std::clamp(savedH, 340, 3000));
        player.setVolume(GetPrivateProfileIntW(L"peek", L"volume", 80, configPath.c_str()) / 100.0);
        player.setMuted(GetPrivateProfileIntW(L"peek", L"muted", 0, configPath.c_str()) != 0);
    }
    DWORD corner = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(window, 33, &corner, sizeof(corner));
    COLORREF border = ui::blend(style.bg, style.fg, (int)(ui::alpha::Border * 100));
    if (!glassOn) DwmSetWindowAttribute(window, 34, &border, sizeof(border));
    // in the middle of the monitor the file manager is on
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(explorerWindow ? explorerWindow : GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY), &mi);
    panelWidth = std::min<int>(panelWidth, (int)(mi.rcWork.right - mi.rcWork.left) - px(24));
    panelHeight = std::min<int>(panelHeight, (int)(mi.rcWork.bottom - mi.rcWork.top) - px(24));
    placement.anchoredTop = true;
    placement.x = mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - panelWidth) / 2;
    placement.y = mi.rcWork.top + std::max<int>(px(12), ((mi.rcWork.bottom - mi.rcWork.top) - panelHeight) / 2);
    content.path = file;
    content.name = peek::leaf(file);
    show(file);
    content = load(file, 0);
    fitToContent(true);
    openedAt = nowMs();
    applyGeometry();
    ShowWindow(window, SW_SHOWNA);
    SetForegroundWindow(window);
    wake();
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (SUCCEEDED(com)) CoUninitialize();
    return 0;
}
