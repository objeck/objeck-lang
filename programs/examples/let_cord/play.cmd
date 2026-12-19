@echo off
rem Build and run Let Cord. Uses obc and obr from PATH (with OBJECK_LIB_PATH set), or else
rem the deploy tree of this repository.
rem Arguments: demo (the computer plays both ends), or clay, hard, grass, carpet.
rem "build" only compiles.
setlocal
cd /d "%~dp0"
where obc >nul 2>&1
if not errorlevel 1 goto ready
set "DEPLOY=%~dp0..\..\..\core\release\deploy-x64"
if not exist "%DEPLOY%\bin\obc.exe" goto missing
set "PATH=%DEPLOY%\bin;%PATH%"
set "OBJECK_LIB_PATH=%DEPLOY%\lib"
:ready
set SRC=let_cord.obs,math.obs,court.obs,data.obs,ball.obs,input.obs,player.obs,score.obs,shot.obs,match.obs,computer.obs,tour.obs,shapes.obs,shaders.obs,motion.obs,figure.obs,lifelike.obs,stadium.obs,view.obs,hud.obs,sound.obs,controls.obs
obc -src %SRC% -lib sdl2,sdl_gl,collect -dest "%TEMP%\let_cord.obe" || exit /b 1
if /i "%~1"=="build" exit /b 0
obr "%TEMP%\let_cord.obe" %*
exit /b %errorlevel%
:missing
echo obc was not found on PATH, and there is no core\release\deploy-x64 build here.
exit /b 1
