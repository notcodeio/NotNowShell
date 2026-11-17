#pragma once
// Part of launcher.cpp: shell icon loading on thread-pool workers and Direct2D bitmap caching
// App icons come from the shell (IShellItemImageFactory: .lnk/.url/.exe paths and shell:AppsFolder\<AUMID> for Store
// apps). Pixels are loaded on thread-pool workers; the UI thread turns them into Direct2D bitmaps while drawing.
struct Icon {
    int state = 0; // 1 loading, 2 ready, 3 unavailable
    int width = 0, height = 0;
    std::vector<BYTE> pixels;
    ID2D1Bitmap* bitmap = nullptr;
};
static constexpr UINT IconReady = WM_APP + 73;
static std::mutex iconLock;
static std::unordered_map<std::wstring, Icon> icons;
// Bumped by Stop() under iconLock: a worker that finishes after an unload (or after the reload that reused this pinned
// DLL) sees another generation and drops its result instead of writing into the cleared or newer map.
static unsigned iconGeneration = 0;
struct IconRequest {
    std::wstring key;
    unsigned generation;
};
static render::BitmapOwner iconOwner;
static void releaseIconBitmaps() {
    for (auto& entry : icons) render::release(entry.second.bitmap);
    iconOwner = {};
}
static std::wstring iconSource(const std::wstring& target) {
    if (target.rfind(L"store:", 0) == 0) return L"shell:AppsFolder\\" + target.substr(6);
    if (target.rfind(L"action:", 0) == 0 || target.rfind(L"ms-settings:", 0) == 0) return {};
    if (target.find(L'\\') != std::wstring::npos || target.find(L'/') != std::wstring::npos) {
        // Steam/Epic .url shortcuts name their icon file; the shell only shows a blank page for the .url itself.
        if (target.size() > 4 && _wcsicmp(target.c_str() + target.size() - 4, L".url") == 0) {
            wchar_t icon[MAX_PATH];
            GetPrivateProfileStringW(L"InternetShortcut", L"IconFile", L"", icon, MAX_PATH, target.c_str());
            if (*icon && GetFileAttributesW(icon) != INVALID_FILE_ATTRIBUTES) return icon;
        }
        return target;
    }
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring local = path;
    local.resize(local.find_last_of(L"\\/") + 1);
    local += target;
    if (GetFileAttributesW(local.c_str()) != INVALID_FILE_ATTRIBUTES) return local;
    wchar_t found[MAX_PATH];
    return SearchPathW(nullptr, target.c_str(), L".exe", MAX_PATH, found, nullptr) ? found : std::wstring();
}
static bool loadIconPixels(const std::wstring& source, Icon& icon) {
    if (source.empty()) return false;
    IShellItemImageFactory* factory = nullptr;
    if (FAILED(SHCreateItemFromParsingName(source.c_str(), nullptr, IID_PPV_ARGS(&factory)))) return false;
    HBITMAP bitmap = nullptr;
    auto result = factory->GetImage(SIZE{64, 64}, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &bitmap);
    factory->Release();
    if (FAILED(result) || !bitmap) return false;
    BITMAP info{};
    GetObjectW(bitmap, sizeof(info), &info);
    BITMAPINFO header{};
    header.bmiHeader = {sizeof(BITMAPINFOHEADER), info.bmWidth, -info.bmHeight, 1, 32, BI_RGB};
    icon.width = info.bmWidth;
    icon.height = info.bmHeight;
    icon.pixels.assign((size_t)icon.width * icon.height * 4, 0);
    auto dc = GetDC(nullptr);
    bool ok = GetDIBits(dc, bitmap, 0, icon.height, icon.pixels.data(), &header, DIB_RGB_COLORS) != 0;
    ReleaseDC(nullptr, dc);
    DeleteObject(bitmap);
    if (!ok || icon.width <= 0 || icon.height <= 0) return false;
    bool anyAlpha = false;
    for (size_t i = 3; i < icon.pixels.size(); i += 4) anyAlpha |= icon.pixels[i] != 0;
    if (!anyAlpha)
        for (size_t i = 3; i < icon.pixels.size(); i += 4) icon.pixels[i] = 255;
    return true;
}
static void CALLBACK iconWork(PTP_CALLBACK_INSTANCE, void* context) {
    std::unique_ptr<IconRequest> request((IconRequest*)context);
    Icon loaded;
    auto co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool ok = loadIconPixels(iconSource(request->key), loaded);
    if (SUCCEEDED(co)) CoUninitialize();
    HWND notify = nullptr;
    {
        std::lock_guard<std::mutex> lock(iconLock);
        if (request->generation != iconGeneration) return; // the module was stopped meanwhile
        auto& slot = icons[request->key];
        slot.pixels = std::move(loaded.pixels);
        slot.width = loaded.width;
        slot.height = loaded.height;
        slot.state = ok ? 2 : 3;
        notify = window;
    }
    PostMessageW(notify, IconReady, 0, 0);
}
static void requestIcon(const std::wstring& target) {
    unsigned generation = 0;
    {
        std::lock_guard<std::mutex> lock(iconLock);
        if (icons.size() > 300) {
            bool busy = false;
            for (auto& entry : icons) busy |= entry.second.state == 1;
            if (!busy) {
                releaseIconBitmaps();
                icons.clear();
            }
        }
        auto& slot = icons[target];
        if (slot.state) return;
        slot.state = 1;
        generation = iconGeneration;
    }
    // The environment pins this DLL in memory until the callback has really returned, so Stop() can unload safely.
    static TP_CALLBACK_ENVIRON environment = [] {
        TP_CALLBACK_ENVIRON value;
        InitializeThreadpoolEnvironment(&value);
        HMODULE module = nullptr;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(&iconWork), &module))
            SetThreadpoolCallbackLibrary(&value, module);
        return value;
    }();
    auto request = new IconRequest{target, generation};
    if (!TrySubmitThreadpoolCallback(iconWork, request, &environment)) {
        delete request;
        std::lock_guard<std::mutex> lock(iconLock);
        if (generation == iconGeneration) icons[target].state = 3;
    }
}
// Direct2D bitmap for a ready icon, or nullptr while it loads or when the app has none.
static ID2D1Bitmap* iconBitmap(ID2D1RenderTarget* rt, const std::wstring& target) {
    std::lock_guard<std::mutex> lock(iconLock);
    if (!iconOwner.is(rt)) {
        releaseIconBitmaps();
        iconOwner.take(rt);
    }
    auto found = icons.find(target);
    if (found == icons.end() || found->second.state != 2) return nullptr;
    auto& icon = found->second;
    if (!icon.bitmap)
        rt->CreateBitmap(D2D1::SizeU(icon.width, icon.height), icon.pixels.data(), icon.width * 4,
                         D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)),
                         &icon.bitmap);
    return icon.bitmap;
}
// True while an app's icon is still loading: the row draws a neutral tile (no letter) so that nothing flashes when the icon arrives.
static bool iconPending(const std::wstring& target) {
    std::lock_guard<std::mutex> lock(iconLock);
    auto found = icons.find(target);
    return found == icons.end() || found->second.state == 0 || found->second.state == 1;
}
