# Third-party code in NotNow Shell

Updated 3.11.2026. The shipped programs contain **no vendored third-party libraries**: the file-actions tool and its libraries (libwebp, qpdf, zlib, zxing-cpp, libzueci) were removed from the product on this date (owner decision; they stay in git history).

What the code still relies on:

- Windows platform APIs and system libraries (Win32, Direct2D/DirectWrite, DWM, Media Foundation). These are not redistributed.
- The build toolchain (Zig 0.15.2 `zig c++`, downloaded by `setup-toolchain.ps1`, SHA-256 checked). It is a build dependency, not part of the package.
- `tools/*.reference.cs` (C# files that follow ManagedShell by Cairo Shell, Apache-2.0). They are reading notes, not compiled and not shipped; their origin is described in [REFERENCE-CS-PROVENANCE.md](REFERENCE-CS-PROVENANCE.md). The project LICENSE decision is still open.
- Archive and PDF previews in Quick preview (`archive_read.hpp`, `lzma_decode.hpp`, `pdf_render.hpp`) are our own code written on top of Windows APIs.

Rule: every piece of code that is not ours, where it is used and its license is added to this file in the same commit that brings it in. GPL code is never added; LGPL only as a separate DLL.
