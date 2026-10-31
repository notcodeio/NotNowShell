param([string]$BuildDirectory='build')
$ErrorActionPreference = 'Stop'
$dist = Join-Path $PSScriptRoot 'dist'
$package = Join-Path $dist 'Shellarchy'
# Start empty: files left by an earlier package (a removed module, a log of a run from dist) must not ship again.
if (Test-Path -LiteralPath $package) { Remove-Item -LiteralPath $package -Recurse -Force }
New-Item -ItemType Directory -Force -Path (Join-Path $package 'build'), (Join-Path $package 'config\themes'), (Join-Path $package 'docs') | Out-Null
foreach ($file in @('ShellarchySession.exe','Shellarchy.exe','ShellarchyFiles.exe','ShellarchyControl.exe','ShellarchyMixer.exe','ShellarchyApps.exe','ShellarchyIndex.exe','ShellarchyQuick.exe','ShellarchyOverview.exe','ShellarchyClip.exe','ShellarchyRun.exe','ShellarchyKeys.exe','ShellarchySystem.exe','ShellarchySnip.exe','NotNowTerminal.exe','ShellarchyPeek.exe','ShellarchyActions.exe','ShellarchyOnboarding.exe','windows.dll','panel.dll','launcher.dll','tray.dll')) {
    $source = Join-Path $PSScriptRoot "$BuildDirectory\$file"
    if (!(Test-Path -LiteralPath $source)) { throw "Build first: missing $file" }
    Copy-Item -LiteralPath $source -Destination (Join-Path $package "build\$file") -Force
}
# A distributable always starts from the published defaults, not local test settings.
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'assets\onboarding') -Destination (Join-Path $package 'build') -Recurse -Force
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'config\shellarchy.ini') -Destination (Join-Path $package 'build\shellarchy.ini') -Force
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'config\shellarchy.ini') -Destination (Join-Path $package 'build\shellarchy.example.ini') -Force
# Testers get no scripts that change the logon shell or the system (shell.ps1, start-hot-swap.ps1, optimize-windows.ps1): only the notes and the licences.
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'docs\TESTERS.txt') -Destination (Join-Path $package 'README-TEST.txt') -Force
$licenses = Join-Path $package 'licenses'
New-Item -ItemType Directory -Force -Path $licenses | Out-Null
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'docs\THIRD-PARTY.md') -Destination $licenses -Force
foreach ($entry in @(@('libwebp', @('COPYING', 'PATENTS', 'AUTHORS')), @('qpdf', @('LICENSE.txt', 'NOTICE.md')), @('zlib', @('LICENSE')), @('zxing', @('LICENSE')))) {
    $target = Join-Path $licenses $entry[0]
    New-Item -ItemType Directory -Force -Path $target | Out-Null
    foreach ($name in $entry[1]) { Copy-Item -LiteralPath (Join-Path $PSScriptRoot "third_party\$($entry[0])\$name") -Destination $target -Force }
}
New-Item -ItemType Directory -Force -Path (Join-Path $package 'build\themes') | Out-Null
Copy-Item (Join-Path $PSScriptRoot 'config\themes\*') -Destination (Join-Path $package 'build\themes') -Recurse -Force
Compress-Archive -LiteralPath $package -DestinationPath (Join-Path $dist 'Shellarchy-portable-x64.zip') -Force
Write-Host (Join-Path $dist 'Shellarchy-portable-x64.zip')
