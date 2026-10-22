#pragma once
// Local, optional Windows video playback. No browser/runtime download, audio, network URL or resident player.
// MFPlay is loaded only when a lesson is played. Windows N / missing codecs fall back to the lesson's PNG.
#include "render.hpp"
#include <mfplay.h>
#include <propvarutil.h>
#include <wincodec.h>

namespace onboarding {
class Video {
    HMODULE library_ = nullptr;
    IMFPMediaPlayer* player_ = nullptr;

public:
    bool failed = false;
    HRESULT lastError = S_OK;
    ~Video() { close(); }
    bool open(const std::wstring& path, HWND target) {
        close();
        failed = false;
        lastError = S_OK;
        auto attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY)) {
            failed = true;
            lastError = HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
            return false;
        }
        library_ = LoadLibraryExW(L"mfplay.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        using Create =
            HRESULT(WINAPI*)(LPCWSTR, BOOL, MFP_CREATION_OPTIONS, IMFPMediaPlayerCallback*, HWND, IMFPMediaPlayer**);
        auto create = library_ ? (Create)GetProcAddress(library_, "MFPCreateMediaPlayer") : nullptr;
        lastError = create ? create(path.c_str(), TRUE, MFP_OPTION_NO_MMCSS, nullptr, target, &player_)
                           : HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
        if (FAILED(lastError)) {
            close();
            failed = true;
            return false;
        }
        player_->SetMute(TRUE);
        return true;
    }
    bool exists() const { return player_ != nullptr; }
    MFP_MEDIAPLAYER_STATE state() const {
        MFP_MEDIAPLAYER_STATE value = MFP_MEDIAPLAYER_STATE_EMPTY;
        if (player_) player_->GetState(&value);
        return value;
    }
    bool play() {
        lastError = player_ ? player_->Play() : E_UNEXPECTED;
        return SUCCEEDED(lastError);
    }
    void pause() {
        if (player_) player_->Pause();
    }
    bool seek(double fraction) {
        if (!player_) return false;
        GUID timeFormat{}; // MFP_POSITIONTYPE_100NS (GUID_NULL)
        PROPVARIANT duration{};
        bool ok =
            SUCCEEDED(player_->GetDuration(timeFormat, &duration)) && (duration.vt == VT_UI8 || duration.vt == VT_I8);
        if (ok) {
            PROPVARIANT position{};
            position.vt = VT_I8;
            position.hVal.QuadPart = (LONGLONG)(duration.hVal.QuadPart * std::clamp(fraction, 0., 1.));
            ok = SUCCEEDED(player_->SetPosition(timeFormat, &position));
        }
        PropVariantClear(&duration);
        return ok;
    }
    double fraction() const {
        if (!player_) return 0;
        GUID timeFormat{};
        PROPVARIANT position{}, duration{};
        double result = 0;
        if (SUCCEEDED(player_->GetPosition(timeFormat, &position)) &&
            SUCCEEDED(player_->GetDuration(timeFormat, &duration)) && (position.vt == VT_UI8 || position.vt == VT_I8) &&
            (duration.vt == VT_UI8 || duration.vt == VT_I8) && duration.hVal.QuadPart > 0)
            result = (double)position.hVal.QuadPart / (double)duration.hVal.QuadPart;
        PropVariantClear(&position);
        PropVariantClear(&duration);
        return std::clamp(result, 0., 1.);
    }
    void update() {
        if (player_) player_->UpdateVideo();
    }
    void close() {
        if (player_) {
            player_->Shutdown();
            player_->Release();
            player_ = nullptr;
        }
        if (library_) {
            FreeLibrary(library_);
            library_ = nullptr;
        }
    }
};
inline ID2D1Bitmap* loadPoster(ID2D1RenderTarget* target, const std::wstring& path) {
    IWICImagingFactory* factory = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* converter = nullptr;
    ID2D1Bitmap* bitmap = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr))
        hr = factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand,
                                                &decoder);
    if (SUCCEEDED(hr)) hr = decoder->GetFrame(0, &frame);
    UINT width = 0, height = 0;
    if (SUCCEEDED(hr)) hr = frame->GetSize(&width, &height);
    if (SUCCEEDED(hr) && (!width || !height || width > 1920 || height > 1080)) hr = E_FAIL;
    if (SUCCEEDED(hr)) hr = factory->CreateFormatConverter(&converter);
    if (SUCCEEDED(hr))
        hr = converter->Initialize(frame, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                   WICBitmapPaletteTypeCustom);
    if (SUCCEEDED(hr)) target->CreateBitmapFromWicBitmap(converter, nullptr, &bitmap);
    render::release(converter);
    render::release(frame);
    render::release(decoder);
    render::release(factory);
    return bitmap;
}
inline bool png(IWICImagingFactory* factory, IWICBitmap* bitmap, const std::wstring& path) {
    IWICStream* stream = nullptr;
    IWICBitmapEncoder* encoder = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    HRESULT hr = factory->CreateStream(&stream);
    if (SUCCEEDED(hr)) hr = stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE);
    if (SUCCEEDED(hr)) hr = factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder);
    if (SUCCEEDED(hr)) hr = encoder->Initialize(stream, WICBitmapEncoderNoCache);
    if (SUCCEEDED(hr)) hr = encoder->CreateNewFrame(&frame, nullptr);
    if (SUCCEEDED(hr)) hr = frame->Initialize(nullptr);
    if (SUCCEEDED(hr)) hr = frame->WriteSource(bitmap, nullptr);
    if (SUCCEEDED(hr)) hr = frame->Commit();
    if (SUCCEEDED(hr)) hr = encoder->Commit();
    render::release(frame);
    render::release(encoder);
    render::release(stream);
    return SUCCEEDED(hr);
}
} // namespace onboarding
