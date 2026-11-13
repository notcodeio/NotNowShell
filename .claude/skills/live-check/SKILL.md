---
name: live-check
description: Check a visible NotNow Shell change on the owner's real desktop — rebuild and restart NotNow, open a NotNow window, click inside it and take a screenshot to show the owner. Use after any UI change (panel, cards, launcher, settings window, popups) before committing.
---

# Live check of NotNow Shell

Scripts are in `dev/`, run them with `powershell -NoProfile -ExecutionPolicy Bypass -File dev/<name>.ps1 ...`.
All are DPI aware (screen 3840x2160 at 150%; coordinates are physical pixels).

## 1. Restart NotNow with the fresh build
1. `tasklist | grep -i notnow` — see what runs.
2. `./build/NotNow.exe --quit` (wait ~3 s; force-kill `NotNow.exe` only if it hangs), then `./build.ps1`.
3. Start it again detached: `powershell -NoProfile -Command "Start-Process build/NotNow.exe"`.
4. If the taskbar or work area did not come back after a quit: `./build/NotNow.exe --recover`.

## 2. Open a window
- Commands to the running copy: `./build/NotNow.exe --settings` (settings window), `--launcher`, `--quit`.
- Window classes (for the scripts below): `NotNow.SettingsWindow`, `NotNow.Launcher`, `NotNow.Panel`, `NotNow.AgentsCard`, `NotNow.Quick` (quick settings), `NotNow.Mixer`, `NotNow.TrayDrawer`, `NotNow.Overview`, `NotNow.Menu`. Others: `grep -rn "lpszClassName" src`.
- There is one `NotNow.Panel` per monitor and `FindWindow` returns any of them: list them with `dev/list-windows.ps1 NotNow` (also shows which popup class is open). Popups that open from a panel icon (agents card `NotNow.AgentsCard`, quick settings `NotNow.Quick`, mixer `NotNow.Mixer`): shoot the primary panel with `dev/shot-region.ps1 -Out p.png -X 0 -Y 0 -W 3840 -H 72`, then click the icon with `dev/click-at.ps1 -X <x> -Y <y> -Button left` (absolute physical pixels).

## 3. Screenshot
`dev/shot-window.ps1 -Class NotNow.SettingsWindow [-Out path.png] [-Margin 20]`
- Brings the window to front, copies the screen (DirectComposition windows come out right, unlike PrintWindow), prints the path and the window rect. Default path: `%TEMP%\nn-shot-<class>.png`.
- A warning "covered by another window" means the shot shows something else: open the window again and retry.
- Look at the shot with Read before reporting; show the owner the path.

## 4. Click inside a window
`dev/click-window.ps1 -Class NotNow.SettingsWindow -X 200 -Y 850 [-Button right]`
- X/Y are offsets from the window's top-left corner, measured on a `shot-window.ps1` shot of the same window (shot pixels = physical pixels).
- It brings the window to front, refuses if another window covers the point, clicks with the real mouse and puts the cursor back.
- Only NotNow windows. Never type keys (no SendKeys/keybd_event): they go to whatever has focus.

## Traps
- PowerShell turns `$null` into `""` for string P/Invoke arguments: pass `[NullString]::Value` (else `FindWindowW` finds nothing).
- Another session may be rebuilding `build/` at the same time: if the window closes under you, check `tasklist` and the end of `build/notnow.ini.log`.
- Never overwrite `build/notnow.ini` to test a setting (light theme etc.): use a copy with `--config <path>`.
