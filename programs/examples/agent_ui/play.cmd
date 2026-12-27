@echo off
rem Build and run Objeck Agent Studio. Needs obc and obr on PATH and OBJECK_LIB_PATH set.
rem   play.cmd                  the scripted model: no key, no network
rem   play.cmd build            only compile
rem   play.cmd ollama llama3.2 "What is 17 * 23?"     a real model (also anthropic, openai, gemini)
setlocal
cd /d "%~dp0"
set SRC=agent_ui_main.obs,agent_ui.obs,agent_ui_pane.obs,agent_ui_kit.obs,agent_ui_feed.obs,agent_ui_run.obs
obc -src %SRC% -lib sdl2,sdl_gl,agent,ai_api,llm_util,regex,net,json,cipher,misc,collect -dest "%TEMP%\agent_ui.obe" || exit /b 1
if /i "%~1"=="build" exit /b 0
obr "%TEMP%\agent_ui.obe" %*
