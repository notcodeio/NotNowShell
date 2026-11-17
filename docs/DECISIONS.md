# Owner decisions — history

Dated decisions of the owner. The rules that follow from them are in `AGENTS.md`; this file keeps the reasons and dates.

## Product
- Product: NotNow Shell (family: NotNow Player, Terminal, Chat; exe names `NotNow*.exe`, ini `notnow.ini`, data folders `NotNow`). No old product names or migration from them live in the code: do not add any.
- Release target (13.11.2026): Microsoft Store first (MSIX, Partner Center product "NotNow Shell", Store ID 9NJM75WF4LQM). Steam later (`docs/STEAM.md`). Earlier plans for a Steam-first release are in `docs/history/`.
- Release = overlay next to Explorer (`NotNow.exe --user-config`); hot swap / logon shell is experimental and later. Explorer stays the default file manager.
- Onboarding: `NotNowOnboarding.exe` is a reference guide window built from source (`docs/ARCHITECTURE.md`, "Guide window"). No video for now; clips and repo/onboarding assets are recorded on a test stand, never the owner's screen (temporary screenshots for checking a change in chat are fine).
- Shortcuts (10.11.2026): default `[keys] modifier=win` (recommended, low-level hook); `winctrlalt` = Win+Ctrl+Alt without a hook is the alternative. No "soft" shell mode: the Windows taskbar, Snap and tray are always replaced. Superseded in part on 13.11.2026: the settings window gets switches to give back the Windows taskbar, to leave Windows Snap on, and to turn autostart on as well as off.
- Win+Shift+S / PrintScreen belong to Windows by default (3.11.2026): `[snip] hotkeys=1` (Keys page) hands them to `NotNowSnip.exe`. Clipboard history is off by default (`[clipboard] enabled=0`, switched on in the Laboratory page; with it on it takes Win+V, memory-only `persist=0`). Mod+R opens the launcher; the system-load tray meters are off by default and a click opens the Task Manager.
- Removed for v1 (3.11.2026): own desktop (`NotNowDesktop.exe`), the file-actions tool (`NotNowActions.exe` with PDF/ZIP/7z/OCR/QR/video, libwebp/qpdf/zlib/zxing), `NotNowRun.exe`, `NotNowSystem.exe`. Removed for v1 (10.11.2026): NotNow Files and NotNow Terminal; Explorer is the only file manager, the terminal button opens Windows Terminal / PowerShell. Git history keeps them.
- Licence (6.11.2026): commercial, all rights reserved (`LICENSE.txt`, About shows `© 2026 NotNow`); third-party notices in `docs/THIRD-PARTY.md` + `docs/licenses/` ship in `licenses/`. Windows 10: one notice per user, then runs (`src/windows_version.hpp`).
- Store (13.11.2026): settings are deleted with the app on uninstall (Store standard); a settings window replaces the settings inside the launcher; launcher search no longer lists Windows or NotNow settings; web search shows the engine name, engine chosen in settings (default Google).
- Attribution (13.11.2026): Claude is never named as an author or co-author in commits, PRs or published repos.
- Release 1.0 scope (13.11.2026): fix every item of `docs/qa/RELEASE-LIST.md` in "Ломается" and "Ведёт себя странно" (all efforts) plus visual/animation items of effort S; the rest moves to 1.1.
- AI agents privacy (13.11.2026): NotNow does not store or show the text of agent prompts or commands; the agents card shows only the state and the tool name (e.g. "Bash"). The privacy policy stays as written.
- Before 1.0 (14.11.2026): the panel gets a chamfered (slanted) corner shape as a choice next to rounded corners (idea seen in Ryoku, a GPL-3.0 Linux shell: only the idea is taken, no code or assets); the AI agents card gets a way to remove a finished session from the list. Store screenshots are made after these.
- Chamfered panel dropped (14.11.2026): built and shown live (first four small 45° corners, then a whole tab hanging from the screen edge with soft slanted ends, islands excluded); the owner compared it with the reference and decided to remove it entirely. It is not in 1.0; the panel keeps rounded corners only. The removal of finished agent sessions stays.
- Islands spread over the edge (14.11.2026, owner): already covered by panel zones (`panelZones`, 6b52433): in the panel editor every part, also in islands mode, is dragged into the left / middle / right third of the bar (top / middle / bottom on a side panel), the middle zone stays centred, the default reproduces the classic bar. Nothing new was built; the guide's panel page now says how to do it.
- Store materials in English only (14.11.2026): Store screenshots show the English UI; the Store listing is submitted in English only (the Russian listing text stays in `docs/store/` unused for now). The app itself still follows the Windows language.
- Store price (14.11.2026): paid with a free trial: $7.99 (owner chose it in Partner Center), 7-day free trial (Partner Center can change the price later). When the Store trial has run out, NotNow asks to buy and does not run; builds outside the Store (setup, dev package) are not limited.
- Store submission on hold (14.11.2026): the paid release waits until the owner has a way to receive Microsoft payouts (Russian bank and PayPal accounts are likely not accepted). The Partner Center draft stays saved; before submitting, replace its package with the newest `dist/NotNowShell-x64-store.msix`.
- Work while the Store waits (17.11.2026): finish 1.0 (red tests, two-monitor problems) and also take the 1.1 small items of `docs/qa/RELEASE-LIST.md`; no submission work until payouts work.
- Themes in other languages (17.11.2026): theme names stay as they are (proper names), the one-line descriptions are translated.
- Switching workspaces (17.11.2026): the windows of the old workspace fade out quickly instead of vanishing in the first frame; instant with reduced motion.
- Panel menu (17.11.2026): one "Settings and help" entry instead of separate settings / guide entries.
- A fullscreen game on one of two monitors (17.11.2026): the panel of that monitor never shows over it, whichever monitor has the focus.
- AI agents window (17.11.2026): rebuilt after `docs/qa/agents-redesign.md`: two pages, "Sessions" and "Connections"; connecting asks once (switch → what file gets which commands, a backup is kept → Connect); a live "last signal" status and "Test connection". No Gemini CLI. Nothing is connected by default: a new user connects agents on the Connections page (it opens first while none is connected). On the owner's PC only Claude Code is connected. "Your own agent" stays in a folded developer block with an explicit Copy button; the per-agent panel icon (pin) becomes a checkbox inside the agent's tile.
- File shelf (17.11.2026): an ordinary panel icon, always shown while the shelf is on (count badge when files lie on it); files can be dropped on the icon itself; the hidden strip at the screen edge stays as a shortcut. Off by default (`[shelf] enabled=0`); the panel editor and the guide say it exists.

## Work and testing
- Work directly on `main`. Build and test directly in `build/` (7.11.2026: no scratch copies; a copy under `%TEMP%` only in an emergency, e.g. the running shell blocks the build).
- The agent may test on the owner's real desktop, also elevated, without asking (20.10.2026).
- Test budget (7.11.2026, 23.10.2026): only the suites a change touches; no re-runs of green suites; no repeats to prove a flake; the clipboard suite is not run any more and no UAC (`-ElevateClipboardTests` never).
- A running owner's NotNow that blocks the build may be closed by the agent without asking and started again afterwards (7.11.2026).
- Commit yourself when everything works; never push (7.11.2026).
- Docs dated before 22.10.2026 are history; old measurements do not certify the new build.
- 19.10.2026: synthetic keys sent to the owner's desktop changed Claude Desktop settings — hence the ban on SendKeys/keybd_event.
