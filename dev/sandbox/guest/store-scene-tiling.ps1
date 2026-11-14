# Store screenshot scene: three PowerShell consoles tiled by NotNow (run inside the sandbox after NotNow.exe started).
. C:\guest\store-lib.ps1
(New-Object -ComObject Shell.Application).Windows() | ForEach-Object { $_.Quit() }
Get-Process powershell | Where-Object { $_.MainWindowHandle -ne 0 -and $_.Id -ne $PID } | Stop-Process -Force
Start-Sleep 2
New-Item -Path HKCU:\Console -Force | Out-Null
Set-ItemProperty HKCU:\Console FontSize 0x00100000 -Type DWord
Set-ItemProperty HKCU:\Console FaceName 'Cascadia Mono' -EA 0
Set-ItemProperty HKCU:\Console ScreenBufferSize 0x03e80078 -Type DWord
$a = @'
$Host.UI.RawUI.WindowTitle='Processes'; Get-Process | Sort-Object WorkingSet -Descending | Select-Object -First 12 Name,Id,@{n='MB';e={[int]($_.WorkingSet/1MB)}} | Format-Table -AutoSize
'@
$b = @'
$Host.UI.RawUI.WindowTitle='Windows folders'; Get-ChildItem C:\Windows -Directory | Select-Object -First 14 -ExpandProperty Name | Format-Wide -Column 2
'@
$c = @'
$Host.UI.RawUI.WindowTitle='Environment'; Get-ChildItem Env: | Where-Object Name -in 'OS','PROCESSOR_ARCHITECTURE','NUMBER_OF_PROCESSORS' | Format-Table -AutoSize
'@
foreach ($x in $a,$b,$c) { Start-Process powershell -ArgumentList '-NoExit','-Command',$x; Start-Sleep 3 }
