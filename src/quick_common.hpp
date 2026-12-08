#pragma once
// Part of quick.cpp: shared state, item ids, tile order and the device list
static HWND window;
static ui::Style style;
static render::Device device;
static render::HwndTarget target;
static std::wstring configPath;
static int dpi = 96, mode = 1; // 1 quick settings, 2 notification centre, 3 the player (--media)
static bool closing = false, activated = false, anchored = false;
static flyouts::Placement placement; // under the panel button, or beside a left/right panel (flyout_frame.hpp)
static flyouts::Shown frameShown;
static double openedAt = 0, closingAt = 0, lastTick = 0;
static int anchorX = 0, anchorY = 0, panelWidth = 0;
static RECT clockFrom{}; // screen rectangle of the clock the calendar grows from
static bool hasClock = false;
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
enum : UINT_PTR { AnimTimer = 1, DataTimer = 2, OutsideTimer = 3, ConfirmTimer = 4, DpiTimer = 5, PhoneTimer = 6 }; // DpiTimer: look at the monitor's scale again // ConfirmTimer: the "Keep these settings?" countdown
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
// Quick settings and the player grow from the first row. The calendar grows from the clock instead (hasClock).
static float heightShown = 0;
static std::vector<float> appear;
static float appearClock = 0.f; // seconds since the groups started to come in (they all finish within ui::time::Open)
constexpr int MaxGroups = 8;
static int px(int n) { return MulDiv(n, dpi, 96); }
static double nowMs() { return vsync::nowMs(); }
// ---- Data of the quick settings ---------------------------------------------------------------------------------------------
enum {
    VolumeMute = 1, VolumeSlider, BrightnessSlider, TileWifi = 10, TileBluetooth, TileAirplane, TileNight, TileDnd, TilePower, TileProject, TileFocus, TileKeys, TileDisplay, TileTheme, TilePhone,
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
static bool phoneInert(int id); // the Phone page (below, with its ids)
// The Focus page (quick_focus.hpp): the hours wheel, the minutes wheel, a line of words, the Start button.
enum { FocusWheelHours = 1900, FocusWheelMinutes, FocusStart, FocusNote };
static bool isFocusId(int id) { return id >= FocusWheelHours && id <= FocusNote; }
static bool isFocusWheel(int id) { return id == FocusWheelHours || id == FocusWheelMinutes; }
// Drawn rows that take no pointer or keyboard: a card that frames controls, a heading.
static bool inert(int id) {
    return isScreenCard(id) || id == NightCard || id == ConfirmCard || id == FilterHint || (id >= SectionTitle && id < SectionTitle + 8) || id == BtEmpty || btRowInert(id) || phoneInert(id) || id == FocusNote;
}
// The window shows one page at a time: the quick settings, the Display page (monitors, night light, colour filter) a tile opens,
// or the Bluetooth page (paired devices) the arrow of the Bluetooth tile opens.
enum { PageQuick = 0, PageDisplay = 1, PageBluetooth = 2, PagePhone = 3, PagePhoneApps = 4, PageFocus = 5 };
// The Phone page (quick_phone.hpp): its rows and buttons.
enum { PhoneIntro = 900, PhoneEnable, PhonePairCard, PhoneSame, PhoneNotSame, PhoneHint, PhoneStop, PhonePair, PhoneHeading, PhoneFolder, PhoneApk, PhoneQr, PhoneShareClose, PhoneSendFile, PhoneReceive, PhoneWebHeading, PhonePrograms, PhoneAppsIntro, PhoneAppsSearch, PhoneAppsEmpty,
       PhoneToggle = 920 /* + 0..2 */, PhoneRow = 930 /* + 0..5 */, PhoneForget = 940 /* + 0..5 */, PhoneAppRow = 1000 /* + the index of a program (up to 800) */ };
static bool isPhoneId(int id) { return (id >= PhoneIntro && id < PhoneIntro + 60) || (id >= PhoneAppRow && id < PhoneAppRow + 800); }
static bool phoneInert(int id) { return id == PhoneIntro || id == PhonePairCard || id == PhoneHint || id == PhoneHeading || id == PhoneQr || id == PhoneWebHeading || id == PhoneAppsIntro || id == PhoneAppsEmpty || (id >= PhoneRow && id < PhoneRow + 6); }
static int page = PageQuick;
// What the user keeps in the panel: sliders (volume, brightness) and tiles, in the order of the TileWifi.. ids.
static const wchar_t* const sliderNames[] = {L"volume", L"brightness"};
static const wchar_t* const tileNames[] = {L"wifi", L"bluetooth", L"airplane", L"night", L"dnd", L"power", L"project", L"focus", L"keyboard", L"display", L"theme", L"phone"};
constexpr int TileCount = 12; // TileWifi .. TilePhone
static unsigned shownSliders = 3;
// ---- Devices: the charge of the wireless keyboard, mouse and controllers (device_battery.hpp), read on a worker thread ----------
constexpr int DeviceBase = 500, MaxDevices = 6, DeviceRowHeight = 34;
static auto& deviceList = *new std::vector<battery::Device>();
static auto& deviceMutex = *new std::mutex();
static std::atomic<bool> quickStopping{false};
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
static auto& lockData = *new std::mutex(); // radios and brightness are read by worker threads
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
// The whole-desktop light is on (a monitor that cannot warm itself asked for it): it already warms every screen, so the
// monitors that warm themselves give their colours back meanwhile instead of warming twice.
static std::atomic<bool> wholeDesktopNight{false};
static int dragging = 0;
// Windows power overlays (the "power mode" of Settings): efficiency, balanced, better performance, best performance.
static const GUID overlays[4] = {{0x961CC777, 0x2547, 0x4F9D, {0x81, 0x74, 0x7D, 0x86, 0x18, 0x1B, 0x8A, 0x7A}},
                                 {0, 0, 0, {0, 0, 0, 0, 0, 0, 0, 0}},
                                 {0x3AF9B8D9, 0x7C97, 0x431D, {0xAD, 0x78, 0x34, 0xA8, 0xBF, 0xEA, 0x43, 0x9F}},
                                 {0xDED574B5, 0x45A0, 0x4F42, {0x87, 0x37, 0x46, 0x34, 0x5C, 0x09, 0xC2, 0x38}}};
