// NotNow Desktop (NotNowDesktop.exe): the shell's own desktop, started by the launcher module when `[desktop] own=1`
// (default 0: Explorer keeps the desktop). A window that hosts Explorer's shell view of the Desktop folder (IShellView)
// instead of drawing icons itself: icons, context menus, overlays, rename and file operations come from Windows. The
// window sits in the work area, so it never runs under the panel, and it is colour-keyed, so the real wallpaper (also a
// live one, Wallpaper Engine) shows through and clicks on empty space pass through.
//   NotNowDesktop.exe [--config <ini>] [--parent <pid>]   runs until the parent (the core) ends or WM_CLOSE
//   NotNowDesktop.exe --quit                              closes a running copy (puts Explorer's icons back if none runs)
//   test/inspection flags: --front (topmost), --opaque (still copy of the wallpaper), --solid, --selftest (moves the first
//   icon: layout persistence check), --nofilter (shows every namespace item), --debug (%TEMP%\desktop-proto.log)
// While it runs Explorer's own icon layer is switched off (and back on at exit) so the two do not double up.
//
// Status (19.10.2026, updated 1.11.2026), checked on this PC:
//  works   hosting through IShellBrowser + ICommDlgBrowser filter (only the Desktop folders and the system icons the
//          user switched on), native context menu, double click, wallpaper painted from the Windows settings (fit
//          modes, background colour), work-area placement, Explorer's icon layer hidden and restored, layout kept in
//          %LOCALAPPDATA%\NotNow\desktop-layout.txt (written atomically; read and written through IFolderView2).
//  drag    (1.11.2026) FIXED, two causes. 1) The exe was DPI-unaware: at 150% the drag loop saw virtualized cursor
//          positions and "dropped" on the wrong window (now SetProcessDpiAwarenessContext PerMonitorV2; the real exe
//          has a manifest). 2) DefView registers no IDropTarget in this host (checked: no "OleDropTargetInterface" on the
//          view or list view), so nothing took the drop. The host now registers its own target (DesktopDrop): an icon
//          dragged inside the view moves by the cursor delta (LVN_BEGINDRAG gives the start), other drops are forwarded
//          to the Desktop folder's IDropTarget (copy/move/link like Explorer; forwarded path NOT tested yet).
//          Tested with mouse_event on the real desktop: GlassTab moved by exactly the cursor delta and was saved.
//  wallpaper (1.11.2026) The host is now a colour-keyed layered window (key RGB(0,0,1), default; --opaque = the old still
//          copy): the keyed pixels show whatever lies below, so Wallpaper Engine / any live wallpaper keeps playing and
//          clicks on empty space pass through. Checked on the real desktop with --front over a white page: icons and
//          labels draw, labels get a thin light fringe against a light backdrop (not judged against the real wallpaper).
//          A child of Progman cannot work: Progman has no redirection bitmap on 24H2+ (see wallpaper_host.hpp).
//  Win+D   not tested live (no synthetic keys on the owner's desktop): the 400 ms timer shows the host again when it was
//          hidden/minimized, so the icons come back within 0.4 s.
//  icons   --hide-explorer-icons writes %LOCALAPPDATA%\NotNow\desktop-layout.txt.hidden; any later start or --quit puts
//          Explorer's icons back when that marker exists (a killed run is healed; checked by taskkill + --quit).
//  open    forwarded file drop from other windows, several monitors, label colour on bright wallpapers, build.ps1 + core
//          start/stop + [desktop] config + tests.
//  trace   --debug writes %TEMP%\desktop-proto.log (interfaces DefView asks for, list view messages, drop target spy).
//  failed  --layer (child of Progman with a transparent background): renders as an empty dark surface on this build
//          (Progman is a composition window); kept only to document the attempt.
#include "crash_handler.hpp"
#include "desktop_selection.hpp"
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

static const wchar_t* ClassName = L"NotNow.Desktop";
static bool noFilter = false, solid = false, front = false;
static std::wstring configPath;
static DWORD parentPid = 0;
static bool debugLog = false, keyed = false;
static const COLORREF keyColor = RGB(0, 0, 1); // see --keyed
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
static void spyOnDrops(HWND window);
static void hideExplorerIcons();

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
// IFolderView2 and kept in %LOCALAPPDATA%\NotNow\desktop-layout.txt, one "x|y|parsing name" line per item.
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
    std::wstring dir = std::wstring(base) + L"\\NotNow";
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
            if (debugLog) {
                spyOnDrops(viewWindow);
                spyOnDrops(FindWindowExW(viewWindow, nullptr, L"SysListView32", nullptr));
            }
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
// The box around the work areas of all monitors (one monitor: its work area, so the panel's band stays free). With several
// monitors the icons of all of them live in this one view. Not tried on a real second monitor.
struct WorkBox {
    RECT box{};
    bool empty = true;
};
static RECT workArea() {
    WorkBox work;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR monitor, HDC, LPRECT, LPARAM param) -> BOOL {
            MONITORINFO mi{sizeof(mi)};
            auto* work = (WorkBox*)param;
            if (!GetMonitorInfoW(monitor, &mi)) return TRUE;
            if (work->empty) work->box = mi.rcWork;
            else UnionRect(&work->box, &work->box, &mi.rcWork);
            work->empty = false;
            return TRUE;
        },
        (LPARAM)&work);
    return work.box;
}
static void layout() {
    auto work = workArea();
    SetWindowPos(host, front ? HWND_TOPMOST : HWND_BOTTOM, work.left, work.top, work.right - work.left, work.bottom - work.top,
                 SWP_NOACTIVATE);
    if (viewWindow) MoveWindow(viewWindow, 0, 0, work.right - work.left, work.bottom - work.top, TRUE);
}
static LRESULT CALLBACK spy(HWND w, UINT m, WPARAM a, LPARAM b, UINT_PTR, DWORD_PTR) {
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
// --debug only: sits in front of the view's own drop target and logs what the drag loop delivers.
struct DropSpy : IDropTarget {
    IDropTarget* inner;
    explicit DropSpy(IDropTarget* target) : inner(target) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (id == IID_IUnknown || id == IID_IDropTarget) { *out = this; return S_OK; }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* d, DWORD keys, POINTL pt, DWORD* effect) override {
        HRESULT hr = inner->DragEnter(d, keys, pt, effect);
        logLine(L"DragEnter " + std::to_wstring(pt.x) + L"," + std::to_wstring(pt.y) + L" effect=" + std::to_wstring(*effect) + L" hr=" + std::to_wstring((long)hr));
        return hr;
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD keys, POINTL pt, DWORD* effect) override {
        HRESULT hr = inner->DragOver(keys, pt, effect);
        static int n = 0;
        if (++n % 10 == 0) logLine(L"DragOver " + std::to_wstring(pt.x) + L"," + std::to_wstring(pt.y) + L" effect=" + std::to_wstring(*effect));
        return hr;
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override { logLine(L"DragLeave"); return inner->DragLeave(); }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* d, DWORD keys, POINTL pt, DWORD* effect) override {
        HRESULT hr = inner->Drop(d, keys, pt, effect);
        logLine(L"Drop " + std::to_wstring(pt.x) + L"," + std::to_wstring(pt.y) + L" effect=" + std::to_wstring(*effect) + L" hr=" + std::to_wstring((long)hr));
        return hr;
    }
};
static void spyOnDrops(HWND window) {
    auto target = (IDropTarget*)GetPropW(window, L"OleDropTargetInterface");
    logLine(L"drop target on " + std::to_wstring((long long)window) + L": " + std::to_wstring((long long)target));
    if (!target) return;
    target->AddRef();
    RevokeDragDrop(window);
    RegisterDragDrop(window, new DropSpy(target));
}
// Dropping on the desktop. This host registers no drop target of its own for the view (DefView does not, see the status
// note), so we are the target: an icon dragged inside the view moves by the cursor delta (read from the view's own
// LVN_BEGINDRAG), and anything else (files from other windows) goes to the Desktop folder's own drop target, which
// copies/moves/links them the way Explorer does.
static bool dragFromView = false;
static POINT dragStart{};
static LRESULT CALLBACK notifySubclass(HWND w, UINT m, WPARAM a, LPARAM b, UINT_PTR, DWORD_PTR) {
    if (m == WM_NOTIFY && ((NMHDR*)b)->code == LVN_BEGINDRAG) {
        dragStart = ((NMLISTVIEW*)b)->ptAction;
        dragFromView = true;
        LRESULT result = DefSubclassProc(w, m, a, b); // DefView runs the whole drag loop inside this call
        dragFromView = false;
        return result;
    }
    return DefSubclassProc(w, m, a, b);
}
static void moveSelection(POINT dropScreen) {
    IFolderView2* fv = nullptr;
    HWND list = FindWindowExW(viewWindow, nullptr, L"SysListView32", nullptr);
    if (!view || !list || FAILED(view->QueryInterface(IID_IFolderView2, (void**)&fv))) return;
    POINT drop = dropScreen;
    ScreenToClient(list, &drop);
    POINT delta{drop.x - dragStart.x, drop.y - dragStart.y};
    int count = 0;
    std::vector<PITEMID_CHILD> pidls;
    std::vector<POINT> points;
    if (SUCCEEDED(fv->ItemCount(SVGIO_ALLVIEW, &count)))
        for (int i = 0; i < count; ++i) {
            PITEMID_CHILD pidl = nullptr;
            DWORD state = 0;
            POINT at{};
            if (SUCCEEDED(fv->Item(i, &pidl))) {
                if (SUCCEEDED(fv->GetSelectionState(pidl, &state)) && (state & SVSI_SELECT) && SUCCEEDED(fv->GetItemPosition(pidl, &at))) {
                    pidls.push_back(pidl);
                    points.push_back({at.x + delta.x, at.y + delta.y});
                } else
                    ILFree(pidl);
            }
        }
    if (!pidls.empty())
        fv->SelectAndPositionItems((UINT)pidls.size(), (PCUITEMID_CHILD_ARRAY)pidls.data(), points.data(), SVSI_POSITIONITEM);
    for (auto pidl : pidls) ILFree(pidl);
    fv->Release();
}
struct DesktopDrop : IDropTarget {
    IDropTarget* folder = nullptr; // the Desktop folder's target, created on first use
    bool internal = false;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (id == IID_IUnknown || id == IID_IDropTarget) { *out = this; return S_OK; }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* d, DWORD keys, POINTL pt, DWORD* effect) override {
        internal = dragFromView;
        if (internal) { *effect &= DROPEFFECT_MOVE; return S_OK; }
        if (!folder) {
            IShellFolder* desktop = nullptr;
            if (SUCCEEDED(SHGetDesktopFolder(&desktop))) {
                desktop->CreateViewObject(host, IID_IDropTarget, (void**)&folder);
                desktop->Release();
            }
        }
        if (!folder) { *effect = DROPEFFECT_NONE; return S_OK; }
        return folder->DragEnter(d, keys, pt, effect);
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD keys, POINTL pt, DWORD* effect) override {
        if (internal) { *effect &= DROPEFFECT_MOVE; return S_OK; }
        return folder ? folder->DragOver(keys, pt, effect) : (*effect = DROPEFFECT_NONE, S_OK);
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override { return internal || !folder ? S_OK : folder->DragLeave(); }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* d, DWORD keys, POINTL pt, DWORD* effect) override {
        if (internal) {
            moveSelection({pt.x, pt.y});
            *effect = DROPEFFECT_NONE; // the files stay where they are: tells the source there is nothing to delete
            return S_OK;
        }
        return folder ? folder->Drop(d, keys, pt, effect) : (*effect = DROPEFFECT_NONE, S_OK);
    }
};
static DesktopDrop desktopDrop;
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
    SetWindowSubclass(viewWindow, notifySubclass, 3, 0);
    RegisterDragDrop(host, &desktopDrop);
    if (debugLog) {
        SetWindowSubclass(viewWindow, spy, 1, 0);
        auto list = FindWindowExW(viewWindow, nullptr, L"SysListView32", nullptr);
        if (list) SetWindowSubclass(list, spy, 2, 0);
        spyOnDrops(viewWindow);
        if (list) spyOnDrops(list);
    }
    return true;
}
// Selection for the quick preview and Actions (they run in other processes): the file paths of the selected icons, and a
// request to select one file.
static std::vector<std::wstring> selectedPaths() {
    std::vector<std::wstring> paths;
    IFolderView2* fv = nullptr;
    if (!view || FAILED(view->QueryInterface(IID_IFolderView2, (void**)&fv))) return paths;
    IShellItemArray* items = nullptr;
    DWORD count = 0;
    if (SUCCEEDED(fv->Items(SVGIO_SELECTION, IID_IShellItemArray, (void**)&items)) && items) {
        items->GetCount(&count);
        for (DWORD i = 0; i < count; ++i) {
            IShellItem* item = nullptr;
            PWSTR name = nullptr;
            if (SUCCEEDED(items->GetItemAt(i, &item)) && item) {
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &name)) && name) paths.push_back(name);
                CoTaskMemFree(name);
                item->Release();
            }
        }
        items->Release();
    }
    fv->Release();
    return paths;
}
static bool selectPath(const std::wstring& path) {
    bool done = false;
    PIDLIST_ABSOLUTE full = nullptr;
    if (view && SUCCEEDED(SHParseDisplayName(path.c_str(), nullptr, &full, 0, nullptr)) && full) {
        if (auto child = ILFindLastID(full))
            done = SUCCEEDED(view->SelectItem(child, SVSI_SELECT | SVSI_DESELECTOTHERS | SVSI_ENSUREVISIBLE | SVSI_FOCUSED));
        CoTaskMemFree(full);
    }
    if (!done) return false;
    for (auto& selected : selectedPaths()) // SelectItem says yes also for a file the view has not listed yet
        if (!_wcsicmp(selected.c_str(), path.c_str())) return true;
    return false;
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    switch (m) {
        case WM_ERASEBKGND: {
            RECT r;
            GetClientRect(w, &r);
            if (keyed) { // transparent: colour-key pixels let the live wallpaper of the layer below show and pass clicks through
                HBRUSH key = CreateSolidBrush(keyColor);
                FillRect((HDC)a, &r, key);
                DeleteObject(key);
                return 1;
            }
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
                if (!front) SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            }
            return 0;
        case desktopsel::Query: { // the quick preview / Actions ask what is selected (desktop_selection.hpp)
            auto paths = selectedPaths();
            return desktopsel::write(paths) ? (LRESULT)paths.size() : 0;
        }
        case WM_COPYDATA: {
            auto* data = (COPYDATASTRUCT*)b;
            if (data && data->dwData == desktopsel::SelectData && data->cbData >= sizeof(wchar_t)) {
                std::wstring path((const wchar_t*)data->lpData, data->cbData / sizeof(wchar_t));
                path.resize(wcsnlen(path.c_str(), path.size()));
                return selectPath(path);
            }
            return 0;
        }
        case WM_TIMER:
            if (a == 1) {
                static HANDLE parent = nullptr;
                if (parentPid && !parent) parent = OpenProcess(SYNCHRONIZE, FALSE, parentPid);
                if (parent && WaitForSingleObject(parent, 0) == WAIT_OBJECT_0) { // the core ended: leave and give the icons back
                    DestroyWindow(w);
                    return 0;
                }
                if (!IsWindowVisible(w) || IsIconic(w)) { // Win+D / Show desktop hides ordinary windows: the icons must stay
                    ShowWindow(w, SW_SHOWNOACTIVATE);
                    layout();
                }
                static int ticks = 0;
                if (++ticks % 8 == 0) hideExplorerIcons(); // a restarted Explorer shows its icons again
                layoutTick();
            }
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
            RevokeDragDrop(w);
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
// A marker file says "we switched Explorer's icons off": a run that died halfway is healed by the next start or --quit.
static std::wstring hiddenMarker() { return layoutPath() + L".hidden"; }
static void showExplorerIconsAgain() {
    auto marker = hiddenMarker();
    if (GetFileAttributesW(marker.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    if (explorerListView() && !IsWindowVisible(explorerListView())) toggleExplorerIcons();
    DeleteFileW(marker.c_str());
}
static void hideExplorerIcons() {
    auto list = explorerListView();
    if (!list || !IsWindowVisible(list)) return;
    if (HANDLE marker = CreateFileW(hiddenMarker().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        marker != INVALID_HANDLE_VALUE)
        CloseHandle(marker);
    toggleExplorerIcons();
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR commandLine, int) {
    crash::install(L"NotNowDesktop", &configPath);
    std::wstring args = commandLine ? commandLine : L"";
    int argc = 0;
    if (auto argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
        for (int i = 1; i < argc; ++i) {
            if (!wcscmp(argv[i], L"--config") && i + 1 < argc) configPath = argv[++i];
            else if (!wcscmp(argv[i], L"--parent") && i + 1 < argc) parentPid = (DWORD)_wtoi(argv[++i]);
        }
        LocalFree(argv);
    }
    solid = args.find(L"--solid") != std::wstring::npos;
    front = args.find(L"--front") != std::wstring::npos; // inspection only: on top of other windows
    debugLog = args.find(L"--debug") != std::wstring::npos;
    keyed = args.find(L"--opaque") == std::wstring::npos; // default: colour-keyed layered host, the real (also live) wallpaper shows through; --opaque paints a still copy
    noFilter = args.find(L"--nofilter") != std::wstring::npos; // experiment: no ICommDlgBrowser (shows every namespace item)
    HWND existing = FindWindowW(ClassName, nullptr);
    if (args.find(L"--quit") != std::wstring::npos) {
        if (existing) PostMessageW(existing, WM_CLOSE, 0, 0);
        else showExplorerIconsAgain();
        return 0;
    }
    if (existing) return 0; // one desktop per user session
    // Without this the process is DPI-unaware: the drag loop sees virtualized cursor positions, so an icon dragged at 150%
    // is "dropped" on whatever window lies at the unscaled point and the move never reaches the view.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    OleInitialize(nullptr);
    WNDCLASSW wc{};
    wc.lpfnWndProc = proc;
    wc.hInstance = instance;
    wc.lpszClassName = ClassName;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    auto work = workArea();
    selfTest = args.find(L"--selftest") != std::wstring::npos;
    host = CreateWindowExW(WS_EX_TOOLWINDOW | (keyed ? WS_EX_LAYERED : 0), ClassName, L"NotNow Desktop", WS_POPUP | WS_CLIPCHILDREN, work.left,
                           work.top, work.right - work.left, work.bottom - work.top, nullptr, nullptr, instance, nullptr);
    if (!host) return 1;
    if (keyed) SetLayeredWindowAttributes(host, keyColor, 0, LWA_COLORKEY);
    SetPropW(host, L"NotNow.Overlay", (HANDLE)1); // a window the size of the work area is no fullscreen game (coveringWindow)
    if (!createView()) return 2; // no view: Explorer's own icons stay, nothing was hidden yet
    showExplorerIconsAgain();
    hideExplorerIcons();
    ShowWindow(host, SW_SHOWNOACTIVATE);
    layout();
    SetTimer(host, 1, 400, nullptr);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    showExplorerIconsAgain();
    OleUninitialize();
    return 0;
}
