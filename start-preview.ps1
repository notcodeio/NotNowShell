param([switch]$Tiling,[switch]$ResetSettings,[string]$BuildDirectory='build')
$ErrorActionPreference = 'Stop'
$buildRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot $BuildDirectory))
$exe = Join-Path $buildRoot 'Shellarchy.exe'
if (!(Test-Path -LiteralPath $exe)) { throw 'Run ./build.ps1 first' }
$settings = Join-Path $buildRoot 'preview.ini'
# Preserve changes made through the preview's native settings window.
$source = if ((Test-Path -LiteralPath $settings) -and !$ResetSettings) { $settings } else { Join-Path $buildRoot 'shellarchy.ini' }
$text = Get-Content -LiteralPath $source -Raw
$tilingValue = if ($Tiling) { '1' } else { '0' }
if ($text -match '(?m)^tiling=\d+\s*$') { $text = $text -replace '(?m)^tiling=\d+\s*$', ('tiling=' + $tilingValue) }
elseif ($text -match '(?m)^\[windows\]\s*$') { $text = ([regex]'(?m)^\[windows\]\s*$').Replace($text, ('[windows]' + "`r`n" + 'tiling=' + $tilingValue), 1) }
else { $text += "`r`n[windows]`r`ntiling=$tilingValue`r`n" }
$text | Set-Content -LiteralPath $settings -Encoding Unicode
Start-Process -FilePath $exe -ArgumentList '--config', ('"' + $settings + '"') -WindowStyle Normal
