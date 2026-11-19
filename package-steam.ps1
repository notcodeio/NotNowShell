param([string]$BuildDirectory = 'build', [string]$AppId = '0000000', [string]$DepotId = '0000001')
# Prepares the Steam depot content folder (dist\steam\content).
# The logon-shell entry point and developer scripts are intentionally excluded:
# the first Steam release runs NotNow next to Explorer; hot swap is an experimental launch option.
$ErrorActionPreference = 'Stop'
$content = Join-Path $PSScriptRoot 'dist\steam\content'
$packageRoot = [IO.Path]::GetFullPath($PSScriptRoot).TrimEnd('\') + '\'
if (![IO.Path]::GetFullPath($content).StartsWith($packageRoot,[StringComparison]::OrdinalIgnoreCase)) {throw 'Unexpected package target'}
foreach ($part in @('dist','dist\steam','dist\steam\content')) {
    $path = Join-Path $PSScriptRoot $part
    if ((Test-Path -LiteralPath $path) -and ((Get-Item -LiteralPath $path).Attributes -band [IO.FileAttributes]::ReparsePoint)) {throw 'Package target is a reparse point'}
}
if (Test-Path -LiteralPath $content) { Remove-Item -LiteralPath $content -Recurse -Force }
New-Item -ItemType Directory -Force -Path (Join-Path $content 'themes') | Out-Null
foreach ($file in @('NotNow.exe', 'NotNowControl.exe','NotNowMixer.exe', 'NotNowApps.exe','NotNowIndex.exe','NotNowQuick.exe','NotNowOverview.exe','NotNowClip.exe', 'NotNowPhone.exe', 'NotNowPhone.apk','NotNowShelf.exe','NotNowAgent.exe','NotNowAgents.exe','NotNowKeys.exe','NotNowSnip.exe','NotNowPeek.exe','NotNowOnboarding.exe',
                    'windows.dll', 'panel.dll', 'launcher.dll', 'tray.dll')) {
    $source = if ([IO.Path]::IsPathRooted($BuildDirectory)) { Join-Path $BuildDirectory $file } else { Join-Path $PSScriptRoot "$BuildDirectory\$file" }
    if (!(Test-Path -LiteralPath $source)) { throw "Build first: missing $file" }
    Copy-Item -LiteralPath $source -Destination (Join-Path $content $file) -Force
}
# Shipped defaults only seed %APPDATA%\NotNow\notnow.ini (--user-config); Steam may overwrite this file.
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'assets\onboarding') -Destination $content -Recurse -Force
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'config\notnow.ini') -Destination (Join-Path $content 'notnow.ini') -Force
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'config\notnow.ini') -Destination (Join-Path $content 'notnow.example.ini') -Force
# Marks the packaged install: NotNow.exe started without options uses %APPDATA%\NotNow (src/paths.hpp packagedInstall).
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'config\notnow.package') -Destination (Join-Path $content 'notnow.package') -Force
Copy-Item (Join-Path $PSScriptRoot 'config\themes\*') -Destination (Join-Path $content 'themes') -Recurse -Force
New-Item -ItemType Directory -Force -Path (Join-Path $content 'lang') | Out-Null
Copy-Item (Join-Path $PSScriptRoot 'lang\*') -Destination (Join-Path $content 'lang') -Recurse -Force
# Steam deletes the folder on uninstall and runs nothing of ours unless the installscript says so (Steamworks:
# Installation -> General -> Installscript = installscript.vdf). --uninstall-cleanup gives back the taskbar/work area/Snap
# after a crashed run, removes the sign-in entry and the default-terminal keys (src/main.cpp).
$installScript = @'
"InstallScript"
{
	"Run Process On Uninstall"
	{
		"NotNow Shell cleanup"
		{
			"process 1"		"%INSTALLDIR%\\NotNow.exe"
			"command 1"		"--uninstall-cleanup"
		}
	}
}
'@
[IO.File]::WriteAllText((Join-Path $content 'installscript.vdf'), $installScript, (New-Object Text.UTF8Encoding($false)))
# Third-party licenses (BSD/Apache/zlib require the notice with a binary release): docs\THIRD-PARTY.md lists what is where.
$licenses = Join-Path $content 'licenses'
New-Item -ItemType Directory -Force -Path $licenses | Out-Null
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'docs\THIRD-PARTY.md') -Destination $licenses -Force
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'LICENSE.txt') -Destination $licenses -Force # NotNow Shell itself: all rights reserved
Copy-Item (Join-Path $PSScriptRoot 'docs\licenses\*.txt') -Destination $licenses -Force # compiler runtime notices (mingw-w64 requires it)
$size = (Get-ChildItem -LiteralPath $content -Recurse -File | Measure-Object Length -Sum).Sum
Write-Host ("Steam content: {0} ({1:N1} MB)" -f $content, ($size / 1MB))
# Upload scripts for steamcmd (Steamworks SDK): from dist/steam run "run_app_build scripts/app_build.vdf".
# The IDs are placeholders until the Steamworks app exists (owner, 5.11.2026: test build without an account).
$scripts = Join-Path $PSScriptRoot 'dist\steam\scripts'
New-Item -ItemType Directory -Force -Path $scripts | Out-Null
$app = @"
"AppBuild"
{
	"AppID" "$AppId"
	"Desc" "NotNow Shell test build"
	"ContentRoot" "..\content\"
	"BuildOutput" "..\output\"
	"Depots"
	{
		"$DepotId" "depot_build.vdf"
	}
}
"@
$depot = @"
"DepotBuildConfig"
{
	"DepotID" "$DepotId"
	"FileMapping"
	{
		"LocalPath" "*"
		"DepotPath" "."
		"recursive" "1"
	}
	"FileExclusion" "*.pdb"
}
"@
[IO.File]::WriteAllText((Join-Path $scripts 'app_build.vdf'), $app, (New-Object Text.UTF8Encoding($false)))
[IO.File]::WriteAllText((Join-Path $scripts 'depot_build.vdf'), $depot, (New-Object Text.UTF8Encoding($false)))
Write-Host ("Steam scripts: {0} (AppID {1}, DepotID {2})" -f $scripts, $AppId, $DepotId)
