param([string]$Out = (Join-Path $env:TEMP 'nn-sandbox.png'), [switch]$NoFront)
# Screenshot of the Windows Sandbox window only (host side). Same method as dev/shot-window.ps1 (CopyFromScreen of the window rect).
Add-Type -TypeDefinition 'using System; using System.Runtime.InteropServices; public static class SB { [StructLayout(LayoutKind.Sequential)] public struct R { public int l,t,r,b; } [DllImport("user32.dll")] public static extern bool SetProcessDPIAware(); [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out R r); [DllImport("user32.dll")] public static extern void SwitchToThisWindow(IntPtr h, bool a); [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h); [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c); }'
[SB]::SetProcessDPIAware() | Out-Null
$p = Get-Process WindowsSandboxRemoteSession -ErrorAction Stop | Select-Object -First 1
$h = $p.MainWindowHandle
if ([SB]::IsIconic($h)) { [SB]::ShowWindow($h, 9) | Out-Null }
if (!$NoFront) { [SB]::SwitchToThisWindow($h, $true); Start-Sleep -Milliseconds 600 }
$r = New-Object SB+R; [SB]::GetWindowRect($h, [ref]$r) | Out-Null
Add-Type -AssemblyName System.Drawing
$w = $r.r - $r.l; $hh = $r.b - $r.t
$b = New-Object Drawing.Bitmap $w, $hh; $g = [Drawing.Graphics]::FromImage($b)
$g.CopyFromScreen($r.l, $r.t, 0, 0, $b.Size); $b.Save($Out, [Drawing.Imaging.ImageFormat]::Png); $g.Dispose(); $b.Dispose()
"$Out rect=$($r.l),$($r.t),$($r.r),$($r.b)"
