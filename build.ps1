param([string]$Compiler = "$PSScriptRoot\tools\compiler\ziglang\zig.exe", [switch]$Tests,[switch]$ContinueOnFailure,[switch]$DebugInfo,[string]$OutputDirectory='build',[switch]$ElevateClipboardTests,[switch]$Performance,[switch]$Applications,[string]$Browser='',[ValidateRange(3,20)][int]$ApplicationWindows=3,[ValidateRange(1,120)][int]$ApplicationIdleSeconds=30, [switch]$FullVersion)
$ErrorActionPreference = 'Stop'
if (!(Test-Path -LiteralPath $Compiler)) { throw 'Compiler missing. Run ./setup-toolchain.ps1 or pass -Compiler with the path to zig.exe.' }
if ($Applications -and (!(Test-Path -LiteralPath $Browser -PathType Leaf))) { throw 'Pass -Browser with an explicitly selected installed Chromium browser executable.' }
$out = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot $OutputDirectory))
New-Item -ItemType Directory -Force -Path $out | Out-Null
$common = @('-std=c++17', '-O2', '-flto', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', '-Wall', '-Wextra', '-Wno-missing-field-initializers', '-Wno-cast-function-type-mismatch', '-DUNICODE', '-D_UNICODE', '-target', 'x86_64-windows-gnu')
# -DebugInfo: the same code plus a .pdb next to every exe/dll (the exe itself is not changed), so a crash dump of this build can be read with dev/dumpinfo.cpp
if ($DebugInfo) { $common += '-g' } else { $common += '-Wl,-s' } # a release build drops the symbol table (about a fifth of every binary); the -DebugInfo build keeps it with the .pdb
if ($FullVersion) { $common += '-DNOTNOW_FULL_VERSION' }
$libs = @('-luser32', '-lgdi32', '-lshell32', '-lole32', '-ldwmapi', '-ladvapi32', '-lcomctl32', '-lcrypt32')
$testFailures = [Collections.Generic.List[string]]::new()
$failedArtifacts = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
function Invoke-TestStep {
    param([string]$Name, [scriptblock]$Action, [string]$Produces='', [string[]]$Requires=@())
    try {
        $unavailable = @($Requires | Where-Object { $failedArtifacts.Contains($_) })
        if ($unavailable.Count) { throw ("dependency failed: " + ($unavailable -join ', ')) }
        & $Action
    } catch {
        if (!$ContinueOnFailure) { throw }
        $testFailures.Add($Name)
        if ($Produces) { [void]$failedArtifacts.Add($Produces) }
        Write-Host ("TESTFAIL: " + $Name)
        Write-Host $_.Exception.Message
    }
}
Push-Location $PSScriptRoot
try {
    & $Compiler c++ @common src/main.cpp assets/icons/NotNow.rc -o "$out\NotNow.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -loleacc -loleaut32 -lwindowscodecs
    if ($LASTEXITCODE) { throw 'Core build failed' }
    & $Compiler c++ @common src/session.cpp -o "$out\NotNowSession.exe" -municode '-Wl,--subsystem,windows' -luser32 -lshell32
    if ($LASTEXITCODE) { throw 'Session entrypoint build failed' }
    foreach ($module in @('windows', 'panel', 'launcher', 'tray')) {
        # Everything with its own UI draws with Direct2D; the windows (tiling) module stays free of D2D/D3D imports.
        $extra = if ($module -eq 'windows') { @() } else { @('-luxtheme', '-lwindowscodecs', '-luuid', '-loleaut32', '-ld2d1', '-ldwrite', '-ld3d11', '-ldxgi', '-ldcomp') }
        if ($module -eq 'tray') { $extra += '-lsetupapi', '-lhid' } # the charge of wireless devices (device_battery.hpp)
        & $Compiler c++ @common "src/$module.cpp" -shared -o "$out\$module.dll" @libs @extra
        if ($LASTEXITCODE) { throw "Module build failed: $module" }
    }
    & $Compiler c++ @common src/control.cpp assets/icons/NotNowControl.rc -o "$out\NotNowControl.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -liphlpapi -lpowrprof -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp
    if ($LASTEXITCODE) { throw 'System controls build failed' }
    & $Compiler c++ @common src/mixer.cpp assets/icons/NotNowMixer.rc -o "$out\NotNowMixer.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -lversion -loleacc -loleaut32 -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp
    if ($LASTEXITCODE) { throw 'Volume mixer build failed' }
    & $Compiler c++ @common src/apps.cpp assets/icons/NotNowApps.rc -o "$out\NotNowApps.exe" -municode '-Wl,--subsystem,windows' @libs -luuid
    if ($LASTEXITCODE) { throw 'Store helper build failed' }
    & $Compiler c++ @common src/index.cpp -o "$out\NotNowIndex.exe" -municode '-Wl,--subsystem,windows' @libs
    if ($LASTEXITCODE) { throw 'File index helper build failed' }
    & $Compiler c++ @common src/quick.cpp assets/icons/NotNowQuick.rc -o "$out\NotNowQuick.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -loleacc -lpowrprof -ldxva2 -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp -loleaut32 -lsetupapi -lhid
    if ($LASTEXITCODE) { throw 'Quick settings build failed' }
    & $Compiler c++ @common src/overview.cpp assets/icons/NotNowOverview.rc -o "$out\NotNowOverview.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp -loleaut32
    if ($LASTEXITCODE) { throw 'Window overview build failed' }
    & $Compiler c++ @common src/clip.cpp assets/icons/NotNowClip.rc -o "$out\NotNowClip.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp -loleaut32 -lcrypt32 -lbcrypt
    if ($LASTEXITCODE) { throw 'Clipboard history build failed' }
    & $Compiler c++ @common src/shelf.cpp -o "$out\NotNowShelf.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp -loleaut32 -lbcrypt -lcrypt32
    if ($LASTEXITCODE) { throw 'File shelf build failed' }
    & $Compiler c++ @common src/agent.cpp -o "$out\NotNowAgent.exe" -municode '-Wl,--subsystem,windows' -luser32 -lshell32
    if ($LASTEXITCODE) { throw 'AI agent hook build failed' }
    & $Compiler c++ @common src/agents_card.cpp -o "$out\NotNowAgents.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp -loleaut32
    if ($LASTEXITCODE) { throw 'AI agents card build failed' }
    & $Compiler c++ @common src/keyboard.cpp assets/icons/NotNowKeys.rc -o "$out\NotNowKeys.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp -loleaut32
    if ($LASTEXITCODE) { throw 'On-screen keyboard build failed' }
    & $Compiler c++ @common src/peek.cpp assets/icons/NotNowPeek.rc -o "$out\NotNowPeek.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp -loleaut32 -lmfplat -lmf
    if ($LASTEXITCODE) { throw 'Quick preview build failed' }
    & $Compiler c++ @common src/snip.cpp assets/icons/NotNowSnip.rc -o "$out\NotNowSnip.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp -loleaut32 -lmfplat -lmfreadwrite
    if ($LASTEXITCODE) { throw 'Screenshot tool build failed' }
    & $Compiler c++ @common src/phone.cpp -o "$out\NotNowPhone.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp -loleaut32 -lws2_32 -lbcrypt -lcrypt32 -lpowrprof -liphlpapi
    if ($LASTEXITCODE) { throw 'Phone link build failed' }
    & $Compiler c++ @common src/vault_host.cpp -o "$out\NotNowVaultHost.exe" -municode -lbcrypt -lcrypt32 -luser32 -ladvapi32
    if ($LASTEXITCODE) { throw 'Vault host build failed' }
    # The Android app of the phone link (android/): built only when its sources are newer than the apk (and an Android SDK is installed).
    $sdkJar = Join-Path $env:LOCALAPPDATA 'Android\Sdk\platforms\android-36\android.jar'
    $apkFile = Join-Path $out 'NotNowPhone.apk'
    $apkSources = Get-ChildItem (Join-Path $PSScriptRoot 'android') -Recurse -File | Where-Object { $_.FullName -notmatch '\\test\\' }
    if ((Test-Path $sdkJar) -and (!(Test-Path $apkFile) -or ($apkSources | Where-Object { $_.LastWriteTime -gt (Get-Item $apkFile).LastWriteTime }))) {
        & (Join-Path $PSScriptRoot 'dev\build-android.ps1') -OutputDirectory $out
        if ($LASTEXITCODE) { throw 'Android app build failed' }
    } elseif (!(Test-Path $apkFile) -and (Test-Path (Join-Path $PSScriptRoot 'build\NotNowPhone.apk'))) {
        Copy-Item (Join-Path $PSScriptRoot 'build\NotNowPhone.apk') $apkFile -Force
    }
    & $Compiler c++ @common src/onboarding.cpp assets/icons/NotNowOnboarding.rc -o "$out\NotNowOnboarding.exe" -municode '-Wl,--subsystem,windows' @libs -luuid -loleaut32 -luxtheme -lwindowscodecs -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp
    if ($LASTEXITCODE) { throw 'Learning centre build failed' }
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'assets\onboarding') -Destination $out -Recurse -Force
    if ($DebugInfo) {
        & $Compiler c++ -std=c++17 -O2 -DUNICODE -D_UNICODE -target x86_64-windows-gnu dev/dumpinfo.cpp -o "$out\dumpinfo.exe" -municode -ldbghelp
        if ($LASTEXITCODE) { throw 'dumpinfo build failed' }
    }
    Copy-Item config/notnow.ini "$out\notnow.example.ini" -Force
    # Theme packs (docs/THEMES.md): the gallery in Settings reads <exe folder>\themes
    New-Item -ItemType Directory -Force -Path (Join-Path $out 'themes') | Out-Null
    Copy-Item -Path (Join-Path $PSScriptRoot 'config\themes\*') -Destination (Join-Path $out 'themes') -Recurse -Force
    # Language packs: the catalog reads <exe folder>\lang\<code>.txt
    New-Item -ItemType Directory -Force -Path (Join-Path $out 'lang') | Out-Null
    Copy-Item -Path (Join-Path $PSScriptRoot 'lang\*.txt') -Destination (Join-Path $out 'lang') -Force
    # Seed only: an existing notnow.ini in the output folder is the owner's and is never overwritten.
    if (!(Test-Path -LiteralPath (Join-Path $out 'notnow.ini'))) { Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'config\notnow.ini') -Destination (Join-Path $out 'notnow.ini') }
    if ($Tests) {
        # Theme coverage: no new hard-coded colours (dev/check-hardcoded-colors.ps1, docs/AUDIT-CUSTOMIZATION.md)
        Invoke-TestStep 'Hard-coded colour check failed' {
            & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'dev\check-hardcoded-colors.ps1')
            if ($LASTEXITCODE) { throw 'Hard-coded colour check failed' }
        }
        Invoke-TestStep 'i18n validation tests failed' {
            & python (Join-Path $PSScriptRoot 'tests\i18n_tests.py')
            if ($LASTEXITCODE) { throw 'i18n validation tests failed' }
        }
        Invoke-TestStep 'Learning centre test build failed' {
            & $Compiler c++ @common tests/onboarding.cpp -o "$out\onboarding-tests.exe" -municode @libs
            if ($LASTEXITCODE) { throw 'Learning centre test build failed' }
        } -Produces "$out\onboarding-tests.exe"
        Invoke-TestStep 'Learning centre tests failed' {
            & "$out\onboarding-tests.exe" "$out\NotNowOnboarding.exe" "$out\NotNow.exe"
            if ($LASTEXITCODE) { throw 'Learning centre tests failed' }
        } -Requires @("$out\onboarding-tests.exe","$out\NotNowOnboarding.exe","$out\NotNow.exe")
        Invoke-TestStep 'Tray drawer keyboard test build failed' {
            & $Compiler c++ @common tests/tray_drawer_keys.cpp -o "$out\tray-drawer-keys-tests.exe" -municode @libs -luxtheme -lwindowscodecs -luuid -loleaut32 -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp -lsetupapi -lhid -lws2_32 -liphlpapi -loleacc -limm32
            if ($LASTEXITCODE) { throw 'Tray drawer keyboard test build failed' }
        } -Produces "$out\tray-drawer-keys-tests.exe"
        Invoke-TestStep 'Tray drawer keyboard tests failed' {
            & "$out\tray-drawer-keys-tests.exe"
            if ($LASTEXITCODE) { throw 'Tray drawer keyboard tests failed' }
        } -Requires @("$out\tray-drawer-keys-tests.exe")
        Invoke-TestStep 'Launch watch test build failed' {
            & $Compiler c++ @common tests/launch_watch.cpp -o "$out\launch-watch-tests.exe" -municode @libs
            if ($LASTEXITCODE) { throw 'Launch watch test build failed' }
        } -Produces "$out\launch-watch-tests.exe"
        Invoke-TestStep 'Launch watch tests failed' {
            & "$out\launch-watch-tests.exe"
            if ($LASTEXITCODE) { throw 'Launch watch tests failed' }
        } -Requires @("$out\launch-watch-tests.exe")
        Invoke-TestStep 'Phone link test build failed' {
            & $Compiler c++ @common tests/phone_tests.cpp -o "$out\phone-tests.exe" -municode @libs -lbcrypt
            if ($LASTEXITCODE) { throw 'Phone link test build failed' }
            & $Compiler c++ @common tests/phone_server_tests.cpp -o "$out\phone-server-tests.exe" -municode @libs -lbcrypt -lws2_32 -lcrypt32
            if ($LASTEXITCODE) { throw 'Phone link server test build failed' }
            & $Compiler c++ @common tests/phone_web_tests.cpp -o "$out\phone-web-tests.exe" -municode @libs -lbcrypt -lws2_32 -lcrypt32 -liphlpapi
            if ($LASTEXITCODE) { throw 'Phone link web test build failed' }
            & $Compiler c++ @common tests/qr_tests.cpp -o "$out\qr-tests.exe" @libs
            if ($LASTEXITCODE) { throw 'QR code test build failed' }
        } -Produces "$out\phone-server-tests.exe"
        Invoke-TestStep 'Phone link tests failed' {
            & "$out\phone-tests.exe"
            if ($LASTEXITCODE) { throw 'Phone link wire tests failed' }
            & "$out\phone-server-tests.exe"
            if ($LASTEXITCODE) { throw 'Phone link server tests failed' }
            & "$out\phone-web-tests.exe"
            if ($LASTEXITCODE) { throw 'Phone link web tests failed' }
            & "$out\qr-tests.exe"
            if ($LASTEXITCODE) { throw 'QR code tests failed' }
        } -Requires @("$out\phone-server-tests.exe")
        Invoke-TestStep 'Test build failed' {
            & $Compiler c++ @common tests/unit.cpp -o "$out\unit-tests.exe" -luser32 -lgdi32 -ldwmapi -ld2d1 -ldwrite -lmfplat -lmfreadwrite -lwindowscodecs -lole32 -luuid -lcrypt32 -lbcrypt
            if ($LASTEXITCODE) { throw 'Test build failed' }
        } -Produces "$out\unit-tests.exe"
        Invoke-TestStep 'Tests failed' {
            & "$out\unit-tests.exe"
            if ($LASTEXITCODE) { throw 'Tests failed' }
        } -Requires @("$out\unit-tests.exe")
        Invoke-TestStep 'Tiling test build failed' {
            & $Compiler c++ @common tests/tiling.cpp -o "$out\tiling-tests.exe" @libs
            if ($LASTEXITCODE) { throw 'Tiling test build failed' }
        } -Produces "$out\tiling-tests.exe"
        Invoke-TestStep 'Tiling tests failed' {
            & "$out\tiling-tests.exe"
            if ($LASTEXITCODE) { throw 'Tiling tests failed' }
        } -Requires @("$out\tiling-tests.exe")
        Invoke-TestStep 'Layout memory test build failed' {
            & $Compiler c++ @common tests/tiling_memory.cpp -o "$out\tiling-memory-tests.exe" -municode @libs
            if ($LASTEXITCODE) { throw 'Layout memory test build failed' }
        } -Produces "$out\tiling-memory-tests.exe"
        Invoke-TestStep 'Layout memory tests failed' {
            & "$out\tiling-memory-tests.exe"
            if ($LASTEXITCODE) { throw 'Layout memory tests failed' }
        } -Requires @("$out\tiling-memory-tests.exe")
        Invoke-TestStep 'Skin test build failed' {
            & $Compiler c++ @common tests/skin.cpp -o "$out\skin-tests.exe" @libs
            if ($LASTEXITCODE) { throw 'Skin test build failed' }
        } -Produces "$out\skin-tests.exe"
        Invoke-TestStep 'Skin tests failed' {
            & "$out\skin-tests.exe"
            if ($LASTEXITCODE) { throw 'Skin tests failed' }
        } -Requires @("$out\skin-tests.exe")
        Invoke-TestStep 'Desktop icon test build failed' {
            & $Compiler c++ @common tests/desktop_icons.cpp -o "$out\desktop-icons-tests.exe" @libs
            if ($LASTEXITCODE) { throw 'Desktop icon test build failed' }
        } -Produces "$out\desktop-icons-tests.exe"
        Invoke-TestStep 'Desktop icon tests failed' {
            & "$out\desktop-icons-tests.exe"
            if ($LASTEXITCODE) { throw 'Desktop icon tests failed' }
        } -Requires @("$out\desktop-icons-tests.exe")
        Invoke-TestStep 'Ribbon test build failed' {
            & $Compiler c++ @common tests/tiling_ribbon.cpp -o "$out\tiling-ribbon-tests.exe" -municode @libs
            if ($LASTEXITCODE) { throw 'Ribbon test build failed' }
        } -Produces "$out\tiling-ribbon-tests.exe"
        Invoke-TestStep 'Ribbon tests failed' {
            & "$out\tiling-ribbon-tests.exe"
            if ($LASTEXITCODE) { throw 'Ribbon tests failed' }
        } -Requires @("$out\tiling-ribbon-tests.exe")
        Invoke-TestStep 'Tiling group model build failed' {
            & $Compiler c++ @common tests/tiling_groups.cpp -o "$out\tiling-group-tests.exe"
            if ($LASTEXITCODE) { throw 'Tiling group model build failed' }
        } -Produces "$out\tiling-group-tests.exe"
        Invoke-TestStep 'Tiling group model tests failed' {
            & "$out\tiling-group-tests.exe"
            if ($LASTEXITCODE) { throw 'Tiling group model tests failed' }
        } -Requires @("$out\tiling-group-tests.exe")
        Invoke-TestStep 'Native group test build failed' {
            & $Compiler c++ @common tests/tiling_groups_native.cpp -o "$out\tiling-group-native-tests.exe" -municode @libs
            if ($LASTEXITCODE) { throw 'Native group test build failed' }
        } -Produces "$out\tiling-group-native-tests.exe"
        Invoke-TestStep 'Native group tests failed' {
            & "$out\tiling-group-native-tests.exe"
            if ($LASTEXITCODE) { throw 'Native group tests failed' }
        } -Requires @("$out\tiling-group-native-tests.exe")
        Invoke-TestStep 'Group UI test build failed' {
            & $Compiler c++ @common tests/tiling_groups_ui.cpp -o "$out\tiling-group-ui-tests.exe" -municode @libs -luuid -loleacc -loleaut32 -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp
            if ($LASTEXITCODE) { throw 'Group UI test build failed' }
        } -Produces "$out\tiling-group-ui-tests.exe"
        Invoke-TestStep 'Group UI tests failed' {
            & "$out\tiling-group-ui-tests.exe"
            if ($LASTEXITCODE) { throw 'Group UI tests failed' }
        } -Requires @("$out\tiling-group-ui-tests.exe")
        Invoke-TestStep 'Popup menu test build failed' {
            & $Compiler c++ @common tests/menu_ui.cpp -o "$out\menu-ui-tests.exe" -municode @libs -luuid -loleacc -loleaut32 -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp
            if ($LASTEXITCODE) { throw 'Popup menu test build failed' }
        } -Produces "$out\menu-ui-tests.exe"
        Invoke-TestStep 'Popup menu tests failed' {
            & "$out\menu-ui-tests.exe"
            if ($LASTEXITCODE) { throw 'Popup menu tests failed' }
        } -Requires @("$out\menu-ui-tests.exe")
        Invoke-TestStep 'Tiling feedback UI test build failed' {
            & $Compiler c++ @common tests/tiling_ui.cpp -o "$out\tiling-ui-tests.exe" @libs -luuid -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp -loleacc -loleaut32
            if ($LASTEXITCODE) { throw 'Tiling feedback UI test build failed' }
        } -Produces "$out\tiling-ui-tests.exe"
        Invoke-TestStep 'Tiling feedback UI tests failed' {
            & "$out\tiling-ui-tests.exe"
            if ($LASTEXITCODE) { throw 'Tiling feedback UI tests failed' }
        } -Requires @("$out\tiling-ui-tests.exe")
        Invoke-TestStep 'Panel task test build failed' {
            & $Compiler c++ @common tests/panel_tasks.cpp -o "$out\panel-tasks-tests.exe" @libs -luuid -luxtheme -lwindowscodecs -loleaut32 -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp -lmfplat
            if ($LASTEXITCODE) { throw 'Panel task test build failed' }
        } -Produces "$out\panel-tasks-tests.exe"
        Invoke-TestStep 'Panel task tests failed' {
            & "$out\panel-tasks-tests.exe"
            if ($LASTEXITCODE) { throw 'Panel task tests failed' }
        } -Requires @("$out\panel-tasks-tests.exe")
        Invoke-TestStep 'Integration test build failed' {
            & $Compiler c++ @common tests/integration.cpp -o "$out\integration-tests.exe" -municode @libs -limm32 -luuid -loleacc -loleaut32
            if ($LASTEXITCODE) { throw 'Integration test build failed' }
        } -Produces "$out\integration-tests.exe"
        Invoke-TestStep 'Integration tests failed' {
            & "$out\integration-tests.exe" "$out\NotNow.exe"
            if ($LASTEXITCODE) { throw 'Integration tests failed' }
        } -Requires @("$out\integration-tests.exe","$out\NotNow.exe")
        Invoke-TestStep 'UI freeze test build failed' {
            & $Compiler c++ @common tests/ui_freeze.cpp -o "$out\ui-freeze-tests.exe" -municode @libs
            if ($LASTEXITCODE) { throw 'UI freeze test build failed' }
        } -Produces "$out\ui-freeze-tests.exe"
        Invoke-TestStep 'UI freeze tests failed' {
            & "$out\ui-freeze-tests.exe" "$out\NotNow.exe"
            if ($LASTEXITCODE) { throw 'UI freeze tests failed' }
        } -Requires @("$out\ui-freeze-tests.exe","$out\NotNow.exe")
        Invoke-TestStep 'Audio test build failed' {
            & $Compiler c++ @common tests/audio.cpp -o "$out\audio-tests.exe" @libs -luuid -lversion
            if ($LASTEXITCODE) { throw 'Audio test build failed' }
        } -Produces "$out\audio-tests.exe"
        Invoke-TestStep 'Audio tests failed' {
            & "$out\audio-tests.exe"
            if ($LASTEXITCODE) { throw 'Audio tests failed' }
        } -Requires @("$out\audio-tests.exe")
        # Manual QA helper: three plain windows for trying layouts by hand (not run automatically).
        Invoke-TestStep 'Live fixture build failed' {
            & $Compiler c++ @common tests/live-fixtures.cpp -o "$out\live-fixtures.exe" -municode '-Wl,--subsystem,windows' @libs
            if ($LASTEXITCODE) { throw 'Live fixture build failed' }
        } -Produces "$out\live-fixtures.exe"
        Invoke-TestStep 'Hot swap test build failed' {
            & $Compiler c++ @common tests/hot_swap.cpp -o "$out\hot-swap-tests.exe" -municode @libs
            if ($LASTEXITCODE) { throw 'Hot swap test build failed' }
        } -Produces "$out\hot-swap-tests.exe"
        Invoke-TestStep 'Hot swap precondition tests failed' {
            & "$out\hot-swap-tests.exe" "$out\NotNow.exe"
            if ($LASTEXITCODE) { throw 'Hot swap precondition tests failed' }
        } -Requires @("$out\hot-swap-tests.exe","$out\NotNow.exe")
        Invoke-TestStep 'Crash recovery test build failed' {
            & $Compiler c++ @common tests/recovery.cpp -o "$out\recovery-tests.exe" -municode @libs
            if ($LASTEXITCODE) { throw 'Crash recovery test build failed' }
        } -Produces "$out\recovery-tests.exe"
        Invoke-TestStep 'Crash recovery tests failed' {
            & "$out\recovery-tests.exe" "$out\NotNow.exe"
            if ($LASTEXITCODE) { throw 'Crash recovery tests failed' }
        } -Requires @("$out\recovery-tests.exe","$out\NotNow.exe")
        Invoke-TestStep 'Resilience test build failed' {
            & $Compiler c++ @common tests/resilience.cpp -o "$out\resilience-tests.exe" -municode @libs -luuid -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp
            if ($LASTEXITCODE) { throw 'Resilience test build failed' }
        } -Produces "$out\resilience-tests.exe"
        Invoke-TestStep 'Resilience tests failed' {
            & "$out\resilience-tests.exe"
            if ($LASTEXITCODE) { throw 'Resilience tests failed' }
        } -Requires @("$out\resilience-tests.exe")
        foreach ($tip in @('tip-a', 'tip-b')) {
            Invoke-TestStep 'Tooltip stand-in module build failed' {
                & $Compiler c++ @common tests/tooltip_module.cpp -shared -o "$out\$tip.dll" @libs -luxtheme -lwindowscodecs -luuid -loleaut32 -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp
                if ($LASTEXITCODE) { throw 'Tooltip stand-in module build failed' }
            } -Produces "$out\$tip.dll"
        }
        Invoke-TestStep 'Crash test build failed' {
            & $Compiler c++ @common tests/crash.cpp -o "$out\crash-tests.exe" -municode @libs -ldbghelp
            if ($LASTEXITCODE) { throw 'Crash test build failed' }
        } -Produces "$out\crash-tests.exe"
        Invoke-TestStep 'Crash tests failed' {
            & "$out\crash-tests.exe" $out
            if ($LASTEXITCODE) { throw 'Crash tests failed' }
        } -Requires @("$out\crash-tests.exe")
        Invoke-TestStep 'Safe mode test build failed' {
            & $Compiler c++ @common tests/safe_mode.cpp -o "$out\safe-mode-tests.exe" -municode @libs
            if ($LASTEXITCODE) { throw 'Safe mode test build failed' }
        } -Produces "$out\safe-mode-tests.exe"
        Invoke-TestStep 'Safe mode tests failed' {
            & "$out\safe-mode-tests.exe" "$out\NotNow.exe"
            if ($LASTEXITCODE) { throw 'Safe mode tests failed' }
        } -Requires @("$out\safe-mode-tests.exe","$out\NotNow.exe")
        Invoke-TestStep 'Session test build failed' {
            & $Compiler c++ @common tests/session.cpp -o "$out\session-tests.exe" -municode @libs
            if ($LASTEXITCODE) { throw 'Session test build failed' }
        } -Produces "$out\session-tests.exe"
        Invoke-TestStep 'Session tests failed' {
            & "$out\session-tests.exe" $out
            if ($LASTEXITCODE) { throw 'Session tests failed' }
        } -Requires @("$out\session-tests.exe","$out\NotNowSession.exe")
        Invoke-TestStep 'Panel auto-hide test build failed' {
            & $Compiler c++ @common tests/panel_autohide.cpp -o "$out\panel-autohide-tests.exe" -municode @libs
            if ($LASTEXITCODE) { throw 'Panel auto-hide test build failed' }
        } -Produces "$out\panel-autohide-tests.exe"
        Invoke-TestStep 'Panel auto-hide tests failed' {
            & "$out\panel-autohide-tests.exe" "$out\NotNow.exe"
            if ($LASTEXITCODE) { throw 'Panel auto-hide tests failed' }
        } -Requires @("$out\panel-autohide-tests.exe","$out\NotNow.exe")
        Invoke-TestStep 'Quick preview test build failed' {
            & $Compiler c++ @common tests/peek_ui.cpp -o "$out\peek-tests.exe" -municode @libs
            if ($LASTEXITCODE) { throw 'Quick preview test build failed' }
        } -Produces "$out\peek-tests.exe"
        Invoke-TestStep 'Quick preview tests failed' {
            & "$out\peek-tests.exe" "$out\NotNowPeek.exe"
            if ($LASTEXITCODE) { throw 'Quick preview tests failed' }
        } -Requires @("$out\peek-tests.exe","$out\NotNowPeek.exe")
        # Regression programs that used to be run by hand (batch2_*, codex_regressions, panel_regressions, seven_header_regressions): panel, tray, index, save and archive
        # cases. Each one is its own program with its own main(). The probes (media_probe, pdf_probe, phone_harness, batch2_panel_shots) stay manual tools.
        $regressionLibs = @('-luuid', '-luxtheme', '-lwindowscodecs', '-loleaut32', '-ld2d1', '-ldwrite', '-ld3d11', '-ldxgi', '-ldcomp', '-lmfplat', '-lmfreadwrite', '-lcrypt32', '-lbcrypt', '-lws2_32', '-lsetupapi', '-lhid', '-limm32', '-loleacc', '-lpsapi', '-liphlpapi')
        foreach ($regression in @('batch2_edit', 'batch2_gdi', 'batch2_icons', 'batch2_index', 'batch2_index_server', 'batch2_layout', 'batch2_menu_pages', 'batch2_panel', 'batch2_save', 'batch2_tray', 'codex_regressions', 'panel_regressions', 'seven_header_regressions')) {
            $program = Join-Path $out (($regression -replace '_', '-') + '-tests.exe')
            Invoke-TestStep "Regression build failed: $regression" {
                & $Compiler c++ @common "tests/$regression.cpp" -o $program @(if ($regression -in @('batch2_index_server', 'batch2_tray')) { '-municode' }) @libs @regressionLibs
                if ($LASTEXITCODE) { throw "Regression build failed: $regression" }
            } -Produces $program
            Invoke-TestStep "Regression failed: $regression" {
                & $program
                if ($LASTEXITCODE) { throw "Regression failed: $regression" }
            } -Requires @($program)
        }
        Invoke-TestStep 'Game idle test build failed' {
            & $Compiler c++ @common tests/game_idle.cpp -o "$out\game-idle-tests.exe" -municode @libs -ldbghelp
            if ($LASTEXITCODE) { throw 'Game idle test build failed' }
        } -Produces "$out\game-idle-tests.exe"
        Invoke-TestStep 'Game idle tests failed' {
            & "$out\game-idle-tests.exe" "$out\NotNow.exe"
            if ($LASTEXITCODE) { throw 'Game idle tests failed' }
        } -Requires @("$out\game-idle-tests.exe","$out\NotNow.exe")
        Invoke-TestStep 'optimizer' { & (Join-Path $PSScriptRoot 'tests\optimizer.ps1') -BuildDirectory $OutputDirectory }
        Invoke-TestStep 'shell' { & (Join-Path $PSScriptRoot 'tests\shell.ps1') -BuildDirectory $OutputDirectory }
    }
    if ($Applications) {
        & $Compiler c++ @common tests/tiling_applications.cpp -o "$out\tiling-application-tests.exe" -municode @libs -limm32
        if ($LASTEXITCODE) { throw 'Application compatibility harness build failed' }
        & "$out\tiling-application-tests.exe" "$out\NotNow.exe" ([IO.Path]::GetFullPath($Browser)) $ApplicationWindows $ApplicationIdleSeconds | Tee-Object -FilePath "$out\tiling-applications-tests.log"
        if ($LASTEXITCODE) { throw 'Real application compatibility checks failed' }
    }
    if ($Performance) {
        & $Compiler c++ @common tests/tiling_performance.cpp -o "$out\tiling-performance.exe" -municode @libs -limm32 -lpsapi
        if ($LASTEXITCODE) { throw 'Performance benchmark build failed' }
        foreach ($benchmarkProfile in @('windows', 'full-ui')) {
            $arguments = @("$out\NotNow.exe")
            if ($benchmarkProfile -eq 'full-ui') { $arguments += '--full-ui' }
            & "$out\tiling-performance.exe" @arguments | Tee-Object -FilePath "$out\tiling-performance-$benchmarkProfile.log"
            if ($LASTEXITCODE) { throw "Performance correctness checks failed: $benchmarkProfile" }
        }
    }
} finally { Pop-Location }
if ($testFailures.Count) {
    Write-Host ("Failed test steps: " + ($testFailures -join '; '))
    exit 1
}
Write-Host "Built: $out\NotNow.exe"
