# NotNow Shell — notes for Claude

Lightweight Windows shell (C++17, Win32) with an Omarchy-style tiling manager, aimed at a Steam release. Language with the user: Russian.
Module internals and past findings are NOT here: `docs/ARCHITECTURE.md` (how each module works, decisions, findings), `docs/INVESTIGATIONS.md` (unstable tests, crash dumps, perf measurements), `docs/UI-SYSTEM.md` (UI kit, motion, press rule), `AGENTS.md` (rules for all agents, real-desktop testing in section 3). Read the relevant file before touching a module.

## Owner decisions
- Rename AetherUI -> Shellarchy (22.10.2026) and Shellarchy -> NotNow Shell (31.10.2026, owner took the pseudonym NotNow; family: NotNow Player, Terminal, Chat; exe names `NotNow*.exe`, ini `notnow.ini`, data folders `NotNow`): work directly on `main` in `C:/dev/NotNowShell` (the main folder since 2.11.2026; the old `C:/dev/AetherUI` copy is retired). Build/test in a temporary source copy under `%TEMP%`; no new `build-*` folders in the repo, no changes to the owner's `build/` INI. Contract (both hops): `docs/BRAND-MIGRATION.md`; the core migrates Shellarchy -> NotNow, `shell.ps1` also knows AetherUI. The old logon runtime stays until a deliberate `shell.ps1` Enable; a normal core start must not change the Shell policy. Entries in docs dated before 22.10.2026 are inherited history; old measurements do not certify the new build.
- Onboarding: `NotNowOnboarding.exe` is a reference guide window built from source (`docs/ARCHITECTURE.md`, "Guide window"); old Aether-onboarding progress is still read. No video for now; future clips are recorded on a test stand, never the owner's screen.
- Release = overlay next to Explorer (`NotNow.exe --user-config`); hot swap / logon shell is experimental and later. Explorer stays the default file manager; without Explorer as shell, NotNow Files is always used.
- Owner allows the agent to test on the real desktop, also elevated, without asking (20.10.2026). Conditions: `AGENTS.md` section 3.
- Win+Shift+S / PrintScreen belong to Windows by default (3.11.2026, owner): `[snip] hotkeys=1` (Keys page) hands them to `NotNowSnip.exe`. Clipboard history is on by default and takes Win+V, memory-only (`[clipboard] enabled=1 persist=0`; owner 5.11.2026, was off since 3.11). Mod+R opens the launcher; the system-load tray meters are off by default and a click opens the Task Manager.
- Removed for Steam v1 (3.11.2026, owner): own desktop (`NotNowDesktop.exe`), the file-actions tool (`NotNowActions.exe` with PDF/ZIP/7z/OCR/QR/video, libwebp/qpdf/zlib/zxing), `NotNowRun.exe`, `NotNowSystem.exe`. Git history keeps them.
- Licence (owner, 6.11.2026): commercial, all rights reserved (`LICENSE.txt`, About shows `© 2026 NotNow`); third-party notices in `docs/THIRD-PARTY.md` + `docs/licenses/` ship in `licenses/`. Windows 10: one notice per user, then runs (`src/windows_version.hpp`).
- Open: owner's visual acceptance and physical mixed-DPI/multi-monitor checks; code signing; installed logon Shell policy unchanged; pre-Steam review leftovers in `docs/REVIEW-2026-11-06-STEAM.md`. 22.10.2026 additions (blocked chords, Run, system load module, screenshots) are published to `build/` (29.10.2026, HEAD d2c5e0c); full suite green except known flakes ui-freeze `glide` and integration ribbon restore; game-idle after the wake-up pass of 7.11.2026: ~2.4 ms/s without a game, ~1.5-2 with one (limit 3), live ~9-11 ms/s with the owner's ini (tray meter repaint cut 7.11.2026, `docs/INVESTIGATIONS.md`); clipboard suite needs `-ElevateClipboardTests`.

## Build and test
- `./build.ps1 -Tests` (Zig 0.15.2 `zig c++` from `tools/compiler`, x86_64-windows-gnu); add `-ElevateClipboardTests` for the clipboard suite (UAC click by the user). Must pass before commit: unit, tiling, integration (count varies with installed Store apps), hot swap, optimizer, shell, plus the per-feature suites. Report only FAIL lines and the final "checks passed" lines.
- Test budget (owner, 23.10.2026: request limits): during work run only the suites the change touches; ONE full `build.ps1 -Tests` before the final commit, plus the live check for visible changes. Do not re-run a green suite, do not repeat runs to prove a flake (ui-freeze `glide`/`launch` fail on old baselines too: name it and move on), do not ask for UAC (`-ElevateClipboardTests`) unless the change is in the clipboard code. Unsure whether a suite is needed: ask the owner instead of running it.
- `-OutputDirectory <dir>` builds elsewhere; `-DebugInfo` adds PDBs (see `docs/INVESTIGATIONS.md`, crash dumps). Format with the repo `.clang-format` (no include sorting).
- A running shell locks `build\NotNow.exe`; build in the temp copy instead of killing it. Check `tasklist` before starting or `--quit`-ing: the owner's instance may run, and a second copy with another `--config` shares standalone helpers.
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

## Finishing a task (definition of done)
A task is closed only when all of these hold:
1. `./build.ps1 -Tests` passes.
2. Changes are committed with a clear message.
3. For visible UI changes: the user has checked the result on screen (ask for a screenshot) or explicitly skipped it.
4. New findings are added to the matching `docs/` file (not here); the "Open" line above is updated if it changed.
Then end the reply with exactly this line, so the user knows to start a fresh session:
`✅ ЗАДАЧА ЗАКРЫТА — можно начинать новый сеанс (/clear). Следующая задача: <one line>`
If something blocks closing (failing test, waiting for a screenshot), say what is missing instead of that line.
