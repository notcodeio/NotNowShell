#pragma once
// Part of quick.cpp: workers and system calls: Wi-Fi, volume, brightness, monitors, night light, display modes, radios
static std::wstring powerModeName(int index) {
    static const wchar_t* en[] = {L"Power saver", L"Balanced", L"Better performance", L"Best performance"};
    static const wchar_t* ru[] = {L"Экономия", L"Баланс", L"Производительность", L"Максимум"};
    return index >= 0 && index < 4 ? tr::pick(en[index], ru[index]) : L"";
}
namespace wlan {
struct Api {
    HMODULE dll = nullptr;
    decltype(&WlanOpenHandle) open = nullptr;
    decltype(&WlanCloseHandle) close = nullptr;
    decltype(&WlanEnumInterfaces) interfaces = nullptr;
    decltype(&WlanQueryInterface) query = nullptr;
    decltype(&WlanSetInterface) set = nullptr;
    decltype(&WlanFreeMemory) free = nullptr;
    bool ready() const { return open && close && interfaces && query && set && free; }
};
inline Api& api() {
    static Api value = [] {
        Api a;
        a.dll = LoadLibraryExW(L"wlanapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!a.dll) return a;
        auto get = [&](auto& slot, const char* name) { slot = (std::remove_reference_t<decltype(slot)>)GetProcAddress(a.dll, name); };
        get(a.open, "WlanOpenHandle");
        get(a.close, "WlanCloseHandle");
        get(a.interfaces, "WlanEnumInterfaces");
        get(a.query, "WlanQueryInterface");
        get(a.set, "WlanSetInterface");
        get(a.free, "WlanFreeMemory");
        return a;
    }();
    return value;
}
static HANDLE handle = nullptr; // the Wi-Fi worker's
static GUID interfaceGuid{};
} // namespace wlan
// ---- Wi-Fi: worker thread ---------------------------------------------------------------------------------------------------
// Native Wifi talks to the WLAN service over RPC (on a laptop that may take tens of ms, longer while it scans), so the
// window never calls it: one worker does every call (read at start, again on each data tick, the switch) and the window
// reads the result under lockData. Until the first answer the tile shows "…" like Bluetooth.
static bool wifiLoaded = false;
static HANDLE wifiSignal = nullptr;
static std::atomic<bool> wifiToggle{false};
static void readWifiState(bool& present, bool& on) {
    present = on = false;
    auto& a = wlan::api();
    if (!a.ready()) return;
    if (!wlan::handle) {
        DWORD negotiated = 0;
        if (a.open(2, nullptr, &negotiated, &wlan::handle) != ERROR_SUCCESS) return;
    }
    WLAN_INTERFACE_INFO_LIST* list = nullptr;
    if (a.interfaces(wlan::handle, nullptr, &list) != ERROR_SUCCESS || !list) return;
    if (list->dwNumberOfItems) {
        present = true;
        wlan::interfaceGuid = list->InterfaceInfo[0].InterfaceGuid;
    }
    a.free(list);
    if (!present) return;
    DWORD size = 0;
    WLAN_RADIO_STATE* radio = nullptr;
    if (a.query(wlan::handle, &wlan::interfaceGuid, wlan_intf_opcode_radio_state, nullptr, &size, (void**)&radio, nullptr) == ERROR_SUCCESS && radio) {
        for (DWORD i = 0; i < radio->dwNumberOfPhys && i < WLAN_MAX_PHY_INDEX; ++i)
            on |= radio->PhyRadioState[i].dot11SoftwareRadioState == dot11_radio_state_on &&
                  radio->PhyRadioState[i].dot11HardwareRadioState == dot11_radio_state_on;
        a.free(radio);
    } else
        on = true;
}
// False when the switch cannot be done here (no adapter, no service, refused): the window opens the Wi-Fi settings then.
static bool switchWifi(bool present, bool on) {
    auto& a = wlan::api();
    if (!present || !wlan::handle || !a.ready()) return false;
    {   // a hardware switch that is off cannot be undone here: refuse, so the window opens the Wi-Fi settings
        DWORD size = 0;
        WLAN_RADIO_STATE* radio = nullptr;
        bool hardwareOff = false;
        if (a.query(wlan::handle, &wlan::interfaceGuid, wlan_intf_opcode_radio_state, nullptr, &size, (void**)&radio, nullptr) == ERROR_SUCCESS && radio) {
            for (DWORD i = 0; i < radio->dwNumberOfPhys && i < WLAN_MAX_PHY_INDEX; ++i)
                hardwareOff |= radio->PhyRadioState[i].dot11HardwareRadioState == dot11_radio_state_off;
            a.free(radio);
        }
        if (hardwareOff) return false;
    }
    WLAN_PHY_RADIO_STATE state{};
    state.dwPhyIndex = 0;
    state.dot11SoftwareRadioState = on ? dot11_radio_state_off : dot11_radio_state_on;
    return a.set(wlan::handle, &wlan::interfaceGuid, wlan_intf_opcode_radio_state, sizeof(state), &state, nullptr) == ERROR_SUCCESS;
}
static void wifiWorker(HWND notify) {
    for (;;) {
        if (quickStopping) break;
        bool present = false, on = false, refused = false;
        if (wifiToggle.exchange(false)) {
            {
                std::lock_guard<std::mutex> lock(lockData);
                present = wifiPresent;
                on = wifiOn;
            }
            refused = !switchWifi(present, on);
        }
        readWifiState(present, on);
        {
            std::lock_guard<std::mutex> lock(lockData);
            wifiPresent = present;
            wifiOn = on;
            wifiLoaded = true;
        }
        if (quickStopping) break;
        if (IsWindow(notify)) PostMessageW(notify, refused ? WifiSettings : WifiReady, 0, 0);
        WaitForSingleObject(wifiSignal, INFINITE);
    }
}
static void startWifi() {
    wifiSignal = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (wifiSignal) std::thread(wifiWorker, window).detach();
}
static void refreshWifi() {
    if (wifiSignal) SetEvent(wifiSignal);
}
static void toggleWifi() {
    if (!wifiSignal) {
        launchNow(window, L"ms-settings:network-wifi");
        return;
    }
    wifiToggle = true; // a press before the first answer waits for it: the worker reads, then switches on its next round
    refreshWifi();
}
static void readPowerMode() {
    powerMode = -1;
    static auto get = (DWORD(WINAPI*)(GUID*))[] {
        auto dll = LoadLibraryExW(L"powrprof.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return dll ? GetProcAddress(dll, "PowerGetActualOverlayScheme") : nullptr;
    }();
    if (!get) return;
    GUID now{};
    if (get(&now) != ERROR_SUCCESS) return;
    for (int i = 0; i < 4; ++i)
        if (IsEqualGUID(now, overlays[i])) powerMode = i;
}
static void cyclePowerMode() {
    static auto set = (DWORD(WINAPI*)(GUID))[] {
        auto dll = LoadLibraryExW(L"powrprof.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return dll ? GetProcAddress(dll, "PowerSetActiveOverlayScheme") : nullptr;
    }();
    if (!set || powerMode < 0) {
        launchNow(window, L"ms-settings:powersleep");
        return;
    }
    int next = (powerMode + 1) % 4;
    // Some PCs hide an overlay (no battery: no "power saver"): try the next ones until Windows accepts.
    for (int attempt = 0; attempt < 4; ++attempt, next = (next + 1) % 4)
        if (set(overlays[next]) == ERROR_SUCCESS) break;
    readPowerMode();
}
// ---- Volume: worker thread ----------------------------------------------------------------------------------------------------
// Every Core Audio call is a round trip to the audio service (the first read with its enumerator ~4.7 ms, measured before the
// window showed; every set while dragging the slider too), so the endpoint lives on a worker that applies the latest wanted
// level/mute and reads back. The window keeps its own `volume`/`muted` (moved at once by the slider and the wheel) and takes
// a reading only when no newer request was made after it, so a reading in flight never pulls the slider back.
static float volumeRead = 0;
static BOOL mutedRead = FALSE;
static bool volumeLoaded = false; // the first reading arrived (until then the slider is drawn disabled)
static HANDLE volumeSignal = nullptr;
static std::atomic<float> volumeWanted{-1.f};
static std::atomic<int> muteWanted{-1};
static std::atomic<bool> volumeReconnect{false};
static std::atomic<unsigned> volumeRequests{0}; // grows with each set request of the window
static void volumeWorker(HWND notify) {
    HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    audio::Endpoint endpoint; // only this thread touches it (no destructor racing the worker at exit)
    for (;;) {
        if (quickStopping) break;
        unsigned applied = volumeRequests.load(); // taken first: a request after this one makes the reading stale
        if (volumeReconnect.exchange(false)) endpoint.close();
        float level = volumeWanted.exchange(-1.f);
        if (level >= 0) endpoint.setLevel(level);
        int mute = muteWanted.exchange(-1);
        if (mute >= 0) endpoint.setMute(mute);
        float now = 0;
        BOOL silent = FALSE;
        bool ok = endpoint.read(now, silent);
        {
            std::lock_guard<std::mutex> lock(lockData);
            if (ok) {
                volumeRead = now;
                mutedRead = silent;
            }
            volumeOk = volumeOk || ok;
        }
        if (quickStopping) break;
        if (IsWindow(notify)) PostMessageW(notify, VolumeReady, applied, 0);
        WaitForSingleObject(volumeSignal, INFINITE);
    }
    endpoint.close();
    if (SUCCEEDED(com)) CoUninitialize();
}
static void startVolume() {
    volumeSignal = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (volumeSignal) std::thread(volumeWorker, window).detach();
}
static void refreshVolume(bool reconnect = false) {
    if (reconnect) volumeReconnect = true;
    if (volumeSignal) SetEvent(volumeSignal);
}
static void requestVolume(float level, int mute = -1) {
    if (level >= 0) volumeWanted = level;
    if (mute >= 0) muteWanted = mute;
    ++volumeRequests;
    refreshVolume();
}
// VolumeReady: the worker's reading, taken after request number `applied`.
static void takeVolume(unsigned applied) {
    if (dragging == VolumeSlider || applied != volumeRequests.load()) return; // the window already shows something newer
    std::lock_guard<std::mutex> lock(lockData);
    if (!volumeOk) return;
    volume = volumeRead;
    muted = mutedRead;
    volumeLoaded = true;
}
static void readShown() {
    auto read = [](const wchar_t* key, const wchar_t* const* names, int count) {
        wchar_t text[256]{};
        const wchar_t* missing = L"\x1";
        GetPrivateProfileStringW(L"quick", key, missing, text, 256, configPath.c_str());
        bool present = wcscmp(text, missing) != 0;
        return quick::shown::mask(present ? text : L"", present, names, count);
    };
    shownSliders = read(L"sliders", sliderNames, 2);
    devicesOn = GetPrivateProfileIntW(L"quick", L"devices", 1, configPath.c_str()) != 0;
    {
        wchar_t text[256]{};
        const wchar_t* missing = L"\x1";
        GetPrivateProfileStringW(L"quick", L"tiles", missing, text, 256, configPath.c_str());
        bool present = wcscmp(text, missing) != 0;
        if (!tileDragging) { // a drag in progress owns the order
            tileOrder.clear();
            for (int i : quick::shown::order(present ? text : L"", present, tileNames, TileCount))
                if (TileWifi + i != TileNight) tileOrder.push_back(TileWifi + i); // night light lives on the Display page (owner, 12.11.2026)
            // Tiles that came after people had saved their own list (Display, Theme): each is added to that list once, then it is
            // an ordinary tile (hidden from the "..." list it stays hidden).
            for (auto [id, marker] : {std::pair<int, const wchar_t*>{TileDisplay, L"displayTileAdded"}, {TileTheme, L"themeTileAdded"}, {TilePhone, L"phoneTileAdded"}}) {
                if (!present || tileShown(id) || GetPrivateProfileIntW(L"quick", marker, 0, configPath.c_str())) continue;
                tileOrder.push_back(id);
                std::vector<int> indices;
                for (int one : tileOrder) indices.push_back(one - TileWifi);
                ConfigTransaction tx(configPath.c_str());
                if (tx.begin() && tx.write(L"quick", L"tiles", quick::shown::joinOrder(indices, tileNames, TileCount)) && tx.write(L"quick", marker, L"1"))
                    tx.commit();
            }
        }
    }
}
static void readSettings() {
    readShown();
    nightOn = GetPrivateProfileIntW(L"quick", L"nightLight", 0, configPath.c_str()) != 0;
    if (GetPrivateProfileIntW(L"night", L"started", 0, configPath.c_str())) wholeDesktopNight = nightOn; // known before the worker warms anything
    nightTemp = number(configPath.c_str(), L"quick", L"nightTemperature", 3400, 2000, 6000);
    colorFilter = quick::filterOf(ini(configPath.c_str(), L"quick", L"colorFilter", L"none"));
    {
        std::vector<wchar_t> section(16384);
        GetPrivateProfileSectionW(L"night", section.data(), (DWORD)section.size(), configPath.c_str());
        bool any = false;
        for (const wchar_t* line = section.data(); *line; line += wcslen(line) + 1) {
            const wchar_t* equals = wcschr(line, L'=');
            if (equals && wcsncmp(equals + 1, L"1,", 2) == 0) any = true; // "key=1,3400"; the .orig values start with a gain
        }
        nightAny = any || nightOn;
    }
    if (nowMs() - themeSwitchedAt > 3000) windowsLight = skin::appsUseLight(); // a switch on its way owns the shown value
    dndOn = GetPrivateProfileIntW(L"notifications", L"dnd", 0, configPath.c_str()) != 0;
    SYSTEM_POWER_STATUS power{};
    batteryPercent = GetSystemPowerStatus(&power) && !(power.BatteryFlag & 128) && power.BatteryLifePercent <= 100 ? power.BatteryLifePercent : -1;
}
// ---- Brightness: DDC/CI on the monitor under the panel, or the laptop panel driver ------------------------------------------
#ifndef IOCTL_VIDEO_QUERY_DISPLAY_BRIGHTNESS
#define IOCTL_VIDEO_QUERY_DISPLAY_BRIGHTNESS CTL_CODE(FILE_DEVICE_VIDEO, 0x125, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_VIDEO_SET_DISPLAY_BRIGHTNESS CTL_CODE(FILE_DEVICE_VIDEO, 0x127, METHOD_BUFFERED, FILE_ANY_ACCESS)
#endif
struct DisplayBrightness {
    UCHAR policy, ac, dc;
};
static int readLaptopBrightness() {
    HANDLE lcd = CreateFileW(L"\\\\.\\LCD", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (lcd == INVALID_HANDLE_VALUE) return -1;
    DisplayBrightness value{};
    DWORD bytes = 0;
    bool ok = DeviceIoControl(lcd, IOCTL_VIDEO_QUERY_DISPLAY_BRIGHTNESS, nullptr, 0, &value, sizeof(value), &bytes, nullptr) != 0;
    CloseHandle(lcd);
    SYSTEM_POWER_STATUS power{};
    GetSystemPowerStatus(&power);
    return ok ? (power.ACLineStatus == 0 ? value.dc : value.ac) : -1;
}
static bool writeLaptopBrightness(int percent) {
    HANDLE lcd = CreateFileW(L"\\\\.\\LCD", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (lcd == INVALID_HANDLE_VALUE) return false;
    SYSTEM_POWER_STATUS power{};
    GetSystemPowerStatus(&power);
    // Only the current power source is written (1: AC, 2: battery), like Windows' own slider; 3 would change both.
    DisplayBrightness value{(UCHAR)(power.ACLineStatus == 0 ? 2 : power.ACLineStatus == 1 ? 1 : 3), (UCHAR)percent, (UCHAR)percent};
    DWORD bytes = 0;
    bool ok = DeviceIoControl(lcd, IOCTL_VIDEO_SET_DISPLAY_BRIGHTNESS, &value, sizeof(value), nullptr, 0, &bytes, nullptr) != 0;
    CloseHandle(lcd);
    return ok;
}
// The monitor the flyout opened on (the panel's own monitor): with two screens the slider used to change the primary one,
// whichever panel it was opened from (11.11.2026 tester report).
static HMONITOR brightnessMonitor = nullptr;
struct Physical {
    std::vector<PHYSICAL_MONITOR> monitors;
    ~Physical() {
        if (!monitors.empty()) DestroyPhysicalMonitors((DWORD)monitors.size(), monitors.data());
    }
    bool open() {
        HMONITOR m = brightnessMonitor ? brightnessMonitor : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
        DWORD count = 0;
        if (!GetNumberOfPhysicalMonitorsFromHMONITOR(m, &count) || !count) return false;
        monitors.resize(count);
        if (!GetPhysicalMonitorsFromHMONITOR(m, count, monitors.data())) {
            monitors.clear();
            return false;
        }
        return true;
    }
};
static int readDdcBrightness() {
    Physical physical;
    if (!physical.open()) return -1;
    DWORD low = 0, current = 0, high = 0;
    if (!GetMonitorBrightness(physical.monitors[0].hPhysicalMonitor, &low, &current, &high) || high <= low) return -1;
    return (int)((current - low) * 100 / (high - low));
}
static bool writeDdcBrightness(int percent) {
    Physical physical;
    if (!physical.open()) return false;
    DWORD low = 0, current = 0, high = 0;
    if (!GetMonitorBrightness(physical.monitors[0].hPhysicalMonitor, &low, &current, &high) || high <= low) return false;
    return SetMonitorBrightness(physical.monitors[0].hPhysicalMonitor, low + (DWORD)percent * (high - low) / 100) != 0;
}
static HANDLE brightnessSignal = nullptr;
// One thread reads the brightness and applies the latest wanted value (DDC/CI answers in 50-300 ms: never on the UI thread). A monitor
// that did not answer (just woke up, busy) is asked again: three tries at the start, then every few seconds while the window is open;
// an answered one is re-read every few seconds too, so the brightness keys move the slider.
static void brightnessWorker(HWND notify) {
    bool laptop = false;
    auto read = [&] {
        int v = readLaptopBrightness();
        laptop = v >= 0;
        return laptop ? v : readDdcBrightness();
    };
    int value = -1;
    for (int tries = 0; tries < 3 && value < 0 && !quickStopping; ++tries) {
        if (tries) Sleep(400);
        value = read();
    }
    brightness = value;
    brightnessLoaded = true;
    if (!quickStopping && IsWindow(notify)) PostMessageW(notify, BrightnessReady, 0, 0);
    ULONGLONG touched = 0;
    for (;;) {
        if (quickStopping) break;
        DWORD woke = WaitForSingleObject(brightnessSignal, 2500);
        if (quickStopping) break;
        if (woke == WAIT_TIMEOUT) {
            if (value >= 0 && (brightnessWanted.load() >= 0 || GetTickCount64() - touched < 3000)) continue; // being dragged: do not fight it
            int now = read();
            if (now != value || brightness.load() != now) {
                value = now;
                if (now >= 0 || brightness.load() >= 0) brightness = now;
                if (!quickStopping && IsWindow(notify)) PostMessageW(notify, BrightnessReady, 0, 0);
            }
            continue;
        }
        int wanted = brightnessWanted.exchange(-1);
        if (wanted < 0 || value < 0) continue;
        touched = GetTickCount64();
        if (laptop) writeLaptopBrightness(wanted);
        else writeDdcBrightness(wanted);
    }
}
static void setBrightness(int percent) {
    percent = std::clamp(percent, 0, 100);
    brightness = percent;
    brightnessWanted = percent;
    if (brightnessSignal) SetEvent(brightnessSignal);
}
// ---- Monitors of the Display page: one card per screen, each with its own brightness ----------------------------------------
// A laptop panel answers through WMI (root\wmi WmiMonitorBrightness / WmiSetBrightness, the way Windows' own slider works),
// with the \\.\LCD driver call as a fallback; an external monitor through DDC/CI. Every call can take 50-300 ms (DDC/CI) or
// a WMI round trip, so one worker thread lists the screens, reads them and applies the latest wanted value of each; the window
// only reads `screens` under `screenMutex`.
constexpr int MaxScreens = 6;
constexpr int BrightnessReading = -2, BrightnessNone = -1; // Screen::brightness before the first answer / no way to change it
struct Screen {
    std::wstring device, name; // "\\.\DISPLAY1", "DELL U2723QE"
    HMONITOR monitor = nullptr;
    int number = 0, brightness = BrightnessReading, wanted = -1;
    bool primary = false, internal = false;
    // Resolution and orientation: the size in the monitor's own (unturned) orientation, the turn 0..3 (DMDO_*), the sizes it offers.
    quick::screens::Size size;
    int orientation = 0, hz = 0;
    std::vector<quick::screens::Size> sizes;
    std::vector<quick::screens::Mode> modes; // every size with its refresh rates
    // Scale: the source in the display configuration, and its steps relative to the recommended scale (scaleKnown = Windows answered).
    LUID adapter{};
    UINT32 source = 0;
    bool scaleKnown = false;
    int scaleMin = 0, scaleNow = 0, scaleMax = 0;
    // HDR of the monitor (the target in the display configuration) and, while it is on, the SDR content brightness 0..100.
    LUID targetAdapter{};
    UINT32 target = 0;
    bool hdrSupported = false, hdrOn = false;
    int sdr = -1, sdrWanted = -1;
    // Night light of this monitor ([night] <key>=on,kelvin). `canWarm`: the monitor takes colour gains over DDC/CI and is warmed
    // by itself; otherwise its light is the whole-desktop Magnification effect. `gains`: what it has now (read when listed).
    std::wstring key;
    quick::screens::NightSetting night;
    bool probed = false, canWarm = false, nightDirty = false;
    quick::screens::Gains gains;
};
// Windows' own Settings read and set the scale through two display configuration requests it does not document
// (types -3 and -4: minimum/current/maximum steps relative to the recommended scale, and the new step). Tools such as
// SetDpi use the same requests; when a Windows update breaks them the answer is an error and the row opens Settings instead.
struct ScaleGet {
    DISPLAYCONFIG_DEVICE_INFO_HEADER header;
    INT32 minimum, current, maximum;
};
struct ScaleSet {
    DISPLAYCONFIG_DEVICE_INFO_HEADER header;
    INT32 step;
};
static bool readScale(LUID adapter, UINT32 source, int& minimum, int& current, int& maximum) {
    ScaleGet get{};
    get.header.type = (DISPLAYCONFIG_DEVICE_INFO_TYPE)-3;
    get.header.size = sizeof(get);
    get.header.adapterId = adapter;
    get.header.id = source;
    if (DisplayConfigGetDeviceInfo(&get.header) != ERROR_SUCCESS) return false;
    minimum = get.minimum;
    current = get.current;
    maximum = get.maximum;
    return quick::screens::scalePercent(minimum, current) > 0;
}
// HDR through the documented display configuration requests: Windows 11 24H2 and later answer the HDR pair (15 read, 16 set:
// HDR alone, wide colour apart); older systems only the "advanced colour" pair (9 / 10), which is HDR there. Our own structs:
// the header's versions of the new pair hide behind NTDDI macros. Both pairs name the monitor (target), not the source.
struct ColorInfoNew {
    DISPLAYCONFIG_DEVICE_INFO_HEADER header;
    UINT32 flags, encoding, bits, activeMode; // flags: bit 4 HDR supported, bit 5 HDR switched on by the user
};
struct ColorInfoOld {
    DISPLAYCONFIG_DEVICE_INFO_HEADER header;
    UINT32 flags, encoding, bits; // flags: bit 0 supported, bit 1 on, bit 3 forced off (by policy or the driver)
};
struct ColorSet {
    DISPLAYCONFIG_DEVICE_INFO_HEADER header;
    UINT32 on;
};
template <typename T>
static T colorRequest(int type, LUID adapter, UINT32 target) {
    T request{};
    request.header.type = (DISPLAYCONFIG_DEVICE_INFO_TYPE)type;
    request.header.size = sizeof(request);
    request.header.adapterId = adapter;
    request.header.id = target;
    return request;
}
static void readHdr(LUID adapter, UINT32 target, bool& supported, bool& on) {
    supported = on = false;
    auto fresh = colorRequest<ColorInfoNew>(15, adapter, target);
    if (DisplayConfigGetDeviceInfo(&fresh.header) == ERROR_SUCCESS) {
        supported = (fresh.flags >> 4) & 1;
        on = supported && ((fresh.flags >> 5) & 1);
        return;
    }
    auto old = colorRequest<ColorInfoOld>(9, adapter, target);
    if (DisplayConfigGetDeviceInfo(&old.header) != ERROR_SUCCESS) return;
    supported = (old.flags & 1) && !(old.flags & 8);
    on = supported && (old.flags & 2);
}
static bool writeHdr(LUID adapter, UINT32 target, bool on) {
    auto fresh = colorRequest<ColorSet>(16, adapter, target);
    fresh.on = on ? 1 : 0;
    if (DisplayConfigSetDeviceInfo(&fresh.header) == ERROR_SUCCESS) return true;
    auto old = colorRequest<ColorSet>(10, adapter, target);
    old.on = on ? 1 : 0;
    return DisplayConfigSetDeviceInfo(&old.header) == ERROR_SUCCESS;
}
// "SDR content brightness": read through the documented request 11; Windows' Settings set it through a request it does not
// document (-18: the level plus a "final value" flag), as tools like HDRTray do. -1 when there is none (HDR off, refused).
struct SdrSet {
    DISPLAYCONFIG_DEVICE_INFO_HEADER header;
    UINT32 level;
    BYTE final;
};
static int readSdr(LUID adapter, UINT32 target) {
    auto get = colorRequest<DISPLAYCONFIG_SDR_WHITE_LEVEL>(11, adapter, target);
    if (DisplayConfigGetDeviceInfo(&get.header) != ERROR_SUCCESS || !get.SDRWhiteLevel) return -1;
    return quick::screens::sdrPercentOf(get.SDRWhiteLevel);
}
static bool writeSdr(LUID adapter, UINT32 target, int percent) {
    auto set = colorRequest<SdrSet>(-18, adapter, target);
    set.level = (UINT32)quick::screens::sdrLevelOf(percent);
    set.final = 1;
    return DisplayConfigSetDeviceInfo(&set.header) == ERROR_SUCCESS;
}
static bool writeScale(LUID adapter, UINT32 source, int step) {
    ScaleSet set{};
    set.header.type = (DISPLAYCONFIG_DEVICE_INFO_TYPE)-4;
    set.header.size = sizeof(set);
    set.header.adapterId = adapter;
    set.header.id = source;
    set.step = step;
    return DisplayConfigSetDeviceInfo(&set.header) == ERROR_SUCCESS;
}
static auto& screens = *new std::vector<Screen>();
static auto& screenMutex = *new std::mutex();
static bool screensListed = false;
static HANDLE screenSignal = nullptr;
static std::atomic<bool> screenRelist{false};
static std::atomic<bool> screenSettle{false}; // a mode switch just happened: monitors answer DDC/CI only after they have resynced
constexpr UINT ScreensReady = WM_APP + 11;
namespace wmi {
// Clang here ignores __declspec(uuid): the ids are given by hand.
static const CLSID LocatorClass = {0x4590f811, 0x1d3a, 0x11d0, {0x89, 0x1f, 0x00, 0xaa, 0x00, 0x4b, 0x2e, 0x24}};
static const IID LocatorId = {0xdc12a687, 0x737f, 0x11cf, {0x88, 0x4d, 0x00, 0xaa, 0x00, 0x4b, 0x2e, 0x24}};
struct Bstr {
    BSTR text;
    explicit Bstr(const wchar_t* value) : text(SysAllocString(value)) {}
    ~Bstr() { SysFreeString(text); }
    operator BSTR() const { return text; }
};
// root\wmi on the worker thread (MTA); null when WMI is not there.
struct Session {
    IWbemServices* services = nullptr;
    bool tried = false;
    ~Session() {
        if (services) services->Release();
    }
    IWbemServices* get() {
        if (tried) return services;
        tried = true;
        IWbemLocator* locator = nullptr;
        if (FAILED(CoCreateInstance(LocatorClass, nullptr, CLSCTX_INPROC_SERVER, LocatorId, (void**)&locator)) || !locator) return nullptr;
        Bstr space(L"ROOT\\WMI");
        if (FAILED(locator->ConnectServer(space, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &services))) services = nullptr;
        locator->Release();
        if (services)
            CoSetProxyBlanket(services, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
        return services;
    }
};
struct Panel {
    std::wstring instance, path; // InstanceName, and the __PATH of its WmiMonitorBrightnessMethods object
    int brightness = -1;
};
static std::wstring textOf(IWbemClassObject* object, const wchar_t* name) {
    VARIANT value;
    VariantInit(&value);
    std::wstring out;
    if (SUCCEEDED(object->Get(name, 0, &value, nullptr, nullptr)) && value.vt == VT_BSTR && value.bstrVal) out = value.bstrVal;
    VariantClear(&value);
    return out;
}
// Every panel that WMI can dim (on a desktop PC usually none).
static std::vector<Panel> panels(IWbemServices* services) {
    std::vector<Panel> out;
    if (!services) return out;
    auto each = [&](const wchar_t* query, auto&& take) {
        IEnumWbemClassObject* list = nullptr;
        Bstr language(L"WQL"), text(query);
        if (FAILED(services->ExecQuery(language, text, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &list)) || !list) return;
        CoSetProxyBlanket(list, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
        for (;;) {
            IWbemClassObject* object = nullptr;
            ULONG got = 0;
            if (list->Next(3000, 1, &object, &got) != WBEM_S_NO_ERROR || !got || !object) break;
            take(object);
            object->Release();
        }
        list->Release();
    };
    each(L"SELECT InstanceName, CurrentBrightness FROM WmiMonitorBrightness WHERE Active=TRUE", [&](IWbemClassObject* object) {
        Panel panel;
        panel.instance = textOf(object, L"InstanceName");
        VARIANT value;
        VariantInit(&value);
        if (SUCCEEDED(object->Get(L"CurrentBrightness", 0, &value, nullptr, nullptr)) && (value.vt == VT_UI1 || value.vt == VT_I4))
            panel.brightness = value.vt == VT_UI1 ? value.bVal : (int)value.lVal;
        VariantClear(&value);
        if (!panel.instance.empty()) out.push_back(panel);
    });
    each(L"SELECT InstanceName FROM WmiMonitorBrightnessMethods WHERE Active=TRUE", [&](IWbemClassObject* object) {
        auto instance = textOf(object, L"InstanceName");
        for (auto& panel : out)
            if (panel.instance == instance) panel.path = textOf(object, L"__PATH");
    });
    return out;
}
static bool setBrightness(IWbemServices* services, const Panel& panel, int percent) {
    if (!services || panel.path.empty()) return false;
    IWbemClassObject *type = nullptr, *signature = nullptr, *arguments = nullptr;
    Bstr typeName(L"WmiMonitorBrightnessMethods"), method(L"WmiSetBrightness"), path(panel.path.c_str());
    bool ok = false;
    if (SUCCEEDED(services->GetObject(typeName, 0, nullptr, &type, nullptr)) && type && SUCCEEDED(type->GetMethod(L"WmiSetBrightness", 0, &signature, nullptr)) &&
        signature && SUCCEEDED(signature->SpawnInstance(0, &arguments)) && arguments) {
        VARIANT timeout, level;
        VariantInit(&timeout);
        VariantInit(&level);
        timeout.vt = VT_I4;
        timeout.lVal = 1;
        level.vt = VT_UI1;
        level.bVal = (BYTE)std::clamp(percent, 0, 100);
        ok = SUCCEEDED(arguments->Put(L"Timeout", 0, &timeout, 0)) && SUCCEEDED(arguments->Put(L"Brightness", 0, &level, 0)) &&
             SUCCEEDED(services->ExecMethod(path, method, 0, nullptr, arguments, nullptr, nullptr));
    }
    if (arguments) arguments->Release();
    if (signature) signature->Release();
    if (type) type->Release();
    return ok;
}
} // namespace wmi
// How the worker reaches one screen's brightness.
struct ScreenLink {
    enum Way { None, Wmi, Lcd, Ddc } way = None;
    wmi::Panel panel;
    unsigned long low = 0, high = 0; // DDC/CI range
};
// The active screens: GDI name, monitor handle, primary flag (EnumDisplayMonitors), the monitor's own name, whether it is a
// built-in panel and its device path (QueryDisplayConfig).
struct Listed {
    Screen screen;
    std::wstring path;
};
static std::vector<Listed> listScreens() {
    std::vector<Listed> out;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, LPRECT, LPARAM data) -> BOOL {
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        if (!GetMonitorInfoW(m, &info)) return TRUE;
        Listed listed;
        listed.screen.device = info.szDevice;
        listed.screen.monitor = m;
        listed.screen.primary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;
        listed.screen.number = quick::screens::number(info.szDevice);
        ((std::vector<Listed>*)data)->push_back(listed);
        return TRUE;
    }, (LPARAM)&out);
    UINT32 pathCount = 0, modeCount = 0;
    std::vector<DISPLAYCONFIG_PATH_INFO> paths;
    std::vector<DISPLAYCONFIG_MODE_INFO> modes;
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS) break;
        paths.resize(pathCount);
        modes.resize(modeCount);
        LONG result = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr);
        if (result == ERROR_INSUFFICIENT_BUFFER) continue;
        if (result != ERROR_SUCCESS) pathCount = 0;
        paths.resize(pathCount);
        break;
    }
    for (auto& p : paths) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
        source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        source.header.size = sizeof(source);
        source.header.adapterId = p.sourceInfo.adapterId;
        source.header.id = p.sourceInfo.id;
        DISPLAYCONFIG_TARGET_DEVICE_NAME target{};
        target.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        target.header.size = sizeof(target);
        target.header.adapterId = p.targetInfo.adapterId;
        target.header.id = p.targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS || DisplayConfigGetDeviceInfo(&target.header) != ERROR_SUCCESS) continue;
        for (auto& listed : out) {
            if (_wcsicmp(listed.screen.device.c_str(), source.viewGdiDeviceName) || !listed.path.empty()) continue; // a duplicated screen keeps its first monitor
            auto tech = target.outputTechnology;
            listed.screen.internal = tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL || tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED ||
                                     tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED || tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_LVDS;
            listed.screen.name = target.monitorFriendlyDeviceName;
            listed.path = target.monitorDevicePath;
            listed.screen.key = quick::screens::nightKey(listed.path);
            listed.screen.adapter = p.sourceInfo.adapterId;
            listed.screen.source = p.sourceInfo.id;
            listed.screen.scaleKnown = readScale(p.sourceInfo.adapterId, p.sourceInfo.id, listed.screen.scaleMin, listed.screen.scaleNow, listed.screen.scaleMax);
            listed.screen.targetAdapter = p.targetInfo.adapterId;
            listed.screen.target = p.targetInfo.id;
            readHdr(p.targetInfo.adapterId, p.targetInfo.id, listed.screen.hdrSupported, listed.screen.hdrOn);
            if (listed.screen.hdrOn) listed.screen.sdr = readSdr(p.targetInfo.adapterId, p.targetInfo.id);
        }
    }
    for (auto& listed : out) { // resolution and orientation now, and every size the monitor offers
        DEVMODEW mode{};
        mode.dmSize = sizeof(mode);
        if (EnumDisplaySettingsExW(listed.screen.device.c_str(), ENUM_CURRENT_SETTINGS, &mode, 0)) {
            listed.screen.orientation = (mode.dmFields & DM_DISPLAYORIENTATION) ? (int)mode.dmDisplayOrientation & 3 : 0;
            listed.screen.size = quick::screens::rotatedSize({(int)mode.dmPelsWidth, (int)mode.dmPelsHeight}, listed.screen.orientation, 0);
            listed.screen.hz = (int)mode.dmDisplayFrequency;
        }
        std::vector<quick::screens::Size> modes;
        for (DWORD i = 0; i < 4096; ++i) {
            DEVMODEW each{};
            each.dmSize = sizeof(each);
            if (!EnumDisplaySettingsExW(listed.screen.device.c_str(), i, &each, 0)) break;
            int turn = (each.dmFields & DM_DISPLAYORIENTATION) ? (int)each.dmDisplayOrientation & 3 : 0;
            modes.push_back(quick::screens::rotatedSize({(int)each.dmPelsWidth, (int)each.dmPelsHeight}, turn, 0));
            listed.screen.modes.push_back({modes.back(), (int)each.dmDisplayFrequency});
        }
        listed.screen.sizes = quick::screens::uniqueSizes(modes);
    }
    for (auto& listed : out)
        if (listed.screen.name.empty()) {
            DISPLAY_DEVICEW device{};
            device.cb = sizeof(device);
            if (!listed.screen.internal && EnumDisplayDevicesW(listed.screen.device.c_str(), 0, &device, 0)) listed.screen.name = device.DeviceString;
            if (listed.screen.name.empty() || listed.screen.internal)
                listed.screen.name = listed.screen.internal ? tr::pick(L"Built-in display", L"Встроенный экран") : tr::pick(L"Display", L"Экран");
        }
    std::sort(out.begin(), out.end(), [](const Listed& a, const Listed& b) { return a.screen.number < b.screen.number; });
    if (out.size() > (size_t)MaxScreens) out.resize(MaxScreens);
    return out;
}
static bool openPhysical(HMONITOR m, std::vector<PHYSICAL_MONITOR>& list) {
    DWORD count = 0;
    if (!GetNumberOfPhysicalMonitorsFromHMONITOR(m, &count) || !count) return false;
    list.resize(count);
    if (!GetPhysicalMonitorsFromHMONITOR(m, count, list.data())) {
        list.clear();
        return false;
    }
    return true;
}
static void closePhysical(std::vector<PHYSICAL_MONITOR>& list) {
    if (!list.empty()) DestroyPhysicalMonitors((DWORD)list.size(), list.data());
    list.clear();
}
// Finds the way to the screen's brightness and reads it: -1 when there is none.
static int connectScreen(const Listed& listed, const std::vector<wmi::Panel>& panels, int internalCount, ScreenLink& link) {
    link = ScreenLink{};
    for (auto& panel : panels) // a panel WMI knows by this monitor's device path
        if (quick::screens::sameMonitor(panel.instance, listed.path) && panel.brightness >= 0 && !panel.path.empty()) {
            link.way = ScreenLink::Wmi;
            link.panel = panel;
            return panel.brightness;
        }
    if (listed.screen.internal) {
        if (panels.size() == 1 && internalCount == 1 && panels[0].brightness >= 0 && !panels[0].path.empty()) { // the one panel of a laptop
            link.way = ScreenLink::Wmi;
            link.panel = panels[0];
            return panels[0].brightness;
        }
        int value = readLaptopBrightness();
        if (value >= 0 && internalCount == 1) {
            link.way = ScreenLink::Lcd;
            return value;
        }
        return -1;
    }
    std::vector<PHYSICAL_MONITOR> physical;
    if (!openPhysical(listed.screen.monitor, physical)) return -1;
    DWORD low = 0, current = 0, high = 0;
    int value = -1;
    if (GetMonitorBrightness(physical[0].hPhysicalMonitor, &low, &current, &high) && high > low) {
        value = quick::screens::percentOf(low, current, high);
        link.way = ScreenLink::Ddc;
        link.low = low;
        link.high = high;
    }
    closePhysical(physical);
    return value;
}
static bool applyScreen(HMONITOR monitor, const ScreenLink& link, wmi::Session& session, int percent) {
    switch (link.way) {
        case ScreenLink::Wmi: return wmi::setBrightness(session.get(), link.panel, percent);
        case ScreenLink::Lcd: return writeLaptopBrightness(percent);
        case ScreenLink::Ddc: {
            std::vector<PHYSICAL_MONITOR> physical;
            if (!openPhysical(monitor, physical)) return false;
            bool ok = true;
            for (auto& one : physical) // a duplicated screen: every monitor showing it
                ok = SetMonitorBrightness(one.hPhysicalMonitor, quick::screens::rawOf(percent, link.low, link.high)) && ok;
            closePhysical(physical);
            return ok;
        }
        default: return false;
    }
}
// ---- Night light per monitor: the monitor's own colour gains over DDC/CI (VCP 0x16/0x18/0x1A, preset 0x14) ----------------
constexpr UINT NightProbed = WM_APP + 41; // the worker knows which monitors can warm themselves
static std::atomic<bool> nightApplying{false}; // the worker is talking to a monitor's colours: the process waits for it before it exits
static bool readGains(HMONITOR monitor, quick::screens::Gains& out) {
    std::vector<PHYSICAL_MONITOR> physical;
    if (!openPhysical(monitor, physical)) return false;
    auto read = [&](BYTE code) {
        DWORD current = 0, maximum = 0;
        return GetVCPFeatureAndVCPFeatureReply(physical[0].hPhysicalMonitor, code, nullptr, &current, &maximum) ? (int)current : -1;
    };
    quick::screens::Gains g{read(0x16), read(0x18), read(0x1A), read(0x14)};
    closePhysical(physical);
    if (!g.known()) return false;
    out = g;
    return true;
}
// `withPreset`: the colour preset first (giving the old one back), then the gains, which a preset change may have reset.
static bool writeGains(HMONITOR monitor, const quick::screens::Gains& g, bool withPreset) {
    std::vector<PHYSICAL_MONITOR> physical;
    if (!openPhysical(monitor, physical)) return false;
    bool ok = true;
    for (auto& one : physical) {
        if (withPreset && g.preset >= 0) {
            SetVCPFeature(one.hPhysicalMonitor, 0x14, (DWORD)g.preset);
            Sleep(800); // the monitor switches its mode before it takes the next command (the G27U needed more than 100 ms)
        }
        ok = SetVCPFeature(one.hPhysicalMonitor, 0x16, (DWORD)g.red) && ok;
        ok = SetVCPFeature(one.hPhysicalMonitor, 0x18, (DWORD)g.green) && ok;
        ok = SetVCPFeature(one.hPhysicalMonitor, 0x1A, (DWORD)g.blue) && ok;
    }
    closePhysical(physical);
    return ok;
}
// The monitor's colours glide instead of jumping (owner, 12.11.2026): the gains go from `from` to `to` in a few steps, only
// the channels that change (a DDC/CI write takes about 50 ms, so four steps of green and blue are under half a second).
static bool rampGains(HMONITOR monitor, const quick::screens::Gains& from, const quick::screens::Gains& to) {
    if (!from.known() || !to.known()) return writeGains(monitor, to, false);
    std::vector<PHYSICAL_MONITOR> physical;
    if (!openPhysical(monitor, physical)) return false;
    BOOL animations = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0);
    const int steps = animations ? 4 : 1;
    bool ok = true;
    for (int k = 1; k <= steps; ++k) {
        auto mix = [&](int a, int b) { return a + (b - a) * k / steps; };
        for (auto& one : physical) {
            if (from.red != to.red) ok = SetVCPFeature(one.hPhysicalMonitor, 0x16, (DWORD)mix(from.red, to.red)) && ok;
            if (from.green != to.green) ok = SetVCPFeature(one.hPhysicalMonitor, 0x18, (DWORD)mix(from.green, to.green)) && ok;
            if (from.blue != to.blue) ok = SetVCPFeature(one.hPhysicalMonitor, 0x1A, (DWORD)mix(from.blue, to.blue)) && ok;
        }
    }
    closePhysical(physical);
    return ok;
}
// Writes warm gains and checks the monitor took them (it may need a few seconds, or its user colour mode first). False when it
// would not: the monitor then has its colours given back and is treated as one that cannot warm itself.
// Does the monitor really follow colour gains? Many answer "done" and ignore them (the owner's VG2710PQU), others take them
// but report their own scale back (the owner's G27U: 60 written reads 88, 80 reads 100), so the check is not "is the value
// there" but "does the reading move when we write": blue at full first, then the warm gains; the reading must differ.
static bool followsGains(HMONITOR monitor, const quick::screens::Gains& target) {
    auto settle = [&](quick::screens::Gains& out, const quick::screens::Gains* differentFrom) {
        for (int look = 0; look < 5; ++look) { // some monitors glide to a new value over a few seconds
            Sleep(700);
            if (!readGains(monitor, out)) return false;
            if (!differentFrom || out.blue != differentFrom->blue) return true;
        }
        return differentFrom == nullptr;
    };
    quick::screens::Gains full = target, high, warm;
    full.blue = 100;
    if (target.blue >= 100) return true; // nothing to lower
    writeGains(monitor, full, false);
    if (!settle(high, nullptr)) return false;
    writeGains(monitor, target, false);
    return settle(warm, &high);
}
// `userBefore` gets the gains the user mode had when we had to switch to it (given back with the light off).
static bool warmMonitor(HMONITOR monitor, const quick::screens::Gains& original, const quick::screens::Gains& target, quick::screens::Gains& userBefore) {
    if (followsGains(monitor, target)) return true;
    // Many monitors take gains only in their user mode ("User 1"): its own gains are kept, then ours are written there.
    std::vector<PHYSICAL_MONITOR> physical;
    if (openPhysical(monitor, physical)) {
        for (auto& one : physical) SetVCPFeature(one.hPhysicalMonitor, 0x14, (DWORD)quick::screens::UserColourPreset);
        closePhysical(physical);
    }
    Sleep(800);
    if (readGains(monitor, userBefore)) {
        userBefore.preset = quick::screens::UserColourPreset;
        if (followsGains(monitor, target)) return true;
        writeGains(monitor, userBefore, false);
    }
    userBefore = {};
    writeGains(monitor, original, true);
    return false;
}
// Warms the monitor (keeping its own gains in the INI the first time) or gives them back. Worker thread only. False when the
// monitor turned out not to take colour gains.
static bool applyNightOf(HMONITOR monitor, const std::wstring& key, quick::screens::NightSetting night, quick::screens::Gains now) {
    if (key.empty()) return true;
    auto origKey = key + L".orig";
    wchar_t text[96]{};
    GetPrivateProfileStringW(L"night", origKey.c_str(), L"", text, 96, configPath.c_str());
    quick::screens::Gains original;
    bool saved = quick::screens::parseGains(text, original);
    auto userKey = key + L".user", followsKey = key + L".follows";
    if (night.on) {
        auto target = quick::screens::warmGains(original, night.kelvin);
        if (saved) { // already warm (it followed before): only the new warmth, no check and no flash of full blue
            writeGains(monitor, target, false);
            return true;
        }
        if (!now.known()) return true;
        original = now;
        target = quick::screens::warmGains(original, night.kelvin);
        if (!writeConfigValue(configPath.c_str(), L"night", origKey.c_str(), quick::screens::formatGains(original).c_str())) return true; // never warm what we could not give back
        quick::screens::Gains userBefore;
        // A monitor that followed once ("<key>.follows": 1 = as it is, 2 = in its user mode) is not asked again: the check
        // shows full blue and waits for the reading, more than a second every time the light went on.
        int follows = GetPrivateProfileIntW(L"night", followsKey.c_str(), 0, configPath.c_str());
        if (follows == 1) {
            rampGains(monitor, original, target);
            return true;
        }
        if (follows == 2) {
            std::vector<PHYSICAL_MONITOR> physical;
            if (openPhysical(monitor, physical)) {
                for (auto& one : physical) SetVCPFeature(one.hPhysicalMonitor, 0x14, (DWORD)quick::screens::UserColourPreset);
                closePhysical(physical);
            }
            Sleep(800);
            if (readGains(monitor, userBefore)) {
                userBefore.preset = quick::screens::UserColourPreset;
                writeConfigValue(configPath.c_str(), L"night", userKey.c_str(), quick::screens::formatGains(userBefore).c_str());
                rampGains(monitor, userBefore, target);
            } else
                writeGains(monitor, target, false);
            return true;
        }
        if (warmMonitor(monitor, original, target, userBefore)) {
            ConfigTransaction tx(configPath.c_str());
            if (tx.begin() && (!userBefore.known() || tx.write(L"night", userKey.c_str(), quick::screens::formatGains(userBefore).c_str())) &&
                tx.write(L"night", followsKey.c_str(), userBefore.known() ? L"2" : L"1"))
                tx.commit();
            return true;
        }
        ConfigTransaction tx(configPath.c_str()); // its colours are back already; it is not asked again ("<key>.noGains")
        if (tx.begin() && tx.remove(L"night", origKey.c_str()) && tx.write(L"night", (key + L".noGains").c_str(), L"1")) tx.commit();
        return false;
    }
    if (saved) {
        GetPrivateProfileStringW(L"night", userKey.c_str(), L"", text, 96, configPath.c_str());
        quick::screens::Gains userBefore;
        if (quick::screens::parseGains(text, userBefore)) {
            writeGains(monitor, userBefore, true); // the user mode as it was
            Sleep(1500);                           // stored by the monitor before its mode changes again
            writeGains(monitor, original, true);
        } else {
            // The mode never changed: the colours glide back; the preset is only written when the monitor left it by itself.
            rampGains(monitor, quick::screens::warmGains(original, night.kelvin), original);
            quick::screens::Gains after;
            if (original.preset >= 0 && readGains(monitor, after) && after.preset != original.preset) writeGains(monitor, original, true);
        }
        ConfigTransaction tx(configPath.c_str());
        if (tx.begin() && tx.remove(L"night", origKey.c_str()) && tx.remove(L"night", userKey.c_str())) tx.commit();
    }
    return true;
}
// Before the per-monitor light existed, [quick] nightLight warmed every screen: until the page has taken over ([night]
// started=1) a monitor without its own entry starts as that global light was.
static quick::screens::NightSetting nightOfMonitor(const std::wstring& key) {
    quick::screens::NightSetting fallback;
    fallback.kelvin = number(configPath.c_str(), L"quick", L"nightTemperature", 3400, 2000, 6000);
    fallback.on = !GetPrivateProfileIntW(L"night", L"started", 0, configPath.c_str()) && GetPrivateProfileIntW(L"quick", L"nightLight", 0, configPath.c_str());
    if (key.empty()) return fallback;
    wchar_t text[64]{};
    GetPrivateProfileStringW(L"night", key.c_str(), L"", text, 64, configPath.c_str());
    return quick::screens::parseNight(text, fallback);
}
static void screenWorker(HWND notify) {
    HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    wmi::Session session;
    std::vector<ScreenLink> links;
    std::vector<HMONITOR> handles;
    for (;;) {
        if (quickStopping) break;
        if (screenRelist.exchange(false)) {
            auto listed = listScreens();
            {
                std::lock_guard<std::mutex> lock(screenMutex);
                screens.clear();
                for (auto& one : listed) {
                    // The night light row needs only the INI (the gamma ramp asks nothing of the monitor): it is in the card
                    // from the first frame, so the card does not grow and push the next one down a moment later.
                    one.screen.night = nightOfMonitor(one.screen.key);
                    one.screen.probed = true;
                    screens.push_back(one.screen);
                }
                screensListed = true;
            }
            PostMessageW(notify, ScreensReady, 0, 0); // the cards show at once, their sliders wait for the readings
            bool settling = screenSettle.exchange(false);
            if (settling) Sleep(2500); // right after a new mode a monitor ignores DDC/CI for a second or two
            auto panels = wmi::panels(session.get());
            int internalCount = 0;
            for (auto& one : listed) internalCount += one.screen.internal ? 1 : 0;
            links.assign(listed.size(), ScreenLink{});
            handles.clear();
            for (size_t i = 0; i < listed.size(); ++i) {
                int value = connectScreen(listed[i], panels, internalCount, links[i]);
                for (int retry = 0; settling && value < 0 && !listed[i].screen.internal && retry < 3; ++retry) { // some monitors need longer
                    Sleep(1500);
                    value = connectScreen(listed[i], panels, internalCount, links[i]);
                }
                handles.push_back(listed[i].screen.monitor);
                {
                    std::lock_guard<std::mutex> lock(screenMutex);
                    if (i < screens.size()) screens[i].brightness = value >= 0 ? value : BrightnessNone; // no slider can move before this
                }
                PostMessageW(notify, ScreensReady, 0, 0);
            }
            // Night light is the display's gamma ramp now (night_light.hpp; owner, 12.11.2026: warming a monitor through its own
            // colour gains made it switch modes and flash through blue and green). The DDC/CI code only gives a monitor that
            // is still warm from before ("<key>.orig") its colours back, once.
            for (size_t i = 0; i < listed.size(); ++i) {
                quick::screens::Gains gains;
                wchar_t kept[96]{};
                if (!listed[i].screen.key.empty())
                    GetPrivateProfileStringW(L"night", (listed[i].screen.key + L".orig").c_str(), L"", kept, 96, configPath.c_str());
                bool can = kept[0] && !listed[i].screen.internal && readGains(listed[i].screen.monitor, gains);
                std::lock_guard<std::mutex> lock(screenMutex);
                if (i >= screens.size()) break;
                screens[i].canWarm = can;
                screens[i].gains = gains; // the switch itself was read when the screens were listed (a click since then stays)
                screens[i].nightDirty = can; // give its colours back
            }
            PostMessageW(notify, NightProbed, 0, 0);
        }
        for (size_t i = 0; i < links.size(); ++i) {
            int wanted = -1, sdr = -1;
            LUID adapter{};
            UINT32 target = 0;
            {
                std::lock_guard<std::mutex> lock(screenMutex);
                if (i < screens.size()) {
                    std::swap(wanted, screens[i].wanted);
                    std::swap(sdr, screens[i].sdrWanted);
                    adapter = screens[i].targetAdapter;
                    target = screens[i].target;
                }
            }
            if (wanted >= 0) applyScreen(handles[i], links[i], session, wanted);
            if (sdr >= 0) writeSdr(adapter, target, sdr);
            bool night = false;
            std::wstring key;
            quick::screens::NightSetting setting;
            quick::screens::Gains gains;
            {
                std::lock_guard<std::mutex> lock(screenMutex);
                if (i < screens.size() && screens[i].nightDirty && screens[i].canWarm) {
                    screens[i].nightDirty = false;
                    night = true;
                    key = screens[i].key;
                    setting = screens[i].night;
                    setting.on = false; // only ever given back (see above)
                    gains = screens[i].gains;
                }
            }
            nightApplying = night;
            bool took = !night || applyNightOf(handles[i], key, setting, gains);
            nightApplying = false;
            if (!took) { // it ignores colour gains: Windows' effect warms it instead
                {
                    std::lock_guard<std::mutex> lock(screenMutex);
                    if (i < screens.size()) screens[i].canWarm = false;
                }
                if (!quickStopping && IsWindow(notify)) PostMessageW(notify, NightProbed, 0, 0);
            }
        }
        if (quickStopping) break;
        WaitForSingleObject(screenSignal, INFINITE);
    }
    if (SUCCEEDED(com)) CoUninitialize();
}
// The page opened (or the screens changed): the worker lists and reads them again.
static void refreshScreens() {
    screenRelist = true;
    if (!screenSignal) {
        screenSignal = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (screenSignal) std::thread(screenWorker, window).detach();
        return;
    }
    SetEvent(screenSignal);
}
static void setScreenBrightness(int index, int percent) {
    {
        std::lock_guard<std::mutex> lock(screenMutex);
        if (index < 0 || index >= (int)screens.size() || screens[index].brightness < 0) return;
        screens[index].brightness = screens[index].wanted = std::clamp(percent, 0, 100);
    }
    if (screenSignal) SetEvent(screenSignal);
}
static quick::screens::NightSetting screenNight(int index, bool* canWarm = nullptr) {
    std::lock_guard<std::mutex> lock(screenMutex);
    if (index < 0 || index >= (int)screens.size()) return {};
    if (canWarm) *canWarm = screens[index].canWarm;
    return screens[index].night;
}
static int screenSdr(int index) {
    std::lock_guard<std::mutex> lock(screenMutex);
    return index >= 0 && index < (int)screens.size() && screens[index].hdrOn ? screens[index].sdr : -1;
}
static void setScreenSdr(int index, int percent) {
    {
        std::lock_guard<std::mutex> lock(screenMutex);
        if (index < 0 || index >= (int)screens.size() || screens[index].sdr < 0) return;
        screens[index].sdr = screens[index].sdrWanted = std::clamp(percent, 0, 100);
    }
    if (screenSignal) SetEvent(screenSignal);
}
static int screenBrightness(int index) {
    std::lock_guard<std::mutex> lock(screenMutex);
    return index >= 0 && index < (int)screens.size() ? screens[index].brightness : BrightnessNone;
}
static bool screenAt(int index, Screen& out) {
    std::lock_guard<std::mutex> lock(screenMutex);
    if (index < 0 || index >= (int)screens.size()) return false;
    out = screens[index];
    return true;
}
// ---- Resolution and orientation: applied on a thread (a mode switch takes a second or two), then kept only when confirmed ----
// Like Windows' own Settings: after the switch the page asks "Keep these display settings?" and counts 15 s down; no answer,
// "Revert", Esc or the flyout closing put the old mode back, so a mode the monitor cannot show never stays.
constexpr UINT ModeApplied = WM_APP + 12, ScaleApplied = WM_APP + 13;
constexpr double ConfirmMs = 15000;
struct PendingMode {
    bool active = false, busy = false; // waiting for "Keep" / a switch is running
    std::wstring device;
    quick::screens::Size size; // the old mode, in the monitor's own orientation
    int orientation = 0, hz = 0;
    double deadline = 0;
};
static PendingMode pendingMode;
// One display mode: `size` in the monitor's own orientation, turned by `orientation`, at `hz` (0 = keep the current rate when
// the new size has it, else Windows picks one).
static bool switchMode(const std::wstring& device, quick::screens::Size size, int orientation, int hz) {
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    if (!EnumDisplaySettingsExW(device.c_str(), ENUM_CURRENT_SETTINGS, &mode, 0)) return false;
    auto turned = quick::screens::rotatedSize(size, 0, orientation);
    mode.dmPelsWidth = (DWORD)turned.width;
    mode.dmPelsHeight = (DWORD)turned.height;
    mode.dmDisplayOrientation = (DWORD)orientation;
    if (hz > 0) mode.dmDisplayFrequency = (DWORD)hz;
    mode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYORIENTATION | DM_DISPLAYFREQUENCY;
    LONG result = ChangeDisplaySettingsExW(device.c_str(), &mode, nullptr, CDS_UPDATEREGISTRY, nullptr);
    if (result == DISP_CHANGE_BADMODE && hz <= 0) { // the current rate does not exist at the new size: let Windows pick one
        mode.dmFields &= ~DM_DISPLAYFREQUENCY;
        result = ChangeDisplaySettingsExW(device.c_str(), &mode, nullptr, CDS_UPDATEREGISTRY, nullptr);
    }
    return result == DISP_CHANGE_SUCCESSFUL;
}
static void requestMode(int index, quick::screens::Size size, int orientation, int hz = 0) {
    Screen one;
    if (pendingMode.active || pendingMode.busy || !screenAt(index, one)) return;
    if (size == one.size && orientation == one.orientation && (hz <= 0 || hz == one.hz)) return;
    pendingMode.busy = true;
    pendingMode.device = one.device;
    pendingMode.size = one.size;
    pendingMode.orientation = one.orientation;
    pendingMode.hz = one.hz;
    HWND notify = window;
    std::thread([notify, device = one.device, size, orientation, hz] {
        bool ok = switchMode(device, size, orientation, hz);
        if (!quickStopping && IsWindow(notify)) PostMessageW(notify, ModeApplied, ok ? 1 : 0, 0);
    }).detach();
}
// "Revert", the countdown or Esc: the old mode back (`wait` at exit: the flyout is going away and must not leave it to a thread).
static void revertMode(bool wait = false) {
    if (!pendingMode.active) return;
    pendingMode.active = false;
    KillTimer(window, ConfirmTimer);
    if (wait) {
        switchMode(pendingMode.device, pendingMode.size, pendingMode.orientation, pendingMode.hz);
        return;
    }
    pendingMode.busy = true;
    HWND notify = window;
    std::thread([notify, device = pendingMode.device, size = pendingMode.size, orientation = pendingMode.orientation, hz = pendingMode.hz] {
        switchMode(device, size, orientation, hz);
        if (!quickStopping && IsWindow(notify)) PostMessageW(notify, ModeApplied, 2, 0); // 2: the revert is done, nothing to confirm
    }).detach();
}
static void keepMode() {
    pendingMode.active = false;
    KillTimer(window, ConfirmTimer);
}
constexpr UINT HdrApplied = WM_APP + 40;
static void requestHdr(int index) {
    Screen one;
    if (pendingMode.busy || !screenAt(index, one) || !one.hdrSupported) return;
    HWND notify = window;
    std::thread([notify, adapter = one.targetAdapter, target = one.target, on = !one.hdrOn] {
        bool ok = writeHdr(adapter, target, on);
        if (!quickStopping && IsWindow(notify)) PostMessageW(notify, HdrApplied, ok ? 1 : 0, 0);
    }).detach();
}
static void requestScale(int index, int percent) {
    Screen one;
    int step = 0;
    if (!screenAt(index, one) || !one.scaleKnown || !quick::screens::scaleRelative(percent, one.scaleMin, step) || step == one.scaleNow) return;
    HWND notify = window;
    std::thread([notify, adapter = one.adapter, source = one.source, step] {
        bool ok = writeScale(adapter, source, step);
        if (!quickStopping && IsWindow(notify)) PostMessageW(notify, ScaleApplied, ok ? 1 : 0, 0);
    }).detach();
}
// ---- Radios (Bluetooth, airplane mode): worker thread ------------------------------------------------------------------------
static std::atomic<bool> radiosBusy{false};
static void radiosWorker(HWND notify, int action) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool changed = true;
    {
        std::vector<radios::Radio> list;
        bool listed = radios::list(list);
        radios::Airplane airplane;
        if (action == 1 && listed) // toggle Bluetooth
            for (auto& r : list)
                if (r.kind == radios::Bluetooth) {
                    radios::setState(r, r.state != radios::On);
                    break;
                }
        if (action == 2) { // toggle airplane mode
            bool radiosOn = true;
            if (airplane.read(radiosOn)) airplane.set(!radiosOn);
        }
        if (action) {
            radios::release(list);
            listed = radios::list(list);
        }
        bool present = false, on = false;
        for (auto& r : list)
            if (r.kind == radios::Bluetooth) {
                present = true;
                on |= r.state == radios::On;
            }
        bool radiosOn = true, known = airplane.read(radiosOn);
        radios::release(list);
        if (auto& fake = bt::win::Fake::get(); fake.active()) { // NOTNOW_FAKE_BLUETOOTH: the tile shows the fake radio of the page
            present = fake.mode != L"none";
            on = present && fake.mode != L"off";
        }
        {
            std::lock_guard<std::mutex> lock(lockData);
            changed = !radiosLoaded || bluetoothPresent != present || bluetoothOn != on || airplaneKnown != known || airplaneOn != (known && !radiosOn);
            bluetoothPresent = present;
            bluetoothOn = on;
            airplaneKnown = known;
            airplaneOn = known && !radiosOn;
            radiosLoaded = listed || known;
        }
    }
    CoUninitialize();
    radiosBusy = false;
    if (!quickStopping && IsWindow(notify) && (action || changed)) PostMessageW(notify, RadiosReady, (WPARAM)action, 0);
}
// action 0 = only read (the data timer does it every 2 s: the Fn key for airplane mode, a Bluetooth adapter that came or went).
static void startRadios(int action) {
    if (quickStopping) return;
    if (!action && radiosBusy.exchange(true)) return;
    if (action) radiosBusy = true;
    HWND notify = window;
    std::thread(radiosWorker, notify, action).detach();
}
static void stopQuickWorkers() {
    quickStopping = true;
    if (wifiSignal) SetEvent(wifiSignal);
    if (volumeSignal) SetEvent(volumeSignal);
    if (brightnessSignal) SetEvent(brightnessSignal);
    if (screenSignal) SetEvent(screenSignal);
}
