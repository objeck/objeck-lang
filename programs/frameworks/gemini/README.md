# Gemini demos

Programs that call the Google Gemini API. Read [docs/libraries/gemini.md](../../../docs/libraries/gemini.md) first; it covers keys and shows the basic calls.

**Key.** Set `GOOGLE_API_KEY` or `GEMINI_API_KEY`, or put the key on the first line of `gemini_api_key.dat` in the folder you run from. Keep that file out of git.

## Run one

```text
obc -src gemini_actions.obs -lib gemini,json,net,net_server,cipher,misc
obr gemini_actions.obe list_models
```

All of them compile with that `-lib` line except `gemini_corpus_actions.obs`.

| File | What it is for | Arguments |
|---|---|---|
| [`gemini_actions.obs`](gemini_actions.obs) | list models, ask, stream, chat and call functions | `list_models`, `get_model <model>`, `query_model "<question>"`, `stream_model`, `rag_model`, `chat` |
| [`gemini_audio.obs`](gemini_audio.obs) | transcribe or answer audio, and speak text to `gemini_response.wav` | `<audio.wav or audio.mp3>` |
| [`gemini_cache.obs`](gemini_cache.obs) | store a large context once and query it repeatedly | `list`, `create [name]`, ... |
| [`gemini_embed.obs`](gemini_embed.obs) | turn texts into vectors and compare them | your texts, or none for the built-in pair |
| [`gemini_files.obs`](gemini_files.obs) | upload and list files | `list`, `upload <file> <mime-type>`, ... |
| [`gemini_grounding.obs`](gemini_grounding.obs) | answers grounded in Google Search | a question, or none for built-in ones |
| [`gemini_image.obs`](gemini_image.obs) | a reply shaped by a JSON schema (despite the name, no image) | any one argument |
| [`gemini_query.obs`](gemini_query.obs) | ask one question and read a JSON reply | `"<question>"` |

`gemini_corpus_actions.obs` **no longer compiles** with this release (it calls a method the library does not have).

`thirteen.png` is a sample picture used by some OpenAI and Ollama demos, `sample_callback.json` is a sample function-call record, and `build.cmd` / `build.sh` are the maintainer's scripts, which rebuild libraries first.
