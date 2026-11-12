#pragma once
// The picture of the panel logo. Any picture the user picks (PNG, JPG, BMP, GIF, ICO, TIFF, WebP when Windows has the codec) is converted
// once into a 128x128 PNG with a transparent margin and the same proportions, stored next to the INI as panel-logo.png. The panel only
// ever reads that one small file, whatever came in. Pure Windows Imaging Component, no libraries of our own.
#include <windows.h>
#include <wincodec.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace logoicon {
constexpr int Side = 128;
constexpr unsigned long long MaxBytes = 64ull << 20; // a source file larger than this is refused
inline std::wstring folderOf(const std::wstring& config) {
    auto cut = config.find_last_of(L"\\/");
    return cut == std::wstring::npos ? std::wstring(L".") : config.substr(0, cut);
}
inline std::wstring finalPath(const std::wstring& config) { return folderOf(config) + L"\\panel-logo.png"; }
inline std::wstring draftPath(const std::wstring& config) { return folderOf(config) + L"\\panel-logo-draft.png"; }
// The picture the panel shows with panelLogoIcon=1: a theme's own logo (`[appearance] panelLogoImage`, a file inside the
// theme pack, theme_pack.hpp) while that file is there, else the user's panel-logo.png. A theme never overwrites the latter.
inline std::wstring shownPath(const std::wstring& config) {
    wchar_t text[1024]{};
    GetPrivateProfileStringW(L"appearance", L"panelLogoImage", L"", text, 1024, config.c_str());
    if (*text && GetFileAttributesW(text) != INVALID_FILE_ATTRIBUTES) return text;
    return finalPath(config);
}
// Fits (width x height) into the square: the size the picture is scaled to (never zero).
inline void fit(unsigned width, unsigned height, unsigned& outWidth, unsigned& outHeight) {
    double scale = std::min((double)Side / std::max(1u, width), (double)Side / std::max(1u, height));
    outWidth = std::max(1u, std::min((unsigned)Side, (unsigned)std::lround(width * scale)));
    outHeight = std::max(1u, std::min((unsigned)Side, (unsigned)std::lround(height * scale)));
}
namespace detail {
template <class T> struct Ptr {
    T* p = nullptr;
    ~Ptr() { if (p) p->Release(); }
    T** operator&() { return &p; }
    T* operator->() const { return p; }
    operator T*() const { return p; }
};
struct ComScope {
    bool owned = false;
    ComScope() {
        auto hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        owned = SUCCEEDED(hr); // RPC_E_CHANGED_MODE: COM is already there in another mode, which is fine
    }
    ~ComScope() { if (owned) CoUninitialize(); }
};
inline bool opens(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info) || (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return false;
    unsigned long long size = ((unsigned long long)info.nFileSizeHigh << 32) | info.nFileSizeLow;
    return size > 0 && size <= MaxBytes;
}
// First frame of a picture as premultiplied BGRA, scaled to `width` x `height` when those are given (> 0).
inline bool decode(IWICImagingFactory* factory, const std::wstring& path, unsigned width, unsigned height, unsigned& outWidth,
                   unsigned& outHeight, std::vector<uint8_t>& pixels) {
    Ptr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder))) return false;
    Ptr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) return false;
    Ptr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(frame, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)))
        return false;
    UINT sw = 0, sh = 0;
    if (FAILED(converter->GetSize(&sw, &sh)) || !sw || !sh || sw > 20000 || sh > 20000) return false;
    IWICBitmapSource* source = converter;
    Ptr<IWICBitmapScaler> scaler;
    if (width && height && (width != sw || height != sh)) {
        if (FAILED(factory->CreateBitmapScaler(&scaler)) || FAILED(scaler->Initialize(converter, width, height, WICBitmapInterpolationModeFant))) return false;
        source = scaler;
        sw = width;
        sh = height;
    }
    outWidth = sw;
    outHeight = sh;
    pixels.assign((size_t)sw * sh * 4, 0);
    return SUCCEEDED(source->CopyPixels(nullptr, sw * 4, (UINT)pixels.size(), pixels.data()));
}
} // namespace detail
// Any picture -> `target` (a 128x128 PNG). False when the file cannot be read as a picture.
inline bool convert(const std::wstring& source, const std::wstring& target) {
    using namespace detail;
    if (!opens(source)) return false;
    ComScope com;
    Ptr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) return false;
    // The size first (a cheap read), then the scaled pixels.
    unsigned fullWidth = 0, fullHeight = 0;
    {
        Ptr<IWICBitmapDecoder> decoder;
        Ptr<IWICBitmapFrameDecode> frame;
        if (FAILED(factory->CreateDecoderFromFilename(source.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) ||
            FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&fullWidth, &fullHeight)) || !fullWidth || !fullHeight)
            return false;
    }
    unsigned scaledWidth = 0, scaledHeight = 0, gotWidth = 0, gotHeight = 0;
    fit(fullWidth, fullHeight, scaledWidth, scaledHeight);
    std::vector<uint8_t> scaled;
    if (!decode(factory, source, scaledWidth, scaledHeight, gotWidth, gotHeight, scaled)) return false;
    std::vector<uint8_t> square((size_t)Side * Side * 4, 0); // transparent, the picture in the middle
    unsigned left = (Side - gotWidth) / 2, top = (Side - gotHeight) / 2;
    for (unsigned row = 0; row < gotHeight; ++row)
        std::copy(scaled.begin() + (size_t)row * gotWidth * 4, scaled.begin() + (size_t)(row + 1) * gotWidth * 4,
                  square.begin() + ((size_t)(top + row) * Side + left) * 4);
    Ptr<IWICBitmap> bitmap;
    if (FAILED(factory->CreateBitmapFromMemory(Side, Side, GUID_WICPixelFormat32bppPBGRA, Side * 4, (UINT)square.size(), square.data(), &bitmap))) return false;
    Ptr<IWICFormatConverter> straight; // PNG stores straight alpha
    if (FAILED(factory->CreateFormatConverter(&straight)) ||
        FAILED(straight->Initialize(bitmap, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)))
        return false;
    Ptr<IWICStream> stream;
    Ptr<IWICBitmapEncoder> encoder;
    Ptr<IWICBitmapFrameEncode> out;
    Ptr<IPropertyBag2> options;
    if (FAILED(factory->CreateStream(&stream)) || FAILED(stream->InitializeFromFilename(target.c_str(), GENERIC_WRITE)) ||
        FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) || FAILED(encoder->Initialize(stream, WICBitmapEncoderNoCache)) ||
        FAILED(encoder->CreateNewFrame(&out, &options)) || FAILED(out->Initialize(options)) || FAILED(out->SetSize(Side, Side)))
        return false;
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(out->SetPixelFormat(&format)) || FAILED(out->WriteSource(straight, nullptr)) || FAILED(out->Commit()) || FAILED(encoder->Commit())) {
        DeleteFileW(target.c_str());
        return false;
    }
    return true;
}
// The converted PNG as premultiplied BGRA for Direct2D.
inline bool load(const std::wstring& path, unsigned& width, unsigned& height, std::vector<uint8_t>& pixels) {
    using namespace detail;
    if (!opens(path)) return false;
    ComScope com;
    Ptr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) return false;
    return decode(factory, path, 0, 0, width, height, pixels);
}
} // namespace logoicon
