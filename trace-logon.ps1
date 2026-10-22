param(
    [ValidateSet('Start','Stop','Status','SmokeTest')][string]$Action='Status',
    [ValidateRange(5,600)][int]$Seconds=180,
    [string]$StateDirectory=(Join-Path $env:LOCALAPPDATA 'Shellarchy\logon-trace'),
    [switch]$Elevate,
    [string]$ExpectedUserSid=''
)
$ErrorActionPreference='Stop'
$identity=[Security.Principal.WindowsIdentity]::GetCurrent()
$sid=$identity.User.Value
if($ExpectedUserSid -and $ExpectedUserSid -ne $sid){throw 'Elevation changed the account; refusing to trace another user.'}
$admin=([Security.Principal.WindowsPrincipal]$identity).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if($admin -and $Action -ne 'Status'){
    New-Item -ItemType Directory -Path $StateDirectory -Force | Out-Null
    Start-Transcript -LiteralPath (Join-Path $StateDirectory 'control.log') -Append | Out-Null
}
if(!$admin -and $Action -ne 'Status'){
    if(!$Elevate){throw 'Trace control requires administrator rights. Use -Elevate.'}
    $arguments=@('-NoProfile','-ExecutionPolicy','Bypass','-File',('"'+$PSCommandPath+'"'),'-Action',$Action,'-Seconds',$Seconds,'-StateDirectory',('"'+$StateDirectory+'"'),'-ExpectedUserSid',$sid)
    $child=Start-Process powershell.exe -ArgumentList $arguments -Verb RunAs -WindowStyle Hidden -Wait -PassThru
    if($child.ExitCode){throw "Elevated trace command failed: $($child.ExitCode)"}
    return
}
$name='Shellarchy.Logon.'+$sid.Split('-')[-1]
$statePath=Join-Path $StateDirectory 'state.json'
function Invoke-Logman([string[]]$Arguments){
    $output=& "$env:WINDIR\System32\logman.exe" @Arguments 2>&1
    if($LASTEXITCODE){throw "logman $($Arguments[0]) failed: $output"}
    return ($output -join "`n")
}
if($Action -eq 'SmokeTest'){
    & $PSCommandPath -Action Start -Seconds 5 -StateDirectory $StateDirectory
    try {
        # Deliberately issue only reads, providing a recognizable trace marker.
        Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Policies\System' -Name Shell -ErrorAction SilentlyContinue | Out-Null
        $probe=Start-Process "$env:WINDIR\System32\whoami.exe" -WindowStyle Hidden -Wait -PassThru
        if($probe.ExitCode){throw 'Trace marker process failed.'}
        Start-Sleep -Seconds 7
        $expired=& "$env:WINDIR\System32\logman.exe" query $name -ets 2>&1
        if(!$LASTEXITCODE){throw 'Trace did not stop after its configured time limit.'}
    } finally { & $PSCommandPath -Action Stop -StateDirectory $StateDirectory }
    return
}
if($Action -eq 'Status'){
    if(Test-Path -LiteralPath $statePath){Get-Content -LiteralPath $statePath -Raw}
    # The state file is historical; only this query proves a live session.
    & "$env:WINDIR\System32\logman.exe" query $name -ets
    return
}
if($Action -eq 'Start'){
    if(Test-Path -LiteralPath $statePath){
        $previous=Get-Content -LiteralPath $statePath -Raw | ConvertFrom-Json
        if($previous.Name -ne $name -or $previous.UserSid -ne $sid){throw 'Trace state belongs to another session/account.'}
        if($previous.Phase -eq 'Started'){throw 'Previous trace needs Stop before another Start, even if its time limit expired.'}
    }
    New-Item -ItemType Directory -Path $StateDirectory -Force | Out-Null
    $traceBase=Join-Path $StateDirectory ('registry-'+[guid]::NewGuid().ToString('N'))
    # Read/open events only; no key writes, values changes, stacks, or process memory.
    $providerFile=Join-Path $StateDirectory 'providers.txt'
    @('{70EB4F03-C1DE-4F73-A051-33D13D5413BD} 0x2400 5','{22FB2CD6-0E7B-422B-A0C7-2FAD1FD0E716} 0x10 5') | Set-Content -LiteralPath $providerFile -Encoding ASCII
    Invoke-Logman @('create','trace',$name,'-pf',$providerFile,'-o',$traceBase,'-f','bincirc','-max','32','-rf',('00:'+([TimeSpan]::FromSeconds($Seconds).ToString('mm\:ss'))),'-nb','4','16','-bs','64') | Out-Null
    try { Invoke-Logman @('start',$name) | Out-Null }
    catch { Invoke-Logman @('delete',$name) | Out-Null; throw }
    [pscustomobject]@{Name=$name;UserSid=$sid;Phase='Started';StartedUTC=[datetime]::UtcNow.ToString('o');Seconds=$Seconds;TraceBase=$traceBase;MaxMB=32} | ConvertTo-Json | Set-Content -LiteralPath $statePath -Encoding UTF8
    Invoke-Logman @('query',$name,'-ets') | Set-Content (Join-Path $StateDirectory 'live-session.txt')
    Write-Host "Trace started: $statePath; automatic stop after $Seconds seconds, circular file at most 32 MB."
    return
}
if(!(Test-Path -LiteralPath $statePath)){throw 'No owned trace state; nothing stopped.'}
$saved=Get-Content -LiteralPath $statePath -Raw | ConvertFrom-Json
if($saved.Name -ne $name -or $saved.UserSid -ne $sid){throw 'Trace ownership mismatch.'}
$query=& "$env:WINDIR\System32\logman.exe" query $name -ets 2>&1
if(!$LASTEXITCODE){Invoke-Logman @('stop',$name) | Out-Null}
# Delete only this diagnostic collector, leaving its ETL files intact.
Invoke-Logman @('delete',$name) | Out-Null
$saved.Phase='Stopped'
$saved | Add-Member NoteProperty StoppedUTC ([datetime]::UtcNow.ToString('o')) -Force
$saved | Add-Member NoteProperty Files (@(Get-ChildItem -LiteralPath $StateDirectory -Filter ((Split-Path $saved.TraceBase -Leaf)+'*.etl') | Select-Object -ExpandProperty FullName)) -Force
$saved | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $statePath -Encoding UTF8
Write-Host "Trace stopped; files retained in $StateDirectory."
