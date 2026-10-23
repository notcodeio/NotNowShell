#pragma once
// PDF writer of Shellarchy Actions ("Combine into PDF"): one picture per page, written page by page to a sink so a big batch never sits in
// memory. A JPEG is stored as is (DCTDecode); anything else arrives as an opaque 8-bit RGB PNG whose zlib stream is stored as is (FlateDecode
// with PNG predictors), so no compressor is needed here. Pure code: unit-tested in tests/actions_tests.hpp.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
namespace actionspdf {
struct Image {
    bool jpeg = false;
    uint32_t w = 0, h = 0;
    std::vector<uint8_t> data; // the JPEG file, or the joined IDAT data of the PNG
};
inline uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
// Baseline/progressive 3-component JPEG: the size from its SOF marker.
inline bool parseJpeg(std::vector<uint8_t> bytes, Image& out) {
    size_t n = bytes.size(), at = 2;
    if (n < 4 || bytes[0] != 0xFF || bytes[1] != 0xD8) return false;
    while (at + 4 <= n) {
        if (bytes[at] != 0xFF) { ++at; continue; }
        uint8_t marker = bytes[at + 1];
        if (marker == 0xFF) { ++at; continue; }
        if (marker == 0xD8 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) { at += 2; continue; }
        size_t len = (size_t)bytes[at + 2] << 8 | bytes[at + 3];
        if (marker >= 0xC0 && marker <= 0xC2) {
            if (at + 10 > n || len < 8 || bytes[at + 9] != 3) return false;
            out.h = (uint32_t)bytes[at + 5] << 8 | bytes[at + 6];
            out.w = (uint32_t)bytes[at + 7] << 8 | bytes[at + 8];
            out.jpeg = true;
            out.data = std::move(bytes);
            return out.w && out.h;
        }
        at += 2 + len;
    }
    return false;
}
// 8-bit RGB, not interlaced PNG: the size and the joined IDAT data.
inline bool parsePng(const std::vector<uint8_t>& bytes, Image& out) {
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    size_t n = bytes.size(), at = 8;
    if (n < 33 || !std::equal(sig, sig + 8, bytes.begin())) return false;
    bool header = false, ended = false;
    out = Image();
    while (at + 12 <= n && !ended) {
        uint32_t len = be32(&bytes[at]);
        if (len > n || at + 12 + len > n) return false;
        const uint8_t* type = &bytes[at + 4];
        const uint8_t* body = &bytes[at + 8];
        if (!memcmp(type, "IHDR", 4)) {
            if (len < 13 || body[8] != 8 || body[9] != 2 || body[12] != 0) return false;
            out.w = be32(body);
            out.h = be32(body + 4);
            header = true;
        } else if (!memcmp(type, "IDAT", 4)) out.data.insert(out.data.end(), body, body + len);
        else if (!memcmp(type, "IEND", 4)) ended = true;
        at += 12 + len;
    }
    return header && out.w && out.h && !out.data.empty();
}
class Writer {
public:
    using Sink = std::function<bool(const void*, size_t)>; // false = the disk refused
    explicit Writer(Sink sink) : sink_(std::move(sink)), offsets_(2, 0) {}
    bool begin() { return put("%PDF-1.4\n%\xE2\xE3\xCF\xD3\n"); }
    // The page is the picture at 96 dpi (1 px = 0.75 pt).
    bool addPage(const Image& im) {
        int image = 3 + 3 * (int)pages_.size(), content = image + 1, page = image + 2;
        char head[512];
        std::string filter = im.jpeg ? "/Filter /DCTDecode" : "/Filter /FlateDecode /DecodeParms << /Predictor 15 /Colors 3 /BitsPerComponent 8 /Columns " + std::to_string(im.w) + " >>";
        snprintf(head, sizeof(head), "%d 0 obj\n<< /Type /XObject /Subtype /Image /Width %u /Height %u /ColorSpace /DeviceRGB /BitsPerComponent 8 %s /Length %zu >>\nstream\n", image, im.w, im.h, filter.c_str(), im.data.size());
        mark(image);
        if (!put(head) || !put(im.data.data(), im.data.size()) || !put("\nendstream\nendobj\n")) return false;
        char pw[32], ph[32];
        snprintf(pw, sizeof(pw), "%.2f", im.w * 0.75);
        snprintf(ph, sizeof(ph), "%.2f", im.h * 0.75);
        std::string w = pw, h = ph, draw = "q " + w + " 0 0 " + h + " 0 0 cm /Im0 Do Q"; // the matrix [W 0 0 H 0 0] scales the unit square to the page
        mark(content);
        std::string obj = std::to_string(content) + " 0 obj\n<< /Length " + std::to_string(draw.size()) + " >>\nstream\n" + draw + "\nendstream\nendobj\n";
        if (!put(obj)) return false;
        mark(page);
        obj = std::to_string(page) + " 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 " + w + " " + h + "] /Resources << /XObject << /Im0 " + std::to_string(image) + " 0 R >> >> /Contents " + std::to_string(content) + " 0 R >>\nendobj\n";
        if (!put(obj)) return false;
        pages_.push_back(page);
        return true;
    }
    bool finish() {
        std::string kids;
        for (int id : pages_) kids += std::to_string(id) + " 0 R ";
        mark(1);
        if (!put("1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n")) return false;
        mark(2);
        if (!put("2 0 obj\n<< /Type /Pages /Kids [" + kids + "] /Count " + std::to_string(pages_.size()) + " >>\nendobj\n")) return false;
        uint64_t xref = pos_;
        std::string table = "xref\n0 " + std::to_string(offsets_.size() + 1) + "\n0000000000 65535 f \n";
        for (uint64_t off : offsets_) {
            char line[32];
            snprintf(line, sizeof(line), "%010llu 00000 n \n", (unsigned long long)off);
            table += line;
        }
        table += "trailer\n<< /Size " + std::to_string(offsets_.size() + 1) + " /Root 1 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
        return put(table);
    }
    size_t pages() const { return pages_.size(); }
    uint64_t size() const { return pos_; }

private:
    void mark(int id) {
        if ((size_t)id > offsets_.size()) offsets_.resize(id, 0);
        offsets_[id - 1] = pos_;
    }
    bool put(const void* p, size_t n) {
        pos_ += n;
        return !n || sink_(p, n);
    }
    bool put(const std::string& s) { return put(s.data(), s.size()); }
    Sink sink_;
    uint64_t pos_ = 0;
    std::vector<uint64_t> offsets_; // offset of object id (index id-1)
    std::vector<int> pages_;
};
} // namespace actionspdf
