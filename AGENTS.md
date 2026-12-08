# NotNow Shell — rules for agents

Lightweight Windows 11 shell (C++17, Win32, Direct2D) that runs next to Explorer: own taskbar/panel, tray, tiling, launcher, AI agents status. Commercial; first release in the Microsoft Store (MSIX). The owner is not a programmer: talk to them in Russian, plainly.

## Where to read
- How modules work, design decisions, "Guide window" -> `docs/ARCHITECTURE.md`
- UI kit, motion, press rule, reduced motion -> `docs/UI-SYSTEM.md`; tokens, colour roles, states, icons, copy -> `docs/DESIGN-SYSTEM.md`
- Current to-do before the Store release -> `docs/REVIEW-2026-11-13-STORE.md`; Store materials -> `docs/store/`
- Open items, unstable tests, crash dumps, perf, status log -> `docs/INVESTIGATIONS.md`
- Owner decisions with dates and reasons -> `docs/DECISIONS.md`; old plans and audits -> `docs/history/` (history, not current)
- Local data and paths -> `docs/LOCAL-DATA.md`; Steam (later) -> `docs/STEAM.md`

## Product rules
- Release = overlay next to Explorer (`NotNow.exe --user-config`); Explorer stays the file manager. Hot swap / logon shell is experimental.
- A normal core start must not change the Shell policy (only a deliberate `shell.ps1` Enable does).
- No old product names or migrations from them. Features removed for v1 (`docs/DECISIONS.md`) stay removed.
- Never name Claude as author or co-author: no `Co-Authored-By: Claude`, no "Generated with Claude Code" in commits, PRs or anything published.

## Build and test
- Repo: https://github.com/notcodeio/NotNowShell , branch `main`. Build and test in `build/` (`./build.ps1`, `./build.ps1 -Tests`; Zig `zig c++` from `tools/compiler`). No new `build-*` folders; never overwrite `build/notnow.ini` (tests use a temp ini via `--config`).
- While working: build + only the suites you touched. Once at the end of a task, before the commit: the full `./build.ps1 -Tests`. Report only FAIL lines and the final "checks passed" lines. Never `-ElevateClipboardTests`, no UAC. A failure in a part you did not touch: name it, do not re-run everything. ui-freeze `glide`/`launch` fail on old baselines too.
- A running shell locks `build/NotNow.exe`: check `tasklist`; close the owner's NotNow yourself (`NotNow.exe --quit`, force-kill if it hangs), check the taskbar and work area are back (`NotNow.exe --recover`), start it again from `build` when done.
- Run test exes with an ABSOLUTE path to `NotNow.exe`. A failed test can leave a core holding Ctrl+Alt+Shift+F11/F12: check `Get-CimInstance Win32_Process`. Parallel runs collide (mutex `Local\NotNow.TestSuite`): check for other `*tests.exe` before judging a failure. A running game makes GPU/CPU-threshold tests flaky. Before judging tiling failures sample `SPI_GETWORKAREA` for a few seconds.
- Tests are DPI aware; fake stores: `NOTNOW_FAKE_WORKAREA/TASKBAR/SNAP/FOREGROUND`, `NOTNOW_FAKE_LICENSE=expired|trial:<days>|full` (Store licence UI; only ever stricter than the real one), `NOTNOW_CRASH_DIR`, `NOTNOW_WALLPAPER_FADE_SPEED`. Integration tests write `[launcher] fileIndex=0`, `[clipboard] enabled=0`, `[notifications] systemToasts=0`, `[media] mode=off`, `[windows] motion=off`.
- `-OutputDirectory <dir>` builds elsewhere; `-DebugInfo` adds PDBs. Format with the repo `.clang-format` (no include sorting).

## Live check on the owner's desktop
- Allowed without asking, also elevated. Every visible change is checked on screen and shown to the owner as a screenshot: skill `live-check` (`dev/shot-window.ps1`, `dev/click-window.ps1`).
- The screen is 3840x2160 at 150%: capture with a DPI-aware script.
- Never send synthetic keys (SendKeys/keybd_event, Esc) to the desktop: they go to whatever has focus. Post messages to your own windows; close test instances with `WM_CLOSE` (`NotNow.Controller`); use a temp ini copy. Fixture windows must not be `WS_EX_NOACTIVATE`.
- Preview hotkeys: Ctrl+Alt+Space is the Claude app, Ctrl+Alt+L/J/K other tools; local `build/notnow.ini` uses `launcher=Ctrl+Alt+G` (see `<ini>.log` for `cannot register hotkey`). Use F9 in fixtures for the emergency chord. `./start-preview.ps1` runs next to Explorer, `./start-hot-swap.ps1` replaces it.

## Environment traps
- Bash is Git Bash: forward slashes in paths. Text with a literal `\` (C++ strings, Windows paths in source) is changed only with Edit/Write, never heredoc/`sed`/generated script; check the diff.
- PowerShell 5: no `2>&1` on `build.ps1` (redirect the whole process); no Cyrillic in a script without BOM; `[NullString]::Value` for null P/Invoke strings; `SetProcessDPIAware()` before posting mouse coordinates; unique temp script names (sessions share `%TEMP%`).
- Clang ignores `__declspec(uuid)`: pass IIDs explicitly. MinGW headers only forward-declare some audio interfaces (`audio.hpp` has its own).

## Code rules
- A file over ~1500 lines gets nothing new: the part you work on moves into its own file first (pure move, own commit).
- A window class registered in a header that several modules include uses the registering module's own `HMODULE` and is unregistered with its last window.
- Launcher thread-pool work goes through `submitPinned`. Work-area writes go through `workarea.hpp`; INI writes through `ConfigTransaction`/`writeConfigValue` (INI is UTF-16LE with BOM).
- Colours come from the theme (`ui::Style`, `render::color(style.x)`): no new `RGB(`/`ColorF(` literals (`dev/check-hardcoded-colors.ps1`, exceptions in `docs/AUDIT-CUSTOMIZATION.md`).
- Direct2D: layers on `HwndRenderTarget` need `D2D1_LAYER_OPTIONS_INITIALIZE_FOR_CLEARTYPE`; `ui::FadeLayers` for any row stagger; long-lived bitmaps/device objects are released in the `EV_GAME` handler; no geometries/stroke styles kept between paints; surfaces rebuild by `Device::epoch`.
- No synchronous cross-process window APIs on a UI thread (`DeferWindowPos`, sync `SetWindowPos` to another thread's window). Never inject into games. Do not shorten the `keepWorkArea` pause (4 writes, ~11 s quiet).
- Strings: one-off UI texts use `tr::pick(en, ru)`; new strings also go into all `lang/*.txt` + `lang/_keys.tsv` (`tests/i18n_tests.py`). Popups/windows follow `docs/UI-SYSTEM.md`.

## Working with others
- In a task with assigned files, edit only those. Re-read a file and `git status`/`git diff` before editing; never revert someone else's uncommitted changes. Shared files (`src/common.hpp`, `src/strings.hpp`, `src/panel_layout.hpp`, `build.ps1`, `CMakeLists.txt`, `tests/unit.cpp`): minimal point edits only, named in the report; never reformat them.
- A review task changes nothing: read and report only.
- Git: commit yourself when everything is checked and works; never push. Merge, rebase, reset, checkout, stash, branches and worktrees only on the integrator's or owner's request.
- Do not start other agents from a task.
- Do not claim a check you did not run. A blocked command: quote the command and the refusal in the report.

## Finishing a task
1. Test as above; screenshot for visible changes.
2. New findings go to the matching `docs/` file (not here); update the status log in `docs/INVESTIGATIONS.md` if open items changed.
3. Commit (no push). If something does not work, say what, and do not commit.
4. Report: changes (files, what and why; shared-file edits marked), checks (commands, results, failures with cause), limits (not checked, risks), questions for the owner.
