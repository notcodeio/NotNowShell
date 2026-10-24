#pragma once
// A page of a PDF as pixels through Windows.Data.Pdf on Windows 11, without any SDK projection: the WinRT interfaces
// are called by vtable slot like radios.hpp and media.hpp do. Used by the quick preview. Call from a thread that may block
// (it waits for the asynchronous calls); false means "no PDF engine, protected, or damaged": the caller falls back to an icon.
#include "radios.hpp"
#include <wincodec.h>
#include <algorithm>
#include <cstdint>
#include <cmath>
#define SHELLARCHY_PDF_BUDGETS 1

namespace pdfrender {
using radios::slot;
struct Limits {
    uint64_t sourcePixels = 16u << 20;
    uint64_t memoryBytes = 128u << 20;
    // Windows.Data.Pdf can rasterize more pixels than DestinationWidth/Height
    // DIPs (observed 1.4x). Reserve four buffers at a conservative DPI ceiling.
    UINT rasterScale = std::max(2u, (GetDpiForSystem() + 95) / 96);
    DWORD timeoutMs = 1500;
};
inline bool plan(float pageWidth, float pageHeight, int side, UINT& width, UINT& height, const Limits& limits = {}) {
    if (!std::isfinite(pageWidth) || !std::isfinite(pageHeight) || pageWidth <= 0 || pageHeight <= 0 ||
        pageWidth > 32768 || pageHeight > 32768 || side <= 0 || side > 32768 ||
        !limits.rasterScale || limits.rasterScale > 8) return false;
    uint64_t sw = (uint64_t)std::ceil(pageWidth), sh = (uint64_t)std::ceil(pageHeight);
    if (sw * sh > limits.sourcePixels) return false;
    double scale = std::min(1.0, (double)side / std::max(pageWidth, pageHeight));
    width = std::max(1u, (UINT)(pageWidth * scale));
    height = std::max(1u, (UINT)(pageHeight * scale));
    return (uint64_t)width * height * 16 * limits.rasterScale * limits.rasterScale <= limits.memoryBytes;
}
// ABI verified against Microsoft's Windows.Data.Pdf metadata (windows-rs).
inline void* renderOptions(UINT width, UINT height) {
    auto& c = radios::combase();
    if (!c.ok()) return nullptr;
    c.initialize(1);
    static const GUID iidFactory = {0x00000035, 0, 0, {0xC0, 0, 0, 0, 0, 0, 0, 0x46}};
    static const GUID iidOptions = {0x3C98056F, 0xB7CF, 0x4C29, {0x9A, 0x04, 0x52, 0xD9, 0x02, 0x67, 0xF4, 0x25}};
    radios::HSTR name = nullptr;
    const wchar_t* className = L"Windows.Data.Pdf.PdfPageRenderOptions";
    if (FAILED(c.create(className, (UINT32)wcslen(className), &name))) return nullptr;
    void *factory = nullptr, *instance = nullptr, *options = nullptr;
    HRESULT hr = c.factory(name, iidFactory, &factory);
    c.destroy(name);
    if (SUCCEEDED(hr) && factory)
        hr = ((HRESULT(STDMETHODCALLTYPE*)(void*, void**))slot(factory, 6))(factory, &instance);
    if (SUCCEEDED(hr) && instance)
        hr = ((HRESULT(STDMETHODCALLTYPE*)(void*, REFIID, void**))slot(instance, 0))(instance, iidOptions, &options);
    radios::release(instance);
    radios::release(factory);
    if (SUCCEEDED(hr) && options) hr = ((HRESULT(STDMETHODCALLTYPE*)(void*, UINT))slot(options, 9))(options, width);
    if (SUCCEEDED(hr) && options) hr = ((HRESULT(STDMETHODCALLTYPE*)(void*, UINT))slot(options, 11))(options, height);
    if (FAILED(hr)) { radios::release(options); return nullptr; }
    return options;
}
struct Document {
    void* object = nullptr;
    UINT32 pages = 0;
    Document() = default;
    Document(const Document&) = delete;
    Document& operator=(const Document&) = delete;
    ~Document() { radios::release(object); }
};
// The statics of a runtime class: ask for IActivationFactory, then take the one interface it lists (IInspectable::GetIids).
inline void* statics(const wchar_t* className) {
    auto& c = radios::combase();
    if (!c.ok()) return nullptr;
    c.initialize(1);
    radios::HSTR name = nullptr;
    if (FAILED(c.create(className, (UINT32)wcslen(className), &name))) return nullptr;
    static const GUID iidFactory = {0x00000035, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
    void* factory = nullptr;
    HRESULT hr = c.factory(name, iidFactory, &factory);
    c.destroy(name);
    if (FAILED(hr) || !factory) return nullptr;
    ULONG count = 0;
    IID* iids = nullptr;
    void* result = nullptr;
    if (SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, ULONG*, IID**))slot(factory, 3))(factory, &count, &iids)) && iids) {
        for (ULONG i = 0; i < count && !result; ++i) {
            if (iids[i].Data1 == 0x00000035) continue;
            if (FAILED(((HRESULT(STDMETHODCALLTYPE*)(void*, REFIID, void**))slot(factory, 0))(factory, iids[i], &result))) result = nullptr;
        }
        CoTaskMemFree(iids);
    }
    radios::release(factory);
    return result;
}
// shcore turns a file or an IStream into a WinRT IRandomAccessStream and back.
inline HMODULE shcore() {
    static HMODULE dll = LoadLibraryExW(L"shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    return dll;
}
// IRandomAccessStream {905A0FE1-BC53-11DF-8C49-001E4FC686DA}
static const GUID IidRandomAccessStream = {0x905A0FE1, 0xBC53, 0x11DF, {0x8C, 0x49, 0x00, 0x1E, 0x4F, 0xC6, 0x86, 0xDA}};
// IPdfDocumentStatics: 6 LoadFromFileAsync, 7 LoadFromFileWithPasswordAsync, 8 LoadFromStreamAsync, 9 LoadFromStreamWithPasswordAsync.
// IPdfDocument: 6 GetPage, 7 get_PageCount, 8 get_IsPasswordProtected. IPdfPage: 6 RenderToStreamAsync, 7 RenderWithOptionsToStreamAsync.
inline bool open(const std::wstring& path, Document& doc) {
    using OnFile = HRESULT(WINAPI*)(PCWSTR, DWORD, REFIID, void**);
    static OnFile onFile = shcore() ? (OnFile)GetProcAddress(shcore(), "CreateRandomAccessStreamOnFile") : nullptr;
    if (!onFile) return false;
    void* file = statics(L"Windows.Data.Pdf.PdfDocument");
    if (!file) return false;
    void* stream = nullptr;
    bool ok = SUCCEEDED(onFile(path.c_str(), 0 /* STGM_READ */, IidRandomAccessStream, &stream)) && stream;
    void* operation = nullptr;
    void* loaded = nullptr;
    ok = ok && SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, void*, void**))slot(file, 8))(file, stream, &operation)) && radios::await(operation, &loaded, 8000) && loaded;
    radios::release(operation);
    radios::release(stream);
    radios::release(file);
    if (!ok) return false;
    UINT32 pages = 0;
    if (FAILED(((HRESULT(STDMETHODCALLTYPE*)(void*, UINT32*))slot(loaded, 7))(loaded, &pages)) || pages == 0 || pages > 100000) {
        radios::release(loaded);
        return false;
    }
    doc.object = loaded;
    doc.pages = pages;
    return true;
}
// Renders page `index` (0-based) at its natural size, scaled down to at most `side` pixels on the long edge; BGRA, premultiplied.
inline bool render(Document& doc, UINT32 index, int side, std::vector<uint32_t>& pixels, int& width, int& height,
                   const Limits& limits = {}) {
    auto deadline = GetTickCount64() + limits.timeoutMs;
    using OverStream = HRESULT(WINAPI*)(IUnknown*, int, REFIID, void**);
    using ToStream = HRESULT(WINAPI*)(IUnknown*, REFIID, void**);
    static OverStream over = shcore() ? (OverStream)GetProcAddress(shcore(), "CreateRandomAccessStreamOverStream") : nullptr;
    static ToStream toStream = shcore() ? (ToStream)GetProcAddress(shcore(), "CreateStreamOverRandomAccessStream") : nullptr;
    if (!doc.object || index >= doc.pages || !over || !toStream) return false;
    void* page = nullptr;
    if (FAILED(((HRESULT(STDMETHODCALLTYPE*)(void*, UINT32, void**))slot(doc.object, 6))(doc.object, index, &page)) || !page) return false;
    struct Size { float width, height; } natural{};
    UINT plannedWidth = 0, plannedHeight = 0;
    if (FAILED(((HRESULT(STDMETHODCALLTYPE*)(void*, Size*))slot(page, 10))(page, &natural)) ||
        !plan(natural.width, natural.height, side, plannedWidth, plannedHeight, limits)) {
        radios::release(page);
        return false;
    }
    void* options = renderOptions(plannedWidth, plannedHeight);
    if (!options) { radios::release(page); return false; }
    IStream* memory = nullptr;
    void* random = nullptr;
    bool ok = SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &memory)) && memory && SUCCEEDED(over(memory, 0 /* BSOS_DEFAULT */, IidRandomAccessStream, &random)) && random;
    void* action = nullptr;
    ok = ok && SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, void*, void*, void**))slot(page, 7))(page, random, options, &action));
    radios::release(options);
    void* none = nullptr;
    auto now = GetTickCount64();
    ok = ok && now < deadline && radios::await(action, &none, (DWORD)(deadline - now));
    if (!ok && action) {
        static const GUID iidAsyncInfo = {0x00000036, 0, 0, {0xC0, 0, 0, 0, 0, 0, 0, 0x46}};
        void* info = nullptr;
        if (SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, REFIID, void**))slot(action, 0))(action, iidAsyncInfo, &info)) && info) {
            ((HRESULT(STDMETHODCALLTYPE*)(void*))slot(info, 9))(info); // IAsyncInfo.Cancel
            radios::release(info);
        }
    }
    radios::release(action);
    radios::release(random);
    radios::release(page);
    if (!ok) {
        if (memory) memory->Release();
        return false;
    }
    LARGE_INTEGER zero{};
    memory->Seek(zero, STREAM_SEEK_SET, nullptr);
    STATSTG streamInfo{};
    if (FAILED(memory->Stat(&streamInfo, STATFLAG_NONAME)) || streamInfo.cbSize.QuadPart > limits.memoryBytes / 4) {
        memory->Release();
        return false;
    }
    IWICImagingFactory* factory = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    IWICFormatConverter* converter = nullptr;
    HRESULT code = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (SUCCEEDED(code)) code = factory->CreateDecoderFromStream(memory, nullptr, WICDecodeMetadataCacheOnDemand, &decoder);
    if (SUCCEEDED(code)) code = decoder->GetFrame(0, &frame);
    UINT w = 0, h = 0;
    if (SUCCEEDED(code)) code = frame->GetSize(&w, &h);
    if (SUCCEEDED(code) && (!w || !h || w > plannedWidth * limits.rasterScale || h > plannedHeight * limits.rasterScale ||
        w > 32768 || h > 32768 ||
        (uint64_t)w * h * 16 > limits.memoryBytes)) code = E_INVALIDARG;
    UINT tw = w, th = h;
    if (SUCCEEDED(code)) {
        double scale = std::min(1.0, (double)side / std::max(w, h));
        tw = std::max(1u, (UINT)(w * scale));
        th = std::max(1u, (UINT)(h * scale));
        code = factory->CreateBitmapScaler(&scaler);
    }
    if (SUCCEEDED(code)) code = scaler->Initialize(frame, tw, th, WICBitmapInterpolationModeFant);
    if (SUCCEEDED(code)) code = factory->CreateFormatConverter(&converter);
    if (SUCCEEDED(code)) code = converter->Initialize(scaler, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
    if (SUCCEEDED(code)) {
        pixels.assign((size_t)tw * th, 0);
        code = converter->CopyPixels(nullptr, tw * 4, (UINT)(pixels.size() * 4), (BYTE*)pixels.data());
        width = (int)tw;
        height = (int)th;
    }
    if (converter) converter->Release();
    if (scaler) scaler->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (factory) factory->Release();
    memory->Release();
    return SUCCEEDED(code);
}
} // namespace pdfrender
