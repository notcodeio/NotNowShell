#pragma once
// Pure pixel math for turning an HICON into a premultiplied BGRA bitmap without
// COM/WIC: the icon is drawn once over black and once over white, which recovers
// per-pixel alpha for every icon kind (32-bit alpha, legacy mask, mixed).
#include <cstdint>
#include <cstddef>
namespace iconpixels {
// `onBlack` and `onWhite` hold `count` BGRA pixels; the result is written into `out` (premultiplied BGRA).
inline void resolve(const uint8_t* onBlack, const uint8_t* onWhite, uint8_t* out, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        const uint8_t* b = onBlack + i * 4;
        const uint8_t* w = onWhite + i * 4;
        // white - black = 255 * (1 - alpha) for every colour channel.
        int distance = 0;
        for (int c = 0; c < 3; ++c) distance = distance > (w[c] - b[c]) ? distance : (w[c] - b[c]);
        if (distance < 0) distance = 0;
        if (distance > 255) distance = 255;
        int alpha = 255 - distance;
        for (int c = 0; c < 3; ++c) out[i * 4 + c] = (uint8_t)(b[c] > alpha ? alpha : b[c]);
        out[i * 4 + 3] = (uint8_t)alpha;
    }
}
} // namespace iconpixels
