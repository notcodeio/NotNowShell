# NotNow Shell — notes for Claude

Lightweight Windows shell (C++17, Win32) with an Omarchy-style tiling manager, aimed at a Steam release. Language with the user: Russian.
Read the matching file before touching a module:
- how a module works, design decisions, "Guide window" -> `docs/ARCHITECTURE.md`
- UI kit, motion, press rule, reduced motion -> `docs/UI-SYSTEM.md`; one-page design system (tokens, colour roles, states, icons, copy, checklist) -> `docs/DESIGN-SYSTEM.md` (+ visual `docs/design-system.html`)
- pre-Steam audit and work plan -> `docs/AUDIT-STEAM-2026-11-10.md`, `docs/PLAN-WORK-2026-11.md`
- unstable tests, crash dumps, perf, status log and open items -> `docs/INVESTIGATIONS.md`
- rules for all agents, real-desktop testing (section 3) -> `AGENTS.md`

## Owner decisions
- Product: NotNow Shell (family: NotNow Player, Terminal, Chat; exe names `NotNow*.exe`, ini `notnow.ini`, data folders `NotNow`). Work directly on `main` in `C:/dev/NotNowShell`. Build and test directly in `build/` (owner, 7.11.2026: no scratch copies; a copy under `%TEMP%` only in an emergency, e.g. the running shell blocks the build). No new `build-*` folders in the repo; never overwrite the owner's `build/notnow.ini` (tests use a temp ini via `--config`). No old product names or migration from them live in the code: do not add any. A normal core start must not change the Shell policy (only a deliberate `shell.ps1` Enable does). Docs dated before 22.10.2026 are history; old measurements do not certify the new build.
- Onboarding: `NotNowOnboarding.exe` is a reference guide window built from source (`docs/ARCHITECTURE.md`, "Guide window"). No video for now; clips and repo/onboarding assets are recorded on a test stand, never the owner's screen (temporary screenshots for checking a change in chat are fine).
- Release = overlay next to Explorer (`NotNow.exe --user-config`); hot swap / logon shell is experimental and later. Explorer stays the default file manager.
- Owner allows the agent to test on the real desktop, also elevated, without asking (20.10.2026). Conditions: `AGENTS.md` section 3.
- Shortcuts (owner, 10.11.2026, evening): default `[keys] modifier=win` (recommended, low-level hook); `winctrlalt` = Win+Ctrl+Alt without a hook is the alternative. No "soft" shell mode: the Windows taskbar, Snap and tray are always replaced. Details: `docs/ARCHITECTURE.md`.
- Win+Shift+S / PrintScreen belong to Windows by default (3.11.2026, owner): `[snip] hotkeys=1` (Keys page) hands them to `NotNowSnip.exe`. Clipboard history is off by default (`[clipboard] enabled=0`, switched on in the Laboratory page; with it on it takes Win+V, memory-only `persist=0`). Mod+R opens the launcher; the system-load tray meters are off by default and a click opens the Task Manager.
- Removed for Steam v1 (3.11.2026, owner): own desktop (`NotNowDesktop.exe`), the file-actions tool (`NotNowActions.exe` with PDF/ZIP/7z/OCR/QR/video, libwebp/qpdf/zlib/zxing), `NotNowRun.exe`, `NotNowSystem.exe`. Removed for Steam v1 (10.11.2026, owner): NotNow Files and NotNow Terminal; Explorer is the only file manager, the terminal button opens Windows Terminal / PowerShell. Git history keeps them.
- Licence (owner, 6.11.2026): commercial, all rights reserved (`LICENSE.txt`, About shows `© 2026 NotNow`); third-party notices in `docs/THIRD-PARTY.md` + `docs/licenses/` ship in `licenses/`. Windows 10: one notice per user, then runs (`src/windows_version.hpp`).
- Open items and status log: `docs/INVESTIGATIONS.md` ("Status log"), pre-Steam leftovers `docs/REVIEW-2026-11-06-STEAM.md`.

## Build and test
- `./build.ps1 -Tests` (Zig 0.15.2 `zig c++` from `tools/compiler`, x86_64-windows-gnu); the clipboard suite is not run any more (owner, 7.11.2026: the clipboard is fine, no UAC). Report only FAIL lines and the final "checks passed" lines.
- Test budget (owner, 7.11.2026): test only when the change needs it, and only the suites it touches, plus a live check for visible changes. No routine full runs, no re-runs of green suites, no repeats to prove a flake (ui-freeze `glide`/`launch` fail on old baselines too: name it and move on), never `-ElevateClipboardTests` (no UAC, owner 7.11.2026). Unsure whether a suite is needed: ask the owner.
- `-OutputDirectory <dir>` builds elsewhere; `-DebugInfo` adds PDBs (see `docs/INVESTIGATIONS.md`, crash dumps). Format with the repo `.clang-format` (no include sorting).
- A running shell locks `build\NotNow.exe`: check `tasklist` first; if the owner's NotNow runs and blocks the build, close it yourself without asking (owner, 7.11.2026): first `NotNow.exe --quit`, then force-kill if it hangs; afterwards check that the taskbar and work area are back (`NotNow.exe --recover` if not) and start NotNow again from `build` when done. A second copy with another `--config` shares standalone helpers.
- Run test exes by hand with an ABSOLUTE path to `NotNow.exe`. A failed test can leave a core/watcher holding Ctrl+Alt+Shift+F11/F12: check `Get-CimInstance Win32_Process`.
- Parallel runs collide (named mutex `Local\NotNow.TestSuite` serialises only trees that have it; the tree is shared with other agents/sessions): check for other `*tests.exe` before judging a failure. A real game running makes GPU/CPU-threshold tests flaky: compare with HEAD in the same minute. Before judging tiling failures sample `SPI_GETWORKAREA` for a few seconds (Explorer can flip it).
- Tests must be DPI aware like the exe; fake stores keep the real machine state safe: `NOTNOW_FAKE_WORKAREA/TASKBAR/SNAP/FOREGROUND`, `NOTNOW_CRASH_DIR`, `NOTNOW_WALLPAPER_FADE_SPEED`. Integration tests write `[launcher] fileIndex=0`, `[clipboard] enabled=0`, `[notifications] systemToasts=0`, `[media] mode=off`, `[windows] motion=off`.
- Preview hotkeys: Ctrl+Alt+Space is the Claude app, Ctrl+Alt+L/J/K other tools; local `build/notnow.ini` uses `launcher=Ctrl+Alt+G` (see `<ini>.log` for `cannot register hotkey`). Emergency chord Ctrl+Alt+Shift+F12 may be taken: use F9 in fixtures. `./start-preview.ps1` runs next to Explorer, `./start-hot-swap.ps1` replaces it.

## Environment traps
- Bash tool is Git Bash: write paths with forward slashes (`C:/dev/NotNowShell/...`). Text with a literal `\` (C++ strings, Windows paths in source) is changed only with Edit/Write, never heredoc/`sed`/generated script; check the diff afterwards.
- PowerShell: no `2>&1` on `build.ps1` in Windows PowerShell 5 (stops at the first warning; redirect the whole process); no Cyrillic in a script without BOM; `[NullString]::Value` for null P/Invoke strings; call `SetProcessDPIAware()` before posting mouse coordinates; name temp scripts uniquely (sessions share `%TEMP%`).
- Never send synthetic keys (SendKeys/keybd_event, Esc) to the owner's desktop: they go to whatever has focus (changed Claude Desktop settings on 19.10.2026). Post messages to your own windows instead; close test instances with `WM_CLOSE`; use a temp ini copy. Fixture windows must not be `WS_EX_NOACTIVATE`.
- The screen is 3840x2160 at 150%; capture with a DPI-aware script.
- Clang here ignores `__declspec(uuid)`: pass IIDs explicitly. The bundled MinGW headers only forward-declare some audio interfaces (`audio.hpp` has its own).

## Code rules (not visible from the code)
- A window class registered in a header that several modules include must use the registering module's own `HMODULE` and be unregistered with its last window.
- Thread-pool work in the launcher goes through `submitPinned`. All work-area writes go through `workarea.hpp`; INI writes through `ConfigTransaction`/`writeConfigValue` (INI is UTF-16LE with BOM).
- Colours come from the theme (`ui::Style`, `render::color(style.x)`): no new `RGB(`/`ColorF(` literals. `dev/check-hardcoded-colors.ps1` (run by `build.ps1 -Tests`) fails when a file has more than `dev/hardcoded-colors.allow` says; exceptions are listed in `docs/AUDIT-CUSTOMIZATION.md`.
- Direct2D: layers on `HwndRenderTarget` need `D2D1_LAYER_OPTIONS_INITIALIZE_FOR_CLEARTYPE`; use `ui::FadeLayers` for any row stagger; long-lived `ID2D1Bitmap`/device objects must be released in the `EV_GAME` handler; do not keep geometries/stroke styles between paints; surfaces rebuild by `Device::epoch`.
- Never call synchronous cross-process window APIs from the UI thread (`DeferWindowPos`, sync `SetWindowPos` to another thread's window): use async variants. Never inject into games.
- Do not shorten the `keepWorkArea` pause (4 writes, ~11 s quiet).
- Strings: one-off UI texts use `tr::pick(en, ru)`; the positional table only grows for shared strings. Popups/windows follow `docs/UI-SYSTEM.md` (motion tokens, press rule, reduced motion).

## Finishing a task
1. Test what the change needs (see the test budget); for a visible UI change check it on screen yourself (AGENTS.md section 3) and show the owner a screenshot.
2. New findings go to the matching `docs/` file (not here); update the status log in `docs/INVESTIGATIONS.md` if open items changed.
3. When everything works, commit yourself with a clear message (owner, 7.11.2026). Do not push. If something does not work, say what, and do not commit.
4. Do not write "task closed" lines; just report what was done and what is left.
