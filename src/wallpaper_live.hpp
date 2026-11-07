#pragma once
// A video played as live ASCII wallpaper (7.11.2026, owner; the moving patterns of the generator were cut the same day).
// The still background is the plain theme background (wallpaper_art.hpp `background`); the characters are drawn over it
// every frame by the wallpaper layer (wallpaper_host.hpp) with one Direct2D sprite batch: each glyph is drawn once into a
// white atlas, a frame only places tinted copies of it (no text layout per frame).
//   Scene    pure model: the character grid and the last video frame as characters; `cells()` gives what to draw now.
//   Painter  device part: the atlas and the sprite batch of one swap chain (rebuilt after a device loss or a new cell size).
#include "wallpaper_art.hpp"
#include <d2d1_3.h>
#include <dwrite.h>

namespace liveart {
// Every character a frame can use (the fine ramp); the atlas holds them in this order.
inline const std::wstring& glyphs() {
    static const std::wstring all = wallart::FineRamp;
    return all;
}
inline int glyphIndex(wchar_t ch) {
    auto at = glyphs().find(ch);
    return at == std::wstring::npos ? 0 : (int)at;
}
// `[wallpapers] default=ascii-video:<full path>`. The layer key adds the theme colours and whether the characters keep the
// video's own colours: `ascii-video:<path>#BG.FG.ACCENT.MUTED~own~live`.
inline constexpr const wchar_t* VideoPrefix = L"ascii-video:";
inline bool videoSpec(const std::wstring& value, std::wstring* path = nullptr) {
    if (value.rfind(VideoPrefix, 0) != 0) return false;
    auto rest = value.substr(wcslen(VideoPrefix));
    auto hash = rest.find(L'#');
    if (hash != std::wstring::npos) rest.resize(hash);
    if (rest.empty()) return false;
    if (path) *path = rest;
    return true;
}
inline std::wstring videoKey(const std::wstring& value, const wallart::Colors& colors, bool ownColours) {
    std::wstring path;
    if (!videoSpec(value, &path)) return value;
    return std::wstring(VideoPrefix) + path + wallart::colourKey(colors) + (ownColours ? L"~own" : L"") + L"~live";
}
inline bool parseVideoKey(const std::wstring& key, std::wstring& path, wallart::Colors& colors, bool& ownColours) {
    if (!videoSpec(key, &path)) return false;
    auto hash = key.find(L'#');
    unsigned value[4];
    if (hash == std::wstring::npos || swscanf(key.c_str() + hash, L"#%6X.%6X.%6X.%6X", &value[0], &value[1], &value[2], &value[3]) != 4) return false;
    COLORREF* slots[] = {&colors.bg, &colors.fg, &colors.accent, &colors.muted};
    for (int i = 0; i < 4; ++i) *slots[i] = ((value[i] >> 16) & 255) | (value[i] & 0xFF00) | ((value[i] & 255) << 16);
    ownColours = key.find(L"~own") != std::wstring::npos;
    return true;
}
inline constexpr int FramesPerSecond = 15;

class Scene {
  public:
    int columns = 0, rows = 0, cellWidth = 0, cellHeight = 0;
    void reset(const wallart::Colors& colors, int width, int height) {
        colors_ = colors;
        wallart::gridSize(width, height, false, columns, rows, cellWidth, cellHeight);
        frame_.clear();
    }
    // A video frame, already scaled (any size: it is sampled onto this grid).
    void setFrame(const std::vector<std::uint32_t>& pixels, int width, int height, bool ownColours) {
        if (!columns || !rows || width <= 0 || height <= 0 || pixels.size() < (size_t)width * height) return;
        std::vector<std::uint32_t> grid((size_t)columns * rows);
        for (int r = 0; r < rows; ++r)
            for (int c = 0; c < columns; ++c) grid[(size_t)r * columns + c] = pixels[(size_t)(r * height / rows) * width + (c * width / columns)];
        frame_ = wallart::pictureCells(grid, columns, rows, colors_, ownColours);
    }
    // What to draw now: one entry per non-empty place, row-major (`index` = row * columns + column).
    struct Lit {
        int index;
        wchar_t ch;
        COLORREF colour;
    };
    void cells(std::vector<Lit>& out) const {
        out.clear();
        for (size_t i = 0; i < frame_.size(); ++i)
            if (frame_[i].ch != L' ') out.push_back({(int)i, frame_[i].ch, frame_[i].colour});
    }

  private:
    wallart::Colors colors_;
    std::vector<wallart::Cell> frame_;
};

class Painter {
  public:
    ~Painter() { release(); }
    void release() {
        if (batch_) batch_->Release();
        if (atlas_) atlas_->Release();
        if (context_) context_->Release();
        batch_ = nullptr;
        atlas_ = nullptr;
        context_ = nullptr;
        width_ = height_ = 0;
    }
    // Builds the atlas for this cell size on this device context. Call outside BeginDraw/EndDraw.
    bool prepare(ID2D1DeviceContext* dc, IDWriteFactory* write, int cellWidth, int cellHeight) {
        if (atlas_ && batch_ && context_ && width_ == cellWidth && height_ == cellHeight) return true;
        release();
        if (!dc || !write || FAILED(dc->QueryInterface(__uuidof(ID2D1DeviceContext3), (void**)&context_))) return false; // before Windows 10 1703: still picture only
        if (FAILED(context_->CreateSpriteBatch(&batch_))) return false;
        auto& set = glyphs();
        auto props = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        if (FAILED(dc->CreateBitmap(D2D1::SizeU((UINT32)(cellWidth * set.size()), (UINT32)cellHeight), nullptr, 0, props, &atlas_))) return false;
        IDWriteTextFormat* format = nullptr;
        float size = cellHeight * .78f;
        if (FAILED(write->CreateTextFormat(L"Cascadia Mono", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                           DWRITE_FONT_STRETCH_NORMAL, size, L"", &format)) &&
            FAILED(write->CreateTextFormat(L"Consolas", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"",
                                           &format)))
            return false;
        format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        ID2D1Image* previous = nullptr;
        dc->GetTarget(&previous);
        float dpiX = 96, dpiY = 96;
        dc->GetDpi(&dpiX, &dpiY);
        dc->SetDpi(96, 96); // the atlas is in pixels
        dc->SetTarget(atlas_);
        dc->BeginDraw();
        dc->Clear(D2D1::ColorF(0, 0, 0, 0));
        ID2D1SolidColorBrush* white = nullptr;
        dc->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &white);
        if (white)
            for (size_t i = 0; i < set.size(); ++i) {
                auto box = D2D1::RectF((float)(i * cellWidth), 0, (float)((i + 1) * cellWidth), (float)cellHeight);
                dc->DrawText(&set[i], 1, format, box, white, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
        HRESULT drawn = dc->EndDraw();
        dc->SetTarget(previous);
        dc->SetDpi(dpiX, dpiY);
        if (previous) previous->Release();
        if (white) white->Release();
        format->Release();
        if (FAILED(drawn)) {
            release();
            return false;
        }
        width_ = cellWidth;
        height_ = cellHeight;
        return true;
    }
    // Inside BeginDraw: the characters of `scene` over what is drawn, at `opacity` (the crossfade of the layer).
    void draw(const Scene& scene, const std::vector<Scene::Lit>& lit, float opacity) {
        if (!context_ || !batch_ || !atlas_ || lit.empty()) return;
        destinations_.resize(lit.size());
        sources_.resize(lit.size());
        colors_.resize(lit.size());
        for (size_t i = 0; i < lit.size(); ++i) {
            int column = lit[i].index % scene.columns, row = lit[i].index / scene.columns, glyph = glyphIndex(lit[i].ch);
            float x = (float)(column * scene.cellWidth), y = (float)(row * scene.cellHeight);
            destinations_[i] = D2D1::RectF(x, y, x + scene.cellWidth, y + scene.cellHeight);
            sources_[i] = D2D1::RectU((UINT32)(glyph * width_), 0, (UINT32)((glyph + 1) * width_), (UINT32)height_);
            colors_[i] = D2D1::ColorF(GetRValue(lit[i].colour) / 255.f, GetGValue(lit[i].colour) / 255.f, GetBValue(lit[i].colour) / 255.f, opacity);
        }
        batch_->Clear();
        batch_->AddSprites((UINT32)lit.size(), destinations_.data(), sources_.data(), colors_.data(), nullptr, sizeof(D2D1_RECT_F),
                           sizeof(D2D1_RECT_U), sizeof(D2D1_COLOR_F), 0);
        auto mode = context_->GetAntialiasMode();
        context_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED); // sprite batches draw only without antialiasing
        context_->DrawSpriteBatch(batch_, atlas_, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, D2D1_SPRITE_OPTIONS_NONE);
        context_->SetAntialiasMode(mode);
    }

  private:
    ID2D1DeviceContext3* context_ = nullptr;
    ID2D1SpriteBatch* batch_ = nullptr;
    ID2D1Bitmap1* atlas_ = nullptr;
    int width_ = 0, height_ = 0;
    std::vector<D2D1_RECT_F> destinations_;
    std::vector<D2D1_RECT_U> sources_;
    std::vector<D2D1_COLOR_F> colors_;
};
} // namespace liveart
