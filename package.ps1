param([string]$BuildDirectory='build')
$ErrorActionPreference = 'Stop'
$dist = Join-Path $PSScriptRoot 'dist'
$package = Join-Path $dist 'NotNow'
# Start empty: files left by an earlier package (a removed module, a log of a run from dist) must not ship again.
if (Test-Path -LiteralPath $package) { Remove-Item -LiteralPath $package -Recurse -Force }
New-Item -ItemType Directory -Force -Path (Join-Path $package 'build'), (Join-Path $package 'config\themes'), (Join-Path $package 'docs') | Out-Null
$core = @('NotNowSession.exe','NotNow.exe','NotNowControl.exe','NotNowMixer.exe','NotNowApps.exe','NotNowIndex.exe','NotNowQuick.exe','NotNowClip.exe', 'NotNowPhone.exe', 'NotNowShelf.exe','NotNowAgent.exe','NotNowAgents.exe','NotNowKeys.exe','NotNowOnboarding.exe','windows.dll','panel.dll','launcher.dll','tray.dll')
foreach ($file in $core) {
    $source = Join-Path $PSScriptRoot "$BuildDirectory\$file"
    if (!(Test-Path -LiteralPath $source)) { throw "Build first: missing $file" }
    Copy-Item -LiteralPath $source -Destination (Join-Path $package "build\$file") -Force
}
$apkSource = Join-Path $PSScriptRoot "$BuildDirectory\NotNowPhone.apk"
if (Test-Path -LiteralPath $apkSource) {
    Copy-Item -LiteralPath $apkSource -Destination (Join-Path $package 'build\NotNowPhone.apk') -Force
} else {
    Write-Warning 'NotNowPhone.apk skipped (run dev/build-android.ps1 when the Android SDK is installed; CI release builds include it).'
}
# A distributable always starts from the published defaults, not local test settings.
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'assets\onboarding') -Destination (Join-Path $package 'build') -Recurse -Force
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'config\notnow.ini') -Destination (Join-Path $package 'build\notnow.ini') -Force
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'config\notnow.ini') -Destination (Join-Path $package 'build\notnow.example.ini') -Force
# Testers get no scripts that change the logon shell or the system (shell.ps1, start-hot-swap.ps1, optimize-windows.ps1): only the notes and the licences.
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'docs\TESTERS.txt') -Destination (Join-Path $package 'README-TEST.txt') -Force
$licenses = Join-Path $package 'licenses'
New-Item -ItemType Directory -Force -Path $licenses | Out-Null
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'docs\THIRD-PARTY.md') -Destination $licenses -Force
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'LICENSE.txt') -Destination $licenses -Force
New-Item -ItemType Directory -Force -Path (Join-Path $package 'build\themes'), (Join-Path $package 'build\lang') | Out-Null
Copy-Item (Join-Path $PSScriptRoot 'config\themes\*') -Destination (Join-Path $package 'build\themes') -Recurse -Force
Copy-Item (Join-Path $PSScriptRoot 'lang\*.txt') -Destination (Join-Path $package 'build\lang') -Force
Compress-Archive -LiteralPath $package -DestinationPath (Join-Path $dist 'NotNow-portable-x64.zip') -Force
Write-Host (Join-Path $dist 'NotNow-portable-x64.zip')
