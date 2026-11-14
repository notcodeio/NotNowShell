# Microsoft Store screenshots (English)

Six PNG files, 1920×1080 (16:9, 100 % scale), second set made on 14.11.2026 from the 1.0 build (commit `b4d4272`).
They are the screen of Windows Sandbox, captured inside the sandbox (no host window, no personal data).
NotNow Shell UI language: English (`[ui] language=en`). Wallpaper: the built-in Windows Spotlight picture (bamboo forest).
The windows are Microsoft Edge showing ordinary public pages (Wikipedia, NASA APOD, Wikimedia Commons), no sign-in.

| File | What it shows | Suggested caption (EN) |
|---|---|---|
| `01-tiling-panel.png` | The panel (workspaces 1–5, task buttons, layout, sound, quick settings, AI agents, clock) and three browser windows tiled automatically: one large on the left, two stacked on the right. | Automatic window tiling and a light native panel: five workspaces, no Electron. |
| `02-launcher.png` | The launcher (Win+Space) with the query `12*7`: the calculator answer "= 84", category tabs, key hints. | Instant launcher: apps, files and a built-in calculator as you type. |
| `03-calendar-notifications.png` | The clock popup: month calendar, Do not disturb switch, notification centre ("No notifications"). | A calendar and notification centre one click from the panel clock. |
| `04-workspaces-overview.png` | "Windows and workspaces" (Win+Tab): four windows with live previews on workspace 1, one window on workspace 2, readable titles. | See every workspace and window at once; drag a window to another workspace. |
| `05-settings-themes.png` | The settings window, Appearance: built-in themes (Amber, Aurora, Catppuccin, Dracula, Eclipse, Everforest, Gruvbox …) and the section list. | Make it yours: themes, panel, shortcuts and window rules in one window. |
| `06-ai-agents.png` | The AI agents card (panel island): Codex waiting for an answer, Claude Code working, Antigravity finished; below, the three agents connected ("active") through the card's own Connect buttons. | Live status of Claude Code, Codex and Antigravity on your PC: only the state, never your prompts. |

## How they were made
- `dev/sandbox/NotNowShots.wsb`: clean copy of `build/` plus the host's Edge folder mapped read-only (`C:\edge`, nothing downloaded).
  The sandbox display is exactly 1920×1080 (the host window is resized; a small loop kept the size because the host NotNow re-tiles that window).
- Scripts: `dev/sandbox/guest/store-lib.ps1` (capture, clicks, wheel), `store-scene-edge.ps1` (Edge windows).
- Changes of the temporary `notnow.ini`: `[ui] language=en`, guide off (`[onboarding] enabled=0`), `[tray] agents=1` (the AI agents island). Region format set to en-US (clock "Sat 14 Nov"), desktop icons hidden.
- The agents states come from the product's own helper `NotNowAgent.exe report --agent <claude|codex|antigravity> --status <working|waiting|done> --folder … --pid …` (folder names are invented). For the card to find the agents the folders `%USERPROFILE%\.claude`, `.codex`, `.gemini\antigravity` were created in the sandbox, then Connect was pressed for each (the sandbox changes only its own files).

## What to know
- Not shown: clipboard history and screen snip (off by default in 1.0), the audio mixer (the sandbox audio device has a Russian name), Quick settings (the sandbox has no Wi-Fi/Bluetooth adapters, so those tiles read "No adapter"), File Explorer (its interface is Russian in this sandbox; an English language pack could not be installed).
- The Windows taskbar button of Edge shows the title with "Profile 1" (Edge's default profile name), no personal name.
- Overview: windows on other workspaces get an icon instead of a live preview (by design).
- Islands spread across the panel in zones: not shot (optional).
- Possible bug seen earlier, not in the shots: the overview kept an entry for a console killed from outside while it sat on workspace 2, until NotNow was restarted.
