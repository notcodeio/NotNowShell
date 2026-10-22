param([ValidateRange(1,60)][int]$Seconds = 5)
$ErrorActionPreference = 'Stop'
$processes = @(Get-Process Shellarchy,AetherUI -ErrorAction SilentlyContinue)
if (!$processes.Count) { throw 'Start Shellarchy before measuring' }
$samples = @{}
foreach ($process in $processes) { $samples[$process.Id] = $process.TotalProcessorTime.TotalMilliseconds }
$timer = [Diagnostics.Stopwatch]::StartNew()
Start-Sleep -Seconds $Seconds
$rows = foreach ($process in $processes) {
    $process.Refresh()
    if ($process.HasExited) { continue }
    [pscustomobject]@{
        PID = $process.Id
        Role = $(if ($process.MainWindowTitle) { 'Shell' } else { 'Core / recovery' })
        WorkingSetMiB = [math]::Round($process.WorkingSet64 / 1MB, 2)
        PrivateMiB = [math]::Round($process.PrivateMemorySize64 / 1MB, 2)
        CPUPercentOfOneCore = [math]::Round(($process.TotalProcessorTime.TotalMilliseconds - $samples[$process.Id]) / $timer.Elapsed.TotalMilliseconds * 100, 2)
    }
}
$rows | Format-Table -AutoSize
Write-Host ('Total working set: {0:N2} MiB (includes shared pages in each process)' -f ($rows | Measure-Object WorkingSetMiB -Sum).Sum)
Write-Host 'GPU memory is not measured by this script. Use Task Manager GPU columns for the shell PID.'
