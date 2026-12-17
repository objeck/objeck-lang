# Builds the two Windows packages from one staging tree: the MSI (WiX) and the portable zip.
#
#   package_windows.ps1 -Arch x64|arm64 -Tree <objeck-lang-ARCH folder> -OutDir <folder> `
#                       -Version 2026.12.0 -MsiVersion 26.12.0 [-Wxs core\utils\setup\objeck.wxs]
#
# Writes <OutDir>\objeck-windows-<arch>_<Version>.msi and .zip. This is the ONE recipe: deploy_windows.cmd
# (the release build) and the local repack that signs the executables first both call it, so the signed
# packages cannot drift from the ones CI builds. It does not sign anything.
#
# Run it with Windows PowerShell 5.1 (powershell.exe), as deploy_windows.cmd always has: Compress-Archive in
# PowerShell 7 writes a differently laid-out zip. WiX 5.0.2 and its two extensions must be installed
# (dotnet tool install --global wix --version 5.0.2; wix extension add --global WixToolset.UI.wixext/5.0.2
# WixToolset.Util.wixext/5.0.2), exactly as release-build.yml does.
param(
    [Parameter(Mandatory = $true)][ValidateSet('x64', 'arm64')][string]$Arch,
    [Parameter(Mandatory = $true)][string]$Tree,
    [Parameter(Mandatory = $true)][string]$OutDir,
    [Parameter(Mandatory = $true)][string]$Version,
    [Parameter(Mandatory = $true)][string]$MsiVersion,
    [string]$Wxs = ''
)

$ErrorActionPreference = 'Stop'
# Resolved here, not in the parameter default: $PSScriptRoot is empty in a default under Windows PowerShell 5.1.
if (-not $Wxs) { $Wxs = Join-Path (Split-Path -Parent $MyInvocation.MyCommand.Path) '..\..\core\utils\setup\objeck.wxs' }
function Fail([string]$m) { Write-Host ""; Write-Host "ERROR: $m"; exit 1 }

if (-not (Test-Path -LiteralPath $Tree -PathType Container)) { Fail "package tree not found: $Tree" }
if (-not (Test-Path -LiteralPath $Wxs)) { Fail "WiX source not found: $Wxs" }
if (-not (Get-Command wix -ErrorAction SilentlyContinue)) { Fail "wix is not installed (dotnet tool install --global wix --version 5.0.2)" }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

# WiX resolves -d variables relative to the .wxs file, so every path it is given is absolute.
$treeFull = (Resolve-Path -LiteralPath $Tree).Path
$outFull = (Resolve-Path -LiteralPath $OutDir).Path
$wxsFull = (Resolve-Path -LiteralPath $Wxs).Path
$msi = Join-Path $outFull "objeck-windows-${Arch}_$Version.msi"
$zip = Join-Path $outFull "objeck-windows-${Arch}_$Version.zip"

& wix build -arch $Arch -o $msi `
    -d "Platform=$Arch" -d "Version=$MsiVersion" -d "DisplayVersion=$Version" `
    -d "SourceDir=$treeFull" `
    -ext WixToolset.UI.wixext -ext WixToolset.Util.wixext `
    $wxsFull
if ($LASTEXITCODE -ne 0) { Fail 'WiX MSI build failed' }

Compress-Archive -Path $treeFull -DestinationPath $zip -Force
if (-not (Test-Path -LiteralPath $zip)) { Fail 'ZIP creation failed' }

Write-Host "Packaged $msi"
Write-Host "Packaged $zip"
exit 0
