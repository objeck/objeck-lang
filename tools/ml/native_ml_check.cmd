@echo off
rem Builds the native ML library (libobjk_ml: CNN layers, kernel dispatch, optional CUDA loader) from this checkout in a
rem scratch directory and runs the ml_cnn* regression tests against it, with and without OBJECK_ML_NOAVX2, on Windows
rem (x64 and ARM64: the platform follows the machine). Nothing in the checkout or the deploy tree is modified.
rem
rem   tools\ml\native_ml_check.cmd [--deploy DIR] [--scratch DIR] [--keep] [--quick]
rem
rem   --deploy DIR   a built Objeck deploy tree (bin\obc.exe, bin\obr.exe, lib\) of THIS checkout's version; default
rem                  %OBJECK_DEPLOY%, core\release\deploy-arm64 (ARM64) or core\release\deploy-x64 (x64)
rem   --scratch DIR  build and test in DIR (default: a new folder under %TEMP%)
rem   --keep         keep the scratch folder (default: removed when everything passed)
rem   --quick        skip the benchmark
rem
rem Needs Visual Studio 2022 or later with the C++ tools for the machine's architecture (for ARM64: "MSVC ARM64/ARM64EC
rem build tools" and the Windows SDK). Prints the CPU, the kernel level the library chose, one line per test and mode, then
rem NATIVE_ML_CHECK PASS|FAIL ... and a timing line, and writes tools\ml\native_ml_check_<host>_<time>.log.
rem Exit status 0 only for PASS. (The script is a batch file that hands the part after the marker line to PowerShell.)
setlocal
set "NMC_SELF=%~f0"
set "NMC_ARGS=%*"
powershell -NoProfile -ExecutionPolicy Bypass -Command "$s = Get-Content -Raw -LiteralPath $env:NMC_SELF; $i = $s.IndexOf('#PS1' + 'BEGIN#'); iex $s.Substring($i)"
exit /b %ERRORLEVEL%
#PS1BEGIN#
$ErrorActionPreference = 'Continue'
$Here = Split-Path -Parent $env:NMC_SELF
$Root = (Resolve-Path (Join-Path $Here '..\..')).Path
$Deploy = $env:OBJECK_DEPLOY
$Scratch = ''
$Keep = $false
$Quick = $false
$tokens = [regex]::Matches([string]$env:NMC_ARGS, '"[^"]*"|\S+') | ForEach-Object { $_.Value.Trim('"') }
for ($k = 0; $k -lt $tokens.Count; $k++) {
  switch ($tokens[$k]) {
    '--deploy' { $k++; $Deploy = $tokens[$k] }
    '--scratch' { $k++; $Scratch = $tokens[$k] }
    '--keep' { $Keep = $true }
    '--quick' { $Quick = $true }
    default { Write-Host "unknown argument $($tokens[$k])"; exit 2 }
  }
}
$Stamp = Get-Date -Format 'yyyyMMdd_HHmmss'
$Log = Join-Path $Here ("native_ml_check_{0}_{1}.log" -f $env:COMPUTERNAME, $Stamp)
Start-Transcript -Path $Log -Force | Out-Null
$T0 = Get-Date

$arch = $env:PROCESSOR_ARCHITECTURE
if ($env:PROCESSOR_ARCHITEW6432) { $arch = $env:PROCESSOR_ARCHITEW6432 }
$isArm = ($arch -eq 'ARM64')
$plat = if ($isArm) { 'ARM64' } else { 'x64' }
$vcArch = if ($isArm) { 'arm64' } else { 'amd64' }
$cpu = ((Get-CimInstance Win32_Processor | Select-Object -First 1).Name).Trim()
Write-Host "== native ML check: Windows $plat, CPU: $cpu"
$sha = (& git -C $Root rev-parse --short HEAD 2>$null)
Write-Host "   checkout: $Root ($sha)"

function Finish($result, $detail) {
  $secs = [int]((Get-Date) - $T0).TotalSeconds
  Write-Host "NATIVE_ML_CHECK ${result}: Windows $plat, $cpu; $detail"
  Write-Host "TIMING total $secs s; log $Log"
  Stop-Transcript | Out-Null
  exit $(if ($result -eq 'PASS') { 0 } else { 1 })
}

# ---- the deploy tree ----
if (-not $Deploy) {
  foreach ($d in @("$Root\core\release\deploy-$(if ($isArm) { 'arm64' } else { 'x64' })")) { if (Test-Path "$d\bin\obc.exe") { $Deploy = $d; break } }
}
if (-not $Deploy -or -not (Test-Path "$Deploy\bin\obc.exe") -or -not (Test-Path "$Deploy\bin\obr.exe")) {
  Finish 'FAIL' 'no Objeck deploy tree found; pass --deploy DIR (a tree with bin\obc.exe, bin\obr.exe and lib\ built from this checkout)'
}
Write-Host "   deploy tree: $Deploy"
if (-not $Scratch) { $Scratch = Join-Path $env:TEMP ("objk_ml_check_" + $Stamp) }
New-Item -ItemType Directory -Force -Path $Scratch | Out-Null
Write-Host "   scratch: $Scratch"
$Fails = 0
function Fail($msg) { Write-Host "FAIL: $msg"; $script:Fails++ }

# ---- build the native library from the checkout, in the scratch tree ----
Write-Host "== build libobjk_ml.dll ($plat)"
$Src = Join-Path $Scratch 'src'
New-Item -ItemType Directory -Force -Path "$Src\core\lib", "$Src\core\vm", "$Src\core\shared" | Out-Null
Copy-Item -Recurse -Force "$Root\core\lib\matrix" "$Src\core\lib\matrix"
Copy-Item -Force "$Root\core\vm\*.h" "$Src\core\vm\"
Copy-Item -Recurse -Force "$Root\core\shared\*" "$Src\core\shared\"
Copy-Item -Recurse -Force "$Root\core\lib\zlib" "$Src\core\lib\zlib"
New-Item -ItemType Directory -Force -Path "$Src\core\lib\openssl\win" | Out-Null
Copy-Item -Recurse -Force "$Root\core\lib\openssl\win\include" "$Src\core\lib\openssl\win\include"
$vsw = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vsPath = if (Test-Path $vsw) { & $vsw -latest -products * -property installationPath } else { '' }
$vcvars = if ($vsPath) { Join-Path $vsPath 'VC\Auxiliary\Build\vcvarsall.bat' } else { '' }
$hostArg = if ($isArm) { 'arm64' } else { 'amd64' }
$Out = Join-Path $Scratch 'out'
New-Item -ItemType Directory -Force -Path $Out | Out-Null
if (-not $vcvars -or -not (Test-Path $vcvars)) {
  Finish 'FAIL' 'Visual Studio with the C++ tools was not found (vswhere)'
}
$bat = Join-Path $Scratch 'build.cmd'
@"
@echo off
call "$vcvars" $hostArg > "$Scratch\vcvars.log" 2>&1
MSBuild "$Src\core\lib\matrix\vs\matrix.vcxproj" /p:Configuration=Release /p:Platform=$plat /p:OutDir="$Out\\" /p:IntDir="$Scratch\obj\\" /v:minimal /nologo > "$Scratch\build.log" 2>&1
"@ | Set-Content -Encoding ASCII $bat
& cmd /c $bat
if (-not (Test-Path "$Out\libobjk_ml.dll")) {
  Get-Content "$Scratch\build.log" -Tail 15 | Write-Host
  Finish 'FAIL' 'the library did not build'
}
Write-Host "   built $Out\libobjk_ml.dll"

# ---- a scratch copy of the deploy libraries with the new native library and a rebuilt ml_cnn.obl ----
$LibDir = Join-Path $Scratch 'lib'
Copy-Item -Recurse -Force "$Deploy\lib" $LibDir
New-Item -ItemType Directory -Force -Path "$LibDir\native" | Out-Null
Copy-Item -Force "$Out\libobjk_ml.dll" "$LibDir\native\libobjk_ml.dll"
$Obc = "$Deploy\bin\obc.exe"
$Obr = "$Deploy\bin\obr.exe"
$env:OBJECK_LIB_PATH = $LibDir
# the VM and the native libraries it loads sit next to obr
$env:PATH = "$Deploy\bin;$LibDir\native;$env:PATH"
Write-Host "== rebuild ml_cnn.obl"
& $Obc -src "$Root\core\compiler\lib_src\ml_cnn.obs" -lib gen_collect,csv,json,cipher,ml,ml_lab,opencv -tar lib -opt s3 -dest "$LibDir\ml_cnn.obl" 2>&1 | Select-Object -Last 2 | Write-Host
if (-not (Test-Path "$LibDir\ml_cnn.obl")) { Fail 'ml_cnn.obl did not build (is the deploy tree the same version as the checkout?)' }

# ---- the tests ----
$Libs = 'ml_cnn,ml,ml_lab,opencv,csv,gen_collect,json,cipher'
$TD = Join-Path $Scratch 't'
New-Item -ItemType Directory -Force -Path $TD | Out-Null
$tests = 'gradcheck', 'batchnorm', 'kernels', 'parity', 'parity64', 'edges', 'train', 'resident', 'cuda', 'cuda_fallback', 'cuda_bn'
$level = ''
Set-Location "$Root\programs\regression"   # the parity tests read data\cnn_parity from here
foreach ($tn in $tests) {
  $obe = "$TD\$tn.obe"
  $cout = & $Obc -src "ml_cnn_$tn.obs" -lib $Libs -dest $obe 2>&1
  if (-not (Test-Path $obe)) { Fail "${tn}: compile error: $(($cout | Select-String -Pattern 'rror' | Select-Object -First 1))"; continue }
  foreach ($mode in 'default', 'noavx2') {
    $env:OBJECK_ML_NOAVX2 = $(if ($mode -eq 'noavx2') { '1' } else { '0' })
    $s = Get-Date
    $o = & $Obr $obe 2>&1 | ForEach-Object { "$_" }
    $rc = $LASTEXITCODE
    $secs = [int]((Get-Date) - $s).TotalSeconds
    $nonEmpty = @($o | Where-Object { $_.Trim() })
    $last = if ($nonEmpty.Count) { $nonEmpty[-1] } else { '' }
    if ($last.Length -gt 110) { $last = $last.Substring(0, 110) + '...' }
    $bad = @($o | Where-Object { $_ -match 'FAIL' })
    if ($rc -eq 0 -and ($last -match ': ok' -or $last -match '^SKIP') -and $bad.Count -eq 0) {
      Write-Host ("  pass  {0} [{1}] ({2} s): {3}" -f $tn, $mode, $secs, $last)
    } else {
      Write-Host ("  FAIL  {0} [{1}] rc={2}: {3}" -f $tn, $mode, $rc, $last)
      $bad | Select-Object -First 5 | ForEach-Object { Write-Host "        $_" }
      $script:Fails++
    }
    if ($tn -eq 'kernels' -and $mode -eq 'default') { $level = ($o | Where-Object { $_ -match 'kernel level' } | Select-Object -First 1) }
  }
}
Remove-Item Env:OBJECK_ML_NOAVX2 -ErrorAction SilentlyContinue
Write-Host "== dispatch: $level"

# ---- timing ----
if (-not $Quick) {
  Write-Host '== training-step timing (Ch5 network, 64x64, batch 64; every level the CPU runs, interleaved)'
  $bobe = "$TD\bench.obe"
  & $Obc -src "$Root\tools\ml\native_ml_bench.obs" -lib $Libs -dest $bobe 2>&1 | Out-Null
  if (Test-Path $bobe) {
    $nt = [Environment]::ProcessorCount
    foreach ($th in 1, $nt) { & $Obr $bobe 64 $th 3 7 2>&1 | Select-Object -Last 4 | ForEach-Object { Write-Host "$_" } }
  } else { Write-Host '  (benchmark did not compile)' }
}

Set-Location $Root
$result = if ($Fails -eq 0) { 'PASS' } else { 'FAIL' }
if ($result -eq 'PASS' -and -not $Keep) { Remove-Item -Recurse -Force $Scratch -ErrorAction SilentlyContinue } else { Write-Host "scratch kept: $Scratch" }
Finish $result "$level; failures $Fails"
