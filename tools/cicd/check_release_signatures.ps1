<#
.SYNOPSIS
  Checks whether a published release's Windows installers are signed, and makes it
  impossible to miss when they are not.

.DESCRIPTION
  Signing cannot happen in CI: the key is on a physical SafeNet eToken, so it is a
  local step (tools\cicd\sign_release.cmd) run after the release publishes. That is
  easy to forget -- every Windows installer from v2026.4.0 through v2026.8.2 shipped
  unsigned because nobody noticed for four months, and the release notes claimed
  otherwise.

  This downloads the published MSIs, reports the REAL signature status, and on any
  unsigned installer beeps, raises a desktop notification, optionally pushes to ntfy,
  and prints the exact command to fix it. Exits 1 so it can gate a script.

.PARAMETER Version
  Release version without the leading v, e.g. 2026.8.2

.PARAMETER Quiet
  Report only; no beep, notification or push.

.PARAMETER Binaries
  Also require, for x64 and arm64: the installer and the portable zip are both there; the installer is signed by
  our certificate with a timestamp; every first-party executable in the zip is too; and the installer, unpacked
  with msiexec /a, holds those same executables byte for byte. Releases up to v2026.12.0 fail this (their zips
  are unsigned); use it from the first release signed by repack_signed.ps1.

.PARAMETER Thumbprint
  The certificate -Binaries requires (the one sign_release.cmd signs with).

.EXAMPLE
  .\check_release_signatures.ps1 2026.8.2

.NOTES
  ntfy is optional. Set NTFY_TOPIC (and optionally NTFY_SERVER, default https://ntfy.sh)
  to receive a push; unset, that step is skipped silently.
#>
[CmdletBinding()]
param(
  [Parameter(Mandatory = $true, Position = 0)]
  [string]$Version,
  [switch]$Quiet,
  [switch]$Binaries,
  [string]$Thumbprint = '6DEAD3A9C58C82DD3CE979DBDFAF64CC964C0A46'
)

$ErrorActionPreference = 'Stop'

function Send-Alert {
  param([string]$Title, [string]$Message)

  if ($Quiet) { return }

  # 1. Audible -- three rising tones, hard to miss while doing something else.
  try {
    [console]::beep(880, 200); Start-Sleep -Milliseconds 80
    [console]::beep(1046, 200); Start-Sleep -Milliseconds 80
    [console]::beep(1318, 350)
  } catch { }

  # 2. Desktop notification via the shell's balloon tip. Uses only built-in types,
  #    so it needs no module install (BurntToast et al.).
  try {
    Add-Type -AssemblyName System.Windows.Forms
    $icon = New-Object System.Windows.Forms.NotifyIcon
    $icon.Icon = [System.Drawing.SystemIcons]::Warning
    $icon.BalloonTipTitle = $Title
    $icon.BalloonTipText = $Message
    $icon.Visible = $true
    $icon.ShowBalloonTip(20000)
    Start-Sleep -Seconds 6
    $icon.Dispose()
  } catch { }

  # 3. Push, only when a topic is configured.
  $topic = $env:NTFY_TOPIC
  if ($topic) {
    $server = if ($env:NTFY_SERVER) { $env:NTFY_SERVER.TrimEnd('/') } else { 'https://ntfy.sh' }
    try {
      Invoke-RestMethod -Uri "$server/$topic" -Method Post -Body $Message -Headers @{
        Title    = $Title
        Priority = 'high'
        Tags     = 'warning,lock'
      } | Out-Null
      Write-Host "  ntfy: pushed to $server/$topic"
    } catch {
      Write-Host "  ntfy: push failed - $($_.Exception.Message)"
    }
  }
}

# $null when the file is signed by our certificate with a timestamp, else what is wrong with it
function Get-SigningFault([string]$Path) {
  $s = Get-AuthenticodeSignature -LiteralPath $Path
  if ($s.Status -ne 'Valid') { return "status=$($s.Status)" }
  if (-not $s.SignerCertificate -or $s.SignerCertificate.Thumbprint -ne $Thumbprint) { return 'signed with another certificate' }
  if (-not $s.TimeStamperCertificate) { return 'no timestamp' }
  return $null
}

# the first-party files of a package tree, as signing_lists.py names them; $null (and a message) when it refuses
function Get-FirstParty([string]$Tree, [string]$Name) {
  $py = (Get-Command python).Source
  $listed = @(& $py -I (Join-Path $PSScriptRoot 'signing_lists.py') $Tree --print)
  if ($LASTEXITCODE -ne 0 -or $listed.Count -eq 0) { Write-Host "  ERROR    ${Name}: $($listed -join '; ')"; return $null }
  return $listed
}

$staging = Join-Path $env:TEMP "objeck-sigcheck-$Version"
if (Test-Path $staging) { Remove-Item $staging -Recurse -Force }
New-Item -ItemType Directory -Path $staging | Out-Null

Write-Host "Checking signatures for v$Version ..."
& gh release download "v$Version" --pattern "*.msi" --dir $staging 2>&1 | Out-Null
if ($LASTEXITCODE -ne 0) {
  Write-Host "ERROR: could not download MSIs for v$Version (does the release exist?)"
  exit 2
}

$msis = Get-ChildItem "$staging\*.msi" -ErrorAction SilentlyContinue
if (-not $msis) {
  Write-Host "ERROR: no MSI assets found on release v$Version"
  exit 2
}

$unsigned = @()
foreach ($m in $msis) {
  $sig = Get-AuthenticodeSignature $m.FullName
  $signer = if ($sig.SignerCertificate) { $sig.SignerCertificate.Subject.Split(',')[0] } else { '(none)' }
  $stamped = if ($sig.TimeStamperCertificate) { 'timestamped' } else { 'NOT timestamped' }

  if ($sig.Status -eq 'Valid') {
    Write-Host "  OK       $($m.Name)  -> $signer, $stamped"
    # An untimestamped signature dies with the certificate, so flag it even when valid.
    if (-not $sig.TimeStamperCertificate) {
      Write-Host "           WARNING: no timestamp - this signature expires with the certificate"
    }
  }
  else {
    Write-Host "  UNSIGNED $($m.Name)  -> status=$($sig.Status)"
    $unsigned += $m.Name
  }
}

if ($Binaries) {
  & gh release download "v$Version" --pattern "objeck-windows-*.zip" --dir $staging 2>&1 | Out-Null
  foreach ($a in 'x64', 'arm64') {
    $msi = Join-Path $staging "objeck-windows-${a}_$Version.msi"
    $zip = Join-Path $staging "objeck-windows-${a}_$Version.zip"
    $missing = @($msi, $zip | Where-Object { -not (Test-Path -LiteralPath $_) })
    if ($missing.Count -gt 0) {
      foreach ($m in $missing) { Write-Host "  MISSING  $(Split-Path -Leaf $m)"; $unsigned += Split-Path -Leaf $m }
      continue
    }
    $msiName = Split-Path -Leaf $msi
    $zipName = Split-Path -Leaf $zip
    $fault = Get-SigningFault $msi
    if ($fault -and $unsigned -notcontains $msiName) { Write-Host "  UNSIGNED $msiName  -> $fault"; $unsigned += $msiName }

    $dest = Join-Path $staging "zip-$a"
    Expand-Archive -LiteralPath $zip -DestinationPath $dest
    $tree = (Get-ChildItem -LiteralPath $dest -Directory | Select-Object -First 1).FullName
    $files = Get-FirstParty $tree $zipName
    if (-not $files) { $unsigned += $zipName; continue }
    $bad = 0
    foreach ($rel in $files) {
      $fault = Get-SigningFault (Join-Path $tree $rel)
      if ($fault) { Write-Host "  UNSIGNED ${zipName}:$rel  $fault"; $bad++ }
    }
    if ($bad -eq 0) { Write-Host "  OK       $zipName  -> $($files.Count) executables signed" } else { $unsigned += $zipName }

    # what the installer would put on disk (an administrative image: nothing is installed)
    $image = Join-Path $staging "msi-$a"
    $run = Start-Process msiexec.exe -Wait -PassThru -ArgumentList '/a', "`"$msi`"", '/qn', "TARGETDIR=`"$image`""
    $obr = Get-ChildItem -LiteralPath $image -Recurse -File -Filter obr.exe -ErrorAction SilentlyContinue |
           Where-Object { $_.Directory.Name -eq 'bin' } | Select-Object -First 1
    if ($run.ExitCode -ne 0 -or -not $obr) {
      Write-Host "  ERROR    ${msiName}: could not unpack it (msiexec exit $($run.ExitCode))"; $unsigned += $msiName; continue
    }
    $root = $obr.Directory.Parent.FullName
    $inMsi = Get-FirstParty $root $msiName
    if (-not $inMsi) { $unsigned += $msiName; continue }
    $bad = 0
    foreach ($d in @(Compare-Object $files $inMsi)) {
      $where = if ($d.SideIndicator -eq '<=') { 'in the zip only' } else { 'in the installer only' }
      Write-Host "  DIFFERS  ${msiName}:$($d.InputObject)  $where"; $bad++
    }
    foreach ($rel in $files) {
      $installed = Join-Path $root $rel
      if ((Test-Path -LiteralPath $installed) -and
          (Get-FileHash -LiteralPath $installed -Algorithm SHA256).Hash -ne (Get-FileHash -LiteralPath (Join-Path $tree $rel) -Algorithm SHA256).Hash) {
        Write-Host "  DIFFERS  ${msiName}:$rel  not the file the zip holds"; $bad++
      }
    }
    if ($bad -eq 0) { Write-Host "  OK       $msiName  -> installs the same executables as the zip" } else { $unsigned += $msiName }
  }
  $unsigned = @($unsigned | Select-Object -Unique)
}

Remove-Item $staging -Recurse -Force -ErrorAction SilentlyContinue

if ($unsigned.Count -eq 0) {
  Write-Host ""
  Write-Host "All Windows installers for v$Version are signed."
  exit 0
}

$cmd = "tools\cicd\sign_release.cmd $Version"
if ($Binaries) { $cmd += ' --binaries' }
Write-Host ""
Write-Host "============================================================"
Write-Host " $($unsigned.Count) package(s) failed the signing check on release v$Version"
Write-Host "============================================================"
$unsigned | ForEach-Object { Write-Host "   - $_" }
Write-Host ""
Write-Host " Plug in the SafeNet eToken and run:"
Write-Host "     $cmd"
Write-Host ""
Write-Host " Signing rewrites the MSIs, so regenerate SHA256SUMS afterwards."
Write-Host "============================================================"

Send-Alert -Title "Objeck v$Version needs signing" `
           -Message "$($unsigned.Count) unsigned Windows installer(s). Plug in the eToken and run $cmd"

exit 1
