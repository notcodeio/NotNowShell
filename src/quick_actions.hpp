#pragma once
// Part of quick.cpp: frame step, input actions, accessibility and timers
static void draw() {
    auto rt = target.begin(device, window);
    if (!rt) return;
    RECT r;
    GetClientRect(window, &r);
    ui::Canvas c{rt, device.write, style};
    rt->Clear(render::color(style.bg));
    ui::card(c, render::rect(r));
    if (mode == 1) drawQuick(rt, r);
    else if (centerShowsContent()) drawCenter(rt, r); // a small calendar is only the card: no text, no list
    target.end();
}
static void step() {
    double now = nowMs();
    float dt = lastTick ? (float)std::min((now - lastTick) / 1000.0, .05) : .016f;
    lastTick = now;
    bool busy = ui::popupMoving(openedAt, closingAt, closing, now);
    for (size_t i = 0; i < hot.size(); ++i) busy |= ui::approach(hot[i], (int)i == selected ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= press.step(dt, ui::reducedMotion());
    busy |= stepMediaFade(dt); // the cover and the captions dissolve; the seek bar is not part of it
    busy |= quickfocus::step(dt); // the Focus page: the wheels ease to their rows
    appearClock += dt;
    for (size_t g = 0; g < appear.size(); ++g) { // groups come in one after another (bounded stagger), all done within the open time
        appear[g] = ui::reducedMotion() ? 1.f : motion::staggerProgress(appearClock / ui::time::Open, (int)g);
        busy |= appear[g] < 1.f;
    }
    if (clearingAt > 0) {
        busy = true;
        int shownCards = std::min<int>(visibleNotices, (int)notices.size() - scrollFirst);
        if ((now - clearingAt) / 1000.0 >= NoticeLeaveTime + ClearStagger * std::max(0, shownCards)) {
            clearingAt = 0;
            clearNotices();
            relayout();
        }
    }
    if (leavingNotice >= 0) {
        busy = true;
        if ((now - leavingAt) / 1000.0 >= NoticeLeaveTime) {
            removeNotice(leavingNotice);
            relayout();
        }
    }
    float goal = (float)contentHeight; // the card grows to its content; the calendar's open/close uses the clock rectangle instead
    if (ui::reducedMotion() || centerGrowsFromClock()) heightShown = goal;
    else heightShown = heightShown + (goal - heightShown) * (1.f - expf(-16.f * dt));
    if (fabsf(heightShown - goal) < .6f) heightShown = goal;
    busy |= heightShown != goal;
    for (auto at = slide.begin(); at != slide.end();) {
        at->second.x *= expf(-18.f * dt);
        at->second.y *= expf(-18.f * dt);
        if (fabsf(at->second.x) < .5f && fabsf(at->second.y) < .5f) at = slide.erase(at);
        else {
            busy = true;
            ++at;
        }
    }
    applyGeometry();
    InvalidateRect(window, nullptr, FALSE);
    if (ui::popupGone(openedAt, closingAt, closing, now)) {
        DestroyWindow(window);
        return;
    }
    if (!busy) {
        frames.enable(false);
        lastTick = 0;
    }
}
// ---- Actions -----------------------------------------------------------------------------------------------------------------------
static void setVolumeFromX(int x) {
    int index = indexOfId(VolumeSlider);
    if (index < 0) return;
    auto track = sliderTrack(items[index].box);
    float value = std::clamp((x - track.left) / (float)std::max<LONG>(1, track.right - track.left), 0.f, 1.f);
    bool unmute = muted && value > 0;
    volume = value;
    if (unmute) muted = FALSE;
    volumeLoaded = true;
    requestVolume(value, unmute ? 0 : -1);
}
static void setBrightnessFromX(int x) {
    int index = indexOfId(BrightnessSlider);
    if (index < 0) return;
    auto track = sliderTrack(items[index].box);
    setBrightness((int)lroundf(std::clamp((x - track.left) / (float)std::max<LONG>(1, track.right - track.left), 0.f, 1.f) * 100.f));
}
// The sliders of the Display page: a monitor's brightness.
static bool pageSlider(int id) {
    return id == NightWarmth || isScreenWarm(id) || (isScreenSlider(id) && screenBrightness(id - ScreenSlider) >= 0) || (isScreenSdr(id) && screenSdr(id - ScreenSdr) >= 0);
}
static void applyNight();
// The first time the Display page sees the monitors: the old global switch ([quick] nightLight) becomes each monitor's own
// ([night] <key>=on,kelvin, [night] started=1), and the helper takes it from there. Later it only wakes the helper.
static void syncNightFallback() {
    std::vector<std::pair<std::wstring, std::wstring>> lines;
    {
        std::lock_guard<std::mutex> lock(screenMutex);
        if (screens.empty()) return;
        for (auto& one : screens) {
            if (!one.probed) return;
            if (!one.key.empty()) lines.push_back({one.key, quick::screens::formatNight(one.night)});
        }
    }
    bool started = GetPrivateProfileIntW(L"night", L"started", 0, configPath.c_str()) != 0;
    if (!started || nightOn) {
        ConfigTransaction tx(configPath.c_str());
        bool ok = tx.begin();
        if (!started)
            for (auto& line : lines) ok = ok && tx.write(L"night", line.first.c_str(), line.second);
        ok = ok && tx.write(L"night", L"started", L"1") && tx.write(L"quick", L"nightLight", L"0");
        if (ok && tx.commit()) nightOn = false;
    }
    wholeDesktopNight = false;
    applyNight();
}
static void writeScreenNight(int index) {
    std::wstring key, value;
    {
        std::lock_guard<std::mutex> lock(screenMutex);
        if (index < 0 || index >= (int)screens.size() || screens[index].key.empty()) return;
        key = screens[index].key;
        value = quick::screens::formatNight(screens[index].night);
    }
    writeConfigValue(configPath.c_str(), L"night", key.c_str(), value.c_str());
    applyNight(); // the helper glides this monitor's ramp to the new setting
}
static void toggleScreenNight(int index) {
    {
        std::lock_guard<std::mutex> lock(screenMutex);
        if (index < 0 || index >= (int)screens.size() || !screens[index].probed) return;
        screens[index].night.on = !screens[index].night.on;
    }
    writeScreenNight(index);
}
static void setScreenKelvin(int index, int kelvin) {
    kelvin = std::clamp(kelvin, 2000, 6000);
    {
        std::lock_guard<std::mutex> lock(screenMutex);
        if (index < 0 || index >= (int)screens.size() || screens[index].night.kelvin == kelvin) return; // a drag writes per 100 K step
        screens[index].night.kelvin = kelvin;
    }
    writeScreenNight(index);
}
// The SDR brightness row has its label on the left, so its track starts further in than the glyph rows.
static RECT pageTrack(int id, const RECT& row) {
    RECT track = sliderTrack(row);
    if (isScreenSdr(id)) {
        track.left = row.left + px(132);
        track.right = row.right - px(72);
    }
    return track;
}
static void applyNight();
static void writeSetting(const wchar_t* section, const wchar_t* key, const wchar_t* value);
// Night light: the tile and the Display page change the same two settings, so both always show the same.
static void toggleNight() {
    nightOn = !nightOn;
    writeSetting(L"quick", L"nightLight", nightOn ? L"1" : L"0");
    applyNight();
}
static void setNightKelvin(int kelvin) {
    kelvin = std::clamp(kelvin, 2000, 6000);
    if (kelvin == nightTemp) return; // a drag writes the file only when the value moves by a step (100 K)
    nightTemp = kelvin;
    writeSetting(L"quick", L"nightTemperature", std::to_wstring(kelvin).c_str());
    if (nightOn) applyNight(); // the helper reads the new warmth at once
}
static void setPageSliderFromX(int id, int x) {
    int index = indexOfId(id);
    if (index < 0) return;
    auto track = pageTrack(id, items[index].box);
    float value = std::clamp((x - track.left) / (float)std::max<LONG>(1, track.right - track.left), 0.f, 1.f);
    if (isScreenSlider(id)) setScreenBrightness(id - ScreenSlider, (int)lroundf(value * 100.f));
    else if (isScreenSdr(id)) setScreenSdr(id - ScreenSdr, (int)lroundf(value * 100.f));
    else if (isScreenWarm(id)) setScreenKelvin(id - ScreenWarm, quick::kelvinOfWarmth(value));
    else if (id == NightWarmth) setNightKelvin(quick::kelvinOfWarmth(value));
}
static void adjust(int id, int delta) {
    if (isScreenSlider(id)) {
        int now = screenBrightness(id - ScreenSlider);
        if (now >= 0) setScreenBrightness(id - ScreenSlider, now + delta);
    } else if (isScreenSdr(id)) {
        int now = screenSdr(id - ScreenSdr);
        if (now >= 0) setScreenSdr(id - ScreenSdr, now + delta);
    } else if (isScreenWarm(id)) {
        setScreenKelvin(id - ScreenWarm, screenNight(id - ScreenWarm).kelvin - delta * 20);
    } else if (id == NightWarmth)
        setNightKelvin(nightTemp - delta * 20); // a step of 5 = 100 K warmer or cooler
    else if (id == VolumeSlider) {
        bool unmute = muted && delta > 0;
        volume = std::clamp(volume + delta / 100.f, 0.f, 1.f);
        if (unmute) muted = FALSE;
        volumeLoaded = true;
        requestVolume(volume, unmute ? 0 : -1);
    } else if (id == BrightnessSlider && brightness.load() >= 0)
        setBrightness(brightness.load() + delta);
}
static void writeSetting(const wchar_t* section, const wchar_t* key, const wchar_t* value) {
    writeConfigValue(configPath.c_str(), section, key, value);
}
static void moveDraggedTile(int x, int y) {
    // The tile slot nearest to the pointer; the dragged tile takes that place in the order and the others close up.
    int best = -1;
    long long bestDistance = LLONG_MAX;
    int slot = 0, target = -1;
    for (int id : tileOrder) {
        int at = indexOfId(id);
        if (at >= 0) {
            long long dx = x - (items[at].box.left + items[at].box.right) / 2, dy = y - (items[at].box.top + items[at].box.bottom) / 2;
            if (dx * dx + dy * dy < bestDistance) {
                bestDistance = dx * dx + dy * dy;
                best = slot;
            }
        }
        ++slot;
    }
    auto from = std::find(tileOrder.begin(), tileOrder.end(), tileDragging);
    if (from == tileOrder.end() || best < 0) return;
    target = best;
    int current = (int)(from - tileOrder.begin());
    if (target == current) return;
    tileOrder.erase(from);
    tileOrder.insert(tileOrder.begin() + std::min<int>(target, (int)tileOrder.size()), tileDragging);
    relayout();
}
static void writeTileOrder() {
    std::vector<int> indices;
    for (int id : tileOrder) indices.push_back(id - TileWifi);
    writeSetting(L"quick", L"tiles", quick::shown::joinOrder(indices, tileNames, TileCount).c_str());
}
static void applyNight() {
    nightlight::apply(configPath.c_str(), nightlight::wanted(configPath.c_str()).any()); // the helper keeps the lights and the filter
}
// Which sliders and tiles stay in the panel: a ticked list at the pointer (the "..." button or a right click).
// `aboveRight`: `at` is the top-right corner of the "..." button, so the card stands above it and never under the pointer
// (a press opens the list, the release must not pick the row that landed beneath it).
static void showCustomize(POINT at, bool aboveRight = false) {
    std::vector<ui::MenuItem> list;
    auto add = [&](int id, const std::wstring& label, bool on) {
        ui::MenuItem m;
        m.id = id;
        m.label = label;
        m.detail = on ? L"✓" : L"";
        m.stays = true; // the list stays open: several rows can be changed in one go
        list.push_back(m);
    };
    ui::MenuItem head;
    head.id = 1;
    head.label = tr::pick(L"Show", L"Показывать");
    head.disabled = true;
    list.push_back(head);
    list.push_back(ui::MenuItem::line());
    add(100, tr::pick(L"Volume", L"Громкость"), shownSliders & 1u);
    add(101, tr::pick(L"Brightness", L"Яркость"), shownSliders & 2u);
    list.push_back(ui::MenuItem::line());
    for (int id = TileWifi; id < TileWifi + TileCount; ++id)
        if (id != TileNight) add(200 + id - TileWifi, tileInfo(id).label, tileShown(id));
    ui::MenuPlacement where;
    where.at = at;
    where.aboveRight = aboveRight;
    where.onStay = [](int chosen, std::vector<ui::MenuItem>& rows) {
        if (chosen >= 200 && chosen < 200 + TileCount) {
            int id = TileWifi + chosen - 200;
            auto found = std::find(tileOrder.begin(), tileOrder.end(), id);
            if (found != tileOrder.end()) tileOrder.erase(found);
            else tileOrder.push_back(id);
            writeTileOrder();
        } else if (chosen == 100 || chosen == 101) {
            shownSliders ^= 1u << (chosen - 100);
            writeSetting(L"quick", L"sliders", quick::shown::join(shownSliders, sliderNames, 2).c_str());
        } else
            return;
        for (auto& row : rows) {
            if (row.id == 100 || row.id == 101) row.detail = shownSliders & (1u << (row.id - 100)) ? L"✓" : L"";
            else if (row.id >= 200 && row.id < 200 + TileCount) row.detail = tileShown(TileWifi + row.id - 200) ? L"✓" : L"";
        }
        selected = -1;
        relayout();
    };
    menuOpen = true;
    ui::popup(device, style, window, list, where);
    menuOpen = false;
    returnFocus();
}
// Display modes through DisplaySwitch.exe (what Win+P does): PC screen only, duplicate, extend, second screen only.
static void chooseProjection(POINT at) {
    std::vector<ui::MenuItem> list;
    const wchar_t* flags[] = {L"/internal", L"/clone", L"/extend", L"/external"};
    const std::wstring names[] = {tr::pick(L"PC screen only", L"Только экран ПК"), tr::pick(L"Duplicate", L"Повторяющийся"),
                                  tr::pick(L"Extend", L"Расширить"), tr::pick(L"Second screen only", L"Только второй экран")};
    for (int i = 0; i < 4; ++i) {
        ui::MenuItem m;
        m.id = i + 1;
        m.label = names[i];
        list.push_back(m);
    }
    ui::MenuPlacement where;
    where.at = at;
    menuOpen = true;
    int chosen = ui::popup(device, style, window, list, where);
    menuOpen = false;
    returnFocus();
    if (chosen >= 1 && chosen <= 4) {
        wchar_t system[MAX_PATH]{};
        GetSystemDirectoryW(system, MAX_PATH);
        std::wstring exe = std::wstring(system) + L"\\DisplaySwitch.exe";
        ShellExecuteW(nullptr, L"open", exe.c_str(), flags[chosen - 1], nullptr, SW_HIDE);
        startClose();
    }
}
// The sound output: the playback devices, the current one ticked (like the mixer).
static void chooseOutput(POINT at) {
    auto devices = audio::outputs();
    if (devices.size() < 2) return;
    std::vector<ui::MenuItem> list;
    for (size_t k = 0; k < devices.size() && k < 32; ++k) {
        ui::MenuItem m;
        m.id = (int)k + 1;
        m.label = devices[k].name;
        m.detail = devices[k].current ? L"✓" : L"";
        list.push_back(m);
    }
    ui::MenuPlacement where;
    where.at = at;
    menuOpen = true;
    int chosen = ui::popup(device, style, window, list, where);
    menuOpen = false;
    returnFocus();
    if (chosen > 0 && chosen <= (int)devices.size() && !devices[chosen - 1].current && audio::setDefaultOutput(devices[chosen - 1].id)) {
        refreshVolume(true); // the new default device: the worker connects and reads its level again
        relayout();
    }
}
// What a row's list returns: the 1-based size or turn, or the scale in percent.
static void applyScreenChoice(int id, int chosen) {
    int kind = id - id % 20, index = id - kind;
    Screen one;
    if (chosen <= 0 || !screenAt(index, one)) return;
    if (kind == ScreenResolution && chosen <= (int)one.sizes.size()) requestMode(index, one.sizes[chosen - 1], one.orientation);
    else if (kind == ScreenTurn && chosen <= 4) requestMode(index, one.size, chosen - 1);
    else if (kind == ScreenRate) requestMode(index, one.size, one.orientation, chosen); // the rate in Hz
    else if (kind == ScreenScale) requestScale(index, chosen);
    relayout();
}
// A row of a monitor card: its list of choices next to the row, the current one ticked.
static void chooseScreenOption(int id) {
    int kind = id - id % 20, index = id - kind, at = indexOfId(id);
    Screen one;
    if (at < 0 || !screenAt(index, one) || pendingMode.active || pendingMode.busy) return;
    if (kind == ScreenScale && !one.scaleKnown) { // Windows did not answer: its own page can do it
        launchNow(window, L"ms-settings:display");
        startClose();
        return;
    }
    std::vector<ui::MenuItem> list;
    auto add = [&](int value, const std::wstring& label, bool current) {
        ui::MenuItem m;
        m.id = value;
        m.label = label;
        m.detail = current ? L"✓" : L"";
        list.push_back(m);
    };
    if (kind == ScreenResolution)
        for (size_t k = 0; k < one.sizes.size() && k < 16; ++k)
            add(1 + (int)k, screenSizeText(quick::screens::rotatedSize(one.sizes[k], 0, one.orientation)) + (k == 0 ? tr::pick(L"  (recommended)", L"  (рекомендуется)") : L""),
                one.sizes[k] == one.size);
    else if (kind == ScreenRate) {
        for (int hz : quick::screens::ratesAt(one.modes, one.size)) add(hz, std::to_wstring(hz) + tr::pick(L" Hz", L" Гц"), hz == one.hz);
        if (list.size() < 2) return;
    } else if (kind == ScreenScale) {
        int now = quick::screens::scalePercent(one.scaleMin, one.scaleNow), recommended = quick::screens::recommendedScale(one.scaleMin);
        for (int percent : quick::screens::scaleChoices(one.scaleMin, one.scaleMax))
            add(percent, std::to_wstring(percent) + L" %" + (percent == recommended ? tr::pick(L"  (recommended)", L"  (рекомендуется)") : L""), percent == now);
    } else
        for (int turn = 0; turn < 4; ++turn) add(1 + turn, turnName(turn), turn == one.orientation);
    if (list.empty()) return;
    POINT where{items[at].box.right, items[at].box.bottom};
    ClientToScreen(window, &where);
    ui::MenuPlacement spot;
    spot.at = where;
    menuOpen = true;
    int chosen = ui::popup(device, style, window, list, spot);
    menuOpen = false;
    returnFocus();
    applyScreenChoice(id, chosen);
}
static void startMonitors();
// Switches the page inside the same window: the rows of the new page come in group by group, the card grows or shrinks to it.
static void openPage(int next) {
    if (page == next) return;
    page = next;
    pageScroll = 0;
    selected = -1;
    keyed = false;
    press.up();
    std::fill(appear.begin(), appear.end(), ui::reducedMotion() ? 1.f : 0.f);
    appearClock = 0.f;
    if (page == PagePhone) {
        quickphone::refresh();
        SetTimer(window, PhoneTimer, 700, nullptr);
    } else
        KillTimer(window, PhoneTimer);
    if (page == PageDisplay) startMonitors();
    else if (page == PageBluetooth) { // the worker starts with the first visit and reads again on every later one
        btService.start(window, BtReady);
        btService.refresh();
        btNow = btService.snapshot();
    } else { // back on the main page: its brightness slider shows what the page did to the same monitor
        std::lock_guard<std::mutex> lock(screenMutex);
        for (auto& one : screens)
            if (one.monitor == brightnessMonitor && one.brightness >= 0 && brightness.load() >= 0) brightness = one.brightness;
    }
    relayout();
}
static void activate(int id) {
    if (isFocusId(id)) { // the Focus page: Start (Enter on a wheel starts too); the wheels themselves act through the pointer
        if (id == FocusStart || isFocusWheel(id)) quickfocus::start();
        return;
    }
    if (isPhoneId(id)) { // the Phone page and its programs
        activatePhone(id);
        relayout();
        return;
    }
    if (isScreenOption(id)) {
        chooseScreenOption(id);
        return;
    }
    if (isScreenNight(id)) {
        toggleScreenNight(id - ScreenNight);
        relayout();
        return;
    }
    if (isScreenHdr(id)) { // no "Keep?" question: HDR never leaves a screen unusable, and Windows itself does not ask
        requestHdr(id - ScreenHdr);
        return;
    }
    if (isBtDevice(id)) { // a sound device: connect or disconnect it on the worker; the row says "Connecting…" at once
        size_t index = (size_t)(id - BtDevice);
        if (index < btNow.devices.size() && bt::canToggle(btNow.devices[index]) && btService.request(btNow.devices[index].address, bt::pressWants(btNow.devices[index])))
            btNow = btService.snapshot();
        relayout();
        return;
    }
    switch (id) {
        case VolumeMute:
            muted = !muted;
            requestVolume(-1.f, muted ? 1 : 0);
            break;
        case TileWifi:
            toggleWifi();
            break;
        case TileBluetooth: {
            bool known;
            {
                std::lock_guard<std::mutex> lock(lockData);
                known = bluetoothPresent;
            }
            if (known) startRadios(1);
            else launchNow(window, L"ms-settings:bluetooth");
            break;
        }
        case TileAirplane: {
            bool known;
            {
                std::lock_guard<std::mutex> lock(lockData);
                known = airplaneKnown;
            }
            if (known) startRadios(2);
            else launchNow(window, L"ms-settings:network-airplanemode");
            break;
        }
        case TileNight:
        case NightSwitch:
            toggleNight();
            break;
        case FilterChoice + quick::FilterNone:
        case FilterChoice + quick::FilterGray:
        case FilterChoice + quick::FilterInvert:
            if (colorFilter == id - FilterChoice) break;
            colorFilter = id - FilterChoice;
            writeSetting(L"quick", L"colorFilter", quick::filterName(colorFilter));
            applyNight(); // the helper takes the new matrix, starts for it, or ends when nothing is left on
            break;
        case TileDnd:
            dndOn = !dndOn;
            writeSetting(L"notifications", L"dnd", dndOn ? L"1" : L"0");
            break;
        case TilePower:
            cyclePowerMode();
            break;
        case TileProject: {
            int index = indexOfId(TileProject);
            POINT at{};
            if (index >= 0) at = POINT{items[index].box.left, items[index].box.bottom};
            ClientToScreen(window, &at);
            chooseProjection(at);
            return;
        }
        case TileFocus:
            if (focusEnd() > (long long)time(nullptr)) { // running: a press stops it
                writeSetting(L"quick", L"focusUntil", L"0");
                break;
            }
            quickfocus::open(); // not running: the wheels choose how long
            openPage(PageFocus);
            return;
        case TileKeys: {
            // Our own on-screen keyboard (NotNowKeys.exe, a second launch closes it or brings a minimized one back); the classic
            // osk.exe when the program is missing. The touch keyboard host (TabTip.exe) is no way out: it starts but shows nothing on a
            // PC without a touch screen or the touch keyboard service (checked 24.10.2026).
            auto arguments = L"--config \"" + configPath + L"\"";
            wchar_t self[MAX_PATH * 2]{};
            GetModuleFileNameW(nullptr, self, MAX_PATH * 2);
            std::wstring folder = self;
            folder.resize(folder.find_last_of(L"\\/") + 1);
            if (GetFileAttributesW((folder + L"NotNowKeys.exe").c_str()) != INVALID_FILE_ATTRIBUTES) {
                launchNow(window, folder + L"NotNowKeys.exe", arguments.c_str());
            } else {
                wchar_t system[MAX_PATH]{};
                launchNow(window, GetSystemDirectoryW(system, MAX_PATH) ? std::wstring(system) + L"\\osk.exe" : std::wstring(L"osk.exe"));
            }
            startClose();
            return;
        }
        case VolumeDevice: {
            int index = indexOfId(VolumeDevice);
            POINT at{};
            if (index >= 0) at = POINT{items[index].box.right, items[index].box.bottom};
            ClientToScreen(window, &at);
            chooseOutput(at);
            return;
        }
        case Customize: {
            int index = indexOfId(Customize);
            POINT at{};
            if (index >= 0) at = POINT{items[index].box.right, items[index].box.bottom};
            ClientToScreen(window, &at);
            // Low on the screen the card stands above the button; high up (panel on top) it hangs below it.
            MONITORINFO mi{sizeof(mi)};
            GetMonitorInfoW(MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST), &mi);
            bool above = at.y > (mi.rcWork.top + mi.rcWork.bottom) / 2;
            if (above && index >= 0) {
                POINT top{items[index].box.right, items[index].box.top};
                ClientToScreen(window, &top);
                at = top;
            }
            showCustomize(at, above);
            return;
        }
        case OpenSettings:
            launchNow(window, L"ms-settings:");
            startClose();
            return;
        case TileTheme: {
            // Windows' dark/light mode for apps and the system (windows_mode.hpp writes and announces it on a worker thread);
            // NotNow themes that follow Windows (material, clarity) recolour themselves from that announcement.
            windowsLight = !windowsLight;
            themeSwitchedAt = nowMs();
            int light = windowsLight ? 1 : 0;
            winmode::applyAsync(winmode::Snapshot{light, light});
            break;
        }
        case TileDisplay:
            openPage(PageDisplay);
            return;
        case TilePhone:
            openPage(PagePhone);
            return;
        case PageBack:
            openPage(page == PagePhoneApps ? PagePhone : PageQuick);
            return;
        case TileBluetoothMore:
            openPage(PageBluetooth);
            return;
        case BtAdd: // pairing is Windows' own job
            launchNow(window, L"ms-settings:bluetooth");
            startClose();
            return;
        case DisplaySettings:
            launchNow(window, L"ms-settings:display");
            startClose();
            return;
        case ConfirmKeep:
            keepMode();
            break;
        case ConfirmRevert:
            revertMode();
            break;
    }
    relayout();
}
static void startMonitors() { refreshScreens(); }
static void removeNotice(int index) {
    leavingNotice = -1;
    if (index < 0 || index >= (int)notices.size()) return;
    quick::removeHistoryEntry(logPath(), notices[index].raw);
    notices.erase(notices.begin() + index);
    logBytes.clear();
    scrollFirst = std::clamp(scrollFirst, 0, std::max(0, (int)notices.size() - visibleNotices));
}
static void clearNotices() {
    leavingNotice = -1;
    quick::writeHistory(logPath(), {});
    notices.clear();
    logBytes.clear();
    scrollFirst = 0;
}
// A click on the record of a notification (R62): the program that sent it comes forward when it has a window, otherwise it starts.
static void openNoticeApp(const quick::Entry& entry) {
    if (entry.launch.empty()) return;
    if (HWND shown = noticeapp::findWindow(entry.launch)) {
        noticeapp::bringForward(shown);
        return;
    }
    if (noticeapp::startsWith(entry.launch, noticeapp::ExePrefix)) run(window, entry.launch.substr(wcslen(noticeapp::ExePrefix)));
    else if (noticeapp::startsWith(entry.launch, noticeapp::AumidPrefix)) run(window, std::wstring(L"shell:AppsFolder") + L"\\" + entry.launch.substr(wcslen(noticeapp::AumidPrefix)));
}
static void activateCenter(int id) {
    if (id == Prev || id == Next) {
        quick::cal::shift(calendarYear, calendarMonth, id == Next ? 1 : -1);
        dayIndex = -1;
    } else if (id == MonthTitle) {
        SYSTEMTIME now;
        GetLocalTime(&now);
        calendarYear = now.wYear;
        calendarMonth = now.wMonth;
        dayIndex = -1;
    } else if (id >= DayBase && id < DayBase + 42) {
        // the day cells are not controls
    } else if (id == ClearAll) {
        if (clearingAt > 0 || notices.empty()) return;
        if (ui::reducedMotion()) clearNotices();
        else {
            if (leavingNotice >= 0) removeNotice(leavingNotice);
            clearingAt = nowMs();
        }
    } else if (id == MediaPlay || id == MediaPrevious || id == MediaNext) {
        if (id == MediaPlay && mediaNow.canPlayPause) mediaService.send(media::Command::PlayPause);
        else if (id == MediaPrevious && mediaNow.canPrevious) mediaService.send(media::Command::Previous);
        else if (id == MediaNext && mediaNow.canNext) mediaService.send(media::Command::Next);
    } else if (id == DndToggle) {
        dndOn = !dndOn;
        writeSetting(L"notifications", L"dnd", dndOn ? L"1" : L"0");
    } else if (id >= NoticeBase && id < NoticeClose) {
        int index = scrollFirst + id - NoticeBase;
        if (index >= 0 && index < (int)notices.size() && index != leavingNotice && !notices[index].launch.empty()) {
            openNoticeApp(notices[index]);
            startClose();
        }
    } else if (id >= NoticeClose) {
        int index = scrollFirst + id - NoticeClose;
        if (index >= 0 && index < (int)notices.size() && index != leavingNotice) {
            if (leavingNotice >= 0) { // a second cross while the first card is still leaving: finish that one first
                int earlier = leavingNotice;
                removeNotice(earlier);
                if (earlier < index) --index;
            }
            if (ui::reducedMotion()) removeNotice(index);
            else {
                leavingNotice = index;
                leavingAt = nowMs();
            }
        }
    }
    relayout();
}
// ---- Accessibility (Narrator, MSAA/UI Automation bridge): every control the window draws is told to the system ---------------------
static a11y::Bridge accessible;
static std::vector<std::wstring> accessNames, accessValues;
static std::vector<a11y::Item> accessItems;
// What one item is for a screen reader; false for what only decorates (cards, headings, day cells, the seek line).
static bool describeItem(const Item& item, std::wstring& name, std::wstring& value, LONG& role, LONG& state, UINT& actions) {
    int id = item.id;
    role = ROLE_SYSTEM_PUSHBUTTON;
    state = STATE_SYSTEM_FOCUSABLE;
    actions = a11y::Focus | a11y::Activate;
    if (inert(id) || id == MediaCard || id == MediaSeek || (mode == 2 && id >= DayBase && id < DayBase + 42)) return false;
    if (mode == 1) {
        if (id == VolumeMute) {
            name = tr::pick(L"Mute", L"Без звука");
            if (muted) state |= STATE_SYSTEM_PRESSED;
        } else if (id == VolumeSlider || id == BrightnessSlider) {
            bool isVolume = id == VolumeSlider;
            name = isVolume ? tr::pick(L"Volume", L"Громкость") : tr::pick(L"Brightness", L"Яркость");
            value = std::to_wstring((int)lroundf((isVolume ? volume : brightness.load() / 100.f) * 100)) + L"%";
            role = ROLE_SYSTEM_SLIDER;
            actions |= a11y::SetValue;
        } else if (id == VolumeDevice) name = tr::pick(L"Sound", L"Звук");
        else if (id >= TileWifi && id < TileWifi + TileCount) {
            auto t = tileInfo(id);
            name = t.label;
            value = t.state;
            if (t.on) state |= STATE_SYSTEM_PRESSED;
            if (!t.available) state |= STATE_SYSTEM_UNAVAILABLE;
        } else if (id == TileBluetoothMore) name = L"Bluetooth";
        else if (id == OpenSettings || id == DisplaySettings) name = tr::get(tr::OpenWindowsSettings);
        else if (id == Customize) name = tr::pick(L"Customize", L"Настроить");
        else if (id == PageBack) name = tr::pick(L"Back", L"Назад");
        else if (isBtDevice(id)) {
            size_t index = (size_t)(id - BtDevice);
            if (index >= btNow.devices.size()) return false;
            name = btNow.devices[index].name;
            value = bt::stateText(btNow.devices[index], tr::russian());
        } else if (id == BtAdd) name = tr::pick(L"Add device", L"Добавить устройство");
        else if (isFocusWheel(id)) {
            name = id == FocusWheelHours ? tr::pick(L"Hours", L"Часы") : tr::pick(L"Minutes", L"Минуты");
            value = std::to_wstring(quickfocus::valueOf(id - FocusWheelHours));
            role = ROLE_SYSTEM_SLIDER;
        } else if (id == FocusStart) {
            name = tr::pick(L"Start", L"Начать");
            if (quickfocus::totalMinutes() <= 0) state |= STATE_SYSTEM_UNAVAILABLE;
        } else return false;
        return true;
    }
    if (mode == 3) {
        bool usable = id == MediaPlay ? mediaNow.canPlayPause : id == MediaPrevious ? mediaNow.canPrevious : mediaNow.canNext;
        if (id == MediaPlay) name = mediaNow.playing() ? tr::pick(L"Pause", L"Пауза") : tr::pick(L"Play", L"Играть");
        else if (id == MediaPrevious) name = tr::pick(L"Previous", L"Назад");
        else if (id == MediaNext) name = tr::pick(L"Next", L"Дальше");
        else return false;
        if (!usable) state |= STATE_SYSTEM_UNAVAILABLE;
        return true;
    }
    if (id == Prev) name = tr::pick(L"Previous", L"Назад");
    else if (id == Next) name = tr::pick(L"Next", L"Дальше");
    else if (id == MonthTitle) name = monthName(calendarMonth) + L" " + std::to_wstring(calendarYear);
    else if (id == ClearAll) {
        name = tr::pick(L"Clear all", L"Очистить");
        if (notices.empty()) state |= STATE_SYSTEM_UNAVAILABLE;
    } else if (id == DndToggle) {
        name = tr::pick(L"Do not disturb", L"Не беспокоить");
        role = ROLE_SYSTEM_CHECKBUTTON;
        if (dndOn) state |= STATE_SYSTEM_CHECKED;
    } else if (id >= NoticeBase && id < NoticeClose) {
        int index = scrollFirst + id - NoticeBase;
        if (index >= (int)notices.size()) return false;
        const auto& n = notices[index];
        name = quick::prettyApp(n.app) + L": " + n.title;
        value = n.text;
        role = n.launch.empty() ? ROLE_SYSTEM_LISTITEM : ROLE_SYSTEM_PUSHBUTTON; // a record with a program behind it opens that program
        actions = n.launch.empty() ? a11y::Focus : (a11y::Focus | a11y::Activate);
    } else if (id >= NoticeClose) name = tr::pick(L"Close", L"Закрыть");
    else return false;
    return true;
}
static void accessibilitySync() {
    if (!window) return;
    size_t count = items.size();
    accessNames.assign(count, L"");
    accessValues.assign(count, L"");
    accessItems.clear();
    wchar_t title[128]{};
    GetWindowTextW(window, title, 128);
    for (size_t i = 0; i < count; ++i) {
        LONG role = 0, state = 0;
        UINT actions = 0;
        if (!describeItem(items[i], accessNames[i], accessValues[i], role, state, actions)) continue;
        if ((int)i == selected) state |= STATE_SYSTEM_FOCUSED;
        accessItems.push_back({(LONG)i + 1, role, state, actions, items[i].box, accessNames[i].c_str(), accessValues[i].c_str(), L"", L"", L""});
    }
    a11y::View view;
    view.active = TRUE;
    view.focus = selected >= 0 && selected < (int)count ? selected + 1 : 0;
    view.role = ROLE_SYSTEM_DIALOG;
    view.name = title;
    view.items = accessItems.data();
    view.count = (UINT)accessItems.size();
    accessible.update(view);
}
static void onActivate(int id) {
    if (mode == 2 && !centerShowsContent()) return;
    if (mode == 1) activate(id);
    else activateCenter(id);
}
static void onData() {
    if (mode == 3) { // the player: the progress line moves on
        InvalidateRect(window, nullptr, FALSE);
        return;
    }
    if (mode == 1) {
        refreshVolume();
        refreshWifi();
        startRadios(0);
        readSettings();
        readPowerMode();
        if (devicesOn) { // a sleeping keyboard may have woken up: asked again soon while one is missing, else now and then
            bool sleeping = false;
            {
                std::lock_guard<std::mutex> lock(deviceMutex);
                for (auto& d : deviceList) sleeping = sleeping || d.ageSeconds > 0;
            }
            if (nowMs() - deviceReadAt > (sleeping ? 5000 : 30000)) startDeviceRead();
        }
        relayout();
    } else {
        readSettings();
        if (readNotices()) {
            scrollFirst = std::clamp(scrollFirst, 0, std::max(0, (int)notices.size() - visibleNotices));
            relayout();
        } else
            InvalidateRect(window, nullptr, FALSE); // the relative times move on
    }
}
// The pointer at `x` on the seek bar, as a fraction of the track.
static void seekFromX(int x) {
    int index = indexOfId(MediaSeek);
    if (index < 0) return;
    const RECT& box = items[index].box;
    seekFraction = std::clamp((x - box.left) / (float)std::max<LONG>(1, box.right - box.left), 0.f, 1.f);
}
// A press anywhere outside the flyout closes it, even when Windows never made it the active window (a focus lock leaves it without the
// WM_ACTIVATE that does this). The panel and the tray are left to their own click: it toggles the flyout (a second launch closes it).
static void closeOnOutsidePress() {
    if (closing || menuOpen || dragging || seekDragging || tileDragging || pressId || pendingMode.active || pendingMode.busy) return;
    if (!((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON)) & 0x8000)) return;
    POINT at;
    RECT box;
    if (!GetCursorPos(&at) || !GetWindowRect(window, &box) || PtInRect(&box, at)) return;
    wchar_t name[64]{};
    if (HWND under = GetAncestor(WindowFromPoint(at), GA_ROOT)) GetClassNameW(under, name, 64);
    if (!wcscmp(name, L"NotNow.Panel") || !wcscmp(name, L"Shell_TrayWnd")) return;
    startClose();
}
// The scale of the monitor under the flyout now (shcore's GetDpiForMonitor, loaded on first use); `dpi` when it cannot tell.
static int monitorDpi() {
    using Get = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static Get get = [] {
        HMODULE shcore = LoadLibraryExW(L"shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return shcore ? (Get)GetProcAddress(shcore, "GetDpiForMonitor") : (Get) nullptr;
    }();
    UINT x = 0, y = 0;
    if (!get || FAILED(get(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), 0, &x, &y)) || !x) return dpi;
    return (int)x;
}
// Draws the flyout for a new scale: sizes, fonts, the card's width and place.
static void adoptDpi(int next) {
    if (next <= 0 || next == dpi) return;
    dpi = next;
    style.init(configPath.c_str(), dpi);
    if (mode == 1) panelWidth = px(360);
    else panelWidth = mode == 3 ? px(400) : px(380);
    render::release(target.target);
    relayout();
    heightShown = (float)contentHeight;
    place();
    applyGeometry();
}
