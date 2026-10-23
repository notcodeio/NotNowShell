#pragma once
// Pure part of "File info" and "Remove photo metadata" (Shellarchy Actions): SHA-256, a reader for the few EXIF tags people care about (camera,
// date, GPS, orientation) and byte-level strippers for JPEG and PNG that never re-encode the picture (no quality loss). No window, no file access:
// unit-tested in tests/actions_tests.hpp.
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
namespace actionsclean {
// ---- SHA-256 ----------------------------------------------------------------------------------------------------------------
class Sha256 {
public:
    Sha256() { reset(); }
    void reset() {
        static const uint32_t init[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
        memcpy(h, init, sizeof(h));
        length = 0;
        used = 0;
    }
    void update(const void* data, size_t n) {
        auto p = (const uint8_t*)data;
        length += n;
        while (n) {
            size_t take = std::min<size_t>(n, 64 - used);
            memcpy(block + used, p, take);
            used += take, p += take, n -= take;
            if (used == 64) compress(), used = 0;
        }
    }
    std::string hex() {
        uint64_t bits = length * 8;
        uint8_t pad = 0x80;
        update(&pad, 1);
        pad = 0;
        while (used != 56) update(&pad, 1);
        uint8_t size[8];
        for (int i = 0; i < 8; ++i) size[i] = (uint8_t)(bits >> (56 - 8 * i));
        update(size, 8);
        static const char* digits = "0123456789abcdef";
        std::string out;
        for (uint32_t word : h)
            for (int i = 28; i >= 0; i -= 4) out.push_back(digits[word >> i & 15]);
        return out;
    }

private:
    uint32_t h[8];
    uint8_t block[64];
    uint64_t length;
    size_t used;
    static uint32_t rotr(uint32_t x, int n) { return x >> n | x << (32 - n); }
    void compress() {
        static const uint32_t k[64] = {0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74,
                                       0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d,
                                       0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e,
                                       0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5,
                                       0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) w[i] = (uint32_t)block[4 * i] << 24 | (uint32_t)block[4 * i + 1] << 16 | (uint32_t)block[4 * i + 2] << 8 | block[4 * i + 3];
        for (int i = 16; i < 64; ++i) {
            uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3), s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            uint32_t t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
            uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            hh = g, g = f, f = e, e = d + t1, d = c, c = b, b = a, a = t1 + t2;
        }
        h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e, h[5] += f, h[6] += g, h[7] += hh;
    }
};
// ---- EXIF (the TIFF block of an APP1 "Exif" segment or a PNG eXIf chunk) -------------------------------------------------------------
struct Exif {
    bool valid = false, gps = false;
    int orientation = 1;
    std::string make, model, taken; // "Canon", "EOS 5D", "2024:05:01 10:20:30"
};
inline Exif readExif(const uint8_t* t, size_t n) {
    Exif e;
    if (n < 8 || !((t[0] == 'I' && t[1] == 'I') || (t[0] == 'M' && t[1] == 'M'))) return e;
    bool little = t[0] == 'I';
    auto u16 = [&](size_t at) -> uint32_t { return at + 2 > n ? 0 : little ? t[at] | t[at + 1] << 8 : t[at] << 8 | t[at + 1]; };
    auto u32 = [&](size_t at) -> uint32_t { return at + 4 > n ? 0 : little ? u16(at) | u16(at + 2) << 16 : u16(at) << 16 | u16(at + 2); };
    if (u16(2) != 42) return e;
    e.valid = true;
    // calls back with (tag, type, count, position of the value field) for the entries of the IFD at `at`
    auto walk = [&](size_t at, auto&& each) {
        if (at + 2 > n) return;
        uint32_t count = std::min<uint32_t>(u16(at), 200);
        for (uint32_t i = 0; i < count; ++i) {
            size_t entry = at + 2 + 12 * (size_t)i;
            if (entry + 12 > n) return;
            each(u16(entry), u16(entry + 2), u32(entry + 4), entry + 8);
        }
    };
    auto text = [&](uint32_t type, uint32_t count, size_t field) {
        std::string s;
        if (type != 2 || !count) return s;
        size_t at = count <= 4 ? field : u32(field);
        for (uint32_t i = 0; i < count && at + i < n && t[at + i]; ++i) s.push_back((char)t[at + i]);
        while (!s.empty() && s.back() == ' ') s.pop_back();
        return s;
    };
    uint32_t exifIfd = 0, gpsIfd = 0;
    walk(u32(4), [&](uint32_t tag, uint32_t type, uint32_t count, size_t field) {
        if (tag == 0x0112 && type == 3) e.orientation = (int)u16(field);
        else if (tag == 0x010F) e.make = text(type, count, field);
        else if (tag == 0x0110) e.model = text(type, count, field);
        else if (tag == 0x0132 && e.taken.empty()) e.taken = text(type, count, field);
        else if (tag == 0x8769) exifIfd = u32(field);
        else if (tag == 0x8825) gpsIfd = u32(field);
    });
    if (exifIfd) walk(exifIfd, [&](uint32_t tag, uint32_t type, uint32_t count, size_t field) {
        if (tag == 0x9003) e.taken = text(type, count, field);
    });
    if (gpsIfd) walk(gpsIfd, [&](uint32_t tag, uint32_t, uint32_t, size_t) { // latitude or longitude: a real position, not only the version tag
        if (tag == 2 || tag == 4) e.gps = true;
    });
    if (e.orientation < 1 || e.orientation > 8) e.orientation = 1;
    return e;
}
// ---- JPEG ---------------------------------------------------------------------------------------------------------------------------
inline unsigned be16(const uint8_t* p) { return (unsigned)p[0] << 8 | p[1]; }
inline uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
// The Exif of the first APP1 segment, and the picture size from the SOF marker (0 when not found). Works on a prefix of the file too.
inline bool jpegInfo(const uint8_t* d, size_t n, Exif& exif, uint32_t& w, uint32_t& h) {
    w = h = 0;
    if (n < 4 || d[0] != 0xFF || d[1] != 0xD8) return false;
    size_t at = 2;
    while (at + 4 <= n) {
        if (d[at] != 0xFF) { ++at; continue; }
        uint8_t marker = d[at + 1];
        if (marker == 0xFF) { ++at; continue; }
        if (marker == 0xD8 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) { at += 2; continue; }
        if (marker == 0xD9 || marker == 0xDA) break;
        size_t len = be16(d + at + 2);
        if (len < 2) return false;
        if (marker == 0xE1 && !exif.valid && at + 10 <= n && len >= 8 && !memcmp(d + at + 4, "Exif\0\0", 6)) exif = readExif(d + at + 10, std::min(len - 8, n - at - 10));
        if (marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC && at + 9 <= n) { h = be16(d + at + 5); w = be16(d + at + 7); break; }
        at += 2 + len;
    }
    return true;
}
// A JPEG without personal data: APP1 (Exif, XMP), APP3..APP13 (IPTC, Photoshop…), APP15 and comments are dropped; JFIF (APP0), the colour profile
// (APP2 ICC_PROFILE) and Adobe's colour flag (APP14) stay, and so does every byte from the scan on, so the picture is bit-identical. If the photo
// was stored turned (Exif orientation 2..8) a tiny Exif with ONLY the orientation is written back: the picture must not turn sideways.
inline bool stripJpeg(const std::vector<uint8_t>& in, std::vector<uint8_t>& out, Exif& found) {
    out.clear();
    found = Exif();
    uint32_t w, h;
    if (!jpegInfo(in.data(), in.size(), found, w, h)) return false;
    out.push_back(0xFF), out.push_back(0xD8);
    if (found.valid && found.orientation != 1) {
        const uint8_t seg[] = {0xFF, 0xE1, 0x00, 0x22, 'E', 'x', 'i', 'f', 0, 0, 'M', 'M', 0, 0x2A, 0, 0, 0, 8, 0, 1, 0x01, 0x12, 0, 3, 0, 0, 0, 1, 0, (uint8_t)found.orientation, 0, 0, 0, 0, 0, 0};
        out.insert(out.end(), seg, seg + sizeof(seg));
    }
    size_t at = 2, n = in.size();
    while (at < n) {
        if (in[at] != 0xFF) { out.insert(out.end(), in.begin() + at, in.end()); return true; } // not a segment: keep the rest as it is
        uint8_t marker = at + 1 < n ? in[at + 1] : 0;
        if (marker == 0xFF) { ++at; continue; }
        bool standalone = marker == 0xD8 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7) || marker == 0xD9;
        if (standalone) { out.insert(out.end(), in.begin() + at, in.begin() + std::min(at + 2, n)); at += 2; continue; }
        if (at + 4 > n) return false;
        size_t len = be16(&in[at + 2]);
        if (len < 2 || at + 2 + len > n) return false;
        if (marker == 0xDA) { out.insert(out.end(), in.begin() + at, in.end()); return true; } // the scan and everything after it
        bool keep = !(marker == 0xE1 || (marker >= 0xE3 && marker <= 0xED) || marker == 0xEF || marker == 0xFE);
        if (marker == 0xE2 && !(len >= 14 && !memcmp(&in[at + 4], "ICC_PROFILE", 11))) keep = false; // MPF and friends, not the colour profile
        if (keep) out.insert(out.end(), in.begin() + at, in.begin() + at + 2 + len);
        at += 2 + len;
    }
    return true;
}
// ---- PNG ----------------------------------------------------------------------------------------------------------------------------
// Drops tEXt, iTXt, zTXt (text, XMP), eXIf and tIME; every other chunk is copied whole, so all CRCs stay valid and the pixels are untouched.
inline bool stripPng(const std::vector<uint8_t>& in, std::vector<uint8_t>& out, Exif& found) {
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    out.clear();
    found = Exif();
    size_t n = in.size(), at = 8;
    if (n < 33 || memcmp(in.data(), sig, 8)) return false;
    out.insert(out.end(), in.begin(), in.begin() + 8);
    while (at + 12 <= n) {
        uint32_t len = be32(&in[at]);
        if ((uint64_t)at + 12 + len > n) return false;
        const uint8_t* type = &in[at + 4];
        bool drop = !memcmp(type, "tEXt", 4) || !memcmp(type, "iTXt", 4) || !memcmp(type, "zTXt", 4) || !memcmp(type, "eXIf", 4) || !memcmp(type, "tIME", 4);
        if (!memcmp(type, "eXIf", 4)) found = readExif(&in[at + 8], len);
        if (!drop) out.insert(out.end(), in.begin() + at, in.begin() + at + 12 + len);
        bool end = !memcmp(type, "IEND", 4);
        at += 12 + len;
        if (end) break;
    }
    out.insert(out.end(), in.begin() + std::min(at, n), in.end()); // anything after IEND stays
    return true;
}
inline bool pngSize(const uint8_t* d, size_t n, uint32_t& w, uint32_t& h) {
    if (n < 24 || memcmp(d + 12, "IHDR", 4)) return false;
    w = be32(d + 16), h = be32(d + 20);
    return true;
}
} // namespace actionsclean
