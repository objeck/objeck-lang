# Ollama demos

Programs that use models running on your own machine through [Ollama](https://ollama.com). Read [docs/libraries/ollama.md](../../../docs/libraries/ollama.md) first. Asking a model is `OllamaModel` of `API.AI`; `API.Ollama` manages the server's models and Ollama Cloud. [`instructions.txt`](instructions.txt) covers installing Ollama, pulling models and using a remote server.

## Run one

Start Ollama, pull the model the program names, then from this folder:

```text
obc -src test_2.obs -lib ollama,ai_api,llm_util,regex,json,net,cipher,misc
obr test_2.obe
```

All six compile with that line. They name their models in the source; edit the name to use one you have.

| File | What it is for | Model | Arguments |
|---|---|---|---|
| [`test_0.obs`](test_0.obs) | generate a reply to your prompt | a custom fine-tuned model, so change the name | `"<prompt>"` |
| [`test_1.obs`](test_1.obs) | ask about an image (`../gemini/thirteen.png`) | `llava` | none |
| [`test_2.obs`](test_2.obs) | a chat of four turns that keeps its history | `llama3` | none |
| [`test_3.obs`](test_3.obs) | manage models: `list`, `show`, `pull`, `create`, `copy`, `delete`, `embed` | `llama3`, `nomic-embed-text` | the operation and, for some, a model name |
| [`test_4.obs`](test_4.obs) | a streamed chat in which the model may call a tool | `qwen3` | none |
| [`test_5.obs`](test_5.obs) | Ollama Cloud: web search and account balance | none (cloud) | none; set `OLLAMA_API_KEY` |
