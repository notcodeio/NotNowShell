# Third-party notices — NotNow Shell

Updated 6.11.2026. NotNow Shell itself: © 2026 NotNow, all rights reserved (`LICENSE.txt`, owner decision 6.11.2026).

The shipped programs contain **no vendored third-party libraries** (the file-actions tool with libwebp, qpdf, zlib,
zxing-cpp and libzueci was removed on 3.11.2026; it stays in git history).

## Compiled into every program (runtime of the compiler)

The programs are built with Zig 0.15.2 (`zig c++`, target x86_64-windows-gnu), which links small runtime parts into each
`.exe`/`.dll`:

| Part | Licence | Notice |
|---|---|---|
| LLVM libc++, libc++abi, libunwind, compiler-rt | Apache-2.0 WITH LLVM-exception | `llvm-libcxx-LICENSE.txt` (the exception waives the notice for compiled code; shipped anyway) |
| mingw-w64 runtime (C startup, CRT glue) | Zope Public License 2.1 (parts public domain/BSD) | `mingw-w64-runtime-COPYING.txt` — required with binaries |

The licence texts are in `docs/licenses/` and ship in the `licenses` folder next to the programs.

## Colour themes

These themes reproduce the published colour palettes of the projects below (colour values only, no code or artwork).
The palettes are released under the MIT licence by their authors; credit and thanks:

| Theme | Author / project |
|---|---|
| Catppuccin Mocha | Catppuccin — github.com/catppuccin/catppuccin |
| Dracula | Zeno Rocha — draculatheme.com |
| Everforest | sainnhe — github.com/sainnhe/everforest |
| Gruvbox | Pavel Pertsev (morhetz) — github.com/morhetz/gruvbox |
| Nord | Arctic Ice Studio & Sven Greb — nordtheme.com |
| One Dark | Atom / GitHub — github.com/atom/atom (one-dark-syntax) |
| Rosé Pine | Rosé Pine — rosepinetheme.com |
| Solarized Dark | Ethan Schoonover — ethanschoonover.com/solarized |
| Tokyo Night | enkia — github.com/enkia/tokyo-night-vscode-theme |

The theme names are those projects' names, used to say where a palette comes from; they are not NotNow's products.

## Not shipped

- Windows platform APIs and system libraries (Win32, Direct2D/DirectWrite, DWM, Media Foundation): part of Windows.
- The toolchain itself (downloaded by `setup-toolchain.ps1`, SHA-256 checked): a build dependency only.
- `tools/*.reference.cs` (reading notes following ManagedShell by Cairo Shell, Apache-2.0): not compiled, not shipped;
  origin in [REFERENCE-CS-PROVENANCE.md](REFERENCE-CS-PROVENANCE.md).
- Archive and PDF previews (`archive_read.hpp`, `lzma_decode.hpp`, `pdf_render.hpp`) are our own code on Windows APIs.

Rule: every piece of code or content that is not ours, where it is used and its licence is added to this file in the
same commit that brings it in. GPL code is never added; LGPL only as a separate DLL.
