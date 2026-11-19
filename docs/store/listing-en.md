# NotNow Shell — Microsoft Store Listing (English)

## Product Title
NotNow Shell

## Short Description (97 / 100 characters)
Lightweight shell for Windows 11: taskbar, tiling windows, launcher, AI agents status, clipboard.

## Keywords / Search Terms (7 terms)
1. tiling window manager
2. taskbar
3. launcher
4. clipboard manager
5. ai assistant
6. desktop environment
7. screen snip

---

## Full Description

NotNow Shell is a lightweight, high-performance desktop shell for Windows 11 built on top of Windows Explorer. Crafted in native C++17 and Direct2D, NotNow Shell eliminates bloatware, heavy runtimes, and background latency—operating without Electron, Chromium, .NET, or heavy frameworks.

Whether you are a developer, system administrator, power user, or multitasker, NotNow Shell elevates your workflow with precision keyboard control, smart window tiling, an instant launcher, and local development agent monitoring.

### Key Features

#### 1. Independent Multi-Monitor Taskbar
- Clean, customizable taskbar running on each connected display.
- Window task grouping, app pinning, system clock, and custom themes (light, dark, and bespoke palettes).
- Smooth auto-hide functionality and customizable positioning (top or bottom edge).
- Native system tray integration displaying running background utilities.

#### 2. Automatic & Manual Window Tiling
- Dynamic automatic tiling layouts: Master/Stack, Uniform Grid, Columns, and Monocle (full-screen focus).
- Real-time proportional resizing of master windows using mouse drag or hotkeys.
- Intelligent floating window handling: dialogs, utilities, and excluded applications remain floating automatically.
- Per-application rules based on window class or process name.

#### 3. Dedicated Workspaces
- Five distinct virtual workspace environments (Mod+1 through Mod+5).
- Seamless window isolation: inactive workspace windows are cleanly hidden and instantly restored upon return.
- Switch workspaces via customizable keyboard shortcuts or mouse wheel scrolling over the panel.

#### 4. Instant Launcher & Run Dialog (Mod+Space / Win+R)
- Fast fuzzy search across Start menu shortcuts, desktop items, and Microsoft Store packages.
- Integrated file search across local fixed drives with zero background indexing penalties.
- Built-in math evaluator (e.g. `2+2*3`, `sqrt(16)`) and unit conversion (`100 km to mi`).
- Replaces the traditional Run dialog: type any system command, file path, or web query.

#### 5. AI Development Agents Status Bar
- Dedicated panel status widget tracking local terminal AI agents: Claude Code, OpenAI Codex, Google Antigravity, and custom developer hooks.
- Visual live indicators: see which agent sessions are working, finished, or waiting for your input.
- Click any session card to instantly focus its terminal window.
- Communicates strictly via local process hooks (`notnow-agent.exe`) on your machine—no chat logs, source code, or tokens are ever collected or sent to external servers.

#### 6. Privacy-First Clipboard History (Mod+V)
- Modern clipboard history overlay supporting text snippets, file lists, and images.
- Instant search filter and item pinning for frequently used templates.
- Tabs sort the history into All, Text, Links, Images, Files and Pinned, with a smooth animated switch.
- History saved to disk is encrypted for your Windows account.
- **Privacy by Design:** Disabled by default. Automatically respects password manager privacy flags (`ExcludeClipboardContentFromMonitorProcessing` and `CanIncludeInClipboardHistory=0`), keeping your credentials safe.

- **Safe:** the file shelf has a second tab that keeps logins and passwords behind a master password you create. It opens only from your Windows account, locks itself when idle, copies passwords to the clipboard for 20 seconds without leaving them in any history, and imports passwords from the CSV file your browser exports. Select several entries at once to delete them in one step.

#### 7. Screen Snip & Annotation Utility (Win+Shift+S, switch on in Settings > Shortcuts)
- Quick rectangular area screen capture with a frozen background layer.
- Built-in vector markup tools: rectangles, arrows, freehand pen, and pixelation/blur mosaic for masking sensitive details.
- Instant clipboard copy (Enter / Ctrl+C), PNG file export (Ctrl+S), or Pin-to-Desktop mode to keep reference screenshots floating above other windows.

#### 8. Quick Settings & Per-App Audio Mixer
- Compact flyout for quick network inspection, Wi-Fi toggling, and power actions (Sleep, Lock, Restart, Shutdown).
- Focus timer: pick the time on a smooth scrolling wheel; the panel shows the minutes left under the clock while it runs.
- Native Direct2D volume mixer (`NotNowMixer.exe`) providing individual volume sliders for every running audio application via Core Audio.

#### 9. 100% Offline & Resilient Architecture
- **Zero Telemetry:** NotNow Shell has no network code of its own and sends nothing anywhere. The only online step is the Microsoft Store licence check, done by Windows.
- All configurations are stored locally in plain-text `notnow.ini` and `%LOCALAPPDATA%\NotNow`.
- Built-in independent crash recovery watchdog: in the rare event of a shell interruption, the watchdog restores normal desktop state and brings back Explorer automatically. Emergency recovery chord (Ctrl+Alt+Shift+Esc) is always available.

---

## What's New in Version 1.0.0
- Initial official release of NotNow Shell in the Microsoft Store.
- Native multi-monitor taskbar and system tray running over Windows Explorer.
- Dynamic tiling window manager supporting Master/Stack, Grid, Columns, and Monocle layouts.
- Rapid launcher with application and local file search, calculator, and unit conversion.
- Status monitoring flyout for local AI coding agents (Claude Code, Codex, Antigravity, custom hooks).
- Privacy-aware clipboard history with tabs, password manager protection and encryption of the saved history.
- Safe: logins and passwords behind a master password, with import from your browser.
- Focus timer with a scrolling time wheel.
- Built-in screenshot and annotation tool with pin-to-desktop capability.
- Per-application Core Audio volume mixer and quick settings panel.
- No telemetry: nothing about you or your work leaves your PC.

---

## System Requirements

- **Operating System:** Windows 11 (64-bit version 21H2 / Build 22000 or higher; tested up to Windows 11 24H2 / Build 26100)
- **Architecture:** x64 (AMD64 / Intel 64)
- **Memory (RAM):** 4 GB minimum (8 GB recommended)
- **Storage:** 50 MB available hard drive space
- **Graphics:** DirectX 11 / Direct2D compatible graphics hardware
- **Input:** Keyboard and mouse (optimized for keyboard-driven workflows)
