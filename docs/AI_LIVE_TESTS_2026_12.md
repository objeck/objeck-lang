# Live AI library tests before v2026.12.1

The new AI library code is tested against local mock servers in the regression suite. These checks
run it against the real providers.

## Results, 2026-12-19

Windows x64, `master` at `ddb0866fe8`. Checks 1 to 16 and 18 passed, and so did `api_openai_test`,
`api_gemini_test` and `api_ollama_test`. Ollama was 0.40.18 with `qwen3:8b`.

Not covered:

- **17, Ollama Cloud:** no key.
- **13, `LiveSession`:** it opens, but no exchange was made over it. The text exchange was made
  with `Realtime->Respond`.
- `agent_ui` in `compare` mode was not run.

## Keys

Set these in your own shell. Do not commit them.

| Provider | Variable |
|---|---|
| OpenAI | `OPENAI_API_KEY` |
| Gemini | `GOOGLE_API_KEY` |
| Anthropic | `ANTHROPIC_API_KEY` |
| Ollama Cloud (optional) | `OLLAMA_API_KEY` |

For a local Ollama server set `OLLAMA_HOST`, for example to the model server on the lab network.

## What already exists

`api_openai_test`, `api_gemini_test` and `api_ollama_test` in `programs/regression` call the real
services, but only for basic requests: none of them streams. Run them first. Then `agent_ui` in
`compare` mode exercises tool calls on OpenAI, Gemini and Claude.

The checks below are in `programs/tests/ai_live`, one program for each provider. Each reads its key
from the variable above and skips without it. `ollama_live` also reads `OLLAMA_MODEL`, and
`OLLAMA_PULL` names a model to pull for check 18.

## Must pass (changed calls that send something different)

| # | Provider | Check | Passes when |
|---|---|---|---|
| 1 | OpenAI | Chat streaming | text arrives in pieces and the stream ends without an error |
| 2 | OpenAI | Responses streaming with one function call | the call is received, answered, and a final reply follows |
| 3 | OpenAI | Conversation across two turns | the second reply uses the first turn |
| 4 | OpenAI | `VectorStore->Create` with a file, then search | the file is in the store and search finds it |
| 5 | Gemini | `StreamContent` | text arrives in pieces; usage is reported |
| 6 | Gemini | Function calling with two parallel calls | both are answered and the final reply uses both |
| 7 | Gemini | `FileManager->Upload`, then ask about the file | the reply shows it read the content |
| 8 | Gemini | `EmbedContent` | a vector comes back |
| 9 | Ollama | Chat and generate streaming | text arrives in pieces and ends cleanly |
| 10 | Ollama | A tool loop | the call id is accepted and a final reply follows |
| 11 | Anthropic | `Stream` with a tool | unchanged since v2026.12.0 except the key rule and error text |

## Should pass (new features, lower risk to existing users)

| # | Provider | Check |
|---|---|---|
| 12 | OpenAI | a background call, polled to completion |
| 13 | OpenAI | `LiveSession` (Realtime): one text exchange |
| 14 | Gemini | Interactions API, streamed |
| 15 | Gemini | image output, speech output, JSON schema |
| 16 | Gemini | File Search store: create, add, query, delete |
| 17 | Ollama | Ollama Cloud over HTTPS with a key |
| 18 | Ollama | pull progress stream |

## Notes

- These calls cost money on paid accounts. Use small prompts and delete what they create
  (files, vector stores, File Search stores).
- Batches and webhooks take too long or need a public address. Leave them out, and say in the
  release notes that they are untested.
- OpenAI's text-to-speech models end on 2027-01-06 with no `/audio/speech` successor
  (noted in the pull request that updated the library). Check before relying on `Speak`.
