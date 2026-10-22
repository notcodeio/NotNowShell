param([string]$BuildDirectory='build')
$ErrorActionPreference='Stop'
$root=if([IO.Path]::IsPathRooted($BuildDirectory)){$BuildDirectory}else{Join-Path $PSScriptRoot $BuildDirectory}
$exe=Join-Path $root 'Shellarchy.exe'
$config=Join-Path $root 'shellarchy.ini'
foreach($file in @($exe,$config,(Join-Path $root 'windows.dll'),(Join-Path $root 'panel.dll'))){if(!(Test-Path -LiteralPath $file -PathType Leaf)){throw "Runtime file missing: $file"}}
Write-Host 'Starting hot swap. Explorer closes only after panel, tiling and recovery initialize.'
Write-Host 'Explorer folder windows in its process will close; save file operations first.'
Write-Host 'Emergency return: Ctrl+Alt+Shift+Escape (unless customized in your config).'
Start-Process -FilePath $exe -ArgumentList @('--hot-swap','--config',('"'+$config+'"')) -WorkingDirectory $root -WindowStyle Normal
