@echo off
rem Build and run Choplifter GL. Needs obc and obr on PATH and OBJECK_LIB_PATH set.
rem An argument picks a mode: demo (the autopilot flies a level), or a city number 1-6.
setlocal
cd /d "%~dp0"
set SRC=choplifter.obs,kit.obs,city.obs,world.obs,chopper.obs,sound.obs,fx.obs,actors.obs,story.obs
obc -src %SRC% -lib sdl2,sdl_gl,collect -dest "%TEMP%\choplifter.obe" || exit /b 1
obr "%TEMP%\choplifter.obe" %*
