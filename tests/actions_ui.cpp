// ShellarchyActions.exe on a private desktop, fed through the real inherited-pipe launcher (src/actions_launch.hpp):
//  * --convert jpeg over a folder with a transparent PNG, a Cyrillic name, a damaged PNG and a name that is already taken: results exist and
//    decode, transparency is white, the taken name becomes "(2)", the damaged file fails without stopping the others, the originals are
//    byte-identical, no ".~shellarchy-*.tmp" is left, the window reports "Done: N converted, M failed", Esc ends the process;
//  * a JPEG with EXIF Orientation 6 converted to PNG comes out turned (pixels, not the tag);
//  * the window without --convert lists actions for pictures and none for a text file;
//  * Cancel (the window's WM_COMMAND, as the button sends it) in the middle of many large files: the run stops, no temp file remains.
//   actions-tests.exe <ShellarchyActions.exe>
#include "suite_lock.hpp"
#include "../src/common.hpp"
#include "../src/actions_launch.hpp"
#include "../src/actions_media.hpp"
#include <cmath>
#include <wincodec.h>
#include <functional>
#include <iostream>
#include <algorithm>
#include <map>
static int count = 0;
static void check(bool ok, const char* name) {
    ++count;
    std::cout << (ok ? "PASS " : "FAIL ") << name << std::endl;
    if (!ok) ExitProcess(1);
}
static std::wstring exe, deskName, configFile;
// A small H.264 + AAC test video written with Media Foundation itself (so the test needs no video file of its own): a moving gradient and a tone.
static bool makeVideo(const std::wstring& path, int seconds) {
    using namespace actionsmedia;
    Session session;
    if (!session.ok) return false;
    auto& a = api();
    const UINT32 w = 320, h = 240, fps = 15, rate = 44100;
    const GUID kStride = {0x644b4e48, 0x1e02, 0x4516, {0xb0, 0xeb, 0xc0, 0x1c, 0xa9, 0xd4, 0x9a, 0xc6}};
    Ptr<IMFSinkWriter> writer;
    if (FAILED(a.openWriter(path.c_str(), nullptr, nullptr, &writer))) return false;
    Ptr<IMFMediaType> vOut, vIn, aOut, aIn;
    a.mediaType(&vOut);
    vOut->SetGUID(kMajor, kVideo), vOut->SetGUID(kSub, kH264), vOut->SetUINT32(kBitrate, 800000), vOut->SetUINT32(kInterlace, 2), vOut->SetUINT64(kFrameSize, pack(w, h)), vOut->SetUINT64(kFrameRate, pack(fps, 1)), vOut->SetUINT64(kAspect, pack(1, 1));
    a.mediaType(&vIn);
    vIn->SetGUID(kMajor, kVideo), vIn->SetGUID(kSub, kRgb32), vIn->SetUINT32(kInterlace, 2), vIn->SetUINT64(kFrameSize, pack(w, h)), vIn->SetUINT64(kFrameRate, pack(fps, 1)), vIn->SetUINT64(kAspect, pack(1, 1)), vIn->SetUINT32(kStride, w * 4);
    a.mediaType(&aOut);
    aOut->SetGUID(kMajor, kAudio), aOut->SetGUID(kSub, kAac), aOut->SetUINT32(kBits, 16), aOut->SetUINT32(kRate, rate), aOut->SetUINT32(kChannels, 1), aOut->SetUINT32(kBytesPerSecond, 12000);
    a.mediaType(&aIn);
    aIn->SetGUID(kMajor, kAudio), aIn->SetGUID(kSub, kPcm), aIn->SetUINT32(kBits, 16), aIn->SetUINT32(kRate, rate), aIn->SetUINT32(kChannels, 1), aIn->SetUINT32(kBlockAlign, 2), aIn->SetUINT32(kBytesPerSecond, rate * 2);
    DWORD vs = 0, as = 0;
    if (FAILED(writer->AddStream(vOut, &vs)) || FAILED(writer->SetInputMediaType(vs, vIn, nullptr)) || FAILED(writer->AddStream(aOut, &as)) || FAILED(writer->SetInputMediaType(as, aIn, nullptr)) || FAILED(writer->BeginWriting())) return false;
    auto put = [&](DWORD stream, const std::vector<BYTE>& bytes, LONGLONG at, LONGLONG length) {
        Ptr<IMFSample> sample;
        Ptr<IMFMediaBuffer> buffer;
        BYTE* data = nullptr;
        if (FAILED(a.sample(&sample)) || FAILED(a.buffer((DWORD)bytes.size(), &buffer)) || FAILED(buffer->Lock(&data, nullptr, nullptr))) return false;
        memcpy(data, bytes.data(), bytes.size());
        buffer->Unlock();
        buffer->SetCurrentLength((DWORD)bytes.size());
        sample->AddBuffer(buffer);
        sample->SetSampleTime(at);
        sample->SetSampleDuration(length);
        return SUCCEEDED(writer->WriteSample(stream, sample));
    };
    const int frames = seconds * fps, perFrame = rate / fps;
    for (int f = 0; f < frames; ++f) {
        std::vector<BYTE> picture((size_t)w * h * 4);
        for (UINT32 y = 0; y < h; ++y)
            for (UINT32 x = 0; x < w; ++x) {
                BYTE* p = &picture[((size_t)y * w + x) * 4];
                p[0] = (BYTE)(x + f * 6), p[1] = (BYTE)(y * 255 / h), p[2] = (BYTE)(f * 255 / frames), p[3] = 255;
            }
        std::vector<BYTE> tone((size_t)perFrame * 2);
        for (int i = 0; i < perFrame; ++i) {
            short s = (short)(9000 * sin(2 * 3.14159265 * 440 * (f * perFrame + i) / rate));
            memcpy(&tone[(size_t)i * 2], &s, 2);
        }
        LONGLONG at = (LONGLONG)f * 10000000 / fps;
        if (!put(vs, picture, at, 10000000 / fps) || !put(as, tone, at, (LONGLONG)perFrame * 10000000 / rate)) return false;
    }
    return SUCCEEDED(writer->Finalize());
}
static void pump() {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
}
static bool until(const std::function<bool()>& condition, int ms = 20000) {
    for (ULONGLONG end = GetTickCount64() + ms; GetTickCount64() < end;) {
        pump();
        if (condition()) return true;
        Sleep(30);
    }
    return condition();
}
static HWND actionsWindow() { return FindWindowW(L"Shellarchy.Actions", nullptr); }
static std::wstring title() {
    wchar_t text[512]{};
    if (auto w = actionsWindow()) GetWindowTextW(w, text, 512);
    return text;
}
static bool titled(const wchar_t* part) { return title().find(part) != std::wstring::npos; }
static PROCESS_INFORMATION start(const std::wstring& extra, const std::vector<std::wstring>& files) {
    PROCESS_INFORMATION pi{};
    bool ok = actionslaunch::launch(exe, L"--config \"" + configFile + L"\" " + extra, files, &pi, deskName.data());
    check(ok, "the launcher starts the tool with the pipe");
    return pi;
}
static bool exitedClean(PROCESS_INFORMATION& pi, int ms = 15000) {
    bool ended = WaitForSingleObject(pi.hProcess, ms) == WAIT_OBJECT_0;
    DWORD code = 99;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return ended && code == 0;
}
static void escape() { PostMessageW(actionsWindow(), WM_KEYDOWN, VK_ESCAPE, 0); }
// ---- files -----------------------------------------------------------------------------------------------------------------------
static std::string readAll(const std::wstring& path) {
    std::string data;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return data;
    char buffer[1 << 16];
    DWORD got = 0;
    while (ReadFile(f, buffer, sizeof(buffer), &got, nullptr) && got) data.append(buffer, got);
    CloseHandle(f);
    return data;
}
static void writeBytes(const std::wstring& path, const std::string& data) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD put = 0;
    WriteFile(f, data.data(), (DWORD)data.size(), &put, nullptr);
    CloseHandle(f);
}
static bool present(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }
static int countMatching(const std::wstring& pattern) {
    WIN32_FIND_DATAW data;
    int n = 0;
    HANDLE h = FindFirstFileW(pattern.c_str(), &data);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do ++n;
    while (FindNextFileW(h, &data));
    FindClose(h);
    return n;
}
static void removeAll(const std::wstring& folder) {
    WIN32_FIND_DATAW data;
    HANDLE h = FindFirstFileW((folder + L"\\*").c_str(), &data);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(data.cFileName, L".") && wcscmp(data.cFileName, L"..")) {
                SetFileAttributesW((folder + L"\\" + data.cFileName).c_str(), FILE_ATTRIBUTE_NORMAL);
                DeleteFileW((folder + L"\\" + data.cFileName).c_str());
            }
        } while (FindNextFileW(h, &data));
        FindClose(h);
    }
    RemoveDirectoryW(folder.c_str());
}
struct Image {
    UINT w = 0, h = 0;
    std::vector<uint32_t> px; // B G R A, straight alpha
    uint32_t at(UINT x, UINT y) const { return px[(size_t)y * w + x]; }
};
static bool decode(const std::wstring& path, Image& out) {
    IWICImagingFactory* f = nullptr;
    IWICBitmapDecoder* d = nullptr;
    IWICBitmapFrameDecode* fr = nullptr;
    IWICFormatConverter* c = nullptr;
    bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) &&
              SUCCEEDED(f->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &d)) && SUCCEEDED(d->GetFrame(0, &fr)) &&
              SUCCEEDED(f->CreateFormatConverter(&c)) && SUCCEEDED(c->Initialize(fr, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) && SUCCEEDED(c->GetSize(&out.w, &out.h));
    if (ok) {
        out.px.resize((size_t)out.w * out.h);
        ok = SUCCEEDED(c->CopyPixels(nullptr, out.w * 4, (UINT)out.px.size() * 4, (BYTE*)out.px.data()));
    }
    if (c) c->Release();
    if (fr) fr->Release();
    if (d) d->Release();
    if (f) f->Release();
    return ok;
}
// Writes a picture; JPEG is stored as 24 bit, `orientation` 0 = no EXIF tag.
static bool encode(const std::wstring& path, const GUID& container, const Image& image, int orientation = 0) {
    IWICImagingFactory* f = nullptr;
    IWICStream* s = nullptr;
    IWICBitmapEncoder* e = nullptr;
    IWICBitmapFrameEncode* fr = nullptr;
    IPropertyBag2* bag = nullptr;
    bool jpeg = IsEqualGUID(container, GUID_ContainerFormatJpeg);
    bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) && SUCCEEDED(f->CreateStream(&s)) &&
              SUCCEEDED(s->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) && SUCCEEDED(f->CreateEncoder(container, nullptr, &e)) && SUCCEEDED(e->Initialize(s, WICBitmapEncoderNoCache)) &&
              SUCCEEDED(e->CreateNewFrame(&fr, &bag)) && SUCCEEDED(fr->Initialize(bag)) && SUCCEEDED(fr->SetSize(image.w, image.h));
    WICPixelFormatGUID format = jpeg ? GUID_WICPixelFormat24bppBGR : GUID_WICPixelFormat32bppBGRA;
    ok = ok && SUCCEEDED(fr->SetPixelFormat(&format));
    if (ok && orientation) {
        IWICMetadataQueryWriter* writer = nullptr;
        PROPVARIANT v;
        PropVariantInit(&v);
        v.vt = VT_UI2;
        v.uiVal = (USHORT)orientation;
        ok = SUCCEEDED(fr->GetMetadataQueryWriter(&writer)) && SUCCEEDED(writer->SetMetadataByName(L"/app1/ifd/{ushort=274}", &v));
        if (writer) writer->Release();
    }
    if (ok) {
        if (jpeg) {
            std::vector<uint8_t> rgb((size_t)image.w * image.h * 3);
            for (size_t i = 0; i < image.px.size(); ++i) {
                rgb[i * 3] = (uint8_t)(image.px[i]);
                rgb[i * 3 + 1] = (uint8_t)(image.px[i] >> 8);
                rgb[i * 3 + 2] = (uint8_t)(image.px[i] >> 16);
            }
            ok = SUCCEEDED(fr->WritePixels(image.h, image.w * 3, (UINT)rgb.size(), rgb.data()));
        } else
            ok = SUCCEEDED(fr->WritePixels(image.h, image.w * 4, (UINT)image.px.size() * 4, (BYTE*)image.px.data()));
    }
    ok = ok && SUCCEEDED(fr->Commit()) && SUCCEEDED(e->Commit());
    if (bag) bag->Release();
    if (fr) fr->Release();
    if (e) e->Release();
    if (s) s->Release();
    if (f) f->Release();
    return ok;
}
static Image solid(UINT w, UINT h, uint32_t bgra) {
    Image i;
    i.w = w;
    i.h = h;
    i.px.assign((size_t)w * h, bgra);
    return i;
}
// A picture with printed text (GDI, black on white), for the OCR test.
static Image textPicture(const wchar_t* line1, const wchar_t* line2) {
    Image img;
    img.w = 900;
    img.h = 260;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = (LONG)img.w;
    info.bmiHeader.biHeight = -(LONG)img.h;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(dc, bitmap);
    RECT all{0, 0, (LONG)img.w, (LONG)img.h};
    FillRect(dc, &all, (HBRUSH)GetStockObject(WHITE_BRUSH));
    HFONT font = CreateFontW(72, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Arial");
    HGDIOBJ oldFont = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(0, 0, 0));
    TextOutW(dc, 30, 20, line1, (int)wcslen(line1));
    TextOutW(dc, 30, 140, line2, (int)wcslen(line2));
    GdiFlush();
    img.px.assign((uint32_t*)bits, (uint32_t*)bits + (size_t)img.w * img.h);
    for (auto& p : img.px) p |= 0xFF000000u;
    SelectObject(dc, oldFont);
    SelectObject(dc, old);
    DeleteObject(font);
    DeleteObject(bitmap);
    DeleteDC(dc);
    return img;
}
// A QR code (29x29 modules, "https://example.com/shellarchy", made with zxing's writer) drawn at 8 pixels per module with a 4-module quiet zone.
static Image qrPicture() {
    static const char* rows[29] = {
        "11111110001110011110001111111",
        "10000010100001101000001000001",
        "10111010111101010000001011101",
        "10111010110010001101101011101",
        "10111010000110011111101011101",
        "10000010001000010000101000001",
        "11111110101010101010101111111",
        "00000000100110111011000000000",
        "10000010110100001100111001110",
        "10011100011001001111010110110",
        "11101110101101111000110110000",
        "01001000101001000011100101000",
        "10101111110001011000101100001",
        "10010100100110001011001110011",
        "00110010111000000010101111100",
        "00101001000110010000001010101",
        "10011110110110001101000001100",
        "11000100100011100001101110111",
        "11101111011100010011001111001",
        "10101000100001000011110000000",
        "10010110101100110101111110111",
        "00000000101000100010100011000",
        "11111110001110000111101011100",
        "10000010010010111001100010001",
        "10111010010101101001111111000",
        "10111010011011100111100101110",
        "10111010010110111010011111110",
        "10000010000110001010010111101",
        "11111110100001101101011110100",
    };
    Image img;
    const UINT scale = 8, quiet = 4, modules = 29;
    img.w = img.h = (modules + 2 * quiet) * scale;
    img.px.assign((size_t)img.w * img.h, 0xFFFFFFFFu);
    for (UINT y = 0; y < modules; ++y)
        for (UINT x = 0; x < modules; ++x)
            if (rows[y][x] == '1')
                for (UINT dy = 0; dy < scale; ++dy)
                    for (UINT dx = 0; dx < scale; ++dx) img.px[(size_t)((y + quiet) * scale + dy) * img.w + (x + quiet) * scale + dx] = 0xFF000000u;
    return img;
}
static int channel(uint32_t p, int shift) { return (int)((p >> shift) & 255); }
int wmain(int argc, wchar_t** argv) {
    SuiteLock suite;
    if (argc < 2) return 2;
    exe = argv[1];
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    std::wstring id = std::to_wstring(GetCurrentProcessId());
    std::wstring root = std::wstring(temp) + L"actions-test-" + id, other = std::wstring(temp) + L"actions-cancel-" + id;
    CreateDirectoryW(root.c_str(), nullptr);
    CreateDirectoryW(other.c_str(), nullptr);
    configFile = std::wstring(temp) + L"actions-test-" + id + L".ini";
    WritePrivateProfileStringW(L"appearance", L"glass", L"0", configFile.c_str());
    WritePrivateProfileStringW(L"ui", L"language", L"en", configFile.c_str());
    deskName = L"Shellarchy.ActionsTest." + id;
    auto desk = CreateDesktopW(deskName.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    check(desk && SetThreadDesktop(desk), "private desktop");
    CoInitializeEx(nullptr, COINIT_MULTITHREADED); // after the desktop switch: an apartment window would pin the thread

    // ---- fixtures ----
    Image half = solid(16, 16, 0x00FF0000); // transparent (blue channel garbage is hidden by alpha 0)
    for (UINT y = 0; y < 16; ++y)
        for (UINT x = 8; x < 16; ++x) half.px[y * 16 + x] = 0xFF0000FF; // opaque blue (B=255)
    std::wstring alphaPng = root + L"\\alpha.png", cyrillic = root + L"\\тест картинка.png", broken = root + L"\\broken.png", clash = root + L"\\clash.png", clashJpg = root + L"\\clash.jpg";
    check(encode(alphaPng, GUID_ContainerFormatPng, half), "fixture: PNG with alpha");
    check(encode(cyrillic, GUID_ContainerFormatPng, solid(32, 32, 0xFF00C800)), "fixture: Cyrillic file name");
    writeBytes(broken, "this is not a PNG, only text pretending to be one");
    check(encode(clash, GUID_ContainerFormatPng, solid(8, 8, 0xFF0000FF)), "fixture: PNG whose JPEG name is taken");
    writeBytes(clashJpg, "an existing file that must survive");
    std::map<std::wstring, std::string> before;
    for (auto* p : {&alphaPng, &cyrillic, &broken, &clash, &clashJpg}) before[*p] = readAll(*p);

    // ---- convert to JPEG ----
    {
        auto pi = start(L"--convert jpeg", {alphaPng, cyrillic, broken, clash});
        check(until([] { return titled(L"Done:"); }), "the window reports the result");
        check(titled(L"3 converted, 1 failed"), "Done: 3 converted, 1 failed (the damaged file does not stop the others)");
        Image a, b, c;
        check(decode(root + L"\\alpha.jpg", a) && a.w == 16 && a.h == 16, "alpha.jpg exists and decodes");
        uint32_t left = a.at(2, 8), right = a.at(13, 8);
        check(channel(left, 0) > 235 && channel(left, 8) > 235 && channel(left, 16) > 235, "transparent pixels are white in the JPEG");
        check(channel(right, 0) > 200 && channel(right, 16) < 60, "opaque pixels keep their colour");
        check(decode(root + L"\\тест картинка.jpg", b) && b.w == 32 && b.h == 32 && channel(b.at(5, 5), 8) > 150 && channel(b.at(5, 5), 16) < 60, "the Cyrillic name converts");
        check(present(root + L"\\clash (2).jpg") && decode(root + L"\\clash (2).jpg", c) && c.w == 8, "a taken name gets (2)");
        check(readAll(clashJpg) == before[clashJpg], "the existing file with the taken name is unchanged");
        check(!present(root + L"\\broken.jpg") && !present(root + L"\\broken (2).jpg"), "the damaged file produced nothing");
        bool same = true;
        for (auto& [path, bytes] : before) same = same && readAll(path) == bytes;
        check(same, "originals are byte-identical");
        check(countMatching(root + L"\\.~shellarchy-*") == 0, "no temp file is left");
        check(!(GetFileAttributesW((root + L"\\alpha.jpg").c_str()) & FILE_ATTRIBUTE_HIDDEN), "the result is not hidden (Files and Explorer show it at once)");
        escape();
        check(exitedClean(pi), "Esc closes the window and the process ends");
    }
    // ---- WebP, 200 files in parallel ----
    {
        std::wstring many = root + L"\\many";
        CreateDirectoryW(many.c_str(), nullptr);
        std::wstring first = many + L"\\p000.png";
        check(encode(first, GUID_ContainerFormatPng, half), "fixture: a PNG with alpha for WebP");
        std::vector<std::wstring> files{first};
        for (int i = 1; i < 200; ++i) {
            wchar_t name[32];
            swprintf(name, 32, L"\\p%03d.png", i);
            CopyFileW(first.c_str(), (many + name).c_str(), FALSE);
            files.push_back(many + name);
        }
        auto pi = start(L"--convert webp", files);
        check(until([] { return titled(L"Done:"); }, 60000) && titled(L"200 converted, 0 failed"), "200 files convert to WebP");
        std::string head = readAll(many + L"\\p123.webp").substr(0, 16);
        check(countMatching(many + L"\\*.webp") == 200 && head.size() == 16 && head.compare(0, 4, "RIFF") == 0 && head.compare(8, 4, "WEBP") == 0, "every result is a WebP file");
        Image webp; // Windows decodes WebP only with the WebP Image Extension (preinstalled on Windows 11)
        if (decode(many + L"\\p000.webp", webp)) check(webp.w == 16 && channel(webp.at(2, 8), 24) < 20 && channel(webp.at(13, 8), 24) > 235 && channel(webp.at(13, 8), 0) > 200, "WebP keeps the transparency");
        else std::cout << "note: no WebP decoder in Windows, pixels not compared" << std::endl;
        SYSTEM_INFO info;
        GetSystemInfo(&info);
        auto peak = (int)(INT_PTR)GetPropW(actionsWindow(), L"Shellarchy.Actions.Peak");
        check(info.dwNumberOfProcessors < 4 ? peak >= 1 : peak >= 2 && peak <= 4, "several workers ran at once, never more than 4");
        check(countMatching(many + L"\\.~shellarchy-*") == 0, "no temp file is left");
        escape();
        check(exitedClean(pi), "the process ends");
        removeAll(many);
    }
    // ---- the memory budget: [actions] memoryMb=64 and 2000x2000 pictures (40 MB each by the estimate): one at a time ----
    {
        std::wstring budgetDir = root + L"\\budget";
        CreateDirectoryW(budgetDir.c_str(), nullptr);
        std::wstring first = budgetDir + L"\\b0.png";
        check(encode(first, GUID_ContainerFormatPng, solid(2000, 2000, 0xFF336699)), "fixture: 2000x2000 PNG");
        std::vector<std::wstring> files{first};
        for (int i = 1; i < 8; ++i) {
            std::wstring copy = budgetDir + L"\\b" + std::to_wstring(i) + L".png";
            CopyFileW(first.c_str(), copy.c_str(), FALSE);
            files.push_back(copy);
        }
        WritePrivateProfileStringW(L"actions", L"memoryMb", L"64", configFile.c_str());
        auto pi = start(L"--convert jpeg", files);
        check(until([] { return titled(L"Done:"); }, 60000) && titled(L"8 converted, 0 failed"), "budget: all files convert");
        check((INT_PTR)GetPropW(actionsWindow(), L"Shellarchy.Actions.Peak") == 1, "budget: only one picture at a time fits 64 MB");
        escape();
        check(exitedClean(pi), "the process ends");
        WritePrivateProfileStringW(L"actions", L"memoryMb", nullptr, configFile.c_str());
        removeAll(budgetDir);
    }
    // ---- a game in front pauses the run ([actions] gamePause=on by default) ----
    {
        std::wstring flag = root + L"\\game-flag", a = root + L"\\g1.png", b = root + L"\\g2.png";
        writeBytes(flag, "game");
        check(encode(a, GUID_ContainerFormatPng, solid(8, 8, 0xFF00FF00)) && encode(b, GUID_ContainerFormatPng, solid(8, 8, 0xFF0000FF)), "fixture: pictures for the game pause");
        SetEnvironmentVariableW(L"SHELLARCHY_FAKE_GAME", flag.c_str());
        auto pi = start(L"--convert jpeg", {a, b});
        SetEnvironmentVariableW(L"SHELLARCHY_FAKE_GAME", nullptr);
        check(until([] { return titled(L"paused"); }), "the window says it waits for the game");
        Sleep(1200);
        check(!present(root + L"\\g1.jpg") && !present(root + L"\\g2.jpg"), "nothing is converted while the game runs");
        DeleteFileW(flag.c_str());
        check(until([] { return titled(L"Done:"); }) && titled(L"2 converted, 0 failed") && present(root + L"\\g1.jpg"), "the run goes on when the game ends");
        escape();
        check(exitedClean(pi), "the process ends");
    }
    // ---- Compress with the "before / after" estimate ----
    {
        Image noisy = solid(600, 400, 0);
        for (size_t i = 0; i < noisy.px.size(); ++i) noisy.px[i] = 0xFF000000u | (uint32_t)((i * 2654435761u) >> 8 & 0xFFFFFF);
        std::wstring jpeg = root + L"\\photo.jpg";
        check(encode(jpeg, GUID_ContainerFormatJpeg, noisy), "fixture: JPEG for Compress");
        std::string original = readAll(jpeg);
        auto pi = start(L"--action compress", {jpeg});
        check(until([] { return titled(L"after"); }), "the estimate is shown before the start");
        check(title().find(L"Before ") != std::wstring::npos, "... as before → after");
        PostMessageW(actionsWindow(), WM_COMMAND, 200 + 2 /*IdPreset + Smallest*/, 0);
        PostMessageW(actionsWindow(), WM_COMMAND, 7 /*IdStart*/, 0);
        check(until([] { return titled(L"Done:"); }) && titled(L"1 compressed, 0 failed"), "Compress runs from its page");
        Image small;
        std::string result = readAll(root + L"\\photo-min.jpg");
        check(!result.empty() && result.size() < original.size() && decode(root + L"\\photo-min.jpg", small) && small.w == 600 && small.h == 400, "photo-min.jpg is smaller, same size in pixels");
        check(readAll(jpeg) == original && titled(L"saved"), "the original is untouched, the saving is reported");
        escape();
        check(exitedClean(pi), "the process ends");
        // the smallest JPEG compressed again at "High quality" would grow: it is left as it is
        std::wstring again = root + L"\\photo-min.jpg";
        auto pj = start(L"--action compress", {again});
        check(until([] { return titled(L"after"); }), "the estimate for an already small file");
        PostMessageW(actionsWindow(), WM_COMMAND, 200 /*IdPreset + High quality*/, 0);
        PostMessageW(actionsWindow(), WM_COMMAND, 7, 0);
        check(until([] { return titled(L"Done:"); }) && titled(L"0 compressed, 0 failed, 1 skipped") && !present(root + L"\\photo-min-min.jpg"), "a file that would grow is skipped");
        escape();
        check(exitedClean(pj), "the process ends");
    }
    // ---- Resize a 100-megapixel picture ----
    {
        std::wstring huge = root + L"\\huge.png";
        {
            Image big = solid(10000, 10000, 0xFF204080);
            for (UINT x = 5000; x < 10000; ++x) big.px[x] = 0xFFFFFFFF; // a white line on the top right half
            check(encode(huge, GUID_ContainerFormatPng, big), "fixture: 10000x10000 PNG");
        }
        auto pi = start(L"--action resize", {huge});
        check(until([] { return titled(L"after"); }, 60000), "resize: the estimate is shown");
        PostMessageW(actionsWindow(), WM_COMMAND, 200 /*1920 px*/, 0);
        PostMessageW(actionsWindow(), WM_COMMAND, 7, 0);
        check(until([] { return titled(L"Done:"); }, 90000) && titled(L"1 resized, 0 failed"), "the 100 Mp picture is resized");
        Image out;
        check(decode(root + L"\\huge-1920px.png", out) && out.w == 1920 && out.h == 1920 && channel(out.at(100, 100), 0) > 100 && channel(out.at(100, 100), 16) < 60, "huge-1920px.png is 1920x1920 with the right colour");
        escape();
        check(exitedClean(pi), "the process ends");
        DeleteFileW(huge.c_str());
    }
    // ---- --out: another target folder ----
    {
        std::wstring outDir = root + L"\\sub folder", a = root + L"\\outsrc.png", b = root + L"\\outclash.png", taken = outDir + L"\\outclash.jpg";
        CreateDirectoryW(outDir.c_str(), nullptr);
        check(encode(a, GUID_ContainerFormatPng, solid(8, 8, 0xFF00FF00)) && encode(b, GUID_ContainerFormatPng, solid(8, 8, 0xFF0000FF)), "fixture: pictures for --out");
        writeBytes(taken, "existing file in the target folder");
        std::string pngA = readAll(a), pngB = readAll(b);
        auto pi = start(L"--convert jpeg --out \"" + outDir + L"\"", {a, b});
        check(until([] { return titled(L"Done:"); }) && titled(L"2 converted, 0 failed"), "--out: both files convert");
        Image o1, o2;
        check(decode(outDir + L"\\outsrc.jpg", o1) && decode(outDir + L"\\outclash (2).jpg", o2), "outputs land in the chosen folder, a taken name gets (2)");
        check(!present(root + L"\\outsrc.jpg") && !present(root + L"\\outclash.jpg") && readAll(taken) == "existing file in the target folder", "nothing next to the originals, the existing file is unchanged");
        check(readAll(a) == pngA && readAll(b) == pngB && countMatching(outDir + L"\\.~shellarchy-*") == 0, "originals untouched, no temp file");
        escape();
        check(exitedClean(pi), "the process ends");
        for (auto* p : {&a, &b}) DeleteFileW(p->c_str());
        removeAll(outDir);
    }
    // ---- EXIF orientation ----
    {
        Image wide = solid(64, 32, 0xFFFF0000); // red left, blue right
        for (UINT y = 0; y < 32; ++y)
            for (UINT x = 32; x < 64; ++x) wide.px[y * 64 + x] = 0xFF0000FF;
        std::wstring rot = root + L"\\rot.jpg";
        check(encode(rot, GUID_ContainerFormatJpeg, wide, 6), "fixture: JPEG with EXIF orientation 6");
        auto pi = start(L"--convert png", {rot});
        check(until([] { return titled(L"Done:"); }) && titled(L"1 converted, 0 failed"), "the JPEG converts to PNG");
        Image out;
        check(decode(root + L"\\rot.png", out) && out.w == 32 && out.h == 64, "the orientation is applied: 64x32 becomes 32x64");
        check(channel(out.at(16, 8), 16) > 180 && channel(out.at(16, 8), 0) < 80 && channel(out.at(16, 56), 0) > 180 && channel(out.at(16, 56), 16) < 80, "rotated clockwise: red on top, blue at the bottom");
        escape();
        check(exitedClean(pi), "the process ends");
    }
    // ---- Combine into PDF: a JPEG, a PNG with alpha and a damaged file -> one PDF with 2 pages, the damaged one fails alone ----
    {
        std::wstring folder = root + L"\\pdf";
        CreateDirectoryW(folder.c_str(), nullptr);
        std::wstring first = folder + L"\\a first.jpg", second = folder + L"\\b.png", bad = folder + L"\\c.png";
        check(encode(first, GUID_ContainerFormatJpeg, solid(40, 20, 0xFF3070C0)) && encode(second, GUID_ContainerFormatPng, half), "fixtures for the PDF");
        writeBytes(bad, "not a picture");
        auto pi = start(L"--action pdf", {first, second, bad});
        check(until([] { return titled(L"Done:"); }) && titled(L"2 pages added, 1 failed"), "Combine into PDF: 2 pages, the damaged file fails alone");
        std::string pdf = readAll(folder + L"\\a first.pdf");
        check(pdf.compare(0, 5, "%PDF-") == 0 && pdf.find("/Count 2") != std::string::npos && pdf.find("/DCTDecode") != std::string::npos && pdf.find("/FlateDecode") != std::string::npos &&
                  pdf.size() > 6 && pdf.compare(pdf.size() - 6, 6, "%%EOF\n") == 0,
              "the PDF is named after the first picture and holds a JPEG page and a Flate page");
        check(countMatching(folder + L"\\.~shellarchy-*") == 0, "no temp file is left");
        escape();
        check(exitedClean(pi), "the process ends");
    }
    // ---- PDF tools: build two PDFs from pictures, then Merge, Extract pages, Split ----
    {
        std::wstring folder = root + L"\\pdftools";
        CreateDirectoryW(folder.c_str(), nullptr);
        std::vector<std::wstring> pics;
        for (int i = 0; i < 5; ++i) {
            pics.push_back(folder + L"\\p" + std::to_wstring(i) + L".png");
            check(encode(pics.back(), GUID_ContainerFormatPng, solid(30 + i, 20, 0xFF204080 + i * 20)), "fixture: picture for the PDF tools");
        }
        auto makePdf = [&](std::vector<std::wstring> files) {
            auto pi = start(L"--action pdf", files);
            bool ok = until([] { return titled(L"Done:"); });
            escape();
            exitedClean(pi);
            return ok;
        };
        check(makePdf({pics[0], pics[1], pics[2]}) && makePdf({pics[3], pics[4]}), "fixtures: a 3-page and a 2-page PDF");
        std::wstring three = folder + L"\\p0.pdf", two = folder + L"\\p3.pdf";
        auto pageCount = [](const std::string& pdf) {
            int n = 0;
            for (size_t at = 0; (at = pdf.find("/Type /Page", at)) != std::string::npos; at += 11)
                if (at + 11 >= pdf.size() || pdf[at + 11] != 's') ++n;
            return n;
        };
        check(pageCount(readAll(three)) == 3 && pageCount(readAll(two)) == 2, "the fixture PDFs hold the right page counts");
        std::string threeBefore = readAll(three), twoBefore = readAll(two);
        std::wstring damaged = folder + L"\\broken.pdf";
        writeBytes(damaged, "%PDF-1.4\nthis is not a PDF at all");
        {
            auto pi = start(L"--action pdf.merge", {three, two, damaged});
            check(until([] { return titled(L"Done:"); }) && titled(L"2 PDFs merged, 1 failed"), "Merge: the damaged PDF fails alone");
            check(pageCount(readAll(folder + L"\\p0-merged.pdf")) == 5, "the merged PDF has 3 + 2 pages");
            check(readAll(three) == threeBefore && readAll(two) == twoBefore, "the originals are untouched");
            escape();
            check(exitedClean(pi), "the process ends");
        }
        {
            WritePrivateProfileStringW(L"actions", L"pages", L"3, 1-2", configFile.c_str());
            auto pi = start(L"--action pdf.extract", {three, two});
            check(until([] { return titled(L"Write pages") || titled(L"Pages to keep"); }), "Extract opens its page list");
            PostMessageW(actionsWindow(), WM_COMMAND, 7 /*IdStart*/, 0);
            check(until([] { return titled(L"Done:"); }) && titled(L"1 extracted, 1 failed"), "Extract: the PDF with too few pages fails alone");
            check(pageCount(readAll(folder + L"\\p0-pages.pdf")) == 3 && !present(folder + L"\\p3-pages.pdf"), "pages 3, 1, 2: 3 pages in the result, no file for the short PDF");
            escape();
            check(exitedClean(pi), "the process ends");
        }
        {
            auto pi = start(L"--action pdf.split", {three});
            check(until([] { return titled(L"Done:"); }) && titled(L"1 split, 0 failed"), "Split runs");
            bool all = true;
            for (int p = 1; p <= 3; ++p) all = all && pageCount(readAll(folder + L"\\p0-pages\\p0-p" + std::to_wstring(p) + L".pdf")) == 1;
            check(all && countMatching(folder + L"\\p0-pages\\.~shellarchy-*") == 0, "Split: one page per file in the new folder, no temp left");
            escape();
            check(exitedClean(pi), "the process ends");
        }
    }
    // ---- ZIP: create, extract, and archives that must not be extracted ----
    {
        std::wstring zdir = root + L"\\zip";
        CreateDirectoryW(zdir.c_str(), nullptr);
        std::string noise;
        for (int i = 0; i < 300000; ++i) noise.push_back((char)((i * 7919 + (i >> 5)) & 255));
        std::wstring fa = zdir + L"\\a.txt", fb = zdir + L"\\b.bin", fc = zdir + L"\\" + L"ünï.txt";
        writeBytes(fa, "alpha");
        writeBytes(fb, noise);
        writeBytes(fc, std::string(100000, 'x'));
        {
            auto pi = start(L"--action zip", {fa, fb, fc});
            check(until([] { return titled(L"Done:"); }) && titled(L"3 files added, 0 failed"), "ZIP: three files are added");
            escape();
            check(exitedClean(pi), "the process ends");
        }
        std::wstring archive = zdir + L"\\zip.zip";
        check(present(archive) && countMatching(zdir + L"\\.~shellarchy-*") == 0, "ZIP: named after the folder, no temp left");
        std::string packed = readAll(archive);
        check(packed.size() > 1000 && packed.size() < noise.size() + 100000 && packed.compare(0, 2, "PK") == 0, "ZIP: the repeated data is packed");
        {
            auto pi = start(L"--action zip.extract", {archive});
            check(until([] { return titled(L"Done:"); }) && titled(L"1 extracted, 0 failed"), "Extract ZIP runs");
            escape();
            check(exitedClean(pi), "the process ends");
        }
        check(readAll(zdir + L"\\zip\\a.txt") == "alpha" && readAll(zdir + L"\\zip\\b.bin") == noise && readAll(zdir + L"\\zip\\" + L"ünï.txt") == std::string(100000, 'x'), "Extract ZIP: the files come back byte for byte");
        // a hand-made stored ZIP with one entry of the given name
        auto stored = [](const std::string& name, const std::string& data) {
            auto le = [](std::string& s, uint32_t v, int n) { for (int i = 0; i < n; ++i) s.push_back((char)(v >> (8 * i))); };
            uint32_t crc = 0xFFFFFFFFu;
            for (unsigned char c : data) { crc ^= c; for (int k = 0; k < 8; ++k) crc = crc >> 1 ^ (0xEDB88320u & (0u - (crc & 1))); }
            crc = ~crc;
            std::string z, cd;
            le(z, 0x04034b50, 4), le(z, 20, 2), le(z, 0, 2), le(z, 0, 2), le(z, 0, 2), le(z, 0x21, 2), le(z, crc, 4), le(z, (uint32_t)data.size(), 4), le(z, (uint32_t)data.size(), 4), le(z, (uint32_t)name.size(), 2), le(z, 0, 2);
            z += name + data;
            le(cd, 0x02014b50, 4), le(cd, 20, 2), le(cd, 20, 2), le(cd, 0, 2), le(cd, 0, 2), le(cd, 0, 2), le(cd, 0x21, 2), le(cd, crc, 4), le(cd, (uint32_t)data.size(), 4), le(cd, (uint32_t)data.size(), 4);
            le(cd, (uint32_t)name.size(), 2), le(cd, 0, 2), le(cd, 0, 2), le(cd, 0, 2), le(cd, 0, 2), le(cd, 0, 4), le(cd, 0, 4);
            cd += name;
            std::string end;
            le(end, 0x06054b50, 4), le(end, 0, 2), le(end, 0, 2), le(end, 1, 2), le(end, 1, 2), le(end, (uint32_t)cd.size(), 4), le(end, (uint32_t)z.size(), 4), le(end, 0, 2);
            return z + cd + end;
        };
        std::wstring evil = zdir + L"\\evil.zip", good = zdir + L"\\fine.zip", cut = zdir + L"\\cut.zip";
        writeBytes(evil, stored("../evil.txt", "boom"));
        writeBytes(good, stored("inner/hello.txt", "hi"));
        std::string whole = stored("x.txt", "data");
        writeBytes(cut, whole.substr(0, whole.size() - 10));
        {
            auto pi = start(L"--action zip.extract", {evil, good, cut});
            check(until([] { return titled(L"Done:"); }) && titled(L"1 extracted, 2 failed"), "Extract ZIP: the ZIP with ../ and the cut ZIP fail alone");
            escape();
            check(exitedClean(pi), "the process ends");
        }
        check(!present(root + L"\\evil.txt") && !present(zdir + L"\\evil.txt") && !present(zdir + L"\\evil"), "zip slip: nothing written outside, no folder left");
        check(!present(zdir + L"\\cut") && readAll(zdir + L"\\fine\\inner\\hello.txt") == "hi", "a damaged ZIP leaves no folder; a good one keeps its sub-folder");
    }
    // ---- Recognize text (Windows.Media.Ocr) ----
    {
        std::wstring odir = root + L"\\ocr";
        CreateDirectoryW(odir.c_str(), nullptr);
        std::wstring page = odir + L"\\page.png", blank = odir + L"\\blank.png";
        check(encode(page, GUID_ContainerFormatPng, textPicture(L"Hello World 2024", L"Simple printed text")) && encode(blank, GUID_ContainerFormatPng, solid(300, 100, 0xFFFFFFFF)), "fixtures: a picture with text and a blank one");
        auto pi = start(L"--action ocr", {page, blank});
        check(until([] { return titled(L"Done:"); }, 60000) && titled(L"1 recognised, 0 failed, 1 skipped"), "OCR: the text is recognised, the blank picture is skipped");
        escape();
        check(exitedClean(pi), "the process ends");
        auto text = readAll(odir + L"\\page.txt");
        std::string lower;
        for (char c : text) lower.push_back((char)tolower((unsigned char)c));
        check(text.compare(0, 3, "\xEF\xBB\xBF") == 0 && lower.find("hello") != std::string::npos && lower.find("world") != std::string::npos && lower.find("simple") != std::string::npos && !present(odir + L"\\blank.txt"),
              "page.txt holds the printed words (UTF-8 with BOM), the blank picture made no file");
    }
    // ---- Read QR code (zxing-cpp) ----
    {
        std::wstring qdir = root + L"\\qr";
        CreateDirectoryW(qdir.c_str(), nullptr);
        std::wstring code = qdir + L"\\code.png", none = qdir + L"\\none.png";
        check(encode(code, GUID_ContainerFormatPng, qrPicture()) && encode(none, GUID_ContainerFormatPng, solid(200, 200, 0xFFFFFFFF)), "fixtures: a QR code picture and a blank one");
        auto pi = start(L"--action qr", {code, none});
        check(until([] { return titled(L"Done:"); }, 60000) && titled(L"1 read, 0 failed, 1 skipped"), "QR: the code is read, the blank picture is skipped");
        escape();
        check(exitedClean(pi), "the process ends");
        check(readAll(qdir + L"\\code-qr.txt") == "\xEF\xBB\xBF" "https://example.com/shellarchy\r\n" && !present(qdir + L"\\none-qr.txt"), "code-qr.txt holds the text of the code, nothing is made for the blank picture");
    }
    // ---- Video: extract audio, convert to MP4, trim (Media Foundation) ----
    {
        std::wstring vdir = root + L"\\video";
        CreateDirectoryW(vdir.c_str(), nullptr);
        std::wstring clip = vdir + L"\\v.mp4", broken = vdir + L"\\bad.mp4";
        bool made = actionslaunch::mediaAvailable() && makeVideo(clip, 2);
        check(made && actionsmedia::durationMs(clip) > 1700 && actionsmedia::durationMs(clip) < 2500, "fixture: a 2 s H.264 + AAC video written with Media Foundation");
        writeBytes(broken, "this is not a video at all");
        auto within = [](long long got, long long want, long long slack) { return got > want - slack && got < want + slack; };
        {
            auto pi = start(L"--action video.audio", {clip, broken});
            check(until([] { return titled(L"Done:"); }, 60000) && titled(L"1 extracted, 1 failed"), "Extract audio: the broken file fails alone");
            escape();
            check(exitedClean(pi), "the process ends");
            check(present(vdir + L"\\v.m4a") && within(actionsmedia::durationMs(vdir + L"\\v.m4a"), 2000, 400) && countMatching(vdir + L"\\.~shellarchy-*") == 0, "the M4A has the length of the video, no temp left");
        }
        {
            auto pi = start(L"--action video.mp4", {clip});
            check(until([] { return titled(L"Done:"); }, 60000) && titled(L"1 converted, 0 failed"), "Convert to MP4 runs");
            escape();
            check(exitedClean(pi), "the process ends");
            check(present(vdir + L"\\v (2).mp4") && within(actionsmedia::durationMs(vdir + L"\\v (2).mp4"), 2000, 400), "the converted video has the same length, the taken name became (2)");
        }
        {
            WritePrivateProfileStringW(L"actions", L"trim", L"0:00.5-1.5", configFile.c_str());
            auto pi = start(L"--action video.trim", {clip});
            check(until([] { return titled(L"The part to keep"); }), "Trim opens its page with a valid range");
            PostMessageW(actionsWindow(), WM_COMMAND, 7 /*IdStart*/, 0);
            check(until([] { return titled(L"Done:"); }, 60000) && titled(L"1 trimmed, 0 failed"), "Trim runs");
            escape();
            check(exitedClean(pi), "the process ends");
            check(present(vdir + L"\\v-trim.mp4") && within(actionsmedia::durationMs(vdir + L"\\v-trim.mp4"), 1000, 350), "the trimmed video is about one second long");
        }
    }
    // ---- Sort into folders (moves files), with Undo ----
    {
        std::wstring odir = root + L"\\org";
        CreateDirectoryW(odir.c_str(), nullptr);
        const wchar_t* names[] = {L"a.png", L"b.jpg", L"c.pdf", L"d.txt", L"e.zzz"};
        std::vector<std::wstring> files;
        for (auto* n : names) {
            files.push_back(odir + L"\\" + n);
            writeBytes(files.back(), std::string("content of ") + std::string(n, n + wcslen(n)));
        }
        WritePrivateProfileStringW(L"actions", L"preset.organize", L"0", configFile.c_str());
        {
            auto pi = start(L"--action organize", files);
            check(until([] { return titled(L"5 files → folders: 3"); }), "Sort: the page previews the folders before anything moves");
            check(present(files[0]), "nothing has moved before Start");
            PostMessageW(actionsWindow(), WM_COMMAND, 7 /*IdStart*/, 0);
            check(until([] { return titled(L"Done:"); }) && titled(L"5 sorted, 0 failed"), "Sort: five files are sorted");
            check(!present(files[0]) && readAll(odir + L"\\Pictures\\a.png") == "content of a.png" && readAll(odir + L"\\Pictures\\b.jpg") == "content of b.jpg" && readAll(odir + L"\\Documents\\c.pdf") == "content of c.pdf" &&
                      readAll(odir + L"\\Documents\\d.txt") == "content of d.txt" && readAll(odir + L"\\Other\\e.zzz") == "content of e.zzz",
                  "the files are in the folders of their kind, content intact");
            PostMessageW(actionsWindow(), WM_COMMAND, 11 /*IdUndo*/, 0);
            check(until([] { return titled(L"5 files moved back"); }), "Undo reports the files moved back");
            bool back = true;
            for (const auto& f : files) back = back && present(f);
            check(back && readAll(files[3]) == "content of d.txt" && !present(odir + L"\\Pictures") && !present(odir + L"\\Documents") && !present(odir + L"\\Other"), "Undo puts every file back and removes the empty folders");
            escape();
            check(exitedClean(pi), "the process ends");
        }
        {
            // a taken name is never overwritten; a file already in its folder is skipped
            CreateDirectoryW((odir + L"\\Pictures").c_str(), nullptr);
            writeBytes(odir + L"\\Pictures\\a.png", "the other a");
            auto pi = start(L"--action organize", {files[0], files[1]});
            check(until([] { return titled(L"2 files → folders: 1"); }), "Sort: preview of the second run");
            PostMessageW(actionsWindow(), WM_COMMAND, 7, 0);
            check(until([] { return titled(L"Done:"); }) && titled(L"2 sorted, 0 failed"), "Sort into an existing folder");
            check(readAll(odir + L"\\Pictures\\a.png") == "the other a" && readAll(odir + L"\\Pictures\\a (2).png") == "content of a.png", "a taken name becomes (2), the other file is untouched");
            escape();
            check(exitedClean(pi), "the process ends");
            auto pj = start(L"--action organize", {odir + L"\\Pictures\\a.png", odir + L"\\Pictures\\b.jpg"});
            check(until([] { return titled(L"2 files → folders: 1"); }), "Sort: preview of the third run");
            PostMessageW(actionsWindow(), WM_COMMAND, 7, 0);
            check(until([] { return titled(L"Done:"); }) && titled(L"0 sorted, 0 failed, 2 skipped"), "files already in their folder are skipped");
            escape();
            check(exitedClean(pj), "the process ends");
        }
    }
    // ---- Remove photo metadata, File info ----
    {
        std::wstring mdir = root + L"\\meta";
        CreateDirectoryW(mdir.c_str(), nullptr);
        std::wstring jpg = mdir + L"\\p.jpg", png = mdir + L"\\q.png", turned = mdir + L"\\t.jpg", text = mdir + L"\\abc.txt";
        check(encode(jpg, GUID_ContainerFormatJpeg, solid(40, 30, 0xFF3060A0)) && encode(png, GUID_ContainerFormatPng, solid(40, 30, 0xFF60A030)) && encode(turned, GUID_ContainerFormatJpeg, solid(40, 30, 0xFF3060A0), 6), "fixtures: JPEG, PNG and a turned JPEG");
        // a comment after SOI in the JPEG, a text chunk after IHDR in the PNG: personal data that must go
        std::string j = readAll(jpg), q = readAll(png);
        j.insert(2, std::string("\xFF\xFE\x00\x10", 4) + "secret-comment");
        q.insert(33, std::string("\0\0\0\x0E", 4) + "tEXt" + "Comment secret" + std::string("\0\0\0\0", 4));
        writeBytes(jpg, j);
        writeBytes(png, q);
        writeBytes(text, "abc");
        {
            auto pi = start(L"--action clean", {jpg, png});
            check(until([] { return titled(L"Done:"); }) && titled(L"2 cleaned, 0 failed"), "Remove metadata: JPEG and PNG are cleaned");
            escape();
            check(exitedClean(pi), "the process ends");
        }
        auto cj = readAll(mdir + L"\\p-clean.jpg"), cq = readAll(mdir + L"\\q-clean.png");
        check(!cj.empty() && !cq.empty() && cj.find("secret") == std::string::npos && cq.find("secret") == std::string::npos && cj.size() < j.size() && cq.size() < q.size(), "the copies carry no personal data");
        check(readAll(jpg) == j && readAll(png) == q, "the originals are untouched");
        {
            auto pi = start(L"--action clean", {mdir + L"\\p-clean.jpg", turned});
            check(until([] { return titled(L"Done:"); }) && titled(L"0 cleaned, 0 failed, 2 skipped"), "a clean picture and a picture with only its orientation have nothing to remove");
            escape();
            check(exitedClean(pi), "the process ends");
        }
        {
            auto pi = start(L"--action inspect", {jpg, text});
            check(until([] { return titled(L"Done:"); }) && titled(L"2 checked, 0 failed"), "File info reads both files");
            escape();
            check(exitedClean(pi), "the process ends");
        }
    }
    // ---- 7z / TAR.GZ through the tar.exe of Windows ----
    if (GetFileAttributesW((std::wstring(_wgetenv(L"SystemRoot")) + L"\\System32\\tar.exe").c_str()) != INVALID_FILE_ATTRIBUTES) {
        std::wstring tdir = root + L"\\tar";
        CreateDirectoryW(tdir.c_str(), nullptr);
        std::string noise;
        for (int i = 0; i < 200000; ++i) noise.push_back((char)((i * 7919 + (i >> 5)) & 255));
        std::wstring fa = tdir + L"\\a.txt", fb = tdir + L"\\b.bin", fc = tdir + L"\\-dash @name.txt", fd = tdir + L"\\" + L"中.txt"; // not in the ANSI code page of a Western or Russian system: tar.exe cannot take it
        writeBytes(fa, "alpha");
        writeBytes(fb, noise);
        writeBytes(fc, "dash");
        writeBytes(fd, "cjk");
        auto packWith = [&](const wchar_t* action) {
            auto pi = start(std::wstring(L"--action ") + action, {fa, fb, fc, fd});
            bool ok = until([] { return titled(L"Done:"); }) && titled(L"3 files added, 1 failed");
            escape();
            return ok && exitedClean(pi);
        };
        check(packWith(L"pack.7z"), "7z: three files are added, the CJK name fails alone");
        check(packWith(L"pack.targz"), "TAR.GZ: three files are added");
        check(present(tdir + L"\\tar.7z") && present(tdir + L"\\tar.tar.gz") && countMatching(tdir + L"\\.~shellarchy-*") == 0, "7z and TAR.GZ are named after the folder, no temp left");
        {
            // a 7z ends exactly where its start header says: no zero padding after it
            auto seven = readAll(tdir + L"\\tar.7z");
            auto le64 = [&](size_t at) { uint64_t v = 0; for (int i = 7; i >= 0; --i) v = v << 8 | (unsigned char)seven[at + i]; return v; };
            check(seven.size() > 32 && seven.compare(0, 2, "7z") == 0 && seven.size() == 32 + le64(12) + le64(20), "7z: the file has no padding after its end");
        }
        for (const wchar_t* archive : {L"\\tar.7z", L"\\tar.tar.gz"}) {
            auto pi = start(L"--action archive.extract", {tdir + archive});
            check(until([] { return titled(L"Done:"); }) && titled(L"1 extracted, 0 failed"), "Extract archive runs");
            escape();
            check(exitedClean(pi), "the process ends");
        }
        bool same = true;
        for (const wchar_t* folder : {L"\\tar\\", L"\\tar (2)\\"})
            same = same && readAll(tdir + folder + L"a.txt") == "alpha" && readAll(tdir + folder + L"b.bin") == noise && readAll(tdir + folder + L"-dash @name.txt") == "dash";
        check(same, "7z and TAR.GZ come back byte for byte (odd names too)");
        {
            // the ZIP made above holds a name with an accent; tar.exe gets the archive through stdin and writes the name itself, so it survives
            auto pi = start(L"--action archive.extract", {root + L"\\zip\\zip.zip"});
            check(until([] { return titled(L"Done:"); }) && titled(L"1 extracted, 0 failed"), "Extract archive reads a ZIP by stdin");
            escape();
            check(exitedClean(pi), "the process ends");
            check(readAll(root + L"\\zip\\zip (2)\\" + L"ünï.txt") == std::string(100000, 'x'), "an accented name inside the archive is extracted");
        }
        // a hand-made ustar archive with one entry of the given name
        auto ustar = [](const std::string& name, const std::string& data) {
            std::string h(512, '\0');
            auto put = [&](size_t at, const std::string& s) { h.replace(at, s.size(), s); };
            auto octal = [](uint64_t v, int width) { std::string s(width, '0'); for (int i = width - 1; i >= 0; --i, v >>= 3) s[i] = (char)('0' + (v & 7)); return s; };
            put(0, name), put(100, "0000644"), put(108, "0000000"), put(116, "0000000"), put(124, octal(data.size(), 11)), put(136, octal(0, 11)), put(148, "        "), h[156] = '0', put(257, "ustar"), put(263, "00");
            unsigned sum = 0;
            for (unsigned char c : h) sum += c;
            put(148, octal(sum, 6) + std::string("\0 ", 2));
            std::string body = data;
            body.resize((data.size() + 511) / 512 * 512, '\0');
            return h + body + std::string(1024, '\0');
        };
        std::wstring evil = tdir + L"\\evil.tar", fine = tdir + L"\\fine.tar";
        writeBytes(evil, ustar("../evil-tar.txt", "boom"));
        writeBytes(fine, ustar("inner/hello.txt", "hi"));
        {
            auto pi = start(L"--action archive.extract", {evil, fine});
            check(until([] { return titled(L"Done:"); }) && titled(L"1 extracted, 1 failed"), "Extract archive: the tar with ../ fails alone");
            escape();
            check(exitedClean(pi), "the process ends");
        }
        check(!present(root + L"\\evil-tar.txt") && !present(tdir + L"\\evil-tar.txt") && !present(tdir + L"\\evil"), "tar slip: nothing written outside, no folder left");
        check(readAll(tdir + L"\\fine\\inner\\hello.txt") == "hi", "a good tar keeps its sub-folder");
    }
    // ---- the window without --convert ----
    {
        std::wstring text = root + L"\\notes.txt";
        writeBytes(text, "hello");
        auto pi = start(L"", {alphaPng, cyrillic});
        check(until([] { return titled(L"Choose an action"); }), "pictures: the window offers actions");
        escape();
        check(exitedClean(pi), "Esc closes the idle window");
        auto pj = start(L"", {text});
        check(until([] { return titled(L"Choose an action"); }), "a text file is offered an action list (Rename only)");
        escape();
        check(exitedClean(pj), "... and Esc closes it");
        check(!present(root + L"\\notes.jpg") && !present(root + L"\\notes.png"), "nothing was converted without a choice");
    }
    // ---- Cancel in the middle of many large files ----
    {
        Image big;
        big.w = 4000;
        big.h = 3000;
        big.px.resize((size_t)big.w * big.h);
        for (UINT y = 0; y < big.h; ++y)
            for (UINT x = 0; x < big.w; ++x) big.px[(size_t)y * big.w + x] = 0xFF000000u | ((x * 7 + y) & 255) << 16 | ((x ^ y) & 255) << 8 | ((x / 16 + y / 16) & 255);
        std::wstring first = other + L"\\pic00.png";
        check(encode(first, GUID_ContainerFormatPng, big), "fixture: a large PNG");
        std::vector<std::wstring> files{first};
        for (int i = 1; i < 25; ++i) {
            wchar_t name[32];
            swprintf(name, 32, L"\\pic%02d.png", i);
            CopyFileW(first.c_str(), (other + name).c_str(), FALSE);
            files.push_back(other + name);
        }
        auto pi = start(L"--convert jpeg", files);
        check(until([&] { return countMatching(other + L"\\*.jpg") >= 1; }), "the first file is converted");
        PostMessageW(actionsWindow(), WM_COMMAND, 2 /*IdCancel*/, 0);
        check(until([] { return titled(L"Cancelled:"); }), "the window reports the cancellation");
        int converted = countMatching(other + L"\\*.jpg");
        check(converted >= 1 && converted < 25, "the run stopped before the end");
        check(titled((std::to_wstring(converted) + L" converted").c_str()), "the report matches the files that exist");
        check(countMatching(other + L"\\.~shellarchy-*") == 0, "no temp file remains after Cancel");
        Image check1;
        bool complete = false; // several workers: the first finished file is not always pic00
        for (int i = 0; i < 25 && !complete; ++i) {
            wchar_t name[32];
            swprintf(name, 32, L"\\pic%02d.jpg", i);
            complete = present(other + name) && decode(other + name, check1) && check1.w == 4000;
        }
        check(complete, "a finished result is complete");
        escape();
        check(exitedClean(pi), "Esc closes the window after the cancel");
    }
    // ---- Rename: a swap that needs temp names, template + regex, a refused clash; History ----
    {
        std::wstring dir = root + L"\\ren";
        CreateDirectoryW(dir.c_str(), nullptr);
        std::wstring historyFile = root + L"\\history.txt";
        SetEnvironmentVariableW(L"SHELLARCHY_ACTIONS_HISTORY", historyFile.c_str());
        writeBytes(dir + L"\\1.txt", "one");
        writeBytes(dir + L"\\2.txt", "two");
        writeBytes(dir + L"\\IMG_7.PNG", "picture");
        writeBytes(dir + L"\\taken.txt", "taken");
        // 2.txt gets number 1 and 1.txt number 2: both go through temp names
        WritePrivateProfileStringW(L"actions", L"renameTemplate", L"{n}", configFile.c_str());
        WritePrivateProfileStringW(L"actions", L"renameFind", L"", configFile.c_str());
        auto pi = start(L"--action rename", {dir + L"\\2.txt", dir + L"\\1.txt"});
        check(until([] { return titled(L"Will be renamed: 2"); }), "the Rename page counts what will change");
        PostMessageW(actionsWindow(), WM_COMMAND, 7 /*IdStart*/, 0);
        check(until([] { return titled(L"Done:"); }) && titled(L"2 renamed, 0 failed"), "the swap is renamed");
        check(countMatching(dir + L"\\.~shellarchy-*") == 0, "no temp name is left");
        check(readAll(dir + L"\\1.txt") == "two" && readAll(dir + L"\\2.txt") == "one", "the two files swapped names, no content lost");
        escape();
        check(exitedClean(pi), "the process ends after Rename");
        // regex + template on a picture with an upper-case extension
        WritePrivateProfileStringW(L"actions", L"renameTemplate", L"photo_{n:3}_{name}", configFile.c_str());
        WritePrivateProfileStringW(L"actions", L"renameFind", L"IMG_", configFile.c_str());
        WritePrivateProfileStringW(L"actions", L"renameReplace", L"", configFile.c_str());
        pi = start(L"--action rename", {dir + L"\\IMG_7.PNG"});
        check(until([] { return titled(L"Will be renamed: 1"); }), "regex and template give a valid plan");
        PostMessageW(actionsWindow(), WM_COMMAND, 7, 0);
        check(until([] { return titled(L"Done:"); }) && present(dir + L"\\photo_001_7.PNG") && !present(dir + L"\\IMG_7.PNG"), "the new name is photo_001_7.PNG (extension case kept)");
        escape();
        check(exitedClean(pi), "the process ends");
        // a name taken by a file that is not in the batch
        WritePrivateProfileStringW(L"actions", L"renameTemplate", L"taken", configFile.c_str());
        WritePrivateProfileStringW(L"actions", L"renameFind", L"", configFile.c_str());
        pi = start(L"--action rename", {dir + L"\\1.txt"});
        check(until([] { return titled(L"Problems: 1"); }), "a name taken by another file is reported");
        PostMessageW(actionsWindow(), WM_COMMAND, 7, 0);
        Sleep(400);
        pump();
        check(titled(L"Problems: 1") && readAll(dir + L"\\1.txt") == "two" && readAll(dir + L"\\taken.txt") == "taken", "Start does nothing while there is a problem; nothing is overwritten");
        escape();
        check(exitedClean(pi), "the process ends");
        // History: one line per finished run, newest first
        std::string log = readAll(historyFile);
        check(log.find("rename") != std::string::npos && std::count(log.begin(), log.end(), '\n') == 2, "History has one line per finished run");
        SetEnvironmentVariableW(L"SHELLARCHY_ACTIONS_HISTORY", nullptr);
    }
    removeAll(root);
    removeAll(other);
    DeleteFileW(configFile.c_str());
    std::cout << count << " actions checks passed on isolated desktop" << std::endl;
    return 0;
}
