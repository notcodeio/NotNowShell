param([string]$OutputDirectory = 'build', [string]$Sdk = "$env:LOCALAPPDATA\Android\Sdk", [int]$Platform = 36, [string]$BuildTools = '36.0.0')
# Builds NotNowPhone.apk (the Android side of the phone link, docs/PHONE.md) without Gradle: javac, d8, aapt2, zipalign, apksigner from the
# Android SDK that is already installed (platform + build-tools) and the JDK on PATH / JAVA_HOME.
# The apk is signed with a key kept OUTSIDE the repository: %LOCALAPPDATA%\NotNow\signing\notnow-phone.jks (made on the first build, with a
# random password next to it). Keep that folder: a phone can only update the app with an apk signed by the same key.
$ErrorActionPreference = 'Continue' # native tools write notes to stderr; every step checks $LASTEXITCODE itself
$root = Split-Path -Parent $PSScriptRoot
$out = if ([IO.Path]::IsPathRooted($OutputDirectory)) { [IO.Path]::GetFullPath($OutputDirectory) } else { [IO.Path]::GetFullPath((Join-Path $root $OutputDirectory)) }
$android = Join-Path $root 'android'
$jar = "$Sdk\platforms\android-$Platform\android.jar"
$tools = "$Sdk\build-tools\$BuildTools"
foreach ($p in @($jar, "$tools\aapt2.exe", "$tools\d8.bat", "$tools\zipalign.exe", "$tools\apksigner.bat")) { if (!(Test-Path -LiteralPath $p)) { throw "Android SDK part missing: $p" } }
$javaHome = if ($env:JAVA_HOME) { $env:JAVA_HOME } else { Split-Path -Parent (Split-Path -Parent (Get-Command javac).Source) }
$javac = "$javaHome\bin\javac.exe"; $keytool = "$javaHome\bin\keytool.exe"
$work = Join-Path ([IO.Path]::GetTempPath()) ("nn-android-" + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force -Path $work, "$work\classes", "$work\gen", "$work\dex" | Out-Null
try {
    & "$tools\aapt2.exe" compile --dir "$android\res" -o "$work\res.zip"
    if ($LASTEXITCODE) { throw 'aapt2 compile failed' }
    & "$tools\aapt2.exe" link -o "$work\base.apk" -I $jar --manifest "$android\AndroidManifest.xml" --java "$work\gen" --min-sdk-version 26 --target-sdk-version 34 --version-code 10 --version-name 1.4.0 "$work\res.zip"
    if ($LASTEXITCODE) { throw 'aapt2 link failed' }
    $sources = @(Get-ChildItem "$android\src" -Recurse -Filter *.java | ForEach-Object { $_.FullName }) + @(Get-ChildItem "$work\gen" -Recurse -Filter *.java | ForEach-Object { $_.FullName })
    $list = "$work\sources.txt"
    [IO.File]::WriteAllLines($list, ($sources | ForEach-Object { $_ -replace '\\', '/' }), (New-Object Text.UTF8Encoding($false)))
    $javacOutput = & $javac -encoding UTF-8 --release 8 -Xlint:-options -classpath $jar -d "$work\classes" "@$list" 2>&1
    if ($LASTEXITCODE) { $javacOutput | Out-String | Write-Host; throw 'javac failed' } # notes about deprecated calls are kept out of the log
    $classes = @(Get-ChildItem "$work\classes" -Recurse -Filter *.class | ForEach-Object { $_.FullName })
    & "$tools\d8.bat" --lib $jar --min-api 26 --output "$work\dex" @classes
    if ($LASTEXITCODE) { throw 'd8 failed' }
    # the dex goes into the apk next to the resources
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    $zip = [IO.Compression.ZipFile]::Open("$work\base.apk", 'Update')
    [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, "$work\dex\classes.dex", 'classes.dex', 'Optimal')
    $zip.Dispose()
    & "$tools\zipalign.exe" -f 4 "$work\base.apk" "$work\aligned.apk"
    if ($LASTEXITCODE) { throw 'zipalign failed' }
    $signing = Join-Path $env:LOCALAPPDATA 'NotNow\signing'
    $store = Join-Path $signing 'notnow-phone.jks'; $secret = Join-Path $signing 'notnow-phone.pass'
    if (!(Test-Path $store)) {
        New-Item -ItemType Directory -Force -Path $signing | Out-Null
        $pass = -join ((48..57) + (97..122) | Get-Random -Count 24 | ForEach-Object { [char]$_ })
        [IO.File]::WriteAllText($secret, $pass)
        & $keytool -genkeypair -keystore $store -storepass $pass -keypass $pass -alias notnow -keyalg RSA -keysize 2048 -validity 10000 -dname 'CN=NotNow Shell phone link' | Out-Null
        if ($LASTEXITCODE) { throw 'keytool failed' }
    }
    $pass = [IO.File]::ReadAllText($secret)
    New-Item -ItemType Directory -Force -Path $out | Out-Null
    $apk = Join-Path $out 'NotNowPhone.apk'
    & "$tools\apksigner.bat" sign --v4-signing-enabled false --ks $store --ks-pass "pass:$pass" --key-pass "pass:$pass" --min-sdk-version 26 --out $apk "$work\aligned.apk"
    if ($LASTEXITCODE) { throw 'apksigner failed' }
    & "$tools\apksigner.bat" verify $apk
    if ($LASTEXITCODE) { throw 'apksigner verify failed' }
    Write-Host ("Built: $apk (" + [Math]::Round((Get-Item $apk).Length / 1KB) + " KB)")
} finally {
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
}
