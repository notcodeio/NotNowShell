#pragma once
// "Recognize text (OCR)" of Shellarchy Actions on Windows.Media.Ocr (part of Windows 10/11; the languages are the ones installed for the user's profile
// plus English/Russian when present). No SDK projection: the WinRT interfaces are called by vtable slot like pdf_render.hpp does (the slot numbers were
// read from the Windows metadata). The picture is decoded with WIC (EXIF turn applied), scaled down to the engine's limit, handed over as a
// SoftwareBitmap, and the recognised text is written to "name.txt" (UTF-8 with BOM, so Notepad shows it right) through the hidden temp file.
// Call from a worker thread that has initialised COM. shortcut: pictures only (no PDF pages), the first usable language only, no layout (the text
// comes line by line), a transparent picture is read as it is (alpha is not flattened onto white).
#include "actions_image.hpp"
#include "radios.hpp"
namespace actionsocr {
using actionsimage::Ptr;
using actionsimage::Result;
using actionsimage::fail;
using radios::slot;
template <class... A> HRESULT call(void* object, int index, A... arguments) { return ((HRESULT(STDMETHODCALLTYPE*)(void*, A...))slot(object, index))(object, arguments...); }
// The factory of a runtime class asked for one given interface.
inline void* factory(const wchar_t* className, const GUID& iid) {
    auto& c = radios::combase();
    if (!c.ok()) return nullptr;
    c.initialize(1);
    radios::HSTR name = nullptr;
    if (FAILED(c.create(className, (UINT32)wcslen(className), &name))) return nullptr;
    void* out = nullptr;
    HRESULT hr = c.factory(name, iid, &out);
    c.destroy(name);
    return SUCCEEDED(hr) ? out : nullptr;
}
struct Holder {
    void* p = nullptr;
    Holder() = default;
    explicit Holder(void* x) : p(x) {}
    Holder(const Holder&) = delete;
    Holder& operator=(const Holder&) = delete;
    ~Holder() { radios::release(p); }
    void** out() { return &p; }
    operator void*() const { return p; }
};
inline std::wstring text(radios::HSTR value) {
    std::wstring out;
    UINT32 length = 0;
    if (value)
        if (auto characters = radios::combase().buffer(value, &length)) out.assign(characters, length);
    return out;
}
// Engines to try: English and Russian when installed, else the user's profile language.
inline std::vector<void*> enginesFor(void* statics) {
    std::vector<void*> found;
    void* engine = nullptr;
    static const GUID iidLanguageFactory = {0x9B0252AC, 0x0C27, 0x44F8, {0xB7, 0x92, 0x97, 0x93, 0xFB, 0x66, 0xC6, 0x3E}};
    Holder languages(factory(L"Windows.Globalization.Language", iidLanguageFactory));
    for (const wchar_t* tag : {L"en-US", L"ru-RU"}) {
        if (!languages.p) break;
        radios::HSTR name = nullptr;
        auto& c = radios::combase();
        if (FAILED(c.create(tag, (UINT32)wcslen(tag), &name))) continue;
        void* language = nullptr;
        bool made = SUCCEEDED(call(languages, 6, name, &language)) && language;
        c.destroy(name);
        if (!made) continue;
        engine = nullptr;
        if (SUCCEEDED(call(statics, 9, language, &engine)) && engine) found.push_back(engine);
        radios::release(language);
    }
    if (found.empty() && SUCCEEDED(call(statics, 10, &engine)) && engine) found.push_back(engine);
    return found;
}
// How believable a reading is: letters of the main script count, letters of the other script (a Latin word read as Cyrillic look-alikes) count against.
inline int believable(const std::wstring& s) {
    int latin = 0, cyrillic = 0;
    for (wchar_t c : s) {
        if ((c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z')) ++latin;
        else if (c >= 0x0400 && c <= 0x04FF) ++cyrillic;
    }
    return std::max(latin, cyrillic) - 2 * std::min(latin, cyrillic);
}
// The picture as BGRA pixels, turned by its EXIF orientation, at most `limit` pixels on the long side.
inline bool load(const std::wstring& path, UINT limit, std::vector<BYTE>& pixels, UINT& w, UINT& h) {
    Ptr<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return false;
    Ptr<IWICBitmapDecoder> decoder;
    Ptr<IWICBitmapFrameDecode> frame;
    if (FAILED(wic->CreateDecoderFromFilename(actionsimage::longPath(path).c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) || FAILED(decoder->GetFrame(0, &frame))) return false;
    int turn = actionsimage::orientationOf(frame);
    IWICBitmapSource* source = frame;
    Ptr<IWICBitmapFlipRotator> rotator;
    if (turn != 1 && SUCCEEDED(wic->CreateBitmapFlipRotator(&rotator)) && SUCCEEDED(rotator->Initialize(source, actionsimage::transformFor(turn)))) source = rotator;
    UINT sw = 0, sh = 0;
    if (FAILED(source->GetSize(&sw, &sh)) || !sw || !sh || (uint64_t)sw * sh > 400000000ull) return false;
    w = sw, h = sh;
    Ptr<IWICBitmapScaler> scaler;
    if (std::max(sw, sh) > limit) {
        double scale = (double)limit / std::max(sw, sh);
        w = std::max(1u, (UINT)(sw * scale)), h = std::max(1u, (UINT)(sh * scale));
        if (FAILED(wic->CreateBitmapScaler(&scaler)) || FAILED(scaler->Initialize(source, w, h, WICBitmapInterpolationModeFant))) return false;
        source = scaler;
    }
    Ptr<IWICFormatConverter> converter;
    if (FAILED(wic->CreateFormatConverter(&converter)) || FAILED(converter->Initialize(source, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return false;
    pixels.resize((size_t)w * h * 4);
    return SUCCEEDED(converter->CopyPixels(nullptr, w * 4, (UINT)pixels.size(), pixels.data()));
}
inline Result recognize(const std::wstring& source, const std::atomic<bool>& cancel, const std::wstring& outFolder) {
    Result result;
    if (cancel) { result.cancelled = true; return result; }
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (GetFileAttributesExW(actionsimage::longPath(source).c_str(), GetFileExInfoStandard, &info)) result.before = (uint64_t)info.nFileSizeHigh << 32 | info.nFileSizeLow;
    static const GUID iidOcrStatics = {0x5BFFA85A, 0x3384, 0x3540, {0x99, 0x40, 0x69, 0x91, 0x20, 0xD4, 0x28, 0xA8}}, iidBitmapStatics = {0xDF0385DB, 0x672F, 0x4A9D, {0x80, 0x6E, 0xC2, 0x44, 0x2F, 0x34, 0x3E, 0x86}},
                       iidBufferFactory = {0x71AF914D, 0xC10F, 0x484B, {0xBC, 0x50, 0x14, 0xBC, 0x62, 0x3B, 0x3A, 0x27}}, iidByteAccess = {0x905A0FEF, 0xBC53, 0x11DF, {0x8C, 0x49, 0x00, 0x1E, 0x4F, 0xC6, 0x86, 0xDA}};
    Holder ocr(factory(L"Windows.Media.Ocr.OcrEngine", iidOcrStatics));
    if (!ocr.p) return fail(tr::pick(L"Text recognition is not available in this Windows", L"Распознавание текста недоступно в этой Windows"));
    std::vector<void*> engines = enginesFor(ocr);
    struct Release { std::vector<void*>& list; ~Release() { for (auto* e : list) radios::release(e); } } releaser{engines};
    if (engines.empty()) return fail(tr::pick(L"No text recognition language is installed (Settings > Time & language > Language)", L"Не установлен язык распознавания текста (Параметры > Время и язык > Язык)"));
    UINT32 limit = 0;
    if (FAILED(call(ocr, 6, &limit)) || !limit) limit = 4096;
    std::vector<BYTE> pixels;
    UINT w = 0, h = 0;
    if (!load(source, limit, pixels, w, h)) return fail(tr::pick(L"Cannot read the picture", L"Не удалось прочитать картинку"));
    if (cancel) { result.cancelled = true; return result; }
    Holder bufferFactory(factory(L"Windows.Storage.Streams.Buffer", iidBufferFactory)), bitmaps(factory(L"Windows.Graphics.Imaging.SoftwareBitmap", iidBitmapStatics));
    Holder buffer, access, bitmap;
    bool ok = bufferFactory.p && bitmaps.p && SUCCEEDED(call(bufferFactory, 6, (UINT32)pixels.size(), buffer.out())) && buffer.p &&
              SUCCEEDED(call(buffer, 0, &iidByteAccess, access.out())) && access.p;
    BYTE* bytes = nullptr;
    ok = ok && SUCCEEDED(call(access, 3, &bytes)) && bytes;
    if (ok) memcpy(bytes, pixels.data(), pixels.size());
    ok = ok && SUCCEEDED(call(buffer, 8, (UINT32)pixels.size())) && SUCCEEDED(call(bitmaps, 9, buffer.p, 87 /* Bgra8 */, (INT32)w, (INT32)h, bitmap.out())) && bitmap.p;
    if (!ok) return fail(tr::pick(L"The text recognition failed", L"Не удалось распознать текст"));
    std::wstring found;
    int best = -1000000;
    bool any = false;
    for (void* engine : engines) { // the most believable reading wins
        Holder operation, recognised;
        if (cancel || FAILED(call(engine, 6, bitmap.p, operation.out())) || !operation.p || !radios::await(operation.p, recognised.out(), 120000) || !recognised.p) continue;
        std::wstring reading;
        Holder lines; // IVectorView<OcrLine>: 6 GetAt, 7 get_Size; one text line per OcrLine
        UINT32 count = 0;
        if (SUCCEEDED(call(recognised, 6, lines.out())) && lines.p && SUCCEEDED(call(lines, 7, &count)))
            for (UINT32 i = 0; i < count && i < 5000; ++i) {
                Holder line;
                radios::HSTR value = nullptr;
                if (SUCCEEDED(call(lines, 6, i, line.out())) && line.p && SUCCEEDED(call(line, 7, &value))) reading += (reading.empty() ? L"" : L"\n") + text(value);
                radios::combase().destroy(value);
            }
        if (reading.empty()) { // no lines: the plain text of the result
            radios::HSTR value = nullptr;
            if (SUCCEEDED(call(recognised, 8, &value))) reading = text(value);
            radios::combase().destroy(value);
        }
        any = true;
        if (believable(reading) > best) best = believable(reading), found = reading;
    }
    if (cancel) { result.cancelled = true; return result; }
    if (!any) return fail(tr::pick(L"The text recognition failed", L"Не удалось распознать текст"));
    while (!found.empty() && (found.back() == L'\r' || found.back() == L'\n' || found.back() == L' ')) found.pop_back();
    if (found.empty()) {
        result.skipped = true;
        result.error = tr::pick(L"No text found in the picture", L"В картинке не найден текст");
        return result;
    }
    std::wstring crlf;
    for (wchar_t c : found) {
        if (c == L'\n' && (crlf.empty() || crlf.back() != L'\r')) crlf += L'\r';
        crlf += c;
    }
    std::string utf8(3, '\0');
    utf8[0] = (char)0xEF, utf8[1] = (char)0xBB, utf8[2] = (char)0xBF;
    int n = WideCharToMultiByte(CP_UTF8, 0, crlf.data(), (int)crlf.size(), nullptr, 0, nullptr, nullptr);
    utf8.resize(3 + (size_t)std::max(n, 0));
    WideCharToMultiByte(CP_UTF8, 0, crlf.data(), (int)crlf.size(), utf8.data() + 3, n, nullptr, nullptr);
    std::wstring folder = actionsimage::folderFor(source, outFolder), temp;
    HANDLE t = actionsimage::createTemp(folder, temp);
    if (t == INVALID_HANDLE_VALUE) return fail(tr::pick(L"Cannot write next to the original (read-only folder?)", L"Не удалось записать рядом с оригиналом (папка только для чтения?)"));
    DWORD put = 0, code = 0;
    bool written = WriteFile(t, utf8.data(), (DWORD)utf8.size(), &put, nullptr) && put == utf8.size() && FlushFileBuffers(t);
    if (!written) code = GetLastError();
    CloseHandle(t);
    if (!written) { DeleteFileW(actionsimage::longPath(temp).c_str()); return fail(actionsimage::writeError(code)); }
    auto placed = actionsimage::placeTemp(temp, folder, actions::stemOf(actions::leafOf(source)), L".txt", cancel);
    placed.before = result.before;
    placed.after = utf8.size();
    if (placed.ok) {
        size_t lines = 1;
        for (wchar_t c : found) lines += c == L'\n';
        placed.warning = std::to_wstring(lines) + tr::pick(L" lines", L" строк");
        placed.detail = actions::leafOf(source) + L"\r\n" + crlf + L"\r\n";
    }
    return placed;
}
} // namespace actionsocr
