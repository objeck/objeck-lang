@echo off
rem Build and run Lifter One. Needs obc and obr on PATH and OBJECK_LIB_PATH set.
rem An argument picks a mode: demo (the autopilot flies a level), tour (it flies every city
rem until closed), or a city number 1-10.
setlocal
cd /d "%~dp0"
set SRC=lifter_one.obs,kit.obs,city.obs,world.obs,chopper.obs,sound.obs,fx.obs,actors.obs,story.obs,locals.obs,music.obs,life.obs,collide.obs,boss.obs
obc -src %SRC% -lib sdl2,sdl_gl,collect -dest "%TEMP%\lifter_one.obe" || exit /b 1
if /i "%~1"=="build" exit /b 0
obr "%TEMP%\lifter_one.obe" %*
