# Signing helper: sign every freshly built exe with a locally-trusted dev certificate so
# Explorer double-click (ShellExecute -> SmartScreen) does not show
# "Windows 已保护你的电脑 / 无法识别的应用".
#
# Why: SmartScreen evaluates ShellExecute launches of unsigned, unknown binaries. Locally
# built exes have no reputation, so every clean rebuild re-triggers the prompt. Signing with
# a certificate trusted in CurrentUser\Root + TrustedPublisher removes it for this machine.
#
# Usage:  pwsh -File tools/sign_build_outputs.ps1
#         pwsh -File tools/sign_build_outputs.ps1 -BuildDir D:\contribute\fusion_window\build

param(
    [string]$BuildDir = (Join-Path (Split-Path -Parent $PSScriptRoot) 'build'),
    [string]$Subject = 'CN=FusionWindow Dev Code Signing'
)

$ErrorActionPreference = 'Stop'

function Get-OrCreateDevCert {
    param([string]$Subject)
    $existing = Get-ChildItem Cert:\CurrentUser\My -CodeSigningCert -ErrorAction SilentlyContinue |
        Where-Object { $_.Subject -eq $Subject -and $_.HasPrivateKey } |
        Sort-Object NotAfter -Descending | Select-Object -First 1
    if ($existing) { return $existing }

    Write-Host "creating dev code-signing certificate: $Subject"
    return New-SelfSignedCertificate `
        -Type CodeSigningCert `
        -Subject $Subject `
        -KeyUsage DigitalSignature `
        -KeyAlgorithm RSA `
        -KeyLength 2048 `
        -CertStoreLocation 'Cert:\CurrentUser\My' `
        -NotAfter (Get-Date).AddYears(5) `
        -TextExtension @('2.5.29.37={text}1.3.6.1.5.5.7.3.3')
}

function Ensure-Trusted {
    param($Cert)
    foreach ($store in @('Cert:\CurrentUser\Root', 'Cert:\CurrentUser\TrustedPublisher')) {
        $hit = Get-ChildItem $store -ErrorAction SilentlyContinue | Where-Object { $_.Thumbprint -eq $Cert.Thumbprint }
        if (-not $hit) {
            $cer = Join-Path $env:TEMP ("fusion-dev-cert-" + $Cert.Thumbprint + ".cer")
            Export-Certificate -Cert $Cert -FilePath $cer -Force | Out-Null
            Import-Certificate -FilePath $cer -CertStoreLocation $store | Out-Null
            Remove-Item $cer -Force -ErrorAction SilentlyContinue
            Write-Host "imported into $store"
        }
    }
}

$cert = Get-OrCreateDevCert -Subject $Subject
Ensure-Trusted -Cert $cert

$exes = Get-ChildItem -Path $BuildDir -Recurse -Include *.exe -File -ErrorAction SilentlyContinue
if (-not $exes) { Write-Host "no exe found under $BuildDir"; exit 1 }

$signed = 0
foreach ($exe in $exes) {
    try {
        $sig = Set-AuthenticodeSignature -FilePath $exe.FullName -Certificate $cert -HashAlgorithm SHA256
        if ($sig.Status -eq 'Valid') {
            $signed++
            Write-Host ("signed  " + $exe.FullName)
        } else {
            Write-Host ("FAILED  " + $exe.FullName + "  status=" + $sig.Status)
        }
    } catch {
        Write-Host ("ERROR   " + $exe.FullName + "  " + $_.Exception.Message)
    }
}

Write-Host ("done: signed={0} total={1} thumbprint={2}" -f $signed, $exes.Count, $cert.Thumbprint)