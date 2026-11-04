#include "files_model.hpp"
#include "paths.hpp"
#include "ui_files.hpp"
#include "ui_menu.hpp"
#include "ui_notice.hpp"
#include "ui_tooltip.hpp"
#include "files_preview.hpp"
#include "files_watch.hpp"
#include "files_recycle.hpp"
#include "files_dialog.hpp"
#include "files_dnd.hpp"
#include <commctrl.h>
#include <uxtheme.h>
#include <array>
#include <cstring>
#include <map>
#include <memory>
static HWND window, address, list, search;
static Theme theme;
static ui::Style style;
static render::Device device;
static render::HwndTarget target, listTarget;
static ui::Tooltip tooltip;
static filepreview::Worker previewWorker;
static filepreview::Result preview;
static std::wstring previewPath;
static ID2D1Bitmap* previewBitmap = nullptr;
static ID2D1RenderTarget* previewTarget = nullptr;
static IDWriteTextLayout* previewText = nullptr;
static float previewTextWidth = 0, previewScroll = 0, previewScrollLimit = 0;
static RECT previewBounds{};
static bool previewStarted = false;
static HIMAGELIST gridImages = nullptr;
static bool gridView = false;
constexpr UINT PreviewReady = WM_APP + 84, ListReady = WM_APP + 85, DirChanged = WM_APP + 86, DirGone = WM_APP + 87;
constexpr UINT ThemeChanged = WM_APP + 88, ThemeGone = WM_APP + 89, BinChanged = WM_APP + 90, BinCount = WM_APP + 91,
               DropReady = WM_APP + 92;
// The recycle bin is a place of its own (`recycle::Location` as the path); its contents come from the shell.
static ULONG binNotify = 0;
static ULONGLONG binItems = 0, binBytes = 0;
static bool binKnown = false;
static int savedSort = 0;
static bool savedDescending = false;
static bool inBin();
constexpr UINT_PTR LoadingTimer = 41, RefreshTimer = 42, ThemeTimer = 43, BinTimer = 44;
static fileui::Layout layout;
// `directory` is the folder on screen; a tab's `path` is where it is going (the same once its listing arrived).
static std::wstring directory, configPath, profileFolder;
static std::vector<files::Entry> entries, contents;
static bool inBin() { return recycle::is(directory); }
// What the list looked like, to put it back after a re-read: selection and focus by name, scroll position.
struct View {
    bool given = false;
    std::vector<std::wstring> selection;
    std::wstring focus;
    int focusIndex = -1, top = 0, originY = 0;
};
struct Tab {
    std::wstring path, query;
    std::vector<std::wstring> back, forward;
    View view;
};
enum class Visit { Push, Back, Forward, Stay };
// The newest listing request. History moves when a request is made (so quick clicks build on each other), and the
// state from just before it is kept here so a failed request can put the history back.
struct Pending {
    Visit visit = Visit::Stay;
    View view;
    bool rename = false, initial = false, focus = true;
    std::vector<std::wstring> back, forward;
    std::wstring intended;
};
static Pending pending;
static bool loadingShown = false, menuOpen = false;
static ULONGLONG changeFirst = 0;
static fileswatch::Watcher watcher;
struct Place {
    std::wstring label, path;
    fileui::Icon icon;
    bool drive = false;
    ULONGLONG free = 0, total = 0;
};
struct Hit { RECT box; int command; };
static std::vector<Tab> tabs(1);
static std::vector<Place> places;
static int sidebarScroll = 0;      // pixels the sidebar list is scrolled by (the wheel over it)
static int sidebarContentEnd = 0;  // pixels: where the list ends, measured by the last paint
static RECT sidebarView{};         // the visible part of the list, in client pixels
static std::vector<Hit> hits;
static std::vector<std::wstring> breadcrumbPaths;
static size_t activeTab = 0;
static bool hidden = false, details = true, addressEditing = false, refreshing = false;
static int sortColumn = 0;
static bool descending = false;
static int dpi = 96;
static int hoverCommand = 0, pressedCommand = 0, hoveredRow = -1;
static int dropRow = -1, dropCommand = 0; // the folder row / the sidebar place (a command id) a drag is over
struct DropJob {
    std::vector<std::wstring> paths;
    std::wstring folder;
    bool move;
};
// The list scrollbar is our own: the native one is pushed out of sight (the list is wider than what shows) and a thin thumb is drawn instead.
constexpr int ScrollHot = 899;
static bool scrollHot = false, scrollDrag = false;
static int scrollGrab = 0; // where inside the thumb the mouse took it
static int nativeBarWidth() { return GetSystemMetrics(SM_CXVSCROLL); }
static ui::Press commandPress; // smooth press (ui::press rule) of the toolbar, sidebar and banner buttons; pressedCommand is the logic
static std::map<int, float> hoverAmounts;
static double lastFrame = 0;
static vsync::Pump frames; // hover fades at the display refresh rate (a 15 ms timer is capped at 64 Hz)
static WNDPROC originalListProc;
enum {
    Address = 10,
    List = 11,
    Back = 100,
    Up,
    Refresh,
    Copy,
    Cut,
    Paste,
    NewFolder,
    Rename,
    Delete,
    ShowHidden,
    Open,
    SelectAll,
    Forward, NewTab, CloseTab, FocusPath, FocusSearch, ToggleDetails, Sort, More,
    Minimize, Maximize, ExitFiles, RecycleView, ToggleGrid, ViewList, ViewGrid,
    CopyPath, Properties, // 127, 128
    Restore, DeleteForever, EmptyBin, OpenOrigin, // 129..132 (recycle bin; DeleteForever is also Shift+Del)
    OpenTerminal, // 133: NotNow Terminal in the folder on screen (or the selected folder)
    PlaceBase = 200, TabBase = 500, TabCloseBase = 600, CrumbBase = 700,
    SortBase = 800
};
static void arrange();
static void paint();
static void paintList();
static void updateDetails();
static void navigate(std::wstring path, Visit visit = Visit::Push, View view = {}, bool focus = true, bool rename = false,
                     bool initial = false);
static void showMenu(POINT point, bool sorting = false, bool viewMenu = false);
static void startRename(int index);
static void setView(bool grid);
static View captureView() {
    View view;
    view.given = true;
    for (int index = -1; (index = ListView_GetNextItem(list, index, LVNI_SELECTED)) != -1;)
        if (index < (int)entries.size()) view.selection.push_back(entries[index].name);
    int focused = ListView_GetNextItem(list, -1, LVNI_FOCUSED);
    if (focused >= 0 && focused < (int)entries.size()) {
        view.focus = entries[focused].name;
        view.focusIndex = focused;
    }
    view.top = ListView_GetTopIndex(list);
    POINT origin{};
    if (gridView && ListView_GetOrigin(list, &origin)) view.originY = origin.y;
    return view;
}
static void restoreView(const View& view) {
    int focused = -1;
    for (size_t index = 0; index < entries.size(); ++index) {
        if (std::find(view.selection.begin(), view.selection.end(), entries[index].name) != view.selection.end())
            ListView_SetItemState(list, (int)index, LVIS_SELECTED, LVIS_SELECTED);
        if (!view.focus.empty() && entries[index].name == view.focus) focused = (int)index;
    }
    // The focused item went away (deleted outside): keep the focus where it was, as Explorer does.
    if (focused < 0 && view.focusIndex >= 0 && !entries.empty()) focused = std::min(view.focusIndex, (int)entries.size() - 1);
    if (focused < 0) focused = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    if (focused >= 0) ListView_SetItemState(list, focused, LVIS_FOCUSED, LVIS_FOCUSED);
    if (entries.empty()) return;
    if (gridView) {
        POINT origin{};
        if (ListView_GetOrigin(list, &origin) && view.originY != origin.y) ListView_Scroll(list, 0, view.originY - origin.y);
    } else if (view.top > 0) {
        RECT row{};
        int now = ListView_GetTopIndex(list);
        if (ListView_GetItemRect(list, 0, &row, LVIR_BOUNDS) && row.bottom > row.top && now != view.top)
            ListView_Scroll(list, 0, (view.top - now) * (row.bottom - row.top));
    }
}
static void saveTab() {
    tabs[activeTab].view = captureView();
}
static void switchTab(size_t index) {
    if (index == activeTab || index >= tabs.size()) return;
    saveTab();
    activeTab = index;
    SetWindowTextW(search, tabs[index].query.c_str());
    navigate(tabs[index].path, Visit::Stay, tabs[index].view);
}
static std::wstring lower(std::wstring value) {
    if (!value.empty()) CharLowerBuffW(value.data(), (DWORD)value.size());
    return value;
}
static int px(int n);
// The recycle bin's columns in list pixels: the right edges of name, "from" and "deleted" (size takes the rest).
static std::array<int, 3> binColumns(int width) {
    int size = px(96), when = px(150), from = std::clamp(width * 3 / 10, px(140), px(280));
    int name = std::max(px(160), width - size - when - from);
    return {name, name + from, name + from + when};
}
// Hidden items and dot-named ones (.config, .cache: hidden by convention) are drawn at reduced ink.
static D2D1_COLOR_F faded(const files::Entry& entry, D2D1_COLOR_F ink) {
    if ((entry.attributes & FILE_ATTRIBUTE_HIDDEN) || (!entry.name.empty() && entry.name[0] == L'.')) ink.a *= .55f;
    return ink;
}
static float hoverAmount(int command) {
    auto found = hoverAmounts.find(command);
    return found == hoverAmounts.end() ? 0.f : found->second;
}
constexpr int BannerYes = 190, BannerNo = 191;
// Status-bar message instead of native message boxes: an error line, or the delete confirmation (paths pending).
static std::wstring banner;
static std::vector<std::wstring> bannerPaths;
static std::wstring renamedTo; // the next Refresh selects this name (set by an inline rename)
static int px(int n) {
    return MulDiv(n, dpi, 96);
}
static void error(const wchar_t* action, DWORD code = GetLastError()) {
    wchar_t* description = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                   code, 0, (wchar_t*)&description, 0, nullptr);
    auto message = std::wstring(action) + L"\n" + (description ? description : tr::get(tr::FilesUnavailable));
    if (description) LocalFree(description);
    banner = message;
    for (auto& letter : banner)
        if (letter == 10 || letter == 13) letter = L' ';
    while (!banner.empty() && banner.back() == L' ') banner.pop_back();
    bannerPaths.clear();
    InvalidateRect(window, nullptr, FALSE);
}
#include "files_nav.hpp"
#include "files_ops.hpp"
#include "files_actions.hpp"
#include "files_list.hpp"
#include "files_menus.hpp"
#include "files_draw.hpp"
#include "files_input.hpp"
static int runFiles(HINSTANCE instance, const std::wstring& initialFolder = L"") {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    OleInitialize(nullptr); // COM for this thread plus the drag and drop of files
    wchar_t executable[32768]{}, profile[32768]{};
    GetModuleFileNameW(nullptr, executable, 32768);
    configPath = executable;
    configPath.resize(configPath.find_last_of(L"\\/"));
    configPath += L"\\notnow.ini";
    GetEnvironmentVariableW(L"USERPROFILE", profile, 32768);
    std::wstring initial = profile;
    profileFolder = profile;
    int count = 0;
    auto arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    if (arguments) {
        for (int index = 1; index < count; ++index)
            if (!wcscmp(arguments[index], L"--config") && index + 1 < count) configPath = arguments[++index];
            else initial = arguments[index];
        LocalFree(arguments);
    }
    if (!paths::prepareStandalone(configPath)) return 15;
    if (!initialFolder.empty()) initial = initialFolder;
    tr::setLanguage(ini(configPath.c_str(), L"ui", L"language", L"auto"));
    if (!device.factories()) { OleUninitialize(); return 2; }
    launchFailureNotice = [](const std::wstring& text) { return ui::notice(configPath.c_str(), nullptr, text, tr::pick(L"OK", L"ОК")), true; };
    SHSetInstanceExplorer(&processReference);
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&controls);
    dpi = GetDpiForSystem();
    style.init(configPath.c_str(), dpi); style.text = ui::font::Percent / 100.f; // Files draws with literal sizes: textScale applies here
    theme.init(configPath.c_str(), dpi);
    WNDCLASSW windowClass{};
    windowClass.hInstance = instance;
    windowClass.lpfnWndProc = proc;
    windowClass.lpszClassName = L"NotNow.Files";
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.style = CS_DBLCLKS;
    windowClass.hbrBackground = CreateSolidBrush(color(configPath.c_str(), L"background", L"181B24")); // never a flash of the wrong colour behind unpainted areas
    windowClass.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)); // the program's own icon in the title bar, taskbar and Alt+Tab
    RegisterClassW(&windowClass);
    MONITORINFO monitor{sizeof(monitor)};
    POINT pointer{}; GetCursorPos(&pointer);
    GetMonitorInfoW(MonitorFromPoint(pointer, MONITOR_DEFAULTTONEAREST), &monitor);
    window = CreateWindowExW(0, windowClass.lpszClassName, L"NotNow Files", WS_POPUP | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_CLIPCHILDREN, // WS_POPUP: an overlapped window always gets WS_CAPTION from the system, and DWM then paints a title row over the custom one
                             monitor.rcWork.left + px(24), monitor.rcWork.top + px(24),
                             std::min<int>(px(1320), monitor.rcWork.right - monitor.rcWork.left - px(48)),
                             std::min<int>(px(820), monitor.rcWork.bottom - monitor.rcWork.top - px(48)),
                             nullptr, nullptr, instance, nullptr);
    if (!window) { device.reset(); theme.free(); OleUninitialize(); return 1; }
    dpi = GetDpiForWindow(window);
    style.init(configPath.c_str(), dpi); style.text = ui::font::Percent / 100.f; // Files draws with literal sizes: textScale applies here
    theme.free(); theme.init(configPath.c_str(), dpi);
    DWORD rounding = 2;
    DwmSetWindowAttribute(window, 33, &rounding, sizeof(rounding));
    frameless(window); // DWM draws no system caption or frame; the window paints its own
    // Stay cloaked until the first frame is painted: the first Direct2D paint loads the GPU driver (~190 ms) and the
    // window used to show as a white rectangle meanwhile.
    BOOL cloak = TRUE;
    DwmSetWindowAttribute(window, 13 /* DWMWA_CLOAK */, &cloak, sizeof(cloak));
    auto createEdit = [&](int identifier) {
        auto edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 0, 0,
                                    window, (HMENU)(INT_PTR)identifier, instance, nullptr);
        SendMessageW(edit, WM_SETFONT, (WPARAM)theme.font, TRUE);
        SendMessageW(edit, EM_SETLIMITTEXT, identifier == Address ? 32767 : 256, 0);
        return edit;
    };
    address = createEdit(Address);
    search = createEdit(12);
    SendMessageW(search, EM_SETCUEBANNER, TRUE, (LPARAM)tr::get(tr::FilesSearch));
    list = CreateWindowExW(0, WC_LISTVIEWW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPCHILDREN | LVS_REPORT | LVS_EDITLABELS |
                            LVS_SHOWSELALWAYS | LVS_NOCOLUMNHEADER | LVS_OWNERDRAWFIXED,
                            0, 0, 0, 0, window, (HMENU)List, instance, nullptr);
    SendMessageW(list, WM_SETFONT, (WPARAM)theme.font, TRUE);
    ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
    applyChrome();
    for (int column = 0; column < 3; ++column) {
        LVCOLUMNW descriptor{};
        descriptor.mask = LVCF_TEXT | LVCF_WIDTH;
        descriptor.pszText = (LPWSTR)tr::get(column == 0 ? tr::FilesName : column == 1 ? tr::FilesSize : tr::FilesModified);
        descriptor.cx = px(column == 0 ? 320 : column == 1 ? 84 : 162);
        ListView_InsertColumn(list, column, &descriptor);
    }
    originalListProc = (WNDPROC)SetWindowLongPtrW(list, GWLP_WNDPROC, (LONG_PTR)listProc);
    {
        auto dropTarget = new files::dnd::Target; // files dragged in from any program: into the open folder, or into the folder row under the pointer
        dropTarget->where = [](POINT screen) -> std::wstring {
            auto mark = [](int row, int command) { // what lights up under the pointer
                if (row != dropRow || command != dropCommand) { dropRow = row; dropCommand = command; InvalidateRect(list, nullptr, FALSE); InvalidateRect(window, nullptr, FALSE); }
            };
            POINT inWindow = screen;
            ScreenToClient(window, &inWindow);
            int command = hitCommand(inWindow);
            if (command == RecycleView) { mark(-1, command); return files::dnd::BinTarget; } // dropped on the bin: moved to the bin
            if (command >= PlaceBase && command < PlaceBase + (int)places.size() && !inBin()) {
                mark(-1, command);
                return places[command - PlaceBase].path;
            }
            if (inBin() || directory.empty()) { mark(-1, 0); return L""; }
            POINT at = screen;
            ScreenToClient(list, &at);
            RECT client = shownArea(), row{};
            int first = 0, count = 0, over = -1;
            visibleItems(client, first, count);
            for (int index = first; index < std::min((int)entries.size(), first + count) && over < 0; ++index)
                if (itemBox(index, client, row) && PtInRect(&row, at) && entries[index].directory()) over = index;
            mark(over, 0);
            return over >= 0 ? directory + L"\\" + entries[over].name : directory;
        };
        dropTarget->left = [] { if (dropRow >= 0 || dropCommand) { dropRow = -1; dropCommand = 0; InvalidateRect(list, nullptr, FALSE); InvalidateRect(window, nullptr, FALSE); } };
        dropTarget->dropped = [](const std::vector<std::wstring>& paths, const std::wstring& folder, bool move) {
            PostMessageW(window, DropReady, 0, (LPARAM)new DropJob{paths, folder, move});
        };
        RegisterDragDrop(window, dropTarget);
        RegisterDragDrop(list, dropTarget); // a child window is its own drop target
        dropTarget->Release();
    }
    previewStarted = previewWorker.start(window, PreviewReady);
    setView(false);
    SetPropW(window, L"NotNow.Files.Dpi", (HANDLE)(UINT_PTR)dpi);
    loadPlaces();
    arrange();
    watchTheme();
    binNotify = recycle::watch(window, BinChanged);
    countBin();
    navigate(initial, Visit::Stay, {}, true, false, true);
    // The window is still cloaked: give the first listing a moment so the first frame shows the folder, not an
    // empty list (a slow folder simply appears a little later).
    for (auto deadline = GetTickCount64() + 300; directory.empty() && GetTickCount64() < deadline;) {
        MSG ready{};
        if (PeekMessageW(&ready, window, ListReady, ListReady, PM_REMOVE)) { DispatchMessageW(&ready); continue; }
        MsgWaitForMultipleObjects(0, nullptr, FALSE, (DWORD)std::max<LONGLONG>(1, deadline - GetTickCount64()), QS_POSTMESSAGE);
    }
    SetPropW(window, L"NotNow.Files.Tabs", (HANDLE)1);
    SetPropW(window, L"NotNow.Files.ActiveTab", (HANDLE)1);
    SetPropW(window, L"NotNow.Files.Details", (HANDLE)1);
    ShowWindow(window, SW_SHOWNORMAL);
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    cloak = FALSE;
    DwmSetWindowAttribute(window, 13, &cloak, sizeof(cloak));
    SetFocus(list);
    ACCEL keys[] = {{FVIRTKEY | FCONTROL, 'C', Copy}, {FVIRTKEY | FCONTROL, 'X', Cut},
                    {FVIRTKEY | FCONTROL, 'V', Paste}, {FVIRTKEY | FCONTROL, 'A', SelectAll},
                    {FVIRTKEY, VK_F2, Rename}, {FVIRTKEY, VK_F5, Refresh},
                    {FVIRTKEY | FALT, VK_UP, Up}, {FVIRTKEY | FALT, VK_LEFT, Back},
                    {FVIRTKEY | FALT, VK_RIGHT, Forward}, {FVIRTKEY | FCONTROL, 'T', NewTab},
                    {FVIRTKEY | FCONTROL, 'W', CloseTab}, {FVIRTKEY | FCONTROL, 'L', FocusPath},
                    {FVIRTKEY | FCONTROL, 'F', FocusSearch}, {FVIRTKEY | FCONTROL | FSHIFT, 'N', NewFolder},
                    {FVIRTKEY | FCONTROL, 'H', ShowHidden}, {FVIRTKEY | FCONTROL | FSHIFT, 'C', CopyPath}, {FVIRTKEY | FCONTROL | FALT, 'T', OpenTerminal},
                    {FVIRTKEY | FALT, VK_RETURN, Properties}};
    auto accelerators = CreateAcceleratorTableW(keys, (int)(sizeof(keys) / sizeof(keys[0])));
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (message.message == WM_KEYDOWN && (GetKeyState(VK_CONTROL) & 0x8000) && !(GetKeyState(VK_MENU) & 0x8000)) {
            if ((GetKeyState(VK_SHIFT) & 0x8000) && (message.wParam == '1' || message.wParam == '2')) {
                action(message.wParam == '1' ? ViewList : ViewGrid); continue;
            }
            int command = message.wParam == 'L' ? FocusPath : message.wParam == 'F' ? FocusSearch :
                          message.wParam == 'T' ? NewTab : message.wParam == 'W' ? CloseTab : 0;
            if (command) { action(command); continue; }
        }
        if (message.message == WM_KEYDOWN && message.hwnd == address && message.wParam == VK_RETURN) {
            navigate(title(address)); // a failure comes back as a status-bar error with the old path restored
            SetFocus(list);
            continue;
        }
        if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE && (message.hwnd == address || message.hwnd == search)) {
            if (message.hwnd == search) SetWindowTextW(search, L"");
            else SetWindowTextW(address, directory.c_str());
            SetFocus(list); continue;
        }
        bool editing = GetFocus() == address || GetFocus() == search || GetFocus() == ListView_GetEditControl(list);
        if (!editing && TranslateAcceleratorW(window, accelerators, &message)) continue;
        if (message.message == WM_KEYDOWN && message.wParam == VK_TAB) {
            if (GetKeyState(VK_CONTROL) & 0x8000)
                action(TabBase + (int)((activeTab + tabs.size() + ((GetKeyState(VK_SHIFT) & 0x8000) ? -1 : 1)) % tabs.size()));
            else if (GetFocus() == search) SetFocus(list);
            else action(FocusSearch);
            continue;
        }
        TranslateMessage(&message); DispatchMessageW(&message);
    }
    DestroyAcceleratorTable(accelerators);
    // A Properties sheet opened from Files lives on a shell thread in this process: let it close first.
    // Only while such a window is really shown: a reference the shell keeps without a window must not hang the exit.
    auto sheetOpen = [] {
        BOOL found = FALSE;
        EnumWindows([](HWND candidate, LPARAM out) -> BOOL {
            DWORD process = 0;
            GetWindowThreadProcessId(candidate, &process);
            if (process != GetCurrentProcessId() || !IsWindowVisible(candidate)) return TRUE;
            *(BOOL*)out = TRUE;
            return FALSE;
        }, (LPARAM)&found);
        return found != FALSE;
    };
    while (processReference.count.load() > 1 && sheetOpen()) {
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 250, QS_ALLINPUT);
        MSG late{};
        while (PeekMessageW(&late, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&late); DispatchMessageW(&late); }
    }
    SHSetInstanceExplorer(nullptr);
    if (gridImages) ImageList_Destroy(gridImages);
    render::release(previewBitmap); render::release(previewText);
    render::release(listTarget.target); render::release(target.target); device.reset(); theme.free();
    OleUninitialize();
    return 0;
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    return runFiles(instance);
}
