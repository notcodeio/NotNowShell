// Shellarchy: qpdf's Pl_DCT.hh only needs these names. JPEG image streams are never decoded or encoded (page copying only), see Pl_DCT_stub.cc.
#pragma once
struct jpeg_compress_struct;
typedef unsigned int JDIMENSION;
typedef int J_COLOR_SPACE;
