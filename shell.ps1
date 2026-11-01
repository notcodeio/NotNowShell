param([ValidateSet('Status','Plan','Enable','Restore')][string]$Action = 'Status',[string]$BuildDirectory='build',[string]$StateDirectory=(Join-Path $env:LOCALAPPDATA 'NotNow'),[string]$RegistryRoot='Software',[switch]$Force,[switch]$Elevate,[string]$ExpectedUserSid='')
$ErrorActionPreference = 'Stop'
if($RegistryRoot -ne 'Software' -and $RegistryRoot -notlike 'Software\NotNow.Tests\*'){throw 'RegistryRoot is reserved for isolated tests'}
$identity=[Security.Principal.WindowsIdentity]::GetCurrent()
if($ExpectedUserSid -and $identity.User.Value -ne $ExpectedUserSid){throw 'Elevation changed the user account. Refusing to modify another user shell.'}
if($Elevate -and $RegistryRoot -eq 'Software' -and $Action -in @('Enable','Restore')){
    $principal=New-Object Security.Principal.WindowsPrincipal($identity)
    if(!$principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)){
        $elevatedArgs=@('-NoProfile','-ExecutionPolicy','Bypass','-File',('"'+$PSCommandPath+'"'),'-Action',$Action,'-BuildDirectory',('"'+$BuildDirectory+'"'),'-StateDirectory',('"'+$StateDirectory+'"'),'-ExpectedUserSid',$identity.User.Value)
        if($Force){$elevatedArgs+='-Force'}
        $process=Start-Process -FilePath 'powershell.exe' -ArgumentList $elevatedArgs -Verb RunAs -WindowStyle Hidden -Wait -PassThru
        if($process.ExitCode -ne 0){throw "Elevated shell operation failed: exit $($process.ExitCode)"};return
    }
}
# Machine Winlogon Shell (needs -Elevate): IniFileMapping maps system.ini\boot\Shell to SYS: only, so build 26300 ignored
# both HKCU Policies\System\Shell and HKCU Winlogon\Shell at sign-in (31.10.2026). Tests keep an isolated HKCU scope.
$key = if($RegistryRoot -eq 'Software'){'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Winlogon'}else{"HKCU:\$RegistryRoot\Microsoft\Windows NT\CurrentVersion\Winlogon"}
$stateDir = $StateDirectory
$backup = Join-Path $stateDir 'shell-policy-backup.json'
$legacyBackup=@('Shellarchy','AetherUI') | ForEach-Object {Join-Path $env:LOCALAPPDATA "$_\shell-policy-backup.json"} | Where-Object {Test-Path -LiteralPath $_} | Select-Object -First 1
$useLegacyBackup=!$PSBoundParameters.ContainsKey('StateDirectory') -and !(Test-Path -LiteralPath $backup) -and $legacyBackup
if($useLegacyBackup -and $Action -in @('Status','Restore')){$backup=$legacyBackup;$stateDir=[IO.Path]::GetDirectoryName($backup)}
$buildRoot = [IO.Path]::GetFullPath($(if([IO.Path]::IsPathRooted($BuildDirectory)){$BuildDirectory}else{Join-Path $PSScriptRoot $BuildDirectory}))
$exe = Join-Path $buildRoot 'NotNowSession.exe'
# Custom User Interface stores an executable filename, not a command line.
# NotNowSession owns the arguments passed to the actual core.
$selectedCommand=$exe
function Read-Shell {
    $entry=Get-Item -LiteralPath $key -ErrorAction SilentlyContinue
    $exists=$entry -and @($entry.GetValueNames()) -contains 'Shell'
    [pscustomobject]@{existed=[bool]$exists;value=$(if($exists){$entry.GetValue('Shell',$null,[Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)}else{$null});kind=$(if($exists){$entry.GetValueKind('Shell').ToString()}else{'String'})}
}
function Same-Shell($a,$b){return $a.existed -eq $b.existed -and (!$a.existed -or ($a.kind -eq $b.kind -and $a.value -ceq $b.value))}
function Save-State($state){
    $temporary=$backup+'.tmp';$state | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $temporary -Encoding UTF8
    if(Test-Path -LiteralPath $backup){[IO.File]::Replace($temporary,$backup,[NullString]::Value)}else{[IO.File]::Move($temporary,$backup)}
}
if ($Action -eq 'Status') {
    $value = Get-ItemProperty -LiteralPath $key -Name Shell -ErrorAction SilentlyContinue
    if ($value) { Write-Host "Configured user shell policy: $($value.Shell)" } else { Write-Host 'User shell policy: not configured (Windows default)' }
    Write-Host "Backup exists: $(Test-Path -LiteralPath $backup)"
    return
}
if ($Action -eq 'Enable' -or $Action -eq 'Plan') {
    foreach ($name in @('NotNowSession.exe','NotNow.exe','NotNowFiles.exe','NotNowControl.exe','NotNowMixer.exe','NotNowApps.exe','NotNowIndex.exe','NotNowQuick.exe','NotNowOverview.exe','NotNowClip.exe','NotNowRun.exe','NotNowSystem.exe','NotNowSnip.exe','NotNowDesktop.exe','NotNowPeek.exe','NotNowOnboarding.exe','windows.dll','panel.dll','launcher.dll','tray.dll','notnow.ini')) {
        if (!(Test-Path -LiteralPath (Join-Path $buildRoot $name) -PathType Leaf)) { throw "Runtime file missing: $name. Build the selected directory first." }
    }
    if ($Action -eq 'Plan') {
        Write-Host "Policy executable: $exe"
        Write-Host "Configuration: $(Join-Path $buildRoot 'notnow.ini')"
        Write-Host "Recovery backup: $backup"
        Write-Host 'All runtime files exist. Plan only: no registry, sign-in, or desktop changes.'
        Write-Host 'Runtime behavior and resource savings still require actual verification.'
        return
    }
    New-Item -ItemType Directory -Force -Path $stateDir | Out-Null
    Remove-Item -LiteralPath (Join-Path $stateDir 'session-tripped.txt'),(Join-Path $stateDir 'session-failures.txt') -ErrorAction SilentlyContinue # a new Enable gives the shell a fresh start
    if($useLegacyBackup){
        $migrationCopy=$backup+'.migration.tmp'
        Copy-Item -LiteralPath $legacyBackup -Destination $migrationCopy -Force
        [IO.File]::Move($migrationCopy,$backup)
    }
    $current=Read-Shell
    if(Test-Path -LiteralPath $backup){
        $saved=Get-Content -LiteralPath $backup -Raw | ConvertFrom-Json
        if($saved.active -ne $false -and !(Same-Shell $current $saved)){
            if($saved.installedCommand -ceq $selectedCommand -and $current.kind -eq 'String' -and $current.value -ceq $selectedCommand){Write-Host 'Selected shell already enabled; original backup preserved.';return}
            $legacySelected=$current.kind -eq 'String' -and $current.value -ceq $saved.installedCommand -and [IO.Path]::GetFileName($saved.installedCommand) -in @('ShellarchySession.exe','AetherUISession.exe')
            $pendingUpgrade=$saved.previousInstalledCommand -and $current.kind -eq 'String' -and $current.value -ceq $saved.previousInstalledCommand -and $saved.installedCommand -ceq $selectedCommand
            if($legacySelected -or $pendingUpgrade){
                if($legacySelected){
                    $saved | Add-Member -MemberType NoteProperty -Name previousInstalledCommand -Value $saved.installedCommand -Force
                    $saved.installedCommand=$selectedCommand
                    Save-State $saved
                }
                New-ItemProperty -LiteralPath $key -Name Shell -Value $selectedCommand -PropertyType String -Force | Out-Null
                Write-Host 'NotNow selected; original pre-install shell backup preserved.'
                return
            }
            throw 'Active backup or subsequent Shell change detected. Restore before selecting another build. Original backup preserved.'
        }
    }
    if($current.kind -notin @('String','ExpandString')){throw 'Unsupported existing Shell registry type; nothing changed'}
    Save-State @{existed=$current.existed;value=$current.value;kind=$current.kind;installedCommand=$selectedCommand;active=$true;registryPath=$key}
    if(!(Test-Path -LiteralPath $key)){New-Item -Path $key -Force | Out-Null} # -Force on an existing key would wipe its values (Userinit)
    New-ItemProperty -LiteralPath $key -Name Shell -Value $selectedCommand -PropertyType String -Force | Out-Null
    Write-Host 'NotNow selected for this user at next sign-in. The current desktop is unchanged.'
    Write-Host 'To undo: ./shell.ps1 -Action Restore'
} else {
    if (!(Test-Path -LiteralPath $backup)) { throw 'No saved shell setting exists; nothing changed' }
    $saved = Get-Content -LiteralPath $backup -Raw | ConvertFrom-Json
    $current=Read-Shell;$sameOriginal=Same-Shell $current $saved
    $installed=if($saved.installedCommand){$saved.installedCommand}else{$selectedCommand}
    $knownInstalled=$current.existed -and $current.kind -eq 'String' -and ($current.value -ceq $installed -or ($saved.previousInstalledCommand -and $current.value -ceq $saved.previousInstalledCommand))
    if(!$sameOriginal -and !$Force -and !$knownInstalled){throw 'Shell changed after Enable. Restore refused to overwrite it. Inspect backup; -Force intentionally restores the saved value.'}
    if ($saved.existed) {
        if(!(Test-Path -LiteralPath $key)){New-Item -Path $key -Force | Out-Null} # -Force on an existing key would wipe its values (Userinit)
        New-ItemProperty -LiteralPath $key -Name Shell -Value $saved.value -PropertyType $saved.kind -Force | Out-Null
    } elseif (Test-Path -LiteralPath $key) {
        Remove-ItemProperty -LiteralPath $key -Name Shell -ErrorAction SilentlyContinue
    }
    # Keep the backup for recovery, including repeated Restore calls.
    $saved | Add-Member -MemberType NoteProperty -Name active -Value $false -Force
    Save-State $saved
    Write-Host 'Previous user shell restored. It takes effect at next sign-in.'
}
