# Microsoft Store screenshots (English)

Six PNG files, 1920×1080 (16:9, 100 % scale), made on 14.11.2026 from commit `b4d4272`. They are the screen of Windows Sandbox
(captured inside the sandbox, so no host window, no personal data). NotNow Shell UI language: English (`[ui] language=en`).
Wallpaper: the built-in Windows Spotlight picture. The windows are three PowerShell consoles (the standard Windows apps are Russian in this sandbox,
a console is English and neutral).

| File | What it shows | Suggested caption (EN) |
|---|---|---|
| `01-tiling-panel.png` | The panel (workspaces 1–5, task buttons, layout, sound, quick settings, clock) and three windows tiled automatically: one large on the left, two stacked on the right. | Automatic window tiling and a light native panel: five workspaces, no Electron. |
| `02-launcher.png` | The launcher (Win+Space) with the query "com" on the Programs tab: matching programs, category tabs, key hints. | Instant launcher: find programs, files and run commands as you type. |
| `03-quick-settings.png` | The Quick settings card from the panel: volume, Wi-Fi, Bluetooth, airplane mode, do not disturb, power mode, focus, display, theme. | Quick settings one click from the panel: volume, network, power mode, focus and theme. |
| `04-workspaces-overview.png` | "Windows and workspaces" (Win+Tab): five workspaces with live window previews. | See all workspaces and windows at once; drag a window to another workspace. |
| `05-settings-themes.png` | The settings window, Appearance: built-in themes (Amber, Aurora, Catppuccin, Dracula, Eclipse, Everforest, Gruvbox …) and the section list. | Make it yours: themes, panel, shortcuts and window rules in one window. |
| `06-ai-agents.png` | The AI agents card (panel island, switched on with `[tray] agents=1` / the panel editor): Codex waiting for an answer, Claude Code working, Antigravity finished. | Live status of Claude Code, Codex and Antigravity on your PC: only the state, never your prompts. |

## How they were made
- `dev/sandbox/NotNowShots.wsb` (clean copy of `build/`), display of the sandbox 1920×1080 (host window resized so that the client area is exactly that),
  scripts `dev/sandbox/guest/store-lib.ps1` and `store-scene-tiling.ps1` (capture inside the sandbox, scene, mouse clicks).
- Changes of the temporary `notnow.ini`: `[ui] language=en`, guide off (`[onboarding] enabled=0`), consoles allowed to tile (`floatClasses` without `ConsoleWindowClass`), `[tray] agents=1`.
- The agents card states come from the product's own helper: `NotNowAgent.exe report --agent <claude|codex|antigravity> --status <working|waiting|done> --folder … --pid …` (folders are invented names).

## What to know before using them
- Not shown: clipboard history and screen snip (both off by default in 1.0, need a switch and extra scene work) and the audio mixer (the sandbox has no audio apps).
- Quick settings: Wi-Fi and Bluetooth are greyed "No adapter" (sandbox has no radios).
- Agents card: the line "No supported agent found on this PC" is real (no agent CLI is installed in the sandbox).
- Workspace overview: windows on other workspaces get an icon instead of a live preview (by design); that is why only workspace 1 is filled.
- Possible bug seen while preparing (not hidden, not in the shots): after a console on workspace 2 was killed from outside, the overview kept an entry for it ("Environment") until NotNow was restarted.
