<#
.SYNOPSIS
    Generates a self-signed Authenticode Code Signing certificate for local
    Windows 11 ARM64 test-signing (drivers + catalog files).

.PARAMETER OutDir
    Destination directory for WoATestSign.pfx and WoATestSign.cer.
    Defaults to ..\..\drivers\out_arm64 relative to this script.

.PARAMETER Password
    Password protecting the exported .pfx file (default: woatest).

.PARAMETER Subject
    Certificate subject name (default: "CN=datanonymus WoA Test Signing").
#>
[CmdletBinding()]
param(
    [string]$OutDir = '',
    [string]$Password = 'woatest',
    [string]$Subject = 'CN=datanonymus WoA Test Signing'
)

$ErrorActionPreference = 'Stop'

if ([string]::IsNullOrWhiteSpace($OutDir)) {
    $OutDir = Join-Path (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)) 'drivers\out_arm64'
}
New-Item -ItemType Directory -Path $OutDir -Force | Out-Null

$pfxPath = Join-Path $OutDir 'WoATestSign.pfx'
$cerPath = Join-Path $OutDir 'WoATestSign.cer'

$notAfter = (Get-Date).AddYears(10)
$cert = New-SelfSignedCertificate `
    -Type CodeSigningCert `
    -Subject $Subject `
    -KeyAlgorithm RSA `
    -KeyLength 2048 `
    -HashAlgorithm SHA256 `
    -KeyExportPolicy Exportable `
    -NotAfter $notAfter `
    -CertStoreLocation 'Cert:\CurrentUser\My'

$secPwd = ConvertTo-SecureString -String $Password -Force -AsPlainText
Export-PfxCertificate -Cert $cert -FilePath $pfxPath -Password $secPwd | Out-Null
Export-Certificate -Cert $cert -FilePath $cerPath | Out-Null

Write-Host "=== Self-Signed Code Signing Certificate Created ===" -ForegroundColor Green
Write-Host ("  Subject:    {0}" -f $cert.Subject)
Write-Host ("  Thumbprint: {0}" -f $cert.Thumbprint)
Write-Host ("  PFX:        {0}" -f $pfxPath)
Write-Host ("  CER:        {0}" -f $cerPath)
Write-Host ("  Expires:    {0:yyyy-MM-dd}" -f $cert.NotAfter)
Write-Host ""
Write-Host "Example signing command (REQUIRED /ph for boot-start drivers):" -ForegroundColor Yellow
Write-Host ("  signtool.exe sign /f `"{0}`" /p {1} /fd SHA256 /ph <driver.sys>" -f $pfxPath, $Password)
Write-Host ("  signtool.exe sign /f `"{0}`" /p {1} /fd SHA256 j6p_wcnss_wifi.cat" -f $pfxPath, $Password)
