// Shellarchy: replaces qpdf's Pl_DCT.cc (needs libjpeg). Page operations never decode image data; asking for DCT work is an error.
#include <qpdf/Pl_DCT.hh>
#include <stdexcept>
class Pl_DCT::Members {};
Pl_DCT::Pl_DCT(char const* identifier, Pipeline* next) : Pipeline(identifier, next) {}
Pl_DCT::Pl_DCT(char const* identifier, Pipeline* next, JDIMENSION, JDIMENSION, int, J_COLOR_SPACE, CompressConfig*) : Pipeline(identifier, next) {}
void Pl_DCT::setMemoryLimit(long) {}
void Pl_DCT::setScanLimit(int) {}
void Pl_DCT::setThrowOnCorruptData(bool) {}
Pl_DCT::~Pl_DCT() = default;
void Pl_DCT::write(unsigned char const*, size_t) { throw std::runtime_error("JPEG streams are not processed in this build"); }
void Pl_DCT::finish() {}
void Pl_DCT::compress(void*) {}
void Pl_DCT::decompress(void*) {}
std::unique_ptr<Pl_DCT::CompressConfig> Pl_DCT::make_compress_config(std::function<void(jpeg_compress_struct*)>) { return nullptr; }
