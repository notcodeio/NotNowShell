# Microsoft Store package (MSIX): build, identity, what to check

Short working notes for the team. Submission texts and answers live in `docs/store/` (`submission.md`, listings, privacy policy).

## Build
- `./build.ps1` first (the package takes the programs from `build/`), then `./package-msix.ps1 -Store` → `dist/NotNowShell-x64-store.msix`.
  Needs the Windows SDK (`makeappx.exe`). The Store signs the package on upload; the file is not signed here.
- Without `-Store` the script builds a package with a placeholder identity (`NotNow.NotNowShell.Dev`, `CN=NotNowDev`) for a local check
  only: sign it yourself and install it for testing.
- The version comes from `src/version.hpp` (major.minor.build.0).

## Identity (Partner Center > Product identity)
- Product "NotNow Shell", Store ID `9NJM75WF4LQM`, package name `NotNow.NotNowShell`, PFN `NotNow.NotNowShell_n8qzvpev0sh7j`,
  publisher `CN=DC3C893C-F32A-419E-99A3-AE6DB0F90B25`, display name `NotNow`. These are set by `-Store` in `package-msix.ps1`.
- Manifest: `packaging/msix/AppxManifest.xml` (capability `runFullTrust`, StartupTask `NotNowShellStartup`, execution alias `notnow-agent.exe`).
- Elevation / `uiAccess`: `assets/icons/app.manifest` stays `level="asInvoker" uiAccess="false"`. Windows limits `uiAccess="true"` to Authenticode-signed executables installed under `Program Files` / `System32` and Microsoft Store MSIX (`Windows.FullTrustApplication` in `WindowsApps`) does not permit arbitrary `uiAccess` elevation, so elevated windows remain unmanaged by UIPI and are marked with an Administrator indicator on the panel.

## What is different in an installed package
- The program folder (`C:\Program Files\WindowsApps\...`) is read-only and changes with every update: settings live in `%APPDATA%\NotNow`
  (the core starts with `--user-config`; a hand start of a helper without `--config` uses the same file).
- Writes to `%APPDATA%` / `%LOCALAPPDATA%` are redirected by Windows into `%LOCALAPPDATA%\Packages\<family>\LocalCache` (`store_package.hpp`).
- Start with Windows is the package StartupTask, not the Run key: switched in the wizard, in NotNow settings, or by the user in
  Windows Settings > Apps > Startup.
- AI agent hooks (Claude Code, Codex, Antigravity) point to the alias `%LOCALAPPDATA%\Microsoft\WindowsApps\notnow-agent.exe`.
- Uninstall does not run our code: the hooks stay in the agent's settings file and the alias disappears. The agent card therefore
  says "Before uninstalling NotNow, press Remove" (agents card, `agents_card.cpp`); a leftover hook is a harmless failed command.

## Check on an installed package (not from `build/`)
1. Install the package, start from the Start menu: the panel appears, the Windows taskbar is replaced, Ctrl+Alt+Shift+Esc gives it back.
2. Settings are saved and survive a restart (`%APPDATA%\NotNow\notnow.ini`), also after the package is updated.
3. Start with Windows: switch on in the wizard/settings, sign out and in; switch off in Windows Settings > Apps > Startup and look at NotNow settings.
4. Connect an agent in the agent card, start a session: the island shows it; press Remove and check the agent's settings file is clean.
5. Uninstall in Windows Settings > Apps: the taskbar is Windows' again, no NotNow process is left.
6. Smoothness on a 120/144 Hz monitor and on integrated graphics (release step, `docs/RELEASE-ORCHESTRATOR.md`).
