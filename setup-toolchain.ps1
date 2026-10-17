$ErrorActionPreference = 'Stop'
$tools = Join-Path $PSScriptRoot 'tools'
$compiler = Join-Path $tools 'compiler'
if (Test-Path "$compiler\ziglang\zig.exe") { Write-Host 'Zig toolchain already available'; exit 0 }
New-Item -ItemType Directory -Force -Path $tools | Out-Null
$metadata = Invoke-RestMethod 'https://pypi.org/pypi/ziglang/0.15.2/json'
$asset = $metadata.urls | Where-Object filename -eq 'ziglang-0.15.2-py3-none-win_amd64.whl' | Select-Object -First 1
if (!$asset) { throw 'Pinned Windows compiler package not found' }
$wheel = Join-Path $tools 'zig.whl'
Invoke-WebRequest -Uri $asset.url -OutFile $wheel
$expected = 'ca80dc9c70dbdfdd9ee51d000de3501a95d33d9782ab9ab9b56f700484ebcd83'
if ((Get-FileHash -LiteralPath $wheel -Algorithm SHA256).Hash.ToLowerInvariant() -ne $expected) { throw 'Compiler checksum mismatch' }
Add-Type -AssemblyName System.IO.Compression.FileSystem
[IO.Compression.ZipFile]::ExtractToDirectory($wheel, $compiler)
& "$compiler\ziglang\zig.exe" version
if ($LASTEXITCODE) { throw 'Compiler failed to start' }
