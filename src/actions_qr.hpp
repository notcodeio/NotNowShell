#pragma once
// QR code reading of Shellarchy Actions on zxing-cpp (third_party/zxing, Apache-2.0, docs/THIRD-PARTY.md). zxing-cpp needs C++20 and the rest of
// the code is C++17, so it is compiled apart (src/actions_qr.cpp is the only file that sees its headers), like qpdf. Pure pixels in, texts out.
#include <cstdint>
#include <string>
#include <vector>
namespace qrdecode {
// Every readable QR code in a BGRA picture (rotated, mirrored and inverted ones too), as UTF-8 text, in the order zxing finds them.
std::vector<std::string> read(const uint8_t* bgra, int width, int height, int stride);
} // namespace qrdecode
