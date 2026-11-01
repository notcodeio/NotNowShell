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
#include "actions_launch.hpp"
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
    SortBase = 800,
    ActionBase = 900, ActionAll = 950 // "Actions": ActionBase + index in actions::registry(), "All actions…"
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
// The file behind an entry: in the bin that is the deleted file itself (preview, copy path), not a name in a folder.
static std::wstring pathOf(const files::Entry& entry) {
    return inBin() ? entry.path : directory + L"\\" + entry.name;
}
static std::vector<std::wstring> selected() {
    std::vector<std::wstring> paths;
    int index = -1;
    while ((index = ListView_GetNextItem(list, index, LVNI_SELECTED)) != -1)
        if (index < (int)entries.size() && !pathOf(entries[index]).empty()) paths.push_back(pathOf(entries[index]));
    return paths;
}
// The shell names of the selected bin items (restore / delete for good).
static recycle::Items selectedItems() {
    recycle::Items names;
    for (int index = -1; (index = ListView_GetNextItem(list, index, LVNI_SELECTED)) != -1;)
        if (index < (int)entries.size() && !entries[index].item.empty()) names.push_back(entries[index].item);
    return names;
}
// Space: the quick preview of the selected item (NotNowPeek.exe, next to this exe); `[peek] enabled=0` keeps the old
// meaning, the preview pane. The preview window takes the focus; Space or Esc there brings it back to the list.
static void openPeek() {
    auto paths = selected();
    if (paths.empty()) return;
    wchar_t exe[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, exe, MAX_PATH * 2);
    std::wstring folder = exe;
    folder.resize(folder.find_last_of(L"\\/") + 1);
    auto arguments = L"--path \"" + paths.front() + L"\" --owner " + std::to_wstring((unsigned long long)(UINT_PTR)window) + L" --config \"" + configPath + L"\"";
    ShellExecuteW(nullptr, L"open", (folder + L"NotNowPeek.exe").c_str(), arguments.c_str(), folder.c_str(), SW_SHOWNORMAL);
}
// Actions (NotNowActions.exe, next to this exe): the selected FILES (a folder in the selection means no actions). The kinds are
// guessed from the extensions: the menu is built on the UI thread, which does not read files; the tool checks the real bytes.
static std::vector<std::wstring> selectedFiles() {
    std::vector<std::wstring> paths;
    for (int index = -1; (index = ListView_GetNextItem(list, index, LVNI_SELECTED)) != -1;) {
        if (index >= (int)entries.size() || entries[index].directory()) return {};
        paths.push_back(pathOf(entries[index]));
    }
    return paths;
}
static std::vector<const actions::Action*> actionsForSelection() {
    std::vector<actions::FileKind> kinds;
    auto files = selectedFiles();
    for (const auto& file : files) kinds.push_back(actions::kindFromExtension(file));
    return actions::arrange(actions::availableActions(kinds, !actionslaunch::tarExe().empty(), actionslaunch::mediaAvailable()), [](const actions::Action& a) { return actions::pinFrom(ini(configPath.c_str(), L"actions", a.id, L"normal")); });
}
static void openActions(const actions::Action* action) {
    auto files = selectedFiles();
    if (files.empty()) return;
    wchar_t exe[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, exe, MAX_PATH * 2);
    std::wstring folder = exe;
    folder.resize(folder.find_last_of(L"\\/") + 1);
    std::wstring extra = L"--config \"" + configPath + L"\"";
    if (action) extra += action->op == actions::Op::Convert ? std::wstring(L" --convert ") + (action->ext + 1) : std::wstring(L" --action ") + action->id;
    actionslaunch::launchAsync(folder + L"NotNowActions.exe", extra, files); // CreateProcess and the pipe are on a thread
}
static void populate() {
    auto query = lower(tabs[activeTab].query);
    entries.clear();
    for (const auto& entry : contents)
        if (query.empty() || lower(entry.name).find(query) != std::wstring::npos) entries.push_back(entry);
    bool bin = inBin(); // the bin is one list by deletion time (folders are not put first) and has the column "From"
    std::stable_sort(entries.begin(), entries.end(), [bin](const auto& left, const auto& right) {
        if (!bin && left.directory() != right.directory()) return left.directory();
        int order = 0;
        if (sortColumn == 1) order = left.size < right.size ? -1 : left.size > right.size ? 1 : 0;
        else if (sortColumn == 2) order = bin ? CompareFileTime(&left.deleted, &right.deleted) : CompareFileTime(&left.modified, &right.modified);
        else if (sortColumn == 3) order = _wcsicmp(left.origin.c_str(), right.origin.c_str());
        if (!order) order = _wcsicmp(left.name.c_str(), right.name.c_str());
        return descending ? order > 0 : order < 0;
    });
    refreshing = true;
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(list);
    for (size_t index = 0; index < entries.size(); ++index) {
        LVITEMW item{};
        item.mask = LVIF_TEXT | LVIF_IMAGE;
        item.iImage = 0;
        item.iItem = (int)index;
        item.pszText = entries[index].name.data();
        ListView_InsertItem(list, &item);
    }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    refreshing = false;
    if (gridView) ListView_Arrange(list, LVA_DEFAULT);
    hoveredRow = -1;
    InvalidateRect(list, nullptr, FALSE);
    updateDetails();
}
static bool samePath(const std::wstring& left, const std::wstring& right) {
    return !_wcsicmp(left.c_str(), right.c_str());
}
static void showAddress(const std::wstring& path) {
    SetWindowTextW(address, path.c_str());
    SetWindowTextW(window, (L"NotNow Files — " + path).c_str());
}
static void settle() {
    KillTimer(window, LoadingTimer);
    loadingShown = false;
    RemovePropW(window, L"NotNow.Files.Loading");
}
// The recycle bin's listing, same contract as files::listWorker (COM for the shell on this thread).
static DWORD WINAPI binWorker(void* parameter) {
    auto job = (files::ListJob*)parameter;
    HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (files::listGeneration.load() == job->generation) job->ok = recycle::list(job->entries, job->error);
    else job->error = ERROR_CANCELLED;
    if (SUCCEEDED(com)) CoUninitialize();
    if (!PostMessageW(job->owner, job->message, 0, (LPARAM)job)) delete job;
    return 0;
}
// The bin's size for the sidebar, off the UI thread (SHQueryRecycleBin walks every drive's bin).
static DWORD WINAPI binCountWorker(void* parameter) {
    auto owner = (HWND)parameter;
    ULONGLONG count = 0, bytes = 0;
    if (recycle::query(count, bytes)) {
        auto result = new ULONGLONG[2]{count, bytes};
        if (!PostMessageW(owner, BinCount, 0, (LPARAM)result)) delete[] result;
    }
    return 0;
}
static void countBin() {
    if (auto thread = CreateThread(nullptr, 0, binCountWorker, window, 0, nullptr)) CloseHandle(thread);
}
// Asks for a folder listing on a worker thread; the window keeps showing the current folder until it arrives
// (ListReady -> applyList). Back/Forward take the path from the tab's history.
static void navigate(std::wstring path, Visit visit, View view, bool focus, bool rename, bool initial) {
    auto& tab = tabs[activeTab];
    Pending next;
    next.back = tab.back;
    next.forward = tab.forward;
    next.intended = tab.path;
    if (visit == Visit::Back || visit == Visit::Forward) {
        auto& from = visit == Visit::Back ? tab.back : tab.forward;
        auto& to = visit == Visit::Back ? tab.forward : tab.back;
        if (from.empty()) return;
        path = from.back();
        from.pop_back();
        to.push_back(tab.path);
    }
    path = recycle::is(path) ? std::wstring(recycle::Location) : files::fullPath(path);
    if (path.empty()) {
        tab.back = std::move(next.back);
        tab.forward = std::move(next.forward);
        error(tr::get(tr::FilesOpenError), ERROR_INVALID_NAME);
        return;
    }
    if (visit == Visit::Push) {
        if (samePath(path, tab.path)) visit = Visit::Stay; // a click on the folder already shown re-reads it
        else if (!tab.path.empty()) {
            tab.back.push_back(tab.path);
            tab.forward.clear();
        }
    }
    tab.path = path;
    next.visit = visit;
    next.view = std::move(view);
    next.focus = focus;
    next.rename = rename;
    next.initial = initial;
    pending = std::move(next);
    unsigned generation = ++files::listGeneration;
    showAddress(path);
    SetPropW(window, L"NotNow.Files.Loading", (HANDLE)1);
    SetTimer(window, LoadingTimer, 200, nullptr);
    if (!files::startList(window, ListReady, path, hidden, generation, recycle::is(path) ? binWorker : files::listWorker)) {
        auto job = new files::ListJob;
        job->path = path;
        job->generation = generation;
        job->error = GetLastError();
        PostMessageW(window, ListReady, 0, (LPARAM)job);
    }
    InvalidateRect(window, nullptr, FALSE);
}
// Re-reads the folder the tab is in, keeping selection, focus and scroll (captured when the listing arrives).
static void refresh(bool focus = true) {
    navigate(tabs[activeTab].path, Visit::Stay, {}, focus);
}
static bool sameContents(const std::vector<files::Entry>& left, const std::vector<files::Entry>& right) {
    if (left.size() != right.size()) return false;
    for (size_t index = 0; index < left.size(); ++index) {
        const auto &a = left[index], &b = right[index];
        if (a.name != b.name || a.item != b.item || a.size != b.size || a.attributes != b.attributes ||
            CompareFileTime(&a.modified, &b.modified))
            return false;
    }
    return true;
}
static void applyList(files::ListJob& job) {
    if (job.generation != files::listGeneration.load()) return; // a newer request superseded this one
    settle();
    auto request = std::move(pending);
    pending = {};
    auto& tab = tabs[activeTab];
    if (!job.ok) {
        if (request.initial && !samePath(job.path, profileFolder)) {
            navigate(profileFolder, Visit::Stay, {}, true, false, true);
            return;
        }
        tab.back = std::move(request.back);
        tab.forward = std::move(request.forward);
        tab.path = request.intended;
        error(tr::get(tr::FilesOpenError), job.error);
        // The request before this one was superseded and never shown: go there instead (once; it does not chain,
        // because its own fallback is the folder on screen).
        if (!directory.empty() && !samePath(tab.path, directory) && !samePath(tab.path, job.path)) {
            navigate(tab.path, Visit::Stay, {}, request.focus);
            return;
        }
        if (!directory.empty()) tab.path = directory;
        showAddress(directory);
        InvalidateRect(window, nullptr, FALSE);
        return;
    }
    bool changed = !samePath(directory, job.path);
    View view = request.view;
    if (!view.given && !changed) {
        if (!request.rename && sameContents(contents, job.entries)) { // nothing changed: keep the list as it is
            showAddress(directory);
            InvalidateRect(window, nullptr, FALSE);
            return;
        }
        view = captureView();
    }
    if (changed && request.visit == Visit::Push) SetWindowTextW(search, L"");
    if (changed && recycle::is(job.path) != inBin()) { // the bin sorts by deletion time, newest first; folders keep theirs
        std::swap(sortColumn, savedSort);
        std::swap(descending, savedDescending);
        if (recycle::is(job.path) && !binKnown) {
            sortColumn = 2;
            descending = true;
            binKnown = true;
        }
    }
    directory = job.path;
    tab.path = directory;
    contents = std::move(job.entries);
    showAddress(directory);
    populate();
    restoreView(view);
    if (request.rename && !view.focus.empty())
        for (size_t index = 0; index < entries.size(); ++index)
            if (entries[index].name == view.focus) {
                SetFocus(list);
                startRename((int)index);
                break;
            }
    if (changed) {
        if (inBin()) watcher.stop(); // the bin is watched through the shell (BinChanged)
        else watcher.watch(directory, window, DirChanged, DirGone);
        changeFirst = 0;
        KillTimer(window, RefreshTimer);
    }
    if (request.focus && GetFocus() != ListView_GetEditControl(list)) SetFocus(list);
    updateDetails();
    InvalidateRect(window, nullptr, FALSE);
}
static void openSelected() {
    int i = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    if (i < 0 || i >= (int)entries.size() || inBin()) return; // a deleted item is restored first, not opened
    auto path = directory + L"\\" + entries[i].name;
    if (entries[i].directory())
        navigate(path);
    else
        run(window, path);
}
static void copy(bool cut) {
    auto paths = selected();
    if (paths.empty()) return;
    auto text = files::doubleNull(paths);
    size_t bytes = sizeof(DROPFILES) + text.size() * sizeof(wchar_t);
    auto drop = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
    auto effect = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD));
    if (!drop || !effect) {
        if (drop) GlobalFree(drop);
        if (effect) GlobalFree(effect);
        return;
    }
    auto info = (DROPFILES*)GlobalLock(drop);
    if (!info) {
        GlobalFree(drop);
        GlobalFree(effect);
        return;
    }
    info->pFiles = sizeof(DROPFILES);
    info->fWide = TRUE;
    memcpy((BYTE*)info + sizeof(DROPFILES), text.data(), text.size() * sizeof(wchar_t));
    GlobalUnlock(drop);
    auto value = (DWORD*)GlobalLock(effect);
    if (!value) {
        GlobalFree(drop);
        GlobalFree(effect);
        return;
    }
    *value = cut ? DROPEFFECT_MOVE : DROPEFFECT_COPY;
    GlobalUnlock(effect);
    if (!OpenClipboard(window)) {
        GlobalFree(drop);
        GlobalFree(effect);
        error(tr::get(tr::FilesClipboardError));
        return;
    }
    EmptyClipboard();
    if (!SetClipboardData(CF_HDROP, drop)) GlobalFree(drop);
    if (!SetClipboardData(RegisterClipboardFormatW(L"Preferred DropEffect"), effect)) GlobalFree(effect);
    CloseClipboard();
}
static void paste() {
    if (!OpenClipboard(window)) {
        error(tr::get(tr::FilesClipboardError));
        return;
    }
    std::vector<std::wstring> paths;
    bool move = false;
    auto drop = (HDROP)GetClipboardData(CF_HDROP);
    if (drop) {
        UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < count; ++i) {
            UINT n = DragQueryFileW(drop, i, nullptr, 0);
            std::vector<wchar_t> path(n + 1);
            DragQueryFileW(drop, i, path.data(), n + 1);
            paths.emplace_back(path.data());
        }
    }
    auto effect = GetClipboardData(RegisterClipboardFormatW(L"Preferred DropEffect"));
    if (effect && GlobalSize(effect) >= sizeof(DWORD)) {
        auto data = (DWORD*)GlobalLock(effect);
        if (data) {
            move = (*data & DROPEFFECT_MOVE) != 0;
            GlobalUnlock(effect);
        }
    }
    auto clipboardSequence = GetClipboardSequenceNumber();
    CloseClipboard();
    if (paths.empty()) return;
    auto result = files::transfer(window, paths, directory, move);
    if (result.code && !result.cancelled) error(tr::get(tr::FilesPasteError), result.code);
    refresh();
    if (move && result.success() && clipboardSequence == GetClipboardSequenceNumber() && OpenClipboard(window)) {
        if (clipboardSequence == GetClipboardSequenceNumber()) EmptyClipboard();
        CloseClipboard();
    }
}
// Full paths of the selection (or the folder itself when nothing is selected), one per line, without quotes so
// they paste straight into an address bar or a terminal.
// NotNow Terminal next to this exe, started in the selected folder (or the one on screen).
static void openTerminalHere() {
    auto paths = selected();
    auto folder = paths.size() == 1 && GetFileAttributesW(paths[0].c_str()) != INVALID_FILE_ATTRIBUTES &&
                          (GetFileAttributesW(paths[0].c_str()) & FILE_ATTRIBUTE_DIRECTORY) ? paths[0] : directory;
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring exe = self;
    exe.resize(exe.find_last_of(L"\\/") + 1);
    exe += L"NotNowTerminal.exe";
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) exe = L"wt.exe"; // a Files without its terminal beside it
    run(window, exe, (L"--cwd \"" + folder + L"\" --config \"" + configPath + L"\"").c_str());
}
static void copyPath() {
    auto paths = selected();
    if (paths.empty()) paths.push_back(directory);
    std::wstring text;
    for (auto& path : paths) text += (text.empty() ? L"" : L"\r\n") + path;
    auto memory = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t));
    auto data = memory ? (wchar_t*)GlobalLock(memory) : nullptr;
    if (!data) {
        if (memory) GlobalFree(memory);
        error(tr::get(tr::FilesClipboardError));
        return;
    }
    memcpy(data, text.c_str(), (text.size() + 1) * sizeof(wchar_t));
    GlobalUnlock(memory);
    if (!OpenClipboard(window)) {
        GlobalFree(memory);
        error(tr::get(tr::FilesClipboardError));
        return;
    }
    EmptyClipboard();
    if (!SetClipboardData(CF_UNICODETEXT, memory)) GlobalFree(memory);
    CloseClipboard();
}
// Keeps the process alive while a shell window it hosts (a Properties sheet) is open, as Explorer does: the shell
// holds a reference through SHSetInstanceExplorer and runs the sheet on its own thread in this process.
struct ProcessReference : IUnknown {
    std::atomic<ULONG> count{1};
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (!out) return E_POINTER;
        if (IsEqualIID(id, IID_IUnknown)) { *out = static_cast<IUnknown*>(this); AddRef(); return S_OK; }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++count; }
    ULONG STDMETHODCALLTYPE Release() override { return --count; }
};
static ProcessReference processReference;
// The system Properties sheet of the selection (several items: one combined sheet), or of the folder itself.
static void properties() {
    auto paths = selected();
    if (paths.size() <= 1) {
        auto path = paths.empty() ? directory : paths[0];
        if (!SHObjectProperties(window, SHOP_FILEPATH, path.c_str(), nullptr)) error(tr::get(tr::FilesUnavailable));
        return;
    }
    std::vector<PIDLIST_ABSOLUTE> items;
    for (auto& path : paths) {
        PIDLIST_ABSOLUTE item = nullptr;
        if (SUCCEEDED(SHParseDisplayName(path.c_str(), nullptr, &item, 0, nullptr))) items.push_back(item);
    }
    IShellItemArray* array = nullptr;
    IDataObject* data = nullptr;
    HRESULT result = items.empty() ? E_FAIL :
        SHCreateShellItemArrayFromIDLists((UINT)items.size(), (PCIDLIST_ABSOLUTE_ARRAY)items.data(), &array);
    if (SUCCEEDED(result)) result = array->BindToHandler(nullptr, BHID_DataObject, IID_IDataObject, (void**)&data);
    if (SUCCEEDED(result)) result = SHMultiFileProperties(data, 0);
    if (FAILED(result)) error(tr::get(tr::FilesUnavailable), (DWORD)result);
    if (data) data->Release();
    if (array) array->Release();
    for (auto item : items) CoTaskMemFree(item);
}
static void removeSelected() {
    auto paths = selected();
    if (paths.empty()) return;
    banner = tr::format(tr::get(tr::FilesDeleteAsk), std::to_wstring(paths.size()));
    bannerPaths = std::move(paths);
    InvalidateRect(window, nullptr, FALSE);
}
static void deleteConfirmed() {
    auto paths = std::move(bannerPaths);
    bannerPaths.clear();
    banner.clear();
    auto from = files::doubleNull(paths);
    SHFILEOPSTRUCTW op{};
    op.hwnd = window;
    op.wFunc = FO_DELETE;
    op.pFrom = from.data();
    op.fFlags = FOF_ALLOWUNDO;
    int result = SHFileOperationW(&op);
    if (result && !op.fAnyOperationsAborted) error(tr::get(tr::FilesDeleteError), result);
    refresh();
}
// What cannot be undone asks in a modal card (filesdialog); moving to the bin keeps the quick status-bar question.
static bool confirm(const std::wstring& title, const std::wstring& text, const std::wstring& yes) {
    filesdialog::Spec spec{title, text, yes, tr::get(tr::Cancel)};
    tooltip.leave();
    menuOpen = true; // the folder watcher waits while the question is open
    bool answer = filesdialog::ask(device, style, window, spec);
    menuOpen = false;
    return answer;
}
static std::wstring selectionSummary() {
    ULONGLONG bytes = 0;
    int count = 0;
    bool folders = false;
    for (int index = -1; (index = ListView_GetNextItem(list, index, LVNI_SELECTED)) != -1;)
        if (index < (int)entries.size()) {
            ++count;
            bytes += entries[index].size;
            folders |= entries[index].directory() && !inBin(); // a folder outside the bin has no size here
        }
    std::wstring text = tr::pick(L"Items: ", L"Объектов: ") + std::to_wstring(count);
    if (!folders) text += L" (" + fileui::size(bytes) + L")";
    return text;
}
// Shift+Del in a folder, Del or "Delete permanently" in the bin.
static void deleteForever() {
    if (!ListView_GetSelectedCount(list)) return;
    std::wstring text = selectionSummary() + L". " + tr::pick(L"They will not go to the Recycle Bin and cannot be restored.",
                                                      L"Они не попадут в корзину, и вернуть их будет нельзя.");
    if (inBin()) text = selectionSummary() + L". " + tr::pick(L"They will be removed from the Recycle Bin for good.",
                                                              L"Они будут удалены из корзины без возможности вернуть.");
    if (!confirm(tr::pick(L"Delete permanently?", L"Удалить навсегда?"), text, tr::pick(L"Delete", L"Удалить"))) return;
    if (inBin()) {
        HRESULT result = recycle::erase(window, selectedItems());
        if (FAILED(result)) error(tr::get(tr::FilesDeleteError), (DWORD)result);
    } else {
        auto from = files::doubleNull(selected());
        SHFILEOPSTRUCTW op{};
        op.hwnd = window;
        op.wFunc = FO_DELETE;
        op.pFrom = from.data();
        op.fFlags = FOF_NOCONFIRMATION; // asked above; no FOF_ALLOWUNDO: past the bin
        int result = SHFileOperationW(&op);
        if (result && !op.fAnyOperationsAborted) error(tr::get(tr::FilesDeleteError), result);
    }
    refresh();
    countBin();
}
static void emptyBin() {
    if (binKnown && !binItems && !(inBin() && !contents.empty())) return;
    std::wstring text = tr::pick(L"Everything in the Recycle Bin", L"Всё содержимое корзины");
    if (binItems)
        text += std::wstring(L" (") + tr::pick(L"items: ", L"объектов: ") + std::to_wstring(binItems) + L", " + fileui::size(binBytes) + L")";
    text += tr::pick(L" will be deleted for good. This cannot be undone.", L" будет удалено навсегда. Это нельзя отменить.");
    if (!confirm(tr::pick(L"Empty the Recycle Bin?", L"Очистить корзину?"), text, tr::pick(L"Empty", L"Очистить"))) return;
    HRESULT result = recycle::empty(window);
    if (FAILED(result) && result != E_UNEXPECTED) error(tr::get(tr::FilesDeleteError), (DWORD)result); // E_UNEXPECTED: already empty
    if (inBin()) refresh();
    countBin();
}
static void restoreSelected() {
    auto names = selectedItems();
    if (names.empty()) return;
    HRESULT result = recycle::restore(window, names);
    if (FAILED(result)) error(tr::pick(L"Could not restore", L"Не удалось восстановить"), (DWORD)result);
    refresh();
    countBin();
}
static void action(int command) {
    if (command != BannerYes && command != BannerNo) { banner.clear(); bannerPaths.clear(); }
    if (command == BannerYes) { deleteConfirmed(); return; }
    if (command == BannerNo) { banner.clear(); bannerPaths.clear(); InvalidateRect(window, nullptr, FALSE); return; }
    auto& tab = tabs[activeTab];
    if (inBin()) { // the bin has no clipboard, new folders, renames or parent; Del deletes for good
        for (int folderOnly : {Copy, Cut, Paste, NewFolder, Rename, CopyPath, Properties, Up, OpenTerminal})
            if (command == folderOnly) return;
        if (command == Delete) command = DeleteForever;
    }
    if (command == Restore) restoreSelected();
    if (command == DeleteForever) deleteForever();
    if (command == EmptyBin) emptyBin();
    if (command == OpenOrigin) {
        int index = ListView_GetNextItem(list, -1, LVNI_SELECTED);
        if (inBin() && index >= 0 && index < (int)entries.size() && !entries[index].origin.empty())
            navigate(entries[index].origin);
    }
    if (command == Back) navigate(L"", Visit::Back);
    if (command == Forward) navigate(L"", Visit::Forward);
    if (command == Up) {
        auto path = tab.path; // where the tab is going: quick Up clicks climb from there, not from the folder still shown
        while (path.size() > 3 && (path.back() == L'\\' || path.back() == L'/')) path.pop_back();
        auto slash = path.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            path.resize(slash == 2 ? 3 : slash);
            navigate(path);
        }
    }
    if (command == Refresh) {
        if (renamedTo.empty()) refresh();
        else { // after an inline rename the renamed item stays selected under its new name
            View view;
            view.given = true;
            view.selection = {renamedTo};
            view.focus = renamedTo;
            view.top = ListView_GetTopIndex(list);
            renamedTo.clear();
            navigate(tab.path, Visit::Stay, view);
        }
    }
    if (command == ShowHidden) {
        hidden = !hidden;
        SetPropW(window, L"NotNow.Files.Hidden", (HANDLE)(UINT_PTR)hidden);
        refresh();
    }
    if (command == Open) openSelected();
    if (command == ActionAll) openActions(nullptr);
    if (command >= ActionBase && command < ActionBase + (int)actions::registry().size()) openActions(&actions::registry()[command - ActionBase]);
    if (command == CopyPath) copyPath();
    if (command == OpenTerminal) openTerminalHere();
    if (command == Properties) properties();
    if (command == Copy) copy(false);
    if (command == Cut) copy(true);
    if (command == Paste) paste();
    if (command == Delete) removeSelected();
    if (command == Rename) {
        int i = ListView_GetNextItem(list, -1, LVNI_SELECTED);
        if (i >= 0) {
            SetFocus(list);
            startRename(i);
        }
    }
    if (command == SelectAll) ListView_SetItemState(list, -1, LVIS_SELECTED, LVIS_SELECTED);
    if (command == NewFolder) {
        SetWindowTextW(search, L"");
        for (int i = 1; i <= 100; ++i) {
            auto name = std::wstring(tr::get(tr::FilesNewFolder)) + (i == 1 ? L"" : L" (" + std::to_wstring(i) + L")");
            DWORD code = 0;
            if (files::createFolder(directory, name, code)) {
                View view; // select the new folder and open its name for editing once the listing arrives
                view.given = true;
                view.selection = {name};
                view.focus = name;
                view.top = ListView_GetTopIndex(list);
                navigate(directory, Visit::Stay, view, true, true);
                break;
            }
            if (code != ERROR_ALREADY_EXISTS) {
                error(tr::get(tr::FilesCreateError), code);
                break;
            }
            if (i == 100) error(tr::get(tr::FilesCreateError), ERROR_ALREADY_EXISTS);
        }
    }
    if (command == NewTab && tabs.size() < 8) {
        saveTab();
        Tab next;
        next.path = directory;
        tabs.push_back(std::move(next));
        activeTab = tabs.size() - 1;
        SetWindowTextW(search, L"");
        View fresh; // a new tab starts with nothing selected
        fresh.given = true;
        navigate(directory, Visit::Stay, fresh);
    }
    if (command == CloseTab) {
        if (tabs.size() == 1) { PostMessageW(window, WM_CLOSE, 0, 0); return; }
        size_t closing = activeTab, next = activeTab ? activeTab - 1 : 1;
        switchTab(next);
        tabs.erase(tabs.begin() + closing);
        if (activeTab > closing) --activeTab;
    }
    if (command >= TabBase && command < TabBase + (int)tabs.size()) {
        switchTab(command - TabBase);
    }
    if (command >= TabCloseBase && command < TabCloseBase + (int)tabs.size()) {
        size_t closing = command - TabCloseBase;
        if (closing == activeTab) action(CloseTab);
        else {
            tabs.erase(tabs.begin() + closing);
            if (activeTab > closing) --activeTab;
            SetPropW(window, L"NotNow.Files.Tabs", (HANDLE)(UINT_PTR)tabs.size());
            SetPropW(window, L"NotNow.Files.ActiveTab", (HANDLE)(UINT_PTR)(activeTab + 1));
            InvalidateRect(window, nullptr, FALSE);
        }
        return;
    }
    if (command >= PlaceBase && command < PlaceBase + (int)places.size()) navigate(places[command - PlaceBase].path);
    if (command >= CrumbBase && command < CrumbBase + (int)breadcrumbPaths.size()) navigate(breadcrumbPaths[command - CrumbBase]);
    if (command >= SortBase && command < SortBase + (inBin() ? 4 : 3)) { // the bin also sorts by "From" (3)
        int column = command - SortBase;
        descending = sortColumn == column ? !descending : false;
        sortColumn = column;
        populate();
    }
    if (command == FocusPath) {
        addressEditing = true;
        ShowWindow(address, SW_SHOW);
        SetFocus(address);
        SendMessageW(address, EM_SETSEL, 0, -1);
    }
    if (command == FocusSearch) { ShowWindow(search, SW_SHOW); SetFocus(search); }
    if (command == ToggleDetails) { details = !details; arrange(); }
    if (command == ToggleGrid || command == ViewList || command == ViewGrid)
        setView(command == ViewGrid || (command == ToggleGrid && !gridView));
    if (command == Minimize) ShowWindow(window, SW_MINIMIZE);
    if (command == Maximize) ShowWindow(window, IsZoomed(window) ? SW_RESTORE : SW_MAXIMIZE);
    if (command == ExitFiles) PostMessageW(window, WM_CLOSE, 0, 0);
    if (command == RecycleView) navigate(recycle::Location);
    if (command == Sort || command == More) {
        POINT point{};
        GetCursorPos(&point);
        showMenu(point, command == Sort, command == More);
    }
    InvalidateRect(window, nullptr, FALSE);
    SetPropW(window, L"NotNow.Files.Tabs", (HANDLE)(UINT_PTR)tabs.size());
    SetPropW(window, L"NotNow.Files.ActiveTab", (HANDLE)(UINT_PTR)(activeTab + 1));
    SetPropW(window, L"NotNow.Files.Details", (HANDLE)(UINT_PTR)details);
}
static void updateDetails() {
    if (refreshing) return;
    int index = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    std::wstring path;
    if (details && layout.right < layout.width && ListView_GetSelectedCount(list) == 1 && index >= 0 &&
        index < (int)entries.size() && !entries[index].directory()) path = pathOf(entries[index]);
    if (path != previewPath) {
        previewPath = path;
        preview = {};
        if (!path.empty()) preview.kind = previewStarted ? filepreview::Kind::Loading : filepreview::Kind::Unavailable;
        render::release(previewBitmap);
        render::release(previewText);
        previewScroll = previewScrollLimit = 0;
        previewWorker.request(path);
        SetPropW(window, L"NotNow.Files.Preview", (HANDLE)(UINT_PTR)preview.kind);
    }
    InvalidateRect(window, nullptr, FALSE);
}
static void startRename(int index) {
    ListView_EnsureVisible(list, index, FALSE);
    auto edit = ListView_EditLabel(list, index);
    RECT row{};
    if (!gridView && edit && ListView_GetItemRect(list, index, &row, LVIR_BOUNDS))
        SetWindowPos(edit, nullptr, px(44), row.top + px(6),
                     std::max(px(100), ListView_GetColumnWidth(list, 0) - px(50)), px(26), SWP_NOZORDER);
}
static void setView(bool grid) {
    gridView = grid;
    if (GetCapture() == list) ReleaseCapture();
    auto flags = GetWindowLongPtrW(list, GWL_STYLE);
    flags &= ~(LVS_TYPEMASK | LVS_OWNERDRAWFIXED);
    flags |= grid ? LVS_ICON | LVS_AUTOARRANGE : LVS_REPORT | LVS_OWNERDRAWFIXED;
    SetWindowLongPtrW(list, GWL_STYLE, flags);
    if (gridImages) {
        ListView_SetImageList(list, nullptr, LVSIL_NORMAL);
        ImageList_Destroy(gridImages);
    }
    gridImages = ImageList_Create(px(64), px(64), ILC_COLOR32, 1, 1);
    if (gridImages) ImageList_SetImageCount(gridImages, 1);
    ListView_SetImageList(list, gridImages, LVSIL_NORMAL);
    ListView_SetIconSpacing(list, px(146), px(126));
    SendMessageW(list, WM_SETFONT, (WPARAM)theme.font, TRUE);
    SetWindowPos(list, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    if (grid) ListView_Arrange(list, LVA_DEFAULT);
    SetPropW(window, L"NotNow.Files.Grid", (HANDLE)(UINT_PTR)grid);
    arrange();
}
static std::wstring leaf(const std::wstring& path) {
    if (recycle::is(path)) return tr::get(tr::FilesRecycle);
    auto clean = path;
    while (clean.size() > 3 && clean.back() == L'\\') clean.pop_back();
    auto offset = clean.find_last_of(L"\\/");
    return offset == std::wstring::npos || offset + 1 == clean.size() ? clean : clean.substr(offset + 1);
}
static void loadPlaces() {
    places.clear();
    const struct { tr::Id label; const KNOWNFOLDERID* folder; fileui::Icon icon; } folders[] = {
        {tr::FilesHome, &FOLDERID_Profile, fileui::Icon::Home},
        {tr::FilesDesktop, &FOLDERID_Desktop, fileui::Icon::Desktop},
        {tr::FilesDownloads, &FOLDERID_Downloads, fileui::Icon::Download},
        {tr::FilesDocuments, &FOLDERID_Documents, fileui::Icon::File},
        {tr::FilesPictures, &FOLDERID_Pictures, fileui::Icon::Picture},
        {tr::FilesMusic, &FOLDERID_Music, fileui::Icon::Music}};
    for (const auto& folder : folders) {
        PWSTR path = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(*folder.folder, KF_FLAG_DONT_VERIFY, nullptr, &path)))
            places.push_back({tr::get(folder.label), path, folder.icon});
        CoTaskMemFree(path);
    }
    wchar_t drives[256]{};
    GetLogicalDriveStringsW(256, drives);
    for (auto drive = drives; *drive; drive += wcslen(drive) + 1) {
        UINT driveType = GetDriveTypeW(drive);
        if (driveType != DRIVE_FIXED && driveType != DRIVE_REMOVABLE && driveType != DRIVE_REMOTE) continue; // internal, USB and network disks
        if (driveType == DRIVE_REMOVABLE && drive[0] <= L'B') continue; // floppy letters
        wchar_t label[256]{};
        GetVolumeInformationW(drive, label, 256, nullptr, nullptr, nullptr, nullptr, 0);
        Place place{std::wstring(label) + (label[0] ? L" (" : L"(") + std::wstring(drive, 2) + L")",
                    drive, fileui::Icon::Drive, true};
        ULARGE_INTEGER available{}, total{};
        if (GetDiskFreeSpaceExW(drive, &available, &total, nullptr)) {
            place.free = available.QuadPart;
            place.total = total.QuadPart;
        }
        places.push_back(std::move(place));
    }
}
static void arrange() {
    if (!list) return;
    RECT client{};
    GetClientRect(window, &client);
    layout.set(client.right, client.bottom, dpi, details, gridView);
    int shown = (int)(layout.list.right - layout.list.left), listHeight = (int)std::max(1L, layout.list.bottom - layout.list.top);
    MoveWindow(list, layout.list.left, layout.list.top, shown + nativeBarWidth(), listHeight, TRUE);
    SetWindowRgn(list, CreateRectRgn(0, 0, shown, listHeight), TRUE); // the native scrollbar lies in the cut-off strip
    MoveWindow(address, layout.address.left, layout.address.top, layout.address.right - layout.address.left,
               layout.address.bottom - layout.address.top, TRUE);
    MoveWindow(search, layout.search.left, layout.search.top, layout.search.right - layout.search.left,
               layout.search.bottom - layout.search.top, TRUE);
    RECT body{0, 0, shown, listHeight};
    ListView_SetColumnWidth(list, 0, std::max(px(140), (int)body.right - px(254)));
    ListView_SetColumnWidth(list, 1, px(84));
    ListView_SetColumnWidth(list, 2, px(162));
    if (gridView) { // spread the cards over the full width so the grid is centred instead of leaving a gap on the right
        int columns = std::max(1L, body.right / px(146));
        ListView_SetIconSpacing(list, (int)body.right / columns, px(126));
        ListView_Arrange(list, LVA_DEFAULT);
    }
    updateDetails();
    InvalidateRect(window, nullptr, FALSE);
    InvalidateRect(list, nullptr, FALSE);
}
static int hitCommand(POINT point) {
    for (auto hit = hits.rbegin(); hit != hits.rend(); ++hit)
        if (PtInRect(&hit->box, point)) return hit->command;
    return 0;
}
static void wake() {
    lastFrame = vsync::nowMs();
    if (!frames.running()) frames.start(window, WM_TIMER, 1);
    frames.enable(true);
}
// The thumb and the track of the list scrollbar in list client pixels; false when everything fits.
static bool scrollGeometry(RECT& track, RECT& thumb) {
    RECT client{};
    GetClientRect(list, &client);
    int width = (int)(layout.list.right - layout.list.left);
    SCROLLINFO info{sizeof(info), SIF_ALL};
    if (!GetScrollInfo(list, SB_VERT, &info) || info.nPage == 0 || (int)info.nPage > info.nMax - info.nMin) return false;
    track = {width - px(12), px(4), width - px(2), client.bottom - px(4)};
    int span = (int)(track.bottom - track.top), range = info.nMax - info.nMin + 1;
    int length = std::clamp(span * (int)info.nPage / range, std::min(px(36), span), span);
    int travel = span - length, room = std::max(1, range - (int)info.nPage);
    int top = (int)track.top + travel * std::clamp(info.nPos - info.nMin, 0, room) / room;
    thumb = {track.left, top, track.right, top + length};
    return true;
}
static void paintScrollbar(ui::Canvas& canvas) {
    RECT track{}, thumb{};
    if (!scrollGeometry(track, thumb)) return;
    float hot = std::max(hoverAmount(ScrollHot), scrollDrag ? 1.f : 0.f);
    float inset = (1.f - hot) * px(2) + px(1); // a hair-thin bar that thickens when the mouse comes near
    D2D1_RECT_F bar = D2D1::RectF((float)thumb.left + inset, (float)thumb.top, (float)thumb.right - px(1), (float)thumb.bottom);
    if (hot > 0) canvas.fill(D2D1::RectF((float)track.left + inset, (float)track.top, (float)track.right - px(1), (float)track.bottom),
                             (bar.right - bar.left) / 2, canvas.fg(.06f * hot));
    canvas.fill(bar, (bar.right - bar.left) / 2, scrollDrag ? canvas.accent() : canvas.fg(.28f + .3f * hot));
}
// The items that can be on screen, and the box one item is painted (and hit) in.
static void visibleItems(const RECT& client, int& first, int& count) {
    first = ListView_GetTopIndex(list);
    count = ListView_GetCountPerPage(list) + 2;
    if (gridView) {
        POINT origin{};
        ListView_GetOrigin(list, &origin);
        int columns = std::max(1L, client.right / px(146));
        first = columns * std::max(0L, origin.y / px(126) - 1);
        count = columns * (client.bottom / px(126) + 4);
    }
}
static bool itemBox(int index, const RECT& client, RECT& row) {
    if (!ListView_GetItemRect(list, index, &row, LVIR_BOUNDS)) return false;
    if (gridView) {
        RECT iconBox{};
        ListView_GetItemRect(list, index, &iconBox, LVIR_ICON);
        int center = (iconBox.left + iconBox.right) / 2;
        row = {center - px(69), iconBox.top - px(3), center + px(69), iconBox.top + px(115)};
    } else { row.left = 0; row.right = client.right - px(14); }
    return true;
}
// Rubber-band selection: a press on empty space of the list drags a rectangle, the items it touches are selected live.
static bool marquee = false;
static POINT marqueeFrom{}, marqueeTo{};
static std::vector<int> marqueeBase; // Ctrl: the selection before the drag
static RECT marqueeRect() {
    return {std::min(marqueeFrom.x, marqueeTo.x), std::min(marqueeFrom.y, marqueeTo.y), std::max(marqueeFrom.x, marqueeTo.x), std::max(marqueeFrom.y, marqueeTo.y)};
}
static RECT shownArea() {
    RECT client{};
    GetClientRect(list, &client);
    client.right = layout.list.right - layout.list.left;
    return client;
}
static bool itemAt(POINT point) {
    RECT client = shownArea(), row{};
    int first = 0, count = 0;
    visibleItems(client, first, count);
    for (int index = first; index < std::min((int)entries.size(), first + count); ++index)
        if (itemBox(index, client, row) && PtInRect(&row, point)) return true;
    return false;
}
static void marqueeSelect() {
    RECT client = shownArea(), row{}, box = marqueeRect(), hit{};
    box.right++; box.bottom++; // a drag along one line still touches items
    int first = 0, count = 0;
    visibleItems(client, first, count);
    for (int index = first; index < std::min((int)entries.size(), first + count); ++index) {
        if (!itemBox(index, client, row)) continue;
        bool want = IntersectRect(&hit, &row, &box) || std::find(marqueeBase.begin(), marqueeBase.end(), index) != marqueeBase.end();
        if (want != ((ListView_GetItemState(list, index, LVIS_SELECTED) & LVIS_SELECTED) != 0))
            ListView_SetItemState(list, index, want ? LVIS_SELECTED : 0, LVIS_SELECTED);
    }
    InvalidateRect(list, nullptr, FALSE);
}
static D2D1_COLOR_F entryInk(const ui::Canvas& canvas, const files::Entry& entry) {
    auto kind = fileui::kindOf(entry.name, entry.directory());
    return kind == fileui::Kind::Other ? canvas.fg(.8f) : render::color(fileui::tint(style, kind));
}
// a soft tile of the entry's colour behind its icon
static void iconTile(const ui::Canvas& canvas, RECT iconBox, D2D1_COLOR_F ink) {
    float side = (float)px(28), centerX = (iconBox.left + iconBox.right) * .5f, centerY = (iconBox.top + iconBox.bottom) * .5f;
    ink.a = .16f;
    canvas.fill(D2D1::RectF(centerX - side / 2, centerY - side / 2, centerX + side / 2, centerY + side / 2), 7.f, ink);
}
static void paintList() {
    PAINTSTRUCT paintState{};
    BeginPaint(list, &paintState);
    auto context = listTarget.begin(device, list);
    if (context) {
        context->Clear(render::color(style.bg));
        ui::Canvas canvas{context, device.write, style};
        RECT client = shownArea(); // what shows; the strip beyond it holds the hidden native bar
        int first = 0, count = 0;
        visibleItems(client, first, count);
        for (int index = first; index < std::min((int)entries.size(), first + count); ++index) {
            RECT row{};
            if (!itemBox(index, client, row)) continue;
            const auto& entry = entries[index];
            bool selected = (ListView_GetItemState(list, index, LVIS_SELECTED) & LVIS_SELECTED) != 0;
            ui::State state;
            state.hot = index == dropRow ? 1.f : hoverAmount(900 + index);
            auto box = render::rect(row);
            box.top += px(2); box.bottom -= px(2);
            // clarity: a selected list row is a solid accent bar (lit); a selected grid tile keeps a tint and its outline
            bool lit = style.filled(selected) && !gridView;
            if (style.clarity && gridView && selected) state.hot = 1.f;
            ui::row(canvas, box, L"", L"", nullptr, selected && !(style.clarity && gridView), state);
            if (selected && !gridView && !lit) {
                canvas.fill(D2D1::RectF(box.left, box.top + px(5), box.left + px(3), box.bottom - px(5)), 2, canvas.accent());
            }
            if (gridView) {
                RECT iconBox{row.left + px(38), row.top + px(10), row.right - px(38), row.top + px(66)};
                auto iconStyle = style;
                iconStyle.s *= 2;
                ui::Canvas iconCanvas{context, device.write, iconStyle};
                fileui::icon(iconCanvas, device, entry.directory() ? fileui::Icon::Folder : fileui::Icon::File,
                             iconBox, faded(entry, entryInk(canvas, entry)));
                canvas.text(entry.name, {row.left + px(8), row.top + px(70), row.right - px(8), row.top + px(94)},
                            12, DWRITE_FONT_WEIGHT_NORMAL, faded(entry, canvas.fg()), DWRITE_TEXT_ALIGNMENT_CENTER);
                if (selected) canvas.stroke(box, ui::radius::Row, canvas.accent(.8f), 1.5f); // the tile is a ui::row: same corners
                if (!entry.directory()) // a folder needs no caption: the icon says it
                    canvas.text(fileui::size(entry.size),
                            {row.left + px(8), row.top + px(94), row.right - px(8), row.bottom},
                            11, DWRITE_FONT_WEIGHT_NORMAL, canvas.fg(.7f), DWRITE_TEXT_ALIGNMENT_CENTER);
                if ((ListView_GetItemState(list, index, LVIS_FOCUSED) & LVIS_FOCUSED) && GetFocus() == list)
                    canvas.stroke(box, ui::radius::Row, canvas.accent(.45f));
                continue;
            }
            if (!inBin() && index > 0 && !entry.directory() && entries[index - 1].directory()) // where the folders end and the files begin
                canvas.fill(D2D1::RectF((float)px(10), (float)row.top, (float)(row.right - px(10)), (float)row.top + std::max(1.f, (float)px(1))), 0,
                            render::color(fileui::tint(style, fileui::Kind::Document), .55f));
            RECT iconBox{px(10), row.top, px(38), row.bottom};
            if (!lit) iconTile(canvas, iconBox, faded(entry, entryInk(canvas, entry)));
            fileui::icon(canvas, device, entry.directory() ? fileui::Icon::Folder : fileui::Icon::File,
                         iconBox, canvas.ink(faded(entry, entryInk(canvas, entry)), lit));
            if (inBin()) { // name | from | deleted | size
                auto edge = binColumns(client.right);
                auto quiet = canvas.ink(canvas.fg(.65f), lit);
                canvas.text(entry.name, {px(46), row.top, edge[0] - px(12), row.bottom}, 13, DWRITE_FONT_WEIGHT_NORMAL,
                            canvas.ink(faded(entry, canvas.fg()), lit));
                canvas.text(entry.origin, {edge[0], row.top, edge[1] - px(12), row.bottom}, 12, DWRITE_FONT_WEIGHT_NORMAL, quiet);
                canvas.text(fileui::date(entry.deleted), {edge[1], row.top, edge[2], row.bottom}, 12, DWRITE_FONT_WEIGHT_NORMAL, quiet);
                canvas.text(fileui::size(entry.size), {edge[2], row.top, client.right - px(10), row.bottom}, 12,
                            DWRITE_FONT_WEIGHT_NORMAL, quiet, DWRITE_TEXT_ALIGNMENT_TRAILING);
                if ((ListView_GetItemState(list, index, LVIS_FOCUSED) & LVIS_FOCUSED) && GetFocus() == list)
                    canvas.stroke(box, ui::radius::Row, lit ? canvas.onAccent(.6f) : canvas.accent(.45f));
                continue;
            }
            int nameWidth = ListView_GetColumnWidth(list, 0), sizeWidth = ListView_GetColumnWidth(list, 1);
            canvas.text(entry.name, {px(48), row.top, nameWidth - px(12), row.bottom}, 14,
                        DWRITE_FONT_WEIGHT_MEDIUM, canvas.ink(faded(entry, canvas.fg()), lit));
            canvas.text(entry.directory() ? L"—" : fileui::size(entry.size),
                        {nameWidth, row.top, nameWidth + sizeWidth, row.bottom}, 12,
                        DWRITE_FONT_WEIGHT_NORMAL, canvas.ink(canvas.fg(.65f), lit));
            canvas.text(fileui::date(entry.modified),
                        {nameWidth + sizeWidth, row.top, client.right - px(8), row.bottom},
                        12, DWRITE_FONT_WEIGHT_NORMAL, canvas.ink(canvas.fg(.65f), lit));
            if ((ListView_GetItemState(list, index, LVIS_FOCUSED) & LVIS_FOCUSED) && GetFocus() == list)
                canvas.stroke(box, ui::radius::Row, lit ? canvas.onAccent(.6f) : canvas.accent(.45f));
        }
        if (entries.empty() && !directory.empty() && !GetPropW(window, L"NotNow.Files.Loading"))
            canvas.text(tr::get(tabs[activeTab].query.empty() ? tr::FilesEmpty : tr::FilesNoMatches), client,
                        14, DWRITE_FONT_WEIGHT_NORMAL, canvas.fg(.6f), DWRITE_TEXT_ALIGNMENT_CENTER);
        if (marquee) {
            RECT box = marqueeRect();
            auto shape = D2D1::RectF((float)box.left, (float)box.top, (float)box.right + 1, (float)box.bottom + 1);
            canvas.fill(shape, 2, canvas.accent(.18f));
            canvas.stroke(shape, 2, canvas.accent(.7f));
        }
        paintScrollbar(canvas);
        listTarget.end();
    }
    EndPaint(list, &paintState);
}
static LRESULT CALLBACK listProc(HWND control, UINT message, WPARAM first, LPARAM second) {
    if (message == WM_MOUSEWHEEL) {
        POINT point{GET_X_LPARAM(second), GET_Y_LPARAM(second)};
        ScreenToClient(window, &point);
        if (PtInRect(&previewBounds, point)) return SendMessageW(window, message, first, second);
    }
    if (message == WM_PAINT) { paintList(); return 0; }
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_CTLCOLOREDIT) {
        SetTextColor((HDC)first, style.fg); SetBkColor((HDC)first, style.field);
        SetDCBrushColor((HDC)first, style.field);
        return (LRESULT)GetStockObject(DC_BRUSH);
    }
    if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) {
        RECT track{}, thumb{};
        POINT point{GET_X_LPARAM(second), GET_Y_LPARAM(second)};
        if (scrollGeometry(track, thumb) && point.x >= track.left - px(4) && point.x < layout.list.right - layout.list.left) {
            if (PtInRect(&thumb, point)) {
                scrollDrag = true;
                scrollGrab = point.y - (int)thumb.top;
                SetCapture(control);
            } else SendMessageW(control, WM_VSCROLL, point.y < thumb.top ? SB_PAGEUP : SB_PAGEDOWN, 0);
            wake();
            return 0;
        }
    }
    if (message == WM_LBUTTONDOWN && !ListView_GetEditControl(control) && !itemAt({GET_X_LPARAM(second), GET_Y_LPARAM(second)})) {
        marqueeBase.clear();
        if (GetKeyState(VK_CONTROL) < 0)
            for (int at = -1; (at = ListView_GetNextItem(control, at, LVNI_SELECTED)) >= 0;) marqueeBase.push_back(at);
        else ListView_SetItemState(control, -1, 0, LVIS_SELECTED);
        marquee = true;
        marqueeFrom = marqueeTo = {GET_X_LPARAM(second), GET_Y_LPARAM(second)};
        SetFocus(control);
        SetCapture(control);
        InvalidateRect(control, nullptr, FALSE);
        return 0;
    }
    if (marquee && message == WM_MOUSEMOVE) {
        RECT area = shownArea();
        marqueeTo = {std::clamp((int)GET_X_LPARAM(second), 0, (int)area.right), std::clamp((int)GET_Y_LPARAM(second), 0, (int)area.bottom)};
        marqueeSelect();
        return 0;
    }
    if (marquee && (message == WM_LBUTTONUP || message == WM_CAPTURECHANGED)) {
        marquee = false;
        if (message == WM_LBUTTONUP) ReleaseCapture();
        InvalidateRect(control, nullptr, FALSE);
        return 0;
    }
    if (scrollDrag && message == WM_MOUSEMOVE) {
        RECT track{}, thumb{};
        SCROLLINFO info{sizeof(info), SIF_ALL};
        if (scrollGeometry(track, thumb) && GetScrollInfo(control, SB_VERT, &info)) {
            int travel = std::max(1, (int)(track.bottom - track.top) - (int)(thumb.bottom - thumb.top));
            int room = std::max(1, info.nMax - info.nMin + 1 - (int)info.nPage);
            int want = (GET_Y_LPARAM(second) - scrollGrab - (int)track.top) * room / travel;
            SendMessageW(control, WM_VSCROLL, MAKEWPARAM(SB_THUMBTRACK, std::clamp(want, 0, room)), 0);
            InvalidateRect(control, nullptr, FALSE);
        }
        return 0;
    }
    if (scrollDrag && (message == WM_LBUTTONUP || message == WM_CAPTURECHANGED)) {
        scrollDrag = false;
        if (message == WM_LBUTTONUP) ReleaseCapture();
        wake();
        return 0;
    }
    if (message == WM_MOUSEMOVE) {
        RECT track{}, thumb{};
        bool closeBy = scrollGeometry(track, thumb) && GET_X_LPARAM(second) >= track.left - px(4);
        if (closeBy != scrollHot) { scrollHot = closeBy; wake(); }
        tooltip.leave();
        LVHITTESTINFO hit{};
        hit.pt = {GET_X_LPARAM(second), GET_Y_LPARAM(second)};
        int row = ListView_HitTest(control, &hit);
        if (hoveredRow != row) { hoveredRow = row; wake(); }
        TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, control, 0};
        TrackMouseEvent(&tracking);
    }
    if (message == WM_MOUSELEAVE) { hoveredRow = -1; scrollHot = false; wake(); }
    auto result = CallWindowProcW(originalListProc, control, message, first, second);
    if (message == WM_VSCROLL || message == WM_MOUSEWHEEL || message == WM_KEYDOWN ||
        message == LVM_SETITEMSTATE || message == WM_SETFOCUS || message == WM_KILLFOCUS)
        InvalidateRect(control, nullptr, FALSE);
    return result;
}
static void showMenu(POINT point, bool sorting, bool viewMenu) {
    std::vector<ui::MenuItem> items;
    if (sorting) {
        for (int column = 0; column < (inBin() ? 4 : 3); ++column) {
            std::wstring label = column == 3 ? tr::pick(L"From", L"Откуда")
                                 : column == 2 && inBin() ? tr::pick(L"Deleted", L"Удалено")
                                 : tr::get(column == 0 ? tr::FilesName : column == 1 ? tr::FilesSize : tr::FilesModified);
            items.push_back({SortBase + column, label, sortColumn == column ? (descending ? L"↓" : L"↑") : L""});
        }
    } else {
        bool empty = ListView_GetSelectedCount(list) == 0;
        ui::MenuItem newFolder{NewFolder, tr::get(tr::FilesNewFolder), L"Ctrl+Shift+N"};
        ui::MenuItem newTab{NewTab, tr::get(tr::FilesNewTab), L"Ctrl+T", glyphs::Kind::None, false, tabs.size() >= 8};
        // Right click on an item: what can be done with it. The "…" button and right click on empty space: the view.
        ui::MenuItem copyPathItem{CopyPath, tr::pick(L"Copy path", L"Копировать путь"), L"Ctrl+Shift+C"};
        ui::MenuItem propertiesItem{Properties, tr::pick(L"Properties", L"Свойства"), L"Alt+Enter"};
        ui::MenuItem terminalItem{OpenTerminal, tr::pick(L"Open terminal here", L"Открыть терминал здесь"), L"Ctrl+Alt+T"};
        std::vector<ui::MenuItem> view = {{ShowHidden, tr::get(tr::FilesHidden), hidden ? L"✓  Ctrl+H" : L"Ctrl+H"},
                                          {ToggleDetails, tr::get(tr::FilesPreview), details ? L"✓" : L""},
                                          {ViewList, tr::get(tr::FilesListView), gridView ? L"" : L"✓"},
                                          {ViewGrid, tr::get(tr::FilesGridView), gridView ? L"✓" : L""}};
        ui::MenuItem emptyItem{EmptyBin, tr::pick(L"Empty Recycle Bin", L"Очистить корзину")};
        emptyItem.danger = true;
        emptyItem.disabled = inBin() && contents.empty();
        if (inBin() && !viewMenu && !empty) {
            items = {{Restore, tr::pick(L"Restore", L"Восстановить")},
                     {OpenOrigin, tr::pick(L"Open original folder", L"Открыть исходную папку")},
                     ui::MenuItem::line(),
                     {DeleteForever, tr::pick(L"Delete permanently", L"Удалить навсегда"), L"Del"},
                     emptyItem};
        } else if (inBin()) {
            items = {emptyItem, newTab, ui::MenuItem::line()};
            items.insert(items.end(), view.begin(), view.end());
        } else if (viewMenu || empty) {
            items = {{Paste, tr::get(tr::FilesPaste), L"Ctrl+V"}, newFolder, newTab, ui::MenuItem::line()};
            items.insert(items.end(), view.begin(), view.end());
            items.insert(items.end(), {ui::MenuItem::line(), terminalItem, copyPathItem, propertiesItem});
        } else {
            items = {{Open, tr::get(tr::FilesOpen), L"Enter", glyphs::Kind::Files},
                     {Copy, tr::get(tr::FilesCopy), L"Ctrl+C"},
                     copyPathItem,
                     terminalItem,
                     {Cut, tr::get(tr::FilesCut), L"Ctrl+X"},
                     {Paste, tr::get(tr::FilesPaste), L"Ctrl+V"},
                     {Rename, tr::get(tr::FilesRename), L"F2"},
                     {Delete, tr::get(tr::FilesToRecycle), L"Del"},
                     {DeleteForever, tr::pick(L"Delete permanently", L"Удалить навсегда"), L"Shift+Del"},
                     ui::MenuItem::line(),
                     newFolder,
                     propertiesItem};
            if (auto fits = actionsForSelection(); !fits.empty()) { // "Actions ›": only what fits every selected file
                ui::MenuItem allItem, actionsItem; // one submenu level: the menu kit supports no deeper nesting
                for (auto* action : fits) {
                    ui::MenuItem target;
                    target.id = ActionBase + (int)(action - actions::registry().data());
                    target.label = tr::pick(action->en, action->ru);
                    actionsItem.sub.push_back(target);
                }
                allItem.id = ActionAll;
                allItem.label = tr::pick(L"All actions…", L"Все действия…");
                actionsItem.label = tr::pick(L"Actions", L"Действия");
                actionsItem.sub.insert(actionsItem.sub.end(), {ui::MenuItem::line(), allItem});
                items.insert(items.begin() + 8, actionsItem); // before the separator above "New folder"
            }
        }
    }
    ui::MenuPlacement placement;
    placement.at = point;
    menuOpen = true; // the folder watcher waits until the menu is gone
    int result = ui::popup(device, style, window, items, placement);
    menuOpen = false;
    if (result) action(result);
}
static void paint() {
    PAINTSTRUCT paintState{};
    BeginPaint(window, &paintState);
    auto context = target.begin(device, window);
    if (!context) { EndPaint(window, &paintState); return; }
    context->Clear(render::color(style.bg));
    ui::Canvas canvas{context, device.write, style};
    hits.clear();
    previewBounds = {};
    auto box = [&](int left, int top, int right, int bottom) { return RECT{px(left), px(top), px(right), px(bottom)}; };
    auto text = [&](const std::wstring& value, RECT bounds, float size = 13, bool muted = false, bool bold = false) {
        canvas.text(value, bounds, size, bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                    canvas.fg(muted ? .72f : 1.f));
    };
    auto button = [&](RECT bounds, int command, fileui::Icon icon, const std::wstring& label = L"", bool enabled = true, bool primary = false) {
        hits.push_back({bounds, enabled ? command : 0});
        ui::State state;
        state.hot = hoverAmount(command);
        state.pressed = commandPress.of(command);
        state.disabled = !enabled;
        if (!label.empty()) {
            ui::button(canvas, render::rect(bounds), L"", primary ? ui::Kind::Primary : ui::Kind::Normal, state);
            RECT labelBox = bounds;
            labelBox.left += px(35); labelBox.right -= px(10);
            if (primary) canvas.text(label, labelBox, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, canvas.onAccent());
            else text(label, labelBox, 12);
        } else if (state.hot || state.pressed) {
            auto lit = ui::pressedBox(render::rect(bounds), state.pressed, style.s);
            canvas.fill(lit, ui::radius::Base, command == ExitFiles ? render::color(style.danger, .3f) : canvas.fg(ui::alpha::Hover * .8f * state.hot));
            ui::pressShade(canvas, lit, ui::radius::Base, state.pressed);
        }
        RECT iconBox = bounds;
        if (!label.empty()) iconBox.right = iconBox.left + px(34);
        fileui::icon(canvas, device, icon, iconBox, primary ? canvas.onAccent() : canvas.fg(enabled ? .9f : .25f));
    };
    int width = layout.width, height = layout.height;
    canvas.fill(D2D1::RectF(0, 0, (float)width, (float)px(44)), 0, render::color(style.chrome));
    fileui::icon(canvas, device, fileui::Icon::Folder, box(14, 0, 40, 44), canvas.accent());
    text(L"Files", box(48, 0, 110, 44), 13, false, true);
    int tabWidth = std::min(px(192), (width - px(300)) / std::max(1, (int)tabs.size()));
    for (size_t index = 0; index < tabs.size(); ++index) {
        RECT tabBox{px(126) + (int)index * tabWidth, px(6), px(126) + ((int)index + 1) * tabWidth - px(4), px(43)};
        if (index == activeTab) canvas.fill(render::rect(tabBox), ui::radius::Base, render::color(style.field));
        hits.push_back({tabBox, TabBase + (int)index});
        RECT nameBox = tabBox;
        nameBox.left += px(12); nameBox.right -= px(27);
        text(leaf(tabs[index].path), nameBox, 12);
        RECT closeBox = tabBox; closeBox.left = closeBox.right - px(26);
        button(closeBox, TabCloseBase + (int)index, fileui::Icon::Close);
    }
    int plusX = px(126) + (int)tabs.size() * tabWidth;
    button({plusX, px(8), plusX + px(30), px(39)}, NewTab, fileui::Icon::Plus, L"", tabs.size() < 8);
    button({width - px(126), 0, width - px(84), px(44)}, Minimize, fileui::Icon::Minimize);
    button({width - px(84), 0, width - px(42), px(44)}, Maximize, fileui::Icon::Maximize);
    button({width - px(42), 0, width, px(44)}, ExitFiles, fileui::Icon::Close);
    ui::divider(canvas, 0, (float)width, (float)px(44));
    button(box(16, 54, 48, 88), Back, fileui::Icon::Back, L"", !tabs[activeTab].back.empty());
    button(box(52, 54, 84, 88), Forward, fileui::Icon::Forward, L"", !tabs[activeTab].forward.empty());
    button(box(88, 54, 120, 88), Up, fileui::Icon::Up);
    RECT pathBox{px(132), px(50), layout.search.left - px(44), px(92)};
    ui::field(canvas, render::rect(pathBox), addressEditing);
    if (!addressEditing) {
        hits.push_back({pathBox, FocusPath});
        breadcrumbPaths.clear();
        std::vector<std::pair<std::wstring, std::wstring>> crumbs;
        size_t cursor = directory.rfind(L"\\\\", 0) == 0 ? directory.find(L'\\', 2) : directory.find(L'\\');
        if (cursor != std::wstring::npos) {
            size_t rootEnd = cursor + 1;
            if (directory.rfind(L"\\\\", 0) == 0) {
                auto shareEnd = directory.find(L'\\', rootEnd);
                rootEnd = shareEnd == std::wstring::npos ? directory.size() : shareEnd + 1;
            }
            crumbs.push_back({directory.substr(0, rootEnd), directory.substr(0, rootEnd)});
            cursor = rootEnd;
            while (cursor < directory.size()) {
                auto end = directory.find(L'\\', cursor);
                if (end == std::wstring::npos) end = directory.size();
                crumbs.push_back({directory.substr(cursor, end - cursor), directory.substr(0, end)});
                cursor = end + 1;
            }
        } else crumbs.push_back({inBin() ? std::wstring(tr::get(tr::FilesRecycle)) : directory, directory});
        int pathX = pathBox.left + px(12);
        size_t first = 0;
        auto crumbWidth = [&](const std::wstring& label) {
            return std::min(px(150), (int)ui::measure(device.write, label, style.face, px(12))) + px(28);
        };
        int needed = 0;
        for (const auto& crumb : crumbs) needed += crumbWidth(crumb.first);
        while (needed > pathBox.right - pathX && first + 1 < crumbs.size()) {
            needed -= crumbWidth(crumbs[first].first); ++first;
        }
        for (size_t index = first; index < crumbs.size(); ++index) {
            int partWidth = std::min<int>(crumbWidth(crumbs[index].first), pathBox.right - pathX - px(4));
            RECT crumbBox{pathX, pathBox.top, pathX + partWidth, pathBox.bottom};
            breadcrumbPaths.push_back(crumbs[index].second);
            hits.push_back({crumbBox, CrumbBase + (int)breadcrumbPaths.size() - 1});
            RECT labelBox = crumbBox; labelBox.right -= px(20);
            text(crumbs[index].first, labelBox, 12, index + 1 < crumbs.size());
            if (index + 1 < crumbs.size())
                ui::chevron(canvas, (float)(crumbBox.right - px(12)), (float)(px(71)), true, canvas.fg(.5f));
            pathX += partWidth;
        }
    }
    RECT searchBox{layout.search.left - px(30), px(50), layout.search.right + px(8), px(92)};
    ui::field(canvas, render::rect(searchBox), GetFocus() == search);
    fileui::icon(canvas, device, fileui::Icon::Search,
                 {searchBox.left + px(4), px(50), searchBox.left + px(28), px(92)}, canvas.fg(.55f));
    if (!IsWindowVisible(search)) text(tr::get(tr::FilesSearch), layout.search, 12, true);
    hits.push_back({searchBox, FocusSearch});
    ui::divider(canvas, 0, (float)width, (float)px(102));
    canvas.fill(D2D1::RectF(0, (float)px(103), (float)layout.sidebar, (float)layout.bottom), 0, render::color(ui::shade(style.chrome, 88)));
    // The list scrolls when the window is too short for it (the wheel over the sidebar): the rows are drawn shifted by sidebarScroll
    // inside a clip, and what is outside the visible part takes no clicks.
    sidebarView = RECT{0, px(103), layout.sidebar, layout.bottom - px(48)};
    canvas.rt->PushAxisAlignedClip(render::rect(sidebarView), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    text(tr::get(tr::FilesFavorites), {px(22), px(116) - sidebarScroll, layout.sidebar, px(148) - sidebarScroll}, 11, true);
    int placeY = 155;
    bool driveHeading = false;
    auto clickable = [&](RECT box) { // the part of a sidebar row that is on screen
        RECT clipped{};
        return IntersectRect(&clipped, &box, &sidebarView) ? clipped : RECT{};
    };
    for (size_t index = 0; index < places.size(); ++index) {
        const auto& place = places[index];
        if (place.drive && !driveHeading) {
            placeY += 14;
            ui::divider(canvas, (float)px(20), (float)(layout.sidebar - px(20)), (float)(px(placeY) - sidebarScroll));
            text(tr::get(tr::FilesDevices), {px(22), px(placeY + 8) - sidebarScroll, layout.sidebar, px(placeY + 40) - sidebarScroll}, 11, true);
            placeY += 48; driveHeading = true;
        }
        int rowHeight = ui::density::rows(place.drive ? 66 : 38);
        RECT row{px(10), px(placeY) - sidebarScroll, layout.sidebar - px(10), px(placeY + rowHeight) - sidebarScroll};
        if (row.bottom < sidebarView.top || row.top > sidebarView.bottom) { // not on screen
            placeY += rowHeight;
            continue;
        }
        bool selected = !_wcsicmp(place.path.c_str(), directory.c_str());
        ui::State state; state.hot = dropCommand == PlaceBase + (int)index ? 1.f : hoverAmount(PlaceBase + (int)index);
        state.pressed = commandPress.of(PlaceBase + (int)index);
        if (style.clarity && selected) state.hot = 1.f; // a sidebar keeps a grey selection, as in Finder
        ui::row(canvas, render::rect(row), L"", L"", nullptr, selected && !style.clarity, state);
        hits.push_back({clickable(row), PlaceBase + (int)index});
        {
            RECT iconBox{px(18), row.top, px(46), row.top + px(36)};
            D2D1_COLOR_F ink = canvas.fg(.85f);
            switch (place.icon) { // every place keeps its own colour, the drives stay neutral
                case fileui::Icon::Home: ink = canvas.accent(); break;
                case fileui::Icon::Desktop: ink = render::color(fileui::tint(style, fileui::Kind::Document)); break;
                case fileui::Icon::Download: ink = render::color(fileui::tint(style, fileui::Kind::Code)); break;
                case fileui::Icon::File: ink = render::color(fileui::tint(style, fileui::Kind::Folder)); break;
                case fileui::Icon::Picture: ink = render::color(fileui::tint(style, fileui::Kind::Image)); break;
                case fileui::Icon::Music: ink = render::color(fileui::tint(style, fileui::Kind::Audio)); break;
                default: break;
            }
            if (place.icon != fileui::Icon::Drive) iconTile(canvas, iconBox, ink);
            fileui::icon(canvas, device, place.icon, iconBox, ink);
        }
        text(place.label, {px(54), row.top, row.right - px(4), row.top + px(36)}, 12);
        if (place.drive && place.total) {
            float left = (float)px(55), right = (float)(row.right - px(10)), top = (float)(row.top + px(38));
            canvas.fill(D2D1::RectF(left, top, right, top + px(3)), 2, canvas.fg(.12f));
            float usedShare = 1.f - (float)place.free / place.total; // the bar turns amber, then red, as the disk fills
            canvas.fill(D2D1::RectF(left, top, left + (right - left) * usedShare, top + px(3)), 2, render::color(usedShare > .9f ? style.danger : usedShare > .75f ? style.warning : fileui::tint(style, fileui::Kind::Program)));
            text(tr::format(tr::get(tr::FilesOf), fileui::size(place.free)),
                 {px(55), row.top + px(44), row.right, row.bottom}, 11, true);
        }
        placeY += rowHeight;
    }
    canvas.rt->PopAxisAlignedClip();
    sidebarContentEnd = px(placeY) + px(12);
    sidebarScroll = std::clamp(sidebarScroll, 0, std::max(0, sidebarContentEnd - (int)sidebarView.bottom));
    { // the recycle bin: a place like the others (selected while shown), with its item count
        RECT binBox{px(10), layout.bottom - px(48), layout.sidebar - px(10), layout.bottom - px(10)};
        hits.push_back({binBox, RecycleView});
        ui::State state;
        state.hot = dropCommand == RecycleView ? 1.f : hoverAmount(RecycleView);
        state.pressed = commandPress.of(RecycleView);
        if (style.clarity && inBin()) state.hot = 1.f;
        ui::row(canvas, render::rect(binBox), L"", L"", nullptr, inBin() && !style.clarity, state);
        fileui::icon(canvas, device, fileui::Icon::Trash, {px(20), binBox.top, px(44), binBox.bottom}, canvas.fg(.85f));
        text(tr::get(tr::FilesRecycle), {px(54), binBox.top, binBox.right - px(40), binBox.bottom}, 12);
        if (binKnown && binItems)
            canvas.text(std::to_wstring(binItems), {binBox.right - px(48), binBox.top, binBox.right - px(10), binBox.bottom}, 11,
                        DWRITE_FONT_WEIGHT_NORMAL, canvas.fg(.6f), DWRITE_TEXT_ALIGNMENT_TRAILING);
    }
    canvas.fill(D2D1::RectF((float)layout.sidebar, (float)px(103), (float)layout.sidebar + 1, (float)layout.bottom), 0, canvas.fg(.08f));
    int contentX = layout.sidebar + px(20);
    if (inBin()) { // the bin's own actions instead of the clipboard and "New folder"
        bool any = ListView_GetSelectedCount(list) != 0;
        button({contentX, px(112), contentX + px(150), px(144)}, Restore, fileui::Icon::Back,
               tr::pick(L"Restore", L"Восстановить"), any);
        button({contentX + px(160), px(112), contentX + px(330), px(144)}, DeleteForever, fileui::Icon::Close,
               tr::pick(L"Delete permanently", L"Удалить навсегда"), any);
        RECT emptyBox{layout.right - px(330), px(112), layout.right - px(200), px(144)};
        hits.push_back({emptyBox, contents.empty() ? 0 : EmptyBin});
        ui::State state;
        state.hot = hoverAmount(EmptyBin);
        state.pressed = commandPress.of(EmptyBin);
        state.disabled = contents.empty();
        ui::button(canvas, render::rect(emptyBox), tr::pick(L"Empty bin", L"Очистить"), ui::Kind::Danger, state);
    } else {
        button({contentX, px(112), contentX + px(132 * std::max(1.f, ui::font::Percent / 100.f)), px(144)}, NewFolder, fileui::Icon::Plus, tr::get(tr::FilesNewFolder), true, true);
        button({contentX + px(146), px(112), contentX + px(180), px(144)}, Copy, fileui::Icon::Copy, L"", ListView_GetSelectedCount(list) != 0);
        button({contentX + px(182), px(112), contentX + px(216), px(144)}, Cut, fileui::Icon::Cut, L"", ListView_GetSelectedCount(list) != 0);
        button({contentX + px(218), px(112), contentX + px(252), px(144)}, Paste, fileui::Icon::Paste);
    }
    button({layout.right - px(186), px(112), layout.right - px(152), px(144)}, ToggleGrid,
           gridView ? fileui::Icon::List : fileui::Icon::Grid);
    button({layout.right - px(142), px(112), layout.right - px(108), px(144)}, Sort, fileui::Icon::Sort);
    button({layout.right - px(98), px(112), layout.right - px(64), px(144)}, ToggleDetails, fileui::Icon::Details);
    button({layout.right - px(54), px(112), layout.right - px(20), px(144)}, More, fileui::Icon::More);
    ui::divider(canvas, (float)layout.sidebar, (float)layout.right, (float)px(154));
    text(leaf(directory), {contentX, px(163), layout.right - px(20), px(195)}, 20, false, true);
    int nameWidth = ListView_GetColumnWidth(list, 0), sizeWidth = ListView_GetColumnWidth(list, 1);
    int columnLeft[] = {layout.list.left + px(10), layout.list.left + nameWidth, layout.list.left + nameWidth + sizeWidth};
    int columnRight[] = {layout.list.left + nameWidth, layout.list.left + nameWidth + sizeWidth, layout.list.right};
    if (inBin() && !gridView) { // name | from | deleted | size; "from" sorts as column 3
        RECT listClient{};
        GetClientRect(list, &listClient); // the same width the rows are laid out in (without the scrollbar)
        auto edge = binColumns(listClient.right);
        const struct { int left, right, column; const wchar_t* label; } heads[] = {
            {px(10), edge[0], 0, tr::get(tr::FilesName)},
            {edge[0], edge[1], 3, tr::pick(L"From", L"Откуда")},
            {edge[1], edge[2], 2, tr::pick(L"Deleted", L"Удалено")},
            {edge[2], layout.list.right - layout.list.left, 1, tr::get(tr::FilesSize)}};
        for (auto& head : heads) {
            RECT header{layout.list.left + head.left, px(210), layout.list.left + head.right, px(232)};
            hits.push_back({header, SortBase + head.column});
            std::wstring label = head.label;
            if (sortColumn == head.column) label += descending ? L"  ↓" : L"  ↑";
            text(label, header, 11, true);
        }
    }
    for (int column = 0; !gridView && !inBin() && column < 3; ++column) {
        RECT header{columnLeft[column], px(210), columnRight[column], px(232)};
        hits.push_back({header, SortBase + column});
        std::wstring label = tr::get(column == 0 ? tr::FilesName : column == 1 ? tr::FilesSize : tr::FilesModified);
        if (sortColumn == column) label += descending ? L"  ↓" : L"  ↑";
        text(label, header, 11, true);
    }
    ui::divider(canvas, (float)layout.list.left, (float)layout.list.right, (float)layout.top - 1);
    if (layout.right < width) {
        canvas.fill(D2D1::RectF((float)layout.right, (float)px(103), (float)width, (float)layout.bottom), 0, render::color(style.chrome));
        canvas.fill(D2D1::RectF((float)layout.right, (float)px(103), (float)layout.right + 1, (float)layout.bottom), 0, canvas.fg(.08f));
        int left = layout.right + px(22), right = width - px(22), currentY = px(180);
        text(tr::get(tr::FilesDetails), {left, px(119), right, px(151)}, 14, false, true);
        int index = ListView_GetNextItem(list, -1, LVNI_SELECTED);
        if (index >= 0 && index < (int)entries.size()) {
            const auto& entry = entries[index];
            RECT iconBox{left, px(168), left + px(36), px(212)};
            fileui::icon(canvas, device, entry.directory() ? fileui::Icon::Folder : fileui::Icon::File, iconBox, entryInk(canvas, entry));
            canvas.paragraph(entry.name, {left + px(46), px(170), right, px(212)}, 13, canvas.fg());
            text(entry.directory() ? tr::get(tr::FilesFolder) : fileui::size(entry.size),
                 {left, px(218), right, px(240)}, 11, true);
            bool folder = entry.directory(); // a folder has nothing to preview: no empty card, just its facts
            int previewBottom = folder ? px(236) : std::max(px(306), std::min(px(496), layout.bottom - px(180)));
            previewBounds = {left, px(246), right, previewBottom};
            if (!folder) ui::card(canvas, render::rect(previewBounds));
            using PreviewKind = filepreview::Kind;
            if (folder) {
            } else if (preview.kind == PreviewKind::Image) {
                if (previewTarget != context) {
                    render::release(previewBitmap);
                    previewTarget = context;
                }
                if (!previewBitmap && !preview.pixels.empty())
                    context->CreateBitmap(D2D1::SizeU(preview.width, preview.height), preview.pixels.data(), preview.width * 4,
                                          D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                                                                  D2D1_ALPHA_MODE_PREMULTIPLIED)),
                                          &previewBitmap);
                if (previewBitmap) {
                    float availableWidth = (float)(right - left - px(20));
                    float availableHeight = (float)(previewBottom - px(246) - px(20));
                    float scale = std::min(availableWidth / preview.width, availableHeight / preview.height);
                    float imageWidth = preview.width * scale, imageHeight = preview.height * scale;
                    float imageLeft = left + (right - left - imageWidth) * .5f;
                    float imageTop = px(246) + (previewBottom - px(246) - imageHeight) * .5f;
                    context->DrawBitmap(previewBitmap, D2D1::RectF(imageLeft, imageTop, imageLeft + imageWidth, imageTop + imageHeight));
                }
            } else if (preview.kind == PreviewKind::Text && !preview.text.empty()) {
                float textWidth = (float)(right - left - px(24));
                if (previewText && previewTextWidth != textWidth) render::release(previewText);
                if (!previewText) {
                    IDWriteTextFormat* format = nullptr;
                    if (SUCCEEDED(device.write->CreateTextFormat(style.face.c_str(), nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                      DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, (float)px(12), L"", &format)))
                        device.write->CreateTextLayout(preview.text.c_str(), (UINT32)preview.text.size(), format,
                                                        textWidth, 100000.f, &previewText);
                    render::release(format);
                    previewTextWidth = textWidth;
                }
                if (previewText) {
                    DWRITE_TEXT_METRICS metrics{};
                    previewText->GetMetrics(&metrics);
                    previewScrollLimit = std::max(0.f, metrics.height - (previewBottom - px(246) - px(24)));
                    previewScroll = std::clamp(previewScroll, 0.f, previewScrollLimit);
                    ID2D1SolidColorBrush* brush = nullptr;
                    context->CreateSolidColorBrush(canvas.fg(.9f), &brush);
                    context->PushAxisAlignedClip(D2D1::RectF((float)left + px(12), (float)px(258),
                                                            (float)right - px(12), (float)previewBottom - px(12)),
                                                  D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                    if (brush) context->DrawTextLayout(D2D1::Point2F((float)left + px(12), px(258) - previewScroll),
                                                        previewText, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                    context->PopAxisAlignedClip();
                    render::release(brush);
                }
            } else {
                tr::Id label = preview.kind == PreviewKind::Loading ? tr::FilesPreviewLoading :
                               preview.kind == PreviewKind::Unsupported ? tr::FilesPreviewUnsupported :
                               preview.kind == PreviewKind::Text ? tr::FilesPreviewEmpty :
                               preview.kind == PreviewKind::None ? tr::FilesChoose : tr::FilesPreviewUnavailable;
                canvas.paragraph(tr::get(label), {left + px(12), px(260), right - px(12), previewBottom - px(12)}, 12, canvas.fg(.6f));
            }
            currentY = previewBottom + px(10);
            if (preview.truncated) {
                text(tr::get(tr::FilesPreviewTruncated), {left, currentY, right, currentY + px(20)}, 11, true);
                currentY += px(22);
            }
            if (inBin()) { // where it came from and when, then put it back or look at that folder
                text(tr::pick(L"Original location", L"Исходное расположение"), {left, currentY, right, currentY + px(20)}, 11, true);
                canvas.paragraph(entry.origin, {left, currentY + px(22), right, currentY + px(56)}, 11, canvas.fg(.8f));
                if (currentY + px(104) < layout.bottom - px(100)) {
                    text(tr::pick(L"Deleted", L"Удалено"), {left, currentY + px(62), right, currentY + px(82)}, 11, true);
                    text(fileui::date(entry.deleted), {left, currentY + px(84), right, currentY + px(104)}, 11);
                }
                button({left, layout.bottom - px(92), right, layout.bottom - px(56)}, Restore, fileui::Icon::Back,
                       tr::pick(L"Put back", L"Вернуть на место"));
                button({left, layout.bottom - px(48), right, layout.bottom - px(12)}, OpenOrigin, fileui::Icon::Folder,
                       tr::pick(L"Open folder", L"Открыть папку"));
            } else {
                text(tr::get(tr::FilesModified), {left, currentY, right, currentY + px(20)}, 11, true);
                text(fileui::date(entry.modified), {left, currentY + px(22), right, currentY + px(44)}, 11);
                if (currentY + px(112) < layout.bottom - px(58)) {
                    text(tr::get(tr::FilesLocation), {left, currentY + px(56), right, currentY + px(76)}, 11, true);
                    canvas.paragraph(directory, {left, currentY + px(78), right, currentY + px(112)}, 11, canvas.fg(.8f));
                }
                button({left, layout.bottom - px(48), right, layout.bottom - px(12)},
                       Open, fileui::Icon::Forward, tr::get(tr::FilesOpen));
            }
        } else if (inBin()) { // nothing selected in the bin: how much it holds
            text(tr::pick(L"Recycle Bin", L"Корзина"), {left, currentY, right, currentY + px(20)}, 11, true);
            ULONGLONG total = 0;
            for (auto& item : contents) total += item.size;
            text(tr::pick(L"Items: ", L"Объектов: ") + std::to_wstring(contents.size()) + L" · " + fileui::size(total),
                 {left, currentY + px(22), right, currentY + px(44)}, 11);
        } else { // nothing selected: summarise the folder instead of asking the user to select something
            text(tr::get(tr::FilesLocation), {left, currentY, right, currentY + px(20)}, 11, true);
            canvas.paragraph(directory, {left, currentY + px(22), right, currentY + px(80)}, 11, canvas.fg(.8f));
        }
    }
    ui::divider(canvas, 0, (float)width, (float)layout.bottom);
    auto statusText = tr::format(tr::get(tr::FilesItems), std::to_wstring(entries.size()));
    if (inBin()) {
        ULONGLONG total = 0;
        for (auto& item : entries) total += item.size;
        statusText += L"   ·   " + fileui::size(total);
    }
    int selectedCount = ListView_GetSelectedCount(list);
    if (selectedCount) statusText += L"   ·   " + tr::format(tr::get(tr::FilesSelected), std::to_wstring(selectedCount));
    if (loadingShown) statusText = tr::pick(L"Loading…", L"Загрузка…");
    if (banner.empty()) text(statusText, {px(18), layout.bottom, width / 2, height}, 11, true);
    else {
        int barHeight = height - layout.bottom, buttonHeight = px(26), top = layout.bottom + (barHeight - buttonHeight) / 2;
        int textRight = width - px(18);
        if (!bannerPaths.empty()) {
            RECT no{width - px(18) - px(96), top, width - px(18), top + buttonHeight};
            RECT yes{no.left - px(8) - px(110), top, no.left - px(8), top + buttonHeight};
            hits.push_back({yes, BannerYes});
            hits.push_back({no, BannerNo});
            ui::State yesState, noState;
            yesState.hot = hoverAmount(BannerYes); noState.hot = hoverAmount(BannerNo);
            yesState.pressed = commandPress.of(BannerYes); noState.pressed = commandPress.of(BannerNo);
            ui::button(canvas, render::rect(yes), tr::get(tr::Confirm), ui::Kind::Destructive, yesState);
            ui::button(canvas, render::rect(no), tr::get(tr::Cancel), ui::Kind::Normal, noState);
            textRight = yes.left - px(12);
        }
        canvas.text(banner, {px(18), layout.bottom, textRight, height}, 11, DWRITE_FONT_WEIGHT_NORMAL,
                    bannerPaths.empty() ? render::color(style.danger) : canvas.fg(.9f));
    }
    target.end();
    EndPaint(window, &paintState);
}
// DWM can bring the system caption back after an activation, a restore or a monitor change; say it again each time.
static void frameless(HWND target) {
    int noFrame = 1; // DWMNCRP_DISABLED
    DwmSetWindowAttribute(target, 2 /* DWMWA_NCRENDERING_POLICY */, &noFrame, sizeof(noFrame));
}
// Light or dark system parts (scrollbars, the inline editors, the window frame) follow the palette's background.
static void applyChrome() {
    bool light = skin::isLight(style.bg);
    BOOL dark = !light;
    DwmSetWindowAttribute(window, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    // One fixed hairline colour: the default border flips between the accent (active) and grey (inactive) every time a
    // menu takes the focus, which showed as a flash around the whole window.
    COLORREF border = ui::blend(style.bg, style.fg, (int)(ui::alpha::Border * 100));
    DwmSetWindowAttribute(window, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof(border));
    for (auto edit : {address, search, ListView_GetEditControl(list)})
        if (edit) SetWindowTheme(edit, light ? L"CFD" : L"DarkMode_CFD", nullptr);
    SetWindowTheme(list, light ? L"Explorer" : L"DarkMode_Explorer", nullptr);
    ListView_SetBkColor(list, style.bg);
    ListView_SetTextColor(list, style.fg);
    auto brush = CreateSolidBrush(style.bg); // never a flash of the old colour behind unpainted areas
    if (auto old = (HBRUSH)SetClassLongPtrW(window, GCLP_HBRBACKGROUND, (LONG_PTR)brush)) DeleteObject(old);
}
// Files outlives a theme change in Settings (the shell's modules get EV_CONFIG, Files is a separate process): it
// watches the INI folder, the wallpaper colour cache and the system light/dark switch, and re-reads its colours when
// any of them really changed (the INI folder also holds the log, so a change alone is not enough).
static std::wstring themeSignature() {
    auto stamp = [](const std::wstring& path) {
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return std::wstring(L"-");
        return std::to_wstring(((ULONGLONG)data.ftLastWriteTime.dwHighDateTime << 32) | data.ftLastWriteTime.dwLowDateTime);
    };
    HIGHCONTRASTW contrast{sizeof(contrast)};
    SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0);
    return stamp(configPath) + L"|" + stamp(skin::cachePath()) + L"|" + (skin::appsUseLight() ? L"L" : L"D") +
           ((contrast.dwFlags & HCF_HIGHCONTRASTON) ? L"H" : L"");
}
static std::wstring appliedTheme;
static fileswatch::Watcher configWatch, seedWatch;
static void reloadTheme() {
    auto signature = themeSignature();
    if (signature == appliedTheme) return;
    appliedTheme = signature;
    WritePrivateProfileStringW(nullptr, nullptr, nullptr, configPath.c_str()); // drop the INI cache
    tooltip.leave();
    theme.free();
    theme.init(configPath.c_str(), dpi);
    style.init(configPath.c_str(), dpi); style.text = ui::font::Percent / 100.f; // Files draws with literal sizes: textScale applies here
    for (auto child : {address, search, list}) SendMessageW(child, WM_SETFONT, (WPARAM)theme.font, TRUE);
    applyChrome();
    render::release(previewText);
    setView(gridView); // the grid's image list and the font of the list
    SetPropW(window, L"NotNow.Files.ThemeBackground", (HANDLE)(UINT_PTR)(style.bg + 1));
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
}
static void watchTheme() {
    auto folder = configPath.substr(0, configPath.find_last_of(L"\\/"));
    auto cache = skin::cachePath();
    configWatch.watch(folder, window, ThemeChanged, ThemeGone);
    seedWatch.watch(cache.substr(0, cache.find_last_of(L"\\/")), window, ThemeChanged, ThemeGone);
    appliedTheme = themeSignature();
}
static LRESULT CALLBACK proc(HWND control, UINT message, WPARAM first, LPARAM second) {
    switch (message) {
        case PreviewReady: {
            auto result = previewWorker.take();
            if (result.kind != filepreview::Kind::None) {
                preview = std::move(result);
                render::release(previewBitmap);
                render::release(previewText);
                previewScroll = 0;
                SetPropW(control, L"NotNow.Files.Preview", (HANDLE)(UINT_PTR)preview.kind);
                InvalidateRect(control, nullptr, FALSE);
            }
            return 0;
        }
        case DropReady: {
            std::unique_ptr<DropJob> job((DropJob*)second);
            if (job->folder == files::dnd::BinTarget) { // dropped on the bin: the same move to the bin as the Del key
                auto from = files::doubleNull(job->paths);
                SHFILEOPSTRUCTW op{};
                op.hwnd = control;
                op.wFunc = FO_DELETE;
                op.pFrom = from.data();
                op.fFlags = FOF_ALLOWUNDO;
                int code = SHFileOperationW(&op);
                if (code && !op.fAnyOperationsAborted) error(tr::get(tr::FilesDeleteError), code);
            } else {
                auto result = files::transfer(control, job->paths, job->folder, job->move);
                if (result.code && !result.cancelled) error(tr::get(tr::FilesPasteError), result.code);
            }
            refresh(false);
            return 0;
        }
        case ListReady: {
            std::unique_ptr<files::ListJob> job((files::ListJob*)second);
            if (job) applyList(*job);
            return 0;
        }
        case DirChanged: { // debounce: 250 ms after the last change, but at least once a second while changes keep coming
            if (first != watcher.current()) return 0;
            auto now = GetTickCount64();
            if (!changeFirst) changeFirst = now;
            SetTimer(control, RefreshTimer, now - changeFirst >= 1000 ? 1 : 250, nullptr);
            return 0;
        }
        case DirGone: {
            std::unique_ptr<std::wstring> survivor((std::wstring*)second);
            if (first != watcher.current()) return 0;
            watcher.stop();
            KillTimer(control, RefreshTimer);
            if (survivor && !survivor->empty() && !GetPropW(control, L"NotNow.Files.Loading")) {
                navigate(*survivor, Visit::Stay, {}, false);
                banner = tr::pick(L"The folder was removed or renamed", L"Папка была удалена или переименована");
                bannerPaths.clear();
            }
            return 0;
        }
        case ThemeChanged: SetTimer(control, ThemeTimer, 300, nullptr); return 0;
        case BinChanged: { // something went into or out of the bin (any program): count again, re-read it when shown
            PIDLIST_ABSOLUTE* items = nullptr;
            LONG event = 0;
            if (auto lock = SHChangeNotification_Lock((HANDLE)first, (DWORD)second, &items, &event)) SHChangeNotification_Unlock(lock);
            SetTimer(control, BinTimer, 400, nullptr);
            return 0;
        }
        case BinCount: {
            std::unique_ptr<ULONGLONG[]> result((ULONGLONG*)second);
            if (result) {
                binItems = result[0];
                binBytes = result[1];
                binKnown = true;
                SetPropW(control, L"NotNow.Files.BinItems", (HANDLE)(UINT_PTR)(binItems + 1));
                InvalidateRect(control, nullptr, FALSE);
            }
            return 0;
        }
        case ThemeGone: delete (std::wstring*)second; return 0;
        case WM_SETTINGCHANGE: case WM_SYSCOLORCHANGE:
            // The light/dark switch, high contrast or a new wallpaper (the shell rewrites the colour cache ~1 s later).
            SetTimer(control, ThemeTimer, 1500, nullptr);
            break;
        case WM_NCCALCSIZE: if (first) return 0; break;
        // The window draws its own title row: stop DWM from painting the system caption on top of it on activation.
        case WM_NCACTIVATE: return DefWindowProcW(control, message, first, -1);
        case WM_NCPAINT: return 0;
        case WM_NCHITTEST: {
            POINT point{GET_X_LPARAM(second), GET_Y_LPARAM(second)};
            ScreenToClient(control, &point);
            RECT client{}; GetClientRect(control, &client);
            if (!IsZoomed(control)) {
                bool left = point.x < px(6), right = point.x >= client.right - px(6);
                bool top = point.y < px(6), bottom = point.y >= client.bottom - px(6);
                if (top) return left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
                if (bottom) return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
                if (left) return HTLEFT;
                if (right) return HTRIGHT;
            }
            if (point.y < px(44) && !hitCommand(point)) return HTCAPTION;
            return HTCLIENT;
        }
        case WM_GETMINMAXINFO: {
            auto limits = (MINMAXINFO*)second;
            limits->ptMinTrackSize = {px(860), px(520)};
            MONITORINFO monitor{sizeof(monitor)};
            if (GetMonitorInfoW(MonitorFromWindow(control, MONITOR_DEFAULTTONEAREST), &monitor)) {
                limits->ptMaxPosition = {monitor.rcWork.left - monitor.rcMonitor.left, monitor.rcWork.top - monitor.rcMonitor.top};
                limits->ptMaxSize = {monitor.rcWork.right - monitor.rcWork.left, monitor.rcWork.bottom - monitor.rcWork.top};
            }
            return 0;
        }
        case WM_SIZE: frameless(control); arrange(); return 0;
        case WM_DPICHANGED: {
            tooltip.leave();
            render::release(previewText);
            dpi = HIWORD(first);
            theme.free(); theme.init(configPath.c_str(), dpi);
            style.init(configPath.c_str(), dpi); style.text = ui::font::Percent / 100.f; // Files draws with literal sizes: textScale applies here
            for (auto child : {address, search, list}) SendMessageW(child, WM_SETFONT, (WPARAM)theme.font, TRUE);
            auto bounds = (RECT*)second;
            SetWindowPos(control, nullptr, bounds->left, bounds->top, bounds->right - bounds->left, bounds->bottom - bounds->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            arrange();
            setView(gridView);
            SetPropW(control, L"NotNow.Files.Dpi", (HANDLE)(UINT_PTR)dpi);
            return 0;
        }
        case WM_MEASUREITEM: ((MEASUREITEMSTRUCT*)second)->itemHeight = px(ui::density::rows(38)); return TRUE;
        case WM_DRAWITEM: return TRUE;
        case WM_COMMAND:
            if ((HWND)second == search && HIWORD(first) == EN_CHANGE) {
                tabs[activeTab].query = title(search);
                ShowWindow(search, GetFocus() == search || !tabs[activeTab].query.empty() ? SW_SHOW : SW_HIDE);
                populate();
                return 0;
            }
            if ((HWND)second == search && (HIWORD(first) == EN_KILLFOCUS || HIWORD(first) == EN_SETFOCUS)) {
                if (HIWORD(first) == EN_KILLFOCUS && title(search).empty()) ShowWindow(search, SW_HIDE);
                InvalidateRect(control, nullptr, FALSE);
                return 0;
            }
            if ((HWND)second == address) {
                if (HIWORD(first) == EN_KILLFOCUS) {
                    addressEditing = false; ShowWindow(address, SW_HIDE);
                    InvalidateRect(control, nullptr, FALSE);
                }
                return 0;
            }
            action(LOWORD(first));
            return 0;
        case WM_NOTIFY: {
            auto info = (NMHDR*)second;
            if (info->hwndFrom != list) break;
            if (info->code == LVN_ITEMCHANGED) { updateDetails(); return 0; }
            if (info->code == NM_DBLCLK) { openSelected(); return 0; }
            if (info->code == LVN_BEGINDRAG) { // the selection leaves for Explorer, a browser, a mail client...
                auto paths = selected();
                if (!inBin() && !paths.empty() && files::dnd::drag(paths)) refresh(false);
                return 0;
            }
            if (info->code == LVN_BEGINLABELEDITW) {
                auto edit = ListView_GetEditControl(list);
                SetWindowTheme(edit, skin::isLight(style.bg) ? L"CFD" : L"DarkMode_CFD", nullptr);
                SendMessageW(edit, WM_SETFONT, (WPARAM)theme.font, TRUE);
                return FALSE;
            }
            if (info->code == LVN_ENDLABELEDITW) {
                auto change = (NMLVDISPINFOW*)second;
                if (!change->item.pszText || change->item.iItem < 0 || change->item.iItem >= (int)entries.size()) return FALSE;
                DWORD code = 0;
                if (!files::validLeaf(change->item.pszText)) { error(tr::get(tr::FilesInvalidName), ERROR_INVALID_NAME); return FALSE; }
                if (!files::rename(directory, entries[change->item.iItem].name, change->item.pszText, code)) {
                    error(tr::get(tr::FilesRenameError), code); return FALSE;
                }
                renamedTo = change->item.pszText;
                PostMessageW(control, WM_COMMAND, Refresh, 0);
                return TRUE;
            }
            if (info->code == LVN_KEYDOWN) {
                auto key = (NMLVKEYDOWN*)second;
                if (key->wVKey == VK_RETURN) openSelected();
                if (key->wVKey == VK_DELETE) { // Shift+Del and Del in the bin: delete for good (asks in a modal card)
                    if (inBin() || (GetKeyState(VK_SHIFT) & 0x8000)) deleteForever();
                    else removeSelected();
                }
                {
                    // The preview key of `[keys] peek` (Space by default); with the preview off, Space still toggles the pane.
                    UINT mods = 0, vk = VK_SPACE;
                    if (!parseHotkey(ini(configPath.c_str(), L"keys", L"peek", L"Space"), mods, vk)) mods = 0, vk = VK_SPACE;
                    mods &= ~(UINT)MOD_NOREPEAT;
                    UINT held = (GetKeyState(VK_CONTROL) < 0 ? MOD_CONTROL : 0) | (GetKeyState(VK_MENU) < 0 ? MOD_ALT : 0) | (GetKeyState(VK_SHIFT) < 0 ? MOD_SHIFT : 0) |
                                ((GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0) ? MOD_WIN : 0);
                    bool enabled = GetPrivateProfileIntW(L"peek", L"enabled", 1, configPath.c_str()) != 0;
                    if (enabled && key->wVKey == vk && held == mods) openPeek();
                    else if (!enabled && key->wVKey == VK_SPACE) action(ToggleDetails);
                }
                if (key->wVKey == VK_BACK) action(Up);
                return 0;
            }
            break;
        }
        case WM_CONTEXTMENU: {
            if ((HWND)first != list) break;
            POINT point{GET_X_LPARAM(second), GET_Y_LPARAM(second)};
            if (point.x == -1 && point.y == -1) {
                RECT row{};
                int selectedIndex = ListView_GetNextItem(list, -1, LVNI_SELECTED);
                if (selectedIndex >= 0) ListView_GetItemRect(list, selectedIndex, &row, LVIR_BOUNDS);
                point = {px(20), row.bottom};
                ClientToScreen(list, &point);
            }
            showMenu(point);
            return 0;
        }
        case WM_MOUSEMOVE: {
            POINT point{GET_X_LPARAM(second), GET_Y_LPARAM(second)};
            int command = hitCommand(point);
            if (command != hoverCommand) { hoverCommand = command; wake(); }
            tr::Id caption = tr::Count;
            switch (command) {
                case Back: caption = tr::FilesBack; break;
                case Forward: caption = tr::FilesForward; break;
                case Up: caption = tr::FilesUp; break;
                case Copy: caption = tr::FilesCopy; break;
                case Cut: caption = tr::FilesCut; break;
                case Paste: caption = tr::FilesPaste; break;
                case Sort: caption = tr::FilesSort; break;
                case ToggleDetails: caption = tr::FilesPreview; break;
                case ToggleGrid: caption = gridView ? tr::FilesListView : tr::FilesGridView; break;
                case NewTab: caption = tr::FilesNewTab; break;
            }
            if (caption != tr::Count) {
                for (const auto& hit : hits) if (hit.command == command) {
                    RECT anchor = hit.box;
                    MapWindowPoints(control, nullptr, (POINT*)&anchor, 2);
                    tooltip.hover(device, style, tr::get(caption), anchor, ui::TipSide::Below);
                    break;
                }
            } else tooltip.leave();
            TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, control, 0}; TrackMouseEvent(&tracking);
            return 0;
        }
        case WM_MOUSELEAVE: tooltip.leave(); hoverCommand = 0; wake(); return 0;
        case WM_LBUTTONDOWN: {
            tooltip.leave();
            pressedCommand = hitCommand({GET_X_LPARAM(second), GET_Y_LPARAM(second)});
            if (pressedCommand) {
                SetCapture(control);
                commandPress.down(pressedCommand);
                wake();
            }
            InvalidateRect(control, nullptr, FALSE);
            return 0;
        }
        case WM_LBUTTONUP: {
            int command = hitCommand({GET_X_LPARAM(second), GET_Y_LPARAM(second)});
            int pressed = pressedCommand;
            pressedCommand = 0;
            commandPress.up();
            wake();
            if (GetCapture() == control) ReleaseCapture();
            if (command && command == pressed) action(command);
            InvalidateRect(control, nullptr, FALSE);
            return 0;
        }
        case WM_XBUTTONUP: // the back and forward buttons of the mouse
            if (GET_XBUTTON_WPARAM(first) == XBUTTON1) action(Back);
            else if (GET_XBUTTON_WPARAM(first) == XBUTTON2) action(Forward);
            return TRUE;
        case WM_APPCOMMAND: // the same buttons when the control under the pointer turned them into a command (and multimedia keys)
            if (GET_APPCOMMAND_LPARAM(second) == APPCOMMAND_BROWSER_BACKWARD) {
                action(Back);
                return TRUE;
            }
            if (GET_APPCOMMAND_LPARAM(second) == APPCOMMAND_BROWSER_FORWARD) {
                action(Forward);
                return TRUE;
            }
            break;
        case WM_CAPTURECHANGED: pressedCommand = 0; commandPress.up(); wake(); InvalidateRect(control, nullptr, FALSE); return 0;
        case WM_COPYDATA: { // the quick preview moved to another file: select it here (NotNowPeek.exe, `--owner`)
            auto data = (COPYDATASTRUCT*)second;
            if (data && data->dwData == 0x4B454550 && data->lpData && data->cbData >= sizeof(wchar_t)) {
                std::wstring path((const wchar_t*)data->lpData, data->cbData / sizeof(wchar_t));
                while (!path.empty() && path.back() == L'\0') path.pop_back();
                auto cut = path.find_last_of(L"\\/");
                if (cut != std::wstring::npos && !_wcsicmp(path.substr(0, cut).c_str(), directory.c_str())) {
                    auto name = path.substr(cut + 1);
                    for (size_t i = 0; i < entries.size(); ++i)
                        if (!_wcsicmp(entries[i].name.c_str(), name.c_str())) {
                            ListView_SetItemState(list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
                            ListView_SetItemState(list, (int)i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                            ListView_EnsureVisible(list, (int)i, FALSE);
                            break;
                        }
                }
            }
            return TRUE;
        }
        case WM_MOUSEWHEEL: {
            POINT point{GET_X_LPARAM(second), GET_Y_LPARAM(second)};
            ScreenToClient(control, &point);
            if (PtInRect(&sidebarView, point)) {
                int limit = std::max(0, sidebarContentEnd - (int)sidebarView.bottom);
                int moved = std::clamp(sidebarScroll - GET_WHEEL_DELTA_WPARAM(first) * px(60) / 120, 0, limit);
                if (moved != sidebarScroll) {
                    sidebarScroll = moved;
                    InvalidateRect(control, nullptr, FALSE);
                }
                return 0;
            }
            if (PtInRect(&previewBounds, point) && preview.kind == filepreview::Kind::Text) {
                previewScroll = std::clamp(previewScroll - GET_WHEEL_DELTA_WPARAM(first) * px(48) / 120.f, 0.f, previewScrollLimit);
                InvalidateRect(control, &previewBounds, FALSE);
            }
            return 0;
        }
        case WM_TIMER: {
            if (first == LoadingTimer) { // the listing takes a while: say so (the old folder stays on screen meanwhile)
                KillTimer(control, LoadingTimer);
                loadingShown = true;
                InvalidateRect(control, nullptr, FALSE);
                return 0;
            }
            if (first == BinTimer) {
                KillTimer(control, BinTimer);
                countBin();
                if (inBin()) { // the same debounce and wait-for-the-user rules as a watched folder
                    if (!changeFirst) changeFirst = GetTickCount64();
                    SetTimer(control, RefreshTimer, 1, nullptr);
                }
                return 0;
            }
            if (first == ThemeTimer) {
                KillTimer(control, ThemeTimer);
                reloadTheme();
                return 0;
            }
            if (first == RefreshTimer) {
                KillTimer(control, RefreshTimer);
                // Do not pull the list from under the user: an open name editor, a rubber-band selection, an open
                // menu or the delete question wait; a navigation in flight brings fresh contents anyway.
                if (GetPropW(control, L"NotNow.Files.Loading")) { changeFirst = 0; return 0; }
                if (ListView_GetEditControl(list) || GetCapture() == list || menuOpen || !bannerPaths.empty()) {
                    SetTimer(control, RefreshTimer, 250, nullptr);
                    return 0;
                }
                changeFirst = 0;
                refresh(false);
                return 0;
            }
            frames.ack();
            double now = vsync::nowMs();
            float elapsed = (float)std::min(.05, (now - lastFrame) / 1000.0);
            lastFrame = now;
            bool moving = commandPress.step(elapsed, ui::reducedMotion());
            if (hoverCommand) hoverAmounts.try_emplace(hoverCommand, 0);
            if (hoveredRow >= 0) hoverAmounts.try_emplace(900 + hoveredRow, 0);
            if (scrollHot) hoverAmounts.try_emplace(ScrollHot, 0);
            for (auto iterator = hoverAmounts.begin(); iterator != hoverAmounts.end();) {
                bool on = iterator->first == hoverCommand || iterator->first == 900 + hoveredRow ||
                          (iterator->first == ScrollHot && scrollHot);
                moving |= ui::approach(iterator->second, on ? 1.f : 0.f, elapsed, ui::time::Hover);
                if (!on && !iterator->second) iterator = hoverAmounts.erase(iterator);
                else ++iterator;
            }
            InvalidateRect(control, nullptr, FALSE);
            InvalidateRect(list, nullptr, FALSE);
            if (!moving) frames.enable(false);
            return 0;
        }
        case WM_CTLCOLOREDIT:
            SetTextColor((HDC)first, style.fg);
            SetBkColor((HDC)first, style.field);
            SetDCBrushColor((HDC)first, style.field);
            return (LRESULT)GetStockObject(DC_BRUSH);
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: paint(); return 0;
        case WM_ACTIVATE: frameless(control); if (LOWORD(first) == WA_INACTIVE) tooltip.leave(); break;
        case WM_SHOWWINDOW: case WM_DISPLAYCHANGE: case WM_DWMCOMPOSITIONCHANGED: frameless(control); break;
        case WM_DESTROY:
            RevokeDragDrop(list);
            RevokeDragDrop(control);
            ++files::listGeneration; // running listings stop early
            watcher.stop(500);
            configWatch.stop(500);
            seedWatch.stop(500);
            if (binNotify) SHChangeNotifyDeregister(binNotify);
            binNotify = 0;
            previewWorker.stop(); tooltip.destroy(); frames.stop(); return 0;
        case WM_NCDESTROY: { // results posted just before the window went away would never be delivered: free them
            // PeekMessage hands out a pending WM_QUIT whatever the filter, so the quit is posted only after this.
            MSG stale{};
            while (PeekMessageW(&stale, control, ListReady, ListReady, PM_REMOVE)) delete (files::ListJob*)stale.lParam;
            while (PeekMessageW(&stale, control, DirGone, DirGone, PM_REMOVE)) delete (std::wstring*)stale.lParam;
            while (PeekMessageW(&stale, control, DropReady, DropReady, PM_REMOVE)) delete (DropJob*)stale.lParam;
            while (PeekMessageW(&stale, control, ThemeGone, ThemeGone, PM_REMOVE)) delete (std::wstring*)stale.lParam;
            while (PeekMessageW(&stale, control, BinCount, BinCount, PM_REMOVE)) delete[] (ULONGLONG*)stale.lParam;
            PostQuitMessage(0);
            break;
        }
    }
    return DefWindowProcW(control, message, first, second);
}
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
