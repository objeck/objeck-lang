# Library examples

One short, commented program for each library. Every program has a page in [`docs/libraries/`](../../../docs/libraries/) that explains it and shows its output.

```text
obc -src csv.obs -lib csv
obr csv.obe
```

Run them from this folder. The first lines of each file say how to compile and run it and what it needs.

## Data and text

| Program | What it does | `-lib` | Needs | Page |
|---|---|---|---|---|
| [`json.obs`](json.obs) | Parse and build JSON. | `json` | nothing | [json](../../../docs/libraries/json.md) |
| [`json_stream.obs`](json_stream.obs) | Read a large JSON file token by token. | `json_stream` | nothing | [json_stream](../../../docs/libraries/json_stream.md) |
| [`xml.obs`](xml.obs) | Read and write XML. | `xml` | nothing | [xml](../../../docs/libraries/xml.md) |
| [`regex.obs`](regex.obs) | Find, capture and replace with regular expressions. | `regex` | nothing | [regex](../../../docs/libraries/regex.md) |
| [`csv.obs`](csv.obs) | Read and write CSV. | `csv` | nothing | [csv](../../../docs/libraries/csv.md) |
| [`cipher.obs`](cipher.obs) | Hash, encrypt and encode. | `cipher` | nothing | [cipher](../../../docs/libraries/cipher.md) |
| [`math.obs`](math.obs) | Arithmetic on integers of any size, fractions and complex numbers. | `math` | nothing | [math](../../../docs/libraries/math.md) |
| [`odbc.obs`](odbc.obs) | Store and query rows in a database. | `odbc` | an ODBC driver | [odbc](../../../docs/libraries/odbc.md) |

## Web and networking

| Program | What it does | `-lib` | Needs | Page |
|---|---|---|---|---|
| [`web_server.obs`](web_server.obs) | A small web server and a client that calls it. | `web_server,net,net_server,json,cipher` | nothing | [web_server](../../../docs/libraries/web_server.md) |
| [`json_rpc.obs`](json_rpc.obs) | A JSON-RPC server and client. | `json_rpc,json,net,cipher` | nothing | [json_rpc](../../../docs/libraries/json_rpc.md) |
| [`http2.obs`](http2.obs) | Requests over one HTTP/2 connection. | `net_h2,net,cipher,json` | network | [http2](../../../docs/libraries/http2.md) |
| [`http3.obs`](http3.obs) | A request over HTTP/3. | `net_quic,net,cipher` | network | [http3](../../../docs/libraries/http3.md) |
| [`rss.obs`](rss.obs) | Read an RSS feed. | `rss,xml,net,cipher` | nothing | [rss](../../../docs/libraries/rss.md) |
| [`oauth.obs`](oauth.obs) | Hold an OAuth 2.0 token; with a client file, sign in. | `net_server,net,json,cipher` | nothing | [oauth](../../../docs/libraries/oauth.md) |

## Concurrency

| Program | What it does | `-lib` | Needs | Page |
|---|---|---|---|---|
| [`concurrency.obs`](concurrency.obs) | Run tasks on threads and wait for them. | `concurrent` | nothing | [concurrency](../../../docs/libraries/concurrency.md) |
| [`actor.obs`](actor.obs) | Actors that receive messages. | `gen_collect,concurrent,actor` | nothing | [actor](../../../docs/libraries/actor.md) |

## AI models and agents

| Program | What it does | `-lib` | Needs | Page |
|---|---|---|---|---|
| [`openai.obs`](openai.obs) | Ask an OpenAI model and print the reply as it arrives. | `ai_api,llm_util,regex,json,net,cipher,misc` | API key to send | [ai_api](../../../docs/libraries/ai_api.md) |
| [`gemini.obs`](gemini.obs) | Ask a Gemini model and print the reply as it arrives. | `ai_api,llm_util,regex,json,net,cipher,misc` | API key to send | [ai_api](../../../docs/libraries/ai_api.md) |
| [`anthropic.obs`](anthropic.obs) | Ask a Claude model and print the reply as it arrives. | `ai_api,llm_util,regex,json,net,cipher,misc` | API key to send | [ai_api](../../../docs/libraries/ai_api.md) |
| [`ollama.obs`](ollama.obs) | Ask a model running on your machine and print the reply as it arrives. | `ai_api,llm_util,regex,json,net,cipher,misc` | an Ollama server | [ollama](../../../docs/libraries/ollama.md) |
| [`ai_api.obs`](ai_api.obs) | Ask any chat model the same way: options, chat and streaming. | `ai_api,llm_util,regex,json,net,cipher,misc` | nothing | [ai_api](../../../docs/libraries/ai_api.md) |
| [`llm_util.obs`](llm_util.obs) | Helpers around any model: budgets, retries, checked output. | `@ai_api` | nothing | [llm_util](../../../docs/libraries/llm_util.md) |
| [`agent.obs`](agent.obs) | A model that calls your functions as tools. | `agent,ai_api,llm_util,regex,json,net,cipher,misc` | nothing | [agent](../../../docs/libraries/agent.md) |
| [`mcp.obs`](mcp.obs) | Offer tools over the Model Context Protocol, and call them. | `gen_collect,json,net,net_server,cipher,misc,mcp` | nothing | [mcp](../../../docs/libraries/mcp.md) |
| [`rag.obs`](rag.obs) | Answer questions from your own documents. | `rag,ml_vector,@ai_api` | nothing | [rag](../../../docs/libraries/rag.md) |
| [`probabilistic.obs`](probabilistic.obs) | Sample from a probabilistic program. | `ai,gen_collect` | nothing | [probabilistic](../../../docs/libraries/probabilistic.md) |
| [`nlp.obs`](nlp.obs) | Tokenize and analyze text. | `nlp` | nothing | [nlp](../../../docs/libraries/nlp.md) |
| [`inference.obs`](inference.obs) | Call a model server. | `models,net,json,cipher,gen_collect,inference` | a model server | [inference](../../../docs/libraries/inference.md) |
| [`ai_hub.obs`](ai_hub.obs) | Download a model from Hugging Face. | `gen_collect,cipher,json,net,ai_hub` | network the first time | [ai_hub](../../../docs/libraries/ai_hub.md) |
| [`local_model.obs`](local_model.obs) | Chat with a model on your machine through `API.AI`, whole and streamed. | `@ai_api_local` | a model folder | [local_models](../../../docs/libraries/local_models.md) |
| [`model_store.obs`](model_store.obs) | Pin a model in a lock file and check the model cache. | `@local_models` | network the first time | [local_models](../../../docs/libraries/local_models.md) |
| [`telemetry.obs`](telemetry.obs) | Measure inference calls. | `telemetry,gen_collect,json` | nothing | [telemetry](../../../docs/libraries/telemetry.md) |

## Machine learning, statistics and plots

| Program | What it does | `-lib` | Needs | Page |
|---|---|---|---|---|
| [`ml.obs`](ml.obs) | Fit a line and classify with nearest neighbours. | `ml,csv,gen_collect` | nothing | [ml](../../../docs/libraries/ml.md) |
| [`stats.obs`](stats.obs) | Test, correlate and regress. | `stats,gen_collect` | nothing | [stats](../../../docs/libraries/stats.md) |
| [`plot.obs`](plot.obs) | Draw a chart to an SVG file. | `plot,gen_collect` | nothing | [plot](../../../docs/libraries/plot.md) |

## Vision, graphics and sound

| Program | What it does | `-lib` | Needs | Page |
|---|---|---|---|---|
| [`opencv.obs`](opencv.obs) | Draw, find and save edges and outlines. | `opencv,cipher,json` | nothing | [opencv](../../../docs/libraries/opencv.md) |
| [`onnx.obs`](onnx.obs) | Open and run an ONNX model. | `models,opencv,cipher,json,onnx` | nothing | [onnx](../../../docs/libraries/onnx.md) |
| [`face_recognition.obs`](face_recognition.obs) | Say whether two photos show one person. | `models,opencv,cipher,json,onnx` | two models and two photos | [face_recognition](../../../docs/libraries/face_recognition.md) |
| [`phi3.obs`](phi3.obs) | Ask a small language model on your machine. | `@local_models` | a Phi-3 model | [phi3](../../../docs/libraries/phi3.md) |
| [`sdl.obs`](sdl.obs) | A window, text and mouse input. | `sdl2,sdl_game,json,gen_collect` | a display | [sdl](../../../docs/libraries/sdl.md) |
| [`lame.obs`](lame.obs) | Encode sound to MP3. | `lame` | nothing | [lame](../../../docs/libraries/lame.md) |
