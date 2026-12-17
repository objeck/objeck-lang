# AI library gaps: OpenAI, Gemini, Ollama (2026-12-14)

Compared `core/compiler/lib_src/{openai,gemini,ollama}.obs` with each provider's documentation. No provider API was
called. Line numbers are for master at `3eb2ea337e`.

- **checked**: read in the code here, and for dates re-read on the provider's page.
- **reported**: from a single research pass through a summarizing fetcher. Confirm field names before coding.

## Fix first (broken or dead today)

| Library | Problem | Status |
|---|---|---|
| OpenAI | ~365: every MCP server gets `allowed_tools: ["get_coding_scores"]` | checked |
| OpenAI | ~4510: `VectorStore->Create` serializes the body before adding `file_ids`, so files are never sent | checked |
| OpenAI | `Assistant`, `Thread`, `Message`, `Run` (5087-6399): Assistants API shut down 2026-08-26 | checked |
| OpenAI | `Tuner` (2499-2896): from 2026-12-15 no new jobs, and past jobs, events and checkpoints cannot be looked up. Tuned models keep serving until their base model retires | checked |
| Gemini | 846: both `EmbedContent` overloads use `embedding-001`, shut down 2025-10-30. Replacement: `gemini-embedding-2` | checked |
| Gemini | 552 and 2978: function declarations put `type`/`properties`/`required` at the top level; the docs nest them under `parameters`. Rejection by the API is untested | checked (shape) |
| Gemini | 698-724: function results carry no call id, and only the first of parallel calls is answered | reported (code shape checked) |
| Gemini | Model constants: 1.5 and 2.0 are shut down; 2.5 Pro and Flash have auto-routed to 3.8 Flash and 3.5 Flash-Lite since 2026-12-01 | checked |
| Ollama | No `https://` hosts and no `Authorization` header, so Ollama Cloud and proxied servers cannot be used | checked |

## Also scheduled or deprecated

- **OpenAI** (reported): `Realtime` (3088-3481) still speaks the beta protocol; `o3` ended 2026-12-11, `o3-mini` and `o4-mini`
  ended 2026-10-23; `gpt-4o*` and `gpt-4.1*` end 2027-01-14; `tts-1*` end 2027-01-06; `whisper-1` ends 2027-02-26;
  `/images/variations` and DALL-E sizes are gone; `CompleteWithTools` sends no `reasoning_effort`, which newer models need.
- **Gemini** (reported): tuning (2560-3553) unsupported since May 2025; Corpus/Document/Chunk (3554 on) absent from the
  API reference; `temperature`/`topP`/`topK` ignored on 3.6 Flash and newer; unrestricted standard keys are rejected.
- **Ollama** (reported): `Create(name, modelfile)` (2400) uses a removed schema; `license` became `licenses`;
  `/api/embeddings` is superseded.
- Samples under `programs/frameworks/{openai,gemini}/` use dead models and, for OpenAI, Assistants.

## Missing features, ranked

### Shared by all three
1. **Streaming.** None of the libraries streams (Ollama forces `stream:false`).
2. **Reasoning / thinking controls** and returning thinking in tool loops.
3. **Response metadata:** token usage, status, finish details, citations.

### OpenAI (docs: developers.openai.com/api/docs)
1. Function calling on the Responses API (`call_id`, `function_call_output`, `tool_choice`).
2. Streaming. 3. Conversation state (`previous_response_id`, `store`, `/conversations`).
4. Reasoning levels (`none`, `minimal`, `xhigh`, `max`, summaries). 5. Usage, status, annotations.
6. Tool options (web search filters, MCP headers and approvals, `code_interpreter` container, custom/shell/computer tools).
7. `/models` list (returns `shutdown_date`). 8. Image output options. 9. Audio keywords, languages, TTS instructions.
10. Vector store search, chunking, expiry. 11. `Retry-After` / 429 handling. 12. Decisions API (`/decisions`).
13. Background and WebSocket modes. 14. GPT-Live and Agents APIs (large).

### Gemini (docs: ai.google.dev/gemini-api/docs)
1. Current model constants (Gemini 4, 3.8 Flash, embedding-2). 2. Streaming (`streamGenerateContent`).
3. `fileData`: uploaded files cannot be referenced in a prompt. 4. `thinkingConfig`. 5. `usageMetadata` and ids.
6. Using a cache (`cachedContent`) and TTL update. 7. Interactions API (recommended for new work).
8. Grounding citations. 9. Tools: URL context, Maps, code execution, computer use, MCP, `toolConfig`.
10. File Search stores. 11. `outputDimensionality`. 12. `responseJsonSchema`. 13. Image and speech output.
14. Batch API and service tiers. 15. Penalties, logprobs, media resolution. 16. Live API (large). 17. Webhooks.

### Ollama (docs: docs.ollama.com)
1. Cloud and HTTPS. 2. Streaming (NDJSON). 3. Send `thinking` and call ids back in tool loops.
4. Web search and fetch. 5. Thinking levels from `/api/show`. 6. Image/audio embeddings. 7. Logprobs.
8. Decision models (`/v1/systemone`). 9. Speech and transcription. 10. Extra response fields.
11. Model management (create parameters, blobs, push). 12. Cloud usage and balance.

**Meta's Llama API:** no separate support needed. Its current Model API is OpenAI-compatible and lists no Llama models;
run Llama through Ollama or a hosting provider.
