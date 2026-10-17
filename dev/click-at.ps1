param([int]$X, [int]$Y, [string]$Button = 'right')
Add-Type -TypeDefinition 'using System.Runtime.InteropServices; public static class AetherMouse { [DllImport("user32.dll")] public static extern bool SetProcessDPIAware(); [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y); [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint x, uint y, uint d, System.UIntPtr e); }'
[AetherMouse]::SetProcessDPIAware() | Out-Null
[AetherMouse]::SetCursorPos($X, $Y) | Out-Null
Start-Sleep -Milliseconds 150
if ($Button -eq 'right') { [AetherMouse]::mouse_event(8,0,0,0,[UIntPtr]::Zero); [AetherMouse]::mouse_event(16,0,0,0,[UIntPtr]::Zero) }
else { [AetherMouse]::mouse_event(2,0,0,0,[UIntPtr]::Zero); [AetherMouse]::mouse_event(4,0,0,0,[UIntPtr]::Zero) }
