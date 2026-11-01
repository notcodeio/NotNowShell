@echo off
rem Emergency way back to Explorer (also the panel menu item): restore-explorer.ps1 puts explorer.exe back into the sign-in
rem setting (admin rights in a visible window), closes NotNow, brings Explorer up with its desktop and unhides the taskbar.
rem Log: %LOCALAPPDATA%\NotNow\restore-explorer.log
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0restore-explorer.ps1"
