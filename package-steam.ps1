param([string]$BuildDirectory = 'build')
# Prepares the Steam depot content folder (dist\steam\content).
# The logon-shell entry point and developer scripts are intentionally excluded:
# the first Steam release runs AetherUI over the current session (hot swap).
$ErrorActionPreference = 'Stop'
$content = Join-Path $PSScriptRoot 'dist\steam\content'
if (Test-Path -LiteralPath $content) { Remove-Item -LiteralPath $content -Recurse -Force }
New-Item -ItemType Directory -Force -Path (Join-Path $content 'themes') | Out-Null
foreach ($file in @('AetherUI.exe', 'AetherUIFiles.exe', 'AetherUIControl.exe','AetherUIMixer.exe', 'AetherUIApps.exe','AetherUIIndex.exe','AetherUIQuick.exe','AetherUIOverview.exe','AetherUIClip.exe',
                    'windows.dll', 'panel.dll', 'launcher.dll', 'tray.dll')) {
    $source = Join-Path $PSScriptRoot "$BuildDirectory\$file"
    if (!(Test-Path -LiteralPath $source)) { throw "Build first: missing $file" }
    Copy-Item -LiteralPath $source -Destination (Join-Path $content $file) -Force
}
# Shipped defaults only seed %APPDATA%\AetherUI\aetherui.ini (--user-config); Steam may overwrite this file.
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'config\aetherui.ini') -Destination (Join-Path $content 'aetherui.ini') -Force
Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot 'config\themes') -Filter '*.ini' |
    Copy-Item -Destination (Join-Path $content 'themes') -Force
$size = (Get-ChildItem -LiteralPath $content -Recurse -File | Measure-Object Length -Sum).Sum
Write-Host ("Steam content: {0} ({1:N1} MB)" -f $content, ($size / 1MB))
