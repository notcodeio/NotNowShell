#include "common.hpp"
#include "search.hpp"
#include "history.hpp"
#include "store_apps.hpp"
#include <atomic>
MODULE_ABI_EXPORT
struct App {
    std::wstring name, target;
    unsigned uses = 0;
    ULONGLONG last = 0;
    std::wstring folded;
};
static Host host;
static HWND window, edit;
static WNDPROC oldEdit;
static Theme theme;
static std::vector<App> apps;
static std::vector<size_t> results;
static int selected = 0, maxResults = 9, dpi = 96, row = 44;
static bool indexed = false;
static ULONGLONG builtAt = 0;
static std::vector<history::Record> recent;
static HANDLE storeProcess = nullptr, storeWait = nullptr, storeJob = nullptr;
static std::wstring storeOutput;
static UINT_PTR storeGeneration = 0;
static constexpr UINT StoreReady = WM_APP + 71;
static constexpr UINT ScanReady = WM_APP + 72;
// Start Menu shortcuts are scanned on a thread pool worker so the shared shell
// message loop (panel, tiling, tray) never blocks on the file system.
// The worker only touches `scanFound`; the UI thread reads it after ScanReady
// and always waits for the worker before starting a new scan or unloading.
static PTP_WORK scanWork = nullptr;
static std::atomic<bool> scanCancel{false};
static std::vector<App> scanFound, shortcuts, storeApps;
static UINT_PTR scanGeneration = 0;
static bool scanning = false;
static void compose();
static void filter();
static void CALLBACK storeFinished(void* generation, BOOLEAN timeout) {
    PostMessageW(window, StoreReady, timeout, (LPARAM)(UINT_PTR)generation);
}
static void stopStore() {
    ++storeGeneration;
    if (storeWait) {
        UnregisterWaitEx(storeWait, INVALID_HANDLE_VALUE);
        storeWait = nullptr;
    }
    if (storeJob) {
        CloseHandle(storeJob);
        storeJob = nullptr;
    }
    if (storeProcess) {
        if (WaitForSingleObject(storeProcess, 0) != WAIT_OBJECT_0) {
            TerminateProcess(storeProcess, 9);
            WaitForSingleObject(storeProcess, 2000);
        }
        CloseHandle(storeProcess);
        storeProcess = nullptr;
    }
    if (!storeOutput.empty()) {
        DeleteFileW(storeOutput.c_str());
        DeleteFileW((storeOutput + L".tmp").c_str());
    }
}
static void beginStore() {
    if (!GetPrivateProfileIntW(L"launcher", L"storeApps", 1, host.config) || storeProcess) return;
    wchar_t path[32768];
    GetModuleFileNameW(nullptr, path, 32768);
    std::wstring helper = path;
    helper.resize(helper.find_last_of(L"\\/"));
    helper += L"\\AetherUIApps.exe";
    storeOutput = std::wstring(host.config) + L".store-" + std::to_wstring(GetCurrentProcessId()) + L".ini";
    auto args = L"\"" + helper + L"\" --index \"" + storeOutput + L"\"";
    PROCESS_INFORMATION child{};
    storeJob = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!storeJob || !SetInformationJobObject(storeJob, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
        stopStore();
        return;
    }
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    if (!bytes) {
        stopStore();
        return;
    }
    std::vector<BYTE> attributes(bytes);
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.lpAttributeList = (LPPROC_THREAD_ATTRIBUTE_LIST)attributes.data();
    if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &bytes)) {
        stopStore();
        return;
    }
    bool assigned = UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &storeJob,
                                              sizeof(storeJob), nullptr, nullptr) != FALSE;
    bool created = assigned && CreateProcessW(helper.c_str(), args.data(), nullptr, nullptr, FALSE,
                                              CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT,
                                              nullptr, nullptr, &startup.StartupInfo, &child);
    DeleteProcThreadAttributeList(startup.lpAttributeList);
    if (!created) {
        stopStore();
        return;
    }
    storeProcess = child.hProcess;
    auto resumed = ResumeThread(child.hThread);
    CloseHandle(child.hThread);
    if (resumed == DWORD(-1)) {
        stopStore();
        return;
    }
    ++storeGeneration;
    if (!RegisterWaitForSingleObject(&storeWait, storeProcess, storeFinished, (void*)storeGeneration, 60000,
                                     WT_EXECUTEONLYONCE))
        stopStore();
}
static void acceptStore(bool timeout) {
    if (storeWait) {
        UnregisterWaitEx(storeWait, INVALID_HANDLE_VALUE);
        storeWait = nullptr;
    }
    if (!storeProcess) return;
    DWORD exitCode = STILL_ACTIVE;
    GetExitCodeProcess(storeProcess, &exitCode);
    if (!timeout && exitCode == 0 && GetPrivateProfileIntW(L"launcher", L"storeApps", 1, host.config)) {
        storeApps.clear();
        for (auto& entry : store::load(storeOutput)) storeApps.push_back({entry.name, L"store:" + entry.id});
    }
    stopStore();
    compose();
}
static void scan(std::vector<App>& found, const std::wstring& dir, int depth = 0) {
    if (depth > 12 || found.size() > 10000 || scanCancel.load(std::memory_order_relaxed)) return;
    WIN32_FIND_DATAW data;
    auto h = FindFirstFileW((dir + L"\\*").c_str(), &data);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (data.cFileName[0] == L'.' || (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        auto path = dir + L"\\" + data.cFileName;
        if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            scan(found, path, depth + 1);
        else {
            std::wstring name = data.cFileName;
            auto dot = name.find_last_of(L'.');
            if (dot == std::wstring::npos) continue;
            auto ext = name.substr(dot);
            std::transform(ext.begin(), ext.end(), ext.begin(), towlower);
            if (ext == L".lnk" || ext == L".url" || ext == L".exe") {
                name.resize(dot);
                found.push_back({name, path});
            }
        }
    } while (FindNextFileW(h, &data));
    FindClose(h);
}
static void CALLBACK scanCallback(PTP_CALLBACK_INSTANCE, void* generation, PTP_WORK) {
    std::vector<App> found;
    for (auto id : {CSIDL_PROGRAMS, CSIDL_COMMON_PROGRAMS}) {
        wchar_t path[MAX_PATH];
        if (SUCCEEDED(SHGetFolderPathW(nullptr, id, nullptr, SHGFP_TYPE_CURRENT, path))) scan(found, path);
    }
    if (scanCancel.load()) return;
    scanFound = std::move(found);
    PostMessageW(window, ScanReady, 0, (LPARAM)generation);
}
static void stopScan() {
    if (!scanWork) return;
    scanCancel = true;
    WaitForThreadpoolWorkCallbacks(scanWork, FALSE);
    CloseThreadpoolWork(scanWork);
    scanWork = nullptr;
    scanning = false;
    ++scanGeneration;
}
static void startScan() {
    stopScan();
    scanCancel = false;
    scanFound.clear();
    scanWork = CreateThreadpoolWork(scanCallback, (void*)++scanGeneration, nullptr);
    if (!scanWork) return;
    scanning = true;
    SubmitThreadpoolWork(scanWork);
}
static void acceptScan(UINT_PTR generation) {
    if (generation != scanGeneration || !scanWork) return;
    WaitForThreadpoolWorkCallbacks(scanWork, FALSE);
    CloseThreadpoolWork(scanWork);
    scanWork = nullptr;
    scanning = false;
    shortcuts = std::move(scanFound);
    scanFound.clear();
    compose();
}
// Rebuilds the visible index from cached shortcuts, INI entries, built-in actions
// and the last Store index. Cheap: no file system scan.
static void compose() {
    apps = shortcuts;
    wchar_t entries[16384];
    GetPrivateProfileSectionW(L"applications", entries, 16384, host.config);
    for (auto p = entries; *p; p += wcslen(p) + 1) {
        std::wstring s = p;
        auto pos = s.find(L'=');
        if (pos != std::wstring::npos) {
            auto target = s.substr(pos + 1);
            if (target.empty() && s.substr(0, pos) == L"File Manager") target = L"AetherUIFiles.exe";
            if (!target.empty()) apps.push_back({s.substr(0, pos), target});
        }
    }
    apps.push_back({L"Files / Файлы", L"action:files"});
    apps.push_back({L"Sound / Звук", L"action:sound"});
    apps.push_back({L"Network / Сеть Wi-Fi", L"action:network"});
    apps.push_back({L"Power / Питание", L"action:power"});
    if (GetPrivateProfileIntW(L"modules", L"settings", 1, host.config))
        apps.push_back({L"AetherUI Settings / Настройки", L"action:settings"});
    for (auto& app : storeApps)
        if (std::none_of(apps.begin(), apps.end(), [&](auto& existing) { return existing.target == app.target; }))
            apps.push_back(app);
    std::stable_sort(apps.begin(), apps.end(),
                     [](auto& a, auto& b) { return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0; });
    apps.erase(std::unique(apps.begin(), apps.end(),
                           [](auto& a, auto& b) { return a.name == b.name && a.target == b.target; }),
               apps.end());
    for (auto& app : apps) {
        app.folded = searchFold(app.name);
        for (auto& entry : recent)
            if (app.target == entry.target) {
                app.uses = entry.uses;
                app.last = entry.last;
                break;
            }
    }
    filter();
}
static void indexApps() {
    if (indexed) return;
    stopStore();
    indexed = true;
    builtAt = GetTickCount64();
    recent.clear();
    if (GetPrivateProfileIntW(L"launcher", L"history", 1, host.config))
        recent = history::load(std::wstring(host.config) + L".history.ini");
    if (!GetPrivateProfileIntW(L"launcher", L"storeApps", 1, host.config)) storeApps.clear();
    compose();
    startScan();
    beginStore();
}
static void filter() {
    auto query = searchFold(title(edit));
    std::vector<std::pair<int, size_t>> scored;
    for (size_t i = 0; i < apps.size(); ++i) {
        auto s = matchFolded(apps[i].folded, query);
        if (s >= 0) scored.push_back({s, i});
    }
    std::stable_sort(scored.begin(), scored.end(), [](auto a, auto b) {
        if (a.first != b.first) return a.first > b.first;
        if (apps[a.second].last != apps[b.second].last) return apps[a.second].last > apps[b.second].last;
        return apps[a.second].uses > apps[b.second].uses;
    });
    results.clear();
    for (auto p : scored) {
        results.push_back(p.second);
        if (results.size() >= (size_t)maxResults) break;
    }
    selected = 0;
    InvalidateRect(window, nullptr, FALSE);
}
static void execute() {
    if (!results.empty()) {
        auto target = apps[results[selected]].target;
        auto arguments = L"--config \"" + std::wstring(host.config) + L"\"";
        bool launched = false;
        if (target.rfind(L"action:", 0) == 0) {
            int action = target == L"action:files"      ? OpenFiles
                         : target == L"action:sound"    ? OpenSound
                         : target == L"action:network"  ? OpenNetwork
                         : target == L"action:power"    ? OpenPower
                         : target == L"action:settings" ? ShowSettings
                                                        : 0;
            if (action) launched = PostMessageW(host.window, EV_COMMAND, action, 0) != 0;
        } else if (target.rfind(L"store:", 0) == 0) {
            auto activation = L"--activate \"" + target.substr(6) + L"\"";
            launched = run(window, L"AetherUIApps.exe", activation.c_str());
        } else
            launched = run(window, target, target == L"AetherUIFiles.exe" ? arguments.c_str() : nullptr);
        if (launched && GetPrivateProfileIntW(L"launcher", L"history", 1, host.config)) {
            history::record(recent, target);
            history::save(std::wstring(host.config) + L".history.ini", recent);
            for (auto& app : apps)
                if (app.target == target)
                    for (auto& entry : recent)
                        if (entry.target == target) {
                            app.uses = entry.uses;
                            app.last = entry.last;
                            break;
                        }
        }
    } else {
        auto s = title(edit);
        if (!s.empty()) {
            // Explicit input may be a URL, executable, or quoted command with arguments.
            int argc = 0;
            auto argv = CommandLineToArgvW(s.c_str(), &argc);
            if (argv && argc) {
                auto file = std::wstring(argv[0]);
                std::wstring args;
                for (int i = 1; i < argc; ++i) {
                    if (i > 1) args += L" ";
                    args += L"\"" + std::wstring(argv[i]) + L"\"";
                }
                if ((INT_PTR)ShellExecuteW(window, L"open", file.c_str(), args.c_str(), nullptr, SW_SHOWNORMAL) <= 32)
                    MessageBoxW(window, L"Application could not be started.", L"AetherUI", MB_ICONERROR);
            }
            if (argv) LocalFree(argv);
        }
    }
    ShowWindow(window, SW_HIDE);
}
static void open() {
    if (IsWindowVisible(window)) {
        ShowWindow(window, SW_HIDE);
        return;
    }
    if (GetTickCount64() - builtAt > (ULONGLONG)number(host.config, L"launcher", L"refreshSeconds", 60, 5, 3600) * 1000)
        indexed = false;
    indexApps();
    POINT pt;
    GetCursorPos(&pt);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &mi);
    int width = MulDiv(640, dpi, 96), height = MulDiv(96, dpi, 96) + maxResults * row;
    width = std::min<int>(width, mi.rcWork.right - mi.rcWork.left - 24);
    height = std::min<int>(height, mi.rcWork.bottom - mi.rcWork.top - 24);
    SetWindowPos(window, HWND_TOPMOST, mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - width) / 2,
                 mi.rcWork.top + std::max<int>(12, (mi.rcWork.bottom - mi.rcWork.top - height) / 3), width, height,
                 SWP_SHOWWINDOW);
    SetWindowTextW(edit, L"");
    filter();
    SetForegroundWindow(window);
    SetFocus(edit);
}
static LRESULT CALLBACK editProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == WM_KEYDOWN) {
        if (a == VK_ESCAPE) {
            ShowWindow(window, SW_HIDE);
            return 0;
        }
        if (a == VK_RETURN) {
            execute();
            return 0;
        }
        if (a == VK_F5) {
            indexed = false;
            indexApps();
            filter();
            return 0;
        }
        if (a == VK_DOWN || a == VK_UP) {
            if (!results.empty())
                selected = (selected + (a == VK_DOWN ? 1 : (int)results.size() - 1)) % (int)results.size();
            InvalidateRect(window, nullptr, FALSE);
            return 0;
        }
    }
    return CallWindowProcW(oldEdit, w, m, a, b);
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == StoreReady) {
        if ((UINT_PTR)b == storeGeneration) acceptStore(a != 0);
        return 0;
    }
    if (m == ScanReady) {
        acceptScan((UINT_PTR)b);
        return 0;
    }
    switch (m) {
        case WM_HOTKEY: open(); return 0;
        case WM_ACTIVATE:
            if (LOWORD(a) == WA_INACTIVE) ShowWindow(w, SW_HIDE);
            return 0;
        case WM_SIZE:
            if (edit)
                MoveWindow(edit, MulDiv(22, dpi, 96), MulDiv(24, dpi, 96), LOWORD(b) - MulDiv(44, dpi, 96),
                           MulDiv(30, dpi, 96), TRUE);
            return 0;
        case WM_DPICHANGED:
            dpi = HIWORD(a);
            row = MulDiv(44, dpi, 96);
            theme.free();
            theme.init(host.config, dpi, 18);
            SendMessageW(edit, WM_SETFONT, (WPARAM)theme.font, TRUE);
            {
                auto r = (RECT*)b;
                SetWindowPos(w, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            }
            return 0;
        case WM_CTLCOLOREDIT: {
            auto dc = (HDC)a;
            SetTextColor(dc, theme.fg);
            SetBkColor(dc, theme.bg);
            return (LRESULT)theme.brush;
        }
        case WM_COMMAND:
            if (HIWORD(a) == EN_CHANGE) filter();
            return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            auto dc = BeginPaint(w, &ps);
            RECT r;
            GetClientRect(w, &r);
            FillRect(dc, &r, theme.brush);
            auto font = SelectObject(dc, theme.font);
            int top = MulDiv(76, dpi, 96);
            for (size_t i = 0; i < results.size(); ++i) {
                RECT line{16, top + (int)i * row, r.right - 16, top + ((int)i + 1) * row};
                if ((int)i == selected) {
                    auto br = CreateSolidBrush(RGB((GetRValue(theme.bg) * 3 + GetRValue(theme.accent)) / 4,
                                                   (GetGValue(theme.bg) * 3 + GetGValue(theme.accent)) / 4,
                                                   (GetBValue(theme.bg) * 3 + GetBValue(theme.accent)) / 4));
                    FillRect(dc, &line, br);
                    DeleteObject(br);
                }
                line.left += 12;
                label(dc, line, apps[results[i]].name, (int)i == selected ? theme.accent : theme.fg);
            }
            if (results.empty()) {
                RECT line{24, top, r.right - 24, top + row};
                label(dc, line, scanning ? L"Indexing Start menu…" : L"Enter — run command / URL", theme.muted);
            }
            RECT footer{24, r.bottom - 22, r.right - 24, r.bottom};
            label(dc, footer, L"F5 — обновить список · Esc — закрыть", theme.muted);
            SelectObject(dc, font);
            EndPaint(w, &ps);
            return 0;
        }
        case WM_LBUTTONUP: {
            int i = (GET_Y_LPARAM(b) - MulDiv(76, dpi, 96)) / row;
            if (GET_Y_LPARAM(b) >= MulDiv(76, dpi, 96) && i >= 0 && i < (int)results.size()) {
                selected = i;
                execute();
            }
            return 0;
        }
        case WM_MOUSEWHEEL:
            if (!results.empty()) {
                selected = std::clamp(selected + (GET_WHEEL_DELTA_WPARAM(a) > 0 ? -1 : 1), 0, (int)results.size() - 1);
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        case WM_CLOSE: ShowWindow(w, SW_HIDE); return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
extern "C" __declspec(dllexport) BOOL Start(const Host* h) {
    if (!compatibleHost()) return FALSE;
    host = *h;
    maxResults = number(h->config, L"launcher", L"maxResults", 9, 3, 15);
    startupLog(host, L"Launcher: registering class");
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"AetherUI.Launcher";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    startupLog(host, L"Launcher: creating window");
    window = CreateWindowExW(WS_EX_APPWINDOW | WS_EX_TOPMOST, wc.lpszClassName, L"AetherUI Launcher",
                             WS_POPUP | WS_BORDER, 0, 0, 640, 480, nullptr, nullptr, wc.hInstance, nullptr);
    if (!window) return FALSE;
    startupLog(host, L"Launcher: creating font");
    dpi = GetDpiForWindow(window);
    row = MulDiv(44, dpi, 96);
    theme.init(h->config, dpi, 18);
    startupLog(host, L"Launcher: creating edit");
    edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 22, 24, 596, 30, window, (HMENU)1,
                           wc.hInstance, nullptr);
    SendMessageW(edit, WM_SETFONT, (WPARAM)theme.font, TRUE);
    SendMessageW(edit, EM_SETCUEBANNER, TRUE, (LPARAM)L"Search applications or enter a command…");
    oldEdit = (WNDPROC)SetWindowLongPtrW(edit, GWLP_WNDPROC, (LONG_PTR)editProc);
    if (!bind(window, 1, h->config, L"launcher", L"Mod+Space", h->shell))
        OutputDebugStringW(L"AetherUI: launcher hotkey unavailable; open it from the panel.\n");
    return TRUE;
}
extern "C" __declspec(dllexport) void Event(UINT m, WPARAM a, LPARAM) {
    Activity active(host);
    if (m == EV_COMMAND && a == Launch)
        open();
    else if (m == EV_CONFIG) {
        stopStore();
        theme.free();
        theme.init(host.config, dpi, 18);
        SendMessageW(edit, WM_SETFONT, (WPARAM)theme.font, TRUE);
        UnregisterHotKey(window, 1);
        bind(window, 1, host.config, L"launcher", L"Mod+Space", host.shell);
        apps.clear();
        results.clear();
        recent.clear();
        indexed = false;
        maxResults = number(host.config, L"launcher", L"maxResults", 9, 3, 15);
        ShowWindow(window, SW_HIDE);
    }
}
extern "C" __declspec(dllexport) void Stop() {
    Activity active(host);
    stopScan();
    stopStore();
    UnregisterHotKey(window, 1);
    DestroyWindow(window);
    theme.free();
    apps.clear();
    results.clear();
    recent.clear();
    shortcuts.clear();
    storeApps.clear();
    scanFound.clear();
    UnregisterClassW(L"AetherUI.Launcher", GetModuleHandleW(nullptr));
}
