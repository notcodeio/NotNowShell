#include <winsock2.h>
#include "common.hpp"
#include "paths.hpp"
#include "config_transaction.hpp"
#include "strings.hpp"
#include "ui_kit.hpp"
#include "ui_icons.hpp"
#include "ui_slider.hpp"
#include "ui_menu.hpp"
#include "vsync.hpp"
#include "audio.hpp"
#include "quick_model.hpp"
#include "notify_history.hpp"
#include "night_light.hpp"
#include "windows_mode.hpp"
#include "radios.hpp"
#include "flyout_frame.hpp"
#include "accessibility_provider.hpp"
#include "device_battery.hpp"
#include "bluetooth_devices.hpp"
#include <wbemcli.h>
#include <highlevelmonitorconfigurationapi.h>
#include <lowlevelmonitorconfigurationapi.h>
#include <physicalmonitorenumerationapi.h>
#include <powrprof.h>
#include <wlanapi.h>
#include <winioctl.h>
#include <atomic>
#include <map>
#include <mutex>
#include <thread>
#include "media.hpp"
// Quick settings (--quick) and the notification centre with a calendar (--center): two borderless Direct2D flyouts that open
// under the panel button (or beside a left/right panel), slide in, close on Esc or when they lose focus, and share one
// gliding highlight for mouse and keyboard. A second launch of the same flyout closes it (the panel button and the hotkey
// both toggle). No native child controls.
//   quick  : volume and brightness sliders, tiles for Wi-Fi, Bluetooth, airplane mode, night light, do not disturb and the
//            Windows power mode.
//   centre : month calendar and the history of balloon notifications the tray received (`<ini>.notifications.log`).
static HWND window;
static ui::Style style;
static render::Device device;
static render::HwndTarget target;
static glass::Flyout flyout; // [appearance] glass=1 (experimental): translucent card over a blurred backdrop
static std::wstring configPath;
static int dpi = 96, mode = 1; // 1 quick settings, 2 notification centre, 3 the player (--media)
static bool closing = false, activated = false, anchored = false;
static flyouts::Placement placement; // under the panel button, or beside a left/right panel (flyout_frame.hpp)
static flyouts::Shown frameShown;
static double openedAt = 0, closingAt = 0, lastTick = 0;
static int anchorX = 0, anchorY = 0, panelWidth = 0;
static HMONITOR flyMonitor = nullptr; // the one monitor the flyout stands on: placement, width, list height and the brightness slider all use it
static vsync::Pump frames;
constexpr UINT RadiosReady = WM_APP + 1, BrightnessReady = WM_APP + 2;
constexpr UINT MediaReady = WM_APP + 3;
constexpr UINT WifiReady = WM_APP + 4, WifiSettings = WM_APP + 5; // the Wi-Fi worker read the state / could not switch it
constexpr UINT DevicesReady = WM_APP + 10; // the worker read the charge of the keyboard, mouse and controllers
constexpr UINT VolumeReady = WM_APP + 6; // wParam: the request count the volume worker's reading follows
static media::Service mediaService; // the "Now playing" card of the notification centre (media.hpp)
static media::Snapshot mediaNow;
static bool mediaRead = false; // the service has answered at least once (before that the card says nothing, not "Nothing is playing")
static bool seekDragging = false; // the seek bar is held: the knob follows the pointer, the player is told on release
static float seekFraction = 0.f;
enum : UINT_PTR { AnimTimer = 1, DataTimer = 2, OutsideTimer = 3, ConfirmTimer = 4, DpiTimer = 5 }; // DpiTimer: look at the monitor's scale again // ConfirmTimer: the "Keep these settings?" countdown
struct Item {
    RECT box;
    int id;
};
static std::vector<Item> items;
static std::vector<float> hot;
static ui::Press press; // the item under the held button (ui::press rule); keyed by item id
static int selected = -1, contentHeight = 0;
static int pageScroll = 0, pageScrollMax = 0; // a page taller than the screen scrolls under its header (Display, Bluetooth)
// Keyboard focus ring (design system, section 7): shown only after a key moved the selection, gone with the mouse.
static bool keyed = false;
// Opening like the other flyouts: the card grows from its first row while the rows come in group by group.
static float heightShown = 0;
static std::vector<float> appear;
static float appearClock = 0.f; // seconds since the groups started to come in (they all finish within ui::time::Open)
constexpr int MaxGroups = 8;
static int px(int n) { return MulDiv(n, dpi, 96); }
static double nowMs() { return vsync::nowMs(); }
// ---- Data of the quick settings ---------------------------------------------------------------------------------------------
enum {
    VolumeMute = 1, VolumeSlider, BrightnessSlider, TileWifi = 10, TileBluetooth, TileAirplane, TileNight, TileDnd, TilePower, TileProject, TileFocus, TileKeys, TileDisplay, TileTheme,
    OpenSettings = 30, Customize = 31, VolumeDevice = 32,
    PageBack = 40, // the arrow in the header of the Display page
    NightSwitch = 41, NightWarmth = 42, NightCard = 43, // the night light block of the Display page
    FilterChoice = 44,                                  // + quick::Filter: None, Gray, Invert
    DisplaySettings = 48,                               // the last row of the Display page: Windows' own display settings
    ConfirmCard = 70, ConfirmKeep = 71, ConfirmRevert = 72, // "Keep these display settings?" after a new resolution or turn
    SectionTitle = 560,                                 // + the block: the small headings over the blocks of the Display page
    ScreenCard = 600, ScreenSlider = 620,               // + the index of the screen (MaxScreens)
    ScreenResolution = 640, ScreenScale = 660, ScreenTurn = 680, ScreenRate = 800, // 700.. are the Bluetooth page's device rows (BtDevice)
    // + the index: the rows that open a list of choices
    ScreenHdr = 720, ScreenSdr = 740, // + the index: the HDR switch (only on a monitor that has HDR) and, with HDR on, SDR brightness
    ScreenNight = 760, ScreenWarm = 780, // + the index: the monitor's own night light switch and, while it is on, its warmth
    FilterHint = 49                      // under the filters: a filter may miss a screen while HDR is on (Windows)
};
// The Bluetooth page: the arrow on the Bluetooth tile that opens it, a row per paired device, the empty state, "Add device".
enum { TileBluetoothMore = 73, BtEmpty = 74, BtAdd = 75, BtDevice = 700 /* + the index of the row */ };
constexpr int MaxBtDevices = 12, BtRowHeight = 52, BtArrowWidth = 28; // the arrow part of the tile: narrow, so "No adapter" still fits
constexpr UINT BtReady = WM_APP + 15; // the Bluetooth worker read the devices again
static bt::Service btService;          // starts with the first visit of the page, stops with the window (bluetooth_devices.hpp)
static bt::Service::Snapshot btNow;    // what the page draws: the worker's last reading
static bool isBtDevice(int id) { return id >= BtDevice && id < BtDevice + MaxBtDevices; }
// A row that only shows its state (a mouse, a keyboard, a device with low energy, a row on its way) takes no pointer or keyboard.
static bool btRowInert(int id) {
    if (!isBtDevice(id)) return false;
    size_t index = (size_t)(id - BtDevice);
    return index >= btNow.devices.size() || !bt::canToggle(btNow.devices[index]);
}
constexpr int ScreenCardHeight = 84 + 4 * 34 + 4, ScreenOptionHeight = 34, ScreenSdrHeight = 40;
static bool isScreenHdr(int id) { return id >= ScreenHdr && id < ScreenHdr + 6; }
static bool isScreenSdr(int id) { return id >= ScreenSdr && id < ScreenSdr + 6; }
static bool isScreenNight(int id) { return id >= ScreenNight && id < ScreenNight + 6; }
static bool isScreenWarm(int id) { return id >= ScreenWarm && id < ScreenWarm + 6; }
static bool isScreenOption(int id) {
    return (id >= ScreenResolution && id < ScreenResolution + 6) || (id >= ScreenScale && id < ScreenScale + 6) || (id >= ScreenTurn && id < ScreenTurn + 6) || (id >= ScreenRate && id < ScreenRate + 6);
}
static bool isScreenCard(int id) { return id >= ScreenCard && id < ScreenCard + 6; }
static bool isScreenSlider(int id) { return id >= ScreenSlider && id < ScreenSlider + 6; }
static bool isFilterChoice(int id) { return id >= FilterChoice && id < FilterChoice + quick::FilterCount; }
// Drawn rows that take no pointer or keyboard: a card that frames controls, a heading.
static bool inert(int id) {
    return isScreenCard(id) || id == NightCard || id == ConfirmCard || id == FilterHint || (id >= SectionTitle && id < SectionTitle + 8) || id == BtEmpty || btRowInert(id);
}
// The window shows one page at a time: the quick settings, the Display page (monitors, night light, colour filter) a tile opens,
// or the Bluetooth page (paired devices) the arrow of the Bluetooth tile opens.
enum { PageQuick = 0, PageDisplay = 1, PageBluetooth = 2 };
static int page = PageQuick;
// What the user keeps in the panel: sliders (volume, brightness) and tiles, in the order of the TileWifi.. ids.
static const wchar_t* const sliderNames[] = {L"volume", L"brightness"};
static const wchar_t* const tileNames[] = {L"wifi", L"bluetooth", L"airplane", L"night", L"dnd", L"power", L"project", L"focus", L"keyboard", L"display", L"theme"};
constexpr int TileCount = 11; // TileWifi .. TileTheme
static unsigned shownSliders = 3;
// ---- Devices: the charge of the wireless keyboard, mouse and controllers (device_battery.hpp), read on a worker thread ----------
constexpr int DeviceBase = 500, MaxDevices = 6, DeviceRowHeight = 34;
static std::vector<battery::Device> deviceList;
static std::mutex deviceMutex;
static std::atomic<bool> deviceBusy{false};
static bool devicesOn = true; // [quick] devices=1
static int deviceRows = 0;
static double deviceReadAt = -1e9;
static std::vector<int> tileOrder; // tile ids in the order the user keeps them; a tile that is not here is hidden
static int tileDragging = 0, pressId = 0; // tile being dragged to a new place; item pressed (a tile acts on release)
static POINT pressAt{}, dragAt{};
static bool menuOpen = false; // an own popup menu is up: the flyout must not close when it takes the focus
static bool tileShown(int id) { return std::find(tileOrder.begin(), tileOrder.end(), id) != tileOrder.end(); }
static void writeTileOrder();
static float volume = 0;
static BOOL muted = FALSE;
static bool volumeOk = false;
static std::mutex lockData; // radios and brightness are read by worker threads
static bool bluetoothPresent = false, bluetoothOn = false, airplaneKnown = false, airplaneOn = false, radiosLoaded = false;
static std::atomic<int> brightness{-1}; // percent; -1: no panel or monitor answers
static std::atomic<int> brightnessWanted{-1};
static std::atomic<bool> brightnessLoaded{false};
static bool wifiPresent = false, wifiOn = false, nightOn = false, dndOn = false;
static bool windowsLight = false; // Windows' app mode is light (the Theme tile), read with the other settings
static bool nightAny = false;     // some monitor has its night light on ([night] <key>=1,...), or the whole-desktop light is on
static double themeSwitchedAt = -1e9; // the Theme tile was pressed: Windows takes a moment to write and announce the new mode
static int nightTemp = 3400, powerMode = -1, batteryPercent = -1;
static int colorFilter = quick::FilterNone; // [quick] colorFilter: none, gray, invert (the Display page)
static std::wstring wifiName;
// The whole-desktop light is on (a monitor that cannot warm itself asked for it): it already warms every screen, so the
// monitors that warm themselves give their colours back meanwhile instead of warming twice.
static std::atomic<bool> wholeDesktopNight{false};
static int dragging = 0;
// Windows power overlays (the "power mode" of Settings): efficiency, balanced, better performance, best performance.
static const GUID overlays[4] = {{0x961CC777, 0x2547, 0x4F9D, {0x81, 0x74, 0x7D, 0x86, 0x18, 0x1B, 0x8A, 0x7A}},
                                 {0, 0, 0, {0, 0, 0, 0, 0, 0, 0, 0}},
                                 {0x3AF9B8D9, 0x7C97, 0x431D, {0xAD, 0x78, 0x34, 0xA8, 0xBF, 0xEA, 0x43, 0x9F}},
                                 {0xDED574B5, 0x45A0, 0x4F42, {0x87, 0x37, 0x46, 0x34, 0x5C, 0x09, 0xC2, 0x38}}};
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
        PostMessageW(notify, refused ? WifiSettings : WifiReady, 0, 0);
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
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    audio::Endpoint endpoint; // only this thread touches it (no destructor racing the worker at exit)
    for (;;) {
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
        PostMessageW(notify, VolumeReady, applied, 0);
        WaitForSingleObject(volumeSignal, INFINITE);
    }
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
            for (auto [id, marker] : {std::pair<int, const wchar_t*>{TileDisplay, L"displayTileAdded"}, {TileTheme, L"themeTileAdded"}}) {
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
    for (int tries = 0; tries < 3 && value < 0; ++tries) {
        if (tries) Sleep(400);
        value = read();
    }
    brightness = value;
    brightnessLoaded = true;
    PostMessageW(notify, BrightnessReady, 0, 0);
    ULONGLONG touched = 0;
    for (;;) {
        DWORD woke = WaitForSingleObject(brightnessSignal, 2500);
        if (woke == WAIT_TIMEOUT) {
            if (value >= 0 && (brightnessWanted.load() >= 0 || GetTickCount64() - touched < 3000)) continue; // being dragged: do not fight it
            int now = read();
            if (now != value || brightness.load() != now) {
                value = now;
                if (now >= 0 || brightness.load() >= 0) brightness = now;
                PostMessageW(notify, BrightnessReady, 0, 0);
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
static std::vector<Screen> screens;
static std::mutex screenMutex;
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
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    wmi::Session session;
    std::vector<ScreenLink> links;
    std::vector<HMONITOR> handles;
    for (;;) {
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
                PostMessageW(notify, NightProbed, 0, 0);
            }
        }
        WaitForSingleObject(screenSignal, INFINITE);
    }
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
        PostMessageW(notify, ModeApplied, ok ? 1 : 0, 0);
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
        PostMessageW(notify, ModeApplied, 2, 0); // 2: the revert is done, nothing to confirm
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
    std::thread([notify, adapter = one.targetAdapter, target = one.target, on = !one.hdrOn] { PostMessageW(notify, HdrApplied, writeHdr(adapter, target, on) ? 1 : 0, 0); })
        .detach();
}
static void requestScale(int index, int percent) {
    Screen one;
    int step = 0;
    if (!screenAt(index, one) || !one.scaleKnown || !quick::screens::scaleRelative(percent, one.scaleMin, step) || step == one.scaleNow) return;
    HWND notify = window;
    std::thread([notify, adapter = one.adapter, source = one.source, step] { PostMessageW(notify, ScaleApplied, writeScale(adapter, source, step) ? 1 : 0, 0); }).detach();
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
    if (IsWindow(notify) && (action || changed)) PostMessageW(notify, RadiosReady, (WPARAM)action, 0);
}
// action 0 = only read (the data timer does it every 2 s: the Fn key for airplane mode, a Bluetooth adapter that came or went).
static void startRadios(int action) {
    if (!action && radiosBusy.exchange(true)) return;
    if (action) radiosBusy = true;
    HWND notify = window;
    std::thread(radiosWorker, notify, action).detach();
}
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
static void applyGeometry() {
    float visible = openVisibility();
    int height = std::max(1, heightShown > 0 ? (int)lroundf(heightShown) : contentHeight);
    frameShown.apply(window, flyouts::frame(placement, visible, panelWidth, height, contentHeight, dpi), visible, !flyout.on);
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
        PostMessageW(target, DevicesReady, 0, 0);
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
// A page taller than the work area of its monitor is cut to it and scrolls (wheel, keys) under the fixed header.
static void finishPage(int fullHeight) {
    MONITORINFO mi{sizeof(mi)};
    int room = fullHeight;
    if (GetMonitorInfoW(flyMonitor ? flyMonitor : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi))
        room = std::max(px(52 + 120), (int)(mi.rcWork.bottom - mi.rcWork.top) - px(36));
    contentHeight = std::min(fullHeight, room);
    pageScrollMax = std::max(0, fullHeight - contentHeight);
    pageScroll = std::clamp(pageScroll, 0, pageScrollMax);
    if (pageScroll)
        for (auto& item : items)
            if (item.id != PageBack) OffsetRect(&item.box, 0, -pageScroll);
}
static void layoutQuick() {
    if (page != PageDisplay && page != PageBluetooth) pageScrollMax = pageScroll = 0;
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
// ---- Glyphs (strokes only, drawn at (cx, cy) with `r` as half size) ------------------------------------------------------------
using Pt = D2D1_POINT_2F;
static void poly(const ui::Canvas& c, std::initializer_list<Pt> points, D2D1_COLOR_F ink, float width) {
    const Pt* previous = nullptr;
    for (auto& p : points) {
        if (previous) c.line(*previous, p, ink, width);
        previous = &p;
    }
}
static void arc(const ui::Canvas& c, Pt center, float radius, float from, float to, D2D1_COLOR_F ink, float width) {
    const int steps = 16;
    Pt last{};
    for (int i = 0; i <= steps; ++i) {
        float a = (from + (to - from) * i / steps) * 3.14159265f / 180.f;
        Pt p{center.x + radius * cosf(a), center.y + radius * sinf(a)};
        if (i) c.line(last, p, ink, width);
        last = p;
    }
}
static void ring(const ui::Canvas& c, Pt center, float radius, D2D1_COLOR_F ink, float width) {
    arc(c, center, radius, 0, 360, ink, width);
}
// Windows 11 ships "Segoe Fluent Icons": the same drawn icons as the system's own quick settings, all on one grid. The hand-drawn
// strokes below are the fallback for a system without that font.
static wchar_t iconCode(int kind) {
    switch (kind) {
        case TileWifi: return 0xE701;
        case TileBluetooth: return 0xE702;
        case TileAirplane: return 0xE709;
        case TileNight: return 0xF08C;
        case TileDnd: return 0xE7ED;
        case TilePower: return 0xE945;
        case TileProject: return 0xEBC6;
        case TileFocus: return 0xF182;
        case TileKeys: return 0xE765;
        case TileDisplay: return 0xE7F4; // TVMonitor
        case TileTheme: return windowsLight ? 0xE706 : 0xE708; // Brightness (a sun) / QuietHours (a moon)
        case VolumeSlider: return 0xE767;
        case VolumeMute: return 0xE74F;
        case BrightnessSlider: return 0xE706;
        case Customize: return 0xE712;
    }
    return 0;
}
static bool iconFontPresent(IDWriteFactory* write) {
    static int state = -1;
    if (state < 0) {
        state = 0;
        IDWriteFontCollection* fonts = nullptr;
        BOOL found = FALSE;
        UINT32 index = 0;
        if (SUCCEEDED(write->GetSystemFontCollection(&fonts, FALSE))) {
            if (SUCCEEDED(fonts->FindFamilyName(L"Segoe Fluent Icons", &index, &found)) && found) state = 1;
            fonts->Release();
        }
    }
    return state == 1;
}
static void glyph(const ui::Canvas& c, int kind, float cx, float cy, float r, D2D1_COLOR_F ink) {
    if (wchar_t code = iconCode(kind); code && iconFontPresent(c.write)) {
        float half = r * 1.6f;
        RECT box{(LONG)lroundf(cx - half), (LONG)lroundf(cy - half), (LONG)lroundf(cx + half), (LONG)lroundf(cy + half)};
        render::text(c.rt, c.write, std::wstring(1, code), box, L"Segoe Fluent Icons", r * 1.9f, DWRITE_FONT_WEIGHT_NORMAL, ink, DWRITE_TEXT_ALIGNMENT_CENTER);
        return;
    }
    float s = style.s, w = 1.7f * s;
    switch (kind) {
        case TileWifi:
            for (int i = 1; i <= 3; ++i) arc(c, Pt{cx, cy + r * .55f}, r * .42f * i, 225, 315, ink, w);
            c.fill(D2D1::RectF(cx - 1.6f * s, cy + r * .55f - 1.6f * s, cx + 1.6f * s, cy + r * .55f + 1.6f * s), 2, ink);
            break;
        case TileBluetooth:
            poly(c, {Pt{cx - r * .55f, cy - r * .5f}, Pt{cx + r * .5f, cy + r * .45f}, Pt{cx, cy + r * .95f}, Pt{cx, cy - r * .95f},
                     Pt{cx + r * .5f, cy - r * .45f}, Pt{cx - r * .55f, cy + r * .5f}}, ink, w);
            break;
        case TileAirplane:
            poly(c, {Pt{cx - r * .9f, cy + r * .15f}, Pt{cx + r * .9f, cy - r * .15f}}, ink, w * 1.2f);
            poly(c, {Pt{cx - r * .1f, cy - r * .08f}, Pt{cx - r * .45f, cy - r * .85f}, Pt{cx - r * .15f, cy - r * .9f}, Pt{cx + r * .45f, cy - r * .12f}}, ink, w);
            poly(c, {Pt{cx - r * .1f, cy + r * .02f}, Pt{cx - r * .45f, cy + r * .8f}, Pt{cx - r * .15f, cy + r * .85f}, Pt{cx + r * .4f, cy + r * .08f}}, ink, w);
            poly(c, {Pt{cx - r * .9f, cy + r * .15f}, Pt{cx - r * .95f, cy - r * .3f}, Pt{cx - r * .7f, cy + r * .1f}}, ink, w);
            break;
        case TileNight: // crescent
            arc(c, Pt{cx, cy}, r * .8f, 60, 300, ink, w);
            arc(c, Pt{cx + r * .45f, cy - r * .1f}, r * .62f, 285, 75 + 360, ink, w);
            break;
        case TileDnd:
            ring(c, Pt{cx, cy}, r * .85f, ink, w);
            c.line(Pt{cx - r * .45f, cy}, Pt{cx + r * .45f, cy}, ink, w * 1.3f);
            break;
        case TileDisplay: // a screen on a foot
            c.stroke(D2D1::RectF(cx - r * .9f, cy - r * .7f, cx + r * .9f, cy + r * .45f), 2, ink, w);
            c.line(Pt{cx, cy + r * .45f}, Pt{cx, cy + r * .8f}, ink, w);
            c.line(Pt{cx - r * .4f, cy + r * .85f}, Pt{cx + r * .4f, cy + r * .85f}, ink, w);
            break;
        case TilePower: // lightning bolt
            poly(c, {Pt{cx + r * .25f, cy - r * .95f}, Pt{cx - r * .5f, cy + r * .1f}, Pt{cx + r * .05f, cy + r * .1f}, Pt{cx - r * .25f, cy + r * .95f},
                     Pt{cx + r * .5f, cy - r * .15f}, Pt{cx - r * .05f, cy - r * .15f}, Pt{cx + r * .25f, cy - r * .95f}}, ink, w);
            break;
        case VolumeSlider:
            poly(c, {Pt{cx - r * .75f, cy - r * .3f}, Pt{cx - r * .35f, cy - r * .3f}, Pt{cx + r * .1f, cy - r * .75f}, Pt{cx + r * .1f, cy + r * .75f},
                     Pt{cx - r * .35f, cy + r * .3f}, Pt{cx - r * .75f, cy + r * .3f}, Pt{cx - r * .75f, cy - r * .3f}}, ink, w);
            arc(c, Pt{cx + r * .1f, cy}, r * .55f, -40, 40, ink, w);
            arc(c, Pt{cx + r * .1f, cy}, r * .95f, -40, 40, ink, w);
            break;
        case VolumeMute:
            poly(c, {Pt{cx - r * .75f, cy - r * .3f}, Pt{cx - r * .35f, cy - r * .3f}, Pt{cx + r * .1f, cy - r * .75f}, Pt{cx + r * .1f, cy + r * .75f},
                     Pt{cx - r * .35f, cy + r * .3f}, Pt{cx - r * .75f, cy + r * .3f}, Pt{cx - r * .75f, cy - r * .3f}}, ink, w);
            c.line(Pt{cx + r * .35f, cy - r * .35f}, Pt{cx + r * .95f, cy + r * .35f}, ink, w);
            c.line(Pt{cx + r * .95f, cy - r * .35f}, Pt{cx + r * .35f, cy + r * .35f}, ink, w);
            break;
        case BrightnessSlider:
            ring(c, Pt{cx, cy}, r * .38f, ink, w);
            for (int i = 0; i < 8; ++i) {
                float a = i * 45 * 3.14159265f / 180.f;
                c.line(Pt{cx + r * .6f * cosf(a), cy + r * .6f * sinf(a)}, Pt{cx + r * .9f * cosf(a), cy + r * .9f * sinf(a)}, ink, w);
            }
            break;
    }
}
// ---- Drawing ---------------------------------------------------------------------------------------------------------------------
struct TileInfo {
    std::wstring label, state;
    bool on = false, available = true;
};
// What the Display tile says under its name.
static std::wstring screenSizeText(quick::screens::Size size) { return std::to_wstring(size.width) + L" × " + std::to_wstring(size.height); }
static std::wstring turnName(int turn) {
    static const wchar_t* en[] = {L"Landscape", L"Portrait", L"Landscape (flipped)", L"Portrait (flipped)"};
    static const wchar_t* ru[] = {L"Альбомная", L"Книжная", L"Альбомная (перевёрнутая)", L"Книжная (перевёрнутая)"};
    return tr::pick(en[turn & 3], ru[turn & 3]);
}
static std::wstring filterLabel(int filter) {
    return filter == quick::FilterGray ? tr::pick(L"Grey", L"Серый") : filter == quick::FilterInvert ? tr::pick(L"Invert", L"Инверсия") : tr::pick(L"None", L"Нет");
}
// The night light and a colour filter change the whole screen, so the tile names what is on (the night light has no tile of its own).
static std::wstring displayTileState() {
    bool filter = colorFilter != quick::FilterNone;
    if (nightAny && filter) return tr::pick(L"Night, filter", L"Ночной, фильтр");
    if (nightAny) return tr::pick(L"Night light on", L"Ночной свет");
    if (filter) return tr::pick(L"Filter: ", L"Фильтр: ") + filterLabel(colorFilter);
    return tr::pick(L"Monitors, colour", L"Мониторы и цвет");
}
constexpr int FocusMinutes = 25;
static long long focusEnd() { return (long long)(unsigned)GetPrivateProfileIntW(L"quick", L"focusUntil", 0, configPath.c_str()); }
static TileInfo tileInfo(int id) {
    TileInfo t;
    std::lock_guard<std::mutex> lock(lockData);
    switch (id) {
        case TileWifi:
            t.label = L"Wi-Fi";
            t.available = wifiPresent || !wifiLoaded;
            t.on = wifiPresent && wifiOn;
            t.state = !wifiLoaded ? L"…" : !wifiPresent ? tr::pick(L"No adapter", L"Нет адаптера") : wifiOn ? tr::pick(L"On", L"Включён") : tr::pick(L"Off", L"Выключен");
            break;
        case TileBluetooth:
            t.label = L"Bluetooth";
            t.available = bluetoothPresent || !radiosLoaded;
            t.on = bluetoothPresent && bluetoothOn;
            t.state = !radiosLoaded ? L"…" : !bluetoothPresent ? tr::pick(L"No adapter", L"Нет адаптера") : bluetoothOn ? tr::pick(L"On", L"Включён") : tr::pick(L"Off", L"Выключен");
            break;
        case TileAirplane:
            t.label = tr::pick(L"Airplane mode", L"В самолёте");
            t.available = airplaneKnown || !radiosLoaded;
            t.on = airplaneKnown && airplaneOn;
            t.state = !radiosLoaded ? L"…" : !airplaneKnown ? tr::pick(L"Unavailable", L"Недоступно") : airplaneOn ? tr::pick(L"On", L"Включён") : tr::pick(L"Off", L"Выключен");
            break;
        case TileNight:
            t.label = tr::pick(L"Night light", L"Ночной свет");
            t.on = nightOn;
            t.state = nightOn ? std::to_wstring(nightTemp) + L" K" : tr::pick(L"Off", L"Выключен");
            break;
        case TileDnd:
            t.label = tr::pick(L"Do not disturb", L"Не беспокоить");
            t.on = dndOn;
            t.state = dndOn ? tr::pick(L"On", L"Включён") : tr::pick(L"Off", L"Выключен");
            break;
        case TilePower:
            t.label = tr::pick(L"Power mode", L"Режим питания");
            t.available = powerMode >= 0;
            t.on = powerMode >= 2;
            t.state = powerMode >= 0 ? powerModeName(powerMode) : tr::pick(L"Unavailable", L"Недоступно");
            break;
        case TileProject: {
            t.label = tr::pick(L"Project", L"Проецировать");
            int screens = GetSystemMetrics(SM_CMONITORS);
            t.state = std::to_wstring(screens) + (screens == 1 ? tr::pick(L" display", L" экран")
                                                               : tr::pick(L" displays", screens < 5 ? L" экрана" : L" экранов"));
            break;
        }
        case TileFocus: {
            t.label = tr::pick(L"Focus", L"Фокус");
            long long left = focusEnd() - (long long)time(nullptr);
            t.on = left > 0;
            t.state = t.on ? std::to_wstring((left + 59) / 60) + tr::pick(L" min left", L" мин осталось") : std::to_wstring(FocusMinutes) + tr::pick(L" min", L" мин");
            break;
        }
        case TileKeys:
            t.label = tr::pick(L"Keyboard", L"Клавиатура");
            t.state = tr::pick(L"Open", L"Открыть");
            break;
        case TileTheme:
            t.label = tr::pick(L"Theme", L"Тема");
            t.state = windowsLight ? tr::pick(L"Light", L"Светлая") : tr::pick(L"Dark", L"Тёмная");
            break;
        case TileDisplay:
            t.label = tr::pick(L"Display", L"Экран");
            t.state = displayTileState();
            t.on = nightAny || colorFilter != quick::FilterNone;
            break;
    }
    return t;
}
static void drawTile(const ui::Canvas& c, int id, const D2D1_RECT_F& slot, float amount, float held = 0.f) {
    auto t = tileInfo(id);
    float s = style.s;
    if (!t.available) held = 0.f;
    auto box = ui::pressedBox(slot, held, s);
    float cy = (box.top + box.bottom) / 2;
    auto shade = [&] { ui::pressShade(c, box, ui::radius::Base, held); }; // over the backing, under the glyph and text
    if (style.clarity) { // a neutral tile; the state lives in a round badge: accent when on, as in Control Center
        c.fill(box, ui::radius::Base, c.fg((t.available ? .07f : .03f) + .05f * amount));
        shade();
        float cx = box.left + px(26), d = 14 * s;
        c.fill(D2D1::RectF(cx - d, cy - d, cx + d, cy + d), d / s, t.on ? c.accent() : c.fg(t.available ? .12f : .05f));
        glyph(c, id, cx, cy, 10 * s, t.available ? (t.on ? c.onAccent() : c.fg(.9f)) : c.fg(.35f));
    } else {
        c.fill(box, ui::radius::Base, t.on ? c.accent(.20f + .10f * amount) : c.fg((t.available ? .06f : .03f) + .06f * amount));
        if (t.on) c.stroke(box, ui::radius::Base, c.accent(.55f), 1.f);
        shade();
        glyph(c, id, box.left + px(26), cy, 10 * s, t.available ? (t.on ? c.accent() : c.fg(.9f)) : c.fg(.35f));
    }
    float arrow = 0.f; // the Bluetooth tile is split: the arrow at its right opens the Bluetooth page
    if (int at = id == TileBluetooth ? indexOfId(TileBluetoothMore) : -1; at >= 0) {
        arrow = (float)px(BtArrowWidth);
        float more = at >= 0 && at < (int)hot.size() && tileDragging != id ? hot[at] : 0.f;
        float x = box.right - arrow;
        if (more > .01f) c.fill(D2D1::RectF(x, box.top, box.right, box.bottom), ui::radius::Base, c.fg(ui::alpha::Selection * more));
        c.line(D2D1::Point2F(x, box.top + 14 * s), D2D1::Point2F(x, box.bottom - 14 * s), t.on && !style.clarity ? c.accent(.45f) : c.fg(.14f), 1.f);
        ui::chevron(c, x + arrow / 2, cy, true, c.fg(.55f + .4f * more));
    }
    RECT label{(LONG)box.left + px(48), (LONG)box.top + px(10), (LONG)(box.right - arrow) - px(8), (LONG)cy + px(2)};
    RECT state{(LONG)box.left + px(48), (LONG)cy, (LONG)(box.right - arrow) - px(8), (LONG)box.bottom - px(8)};
    c.text(t.label, label, ui::font::Paragraph, DWRITE_FONT_WEIGHT_MEDIUM, t.available ? c.fg(.95f) : c.fg(.4f));
    c.text(t.state, state, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL,
           t.on && !style.clarity ? c.accent(.9f) : c.fg(t.available ? ui::alpha::TextDim : .3f));
}
static void drawQuick(ID2D1RenderTarget* rt, const RECT& r) {
    ui::Canvas c{rt, device.write, style};
    float s = style.s;
    bool displayPage = page != PageQuick; // a page with a back arrow in its header
    RECT title{displayPage ? px(52) : px(16), 0, r.right - px(16) - px(70), px(52)};
    c.text(page == PageBluetooth ? std::wstring(L"Bluetooth") : displayPage ? tr::pick(L"Display", L"Экран") : tr::pick(L"Quick settings", L"Быстрые настройки"), title, ui::font::Heading, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg()); // the header of every tray popup
    if (batteryPercent >= 0 && !displayPage) {
        RECT battery{r.right - px(16) - px(70), 0, r.right - px(16), px(52)};
        c.text(std::to_wstring(batteryPercent) + L" %", battery, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim), DWRITE_TEXT_ALIGNMENT_TRAILING);
    }
    ui::divider(c, 0, (float)r.right, (float)px(52));
    ui::FadeLayers fades(rt);
    bool clipped = false; // a scrolled page: its rows stay under the header
    for (size_t i = 0; i < items.size(); ++i) {
        const auto& item = items[i];
        if (clipped) rt->PopAxisAlignedClip();
        clipped = false;
        rowFade(fades, groupAmount(item), 8 * s);
        if (pageScrollMax > 0 && item.id != PageBack) {
            rt->PushAxisAlignedClip(D2D1::RectF(0, (float)px(52) + 1, (float)r.right, (float)r.bottom), D2D1_ANTIALIAS_MODE_ALIASED);
            clipped = true;
        }
        float held = press.of(item.id);
        auto box = ui::pressedBox(render::rect(item.box), held, s);
        float amount = i < hot.size() ? hot[i] : 0.f;
        float cy = (box.top + box.bottom) / 2;
        if (item.id == VolumeMute) {
            if (amount > .01f) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Selection * amount));
            ui::pressShade(c, box, ui::radius::Base, held);
            glyph(c, muted ? VolumeMute : VolumeSlider, (box.left + box.right) / 2, cy, 9 * s, muted ? c.fg(.5f) : c.fg(.9f));
        } else if (item.id == VolumeSlider || item.id == BrightnessSlider) {
            bool isVolume = item.id == VolumeSlider;
            float value = isVolume ? volume : brightness.load() / 100.f;
            RECT row = item.box;
            auto track = sliderTrack(row);
            ui::SliderState state;
            state.hot = amount;
            state.pressed = dragging == item.id ? 1.f : 0.f;
            state.muted = isVolume && muted ? 1.f : 0.f;
            state.disabled = isVolume && !volumeLoaded; // the worker has not read the level yet
            if (!isVolume) { // the brightness row has no mute button: its glyph sits where the button is
                glyph(c, BrightnessSlider, (float)px(12) + px(18), cy, 9 * s, c.fg(.9f));
            }
            ui::slider(c, render::rect(track), value, state);
            RECT percent{row.right - px(88), row.top, row.right - px(42), row.bottom};
            c.text(state.disabled ? std::wstring(L"…") : std::to_wstring((int)lroundf(value * 100)) + L" %", percent, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim), DWRITE_TEXT_ALIGNMENT_TRAILING);
        } else if (item.id >= TileWifi && item.id < TileWifi + TileCount) {
            if (item.id != tileDragging) {
                auto glide = slide.find(item.id);
                auto slot = render::rect(item.box);
                auto shifted = glide == slide.end() ? slot : D2D1::RectF(slot.left + glide->second.x, slot.top + glide->second.y, slot.right + glide->second.x, slot.bottom + glide->second.y);
                drawTile(c, item.id, shifted, amount, held);
            } // the dragged one is drawn last, over the others
        } else if (item.id >= DeviceBase && item.id < DeviceBase + MaxDevices) {
            int index = item.id - DeviceBase;
            battery::Device d;
            {
                std::lock_guard<std::mutex> lock(deviceMutex);
                if (index < (int)deviceList.size()) d = deviceList[index];
            }
            if (index == 0) { // the card behind every row, as quiet as the tiles
                auto card = D2D1::RectF((float)item.box.left, (float)item.box.top - px(6), (float)item.box.right, (float)item.box.top + deviceRows * px(DeviceRowHeight) + px(6));
                c.fill(card, ui::radius::Button, c.fg(.06f));
                c.stroke(card, ui::radius::Button, c.fg(.07f));
            }
            bool stale = d.ageSeconds > 0;
            float fade = stale ? .55f : 1.f;
            bool low = d.percent >= 0 && d.percent <= 20 && d.charging != 1;
            auto tone = low ? render::color(style.warning, fade) : c.accent(fade);
            if (iconFontPresent(c.write)) {
                wchar_t code = d.kind == battery::Kind::Keyboard ? 0xE765 : d.kind == battery::Kind::Mouse ? 0xE962 : d.kind == battery::Kind::Gamepad ? 0xE7FC : d.kind == battery::Kind::Headset ? 0xE95B : 0xE772;
                RECT iconBox{item.box.left + px(10), item.box.top, item.box.left + px(38), item.box.bottom};
                render::text(c.rt, c.write, std::wstring(1, code), iconBox, L"Segoe Fluent Icons", 16 * s, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.8f * fade), DWRITE_TEXT_ALIGNMENT_CENTER);
            }
            RECT percentBox{item.box.right - px(56), item.box.top, item.box.right - px(12), item.box.bottom};
            c.text(d.percent >= 0 ? std::to_wstring(d.percent) + L" %" : std::wstring(L"?"), percentBox, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, low ? tone : c.fg(.85f * fade), DWRITE_TEXT_ALIGNMENT_TRAILING);
            float barRight = (float)item.box.right - px(58), barLeft = barRight - 40 * s, mid = cy; // a short bar: the name gets the room
            c.fill(D2D1::RectF(barLeft, mid - 3 * s, barRight, mid + 3 * s), 3, c.fg(.14f * fade));
            if (d.percent > 0) c.fill(D2D1::RectF(barLeft, mid - 3 * s, barLeft + (barRight - barLeft) * std::min(100, d.percent) / 100.f, mid + 3 * s), 3, tone);
            if (d.charging == 1 && iconFontPresent(c.write)) {
                RECT boltBox{(LONG)barLeft - px(18), item.box.top, (LONG)barLeft - px(2), item.box.bottom};
                render::text(c.rt, c.write, std::wstring(1, (wchar_t)0xE945), boltBox, L"Segoe Fluent Icons", 11 * s, DWRITE_FONT_WEIGHT_NORMAL, tone, DWRITE_TEXT_ALIGNMENT_CENTER);
            }
            std::wstring label = d.name;
            for (const wchar_t* tail : {L" Hands-Free AG Audio", L" Hands-Free AG", L" Hands-Free"}) { // the profile Windows appends: it only crowds the name out
                size_t n = wcslen(tail);
                if (label.size() > n && !_wcsicmp(label.c_str() + label.size() - n, tail)) {
                    label.resize(label.size() - n);
                    break;
                }
            }
            if (stale) { // the device sleeps: its last value, and how old it is
                long long minutes = d.ageSeconds / 60;
                std::wstring age = minutes < 60 ? std::to_wstring(std::max(1LL, minutes)) + tr::pick(L" min", L" мин")
                                   : minutes < 24 * 60 ? std::to_wstring(minutes / 60) + tr::pick(L" h", L" ч")
                                                       : std::to_wstring(minutes / (24 * 60)) + tr::pick(L" d", L" дн");
                label += L"  ·  " + age;
            }
            RECT nameBox{item.box.left + px(44), item.box.top, (LONG)barLeft - px(d.charging == 1 ? 22 : 8), item.box.bottom};
            c.text(label, nameBox, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.9f * fade));
        } else if (item.id == VolumeDevice) {
            if (amount > .01f) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Selection * amount));

            ui::pressShade(c, box, ui::radius::Base, held);
            ui::chevron(c, (box.left + box.right) / 2, cy, true, c.fg(.55f + .4f * amount));
        } else if (item.id >= SectionTitle && item.id < SectionTitle + 8) {
            static const wchar_t* en[] = {L"Monitors", L"Night light", L"Colour filter"};
            static const wchar_t* ru[] = {L"Мониторы", L"Ночной свет", L"Цветовой фильтр"};
            int block = std::min(item.id - SectionTitle, 2);
            c.text(tr::pick(en[block], ru[block]), item.box, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg(ui::alpha::TextDim));
        } else if (isFilterChoice(item.id)) {
            bool chosen = colorFilter == item.id - FilterChoice;
            c.fill(box, ui::radius::Base, chosen ? c.accent(.20f + .10f * amount) : c.fg(.06f + .06f * amount));
            if (chosen) c.stroke(box, ui::radius::Base, c.accent(.55f), 1.f);
            ui::pressShade(c, box, ui::radius::Base, held);
            RECT label{(LONG)box.left, (LONG)box.top, (LONG)box.right, (LONG)box.bottom};
            c.text(filterLabel(item.id - FilterChoice), label, ui::font::Text, chosen ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                   chosen ? c.accent() : c.fg(.9f), DWRITE_TEXT_ALIGNMENT_CENTER);
        } else if (item.id == NightCard) {
            c.fill(render::rect(item.box), ui::radius::Card, c.fg(.06f));
            c.stroke(render::rect(item.box), ui::radius::Card, c.fg(.07f));
        } else if (item.id == NightSwitch) {
            if (amount > .01f) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Selection * amount));
            ui::pressShade(c, box, ui::radius::Base, held);
            RECT label{(LONG)box.left + px(12), (LONG)box.top, (LONG)box.right - px(64), (LONG)box.bottom};
            c.text(nightOn ? tr::pick(L"On", L"Включён") : tr::pick(L"Off", L"Выключен"), label, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.95f));
            float th = 20 * s, tw = 36 * s;
            ui::State state;
            state.hot = amount;
            ui::toggle(c, D2D1::RectF(box.right - px(12) - tw, cy - th / 2, box.right - px(12), cy + th / 2), nightOn, state);
        } else if (item.id == NightWarmth) {
            RECT row = item.box;
            glyph(c, TileNight, (float)row.left + px(26), cy, 8 * s, nightOn ? c.accent() : c.fg(.9f)); // the warmth of the light
            ui::SliderState state;
            state.hot = amount;
            state.pressed = dragging == item.id ? 1.f : 0.f;
            state.muted = nightOn ? 0.f : .6f; // off: the warmth is kept for the next time, drawn quieter
            ui::slider(c, render::rect(sliderTrack(row)), quick::warmthOfKelvin(nightTemp), state);
            RECT value{row.right - px(84), row.top, row.right - px(16), row.bottom};
            c.text(std::to_wstring(nightTemp) + L" K", value, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim), DWRITE_TEXT_ALIGNMENT_TRAILING);
        } else if (isScreenCard(item.id)) {
            Screen one;
            {
                std::lock_guard<std::mutex> lock(screenMutex);
                int index = item.id - ScreenCard;
                if (index >= (int)screens.size()) continue;
                one = screens[index];
            }
            auto card = render::rect(item.box);
            c.fill(card, ui::radius::Card, c.fg(.06f));
            c.stroke(card, ui::radius::Card, c.fg(.07f));
            float d = 24 * s, bx = card.left + px(12), by = card.top + px(10); // the number in a small round badge
            auto badge = D2D1::RectF(bx, by, bx + d, by + d);
            c.fill(badge, d / 2 / s, one.primary ? c.accent(.22f) : c.fg(.10f));
            RECT digits{(LONG)badge.left, (LONG)badge.top, (LONG)badge.right, (LONG)badge.bottom};
            c.text(one.number ? std::to_wstring(one.number) : std::wstring(L"·"), digits, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, one.primary ? c.accent() : c.fg(.9f),
                   DWRITE_TEXT_ALIGNMENT_CENTER);
            std::wstring mark = one.primary ? tr::pick(L"Primary", L"Основной") : L"";
            float markWidth = mark.empty() ? 0.f : ui::measure(c.write, mark, style.face, ui::font::Caption * s) + px(4);
            RECT name{(LONG)badge.right + px(8), (LONG)badge.top - px(2), (LONG)(card.right - px(12) - markWidth - px(8)), (LONG)badge.bottom + px(2)};
            c.text(one.name, name, ui::font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg(.95f));
            if (!mark.empty()) {
                RECT where{(LONG)(card.right - px(12) - markWidth), name.top, (LONG)card.right - px(12), name.bottom};
                c.text(mark, where, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.accent(.95f), DWRITE_TEXT_ALIGNMENT_TRAILING);
            }
        } else if (isScreenOption(item.id)) {
            int kind = item.id - item.id % 20, index = item.id - kind; // ScreenResolution / ScreenScale / ScreenTurn, and the screen
            Screen one;
            if (!screenAt(index, one)) continue;
            bool usable = kind == ScreenResolution ? one.sizes.size() > 1 : kind == ScreenRate ? quick::screens::ratesAt(one.modes, one.size).size() > 1 : true;
            if (usable && amount > .01f) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Selection * amount));
            if (usable) ui::pressShade(c, box, ui::radius::Base, held);
            std::wstring label = kind == ScreenResolution ? tr::pick(L"Resolution", L"Разрешение") : kind == ScreenRate ? tr::pick(L"Refresh rate", L"Частота") : kind == ScreenScale ? tr::pick(L"Scale", L"Масштаб") : tr::pick(L"Orientation", L"Ориентация");
            std::wstring value = kind == ScreenResolution ? screenSizeText(quick::screens::rotatedSize(one.size, 0, one.orientation))
                                 : kind == ScreenRate     ? (one.hz > 1 ? std::to_wstring(one.hz) + tr::pick(L" Hz", L" Гц") : std::wstring(L"—"))
                                 : kind == ScreenScale    ? (one.scaleKnown ? std::to_wstring(quick::screens::scalePercent(one.scaleMin, one.scaleNow)) + L" %" : tr::pick(L"In Windows settings", L"В настройках Windows"))
                                                          : turnName(one.orientation);
            RECT left{(LONG)box.left + px(12), (LONG)box.top, (LONG)box.right - px(32), (LONG)box.bottom};
            c.text(label, left, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
            c.text(value, left, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(usable ? .95f : .6f), DWRITE_TEXT_ALIGNMENT_TRAILING);
            if (usable) ui::chevron(c, box.right - px(16), cy, true, c.fg(.55f + .4f * amount));
        } else if (isScreenHdr(item.id)) {
            Screen one;
            if (!screenAt(item.id - ScreenHdr, one)) continue;
            if (amount > .01f) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Selection * amount));
            ui::pressShade(c, box, ui::radius::Base, held);
            RECT left{(LONG)box.left + px(12), (LONG)box.top, (LONG)box.right - px(64), (LONG)box.bottom};
            c.text(L"HDR", left, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
            float th = 18 * s, tw = 32 * s;
            ui::State state;
            state.hot = amount;
            ui::toggle(c, D2D1::RectF(box.right - px(12) - tw, cy - th / 2, box.right - px(12), cy + th / 2), one.hdrOn, state);
        } else if (isScreenSdr(item.id)) {
            int value = screenSdr(item.id - ScreenSdr);
            RECT row = item.box;
            RECT left{row.left + px(12), row.top, row.left + px(128), row.bottom};
            c.text(tr::pick(L"SDR brightness", L"Яркость SDR"), left, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
            ui::SliderState state;
            state.hot = amount;
            state.pressed = dragging == item.id ? 1.f : 0.f;
            ui::slider(c, render::rect(pageTrack(item.id, row)), std::max(0, value) / 100.f, state);
            RECT percent{row.right - px(68), row.top, row.right - px(16), row.bottom};
            c.text(std::to_wstring(std::max(0, value)), percent, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim), DWRITE_TEXT_ALIGNMENT_TRAILING);
        } else if (isScreenNight(item.id)) {
            bool canWarm = false;
            auto night = screenNight(item.id - ScreenNight, &canWarm);
            if (amount > .01f) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Selection * amount));
            ui::pressShade(c, box, ui::radius::Base, held);
            RECT left{(LONG)box.left + px(12), (LONG)box.top, (LONG)box.right - px(64), (LONG)box.bottom};
            c.text(tr::pick(L"Night light", L"Ночной свет"), left, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
            if (night.on && nightlight::wholeDesktop()) // a monitor's own ramp cannot be used (HDR, refused): Windows' effect over every screen
                c.text(tr::pick(L"all screens", L"на всех экранах"), left, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f), DWRITE_TEXT_ALIGNMENT_TRAILING);
            float th = 18 * s, tw = 32 * s;
            ui::State state;
            state.hot = amount;
            ui::toggle(c, D2D1::RectF(box.right - px(12) - tw, cy - th / 2, box.right - px(12), cy + th / 2), night.on, state);
        } else if (isScreenWarm(item.id)) {
            auto night = screenNight(item.id - ScreenWarm);
            RECT row = item.box;
            glyph(c, TileNight, (float)row.left + px(26), cy, 8 * s, c.accent());
            ui::SliderState state;
            state.hot = amount;
            state.pressed = dragging == item.id ? 1.f : 0.f;
            ui::slider(c, render::rect(pageTrack(item.id, row)), quick::warmthOfKelvin(night.kelvin), state);
            RECT value{row.right - px(84), row.top, row.right - px(16), row.bottom};
            c.text(std::to_wstring(night.kelvin) + L" K", value, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim), DWRITE_TEXT_ALIGNMENT_TRAILING);
        } else if (item.id == FilterHint) {
            c.paragraph(tr::pick(L"With HDR on, Windows may apply a filter to some screens only.", L"При включённом HDR Windows может применить фильтр не ко всем экранам."), item.box,
                        ui::font::Caption, c.fg(ui::alpha::TextDim));
        } else if (item.id == ConfirmCard) {
            auto card = render::rect(item.box);
            c.fill(card, ui::radius::Card, c.accent(.14f));
            c.stroke(card, ui::radius::Card, c.accent(.55f));
            int left = std::max(0, (int)std::ceil((pendingMode.deadline - nowMs()) / 1000.0));
            RECT line{item.box.left + px(12), item.box.top + px(8), item.box.right - px(12), item.box.top + px(36)};
            c.text(tr::pick(L"Keep these display settings?", L"Оставить эти параметры экрана?"), line, ui::font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg());
            c.text(std::to_wstring(left) + tr::pick(L" s", L" с"), line, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim), DWRITE_TEXT_ALIGNMENT_TRAILING);
        } else if (item.id == ConfirmKeep || item.id == ConfirmRevert) {
            ui::State state;
            state.hot = amount;
            state.pressed = held;
            ui::button(c, box, item.id == ConfirmKeep ? tr::pick(L"Keep", L"Оставить") : tr::pick(L"Revert", L"Вернуть"), item.id == ConfirmKeep ? ui::Kind::Primary : ui::Kind::Normal, state);
        } else if (isScreenSlider(item.id)) {
            int value = screenBrightness(item.id - ScreenSlider);
            RECT row = item.box;
            if (value == BrightnessNone) { // nothing answers for this monitor: a quiet line instead of a slider
                RECT line{row.left + px(16), row.top, row.right - px(16), row.bottom};
                c.text(tr::pick(L"Brightness unavailable", L"Яркость недоступна"), line, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
            } else {
                glyph(c, BrightnessSlider, (float)row.left + px(26), cy, 8 * s, c.fg(value < 0 ? ui::alpha::TextDim : .9f));
                if (value < 0) { // still reading (DDC/CI takes up to a few hundred ms): the bare track, no knob that would
                                 // stand at 0 and then jump to the real value
                    auto track = render::rect(sliderTrack(row));
                    c.fill(track, (track.bottom - track.top) / 2.f / s, c.fg(ui::alpha::Selection * ui::alpha::TextDim));
                } else {
                    ui::SliderState state;
                    state.hot = amount;
                    state.pressed = dragging == item.id ? 1.f : 0.f;
                    ui::slider(c, render::rect(sliderTrack(row)), value / 100.f, state);
                }
                RECT percent{row.right - px(84), row.top, row.right - px(16), row.bottom};
                c.text(value < 0 ? std::wstring(L"…") : std::to_wstring(value) + L" %", percent, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim),
                       DWRITE_TEXT_ALIGNMENT_TRAILING);
            }
        } else if (item.id == PageBack) {
            if (amount > .01f) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Selection * amount));
            ui::pressShade(c, box, ui::radius::Base, held);
            ui::icons::draw(c, ui::icons::Back, box, c.fg(.9f), L"←");
        } else if (item.id == Customize) {
            if (amount > .01f) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Selection * amount));
            ui::pressShade(c, box, ui::radius::Base, held);
            glyph(c, Customize, (box.left + box.right) / 2, cy, 9 * s, c.fg(.55f + .4f * amount));
        } else if (isBtDevice(item.id)) {
            size_t index = (size_t)(item.id - BtDevice);
            if (index >= btNow.devices.size()) continue;
            const auto& d = btNow.devices[index];
            bool pressable = bt::canToggle(d), russian = tr::russian();
            if (pressable && amount > .01f) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Selection * amount));
            if (pressable) ui::pressShade(c, box, ui::radius::Base, held);
            wchar_t code = d.kind == bt::Kind::Headphones ? 0xE7F6 : d.kind == bt::Kind::Speaker ? 0xE7F5 : d.kind == bt::Kind::Mouse ? 0xE962
                         : d.kind == bt::Kind::Keyboard ? 0xE765 : d.kind == bt::Kind::Gamepad ? 0xE7FC : d.kind == bt::Kind::Phone ? 0xE8EA
                         : d.kind == bt::Kind::Computer ? 0xE7F8 : 0xE702;
            ui::icons::draw(c, code, D2D1::RectF(box.left, box.top, box.left + px(44), box.bottom), c.fg(.85f), L"•");
            std::wstring action = bt::actionText(d, russian);
            float actionWidth = action.empty() ? 0.f : ui::measure(c.write, action, style.face, ui::font::Caption * s) + px(8);
            RECT name{(LONG)box.left + px(44), (LONG)box.top + px(7), (LONG)(box.right - px(12) - actionWidth), (LONG)cy + px(2)};
            RECT state{(LONG)box.left + px(44), (LONG)cy, (LONG)(box.right - px(12) - actionWidth), (LONG)box.bottom - px(7)};
            c.text(d.name, name, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.95f));
            auto tone = d.attempt == bt::Attempt::Failed ? render::color(style.danger) : d.connected && d.attempt == bt::Attempt::None ? c.accent(.95f) : c.fg(ui::alpha::TextDim);
            c.text(bt::stateText(d, russian), state, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, tone);
            if (!action.empty()) {
                RECT where{(LONG)box.left, (LONG)box.top, (LONG)box.right - px(12), (LONG)box.bottom};
                c.text(action, where, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM, c.accent(lerp(.85f, 1.f, amount)), DWRITE_TEXT_ALIGNMENT_TRAILING);
            }
        } else if (item.id == BtEmpty) {
            auto empty = bt::emptyOf(btNow.loaded, btNow.adapter, btNow.radioOn, btNow.devices.size());
            if (empty != bt::Empty::Loading) ui::icons::emptyState(c, item.box, 0xE702, bt::emptyText(empty, tr::russian())); // E702: Bluetooth
        } else if (item.id == BtAdd) {
            ui::divider(c, 0, (float)r.right, (float)item.box.top);
            ui::pressShade(c, box, ui::radius::Base, held);
            c.text(tr::pick(L"Add device", L"Добавить устройство"), item.box, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM, c.accent(lerp(ui::alpha::TextDim, 1.f, amount)),
                   DWRITE_TEXT_ALIGNMENT_CENTER);
        } else if (item.id == DisplaySettings) {
            ui::divider(c, 0, (float)r.right, (float)item.box.top);
            ui::pressShade(c, box, ui::radius::Base, held);
            c.text(tr::pick(L"Windows display settings", L"Настройки экрана Windows"), item.box, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM,
                   c.accent(lerp(ui::alpha::TextDim, 1.f, amount)), DWRITE_TEXT_ALIGNMENT_CENTER);
        } else if (item.id == OpenSettings) {
            ui::divider(c, 0, (float)r.right, (float)item.box.top);
            ui::pressShade(c, box, ui::radius::Base, held);
            c.text(tr::get(tr::OpenWindowsSettings), item.box, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM, c.accent(lerp(ui::alpha::TextDim, 1.f, amount)),
                   DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    }
    if (clipped) rt->PopAxisAlignedClip();
    fades.end();
    if (keyed && selected >= 0 && selected < (int)items.size()) ui::focusRing(c, render::rect(items[selected].box), ui::radius::Base);
    if (int at = tileDragging ? indexOfId(tileDragging) : -1; at >= 0) { // the tile follows the pointer, a little lifted
        auto slot = render::rect(items[at].box);
        float dx = dragAt.x - pressAt.x - slot.left, dy = dragAt.y - pressAt.y - slot.top; // pressAt: where the tile was grabbed, relative to it
        rt->SetTransform(D2D1::Matrix3x2F::Translation(dx, dy));
        rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), .92f, nullptr,
                                            D2D1_LAYER_OPTIONS_INITIALIZE_FOR_CLEARTYPE), nullptr);
        drawTile(c, tileDragging, slot, 1.f);
        rt->PopLayer();
        rt->SetTransform(D2D1::Matrix3x2F::Identity());
    }
}
// The calendar speaks the Windows region, like the date on the panel (both used to differ when the interface language and the region did).
static std::wstring monthName(int month, bool abbreviated = false) {
    wchar_t text[64]{};
    GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, (abbreviated ? LOCALE_SABBREVMONTHNAME1 : LOCALE_SMONTHNAME1) + month - 1, text, 64);
    return text;
}
static std::wstring weekdayName(int mondayBased) { // 0 = Monday
    wchar_t text[64]{};
    GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SABBREVDAYNAME1 + mondayBased, text, 64);
    return text;
}
static int firstDayOfWeek() {
    DWORD value = 0;
    if (!GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_IFIRSTDAYOFWEEK | LOCALE_RETURN_NUMBER, (LPWSTR)&value, sizeof(value) / sizeof(wchar_t)))
        return 0;
    return (int)value; // 0 = Monday
}
// Media buttons: the system icon font when present (previous, play or pause, next), else plain symbols.
static void drawMediaGlyph(const ui::Canvas& c, int id, float cx, float cy, float r, D2D1_COLOR_F ink, bool playing) {
    wchar_t fluent = id == MediaPrevious ? 0xE892 : id == MediaNext ? 0xE893 : playing ? 0xE769 : 0xE768;
    const wchar_t* plain = id == MediaPrevious ? L"⏮" : id == MediaNext ? L"⏭" : playing ? L"⏸" : L"▶";
    bool fluentFont = iconFontPresent(c.write);
    RECT box{(LONG)lroundf(cx - r * 1.6f), (LONG)lroundf(cy - r * 1.6f), (LONG)lroundf(cx + r * 1.6f), (LONG)lroundf(cy + r * 1.6f)};
    render::text(c.rt, c.write, fluentFont ? std::wstring(1, fluent) : std::wstring(plain), box, fluentFont ? L"Segoe Fluent Icons" : L"Segoe UI Symbol",
                 r * 1.9f, DWRITE_FONT_WEIGHT_NORMAL, ink, DWRITE_TEXT_ALIGNMENT_CENTER);
}
// The player: cover, title, artist and program (no card behind them: the window is the card); the buttons and the seek bar are items of their own.
static void drawMediaCard(const ui::Canvas& c, const D2D1_RECT_F& box) {
    float s = style.s, side = box.bottom - box.top;
    auto cover = D2D1::RectF(box.left, box.top, box.left + side, box.top + side);
    bool drawn = false;
    if (mediaNow.artWidth > 0 && (int)mediaNow.art.size() == mediaNow.artWidth * mediaNow.artHeight) {
        ID2D1Bitmap* bitmap = nullptr;
        D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        if (SUCCEEDED(c.rt->CreateBitmap(D2D1::SizeU((UINT32)mediaNow.artWidth, (UINT32)mediaNow.artHeight), mediaNow.art.data(), (UINT32)mediaNow.artWidth * 4, props, &bitmap)) && bitmap) {
            float w = (float)mediaNow.artWidth, h = (float)mediaNow.artHeight, k = std::min(side / w, side / h); // the whole picture, centred
            auto fit = D2D1::RectF((cover.left + cover.right - w * k) / 2, (cover.top + cover.bottom - h * k) / 2, (cover.left + cover.right + w * k) / 2, (cover.top + cover.bottom + h * k) / 2);
            c.rt->DrawBitmap(bitmap, fit, 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            bitmap->Release();
            drawn = true;
        }
    }
    if (!drawn) {
        c.fill(cover, ui::radius::Card, c.fg(.08f));
        RECT note{(LONG)cover.left, (LONG)cover.top, (LONG)cover.right, (LONG)cover.bottom}; // no cover: a note, not a pause sign
        render::text(c.rt, c.write, L"♪", note, L"Segoe UI Symbol", 30 * s, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.45f), DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    float textLeft = cover.right + ui::space::Medium * s, textRight = box.right - 3 * 34 * s - 8 * s, top = box.top;
    RECT title{(LONG)textLeft, (LONG)(top + 4 * s), (LONG)textRight, (LONG)(top + 28 * s)};
    RECT artist{(LONG)textLeft, (LONG)(top + 28 * s), (LONG)textRight, (LONG)(top + 48 * s)};
    c.text(!mediaNow.present() ? (mediaRead ? std::wstring(tr::pick(L"Nothing is playing", L"Ничего не играет")) : std::wstring()) : mediaNow.title.empty() ? mediaNow.app : mediaNow.title, title, ui::font::Heading, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg());
    c.text(mediaNow.artist, artist, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
}
static uint64_t nowStamp() {
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    return ((uint64_t)now.dwHighDateTime << 32) | now.dwLowDateTime;
}
// The seek bar: a track with the played part and a knob (grows under the pointer and while dragged), the times under its ends.
static void drawMediaSeek(const ui::Canvas& c, const D2D1_RECT_F& box, float amount) {
    float s = style.s, cy = (box.top + box.bottom) / 2, grow = std::max(amount, seekDragging ? 1.f : 0.f);
    float done = seekDragging ? seekFraction : media::progress(mediaNow, nowStamp());
    float h = (3.f + 2.f * grow) * s;
    auto track = D2D1::RectF(box.left, cy - h / 2, box.right, cy + h / 2);
    c.fill(track, 2, c.fg(.12f));
    if (mediaNow.duration > 0) {
        float x = track.left + (track.right - track.left) * done;
        c.fill(D2D1::RectF(track.left, track.top, x, track.bottom), 2, c.accent());
        float r = (3.f + 3.f * grow) * s;
        c.fill(D2D1::RectF(x - r, cy - r, x + r, cy + r), r / s, c.accent());
    }
    double shown = seekDragging ? seekFraction * mediaNow.duration : media::positionAt(mediaNow, nowStamp());
    RECT left{(LONG)box.left, (LONG)(box.bottom - 2 * s), (LONG)(box.left + 80 * s), (LONG)(box.bottom + 16 * s)};
    RECT right{(LONG)(box.right - 80 * s), left.top, (LONG)box.right, left.bottom};
    if (mediaNow.duration > 0) {
        c.text(media::timeText(shown), left, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
        c.text(media::timeText(mediaNow.duration), right, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim), DWRITE_TEXT_ALIGNMENT_TRAILING);
    }
}
static void drawCenter(ID2D1RenderTarget* rt, const RECT& r) {
    ui::Canvas c{rt, device.write, style};
    float s = style.s;
    SYSTEMTIME today;
    GetLocalTime(&today);
    int first = firstDayOfWeek();
    auto cells = quick::cal::grid(calendarYear, calendarMonth, first);
    ui::FadeLayers fades(rt);
    for (size_t i = 0; i < items.size(); ++i) {
        const auto& item = items[i];
        rowFade(fades, groupAmount(item), 8 * s, leaveAmount(item), (float)(item.box.right - item.box.left));
        float held = press.of(item.id);
        auto box = ui::pressedBox(render::rect(item.box), held, s);
        float amount = i < hot.size() ? hot[i] : 0.f;
        float cy = (box.top + box.bottom) / 2;
        if (item.id == MediaSeek) {
            drawMediaSeek(c, render::rect(item.box), amount);
        } else if (item.id == MediaCard) {
            drawMediaCard(c, box);
        } else if (item.id == MediaPrevious || item.id == MediaPlay || item.id == MediaNext) {
            bool usable = item.id == MediaPlay ? mediaNow.canPlayPause : item.id == MediaPrevious ? mediaNow.canPrevious : mediaNow.canNext;
            auto pill = D2D1::RectF(box.left + 3 * s, box.top, box.right - 3 * s, box.bottom); // a gap between neighbours, or their pills run together
            if (usable) c.fill(pill, ui::radius::Base, c.fg(.06f + (ui::alpha::Selection - .06f) * amount)); // a resting pill, so the press shows
            if (usable) ui::pressShade(c, pill, ui::radius::Base, held);
            drawMediaGlyph(c, item.id, (box.left + box.right) / 2, cy, 9 * s * (box.right - box.left) / (float)(item.box.right - item.box.left), c.fg(usable ? .95f : .3f), mediaNow.playing());
        } else if (item.id == Prev || item.id == Next) {
            if (amount > .01f) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Selection * amount));
            ui::pressShade(c, box, ui::radius::Base, held);
            ui::chevron(c, (box.left + box.right) / 2, cy, item.id == Next, c.fg(.85f));
        } else if (item.id == MonthTitle) {
            std::wstring title = monthName(calendarMonth) + L" " + std::to_wstring(calendarYear);
            if (!title.empty()) title[0] = (wchar_t)towupper(title[0]);
            c.text(title, item.box, ui::font::Heading, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg(.7f + .3f * amount), DWRITE_TEXT_ALIGNMENT_CENTER);
        } else if (item.id >= DayBase && item.id < DayBase + 42) {
            int index = item.id - DayBase;
            const auto& cell = cells[index];
            if (index < 7) { // weekday names above the first row
                RECT head{item.box.left, item.box.top - px(24), item.box.right, item.box.top};
                c.text(weekdayName((first + index) % 7), head, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM, c.fg(.5f), DWRITE_TEXT_ALIGNMENT_CENTER);
            }
            bool isToday = cell.year == today.wYear && cell.month == today.wMonth && cell.day == today.wDay;
            float d = std::min((float)(item.box.right - item.box.left), (float)(item.box.bottom - item.box.top)) - 4 * s, cx = (box.left + box.right) / 2;
            auto dot = ui::pressedBox(D2D1::RectF(cx - d / 2, cy - d / 2, cx + d / 2, cy + d / 2), held, s);
            if (isToday) c.fill(dot, d / 2 / s, c.accent(.95f)); // the days only show the month: no hover, no selection
            auto ink = isToday ? (style.clarity ? c.onAccent() : render::color(style.bg)) : cell.inMonth ? c.fg(.95f) : c.fg(.3f);
            c.text(std::to_wstring(cell.day), item.box, ui::font::Text, isToday ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL, ink, DWRITE_TEXT_ALIGNMENT_CENTER);
        } else if (item.id == ClearAll) {
            ui::State state;
            state.hot = amount;
            state.disabled = notices.empty();
            state.pressed = held;
            ui::button(c, box, tr::pick(L"Clear all", L"Очистить"), ui::Kind::Normal, state);
        } else if (item.id == DndToggle) {
            if (amount > .01f) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Selection * amount));
            ui::pressShade(c, box, ui::radius::Base, held);
            RECT label{item.box.left + px(10), item.box.top, item.box.right - px(50), item.box.bottom};
            c.text(tr::pick(L"Do not disturb", L"Не беспокоить"), label, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.9f));
            float th = 18 * s, tw = 32 * s;
            ui::State state;
            state.hot = amount;
            ui::toggle(c, D2D1::RectF(box.right - px(8) - tw, cy - th / 2, box.right - px(8), cy + th / 2), dndOn, state);
        } else if (item.id >= NoticeBase && item.id < NoticeClose) {
            int index = scrollFirst + item.id - NoticeBase;
            if (index >= (int)notices.size()) continue;
            const auto& n = notices[index];
            auto card = D2D1::RectF(box.left, box.top + px(3), box.right, box.bottom - px(3));
            c.fill(card, ui::radius::Base, c.fg(.05f)); // a record, not a button: only its cross reacts
            RECT appLine{(LONG)card.left + px(12), (LONG)card.top + px(8), (LONG)card.right - px(90), (LONG)card.top + px(26)};
            c.text(quick::prettyApp(n.app), appLine, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM, c.accent(.9f));
            RECT age{(LONG)card.right - px(100), (LONG)card.top + px(8), (LONG)card.right - px(36), (LONG)card.top + px(26)};
            c.text(quick::ageText(fileTimeNow(), n.time, tr::russian()), age, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.5f), DWRITE_TEXT_ALIGNMENT_TRAILING);
            RECT titleLine{(LONG)card.left + px(12), (LONG)card.top + px(25), (LONG)card.right - px(12), (LONG)card.top + px(44)};
            c.text(n.title, titleLine, ui::font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg());
            RECT body{(LONG)card.left + px(12), (LONG)card.top + px(44), (LONG)card.right - px(12), (LONG)card.bottom - px(4)};
            rt->PushAxisAlignedClip(render::rect(body), D2D1_ANTIALIAS_MODE_ALIASED);
            c.paragraph(n.text, body, ui::font::Caption, c.fg(.7f));
            rt->PopAxisAlignedClip();
        } else if (item.id >= NoticeClose) {
            int index = item.id - NoticeClose;
            int row = indexOfId(NoticeBase + index);
            float rowHot = row >= 0 && row < (int)hot.size() ? hot[row] : 0.f;
            float visible = std::max(rowHot, amount);
            if (visible > .02f) {
                if (amount > .01f) c.fill(box, ui::radius::Base, c.fg(.12f * amount));
                ui::pressShade(c, box, ui::radius::Base, held);
                float h = 4 * s, cx = (box.left + box.right) / 2;
                c.line(Pt{cx - h, cy - h}, Pt{cx + h, cy + h}, c.fg(.8f * visible), 1.5f * s);
                c.line(Pt{cx + h, cy - h}, Pt{cx - h, cy + h}, c.fg(.8f * visible), 1.5f * s);
            }
        }
    }
    fades.end();
    if (mode == 3) return;
    if (notices.empty() && !items.empty()) {
        int top = items.back().box.bottom + px(4);
        RECT line{px(16), top, r.right - px(16), top + px(64)};
        bool historyOff = GetPrivateProfileIntW(L"notifications", L"keepHistory", 1, configPath.c_str()) == 0;
        ui::icons::emptyState(c, line, 0xE7ED,
                              historyOff ? tr::pick(L"History is off in Privacy", L"История выключена в «Приватности»") : tr::pick(L"No notifications", L"Нет уведомлений"));
    }
    int listTop = 0;
    for (auto& item : items)
        if (item.id == DndToggle) listTop = item.box.top - px(4);
    ui::divider(c, 0, (float)r.right, (float)listTop);
    if (!notices.empty() && scrollFirst + visibleNotices < (int)notices.size()) { // more below
        RECT more{px(16), r.bottom - px(22), r.right - px(16), r.bottom - px(4)};
        // "N more below": a chevron icon before the number (no text triangle)
        auto count = std::to_wstring((int)notices.size() - scrollFirst - visibleNotices);
        float wide = ui::measure(c.write, count, style.face, ui::font::Caption * style.s), mid = (more.left + more.right) / 2.f, cy = (more.top + more.bottom) / 2.f;
        float s = style.s;
        ui::icons::draw(c, ui::icons::ChevronDown, D2D1::RectF(mid - wide / 2 - 16 * s, cy - 6 * s, mid - wide / 2 - 4 * s, cy + 6 * s), c.fg(.5f), L"▾", 10.f);
        RECT number{(LONG)(mid - wide / 2), more.top, (LONG)(mid + wide / 2 + 2 * s), more.bottom};
        c.text(count, number, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.5f), DWRITE_TEXT_ALIGNMENT_CENTER);
    }
}
static void draw() {
    if (flyout.on) { // glass: the card (tint, sheen, rim) is drawn by the flyout helper over the blurred backdrop
        auto rt = flyout.begin(device, window, std::clamp(openVisibility(), 0.f, 1.f), style.bg, style.s);
        if (!rt) return;
        RECT r;
        GetClientRect(window, &r);
        if (mode == 1) drawQuick(rt, r);
        else drawCenter(rt, r);
        flyout.end();
        return;
    }
    auto rt = target.begin(device, window);
    if (!rt) return;
    RECT r;
    GetClientRect(window, &r);
    ui::Canvas c{rt, device.write, style};
    rt->Clear(render::color(style.bg));
    ui::card(c, render::rect(r));
    if (mode == 1) drawQuick(rt, r);
    else drawCenter(rt, r);
    target.end();
}
static void step() {
    double now = nowMs();
    float dt = lastTick ? (float)std::min((now - lastTick) / 1000.0, .05) : .016f;
    lastTick = now;
    bool busy = ui::popupMoving(openedAt, closingAt, closing, now);
    for (size_t i = 0; i < hot.size(); ++i) busy |= ui::approach(hot[i], (int)i == selected ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= press.step(dt, ui::reducedMotion());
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
    float goal = (float)contentHeight; // the card grows to its content
    heightShown = ui::reducedMotion() ? goal : heightShown + (goal - heightShown) * (1.f - expf(-16.f * dt));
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
            writeSetting(L"quick", L"focusUntil", focusEnd() > (long long)time(nullptr) ? L"0" : std::to_wstring((long long)time(nullptr) + FocusMinutes * 60).c_str());
            break;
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
        case PageBack:
            openPage(PageQuick);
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
        else return false;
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
        role = ROLE_SYSTEM_LISTITEM;
        actions = a11y::Focus;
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
static LRESULT CALLBACK proc(HWND w, UINT message, WPARAM a, LPARAM b) {
    if (message == WM_GETOBJECT)
        if (auto object = accessible.object(a, b)) return object;
    if (message == a11y::ActionMessage) {
        a11y::Request request;
        if (!accessible.request(a, b, request) || request.child < 1 || request.child > (LONG)items.size()) return FALSE;
        int index = request.child - 1, id = items[index].id;
        selected = index;
        keyed = true;
        if (request.action == a11y::Activate) onActivate(id);
        else if (request.action == a11y::SetValue && request.value && mode == 1) {
            int percent = std::clamp(_wtoi(request.value), 0, 100);
            if (id == VolumeSlider) requestVolume(percent / 100.f);
            else if (id == BrightnessSlider) setBrightness(percent);
        }
        wake();
        return TRUE;
    }
    switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            draw();
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case DevicesReady:
            if (mode == 1) relayout();
            return 0;
        case WM_APP + 9: // automation: activate an item by id (the tests and scripts drive the flyouts without a pointer)
            onActivate((int)a);
            return 0;
        case WM_APP + 14: // automation: pick `b` from the list of the monitor row `a` (as chooseScreenOption would), no menu
            if (mode == 1 && page == PageDisplay && isScreenOption((int)a)) applyScreenChoice((int)a, (int)b);
            return 0;
        case MediaReady: {
            bool was = mediaNow.present();
            mediaNow = mediaService.snapshot();
            mediaRead = true;
            if (mode == 3 && !closing) InvalidateRect(w, nullptr, FALSE);
            (void)was;
            return 0;
        }
        case VolumeReady:
            takeVolume((unsigned)a);
            InvalidateRect(w, nullptr, FALSE); // the slider and the mute glyph only
            return 0;
        case WifiSettings:
            launchNow(w, L"ms-settings:network-wifi");
            [[fallthrough]];
        case WifiReady:
        case RadiosReady:
        case BrightnessReady:
            if (message == RadiosReady && a) btService.refresh(); // the tile switched the radio: the page reads the devices again
            if (mode == 1) relayout();
            return 0;
        case BtReady:
            btNow = btService.snapshot();
            if (mode == 1 && page == PageBluetooth) relayout();
            return 0;
        case ScreensReady:
            if (mode == 1 && page == PageDisplay) relayout();
            return 0;
        case WM_DISPLAYCHANGE: // a monitor came or went, or a new resolution: the page lists the screens again, the flyout finds its place
            if (mode == 1 && page == PageDisplay) refreshScreens();
            place();
            applyGeometry();
            return 0;
        case WM_SETTINGCHANGE: // Windows switched dark/light (the Theme tile, or Settings): themes that follow it recolour at once
            if (b && !wcscmp((const wchar_t*)b, L"ImmersiveColorSet")) {
                style.init(configPath.c_str(), dpi);
                COLORREF edge = ui::blend(style.bg, style.fg, (int)(ui::alpha::Border * 100));
                if (!flyout.on) DwmSetWindowAttribute(w, 34, &edge, sizeof(edge));
                else flyout.enable(w, style.bg); // the blur under the card takes the new background too (dark text on dark glass otherwise)
                if (mode == 1 && nowMs() - themeSwitchedAt > 3000) windowsLight = skin::appsUseLight();
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        case WM_DPICHANGED: // the scale of this monitor changed (the Display page can do that): draw at the new size
            adoptDpi(LOWORD(a));
            return 0;
        case ModeApplied:
            pendingMode.busy = false;
            if (a == 1) { // the new mode is up: ask whether to keep it
                pendingMode.active = true;
                pendingMode.deadline = nowMs() + ConfirmMs;
                SetTimer(w, ConfirmTimer, 250, nullptr);
            }
            screenSettle = true;
            if (mode == 1 && page == PageDisplay) refreshScreens();
            relayout();
            return 0;
        case NightProbed: // the worker knows which monitors warm themselves: the whole-desktop light follows the rest
            syncNightFallback();
            if (mode == 1 && page == PageDisplay) relayout();
            return 0;
        case HdrApplied: // HDR changes the screen's mode: the monitor resyncs before its brightness is asked again
            if (!a) {
                launchNow(w, L"ms-settings:display-hdr");
                startClose();
                return 0;
            }
            screenSettle = true;
            if (mode == 1 && page == PageDisplay) refreshScreens();
            return 0;
        case ScaleApplied:
            if (!a) { // Windows refused the request it does not document: its own page
                launchNow(w, L"ms-settings:display");
                startClose();
            } else {
                if (mode == 1 && page == PageDisplay) refreshScreens();
                SetTimer(w, DpiTimer, 700, nullptr); // a new scale of our own monitor does not always reach us as WM_DPICHANGED
            }
            return 0;
        case WM_TIMER:
            if (a == AnimTimer) {
                frames.ack();
                step();
            } else if (a == DpiTimer) {
                static int looks = 0;
                adoptDpi(monitorDpi());
                if (++looks >= 4) { // a few looks over ~3 s, then the timer stops
                    looks = 0;
                    KillTimer(w, DpiTimer);
                }
            } else if (a == ConfirmTimer) {
                if (pendingMode.active && nowMs() >= pendingMode.deadline) { // no answer: the old mode comes back
                    revertMode();
                    relayout();
                } else
                    InvalidateRect(w, nullptr, FALSE); // the seconds count down
            } else if (a == OutsideTimer) {
                closeOnOutsidePress();
            } else if (a == DataTimer && !closing && dragging == 0) {
                onData();
            }
            return 0;
        case WM_MOUSEMOVE: {
            int x = GET_X_LPARAM(b), y = GET_Y_LPARAM(b);
            if (keyed) { keyed = false; InvalidateRect(w, nullptr, FALSE); }
            if (seekDragging) {
                seekFromX(x);
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            if (dragging == VolumeSlider) {
                setVolumeFromX(x);
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            if (dragging == BrightnessSlider) {
                setBrightnessFromX(x);
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            if (dragging && pageSlider(dragging)) {
                setPageSliderFromX(dragging, x);
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            if (pressId >= TileWifi && pressId < TileWifi + TileCount) {
                if (!tileDragging && (abs(x - pressAt.x) > px(6) || abs(y - pressAt.y) > px(6))) {
                    int at = indexOfId(pressId);
                    if (at >= 0) {
                        tileDragging = pressId;
                        pressAt = POINT{pressAt.x - items[at].box.left, pressAt.y - items[at].box.top};
                    }
                }
                if (tileDragging) {
                    dragAt = POINT{x, y};
                    moveDraggedTile(x, y);
                    wake();
                    InvalidateRect(w, nullptr, FALSE);
                    return 0;
                }
            }
            int index = itemAt(x, y);
            if (index != selected) {
                selected = index;
                wake();
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_CAPTURECHANGED:
            seekDragging = false;
            if (press.held) {
                press.up();
                wake();
            }
            return 0;
        case WM_MOUSELEAVE:
            if (press.held && !pressId && !dragging) { press.up(); wake(); }
            if (!dragging) {
                selected = -1;
                wake();
            }
            return 0;
        case WM_LBUTTONDOWN: {
            int x = GET_X_LPARAM(b), y = GET_Y_LPARAM(b), index = itemAt(x, y);
            if (index < 0) return 0;
            int id = items[index].id;
            press.down(id);
            wake();
            if (mode == 3 && id == MediaSeek) { // seek: the knob follows the pointer, the player moves on release
                if (mediaNow.duration > 0) {
                    seekDragging = true;
                    SetCapture(w);
                    seekFromX(x);
                    InvalidateRect(w, nullptr, FALSE);
                }
            } else if (mode == 1 && (id == VolumeSlider || id == BrightnessSlider)) {
                dragging = id;
                SetCapture(w);
                if (id == VolumeSlider) setVolumeFromX(x);
                else setBrightnessFromX(x);
                InvalidateRect(w, nullptr, FALSE);
            } else if (mode == 1 && pageSlider(id)) {
                dragging = id;
                SetCapture(w);
                setPageSliderFromX(id, x);
                InvalidateRect(w, nullptr, FALSE);
            } else if (mode == 1 && isScreenSlider(id)) { // no brightness to change: the row does nothing
            } else if (mode == 1 && (isScreenOption(id) || (id >= TileWifi && id < TileWifi + TileCount))) {
                // A tile acts on release, unless it was dragged. A row that opens a list does too: opened on the press, the list
                // stood under the pointer (the flyout sits at the screen's edge) and the release closed it at once (owner, 12.11.2026).
                pressId = id;
                pressAt = POINT{x, y};
                SetCapture(w);
            } else
                onActivate(id);
            return 0;
        }
        case WM_RBUTTONUP:
            if (mode == 1 && page == PageQuick && !dragging) {
                POINT at{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
                ClientToScreen(w, &at);
                showCustomize(at);
            }
            return 0;
        case WM_LBUTTONUP:
            if (press.held) {
                press.up();
                wake();
            }
            if (seekDragging) {
                seekDragging = false;
                ReleaseCapture();
                seekFromX(GET_X_LPARAM(b));
                double target = seekFraction * mediaNow.duration;
                mediaService.seek(target);
                mediaNow.position = target; // show it at once; the next reading confirms
                mediaNow.stamp = nowStamp();
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            if (pressId) {
                int id = pressId;
                bool moved = tileDragging != 0;
                pressId = tileDragging = 0;
                ReleaseCapture();
                if (moved) {
                    writeTileOrder();
                    relayout();
                } else if (itemAt(GET_X_LPARAM(b), GET_Y_LPARAM(b)) == indexOfId(id)) onActivate(id);
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            if (dragging) {
                dragging = 0;
                ReleaseCapture();
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(a) > 0 ? 1 : -1;
            if (mode == 2) {
                int most = std::max(0, (int)notices.size() - visibleNotices);
                int next = std::clamp(scrollFirst - delta, 0, most);
                if (next != scrollFirst) {
                    scrollFirst = next;
                    relayout();
                }
            } else if (mode == 1 && pageScrollMax > 0) {
                int next = std::clamp(pageScroll - delta * px(48), 0, pageScrollMax);
                if (next != pageScroll) {
                    pageScroll = next;
                    relayout();
                }
            } else if (selected >= 0 && selected < (int)items.size())
                adjust(items[selected].id, delta * 5), InvalidateRect(w, nullptr, FALSE);
            return 0;
        }
        case WM_KEYDOWN:
            if (a == VK_ESCAPE && pendingMode.active) { // Esc answers "Keep these display settings?" with no
                revertMode();
                relayout();
            } else if (a == VK_ESCAPE && mode == 1 && page != PageQuick) openPage(PageQuick); // Esc on a page goes back first
            else if (a == VK_ESCAPE) startClose();
            else if ((a == VK_DOWN || a == VK_UP || a == VK_TAB) && !items.empty()) {
                int count = (int)items.size(), step = a == VK_UP || (a == VK_TAB && GetKeyState(VK_SHIFT) < 0) ? count - 1 : 1;
                selected = selected < 0 ? (step == 1 ? 0 : count - 1) : (selected + step) % count;
                for (int guard = 0; guard < count && (inert(items[selected].id) || (isScreenSlider(items[selected].id) && !pageSlider(items[selected].id))); ++guard)
                    selected = (selected + step) % count; // the keyboard visits only what can be changed
                keyed = true;
                if (mode == 1 && pageScrollMax > 0 && selected >= 0 && items[selected].id != PageBack) { // bring the chosen row into view
                    int top = items[selected].box.top, bottom = items[selected].box.bottom, shift = 0;
                    if (top < px(52)) shift = top - px(52);
                    else if (bottom > contentHeight) shift = bottom - contentHeight;
                    if (shift) {
                        pageScroll = std::clamp(pageScroll + shift, 0, pageScrollMax);
                        relayout();
                    }
                }
                wake();
            } else if ((a == VK_LEFT || a == VK_RIGHT) && mode == 1 && selected >= 0)
                adjust(items[selected].id, a == VK_RIGHT ? 5 : -5), InvalidateRect(w, nullptr, FALSE);
            else if ((a == VK_LEFT || a == VK_RIGHT) && mode == 2)
                activateCenter(a == VK_RIGHT ? Next : Prev);
            else if ((a == VK_RETURN || a == VK_SPACE) && selected >= 0 && selected < (int)items.size())
                onActivate(items[selected].id);
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(a) == WA_INACTIVE) {
                if (activated && !menuOpen && !pendingMode.active && !pendingMode.busy) startClose(); // a new mode waits for its answer
            } else
                activated = true;
            return 0;
        case WM_MOUSEACTIVATE: return MA_ACTIVATE;
        case WM_CLOSE: startClose(); return 0;
        case WM_DESTROY:
            accessible.detach();
            revertMode(true); // closed while "Keep these display settings?" was up: the old mode comes back
            btService.stop();  // the Bluetooth worker lets go; an attempt still in the driver is not waited for
            frames.stop();
            KillTimer(w, DataTimer);
            KillTimer(w, OutsideTimer);
            mediaService.stop();
            flyout.detach();
            render::release(target.target);
            if (wlan::handle) wlan::api().close(wlan::handle, nullptr);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(w, message, a, b);
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t path[32768];
    GetModuleFileNameW(nullptr, path, 32768);
    configPath = path;
    configPath.resize(configPath.find_last_of(L"\\/"));
    configPath += L"\\notnow.ini";
    int argc = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool nightOnly = false, nightHold = false;
    if (args) {
        for (int i = 1; i < argc; ++i) {
            if (!wcscmp(args[i], L"--config") && i + 1 < argc) configPath = args[++i];
            else if (!wcscmp(args[i], L"--anchor") && i + 2 < argc) {
                anchorX = _wtoi(args[++i]);
                anchorY = _wtoi(args[++i]);
                anchored = true;
            } else if (!wcscmp(args[i], L"--quick")) mode = 1;
            else if (!wcscmp(args[i], L"--center")) mode = 2;
            else if (!wcscmp(args[i], L"--media")) mode = 3;
            else if (!wcscmp(args[i], L"--apply-night")) nightOnly = true; // headless: starts or stops the helper below
            else if (!wcscmp(args[i], L"--night-hold")) nightHold = true;  // the helper that keeps the colour effect alive
        }
        LocalFree(args);
    }
    { // the monitor of the anchor, else the one under the pointer (what flyouts::placeNow chooses)
        POINT where{anchorX, anchorY};
        if (!anchored) GetCursorPos(&where);
        flyMonitor = MonitorFromPoint(where, MONITOR_DEFAULTTOPRIMARY);
    }
    if (nightHold) {
        int held = nightlight::runHold(configPath.c_str());
        if (SUCCEEDED(com)) CoUninitialize();
        return held;
    }
    if (nightOnly) {
        nightlight::apply(configPath.c_str(), nightlight::wanted(configPath.c_str()).any()); // the night light or a colour filter
        if (SUCCEEDED(com)) CoUninitialize();
        return 0;
    }
    const wchar_t* className = mode == 1 ? L"NotNow.Quick" : mode == 2 ? L"NotNow.Center" : L"NotNow.Player";
    // A second launch of the same flyout closes it; the other flyout is replaced.
    if (auto open = FindWindowW(className, nullptr)) {
        PostMessageW(open, WM_CLOSE, 0, 0);
        if (SUCCEEDED(com)) CoUninitialize();
        return 0;
    }
    for (const wchar_t* other : {L"NotNow.Quick", L"NotNow.Center", L"NotNow.Player"})
        if (wcscmp(other, className) && FindWindowW(other, nullptr)) PostMessageW(FindWindowW(other, nullptr), WM_CLOSE, 0, 0);
    tr::setLanguage(ini(configPath.c_str(), L"ui", L"language", L"auto"));
    target.software = true;
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = className;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)); // the program's own icon in the title bar, taskbar and Alt+Tab
    RegisterClassW(&wc);
    bool glassOn = glass::Flyout::want(configPath.c_str()) && device.ready(); // glass: composition window, no layered alpha
    MONITORINFO flyHome{sizeof(flyHome)}; // made on the monitor it will stand on: its scale is that monitor's, not the primary one's
    GetMonitorInfoW(flyMonitor, &flyHome);
    window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | (glassOn ? WS_EX_NOREDIRECTIONBITMAP : WS_EX_LAYERED), className,
                             mode == 1 ? tr::pick(L"NotNow Shell — quick settings", L"NotNow Shell — быстрые настройки")
                             : mode == 3 ? tr::pick(L"NotNow Shell — now playing", L"NotNow Shell — сейчас играет")
                                       : tr::pick(L"NotNow Shell — notifications", L"NotNow Shell — уведомления"),
                             WS_POPUP, flyHome.rcMonitor.left, flyHome.rcMonitor.top, 100, 100, nullptr, nullptr, instance, nullptr);
    if (!window) {
        if (SUCCEEDED(com)) CoUninitialize();
        return 1;
    }
    dpi = GetDpiForWindow(window);
    style.init(configPath.c_str(), dpi);
    if (glassOn) flyout.enable(window, style.bg);
    accessible.attach(window);
    panelWidth = mode == 1 ? px(360) : mode == 3 ? px(400) : px(380);
    if (mode == 1 && ui::font::Percent > 100) {
        MONITORINFO monitor{sizeof(monitor)};
        GetMonitorInfoW(flyMonitor, &monitor);
        panelWidth = std::min(px((int)std::ceil(360 * ui::font::Percent / 100)),
                              std::max(px(240), (int)(monitor.rcWork.right - monitor.rcWork.left) - px(24)));
    }
    DWORD corner = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(window, 33, &corner, sizeof(corner));
    COLORREF border = ui::blend(style.bg, style.fg, (int)(ui::alpha::Border * 100));
    if (!glassOn) DwmSetWindowAttribute(window, 34, &border, sizeof(border)); // glass: no system line, the card draws its own edge
    SYSTEMTIME now;
    GetLocalTime(&now);
    calendarYear = now.wYear;
    calendarMonth = now.wMonth;
    if (mode == 1) {
        brightnessSignal = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        brightnessMonitor = flyMonitor;
        std::thread(brightnessWorker, window).detach();
        startRadios(0);
        startVolume();
        startWifi();
        readPowerMode();
    }
    readSettings();
    if (mode == 1 && devicesOn) { // the remembered charge is on the card at once; the live read follows and corrects it
        auto file = deviceMemoryFile();
        if (!file.empty()) deviceList = battery::readMemory(file);
    }
    if (mode == 2) readNotices();
    relayout();
    // Quick settings open at full height (fade and shift only); the other cards still grow from their header.
    heightShown = ui::reducedMotion() || mode == 1 ? (float)contentHeight : (float)std::min(contentHeight, px(72 + 34));
    place();
    openedAt = nowMs();
    applyGeometry();
    startDeviceRead();
    ShowWindow(window, SW_SHOWNA);
    SetForegroundWindow(window);
    SetTimer(window, DataTimer, mode == 1 ? 2000 : 1000, nullptr);
    SetTimer(window, OutsideTimer, 60, nullptr);
    if (mode == 3) mediaService.start(window, MediaReady, 128);
    wake();
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    // A monitor half way through its colour change (night light: preset, then gains) must not be left like that.
    for (int waited = 0; nightApplying && waited < 100; ++waited) Sleep(100);
    if (SUCCEEDED(com)) CoUninitialize();
    return 0;
}
