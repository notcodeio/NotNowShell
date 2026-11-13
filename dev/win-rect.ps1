param([string]$Class)
Add-Type -TypeDefinition 'using System; using System.Runtime.InteropServices; public static class NotNowWin { [StructLayout(LayoutKind.Sequential)] public struct R { public int l,t,r,b; } [DllImport("user32.dll")] public static extern bool SetProcessDPIAware(); [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowW(string c, string t); [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out R r); }'
[NotNowWin]::SetProcessDPIAware() | Out-Null
$h = [NotNowWin]::FindWindowW($Class, [NullString]::Value)
$r = New-Object NotNowWin+R
[NotNowWin]::GetWindowRect($h, [ref]$r) | Out-Null
"$Class $($r.l) $($r.t) $($r.r) $($r.b) width=$($r.r-$r.l)"
