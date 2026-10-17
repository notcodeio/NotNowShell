param([string]$Class)
Add-Type -TypeDefinition 'using System; using System.Runtime.InteropServices; public static class AetherWin { [StructLayout(LayoutKind.Sequential)] public struct R { public int l,t,r,b; } [DllImport("user32.dll")] public static extern bool SetProcessDPIAware(); [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowW(string c, string t); [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out R r); }'
[AetherWin]::SetProcessDPIAware() | Out-Null
$h = [AetherWin]::FindWindowW($Class, $null)
$r = New-Object AetherWin+R
[AetherWin]::GetWindowRect($h, [ref]$r) | Out-Null
"$Class $($r.l) $($r.t) $($r.r) $($r.b) width=$($r.r-$r.l)"
