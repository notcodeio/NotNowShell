param([string]$BuildDirectory='build-codex', [string]$Ffmpeg='ffmpeg.exe')
# Authoring only: render the native Practice canvas, then encode four silent local lessons per language.
# The app never requires ffmpeg. Committed MP4/PNG assets are copied by both build/packaging paths.
$ErrorActionPreference='Stop'
$projectRoot=Split-Path -Parent $PSScriptRoot
$authorExe=Join-Path $projectRoot "$BuildDirectory\ShellarchyOnboarding.exe"
if(!(Test-Path -LiteralPath $authorExe)){throw 'Build ShellarchyOnboarding first'}
$framesRoot=Join-Path $projectRoot "$BuildDirectory\onboarding-frames"
New-Item -ItemType Directory -Force -Path $framesRoot | Out-Null
foreach($language in @('en','ru')) {
    $frames=Join-Path $framesRoot $language
    New-Item -ItemType Directory -Force -Path $frames | Out-Null
    $process=Start-Process -FilePath $authorExe -ArgumentList @('--export-lessons',('"'+$frames+'"'),'--language',$language) -WindowStyle Hidden -Wait -PassThru
    if($process.ExitCode){throw "Native lesson export failed ($language): $($process.ExitCode)"}
    $destination=Join-Path $projectRoot "assets\onboarding\$language"
    New-Item -ItemType Directory -Force -Path $destination | Out-Null
    Get-ChildItem -LiteralPath $frames -Filter '*.png' | Copy-Item -Destination $destination -Force
    foreach($lesson in @('launcher','tiling','floating','workspaces')) {
        & $Ffmpeg -hide_banner -loglevel error -y -framerate 24 -i (Join-Path $frames "$lesson\%04d.png") -an -c:v libx264 -preset slow -crf 20 -pix_fmt yuv420p -movflags +faststart (Join-Path $destination "$lesson.mp4")
        if($LASTEXITCODE){throw "Video encoding failed ($language/$lesson)"}
    }
}
Write-Host 'Onboarding: 8 local MP4 clips and 16 native PNG stills generated.'
