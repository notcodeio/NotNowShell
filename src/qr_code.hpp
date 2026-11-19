#pragma once
// A QR code encoder (ISO/IEC 18004): byte mode, error correction level M, versions 1..10 (up to 213 bytes: a web address of the phone
// link). Pure logic, no Windows calls. tests/qr_tests.cpp checks the modules against a reference encoder for every mask.
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace qr {
struct Code {
    int size = 0;
    std::vector<uint8_t> dark; // size * size, row by row; 1 = dark
    std::vector<uint8_t> codewords; // data and error correction as placed (for the tests)
    bool at(int x, int y) const { return x >= 0 && y >= 0 && x < size && y < size && dark[(size_t)y * size + x]; }
};
namespace detail {
// Per version 1..10 at level M: data codewords, error codewords per block, blocks of group 1 and their data size, blocks of group 2 and theirs.
struct Spec { int data, ecc, blocks1, size1, blocks2, size2; };
inline const Spec& spec(int version) {
    static const Spec table[10] = {{16, 10, 1, 16, 0, 0}, {28, 16, 1, 28, 0, 0}, {44, 26, 1, 44, 0, 0}, {64, 18, 2, 32, 0, 0}, {86, 24, 2, 43, 0, 0},
                                   {108, 16, 4, 27, 0, 0}, {124, 18, 4, 31, 0, 0}, {154, 22, 2, 38, 2, 39}, {182, 22, 3, 36, 2, 37}, {216, 26, 4, 43, 1, 44}};
    return table[version - 1];
}
inline std::vector<int> alignment(int version) {
    static const std::vector<int> table[10] = {{}, {6, 18}, {6, 22}, {6, 26}, {6, 30}, {6, 34}, {6, 22, 38}, {6, 24, 42}, {6, 26, 46}, {6, 28, 50}};
    return table[version - 1];
}
// Arithmetic in GF(256) with the polynomial x^8 + x^4 + x^3 + x^2 + 1.
inline uint8_t multiply(uint8_t a, uint8_t b) {
    int r = 0;
    for (int i = 7; i >= 0; --i) {
        r = (r << 1) ^ ((r >> 7) * 0x11D);
        r ^= ((b >> i) & 1) * a;
    }
    return (uint8_t)r;
}
inline std::vector<uint8_t> remainder(const std::vector<uint8_t>& data, int degree) {
    std::vector<uint8_t> generator((size_t)degree, 0);
    generator.back() = 1;
    uint8_t root = 1;
    for (int i = 0; i < degree; ++i) {
        for (size_t j = 0; j < generator.size(); ++j) {
            generator[j] = multiply(generator[j], root);
            if (j + 1 < generator.size()) generator[j] ^= generator[j + 1];
        }
        root = multiply(root, 2);
    }
    std::vector<uint8_t> result((size_t)degree, 0);
    for (uint8_t b : data) {
        uint8_t factor = b ^ result[0];
        result.erase(result.begin());
        result.push_back(0);
        for (size_t i = 0; i < result.size(); ++i) result[i] ^= multiply(generator[i], factor);
    }
    return result;
}
struct Matrix {
    int size;
    std::vector<uint8_t> dark, function;
    explicit Matrix(int s) : size(s), dark((size_t)s * s, 0), function((size_t)s * s, 0) {}
    void set(int x, int y, bool value, bool isFunction = true) {
        if (x < 0 || y < 0 || x >= size || y >= size) return;
        dark[(size_t)y * size + x] = value;
        if (isFunction) function[(size_t)y * size + x] = 1;
    }
    bool get(int x, int y) const { return dark[(size_t)y * size + x]; }
    bool isFunction(int x, int y) const { return function[(size_t)y * size + x]; }
};
inline void drawFinder(Matrix& m, int cx, int cy) {
    for (int dy = -4; dy <= 4; ++dy)
        for (int dx = -4; dx <= 4; ++dx) {
            int distance = std::max(std::abs(dx), std::abs(dy)); // a ring of the pattern
            m.set(cx + dx, cy + dy, distance != 2 && distance != 4);
        }
}
inline void drawAlignment(Matrix& m, int cx, int cy) {
    for (int dy = -2; dy <= 2; ++dy)
        for (int dx = -2; dx <= 2; ++dx) m.set(cx + dx, cy + dy, std::max(std::abs(dx), std::abs(dy)) != 1);
}
inline void drawFormat(Matrix& m, int mask) {
    int data = (0 << 3) | mask; // level M is 00
    int rem = data;
    for (int i = 0; i < 10; ++i) rem = (rem << 1) ^ ((rem >> 9) * 0x537);
    int bits = ((data << 10) | rem) ^ 0x5412;
    auto bit = [&](int i) { return ((bits >> i) & 1) != 0; };
    for (int i = 0; i <= 5; ++i) m.set(8, i, bit(i));
    m.set(8, 7, bit(6));
    m.set(8, 8, bit(7));
    m.set(7, 8, bit(8));
    for (int i = 9; i < 15; ++i) m.set(14 - i, 8, bit(i));
    for (int i = 0; i < 8; ++i) m.set(m.size - 1 - i, 8, bit(i));
    for (int i = 8; i < 15; ++i) m.set(8, m.size - 15 + i, bit(i));
    m.set(8, m.size - 8, true); // the always dark module
}
inline void drawVersion(Matrix& m, int version) {
    if (version < 7) return;
    int rem = version;
    for (int i = 0; i < 12; ++i) rem = (rem << 1) ^ ((rem >> 11) * 0x1F25);
    int bits = (version << 12) | rem;
    for (int i = 0; i < 18; ++i) {
        bool value = ((bits >> i) & 1) != 0;
        int a = m.size - 11 + i % 3, b = i / 3;
        m.set(a, b, value);
        m.set(b, a, value);
    }
}
inline bool maskBit(int mask, int x, int y) {
    switch (mask) {
        case 0: return (x + y) % 2 == 0;
        case 1: return y % 2 == 0;
        case 2: return x % 3 == 0;
        case 3: return (x + y) % 3 == 0;
        case 4: return (x / 3 + y / 2) % 2 == 0;
        case 5: return x * y % 2 + x * y % 3 == 0;
        case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
        default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
    }
}
inline int penalty(const Matrix& m) {
    int n = m.size, total = 0;
    // N1: runs of five or more of one colour; N3: the finder-like pattern 1:1:3:1:1 with four light modules on a side
    auto line = [&](auto get) {
        int score = 0, run = 1;
        for (int i = 1; i < n; ++i) {
            if (get(i) == get(i - 1)) ++run;
            else {
                if (run >= 5) score += 3 + (run - 5);
                run = 1;
            }
        }
        if (run >= 5) score += 3 + (run - 5);
        for (int i = 0; i + 7 <= n; ++i) {
            if (get(i) && !get(i + 1) && get(i + 2) && get(i + 3) && get(i + 4) && !get(i + 5) && get(i + 6)) {
                bool before = i >= 4, after = i + 7 + 4 <= n;
                for (int k = 1; before && k <= 4; ++k) before = !get(i - k);
                for (int k = 0; after && k < 4; ++k) after = !get(i + 7 + k);
                if (before) score += 40;
                if (after) score += 40;
            }
        }
        return score;
    };
    for (int y = 0; y < n; ++y) total += line([&](int x) { return m.get(x, y); });
    for (int x = 0; x < n; ++x) total += line([&](int y) { return m.get(x, y); });
    // N2: 2x2 blocks of one colour
    for (int y = 0; y + 1 < n; ++y)
        for (int x = 0; x + 1 < n; ++x) {
            bool c = m.get(x, y);
            if (c == m.get(x + 1, y) && c == m.get(x, y + 1) && c == m.get(x + 1, y + 1)) total += 3;
        }
    // N4: the share of dark modules away from one half
    int dark = 0;
    for (uint8_t v : m.dark) dark += v;
    int total2 = n * n, k = (std::abs(dark * 20 - total2 * 10) + total2 - 1) / total2 - 1;
    return total + std::max(k, 0) * 10;
}
} // namespace detail

// Encodes `text` (bytes as they are, UTF-8 for a web address). `mask` -1 picks the best of the eight. False when the text is too long for version 10.
inline bool encode(const std::string& text, Code& out, int mask = -1) {
    using namespace detail;
    int version = 0;
    for (int v = 1; v <= 10; ++v) {
        int countBits = v <= 9 ? 8 : 16;
        if (4 + countBits + 8 * (int)text.size() <= spec(v).data * 8 && (v > 9 || text.size() < 256)) {
            version = v;
            break;
        }
    }
    if (!version) return false;
    const Spec& sp = spec(version);
    // the bit stream: mode (byte), length, the bytes, the terminator, padding up to the capacity
    std::vector<uint8_t> bits;
    auto put = [&](unsigned value, int count) {
        for (int i = count - 1; i >= 0; --i) bits.push_back((uint8_t)((value >> i) & 1));
    };
    put(4, 4);
    put((unsigned)text.size(), version <= 9 ? 8 : 16);
    for (unsigned char c : text) put(c, 8);
    size_t capacity = (size_t)sp.data * 8;
    put(0, (int)std::min<size_t>(4, capacity - bits.size()));
    while (bits.size() % 8) bits.push_back(0);
    std::vector<uint8_t> data;
    for (size_t i = 0; i < bits.size(); i += 8) {
        uint8_t b = 0;
        for (int k = 0; k < 8; ++k) b = (uint8_t)((b << 1) | bits[i + k]);
        data.push_back(b);
    }
    for (uint8_t pad = 0xEC; data.size() < (size_t)sp.data; pad ^= 0xEC ^ 0x11) data.push_back(pad);
    // blocks, their error correction, interleaved
    std::vector<std::vector<uint8_t>> blocks, ecc;
    size_t at = 0;
    for (int i = 0; i < sp.blocks1 + sp.blocks2; ++i) {
        size_t length = (size_t)(i < sp.blocks1 ? sp.size1 : sp.size2);
        blocks.emplace_back(data.begin() + at, data.begin() + at + length);
        ecc.push_back(remainder(blocks.back(), sp.ecc));
        at += length;
    }
    std::vector<uint8_t> codewords;
    size_t longest = (size_t)std::max(sp.size1, sp.size2);
    for (size_t i = 0; i < longest; ++i)
        for (auto& b : blocks)
            if (i < b.size()) codewords.push_back(b[i]);
    for (int i = 0; i < sp.ecc; ++i)
        for (auto& e : ecc) codewords.push_back(e[(size_t)i]);
    // the function patterns
    int size = 17 + 4 * version;
    Matrix m(size);
    for (int i = 0; i < size; ++i) {
        m.set(6, i, i % 2 == 0);
        m.set(i, 6, i % 2 == 0);
    }
    drawFinder(m, 3, 3);
    drawFinder(m, size - 4, 3);
    drawFinder(m, 3, size - 4);
    auto positions = alignment(version);
    for (size_t a = 0; a < positions.size(); ++a)
        for (size_t b = 0; b < positions.size(); ++b) {
            bool onFinder = (a == 0 && b == 0) || (a == 0 && b == positions.size() - 1) || (a == positions.size() - 1 && b == 0);
            if (!onFinder) drawAlignment(m, positions[a], positions[b]);
        }
    drawFormat(m, 0); // reserves the format area (drawn again with the chosen mask)
    drawVersion(m, version);
    // the data, in the zigzag of two-module columns from the bottom right, then (before masking) the remainder bits stay light
    size_t bitIndex = 0, total = codewords.size() * 8;
    for (int right = size - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        for (int vertical = 0; vertical < size; ++vertical)
            for (int j = 0; j < 2; ++j) {
                int x = right - j;
                bool upward = ((right + 1) & 2) == 0;
                int y = upward ? size - 1 - vertical : vertical;
                if (m.isFunction(x, y)) continue;
                bool value = bitIndex < total && ((codewords[bitIndex >> 3] >> (7 - (bitIndex & 7))) & 1);
                m.dark[(size_t)y * size + x] = value;
                ++bitIndex;
            }
    }
    // the mask: the given one, or the one with the lowest penalty
    auto applied = [&](int k) {
        Matrix copy = m;
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
                if (!copy.isFunction(x, y) && maskBit(k, x, y)) copy.dark[(size_t)y * size + x] ^= 1;
        drawFormat(copy, k);
        return copy;
    };
    int best = mask;
    if (best < 0) {
        int lowest = 1 << 30;
        for (int k = 0; k < 8; ++k) {
            int score = penalty(applied(k));
            if (score < lowest) lowest = score, best = k;
        }
    }
    Matrix final = applied(best);
    out.size = size;
    out.codewords = codewords;
    out.dark = std::move(final.dark);
    return true;
}
} // namespace qr
