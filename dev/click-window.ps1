param([string]$Class, [int]$X, [int]$Y, [string]$Button = 'left')
# Real mouse click at (X, Y) physical pixels inside a visible window of the given class (offset from its top-left
# corner, as measured on a shot-window.ps1 screenshot). Brings the window to front first, refuses if another window
# covers the point, then puts the cursor back. Moves the owner's cursor for a moment: use only on NotNow windows.
Add-Type -TypeDefinition 'using System; using System.Runtime.InteropServices; public static class NotNowClick { [StructLayout(LayoutKind.Sequential)] public struct R { public int l,t,r,b; } [StructLayout(LayoutKind.Sequential)] public struct P { public int x,y; } [DllImport("user32.dll")] public static extern bool SetProcessDPIAware(); [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowW(string c, string t); [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out R r); [DllImport("user32.dll")] public static extern IntPtr WindowFromPoint(P p); [DllImport("user32.dll")] public static extern IntPtr GetAncestor(IntPtr h, uint f); [DllImport("user32.dll")] public static extern void SwitchToThisWindow(IntPtr h, bool alt); [DllImport("user32.dll")] public static extern bool GetCursorPos(out P p); [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y); [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint x, uint y, uint d, UIntPtr e); }'
[NotNowClick]::SetProcessDPIAware() | Out-Null
$h = [NotNowClick]::FindWindowW($Class, [NullString]::Value)
if ($h -eq [IntPtr]::Zero) { Write-Error "no window of class $Class"; exit 1 }
[NotNowClick]::SwitchToThisWindow($h, $true)
Start-Sleep -Milliseconds 400
$r = New-Object NotNowClick+R
[NotNowClick]::GetWindowRect($h, [ref]$r) | Out-Null
$p = New-Object NotNowClick+P
$p.x = $r.l + $X; $p.y = $r.t + $Y
$hit = [NotNowClick]::GetAncestor([NotNowClick]::WindowFromPoint($p), 2)
if ($hit -ne $h) { Write-Error "point $($p.x),$($p.y) is covered by another window"; exit 1 }
$old = New-Object NotNowClick+P
[NotNowClick]::GetCursorPos([ref]$old) | Out-Null
[NotNowClick]::SetCursorPos($p.x, $p.y) | Out-Null
Start-Sleep -Milliseconds 120
if ($Button -eq 'right') { [NotNowClick]::mouse_event(8,0,0,0,[UIntPtr]::Zero); [NotNowClick]::mouse_event(16,0,0,0,[UIntPtr]::Zero) }
else { [NotNowClick]::mouse_event(2,0,0,0,[UIntPtr]::Zero); [NotNowClick]::mouse_event(4,0,0,0,[UIntPtr]::Zero) }
Start-Sleep -Milliseconds 120
[NotNowClick]::SetCursorPos($old.x, $old.y) | Out-Null
"clicked $Class at $($p.x),$($p.y)"
