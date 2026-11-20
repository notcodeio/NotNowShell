#pragma once
// Screen capture of a rectangle through DXGI Desktop Duplication (NotNowSnip.exe, recording). The desktop image stays on the video card:
// a frame is copied there into a texture of our own, and only the rectangle that is recorded is read back. GDI BitBlt, which the
// recorder used before, copies the whole rectangle through the processor on every frame and misses content that is drawn by the
// video card (video overlays, some games). The recorder falls back to GDI when this class says it cannot capture a rectangle:
// one that spans two monitors, a rotated monitor, the secure desktop, a driver without duplication.
#include "record.hpp"
#include <d3d11.h>
#include <dxgi1_2.h>
namespace rec {
class DesktopDup : public Grabber {
  public:
    ~DesktopDup() override { reset(); }
    // Writes the rectangle (screen coordinates, `w` x `h`, top-down BGRX) into `dst`. When nothing on the screen changed in the
    // `waitMs` given, `dst` is left as it is (it still holds the last picture). False: this rectangle cannot be captured this way.
    bool grab(const RECT& region, uint32_t* dst, int w, int h, DWORD waitMs) override {
        if (failed_ || w <= 0 || h <= 0) return false;
        HMONITOR monitor = MonitorFromRect(&region, MONITOR_DEFAULTTONULL);
        MONITORINFO mi{sizeof(mi)};
        if (!monitor || !GetMonitorInfoW(monitor, &mi) || region.left < mi.rcMonitor.left || region.top < mi.rcMonitor.top ||
            region.right > mi.rcMonitor.right || region.bottom > mi.rcMonitor.bottom)
            return false; // spans two monitors (or none): GDI does that
        if (monitor != monitor_ && !open(monitor, mi.rcMonitor)) return false;
        bool fresh = false;
        if (!acquire(waitMs, fresh)) {
            reset(); // access lost (a mode change, the secure desktop): open it again at the next frame
            return false;
        }
        if (!haveImage_) return false; // nothing seen yet: the caller takes this frame from GDI
        int left = region.left - origin_.x, top = region.top - origin_.y;
        if (!fresh && left == lastLeft_ && top == lastTop_ && w == lastW_ && h == lastH_) return true; // the buffer is current
        if (!staging_ || stagingW_ != w || stagingH_ != h) {
            releaseCom(staging_);
            D3D11_TEXTURE2D_DESC d{};
            d.Width = (UINT)w;
            d.Height = (UINT)h;
            d.MipLevels = d.ArraySize = 1;
            d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            d.SampleDesc.Count = 1;
            d.Usage = D3D11_USAGE_STAGING;
            d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (FAILED(device_->CreateTexture2D(&d, nullptr, &staging_))) return false;
            stagingW_ = w;
            stagingH_ = h;
        }
        D3D11_BOX box{(UINT)left, (UINT)top, 0, (UINT)(left + w), (UINT)(top + h), 1};
        context_->CopySubresourceRegion(staging_, 0, 0, 0, 0, canvas_, 0, &box);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(context_->Map(staging_, 0, D3D11_MAP_READ, 0, &mapped))) return false;
        for (int y = 0; y < h; ++y) memcpy(dst + (size_t)y * w, (const BYTE*)mapped.pData + (size_t)y * mapped.RowPitch, (size_t)w * 4);
        context_->Unmap(staging_, 0);
        lastLeft_ = left;
        lastTop_ = top;
        lastW_ = w;
        lastH_ = h;
        return true;
    }

  private:
    bool open(HMONITOR monitor, const RECT& bounds) {
        reset();
        IDXGIFactory1* factory = nullptr;
        if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)&factory))) return failed_ = true, false;
        IDXGIAdapter1* adapter = nullptr;
        IDXGIOutput* output = nullptr;
        for (UINT a = 0; !output && SUCCEEDED(factory->EnumAdapters1(a, &adapter)); ++a) {
            for (UINT o = 0; SUCCEEDED(adapter->EnumOutputs(o, &output)); ++o) {
                DXGI_OUTPUT_DESC desc{};
                if (SUCCEEDED(output->GetDesc(&desc)) && desc.Monitor == monitor && desc.Rotation <= DXGI_MODE_ROTATION_IDENTITY) break;
                releaseCom(output);
            }
            if (!output) releaseCom(adapter);
        }
        releaseCom(factory);
        if (!output) {
            releaseCom(adapter);
            return failed_ = true, false; // rotated, or not found: this way cannot capture it
        }
        D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
        D3D_FEATURE_LEVEL got{};
        bool ok = SUCCEEDED(D3D11CreateDevice(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 3, D3D11_SDK_VERSION, &device_, &got, &context_));
        IDXGIOutput1* output1 = nullptr;
        ok = ok && SUCCEEDED(output->QueryInterface(__uuidof(IDXGIOutput1), (void**)&output1)) && SUCCEEDED(output1->DuplicateOutput(device_, &dup_));
        releaseCom(output1);
        releaseCom(output);
        releaseCom(adapter);
        if (!ok) {
            reset();
            failed_ = ++attempts_ >= 3; // the first tries may meet a mode change; after three it is final
            return false;
        }
        DXGI_OUTDUPL_DESC dd{};
        dup_->GetDesc(&dd);
        D3D11_TEXTURE2D_DESC d{};
        d.Width = dd.ModeDesc.Width;
        d.Height = dd.ModeDesc.Height;
        d.MipLevels = d.ArraySize = 1;
        d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_DEFAULT;
        if (dd.ModeDesc.Format != DXGI_FORMAT_B8G8R8A8_UNORM || FAILED(device_->CreateTexture2D(&d, nullptr, &canvas_))) {
            reset();
            return failed_ = true, false;
        }
        monitor_ = monitor;
        origin_ = POINT{bounds.left, bounds.top};
        return true;
    }
    bool acquire(DWORD waitMs, bool& fresh) {
        fresh = false;
        if (!dup_) return false;
        DXGI_OUTDUPL_FRAME_INFO info{};
        IDXGIResource* resource = nullptr;
        HRESULT hr = dup_->AcquireNextFrame(waitMs, &info, &resource);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) return true;
        if (FAILED(hr)) return false;
        ID3D11Texture2D* image = nullptr;
        if (info.LastPresentTime.QuadPart != 0 && resource && SUCCEEDED(resource->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&image))) {
            context_->CopyResource(canvas_, image);
            haveImage_ = true;
            fresh = true;
        }
        releaseCom(image);
        releaseCom(resource);
        dup_->ReleaseFrame();
        return true;
    }
    void reset() {
        releaseCom(staging_);
        releaseCom(canvas_);
        releaseCom(dup_);
        releaseCom(context_);
        releaseCom(device_);
        monitor_ = nullptr;
        haveImage_ = false;
        lastW_ = lastH_ = 0;
        stagingW_ = stagingH_ = 0;
    }
    ID3D11Device* device_ = nullptr;
    ID3D11DeviceContext* context_ = nullptr;
    IDXGIOutputDuplication* dup_ = nullptr;
    ID3D11Texture2D* canvas_ = nullptr;  // the whole monitor, kept between frames (a frame of the duplication holds only what changed)
    ID3D11Texture2D* staging_ = nullptr; // the recorded rectangle, readable by the processor
    HMONITOR monitor_ = nullptr;
    POINT origin_{};
    bool haveImage_ = false, failed_ = false;
    int attempts_ = 0, stagingW_ = 0, stagingH_ = 0, lastLeft_ = 0, lastTop_ = 0, lastW_ = 0, lastH_ = 0;
};
} // namespace rec
