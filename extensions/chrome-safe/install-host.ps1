param(
    [string]$HostExe = ""
)
$ErrorActionPreference = 'Stop'

$repoRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
if (-not $HostExe) {
    $installed = Join-Path $env:LOCALAPPDATA 'Programs\NotNow Shell\NotNowVaultHost.exe'
    $devBuild = Join-Path $repoRoot 'build\NotNowVaultHost.exe'
    if (Test-Path -LiteralPath $devBuild) { $HostExe = $devBuild }
    elseif (Test-Path -LiteralPath $installed) { $HostExe = $installed }
    else { throw "NotNowVaultHost.exe not found in build\ or installed folder. Build first." }
}
$HostExe = [IO.Path]::GetFullPath($HostExe)
if (!(Test-Path -LiteralPath $HostExe)) { throw "Missing host binary: $HostExe" }

$manifestDir = Join-Path $env:LOCALAPPDATA 'NotNow\NativeMessaging'
New-Item -ItemType Directory -Force -Path $manifestDir | Out-Null
$manifestPath = Join-Path $manifestDir 'com.notnow.safe.json'

$manifestObj = [ordered]@{
    name            = 'com.notnow.safe'
    description     = 'NotNow Safe Native Messaging Host'
    path            = $HostExe
    type            = 'stdio'
    allowed_origins = @('chrome-extension://iombmgpbgicchdpbepfeigebnejegdkc/')
}
$json = $manifestObj | ConvertTo-Json -Depth 4
[IO.File]::WriteAllText($manifestPath, $json, (New-Object Text.UTF8Encoding($false)))

$regRoots = @(
    'HKCU:\Software\Chromium\NativeMessagingHosts',
    'HKCU:\Software\Google\Chrome\NativeMessagingHosts',
    'HKCU:\Software\Microsoft\Edge\NativeMessagingHosts',
    'HKCU:\Software\BraveSoftware\Brave-Browser\NativeMessagingHosts'
)
foreach ($root in $regRoots) {
    $keyPath = Join-Path $root 'com.notnow.safe'
    New-Item -Path $keyPath -Force | Out-Null
    Set-ItemProperty -Path $keyPath -Name '(default)' -Value $manifestPath
}

$heliumUserData = Join-Path $env:LOCALAPPDATA 'imput\Helium\User Data'
if (Test-Path -LiteralPath $heliumUserData) {
    $heliumNative = Join-Path $heliumUserData 'NativeMessagingHosts'
    New-Item -ItemType Directory -Force -Path $heliumNative | Out-Null
    Copy-Item -LiteralPath $manifestPath -Destination (Join-Path $heliumNative 'com.notnow.safe.json') -Force
}

Write-Host "Registered com.notnow.safe -> $HostExe"
Write-Host "Manifest: $manifestPath"
Write-Host "Extension folder (load unpacked in chrome://extensions): $PSScriptRoot"
