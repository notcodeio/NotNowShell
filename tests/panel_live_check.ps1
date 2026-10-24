param([string]$OutputDirectory = 'build-codex')
$panelOutput = [IO.Path]::GetFullPath((Join-Path (Split-Path $PSScriptRoot -Parent) $OutputDirectory))
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type @'
using System;
using System.Runtime.InteropServices;
public class CodexPanelLive {
 [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left,top,right,bottom; }
 [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
 [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string c,string t);
 [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowEx(IntPtr p,IntPtr a,string c,string t);
 [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr GetProp(IntPtr w,string n);
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr w,out RECT r);
 [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr w);
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr w,out uint pid);
 [DllImport("user32.dll")] public static extern bool SystemParametersInfo(uint a,uint b,out RECT r,uint f);
}
'@
[CodexPanelLive]::SetProcessDPIAware() | Out-Null
function Read-DesktopState {
 $area = New-Object CodexPanelLive+RECT
 [CodexPanelLive]::SystemParametersInfo(48,0,[ref]$area,0) | Out-Null
 $bars = @()
 $after = [IntPtr]::Zero
 do {
  $after = [CodexPanelLive]::FindWindowEx([IntPtr]::Zero,$after,'Shell_TrayWnd',[NullString]::Value)
  if ($after -ne [IntPtr]::Zero) {
   $ownerPid = [uint32]0
   [CodexPanelLive]::GetWindowThreadProcessId($after,[ref]$ownerPid) | Out-Null
   $bars += "$after/$ownerPid/$([CodexPanelLive]::IsWindowVisible($after))"
  }
 } while ($after -ne [IntPtr]::Zero)
 return "$($area.left),$($area.top),$($area.right),$($area.bottom);$($bars -join ';')"
}
$initialState = Read-DesktopState
tasklist /FI 'IMAGENAME eq Shellarchy.exe'
$helper = Start-Process -FilePath (Join-Path $panelOutput 'panel-regressions.exe') -ArgumentList 'live' -WindowStyle Hidden -PassThru -RedirectStandardOutput (Join-Path $panelOutput 'live-panel.log')
$helperHandle = $helper.Handle
foreach ($stage in @(1,2)) {
 $timer = [Diagnostics.Stopwatch]::StartNew()
 do {
  $window = [CodexPanelLive]::FindWindow('Shellarchy.CodexLivePanel',[NullString]::Value)
  $actual = if ($window -ne [IntPtr]::Zero) { [CodexPanelLive]::GetProp($window,'Shellarchy.CodexLiveStage').ToInt64() } else { 0 }
  if ($actual -eq $stage) { break }
  Start-Sleep -Milliseconds 30
 } while ($timer.ElapsedMilliseconds -lt 9000 -and !$helper.HasExited)
 if ($actual -ne $stage) { throw "Live stage $stage unavailable" }
 $rect = New-Object CodexPanelLive+RECT
 [CodexPanelLive]::GetWindowRect($window,[ref]$rect) | Out-Null
 $bitmap = New-Object Drawing.Bitmap(($rect.right-$rect.left),($rect.bottom-$rect.top))
 $graphics = [Drawing.Graphics]::FromImage($bitmap)
 $graphics.CopyFromScreen($rect.left,$rect.top,0,0,$bitmap.Size)
 $bitmap.Save((Join-Path $panelOutput "panel-live-$stage.png"),[Drawing.Imaging.ImageFormat]::Png)
 $graphics.Dispose()
 $bitmap.Dispose()
}
$helper.WaitForExit(10000) | Out-Null
$helper.Refresh()
$finalState = Read-DesktopState
Get-Content (Join-Path $panelOutput 'live-panel.log')
"desktop-before=$initialState"
"desktop-after=$finalState"
"desktop-restored=$($initialState -eq $finalState)"
"helper-exit=$($helper.ExitCode)"
if ($helper.ExitCode -ne 0 -or $initialState -ne $finalState) { exit 1 }
