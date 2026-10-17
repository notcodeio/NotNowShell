$ws = New-Object -ComObject WScript.Shell
Start-Sleep -Milliseconds 300
$ws.SendKeys('{DOWN}{DOWN}{DOWN}{RIGHT}{DOWN}')
