# Microsoft Store submission — NotNow Shell

Product: **NotNow Shell**, Store ID `9NJM75WF4LQM`, PFN `NotNow.NotNowShell_n8qzvpev0sh7j`.
Package: `./package-msix.ps1 -Store` → `dist/NotNowShell-x64-store.msix` (the Store signs it on upload).

## Pricing and availability
- Markets: all.
- Visibility: public.
- Price: $7.99 (USD base price, other markets auto-converted), free trial 7 days (decision 14.11.2026).

## Properties
- Category: Utilities & tools (subcategory: none).
- Privacy policy URL: https://marksheindes.github.io/notnow-privacy/
- Website: same URL (until there is a product site).
- Support contact: creonicmusic@gmail.com
- System requirements: Windows 11, x64, keyboard and mouse.
- Product declarations: tick "This app has been tested to meet accessibility guidelines" only after a check; leave "allows users to make purchases" off.

## Age ratings
Answers: `docs/store/age-rating-answers.md`.

## Store listing (en-us only, decision 14.11.2026)
Text: `docs/store/listing-en.md`. Screenshots: `docs/store/screenshots/` (01–06, 1920x1080, captions in its README).

## Restricted capability `runFullTrust` — justification (paste into the submission)
NotNow Shell is a desktop shell utility for Windows 11 that runs next to File Explorer. It draws its own taskbar,
system tray area and window tiling, which requires full-trust Win32 APIs that are not available to sandboxed apps:
reading and positioning other applications' top-level windows (EnumWindows, SetWindowPos), changing the work area
(SystemParametersInfo SPI_SETWORKAREA), hiding and restoring the Windows taskbar, registering global hotkeys and a
low-level keyboard hook for user-configured window shortcuts, and starting with the user at sign-in (StartupTask).
The app has no network code of its own (only the Store licence check through Windows.Services.Store), collects no data, and restores the Windows taskbar when it exits.

## Notes for certification (paste into "Notes for certification")
- After the first launch NotNow Shell replaces the Windows taskbar with its own panel.
  This is the intended behaviour. To return to the normal Windows taskbar: the panel menu → "Exit NotNow", or press
  Ctrl+Alt+Shift+Escape (emergency exit, works at any moment).
- Main features to test: the launcher (Win+Space or Win+R), window tiling (shortcuts are listed in the app's settings, Shortcuts page),
  the quick settings and volume on the panel, the AI agents icon (empty unless an AI coding tool such as Claude Code
  is installed).
- No account, sign-in or network connection is needed.
- The app is paid with a 7-day free trial; the licence is read through Windows.Services.Store (StoreContext.GetAppLicenseAsync).
