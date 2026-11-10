#pragma once
#include "common.hpp"
#include <wincodec.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace filepreview {
enum class Kind { None, Loading, Text, Image, Unsupported, Unavailable };
struct Result {
    Kind kind = Kind::None;
    std::wstring text;
    std::vector<BYTE> pixels;
    UINT width = 0, height = 0;
    bool truncated = false;
};
inline std::wstring extension(const std::wstring& path) {
    auto offset = path.find_last_of(L'.');
    auto result = offset == std::wstring::npos ? L"" : path.substr(offset);
    if (!result.empty()) CharLowerBuffW(result.data(), (DWORD)result.size());
    return result;
}
inline bool textType(const std::wstring& path) {
    auto suffix = extension(path);
    for (auto type : {L".txt", L".md", L".ini", L".json", L".log", L".csv", L".xml", L".yaml", L".yml",
                      L".cpp", L".hpp", L".h", L".c", L".ps1", L".css", L".js", L".ts", L".html"})
        if (suffix == type) return true;
    return false;
}
inline bool imageType(const std::wstring& path) {
    auto suffix = extension(path);
    for (auto type : {L".png", L".jpg", L".jpeg", L".jfif", L".bmp", L".gif", L".tif", L".tiff", L".ico", L".webp", L".heic", L".heif", L".avif",
                      L".dng", L".raw", L".cr2", L".cr3", L".nef", L".arw", L".orf", L".rw2", L".pef", L".raf"})
        if (suffix == type) return true;
    return false;
}
inline Result decodeText(const std::vector<BYTE>& bytes, bool truncated) {
    Result result;
    result.kind = Kind::Text;
    result.truncated = truncated;
    if (bytes.empty()) return result;
    size_t offset = 0;
    if (bytes.size() >= 2 && ((bytes[0] == 255 && bytes[1] == 254) || (bytes[0] == 254 && bytes[1] == 255))) {
        bool bigEndian = bytes[0] == 254;
        for (offset = 2; offset + 1 < bytes.size(); offset += 2)
            result.text.push_back((wchar_t)(bigEndian ? (bytes[offset] << 8) | bytes[offset + 1]
                                                    : bytes[offset] | (bytes[offset + 1] << 8)));
        if (offset != bytes.size() && !truncated) result.kind = Kind::Unavailable;
        if (truncated && !result.text.empty() && result.text.back() >= 0xD800 && result.text.back() <= 0xDBFF)
            result.text.pop_back();
    } else {
        if (bytes.size() >= 3 && bytes[0] == 239 && bytes[1] == 187 && bytes[2] == 191) offset = 3;
        int length = (int)(bytes.size() - offset);
        auto data = (const char*)bytes.data() + offset;
        if (truncated) {
            while (length && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, data, length, nullptr, 0) == 0 &&
                   (size_t)length + 4 > bytes.size() - offset) --length;
        }
        int count = length ? MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, data, length, nullptr, 0) : 0;
        if (length && !count) { result.kind = Kind::Unavailable; return result; }
        result.text.resize(count);
        if (count) MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, data, length, result.text.data(), count);
    }
    for (auto character : result.text)
        if (character == 0 || (character < 32 && character != L'\n' && character != L'\r' && character != L'\t')) {
            result.kind = Kind::Unsupported;
            result.text.clear();
            break;
        }
    return result;
}
inline Result decodeImage(std::vector<BYTE>& bytes, HANDLE cancel = nullptr) {
    Result result;
    result.kind = Kind::Unavailable;
    IWICImagingFactory* factory = nullptr;
    IWICStream* stream = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    IWICFormatConverter* converter = nullptr;
    HRESULT code = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (SUCCEEDED(code)) code = factory->CreateStream(&stream);
    if (SUCCEEDED(code)) code = stream->InitializeFromMemory(bytes.data(), (DWORD)bytes.size());
    if (SUCCEEDED(code)) code = factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder);
    if (SUCCEEDED(code)) code = decoder->GetFrame(0, &frame);
    UINT width = 0, height = 0;
    if (SUCCEEDED(code)) code = frame->GetSize(&width, &height);
    if (SUCCEEDED(code) && (!width || !height || width > 32768 || height > 32768 || (uint64_t)width * height > 64000000))
        code = E_INVALIDARG;
    if (SUCCEEDED(code)) {
        double scale = std::min(1., 1024. / std::max(width, height));
        result.width = std::max(1U, (UINT)(width * scale));
        result.height = std::max(1U, (UINT)(height * scale));
        code = factory->CreateBitmapScaler(&scaler);
    }
    if (SUCCEEDED(code)) code = scaler->Initialize(frame, result.width, result.height, WICBitmapInterpolationModeFant);
    if (SUCCEEDED(code)) code = factory->CreateFormatConverter(&converter);
    if (SUCCEEDED(code)) code = converter->Initialize(scaler, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                                     nullptr, 0, WICBitmapPaletteTypeCustom);
    if (SUCCEEDED(code)) {
        result.pixels.resize((size_t)result.width * result.height * 4);
        // The WIC pipeline is lazy: the real decoding happens here, so it runs in bands and can be cancelled between them.
        const UINT band = 32;
        for (UINT row = 0; row < result.height && SUCCEEDED(code); row += band) {
            if (cancel && WaitForSingleObject(cancel, 0) == WAIT_OBJECT_0) {
                code = E_ABORT;
                break;
            }
            WICRect area{0, (INT)row, (INT)result.width, (INT)std::min(band, result.height - row)};
            code = converter->CopyPixels(&area, result.width * 4, (UINT)(area.Height * result.width * 4),
                                         result.pixels.data() + (size_t)row * result.width * 4);
        }
    }
    if (SUCCEEDED(code)) result.kind = Kind::Image;
    else result.pixels.clear();
    if (converter) converter->Release();
    if (scaler) scaler->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (stream) stream->Release();
    if (factory) factory->Release();
    return result;
}
// The picture the shell keeps for any other file (a video frame, a PDF page, an Office document, album art): only a real thumbnail,
// never the generic icon.
inline Result decodeShellThumbnail(const std::wstring& path) {
    Result result;
    result.kind = Kind::Unsupported;
    IShellItemImageFactory* factory = nullptr;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&factory)))) return result;
    HBITMAP bitmap = nullptr;
    HRESULT hr = factory->GetImage(SIZE{640, 640}, SIIGBF_BIGGERSIZEOK | SIIGBF_THUMBNAILONLY, &bitmap);
    factory->Release();
    if (FAILED(hr) || !bitmap) return result;
    BITMAP info{};
    if (GetObjectW(bitmap, sizeof(info), &info) && info.bmWidth > 0 && info.bmHeight > 0 && info.bmWidth <= 4096 && info.bmHeight <= 4096) {
        BITMAPINFO bi{};
        bi.bmiHeader = {sizeof(BITMAPINFOHEADER), info.bmWidth, -info.bmHeight, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
        result.pixels.resize((size_t)info.bmWidth * info.bmHeight * 4);
        HDC dc = GetDC(nullptr);
        bool ok = GetDIBits(dc, bitmap, 0, info.bmHeight, result.pixels.data(), &bi, DIB_RGB_COLORS) == info.bmHeight;
        ReleaseDC(nullptr, dc);
        if (ok) {
            auto* p = (uint32_t*)result.pixels.data();
            size_t count = (size_t)info.bmWidth * info.bmHeight;
            bool alpha = false;
            for (size_t i = 0; i < count && !alpha; ++i) alpha = (p[i] >> 24) != 0;
            if (!alpha)
                for (size_t i = 0; i < count; ++i) p[i] |= 0xFF000000u;
            result.width = (UINT)info.bmWidth;
            result.height = (UINT)info.bmHeight;
            result.kind = Kind::Image;
        } else
            result.pixels.clear();
    }
    DeleteObject(bitmap);
    return result;
}
class Worker {
    std::mutex mutex;
    std::condition_variable changed;
    std::thread thread;
    std::wstring pendingPath;
    uint64_t generation = 0;
    bool pending = false, stopping = false;
    HWND owner = nullptr;
    UINT message = 0;
    HANDLE cancel = nullptr;
    Result ready;
    Result read(const std::wstring& path) {
        bool plain = textType(path) || imageType(path);
        Result gone;
        gone.kind = plain ? Kind::Unavailable : Kind::Unsupported;
        if (path.rfind(L"\\\\", 0) == 0) return gone;
        if (path.size() < 3 || GetDriveTypeW(path.substr(0, 3).c_str()) == DRIVE_REMOTE) return gone;
        auto attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || attributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE |
                                                                   FILE_ATTRIBUTE_DIRECTORY)) return gone;
        if (!plain) return decodeShellThumbnail(path); // videos, PDF, Office, covers: the picture the shell has, when it has one
        auto file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                 OPEN_EXISTING, FILE_FLAG_OVERLAPPED | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (file == INVALID_HANDLE_VALUE) return {Kind::Unavailable};
        LARGE_INTEGER length{};
        BY_HANDLE_FILE_INFORMATION info{};
        bool text = textType(path);
        DWORD limit = text ? 32768 : 16 * 1024 * 1024;
        bool valid = GetFileSizeEx(file, &length) && GetFileInformationByHandle(file, &info) &&
                     !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_DIRECTORY)) &&
                     length.QuadPart >= 0 && (text || length.QuadPart <= limit);
        std::vector<BYTE> bytes;
        if (valid) bytes.resize((size_t)std::min<LONGLONG>(length.QuadPart, limit));
        OVERLAPPED operation{};
        operation.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        DWORD count = 0;
        if (valid && !bytes.empty() && operation.hEvent) {
            valid = ReadFile(file, bytes.data(), (DWORD)bytes.size(), &count, &operation) != FALSE;
            if (!valid && GetLastError() == ERROR_IO_PENDING) {
                HANDLE events[] = {cancel, operation.hEvent};
                valid = WaitForMultipleObjects(2, events, FALSE, 2000) == WAIT_OBJECT_0 + 1 &&
                        GetOverlappedResult(file, &operation, &count, FALSE);
                if (!valid) { CancelIoEx(file, &operation); GetOverlappedResult(file, &operation, &count, TRUE); }
            }
            if (valid) bytes.resize(count);
        } else if (valid && !bytes.empty()) valid = false;
        if (operation.hEvent) CloseHandle(operation.hEvent);
        CloseHandle(file);
        if (!valid || WaitForSingleObject(cancel, 0) == WAIT_OBJECT_0) return {Kind::Unavailable};
        return text ? decodeText(bytes, length.QuadPart > limit) : decodeImage(bytes, cancel);
    }
    void run() {
        HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        for (;;) {
            std::unique_lock<std::mutex> lock(mutex);
            changed.wait(lock, [&] { return stopping || pending; });
            if (stopping) break;
            auto path = std::move(pendingPath);
            auto version = generation;
            pending = false;
            ResetEvent(cancel);
            lock.unlock();
            auto result = read(path);
            lock.lock();
            if (!stopping && version == generation) {
                ready = std::move(result);
                PostMessageW(owner, message, 0, 0);
            }
        }
        if (SUCCEEDED(initialized)) CoUninitialize();
    }
  public:
    ~Worker() { stop(); }
    bool start(HWND window, UINT notification) {
        owner = window; message = notification;
        cancel = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!cancel) return false;
        try { thread = std::thread([this] { run(); }); }
        catch (...) { CloseHandle(cancel); cancel = nullptr; return false; }
        return true;
    }
    void request(const std::wstring& path) {
        std::lock_guard<std::mutex> lock(mutex);
        ++generation;
        ready = {};
        pendingPath = path;
        pending = !path.empty() && thread.joinable();
        if (cancel) SetEvent(cancel);
        changed.notify_one();
    }
    Result take() {
        std::lock_guard<std::mutex> lock(mutex);
        auto result = std::move(ready);
        ready = {};
        return result;
    }
    void stop() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            stopping = true;
            if (cancel) SetEvent(cancel);
            changed.notify_one();
        }
        if (thread.joinable()) thread.join();
        if (cancel) { CloseHandle(cancel); cancel = nullptr; }
    }
};
}
