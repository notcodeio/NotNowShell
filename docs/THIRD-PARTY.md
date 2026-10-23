# Third-party code in Shellarchy

Every piece of code that is not ours, where it is used, and its license. A new library is added here in the same commit that brings it in.
GPL code is never added; LGPL only as a separate DLL (see the Actions plan).

| Library | Version | Where | Used in | License | Files |
|---|---|---|---|---|---|
| libwebp (Google, WebM project) | 1.6.0 (`4fa21912338357f89e4fd51cf2368325b59e9bd9`, https://chromium.googlesource.com/webm/libwebp) | `third_party/libwebp/` | WebP encoder, linked statically into `ShellarchyActions.exe` only | BSD-3-Clause + patent grant | `third_party/libwebp/COPYING`, `PATENTS`, `AUTHORS` |

## libwebp
- Copied from the upstream tag: `src/enc`, `src/dsp`, `src/utils`, `src/webp` (public headers), the headers of `src/dec` (the encoder includes them), `sharpyuv`. Nothing else (no decoder sources, examples, tests, build files). Not modified.
- Built by `build.ps1` with `zig build-lib` into `<out>\libwebp.a`; no DLL is shipped.
- The BSD-3 license requires the copyright notice and the license text in the documentation of a binary release: the Steam package must include `third_party/libwebp/COPYING` and `PATENTS` (for example in a "licenses" folder next to the exe) or show them in an "About / licenses" screen.
- Updating: replace the same folders from a newer tag, keep this table's version and commit current.

## qpdf and zlib (stage 2b)
| Library | Version | Where | Used in | License | Files |
|---|---|---|---|---|---|
| qpdf (Jonathan Berkenbilt) | 12.4.2 (https://github.com/qpdf/qpdf, tag v12.4.2) | `third_party/qpdf/` | PDF page operations (merge, extract, split), linked statically into `ShellarchyActions.exe` only | Apache-2.0 (also offered under Artistic-2.0) | `third_party/qpdf/LICENSE.txt`, `NOTICE.md` |
| zlib (Jean-loup Gailly, Mark Adler) | 1.3.2 (https://github.com/madler/zlib, tag v1.3.2) | `third_party/zlib/` | Deflate for qpdf | zlib license | `third_party/zlib/LICENSE` |

- qpdf: copied from the tag: `include/qpdf` (public headers) and `libqpdf` (library sources) without the command-line job code (`QPDFJob*`, `QPDFArgParser`, `qpdfjob-c`), the GnuTLS/OpenSSL crypto back ends (the built-in native crypto is used) and the CMake files. `libqpdf/qpdf/qpdf-config.h` is written by hand for this build (native crypto, 64-bit). `Pl_DCT.cc` (needs libjpeg) is replaced by `stub/Pl_DCT_stub.cc` and `stub/jpeglib.h`: JPEG image streams are never decoded or encoded, pages are only copied. Nothing else is modified.
- zlib: the `.c` and `.h` files of the library (no tests, examples or build files). Not modified.
- Built by `build.ps1` with `zig build-lib` into `libz.a` (C) and `libqpdf.a` (C++20, together with `src/actions_pdfops.cpp`); no DLL is shipped. Size cost: about 1.5 MB in `ShellarchyActions.exe`.
- The Apache-2.0 license requires the license text and the NOTICE with a binary release: the Steam package must include `third_party/qpdf/LICENSE.txt` and `NOTICE.md`, and `third_party/zlib/LICENSE` (next to the libwebp texts, or in an "About / licenses" screen).
- Updating: replace the same folders from a newer tag, keep this table and the commit current.

## zxing-cpp and libzueci (stage 4b)
| Library | Version | Where | Used in | License | Files |
|---|---|---|---|---|---|
| zxing-cpp (Nu-book Inc., Axel Waggershauser and contributors) | 3.1.1 (https://github.com/zxing-cpp/zxing-cpp, commit `2c3dcfeffa7878950a58c1703c86774a428b0c91`) | `third_party/zxing/` | QR code reading ("Read QR code"), linked statically into `ShellarchyActions.exe` only | Apache-2.0 | `third_party/zxing/LICENSE` |
| libzueci (gitlost, adapted from libzint; shipped inside zxing-cpp) | 1.0.1 | `third_party/zxing/src/libzueci/` | character-set conversion of QR text | BSD-3-Clause | notice in `zueci.h` / `zueci.c` |

- Copied from `core/src` of the commit above: the reader sources and headers only, QR code only (no writers, no other symbologies, no zint). `third_party/zxing/src/Version.h` is written by hand (CMake generates it upstream): readers on, QR on, 1D/Aztec/DataMatrix/MaxiCode/PDF417 off.
- zxing-cpp is C++20 and the rest of the code C++17, so `build.ps1` builds it apart (like qpdf) into `libzxing.a` together with `src/actions_qr.cpp`, the only file that sees its headers; `libzueci.a` is the C part. No DLL is shipped.
- The Apache-2.0 license requires the license text (and a NOTICE if there is one; upstream has none) with a binary release: the Steam package must include `third_party/zxing/LICENSE`, and the BSD-3 notice of libzueci (the headers carry it).
- Updating: replace the same files from a newer commit, keep this table and the commit current.
