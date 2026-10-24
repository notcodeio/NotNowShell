# Third-party code in Shellarchy

## Local source manifest — 24.10.2026, batch 2

The SHA256 values below identify the **vendored trees**, not an upstream tarball, binary, or claim that the tree is pristine. Source/version/license are recorded from the existing inventory and local notices; upstream version identity has not been reconstructed from an original download receipt.

| Component | Version recorded locally | Source | License identifier in local material | Files | Local tree SHA256 |
|---|---|---|---|---:|---|
| libwebp | 1.6.0, commit 4fa21912338357f89e4fd51cf2368325b59e9bd9 | [WebM](https://chromium.googlesource.com/webm/libwebp/) | BSD-3-Clause, PATENTS | 161 | `e8d458b13bd81400917d2b96653d9bf72c9c84dbca78aa3e448501adf1ed0589` |
| qpdf | 12.4.2, selected source + local stubs/config | [qpdf](https://github.com/qpdf/qpdf/tree/v12.4.2) | Apache-2.0 / Artistic-2.0 (local LICENSE.txt) | 235 | `53d414370acd429224cd79c070ea09c103fa15e79a1abdb103da446e14f2e384` |
| zlib | 1.3.2 | [zlib](https://github.com/madler/zlib/tree/v1.3.2) | Zlib | 27 | `d29a906ad18cf40efb4556b9231cdd69e0f20a10b188ba060b27600791ddd212` |
| zxing-cpp | 3.1.1, commit 2c3dcfeffa7878950a58c1703c86774a428b0c91 | [zxing-cpp](https://github.com/zxing-cpp/zxing-cpp/tree/2c3dcfeffa7878950a58c1703c86774a428b0c91) | Apache-2.0 | 122, excluding libzueci | `45345ea6d166c367fd7e2a1e627f68409b1de01099b57c018aff991eac1edc93` |
| libzueci | 1.0.1 in zueci.h | same zxing snapshot, core/src/libzueci | BSD-3-Clause SPDX; embedded Hoehrmann permission notice | 10 | `c26e844c6acb6f55d242a215672dfc549f73d54ca76747c101517342eb801019` |

Digest algorithm: relative paths use `/`; for each file form UTF-8 without BOM `relative-path + NUL + lowercase SHA256(file bytes) + LF`; sort these strings with .NET StringComparer.Ordinal; concatenate and SHA256. Include all files below the component root; exclude `src/libzueci/` from zxing because it has its own row. This includes local qpdf stubs and generated configuration. A changed digest needs investigation and a manifest update, not an automatic declaration of a new upstream version.

`package-steam.ps1` now preflights and copies `docs/licenses/libzueci-NOTICE.txt` to `licenses/` alongside existing notices. The notice retains the local copyright/SPDX identification, standard BSD-3 text and the embedded UTF-8 decoder permission notice. Package fixtures prove a missing notice fails before replacing package output. Original third_party sources were not changed.

The compiler/toolchain and Windows platform libraries are build/system dependencies, not vendored binary payloads in this package. `tools/*.reference.cs` is treated separately in [REFERENCE-CS-PROVENANCE.md](REFERENCE-CS-PROVENANCE.md); this inventory is not a legal clearance or project LICENSE decision.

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
