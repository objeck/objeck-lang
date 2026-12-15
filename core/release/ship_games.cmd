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
REM bytecode, so the x64 compiler from deploy-x64 compiles the games against this tree's libraries;
REM only running them needs arm64. Without that compiler nothing can check the games, which is said
REM out loud rather than passing quietly.
set "BUILD_BIN=%~f1\bin"
if /i "%2"=="arm64" if /i not "%PROCESSOR_ARCHITECTURE%"=="ARM64" (
	if exist "%~dp0deploy-x64\bin\obc.exe" (
		set "BUILD_BIN=%~dp0deploy-x64\bin"
	) else (
		echo WARNING: the games were copied but NOT compiled: the arm64 compiler cannot run on this machine and there is no deploy-x64 compiler to check them with
		exit /b 0
	)
)

set "PATH=%BUILD_BIN%;%PATH%"
set "OBJECK_LIB_PATH=%~f1\lib"
for %%g in (checkers draughts lifter_one) do (
	call "%GAMES_DIR%\%%g\play.cmd" build || goto failed
)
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
