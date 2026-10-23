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
