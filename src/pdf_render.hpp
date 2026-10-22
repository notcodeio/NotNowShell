#pragma once
// A page of a PDF as pixels through Windows.Data.Pdf (part of Windows 10/11), without any SDK projection: the WinRT interfaces
// are called by vtable slot like radios.hpp and media.hpp do. Used by the quick preview. Call from a thread that may block
// (it waits for the asynchronous calls); false means "no PDF engine, protected, or damaged": the caller falls back to an icon.
#include "radios.hpp"
#include <wincodec.h>
#include <algorithm>
#include <cstdint>

namespace pdfrender {
using radios::slot;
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
inline bool render(Document& doc, UINT32 index, int side, std::vector<uint32_t>& pixels, int& width, int& height) {
    using OverStream = HRESULT(WINAPI*)(IUnknown*, int, REFIID, void**);
    using ToStream = HRESULT(WINAPI*)(IUnknown*, REFIID, void**);
    static OverStream over = shcore() ? (OverStream)GetProcAddress(shcore(), "CreateRandomAccessStreamOverStream") : nullptr;
    static ToStream toStream = shcore() ? (ToStream)GetProcAddress(shcore(), "CreateStreamOverRandomAccessStream") : nullptr;
    if (!doc.object || index >= doc.pages || !over || !toStream) return false;
    void* page = nullptr;
    if (FAILED(((HRESULT(STDMETHODCALLTYPE*)(void*, UINT32, void**))slot(doc.object, 6))(doc.object, index, &page)) || !page) return false;
    IStream* memory = nullptr;
    void* random = nullptr;
    bool ok = SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &memory)) && memory && SUCCEEDED(over(memory, 0 /* BSOS_DEFAULT */, IidRandomAccessStream, &random)) && random;
    void* action = nullptr;
    ok = ok && SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, void*, void**))slot(page, 6))(page, random, &action));
    void* none = nullptr;
    ok = ok && radios::await(action, &none, 10000);
    radios::release(action);
    radios::release(random);
    radios::release(page);
    if (!ok) {
        if (memory) memory->Release();
        return false;
    }
    LARGE_INTEGER zero{};
    memory->Seek(zero, STREAM_SEEK_SET, nullptr);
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
    if (SUCCEEDED(code) && (!w || !h || w > 32768 || h > 32768)) code = E_INVALIDARG;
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
