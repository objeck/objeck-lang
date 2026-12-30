@echo off
SETLOCAL

cd /d %~dp0

SET VERSION=%1
IF "%VERSION%"=="" SET VERSION=0.0.0

SET OBJECK_ROOT=..\..\..\..
SET LIB_SRC=%OBJECK_ROOT%\core\compiler\lib_src

REM The release tree is named deploy-x64/deploy-arm64 on some platforms and
REM plain deploy on others, so probe instead of hardcoding one of them.
SET DEPLOY_NAME=
FOR %%C IN (deploy-x64 deploy-arm64 deploy) DO (
	IF NOT DEFINED DEPLOY_NAME (
		IF EXIST "%OBJECK_ROOT%\core\release\%%C\bin" SET DEPLOY_NAME=%%C
	)
)

IF NOT DEFINED DEPLOY_NAME (
	echo Failed: no deploy tree under %OBJECK_ROOT%\core\release
	echo   ^(looked for deploy-x64, deploy-arm64, deploy^)
	EXIT /B 1
)

REM Resolve to an absolute path outside the loop, where %CD% expands correctly.
pushd "%OBJECK_ROOT%\core\release\%DEPLOY_NAME%"
SET DEPLOY_DIR=%CD%
popd

REM Call the toolchain by absolute path. Relying on PATH picks up a system-wide
REM Objeck install ahead of the build tree, which then fails against these
REM libraries with a tool chain version mismatch.
SET OBC=%DEPLOY_DIR%\bin\obc.exe
SET OBR=%DEPLOY_DIR%\bin\obr.exe
SET OBJECK_LIB_PATH=%DEPLOY_DIR%\lib
IF EXIST "%DEPLOY_DIR%\lib\native" SET PATH=%DEPLOY_DIR%\lib\native;%PATH%

del /q *.obe 2>nul

"%OBC%" -src doc_json.obs,doc_parser.obs -lib gen_collect,xml,json,cipher -dest doc_json.obe
if %ERRORLEVEL% NEQ 0 (
	echo Failed: doc_json.obe
	exit /b 1
)

"%OBR%" doc_json.obe templates "%VERSION%" ^
	%LIB_SRC%\lang.obs ^
	%LIB_SRC%\regex.obs ^
	%LIB_SRC%\json_stream.obs ^
	%LIB_SRC%\json.obs ^
	%LIB_SRC%\xml.obs ^
	%LIB_SRC%\cipher.obs ^
	%LIB_SRC%\odbc.obs ^
	%LIB_SRC%\csv.obs ^
	%LIB_SRC%\math.obs ^
	%LIB_SRC%\query.obs ^
	%LIB_SRC%\query_server.obs ^
	%LIB_SRC%\query_ml.obs ^
	%LIB_SRC%\query_odbc.obs ^
	%LIB_SRC%\query_vision.obs ^
	%LIB_SRC%\query_vision_local.obs ^
	%LIB_SRC%\sdl2.obs ^
	%LIB_SRC%\sdl_game.obs ^
	%LIB_SRC%\sdl_gl.obs ^
	%LIB_SRC%\gen_collect.obs ^
	%LIB_SRC%\concurrent.obs ^
	%LIB_SRC%\actor.obs ^
	%LIB_SRC%\net_common.obs ^
	%LIB_SRC%\net.obs ^
	%LIB_SRC%\net_secure.obs ^
	%LIB_SRC%\net_server.obs ^
	%LIB_SRC%\net_h2.obs ^
	%LIB_SRC%\net_quic.obs ^
	%LIB_SRC%\rss.obs ^
	%LIB_SRC%\misc.obs ^
	%LIB_SRC%\diags.obs ^
	%LIB_SRC%\ml_core.obs ^
	%LIB_SRC%\ml_sparse.obs ^
	%LIB_SRC%\ml_linear.obs ^
	%LIB_SRC%\ml_tree.obs ^
	%LIB_SRC%\ml_bayes.obs ^
	%LIB_SRC%\ml_neighbors.obs ^
	%LIB_SRC%\ml_cluster.obs ^
	%LIB_SRC%\ml_data.obs ^
	%LIB_SRC%\ml_svm.obs ^
	%LIB_SRC%\ml_outlier.obs ^
	%LIB_SRC%\ml_embed.obs ^
	%LIB_SRC%\ml_lab.obs ^
	%LIB_SRC%\ml_boost.obs ^
	%LIB_SRC%\ml_vector.obs ^
	%LIB_SRC%\ml_report.obs ^
	%LIB_SRC%\ml_verify.obs ^
	%LIB_SRC%\ml_timeseries.obs ^
	%LIB_SRC%\ml_timeseries_models.obs ^
	%LIB_SRC%\ml_timeseries_arima.obs ^
	%LIB_SRC%\ml_timeseries_eval.obs ^
	%LIB_SRC%\ml_cnn.obs ^
	%LIB_SRC%\nlp_topics_text.obs ^
	%LIB_SRC%\nlp_topics_lda.obs ^
	%LIB_SRC%\nlp_topics_metrics.obs ^
	%LIB_SRC%\nlp_topics_viz.obs ^
	%LIB_SRC%\plot.obs ^
	%LIB_SRC%\plot_sdl.obs ^
	%LIB_SRC%\stats.obs ^
	%LIB_SRC%\telemetry.obs ^
	%LIB_SRC%\ai_search.obs ^
	%LIB_SRC%\ai_game.obs ^
	%LIB_SRC%\ai_optimize.obs ^
	%LIB_SRC%\ai_rl.obs ^
	%LIB_SRC%\ai_prob.obs ^
	%LIB_SRC%\nlp.obs ^
	%LIB_SRC%\local_models_bert.obs ^
	%LIB_SRC%\local_models_store.obs ^
	%LIB_SRC%\local_models_tokenizer.obs ^
	%LIB_SRC%\local_models_pattern.obs ^
	%LIB_SRC%\local_models_normalizer.obs ^
	%LIB_SRC%\local_models_unicode.obs ^
	%LIB_SRC%\local_models_template.obs ^
	%LIB_SRC%\local_models_template_run.obs ^
	%LIB_SRC%\local_models_text.obs %LIB_SRC%\local_models_image.obs %LIB_SRC%\local_models_vision.obs %LIB_SRC%\local_models_segment_pose.obs %LIB_SRC%\local_models_vlm.obs %LIB_SRC%\local_models_voice.obs %LIB_SRC%\local_models_speech.obs^
	%LIB_SRC%\ml_clip.obs ^
	%LIB_SRC%\ai_hub.obs ^
	%LIB_SRC%\openai.obs ^
	%LIB_SRC%\gemini.obs ^
	%LIB_SRC%\llm_util.obs ^
	%LIB_SRC%\ai_api.obs ^
	%LIB_SRC%\ai_speech.obs ^
	%LIB_SRC%\ollama.obs ^
	%LIB_SRC%\agent.obs ^
	%LIB_SRC%\actor_agents.obs ^
	%LIB_SRC%\mcp.obs ^
	%LIB_SRC%\mcp_agent.obs ^
	%LIB_SRC%\agent_json.obs ^
	%LIB_SRC%\rag.obs ^
	%LIB_SRC%\rag_adapters.obs ^
	%LIB_SRC%\ai_api_local.obs ^
	%LIB_SRC%\models.obs ^
	%LIB_SRC%\opencv.obs ^
	%LIB_SRC%\onnx.obs %LIB_SRC%\inference.obs ^
	%LIB_SRC%\json_rpc.obs ^
	%LIB_SRC%\lame.obs ^
	%LIB_SRC%\web_server.obs
if %ERRORLEVEL% NEQ 0 (
	echo Failed: doc_json generation
	exit /b 1
)

move /y out.json ..\objk_apis.json >nul

REM Both copies must be written. The VS Code one is packaged into the .vsix, so it
REM is the index users actually get -- and it has silently shipped older than the
REM server's, because this script only ever wrote the server copy and syncing the
REM other was left to whoever remembered.
copy /y ..\objk_apis.json ..\..\clients\vscode\server\objk_apis.json >nul
if %ERRORLEVEL% NEQ 0 (
	echo Failed: could not sync objk_apis.json to the VS Code client
	exit /b 1
)
