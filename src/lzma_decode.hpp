#pragma once
// LZMA decoder (the algorithm of the public LZMA specification), written for the 7-Zip file lists of the archive reader: it unpacks a
// small stream (the compressed header of a 7z file) into memory, so the whole output doubles as the dictionary.
#include <cstdint>
#include <vector>
#include <chrono>
namespace lzma {
struct Limits {
    size_t outputBytes = 8u << 20, probabilityBytes = 8u << 20;
    uint64_t operations = 256u << 20;
    uint32_t timeoutMs = 1500;
};
// `props` = the 5 property bytes of the coder (lc/lp/pb and the dictionary size, which is not needed here), `in` = the packed stream,
// `outSize` = the unpacked size the container states. False on any corruption.
inline bool decode(const uint8_t* props, const uint8_t* in, size_t inSize, size_t outSize, std::vector<uint8_t>& out,
                   const Limits& limits = {}) {
    out.clear();
    if (!props || !in || inSize < 5 || props[0] >= 9 * 5 * 5 || outSize > limits.outputBytes ||
        !limits.operations || !limits.timeoutMs) return false;
    unsigned d = props[0], lc = d % 9, lp = (d / 9) % 5, pb = d / 45;
    if (((size_t)0x300 << (lc + lp)) > limits.probabilityBytes / sizeof(uint16_t)) return false;
    if (in[0] != 0) return false;
    out.assign(outSize, 0);
    size_t ip = 5;
    uint32_t range = 0xFFFFFFFFu, code = 0;
    for (int i = 1; i < 5; ++i) code = (code << 8) | in[i];
    bool bad = false;
    uint64_t operations = 0;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(limits.timeoutMs);
    auto normalize = [&] {
        if (range < (1u << 24)) {
            range <<= 8;
            code = (code << 8) | (ip < inSize ? in[ip] : (bad = true, 0u));
            ++ip;
        }
    };
    auto bit = [&](uint16_t& p) -> unsigned {
        if (++operations > limits.operations || (!(operations & 4095) && std::chrono::steady_clock::now() >= deadline)) {
            bad = true;
            return 0;
        }
        uint32_t bound = (range >> 11) * p;
        unsigned result;
        if (code < bound) {
            range = bound;
            p = (uint16_t)(p + ((2048 - p) >> 5));
            result = 0;
        } else {
            range -= bound;
            code -= bound;
            p = (uint16_t)(p - (p >> 5));
            result = 1;
        }
        normalize();
        return result;
    };
    auto direct = [&](unsigned count) -> uint32_t {
        uint32_t result = 0;
        while (count--) {
            if (++operations > limits.operations || (!(operations & 4095) && std::chrono::steady_clock::now() >= deadline)) {
                bad = true;
                return 0;
            }
            range >>= 1;
            code -= range;
            uint32_t t = 0u - (code >> 31);
            code += range & t;
            if (code == range) bad = true;
            normalize();
            result = (result << 1) + t + 1;
        }
        return result;
    };
    auto tree = [&](uint16_t* probs, unsigned bits) -> unsigned {
        unsigned m = 1;
        for (unsigned i = 0; i < bits; ++i) m = (m << 1) + bit(probs[m]);
        return m - (1u << bits);
    };
    auto reverseTree = [&](uint16_t* probs, unsigned bits) -> unsigned {
        unsigned m = 1, symbol = 0;
        for (unsigned i = 0; i < bits; ++i) {
            unsigned b = bit(probs[m]);
            m = (m << 1) + b;
            symbol |= b << i;
        }
        return symbol;
    };
    struct LenCoder {
        uint16_t choice = 1024, choice2 = 1024, low[16][8], mid[16][8], high[256];
        LenCoder() {
            for (auto& row : low) for (auto& p : row) p = 1024;
            for (auto& row : mid) for (auto& p : row) p = 1024;
            for (auto& p : high) p = 1024;
        }
    };
    auto length = [&](LenCoder& c, unsigned posState) -> unsigned {
        if (!bit(c.choice)) return tree(c.low[posState], 3);
        if (!bit(c.choice2)) return 8 + tree(c.mid[posState], 3);
        return 16 + tree(c.high, 8);
    };
    std::vector<uint16_t> literal((size_t)0x300 << (lc + lp), 1024);
    uint16_t isMatch[12 << 4], isRep[12], isRepG0[12], isRepG1[12], isRepG2[12], isRep0Long[12 << 4], posSlotProbs[4][64], posSpecial[128], align[16];
    for (auto& p : isMatch) p = 1024;
    for (auto& p : isRep0Long) p = 1024;
    for (int i = 0; i < 12; ++i) isRep[i] = isRepG0[i] = isRepG1[i] = isRepG2[i] = 1024;
    for (auto& row : posSlotProbs) for (auto& p : row) p = 1024;
    for (auto& p : posSpecial) p = 1024;
    for (auto& p : align) p = 1024;
    LenCoder lenCoder, repLenCoder;
    unsigned state = 0;
    uint32_t rep0 = 0, rep1 = 0, rep2 = 0, rep3 = 0;
    size_t pos = 0;
    while (pos < outSize && !bad) {
        unsigned posState = (unsigned)pos & ((1u << pb) - 1);
        if (!bit(isMatch[(state << 4) + posState])) {
            unsigned previous = pos ? out[pos - 1] : 0;
            uint16_t* probs = &literal[(size_t)0x300 * ((((unsigned)pos & ((1u << lp) - 1)) << lc) + (previous >> (8 - lc)))];
            unsigned symbol = 1;
            if (state >= 7) {
                if (rep0 >= pos) return false;
                unsigned matchByte = out[pos - rep0 - 1];
                do {
                    unsigned matchBit = (matchByte >> 7) & 1;
                    matchByte <<= 1;
                    unsigned b = bit(probs[((1 + matchBit) << 8) + symbol]);
                    symbol = (symbol << 1) | b;
                    if (matchBit != b) break;
                } while (symbol < 0x100);
            }
            while (symbol < 0x100) symbol = (symbol << 1) | bit(probs[symbol]);
            out[pos++] = (uint8_t)symbol;
            state = state < 4 ? 0 : state < 10 ? state - 3 : state - 6;
            continue;
        }
        unsigned len;
        if (bit(isRep[state])) {
            if (pos == 0) return false;
            if (!bit(isRepG0[state])) {
                if (!bit(isRep0Long[(state << 4) + posState])) { // a one-byte repeat
                    if (rep0 >= pos) return false;
                    state = state < 7 ? 9 : 11;
                    out[pos] = out[pos - rep0 - 1];
                    ++pos;
                    continue;
                }
            } else {
                uint32_t distance;
                if (!bit(isRepG1[state])) distance = rep1;
                else {
                    if (!bit(isRepG2[state])) distance = rep2;
                    else {
                        distance = rep3;
                        rep3 = rep2;
                    }
                    rep2 = rep1;
                }
                rep1 = rep0;
                rep0 = distance;
            }
            len = length(repLenCoder, posState);
            state = state < 7 ? 8 : 11;
        } else {
            rep3 = rep2;
            rep2 = rep1;
            rep1 = rep0;
            len = length(lenCoder, posState);
            state = state < 7 ? 7 : 10;
            unsigned slot = tree(posSlotProbs[len < 4 ? len : 3], 6);
            if (slot < 4) rep0 = slot;
            else {
                unsigned direct4 = (slot >> 1) - 1;
                uint32_t distance = (2u | (slot & 1)) << direct4;
                if (slot < 14) distance += reverseTree(&posSpecial[distance - slot], direct4);
                else {
                    distance += direct(direct4 - 4) << 4;
                    distance += reverseTree(align, 4);
                }
                rep0 = distance;
                if (rep0 == 0xFFFFFFFFu) break; // end marker
            }
        }
        len += 2;
        if (rep0 >= pos) return false;
        for (unsigned i = 0; i < len && pos < outSize; ++i, ++pos) out[pos] = out[pos - rep0 - 1];
    }
    return !bad && pos == outSize;
}
} // namespace lzma
