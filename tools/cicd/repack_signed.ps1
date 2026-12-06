# Rebuilds a published Windows release's two packages with the first-party executables signed.
#
#   repack_signed.ps1 -Version 2026.12.0 -Staging <folder with SHA256SUMS> [-Arch x64,arm64]
#
# For each architecture: take the published portable zip (the exact tree CI packaged), check it against the
# CI-built SHA256SUMS, extract it, sign the executables named in signing_manifest.txt (sign_tree.ps1), write
# signing.txt, rebuild the MSI and the zip with the same recipe CI used (package_windows.ps1), and check the
# new zip differs from the old one only in the signed files and signing.txt. Output: <Staging>\repack\<arch>\
# objeck-windows-<arch>_<Version>.{msi,zip}. sign_release.cmd then signs the MSI and uploads both.
#
# Nothing on the release is touched here: the upload is the caller's last step, so any failure leaves the
# published packages as they were. Needs wix (see package_windows.ps1).
param(
    [Parameter(Mandatory = $true)][string]$Version,
    [Parameter(Mandatory = $true)][string]$Staging,
    [string[]]$Arch = @('x64', 'arm64'),
    [string]$Thumbprint = '6DEAD3A9C58C82DD3CE979DBDFAF64CC964C0A46'
)

$ErrorActionPreference = 'Stop'
function Fail([string]$m) { Write-Host ""; Write-Host "ERROR: $m"; exit 1 }
$here = $PSScriptRoot
$gh = if (Test-Path 'C:\Program Files\GitHub CLI\gh.exe') { 'C:\Program Files\GitHub CLI\gh.exe' } else { 'gh' }

$sums = Join-Path $Staging 'SHA256SUMS'
if (-not (Test-Path -LiteralPath $sums)) { Fail "no SHA256SUMS in $Staging" }
$want = @{}
foreach ($line in Get-Content -LiteralPath $sums) {
    if ($line -match '^([0-9a-fA-F]{64})\s+\*?(.+?)\s*$') { $want[$Matches[2]] = $Matches[1].ToLower() }
}

$msiParts = (& powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $here '..\..\core\release\msi_version.ps1')).Trim().Split(' ')
$msiVersion = $msiParts[1]
if ($msiParts[0] -ne $Version) { Fail "version.h says $($msiParts[0]), asked to repack ${Version}: run from a checkout at the release tag" }

foreach ($a in $Arch) {
    Write-Host ""; Write-Host "=== $a ==="
    $zipName = "objeck-windows-${a}_$Version.zip"
    $zip = Join-Path $Staging $zipName
    if (-not (Test-Path -LiteralPath $zip)) {
        & $gh release download "v$Version" --pattern $zipName --dir $Staging
        if ($LASTEXITCODE -ne 0) { Fail "could not download $zipName" }
    }
    if (-not $want.ContainsKey($zipName)) { Fail "$zipName is not listed in SHA256SUMS: refusing to repack an unlisted file" }
    if ((Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLower() -ne $want[$zipName]) {
        Fail "$zipName does not match SHA256SUMS (already repacked, or not what CI built): refusing to repack"
    }

    $work = Join-Path $Staging "repack\$a"
    if (Test-Path $work) { Remove-Item $work -Recurse -Force }
    New-Item -ItemType Directory -Force -Path "$work\in", "$work\out" | Out-Null
    Expand-Archive -LiteralPath $zip -DestinationPath "$work\in"
    $top = @(Get-ChildItem -LiteralPath "$work\in" -Directory)
    if ($top.Count -ne 1) { Fail "$zipName should hold one top-level folder, found $($top.Count)" }
    $tree = $top[0].FullName

    # hash every file before signing, to prove afterwards that only the signed files changed
    $before = @{}
    Get-ChildItem -LiteralPath $tree -Recurse -File | ForEach-Object {
        $before[$_.FullName.Substring($tree.Length + 1)] = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash
    }

    & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $here 'sign_tree.ps1') -Tree $tree -Thumbprint $Thumbprint
    if ($LASTEXITCODE -ne 0) { Fail "signing the ${a} tree failed; nothing was packaged or uploaded" }

    $cert = Get-AuthenticodeSignature -LiteralPath (Join-Path $tree 'bin\obr.exe')
    $c = $cert.SignerCertificate
    @(
        "Objeck $Version ($a) - first-party executables are Authenticode signed.",
        "Subject:    $($c.Subject)",
        "Issuer:     $($c.Issuer)",
        "Thumbprint: $($c.Thumbprint)",
        "Check:      Get-AuthenticodeSignature bin\obr.exe",
        "Not signed by us on purpose: third-party libraries (OpenCV, SDL2, ...) and Microsoft runtime DLLs."
    ) | Set-Content -LiteralPath (Join-Path $tree 'signing.txt') -Encoding ascii

    $changed = @()
    Get-ChildItem -LiteralPath $tree -Recurse -File | ForEach-Object {
        $rel = $_.FullName.Substring($tree.Length + 1)
        if (-not $before.ContainsKey($rel)) { $changed += "+ $rel" }
        elseif ($before[$rel] -ne (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash) { $changed += "~ $rel" }
    }
    $listed = @(& (Get-Command python).Source -I (Join-Path $here 'signing_lists.py') $tree --print)
    $unexpected = @($changed | Where-Object { $_ -ne '+ signing.txt' -and ($listed -notcontains ($_.Substring(2).Replace('\', '/'))) })
    if ($unexpected.Count -gt 0) { Fail "signing changed files it should not have: $($unexpected -join ', ')" }

    & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $here 'package_windows.ps1') `
        -Arch $a -Tree $tree -OutDir "$work\out" -Version $Version -MsiVersion $msiVersion
    if ($LASTEXITCODE -ne 0) { Fail "packaging the $a MSI and zip failed; the published packages are untouched" }

    # the new zip must hold the same files as the published one, plus signing.txt
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    function ZipNames($p) {
        $z = [IO.Compression.ZipFile]::OpenRead($p)
        try { return @($z.Entries | Where-Object { $_.Name } | ForEach-Object { $_.FullName.Replace('\', '/') } | Sort-Object) } finally { $z.Dispose() }
    }
    $old = ZipNames $zip
    $new = ZipNames "$work\out\$zipName"
    $diff = @(Compare-Object $old $new)
    $extra = @($diff | Where-Object { $_.SideIndicator -eq '=>' -and $_.InputObject -notlike '*/signing.txt' })
    $lost = @($diff | Where-Object { $_.SideIndicator -eq '<=' })
    if ($extra.Count -gt 0 -or $lost.Count -gt 0) { Fail "the repacked zip's file list differs from the published one beyond signing.txt: $(($diff | ForEach-Object { $_.SideIndicator + $_.InputObject }) -join ', ')" }
    Write-Host "Repacked ${a}: $($old.Count) files + signing.txt; $($listed.Count) executables signed."
}
exit 0
