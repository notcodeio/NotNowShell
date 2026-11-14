# Store screenshot scene: Edge windows (the browser is mapped read-only from the host to C:\edge) tiled by NotNow.
param([string[]]$Urls = @('https://en.wikipedia.org/wiki/Bamboo', 'https://www.openstreetmap.org/#map=13/35.0116/135.7681', 'https://commons.wikimedia.org/wiki/Commons:Featured_pictures'), [string]$Prof = 'C:\edgeprof3')
Get-Process msedge -EA 0 | Stop-Process -Force
Start-Sleep 2
foreach ($u in $Urls) {
    Start-Process C:\edge\msedge.exe -ArgumentList "--user-data-dir=$Prof", '--lang=en-US', '--no-first-run', '--no-default-browser-check', '--disable-sync', '--new-window', $u
    Start-Sleep 7
}
