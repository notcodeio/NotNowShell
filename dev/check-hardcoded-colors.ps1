param([string]$Root = (Join-Path $PSScriptRoot '..'), [switch]$Write)
# Guard for theme coverage (docs/AUDIT-CUSTOMIZATION.md): every colour a window draws must come from the theme (ui::Style, the palette,
# the four [appearance] colours), not from a literal. This counts colour literals per source file and fails when a file has MORE than
# dev\hardcoded-colors.allow says. A new literal is either a mistake (use the theme) or a real exception: then raise the number in
# the allow file in the same commit and say why in the commit message.
#   -Write   rewrites the allow file from the current counts (after a deliberate clean-up or exception).
$allowFile = Join-Path $PSScriptRoot 'hardcoded-colors.allow'
$pattern = 'RGB\(\s*(?:0x)?[0-9]|ColorF\(\s*[.0-9]|D2D1_COLOR_F\s*\{'
$counts = [ordered]@{}
foreach ($file in Get-ChildItem -LiteralPath (Join-Path $Root 'src') -Include *.cpp, *.hpp -Recurse | Sort-Object Name) {
    $n = (Select-String -LiteralPath $file.FullName -Pattern $pattern -AllMatches | ForEach-Object { $_.Matches.Count } | Measure-Object -Sum).Sum
    if ($n) { $counts[$file.Name] = [int]$n }
}
if ($Write) {
    ($counts.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) | Set-Content -LiteralPath $allowFile -Encoding ASCII
    "wrote $allowFile ($($counts.Count) files)"
    exit 0
}
$allowed = @{}
Get-Content -LiteralPath $allowFile | Where-Object { $_ -match '^(.+)=(\d+)$' } | ForEach-Object { $allowed[$Matches[1]] = [int]$Matches[2] }
$bad = @()
foreach ($name in $counts.Keys) {
    $limit = if ($allowed.ContainsKey($name)) { $allowed[$name] } else { 0 }
    if ($counts[$name] -gt $limit) { $bad += "$name has $($counts[$name]) colour literals, $limit allowed" }
}
if ($bad) {
    $bad | ForEach-Object { "FAIL: $_" }
    'FAIL: hard-coded colours: take the colour from the theme (ui::Style / render::color(style.x)) or raise the number in dev\hardcoded-colors.allow with a reason'
    exit 1
}
"hard-coded colour check passed ($($counts.Count) files, $(($counts.Values | Measure-Object -Sum).Sum) literals, all in the allow list)"
