param([string]$BuildDirectory='build')
$ErrorActionPreference='Stop'
$script=Join-Path $PSScriptRoot '..\optimize-windows.ps1'
$scope='Software\Shellarchy.Tests\Optimizer'+$PID
$state=[IO.Path]::GetFullPath([IO.Path]::Combine($PSScriptRoot,'..',$BuildDirectory,"optimizer-test-$PID"))
$root=[Microsoft.Win32.Registry]::CurrentUser
$checks=0
function Check($ok,$message){if(!$ok){throw "FAIL: $message"};$script:checks++;Write-Host "PASS $message"}
$personal="$scope\Microsoft\Windows\CurrentVersion\Themes\Personalize"
$advanced="$scope\Microsoft\Windows\CurrentVersion\Explorer\Advanced"
$dwm="$scope\Microsoft\Windows\DWM"
$run="$scope\Microsoft\Windows\CurrentVersion\Run"
try{
    $key=$root.CreateSubKey($personal);$key.SetValue('EnableTransparency',1,[Microsoft.Win32.RegistryValueKind]::DWord);$key.Dispose()
    $key=$root.CreateSubKey($advanced);$key.SetValue('TaskbarAnimations',0,[Microsoft.Win32.RegistryValueKind]::DWord);$key.Dispose()
    & $script -Action Plan -RegistryRoot $scope -StateDirectory $state
    $key=$root.OpenSubKey($personal);Check ($key.GetValue('EnableTransparency') -eq 1) 'Plan does not change values';$key.Dispose()
    & $script -Action Apply -RegistryRoot $scope -StateDirectory $state
    $key=$root.OpenSubKey($personal);Check ($key.GetValue('EnableTransparency') -eq 0) 'Apply changes target value';$key.Dispose()
    $blocked=$false;try{& $script -Action Apply -RegistryRoot $scope -StateDirectory $state}catch{$blocked=$true};Check $blocked 'Second Apply cannot overwrite original backup'
    & $script -Action Restore -RegistryRoot $scope -StateDirectory $state
    $key=$root.OpenSubKey($personal);Check ($key.GetValue('EnableTransparency') -eq 1) 'Original DWORD restored';Check ($key.GetValueKind('EnableTransparency').ToString() -eq 'DWord') 'Registry value kind preserved';$key.Dispose()
    $key=$root.OpenSubKey($dwm);Check ($null -eq $key.GetValue('EnableAeroPeek')) 'Originally absent value removed on Restore';$key.Dispose()
    & $script -Action Apply -RegistryRoot $scope -StateDirectory $state
    $key=$root.CreateSubKey($personal);$key.SetValue('EnableTransparency',2,[Microsoft.Win32.RegistryValueKind]::DWord);$key.Dispose()
    $blocked=$false;try{& $script -Action Restore -RegistryRoot $scope -StateDirectory $state}catch{$blocked=$true};Check $blocked 'Restore detects intervening changes'
    & $script -Action Restore -RegistryRoot $scope -StateDirectory $state -Force
    $key=$root.CreateSubKey($run);$key.SetValue('TestApp','%LOCALAPPDATA%\test.exe',[Microsoft.Win32.RegistryValueKind]::ExpandString);$key.Dispose()
    & $script -Action Apply -Profile Startup -StartupName TestApp -RegistryRoot $scope -StateDirectory $state
    $key=$root.OpenSubKey($run);Check ($null -eq $key.GetValue('TestApp')) 'Only selected startup entry removed';$key.Dispose()
    & $script -Action Restore -Profile Startup -RegistryRoot $scope -StateDirectory $state
    $key=$root.OpenSubKey($run);Check ($key.GetValue('TestApp',$null,[Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames) -eq '%LOCALAPPDATA%\test.exe') 'Startup command restored without expanding variables';Check ($key.GetValueKind('TestApp').ToString() -eq 'ExpandString') 'Startup registry type restored';$key.Dispose()
    Write-Host "$checks optimizer checks passed in isolated registry scope"
}finally{
    if($scope -like 'Software\Shellarchy.Tests\Optimizer*'){$root.DeleteSubKeyTree($scope,$false)}
    $root.Dispose()
}
