@echo off
REM Compile and play Rift Arena (gl_arena.obs) or, with an argument, any GL/SDL example here.
REM
REM   .\play_arena.cmd              Rift Arena
REM   .\play_arena.cmd space_shooter    the 2D shooter (needs sdl_game, json, gen_collect)
REM
REM Uses the deploy tree under core\release. The sound files the game writes go to a scratch
REM folder under %TEMP%, not into the repository.
setlocal
set NAME=%~1
if "%NAME%"=="" set NAME=gl_arena

set HERE=%~dp0
set HERE=%HERE:~0,-1%
set TREE=%HERE%\..\..\core\release\deploy-x64
set OBJECK_LIB_PATH=%TREE%\lib
set WORK=%TEMP%\objeck-play
if not exist "%WORK%" mkdir "%WORK%"

set LIBS=sdl2,sdl_gl
if /i "%NAME%"=="space_shooter" set LIBS=sdl2,sdl_game,json,gen_collect

echo Compiling %NAME% ...
"%TREE%\bin\obc.exe" -src "%HERE%\%NAME%.obs" -lib %LIBS% -dest "%WORK%\%NAME%.obe"
if errorlevel 1 (
	echo.
	echo Compile failed.
	pause
	exit /b 1
)
if defined NOLAUNCH exit /b 0

echo Starting. Escape quits.
pushd "%WORK%"
"%TREE%\bin\obr.exe" "%WORK%\%NAME%.obe"
popd
if errorlevel 1 pause
