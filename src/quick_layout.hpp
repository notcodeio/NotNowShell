#pragma once
// Part of quick.cpp: notification data, geometry and the layout of the three windows
// ---- Notification centre data -------------------------------------------------------------------------------------------------
static std::vector<quick::Entry> notices;
static int calendarYear = 0, calendarMonth = 0, scrollFirst = 0, visibleNotices = 4;
static int dayIndex = -1; // selected calendar cell
static std::string logBytes;
static std::wstring logPath() { return configPath + L".notifications.log"; }
static bool readNotices() {
    auto bytes = quick::readHistory(logPath());
    if (bytes == logBytes && !notices.empty()) return false;
    logBytes = bytes;
    notices = quick::parseAll(bytes, 100);
    return true;
}
static unsigned long long fileTimeNow() {
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    return ((unsigned long long)now.dwHighDateTime << 32) | now.dwLowDateTime;
}
// ---- Geometry, animation ----------------------------------------------------------------------------------------------------
using motion::lerp;
static float openVisibility() { return ui::popupVisible(openedAt, closingAt, closing, nowMs()); }
// The calendar grows from the clock for the open and the close. Once it is resting, a taller list still eases by heightShown.
static bool centerGrowsFromClock() {
    return mode == 2 && hasClock && !ui::reducedMotion() && (closing || ui::popupMoving(openedAt, closingAt, closing, nowMs()));
}
// Text and the notification list are laid out for the full card. A smaller window would crop them, so they wait until it has arrived.
static bool centerShowsContent() {
    if (mode != 2) return true;
    if (ui::reducedMotion()) return !closing;
    RECT client{};
    if (!window || !GetClientRect(window, &client) || panelWidth < 1 || contentHeight < 1) return false;
    return client.right + 2 >= panelWidth && client.bottom + 2 >= contentHeight;
}
static void applyGeometry() {
    float visible = openVisibility();
    if (centerGrowsFromClock()) {
        RECT rest = flyouts::frame(placement, 1.f, panelWidth, contentHeight, contentHeight, dpi);
        frameShown.apply(window, flyouts::grow(clockFrom, rest, visible), visible, true);
        return;
    }
    int height = std::max(1, heightShown > 0 ? (int)lroundf(heightShown) : contentHeight);
    frameShown.apply(window, flyouts::frame(placement, visible, panelWidth, height, contentHeight, dpi), visible, true);
}
static void place() { placement = flyouts::placeNow(configPath.c_str(), anchored, POINT{anchorX, anchorY}, panelWidth, dpi); }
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
// After an own popup menu: the flyout takes the focus back; if Windows refuses (focus lock) it would never see the click on another
// window, so it closes instead of staying open for ever.
static void returnFocus() {
    SetForegroundWindow(window);
    if (GetForegroundWindow() != window) startClose();
}
static std::wstring deviceMemoryFile() {
    wchar_t base[MAX_PATH]{};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH)) return L"";
    std::wstring dir = std::wstring(base) + L"\\NotNow";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\device-battery.txt";
}
static void startDeviceRead() {
    if (!devicesOn || mode != 1 || deviceBusy.exchange(true)) return;
    deviceReadAt = nowMs();
    HWND target = window;
    auto file = deviceMemoryFile();
    std::thread([target, file] {
        auto list = file.empty() ? battery::read() : battery::readRemembering(file);
        {
            std::lock_guard<std::mutex> lock(deviceMutex);
            deviceList = list;
        }
        deviceBusy = false;
        if (!quickStopping && IsWindow(target)) PostMessageW(target, DevicesReady, 0, 0);
    }).detach();
}
// ---- Layout --
//-------------------------------------------------------------------------------------------------------------------
static RECT sliderTrack(const RECT& row) {
    int cy = (row.top + row.bottom) / 2;
    return RECT{row.left + px(48), cy - px(3), row.right - px(88), cy + px(3)};
}
static RECT pageTrack(int id, const RECT& row); // the track of a slider of the Display page
static std::map<int, RECT> lastBox;
static std::map<int, D2D1_POINT_2F> slide; // pixels a tile is still away from its slot
static void layoutDisplay();
static void layoutBluetooth();
static void layoutPhone();
static void layoutPhoneApps();
static void layoutFocus();
// A page taller than the work area of its monitor is cut to it and scrolls (wheel, keys) under the fixed header.
static void finishPage(int fullHeight) {
    MONITORINFO mi{sizeof(mi)};
    int room = fullHeight;
    if (GetMonitorInfoW(flyMonitor ? flyMonitor : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi))
        room = std::max(px(52 + 120), (int)(mi.rcWork.bottom - mi.rcWork.top) - px(36));
    if (page == PagePhoneApps) room = std::min(room, px(470)); // a long list: a small window that scrolls
    contentHeight = std::min(fullHeight, room);
    pageScrollMax = std::max(0, fullHeight - contentHeight);
    pageScroll = std::clamp(pageScroll, 0, pageScrollMax);
    if (pageScroll)
        for (auto& item : items)
            if (item.id != PageBack) OffsetRect(&item.box, 0, -pageScroll);
}
static void layoutQuick() {
    if (page != PageDisplay && page != PageBluetooth && page != PagePhone && page != PagePhoneApps) pageScrollMax = pageScroll = 0;
    if (page == PageFocus) {
        layoutFocus();
        return;
    }
    if (page == PagePhoneApps) {
        layoutPhoneApps();
        return;
    }
    if (page == PagePhone) {
        layoutPhone();
        return;
    }
    if (page == PageDisplay) {
        layoutDisplay();
        return;
    }
    if (page == PageBluetooth) {
        layoutBluetooth();
        return;
    }
    items.clear();
    int w = panelWidth, y = px(52);
    auto slider = [&](int muteId, int sliderId) {
        items.push_back({RECT{px(12), y + px(8), px(12) + px(36), y + px(44)}, muteId});
        items.push_back({RECT{w - px(8) - px(34), y + px(9), w - px(8), y + px(43)}, VolumeDevice}); // before the slider: it lies over the slider row
        items.push_back({RECT{px(8) + px(40), y, w - px(8), y + px(52)}, sliderId});
        y += px(52);
    };
    if (shownSliders & 1u) slider(VolumeMute, VolumeSlider);
    if ((shownSliders & 2u) && brightness.load() >= 0) {
        items.push_back({RECT{px(8) + px(40), y, w - px(8), y + px(52)}, BrightnessSlider});
        y += px(52);
    }
    deviceRows = 0;
    if (devicesOn) {
        std::lock_guard<std::mutex> lock(deviceMutex);
        deviceRows = (int)std::min<size_t>(MaxDevices, deviceList.size());
    }
    if (deviceRows) { // a card under the sliders: one row per device that tells its charge
        y += px(4) + px(6);
        for (int i = 0; i < deviceRows; ++i) {
            items.push_back({RECT{px(8), y, w - px(8), y + px(DeviceRowHeight)}, DeviceBase + i});
            y += px(DeviceRowHeight);
        }
        y += px(6);
    }
    if (y > px(52)) y += px(6);
    int tileW
 = (w - px(16) - px(8)) / 2, tileH = px(60), placed = 0;
    bool btArrow; // the Bluetooth tile shows its arrow unless there is no adapter at all (the page would have nothing to list)
    {
        std::lock_guard<std::mutex> lock(lockData);
        btArrow = bluetoothPresent || !radiosLoaded;
    }
    for (int id : tileOrder) {
        int col = placed % 2, row = placed / 2;
        int left = px(8) + col * (tileW + px(8)), top = y + row * (tileH + px(8));
        items.push_back({RECT{left, top, left + tileW, top + tileH}, id});
        if (id == TileBluetooth && btArrow) items.push_back({RECT{left + tileW - px(BtArrowWidth), top, left + tileW, top + tileH}, TileBluetoothMore}); // drawn by drawTile
        ++placed;
    }
    if (placed) y += ((placed + 1) / 2) * tileH + ((placed + 1) / 2 - 1) * px(8) + px(10);
    else if (y == px(52)) y += px(12);
    items.push_back({RECT{w - px(8) - px(40), y + px(4), w - px(8), y + px(36)}, Customize});
    items.push_back({RECT{0, y, w, y + px(40)}, OpenSettings});
    contentHeight = y + px(40);
    hot.resize(items.size(), 0.f);
    SetPropW(window, L"NotNow.Quick.Items", (HANDLE)(INT_PTR)items.size());
    // A tile that lands in another slot (drag, hide, show) glides there from where it was.
    for (auto& item : items) {
        if (item.id < TileWifi || item.id >= TileWifi + TileCount) continue;
        auto old = lastBox.find(item.id);
        if (old != lastBox.end() && !ui::reducedMotion() && (old->second.left != item.box.left || old->second.top != item.box.top)) {
            auto& s = slide[item.id];
            s.x += (float)(old->second.left - item.box.left);
            s.y += (float)(old->second.top - item.box.top);
        }
        lastBox[item.id] = item.box;
    }
}
// The Display page: the header with its back arrow, then the blocks one under another.
static void layoutDisplay() {
    items.clear();
    int w = panelWidth, y = px(52);
    items.push_back({RECT{px(8), px(8), px(8) + px(36), px(44)}, PageBack});
    auto heading = [&](int block) { // a small heading over a block
        items.push_back({RECT{px(16), y, w - px(16), y + px(28)}, SectionTitle + block});
        y += px(28);
    };
    y += px(4);
    if (pendingMode.active) { // the question after a new mode stands over everything else
        RECT card{px(8), y, w - px(8), y + px(96)};
        items.push_back({card, ConfirmCard});
        int half = (card.right - card.left - px(12) * 2 - px(8)) / 2;
        items.push_back({RECT{card.left + px(12), card.bottom - px(12) - px(32), card.left + px(12) + half, card.bottom - px(12)}, ConfirmKeep});
        items.push_back({RECT{card.right - px(12) - half, card.bottom - px(12) - px(32), card.right - px(12), card.bottom - px(12)}, ConfirmRevert});
        y = card.bottom + px(8);
    }
    heading(0);
    // Monitors: a card per screen (number, name, "primary" on the first line; the brightness slider or "unavailable" under it).
    // The card is listed (and drawn) before its slider row; the card itself takes no clicks (itemAt skips it).
    int count = 0;
    {
        std::lock_guard<std::mutex> lock(screenMutex);
        count = (int)screens.size();
    }
    for (int i = 0; i < count; ++i) {
        bool hdr = false, sdr = false, night = false, warm = false;
        {
            std::lock_guard<std::mutex> lock(screenMutex);
            if (i < (int)screens.size()) {
                hdr = screens[i].hdrSupported;
                sdr = screens[i].hdrOn && screens[i].sdr >= 0;
                night = screens[i].probed;
                warm = night && screens[i].night.on;
            }
        }
        RECT card{px(8), y, w - px(8),
                  y + px(ScreenCardHeight + (hdr ? ScreenOptionHeight : 0) + (sdr ? ScreenSdrHeight : 0) + (night ? ScreenOptionHeight : 0) + (warm ? ScreenSdrHeight : 0))};
        items.push_back({card, ScreenCard + i});
        int sliderBottom = card.top + px(80);
        items.push_back({RECT{card.left + px(4), card.top + px(38), card.right - px(4), sliderBottom}, ScreenSlider + i});
        int row = sliderBottom + px(2);
        for (int option : {ScreenResolution, ScreenRate, ScreenScale, ScreenTurn}) {
            items.push_back({RECT{card.left + px(4), row, card.right - px(4), row + px(ScreenOptionHeight)}, option + i});
            row += px(ScreenOptionHeight);
        }
        if (hdr) {
            items.push_back({RECT{card.left + px(4), row, card.right - px(4), row + px(ScreenOptionHeight)}, ScreenHdr + i});
            row += px(ScreenOptionHeight);
        }
        if (sdr) {
            items.push_back({RECT{card.left + px(4), row, card.right - px(4), row + px(ScreenSdrHeight)}, ScreenSdr + i});
            row += px(ScreenSdrHeight);
        }
        if (night) { // the monitor's own night light (read from the INI with the list of screens)
            items.push_back({RECT{card.left + px(4), row, card.right - px(4), row + px(ScreenOptionHeight)}, ScreenNight + i});
            row += px(ScreenOptionHeight);
        }
        if (warm) items.push_back({RECT{card.left + px(4), row, card.right - px(4), row + px(ScreenSdrHeight)}, ScreenWarm + i});
        y = card.bottom + px(8);
    }
    if (!count) y += px(ScreenCardHeight) + px(8); // the list is on its way (a few ms): keep the room, so the page does not jump
    // Night light lives in each monitor's card (owner, 12.11.2026: its own light per screen); [quick] nightLight is now only the
    // whole-desktop effect for monitors that cannot warm themselves (syncNightFallback).
    // Colour filter: none, grey, invert, side by side; the chosen one is lit like a tile that is on.
    heading(2);
    {
        int gap = px(8), each = (w - px(16) - 2 * gap) / quick::FilterCount;
        for (int k = 0; k < quick::FilterCount; ++k) {
            int left = px(8) + k * (each + gap);
            items.push_back({RECT{left, y, left + each, y + px(40)}, FilterChoice + k});
        }
        y += px(40) + px(8);
        bool hdrSomewhere = false;
        {
            std::lock_guard<std::mutex> lock(screenMutex);
            for (auto& one : screens) hdrSomewhere = hdrSomewhere || one.hdrOn;
        }
        if (hdrSomewhere && count > 1) { // seen on the owner's PC: with HDR on one screen the filter showed only there
            items.push_back({RECT{px(16), y - px(4), w - px(16), y + px(36)}, FilterHint});
            y += px(36);
        }
    }
    y += px(4);
    items.push_back({RECT{0, y, w, y + px(40)}, DisplaySettings}); // like "Windows settings" under the main page
    y += px(40);
    finishPage(y);
    hot.resize(items.size(), 0.f);
    SetPropW(window, L"NotNow.Quick.Items", (HANDLE)(INT_PTR)items.size());
}
// The Bluetooth page: the header with its back arrow, a row per paired device (or one empty state), "Add device" at the bottom.
static void layoutBluetooth() {
    items.clear();
    int w = panelWidth, y = px(52) + px(8);
    items.push_back({RECT{px(8), px(8), px(8) + px(36), px(44)}, PageBack});
    if (bt::emptyOf(btNow.loaded, btNow.adapter, btNow.radioOn, btNow.devices.size()) == bt::Empty::None) {
        int rows = std::min<int>(MaxBtDevices, (int)btNow.devices.size());
        for (int i = 0; i < rows; ++i) {
            items.push_back({RECT{px(8), y, w - px(8), y + px(BtRowHeight)}, BtDevice + i});
            y += px(BtRowHeight);
        }
    } else { // reading (nothing drawn, the room is kept), no adapter, Bluetooth off, nothing paired
        items.push_back({RECT{px(8), y, w - px(8), y + px(136)}, BtEmpty});
        y += px(136);
    }
    y += px(8);
    items.push_back({RECT{0, y, w, y + px(40)}, BtAdd}); // like "Windows settings" under the main page
    y += px(40);
    finishPage(y);
    hot.resize(items.size(), 0.f);
    SetPropW(window, L"NotNow.Quick.Items", (HANDLE)(INT_PTR)items.size());
}
enum { Prev = 1, Next, MonthTitle, ClearAll = 50, DndToggle, MediaCard = 60, MediaPrevious, MediaPlay, MediaNext, MediaSeek, DayBase = 100, NoticeBase = 200, NoticeClose = 400 };
static int noticeRowHeight() { return px(80); }
static void layoutCenter() {
    items.clear();
    int w = panelWidth, y = 0;
    items.push_back({RECT{px(8), px(6), px(8) + px(40), px(46)}, Prev});
    items.push_back({RECT{w - px(8) - px(40), px(6), w - px(8), px(46)}, Next});
    items.push_back({RECT{px(52), px(6), w - px(52), px(46)}, MonthTitle});
    y = px(48) + px(24);
    int cellW = (w - px(16)) / 7, cellH = px(34);
    for (int i = 0; i < 42; ++i) {
        int col = i % 7, row = i / 7;
        int left = px(8) + col * cellW, top = y + row * cellH;
        items.push_back({RECT{left, top, left + cellW, top + cellH}, DayBase + i});
    }
    y += 6 * cellH + px(8);
    y += px(2);
    items.push_back({RECT{w - px(16) - px(96), y + px(6), w - px(16), y + px(38)}, ClearAll});
    items.push_back({RECT{px(8), y + px(4), px(8) + px(190), y + px(40)}, DndToggle});
    y += px(44);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(flyMonitor ? flyMonitor : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi);
    int room = (mi.rcWork.bottom - mi.rcWork.top) - px(40) - y - px(16);
    visibleNotices = std::clamp(room / noticeRowHeight(), 2, 5);
    int shown = notices.empty() ? 1 : std::min<int>(visibleNotices, (int)notices.size() - scrollFirst);
    if (notices.empty()) shown = 1;
    for (int i = 0; i < (notices.empty() ? 0 : shown); ++i) {
        RECT row{px(8), y + i * noticeRowHeight(), w - px(8), y + (i + 1) * noticeRowHeight()};
        items.push_back({row, NoticeBase + i});
        items.push_back({RECT{row.right - px(30), row.top + px(6), row.right - px(6), row.top + px(30)}, NoticeClose + i});
    }
    y += (notices.empty() ? px(64) : shown * noticeRowHeight()) + px(8);
    contentHeight = y;
    hot.resize(items.size(), 0.f);
    SetPropW(window, L"NotNow.Quick.Items", (HANDLE)(INT_PTR)items.size());
    SetPropW(window, L"NotNow.Quick.Notices", (HANDLE)(INT_PTR)notices.size());
}
// The player flyout (`--media`): the card and its three buttons; the buttons come first, the first item under the pointer wins.
static void layoutMedia() {
    items.clear();
    int w = panelWidth, side = px(34), margin = px((int)ui::space::Large), cover = px(72), left = w - margin - 3 * side, mid = margin + cover / 2;
    items.push_back({RECT{left, mid - side / 2, left + side, mid + side / 2}, MediaPrevious});
    items.push_back({RECT{left + side, mid - side / 2, left + 2 * side, mid + side / 2}, MediaPlay});
    items.push_back({RECT{left + 2 * side, mid - side / 2, left + 3 * side, mid + side / 2}, MediaNext});
    items.push_back({RECT{margin, margin + cover + px(6), w - margin, margin + cover + px(28)}, MediaSeek}); // the progress bar: click or drag to seek
    items.push_back({RECT{margin, margin, w - margin, margin + cover}, MediaCard});
    contentHeight = margin + cover + px(52);
    hot.resize(items.size(), 0.f);
    SetPropW(window, L"NotNow.Quick.Items", (HANDLE)(INT_PTR)items.size());
}
// The blocks of the Display page come in one after another, like the groups of the main page.
static int displayGroupOf(int id) {
    if (id == PageBack) return 0;
    if (id == ConfirmCard || id == ConfirmKeep || id == ConfirmRevert) return 1;
    if (id == SectionTitle || isScreenCard(id) || isScreenSlider(id) || isScreenOption(id) || isScreenHdr(id) || isScreenSdr(id) || isScreenNight(id) || isScreenWarm(id))
        return 1;
    if (id == SectionTitle + 1 || id == NightCard || id == NightSwitch || id == NightWarmth) return 2;
    if (id == SectionTitle + 2 || isFilterChoice(id) || id == FilterHint) return 3;
    return 4; // the settings row
}
// Rows that belong together come in together (the calendar is one group, not 42 steps).
static int groupOf(const Item& item) {
    int id = item.id;
    if (mode == 1 && page == PageDisplay) return displayGroupOf(id);
    if (mode == 1 && page == PageBluetooth) return id == PageBack ? 0 : isBtDevice(id) || id == BtEmpty ? 1 : 2;
    if (mode == 1 && (page == PagePhone || page == PagePhoneApps || page == PageFocus)) return id == PageBack ? 0 : 1;
    if (mode == 1) {
        if (id == VolumeMute || id == VolumeSlider || id == VolumeDevice) return 0;
        if (id == BrightnessSlider || (id >= DeviceBase && id < DeviceBase + MaxDevices)) return 1;
        if (id >= TileWifi && id < TileWifi + TileCount) {
            auto at = std::find(tileOrder.begin(), tileOrder.end(), id);
            return std::min(MaxGroups - 2, 2 + (int)(at - tileOrder.begin()) / 2);
        }
        return 5;
    }
    if (id >= NoticeClose) return std::min(MaxGroups - 1, 2 + id - NoticeClose);
    if (id >= NoticeBase) return std::min(MaxGroups - 1, 2 + id - NoticeBase);
    if (id == ClearAll || id == DndToggle) return 1;
    return 0;
}
// Fades and lifts one row of the list (rows of one group share a layer, shown rows take none: ui::FadeLayers).
// `away` 0..1: the row leaves to the right while it fades (a dismissed notification).
static void rowFade(ui::FadeLayers& fades, float amount, float lift, float away = 0.f, float width = 0.f) {
    float shown = ui::ease(std::clamp(amount, 0.f, 1.f)), gone = ui::ease(std::clamp(away, 0.f, 1.f));
    fades.row(shown * (1.f - gone), gone * width * .6f, (1.f - shown) * lift);
}
// A notification closed with its cross slides out (NoticeLeaveTime), then it is removed and the cards below move up.
static int leavingNotice = -1; // index into `notices`, -1 = none
static double leavingAt = 0;
constexpr float NoticeLeaveTime = .18f;
static void removeNotice(int index);
static void clearNotices();
static double clearingAt = 0; // "Clear all": the visible cards leave one after another (ClearStagger apart), then the log is emptied
constexpr float ClearStagger = .04f;
static float leaveAmount(const Item& item) {
    if (clearingAt > 0 && item.id >= NoticeBase && item.id != ClearAll) {
        int k = item.id >= NoticeClose ? item.id - NoticeClose : item.id - NoticeBase;
        return std::clamp((float)((nowMs() - clearingAt) / 1000.0 - k * ClearStagger) / NoticeLeaveTime, 0.f, 1.f);
    }
    if (leavingNotice < 0 || item.id < NoticeBase) return 0.f;
    int index = scrollFirst + item.id - (item.id >= NoticeClose ? NoticeClose : NoticeBase);
    if (index != leavingNotice) return 0.f;
    return std::clamp((float)((nowMs() - leavingAt) / 1000.0) / NoticeLeaveTime, 0.f, 1.f);
}
static float groupAmount(const Item& item) {
    int g = groupOf(item);
    return g >= 0 && g < (int)appear.size() ? appear[g] : 1.f;
}
static void accessibilitySync();
static void relayout() {
    appear.resize(MaxGroups, ui::reducedMotion() ? 1.f : 0.f);
    if (mode == 1) {
        layoutQuick();
        SetPropW(window, L"NotNow.Quick.Page", (HANDLE)(INT_PTR)page); // for scripts and tests: which page is up
    } else if (mode == 3) layoutMedia();
    else layoutCenter();
    applyGeometry();
    accessibilitySync();
    InvalidateRect(window, nullptr, FALSE);
    wake(); // a new row or a grown list eases in
}
// The first item that contains the point (an item that lies over another is listed before it: the device chevron before the
// volume slider, "..." before the settings row). The cross of a notification is the exception: it is drawn over its card, so
// it comes after the card and wins here (without this the card took every click and no notification could be closed).
static int itemAt(int x, int y) {
    if (mode == 2 && !centerShowsContent()) return -1; // the card is still the size of the clock: nothing to press
    auto inside = [&](int i) {
        if (pageScrollMax > 0 && items[i].id != PageBack && y < px(52)) return false; // scrolled up under the header
        return x >= items[i].box.left && x < items[i].box.right && y >= items[i].box.top && y < items[i].box.bottom;
    };
    for (int i = 0; i < (int)items.size(); ++i)
        if (inside(i)) {
            int id = items[i].id;
            if (inert(id)) continue; // a card only frames its controls, a heading is text
            if (id >= NoticeBase && id < NoticeClose && i + 1 < (int)items.size() && items[i + 1].id == NoticeClose + (id - NoticeBase) && inside(i + 1))
                return i + 1;
            if (id == TileBluetooth && i + 1 < (int)items.size() && items[i + 1].id == TileBluetoothMore && inside(i + 1)) return i + 1; // the arrow on the tile

            return i;
        }
    return -1;
}
static int indexOfId(int id) {
    for (size_t i = 0; i < items.size(); ++i)
        if (items[i].id == id) return (int)i;
    return -1;
}
