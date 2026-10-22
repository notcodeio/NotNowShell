param([string]$BuildDirectory = 'build')
# Prepares the Steam depot content folder (dist\steam\content).
# The logon-shell entry point and developer scripts are intentionally excluded:
# the first Steam release runs Shellarchy next to Explorer; hot swap is an experimental launch option.
$ErrorActionPreference = 'Stop'
$content = Join-Path $PSScriptRoot 'dist\steam\content'
if (Test-Path -LiteralPath $content) { Remove-Item -LiteralPath $content -Recurse -Force }
New-Item -ItemType Directory -Force -Path (Join-Path $content 'themes') | Out-Null
foreach ($file in @('Shellarchy.exe', 'ShellarchyFiles.exe', 'ShellarchyControl.exe','ShellarchyMixer.exe', 'ShellarchyApps.exe','ShellarchyIndex.exe','ShellarchyQuick.exe','ShellarchyOverview.exe','ShellarchyClip.exe','ShellarchyRun.exe','ShellarchySystem.exe','ShellarchySnip.exe','ShellarchyPeek.exe','ShellarchyOnboarding.exe',
                    'windows.dll', 'panel.dll', 'launcher.dll', 'tray.dll')) {
    $source = Join-Path $PSScriptRoot "$BuildDirectory\$file"
    if (!(Test-Path -LiteralPath $source)) { throw "Build first: missing $file" }
    Copy-Item -LiteralPath $source -Destination (Join-Path $content $file) -Force
}
# Shipped defaults only seed %APPDATA%\Shellarchy\shellarchy.ini (--user-config); Steam may overwrite this file.
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'assets\onboarding') -Destination $content -Recurse -Force
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'config\shellarchy.ini') -Destination (Join-Path $content 'shellarchy.ini') -Force
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'config\shellarchy.ini') -Destination (Join-Path $content 'shellarchy.example.ini') -Force
Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot 'config\themes') -Filter '*.ini' |
    Copy-Item -Destination (Join-Path $content 'themes') -Force
$size = (Get-ChildItem -LiteralPath $content -Recurse -File | Measure-Object Length -Sum).Sum
Write-Host ("Steam content: {0} ({1:N1} MB)" -f $content, ($size / 1MB))
