# Framework demos

Longer programs that put one library to work against a real service, model, window or database. They are working notes more than lessons: several need accounts, model files or hardware. To learn a library, start with its page in [`docs/libraries/`](../../docs/libraries/) and the short program in [`examples/libraries/`](../examples/libraries/), then come here for more calls.

Compile a demo directly with `obc`, using the `-lib` line in its folder's README.

| Folder | What is in it | Needs | Library page |
|---|---|---|---|
| [`openai/`](openai/) | chat, tools, images, batch, fine-tuning, realtime audio | an OpenAI API key | [openai](../../docs/libraries/openai.md) |
| [`gemini/`](gemini/) | models, tools, files, audio, caching, embeddings | a Gemini API key | [gemini](../../docs/libraries/gemini.md) |
| [`ollama/`](ollama/) | local models: generate, chat, tools, model management | an Ollama server | [ollama](../../docs/libraries/ollama.md) |
| [`opencv_onnx/`](opencv_onnx/) | image classification, detection, pose, faces, Phi-3 | model files | [onnx](../../docs/libraries/onnx.md), [opencv](../../docs/libraries/opencv.md) |
| [`web/`](web/) | a weather forecast turned into a page | network | [web_server](../../docs/libraries/web_server.md) |
| [`json/`](json/) | the streaming JSON parser | nothing | [json_stream](../../docs/libraries/json_stream.md) |
| [`json_rpc/`](json_rpc/) | a JSON-RPC server and client in one program | nothing | [json_rpc](../../docs/libraries/json_rpc.md) |
| [`odbc/`](odbc/) | SQL against a database | an ODBC data source | [odbc](../../docs/libraries/odbc.md) |
| [`sdl/`](sdl/) | flashcard programs with a window, pictures and sound | a display | [sdl](../../docs/libraries/sdl.md) |
| [`native/`](native/) | `lib_foo.cpp`, a native C++ library, and `foo.obs`, which calls it | a C++ compiler | |

`json_rpc` runs as two processes from one build:

```text
obc -src json_rpc.obs -lib json_rpc,json,net,cipher
obr json_rpc.obe server
obr json_rpc.obe client
```
