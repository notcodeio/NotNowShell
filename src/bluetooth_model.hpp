#pragma once
// Pure logic of the Bluetooth page of the quick settings (NotNowQuick.exe): what kind a paired device is, whether the page can
// connect it, what its row says, the order of the rows, the empty states and when a connection attempt is over. No Win32 calls,
// so the unit tests cover it (tests/bluetooth_tests.hpp). The Windows side lives in bluetooth_devices.hpp.
#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <string>
#include <vector>
#include "strings.hpp"
namespace bt {
enum class Kind { Other, Headphones, Speaker, Mouse, Keyboard, Gamepad, Phone, Computer };
// Class of Device of classic Bluetooth (Bluetooth Assigned Numbers, "Baseband"): major class in bits 8..12, minor in bits 2..7.
inline Kind kindOfClass(unsigned long cod) {
    unsigned major = (cod >> 8) & 0x1F, minor = (cod >> 2) & 0x3F;
    switch (major) {
        case 0x01: return Kind::Computer;
        case 0x02: return Kind::Phone;
        case 0x04: // audio/video: headsets, hands-free, headphones are worn; loudspeakers, hi-fi, car audio are not
            return minor == 0x01 || minor == 0x02 || minor == 0x06 ? Kind::Headphones : Kind::Speaker;
        case 0x05: { // peripheral: bits 6..7 keyboard / pointing, bits 2..5 the device type
            unsigned upper = (minor >> 4) & 0x03, type = minor & 0x0F;
            if (type == 0x01 || type == 0x02) return Kind::Gamepad; // joystick, gamepad
            if (upper == 0x01) return Kind::Keyboard;
            if (upper == 0x02) return Kind::Mouse;
            if (upper == 0x03) return Kind::Keyboard; // combo keyboard and pointing device
            return Kind::Other;
        }
        default: return Kind::Other;
    }
}
// A name says it when the class does not (devices with low energy have no class of device here).
inline Kind kindOfName(const std::wstring& name) {
    std::wstring low = name;
    for (auto& c : low) // towlower of the "C" locale leaves Cyrillic as it is
        c = c >= 0x410 && c <= 0x42F ? (wchar_t)(c + 0x20) : c == 0x401 ? (wchar_t)0x451 : (wchar_t)towlower(c);
    auto has = [&](const wchar_t* word) { return low.find(word) != std::wstring::npos; };
    if (has(L"mouse") || has(L"мыш")) return Kind::Mouse;
    if (has(L"keyboard") || has(L"клавиатур") || has(L"keys")) return Kind::Keyboard;
    if (has(L"controller") || has(L"gamepad") || has(L"геймпад")) return Kind::Gamepad;
    if (has(L"buds") || has(L"headphone") || has(L"headset") || has(L"earbud") || has(L"airpods") || has(L"наушник")) return Kind::Headphones;
    if (has(L"speaker") || has(L"колонк")) return Kind::Speaker;
    return Kind::Other;
}
// "407218CC7D1C" as Windows writes a Bluetooth address into device and endpoint ids (lower case, no separators).
inline std::wstring addressText(unsigned long long address) {
    wchar_t text[16]{};
    swprintf(text, 16, L"%012llx", address & 0xFFFFFFFFFFFFull);
    return text;
}
// Does an id (an audio filter, an endpoint, a device instance) name this address? It must stand alone: a run of exactly twelve
// hexadecimal digits, so that a longer number that merely contains it does not count.
inline bool idHasAddress(const std::wstring& id, unsigned long long address) {
    if (!address) return false;
    auto want = addressText(address);
    auto hex = [](wchar_t c) { return iswxdigit(c) != 0; };
    for (size_t at = 0; at + 12 <= id.size(); ++at) {
        if (at > 0 && hex(id[at - 1])) continue;
        if (_wcsnicmp(id.c_str() + at, want.c_str(), 12)) continue;
        if (at + 12 < id.size() && hex(id[at + 12])) continue;
        return true;
    }
    return false;
}
enum class Attempt { None, Connecting, Disconnecting, Failed };
enum class Failure { None, NoAnswer, Refused, RadioOff, StillConnected };
struct Device {
    unsigned long long address = 0;
    std::wstring name;
    Kind kind = Kind::Other;
    bool lowEnergy = false; // a Bluetooth LE device: listed with its state and charge, never connected from here
    bool connected = false;
    int endpoints = 0;      // sound outputs and inputs Windows made for it; > 0: the page can connect and disconnect it
    int percent = -1;       // charge 0..100, -1 unknown
    Attempt attempt = Attempt::None;
    Failure failure = Failure::None;
    bool wanted = false;    // what the last attempt asked for: connected (true) or not
};
// Connected, as the page means it: a sound device counts when its sound goes there (an active endpoint), not when only its
// remote control link is up; a device without endpoints counts by the link of the radio.
inline bool connectedOf(bool link, int endpoints, int activeEndpoints) { return endpoints > 0 ? activeEndpoints > 0 : link; }
// Only sound devices are connected and disconnected from the page (the documented one-shot reconnect of Bluetooth audio);
// mice, keyboards and devices with low energy have no such way and only show their state.
inline bool canToggle(const Device& d) {
    return d.endpoints > 0 && !d.lowEnergy && d.attempt != Attempt::Connecting && d.attempt != Attempt::Disconnecting;
}
inline std::wstring chargeText(int percent) { return percent >= 0 ? std::to_wstring(std::min(percent, 100)) + L" %" : L""; }
// The second line of a row.
inline std::wstring stateText(const Device& d, bool russian) {
    auto pick = [&](const wchar_t* en, const wchar_t* ru) { return std::wstring(russian ? ru : tr::translate(en)); };
    switch (d.attempt) {
        case Attempt::Connecting: return pick(L"Connecting…", L"Подключение…");
        case Attempt::Disconnecting: return pick(L"Disconnecting…", L"Отключение…");
        case Attempt::Failed:
            switch (d.failure) {
                case Failure::NoAnswer: return pick(L"No answer — switch it on", L"Не отвечает — включите его");
                case Failure::RadioOff: return pick(L"Bluetooth is off", L"Bluetooth выключен");
                case Failure::StillConnected: return pick(L"Could not disconnect", L"Не удалось отключить");
                default: return pick(L"Windows could not connect it", L"Windows не смогла подключить");
            }
        default: break;
    }
    std::wstring state = d.connected ? pick(L"Connected", L"Подключено") : d.lowEnergy ? pick(L"Paired", L"Сопряжено") : pick(L"Not connected", L"Не подключено");
    if (d.percent >= 0) state += L" · " + chargeText(d.percent);
    return state;
}
// The word at the right of a row that can be pressed; empty for rows that only show their state.
inline std::wstring actionText(const Device& d, bool russian) {
    if (d.endpoints <= 0 || d.lowEnergy) return L"";
    if (d.attempt == Attempt::Connecting || d.attempt == Attempt::Disconnecting) return L"";
    if (d.attempt == Attempt::Failed) return russian ? L"Повторить" : tr::translate(L"Retry");
    return d.connected ? (russian ? L"Отключить" : tr::translate(L"Disconnect")) : (russian ? L"Подключить" : tr::translate(L"Connect"));
}
// What a press on the row asks for: connect a device that is not connected, disconnect one that is; a failed attempt repeats.
inline bool pressWants(const Device& d) {
    if (d.attempt == Attempt::Failed) return d.wanted;
    return !d.connected;
}
// Connected first, then the ones the page can connect, then by name.
inline void sortDevices(std::vector<Device>& list) {
    std::stable_sort(list.begin(), list.end(), [](const Device& a, const Device& b) {
        if (a.connected != b.connected) return a.connected;
        bool ta = a.endpoints > 0 && !a.lowEnergy, tb = b.endpoints > 0 && !b.lowEnergy;
        if (ta != tb) return ta;
        return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    });
}
// The charge Windows keeps for a Bluetooth device is read by its name (device_battery.hpp): the first reading of that name.
struct Charge {
    std::wstring name;
    int percent = -1;
};
inline int chargeOf(const std::wstring& name, const std::vector<Charge>& charges) {
    for (const auto& c : charges)
        if (!name.empty() && !_wcsicmp(c.name.c_str(), name.c_str())) return c.percent;
    return -1;
}
// A new reading of the list keeps the attempts the page is running or has failed (the reading knows nothing of them).
inline void keepAttempts(std::vector<Device>& fresh, const std::vector<Device>& old) {
    for (auto& d : fresh)
        for (const auto& o : old)
            if (o.address == d.address) {
                d.attempt = o.attempt;
                d.failure = o.failure;
                d.wanted = o.wanted;
            }
}
// ---- Empty states ---------------------------------------------------------------------------------------------------------
enum class Empty { None, Loading, NoAdapter, RadioOff, NoDevices };
inline Empty emptyOf(bool loaded, bool adapter, bool radioOn, size_t count) {
    if (!loaded) return Empty::Loading;
    if (!adapter) return Empty::NoAdapter;
    if (!radioOn) return Empty::RadioOff;
    return count ? Empty::None : Empty::NoDevices;
}
inline std::wstring emptyText(Empty e, bool russian) {
    switch (e) {
        case Empty::NoAdapter: return russian ? L"Bluetooth-адаптер не найден" : tr::translate(L"No Bluetooth adapter found");
        case Empty::RadioOff: return russian ? L"Bluetooth выключен" : tr::translate(L"Bluetooth is off"); // the tile that switches it on is one step back
        case Empty::NoDevices: return russian ? L"Нет сопряжённых устройств" : tr::translate(L"No paired devices");
        default: return L"";
    }
}
// ---- A connection attempt ---------------------------------------------------------------------------------------------------
// After the request the worker waits for Windows to tell that the state changed. A device that is off or out of reach does not
// answer: after `limitMs` the attempt is over and the row says why.
enum class Progress { Waiting, Done, Failed };
constexpr double AttemptLimitMs = 25000;
inline Progress progressOf(bool wanted, bool connectedNow, double elapsedMs, double limitMs = AttemptLimitMs) {
    if (connectedNow == wanted) return Progress::Done;
    return elapsedMs >= limitMs ? Progress::Failed : Progress::Waiting;
}
inline Failure failureOf(bool wanted, bool radioOn, bool requestAccepted) {
    if (!radioOn) return Failure::RadioOff;
    if (!requestAccepted) return Failure::Refused;
    return wanted ? Failure::NoAnswer : Failure::StillConnected;
}
} // namespace bt
