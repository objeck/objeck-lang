@echo off
rem Build and run Checkers. Needs obc and obr on PATH and OBJECK_LIB_PATH set.
rem "build" compiles without running; any other argument is passed to the game.
setlocal
cd /d "%~dp0"
set SRC=checkers_engine.obs,checkers_game.obs,checkers_ai.obs,checkers_logic.obs,checkers_draw.obs,checkers_chars.obs,checkers_fx.obs,checkers_music.obs,checkers_audio.obs,checkers.obs
obc -src %SRC% -lib sdl2,sdl_game,ai,json,collect -dest "%TEMP%\checkers.obe" || exit /b 1
if /i "%~1"=="build" exit /b 0
obr "%TEMP%\checkers.obe" %*
