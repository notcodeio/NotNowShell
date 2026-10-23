#pragma once
// Image worker of Shellarchy Actions (WIC): decode one file, apply the EXIF orientation to the pixels, encode PNG / JPEG / BMP / TIFF
// next to the original. The result is written to a hidden temp file in the TARGET folder and moved into place without
// MOVEFILE_REPLACE_EXISTING, so an existing file is never overwritten and the original is never touched. Called from one background
// thread; COM must be initialised by the caller. No window code.
#include <windows.h>
#include <objbase.h>
#include <wincodec.h>
#include <atomic>
#include <string>
#include <vector>
#include <set>
#include "actions_model.hpp"
#include "strings.hpp"
namespace actionsimage {
struct Result {
    bool ok = false, cancelled = false, skipped = false;
    std::wstring output, error, warning;
};
template <class T> struct Ptr {
    T* p = nullptr;
    Ptr() = default;
    Ptr(const Ptr&) = delete;
    Ptr& operator=(const Ptr&) = delete;
    ~Ptr() { if (p) p->Release(); }
    T** operator&() { return &p; }
    T* operator->() const { return p; }
    operator T*() const { return p; }
};
// \\?\ form of a path (UNC too): file names past MAX_PATH and trailing-dot names work.
inline std::wstring longPath(const std::wstring& path) {
    if (path.compare(0, 4, L"\\\\?\\") == 0) return path;
    DWORD n = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    if (!n) return path;
    std::wstring full(n, L'\0');
    n = GetFullPathNameW(path.c_str(), n, full.data(), nullptr);
    full.resize(n);
    if (full.compare(0, 2, L"\\\\") == 0) return L"\\\\?\\UNC\\" + full.substr(2);
    if (full.size() >= 3 && full[1] == L':') return L"\\\\?\\" + full;
    return full;
}
inline bool exists(const std::wstring& path) { return GetFileAttributesW(longPath(path).c_str()) != INVALID_FILE_ATTRIBUTES; }
// The kind from the first bytes of the file (Unknown when unreadable).
inline actions::FileKind sniff(HANDLE file) {
    unsigned char head[16]{};
    DWORD got = 0;
    SetFilePointer(file, 0, nullptr, FILE_BEGIN);
    if (!ReadFile(file, head, sizeof(head), &got, nullptr)) got = 0;
    SetFilePointer(file, 0, nullptr, FILE_BEGIN);
    return actions::detectKind(head, got);
}
inline actions::FileKind sniff(const std::wstring& path) {
    HANDLE f = CreateFileW(longPath(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return actions::FileKind::Unknown;
    auto k = sniff(f);
    CloseHandle(f);
    return k;
}
// 1..8 (EXIF), 1 when absent.
inline int orientationOf(IWICBitmapFrameDecode* frame) {
    Ptr<IWICMetadataQueryReader> reader;
    if (FAILED(frame->GetMetadataQueryReader(&reader)) || !reader) return 1;
    for (const wchar_t* name : {L"System.Photo.Orientation", L"/app1/ifd/{ushort=274}", L"/ifd/{ushort=274}"}) {
        PROPVARIANT v;
        PropVariantInit(&v);
        int value = 0;
        if (SUCCEEDED(reader->GetMetadataByName(name, &v)) && v.vt == VT_UI2) value = v.uiVal;
        PropVariantClear(&v);
        if (value >= 1 && value <= 8) return value;
    }
    return 1;
}
// WIC applies the flip first, then the rotation.
inline WICBitmapTransformOptions transformFor(int orientation) {
    switch (orientation) {
        case 2: return WICBitmapTransformFlipHorizontal;
        case 3: return WICBitmapTransformRotate180;
        case 4: return WICBitmapTransformFlipVertical;
        case 5: return (WICBitmapTransformOptions)(WICBitmapTransformRotate270 | WICBitmapTransformFlipHorizontal);
        case 6: return WICBitmapTransformRotate90;
        case 7: return (WICBitmapTransformOptions)(WICBitmapTransformRotate90 | WICBitmapTransformFlipHorizontal);
        case 8: return WICBitmapTransformRotate270;
        default: return WICBitmapTransformRotate0;
    }
}
inline const GUID& containerFor(actions::FileKind kind) {
    switch (kind) {
        case actions::FileKind::Jpeg: return GUID_ContainerFormatJpeg;
        case actions::FileKind::Bmp: return GUID_ContainerFormatBmp;
        case actions::FileKind::Tiff: return GUID_ContainerFormatTiff;
        default: return GUID_ContainerFormatPng;
    }
}
inline std::wstring parentOf(const std::wstring& path) {
    auto at = path.find_last_of(L"\\/");
    return at == std::wstring::npos ? std::wstring(L".") : path.substr(0, at);
}
inline Result fail(const std::wstring& text) {
    Result r;
    r.error = text;
    return r;
}
// Converts `source` to the action's format, next to it. `quality` is for JPEG (1..100).
// shortcut: first frame only (animated GIF, multi-page TIFF) with a warning, no ICC/metadata copy; upgrade with the stage 1 image worker.
inline Result convert(const std::wstring& source, const actions::Action& action, int quality, const std::atomic<bool>& cancel, const std::wstring& outFolder = L"") {
    using actions::FileKind;
    Result result;
    if (cancel) { result.cancelled = true; return result; }
    HANDLE file = CreateFileW(longPath(source).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE) return fail(tr::pick(L"Cannot open the file (in use or no access)", L"Не удалось открыть файл (занят или нет доступа)"));
    struct Closer { HANDLE h; ~Closer() { CloseHandle(h); } } closer{file};
    FileKind kind = sniff(file);
    if (kind == FileKind::Unknown) kind = actions::kindFromExtension(source); // a damaged picture is then reported as damaged
    if (!actions::readable(kind)) return fail(tr::pick(L"Not a supported image", L"Не поддерживаемое изображение"));
    if (kind == action.output) { result.skipped = true; result.error = tr::pick(L"Already in this format", L"Уже в этом формате"); return result; }
    Ptr<IWICImagingFactory> factory;
    Ptr<IWICBitmapDecoder> decoder;
    Ptr<IWICBitmapFrameDecode> frame;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) return fail(tr::pick(L"Image codecs are unavailable", L"Кодеки изображений недоступны"));
    if (FAILED(factory->CreateDecoderFromFileHandle((ULONG_PTR)file, nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) || FAILED(decoder->GetFrame(0, &frame)))
        return fail(tr::pick(L"Cannot read the image (damaged file?)", L"Не удалось прочитать изображение (файл повреждён?)"));
    UINT frames = 1, w = 0, h = 0;
    decoder->GetFrameCount(&frames);
    if (frames > 1) result.warning = tr::pick(L"only first frame", L"только первый кадр");
    if (FAILED(frame->GetSize(&w, &h)) || !w || !h) return fail(tr::pick(L"Cannot read the image size", L"Не удалось определить размер изображения"));
    if (actions::tooLarge(w, h)) return fail(tr::pick(L"Image is too large (needs more than 1 GB of memory)", L"Изображение слишком большое (нужно больше 1 ГБ памяти)"));
    IWICBitmapSource* pixelsFrom = frame;
    Ptr<IWICBitmapFlipRotator> rotator;
    int orientation = orientationOf(frame);
    if (orientation != 1 && SUCCEEDED(factory->CreateBitmapFlipRotator(&rotator)) && SUCCEEDED(rotator->Initialize(frame, transformFor(orientation)))) pixelsFrom = rotator;
    Ptr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(pixelsFrom, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) || FAILED(converter->GetSize(&w, &h)))
        return fail(tr::pick(L"Cannot convert the pixels", L"Не удалось преобразовать пиксели"));
    std::vector<uint8_t> pixels;
    try {
        pixels.resize((size_t)w * h * 4);
    } catch (...) { return fail(tr::pick(L"Not enough memory for this image", L"Не хватает памяти для этого изображения")); }
    constexpr UINT Strip = 64;
    bool alpha = false;
    for (UINT y = 0; y < h; y += Strip) {
        if (cancel) { result.cancelled = true; return result; }
        UINT rows = std::min(Strip, h - y);
        WICRect area{0, (INT)y, (INT)w, (INT)rows};
        if (FAILED(converter->CopyPixels(&area, w * 4, rows * w * 4, pixels.data() + (size_t)y * w * 4))) return fail(tr::pick(L"Cannot decode the image (damaged file?)", L"Не удалось декодировать изображение (файл повреждён?)"));
        if (!alpha)
            for (size_t i = 3, n = (size_t)rows * w * 4; i < n; i += 4)
                if (pixels[(size_t)y * w * 4 + i] != 255) { alpha = true; break; }
    }
    bool wantsAlpha = (action.output == FileKind::Png || action.output == FileKind::Tiff) && alpha; // JPEG / BMP: composited on white
    // ---- encode into memory ----
    Ptr<IStream> stream;
    Ptr<IWICBitmapEncoder> encoder;
    Ptr<IWICBitmapFrameEncode> out;
    Ptr<IPropertyBag2> bag;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) || FAILED(factory->CreateEncoder(containerFor(action.output), nullptr, &encoder)) ||
        FAILED(encoder->Initialize(stream, WICBitmapEncoderNoCache)) || FAILED(encoder->CreateNewFrame(&out, &bag)))
        return fail(tr::pick(L"Cannot create the encoder", L"Не удалось создать кодировщик"));
    if (action.output == FileKind::Jpeg) {
        PROPBAG2 option{};
        option.pstrName = (LPOLESTR)L"ImageQuality";
        VARIANT value;
        VariantInit(&value);
        value.vt = VT_R4;
        value.fltVal = std::clamp(quality, 1, 100) / 100.f;
        bag->Write(1, &option, &value);
    }
    WICPixelFormatGUID format = wantsAlpha ? GUID_WICPixelFormat32bppBGRA : GUID_WICPixelFormat24bppBGR, asked = format;
    if (FAILED(out->Initialize(bag)) || FAILED(out->SetSize(w, h)) || FAILED(out->SetPixelFormat(&format)) || !IsEqualGUID(format, asked))
        return fail(tr::pick(L"The format cannot store this image", L"Формат не может хранить это изображение"));
    std::vector<uint8_t> scratch;
    if (!wantsAlpha) scratch.resize((size_t)Strip * w * 3);
    for (UINT y = 0; y < h; y += Strip) {
        if (cancel) { result.cancelled = true; return result; }
        UINT rows = std::min(Strip, h - y);
        const uint8_t* from = pixels.data() + (size_t)y * w * 4;
        HRESULT code;
        if (wantsAlpha) code = out->WritePixels(rows, w * 4, rows * w * 4, (BYTE*)from);
        else {
            uint8_t* to = scratch.data();
            for (size_t i = 0, n = (size_t)rows * w; i < n; ++i, from += 4, to += 3) {
                unsigned a = from[3]; // straight alpha over white
                to[0] = (uint8_t)((from[0] * a + 255 * (255 - a) + 127) / 255);
                to[1] = (uint8_t)((from[1] * a + 255 * (255 - a) + 127) / 255);
                to[2] = (uint8_t)((from[2] * a + 255 * (255 - a) + 127) / 255);
            }
            code = out->WritePixels(rows, w * 3, rows * w * 3, scratch.data());
        }
        if (FAILED(code)) return fail(tr::pick(L"Encoding failed", L"Ошибка кодирования"));
    }
    if (FAILED(out->Commit()) || FAILED(encoder->Commit())) return fail(tr::pick(L"Encoding failed", L"Ошибка кодирования"));
    pixels = {};
    HGLOBAL memory = nullptr;
    STATSTG stat{};
    if (FAILED(GetHGlobalFromStream(stream, &memory)) || FAILED(stream->Stat(&stat, STATFLAG_NONAME))) return fail(tr::pick(L"Encoding failed", L"Ошибка кодирования"));
    const char* data = (const char*)GlobalLock(memory);
    if (!data) return fail(tr::pick(L"Encoding failed", L"Ошибка кодирования"));
    size_t total = (size_t)stat.cbSize.QuadPart;
    // ---- hidden temp file in the target folder, then a move that never replaces ----
    std::wstring folder = outFolder.empty() ? parentOf(source) : outFolder;
    while (folder.size() > 3 && (folder.back() == L'\\' || folder.back() == L'/')) folder.pop_back(); // "D:\" keeps its slash, the rest joins with one
    static std::atomic<unsigned> counter{0};
    wchar_t tag[48];
    swprintf(tag, 48, L"%08lx%08lx%04x", (unsigned long)GetCurrentProcessId(), (unsigned long)GetTickCount64(), (unsigned)counter++);
    std::wstring temp = folder + L"\\.~shellarchy-" + tag + L".tmp";
    HANDLE t = CreateFileW(longPath(temp).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_HIDDEN, nullptr);
    if (t == INVALID_HANDLE_VALUE) {
        GlobalUnlock(memory);
        return fail(tr::pick(L"Cannot write next to the original (read-only folder?)", L"Не удалось записать рядом с оригиналом (папка только для чтения?)"));
    }
    bool written = true;
    for (size_t at = 0; written && at < total;) {
        if (cancel) { written = false; result.cancelled = true; break; }
        DWORD chunk = (DWORD)std::min<size_t>(1 << 20, total - at), put = 0;
        written = WriteFile(t, data + at, chunk, &put, nullptr) && put == chunk;
        at += put;
    }
    GlobalUnlock(memory);
    if (written) written = FlushFileBuffers(t) != 0;
    DWORD writeError = GetLastError();
    CloseHandle(t);
    if (!written) {
        DeleteFileW(longPath(temp).c_str());
        if (!result.cancelled) {
            SetLastError(writeError);
            result.error = writeError == ERROR_DISK_FULL || writeError == ERROR_HANDLE_DISK_FULL ? tr::pick(L"Disk is full", L"Диск заполнен") : tr::pick(L"Cannot write the result", L"Не удалось записать результат");
        }
        return result;
    }
    std::wstring stem = actions::stemOf(actions::leafOf(source));
    std::set<std::wstring> taken;
    for (int attempt = 0; attempt < 10000; ++attempt) {
        if (cancel) { DeleteFileW(longPath(temp).c_str()); result.cancelled = true; return result; }
        auto name = actions::planOutputName(stem, action.ext, [&](const std::wstring& n) { return taken.count(n) || exists(folder + L"\\" + n); });
        if (name.empty()) break;
        auto target = folder + L"\\" + name;
        if (MoveFileExW(longPath(temp).c_str(), longPath(target).c_str(), 0)) {
            result.ok = true;
            result.output = target;
            return result;
        }
        DWORD code = GetLastError();
        if (code != ERROR_ALREADY_EXISTS && code != ERROR_FILE_EXISTS) break;
        taken.insert(name); // somebody created it meanwhile: the next "(n)"
    }
    DeleteFileW(longPath(temp).c_str());
    return fail(tr::pick(L"Cannot put the result in place", L"Не удалось сохранить результат"));
}
} // namespace actionsimage
