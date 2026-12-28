# Library pages

A library is ready-made code you can use in your program. New to Objeck? [Start here](../GETTING_STARTED.md).

One page per standard library: what it is, the `-lib` line to compile with, a short program and, where it can run without a key, a model, a driver or a display, what it printed. The programs are in [`programs/examples/libraries/`](../../programs/examples/libraries/README.md).

To build one:

```text
cd programs/examples/libraries
obc -src csv.obs -lib csv
obr csv.obe
```

Some libraries are documented by a guide rather than a page here; the table links to it.

## AI and language models

| Library | What you get | `-lib` |
|---|---|---|
| [OpenAI](openai.md) | OpenAI's own services: speech, images, files, batches, moderation (needs a paid API key; to ask a model, see AI API) | `openai,ai_api,llm_util,regex,net,net_server,json,cipher,misc` |
| [Gemini](gemini.md) | Google's own services: files, context caches, batches and File Search stores (needs an API key) | `gemini,ai_api,llm_util,regex,net,net_server,json,cipher,misc` |
| [Ollama](ollama.md) | Run a chat model on your own computer, with no account or key | `ollama,ai_api,llm_util,regex,json,net,cipher,misc` |
| [AI models](ai_api.md) | Ask Claude, OpenAI, Gemini, Ollama or a stand-in model the same way, and record and replay the calls | `ai_api,llm_util,regex,json,net,cipher,misc` |
| [Agent](agent.md) | Let a model call your functions to get a job done, with limits and your approval | `agent,ai_api,llm_util,regex,json,net,cipher,misc` |
| [MCP](mcp.md) | Offer your functions to AI assistants such as Claude (Model Context Protocol) | `gen_collect,json,net,net_server,cipher,misc,mcp` |
| [LLM utilities](llm_util.md) | Fill in prompts and check that a model's answer has the shape you asked for | `@ai_api` |
| [RAG kit](rag.md) | Answer questions from your own documents and say where each answer came from | `rag,ml_vector,@ai_api` |
| [Actor](actor.md) | Workers that send each other messages and are restarted if they fail | `gen_collect,concurrent,actor` |
| [Telemetry](telemetry.md) | Time your code and see how slow the slowest calls are | `telemetry,gen_collect,json` |
| [Model downloads](ai_hub.md) | Download a trained model from Hugging Face by name | `gen_collect,cipher,json,net,ai_hub` |
| [Local models](local_models.md) | Chat with a text model, embed and classify text on your own computer, run a model's own tokenizer and chat template, and pin the model files a project uses | `@local_models` |
| [Model servers](inference.md) | Use a model that is running on another computer | `models,net,json,cipher,gen_collect,inference` |
| [LLM evaluation](../../tools/llm_eval/README.md) | Test how well a language model writes Objeck | &mdash; |

## Machine learning, language and vision

| Library | What you get | `-lib` |
|---|---|---|
| [Machine learning](ml.md) | Learn from a table of examples and predict new ones | `ml,csv,gen_collect` |
| [Probabilistic programs](probabilistic.md) | Describe how something happens and ask what most likely caused what you saw | `ai,gen_collect` |
| [Game search](../guides/ai.md) | Let the computer choose moves in a game | `ai` |
| [Statistics](stats.md) | Averages, spread, and whether a difference is real | `stats,gen_collect` |
| [Plotting](plot.md) | Draw line, bar and scatter charts and save them as pictures | `plot,gen_collect` |
| [NLP](nlp.md) | Split text into words, score it as positive or negative, search it | `nlp` |
| [OpenCV](opencv.md) | Read, change and save pictures and video | `opencv,cipher,json` |
| [ONNX Runtime](onnx.md) | Run a trained model, for example to find objects in a photo | `models,opencv,cipher,json,onnx` |
| [Face recognition](face_recognition.md) | Find faces in photos and tell whether two show the same person | `models,opencv,cipher,json,onnx` |
| [Phi-3 and Phi-3 Vision](phi3.md) | Run a small chat model on your own computer | `@local_models` (text), `models,opencv,cipher,json,onnx` (Vision) |

## Web and networking

| Library | What you get | `-lib` |
|---|---|---|
| [HTTP/1.1 client and server](../guides/http.md) | Fetch web pages and write a web server | `net,net_server,json,cipher` |
| [Web.Server](web_server.md) | A web server where you write one method that answers each request | `web_server,net,net_server,json,cipher` |
| [JSON-RPC](json_rpc.md) | Let one program call functions in another over a network | `json_rpc,json,net,cipher` |
| [HTTP/2](http2.md) | Fetch from web sites with the newer HTTP/2 protocol | `net_h2,net,cipher,json` |
| [HTTP/3 (QUIC)](http3.md) | Fetch from web sites with the newest HTTP protocol | `net_quic,net,cipher` |
| [OAuth](oauth.md) | Let users sign in to a web service from your program | `net_server,net,json,cipher` |
| [RSS](rss.md) | Read news and blog feeds | `rss,xml,net,cipher` |

## Data

| Library | What you get | `-lib` |
|---|---|---|
| [JSON](json.md) | Read and write JSON, a common text format for data | `json` |
| [JSON streaming](json_stream.md) | Read a JSON file too big to load all at once | `json_stream` |
| [XML](xml.md) | Read and write XML, another text format for data | `xml` |
| [CSV](csv.md) | Read and write spreadsheet-style text files | `csv` |
| [Query](../guides/query.md) | Ask SQL questions of data in memory and in files | `query,misc,net,json,regex,xml,csv,cipher` |
| [SQL and ODBC](odbc.md) | Store and look up data in a database | `odbc` |
| [Collections](../guides/collections.md) | Lists, maps, sets and queues | nothing |

## Graphics and games

| Library | What you get | `-lib` |
|---|---|---|
| [3D graphics (OpenGL)](../opengl.md) | Draw 3D scenes with lights and shadows | `sdl2,sdl_gl` |
| [2D games (SDL)](sdl.md) | Open a window and make 2D games with sound | `sdl2,sdl_game,json,gen_collect` |
| [MP3 audio](lame.md) | Save sound as an MP3 file | `lame` |

## Utilities

| Library | What you get | `-lib` |
|---|---|---|
| [Regular expressions](regex.md) | Search text for patterns and replace them | `regex` |
| [Encryption and hashing](cipher.md) | Scramble data so only someone with the passphrase can read it | `cipher` |
| [Exact arithmetic](math.md) | Huge whole numbers, exact fractions and complex numbers | `math` |
| [Concurrency](concurrency.md) | Do several things at the same time and wait for them | `concurrent` |

## Everything else

The [library source folder](../../core/compiler/lib_src/README.md) lists every source file, including the smaller libraries with no page of their own, and the [API reference](https://www.objeck.org/api/latest/) documents every class.
