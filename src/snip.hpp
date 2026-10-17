#pragma once
// Region screenshot: freezes the desktop, dims it, lets the user drag a rectangle, then copies the
// pixels to the clipboard and saves a PNG. Replaces the Snipping Tool (Win+Shift+S) when Explorer
// is not the shell, because the Snipping Tool crashes without Explorer's shell services.
// The capture uses DXGI desktop duplication (GDI cannot see DirectComposition windows such as the
// panel) with a plain BitBlt underneath as the fallback.
#include "render.hpp"
#include <wincodec.h>
#include <shlobj.h>
#include <functional>
namespace snip {
struct Shot {
    int x = 0, y = 0, w = 0, h = 0;
    std::vector<uint8_t> pixels; // BGRA, top-down, alpha forced to 255
};
inline size_t nonBlack(const std::vector<uint8_t>& p) {
    size_t n = 0;
    for (size_t i = 0; i + 3 < p.size(); i += 4 * 97) n += (p[i] | p[i + 1] | p[i + 2]) != 0;
    return n;
}
inline std::wstring report;
inline void captureBitBlt(Shot& s) {
    auto screen = GetDC(nullptr);
    auto memory = CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), s.w, -s.h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    void* bits = nullptr;
    auto dib = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (dib && bits) {
        auto old = SelectObject(memory, dib);
        BitBlt(memory, 0, 0, s.w, s.h, screen, s.x, s.y, SRCCOPY | CAPTUREBLT);
        GdiFlush();
        memcpy(s.pixels.data(), bits, s.pixels.size());
        SelectObject(memory, old);
    }
    if (dib) DeleteObject(dib);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
}
// Overwrites the area of every output that supports desktop duplication with the composed image.
inline void captureDuplication(render::Device& d, Shot& s, const std::function<void()>& nudge) {
    IDXGIAdapter* adapter = nullptr;
    if (!d.dxgi || FAILED(d.dxgi->GetAdapter(&adapter))) return;
    ID3D11DeviceContext* context = nullptr;
    d.d3d->GetImmediateContext(&context);
    for (UINT i = 0;; ++i) {
        IDXGIOutput* output = nullptr;
        if (adapter->EnumOutputs(i, &output) == DXGI_ERROR_NOT_FOUND) break;
        DXGI_OUTPUT_DESC desc{};
        output->GetDesc(&desc);
        IDXGIOutput1* output1 = nullptr;
        IDXGIOutputDuplication* duplication = nullptr;
        if (SUCCEEDED(output->QueryInterface(__uuidof(IDXGIOutput1), (void**)&output1)) &&
            SUCCEEDED(output1->DuplicateOutput(d.d3d, &duplication))) {
            DXGI_OUTDUPL_FRAME_INFO frame{};
            IDXGIResource* resource = nullptr;
            // A fresh duplication may hand out an empty first frame (no accumulated updates); nudge the desktop so
            // DWM presents something and ask again.
            HRESULT acquired = E_FAIL;
            for (int attempt = 0; attempt < 4; ++attempt) {
                acquired = duplication->AcquireNextFrame(attempt ? 250 : 100, &frame, &resource);
                report += L" out" + std::to_wstring(i) + L"=" + std::to_wstring((unsigned)acquired) + L"/acc" +
                          std::to_wstring(frame.AccumulatedFrames);
                if (SUCCEEDED(acquired) && frame.AccumulatedFrames == 0 && frame.LastPresentTime.QuadPart == 0) {
                    render::release(resource);
                    duplication->ReleaseFrame();
                    if (nudge) nudge();
                    continue;
                }
                break;
            }
            if (SUCCEEDED(acquired) && frame.AccumulatedFrames == 0 && frame.LastPresentTime.QuadPart == 0) acquired = E_FAIL;
            if (SUCCEEDED(acquired)) {
                ID3D11Texture2D* texture = nullptr;
                if (SUCCEEDED(resource->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&texture))) {
                    D3D11_TEXTURE2D_DESC td{};
                    texture->GetDesc(&td);
                    if (td.Format == DXGI_FORMAT_B8G8R8A8_UNORM) {
                        td.Usage = D3D11_USAGE_STAGING;
                        td.BindFlags = 0;
                        td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                        td.MiscFlags = 0;
                        ID3D11Texture2D* staging = nullptr;
                        if (SUCCEEDED(d.d3d->CreateTexture2D(&td, nullptr, &staging))) {
                            context->CopyResource(staging, texture);
                            D3D11_MAPPED_SUBRESOURCE map{};
                            if (SUCCEEDED(context->Map(staging, 0, D3D11_MAP_READ, 0, &map))) {
                                int left = desc.DesktopCoordinates.left - s.x, top = desc.DesktopCoordinates.top - s.y;
                                for (UINT row = 0; row < td.Height; ++row) {
                                    int y = top + (int)row;
                                    if (y < 0 || y >= s.h) continue;
                                    int from = std::max(0, -left), count = std::min((int)td.Width, s.w - left) - from;
                                    if (count > 0)
                                        memcpy(&s.pixels[((size_t)y * s.w + left + from) * 4],
                                               (const uint8_t*)map.pData + (size_t)row * map.RowPitch + (size_t)from * 4,
                                               (size_t)count * 4);
                                }
                                context->Unmap(staging, 0);
                            }
                            render::release(staging);
                        }
                    }
                    render::release(texture);
                }
                render::release(resource);
                duplication->ReleaseFrame();
            }
        }
        render::release(duplication);
        render::release(output1);
        render::release(output);
    }
    render::release(context);
    render::release(adapter);
}
inline bool capture(render::Device& d, Shot& s, const std::function<void()>& nudge = nullptr) {
    s.x = GetSystemMetrics(SM_XVIRTUALSCREEN);
    s.y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    s.w = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    s.h = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (s.w <= 0 || s.h <= 0) return false;
    s.pixels.assign((size_t)s.w * s.h * 4, 0);
    captureBitBlt(s);
    report = L"bitblt=" + std::to_wstring(nonBlack(s.pixels));
    captureDuplication(d, s, nudge);
    report += L" final=" + std::to_wstring(nonBlack(s.pixels)) + L" size=" + std::to_wstring(s.w) + L"x" + std::to_wstring(s.h);
    for (size_t i = 3; i < s.pixels.size(); i += 4) s.pixels[i] = 255;
    return true;
}
inline std::vector<uint8_t> crop(const Shot& s, const RECT& r) {
    int w = r.right - r.left, h = r.bottom - r.top;
    std::vector<uint8_t> out((size_t)w * h * 4);
    for (int y = 0; y < h; ++y) memcpy(&out[(size_t)y * w * 4], &s.pixels[((size_t)(r.top + y) * s.w + r.left) * 4], (size_t)w * 4);
    return out;
}
// Encodes BGRA pixels as PNG into `path`; returns false when WIC refuses.
inline bool savePng(const std::wstring& path, const std::vector<uint8_t>& bgra, int w, int h) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IWICImagingFactory* factory = nullptr;
    IWICStream* stream = nullptr;
    IWICBitmapEncoder* encoder = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    IPropertyBag2* options = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr)) hr = factory->CreateStream(&stream);
    if (SUCCEEDED(hr)) hr = stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE);
    if (SUCCEEDED(hr)) hr = factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder);
    if (SUCCEEDED(hr)) hr = encoder->Initialize(stream, WICBitmapEncoderNoCache);
    if (SUCCEEDED(hr)) hr = encoder->CreateNewFrame(&frame, &options);
    if (SUCCEEDED(hr)) hr = frame->Initialize(options);
    if (SUCCEEDED(hr)) hr = frame->SetSize((UINT)w, (UINT)h);
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    if (SUCCEEDED(hr)) hr = frame->SetPixelFormat(&format);
    if (SUCCEEDED(hr)) hr = frame->WritePixels((UINT)h, (UINT)w * 4, (UINT)bgra.size(), (BYTE*)bgra.data());
    if (SUCCEEDED(hr)) hr = frame->Commit();
    if (SUCCEEDED(hr)) hr = encoder->Commit();
    render::release(options);
    render::release(frame);
    render::release(encoder);
    render::release(stream);
    render::release(factory);
    return SUCCEEDED(hr);
}
inline std::vector<uint8_t> readFile(const std::wstring& path) {
    std::vector<uint8_t> data;
    auto f = _wfopen(path.c_str(), L"rb");
    if (!f) return data;
    uint8_t buffer[65536];
    size_t n;
    while ((n = fread(buffer, 1, sizeof(buffer), f)) > 0) data.insert(data.end(), buffer, buffer + n);
    fclose(f);
    return data;
}
inline HGLOBAL globalCopy(const void* data, size_t size) {
    auto g = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!g) return nullptr;
    if (auto p = GlobalLock(g)) {
        memcpy(p, data, size);
        GlobalUnlock(g);
    }
    return g;
}
// Puts the image on the clipboard as a bottom-up DIB (every app) plus PNG (apps that keep transparency/quality).
inline bool toClipboard(HWND owner, const std::vector<uint8_t>& bgra, int w, int h, const std::vector<uint8_t>& png) {
    std::vector<uint8_t> dib(sizeof(BITMAPINFOHEADER) + bgra.size());
    BITMAPINFOHEADER header{sizeof(BITMAPINFOHEADER), w, h, 1, 32, BI_RGB, (DWORD)bgra.size(), 0, 0, 0, 0};
    memcpy(dib.data(), &header, sizeof(header));
    for (int y = 0; y < h; ++y)
        memcpy(&dib[sizeof(header) + (size_t)(h - 1 - y) * w * 4], &bgra[(size_t)y * w * 4], (size_t)w * 4);
    if (!OpenClipboard(owner)) return false;
    EmptyClipboard();
    bool ok = false;
    if (auto g = globalCopy(dib.data(), dib.size())) ok = SetClipboardData(CF_DIB, g) != nullptr;
    if (!png.empty())
        if (auto g = globalCopy(png.data(), png.size())) SetClipboardData(RegisterClipboardFormatW(L"PNG"), g);
    CloseClipboard();
    return ok;
}
// %USERPROFILE%\Pictures\Screenshots\AetherUI yyyy-mm-dd hh-mm-ss.png (folder created on demand).
inline std::wstring targetPath() {
    PWSTR pictures = nullptr;
    std::wstring folder;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &pictures))) folder = pictures;
    CoTaskMemFree(pictures);
    if (folder.empty()) return L"";
    folder += L"\\Screenshots";
    SHCreateDirectoryExW(nullptr, folder.c_str(), nullptr);
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t name[96];
    swprintf(name, 96, L"\\AetherUI %04d-%02d-%02d %02d-%02d-%02d.png", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    return folder + name;
}
// Normalised selection rectangle between two drag points, clamped to the shot.
inline RECT selection(POINT a, POINT b, int w, int h) {
    RECT r{std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y)};
    r.left = std::clamp((int)r.left, 0, w);
    r.right = std::clamp((int)r.right, 0, w);
    r.top = std::clamp((int)r.top, 0, h);
    r.bottom = std::clamp((int)r.bottom, 0, h);
    return r;
}
} // namespace snip
