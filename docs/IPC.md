# IPC and script binds

NotNow can be driven from a script while it is running, in the same spirit as i3's `i3-msg` or sway's `swaymsg`.

`NotNow.exe msg ...` sends one command, or a question, to the shell that is already open. The answer is JSON. A long-running `subscribe` prints events as they happen (a window opened, the workspace changed) so a script does not have to keep asking.

The same commands can be bound to a shortcut in the INI. A future panel module can send the same JSON; this page is the contract for that. Panel modules themselves are not built here.

## Safety

- The pipe is `\\.\pipe\NotNow.IPC`. It lives in the current Windows session.
- The access list allows only the user who started NotNow. Remote clients are rejected (`PIPE_REJECT_REMOTE_CLIENTS`), and each connection is checked to be that same user.
- `exec` and a bind start a program directly. They do not go through `cmd.exe`, so the text is a program and its arguments, not a shell line.
- A command is the same one a hotkey already runs (`EV_COMMAND`). Nothing here changes the Explorer shell policy.

`msg` has to be the first argument: `NotNow.exe msg workspace 3`. It does not combine with `--config`.

## Commands

Success means the shell accepted the command. Window commands run on the next pass of the shell, the same way a hotkey does. A query waits until the answer is ready.

| Command | What it does |
| --- | --- |
| `workspace 3` | Switch to workspace 3 (1–9). Also `next` and `prev`. |
| `move left` | Move the focused window left. Also `right`, `up`, `down`. `move window left` is the same. |
| `move workspace 2` | Move the focused window to workspace 2. Also `move to workspace 2`, and `next` / `prev`. |
| `focus left` | Focus the window in that direction. Also `right`, `up`, `down`, `next`, `prev`. |
| `layout grid` | `master`, `grid`, `columns`, `monocle`, `smart`, `ribbon`, `groups`, `next`, `save`, `restore`. |
| `float` | Float the focused window, or tile it again. |
| `tile` | Turn tiling on or off. `tile off` only turns it off. `tile retry` asks a deferred window to tile again. |
| `pin` | Pin or unpin the focused window. |
| `scratchpad` | Show or hide scratchpad 1. Also `scratchpad 2` and `scratchpad 3`. |
| `grow` / `shrink` | Master width. |
| `minimize` / `undo` | Minimize the managed window / undo the last tiling change. |
| `group join` | `begin`, `join`, `leave`, `dissolve`, `next`, `prev`, `select`. |
| `exec notepad.exe` | Start a program. Quote a path that contains spaces. |
| `launcher`, `files`, `settings`, `sound`, `network`, `power` | Open that NotNow window (a second time closes the flyout, as the panel button does). |
| `reload` | Read the INI again. |
| `quit` | Quit NotNow the normal way (the desktop is given back). |

`msg -t get_tree` is the same as `msg get_tree` (the `-t` / `--type` form from swaymsg).

A fullscreen game swallows window commands, as the hotkeys do. `quit` and the other shell commands still go through. If the workspace number is higher than `[windows] workspaces`, the answer is an error.

Exit codes: `0` success, `1` the shell refused, `2` NotNow is not running, `3` the command line was wrong. `msg` with no command prints help and exits `3`.

## Queries

| Query | Answer |
| --- | --- |
| `get_tree` | Workspaces, monitors and windows. |
| `get_workspaces` | Workspaces, plus the focused one, tiling and layout. |
| `get_windows` | Managed windows. |
| `get_monitors` | Monitors. |
| `get_binds` | Binds that are actually armed (a chord that lost to `[keys]` is absent). |
| `get_version` | The shell version and `"ipc":1`. |
| `ping` | `{"ipc":1,"success":true}` when the pipe is up. |

Every answer is one JSON object and has `"ipc":1`. `"success":false` comes with `"error"`.

Workspaces are numbered from 1. A window `id` is the HWND as a decimal string (a string, not a number, so it stays exact). `process` is the file name (`notepad.exe`). `layout` is the shell's current layout on every workspace; per-workspace layouts are not separate yet. `hidden` is true when the window is on another workspace or was hidden. The order of `windows` is the order NotNow adopted them, not z-order.

```json
{
  "ipc": 1,
  "success": true,
  "focused_workspace": 2,
  "tiling": true,
  "layout": "master",
  "monitors": [
    {"index": 1, "name": "\\\\.\\DISPLAY1", "primary": true, "x": 0, "y": 0, "width": 1920, "height": 1080}
  ],
  "workspaces": [
    {"number": 1, "focused": false, "windows": 0, "layout": "master"},
    {"number": 2, "focused": true, "windows": 1, "layout": "master"}
  ],
  "windows": [
    {
      "id": "123456",
      "title": "Notepad",
      "class": "Notepad",
      "process": "notepad.exe",
      "workspace": 2,
      "monitor": 1,
      "focused": true,
      "floating": false,
      "pinned": false,
      "hidden": false,
      "minimized": false,
      "scratchpad": 0,
      "x": 10,
      "y": 48,
      "width": 900,
      "height": 600
    }
  ]
}
```

## Events

`msg subscribe` prints one JSON object per event until NotNow quits or you press Ctrl+C. With no names it listens to all of them. Names can be separate words or a comma list: `subscribe window,workspace`.

| Name | When |
| --- | --- |
| `window` | `new`, `close`, `focus`, `move`. `move` is a change of place, workspace, float, pin, minimize or scratchpad. A move that is only the windows gliding into place is sent once, when they settle. `focus` with `"window":null` means focus left every managed window (for example onto the panel). |
| `workspace` | The current workspace changed (`current`, `previous`, `tiling`, `layout`). |
| `monitor` (alias `output`) | A monitor was added, removed or resized. |
| `config` | The INI was reloaded. |
| `binding` | A `[binds]` shortcut ran (`keys`, `command`). |

```json
{"ipc":1,"event":"window","change":"focus","window":{"id":"123456","title":"Notepad","class":"Notepad","process":"notepad.exe","workspace":2,"monitor":1,"focused":true,"floating":false,"pinned":false,"hidden":false,"minimized":false,"scratchpad":0,"x":10,"y":48,"width":900,"height":600}}
```

```json
{"ipc":1,"event":"workspace","change":"focus","current":2,"previous":1,"tiling":true,"layout":"master"}
```

```json
{"ipc":1,"event":"monitor","change":"changed"}
```

```json
{"ipc":1,"event":"config","change":"reloaded"}
```

```json
{"ipc":1,"event":"binding","change":"run","keys":"Mod+Shift+Return","command":"wt.exe"}
```

The first reply on a subscribe connection is `{"ipc":1,"success":true}`. Events follow. They are not replayed: call `get_tree` first if you need the current picture. A client that falls behind by 256 events drops the oldest ones.

Closing a window, focusing one and switching workspace are separate events. Hiding every window because you switched workspace is the workspace event, not a move of each window.

## Pipe

Clients that do not want to spawn `NotNow.exe` can open the pipe themselves. It is message-mode, UTF-8, one JSON object per message.

Request (either shape):

```json
{"ipc":1,"command":"workspace 3"}
```

```json
{"command":"workspace","args":["3"]}
```

`args` may be strings or numbers. `subscribe` may use `"events":["window","workspace"]` instead of `args`.

The reply is one message. On subscribe, further messages are events. Up to 16 clients at once.

A click or a scroll in a future panel module should send this same object. The module's own drawing (a script that prints JSON for the panel to render) is a later change and can call these commands for its actions.

## Binds

In `notnow.ini`:

```ini
[binds]
Mod+Shift+Return=wt.exe
Mod+Shift+E=explorer.exe
Mod+Alt+3=msg workspace 3
Mod+Alt+N=msg focus next
```

- The chord is the same spelling as `[keys]` (`Mod`, `Ctrl`, `Alt`, `Shift`, `Win`, letters, `F1`…`F24`, arrows, `Enter`, `Space`, …). `Mod` follows `[keys] modifier`.
- A value that starts with `msg ` is an IPC command (the words after `msg`). Anything else is a program, started like a scratchpad command. Quote a path with spaces: `"C:\Program Files\app.exe" --flag`.
- The chord must include Win, Ctrl or Alt, or be F13–F24, so a bare letter is not stolen from the window you are typing in.
- A chord already used in `[keys]` (including the default workspace and launcher chords) is skipped. NotNow writes a line to the ini log (`<ini>.log`).
- At most 40 binds. An empty value turns that line off.
- `msg subscribe` and the `get_*` queries are not binds; run those from a terminal.

Reload (`msg reload`, or saving settings) reads `[binds]` again.

### Tap / hold

sxhkd can make a key a letter when tapped and a modifier when held. That does not fit the hotkeys NotNow has now: `RegisterHotKey` and the low-level hook both fire on the key-down and do not wait to see whether the key was only tapped. Doing it properly would change the hook every shortcut shares, including the chords Windows must never see. It is left out on purpose.

## Examples

From PowerShell, with NotNow already running:

```powershell
.\build\NotNow.exe msg workspace 3
.\build\NotNow.exe msg get_tree
.\build\NotNow.exe msg subscribe window workspace
.\build\NotNow.exe msg --json '{"command":"focus","args":["next"]}'
```

Two scripts live in `docs/examples/`:

- `ipc-workspaces.ps1` — switch workspace (optional) and print `get_workspaces`.
- `ipc-subscribe.ps1` — print window and workspace events until Ctrl+C.

## What to try on a Windows PC

The command language is checked without a window (`ipc-protocol-tests`, also `./build.ps1 -Tests`). The pipe, the real hotkeys and a live `get_tree` need Windows:

1. Build, start NotNow, and from PowerShell run `NotNow.exe msg ping`, then `msg get_tree`, then `msg workspace 2` and `msg move left`.
2. `msg subscribe window workspace` in one window, then open and close Notepad and switch workspace. Events should show up, and Ctrl+C should return the console.
3. Add a `[binds]` line, `msg reload`, and press the chord. A program should start, or the workspace should change. The ini log should mention a chord that clashes with `[keys]`.
4. Quit with `msg quit` and confirm the panel is gone and the Windows taskbar is back (`NotNow.exe --recover` if it is not).
