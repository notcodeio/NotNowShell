#include <winsock2.h>
#include "common.hpp"
#include "paths.hpp"
#include "strings.hpp"
#include "ui_kit.hpp"
#include "vsync.hpp"
#include "ui_tooltip.hpp"
#include "ui_icons.hpp"
#include "flyout_frame.hpp"
#include <iphlpapi.h>
#include <powrprof.h>
#include <wlanapi.h>
// Network and power flyouts. Like the mixer: a borderless Direct2D popup that slides in from the panel edge, closes when
// it loses focus or on Esc, with one gliding highlight shared by mouse and keyboard. No native child controls.
// The network card shows wired connections, a Wi-Fi switch and the visible Wi-Fi networks (Native Wifi, loaded at run
// time so machines without the WLAN service still start the flyout).
static HWND window;
static ui::Style style;
static render::Device device;
static render::HwndTarget target;
static glass::Flyout flyout; // [appearance] glass=1 (experimental): translucent card over a blurred backdrop
static std::wstring configPath, notice;
static int dpi = 96, mode = 1; // 1 network, 2 power; --sound hands over to the mixer
static int pending = 0;        // action waiting for confirmation (power commands, Wi-Fi disconnect)
static int headlessAction = 0; // --power-action: perform it without showing the window (the launcher's power menu)
static int batteryPercent = -1;
enum {
    WindowsSettings = 103, Lock = 110, SleepAction, Restart, Shutdown, SignOut, Confirm = 120, Cancel,
    WifiToggle = 130, WifiDisconnect, WiredRow = 200, NetworkRow = 300
};
enum : UINT_PTR { AnimTimer = 1, DataTimer = 2 };
struct Wired {
    std::wstring name;
};
struct Network {
    std::wstring ssid, profile;
    DOT11_SSID raw{};
    DOT11_BSS_TYPE type = dot11_BSS_type_infrastructure;
    int signal = 0;
    bool secured = false, connected = false, saved = false;
};
struct Item {
    RECT box;
    int id;
};
static std::vector<Wired> wired;
static std::vector<Network> networks;
static bool wifiPresent = false, wifiOn = false;
static GUID wifiInterface{};
// Why the list is empty: Windows 11 24H2 hides Wi-Fi networks from desktop programs while location access is off.
static DWORD wifiListError = 0, wifiScanError = 0;
static std::wstring connectingTo; // SSID of a connection we started, shown until it is up or gives up
static double connectingSince = 0, lastScan = 0;
static std::wstring netError, powerHeadline, powerDetail;
static std::vector<Item> items;
static std::vector<float> hot;
static ui::Press press; // the item under the held button (ui::press rule), keyed by item id
// Opening like the mixer: the card grows from its first row while rows rise and fade in one after another.
static std::vector<float> appear;
static float heightShown = 0;
static int selected = -1, contentHeight = 0;
// Keyboard focus ring (design system, section 7): shown only after a key moved the selection, gone with the mouse.
static bool keyed = false;
static bool closing = false, activated = false, anchored = false;
static flyouts::Placement placement; // under the panel button, or beside a left/right panel (flyout_frame.hpp)
static flyouts::Shown frameShown;
static double openedAt = 0, closingAt = 0, lastTick = 0;
static int anchorX = 0, anchorY = 0;
static vsync::Pump frames; // open/close and hover at the display refresh rate (a 16 ms timer is capped at 64 Hz)
static ui::Tooltip tip; // full name of a network or adapter that does not fit its row
constexpr double ConnectTimeoutMs = 20000;
constexpr size_t MaxNetworks = 8, MaxWired = 3;
static int px(int n) {
    return MulDiv(n, dpi, 96);
}
static double nowMs() {
    return vsync::nowMs();
}
// ---- Native Wifi ------------------------------------------------------------------------------------------------------
namespace wlan {
struct Api {
    HMODULE dll = nullptr;
    decltype(&WlanOpenHandle) open = nullptr;
    decltype(&WlanCloseHandle) close = nullptr;
    decltype(&WlanEnumInterfaces) interfaces = nullptr;
    decltype(&WlanScan) scan = nullptr;
    decltype(&WlanGetAvailableNetworkList) list = nullptr;
    decltype(&WlanFreeMemory) free = nullptr;
    decltype(&WlanConnect) connect = nullptr;
    decltype(&WlanDisconnect) disconnect = nullptr;
    decltype(&WlanQueryInterface) query = nullptr;
    decltype(&WlanSetInterface) set = nullptr;
    decltype(&WlanSetProfile) setProfile = nullptr;
    bool ready() const {
        return open && close && interfaces && scan && list && free && connect && disconnect && query && set && setProfile;
    }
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
        get(a.scan, "WlanScan");
        get(a.list, "WlanGetAvailableNetworkList");
        get(a.free, "WlanFreeMemory");
        get(a.connect, "WlanConnect");
        get(a.disconnect, "WlanDisconnect");
        get(a.query, "WlanQueryInterface");
        get(a.set, "WlanSetInterface");
        get(a.setProfile, "WlanSetProfile");
        return a;
    }();
    return value;
}
static HANDLE handle = nullptr;
inline bool openClient() {
    auto& a = api();
    if (handle) return true;
    if (!a.ready()) return false;
    DWORD negotiated = 0;
    return a.open(2, nullptr, &negotiated, &handle) == ERROR_SUCCESS;
}
inline void closeClient() {
    if (handle) api().close(handle, nullptr);
    handle = nullptr;
}
inline std::wstring ssidText(const DOT11_SSID& ssid) {
    std::string bytes((const char*)ssid.ucSSID, std::min<ULONG>(ssid.uSSIDLength, DOT11_SSID_MAX_LENGTH));
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), (int)bytes.size(), nullptr, 0);
    UINT page = count ? CP_UTF8 : CP_ACP;
    if (!count) count = MultiByteToWideChar(page, 0, bytes.data(), (int)bytes.size(), nullptr, 0);
    std::wstring text(count, L'\0');
    if (count) MultiByteToWideChar(page, 0, bytes.data(), (int)bytes.size(), text.data(), count);
    return text;
}
inline std::wstring escapeXml(const std::wstring& value) {
    std::wstring out;
    for (auto c : value) {
        if (c == L'&') out += L"&amp;";
        else if (c == L'<') out += L"&lt;";
        else if (c == L'>') out += L"&gt;";
        else if (c == L'"') out += L"&quot;";
        else if (c == L'\'') out += L"&apos;";
        else out.push_back(c);
    }
    return out;
}
// A per-user profile for an open network (no key). The SSID goes in as hex so any byte sequence survives.
inline std::wstring openProfile(const Network& network) {
    wchar_t hex[2 * DOT11_SSID_MAX_LENGTH + 1]{};
    for (ULONG i = 0; i < network.raw.uSSIDLength && i < DOT11_SSID_MAX_LENGTH; ++i)
        swprintf(hex + 2 * i, 3, L"%02X", network.raw.ucSSID[i]);
    auto name = escapeXml(network.ssid);
    return L"<?xml version=\"1.0\"?><WLANProfile xmlns=\"http://www.microsoft.com/networking/WLAN/profile/v1\"><name>" + name +
           L"</name><SSIDConfig><SSID><hex>" + hex + L"</hex><name>" + name +
           L"</name></SSID></SSIDConfig><connectionType>ESS</connectionType><connectionMode>manual</connectionMode><MSM><security>"
           L"<authEncryption><authentication>open</authentication><encryption>none</encryption><useOneX>false</useOneX>"
           L"</authEncryption></security></MSM></WLANProfile>";
}
} // namespace wlan
static void readWifi() {
    wifiPresent = wifiOn = false;
    networks.clear();
    if (!wlan::openClient()) return;
    auto& a = wlan::api();
    WLAN_INTERFACE_INFO_LIST* list = nullptr;
    if (a.interfaces(wlan::handle, nullptr, &list) != ERROR_SUCCESS || !list) return;
    if (list->dwNumberOfItems) {
        wifiPresent = true;
        wifiInterface = list->InterfaceInfo[0].InterfaceGuid;
        // Several adapters (a USB stick, a virtual one): the one that sees networks wins, else the first.
        for (DWORD i = 0; i < list->dwNumberOfItems; ++i) {
            WLAN_AVAILABLE_NETWORK_LIST* probe = nullptr;
            bool sees = a.list(wlan::handle, &list->InterfaceInfo[i].InterfaceGuid, 0, nullptr, &probe) == ERROR_SUCCESS && probe && probe->dwNumberOfItems;
            if (probe) a.free(probe);
            if (sees) { wifiInterface = list->InterfaceInfo[i].InterfaceGuid; break; }
        }
    }
    a.free(list);
    if (!wifiPresent) return;
    DWORD size = 0;
    WLAN_RADIO_STATE* radio = nullptr;
    if (a.query(wlan::handle, &wifiInterface, wlan_intf_opcode_radio_state, nullptr, &size, (void**)&radio, nullptr) == ERROR_SUCCESS && radio) {
        for (DWORD i = 0; i < radio->dwNumberOfPhys && i < WLAN_MAX_PHY_INDEX; ++i)
            wifiOn |= radio->PhyRadioState[i].dot11SoftwareRadioState == dot11_radio_state_on &&
                      radio->PhyRadioState[i].dot11HardwareRadioState == dot11_radio_state_on;
        a.free(radio);
    } else
        wifiOn = true; // radio state unknown: show the networks
    if (!wifiOn) return;
    WLAN_AVAILABLE_NETWORK_LIST* found = nullptr;
    wifiListError = a.list(wlan::handle, &wifiInterface, 0, nullptr, &found);
    if (wifiListError != ERROR_SUCCESS || !found) return;
    for (DWORD i = 0; i < found->dwNumberOfItems; ++i) {
        const auto& entry = found->Network[i];
        if (!entry.dot11Ssid.uSSIDLength) continue; // hidden network
        Network network;
        network.raw = entry.dot11Ssid;
        network.ssid = wlan::ssidText(entry.dot11Ssid);
        network.profile = entry.strProfileName;
        network.type = entry.dot11BssType;
        network.signal = (int)entry.wlanSignalQuality;
        network.secured = entry.bSecurityEnabled != FALSE;
        network.connected = (entry.dwFlags & WLAN_AVAILABLE_NETWORK_CONNECTED) != 0;
        network.saved = (entry.dwFlags & WLAN_AVAILABLE_NETWORK_HAS_PROFILE) != 0;
        // One row per SSID: the list repeats a network once per profile. Keep the connected or saved entry.
        auto same = std::find_if(networks.begin(), networks.end(), [&](const Network& n) { return n.ssid == network.ssid; });
        if (same == networks.end()) networks.push_back(network);
        else if ((network.connected && !same->connected) || (network.saved && !same->saved && !same->connected)) *same = network;
        else same->signal = std::max(same->signal, network.signal);
    }
    a.free(found);
    std::stable_sort(networks.begin(), networks.end(), [](const Network& x, const Network& y) {
        if (x.connected != y.connected) return x.connected;
        if (x.saved != y.saved) return x.saved;
        return x.signal > y.signal;
    });
    if (networks.size() > MaxNetworks) networks.resize(MaxNetworks);
    if (!connectingTo.empty() &&
        (std::any_of(networks.begin(), networks.end(), [](const Network& n) { return n.connected && n.ssid == connectingTo; }) ||
         nowMs() - connectingSince > ConnectTimeoutMs))
        connectingTo.clear();
}
static void scanWifi() {
    if (wifiPresent && wifiOn && wlan::handle && nowMs() - lastScan > 10000) {
        wifiScanError = wlan::api().scan(wlan::handle, &wifiInterface, nullptr, nullptr, nullptr);
        lastScan = nowMs();
    }
}
static void readNetwork() {
    wired.clear();
    netError.clear();
    ULONG size = 16384;
    std::vector<BYTE> data(size);
    ULONG result = ERROR_BUFFER_OVERFLOW;
    for (int attempt = 0; attempt < 3 && result == ERROR_BUFFER_OVERFLOW; ++attempt) {
        data.resize(size);
        result = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                      nullptr, (IP_ADAPTER_ADDRESSES*)data.data(), &size);
    }
    if (result == NO_ERROR)
        // Virtual switches (Hyper-V/WSL/Docker, VMware, VirtualBox) are listed only when no real link is up (a bridged setup).
        for (bool virtualToo : {false, true}) {
            if (virtualToo && !wired.empty()) break;
            for (auto a = (IP_ADAPTER_ADDRESSES*)data.data(); a && wired.size() < MaxWired; a = a->Next) {
                // Wired links that are up; Wi-Fi has its own section, loopback and tunnels are not connections a user picks.
                if (a->IfType != IF_TYPE_ETHERNET_CSMACD || a->OperStatus != IfOperStatusUp) continue;
                std::wstring description = a->Description ? a->Description : L"", name = a->FriendlyName ? a->FriendlyName : L"";
                bool isVirtual = name.rfind(L"vEthernet", 0) == 0 || description.find(L"Hyper-V") != std::wstring::npos ||
                                 description.find(L"VMware") != std::wstring::npos || description.find(L"VirtualBox") != std::wstring::npos;
                if (isVirtual != virtualToo) continue;
                wired.push_back({a->FriendlyName ? a->FriendlyName : tr::get(tr::NetAdapter)});
            }
        }
    readWifi();
    if (result != NO_ERROR && !wifiPresent) netError = tr::get(tr::NetUnreadable);
    else if (wired.empty() && !wifiPresent) netError = tr::get(tr::NetNone);
}
static void readPower() {
    batteryPercent = -1;
    powerDetail.clear();
    SYSTEM_POWER_STATUS power{};
    if (!GetSystemPowerStatus(&power)) {
        powerHeadline = tr::get(tr::PowerUnavailable);
        return;
    }
    powerHeadline = tr::get(power.ACLineStatus == 1 ? tr::PowerAc : power.ACLineStatus == 0 ? tr::PowerBattery : tr::PowerUnknown);
    if (!(power.BatteryFlag & 128) && power.BatteryLifePercent <= 100) {
        batteryPercent = power.BatteryLifePercent;
        powerDetail = tr::format(tr::get(tr::PowerCharge), std::to_wstring(power.BatteryLifePercent));
    }
}
static bool shutdownOperation(int command) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) return false;
    TOKEN_PRIVILEGES privileges{}, previous{};
    DWORD previousSize = sizeof(previous);
    privileges.PrivilegeCount = 1;
    bool success = LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &privileges.Privileges[0].Luid) != 0;
    if (success) {
        privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        SetLastError(ERROR_SUCCESS);
        success = AdjustTokenPrivileges(token, FALSE, &privileges, sizeof(previous), &previous, &previousSize) &&
                  GetLastError() == ERROR_SUCCESS;
    }
    if (success)
        success = command == SleepAction
                      ? SetSuspendState(FALSE, FALSE, FALSE) != 0
                      : ExitWindowsEx(command == Restart ? EWX_REBOOT : EWX_POWEROFF,
                                      SHTDN_REASON_MAJOR_APPLICATION | SHTDN_REASON_MINOR_OTHER) != 0;
    if (previous.PrivilegeCount) AdjustTokenPrivileges(token, FALSE, &previous, 0, nullptr, nullptr);
    CloseHandle(token);
    return success;
}
static std::wstring question(int command) {
    if (command == WifiDisconnect) {
        auto connected = std::find_if(networks.begin(), networks.end(), [](const Network& n) { return n.connected; });
        return tr::format(tr::pick(L"Disconnect from %s?", L"Отключиться от сети %s?"),
                          connected != networks.end() ? connected->ssid : std::wstring(L"Wi-Fi"));
    }
    return tr::get(command == SleepAction ? tr::AskSleep
                   : command == Restart   ? tr::AskRestart
                   : command == Shutdown  ? tr::AskShutdown
                   : command == SignOut   ? tr::AskSignOut
                                          : tr::AskLock);
}
static bool dangerous(int command) {
    return command == Restart || command == Shutdown || command == SignOut;
}
static void performAction(int command) {
    if (command == WifiDisconnect) {
        bool ok = wlan::handle && wlan::api().disconnect(wlan::handle, &wifiInterface, nullptr) == ERROR_SUCCESS;
        notice = ok ? L"" : tr::pick(L"Could not disconnect.", L"Не удалось отключиться.");
        return;
    }
    // Signing out needs no shutdown privilege; without Explorer this is the only sign-out entry point.
    bool success = command == Lock      ? LockWorkStation() != 0
                   : command == SignOut ? ExitWindowsEx(EWX_LOGOFF, SHTDN_REASON_MAJOR_APPLICATION) != 0
                                        : shutdownOperation(command);
    notice = success ? L"" : tr::get(tr::PowerDenied);
}
static void refreshData() {
    if (mode == 1) readNetwork();
    else readPower();
}
// Rebuilds the clickable items and the content height for the current mode and state.
static void layout(int width) {
    items.clear();
    int y = px(52); // header
    auto row = [&](int id, int height = 44) {
        items.push_back({RECT{px(8), y, width - px(8), y + px(height)}, id});
        y += px(height);
    };
    auto confirmation = [&](int above) {
        y += px(above);
        y += px(56); // question
        int half = (width - px(16) - px(8)) / 2;
        items.push_back({RECT{px(16), y, px(16) + half, y + px(36)}, Cancel});
        items.push_back({RECT{px(16) + half + px(8), y, width - px(16), y + px(36)}, Confirm});
        y += px(44);
    };
    if (mode == 1) {
        if (pending) confirmation(8);
        else {
            if (wired.empty() && !wifiPresent) y += px(56);
            for (size_t i = 0; i < wired.size(); ++i) row(WiredRow + (int)i);
            if (wifiPresent) {
                if (!wired.empty()) y += px(6);
                row(WifiToggle);
                for (size_t i = 0; i < networks.size(); ++i) row(NetworkRow + (int)i);
                if (wifiOn && networks.empty()) y += px(40); // "searching" line
            }
        }
        if (!notice.empty()) y += px(24);
    } else {
        y += px(batteryPercent >= 0 ? 84 : 40); // state block
        if (pending) confirmation(8);
        else {
            y += px(8);
            for (int id : {Lock, SleepAction, SignOut, Restart, Shutdown}) row(id);
        }
        if (!notice.empty()) y += px(24);
    }
    y += px(8);
    contentHeight = y + px(40); // footer link
    items.push_back({RECT{0, y, width, y + px(40)}, WindowsSettings});
    hot.resize(items.size(), 0.f);
    appear.resize(items.size(), 0.f); // rows added later (a new network) come in the same way
    if (selected >= (int)items.size()) selected = -1;
    // Test hooks: the flyout has no native children, so its state is exposed as window properties.
    SetPropW(window, L"NotNow.Control.Mode", (HANDLE)(INT_PTR)mode);
    SetPropW(window, L"NotNow.Control.Items", (HANDLE)(INT_PTR)items.size());
    SetPropW(window, L"NotNow.Control.Status",
             (HANDLE)(INT_PTR)(mode == 1 ? wired.size() + networks.size() + (wifiPresent ? 1 : 0) + (netError.empty() ? 0 : 1) : 1));
}
static float openVisibility() { return ui::popupVisible(openedAt, closingAt, closing, nowMs()); }
static void applyGeometry() {
    float visible = openVisibility();
    int height = heightShown > 0 ? (int)lroundf(heightShown) : contentHeight;
    frameShown.apply(window, flyouts::frame(placement, visible, px(340), height, std::max(contentHeight, height), dpi), visible, !flyout.on);
}
static void place() { placement = flyouts::placeNow(configPath.c_str(), anchored, POINT{anchorX, anchorY}, px(340), dpi); }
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
static void relayout() {
    layout(px(340));
    applyGeometry();
    InvalidateRect(window, nullptr, FALSE);
}
static int itemAt(int x, int y) {
    for (size_t i = 0; i < items.size(); ++i)
        if (x >= items[i].box.left && x < items[i].box.right && y >= items[i].box.top && y < items[i].box.bottom) return (int)i;
    return -1;
}
static void connectTo(const Network& network) {
    auto& a = wlan::api();
    if (!wlan::handle) return;
    std::wstring profile = network.profile;
    if (!network.saved) {
        if (network.secured) { // a key is needed: Windows' own network flyout asks for it
            launchNow(window, L"ms-availablenetworks:");
            startClose();
            return;
        }
        DWORD reason = 0;
        auto xml = wlan::openProfile(network);
        if (a.setProfile(wlan::handle, &wifiInterface, WLAN_PROFILE_USER, xml.c_str(), nullptr, TRUE, nullptr, &reason) != ERROR_SUCCESS) {
            notice = tr::pick(L"This network could not be added.", L"Не удалось добавить эту сеть.");
            relayout();
            return;
        }
        profile = network.ssid;
    }
    WLAN_CONNECTION_PARAMETERS parameters{};
    parameters.wlanConnectionMode = wlan_connection_mode_profile;
    parameters.strProfile = profile.c_str();
    parameters.dot11BssType = network.type;
    bool ok = a.connect(wlan::handle, &wifiInterface, &parameters, nullptr) == ERROR_SUCCESS;
    notice = ok ? L"" : tr::pick(L"Could not connect.", L"Не удалось подключиться.");
    if (ok) {
        connectingTo = network.ssid;
        connectingSince = nowMs();
    }
    relayout();
}
static void activate(int id) {
    if (id == WindowsSettings || (id >= WiredRow && id < NetworkRow)) {
        launchNow(window, mode == 2 ? L"ms-settings:powersleep" : id >= WiredRow ? L"ms-settings:network-ethernet"
                                                         : wifiPresent    ? L"ms-settings:network-wifi"
                                                                          : L"ms-settings:network-status");
        startClose();
    } else if (id == WifiToggle) {
        WLAN_PHY_RADIO_STATE state{};
        state.dwPhyIndex = 0;
        state.dot11SoftwareRadioState = wifiOn ? dot11_radio_state_off : dot11_radio_state_on;
        bool ok = wlan::handle && wlan::api().set(wlan::handle, &wifiInterface, wlan_intf_opcode_radio_state, sizeof(state), &state, nullptr) == ERROR_SUCCESS;
        notice = ok ? L"" : tr::pick(L"Wi-Fi could not be switched. Use Windows settings.", L"Не удалось переключить Wi-Fi. Используйте параметры Windows.");
        refreshData();
        lastScan = 0;
        scanWifi();
        relayout();
    } else if (id >= NetworkRow) {
        size_t index = id - NetworkRow;
        if (index >= networks.size()) return;
        if (networks[index].connected) {
            pending = WifiDisconnect;
            notice.clear();
            selected = -1;
            relayout();
        } else
            connectTo(networks[index]);
    } else if (id == Lock || id == SleepAction) {
        performAction(id);
        if (notice.empty()) startClose();
        else relayout();
    } else if (dangerous(id)) {
        pending = id;
        notice.clear();
        selected = -1;
        relayout();
    } else if (id == Cancel) {
        pending = 0;
        selected = -1;
        relayout();
    } else if (id == Confirm) {
        int command = pending;
        pending = 0;
        performAction(command);
        if (command == WifiDisconnect) {
            refreshData();
            relayout();
        } else if (notice.empty()) startClose();
        else relayout();
    }
}
// Signal strength as four bars (0..100 quality); `box` is the glyph area.
static void signalBars(const ui::Canvas& c, D2D1_RECT_F box, int quality, D2D1_COLOR_F on) {
    int lit = quality >= 75 ? 4 : quality >= 50 ? 3 : quality >= 25 ? 2 : 1;
    float w = (box.right - box.left) / 4.f, gap = w * .28f;
    for (int i = 0; i < 4; ++i) {
        float height = (box.bottom - box.top) * (i + 1) / 4.f;
        auto bar = D2D1::RectF(box.left + i * w, box.bottom - height, box.left + (i + 1) * w - gap, box.bottom);
        c.fill(bar, 1, i < lit ? on : c.fg(.18f));
    }
}
// Small padlock for secured networks; centred on (cx, cy).
static void padlock(const ui::Canvas& c, float cx, float cy, D2D1_COLOR_F ink) {
    float s = style.s;
    c.fill(D2D1::RectF(cx - 4 * s, cy - 1 * s, cx + 4 * s, cy + 5 * s), 1.2f, ink);
    ID2D1SolidColorBrush* brush = nullptr;
    c.rt->CreateSolidColorBrush(ink, &brush);
    if (brush) {
        c.rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 2.6f * s, cy - 5 * s, cx + 2.6f * s, cy + 1 * s), 2.6f * s, 2.6f * s),
                                   brush, 1.3f * s);
        brush->Release();
    }
}
static void draw() {
    ID2D1RenderTarget* rt = flyout.on ? (ID2D1RenderTarget*)flyout.begin(device, window, std::clamp(openVisibility(), 0.f, 1.f), style.bg, style.s) : target.begin(device, window);
    if (!rt) return;
    RECT r;
    GetClientRect(window, &r);
    ui::Canvas c{rt, device.write, style};
    if (!flyout.on) rt->Clear(render::color(style.bg));
    if (!flyout.on) ui::card(c, render::rect(r));
    float s = style.s;
    RECT title{px(16), 0, r.right - px(16), px(52)};
    c.text(tr::get(mode == 1 ? tr::CtlNetworkCard : tr::CtlPowerCard), title, ui::font::Heading, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg()); // the one header of every tray popup (mixer, network, power, quick settings)
    ui::divider(c, 0, (float)r.right, (float)px(52));
    int y = px(52);
    if (mode == 1) {
        if (!pending && wired.empty() && !wifiPresent) {
            RECT line{px(16), y, r.right - px(16), y + px(56)}; // the shared empty state: an icon over one line (design system, section 9)
            ui::icons::emptyState(c, line, 0xE839, netError.empty() ? std::wstring(tr::pick(L"No network adapter", L"Нет сетевого адаптера")) : netError);
        }
        if (!pending && wifiPresent && wifiOn && networks.empty() && !items.empty()) {
            int top = items.back().box.top - px(40) - (notice.empty() ? 0 : px(24));
            RECT line{px(16), top, r.right - px(16), top + px(40)};
            // Nothing came for a while (or Windows refused): say why instead of searching forever.
            bool refused = wifiListError == ERROR_ACCESS_DENIED || wifiScanError == ERROR_ACCESS_DENIED;
            bool stale = lastScan > 0 && nowMs() - openedAt > 15000;
            std::wstring text = refused ? std::wstring(tr::pick(L"Windows hides networks: turn on location access in Settings → Privacy → Location",
                                                                  L"Windows скрывает сети: включите доступ к геопозиции (Параметры → Конфиденциальность → Расположение)"))
                              : stale   ? std::wstring(tr::pick(L"No networks found nearby", L"Сети поблизости не найдены"))
                                        : std::wstring(tr::pick(L"Looking for networks…", L"Поиск сетей…"));
            if (refused) line.bottom += px(24);
            c.paragraph(text, line, ui::font::Caption, c.fg(ui::alpha::TextDim));
        }
        if (pending) {
            RECT ask{px(16), y + px(8), r.right - px(16), y + px(64)};
            c.paragraph(question(pending), ask, ui::font::Text, c.fg(.9f));
        }
    } else {
        RECT head{px(16), y + px(10), r.right - px(16), y + px(34)};
        c.text(powerHeadline, head, ui::font::Text, DWRITE_FONT_WEIGHT_MEDIUM, c.fg()); // a status line under the header, never larger than it
        if (batteryPercent >= 0) {
            RECT detail{px(16), y + px(34), r.right - px(16), y + px(56)};
            c.text(powerDetail, detail, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
            auto track = D2D1::RectF((float)px(16), (float)(y + px(64)), (float)(r.right - px(16)), (float)(y + px(70)));
            c.fill(track, 3, render::color(style.field));
            auto fill = track;
            fill.right = track.left + (track.right - track.left) * batteryPercent / 100.f;
            c.fill(fill, 3, batteryPercent <= 15 ? render::color(style.danger) : c.accent());
        }
        if (pending) {
            int top = px(batteryPercent >= 0 ? 84 : 40) + px(8) + y;
            RECT ask{px(16), top, r.right - px(16), top + px(56)};
            c.paragraph(question(pending), ask, ui::font::Text, c.fg(.9f));
        }
    }
    ui::FadeLayers fades(rt); // rows that fade alike share a layer, shown rows take none
    for (size_t i = 0; i < items.size(); ++i) {
        const auto& item = items[i];
        auto box = render::rect(item.box);
        float shownRow = ui::ease(i < appear.size() ? appear[i] : 1.f);
        fades.row(shownRow, 0, (1.f - shownRow) * 8 * s);
        ui::State state;
        state.hot = hot[i];
        state.pressed = press.of(item.id);
        if (item.id == WindowsSettings) {
            ui::divider(c, 0, (float)r.right, (float)item.box.top);
            ui::pressShade(c, ui::pressedBox(box, state.pressed, s), ui::radius::Base, state.pressed);
            c.text(tr::get(tr::OpenWindowsSettings), item.box, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM,
                   c.accent(motion::lerp(ui::alpha::TextDim, 1.f, hot[i])), DWRITE_TEXT_ALIGNMENT_CENTER);
        } else if (item.id == Confirm || item.id == Cancel) {
            ui::button(c, box, tr::get(item.id == Confirm ? tr::Confirm : tr::Cancel),
                       item.id == Confirm ? (pending == Shutdown ? ui::Kind::Destructive : ui::Kind::Primary) : ui::Kind::Normal, state);
        } else if (item.id >= NetworkRow) {
            const auto& network = networks[item.id - NetworkRow];
            bool connecting = !network.connected && network.ssid == connectingTo;
            std::wstring detail = network.connected ? tr::get(tr::NetUp)
                                  : connecting      ? tr::pick(L"Connecting…", L"Подключение…")
                                  : network.saved   ? tr::pick(L"Saved", L"Сохранена")
                                  : network.secured ? tr::pick(L"Secured", L"Защищённая")
                                                    : tr::pick(L"Open", L"Открытая");
            ui::row(c, box, network.ssid, detail, nullptr, false, state, false, 26.f * s);
            float cy = (box.top + box.bottom) / 2, left = box.left + px(12);
            signalBars(c, D2D1::RectF(left, cy - 6 * s, left + 16 * s, cy + 6 * s), network.signal,
                       network.connected ? c.accent() : c.fg(.75f));
            if (network.secured) padlock(c, left + 18 * s, cy + 3 * s, c.fg(.6f));
        } else if (item.id == WifiToggle) {
            ui::row(c, box, L"Wi-Fi", L"", nullptr, false, state);
            float th = 20 * s, tw = 36 * s, cy = (box.top + box.bottom) / 2;
            ui::toggle(c, D2D1::RectF(box.right - px(12) - tw, cy - th / 2, box.right - px(12), cy + th / 2), wifiOn, state);
        } else if (item.id >= WiredRow) {
            const auto& link = wired[item.id - WiredRow];
            ui::row(c, box, link.name, tr::get(tr::NetUp), nullptr, false, state, false, 16.f * s);
            float cy = (box.top + box.bottom) / 2, cx = box.left + px(12) + 4 * s;
            c.fill(D2D1::RectF(cx - 4 * s, cy - 4 * s, cx + 4 * s, cy + 4 * s), 4, c.accent());
        } else {
            const wchar_t* label = item.id == Lock ? tr::get(tr::PowerLock) : item.id == SleepAction ? tr::get(tr::PowerSleep)
                                   : item.id == SignOut ? tr::get(tr::PowerSignOut) : item.id == Restart ? tr::get(tr::PowerRestart)
                                                                                    : tr::get(tr::PowerShutdown);
            bool danger = item.id == Shutdown; // red marks the one action that turns the computer off (owner, R4: restart is calm)
            ui::row(c, box, label, L"", nullptr, false, state, danger, 26.f * s);
            // A glyph per action like the network rows (design pass 7.11.2026: the rows were bare text): Segoe Fluent Icons
            // lock, moon, sign-out, restart, power.
            wchar_t glyph = item.id == Lock ? 0xE72E : item.id == SleepAction ? 0xE708 : item.id == SignOut ? 0xF3B1 : item.id == Restart ? 0xE777 : 0xE7E8;
            auto pressed = ui::pressedBox(box, state.press(), s);
            float left = pressed.left + px(12);
            RECT iconBox{(LONG)left, (LONG)pressed.top, (LONG)(left + 18 * s), (LONG)pressed.bottom};
            render::text(c.rt, c.write, std::wstring(1, glyph), iconBox, L"Segoe Fluent Icons",
                         15 * s, DWRITE_FONT_WEIGHT_NORMAL, danger ? render::color(style.danger) : c.fg(.8f), DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    }
    fades.end();
    if (keyed && selected >= 0 && selected < (int)items.size())
        ui::focusRing(c, render::rect(items[selected].box), items[selected].id == WindowsSettings ? ui::radius::Base : ui::radius::Row);
    if (!notice.empty()) {
        int top = items.empty() ? 0 : items.back().box.top - px(28);
        RECT line{px(16), top, r.right - px(16), top + px(20)};
        c.text(notice, line, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, render::color(style.danger));
    }
    if (flyout.on) flyout.end();
    else target.end();
}
// Eases the highlight and the open/close slide; the pump stops once everything has settled.
static void step() {
    double now = nowMs();
    float dt = lastTick ? (float)std::min((now - lastTick) / 1000.0, .05) : .016f;
    lastTick = now;
    bool busy = ui::popupMoving(openedAt, closingAt, closing, now);
    for (size_t i = 0; i < hot.size(); ++i) busy |= ui::approach(hot[i], (int)i == selected ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= press.step(dt, ui::reducedMotion());
    for (size_t i = 0; i < appear.size(); ++i) { // the same stagger and speed as the mixer rows
        bool turn = i == 0 || appear[i - 1] > .35f;
        busy |= ui::approach(appear[i], turn ? 1.f : 0.f, dt, ui::time::Open);
    }
    float goal = (float)contentHeight; // the mixer's height curve
    heightShown = ui::reducedMotion() ? goal : heightShown + (goal - heightShown) * (1.f - expf(-16.f * dt));
    if (fabsf(heightShown - goal) < .6f) heightShown = goal;
    busy |= heightShown != goal;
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
static void showNameTip(int index) {
    std::wstring name;
    if (index >= 0 && index < (int)items.size()) {
        int id = items[index].id;
        if (id >= NetworkRow && id - NetworkRow < (int)networks.size()) name = networks[id - NetworkRow].ssid;
        else if (id >= WiredRow && id < NetworkRow && id - WiredRow < (int)wired.size()) name = wired[id - WiredRow].name;
    }
    // Room for the name: the row minus the glyph in front and the status text behind it.
    float room = index >= 0 ? (items[index].box.right - items[index].box.left) - 140 * style.s : 0;
    if (name.empty() || !device.factories() || ui::measure(device.write, name, style.face, ui::font::Text * style.s) <= room) {
        tip.leave();
        return;
    }
    RECT anchor = items[index].box;
    MapWindowPoints(window, nullptr, (POINT*)&anchor, 2);
    tip.hover(device, style, name, anchor, placement.anchoredTop ? ui::TipSide::Below : ui::TipSide::Above);
}
static LRESULT CALLBACK proc(HWND w, UINT message, WPARAM a, LPARAM b) {
    switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            draw();
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_TIMER:
            if (a == AnimTimer) {
                frames.ack();
                step();
            } else if (a == DataTimer && !pending) {
                refreshData();
                if (mode == 1) scanWifi();
                relayout();
            }
            return 0;
        case WM_MOUSEMOVE: {
            int index = itemAt(GET_X_LPARAM(b), GET_Y_LPARAM(b));
            if (index != selected) {
                selected = index;
                keyed = false;
                wake();
                showNameTip(index);
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            tip.leave();
            press.up();
            selected = -1;
            wake();
            return 0;
        case WM_LBUTTONDOWN: {
            int index = itemAt(GET_X_LPARAM(b), GET_Y_LPARAM(b));
            if (index >= 0) {
                press.down(items[index].id);
                wake();
                activate(items[index].id);
            }
            return 0;
        }
        case WM_LBUTTONUP:
        case WM_CAPTURECHANGED:
            if (press.held) {
                press.up();
                wake();
            }
            return 0;
        case WM_KEYDOWN:
            if (a == VK_ESCAPE) startClose();
            else if ((a == VK_DOWN || a == VK_UP || a == VK_TAB) && !items.empty()) {
                int count = (int)items.size(), step = a == VK_UP || (a == VK_TAB && GetKeyState(VK_SHIFT) < 0) ? count - 1 : 1;
                selected = selected < 0 ? (step == 1 ? 0 : count - 1) : (selected + step) % count;
                keyed = true;
                wake();
            } else if ((a == VK_RETURN || a == VK_SPACE) && selected >= 0) activate(items[selected].id);
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(a) == WA_INACTIVE) {
                if (activated) startClose();
            } else
                activated = true;
            return 0;
        case WM_MOUSEACTIVATE: return MA_ACTIVATE;
        case WM_CLOSE: startClose(); return 0;
        case WM_DESTROY:
            tip.destroy();
            frames.stop();
            KillTimer(w, DataTimer);
            flyout.detach();
            render::release(target.target);
            wlan::closeClient();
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
    if (args) {
        for (int i = 1; i < argc; ++i) {
            if (!wcscmp(args[i], L"--config") && i + 1 < argc)
                configPath = args[++i];
            else if (!wcscmp(args[i], L"--anchor") && i + 2 < argc) {
                anchorX = _wtoi(args[++i]);
                anchorY = _wtoi(args[++i]);
                anchored = true;
            } else if (!wcscmp(args[i], L"--sound"))
                mode = 0;
            else if (!wcscmp(args[i], L"--network"))
                mode = 1;
            else if (!wcscmp(args[i], L"--power-action") && i + 1 < argc) {
                mode = 2;
                auto name = std::wstring(args[++i]);
                headlessAction = name == L"lock" ? Lock : name == L"sleep" ? SleepAction : name == L"restart" ? Restart : name == L"shutdown" ? Shutdown : name == L"signout" ? SignOut : 0;
            } else if (!wcscmp(args[i], L"--power"))
                mode = 2;
        }
        LocalFree(args);
    }
    if (mode == 0) { // the volume mixer is its own Direct2D window
        auto mixerArguments = L"--config \"" + configPath + L"\"";
        launchNow(nullptr, L"NotNowMixer.exe", mixerArguments.c_str());
        if (SUCCEEDED(com)) CoUninitialize();
        return 0;
    }
    tr::setLanguage(ini(configPath.c_str(), L"ui", L"language", L"auto"));
    if (headlessAction) {
        performAction(headlessAction);
        if (notice.empty()) { // done; a refusal falls through to the power window, which shows it
            if (SUCCEEDED(com)) CoUninitialize();
            return 0;
        }
    }
    target.software = true; // small flyout: skip the ~190 ms GPU driver load of a fresh process
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"NotNow.Control";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)); // the program's own icon in the title bar, taskbar and Alt+Tab
    RegisterClassW(&wc);
    bool glassOn = glass::Flyout::want(configPath.c_str()) && device.ready(); // glass: composition window, no layered alpha
    window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | (glassOn ? WS_EX_NOREDIRECTIONBITMAP : WS_EX_LAYERED), wc.lpszClassName,
                             tr::get(mode == 1 ? tr::CtlNetworkTitle : tr::CtlPowerTitle), WS_POPUP, 0, 0, 100, 100, nullptr,
                             nullptr, instance, nullptr);
    if (!window) {
        if (SUCCEEDED(com)) CoUninitialize();
        return 1;
    }
    dpi = GetDpiForWindow(window);
    style.init(configPath.c_str(), dpi);
    if (glassOn) flyout.enable(window, style.bg);
    DWORD corner = ui::radius::windowCorners(); // as round as the cards inside ([appearance] cornerRadius)
    DwmSetWindowAttribute(window, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof(corner));
    COLORREF border = ui::blend(style.bg, style.fg, (int)(ui::alpha::Border * 100));
    if (!glassOn) DwmSetWindowAttribute(window, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof(border)); // glass: the card draws its own edge
    refreshData();
    if (mode == 1) scanWifi(); // fresh results arrive within a few seconds; the data timer picks them up
    layout(px(340));
    place();
    heightShown = (float)std::min(contentHeight, px(52 + 44)); // header and first row, then it grows like the mixer
    openedAt = nowMs();
    applyGeometry();
    ShowWindow(window, SW_SHOWNA);
    SetForegroundWindow(window);
    SetTimer(window, DataTimer, 2000, nullptr);
    wake();
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (SUCCEEDED(com)) CoUninitialize();
    return 0;
}
