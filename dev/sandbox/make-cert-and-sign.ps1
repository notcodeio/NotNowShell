# Throw-away self-signed code-signing certificate for the DEV identity package (Publisher CN=NotNowDev), then signs the msix files.
# The cert is built in memory (CertificateRequest) and written to dev/sandbox/cert/ only: it never touches any Windows certificate store
# of this machine. dev/sandbox/cert/ is gitignored (private key). Usage: ./dev/sandbox/make-cert-and-sign.ps1 <msix> [<msix> ...]
param([Parameter(ValueFromRemainingArguments = $true)][string[]]$Packages)
$ErrorActionPreference = 'Stop'
$dir = Join-Path $PSScriptRoot 'cert'
New-Item -ItemType Directory -Force -Path $dir | Out-Null
$pfx = Join-Path $dir 'notnowdev.pfx'; $cer = Join-Path $dir 'notnowdev.cer'
$password = 'sandbox-only'
if (!(Test-Path $pfx)) {
    $rsa = [Security.Cryptography.RSA]::Create(2048)
    $req = New-Object Security.Cryptography.X509Certificates.CertificateRequest('CN=NotNowDev', $rsa, [Security.Cryptography.HashAlgorithmName]::SHA256, [Security.Cryptography.RSASignaturePadding]::Pkcs1)
    $req.CertificateExtensions.Add((New-Object Security.Cryptography.X509Certificates.X509BasicConstraintsExtension($false, $false, 0, $true)))
    $req.CertificateExtensions.Add((New-Object Security.Cryptography.X509Certificates.X509KeyUsageExtension([Security.Cryptography.X509Certificates.X509KeyUsageFlags]::DigitalSignature, $true)))
    $oids = New-Object Security.Cryptography.OidCollection; [void]$oids.Add((New-Object Security.Cryptography.Oid('1.3.6.1.5.5.7.3.3')))
    $req.CertificateExtensions.Add((New-Object Security.Cryptography.X509Certificates.X509EnhancedKeyUsageExtension($oids, $true)))
    $cert = $req.CreateSelfSigned([DateTimeOffset]::UtcNow.AddDays(-1), [DateTimeOffset]::UtcNow.AddDays(30))
    [IO.File]::WriteAllBytes($pfx, $cert.Export([Security.Cryptography.X509Certificates.X509ContentType]::Pfx, $password))
    [IO.File]::WriteAllBytes($cer, $cert.Export([Security.Cryptography.X509Certificates.X509ContentType]::Cert))
}
$signtool = Get-ChildItem 'C:\Program Files (x86)\Windows Kits\10\bin' -Recurse -Filter signtool.exe | Where-Object { $_.FullName -like '*\x64\*' } | Sort-Object FullName -Descending | Select-Object -First 1
foreach ($p in $Packages) {
    & $signtool.FullName sign /fd SHA256 /f $pfx /p $password $p
    if ($LASTEXITCODE) { throw "signtool failed for $p" }
    Copy-Item $cer (Join-Path (Split-Path (Resolve-Path $p)) 'notnowdev.cer') -Force
}
