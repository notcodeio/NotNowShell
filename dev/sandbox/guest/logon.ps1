# LogonCommand of the sandbox: trust the dev certificate, install the msix, then run commands that the host drops into C:\results\cmd.
$ErrorActionPreference = 'Continue'
New-Item -ItemType Directory -Force -Path C:\results\cmd | Out-Null
Start-Transcript -Path C:\results\logon.log -Force | Out-Null
Import-Certificate -FilePath C:\dist\notnowdev.cer -CertStoreLocation Cert:\LocalMachine\TrustedPeople | Out-String
Add-AppxPackage -Path C:\dist\NotNowShell-x64.msix
Get-AppxPackage NotNow* | Format-List Name, Version, PackageFamilyName, InstallLocation | Out-String
'INSTALLED' | Out-File C:\results\installed.flag
Stop-Transcript | Out-Null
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
