#pragma once

#include <windows.h>
#include <wincodec.h>
#include <shobjidl.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>
#include "wallpaper_seed.hpp"

// Background picture support for the top panel bar: path classification, desktop wallpaper resolution,
// WIC bitmap decoding (BGRA premultiplied for Direct2D), cover-crop math, and file picker dialog.
namespace panelwallpaper {

inline constexpr UINT MaxDimW = 2560;
inline constexpr UINT MaxDimH = 1440;
inline constexpr unsigned long long MaxBytes = 24ull * 1024ull * 1024ull;

template <class T> struct Ptr {
    T* p = nullptr;
    ~Ptr() { if (p) p->Release(); }
    T** operator&() { return &p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
    T* get() const { return p; }
};

struct ComScope {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ~ComScope() { if (SUCCEEDED(hr)) CoUninitialize(); }
};

inline std::wstring lower(std::wstring text) {
    for (auto& ch : text) ch = (wchar_t)towlower(ch);
    return text;
}

inline bool validSetting(const std::wstring& value) {
    return value.size() <= 1024 && value.find_first_of(L"\r\n\t") == std::wstring::npos;
}

inline bool isDesktop(const std::wstring& value) {
    return _wcsicmp(value.c_str(), L"desktop") == 0;
}

inline bool pictureName(const std::wstring& path) {
    if (path.empty()) return false;
    auto ext = lower(std::filesystem::path(path).extension().wstring());
    return ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".bmp" ||
           ext == L".gif" || ext == L".ico" || ext == L".tif" || ext == L".tiff" || ext == L".webp";
}

inline std::wstring displayName(const std::wstring& path) {
    if (path.empty()) return {};
    auto name = std::filesystem::path(path).filename().wstring();
    return name.empty() ? path : name;
}

inline std::wstring resolveSourcePath(const std::wstring& setting, std::wstring& cachedDesktop, ULONGLONG& cachedAt,
                                      ULONGLONG now, bool forceRefresh = false) {
    if (setting.empty()) return {};
    if (isDesktop(setting)) {
        if (forceRefresh || cachedAt == 0 || now < cachedAt || now - cachedAt >= 2000) {
            cachedDesktop = wallpaperseed::currentPath();
            cachedAt = now ? now : 1;
        }
        return cachedDesktop;
    }
    return setting;
}

inline std::wstring cacheKey(const std::wstring& path) {
    if (path.empty()) return {};
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info)) return {};
    if (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return {};
    ULONGLONG writeTime = ((ULONGLONG)info.ftLastWriteTime.dwHighDateTime << 32) | info.ftLastWriteTime.dwLowDateTime;
    ULONGLONG size = ((ULONGLONG)info.nFileSizeHigh << 32) | info.nFileSizeLow;
    if (size == 0 || size > MaxBytes) return {};
    return path + L"|" + std::to_wstring(writeTime) + L"|" + std::to_wstring(size);
}

inline void fit(UINT srcW, UINT srcH, UINT maxW, UINT maxH, UINT& outW, UINT& outH) {
    if (srcW == 0 || srcH == 0 || maxW == 0 || maxH == 0) {
        outW = 0;
        outH = 0;
        return;
    }
    if (srcW <= maxW && srcH <= maxH) {
        outW = srcW;
        outH = srcH;
        return;
    }
    double sx = (double)maxW / (double)srcW;
    double sy = (double)maxH / (double)srcH;
    double sc = (std::min)(sx, sy);
    outW = (std::min)(maxW, (std::max)(1u, (UINT)std::lround((double)srcW * sc)));
    outH = (std::min)(maxH, (std::max)(1u, (UINT)std::lround((double)srcH * sc)));
}

inline bool coverRect(float bmpW, float bmpH, float dstLeft, float dstTop, float dstW, float dstH,
                      float& outX, float& outY, float& outScale) {
    if (bmpW <= 0.f || bmpH <= 0.f || dstW <= 0.f || dstH <= 0.f) return false;
    float scale = (std::max)(dstW / bmpW, dstH / bmpH);
    outX = dstLeft + (dstW - bmpW * scale) * 0.5f;
    outY = dstTop + (dstH - bmpH * scale) * 0.5f;
    outScale = scale;
    return true;
}

inline bool load(const std::wstring& path, UINT maxW, UINT maxH, UINT& outW, UINT& outH, std::vector<uint8_t>& pixels) {
    outW = 0;
    outH = 0;
    pixels.clear();
    if (cacheKey(path).empty()) return false;
    ComScope com;
    Ptr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
        return false;
    Ptr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)))
        return false;
    Ptr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) return false;
    UINT srcW = 0, srcH = 0;
    if (FAILED(frame->GetSize(&srcW, &srcH))) return false;
    fit(srcW, srcH, maxW, maxH, outW, outH);
    if (outW == 0 || outH == 0) return false;
    Ptr<IWICBitmapScaler> scaler;
    IWICBitmapSource* source = frame.get();
    if (outW != srcW || outH != srcH) {
        if (SUCCEEDED(factory->CreateBitmapScaler(&scaler)) &&
            SUCCEEDED(scaler->Initialize(frame.get(), outW, outH, WICBitmapInterpolationModeFant))) {
            source = scaler.get();
        } else {
            outW = srcW;
            outH = srcH;
        }
    }
    Ptr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter))) return false;
    if (FAILED(converter->Initialize(source, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                     WICBitmapPaletteTypeCustom)))
        return false;
    UINT stride = outW * 4u;
    pixels.resize((size_t)stride * (size_t)outH);
    if (FAILED(converter->CopyPixels(nullptr, stride, (UINT)pixels.size(), pixels.data()))) {
        pixels.clear();
        outW = 0;
        outH = 0;
        return false;
    }
    return true;
}

inline std::wstring pickPicture(HWND owner, const wchar_t* title, const wchar_t* filterLabel = L"Pictures") {
    ComScope com;
    Ptr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
        return {};
    DWORD options = 0;
    if (SUCCEEDED(dialog->GetOptions(&options)))
        dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR);
    if (title && *title) dialog->SetTitle(title);
    const wchar_t* label = (filterLabel && *filterLabel) ? filterLabel : L"Pictures";
    COMDLG_FILTERSPEC spec{label, L"*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.ico;*.tif;*.tiff;*.webp"};
    dialog->SetFileTypes(1, &spec);
    if (FAILED(dialog->Show(owner))) return {};
    Ptr<IShellItem> item;
    if (FAILED(dialog->GetResult(&item))) return {};
    PWSTR raw = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &raw)) || !raw) return {};
    std::wstring path(raw);
    CoTaskMemFree(raw);
    return path;
}

} // namespace panelwallpaper
