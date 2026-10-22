#include <winsock2.h>
#include "common.hpp"
#include "paths.hpp"
#include "strings.hpp"
#include "ui_kit.hpp"
#include "vsync.hpp"
#include "peek_model.hpp"
#include "files_preview.hpp"
#include "pdf_render.hpp"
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
//   ShellarchyPeek.exe --path <file or folder>                      the Space key of ShellarchyFiles
//   ShellarchyPeek.exe --explorer --hwnd <window> --focus <control>  the Space key in Windows Explorer / on the desktop (the launcher
//                                                                   module's keyboard hook starts it; the selected item is asked
//                                                                   from the shell window it names)
// Pictures (WIC), text and code (first 64 KB, light colouring), folders (their content), and everything else (PDF, video, Office,
// archives ...) as the picture the Windows shell makes for the file. Left / Right step through the files next to it, Enter opens
// it, Space or Esc leaves. A second start with the same file closes the window, with another one switches to it.
static std::wstring configPath;
static const wchar_t* PeekClass = L"Shellarchy.Peek";
enum : UINT { WM_LOADED = WM_APP + 4 };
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
static HWND window, explorerWindow;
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
static bool closing = false, activated = false, openHot = false;
static double openedAt = 0, closingAt = 0, lastTick = 0;
static float openAmount = 0.f, contentAmount = 1.f;
static Content content;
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
static int px(int n) { return MulDiv(n, dpi, 96); }
static double nowMs() { return vsync::nowMs(); }
constexpr int HeaderH = 64, FooterH = 40, Pad = 16;
static bool russian() { return tr::russian(); }
static std::wstring either(const wchar_t* english, const wchar_t* russianText) { return russian() ? russianText : english; }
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
static RECT bodyRect() { return RECT{0, px(HeaderH), panelWidth, panelHeight - px(FooterH)}; }
static RECT openRect() {
    int w = px(96), h = px(32);
    return RECT{panelWidth - px(Pad) - w, (px(HeaderH) - h) / 2, panelWidth - px(Pad), (px(HeaderH) - h) / 2 + h};
}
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
static bool decodeFile(const std::wstring& path, Content& out) {
    IWICImagingFactory* factory = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    IWICFormatConverter* converter = nullptr;
    HRESULT code = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (SUCCEEDED(code)) code = factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder);
    if (SUCCEEDED(code)) code = decoder->GetFrame(0, &frame);
    UINT w = 0, h = 0;
    if (SUCCEEDED(code)) code = frame->GetSize(&w, &h);
    if (SUCCEEDED(code) && (!w || !h || (uint64_t)w * h > 120000000ull)) code = E_INVALIDARG;
    UINT shownW = w, shownH = h;
    if (SUCCEEDED(code)) {
        double scale = std::min(1.0, 2560.0 / std::max(w, h));
        shownW = std::max(1U, (UINT)(w * scale));
        shownH = std::max(1U, (UINT)(h * scale));
        code = factory->CreateBitmapScaler(&scaler);
    }
    if (SUCCEEDED(code)) code = scaler->Initialize(frame, shownW, shownH, WICBitmapInterpolationModeFant);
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
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (factory) factory->Release();
    return SUCCEEDED(code);
}
// The picture the shell makes for any file (PDF first page, video frame, Office document, archive icon ...).
static bool shellPicture(const std::wstring& path, Content& out) {
    IShellItemImageFactory* factory = nullptr;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&factory)))) return false;
    HBITMAP bitmap = nullptr;
    HRESULT hr = factory->GetImage(SIZE{1024, 1024}, SIIGBF_BIGGERSIZEOK, &bitmap);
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
        }
    }
    DeleteObject(bitmap);
    return ok;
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
        extra = peek::filesText(files, russian()) + (folders ? L" · " + peek::countText(folders, russian(), L"папка", L"папки", L"папок", L"folder", L"folders") : L"") + L" · " + peek::sizeText(total, russian());
    } else if (c.kind == Kind::Image) {
        if (!decodeFile(path, c) && !shellPicture(path, c)) {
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
        if (decoded.kind != filepreview::Kind::Text) {
            c.failed = true;
            c.note = either(L"This file has no readable text.", L"В этом файле нет читаемого текста.");
            if (shellPicture(path, c)) { c.failed = false; c.note.clear(); }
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
            extra = std::to_wstring(c.lines.size()) + either(c.truncated ? L"+ lines" : L" lines", c.truncated ? L"+ строк" : L" строк") + L" · " + peek::sizeText(size, russian());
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
static void show(const std::wstring& path) {
    currentPath = path;
    if (window) SetWindowTextW(window, (std::wstring(L"Shellarchy — ") + peek::leaf(path)).c_str());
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
        case Kind::Media: return 0xE714;
        case Kind::Archive: return 0xF012;
        default: return 0xE8A5;
    }
}
static COLORREF warm() { return skin::isLight(style.bg) ? RGB(168, 96, 20) : RGB(224, 170, 98); }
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
    static const wchar_t* chosen = nullptr;
    if (chosen) return chosen;
    chosen = L"Consolas";
    IDWriteFontCollection* fonts = nullptr;
    if (SUCCEEDED(write->GetSystemFontCollection(&fonts, FALSE))) {
        BOOL found = FALSE;
        UINT32 index = 0;
        if (SUCCEEDED(fonts->FindFamilyName(L"Cascadia Mono", &index, &found)) && found) chosen = L"Cascadia Mono";
        fonts->Release();
    }
    return chosen;
}
static int visibleLines() {
    float s = style.s;
    return std::max(1, (int)((bodyRect().bottom - bodyRect().top - 16 * s) / (19 * s)));
}
static int visibleRows() { return std::max<int>(1, (int)(bodyRect().bottom - bodyRect().top - px(16)) / px(34)); }
static void drawBody(const ui::Canvas& c, ID2D1RenderTarget* rt) {
    float s = style.s;
    auto body = bodyRect();
    auto box = D2D1::RectF((float)body.left, (float)body.top, (float)body.right, (float)body.bottom);
    c.fill(box, 0, render::color(ui::blend(style.bg, style.fg, 4), 1.f));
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
            float boxW = box.right - box.left - 2 * Pad * s, boxH = box.bottom - box.top - 2 * Pad * s;
            double scale = content.thumbnail ? std::min(boxW / content.width, boxH / content.height) * (zoom > 1 ? zoom : 1.0)
                                             : peek::fitScale(content.width, content.height, (int)boxW, (int)boxH, zoom);
            if (content.thumbnail && scale > 1.0 && zoom <= 1.0) scale = std::min(scale, 1.0); // a shell thumbnail is not blown up
            float w = (float)(content.width * scale), h = (float)(content.height * scale);
            float cx = (box.left + box.right) / 2 + panX, cy = (box.top + box.bottom) / 2 + panY;
            auto dest = D2D1::RectF(cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2);
            if (content.kind == Kind::Pdf && !content.thumbnail) c.fill(dest, 2, D2D1::ColorF(1.f, 1.f, 1.f, std::clamp(contentAmount, 0.f, 1.f))); // a page is white paper
            rt->DrawBitmap(picture, dest, std::clamp(contentAmount, 0.f, 1.f), scale < 1.0 ? D2D1_BITMAP_INTERPOLATION_MODE_LINEAR : D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
        }
    } else if (content.kind == Kind::Text && !content.lines.empty()) {
        auto face = monoFace(c.write);
        float size = 12.5f * s, lineH = 19 * s, charW = ui::measure(c.write, L"0", face, size);
        int digits = (int)std::to_wstring(content.lines.size()).size();
        float gutter = (digits + 1) * charW + 18 * s, y = box.top + 8 * s;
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
    } else if (content.kind == Kind::Folder) {
        int rows = (int)content.entries.size();
        if (rows == 0) {
            RECT note{(LONG)box.left, (LONG)((box.top + box.bottom) / 2 - 12 * s), (LONG)box.right, (LONG)box.bottom};
            c.text(either(L"The folder is empty.", L"Папка пуста."), note, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f), DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        float y = box.top + 8 * s;
        for (int i = std::clamp(scrollRow, 0, std::max(0, rows - 1)); i < rows && y < box.bottom; ++i, y += px(34)) {
            auto r = D2D1::RectF(box.left + 8 * s, y, box.right - 8 * s, y + px(34));
            ui::State state;
            RECT d{};
            (void)d;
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
}
static float hintAt(const ui::Canvas& c, float x, float right, float cy, const std::wstring& key, const std::wstring& label) {
    float s = style.s, keyW = ui::measure(c.write, key, style.face, ui::font::Label * s) + 12 * s, labelW = ui::measure(c.write, label, style.face, ui::font::Caption * s);
    if (x + keyW + 6 * s + labelW > right) return x;
    auto chip = D2D1::RectF(x, cy - 10 * s, x + keyW, cy + 10 * s);
    c.stroke(chip, 5, c.fg(.30f), 1.f);
    RECT keyBox{(LONG)chip.left, (LONG)chip.top, (LONG)chip.right, (LONG)chip.bottom};
    c.text(key, keyBox, ui::font::Label, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.72f), DWRITE_TEXT_ALIGNMENT_CENTER);
    RECT labelBox{(LONG)(chip.right + 6 * s), (LONG)(cy - 12 * s), (LONG)right, (LONG)(cy + 12 * s)};
    c.text(label, labelBox, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.60f));
    return chip.right + 6 * s + labelW + 14 * s;
}
static void drawContent(ID2D1RenderTarget* rt, const RECT& r) {
    ui::Canvas c{rt, device.write, style};
    float s = style.s;
    // header
    auto tile = D2D1::RectF((float)px(Pad), (float)(px(HeaderH) - px(34)) / 2, (float)(px(Pad) + px(34)), (float)(px(HeaderH) + px(34)) / 2);
    c.fill(tile, ui::radius::Base, c.accent(.18f));
    icon(c, glyphOf(content.kind), (tile.left + tile.right) / 2, (tile.top + tile.bottom) / 2, 16 * s, c.accent());
    auto open = openRect();
    RECT name{(LONG)(tile.right + px(12)), px(11), open.left - px(12), px(34)};
    RECT meta{(LONG)(tile.right + px(12)), px(33), open.left - px(12), px(HeaderH) - px(6)};
    c.text(content.name.empty() ? peek::leaf(currentPath) : content.name, name, ui::font::Heading, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg());
    c.text(content.meta, meta, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f));
    ui::State state;
    state.hot = openAmount;
    state.pressed = press.of(1);
    ui::button(c, render::rect(open), either(L"Open", L"Открыть"), ui::Kind::Normal, state);
    ui::divider(c, 0, (float)r.right, (float)px(HeaderH));
    drawBody(c, rt);
    // footer
    float footerTop = (float)(r.bottom - px(FooterH));
    ui::divider(c, 0, (float)r.right, footerTop);
    float cy = footerTop + px(FooterH) / 2.f, x = (float)px(Pad), right = (float)(r.right - px(Pad));
    if (neighbours.size() > 1 && neighbourIndex >= 0) x = hintAt(c, x, right, cy, L"← →", either(L"browse ", L"листать ") + std::to_wstring(neighbourIndex + 1) + either(L" of ", L" из ") + std::to_wstring(neighbours.size()));
    x = hintAt(c, x, right, cy, L"Space", either(L"close", L"закрыть"));
    x = hintAt(c, x, right, cy, L"Enter", either(L"open", L"открыть"));
    x = hintAt(c, x, right, cy, L"Ctrl+C", either(L"path", L"путь"));
    if (content.kind == Kind::Pdf && content.pages > 1) hintAt(c, x, right, cy, L"↑ ↓", either(L"page ", L"стр. ") + std::to_wstring(content.page + 1) + either(L" of ", L" из ") + std::to_wstring(content.pages));
    else if (!content.pixels.empty() && (content.kind == Kind::Image || content.kind == Kind::Pdf)) hintAt(c, x, right, cy, L"+  −", either(L"zoom", L"масштаб"));
    else if (content.kind == Kind::Text || content.kind == Kind::Folder) hintAt(c, x, right, cy, L"↑ ↓", either(L"scroll", L"прокрутка"));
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
static void tick() {
    double now = nowMs();
    float dt = lastTick ? (float)std::min((now - lastTick) / 1000.0, .05) : .016f;
    lastTick = now;
    bool busy = ui::popupMoving(openedAt, closingAt, closing, now);
    busy |= ui::approach(openAmount, openHot ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= ui::approach(contentAmount, 1.f, dt, ui::time::Base);
    busy |= press.step(dt, ui::reducedMotion());
    applyGeometry();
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
    ShellExecuteW(nullptr, L"open", currentPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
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
    if (content.kind == Kind::Text) scrollLine = std::clamp(scrollLine + lines, 0, std::max(0, (int)content.lines.size() - 1));
    else if (content.kind == Kind::Folder) scrollRow = std::clamp(scrollRow + lines, 0, std::max(0, (int)content.entries.size() - 1));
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
                contentAmount = ui::reducedMotion() ? 1.f : 0.f;
                wake();
                InvalidateRect(w, nullptr, FALSE);
            }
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
            auto open = openRect();
            bool over = PtInRect(&open, p) != 0;
            if (over != openHot) {
                openHot = over;
                wake();
            }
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
            openHot = false;
            press.up();
            wake();
            return 0;
        case WM_LBUTTONDOWN: {
            POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            auto open = openRect();
            if (PtInRect(&open, p)) {
                press.down(1);
                SetCapture(w);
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
            press.up();
            dragging = false;
            if (GetCapture() == w) ReleaseCapture();
            wake();
            auto open = openRect();
            if (held && PtInRect(&open, p)) openCurrent();
            return 0;
        }
        case WM_CAPTURECHANGED:
            press.up();
            dragging = false;
            return 0;
        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(a);
            if ((GET_KEYSTATE_WPARAM(a) & MK_CONTROL) && !content.pixels.empty()) zoomBy(delta > 0 ? 1.15 : 1 / 1.15);
            else scrollBy(delta > 0 ? -3 : 3);
            return 0;
        }
        case WM_KEYDOWN: {
            bool ctrl = GetKeyState(VK_CONTROL) < 0;
            switch (a) {
                case VK_ESCAPE:
                case VK_SPACE: startClose(); break;
                case VK_RETURN: openCurrent(); break;
                case VK_LEFT: step(-1); break;
                case VK_RIGHT: step(1); break;
                case VK_UP: scrollBy(-1); break;
                case VK_DOWN: scrollBy(1); break;
                case VK_PRIOR: scrollBy(-(content.kind == Kind::Folder ? visibleRows() : visibleLines()) + 1); break;
                case VK_NEXT: scrollBy((content.kind == Kind::Folder ? visibleRows() : visibleLines()) - 1); break;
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
                if (activated) startClose();
            } else
                activated = true;
            return 0;
        case WM_MOUSEACTIVATE: return MA_ACTIVATE;
        case WM_CLOSE: startClose(); return 0;
        case WM_DESTROY:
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
static bool sendToOpenWindow(const std::wstring& path) {
    HWND open = FindWindowW(PeekClass, nullptr);
    if (!open) return false;
    COPYDATASTRUCT data{1, (DWORD)((path.size() + 1) * sizeof(wchar_t)), (PVOID)path.c_str()};
    SendMessageW(open, WM_COPYDATA, 0, (LPARAM)&data);
    return true;
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    crash::install(L"ShellarchyPeek", &configPath);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t path[32768];
    GetModuleFileNameW(nullptr, path, 32768);
    configPath = path;
    configPath.resize(configPath.find_last_of(L"\\/"));
    configPath += L"\\shellarchy.ini";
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
            else if (!wcscmp(args[i], L"--hwnd") && i + 1 < argc) top = (HWND)(UINT_PTR)_wcstoui64(args[++i], nullptr, 10);
            else if (!wcscmp(args[i], L"--focus") && i + 1 < argc) focus = (HWND)(UINT_PTR)_wcstoui64(args[++i], nullptr, 10);
        }
        LocalFree(args);
    }
    if (!paths::prepareStandalone(configPath)) return 15;
    crash::testFault();
    if (fromExplorer) {
        if (!top || !IsWindow(top)) return 0;
        file = explorerSelection(top, focus ? focus : top);
        explorerWindow = top;
    }
    if (file.empty()) {
        if (SUCCEEDED(com)) CoUninitialize();
        return 0; // nothing is selected
    }
    if (sendToOpenWindow(file)) {
        if (SUCCEEDED(com)) CoUninitialize();
        return 0;
    }
    tr::setLanguage(ini(configPath.c_str(), L"ui", L"language", L"auto"));
    target.software = true;
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = PeekClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    bool glassOn = glass::Flyout::want(configPath.c_str()) && device.ready();
    window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | (glassOn ? WS_EX_NOREDIRECTIONBITMAP : WS_EX_LAYERED), PeekClass,
                             tr::pick(L"Shellarchy — preview", L"Shellarchy — предпросмотр"), WS_POPUP, 0, 0, 100, 100, nullptr, nullptr, instance, nullptr);
    if (!window) {
        if (SUCCEEDED(com)) CoUninitialize();
        return 1;
    }
    dpi = GetDpiForWindow(window);
    style.init(configPath.c_str(), dpi);
    if (glassOn) flyout.enable(window, style.bg);
    panelWidth = px(700);
    panelHeight = px(540);
    DWORD corner = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(window, 33, &corner, sizeof(corner));
    COLORREF border = ui::blend(style.bg, style.fg, (int)(ui::alpha::Border * 100));
    if (!glassOn) DwmSetWindowAttribute(window, 34, &border, sizeof(border));
    // in the middle of the monitor the file manager is on
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(explorerWindow ? explorerWindow : GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY), &mi);
    placement.anchoredTop = true;
    placement.x = mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - panelWidth) / 2;
    placement.y = mi.rcWork.top + std::max<int>(px(12), ((mi.rcWork.bottom - mi.rcWork.top) - panelHeight) / 2);
    content.path = file;
    content.name = peek::leaf(file);
    show(file);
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
