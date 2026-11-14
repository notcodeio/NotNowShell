# Helpers that run INSIDE the sandbox (dot-source: . C:\guest\lib.ps1).
Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices; using System.Text;
public static class NN {
  [StructLayout(LayoutKind.Sequential)] public struct R { public int l,t,r,b; }
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowW(string c, string t);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out R r);
  [DllImport("user32.dll")] public static extern bool SystemParametersInfoW(uint a, uint b, out R r, uint f);
  [DllImport("user32.dll")] public static extern int GetSystemMetrics(int i);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte sc, uint f, UIntPtr e);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint x, uint y, uint d, UIntPtr e);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern int GetWindowTextW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
  public delegate bool EP(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EP p, IntPtr l);
  public static string Windows() { var sb = new StringBuilder(); EnumWindows((h, l) => { if (!IsWindowVisible(h)) return true; var c = new StringBuilder(256); GetClassNameW(h, c, 256); var t = new StringBuilder(256); GetWindowTextW(h, t, 256); R r; GetWindowRect(h, out r); sb.AppendLine(c + " | " + t + " | " + r.l + "," + r.t + "," + r.r + "," + r.b); return true; }, IntPtr.Zero); return sb.ToString(); }
  public static string Fg() { var h = GetForegroundWindow(); var c = new StringBuilder(256); GetClassNameW(h, c, 256); var t = new StringBuilder(256); GetWindowTextW(h, t, 256); return c + " | " + t; }
  public static void Chord(params byte[] keys) { foreach (var k in keys) keybd_event(k, 0, 0, UIntPtr.Zero); System.Threading.Thread.Sleep(80); for (int i = keys.Length - 1; i >= 0; i--) keybd_event(keys[i], 0, 2, UIntPtr.Zero); }
  public static void Click(int x, int y) { SetCursorPos(x, y); System.Threading.Thread.Sleep(100); mouse_event(2,0,0,0,UIntPtr.Zero); mouse_event(4,0,0,0,UIntPtr.Zero); }
}
'@
[NN]::SetProcessDPIAware() | Out-Null
Add-Type -AssemblyName System.Drawing
New-Item -ItemType Directory -Force -Path C:\results\shots | Out-Null
function Shot($name) {
    $w = [NN]::GetSystemMetrics(0); $h = [NN]::GetSystemMetrics(1)
    $b = New-Object Drawing.Bitmap $w, $h; $g = [Drawing.Graphics]::FromImage($b)
    $g.CopyFromScreen(0, 0, 0, 0, $b.Size); $b.Save("C:\results\shots\$name.png"); $g.Dispose(); $b.Dispose(); "shot $name ${w}x$h"
}
function WorkArea { $r = New-Object NN+R; [NN]::SystemParametersInfoW(0x30, 0, [ref]$r, 0) | Out-Null; "workarea=$($r.l),$($r.t),$($r.r),$($r.b) screen=$([NN]::GetSystemMetrics(0))x$([NN]::GetSystemMetrics(1))" }
function Taskbar {
    $h = [NN]::FindWindowW('Shell_TrayWnd', $null); if ($h -eq [IntPtr]::Zero) { return 'Shell_TrayWnd: none' }
    $r = New-Object NN+R; [NN]::GetWindowRect($h, [ref]$r) | Out-Null
    "Shell_TrayWnd visible=$([NN]::IsWindowVisible($h)) rect=$($r.l),$($r.t),$($r.r),$($r.b)"
}
function Pfn { (Get-AppxPackage -Name 'NotNow.NotNowShell.Dev' | Select-Object -First 1).PackageFamilyName }
function StartNN { Start-Process "shell:AppsFolder\$(Pfn)!NotNowShell" }
function NNProcs { Get-Process | Where-Object { $_.Name -like 'NotNow*' } | Select-Object Name, Id, @{n='path';e={$_.Path}} | Format-Table -AutoSize | Out-String }
function Reg($path, $name) { try { (Get-ItemProperty -Path $path -Name $name -ErrorAction Stop).$name } catch { '<none>' } }
function PkgRoot { "$env:LOCALAPPDATA\Packages\$(Pfn)" }
function Vk($s) { switch ($s) { 'ctrl' {0x11} 'alt' {0x12} 'shift' {0x10} 'esc' {0x1B} 'win' {0x5B} 'tab' {0x09} 'enter' {0x0D} 'space' {0x20} default { [byte][char]$s.ToUpper() } } }
function Keys([string]$combo) { [NN]::Chord(([byte[]]($combo.Split('+') | ForEach-Object { Vk $_ }))) }
function Full { "--- $(Get-Date -f HH:mm:ss)"; Taskbar; WorkArea; NNProcs; "fg: $([NN]::Fg())" }
function StartupState {
    $k = "HKCU:\Software\Classes\Local Settings\Software\Microsoft\Windows\CurrentVersion\AppModel\SystemAppData\$(Pfn)\NotNowShellStartup"
    "StartupTask key: " + $(if (Test-Path $k) { (Get-ItemProperty $k | Out-String).Trim() } else { '<absent>' })
    Get-ChildItem "HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\*" -EA 0 | % { $p = $_; $p.GetValueNames() | ? { $_ -like '*NotNow*' } | % { "StartupApproved $($p.PSChildName) $_ = " + (($p.GetValue($_) | % { '{0:x2}' -f $_ }) -join ' ') } }
    "Run key: " + (Reg 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' 'NotNow')
}
function Ini { $f = Get-ChildItem "$(PkgRoot)\LocalCache" -Recurse -Filter notnow.ini -EA 0 | Select-Object -First 1; if ($f) { $f.FullName; Get-Content $f.FullName } else { 'notnow.ini: none under LocalCache' } }
function SnapState {
    $k = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced'
    "Snap: EnableSnapAssistFlyout=$(Reg $k EnableSnapAssistFlyout) SnapAssist=$(Reg $k SnapAssist) EnableSnapBar=$(Reg $k EnableSnapBar) WindowArrangementActive=$(Reg 'HKCU:\Control Panel\Desktop' WindowArrangementActive)"
}
function ThemeState { "Theme: AppsUseLightTheme=$(Reg 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize' AppsUseLightTheme) SystemUsesLightTheme=$(Reg 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize' SystemUsesLightTheme)" }
function Launch($q, $tag) {
    Add-Type -AssemblyName System.Windows.Forms
    $before = @(Get-Process | % Id)
    Keys 'win+space'; Start-Sleep 2
    [Windows.Forms.SendKeys]::SendWait($q); Start-Sleep 2; Shot "launch-$tag-typed"
    [Windows.Forms.SendKeys]::SendWait('{ENTER}'); Start-Sleep 6; Shot "launch-$tag"
    Get-CimInstance Win32_Process | ? { $before -notcontains $_.ProcessId } | % { $pp = Get-Process -Id $_.ParentProcessId -EA 0; "NEW $($_.Name) pid=$($_.ProcessId) parent=$($pp.Name)($($_.ParentProcessId)) cmd=$($_.CommandLine)" }
}
function Launch2($q, $tag, $downs = 0) {
    Add-Type -AssemblyName System.Windows.Forms
    $before = @(Get-Process | % Id)
    Keys 'win+space'; Start-Sleep 2
    [Windows.Forms.SendKeys]::SendWait($q); Start-Sleep 2
    for ($i = 0; $i -lt $downs; $i++) { [Windows.Forms.SendKeys]::SendWait('{DOWN}'); Start-Sleep -Milliseconds 300 }
    Shot "launch-$tag-typed"
    [Windows.Forms.SendKeys]::SendWait('{ENTER}'); Start-Sleep 6; Shot "launch-$tag"
    Get-CimInstance Win32_Process | ? { $before -notcontains $_.ProcessId } | % { $pp = Get-Process -Id $_.ParentProcessId -EA 0; "NEW $($_.Name) pid=$($_.ProcessId) parent=$($pp.Name)($($_.ParentProcessId)) cmd=$($_.CommandLine)" }
}
function LauncherOpen { $h = [NN]::FindWindowW('NotNow.Launcher', $null); $h -ne [IntPtr]::Zero -and [NN]::IsWindowVisible($h) }
function Launch3($q, $tag, $tab = $false, $downs = 0) {
    Add-Type -AssemblyName System.Windows.Forms
    if (LauncherOpen) { [Windows.Forms.SendKeys]::SendWait('{ESC}'); Start-Sleep 1 }
    $before = @(Get-Process | ForEach-Object { $_.Id })
    Keys 'win+space'; Start-Sleep 2
    "launcher open: $(LauncherOpen)"
    if ($tab) { [Windows.Forms.SendKeys]::SendWait('{TAB}'); Start-Sleep 1 }
    [Windows.Forms.SendKeys]::SendWait($q); Start-Sleep 2
    for ($i = 0; $i -lt $downs; $i++) { [Windows.Forms.SendKeys]::SendWait('{DOWN}'); Start-Sleep -Milliseconds 300 }
    Shot "launch-$tag-typed"
    [Windows.Forms.SendKeys]::SendWait('{ENTER}'); Start-Sleep 6; Shot "launch-$tag"
    "launcher still open: $(LauncherOpen)"
    Get-CimInstance Win32_Process | Where-Object { $before -notcontains $_.ProcessId } | ForEach-Object { $pp = Get-Process -Id $_.ParentProcessId -EA 0; "NEW $($_.Name) pid=$($_.ProcessId) parent=$($pp.Name)($($_.ParentProcessId)) cmd=$($_.CommandLine)" }
}
Add-Type -TypeDefinition 'using System; using System.Runtime.InteropServices; public static class Pk { [DllImport("kernel32.dll")] public static extern int GetPackageFamilyName(IntPtr h, ref uint len, IntPtr buf); [DllImport("kernel32.dll")] public static extern IntPtr OpenProcess(uint a, bool i, int pid); [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h); public static string Has(int pid) { var h = OpenProcess(0x1000, false, pid); if (h == IntPtr.Zero) return "noaccess"; uint n = 0; int r = GetPackageFamilyName(h, ref n, IntPtr.Zero); CloseHandle(h); return r == 15700 ? "NO package identity" : (r == 122 ? "HAS package identity" : "rc=" + r); } }'
function PkgOf($name) { Get-Process $name -EA 0 | ForEach-Object { "$($_.Name) pid=$($_.Id): $([Pk]::Has($_.Id))" } }
Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices;
public static class Res {
  [StructLayout(LayoutKind.Sequential, CharSet=CharSet.Ansi)] public struct DM { [MarshalAs(UnmanagedType.ByValTStr, SizeConst=32)] public string dmDeviceName; public short dmSpecVersion, dmDriverVersion, dmSize, dmDriverExtra; public int dmFields; public int px, py; public int dmDisplayOrientation, dmDisplayFixedOutput; public short dmColor, dmDuplex, dmYResolution, dmTTOption, dmCollate; [MarshalAs(UnmanagedType.ByValTStr, SizeConst=32)] public string dmFormName; public short dmLogPixels; public int dmBitsPerPel, dmPelsWidth, dmPelsHeight, dmDisplayFlags, dmDisplayFrequency, dmICMMethod, dmICMIntent, dmMediaType, dmDitherType, dmReserved1, dmReserved2, dmPanningWidth, dmPanningHeight; }
  [DllImport("user32.dll", CharSet=CharSet.Ansi)] public static extern bool EnumDisplaySettings(string d, int m, ref DM dm);
  [DllImport("user32.dll", CharSet=CharSet.Ansi)] public static extern int ChangeDisplaySettings(ref DM dm, int f);
  public static string Set(int w, int h) { DM dm = new DM(); dm.dmSize = (short)Marshal.SizeOf(typeof(DM)); EnumDisplaySettings(null, -1, ref dm); dm.dmPelsWidth = w; dm.dmPelsHeight = h; dm.dmFields = 0x80000 | 0x100000; int r = ChangeDisplaySettings(ref dm, 0); return "ChangeDisplaySettings rc=" + r; }
  public static string List() { DM dm = new DM(); dm.dmSize = (short)Marshal.SizeOf(typeof(DM)); var s = new System.Collections.Generic.List<string>(); for (int i = 0; EnumDisplaySettings(null, i, ref dm); i++) s.Add(dm.dmPelsWidth + "x" + dm.dmPelsHeight); return string.Join(" ", new System.Collections.Generic.HashSet<string>(s)); }
}
'@
