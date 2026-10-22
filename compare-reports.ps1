param([Parameter(Mandatory)][string]$Before,[Parameter(Mandatory)][string]$After)
$ErrorActionPreference='Stop'
$a=Get-Content -LiteralPath $Before -Raw|ConvertFrom-Json;$b=Get-Content -LiteralPath $After -Raw|ConvertFrom-Json
if($a.Schema -ne 1 -or $b.Schema -ne 1){throw 'Unsupported report schema'}
function Median($values){$s=@($values|Where-Object{$null -ne $_}|Sort-Object);if(!$s.Count){return $null};$m=[int][math]::Floor($s.Count/2);if($s.Count%2){return [double]$s[$m]};return ([double]$s[$m-1]+[double]$s[$m])/2}
function Metrics($report){[ordered]@{
    SystemPhysicalMiB=Median @($report.Samples|ForEach-Object{$_.System.PhysicalUsedMiB})
    SystemCommittedMiB=Median @($report.Samples|ForEach-Object{$_.System.CommittedMiB})
    SystemCPUPercent=Median @($report.Samples|ForEach-Object{$_.System.CPUPercent})
    GPUDedicatedMiB=Median @($report.Samples|Where-Object{$_.GPUAdapters.Count -gt 0 -and !$_.GPUError}|ForEach-Object{($_.GPUAdapters|Measure-Object DedicatedMiB -Sum).Sum})
    GPUSharedMiB=Median @($report.Samples|Where-Object{$_.GPUAdapters.Count -gt 0 -and !$_.GPUError}|ForEach-Object{($_.GPUAdapters|Measure-Object SharedMiB -Sum).Sum})
}}
$am=Metrics $a;$bm=Metrics $b
$rows=foreach($key in $am.Keys){[pscustomobject]@{Metric=$key;Before=$am[$key];After=$bm[$key];Delta=$(if($null -ne $am[$key] -and $null -ne $bm[$key]){[math]::Round($bm[$key]-$am[$key],3)}else{$null})}}
$rows|Format-Table
$wa=@($a.Workload|Where-Object Name -NotIn @('Shellarchy','AetherUI','explorer','powershell','pwsh','conhost')|ForEach-Object{"$($_.Name):$($_.Count)"})
$wb=@($b.Workload|Where-Object Name -NotIn @('Shellarchy','AetherUI','explorer','powershell','pwsh','conhost')|ForEach-Object{"$($_.Name):$($_.Count)"})
if(Compare-Object $wa $wb){Write-Warning 'Process workload changed. This is not a controlled comparison.'}
if(@($b.Samples[-1].Processes|Where-Object Name -eq explorer).Count -and @($b.Samples[-1].Processes|Where-Object Name -In @('Shellarchy','AetherUI')).Count){Write-Warning 'Both Explorer and a product shell are present: overlay is not a shell replacement measurement.'}
Write-Host 'Deltas describe observations, not proven causal savings.'
