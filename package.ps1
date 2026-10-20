param([string]$BuildDirectory='build')
$ErrorActionPreference = 'Stop'
$dist = Join-Path $PSScriptRoot 'dist'
$package = Join-Path $dist 'AetherUI'
# Start empty: files left by an earlier package (a removed module, a log of a run from dist) must not ship again.
if (Test-Path -LiteralPath $package) { Remove-Item -LiteralPath $package -Recurse -Force }
New-Item -ItemType Directory -Force -Path (Join-Path $package 'build'), (Join-Path $package 'config\themes') | Out-Null
foreach ($file in @('AetherUISession.exe','AetherUI.exe','AetherUIFiles.exe','AetherUIControl.exe','AetherUIMixer.exe','AetherUIApps.exe','AetherUIIndex.exe','AetherUIQuick.exe','AetherUIOverview.exe','AetherUIClip.exe','windows.dll','panel.dll','launcher.dll','tray.dll')) {
    $source = Join-Path $PSScriptRoot "$BuildDirectory\$file"
    if (!(Test-Path -LiteralPath $source)) { throw "Build first: missing $file" }
    Copy-Item -LiteralPath $source -Destination (Join-Path $package "build\$file") -Force
}
# A distributable always starts from the published defaults, not local test settings.
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'config\aetherui.ini') -Destination (Join-Path $package 'build\aetherui.ini') -Force
foreach ($file in @('README.md','ROADMAP.md','start-preview.ps1','start-hot-swap.ps1','shell.ps1','check-logon.ps1','measure.ps1','measure-system.ps1','compare-reports.ps1','optimize-windows.ps1')) {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot $file) -Destination $package -Force
}
Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot 'config\themes') -Filter '*.ini' | Copy-Item -Destination (Join-Path $package 'config\themes') -Force
Compress-Archive -LiteralPath $package -DestinationPath (Join-Path $dist 'AetherUI-portable-x64.zip') -Force
Write-Host (Join-Path $dist 'AetherUI-portable-x64.zip')
