# Экстренный откат к Проводнику: пункт меню панели NotNow и restore-explorer.cmd (Диспетчер задач → Запустить новую задачу).
# 1) вход в Windows снова запускает explorer.exe (shell.ps1 Restore; права администратора — в ВИДИМОМ окне, ошибка не теряется),
# 2) NotNow закрывается, 3) Проводник поднимается с рабочим столом, 4) панель задач перестаёт прятаться, если её спрятал NotNow.
# Журнал: %LOCALAPPDATA%\NotNow\restore-explorer.log
param([int]$WaitPid = 0, [switch]$ShellOnly)
$ErrorActionPreference = 'Continue'
$state = Join-Path $env:LOCALAPPDATA 'NotNow'
New-Item -ItemType Directory -Force -Path $state | Out-Null
$log = Join-Path $state 'restore-explorer.log'
function Say($text) { $line = (Get-Date -Format 'yyyy-MM-dd HH:mm:ss') + ' ' + $text; Write-Host $text; Add-Content -LiteralPath $log -Value $line -Encoding UTF8 }
$admin = (New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
$winlogon = 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Winlogon'
function Logon-Shell { (Get-ItemProperty -LiteralPath $winlogon -Name Shell -ErrorAction SilentlyContinue).Shell }

# Только шаг 1 (так запускается окно с правами администратора).
if ($ShellOnly) {
    Say "Права администратора: возвращаю explorer.exe в настройку входа"
    try { & (Join-Path $PSScriptRoot 'shell.ps1') -Action Restore -StateDirectory $state }
    catch { Say "shell.ps1 не смог: $($_.Exception.Message)" }
    if ((Logon-Shell) -notmatch '(^|\\)explorer\.exe$') { # без копии или после чужой правки: экстренно ставим explorer.exe напрямую
        try { Set-ItemProperty -LiteralPath $winlogon -Name Shell -Value 'explorer.exe' -Type String -ErrorAction Stop }
        catch { Say "ОШИБКА: $($_.Exception.Message)"; Read-Host 'Нажмите Enter, чтобы закрыть'; exit 1 }
    }
    Say "Готово: при входе запускается $(Logon-Shell)"
    exit 0
}

Say '--- Экстренный откат к Проводнику ---'
# 1. Настройка входа.
$logon = Logon-Shell
if ($logon -and $logon -notmatch '(^|\\)explorer\.exe$') {
    Say "При входе сейчас запускается: $logon"
    if ($admin) { & $PSCommandPath -ShellOnly }
    else {
        try {
            $p = Start-Process powershell.exe -Verb RunAs -Wait -PassThru -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-File',('"' + $PSCommandPath + '"'),'-ShellOnly'
            if ($p.ExitCode -ne 0) { Say "Окно администратора закончилось с ошибкой $($p.ExitCode), подробности выше в этом журнале" }
        } catch { Say "Права администратора не получены ($($_.Exception.Message)). Вход пока не исправлен; рабочий стол всё равно поднимаю." }
    }
    Say "Настройка входа теперь: $(Logon-Shell)"
} else { Say "Настройка входа уже в порядке: $logon" }

# 2. NotNow закрывается (из меню панели ядро уже выходит само: ждём его).
if ($WaitPid) { Wait-Process -Id $WaitPid -Timeout 10 -ErrorAction SilentlyContinue }
$core = Join-Path $PSScriptRoot 'build\NotNow.exe'
function Our-Cores { Get-CimInstance Win32_Process -Filter "Name='NotNow.exe'" | Where-Object { $_.ExecutablePath -eq $core -and $_.CommandLine -notmatch '--watch' } }
if (Our-Cores) { # только NotNow из этой папки: копии тестов из других папок не трогаем
    Say 'Закрываю NotNow'
    & $core --quit
    for ($i = 0; $i -lt 50 -and (Our-Cores); $i++) { Start-Sleep -Milliseconds 200 }
}

# 3. Проводник с рабочим столом. Пока роль оболочки была занята, explorer.exe мог подняться только служебной частью
#    (/factory ... -Embedding, без панели задач): такой перезапускается.
Add-Type -Namespace NotNowRestore -Name Native -MemberDefinition @'
[DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindow(string cls, string name);
[StructLayout(LayoutKind.Sequential)] public struct APPBARDATA { public int cbSize; public IntPtr hWnd; public uint uCallbackMessage; public uint uEdge; public int l, t, r, b; public IntPtr lParam; }
[DllImport("shell32.dll")] public static extern UIntPtr SHAppBarMessage(uint message, ref APPBARDATA data);
'@
function Taskbar { [NotNowRestore.Native]::FindWindow('Shell_TrayWnd', $null) }
if ((Taskbar) -eq [IntPtr]::Zero) {
    Get-Process explorer -ErrorAction SilentlyContinue | ForEach-Object { Say "Закрываю Проводник без рабочего стола (PID $($_.Id))"; Stop-Process -Id $_.Id -Force }
    Start-Sleep -Milliseconds 500
    Say 'Запускаю Проводник'
    if ($admin) { & runas.exe /trustlevel:0x20000 explorer.exe } # без прав администратора: Проводник-оболочка не должен работать с ними
    else { Start-Process explorer.exe }
    for ($i = 0; $i -lt 75 -and (Taskbar) -eq [IntPtr]::Zero; $i++) { Start-Sleep -Milliseconds 200 }
}
if ((Taskbar) -eq [IntPtr]::Zero) { Say 'ОШИБКА: панель задач Проводника так и не появилась' } else { Say 'Проводник работает' }

# 4. Панель задач: автоскрытие, которое оставил NotNow (taskbar.hpp, taskbar-original.ini), снимается.
$originalFile = Join-Path $state 'taskbar-original.ini'
$original = if (Test-Path -LiteralPath $originalFile) { (Get-Content -LiteralPath $originalFile -ErrorAction SilentlyContinue | Where-Object { $_ -match '^original=(\d+)' } | ForEach-Object { [int]$Matches[1] }) } else { $null }
if ((Taskbar) -ne [IntPtr]::Zero -and $null -ne $original) {
    $data = New-Object NotNowRestore.Native+APPBARDATA
    $data.cbSize = [Runtime.InteropServices.Marshal]::SizeOf($data)
    $now = [int][NotNowRestore.Native]::SHAppBarMessage(4, [ref]$data).ToUInt32()
    if (($now -band 1) -and -not ($original -band 1)) {
        $data.lParam = [IntPtr]$original
        [void][NotNowRestore.Native]::SHAppBarMessage(10, [ref]$data)
        Say "Панель задач снова видна всегда (было автоскрытие, исходное состояние $original)"
    }
    Remove-Item -LiteralPath $originalFile -ErrorAction SilentlyContinue
}
Say '--- Откат закончен ---'
Start-Sleep -Seconds 4
