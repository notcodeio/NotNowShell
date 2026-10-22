param([ValidateRange(1,60)][int]$Interval=3,[ValidateRange(2,20)][int]$Samples=5,[string]$Label='Baseline',[string]$OutputPath)
$ErrorActionPreference='Stop'
if(!$OutputPath){$OutputPath=Join-Path $PSScriptRoot ('reports\{0}-{1}.json' -f (Get-Date -Format yyyyMMdd-HHmmss),($Label -replace '[^a-zA-Z0-9_-]','_'))}
$previous=@{};$data=@();$timer=[Diagnostics.Stopwatch]::StartNew()
function ProcessSample {
    foreach($p in @(Get-Process -Name Shellarchy,ShellarchyFiles,ShellarchyControl,ShellarchyApps,ShellarchySession,explorer,dwm -ErrorAction SilentlyContinue)){
        try{$started=$null;$totalCPU=$null;$errorText=$null
            try{$started=$p.StartTime.ToUniversalTime().ToString('o');$totalCPU=$p.TotalProcessorTime.TotalMilliseconds}catch{$errorText=$_.Exception.Message}
            $working=$p.WorkingSet64;$private=$p.PrivateMemorySize64
            if(!$working){$fallback=Get-CimInstance Win32_PerfFormattedData_PerfProc_Process -Filter "IDProcess=$($p.Id)";$working=$fallback.WorkingSet;$private=$fallback.PrivateBytes}
            [pscustomobject]@{PID=$p.Id;Name=$p.ProcessName;Started=$started;WorkingSetMiB=[math]::Round($working/1MB,3);PrivateMiB=[math]::Round($private/1MB,3);TotalCPUms=$totalCPU;CPUError=$errorText}
        }catch{[pscustomobject]@{PID=$p.Id;Name=$p.ProcessName;Error=$_.Exception.Message}}
    }
}
foreach($p in @(ProcessSample)){if($null -ne $p.TotalCPUms){$previous["$($p.PID):$($p.Started)"]=$p.TotalCPUms}}
for($i=0;$i -lt $Samples;$i++){
    Start-Sleep -Seconds $Interval
    $rows=@(ProcessSample);$elapsed=$timer.Elapsed.TotalMilliseconds;$timer.Restart()
    foreach($p in $rows){$cpu=$null;$key="$($p.PID):$($p.Started)"
        if($null -ne $p.TotalCPUms){if($previous.ContainsKey($key)){$cpu=[math]::Round(($p.TotalCPUms-$previous[$key])/$elapsed*100,3)};$previous[$key]=$p.TotalCPUms}
        $p|Add-Member -NotePropertyName CPUPercentOfOneCore -NotePropertyValue $cpu
    }
    $os=Get-CimInstance Win32_OperatingSystem;$memory=Get-CimInstance Win32_PerfFormattedData_PerfOS_Memory
    $cpu=Get-CimInstance Win32_PerfFormattedData_PerfOS_Processor -Filter "Name='_Total'"
    $gpuError=$null;$adapters=@();$gpuProcesses=@()
    try{
        $adapters=@(Get-CimInstance Win32_PerfFormattedData_GPUPerformanceCounters_GPUAdapterMemory|ForEach-Object{[pscustomobject]@{Name=$_.Name;DedicatedMiB=[math]::Round($_.DedicatedUsage/1MB,3);SharedMiB=[math]::Round($_.SharedUsage/1MB,3)}})
        $ids=@($rows|ForEach-Object PID)
        $gpuProcesses=@(Get-CimInstance Win32_PerfFormattedData_GPUPerformanceCounters_GPUProcessMemory|Where-Object{$_.Name -match '^pid_(\d+)_' -and $ids -contains [int]$Matches[1]}|ForEach-Object{
            $null=$_.Name -match '^pid_(\d+)_';[pscustomobject]@{PID=[int]$Matches[1];Instance=$_.Name;DedicatedMiB=[math]::Round($_.DedicatedUsage/1MB,3);SharedMiB=[math]::Round($_.SharedUsage/1MB,3)}
        })
    }catch{$gpuError=$_.Exception.Message}
    $data += [pscustomobject]@{TimeUTC=[DateTime]::UtcNow.ToString('o');Processes=$rows;GPUAdapters=$adapters;GPUProcesses=$gpuProcesses;GPUError=$gpuError;System=[pscustomobject]@{PhysicalTotalMiB=[math]::Round($os.TotalVisibleMemorySize/1024,3);PhysicalUsedMiB=[math]::Round(($os.TotalVisibleMemorySize-$os.FreePhysicalMemory)/1024,3);CommittedMiB=[math]::Round($memory.CommittedBytes/1MB,3);CPUPercent=$cpu.PercentProcessorTime}}
    Write-Host ('Sample {0}/{1}: RAM {2:N0} MiB, CPU {3}%, GPU adapters {4}' -f ($i+1),$Samples,$data[-1].System.PhysicalUsedMiB,$data[-1].System.CPUPercent,$adapters.Count)
}
$report=[pscustomobject]@{Schema=1;Label=$Label;CreatedUTC=[DateTime]::UtcNow.ToString('o');LogicalProcessors=[Environment]::ProcessorCount;Workload=@(Get-Process|Group-Object ProcessName|Sort-Object Name|Select-Object Name,Count);Samples=$data;Notes=@('Working sets include shared pages: use system physical memory to compare total RAM.','GPU process attribution must not be added to adapter totals.','Preview includes both shells. Background workload varies; this report alone does not prove causal savings.')}
$absolute=[IO.Path]::GetFullPath($OutputPath);New-Item -ItemType Directory -Force -Path ([IO.Path]::GetDirectoryName($absolute))|Out-Null
$report|ConvertTo-Json -Depth 10|Set-Content -LiteralPath $absolute -Encoding UTF8
$data[-1].Processes|Select-Object PID,Name,WorkingSetMiB,PrivateMiB,CPUPercentOfOneCore|Format-Table
Write-Host "Report: $absolute"
