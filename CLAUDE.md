# AetherUI — notes for Claude

Lightweight Windows shell (C++17, Win32) with an Omarchy-style tiling manager, aimed at a Steam release.
Language with the user: Russian.

## Build and test
- `./build.ps1 -Tests` (Zig 0.15.2 `zig c++` from `tools/compiler`, target x86_64-windows-gnu). Must pass before commit:
  unit (~598k checks), integration (~310, count varies with installed Store apps), hot swap, optimizer, shell.
- A running preview locks `build\AetherUI.exe`: close it (panel right click → Exit AetherUI) before building.
- Preview hotkey: Ctrl+Alt+Space is taken by the Claude desktop app (quick entry) and Ctrl+Alt+L/J/K by other tools on the dev PC; the local `build\preview.ini` uses `launcher=Ctrl+Alt+G`. If the launcher does not open, check `build\preview.ini.log` for `cannot register hotkey`.
- `./start-preview.ps1` runs next to Explorer; `./start-hot-swap.ps1` replaces Explorer for the session.
- `dev/build-agent.ps1` was only a workaround for a session without a local shell; not needed in Claude Code.
- Format with the repo `.clang-format` (no include sorting).

## Layout
- `src/main.cpp` core + module host; modules `windows`, `panel`, `launcher`, `tray` (DLLs, ABI in common.hpp). Settings live inside the launcher; there is no settings DLL.
- Rendering: `render.hpp` (Direct2D/DirectWrite; DirectComposition surfaces, HwndTarget for windows with GDI children),
  `panel_layout.hpp` pure geometry. Panel, launcher, tray, notifications and settings are on Direct2D (launcher: category tabs, animations, shell icons loaded on pool threads;
  tray = transparent composition layer over the panel bar, icons converted to D2D bitmaps by `icon_pixels.hpp` (black/white pass); notification = rounded card with shadow margin;
  settings = Direct2D kit pages inside the launcher (`ui_settings_page.hpp`, pure validation/schema in `ui_settings_model.hpp`, temporary shortcut capture in `ui_settings_capture.hpp`), without native settings controls. Settings have no GDI fallback: if Direct2D is unavailable, open the INI in Notepad).
- `game.hpp` game detection by process tree (never inject into games), `paths.hpp` `--user-config` for Steam.

## Decisions
- (17.10.2026, superseded) First Steam release = hot-swap over the session (`AetherUI.exe --hot-swap --user-config`); logon-shell replacement
  (AetherUISession.exe, autostart C1, logon path C3) is postponed. See docs/PRODUCT-PLAN.md, docs/STEAM.md, AUDIT.md.
- Mod key = Win without Explorer, Ctrl+Alt in preview. Visual target: design mockup (Direct2D canvas artifact).

## Next steps
0. **UI system (in progress, 18.10.2026)**: `src/ui_kit.hpp` (tokens, Direct2D elements, owner-drawn buttons), `ui_menu.hpp` (own popup menu, replaces TrackPopupMenu; native menu only as fallback), `ui_tooltip.hpp` (own tooltip), EN/RU strings in `strings.hpp`. Done: panel/task menus, power and network windows (`control.cpp`, in-window confirmation, headless `--power-action lock|sleep|restart|shutdown|signout`), launcher footer power button (popup menu, confirmation for sign out/restart/shut down), panel modules in the tray window (sound icon+percent, battery percent, files), tooltips of tray and panel, kit mixer, and all seven settings sections inside the launcher (docs/CODEX-LAUNCHER-SETTINGS.md). Still open: network card (Wi-Fi list) instead of the network window, right-click menus on modules (sound: device, Windows settings), file manager (`files.cpp`, GDI + TrackPopupMenu) on the kit, press feedback on modules, automatic `[tray] indicators` migration for other old inis (the local build INI was updated with a backup; the APPDATA INI did not exist).
1. Launcher polish: app-search GDI fallback has no tabs/animation. Done: settings for `[launcher] ai=`/`games=`, tray indicator composition/order, pinned/collapse/takeover, all opacity keys and EN/RU language; `Mod+S` and `--settings` open launcher preferences. Writes use a 300 ms debounce, validation, backup and atomic replacement/rollback; launcher cannot disable itself through its settings UI.
2. User visual acceptance of launcher preferences is pending; check physical mixed-DPI/multi-monitor behavior. Eight verified RU/EN captures: `docs/shots/codex-preferences-{root,appearance,panel,validation}-{ru,en}.png`. Tests passed in `build-codex`: 598964 unit, 2590 tiling, 314 integration, 4 hot swap, 10 optimizer and 8 shell checks. Tray: Ctrl+left/right click reorders icons, Alt+middle renames (UI is hint-only, no menu); an icon order/name editor is still missing (the settings list orders panel indicators, not individual application icons).
3. First-run wizard, EN/RU strings for the remaining modules (panel menus, settings, tray, notifications still hard-code text; move them into `strings.hpp`), code signing, LICENSE (check tools/*.reference.cs origin).

4. Sound mixer (`mixer.cpp`, `AetherUIMixer.exe`) is done: per-app sliders, Direct2D. The sound module of the tray (no longer a panel button, `panel::Layout::volume` is gone) opens it under itself via `--anchor x y`. Not seen by the user on the real panel yet (a running shell holds the mutex, so no second preview was possible); missing: output device switching (needs the undocumented PolicyConfig), keyboard control, GDI fallback. Network/power windows (`control.cpp`) are still GDI and should get the same Direct2D treatment. Next: system monitoring (CPU/RAM/disk/net/temperature) in the same style.

## Finishing a task (definition of done)
A task is closed only when all of these hold:
1. `./build.ps1 -Tests` passes (report only FAIL lines and the final "checks passed" lines, not the whole log).
2. Changes are committed with a clear message.
3. For visible UI changes: the user has checked the result on screen (ask for a screenshot) or explicitly skipped it.
4. "Next steps" above is updated (finished item removed, new findings added) and committed.
Then end the reply with exactly this line, so the user knows to start a fresh session:
`✅ ЗАДАЧА ЗАКРЫТА — можно начинать новый сеанс (/clear). Следующая задача: <one line>`
If something blocks closing (failing test, waiting for a screenshot), say what is missing instead of that line.

## Findings worth remembering
- The bundled MinGW headers only forward-declare `IAudioMeterInformation`; `audio.hpp` declares its own `IAudioMeter` with the SDK IID. Clang ignores `__declspec(uuid)` here, so IIDs are passed explicitly.
- `AetherUIControl.exe --sound` only hands over to the mixer; the panel/launcher `OpenSound` command toggles the mixer window (second request closes it).
- Mouse-driven checks: do not send Esc from scripts (it reaches the Claude window and interrupts the turn); capture with a DPI-aware PowerShell (screen is 3840x2160 at 150%).
- A running shell/preview locks `build\AetherUI.exe`; build and test into another folder with `./build.ps1 -Tests -OutputDirectory build-claude` instead of killing it.
- Tray keys: a pin is `exe#id` (id = uID, or the GUID with NIF_GUID); an old bare `exe` entry in `[tray] pinned` still pins every icon of that program. `[tray] order=` lists keys, `[trayNames]` holds `exe#id=Name`.
- Hot swap: on this Windows 11 build 0x05B4 closes only a logon-started Explorer; a relaunched Explorer ignores it, so main.cpp waits 3 s for the taskbar and then terminates the shell process. Do not wait for the Explorer process to exit.
- The Snipping Tool (Win+Shift+S, `ms-screenclip:`) crashes in combase.dll without Explorer. Our own region screenshot (snip.hpp) was removed 18.10.2026: its Mod+Shift+S hotkey took Win+Shift+S from the classic tool in overlay mode. Do not rebind that chord.
- Wallpaper Engine needs a `Progman` window that answers 0x052C with a child `WorkerW`; without Explorer panel.cpp provides both (desktop window class is `Progman`, titled "Program Manager"). WE started before the swap holds Explorer's dead Progman: restart it after hot swap.
- Tray: `[tray] collapse=1` hides icons in a drawer (chevron-grid button), `pinned=` lists owner exe names; middle click pins/unpins. The tray window must stay directly above the panel but never re-raised over an app's open menu (see `position()` in tray.cpp).
- Launcher hotkey default Ctrl+Alt+Space is taken by the Claude desktop app; the local build/aetherui.ini uses Ctrl+Alt+G.
- Decision 18.10.2026: the first release is an overlay next to Explorer (the old preview mode, now first-class); running without Explorer (hot swap / logon shell) comes after release as an experimental mode. Overlay config: `[keys] modifier=win` (Win chords taken from Explorer by a low-level hook, `winkeys` in common.hpp; Win+L still falls back to Ctrl+Alt; injected dummy key 0xE8 stops the Start menu opening on Win release) and `[explorer] hideTaskbar=1` (`taskbar.hpp`: Explorer's taskbar set to auto-hide via ABM_SETSTATE, restored on exit, on reload and by the recovery watcher after a crash via `--taskbar-state`). Still open for overlay mode: the tray (Explorer owns the notification area), notifications, and a proper installer/autostart.
- Overlay mode, 18.10.2026 follow-up: `hideTaskbar=1` now removes Explorer's taskbar completely (auto-hide + `taskbar::conceal()` every second from the core timer 3, windows sunk to the bottom), and `[tray] takeover=1` makes our `Shell_TrayWnd` window the first one in z-order so applications re-add their icons to it after the `TaskbarCreated` broadcast (rebroadcast on Stop so they go back to Explorer). Explorer's own system icons (volume, network, battery, input language) are not available this way: show them in the panel next. Test helpers: both Claude sessions share %TEMP%, so name scripts uniquely (another session overwrote shot.ps1).
- Panel edge (`[appearance] panelPosition=top|bottom|left|right`, settings combo, hot reload): `panel_layout.hpp` has `Edge`, `band()`, `without()` and `computeVertical()` (logo, workspaces column, window icons, TILE/FLOAT, tray slot, volume, two-line clock; unit-tested); tray is a column of slots (`slotCenter`/`along` in tray.cpp), the drawer opens beside it (`Side`), notifications stand at the bottom beside a left/right panel; mixer opens next to the button. With `[tray] takeover=1` our own Shell_TrayWnd swallows ABM_NEW, so the panel is not a real appbar and `windows.cpp` cuts the band out of the tiling area itself (intersect with rcWork). A running appbar must be removed and re-added when the edge changes (`appbarEdge`). Vertical panels not yet checked: shell mode (reserveWorkArea) and multi-monitor.
- Overlay is the default run mode (18.10.2026): the shipped `aetherui.ini` has `modifier=win`, `hideTaskbar=1`, `takeover=1`; Steam launch option is `AetherUI.exe --user-config` (hot-swap is `--hot-swap`, experimental). Autostart: `AetherUI.exe --autostart on|off|status` or `[general] autostart=1` (HKCU Run value `AetherUI`; test with `--autostart-key <HKCU subkey>` so the real Run key is not touched). Still open for release: first-run wizard, system indicators on the panel (keyboard layout, network, battery), installer-free update story, signing.
- Tray modules: `[tray] indicators=layout,network,sound,battery,files` adds slots (sound and battery are two cells: icon + percent; sound: wheel ±5%, middle click mutes, click opens the mixer under it; files opens the file manager)  before the drawer button (keyboard layout switches with a click via WM_INPUTLANGCHANGEREQUEST to the focused window, network opens the network panel, battery the power panel; battery is hidden without one). Polled once a second from tray.cpp; layout switching was only checked against AetherUI's own windows, not yet against a regular app.
