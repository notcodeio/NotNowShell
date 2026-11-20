// Phone link: the wire format and the cryptography (src/phone_proto.hpp, src/phone_crypto.hpp). Known-answer vectors for the primitives,
// a full key agreement between two sides, and the refusals (tampering, a repeated counter, a point that is not on the curve).
#include "../src/phone_crypto.hpp"
#include <cstdio>
static int checks = 0, failed = 0;
static void check(bool ok, const char* text) {
    ++checks;
    if (!ok) {
        ++failed;
        printf("FAIL %s\n", text);
    }
}
static std::string hex(const std::string& s) {
    static const char* d = "0123456789abcdef";
    std::string o;
    for (unsigned char c : s) o += d[c >> 4], o += d[c & 15];
    return o;
}
int wmain() {
    using namespace phone;
    // ---- Wake-on-LAN ----
    {
        auto card = [](int type, bool up, bool gateway, bool isVirtual, unsigned char last) {
            WakeAdapter a;
            a.type = type;
            a.up = up;
            a.gateway = gateway;
            a.isVirtual = isVirtual;
            unsigned char mac[6] = {0x10, 0x20, 0x30, 0x40, 0x50, last};
            memcpy(a.mac, mac, 6);
            return a;
        };
        std::vector<WakeAdapter> cards = {card(71, true, true, false, 1), card(6, true, false, false, 2), card(6, true, true, false, 3), card(6, true, true, true, 4), card(6, false, true, false, 5), card(24, true, true, false, 6)};
        auto list = wakeAddresses(cards);
        check(list.size() == 3 && (unsigned char)list[0][5] == 3 && (unsigned char)list[1][5] == 2 && (unsigned char)list[2][5] == 1, "wake: the wired card with a gateway first, then other wired, then Wi-Fi; virtual, down and other kinds are left out");
        WakeAdapter zero = card(6, true, true, false, 0);
        memset(zero.mac, 0, 6);
        check(wakeAddresses({zero}).empty() && wakeAddresses({}).empty(), "wake: an empty or all-zero address is no card");
        check(wakeAddresses({card(6, true, true, false, 7), card(6, true, false, false, 7)}).size() == 1, "wake: the same address is listed once");
        std::string mac = " 0@P";
        auto packet = magicPacket(mac);
        bool whole = packet.size() == 102;
        for (int i = 0; i < 6; ++i) whole = whole && (unsigned char)packet[i] == 0xFF;
        for (int i = 0; i < 16; ++i) whole = whole && packet.substr(6 + i * 6, 6) == mac;
        check(whole && magicPacket("short").empty(), "wake: the magic packet is six FF bytes and sixteen copies of the address");
        Writer w;
        w.u32(1).raw(mac.data(), 6);
        Reader r(w.out);
        check(r.u32() == 1 && r.raw(6) == mac && r.ok(), "wake: the answer to ComputerRequest carries raw six-byte addresses");
    }
    // ---- the status of the PC ----
    {
        PcStatus s;
        s.battery = 76;
        s.charging = true;
        s.cpu = 12;
        s.memory = 41;
        s.gpu = -1;
        s.media = 2;
        s.app = "Spotify";
        s.title = "Song ÐÐµÑÐ½Ñ";
        s.artist = "Artist";
        PcStatus got;
        check(decodeStatus(encodeStatus(s), got) && got.battery == 76 && got.charging && got.cpu == 12 && got.memory == 41 && got.gpu == -1 && got.media == 2 && got.app == "Spotify" && got.title == s.title && got.artist == "Artist", "status: every field comes back");
        PcStatus wild;
        wild.cpu = 900;
        wild.memory = -50;
        wild.media = 9;
        wild.title = std::string(5000, 'x');
        PcStatus wildBack;
        check(decodeStatus(encodeStatus(wild), wildBack) && wildBack.cpu == 100 && wildBack.memory == -1 && wildBack.media == 2 && wildBack.title.size() == 300, "status: percentages are held to -1..100 and the texts are cut");
        PcStatus bad;
        check(!decodeStatus("short", bad), "status: a cut message is refused");
    }
    // ---- Writer / Reader ----
    {
        Writer w;
        w.u8(7).u32(0x01020304).i32(-5).u64(0x1122334455667788ull).bytes("abc");
        check(hex(w.out.substr(0, 5)) == "0701020304", "writer: u8 and u32 are big endian");
        Reader r(w.out);
        check(r.u8() == 7 && r.u32() == 0x01020304 && r.i32() == -5 && r.u64() == 0x1122334455667788ull && r.bytes() == "abc" && r.ok() && r.left() == 0, "reader returns what the writer wrote");
        Reader tooShort(w.out.substr(0, 3));
        tooShort.u8();
        tooShort.u32();
        check(!tooShort.ok(), "reader: reading past the end fails");
        Writer big;
        big.u32(1u << 30).raw("xx", 2);
        Reader b(big.out);
        b.bytes();
        check(!b.ok(), "reader: a length longer than the data fails and does not allocate");
        Writer limited;
        limited.bytes(std::string(100, 'x'));
        Reader l(limited.out);
        l.bytes(50);
        check(!l.ok(), "reader: a field over its own limit fails");
    }
    // ---- frames ----
    {
        FrameReader fr;
        std::string f1 = frame("hello"), f2 = frame(""), all = f1 + f2, got;
        for (char c : all) fr.feed(&c, 1);
        check(fr.next(got) && got == "hello" && fr.next(got) && got.empty() && !fr.next(got), "frames: byte by byte delivery gives both frames");
        FrameReader bad;
        char huge[4] = {(char)0x7f, (char)0xff, (char)0xff, (char)0xff};
        bad.feed(huge, 4);
        check(!bad.next(got) && bad.bad(), "frames: an absurd length poisons the reader");
    }
    // ---- names, links, numbers ----
    check(safeFileName("..\\..\\Windows\\evil.exe") == "evil.exe", "file name: a path is cut to its last part");
    check(safeFileName("/etc/passwd") == "passwd", "file name: slashes too");
    check(safeFileName("CON") == "_CON" && safeFileName("nul.txt") == "_nul.txt", "file name: device names get a prefix");
    check(safeFileName("a<b>c:d.txt") == "a_b_c_d.txt", "file name: forbidden characters become _");
    check(safeFileName("  .. ") == "file" && safeFileName("") == "file", "file name: nothing left becomes file");
    check(safeFileName(std::string(300, 'a')).size() == 120, "file name: long names are cut");
    check(webUrl("https://example.com/a?b=1") && webUrl("http://x.y"), "link: http and https are fine");
    check(!webUrl("file:///C:/Windows/notepad.exe") && !webUrl("javascript:alert(1)") && !webUrl("C:\\a.exe") && !webUrl("ms-settings:") && !webUrl("https://a b"), "link: nothing but a web link");
    check(!webUrl("https://x\r\nfoo") && !webUrl(""), "link: no line breaks, not empty");
    unsigned char zero[32] = {0}, one[32] = {0x00, 0x0f, 0x42, 0x41}; // 0x000f4241 = 1000001
    check(pairingNumber(zero) == "000000" && pairingNumber(one) == "000001", "number: six digits, leading zeros kept");
    // ---- known answers ----
    check(hex(crypto::sha256("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "sha256 of abc");
    check(hex(crypto::hmac(std::string(20, '\x0b'), "Hi There")) == "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7", "hmac-sha256, RFC 4231 case 1");
    {
        crypto::Aead aead;
        check(aead.setKey(std::string(32, '\0')), "aes-gcm: the key is accepted");
        auto sealed = aead.seal(0, std::string(16, '\0')); // GCM spec test case 14: zero key, zero nonce, zero block
        check(sealed.size() == 8 + 16 + 16 && hex(sealed.substr(8, 16)) == "cea7403d4d606b6e074ec5d3baf39d18" && hex(sealed.substr(24)) == "d0d1c8a799996bf0265b98b5d48ab919", "aes-gcm: the NIST known answer");
        uint64_t counter = 99;
        std::string plain;
        check(aead.open(sealed, counter, plain) && counter == 0 && plain == std::string(16, '\0'), "aes-gcm: opens what it sealed");
        auto torn = sealed;
        torn[10] ^= 1;
        check(!aead.open(torn, counter, plain), "aes-gcm: a flipped bit is refused");
        auto tornTag = sealed;
        tornTag.back() ^= 1;
        check(!aead.open(tornTag, counter, plain), "aes-gcm: a flipped tag bit is refused");
        auto moved = sealed;
        moved[7] = 1; // the counter is part of the nonce: another counter does not open
        check(!aead.open(moved, counter, plain), "aes-gcm: a changed counter is refused");
        check(!aead.open(sealed.substr(0, 20), counter, plain), "aes-gcm: a short message is refused");
        auto empty = aead.seal(5, "");
        check(aead.open(empty, counter, plain) && plain.empty() && counter == 5, "aes-gcm: an empty message works");
        crypto::Aead other;
        other.setKey(std::string(32, '\1'));
        check(!other.open(sealed, counter, plain), "aes-gcm: another key does not open");
        check(!crypto::Aead().setKey("short"), "aes-gcm: a key of the wrong size is refused");
    }
    // ---- key agreement ----
    {
        crypto::KeyPair a, b;
        auto pa = a.publicKey(), pb = b.publicKey();
        check(a.ok() && b.ok() && pa.size() == 65 && pa[0] == 4 && pb.size() == 65, "ecdh: public keys are 65 byte uncompressed points");
        auto sa = a.agree(pb), sb = b.agree(pa);
        check(sa.size() == 32 && sa == sb, "ecdh: both sides get the same secret");
        crypto::KeyPair c;
        check(c.agree(pb) != sa, "ecdh: a third key gets another secret");
        std::string off = pb;
        off[40] ^= 1;
        check(a.agree(off).empty(), "ecdh: a point that is not on the curve is refused");
        check(a.agree(std::string(65, '\0')).empty() && a.agree("short").empty(), "ecdh: garbage is refused");
        // the schedule: the same on both sides, different keys per direction, and the stored secret changes the keys
        std::string hello = "hello-frame", welcome = "welcome-frame";
        auto k1 = crypto::schedule(sa, hello, welcome, ""), k2 = crypto::schedule(sb, hello, welcome, "");
        check(k1.clientToServer == k2.clientToServer && k1.serverToClient == k2.serverToClient && k1.secret == k2.secret, "schedule: both sides derive the same keys");
        check(k1.clientToServer != k1.serverToClient && k1.secret != k1.clientToServer, "schedule: one key per direction and the secret apart");
        auto k3 = crypto::schedule(sa, hello, welcome, k1.secret);
        check(k3.clientToServer != k1.clientToServer, "schedule: a paired phone gets keys bound to its secret");
        auto k4 = crypto::schedule(sa, hello, "other-welcome", "");
        check(k4.clientToServer != k1.clientToServer, "schedule: a changed hello changes the keys (nobody can edit the handshake)");
        // a whole message both ways
        crypto::Aead send, receive;
        send.setKey(k1.clientToServer);
        receive.setKey(k2.clientToServer);
        Writer m;
        m.u8(ClipText).bytes("привет");
        uint64_t counter = 0;
        std::string plain;
        check(receive.open(send.seal(1, m.out), counter, plain) && plain == m.out && counter == 1, "a message crosses between the two sides");
    }
    printf("%d phone checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
