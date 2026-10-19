#pragma once
// Reads the current wallpaper once per change and keeps its dominant hue in %LOCALAPPDATA%\AetherUI\wallpaper-seed.ini,
// where skin.hpp picks it up (`palette=material`). Called by the core: it is the only place that links WIC for this,
// and every window of the shell reads the same small file instead of decoding the picture itself.
#include "skin.hpp"
#include <wincodec.h>
namespace wallpaperseed {
// Path of the current wallpaper, or empty for a plain colour. For a slideshow Windows keeps the current frame in
// TranscodedWallpaper, so the file's time changes with every slide.
inline std::wstring currentPath() {
    wchar_t path[MAX_PATH]{};
    SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, path, 0);
    return path;
}
inline std::wstring keyFor(const std::wstring& path) {
    if (path.empty()) return L"none";
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return path + L"|missing";
    return path + L"|" + std::to_wstring(((unsigned long long)data.ftLastWriteTime.dwHighDateTime << 32) | data.ftLastWriteTime.dwLowDateTime) +
           L"|" + std::to_wstring(data.nFileSizeLow);
}
inline skin::Seed decode(const std::wstring& path) {
    skin::Seed seed;
    if (path.empty()) return seed;
    IWICImagingFactory* factory = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    IWICFormatConverter* converter = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
        SUCCEEDED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(factory->CreateBitmapScaler(&scaler)) &&
        SUCCEEDED(scaler->Initialize(frame, 128, 72, WICBitmapInterpolationModeFant)) &&
        SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
        SUCCEEDED(converter->Initialize(scaler, GUID_WICPixelFormat32bppBGR, WICBitmapDitherTypeNone, nullptr, 0,
                                        WICBitmapPaletteTypeCustom))) {
        std::vector<uint32_t> pixels(128 * 72);
        if (SUCCEEDED(converter->CopyPixels(nullptr, 128 * 4, (UINT)(pixels.size() * 4), (BYTE*)pixels.data())))
            seed = skin::seedFromPixels(pixels.data(), 128, 72);
    }
    if (converter) converter->Release();
    if (scaler) scaler->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (factory) factory->Release();
    return seed;
}
// Brings the cache up to date; true when the hue the shell should use changed (a reload of the windows is due).
inline bool refresh() {
    auto cache = skin::cachePath();
    auto path = currentPath(), key = keyFor(path);
    wchar_t stored[2048]{};
    GetPrivateProfileStringW(L"seed", L"key", L"", stored, 2048, cache.c_str());
    if (key == stored) return false;
    auto before = skin::readSeed();
    bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    auto seed = decode(path);
    if (com) CoUninitialize();
    wchar_t folder[MAX_PATH]{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", folder, MAX_PATH);
    CreateDirectoryW((std::wstring(folder) + L"\\AetherUI").c_str(), nullptr);
    WritePrivateProfileStringW(L"seed", L"key", key.c_str(), cache.c_str());
    WritePrivateProfileStringW(L"seed", L"valid", seed.valid ? L"1" : L"0", cache.c_str());
    WritePrivateProfileStringW(L"seed", L"hue", std::to_wstring((int)std::lround(seed.hue * 10.f)).c_str(), cache.c_str());
    WritePrivateProfileStringW(L"seed", L"chroma", std::to_wstring((int)std::lround(seed.chroma * 1000.f)).c_str(), cache.c_str());
    auto after = skin::readSeed();
    return before.valid != after.valid || std::fabs(before.hue - after.hue) > 0.5f || std::fabs(before.chroma - after.chroma) > 0.002f;
}
} // namespace wallpaperseed
