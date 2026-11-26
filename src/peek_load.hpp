#pragma once
// Part of peek.cpp: loading files on the worker thread, neighbours and show
// ---- Loading (worker thread) ---------------------------------------------------------------------------------------------
static std::wstring dateText(const FILETIME& ft) {
    FILETIME local;
    SYSTEMTIME st, now;
    if (!FileTimeToLocalFileTime(&ft, &local) || !FileTimeToSystemTime(&local, &st)) return L"";
    GetLocalTime(&now);
    wchar_t time[16];
    swprintf(time, 16, L"%02d:%02d", st.wHour, st.wMinute);
    if (st.wYear == now.wYear && st.wMonth == now.wMonth && st.wDay == now.wDay) return either(L"today at ", L"сегодня в ") + time;
    wchar_t day[64]{};
    if (!GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &st, nullptr, day, 64, nullptr)) swprintf(day, 64, L"%02d.%02d.%04d", st.wDay, st.wMonth, st.wYear);
    return std::wstring(day) + L" " + time;
}
static int readExifOrientation(IWICBitmapFrameDecode* frame) {
    if (!frame) return 1;
    IWICMetadataQueryReader* reader = nullptr;
    if (FAILED(frame->GetMetadataQueryReader(&reader)) || !reader) return 1;
    PROPVARIANT val;
    PropVariantInit(&val);
    int orientation = 1;
    const wchar_t* queries[] = {
        L"/ifd/{ushort=274}",
        L"/app1/ifd/{ushort=274}",
        L"/ifd/exif/{ushort=274}",
        L"/app1/ifd/exif/{ushort=274}",
        L"/[0]ifd/{ushort=274}",
        L"/{ushort=274}",
        L"System.Photo.Orientation"
    };
    for (auto q : queries) {
        if (SUCCEEDED(reader->GetMetadataByName(q, &val))) {
            if (val.vt == VT_UI2) orientation = val.uiVal;
            else if (val.vt == VT_I4 || val.vt == VT_UI4) orientation = (int)val.lVal;
            PropVariantClear(&val);
            if (orientation > 1) break;
        }
    }
    reader->Release();
    return orientation;
}
static int detectFileOrientation(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return 1;
    BYTE buf[16384];
    DWORD got = 0;
    if (!ReadFile(f, buf, sizeof(buf), &got, nullptr) || got < 16) { CloseHandle(f); return 1; }
    CloseHandle(f);

    size_t tiffStart = 0;
    bool found = false;
    if ((buf[0] == 0x49 && buf[1] == 0x49 && buf[2] == 0x2A && buf[3] == 0x00) ||
        (buf[0] == 0x4D && buf[1] == 0x4D && buf[2] == 0x00 && buf[3] == 0x2A)) {
        tiffStart = 0;
        found = true;
    } else {
        for (size_t i = 0; i + 14 < got; ++i) {
            if (buf[i] == 0xFF && buf[i + 1] == 0xE1) {
                if (buf[i + 4] == 'E' && buf[i + 5] == 'x' && buf[i + 6] == 'i' && buf[i + 7] == 'f' &&
                    buf[i + 8] == 0 && buf[i + 9] == 0) {
                    tiffStart = i + 10;
                    found = true;
                    break;
                }
            }
        }
    }
    if (!found || tiffStart + 8 > got) return 1;

    bool le = (buf[tiffStart] == 0x49 && buf[tiffStart + 1] == 0x49 && buf[tiffStart + 2] == 0x2A && buf[tiffStart + 3] == 0x00);
    bool be = (buf[tiffStart] == 0x4D && buf[tiffStart + 1] == 0x4D && buf[tiffStart + 2] == 0x00 && buf[tiffStart + 3] == 0x2A);
    if (!le && !be) return 1;

    auto u16 = [&](size_t off) -> uint16_t {
        if (off + 2 > got) return 0;
        return le ? (uint16_t)(buf[off] | (buf[off + 1] << 8)) : (uint16_t)((buf[off] << 8) | buf[off + 1]);
    };
    auto u32 = [&](size_t off) -> uint32_t {
        if (off + 4 > got) return 0;
        return le ? (uint32_t)(buf[off] | (buf[off + 1] << 8) | (buf[off + 2] << 16) | (buf[off + 3] << 24))
                  : (uint32_t)((buf[off] << 24) | (buf[off + 1] << 16) | (buf[off + 2] << 8) | buf[off + 3]);
    };

    uint32_t ifdRel = u32(tiffStart + 4);
    size_t ifdOff = tiffStart + ifdRel;
    if (ifdOff + 2 > got) return 1;
    uint16_t count = u16(ifdOff);
    size_t tagOff = ifdOff + 2;
    for (uint16_t i = 0; i < count && tagOff + 12 <= got; ++i, tagOff += 12) {
        uint16_t tag = u16(tagOff);
        if (tag == 0x0112) {
            uint16_t val = u16(tagOff + 8);
            return (val >= 1 && val <= 8) ? (int)val : 1;
        }
    }
    return 1;
}
static int detectVideoRotation(const std::wstring& path) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return 0;
    std::vector<BYTE> buf(262144);
    DWORD got = 0;
    if (!ReadFile(file, buf.data(), (DWORD)buf.size(), &got, nullptr) || got < 128) {
        CloseHandle(file);
        return 0;
    }
    CloseHandle(file);
    buf.resize(got);

    for (size_t i = 0; i + 84 < buf.size(); ++i) {
        if (buf[i] == 't' && buf[i + 1] == 'k' && buf[i + 2] == 'h' && buf[i + 3] == 'd') {
            size_t pos = i + 4;
            BYTE version = buf[pos];
            size_t matrixOffset = (version == 1) ? (pos + 4 + 32 + 16) : (pos + 4 + 20 + 16);
            if (matrixOffset + 36 <= buf.size()) {
                auto readI32 = [&](size_t off) -> int32_t {
                    return (int32_t)((uint32_t)buf[off] << 24 | (uint32_t)buf[off + 1] << 16 | (uint32_t)buf[off + 2] << 8 | (uint32_t)buf[off + 3]);
                };
                int32_t a = readI32(matrixOffset);
                int32_t b = readI32(matrixOffset + 4);
                int32_t c = readI32(matrixOffset + 12);
                int32_t d = readI32(matrixOffset + 16);
                if (b == 0x00010000 && c == (int32_t)0xFFFF0000) return 90;
                if (a == (int32_t)0xFFFF0000 && d == (int32_t)0xFFFF0000) return 180;
                if (b == (int32_t)0xFFFF0000 && c == 0x00010000) return 270;
            }
        }
    }
    return 0;
}
static bool decodeFile(const std::wstring& path, Content& out) {
    IWICImagingFactory* factory = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    IWICFormatConverter* converter = nullptr;
    IWICBitmapFlipRotator* rotator = nullptr;
    HRESULT code = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (SUCCEEDED(code)) code = factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder);
    if (SUCCEEDED(code)) code = decoder->GetFrame(0, &frame);
    IWICBitmapSource* source = frame;
    if (SUCCEEDED(code)) {
        int orientation = readExifOrientation(frame);
        if (orientation <= 1) orientation = detectFileOrientation(path);
        WICBitmapTransformOptions transformOpt = WICBitmapTransformRotate0;
        if (orientation == 3) transformOpt = WICBitmapTransformRotate180;
        else if (orientation == 6) transformOpt = WICBitmapTransformRotate90;
        else if (orientation == 8) transformOpt = WICBitmapTransformRotate270;
        else if (orientation == 2) transformOpt = WICBitmapTransformFlipHorizontal;
        else if (orientation == 4) transformOpt = WICBitmapTransformFlipVertical;
        if (transformOpt != WICBitmapTransformRotate0) {
            if (SUCCEEDED(factory->CreateBitmapFlipRotator(&rotator))) {
                if (SUCCEEDED(rotator->Initialize(frame, transformOpt))) {
                    source = rotator;
                }
            }
        }
    }
    UINT w = 0, h = 0;
    if (SUCCEEDED(code)) code = source->GetSize(&w, &h);
    if (SUCCEEDED(code) && (!w || !h || (uint64_t)w * h > 120000000ull)) code = E_INVALIDARG;
    UINT shownW = w, shownH = h;
    if (SUCCEEDED(code)) {
        double scale = std::min(1.0, 2560.0 / std::max(w, h));
        shownW = std::max(1U, (UINT)(w * scale));
        shownH = std::max(1U, (UINT)(h * scale));
        code = factory->CreateBitmapScaler(&scaler);
    }
    if (SUCCEEDED(code)) code = scaler->Initialize(source, shownW, shownH, WICBitmapInterpolationModeFant);
    if (SUCCEEDED(code)) code = factory->CreateFormatConverter(&converter);
    if (SUCCEEDED(code)) code = converter->Initialize(scaler, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
    if (SUCCEEDED(code)) {
        out.pixels.resize((size_t)shownW * shownH);
        code = converter->CopyPixels(nullptr, shownW * 4, (UINT)(out.pixels.size() * 4), (BYTE*)out.pixels.data());
    }
    if (SUCCEEDED(code)) {
        out.width = (int)shownW;
        out.height = (int)shownH;
        out.meta = std::to_wstring(w) + L" × " + std::to_wstring(h);
    } else
        out.pixels.clear();
    if (converter) converter->Release();
    if (scaler) scaler->Release();
    if (rotator) rotator->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (factory) factory->Release();
    return SUCCEEDED(code);
}
// The picture the shell makes for any file (PDF first page, video frame, Office document, archive icon ...).
static bool shellPicture(const std::wstring& path, Content& out, bool thumbnailOnly = false) {
    IShellItemImageFactory* factory = nullptr;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&factory)))) return false;
    HBITMAP bitmap = nullptr;
    HRESULT hr = factory->GetImage(SIZE{2560, 2560}, SIIGBF_BIGGERSIZEOK | (thumbnailOnly ? SIIGBF_THUMBNAILONLY : 0), &bitmap);
    factory->Release();
    if (FAILED(hr) || !bitmap) return false;
    BITMAP info{};
    bool ok = GetObjectW(bitmap, sizeof(info), &info) && info.bmWidth > 0 && info.bmHeight > 0;
    if (ok) {
        BITMAPINFO bi{};
        bi.bmiHeader = {sizeof(BITMAPINFOHEADER), info.bmWidth, -info.bmHeight, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
        out.pixels.resize((size_t)info.bmWidth * info.bmHeight);
        HDC dc = GetDC(nullptr);
        ok = GetDIBits(dc, bitmap, 0, info.bmHeight, out.pixels.data(), &bi, DIB_RGB_COLORS) == info.bmHeight;
        ReleaseDC(nullptr, dc);
        if (ok) {
            bool anyAlpha = false;
            for (auto p : out.pixels) anyAlpha |= (p >> 24) != 0;
            if (!anyAlpha) for (auto& p : out.pixels) p |= 0xFF000000u; // an opaque bitmap with no alpha channel
            out.width = info.bmWidth;
            out.height = info.bmHeight;
            out.thumbnail = true;
            if (out.meta.empty()) out.meta = std::to_wstring(info.bmWidth) + L" × " + std::to_wstring(info.bmHeight);
        }
    }
    DeleteObject(bitmap);
    return ok;
}
// Direct extraction of embedded JPEG preview from RAW camera files (CR2, CR3, NEF, ARW, DNG, ORF, RW2, RAF, PEF)
static bool decodeEmbeddedJpeg(const std::wstring& path, Content& out) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER fs{};
    if (!GetFileSizeEx(file, &fs) || fs.QuadPart < 1024) {
        CloseHandle(file);
        return false;
    }
    size_t readLen = (size_t)std::min<uint64_t>((uint64_t)fs.QuadPart, 32ull * 1024 * 1024);
    std::vector<BYTE> buf(readLen);
    DWORD got = 0;
    if (!ReadFile(file, buf.data(), (DWORD)readLen, &got, nullptr) || got < 1024) {
        CloseHandle(file);
        return false;
    }
    CloseHandle(file);
    buf.resize(got);

    size_t bestStart = 0, bestLen = 0;
    for (size_t i = 0; i + 4 < buf.size(); ++i) {
        if (buf[i] == 0xFF && buf[i + 1] == 0xD8 && buf[i + 2] == 0xFF) {
            for (size_t j = i + 2; j + 1 < buf.size(); ++j) {
                if (buf[j] == 0xFF && buf[j + 1] == 0xD9) {
                    size_t len = (j + 2) - i;
                    if (len > bestLen && len >= 32768) {
                        bestLen = len;
                        bestStart = i;
                    }
                    i = j + 1;
                    break;
                }
            }
        }
    }
    if (bestLen == 0) return false;

    IWICImagingFactory* factory = nullptr;
    IWICStream* stream = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    IWICFormatConverter* converter = nullptr;
    IWICBitmapFlipRotator* rotator = nullptr;
    HRESULT code = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (SUCCEEDED(code)) code = factory->CreateStream(&stream);
    if (SUCCEEDED(code)) code = stream->InitializeFromMemory(buf.data() + bestStart, (DWORD)bestLen);
    if (SUCCEEDED(code)) code = factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder);
    if (SUCCEEDED(code)) code = decoder->GetFrame(0, &frame);
    IWICBitmapSource* source = frame;
    if (SUCCEEDED(code)) {
        int orientation = readExifOrientation(frame);
        WICBitmapTransformOptions transformOpt = WICBitmapTransformRotate0;
        if (orientation == 3) transformOpt = WICBitmapTransformRotate180;
        else if (orientation == 6) transformOpt = WICBitmapTransformRotate90;
        else if (orientation == 8) transformOpt = WICBitmapTransformRotate270;
        else if (orientation == 2) transformOpt = WICBitmapTransformFlipHorizontal;
        else if (orientation == 4) transformOpt = WICBitmapTransformFlipVertical;
        if (transformOpt != WICBitmapTransformRotate0) {
            if (SUCCEEDED(factory->CreateBitmapFlipRotator(&rotator))) {
                if (SUCCEEDED(rotator->Initialize(frame, transformOpt))) {
                    source = rotator;
                }
            }
        }
    }
    UINT w = 0, h = 0;
    if (SUCCEEDED(code)) code = source->GetSize(&w, &h);
    if (SUCCEEDED(code) && (!w || !h || (uint64_t)w * h > 120000000ull)) code = E_INVALIDARG;
    UINT shownW = w, shownH = h;
    if (SUCCEEDED(code)) {
        double scale = std::min(1.0, 2560.0 / std::max(w, h));
        shownW = std::max(1U, (UINT)(w * scale));
        shownH = std::max(1U, (UINT)(h * scale));
        code = factory->CreateBitmapScaler(&scaler);
    }
    if (SUCCEEDED(code)) code = scaler->Initialize(source, shownW, shownH, WICBitmapInterpolationModeFant);
    if (SUCCEEDED(code)) code = factory->CreateFormatConverter(&converter);
    if (SUCCEEDED(code)) code = converter->Initialize(scaler, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
    if (SUCCEEDED(code)) {
        out.pixels.resize((size_t)shownW * shownH);
        code = converter->CopyPixels(nullptr, shownW * 4, (UINT)(out.pixels.size() * 4), (BYTE*)out.pixels.data());
    }
    if (SUCCEEDED(code)) {
        out.width = (int)shownW;
        out.height = (int)shownH;
        out.thumbnail = false;
        out.meta = std::to_wstring(w) + L" × " + std::to_wstring(h);
    } else
        out.pixels.clear();
    if (converter) converter->Release();
    if (scaler) scaler->Release();
    if (rotator) rotator->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (stream) stream->Release();
    if (factory) factory->Release();
    return SUCCEEDED(code);
}
// A file as a reader of bytes for archive_read.hpp.
struct FileReader {
    HANDLE handle = INVALID_HANDLE_VALUE;
    archive::Source source;
    bool open(const std::wstring& path) {
        handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        LARGE_INTEGER length{};
        if (handle == INVALID_HANDLE_VALUE || !GetFileSizeEx(handle, &length)) return false;
        HANDLE h = handle;
        source.size = (uint64_t)length.QuadPart;
        source.read = [h](uint64_t at, uint8_t* buffer, size_t count) {
            LARGE_INTEGER to;
            to.QuadPart = (LONGLONG)at;
            DWORD got = 0;
            return SetFilePointerEx(h, to, nullptr, FILE_BEGIN) && ReadFile(h, buffer, (DWORD)count, &got, nullptr) && got == count;
        };
        return true;
    }
    ~FileReader() {
        if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
    }
};
// Lines of plain text (tabs expanded) with one plain span each.
static void setPlainLines(Content& c, const std::wstring& text, size_t maxLines = 3000) {
    std::wstring line;
    auto flush = [&] {
        std::wstring expanded;
        for (auto ch : line) {
            if (ch == L'\t') expanded.append(4 - expanded.size() % 4, L' ');
            else expanded += ch;
        }
        c.spans.push_back({{0, expanded.size(), peek::Token::Plain}});
        c.lines.push_back(std::move(expanded));
        line.clear();
    };
    for (auto ch : text) {
        if (ch == L'\n') flush();
        else if (ch != L'\r') line += ch;
        if (c.lines.size() >= maxLines) break;
    }
    if (c.lines.size() < maxLines && (!line.empty() || c.lines.empty())) flush();
}
// The file list of an archive (ZIP family, TAR, TAR.GZ, GZ, RAR, 7z). False when the format has no reader here.
static bool listArchive(const std::wstring& path, Content& c, std::wstring& note) {
    FileReader file;
    if (!file.open(path)) return false;
    auto ext = peek::extension(path);
    std::vector<archive::Item> items;
    bool ok = false;
    if (ext == L".rar") ok = archive::listRar(file.source, items);
    else if (ext == L".7z") {
        bool compressedHeader = false;
        ok = archive::listSevenZip(file.source, items, &compressedHeader);
        if (!ok && compressedHeader) note = either(L"The list of files in this 7-Zip archive uses a header layout that cannot be read: not shown.", L"Список файлов этого 7-Zip архива устроен так, что прочитать его не удалось: не показан.");
    } else if (ext == L".tar") ok = archive::listTar(file.source, items);
    else if (ext == L".gz" || ext == L".tgz") {
        std::vector<uint8_t> packed((size_t)std::min<uint64_t>(file.source.size, 8u << 20)), plain;
        std::wstring original;
        if (!packed.empty() && file.source.at(0, packed.data(), packed.size()) && archive::gunzip(packed.data(), packed.size(), 24u << 20, plain, &original)) {
            archive::Source memory;
            memory.size = plain.size();
            memory.read = [&plain](uint64_t at, uint8_t* buffer, size_t count) {
                if (at + count > plain.size()) return false;
                memcpy(buffer, plain.data() + at, count);
                return true;
            };
            ok = archive::listTar(memory, items);
            if (!ok) { // a single compressed file
                archive::Item item;
                item.name = original.empty() ? peek::leaf(path).substr(0, peek::leaf(path).size() - peek::extension(path).size()) : original;
                item.size = plain.size();
                items.push_back(item);
                ok = true;
            }
        }
    } else if (ext == L".zip" || ext == L".jar" || ext == L".apk" || ext == L".epub" || ext == L".cbz" || ext == L".vsix" || ext == L".nupkg" || ext == L".whl")
        ok = archive::listZip(file.source, items);
    if (!ok) return false;
    unsigned long long files = 0, folders = 0, total = 0;
    for (auto& item : items) {
        c.entries.push_back({item.name, item.directory, item.size});
        (item.directory ? folders : files) += 1;
        total += item.size;
    }
    c.meta = peek::filesText(files, russian()) + (folders ? L" · " + peek::countText(folders, russian(), L"папка", L"папки", L"папок", tr::pick(L"folder", L"папка"), tr::pick(L"folders", L"папок")) : L"") + L" · " + peek::sizeText(total, russian());
    return true;
}
// The text of a Word / Excel / PowerPoint / OpenDocument / RTF file.
static std::wstring documentText(const std::wstring& path) {
    auto ext = peek::extension(path);
    FileReader file;
    if (!file.open(path)) return L"";
    if (ext == L".rtf") {
        std::vector<uint8_t> bytes((size_t)std::min<uint64_t>(file.source.size, 2u << 20));
        if (bytes.empty() || !file.source.at(0, bytes.data(), bytes.size())) return L"";
        return peek::rtfText(std::string((const char*)bytes.data(), bytes.size()));
    }
    std::vector<archive::Item> items;
    if (!archive::listZip(file.source, items)) return L"";
    if (ext == L".xlsx" || ext == L".xlsm") return archive::xlsxText(file.source, items);
    if (ext == L".pptx" || ext == L".pptm") return archive::pptxText(file.source, items, russian());
    if (ext == L".odt" || ext == L".ods" || ext == L".odp") return archive::odfText(file.source, items);
    return archive::docxText(file.source, items);
}
// The first bytes of a file as a hex dump (what a file with no better preview shows).
static void hexFallback(const std::wstring& path, Content& c, unsigned long long size) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    std::vector<unsigned char> bytes(4096);
    DWORD got = 0;
    if (file != INVALID_HANDLE_VALUE) {
        ReadFile(file, bytes.data(), (DWORD)bytes.size(), &got, nullptr);
        CloseHandle(file);
    }
    bytes.resize(got);
    if (bytes.empty()) {
        c.failed = true;
        c.note = either(L"The file is empty.", L"Файл пуст.");
        return;
    }
    for (auto& l : peek::hexLines(bytes.data(), bytes.size())) {
        c.spans.push_back({{0, l.size(), peek::Token::Plain}});
        c.lines.push_back(l);
    }
    c.truncated = size > bytes.size();
}
static Content load(const std::wstring& path, UINT32 pageIndex) {
    Content c;
    c.path = path;
    c.name = peek::leaf(path);
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) {
        c.failed = true;
        c.note = either(L"The file is not available.", L"Файл недоступен.");
        return c;
    }
    bool dir = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    c.kind = peek::classify(path, dir);
    unsigned long long size = ((unsigned long long)data.nFileSizeHigh << 32) | data.nFileSizeLow;
    auto type = peek::typeName(path, c.kind, russian());
    auto when = dateText(data.ftLastWriteTime);
    std::wstring extra;
    if (c.kind == Kind::Folder) {
        std::vector<Entry> list;
        unsigned long long files = 0, total = 0, folders = 0;
        WIN32_FIND_DATAW f;
        HANDLE h = FindFirstFileExW((path + (path.back() == L'\\' ? L"*" : L"\\*")).c_str(), FindExInfoBasic, &f, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (!wcscmp(f.cFileName, L".") || !wcscmp(f.cFileName, L"..")) continue;
                if (f.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
                bool isDir = (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                unsigned long long s = ((unsigned long long)f.nFileSizeHigh << 32) | f.nFileSizeLow;
                (isDir ? folders : files) += 1;
                if (!isDir) total += s;
                if (list.size() < 300) list.push_back({f.cFileName, isDir, s});
            } while (files + folders < 20000 && FindNextFileW(h, &f));
            FindClose(h);
        }
        std::vector<peek::Neighbour> order;
        for (auto& e : list) order.push_back({e.name, e.dir});
        peek::sortNeighbours(order);
        std::vector<Entry> sorted;
        for (auto& o : order)
            for (auto& e : list)
                if (e.name == o.name) {
                    sorted.push_back(e);
                    break;
                }
        c.entries = std::move(sorted);
        extra = peek::filesText(files, russian()) + (folders ? L" · " + peek::countText(folders, russian(), L"папка", L"папки", L"папок", tr::pick(L"folder", L"папка"), tr::pick(L"folders", L"папок")) : L"") + L" · " + peek::sizeText(total, russian());
    } else if (c.kind == Kind::Image) {
        if (!decodeFile(path, c) && !shellPicture(path, c) && !decodeEmbeddedJpeg(path, c)) {
            c.failed = true;
            c.note = either(L"This picture can't be shown.", L"Не удаётся показать это изображение.");
        }
        extra = c.meta.empty() ? L"" : c.meta + L" · " + peek::sizeText(size, russian());
        if (extra.empty()) extra = peek::sizeText(size, russian());
    } else if (c.kind == Kind::Text) {
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        std::vector<BYTE> bytes;
        if (file != INVALID_HANDLE_VALUE) {
            bytes.resize((size_t)std::min<unsigned long long>(size, 65536));
            DWORD got = 0;
            if (!bytes.empty()) ReadFile(file, bytes.data(), (DWORD)bytes.size(), &got, nullptr);
            bytes.resize(got);
            CloseHandle(file);
        }
        auto decoded = filepreview::decodeText(bytes, size > 65536);
        if (decoded.kind == filepreview::Kind::Unavailable && !bytes.empty() && std::find(bytes.begin(), bytes.end(), 0) == bytes.end()) {
            // not UTF-8 and no binary zeros: text in the old code page of this PC (Windows-1251 and the like)
            int n = MultiByteToWideChar(CP_ACP, 0, (const char*)bytes.data(), (int)bytes.size(), nullptr, 0);
            if (n > 0) {
                decoded.text.resize((size_t)n);
                MultiByteToWideChar(CP_ACP, 0, (const char*)bytes.data(), (int)bytes.size(), decoded.text.data(), n);
                decoded.kind = filepreview::Kind::Text;
                decoded.truncated = size > 65536;
            }
        }
        if (decoded.kind != filepreview::Kind::Text) {
            hexFallback(path, c, size); // a "text" file that is binary: show its bytes
        } else {
            c.truncated = decoded.truncated;
            auto family = peek::familyOf(path);
            bool block = false;
            std::wstring line;
            auto flush = [&] {
                std::wstring expanded;
                for (auto ch : line) {
                    if (ch == L'\t') expanded.append(4 - expanded.size() % 4, L' ');
                    else expanded += ch;
                }
                c.spans.push_back(peek::highlight(family, expanded, block));
                c.lines.push_back(std::move(expanded));
                line.clear();
            };
            for (auto ch : decoded.text) {
                if (ch == L'\n') flush();
                else if (ch != L'\r') line += ch;
                if (c.lines.size() >= 3000) break;
            }
            if (!line.empty() || c.lines.empty()) flush();
            extra = std::to_wstring(c.lines.size()) + (c.truncated ? tr::pick(L"+ lines", L"+ строк") : tr::pick(L" lines", L" строк")) + L" · " + peek::sizeText(size, russian());
        }
    } else if (c.kind == Kind::Pdf) {
        // Windows.Data.Pdf completes its asynchronous calls on the multithreaded apartment: a thread of its own (the loader is STA for the shell).
        bool rendered = false;
        std::thread([&] {
            auto mta = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            pdfrender::Document doc;
            if (pdfrender::open(path, doc) && pdfrender::render(doc, std::min<UINT32>(pageIndex, doc.pages - 1), 1700, c.pixels, c.width, c.height)) {
                c.pages = doc.pages;
                c.page = std::min<UINT32>(pageIndex, doc.pages - 1);
                rendered = true;
            }
            if (SUCCEEDED(mta)) CoUninitialize();
        }).join();
        if (!rendered && !shellPicture(path, c)) {
            c.failed = true;
            c.note = either(L"This PDF can't be shown (it may be protected).", L"Не удаётся показать этот PDF (возможно, он защищён).");
        }
        extra = (c.pages ? std::to_wstring(c.pages) + either(c.pages == 1 ? L" page" : L" pages", L" стр.") + L" · " : L"") + peek::sizeText(size, russian());
    } else if (c.kind == Kind::Document) {
        auto text = documentText(path);
        if (!text.empty()) setPlainLines(c, text);
        else if (!shellPicture(path, c)) {
            c.failed = true;
            c.note = either(L"No text could be read from this document.", L"Из этого документа не удалось прочитать текст.");
        }
        extra = peek::sizeText(size, russian());
    } else if (c.kind == Kind::Archive) {
        std::wstring note;
        if (listArchive(path, c, note)) {
            extra = c.meta;
            c.meta.clear();
        } else {
            if (!shellPicture(path, c)) {
                c.failed = true;
                c.note = note.empty() ? either(L"The contents of this archive can't be listed.", L"Состав этого архива показать нельзя.") : note;
            } else if (!note.empty())
                c.note = note;
            extra = peek::sizeText(size, russian());
        }
    } else if (c.kind == Kind::Other) {
        // A picture only when the shell has a real one; else the bytes (an executable or a shortcut gets its icon).
        auto e = peek::extension(path);
        bool icon = peek::oneOf(e, {L".exe", L".dll", L".msi", L".lnk", L".url", L".sys", L".scr", L".cur", L".ani"});
        if (!(icon ? shellPicture(path, c) : shellPicture(path, c, true))) hexFallback(path, c, size);
        extra = peek::sizeText(size, russian());
    } else if (c.kind == Kind::Media) {
        shellPicture(path, c, true); // the cover or a frame, as a poster until the player has its own; none (not the generic icon) is no failure
        extra = peek::sizeText(size, russian());
    } else {
        if (!shellPicture(path, c)) {
            c.failed = true;
            c.note = either(L"There is no preview for this file.", L"Для этого файла нет предпросмотра.");
        }
        extra = peek::sizeText(size, russian());
    }
    c.meta = type + (extra.empty() ? L"" : L" · " + extra) + (when.empty() ? L"" : L" · " + when);
    return c;
}
static UINT32 pdfPage = 0;
static void requestLoad(const std::wstring& path) {
    auto& state = loadState();
    unsigned long long mine;
    {
        std::lock_guard<std::mutex> guard(state.lock);
        mine = ++state.generation;
        state.haveReady = false;
    }
    pendingPath = path;
    UINT32 page = pdfPage;
    std::thread([path, mine, page] {
        auto& state = loadState();
        auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        auto result = load(path, page);
        if (SUCCEEDED(com)) CoUninitialize();
        if (state.stopping) return;
        {
            std::lock_guard<std::mutex> guard(state.lock);
            if (mine != state.generation) return; // another file was asked for meanwhile
            state.ready = std::move(result);
            state.haveReady = true;
        }
        if (!state.stopping && IsWindow(window)) PostMessageW(window, WM_LOADED, 0, 0);
    }).detach();
}
static void listNeighbours(const std::wstring& path) {
    auto dir = peek::parent(path);
    neighbours.clear();
    neighbourIndex = -1;
    if (dir.empty()) return;
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileExW((dir + L"*").c_str(), FindExInfoBasic, &f, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!wcscmp(f.cFileName, L".") || !wcscmp(f.cFileName, L"..")) continue;
        if (f.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
        neighbours.push_back({f.cFileName, (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0});
    } while (neighbours.size() < 5000 && FindNextFileW(h, &f));
    FindClose(h);
    peek::sortNeighbours(neighbours);
    neighbourIndex = peek::indexOf(neighbours, peek::leaf(path));
}
static bool isAudioPath(const std::wstring& p) {
    return peek::oneOf(peek::extension(p), {L".mp3", L".flac", L".wav", L".ogg", L".m4a", L".aac", L".wma", L".opus"});
}
static bool audioFile() { return isAudioPath(currentPath); }
static void show(const std::wstring& path) {
    player.close();
    mediaPending = mediaFailed = false;
    currentPath = path;
    rotationAngle = 0;
    if (peek::classify(path, false) == Kind::Media && !audioFile()) {
        rotationAngle = detectVideoRotation(path);
    }
    followInFileManager(path);
    if (window) SetWindowTextW(window, (std::wstring(L"NotNow Shell — ") + peek::leaf(path)).c_str());
    listNeighbours(path);
    scrollLine = scrollRow = 0;
    pdfPage = 0;
    zoom = 1.0;
    panX = panY = 0.f;
    requestLoad(path);
    wake();
}
static void step(int direction) {
    if (neighbourIndex < 0 || neighbours.size() < 2) return;
    int next = peek::stepped(neighbourIndex, direction, (int)neighbours.size());
    if (next < 0) return;
    show(peek::parent(currentPath) + neighbours[next].name);
}