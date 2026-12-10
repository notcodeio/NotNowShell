# Print window and workspace events, one JSON object per line, until Ctrl+C or NotNow quits.
#   powershell -File docs\examples\ipc-subscribe.ps1
$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = New-Object System.Text.UTF8Encoding $false
$exe = Join-Path (Join-Path (Join-Path $PSScriptRoot '..') '..') 'build\NotNow.exe'
if (!(Test-Path -LiteralPath $exe)) { throw "NotNow.exe was not found at $exe" }
& $exe msg subscribe window workspace
exit $LASTEXITCODE
