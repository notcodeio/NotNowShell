#pragma once
// Charge of the wireless keyboard, mouse, game controller and headset, for the "Devices" card of the quick settings.
// Six sources, tried in this order; a device that none of them can read is not listed:
//  * Logitech devices behind a receiver (Bolt, Unifying, Lightspeed) or connected directly: HID++ 2.0 (features 0x1004 unified
//    battery and 0x1000 battery level status), read-only questions to the receiver's vendor interface. Checked on a MX Keys.
//  * Mice of the Compx family (LAMZU Maya, Thorn, Atlantis, vendor 0x3554): the read-only battery query (report 8, command 4)
//    of the community's reverse engineering; the answer holds a coarse percentage, a charging state and the voltage. Checked
//    on a Maya with the 1K receiver.
//  * Razer mice and keyboards (vendor 0x1532, wireless or on a cable): the read-only power commands of the feature report that
//    the open-source drivers use (class 7, commands 0x80 level and 0x84 charging).
//  * Sony DualSense and DualSense Edge, by cable or Bluetooth: the battery byte of the input report (Windows does not list it).
//  * Bluetooth devices that tell Windows their charge (the property the Settings app reads): any keyboard, mouse or headset.
//  * Xbox-style controllers through XInput (level in four steps).
// Everything blocks on the device, so it must run on a worker thread, never on a UI thread. The pure parts are tested in
// tests/device_battery_tests.hpp.
#include <windows.h>
#include <setupapi.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <algorithm>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <string>
#include <vector>

namespace battery {
enum class Kind { Other, Keyboard, Mouse, Gamepad, Headset };
struct Device {
    std::wstring name;
    Kind kind = Kind::Other;
    int percent = -1;  // 0..100, -1 unknown
    int charging = -1; // 1 charging, 0 not, -1 unknown
    long long ageSeconds = 0; // > 0: not read just now (the device sleeps), this is the last value it gave
    std::wstring key;         // the same hardware under every reading (receiver + slot), "" when a source has none: names alone are not stable
};
// ---- Pure parts -------------------------------------------------------------------------------------------------------------
// HID++ 2.0 long report (20 bytes): 0x11, device index, feature index, function << 4 | software id, parameters.
inline std::vector<unsigned char> hidppRequest(int device, int featureIndex, int function, int softwareId, const unsigned char* args = nullptr, int count = 0) {
    std::vector<unsigned char> out(20, 0);
    out[0] = 0x11;
    out[1] = (unsigned char)device;
    out[2] = (unsigned char)featureIndex;
    out[3] = (unsigned char)((function << 4) | (softwareId & 0x0F));
    for (int i = 0; i < count && i < 16; ++i) out[4 + i] = args[i];
    return out;
}
// Is `in` (20 bytes) the answer to that request? Copies the 16 payload bytes. An HID++ error answer (feature index 0xFF) is no answer.
inline bool hidppAnswer(const unsigned char* in, int device, int featureIndex, int function, int softwareId, unsigned char* payload) {
    if (in[0] != 0x11 || in[1] != (unsigned char)device) return false;
    if (in[2] == featureIndex && in[3] == (unsigned char)((function << 4) | (softwareId & 0x0F))) {
        memcpy(payload, in + 4, 16);
        return true;
    }
    return false;
}
// Unified battery (0x1004, function 1): state of charge in percent, then level bits, then the charging state.
// Battery level status (0x1000, function 0): discharge level in percent, next level, status. Both end in the same status codes.
inline bool chargingFromStatus(int status) { return status == 1 || status == 2 || status == 3 || status == 4; }
// HID++ device type of IDeviceTypeAndName function 2.
inline Kind kindFromHidppType(int type) {
    switch (type) {
        case 0: case 2: return Kind::Keyboard; // keyboard, numpad
        case 3: case 4: case 5: return Kind::Mouse; // mouse, trackpad, trackball
        case 8: case 9: return Kind::Headset; // headset, speaker phone
        default: return Kind::Other;
    }
}
// Compx: report 8, command 4, 17 bytes, the last one a checksum.
inline std::vector<unsigned char> compxRequest() {
    std::vector<unsigned char> out(17, 0);
    out[0] = 8;
    out[1] = 4;
    unsigned sum = 0;
    for (int i = 0; i < 16; ++i) sum += out[i];
    out[16] = (unsigned char)((0x55 - sum) & 0xFF);
    return out;
}
inline bool compxAnswer(const unsigned char* in, int& percent, int& charging, int& millivolts) {
    if (in[0] != 8 || in[1] != 4) return false;
    unsigned sum = 0;
    for (int i = 0; i < 16; ++i) sum += in[i];
    if (in[16] != (unsigned char)((0x55 - sum) & 0xFF)) return false; // a damaged or foreign report
    percent = std::clamp<int>(in[6], 0, 100);
    charging = in[7] == 1 || in[7] == 2 ? 1 : 0; // 0 discharging, 1 charging, 2 full (on the charger)
    millivolts = (in[8] << 8) | in[9];
    return true;
}
// Razer (vendor 0x1532): a 90-byte feature report: status, transaction id, 2 bytes of remaining packets, protocol type, data size,
// command class, command id, 80 bytes of arguments, a checksum (xor of bytes 2..87), a reserved byte. Battery level is class 7 command 0x80
// (argument 1, 0..255), charging is class 7 command 0x84 (argument 1). Both are read-only questions. The transaction id depends on the model.
inline std::vector<unsigned char> razerRequest(int transaction, int commandId) {
    std::vector<unsigned char> out(90, 0);
    out[1] = (unsigned char)transaction;
    out[5] = 2;    // data size
    out[6] = 0x07; // command class: power
    out[7] = (unsigned char)commandId;
    unsigned char crc = 0;
    for (int i = 2; i < 88; ++i) crc ^= out[i];
    out[88] = crc;
    return out;
}
// A successful answer (status 2) to this command; `value` is argument 1.
inline bool razerAnswer(const unsigned char* in, int commandId, int& value) {
    if (in[0] != 2 || in[6] != 0x07 || in[7] != (unsigned char)commandId) return false;
    unsigned char crc = 0;
    for (int i = 2; i < 88; ++i) crc ^= in[i];
    if (in[88] != crc) return false;
    value = in[9];
    return true;
}
inline int percentFromRazer(int value) { return std::clamp((value * 100 + 127) / 255, 0, 100); }
// Sony DualSense (0x054C: 0x0CE6, Edge 0x0DF2): the battery is the low nibble of one byte of the input report (0..10, tens of percent),
// the high nibble its state (0 discharging, 1 charging, 2 full). By cable the report is 0x01 (byte 53); by Bluetooth the full report is
// 0x31 (byte 54), which the controller sends once the "calibration" feature report 0x05 has been read (a plain read-only question).
inline bool dualsenseBattery(const unsigned char* in, int length, int& percent, int& charging) {
    int at = in[0] == 0x01 ? 53 : in[0] == 0x31 ? 54 : -1;
    if (at < 0 || length <= at) return false;
    int level = in[at] & 0x0F, state = in[at] >> 4;
    if (state > 2) return false; // an error state of the gauge
    percent = state == 2 ? 100 : std::min(level * 10 + 5, 100);
    charging = state == 0 ? 0 : 1;
    return true;
}
// XInput reports a level in four steps: nothing better than a representative percentage.
inline int percentFromXInputLevel(int level) {
    switch (level) {
        case 0: return 5;   // empty
        case 1: return 25;  // low
        case 2: return 60;  // medium
        default: return 100; // full
    }
}
// ---- Windows parts ----------------------------------------------------------------------------------------------------------
namespace detail {
struct Interface {
    std::wstring path;
    HIDD_ATTRIBUTES attributes{sizeof(HIDD_ATTRIBUTES)};
    HIDP_CAPS caps{};
};
inline std::vector<Interface> interfaces() {
    std::vector<Interface> list;
    GUID guid;
    HidD_GetHidGuid(&guid);
    auto set = SetupDiGetClassDevsW(&guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return list;
    SP_DEVICE_INTERFACE_DATA data{sizeof(data)};
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(set, nullptr, &guid, i, &data); ++i) {
        DWORD need = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &data, nullptr, 0, &need, nullptr);
        std::vector<unsigned char> buffer(need);
        auto detail = (SP_DEVICE_INTERFACE_DETAIL_DATA_W*)buffer.data();
        detail->cbSize = sizeof(*detail);
        if (!SetupDiGetDeviceInterfaceDetailW(set, &data, detail, need, nullptr, nullptr)) continue;
        Interface entry;
        entry.path = detail->DevicePath;
        HANDLE probe = CreateFileW(entry.path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (probe == INVALID_HANDLE_VALUE) continue;
        HidD_GetAttributes(probe, &entry.attributes);
        PHIDP_PREPARSED_DATA preparsed = nullptr;
        if (HidD_GetPreparsedData(probe, &preparsed)) {
            HidP_GetCaps(preparsed, &entry.caps);
            HidD_FreePreparsedData(preparsed);
        }
        CloseHandle(probe);
        list.push_back(entry);
    }
    SetupDiDestroyDeviceInfoList(set);
    return list;
}
inline std::wstring productOf(const std::wstring& path) {
    std::wstring name;
    HANDLE probe = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (probe == INVALID_HANDLE_VALUE) return name;
    wchar_t text[128]{};
    if (HidD_GetProductString(probe, text, sizeof(text))) name = text;
    CloseHandle(probe);
    return name;
}
// One request, one answer; false after `ms` without a matching reply. Reads from our own handle, so another program that talks to
// the same device (the vendor's own software) does not lose its replies.
inline bool exchange(HANDLE handle, const std::vector<unsigned char>& out, unsigned char* in, DWORD inLength, DWORD ms, bool (*accept)(const unsigned char*, void*), void* context) {
    OVERLAPPED write{};
    write.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    DWORD done = 0;
    bool sent = WriteFile(handle, out.data(), (DWORD)out.size(), &done, &write) != 0;
    if (!sent && GetLastError() == ERROR_IO_PENDING) sent = WaitForSingleObject(write.hEvent, 300) == WAIT_OBJECT_0;
    if (!sent) CancelIo(handle);
    CloseHandle(write.hEvent);
    if (!sent) return false;
    DWORD end = GetTickCount() + ms;
    while ((int)(end - GetTickCount()) > 0) {
        OVERLAPPED read{};
        read.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        memset(in, 0, inLength);
        BOOL ok = ReadFile(handle, in, inLength, &done, &read);
        bool got = ok != 0;
        if (!ok && GetLastError() == ERROR_IO_PENDING) {
            got = WaitForSingleObject(read.hEvent, std::max(1, (int)(end - GetTickCount()))) == WAIT_OBJECT_0;
            if (got) GetOverlappedResult(handle, &read, &done, FALSE);
            else CancelIo(handle);
        }
        CloseHandle(read.hEvent);
        if (!got) return false;
        if (accept(in, context)) return true;
    }
    return false;
}
struct HidppAsk {
    int device, feature, function, softwareId;
    unsigned char payload[16];
    bool error = false;
};
inline bool hidppAccept(const unsigned char* in, void* context) {
    auto ask = (HidppAsk*)context;
    if (hidppAnswer(in, ask->device, ask->feature, ask->function, ask->softwareId, ask->payload)) return true;
    // an error answer to this very request ends the wait (the device does not know the feature)
    if (in[0] == 0x11 && in[1] == (unsigned char)ask->device && in[2] == 0xFF && in[3] == 0 + ask->feature && in[4] == (unsigned char)((ask->function << 4) | ask->softwareId)) {
        ask->error = true;
        return true;
    }
    return false;
}
inline bool hidpp(HANDLE handle, int device, int feature, int function, const unsigned char* args, int count, unsigned char* payload, DWORD ms = 250) {
    static unsigned char counter = 0;
    counter = (unsigned char)(counter % 14 + 1); // a new software id per question: an old late answer is never taken for this one
    HidppAsk ask{device, feature, function, counter, {}};
    unsigned char in[64]{};
    if (!exchange(handle, hidppRequest(device, feature, function, counter, args, count), in, 20, ms, hidppAccept, &ask) || ask.error) return false;
    memcpy(payload, ask.payload, 16);
    return true;
}
inline void readLogitech(const Interface& face, std::vector<Device>& found) {
    HANDLE handle = CreateFileW(face.path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return;
    // Devices of a receiver are numbered 1..6; a device that talks to the computer itself answers as 0xFF. All of them are asked
    // at once (IRoot.GetProtocolVersion) and only those that answer are questioned further: an empty slot costs nothing.
    std::vector<int> present;
    for (int round = 0; round < 2 && present.empty(); ++round) { // a keyboard that has just woken up misses the first ping
    for (int device : {1, 2, 3, 4, 5, 6, 0xFF}) {
        auto ping = hidppRequest(device, 0, 1, 0x0F);
        OVERLAPPED write{};
        write.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        DWORD done = 0;
        bool sent = WriteFile(handle, ping.data(), (DWORD)ping.size(), &done, &write) != 0;
        if (!sent && GetLastError() == ERROR_IO_PENDING) sent = WaitForSingleObject(write.hEvent, 300) == WAIT_OBJECT_0;
        if (!sent) CancelIo(handle);
        CloseHandle(write.hEvent);
    }
    DWORD end = GetTickCount() + 350;
    while ((int)(end - GetTickCount()) > 0) {
        unsigned char in[64]{};
        OVERLAPPED read{};
        read.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        DWORD done = 0;
        BOOL ok = ReadFile(handle, in, 20, &done, &read);
        bool got = ok != 0;
        if (!ok && GetLastError() == ERROR_IO_PENDING) {
            got = WaitForSingleObject(read.hEvent, std::max(1, (int)(end - GetTickCount()))) == WAIT_OBJECT_0;
            if (got) GetOverlappedResult(handle, &read, &done, FALSE);
            else CancelIo(handle);
        }
        CloseHandle(read.hEvent);
        if (!got) break;
        if (in[0] == 0x11 && in[2] == 0 && in[3] == ((1 << 4) | 0x0F) && std::find(present.begin(), present.end(), (int)in[1]) == present.end()) present.push_back(in[1]);
    }
    }
    for (int device : present) {
        unsigned char data[16]{};
        int featureIndex = 0, kind = -1;
        bool unified = false;
        for (unsigned short id : {0x1004, 0x1000}) {
            unsigned char arg[2] = {(unsigned char)(id >> 8), (unsigned char)id};
            if (hidpp(handle, device, 0, 0, arg, 2, data, device == 0xFF ? 120 : 200) && data[0]) {
                featureIndex = data[0];
                unified = id == 0x1004;
                break;
            }
        }
        if (!featureIndex) continue;
        Device entry;
        unsigned char status[16]{};
        if (!hidpp(handle, device, featureIndex, unified ? 1 : 0, nullptr, 0, status)) continue;
        entry.percent = std::clamp<int>(status[0], 0, 100);
        entry.charging = chargingFromStatus(status[2]) ? 1 : 0;
        // Name and type of the device (feature 0x0005), when it will tell.
        unsigned char nameFeature[2] = {0x00, 0x05}, name[16]{};
        if (hidpp(handle, device, 0, 0, nameFeature, 2, name) && name[0]) {
            int nameIndex = name[0];
            unsigned char count[16]{}, type[16]{};
            if (hidpp(handle, device, nameIndex, 2, nullptr, 0, type)) kind = type[0];
            if (hidpp(handle, device, nameIndex, 0, nullptr, 0, count) && count[0]) {
                std::string text;
                for (int attempt = 0; attempt < 2 && (int)text.size() < std::min<int>(count[0], 48); ++attempt) { // a chunk that did not answer is asked once more: a cut name ("Wireless Keyboar") became a second device
                    text.clear();
                    for (int offset = 0; offset < count[0] && offset < 48; offset += 16) {
                        unsigned char arg = (unsigned char)offset, part[16]{};
                        if (!hidpp(handle, device, nameIndex, 1, &arg, 1, part)) break;
                        for (int k = 0; k < 16 && offset + k < count[0]; ++k) text += (char)part[k];
                    }
                }
                entry.name.assign(text.begin(), text.end());
            }
        }
        entry.kind = kindFromHidppType(kind);
        if (entry.name.empty()) entry.name = L"Logitech";
        entry.key = L"hidpp:" + face.path + L"#" + std::to_wstring(device);
        std::transform(entry.key.begin(), entry.key.end(), entry.key.begin(), towlower);
        found.push_back(entry);
    }
    CloseHandle(handle);
}
inline void readCompx(const Interface& face, std::vector<Device>& found) {
    HANDLE handle = CreateFileW(face.path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return;
    struct Context { int percent = 0, charging = 0, millivolts = 0; } context;
    unsigned char in[17]{};
    bool ok = exchange(handle, compxRequest(), in, 17, 400,
                       [](const unsigned char* report, void* c) {
                           auto x = (Context*)c;
                           return compxAnswer(report, x->percent, x->charging, x->millivolts);
                       },
                       &context);
    CloseHandle(handle);
    if (!ok) return;
    Device entry;
    entry.percent = context.percent;
    entry.charging = context.charging;
    entry.kind = Kind::Mouse;
    // The product string names the receiver ("LAMZU Pro 1K Receiver"): the brand and what it is, which is the mouse.
    entry.name = productOf(face.path);
    auto space = entry.name.find(L' ');
    entry.name = entry.name.empty() ? L"Mouse" : (space == std::wstring::npos ? entry.name : entry.name.substr(0, space)) + L" mouse";
    found.push_back(entry);
}
// One question as a feature report (report id 0 first); the answer is read back after the device has had time to compute it.
inline bool razerAsk(HANDLE handle, int transaction, int commandId, int& value) {
    auto request = razerRequest(transaction, commandId);
    std::vector<unsigned char> out(91, 0), in(91, 0);
    memcpy(out.data() + 1, request.data(), 90);
    if (!HidD_SetFeature(handle, out.data(), (ULONG)out.size())) return false;
    for (int wait = 0; wait < 4; ++wait) {
        Sleep(wait ? 40 : 60);
        if (!HidD_GetFeature(handle, in.data(), (ULONG)in.size())) return false;
        if (razerAnswer(in.data() + 1, commandId, value)) return true;
    }
    return false;
}
inline void readRazer(const Interface& face, std::vector<Device>& found) {
    HANDLE handle = CreateFileW(face.path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return;
    int level = 0;
    int transaction = 0;
    for (int candidate : {0x1F, 0x3F, 0xFF, 0x9F}) { // the id a model answers to
        if (razerAsk(handle, candidate, 0x80, level)) {
            transaction = candidate;
            break;
        }
    }
    if (!transaction) {
        CloseHandle(handle);
        return;
    }
    int charging = 0;
    bool known = razerAsk(handle, transaction, 0x84, charging);
    CloseHandle(handle);
    Device entry;
    entry.percent = percentFromRazer(level);
    entry.charging = known ? (charging ? 1 : 0) : -1;
    entry.name = productOf(face.path);
    if (entry.name.empty()) entry.name = L"Razer";
    // A receiver and a cable show the same mouse twice under different names: what answers last under the same name is kept.
    std::wstring lower = entry.name;
    std::transform(lower.begin(), lower.end(), lower.begin(), towlower);
    entry.kind = lower.find(L"keyboard") != std::wstring::npos || lower.find(L"blackwidow") != std::wstring::npos || lower.find(L"huntsman") != std::wstring::npos ? Kind::Keyboard
                 : lower.find(L"kraken") != std::wstring::npos || lower.find(L"headset") != std::wstring::npos                                                       ? Kind::Headset
                                                                                                                                                                       : Kind::Mouse;
    entry.key = L"razer:" + face.path;
    std::transform(entry.key.begin(), entry.key.end(), entry.key.begin(), towlower);
    bool twin = std::any_of(found.begin(), found.end(), [&](const Device& other) { return other.name == entry.name && other.kind == entry.kind; });
    if (!twin) found.push_back(entry);
}
inline void readDualSense(const Interface& face, std::vector<Device>& found) {
    HANDLE handle = CreateFileW(face.path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (handle == INVALID_HANDLE_VALUE) handle = CreateFileW(face.path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return;
    int length = face.caps.InputReportByteLength;
    if (length > 64) { // Bluetooth: the controller sends the short report until this question is asked
        std::vector<unsigned char> feature(std::max<int>(face.caps.FeatureReportByteLength, 41), 0);
        feature[0] = 0x05;
        HidD_GetFeature(handle, feature.data(), (ULONG)feature.size());
    }
    int percent = 0, charging = 0;
    bool ok = false;
    DWORD end = GetTickCount() + 1500;
    while (!ok && (int)(end - GetTickCount()) > 0) {
        std::vector<unsigned char> in(std::max(length, 64), 0);
        OVERLAPPED read{};
        read.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        DWORD done = 0;
        BOOL started = ReadFile(handle, in.data(), (DWORD)in.size(), &done, &read);
        bool got = started != 0;
        if (!started && GetLastError() == ERROR_IO_PENDING) {
            got = WaitForSingleObject(read.hEvent, std::max(1, (int)(end - GetTickCount()))) == WAIT_OBJECT_0;
            if (got) GetOverlappedResult(handle, &read, &done, FALSE);
            else CancelIo(handle);
        }
        CloseHandle(read.hEvent);
        if (!got) break;
        ok = dualsenseBattery(in.data(), (int)done, percent, charging);
    }
    CloseHandle(handle);
    if (!ok) return;
    Device entry;
    entry.name = face.attributes.ProductID == 0x0DF2 ? L"DualSense Edge" : L"DualSense";
    entry.kind = Kind::Gamepad;
    entry.percent = percent;
    entry.charging = charging;
    entry.key = L"dualsense:" + face.path;
    std::transform(entry.key.begin(), entry.key.end(), entry.key.begin(), towlower);
    // on a cable and over Bluetooth at once the same controller answers twice: the first answer is kept
    bool twin = std::any_of(found.begin(), found.end(), [&](const Device& other) { return other.name == entry.name && other.kind == Kind::Gamepad; });
    if (!twin) found.push_back(entry);
}
inline void readBluetooth(std::vector<Device>& found) {
    auto set = SetupDiGetClassDevsW(nullptr, L"BTHENUM", nullptr, DIGCF_PRESENT | DIGCF_ALLCLASSES);
    auto low = SetupDiGetClassDevsW(nullptr, L"BTHLE", nullptr, DIGCF_PRESENT | DIGCF_ALLCLASSES);
    // the property the Settings app shows as the battery of a Bluetooth device: {104EA319-6EE2-4701-BD47-8DDBF425BBE5}, 2
    const DEVPROPKEY key{{0x104EA319, 0x6EE2, 0x4701, {0xBD, 0x47, 0x8D, 0xDB, 0xF4, 0x25, 0xBB, 0xE5}}, 2};
    const DEVPROPKEY friendly{{0xA45C254E, 0xDF1C, 0x4EFD, {0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0}}, 14};
    for (HDEVINFO handle : {set, low}) {
        if (handle == INVALID_HANDLE_VALUE) continue;
        SP_DEVINFO_DATA info{sizeof(info)};
        for (DWORD i = 0; SetupDiEnumDeviceInfo(handle, i, &info); ++i) {
            DEVPROPTYPE type = 0;
            BYTE level = 0;
            if (!SetupDiGetDevicePropertyW(handle, &info, &key, &type, &level, sizeof(level), nullptr, 0) || type != DEVPROP_TYPE_BYTE || level > 100) continue;
            wchar_t text[200]{};
            Device entry;
            if (SetupDiGetDevicePropertyW(handle, &info, &friendly, &type, (PBYTE)text, sizeof(text) - 2, nullptr, 0)) entry.name = text;
            if (entry.name.empty()) entry.name = L"Bluetooth";
            entry.percent = level;
            bool known = std::any_of(found.begin(), found.end(), [&](const Device& other) { return other.name == entry.name; });
            if (!known) found.push_back(entry);
        }
        SetupDiDestroyDeviceInfoList(handle);
    }
}
inline void readXInput(std::vector<Device>& found) {
    struct Battery { BYTE type, level; };
    using GetBattery = DWORD(WINAPI*)(DWORD, BYTE, Battery*);
    HMODULE library = LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto get = library ? (GetBattery)GetProcAddress(library, "XInputGetBatteryInformation") : nullptr;
    if (!get) return;
    for (DWORD user = 0; user < 4; ++user) {
        Battery battery{};
        if (get(user, 0, &battery) != ERROR_SUCCESS) continue; // BATTERY_DEVTYPE_GAMEPAD = 0
        if (battery.type == 0 || battery.type == 1) continue;  // disconnected or wired: no battery to show
        Device entry;
        entry.name = user ? L"Gamepad " + std::to_wstring(user + 1) : L"Gamepad";
        entry.kind = Kind::Gamepad;
        entry.percent = percentFromXInputLevel(battery.level);
        found.push_back(entry);
    }
}
} // namespace detail
inline int rank(Kind kind) {
    switch (kind) {
        case Kind::Keyboard: return 1;
        case Kind::Mouse: return 2;
        case Kind::Gamepad: return 3;
        case Kind::Headset: return 4;
        default: return 5;
    }
}
// Everything that can be read now, in a stable order (keyboards, mice, controllers, headsets, others).
inline std::vector<Device> read() {
    std::vector<Device> found;
    for (const auto& face : detail::interfaces()) {
        if (face.attributes.VendorID == 0x046D && face.caps.UsagePage == 0xFF00 && face.caps.OutputReportByteLength == 20) detail::readLogitech(face, found);
        else if (face.attributes.VendorID == 0x3554 && face.caps.UsagePage == 0xFF02 && face.caps.OutputReportByteLength == 17) detail::readCompx(face, found);
        else if (face.attributes.VendorID == 0x1532 && face.caps.FeatureReportByteLength == 91) detail::readRazer(face, found);
        else if (face.attributes.VendorID == 0x054C && (face.attributes.ProductID == 0x0CE6 || face.attributes.ProductID == 0x0DF2) && face.caps.UsagePage == 1 && face.caps.Usage == 5) detail::readDualSense(face, found);
    }
    detail::readBluetooth(found);
    detail::readXInput(found);
    std::stable_sort(found.begin(), found.end(), [](const Device& a, const Device& b) { return rank(a.kind) < rank(b.kind); });
    return found;
}
// ---- Remembering ------------------------------------------------------------------------------------------------------------
// A keyboard that has gone to sleep does not answer: its last value stays in a small text file ("name TAB kind TAB percent TAB charging
// TAB time") and is shown as old until the device answers again; a device that has not been seen for three days is forgotten.
constexpr long long ForgetAfterSeconds = 3LL * 24 * 3600;
inline long long unixNow() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    return (((long long)ft.dwHighDateTime << 32) | ft.dwLowDateTime) / 10000000LL - 11644473600LL;
}
inline std::string toUtf8(const std::wstring& text) {
    if (text.empty()) return {};
    int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    std::string out(size, 0);
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), out.data(), size, nullptr, nullptr);
    return out;
}
inline std::wstring fromUtf8(const std::string& text) {
    if (text.empty()) return {};
    int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0);
    std::wstring out(size, 0);
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), (int)text.size(), out.data(), size);
    return out;
}
struct Remembered {
    Device device;
    long long seen = 0;
};
inline std::vector<Remembered> parseRemembered(const std::string& text) {
    std::vector<Remembered> list;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::vector<std::string> part;
        size_t from = 0;
        for (;;) {
            size_t tab = line.find('\t', from);
            part.push_back(line.substr(from, tab == std::string::npos ? std::string::npos : tab - from));
            if (tab == std::string::npos) break;
            from = tab + 1;
        }
        if ((part.size() != 5 && part.size() != 6) || part[0].empty()) continue;
        Remembered item;
        item.device.name = fromUtf8(part[0]);
        item.device.kind = (Kind)std::clamp(atoi(part[1].c_str()), 0, 4);
        item.device.percent = std::clamp(atoi(part[2].c_str()), 0, 100);
        item.device.charging = std::clamp(atoi(part[3].c_str()), -1, 1);
        item.seen = atoll(part[4].c_str());
        if (part.size() == 6) item.device.key = fromUtf8(part[5]);
        list.push_back(item);
    }
    return list;
}
inline std::string formatRemembered(const std::vector<Remembered>& list) {
    std::string text;
    for (const auto& item : list)
        text += toUtf8(item.device.name) + "\t" + std::to_string((int)item.device.kind) + "\t" + std::to_string(item.device.percent) + "\t" +
                std::to_string(item.device.charging) + "\t" + std::to_string(item.seen) + "\t" + toUtf8(item.device.key) + "\n";
    return text;
}
// Is `b` the hardware `a` was read from? Receivers and sources give a `key`; without one the names decide, and the names of one
// device are not stable (a cut name "Wireless Keyboar", the fallback "Logitech"): one name that begins the other, or the generic
// "Logitech" with the same value, is the same device.
inline bool sameDevice(const Device& a, const Device& b) {
    if (!a.key.empty() && !b.key.empty()) return a.key == b.key;
    if (a.kind != b.kind && a.kind != Kind::Other && b.kind != Kind::Other) return false;
    if (a.name == b.name) return true;
    auto begins = [](const std::wstring& shorter, const std::wstring& longer) {
        return shorter.size() >= 3 && longer.size() >= shorter.size() && !_wcsnicmp(longer.c_str(), shorter.c_str(), shorter.size());
    };
    if (begins(a.name, b.name) || begins(b.name, a.name)) return true;
    return (a.name == L"Logitech" || b.name == L"Logitech") && a.percent == b.percent && a.charging == b.charging;
}
// The fuller of two names of one device: the generic fallback gives way, a cut name gives way to the one it begins.
inline void keepBetterName(Device& into, const Device& other) {
    bool generic = into.name == L"Logitech" || into.name.empty();
    bool cut = other.name.size() > into.name.size() && !_wcsnicmp(other.name.c_str(), into.name.c_str(), into.name.size());
    if ((generic && other.name != L"Logitech" && !other.name.empty()) || cut) into.name = other.name;
    if (into.kind == Kind::Other) into.kind = other.kind;
}
// The devices that answer now, plus the sleeping ones seen within three days (with `ageSeconds`). `memory` is the previous file
// content; the new content is returned in `updated`. One piece of hardware is listed once however many names it was read under.
inline std::vector<Device> merge(const std::vector<Device>& live, const std::string& memory, long long now, std::string& updated) {
    auto previous = parseRemembered(memory);
    std::stable_sort(previous.begin(), previous.end(), [](const Remembered& a, const Remembered& b) { return a.seen > b.seen; }); // newest first
    std::vector<Remembered> next;
    std::vector<Device> result = live;
    for (auto& device : result) {
        for (const auto& old : previous)
            if (sameDevice(device, old.device)) keepBetterName(device, old.device);
        next.push_back({device, now});
    }
    std::vector<Remembered> sleepers;
    for (const auto& old : previous) {
        if (now - old.seen > ForgetAfterSeconds || old.seen > now) continue;
        if (std::any_of(live.begin(), live.end(), [&](const Device& d) { return sameDevice(d, old.device); })) continue;
        auto twin = std::find_if(sleepers.begin(), sleepers.end(), [&](const Remembered& k) { return sameDevice(k.device, old.device); });
        if (twin != sleepers.end()) { // an older reading of a device already kept (newest first): only its better name survives
            keepBetterName(twin->device, old.device);
            continue;
        }
        sleepers.push_back(old);
    }
    for (const auto& old : sleepers) {
        Device sleeping = old.device;
        sleeping.ageSeconds = std::max(1LL, now - old.seen);
        result.push_back(sleeping);
        next.push_back(old);
    }
    updated = formatRemembered(next);
    std::stable_sort(result.begin(), result.end(), [](const Device& a, const Device& b) { return rank(a.kind) < rank(b.kind); });
    return result;
}
// Low enough to warn: 15 % or less and not on a charger.
inline bool isLow(const Device& d) { return d.percent >= 0 && d.percent <= 15 && d.charging != 1; }
// What the memory file holds, without touching any device: the card can show it at once while the first live read runs.
inline std::vector<Device> readMemory(const std::wstring& file) {
    std::string memory;
    if (HANDLE f = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr); f != INVALID_HANDLE_VALUE) {
        char buffer[8192];
        DWORD got = 0;
        if (ReadFile(f, buffer, sizeof(buffer), &got, nullptr)) memory.assign(buffer, got);
        CloseHandle(f);
    }
    std::string unused;
    return merge({}, memory, unixNow(), unused);
}
inline std::vector<Device> readRemembering(const std::wstring& file) {

    std::string memory;
    if (HANDLE f = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr); f != INVALID_HANDLE_VALUE) {
        char buffer[8192];
        DWORD got = 0;
        if (ReadFile(f, buffer, sizeof(buffer), &got, nullptr)) memory.assign(buffer, got);
        CloseHandle(f);
    }
    std::string updated;
    auto result = merge(read(), memory, unixNow(), updated);
    if (updated != memory) {
        if (HANDLE f = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr); f != INVALID_HANDLE_VALUE) {
            DWORD put = 0;
            WriteFile(f, updated.data(), (DWORD)updated.size(), &put, nullptr);
            CloseHandle(f);
        }
    }
    return result;
}
} // namespace battery
