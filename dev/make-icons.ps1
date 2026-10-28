# Draws the application icons (assets/icons/<Name>.ico + <Name>.rc) and a contact sheet (assets/icons/sheet.png).
# A rounded tile with a vertical gradient and one white Segoe Fluent Icons glyph (the font is only needed here: the icons are
# pictures). Every ico holds 16/24/32/48/64/256 px PNG frames, each drawn at its own size so small ones stay crisp.
# Run: powershell -File dev/make-icons.ps1
Add-Type -AssemblyName System.Drawing
$out = Join-Path $PSScriptRoot '..\assets\icons'
New-Item -ItemType Directory $out -Force | Out-Null
$out = (Resolve-Path $out).Path
# name, glyph (hex code point, 0 = the brand diamond), top colour, bottom colour
$apps = @(
  @('Shellarchy',           0,      '7C6CF0', '4B3FB5'),
  @('ShellarchyFiles',      0xE8B7, 'F2B24A', 'D9822B'),
  @('ShellarchyKeys',       0xE765, '6F86B0', '46577F'),
  @('ShellarchyQuick',      0xE9E9, '3CC9B5', '1E8F8F'),
  @('ShellarchyMixer',      0xE767, 'F06FA0', 'C23B7A'),
  @('ShellarchyOnboarding', 0xE897, '55B6F2', '2D84C8'),
  @('ShellarchyOverview',   0xE7C4, 'A06BF0', '6B3FC2'),
  @('ShellarchyPeek',       0xE7B3, '5FCB7B', '2E9A52'),
  @('ShellarchyRun',        0xE768, 'F2765A', 'C94A32'),
  @('ShellarchySnip',       0xE8C6, 'EF5B6B', 'B02848'),
  @('ShellarchySystem',     0xE9D9, '6C86A8', '3F5575'),
  @('ShellarchyClip',       0xE77F, 'B5CF4A', '7E9A25'),
  @('ShellarchyActions',    0xE945, '4A7DFF', '2748C8'),
  @('ShellarchyApps',       0xE71D, '5DD0A0', '2E9C74'),
  @('ShellarchyControl',    0xE713, '8C93A3', '5B6272')
)
function Rgb($hex, $a = 255) { [System.Drawing.Color]::FromArgb($a, [Convert]::ToInt32($hex.Substring(0, 2), 16), [Convert]::ToInt32($hex.Substring(2, 2), 16), [Convert]::ToInt32($hex.Substring(4, 2), 16)) }
function Tile([int]$size, $glyph, $top, $bottom) {
  $bmp = New-Object System.Drawing.Bitmap $size, $size, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.SmoothingMode = 'AntiAlias'; $g.TextRenderingHint = 'AntiAliasGridFit'; $g.PixelOffsetMode = 'HighQuality'
  $pad = [Math]::Max(0.5, $size * 0.03); $w = $size - 2 * $pad; $r = $w * 0.24
  $path = New-Object System.Drawing.Drawing2D.GraphicsPath
  $d = 2 * $r
  $path.AddArc($pad, $pad, $d, $d, 180, 90); $path.AddArc($pad + $w - $d, $pad, $d, $d, 270, 90)
  $path.AddArc($pad + $w - $d, $pad + $w - $d, $d, $d, 0, 90); $path.AddArc($pad, $pad + $w - $d, $d, $d, 90, 90); $path.CloseFigure()
  $rect = New-Object System.Drawing.RectangleF $pad, $pad, $w, $w
  $fill = New-Object System.Drawing.Drawing2D.LinearGradientBrush $rect, (Rgb $top), (Rgb $bottom), 90
  $g.FillPath($fill, $path)
  # a soft light edge on the top half, the same "glass sheen" the shell uses
  $sheen = New-Object System.Drawing.Drawing2D.LinearGradientBrush $rect, ([System.Drawing.Color]::FromArgb(70, 255, 255, 255)), ([System.Drawing.Color]::FromArgb(0, 255, 255, 255)), 90
  $g.FillPath($sheen, $path)
  if ($size -ge 32) { $pen = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(60, 255, 255, 255)), ([Math]::Max(1, $size / 96)); $g.DrawPath($pen, $path) }
  $white = [System.Drawing.Brushes]::White
  if ($glyph -eq 0) { # the brand diamond: a ring and a solid centre
    $c = $size / 2; $o = $w * 0.30; $i = $w * 0.11
    $ring = @([System.Drawing.PointF]::new($c, $c - $o), [System.Drawing.PointF]::new($c + $o, $c), [System.Drawing.PointF]::new($c, $c + $o), [System.Drawing.PointF]::new($c - $o, $c))
    $pen2 = New-Object System.Drawing.Pen ([System.Drawing.Color]::White), ([Math]::Max(1.2, $w * 0.075)); $pen2.LineJoin = 'Round'
    $g.DrawPolygon($pen2, $ring)
    $core = @([System.Drawing.PointF]::new($c, $c - $i), [System.Drawing.PointF]::new($c + $i, $c), [System.Drawing.PointF]::new($c, $c + $i), [System.Drawing.PointF]::new($c - $i, $c))
    $g.FillPolygon($white, $core)
  } else {
    $font = New-Object System.Drawing.Font 'Segoe Fluent Icons', ([float]($w * 0.52)), ([System.Drawing.FontStyle]::Regular), ([System.Drawing.GraphicsUnit]::Pixel)
    $fmt = New-Object System.Drawing.StringFormat; $fmt.Alignment = 'Center'; $fmt.LineAlignment = 'Center'
    $g.DrawString([string][char]$glyph, $font, $white, (New-Object System.Drawing.RectangleF $pad, ($pad + $w * 0.01), $w, $w), $fmt)
  }
  $g.Dispose()
  $bmp
}
function Ico($path, $frames) { # $frames: size -> PNG bytes
  $sizes = $frames.Keys | Sort-Object
  $ms = New-Object System.IO.MemoryStream; $bw = New-Object System.IO.BinaryWriter $ms
  $bw.Write([uint16]0); $bw.Write([uint16]1); $bw.Write([uint16]$sizes.Count)
  $offset = 6 + 16 * $sizes.Count
  foreach ($s in $sizes) {
    $bytes = $frames[$s]
    $bw.Write([byte]($(if ($s -ge 256) { 0 } else { $s }))); $bw.Write([byte]($(if ($s -ge 256) { 0 } else { $s })))
    $bw.Write([byte]0); $bw.Write([byte]0); $bw.Write([uint16]1); $bw.Write([uint16]32); $bw.Write([uint32]$bytes.Length); $bw.Write([uint32]$offset)
    $offset += $bytes.Length
  }
  foreach ($s in $sizes) { $bw.Write($frames[$s]) }
  [System.IO.File]::WriteAllBytes($path, $ms.ToArray())
}
$sheet = New-Object System.Drawing.Bitmap 1280, 560
$sg = [System.Drawing.Graphics]::FromImage($sheet); $sg.Clear((Rgb '1C1B2A')); $sg.InterpolationMode = 'HighQualityBicubic'
$label = New-Object System.Drawing.Font 'Segoe UI', 11
$n = 0
foreach ($a in $apps) {
  $name = $a[0]; $frames = @{}
  foreach ($s in 16, 24, 32, 48, 64, 256) {
    $bmp = Tile $s $a[1] $a[2] $a[3]
    $ms = New-Object System.IO.MemoryStream; $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png); $frames[$s] = $ms.ToArray()
    if ($s -eq 256) { $col = $n % 5; $row = [Math]::Floor($n / 5); $sg.DrawImage($bmp, 24 + $col * 252, 20 + $row * 180, 128, 128); $sg.DrawString(([string]($name -replace '^Shellarchy', '')), $label, [System.Drawing.Brushes]::White, 24 + $col * 252, 152 + $row * 180) }
    if ($s -eq 32) { $sg.DrawImage($bmp, 170 + ($n % 5) * 252, 20 + [Math]::Floor($n / 5) * 180, 32, 32) }
    if ($s -eq 16) { $sg.DrawImage($bmp, 170 + ($n % 5) * 252, 70 + [Math]::Floor($n / 5) * 180, 16, 16) }
    $bmp.Dispose()
  }
  Ico (Join-Path $out "$name.ico") $frames
  [System.IO.File]::WriteAllText((Join-Path $out "$name.rc"), "1 ICON `"$name.ico`"`r`n", [System.Text.Encoding]::ASCII)
  $n++
}
$sheet.Save((Join-Path $out 'sheet.png'))
"$n icons in $out"
