#pragma once
// Reads the current wallpaper once per change and keeps its dominant hue in %LOCALAPPDATA%\NotNow\wallpaper-seed.ini,
// where skin.hpp picks it up (`palette=material`). Called by the core: it is the only place that links WIC for this,
// and every window of the shell reads the same small file instead of decoding the picture itself.
#include "skin.hpp"
#include <tlhelp32.h>
#include <wincodec.h>
#include <map>
namespace wallpaperseed {
// Path of the current wallpaper, or empty for a plain colour. For a slideshow Windows keeps the current frame in
// TranscodedWallpaper, so the file's time changes with every slide.
inline std::wstring windowsPath() {
    wchar_t path[MAX_PATH]{};
    SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, path, 0);
    return path;
}
// Wallpaper Engine draws the picture itself and leaves Windows' own wallpaper untouched, so while it runs the colour
// has to come from what it shows. Its config.json names the selected project; the project folder holds a preview
// image (project.json "preview", else preview.jpg/png/gif). Returns empty when it is not running or not readable.
inline std::wstring runningProcessPath(const wchar_t* name, const wchar_t* alternative = nullptr) {
    std::wstring found;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return found;
    PROCESSENTRY32W entry{sizeof(entry)};
    for (BOOL more = Process32FirstW(snapshot, &entry); more && found.empty(); more = Process32NextW(snapshot, &entry))
        if (!_wcsicmp(entry.szExeFile, name) || (alternative && !_wcsicmp(entry.szExeFile, alternative)))
            if (auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID)) {
                wchar_t path[MAX_PATH * 2]{};
                DWORD length = MAX_PATH * 2;
                if (QueryFullProcessImageNameW(process, 0, path, &length)) found = path;
                CloseHandle(process);
            }
    CloseHandle(snapshot);
    return found;
}
inline std::string readSmallFile(const std::wstring& path) {
    std::string data;
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return data;
    DWORD size = GetFileSize(file, nullptr);
    if (size != INVALID_FILE_SIZE && size < (4u << 20)) {
        data.resize(size);
        DWORD read = 0;
        if (!ReadFile(file, data.data(), size, &read, nullptr)) data.clear();
        else data.resize(read);
    }
    CloseHandle(file);
    return data;
}
// The string value of the first `"name" : "..."` after `from`; JSON escapes other than \\ and \/ and \" are not needed here.
inline std::string jsonString(const std::string& text, const char* name, size_t from = 0) {
    auto at = text.find(std::string("\"") + name + "\"", from);
    if (at == std::string::npos) return "";
    at = text.find('"', text.find(':', at) + 1);
    if (at == std::string::npos) return "";
    std::string value;
    for (size_t i = at + 1; i < text.size() && text[i] != '"'; ++i) {
        if (text[i] == '\\' && i + 1 < text.size()) ++i;
        value += text[i];
    }
    return value;
}
inline std::wstring widen(const std::string& text) {
    int length = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0);
    std::wstring wide(length > 0 ? length : 0, L'\0');
    if (length > 0) MultiByteToWideChar(CP_UTF8, 0, text.c_str(), (int)text.size(), wide.data(), length);
    return wide;
}
inline std::wstring engineImageOf(const std::wstring& exe);
inline std::wstring configOf(const std::wstring& exe) { return exe.substr(0, exe.find_last_of(L"\\/")) + L"\\config.json"; }
// The last look found Wallpaper Engine running: the core then checks its picture every 3 s, otherwise every 15 s (main.cpp timer 5).
inline bool engineRunning = false;
inline std::wstring engineImage() {
    // Looking for the engine's process walks every process of the machine, and this runs every few seconds: the answer is kept.
    // Not running: asked again after 15 s. Running: the picture is read again only when its config.json changed (or after 30 s).
    static ULONGLONG scannedAt = 0;
    static std::wstring cachedExe, cachedImage;
    if (GetEnvironmentVariableW(L"NOTNOW_FAKE_NO_ENGINE", nullptr, 0)) return L""; // tests on a PC where the engine runs
    static FILETIME cachedConfigTime{};
    ULONGLONG now = GetTickCount64();
    if (scannedAt) {
        if (cachedExe.empty() && now - scannedAt < 15000) return L"";
        if (!cachedExe.empty() && now - scannedAt < 30000) {
            WIN32_FILE_ATTRIBUTE_DATA data{};
            if (GetFileAttributesExW(configOf(cachedExe).c_str(), GetFileExInfoStandard, &data) && !CompareFileTime(&data.ftLastWriteTime, &cachedConfigTime))
                return cachedImage;
        }
    }
    scannedAt = now;
    cachedExe = runningProcessPath(L"wallpaper64.exe", L"wallpaper32.exe");
    engineRunning = !cachedExe.empty();
    cachedImage.clear();
    if (cachedExe.empty()) return L"";
    WIN32_FILE_ATTRIBUTE_DATA configData{};
    if (GetFileAttributesExW(configOf(cachedExe).c_str(), GetFileExInfoStandard, &configData)) cachedConfigTime = configData.ftLastWriteTime;
    cachedImage = engineImageOf(cachedExe);
    return cachedImage;
}
// The picture Wallpaper Engine shows for the engine at `exe` ("" when it cannot be told).
inline std::wstring engineImageOf(const std::wstring& exe) {
    auto config = readSmallFile(configOf(exe));
    auto selected = config.find("\"selectedwallpapers\"");
    if (selected == std::string::npos) return L"";
    auto file = widen(jsonString(config, "file", selected));
    std::replace(file.begin(), file.end(), L'/', L'\\');
    auto slash = file.find_last_of(L'\\');
    if (file.empty() || slash == std::wstring::npos) return L"";
    auto folder = file.substr(0, slash + 1);
    auto preview = widen(jsonString(readSmallFile(folder + L"project.json"), "preview"));
    for (auto candidate : {preview, std::wstring(L"preview.jpg"), std::wstring(L"preview.png"), std::wstring(L"preview.gif")})
        if (!candidate.empty() && GetFileAttributesW((folder + candidate).c_str()) != INVALID_FILE_ATTRIBUTES) return folder + candidate;
    return L"";
}
// What the desktop really shows: Wallpaper Engine's picture while it runs (it covers Windows' own), else the Windows wallpaper.
inline std::wstring currentPath() {
    auto engine = engineImage();
    return engine.empty() ? windowsPath() : engine;
}
inline std::wstring keyFor(const std::wstring& path) {
    if (path.empty()) return L"none";
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return path + L"|missing";
    return path + L"|" + std::to_wstring(((unsigned long long)data.ftLastWriteTime.dwHighDateTime << 32) | data.ftLastWriteTime.dwLowDateTime) +
           L"|" + std::to_wstring(data.nFileSizeLow);
}
// The picture scaled to `width` x `height`, pixels as 0xAARRGGBB with blue in the low byte (what
// skin::seedFromPixels and palettegen::fromPixels read). COM must already be initialised. False when
// the file cannot be decoded; `pixels` is then empty.
inline bool readPixels(const std::wstring& path, std::vector<uint32_t>& pixels, int width = 128, int height = 72) {
    pixels.clear();
    if (path.empty() || width <= 0 || height <= 0 || width > 512 || height > 512) return false;
    IWICImagingFactory* factory = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    IWICFormatConverter* converter = nullptr;
    bool ok = false;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
        SUCCEEDED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(factory->CreateBitmapScaler(&scaler)) &&
        SUCCEEDED(scaler->Initialize(frame, (UINT)width, (UINT)height, WICBitmapInterpolationModeFant)) &&
        SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
        SUCCEEDED(converter->Initialize(scaler, GUID_WICPixelFormat32bppBGR, WICBitmapDitherTypeNone, nullptr, 0,
                                        WICBitmapPaletteTypeCustom))) {
        pixels.resize((size_t)width * (size_t)height);
        ok = SUCCEEDED(converter->CopyPixels(nullptr, (UINT)width * 4, (UINT)(pixels.size() * 4), (BYTE*)pixels.data()));
    }
    if (converter) converter->Release();
    if (scaler) scaler->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (factory) factory->Release();
    if (!ok) pixels.clear();
    return ok;
}
inline skin::Seed decode(const std::wstring& path) {
    std::vector<uint32_t> pixels;
    if (!readPixels(path, pixels)) return {};
    return skin::seedFromPixels(pixels.data(), 128, 72);
}
// Brings the cache up to date; true when the hue the shell should use changed (a reload of the windows is due).
// Decoded hues are remembered per picture for the life of the core: a picture seen before decodes nothing.
inline std::map<std::wstring, skin::Seed>& decoded() {
    static std::map<std::wstring, skin::Seed> seeds;
    return seeds;
}
inline bool refresh() {
    auto cache = skin::cachePath();
    auto path = currentPath(), key = keyFor(path);
    wchar_t stored[2048]{};
    GetPrivateProfileStringW(L"seed", L"key", L"", stored, 2048, cache.c_str());
    if (key == stored) return false;
    auto before = skin::readSeed();
    skin::Seed seed;
    auto known = decoded().find(key);
    if (known != decoded().end())
        seed = known->second;
    else {
        bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
        seed = decode(path);
        if (com) CoUninitialize();
        if (decoded().size() >= 32) decoded().clear();
        decoded()[key] = seed;
    }
    wchar_t folder[MAX_PATH]{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", folder, MAX_PATH);
    CreateDirectoryW((std::wstring(folder) + L"\\NotNow").c_str(), nullptr);
    WritePrivateProfileStringW(L"seed", L"key", key.c_str(), cache.c_str());
    WritePrivateProfileStringW(L"seed", L"valid", seed.valid ? L"1" : L"0", cache.c_str());
    WritePrivateProfileStringW(L"seed", L"hue", std::to_wstring((int)std::lround(seed.hue * 10.f)).c_str(), cache.c_str());
    WritePrivateProfileStringW(L"seed", L"chroma", std::to_wstring((int)std::lround(seed.chroma * 1000.f)).c_str(), cache.c_str());
    auto after = skin::readSeed();
    return before.valid != after.valid || std::fabs(before.hue - after.hue) > 0.5f || std::fabs(before.chroma - after.chroma) > 0.002f;
}
} // namespace wallpaperseed
