param([string]$BuildDirectory = 'build')
# Prepares the Steam depot content folder (dist\steam\content).
# The logon-shell entry point and developer scripts are intentionally excluded:
# the first Steam release runs Shellarchy next to Explorer; hot swap is an experimental launch option.
$ErrorActionPreference = 'Stop'
$zueciNotice = Join-Path $PSScriptRoot 'docs\licenses\libzueci-NOTICE.txt'
if (!(Test-Path -LiteralPath $zueciNotice -PathType Leaf) -or (Get-Item -LiteralPath $zueciNotice).Length -eq 0) { throw 'libzueci notice missing' }
$content = Join-Path $PSScriptRoot 'dist\steam\content'
$packageRoot = [IO.Path]::GetFullPath($PSScriptRoot).TrimEnd('\') + '\'
if (![IO.Path]::GetFullPath($content).StartsWith($packageRoot,[StringComparison]::OrdinalIgnoreCase)) {throw 'Unexpected package target'}
foreach ($part in @('dist','dist\steam','dist\steam\content')) {
    $path = Join-Path $PSScriptRoot $part
    if ((Test-Path -LiteralPath $path) -and ((Get-Item -LiteralPath $path).Attributes -band [IO.FileAttributes]::ReparsePoint)) {throw 'Package target is a reparse point'}
}
if (Test-Path -LiteralPath $content) { Remove-Item -LiteralPath $content -Recurse -Force }
New-Item -ItemType Directory -Force -Path (Join-Path $content 'themes') | Out-Null
foreach ($file in @('Shellarchy.exe', 'ShellarchyFiles.exe', 'ShellarchyControl.exe','ShellarchyMixer.exe', 'ShellarchyApps.exe','ShellarchyIndex.exe','ShellarchyQuick.exe','ShellarchyOverview.exe','ShellarchyClip.exe','ShellarchyRun.exe','ShellarchyKeys.exe','ShellarchySystem.exe','ShellarchySnip.exe','NotNowTerminal.exe','ShellarchyPeek.exe','ShellarchyActions.exe','ShellarchyOnboarding.exe',
                    'windows.dll', 'panel.dll', 'launcher.dll', 'tray.dll')) {
    $source = Join-Path $PSScriptRoot "$BuildDirectory\$file"
    if (!(Test-Path -LiteralPath $source)) { throw "Build first: missing $file" }
    Copy-Item -LiteralPath $source -Destination (Join-Path $content $file) -Force
}
# Shipped defaults only seed %APPDATA%\Shellarchy\shellarchy.ini (--user-config); Steam may overwrite this file.
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'assets\onboarding') -Destination $content -Recurse -Force
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'config\shellarchy.ini') -Destination (Join-Path $content 'shellarchy.ini') -Force
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'config\shellarchy.ini') -Destination (Join-Path $content 'shellarchy.example.ini') -Force
Copy-Item (Join-Path $PSScriptRoot 'config\themes\*') -Destination (Join-Path $content 'themes') -Recurse -Force
# Third-party licenses (BSD/Apache/zlib require the notice with a binary release): docs\THIRD-PARTY.md lists what is where.
$licenses = Join-Path $content 'licenses'
New-Item -ItemType Directory -Force -Path $licenses | Out-Null
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'docs\THIRD-PARTY.md') -Destination $licenses -Force
Copy-Item -LiteralPath $zueciNotice -Destination $licenses -Force
foreach ($entry in @(@('libwebp', @('COPYING', 'PATENTS', 'AUTHORS')), @('qpdf', @('LICENSE.txt', 'NOTICE.md')), @('zlib', @('LICENSE')), @('zxing', @('LICENSE')))) {
    $target = Join-Path $licenses $entry[0]
    New-Item -ItemType Directory -Force -Path $target | Out-Null
    foreach ($name in $entry[1]) {
        $source = Join-Path $PSScriptRoot "third_party\$($entry[0])\$name"
        if (!(Test-Path -LiteralPath $source)) { throw "License text missing: $source" }
        Copy-Item -LiteralPath $source -Destination $target -Force
    }
}
$size = (Get-ChildItem -LiteralPath $content -Recurse -File | Measure-Object Length -Sum).Sum
Write-Host ("Steam content: {0} ({1:N1} MB)" -f $content, ($size / 1MB))
