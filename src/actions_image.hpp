#pragma once
// Image worker of Shellarchy Actions: decode one file with WIC, apply the EXIF orientation to the pixels, scale it (Resize), encode
// PNG / JPEG / BMP / TIFF with WIC or WebP with libwebp (third_party/libwebp, BSD-3), next to the original. The result is written to a
// hidden temp file in the TARGET folder and moved into place without MOVEFILE_REPLACE_EXISTING, so an existing file is never overwritten
// and the original is never touched. Safe to call from several worker threads at once; COM must be initialised by the caller. No window code.
#include <windows.h>
#include <objbase.h>
#include <wincodec.h>
#include <atomic>
#include <string>
#include <vector>
#include <set>
#include <functional>
#include "actions_model.hpp"
#include "actions_pdf.hpp"
#include "../third_party/libwebp/src/webp/encode.h"
#include "strings.hpp"
namespace actionsimage {
struct Result {
    bool ok = false, cancelled = false, skipped = false;
    std::wstring output, error, warning, detail; // detail: the full report text of "File info"
    uint64_t before = 0, after = 0; // file sizes of a finished job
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
struct Params {
    const actions::Action* action = nullptr;
    int jpegQuality = 90; // Convert to JPEG
    int webpQuality = 85; // Convert to WebP (lossy, transparency kept)
    int compressQuality = 80; // Compress: JPEG quality (PNG is re-packed losslessly)
    int resizeTarget = 1920; // Resize: the long side in pixels, negative = percent
    actions::PageRanges pages; // Extract pages
    int organizeMode = 0; // Sort into folders: 0 by kind, 1 by month, 2 by extension
    long long trimStartMs = 0, trimEndMs = -1; // Trim video
};
// Blocks until the job's memory estimate fits the shared budget; false = cancelled meanwhile. The caller releases after the job.
using Reserve = std::function<bool(uint64_t)>;
struct Encoded {
    std::vector<uint8_t> bytes;
    actions::FileKind kind = actions::FileKind::Unknown;
    uint64_t sourceBytes = 0;
};
inline bool setOption(IPropertyBag2* bag, const wchar_t* name, VARTYPE type, float number, unsigned char byte) {
    PROPBAG2 option{};
    option.pstrName = (LPOLESTR)name;
    VARIANT value;
    VariantInit(&value);
    value.vt = type;
    if (type == VT_R4) value.fltVal = number;
    else value.bVal = byte;
    return SUCCEEDED(bag->Write(1, &option, &value));
}
// WIC encoder for PNG / JPEG / BMP / TIFF into memory.
inline bool encodeWic(IWICImagingFactory* factory, actions::FileKind kind, int quality, const std::vector<uint8_t>& pixels, UINT w, UINT h, bool keepAlpha, std::vector<uint8_t>& bytes,
                      const std::atomic<bool>& cancel, Result& result) {
    using actions::FileKind;
    Ptr<IStream> stream;
    Ptr<IWICBitmapEncoder> encoder;
    Ptr<IWICBitmapFrameEncode> out;
    Ptr<IPropertyBag2> bag;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) || FAILED(factory->CreateEncoder(containerFor(kind), nullptr, &encoder)) ||
        FAILED(encoder->Initialize(stream, WICBitmapEncoderNoCache)) || FAILED(encoder->CreateNewFrame(&out, &bag))) {
        result.error = tr::pick(L"Cannot create the encoder", L"Не удалось создать кодировщик");
        return false;
    }
    if (kind == FileKind::Jpeg) setOption(bag, L"ImageQuality", VT_R4, std::clamp(quality, 1, 100) / 100.f, 0);
    if (kind == FileKind::Png) setOption(bag, L"FilterOption", VT_UI1, 0, WICPngFilterAdaptive); // the best filter per row: smaller files
    WICPixelFormatGUID format = keepAlpha ? GUID_WICPixelFormat32bppBGRA : GUID_WICPixelFormat24bppBGR, asked = format;
    if (FAILED(out->Initialize(bag)) || FAILED(out->SetSize(w, h)) || FAILED(out->SetPixelFormat(&format)) || !IsEqualGUID(format, asked)) {
        result.error = tr::pick(L"The format cannot store this image", L"Формат не может хранить это изображение");
        return false;
    }
    constexpr UINT Strip = 64;
    std::vector<uint8_t> scratch;
    if (!keepAlpha) scratch.resize((size_t)Strip * w * 3);
    for (UINT y = 0; y < h; y += Strip) {
        if (cancel) { result.cancelled = true; return false; }
        UINT rows = std::min(Strip, h - y);
        const uint8_t* from = pixels.data() + (size_t)y * w * 4;
        HRESULT code;
        if (keepAlpha) code = out->WritePixels(rows, w * 4, rows * w * 4, (BYTE*)from);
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
        if (FAILED(code)) { result.error = tr::pick(L"Encoding failed", L"Ошибка кодирования"); return false; }
    }
    HGLOBAL memory = nullptr;
    STATSTG stat{};
    if (FAILED(out->Commit()) || FAILED(encoder->Commit()) || FAILED(GetHGlobalFromStream(stream, &memory)) || FAILED(stream->Stat(&stat, STATFLAG_NONAME))) {
        result.error = tr::pick(L"Encoding failed", L"Ошибка кодирования");
        return false;
    }
    const uint8_t* data = (const uint8_t*)GlobalLock(memory);
    if (!data) { result.error = tr::pick(L"Encoding failed", L"Ошибка кодирования"); return false; }
    try {
        bytes.assign(data, data + (size_t)stat.cbSize.QuadPart);
    } catch (...) { result.error = tr::pick(L"Not enough memory for this image", L"Не хватает памяти для этого изображения"); }
    GlobalUnlock(memory);
    return result.error.empty();
}
// Decodes `source`, applies the action's pixel work (EXIF orientation always, scaling for Resize) and encodes the result into memory.
// `ok` with empty bytes never happens: a skip (already in this format, already small enough) sets `skipped`.
// shortcut: first frame only (animated GIF, multi-page TIFF) with a warning, no ICC/metadata copy; upgrade with the image worker of stage 3.
inline Result encode(const std::wstring& source, const Params& params, const std::atomic<bool>& cancel, const Reserve& reserve, Encoded& out) {
    using actions::FileKind;
    using actions::Op;
    Result result;
    const auto& action = *params.action;
    if (cancel) { result.cancelled = true; return result; }
    HANDLE file = CreateFileW(longPath(source).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE) return fail(tr::pick(L"Cannot open the file (in use or no access)", L"Не удалось открыть файл (занят или нет доступа)"));
    struct Closer { HANDLE h; ~Closer() { CloseHandle(h); } } closer{file};
    LARGE_INTEGER size{};
    GetFileSizeEx(file, &size);
    out.sourceBytes = (uint64_t)size.QuadPart;
    FileKind kind = sniff(file);
    if (kind == FileKind::Unknown) kind = actions::kindFromExtension(source); // a damaged picture is then reported as damaged
    if (!actions::readable(kind)) return fail(tr::pick(L"Not a supported image", L"Не поддерживаемое изображение"));
    if (action.op == Op::Compress && kind != FileKind::Jpeg && kind != FileKind::Png) return fail(tr::pick(L"Only JPEG and PNG can be compressed", L"Сжать можно только JPEG и PNG"));
    out.kind = actions::outputKind(action, kind);
    if (action.op == Op::Convert && kind == out.kind) { result.skipped = true; result.error = tr::pick(L"Already in this format", L"Уже в этом формате"); return result; }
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
    if (reserve && !reserve(actions::estimateBytes(w, h))) { result.cancelled = true; return result; } // waits for the shared memory budget
    if (cancel) { result.cancelled = true; return result; }
    IWICBitmapSource* pixelsFrom = frame;
    Ptr<IWICBitmapFlipRotator> rotator;
    int orientation = orientationOf(frame);
    if (orientation != 1 && SUCCEEDED(factory->CreateBitmapFlipRotator(&rotator)) && SUCCEEDED(rotator->Initialize(frame, transformFor(orientation)))) {
        pixelsFrom = rotator;
        rotator->GetSize(&w, &h);
    }
    Ptr<IWICFormatConverter> premultiplied;
    Ptr<IWICBitmapScaler> scaler;
    if (action.op == Op::Resize) {
        uint32_t nw = w, nh = h;
        actions::resized(w, h, params.resizeTarget, nw, nh);
        if (nw == w && nh == h) { result.skipped = true; result.error = tr::pick(L"Already this size or smaller", L"Уже такого размера или меньше"); return result; }
        // scaled with premultiplied alpha: transparent pixels do not bleed their hidden colour into the edges
        if (FAILED(factory->CreateFormatConverter(&premultiplied)) ||
            FAILED(premultiplied->Initialize(pixelsFrom, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) ||
            FAILED(factory->CreateBitmapScaler(&scaler)) || FAILED(scaler->Initialize(premultiplied, nw, nh, WICBitmapInterpolationModeFant)))
            return fail(tr::pick(L"Cannot scale the image", L"Не удалось изменить размер"));
        pixelsFrom = scaler;
    }
    Ptr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(pixelsFrom, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) || FAILED(converter->GetSize(&w, &h)))
        return fail(tr::pick(L"Cannot convert the pixels", L"Не удалось преобразовать пиксели"));
    if (out.kind == FileKind::WebP && (w > WEBP_MAX_DIMENSION || h > WEBP_MAX_DIMENSION))
        return fail(tr::pick(L"WebP stores at most 16383 pixels per side", L"WebP хранит не больше 16383 пикселей по стороне"));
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
    if (out.kind == FileKind::WebP) {
        uint8_t* data = nullptr;
        size_t n = WebPEncodeBGRA(pixels.data(), (int)w, (int)h, (int)w * 4, (float)std::clamp(params.webpQuality, 1, 100), &data); // an opaque picture gets no alpha plane
        if (cancel) { WebPFree(data); result.cancelled = true; return result; }
        if (!n || !data) { WebPFree(data); return fail(tr::pick(L"Encoding failed", L"Ошибка кодирования")); }
        try {
            out.bytes.assign(data, data + n);
        } catch (...) { WebPFree(data); return fail(tr::pick(L"Not enough memory for this image", L"Не хватает памяти для этого изображения")); }
        WebPFree(data);
    } else {
        bool keepAlpha = (out.kind == FileKind::Png || out.kind == FileKind::Tiff) && alpha && action.op != Op::Pdf; // JPEG / BMP / a PDF page: composited on white
        int quality = action.op == Op::Compress ? params.compressQuality : action.op == Op::Resize ? std::max(params.jpegQuality, 90) : action.op == Op::Pdf ? 92 : params.jpegQuality;
        if (!encodeWic(factory, out.kind, quality, pixels, w, h, keepAlpha, out.bytes, cancel, result)) return result;
    }
    if (action.op == Op::Compress && out.bytes.size() >= out.sourceBytes) {
        out.bytes = {};
        result.skipped = true;
        result.error = tr::pick(L"Already compact: left as it is", L"Уже сжато — оставлено как есть");
        return result;
    }
    result.ok = true;
    return result;
}
// The target folder without a trailing slash ("D:\" keeps its slash, the rest joins with one).
inline std::wstring folderFor(const std::wstring& source, const std::wstring& outFolder) {
    std::wstring folder = outFolder.empty() ? parentOf(source) : outFolder;
    while (folder.size() > 3 && (folder.back() == L'\\' || folder.back() == L'/')) folder.pop_back();
    return folder;
}
// A new hidden temp file in the target folder (same disk: the final move is a rename).
inline HANDLE createTemp(const std::wstring& folder, std::wstring& temp) {
    static std::atomic<unsigned> counter{0};
    wchar_t tag[48];
    swprintf(tag, 48, L"%08lx%08lx%04x", (unsigned long)GetCurrentProcessId(), (unsigned long)GetTickCount64(), (unsigned)counter++);
    temp = folder + L"\\.~shellarchy-" + tag + L".tmp";
    return CreateFileW(longPath(temp).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_HIDDEN, nullptr);
}
inline const wchar_t* writeError(DWORD code) {
    return code == ERROR_DISK_FULL || code == ERROR_HANDLE_DISK_FULL ? tr::pick(L"Disk is full", L"Диск заполнен") : tr::pick(L"Cannot write the result", L"Не удалось записать результат");
}
// Moves the finished temp file to "stem.ext" ("stem (2).ext"…) without ever replacing a file; the temp file is gone afterwards in every outcome.
inline Result placeTemp(const std::wstring& temp, const std::wstring& folder, const std::wstring& stem, const wchar_t* ext, const std::atomic<bool>& cancel) {
    Result result;
    std::set<std::wstring> taken;
    for (int attempt = 0; attempt < 10000; ++attempt) {
        if (cancel) { DeleteFileW(longPath(temp).c_str()); result.cancelled = true; return result; }
        auto name = actions::planOutputName(stem, ext, [&](const std::wstring& n) { return taken.count(n) || exists(folder + L"\\" + n); });
        if (name.empty()) break;
        auto target = folder + L"\\" + name;
        if (MoveFileExW(longPath(temp).c_str(), longPath(target).c_str(), 0)) {
            // the move keeps the temp file's "hidden" mark: a hidden result would not show up in Files or Explorer
            SetFileAttributesW(longPath(target).c_str(), FILE_ATTRIBUTE_NORMAL);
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
// Runs the action on `source` and writes the result next to it (or into `outFolder`).
inline Result process(const std::wstring& source, const Params& params, const std::atomic<bool>& cancel, const std::wstring& outFolder = L"", const Reserve& reserve = nullptr) {
    Encoded encoded;
    Result result = encode(source, params, cancel, reserve, encoded);
    if (!result.ok) return result;
    result.ok = false;
    // ---- hidden temp file in the target folder, then a move that never replaces ----
    std::wstring folder = folderFor(source, outFolder), temp;
    HANDLE t = createTemp(folder, temp);
    if (t == INVALID_HANDLE_VALUE) return fail(tr::pick(L"Cannot write next to the original (read-only folder?)", L"Не удалось записать рядом с оригиналом (папка только для чтения?)"));
    bool written = true;
    const auto* data = encoded.bytes.data();
    for (size_t at = 0, total = encoded.bytes.size(); written && at < total;) {
        if (cancel) { written = false; result.cancelled = true; break; }
        DWORD chunk = (DWORD)std::min<size_t>(1 << 20, total - at), put = 0;
        written = WriteFile(t, data + at, chunk, &put, nullptr) && put == chunk;
        at += put;
    }
    if (written) written = FlushFileBuffers(t) != 0;
    DWORD code = GetLastError();
    CloseHandle(t);
    if (!written) {
        DeleteFileW(longPath(temp).c_str());
        if (!result.cancelled) result.error = writeError(code);
        return result;
    }
    std::wstring stem = actions::outputStem(actions::stemOf(actions::leafOf(source)), *params.action, params.resizeTarget);
    result = placeTemp(temp, folder, stem, actions::extensionFor(encoded.kind), cancel);
    result.before = encoded.sourceBytes;
    result.after = encoded.bytes.size();
    return result;
}
// "Combine into PDF": every source becomes a page (in the given order) of ONE PDF named after the first file. A picture that cannot be read
// is left out and reported in per[i]; per[i].ok means "its page is in the file" (before = source size, after = bytes of the page).
// shortcut: one picture at a time (the PDF is sequential), pages are the picture size at 96 dpi, JPEGs are re-encoded at 92 (EXIF turn applied);
// upgrade with page-size choices and a straight JPEG copy when asked.
inline Result makePdf(const std::vector<std::wstring>& sources, const Params& params, const std::atomic<bool>& cancel, const std::wstring& outFolder, const Reserve& reserve,
                      const std::function<void()>& release, const std::function<void(size_t)>& onStart, const std::function<void(size_t, const Result&)>& onEnd, std::vector<Result>& per) {
    Result total;
    per.assign(sources.size(), Result());
    if (sources.empty()) return fail(tr::pick(L"No pictures", L"Нет изображений"));
    std::wstring folder = folderFor(sources[0], outFolder), temp;
    HANDLE t = createTemp(folder, temp);
    if (t == INVALID_HANDLE_VALUE) return fail(tr::pick(L"Cannot write next to the original (read-only folder?)", L"Не удалось записать рядом с оригиналом (папка только для чтения?)"));
    std::string buffer;
    bool io = true;
    DWORD code = 0;
    auto flush = [&] {
        for (size_t at = 0; at < buffer.size();) {
            DWORD put = 0;
            if (!WriteFile(t, buffer.data() + at, (DWORD)std::min<size_t>(1 << 20, buffer.size() - at), &put, nullptr) || !put) { code = GetLastError(); return false; }
            at += put;
        }
        buffer.clear();
        return true;
    };
    actionspdf::Writer pdf([&](const void* p, size_t n) {
        buffer.append((const char*)p, n);
        if (buffer.size() >= (1u << 20)) io = flush() && io;
        return io;
    });
    io = pdf.begin();
    size_t pages = 0;
    for (size_t i = 0; i < sources.size() && io && !cancel; ++i) {
        onStart(i);
        Encoded encoded;
        Result r = encode(sources[i], params, cancel, reserve, encoded);
        release();
        if (r.ok) {
            actionspdf::Image image;
            actions::FileKind kind = encoded.kind;
            uint64_t sourceBytes = encoded.sourceBytes;
            bool parsed = kind == actions::FileKind::Jpeg ? actionspdf::parseJpeg(std::move(encoded.bytes), image) : actionspdf::parsePng(encoded.bytes, image);
            if (!parsed) r = fail(tr::pick(L"Cannot read the image", L"Не удалось прочитать изображение"));
            else {
                uint64_t from = pdf.size();
                if (!pdf.addPage(image)) { r = Result(); io = false; }
                else {
                    r.before = sourceBytes;
                    r.after = pdf.size() - from;
                    ++pages;
                }
            }
        }
        per[i] = r;
        onEnd(i, r);
    }
    if (io && !cancel && pages) io = pdf.finish() && flush() && FlushFileBuffers(t) != 0;
    if (!io && !code) code = GetLastError();
    CloseHandle(t);
    if (cancel) { DeleteFileW(longPath(temp).c_str()); total.cancelled = true; return total; }
    if (!io || !pages) {
        DeleteFileW(longPath(temp).c_str());
        return fail(!io ? writeError(code) : tr::pick(L"No picture could be added", L"Ни одно изображение не удалось добавить"));
    }
    total = placeTemp(temp, folder, actions::stemOf(actions::leafOf(sources[0])), L".pdf", cancel);
    if (!total.ok) for (auto& r : per) r.ok = false;
    return total;
}
} // namespace actionsimage
