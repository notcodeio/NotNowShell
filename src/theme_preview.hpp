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
} // namespace themepreview
