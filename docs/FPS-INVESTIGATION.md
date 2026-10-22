# Background work of the core while a fullscreen game is in front (21.10.2026)

Report from the owner's check next to Dota 2: the picture, the tiling and the hidden panel are fine, but `AetherUI.exe` still spent
13.5 ms of CPU per second (8.85 ms in the UI thread, three more threads 1-2 ms each). Goal: under 1 ms/s with a game in front, not more
than before without one.

## Method (repeatable)
`tests/game_idle.cpp` (`build.ps1 -Tests` runs it; by hand: `game-idle-tests.exe <AetherUI.exe> [--seconds N] [--report] [--breakdown] [--only name] [--sample]`).
- Private desktop, fake work-area/taskbar stores, so nothing of the machine is touched. The "game" is a child process (`--fixture`): a borderless
  window the size of the monitor. A private desktop has no foreground window, so the core honours `AETHERUI_FAKE_FOREGROUND=<class>` (see `foregroundWindow()`).
- CPU is read from the cycle counters (`QueryProcessCycleTime`/`QueryThreadCycleTime`), turned into ms at the nominal clock. Thread and process times
  tick at 15.6 ms and cannot show a 1 ms/s budget in 10 s.
- Threads are named by the windows they own or by their start function (PDB through dbghelp). `--breakdown` repeats the game run with one source switched off at a time.
- Core config: windows, panel, tray, launcher; `hideTaskbar=1`, `takeover=1`, all six tray indicators, `modifier=win`, `palette=material`.
- Not covered by the harness (real desktop only): the toast poller (`wpndatabase.db`), a real game's own window events. Ask the owner for the live check.

## What was running (HEAD a201b5d, game in front, quiet machine, 10 s)
| Source | ms/s before | ms/s after | Change |
|---|---|---|---|
| D3D11 devices of panel/tray/launcher: three NVIDIA driver worker threads, ~0.75 each, busy even when nothing is drawn (an empty program with 3 devices shows the same 2.15 ms/s; 0 after releasing them) | ~2.2 | ~0.6 (one thread, launcher side, not yet found) | `render::park()` on `EV_GAME` |
| Wallpaper-seed timer 5 (`palette=material`, every 3 s) | ~1.4 | 0 | skipped in game, once after |
| Win-chord and Start-menu hook threads (1 s poll, each opened the foreground process) | ~0.3 | ~0.07 | poll 3 s, answer cached 5 s |
| Taskbar conceal (core timer 3, 1 s) | ~0.2 | 0 | skipped in game |
| Tray indicators (timer 1 s: layout, network, battery, sound) | ~0.1-0.3 | 0 | timer stopped |
| Panel work-area check (5 s), clock repaint, wallpaper layer keep-alive (2 s, process snapshot) | small | 0 | skipped / paused |
| Refresh traffic (`EV_REFRESH` from WinEvents, shell hook, `WM_SETTINGCHANGE`) in the controller, tiling, panel, tray | rest of the UI thread | held back | hooks taken off, refresh held, one full refresh on return |
| Toast poller: 100 ms SQLite poll plus two INI reads per round | not measured here | 2 s poll in game, INI read every 2 s | toasts wait in the queue (newest 5) |
| Keyboard hook | 0 in game (already removed from the chain) | 0 | outside the game: <0.01 us per key that is no chord (was a four-call modifier read per key) |
| Whole process, quiet machine | 5.2 | not measured (see below) | |

Quiet-machine breakdown of the before run (game in front, total ms/s): all 5.2; `hideTaskbar=0` 4.97; no indicators 5.07; `palette=custom` 3.79;
`modifier=ctrlalt` 4.63; no launcher 4.40; no tiling module 4.96; no tray module 4.16; tiling module only (no Direct2D at all) 2.1.

## Numbers measured side by side later (same minute, same machine, disturbed)
After the first runs the machine was no longer quiet: Dota 2 was running and something broadcast `WM_SETTINGCHANGE` about 15 times a second
(177 in the 12 s watched; every window of the core gets each one). All figures of this table were taken like that, before and after in turn:

| Run | before (HEAD + test seam) | after |
|---|---|---|
| no game, whole process | 54-57 ms/s | 51-55 ms/s (unchanged, as required) |
| game in front, whole process | 19.2-20.0 | 2.5-2.6 |
| game in front, tiling module only | 8.6 | 1.3 |
| game in front, no tray module | 13.8 | 2.7 |
| game in front, no launcher | 17.1 | 2.4 |

The step 19 -> 6.3 was the park/hold-back work, 6.3 -> 2.5 came from ignoring the settings storm while a game is in front (core, tray,
tiling sink). The no-game cost of 50+ ms/s is in both builds: the storm makes the panel redraw; it was not touched.

## Result and what is left
- Not reached: the 1 ms/s on this disturbed machine (2.5 ms/s, of which the UI thread 1.8: it still has to receive the broadcast storm; one
  driver thread ~0.6). On the quiet machine the extrapolation is about 1 ms/s, but no quiet run of the new build was possible: **not verified**.
- The enforced limit in the test is 3 ms/s (HEAD is 5 and more, 19 here); the 1 ms/s stays the target. Tighten it when a quiet run proves it.
- One driver thread survives `park()` and disappears with `modules/launcher=0`. All three `Device`s report zero outside references, so a window
  render target (`HwndTarget`) or a cache in the launcher is the likely holder. Found 22.10.2026, see below.

## The surviving driver thread (22.10.2026)
The launcher window draws through `render::HwndTarget` (`D2D1_RENDER_TARGET_TYPE_DEFAULT`). Direct2D gives such a target a Direct3D device of
its own and keeps it in the factory, not in the target: `park()` released the target, the module's `Device` reported zero references, and the
device with its NVIDIA worker thread (`NVDEV_Thunk`, 0.6-1.2 ms/s) stayed until the factory went. Panel and tray draw only on composition
surfaces of their own `Device`, which is why the thread followed the launcher alone. `park()` now also releases the factory of a module that
made a window target (nothing keeps factory objects between paints; the next paint creates a new one).

Same machine, same minutes, old and new launcher/panel/tray DLLs in turn (`game-idle-tests.exe --report`, 10 s, Wallpaper Engine running):

| Run | no game | game in front |
|---|---|---|
| before (eac3164) | 5.1-5.8 ms/s | 1.69-1.77 ms/s |
| after | 5.5-5.6 ms/s | 0.74-0.82 ms/s, no driver thread in the table |

With the game in front what is left is the UI thread (~0.2) and small pool/hook threads: the 1 ms/s target is met on a quiet machine.
The failing runs of 22.10 morning (3.1-3.8 ms/s, eac3164 and f8443fa alike) were the same driver thread plus a busier machine (no game
10-11 ms/s then). The enforced limit stays 3 ms/s on purpose: this PC runs a live wallpaper and other agents' suites, and each surviving device
costs about 1 ms/s, so a regression of that kind still crosses it.
- Several monitors: the sleep applies only with one monitor (`SM_CMONITORS == 1`), because the panel of the other monitor has to stay alive.
  A per-monitor sleep is the follow-up.
- Real game: the live check (Dota, Alt+Tab back and forth, panel and tray come back, toasts queued meanwhile appear) is for the owner.
