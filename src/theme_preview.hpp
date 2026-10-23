#pragma once
// Gallery thumbnails of theme packs: decodes preview.png with WIC once, keeps a small BGRA copy and makes the Direct2D
// bitmap on the render target that asks (bitmaps belong to one target; see render::BitmapOwner).
#include <d2d1.h>
#include <algorithm>
#include <wincodec.h>
#include <filesystem>
#include <map>
#include <string>
#include <vector>
#include "render.hpp"
namespace themepreview {
struct Thumb {
    int state = 0; // 0 not tried, 1 ready, 2 unusable (never retried)
    UINT width = 0, height = 0;
    std::vector<BYTE> pixels;
    ID2D1Bitmap* bitmap = nullptr;
};
inline constexpr UINT MaxSource = 4096, BoxWidth = 160, BoxHeight = 90;
template <class T> inline void drop(T*& p) {
    if (p) p->Release();
    p = nullptr;
}
// Reads the picture and scales it to fit 160x90 (never up). False when it is missing, too big or not a picture.
inline bool decode(const std::filesystem::path& file, Thumb& out) {
    IWICImagingFactory* factory = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) return false;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    IWICFormatConverter* converter = nullptr;
    bool ok = false;
    UINT w = 0, h = 0;
    if (SUCCEEDED(factory->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(frame->GetSize(&w, &h)) && w && h && w <= MaxSource && h <= MaxSource) {
        double scale = std::min(1.0, std::min((double)BoxWidth / w, (double)BoxHeight / h));
        UINT tw = std::max(1u, (UINT)(w * scale)), th = std::max(1u, (UINT)(h * scale));
        if (SUCCEEDED(factory->CreateBitmapScaler(&scaler)) && SUCCEEDED(scaler->Initialize(frame, tw, th, WICBitmapInterpolationModeFant)) &&
            SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
            SUCCEEDED(converter->Initialize(scaler, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
            out.pixels.assign((size_t)tw * th * 4, 0);
            ok = SUCCEEDED(converter->CopyPixels(nullptr, tw * 4, (UINT)out.pixels.size(), out.pixels.data()));
            out.width = tw;
            out.height = th;
        }
    }
    drop(converter);
    drop(scaler);
    drop(frame);
    drop(decoder);
    drop(factory);
    return ok;
}
struct Gallery {
    std::map<std::wstring, Thumb> thumbs;
    render::BitmapOwner owner;
    void release() {
        for (auto& entry : thumbs) drop(entry.second.bitmap);
        owner = {};
    }
    void clear() {
        release();
        thumbs.clear();
    }
    // The bitmap of a pack's preview, or nullptr while it is not decoded (`budget` decodes per call chain) or when the pack has none.
    ID2D1Bitmap* bitmap(ID2D1RenderTarget* rt, const std::wstring& id, const std::filesystem::path& file, int& budget) {
        if (file.empty()) return nullptr;
        if (!owner.is(rt)) {
            release();
            owner.take(rt);
        }
        auto& thumb = thumbs[id];
        if (thumb.state == 0) {
            if (budget <= 0) return nullptr;
            --budget;
            thumb.state = decode(file, thumb) ? 1 : 2;
        }
        if (thumb.state != 1) return nullptr;
        if (!thumb.bitmap)
            rt->CreateBitmap(D2D1::SizeU(thumb.width, thumb.height), thumb.pixels.data(), thumb.width * 4,
                             D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)), &thumb.bitmap);
        return thumb.bitmap;
    }
    bool pending(const std::wstring& id, const std::filesystem::path& file) const {
        if (file.empty()) return false;
        auto found = thumbs.find(id);
        return found == thumbs.end() || found->second.state == 0;
    }
};
// ---- The mock desktop of a theme: the picture of the editor card and of preview.png (same drawing, same look as dev/build-theme-previews.ps1)
struct Mock {
    COLORREF bg = 0, fg = 0, accent = 0, muted = 0;
};
inline D2D1_COLOR_F rgb(COLORREF c, float alpha = 1.f) { return D2D1::ColorF(GetRValue(c) / 255.f, GetGValue(c) / 255.f, GetBValue(c) / 255.f, alpha); }
inline COLORREF mix(COLORREF a, COLORREF b, float t) {
    auto channel = [&](int x, int y) { return (int)(x + (y - x) * t + .5f); };
    return RGB(channel(GetRValue(a), GetRValue(b)), channel(GetGValue(a), GetGValue(b)), channel(GetBValue(a), GetBValue(b)));
}
// Draws a 320 x 180 design-space desktop (panel, one big window, two small ones) into `area`.
inline void drawMock(ID2D1RenderTarget* rt, const D2D1_RECT_F& area, const Mock& m) {
    float scale = std::min((area.right - area.left) / 320.f, (area.bottom - area.top) / 180.f);
    float ox = area.left + ((area.right - area.left) - 320.f * scale) / 2, oy = area.top + ((area.bottom - area.top) - 180.f * scale) / 2;
    bool light = GetRValue(m.bg) + GetGValue(m.bg) + GetBValue(m.bg) > 380;
    COLORREF toward = light ? RGB(0, 0, 0) : RGB(255, 255, 255);
    COLORREF panel = mix(m.bg, toward, .10f), card = mix(m.bg, toward, .06f), edge = mix(m.bg, toward, .22f), strip = mix(card, toward, .08f);
    ID2D1SolidColorBrush* brush = nullptr;
    if (FAILED(rt->CreateSolidColorBrush(rgb(m.bg), &brush))) return;
    auto box = [&](float x, float y, float w, float h, float r, COLORREF fill, COLORREF line, bool outline) {
        auto rect = D2D1::RoundedRect(D2D1::RectF(ox + x * scale, oy + y * scale, ox + (x + w) * scale, oy + (y + h) * scale), r * scale, r * scale);
        brush->SetColor(rgb(fill));
        rt->FillRoundedRectangle(rect, brush);
        if (outline) {
            brush->SetColor(rgb(line));
            rt->DrawRoundedRectangle(rect, brush, 1.f);
        }
    };
    box(0, 0, 320, 180, 0, m.bg, m.bg, false);
    box(8, 8, 304, 20, 6, panel, panel, false);
    box(14, 12, 22, 12, 4, m.accent, m.accent, false);
    for (int i = 0; i < 3; ++i) box(42.f + i * 16, 15, 10, 6, 3, m.muted, m.muted, false);
    box(276, 14, 30, 8, 3, m.muted, m.muted, false);
    const float windows[3][4] = {{8, 36, 176, 136}, {192, 36, 120, 64}, {192, 108, 120, 64}};
    for (auto& w : windows) {
        box(w[0], w[1], w[2], w[3], 6, card, edge, true);
        box(w[0] + 1, w[1] + 1, w[2] - 2, 12, 5, strip, strip, false);
        box(w[0] + 8, w[1] + 5, 36, 4, 2, m.muted, m.muted, false);
    }
    box(20, 62, 100, 6, 3, m.fg, m.fg, false);
    box(20, 76, 140, 5, 2, m.muted, m.muted, false);
    box(20, 88, 120, 5, 2, m.muted, m.muted, false);
    box(20, 100, 132, 5, 2, m.muted, m.muted, false);
    box(20, 140, 52, 14, 5, m.accent, m.accent, false);
    box(204, 62, 70, 5, 2, m.fg, m.fg, false);
    box(204, 74, 90, 4, 2, m.muted, m.muted, false);
    box(204, 134, 50, 5, 2, m.accent, m.accent, false);
    box(204, 146, 86, 4, 2, m.muted, m.muted, false);
    render::release(brush);
}
// preview.png of a theme pack: the mock at 320 x 180, drawn into a WIC bitmap and written as PNG.
inline bool savePng(ID2D1Factory* factory, const std::filesystem::path& file, const Mock& m) {
    if (!factory) return false;
    IWICImagingFactory* wic = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return false;
    IWICBitmap* bitmap = nullptr;
    ID2D1RenderTarget* rt = nullptr;
    IWICStream* stream = nullptr;
    IWICBitmapEncoder* encoder = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    IPropertyBag2* options = nullptr;
    bool ok = false;
    const UINT width = 320, height = 180;
    if (SUCCEEDED(wic->CreateBitmap(width, height, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap)) &&
        SUCCEEDED(factory->CreateWicBitmapRenderTarget(bitmap, D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
                                                                                            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.f, 96.f), &rt))) {
        rt->BeginDraw();
        drawMock(rt, D2D1::RectF(0, 0, (float)width, (float)height), m);
        if (SUCCEEDED(rt->EndDraw()) && SUCCEEDED(wic->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(file.c_str(), GENERIC_WRITE)) &&
            SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) && SUCCEEDED(encoder->Initialize(stream, WICBitmapEncoderNoCache)) &&
            SUCCEEDED(encoder->CreateNewFrame(&frame, &options)) && SUCCEEDED(frame->Initialize(options)) && SUCCEEDED(frame->SetSize(width, height))) {
            WICPixelFormatGUID format = GUID_WICPixelFormat32bppPBGRA;
            ok = SUCCEEDED(frame->SetPixelFormat(&format)) && SUCCEEDED(frame->WriteSource(bitmap, nullptr)) && SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
        }
    }
    drop(options);
    drop(frame);
    drop(encoder);
    drop(stream);
    drop(rt);
    drop(bitmap);
    drop(wic);
    if (!ok) {
        std::error_code ignored;
        std::filesystem::remove(file, ignored);
    }
    return ok;
}
} // namespace themepreview
