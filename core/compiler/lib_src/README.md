# Library sources

The Objeck source of the standard libraries. Each `.obs` file here is compiled, alone or with its
neighbours, into one `.obl` in [`core/lib`](../../lib/README.md). This is the place to read how a
class works; to learn how to use a library, follow the page in the right-hand column. For diagrams of
how the classes fit together, see the [class maps](../../../docs/CLASS_MAP.md); for the libraries with a
C++ half, [Objeck and native code](../../../docs/NATIVE_BOUNDARY.md).

Using a library takes a `use` line in the program and a `-lib` list at compile time. `obc` links
`lang` and `gen_collect` by itself and does not pull in a library's own dependencies, so each page
gives the whole list:

```ruby
use Data.JSON;

class Read {
  function : Main(args : String[]) ~ Nil {
    # parse text into a tree of JSON elements, then read one member
    root := JsonParser->TextToElement("{\"name\":\"Ada\"}");
    root->Get("name")->GetString()->PrintLine();
  }
}
```

```text
$ obc -src read.obs -lib json
$ obr read.obe
Ada
```

Full class and method reference: <https://www.objeck.org/api/latest/>

## Sources, libraries and pages

| Source | Library | Start here |
|---|---|---|
| `lang.obs` | `lang` (always linked) | [language features](../../../docs/FEATURES.md) |
| `gen_collect.obs` | `gen_collect` (linked by default) | [collections guide](../../../docs/guides/collections.md) |
| `concurrent.obs` | `concurrent` | [concurrency](../../../docs/libraries/concurrency.md) |
| `actor.obs`, `actor_agents.obs` | `actor`, `actor_agents` | [actors](../../../docs/libraries/actor.md) |
| `json.obs` | `json` | [JSON](../../../docs/libraries/json.md) |
| `json_stream.obs` | `json_stream` | [streaming JSON](../../../docs/libraries/json_stream.md) |
| `xml.obs`, `regex.obs` | `xml`, `regex` | [XML](../../../docs/libraries/xml.md), [regular expressions](../../../docs/libraries/regex.md) |
| `csv.obs` | `csv` | [CSV](../../../docs/libraries/csv.md) |
| `cipher.obs` | `cipher` | [encryption and hashing](../../../docs/libraries/cipher.md) |
| `math.obs` | `math` | [exact arithmetic](../../../docs/libraries/math.md) |
| `odbc.obs` | `odbc` | [ODBC](../../../docs/libraries/odbc.md) |
| `query.obs`, `query_server.obs`, `query_ml.obs`, `query_vision.obs`, `query_vision_local.obs`, `query_odbc.obs` | one library each | [Query.Structured guide](../../../docs/guides/query.md) |
| `net_common.obs`, `net.obs`, `net_secure.obs` | `net` | [HTTP guide](../../../docs/guides/http.md), [OAuth](../../../docs/libraries/oauth.md) |
| `net_server.obs` | `net_server` | [HTTP guide](../../../docs/guides/http.md) |
| `web_server.obs` | `web_server` | [web server](../../../docs/libraries/web_server.md) |
| `json_rpc.obs` | `json_rpc` | [JSON-RPC](../../../docs/libraries/json_rpc.md) |
| `net_h2.obs` | `net_h2` | [HTTP/2](../../../docs/libraries/http2.md) |
| `net_quic.obs` | `net_quic` | [HTTP/3](../../../docs/libraries/http3.md) |
| `rss.obs` | `rss` | [RSS](../../../docs/libraries/rss.md) |
| `openai.obs` | `openai` | [OpenAI](../../../docs/libraries/openai.md) |
| `gemini.obs` | `gemini` | [Gemini](../../../docs/libraries/gemini.md) |
| `ollama.obs` | `ollama` | [Ollama](../../../docs/libraries/ollama.md) |
| `llm_util.obs` | `llm_util` | [LLM utilities](../../../docs/libraries/llm_util.md) |
| `ai_api.obs` | `ai_api` (the provider-neutral model, request, reply and endpoint, and the four provider adapters) | [agents](../../../docs/libraries/agent.md) |
| `ai_speech.obs` | `ai_api` (speech: `AiAudio`, `AiTranscriber`, `AiSynthesizer` and the cloud adapters) | [ai_api](../../../docs/libraries/ai_api.md) |
| `ai_api_local.obs` | `ai_api_local` (`LocalTextModel`, a model on this machine as an `AiModel`, and `LocalSynthesizer`, a voice as an `AiSynthesizer`) | [local models](../../../docs/libraries/local_models.md) |
| `agent.obs`, `agent_json.obs`, `mcp_agent.obs` | `agent`, `agent_json`, `mcp_agent` | [agents](../../../docs/libraries/agent.md) |
| `mcp.obs` | `mcp` | [MCP](../../../docs/libraries/mcp.md) |
| `rag.obs`, `rag_adapters.obs` | `rag`, `rag_adapters` | [RAG](../../../docs/libraries/rag.md) |
| `ai_prob.obs` | `ai` | [probabilistic programs](../../../docs/libraries/probabilistic.md) |
| `ai_search.obs`, `ai_game.obs`, `ai_optimize.obs`, `ai_rl.obs` | `ai` | [game AI guide](../../../docs/guides/ai.md) |
| `telemetry.obs` | `telemetry` | [telemetry](../../../docs/libraries/telemetry.md) |
| `nlp.obs`, `nlp_topics_*.obs` | `nlp`, `nlp_topics` | [NLP](../../../docs/libraries/nlp.md) |
| `local_models_*.obs` | `local_models` (local models, text generation, tokenizers, chat templates and model management) | [local models](../../../docs/libraries/local_models.md) |
| `ml_*.obs` | `ml`, `ml_boost`, `ml_cnn`, `ml_timeseries` and more | [machine learning](../../../docs/libraries/ml.md) |
| `stats.obs` | `stats` | [statistics](../../../docs/libraries/stats.md) |
| `plot.obs`, `plot_sdl.obs` | `plot`, `plot_sdl` | [plotting](../../../docs/libraries/plot.md) |
| `opencv.obs` | `opencv` | [OpenCV](../../../docs/libraries/opencv.md) |
| `models.obs`, `onnx.obs` | `models`, `onnx` | [ONNX](../../../docs/libraries/onnx.md), [face recognition](../../../docs/libraries/face_recognition.md), [Phi-3](../../../docs/libraries/phi3.md) |
| `inference.obs` | `inference` (client for model servers) | [inference servers](../../../docs/libraries/inference.md) |
| `ai_hub.obs` | `ai_hub` (Hugging Face downloads) | [model hub](../../../docs/libraries/ai_hub.md) |
| `sdl2.obs`, `sdl_game.obs` | `sdl2`, `sdl_game` | [2D games with SDL2](../../../docs/libraries/sdl.md) |
| `sdl_gl.obs` | `sdl_gl` | [OpenGL](../../../docs/opengl.md) |
| `lame.obs` | `lame` | [MP3 encoding](../../../docs/libraries/lame.md) |
| `misc.obs` | `misc` | [source](misc.obs) |
| `diags.obs` | `diags` (used by the language server) | [language server](../../../tools/lsp/README.md) |

## Building the libraries

[`core/compiler/build_libs.sh`](../build_libs.sh) is the one list of every library, its source
files and its dependencies, in build order:

```text
cd core/compiler
./build_libs.sh <path-to-obc>
```

`lang.obl` is not built by that script. The platform deploy scripts in
[`core/release`](../../release) put a complete tree together. To add a library, see
[core/lib/README.md](../../lib/README.md#adding-new-libraries).
