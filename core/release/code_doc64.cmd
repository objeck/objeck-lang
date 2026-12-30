if [%1]==[] (
	echo Windows targets are: 'x64' and 'arm64'
	exit /b
)

set ZIP_BIN="\Program Files\7-Zip"

if [%1] == [arm64] (
	set TARGET="deploy-arm64"
)

if [%1] == [x64] (
	set TARGET="deploy-x64"
)

cd %TARGET%\bin
rmdir /s /q ..\html 
mkdir ..\html
.\obc -src ..\..\..\lib\code_doc\doc_html.obs,..\..\..\lib\code_doc\doc_parser.obs -lib cipher,json,xml,misc,net -dest ..\..\code_doc.obe

if [%2] NEQ [deploy] goto end
.\obr ..\..\code_doc.obe ..\..\..\lib\code_doc\templates 2026.12.1 ..\..\..\compiler\lib_src\lang.obs ..\..\..\compiler\lib_src\regex.obs ..\..\..\compiler\lib_src\json_stream.obs ..\..\..\compiler\lib_src\json.obs ..\..\..\compiler\lib_src\xml.obs ..\..\..\compiler\lib_src\cipher.obs ..\..\..\compiler\lib_src\odbc.obs ..\..\..\compiler\lib_src\csv.obs ..\..\..\compiler\lib_src\math.obs ..\..\..\compiler\lib_src\query.obs ..\..\..\compiler\lib_src\query_server.obs ..\..\..\compiler\lib_src\query_ml.obs ..\..\..\compiler\lib_src\query_odbc.obs ..\..\..\compiler\lib_src\query_vision.obs ..\..\..\compiler\lib_src\query_vision_local.obs ..\..\..\compiler\lib_src\sdl2.obs ..\..\..\compiler\lib_src\sdl_game.obs ..\..\..\compiler\lib_src\sdl_gl.obs ..\..\..\compiler\lib_src\lame.obs ..\..\..\compiler\lib_src\gen_collect.obs ..\..\..\compiler\lib_src\concurrent.obs ..\..\..\compiler\lib_src\actor.obs ..\..\..\compiler\lib_src\net_common.obs ..\..\..\compiler\lib_src\net.obs ..\..\..\compiler\lib_src\net_secure.obs ..\..\..\compiler\lib_src\net_server.obs ..\..\..\compiler\lib_src\net_h2.obs ..\..\..\compiler\lib_src\net_quic.obs ..\..\..\compiler\lib_src\web_server.obs ..\..\..\compiler\lib_src\rss.obs ..\..\..\compiler\lib_src\misc.obs ..\..\..\compiler\lib_src\diags.obs ..\..\..\compiler\lib_src\ml_core.obs ..\..\..\compiler\lib_src\ml_sparse.obs ..\..\..\compiler\lib_src\ml_linear.obs ..\..\..\compiler\lib_src\ml_tree.obs ..\..\..\compiler\lib_src\ml_bayes.obs ..\..\..\compiler\lib_src\ml_neighbors.obs ..\..\..\compiler\lib_src\ml_cluster.obs ..\..\..\compiler\lib_src\ml_data.obs ..\..\..\compiler\lib_src\ml_svm.obs ..\..\..\compiler\lib_src\ml_outlier.obs ..\..\..\compiler\lib_src\ml_embed.obs ..\..\..\compiler\lib_src\ml_lab.obs ..\..\..\compiler\lib_src\ml_boost.obs ..\..\..\compiler\lib_src\ml_vector.obs ..\..\..\compiler\lib_src\ml_report.obs ..\..\..\compiler\lib_src\ml_verify.obs ..\..\..\compiler\lib_src\ml_timeseries.obs ..\..\..\compiler\lib_src\ml_timeseries_models.obs ..\..\..\compiler\lib_src\ml_timeseries_arima.obs ..\..\..\compiler\lib_src\ml_timeseries_eval.obs ..\..\..\compiler\lib_src\ml_cnn.obs ..\..\..\compiler\lib_src\plot.obs ..\..\..\compiler\lib_src\plot_sdl.obs ..\..\..\compiler\lib_src\stats.obs ..\..\..\compiler\lib_src\telemetry.obs ..\..\..\compiler\lib_src\ai_search.obs ..\..\..\compiler\lib_src\ai_game.obs ..\..\..\compiler\lib_src\ai_optimize.obs ..\..\..\compiler\lib_src\ai_rl.obs ..\..\..\compiler\lib_src\ai_prob.obs ..\..\..\compiler\lib_src\openai.obs ..\..\..\compiler\lib_src\gemini.obs ..\..\..\compiler\lib_src\ollama.obs ..\..\..\compiler\lib_src\rag.obs ..\..\..\compiler\lib_src\rag_adapters.obs ..\..\..\compiler\lib_src\ai_api_local.obs ..\..\..\compiler\lib_src\mcp.obs ..\..\..\compiler\lib_src\mcp_agent.obs ..\..\..\compiler\lib_src\agent_json.obs ..\..\..\compiler\lib_src\ai_api.obs ..\..\..\compiler\lib_src\ai_speech.obs ..\..\..\compiler\lib_src\agent.obs ..\..\..\compiler\lib_src\actor_agents.obs ..\..\..\compiler\lib_src\llm_util.obs ..\..\..\compiler\lib_src\json_rpc.obs ..\..\..\compiler\lib_src\models.obs ..\..\..\compiler\lib_src\opencv.obs ..\..\..\compiler\lib_src\onnx.obs ..\..\..\compiler\lib_src\inference.obs ..\..\..\compiler\lib_src\nlp.obs ..\..\..\compiler\lib_src\local_models_bert.obs ..\..\..\compiler\lib_src\local_models_store.obs ..\..\..\compiler\lib_src\local_models_tokenizer.obs ..\..\..\compiler\lib_src\local_models_pattern.obs ..\..\..\compiler\lib_src\local_models_normalizer.obs ..\..\..\compiler\lib_src\local_models_unicode.obs ..\..\..\compiler\lib_src\local_models_template.obs ..\..\..\compiler\lib_src\local_models_template_run.obs ..\..\..\compiler\lib_src\local_models_text.obs ..\..\..\compiler\lib_src\local_models_image.obs ..\..\..\compiler\lib_src\local_models_vision.obs ..\..\..\compiler\lib_src\local_models_segment_pose.obs ..\..\..\compiler\lib_src\local_models_vlm.obs ..\..\..\compiler\lib_src\local_models_voice.obs ..\..\..\compiler\lib_src\local_models_speech.obs ..\..\..\compiler\lib_src\ml_clip.obs ..\..\..\compiler\lib_src\ai_hub.obs ..\..\..\compiler\lib_src\nlp_topics_text.obs ..\..\..\compiler\lib_src\nlp_topics_lda.obs ..\..\..\compiler\lib_src\nlp_topics_metrics.obs ..\..\..\compiler\lib_src\nlp_topics_viz.obs > ..\code_doc.log 2>&1
type ..\code_doc.log
REM A doc comment the parser rejects drops its member from the API reference with
REM only an ERROR line to show for it (issue #729). Refuse to package such a build.
python ..\..\..\..\tools\cicd\check_code_doc_log.py ..\code_doc.log
if errorlevel 1 (
	echo ERROR: code_doc rejected doc comment^(s^) -- members would be missing from api.zip
	exit /b 1
)
REM An api.zip with no pages shipped once (2026-09-08, locally) because nothing
REM here checked that code_doc wrote anything. Count before packaging.
set PAGES=0
REM Counted with a plain for loop: 'find' would resolve to the Unix find when this
REM runs from Git Bash, which put MSYS ahead of System32 on PATH and walked the drive.
for %%f in (..\html\*.html) do set /a PAGES+=1
if "%PAGES%"=="0" (
	echo ERROR: code_doc produced no HTML pages -- refusing to package an empty api.zip
	exit /b 1
)
echo code_doc produced %PAGES% pages

REM search_index.json is hand-built by doc_html.obs, and index.html fetches it
REM behind a .catch that swallows a parse error -- so an invalid file makes search
REM silently return nothing while the page still looks fine. One doc comment
REM carrying the literal text '\uXXXX' did exactly that and shipped for seven
REM releases. Parse it before packaging.
python -c "import json,io; json.load(io.open(r'..\html\search_index.json',encoding='utf-8'))" 2>nul
if errorlevel 1 (
	echo ERROR: search_index.json is not valid JSON -- refusing to package api.zip
	exit /b 1
)
echo search_index.json parses

	rmdir /s /q ..\doc\api
	mkdir ..\doc\api
	xcopy /e ..\html\* ..\doc\api
	mkdir ..\doc\api\style
	copy ..\..\..\lib\code_doc\templates\resources\* ..\doc\api\style
	rmdir /s /q ..\html
	cd ..\doc
	%ZIP_BIN%\7z.exe a -r -tzip api.zip api\*
	move api.zip ..\..\..\..\docs
:end

cd ..\..
