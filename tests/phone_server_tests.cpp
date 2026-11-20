// Phone link, the PC side over a real loopback connection (src/phone_server.hpp): a test phone does the whole handshake with the real
// cryptography. Pairing (number, both confirm, either refuses), the reconnect with the stored secret, a wrong secret, replays,
// messages that must end the connection, files, and the wait after five bad handshakes. Actions are recorded, nothing touches the PC.
#include "../src/phone_server.hpp"
#include <cstdio>
static int checks = 0, failed = 0;
static void check(bool ok, const char* text) {
    ++checks;
    if (!ok) {
        ++failed;
        printf("FAIL %s\n", text);
    }
    if (getenv("NN_VERBOSE")) fprintf(stderr, "%s %s\n", ok ? "ok  " : "FAIL", text);
}
using namespace phone;
struct Fake : Actions {
    std::mutex m;
    std::condition_variable cv;
    std::vector<std::string> log;
    std::string number, pairName, fileName, fileData;
    bool pairedResult = false, pairEndedFlag = false, fileResult = false, fileClosed = false, fileAccept = true, connectedNow = false;
    int battery = -2;
    void add(const std::string& s) { std::lock_guard<std::mutex> l(m); log.push_back(s); cv.notify_all(); }
    bool wait(const std::function<bool()>& p, int ms = 3000) { std::unique_lock<std::mutex> l(m); return cv.wait_for(l, std::chrono::milliseconds(ms), p); }
    bool has(const std::string& s) { std::lock_guard<std::mutex> l(m); for (auto& e : log) if (e == s) return true; return false; }
    bool waitFor(const std::string& s) { return wait([&] { for (auto& e : log) if (e == s) return true; return false; }); }
    size_t count() { std::lock_guard<std::mutex> l(m); return log.size(); }
    void clipboardText(const std::string& t) override { add("clip:" + t); }
    void notify(const std::string& d, const std::string& k, const std::string& a, const std::string& t, const std::string& x) override { add("notify:" + d + "|" + k + "|" + a + "|" + t + "|" + x); }
    void notifyGone(const std::string& k) override { add("gone:" + k); }
    void key(const std::string& n) override { add("key:" + n); }
    void mouse(int dx, int dy) override { add("mouse:" + std::to_string(dx) + "," + std::to_string(dy)); }
    void click(int b, int c) override { add("click:" + std::to_string(b) + "," + std::to_string(c)); }
    void scroll(int t) override { add("scroll:" + std::to_string(t)); }
    void typeText(const std::string& t) override { add("type:" + t); }
    void typeKey(const std::string& n) override { add("typekey:" + n); }
    bool openUrl(const std::string& u) override { add("url:" + u); return true; }
    bool launch(const std::string& n) override { add("launch:" + n); return true; }
    std::vector<std::string> apps() override { return {"Notepad", "Calculator"}; }
    PcStatus status() override { PcStatus s; s.battery = 55; s.cpu = 20; s.memory = 30; s.gpu = 10; s.media = 2; s.title = "Song"; return s; }
    std::vector<std::string> wakeAddresses() override { return {std::string(" 0@P`", 6), std::string("", 6)}; }
    bool fileOpen(const std::string& n, uint64_t) override { std::lock_guard<std::mutex> l(m); fileName = n; fileData.clear(); fileClosed = false; return fileAccept; }
    bool fileWrite(const std::string& b) override { std::lock_guard<std::mutex> l(m); fileData += b; return true; }
    void fileClose(bool ok) override { std::lock_guard<std::mutex> l(m); fileClosed = true; fileResult = ok; cv.notify_all(); }
    void pairNumber(const std::string& n, const std::string& num) override { std::lock_guard<std::mutex> l(m); pairName = n; number = num; cv.notify_all(); }
    void pairEnded(bool ok, const std::string&) override { std::lock_guard<std::mutex> l(m); pairedResult = ok; pairEndedFlag = true; cv.notify_all(); }
    void connected(const std::string&, const std::string&, bool yes) override { std::lock_guard<std::mutex> l(m); connectedNow = yes; cv.notify_all(); }
    void phoneInfo(const std::string&, int b, bool) override { std::lock_guard<std::mutex> l(m); battery = b; cv.notify_all(); }
};
struct Phone {
    SOCKET s = INVALID_SOCKET;
    FrameReader fr;
    crypto::Aead out, in;
    uint64_t counter = 0;
    std::string id = crypto::random(IdSize), name = "Test phone", secret, serverPublic, number, lastFrame;
    uint8_t status = 255;
    crypto::Keys keys;
    bool open(uint16_t port) {
        s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(port);
        inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
        return connect(s, (sockaddr*)&a, sizeof a) == 0;
    }
    ~Phone() { if (s != INVALID_SOCKET) closesocket(s); }
    // Hello and Welcome; sets the keys. `useSecret` = the stored secret (empty when pairing).
    bool hello(uint16_t port, uint8_t mode, const std::string& useSecret) {
        if (!open(port)) return false;
        crypto::KeyPair kp;
        Writer w;
        w.u8(Hello).u8(Version).raw(id.data(), IdSize).bytes(name).raw(kp.publicKey().data(), PublicKeySize).u8(mode);
        std::string helloBody = w.out;
        send(s, frame(helloBody).data(), (int)frame(helloBody).size(), 0);
        std::string welcome;
        if (read(welcome, 3000) != 1) return false;
        Reader r(welcome);
        if (r.u8() != Welcome || r.u8() != Version) return false;
        r.raw(IdSize);
        r.bytes(100);
        serverPublic = r.raw(PublicKeySize);
        status = r.u8();
        if (!r.ok() || status != StatusOk) return false;
        keys = crypto::schedule(kp.agree(serverPublic), helloBody, welcome, useSecret);
        out.setKey(keys.clientToServer);
        in.setKey(keys.serverToClient);
        number = pairingNumber((const unsigned char*)crypto::sha256(kp.publicKey() + serverPublic).data());
        return true;
    }
    int read(std::string& f, int ms) {
        auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (true) {
            if (fr.next(f)) return 1;
            auto left = std::chrono::duration_cast<std::chrono::milliseconds>(end - std::chrono::steady_clock::now()).count();
            if (left <= 0) return 0;
            fd_set set;
            FD_ZERO(&set);
            FD_SET(s, &set);
            timeval tv{(long)(left / 1000), (long)(left % 1000) * 1000};
            if (select(0, &set, nullptr, nullptr, &tv) <= 0) return 0;
            char b[8192];
            int n = recv(s, b, sizeof b, 0);
            if (n <= 0) return -1;
            fr.feed(b, (size_t)n);
        }
    }
    bool tell(uint8_t type, const std::string& payload = "") {
        std::string plain(1, (char)type);
        plain += payload;
        lastFrame = frame(out.seal(++counter, plain));
        return send(s, lastFrame.data(), (int)lastFrame.size(), 0) == (int)lastFrame.size();
    }
    // Returns the type of the next message, -1 closed, -2 nothing in time.
    int hear(std::string& payload, int ms = 3000) {
        std::string f;
        int r = read(f, ms);
        if (r < 0) return -1;
        if (r == 0) return -2;
        uint64_t c = 0;
        std::string plain;
        if (!in.open(f, c, plain) || plain.empty()) return -3;
        payload = plain.substr(1);
        return (uint8_t)plain[0];
    }
    bool ready() {
        std::string p;
        return hear(p) == Ready && tell(Ready);
    }
    bool closed(int ms = 1500) {
        std::string f;
        for (int i = 0; i < 10; ++i) {
            int r = read(f, ms / 10);
            if (r < 0) return true;
        }
        return false;
    }
};
int wmain() {
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    std::wstring file = std::wstring(temp) + L"nn-phone-test-" + std::to_wstring(GetCurrentProcessId()) + L".phone";
    DeleteFileW(file.c_str());
    {
        Store store(file);
        Fake fake;
        const uint16_t port = 41990;
        Server server(store, fake, "Test PC", port, 0);
        check(server.start(), "the server listens");
        // ---- an unknown phone, pairing closed ----
        {
            Phone p;
            check(!p.hello(port, ModePair, "") && p.status == StatusUnknown, "an unpaired phone is turned away while pairing is closed");
            Phone q;
            check(!q.hello(port, ModeNormal, "") && q.status == StatusUnknown, "a phone that never paired is turned away");
        }
        // ---- pairing: both confirm ----
        Phone paired;
        {
            server.openPairing();
            check(server.pairingOpen(), "pairing mode is open");
            check(paired.hello(port, ModePair, ""), "a phone can start pairing");
            check(fake.wait([&] { return !fake.number.empty(); }) && fake.number == paired.number && fake.number.size() == 6, "the PC and the phone show the same number");
            check(fake.pairName == "Test phone", "the PC shows the phone's name");
            server.answerPairing(true);
            std::string p;
            check(paired.hear(p) == PairConfirm, "the PC says same");
            check(paired.tell(PairConfirm), "the phone says same");
            check(paired.ready(), "after both confirmed the connection goes on");
            check(fake.wait([&] { return fake.pairEndedFlag; }) && fake.pairedResult, "the window is told that pairing succeeded");
            Device d;
            check(store.find(paired.id, d) && d.secret == paired.keys.secret && d.name == "Test phone", "the phone is remembered with the same secret on both sides");
            check(!server.pairingOpen(), "pairing mode closes after a success");
            paired.secret = paired.keys.secret;
            check(fake.wait([&] { return fake.connectedNow; }), "the window is told the phone is connected");
        }
        // ---- the stored data survives a restart and is not plain text ----
        {
            Store again(file);
            Device d;
            check(again.find(paired.id, d) && d.secret == paired.secret, "the store reads the phone back from the file");
            FILE* f = _wfopen(file.c_str(), L"rb");
            std::string text(4096, '\0');
            size_t n = f ? fread(text.data(), 1, text.size(), f) : 0;
            if (f) fclose(f);
            text.resize(n);
            check(text.find(hexOf(paired.secret)) == std::string::npos, "the secret is not in the file in plain form");
        }
        // ---- messages from the paired phone ----
        {
            check(paired.tell(ClipText, Writer().bytes("привет").out) && fake.waitFor("clip:привет"), "clipboard text arrives");
            check(paired.tell(Notify, Writer().bytes("k1").bytes("Chat").bytes("Mum").bytes("Bread?").out) && fake.waitFor("notify:Test phone|k1|Chat|Mum|Bread?"), "a notification arrives");
            check(paired.tell(NotifyGone, Writer().bytes("k1").out) && fake.waitFor("gone:k1"), "a dismissed notification is passed on");
            check(paired.tell(Key, Writer().bytes("playpause").out) && fake.waitFor("key:playpause"), "a media key arrives");
            check(paired.tell(Mouse, Writer().i32(5).i32(-7).out) && fake.waitFor("mouse:5,-7"), "mouse movement arrives");
            check(paired.tell(Mouse, Writer().i32(999999).i32(-999999).out) && fake.waitFor("mouse:2000,-2000"), "a huge mouse jump is limited");
            check(paired.tell(Click, Writer().u8(1).u8(2).out) && fake.waitFor("click:1,2"), "a right double click arrives");
            check(paired.tell(Scroll, Writer().i32(-30).out) && fake.waitFor("scroll:-30"), "scrolling arrives");
            check(paired.tell(TypeText, Writer().bytes("héllo").out) && fake.waitFor("type:héllo"), "typed text arrives");
            check(paired.tell(TypeKey, Writer().bytes("enter").out) && fake.waitFor("typekey:enter"), "a typed key arrives");
            check(paired.tell(OpenUrl, Writer().bytes("https://example.com/a").out) && fake.waitFor("url:https://example.com/a"), "a web link opens");
            check(paired.tell(Launch, Writer().bytes("Notepad").out) && fake.waitFor("launch:Notepad"), "a program launch arrives");
            check(paired.tell(Info, Writer().bytes("Pixel").i32(76).u8(1).out) && fake.wait([&] { return fake.battery == 76; }), "the phone's battery arrives");
            check(paired.tell(99, "future") && paired.tell(Ping), "an unknown message type is ignored");
            check(paired.tell(AppsRequest), "the phone asks for programs");
            std::string p;
            check(paired.hear(p) == Apps, "the programs come back");
            Reader r(p);
            check(r.u32() == 2 && r.bytes() == "Notepad" && r.bytes() == "Calculator", "the program names are right");
            check(paired.tell(StatusRequest), "the phone asks how the PC is");
            check(paired.hear(p) == Status, "the status comes back");
            PcStatus gotStatus;
            check(decodeStatus(p, gotStatus) && gotStatus.battery == 55 && gotStatus.cpu == 20 && gotStatus.memory == 30 && gotStatus.gpu == 10 && gotStatus.media == 2 && gotStatus.title == "Song", "the status is right");
            check(paired.tell(ComputerRequest), "the phone asks which network cards can wake the PC");
            check(paired.hear(p) == Computer, "the answer comes back");
            Reader cards(p);
            check(cards.u32() == 2 && cards.raw(6) == std::string(" 0@P`", 6) && cards.raw(6) == std::string("", 6) && cards.ok(), "the two hardware addresses are right");
            check(server.broadcast(ClipText, Writer().bytes("from pc").out), "the PC can send to the phone");
            check(paired.hear(p) == ClipText && Reader(p).bytes() == "from pc", "the phone receives the PC's text");
            // a file from the PC to the phone: begin (name, size), the data, the end
            check(server.broadcast(PcFileBegin, Writer().bytes("report.txt").u64(5).out), "the PC starts a file for the phone");
            check(paired.hear(p) == PcFileBegin, "the phone hears the file begin");
            {
                Reader begin(p);
                check(begin.bytes() == "report.txt" && begin.u64() == 5, "the file name and size are right");
            }
            check(server.broadcast(PcFileData, Writer().bytes("hello").out) && paired.hear(p) == PcFileData && Reader(p).bytes() == "hello", "the file data arrives");
            check(server.broadcast(PcFileEnd, Writer().u8(1).out) && paired.hear(p) == PcFileEnd && Reader(p).u8() == 1, "the file end arrives");
        }
        // ---- files ----
        {
            std::string data(100000, 'x');
            check(paired.tell(FileBegin, Writer().bytes("..\\..\\evil.txt").u64(data.size()).out), "a file starts");
            check(paired.tell(FileData, data.substr(0, 60000)) && paired.tell(FileData, data.substr(60000)) && paired.tell(FileEnd, Writer().u8(1).out), "the file is sent in pieces");
            std::string p;
            check(paired.hear(p) == FileEnd && p == std::string("\x01", 1), "the phone is told the file arrived");
            check(fake.fileName == "evil.txt" && fake.fileData == data && fake.fileResult, "the file arrives whole under a safe name");
            check(paired.tell(FileBegin, Writer().bytes("short.bin").u64(10).out) && paired.tell(FileData, "12345") && paired.tell(FileEnd, Writer().u8(1).out), "a file that ends early");
            check(paired.hear(p) == FileEnd && p == std::string("\0", 1) && !fake.fileResult, "an incomplete file is reported as failed");
            fake.fileAccept = false;
            check(paired.tell(FileBegin, Writer().bytes("nospace.bin").u64(5).out) && paired.tell(FileData, "12345") && paired.tell(FileEnd, Writer().u8(1).out), "a file the PC cannot store");
            check(paired.hear(p) == FileEnd && p == std::string("\0", 1), "the phone is told it failed");
            fake.fileAccept = true;
        }
        // ---- wrong behaviour ends the connection ----
        {
            size_t before = fake.count();
            check(paired.tell(Click, Writer().u8(7).u8(1).out) && paired.closed(), "a click with a wrong button ends the connection");
            check(fake.count() == before, "and nothing was done");
        }
        // ---- the reconnect, replay, wrong secret ----
        {
            Phone again;
            again.id = paired.id;
            again.name = paired.name;
            check(again.hello(port, ModeNormal, paired.secret) && again.ready(), "a paired phone reconnects with the stored secret");
            check(again.tell(Key, Writer().bytes("mute").out) && fake.waitFor("key:mute"), "and works");
            auto old = again.lastFrame;
            send(again.s, old.data(), (int)old.size(), 0);
            check(again.closed(), "a repeated message (replay) ends the connection");
            Phone wrong;
            wrong.id = paired.id;
            check(wrong.hello(port, ModeNormal, std::string(32, 'x')), "a phone with a wrong secret gets a welcome");
            std::string p;
            check(wrong.hear(p) != Ready && wrong.closed(7000), "but not the PC's trust: the keys do not match");
            Phone tamper;
            tamper.id = paired.id;
            check(tamper.hello(port, ModeNormal, paired.secret) && tamper.ready(), "another good session");
            auto sealed = tamper.out.seal(5, std::string(1, (char)Ping));
            sealed[9] ^= 1;
            std::string f = frame(sealed);
            send(tamper.s, f.data(), (int)f.size(), 0);
            check(tamper.closed(), "a message with a flipped bit ends the connection");
            Phone link;
            link.id = paired.id;
            check(link.hello(port, ModeNormal, paired.secret) && link.ready() && link.tell(OpenUrl, Writer().bytes("file:///C:/Windows/notepad.exe").out) && link.closed(), "a link that is not http(s) ends the connection");
            Phone big;
            big.id = paired.id;
            check(big.hello(port, ModeNormal, paired.secret) && big.ready(), "a session for the size check");
            char huge[4] = {(char)0x7f, 0, 0, 0};
            send(big.s, huge, 4, 0);
            check(big.closed(), "a frame of an absurd size ends the connection");
        }
        // ---- pairing refused ----
        {
            {
                std::lock_guard<std::mutex> l(fake.m); // the number of the new pairing, not the old one: answering earlier would be reset by the new round
                fake.number.clear();
                fake.pairEndedFlag = false;
            }
            server.openPairing();
            Phone p;
            check(p.hello(port, ModePair, ""), "pairing again, another phone");
            check(fake.wait([&] { return !fake.number.empty(); }), "the number of the new pairing is shown");
            server.answerPairing(false);
            std::string x;
            int t = p.hear(x);
            check(t == PairDenied || t == -1, "the PC says not the same: the phone is refused");
            check(fake.wait([&] { return fake.pairEndedFlag && !fake.pairedResult; }), "the window is told it failed");
            Device d;
            check(!store.find(p.id, d), "a refused phone is not remembered");
            server.openPairing();
            Phone q;
            fake.pairEndedFlag = false;
            check(q.hello(port, ModePair, ""), "and once more, the phone refuses");
            q.tell(PairDenied);
            check(fake.wait([&] { return fake.pairEndedFlag && !fake.pairedResult; }), "the window is told the phone refused");
            check(!store.find(q.id, d), "that phone is not remembered either");
            server.closePairing();
            check(!server.pairingOpen(), "pairing mode can be closed");
        }
        // ---- removing a phone ----
        {
            store.remove(paired.id);
            Phone gone;
            gone.id = paired.id;
            check(!gone.hello(port, ModeNormal, paired.secret) && gone.status == StatusUnknown, "a removed phone is turned away");
        }
        server.stop();
    }
    // ---- the wait after bad handshakes ----
    {
        Store store(file);
        Fake fake;
        Server server(store, fake, "PC", 41991, 0);
        check(server.start(), "a second server for the flood check");
        for (int i = 0; i < 5; ++i) {
            Phone p;
            p.open(41991);
            send(p.s, "\0\0\0\4junk", 8, 0);
            p.closed(300);
        }
        Phone late;
        bool opened = late.open(41991);
        std::string f;
        bool refused = !opened || late.read(f, 800) < 0;
        check(refused, "after five bad handshakes the address waits");
        server.stop();
    }
    DeleteFileW(file.c_str());
    DeleteFileW((file + L".tmp").c_str());
    printf("%d phone server checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
