#pragma once
// Phone link (Android), the wire format. Pure logic, no Windows calls: unit-tested (tests/phone_tests.cpp) and mirrored byte for
// byte by the Android app (android/.../Link.java). docs/PHONE.md has the whole design.
//
// Transport: TCP, frames are "u32 length (big endian) + bytes". The first two frames (hello) are plain; everything after is
// "u64 counter (big endian) + AES-256-GCM(ciphertext + 16 byte tag)" with one key per direction (phone_crypto.hpp).
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace phone {
constexpr int Version = 1;
constexpr uint16_t TcpPort = 47390, DiscoveryPort = 47391;
constexpr uint32_t MaxFrame = 4u << 20;        // one frame; a file travels in chunks
constexpr uint64_t MaxFile = 2ull << 30;       // 2 GB per received file
constexpr size_t MaxText = 1u << 20;           // a text field (clipboard, typed text): 1M characters like the clipboard history
constexpr size_t PublicKeySize = 65;           // X9.62 uncompressed P-256 point: 04 | X | Y
constexpr size_t IdSize = 16;

// Hello (plain). Client: Hello, id, name, pub, mode. Server: Welcome, id, name, pub, status.
enum : uint8_t { Hello = 1, Welcome = 2 };
enum : uint8_t { ModeNormal = 0, ModePair = 1 };
enum : uint8_t { StatusOk = 0, StatusUnknown = 1, StatusBusy = 2 }; // Unknown: the phone is not paired and the PC is not in pairing mode

// Encrypted messages: first byte the type, then the fields written by Writer.
enum : uint8_t {
    Ready = 1,       // both sides, first message after the keys are set
    PairConfirm = 2, // the user pressed "same number" on that side
    PairDenied = 3,
    Ping = 4,
    ClipText = 10,   // text
    Notify = 11,     // key, app, title, text
    NotifyGone = 12, // key
    Key = 20,        // name: playpause next prev volup voldown mute lock sleep
    Mouse = 21,      // dx, dy (i32)
    Click = 22,      // button: 0 left, 1 right, 2 middle; count (1 or 2)
    Scroll = 23,     // dy (i32, lines * 10)
    TypeText = 24,   // text
    TypeKey = 25,    // name: enter backspace tab esc left right up down home end delete
    OpenUrl = 26,    // url (http or https only)
    Launch = 27,     // name of a program from the launcher
    AppsRequest = 28,
    Apps = 29,       // u32 count, names
    PcFileBegin = 35, // PC -> phone: name, u64 size
    PcFileData = 36,  // PC -> phone: bytes
    PcFileEnd = 37,   // PC -> phone: u8 ok
    AppIconRequest = 33, // name of a program of Apps
    AppIcon = 34,    // name, png bytes (empty when the program has no icon)
    FileBegin = 30,  // name, u64 size
    FileData = 31,   // bytes
    FileEnd = 32,    // u8 ok
    Info = 40,       // name, battery percent (i32, -1 unknown), charging (u8)
    ComputerRequest = 41, // phone -> PC: "which network cards can wake you?" (asked after Ready, so a PC that is off can be switched on later)
    Computer = 42,   // PC -> phone: u32 count (at most 3), then that many hardware addresses of 6 bytes each (Wake-on-LAN)
    StatusRequest = 43, // phone -> PC: "how are you?" (asked every few seconds while the Remote page is open)
    Status = 44,     // PC -> phone: see PcStatus
};

class Writer {
public:
    std::string out;
    Writer& u8(uint8_t v) { out.push_back((char)v); return *this; }
    Writer& u32(uint32_t v) { for (int s = 24; s >= 0; s -= 8) out.push_back((char)(v >> s)); return *this; }
    Writer& i32(int32_t v) { return u32((uint32_t)v); }
    Writer& u64(uint64_t v) { for (int s = 56; s >= 0; s -= 8) out.push_back((char)(v >> s)); return *this; }
    Writer& bytes(const std::string& v) { u32((uint32_t)v.size()); out += v; return *this; }
    Writer& raw(const void* data, size_t size) { out.append((const char*)data, size); return *this; }
};
class Reader {
public:
    Reader(const std::string& data, size_t at = 0) : data_(data), at_(at) {}
    bool ok() const { return ok_; }
    size_t left() const { return ok_ ? data_.size() - at_ : 0; }
    uint8_t u8() { return take(1) ? (uint8_t)data_[at_ - 1] : 0; }
    uint32_t u32() {
        uint32_t v = 0;
        if (!take(4)) return 0;
        for (int i = 4; i >= 1; --i) v = (v << 8) | (uint8_t)data_[at_ - i];
        return v;
    }
    int32_t i32() { return (int32_t)u32(); }
    uint64_t u64() {
        uint64_t v = 0;
        if (!take(8)) return 0;
        for (int i = 8; i >= 1; --i) v = (v << 8) | (uint8_t)data_[at_ - i];
        return v;
    }
    std::string bytes(size_t limit = MaxFrame) {
        uint32_t n = u32();
        if (!ok_ || n > limit || !take(n)) { ok_ = false; return {}; }
        return data_.substr(at_ - n, n);
    }
    std::string raw(size_t n) { return take(n) ? data_.substr(at_ - n, n) : std::string(); }
private:
    bool take(size_t n) {
        if (!ok_ || n > data_.size() - at_) { ok_ = false; return false; }
        at_ += n;
        return true;
    }
    const std::string& data_;
    size_t at_;
    bool ok_ = true;
};

// A growing byte buffer that yields complete frames; a length over MaxFrame poisons it (the connection is dropped).
class FrameReader {
public:
    void feed(const char* data, size_t size) { buffer_.append(data, size); }
    bool bad() const { return bad_; }
    bool next(std::string& frame) {
        if (bad_ || buffer_.size() < 4) return false;
        uint32_t n = 0;
        for (int i = 0; i < 4; ++i) n = (n << 8) | (uint8_t)buffer_[i];
        if (n > MaxFrame + 64) { bad_ = true; return false; }
        if (buffer_.size() < 4 + (size_t)n) return false;
        frame = buffer_.substr(4, n);
        buffer_.erase(0, 4 + (size_t)n);
        return true;
    }
private:
    std::string buffer_;
    bool bad_ = false;
};
inline std::string frame(const std::string& body) {
    Writer w;
    w.u32((uint32_t)body.size());
    w.out += body;
    return w.out;
}
// The six digits both screens show while pairing: from a SHA-256 of both public keys. Same number on both = nobody in the middle.
inline std::string pairingNumber(const unsigned char hash[32]) {
    uint32_t v = ((uint32_t)hash[0] << 24) | ((uint32_t)hash[1] << 16) | ((uint32_t)hash[2] << 8) | hash[3];
    char text[8];
    snprintf(text, sizeof text, "%06u", v % 1000000u);
    return text;
}
// ---- What the PC tells the phone about itself ----------------------------------------------------------------------------------
// Battery (a laptop; -1 when there is none or it is unknown), the load of the processor, memory and graphics card (-1 = not known),
// and what plays (0 nothing, 1 stopped or paused, 2 playing).
struct PcStatus {
    int battery = -1;
    bool charging = false;
    int cpu = 0, memory = 0, gpu = -1;
    int media = 0;
    std::string app, title, artist;
};
inline std::string encodeStatus(const PcStatus& s) {
    auto clip = [](int v) { return std::max(-1, std::min(100, v)); };
    Writer w;
    w.i32(clip(s.battery)).u8(s.charging ? 1 : 0).i32(clip(s.cpu)).i32(clip(s.memory)).i32(clip(s.gpu)).u8((uint8_t)std::max(0, std::min(2, s.media)));
    w.bytes(s.app.substr(0, 100)).bytes(s.title.substr(0, 300)).bytes(s.artist.substr(0, 300));
    return w.out;
}
inline bool decodeStatus(const std::string& payload, PcStatus& s) {
    Reader r(payload);
    s.battery = r.i32();
    s.charging = r.u8() != 0;
    s.cpu = r.i32();
    s.memory = r.i32();
    s.gpu = r.i32();
    s.media = r.u8();
    s.app = r.bytes(200);
    s.title = r.bytes(600);
    s.artist = r.bytes(600);
    return r.ok() && s.media <= 2;
}
// ---- Wake-on-LAN -----------------------------------------------------------------------------------------------------------
// The network cards of the PC that can switch it on (the phone remembers them and sends a "magic packet" when the PC is off).
struct WakeAdapter {
    int type = 0;         // IANA ifType: 6 Ethernet, 71 Wi-Fi
    bool up = false;      // connected now
    bool gateway = false; // has a default gateway: it is the card the PC uses to reach the network
    bool isVirtual = false; // Hyper-V, VPN, VMware, Bluetooth...: cannot wake a PC
    unsigned char mac[6] = {0, 0, 0, 0, 0, 0};
};
// At most three 6-byte addresses, the best first: a wired card with a gateway, other wired cards, then Wi-Fi with a gateway.
inline std::vector<std::string> wakeAddresses(const std::vector<WakeAdapter>& adapters) {
    std::vector<std::string> out;
    auto usable = [](const WakeAdapter& a) {
        bool zero = true;
        for (unsigned char b : a.mac) zero = zero && b == 0;
        return a.up && !a.isVirtual && !zero && (a.type == 6 || a.type == 71);
    };
    auto add = [&](const WakeAdapter& a) {
        std::string mac((const char*)a.mac, 6);
        if (out.size() < 3 && std::find(out.begin(), out.end(), mac) == out.end()) out.push_back(mac);
    };
    for (auto& a : adapters) if (usable(a) && a.type == 6 && a.gateway) add(a);
    for (auto& a : adapters) if (usable(a) && a.type == 6) add(a);
    for (auto& a : adapters) if (usable(a) && a.type == 71 && a.gateway) add(a);
    return out;
}
// The magic packet: six 0xFF bytes, then the hardware address sixteen times (102 bytes), sent as a UDP broadcast.
inline std::string magicPacket(const std::string& mac) {
    std::string packet(6, (char)0xFF);
    if (mac.size() != 6) return {};
    for (int i = 0; i < 16; ++i) packet += mac;
    return packet;
}
// A file name from the phone becomes a plain name inside one folder: no path, no reserved device names, no trailing dot or space.
inline std::string safeFileName(const std::string& raw) {
    std::string name;
    for (unsigned char c : raw) {
        if (c < 32 || c == '<' || c == '>' || c == ':' || c == '"' || c == '|' || c == '?' || c == '*') c = '_';
        if (c == '/' || c == '\\') { name.clear(); continue; } // keep only what follows the last separator
        name.push_back((char)c);
    }
    while (!name.empty() && (name.back() == '.' || name.back() == ' ')) name.pop_back();
    size_t start = name.find_first_not_of(' ');
    name = start == std::string::npos ? std::string() : name.substr(start);
    if (name.size() > 120) name.resize(120);
    std::string stem = name.substr(0, name.find('.'));
    for (auto& c : stem) c = (char)toupper((unsigned char)c);
    static const char* reserved[] = {"CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
                                     "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
    for (auto r : reserved)
        if (stem == r) name = "_" + name;
    return name.empty() ? "file" : name;
}
// Only web links are opened from the phone (never a file path, a script or another protocol).
inline bool webUrl(const std::string& url) {
    if (url.size() > 4096 || url.find_first_of("\r\n\t \"") != std::string::npos) return false;
    return url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0;
}
} // namespace phone
