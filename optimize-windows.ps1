param(
    [ValidateSet('Inventory','Plan','Apply','Restore')][string]$Action='Plan',
    [ValidateSet('QuietVisuals','Startup')][string]$Profile='QuietVisuals',
    [string[]]$StartupName=@(),
    [string]$StateDirectory=(Join-Path $env:LOCALAPPDATA 'NotNow\optimization'),
    [string]$RegistryRoot='Software',
    [switch]$Force
)
$ErrorActionPreference='Stop'
if($Action -eq 'Restore' -and !$PSBoundParameters.ContainsKey('StateDirectory') -and !(Test-Path -LiteralPath (Join-Path $StateDirectory ($Profile+'.json')))){
    foreach($legacyState in @((Join-Path $env:LOCALAPPDATA 'Shellarchy\optimization'),(Join-Path $env:LOCALAPPDATA 'AetherUI\optimization'))){
        if(Test-Path -LiteralPath (Join-Path $legacyState ($Profile+'.json'))){$StateDirectory=$legacyState;break}
    }
}
if($RegistryRoot -ne 'Software' -and $RegistryRoot -notlike 'Software\NotNow.Tests\*'){throw 'RegistryRoot is reserved for isolated tests'}
$root=[Microsoft.Win32.Registry]::CurrentUser
function Read-Value($path,$name){
    $key=$root.OpenSubKey($path)
    try{
        $exists=$key -and @($key.GetValueNames()) -contains $name
        [pscustomobject]@{Path=$path;Name=$name;Existed=[bool]$exists;Value=$(if($exists){$key.GetValue($name,$null,[Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)}else{$null});Kind=$(if($exists){$key.GetValueKind($name).ToString()}else{'String'})}
    }finally{if($key){$key.Dispose()}}
}
function Write-Value($entry,$restore){
    $key=$root.CreateSubKey($entry.Path)
    try{
        if($restore){if($entry.Existed){$value=$entry.Value;if($entry.Kind -eq 'DWord'){$value=[int]$value};if($entry.Kind -eq 'QWord'){$value=[long]$value};$key.SetValue($entry.Name,$value,[Microsoft.Win32.RegistryValueKind]::$($entry.Kind))}else{$key.DeleteValue($entry.Name,$false)}}
        elseif($entry.Remove){$key.DeleteValue($entry.Name,$false)}else{$key.SetValue($entry.Name,$entry.NewValue,[Microsoft.Win32.RegistryValueKind]::$($entry.NewKind))}
    }finally{$key.Dispose()}
}
function Save-State($state,$path){$temp=$path+'.tmp';$state|ConvertTo-Json -Depth 8|Set-Content -LiteralPath $temp -Encoding UTF8;Move-Item -LiteralPath $temp -Destination $path -Force}
$runPath="$RegistryRoot\Microsoft\Windows\CurrentVersion\Run"
if($Action -eq 'Inventory'){
    $key=$root.OpenSubKey($runPath)
    if($key){try{foreach($name in $key.GetValueNames()){Read-Value $runPath $name}}finally{$key.Dispose()}}
    return
}
$changes=@()
if($Action -ne 'Restore'){
    if($Profile -eq 'QuietVisuals'){
        $spec=@(
            @("$RegistryRoot\Microsoft\Windows\CurrentVersion\Themes\Personalize",'EnableTransparency',0,'DWord'),
            @("$RegistryRoot\Microsoft\Windows\CurrentVersion\Explorer\Advanced",'TaskbarAnimations',0,'DWord'),
            @("$RegistryRoot\Microsoft\Windows\DWM",'EnableAeroPeek',0,'DWord')
        )
        foreach($item in $spec){$entry=Read-Value $item[0] $item[1];$entry|Add-Member NewValue $item[2];$entry|Add-Member NewKind $item[3];$entry|Add-Member Remove $false;$changes+=$entry}
    }else{
        if(!$StartupName.Count){throw 'Startup requires explicit -StartupName entries from -Action Inventory'}
        foreach($name in @($StartupName|Sort-Object -Unique)){
            $entry=Read-Value $runPath $name;if(!$entry.Existed){throw "Startup entry not found: $name"}
            if($entry.Kind -notin @('String','ExpandString')){throw "Unsupported startup value kind: $($entry.Kind)"}
            $entry|Add-Member NewValue $null;$entry|Add-Member NewKind $entry.Kind;$entry|Add-Member Remove $true;$changes+=$entry
        }
    }
}
if($Action -eq 'Plan'){
    $changes|Select-Object Path,Name,Value,NewValue,Remove|Format-Table -AutoSize
    Write-Host 'Plan only: no settings changed. QuietVisuals may require the next sign-in; no RAM/VRAM saving is assumed. Startup affects future sign-ins and does not terminate running applications.'
    return
}
$absolute=[IO.Path]::GetFullPath($StateDirectory);New-Item -ItemType Directory -Force -Path $absolute|Out-Null
$statePath=Join-Path $absolute ($Profile+'.json');$lock=$null
try{
    $lock=[IO.File]::Open((Join-Path $absolute 'operation.lock'),[IO.FileMode]::OpenOrCreate,[IO.FileAccess]::ReadWrite,[IO.FileShare]::None)
    if($Action -eq 'Apply'){
        if(Test-Path -LiteralPath $statePath){$old=Get-Content -LiteralPath $statePath -Raw|ConvertFrom-Json;if($old.Active){throw 'This profile already has an active backup. Restore it before applying again.'}}
        $state=[pscustomobject]@{Schema=1;Profile=$Profile;RegistryRoot=$RegistryRoot;CreatedUTC=[DateTime]::UtcNow.ToString('o');Active=$true;Applied=0;Entries=$changes}
        Save-State $state $statePath
        try{foreach($entry in $changes){Write-Value $entry $false;$state.Applied++;Save-State $state $statePath}}
        catch{foreach($entry in @($changes|Select-Object -First $state.Applied)){Write-Value $entry $true};$state.Active=$false;Save-State $state $statePath;throw}
        Write-Host "Applied $Profile. Backup: $statePath. Restore with -Action Restore -Profile $Profile. No sign-out performed."
    }else{
        if(!(Test-Path -LiteralPath $statePath)){throw 'No backup exists for this profile'}
        $state=Get-Content -LiteralPath $statePath -Raw|ConvertFrom-Json
        if($state.Schema -ne 1 -or $state.RegistryRoot -ne $RegistryRoot -or $state.Profile -ne $Profile){throw 'Backup schema, profile, or registry scope mismatch'}
        if(!$state.Active){Write-Host 'Profile already restored';return}
        foreach($entry in $state.Entries){
            if($entry.Path -notlike "$RegistryRoot\*"){throw 'Backup contains an out-of-scope path'}
            $current=Read-Value $entry.Path $entry.Name
            $matches=if($entry.Remove){!$current.Existed}else{$current.Existed -and $current.Kind -eq $entry.NewKind -and [string]$current.Value -eq [string]$entry.NewValue}
            $original=if($entry.Existed){$current.Existed -and $current.Kind -eq $entry.Kind -and [string]$current.Value -eq [string]$entry.Value}else{!$current.Existed}
            if(!$matches -and !$original -and !$Force){throw "Setting changed after optimization: $($entry.Name). Nothing restored; inspect it or explicitly use -Force."}
        }
        foreach($entry in $state.Entries){Write-Value $entry $true}
        $state.Active=$false;Save-State $state $statePath;Write-Host "Restored $Profile from saved values."
    }
}finally{if($lock){$lock.Dispose()};$root.Dispose()}
