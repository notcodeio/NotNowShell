param([string]$BuildDirectory='build-next')
$ErrorActionPreference='Stop'
$scriptPath=Join-Path $PSScriptRoot '..\shell.ps1'
$testId=[string]$PID+'-'+[Guid]::NewGuid().ToString('N')
$scope='Software\NotNow.Tests\Shell'+$testId
$state=[IO.Path]::GetFullPath([IO.Path]::Combine($PSScriptRoot,'..',$BuildDirectory,"shell-test-$testId"))
$path="$scope\Microsoft\Windows NT\CurrentVersion\Winlogon"
$root=[Microsoft.Win32.Registry]::CurrentUser
$checks=0
$originalLocalAppData=$env:LOCALAPPDATA
function Check($ok,$message){if(!$ok){throw "FAIL: $message"};$script:checks++;Write-Host "PASS $message"}
function Invoke-Shell($action,[switch]$Force){& $scriptPath -Action $action -BuildDirectory $BuildDirectory -RegistryRoot $scope -StateDirectory $state -Force:$Force}
try{
    Invoke-Shell Plan;Check (!(Test-Path -LiteralPath $state)) 'Plan creates no backup directory'
    Invoke-Shell Enable
    $key=$root.OpenSubKey($path);$installed=$key.GetValue('Shell');$key.Dispose();Check ([IO.Path]::IsPathRooted($installed) -and [IO.File]::Exists($installed) -and $installed -like '*NotNowSession.exe') 'CustomShell stores existing executable filename without command-line quoting'
    $backup=Join-Path $state 'shell-policy-backup.json';$first=[IO.File]::ReadAllText($backup)
    Invoke-Shell Enable;Check ([IO.File]::ReadAllText($backup) -ceq $first) 'Repeated Enable preserves original backup'
    $key=$root.CreateSubKey($path);$key.SetValue('Shell','another-shell.exe');$key.Dispose()
    $blocked=$false;try{Invoke-Shell Restore}catch{$blocked=$true};Check $blocked 'Restore refuses subsequent external shell change'
    Invoke-Shell Restore -Force
    $key=$root.OpenSubKey($path);Check (@($key.GetValueNames()) -notcontains 'Shell') 'Restore removes originally absent Shell value';$key.Dispose()
    Invoke-Shell Restore;Check (Test-Path -LiteralPath $backup) 'Repeated Restore keeps recovery backup'
    $key=$root.CreateSubKey($path);$key.SetValue('Shell','%SystemRoot%\explorer.exe',[Microsoft.Win32.RegistryValueKind]::ExpandString);$key.SetValue('Userinit','userinit-marker');$key.Dispose()
    Invoke-Shell Enable;Invoke-Shell Restore
    $key=$root.OpenSubKey($path);Check ($key.GetValue('Userinit') -ceq 'userinit-marker') 'Enable and Restore keep the other Winlogon values';$key.Dispose()
    $key=$root.OpenSubKey($path);Check ($key.GetValue('Shell',$null,[Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames) -ceq '%SystemRoot%\explorer.exe') 'New cycle captures current original without expanding variables';Check ($key.GetValueKind('Shell').ToString() -eq 'ExpandString') 'Original registry type restored';$key.Dispose()
    $oldSession=Join-Path $state 'AetherUISession.exe'
    $key=$root.CreateSubKey($path);$key.SetValue('Shell',$oldSession,[Microsoft.Win32.RegistryValueKind]::String);$key.Dispose()
    @{existed=$false;value=$null;kind='String';installedCommand=$oldSession;active=$true;registryPath=$path} | ConvertTo-Json | Set-Content -LiteralPath $backup -Encoding UTF8
    Invoke-Shell Enable
    $saved=Get-Content -LiteralPath $backup -Raw | ConvertFrom-Json
    $key=$root.OpenSubKey($path);Check ($key.GetValue('Shell') -ceq $installed) 'Legacy logon-shell entry upgrades to the existing new session executable';$key.Dispose()
    Check (!$saved.existed -and $saved.previousInstalledCommand -ceq $oldSession) 'Brand upgrade preserves original absent policy and legacy target'
    $key=$root.CreateSubKey($path);$key.SetValue('Shell',$oldSession,[Microsoft.Win32.RegistryValueKind]::String);$key.Dispose()
    Invoke-Shell Enable
    $key=$root.OpenSubKey($path);Check ($key.GetValue('Shell') -ceq $installed) 'Interrupted logon-shell upgrade resumes from its saved phase';$key.Dispose()
    Invoke-Shell Restore
    $key=$root.OpenSubKey($path);Check (@($key.GetValueNames()) -notcontains 'Shell') 'Restore after brand upgrade returns the pre-AetherUI policy';$key.Dispose()
    $env:LOCALAPPDATA=Join-Path $state 'private-local'
    $legacyFolder=Join-Path $env:LOCALAPPDATA 'AetherUI'
    New-Item -ItemType Directory -Force -Path $legacyFolder | Out-Null
    $legacyBackup=Join-Path $legacyFolder 'shell-policy-backup.json'
    @{existed=$false;value=$null;kind='String';installedCommand=$oldSession;active=$true;registryPath=$path} | ConvertTo-Json | Set-Content -LiteralPath $legacyBackup -Encoding UTF8
    $legacyBytes=[IO.File]::ReadAllText($legacyBackup)
    $key=$root.CreateSubKey($path);$key.SetValue('Shell',$oldSession,[Microsoft.Win32.RegistryValueKind]::String);$key.Dispose()
    & $scriptPath -Action Enable -BuildDirectory $BuildDirectory -RegistryRoot $scope
    Check ((Test-Path -LiteralPath (Join-Path $env:LOCALAPPDATA 'NotNow\shell-policy-backup.json')) -and [IO.File]::ReadAllText($legacyBackup) -ceq $legacyBytes) 'Enable finds legacy default backup before first core migration and preserves it'
    & $scriptPath -Action Restore -BuildDirectory $BuildDirectory -RegistryRoot $scope
    $key=$root.OpenSubKey($path);Check (@($key.GetValueNames()) -notcontains 'Shell') 'Default-path Restore uses preserved pre-brand policy';$key.Dispose()
    Write-Host "$checks shell checks passed in isolated registry scope"
}finally{$env:LOCALAPPDATA=$originalLocalAppData;if($scope -like 'Software\NotNow.Tests\Shell*'){$root.DeleteSubKeyTree($scope,$false)};$root.Dispose()}
