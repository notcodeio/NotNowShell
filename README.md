# NotNow Shell

**A keyboard-driven tiling shell for Windows 11.** Panel, launcher and workspaces in native C++17 / Win32 / Direct2D. No Electron, Chromium, .NET or Qt.

It runs on top of Explorer, needs no administrator rights, and gives your desktop back when you quit.

![Tiled windows with the NotNow panel](docs/store/screenshots/01-tiling-panel.png)

## Features

- **Tiling:** master/stack, grid, columns, monocle, smart, ribbon and tab groups. Floating windows, per-app rules, scratchpad, always-on-top pin.
- **Panel on every monitor:** tasks, workspaces, tray icons, keyboard layout, network, sound, battery, clock.
- **Launcher:** fuzzy search for apps and files, calculator, unit conversion, commands and web search.
- **Workspaces:** one by default, up to nine.
- **Built-in tools:** quick settings, per-app volume mixer, notification centre, clipboard history (off by default).
- **Android link (optional):** clipboard, notifications, files and remote control over your home network. No account, no cloud.
- **AI agent status (optional):** see whether Claude Code, Codex or Antigravity is working, waiting or done.
- **Yours to change:** 18 themes, or a theme made from your wallpaper or any picture, 21 interface languages, settings window or plain INI file.

| Launcher | Themes | AI agents |
| --- | --- | --- |
| ![Launcher](docs/store/screenshots/02-launcher.png) | ![Theme settings](docs/store/screenshots/05-settings-themes.png) | ![AI agent status](docs/store/screenshots/06-ai-agents.png) |

## Quick start

1. Download `NotNow-portable-x64.zip` from [Releases](https://github.com/notcodeio/NotNowShell/releases).
2. Unzip it to a folder you can write to, for example `C:\NotNow`.
3. Run `build\NotNow.exe`.

**What changes while it runs:** windows are tiled, the Windows taskbar and Start menu are hidden, NotNow takes over the tray and notifications, and some Win shortcuts (such as Win+D) are blocked.

**To get Windows back:** right-click the panel and quit, or press **Ctrl+Alt+Shift+Esc**. If something is still out of place, run `build\NotNow.exe --recover`.

The binaries are not code-signed, so SmartScreen or your antivirus may warn you.

## Shortcuts

| Action | Keys |
| --- | --- |
| Launcher | Win+Space |
| Terminal / file manager / Run | Win+Enter / Win+E / Win+R |
| Settings / quick settings / notifications | Win+S / Win+A / Win+N |
| Tiling on or off / float window | Win+T / Win+F |
| Next / previous window | Win+J / Win+K |
| Next layout | Ctrl+Alt+L |
| Wider / narrower master | Win+O / Win+I |
| Move / resize with the mouse | Win+left drag / Win+right drag |
| Drop a window into the layout | Drag it: the edge inserts, the centre swaps. Hold Ctrl to leave it floating |
| Pin on top / scratchpad | Win+P / Win+` |
| Switch workspace / move window there | Win+1…5 / Win+Shift+1…5 |

All shortcuts can be changed in Settings.

## Scripting

`NotNow.exe msg` talks to the running shell: switch workspace, move a window, ask which windows are open, or follow events. A line in `[binds]` runs a program or one of those commands on a shortcut. See [IPC](docs/IPC.md).

## Build from source

In PowerShell, from the repository root:

```powershell
./setup-toolchain.ps1   # downloads a pinned Zig toolchain
./build.ps1 -Tests
./start-preview.ps1     # try it with tiling off and a separate config
```

`./package.ps1` creates the portable zip in `dist/`.

## Replacing Explorer (experimental)

NotNow can be set as the sign-in shell for the current user. This is not yet proven reliable, so read the script first.

```powershell
./shell.ps1 -Action Plan              # check only, changes nothing
./shell.ps1 -Action Enable -Elevate
./shell.ps1 -Action Restore -Elevate  # undo
```

If you sign in to an empty screen, press Ctrl+Shift+Esc, choose "Run new task" and start `explorer.exe`. Then run the restore command.

## Status and limitations

Version 0.0.1, an early release.

- Made for Windows 11 x64. Windows 10 runs with a warning and is not officially supported.
- Windows of elevated (administrator) apps may not be tiled.
- Mixed-DPI and monitor hot-plug setups need more testing.
- The tray relies on an undocumented Windows protocol that may change.

Bug reports are welcome in [Issues](https://github.com/notcodeio/NotNowShell/issues).

## Documentation

[Architecture](docs/ARCHITECTURE.md) · [IPC](docs/IPC.md) · [Themes](docs/THEMES.md) · [Phone link](docs/PHONE.md) · [Roadmap](ROADMAP.md)

## License and support

[MIT](LICENSE.txt). If you like the project, you can [donate in TON](docs/DONATIONS.md).
