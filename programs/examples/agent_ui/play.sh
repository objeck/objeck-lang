#!/bin/sh
# Build and run Objeck Agent Studio. Needs obc and obr on PATH and OBJECK_LIB_PATH set.
#   ./play.sh                  the scripted model: no key, no network
#   ./play.sh build            only compile
#   ./play.sh ollama llama3.2 "What is 17 * 23?"     a real model (also anthropic, openai, gemini)
set -e
cd "$(dirname "$0")"
SRC=agent_ui_main.obs,agent_ui.obs,agent_ui_pane.obs,agent_ui_kit.obs,agent_ui_feed.obs,agent_ui_run.obs
OUT="${TMPDIR:-/tmp}/agent_ui.obe"
obc -src "$SRC" -lib sdl2,sdl_gl,agent,ai_api,llm_util,regex,net,json,cipher,misc,collect -dest "$OUT"
if [ "${1:-}" = "build" ]; then exit 0; fi
exec obr "$OUT" "$@"
