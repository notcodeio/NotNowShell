#pragma once
// Part of launcher.cpp: Start menu and Store app scanning and index composition
static bool indexed = false;
static bool memoryActionsIncluded = false;
static bool ribbonActionsIncluded = false;
static bool groupActionsIncluded = false;
static bool ribbonActionsEnabled() {
    return ini(host.config, L"windows", L"layout") == L"ribbon" && GetPrivateProfileIntW(L"modules", L"windows", 1, host.config);
}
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
static void filter(bool keepSelection = false);
// The target of the selected row, taken by whoever replaces `apps`/`hits` BEFORE the swap (the indexes in `results` mean
// nothing after it); filter(true) uses it instead of reading the stale row.
static std::wstring selectionHint;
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
    helper += L"\\NotNowApps.exe";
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
                if (uninstaller(name)) continue; // "Uninstall X" shortcuts are not apps anyone looks for
                found.push_back({name, path});
                if (ext == L".url") {
                    wchar_t url[1024];
                    GetPrivateProfileStringW(L"InternetShortcut", L"URL", L"", url, 1024, path.c_str());
                    std::wstring u = url;
                    found.back().game = u.rfind(L"steam://", 0) == 0 || u.rfind(L"com.epicgames", 0) == 0 ||
                                        u.find(L"rungameid") != std::wstring::npos;
                }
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
            if (s.substr(0, pos) == L"File Manager")
                if (target.empty()) target = L"explorer.exe";
            if (!target.empty()) {
                apps.push_back({s.substr(0, pos), target});
                apps.back().custom = s.substr(0, pos) != L"File Manager"; // that key is also the file manager setting
            }
        }
    }
    // The configured "Settings=ms-settings:" entry is Windows' own settings app: localize it like the actions.
    for (auto& app : apps)
        if (app.target == L"ms-settings:" && _wcsicmp(app.name.c_str(), L"Settings") == 0) {
            app.name = tr::get(tr::WinSettings);
            app.alias = tr::get(tr::WinSettings, !tr::russian());
        }
    // NotNow Shell's own actions: shown in the UI language, still found by their name in the other one.
    const struct {
        const wchar_t* target;
        tr::Id id;
        // Sound, network and power are on the panel and in the quick settings: not repeated here. Settings and Windows settings
        // come from the gear in the footer; typing "settings" still finds both.
    } actions[] = {{L"action:files", tr::ActFiles}, {L"action:settings", tr::ActSettings}};
    for (auto& action : actions) {
        if (!wcscmp(action.target, L"action:settings") && !GetPrivateProfileIntW(L"modules", L"settings", 1, host.config)) continue;
        apps.push_back({tr::get(action.id), action.target});
        apps.back().alias = tr::get(action.id, !tr::russian());
    }
    // NotNow Shell's own settings by name: typing "transparency" or "прозрачность" finds the row and opens its page. Search only (systemRow), behind programs.
    {
        auto languageNow = tr::forced();
        std::set<std::wstring> seen;
        for (auto& field : preferences::fields()) {
            if (field.group == preferences::NoPage || field.section.empty() || field.section[0] == L'@') continue;
            auto name = preferences::fieldName(field);
            if (name.empty() || name == tr::get(tr::ActSettings) || !seen.insert(name).second) continue;
            tr::forced() = tr::russian() ? 1 : 2; // the same name in the other language, so both find it
            auto other = preferences::fieldName(field);
            tr::forced() = languageNow;
            int page = field.group; // a row shown on another page (block K) opens that page; a row left to the INI is not offered
            if (preferences::offPage(field)) {
                if (field.section == L"ui") page = preferences::AboutGroup;
                else if (field.section == L"explorer" || field.section == L"modules") page = preferences::AdvancedGroup;
                else if (field.section != L"appearance" && field.section != L"clock") continue; // the panel's look: the Panel page and its editor
            }
            apps.push_back({name, L"action:setting:" + std::to_wstring(page)});
            apps.back().alias = other + L" " + preferences::groupName(page);
        }
        tr::forced() = languageNow;
    }
    // The screenshot tool by search: its keys belong to Windows by default (3.11.2026, owner), so this is the way in without them.
    apps.push_back({tr::pick(L"Screenshot or screen recording", L"Снимок или запись экрана"), L"action:snip"});
    apps.back().alias = L"Screenshot screen recording GIF video снимок скриншот запись гиф видео"; // found in either language
    // Windows 11 settings pages by name or synonym ("обновления", "printer"): search only (systemRow), behind programs.
    {
        unsigned count = 0;
        auto* table = winsettings::pages(count);
        for (unsigned i = 0; i < count; ++i) {
            apps.push_back({tr::pick(table[i].en, table[i].ru), table[i].uri});
            apps.back().alias = std::wstring(tr::pick(table[i].ru, table[i].en)) + L" " + table[i].words;
        }
    }
    memoryActionsIncluded = tilememory::enabled(host.config);
    ribbonActionsIncluded = ribbonActionsEnabled();
    groupActionsIncluded = ini(host.config,L"windows",L"layout")==L"groups" && GetPrivateProfileIntW(L"modules",L"windows",1,host.config);
    if(groupActionsIncluded){apps.push_back({tr::get(tr::GroupJoinWith),L"action:group-windows"});apps.back().alias=tr::get(tr::GroupJoinWith,!tr::russian());}
    if (ribbonActionsIncluded)
        for (auto action : {std::make_pair(L"action:ribbon-previous", tr::RibbonPrevious), std::make_pair(L"action:ribbon-next", tr::RibbonNext)}) {
            apps.push_back({tr::get(action.second), action.first});
            apps.back().alias = tr::get(action.second, !tr::russian());
        }
    if (memoryActionsIncluded)
        for (auto action : {std::make_pair(L"action:save-layout", tr::LayoutSave),
                             std::make_pair(L"action:restore-layout", tr::LayoutRestore)}) {
            apps.push_back({tr::get(action.second), action.first});
            apps.back().alias = tr::get(action.second, !tr::russian());
        }
    for (auto& app : storeApps)
        if (std::none_of(apps.begin(), apps.end(), [&](auto& existing) { return existing.target == app.target; }))
            apps.push_back(app);
    std::stable_sort(apps.begin(), apps.end(),
                     [](auto& a, auto& b) { return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0; });
    apps.erase(std::unique(apps.begin(), apps.end(),
                           [](auto& a, auto& b) { return a.name == b.name && a.target == b.target; }),
               apps.end());
    // The same app reached twice (user and common Start menu, or a shortcut and its Store entry) is listed once:
    // the first of a name wins, a Store entry gives way to a shortcut. Different programs rarely share a name exactly.
    {
        auto plain = [](const App& app) { return !app.custom && app.target.rfind(L"action:", 0) != 0 && app.target.rfind(L"ms-settings:", 0) != 0; };
        std::vector<App> unique;
        for (auto& app : apps) {
            auto same = std::find_if(unique.begin(), unique.end(), [&](const App& other) {
                return plain(app) && plain(other) && !_wcsicmp(other.name.c_str(), app.name.c_str());
            });
            if (same == unique.end()) unique.push_back(app);
            else if (same->target.rfind(L"store:", 0) == 0 && app.target.rfind(L"store:", 0) != 0) *same = app;
        }
        apps = std::move(unique);
    }
    auto pinnedList = targetList(L"pinned"), hiddenList = targetList(L"hidden");
    for (auto& app : apps) {
        app.pinned = std::find(pinnedList.begin(), pinnedList.end(), app.target) != pinnedList.end();
        app.hidden = std::find(hiddenList.begin(), hiddenList.end(), app.target) != hiddenList.end();
    }
    // `[launcher] games=` is read and folded once, not once per app (an INI read opens the file each time).
    std::vector<std::wstring> games;
    {
        auto list = ini(host.config, L"launcher", L"games", L"");
        for (size_t p = 0; p < list.size();) {
            auto e = list.find(L';', p);
            auto token = searchFold(list.substr(p, e == std::wstring::npos ? e : e - p));
            if (!token.empty()) games.push_back(std::move(token));
            if (e == std::wstring::npos) break;
            p = e + 1;
        }
    }
    auto listedGame = [&](const std::wstring& folded) {
        return std::any_of(games.begin(), games.end(), [&](const std::wstring& token) { return folded.find(token) != std::wstring::npos; });
    };
    for (auto& app : apps) {
        app.folded = searchFold(app.name);
        app.aliasFolded = searchFold(app.alias);
        app.category = app.game || listedGame(app.folded) ? CatGames : CatApps;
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
