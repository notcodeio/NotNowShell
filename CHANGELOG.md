# Changelog

## Unreleased

### IPC and script binds

- `NotNow.exe msg ...` talks to the running shell over a local named pipe (`\\.\pipe\NotNow.IPC`). Commands (`workspace`, `move`, `focus`, `layout`, `exec`, …) go through the same path as the hotkeys. Queries (`get_tree`, `get_windows`, `get_workspaces`, `get_monitors`, `get_binds`) return JSON. `subscribe` streams events (window, workspace, monitor, config, binding) so scripts do not have to poll.
- The pipe accepts only the current user and rejects remote clients.
- `[binds]` in the INI runs a program, or an IPC command when the value starts with `msg `, on a shortcut. A bind needs Win, Ctrl or Alt. Tap/hold dual-role keys are not part of this change.
- See [docs/IPC.md](docs/IPC.md) and the examples in `docs/examples/`.

## 0.0.1 (2026-12-08)

First public open-source release under [MIT](LICENSE.txt).

**NotNow Shell** is a native Windows x64 desktop shell (C++17 / Win32 / Direct2D): taskbar-style panel, fuzzy-search launcher, window tiling and workspaces, and tray support without relying on Explorer for those pieces. Default mode runs **alongside** Windows Explorer; hot-swap and logon-shell replacement are experimental.

See [README.md](README.md) for features, build instructions, and default hotkeys. Optional support: [donations in TON](docs/DONATIONS.md).