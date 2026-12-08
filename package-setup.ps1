param(
    [string]$BuildDirectory = 'build',
    [string]$Compiler = "$PSScriptRoot\tools\compiler\ziglang\zig.exe",
    [string]$Output = 'dist\NotNow-Setup-x64.exe'
)
# Builds the per-user installer (src/setup.cpp): the programs of $BuildDirectory, the shipped defaults, themes, the guide
# and the licences are packed into resource 100 of NotNowSetup ("NNPK" format, see setup.cpp). The same file list as
# package-steam.ps1: NotNowSession.exe (logon shell) and developer scripts are not shipped.
$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath($PSScriptRoot)
$build = if ([IO.Path]::IsPathRooted($BuildDirectory)) { $BuildDirectory } else { Join-Path $root $BuildDirectory }
$stage = Join-Path $root 'dist\setup-stage'
if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
New-Item -ItemType Directory -Force -Path $stage | Out-Null

$files = New-Object System.Collections.Generic.List[object] # @{ Name = relative name in the install folder; Path = source }
$setupBinaries = @('NotNow.exe', 'NotNowControl.exe', 'NotNowMixer.exe', 'NotNowApps.exe', 'NotNowIndex.exe', 'NotNowQuick.exe',
    'NotNowClip.exe', 'NotNowPhone.exe', 'NotNowShelf.exe', 'NotNowAgent.exe', 'NotNowAgents.exe', 'NotNowKeys.exe',
    'NotNowOnboarding.exe', 'windows.dll', 'panel.dll', 'launcher.dll', 'tray.dll')
foreach ($file in $setupBinaries) {
    $source = Join-Path $build $file
    if (!(Test-Path -LiteralPath $source)) { throw "Build first: missing $file" }
    $files.Add(@{ Name = $file; Path = $source })
}
$apk = Join-Path $build 'NotNowPhone.apk'
if (Test-Path -LiteralPath $apk) { $files.Add(@{ Name = 'NotNowPhone.apk'; Path = $apk }) }
else { Write-Warning 'NotNowPhone.apk omitted from the installer (build with dev/build-android.ps1 or use a CI release).' }
# notnow.ini next to the exe only seeds %APPDATA%\NotNow\notnow.ini on the first start (--user-config).
$files.Add(@{ Name = 'notnow.ini'; Path = (Join-Path $root 'config\notnow.ini') })
$files.Add(@{ Name = 'notnow.example.ini'; Path = (Join-Path $root 'config\notnow.ini') })
$files.Add(@{ Name = 'notnow.package'; Path = (Join-Path $root 'config\notnow.package') }) # started without options: %APPDATA% settings
$files.Add(@{ Name = 'licenses\THIRD-PARTY.md'; Path = (Join-Path $root 'docs\THIRD-PARTY.md') })
$files.Add(@{ Name = 'licenses\LICENSE.txt'; Path = (Join-Path $root 'LICENSE.txt') }) # MIT
foreach ($notice in Get-ChildItem -LiteralPath (Join-Path $root 'docs\licenses') -Filter '*.txt') { # compiler runtime notices
    $files.Add(@{ Name = (Join-Path 'licenses' $notice.Name); Path = $notice.FullName })
}
foreach ($folder in @(@{ From = 'assets\onboarding'; To = 'onboarding'; Filter = '*' }, @{ From = 'config\themes'; To = 'themes'; Filter = '*' }, @{ From = 'lang'; To = 'lang'; Filter = '*.txt' })) {
    $base = Join-Path $root $folder.From
    foreach ($item in Get-ChildItem -LiteralPath $base -Filter $folder.Filter -Recurse -File) {
        $relative = $item.FullName.Substring($base.Length).TrimStart('\')
        $files.Add(@{ Name = (Join-Path $folder.To $relative); Path = $item.FullName })
    }
}

$payload = Join-Path $stage 'payload.bin'
$stream = [IO.File]::Create($payload)
$writer = New-Object IO.BinaryWriter($stream)
$writer.Write([Text.Encoding]::ASCII.GetBytes('NNPK'))
$writer.Write([uint32]$files.Count)
$total = 0
foreach ($entry in $files) {
    $name = [Text.Encoding]::Unicode.GetBytes($entry.Name)
    $bytes = [IO.File]::ReadAllBytes($entry.Path)
    $writer.Write([uint32]($name.Length / 2))
    $writer.Write($name)
    $writer.Write([uint64]$bytes.Length)
    $writer.Write($bytes)
    $total += $bytes.Length
}
$writer.Close()

# The resource compiler takes names relative to the .rc file: everything it needs sits next to it.
Copy-Item -LiteralPath (Join-Path $root 'assets\icons\NotNow.ico') -Destination $stage
Copy-Item -LiteralPath (Join-Path $root 'assets\setup\setup.manifest') -Destination $stage
$rc = @('1 ICON "NotNow.ico"', '1 24 "setup.manifest"', '100 RCDATA "payload.bin"')
$rcFile = Join-Path $stage 'setup.rc'
[IO.File]::WriteAllLines($rcFile, $rc, (New-Object Text.UTF8Encoding($false)))

$target = Join-Path $root $Output
New-Item -ItemType Directory -Force -Path (Split-Path $target) | Out-Null
$common = @('-std=c++17', '-O2', '-Wall', '-Wextra', '-Wno-missing-field-initializers', '-DUNICODE', '-D_UNICODE', '-target', 'x86_64-windows-gnu', '-Wl,-s')
Push-Location $root
try {
    & $Compiler c++ @common src/setup.cpp $rcFile -o $target -municode '-Wl,--subsystem,windows' -luser32 -lshell32 -lole32 -lcomctl32 -luuid -ladvapi32
    if ($LASTEXITCODE) { throw 'Setup build failed' }
} finally { Pop-Location }
Remove-Item -LiteralPath $stage -Recurse -Force
Write-Host ("Setup: {0} ({1} files, {2:N1} MB of programs, installer {3:N1} MB)" -f $target, $files.Count, ($total / 1MB), ((Get-Item $target).Length / 1MB))
