param(
    [string]$BuildDirectory = 'build',
    # From Partner Center > the app > Product management > Product identity (Package/Identity/Name, .../Publisher,
    # Package/Properties/PublisherDisplayName). The placeholders build a package for a local check only.
    [string]$IdentityName = 'NotNow.NotNowShell.Dev',
    [string]$Publisher = 'CN=NotNowDev',
    [string]$PublisherDisplayName = 'NotNow',
    [string]$Version = '',
    [string]$Output = 'dist\NotNowShell-x64.msix',
    # -Store: the real identity of the reserved product "NotNow Shell" (Store ID 9NJM75WF4LQM,
    # PFN NotNow.NotNowShell_n8qzvpev0sh7j). Only the Store can sign such a package; use it for the upload.
    [switch]$Store
)
if ($Store) {
    $IdentityName = 'NotNow.NotNowShell'
    $Publisher = 'CN=DC3C893C-F32A-419E-99A3-AE6DB0F90B25'
    $PublisherDisplayName = 'NotNow'
    if ($Output -eq 'dist\NotNowShell-x64.msix') { $Output = 'dist\NotNowShell-x64-store.msix' }
}
# Builds the Microsoft Store package (MSIX) from $BuildDirectory: the same programs and files as the installer
# (package-setup.ps1), plus packaging\msix (manifest and logos). The Store signs the package on upload, so it is not
# signed here. Needs the Windows SDK (makeappx.exe). See docs/STORE.md.
$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath($PSScriptRoot)
$build = if ([IO.Path]::IsPathRooted($BuildDirectory)) { $BuildDirectory } else { Join-Path $root $BuildDirectory }
$stage = Join-Path $root 'dist\msix-stage'
if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
New-Item -ItemType Directory -Force -Path $stage | Out-Null

if (!$Version) { # product::Version (src/version.hpp) as major.minor.build.0: the Store wants four parts and the last 0
    $line = Select-String -LiteralPath (Join-Path $root 'src\version.hpp') -Pattern 'Version\[\] = L"([0-9.]+)"'
    $parts = @($line.Matches[0].Groups[1].Value.Split('.')) + @('0', '0', '0')
    $Version = ($parts[0..2] -join '.') + '.0'
}

foreach ($file in @('NotNow.exe', 'NotNowControl.exe', 'NotNowMixer.exe', 'NotNowApps.exe', 'NotNowIndex.exe', 'NotNowQuick.exe',
                    'NotNowOverview.exe', 'NotNowClip.exe', 'NotNowPhone.exe', 'NotNowPhone.apk', 'NotNowShelf.exe', 'NotNowAgent.exe', 'NotNowAgents.exe', 'NotNowKeys.exe',
                    'NotNowSnip.exe', 'NotNowPeek.exe', 'NotNowOnboarding.exe', 'windows.dll', 'panel.dll', 'launcher.dll', 'tray.dll')) {
    $source = Join-Path $build $file
    if (!(Test-Path -LiteralPath $source)) { throw "Build first: missing $file" }
    Copy-Item -LiteralPath $source -Destination $stage
}
Copy-Item -LiteralPath (Join-Path $root 'config\notnow.ini') -Destination (Join-Path $stage 'notnow.ini')
Copy-Item -LiteralPath (Join-Path $root 'config\notnow.ini') -Destination (Join-Path $stage 'notnow.example.ini')
Copy-Item -LiteralPath (Join-Path $root 'config\notnow.package') -Destination $stage # started without options: %APPDATA% settings
New-Item -ItemType Directory -Force -Path (Join-Path $stage 'licenses') | Out-Null
Copy-Item -LiteralPath (Join-Path $root 'docs\THIRD-PARTY.md') -Destination (Join-Path $stage 'licenses')
Copy-Item -LiteralPath (Join-Path $root 'LICENSE.txt') -Destination (Join-Path $stage 'licenses')
Copy-Item -Path (Join-Path $root 'docs\licenses\*.txt') -Destination (Join-Path $stage 'licenses')
Copy-Item -LiteralPath (Join-Path $root 'assets\onboarding') -Destination (Join-Path $stage 'onboarding') -Recurse
Copy-Item -LiteralPath (Join-Path $root 'config\themes') -Destination (Join-Path $stage 'themes') -Recurse
New-Item -ItemType Directory -Force -Path (Join-Path $stage 'lang') | Out-Null
Copy-Item -Path (Join-Path $root 'lang\*.txt') -Destination (Join-Path $stage 'lang')
Copy-Item -LiteralPath (Join-Path $root 'packaging\msix\Assets') -Destination (Join-Path $stage 'Assets') -Recurse

$manifest = Get-Content -LiteralPath (Join-Path $root 'packaging\msix\AppxManifest.xml') -Raw -Encoding UTF8
$manifest = $manifest.Replace('$IdentityName$', $IdentityName).Replace('$Publisher$', [Security.SecurityElement]::Escape($Publisher)).
    Replace('$PublisherDisplayName$', [Security.SecurityElement]::Escape($PublisherDisplayName)).Replace('$Version$', $Version)
[IO.File]::WriteAllText((Join-Path $stage 'AppxManifest.xml'), $manifest, (New-Object Text.UTF8Encoding($false)))

$kits = 'C:\Program Files (x86)\Windows Kits\10\bin'
$makeappx = Get-ChildItem -LiteralPath $kits -Recurse -Filter makeappx.exe -ErrorAction SilentlyContinue | Where-Object { $_.FullName -like '*\x64\*' } |
    Sort-Object FullName -Descending | Select-Object -First 1
if (!$makeappx) { throw 'makeappx.exe not found: install the Windows SDK' }
$target = Join-Path $root $Output
New-Item -ItemType Directory -Force -Path (Split-Path $target) | Out-Null
& $makeappx.FullName pack /o /d $stage /p $target | Out-Null
if ($LASTEXITCODE) { throw "makeappx failed ($LASTEXITCODE)" }
Remove-Item -LiteralPath $stage -Recurse -Force
Write-Host ("MSIX: {0} ({1:N1} MB), identity {2}, publisher {3}, version {4}" -f $target, ((Get-Item $target).Length / 1MB), $IdentityName, $Publisher, $Version)
