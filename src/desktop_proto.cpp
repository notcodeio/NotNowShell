// Prototype: our own desktop window that hosts Explorer's shell view of the Desktop folder (IShellView) instead of
// drawing icons itself. Icons, context menus, overlays, rename and file operations come from Windows; the window sits in
// the work area, so it never runs under the panel. Not part of build.ps1; build by hand:
//   zig c++ -std=c++17 -O2 -DUNICODE -D_UNICODE -target x86_64-windows-gnu src/desktop_proto.cpp -o build/desktop-proto.exe
//     -municode -Wl,--subsystem,windows -luser32 -lgdi32 -lshell32 -lole32 -loleaut32 -luuid -lshlwapi -ladvapi32 -lwindowscodecs
//   desktop-proto.exe [--hide-explorer-icons] [--front] [--solid] [--selftest] [--nofilter] [--layer] [--quit]
// --hide-explorer-icons  toggles Explorer's own icon layer off (and back on at exit) so the two do not double up
// --front                inspection only: topmost instead of sunk below all windows
// --solid                dark backdrop instead of the wallpaper;  --selftest moves the first icon (layout persistence check)
//
// Status (19.10.2026), checked on this PC:
//  works   hosting through IShellBrowser + ICommDlgBrowser filter (only the Desktop folders and the system icons the
//          user switched on), native context menu, double click, wallpaper painted from the Windows settings (fit
//          modes, background colour), work-area placement, Explorer's icon layer hidden and restored, layout kept in
//          %LOCALAPPDATA%\Shellarchy\desktop-layout.txt (written atomically; read and written through IFolderView2).
//  open    dragging an icon with synthetic mouse input did not move it (selection works): needs a check with a real
//          mouse; the layout code would pick a native move up by itself. Win+D hides this window like any other
//          window (a desktop layer must survive it). The wallpaper is painted by us, so live wallpapers (Wallpaper
//          Engine) would be covered: they need the Progman/WorkerW route.
//  trace   --debug writes %TEMP%\desktop-proto.log (interfaces DefView asks for, list view messages). A drag shows
//          WM_LBUTTONDOWN, then WM_CAPTURECHANGED and NM_RELEASEDCAPTURE, and no WM_MOUSEMOVE/WM_LBUTTONUP reach the
//          list view afterwards: the drag loop starts and ends without a move. Cause not found; prototype frozen.
//  failed  --layer (child of Progman with a transparent background): renders as an empty dark surface on this build
//          (Progman is a composition window); kept only to document the attempt.
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <wincodec.h>
#include <commctrl.h>

static const wchar_t* ClassName = L"Shellarchy.DesktopProto";
static bool noFilter = false, hideExplorerIcons = false, solid = false, front = false, layer = false, toggledExplorer = false;
static bool debugLog = false;
static void logLine(const std::wstring& text) {
    if (!debugLog) return;
    wchar_t path[MAX_PATH]{};
    GetTempPathW(MAX_PATH, path);
    std::wstring file = std::wstring(path) + L"desktop-proto.log";
    if (FILE* f = _wfopen(file.c_str(), L"a, ccs=UTF-8")) {
        fwprintf(f, L"%lu %ls\n", GetTickCount(), text.c_str());
        fclose(f);
    }
}
static std::wstring guidText(REFGUID id) {
    wchar_t text[64]{};
    StringFromGUID2(id, text, 64);
    return text;
}
static HWND host = nullptr, viewWindow = nullptr;
static IShellView* view = nullptr;

static HWND explorerListView() {
    auto find = [](HWND parent) -> HWND {
        auto defView = FindWindowExW(parent, nullptr, L"SHELLDLL_DefView", nullptr);
        return defView ? FindWindowExW(defView, nullptr, L"SysListView32", nullptr) : nullptr;
    };
    if (auto lv = find(FindWindowW(L"Progman", nullptr))) return lv;
    for (HWND w = FindWindowW(L"WorkerW", nullptr); w; w = FindWindowExW(nullptr, w, L"WorkerW", nullptr))
        if (auto lv = find(w)) return lv;
    return nullptr;
}
static void toggleExplorerIcons() {
    auto lv = explorerListView();
    if (!lv) return;
    SendMessageW(GetParent(lv), WM_COMMAND, 0x7402, 0); // the "Show desktop icons" command of the desktop context menu
}

// The smallest IShellBrowser the shell view accepts: no toolbars, menus or status bar. Folder navigation is handed to
// ShellExecute (a double click on a folder opens it in Explorer).
// The desktop root also lists namespace items (Home, Gallery, Linux, drives...) that Explorer's desktop hides; the
// ICommDlgBrowser filter below keeps files and folders of the two Desktop directories plus the system icons the user
// switched on (HideDesktopIcons), like the real desktop does.
static bool systemIconShown(const std::wstring& clsid) {
    DWORD value = 1, size = sizeof(value);
    for (auto key : {L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\HideDesktopIcons\\NewStartPanel"})
        if (RegGetValueW(HKEY_CURRENT_USER, key, clsid.c_str(), RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS)
            return value == 0;
    return clsid == L"{645FF040-5081-101B-9F08-00AA002F954E}"; // the Recycle Bin is shown unless switched off
}
struct Browser : IShellBrowser, IServiceProvider, ICommDlgBrowser {
    LONG refs = 1;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        logLine(L"QI " + guidText(id));
        if (id == IID_IUnknown || id == IID_IOleWindow || id == IID_IShellBrowser)
            *out = static_cast<IShellBrowser*>(this);
        else if (id == IID_IServiceProvider)
            *out = static_cast<IServiceProvider*>(this);
        else if (id == IID_ICommDlgBrowser && !noFilter)
            *out = static_cast<ICommDlgBrowser*>(this);
        else {
            *out = nullptr;
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs); }
    ULONG STDMETHODCALLTYPE Release() override { return InterlockedDecrement(&refs); } // lives for the whole process
    HRESULT STDMETHODCALLTYPE QueryService(REFGUID service, REFIID id, void** out) override {
        logLine(L"QueryService " + guidText(service) + L" " + guidText(id));
        return QueryInterface(id, out);
    }
    HRESULT STDMETHODCALLTYPE OnDefaultCommand(IShellView*) override { return S_FALSE; } // the view opens the item itself
    HRESULT STDMETHODCALLTYPE OnStateChange(IShellView*, ULONG) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE IncludeObject(IShellView*, PCUITEMID_CHILD pidl) override {
        IShellFolder* desktop = nullptr;
        if (FAILED(SHGetDesktopFolder(&desktop))) return S_OK;
        SFGAOF attributes = SFGAO_FILESYSTEM;
        desktop->GetAttributesOf(1, &pidl, &attributes);
        HRESULT result = S_OK;
        if (!(attributes & SFGAO_FILESYSTEM)) {
            STRRET name{};
            result = S_FALSE;
            if (SUCCEEDED(desktop->GetDisplayNameOf(pidl, SHGDN_FORPARSING, &name))) {
                wchar_t text[MAX_PATH]{};
                StrRetToBufW(&name, pidl, text, MAX_PATH);
                std::wstring parse = text; // "::{GUID}" for namespace extensions
                if (parse.rfind(L"::{", 0) == 0 && systemIconShown(parse.substr(2))) result = S_OK;
            }
        }
        desktop->Release();
        return result;
    }
    HRESULT STDMETHODCALLTYPE GetWindow(HWND* w) override { *w = host; return S_OK; }
    HRESULT STDMETHODCALLTYPE ContextSensitiveHelp(BOOL) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE InsertMenusSB(HMENU, LPOLEMENUGROUPWIDTHS) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetMenuSB(HMENU, HOLEMENU, HWND) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE RemoveMenusSB(HMENU) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetStatusTextSB(LPCOLESTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnableModelessSB(BOOL) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE TranslateAcceleratorSB(MSG*, WORD) override { return S_FALSE; }
    HRESULT STDMETHODCALLTYPE BrowseObject(PCUIDLIST_RELATIVE pidl, UINT) override {
        if (!pidl) return E_INVALIDARG;
        PIDLIST_ABSOLUTE absolute = ILCombine(nullptr, pidl); // the desktop is the root, so a relative id is absolute
        SHELLEXECUTEINFOW info{sizeof(info)};
        info.fMask = SEE_MASK_IDLIST;
        info.lpIDList = absolute;
        info.nShow = SW_SHOWNORMAL;
        ShellExecuteExW(&info);
        ILFree(absolute);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetViewStateStream(DWORD, IStream** s) override { *s = nullptr; return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetControlWindow(UINT, HWND* w) override { *w = nullptr; return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SendControlMsg(UINT, UINT, WPARAM, LPARAM, LRESULT*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE QueryActiveShellView(IShellView** v) override {
        *v = view;
        if (view) view->AddRef();
        return view ? S_OK : E_FAIL;
    }
    HRESULT STDMETHODCALLTYPE OnViewWindowActive(IShellView*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetToolbarItems(LPTBBUTTONSB, UINT, UINT) override { return S_OK; }
};
static Browser browser;

// Icon layout. The view keeps positions only in memory (we give it no view-state stream), so they are read through
// IFolderView2 and kept in %LOCALAPPDATA%\Shellarchy\desktop-layout.txt, one "x|y|parsing name" line per item.
struct Placed {
    std::wstring name;
    POINT point;
};
static std::vector<Placed> lastSaved;
static bool restored = false, selfTest = false;
static int stableTicks = 0, lastCount = -1;
static std::wstring layoutPath() {
    wchar_t base[MAX_PATH]{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    std::wstring dir = std::wstring(base) + L"\\Shellarchy";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\desktop-layout.txt";
}
static std::wstring itemName(IFolderView2* fv, int index) {
    std::wstring name;
    IShellItem* item = nullptr;
    if (SUCCEEDED(fv->GetItem(index, IID_IShellItem, (void**)&item))) {
        PWSTR text = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_DESKTOPABSOLUTEPARSING, &text))) {
            name = text;
            CoTaskMemFree(text);
        }
        item->Release();
    }
    return name;
}
static std::vector<Placed> readPositions(IFolderView2* fv) {
    std::vector<Placed> items;
    int count = 0;
    if (FAILED(fv->ItemCount(SVGIO_ALLVIEW, &count))) return items;
    for (int i = 0; i < count; ++i) {
        PITEMID_CHILD pidl = nullptr;
        POINT point{};
        if (SUCCEEDED(fv->Item(i, &pidl))) {
            if (SUCCEEDED(fv->GetItemPosition(pidl, &point))) items.push_back({itemName(fv, i), point});
            ILFree(pidl);
        }
    }
    return items;
}
static bool samePositions(const std::vector<Placed>& a, const std::vector<Placed>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].name != b[i].name || a[i].point.x != b[i].point.x || a[i].point.y != b[i].point.y) return false;
    return true;
}
static void saveLayout(const std::vector<Placed>& items) {
    std::string text;
    for (auto& item : items) {
        char number[64];
        snprintf(number, sizeof(number), "%ld|%ld|", item.point.x, item.point.y);
        int length = WideCharToMultiByte(CP_UTF8, 0, item.name.c_str(), -1, nullptr, 0, nullptr, nullptr);
        std::string utf8(length > 0 ? length - 1 : 0, '\0');
        if (length > 1) WideCharToMultiByte(CP_UTF8, 0, item.name.c_str(), -1, utf8.data(), length, nullptr, nullptr);
        text += number + utf8 + "\n";
    }
    auto path = layoutPath(), temp = path + L".tmp";
    HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    bool ok = WriteFile(file, text.data(), (DWORD)text.size(), &written, nullptr) && written == text.size();
    CloseHandle(file);
    if (ok) MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING); // atomic: a crash never leaves half a file
}
static std::vector<Placed> loadLayout() {
    std::vector<Placed> items;
    HANDLE file = CreateFileW(layoutPath().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return items;
    std::string data(GetFileSize(file, nullptr), '\0');
    DWORD read = 0;
    ReadFile(file, data.data(), (DWORD)data.size(), &read, nullptr);
    CloseHandle(file);
    size_t start = 0;
    while (start < data.size()) {
        auto end = data.find('\n', start);
        if (end == std::string::npos) end = data.size();
        auto line = data.substr(start, end - start);
        start = end + 1;
        auto first = line.find('|'), second = first == std::string::npos ? first : line.find('|', first + 1);
        if (second == std::string::npos) continue;
        Placed item{};
        item.point = {atol(line.c_str()), atol(line.c_str() + first + 1)};
        auto name = line.substr(second + 1);
        int length = MultiByteToWideChar(CP_UTF8, 0, name.c_str(), (int)name.size(), nullptr, 0);
        item.name.assign(length, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, name.c_str(), (int)name.size(), item.name.data(), length);
        items.push_back(item);
    }
    return items;
}
// Puts every item that has a saved position back where it was; new items keep the view's own placement.
static void restoreLayout(IFolderView2* fv, const std::vector<Placed>& saved) {
    int count = 0;
    if (FAILED(fv->ItemCount(SVGIO_ALLVIEW, &count))) return;
    std::vector<PITEMID_CHILD> pidls;
    std::vector<POINT> points;
    for (int i = 0; i < count; ++i) {
        auto name = itemName(fv, i);
        auto at = std::find_if(saved.begin(), saved.end(), [&](auto& p) { return p.name == name; });
        PITEMID_CHILD pidl = nullptr;
        if (at != saved.end() && SUCCEEDED(fv->Item(i, &pidl))) {
            pidls.push_back(pidl);
            points.push_back(at->point);
        }
    }
    if (!pidls.empty())
        fv->SelectAndPositionItems((UINT)pidls.size(), (PCUITEMID_CHILD_ARRAY)pidls.data(), points.data(), SVSI_POSITIONITEM);
    for (auto pidl : pidls) ILFree(pidl);
}
// Items arrive asynchronously: restore once the count has stopped changing, then save whenever a position changes.
static void layoutTick() {
    IFolderView2* fv = nullptr;
    if (!view || FAILED(view->QueryInterface(IID_IFolderView2, (void**)&fv))) return;
    int count = 0;
    fv->ItemCount(SVGIO_ALLVIEW, &count);
    if (!restored) {
        stableTicks = count > 0 && count == lastCount ? stableTicks + 1 : 0;
        lastCount = count;
        if (stableTicks >= 3) {
            restoreLayout(fv, loadLayout());
            restored = true;
            lastSaved = readPositions(fv);
            if (selfTest) { // moves the first item, so a second run can show that the position came back
                PITEMID_CHILD pidl = nullptr;
                if (SUCCEEDED(fv->Item(0, &pidl))) {
                    POINT target{700, 500};
                    fv->SelectAndPositionItems(1, (PCUITEMID_CHILD_ARRAY)&pidl, &target, SVSI_POSITIONITEM);
                    ILFree(pidl);
                }
            }
        }
    } else {
        auto now = readPositions(fv);
        if (!samePositions(now, lastSaved)) {
            lastSaved = now;
            saveLayout(now);
        }
    }
    fv->Release();
}
static void saveOnExit() {
    IFolderView2* fv = nullptr;
    if (restored && view && SUCCEEDED(view->QueryInterface(IID_IFolderView2, (void**)&fv))) {
        saveLayout(readPositions(fv));
        fv->Release();
    }
}

// Wallpaper. The host window is opaque (see the header note), so it paints the current wallpaper itself: the file from
// SPI_GETDESKWALLPAPER (for a slideshow Windows keeps the current frame in TranscodedWallpaper), the fit mode from
// HKCU\Control Panel\Desktop and the colour from Control Panel\Colors. Loaded through WIC once per size/setting change.
static HBITMAP wallpaperBitmap = nullptr; // exactly the size of the monitor
static SIZE wallpaperSize{};
static COLORREF backgroundColor() {
    wchar_t text[64]{};
    DWORD size = sizeof(text);
    int r = 0, g = 0, b = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Colors", L"Background", RRF_RT_REG_SZ, nullptr, text, &size) == ERROR_SUCCESS)
        swscanf(text, L"%d %d %d", &r, &g, &b);
    return RGB(r, g, b);
}
static int wallpaperStyle() { // 0 center, 2 stretch, 6 fit, 10 fill, 22 span; tile is a separate flag
    wchar_t text[16]{};
    DWORD size = sizeof(text);
    int style = 10, tile = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"WallpaperStyle", RRF_RT_REG_SZ, nullptr, text, &size) == ERROR_SUCCESS)
        style = _wtoi(text);
    size = sizeof(text);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"TileWallpaper", RRF_RT_REG_SZ, nullptr, text, &size) == ERROR_SUCCESS)
        tile = _wtoi(text);
    return tile ? -1 : style;
}
static void loadWallpaper(SIZE monitor) {
    if (wallpaperBitmap) DeleteObject(wallpaperBitmap);
    wallpaperBitmap = nullptr;
    wallpaperSize = monitor;
    HDC screen = GetDC(nullptr);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), monitor.cx, -monitor.cy, 1, 32, BI_RGB};
    void* bits = nullptr;
    HBITMAP target = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screen);
    if (!target) return;
    HDC memory = CreateCompatibleDC(nullptr);
    auto old = SelectObject(memory, target);
    RECT all{0, 0, monitor.cx, monitor.cy};
    HBRUSH brush = CreateSolidBrush(backgroundColor());
    FillRect(memory, &all, brush);
    DeleteObject(brush);
    wchar_t path[MAX_PATH]{};
    SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, path, 0);
    IWICImagingFactory* factory = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* converter = nullptr;
    if (path[0] && SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
        SUCCEEDED(factory->CreateDecoderFromFilename(path, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
        SUCCEEDED(converter->Initialize(frame, GUID_WICPixelFormat32bppBGR, WICBitmapDitherTypeNone, nullptr, 0,
                                        WICBitmapPaletteTypeCustom))) {
        UINT w = 0, h = 0;
        converter->GetSize(&w, &h);
        std::vector<BYTE> pixels((size_t)w * h * 4);
        if (w && h && SUCCEEDED(converter->CopyPixels(nullptr, w * 4, (UINT)pixels.size(), pixels.data()))) {
            BITMAPINFO source{};
            source.bmiHeader = {sizeof(BITMAPINFOHEADER), (LONG)w, -(LONG)h, 1, 32, BI_RGB};
            SetStretchBltMode(memory, HALFTONE);
            int style = wallpaperStyle();
            auto draw = [&](int x, int y, int cw, int ch) {
                StretchDIBits(memory, x, y, cw, ch, 0, 0, (int)w, (int)h, pixels.data(), &source, DIB_RGB_COLORS, SRCCOPY);
            };
            double fx = (double)monitor.cx / w, fy = (double)monitor.cy / h;
            if (style == -1) { // tile
                for (int y = 0; y < monitor.cy; y += (int)h)
                    for (int x = 0; x < monitor.cx; x += (int)w) draw(x, y, (int)w, (int)h);
            } else if (style == 2) {
                draw(0, 0, monitor.cx, monitor.cy);
            } else if (style == 6 || style == 10 || style == 22) { // fit / fill / span: one scale for both axes
                double scale = style == 6 ? std::min(fx, fy) : std::max(fx, fy);
                int cw = (int)(w * scale + 0.5), ch = (int)(h * scale + 0.5);
                draw((monitor.cx - cw) / 2, (monitor.cy - ch) / 2, cw, ch);
            } else {
                draw((monitor.cx - (int)w) / 2, (monitor.cy - (int)h) / 2, (int)w, (int)h);
            }
        }
    }
    if (converter) converter->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (factory) factory->Release();
    SelectObject(memory, old);
    DeleteDC(memory);
    wallpaperBitmap = target;
}
static RECT workArea() {
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi);
    return mi.rcWork;
}
static void layout() {
    auto work = workArea();
    if (layer) {
        POINT origin{work.left, work.top};
        ScreenToClient(GetParent(host), &origin);
        SetWindowPos(host, HWND_TOP, origin.x, origin.y, work.right - work.left, work.bottom - work.top, SWP_NOACTIVATE);
    } else
    SetWindowPos(host, front ? HWND_TOPMOST : HWND_BOTTOM, work.left, work.top, work.right - work.left, work.bottom - work.top,
                 SWP_NOACTIVATE);
    if (viewWindow) MoveWindow(viewWindow, 0, 0, work.right - work.left, work.bottom - work.top, TRUE);
}
static LRESULT CALLBACK spy(HWND w, UINT m, WPARAM a, LPARAM b, UINT_PTR id, DWORD_PTR) {
    static int moves = 0;
    if (debugLog) {
        wchar_t cls[32]{};
        GetClassNameW(w, cls, 32);
        if (m == WM_LBUTTONDOWN) moves = 0;
        if (m == WM_MOUSEMOVE) {
            if (!(a & MK_LBUTTON) || ++moves % 15) goto done;
        }
        if (m == WM_LBUTTONDOWN || m == WM_LBUTTONUP || m == WM_MOUSEMOVE || m == WM_CAPTURECHANGED || m == WM_CANCELMODE ||
            m == WM_NOTIFY || m == false) {
            std::wstring extra;
            if (m == WM_NOTIFY) extra = L" code=" + std::to_wstring((int)((NMHDR*)b)->code);
            if (m == WM_MOUSEMOVE) extra = L" keys=" + std::to_wstring((unsigned)a);
            logLine(std::wstring(cls) + L" msg=0x" + std::to_wstring(m) + extra);
        }
    }
done:
    return DefSubclassProc(w, m, a, b);
}
static bool createView() {
    IShellFolder* desktop = nullptr;
    if (FAILED(SHGetDesktopFolder(&desktop))) return false;
    HRESULT hr = desktop->CreateViewObject(host, IID_IShellView, (void**)&view);
    desktop->Release();
    if (FAILED(hr) || !view) return false;
    FOLDERSETTINGS settings{};
    settings.ViewMode = FVM_ICON;
    settings.fFlags = FWF_NOCLIENTEDGE | FWF_DESKTOP | (solid ? 0 : FWF_TRANSPARENT);
    RECT client{};
    GetClientRect(host, &client);
    if (FAILED(view->CreateViewWindow(nullptr, &settings, &browser, &client, &viewWindow))) return false;
    view->UIActivate(SVUIA_ACTIVATE_NOFOCUS);
    ShowWindow(viewWindow, SW_SHOW);
    if (debugLog) {
        SetWindowSubclass(viewWindow, spy, 1, 0);
        if (auto list = FindWindowExW(viewWindow, nullptr, L"SysListView32", nullptr)) SetWindowSubclass(list, spy, 2, 0);
    }
    return true;
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    switch (m) {
        case WM_ERASEBKGND: {
            RECT r;
            GetClientRect(w, &r);
            if (!solid) { // the wallpaper bitmap covers the whole monitor; this window shows the work-area part of it
                auto work = workArea();
                SIZE monitor{GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
                if (!wallpaperBitmap || wallpaperSize.cx != monitor.cx || wallpaperSize.cy != monitor.cy) loadWallpaper(monitor);
                if (wallpaperBitmap) {
                    HDC memory = CreateCompatibleDC((HDC)a);
                    auto old = SelectObject(memory, wallpaperBitmap);
                    // A transparent child asks its parent with a DC already shifted to the parent's origin.
                    BitBlt((HDC)a, 0, 0, r.right, r.bottom, memory, work.left, work.top, SRCCOPY);
                    SelectObject(memory, old);
                    DeleteDC(memory);
                    return 1;
                }
            }
            HBRUSH brush = CreateSolidBrush(RGB(18, 22, 32));
            FillRect((HDC)a, &r, brush);
            DeleteObject(brush);
            return 1;
        }
        case WM_ACTIVATE:
            if (LOWORD(a) != WA_INACTIVE) { // keep the desktop under every window even after a click on it
                if (view) view->UIActivate(SVUIA_ACTIVATE_FOCUS);
                if (!front && !layer) SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            }
            return 0;
        case WM_TIMER:
            if (a == 1) layoutTick();
            return 0;
        case WM_SETFOCUS:
            if (viewWindow) SetFocus(viewWindow);
            return 0;
        case WM_DISPLAYCHANGE:
        case WM_SETTINGCHANGE:
            if (m == WM_DISPLAYCHANGE || a == SPI_SETWORKAREA) layout();
            return 0;
        case WM_DESTROY:
            KillTimer(w, 1);
            saveOnExit();
            if (view) {
                view->UIActivate(SVUIA_DEACTIVATE);
                view->DestroyViewWindow();
                view->Release();
                view = nullptr;
            }
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR commandLine, int) {
    std::wstring args = commandLine ? commandLine : L"";
    hideExplorerIcons = args.find(L"--hide-explorer-icons") != std::wstring::npos;
    solid = args.find(L"--solid") != std::wstring::npos;
    front = args.find(L"--front") != std::wstring::npos; // inspection only: on top of other windows
    debugLog = args.find(L"--debug") != std::wstring::npos;
    noFilter = args.find(L"--nofilter") != std::wstring::npos; // experiment: no ICommDlgBrowser (shows every namespace item)
    layer = args.find(L"--layer") != std::wstring::npos;   // child of Progman: sits where the desktop icons sit, above the wallpaper
    if (args.find(L"--quit") != std::wstring::npos) {
        HWND existing = FindWindowW(ClassName, nullptr);
        if (!existing) existing = FindWindowExW(FindWindowW(L"Progman", nullptr), nullptr, ClassName, nullptr);
        if (existing) PostMessageW(existing, WM_CLOSE, 0, 0);
        return 0;
    }
    OleInitialize(nullptr);
    WNDCLASSW wc{};
    wc.lpfnWndProc = proc;
    wc.hInstance = instance;
    wc.lpszClassName = ClassName;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    auto work = workArea();
    selfTest = args.find(L"--selftest") != std::wstring::npos;
    HWND progman = layer ? FindWindowW(L"Progman", nullptr) : nullptr;
    if (layer && !progman) layer = false;
    if (layer) {
        POINT origin{work.left, work.top};
        ScreenToClient(progman, &origin);
        host = CreateWindowExW(0, ClassName, L"Shellarchy Desktop (prototype)", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, origin.x,
                               origin.y, work.right - work.left, work.bottom - work.top, progman, nullptr, instance, nullptr);
    } else
        host = CreateWindowExW(WS_EX_TOOLWINDOW, ClassName, L"Shellarchy Desktop (prototype)", WS_POPUP | WS_CLIPCHILDREN, work.left,
                               work.top, work.right - work.left, work.bottom - work.top, nullptr, nullptr, instance, nullptr);
    if (!host) return 1;
    if (!createView()) {
        MessageBoxW(nullptr, L"Could not create the shell view of the Desktop folder.", L"desktop-proto", MB_ICONERROR);
        return 2;
    }
    if (hideExplorerIcons && explorerListView() && IsWindowVisible(explorerListView())) {
        toggleExplorerIcons();
        toggledExplorer = true;
    }
    ShowWindow(host, SW_SHOWNOACTIVATE);
    layout();
    SetTimer(host, 1, 400, nullptr);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (toggledExplorer && explorerListView() && !IsWindowVisible(explorerListView())) toggleExplorerIcons();
    OleUninitialize();
    return 0;
}
