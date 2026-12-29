# OpenAI demos

Programs that call the OpenAI API: text, tools, images, moderation, batches, fine-tuning and speech. The models are in `API.AI` ([docs/libraries/ai_api.md](../../../docs/libraries/ai_api.md)); what only OpenAI has, such as files, images, speech and batches, is in the openai library ([docs/libraries/openai.md](../../../docs/libraries/openai.md)), which also covers keys.

**Key.** Where the table says `OPENAI_API_KEY`, set that variable or put the key on the first line of `openai_api_key.dat` in the folder you run from. The others read the key from a file only. Keep key files out of git. Every run calls the API and is billed to your account.

## Run one

```text
obc -src openai_moderation.obs -lib openai,ai_api,llm_util,regex,json,net,net_server,cipher,misc
obr openai_moderation.obe check "text to check"
```

All programs below compile with `-lib openai,ai_api,llm_util,regex,json,net,net_server,cipher,misc`, plus `csv` or `sdl2` where the last column says so.

| File | What it is for | Arguments | Key from | Also needs |
|---|---|---|---|---|
| [`openai_actions.obs`](openai_actions.obs) | upload, list and delete files, ask a question, transcribe audio, speak text | an action and its values | `OPENAI_API_KEY` | |
| [`openai_batch.obs`](openai_batch.obs) | send many requests as one batch and fetch the results | `upload <file.jsonl>`, `create <file-id>`, `get <id>`, ... | `OPENAI_API_KEY` | |
| [`openai_chat.obs`](openai_chat.obs) | chat over the basketball files with file search and two functions | `create` once, then `chat` | `api_key.txt` | `-lib` add `csv` |
| [`openai_completion.obs`](openai_completion.obs) | one chat completion, from OpenAI or a compatible server (Perplexity) | a key file | that file | |
| [`openai_images.obs`](openai_images.obs) | make or edit an image | `create "<prompt>"` or `edit <image> "<prompt>"` | `OPENAI_API_KEY` | |
| [`openai_moderation.obs`](openai_moderation.obs) | ask whether text breaks the content rules | `demo` or `check <text>` | `OPENAI_API_KEY` | |
| [`openai_responses.obs`](openai_responses.obs) | the Responses API with tools and structured output | a key file | that file | |
| [`openai_tune.obs`](openai_tune.obs) | upload training data and follow a fine-tuning job | `upload <file>`, `get-file <id>`, ... | `OPENAI_API_KEY` | |
| [`openai_vision.obs`](openai_vision.obs) | ask what is in an image | a key file | that file | the image named in the source |
| [`realtime-binary.obs`](realtime-binary.obs) | record from the microphone and talk to a realtime model | a key file | that file | `-lib` add `sdl2`; a microphone |
| [`mcp_test_server.obs`](mcp_test_server.obs) | a sample MCP server over HTTP; try it with the MCP Inspector | a port | none | no `openai` call |
| [`chat_ui/chatbot.obs`](chat_ui/chatbot.obs) | a chat page in the browser; `.html`, `.css` and `.js` beside it | `<port> "<instructions>"` | `OPENAI_API_KEY` | |
| [`readme/readme_ai.obs`](readme/readme_ai.obs) | write a release page from a template and a feature list | `readme_config.json` | named in the config | |

## Other files

| File | What it is for |
|---|---|
| `files/` | the basketball schedules and rosters `openai_chat` uploads |
| `test.jsonl` | sample chat records for the batch and tuning programs |
| `openai_callback.py` | a small Flask server that answers a model's function call |
