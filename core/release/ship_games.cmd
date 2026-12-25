@echo off
REM Copy the games listed in programs\examples\games.txt into a deploy tree and build each one
REM from the packaged copy with that tree's own compiler. deploy_windows.cmd calls this from
REM core\release; ship_games.sh is the POSIX half.
REM
REM usage, from core\release: ship_games.cmd <deploy_dir> <x64|arm64>
setlocal
set SOURCE_DIR=..\..\programs\examples
set GAMES_DIR=%~f1\examples\games

if not exist "%SOURCE_DIR%\games.txt" (
	echo games.txt is missing: %SOURCE_DIR%\games.txt
	goto failed
)
set COUNT=0
for /f "usebackq eol=# delims=" %%f in ("%SOURCE_DIR%\games.txt") do call :copy_one "%%f" || goto failed
if %COUNT% LSS 1 (
	echo games.txt names no files
	goto failed
)
REM A listing that lost a game's launcher would still copy and, on a cross-built tree, never be built.
for %%g in (checkers draughts lifter_one) do (
	if not exist "%GAMES_DIR%\%%g\play.cmd" (
		echo the game %%g has no play.cmd in %GAMES_DIR%
		goto failed
	)
)

REM An arm64 tree built on an x64 machine has a compiler that cannot run here. The libraries are
REM bytecode, so an x64 compiler compiles the games against this tree's libraries; only running
REM them needs arm64. It comes from deploy-x64, else from the compiler project, which is built
REM here when nothing has been: the release builds the arm64 package on a fresh x64 machine, and
REM a package whose games nothing compiled must not be published.
set "BUILD_BIN=%~f1\bin"
if /i not "%2"=="arm64" goto have_compiler
if /i "%PROCESSOR_ARCHITECTURE%"=="ARM64" goto have_compiler
set "BUILD_BIN=%~dp0deploy-x64\bin"
if exist "%BUILD_BIN%\obc.exe" goto have_compiler
set "BUILD_BIN=%~dp0..\compiler\Release\win64"
if exist "%BUILD_BIN%\obc.exe" goto have_compiler
echo building an x64 compiler to check the games with
msbuild "%~dp0objeck.sln" /t:compiler /p:Configuration=Release /p:Platform=x64 /m /v:minimal /nologo
if errorlevel 1 goto failed
if exist "%BUILD_BIN%\obc.exe" goto have_compiler
echo the x64 compiler was not built, so the games cannot be checked
goto failed

:have_compiler
set "PATH=%BUILD_BIN%;%PATH%"
set "OBJECK_LIB_PATH=%~f1\lib"
REM Each play.cmd changes folder under its own setlocal, which restores it on return. The
REM pushd and popd keep the caller of this script in core\release even without that.
pushd .
for %%g in (checkers draughts lifter_one) do (
	call "%GAMES_DIR%\%%g\play.cmd" build || goto failed
)
popd
echo games verified: checkers, draughts and lifter_one build from %GAMES_DIR%
exit /b 0

:copy_one
set "FILE=%~1"
set "FILE=%FILE:/=\%"
for %%d in ("%GAMES_DIR%\%FILE%") do if not exist "%%~dpd" mkdir "%%~dpd"
if not exist "%SOURCE_DIR%\%FILE%" (
	echo games.txt names a file that is not there: %SOURCE_DIR%\%FILE%
	exit /b 1
)
copy /y "%SOURCE_DIR%\%FILE%" "%GAMES_DIR%\%FILE%" >nul || exit /b 1
set /a COUNT+=1
exit /b 0

:failed
echo.
echo ============================================================
echo  ERROR: packaging the example games failed - aborting deploy
echo ============================================================
exit /b 1
