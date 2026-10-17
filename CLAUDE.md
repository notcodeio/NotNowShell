# AetherUI — notes for Claude

Lightweight Windows shell (C++17, Win32) with an Omarchy-style tiling manager, aimed at a Steam release.
Language with the user: Russian.

## Build and test
- `./build.ps1 -Tests` (Zig 0.15.2 `zig c++` from `tools/compiler`, target x86_64-windows-gnu). Must pass before commit:
  unit (~598k checks), integration (~310, count varies with installed Store apps), hot swap, optimizer, shell.
- A running preview locks `build\AetherUI.exe`: close it (panel right click → Exit AetherUI) before building.
- `./start-preview.ps1` runs next to Explorer; `./start-hot-swap.ps1` replaces Explorer for the session.
- `dev/build-agent.ps1` was only a workaround for a session without a local shell; not needed in Claude Code.
- Format with the repo `.clang-format` (no include sorting).

## Layout
- `src/main.cpp` core + module host; modules `windows`, `panel`, `launcher`, `tray`, `settings` (DLLs, ABI in common.hpp).
- Rendering: `render.hpp` (Direct2D/DirectWrite; DirectComposition surfaces, HwndTarget for windows with GDI children),
  `panel_layout.hpp` pure geometry. Panel and launcher are on Direct2D; tray, notifications, settings still GDI.
- `game.hpp` game detection by process tree (never inject into games), `paths.hpp` `--user-config` for Steam.

## Decisions
- First Steam release = hot-swap over the session (`AetherUI.exe --hot-swap --user-config`); logon-shell replacement
  (AetherUISession.exe, autostart C1, logon path C3) is postponed. See docs/PRODUCT-PLAN.md, docs/STEAM.md, AUDIT.md.
- Mod key = Win without Explorer, Ctrl+Alt in preview. Visual target: design mockup (Direct2D canvas artifact).

## Next steps
1. Visual check of the Direct2D launcher; tune spacing.
2. Notifications and settings window on Direct2D; tray drawn inside the panel (then translucency everywhere).
3. First-run wizard, EN/RU strings, code signing, LICENSE (check tools/*.reference.cs origin).
