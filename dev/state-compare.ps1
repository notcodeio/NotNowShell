param([Parameter(Mandatory)][string]$Before, [Parameter(Mandatory)][string]$After)
# Compares two dev/state-snapshot.ps1 files and prints OK / PROBLEM / NOTE lines a person can read. Exit code 1 when any PROBLEM.
$a = Get-Content -LiteralPath $Before -Raw | ConvertFrom-Json
$b = Get-Content -LiteralPath $After -Raw | ConvertFrom-Json
$problems = 0
function Say($kind, $text) { if ($kind -eq 'PROBLEM') { $script:problems++ }; "$kind  $text" }
$coreA = @($a.Processes | Where-Object Name -eq 'NotNow') | Select-Object -First 1
$coreB = @($b.Processes | Where-Object Name -eq 'NotNow') | Select-Object -First 1
if (-not $coreB) { Say 'PROBLEM' 'NotNow is not running after' }
elseif ($coreA -and $coreA.Pid -ne $coreB.Pid) { Say 'NOTE' "NotNow was started again (pid $($coreA.Pid) -> $($coreB.Pid))" }
else { Say 'OK' "NotNow kept running (pid $($coreB.Pid))" }
$monA = ($a.Monitors | ForEach-Object { "$($_.Name)=$($_.Bounds)" }) -join ' '
$monB = ($b.Monitors | ForEach-Object { "$($_.Name)=$($_.Bounds)" }) -join ' '
if ($monA -ne $monB) { Say 'NOTE' "screens changed: $monA  ->  $monB" }
foreach ($m in $b.Monitors) {
    $old = $a.Monitors | Where-Object Name -eq $m.Name | Select-Object -First 1
    # (a work area as large as the screen is right with panel auto-hide, so only a change on the same screen is judged)
    if ($old -and $old.Bounds -eq $m.Bounds -and $old.Work -ne $m.Work) { Say 'PROBLEM' "$($m.Name): work area $($old.Work) -> $($m.Work) on the same screen" }
    elseif ($old -and $old.Bounds -eq $m.Bounds) { Say 'OK' "$($m.Name): work area as before" }
}
if (@($b.Panels).Count -lt @($b.Monitors).Count -and @($a.Panels).Count -ge @($a.Monitors).Count) { Say 'PROBLEM' "panels: $(@($a.Panels).Count) -> $(@($b.Panels).Count) for $(@($b.Monitors).Count) screens" }
else { Say 'OK' "panels shown: $(@($b.Panels).Count)" }
$tbA = ($a.Taskbars | ForEach-Object { "$($_.Class)=$($_.Visible)" }) -join ' '
$tbB = ($b.Taskbars | ForEach-Object { "$($_.Class)=$($_.Visible)" }) -join ' '
if ($tbA -ne $tbB) { Say 'PROBLEM' "Windows taskbar changed: $tbA -> $tbB" } else { Say 'OK' 'Windows taskbar as before' }
if (@($b.LostWindows).Count -gt 0) { Say 'PROBLEM' ("windows outside every screen: " + (@($b.LostWindows) -join '; ')) } else { Say 'OK' 'no window lost outside the screens' }
if ($a.AppWindows -ne $b.AppWindows) { Say 'NOTE' "visible app windows: $($a.AppWindows) -> $($b.AppWindows)" }
if ($b.Dumps -gt $a.Dumps) { Say 'PROBLEM' "new crash dump(s): $($a.Dumps) -> $($b.Dumps), newest $($b.NewestDump)" } else { Say 'OK' 'no new crash dump' }
if ($b.LogErrorLines -gt $a.LogErrorLines) { Say 'NOTE' ("new error lines in the log: " + (@($b.LastLogErrors) -join ' | ')) }
if ($coreA -and $coreB -and $coreA.Pid -eq $coreB.Pid) {
    foreach ($k in 'Gdi', 'User', 'Handles', 'MemoryMB') {
        $x = [double]$coreA.$k; $y = [double]$coreB.$k
        if ($x -gt 0 -and $y -gt $x * 1.3 -and $y - $x -gt 50) { Say 'NOTE' "core $k grew $x -> $y" }
    }
}
if ($b.LastWake -and $b.LastWake -ne $a.LastWake) { Say 'NOTE' "the PC woke from sleep at $($b.LastWake)" }
if ($b.LastBoot -ne $a.LastBoot) { Say 'NOTE' "Windows was started again at $($b.LastBoot)" }
"problems: $problems"
exit ([int]($problems -gt 0))
