# Signs the first-party PE files of an extracted Windows package tree and verifies the result.
#
#   sign_tree.ps1 -Tree <objeck-lang-ARCH folder>
#
# Which files: exactly those signing_manifest.txt names (signing_lists.py refuses a tree holding a PE that
# is on neither list, so a third-party DLL is never signed). How: with the saved token password
# (token_pin.ps1) when it exists, else the interactive "Token Logon" prompt, one signtool run for the tree.
# Afterwards every listed file must be Authenticode-Valid, by our certificate, with a timestamp; anything
# else exits 1. Signing an already-signed tree signs nothing twice.
param(
    [Parameter(Mandatory = $true)][string]$Tree,
    [string]$Thumbprint = '6DEAD3A9C58C82DD3CE979DBDFAF64CC964C0A46',
    [string]$Timestamp = 'http://timestamp.sectigo.com',
    [string]$SignTool = 'C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\signtool.exe'
)

$ErrorActionPreference = 'Stop'
function Fail([string]$m) { Write-Host "ERROR: $m"; exit 1 }

if (-not (Test-Path -LiteralPath $Tree -PathType Container)) { Fail "folder not found: $Tree" }
$py = (Get-Command python -ErrorAction Stop).Source
$listed = @(& $py -I (Join-Path $PSScriptRoot 'signing_lists.py') $Tree --print)
if ($LASTEXITCODE -ne 0) { Fail "signing_lists.py refused the tree: $($listed -join '; ')" }
$files = @($listed | Where-Object { $_ } | ForEach-Object { Join-Path $Tree $_ })
if ($files.Count -eq 0) { Fail "nothing to sign in $Tree" }

function Is-Ours($f) {
    $s = Get-AuthenticodeSignature -LiteralPath $f
    # no timestamp is not done: the check below refuses it, so skipping it here would leave the tree stuck
    return ($s.Status -eq 'Valid' -and $s.SignerCertificate -and $s.SignerCertificate.Thumbprint -eq $Thumbprint -and $s.TimeStamperCertificate)
}

$todo = @($files | Where-Object { -not (Is-Ours $_) })
if ($todo.Count -eq 0) {
    Write-Host "Already signed: $($files.Count) file(s) in $Tree"
} else {
    $pinFile = Join-Path $env:USERPROFILE '.objeck\token_pin.dpapi'
    if (Test-Path -LiteralPath $pinFile) {
        & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'sign_with_saved_pin.ps1') -Tree $Tree
        if ($LASTEXITCODE -ne 0) { Fail 'unattended signing did not complete (the message above says why)' }
    } else {
        Start-Process powershell.exe -WindowStyle Hidden -ArgumentList '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $PSScriptRoot 'focus_token_logon.ps1') | Out-Null
        Write-Host 'Enter your SafeNet token password in the "Token Logon" window (it is brought to the front).'
        & $SignTool sign /tr $Timestamp /td SHA256 /fd SHA256 /sha1 $Thumbprint @todo
        if ($LASTEXITCODE -ne 0) { Fail 'signtool failed. Is the token plugged in and the password accepted?' }
    }
}

$bad = 0
foreach ($f in $files) {
    $s = Get-AuthenticodeSignature -LiteralPath $f
    $rel = $f.Substring($Tree.TrimEnd('\', '/').Length + 1)
    if ($s.Status -ne 'Valid' -or -not $s.SignerCertificate -or $s.SignerCertificate.Thumbprint -ne $Thumbprint) {
        Write-Host "  NOT SIGNED  $rel  status=$($s.Status)"; $bad++
    } elseif (-not $s.TimeStamperCertificate) {
        Write-Host "  NO TIMESTAMP  $rel"; $bad++
    }
}
if ($bad -gt 0) { Fail "$bad file(s) failed verification in $Tree" }
Write-Host "Verified: $($files.Count) file(s) signed by $Thumbprint with a timestamp in $Tree"
exit 0
