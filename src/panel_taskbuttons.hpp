#pragma once
// Part of panel.cpp: pinned programs, task grouping, refresh, bar layout and block motion
// Windows of one program share a button: by the application's own id when it has one (Store apps), else by its executable.
static std::wstring groupKey(HWND w) {
    auto id = pins::shell::aumidOf(w);
    if (!id.empty()) return L"id:" + id;
    auto image = pins::shell::imageOf(w);
    return image.empty() ? L"win:" + std::to_wstring((UINT_PTR)w) : L"exe:" + pins::lower(image); // unknown program: its own button
}
// ---- Pinned programs ----------------------------------------------------------------------------------------------------
// A pin whose program is not running is a hidden proxy window: the bar treats it like any other task (icon, title, order),
// a click starts the program instead of activating a window.
static LRESULT CALLBACK pinProxyProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (m == WM_GETICON) return (LRESULT)GetPropW(w, L"NotNow.PinIcon");
    if (m == WM_DESTROY) {
        if (auto icon = (HICON)GetPropW(w, L"NotNow.PinIcon")) DestroyIcon(icon);
        RemovePropW(w, L"NotNow.PinIcon");
        RemovePropW(w, L"NotNow.PinIndex");
    }
    return DefWindowProcW(w, m, a, b);
}
static HINSTANCE pinInstance() {
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&pinProxyProc, &module);
    return module;
}
static bool isPinProxy(HWND w) { return IsWindow(w) && GetPropW(w, L"NotNow.PinIndex") != nullptr; }
// The Explorer button (its pin or a folder window): drawn as the panel's own folder, not Explorer's bitmap icon.
static bool explorerButton(Panel* p, HWND w) {
    auto pin = p->pinOf.find(w);
    if (pin != p->pinOf.end() && pin->second >= 0 && pin->second < (int)pinList.size()) {
        auto& exe = pinList[pin->second].exe;
        if (exe.size() >= 13 && exe.compare(exe.size() - 13, 13, L"\\explorer.exe") == 0) return true;
    }
    wchar_t cls[16]{};
    return GetClassNameW(w, cls, 16) && !wcscmp(cls, L"CabinetWClass");
}
static int pinIndexOfProxy(HWND w) { return (int)(INT_PTR)GetPropW(w, L"NotNow.PinIndex") - 1; }
static HWND pinProxy(Panel* p, int index) {
    if ((int)p->proxies.size() <= index) { p->proxies.resize(index + 1, nullptr); p->proxyTarget.resize(index + 1); }
    auto& proxy = p->proxies[index];
    if (proxy && IsWindow(proxy) && pinIndexOfProxy(proxy) == index && p->proxyTarget[index] == pinList[index].target) return proxy;
    if (proxy && IsWindow(proxy)) DestroyWindow(proxy);
    p->proxyTarget[index] = pinList[index].target;
    auto instance = pinInstance();
    WNDCLASSW wc{};
    wc.lpfnWndProc = pinProxyProc;
    wc.hInstance = instance;
    wc.lpszClassName = L"NotNow.PinProxy";
    RegisterClassW(&wc);
    auto& exe = pinList[index].exe;
    bool explorer = exe.size() >= 13 && exe.compare(exe.size() - 13, 13, L"\\explorer.exe") == 0;
    bool divider = pins::isDivider(pinList[index]);
    auto name = divider ? std::wstring() : explorer ? std::wstring(tr::pick(L"File Explorer", L"Проводник")) : pins::shell::displayName(pinList[index].target);
    proxy = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, name.c_str(), WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, instance, nullptr);
    if (proxy) {
        SetPropW(proxy, L"NotNow.PinIndex", (HANDLE)(INT_PTR)(index + 1));
        if (divider) return proxy;
        if (auto icon = pins::shell::iconOf(pinList[index].target, 48)) SetPropW(proxy, L"NotNow.PinIcon", icon);
    }
    return proxy;
}
static void dropProxies(Panel* p, size_t keep) {
    for (size_t i = 0; i < p->proxies.size(); ++i)
        if (p->proxies[i] && (i >= keep || !IsWindow(p->proxies[i]) || p->proxyTarget[i] != pinList[i].target)) {
            if (IsWindow(p->proxies[i])) DestroyWindow(p->proxies[i]);
            p->proxies[i] = nullptr;
        }
}
static void launchPin(int index) {
    if (index >= 0 && index < (int)pinList.size() && !pins::isDivider(pinList[index])) run(nullptr, pinList[index].target);
}
// The thin line between two groups of pins: a button of the strip that is not a program.
static bool dividerButton(const Panel* p, HWND w) {
    auto pin = p->pinOf.find(w);
    return pin != p->pinOf.end() && pin->second >= 0 && pin->second < (int)pinList.size() && pins::isDivider(pinList[pin->second]);
}
// An empty value, not a removed key: an absent key means "first start" and imports the Windows taskbar pins again.
static bool savePins() { return writeConfigValue(host.config, L"panel", L"pinned", pins::format(pinList).c_str()); }
// Programs pinned to the Windows taskbar appear on the panel too (owner, 12.11.2026). The folder is watched with a change
// handle that is only polled here (once a second, from the clock timer); the shortcuts are read on a worker thread because
// that is COM and disk work. `[panel] windowsSeen=` remembers what was offered, so an unpinned program stays unpinned.
static std::thread pinScanThread;
static std::mutex pinScanLock;
static std::vector<std::wstring> pinScanFound;
static std::atomic<bool> pinScanDone{false};
static bool pinScanWanted = true; // the first look comes right after the start
static HANDLE pinWatch = nullptr;
static void pollWindowsPins() {
    if (pinScanDone.exchange(false)) {
        if (pinScanThread.joinable()) pinScanThread.join();
        std::vector<std::wstring> found;
        {
            std::lock_guard<std::mutex> hold(pinScanLock);
            found.swap(pinScanFound);
        }
        auto before = pinList.size();
        bool baseline = !windowsSeenKnown;
        if (pins::mergeWindowsPins(pinList, windowsSeen, found, baseline) || baseline) {
            windowsSeenKnown = true;
            writeConfigValue(host.config, L"panel", L"windowsSeen", pins::format(windowsSeen).c_str());
            if (pinList.size() != before) {
                savePins();
                for (auto p : panels) refresh(p);
            }
        }
    }
    if (!pinWatch) {
        auto folder = pins::shell::windowsTaskbarFolder();
        if (!folder.empty())
            pinWatch = FindFirstChangeNotificationW(folder.c_str(), FALSE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE);
        if (pinWatch == INVALID_HANDLE_VALUE) pinWatch = nullptr;
    }
    if (pinWatch && WaitForSingleObject(pinWatch, 0) == WAIT_OBJECT_0) {
        FindNextChangeNotification(pinWatch);
        pinScanWanted = true;
    }
    if (pinScanWanted && !pinScanThread.joinable()) {
        pinScanWanted = false;
        pinScanThread = std::thread([] {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            auto found = pins::shell::windowsTaskbarPins();
            CoUninitialize();
            {
                std::lock_guard<std::mutex> hold(pinScanLock);
                pinScanFound = std::move(found);
            }
            pinScanDone = true;
        });
    }
}
static void stopWindowsPins() {
    if (pinScanThread.joinable()) pinScanThread.join();
    if (pinWatch) FindCloseChangeNotification(pinWatch);
    pinWatch = nullptr;
    pinScanDone = false;
    pinScanWanted = true;
}
// A pinned button dragged to a new place: the pins follow the order on the bar (as in the Windows taskbar), kept in the ini.
static void persistPinOrder(Panel* p) {
    std::vector<pins::Pin> reordered;
    std::vector<bool> taken(pinList.size(), false);
    for (auto w : p->tasks) {
        auto found = p->pinOf.find(w);
        if (found == p->pinOf.end() || found->second < 0 || found->second >= (int)pinList.size() || taken[found->second]) continue;
        taken[found->second] = true;
        reordered.push_back(pinList[found->second]);
    }
    for (size_t i = 0; i < pinList.size(); ++i)
        if (!taken[i]) reordered.push_back(pinList[i]);
    if (pins::format(reordered) == pins::format(pinList)) return;
    pinList = reordered;
    savePins();
    for (auto bar : panels) refresh(bar);
}
// One button per program: the first window of a program (in the order of the bar) stands for all of them.
static void groupTasks(Panel* p) {
    p->members.clear();
    p->pinOf.clear();
    std::vector<HWND> buttons;
    if (!groupOn) {
        for (auto w : p->tasks) { p->members[w] = {w}; buttons.push_back(w); }
    } else {
        std::map<std::wstring, HWND> first;
        for (auto w : p->tasks) {
            auto key = groupKey(w);
            auto found = first.find(key);
            if (found == first.end()) {
                first[key] = w;
                buttons.push_back(w);
                p->members[w] = {w};
            } else
                p->members[found->second].push_back(w);
        }
    }
    // Pinned programs come first, in the order they were pinned: the running one takes its place, the others stand as a proxy.
    std::vector<HWND> ordered;
    std::vector<bool> used(buttons.size(), false);
    for (int i = 0; i < (int)pinList.size(); ++i) {
        int found = -1;
        for (size_t b = 0; b < buttons.size() && found < 0; ++b)
            if (!used[b] && pins::matches(pinList[i], pins::lower(pins::shell::imageOf(buttons[b])), pins::shell::aumidOf(buttons[b]))) found = (int)b;
        if (found >= 0) {
            used[found] = true;
            ordered.push_back(buttons[found]);
            p->pinOf[buttons[found]] = i;
        } else if (auto proxy = pinProxy(p, i)) {
            ordered.push_back(proxy);
            p->members[proxy] = {proxy};
            p->pinOf[proxy] = i;
        }
    }
    dropProxies(p, pinList.size());
    for (size_t b = 0; b < buttons.size(); ++b)
        if (!used[b]) ordered.push_back(buttons[b]);
    p->tasks = ordered;
}
static const std::vector<HWND>& windowsOf(Panel* p, HWND button) {
    static const std::vector<HWND> none;
    auto found = p->members.find(button);
    if (found != p->members.end()) return found->second;
    static std::vector<HWND> one;
    one = {button};
    return one;
}
static bool isForegroundRoot(HWND w) { return GetAncestor(GetForegroundWindow(), GA_ROOT) == w; }
static bool buttonFocused(Panel* p, HWND button) {
    for (auto w : windowsOf(p, button)) if (isForegroundRoot(w)) return true;
    return false;
}
// Attention, overlay and progress of a button: those of its windows (one of each kind is shown).
static const tasknotify::Entry* groupEntry(Panel* p, HWND button) {
    static tasknotify::Entry combined;
    combined = {};
    bool any = false;
    for (auto w : windowsOf(p, button))
        if (auto e = taskNotifications.get(w)) {
            any = true;
            combined.attention = combined.attention || e->attention;
            if (!combined.overlay && e->overlay) { combined.overlay = e->overlay; combined.revision = e->revision; }
            if (!combined.progress && e->progress) { combined.progress = e->progress; combined.value = e->value; }
        }
    return any ? &combined : nullptr;
}
// A pinned program with no window (closed to the tray) whose tray icon changed from its quiet picture: "something new".
// The tray publishes it as a property on its window (tray_dots.hpp); a program with a window shows its own badge.
static bool trayDot(Panel* p, HWND button) {
    if (!isPinProxy(button)) return false;
    auto pin = p->pinOf.find(button);
    if (pin == p->pinOf.end() || pin->second < 0 || pin->second >= (int)pinList.size()) return false;
    auto name = traydots::property(pinList[pin->second].exe);
    if (name.empty()) return false;
    auto ours = ourTrayWindow(); // (Explorer's is another process)
    return ours && GetPropW(ours, name.c_str()) != nullptr;
}
static BOOL CALLBACK collect(HWND w, LPARAM arg) {
    auto p = (Panel*)arg;
    bool listed = appWindow(w) || (allSpaces && GetPropW(w, L"NotNow.Hidden") && appWindow(w, true));
    if (listed && MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST) == p->monitor) p->tasks.push_back(w);
    return TRUE;
}
static void publishTaskIndicators(Panel* p) {
    UINT_PTR attention=0, overlays=0;
    for(auto w:p->tasks) if(auto state=taskNotifications.get(w)) {
        attention+=state->attention; overlays+=state->overlay!=nullptr;
    }
    SetPropW(p->w,L"NotNow.TaskAttention",(HANDLE)attention);
    SetPropW(p->w,L"NotNow.TaskOverlays",(HANDLE)overlays);
}
static void refresh(Panel* p) {
    taskNotifications.prune();
    // Fullscreen shares the normal hide/reveal state machine. Hide immediately on entry, then permit an explicit
    // edge reveal over the application; never resize it or keep an invisible full-width input surface above it.
    autoHideTick(p);
    if (p->hide.fullscreen) {
        tilingFrame.hide();
        tilingOverlay.end();
        tilingGroups.destroy();
        if (!p->hide.shown) return;
    }
    p->tasks.clear();
    EnumWindows(collect, (LPARAM)p);
    {
        // Buttons keep the order they appeared in (or were dragged to), as in the Windows taskbar: focus changes, which reshuffle
        // the window list, never move them.
        std::vector<HWND> sorted;
        for (auto w : p->order)
            if (std::find(p->tasks.begin(), p->tasks.end(), w) != p->tasks.end()) sorted.push_back(w);
        for (auto w : p->tasks)
            if (std::find(sorted.begin(), sorted.end(), w) == sorted.end()) sorted.push_back(w);
        p->tasks = p->order = sorted;
    }
    groupTasks(p);
    syncIcons(p);
    publishTaskIndicators(p);
    updatePanelLayout(p);
    InvalidateRect(p->w, nullptr, FALSE);
}
constexpr int PressClock = 1, PressMode = 2, PressMore = 3, PressCancel = 4, PressReset = 5, PressDone = 6, PressDesktop = 7, PressSearch = 8, PressSpace = 100, PressTask = 1000;
// What lies under `pt` for the press rule (None: nothing that reacts).
static int pressKeyAt(const Panel* p, POINT pt) {
    if (PtInRect(&p->layout.more, pt)) return PressMore;
    if (editing && PtInRect(&p->layout.cancel, pt)) return PressCancel;
    if (editing && PtInRect(&p->layout.reset, pt)) return PressReset;
    if (editing && PtInRect(&p->layout.done, pt)) return PressDone;
    if (PtInRect(&p->layout.launch, pt)) return PressSearch;
    if (windowModule && PtInRect(&p->layout.mode, pt)) return PressMode;
    if (PtInRect(&p->layout.clock, pt)) return PressClock;
    if (!editing && PtInRect(&p->layout.desktop, pt)) return PressDesktop;
    for (size_t i = 0; i < p->layout.spaces.size(); ++i)
        if (PtInRect(&p->layout.spaces[i], pt)) return PressSpace + (int)i;
    for (size_t i = 0; i < p->taskRects.size() && i < p->tasks.size(); ++i)
        if (PtInRect(&p->taskRects[i], pt)) return PressTask + (int)i;
    return ui::Press::None;
}
// `order`: the order to lay out (edit mode asks what the bar would look like without the part being dragged).
// The Explorer button as a part of its own ("files" in panelOrder): its index among the buttons, -1 when it stays in the strip
// (not pulled out, or Explorer has no button). The button keeps its place in `tasks`; only its rectangle is the part's.
static int filesButtonIndex(const Panel* p, const std::vector<panel::Block>& order) {
    if (std::find(order.begin(), order.end(), panel::Block::Files) == order.end()) return -1;
    for (size_t i = 0; i < p->tasks.size(); ++i)
        if (explorerButton(const_cast<Panel*>(p), p->tasks[i])) return (int)i;
    return -1;
}
// The AI agents island holds the general icon and one icon per agent pinned in the card (`[agents] pinned=`); none when the
// icons are off (`[tray] agents=0`). Read from the INI at most once a second: a layout is asked for often.
static int agentIslandCells() {
    static ULONGLONG at = 0;
    static int cells = 0;
    auto tick = GetTickCount64();
    if (!at || tick - at > 1000) {
        at = tick;
        cells = 0;
        if (GetPrivateProfileIntW(L"tray", L"agents", 0, host.config) != 0) {
            wchar_t value[1024]{};
            GetPrivateProfileStringW(L"agents", L"pinned", L"", value, 1024, host.config);
            cells = 1 + (int)agents::parsePins(agentfiles::utf8(value)).size();
        }
    }
    return cells;
}
// The drawer button as a part of its own exists while the tray collapses its icons (`[tray] collapse=1`); read at most once a second.
static bool drawerButtonOn() {
    static ULONGLONG at = 0;
    static bool on = false;
    auto tick = GetTickCount64();
    if (!at || tick - at > 1000) {
        at = tick;
        on = GetPrivateProfileIntW(L"tray", L"collapse", 0, host.config) != 0;
    }
    return on;
}
static panel::Layout layoutFor(Panel* p, const std::vector<panel::Block>* order = nullptr) {
    RECT r;
    GetClientRect(p->w, &r);
    panel::Metrics m;
    m.width = r.right;
    m.height = r.bottom;
    m.dpi = p->dpi;
    m.margin = panelMargin;
    m.spaces = spaces;
    m.tasks = (int)p->tasks.size();
    if (filesButtonIndex(p, order ? *order : blockOrder) >= 0) { m.files = true; --m.tasks; }
    m.cellPercent = (int)(ui::density::Rows * 100.f + .5f); // [appearance] density: workspace and task cells
    m.tray = trayLength(p);
    m.vertical = panel::isVertical(edge);
    // A tray widget pulled out of the tray: as long as its slots in the tray (30 dp cells; sound and battery are two, the
    // speed readout two on a column). The tray draws it in a window of its own on this block (tray_satellite.hpp).
    for (int k = 0; k < panel::WidgetCount; ++k) {
        auto b = (panel::Block)(panel::FirstWidget + k);
        bool two = b == panel::Block::WSound || b == panel::Block::WBattery || (b == panel::Block::WSpeed && m.vertical);
        m.widget[k] = MulDiv(two ? 60 : 30, p->dpi, 96);
    }
    m.widget[(int)panel::Block::WAgents - panel::FirstWidget] = MulDiv(30 * agentIslandCells(), p->dpi, 96);
    // The player, the microphone and the file shelf are one cell, the charge of the devices two (icon, then the percentage), as in the tray row.
    m.widget[(int)panel::Block::WMedia - panel::FirstWidget] = m.widget[(int)panel::Block::WMic - panel::FirstWidget] = m.widget[(int)panel::Block::WShelf - panel::FirstWidget] = MulDiv(30, p->dpi, 96);
    m.widget[(int)panel::Block::WDevices - panel::FirstWidget] = MulDiv(60, p->dpi, 96);
    m.widget[(int)panel::Block::WDrawer - panel::FirstWidget] = drawerButtonOn() ? MulDiv(30, p->dpi, 96) : 0; // the drawer button: only while the tray collapses its icons
    m.order = order ? *order : blockOrder;
    m.desktop = std::find(m.order.begin(), m.order.end(), panel::Block::Desktop) != m.order.end();
    m.editing = editingOn(p); // the other bars show the draft as it will look
    m.hidden = partsHidden;
    if (safemode::active()) m.hidden &= ~(1u << (int)panel::Block::Logo);
    m.zoned = zonedBar;
    m.titleWidth = titleWidth;
      // The logo part is as wide as the nickname (14 dp of padding on the right); safe mode needs room for the label.
    if (device.write && !m.vertical) {
        float word = safemode::active() ? ui::measure(device.write, L"SAFE MODE", fontFace, ui::font::scaled(10.f))
                                        : ui::measure(device.write, logoTyping ? logoText + L"|" : logoText, fontFace, ui::font::Paragraph);
        m.logoWidth = std::clamp((int)std::ceil(word + (logoTyping && !safemode::active() ? 6.f : 0.f) + 14.f), 48, 180);
    }
    // The clock part is as wide as its longer line (13.11.2026: [clock] dateFormat may be longer than "Fri 13 Nov"): the time
    // is measured with zeros (its width must not change every second), the date as it reads today; 72 dp at least.
    if (device.write && !safemode::active() && !m.vertical) {
        SYSTEMTIME today{};
        GetLocalTime(&today);
        wchar_t date[64]{};
        float dateWidth = clockDateShown && GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &today, clockPicture.c_str(), date, 64, nullptr)
                              ? ui::measure(device.write, date, fontFace, ui::font::scaled(11.f)) : 0.f;
        float timeWidth = ui::measure(device.write, clockSeconds ? L"00:00:00" : clock12 ? L"00:00 PM" : L"00:00", fontFace, ui::font::scaled(14.f)) * 1.08f;
        // While a Focus session runs its line ("Focus 88 min", measured wide) takes the date's place under the time.
        float focusWidth = p->focusShown > 0 ? ui::measure(device.write, focusLine(88), fontFace, ui::font::scaled(11.f)) : 0.f;
        m.clockWidth = std::clamp((int)std::ceil(std::max({dateWidth, timeWidth, focusWidth}) + 18.f), 72, 220);
    }
    if (m.vertical) { // stacked lines: 19 over 45 (a line more for AM / PM or seconds), the date as day over month
        int timeLines = (clockSeconds || clock12) ? 3 : 2;
        m.clockHeight = 14 + timeLines * 17 + (clockDateShown ? 2 * 14 + 4 : 0); // a 12 pt line is about 17 dp, a 10 pt one 14 dp, 14 dp of pill padding
    }
    std::copy(std::begin(blockZone), std::end(blockZone), std::begin(m.zone));
    std::copy(std::begin(blockPad), std::end(blockPad), std::begin(m.pad));
    m.lengthContent = lengthContent;
    m.lengthPercent = lengthPercent;
    m.align = panelAlign;
    m.radius = panelRadius;
    m.islands = panelIslands;
    return panel::compute(m);
}
static int panelInputRadius(const Panel* p, const RECT& bar) {
    int half=std::max(0L,std::min(bar.right-bar.left,bar.bottom-bar.top)/2);
    int round=p->direct ? std::min(half,MulDiv(panelRadius,p->dpi,96)) : 0;
    return round;
}
static long blockStart(const Panel* p, int b) {
    const RECT& r = p->layout.block[b];
    return panel::isVertical(edge) ? r.top : r.left;
}
// A part that changed place in the edit session does not jump: it starts where it stood and glides (timer 6 eases `blockShift` to 0).
static void trackBlockMotion(Panel* p) {
    bool any = false;
    for (int b = 0; b < panel::BlockCount; ++b) {
        const RECT& r = p->layout.block[b];
        bool shown = r.right > r.left && r.bottom > r.top;
        long now = shown ? blockStart(p, b) : LONG_MIN;
        if (editing && p->blockPosKnown && shown && p->blockPos[b] != LONG_MIN && !ui::reducedMotion())
            p->blockShift[b] = std::clamp(p->blockShift[b] + (float)(p->blockPos[b] - now), -4000.f, 4000.f);
        else if (!editing || !shown)
            p->blockShift[b] = 0.f;
        p->blockPos[b] = now;
        any |= std::fabs(p->blockShift[b]) >= .5f;
    }
    p->blockPosKnown = editing;
    if (any) SetTimer(p->w, 6, 15, nullptr);
}
// How far the held part is from its slot: it follows the pointer along the bar, kept inside the bar.
static long heldTarget(const Panel* p) {
    bool vertical = panel::isVertical(edge);
    const RECT& r = p->layout.block[p->dragBlock];
    long length = vertical ? r.bottom - r.top : r.right - r.left;
    long from = vertical ? p->layout.bar.top : p->layout.bar.left, to = vertical ? p->layout.bar.bottom : p->layout.bar.right;
    return std::clamp(p->pointerAxis - p->grabOffset, from, std::max(from, to - length));
}
// A window icon being carried follows the pointer (owner, 18.11.2026: it jumped from slot to slot and felt laggy): its offset from
// its own slot along the bar, kept between the first and the last slot of the strip. The Explorer button keeps its slot (it is let go
// off the strip to become an island).
static float heldTaskSlide(Panel* p) {
    if (!p->dragging || !p->dragWindow || explorerButton(p, p->dragWindow)) return 0.f;
    auto it = std::find(p->tasks.begin(), p->tasks.end(), p->dragWindow);
    size_t i = (size_t)(it - p->tasks.begin());
    if (it == p->tasks.end() || i >= p->taskRects.size()) return 0.f;
    bool vertical = panel::isVertical(edge);
    auto startOf = [&](const RECT& r) { return vertical ? r.top : r.left; };
    auto endOf = [&](const RECT& r) { return vertical ? r.bottom : r.right; };
    long low = LONG_MAX, high = LONG_MIN; // the run of the strip (a button with the window's name is wider than the others)
    for (const auto& r : p->taskRects) { low = std::min(low, startOf(r)); high = std::max(high, endOf(r)); }
    long length = endOf(p->taskRects[i]) - startOf(p->taskRects[i]);
    long wanted = std::clamp(p->dragAt - p->dragGrab, low, std::max(low, high - length));
    return (float)(wanted - startOf(p->taskRects[i]));
}
static float heldDelta(const Panel* p) {
    if (p->dragBlock < 0 || !p->dragging) return 0.f;
    float position = p->heldFor == p->dragBlock ? p->heldPos : (float)heldTarget(p);
    return position - (float)blockStart(p, p->dragBlock);
}
// One frame of the held part: it chases the pointer (about 25 ms behind) instead of jumping to each mouse report.
static bool stepHeld(Panel* p, float dt) {
    if (!(editing && p->dragBlock >= 0 && p->dragging)) { p->heldFor = -1; return false; }
    float target = (float)heldTarget(p);
    if (p->heldFor != p->dragBlock || ui::reducedMotion()) { p->heldFor = p->dragBlock; p->heldPos = target; return true; }
    p->heldPos += (target - p->heldPos) * (1.f - std::exp(-dt * 40.f));
    return true;
}
static void updatePanelLayout(Panel* p) {
    p->layout = layoutFor(p);
    int filesIndex = filesButtonIndex(p, blockOrder);
    if (filesIndex >= 0) {
        auto& strip = p->layout.tasks;
        if (p->layout.files.right > p->layout.files.left) strip.insert(strip.begin() + std::min<size_t>(filesIndex, strip.size()), p->layout.files);
        else filesIndex = -1; // no room for the part: the button goes to "More" with the windows that do not fit
    }
    p->titleTask = -1;
    p->titleExtra = 0;
    bool titleOn = !panel::isVertical(edge) && !(partsHidden & (1u << (int)panel::Block::Title));
    p->shownTitle.clear();
    if (titleOn && !gameFront) {
        // The name of the window in front sits inside its button, right after the icon: the button grows into the free room behind the last one.
        auto text = frontTitle();
        p->shownTitle = text; // what was read, shown or not: the title timer compares against it
        auto& tasks = p->layout.tasks;
        int index = -1;
        for (size_t i = 0; i < tasks.size() && i < p->tasks.size() && index < 0; ++i)
            // A pinned button never grows or moves (the name stays out of it): the ones behind it would shift on every launch.
            if ((int)i != filesIndex && p->pinOf.find(p->tasks[i]) == p->pinOf.end() && buttonFocused(p, p->tasks[i])) index = (int)i;
        int lastReal = (int)tasks.size() - 1;
        if (lastReal == filesIndex) --lastReal;
        if (!text.empty() && index >= 0 && lastReal >= 0) {
            int pad = MulDiv(10, p->dpi, 96), step = MulDiv(24, p->dpi, 96);
            int free = p->layout.block[(int)panel::Block::Tasks].right - MulDiv(4, p->dpi, 96) - tasks[lastReal].right;
            int width = 0;
            if (auto dc = GetDC(p->w)) {
                auto old = SelectObject(dc, p->theme.font);
                SIZE size{};
                if (GetTextExtentPoint32W(dc, text.c_str(), (int)text.size(), &size)) width = size.cx;
                SelectObject(dc, old);
                ReleaseDC(p->w, dc);
            }
            int extra = (width + 2 * pad + step - 1) / step * step; // steps of 24 dp: the buttons behind do not twitch with every letter
            extra = std::min({extra, MulDiv(titleWidth, p->dpi, 96), free});
            if (extra >= MulDiv(48, p->dpi, 96)) {
                tasks[index].right += extra;
                for (size_t j = index + 1; j < tasks.size(); ++j)
                    if ((int)j != filesIndex) OffsetRect(&tasks[j], extra, 0);
                p->titleTask = index;
                p->titleExtra = extra;
            }
        }
    }
    {
        // A divider is a narrow slot, not a full cell: the buttons behind it come closer.
        auto& tasks = p->layout.tasks;
        bool vertical = panel::isVertical(edge);
        int slot = MulDiv(14, p->dpi, 96);
        for (size_t i = 0; i < tasks.size() && i < p->tasks.size(); ++i) {
            if (!dividerButton(p, p->tasks[i])) continue;
            int length = vertical ? tasks[i].bottom - tasks[i].top : tasks[i].right - tasks[i].left;
            int cut = length - slot;
            if (cut <= 0) continue;
            if (vertical) tasks[i].bottom -= cut; else tasks[i].right -= cut;
            for (size_t j = i + 1; j < tasks.size(); ++j)
                if ((int)j != filesIndex) OffsetRect(&tasks[j], vertical ? 0 : -cut, vertical ? -cut : 0); // the Explorer island stays where it is
        }
    }
    // Islands: the plate under the window strip is cut at every divider, so each group of pins stands on its own plate.
    if (!p->layout.islands.empty()) {
        bool vertical = panel::isVertical(edge);
        std::vector<RECT> cuts; // the divider slots, in bar order
        for (size_t i = 0; i < p->layout.tasks.size() && i < p->tasks.size(); ++i)
            if (dividerButton(p, p->tasks[i])) cuts.push_back(p->layout.tasks[i]);
        for (size_t k = 0; k < p->layout.islands.size() && !cuts.empty(); ++k) {
            RECT plate = p->layout.islands[k];
            POINT first{(cuts[0].left + cuts[0].right) / 2, (cuts[0].top + cuts[0].bottom) / 2};
            if (!PtInRect(&plate, first)) continue;
            std::vector<RECT> pieces;
            RECT piece = plate;
            for (auto& cut : cuts) {
                RECT before = piece;
                if (vertical) { before.bottom = cut.top; piece.top = cut.bottom; } else { before.right = cut.left; piece.left = cut.right; }
                if (before.right > before.left && before.bottom > before.top) pieces.push_back(before);
            }
            if (piece.right > piece.left && piece.bottom > piece.top) pieces.push_back(piece);
            if (pieces.empty()) break;
            p->layout.islands.erase(p->layout.islands.begin() + k);
            p->layout.islands.insert(p->layout.islands.begin() + k, pieces.begin(), pieces.end());
            break;
        }
    }
    p->taskRects = p->layout.tasks;
    {
        // A button that moved (two icons swapped, a window closed) starts where it stood and glides to its slot.
        bool vertical = panel::isVertical(edge), glide = false;
        std::map<HWND, long> now;
        for (size_t i = 0; i < p->taskRects.size() && i < p->tasks.size(); ++i) now[p->tasks[i]] = vertical ? p->taskRects[i].top : p->taskRects[i].left;
        for (auto& [button, place] : now) {
            auto before = p->taskPos.find(button);
            if (before != p->taskPos.end() && before->second != place && !ui::reducedMotion())
                p->taskShift[button] = std::clamp(p->taskShift[button] + (float)(before->second - place), -3000.f, 3000.f);
        }
        for (auto it = p->taskShift.begin(); it != p->taskShift.end();)
            if (now.find(it->first) == now.end()) it = p->taskShift.erase(it); else { glide |= std::fabs(it->second) >= .5f; ++it; }
        p->taskPos = std::move(now);
        if (glide) SetTimer(p->w, 6, 15, nullptr);
    }
    trackBlockMotion(p);
    if (titleOn) SetTimer(p->w, TitleTimer, 500, nullptr); // the name changes by itself (a tab, a document): read twice a second
    else KillTimer(p->w, TitleTimer);
    // Alpha-only margins still receive mouse input across processes. A native region excludes those pixels.
    p->inputShape.apply(p->w,p->layout.bar,panelInputRadius(p,p->layout.bar));
}
static bool taskElevatedWith(HWND w, bool (*probe)(HWND) = uipi::blocksInput) {
    if (!w || !IsWindow(w) || isPinProxy(w)) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (!pid || (probe == uipi::blocksInput && pid == GetCurrentProcessId())) return false;
    struct Entry { DWORD pid = 0; ULONGLONG at = 0; bool elevated = false; };
    static Entry cache[32]{};
    static size_t cursor = 0;
    ULONGLONG now = GetTickCount64();
    for (auto& e : cache)
        if (e.pid == pid && e.at && now - e.at < 3000) return e.elevated;
    bool elevated = probe(w);
    cache[cursor % 32] = {pid, now ? now : 1, elevated};
    ++cursor;
    return elevated;
}
static bool taskElevated(HWND w) { return taskElevatedWith(w, uipi::blocksInput); }
static std::wstring formatTaskLabel(const std::wstring& titleText, bool elevated, bool detailed = false) {
    if (!elevated) return titleText;
    std::wstring suffix = detailed ? tr::pick(L" — Administrator (not tiled)", L" — Администратор (без тайлинга)")
                                   : tr::pick(L" — Administrator", L" — Администратор");
    return titleText.empty() ? suffix.substr(3) : titleText + suffix;
}
static std::wstring taskLabel(HWND w, bool detailed = false) { return formatTaskLabel(title(w), taskElevated(w), detailed); }
