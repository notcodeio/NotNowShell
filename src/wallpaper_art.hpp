#pragma once
// Wallpapers NotNow draws itself (7.11.2026, market plan stage 2 item 8; owner: "own generator, plus ASCII pictures and
// turning a picture the user loads into ASCII"). Everything here is ours: no picture files ship, a look stores only
// "style + seed" (`art:<style>:<seed>`) and the picture is drawn at the size of the user's screen when it is applied.
//   aurora   soft blobs of light in the theme's hues over the background
//   waves    layered dunes from the background towards the accent
//   glow     a ring of light rising over a dark field
//   ascii    a field of characters (" .:-=+*#%@") following smooth noise, dim to accent
//   rain     columns of characters falling, a bright head and a fading tail
//   picture  any picture turned into characters (colours of the picture or of the theme)
// Pure maths on a BGRA buffer, GDI only for the characters (a DIB section), WIC to read a picture and write the PNG.
#include "skin.hpp"
#include <wincodec.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace wallart {
enum class Style { Aurora, Waves, Glow, Ascii, Rain, Picture };
struct Colors {
    COLORREF bg = 0, fg = 0, accent = 0, muted = 0;
};
struct Request {
    Style style = Style::Aurora;
    std::uint32_t seed = 1;
    int width = 1920, height = 1080;
    Colors colors;
    std::wstring picture;      // Style::Picture: the picture to turn into characters
    bool pictureColours = true; // Style::Picture: keep the picture's colours (else the theme's)
};
inline const wchar_t* styleName(Style style) {
    switch (style) {
    case Style::Waves: return L"waves";
    case Style::Glow: return L"glow";
    case Style::Ascii: return L"ascii";
    case Style::Rain: return L"rain";
    case Style::Picture: return L"picture";
    default: return L"aurora";
    }
}
inline bool parseStyle(const std::wstring& name, Style& style) {
    for (auto candidate : {Style::Aurora, Style::Waves, Style::Glow, Style::Ascii, Style::Rain})
        if (name == styleName(candidate)) {
            style = candidate;
            return true;
        }
    return false;
}
// `art:<style>:<seed>` as a theme pack writes it (`[wallpapers] default=art:waves:7`). The picture style is not a spec:
// it needs the user's own file.
inline bool parseSpec(const std::wstring& spec, Style& style, std::uint32_t& seed) {
    if (spec.rfind(L"art:", 0) != 0) return false;
    auto colon = spec.find(L':', 4);
    if (colon == std::wstring::npos || colon + 1 >= spec.size()) return false;
    if (!parseStyle(spec.substr(4, colon - 4), style)) return false;
    auto digits = spec.substr(colon + 1);
    if (digits.size() > 9 || digits.find_first_not_of(L"0123456789") != std::wstring::npos) return false;
    seed = (std::uint32_t)std::wcstoul(digits.c_str(), nullptr, 10);
    return true;
}
inline std::wstring spec(Style style, std::uint32_t seed) { return std::wstring(L"art:") + styleName(style) + L":" + std::to_wstring(seed); }
// The wallpaper layer's key for a spec in the current theme: `art:waves:7#1A1B26.C0CAF5.7AA2F7.565F89` (RRGGBB). A new theme
// gives a new key, so the picture is drawn again in the new colours; the decoding thread needs nothing but the key.
inline std::wstring keyOf(const std::wstring& artSpec, const Colors& colors) {
    wchar_t text[40];
    auto hex = [](COLORREF c) { return (unsigned)((GetRValue(c) << 16) | (GetGValue(c) << 8) | GetBValue(c)); };
    swprintf(text, 40, L"#%06X.%06X.%06X.%06X", hex(colors.bg), hex(colors.fg), hex(colors.accent), hex(colors.muted));
    return artSpec + text;
}
inline bool parseKey(const std::wstring& key, Style& style, std::uint32_t& seed, Colors& colors) {
    auto hash = key.find(L'#');
    if (hash == std::wstring::npos || !parseSpec(key.substr(0, hash), style, seed)) return false;
    unsigned value[4];
    if (swscanf(key.c_str() + hash, L"#%6X.%6X.%6X.%6X", &value[0], &value[1], &value[2], &value[3]) != 4) return false;
    COLORREF* slots[] = {&colors.bg, &colors.fg, &colors.accent, &colors.muted};
    for (int i = 0; i < 4; ++i) *slots[i] = ((value[i] >> 16) & 255) | (value[i] & 0xFF00) | ((value[i] & 255) << 16);
    return true;
}

// ---- Randomness and noise (deterministic per seed) ---------------------------------------------------------------
inline std::uint32_t hash(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}
struct Random {
    std::uint32_t state;
    explicit Random(std::uint32_t seed) : state(hash(seed ^ 0x9e3779b9U)) {}
    float next() { // 0..1
        state = hash(state + 0x6d2b79f5U);
        return (state >> 8) * (1.f / 16777216.f);
    }
    float range(float low, float high) { return low + (high - low) * next(); }
};
inline float lattice(int x, int y, std::uint32_t seed) { return (hash((std::uint32_t)x * 73856093U ^ (std::uint32_t)y * 19349663U ^ seed) >> 8) * (1.f / 16777216.f); }
inline float smooth(float t) { return t * t * (3.f - 2.f * t); }
inline float noise(float x, float y, std::uint32_t seed) { // value noise, 0..1
    int ix = (int)std::floor(x), iy = (int)std::floor(y);
    float fx = smooth(x - ix), fy = smooth(y - iy);
    float a = lattice(ix, iy, seed), b = lattice(ix + 1, iy, seed), c = lattice(ix, iy + 1, seed), d = lattice(ix + 1, iy + 1, seed);
    return a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy;
}
inline float fbm(float x, float y, std::uint32_t seed, int octaves = 4) {
    float sum = 0, amplitude = .5f, norm = 0;
    for (int i = 0; i < octaves; ++i) {
        sum += noise(x, y, seed + i * 1013U) * amplitude;
        norm += amplitude;
        x *= 2.03f;
        y *= 2.03f;
        amplitude *= .5f;
    }
    return sum / norm;
}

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
// A hue next to the accent (OKLCH), so a picture has more than one colour while staying in the theme.
inline COLORREF turned(COLORREF accent, float degrees, float lightness = -1.f) {
    auto lch = skin::toLch(accent);
    return skin::fromLchClamped(lightness < 0 ? lch.l : lightness, std::max(lch.c, 0.06f), std::fmod(lch.h + degrees + 360.f, 360.f));
}
inline std::uint32_t pack(Rgb c, float grain) { // BGRA; a little grain keeps wide gradients from banding
    auto ch = [&](float v) { return (std::uint32_t)std::clamp((int)std::lround(v + grain), 0, 255); };
    return 0xFF000000U | (ch(c.r) << 16) | (ch(c.g) << 8) | ch(c.b);
}

// ---- Styles drawn per pixel --------------------------------------------------------------------------------------
inline void aurora(const Request& q, std::vector<std::uint32_t>& out) {
    Random random(q.seed);
    auto base = rgb(q.colors.bg);
    struct Blob {
        float x, y, rx, ry, strength;
        Rgb tint;
    };
    // Neighbouring hues only (a complementary one looked like a stain in a corner); one lighter tone for a bright core.
    COLORREF tints[] = {q.colors.accent, turned(q.colors.accent, random.range(35.f, 60.f)), turned(q.colors.accent, -random.range(35.f, 65.f)),
                        turned(q.colors.accent, random.range(70.f, 100.f), 0.62f), turned(q.colors.accent, random.range(-15.f, 15.f), 0.78f)};
    std::vector<Blob> blobs;
    int count = 5 + (int)(random.next() * 3);
    for (int i = 0; i < count; ++i) // radii in units of the screen height, a little wider than tall
        blobs.push_back({random.range(0.f, 1.f), random.range(.05f, .95f), random.range(.25f, .55f), random.range(.16f, .36f),
                         random.range(.3f, .55f) * (i % 5 == 4 ? .6f : 1.f), rgb(tints[i % 5])});
    float aspect = (float)q.width / q.height;
    for (int y = 0; y < q.height; ++y)
        for (int x = 0; x < q.width; ++x) {
            float u = (float)x / q.width, v = (float)y / q.height;
            float warp = fbm(u * 2.2f, v * 2.2f, q.seed) - .5f;
            Rgb c = base;
            for (auto& b : blobs) {
                float dx = (u + warp * .22f - b.x) * aspect / b.rx, dy = (v + warp * .16f - b.y) / b.ry;
                float f = std::exp(-(dx * dx + dy * dy) * 1.6f) * b.strength;
                c = mix(c, b.tint, std::min(1.f, f));
            }
            float edge = std::hypot(u - .5f, v - .5f);
            c = mix(c, base, std::clamp((edge - .45f) * 1.4f, 0.f, .6f)); // quiet corners
            out[(size_t)y * q.width + x] = pack(c, (lattice(x, y, q.seed + 7) - .5f) * 2.f);
        }
}
inline void waves(const Request& q, std::vector<std::uint32_t>& out) {
    Random random(q.seed);
    const int layers = 6;
    float base[layers], amplitude[layers], frequency[layers], phase[layers];
    for (int i = 0; i < layers; ++i) {
        base[i] = .28f + i * .12f + random.range(-.03f, .03f);
        amplitude[i] = random.range(.025f, .07f);
        frequency[i] = random.range(1.2f, 3.2f);
        phase[i] = random.range(0.f, 6.28f);
    }
    auto top = rgb(q.colors.bg), distant = rgb(turned(q.colors.accent, random.range(-50.f, -20.f), 0.42f)), close = rgb(q.colors.accent);
    for (int x = 0; x < q.width; ++x) {
        float u = (float)x / q.width;
        float edges[layers];
        for (int i = 0; i < layers; ++i)
            edges[i] = base[i] + amplitude[i] * std::sin(u * frequency[i] * 6.2832f + phase[i]) + (fbm(u * 4.f, i * 3.7f, q.seed) - .5f) * .05f;
        for (int y = 0; y < q.height; ++y) {
            float v = (float)y / q.height;
            int layer = 0;
            while (layer < layers && v > edges[layer]) ++layer;
            Rgb c;
            if (layer == 0)
                c = mix(top, mix(top, distant, .35f), std::clamp(v / std::max(edges[0], .01f), 0.f, 1.f)); // sky
            else {
                float t = (float)(layer - 1) / (layers - 1);
                // the nearest dune stays well below the accent itself, so the bottom is not a flat bright slab
                c = t < .5f ? mix(mix(top, distant, .5f), distant, t * 2.f) : mix(distant, mix(distant, close, .5f), (t - .5f) * 2.f);
                float below = v - edges[layer - 1];
                c = mix(c, mix(c, close, .6f), std::exp(-below * 160.f) * .45f); // a lit rim along each crest
                c = mix(c, top, std::min(.35f, below * 1.6f));                     // the body darkens away from it
            }
            out[(size_t)y * q.width + x] = pack(c, (lattice(x, y, q.seed + 3) - .5f) * 2.f);
        }
    }
}
inline void glow(const Request& q, std::vector<std::uint32_t>& out) {
    Random random(q.seed);
    auto base = rgb(q.colors.bg), deep = mix(base, rgb(q.colors.muted), .08f);
    auto first = rgb(q.colors.accent), second = rgb(turned(q.colors.accent, random.range(40.f, 90.f))),
         third = rgb(turned(q.colors.accent, -random.range(30.f, 60.f), 0.85f));
    float cx = random.range(.35f, .65f), cy = random.range(.55f, .8f), radius = random.range(.32f, .42f);
    float tilt = random.range(-.4f, .4f), aspect = (float)q.width / q.height;
    for (int y = 0; y < q.height; ++y)
        for (int x = 0; x < q.width; ++x) {
            float u = ((float)x / q.width - cx) * aspect, v = (float)y / q.height - cy;
            float d = std::hypot(u, v);
            float angle = std::atan2(v, u) + tilt; // the ring is brightest at its bottom and fades towards the top
            float lit = std::clamp(.5f + .5f * std::sin(angle), 0.f, 1.f);
            float ring = std::exp(-std::pow((d - radius) / .012f, 2.f)) * lit;
            float halo = std::exp(-std::pow((d - radius) / .09f, 2.f)) * lit * .45f;
            float inside = d < radius ? std::exp(-std::pow((radius - d) / .25f, 2.f)) * lit * .35f : 0.f;
            Rgb tint = lit > .66f ? mix(second, third, (lit - .66f) * 3.f) : mix(first, second, lit * 1.5f);
            Rgb c = mix(base, deep, (float)y / q.height);
            c = mix(c, tint, std::min(1.f, halo + inside));
            c = mix(c, mix(tint, rgb(q.colors.fg), .5f), std::min(1.f, ring));
            out[(size_t)y * q.width + x] = pack(c, (lattice(x, y, q.seed + 5) - .5f) * 2.f);
        }
}

// ---- Characters --------------------------------------------------------------------------------------------------
inline constexpr const wchar_t* Ramp = L" .:-=+*#%@"; // from empty to full: patterns, few bold steps
// The long classic ramp for pictures: many fine steps of ink, so a sky or a face keeps its shading.
inline constexpr const wchar_t* FineRamp = L" .'`^,:;Il!i><~+_-?][}{1)(|/tfjrxnuvczXYUJCLQ0OZmwqpdbkhao*#MW&8%B@$";
inline wchar_t rampChar(float value, bool fine = false) { // 0..1
    auto ramp = fine ? FineRamp : Ramp;
    int count = (int)wcslen(ramp);
    return ramp[std::clamp((int)(value * count), 0, count - 1)];
}
struct Cell {
    wchar_t ch;
    COLORREF colour;
};
// The character grid for `width` x `height` pixels: cells about 1/72 of the height tall (1/110 for a picture).
inline void gridSize(int width, int height, bool fine, int& columns, int& rows, int& cellWidth, int& cellHeight) {
    cellHeight = std::max(8, height / (fine ? 110 : 72));
    cellWidth = std::max(4, (int)std::lround(cellHeight * .55f));
    columns = (width + cellWidth - 1) / cellWidth;
    rows = (height + cellHeight - 1) / cellHeight;
}
inline std::vector<Cell> asciiField(const Request& q, int columns, int rows) {
    std::vector<Cell> cells((size_t)columns * rows);
    auto dim = rgb(q.colors.muted), lit = rgb(q.colors.accent), bright = rgb(q.colors.fg), bg = rgb(q.colors.bg);
    float scale = 5.f / rows;
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < columns; ++c) {
            float value = fbm(c * scale * .55f, r * scale, q.seed, 5);
            value = std::clamp((value - .4f) * 2.6f, 0.f, 1.f); // about half the field stays empty: calmer behind windows
            Rgb tint = value < .6f ? mix(mix(bg, dim, .55f), lit, value / .6f) : mix(lit, bright, (value - .6f) / .4f * .5f);
            cells[(size_t)r * columns + c] = {rampChar(value), colour(tint)};
        }
    return cells;
}
inline std::vector<Cell> asciiRain(const Request& q, int columns, int rows) {
    static const wchar_t Glyphs[] = L"0123456789ABCDEF<>/\\|=+*:.";
    std::vector<Cell> cells((size_t)columns * rows, Cell{L' ', q.colors.bg});
    Random random(q.seed);
    auto head = rgb(q.colors.fg), lit = rgb(q.colors.accent), bg = rgb(q.colors.bg);
    for (int c = 0; c < columns; ++c) {
        int streaks = random.next() < .55f ? 1 + (int)(random.next() * 2) : 0;
        for (int s = 0; s < streaks; ++s) {
            int end = (int)(random.next() * rows * 1.2f), length = 6 + (int)(random.next() * rows * .45f);
            for (int i = 0; i < length; ++i) {
                int r = end - i;
                if (r < 0 || r >= rows) continue;
                float t = (float)i / length; // 0 at the head
                Rgb tint = i == 0 ? head : mix(lit, bg, std::pow(t, .8f) * .92f);
                cells[(size_t)r * columns + c] = {Glyphs[(int)(random.next() * (sizeof(Glyphs) / sizeof(Glyphs[0]) - 1))], colour(tint)};
            }
        }
    }
    return cells;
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
    for (size_t i = 0; i < pixels.size(); ++i) {
        float value = (light[i] - low) / span;
        Rgb tint;
        if (own) {
            auto p = pixels[i];
            Rgb source{(float)((p >> 16) & 255), (float)((p >> 8) & 255), (float)(p & 255)};
            tint = mix(source, bright, .15f); // characters are thin: a little lift keeps dark tones readable
        } else
            tint = value < .6f ? mix(dim, lit, value / .6f) : mix(lit, bright, (value - .6f) / .4f * .6f);
        cells[i] = {rampChar(value, true), colour(tint)};
    }
    return cells;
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
    auto base = rgb(q.colors.bg), edge = mix(base, rgb(q.colors.muted), .06f);
    auto pixels = (std::uint32_t*)bits;
    for (int y = 0; y < q.height; ++y) // background with a faint lift towards the bottom
        for (int x = 0; x < q.width; ++x) pixels[(size_t)y * q.width + x] = pack(mix(base, edge, (float)y / q.height), 0);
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

// Draws the requested picture into `out` (BGRA, width x height). False for a size out of range or an unreadable picture.
inline bool render(const Request& q, std::vector<std::uint32_t>& out) {
    if (q.width < 16 || q.height < 16 || q.width > 8192 || q.height > 8192) return false;
    out.assign((size_t)q.width * q.height, 0xFF000000U);
    switch (q.style) {
    case Style::Aurora: aurora(q, out); return true;
    case Style::Waves: waves(q, out); return true;
    case Style::Glow: glow(q, out); return true;
    default: break;
    }
    int columns = 0, rows = 0, cellWidth = 0, cellHeight = 0;
    gridSize(q.width, q.height, q.style == Style::Picture, columns, rows, cellWidth, cellHeight);
    std::vector<Cell> cells;
    if (q.style == Style::Ascii)
        cells = asciiField(q, columns, rows);
    else if (q.style == Style::Rain)
        cells = asciiRain(q, columns, rows);
    else {
        std::vector<std::uint32_t> picture;
        if (!readPicture(q.picture, columns, rows, picture)) return false;
        cells = pictureCells(picture, columns, rows, q.colors, q.pictureColours);
    }
    return drawCells(q, cells, columns, rows, cellWidth, cellHeight, out);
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
} // namespace wallart
