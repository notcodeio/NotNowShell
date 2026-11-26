#pragma once
// Phone link, the PC side of the connection (NotNowPhone.exe --serve): listens for a paired Android phone on the home network,
// pairs a new one (a number both screens show), and passes what the phone sends to `Actions`. Blocking sockets, one thread per
// connection, no UI calls here: everything the user sees or the PC does goes through the `Actions` interface (tests use a fake one).
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <wincrypt.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include "phone_crypto.hpp"

namespace phone {
inline std::wstring wideOf(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring out((size_t)std::max(n, 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), n);
    return out;
}
inline std::string utf8Of(const std::wstring& s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string out((size_t)std::max(n, 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), n, nullptr, nullptr);
    return out;
}
inline std::string hexOf(const std::string& s) {
    static const char* d = "0123456789abcdef";
    std::string o;
    for (unsigned char c : s) o += d[c >> 4], o += d[c & 15];
    return o;
}
inline std::string unhex(const std::string& s) {
    std::string o;
    auto val = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    for (size_t i = 0; i + 1 < s.size(); i += 2) {
        int a = val(s[i]), b = val(s[i + 1]);
        if (a < 0 || b < 0) return {};
        o.push_back((char)(a * 16 + b));
    }
    return o;
}

struct Device {
    std::string id;     // 16 bytes
    std::string name;
    std::string secret; // 32 bytes, from the pairing
};
// The paired phones: one line per phone "<id hex>\t<name>\t<secret hex, protected for this Windows user>" in `<ini>.phone`.
// The secret is wrapped with DPAPI (CryptProtectData): another Windows user, or a copy of the file on another PC, cannot read it.
class Store {
public:
    explicit Store(std::wstring path) : path_(std::move(path)) { load(); }
    std::vector<Device> list() const { std::lock_guard<std::mutex> lock(m_); return devices_; }
    bool find(const std::string& id, Device& out) const {
        std::lock_guard<std::mutex> lock(m_);
        for (auto& d : devices_)
            if (d.id == id) { out = d; return true; }
        return false;
    }
    void add(const Device& d) {
        std::lock_guard<std::mutex> lock(m_);
        for (auto& e : devices_)
            if (e.id == d.id) { e = d; save(); return; }
        devices_.push_back(d);
        save();
    }
    void remove(const std::string& id) {
        std::lock_guard<std::mutex> lock(m_);
        for (auto it = devices_.begin(); it != devices_.end(); ++it)
            if (it->id == id) { devices_.erase(it); break; }
        save();
    }
private:
    static std::string protect(const std::string& secret, bool wrap) {
        DATA_BLOB in{(DWORD)secret.size(), (BYTE*)secret.data()}, out{};
        bool ok = wrap ? CryptProtectData(&in, L"NotNow phone", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)
                       : CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out);
        if (!ok) return {};
        std::string result((const char*)out.pbData, out.cbData);
        LocalFree(out.pbData);
        return result;
    }
    void load() {
        FILE* f = _wfopen(path_.c_str(), L"rb");
        if (!f) return;
        std::string text;
        char buffer[4096];
        size_t n;
        while ((n = fread(buffer, 1, sizeof buffer, f)) > 0) text.append(buffer, n);
        fclose(f);
        for (size_t at = 0; at < text.size();) {
            size_t eol = text.find('\n', at);
            if (eol == std::string::npos) eol = text.size();
            std::string line = text.substr(at, eol - at);
            at = eol + 1;
            size_t a = line.find('\t'), b = a == std::string::npos ? a : line.find('\t', a + 1);
            if (b == std::string::npos) continue;
            Device d;
            d.id = unhex(line.substr(0, a));
            d.name = line.substr(a + 1, b - a - 1);
            d.secret = protect(unhex(line.substr(b + 1)), false);
            if (d.id.size() == IdSize && d.secret.size() == 32) devices_.push_back(d);
        }
    }
    void save() const {
        std::string text;
        for (auto& d : devices_) {
            std::string name = d.name;
            for (auto& c : name)
                if (c == '\t' || c == '\r' || c == '\n') c = ' ';
            text += hexOf(d.id) + "\t" + name + "\t" + hexOf(protect(d.secret, true)) + "\n";
        }
        auto temp = path_ + L".tmp";
        FILE* f = _wfopen(temp.c_str(), L"wb");
        if (!f) return;
        bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
        ok = fclose(f) == 0 && ok;
        if (ok) MoveFileExW(temp.c_str(), path_.c_str(), MOVEFILE_REPLACE_EXISTING);
        else DeleteFileW(temp.c_str());
    }
    std::wstring path_;
    mutable std::mutex m_;
    std::vector<Device> devices_;
};

// What the PC does for the phone. The real one is in phone.cpp; tests pass a fake that only records.
struct Actions {
    virtual ~Actions() = default;
    virtual void clipboardText(const std::string& utf8) = 0;
    virtual void notify(const std::string& device, const std::string& key, const std::string& app, const std::string& title, const std::string& text) = 0;
    virtual void notifyGone(const std::string& key) = 0;
    virtual void key(const std::string& name) = 0;
    virtual void mouse(int dx, int dy) = 0;
    virtual void click(int button, int count) = 0;
    virtual void scroll(int tenths) = 0;
    virtual void typeText(const std::string& utf8) = 0;
    virtual void typeKey(const std::string& name) = 0;
    virtual bool openUrl(const std::string& url) = 0;
    virtual bool launch(const std::string& name) = 0;
    virtual std::vector<std::string> apps() = 0;
    virtual std::string appIcon(const std::string&) { return {}; } // a small PNG of the program's icon ("" = none)
    virtual PcStatus status() { return {}; } // battery, load and what plays, for the phone's status card
    virtual std::vector<std::string> wakeAddresses() { return {}; } // 6-byte hardware addresses of the cards that can switch this PC on (Wake-on-LAN)
    virtual bool fileOpen(const std::string& safeName, uint64_t size) = 0;
    virtual bool fileWrite(const std::string& bytes) = 0;
    virtual void fileClose(bool ok) = 0;
    // The window: a phone asks to pair (show the number), the pairing ended, a phone connected or left, the phone told its state.
    virtual void pairNumber(const std::string& deviceName, const std::string& number) = 0;
    virtual void pairEnded(bool paired, const std::string& deviceName) = 0;
    virtual void connected(const std::string& deviceId, const std::string& deviceName, bool yes) = 0;
    virtual void phoneInfo(const std::string& deviceId, int battery, bool charging) = 0;
    virtual void log(const std::string&) {} // a line for the diagnostic log (pairing steps, refused connections)
};

class Server {
public:
    Server(Store& store, Actions& actions, std::string pcName, uint16_t port = TcpPort, uint16_t discoveryPort = DiscoveryPort)
        : store_(store), actions_(actions), name_(std::move(pcName)), port_(port), discoveryPort_(discoveryPort) {
        id_ = crypto::random(IdSize);
    }
    ~Server() { stop(); }
    bool start() {
        WSADATA wsa;
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
        wsaStarted_ = true;
        listener_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listener_ == INVALID_SOCKET) {
            WSACleanup();
            wsaStarted_ = false;
            return false;
        }
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(port_);
        a.sin_addr.s_addr = htonl(INADDR_ANY);
        BOOL once = TRUE;
        setsockopt(listener_, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&once, sizeof once);
        if (bind(listener_, (sockaddr*)&a, sizeof a) != 0 || listen(listener_, 4) != 0) {
            closesocket(listener_);
            listener_ = INVALID_SOCKET;
            WSACleanup();
            wsaStarted_ = false;
            return false;
        }
        running_ = true;
        acceptor_ = std::thread([this] { acceptLoop(); });
        startDiscovery(); // the phone can also be told the address by hand: a failure here is not fatal
        return true;
    }
    void stop() {
        if (!running_.exchange(false)) return;
        closePairing();
        if (listener_ != INVALID_SOCKET) closesocket(listener_);
        listener_ = INVALID_SOCKET;
        if (discovery_ != INVALID_SOCKET) closesocket(discovery_);
        discovery_ = INVALID_SOCKET;
        if (acceptor_.joinable()) acceptor_.join();
        if (discoverer_.joinable()) discoverer_.join();
        {
            std::lock_guard<std::mutex> lock(m_);
            for (auto& s : sessions_) shutdown(s.second, SD_BOTH);
        }
        {
            std::unique_lock<std::mutex> lock(m_);
            liveCv_.wait(lock, [this] { return live_.load() == 0; });
        }
        if (wsaStarted_) {
            WSACleanup();
            wsaStarted_ = false;
        }
    }
    uint16_t port() const { return port_; }
    const std::string& id() const { return id_; }
    const std::string& name() const { return name_; }
    // Pairing mode: for two minutes a phone that is not paired may connect and show a number.
    void openPairing() {
        std::lock_guard<std::mutex> lock(m_);
        pairingUntil_ = std::chrono::steady_clock::now() + std::chrono::seconds(120);
        pairWait_ = false;
    }
    void closePairing() {
        std::lock_guard<std::mutex> lock(m_);
        pairingUntil_ = {};
        pairCv_.notify_all();
    }
    bool pairingOpen() const {
        std::lock_guard<std::mutex> lock(m_);
        return std::chrono::steady_clock::now() < pairingUntil_;
    }
    // The user's answer on the PC to "same number?".
    void answerPairing(bool same) {
        std::lock_guard<std::mutex> lock(m_);
        pcAnswer_ = same ? 1 : 2;
        pairCv_.notify_all();
    }
    // Sends to every connected phone (clipboard text, for one). False when nobody is connected.
    bool broadcast(uint8_t type, const std::string& payload) {
        std::vector<std::shared_ptr<Link>> links;
        {
            std::lock_guard<std::mutex> lock(m_);
            for (auto& l : links_) links.push_back(l);
        }
        bool any = false;
        for (auto& l : links) any = l->send(type, payload) || any;
        return any;
    }
    // "Forget this phone": its connection ends at once (the caller removes it from the store).
    void disconnect(const std::string& deviceId) {
        std::lock_guard<std::mutex> lock(m_);
        for (auto& l : links_)
            if (l->deviceId == deviceId && l->s != INVALID_SOCKET) shutdown(l->s, SD_BOTH);
    }
    size_t connections() const {
        std::lock_guard<std::mutex> lock(m_);
        return links_.size();
    }

private:
    // One encrypted direction pair over a connected socket.
    struct Link {
        SOCKET s = INVALID_SOCKET;
        crypto::Aead out, in;
        uint64_t sendCounter = 0, lastReceived = 0;
        std::mutex sendMutex;
        std::string deviceName, deviceId;
        FrameReader reader;                               // bytes read after the handshake
        uint64_t fileSize = 0, fileGot = 0;               // the file that is coming over this connection
        bool fileOpen = false;
        bool send(uint8_t type, const std::string& payload) {
            std::lock_guard<std::mutex> lock(sendMutex);
            if (s == INVALID_SOCKET) return false;
            std::string plain(1, (char)type);
            plain += payload;
            auto bytes = frame(out.seal(++sendCounter, plain));
            return sendAll(s, bytes);
        }
    };
    static bool sendAll(SOCKET s, const std::string& data) {
        size_t at = 0;
        while (at < data.size()) {
            int n = ::send(s, data.data() + at, (int)(data.size() - at), 0);
            if (n <= 0) return false;
            at += (size_t)n;
        }
        return true;
    }
    // Reads one frame within `ms`; 0 = timeout, 1 = frame, -1 = closed or broken.
    static int readFrame(SOCKET s, FrameReader& fr, std::string& frameOut, int ms) {
        auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (true) {
            if (fr.next(frameOut)) return 1;
            if (fr.bad()) return -1;
            auto left = std::chrono::duration_cast<std::chrono::milliseconds>(end - std::chrono::steady_clock::now()).count();
            if (left <= 0) return 0;
            fd_set set;
            FD_ZERO(&set);
            FD_SET(s, &set);
            timeval tv{(long)(left / 1000), (long)(left % 1000) * 1000};
            int r = select(0, &set, nullptr, nullptr, &tv);
            if (r < 0) return -1;
            if (r == 0) return 0;
            char buffer[16384];
            int n = recv(s, buffer, sizeof buffer, 0);
            if (n <= 0) return -1;
            fr.feed(buffer, (size_t)n);
        }
    }
    // "NOTNOW?" broadcast from a phone on the same network is answered with "NOTNOW!" + the TCP port (u16) + the PC name. Nothing secret is in it.
    void startDiscovery() {
        if (!discoveryPort_) return;
        discovery_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (discovery_ == INVALID_SOCKET) return;
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(discoveryPort_);
        a.sin_addr.s_addr = htonl(INADDR_ANY);
        if (bind(discovery_, (sockaddr*)&a, sizeof a) != 0) {
            closesocket(discovery_);
            discovery_ = INVALID_SOCKET;
            return;
        }
        SOCKET d = discovery_;
        discoverer_ = std::thread([this, d] {
            while (running_) {
                char buffer[64];
                sockaddr_in from{};
                int len = sizeof from;
                int n = recvfrom(d, buffer, sizeof buffer, 0, (sockaddr*)&from, &len);
                if (n < 0) break;
                if (n != 7 || memcmp(buffer, "NOTNOW?", 7) != 0) continue;
                std::string reply = "NOTNOW!";
                reply.push_back((char)(port_ >> 8));
                reply.push_back((char)(port_ & 255));
                reply += name_.substr(0, 100);
                sendto(d, reply.data(), (int)reply.size(), 0, (sockaddr*)&from, len);
            }
        });
    }
    void acceptLoop() {
        while (running_) {
            sockaddr_in peer{};
            int len = sizeof peer;
            SOCKET c = accept(listener_, (sockaddr*)&peer, &len);
            if (c == INVALID_SOCKET) {
                if (!running_) break;
                Sleep(50);
                continue;
            }
            if (live_ >= 4 || blocked(peer.sin_addr.s_addr)) {
                closesocket(c);
                continue;
            }
            BOOL nodelay = TRUE;
            setsockopt(c, IPPROTO_TCP, TCP_NODELAY, (const char*)&nodelay, sizeof nodelay);
            ++live_;
            unsigned long address = peer.sin_addr.s_addr;
            std::thread([this, c, address] {
                serve(c, address);
                closesocket(c);
                {
                    std::lock_guard<std::mutex> lock(m_);
                    --live_;
                }
                liveCv_.notify_all();
            }).detach();
        }
    }
    // Five handshakes that did not end in a trusted phone within a minute from one address: that address waits a minute.
    bool blocked(unsigned long address) {
        std::lock_guard<std::mutex> lock(m_);
        auto now = std::chrono::steady_clock::now();
        for (auto it = failures_.begin(); it != failures_.end();) {
            auto& vec = it->second;
            while (!vec.empty() && now - vec.front() > std::chrono::minutes(1)) vec.erase(vec.begin());
            it = vec.empty() ? failures_.erase(it) : std::next(it);
        }
        auto it = failures_.find(address);
        return it != failures_.end() && it->second.size() >= 5;
    }
    void failed(unsigned long address) {
        std::lock_guard<std::mutex> lock(m_);
        failures_[address].push_back(std::chrono::steady_clock::now());
    }
    void serve(SOCKET s, unsigned long address) {
        {
            std::lock_guard<std::mutex> lock(m_);
            sessions_[s] = s;
        }
        auto link = std::make_shared<Link>();
        link->s = s;
        bool counted = true;
        bool trusted = handshake(*link, counted);
        if (trusted) {
            {
                std::lock_guard<std::mutex> lock(m_);
                links_.push_back(link);
            }
            actions_.connected(link->deviceId, link->deviceName, true);
            conversation(*link);
            {
                std::lock_guard<std::mutex> lock(m_);
                for (auto it = links_.begin(); it != links_.end(); ++it)
                    if (*it == link) { links_.erase(it); break; }
            }
            actions_.connected(link->deviceId, link->deviceName, false);
            if (link->fileOpen) actions_.fileClose(false); // a file that was still coming is dropped
        } else if (counted)
            failed(address);
        {
            std::lock_guard<std::mutex> lock(m_);
            link->s = INVALID_SOCKET;
            sessions_.erase(s);
        }
    }
    // `counted` stays true when the failure looks like an attack or a broken client; a phone that was simply not paired, or a pairing that
    // somebody refused, is not counted against the address.
    bool handshake(Link& link, bool& counted) {
        SOCKET s = link.s;
        FrameReader& fr = link.reader;
        std::string hello;
        if (readFrame(s, fr, hello, 5000) != 1) {
            actions_.log("connection: no hello within 5 s");
            return false;
        }
        Reader r(hello);
        if (r.u8() != Hello || r.u8() != Version) {
            actions_.log("connection: not a NotNow hello");
            return false;
        }
        std::string deviceId = r.raw(IdSize), deviceName = r.bytes(100), clientPublic = r.raw(PublicKeySize);
        uint8_t mode = r.u8();
        if (!r.ok() || r.left() != 0 || deviceName.empty() || (mode != ModeNormal && mode != ModePair)) return false;
        Device known;
        bool paired = store_.find(deviceId, known);
        bool pairing = mode == ModePair && pairingOpen();
        crypto::KeyPair pair;
        uint8_t status = StatusOk;
        if (!pair.ok()) return false;
        if (!pairing && !paired) status = StatusUnknown;
        Writer w;
        w.u8(Welcome).u8(Version).raw(id_.data(), IdSize).bytes(name_).raw(pair.publicKey().data(), PublicKeySize).u8(status);
        if (!sendAll(s, frame(w.out))) return false;
        if (status != StatusOk) {
            counted = false;
            return false;
        }
        auto shared = pair.agree(clientPublic);
        if (shared.empty()) return false;
        // A phone that asks to pair again while the PC still knows it starts from scratch: the new pairing replaces the old one.
        bool fresh = pairing;
        auto keys = crypto::schedule(shared, hello, w.out, fresh ? std::string() : known.secret);
        if (!link.in.setKey(keys.clientToServer) || !link.out.setKey(keys.serverToClient)) return false;
        link.deviceName = deviceName;
        link.deviceId = deviceId;
        if (fresh) {
            auto number = pairingNumber((const unsigned char*)crypto::sha256(clientPublic + pair.publicKey()).data());
            if (!pairingRound(link, fr, deviceId, deviceName, number, keys.secret)) {
                counted = false;
                return false;
            }
        }
        if (!link.send(Ready, "")) return false;
        std::string frameIn;
        if (readFrame(s, fr, frameIn, 5000) != 1) {
            actions_.log("connection: the phone did not answer Ready within 5 s");
            return false;
        }
        uint64_t counter = 0;
        std::string plain;
        if (!link.in.open(frameIn, counter, plain) || counter <= link.lastReceived || plain.empty() || (uint8_t)plain[0] != Ready) {
            actions_.log("connection: the phone's first message is wrong (the keys differ?)");
            return false;
        }
        link.lastReceived = counter;
        return true;
    }
    // Both people look at the same six digits on the PC and on the phone, and both say "same". Only then the phone is remembered.
    bool pairingRound(Link& link, FrameReader& fr, const std::string& id, const std::string& name, const std::string& number, const std::string& secret) {
        {
            std::lock_guard<std::mutex> lock(m_);
            if (pairWait_) return false; // one pairing at a time
            pairWait_ = true;
            pcAnswer_ = 0;
        }
        actions_.pairNumber(name, number);
        actions_.log("pairing: number shown for " + name + ", waiting for both answers");
        int phone = 0;
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
        bool sentConfirm = false;
        while (std::chrono::steady_clock::now() < deadline && running_) {
            int pc;
            {
                std::unique_lock<std::mutex> lock(m_);
                pc = pcAnswer_;
                if (!(std::chrono::steady_clock::now() < pairingUntil_) && !pc) break; // (pairingOpen() would lock m_ again)
            }
            if (pc == 2 || phone == 2) break;
            if (pc == 1 && !sentConfirm) {
                link.send(PairConfirm, "");
                sentConfirm = true;
            }
            if (pc == 1 && phone == 1) {
                {
                    std::lock_guard<std::mutex> lock(m_);
                    pairWait_ = false;
                    pairingUntil_ = {};
                }
                store_.add({id, name, secret});
                actions_.log("pairing: done, the phone is remembered");
                actions_.pairEnded(true, name);
                return true;
            }
            std::string f;
            int got = readFrame(link.s, fr, f, 250);
            if (got < 0) {
                actions_.log("pairing: the phone closed the connection");
                break;
            }
            if (got == 1) {
                uint64_t counter = 0;
                std::string plain;
                if (!link.in.open(f, counter, plain) || counter <= link.lastReceived || plain.empty()) {
                    actions_.log("pairing: a message from the phone cannot be read (the keys differ?)");
                    break;
                }
                link.lastReceived = counter;
                if ((uint8_t)plain[0] == PairConfirm) phone = 1, actions_.log("pairing: the phone said same");
                else if ((uint8_t)plain[0] == PairDenied) phone = 2, actions_.log("pairing: the phone said different");
            }
        }
        int answer = 0;
        {
            std::lock_guard<std::mutex> lock(m_);
            answer = pcAnswer_;
            pairWait_ = false;
            pcAnswer_ = 0;
        }
        actions_.log("pairing: not finished (the PC said " + std::string(answer == 1 ? "same" : answer == 2 ? "different" : "nothing") + ")");
        link.send(PairDenied, "");
        actions_.pairEnded(false, name);
        return false;
    }
    void conversation(Link& link) {
        SOCKET s = link.s;
        FrameReader& fr = link.reader;
        auto lastSeen = std::chrono::steady_clock::now();
        while (running_) {
            std::string f;
            int got = readFrame(s, fr, f, 15000);
            if (got < 0) return;
            if (got == 0) {
                if (std::chrono::steady_clock::now() - lastSeen > std::chrono::seconds(45)) return;
                link.send(Ping, "");
                continue;
            }
            lastSeen = std::chrono::steady_clock::now();
            uint64_t counter = 0;
            std::string plain;
            if (!link.in.open(f, counter, plain) || counter <= link.lastReceived || plain.empty()) return;
            link.lastReceived = counter;
            if (!handle(link, (uint8_t)plain[0], plain.substr(1))) return;
        }
    }
    // false = the message is wrong in a way that ends the connection.
    bool handle(Link& link, uint8_t type, const std::string& body) {
        Reader r(body);
        switch (type) {
        case Ping: return true;
        case ClipText: {
            auto text = r.bytes(MaxText * 4);
            if (!r.ok()) return false;
            actions_.clipboardText(text);
            return true;
        }
        case Notify: {
            auto key = r.bytes(200), app = r.bytes(200), title = r.bytes(2000), text = r.bytes(8000);
            if (!r.ok()) return false;
            actions_.notify(link.deviceName, key, app, title, text);
            return true;
        }
        case NotifyGone: {
            auto key = r.bytes(200);
            if (!r.ok()) return false;
            actions_.notifyGone(key);
            return true;
        }
        case Key: {
            auto name = r.bytes(32);
            if (!r.ok()) return false;
            actions_.key(name);
            return true;
        }
        case Mouse: {
            int dx = r.i32(), dy = r.i32();
            if (!r.ok()) return false;
            actions_.mouse(std::max(-2000, std::min(2000, dx)), std::max(-2000, std::min(2000, dy)));
            return true;
        }
        case Click: {
            int button = r.u8(), count = r.u8();
            if (!r.ok() || button > 2 || count < 1 || count > 2) return false;
            actions_.click(button, count);
            return true;
        }
        case Scroll: {
            int amount = r.i32();
            if (!r.ok()) return false;
            actions_.scroll(std::max(-1000, std::min(1000, amount)));
            return true;
        }
        case TypeText: {
            auto text = r.bytes(4096);
            if (!r.ok()) return false;
            actions_.typeText(text);
            return true;
        }
        case TypeKey: {
            auto name = r.bytes(32);
            if (!r.ok()) return false;
            actions_.typeKey(name);
            return true;
        }
        case OpenUrl: {
            auto url = r.bytes(4200);
            if (!r.ok() || !webUrl(url)) return false;
            actions_.openUrl(url);
            return true;
        }
        case Launch: {
            auto name = r.bytes(200);
            if (!r.ok()) return false;
            actions_.launch(name);
            return true;
        }
        case AppsRequest: {
            Writer w;
            auto apps = actions_.apps();
            w.u32((uint32_t)std::min<size_t>(apps.size(), 200));
            for (size_t i = 0; i < apps.size() && i < 200; ++i) w.bytes(apps[i].substr(0, 100));
            return link.send(Apps, w.out);
        }
        case StatusRequest: return link.send(Status, encodeStatus(actions_.status()));
        case ComputerRequest: {
            Writer w;
            auto cards = actions_.wakeAddresses();
            w.u32((uint32_t)std::min<size_t>(cards.size(), 3));
            for (size_t i = 0; i < cards.size() && i < 3; ++i) w.raw(cards[i].data(), 6);
            return link.send(Computer, w.out);
        }
        case AppIconRequest: {
            auto name = r.bytes(200);
            if (!r.ok()) return false;
            auto png = actions_.appIcon(name);
            if (png.size() > (64u << 10)) png.clear();
            Writer w;
            w.bytes(name);
            w.bytes(png);
            return link.send(AppIcon, w.out);
        }
        case FileBegin: {
            auto name = safeFileName(r.bytes(1000));
            uint64_t size = r.u64();
            if (!r.ok() || size > MaxFile) return false;
            link.fileSize = size;
            link.fileGot = 0;
            link.fileOpen = actions_.fileOpen(name, size);
            return true; // when the PC cannot take it (no room) the data is read and dropped, the phone sees FileEnd with ok=0
        }
        case FileData: {
            auto bytes = r.raw(r.left());
            if (!link.fileOpen) return true;
            link.fileGot += bytes.size();
            if (link.fileGot > link.fileSize) {
                actions_.fileClose(false);
                link.fileOpen = false;
                return false;
            }
            if (!actions_.fileWrite(bytes)) {
                actions_.fileClose(false);
                link.fileOpen = false;
            }
            return true;
        }
        case FileEnd: {
            bool phoneOk = r.u8() != 0 && r.ok();
            bool ok = link.fileOpen && phoneOk && link.fileGot == link.fileSize;
            if (link.fileOpen) actions_.fileClose(ok);
            link.fileOpen = false;
            Writer w;
            w.u8(ok ? 1 : 0);
            return link.send(FileEnd, w.out);
        }
        case Info: {
            auto name = r.bytes(100);
            int battery = r.i32();
            bool charging = r.u8() != 0;
            if (!r.ok()) return false;
            (void)name;
            actions_.phoneInfo(link.deviceId, battery, charging);
            return true;
        }
        default: return true; // a newer phone may send what this PC does not know yet: ignore it
        }
    }

    Store& store_;
    Actions& actions_;
    std::string name_, id_;
    uint16_t port_, discoveryPort_;
    SOCKET listener_ = INVALID_SOCKET, discovery_ = INVALID_SOCKET;
    std::thread acceptor_, discoverer_;
    std::atomic<bool> running_{false};
    bool wsaStarted_ = false;
    std::atomic<int> live_{0};
    mutable std::mutex m_;
    std::condition_variable pairCv_, liveCv_;
    std::chrono::steady_clock::time_point pairingUntil_{};
    bool pairWait_ = false;
    int pcAnswer_ = 0;
    std::map<SOCKET, SOCKET> sessions_;
    std::vector<std::shared_ptr<Link>> links_;
    std::map<unsigned long, std::vector<std::chrono::steady_clock::time_point>> failures_;
};
} // namespace phone
