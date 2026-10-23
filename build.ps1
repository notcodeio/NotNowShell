param([string]$Compiler = "$PSScriptRoot\tools\compiler\ziglang\zig.exe", [switch]$Tests,[switch]$DebugInfo,[string]$OutputDirectory='build',[switch]$ElevateClipboardTests,[switch]$Performance,[switch]$Applications,[string]$Browser='',[ValidateRange(3,20)][int]$ApplicationWindows=3,[ValidateRange(1,120)][int]$ApplicationIdleSeconds=30)
$ErrorActionPreference = 'Stop'
if (!(Test-Path -LiteralPath $Compiler)) { throw 'Compiler missing. Run ./setup-toolchain.ps1 or pass -Compiler with the path to zig.exe.' }
if ($Applications -and (!(Test-Path -LiteralPath $Browser -PathType Leaf))) { throw 'Pass -Browser with an explicitly selected installed Chromium browser executable.' }
$out = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot $OutputDirectory))
New-Item -ItemType Directory -Force -Path $out | Out-Null
$common = @('-std=c++17', '-O2', '-Wall', '-Wextra', '-Wno-missing-field-initializers', '-Wno-cast-function-type-mismatch', '-DUNICODE', '-D_UNICODE', '-target', 'x86_64-windows-gnu')
# -DebugInfo: the same code plus a .pdb next to every exe/dll (the exe itself is not changed), so a crash dump of this build can be read with dev/dumpinfo.cpp
if ($DebugInfo) { $common += '-g' }
$libs = @('-luser32', '-lgdi32', '-lshell32', '-lole32', '-ldwmapi', '-ladvapi32', '-lcomctl32')
Push-Location $PSScriptRoot
try {
    & $Compiler c++ @common src/main.cpp -o "$out\Shellarchy.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -loleacc -loleaut32 -lwindowscodecs
    if ($LASTEXITCODE) { throw 'Core build failed' }
    & $Compiler c++ @common src/session.cpp -o "$out\ShellarchySession.exe" -municode '-Wl,--subsystem,windows' -luser32 -lshell32
    if ($LASTEXITCODE) { throw 'Session entrypoint build failed' }
    foreach ($module in @('windows', 'panel', 'launcher', 'tray')) {
        # Everything with its own UI draws with Direct2D; the windows (tiling) module stays free of D2D/D3D imports.
        $extra = if ($module -eq 'windows') { @() } else { @('-luxtheme', '-lwindowscodecs', '-luuid', '-loleaut32', '-ld2d1', '-ldwrite', '-ld3d11', '-ldxgi', '-ldcomp') }
        & $Compiler c++ @common "src/$module.cpp" -shared -o "$out\$module.dll" @libs @extra
        if ($LASTEXITCODE) { throw "Module build failed: $module" }
    }
    & $Compiler c++ @common src/files.cpp -o "$out\ShellarchyFiles.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp
    if ($LASTEXITCODE) { throw 'File manager build failed' }
    & $Compiler c++ @common src/control.cpp -o "$out\ShellarchyControl.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -liphlpapi -lpowrprof -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp
    if ($LASTEXITCODE) { throw 'System controls build failed' }
    & $Compiler c++ @common src/mixer.cpp -o "$out\ShellarchyMixer.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -lversion -loleacc -loleaut32 -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp
    if ($LASTEXITCODE) { throw 'Volume mixer build failed' }
    & $Compiler c++ @common src/apps.cpp -o "$out\ShellarchyApps.exe" -municode '-Wl,--subsystem,windows' @libs -luuid
    if ($LASTEXITCODE) { throw 'Store helper build failed' }
    & $Compiler c++ @common src/index.cpp -o "$out\ShellarchyIndex.exe" -municode '-Wl,--subsystem,windows' @libs
    if ($LASTEXITCODE) { throw 'File index helper build failed' }
    & $Compiler c++ @common src/quick.cpp -o "$out\ShellarchyQuick.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -lpowrprof -ldxva2 -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp -loleaut32
    if ($LASTEXITCODE) { throw 'Quick settings build failed' }
    & $Compiler c++ @common src/overview.cpp -o "$out\ShellarchyOverview.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp -loleaut32
    & $Compiler c++ @common src/clip.cpp -o "$out\ShellarchyClip.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp -loleaut32
    if ($LASTEXITCODE) { throw 'Window overview build failed' }
    & $Compiler c++ @common src/run.cpp -o "$out\ShellarchyRun.exe" -municode '-Wl,--subsystem,windows' @libs -lcomdlg32 -luuid -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp -loleaut32
    if ($LASTEXITCODE) { throw 'Run window build failed' }
    & $Compiler c++ @common src/system.cpp -o "$out\ShellarchySystem.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp -loleaut32
    if ($LASTEXITCODE) { throw 'System load build failed' }
    & $Compiler c++ @common src/peek.cpp -o "$out\ShellarchyPeek.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp -loleaut32 -lmfplat -lmf
    if ($LASTEXITCODE) { throw 'Quick preview build failed' }
    & $Compiler c++ @common src/snip.cpp -o "$out\ShellarchySnip.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp -loleaut32
    if ($LASTEXITCODE) { throw 'Screenshot tool build failed' }
    # libwebp (third_party/libwebp, BSD-3, docs/THIRD-PARTY.md): the WebP encoder, linked statically into ShellarchyActions.exe only
    $webp = Get-ChildItem third_party/libwebp/src, third_party/libwebp/sharpyuv -Recurse -Filter *.c | ForEach-Object { $_.FullName }
    & $Compiler build-lib -target x86_64-windows-gnu -O ReleaseFast -lc -cflags -O2 -Ithird_party/libwebp -- @webp "-femit-bin=$out\libwebp.a"
    if ($LASTEXITCODE) { throw 'libwebp build failed' }
    # qpdf (third_party/qpdf, Apache-2.0) + zlib: PDF page operations, linked statically into ShellarchyActions.exe only. qpdf is C++20, the rest of the code C++17,
    # so it is built apart; src/actions_pdfops.cpp is the only file that sees its headers. JPEG data is never processed (stub instead of libjpeg).
    $zlib = (Get-ChildItem third_party/zlib -Filter *.c | ForEach-Object { $_.FullName }) + (Get-ChildItem third_party/qpdf/libqpdf -Filter *.c | ForEach-Object { $_.FullName })
    & $Compiler build-lib -target x86_64-windows-gnu -O ReleaseFast -lc -cflags -O2 -Ithird_party/zlib -- @zlib "-femit-bin=$out\libz.a"
    if ($LASTEXITCODE) { throw 'zlib build failed' }
    $qpdf = (Get-ChildItem third_party/qpdf/libqpdf -Filter *.cc | ForEach-Object { $_.FullName }) + (Resolve-Path third_party/qpdf/stub/Pl_DCT_stub.cc).Path + (Resolve-Path src/actions_pdfops.cpp).Path
    & $Compiler build-lib -target x86_64-windows-gnu -O ReleaseFast -lc -lc++ -cflags -std=c++20 -O2 -w -Ithird_party/qpdf/include -Ithird_party/qpdf/libqpdf -Ithird_party/qpdf/stub -Ithird_party/zlib -DNOMINMAX -DWIN32_LEAN_AND_MEAN -- @qpdf "-femit-bin=$out\libqpdf.a"
    if ($LASTEXITCODE) { throw 'qpdf build failed' }
    # zxing-cpp (third_party/zxing, Apache-2.0): QR code reading. C++20, so built apart like qpdf; src/actions_qr.cpp is the only file that sees its headers. Readers only, QR only
    # (third_party/zxing/src/Version.h is written by hand instead of CMake's). libzueci (C) does its character-set conversion.
    & $Compiler build-lib -target x86_64-windows-gnu -O ReleaseFast -lc -cflags -O2 -w -- (Resolve-Path third_party/zxing/src/libzueci/zueci.c).Path "-femit-bin=$out\libzueci.a"
    if ($LASTEXITCODE) { throw 'libzueci build failed' }
    $zxing = (Get-ChildItem third_party/zxing/src -Recurse -Filter *.cpp | ForEach-Object { $_.FullName }) + (Resolve-Path src/actions_qr.cpp).Path
    & $Compiler build-lib -target x86_64-windows-gnu -O ReleaseFast -lc -lc++ -cflags -std=c++20 -O2 -w -DZXING_INTERNAL -Ithird_party/zxing/src -DNOMINMAX -DWIN32_LEAN_AND_MEAN -- @zxing "-femit-bin=$out\libzxing.a"
    if ($LASTEXITCODE) { throw 'zxing build failed' }
    & $Compiler c++ @common src/actions.cpp "$out\libwebp.a" "$out\libqpdf.a" "$out\libz.a" "$out\libzxing.a" "$out\libzueci.a" -o "$out\ShellarchyActions.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp -loleaut32
    if ($LASTEXITCODE) { throw 'Actions build failed' }
    & $Compiler c++ @common src/onboarding.cpp -o "$out\ShellarchyOnboarding.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -loleaut32 -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp
    if ($LASTEXITCODE) { throw 'Learning centre build failed' }
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'assets\onboarding') -Destination $out -Recurse -Force
    if ($DebugInfo) {
        & $Compiler c++ -std=c++17 -O2 -DUNICODE -D_UNICODE -target x86_64-windows-gnu dev/dumpinfo.cpp -o "$out\dumpinfo.exe" -municode -ldbghelp
        if ($LASTEXITCODE) { throw 'dumpinfo build failed' }
    }
    Copy-Item config/shellarchy.ini "$out\shellarchy.example.ini" -Force
    # Theme packs (docs/THEMES.md): the gallery in Settings reads <exe folder>\themes
    New-Item -ItemType Directory -Force -Path "$out\themes" | Out-Null
    Copy-Item "config/themes/*" "$out\themes" -Recurse -Force
    if (!(Test-Path "$out\shellarchy.ini") -and !(Test-Path "$out\aetherui.ini")) { Copy-Item config/shellarchy.ini "$out\shellarchy.ini" }
    if ($Tests) {
        # Theme coverage: no new hard-coded colours (dev/check-hardcoded-colors.ps1, docs/AUDIT-CUSTOMIZATION.md)
        & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'dev\check-hardcoded-colors.ps1')
        if ($LASTEXITCODE) { throw 'Hard-coded colour check failed' }
        & $Compiler c++ @common tests/brand_migration.cpp -o "$out\brand-migration-tests.exe" @libs
        if ($LASTEXITCODE) { throw 'Brand migration test build failed' }
        & "$out\brand-migration-tests.exe"
        if ($LASTEXITCODE) { throw 'Brand migration tests failed' }
        & $Compiler c++ @common tests/brand_legacy_module.cpp -shared -o "$out\brand-legacy-module.dll"
        if ($LASTEXITCODE) { throw 'Legacy ABI fixture build failed' }
        & $Compiler c++ @common tests/brand_upgrade.cpp -o "$out\brand-upgrade-tests.exe" -municode @libs
        if ($LASTEXITCODE) { throw 'Brand upgrade test build failed' }
        & "$out\brand-upgrade-tests.exe" "$out\Shellarchy.exe"
        if ($LASTEXITCODE) { throw 'Brand upgrade tests failed' }
        & $Compiler c++ @common tests/onboarding.cpp -o "$out\onboarding-tests.exe" -municode @libs
        if ($LASTEXITCODE) { throw 'Learning centre test build failed' }
        & "$out\onboarding-tests.exe" "$out\ShellarchyOnboarding.exe" "$out\Shellarchy.exe"
        if ($LASTEXITCODE) { throw 'Learning centre tests failed' }
        & $Compiler c++ @common tests/unit.cpp -o "$out\unit-tests.exe" -luser32 -ldwmapi
        if ($LASTEXITCODE) { throw 'Test build failed' }
        & "$out\unit-tests.exe"
        if ($LASTEXITCODE) { throw 'Tests failed' }
        & $Compiler c++ @common tests/tiling.cpp -o "$out\tiling-tests.exe" @libs
        if ($LASTEXITCODE) { throw 'Tiling test build failed' }
        & "$out\tiling-tests.exe"
        if ($LASTEXITCODE) { throw 'Tiling tests failed' }
        & $Compiler c++ @common tests/tiling_memory.cpp -o "$out\tiling-memory-tests.exe" -municode @libs
        if ($LASTEXITCODE) { throw 'Layout memory test build failed' }
        & "$out\tiling-memory-tests.exe"
        if ($LASTEXITCODE) { throw 'Layout memory tests failed' }
        & $Compiler c++ @common tests/skin.cpp -o "$out\skin-tests.exe" @libs
        if ($LASTEXITCODE) { throw 'Skin test build failed' }
        & "$out\skin-tests.exe"
        if ($LASTEXITCODE) { throw 'Skin tests failed' }
        & $Compiler c++ @common tests/desktop_icons.cpp -o "$out\desktop-icons-tests.exe" @libs
        if ($LASTEXITCODE) { throw 'Desktop icon test build failed' }
        & "$out\desktop-icons-tests.exe"
        if ($LASTEXITCODE) { throw 'Desktop icon tests failed' }
        & $Compiler c++ @common tests/tiling_ribbon.cpp -o "$out\tiling-ribbon-tests.exe" -municode @libs
        if ($LASTEXITCODE) { throw 'Ribbon test build failed' }
        & "$out\tiling-ribbon-tests.exe"
        if ($LASTEXITCODE) { throw 'Ribbon tests failed' }
        & $Compiler c++ @common tests/tiling_groups.cpp -o "$out\tiling-group-tests.exe"
        if ($LASTEXITCODE) { throw 'Tiling group model build failed' }
        & "$out\tiling-group-tests.exe"
        if ($LASTEXITCODE) { throw 'Tiling group model tests failed' }
        & $Compiler c++ @common tests/tiling_groups_native.cpp -o "$out\tiling-group-native-tests.exe" -municode @libs
        if ($LASTEXITCODE) { throw 'Native group test build failed' }
        & "$out\tiling-group-native-tests.exe"
        if ($LASTEXITCODE) { throw 'Native group tests failed' }
        & $Compiler c++ @common tests/tiling_groups_ui.cpp -o "$out\tiling-group-ui-tests.exe" -municode @libs -luuid -loleacc -loleaut32 -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp
        if ($LASTEXITCODE) { throw 'Group UI test build failed' }
        & "$out\tiling-group-ui-tests.exe"
        if ($LASTEXITCODE) { throw 'Group UI tests failed' }
        & $Compiler c++ @common tests/menu_ui.cpp -o "$out\menu-ui-tests.exe" -municode @libs -luuid -loleacc -loleaut32 -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp
        if ($LASTEXITCODE) { throw 'Popup menu test build failed' }
        & "$out\menu-ui-tests.exe"
        if ($LASTEXITCODE) { throw 'Popup menu tests failed' }
        & $Compiler c++ @common tests/tiling_ui.cpp -o "$out\tiling-ui-tests.exe" @libs -luuid -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp -loleacc -loleaut32
        if ($LASTEXITCODE) { throw 'Tiling feedback UI test build failed' }
        & "$out\tiling-ui-tests.exe"
        if ($LASTEXITCODE) { throw 'Tiling feedback UI tests failed' }
        & $Compiler c++ @common tests/integration.cpp -o "$out\integration-tests.exe" -municode @libs -limm32 -luuid -loleacc -loleaut32
        if ($LASTEXITCODE) { throw 'Integration test build failed' }
        & "$out\integration-tests.exe" "$out\Shellarchy.exe"
        if ($LASTEXITCODE) { throw 'Integration tests failed' }
        & $Compiler c++ @common tests/ui_freeze.cpp -o "$out\ui-freeze-tests.exe" -municode @libs
        if ($LASTEXITCODE) { throw 'UI freeze test build failed' }
        & "$out\ui-freeze-tests.exe" "$out\Shellarchy.exe"
        if ($LASTEXITCODE) { throw 'UI freeze tests failed' }
        & $Compiler c++ @common tests/audio.cpp -o "$out\audio-tests.exe" @libs -luuid -lversion
        if ($LASTEXITCODE) { throw 'Audio test build failed' }
        & "$out\audio-tests.exe"
        if ($LASTEXITCODE) { throw 'Audio tests failed' }
        & $Compiler c++ @common tests/files_clipboard.cpp -o "$out\files-clipboard-tests.exe" -municode @libs
        if ($LASTEXITCODE) { throw 'Clipboard test build failed' }
        if ($ElevateClipboardTests) {
            $clipboardLog = Join-Path $out 'files-clipboard-test.log'
            $clipboardProcess = Start-Process -FilePath "$out\files-clipboard-tests.exe" -ArgumentList ('"'+$out+'\ShellarchyFiles.exe"'),('"'+$clipboardLog+'"') -Verb RunAs -WindowStyle Hidden -Wait -PassThru
            if ($clipboardProcess.ExitCode) { throw "Clipboard tests failed: $($clipboardProcess.ExitCode)" }
            Get-Content -LiteralPath $clipboardLog
            if (Select-String -LiteralPath $clipboardLog -Pattern '^SKIP' -Quiet) { throw 'Elevated clipboard test did not execute' }
        } else {
            & "$out\files-clipboard-tests.exe" "$out\ShellarchyFiles.exe"
            if ($LASTEXITCODE) { throw 'Clipboard tests failed' }
        }
        & $Compiler c++ @common tests/files_ui.cpp -o "$out\files-ui-tests.exe" -municode @libs -luuid -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp
        if ($LASTEXITCODE) { throw 'Files UI test build failed' }
        & "$out\files-ui-tests.exe"
        if ($LASTEXITCODE) { throw 'Files UI tests failed' }
        # Manual QA helper: three plain windows for trying layouts by hand (not run automatically).
        & $Compiler c++ @common tests/live-fixtures.cpp -o "$out\live-fixtures.exe" -municode '-Wl,--subsystem,windows' @libs
        if ($LASTEXITCODE) { throw 'Live fixture build failed' }
        & $Compiler c++ @common tests/hot_swap.cpp -o "$out\hot-swap-tests.exe" -municode @libs
        if ($LASTEXITCODE) { throw 'Hot swap test build failed' }
        & "$out\hot-swap-tests.exe" "$out\Shellarchy.exe"
        if ($LASTEXITCODE) { throw 'Hot swap precondition tests failed' }
        & $Compiler c++ @common tests/recovery.cpp -o "$out\recovery-tests.exe" -municode @libs
        if ($LASTEXITCODE) { throw 'Crash recovery test build failed' }
        & "$out\recovery-tests.exe" "$out\Shellarchy.exe"
        if ($LASTEXITCODE) { throw 'Crash recovery tests failed' }
        & $Compiler c++ @common tests/resilience.cpp -o "$out\resilience-tests.exe" -municode @libs -luuid -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp
        if ($LASTEXITCODE) { throw 'Resilience test build failed' }
        & "$out\resilience-tests.exe"
        if ($LASTEXITCODE) { throw 'Resilience tests failed' }
        foreach ($tip in @('tip-a', 'tip-b')) {
            & $Compiler c++ @common tests/tooltip_module.cpp -shared -o "$out\$tip.dll" @libs -luxtheme -lwindowscodecs -luuid -loleaut32 -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp
            if ($LASTEXITCODE) { throw 'Tooltip stand-in module build failed' }
        }
        & $Compiler c++ @common tests/crash.cpp -o "$out\crash-tests.exe" -municode @libs -ldbghelp
        if ($LASTEXITCODE) { throw 'Crash test build failed' }
        & "$out\crash-tests.exe" $out
        if ($LASTEXITCODE) { throw 'Crash tests failed' }
        & $Compiler c++ @common tests/safe_mode.cpp -o "$out\safe-mode-tests.exe" -municode @libs
        if ($LASTEXITCODE) { throw 'Safe mode test build failed' }
        & "$out\safe-mode-tests.exe" "$out\Shellarchy.exe"
        if ($LASTEXITCODE) { throw 'Safe mode tests failed' }
        & $Compiler c++ @common tests/glass.cpp -o "$out\glass-tests.exe" -municode @libs
        if ($LASTEXITCODE) { throw 'Glass test build failed' }
        & "$out\glass-tests.exe" "$out\Shellarchy.exe"
        if ($LASTEXITCODE) { throw 'Glass tests failed' }
        & $Compiler c++ @common tests/panel_autohide.cpp -o "$out\panel-autohide-tests.exe" -municode @libs
        if ($LASTEXITCODE) { throw 'Panel auto-hide test build failed' }
        & "$out\panel-autohide-tests.exe" "$out\Shellarchy.exe"
        if ($LASTEXITCODE) { throw 'Panel auto-hide tests failed' }
        & $Compiler c++ @common tests/peek_ui.cpp -o "$out\peek-tests.exe" -municode @libs
        if ($LASTEXITCODE) { throw 'Quick preview test build failed' }
        & "$out\peek-tests.exe" "$out\ShellarchyPeek.exe"
        if ($LASTEXITCODE) { throw 'Quick preview tests failed' }
        & $Compiler c++ @common tests/actions_ui.cpp -o "$out\actions-tests.exe" -municode @libs -luuid -lwindowscodecs -loleaut32
        if ($LASTEXITCODE) { throw 'Actions test build failed' }
        & "$out\actions-tests.exe" "$out\ShellarchyActions.exe"
        if ($LASTEXITCODE) { throw 'Actions tests failed' }
        & $Compiler c++ @common tests/actions_explorer.cpp -o "$out\actions-explorer-tests.exe" -municode @libs
        if ($LASTEXITCODE) { throw 'Actions explorer test build failed' }
        & "$out\actions-explorer-tests.exe"
        if ($LASTEXITCODE) { throw 'Actions explorer tests failed' }
        & $Compiler c++ @common tests/game_idle.cpp -o "$out\game-idle-tests.exe" -municode @libs -ldbghelp
        if ($LASTEXITCODE) { throw 'Game idle test build failed' }
        & "$out\game-idle-tests.exe" "$out\Shellarchy.exe"
        if ($LASTEXITCODE) { throw 'Game idle tests failed' }
        & (Join-Path $PSScriptRoot 'tests\optimizer.ps1') -BuildDirectory $OutputDirectory
        & (Join-Path $PSScriptRoot 'tests\shell.ps1') -BuildDirectory $OutputDirectory
    }
    if ($Applications) {
        & $Compiler c++ @common tests/tiling_applications.cpp -o "$out\tiling-application-tests.exe" -municode @libs -limm32
        if ($LASTEXITCODE) { throw 'Application compatibility harness build failed' }
        & "$out\tiling-application-tests.exe" "$out\Shellarchy.exe" ([IO.Path]::GetFullPath($Browser)) $ApplicationWindows $ApplicationIdleSeconds "$out\ShellarchyFiles.exe" | Tee-Object -FilePath "$out\tiling-applications-tests.log"
        if ($LASTEXITCODE) { throw 'Real application compatibility checks failed' }
    }
    if ($Performance) {
        & $Compiler c++ @common tests/tiling_performance.cpp -o "$out\tiling-performance.exe" -municode @libs -limm32 -lpsapi
        if ($LASTEXITCODE) { throw 'Performance benchmark build failed' }
        foreach ($benchmarkProfile in @('windows', 'full-ui')) {
            $arguments = @("$out\Shellarchy.exe")
            if ($benchmarkProfile -eq 'full-ui') { $arguments += '--full-ui' }
            & "$out\tiling-performance.exe" @arguments | Tee-Object -FilePath "$out\tiling-performance-$benchmarkProfile.log"
            if ($LASTEXITCODE) { throw "Performance correctness checks failed: $benchmarkProfile" }
        }
    }
} finally { Pop-Location }
Write-Host "Built: $out\Shellarchy.exe"
