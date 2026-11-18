param([string]$Out, [string]$Config = (Join-Path $PSScriptRoot '..\build\notnow.ini'))
# A snapshot of what a user would notice after sleep, a resolution change, a power cut or a sign-in: is NotNow running, where
# its bars are, the work area of every monitor, the Windows taskbar, app windows left outside every screen, crash dumps and the
# recovery journal. Writes JSON (default: %TEMP%\nn-state-<time>.json) and prints a short summary. Compare two with
# dev/state-compare.ps1. Reads only; DPI aware (physical pixels).
$ErrorActionPreference = 'Stop'
Add-Type -TypeDefinition @'
using System; using System.Text; using System.Collections.Generic; using System.Runtime.InteropServices;
public static class NnState {
  [StructLayout(LayoutKind.Sequential)] public struct R { public int l, t, r, b; }
  public delegate bool CB(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool EnumWindows(CB cb, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out R r);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
  [DllImport("user32.dll")] public static extern int GetWindowLongW(IntPtr h, int i);
  [DllImport("user32.dll")] public static extern IntPtr GetWindow(IntPtr h, uint c);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr h, int a, out int v, int s);
  [DllImport("user32.dll")] public static extern uint GetGuiResources(IntPtr p, uint f);
  [StructLayout(LayoutKind.Sequential, CharSet=CharSet.Unicode)] public struct MI { public int size; public R mon, work; public int flags; [MarshalAs(UnmanagedType.ByValTStr, SizeConst=32)] public string dev; }
  public delegate bool MCB(IntPtr m, IntPtr dc, ref R r, IntPtr d);
  [DllImport("user32.dll")] public static extern bool EnumDisplayMonitors(IntPtr dc, IntPtr clip, MCB cb, IntPtr d);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern bool GetMonitorInfoW(IntPtr m, ref MI i);
  // Per-monitor aware on this thread: a process that is only system aware (SetProcessDPIAware, PowerShell itself) gets coordinates
  // scaled by the DPI it started with, so a second monitor at another scale or a new resolution reads wrong (seen 18.11.2026).
  [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr c);
  public static void Exact() { SetThreadDpiAwarenessContext(new IntPtr(-4)); }
  public static List<MI> Monitors() { // asked fresh every time (System.Windows.Forms.Screen keeps a stale list in a script)
    Exact();
    var o = new List<MI>();
    EnumDisplayMonitors(IntPtr.Zero, IntPtr.Zero, (IntPtr m, IntPtr dc, ref R r, IntPtr d) => { var i = new MI(); i.size = Marshal.SizeOf(typeof(MI)); if (GetMonitorInfoW(m, ref i)) o.Add(i); return true; }, IntPtr.Zero);
    return o;
  }
  public class Win { public string Class, Title; public int L, T, Rt, B; public bool Visible, Minimized; public uint Pid; }
  public static List<Win> Windows() {
    Exact();
    var o = new List<Win>();
    EnumWindows((h, l) => {
      var c = new StringBuilder(256); GetClassNameW(h, c, 256);
      var t = new StringBuilder(256); GetWindowTextW(h, t, 256);
      R r; GetWindowRect(h, out r); uint pid; GetWindowThreadProcessId(h, out pid);
      int cloaked = 0; DwmGetWindowAttribute(h, 14, out cloaked, 4);
      bool app = IsWindowVisible(h) && cloaked == 0 && (GetWindowLongW(h, -20) & 0x80) == 0 && GetWindow(h, 4) == IntPtr.Zero && t.Length > 0;
      string cls = c.ToString();
      if (app || cls.StartsWith("NotNow") || cls.StartsWith("Shell_")) o.Add(new Win { Class = cls, Title = t.ToString(), L = r.l, T = r.t, Rt = r.r, B = r.b, Visible = IsWindowVisible(h), Minimized = IsIconic(h), Pid = pid });
      return true; }, IntPtr.Zero);
    return o;
  }
}
'@
[NnState]::SetProcessDPIAware() | Out-Null
$now = Get-Date
if (-not $Out) { $Out = Join-Path $env:TEMP ('nn-state-' + $now.ToString('yyyyMMdd-HHmmss') + '.json') }
$Config = [IO.Path]::GetFullPath($Config)

$screens = [NnState]::Monitors()
$monitors = @($screens | ForEach-Object {
    [pscustomobject]@{ Name = $_.dev; Primary = ($_.flags -band 1) -ne 0
        Bounds = "$($_.mon.l),$($_.mon.t),$($_.mon.r),$($_.mon.b)"
        Work = "$($_.work.l),$($_.work.t),$($_.work.r),$($_.work.b)" } })
$processes = @(Get-Process -Name NotNow* -ErrorAction SilentlyContinue | ForEach-Object {
    [pscustomobject]@{ Name = $_.ProcessName; Pid = $_.Id; Started = $_.StartTime.ToString('o'); MemoryMB = [math]::Round($_.WorkingSet64 / 1MB, 1)
        Handles = $_.HandleCount; Gdi = [NnState]::GetGuiResources($_.Handle, 0); User = [NnState]::GetGuiResources($_.Handle, 1) } })
$all = [NnState]::Windows()
$inside = {
    param($w)
    foreach ($s in $screens) {
        if ($w.L -lt $s.mon.r -and $w.Rt -gt $s.mon.l -and $w.T -lt $s.mon.b -and $w.B -gt $s.mon.t) { return $true }
    }
    return $false
}
$panels = @($all | Where-Object { $_.Class -eq 'NotNow.Panel' -and $_.Visible } | ForEach-Object { "$($_.L),$($_.T),$($_.Rt),$($_.B)" })
# Explorer's taskbars only: with `[tray] takeover=1` NotNow has a Shell_TrayWnd of its own, hidden with the panel when it auto-hides.
$ownPids = @($processes | ForEach-Object { [uint32]$_.Pid })
$taskbars = @($all | Where-Object { $_.Class -in 'Shell_TrayWnd', 'Shell_SecondaryTrayWnd' -and $ownPids -notcontains $_.Pid } | ForEach-Object { [pscustomobject]@{ Class = $_.Class; Visible = $_.Visible } })
$apps = @($all | Where-Object { -not $_.Class.StartsWith('NotNow') -and -not $_.Class.StartsWith('Shell_') -and $_.Visible })
$lost = @($apps | Where-Object { -not $_.Minimized -and -not (& $inside $_) } | ForEach-Object { "$($_.Title) [$($_.Class)] $($_.L),$($_.T),$($_.Rt),$($_.B)" })
$crashDir = Join-Path $env:LOCALAPPDATA 'NotNow\crashes'
$dumps = @(Get-ChildItem $crashDir -Filter *.dmp -ErrorAction SilentlyContinue | Sort-Object LastWriteTime)
$log = "$Config.log"
$logErrors = @(Get-Content $log -Tail 300 -ErrorAction SilentlyContinue | Where-Object { $_ -match 'error|fail|crash|cannot' } | ForEach-Object { [string]$_ })
$wake = Get-WinEvent -FilterHashtable @{ LogName = 'System'; ProviderName = 'Microsoft-Windows-Power-Troubleshooter'; Id = 1 } -MaxEvents 1 -ErrorAction SilentlyContinue
$boot = (Get-CimInstance Win32_OperatingSystem).LastBootUpTime

$state = [pscustomobject]@{
    Time = $now.ToString('o'); LastBoot = $boot.ToString('o'); LastWake = if ($wake) { $wake.TimeCreated.ToString('o') } else { '' }
    Config = $Config; Monitors = $monitors; Processes = $processes; Panels = $panels
    GlassWindows = @($all | Where-Object { $_.Class -eq 'NotNow.Glass' -and $_.Visible }).Count
    Taskbars = $taskbars; AppWindows = $apps.Count; LostWindows = $lost
    Journal = Test-Path "$Config.recovery"; Dumps = $dumps.Count; NewestDump = if ($dumps) { $dumps[-1].LastWriteTime.ToString('o') } else { '' }
    LogErrorLines = $logErrors.Count; LastLogErrors = @($logErrors | Select-Object -Last 5)
}
$state | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $Out -Encoding UTF8
"snapshot: $Out"
"NotNow processes: $($processes.Count) (core pid $(($processes | Where-Object Name -eq 'NotNow' | Select-Object -First 1).Pid))"
"monitors: " + (($monitors | ForEach-Object { "$($_.Name) bounds $($_.Bounds) work $($_.Work)" }) -join ' | ')
"panels visible: $($panels.Count); glass windows: $($state.GlassWindows); app windows: $($apps.Count); outside every screen: $($lost.Count)"
"Windows taskbar: " + (($taskbars | ForEach-Object { "$($_.Class)=$(if ($_.Visible) { 'shown' } else { 'hidden' })" }) -join ', ')
"recovery journal present: $($state.Journal); crash dumps: $($dumps.Count); error lines in the last 300 of the log: $($logErrors.Count)"
