@echo off
REM Debugger regression tests for Windows
REM Usage: run_debugger_tests.cmd [x64|arm64]

setlocal enabledelayedexpansion

set PLATFORM=%1
if "%PLATFORM%"=="" set PLATFORM=x64

REM Detect platform-specific deployment directory
set DEPLOY_DIR=..\..\core\release\deploy-%PLATFORM%
if not exist "%DEPLOY_DIR%" (
    set DEPLOY_DIR=..\..\core\release\deploy
    if not exist "!DEPLOY_DIR!" (
        echo ERROR: Could not find deployment directory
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
set ABS_DEBUGGER=%CD%\obd.exe
popd

REM Set library path
pushd "%DEPLOY_DIR%\lib"
set OBJECK_LIB_PATH=%CD%
popd

set NATIVE_LIB_DIR=%DEPLOY_DIR%\lib\native
if exist "%NATIVE_LIB_DIR%" set PATH=%NATIVE_LIB_DIR%;%PATH%

if not exist "%RESULTS_DIR%" mkdir "%RESULTS_DIR%"

REM Check for debugger binary
if not exist "%ABS_DEBUGGER%" (
    echo WARNING: debugger binary not found at %ABS_DEBUGGER%, skipping
    exit /b 0
)

set PASS_COUNT=0
set FAIL_COUNT=0

echo ========================================
echo   Objeck Debugger Test Suite
echo   Platform: %PLATFORM%
echo ========================================
echo.

REM Compile test program with debug symbols
echo Compiling debugger test program...
pushd "%ABS_BIN_DIR%"
"%ABS_COMPILER%" -src "%REGRESSION_DIR%\debugger_test.obs" -dest "%REGRESSION_DIR%\debugger_test.obe" -debug > "%REGRESSION_DIR%\%RESULTS_DIR%\debugger_compile.log" 2>&1
set COMPILE_RESULT=!errorlevel!
popd

if !COMPILE_RESULT! neq 0 (
    echo   FAIL ^(compilation error^)
    exit /b 1
)
echo   Compiled successfully.
echo.

REM Collection-printing fixture (needs gen_collect)
echo Compiling collection test program...
pushd "%ABS_BIN_DIR%"
"%ABS_COMPILER%" -src "%REGRESSION_DIR%\debugger_coll_test.obs" -lib gen_collect -dest "%REGRESSION_DIR%\debugger_coll_test.obe" -debug > nul 2>&1
set COLL_COMPILE_RESULT=!errorlevel!
popd

if !COLL_COMPILE_RESULT! neq 0 (
    echo   FAIL ^(collection test compilation error^)
    exit /b 1
)
echo   Compiled successfully.
echo.

REM Evaluator/bookkeeping fixture
echo Compiling evaluator test program...
pushd "%ABS_BIN_DIR%"
"%ABS_COMPILER%" -src "%REGRESSION_DIR%\debugger_eval_test.obs" -dest "%REGRESSION_DIR%\debugger_eval_test.obe" -debug > nul 2>&1
set EVAL_COMPILE_RESULT=!errorlevel!
popd

if !EVAL_COMPILE_RESULT! neq 0 (
    echo   FAIL ^(evaluator test compilation error^)
    exit /b 1
)
echo   Compiled successfully.
echo.

REM Multithreaded fixture
echo Compiling thread test program...
pushd "%ABS_BIN_DIR%"
"%ABS_COMPILER%" -src "%REGRESSION_DIR%\debugger_thread_test.obs" -dest "%REGRESSION_DIR%\debugger_thread_test.obe" -debug > nul 2>&1
set THREAD_COMPILE_RESULT=!errorlevel!
popd

if !THREAD_COMPILE_RESULT! neq 0 (
    echo   FAIL ^(thread test compilation error^)
    exit /b 1
)
echo   Compiled successfully.
echo.

REM Probabilistic model fixture (needs ai)
echo Compiling model test program...
pushd "%ABS_BIN_DIR%"
"%ABS_COMPILER%" -src "%REGRESSION_DIR%\debugger_model_test.obs" -lib gen_collect,ai -dest "%REGRESSION_DIR%\debugger_model_test.obe" -debug > nul 2>&1
set MODEL_COMPILE_RESULT=!errorlevel!
popd

if !MODEL_COMPILE_RESULT! neq 0 (
    echo   FAIL ^(model test compilation error^)
    exit /b 1
)
echo   Compiled successfully.
echo.

REM Run debugger tests via PowerShell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%REGRESSION_DIR%\run_debugger_tests_win.ps1" -Debugger "%ABS_DEBUGGER%" -TestBin "%REGRESSION_DIR%\debugger_test.obe" -CollBin "%REGRESSION_DIR%\debugger_coll_test.obe" -EvalBin "%REGRESSION_DIR%\debugger_eval_test.obe" -ThreadBin "%REGRESSION_DIR%\debugger_thread_test.obe" -ModelBin "%REGRESSION_DIR%\debugger_model_test.obe" -SrcDir "%REGRESSION_DIR%" -ResultsDir "%REGRESSION_DIR%\%RESULTS_DIR%"
set TEST_RESULT=!errorlevel!

REM Clean up
del /q "%REGRESSION_DIR%\debugger_test.obe" 2>nul
del /q "%REGRESSION_DIR%\debugger_coll_test.obe" 2>nul
del /q "%REGRESSION_DIR%\debugger_eval_test.obe" 2>nul
del /q "%REGRESSION_DIR%\debugger_thread_test.obe" 2>nul
del /q "%REGRESSION_DIR%\debugger_model_test.obe" 2>nul

exit /b !TEST_RESULT!
