// The QR code encoder (src/qr_code.hpp): modules checked against a reference encoder (segno) for seven texts that fill versions 1..10 exactly,
// each with its mask, plus the structure every code has (finders, timing, dark module, format bits that decode to level M) and the limits.
#include "../src/qr_code.hpp"
#include <cstdio>
static int checks = 0, failed = 0;
static void check(bool ok, const char* text) {
    ++checks;
    if (!ok) {
        ++failed;
        printf("FAIL %s\n", text);
    }
}
static unsigned long long fnv(const qr::Code& code) {
    unsigned long long h = 0xcbf29ce484222325ULL;
    for (uint8_t d : code.dark) {
        h ^= d ? '1' : '0';
        h *= 0x100000001b3ULL;
    }
    return h;
}
struct Case { const char* text; int mask, version; unsigned long long hash; };
int main() {
    static const Case cases[] = {
        {"29326/ml64?-lg", 0, 1, 0xCA4641939801EC77ULL},
        {"2tjf8?c.z2=-=k-a7edcmp.b3u", 5, 2, 0xA8C74621A74D04EAULL},
        {"2/m7o?s5a&f3=r09fquo6sbe:gzgsyebannd4yz0e:", 2, 3, 0x1DF605E37B66DF60ULL},
        {"?mrvftva0hipgad35l9m26mi0=yhz0nar/tbnlz.=:gcjn2qa-vsyeefn/?pa.", 7, 4, 0xD96357B9A27ECC80ULL},
        {"xx-3i/4:iyl?jto-pmk?9my4.f0dggc6qpzq0.5s7leio49=--ernnber02pdclsx7:ifxi2v&7/i/cb4wtc", 1, 5, 0x810D05C0D18E15A5ULL},
        {"b.?e4etuiee28xcivwf4e0b5:a-&yy/a.eff?hq0vy/3238f76bt.f4boh5-&5qaxtj-m7kv&25puz&qm?1mnyo/unii5wcerkh24rn0y?75u-2uecr.cr:wt=", 4, 7, 0x4855D4FB28B5A619ULL},
        {":b=iz3mbrpjd?h2g?8=?xemm4qla48clorw876-kzof0yi23m?ay9:=6v3u=ng=hnpyft8uqbw6fc2v90r5bne1cl8vi4j7725/fo279s9?k769qt&y-ntj87r:5m08h6a.yb8c7z8:h5fke830zrp45iv147ugm0-bqibcmjoasuwp-5g5/h6-qm71by?07-k8n?8?n7n8-/io?wlu.u", 6, 10, 0x17FD58E0554A87E3ULL},
    };
    for (auto& c : cases) {
        qr::Code code;
        bool ok = qr::encode(c.text, code, c.mask);
        check(ok && code.size == 17 + 4 * c.version && fnv(code) == c.hash, (std::string("modules equal the reference, version ") + std::to_string(c.version)).c_str());
    }
    // structure of an automatically masked code
    qr::Code code;
    check(qr::encode("http://192.168.3.3:47392/d/0123456789abcdef", code), "a web address of the phone link fits");
    check(code.size == 33, "that address is version 4 (33 modules)");
    bool finders = true;
    for (int corner = 0; corner < 3; ++corner) {
        int ox = corner == 1 ? code.size - 7 : 0, oy = corner == 2 ? code.size - 7 : 0;
        for (int y = 0; y < 7; ++y)
            for (int x = 0; x < 7; ++x) {
                int ring = std::max(std::abs(x - 3), std::abs(y - 3));
                finders = finders && code.at(ox + x, oy + y) == (ring != 2);
            }
    }
    check(finders, "the three finder patterns are in place");
    bool timing = true;
    for (int i = 8; i < code.size - 8; ++i) timing = timing && code.at(i, 6) == (i % 2 == 0) && code.at(6, i) == (i % 2 == 0);
    check(timing, "the timing patterns alternate");
    check(code.at(8, code.size - 8), "the dark module is dark");
    // the format bits (15 around the top left finder) decode, after the xor mask, to level M (00) and a valid BCH code
    int bits = 0;
    for (int i = 0; i < 15; ++i) {
        bool bit = i <= 5 ? code.at(8, i) : i == 6 ? code.at(8, 7) : i == 7 ? code.at(8, 8) : i == 8 ? code.at(7, 8) : code.at(14 - i, 8);
        bits |= (bit ? 1 : 0) << i;
    }
    int format = bits ^ 0x5412, data = format >> 10, rem = data;
    for (int i = 0; i < 10; ++i) rem = (rem << 1) ^ ((rem >> 9) * 0x537);
    check((data >> 3) == 0 && (format & 0x3FF) == (rem & 0x3FF), "the format bits say level M and their error check is right");
    // limits and sizes
    qr::Code big;
    check(qr::encode(std::string(213, 'a'), big) && big.size == 57, "213 bytes are the most (version 10)");
    check(!qr::encode(std::string(214, 'a'), big), "214 bytes do not fit");
    qr::Code tiny;
    check(qr::encode("", tiny) && tiny.size == 21, "an empty text is a version 1 code");
    qr::Code a, b;
    qr::encode("same text", a);
    qr::encode("same text", b);
    check(a.dark == b.dark, "the same text always gives the same code");
    printf("%d QR checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
