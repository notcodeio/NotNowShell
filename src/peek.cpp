#include <winsock2.h>
#include "common.hpp"
#include "paths.hpp"
#include "config_transaction.hpp"
#include "strings.hpp"
#include "ui_kit.hpp"
#include "ui_slider.hpp"
#include "vsync.hpp"
#include "peek_model.hpp"
#include "files_preview.hpp"
#include "pdf_render.hpp"
#include "archive_read.hpp"
#include "peek_media.hpp"
#include "flyout_frame.hpp"
#include "crash_handler.hpp"
#include <exdisp.h>
#include <shellapi.h>
#include <shlguid.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wincodec.h>
#include <mutex>
#include <thread>
// Quick preview (Space on a file; `[peek]` in the INI). One exe, one window, written on top of Windows APIs only:
//   NotNowPeek.exe --path <file or folder>
//   NotNowPeek.exe --explorer --hwnd <window> --focus <control>  the Space key in Windows Explorer / on the desktop (the launcher
//                                                                   module's keyboard hook starts it; the selected item is asked
//                                                                   from the shell window it names)
// Pictures (WIC), text and code (first 64 KB, light colouring), folders (their content), and everything else (PDF, video, Office,
// archives ...) as the picture the Windows shell makes for the file. Left / Right step through the files next to it, Enter opens
// it, Space or Esc leaves. A second start with the same file closes the window, with another one switches to it.
static std::wstring configPath;
static const wchar_t* PeekClass = L"NotNow.Peek";
enum : UINT { WM_LOADED = WM_APP + 4, WM_MEDIA = WM_APP + 5 };
enum : UINT_PTR { AnimTimer = 1 };
using peek::Kind;
struct Entry {
    std::wstring name;
    bool dir = false;
    unsigned long long size = 0;
};
struct Content {
    Kind kind = Kind::Other;
    std::wstring path, name, meta, note;
    bool failed = false, thumbnail = false, truncated = false;
    UINT32 page = 0, pages = 0; // a PDF: the page shown and how many there are
    std::vector<uint32_t> pixels;
    int width = 0, height = 0;
    std::vector<std::wstring> lines;
    std::vector<std::vector<peek::Span>> spans;
    std::vector<Entry> entries;
};
static HWND window, explorerWindow, explorerFocus, ownerFiles; // the file manager window the preview follows (Explorer: top-level and list; Files: its window)
static bool firstShow = true;
static void followInFileManager(const std::wstring& path);
static ui::Style style;
static render::Device device;
static render::HwndTarget target;
static render::BitmapOwner pictureOwner;
static ID2D1Bitmap* picture = nullptr;
static flyouts::Placement placement;
static flyouts::Shown frameShown;
static vsync::Pump frames;
static ui::Press press;
static int dpi = 96, panelWidth = 0, panelHeight = 0;
static bool closing = false, activated = false, openHot = false, playHot = false;
static double openedAt = 0, closingAt = 0, lastTick = 0;
static float openAmount = 0.f, contentAmount = 1.f;
static float pinAmount = 0.f, playAmount = 0.f, muteAmount = 0.f;
static float maxAmount = 0.f, closeAmount = 0.f, rotateAmount = 0.f;
static bool pinHot = false, maxHot = false, closeHot = false, rotateHot = false;
static bool muteHot = false, seekHot = false, volumeHot = false;
static int rotationAngle = 0;
static ui::SliderState seekState, volumeState;
static Content content;
static peekmedia::Player player;
static bool mediaPending = false, mediaFailed = false, seekDrag = false, volumeDrag = false;
static std::wstring currentPath, pendingPath;
static std::vector<peek::Neighbour> neighbours;
static int neighbourIndex = -1;
struct LoadState {
    std::mutex lock;
    Content ready;
    bool haveReady = false;
    unsigned long long generation = 0;
    std::atomic<bool> stopping{false};
};
static LoadState& loadState() {
    static auto* state = new LoadState();
    return *state;
}
static int scrollLine = 0, scrollRow = 0;
static double zoom = 1.0;
static float panX = 0.f, panY = 0.f;
static POINT dragFrom{};
static bool dragging = false;
static bool pinned = false, sizing = false, maximized = false;
static RECT restoreRect{};
static int px(int n) { return MulDiv(n, dpi, 96); }
static double nowMs() { return vsync::nowMs(); }
constexpr int HeaderH = 32;
static bool russian() { return tr::russian(); }
static std::wstring either(const wchar_t* english, const wchar_t* russianText) { return tr::pick(english, russianText); }
static float openVisibility() { return ui::popupVisible(openedAt, closingAt, closing, nowMs()); }
static void wake() {
    if (!frames.running()) frames.start(window, WM_TIMER, AnimTimer);
    frames.enable(true);
}
static void startClose() {
    if (closing) return;
    closing = true;
    closingAt = nowMs();
    wake();
}
static void applyGeometry() {
    float visible = openVisibility();
    frameShown.apply(window, flyouts::frame(placement, visible, panelWidth, panelHeight, panelHeight, dpi), visible, true);
}
static UINT closeKey = VK_SPACE; // the key of `[keys] peek` closes the window too (when it is a plain key)
static std::wstring defaultAppName(const std::wstring& path) {
    auto ext = peek::extension(path);
    if (ext.empty()) return L"";
    typedef HRESULT (WINAPI *AssocQueryStringW_fn)(DWORD, DWORD, LPCWSTR, LPCWSTR, LPWSTR, DWORD*);
    static auto fn = (AssocQueryStringW_fn)GetProcAddress(GetModuleHandleW(L"shlwapi.dll") ? GetModuleHandleW(L"shlwapi.dll") : LoadLibraryW(L"shlwapi.dll"), "AssocQueryStringW");
    if (!fn) return L"";
    wchar_t name[256]{};
    DWORD len = 256;
    if (SUCCEEDED(fn(0, 4, ext.c_str(), nullptr, name, &len)) && len > 0) {
        return name;
    }
    return L"";
}
static RECT closeRect() {
    int w = px(45);
    return RECT{panelWidth - w, 0, panelWidth, px(HeaderH)};
}
static RECT maxRect() {
    auto c = closeRect();
    int w = px(45);
    return RECT{c.left - w, 0, c.left, px(HeaderH)};
}
static RECT openRect() {
    auto m = maxRect();
    auto app = defaultAppName(currentPath);
    int h = px(24);
    int top = (px(HeaderH) - h) / 2;
    if (panelWidth >= px(520) && !app.empty()) {
        int maxTextW = px(120);
        int w = std::min(px(32) + (int)(app.size() * px(7)), maxTextW + px(32));
        return RECT{m.left - px(6) - w, top, m.left - px(6), top + h};
    }
    int w = px(36);
    return RECT{m.left - px(4) - w, top, m.left - px(4), top + h};
}
static RECT pinRect() {
    int w = px(36), h = px(24);
    int top = (px(HeaderH) - h) / 2;
    return RECT{px(6), top, px(6) + w, top + h};
}
static RECT rotateRect() {
    if (content.kind != Kind::Image && content.kind != Kind::Media) return RECT{0, 0, 0, 0};
    auto pin = pinRect();
    int w = px(36), h = px(24);
    int top = (px(HeaderH) - h) / 2;
    int left = pin.right + px(4);
    return RECT{left, top, left + w, top + h};
}
static RECT titleRect() {
    auto pin = pinRect();
    auto rot = rotateRect();
    auto open = openRect();
    int leftBound = (rot.right > rot.left ? rot.right : pin.right) + px(8);
    int rightBound = open.left - px(8);
    int midX = panelWidth / 2;
    int avail = std::min(midX - leftBound, rightBound - midX);
    if (avail > px(30)) {
        return RECT{midX - avail, 0, midX + avail, px(HeaderH)};
    }
    return RECT{leftBound, 0, std::max(leftBound, rightBound), px(HeaderH)};
}
static void fitToContent(bool force = false);
static void rotateBy(int delta) {
    if (content.kind != Kind::Image && content.kind != Kind::Media) return;
    rotationAngle = (rotationAngle + delta) % 360;
    if (rotationAngle < 0) rotationAngle += 360;
    panX = panY = 0.f;
    fitToContent(true);
    wake();
    InvalidateRect(window, nullptr, FALSE);
}
static void setPinned(bool on) {
    pinned = on;
    if (on) SetPropW(window, L"NotNow.PeekPinned", (HANDLE)1);
    else RemovePropW(window, L"NotNow.PeekPinned");
}
static void toggleMaximize() {
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY), &mi)) return;
    if (!maximized) {
        restoreRect = RECT{placement.x, placement.y, placement.x + panelWidth, placement.y + panelHeight};
        placement.x = mi.rcWork.left;
        placement.y = mi.rcWork.top;
        panelWidth = mi.rcWork.right - mi.rcWork.left;
        panelHeight = mi.rcWork.bottom - mi.rcWork.top;
        maximized = true;
    } else {
        placement.x = restoreRect.left;
        placement.y = restoreRect.top;
        panelWidth = std::max(px(400), (int)(restoreRect.right - restoreRect.left));
        panelHeight = std::max(px(220), (int)(restoreRect.bottom - restoreRect.top));
        maximized = false;
    }
    frameShown = flyouts::Shown{};
    applyGeometry();
    InvalidateRect(window, nullptr, FALSE);
}
static RECT bodyRect() { return RECT{0, px(HeaderH), panelWidth, panelHeight}; }
#include "peek_load.hpp"
#include "peek_draw.hpp"
#include "peek_input.hpp"
// ---- Windows Explorer ------------------------------------------------------------------------------------------------------
static std::wstring firstSelected(IShellView* view) {
    std::wstring path;
    IFolderView* folder = nullptr;
    if (FAILED(view->QueryInterface(IID_PPV_ARGS(&folder)))) return path;
    IShellItemArray* items = nullptr;
    if (SUCCEEDED(folder->Items(SVGIO_SELECTION, IID_PPV_ARGS(&items))) && items) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(items->GetItemAt(0, &item)) && item) {
            PWSTR name = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &name)) && name) path = name;
            CoTaskMemFree(name);
            item->Release();
        }
        items->Release();
    }
    folder->Release();
    return path;
}
static std::wstring viewSelection(IDispatch* dispatch, HWND focus) {
    std::wstring path;
    IServiceProvider* services = nullptr;
    if (FAILED(dispatch->QueryInterface(IID_PPV_ARGS(&services)))) return path;
    IShellBrowser* browser = nullptr;
    if (SUCCEEDED(services->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser))) && browser) {
        IShellView* view = nullptr;
        if (SUCCEEDED(browser->QueryActiveShellView(&view)) && view) {
            HWND viewWindow = nullptr;
            // Tabs of one Explorer window share its top-level window: the tab that owns the focused control is the one.
            if (SUCCEEDED(view->GetWindow(&viewWindow)) && viewWindow && (viewWindow == focus || IsChild(viewWindow, focus))) path = firstSelected(view);
            view->Release();
        }
        browser->Release();
    }
    services->Release();
    return path;
}
static std::wstring explorerSelection(HWND top, HWND focus) {
    std::wstring path;
    IShellWindows* shell = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&shell)))) return path;
    wchar_t cls[64]{};
    GetClassNameW(top, cls, 64);
    if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW")) { // the desktop
        VARIANT location, root;
        VariantInit(&location);
        VariantInit(&root);
        location.vt = VT_I4;
        location.lVal = CSIDL_DESKTOP;
        long found = 0;
        IDispatch* dispatch = nullptr;
        if (SUCCEEDED(shell->FindWindowSW(&location, &root, SWC_DESKTOP, &found, SWFO_NEEDDISPATCH, &dispatch)) && dispatch) {
            path = viewSelection(dispatch, focus);
            dispatch->Release();
        }
    } else {
        long count = 0;
        shell->get_Count(&count);
        for (long i = 0; i < count && path.empty(); ++i) {
            VARIANT index;
            VariantInit(&index);
            index.vt = VT_I4;
            index.lVal = i;
            IDispatch* dispatch = nullptr;
            if (FAILED(shell->Item(index, &dispatch)) || !dispatch) continue;
            IWebBrowser2* browser = nullptr;
            if (SUCCEEDED(dispatch->QueryInterface(IID_PPV_ARGS(&browser)))) {
                SHANDLE_PTR handle = 0;
                if (SUCCEEDED(browser->get_HWND(&handle)) && (HWND)handle == top) path = viewSelection(dispatch, focus);
                browser->Release();
            }
            dispatch->Release();
        }
    }
    shell->Release();
    return path;
}
// The file manager follows the preview: the item that is shown is selected there, so closing the preview leaves the selection where
// the user browsed to. Explorer is asked on a thread of its own (a stalled Explorer must not stall the preview).
static void selectInExplorer(HWND top, HWND focus, std::wstring path) {
    auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IShellWindows* shell = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&shell)))) {
        auto trySelect = [&](IDispatch* dispatch) {
            IServiceProvider* services = nullptr;
            bool done = false;
            if (SUCCEEDED(dispatch->QueryInterface(IID_PPV_ARGS(&services)))) {
                IShellBrowser* browser = nullptr;
                if (SUCCEEDED(services->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser))) && browser) {
                    IShellView* view = nullptr;
                    HWND viewWindow = nullptr;
                    if (SUCCEEDED(browser->QueryActiveShellView(&view)) && view) {
                        if (SUCCEEDED(view->GetWindow(&viewWindow)) && viewWindow && (viewWindow == focus || IsChild(viewWindow, focus))) {
                            PIDLIST_ABSOLUTE full = nullptr;
                            if (SUCCEEDED(SHParseDisplayName(path.c_str(), nullptr, &full, 0, nullptr)) && full) {
                                if (auto child = ILFindLastID(full))
                                    done = SUCCEEDED(view->SelectItem(child, SVSI_SELECT | SVSI_DESELECTOTHERS | SVSI_ENSUREVISIBLE | SVSI_FOCUSED));
                                CoTaskMemFree(full);
                            }
                        }
                        view->Release();
                    }
                    browser->Release();
                }
                services->Release();
            }
            return done;
        };
        wchar_t cls[64]{};
        GetClassNameW(top, cls, 64);
        if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW")) {
            VARIANT location, root;
            VariantInit(&location);
            VariantInit(&root);
            location.vt = VT_I4;
            location.lVal = CSIDL_DESKTOP;
            long found = 0;
            IDispatch* dispatch = nullptr;
            if (SUCCEEDED(shell->FindWindowSW(&location, &root, SWC_DESKTOP, &found, SWFO_NEEDDISPATCH, &dispatch)) && dispatch) {
                trySelect(dispatch);
                dispatch->Release();
            }
        } else {
            long count = 0;
            shell->get_Count(&count);
            for (long i = 0; i < count; ++i) {
                VARIANT index;
                VariantInit(&index);
                index.vt = VT_I4;
                index.lVal = i;
                IDispatch* dispatch = nullptr;
                if (FAILED(shell->Item(index, &dispatch)) || !dispatch) continue;
                bool done = false;
                IWebBrowser2* browser = nullptr;
                if (SUCCEEDED(dispatch->QueryInterface(IID_PPV_ARGS(&browser)))) {
                    SHANDLE_PTR handle = 0;
                    if (SUCCEEDED(browser->get_HWND(&handle)) && (HWND)handle == top) done = trySelect(dispatch);
                    browser->Release();
                }
                dispatch->Release();
                if (done) break;
            }
        }
        shell->Release();
    }
    if (SUCCEEDED(com)) CoUninitialize();
}
static void followInFileManager(const std::wstring& path) {
    if (firstShow) {
        firstShow = false; // the file that was asked for is already the selected one
        return;
    }
    if (ownerFiles && IsWindow(ownerFiles)) {
        COPYDATASTRUCT data{0x4B454550 /* "PEEK" */, (DWORD)((path.size() + 1) * sizeof(wchar_t)), (PVOID)path.c_str()};
        DWORD_PTR result = 0;
        SendMessageTimeoutW(ownerFiles, WM_COPYDATA, (WPARAM)window, (LPARAM)&data, SMTO_ABORTIFHUNG, 300, &result);
    } else if (explorerWindow && IsWindow(explorerWindow)) {
        std::thread(selectInExplorer, explorerWindow, explorerFocus ? explorerFocus : explorerWindow, path).detach();
    }
}
static bool sendToOpenWindow(const std::wstring& path) {
    HWND open = nullptr;
    for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, PeekClass, nullptr)) != nullptr;)
        if (!GetPropW(w, L"NotNow.PeekPinned")) {
            open = w;
            break;
        }
    if (!open) return false;
    COPYDATASTRUCT data{1, (DWORD)((path.size() + 1) * sizeof(wchar_t)), (PVOID)path.c_str()};
    // never a plain SendMessage: a busy or hung viewer would hold this process (the hotkey) for seconds; on a timeout a new window opens
    DWORD_PTR result = 0;
    return SendMessageTimeoutW(open, WM_COPYDATA, 0, (LPARAM)&data, SMTO_ABORTIFHUNG | SMTO_NORMAL, 400, &result) != 0;
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    crash::install(L"NotNowPeek", &configPath);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t path[32768];
    GetModuleFileNameW(nullptr, path, 32768);
    configPath = path;
    configPath.resize(configPath.find_last_of(L"\\/"));
    configPath += L"\\notnow.ini";
    std::wstring file;
    bool fromExplorer = false;
    HWND top = nullptr, focus = nullptr;
    int argc = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (args) {
        for (int i = 1; i < argc; ++i) {
            if (!wcscmp(args[i], L"--config") && i + 1 < argc) configPath = args[++i];
            else if (!wcscmp(args[i], L"--path") && i + 1 < argc) file = args[++i];
            else if (!wcscmp(args[i], L"--explorer")) fromExplorer = true;
            else if (!wcscmp(args[i], L"--owner") && i + 1 < argc) ownerFiles = (HWND)(UINT_PTR)_wcstoui64(args[++i], nullptr, 10);
            else if (!wcscmp(args[i], L"--hwnd") && i + 1 < argc) top = (HWND)(UINT_PTR)_wcstoui64(args[++i], nullptr, 10);
            else if (!wcscmp(args[i], L"--focus") && i + 1 < argc) focus = (HWND)(UINT_PTR)_wcstoui64(args[++i], nullptr, 10);
        }
        LocalFree(args);
    }
    crash::testFault();
    if (fromExplorer) {
        if (!top || !IsWindow(top)) return 0;
        file = explorerSelection(top, focus ? focus : top);
        explorerWindow = top;
        explorerFocus = focus;
    }
    if (file.empty()) {
        if (fromExplorer) {
            for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, PeekClass, nullptr)) != nullptr;) {
                if (!GetPropW(w, L"NotNow.PeekPinned")) {
                    PostMessageW(w, WM_CLOSE, 0, 0);
                    break;
                }
            }
        }
        if (SUCCEEDED(com)) CoUninitialize();
        return 0; // nothing is selected
    }
    if (sendToOpenWindow(file)) {
        if (SUCCEEDED(com)) CoUninitialize();
        return 0;
    }
    tr::setLanguage(ini(configPath.c_str(), L"ui", L"language", L"auto"));
    {
        UINT mods = 0, vk = 0;
        if (parseHotkey(ini(configPath.c_str(), L"keys", L"peek", L"Space"), mods, vk) && (mods & ~(UINT)MOD_NOREPEAT) == 0) closeKey = vk;
    }
    target.software = true;
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = PeekClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)); // the program's own icon in the title bar, taskbar and Alt+Tab
    RegisterClassW(&wc);
    // Made on the monitor of the file manager, so the window's scale is that monitor's and not the primary one's.
    MONITORINFO home{sizeof(home)};
    GetMonitorInfoW(MonitorFromWindow(explorerWindow ? explorerWindow : GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY), &home);
    window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED, PeekClass,
                             tr::pick(L"NotNow Shell — preview", L"NotNow Shell — предпросмотр"), WS_POPUP | WS_THICKFRAME, home.rcMonitor.left, home.rcMonitor.top, 100, 100, nullptr, nullptr, instance, nullptr);
    if (!window) {
        if (SUCCEEDED(com)) CoUninitialize();
        return 1;
    }
    dpi = GetDpiForWindow(window);
    style.init(configPath.c_str(), dpi);
    panelWidth = px(700);
    panelHeight = px(540);
    {
        // the size the user last gave the window, and the volume they last chose
        int savedW = (int)GetPrivateProfileIntW(L"peek", L"width", 700, configPath.c_str()), savedH = (int)GetPrivateProfileIntW(L"peek", L"height", 540, configPath.c_str());
        panelWidth = px(std::clamp(savedW, 480, 4000));
        panelHeight = px(std::clamp(savedH, 340, 3000));
        player.setVolume(GetPrivateProfileIntW(L"peek", L"volume", 80, configPath.c_str()) / 100.0);
        player.setMuted(GetPrivateProfileIntW(L"peek", L"muted", 0, configPath.c_str()) != 0);
    }
    DWORD corner = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(window, 33, &corner, sizeof(corner));
    COLORREF border = ui::blend(style.bg, style.fg, (int)(ui::alpha::Border * 100));
    DwmSetWindowAttribute(window, 34, &border, sizeof(border));
    // in the middle of the monitor the file manager is on
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(explorerWindow ? explorerWindow : GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY), &mi);
    panelWidth = std::min<int>(panelWidth, (int)(mi.rcWork.right - mi.rcWork.left) - px(24));
    panelHeight = std::min<int>(panelHeight, (int)(mi.rcWork.bottom - mi.rcWork.top) - px(24));
    placement.anchoredTop = true;
    placement.x = mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - panelWidth) / 2;
    placement.y = mi.rcWork.top + std::max<int>(px(12), ((mi.rcWork.bottom - mi.rcWork.top) - panelHeight) / 2);
    content.path = file;
    content.name = peek::leaf(file);
    show(file);
    content = load(file, 0);
    fitToContent(true);
    openedAt = nowMs();
    applyGeometry();
    ShowWindow(window, SW_SHOWNA);
    SetForegroundWindow(window);
    wake();
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    loadState().stopping = true;
    if (SUCCEEDED(com)) CoUninitialize();
    return 0;
}
