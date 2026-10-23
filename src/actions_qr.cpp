// The C++20 side of QR reading: the only file that includes zxing-cpp headers (see actions_qr.hpp).
#include "actions_qr.hpp"
#include "ReadBarcode.h"
namespace qrdecode {
std::vector<std::string> read(const uint8_t* bgra, int width, int height, int stride) {
    std::vector<std::string> out;
    try {
        ZXing::ImageView image(bgra, width, height, ZXing::ImageFormat::BGRA, stride);
        auto options = ZXing::ReaderOptions().setFormats(ZXing::BarcodeFormat::QRCode).setTryHarder(true).setTryRotate(true).setTryInvert(true).setTryDownscale(true).setMaxNumberOfSymbols(16);
        for (const auto& barcode : ZXing::ReadBarcodes(image, options))
            if (barcode.isValid()) out.push_back(barcode.text());
    } catch (...) {
    }
    return out;
}
} // namespace qrdecode
