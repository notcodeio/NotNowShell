# Print the workspaces as JSON. Pass a number to switch there first.
#   powershell -File docs\examples\ipc-workspaces.ps1
#   powershell -File docs\examples\ipc-workspaces.ps1 3
$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = New-Object System.Text.UTF8Encoding $false
$exe = Join-Path (Join-Path (Join-Path $PSScriptRoot '..') '..') 'build\NotNow.exe'
if (!(Test-Path -LiteralPath $exe)) { throw "NotNow.exe was not found at $exe" }
if ($args.Count -ge 1) {
    & $exe msg workspace $args[0]
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
& $exe msg get_workspaces
exit $LASTEXITCODE
