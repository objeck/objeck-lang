@echo off
rem Build and run Draughts Arena. Needs obc and obr on PATH and OBJECK_LIB_PATH set.
rem An argument previews one part: kings, win, lose, finish, auto.
setlocal
cd /d "%~dp0"
set SHARED=../checkers/checkers_engine.obs,../checkers/checkers_music.obs,../checkers/checkers_audio.obs
set SRC=arena.obs,rules.obs,computer.obs,settings.obs,sound.obs,shapes.obs,stage.obs,piece.obs,costumes.obs,army.obs,crowd.obs,announcer.obs,effects.obs,camera.obs,screens.obs
obc -src %SRC%,%SHARED% -lib sdl2,sdl_gl,collect -dest "%TEMP%\draughts_arena.obe" || exit /b 1
if /i "%~1"=="build" exit /b 0
obr "%TEMP%\draughts_arena.obe" %*
