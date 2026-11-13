param([string]$Class, [string]$Out, [int]$Margin = 0)
# Screenshot of a visible top-level window by class (e.g. NotNow.SettingsWindow), DPI aware. Copies the screen,
# so DirectComposition windows (black in PrintWindow) come out right. Prints the saved path and the window rect.
Add-Type -TypeDefinition 'using System; using System.Runtime.InteropServices; public static class NotNowShot { [StructLayout(LayoutKind.Sequential)] public struct R { public int l,t,r,b; } [DllImport("user32.dll")] public static extern bool SetProcessDPIAware(); [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowW(string c, string t); [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out R r); [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h); [DllImport("user32.dll")] public static extern void SwitchToThisWindow(IntPtr h, bool alt); [StructLayout(LayoutKind.Sequential)] public struct P { public int x,y; } [DllImport("user32.dll")] public static extern IntPtr WindowFromPoint(P p); [DllImport("user32.dll")] public static extern IntPtr GetAncestor(IntPtr h, uint f); }'
[NotNowShot]::SetProcessDPIAware() | Out-Null
$h = [NotNowShot]::FindWindowW($Class, [NullString]::Value)
if ($h -eq [IntPtr]::Zero) { Write-Error "no window of class $Class"; exit 1 }
if (-not [NotNowShot]::IsWindowVisible($h)) { Write-Error "window $Class is hidden: open it first"; exit 1 }
[NotNowShot]::SwitchToThisWindow($h, $true) # bring it in front of the Claude window (no synthetic keys)
Start-Sleep -Milliseconds 400
$r = New-Object NotNowShot+R
[NotNowShot]::GetWindowRect($h, [ref]$r) | Out-Null
$c = New-Object NotNowShot+P
$c.x = [int](($r.l + $r.r) / 2); $c.y = [int](($r.t + $r.b) / 2)
if ([NotNowShot]::GetAncestor([NotNowShot]::WindowFromPoint($c), 2) -ne $h) { Write-Warning "window $Class is covered by another window: the shot shows what is on top" }
$x = $r.l - $Margin; $y = $r.t - $Margin; $w = $r.r - $r.l + 2 * $Margin; $hgt = $r.b - $r.t + 2 * $Margin
if (-not $Out) { $Out = Join-Path $env:TEMP ("nn-shot-" + $Class.Replace('.', '-') + ".png") }
Add-Type -AssemblyName System.Drawing
$bmp = New-Object System.Drawing.Bitmap $w, $hgt
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($x, $y, 0, 0, $bmp.Size)
$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $bmp.Dispose()
"$Out rect=$($r.l),$($r.t),$($r.r),$($r.b)"
