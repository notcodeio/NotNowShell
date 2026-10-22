param([string]$Checkpoint=(Join-Path $PSScriptRoot 'reports\logon-checkpoint.json'))
$ErrorActionPreference='Stop'
$saved=Get-Content -LiteralPath $Checkpoint -Raw | ConvertFrom-Json
$selected=(Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Policies\System' -Name Shell -ErrorAction SilentlyContinue).Shell
$updated=if($saved.PolicyUpdateUTC -is [datetime]){[DateTimeOffset]$saved.PolicyUpdateUTC}else{[DateTimeOffset]::Parse($saved.PolicyUpdateUTC,[Globalization.CultureInfo]::InvariantCulture)}
$session=(Get-Process -Id $PID).SessionId
$eventErrors=@()
$events=@(Get-WinEvent -FilterHashtable @{LogName='Microsoft-Windows-TerminalServices-LocalSessionManager/Operational';Id=21;StartTime=$updated.LocalDateTime} -ErrorAction SilentlyContinue -ErrorVariable eventErrors | ForEach-Object {
    $xml=[xml]$_.ToXml()
    $data=$xml.Event.UserData.EventXML
    if([string]$data.SessionID -eq [string]$session){
        [pscustomobject]@{Time=$_.TimeCreated.ToUniversalTime().ToString('o');SessionId=[string]$data.SessionID;User=[string]$data.User}
    }
})
$processes=@(Get-Process -Name explorer,Shellarchy,ShellarchySession,AetherUI,AetherUISession -ErrorAction SilentlyContinue | Where-Object SessionId -eq $session | ForEach-Object {
    [pscustomobject]@{Name=$_.ProcessName;PID=$_.Id;StartedUTC=$_.StartTime.ToUniversalTime().ToString('o')}
})
$log=Join-Path $saved.Runtime 'session-start.log'
$logItem=Get-Item -LiteralPath $log -ErrorAction SilentlyContinue
$readErrors=@($eventErrors | Where-Object FullyQualifiedErrorId -NotLike 'NoMatchingEventsFound*' | ForEach-Object ToString)
$status=if($readErrors.Count){'LogonEvidenceUnavailable'}elseif(!$events.Count){'NoConfirmedLogonAfterPolicyUpdate'}elseif(@($processes | Where-Object Name -In @('Shellarchy','AetherUI')).Count){'CoreRunningAfterLogonNeedsShellVerification'}else{'ConfirmedLogonCoreNotRunning'}
[pscustomobject]@{
    Status=$status
    SessionId=$session
    PolicyUpdatedUTC=$updated.UtcDateTime.ToString('o')
    ConfiguredExecutable=$selected
    ConfiguredFileExists=([bool]$selected -and [IO.File]::Exists($selected))
    PolicyMatchesCheckpoint=($selected -ceq $saved.PolicyValue)
    ConfirmedLogons=$events
    EventReadErrors=$readErrors
    Processes=$processes
    SessionLogModifiedUTC=$(if($logItem){$logItem.LastWriteTimeUtc.ToString('o')}else{$null})
    SessionLogTail=$(if($logItem){@(Get-Content -LiteralPath $log -Tail 12)}else{@()})
} | ConvertTo-Json -Depth 5
