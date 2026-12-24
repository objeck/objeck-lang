# OpenAI demos

Programs that call the OpenAI API: text, tools, images, moderation, batches, fine-tuning and speech. Read [docs/libraries/openai.md](../../../docs/libraries/openai.md) first; it covers keys and shows the basic calls.

**Key.** These programs read the key from a file in the folder you run them in, not from an environment variable. Which file is in the table. Keep key files out of git. Every run calls the API and is billed to your account.

## Run one

```text
obc -src openai_moderation.obs -lib openai,json,net,net_server,cipher,misc
obr openai_moderation.obe check "text to check"
```

All programs below compile with `-lib openai,json,net,net_server,cipher,misc`, plus `csv` or `sdl2` where the last column says so.

| File | What it is for | Arguments | Key from | Also needs |
|---|---|---|---|---|
| [`openai_actions.obs`](openai_actions.obs) | list and manage models and files, ask a question, transcribe audio | an action and its values | `openai_api_key.dat` | |
| [`openai_batch.obs`](openai_batch.obs) | send many requests as one batch and fetch the results | `upload <file.jsonl>`, `create <file-id>`, `get <id>`, ... | `openai_api_key.dat` | |
| [`openai_chat.obs`](openai_chat.obs) | chat over the basketball files with file search and two functions | `create` once, then `chat` | `api_key.txt` | `-lib` add `csv` |
| [`openai_completion.obs`](openai_completion.obs) | one chat completion, pointed at a compatible server (Perplexity) | a key file | that file | |
| [`openai_images.obs`](openai_images.obs) | make or edit an image | `create "<prompt>"` or `edit <image> "<prompt>"` | `openai_api_key.dat` | |
| [`openai_moderation.obs`](openai_moderation.obs) | ask whether text breaks the content rules | `demo` or `check <text>` | `openai_api_key.dat` | |
| [`openai_responses.obs`](openai_responses.obs) | the Responses API with tools and structured output | a key file | that file | `-lib` add `sdl2` |
| [`openai_tune.obs`](openai_tune.obs) | upload training data and follow a fine-tuning job | `upload <file>`, `get-file <id>`, ... | `openai_api_key.dat` | `-lib` add `csv` |
| [`openai_vision.obs`](openai_vision.obs) | ask what is in an image | a key file | that file | the image named in the source |
| [`realtime-binary.obs`](realtime-binary.obs) | record from the microphone and talk to a realtime model | a key file | that file | `-lib` add `sdl2`; a microphone |
| [`mcp_test_server.obs`](mcp_test_server.obs) | a sample MCP server over HTTP; try it with the MCP Inspector | a port | none | no `openai` call |
| [`chat_ui/chatbot.obs`](chat_ui/chatbot.obs) | a chat page in the browser; `.html`, `.css` and `.js` beside it | `<port> "<instructions>"` | `openai_api_key.dat` | `-lib` add `sdl2` |
| [`readme/readme_ai.obs`](readme/readme_ai.obs) | write a release page from a template and a feature list | `readme_config.json` | named in the config | `-lib` add `sdl2` |

`realtime-text.obs` **does not compile**: despite its name it is C++ (raw audio to MP3 with LAME), not Objeck. For that job in Objeck see [docs/libraries/lame.md](../../../docs/libraries/lame.md).

## Other files

| File | What it is for |
|---|---|
| `files/` | the basketball schedules and rosters `openai_chat` uploads |
| `test.jsonl` | sample chat records for the batch and tuning programs |
| `openai_callback.py` | a small Flask server that answers a model's function call |
| `test_read_pcm16.cpp`, `test_write_pcm16.cpp` | C++ checks of raw audio files |
| `build*.cmd`, `build*.sh` | the maintainer's build scripts; they rebuild libraries first |
