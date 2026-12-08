# NotNow Shell

[![GitHub stars](https://img.shields.io/github/stars/notcodeio/NotNowShell?style=social)](https://github.com/notcodeio/NotNowShell)

Native Windows x64 shell in C++17 / Win32 with a Direct2D UI. The default mode runs alongside Explorer; hot-swap and logon-shell replacement are experimental. No Electron, Chromium, .NET, or Qt.

**Source and releases:** [github.com/notcodeio/NotNowShell](https://github.com/notcodeio/NotNowShell), **[MIT](LICENSE.txt)** license (open source). Prebuilt binaries are on [Releases](https://github.com/notcodeio/NotNowShell/releases) (tag **`v0.0.1`**, then [semver](https://semver.org/) `MAJOR.MINOR.PATCH`). See [docs/SOURCE-AND-LICENSE.md](docs/SOURCE-AND-LICENSE.md).

**Support the project (optional):** donations in **TON** via Telegram Wallet only — [docs/DONATIONS.md](docs/DONATIONS.md). In the app: *Settings → About → Support NotNow Shell*.

## Screenshots

Captured on Windows 11 at 3840×2160, 150% scale (preview mode next to Explorer). UI language follows Windows; strings come from `lang/*.txt`.

| Panel (per monitor) | Launcher (Mod+Space) | Settings |
| --- | --- | --- |
| ![NotNow panel](docs/screenshots/panel.png) | ![NotNow launcher](docs/screenshots/launcher.png) | ![NotNow settings](docs/screenshots/settings.png) |

## Features

- Dark panel on each monitor: tasks, clock, workspaces, context menus.
- Tiling layouts master/stack, grid, columns, monocle; gaps, floating windows, rules by window class and process name. Dragging the master split with the mouse updates and saves the ratio (verified on a real desktop). Dragging windows between tile slots is implemented but still needs validation: the UI tool does not allow releasing the mouse outside the source window.
- Built-in workspaces: windows on other workspaces are hidden and shown again when you return. These are not Windows virtual desktops. Default in `notnow.example.ini` is `workspaces=1`; with one workspace, **Alt+Tab** and **Win+Tab** behave like Windows. Screenshots use **Windows Snipping Tool** only; the product no longer includes its own capture tool or a custom Win+Tab overview.
- **Snap**, the task switcher (**Alt+Tab**), Task View (**Win+Tab**), and standard Win shortcuts for Windows virtual desktops are not intercepted by the shell (see `blocked=` in the INI).
- Launcher with fuzzy search over per-user and common Start Menu shortcuts, extra apps from the INI, and running a typed command or URL.
- Tray without Explorer: `Shell_NotifyIcon` icons, add/update/remove, hidden and GUID icons, legacy callbacks and protocol v4, app context menus, tooltips. Preview mode keeps Explorer’s tray.
- Tray notifications `NIF_INFO`: native non-focus-stealing window, queue up to 32 messages, dismiss, click, and timeout with app callbacks. Legacy `NIF_REALTIME` messages are not queued; quiet hours follow Windows state. This is not the Action Center or WinRT toasts; compatibility with every installed app still needs testing.
- Hotkeys from config, mouse wheel for workspaces, optional middle-click to close tasks.
- Separate DLLs `windows`, `panel`, `launcher`, `tray`. `[modules]` value `0` skips loading a DLL; modules can be toggled from the settings window without restart.
- On normal exit, window positions are restored. A separate recovery process handles the emergency chord, restores hidden windows after a crash, and terminates a hung shell after a configurable timeout (default 15 seconds).
- Native settings window: themes, top/bottom panel, layout, proportions, keys, mouse, optional file manager path, and modules. Existing workspaces are kept when you apply changes.
- `NotNowMixer.exe` (Direct2D, launcher-style): master volume and per-app sliders via Core Audio sessions, mute on icon click, mouse wheel, level meters; closes on Esc or focus loss.
- `NotNowControl.exe`: network and power info, sleep/lock/restart/shutdown with confirmation. Wi‑Fi connect and advanced settings use Windows settings. The process exits when the panel closes.
- Launcher index refreshes on F5 and on the next open after `refreshSeconds`. Cyrillic search is case-insensitive. Named runs are stored next to the INI in `.history.ini`; recent apps rise to the top on an empty query. Disable history in settings or with `history=0`.
- Store apps are indexed by a short-lived `NotNowApps.exe`; the launcher does not wait for indexing to finish. The indexer is time-limited and tied to the shell lifetime via a job object. Store launch uses `IApplicationActivationManager`; `storeApps=0` disables Store indexing.

## Build

From the repo root in PowerShell:

```powershell
./setup-toolchain.ps1
./build.ps1 -Tests
```

The first script downloads pinned Zig 0.15.2 for its C++ toolchain; SHA-256 is verified before extract. Python is not required to build. End users do not need a compiler. You can also use CMake with MSVC or MinGW (not routinely tested here). Prefer a single-config generator such as Ninja so DLLs and the INI sit next to the EXE.

Output goes to `build/`. `./package.ps1` writes `dist/NotNow-portable-x64.zip` with fourteen helper EXEs plus `NotNow.exe` and `NotNowSession.exe`, four DLLs, `notnow.ini`, `notnow.example.ini`, and onboarding assets; test binaries and the compiler are not included. No administrator rights required. Core and DLLs must come from the same build: ABI versions are checked before modules load.

Quit a running shell before replacing files. For an isolated build, use a copy under `%TEMP%` and pass `-Compiler` with the full path to Zig. Use `./start-preview.ps1 -BuildDirectory build` and `./package.ps1 -BuildDirectory build`. A running instance does not hot-reload binaries.

The file manager is Windows Explorer (Mod+E, tray folder button, and launcher entries open Explorer).

## Try it

```powershell
./start-preview.ps1
```

Preview leaves Explorer running and starts with auto-tiling off. Toggle tiling with Ctrl+Alt+T. For tiling on start: `./start-preview.ps1 -Tiling`. Preview config is separate: `build/preview.ini`.

Theme, key, and module changes in preview persist across runs. `-ResetSettings` recopies from the main INI. Tiling stays off on a normal preview start unless you pass `-Tiling`.

Running `build/NotNow.exe` directly uses `build/notnow.ini` with tiling enabled. Open settings with Ctrl+Alt+S or the panel menu. After editing the INI by hand, run `build/NotNow.exe --reload`. The build keeps your existing `notnow.ini` and only refreshes `notnow.example.ini`.

`Mod` is the Win key when NotNow replaces Explorer (hot-swap and `--shell`), and Ctrl+Alt in preview next to Explorer. If Windows keeps a Win chord (e.g. Win+L), Ctrl+Alt is used instead.

| Action | Default chord |
| --- | --- |
| Launcher | Mod+Space |
| Toggle / pause tiling | Mod+T |
| Float active window | Mod+F |
| Next / previous window | Mod+J / K |
| Next layout | Mod+L |
| Wider / narrower master | Mod+O / I |
| Settings | Mod+S |
| Workspace 1–5 | Mod+1…5 |
| Move active window | Mod+Shift+1…5 |
| Restore Explorer and quit | **Ctrl+Alt+Shift+Esc** |

In the launcher: arrows to select, Enter to run, Escape to close; wheel and click work too. If there are search hits, Enter runs the selection; otherwise Enter runs the typed command. Quote paths that contain spaces.

Click the shell name to open the launcher. Right-click the panel for the shell menu; right-click a task for activate, minimize, close, move. Enable `taskMiddleClose=1` for middle-click close. With `workspaceWheel=1`, the wheel switches workspaces.

CLI: `build/NotNow.exe --quit`, `--launcher`, `--settings`, `--reload`, `--config "full path to INI"`. Only one shell instance per Windows desktop. If the settings module is off, set `settings=1` in the INI and `--reload`.

`--sound`, `--network`, `--power`, and `--files` open the matching tools. You can also find them in launcher search (“sound”, “network”, “power”, “files”). Default emergency chord is Ctrl+Alt+Shift+Esc; tests can use another via `[keys] emergency`.

## Replacing Explorer

`NotNow.exe --shell` starts the shell desktop and tray handler and does not require Explorer. If Explorer already owns the desktop, the mode refuses to start. The app does not kill Explorer.

Script to set the shell for **the current user only** on the next sign-in:

```powershell
./shell.ps1 -Action Status
./shell.ps1 -Action Plan
./shell.ps1 -Action Enable -Elevate
# Selects NotNow Shell for the next sign-in; verify the actual logon yourself.
# To restore the previous shell:
./shell.ps1 -Action Restore -Elevate
```

`Plan` checks files and prints the logon EXE path without touching the registry. For a specific build directory: `./shell.ps1 -Action Plan -BuildDirectory build`; pass the same `-BuildDirectory` to `Enable`.

`Enable` backs up the user policy `Software\Microsoft\Windows\CurrentVersion\Policies\System\Shell` to `%LOCALAPPDATA%\NotNow\shell-policy-backup.json`. It does not change the machine-wide Shell or sign you out. Do not move the chosen build folder while it is the logon shell. The backup is not deleted on restore.

Repeating `Enable` for the same build keeps the first backup. If Shell was changed externally after enable, `Restore` refuses to overwrite unless you pass `-Force`. After a restore, a new enable saves the then-current original. ExpandString registry values are restored without expanding them early.

**Full Explorer replacement is not confirmed in production.** Repeat logons have been tried; in one session (17 Oct 2026 04:27) Explorer started and no NotNow log appeared. At 04:37 CustomShell was corrected to the full path of NotNowSession.exe without quotes or arguments. The earlier failure cause is not fully proven. `check-logon.ps1` correlates last setup time, logon events, processes, and the startup log; a registry Shell value alone does not prove success.

The emergency chord returns Explorer for the current session; undo a permanent shell choice separately with `shell.ps1 -Action Restore`. If the shell did not start, open Task Manager (Ctrl+Shift+Esc) and run `explorer.exe` via “Run new task”.

## Look and resources

`background`, `foreground`, `accent`, and `muted` in `[appearance]` are six-digit RGB hex. Font and panel height are configurable. Bundled themes live in `themes/` next to the binary (sources in `config/themes/`) and are picked under Settings → Themes; user themes go in `themes/` next to the INI. Theme pack format: [docs/THEMES.md](docs/THEMES.md).

There is no always-on window poll or animation loop. Window changes come from WinEvent / shell hooks, batched after 80 ms; the clock updates once per minute. Recovery polls shell responsiveness every two seconds. Shortcut index builds on first launcher open; `--reload` resets it and rereads settings. The sound panel polls once per second only while open. Settings apply after in-flight module handlers finish so DLLs are not unloaded under an open dialog.

`./measure.ps1` samples working set, private bytes, and CPU for the shell and recovery processes. Direct2D still composes through DWM: no Chromium does not mean zero GPU use. Comparison with Explorer and VRAM numbers are still open; no promise of making Windows faster.

System-wide sampling:

```powershell
./measure-system.ps1 -Label Baseline -OutputPath reports/before.json
# Same load, after your change:
./measure-system.ps1 -Label Shell -OutputPath reports/after.json
./compare-reports.ps1 -Before reports/before.json -After reports/after.json
```

The report includes medians for physical/commit RAM, system CPU, GPU memory per adapter, and attribution for Explorer, DWM, and NotNow Shell. CIM provides what it can; missing counters are recorded as errors. Per-process CPU is normalized to one core. Some DWM fields may need elevation; memory counters are read separately. The compare script uses medians and notes process-set changes and both shells running. Preview mode does not prove savings when replacing Explorer.

## Reversible Windows profiles

`optimize-windows.ps1` defaults to showing a plan only. Profile QuietVisuals turns off transparency, taskbar animation, and Aero Peek via per-user registry values. A full effect may require the next sign-in; the script does not log you out or promise savings.

```powershell
./optimize-windows.ps1 -Action Plan
./optimize-windows.ps1 -Action Apply
./optimize-windows.ps1 -Action Restore
```

Profile Startup only touches explicitly named entries in the user `Run` key; it does not kill apps or change services:

```powershell
./optimize-windows.ps1 -Action Inventory
./optimize-windows.ps1 -Action Plan -Profile Startup -StartupName 'exact name from the list'
```

Use `Apply` instead of `Plan` to apply; `-Action Restore -Profile Startup` to undo. Original values sit in `%LOCALAPPDATA%/NotNow/optimization`. Re-apply does not overwrite the active backup. If a value changed after optimization, restore stops unless you use `-Force`. During development, apply was tested only on a sandbox registry hive, not live user settings. Confirmed savings from these profiles are not claimed yet.

## Tests and limits

`./build.ps1 -Tests` runs geometry, search, rules, and key tests; then integration tests on a separate desktop and profile tests on an isolated registry hive. Real HWNDs, four layouts, rules, workspaces, live settings, DLL load/unload, tray, clean exit, crash, and intentional UI hang are covered. Resume/display-change notifications are synthetic only so far. See `ROADMAP.md` for the full checklist.

This is an early implementation, not full Windows shell compatibility:

- System flyouts, the Action Center, and balloon/toast notifications are not implemented. `Shell_NotifyIconGetRect` was checked against real Shell32. Store indexing was checked on available apps for this machine; every third-party package needs its own launch check.
- The tray icon host protocol is undocumented by Microsoft and may change. A synthetic client was tested via Shell32; arbitrary third-party apps need testing.
- Tiling needs normal resizable windows. Dialogs and excluded classes stay floating. Minimum sizes are handled by redistributing space or temporary Monocle; oversized windows may leave the layout briefly. Elevated windows are skipped when Windows blocks manipulation. Details: [docs/TILING.md](docs/TILING.md).
- Without Explorer, tiling reserves panel space itself. Full AppBar emulation for third-party docks and correct maximization of foreign windows is not done.
- Multi-monitor panels and display change handling exist; physical hot-plug and mixed DPI were not verified here.
- Workspace hiding is not OS desktop switching and does not suspend apps. Running alongside a separate virtual-desktop manager is not recommended.

References: [Microsoft: notification area](https://learn.microsoft.com/en-us/windows/win32/shell/notification-area), [NOTIFYICONDATA](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/ns-shellapi-notifyicondataw), [ManagedShell transport structs example](https://github.com/cairoshell/ManagedShell/blob/master/src/ManagedShell.Interop/NativeMethods.Shell32.cs), [Microsoft: custom shell (PDF)](https://download.microsoft.com/download/7/6/d/76d6e231-8a4b-4681-8879-9884933bb8d8/how%20to%20implement%20windows%207%20with%20embedded%20restrictions.pdf).

Logon uses native `NotNowSession.exe` with no arguments. It writes `session-start.log` next to the installed build and starts the core with `--shell`; after three seconds of startup checks it exits. Ongoing recovery is handled by the core watcher. If core process creation fails, the logon EXE tries to bring Explorer back. Real logon success is verified separately from having a Shell registry value.

For missed shell startup, `trace-logon.ps1`: `Start -Elevate` records registry and process activity for up to 180 seconds and 32 MB; `Stop -Elevate` stops only that collector and keeps the ETL. `SmokeTest -Elevate` checks providers and auto-stop without signing out. This is temporary diagnostics, not part of the shell. Traces may include other processes’ registry paths and live under `%LOCALAPPDATA%\NotNow\logon-trace`.

Hot-swap without signing in again: `./start-hot-swap.ps1 -BuildDirectory build` (portable package: omit `-BuildDirectory`). `--hot-swap` starts panel/windows and a watchdog, then sends `PostMessageW(Shell_TrayWnd, 0x05B4, 0, 0)` to the session Explorer and waits up to three seconds. No forced Explorer kill and no AutoRestartShell write; no UAC. Failure rolls back. A background Explorer without a visible taskbar does not cancel the swap. `0x05B4` is undocumented; behavior depends on your Windows build. Early UTF-8 log `%LOCALAPPDATA%\NotNow\boot-early.log` is written at session and core entry with UTC, PID, PPID, parent path, and command line. A line proves entry was reached; absence does not rule out an earlier load failure.