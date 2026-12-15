@echo off
REM Copy the games listed in programs\examples\games.txt into a deploy tree and build each one
REM from the packaged copy with that tree's own compiler. deploy_windows.cmd calls this from
REM core\release; ship_games.sh is the POSIX half.
REM
REM usage, from core\release: ship_games.cmd <deploy_dir> <x64|arm64>
setlocal
set SOURCE_DIR=..\..\programs\examples
set GAMES_DIR=%~f1\examples\games

for /f "usebackq eol=# delims=" %%f in ("%SOURCE_DIR%\games.txt") do call :copy_one "%%f" || goto failed

REM An arm64 tree built on an x64 machine has a compiler that cannot run here.
if /i "%2"=="arm64" if /i not "%PROCESSOR_ARCHITECTURE%"=="ARM64" (
	echo note: games copied, not built: the arm64 compiler cannot run on this machine
	exit /b 0
)

set "PATH=%~f1\bin;%PATH%"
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
copy /y "%SOURCE_DIR%\%FILE%" "%GAMES_DIR%\%FILE%" >nul
exit /b %errorlevel%

:failed
echo.
echo ============================================================
echo  ERROR: packaging the example games failed - aborting deploy
echo ============================================================
exit /b 1
