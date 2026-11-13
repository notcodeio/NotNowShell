#pragma once
// Reading archives and packed documents without any library: deflate (RFC 1951), the file lists of ZIP, TAR (also .tar.gz / .tgz /
// .gz), RAR 4/5 and 7-Zip, and the text of Office Open XML and OpenDocument files (docx, xlsx, pptx, odt, ods, odp). Pure: the
// bytes come in through `Source`, nothing here touches a file or a window (unit-tested in tests/unit.cpp). Written from the format
// descriptions; the limits (entry counts, output sizes) keep a damaged or hostile file from costing time or memory.
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
#include "lzma_decode.hpp"
#include "strings.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace archive {
// ---- Deflate ---------------------------------------------------------------------------------------------------------------
namespace detail {
struct Bits {
    const uint8_t* data;
    size_t size, pos = 0;
    uint32_t buffer = 0;
    int count = 0;
    bool failed = false;
    int take(int need) {
        uint32_t value = buffer;
        while (count < need) {
            if (pos >= size) {
                failed = true;
                return 0;
            }
            value |= (uint32_t)data[pos++] << count;
            count += 8;
        }
        buffer = need >= 32 ? 0 : value >> need;
        count -= need;
        return (int)(value & ((1u << need) - 1u));
    }
};
struct Huffman {
    short counts[16];
    short symbols[320];
};
// Canonical Huffman tables as in the deflate description: `lengths[i]` is the code length of symbol i. Returns the amount of unused
// code space (0 complete, >0 incomplete, <0 over-subscribed).
inline int build(Huffman& h, const short* lengths, int n) {
    for (int len = 0; len < 16; ++len) h.counts[len] = 0;
    for (int s = 0; s < n; ++s) ++h.counts[lengths[s]];
    if (h.counts[0] == n) return 0;
    int left = 1;
    for (int len = 1; len < 16; ++len) {
        left <<= 1;
        left -= h.counts[len];
        if (left < 0) return left;
    }
    short offsets[16];
    offsets[1] = 0;
    for (int len = 1; len < 15; ++len) offsets[len + 1] = (short)(offsets[len] + h.counts[len]);
    for (int s = 0; s < n; ++s)
        if (lengths[s] != 0) h.symbols[offsets[lengths[s]]++] = (short)s;
    return left;
}
inline int decode(Bits& in, const Huffman& h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; ++len) {
        code |= in.take(1);
        if (in.failed) return -1;
        int count = h.counts[len];
        if (code - count < first) return h.symbols[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}
} // namespace detail
// Raw deflate stream -> `out`. Stops quietly once `limit` bytes were produced (a preview needs the start only); false when the
// stream is damaged before that.
inline bool inflate(const uint8_t* data, size_t size, size_t limit, std::vector<uint8_t>& out) {
    using namespace detail;
    static const short lengthBase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const short lengthExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const short distBase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const short distExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    Bits in{data, size};
    out.clear();
    int last;
    do {
        last = in.take(1);
        int type = in.take(2);
        if (in.failed) return false;
        if (type == 0) { // stored
            in.buffer = 0;
            in.count = 0;
            if (in.pos + 4 > size) return false;
            unsigned len = data[in.pos] | (data[in.pos + 1] << 8), inv = data[in.pos + 2] | (data[in.pos + 3] << 8);
            in.pos += 4;
            if (len != (~inv & 0xFFFF) || in.pos + len > size) return false;
            size_t room = limit > out.size() ? limit - out.size() : 0;
            out.insert(out.end(), data + in.pos, data + in.pos + std::min<size_t>(len, room));
            in.pos += len;
        } else if (type == 1 || type == 2) {
            Huffman lit, dist;
            if (type == 1) {
                short lengths[320];
                int s = 0;
                for (; s < 144; ++s) lengths[s] = 8;
                for (; s < 256; ++s) lengths[s] = 9;
                for (; s < 280; ++s) lengths[s] = 7;
                for (; s < 288; ++s) lengths[s] = 8;
                build(lit, lengths, 288);
                for (s = 0; s < 30; ++s) lengths[s] = 5;
                build(dist, lengths, 30);
            } else {
                static const short order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
                int nlen = in.take(5) + 257, ndist = in.take(5) + 1, ncode = in.take(4) + 4;
                if (in.failed || nlen > 286 || ndist > 30) return false;
                short lengths[320];
                int index = 0;
                for (; index < ncode; ++index) lengths[order[index]] = (short)in.take(3);
                for (; index < 19; ++index) lengths[order[index]] = 0;
                Huffman code;
                if (build(code, lengths, 19) != 0) return false;
                index = 0;
                while (index < nlen + ndist) {
                    int symbol = decode(in, code);
                    if (symbol < 0) return false;
                    if (symbol < 16) lengths[index++] = (short)symbol;
                    else {
                        int len = 0, repeat;
                        if (symbol == 16) {
                            if (index == 0) return false;
                            len = lengths[index - 1];
                            repeat = 3 + in.take(2);
                        } else if (symbol == 17) repeat = 3 + in.take(3);
                        else repeat = 11 + in.take(7);
                        if (in.failed || index + repeat > nlen + ndist) return false;
                        while (repeat--) lengths[index++] = (short)len;
                    }
                }
                if (lengths[256] == 0) return false;
                int err = build(lit, lengths, nlen);
                if (err < 0 || (err > 0 && nlen - lit.counts[0] != 1)) return false;
                err = build(dist, lengths + nlen, ndist);
                if (err < 0 || (err > 0 && ndist - dist.counts[0] != 1)) return false;
            }
            for (;;) {
                int symbol = decode(in, lit);
                if (symbol < 0) return false;
                if (symbol < 256) {
                    if (out.size() >= limit) return true;
                    out.push_back((uint8_t)symbol);
                } else if (symbol == 256) break;
                else {
                    symbol -= 257;
                    if (symbol >= 29) return false;
                    int len = lengthBase[symbol] + in.take(lengthExtra[symbol]);
                    int ds = decode(in, dist);
                    if (ds < 0 || ds >= 30) return false;
                    size_t distance = (size_t)distBase[ds] + (size_t)in.take(distExtra[ds]);
                    if (in.failed || distance > out.size()) return false;
                    for (int k = 0; k < len; ++k) {
                        if (out.size() >= limit) return true;
                        out.push_back(out[out.size() - distance]);
                    }
                }
            }
        } else
            return false;
        if (out.size() >= limit) return true;
    } while (!last);
    return true;
}
// ---- Reading through a callback -------------------------------------------------------------------------------------------
struct Source {
    uint64_t size = 0;
    std::function<bool(uint64_t offset, uint8_t* buffer, size_t count)> read;
    bool at(uint64_t offset, uint8_t* buffer, size_t count) const { return offset <= size && count <= size - offset && read && read(offset, buffer, count); }
};
struct Item {
    std::wstring name; // with `/` between folders
    uint64_t size = 0, packed = 0, headerAt = 0;
    bool directory = false;
    unsigned method = 0;
};
constexpr size_t MaxItems = 20000;
inline uint16_t u16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
inline uint32_t u32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
inline uint64_t u64(const uint8_t* p) { return (uint64_t)u32(p) | ((uint64_t)u32(p + 4) << 32); }
// Names in an archive are UTF-8 (or the old OEM code page): UTF-8 when it is valid, else every byte as Latin-1.
inline std::wstring decodeName(const uint8_t* bytes, size_t count) {
    std::wstring out;
    if (!count) return out;
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char*)bytes, (int)count, nullptr, 0);
    if (n > 0) {
        out.resize((size_t)n);
        MultiByteToWideChar(CP_UTF8, 0, (const char*)bytes, (int)count, out.data(), n);
    } else
        for (size_t i = 0; i < count; ++i) out += (wchar_t)bytes[i];
    for (auto& c : out)
        if (c == L'\\') c = L'/';
    return out;
}
// ---- ZIP -----------------------------------------------------------------------------------------------------------------
inline bool listZip(const Source& src, std::vector<Item>& items) {
    items.clear();
    if (src.size < 22) return false;
    size_t tail = (size_t)std::min<uint64_t>(src.size, 66000);
    std::vector<uint8_t> end(tail);
    if (!src.at(src.size - tail, end.data(), tail)) return false;
    size_t at = std::string::npos;
    for (size_t i = tail - 22 + 1; i-- > 0;)
        if (end[i] == 'P' && end[i + 1] == 'K' && end[i + 2] == 5 && end[i + 3] == 6) {
            at = i;
            break;
        }
    if (at == std::string::npos) return false;
    uint64_t entries = u16(&end[at + 10]), size = u32(&end[at + 12]), offset = u32(&end[at + 16]);
    if (entries == 0xFFFF || size == 0xFFFFFFFFu || offset == 0xFFFFFFFFu) { // ZIP64: the locator sits right before the end record
        if (at >= 20 && end[at - 20] == 'P' && end[at - 19] == 'K' && end[at - 18] == 6 && end[at - 17] == 7) {
            uint64_t record = u64(&end[at - 20 + 8]);
            uint8_t head[56];
            if (src.at(record, head, 56) && head[0] == 'P' && head[1] == 'K' && head[2] == 6 && head[3] == 6) {
                entries = u64(head + 32);
                size = u64(head + 40);
                offset = u64(head + 48);
            }
        }
    }
    if (size > (64u << 20) || offset + size > src.size) return false;
    std::vector<uint8_t> directory((size_t)size);
    if (size && !src.at(offset, directory.data(), (size_t)size)) return false;
    size_t p = 0;
    while (p + 46 <= directory.size() && items.size() < MaxItems && items.size() < entries + 1) {
        if (u32(&directory[p]) != 0x02014B50) break;
        uint16_t flags = u16(&directory[p + 8]), method = u16(&directory[p + 10]), nameLen = u16(&directory[p + 28]), extraLen = u16(&directory[p + 30]), commentLen = u16(&directory[p + 32]);
        uint64_t packed = u32(&directory[p + 20]), unpacked = u32(&directory[p + 24]), header = u32(&directory[p + 42]);
        if (p + 46 + nameLen + extraLen + commentLen > directory.size()) break;
        Item item;
        item.name = decodeName(&directory[p + 46], nameLen);
        (void)flags;
        // ZIP64 extra field (id 1): the fields that did not fit in 32 bits, in this order
        for (size_t e = p + 46 + nameLen, stop = e + extraLen; e + 4 <= stop;) {
            uint16_t id = u16(&directory[e]), len = u16(&directory[e + 2]);
            if (id == 1) {
                size_t f = e + 4;
                if (unpacked == 0xFFFFFFFFu && f + 8 <= stop) { unpacked = u64(&directory[f]); f += 8; }
                if (packed == 0xFFFFFFFFu && f + 8 <= stop) { packed = u64(&directory[f]); f += 8; }
                if (header == 0xFFFFFFFFu && f + 8 <= stop) { header = u64(&directory[f]); }
            }
            e += 4 + len;
        }
        item.size = unpacked;
        item.packed = packed;
        item.method = method;
        item.headerAt = header;
        item.directory = !item.name.empty() && item.name.back() == L'/';
        items.push_back(std::move(item));
        p += 46 + nameLen + extraLen + commentLen;
    }
    return !items.empty() || entries == 0;
}
// The (start of the) content of one ZIP entry. False for encrypted or unsupported methods.
inline bool readZipEntry(const Source& src, const Item& item, size_t limit, std::vector<uint8_t>& out) {
    out.clear();
    uint8_t head[30];
    if (!src.at(item.headerAt, head, 30) || u32(head) != 0x04034B50) return false;
    if (u16(head + 6) & 1) return false; // encrypted
    uint64_t start = item.headerAt + 30 + u16(head + 26) + u16(head + 28);
    uint64_t take = std::min<uint64_t>(item.packed, 16u << 20);
    if (start + take > src.size) return false;
    std::vector<uint8_t> packed((size_t)take);
    if (take && !src.at(start, packed.data(), (size_t)take)) return false;
    if (item.method == 0) {
        out.assign(packed.begin(), packed.begin() + std::min<size_t>(packed.size(), limit));
        return true;
    }
    if (item.method == 8) return inflate(packed.data(), packed.size(), limit, out);
    return false;
}
// ---- TAR / GZIP -----------------------------------------------------------------------------------------------------------
inline uint64_t tarNumber(const uint8_t* p, size_t n) {
    if (p[0] & 0x80) { // base-256 for big values
        uint64_t v = p[0] & 0x7F;
        for (size_t i = 1; i < n; ++i) v = (v << 8) | p[i];
        return v;
    }
    uint64_t v = 0;
    for (size_t i = 0; i < n && p[i] >= '0' && p[i] <= '7'; ++i) v = v * 8 + (p[i] - '0');
    return v;
}
inline std::string tarString(const uint8_t* p, size_t n) {
    size_t len = 0;
    while (len < n && p[len]) ++len;
    return std::string((const char*)p, len);
}
inline bool listTar(const Source& src, std::vector<Item>& items) {
    items.clear();
    uint64_t at = 0;
    std::string longName;
    int zeroBlocks = 0;
    while (at <= src.size && src.size - at >= 512 && items.size() < MaxItems) {
        uint8_t block[512];
        if (!src.at(at, block, 512)) break;
        bool zero = std::all_of(block, block + 512, [](uint8_t b) { return b == 0; });
        if (zero) {
            if (++zeroBlocks >= 2) break;
            at += 512;
            continue;
        }
        zeroBlocks = 0;
        // the checksum field must agree, or this is no tar file
        uint64_t expected = tarNumber(block + 148, 8), sum = 0;
        for (int i = 0; i < 512; ++i) sum += (i >= 148 && i < 156) ? 32 : block[i];
        if (sum != expected) return !items.empty();
        char type = (char)block[156];
        uint64_t size = tarNumber(block + 124, 12);
        auto name = tarString(block, 100);
        if (!memcmp(block + 257, "ustar", 5)) {
            auto prefix = tarString(block + 345, 155);
            if (!prefix.empty()) name = prefix + "/" + name;
        }
        uint64_t data = at + 512;
        // A gzip preview may contain only the beginning of the payload, so its
        // declared size need not fit src. It must still advance without wrap.
        uint64_t padding = (512 - size % 512) % 512;
        if (size > UINT64_MAX - data || padding > UINT64_MAX - data - size) return !items.empty();
        uint64_t next = data + size + padding;
        if (type == 'L' || type == 'K') { // GNU long name / link name
            if (type == 'L' && size < 4096) {
                std::vector<uint8_t> text((size_t)size);
                if (src.at(data, text.data(), text.size())) longName = tarString(text.data(), text.size());
            }
            at = next;
            continue;
        }
        if (type == 'x' || type == 'g') { // pax header: only the path matters
            if (size < 65536) {
                std::vector<uint8_t> text((size_t)size);
                if (src.at(data, text.data(), text.size())) {
                    std::string all((const char*)text.data(), text.size());
                    auto k = all.find(" path=");
                    if (k != std::string::npos) {
                        auto e = all.find('\n', k);
                        longName = all.substr(k + 6, e == std::string::npos ? std::string::npos : e - k - 6);
                    }
                }
            }
            at = next;
            continue;
        }
        if (!longName.empty()) name = longName;
        longName.clear();
        Item item;
        item.name = decodeName((const uint8_t*)name.data(), name.size());
        item.directory = type == '5' || (!item.name.empty() && item.name.back() == L'/');
        item.size = item.directory ? 0 : size;
        item.packed = size;
        item.headerAt = at;
        if (type == '0' || type == '\0' || type == '5' || type == '7') items.push_back(std::move(item));
        at = next;
    }
    return !items.empty();
}
// The start of the decompressed content of a gzip file (a single deflate member).
inline bool gunzip(const uint8_t* data, size_t size, size_t limit, std::vector<uint8_t>& out, std::wstring* originalName = nullptr) {
    if (size < 18 || data[0] != 0x1F || data[1] != 0x8B || data[2] != 8) return false;
    uint8_t flags = data[3];
    if (flags & 0xE0) return false;
    size_t p = 10;
    if (flags & 4) {
        if (p + 2 > size) return false;
        size_t extra = u16(data + p);
        p += 2;
        if (extra > size - p) return false;
        p += extra;
    }
    if (flags & 8) { // original file name
        size_t e = p;
        while (e < size && data[e]) ++e;
        if (e == size) return false;
        if (originalName) *originalName = decodeName(data + p, e - p);
        p = e + 1;
    }
    if (flags & 16) {
        while (p < size && data[p]) ++p;
        if (p == size) return false;
        ++p;
    }
    if (flags & 2) {
        if (size - p < 2) return false;
        p += 2;
    }
    if (p >= size) return false;
    return inflate(data + p, size - p, limit, out);
}
// ---- RAR 4 and 5 ----------------------------------------------------------------------------------------------------------
inline bool vint(const std::vector<uint8_t>& b, size_t& p, uint64_t& value) {
    value = 0;
    for (int shift = 0; shift < 64 && p < b.size(); shift += 7) {
        uint8_t byte = b[p++];
        value |= (uint64_t)(byte & 0x7F) << shift;
        if (!(byte & 0x80)) return true;
    }
    return false;
}
inline bool listRar(const Source& src, std::vector<Item>& items) {
    items.clear();
    uint8_t sig[8];
    if (!src.at(0, sig, 8) || memcmp(sig, "Rar!\x1A\x07", 6) != 0) return false;
    bool five = sig[6] == 1;
    uint64_t at = five ? 8 : 7;
    while (items.size() < MaxItems && at + 7 <= src.size) {
        if (five) {
            uint8_t head[32];
            size_t got = (size_t)std::min<uint64_t>(sizeof(head), src.size - at);
            if (!src.at(at, head, got) || got < 8) break;
            std::vector<uint8_t> b(head + 4, head + got);
            size_t p = 0;
            uint64_t headerSize;
            if (!vint(b, p, headerSize) || headerSize > 1u << 20) break;
            uint64_t blockStart = at + 4 + p; // after the size field
            std::vector<uint8_t> body((size_t)headerSize);
            if (!src.at(blockStart, body.data(), body.size())) break;
            size_t q = 0;
            uint64_t type, flags, extra = 0, dataSize = 0;
            if (!vint(body, q, type) || !vint(body, q, flags)) break;
            if ((flags & 1) && !vint(body, q, extra)) break;
            if ((flags & 2) && !vint(body, q, dataSize)) break;
            if (type == 2) { // file header
                uint64_t fileFlags, unpacked, attributes, comp, host, nameLen;
                if (!vint(body, q, fileFlags) || !vint(body, q, unpacked) || !vint(body, q, attributes)) break;
                if (fileFlags & 2) q += 4; // mtime
                if (fileFlags & 4) q += 4; // crc
                if (!vint(body, q, comp) || !vint(body, q, host) || !vint(body, q, nameLen) || q + nameLen > body.size()) break;
                Item item;
                item.name = decodeName(&body[q], (size_t)nameLen);
                item.directory = (fileFlags & 1) != 0;
                item.size = item.directory ? 0 : unpacked;
                item.packed = dataSize;
                items.push_back(std::move(item));
            } else if (type == 5) break; // end of archive
            at = blockStart + headerSize + dataSize;
        } else {
            uint8_t head[32];
            if (!src.at(at, head, 7)) break;
            uint8_t type = head[2];
            uint16_t flags = u16(head + 3), size = u16(head + 5);
            if (size < 7) break;
            uint64_t add = 0;
            if (flags & 0x8000) {
                if (!src.at(at + 7, head + 7, 4)) break;
                add = u32(head + 7);
            }
            if (type == 0x74) { // file header
                std::vector<uint8_t> h(size);
                if (!src.at(at, h.data(), size) || size < 32) break;
                uint64_t pack = u32(&h[7]), unp = u32(&h[11]);
                uint16_t nameLen = u16(&h[26]);
                size_t nameAt = 32;
                if (flags & 0x100) {
                    if (size < 40) break;
                    pack |= (uint64_t)u32(&h[32]) << 32;
                    unp |= (uint64_t)u32(&h[36]) << 32;
                    nameAt = 40;
                }
                if (nameAt + nameLen > h.size()) break;
                Item item;
                item.name = decodeName(&h[nameAt], nameLen);
                item.directory = (flags & 0xE0) == 0xE0;
                item.size = item.directory ? 0 : unp;
                item.packed = pack;
                items.push_back(std::move(item));
                add = pack;
            } else if (type == 0x7B) break;
            at += size + add;
        }
    }
    return !items.empty();
}
// ---- 7-Zip -----------------------------------------------------------------------------------------------------------------
// The file list of a 7z file; the header is read plainly or unpacked from its LZMA form (lzma_decode.hpp). Whatever cannot be read: false, and the preview
// says so instead of listing.
#define NOTNOW_SEVEN_BUDGETS 1
struct SevenLimits {
    size_t headerBytes = 8u << 20, nameBytes = 8u << 20, memoryBytes = 64u << 20;
    size_t items = MaxItems, streams = 65536;
    uint64_t operations = 16u << 20;
    DWORD timeoutMs = 1500;
};
struct SevenBudget {
    const SevenLimits& limits;
    ULONGLONG deadline;
    uint64_t operations = 0, streams = 0, names = 0, memory = 0;
    bool good = true;
    explicit SevenBudget(const SevenLimits& value) : limits(value), deadline(GetTickCount64() + value.timeoutMs) {
        good = value.streams <= (1u << 20) && value.items <= MaxItems && value.headerBytes <= (8u << 20) &&
               value.nameBytes <= (8u << 20) && value.memoryBytes <= (128u << 20);
    }
    bool step(uint64_t n = 1) {
        if (!good || n > limits.operations - std::min(limits.operations, operations) || GetTickCount64() >= deadline)
            return good = false;
        operations += n;
        return true;
    }
    bool useStreams(uint64_t n) {
        if (n > limits.streams || n > (uint64_t)limits.streams * 4 - std::min<uint64_t>((uint64_t)limits.streams * 4, streams))
            return good = false;
        streams += n;
        return step();
    }
    bool name(uint64_t bytes) {
        if (bytes > limits.nameBytes - std::min<uint64_t>(limits.nameBytes, names)) return good = false;
        names += bytes;
        return step();
    }
    bool allocate(uint64_t bytes) {
        if (bytes > limits.memoryBytes - std::min<uint64_t>(limits.memoryBytes, memory)) return good = false;
        memory += bytes;
        return step();
    }
};
struct SevenReader {
    const std::vector<uint8_t>& bytes;
    SevenBudget& budget;
    size_t p = 0;
    bool good = true;
    bool ok() const { return good && budget.good; }
    uint8_t byte() {
        if (!ok() || !budget.step() || p >= bytes.size()) { good = false; p = bytes.size(); return 0; }
        return bytes[p++];
    }
    bool skip(uint64_t n) {
        if (!ok() || !budget.step() || p > bytes.size() || n > bytes.size() - p) {
            good = false; p = bytes.size(); return false;
        }
        p += (size_t)n;
        return true;
    }
    uint64_t number() {
        uint8_t first = byte(), mask = 0x80;
        uint64_t value = 0;
        for (int i = 0; i < 8 && ok(); ++i) {
            if (!(first & mask)) return value | (uint64_t)(first & (mask - 1u)) << (8 * i);
            value |= (uint64_t)byte() << (8 * i);
            mask >>= 1;
        }
        return value;
    }
};
// An encoded header (0x17): a StreamsInfo that says where the packed real header lies and how it is packed. Only the one layout 7-Zip
// writes for it is understood (one folder, one LZMA coder); anything else leaves `h` as it is and returns false.
inline bool unpackSevenHeader(const Source& src, std::vector<uint8_t>& h, SevenBudget& budget) {
    SevenReader r{h, budget};
    r.p = 1;
    size_t& p = r.p;
    if (p >= h.size() || r.byte() != 0x06) return false;
    uint64_t packPos = r.number(), packStreams = r.number(), packSize = 0;
    if (packStreams != 1 || p >= h.size() || r.byte() != 0x09) return false;
    packSize = r.number();
    if (p >= h.size()) return false;
    if (h[p] == 0x0A) { // CRC of the packed stream: not checked
        ++p;
        if (p >= h.size()) return false;
        if (!r.byte()) r.skip((packStreams + 7) / 8);
        r.skip(4 * packStreams);
    }
    if (p >= h.size() || r.byte() != 0x00 || p >= h.size() || r.byte() != 0x07 || p >= h.size() || r.byte() != 0x0B) return false;
    if (r.number() != 1 || p + 2 >= h.size() || r.byte() != 0 || r.number() != 1) return false;
    uint8_t flags = r.byte();
    static const uint8_t lzmaId[] = {0x03, 0x01, 0x01};
    if ((flags & 0x1F) != 3 || !(flags & 0x20) || p + 3 > h.size() || memcmp(&h[p], lzmaId, 3) != 0) return false;
    r.skip(3);
    if (r.number() != 5 || p + 5 >= h.size()) return false;
    uint8_t props[5];
    memcpy(props, &h[p], 5);
    r.skip(5);
    if (p >= h.size() || r.byte() != 0x0C) return false;
    uint64_t unpackSize = r.number();
    if (!r.ok() || unpackSize == 0 || unpackSize > budget.limits.headerBytes || packSize == 0 ||
        packSize > budget.limits.headerBytes || src.size < 32 || packPos > src.size - 32 || packSize > src.size - 32 - packPos ||
        !budget.allocate(packSize) || !budget.allocate(unpackSize)) return false;
    std::vector<uint8_t> packed((size_t)packSize), real;
    if (!src.at(32 + packPos, packed.data(), packed.size())) return false;
    lzma::Limits decodeLimits;
    decodeLimits.outputBytes = budget.limits.headerBytes;
    auto now = GetTickCount64();
    if (now >= budget.deadline) return false;
    decodeLimits.timeoutMs = (uint32_t)(budget.deadline - now);
    if (!lzma::decode(props, packed.data(), packed.size(), (size_t)unpackSize, real, decodeLimits) || !budget.step()) return false;
    h = std::move(real);
    return true;
}
inline bool listSevenZip(const Source& src, std::vector<Item>& items, bool* compressedHeader = nullptr,
                         const SevenLimits& limits = {}) {
    items.clear();
    SevenBudget budget(limits);
    if (!budget.step()) return false;
    uint8_t start[32];
    if (compressedHeader) *compressedHeader = false;
    if (!src.at(0, start, 32) || memcmp(start, "7z\xBC\xAF\x27\x1C", 6) != 0) return false;
    uint64_t offset = u64(start + 12), size = u64(start + 20);
    if (size == 0) return true; // an empty archive
    if (src.size < 32 || size > limits.headerBytes || offset > src.size - 32 || size > src.size - 32 - offset ||
        !budget.allocate(size)) return false;
    std::vector<uint8_t> h((size_t)size);
    if (!src.at(32 + offset, h.data(), h.size())) return false;
    for (int layers = 0; layers < 2 && !h.empty() && h[0] == 0x17; ++layers)
        if (!unpackSevenHeader(src, h, budget)) break;
    SevenReader r{h, budget};
    size_t& p = r.p;
    if (h.empty() || r.byte() != 0x01) { // 0x17 left: an encoded header that could not be unpacked
        if (compressedHeader) *compressedHeader = true;
        return false;
    }
    std::vector<std::wstring> names;
    std::vector<uint64_t> sizes;
    std::vector<bool> emptyStream, emptyFile;
    // Header: [MainStreamsInfo (0x04)] FilesInfo (0x05). The sizes of the files come from the SubStreamsInfo, which we walk only far
    // enough to read them; a layout we do not know ends the walk, the names are still listed.
    auto skipStreams = [&]() -> bool {
        // PackInfo (6), UnpackInfo (7), SubStreamsInfo (8), End (0)
        std::vector<uint64_t> folderOutputs;
        std::vector<uint64_t> streamsPerFolder;
        std::vector<bool> folderCrc;
        std::vector<uint64_t> folderUnpack;
        auto digests = [&](uint64_t n, std::vector<bool>& defined) -> bool { // a digest list: "all defined" byte or a bit mask, then 4 bytes each
            if (n > limits.streams || !budget.useStreams(n) || !budget.step(n) || p >= h.size()) return false;
            defined.assign((size_t)n, true);
            if (!r.byte()) {
                for (uint64_t i = 0; i < n; ++i) {
                    size_t byte = p + (size_t)(i / 8);
                    if (byte >= h.size()) return false;
                    defined[(size_t)i] = (h[byte] & (0x80 >> (i % 8))) != 0;
                }
                r.skip((n + 7) / 8);
            }
            uint64_t count = 0;
            for (bool b : defined) count += b;
            r.skip(4 * count);
            return r.ok() && p <= h.size();
        };
        while (r.ok() && p < h.size()) {
            uint8_t id = r.byte();
            if (id == 0x00) {
                if (sizes.empty()) sizes = folderUnpack; // no SubStreamsInfo: one file per folder
                return true;
            }
            if (id == 0x06) {
                r.number();
                uint64_t packStreams = r.number();
                if (!r.ok() || !budget.useStreams(packStreams)) return false;
                while (r.ok() && p < h.size()) {
                    uint8_t sub = r.byte();
                    if (sub == 0x00) break;
                    if (sub == 0x09)
                        for (uint64_t i = 0; i < packStreams; ++i) r.number();
                    else if (sub == 0x0A) {
                        if (p >= h.size()) return false;
                        if (!r.byte()) r.skip((packStreams + 7) / 8); // not all defined
                        r.skip(4 * packStreams);
                    } else
                        return false;
                }
            } else if (id == 0x07) {
                if (p >= h.size() || r.byte() != 0x0B) return false;
                uint64_t folders = r.number();
                if (!r.ok() || !budget.useStreams(folders)) return false;
                if (p >= h.size() || r.byte() != 0) return false; // external
                for (uint64_t f = 0; f < folders && r.ok(); ++f) {
                    uint64_t coders = r.number();
                    if (!r.ok() || !coders || coders > 32) return false;
                    uint64_t totalOut = 0, totalIn = 0;
                    for (uint64_t c = 0; c < coders && r.ok(); ++c) {
                        if (p >= h.size()) return false;
                        uint8_t flags = r.byte();
                        size_t idSize = flags & 0x0F;
                        if (!idSize || !r.skip(idSize)) return false;
                        uint64_t in = 1, out = 1;
                        if (flags & 0x10) {
                            in = r.number();
                            out = r.number();
                            if (!in || !out || in > 32 || out > 32) return false;
                        }
                        totalIn += in;
                        totalOut += out;
                        if (flags & 0x20) {
                            uint64_t props = r.number();
                            if (!r.skip(props)) return false;
                        }
                    }
                    uint64_t bind = totalOut ? totalOut - 1 : 0;
                    for (uint64_t b = 0; b < bind; ++b) {
                        r.number();
                        r.number();
                    }
                    if (totalIn <= bind || !budget.useStreams(totalOut)) return false;
                    uint64_t packed = totalIn - bind;
                    if (packed > 1)
                        for (uint64_t k = 0; k < packed; ++k) r.number();
                    folderOutputs.push_back(totalOut);
                }
                if (p >= h.size() || r.byte() != 0x0C) return false;
                for (uint64_t f = 0; f < folders && r.ok(); ++f) {
                    uint64_t last = 0;
                    for (uint64_t o = 0; o < folderOutputs[(size_t)f]; ++o) last = r.number(); // unpack sizes (the last one is the folder's)
                    folderUnpack.push_back(last);
                }
                if (p < h.size() && h[p] == 0x0A) {
                    ++p;
                    if (!digests(folders, folderCrc)) return false;
                }
                if (p >= h.size() || r.byte() != 0x00) return false;
                streamsPerFolder.assign((size_t)folders, 1);
            } else if (id == 0x08) { // SubStreamsInfo: walked only to get past it (stream counts, sizes, CRCs)
                while (r.ok() && p < h.size()) {
                    uint8_t sub = r.byte();
                    if (sub == 0x00) break;
                    if (sub == 0x0D) {
                        for (auto& s : streamsPerFolder) {
                            s = r.number();
                            if (!r.ok() || !budget.useStreams(s)) return false;
                        }
                    } else if (sub == 0x09) {
                        sizes.clear();
                        for (size_t f = 0; f < streamsPerFolder.size(); ++f) {
                            uint64_t sum = 0;
                            for (uint64_t k = 1; k < streamsPerFolder[f] && r.ok(); ++k) {
                                auto value = r.number();
                                if (f >= folderUnpack.size() || !r.ok() || value > UINT64_MAX - sum ||
                                    sum + value > folderUnpack[f]) return false;
                                sizes.push_back(value);
                                sum += value;
                            }
                            if (streamsPerFolder[f]) {
                                if (f >= folderUnpack.size() || folderUnpack[f] < sum) return false;
                                sizes.push_back(folderUnpack[f] - sum);
                            }
                        }
                    } else if (sub == 0x0A) {
                        uint64_t n = 0;
                        for (size_t f = 0; f < streamsPerFolder.size(); ++f)
                            if (!(streamsPerFolder[f] == 1 && f < folderCrc.size() && folderCrc[f])) n += streamsPerFolder[f];
                        std::vector<bool> unused;
                        if (!digests(n, unused)) return false;
                    } else
                        return false;
                }
            } else
                return false;
        }
        return false;
    };
    if (p >= h.size()) return false;
    uint8_t id = r.byte();
    if (id == 0x04) {
        if (!skipStreams() || !r.ok()) return false;
        if (p >= h.size()) return false;
        id = r.byte();
    }
    if (id != 0x05) return false;
    uint64_t count = r.number();
    if (!r.ok() || count > limits.items || count > MaxItems) return false;
    bool filesEnded = false;
    while (r.ok() && p < h.size()) {
        uint8_t property = r.byte();
        if (property == 0x00) { filesEnded = true; break; }
        uint64_t length = r.number();
        if (!r.ok() || p > h.size() || length > h.size() - p) return false;
        size_t next = p + (size_t)length;
        if (property == 0x0E || property == 0x0F) { // bit masks: files without a stream; of those, the empty files (the rest are folders)
            uint64_t bits = property == 0x0E ? count : (uint64_t)std::count(emptyStream.begin(), emptyStream.end(), true);
            if (length != (bits + 7) / 8 || !budget.step(bits)) return false;
            auto& mask = property == 0x0E ? emptyStream : emptyFile;
            mask.clear();
            for (size_t b = 0; b < (size_t)length * 8 && mask.size() < count; ++b) mask.push_back((h[p + b / 8] & (0x80 >> (b % 8))) != 0);
        }
        if (property == 0x11) { // names, UTF-16
            if (p >= next || r.byte() != 0 || (next - p) % 2) return false;
            std::wstring name;
            for (; p + 1 < next; p += 2) {
                if (!budget.name(2)) return false;
                wchar_t c = (wchar_t)(h[p] | (h[p + 1] << 8));
                if (c == 0) {
                    if (names.size() >= count) return false;
                    names.push_back(std::move(name));
                    name.clear();
                } else
                    name += c == L'\\' ? L'/' : c;
            }
            if (!name.empty() || names.size() != count) return false;
        }
        if (!r.skip(next - p)) return false;
    }
    if (!filesEnded || !r.ok() || names.size() != count || p >= h.size() || r.byte() != 0 || !r.ok()) return false;
    std::vector<Item> result;
    if (!budget.allocate(count * sizeof(Item))) return false;
    result.reserve((size_t)count);
    size_t stream = 0, empty = 0;
    for (size_t i = 0; i < names.size(); ++i) {
        if (!budget.step()) return false;
        Item item;
        item.name = std::move(names[i]);
        if (i < emptyStream.size() && emptyStream[i]) {
            item.directory = !(empty < emptyFile.size() && emptyFile[empty]);
            ++empty;
        } else if (stream < sizes.size())
            item.size = sizes[stream++];
        result.push_back(std::move(item));
    }
    if (!r.ok() || !budget.step()) return false;
    items = std::move(result);
    return !items.empty();
}
// ---- Text of packed documents ---------------------------------------------------------------------------------------------
inline std::wstring decodeEntities(const std::wstring& s) {
    std::wstring out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != L'&') {
            out += s[i];
            continue;
        }
        auto semi = s.find(L';', i);
        if (semi == std::wstring::npos || semi - i > 10) {
            out += s[i];
            continue;
        }
        auto name = s.substr(i + 1, semi - i - 1);
        if (name == L"amp") out += L'&';
        else if (name == L"lt") out += L'<';
        else if (name == L"gt") out += L'>';
        else if (name == L"quot") out += L'"';
        else if (name == L"apos") out += L'\'';
        else if (!name.empty() && name[0] == L'#') {
            unsigned long code = name.size() > 1 && (name[1] == L'x' || name[1] == L'X') ? wcstoul(name.c_str() + 2, nullptr, 16) : wcstoul(name.c_str() + 1, nullptr, 10);
            if (code >= 0x10000 && code <= 0x10FFFF) {
                code -= 0x10000;
                out += (wchar_t)(0xD800 + (code >> 10));
                out += (wchar_t)(0xDC00 + (code & 0x3FF));
            } else if (code)
                out += (wchar_t)code;
        } else {
            out += s.substr(i, semi - i + 1);
        }
        i = semi;
    }
    return out;
}
inline std::wstring utf8(const std::vector<uint8_t>& bytes) {
    if (bytes.empty()) return L"";
    size_t skip = bytes.size() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF ? 3 : 0;
    int n = MultiByteToWideChar(CP_UTF8, 0, (const char*)bytes.data() + skip, (int)(bytes.size() - skip), nullptr, 0);
    std::wstring out((size_t)std::max(n, 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, (const char*)bytes.data() + skip, (int)(bytes.size() - skip), out.data(), n);
    return out;
}
// The text of an XML document: tags dropped, `breakTags` (like "</w:p>") end a line, `tabTags` give a tab. Good for Word, OpenDocument and
// slide XML alike.
inline std::wstring xmlText(const std::wstring& xml, const std::vector<std::wstring>& breakTags, const std::vector<std::wstring>& tabTags = {}) {
    std::wstring out;
    size_t i = 0;
    while (i < xml.size()) {
        if (xml[i] != L'<') {
            auto next = xml.find(L'<', i);
            if (next == std::wstring::npos) next = xml.size();
            out += decodeEntities(xml.substr(i, next - i));
            i = next;
            continue;
        }
        auto close = xml.find(L'>', i);
        if (close == std::wstring::npos) break;
        auto tag = xml.substr(i + 1, close - i - 1);
        auto nameEnd = tag.find_first_of(L" \t\r\n/", !tag.empty() && tag[0] == L'/' ? 1 : 0);
        auto name = tag.substr(0, nameEnd);
        // a closing tag's name starts with `/`: `</w:p>` is named "/w:p", `<w:br/>` is named "w:br"
        for (auto& b : breakTags)
            if (name == b) {
                if (out.empty() || out.back() != L'\n') out += L'\n';
                break;
            }
        for (auto& t : tabTags)
            if (name == t) out += L'\t';
        i = close + 1;
    }
    return out;
}
// A packed document read through its ZIP entries: finds `path` (case-insensitive) in the list and returns its text content.
inline bool entryBytes(const Source& src, const std::vector<Item>& items, const std::wstring& path, size_t limit, std::vector<uint8_t>& out) {
    for (auto& item : items) {
        if (item.name.size() == path.size() && _wcsicmp(item.name.c_str(), path.c_str()) == 0) return readZipEntry(src, item, limit, out);
    }
    return false;
}
inline std::wstring docxText(const Source& src, const std::vector<Item>& items, size_t limit = 400000) {
    std::vector<uint8_t> xml;
    if (!entryBytes(src, items, L"word/document.xml", limit, xml)) return L"";
    return xmlText(utf8(xml), {L"/w:p", L"w:br"}, {L"w:tab"});
}
inline std::wstring odfText(const Source& src, const std::vector<Item>& items, size_t limit = 400000) {
    std::vector<uint8_t> xml;
    if (!entryBytes(src, items, L"content.xml", limit, xml)) return L"";
    return xmlText(utf8(xml), {L"/text:p", L"/text:h", L"/table:table-row", L"text:line-break"}, {L"text:tab", L"/table:table-cell"});
}
inline std::wstring pptxText(const Source& src, const std::vector<Item>& items, bool russian, size_t limit = 200000) {
    std::vector<std::pair<int, const Item*>> slides;
    for (auto& item : items) {
        auto n = item.name;
        if (n.rfind(L"ppt/slides/slide", 0) == 0 && n.size() > 20 && n.substr(n.size() - 4) == L".xml") slides.push_back({_wtoi(n.c_str() + 16), &item});
    }
    std::sort(slides.begin(), slides.end(), [](auto& a, auto& b) { return a.first < b.first; });
    std::wstring out;
    for (auto& s : slides) {
        std::vector<uint8_t> xml;
        if (!readZipEntry(src, *s.second, limit, xml)) continue;
        out += std::wstring(russian ? L"— Слайд " : tr::translate(L"— Slide ")) + std::to_wstring(s.first) + L" —\n";
        out += xmlText(utf8(xml), {L"/a:p"});
        if (out.empty() || out.back() != L'\n') out += L'\n';
        out += L'\n';
        if (out.size() > 300000) break;
    }
    return out;
}
// Spreadsheet: the first sheet as aligned columns (shared strings resolved), at most `rows` x `columns`.
inline std::wstring xlsxText(const Source& src, const std::vector<Item>& items, int rows = 200, int columns = 16) {
    std::vector<uint8_t> strings, sheet;
    std::vector<std::wstring> shared;
    if (entryBytes(src, items, L"xl/sharedStrings.xml", 1 << 20, strings)) {
        auto xml = utf8(strings);
        for (size_t i = 0; (i = xml.find(L"<si", i)) != std::wstring::npos;) {
            if (i + 3 < xml.size() && xml[i + 3] != L'>' && xml[i + 3] != L' ' && xml[i + 3] != L'/') {
                i += 3;
                continue;
            }
            auto end = xml.find(L"</si>", i);
            if (end == std::wstring::npos) break;
            std::wstring text, part = xml.substr(i, end - i);
            for (size_t t = 0; (t = part.find(L"<t", t)) != std::wstring::npos;) {
                auto open = part.find(L'>', t);
                if (open == std::wstring::npos) break;
                if (part[open - 1] == L'/') {
                    t = open;
                    continue;
                }
                auto close = part.find(L"</t>", open);
                if (close == std::wstring::npos) break;
                text += decodeEntities(part.substr(open + 1, close - open - 1));
                t = close;
            }
            shared.push_back(text);
            i = end + 5;
        }
    }
    const Item* first = nullptr;
    for (auto& item : items)
        if (item.name.rfind(L"xl/worksheets/sheet", 0) == 0 && (!first || item.name < first->name)) first = &item;
    if (!first || !readZipEntry(src, *first, 4 << 20, sheet)) return L"";
    auto xml = utf8(sheet);
    std::vector<std::vector<std::wstring>> grid;
    for (size_t r = 0; (r = xml.find(L"<row", r)) != std::wstring::npos && (int)grid.size() < rows;) {
        auto rowEnd = xml.find(L"</row>", r);
        if (rowEnd == std::wstring::npos) break;
        std::vector<std::wstring> cells;
        for (size_t c = r; (c = xml.find(L"<c ", c)) != std::wstring::npos && c < rowEnd;) {
            auto tagEnd = xml.find(L'>', c);
            if (tagEnd == std::wstring::npos) break;
            auto tag = xml.substr(c, tagEnd - c);
            int col = 0;
            auto ref = tag.find(L" r=\"");
            if (ref != std::wstring::npos)
                for (size_t k = ref + 4; k < tag.size() && iswalpha(tag[k]); ++k) col = col * 26 + (towupper(tag[k]) - L'A' + 1);
            bool sharedString = tag.find(L" t=\"s\"") != std::wstring::npos, inline_ = tag.find(L" t=\"inlineStr\"") != std::wstring::npos;
            std::wstring value;
            if (tag.back() != L'/') {
                auto cellEnd = xml.find(L"</c>", tagEnd);
                if (cellEnd == std::wstring::npos) break;
                auto body = xml.substr(tagEnd + 1, cellEnd - tagEnd - 1);
                auto vs = body.find(L"<v>");
                if (vs != std::wstring::npos) {
                    auto ve = body.find(L"</v>", vs);
                    value = decodeEntities(body.substr(vs + 3, ve == std::wstring::npos ? std::wstring::npos : ve - vs - 3));
                    if (sharedString) {
                        size_t index = (size_t)_wtoi(value.c_str());
                        value = index < shared.size() ? shared[index] : L"";
                    }
                } else if (inline_) {
                    auto ts = body.find(L"<t");
                    if (ts != std::wstring::npos) {
                        auto os = body.find(L'>', ts), te = body.find(L"</t>", os);
                        if (os != std::wstring::npos && te != std::wstring::npos) value = decodeEntities(body.substr(os + 1, te - os - 1));
                    }
                }
                c = cellEnd;
            } else
                c = tagEnd;
            if (col > 0 && col <= columns) {
                if ((int)cells.size() < col) cells.resize((size_t)col);
                cells[(size_t)col - 1] = value;
            }
        }
        grid.push_back(std::move(cells));
        r = rowEnd + 6;
    }
    std::vector<size_t> width((size_t)columns, 0);
    for (auto& row : grid)
        for (size_t i = 0; i < row.size(); ++i) width[i] = std::min<size_t>(28, std::max(width[i], row[i].size()));
    std::wstring out;
    for (auto& row : grid) {
        std::wstring line;
        for (size_t i = 0; i < row.size(); ++i) {
            auto cell = row[i].substr(0, 28);
            for (auto& ch : cell)
                if (ch == L'\n' || ch == L'\r' || ch == L'\t') ch = L' ';
            line += cell + std::wstring(width[i] > cell.size() ? width[i] - cell.size() : 0, L' ') + L"  ";
        }
        while (!line.empty() && line.back() == L' ') line.pop_back();
        out += line + L"\n";
    }
    return out;
}
} // namespace archive
