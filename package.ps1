param([string]$BuildDirectory='build')
$ErrorActionPreference = 'Stop'
$dist = Join-Path $PSScriptRoot 'dist'
$package = Join-Path $dist 'Shellarchy'
# Start empty: files left by an earlier package (a removed module, a log of a run from dist) must not ship again.
if (Test-Path -LiteralPath $package) { Remove-Item -LiteralPath $package -Recurse -Force }
New-Item -ItemType Directory -Force -Path (Join-Path $package 'build'), (Join-Path $package 'config\themes'), (Join-Path $package 'docs') | Out-Null
foreach ($file in @('ShellarchySession.exe','Shellarchy.exe','ShellarchyFiles.exe','ShellarchyControl.exe','ShellarchyMixer.exe','ShellarchyApps.exe','ShellarchyIndex.exe','ShellarchyQuick.exe','ShellarchyOverview.exe','ShellarchyClip.exe','ShellarchyRun.exe','ShellarchySystem.exe','ShellarchySnip.exe','ShellarchyPeek.exe','ShellarchyOnboarding.exe','windows.dll','panel.dll','launcher.dll','tray.dll')) {
    $source = Join-Path $PSScriptRoot "$BuildDirectory\$file"
    if (!(Test-Path -LiteralPath $source)) { throw "Build first: missing $file" }
    Copy-Item -LiteralPath $source -Destination (Join-Path $package "build\$file") -Force
}
# A distributable always starts from the published defaults, not local test settings.
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'assets\onboarding') -Destination (Join-Path $package 'build') -Recurse -Force
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'config\shellarchy.ini') -Destination (Join-Path $package 'build\shellarchy.ini') -Force
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'config\shellarchy.ini') -Destination (Join-Path $package 'build\shellarchy.example.ini') -Force
foreach ($file in @('README.md','ROADMAP.md','start-preview.ps1','start-hot-swap.ps1','shell.ps1','check-logon.ps1','measure.ps1','measure-system.ps1','compare-reports.ps1','optimize-windows.ps1')) {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot $file) -Destination $package -Force
}
New-Item -ItemType Directory -Force -Path (Join-Path $package 'build\themes') | Out-Null
Copy-Item (Join-Path $PSScriptRoot 'config\themes\*') -Destination (Join-Path $package 'build\themes') -Recurse -Force
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'docs\BRAND-MIGRATION.md') -Destination (Join-Path $package 'docs') -Force
Compress-Archive -LiteralPath $package -DestinationPath (Join-Path $dist 'Shellarchy-portable-x64.zip') -Force
Write-Host (Join-Path $dist 'Shellarchy-portable-x64.zip')
