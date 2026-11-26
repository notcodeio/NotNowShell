#pragma once
// Part of panel.cpp: task icon loading on pool threads (window icons, shell icons, async answers)
// Icon of a window for the vertical panel: its own (WM_GETICON, class icon), else the icon of its executable.
static std::atomic<bool> iconWorkerBusy{false};
static std::atomic<ULONG_PTR> iconSequence{0};
static constexpr UINT PanelIconsReady = WM_APP + 94;
static const std::wstring& panelIconProperty() {
    static const auto name = L"NotNow.PanelIcon." + std::to_wstring(GetCurrentProcessId()) + L"." +
                             std::to_wstring((uintptr_t)&host);
    return name;
}
template<class Identity> static bool sameIconWindow(HWND window, const Identity& identity) {
    DWORD pid = 0;
    DWORD tid = GetWindowThreadProcessId(window, &pid);
    return pid && pid == identity.pid && tid == identity.tid && identity.token &&
           (ULONG_PTR)GetPropW(window, panelIconProperty().c_str()) == identity.token;
}
static HICON windowIcon(HWND w, bool& owned, ULONGLONG deadline, const PanelIconState& state) {
    owned = false;
    DWORD_PTR icon = 0;
    if (!IsHungAppWindow(w))
        for (WPARAM kind : {(WPARAM)ICON_BIG, (WPARAM)ICON_SMALL2, (WPARAM)ICON_SMALL}) {
            auto now = GetTickCount64();
            if (state.cancelled || now >= deadline) return nullptr;
            if (SendMessageTimeoutW(w, WM_GETICON, kind, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK,
                                    (UINT)std::min<ULONGLONG>(8, deadline - now), &icon) && icon)
                return (HICON)icon;
        }
    if (state.cancelled || GetTickCount64() >= deadline) return nullptr;
    if (auto h = (HICON)GetClassLongPtrW(w, GCLP_HICON)) return h;
    if (auto h = (HICON)GetClassLongPtrW(w, GCLP_HICONSM)) return h;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t path[MAX_PATH * 2];
        DWORD size = MAX_PATH * 2;
        bool got = QueryFullProcessImageNameW(process, 0, path, &size) != 0;
        CloseHandle(process);
        SHFILEINFOW info{};
        if (got && SHGetFileInfoW(path, 0, &info, sizeof(info), SHGFI_ICON | SHGFI_LARGEICON) && info.hIcon) {
            owned = true;
            return info.hIcon;
        }
    }
    return nullptr;
}
static void dropIcon(Panel::TaskIcon& i, HWND window = nullptr) {
    if (window && i.token && (ULONG_PTR)GetPropW(window, panelIconProperty().c_str()) == i.token)
        RemovePropW(window, panelIconProperty().c_str());
    render::release(i.bitmap);
    render::release(i.overlayBitmap);
    if (i.owned && i.icon) DestroyIcon(i.icon);
    i = {};
}
static void freeIcons(Panel* p) {
    p->iconState->cancelled = true;
    {
        std::lock_guard<std::mutex> lock(p->iconState->lock);
        p->iconState->ready.clear();
    }
    for (auto& entry : p->icons) dropIcon(entry.second, entry.first);
    p->icons.clear();
    p->iconOwner = {};
    render::release(p->logoBitmap);
    p->logoBitmapKey.clear();
    render::release(p->bgBitmap);
    p->bgBitmapKey.clear();
}
static void acceptIcons(Panel* p) {
    std::vector<std::unique_ptr<PanelIconAnswer>> ready;
    {
        std::lock_guard<std::mutex> lock(p->iconState->lock);
        ready.swap(p->iconState->ready);
    }
    for (auto& result : ready) {
        auto found = p->icons.find(result->window);
        if (found == p->icons.end() || found->second.token != result->token || !sameIconWindow(result->window, *result)) continue;
        auto& entry = found->second;
        entry.pending = false;
        entry.fetched = GetTickCount64();
        if (!result->icon) continue; // keep the previous usable icon on a transient failure
        render::release(entry.bitmap);
        if (entry.owned && entry.icon) DestroyIcon(entry.icon);
        entry.icon = result->icon;
        result->icon = nullptr;
        entry.owned = true;
        entry.executable = result->executable;
        entry.size = 0;
    }
}
struct PanelIconRequest { HWND window; DWORD pid, tid; ULONG_PTR token; };
struct PanelIconWork {
    HWND target;
    std::shared_ptr<PanelIconState> state;
    std::vector<PanelIconRequest> requests;
};
static void CALLBACK fetchPanelIcons(PTP_CALLBACK_INSTANCE, void* context) {
    std::unique_ptr<PanelIconWork> work((PanelIconWork*)context);
    auto deadline = GetTickCount64() + 100;
    HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    for (const auto& request : work->requests) {
        if (work->state->cancelled || GetTickCount64() >= deadline) break;
        if (!sameIconWindow(request.window, request)) continue;
        bool owned = false;
        auto raw = windowIcon(request.window, owned, deadline, *work->state);
        HICON copy = owned ? raw : raw ? CopyIcon(raw) : nullptr;
        auto answer = std::make_unique<PanelIconAnswer>();
        answer->window = request.window;
        answer->pid = request.pid;
        answer->tid = request.tid;
        answer->token = request.token;
        answer->icon = copy;
        answer->executable = owned;
        if (!sameIconWindow(request.window, request)) continue;
        std::lock_guard<std::mutex> lock(work->state->lock);
        if (!work->state->cancelled) work->state->ready.push_back(std::move(answer));
    }
    if (SUCCEEDED(co)) CoUninitialize();
    iconWorkerBusy = false;
    // No heap payload is posted. The state owns replies even if the target dies
    // before dispatch; the property rejects a recycled panel HWND.
    if (!work->state->cancelled && GetPropW(work->target, L"NotNow.PanelIconState") == work->state.get())
        PostMessageW(work->target, PanelIconsReady, 0, 0);
}
// UI work is bounded by four requests, 64 inspected entries and a 2 ms budget.
// Only one pinned callback per module may fetch icons; shell icon handlers never
// execute on the UI thread. Its 100 ms budget is checked between API calls.
static void syncIcons(Panel* p) {
    auto now = GetTickCount64();
    acceptIcons(p);
    for (auto it = p->icons.begin(); it != p->icons.end();)
        if (std::find(p->tasks.begin(), p->tasks.end(), it->first) == p->tasks.end()) {
            dropIcon(it->second, it->first);
            it = p->icons.erase(it);
        } else
            ++it;
    if (gameFront || p->iconState->cancelled || p->tasks.empty() || iconWorkerBusy.exchange(true)) return;
    auto work = std::make_unique<PanelIconWork>();
    work->target = p->w;
    work->state = p->iconState;
    for (size_t visited = 0; visited < std::min<size_t>(64, p->tasks.size()) && work->requests.size() < 4; ++visited) {
        if (GetTickCount64() - now >= 2) break;
        auto w = p->tasks[p->iconCursor++ % p->tasks.size()];
        auto& entry = p->icons[w];
        if (int pin = (int)(INT_PTR)GetPropW(w, L"NotNow.PinIndex") - 1; pin >= 0) {
            // A pinned program: its icon is held by its proxy window, which belongs to NotNow. Asked through the pool it can time out
            // while the panel paints, and then the process icon (NotNow's diamond) took its place for good (owner, 18.11.2026).
            // So it is read here, never asked, and the process icon is never used; a missing one is tried again every 4 s.
            if (entry.icon && entry.executable) continue;
            if (entry.fetched && now - entry.fetched < 4000) continue;
            entry.fetched = now;
            auto held = (HICON)GetPropW(w, L"NotNow.PinIcon");
            if (!held && pin < (int)pinList.size() && !pins::isDivider(pinList[pin]))
                if ((held = pins::shell::iconOf(pinList[pin].target, 48))) SetPropW(w, L"NotNow.PinIcon", held);
            if (auto copy = held ? CopyIcon(held) : nullptr) {
                render::release(entry.bitmap);
                if (entry.owned && entry.icon) DestroyIcon(entry.icon);
                entry.icon = copy;
                entry.owned = true;
                entry.executable = true; // the proxy's icon does not change
                entry.size = 0;
            }
            continue;
        }
        if (entry.token && !sameIconWindow(w, entry)) dropIcon(entry, w);
        if (entry.fetched && now - entry.fetched < 4000) continue;
        if (entry.executable && entry.icon) { // the executable's icon never changes
            entry.fetched = now;
            continue;
        }
        if (!entry.token) {
            entry.tid = GetWindowThreadProcessId(w, &entry.pid);
            entry.token = ++iconSequence;
            if (!entry.pid || !SetPropW(w, panelIconProperty().c_str(), (HANDLE)entry.token)) {
                entry.token = 0;
                // UIPI can reject a property on an elevated window. Its class
                // icon needs no asynchronous reply or foreign message handler.
                auto raw = (HICON)GetClassLongPtrW(w, GCLP_HICON);
                if (!raw) raw = (HICON)GetClassLongPtrW(w, GCLP_HICONSM);
                if (auto copy = raw ? CopyIcon(raw) : nullptr) {
                    render::release(entry.bitmap);
                    if (entry.owned && entry.icon) DestroyIcon(entry.icon);
                    entry.icon = copy;
                    entry.owned = true;
                    entry.size = 0;
                }
                entry.fetched = now;
                continue;
            }
        }
        entry.pending = true;
        work->requests.push_back({w, entry.pid, entry.tid, entry.token});
    }
    if (work->requests.empty()) { iconWorkerBusy = false; return; }
    static TP_CALLBACK_ENVIRON environment = [] {
        TP_CALLBACK_ENVIRON value;
        InitializeThreadpoolEnvironment(&value);
        HMODULE module = nullptr;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(&fetchPanelIcons), &module)) SetThreadpoolCallbackLibrary(&value, module);
        return value;
    }();
    if (TrySubmitThreadpoolCallback(fetchPanelIcons, work.get(), &environment)) work.release();
    else iconWorkerBusy = false;
}
