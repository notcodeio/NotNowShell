$ErrorActionPreference='Stop'
$root=Join-Path $env:TEMP ('shellarchy-package-fixture-'+[Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $root | Out-Null
Copy-Item -LiteralPath (Join-Path $PSScriptRoot '..\package-steam.ps1') -Destination $root
$source=Get-Content -LiteralPath (Join-Path $root 'package-steam.ps1') -Raw
$names=[regex]::Matches($source,"'([A-Za-z0-9-]+\.(exe|dll))'") | ForEach-Object {$_.Groups[1].Value} | Select-Object -Unique
New-Item -ItemType Directory -Path (Join-Path $root 'build'),(Join-Path $root 'assets\onboarding'),(Join-Path $root 'config\themes'),(Join-Path $root 'docs') -Force | Out-Null
foreach($name in $names) {[IO.File]::WriteAllBytes((Join-Path $root ('build\'+$name)),[byte[]]@(0))}
[IO.File]::WriteAllText((Join-Path $root 'config\shellarchy.ini'),'fixture')
[IO.File]::WriteAllText((Join-Path $root 'config\themes\fixture.ini'),'fixture')
Copy-Item -LiteralPath (Join-Path $PSScriptRoot '..\docs\THIRD-PARTY.md') -Destination (Join-Path $root 'docs')
foreach($entry in @(@('libwebp',@('COPYING','PATENTS','AUTHORS')),@('qpdf',@('LICENSE.txt','NOTICE.md')),@('zlib',@('LICENSE')),@('zxing',@('LICENSE')))) {
    $folder=Join-Path $root ('third_party\'+$entry[0]); New-Item -ItemType Directory -Path $folder -Force | Out-Null
    foreach($name in $entry[1]) {Copy-Item -LiteralPath (Join-Path $PSScriptRoot ('..\third_party\'+$entry[0]+'\'+$name)) -Destination $folder}
}
$notice=Join-Path $PSScriptRoot '..\docs\licenses\libzueci-NOTICE.txt'
if(Test-Path -LiteralPath $notice) {
    New-Item -ItemType Directory -Path (Join-Path $root 'docs\licenses') -Force | Out-Null
    Copy-Item -LiteralPath $notice -Destination (Join-Path $root 'docs\licenses')
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root 'package-steam.ps1')
    if($LASTEXITCODE -or !(Test-Path -LiteralPath (Join-Path $root 'dist\steam\content\licenses\libzueci-NOTICE.txt'))) {throw 'FAIL packaged notice missing'}
    Remove-Item -LiteralPath (Join-Path $root 'docs\licenses\libzueci-NOTICE.txt')
}
$negative=Start-Process powershell -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-File',('"'+(Join-Path $root 'package-steam.ps1')+'"') -WindowStyle Hidden -Wait -PassThru -RedirectStandardOutput (Join-Path $root 'negative-out.log') -RedirectStandardError (Join-Path $root 'missing-notice.log')
if(!$negative.ExitCode) {Write-Host 'FAIL package accepts missing libzueci notice'; exit 1}
if(!(Select-String -LiteralPath (Join-Path $root 'missing-notice.log') -SimpleMatch 'libzueci notice missing' -Quiet)) {throw 'FAIL package failed for a different reason'}
Write-Host ('2/2 package checks passed; isolated fixture: '+$root)
