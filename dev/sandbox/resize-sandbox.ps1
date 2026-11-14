param([int]$Width = 1366, [int]$Height = 768)
# Host side: resizes the Windows Sandbox window so that the sandbox desktop (client area) gets about $Width x $Height physical pixels.
Add-Type -TypeDefinition 'using System; using System.Runtime.InteropServices; public static class RS { [StructLayout(LayoutKind.Sequential)] public struct R { public int l,t,r,b; } [DllImport("user32.dll")] public static extern bool SetProcessDPIAware(); [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int w, int hh, uint f); [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out R r); [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out R r); [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c); }'
[RS]::SetProcessDPIAware() | Out-Null
$h = (Get-Process WindowsSandboxRemoteSession | Select-Object -First 1).MainWindowHandle
[RS]::ShowWindow($h, 9) | Out-Null
$w = New-Object RS+R; $c = New-Object RS+R
[RS]::GetWindowRect($h, [ref]$w) | Out-Null; [RS]::GetClientRect($h, [ref]$c) | Out-Null
$padW = ($w.r - $w.l) - ($c.r - $c.l); $padH = ($w.b - $w.t) - ($c.b - $c.t)
[RS]::SetWindowPos($h, [IntPtr]::Zero, $w.l, $w.t, $Width + $padW, $Height + $padH, 0x14) | Out-Null
"window now $($Width + $padW)x$($Height + $padH) (chrome $padW x $padH)"
