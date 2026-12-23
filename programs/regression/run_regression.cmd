@echo off
REM Regression test runner for Windows
REM Usage: run_regression.cmd [x64|arm64]

setlocal enabledelayedexpansion

set PLATFORM=%1
if "%PLATFORM%"=="" set PLATFORM=x64

REM Detect platform-specific deployment directory
set DEPLOY_DIR=..\..\core\release\deploy-%PLATFORM%
if not exist "%DEPLOY_DIR%" (
    set DEPLOY_DIR=..\..\core\release\deploy
    if not exist "!DEPLOY_DIR!" (
        echo ERROR: Could not find deployment directory
        echo Expected: ..\..\core\release\deploy-%PLATFORM% or ..\..\core\release\deploy
        exit /b 1
    )
)

set BIN_DIR=%DEPLOY_DIR%\bin
set RESULTS_DIR=results
set REGRESSION_DIR=%CD%

REM Get absolute paths
pushd "%BIN_DIR%"
set ABS_BIN_DIR=%CD%
set ABS_COMPILER=%CD%\obc.exe
set ABS_VM=%CD%\obr.exe
popd

REM Set library paths for native module loading (use absolute paths)
pushd "%DEPLOY_DIR%\lib"
set OBJECK_LIB_PATH=%CD%
popd
set NATIVE_LIB_DIR=%DEPLOY_DIR%\lib\native
if exist "%NATIVE_LIB_DIR%" set PATH=%NATIVE_LIB_DIR%;%PATH%
REM Nothing extra is needed for SDL. deploy_windows.cmd puts SDL2's runtime
REM DLLs in bin, beside obr.exe, and the executable's directory is the first
REM place Windows looks when it resolves a dynamically-loaded DLL's imports.
REM If an SDL test fails with "Runtime error loading shared library:
REM ...libobjk_sdl.dll", the deploy tree predates that change -- rebuild it.
REM Do NOT put lib\sdl on PATH here to make it go away: doing exactly that is
REM what hid this from everyone who was not running these tests, the MSI
REM included.

if not exist "%RESULTS_DIR%" mkdir "%RESULTS_DIR%"

REM REGRESSION_SHARD=i/n runs every nth test starting at the ith (0-based), so the suite can run
REM as n jobs side by side (ci-windows.yml does); it is the same rule as run_regression.sh. Unset,
REM every test runs. The tests of this run are written to %SHARD_LIST%, one name to a line, so the
REM CI job can count what the run was meant to cover.
set SHARD_INDEX=0
set SHARD_COUNT=
set SHARD_LIST=%RESULTS_DIR%\_shard_tests.txt
if defined REGRESSION_SHARD (
    for /f "tokens=1,2 delims=/" %%a in ("%REGRESSION_SHARD%") do (
        set SHARD_INDEX=%%a
        set SHARD_COUNT=%%b
    )
    set SHARD_BAD=
    if not defined SHARD_COUNT set SHARD_BAD=1
    echo !SHARD_INDEX!!SHARD_COUNT!| findstr /R "^[0-9][0-9]*$" >nul 2>&1 || set SHARD_BAD=1
    if not defined SHARD_BAD (
        if !SHARD_COUNT! lss 1 set SHARD_BAD=1
        if !SHARD_INDEX! geq !SHARD_COUNT! set SHARD_BAD=1
    )
    if defined SHARD_BAD (
        echo REGRESSION_SHARD must be i/n with 0 ^<= i ^< n, got '%REGRESSION_SHARD%'
        exit /b 2
    )
)
if defined SHARD_COUNT echo   Shard: !SHARD_INDEX! of !SHARD_COUNT!
set PASS_COUNT=0
set FAIL_COUNT=0
set SKIP_COUNT=0

REM Accumulate failed test names+reasons in a file (robust string handling in
REM batch); consumed for the end-of-run failed list and the CI step summary.
set FAILED_FILE=%RESULTS_DIR%\_failed_list.txt
if exist "%FAILED_FILE%" del "%FAILED_FILE%"

echo ========================================
echo   Objeck Regression Test Suite
echo   Platform: %PLATFORM%
REM OBJECK_VM_ARGS: extra obr options for every test, placed before the .obe,
REM e.g. set OBJECK_VM_ARGS=--gc-threshold=64k (mirrors run_regression.sh)
if defined OBJECK_VM_ARGS echo   VM args: %OBJECK_VM_ARGS%
echo ========================================
echo.

REM The nightly hardening steps run this suite in two configurations a test may
REM opt out of, each with a marker line at column 0 and a '# reason:' line after
REM it (tools/cicd/check_diff_markers.py lints both; mirrors run_regression.sh):
REM   '# VERIFY_SKIP'     the heap verifier is on (OBJECK_GC_VERIFY set, not 0).
REM                       No test carries it today: the verifier alone has not
REM                       yet been shown to fail one.
REM   '# GC_STRESS_SKIP'  a tiny heap threshold is forced (--gc-threshold in
REM                       OBJECK_VM_ARGS). Measured at 64k without the verifier:
REM                       discarded_call_result_pop 598 s, jit_float_compare_store
REM                       637 s, against 2-3 s unforced. (tls_verify_test and
REM                       https_persistence_test carried it until TLS socket
REM                       I/O parked for collections.)
REM A reason must name the run that showed the failure, so neither marker can be
REM taken on a theory.
set VERIFY_ON=
if defined OBJECK_GC_VERIFY if not "%OBJECK_GC_VERIFY%"=="0" set VERIFY_ON=1
set GC_STRESS_ON=
if defined OBJECK_VM_ARGS echo.%OBJECK_VM_ARGS%|findstr /C:"--gc-threshold" >nul 2>&1 && set GC_STRESS_ON=1

REM TEST_TIMEOUT: seconds per test run, as in run_regression.sh (which defaults to
REM 60; this runner had no limit unless it was set, and one hung test stalled a
REM full run for over an hour). One watchdog runs beside the suite: every two
REM seconds it kills a run of obr that this runner started more than TEST_TIMEOUT
REM seconds ago, after writing the test's name to TIMED_OUT_FILE. A wrapper that
REM started PowerShell around every test cost about 0.35 s a test instead.
if not defined TEST_TIMEOUT set TEST_TIMEOUT=300
set TIMED_OUT_FILE=%RESULTS_DIR%\_timed_out.txt
if exist "%TIMED_OUT_FILE%" del "%TIMED_OUT_FILE%"
set WATCHDOG_RUNNING=%RESULTS_DIR%\_watchdog_running
echo %TEST_TIMEOUT% > "%WATCHDOG_RUNNING%"
start /b "" powershell -NoProfile -ExecutionPolicy Bypass -File "%REGRESSION_DIR%\run_watchdog.ps1" %TEST_TIMEOUT% "%ABS_VM%" "%REGRESSION_DIR%\%TIMED_OUT_FILE%" "%REGRESSION_DIR%\%WATCHDOG_RUNNING%" >nul 2>&1

type nul > "%SHARD_LIST%"
set TEST_INDEX=0
for /f "delims=" %%t in ('dir /b /a-d *.obs') do (
    set SHARD_TAKE=1
    if defined SHARD_COUNT (
        set /a SHARD_REM=!TEST_INDEX! %% !SHARD_COUNT!
        if not !SHARD_REM! equ !SHARD_INDEX! set SHARD_TAKE=
    )
    set /a TEST_INDEX+=1
    if defined SHARD_TAKE >>"%SHARD_LIST%" echo %%t
)

for /f "usebackq delims=" %%f in ("%SHARD_LIST%") do (
    echo Running: %%~nf...

    REM Build library list: base libs + any EXTRA_LIBS from test file
    set LIBS=cipher,collect,xml,json
    for /f "tokens=3*" %%a in ('findstr /c:"# EXTRA_LIBS:" "%REGRESSION_DIR%\%%f" 2^>nul') do set LIBS=!LIBS!,%%a

    REM Change to compiler directory so it can find ../lib
    pushd "%ABS_BIN_DIR%"
    "%ABS_COMPILER%" -src "%REGRESSION_DIR%\%%f" -lib !LIBS! -opt s3 -dest "%REGRESSION_DIR%\%%~nf.obe" > "%REGRESSION_DIR%\%RESULTS_DIR%\%%~nf_compile.log" 2>&1
    set COMPILE_RESULT=!errorlevel!
    popd

    REM Markers count only at the start of a line (/B), as '# JIT_DISABLE' does. A
    REM substring match made any test whose comment mentioned a marker a negative
    REM test (#729). '# EXPECT_COMPILE_ERROR: <text>' also requires <text>, case-
    REM sensitive with leading blanks trimmed, in the compiler output. Mirrors
    REM run_regression.sh. check_test_exit_codes.py rejects texts this cannot carry
    REM (a double quote, '!', a backslash, trailing blanks).
    set EXPECT_ERR=
    set EXPECT_MSG=
    findstr /B /C:"# EXPECT_COMPILE_ERROR" "%REGRESSION_DIR%\%%f" >nul 2>&1
    if !errorlevel! equ 0 set EXPECT_ERR=1
    for /f "tokens=1* delims=:" %%a in ('findstr /B /C:"# EXPECT_COMPILE_ERROR:" "%REGRESSION_DIR%\%%f" 2^>nul') do if not defined EXPECT_MSG set "EXPECT_MSG=%%b"
    if defined EXPECT_MSG for /f "tokens=*" %%m in ("!EXPECT_MSG!") do set "EXPECT_MSG=%%m"
    if defined EXPECT_MSG if "!EXPECT_MSG: =!"=="" set EXPECT_MSG=

    REM '# EXPECT_ERROR_COUNT: <n>' (with a message marker) also requires exactly
    REM <n> errors: lines naming a .obs position that are not warnings. It holds
    REM a test to the first error alone, with no follow-on errors after it.
    set EXPECT_COUNT=
    for /f "tokens=1* delims=:" %%a in ('findstr /B /C:"# EXPECT_ERROR_COUNT:" "%REGRESSION_DIR%\%%f" 2^>nul') do if not defined EXPECT_COUNT set "EXPECT_COUNT=%%b"
    if defined EXPECT_COUNT for /f "tokens=*" %%m in ("!EXPECT_COUNT!") do set "EXPECT_COUNT=%%m"

    REM Check for expected-runtime-error tests
    set EXPECT_RT_ERR=
    findstr /B /C:"# EXPECT_RUNTIME_ERROR" "%REGRESSION_DIR%\%%f" >nul 2>&1
    if !errorlevel! equ 0 set EXPECT_RT_ERR=1

    REM The nightly opt-out markers, matched at the start of a line (/B) as the
    REM other markers are; see VERIFY_ON and GC_STRESS_ON above.
    set SKIP_REASON=
    if defined VERIFY_ON (
        findstr /B /C:"# VERIFY_SKIP" "%REGRESSION_DIR%\%%f" >nul 2>&1
        if !errorlevel! equ 0 set SKIP_REASON=not run under the heap verifier: VERIFY_SKIP marker
    )
    if defined GC_STRESS_ON if not defined SKIP_REASON (
        findstr /B /C:"# GC_STRESS_SKIP" "%REGRESSION_DIR%\%%f" >nul 2>&1
        if !errorlevel! equ 0 set SKIP_REASON=not run with a forced heap threshold: GC_STRESS_SKIP marker
    )

    if !COMPILE_RESULT! neq 0 (
        if defined EXPECT_ERR (
            REM Compiler rejected bad code as expected — verify it produced output
            for %%s in ("%REGRESSION_DIR%\%RESULTS_DIR%\%%~nf_compile.log") do set LOG_SIZE=%%~zs
            if !LOG_SIZE! gtr 0 (
                if defined EXPECT_MSG (
                    findstr /L /C:"!EXPECT_MSG!" "%REGRESSION_DIR%\%RESULTS_DIR%\%%~nf_compile.log" >nul 2>&1
                    if !errorlevel! equ 0 (
                        set ERROR_COUNT=!EXPECT_COUNT!
                        REM Counted without 'find': from Git Bash, PATH can name
                        REM GNU find first, which then walks the disk.
                        if defined EXPECT_COUNT (
                            set /a ERROR_COUNT=0
                            for /f "delims=" %%c in ('findstr /L /C:".obs:(" "%REGRESSION_DIR%\%RESULTS_DIR%\%%~nf_compile.log"') do set /a ERROR_COUNT+=1
                            for /f "delims=" %%c in ('findstr /L /C:"): Warning:" "%REGRESSION_DIR%\%RESULTS_DIR%\%%~nf_compile.log"') do set /a ERROR_COUNT-=1
                        )
                        if "!ERROR_COUNT!"=="!EXPECT_COUNT!" (
                            echo   PASS ^(compile error as expected^)
                            set /a PASS_COUNT+=1
                        ) else (
                            echo   FAIL ^(expected !EXPECT_COUNT! compile errors, got !ERROR_COUNT!^)
                            >>"%FAILED_FILE%" echo %%~nf - expected !EXPECT_COUNT! compile errors, got !ERROR_COUNT!
                            type "%REGRESSION_DIR%\%RESULTS_DIR%\%%~nf_compile.log" 2>nul
                            set /a FAIL_COUNT+=1
                        )
                    ) else (
                        echo   FAIL ^(compile error does not contain expected message: !EXPECT_MSG!^)
                        >>"%FAILED_FILE%" echo %%~nf - compile error does not contain expected message: !EXPECT_MSG!
                        type "%REGRESSION_DIR%\%RESULTS_DIR%\%%~nf_compile.log" 2>nul
                        set /a FAIL_COUNT+=1
                    )
                ) else (
                    echo   WARN ^(marker names no message; write '# EXPECT_COMPILE_ERROR: ^<expected message^>'^)
                    echo   PASS ^(compile error as expected^)
                    set /a PASS_COUNT+=1
                )
            ) else (
                echo   FAIL ^(compiler produced no output — possible crash^)
                >>"%FAILED_FILE%" echo %%~nf - compiler produced no output ^(possible crash^)
                set /a FAIL_COUNT+=1
            )
        ) else (
            echo   FAIL ^(compilation error^)
            >>"%FAILED_FILE%" echo %%~nf - compilation error
            set /a FAIL_COUNT+=1
        )
    ) else (
        if defined EXPECT_ERR (
            echo   FAIL ^(should have failed to compile^)
            >>"%FAILED_FILE%" echo %%~nf - should have failed to compile
            set /a FAIL_COUNT+=1
        ) else if defined SKIP_REASON (
            echo   SKIP ^(!SKIP_REASON!^)
            set /a SKIP_COUNT+=1
        ) else (
            REM Per-test opt-out for auto-JIT (mirrors the bash runner)
            REM the marker is '# JIT_DISABLE' at column 0 (/B). findstr cannot anchor the end of
            REM an LF-ended line, so this is begin-anchored only; the POSIX runner is exact. A
            REM substring match disabled the JIT for tests whose comments merely mentioned it
            set OBJECK_JIT_DISABLE=
            findstr /B /C:"# JIT_DISABLE" "%REGRESSION_DIR%\%%f" >nul 2>&1
            if !errorlevel! equ 0 set OBJECK_JIT_DISABLE=1

            REM Run from regression directory. The watchdog (see TEST_TIMEOUT above)
            REM kills a run that outlives the limit and names the test in
            REM TIMED_OUT_FILE before it does, so the name is there when the run returns.
            "%ABS_VM%" %OBJECK_VM_ARGS% "%%~nf.obe" > "%RESULTS_DIR%\%%~nf_output.txt" 2>&1
            set RUN_RESULT=!errorlevel!
            set TIMED_OUT=
            if exist "%TIMED_OUT_FILE%" findstr /X /C:"%%~nf" "%TIMED_OUT_FILE%" >nul 2>&1 && set TIMED_OUT=1

            if defined TIMED_OUT (
                echo   FAIL ^(timed out: %TEST_TIMEOUT%s, or the test's own TIMEOUT if longer^)
                >>"%FAILED_FILE%" echo %%~nf - timed out: %TEST_TIMEOUT%s, or its own TIMEOUT if longer ^(possible hang / infinite loop^)
                echo   --- output ---
                type "%RESULTS_DIR%\%%~nf_output.txt" 2>nul
                echo   --------------
                set /a FAIL_COUNT+=1
            ) else if defined EXPECT_RT_ERR (
                REM Runtime error expected — PASS if VM exited non-zero with output
                for %%s in ("%REGRESSION_DIR%\%RESULTS_DIR%\%%~nf_output.txt") do set OUT_SIZE=%%~zs
                if !RUN_RESULT! neq 0 (
                    if !OUT_SIZE! gtr 0 (
                        echo   PASS ^(runtime error as expected^)
                        set /a PASS_COUNT+=1
                    ) else (
                        echo   FAIL ^(VM produced no output — possible crash^)
                        >>"%FAILED_FILE%" echo %%~nf - VM produced no output ^(possible crash^)
                        set /a FAIL_COUNT+=1
                    )
                ) else (
                    echo   FAIL ^(should have failed at runtime^)
                    >>"%FAILED_FILE%" echo %%~nf - should have failed at runtime
                    set /a FAIL_COUNT+=1
                )
            ) else (
                if !RUN_RESULT! neq 0 (
                    echo   FAIL ^(runtime error^)
                    >>"%FAILED_FILE%" echo %%~nf - runtime error ^(exit !RUN_RESULT!^)
                    REM Show what the test actually said. Without this a CI
                    REM failure gives only a test name, and the captured output
                    REM sits unread in results\ on a runner that is then thrown
                    REM away -- so diagnosing needs another full CI round trip.
                    echo   --- output ---
                    type "%RESULTS_DIR%\%%~nf_output.txt" 2>nul
                    echo   --------------
                    set /a FAIL_COUNT+=1
                ) else (
                    REM Exit 0 after printing "SKIP:" means the checks never
                    REM ran. Counting it as a pass overstates coverage.
                    findstr /b /c:"SKIP:" "%RESULTS_DIR%\%%~nf_output.txt" >nul 2>&1
                    if !errorlevel! equ 0 (
                        echo   SKIP
                        set /a SKIP_COUNT+=1
                    ) else (
                        echo   PASS
                        set /a PASS_COUNT+=1
                    )
                )
            )
        )
    )
)

REM The watchdog exits at its next look once this file is gone.
if exist "%WATCHDOG_RUNNING%" del "%WATCHDOG_RUNNING%"

echo.
echo ========================================
echo   Results: !PASS_COUNT! passed, !SKIP_COUNT! skipped, !FAIL_COUNT! failed
echo ========================================

REM List exactly what failed so the reader never has to scroll the full log.
if !FAIL_COUNT! gtr 0 (
    echo.
    echo Failed tests:
    if exist "%FAILED_FILE%" for /f "usebackq delims=" %%l in ("%FAILED_FILE%") do echo   x %%l
)

REM Emit a GitHub Actions step summary when running in CI.
if defined GITHUB_STEP_SUMMARY (
    >>"%GITHUB_STEP_SUMMARY%" echo ### Regression - %PLATFORM%: !PASS_COUNT! passed, !FAIL_COUNT! failed
    >>"%GITHUB_STEP_SUMMARY%" echo.
    if !FAIL_COUNT! gtr 0 (
        >>"%GITHUB_STEP_SUMMARY%" echo ^| Result ^| Test - reason ^|
        >>"%GITHUB_STEP_SUMMARY%" echo ^| :----: ^| :------------ ^|
        if exist "%FAILED_FILE%" for /f "usebackq delims=" %%l in ("%FAILED_FILE%") do >>"%GITHUB_STEP_SUMMARY%" echo ^| FAIL ^| %%l ^|
    ) else (
        >>"%GITHUB_STEP_SUMMARY%" echo All regression tests passed
    )
    >>"%GITHUB_STEP_SUMMARY%" echo.
)

if !FAIL_COUNT! gtr 0 exit /b 1
exit /b 0
