param([string]$Themes = (Join-Path $PSScriptRoot '..\config\themes'))
# Draws preview.png (320x180) for every theme pack that sets colours: a small mock desktop (panel, one master window and two
# stacked windows) in the pack's own background / foreground / accent / muted. Packs that name a built-in palette instead of
# colours use the sample colours below. Re-run after changing a theme.ini; the PNGs are checked in next to the themes.
Add-Type -AssemblyName System.Drawing
$builtIn = @{
    light   = @('F3F3F3', '1F1F1F', '0067C0', '6B6B6B')
    clarity = @('1E1E20', 'F5F5F7', '0A84FF', '98989D')
    material = @('1B2A2F', 'DCE8EA', '6FD3C1', '86A3A8')
}
function Colour([string]$hex) { [System.Drawing.ColorTranslator]::FromHtml('#' + $hex) }
function Mix($a, $b, [double]$t) {
    [System.Drawing.Color]::FromArgb(255, [int]($a.R + ($b.R - $a.R) * $t), [int]($a.G + ($b.G - $a.G) * $t), [int]($a.B + ($b.B - $a.B) * $t))
}
function Round($g, $brush, $pen, [float]$x, [float]$y, [float]$w, [float]$h, [float]$r) {
    $p = New-Object System.Drawing.Drawing2D.GraphicsPath
    $d = $r * 2
    $p.AddArc($x, $y, $d, $d, 180, 90); $p.AddArc($x + $w - $d, $y, $d, $d, 270, 90)
    $p.AddArc($x + $w - $d, $y + $h - $d, $d, $d, 0, 90); $p.AddArc($x, $y + $h - $d, $d, $d, 90, 90); $p.CloseFigure()
    if ($brush) { $g.FillPath($brush, $p) }
    if ($pen) { $g.DrawPath($pen, $p) }
}
foreach ($folder in Get-ChildItem -LiteralPath $Themes -Directory) {
    $file = Join-Path $folder.FullName 'theme.ini'
    if (!(Test-Path $file)) { continue }
    $values = @{}
    foreach ($line in Get-Content -LiteralPath $file -Encoding UTF8) {
        if ($line -match '^\s*(background|foreground|accent|muted|palette)\s*=\s*(\S+)\s*$') { $values[$Matches[1].ToLower()] = $Matches[2] }
    }
    if ($values.ContainsKey('background')) { $c = @($values.background, $values.foreground, $values.accent, $values.muted) }
    elseif ($values.ContainsKey('palette') -and $builtIn.ContainsKey($values.palette)) { $c = $builtIn[$values.palette] }
    else { continue }
    $bg = Colour $c[0]; $fg = Colour $c[1]; $ac = Colour $c[2]; $mu = Colour $c[3]
    $light = ($bg.R + $bg.G + $bg.B) -gt 380
    $towards = if ($light) { [System.Drawing.Color]::Black } else { [System.Drawing.Color]::White }
    $panel = Mix $bg $towards 0.10; $card = Mix $bg $towards 0.06; $edge = Mix $bg $towards 0.22
    $bmp = New-Object System.Drawing.Bitmap 320, 180
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = 'AntiAlias'; $g.Clear($bg)
    $bBrush = { param($col) New-Object System.Drawing.SolidBrush $col }
    Round $g (& $bBrush $panel) $null 8 8 304 20 6
    Round $g (& $bBrush $ac) $null 14 12 22 12 4
    foreach ($i in 0..2) { Round $g (& $bBrush $mu) $null (42 + $i * 16) 15 10 6 3 }
    Round $g (& $bBrush $mu) $null 276 14 30 8 3
    $pen = New-Object System.Drawing.Pen $edge, 1
    foreach ($r in @(@(8, 36, 176, 136), @(192, 36, 120, 64), @(192, 108, 120, 64))) {
        Round $g (& $bBrush $card) $pen $r[0] $r[1] $r[2] $r[3] 6
        Round $g (& $bBrush (Mix $card $towards 0.08)) $null ($r[0] + 1) ($r[1] + 1) ($r[2] - 2) 12 5
        Round $g (& $bBrush $mu) $null ($r[0] + 8) ($r[1] + 5) 36 4 2
    }
    Round $g (& $bBrush $fg) $null 20 62 100 6 3
    Round $g (& $bBrush $mu) $null 20 76 140 5 2
    Round $g (& $bBrush $mu) $null 20 88 120 5 2
    Round $g (& $bBrush $mu) $null 20 100 132 5 2
    Round $g (& $bBrush $ac) $null 20 140 52 14 5
    Round $g (& $bBrush $fg) $null 204 62 70 5 2
    Round $g (& $bBrush $mu) $null 204 74 90 4 2
    Round $g (& $bBrush $ac) $null 204 134 50 5 2
    Round $g (& $bBrush $mu) $null 204 146 86 4 2
    $out = Join-Path $folder.FullName 'preview.png'
    $bmp.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
    $g.Dispose(); $bmp.Dispose()
    "$($folder.Name): $((Get-Item $out).Length) bytes"
}
