param([string]$Compiler = "$PSScriptRoot\tools\compiler\ziglang\zig.exe", [switch]$Tests,[string]$OutputDirectory='build')
$ErrorActionPreference = 'Stop'
if (!(Test-Path -LiteralPath $Compiler)) { throw 'Compiler missing. Run ./setup-toolchain.ps1 or pass -Compiler with the path to zig.exe.' }
$out = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot $OutputDirectory))
New-Item -ItemType Directory -Force -Path $out | Out-Null
$common = @('-std=c++17', '-O2', '-Wall', '-Wextra', '-Wno-missing-field-initializers', '-Wno-cast-function-type-mismatch', '-DUNICODE', '-D_UNICODE', '-target', 'x86_64-windows-gnu')
$libs = @('-luser32', '-lgdi32', '-lshell32', '-lole32', '-ldwmapi', '-ladvapi32', '-lcomctl32')
Push-Location $PSScriptRoot
try {
    & $Compiler c++ @common src/main.cpp -o "$out\AetherUI.exe" -municode '-Wl,--subsystem,windows' @libs
    if ($LASTEXITCODE) { throw 'Core build failed' }
    & $Compiler c++ @common src/session.cpp -o "$out\AetherUISession.exe" -municode '-Wl,--subsystem,windows' -luser32 -lshell32
    if ($LASTEXITCODE) { throw 'Session entrypoint build failed' }
    foreach ($module in @('windows', 'panel', 'launcher', 'tray', 'settings')) {
        # Everything with its own UI draws with Direct2D; the windows (tiling) module stays free of D2D/D3D imports.
        $extra = if ($module -eq 'windows') { @() } else { @('-luxtheme', '-lwindowscodecs', '-luuid', '-ld2d1', '-ldwrite', '-ld3d11', '-ldxgi', '-ldcomp') }
        & $Compiler c++ @common "src/$module.cpp" -shared -o "$out\$module.dll" @libs @extra
        if ($LASTEXITCODE) { throw "Module build failed: $module" }
    }
    & $Compiler c++ @common src/files.cpp -o "$out\AetherUIFiles.exe" -municode '-Wl,--subsystem,windows' @libs
    if ($LASTEXITCODE) { throw 'File manager build failed' }
    & $Compiler c++ @common src/control.cpp -o "$out\AetherUIControl.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -liphlpapi -lpowrprof -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp
    if ($LASTEXITCODE) { throw 'System controls build failed' }
    & $Compiler c++ @common src/mixer.cpp -o "$out\AetherUIMixer.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -lversion -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp
    if ($LASTEXITCODE) { throw 'Volume mixer build failed' }
    & $Compiler c++ @common src/apps.cpp -o "$out\AetherUIApps.exe" -municode '-Wl,--subsystem,windows' @libs -luuid
    if ($LASTEXITCODE) { throw 'Store helper build failed' }
    Copy-Item config/aetherui.ini "$out\aetherui.example.ini" -Force
    if (!(Test-Path "$out\aetherui.ini")) { Copy-Item config/aetherui.ini "$out\aetherui.ini" }
    if ($Tests) {
        & $Compiler c++ @common tests/unit.cpp -o "$out\unit-tests.exe"
        if ($LASTEXITCODE) { throw 'Test build failed' }
        & "$out\unit-tests.exe"
        if ($LASTEXITCODE) { throw 'Tests failed' }
        & $Compiler c++ @common tests/tiling.cpp -o "$out\tiling-tests.exe" @libs
        if ($LASTEXITCODE) { throw 'Tiling test build failed' }
        & "$out\tiling-tests.exe"
        if ($LASTEXITCODE) { throw 'Tiling tests failed' }
        & $Compiler c++ @common tests/integration.cpp -o "$out\integration-tests.exe" -municode @libs -limm32
        if ($LASTEXITCODE) { throw 'Integration test build failed' }
        & "$out\integration-tests.exe" "$out\AetherUI.exe"
        if ($LASTEXITCODE) { throw 'Integration tests failed' }
        & $Compiler c++ @common tests/audio.cpp -o "$out\audio-tests.exe" @libs -luuid -lversion
        if ($LASTEXITCODE) { throw 'Audio test build failed' }
        & "$out\audio-tests.exe"
        if ($LASTEXITCODE) { throw 'Audio tests failed' }
        & $Compiler c++ @common tests/files_clipboard.cpp -o "$out\files-clipboard-tests.exe" -municode @libs
        if ($LASTEXITCODE) { throw 'Clipboard test build failed' }
        & "$out\files-clipboard-tests.exe" "$out\AetherUIFiles.exe"
        if ($LASTEXITCODE) { throw 'Clipboard tests failed' }
        # Manual QA helper: three plain windows for trying layouts by hand (not run automatically).
        & $Compiler c++ @common tests/live-fixtures.cpp -o "$out\live-fixtures.exe" -municode '-Wl,--subsystem,windows' @libs
        if ($LASTEXITCODE) { throw 'Live fixture build failed' }
        & $Compiler c++ @common tests/hot_swap.cpp -o "$out\hot-swap-tests.exe" -municode @libs
        if ($LASTEXITCODE) { throw 'Hot swap test build failed' }
        & "$out\hot-swap-tests.exe" "$out\AetherUI.exe"
        if ($LASTEXITCODE) { throw 'Hot swap precondition tests failed' }
        & (Join-Path $PSScriptRoot 'tests\optimizer.ps1')
        & (Join-Path $PSScriptRoot 'tests\shell.ps1') -BuildDirectory $OutputDirectory
    }
} finally { Pop-Location }
Write-Host "Built: $out\AetherUI.exe"
