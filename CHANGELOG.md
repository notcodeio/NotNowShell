# Changelog

## Unreleased

### Added

- A theme can be made from the current wallpaper, or from any picture you pick. The colours are applied to the panel, the launcher, notifications and the window frame, checked for readable contrast, and saved as a normal theme (`from-wallpaper`) you can edit. "Follow the wallpaper" rebuilds it when the picture changes. Light or dark can follow the picture or be forced.
- Dragging a tiled or floating window shows where it will land, and letting go puts it there. The centre of another window swaps with it, an edge inserts beside it, and an empty monitor takes the window. Hold Ctrl to drop the window floating instead. While the window is in hand, Windows' "Snap windows" switch is paused so a snap layout does not take the drop; it is turned back on when you let go. Moving a window to another workspace is still Win+Shift+number.

## 0.0.1 (2026-12-08)

First public open-source release under [MIT](LICENSE.txt).

**NotNow Shell** is a native Windows x64 desktop shell (C++17 / Win32 / Direct2D): taskbar-style panel, fuzzy-search launcher, window tiling and workspaces, and tray support without relying on Explorer for those pieces. Default mode runs **alongside** Windows Explorer; hot-swap and logon-shell replacement are experimental.

See [README.md](README.md) for features, build instructions, and default hotkeys. Optional support: [donations in TON](docs/DONATIONS.md).