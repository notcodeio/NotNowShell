#pragma once
// ASCII wallpaper from the user's own picture (7.11.2026). The owner cut the rest of the wallpaper generator the same day
// ("we will not beat Wallpaper Engine"): what stays is a picture turned into characters, drawn once at the size of the
// screen into a PNG (Settings, Appearance), and the plain background a video plays over as live ASCII (wallpaper_live.hpp).
// Pure maths on a BGRA buffer, GDI only for the characters (a DIB section), WIC to read the picture and write the PNG.
#include "skin.hpp"
#include <wincodec.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace wallart {
struct Colors {
    COLORREF bg = 0, fg = 0, accent = 0, muted = 0;
};
struct Request {
    int width = 1920, height = 1080;
    Colors colors;
    std::wstring picture;       // the picture to turn into characters; empty = only the background (under a live video)
    bool pictureColours = true; // keep the picture's colours (else the theme's)
};

// ---- Colour ----------------------------------------------------------------------------------------------------------
struct Rgb {
    float r, g, b;
};
inline Rgb rgb(COLORREF c) { return {(float)GetRValue(c), (float)GetGValue(c), (float)GetBValue(c)}; }
inline Rgb mix(Rgb a, Rgb b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
inline COLORREF colour(Rgb c) {
    auto ch = [](float v) { return (COLORREF)std::clamp((int)std::lround(v), 0, 255); };
    return ch(c.r) | (ch(c.g) << 8) | (ch(c.b) << 16); // a COLORREF built from computed channels, not a fixed colour
}
inline std::uint32_t pack(Rgb c) { // BGRA, opaque
    auto ch = [&](float v) { return (std::uint32_t)std::clamp((int)std::lround(v), 0, 255); };
    return 0xFF000000U | (ch(c.r) << 16) | (ch(c.g) << 8) | ch(c.b);
}

// ---- Characters --------------------------------------------------------------------------------------------------
// The long classic ramp from empty to full ink: many fine steps, so a sky or a face keeps its shading.
inline constexpr const wchar_t* FineRamp = L" .'`^,:;Il!i><~+_-?][}{1)(|/tfjrxnuvczXYUJCLQ0OZmwqpdbkhao*#MW&8%B@$";
inline wchar_t rampChar(float value) { // 0..1
    int count = (int)wcslen(FineRamp);
    return FineRamp[std::clamp((int)(value * count), 0, count - 1)];
}
struct Cell {
    wchar_t ch;
    COLORREF colour;
};
// The character grid for `width` x `height` pixels: cells about 1/110 of the height tall for a still picture, 1/72 for a
// live video (fewer, larger characters per frame).
inline void gridSize(int width, int height, bool fine, int& columns, int& rows, int& cellWidth, int& cellHeight) {
    cellHeight = std::max(8, height / (fine ? 110 : 72));
    cellWidth = std::max(4, (int)std::lround(cellHeight * .55f));
    columns = (width + cellWidth - 1) / cellWidth;
    rows = (height + cellHeight - 1) / cellHeight;
}
// Reads a picture scaled to `columns` x `rows` (BGRA). False when it cannot be read.
inline bool readPicture(const std::wstring& path, int columns, int rows, std::vector<std::uint32_t>& pixels) {
    IWICImagingFactory* factory = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    IWICFormatConverter* converter = nullptr;
    bool ok = false;
    pixels.assign((size_t)columns * rows, 0);
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
        SUCCEEDED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(factory->CreateBitmapScaler(&scaler)) &&
        SUCCEEDED(scaler->Initialize(frame, columns, rows, WICBitmapInterpolationModeFant)) &&
        SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
        SUCCEEDED(converter->Initialize(scaler, GUID_WICPixelFormat32bppBGR, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)))
        ok = SUCCEEDED(converter->CopyPixels(nullptr, columns * 4, (UINT)(pixels.size() * 4), (BYTE*)pixels.data()));
    if (converter) converter->Release();
    if (scaler) scaler->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (factory) factory->Release();
    return ok;
}
// Pure: the cells of a picture already scaled to the grid. Characters follow brightness (stretched to the picture's own
// range so a dark photo still uses the whole ramp); colours are the picture's (lifted a little) or the theme's.
inline std::vector<Cell> pictureCells(const std::vector<std::uint32_t>& pixels, int columns, int rows, const Colors& theme, bool own) {
    std::vector<Cell> cells((size_t)columns * rows);
    float low = 1.f, high = 0.f;
    std::vector<float> light(pixels.size());
    for (size_t i = 0; i < pixels.size(); ++i) {
        auto p = pixels[i];
        light[i] = (.2126f * ((p >> 16) & 255) + .7152f * ((p >> 8) & 255) + .0722f * (p & 255)) / 255.f;
        low = std::min(low, light[i]);
        high = std::max(high, light[i]);
    }
    float span = std::max(high - low, .05f);
    auto dim = rgb(theme.muted), lit = rgb(theme.accent), bright = rgb(theme.fg);
    for (size_t i = 0; i < pixels.size() && i < cells.size(); ++i) {
        float value = (light[i] - low) / span;
        Rgb tint;
        if (own) {
            auto p = pixels[i];
            Rgb source{(float)((p >> 16) & 255), (float)((p >> 8) & 255), (float)(p & 255)};
            tint = mix(source, bright, .15f); // characters are thin: a little lift keeps dark tones readable
        } else
            tint = value < .6f ? mix(dim, lit, value / .6f) : mix(lit, bright, (value - .6f) / .4f * .6f);
        cells[i] = {rampChar(value), colour(tint)};
    }
    return cells;
}
// The background every ASCII wallpaper sits on: the theme's background with a faint lift towards the bottom.
inline void background(const Request& q, std::uint32_t* pixels) {
    auto base = rgb(q.colors.bg), edge = mix(base, rgb(q.colors.muted), .06f);
    for (int y = 0; y < q.height; ++y) {
        auto row = pack(mix(base, edge, (float)y / q.height));
        std::fill(pixels + (size_t)y * q.width, pixels + (size_t)(y + 1) * q.width, row);
    }
}
// Draws the cells with a monospaced font onto a DIB over the background, then copies them into `out`.
inline bool drawCells(const Request& q, const std::vector<Cell>& cells, int columns, int rows, int cellWidth, int cellHeight,
                      std::vector<std::uint32_t>& out) {
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = q.width;
    info.bmiHeader.biHeight = -q.height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    auto screen = GetDC(nullptr);
    auto dc = CreateCompatibleDC(screen);
    ReleaseDC(nullptr, screen);
    auto dib = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dc || !dib || !bits) {
        if (dib) DeleteObject(dib);
        if (dc) DeleteDC(dc);
        return false;
    }
    auto oldBitmap = SelectObject(dc, dib);
    auto pixels = (std::uint32_t*)bits;
    background(q, pixels);
    auto font = CreateFontW(-cellHeight, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                            ANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN, L"Cascadia Mono");
    wchar_t face[64]{};
    auto oldFont = SelectObject(dc, font);
    GetTextFaceW(dc, 64, face);
    if (_wcsicmp(face, L"Cascadia Mono") != 0) { // not installed everywhere (Windows 10)
        SelectObject(dc, oldFont);
        DeleteObject(font);
        font = CreateFontW(-cellHeight, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                           ANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
        oldFont = SelectObject(dc, font);
    }
    SetBkMode(dc, TRANSPARENT);
    SetTextAlign(dc, TA_TOP | TA_CENTER);
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < columns; ++c) {
            auto& cell = cells[(size_t)r * columns + c];
            if (cell.ch == L' ') continue;
            SetTextColor(dc, cell.colour);
            TextOutW(dc, c * cellWidth + cellWidth / 2, r * cellHeight, &cell.ch, 1);
        }
    GdiFlush();
    for (size_t i = 0; i < (size_t)q.width * q.height; ++i) out[i] = pixels[i] | 0xFF000000U; // GDI text leaves alpha 0
    SelectObject(dc, oldFont);
    DeleteObject(font);
    SelectObject(dc, oldBitmap);
    DeleteObject(dib);
    DeleteDC(dc);
    return true;
}

// Draws `q` into `out` (BGRA, width x height): the picture as characters, or only the background when there is no picture.
// False for a size out of range or an unreadable picture.
inline bool render(const Request& q, std::vector<std::uint32_t>& out) {
    if (q.width < 16 || q.height < 16 || q.width > 8192 || q.height > 8192) return false;
    out.assign((size_t)q.width * q.height, 0xFF000000U);
    if (q.picture.empty()) {
        background(q, out.data());
        return true;
    }
    int columns = 0, rows = 0, cellWidth = 0, cellHeight = 0;
    gridSize(q.width, q.height, true, columns, rows, cellWidth, cellHeight);
    std::vector<std::uint32_t> picture;
    if (!readPicture(q.picture, columns, rows, picture)) return false;
    return drawCells(q, pictureCells(picture, columns, rows, q.colors, q.pictureColours), columns, rows, cellWidth, cellHeight, out);
}
inline bool savePng(const std::wstring& file, const std::vector<std::uint32_t>& pixels, int width, int height) {
    IWICImagingFactory* factory = nullptr;
    IWICStream* stream = nullptr;
    IWICBitmapEncoder* encoder = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    IPropertyBag2* options = nullptr;
    bool ok = false;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
        SUCCEEDED(factory->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(file.c_str(), GENERIC_WRITE)) &&
        SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) && SUCCEEDED(encoder->Initialize(stream, WICBitmapEncoderNoCache)) &&
        SUCCEEDED(encoder->CreateNewFrame(&frame, &options)) && SUCCEEDED(frame->Initialize(options)) && SUCCEEDED(frame->SetSize(width, height))) {
        // The PNG encoder answers SetPixelFormat with 24bpp: hand it a WIC bitmap so it converts, never raw 32bpp rows.
        WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGR;
        IWICBitmap* bitmap = nullptr;
        ok = SUCCEEDED(frame->SetPixelFormat(&format)) &&
             SUCCEEDED(factory->CreateBitmapFromMemory(width, height, GUID_WICPixelFormat32bppBGR, width * 4, (UINT)(pixels.size() * 4),
                                                       (BYTE*)pixels.data(), &bitmap)) &&
             SUCCEEDED(frame->WriteSource(bitmap, nullptr)) && SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
        if (bitmap) bitmap->Release();
    }
    if (options) options->Release();
    if (frame) frame->Release();
    if (encoder) encoder->Release();
    if (stream) stream->Release();
    if (factory) factory->Release();
    if (!ok) DeleteFileW(file.c_str());
    return ok;
}
// Render + save in one go (COM must be initialised on the calling thread).
inline bool make(const Request& q, const std::wstring& file) {
    std::vector<std::uint32_t> pixels;
    return render(q, pixels) && savePng(file, pixels, q.width, q.height);
}
// The layer key of a colour set (wallpaper_live.hpp keys): `#BG.FG.ACCENT.MUTED` as RRGGBB.
inline std::wstring colourKey(const Colors& colors) {
    wchar_t text[40];
    auto hex = [](COLORREF c) { return (unsigned)((GetRValue(c) << 16) | (GetGValue(c) << 8) | GetBValue(c)); };
    swprintf(text, 40, L"#%06X.%06X.%06X.%06X", hex(colors.bg), hex(colors.fg), hex(colors.accent), hex(colors.muted));
    return text;
}
} // namespace wallart
