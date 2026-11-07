#pragma once
// Audio and video playback for the quick preview through the Media Foundation media engine (the engine of Edge/Chromium on Windows,
// part of Windows): every container and codec Windows can play. Video frames are pulled into a Direct3D texture and read back as
// BGRA pixels for the window's own drawing. All calls come from the window's thread; the engine reports through
// `Notifier` (messages posted to the window). No third-party code.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfmediaengine.h>
#include <atomic>
#include <string>
#include <vector>

namespace peekmedia {
// The attribute ids and class ids of the media engine (the headers only declare them, the import library that defines them is not linked).
static const GUID AttrCallback = {0xc60381b8, 0x83a4, 0x41f8, {0xa3, 0xd0, 0xde, 0x05, 0x07, 0x68, 0x49, 0xa9}};
static const GUID AttrDxgiManager = {0x065702da, 0x1094, 0x486d, {0x86, 0x17, 0xee, 0x7c, 0xc4, 0xee, 0x46, 0x48}};
static const GUID AttrOutputFormat = {0x5066893c, 0x8cf9, 0x42bc, {0x8b, 0x8a, 0x47, 0x22, 0x12, 0xe5, 0x27, 0x26}};
static const GUID ClassFactory = {0xb44392da, 0x499b, 0x446b, {0xa4, 0xcb, 0x00, 0x5f, 0xea, 0xd0, 0xe6, 0xd5}};
static const GUID IidClassFactory = {0x4d645ace, 0x26aa, 0x4688, {0x9b, 0xe1, 0xdf, 0x35, 0x16, 0x99, 0x0b, 0x93}};
static const GUID IidNotify = {0xfee7c112, 0xe776, 0x42b5, {0x9b, 0xbf, 0x00, 0x48, 0x52, 0x4e, 0x2b, 0xd5}};
static const GUID IidEngine = {0x98a1b0bb, 0x03eb, 0x4935, {0xae, 0x7c, 0x93, 0xc1, 0xfa, 0x0e, 0x1c, 0x93}};
static const GUID IidMultithread = {0x9b7e4e00, 0x342c, 0x4106, {0xa1, 0x9f, 0x4f, 0x27, 0x04, 0xf6, 0x89, 0xf0}};
// Events of the engine that reach the window: `wParam` is the MF_MEDIA_ENGINE_EVENT code.
class Notifier final : public IMFMediaEngineNotify {
  public:
    Notifier(HWND window, UINT message) : window_(window), message_(message) {}
    STDMETHODIMP QueryInterface(REFIID id, void** out) override {
        if (!out) return E_POINTER;
        if (IsEqualIID(id, IID_IUnknown) || IsEqualIID(id, IidNotify)) {
            *out = static_cast<IMFMediaEngineNotify*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++references_; }
    STDMETHODIMP_(ULONG) Release() override {
        ULONG left = --references_;
        if (!left) delete this;
        return left;
    }
    STDMETHODIMP EventNotify(DWORD event, DWORD_PTR first, DWORD second) override {
        (void)first;
        (void)second;
        if (alive_ && IsWindow(window_)) PostMessageW(window_, message_, (WPARAM)event, 0);
        return S_OK;
    }
    void detach() { alive_ = false; }

  private:
    HWND window_;
    UINT message_;
    std::atomic<ULONG> references_{1};
    std::atomic<bool> alive_{true};
};
class Player {
  public:
    ~Player() { close(); }
    bool active() const { return engine_ != nullptr; }
    // `video`: the file has pictures (a video container); false = audio only (no Direct3D at all).
    bool open(const std::wstring& path, HWND window, UINT message, bool video) {
        close();
        if (!started_) {
            started_ = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
            if (!started_) return false;
        }
        video_ = video;
        IMFAttributes* attributes = nullptr;
        if (FAILED(MFCreateAttributes(&attributes, 3))) return false;
        notifier_ = new Notifier(window, message);
        attributes->SetUnknown(AttrCallback, notifier_);
        if (video && !createDevice()) {
            attributes->Release();
            close();
            return false;
        }
        if (video) {
            attributes->SetUnknown(AttrDxgiManager, manager_);
            attributes->SetUINT32(AttrOutputFormat, DXGI_FORMAT_B8G8R8A8_UNORM);
        }
        IMFMediaEngineClassFactory* factory = nullptr;
        HRESULT hr = CoCreateInstance(ClassFactory, nullptr, CLSCTX_INPROC_SERVER, IidClassFactory, (void**)&factory);
        if (SUCCEEDED(hr)) hr = factory->CreateInstance(video ? 0 : MF_MEDIA_ENGINE_AUDIOONLY, attributes, &engine_);
        if (factory) factory->Release();
        attributes->Release();
        if (FAILED(hr) || !engine_) {
            close();
            return false;
        }
        BSTR source = SysAllocString(path.c_str());
        hr = engine_->SetSource(source);
        SysFreeString(source);
        if (FAILED(hr)) {
            close();
            return false;
        }
        engine_->SetPreload(MF_MEDIA_ENGINE_PRELOAD_AUTOMATIC);
        engine_->SetVolume(volume_);
        engine_->SetMuted(muted_);
        return true;
    }
    void close() {
        if (notifier_) notifier_->detach();
        if (engine_) {
            engine_->Shutdown();
            engine_->Release();
            engine_ = nullptr;
        }
        if (notifier_) {
            notifier_->Release();
            notifier_ = nullptr;
        }
        releaseTextures();
        if (manager_) {
            manager_->Release();
            manager_ = nullptr;
        }
        if (context_) {
            context_->Release();
            context_ = nullptr;
        }
        if (device_) {
            device_->Release();
            device_ = nullptr;
        }
        width_ = height_ = 0;
    }
    void play() {
        if (engine_) engine_->Play();
    }
    void pause() {
        if (engine_) engine_->Pause();
    }
    void toggle() {
        if (!engine_) return;
        if (engine_->IsPaused() || engine_->IsEnded()) {
            if (engine_->IsEnded()) engine_->SetCurrentTime(0);
            engine_->Play();
        } else
            engine_->Pause();
    }
    bool playing() const { return engine_ && !engine_->IsPaused() && !engine_->IsEnded(); }
    bool ended() const { return engine_ && engine_->IsEnded(); }
    double duration() const {
        double d = engine_ ? engine_->GetDuration() : 0;
        return d == d && d < 1e9 ? d : 0; // NaN while unknown, infinity for a live stream
    }
    double position() const { return engine_ ? engine_->GetCurrentTime() : 0; }
    void seek(double seconds) {
        if (!engine_) return;
        double total = duration();
        if (total > 0) seconds = std::min(std::max(seconds, 0.0), total);
        engine_->SetCurrentTime(std::max(seconds, 0.0));
    }
    double volume() const { return volume_; }
    bool muted() const { return muted_; }
    void setVolume(double v) {
        volume_ = std::min(std::max(v, 0.0), 1.0);
        if (engine_) engine_->SetVolume(volume_);
    }
    void setMuted(bool on) {
        muted_ = on;
        if (engine_) engine_->SetMuted(on ? TRUE : FALSE);
    }
    void loop(bool on) {
        if (engine_) engine_->SetLoop(on ? TRUE : FALSE);
    }
    bool hasVideo() const { return engine_ && engine_->HasVideo(); }
    // The next video frame as BGRA, when the engine has one newer than the last asked for. `fitWidth`/`fitHeight` (live ASCII
    // wallpaper, wallpaper_host.hpp): the GPU scales the frame to that size, cropped to its shape (fill), and only that small
    // picture is read back.
    bool frame(std::vector<uint32_t>& pixels, int& width, int& height, int fitWidth = 0, int fitHeight = 0) {
        if (!engine_ || !video_ || !device_ || !engine_->HasVideo()) return false;
        DWORD w = 0, h = 0;
        if (FAILED(engine_->GetNativeVideoSize(&w, &h)) || !w || !h) return false;
        if (w > 4096 || h > 4096) return false;
        LONGLONG stamp = 0;
        if (engine_->OnVideoStreamTick(&stamp) != S_OK) return false;
        MFVideoNormalizedRect crop{0.f, 0.f, 1.f, 1.f};
        if (fitWidth > 0 && fitHeight > 0) {
            float source = (float)w / h, wanted = (float)fitWidth / fitHeight;
            if (source > wanted) { // wider than the screen: cut the sides
                float keep = wanted / source;
                crop.left = (1.f - keep) / 2.f;
                crop.right = crop.left + keep;
            } else if (source < wanted) {
                float keep = source / wanted;
                crop.top = (1.f - keep) / 2.f;
                crop.bottom = crop.top + keep;
            }
            w = (DWORD)fitWidth;
            h = (DWORD)fitHeight;
        }
        if ((int)w != width_ || (int)h != height_ || !texture_) {
            releaseTextures();
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = w;
            desc.Height = h;
            desc.MipLevels = desc.ArraySize = 1;
            desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.Usage = D3D11_USAGE_DEFAULT;
            desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(device_->CreateTexture2D(&desc, nullptr, &texture_))) return false;
            desc.Usage = D3D11_USAGE_STAGING;
            desc.BindFlags = 0;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (FAILED(device_->CreateTexture2D(&desc, nullptr, &staging_))) {
                releaseTextures();
                return false;
            }
            width_ = (int)w;
            height_ = (int)h;
        }
        RECT target{0, 0, (LONG)w, (LONG)h};
        MFARGB border{0, 0, 0, 255};
        if (FAILED(engine_->TransferVideoFrame(texture_, fitWidth > 0 ? &crop : nullptr, &target, &border))) return false;
        context_->CopyResource(staging_, texture_);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(context_->Map(staging_, 0, D3D11_MAP_READ, 0, &mapped))) return false;
        pixels.resize((size_t)w * h);
        for (DWORD y = 0; y < h; ++y) memcpy(&pixels[(size_t)y * w], (const uint8_t*)mapped.pData + (size_t)y * mapped.RowPitch, (size_t)w * 4);
        context_->Unmap(staging_, 0);
        for (auto& p : pixels) p |= 0xFF000000u;
        width = (int)w;
        height = (int)h;
        return true;
    }
    bool videoNativeSize(int& w, int& h) const {
        DWORD cx = 0, cy = 0;
        if (!engine_ || FAILED(engine_->GetNativeVideoSize(&cx, &cy)) || !cx || !cy) return false;
        w = (int)cx;
        h = (int)cy;
        return true;
    }

  private:
    bool createDevice() {
        UINT flags = D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
        D3D_FEATURE_LEVEL got;
        HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, 3, D3D11_SDK_VERSION, &device_, &got, &context_);
        if (FAILED(hr)) hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, levels, 3, D3D11_SDK_VERSION, &device_, &got, &context_);
        if (FAILED(hr)) return false;
        ID3D10Multithread* multithread = nullptr;
        if (SUCCEEDED(device_->QueryInterface(IidMultithread, (void**)&multithread)) && multithread) {
            multithread->SetMultithreadProtected(TRUE);
            multithread->Release();
        }
        UINT token = 0;
        if (FAILED(MFCreateDXGIDeviceManager(&token, &manager_)) || FAILED(manager_->ResetDevice(device_, token))) return false;
        return true;
    }
    void releaseTextures() {
        if (texture_) {
            texture_->Release();
            texture_ = nullptr;
        }
        if (staging_) {
            staging_->Release();
            staging_ = nullptr;
        }
    }
    static inline bool started_ = false;
    IMFMediaEngine* engine_ = nullptr;
    Notifier* notifier_ = nullptr;
    ID3D11Device* device_ = nullptr;
    ID3D11DeviceContext* context_ = nullptr;
    IMFDXGIDeviceManager* manager_ = nullptr;
    ID3D11Texture2D *texture_ = nullptr, *staging_ = nullptr;
    int width_ = 0, height_ = 0;
    bool video_ = false, muted_ = false;
    double volume_ = 0.8;
};
} // namespace peekmedia
