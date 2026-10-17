# Dev helper: lets Claude request a build without a terminal.
# Start once per session:  powershell -NoProfile -ExecutionPolicy Bypass -File .\dev\build-agent.ps1
# Runs ONLY .\build.ps1 (optionally -Tests) when dev\.build-request appears.
# Output: dev\build.log, result: dev\build-status.txt. Stop with Ctrl+C.
$ErrorActionPreference = 'Continue'
$root = Split-Path -Parent $PSScriptRoot
$request = Join-Path $PSScriptRoot '.build-request'
$log = Join-Path $PSScriptRoot 'build.log'
$status = Join-Path $PSScriptRoot 'build-status.txt'
Write-Host "AetherUI build agent watching $request (Ctrl+C to stop)"
while ($true) {
    if (Test-Path -LiteralPath $request) {
        $mode = (Get-Content -LiteralPath $request -Raw -ErrorAction SilentlyContinue)
        if ($mode) { $mode = $mode.Trim() }
        Remove-Item -LiteralPath $request -Force
        $tests = $mode -eq 'tests'
        $started = Get-Date
        Set-Content -LiteralPath $status -Value "running $($started.ToString('s')) tests=$tests" -Encoding UTF8
        Write-Host "[$($started.ToString('T'))] build tests=$tests"
        $ok = $true
        try {
            Push-Location $root
            if ($tests) { & (Join-Path $root 'build.ps1') -Tests *>&1 | Out-File -LiteralPath $log -Encoding UTF8 }
            else { & (Join-Path $root 'build.ps1') *>&1 | Out-File -LiteralPath $log -Encoding UTF8 }
        } catch {
            $ok = $false
            "EXCEPTION: $($_.Exception.Message)" | Out-File -LiteralPath $log -Append -Encoding UTF8
        } finally { Pop-Location }
        $seconds = [int]((Get-Date) - $started).TotalSeconds
        $result = if ($ok) { 'ok' } else { 'failed' }
        Set-Content -LiteralPath $status -Value "$result $((Get-Date).ToString('s')) tests=$tests seconds=$seconds" -Encoding UTF8
        Write-Host "  -> $result in $seconds s"
    }
    Start-Sleep -Seconds 2
}
