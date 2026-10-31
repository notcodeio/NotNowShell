@echo off
rem Gives the Windows desktop back to Explorer: undoes shell.ps1 Enable (takes effect at the next sign-in) and starts Explorer now if it is not running.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0shell.ps1" -Action Restore -Elevate
tasklist /FI "IMAGENAME eq explorer.exe" | find /I "explorer.exe" >nul || start "" explorer.exe
pause
