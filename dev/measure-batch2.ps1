param(
    [Parameter(Mandatory=$true)][string]$BuildDirectory,
    [ValidateSet('Idle','Game','LaunchCold','LaunchWarm','Launcher')][string]$Mode='Idle',
    [int]$CoreId=0, [int[]]$HelperIds=@(),
    [ValidateRange(1,3)][int]$Monitors=1,
    [string]$EventsCsv='', [string]$OutputDirectory='', [switch]$SelfTest
)
$ErrorActionPreference='Stop'
# No starts, stops, keys, cache flushes or changes to Windows settings. Only explicitly selected PIDs are sampled.
$buildPath=(Resolve-Path -LiteralPath $BuildDirectory).Path
$exe=Join-Path $buildPath 'Shellarchy.exe'
if (!(Test-Path -LiteralPath $exe -PathType Leaf)) {throw 'Shellarchy.exe missing'}
if (!$OutputDirectory) {$OutputDirectory=Join-Path $env:TEMP ('shellarchy-measure-'+[Guid]::NewGuid().ToString('N'))}
if (Test-Path -LiteralPath $OutputDirectory) {throw 'Choose a new output folder; old measurements are never overwritten'}
New-Item -ItemType Directory -Path $OutputDirectory | Out-Null
$hashes=@(Get-ChildItem -LiteralPath $buildPath -File | Where-Object {$_.Extension -in '.exe','.dll'} | Sort-Object Name | ForEach-Object {
    [pscustomobject]@{File=$_.Name; SHA256=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash}
})
$hashes | Export-Csv -LiteralPath (Join-Path $OutputDirectory 'build-sha256.csv') -NoTypeInformation
$warmup=30; $duration=60
if ($SelfTest) {$CoreId=$PID; $HelperIds=@(); $warmup=0; $duration=1}
$metadata=[ordered]@{Utc=[DateTime]::UtcNow.ToString('o'); Mode=$Mode; Fixture=[bool]$SelfTest; CoreId=$CoreId; Helpers=$HelperIds;
    Monitors=$Monitors; WarmupSeconds=$warmup; SampleSeconds=$duration; OS=[Environment]::OSVersion.VersionString;
    LogicalProcessors=[Environment]::ProcessorCount; CPUUnit='milliseconds of process CPU per elapsed second';
    Scope='selected processes only; driver GPU/FPS/presents are not inferred'; EventsSHA256=$null}
$result=[ordered]@{Status='INCOMPLETE'; Mode=$Mode; Fixture=[bool]$SelfTest}
if ($Mode -in 'Idle','Game') {
    if ($CoreId -le 0) {throw 'Pass the PID of YOUR isolated test core using -CoreId'}
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class Batch2Cycles {
 [DllImport("kernel32.dll", SetLastError=true)] public static extern bool QueryProcessCycleTime(IntPtr process, out ulong cycles);
}
'@
    $selectedIds=@($CoreId)+$HelperIds | Select-Object -Unique
    $selected=@($selectedIds | ForEach-Object {Get-Process -Id $_ -ErrorAction Stop})
    $previous=@{}
    $clock=[Diagnostics.Stopwatch]::StartNew()
    while ($clock.Elapsed.TotalSeconds -lt $warmup) {Start-Sleep -Milliseconds 200}
    foreach($p in $selected) {$p.Refresh(); $previous[$p.Id]=$p.TotalProcessorTime.TotalMilliseconds}
    $start=$clock.Elapsed.TotalSeconds; $last=$start; $raw=[Collections.Generic.List[object]]::new()
    while ($clock.Elapsed.TotalSeconds-$start -lt $duration) {
        Start-Sleep -Milliseconds 1000
        $now=$clock.Elapsed.TotalSeconds; $elapsed=$now-$last
        foreach($p in $selected) {
            $p.Refresh(); if ($p.HasExited) {throw ('Selected process exited: '+$p.Id)}
            $cpu=$p.TotalProcessorTime.TotalMilliseconds; [uint64]$cycles=0
            $known=[Batch2Cycles]::QueryProcessCycleTime($p.Handle,[ref]$cycles)
            $raw.Add([pscustomobject]@{ElapsedSeconds=$now-$start; Pid=$p.Id; Role=$(if($p.Id -eq $CoreId){'core'}else{'helper'});
                IntervalSeconds=$elapsed; CpuMilliseconds=$cpu-$previous[$p.Id]; CpuMsPerSecond=($cpu-$previous[$p.Id])/$elapsed;
                PrivateBytes=$p.PrivateMemorySize64; Handles=$p.HandleCount; Threads=$p.Threads.Count; Cycles=$(if($known){$cycles}else{$null})})
            $previous[$p.Id]=$cpu
        }
        $last=$now
    }
    $raw | Export-Csv -LiteralPath (Join-Path $OutputDirectory 'samples.csv') -NoTypeInformation
    $core=@($raw | Where-Object Role -eq 'core')
    $seconds=($core | Measure-Object IntervalSeconds -Sum).Sum
    $cpuRate=($core | Measure-Object CpuMilliseconds -Sum).Sum/$seconds
    $totalRate=($raw | Measure-Object CpuMilliseconds -Sum).Sum/$seconds
    $corePeak=($core | Measure-Object PrivateBytes -Maximum).Maximum/1MB
    $totalPeak=($raw | Group-Object ElapsedSeconds | ForEach-Object {($_.Group | Measure-Object PrivateBytes -Sum).Sum} | Measure-Object -Maximum).Maximum/1MB
    $cpuLimit=if($Mode -eq 'Idle'){10}elseif($Monitors -eq 1){1}else{15}
    $result.CoreCpuMsPerSecond=$cpuRate; $result.TotalCpuMsPerSecond=$totalRate
    $result.CorePrivateMiBPeak=$corePeak; $result.SelectedPrivateMiBPeak=$totalPeak
    $result.CpuLimitMsPerSecond=$cpuLimit
    $result.MeasuredThresholdsPass=($cpuRate -le $cpuLimit -and ($Mode -ne 'Idle' -or ($corePeak -le 100 -and $totalPeak -le 180)))
    $result.Status='PARTIAL: GPU presents, FPS and 30-minute trends need separate traces'
} else {
    if (!$EventsCsv) {throw 'Pass timestamp events exported from the controlled fixture/trace; see INVESTIGATIONS.md'}
    $metadata.EventsSHA256=(Get-FileHash -LiteralPath $EventsCsv -Algorithm SHA256).Hash
    $events=@(Import-Csv -LiteralPath $EventsCsv)
    if ($events.Count -lt 20) {throw 'At least 20 independently labelled launch samples are required'}
    foreach($e in $events) {
        if ($e.Mode -ne $Mode -or !$e.Trace -or [double]$e.FirstPaintMs -lt 0 -or [double]$e.InputReadyMs -lt [double]$e.FirstPaintMs) {throw 'Invalid or untraceable event sample'}
        if ($Mode -eq 'LaunchCold' -and $e.ColdEvidence -ne 'fresh-session-first-launch') {throw 'Cold sample needs fresh-session evidence; no cache flush is performed'}
    }
    Copy-Item -LiteralPath $EventsCsv -Destination (Join-Path $OutputDirectory 'events.csv')
    function Percentile($values,$p) { $s=@($values | Sort-Object); $s[[Math]::Max(0,[Math]::Ceiling($p*$s.Count)-1)] }
    $paint=Percentile @($events | ForEach-Object {[double]$_.FirstPaintMs}) .95
    $ready=Percentile @($events | ForEach-Object {[double]$_.InputReadyMs}) .95
    $limit=if($Mode -eq 'LaunchCold'){1500}elseif($Mode -eq 'LaunchWarm'){500}else{100}
    $result.FirstPaintP95Ms=$paint; $result.InputReadyP95Ms=$ready; $result.PaintLimitMs=$limit
    $result.MeasuredThresholdsPass=($paint -le $limit)
    if ($Mode -eq 'Launcher') {
        $query=@($events | ForEach-Object {if ($_.QueryMs -eq ''){throw 'Launcher samples need QueryMs'}; [double]$_.QueryMs})
        $result.QueryP95Ms=Percentile $query .95; $result.QueryP99Ms=Percentile $query .99
        $result.MeasuredThresholdsPass=($result.MeasuredThresholdsPass -and $result.QueryP95Ms -le 50 -and $result.QueryP99Ms -le 100)
    }
    $result.Status='PARTIAL: timing events only; source traces and correctness require review'
}
$metadata | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $OutputDirectory 'metadata.json') -Encoding UTF8
$result | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $OutputDirectory 'result.json') -Encoding UTF8
Write-Host ($result | ConvertTo-Json -Compress)
Write-Host ('Raw data: '+$OutputDirectory)
