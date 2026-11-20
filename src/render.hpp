#pragma once
// Direct2D + DirectWrite drawing presented through DirectComposition.
// Each NotNow Shell surface window (WS_EX_NOREDIRECTIONBITMAP) owns a composition
// swap chain with per-pixel alpha, so rounded and translucent shapes need no
// layered-window tricks. One D3D11/D2D device is shared by all surfaces of a
// module. Any failure leaves `ok()` false and the caller falls back to GDI.
#include "common.hpp"
#include "icon_pixels.hpp"
#include "render_share.hpp"
#ifndef WS_EX_NOREDIRECTIONBITMAP
#define WS_EX_NOREDIRECTIONBITMAP 0x00200000L
#endif
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d2d1_1.h>
#include <d2d1_1helper.h>
#include <dwrite.h>
#include <dcomp.h>
#include <atomic>
#include <map>
#include <mutex>
#include <vector>

namespace render {
template <class T> inline void release(T*& p) {
    if (p) p->Release();
    p = nullptr;
}
// Grows whenever a device context or an HWND render target is created in this module.
inline std::atomic<unsigned> targetEpoch{0};
// Bitmaps belong to the render target that made them. The address alone does not say "same target": a target created
// after a device loss can come back at the address of the one that was released.
struct BitmapOwner {
    const void* target = nullptr;
    unsigned epoch = 0;
    bool is(const void* rt) const { return rt && rt == target && epoch == targetEpoch; }
    void take(const void* rt) {
        target = rt;
        epoch = targetEpoch;
    }
    explicit operator bool() const { return target != nullptr; }
};
struct Device {
    ID3D11Device* d3d = nullptr;
    IDXGIDevice* dxgi = nullptr;
    IDXGIFactory2* factory = nullptr;
    ID2D1Factory1* d2dFactory = nullptr;
    ID2D1Device* d2d = nullptr;
    ID2D1DeviceContext* dc = nullptr;
    IDWriteFactory* write = nullptr;
    IDCompositionDevice* composition = nullptr;
    bool failed = false;
    unsigned epoch = 0; // grows with every device created (see lost())
    bool shared = false;     // d3d came from the core's slot (render_share.hpp)
    unsigned shareGeneration = 0;
    // Factories only: enough for HWND render targets (no Direct3D device).
    bool factories() {
        if (d2dFactory && write) return true;
        D2D1_FACTORY_OPTIONS options{};
        if (!d2dFactory && FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1),
                                                    &options, (void**)&d2dFactory)))
            return false;
        if (!write && FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&write)))
            return false;
        return true;
    }
    bool ready() {
        if (dc) return true;
        if (failed) return false;
        if (!factories()) {
            failed = true;
            return false;
        }
        HRESULT hr = acquireShared() ? S_OK : create(&d3d);
        IDXGIAdapter* adapter = nullptr;
        if (SUCCEEDED(hr)) hr = d3d->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgi);
        if (SUCCEEDED(hr)) hr = dxgi->GetAdapter(&adapter);
        if (SUCCEEDED(hr)) hr = adapter->GetParent(__uuidof(IDXGIFactory2), (void**)&factory);
        release(adapter);
        if (SUCCEEDED(hr)) hr = d2dFactory->CreateDevice(dxgi, &d2d);
        if (SUCCEEDED(hr)) hr = d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &dc);
        using CompositionFn = HRESULT(WINAPI*)(IDXGIDevice*, REFIID, void**);
        static auto createComposition = (CompositionFn)GetProcAddress(LoadLibraryExW(L"dcomp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32), "DCompositionCreateDevice");
        if (SUCCEEDED(hr)) hr = createComposition ? createComposition(dxgi, __uuidof(IDCompositionDevice), (void**)&composition) : E_NOINTERFACE;
        if (FAILED(hr)) {
            reset();
            failed = true;
            return false;
        }
        dc->SetUnitMode(D2D1_UNIT_MODE_PIXELS);
        dc->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        ++epoch;
        ++targetEpoch;
        return true;
    }
    // The GPU device went away (driver update, TDR, adapter change): drop everything built on it. The factories stay, so
    // geometries and text formats made from them remain valid. Every Surface and every cached bitmap compares `epoch`
    // and rebuilds itself on the next paint; a counter, not the `dc` address, which the next device may reuse.
    void lost() {
        release(composition);
        release(dc);
        release(d2d);
        release(factory);
        release(dxgi);
        release(d3d);
        releaseShared();
    }
    // d3d11.dll and dcomp.dll are loaded on first use, not imported: a flyout that draws in software (HwndTarget::software)
    // never loads dcomp.dll now. d3d11/dxgi still come in with Direct2D's own software rasteriser (WARP, ~17 ms for the
    // first software target of a process, measured 22.10.2026; warming it on a thread at start did not pay: the loader
    // lock it holds delays the main thread as much as it saves).
    static HRESULT create(ID3D11Device** out) {
        using CreateFn = HRESULT(WINAPI*)(IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL*, UINT, UINT,
                                          ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);
        static auto createDevice = (CreateFn)GetProcAddress(LoadLibraryExW(L"d3d11.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32), "D3D11CreateDevice");
        if (!createDevice) return E_NOINTERFACE;
        UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        HRESULT hr = createDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION, out, nullptr, nullptr);
        if (FAILED(hr))
            hr = createDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION, out, nullptr, nullptr);
        return hr;
    }
    // The core's slot, or null in a process that does not offer one.
    static rendershare::Slot* slot() {
        static auto get = (rendershare::SlotFn)GetProcAddress(GetModuleHandleW(nullptr), "NotNowDeviceShare");
        return get ? get() : nullptr;
    }
    // Takes the device every module of the core draws with (made here when there is none yet, or when the one there was
    // removed). Each module keeps its own Direct2D and DirectComposition devices on top of it.
    bool acquireShared() {
        auto s = slot();
        if (!s || (s->thread && s->thread != GetCurrentThreadId())) return false;
        auto current = (ID3D11Device*)s->d3d;
        if (current && FAILED(current->GetDeviceRemovedReason())) { // users still holding it notice their own loss
            current->Release();
            s->d3d = nullptr;
            s->users = 0;
            ++s->generation;
        }
        if (!s->d3d) {
            ID3D11Device* fresh = nullptr;
            if (FAILED(create(&fresh))) return false;
            s->d3d = fresh;
        }
        s->thread = GetCurrentThreadId();
        ++s->users;
        d3d = (ID3D11Device*)s->d3d;
        d3d->AddRef();
        shared = true;
        shareGeneration = s->generation;
        return true;
    }
    // The last user lets the device go, so park() still gives the GPU back once every module parked.
    void releaseShared() {
        if (!shared) return;
        shared = false;
        auto s = slot();
        if (!s || s->generation != shareGeneration || !s->users || --s->users) return;
        ((ID3D11Device*)s->d3d)->Release();
        s->d3d = nullptr;
        ++s->generation;
    }
    // True when Direct3D reports the device removed (a failed call is then a device loss, not a bad argument).
    bool removed() const { return d3d && FAILED(d3d->GetDeviceRemovedReason()); }
    void reset() {
        lost();
        release(write);
        release(d2dFactory);
    }
};
inline bool deviceGone(HRESULT hr) {
    return hr == (HRESULT)D2DERR_RECREATE_TARGET || hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET;
}
struct Surface;
struct HwndTarget;
inline void track(Surface* surface);
inline void untrack(Surface* surface);
inline void track(HwndTarget* target);
inline void untrack(HwndTarget* target);
struct Surface {
    Surface() = default;
    Surface(const Surface&) = delete;
    Surface& operator=(const Surface&) = delete;
    ~Surface() { untrack(this); }
    Device* device = nullptr;
    HWND window = nullptr;
    IDXGISwapChain1* swap = nullptr;
    IDCompositionTarget* target = nullptr;
    IDCompositionVisual* visual = nullptr;
    UINT width = 0, height = 0;
    BOOL composeAboveChildren = TRUE;
    unsigned epoch = 0; // the device generation the swap chain was made on
    bool ok() const { return swap && device && device->dc && epoch == device->epoch; }
    bool attach(Device& d, HWND w, BOOL aboveChildren = TRUE) {
        track(this);
        device = &d;
        window = w;
        composeAboveChildren = aboveChildren;
        return ensure();
    }
    bool ensure() {
        if (ok()) return true;
        if (swap) detach(); // made on a device that is gone (another surface of the module saw the loss first)
        if (!device || !device->ready()) return false;
        RECT r;
        GetClientRect(window, &r);
        width = (UINT)std::max(1L, r.right);
        height = (UINT)std::max(1L, r.bottom);
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = width;
        desc.Height = height;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
        HRESULT hr = device->factory->CreateSwapChainForComposition(device->d3d, &desc, nullptr, &swap);
        if (SUCCEEDED(hr)) hr = device->composition->CreateTargetForHwnd(window, composeAboveChildren, &target);
        if (SUCCEEDED(hr)) hr = device->composition->CreateVisual(&visual);
        if (SUCCEEDED(hr)) hr = visual->SetContent(swap);
        if (SUCCEEDED(hr)) hr = target->SetRoot(visual);
        if (SUCCEEDED(hr)) hr = device->composition->Commit();
        if (FAILED(hr)) {
            detach();
            if (deviceGone(hr) || device->removed()) device->lost();
            return false;
        }
        epoch = device->epoch;
        return true;
    }
    void detach() {
        release(visual);
        release(target);
        release(swap);
    }
    // Returns the device context with the back buffer bound, or nullptr.
    ID2D1DeviceContext* begin() {
        if (!ensure()) return nullptr;
        RECT r;
        GetClientRect(window, &r);
        UINT w = (UINT)std::max(1L, r.right), h = (UINT)std::max(1L, r.bottom);
        if (w != width || h != height) {
            device->dc->SetTarget(nullptr);
            HRESULT resized = swap->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0);
            if (FAILED(resized)) {
                detach();
                if (deviceGone(resized) || device->removed()) device->lost();
                return nullptr;
            }
            width = w;
            height = h;
        }
        IDXGISurface* buffer = nullptr;
        ID2D1Bitmap1* bitmap = nullptr;
        auto props = D2D1::BitmapProperties1((D2D1_BITMAP_OPTIONS)(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW),
                                             D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        HRESULT hr = swap->GetBuffer(0, __uuidof(IDXGISurface), (void**)&buffer);
        if (SUCCEEDED(hr)) hr = device->dc->CreateBitmapFromDxgiSurface(buffer, &props, &bitmap);
        release(buffer);
        if (FAILED(hr)) {
            release(bitmap);
            if (deviceGone(hr) || device->removed()) {
                detach();
                device->lost();
            }
            return nullptr;
        }
        device->dc->SetTarget(bitmap);
        release(bitmap);
        device->dc->BeginDraw();
        device->dc->Clear(D2D1::ColorF(0, 0, 0, 0));
        return device->dc;
    }
    void end() { finish(device->dc->EndDraw()); }
    // `drawn` is what EndDraw returned (tests pass a device loss here). A loss seen by one surface is a loss for every
    // surface of the device: the others notice it through the epoch.
    void finish(HRESULT drawn) {
        device->dc->SetTarget(nullptr);
        HRESULT hr = deviceGone(drawn) ? drawn : swap->Present(0, 0);
        if (deviceGone(hr)) {
            detach();
            device->lost();
            InvalidateRect(window, nullptr, FALSE);
        }
    }
};
// Target for windows that keep GDI child controls (an EDIT box cannot draw into a composition-only window).
// In the core (the slot of render_share.hpp exists) it is a blt-model swap chain on the shared Direct3D device: a window
// render target of the default type makes Direct2D create a Direct3D device of its own (measured 22.10.2026: +11 driver
// threads, +14 MB in the core). Blt presents into the window's redirection surface, so layered alpha and child windows
// work as with the window render target (probe: LWA_ALPHA 128 blends, the EDIT stays on top). Elsewhere, or when the
// swap chain cannot be made: the plain HWND render target.
struct HwndTarget {
    HwndTarget() = default;
    HwndTarget(const HwndTarget&) = delete;
    HwndTarget& operator=(const HwndTarget&) = delete;
    ~HwndTarget() { untrack(this); }
    ID2D1HwndRenderTarget* target = nullptr;
    IDXGISwapChain1* swap = nullptr;
    Device* chainDevice = nullptr;
    HWND chainWindow = nullptr;
    unsigned chainEpoch = 0;
    UINT width = 0, height = 0;
    // Short-lived helper windows (mixer, control): the default target loads the GPU driver, ~190 ms in a fresh process;
    // the CPU rasteriser starts at once and is plenty for a small flyout.
    bool software = false;
    // Lets go of the window target or swap chain (window destroyed, GPU parked); the next begin() makes a new one.
    void drop() {
        release(target);
        release(swap);
        chainDevice = nullptr;
    }
    ID2D1DeviceContext* beginChain(Device& device, HWND window) {
        if (!device.ready()) {
            release(swap);
            return nullptr;
        }
        if (swap && (chainDevice != &device || chainEpoch != device.epoch || chainWindow != window)) release(swap);
        RECT r;
        GetClientRect(window, &r);
        UINT w = (UINT)std::max(1L, r.right), h = (UINT)std::max(1L, r.bottom);
        if (!swap) {
            DXGI_SWAP_CHAIN_DESC1 desc{};
            desc.Width = w;
            desc.Height = h;
            desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            desc.BufferCount = 1;
            desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
            if (FAILED(device.factory->CreateSwapChainForHwnd(device.d3d, window, &desc, nullptr, nullptr, &swap))) {
                release(swap);
                return nullptr;
            }
            device.factory->MakeWindowAssociation(window, DXGI_MWA_NO_WINDOW_CHANGES | DXGI_MWA_NO_ALT_ENTER);
            chainDevice = &device;
            chainWindow = window;
            chainEpoch = device.epoch;
            width = w;
            height = h;
            ++targetEpoch;
            track(this);
        } else if (w != width || h != height) {
            device.dc->SetTarget(nullptr);
            HRESULT resized = swap->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0);
            if (FAILED(resized)) {
                release(swap);
                if (deviceGone(resized) || device.removed()) device.lost();
                return nullptr;
            }
            width = w;
            height = h;
        }
        IDXGISurface* buffer = nullptr;
        ID2D1Bitmap1* bitmap = nullptr;
        auto props = D2D1::BitmapProperties1((D2D1_BITMAP_OPTIONS)(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW),
                                             D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
        HRESULT hr = swap->GetBuffer(0, __uuidof(IDXGISurface), (void**)&buffer);
        if (SUCCEEDED(hr)) hr = device.dc->CreateBitmapFromDxgiSurface(buffer, &props, &bitmap);
        release(buffer);
        if (FAILED(hr)) {
            release(bitmap);
            release(swap);
            if (deviceGone(hr) || device.removed()) device.lost();
            return nullptr;
        }
        device.dc->SetTarget(bitmap);
        release(bitmap);
        device.dc->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE); // opaque target: ClearType, as the window target had
        device.dc->BeginDraw();
        return device.dc;
    }
    ID2D1RenderTarget* begin(Device& device, HWND window) {
        if (!software && !target && Device::slot())
            if (auto dc = beginChain(device, window)) return dc;
        if (!device.factories()) return nullptr;
        RECT r;
        GetClientRect(window, &r);
        auto size = D2D1::SizeU((UINT32)std::max(1L, r.right), (UINT32)std::max(1L, r.bottom));
        if (!target) {
            auto props = D2D1::RenderTargetProperties(software ? D2D1_RENDER_TARGET_TYPE_SOFTWARE : D2D1_RENDER_TARGET_TYPE_DEFAULT,
                                                      D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
                                                      96.f, 96.f);
            if (FAILED(device.d2dFactory->CreateHwndRenderTarget(props, D2D1::HwndRenderTargetProperties(window, size),
                                                                 &target)))
                return nullptr;
            ++targetEpoch;
            track(this);
            target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
        } else if (target->GetPixelSize().width != size.width || target->GetPixelSize().height != size.height)
            target->Resize(size);
        target->BeginDraw();
        return target;
    }
    void end() {
        if (swap && chainDevice && chainDevice->dc) {
            auto& device = *chainDevice;
            HRESULT drawn = device.dc->EndDraw();
            device.dc->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE); // the module's composition surfaces are transparent
            device.dc->SetTarget(nullptr);
            // No wait for the vertical blank: the core's UI thread runs every module, and animations are paced by vsync::Pump.
            HRESULT hr = deviceGone(drawn) ? drawn : swap->Present(0, 0);
            if (deviceGone(hr)) {
                release(swap);
                device.lost();
                InvalidateRect(chainWindow, nullptr, FALSE);
            }
            return;
        }
        if (target && target->EndDraw() == (HRESULT)D2DERR_RECREATE_TARGET) release(target);
    }
};
// Every surface and window target of this module, so the GPU can be given back as a whole (park). Never destroyed: a
// static object of the module may outlive the registry otherwise.
struct Registry {
    std::mutex lock;
    std::vector<Surface*> surfaces;
    std::vector<HwndTarget*> targets;
};
inline Registry& registry() {
    static Registry* all = new Registry;
    return *all;
}
inline void track(Surface* surface) {
    std::lock_guard<std::mutex> guard(registry().lock);
    auto& all = registry().surfaces;
    if (std::find(all.begin(), all.end(), surface) == all.end()) all.push_back(surface);
}
inline void untrack(Surface* surface) {
    std::lock_guard<std::mutex> guard(registry().lock);
    auto& all = registry().surfaces;
    all.erase(std::remove(all.begin(), all.end(), surface), all.end());
}
inline void track(HwndTarget* target) {
    std::lock_guard<std::mutex> guard(registry().lock);
    auto& all = registry().targets;
    if (std::find(all.begin(), all.end(), target) == all.end()) all.push_back(target);
}
inline void untrack(HwndTarget* target) {
    std::lock_guard<std::mutex> guard(registry().lock);
    auto& all = registry().targets;
    all.erase(std::remove(all.begin(), all.end(), target), all.end());
}
// Gives the GPU back: every swap chain on `device` and every window render target of the module go, then the device itself
// (a vendor driver keeps worker threads busy for each live device, a fraction of a millisecond each, and its video memory
// is the game's). Whatever draws next rebuilds what it needs, exactly as after a device loss; the caller releases its own
// bitmaps first. UI thread of the module only.
// Returns how many references to the Direct3D device something else still holds afterwards (0 = the driver can let it go).
// A window render target of the default type draws through a Direct3D device that Direct2D creates and keeps inside the
// factory: it outlives the target (one driver thread, ~1 ms/s, measured in tests/game_idle.cpp with the launcher), so a
// module that made one gets a new factory too. Nothing keeps factory objects between paints (geometries and stroke styles
// are made per draw), so the next paint simply starts on the new one.
inline unsigned park(Device& device) {
    bool windowTargets = false;
    {
        std::lock_guard<std::mutex> guard(registry().lock);
        for (auto surface : registry().surfaces)
            if (surface->device == &device) surface->detach();
        for (auto target : registry().targets) target->drop();
        windowTargets = !registry().targets.empty();
    }
    if (device.dc) device.dc->SetTarget(nullptr);
    auto d3d = device.d3d;
    if (d3d) d3d->AddRef();
    device.lost();
    if (windowTargets) release(device.d2dFactory);
    ++targetEpoch;
    return d3d ? d3d->Release() : 0;
}
inline D2D1_COLOR_F color(COLORREF c, float alpha = 1.f) {
    return D2D1::ColorF(GetRValue(c) / 255.f, GetGValue(c) / 255.f, GetBValue(c) / 255.f, alpha);
}
inline uint32_t rgbOf(COLORREF c) { return ((uint32_t)GetRValue(c) << 16) | ((uint32_t)GetGValue(c) << 8) | GetBValue(c); }
inline D2D1_RECT_F rect(const RECT& r) { return D2D1::RectF((float)r.left, (float)r.top, (float)r.right, (float)r.bottom); }
// Draws one line of text vertically centred in `box`; returns false when DirectWrite refused.
inline bool text(ID2D1RenderTarget* dc, IDWriteFactory* write, const std::wstring& value, const RECT& box,
                 const wchar_t* face, float size, DWRITE_FONT_WEIGHT weight, D2D1_COLOR_F fill,
                 DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING) {
    IDWriteTextFormat* format = nullptr;
    if (FAILED(write->CreateTextFormat(face, nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size,
                                       L"", &format)))
        return false;
    format->SetTextAlignment(align);
    format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
    IDWriteInlineObject* ellipsis = nullptr;
    if (SUCCEEDED(write->CreateEllipsisTrimmingSign(format, &ellipsis))) format->SetTrimming(&trimming, ellipsis);
    ID2D1SolidColorBrush* brush = nullptr;
    dc->CreateSolidColorBrush(fill, &brush);
    if (brush) dc->DrawText(value.c_str(), (UINT32)value.size(), format, rect(box), brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    release(brush);
    release(ellipsis);
    release(format);
    return true;
}
// DirectWrite centres the line box, not the letters: in a font whose capitals sit high in its line (most monospaced ones) a
// short label of capitals or digits ("RU", "80%") rides above or below a glyph centred on the same line. This is how many pixels
// down (negative: up) such a label has to move so that the capitals themselves are centred (Segoe UI: about 1 px up at 17 px).
inline float capShift(IDWriteFactory* write, const wchar_t* face, DWRITE_FONT_WEIGHT weight, float size) {
    static std::map<std::pair<std::wstring, int>, float> ratios;
    auto key = std::make_pair(std::wstring(face ? face : L""), (int)weight);
    auto found = ratios.find(key);
    if (found == ratios.end()) {
        float ratio = 0.f;
        IDWriteFontCollection* collection = nullptr;
        if (write && face && SUCCEEDED(write->GetSystemFontCollection(&collection, FALSE)) && collection) {
            UINT32 index = 0;
            BOOL exists = FALSE;
            IDWriteFontFamily* family = nullptr;
            IDWriteFont* font = nullptr;
            if (SUCCEEDED(collection->FindFamilyName(face, &index, &exists)) && exists && SUCCEEDED(collection->GetFontFamily(index, &family)) && family &&
                SUCCEEDED(family->GetFirstMatchingFont(weight, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, &font)) && font) {
                DWRITE_FONT_METRICS metrics{};
                font->GetMetrics(&metrics);
                if (metrics.designUnitsPerEm > 0)
                    ratio = (metrics.capHeight / 2.f - (metrics.ascent - metrics.descent) / 2.f) / (float)metrics.designUnitsPerEm;
            }
            release(font);
            release(family);
            release(collection);
        }
        found = ratios.emplace(key, std::clamp(ratio, -.2f, .2f)).first;
    }
    return found->second * size;
}
// Word-wrapped text anchored to the top-left of `box`, clipped with an ellipsis at the bottom.
inline bool paragraph(ID2D1RenderTarget* dc, IDWriteFactory* write, const std::wstring& value, const RECT& box,
                      const wchar_t* face, float size, DWRITE_FONT_WEIGHT weight, D2D1_COLOR_F fill) {
    IDWriteTextFormat* format = nullptr;
    if (FAILED(write->CreateTextFormat(face, nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size,
                                       L"", &format)))
        return false;
    format->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
    IDWriteInlineObject* ellipsis = nullptr;
    if (SUCCEEDED(write->CreateEllipsisTrimmingSign(format, &ellipsis))) format->SetTrimming(&trimming, ellipsis);
    ID2D1SolidColorBrush* brush = nullptr;
    dc->CreateSolidColorBrush(fill, &brush);
    if (brush) dc->DrawText(value.c_str(), (UINT32)value.size(), format, rect(box), brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    release(brush);
    release(ellipsis);
    release(format);
    return true;
}
inline void fillRound(ID2D1RenderTarget* dc, const D2D1_RECT_F& r, float radius, D2D1_COLOR_F fill) {
    ID2D1SolidColorBrush* brush = nullptr;
    dc->CreateSolidColorBrush(fill, &brush);
    if (brush) dc->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), brush);
    release(brush);
}
inline void strokeRound(ID2D1RenderTarget* dc, const D2D1_RECT_F& r, float radius, D2D1_COLOR_F stroke, float width) {
    ID2D1SolidColorBrush* brush = nullptr;
    dc->CreateSolidColorBrush(stroke, &brush);
    if (brush) dc->DrawRoundedRectangle(D2D1::RoundedRect(r, radius, radius), brush, width);
    release(brush);
}
// Premultiplied D2D bitmap of an icon: it is drawn over black and over white to recover per-pixel alpha, whatever
// kind of icon it is. Null when GDI or Direct2D refuse. The bitmap belongs to `dc`'s device.
// With `background` (0xRRGGBB of the bar the icon sits on) a colourless icon that would vanish there is recoloured
// (iconpixels::adaptToBackground) with `foreground`.
inline bool iconPixelData(HICON icon, int size, uint32_t background, uint32_t foreground, std::vector<uint8_t>& pixels) {
    if (!icon || size <= 0) return false;
    // GDI stretches an icon badly when `size` is not one of the sizes stored in it (30 px from a 32 px image comes out
    // jagged): draw at the next standard size, where Windows picks a real image, then shrink smoothly to `size`.
    const int target = size;
    for (int standard : {16, 24, 32, 48, 64, 96, 128, 256})
        if (standard >= target) { size = standard; break; }
    if (size < target) size = target;
    // An icon whose own picture is much larger than the target (a 64 or 256 px image): GDI would throw pixels away when it
    // shrinks it. Draw it at its own size, where nothing is resampled, and let the area average below shrink it smoothly.
    {
        ICONINFO own{};
        if (GetIconInfo(icon, &own)) {
            BITMAP measured{};
            HBITMAP picture = own.hbmColor ? own.hbmColor : own.hbmMask;
            if (picture && GetObjectW(picture, sizeof measured, &measured) && measured.bmWidth >= target * 3 / 2 && measured.bmWidth <= 256 &&
                measured.bmWidth == (own.hbmColor ? measured.bmHeight : measured.bmHeight / 2))
                size = measured.bmWidth;
            if (own.hbmColor) DeleteObject(own.hbmColor);
            if (own.hbmMask) DeleteObject(own.hbmMask);
        }
    }
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), size, -size, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    size_t count = (size_t)size * size;
    std::vector<uint8_t> pass[2];
    auto memory = CreateCompatibleDC(nullptr);
    bool ok = memory != nullptr;
    for (int k = 0; k < 2 && ok; ++k) {
        void* bits = nullptr;
        auto dib = CreateDIBSection(memory, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!dib || !bits) {
            ok = false;
            break;
        }
        auto old = SelectObject(memory, dib);
        memset(bits, k ? 0xFF : 0x00, count * 4);
        DrawIconEx(memory, 0, 0, icon, size, size, 0, nullptr, DI_NORMAL);
        GdiFlush();
        pass[k].assign((uint8_t*)bits, (uint8_t*)bits + count * 4);
        SelectObject(memory, old);
        DeleteObject(dib);
    }
    if (memory) DeleteDC(memory);
    if (!ok) return false;
    pixels.assign(count * 4, 0);
    iconpixels::resolve(pass[0].data(), pass[1].data(), pixels.data(), count);
    if (size != target) {
        // Area average on premultiplied pixels: every source pixel contributes by the share of the target pixel it covers.
        std::vector<uint8_t> small((size_t)target * target * 4);
        double scale = (double)size / target;
        for (int y = 0; y < target; ++y)
            for (int x = 0; x < target; ++x) {
                double y0 = y * scale, y1 = (y + 1) * scale, x0 = x * scale, x1 = (x + 1) * scale, sum[4] = {0, 0, 0, 0}, weight = 0;
                for (int sy = (int)y0; sy < size && sy < y1; ++sy) {
                    double wy = std::min<double>(sy + 1, y1) - std::max<double>(sy, y0);
                    for (int sx = (int)x0; sx < size && sx < x1; ++sx) {
                        double w = wy * (std::min<double>(sx + 1, x1) - std::max<double>(sx, x0));
                        const uint8_t* s = pixels.data() + ((size_t)sy * size + sx) * 4;
                        for (int c = 0; c < 4; ++c) sum[c] += s[c] * w;
                        weight += w;
                    }
                }
                for (int c = 0; c < 4; ++c) small[((size_t)y * target + x) * 4 + c] = (uint8_t)(weight > 0 ? sum[c] / weight + .5 : 0);
            }
        pixels.swap(small);
        size = target;
        count = (size_t)target * target;
    }
    if (background != 0xFFFFFFFFu) iconpixels::adaptToBackground(pixels.data(), count, background, foreground);
    return true;
}
// Destination of an icon bitmap: its corner on a whole pixel, so a bitmap drawn at its own size lands pixel for pixel
// (a half-pixel offset smears every edge).
inline D2D1_RECT_F iconRect(float cx, float cy, float half) {
    float left = std::floor(cx - half + .5f), top = std::floor(cy - half + .5f);
    return D2D1::RectF(left, top, left + 2 * half, top + 2 * half);
}
inline ID2D1Bitmap* iconBitmap(ID2D1DeviceContext* dc, HICON icon, int size, uint32_t background = 0xFFFFFFFFu, uint32_t foreground = 0) {
    std::vector<uint8_t> pixels;
    if (!dc || !iconPixelData(icon, size, background, foreground, pixels)) return nullptr;
    ID2D1Bitmap1* bitmap = nullptr;
    auto props = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
                                         D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(dc->CreateBitmap(D2D1::SizeU(size, size), pixels.data(), size * 4, props, &bitmap))) return nullptr;
    return bitmap;
}
// The same bitmap for a plain render target (the window-bound targets of the dialogs and previews).
inline ID2D1Bitmap* iconBitmapOn(ID2D1RenderTarget* rt, HICON icon, int size, uint32_t background = 0xFFFFFFFFu, uint32_t foreground = 0) {
    std::vector<uint8_t> pixels;
    if (!rt || !iconPixelData(icon, size, background, foreground, pixels)) return nullptr;
    ID2D1Bitmap* bitmap = nullptr;
    auto props = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(rt->CreateBitmap(D2D1::SizeU(size, size), pixels.data(), size * 4, props, &bitmap))) return nullptr;
    return bitmap;
}
} // namespace render
