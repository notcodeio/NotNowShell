# LogonCommand of NotNowQA-direct.wsb: copy the build folder, then run commands that the host drops into C:\results\cmd (same loop as logon.ps1).
$ErrorActionPreference = 'Continue'
New-Item -ItemType Directory -Force -Path C:\results\cmd | Out-Null
Copy-Item C:\app C:\nn -Recurse -Force
'INSTALLED' | Out-File C:\results\installed.flag
while ($true) {
    foreach ($f in Get-ChildItem C:\results\cmd -Filter *.ps1 -ErrorAction SilentlyContinue | Where-Object { $_.Name -notlike '*.run.ps1' } | Sort-Object Name) {
        $out = $f.FullName -replace '\.ps1$', '.out.txt'
        $run = $f.FullName -replace '\.ps1$', '.run.ps1'
        Move-Item $f.FullName $run -Force
        $p = Start-Process powershell -ArgumentList '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $run -WindowStyle Hidden -PassThru -RedirectStandardOutput $out -RedirectStandardError ($out -replace '\.out\.txt$', '.err.txt')
        if (!$p.WaitForExit(180000)) { $p.Kill(); 'TIMEOUT' | Add-Content $out }
        Move-Item $run ($f.FullName -replace '\.ps1$', '.done.txt') -Force
    }
    Start-Sleep -Milliseconds 700
}
