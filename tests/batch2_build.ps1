$ErrorActionPreference='Stop'
$source=Get-Content -LiteralPath (Join-Path $PSScriptRoot '..\build.ps1') -Raw
$ast=[Management.Automation.Language.Parser]::ParseInput($source,[ref]$null,[ref]$null)
$fn=$ast.Find({param($node) $node -is [Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq 'Invoke-TestStep'},$true)
if (!$fn) { Write-Host 'FAIL ContinueOnFailure step runner missing'; exit 1 }
. ([scriptblock]::Create($fn.Extent.Text))
$ContinueOnFailure=$true
$testFailures=[Collections.Generic.List[string]]::new()
$failedArtifacts=[Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
$script:reached=$false
Invoke-TestStep 'failure fixture' { throw 'expected fixture failure' } -Produces 'bad.exe'
Invoke-TestStep 'stale artifact fixture' { throw 'must never execute' } -Requires @('bad.exe')
Invoke-TestStep 'following fixture' { $script:reached=$true }
if (!$script:reached -or $testFailures.Count -ne 2) { throw 'FAIL later step or failure collection' }
$ContinueOnFailure=$false
$stopped=$false
try { Invoke-TestStep 'fail-fast fixture' {throw 'expected'} } catch {$stopped=$true}
if (!$stopped) {throw 'FAIL default did not stop'}
Write-Host '3/3 ContinueOnFailure checks passed'
