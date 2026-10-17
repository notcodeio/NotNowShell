param([string]$Out, [int]$X, [int]$Y, [int]$W, [int]$H)
Add-Type -TypeDefinition 'using System.Runtime.InteropServices; public static class AetherDpi { [DllImport("user32.dll")] public static extern bool SetProcessDPIAware(); }'
[AetherDpi]::SetProcessDPIAware() | Out-Null
Add-Type -AssemblyName System.Drawing
$bmp = New-Object System.Drawing.Bitmap $W, $H
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($X, $Y, 0, 0, $bmp.Size)
$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
