# Objeck AI & ML Developer Guide

All AI and ML capabilities are **standard library** — no third-party packages, no pip install, no package.json. Import the relevant bundle and go.

## Table of Contents
- [Authentication](#authentication)
- [OpenAI](#openai)
  - [Chat & Text](#chat--text)
  - [Vision](#vision)
  - [Realtime (Audio)](#realtime-audio)
  - [Image Generation](#image-generation)
  - [Embeddings](#embeddings)
  - [Moderation](#moderation)
  - [Batch Processing](#batch-processing)
- [Streamed replies: what reaches the result](#streamed-replies-what-reaches-the-result)
- [Anthropic (Claude)](#anthropic-claude)
  - [Chat and system prompts](#chat-and-system-prompts)
  - [Tool use](#tool-use)
  - [Structured JSON output](#structured-json-output)
  - [Streaming](#streaming)
- [Gemini](#gemini)
  - [Asking](#asking)
  - [Streaming](#streaming-1)
  - [JSON of a given shape](#json-of-a-given-shape)
  - [Search grounding](#search-grounding)
  - [Embeddings](#embeddings-1)
  - [Files and context caching](#files-and-context-caching)
- [Ollama (Local Models)](#ollama-local-models)
- [ONNX Local Inference](#onnx-local-inference)
  - [Pictures: classification, detection and faces](#pictures-classification-detection-and-faces)
  - [Face Recognition](#face-recognition)
  - [Phi-3 / Phi-3 Vision](#phi-3--phi-3-vision)
  - [Any Model (generic run)](#any-model-generic-run)
  - [GPU inference: IO binding, half precision, shared sessions](#gpu-inference-io-binding-half-precision-shared-sessions)
    - [TensorRT and the engine cache](#tensorrt-and-the-engine-cache)
- [Remote Inference Servers](#remote-inference-servers)
  - [One interface over both](#one-interface-over-both)
- [Requests and replies (API.AI)](#requests-and-replies-apiai)
- [Speech](#speech)
- [Agents (API.Agent)](#agents-apiagent)
- [Model Context Protocol (API.MCP)](#model-context-protocol-apimcp)
- [Retrieval-augmented generation (System.ML.Rag)](#retrieval-augmented-generation-systemmlrag)
- [Actors and supervision (System.Actor)](#actors-and-supervision-systemactor)
- [Probabilistic programs (System.AI)](#probabilistic-programs-systemai)
- [Inference telemetry (System.Telemetry)](#inference-telemetry-systemtelemetry)
- [LLM utilities (API.LlmUtil)](#llm-utilities-apillmutil)
- [LLM evaluation (System.LLM.Eval)](#llm-evaluation-systemllmeval)
- [Computer Vision (OpenCV)](#computer-vision-opencv)
- [Natural Language Processing](#natural-language-processing)
  - [BERT tokens and sentence embeddings](#bert-tokens-and-sentence-embeddings)
  - [Text classification with a fine-tuned model](#text-classification-with-a-fine-tuned-model)
  - [Models from the Hugging Face Hub](#models-from-the-hugging-face-hub)
  - [Pinned models and the cache (API.LocalModels)](#pinned-models-and-the-cache-apilocalmodels)
  - [Topic modeling and BSON (System.NLP.Topics)](#topic-modeling-and-bson-systemnlptopics)
- [Machine Learning (System.ML)](#machine-learning-systemml)
  - [Regression](#regression)
  - [Classification](#classification)
  - [Clustering & Decomposition](#clustering--decomposition)
  - [Neural Network](#neural-network)
  - [Model Persistence](#model-persistence)
  - [Local vector search (System.ML.VectorSearch)](#local-vector-search-systemmlvectorsearch)
  - [Replicates and reports (System.ML.Report)](#replicates-and-reports-systemmlreport)
  - [Face verification: FAR, FRR, EER and CLIP embeddings (System.ML.Verification, System.ML.Clip)](#face-verification-far-frr-eer-and-clip-embeddings-systemmlverification-systemmlclip)
  - [Convolutional networks (System.ML.Cnn)](#convolutional-networks-systemmlcnn)
  - [Gradient boosting (System.ML.Boost)](#gradient-boosting-systemmlboost)
  - [Time series forecasting (System.ML.TimeSeries)](#time-series-forecasting-systemmltimeseries)
  - [Statistics (System.Stats)](#statistics-systemstats)
  - [Plotting (System.Plot)](#plotting-systemplot)
    - [In a window, or as a PNG (System.Plot.SDL)](#in-a-window-or-as-a-png-systemplotsdl)
- [Classic AI (System.AI)](#classic-ai-systemai)
  - [Graph Search](#graph-search)
  - [Game Playing](#game-playing)
  - [Optimization](#optimization)
  - [Reinforcement Learning](#reinforcement-learning)
- [Library Aliases](#library-aliases)
- [Quick Reference](#quick-reference)

---

## Authentication

### OpenAI
Set the `OPENAI_API_KEY` environment variable, or create `openai_api_key.dat` in your working directory: `OpenAIModel`, `OpenAIChatModel`, `OpenAIEmbedder` and the `openai` library read them, for OpenAI's own address only. Pass a key in code to override them, or set one on an `AiEndpoint` for another address.

### Anthropic
Set the `ANTHROPIC_API_KEY` environment variable, or create `anthropic_api_key.dat` in your working directory: `AnthropicModel->New(model, Nil)` reads them, for Anthropic's own address only. Pass a key as the second argument to override them, or set one on an `AiEndpoint` for another address.

### Gemini
`GeminiModel`, `GeminiInteractionModel`, `GeminiEmbedder` and the `gemini` library take a key in code, else read
`GOOGLE_API_KEY`, `GEMINI_API_KEY` or `gemini_api_key.dat` in the working directory, and send such a key to
`https://generativelanguage.googleapis.com` only.

### Ollama
No authentication needed. Ollama runs locally at `http://localhost:11434` by default. Start it with `ollama serve`.

---

## OpenAI

A model is asked through `API.AI` (library `ai_api`, compile with `-lib @ai_api`): `OpenAIModel` speaks the Responses API and `OpenAIChatModel` Chat Completions, which compatible servers speak too. What OpenAI does beside running a model is in the `openai` library (compile with `-lib openai,@ai_api,net_server`), where every call takes the endpoint first (`Nil` for OpenAI's own). See the [library page](libraries/openai.md), [what each model sends](libraries/ai_api.md#openai) and [how to move from the old calls](libraries/ai_api.md#moving-from-the-openai-librarys-model-calls).

### Chat & Text

```ruby
use API.AI;

# one question
reply := OpenAIModel->New("gpt-6-luna")->Generate("Explain JIT compilation in one sentence.");
reply->GetText()->PrintLine();

# a conversation that keeps its turns
chat := AiChat->New(OpenAIModel->New("gpt-6.2-sol"));
chat->SetSystem("You are a helpful assistant.");
chat->Send("What is Objeck?")->GetText()->PrintLine();
chat->Send("What platforms does it support?")->GetText()->PrintLine();

# how hard the model thinks, and how much it says
request := AiRequest->New("Prove there are infinitely many primes.");
request->GetOptions()->SetEffort("high")->SetVerbosity("high")->SetMaxTokens(2000);
OpenAIModel->New("gpt-6.2-sol")->Generate(request)->GetText()->PrintLine();
```

A call always returns a reply: `IsOk()` says whether it worked and `GetError()` why not. `SetMaxTokens` bounds the generated tokens, reasoning included. `BuildBody(request)` returns the request without a network call. Functions, custom tools, hosted tools (web search, file search, code execution, computer use, MCP), streaming and stored responses are on the [library page](libraries/ai_api.md#openai); for a model that runs your functions on its own, see [Agents](#agents-apiagent).

---

### Vision

```ruby
use API.AI, Collection, System.IO.Filesystem;

parts := Vector->New()<AiPart>;
parts->AddBack(AiPart->Text("What is in this image?"));
parts->AddBack(AiPart->Image("image/jpeg", FileReader->ReadBinaryFile("photo.jpg")));

conversation := AiConversation->New();
conversation->AddUserParts(parts);
OpenAIModel->New("gpt-6-luna")->Generate(AiRequest->New(conversation))->GetText()->PrintLine();
```

---

### Realtime (Audio)

Sends audio or text and receives both a transcript and PCM audio over a WebSocket. The reply's text is the transcript and its media the audio (24 kHz, 16-bit, mono PCM).

```ruby
use API.AI, API.OpenAI, System.IO.Filesystem;

reply := Realtime->Respond(Nil, "What time is it in Tokyo?", API.OpenAI.Models->GPT_REALTIME_2_1_MINI());
if(reply->IsOk()) {
  reply->GetText()->PrintLine();
  media := reply->GetMedia();
  if(media->Size() > 0) {
    FileWriter->WriteFile("answer.pcm", media->Get(0)->GetData());
  };
};
```

Audio goes in the same way: `Realtime->Respond(Nil, FileReader->ReadBinaryFile("question.pcm16"), model)`. `LiveSession` keeps the socket open for a session.

---

### Image Generation

```ruby
use API.AI, API.OpenAI, System.IO.Filesystem;

made := Image->Generate(Nil, "A paper boat on a circuit board", ImageOptions->New()->SetSize("1024x1024"));
if(made->IsOk()) {
  pictures := made->Get()->GetBase64Images();
  FileWriter->WriteFile("boat.png", Cipher.Decrypt->Base64(pictures[0]));
};

# edit a picture
room := FileReader->ReadBinaryFile("room.png");
edited := Image->Edit(Nil, "room.png", room, "Add a bookshelf to the left wall");
```

---

### Embeddings

```ruby
use API.AI;

embedder := OpenAIEmbedder->New("text-embedding-3-small", Nil);
result := embedder->Embed(["Objeck is a JIT-compiled language"]);
if(result->IsOk()) {
  values := result->GetVector(0);
  "Dimensions: {$values->Size()}"->PrintLine();   # 1536
};
```

`SetDimensions(256)` asks for shorter vectors.

---

### Moderation

```ruby
use API.AI, API.OpenAI;

result := Moderation->Check(Nil, "I want to hurt someone.", API.OpenAI.Models->OMNI_MODERATION_LATEST());
if(result->IsOk()) {
  verdict := result->Get();
  if(verdict->IsFlagged()) {
    score := verdict->GetScore("violence");
    "violence score: {$score}"->PrintLine();
  };
};
```

Categories: `harassment`, `harassment/threatening`, `hate`, `hate/threatening`, `self-harm`, `self-harm/instructions`, `self-harm/intent`, `sexual`, `sexual/minors`, `violence`, `violence/graphic`

---

### Batch Processing

Process up to 50,000 requests asynchronously at 50% of standard API cost. Responses are available within 24 hours.

```ruby
use API.AI, API.OpenAI;

# 1. upload a .jsonl file of requests (or reuse the one already uploaded)
file := API.OpenAI.File->LoadOrCreate(Nil, "requests.jsonl", "batch");
if(file->IsOk()) {
  # 2. create the job
  job := Batch->Create(Nil, file->Get()->GetId(), "/v1/chat/completions");
  if(job->IsOk()) {
    "{$(job->Get()->GetId())}: {$(job->Get()->GetStatus())}"->PrintLine();   # "validating"

    # 3. ask again later
    later := Batch->Get(Nil, job->Get()->GetId());
    if(later->IsOk() & later->Get()->IsComplete()) {
      "Output file: {$(later->Get()->GetOutputFileId())}"->PrintLine();
    };
  };
};
```

**Request format** (`requests.jsonl`, one JSON object per line):
```json
{"custom_id":"r1","method":"POST","url":"/v1/chat/completions","body":{"model":"gpt-6-luna","messages":[{"role":"user","content":"Hello"}]}}
```

---

## Streamed replies: what reaches the result

Every reader of a streamed reply (OpenAI Responses and chat, Anthropic, Gemini content and interactions, Ollama generate and chat) holds to one rule: a datum that arrives in the stream either reaches the result you read, or is proven equal to something that did, or the whole stream fails (the reply is a failure whose `GetError()` says why). Nothing is dropped without a word. The same holds for the readers of whole (not streamed) replies.

What the rule means in practice:

- A value said twice (an id, a model, a creation time, a stop reason, a usage, a citation) must say the same both times. A value that is announced at the start of a response or an interaction and left out of its end is kept: the end carries what was announced. A contradiction fails the stream.
- **What a response is announced with is the response's.** Every member that `response.created`, `response.in_progress` or `response.queued` gives besides the progress of the response (its `id`, `object`, `status`, `output`, `error`, `incomplete_details` and `completed_at`) is held: the model, the creation time, `previous_response_id`, `conversation`, `usage`, `metadata` and the rest. The end carries a member it leaves out or sets to `null`; a member it says another way fails the stream, and so do two announcements that disagree. Three cases differ and are allowed: a model asked for by an alias and named at the end by its dated version (`gpt-x` and `gpt-x-2026-01-02`; only a `-YYYY-MM-DD` suffix counts, and the dated name is the one kept); a `service_tier`, which a request may ask for as `auto` and the end gives as served (a text for a text; a tier that changes its type fails); and a member an announcement gives empty (`null`, `""`, `[]`, `{}`, or a usage that is `null` or has fewer counts) that the end fills: the end's value is the reply's, and two non-empty values that differ fail. The output an announcement lists (a `response.in_progress` that carries items) is held too: an end that lists fewer items than were announced fails. A Gemini interaction is held the same way to what `interaction.created` gave (its `model`, `created`, `role`, `previous_interaction_id`); there is no alias rule there.
- **A response that ends early keeps what it streamed, or fails.** `response.completed` and `response.incomplete` are held to the same rule: an item, a text or a tool call that was streamed and is missing from the response that ends the stream fails it (an `incomplete` response must list what it holds), and `response.failed` fails.
- **A count is a count, in every usage of every provider.** A member of a usage whose name says token, count, request or duration (`prompt_tokens`, `cache_read_input_tokens`, `rejected_prediction_tokens`, `web_search_requests`, a detail object, at any depth) must be a whole number from 0 up: `3.5`, `-1`, `1e30` and `"7"` fail the reply and are not cut to a whole number (a Gemini count may be a string of digits, as protobuf JSON writes a 64-bit count). A number in a member with another name (a price) is not held to anything. A Boolean is not a count (`true` in `total_tokens` fails), a count written as text must be digits, and a count (a number or digits) must fit a 64-bit integer: `"9223372036854775808"` fails. Two usages of one OpenAI chat stream are put together (the members of each; a count they both give is the same); Anthropic, Gemini and Ollama counts may stay or grow from one chunk to the next, and a count that goes down fails. A Gemini `usageMetadata` is on every chunk of a stream and cumulative, so an equal count is legal; its lists of counts by modality (`promptTokensDetails` and the rest) are joined by `modality`, a modality a later chunk adds is added, and each modality's count follows the same rule. The durations of an Ollama line (`total_duration` and the rest) are measurements, not running totals: the last line's value is the reply's, and one that is smaller than an earlier line's is not an error (its counts are still held to the rule).
- **The speaker is the assistant.** A chat delta (OpenAI) or a message (Ollama) that gives a `role` other than `assistant` fails the stream; an empty role states none, as a missing one does. A Gemini candidate's `role` is kept in its content (`reply->GetRaw()`).
- **The members of a Gemini candidate that come in pieces are put together, not overwritten.** A `finishMessage` that is said again says the same; an `avgLogprobs` is the mean over the tokens so far, so the last one stands; `tokenCount` may grow; `safetyRatings` are joined by `category` (the more severe `probability` of two ratings of one category wins, `blocked` wins a tie, what only one says is added, and any other difference, or a word for the degree that is not NEGLIGIBLE, LOW, MEDIUM or HIGH, fails); `citationMetadata`, `groundingMetadata`, `urlContextMetadata` and `logprobsResult` are joined as before. `Candidate->GetJson()` holds the candidate with every one of these, and `UsageMetadata->GetJson()` the whole usage with its counts by modality. The OpenAI chat reply keeps what it carried too: `GetFingerprint()`, `GetLogprobs()` (the entries of every chunk), `reasoning_content` as thinking (as some services send it), and `GetRaw()` with the service tier and every detail count of the usage; an Anthropic reply's `GetRaw()` holds the whole usage (service tier, cache breakdown, server tool use), and `stop_sequence` of `message_start` is kept and must agree with the end's.
- **After the end mark nothing new may come.** A chunk or event that follows the end of a reply (`[DONE]`, the finish reason, `message_stop`) may repeat, exactly, what the reply holds; an id, a model, a creation time, a candidate member (`citationMetadata` and the rest) or a count that the reply does not have, or says another way, is refused and not dropped. (A Gemini usage that grows while the stream is open is the reply's; once the end mark has come it must say what the reply holds.)
- **An object that has a member twice is refused, wherever it is.** The JSON parser keeps the last of two members of one name, so `{"error":{"message":"x"},"error":null}` read as no error. Every reply, event and error body of the OpenAI, Anthropic, Gemini, Ollama and MCP-over-HTTP readers is scanned for it (`System.Utility.JsonDuplicates->Find`, linear in the size of the body, which decodes the escapes of a name) before it is parsed, and a body with a member twice at any depth is an error. The agent library's backends, the events that may follow a stream's end and every MCP message are read the same way. A tool call's arguments that a model wrote are read by the lenient reader, which refuses a duplicate too, and so does the validator behind `StructuredCall`, which sends the model the error to correct.
- Counts are cumulative where the provider makes them so (Anthropic `usage`, Gemini `usageMetadata`, Ollama counts on any line): a later count is the same or larger, a count that is not repeated keeps its earlier value, and a count that goes down fails.
- Gemini `citationMetadata`, `groundingMetadata` and `urlContextMetadata` that arrive in several chunks are put together (a source that is said again counts once); `logprobsResult` follows chunk by chunk.
- A member that a provider spells two ways (`thoughtSignature` and `thought_signature`, `inlineData` and `inline_data`, `fileData` and `file_data`, `functionCall` and `function_call`, and so on) fails the reply where the two spellings hold different values.
- A tool call whose arguments are not a JSON object fails the reply with a `PROTOCOL` error, whole or streamed, with every provider: no call is handed on with none.
- A whole reply that holds fewer candidates than `SetCandidateCount` asked for fails, as a stream of it does.
- An item that is finished with no id, two different items that are finished with one id, two entries for one choice of an OpenAI chat chunk, an OpenAI legacy `function_call` beside `tool_calls`, a tool call with no input (Anthropic), arguments that come in pieces after whole arguments (Gemini interactions), a step that is never stopped, and a line that has both `response` and `message` (Ollama) each fail the reply.
- A usage that follows the end mark: the readers read a usage that comes before `[DONE]`. A usage that comes after it cannot reach the reply, so it is refused, and not dropped, unless it says again, exactly (a count written 1 or 1.0 is the same count), the usage the reply already holds. The same rule applies to every provider.
- **A reply that was whole is held to what a streamed one is (gate 80).** `OpenAIChatModel->ParseBody` (OpenAI chat, which had no check of its own), `GeminiModel->ParseBody` (Gemini) and `AnthropicModel->ParseBody` (Anthropic) run the same shape and count rules as the stream: a usage count that is a Boolean, a fraction, a negative number or out of the 64-bit range; a `created` that is not whole; a choice index that comes twice; a message `role` other than the assistant; a tool call with no name or arguments that are not an object; a Gemini candidate whose parts are not a list (every candidate, not only the first); `groundingChunkIndices` that name a source the reply does not hold (the indices count the sources of all the chunks of a stream, in order); an Anthropic `container` that is not an object.
- **A stream you close is not a stream you read to its end.** An `AiStream` closed before the body ended is a failed reply.
- **What an interaction was created with is kept.** A Gemini `interaction.created` that carries `usage` has it held and put together with the usage of `interaction.completed` (the end's counts are the same or larger, or the stream fails); a usage that only the start gave is the reply's. The steps are returned in the order of their `index`, whatever the order of the events, and an index that is missing (0 and 2 with no 1) fails.
- **Members only an announcement or the first line gave are the reply's.** An Anthropic `container`, `stop_details` and `diagnostics` (from `message_start` or `message_delta`) reach `Reply->GetContainer()`, `GetContainerId()`, `GetStopDetails()` and `GetDiagnostics()`, and two that disagree fail; an empty `role` is accepted as a missing one. An Ollama `context` is in `GetRaw()` of the reply. An OpenAI chat `service_tier` is the last tier a chunk gave (a text, so `auto` then `default` stands) and a `system_fingerprint` that is empty may be filled by a later chunk; two different non-empty fingerprints fail.
- **Every record of a whole reply is held to its kinds, not only the completions (gate 80).** A file, model, batch, vector store, fine-tuning job, listing, image, embedding, moderation, decision or search page of OpenAI; a model, file, cached content, operation, embedding, token count or interaction of Gemini; a model list, show record, version, status, progress line, embedding or chat reply of Ollama; and what an MCP client reads (tools, resources, resource contents, prompts, tool results) is read through a table of its members' kinds (`System.Utility.RowShape`): a name, id or time is text, a flag is a Boolean, a count, size or duration is a whole number from 0 up within 64 bits (`true`, `3.5`, `-1`, `"7"` and `1e30` fail; a Gemini count may be digits), a list holds objects, and an object with a member twice is refused. A reply that does not fit is a failed result that names the member, instead of a record with a member read as 0 or left out. An embedding with a value that is not a number, an Ollama model list with an entry that is not an object, and a Gemini interaction with a step that is not an object were read as zeros, skipped, or dereferenced `Nil`. The test is `ai_records_test` (OpenAI and MCP), `ai_records_gemini_test` and `ai_records_ollama_test`; `reader_conservation_test` runs the whole Responses reply and the whole interaction through its conservation rule too.
- **The streams recorded from the real APIs are a test (gate 80).** `programs/regression/data/live_captures` holds 22 recorded streams (OpenAI Responses and chat, Anthropic, Gemini content and interactions; keys, ids of the account and the like are masked) and `reader_conservation_test` reads each through its reader and requires that every member reaches the result, is said again by a later event (a count that runs up, a blob the finished item replaces) or is on the table above. It found that `tool_usage` (a running total) and the `obfuscation`, `sequence_number` and `interaction_id` members were not on the table, and that a Gemini `interaction.status_update` named an interaction that nothing compared. A further 23 captures of a real Ollama 0.40.18 (`ollama_*.txt`: chat and generate streams, with a tool call, thinking, log probabilities, raw and an option that does not exist; the whole replies, listings, `/api/show` of qwen3 and llama3.1 and the server's errors; thinking streams are cut to their first and last five lines) are read by the same test and by `ollama_live_captures_test`. The streams carry no Gemini log probabilities (the API refuses them in streaming mode) and no error events of the other providers.
- **MCP over HTTP reads an event stream as the SSE specification does.** The `data:` lines of one event are joined with a line feed. A message with a `method` (a notification, or a request of the server's) is not the reply, an event for another request is passed over, and a request that is answered twice must be answered the same way both times (the JSON is compared by value): two different replies are an error that names the request id.

What a reader may leave out of its result is only this, and each row says why (the framing of an event is not data; it is checked, and the datum it carries is kept). It is the table that `reader_conservation_test` holds each reader to:

| Reader | Left out of the result | Why |
|--------|------------------------|-----|
| Responses | `type` of an event or an item; `item_id`, `output_index`, `content_index`, `summary_index`, `annotation_index` of a piece; `sequence_number` (its value is not kept: it must be a whole number, and the events must come in an order that goes up, a gap is let by); `obfuscation`; `object`; the `in_progress` status | framing and routing: a piece is checked against the items the end lists, and the end's own kind, status and places are the ones kept. The model and the creation time are not on this table: they reach the result or the stream fails |
| OpenAI chat | `object`; `index` and `type` of a choice, a call or a delta; a `role` of `assistant`; `obfuscation` | framing: the completion fixes the places of its choice and calls; the role is a constant (any other word fails the stream); `obfuscation` is the random padding the API adds to hide the length of a streamed text |
| Anthropic | `type` of an event, block or piece; `index` of a block; a `role` of `assistant`; the `output_tokens` that `message_start` gives | framing; the role is a constant, and the count of the end is cumulative and supersedes the start's |
| Gemini content | the `index` of a candidate | only the first candidate is put together, so the number is 0 by construction. The `role` is not on the table: it is in the candidate's content |
| Gemini interactions | `event_type` and `type`; `interaction_id` of a status event (when it is there it must be the stream's own; one that comes in a `status_update` before `interaction.created` is remembered and compared with the interaction's); the `in_progress` and `requires_action` statuses (a status told on its own that is `failed`, `cancelled` or any other word fails the stream) | framing: the end's status is the one kept. The `index` of a step is not on this table in effect: the steps are returned in the order of their indices, and the indices must be 0, 1, 2 with none missing |
| Ollama generate and chat | a `role` of `assistant`; the `created_at` of a line that is not the last | the role is a constant (any other word fails the stream); each line is stamped with its own time and the last one is the reply's (the last line's `created_at` is its own datum: a line that says `done` is held to every member it carries, and the exception does not excuse its payload). A generate stream holds only the members of `/api/generate` (`response`, `thinking`, `context`) and a chat stream only those of `/api/chat` (`message`), also on the last line; the durations of a line are whole numbers of nanoseconds that fit 64 bits (a real Ollama sends integers). The `context` array of a generate reply is not left out: `GetRaw()` of the reply holds it, every number must be a whole number from 0 up, and two lines that give different contexts fail |

The test checks a datum structurally: each leaf of a stream is looked for in the part of the result that its path belongs to (an explicit table of paths and getters per reader), not anywhere in the dump, and it is run over a second scripted stream per reader written from the providers' published schemas (every kind of Responses item, annotation and delta, Anthropic block kind, Gemini part and candidate member, interaction step kind, chat delta and usage detail, and the members of an Ollama line).

**What the readers do not do.** Only the first choice of an OpenAI chat stream (`index` 0) and the first candidate of a Gemini stream are put together into the result; the others are checked for their shape (a Gemini candidate that is not the first is checked as the first is: its content, parts, finish reason and the members of its candidate table) and ignored. A Gemini `functionCall` with no `args` is a call with no arguments (the API leaves `args` out for a function that takes none); an Ollama tool call must carry an `arguments` object.

**The other endpoints are held by a getter test.** For a file, a batch, a vector store, a model, an embedding, a moderation, a fine-tuning job, a conversation (OpenAI), a model, a file, a cached content, an operation, a file search store and a token count (Gemini), a model list, a show record, a version, a pull status, an embedding and a reply (Ollama), a message (Anthropic) and the results of an MCP server, `record_oracle_*_test` has a sample, reads it through the parser, and records what every getter says. Then each member, in turn, is taken out, said twice, replaced by a value of another kind (a number, text, a Boolean, a list, an object, a fraction or a negative number where a count is) and has an unknown member added beside it: the parse must fail, or every getter must say what it said before. A record must also fail when its `object` says it is another kind than the call asks for. A part of a record that the library hands on as it came (a JSON schema, `_meta`, the annotations of a content block) is not taken apart.

**What the oracle covers, exactly.** There is one oracle per provider (`record_oracle_openai_test`, `_openai_responses_`, `_openai_chat_`, `_gemini_`, `_ollama_`, `_anthropic_`, `_mcp_`), and each file lists, in `# ORACLE-CLASS` lines, every class it fingerprints and the getters it calls (`tools/cicd/check_oracle_getters.py` fails when a class gains a public getter that its line does not list, and runs in `local_ci.py` and in CI). Its samples hold tool calls and log probabilities for Ollama, OpenAI chat and Gemini, the output item kinds of the Responses API, and the content kinds of an Anthropic message and an MCP result. For each sample: (1) the fingerprint is typed and length-prefixed (a Nil, an empty text and the text `<nil>` differ); (2) a member said twice always fails; (3) taking out a member, or an entry of a list, must fail the parse or remove a line of the fingerprint that holds a value of what was taken out, unless the member left out says the same as a default (`false`, 0, an empty text, list or object); (4) a member replaced by another kind (also a fraction or a negative number for a count) must fail, or change nothing; a `null` is judged member by member and means a member that is left out; (5) every text and whole number of a sample must appear in the value of some getter, except the members on the sample's list; (6) an unknown member added anywhere changes nothing. **Carried raw:** a getter that returns JSON as it came (`GetJson()`, `GetContentJson()`, `GetUsageJson()`, `GetRaw()` and the like) carries what is in it exactly and is not checked member by member; those lines are fingerprinted apart (`R:`) and a member that only such a getter holds may be of any kind. The members that are read and checked but that no getter hands on (framing such as `first_id`, `has_more`, `last_id` of a listing; a fine-tuning job's `seed`, `trained_tokens`; a file's `status`; a store's counts; the `title` and `size` of an MCP resource were such a member, and now have getters) are listed in each oracle as read and not given: they are held to their kinds and checked, and what the library does with them is nothing. What is not covered: the Gemini Corpus, Document and Chunk records (private constructors; only `Corpus->ParseQueryResults` is), the Realtime, audio and file-content endpoints (they hand on the bytes or text of a body, or only the deltas of events), `GeminiBatch`, and a member of the published schema that no sample holds.

Booleans and nulls (for example `done`) are protocol state that the strict member tables check; they carry no data of their own.

**What a server sends is read strictly.** The default `JsonParser` takes `//` comments and form feed and vertical tab as white space, which suits a document a person writes. The libraries do not use it for a reply: every reader of what a server sends (the replies and events of OpenAI, Gemini, Anthropic and Ollama, the agent backends, the model hub, MCP over HTTP, the inference client, JSON-RPC) reads it with `JsonParser->TextToElementStrict`, `BytesToElementStrict` or `Strict(true)`, which take what Python's `json.loads` takes and fail with the reader's error for a body that is not JSON when a comment, a form feed or a vertical tab is in it. The strict reading takes what Python's `json.loads` takes, so it reads NaN, Infinity and -Infinity as numbers, and skips one UTF-8 byte order mark at the start of bytes (not of text). A `Float` that is not finite is written as `null` (`JsonElement->New(Float)`), valid JSON, not `nan` or `inf`. Only the text of a model (the arguments of a tool call, read by `TextToElementLenient`) keeps an extension: a raw control character in a string. A body that is text and not JSON is read with `Response->GetContentText()` (or `Request->GetContentText()`, `WebSocket->ReadSocketText()`), which gives `Nil` for a NUL byte or bytes that are not UTF-8 and not the text that ends at the NUL; a body that is data is read as bytes (`GetContent()`).

## Anthropic (Claude)

Claude is `AnthropicModel` in `API.AI` (library `ai_api`, compile with `-lib "@ai_api"`). It takes the same requests and gives the same replies as the other models, described in [Requests and replies](#requests-and-replies-apiai). What is Claude's own (streaming as the text is written, thinking, hosted tools, cache counts, the API version and how to move from the `anthropic` library, which is gone) is on the [library page](libraries/ai_api.md#claude).

### Chat and system prompts

```ruby
use API.AI;

chat := AiChat->New(AnthropicModel->New("claude-sonnet-5-5", Nil));
chat->SetSystem("Answer in one sentence.");
chat->Send("Why is the sky blue?")->GetText()->PrintLine();
chat->Send("And at sunset?")->GetText()->PrintLine();
```

A call that fails leaves the history as it was. `Send` returns an `AiReply`: `IsOk()`, `GetError()`, `GetText()`, `GetThinking()`, `GetStopReason()`, the token counts and the tool calls.

### Tool use

```ruby
use API.AI, Collection, Data.JSON;

chat := AiChat->New(AnthropicModel->New("claude-sonnet-5-5", Nil));
chat->AddTool(AiToolSpec->New("get_weather", "Get the weather for a city",
  json {"type": "object", "properties": {"city": {"type": "string"}}, "required": ["city"]}));

reply := chat->Send("What is the weather in Paris?");
while(reply->IsOk() & reply->HasToolCalls()) {
  calls := reply->GetToolCalls();
  each(i : calls) {
    call := calls->Get(i);
    city := call->GetArgument("city");
    chat->AddToolResult(call->GetId(), call->GetName(), "18C and sunny in {$city}", false);
  };
  reply := chat->Send();
};
reply->GetText()->PrintLine();
```

The results of one reply's calls go back together in one message, as the API requires. A reply that was cut off, refused or paused hands you no call to run.

### Structured JSON output

`SetSchema` asks Claude for JSON of a shape (the API wants `"additionalProperties": false` on every object), and `GetJson` reads it and checks it in your program.

```ruby
use API.AI, Data.JSON;

fields := json {"city": {"type": "string"}, "temp": {"type": "integer"}};
schema := json {"type": "object", "properties": fields, "required": ["city", "temp"], "additionalProperties": false};
request := AiRequest->New("Name a city where it is 18 degrees.");
request->GetOptions()->SetSchema("answer", schema);

reply := AnthropicModel->New("claude-sonnet-5-5", Nil)->Generate(request);
answer := reply->GetJson();
if(answer <> Nil) {
  answer->Get("city")->GetString()->PrintLine();
}
else {
  reply->GetJsonError()->PrintLine();
};
```

### Streaming

```ruby
use API.AI;

stream := AnthropicModel->New("claude-sonnet-5-5", Nil)->Stream("Write a haiku about rivers.");
while(stream->HasNext()) {
  stream->Next()->Print();
};
reply := stream->GetReply();
if(<>reply->IsOk()) {
  reply->GetError()->ErrorLine();
};
```

The pieces arrive as the server writes them. `GetReply()` gives the whole reply, the one `Generate` would have given.

**Tested against local servers, not the live service.** `anthropic_parse_test` reads recorded response bodies and event streams, `anthropic_http_test` runs the model against a local HTTPS server that speaks the same message shapes, and `ai_bad_server_test` and `ai_mutation_test` send it wrong, cut-off, out-of-order and oversized data. None calls api.anthropic.com. If a field or event the live API sends is not handled, the parse test is where to add a recorded case.

---

## Gemini

A Gemini model is `GeminiModel` (`generateContent`) or `GeminiInteractionModel` (the Interactions API), both in `API.AI` ([library page](libraries/ai_api.md#gemini)). What is Google's own is in the `gemini` library ([library page](libraries/gemini.md)).

**Compile:** `obc -src your.obs -lib ai_api,llm_util,regex,json,net,cipher,misc`, with `gemini,net_server` added for the library.

### Asking

```ruby
use API.AI, Collection, System.IO.Filesystem;

model := GeminiModel->New("gemini-3.8-flash");

# one question
reply := model->Generate("Why is the sky blue?");
if(reply->IsOk()) {
    reply->GetText()->PrintLine();
};

# a chat with a system prompt keeps the history
chat := AiChat->New(model);
chat->SetSystem("You are a coding assistant.");
chat->Send("What is a closure?")->GetText()->PrintLine();
chat->Send("Show me an example in Objeck.")->GetText()->PrintLine();

# an image with a question
parts := Vector->New()<AiPart>;
parts->AddBack(AiPart->Text("Summarize this chart."));
parts->AddBack(AiPart->Image("image/png", FileReader->ReadBinaryFile("chart.png")));
chat->SendParts(parts)->GetText()->PrintLine();
```

### Streaming

```ruby
stream := model->Stream("Write a haiku about the sea.");
while(stream->HasNext()) {
    piece := stream->Next();
    if(piece->GetKindName()->Equals("text")) {
        piece->GetText()->Print();
    };
};
reply := stream->GetReply();   # the whole reply, or why it failed
```

### JSON of a given shape

```ruby
request := AiRequest->New("Top 3 programming languages by popularity.");
schema := JsonParser->TextToElement("{\"type\":\"array\",\"items\":{\"type\":\"string\"}}");
request->GetOptions()->SetSchema("languages", schema);
reply := model->Generate(request);
if(reply->IsOk()) {
    reply->GetText()->PrintLine();
};
```

### Search grounding

```ruby
request := AiRequest->New("What major AI models were released this month?");
request->AddHostedTool(AiHostedTool->WebSearch());
reply := model->Generate(request);
if(reply->IsOk()) {
    reply->GetText()->PrintLine();
    each(source in reply->GetCitations()) {
        source->GetUrl()->PrintLine();
    };
};
```

`UrlContext()`, `CodeExecution()`, `FileSearch(stores)`, `Maps()`, `ComputerUse(width, height)` and `McpServer(name, url)` are offered the same way.

`OpenAIModel` also has `ImageGeneration()`, `Shell()` and `ApplyPatch()`. The shell and patch tools run and change
nothing: the program reads what the model asks, decides, and answers each call.

```ruby
request := AiRequest->New("List the files here.")->AddHostedTool(AiHostedTool->Shell());
reply := model->Generate(request);
calls := AiShellCall->Pending(reply);
if(calls->Size() > 0) {
    request->GetConversation()->AddAssistant(reply, model->GetName());
    each(i : calls) {
        request->GetConversation()->AddItem(calls->Get(i)->Decline("this program runs no commands"));
    };
    reply := model->Generate(request);
};
```

### Embeddings

```ruby
embedder := GeminiEmbedder->New("gemini-embedding-2", Nil);
made := embedder->Embed(["Objeck is JIT-compiled", "Python uses an interpreter"]);
if(made->IsOk()) {
    vector := made->GetVector(0);
};

# what the vector is for
asked := AiEmbedRequest->New()->AddText("What is Objeck?")->SetTask(AiEmbedRequest->Task->QUERY);
made := embedder->Embed(asked);

# one vector for an image with its caption (gemini-embedding-2)
parts := Vector->New()<AiPart>;
parts->AddBack(AiPart->Text("A red bicycle against a wall"));
parts->AddBack(AiPart->Image("image/jpeg", FileReader->ReadBinaryFile("bicycle.jpg")));
made := embedder->Embed(AiEmbedRequest->New()->AddCombined(parts));
```

The other tasks are `DOCUMENT`, `SEMANTIC_SIMILARITY`, `CLASSIFICATION`, `CLUSTERING`, `QUESTION_ANSWERING`,
`FACT_VERIFICATION` and `CODE_QUERY`.

### Files and context caching

Keep a file or a long context on Google's side and refer to it in later requests (library `gemini`, `use API.Google.Gemini;`).

```ruby
endpoint := AiEndpoint->Gemini();

uploaded := FileManager->Upload(endpoint, "Q1 Report", FileReader->ReadBinaryFile("report.pdf"), "application/pdf");
if(uploaded->IsOk()) {
    file := uploaded->Get();
    parts := Vector->New()<AiPart>;
    parts->AddBack(file->ToPart());
    parts->AddBack(AiPart->Text("Summarize the report."));
    conversation := AiConversation->New();
    conversation->AddUserParts(parts);
    model->Generate(AiRequest->New(conversation))->GetText()->PrintLine();
    FileManager->Delete(endpoint, file->GetName());
};

# cache a long context for five minutes, then ask about it
context := AiRequest->New(FileReader->ReadFile("legal_document.txt"));
cached := CachedContent->Create(endpoint, model, context, 300, "legal-doc-cache");
if(cached->IsOk()) {
    item := cached->Get();
    request := AiRequest->New("Which clauses mention notice periods?");
    request->SetCachedContent(item->GetName());
    model->Generate(request)->GetText()->PrintLine();
    CachedContent->Delete(endpoint, item->GetName());
};
```

---

## Ollama (Local Models)

Run open-source models locally. No API key, no data leaves your machine.

**Prerequisites:** [Install Ollama](https://ollama.com) and pull a model: `ollama pull llama3.2`

A model on an Ollama server is `OllamaModel` in `API.AI` (compile with `-lib "@ai_api"`). It takes the same requests and gives the same replies as the other models, described in [Requests and replies](#requests-and-replies-apiai). Looking after the server (listing, pulling and creating models, Ollama Cloud's search and account) is `API.Ollama` (library `ollama`); its speech and transcription are `OllamaSynthesizer` and `OllamaTranscriber` of [Speech](#speech). Both are on the [library page](libraries/ollama.md), with how to move from the classes `API.Ollama` had for asking a model, which are gone.

```ruby
use API.AI;

# one answer
model := OllamaModel->New("llama3.2");
model->Generate("What is 2 + 2?")->GetText()->PrintLine();
```

```ruby
# options of one request, and Ollama's own settings for every call
model := OllamaModel->New("llama3.2");
model->SetNumCtx(8192)->SetKeepAlive("10m")->SetOption("min_p", 0.05);
request := AiRequest->New("List 3 capitals of Europe.");
request->GetOptions()->SetTemperature(0.2);
model->Generate(request)->GetText()->PrintLine();
```

```ruby
# Multi-turn chat
chat := AiChat->New(OllamaModel->New("llama3.2"));
chat->Send("My name is Alice.");
chat->Send("What is my name?")->GetText()->PrintLine();
```

```ruby
# Vision (multimodal models)
image := System.IO.Filesystem.FileReader->ReadBinaryFile("photo.jpg");
parts := Collection.Vector->New()<AiPart>;
parts->AddBack(AiPart->Text("Describe this image."));
parts->AddBack(AiPart->Image("image/jpeg", image));
conversation := AiConversation->New();
conversation->AddUserParts(parts);
OllamaModel->New("llava")->Generate(AiRequest->New(conversation))->GetText()->PrintLine();
```

```ruby
# Local embeddings
vectors := OllamaEmbedder->New("nomic-embed-text")->Embed(["machine learning"]);
dim := vectors->GetDimension();
"Dimensions: {$dim}"->PrintLine();
```

```ruby
use API.Ollama, API.AI;

# Model management
server := AiEndpoint->Ollama();
models := Model->List(server);
if(models->IsOk()) {
    each(m in models->Get()) {
        m->GetPulled()->GetName()->PrintLine();
    };
};
Model->Pull(server, "phi3");
```

---

## ONNX Local Inference

Run ML models locally using the ONNX Runtime. The execution provider is a per-session choice (`ep`: `cpu`, `cuda`, `dml`, `qnn`, `vitisai`, `coreml`) among those the loaded ONNX Runtime carries. Without `ep` a session uses the build's default: DirectML on Windows x64, QNN on Windows ARM64, CoreML on macOS, and the CPU on Linux x64 and ARM64 (each linked with a vendored ONNX Runtime 1.22.1 CPU-only build). No release ships CUDA; with an ONNX Runtime you supply that carries it, `ep=cuda` runs on an NVIDIA GPU. See [execution providers](MODELS.md#execution-providers) for the setting and [core/lib/onnx/README.md](../core/lib/onnx/README.md) for how to set CUDA up.

A provider the runtime does not carry is refused with an error that lists the ones it does, and the session does not open; it is never quietly run on the CPU. Ask first:

```objeck
use API.Onnx, Collection;

each(provider in OnnxRuntime->GetProviders()) {       # what the runtime reports, e.g. CUDAExecutionProvider
  provider->PrintLine();
};
OnnxRuntime->GetDefaultProvider()->PrintLine();       # "dml", "qnn", "coreml" or "cpu": what a session gets without ep

config := Map->New()<String, String>;
if(OnnxRuntime->HasProvider("cuda")) {
  config->Insert("ep", "cuda");                       # other keys, such as "device_id", are provider options
};
session := Session->New("model.onnx", config);
if(<>session->IsOpen()) {
  "session did not open, the reason was printed above"->PrintLine();
};
```

**Compile:** `obc -src your.obs -lib models,net,json,cipher,opencv,onnx`

### Pictures: classification, detection and faces

[`API.LocalModels`](libraries/local_models.md#pictures-classification-detection-and-faces) (`-lib "@local_models"`) opens a model folder, prepares the picture as the folder says and reads the answer. A folder from a Hugging Face export needs nothing more for classification; another model gets a short [description](libraries/local_models.md#a-model-description).

```ruby
use API.LocalModels, Collection, System.IO.Filesystem;

bytes := FileReader->ReadBinaryFile("street.jpg");

classifier := ImageClassifier->New("models/resnet-50");
if(classifier->IsOpen()) {
  each(hit in classifier->Classify(bytes, 5)) {
    hit->ToString()->PrintLine();
  };
};
classifier->Close();

detector := ObjectDetector->New("models/yolo11n");
if(detector->IsOpen()) {
  boxes := detector->Detect(bytes, 0.5);
  if(boxes <> Nil) {
    each(box in boxes) {
      box->ToString()->PrintLine();     # label, score and [x, y, width, height]
    };
  };
};
detector->Close();
```

### Face Recognition

Uses [InsightFace buffalo_l](https://github.com/deepinsight/insightface): SCRFD 10G-KPS detector + ArcFace R50 (512-dim embeddings), both published for non-commercial research. [Face recognition](libraries/face_recognition.md) compares two photographs in full.

```ruby
use API.LocalModels, Collection, System.IO.Filesystem;

# buffalo_l ships no configuration: det.json and rec.json, in its folder, say what each
# model takes (docs/libraries/face_recognition.md has both)
config := Map->New()<String, String>;
config->Insert("description", "det.json");
detector := FaceDetector->New("buffalo_l", config);

bytes := FileReader->ReadBinaryFile("group.jpg");
faces := detector->Detect(bytes, 0.5);
if(faces <> Nil) {
  "Faces detected: {$(faces->Size())}"->PrintLine();
};
detector->Close();
```

`YoloSession`, `ResNetSession` and `FaceSession` of `API.Onnx` are deprecated: they work in 2026.12.1 and are
removed in the release after ([what replaces each call](libraries/local_models.md#moving-from-the-apionnx-classes)).

---

### Phi-3 / Phi-3 Vision

Run Microsoft's Phi-3 SLM locally for text or vision tasks. Text goes through
[`TextGenerator`](libraries/local_models.md#text-generation) (`-lib "@local_models"`), which also runs other
decoders such as Qwen2.5:

```ruby
use API.LocalModels, Collection;

config := Map->New()<String, String>;
config->Insert("ep", "cpu");
generator := TextGenerator->New("phi3-mini", config);   # the model folder
if(<>generator->IsOpen()) {
  generator->GetError()->ErrorLine();
  return;
};

chat := ChatPrompt->New();
chat->AddUser("What is the capital of France?");
options := generator->GetDefaultOptions()->SetMaxTokens(200)->SetTemperature(0.7);
reply := generator->Chat(chat, options);
if(reply <> Nil) {
  reply->GetText()->PrintLine();
};
generator->Close();
```

`Phi3Session`, `Phi3Result` and `Phi3Tokenizer` are deprecated: they work in 2026.12.1 and are removed in
the release after.

A picture goes to the same `TextGenerator`, on the folder of a vision-language model such as Phi-3 Vision
or SmolVLM:

```ruby
use API.LocalModels, System.IO.Filesystem;

generator := TextGenerator->New("phi3v");   # the model folder
if(<>generator->IsOpen()) {
  generator->GetError()->ErrorLine();
  return;
};

chat := ChatPrompt->New();
chat->AddUser("Describe this diagram.");
chat->AddImage(FileReader->ReadBinaryFile("diagram.png"));
reply := generator->Chat(chat, generator->GetDefaultOptions()->SetMaxTokens(300));
if(reply <> Nil) {
  reply->GetText()->PrintLine();
};
generator->Close();
```

`Phi3VisionSession` is deprecated with the classes above. Details:
[pictures in a conversation](libraries/local_models.md#pictures-in-a-conversation).

---

### Any Model (generic run)

`API.LocalModels` handles pictures, faces, text and vision-language models by the model folder. For anything it
does not cover -- a model with several inputs, a text or audio model, or a model whose
output you want to decode yourself -- `Session` runs any ONNX graph. Ask it what
the model wants, build the tensors, run it:

```objeck
use API.Onnx, API.Models, Collection;

session := Session->New("model.onnx");
if(<>session->IsOpen()) {
  return;
};

# what does this model take and return?
info := session->GetModelInfo();
specs := info->GetInputs();
each(spec in specs) {
  spec->ToString()->PrintLine();      # e.g.  data: FP32[-1,3,224,224]
};

inputs := Vector->New()<Tensor>;
inputs->AddBack(Tensor->New("data", [1, 3, 224, 224], pixels));

outputs := session->Run(inputs);
each(tensor in outputs) {
  tensor->ToString()->PrintLine();
};

session->Close();
```

A dimension the model leaves to you is reported as `-1` -- a batch size or a
sequence length. You choose it; nothing guesses.

**You never state an element type.** The model's own declaration decides what
each input becomes, so FP32, FP16, INT64, UINT8 and BOOL models are all driven
the same way.

An integer tensor keeps its integers. The conversion to `Float` happens only at
the native crossing, which is the one place that needs it, and refuses a value
past 2^53 rather than rounding it -- 9,007,199,254,740,992, so every token id and
class index is far inside it. A server takes integers as JSON integers and has no
such limit, which is why the conversion lives at the boundary that cares rather
than in the tensor.

Preprocessing and decoding are yours, in Objeck. That is the trade: more work
than `YoloSession`, and it works for models no per-family class exists for.
`programs/tests/onnx_vision/ab_phi3.obs` drives Phi-3 through it with 67
inputs, which is what the shape is for.

### GPU inference: IO binding, half precision, shared sessions

A `Session` chooses its execution provider with the `ep` config key (`cpu`, `cuda`, `tensorrt`, `dml`, `qnn`, `vitisai`, `coreml`). The ONNX Runtime beside `libobjk_onnx` must carry the provider ([Choosing the provider](../core/lib/onnx/README.md#choosing-the-provider)); a session asks the runtime and **refuses** an absent one, so nothing is silently moved to the CPU. CUDA 12, cuDNN 9 and the NVIDIA driver are yours to supply; no Objeck release ships them. `OnnxRuntime->HasProvider("cuda")` asks what is available. A [session option](../core/lib/onnx/README.md#tensorrt-session-options-and-cuda-graphs) (`intra_op_threads`, `graph_optimization` and others) with a value that cannot be read is refused with a reason. Every other key is a provider option, and what happens to an unknown one depends on the provider: CUDA refuses it, `cpu` takes no options and says on standard error that it ignores it, and DirectML accepts it without a message, so check the spelling.

```ruby
config := Map->New()<String, String>;
config->Insert("ep", "cuda");
config->Insert("device_id", "0");                       # provider options go straight through
config->Insert("cudnn_conv_algo_search", "HEURISTIC");
session := Session->New("resnet34.onnx", config);
```

**IO binding: tensors that stay on the device.** A plain `Session->Run` converts and copies every input to the device and every output back on every call. A `DeviceTensor` is a tensor in the provider's memory, allocated once, filled with `Upload` and read with `Download` only when the program wants the numbers; a `BoundSession` points the model's inputs and outputs, by name, at device tensors, and `Run()` reads and writes them in place:

```ruby
use API.Onnx, Collection;

class Bound {
  function : Main(args : String[]) ~ Nil {
    config := Map->New()<String, String>;
    config->Insert("ep", "cuda");
    session := Session->New("resnet34.onnx", config);
    if(<>session->IsOpen()) {
      "no session, the reason was printed above"->PrintLine();
      return;
    };

    # the model's input is FP32[-1,3,224,224]: the batch is yours to choose
    input := DeviceTensor->ForInput(session, "data", [8, 3, 224, 224]);
    scores := DeviceTensor->ForOutput(session, "resnetv23_dense0_fwd", [8, 1000]);

    bound := BoundSession->New(session);
    bound->BindInput("data", input);
    bound->BindOutput("resnetv23_dense0_fwd", scores);

    frame := Float->New[8 * 3 * 224 * 224];
    host := Float->New[8 * 1000];
    for(i := 0; i < 10; i += 1;) {
      input->Upload(frame);             # skip this when the input is already resident
      bound->Run();
      scores->Download(host);           # skip this when the output stays on the device
    };

    bound->Close();
    input->Close();
    scores->Close();
    session->Close();
  }
}
```

The program needs a ResNet-34 model and a CUDA runtime, so it was compiled here but not run. `ForInput` and `ForOutput` take the element type from the model (`DeviceTensor->New(session, "FP16", shape)` names it); an output whose shape you do not know is bound with `BindOutputToDevice(name)` and fetched with `GetOutput(name)`. On `ep=cpu` a device tensor is ordinary host memory, so the same program runs without a GPU.

What the tests assert: a bound `Run` gives exactly the answer `Session->Run` gives on the same provider and input (`onnx_iobinding` on the CPU provider everywhere, `onnx_iobinding_gpu` where a GPU session opens; without one it prints `SKIP:`). Against the CPU, a GPU result is within float tolerance, not bit-identical: the CUDA provider convolves in TF32 on recent cards, and the provider option `use_tf32=0` turns that off.

Device memory is the provider's, not the garbage collector's: `Close()` every `DeviceTensor` and `BoundSession`. A session closed while tensors still use it is released after the last of them.

**Half precision, bfloat16 and 8-bit models.** You never have to say what type a model wants: `Session->Run` reads the model's declaration and converts, rounding an FP16 or BF16 input from the `Float` you gave (to nearest, ties to even, overflow to infinity) and widening outputs back to `Float`. Integer inputs truncate toward zero and **saturate** at the type's range, so a 300 sent to an INT8 input is 127. For the bit patterns themselves there are `Half`, `BFloat16` and `Quantization`:

```ruby
use API.Onnx;

class Bits {
  function : Main(args : String[]) ~ Nil {
    Half->ToBits(1.0)->PrintLine();                  # 15360 (0x3C00)
    Half->Round(0.1)->PrintLine();                   # 0.0999756, the nearest binary16
    Half->FromBits(31743)->PrintLine();              # 65504, the largest finite half
    BFloat16->ToBits(3.0)->PrintLine();              # 16448 (0x4040)
    packed := Half->Pack([1.0, 0.5]);                # Float[] -> Int[] of 16-bit patterns
    Half->Unpack(packed)->Size()->PrintLine();       # 2
    # a model with an INT8 input: scale and zero point are the ones it was quantized with
    q := Quantization->ToInt8([300.0, -3.0], 0.0078125, 0);   # Float[] of whole numbers, saturated
    q->Size()->PrintLine();                          # 2
  }
}
```

`DeviceTensor->UploadBits(Int[])` and `DownloadBits(Int[])` move raw element patterns, so a half-precision model can be fed without a per-element conversion. `Quantization` also has `ToUInt8` and `Dequantize`. `onnx_float16` needs no GPU or model file: it checks known patterns, the round trip of all 65,536 half and bfloat16 patterns, every rounding midpoint between neighbouring finite values, and a tiny generated model with FP16, BF16, INT8 and UINT8 inputs and outputs. An FP16 or INT8 model is made offline from an FP32 one with Python (`programs/tests/onnx_gpu/make_models.py`); INT8 needs calibration on representative data before its accuracy means anything.

**One session, many threads.** `Session->Run` from several Objeck threads on the same `Session` is supported on every provider. `Session->Run`, `BoundSession->Run` and the device copies hand the calling thread to the collector for the length of the native work, so a long inference does not hold up garbage collection for other threads. Give each thread its own `BoundSession` and `DeviceTensor`s over the shared `Session`: a `BoundSession` belongs to one thread at a time. `onnx_concurrency` (CPU provider) and `onnx_concurrency_gpu` (`SKIP:` without a GPU) run four threads on one shared session beside a thread that allocates garbage without pause, and check every answer against the single-threaded one. The per-family sessions (`YoloSession`, `ResNetSession`, `Phi3Session`, ...) are not changed by this and still run their inference without handing over the thread.

**CUDA graphs.** `enable_cuda_graph=1` (for `ep=cuda`; `cuda_graph=1` for `ep=tensorrt`) records the kernels of a run and replays them with one launch. It needs fixed shapes, every node on the GPU and tensors that stay at the same addresses, which is what a bound `DeviceTensor` is: refill it with `Upload`, never replace it. A session that asks for a graph runs the CUDA provider sequentially.

#### TensorRT and the engine cache

**Experimental: API may change.** `ep=tensorrt` (`trt`) compiles the model, or the parts of it TensorRT supports, into an engine for this GPU. It needs the NVIDIA driver, CUDA 12, cuDNN 9 and TensorRT 10 beside a GPU ONNX Runtime that carries the TensorRT provider; a runtime without it refuses the session.

```ruby
config := Map->New()<String, String>;
config->Insert("ep", "tensorrt");
config->Insert("fp16", "1");                  # half precision kernels where TensorRT can
config->Insert("cuda_graph", "1");
session := Session->New("resnet34.onnx", config);
```

| Key | Meaning |
|---|---|
| `fp16=1`, `int8=1` | half precision, or INT8 (the model must be QDQ-quantized); both off by default |
| `engine_cache=0\|1` | engine cache, **on by default** |
| `engine_cache_path=` | where engines go; default a per-user directory (`~/.cache/objeck-onnx/tensorrt_cache` on Linux, `%LOCALAPPDATA%\objeck-onnx\tensorrt_cache` on Windows), one subdirectory per precision setting |
| `timing_cache`, `workspace_mb`, `opt_level` | the matching TensorRT builder options |
| `cuda_fallback=0\|1` | append the CUDA provider for nodes TensorRT cannot take, **on by default** (`cuda.<option>` configures it) |
| `trt_*` | any other TensorRT provider option, unchanged |

TensorRT builds an engine the first time it sees a model, a precision and an input shape, which is slow; the cache keeps it for the next run. An engine is tied to the model, the GPU, the TensorRT version and these settings, so delete the cache directory after upgrading TensorRT or ONNX Runtime. Not checked: INT8 with a calibration table instead of a QDQ model, DLA, dynamic-shape profiles (each new batch size builds a new engine), and the Windows TensorRT libraries (the Windows build of `libobjk_onnx` was only checked to compile). Timings for these settings are in [`programs/tests/onnx_gpu`](../programs/tests/onnx_gpu/README.md), with the scripts to reproduce them on your own hardware.

---

## Remote Inference Servers

`API.Inference` talks to a model server over HTTP instead of loading a model
in-process. Use it when the model is not an ONNX file you have locally: a model
served from a GPU machine, a TensorFlow model you would rather not convert, or
anything already deployed behind Triton, KServe, TorchServe or TF Serving.

Two wire protocols, because no single one covers the field:

| Protocol | Served by | Shape |
|---|---|---|
| `OPEN_INFERENCE` (default) | Triton, KServe, OpenVINO Model Server | KServe v2: flat data, with `shape` and `datatype` stated |
| `TF_SERVING` | TensorFlow Serving | v1 `:predict`: nesting carries the shape, no datatype |

```objeck
use API.Inference, API.Models, Collection;

client := Client->New("http://gpu-box:8000");

inputs := Vector->New()<Tensor>;
inputs->AddBack(Tensor->New("input", [1, 4], [5.1, 3.5, 1.4, 0.2]));

outputs := client->Predict("iris", inputs);
if(outputs = Nil) {
  EndPoint->GetLastError()->PrintLine();
  return;
};

each(tensor in outputs) {
  tensor->ToString()->PrintLine();
};
```

A failed call returns `Nil` and the reason is in `EndPoint->GetLastError()`. The HTTP status is judged before the body: only a 2xx reply is read as the endpoint's answer, and any other status is a failure whatever its body holds, with the server's own `{"error": ...}` message when there is one and `request failed (HTTP <status>)` otherwise (a gateway's `502 {"message":"Bad gateway"}` is not a model or a chat reply). A 2xx body must also have the endpoint's shape: a `message` object or a `response` string for chat and generate, a `models` array for the listings, and at least one documented field for `/api/show`.
Servers report errors in a JSON body rather than only in the status line, so a
body that will not parse means something else answered -- a proxy's error page,
a truncated response -- and the body itself is reported.

Ask the server what a model expects before guessing at names and shapes:

```objeck
if(client->IsReady("iris")) {
  client->Metadata("iris")->ToString()->PrintLine();
};
```

And when a request is rejected, print the body rather than reading the error:

```objeck
client->DescribeRequest(inputs)->PrintLine();
```

The two protocols shape the same tensors very differently and a tensor nested to
the wrong depth looks identical in Objeck, so seeing what was sent is usually
faster than interpreting what came back.

```
v2, shape [4]     {"inputs":[{"data":[...],"datatype":"FP32","name":"input","shape":[4]}]}
v1, shape [4]     {"inputs":{"input":[1.0,2.0,3.0,4.0]}}
v1, shape [2,2]   {"inputs":{"input":[[1.0,2.0],[3.0,4.0]]}}
```

`-lib models,inference,net,json,cipher,gen_collect`. Neither is part of any `@`
alias; name the libraries, or add a group to `configobjk.ini`.

### One interface over both

`Tensor`, `EndPoint` and the `Engine` interface live in `API.Models`, which both
backends link. So calling code can name a backend once and not again:

```objeck
use API.Models, API.Onnx, API.Inference, Collection;

engine : API.Models.Engine;
if(use_gpu_box) {
  engine := HttpEngine->New("http://gpu-box:8000", "iris");
}
else {
  engine := OnnxEngine->New("iris.onnx");
};

if(<>engine->IsOpen()) {
  EndPoint->GetLastError()->PrintLine();
  return;
};

outputs := engine->Run(inputs);
engine->Close();
```

`IsOpen` differs in kind between them and the difference is worth knowing:
`OnnxEngine` reports whether a file loaded, once; `HttpEngine` asks the server
and the answer can change between calls, so it is not cached.

What the interface deliberately leaves out is anything only one backend has --
`GetModelInfo` on ONNX, `Metadata` and `DescribeRequest` on HTTP. Reach them
through `GetSession()` or `GetClient()`; an interface that carried the union of
two backends would describe neither.

---

## Requests and replies (API.AI)

`API.AI` (library `ai_api`) asks any chat model the same way: `model->Generate(request)` or `Generate(prompt)`
returns an `AiReply`, which says whether the call worked. Agents run on these models, and a program can use
them directly. The [library page](libraries/ai_api.md) has runnable examples; this section says what is in
the API and how far the four provider models go.

| Part of the API | Classes |
|---|---|
| The request: messages, parts (text, image, audio, document, file), function tools, the provider's hosted tools, options, server-side state, raw completion | `AiRequest`, `AiConversation`, `AiPart`, `AiToolSpec`, `AiHostedTool`, `AiOptions` |
| The reply: text, tool calls, stop reason, token counts, and where given parts, thinking, citations, log probabilities and candidates | `AiReply`, `AiCitation`, `AiLogprob` |
| One conversation kept for you | `AiChat` |
| A reply in pieces | `AiStream` (`model->Stream`) |
| Texts and media as vectors | `OpenAIEmbedder`, `GeminiEmbedder`, `OllamaEmbedder` (all `AiEmbedder`), `AiEmbedRequest`, `AiEmbeddings` |
| JSON of a given shape | `AiReply->GetJson`, `StructuredCall`, `StructuredOutcome` |

```ruby
request := AiRequest->New("Name three rivers.");
request->GetOptions()->SetMaxTokens(200)->SetTemperature(0.0);
reply := model->Generate(request);
if(reply->IsOk()) {
  reply->GetText()->PrintLine();
}
else {
  "{$(reply->GetKindName())}: {$(reply->GetError())}"->PrintLine();
};
```

**Starting a chat over.** `AiChat->Clear()` forgets the history, the tool calls that still want a result and
the results not yet sent; the system prompt stays. `GetConversation()->Clear()` empties the history alone, so
a call that was waiting for its result still is, and the next `Send` fails.

**What the provider models send.** The API is wider than some provider models are so far.
`AnthropicModel` sends parts, items, function and hosted tools, the options Claude has, and streams
([library page](libraries/ai_api.md#claude)). `OllamaModel` sends text, images, function tools, Ollama's settings, a JSON schema and raw completions, whole replies and streams ([library page](libraries/ollama.md)). `GeminiModel` and `GeminiInteractionModel` send parts, function and
hosted tools, their options and stream ([library page](libraries/ai_api.md#gemini)); `OpenAIChatModel` sends text,
function tools, `max_tokens`, `temperature` and `effort`. Anything a model does not send
fails the call with `UNSUPPORTED`, names what was asked and sends nothing.
`ScriptedModel` accepts all of it, so a program can be written and tested against the whole surface.

**Embeddings.** `OpenAIEmbedder`, `GeminiEmbedder` and `OllamaEmbedder` follow the models' rules for keys,
addresses, masking, errors and logs, and take only what their API has: `SetDimensions` for all three, media,
`SetTask`, `SetTitle` and `AddCombined` for Gemini, media and `SetTruncate` for Ollama (the
[library page](libraries/ai_api.md#embeddings) has the table).

**Options.** A request's own options win over the model's (`model->SetOptions`), which win over the older
setters of a provider model (`SetMaxTokens`, `SetTemperature`, `SetReasoningEffort`). That holds for a raw
member too (`Set`): what a request sets by name wins over one the model's options set in the same place, so
`SetTemperature(0.1)` on a request beats a `temperature` inside the model's `Set("options", ...)`. A value out of range is
a `CONFIG` failure. `SetLenient(true)` leaves out options a model can't send and names them in
`reply->GetDropped()`; it never leaves out a part, a tool or server-side state. A request's `SetLenient(false)`
wins over a model's `true`, and a tool's `SetStrict(false)` is sent as that, not left to the provider.

**One content.** A reply's text and tool calls are its parts read two ways: `GetParts()` has everything in
order, `GetText()` is the text of its text parts and `GetToolCalls()` the calls the program answers. A call of a
tool the provider ran is a `hosted_call` part and is not one of them.

## Speech

Speech to text is an `AiTranscriber` and text to speech an `AiSynthesizer`, both in `API.AI` (compile with
`-lib "@ai_api"`). They work as the models and embedders do: a failed call is a result with a kind, never `Nil`;
an option a provider can't send fails with kind `UNSUPPORTED` before anything is sent, unless the request has
`SetLenient(true)`, which leaves it out and names it in `GetDropped()`; a key goes only to its own provider.

```objeck
use API.AI;

class Speech {
  function : Main(args : String[]) ~ Nil {
    synthesizer := AiModels->OpenSynthesizer("gemini:gemini-3.8-flash-tts");
    said := synthesizer->Speak(AiSpeechRequest->New("Hello there")->SetVoice("Kore"));
    if(<>said->IsOk()) {
      said->GetError()->ErrorLine();
      return;
    };
    said->GetAudio()->Save("hello.wav");

    transcriber := AiModels->OpenTranscriber("openai:gpt-transcribe");
    heard := transcriber->Transcribe(AiAudio->Load("hello.wav"));
    if(heard->IsOk()) {
      heard->GetText()->PrintLine();
    };
  }
}
```

The model names in the example are ones the providers listed when this was written; use ones your account lists. `AiModels` opens
`openai:`, `gemini:` and `ollama:` with a model's name, and `replay:` with a log's path. The adapters can be made
directly too, which takes a key: `OpenAITranscriber->New(model, key)`, `GeminiSynthesizer->New(model, key)`.
`SetEndpoint` points one at a compatible server.

**Audio.** `AiAudio->Load(path)` reads a file and tells its format from its name or its first bytes;
`AiAudio->Pcm(samples, rate, channels)` takes 16-bit little-endian samples, which are sent as WAV;
`AiAudio->New(media_type, bytes)` takes bytes you have. `Save(path)` writes it, raw samples as a WAV file when
the name ends in `.wav`. `ToPart()` puts it in a chat message.

**Transcribing.** `AiTranscribeRequest->New(audio)` takes `SetLanguage`, `SetPrompt`, `SetKeywords`,
`SetTimestamps` (`SEGMENT` or `WORD`), `SetTranslate`, `SetTemperature`, `SetSeed` and `Set(name, value)` for a
member of the provider's own. A `Set` member that says what a typed setting says, such as `response_format`,
replaces it: that one alone is sent, the typed value is not checked, and the reply is read by it; timestamps asked
for with a plain text format fail, as such a reply holds none. A typed setting that `Set` replaces asks nothing of the
adapter: with `Set("timestamp_granularities", [])` a model without timestamps takes a request that asks for them.
A camelCase name and its snake_case one (`responseFormat`, `response_format`) are one setting, at any depth, so only
yours is sent. On a transcribe request `name` and `name[]` are one
setting too, as are `language` and `languages`: the later `Set` replaces the earlier, and the value is written where the
adapter writes that setting, whichever spelling was used (Gemini says `language`, `prompt` and `keywords` in its
instruction). A model that takes one language fails with `CONFIG` when given several. `GetLanguage()` names the
language that was sent, or none when several were. The times a reply must hold are those asked of the server, so
`Set("timestamp_granularities", ...)` changes them with the fields. An `AiLog` keeps what `Set` gave under the
names that are sent, so a replay does not take two requests that send different fields for one. The `AiTranscript` has the text, the language as a short code such as `en` (`IsLanguageDetected` says whether the
provider found it or was told), segments and words with their times where asked for, the length, the model and
the token counts.

**Speaking.** `AiSpeechRequest->New(text)` takes `SetVoice`, `SetInstructions` (how to say it), `SetSpeed`,
`SetFormat` (`"wav"` by default, else `pcm`, `mp3`, `opus`, `aac` or `flac`), `SetSeed` and `Set`. The
`AiSpeech` has the audio and the voice used, also when `Set` said it. As for a transcript, a `response_format`,
`speed` or `voice` given with `Set` is what is sent, so the typed one is then neither checked nor used (Gemini's
`voice`, `seed` and `instructions` go where the typed ones do). An object given with `Set` where the adapter writes
one (`generation_config` or `response_format` on Gemini) joins it, member by member, yours winning, so the voice
and the media type stay unless you name others. The sample rate and the media type are read from wherever the body
sent carries them. Raw samples (`pcm`) are read at the rate the reply states,
else at a `sample_rate` given with `Set`, else at 24 kHz: a server that takes no notice of `sample_rate` and states
no rate gives samples labelled with the rate you asked for.

**Credentials given with `Set`.** A member whose name says it holds a credential (`api_key`, a `token` inside a
`metadata` object, and the like, at any depth and in an object of any shape) is treated as a key, and so are the
texts under a plural such name (`api_keys`, `secrets`, `passwords`, `access_tokens`; never a number). A model's
tokens are not credentials: `max_tokens`, `stop_tokens`, `eos_token`, `pad_token` and the like, and `...tokens`
is one only after a word that says whose they are (`access`, `refresh`, `auth`, `api`, `session`, `client`,
`github` and the like). Such a credential is not sent
over `http` to another machine (`CONFIG`, nothing sent, unless `OBJECK_TLS_INSECURE_ALLOW_API_KEYS=1`; loopback
is unaffected), and it is struck from errors, from the reply (its text and `GetRaw()`) and from the log. This holds
for chat models and speech alike: whole and streamed calls, `AiHostedTool->Set`, background responses, the OpenAI
WebSocket, Gemini's inline batches and token counts, and a batch file uploaded with `API.OpenAI.File->Create` or
`FileManager->Upload` (the `body`, `params` or `request` of each line). The names a JSON Schema gives its own
properties and definitions (a property called `password`) are not credentials when a schema stands under them (an
object whose members are all a schema's keywords, as are those of every schema inside it, its alternatives among
them, so none is a `value`, a `default` or an example), nor are that
schema's `type`, `description`, `title`, `format`, `pattern`, `enum` and `required`; a string or a list
under such a name is one, and so is a `value` or a `default` inside the schema. What was said in the conversation is not read (`messages`, `input` or
`contents` where the request holds it): of its items only their own credential-named members and the tools they
bring are. A member of one of those three names inside something you pass with `Set` is read like any other. Events you write yourself with `LiveSession->Send` are not read for this. As with any key, a value of fewer than 8
characters is taken for a stand-in: it is left in a reply's words, and speech that holds it is kept in the log. Give a real credential that short to `Redactor->Add` to mask it where it stands
alone, or use a longer one.

| Provider | Transcriber takes | Synthesizer takes |
|---|---|---|
| `openai` and compatible servers | language, prompt, temperature; keywords with `gpt-transcribe`; timestamps with models other than `gpt-` ones, such as `whisper-1` (which OpenAI shuts down on 2027-02-26) or a compatible server's Whisper | voice (default `alloy`), instructions, speed 0.25 to 4, wav, pcm, mp3, opus, aac, flac |
| `gemini` | language, prompt, keywords, temperature, seed; no timestamps | voice (default `Kore`), instructions, seed, wav, pcm, mp3, opus; no speed |
| `ollama` | language, prompt, temperature; WAV audio or raw samples only | voice, wav or pcm |
| local | `LocalTranscriber`: language, translate, segment timestamps, temperature 0 to 2, seed, `Set("deadline_ms", value)`; WAV, FLAC, MP3 or raw samples | `LocalSynthesizer`: voice, seed, wav or pcm, `Set("temperature", value)` |

The Gemini transcriber is a chat model given a fixed instruction and the recording, not a speech recognition
service: it can leave words out, reword them or answer what it hears. `GetInstruction()` says what it was told.
The Gemini synthesizer asks the Interactions API not to store the call. OpenAI has announced shut-down dates for
its older speech models (see its deprecations page), and `gpt-transcribe` gives no timestamps.

**On this machine.** `LocalSynthesizer` speaks with a Phonon 31M English model folder and `LocalTranscriber` hears
with a Whisper model folder, both through ONNX Runtime on the CPU (compile with `-lib "@ai_api_local"`); see
[local models](libraries/local_models.md). Nothing is sent anywhere, and `AiModels` does not open them: make them
with `New`.

```objeck
synthesizer := LocalSynthesizer->New("models/phonon-31m-en");
transcriber := LocalTranscriber->New("models/whisper-base");
leaving { synthesizer->Close(); transcriber->Close(); };
if(<>synthesizer->IsOpen()) { synthesizer->GetError()->ErrorLine(); return; };
if(<>transcriber->IsOpen()) { transcriber->GetError()->ErrorLine(); return; };

said := synthesizer->Speak("Hello from Objeck.");
if(said->IsOk()) {
  heard := transcriber->Transcribe(said->GetAudio());
  if(heard->IsOk()) { heard->GetText()->PrintLine(); };
};
```

`LocalTranscriber` refuses a prompt, keywords and word timestamps. It gives segments when the request asks for
times, each with its average log probability and no-speech probability; nothing is dropped as silence, so judge
a stray word by those scores. A language the model does not know, or translation on an English-only model, is
`UNSUPPORTED`; audio that cannot be read is `CONFIG`; a call past its `deadline_ms` is `TIMEOUT`. A transcript cut
off at the model's `max_length` fails (`PROTOCOL`), as a cloud model's does; `SpeechRecognizer` alone keeps the text
and says `length` in `GetStopReason()`. `LocalSynthesizer`'s settings name the model, voice, temperature, how the
text is normalized (off, or slash dates day first) and any session option given to `New` (`intra_op_threads` can change
a seed's samples), so a recording is replayed only when they are the same.

**Record and replay.** `SetLog(log)` records each call in an [AiLog](libraries/ai_api.md), and
`"replay:path"` or a loaded log answers it again without the provider or the model. A `transcribe` event holds the
audio's type, size and salted SHA-256, never the recording. A `speak` event holds the speech itself, so a log grows
by about 96 KB a second of 24 kHz audio, and the 256 MiB a log may load is about 46 minutes. Speech that holds a
registered key, key-shaped bytes or a credential the request gave with `Set` is not kept, and its call can't be
replayed. Whichever adapter replays, a strict request is not answered by a recording of a call that left
something out (`UNSUPPORTED`, as the call itself would be), and the recording stays for the lenient request. A transcript is masked as other
replies are: masking does not look inside the recording, so don't send audio that has secrets spoken in it to a
log you will share.

## Agents (API.Agent)

`API.Agent` is a provider-neutral tool-use loop. You give a chat model Objeck functions as tools; the library sends the conversation, runs the tool calls the model asks for, sends the results back, and repeats until the model answers in plain text. The same program runs against Anthropic, OpenAI, Gemini or a local Ollama by changing one line, and against a scripted fake model with no key and no network. Compile with `-lib agent,ai_api,llm_util,regex,net,json,cipher,misc`.

The library talks to the providers itself, so it does not need the `openai`, `gemini` or `ollama` libraries. Its classes have distinctive names (`AgentTool`, `AiReply`, ...) because the compiler resolves another library's `Vector<Tool>` by its short name.

A tool is a name, a description the model reads, a JSON Schema for its arguments and a handler: a function `(JsonElement) ~ String` wrapped in a `Func2Ref`, or an object that implements `AgentToolHandler`. `ScriptedModel` replays a list of replies, so a tool can be tried without a model:

```ruby
use API.Agent, API.AI;
use Collection;
use Data.JSON;

class Weather {
  function : Get(arguments : JsonElement) ~ String {
    city := arguments->Get("city")->GetString();
    return "18C and sunny in {$city}";
  }

  function : Main(args : String[]) ~ Nil {
    schema := JsonParser->TextToElement("{\"type\":\"object\",\"properties\":{\"city\":{\"type\":\"string\"}},\"required\":[\"city\"]}");
    registry := ToolRegistry->New();
    registry->Add(AgentTool->New("get_weather", "Get the weather for a city", schema, Func2Ref->New(Weather->Get(JsonElement) ~ String)<JsonElement, String>));

    # a scripted model: it asks for the tool, then answers
    script := Vector->New()<AiReply>;
    script->AddBack(AiReply->Ask("call_1", "get_weather", "{\"city\":\"Paris\"}"));
    script->AddBack(AiReply->Say("It is 18C and sunny in Paris."));

    agent := Agent->New(ScriptedModel->New(script), registry);
    result := agent->Run("What is the weather in Paris?");
    result->GetText()->PrintLine();
    result->ToString()->PrintLine();
  }
}
```

```
It is 18C and sunny in Paris.
[1] call get_weather {"city":"Paris"} -> ok: 18C and sunny in Paris
[2] model: It is 18C and sunny in Paris.
result: completed
answer: It is 18C and sunny in Paris.
```

To use a real model, swap the model. Each looks for its key in the argument, then an environment variable, then a key file in the working directory:

| Model | Constructor | Key |
|---|---|---|
| `AnthropicModel` | `New(model, key)` | `ANTHROPIC_API_KEY`, `anthropic_api_key.dat` |
| `OpenAIChatModel` | `New(model, key)` | `OPENAI_API_KEY`, `openai_api_key.dat` (Chat Completions; `SetEndpoint(AiEndpoint->New(url))` points it at a compatible server, which gets only a key you pass: the variable and the file are read for `https://api.openai.com` alone) |
| `GeminiModel` | `New(model, key)` | `GOOGLE_API_KEY` or `GEMINI_API_KEY`, `gemini_api_key.dat` |
| `OllamaModel` | `New(model)` | none; `http://localhost:11434`, `SetEndpoint` to change; the model must support tools |
| `ScriptedModel` | `New(script)` | none |

```ruby
use API.Agent, API.AI;

class Live {
  function : Main(args : String[]) ~ Nil {
    registry := ToolRegistry->New();
    registry->Add(AgentTools->Calculator());
    registry->Add(AgentTools->CurrentTime());

    # pick one; each looks for its key in the environment or a key file
    model : AiModel;
    model := AnthropicModel->New("claude-sonnet-5-5", Nil);
    # model := OpenAIChatModel->New("gpt-6.2-sol", Nil);
    # model := GeminiModel->New("gemini-3.8-flash", Nil);
    # model := OllamaModel->New("llama3.2");

    agent := Agent->New(model, registry);
    agent->SetSystem("Use the tools for any arithmetic or date question.");
    result := agent->Run("What is 17 * 23, and what is today's date in UTC?");
    if(result->IsCompleted()) {
      result->GetText()->PrintLine();
    }
    else {
      "run failed ({$(result->GetStatus())}): {$(result->GetError())}"->ErrorLine();
    };
  }
}
```

**What the loop does with a call.** Whatever fails becomes an error result the model can read, and the loop carries on. A call is answered `unknown` (no such tool), `denied` (the registry's `Allow` or `Deny` list excludes it), `invalid` (the arguments broke the tool's schema; the handler did not run), `refused` (a dangerous tool, or `SetApproveAll(true)`, and the `AgentApprover` said no or there is none), `error` (the handler raised, returned `Nil` or faulted), `timeout`, `skipped` (the step limit was reached) or `ok`. `Run` returns an `AgentResult` with `GetText()`, `GetStatus()` (`completed`, `max_steps` or `error`), `GetSteps()`, `ToString()` and `ToJson()`; the conversation is kept, so a second `Run` carries on and `Reset()` forgets it.

**Safety.**

- Offer the least: `ToolRegistry->Allow(name)` restricts the model to the listed tools, and `Deny(name)` always wins.
- `AgentTool->SetDangerous(true)` sends every call through the `AgentApprover`; with no approver the call is refused.
- Arguments are checked against the tool's schema before the handler runs. Write schemas with `required`, `enum`, bounds and `"additionalProperties": false`; a path or command line still needs checking inside the handler.
- Model output and tool output are untrusted. Do not give one agent both a tool that reads untrusted content and a tool that can send or delete without approval.
- API keys are masked in error messages and in `AgentResult->ToString()` and `ToJson()` (`Redactor->Scrub(text)` does the same for anything else you log). `Redactor->Add(secret)` registers a key of any length: one of 8 characters or more is masked wherever it is written, a shorter one where it stands alone.
- `AgentTools` has three ready-made, non-dangerous tools: `Calculator()`, `CurrentTime()` and `ReadFile(directory)`. The file reader refuses `..`, absolute paths, a path that goes through a symbolic link inside the directory, and a file larger than 4 MiB. It reads with `File->ReadWithin`, so a link swapped in while the agent runs can't lead the read outside the directory.

**Limits.**

- `SetMaxSteps(n)` (default 10) bounds the model calls in one `Run`; a model still asking for tools on the last step gets `skipped` answers and the result is `max_steps`.
- Timeouts are not interruptions: `SetToolTimeout(ms)` reports a slow handler as `timeout` and discards its result, but a handler that never returns still hangs the run unless the tool runs in `BOUNDED_THREAD` mode (see run control below).
- Tool calls run one after another, even when the model asks for several at once.
- The schema checker covers `type`, `properties`, `required`, `additionalProperties`, `enum`, `const`, the numeric, string and array bounds, `items`, `anyOf` and `oneOf`; `pattern`, `format` and `$ref` are not checked.
- No token streaming: an `AgentObserver` sees each step as it happens, and the model's text arrives whole.
- Tested without the live services. `agent_loop_test`, `agent_backend_test` and `agent_http_test` use a scripted model, recorded provider response bodies and a local HTTPS server; nothing in the tests calls api.anthropic.com, api.openai.com, Google or a real Ollama.

`programs/examples/agent_demo.obs` takes a provider, a model and a question and runs against the scripted model when it gets none.

**Declaring an agent.** `agent Name(parameters) { model : ...; instructions : ...; tools : ...; mcp : ...; allow : ...; deny : ...; budget { steps : 8; tokens : 5000; } trace : ...; }` stands where a class does and states the model, the instructions, the tools and the limits in one place. It declares a class with one function: `Name->Build(arguments)` makes a new `Agent` each time, with the settings evaluated in the order written. An entry of `tools` is a class (every `@tool` function of it, with the derived schema) or an `AgentTool` value; `mcp` takes initialized `McpClient`s; `budget` sets an `AgentBudget`; only `model` is required. Each value is an ordinary expression that may use the parameters and is checked by the compiler where it is written; an unknown setting or limit, a setting twice, no model and a class with no `@tool` function are compile errors with the line and column. `agent` is a keyword only at the start of a declaration. Section "Declaring an agent" of [ai_sections/agent.md](ai_sections/agent.md) has a program with its output; `programs/deploy/agent_decl_48.obs` is a runnable example.

**Run control (cancel, budgets, isolated tools, trace).** By default a run cannot be stopped from outside, a tool's time limit is reported only after the handler returns, and nothing bounds a run in time, tokens or money. Four opt-in pieces add that; an agent that sets none of them behaves as before. The full reference is the "Agent run control" section of `docs/ai_sections/agent_control.md`.

| You want | You use |
|---|---|
| to stop a run from another thread | `AgentCancel`, `agent->SetCancel(token)` |
| a deadline, or a cap on steps, model calls, tool calls, tokens or cost | `AgentBudget`, `agent->SetBudget(budget)` |
| a hung tool or model call to stop costing the run | `AgentTool->Mode->BOUNDED_THREAD`, `agent->SetBoundedModelCalls(true)` |
| to see each step | `agent->SetTrace(sink)`, `AgentTraceBuffer` |
| one set of limits, a cancel and a trace for every run inside a block of code | `AgentScope->Run(scope, Work() ~ Nil)` |

- **Cancel.** `AgentCancel` is a thread-safe token; any thread calls `Cancel("reason")`. The loop checks it before every step and between tool calls; a cancelled run ends with the stop reason `cancelled`, the calls that did not run are answered `skipped`, and the same agent can run again with a fresh token. A cancel that arrives while an approver is deciding stops the call before its handler starts. `AgentCancel->New(parent)` links a token to a parent, so one cancel stops a group. A handler that implements `AgentCancelableHandler` (`Run(arguments, cancel)`) is handed the token, which also becomes cancelled when the run's deadline passes, so it can poll `IsCancelled()` and stop early.
- **Budgets.** `AgentBudget` limits one `Run`; every limit is off (0) until set and the first one reached ends the run: `SetMaxSteps` (`budget_steps`), `SetMaxModelCalls` (`budget_model_calls`, retries count), `SetMaxToolCalls` (`budget_tool_calls`; the call over the limit is `skipped`), `SetMaxTokens` (`budget_tokens`), `SetMaxCost` with `SetPrice(in, out)` or `SetPrices(table, model)` (`budget_cost`; prices are currency per million tokens) and `SetMaxWallMs` (`deadline`, enforced everywhere the loop waits). Tokens and cost count only what the model reports; a model that reports none never trips them. A reply that crosses a token or cost limit and asks for tools ends the run before those tools run; a final answer is kept as `completed`.
- **Paused turns.** A turn Claude paused (`pause_turn`, a long turn of hosted tools) is sent back for the model to go on; each time is a step, and `GetText()` is the whole turn's.
- **Stop reasons.** `result->GetStopReason()` is one of `completed`, `cancelled`, `deadline`, `budget_steps`, `budget_model_calls`, `budget_tool_calls`, `budget_tokens`, `budget_cost` or `error` (the model failed after its retries, or the reply was cut off or filtered). `GetStatus()` returns the same word, so `IsCompleted()` is true only for `completed`. `GetModelCalls()`, `GetElapsedMs()`, `GetTotalTokens()` and `GetCost()` say what the run used.
- **Tool modes.** `IN_THREAD` (the default) runs the handler on the loop's thread, so a limit or a cancel is seen only after it returns. `BOUNDED_THREAD` runs it on a worker and the loop stops waiting at the tool's limit (`SetTimeout`, else `SetToolTimeout`), the deadline or the cancel. Set the default with `agent->SetToolMode(mode)` and one tool's with `tool->SetMode(mode)`. An abandoned worker is a leak: a thread cannot be killed, so a handler that never returns keeps its thread until the process exits; a worker that returns is joined and leaves nothing behind. What the mode guarantees is that the run does not wait for it and that its late result never reaches the transcript. There is no separate process-isolated mode: `IN_THREAD` and `BOUNDED_THREAD` are the only two, and a fault that kills a thread outside any `try` still ends the whole process.
- **A blocked model call.** A cancel is seen between model calls. To cut a call that is blocked inside the model, `agent->SetBoundedModelCalls(true)` runs it on a worker and abandons it at the budget's per-call limit (`SetModelCallMs`), the deadline or a cancel. Every model is told its time limit before each call (`AiModel->SetDeadlineMs`), and one that reads it returns by itself; `ScriptedModel` does (`SetDelayMs` makes a call slow), the four provider models do not yet. With neither, a final answer that arrives after the cancel or the deadline is kept (`completed`), as it is for the token and cost limits; a late reply that asks for tools is not acted on.
- **Trace.** `agent->SetTrace(sink)` delivers one `AgentEvent` per step to an `AgentTraceSink` (an `AgentObserver` may implement it too). The events, in order: `run_start`, `budget_check` (only with a budget), `model_start`, `model_end`, `model_retry`, `tool_start`, `tool_end`, `halt` (a cancel, deadline or budget was noticed) and `run_end`; each has `seq` (from 1), `ms` and `step`. `AgentTraceBuffer` keeps them in memory (`GetEvents()`, `Kinds()`, `Count(kind)`, `First(kind)`), and `AgentEvent->ToString()` is one JSON object, so a custom sink can write its own file. Every event goes through the library's key redaction before delivery, like the transcript: registered keys and key-shaped tokens become `[REDACTED]`, and a tool's arguments are cut at 500 characters.

A scripted model shows all three controls with no key and no network. Compile with `-lib agent,ai_api,llm_util,regex,net,json,cipher,misc`:

```ruby
use API.Agent, API.AI;
use Collection;
use Data.JSON;
use System.Concurrency;

class Quick implements AgentToolHandler {
  New() {
  }

  method : public : Run(arguments : JsonElement) ~ String {
    return "done";
  }
}

class Hang implements AgentToolHandler {
  New() {
  }

  method : public : Run(arguments : JsonElement) ~ String {
    Thread->Sleep(3000);
    return "too late";
  }
}

class Stopper from Thread {
  @token : AgentCancel;

  New(token : AgentCancel) {
    Parent("stopper");
    @token := token;
  }

  method : public : Run(param : System.Base) ~ Nil {
    Thread->Sleep(200);
    @token->Cancel("user pressed stop");
  }
}

class Control {
  function : Tools() ~ ToolRegistry {
    schema := JsonParser->TextToElement("{\"type\":\"object\"}");
    registry := ToolRegistry->New();
    registry->Add(AgentTool->New("quick", "Returns at once", schema, Quick->New()));
    hang := AgentTool->New("hang", "Never returns in time", schema, Hang->New());
    hang->SetMode(AgentTool->Mode->BOUNDED_THREAD);
    hang->SetTimeout(300);
    registry->Add(hang);
    return registry;
  }

  function : Script(name : String, count : Int) ~ Vector<AiReply> {
    script := Vector->New()<AiReply>;
    each(i : count) {
      script->AddBack(AiReply->Ask("call_{$i}", name, "{}"));
    };
    script->AddBack(AiReply->Say("finished"));
    return script;
  }

  function : Main(args : String[]) ~ Nil {
    # 1. a budget: the third tool call is skipped and the run stops
    agent := Agent->New(ScriptedModel->New(Script("quick", 5)), Tools());
    agent->SetBudget(AgentBudget->New()->SetMaxToolCalls(2));
    result := agent->Run("go");
    "budget: {$result->GetStopReason()}"->PrintLine();

    # 2. a hung tool in BOUNDED_THREAD: the run waits 300 ms, not 3 s
    agent2 := Agent->New(ScriptedModel->New(Script("hang", 1)), Tools());
    trace := AgentTraceBuffer->New();
    agent2->SetTrace(trace);
    result2 := agent2->Run("go");
    "hung tool: {$result2->GetSteps()->Get(0)->GetResults()->Get(0)->GetStatus()}, {$result2->GetStopReason()}"->PrintLine();
    "trace: {$trace->Kinds()}"->PrintLine();

    # 3. a cancel from another thread during a slow model call
    cancel := AgentCancel->New();
    agent3 := Agent->New(ScriptedModel->New(Script("quick", 1))->SetDelayMs(2000), Tools());
    agent3->SetCancel(cancel);
    agent3->SetBoundedModelCalls(true);
    Stopper->New(cancel)->Execute(Nil);
    result3 := agent3->Run("go");
    "cancel: {$result3->GetStopReason()} after {$result3->GetElapsedMs()} ms"->PrintLine();
  }
}
```

```
budget: budget_tool_calls
hung tool: timeout, completed
trace: run_start,model_start,model_end,tool_start,tool_end,model_start,model_end,run_end
cancel: cancelled after 231 ms
```

Compiled and run with the current toolchain; the elapsed time varies. `agent_control_test` in the regression suite covers each budget and stop reason, the cancel cases, a hung tool with an abandoned worker, the trace and its key redaction, and retries, all on a scripted model. The provider models' own total deadline is not covered.

### Record and replay

A model answers differently each time, and so can a tool. `AiLog` (in `API.AI`, library `ai_api`) makes a run repeatable: it records
each model reply and tool result, and a replay hands them back in order. The replayed agent asks no model,
runs no tool handler and asks no approver, so a replay costs nothing and needs no key. Observers and trace
sinks still run, so whatever they do happens again. A replay's trace has no `tool_start` events, as no
tool starts.

Before each answer is used, the replay checks that the agent asks for the same thing (system prompt,
messages, tools and schemas, tool name and arguments). If it does not, the run ends with the stop reason
`replay_mismatch` and `GetMismatch()` says where. So a log also catches a change to the program that
alters what the model sees; testing such a change needs a new recording.

A trace sink only reads: it must not change a tool call's arguments. A recording in which one did, and a
replay whose sink does, end the replay as `replay_mismatch`, and `GetMismatch()` says why. As in a
recording, `tool_end` comes only for a call that reached its tool.

```ruby
use API.Agent, API.AI;
use Data.JSON;
use Collection;

class Demo {
  function : Main(args : String[]) ~ Nil {
    registry := ToolRegistry->New();
    schema := JsonParser->TextToElement("{\"type\":\"object\"}");
    registry->Add(AgentTool->New("roll", "Rolls a die", schema, Func2Ref->New(Demo->Roll(JsonElement) ~ String)<JsonElement, String>));

    # record: a real model would go here; a scripted one needs no key
    script := Vector->New()<AiReply>;
    script->AddBack(AiReply->Ask("c1", "roll", "{}"));
    script->AddBack(AiReply->Say("You rolled it."));
    log := AiLog->New();
    agent := Agent->New(ScriptedModel->New(script), registry);
    agent->SetLog(log);
    Show("recorded", agent->Run("Roll the die"));
    log->Save("die.log");

    # replay: no model is asked and the die is not rolled again
    log := AiLog->Load("die.log");
    if(log = Nil) {
      "no recording, so nothing to replay"->PrintLine();
      return;
    };
    agent := Agent->New(ScriptedModel->New(Vector->New()<AiReply>), registry);
    agent->SetLog(log);
    Show("replayed", agent->Run("Roll the die"));

    # a run that differs is stopped, and says where
    log->Rewind();
    agent->Reset();
    agent->SetLog(log);
    result := agent->Run("Roll two dice");
    result->GetStopReason()->PrintLine();
    log->GetMismatch()->PrintLine();
  }

  function : Show(when : String, result : AgentResult) ~ Nil {
    rolled := result->GetSteps()->Get(0)->GetResults()->Get(0)->GetContent();
    "{$when}: {$rolled}, {$result->GetStopReason()}"->PrintLine();
  }

  function : Roll(arguments : JsonElement) ~ String {
    face := (Float->Random() * 6.0)->As(Int) + 1;
    return "a {$face}";
  }
}
```

```
recorded: a 2, completed
replayed: a 2, completed
replay_mismatch
model call 1: message 1 differs; recorded {"role":"user","text":"Roll the die"}, now {"role":"user","text":"Roll two dice"}
```

The die lands differently on each run of the program; the replay repeats whatever was recorded. Compile
with `-lib agent,ai_api,llm_util,regex,net,json,cipher,misc`.

**A model with no agent.** The same log records calls made straight to a model. `model->SetLog(log)` on
any `AiModel` records each `Generate` in a new log and answers each from a loaded one, with no key and no
network; `SetLog(Nil)` takes the log away again.

```ruby
log := AiLog->New();
model := OllamaModel->New("qwen3:8b")->SetLog(log);
reply := model->Generate(AiRequest->New(conversation));
log->Save("calls.log");

# later, or on a machine with no model at all
replay := AiLog->Load("calls.log");
if(replay <> Nil) {
  again := OllamaModel->New("qwen3:8b")->SetLog(replay);
  again->Generate(AiRequest->New(conversation))->GetText()->PrintLine();
};
```

- A replayed call is checked like an agent's: the system prompt, the messages, the tools and the model's
  settings have to be the recorded ones, in the recorded order. A call that differs gets a failed reply
  (`AiStatus->Kind->CONFIG`, `the replay stopped: ...`) and `log->GetMismatch()` says where; nothing is
  sent.
- Calls made from several threads have no fixed order. `log->SetUnordered(true)` answers each direct call
  from the first recorded call not yet used that asked the same thing, and each `Keep` from the first
  kept value of that name not yet used; `IsDone()` is true when every call and every kept value was used.
  An agent's run is always replayed in order: it takes the next events that no direct call has used, so
  replay the direct calls recorded before a run before that run. No recorded answer is given twice.
- Every part of a request is compared: options (also the model's own), parts, hosted tools, strict and grammar
  tools, server-side state and completion fields. A recorded call replays for `Generate` and `Stream` alike,
  which deliver the same reply. A request the model can't send is refused before the log is looked at.
- Media in a request is recorded as its size and a salted SHA-256 digest, not as its bytes. Media in a reply
  is kept, as hexadecimal digits, so it can be handed back; if it holds a registered key it is left out, and
  that call can't be replayed. The token and header values of a hosted tool are marks, as keys are, so a
  replay with another token stops.
- An embedding call is recorded with its inputs and vectors. `AiEmbedder->SetLog` takes the same logs.
- A log written before requests had these fields replays as it did.
- A failed call is recorded too and replays as the same failure, with its kind (`GetKind()`). A call that
  was refused is not retried, live or on replay.
- When a model with a log is also an agent's model and the agent has the same log, each call is written
  once. A direct call made while that agent runs, on the run's thread or on a thread the run started for a
  tool, is not written: the tool's recorded result stands for it. While the run replays, such a call (from
  an observer, a trace sink or another callback) fails with `CONFIG` and is not sent. A direct call from any other thread
  while the run is on has no place in the run's sequence: it fails (`CONFIG`, `the model's log is in use by
  an agent's run on another thread`) and is not sent, recording or replaying. A direct call that is still
  out when a run starts on its log has been sent already: it also comes back as a `CONFIG` failure and is
  not recorded. Give such a model a log of its own.
- `Save`, `ToString` and `SetAutoSave` may be used while other threads record: each writes the events as
  they were at one moment.
- The settings written for a direct call are those the model had when it was asked. An answer the provider
  withheld (`filtered`) replays with its text and with the error it gave.
- `log->SetAutoSave(path, every)` saves the log after every `every` events while recording, so a long run
  that is killed leaves what it had; a failed save is reported by `GetSaveError()` and does not stop the run.

**What a model event holds.** A log is format version 3 (`log->GetVersion()`); each model call has the
time (UTC), the endpoint with its secrets masked, the model asked for and the model that answered, the
provider's ids and fingerprint where it gives them, the HTTP status, the number of attempts, the latency,
the kind of an error, and the request and reply texts with keys taken out. The same are on the reply:
`GetEndpoint()`, `GetRequestedModel()`, `GetModel()`, `GetId()`, `GetFingerprint()`, `GetRequestBody()`,
`GetResponseBody()`. No header value is written. A header that is no credential is named among the model's
settings with a salted hash of its value, so a replay through another value stops; a credential's header is
left out. The request and reply texts are kept only while a log
records. These members describe a call; a replay does not compare them.

**A replay compares the credentials.** A call is recorded with a salted one-way fingerprint of the key the
program gave, of the credential headers, and of the credentials in the address and in the URLs of the
request (a pre-signed image link, an MCP server's address); the credentials themselves are not in the log.
A replay made with other ones stops with `model call 1: the credentials it is asked with, or those in an
address of the request, differ from the recording`. A replay needs no key: with none given, the key is
not compared, and the credential headers and the address's credentials still are. A key read from the
environment or a key file, and a log of an earlier version, are not compared either. `SetCheckSettings(false)` turns the comparison off.

A tape written by `AgentTape` (version 2, 2026.12.1 before this change) loads and replays unchanged; saved
again, it is written as version 3, a key that an early tape holds in a model's address is struck as a
log strikes it, and header values it holds as given are written as their hashes.

What a log covers, and what it does not:

- A clock, a random number or a file that your own code reads **outside a tool** goes through
  `log->Keep("name", value)`, which records the value and gives it back on replay.
- A cancel or a passed deadline is replayed at the same step, taken from the log and not from the clock.
  A live cancel, or an `AgentScope` with nothing left, does not keep a replay from starting. Step, call and
  token budgets are counted again. A run that a scope refused while recording, for want of a
  limit or after a cancel, is on the log too, and replays as refused.
- The model and its settings are compared: the provider, the model's name, the address asked, the token
  limit and the temperature, as the model's `GetSettings()` gives them (a method of `AiModel`; a
  model of your own that returns `Nil` from it is known by its `GetName()` alone). A replay with another
  model or setting stops with `replay_mismatch` and says both. `log->SetCheckSettings(false)` turns the
  comparison off, for a log that is replayed with a stand-in model.
- Keys and key-shaped text are taken out before they are recorded. Each is replaced with a mark of its
  own: `[REDACTED:` and sixteen digits of a hash of the key and of a random salt the log keeps, so the
  same key has the same mark all through one log, and another key, or another log, has another.
- A model's answer (its text, tool calls, raw form and pieces, and the body as it came) is written as your
  program got it, so a replay gives the same words and arguments. A stand-in key of under 8 characters (`ollama`) and a value
  only guessed to be a secret (a hosted tool's header under a name of your own, an address parameter
  such as `?author=`) are therefore in the file where an answer says them; what you asked is masked of
  them. A key of 8 characters or more, one given to `Redactor->Add` and key-shaped text are marked in an
  answer too, and **that call can't be replayed** (`model call 1: the reply held a secret or key-shaped
  text, ...`), whole, streamed, typed or in an agent's run: a replay never hands back a mark in place of
  what the model said. The live call is not changed, and the same in what you asked stops nothing. Neither
  does a mark in the body alone (`GetResponseBody`), which a replay hands back with it.
- The marks are made of the keys, and the salt is in the log. Someone who has the log can try
  candidates for a key against a mark (2,049 SHA-256 steps a try), which finds a short or guessable key.
  A log also holds your prompts and tool results. Keep the file as private as those: `Save` makes it
  readable by its owner alone.
- A model's answer is masked for what is known: registered keys, text shaped like a key and credentials in
  links. A short plain word after `Bearer` ("use Bearer authentication") is prose there, not a token. A label in it is the model's own words: a line `Cookie: chocolate chip`, or a member named
  `password` in a typed answer or a tool call's arguments, is kept and replayed. The rules below about
  header lines and member names are for what you ask, for headers and for errors. So a value you sent under
  such a name (`{"password":"..."}` in a prompt or a tool's result) is masked there, and is in the file if
  the model repeats it in its answer: give a secret that must never be written to `Redactor->Add`.
- What is taken out: a registered key wherever it is written, also in base64 (either alphabet, at any
  place in a longer base64 text such as the `user:password` of a `Basic` header), percent-encoded once or
  twice, and spelled with JSON escapes, in JSON that a string holds too; a registered key of under 8
  characters where it stands alone, with no letter or digit against it; text shaped like a key (`sk-...`,
  `AIza...`, the token after `Bearer`); the whole value of a header line named `Authorization`,
  `Proxy-Authorization`, `Cookie`, `Set-Cookie`, `X-Api-Key` or `Api-Key`, whatever its scheme; and the
  whole value, a number too, of a JSON member whose name says it holds a credential: those header names,
  and a name whose last word is `auth`, `oauth`, `bearer`, `passwd`, `cookie` or starts with `credential`,
  or ends in `token`, `secret`, `password`, `authorization` or `apikey`, or is `key` after `api`,
  `secret`, `private`, `access`, `subscription`, `auth`, `functions`, `app`, `client` or `master`, or is
  `header`, `value` or `string` after `authorization` or `cookie` (`access_token`, `clientSecret`,
  `session_cookie`, `cookie_value`, `x-api-key`; not `max_tokens`, `token_type`, `session_name` or
  `authorization_status`). Four names of a paging cursor are saved as written:
  `page_token`, `next_page_token`, `sync_token` and `continuation_token`, whatever their case, `_` and `-`
  (`pageToken` too), though a registered key or key-shaped text under one is still taken out. So is the
  `token` of a log probability. A reply that held a key under a cursor's name can't be replayed; the same
  in what you send does not stop a replay.
- A key of 4 to 7 characters is four or five characters of base64, which a long base64 text (an image,
  say) can hold by chance; that stretch of base64 is then masked too. Register the longest form of a key
  you have. A key with characters outside ASCII is not looked for in percent-encoding.
- A credential in a link is taken out too, registered or not: the user and password before the host, and the
  value of a query or fragment parameter named for one, wherever the link is written: a prompt, a tool's
  result or arguments, an embedding input, a reply, an error. A name counts when it is `code`, `sig`, `pwd`
  or `auth`, or ends in `key`, `keyid`, `token`, `secret`, `password`, `passwd`, `signature`, `credential`,
  `credentials` or `authorization`, whatever its case, `_` and `-` (`api_key`, `access_token`,
  `X-Amz-Signature`); `author`, `keyword`, `max_tokens` and `tokenizer` do not. The rule goes by the name
  alone, so `?pageToken=` and `?key=YOUR_API_KEY` are taken for one. The addresses of images, files and MCP
  servers in a request follow the same rule, and there the value is written `[redacted]`. A model's own
  address is struck by a wider rule: a name that only holds `key`, `token`, `auth` and the like counts.
  A link with no scheme (`//host/x?sig=...`) counts, and so does one percent-encoded inside another,
  which is struck whole.
  In the text you send, each value gets a mark of its own, so the call replays and a prompt with another
  token is another prompt. A reply that held one is not the reply any more once it is taken out: **that call can't be
  replayed** (`model call 1: the reply held a credential in a link, ...`), and neither can an embedding call
  whose error held one. The live call is not changed. A value kept with `log->Keep` is masked in the same
  way: the program gets its value back while recording, and a replay hands back the marks.
- The value of a header you set, of 8 characters or more, is marked where the server says it back in an
  answer or an error, and that call can't be replayed. Standard headers that hold no secret (`Accept`,
  `User-Agent` and the like) and shorter values are left as they are.
- What a call sends as a credential in its body (a hosted tool's token or header, a value under a
  name whose last word is a credential's) is found in that call's record as a registered key is, and not in
  any other call's.
  A replay works it out from the request, so it needs nothing registered.
- What can't be found is a key that is cut in pieces which are written in different values (half in one
  argument and half in another), or changed in a way of the server's own (reversed, encrypted, hashed).
  Nothing in such text says a key is there, so it can't be refused either.
- A registered key of one to three characters is masked like any short key, where it stands alone. One
  that is a single letter of a JSON escape (`n`, `t`) is met in every line end the log writes, which
  leaves the run recorded but not replayed, as described below.
- `Save` writes the text to a new file beside the one named, which only its owner can read (mode 0600;
  on Windows an access list for the owner and SYSTEM, inheriting nothing), and that file then takes the
  place of the one named in one step. A save that fails returns false, leaves the old file as it was, and
  `GetSaveError()` says why. Windows does not replace a file that another program has open, so `Save`
  tries the move again for about a second before it gives up. `Save` deletes nothing: when the finished file
  can't be renamed over the
  one named, it is left beside it, readable by its owner alone, and the message gives its name. A path that is a symbolic link or a directory is
  refused.
- The text is written with `File->WritePrivate`, through the file that was made and checked and never by
  opening its name again, so it cannot be steered into a link or another file that someone put under
  the name. In a directory that other users can write, one of them can still swap the finished file's
  name before it is moved, and then their file takes the place of the one named: the log is lost but
  not read, and they could have replaced the file named at any time. Keep logs in a directory that
  only you can write.
- A log can't be saved where a file can't be kept to its owner: on FAT32 or exFAT, on a Windows drive
  seen from WSL without metadata, on some network shares and FUSE mounts, or in a directory whose new
  files inherit an access list entry for another user. `File->WritePrivate` reads the
  new file's protection back and fails when it is not there, so `Save` returns false with the reason and
  the old log stays; on Linux and macOS an empty file is left beside it, and the message names it. There is no setting to save anyway: save to a disk that keeps permissions.
- `Load` reads a file only when it is no symbolic link and no larger than `AiLog->MaxBytes()` (256
  MiB), which is checked before anything is read; `Load(path, max_bytes, follow_links)` takes a limit of
  your own and can be told to read through a link.
- A log ends with a line that counts its events and gives the SHA-256 of all lines before it. A log
  that is cut short, also exactly at the end of a run, that has an event added, removed, moved or
  changed, that gives a member twice anywhere (however the name is spelled), that is nested more than 64
  deep or holds more than `AiLog->MaxEvents()` events (1,000,000) is not read: `Load` and `Parse`
  return `Nil`, and `LoadProblem(path)` and `Problem(text)` say why. The checksum catches damage, not
  forgery: it is not keyed.
- A model's own changes to the conversation, such as rewriting the system prompt as it answers, are
  not on the log, so a replay keeps what it had.
- A tool or approver that changes the arguments of a call other than its own can't be replayed: the
  replay ends as `replay_mismatch` and says so.
- What a tool or approver did to a call's arguments comes back as their values. Which objects inside
  them are the same ones is restored only for a member written or replaced in place; code that holds a
  nested object across a tool call, after it was moved or shared, may read something else in a replay.
- A log that was edited by hand so that a member is `null`, or of another kind than the recorder writes,
  stops the replay with `replay_mismatch`, and `GetMismatch()` names the event and the member
  (`event 3 of the recording is damaged: 'calls[1]' is null`).
- `Load` and `Parse` return `Nil` for a log that can't be read. Check for it: `SetLog(Nil)` removes
  the log, so the agent would call the real model and run real tools.
- `Keep` records nothing during a tool call or from a trace sink; a replay that reaches such a call
  ends as `replay_mismatch`.
- The check compares what was not taken out as it is written, and each key by its mark. So a request
  with another key where a key was does not replay, and neither does one with the text `[REDACTED]` or a
  made-up mark there. The one text that replays in a key's place is that key's own mark from that log:
  a replay hands your program the mark where the recording handed it the key, and what the program builds
  from it (the next prompt, a schema) has to compare as it did. A key spelled another way (with a JSON
  escape, say) has another mark. A secret you register with `Redactor->Add` has to be registered for the
  replay too.
- A number that is a key is recorded as a number, and comes back as one: `-0e-15` and 32 digits for the
  key's mark, a zero no one writes, with two more digits for each character beside the key (`-0e-0915...`
  for a 9 in front of it). So a number
  that is a key never compares equal to a string, whatever the string says. Nor to a number of your own
  or the model's that is written that way: such a number is recorded with `16` put in (`-0e-1615`), which
  no masked number starts with. The value a replay hands back is known by which object it is, so pass that
  on as it is (into a schema, say) and it compares as the key did; write it out as text and parse it again,
  and it is a number of your own, which stops the replay with `replay_mismatch`.
- A registered key can also turn up among the digits of an embedding's vector or token count (a short
  numeric one on its own after a decimal point, say). A masked vector value would replay as another number,
  so the vectors are not written and that embedding call can't be replayed: the replay fails with `CONFIG`
  and says why.
- Two member names that mask alike are told apart by a number in the mark: the second is recorded as
  `[REDACTED#2]`, the third as `[REDACTED#3]`, in the order of the names. A name that spells such a mark
  itself is recorded with `#0#` in it (`[REDACTED#2]` as `[REDACTED#0#2]`, and `[REDACTED#0#2]` as
  `[REDACTED#0#0#2]`), which no numbered mark has, so it is never taken for one of the alike names. As with
  a number, an object a replay hands back is known by which object it is, and keeps its recorded names when
  it is passed on; copy its members into an object of your own and a name like `[REDACTED#2]` is a name you
  wrote, which stops the replay.
- So no two schemas, sets of arguments or prompts are recorded as the same text. Where masking can't
  keep that promise, the run is recorded but not replayed, and a replay of it stops with `replay_mismatch`: a text escaped too many
  times over to look through, JSON in a string whose masked form does not line up with how it was spelled,
  and a registered key that spells what masking itself writes (`#0#2]...`, `-0e-0915`) or that reaches across
  a name and its value.
- Text beside a mask is compared as it is written, escapes included (`\u0021` is not `!`).
- One log serves one agent at a time, and records that agent only on the thread that runs it. An agent run from
  inside a tool is replaced by that tool's recorded result. Two logs share nothing: what one of them
  could not mask leaves the other's runs as they are.
- What a replay says differs (`GetMismatch()`, the result's error) has registered keys taken out, as
  every error of a model has.

`agent_replay_test`, `agent_tape_safety_test` and `ai_log_test` in the regression suite cover these cases.

### Local models with Ollama

`OllamaModel` runs the same loop on a model served by [Ollama](https://ollama.com): no API key, and no data
leaves the machine. **Requires a local Ollama server** with a model that supports tool calls
(`ollama pull qwen3:8b`); it listens on `http://localhost:11434`, and `SetEndpoint(AiEndpoint->New("http://host:11434"))`
points the backend at another machine. This program hands an `@tool` function to the model through `McpAgentTools`
(`programs/examples/guides/agent_local.obs`, compiled with `-lib gen_collect,json,net,net_server,cipher,misc,mcp,agent,ai_api,llm_util,regex,mcp_agent`):

```ruby
use API.MCP, API.Agent, API.AI, Collection;

class LocalAgent {
  #~
  Add two integers.
  @tool
  @readonly
  ~#
  function : Add(a : Int, b : Int) ~ Int {
    return a + b;
  }

  function : Main(args : String[]) ~ Nil {
    server := McpService->New("local", "1.0.0");
    LocalAgent->McpTools(server);
    client := McpClient->InProcess(server);
    client->Initialize("local-client", "1.0");
    registry := ToolRegistry->New();
    McpAgentTools->AddAll(registry, client);

    agent := Agent->New(OllamaModel->New("qwen3:8b"), registry);
    agent->SetBudget(AgentBudget->New()->SetMaxSteps(6)->SetMaxWallMs(120000));
    result := agent->Run("What is 17 plus 25? Use the add tool.");
    if(result->IsCompleted()) {
      "answer: {$(result->GetText())}"->PrintLine();
    }
    else {
      "run ended ({$(result->GetStopReason())}): {$(result->GetError())}"->PrintLine();
    };
  }
}
```

```
answer: The sum of 17 and 25 is **42**.
```

The answer's wording varies from run to run; the call `add({"a":17,"b":25})` does not. Set a budget: a small local
model can loop, and the wall-clock limit is what ends it. Without a server the run fails with the HTTP error in
`result->GetError()`.

---

## Model Context Protocol (API.MCP)

`API.MCP` is a pure-Objeck implementation of the [Model Context Protocol](https://modelcontextprotocol.io). A **server** offers tools, resources and prompts that an MCP client (Claude Desktop, Claude Code, or this library's own client) can discover with the `tools/list`, `resources/list` and `prompts/list` requests and then call; a **client** does the same against another program; and a **bridge** hands a connected server's tools to the Anthropic, OpenAI and Gemini clients. Compile with `-lib mcp` plus the libraries it links:

```
obc -src server.obs -lib gen_collect,json,net,net_server,cipher,misc,mcp -dest server.obe
```

The protocol revision is **2025-11-25** (a client asking for 2025-06-18, 2025-03-26 or 2024-11-05 is answered with that revision). The newer stateless 2026-07-28 revision is not implemented.

| | |
|---|---|
| Transports | stdio (newline-delimited JSON-RPC 2.0) and streamable HTTP; the client also reaches a server in the same process, or a server program started once per request |
| Server methods | `initialize`, `ping`, `tools/list`, `tools/call`, `resources/list`, `resources/templates/list`, `resources/read`, `prompts/list`, `prompts/get`, cancellation, and progress notifications (sent) |
| Not implemented | `logging/setLevel`, `completion/complete`, `resources/subscribe`, `list_changed` notifications, pagination, sampling, roots, elicitation, tasks, OAuth for HTTP, resumable streams, JSON-RPC batches |

### A server over stdio

A tool is a name, a description, the JSON Schema of its input and a function that takes a `McpCall` and returns a `McpToolResult`. `ServeStdio()` reads one message per line from standard input and writes one reply per line to standard output until the input ends:

```ruby
use API.MCP;

class Greeter {
  function : Main(args : String[]) ~ Nil {
    server := McpService->New("greeter", "1.0.0");
    server->AddTool("greet", "Greet a person by name",
      "{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\"}},\"required\":[\"name\"]}",
      Func2Ref->New(Greeter->Greet(McpCall) ~ McpToolResult)<McpCall, McpToolResult>);
    server->ServeStdio();
  }

  function : Greet(call : McpCall) ~ McpToolResult {
    name := call->GetString("name");
    return McpToolResult->Text("Hello, {$name}!");
  }
}
```

Fed an `initialize` request, the `initialized` notification, a `tools/list` and a `tools/call`, it printed (the notification gets no reply):

```
{"id":1,"jsonrpc":"2.0","result":{"capabilities":{"tools":{"listChanged":false}},"protocolVersion":"2025-11-25","serverInfo":{"name":"greeter","version":"1.0.0"}}}
{"id":2,"jsonrpc":"2.0","result":{"tools":[{"description":"Greet a person by name","inputSchema":{"properties":{"name":{"type":"string"}},"required":["name"],"type":"object"},"name":"greet"}]}}
{"id":3,"jsonrpc":"2.0","result":{"content":[{"text":"Hello, Ada!","type":"text"}],"isError":false}}
```

Nothing but protocol may reach standard output while the server runs; log with `ErrorLine()`. Resources and prompts are added the same way (`AddResource`, `AddPrompt`); a resource URI containing `{` is a template. A handler can poll `call->IsCancelled()` and send `call->ReportProgress(progress, total, message)`.

A tool that fails is not a protocol error: a handler that returns `McpToolResult->Error("...")`, raises, returns `Nil` or gets arguments that miss the schema's `required` names or `type`s produces a normal reply with `isError` true, so the model can read it and retry. Protocol errors (`-32700` parse, `-32600` invalid request, `-32601` unknown method, `-32602` bad parameters, `-32002` resource not found) are for malformed requests.

### A client

`McpClient` initializes a connection, lists and calls tools, reads resources and gets prompts. A refused request returns `Nil` (or `false`) and `GetError()` and `GetErrorCode()` say why; a tool that ran and failed is a result whose `IsError()` is true:

```ruby
use API.MCP, Collection, Data.JSON;

class Tour {
  function : Main(args : String[]) ~ Nil {
    server := McpService->New("tour", "1.0.0");
    server->AddTool("add", "Add two integers",
      "{\"type\":\"object\",\"properties\":{\"a\":{\"type\":\"integer\"},\"b\":{\"type\":\"integer\"}},\"required\":[\"a\",\"b\"]}",
      Func2Ref->New(Tour->Add(McpCall) ~ McpToolResult)<McpCall, McpToolResult>);
    server->AddResource(McpResource->New("notes://readme", "readme", "The readme", "text/plain", "Hello from a resource"));

    # a client of a server in the same process
    client := McpClient->InProcess(server);
    if(client->Initialize("tour-client", "1.0")) {
      "server: {$client->GetServerName()} {$client->GetServerVersion()}, revision {$client->GetProtocolVersion()}"->PrintLine();

      tools := client->ListTools();
      each(tool in tools) {
        "tool: {$tool->GetName()} - {$tool->GetDescription()}"->PrintLine();
      };

      result := client->CallTool("add", "{\"a\":2,\"b\":3}");
      "add(2, 3) = {$result->GetText()}"->PrintLine();

      # a tool that ran and failed is a result; a request the server refuses is Nil with a reason
      missing := client->CallTool("add", "{\"a\":2}");
      if(missing->IsError()) {
        "add(2) failed: {$missing->GetText()}"->PrintLine();
      };
      if(client->CallTool("nope", "{}") = Nil) {
        "nope: {$client->GetError()} (code {$client->GetErrorCode()})"->PrintLine();
      };

      contents := client->ReadResource("notes://readme");
      "resource: {$contents->Get(0)->GetText()}"->PrintLine();
    };
  }

  function : Add(call : McpCall) ~ McpToolResult {
    sum := call->GetInt("a", 0) + call->GetInt("b", 0);
    return McpToolResult->Text("{$sum}");
  }
}
```

```
server: tour 1.0.0, revision 2025-11-25
tool: add - Add two integers
add(2, 3) = 5
add(2) failed: Invalid arguments for add: missing required argument 'b'
nope: Unknown tool: nope (code -32602)
resource: Hello from a resource
```

A client reaches a server through a transport: `McpClient->Http(url)` (streamable HTTP), `McpClient->InProcess(service)`, `McpClient->Command(command)` (a server program started by the shell **once per request**, so only for servers whose tools do not depend on earlier requests; the runtime has no process with pipes) or `McpClient->New(transport)` for your own `McpTransport`.

### Serving over HTTP

`server->ServeHttp(8080)` listens on `127.0.0.1` (port 0 takes a free port, `GetBoundPort()` says which; `ServeHttp("", 8080)` listens on every interface). The server issues an `Mcp-Session-Id`, refuses a browser `Origin` that is not loopback unless you add it with `AllowOrigin`, and answers every `POST` with JSON. Limits: there is no authorization, so keep the loopback address unless something in front of it authenticates; replies are never an event stream, so progress notifications are dropped (cancellation works); sessions live in memory and never expire; only one HTTP server runs in a process.

### Using a server from Claude Desktop and Claude Code

`programs/examples/mcp_server_demo.obs` is a server with a calculator and two read-only file tools restricted to one directory. Claude Desktop reads `claude_desktop_config.json`; Claude Code reads `.mcp.json` in the project or `~/.claude.json`. The entry has the same shape in both:

```json
{
  "mcpServers": {
    "objeck-demo": {
      "command": "/opt/objeck/bin/obr",
      "args": ["/opt/objeck/examples/mcp_server_demo.obe", "/home/me/shared"],
      "env": { "OBJECK_LIB_PATH": "/opt/objeck/lib" }
    }
  }
}
```

**Verified with Claude Code, not with Claude Desktop.** On 2026-11-24 Claude Code 2.1.323 connected to `mcp_server_demo.obs` over stdio on Windows x64, negotiated revision 2025-11-25, listed the tools, called `calculate` for `17 + 25` and got `42`. A tool error (`1/0`) and a call missing a required argument both came back as error results with a clear message, and the server stayed up. Not tried: Claude Desktop, the HTTP transport, resources and prompts calls from a real client, Linux and macOS. The server is also tested against a scripted client that speaks the specification's messages.

### Giving a server's tools to Claude, OpenAI and Gemini

`McpToolBridge->New(client)` lists a connected server's tools: `GetTools()` gives each tool's name, description and input schema, which `AiToolSpec->New` takes as they are, and `Run(name, input)` runs the call a model asked for and returns the text to give back (`"error: ..."` for a tool that failed). With Claude:

```ruby
use API.MCP, API.AI, Collection, Data.JSON;

# compile with -lib gen_collect,json,net,net_server,cipher,misc,mcp,ai_api,llm_util,regex
class AskWithTools {
  function : Main(args : String[]) ~ Nil {
    client := McpClient->Http("http://127.0.0.1:8080/mcp");
    client->Initialize("agent", "1.0");
    bridge := McpToolBridge->New(client);

    chat := AiChat->New(AnthropicModel->New("claude-sonnet-5-5", Nil));
    tools := bridge->GetTools();
    each(i : tools) {
      tool := tools->Get(i);
      chat->AddTool(AiToolSpec->New(tool->GetName(), tool->GetDescription(), tool->GetInputSchema()));
    };

    reply := chat->Send("What is (2 + 3) * 4? Use the calculator.");
    while(reply->IsOk() & reply->HasToolCalls()) {
      calls := reply->GetToolCalls();
      each(i : calls) {
        call := calls->Get(i);
        text := bridge->Run(call->GetName(), call->GetArguments());
        chat->AddToolResult(call->GetId(), call->GetName(), text, text->StartsWith("error: "));
      };
      reply := chat->Send();
    };
    reply->GetText()->PrintLine();
  }
}
```

An agent does this loop itself: `McpAgentTools` (library `mcp_agent`) makes agent tools of a server's.

The bridge is tested against a local server (`mcp_core_test`). On 2026-11-25 the Claude and OpenAI hand-offs were run live. A program connected to the demo server over HTTP, passed the bridge's tools to the model, the model called `calculate` with `17 + 25`, `bridge->Run` returned `42`, and the model answered `42` in two turns. Claude: `claude-haiku-5-5`, `claude-sonnet-5-5`, `claude-opus-5-5` and `claude-fable-5-2` through the `anthropic` library of that time (the same 1,404 input and 55 output tokens each time); the MCP `inputSchema` went to the API unchanged. `AnthropicModel` has not been run live. OpenAI: `gpt-4.1-mini`, `gpt-5.4-mini` and `gpt-5.5` through the Chat Completions calls of the `openai` library of that time. Two OpenAI models could not take part: `gpt-5.3-codex` is served only by the Responses API, and `gpt-5.6-sol` rejects function tools on Chat Completions unless reasoning is off. `OpenAIModel` and `OpenAIChatModel` have not been run live. The Gemini hand-off was not run live.

### Limits

- The JSON parser is lenient: a malformed message inside well-placed braces can be accepted.
- Tool input is validated for `required` names and each property's `type` only; `enum`, `minimum`, patterns, nested objects and `$ref` are not checked.
- Each `tools/call` takes a thread of its own, with no cap.
- Standard input is read a byte at a time, which makes a line of any length work and is slow for very large messages.
- A stdio server ends when its input does; there is no `shutdown`. It ends too when its input cannot be read, and says so on standard error.

**A function is a tool.** A line that starts with `@tool` in a function's doc comment makes it an MCP tool: the compiler derives the name, the description, the JSON Schema (from the parameter types, defaults and `@param` lines), the `@readonly`/`@destructive` hints and the code that reads the typed arguments, and writes `Class->McpTools(server)` (see [MCP](ai_sections/mcp.md) for the rules and the limits). `@resource <uri>` (a fixed URI or a template such as `weather://{city}`, read into the function's parameters) and `@prompt` make resources and prompts the same way, and `McpTools` registers all three. **Declaring tools from types, typed clients, agents.** `McpToolSpec` derives a tool's JSON Schema from the Objeck types you name (`->Add("a", "Int", "first")->AddOptional("units", "enum(metric,imperial)", Nil)->ReadOnly()->AddTo(server, handler)`), sets the `readOnlyHint`/`destructiveHint` annotations, and its schema equals the hand-written one of every tool in the repository's servers (`mcp_declare_test`). `tools/mcp/mcp_stubs.obs` (`McpStubGenerator`) reads a server's `tools/list` and writes a typed client class, so `weather->Forecast("Denver", 3)` is checked by the compiler and a failed call is `Nil` with `GetError()`. The library `mcp_agent` (`McpAgentTools->FromSpec`, `AddAll`) hands a declared function or a server's tools to `API.Agent`, whose approval rules read the hints: a destructive tool always asks, and `Agent->SetApproveUnlessReadOnly(true)` asks about everything not known to be read-only. Details, the type mapping table and the tests are in [MCP](ai_sections/mcp.md); the design and what needs compiler support are in `docs/design/MCP_FIRST_CLASS.md`.

Tests: `mcp_core_test` in the regression suite (every method, version negotiation, the error codes, failing tools, cancellation, the bridge, and the client over HTTP on loopback) and `mcp_stdio_test.py`, a scripted Python client that drives a server process over stdio.

---

## Retrieval-augmented generation (System.ML.Rag)

Full reference: [ai_sections/rag.md](ai_sections/rag.md).

RAG answers from your documents instead of from what a model was trained on: split the documents into chunks, embed them, keep the vectors in an index, and for each question retrieve the closest chunks, put them in the prompt as numbered sources, and ask the model to cite them. The kit is glue over parts that already exist: `VectorIndex` (see [Local vector search](#local-vector-search-systemmlvectorsearch)), the embedders and the chat clients.

| Library | Holds | `-lib` |
|---|---|---|
| `rag` | the chunker, an offline toy embedder (an `AiEmbedder`) and stand-in model (an `AiModel`), `RagIndex`, the prompt builder, `RagAnswer`, `RagPipeline` | `rag,ml_vector,@ai_api` |
| `rag_adapters` (**Experimental: API may change**) | embedders over BERT and the CLIP image tower, which run in the program | `@rag` |

The models and embedders are those of [`API.AI`](#requests-and-replies-apiai). Nothing in either library ends the program on bad input or a failed call: each call returns its result (`RagAdded`, `RagRetrieved`, `RagAnswer`, `AiStatus`), with `IsOk()`, `GetError()` and `GetKind()`.

`RagHashEmbedder` (hashed bag of words) and `RagStubGenerator` (answers with the sentence of source [1] that shares the most words with the question, and cites it) need no key, model or network, so a whole pipeline runs anywhere:

```ruby
use System.ML.Rag;

class Quickstart {
  function : Main(args : String[]) ~ Nil {
    pipeline := RagPipeline->New(RagHashEmbedder->New(512), RagStubGenerator->New());
    pipeline->AddText("faq.txt", "Objeck is an object-oriented language. It compiles to bytecode.\n\nThe virtual machine has a generational garbage collector.");
    pipeline->AddText("net.txt", "The net library speaks HTTP and TLS.");

    answer := pipeline->Answer("What kind of garbage collector is there?");
    answer->GetText()->PrintLine();

    source := answer->GetCitedSources()->Get(0)->GetChunk();
    "from {$source->GetSource()} at offset {$source->GetOffset()}"->PrintLine();
  }
}
```

```
The virtual machine has a generational garbage collector. [1]
from faq.txt at offset 0
```

The toy embedder matches shared words, not meaning, so it demonstrates the plumbing. For real retrieval swap in a real embedder; nothing else changes.

- **Chunking.** `RagChunker->New(size, overlap, mode)` cuts text into `RagChunk` pieces with an id, source name, character offset and text. The modes (`RagSplit`) are `SIZE`, `PARAGRAPH` and `SENTENCE`.
- **The index.** `RagIndex` is a `VectorIndex` that also remembers each chunk, so `Search` returns `RagMatch` objects (chunk, score, rank). `Store(file)` writes vectors and chunks to one file and `RagIndex->Load(file)` returns `Nil` for a missing, damaged or foreign file; `pipeline->SetIndex(index)` carries on from a loaded one.
- **Prompt and answer.** `RagPromptBuilder` asks the model to answer only from the numbered sources and cite them as `[n]`. `RagAnswer` has `IsOk()`, `GetText()`, `GetSources()`, `GetPrompt()`, `GetReply()` (the model's reply) and `GetCitations()`, which reads the `[n]` markers out of the text. With nothing retrieved the model is not called and the answer is the no-answer text.
- **The pipeline.** `AddText(source, text)` (adding a source again replaces its chunks), `Retrieve(question)`, `Answer(question)`, `SetTopK`, `SetMinScore`, `SetChunker`, `SetPromptBuilder`.

**Plugging in models.** An embedder is any `AiEmbedder` (`OllamaEmbedder`, `OpenAIEmbedder`, `GeminiEmbedder`, or your own) and the model is any `AiModel`, so keys, addresses (`SetEndpoint`), retries and `AiLog` record and replay are theirs. Questions and chunks must be embedded by the same model. With a local Ollama server (compile with `-lib "rag,ml_vector,@ai_api"`):

```ruby
use System.ML.Rag;
use API.AI;

class Real {
  function : Main(args : String[]) ~ Nil {
    pipeline := RagPipeline->New(OllamaEmbedder->New("nomic-embed-text"), OllamaModel->New("llama3.2"));
    added := pipeline->AddText("notes.txt", "The build takes six minutes.");
    if(<>added->IsOk()) {
      added->GetError()->PrintLine();
      return;
    };

    answer := pipeline->Answer("How long does the build take?");
    if(answer->IsOk()) {
      answer->GetText()->PrintLine();
    }
    else {
      answer->GetError()->PrintLine();
    };
  }
}
```

With no Ollama server this prints `embedder: no response from the Ollama server at http://localhost:11434` and ends.

**Models that run in the program (Experimental: API may change).** `RagBertEmbedder->New(bert, name)` and `RagClipImageEmbedder->New(clip, name)` (the "text" is an image path, so a search is by example image) are `AiEmbedder`s over a `BertEmbedder` and a `ClipEncoder`; compile with `-lib "@rag"`. The name is what a recording keeps for the model, and for CLIP a recording holds a digest of each image file, so a changed picture does not get another's vector.

**Limits.**

- Retrieval is only as good as the embedder.
- Citations are asked for, not enforced: a model may cite nothing, cite wrongly, or answer from what it knows, and the kit does not check that a claim is supported by its source.
- The index is exact and in memory (`SetThreads` parallelizes the scan of a large one); it is not a hosted vector store.
- There is no check that the embedder asking a question is the one that built a loaded index, only that the dimensions agree.
- A `RagIndex`, `RagChunker` or `RagPipeline` is for one thread at a time.
- A pipeline asks the model one prompt with no history, and does not stream.
- `AddText` sends the embedder `SetBatchSize` chunks at a time (16). A failure part way leaves the batches before it in the index; `RagAdded->GetCount()` says how many.
- A pipeline does not set the embedding task (`QUERY` or `DOCUMENT`).

`programs/examples/rag_demo.obs` runs the whole offline pipeline, including saving and reloading an index. The tests are `rag_chunking_test`, `rag_index_test`, `rag_pipeline_test`, `rag_ollama_test` (against a fake server on loopback) and `rag_adapters_local_test` (tiny ONNX models); none needs a key, a downloaded model or a network, and none has been run against a live service.

---

## Actors and supervision (System.Actor)

`System.Actor` is the substrate for multi-agent programs: a running agent, a tool server or a worker is an **actor**, a thread with a private **mailbox** and a user object that handles one message at a time. Actors share no state; they send each other messages. When one fails, its **supervisor** restarts it by a stated policy, and when restarts come too fast the supervisor itself fails and its own supervisor decides what happens next. This is the Erlang/OTP model on the stock `Thread`, `ThreadMutex` and `Condition`, in Objeck with no VM change. Compile with `-lib gen_collect,concurrent,actor`. Agents as actors are a separate library, `actor_agents`, so `actor` links nothing heavy.

**The limit to know first.** An uncaught VM fault on any thread ends the whole process, so supervision recovers only from failures that surface as errors the actor can catch. The receive loop wraps `Init`, every `Handle` and `Terminate` in a `try`, and these become the exit reason `FAILED` instead of killing the program: a raised `Error`, divide by zero, index out of bounds, a `Nil` dereference, a bad cast, a failed `Runtime->Assert`, and unbounded recursion (the `--call-depth` limit). It cannot catch memory exhaustion, a crash in a native library or the VM, `Runtime->Exit` or a signal; those end every actor with the process. Actors isolate state and errors, not VM faults.

```ruby
use System.Actor;

class Counter implements ActorBehavior {
  @n : Int;

  New() {
  }

  method : public : Handle(me : Actor, mail : Mail) ~ Bool {
    if(mail->GetKind() = Mail->Kind->CALL) {
      mail->Answer(IntRef->New(@n));          # answer a question
    }
    else {
      @n += mail->GetPayload()->As(IntRef)->Get();
    };
    return true;                              # false ends the actor with the reason NORMAL
  }
}

class Demo {
  function : Main(args : String[]) ~ Nil {
    counter := Actor->New("counter", Counter->New())->Start();
    counter->Send(IntRef->New(2));
    counter->Send(IntRef->New(3));
    answer := counter->Call(Nil, 1000);       # waits up to 1000 ms
    answer->GetValue()->As(IntRef)->Get()->PrintLine();
    counter->Stop();
    counter->Join()->ToString()->PrintLine();

    # a bounded mailbox that refuses when full
    box := Mailbox->New(2, Mailbox->Policy->REJECT);
    box->Send("a");
    box->Send("b");
    box->Send("c")->PrintLine();              # FULL, printed as its number
    box->Receive(100)->As(String)->PrintLine();
  }
}
```

```
5
stopped
1
a
```

The behavior object's fields are the actor's state; only the actor's thread touches them, so they need no lock. A behavior that also implements `ActorLifecycle` gets `Init` (before the first message; raising fails the actor) and `Terminate`. A `Mail` has a kind: `DATA`, `CALL`, `DOWN` (a watched actor ended) or `EXIT` (a linked actor ended, delivered to an actor that traps exits).

| Piece | What it does |
|---|---|
| `Mailbox` | thread-safe FIFO, usable alone. Unbounded, or bounded with `BLOCK` (senders wait in arrival order, up to a timeout) or `REJECT`. `Send` returns `OK`, `FULL`, `TIMED_OUT`, `CLOSED` or `INVALID`; `Receive`, `Receive(timeout)`, `TryReceive`, `Close` (queued items stay receivable) |
| `Actor` | `Start`, `Send`, `Call`, `Stop` (graceful: the queue is drained), `Kill` (cooperative: queued mail is dropped), `Join` (an `ExitReason`: `NORMAL`, `STOPPED`, `FAILED` with the error, `KILLED`) |
| `Call(payload, timeout)` | a question with a correlation id: `OK` with the value, `TIMED_OUT`, `DEAD` or `FAILED`. A late answer is dropped and counted; a call to an actor that ends returns at once |
| `Monitor`, `Link` | `Monitor` puts a `DOWN` mail in a mailbox when the target ends; `Link` fails the partner with an abnormal end unless it called `SetTrapExits(true)` |
| `Supervisor`, `ChildSpec` | restarts children from a `BehaviorFactory`, so a restart begins with clean state |

**Supervisor policies.** Strategy: `ONE_FOR_ONE` (only that child restarts), `ONE_FOR_ALL` (the others stop, last started first, then all restart in order), `REST_FOR_ONE` (the children started after it, then it). Restart: `PERMANENT` (always), `TRANSIENT` (after `FAILED` or `KILLED`, not after a normal end), `TEMPORARY` (never). `Supervisor->New(name, strategy, max_restarts, period_seconds)`: more than `max_restarts` in the period fails the supervisor (the escalation: put it under a parent supervisor with `inner->AsFactory()`). Stopping a child sends `Stop`, waits its shutdown timeout, then `Kill`s it, then abandons it if it still has not ended (`GetAbandonedCount()`). `StartChild`, `TerminateChild`, `Children`, `GetChild` and `GetRestartCount` manage children while it runs; each returns after the supervisor has dealt with every child ending queued before it, which makes them a barrier in tests.

A handler that divides by zero fails its actor, and the supervisor starts a fresh one:

```ruby
use System.Actor;

class Flaky implements ActorBehavior {
  @starts : static : Int;
  @n : Int;

  New() {
    @starts += 1;
  }

  method : public : Handle(me : Actor, mail : Mail) ~ Bool {
    if(mail->GetKind() = Mail->Kind->CALL) {
      mail->Answer(IntRef->New(@n));
      return true;
    };
    value := mail->GetPayload()->As(IntRef)->Get();
    if(value = 0) {
      x := 1 / value;                         # divide by zero: the actor fails, the process does not
    };
    @n += value;
    return true;
  }

  function : GetStarts() ~ Int {
    return @starts;
  }
}

class FlakyFactory implements BehaviorFactory {
  New() {
  }

  method : public : Create() ~ ActorBehavior {
    return Flaky->New();
  }
}

class Demo {
  function : Main(args : String[]) ~ Nil {
    sup := Supervisor->New("team", SupervisorStrategy->Kind->ONE_FOR_ONE, 3, 10);   # 3 restarts per 10 s
    sup->AddChild(ChildSpec->New("flaky", FlakyFactory->New(), ChildSpec->Restart->PERMANENT, 1000));
    sup->Start();
    child := sup->GetChild("flaky");
    child->Send(IntRef->New(5));
    child->Send(IntRef->New(0));              # fails and is restarted
    sup->Children();                          # a barrier: returns after the restart
    "restarts: {$sup->GetRestartCount()}"->PrintLine();
    child := sup->GetChild("flaky");          # the old reference is dead after a restart
    child->Send(IntRef->New(7));
    child->Call(Nil, 1000)->GetValue()->As(IntRef)->Get()->PrintLine();
    "starts: {$Flaky->GetStarts()}"->PrintLine();
    sup->Stop();
    sup->Join()->ToString()->PrintLine();
  }
}
```

```
restarts: 1
7
starts: 2
stopped
```

The 5 sent before the failure is gone: the new incarnation answers 7, not 12.

**Agents as actors.** `actor_agents` (`-lib gen_collect,concurrent,actor,actor_agents,agent,ai_api,llm_util,regex,net,json,cipher,misc`) runs an `API.Agent` agent as an actor: `AgentActorFactory->New(builder, fail_on_error)` is the child factory and an `AgentBuilder` makes a fresh `Agent` for each start, so a restart begins a new conversation. A prompt is a `String` payload; a `Call` returns the `AgentResult`. With `fail_on_error` a run that does not complete is delivered and then fails the actor, so the supervisor restarts that agent and the others are untouched. An agent run is one blocking call: `Stop` waits for it and `Kill` cannot end it, so give agents a shutdown timeout that fits a model call and set a step limit and a tool timeout on the `Agent`. The library is blocked in the hosted playground (it links the model clients); `actor` is not.

**What is not guaranteed.**

- A blocked or looping handler cannot be interrupted. `Stop` and `Kill` are requests; a supervisor abandons such a child after the shutdown timeout and the thread leaks until the handler returns. There is no preemption, no per-handler time limit and no hang detection.
- Delivery is in-process, at most once and unacknowledged. A message to an actor that fails before handling it is lost (`GetDiscardedCount()`), `REJECT` loses mail by design, nothing is retried, and there is no ordering between different senders.
- A restart loses state, and mail queued for the failed incarnation is discarded.
- Two actors that `Call` each other (or one that calls itself) wait until the timeout.
- Every actor is an operating-system thread with a stack; thousands of actors are thousands of threads.
- Left out on purpose: a `DROP_OLDEST` policy, selective receive, a name registry, an `ActorSystem` convenience and a `TaskScope` tie.

Tests: `actor_mailbox_test`, `actor_mailbox_stress_test` (eight producers, one consumer), `actor_core_test`, `actor_supervisor_test` and `actor_agents_test`, with scripted handlers and latches, no network and no key. The two programs above were compiled and run for this guide; the `actor_agents` library was not run here (see `actor_agents_test`). Example: `programs/examples/actor_supervision_demo.obs`; the full reference is [ai_sections/actor.md](ai_sections/actor.md).

---

## Probabilistic programs (System.AI)

A *model* is a function that makes random choices and states what it saw. Asking the model a question runs it many times and reports what the choices were likely to have been, given what was seen. This is how a program reasons under uncertainty: a diagnosis from symptoms, the bias of a coin from its flips, the true value behind noisy readings.

```
use System.AI;

model Rain(p_rain : Float) ~ Bool {
	rain := sample Bernoulli(p_rain);           # it rains with probability p_rain
	chance := 0.4;
	if(rain) {
		chance := 0.01;                          # the sprinkler runs less often when it rains
	};
	sprinkler := sample Bernoulli(chance);
	observe rain | sprinkler;                   # the grass is wet: one of them happened
	return rain;
}

class Demo {
	function : Main(args : String[]) ~ Nil {
		posterior := infer Rain(0.2) using enumerate();
		posterior->Probability(true)->PrintLine();       # 0.384615 = 0.2 / 0.52
	}
}
```

Compile with `obc -src rain.obs -lib ai,gen_collect`. `programs/deploy/probabilistic_53.obs` is a longer example with its output, and the [Probabilistic programs page](site/probabilistic.md) has the design, with what each construct becomes.

### Writing a model

`model Name(parameters) ~ Type { statements }` declares a class `Name`. Its result type is a `Bool`, `Int`, `Float` or `String`: the values `infer` can count. Inside the body, and only there:

| written | meaning |
|---|---|
| `x := sample Dist(args);` | a random value, drawn from `Dist`. Each `sample` is a separate choice, also when it runs in a loop |
| `observe holds;` | the run counts only if `holds` is true. A run where it is false is discarded |
| `observe value ~ Dist(args);` | the run counts in proportion to how likely `Dist` makes `value`. This is how data enters a model |
| `return value;` | what this run found out. `infer` reports the distribution of these |

`sample` and `observe` are words only inside a model. Elsewhere `sample`, `observe`, `infer` and `model` remain ordinary names, and a model's body is otherwise ordinary Objeck: `if`, loops, calls, `return` from inside a loop, your own classes. The body runs thousands of times, so keep it free of side effects: printing, writing files or changing a field of another object would repeat that many times.

### Asking a question

`infer Name(arguments) using method(settings)` returns a `Posterior`. There is no default method, because the three answer different questions:

| method | what it does | use it when |
|---|---|---|
| `enumerate()` | follows every combination of choices; the answer is exact | every distribution is discrete and there are not too many paths. `enumerate(n)` stops with an error beyond `n` runs (default 1,000,000) |
| `importance(samples, seed)` | runs the model `samples` times and weighs each run by how likely its observations were | anything: continuous values, observed data, many choices |
| `rejection(samples, seed)` | keeps `samples` runs where every `observe holds;` held | the conditions are not rare. Cannot use `observe value ~ Dist` |

The seed makes a sampling run repeatable: the same model, count and seed give the same posterior. Every platform draws the same random stream; what is computed from it goes through the platform's own logarithm and exponential, so two platforms can differ in the last digits. A `Posterior` answers:

```
posterior->Probability(true);          # Probability(Bool), (Int) or (String): the type the model returns
posterior->Mean();                     # Mean, Variance, StdDev, Min, Max of a Bool, Int or Float result
posterior->Quantile(0.95);             # the value below which 95% of the probability lies
posterior->ProbabilityBetween(a, b);
posterior->Mode();                     # the most probable result
posterior->Outcomes();                 # every distinct result with its probability, most probable first;
                                       # GetLogProbability() is its logarithm, for a result too unlikely for a Float
posterior->LogProbability(true);       # the same for one result; LogProbabilityBetween(a, b) for a range;
                                       # ProbError if it is below -1.8e308, which no Float holds (the probability is 0)
posterior->LogVariance();              # LogStdDev() too: where the variance is below 5e-324 or past 1.8e308
posterior->GetEvidence();              # the probability (for continuous values, the density) of what was observed;
                                       # GetLogEvidence() is its logarithm, ProbError below -1.8e308
posterior->GetEffectiveSampleSize();   # how many independent samples the weights are worth
```

`GetEffectiveSampleSize` is how to tell an importance estimate is poor: far below `Size()` means the observations were unlikely under the model, and few runs carry the answer. Raise the number of runs, or reorder the model so the observed value is chosen first. A call can follow `infer` directly: `infer Rain(0.2) using enumerate()->Probability(true)`.

### Distributions

| class | arguments | draws | enumerate |
|---|---|---|---|
| `Bernoulli(p)` | chance of `true` | `Bool` | yes |
| `Categorical(weights)` | a `Float[]`, normalized for you | `Int`, the index | yes |
| `UniformInt(low, high)` | both included | `Int` | yes |
| `Binomial(n, p)` | trials up to 100,000 | `Int` | yes |
| `Poisson(rate)` | above 0, at most 700 | `Int` | no |
| `Uniform(low, high)` | `high` above `low` | `Float` | no |
| `Normal(mean, sd)` | `sd` above 0; both at most 1e300 in size | `Float` | no |
| `Exponential(rate)` | from 1e-300 to 1e300 | `Float` | no |
| `Beta(a, b)` | both from 1e-12 to 1e9 | `Float` | no |

`Poisson->LogProbParts(count)` and `Normal->LogProbParts(value)` return the log probability as two `Float`s, a high part and what it leaves, for the counts and distances at which one `Float` cannot tell two rates or means apart.

Arguments are checked when the distribution is made: a probability outside 0 to 1, a negative spread, or NaN raises `ProbError` naming the class and the value. Any class with `Draw(trace : ProbTrace, site : Int)` is a distribution you can `sample`, and one that also has `Observe(trace, site, value)` can follow `~` in an `observe`: wrap a library distribution, as `Skewed` does in `programs/regression/prob_model_syntax_test.obs`.

### What the compiler tells you

| mistake | message (the start of it) |
|---|---|
| no `~ Type` | `The model 'Coin' does not say what it returns` |
| a result that is not Bool, Int, Float or String | `The model 'Coin' returns identifier 'Vector'` |
| `sample` or `observe` outside a model | `'sample' is only meaningful in the body of a 'model'` |
| `infer` with no `using`, or an unknown method | `Expected 'using' after 'infer Coin(...)'`, `Unknown method 'magic' after 'using'` |
| the wrong number of settings | `'using importance' takes two settings`, `'using enumerate' takes no settings or the most runs allowed` |
| `observe 3;` | `'observe' needs a condition that is true or false` |
| `sample` with no distribution | `Expected a distribution after 'sample'` |
| a model body never closed | `The model 'Coin' is not closed: expected '}'` |

An error in a model's own text, a misspelled variable or a type that does not match, is reported at the line and column where you wrote it.

### Without the syntax

The syntax is a convenience over a library. `ProbModel->New(name, \(ProbTrace) ~ ProbValue : (t) => ...)` takes a function of a `ProbTrace`, which hands out choices (`Bernoulli->New(p)->Draw(t, site)`, with your own number for each site) and records observations (`t->Condition(holds)`, `Normal->New(m, s)->Observe(t, site, value)`); `Infer->Importance`, `Infer->Rejection` and `Infer->Enumerate` run it. Use it to build models from data at run time, which a `model` declaration, being fixed text, cannot. A run is stopped with a `ProbError` after 1,000,000 random draws or observations, so a loop that waits for an outcome that cannot be drawn (below about 2.3e-10, the generator's step) ends in an error and not a hang; `Infer->SetMaxDraws(n)` or a last `max_draws` argument of the three calls changes the limit. An `Int` and a `Float` result are different results even where they are the same number, a result that is NaN makes `Min`, `Max`, `Quantile`, `Mean` and `Variance` NaN, and a `String` result that is Nil is an error.

## Inference telemetry (System.Telemetry)

`System.Telemetry` is the measurement base for resource-aware inference: it times a call, keeps latency statistics per (model, device, batch, tag) in bounded memory, samples the resources around the call, estimates energy from sampled power, saves the result as a profile and answers `Predict` from it. It is pure Objeck, in its own library with no dependency on `onnx`: wrap your own session calls with it. Compile with `-lib telemetry,gen_collect,json` or `-lib "@telemetry"`. Every latency is in **milliseconds**, a `Float`.

```ruby
use System.Telemetry;

class Work {
  function : Spin() ~ Nil {
    sum := 0.0;
    for(i := 0; i < 20000; i += 1;) {
      sum += (i * 1.5)->Sqrt();
    };
  }

  function : Main(args : String[]) ~ Nil {
    for(i := 0; i < 40; i += 1;) {
      probe := Telemetry->Start("spin", "cpu", 8, "run");   # model, device, batch, phase tag
      Work->Spin();
      probe->Stop();                                        # elapsed milliseconds, recorded
    };

    store := Telemetry->Default()->GetStore();
    p := store->Predict("spin", "cpu", 8);
    if(p = Nil) {
      store->GetError()->PrintLine();
    }
    else {
      "count {$p->GetCount()}, exact {$p->IsExact()}, p50 <= p95: {$(p->GetP50() <= p->GetP95())}"->PrintLine();
    };

    # a batch never measured is a miss with the reason, not an interpolation
    if(store->Predict("spin", "cpu", 16) = Nil) {
      store->GetError()->PrintLine();
    };

    s := SeriesStats->New(0);                 # 0: no warm-up discard
    s->Add(2.0); s->Add(4.0); s->Add(4.0); s->Add(4.0); s->Add(5.0); s->Add(5.0); s->Add(7.0); s->Add(9.0);
    "n={$s->GetCount()} p50={$s->GetP50()}"->PrintLine();
  }
}
```

```
count 40, exact true, p50 <= p95: true
model 'spin' on 'cpu' has no profile at batch 16 (observed batches: 8)
n=8 p50=4.000000
```

**The clock.** Every duration comes from `System.Time.Timer`, the C++ `steady_clock`: monotonic, never jumping with the wall clock, with nanosecond ticks (the Windows tick is 100 ns). A latency is `GetElapsedTime() * 1000.0`. The runtime exposes no absolute nanosecond timestamp, so anything placed on a timeline (a sampler reading, the energy attributed to a call) uses `Telemetry->NowMs()`, at one millisecond resolution. An empty `Start` plus `Stop` measured 29 ns at the median on Linux (WSL2); `Telemetry->MeasureOverhead(n)` measures it on your machine. A handle that is never stopped records nothing, `Cancel()` drops a failed call, and `Telemetry->Time(model, device, batch, tag, fn)` times a function reference. The static calls share one process-wide recorder; make a `TimingRecorder->New()` to keep profiles apart (it is safe to share between threads).

**Statistics.** `SeriesStats` keeps the count, minimum, maximum, mean and sample standard deviation by Welford's update (a test checks a 1e9 offset), a warm-up discard (`SeriesStats->New(n)` drops the first n samples and nothing smarter: there is no steady-state detection) and a ring of the last 256 raw samples. Quantiles are nearest rank: the sample at rank `ceil(q * n)`, so p50 of 2 4 4 4 5 5 7 9 is 4 and a value never appears that was not observed. Up to 512 samples they are exact (`IsExact()`); beyond that `LatencySketch` answers, a log-bucketed histogram (the DDSketch construction) whose estimate is within a stated relative error of the order statistic, 1 percent by default with about 12 KB, whatever the count. The regression test measured the worst error against exact sorting at 0.99 percent on a bimodal set, 0.87 on lognormal, 0.66 on uniform, 0.65 over twelve decades and 0 on a constant, and fails if any quantile exceeds the bound; merging two sketches gives the sketch of the union. There are no confidence intervals: a p99 from 200 samples is the 198th value, a p99.9 needs at least 1,000 samples, and samples from one process are not independent, so compare configurations in the same process, interleaved.

**Resources.** `RuntimeSampler` reads the runtime's own `runtime.*` monitors (resident and peak memory, heap, CPU time and percent, threads, collector counts and pauses); `GpuSampler` runs `nvidia-smi` (an absent GPU is a graceful no-op: `IsAvailable()` is false and `GetError()` says why); `SamplerLoop` samples on its own thread, and once a second is enough because each GPU sample starts a process. `PowermetricsSampler` for Apple Silicon is the interface only and always unavailable: `powermetrics` needs root and no Apple hardware was used. `EnergyEstimator` integrates sampled power with the trapezoid rule, and **it is an estimate**: board power is itself a sensor reading, and the energy attributed to a call is the average board power over the call times its duration, which includes whatever else runs on the GPU. The collector exports counts and the last, maximum and average pause, but no total pause, no pause distribution and no safepoint wait; the full list of gaps is in [ai_sections/telemetry.md](ai_sections/telemetry.md).

**Profiles.** `ProfileStore` aggregates by model, device, batch and tag. `Save` writes lossless JSON (moments, exact samples, the sketch), so a loaded profile gives the same quantiles and `Merge` makes the profile of the union; `SaveCsv` writes a summary for a spreadsheet, and a profile loaded from CSV works for `Predict` but merges with NaN quantiles rather than an invented number. `Predict` returns what was observed in that cell (p50, p95, p99, mean, extremes, memory, and energy per run when a power source was attached) or `Nil` with the reason; a batch is never interpolated, because latency against batch is not linear. `ContentionRunner->New(workers, calls, fn)->Run()` runs K threads and reports throughput and `GetMedianSpread()`, the slowest worker's median over the fastest; run one worker first as the baseline.

**What it is not.** It is the host-side latency of a call: for an asynchronous GPU launch it measures the call, not the kernel, and it uses no CUDA events. It decides nothing; the policy that uses a profile is a later layer. Five regression programs (`telemetry_sketch`, `telemetry_stats`, `telemetry_profile`, `telemetry_sampler`, `telemetry_contention`) need no network and no GPU, and the timing tests check lower bounds only. The program above was compiled and run for this guide; the GPU sampler, `PowermetricsSampler`, the energy estimator, JSON and CSV profiles and `ContentionRunner` were not run here (the regression tests cover them). Examples: `programs/examples/telemetry_demo.obs` (offline) and `programs/examples/telemetry_onnx.obs`; reference: [ai_sections/telemetry.md](ai_sections/telemetry.md).

---

## LLM utilities (API.LlmUtil)

Helpers for the work around a chat model, in Objeck with no network code and no key: **prompt templates** and a message builder, **token estimation** with a context window that keeps a conversation inside a budget, **JSON Schema validation** that reports every problem with a JSON pointer, and **structured calls** that ask any `AiModel` for JSON matching a schema and retry with the validation errors until the reply is right. The structured calls are `API.AI`'s (compile with `-lib "@ai_api"`); the rest is `llm_util` alone (`-lib llm_util,regex,json,gen_collect`).

```ruby
use API.LlmUtil;
use Collection;

class Example1 {
  function : Main(args : String[]) ~ Nil {
    template := PromptTemplate->New("Summarize for {{audience|a general reader}}.\n{{#if style}}Style: {{style:lower}}\n{{/if}}Sources:\n{{#each sources}}{{@number}}. {{this}}\n{{/each}}Text: {{text:json}}");
    vars := PromptVars->New()
      ->Set("text", "She said \"hello\".")
      ->Set("style", "TERSE")
      ->SetArray("sources", ["Wikipedia", "RFC 8259"]);
    template->Render(vars)->PrintLine();

    "---"->PrintLine();
    broken := PromptVars->New()->Set("style", "x");
    if(template->Render(broken) = Nil) {
      template->GetError()->PrintLine();
    };
  }
}
```

```
Summarize for a general reader.
Style: terse
Sources:
1. Wikipedia
2. RFC 8259
Text: She said \"hello\".
---
missing required variables: sources, text
```

Placeholders: `{{name}}` (required), `{{name?}}` (optional), `{{name|fallback}}` (a default), `{{name:json}}` (a filter: `json`, `upper`, `lower`, `trim`), `{{#each items}}...{{/each}}` (with `{{this}}`, `{{@index}}`, `{{@number}}`), `{{#if name}}...{{else}}...{{/if}}` and `\{{` for a literal. `Render` returns `Nil` and `GetError()` names every missing variable at once. Values are never scanned for placeholders, so text a user supplies cannot add a variable or a loop to your prompt. A bad template is a value, not a crash: `IsOk()` is false and `GetError()` says what and where. `PromptBuilder` collects a conversation (`System`, `User`, `Assistant`, each from text or a template) and gives it as role and text pairs (`ToPairs()`), or as `ToJsonMessages(with_system)` for OpenAI-style APIs and Ollama.

**Prompt literals.** `prompt "Answer {question} in at most {words : Int} words."` is checked when the program is compiled: `{name}` is a hole filled from the variable `name`, `{name : Type}` also requires the variable to be exactly that type (`String`, `Int`, `Float`, `Bool`, `Char`, `Byte`), `{{` and `}}` are literal braces and `{$expression}` is the ordinary interpolation. A hole that names no variable, a declared type the variable does not have, an object in a hole or `{}` is a compile error at the line and column of the hole. The value is a `Prompt`: `ToString()` renders it with each `String` value fenced between tags that do not occur in the value (`<question>...</question>`, or `question_1` when the value holds `</question>`), so a value cannot close its own slot; `EstimateTokens()` estimates its size. The fence marks where a value begins and ends and does not stop a model from obeying what the value says. `prompt` is a keyword only directly before a string. Section "Prompt literals" of [ai_sections/llm_util.md](ai_sections/llm_util.md) has a program with its output and the rules; `programs/deploy/prompt_literal_47.obs` is a runnable example.

**Tokens and context.** `TokenEstimator` counts what a byte-pair tokenizer usually produces, with no tokenizer and no network call (`Estimate("Hello, world!")` is 4). Its bounds, calibrated by hand against cl100k: English prose within about 15 percent (a little high), source code and JSON within about 30 percent, CJK within about 50 percent, and a single short string can be off by two tokens. The regression test holds it to characters-per-token ranges on fixed samples and **has not been compared with a live tokenizer**, so use it for a budget with a margin (`SetScale(1.15)` suits Claude, whose tokenizer gives 10 to 20 percent more tokens; `SetMargin` and `Safe()`), and use the provider's own count where a limit is hard (`TokenCounter` is a one-method interface that both fit). `ContextWindow->New(budget, counter)->Fit(conversation)` drops the oldest turns first, keeps the system prompt and the newest turn, never starts on an assistant turn and can add an omission note to the system prompt. It drops turns; it does not summarize them.

```ruby
use API.LlmUtil;

class Example2 {
  function : Main(args : String[]) ~ Nil {
    claude := TokenEstimator->New()->SetScale(1.15)->SetMargin(0.1);
    estimate := claude->Estimate("The quick brown fox jumps over the lazy dog.");   # 12
    claude->Safe(estimate)->PrintLine();                    # 14, with the 10 percent margin

    conversation := PromptBuilder->New()->System("You are a careful assistant.");
    for(i := 0; i < 20; i += 1;) {
      if(i % 2 = 0) {
        conversation->User("question {$i} about the topic");
      }
      else {
        conversation->Assistant("answer {$i} about the topic");
      };
    };

    window := ContextWindow->New(120, TokenEstimator->New())->SetOmissionNote("[earlier messages omitted]");
    fitted := window->Fit(conversation);
    "kept {$fitted->Size()} of {$conversation->Size()} turns, dropped {$window->GetDropped()}, {$window->GetTokens()} tokens"->PrintLine();
  }
}
```

```
14
kept 10 of 20 turns, dropped 10, 119 tokens
```

**JSON Schema.** `JsonSchema->Check(schema, value)` (or a reusable `JsonSchema->New(schema)` with `Validate` and `IsValid`) returns every problem as a `SchemaError` with a JSON pointer, the keyword that objected and a message:

```ruby
use API.LlmUtil;
use Data.JSON;
use Collection;

class Example3 {
  function : Main(args : String[]) ~ Nil {
    schema := JsonParser->TextToElement("{\"type\":\"object\",\"required\":[\"name\",\"age\",\"tags\"],\"properties\":{\"name\":{\"type\":\"string\",\"minLength\":1},\"age\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":150},\"email\":{\"type\":\"string\",\"pattern\":\"^[^@ ]+@[^@ ]+$\"},\"tags\":{\"type\":\"array\",\"items\":{\"enum\":[\"a\",\"b\",\"c\"]}}},\"additionalProperties\":false}");
    value := JsonParser->TextToElement("{\"name\":\"\",\"age\":200,\"email\":\"nobody\",\"tags\":[\"a\",\"z\"],\"extra\":1}");

    errors := JsonSchema->Check(schema, value);
    each(i : errors) {
      error := errors->Get(i);
      "  {$error->ToString()}   [{$error->GetKeyword()}]"->PrintLine();
    };
  }
}
```

```
  /age: 200 is above the maximum 150   [maximum]
  /email: "nobody" does not match the pattern '^[^@ ]+@[^@ ]+$'   [pattern]
  /name: is 0 characters, shorter than the minimum 1   [minLength]
  /tags/1: "z" is not one of: "a", "b", "c"   [enum]
  /extra: the property 'extra' is not allowed   [additionalProperties]
```

Supported: `type`, `enum`, `const`, `allOf`, `anyOf`, `oneOf`, `not`, local `$ref` (recursive ones included, stopped at depth 64), `minLength`, `maxLength`, `pattern`, `minimum`, `maximum`, the exclusive bounds, `multipleOf`, `properties`, `required`, `additionalProperties`, `minProperties`, `maxProperties`, `items`, `minItems`, `maxItems` and `uniqueItems`. Ignored without a message: `format`, `patternProperties`, `dependencies`, `if`/`then`/`else` and every unknown keyword, so a schema that relies on them validates more loosely than a full implementation would. A malformed schema is reported as a `schema` error, not a crash.

**Structured calls.** `StructuredCall->New(model, schema)` (`use API.AI;`) adds the schema to the system prompt, finds the JSON in the reply (a fenced block, a sentence around it or the whole text), validates it and, on a failure, sends the model its own reply with the exact errors, up to `SetMaxRetries(n)` times (default 2). `SetRepair(true)` turns on a lenient `JsonRepair`, off by default and used only after the strict parse failed: trailing commas, single quotes, unquoted keys, a reply cut off, raw line breaks in strings, `True`, `None` and `NaN`, comments and text after the value. It does not guess further (a missing value, colon or comma stays an error), and a repaired value is still validated. `SetNativeSchema(true)` also sends the schema with the request, for a model that takes one; a model that does not refuses the call. This program runs with no key; its `ScriptedModel` answers wrongly first and then in a fence:

```ruby
use API.LlmUtil;
use API.AI;
use Data.JSON;
use Collection;

class Example4 {
  function : Main(args : String[]) ~ Nil {
    schema := JsonParser->TextToElement("{\"type\":\"object\",\"required\":[\"name\",\"age\"],\"properties\":{\"name\":{\"type\":\"string\"},\"age\":{\"type\":\"integer\"}}}");

    script : Vector<AiReply> := [
      AiReply->Say("{'name': 'Ada Lovelace', 'age': '36',}"),
      AiReply->Say("Sure, here it is:\n```json\n{\"name\": \"Ada Lovelace\", \"age\": 36}\n```")];
    model := ScriptedModel->New(script);

    call := StructuredCall->New(model, schema)->SetMaxRetries(2)->SetRepair(true);
    outcome := call->Ask("Extract the person: Ada Lovelace is 36.");

    # what the model was asked the second time
    turns := model->GetLastRequest()->GetConversation()->GetEntries();
    "the second request holds {$turns->Size()} messages; the last is:"->PrintLine();
    turns->Get(turns->Size() - 1)->GetText()->PrintLine();
    "---"->PrintLine();
    if(outcome->IsOk()) {
      "ok after {$outcome->GetAttempts()} attempts: {$outcome->GetValue()->ToString()}"->PrintLine();
    }
    else {
      outcome->GetError()->PrintLine();
    };
  }
}
```

```
the second request holds 3 messages; the last is:
Your reply did not match the schema. Problems:
- /age: expected integer, got string
Reply again with only the corrected JSON value.
---
ok after 2 attempts: {"age":36,"name":"Ada Lovelace"}
```

The first reply was repaired and parsed, then failed validation (`age` is a string), and the model was shown the exact error. A failed model call is the model's error, with its kind, and is not asked again by the structured call. The outcome has `IsOk`, `GetValue`, `GetErrors`, `GetError`, `GetKind`, `GetAttempts`, `GetReplies`, `GetModelReplies` and `WasRepaired`; `Ask` also takes a whole `PromptBuilder`, or a template and values. For one request of your own, `reply->GetJson()` holds the reply to the request's schema without asking again.

**Caveats.** A `PromptTemplate` and a `JsonSchema` keep their last error, so give each thread its own. `minLength` and the estimator count characters, not UTF-8 bytes. The library avoids the class names `Tool`, `ToolCall`, `Message`, `Reply`, `Response` and `Chat` on purpose, because another library's generic argument resolves by its short name. It ships no model clients: the models are `API.AI`'s. Tests, none using the network or a key: `llm_util_template_test`, `llm_util_tokens_test`, `llm_util_schema_test` (about 170 schema cases), `llm_util_extract_test` and `llm_util_structured_test`. The four programs above were compiled and run for this guide; the token-count bounds are design targets, not a measurement against a live tokenizer. Reference: [ai_sections/llm_util.md](ai_sections/llm_util.md).

---

## LLM evaluation (System.LLM.Eval)

`System.LLM.Eval` measures how well a language model writes programs, and in general evaluates any model on tasks whose answer can be checked. It sends each task of a suite to the model N times, takes the code block out of the answer, compiles it with the real compiler (`obc`), runs it under a timeout and compares what it printed with the expected output. Each attempt records whether it compiled, ran and was correct, the first compiler error (normalized into a category), and tokens and latency when the client exposes them. The results become a compile rate, pass@k, the most common error categories and, for two models, a paired-bootstrap comparison with a plain verdict.

It is a research harness, not a shipped library: the source is `tools/llm_eval/llm_eval.obs`, and you compile it with your program, `obc -src yourprogram.obs,tools/llm_eval/llm_eval.obs -lib ml,csv,json,gen_collect`. It needs no network and no key; the provider adapters (OpenAI, Anthropic, Gemini, Ollama, or any command line) are one file each in `tools/llm_eval`, because the four clients cannot be linked into one program. `obc` must be on the path or beside the running VM. A `ScriptedModel` answers from a script, so the whole path runs without a key (the second answer below does not compile):

```ruby
use System.LLM.Eval, System.IO.Filesystem, Collection;

class Demo {
    function : Main(args : String[]) ~ Nil {
        tasks := Vector->New()<EvalTask>;
        tasks->AddBack(EvalTask->New("answer", "demo", 1, "", "exact", 10.0, "Print 42.", Nil, Nil, "42", Nil));

        model := ScriptedModel->New("scripted");
        model->Add("answer", "```objeck\nclass A {\n\tfunction : Main(args : String[]) ~ Nil {\n\t\t\"42\"->PrintLine();\n\t}\n}\n```");
        model->Add("answer", "```objeck\nclass B {\n\tfunction : Main(args : String[]) ~ Nil {\n\t\tmissing->PrintLine();\n\t}\n}\n```");

        work := "{$Runtime->GetTempDir()}{$Directory->GetSlash()}llm_eval_demo";
        sandbox := Sandbox->New(work);
        results := EvalRunner->New(model, tasks, 2, sandbox)->Run();
        "compile rate {$EvalText->Percent(results->GetCompileRate())}"->PrintLine();
        "pass@1 {$EvalText->Percent(results->GetPassAtK(1))}, pass@2 {$EvalText->Percent(results->GetPassAtK(2))}"->PrintLine();

        errors := results->GetErrorCategories();
        each(i : errors) {
            "{$errors->Get(i)->GetLabel()}: {$errors->Get(i)->GetCount()} ({$errors->Get(i)->GetExample()})"->PrintLine();
        };

        sandbox->Close();
    }
}
```

```
compile rate 50.0%
pass@1 50.0%, pass@2 100.0%
undefined_variable: 1 (Undefined variable: '_')
```

**The task suite.** `tools/llm_eval/tasks` holds 40 tasks graded 1 to 5 across basics, collections, classes, generics, lambdas, exceptions, file I/O, JSON, recursion and the quirks models trip on in Objeck (the `~` before a return type, `Nil`, `:=` against `=`, `Int[]` arrays, `use`). A `.task` file is `key: value` header lines (`id`, `category`, `difficulty`, `libs`, `checker`, `timeout`) and sections introduced by `--- ` (`prompt`, `starter`, `input`, `expected`, `reference`). The checkers: `exact` (line by line, ignoring line-end style and trailing blanks), `lines` (the same lines in any order), `numeric` (tokens, numbers within 1e-6) and `contains`. Every reference solution is compiled and run by the tests `llm_eval_references_a` and `llm_eval_references_b` (run with `python3 tools/llm_eval/run_tests.py <deploy bin dir>`), so a task that fails for every model is not a broken task.

**Against a real model.** `tools/llm_eval/eval.obs` is the ready-to-run program; add one adapter file and the provider's libraries. The key is read by the provider's client (an environment variable or a `*_api_key.dat` file), never taken from the command line, never printed and never stored in the results.

```
obc -src tools/llm_eval/llm_eval.obs,tools/llm_eval/eval.obs,tools/llm_eval/adapter_anthropic.obs -lib ml,csv,json,gen_collect,net,cipher,misc,ai_api,llm_util,regex -dest eval_anthropic.obe
obr eval_anthropic.obe --tasks tools/llm_eval/tasks --model claude-sonnet-5-5 --n 5 --k 1,5 --out claude
```

The run costs `tasks x n` model calls and prints the count first. Flags include `--n` (attempts per task; pass@k needs n of at least k, and attempts differ only with a temperature above 0), `--k`, `--ids`, `--categories`, `--out PREFIX` (writes `PREFIX.md`, `PREFIX.json` and `PREFIX_results.json`), `--baseline FILE`, `--system-file`, `--max-tokens`, `--keep-files` and `--list`. `adapter_command.obs` evaluates any tool with a command line: the prompt goes to its standard input and its output is the answer. To compare two runs, `compare.obs` reads two `_results.json` files, and `ModelComparison->Of(a, b, reps, seed)` pairs attempt j of a task for model A with attempt j for model B and gives `Metrics->PairedBootstrapDifference` those pairs. A positive difference means B is better, and the verdict is one of `<model> is better than <model>: +33.3 points of pass rate, 95% interval [21.7, 46.7] excludes 0.` (either way round) or `No significant difference: ... includes 0.` The pairs are attempts, not tasks, so with several attempts per task the interval is a little narrower than a resampling of whole tasks would give.

**Reading the report.** `EvalReport->Markdown` writes a summary row per model (compile rate, pass@k, failed API calls, mean latency, tokens in and out, `n/a` when the client does not say), pass@1 by category, the compile-error categories (`undefined_class`, `undefined_variable`, `undefined_method`, `type_mismatch`, `generics`, `missing_return`, `scope`, `syntax`, `array`, `string_interpolation` and others, with quoted names replaced by `'_'` so messages that differ only in a name group together), the outcomes (`pass`, `wrong_output`, `runtime_error`, `timeout`, `compile_error`, `no_code`, `model_error`), a per-task table and, for two models, the verdict. pass@k is the unbiased estimator of Chen et al. (2021), `1 - C(n-c, k) / C(n, k)` averaged over tasks (`PassAtK->Estimate(10, 3, 5)` is 0.916667); a task with fewer than k counted attempts is left out, and attempts whose model call failed are left out of every rate.

**Limits.**

- A program runs through a small watchdog script (a shell script on Linux and macOS, PowerShell on Windows) that kills it past its time and caps what it prints, but **it is not otherwise sandboxed**: it runs with your permissions and can read and write files and use the network. Evaluate untrusted models in a container or a throwaway account.
- Attempts run one after another, and a task is judged by standard output only. An answer without a fenced code block is `no_code`; with several blocks the longest one that defines `Main` is used.
- Only the Anthropic and Ollama clients report token counts.
- Each compile is a real `obc` run, about 0.1 to 0.5 s.
- The provider adapters are compiled but not exercised against the live services by the regression suite. The library, the checkers, the watchdog, `CommandModel` and the report are.

The program above was compiled with the current toolchain and run for this guide, with the output shown. The live adapters, `eval.obs`, `compare.obs` and the 40-task suite were not run here. Reference: [ai_sections/llm_eval.md](ai_sections/llm_eval.md).

---

## Computer Vision (OpenCV)

**Compile:** `obc -src your.obs -lib json,cipher,opencv`

```ruby
use API.OpenCV;

# Load, process, save
image   := Image->Load("photo.jpg");
gray    := image->CvtColor(ColorConversionCodes->BGR2GRAY);
blurred := gray->GaussianBlur(5, 5, 0.0);   # sigma 0: derived from the kernel size
edges   := blurred->Canny(50, 150);
edges->Save("edges.jpg");
```

```ruby
use API.OpenCV, API.LocalModels, Collection, System.IO.Filesystem;

# Face detection: the OpenCV bundle has no cascade classifier, so detect faces with an
# ONNX model (compile with -lib "@local_models") and draw the boxes with OpenCV
config := Map->New()<String, String>;
config->Insert("description", "det.json");       # docs/libraries/face_recognition.md
detector := FaceDetector->New("buffalo_l", config);
if(<>detector->IsOpen()) {
    detector->GetError()->ErrorLine();
    return;
};

bytes := FileReader->ReadBinaryFile("group.jpg");
faces := detector->Detect(bytes, 0.5);
if(faces <> Nil) {
    "Faces: {$(faces->Size())}"->PrintLine();

    image := Image->Load("group.jpg");
    green := Scalar->New(0.0, 255.0, 0.0);
    each(face in faces) {
        area := Rect->New(face->GetX()->As(Int), face->GetY()->As(Int),
            face->GetWidth()->As(Int), face->GetHeight()->As(Int));
        image := image->DrawRectangle(area, green, 2);
    };
    image->Save("faces.jpg");
};
detector->Close();
```

```ruby
# Resize and color conversion
resized := image->Resize(Size->New(320, 240));
hsv     := resized->CvtColor(ColorConversionCodes->BGR2HSV);
hsv->Save("output.jpg");
```

---

## Natural Language Processing

**Compile:** `obc -src your.obs -lib gen_collect,nlp`

```ruby
use System.NLP;

# Sentiment analysis
text      := "This product is absolutely wonderful!";
sentiment := SentimentAnalyzer->Classify(text);
sentiment->PrintLine();   # "positive"
```

```ruby
# TF-IDF vectorization
docs := String->New[3];
docs[0] := "cats are pets";
docs[1] := "dogs are pets";
docs[2] := "birds can fly";

tfidf := TF_IDF->New();
tfidf->Fit(docs);

vector := tfidf->Transform("cats and dogs");
each(v in vector) {
    v->PrintLine();
};
```

```ruby
# Tokenization
tokens := Tokenizer->WordTokenize("The quick brown fox");
each(t in tokens) {
    t->PrintLine();
};
```

```ruby
# Text similarity (cosine over the TF-IDF vectors above)
sim := TextSimilarity->CosineSimilarity(tfidf->Transform("cats are pets"), tfidf->Transform("dogs are pets"));
"Similarity: {$sim}"->PrintLine();
```

### N-grams, spelling and style features

These are the features of text-classification chapters such as fake-review and fake-news
detection. All are in `nlp.obl`; none needs a model.

**TF-IDF over word n-grams.** `TF_IDF->New(min_n : 1, max_n : 2)` counts words and word pairs
as scikit-learn's `TfidfVectorizer(ngram_range=(1, 2))` does; `(1, 3)` adds triples and
`(2, 2)` is pairs only. Smoothed IDF and unit-length vectors follow scikit-learn (the
regression test compares every IDF and vector entry with it). `min_df` drops terms found in
fewer documents and `max_features` keeps the most frequent ones. `Fit` returns `true` when it
built a vocabulary. An invalid setting (`min_n` below 1, `max_n` below `min_n`), a Nil or empty
corpus, or a corpus with no term left returns `false`: `IsValid()` is false for a bad setting
and `GetError()` says why (it is `""`, never Nil, when there is nothing to report). Existing
calls such as `TF_IDF->New(stem : true)` and a statement `tfidf->Fit(docs);` still compile.

`TransformAll(texts)` and `FitTransform(texts)` give a `Float[,]`, a row per text, ready for a
classifier, so no study writes the loop. The matrix is dense: 8 bytes times the vocabulary times
the documents (40,000 documents at 20,000 terms is 6.4 GB). `EstimateDenseBytes(documents)`
tells you before you ask, and `TransformAll` returns Nil with a reason rather than allocate
more than `GetMaxDenseBytes()` (2 GiB; `SetMaxDenseBytes` changes it). Limit the vocabulary
with `max_features` and `min_df`.

```ruby
tfidf := TF_IDF->New(min_n : 1, max_n : 2, min_df : 2);
X_train := tfidf->FitTransform(training_texts);   # Nil, with tfidf->GetError(), when Fit fails
X_test  := tfidf->TransformAll(test_texts);       # the test texts use the training vocabulary
bytes   := tfidf->EstimateDenseBytes(100000);
```

**Misspelling rate.** `SpellChecker` counts the tokens a word list does not know. No
dictionary ships with Objeck: load a newline-delimited list yourself, for example
`/usr/share/dict/words` on Linux, the SCOWL / aspell lists (http://wordlist.aspell.net) or
`words_alpha.txt`, and check its licence. Tokens are `Tokenizer->WordTokenize`'s, matching is
case-insensitive, tokens with digits are never misspelled, and the rate is misspelled tokens
over all tokens. `Suggest` returns words within a Levenshtein distance, nearest first. `TextSimilarity->LevenshteinDistance(a, b, max_distance)` is the same distance with a ceiling: it returns the exact distance when that is at most `max_distance` and `max_distance + 1` otherwise, and only computes the cells near the diagonal, so comparing one string with many far-off ones is cheap (`Suggest` uses it). A checker
with no words and a Nil text give -1 instead of failing.

```ruby
checker := SpellChecker->New("words.txt");   # checker->GetError() is "" when fine
if(checker->IsLoaded()) {
    n    := checker->CountMisspelled("teh product is gud");
    rate := checker->MisspellingRate("teh product is gud");
    near := checker->Suggest("gud", 1, 3);
};
```

**Stylometric features.** `TextFeatures->Extract(text)` returns eight numbers (names in
`TextFeatures->Names()`): characters, tokens, average word length, type-token ratio,
punctuation rate, uppercase ratio, sentence count and average sentence length. Each is also
a function (`TokenCount`, `TypeTokenRatio`, ...). Empty text gives zeros and Nil gives
Nil / -1. `ExtractAll(texts)` takes a `Vector<String>` or `String[]` and gives a `Float[,]`, a
row per text.

For a fake-review study, `ExtractWith(checker, text)` returns the eight features followed by
`misspelled_count` and `misspelling_rate` from a loaded `SpellChecker` (`NamesWith()` names
the ten; `ExtractAllWith` gives the matrix). `Extract` is unchanged. A Nil text, or a checker
that is not loaded, returns Nil, never a -1 entry that would enter a regression as data.

```ruby
f := TextFeatures->Extract("Great product! Works perfectly. HIGHLY recommended!!!");
X := TextFeatures->ExtractAllWith(checker, reviews);   # [reviews, 10]
```

### BERT tokens and sentence embeddings

`WordPieceTokenizer` is BERT's tokenizer (Hugging Face's `BertTokenizer`, checked id for id on
a 13,000-line corpus); it reads a model's `vocab.txt` and gives the `input_ids`,
`attention_mask` and `token_type_ids` a BERT-family ONNX model takes. `ApiSequenceTokenizer`
builds a vocabulary of API names from malware traces. `BpeTokenizer` is RoBERTa's and GPT-2's
byte-level BPE (checked id for id and offset for offset against Hugging Face's `tokenizers`,
with DistilRoBERTa's own 50,265-token vocabulary). Both implement `SubwordTokenizer`, and
their encodings carry each token's character offsets (`GetOffsets`, BPE). `BertEmbedder` (library `local_models`) runs
an exported BERT through ONNX Runtime and pools its output into one vector per text — CLS,
mean over the real tokens, or the model's pooler. The encoder is frozen: train a classifier on
the embeddings. Design and limits: [docs/ML_BERT_DESIGN.md](ML_BERT_DESIGN.md).

**Compile:** `obc -src your.obs -lib "@local_models"` (or `-lib "@vision"`)

```ruby
use System.NLP;
use API.LocalModels;

tokenizer := WordPieceTokenizer->New("vocab.txt");
tokenizer->Tokenize("unaffable")->Size()->PrintLine();   # 3: un ##aff ##able
encoding := tokenizer->Encode("He's unaffable.", 16);    # [CLS] ... [SEP] [PAD]...

embedder := BertEmbedder->New("model.onnx", "vocab.txt", 128);
if(embedder->IsOpen()) {
    embedder->SetPooling(BertEmbedder->Pooling->MEAN);
    X := embedder->Embed(["CreateFileW ReadFile CloseHandle", "RegOpenKeyExA RegSetValueExA"]);
    embedder->Close();
};
```

**Layers.** By default the final layer is pooled. `SetLayers` (or the three-argument `Embed`) can
pool the sum of the last four hidden layers (`SUM_LAST_4`, `Embed` gives `hidden` columns) or
concatenate them (`CONCAT_LAST_4`, `4 x hidden` columns, oldest layer first), each with CLS or
mean pooling. A model has to export its intermediate layers for this: four or more FP32 outputs
named `hidden_states.N` (also `hidden_states_N`, `hidden_state_N`), or one FP32
`[layer, batch, sequence, hidden]` output named `hidden_states`. A standard export does not have
them (export with `output_hidden_states=True` and name the outputs). When the model does not,
`HasHiddenLayers()` is false and `Embed` with another layer strategy returns Nil and `GetError()`
says so. `POOLER` pooling is the final layer's only.

```ruby
embedder->SetLayers(BertEmbedder->Layers->CONCAT_LAST_4);
embedder->SetPooling(BertEmbedder->Pooling->MEAN);
X := embedder->Embed(texts);   # 4 x hidden columns, or Nil with GetError() when the model lacks the layers
```

### Text classification with a fine-tuned model

`TextClassifier` (library `local_models`) runs a fine-tuned BERT-family classifier the way
Python's `pipeline("text-classification")` does. Point it at the model's folder: what
`save_pretrained` writes, with an ONNX export beside it, or a Hub repository's files as
downloaded.
- **Model:** `model.onnx` or `onnx/model.onnx`.
- **Tokenizer:** `tokenizer.json` (WordPiece), or `vocab.txt` with `tokenizer_config.json`.
- **Labels:** `config.json`'s `id2label`.
- **Scores:** softmax, or sigmoid for multi-label and one-label models, as `transformers`
  chooses them.

The parity test checks ids, logits, scores and labels against `transformers` on three model
shapes. Design: [docs/AI_FOUNDATION_DESIGN.md](AI_FOUNDATION_DESIGN.md) §7.5.

```ruby
use API.LocalModels;

classifier := TextClassifier->New("distilbert-malware");     # the model folder
if(classifier->IsOpen()) {
    each(p in classifier->Classify(["CreateFileW WriteFile CloseHandle", "RegSetValueExW"])) {
        p->GetLabel()->PrintLine();      # e.g. malware, from config.json's id2label
        p->GetScore()->PrintLine();      # its probability
    };
    classifier->Close();
};
```

### Models from the Hugging Face Hub

`HubClient` (library `ai_hub`) downloads a model repository's files by name into a local
cache, as Python's `from_pretrained` does, and returns the snapshot folder the model classes
open.
- **Pinned to one commit:** every file of a snapshot comes from the same commit.
- **Verified:** each file is checked against the Hub's SHA-256 (large files) or git blob hash
  (small files), and its size. A mismatch is not kept.
- **Streamed:** downloads go to disk, so file size is limited only by disk space.
- **Cached:** a second run downloads nothing, and `OBJECK_HUB_OFFLINE=1` works from the cache
  alone. Python's cache is read as a fallback, never written; a file there is used when it can be checked ([which can](libraries/ai_hub.md#work-without-a-network)).
- **Tokens stay with the Hub:** a token (`HF_TOKEN`) is sent to the Hub only, never to its file
  CDN.

The default cache is `.objeck/hub` in your home folder; set `OBJECK_HUB_CACHE` to move it.
Design: [docs/AI_FOUNDATION_DESIGN.md](AI_FOUNDATION_DESIGN.md) §7.3.

**Compile:** `obc -src your.obs -lib gen_collect,cipher,json,net,ai_hub`

```ruby
use System.AI.Hub;

hub := HubClient->New();
folder := hub->Snapshot("Xenova/distilbert-base-uncased-finetuned-sst-2-english",
    ["config.json", "tokenizer.json", "tokenizer_config.json", "onnx/model.onnx"]);
if(folder = Nil) {
    hub->GetError()->ErrorLine();
};
```

### Pinned models and the cache (API.LocalModels)

A lock file, committed to the project, holds each model's repository, revision, commit and,
for every file, its size and SHA-256. `ModelStore->Add` writes an entry, `Fetch` downloads
only what is locked and refuses a file that differs, and `Update` is the only call that moves
a commit. `ModelCache` lists, verifies and removes what is cached. Format, rules and offline
use: [local models](libraries/local_models.md).

**Compile:** `obc -src your.obs -lib "@local_models"`

```ruby
use API.LocalModels;

store := ModelStore->New("models.lock.json");
folder := store->Fetch("chat", API.Onnx.OnnxRuntime->GetDefaultProvider());
if(folder = Nil) {
    store->GetError()->ErrorLine();
};
```

### Topic modeling and BSON (System.NLP.Topics)

LDA topic modeling for text, with the steps of a Gensim workflow: decode a MongoDB `.bson` dump, tokenize, drop stopwords, build a dictionary and filter infrequent tokens, train, read the topics, measure their quality and draw them. It is one library, `nlp_topics.obl` (`-lib nlp_topics,json,plot,gen_collect`, or `-lib "@ai"`; it needs `json` for the BSON documents and `plot` for the picture). It was written for the topic-modeling lab of "Extracting Cyber Threat Intelligence from X Using AI" (book chapter 11), but nothing in it is specific to that data.

```ruby
use System.NLP.Topics;

texts := BsonReader->ReadStrings("CyberTweets.bson", "text");       # step 1: the "text" field of every document
docs := TopicTokenizer->New(TopicStopwords->English()->Union(TopicStopwords->Cyber()))->TokenizeAll(texts);

dict := TokenDictionary->New();                                       # step 2: Gensim's Dictionary
dict->AddDocuments(docs);
dict->FilterExtremes(5, 0.5, 0)->ToString()->PrintLine();             # size and % of token occurrences removed
corpus := dict->ToCorpus(docs);

lda := Lda->FitBest(corpus, dict, 10, 0.0, 0.0, 20, 50, 2000, 1, 5);  # step 3: 10 topics, best of 5 seeds
lda->GetTopic(0, 10)->ToString()->PrintLine();                        # step 4: top words and mixtures
mix := lda->GetDocumentTopics(corpus, 0);                             # Float[] that sums to 1
"bound {$lda->LogPerplexityBound(corpus)}, perplexity {$lda->Perplexity(corpus)}"->PrintLine();

cv := TopicMetrics->Mean(TopicMetrics->CV(lda->GetTopics(10), docs, 110));
TopicPlots->SaveReport(lda, corpus, 0, 0.6, 15, "topics.svg");        # step 5: a static counterpart of pyLDAvis
```

- **BSON.** `BsonReader` decodes a `.bson` file (documents back to back, each starting with its own little-endian length) into `Data.JSON` elements, one at a time with `HasNext`/`Next` or all at once; `ExtractStrings("user.name")` takes one string field, by dotted path, from every document and counts the ones it skipped. Every type is mapped: strings, numbers, documents and arrays as themselves, an ObjectId as its 24 hex digits, a datetime as an ISO-8601 string, binary, timestamp, regular expression and min/max key as small `$`-objects, and decimal128 is kept as its 16 raw bytes (`{"$decimal128": hex}`) and not decoded. Bad input does not crash or hang the reader: every length is checked against the bytes left, nesting deeper than 100 levels (MongoDB's own limit) is refused, and a truncated or hostile file gives `Nil` and a message with the byte offset in `GetError()`. The class documentation lists the mapping in full.
- **Tokens and stopwords.** `TopicTokenizer` lowercases, keeps runs of `a-z` and digits (so it suits English text; accented and non-Latin characters end a token), drops URLs and `@mentions`, keeps a hashtag's word and drops tokens that are too short, all digits or on the stopword list. It is its own tokenizer, and does not use `TextPreprocessor`, because tweets need the URL and mention handling and `TextPreprocessor` would add a dependency on `nlp.obl`; there is no stemming. The three stopword strategies of the lab are data: `TopicStopwords->New()` (none), `->English()` (the 179 words of NLTK's English list, embedded, so nothing is downloaded) and `->English()->Union(->Cyber())`. `Cyber()` is a small starting point, 28 words of Twitter noise and of words found in nearly every cybersecurity tweet, not a researched list; build your own with `FromArray`.
- **Dictionary.** `TokenDictionary` is Gensim's `Dictionary`: token to id, document and collection frequencies, `FilterExtremes(no_below, no_above, keep_n)` with Gensim's semantics (`no_above` times the number of documents, truncated; `keep_n` keeps the most frequent, ties to the smaller id; ids are compacted in their old order) and `ToCorpus` for the bag-of-words `TopicCorpus`. `FilterExtremes` returns a `FilterReport`: the dictionary size before and after and the percentage of token occurrences removed (and of distinct tokens).
- **LDA.** `Lda` is online variational Bayes, the algorithm of Hoffman, Blei and Bach and the one Gensim's `LdaModel` uses, with Gensim's parameters: `num_topics`, `alpha` (a number, or `SetAlphaMode("asymmetric")` or `"auto"`), `eta`, `passes`, `iterations`, a seed, plus `SetChunkSize`, `SetLearningRate` (offset and decay) and `SetGammaThreshold`. Passing 0 for `alpha` or `eta` means Gensim's default of `1/num_topics`. `GetTopic`/`GetTopics` give the top words with their probabilities, `GetDocumentTopics` the mixture of one document (a probability vector), `GetDocumentTopicMatrix` all of them, `GetLambda` the topic-word pseudo-counts in Gensim's layout, `Save` (or `Store`, the `System.ML` spelling) and `Load` the model in a file with a checksum, and `GetDocumentTopicMatrix2D`/`GetLambda2D` the same numbers as `Float[,]` matrices. **It is comparable in kind to Gensim, not numerically identical**: the random generator differs (so a seed gives another, equally valid, model), the E step starts each document from gamma = 1 instead of a random draw, and summation order differs. The same seed gives the same model on every run and platform here.
- **Local optima.** Variational Bayes starts from a random point and can end with two real topics merged and another split. On the planted-topic data of the tests roughly half of the seeds did, and the per-word bound of such a run is clearly lower. So train from several seeds and keep the best: `Lda->FitBest` does that, and `TopicMetrics->Stability` measures how alike two runs are. **Reading a stability number.** `Stability` is the mean over the topics of one model of the best cosine with any topic of the other (not one-to-one), averaged over both directions, so one pair of seeds is a coin toss, not a measure: when both runs reach the same optimum it is about 1.0, and when one has merged two topics it drops to 0.67 to 0.8. On the 600-tweet planted corpus (K = 5, 10 passes, 50 iterations, 15 seed pairs from six seeds) Objeck gave a mean of 0.84 (min 0.67, max 1.00, 3 pairs above 0.99) and Gensim 0.88 (min 0.67, max 1.00, 3 pairs above 0.99), the same distribution; the single pair of seeds 11 and 12 happens to be 0.996 in Objeck and 0.673 in Gensim, which says nothing about either. Report the mean over several seed pairs, or the best-of-seeds model from `FitBest`, rather than one pair. The cosines themselves were checked: Objeck's two topic-word matrices fed to a numpy implementation of the same definition give the same stability to 1e-15.
- **Bound and perplexity.** `LogPerplexityBound(corpus)` is Gensim's `log_perplexity`: a variational lower bound on the log likelihood **per word**. It is negative and higher is better. It is **not** perplexity; `Perplexity(corpus)` returns `exp(-bound)`, lower is better.
- **Coherence.** `TopicMetrics` implements three measures after Roeder, Both and Hinneburg (2015), each the mean over a topic's word pairs, on the top-N words you pass in: `UMass` (document co-occurrence over the bag-of-words corpus, `log((D(wi,wj)/D + 1e-12) / (D(wj)/D))` over pairs with `j < i`; Gensim's `u_mass`), `CNpmi` (normalized PMI over sliding windows, Gensim's `c_npmi`, whose default window is 10) and `CV` (the NPMI context-vector cosine, Gensim's default `c_v`, window 110). The windows are cut from the token lists you pass in; a text no longer than the window is one window, an empty text one empty window, as in Gensim. Gensim's sliding window has a quirk that is reproduced on purpose so the numbers match: when it slides it removes the token that left even if the same word is still inside the window, so a word repeated within a window is under-counted (a plain per-window set count differed from Gensim by up to 0.18 on a test corpus). `Diversity` (unique words among all topics' top-k, divided by topics times k), `Overlap` (mean pairwise Jaccard of the top-k sets) and `Stability` (mean best-match cosine between two models' topic-word vectors, taken both ways) complete the lab's metrics.
- **Picture.** `TopicPlots` writes one SVG with an intertopic distance map (topics placed by classical MDS of the square roots of their Jensen-Shannon divergences, circle area proportional to prevalence) and the bar chart of a topic's most relevant terms (relevance with a lambda you choose, grey bar for the corpus frequency, colored bar for the part the topic explains). It is a simple static counterpart of pyLDAvis: no slider and no interactivity; the term ranking uses pyLDAvis's relevance formula. `Relevance` and `SalientTerms` return the numbers behind it.

Measured on a Ryzen 9 7950X3D (Windows, JIT on) with a synthetic corpus of 20,000 documents of 12 tokens, a vocabulary of 10,000 and 15 topics: tokenizing 0.5 s, dictionary, filter and corpus 0.3 s, `Fit` 0.28 s per pass (2.8 s for 10 passes, 8.2 s for 30, since the E step stops early once documents converge), `LogPerplexityBound` 0.3 s, c_v coherence 0.06 s. A corpus of 50,000 such documents trained 5 passes in 3.5 s. Memory is a few arrays of vocabulary times topics doubles.

Limits: one thread; text is English (ASCII tokens); `num_topics` times the vocabulary may not exceed 50 million; no live data was used. What was checked against independent values is listed in the test headers: the model against a numpy/scipy port of the same algorithm, the BSON decoder against hand-encoded `struct.pack` fixtures and against bytes written by pymongo's `bson`, and the coherence measures against Gensim 4.4.0's `CoherenceModel` (`u_mass`, `c_npmi`, `c_v`; they agree to 1e-16, `programs/regression/nlp_topics_gensim_check.py`). Against Gensim's `LdaModel` on two planted-topic corpora (`tools/ml/lda_gensim_compare`) the per-word bounds agree to about 0.01 to 0.1 for fits of the same quality, a fit with merged topics scores clearly lower in both, and when both end in the same optimum the topics and document mixtures agree (cosine 1.000); the two systems do not land in the same local optimum from the same seed number.

---

## Machine Learning (System.ML)

Classical machine learning, pure standard library — no native model runtimes needed. The estimators share a common shape: `Fit`, `Predict` (and `PredictClass` for classifiers), `Score`, `IsFitted`, and, for most of them, `Store`/`Load` for model persistence (see [Model Persistence](#model-persistence)). Stochastic algorithms take a seed for reproducible results.

```
obc -src program.obs -lib ml,gen_collect,csv -dest program.obe
```

### Regression

```ruby
use System.ML;

# ordinary least squares with an intercept: y = 2x + 1
X := [[1.0], [2.0], [3.0], [4.0]];
y := [[3.0], [5.0], [7.0], [9.0]];

model := LinearRegression->New();
model->Fit(X, y, true);
"R²={$model->GetRSquared()} RMSE={$model->GetRMSE()}"->PrintLine();

preds := model->Predict([[5.0]]);
preds[0,0]->PrintLine();    # ~11.0
```

```ruby
# ridge (L2): closed form, shrinks coefficients as alpha grows
ridge := RidgeRegression->New(0.1);
ridge->Fit(X, y);

# lasso (L1): drives uninformative feature coefficients exactly to zero
lasso := LassoRegression->New(0.5);
lasso->Fit(Xs, ys);
coeffs := lasso->GetCoefficients();   # sparse

# elastic net mixes both penalties
enet := ElasticNet->New(0.1, 0.5);    # alpha, l1_ratio
enet->Fit(X, y);
```

### Classification

```ruby
# logistic regression with L2 regularization
log := LogisticRegression->New(0.5, 2000, 0.001);
log->Fit(X, y);                        # y holds 0.0 / 1.0 labels
labels := log->PredictClass(X);        # Bool[]
acc := log->Score(X, y);

# linear SVM (hinge loss) and perceptron share the same shape
svm := SVM->New(0.01, 0.1, 500);       # lambda, learning rate, epochs
svm->Fit(X, y);
margins := svm->Predict(X);            # signed distances from the plane

# kernel SVM (C-SVC): scikit-learn's SVC parameters, LIBSVM's solver
kernel_svm := KernelSVM->New(SvmKernel->RBF, 10.0, 0.1);   # kernel, C, gamma
kernel_svm->Fit(Xs, labels);           # Bool[] labels; scale features first
scores := kernel_svm->DecisionFunction(Xs_test);           # signed margins
recall := Metrics->RecallAtFpr(scores, labels_test, 0.001);
# LINEAR, RBF, POLY, SIGMOID; gamma 'scale' (default) or SetGammaAuto();
# SetClassWeightBalanced(), SetCacheSize(mb), GetSupportVectorCount()

# one-class SVM: fit on normal rows, flag what falls outside
detector := OneClassSVM->New(SvmKernel->RBF, 0.05);       # kernel, nu
detector->Fit(Xs_normal);
anomaly := detector->PredictScore(Xs_test);   # -decision: higher = stranger
flags := detector->IsOutlier(Xs_test);        # Bool[]; Predict gives +1/-1

# comparing two detectors at thresholds fixed beforehand: threshold from out-of-fold
# scores, applied unchanged to the test set, then a PAIRED bootstrap of the difference
cut_a := Metrics->ThresholdAtFpr(oof_a, oof_labels, 0.01);
cut_b := Metrics->ThresholdAtFpr(oof_b, oof_labels, 0.01);
gain := Metrics->PairedBootstrapDifference(test_a, cut_a, test_b, cut_b, test_labels, false, 1000, 42);
# gain->GetPoint() is recall(B) - recall(A); GetLow()/GetHigh() its 95% interval. Both
# detectors are applied to the same resampled rows, so shared noise cancels. true as the
# sixth argument compares false-positive rates instead. Nil on bad input.

# multiclass Gaussian naive Bayes over integer labels 0..C-1
gnb := GaussianNaiveBayes->New();
gnb->Fit(X, y);
classes := gnb->PredictClass(X);       # Int[]
```

```ruby
# trees and ensembles work on Bool[,] rows: features..., label LAST
data := [
  [false, false, false],
  [false, true,  false],
  [true,  false, false],
  [true,  true,  true]];    # label = f0 AND f1

tree := DecisionTree->New(4, 1);       # max depth, min samples
tree->Fit(data);
tree->Predict([true, true])->PrintLine();

forest := RandomForest->New(16);       # bootstrap + majority vote
forest->Fit(data);
forest->Score(data)->PrintLine();
scores := forest->PredictScore(data);  # votes_true / ntrees per row, for Metrics->AucRoc and RecallAtFpr

booster := AdaBoost->New(16);          # boosted decision stumps
booster->Fit(data);
```

```ruby
# continuous-feature forest: Float[,] rows, Bool[] labels, scores to threshold
forest := RandomForestClassifier->New(100, -1, 1, 42);   # trees, max_depth (-1 = None), min_samples, seed
forest->SetMinSamplesLeaf(5);          # scikit-learn's min_samples_leaf
forest->Fit(X, labels);
scores := forest->PredictScore(X_test);
importances := forest->GetFeatureImportances();   # mean decrease in Gini, sums to 1
seconds := forest->GetFitSeconds();
```

```ruby
# k-nearest neighbors with an exact KDTree index
tree := KDTree->New(matrix);
nearest := tree->Nearest(3, [57.0, 170.0]);   # row indexes, closest first
```

`KNearestNeighbors->Query(k, query)` scans the rows once and keeps the best k in a heap, closest first, ties in row order. Over 50,000 rows of 16 values, 200 queries with k = 5 take 0.057 s (about 3,500 queries/s; it took 15 s before v2026.11.3). A k below 1, a `Nil` query or a `Nil` matrix returns no neighbors. `KDTree` is the index to use when the data has few dimensions and many queries.

### Clustering & Decomposition

```ruby
# DBSCAN discovers the cluster count and labels outliers -1
scanner := DBSCAN->New(0.8, 3);        # eps, min points
scanner->Fit(X);
labels := scanner->GetLabels();
count := scanner->GetNumClusters();

# Gaussian mixture: soft clustering by EM, reproducible per seed
gmm := GaussianMixture->New(2, 7);     # components, seed
gmm->Fit(X);
resp := gmm->Predict(X);               # responsibilities
hard := gmm->PredictClass(X);

# PCA: project to the top components, reconstruct, explain variance
pca := PCA->New(1);
pca->Fit(X);
reduced := pca->Transform(X);
ratios := pca->GetExplainedVarianceRatio();
```

### Neural Network

```ruby
use System.ML, Collection;

# feed-forward network with hidden/output bias: learns XOR
inputs := Vector->New()<FloatMatrixRef>;
inputs->AddBack(FloatMatrixRef->New([[0.0], [0.0]]));
inputs->AddBack(FloatMatrixRef->New([[0.0], [1.0]]));
inputs->AddBack(FloatMatrixRef->New([[1.0], [0.0]]));
inputs->AddBack(FloatMatrixRef->New([[1.0], [1.0]]));

targets := Vector->New()<FloatMatrixRef>;
targets->AddBack(FloatMatrixRef->New([[0.01]]));
targets->AddBack(FloatMatrixRef->New([[0.99]]));
targets->AddBack(FloatMatrixRef->New([[0.99]]));
targets->AddBack(FloatMatrixRef->New([[0.01]]));

# inputs, hidden factor, outputs, rate, iterations
network := NeuralNetwork->Train(2, inputs, 8, 1, targets, 0.5, 12500);
network->Confidence(FloatMatrixRef->New([[0.0], [1.0]]))->PrintLine();  # ~0.99
```

### Classifier head over embeddings

`EmbeddingClassifier` trains a logistic or multi-layer ReLU head with binary cross-entropy by
minibatch Adam or SGD, at a configurable learning rate, with class weights for imbalance and a
per-epoch training-loss history. It is the trainable half of a frozen-encoder classifier: feed
it `BertEmbedder` rows (see Natural Language Processing above) or any fixed-size features.

```ruby
use System.ML;

head := EmbeddingClassifier->New([64], 0.001, 20, 32, 42);   # hidden sizes, rate, epochs, batch, seed
head->SetBalancedWeights();                                 # or SetClassWeights(negative, positive)
head->Fit(X_train, y_train);                                # Float[,], Bool[]
loss := head->GetLossHistory();                             # one value per epoch, for a loss plot
probabilities := head->PredictProba(X_test);
labels := head->PredictClass(X_test, 0.5);
```

### Model Persistence

`Store`/`Load` round-trip the linear models (`LinearRegression`, `RidgeRegression`, `ElasticNet`, `LassoRegression`, `LogisticRegression`, `Perceptron`, `SVM`), `GaussianNaiveBayes`, `GaussianMixture`, `PCA`, `NeuralNetwork`, `DecisionTree`, `RandomForest`, `AdaBoost`, `RegressionTree` and `GradientBoostedTrees`; loaded models reproduce the original predictions exactly. `KernelSVM`, `OneClassSVM`, `RandomForestClassifier`, `EmbeddingClassifier`, `KMeans`, `DBSCAN`, `KNearestNeighbors` and the outlier detectors have no `Store`/`Load`: refit them (they are seeded, so a refit is reproducible). `LassoRegression` loads back as an `ElasticNet`.

```ruby
model->Store("model.dat");
loaded := LinearRegression->Load("model.dat");
loaded->Predict(X);
```

`Load` answers Nil for a file that is missing, not a zlib stream (a truncated download, a file from another tool) or not a model of that type, rather than ending the program. Check for Nil, as above. `System.IO.Deserializer` has the same two pieces for your own formats: `IsOk()` is false when the bytes were Nil, damaged or not zlib, and every read then answers its zero value; `Byte->TryUncompressZlib(bytes)` is `UncompressZlib` that returns Nil instead of ending the program.

### Bad input

`Fit`, `Predict`, `Transform` and `Score` do not end the program on a Nil, an empty or a wrong-width matrix, or on targets that do not match its rows. They answer a failure value instead, as scikit-learn raises a `ValueError` you can catch. What that value is depends on the method:

| Call | On bad input |
|---|---|
| `Fit` of the matrix models (the linear models, `GaussianNaiveBayes`, `PCA`, `FeatureScaler`, `GaussianMixture`, `DBSCAN`, the tree and boosting classes, `KernelSVM`, `OneClassSVM`, `AdaBoost`) | `false` |
| `DenseNetwork->Fit` | a Float below 0.0 (the loss otherwise) |
| `DecisionTree->Fit` and `RandomForest->Fit` (the `Bool[,]` ones) | Nil, as always: the failure shows in `IsFitted()` |
| `Predict`, `PredictScore`, `PredictAll`, `Transform` | Nil |
| `Score` | `0.0` |
| `Predict(row)` of `RegressionTree` and `DecisionTree`, whose result has no room for an error | `0.0` / `false`, for a row of another width than the tree was fitted on |

`Score` returns `0.0` for bad input, which is also a real accuracy or R-squared. To tell them apart, call `Predict` on the same matrix first (it is Nil for bad input), or check `IsFitted()`. `Metrics->ThresholdAtFpr` has the same limit: it returns `0.0` for bad input and for a real threshold of 0.0; `Metrics->RecallAtFpr` returns -1.0 for the same input, so check that first.

A model remembers the width it was fitted on, so a feature matrix with a different column count at predict time (the usual mistake, and the one a changed CSV produces) gets Nil. A `Bool[,]` model takes the width of its training matrix, label column included, for `Score` and either that width or one less for `Predict`. A tree or forest read back from a file has no width on record, so only the shape is checked there.

A `Fit` that is refused for its arguments leaves most models as they were: the linear models, the trees and boosters, `GaussianNaiveBayes`, `GaussianMixture`, `PCA`, `FeatureScaler`, `DBSCAN`, `AdaBoost`, the `Bool[,]` trees and forests and `DenseNetwork` (which has no fitted flag, only its weights). `IsFitted()` stays true and `Predict` answers from the earlier fit, as scikit-learn leaves the old model when `fit` raises. `KernelSVM`, `OneClassSVM`, `EmbeddingClassifier` and the outlier detectors mark themselves unfitted at the start of `Fit`, so a refused refit leaves them unfitted, and so does a `Fit` that fails inside the solver (a singular system). Check the result of `Fit`, or `IsFitted()` on a model you meant to fit for the first time, rather than assuming either. `programs/regression/ml_input_validation.obs` runs every model against Nil, empty, wrong-width and mismatched-target inputs.

```ruby
if(<>model->Fit(X, y)) {
  "could not fit: check that X and y have the same number of rows"->ErrorLine();
};
preds := model->Predict(X_new);
if(preds = Nil) {
  "X_new does not have the columns the model was fitted on"->ErrorLine();
};
```

### Lab support (System.ML.Lab)

The plumbing around a parameter sweep, in `ml_lab.obl` (`-lib ml,ml_lab,csv,json` or `-lib "@ai"`): a deterministic stratified hold-out split, class-ratio resampling of the training set against a fixed test set, a wall-clock stopwatch, a sweep runner that collects accuracy, precision, recall, F1, FPR, false negatives and fit time per value (mean and standard deviation over seeds), a result table that renders as text, Markdown, CSV and JSON, and standalone SVG charts. Bad input raises `LabError` with a message naming the problem. Design: [ML_LAB_SUPPORT_DESIGN.md](ML_LAB_SUPPORT_DESIGN.md).

```ruby
use System.ML, System.ML.Lab;

# 70/30 stratified split from a seed; every stratum lands in both halves
split := Partition->TrainTest(X, y, 0.3, 42, true);
scaler := FeatureScaler->New();
scaler->Fit(split->GetTrainX());            # training half only
train_z := scaler->Transform(split->GetTrainX());
test_z := scaler->Transform(split->GetTestX());

# the class-imbalance experiment: resample the TRAINING half, the test set is untouched
train := Resample->ToPositiveRatio(train_z, split->GetTrainY(), 0.05, 42);
```

```ruby
# a sweep: the Trial builds, fits under a Stopwatch and predicts for one value
class ForestTrial implements Trial {
  @s : DataSplit;
  New(s : DataSplit) { @s := s; }
  method : public : Run(value : Float, name : String, seed : Int) ~ TrialResult {
    forest := RandomForestClassifier->New(value->As(Int), 6, 2, seed);
    sw := Stopwatch->New();
    sw->Start();
    forest->Fit(@s->GetTrainX(), @s->GetTrainY());
    ms := sw->Stop();
    return TrialResult->New(forest->Predict(@s->GetTrainX()), @s->GetTrainY(),
      forest->Predict(@s->GetTestX()), @s->GetTestY(), ms);
  }
}

exp := Experiment->New("Random forest: number of trees", "n_estimators");
exp->SetValues([10.0, 50.0, 100.0, 200.0, 500.0]);
exp->SetSeeds([1, 2, 3]);                        # mean ± std per cell
exp->AddSetting("max_depth", "6");               # the footnote
table := exp->Run(ForestTrial->New(split));

table->ToText()->PrintLine();
table->Save("rf_trees.md");                      # .md, .csv, .json or text by extension
table->ToChart(["test_accuracy", "precision", "recall", "f1"])->Save("rf_trees.svg");
table->ToChart(["train_accuracy", "test_accuracy"])->Save("overfitting.svg");
```

```ruby
# charts on their own: lines with error bars, a log x axis, grouped bars, a loss curve
c := Chart->New("Recall vs C", "C", "recall");
c->SetLogX(true);
c->AddLine("rbf", cs, recall_rbf, recall_std);
c->Save("recall_vs_c.svg");

loss := Chart->LossCurve("Training loss", ["lr=0.1", "lr=0.01"], losses);  # rows = series, columns = epochs
```

A cell, a deviation or a chart point that is NaN or infinite is a missing value, not a number: `System.Stats` returns NaN by design (a degenerate fit has no p-value), and it can flow straight into a `ResultTable`. `ToText` and `ToMarkdown` write `n/a`, `ToCsv` writes an empty field, `ToJson` writes `null` (so the document is valid JSON), and `FromCsv` and `FromJson` read an empty field or `null` back as NaN (an infinity does not come back: it becomes NaN). A `Chart` skips a point whose x or y is not finite, breaks the line there, and draws no error bar for a non-finite error; a series with no finite point draws nothing. Finite values are written exactly as before. `ResultTable->IsFinite(v)` is the test.

**Number formats.** A column is "fixed" (its decimals, the default and the only form before) unless you ask: `AddIntegerColumn(name)` writes a count as `176` instead of `176.0000`, `AddPValueColumn(name)` writes `0.0471` but `<0.0001` for anything smaller (a tiny p-value no longer reads as `0.0000`), `AddScientificColumn(name, decimals)` writes `1.23e-05`, and `AddColumn(name, decimals, "fixed" | "sci" | "p" | "int")` is the general form. A format changes only how `ToText` and `ToMarkdown` (and so a `System.ML.Report` table) spell a cell, including the deviation of `mean ± std`; the number itself is unchanged. `ToCsv` and `ToJson` write at most 10 decimals, which would turn a p-value of 1e-12 into 0, so in a `"sci"` or `"p"` column `ToCsv` writes a value below 1e-4 in exponent form with its full digits (`1.23e-12`) and `FromCsv` reads it back; `ToJson` keeps its 10 decimals (the JSON reader does not read exponents) and stores the formats so `FromJson` restores them. `GetColumnPrecision(name)` and `GetColumnFormat(name)` read a column's settings back (`-1` and `""` for an unknown column). `ResultTable->FormatValue(value, decimals, format)` is the formatter itself. Scientific text matches Python's `'%.*e'` (checked on 600 random values).

---

### Local vector search (System.ML.VectorSearch)

A local index for retrieval over your own documents, with no hosted vector store: keep an embedding per document under a string id and ask for the closest ones to a query vector. It is `ml_vector.obl` (`-lib ml_vector,gen_collect` or `-lib "@ai"`) and needs nothing from `System.ML`. The vectors can come from anywhere that gives a `Float[]`: `BertEmbedder` (see [BERT tokens and sentence embeddings](#bert-tokens-and-sentence-embeddings)), the OpenAI, Gemini and Ollama embedding calls, or a file.

```ruby
use System.ML.VectorSearch;

index := VectorIndex->New(384, VectorMetric->COSINE);   # DOT and L2 too
index->Add("doc-1", embedding_1);      # Float[] of exactly 384 values; false if refused
index->Add("doc-2", embedding_2);

hits := index->Search(query_embedding, 5);     # the 5 closest, closest first
each(i : hits) {
  "{$hits->Get(i)->GetId()}  {$hits->Get(i)->GetScore()}"->PrintLine();
};

index->Remove("doc-1");
index->Store("docs.vix");
loaded := VectorIndex->Load("docs.vix");       # Nil if the file is not a good index
```

- **Metrics.** `COSINE` and `DOT` score higher-is-closer (the cosine similarity or the dot product); `L2` scores the Euclidean distance, so lower is closer. `Search` returns the hits closest first for all three.
- **Exact.** A search scans every vector, so it always returns the true top k; there is no approximate mode. Ties on the score are broken by id, smallest first, so the answer does not depend on the order vectors were added or removed in. That holds for bit-identical scores: vectors that tie only mathematically (parallel vectors of different length under `COSINE`, say) can differ in the last bit and then rank by that bit, not by id. `COSINE` scores are clamped to [-1, 1]. `Add` of an id that is already there replaces its vector, and `Get` and `Add` copy, so the caller's arrays never alias the index.
- **Bad input returns a value.** A wrong-length, `Nil`, NaN or infinite vector, a `Nil` or empty id, `k` below 1 and an index created with a dimension below 1 never end the program: `Add`, `Remove` and `Store` return `false`, `Search` returns an empty `Vector` (never `Nil`) and `Get` returns `Nil`, and the index's `GetError()` says why. `Load` is a function with no index to ask, so it returns `Nil` and gives no reason. Cosine scores a zero-length vector as 0.
- **Value range.** A nonzero value must have a magnitude between 1e-100 and 1e100 (zero is fine); `Add` and `Search` refuse anything else, and say so. Past that range a squared length overflows or underflows, so a cosine would silently read 0 and a dot product could turn NaN and break the ranking. Rescale such data first. Inside the range every score is finite.
- **Files.** `Store` writes a small header (a format tag and a CRC32 of the body) and then the body through `System.IO.Serializer`, the path the `System.ML` models use. `Load` checks the tag, the three reserved header bytes (zero) and the CRC32 *before* it decompresses anything, so a missing, truncated, damaged or foreign file gives `Nil`. (The `System.ML` model loaders also give `Nil` for a damaged or truncated file, through `Deserializer->IsOk()`.)
- **Memory.** Objeck's `Float` is 64 bits, so a vector of 384 values takes 3 KB: 100,000 of them take about 307 MB, plus the ids. The first `Add` at the largest dimension (1,048,576) allocates a 128 MB block, and `Load` holds the file, its body and the decoded vectors at once, about three times the file size at its peak.
- **Threads.** An index is not thread-safe: `Search` records a refusal in the index, so concurrent calls, or a search beside `Add` or `Remove`, need the caller's lock.
- **Parallel search.** `index->SetThreads(8)` splits a search over a large index (about 8 MB of vectors or more) into that many parts, scans each on its own thread and merges the parts' best results. The answer, ties included, is the same as with one thread (the test compares ids, scores and order for all three metrics). Smaller indexes are always searched on the calling thread, and the default is 1. Each search starts its threads, so this helps one slow search; it does not raise the throughput of many small ones.

Measured on a Ryzen 9 7950X3D (Windows, JIT on, `-opt s3`), random vectors of 384 values, one thread, 20 queries after a warm-up, top 10:

| Vectors | Search (cosine, dot or L2) | Build by `Add` | `Store` / file | `Load` |
|---|---|---|---|---|
| 20,000 | 8.8 ms | 0.27 s | | |
| 100,000 | 44 ms (about 23 queries/s) | 1.4 s | 7.0 s / 295 MB | 1.5 s |

The three metrics cost the same, and a four-accumulator unrolled inner loop was no faster: at 100,000 x 384 a search streams 307 MB, so one thread is limited by memory bandwidth (about 7 GB/s) and not by arithmetic. Several threads get more of the machine's bandwidth: at 100,000 x 128 (L2, top 10, 500 queries) `SetThreads` gives 66, 81, 132, 229 and 315 queries/s at 1, 2, 4, 8 and 16 threads, and no more at 32. An approximate index (HNSW) was not built: 44 ms per query is fast enough for retrieval over a document collection of this size, and an approximate answer brings recall to measure, a second file format and a build step with it. If you need far more vectors or queries per second, the next step is HNSW or an inverted-file index, not a faster scan.

A complete run (a small corpus, embedded either with a BERT model or, with nothing to download, a hashed bag of words, then queried, saved and loaded) is [`programs/examples/ml/vector_search.obs`](../programs/examples/ml/vector_search.obs). It is tested by `ml_vector_exact.obs` (against a brute-force reference, ties, `k` past the end, removals), `ml_vector_edges.obs` (value range, block boundaries, emptying an index, near-ties), `ml_vector_validation.obs` and `ml_vector_persist.obs` (round trip and corrupt files).

### Replicates and reports (System.ML.Report)

`ml_report.obl` (`-lib "@ai"`, or `ml_report,ml_lab,ml,stats,plot,csv,json,gen_collect`) turns a study into a hand-in: a single document with numbered sections, results tables, figures, code and notes, that opens in a browser and prints to PDF. It is pure Objeck, so it runs in the web playground. No call ends the program on bad input: a call that cannot do its job returns `false` (or `Nil`) and `GetError()` says why, `""` when there is nothing to report. Output is deterministic (nothing reads a clock), so a test can compare exact strings.

`Replicates` collects the value of each metric per seed and per setting (group). A statistic leaves out a value that is not finite (NaN, an infinity, or the marker given to `SetMissing`, for the `-1.0` that `Metrics->AucRoc` returns) and `GetMissing` counts them; a statistic that needs more values than there are is NaN, so one seed has a mean and an undefined standard deviation.

```ruby
use System.ML.Report;
use System.ML.Lab;
use System.Stats;

rep := Replicates->New();                         # 95% level; SetConfidence(0.99) changes it
each(seed : 5) {
  rep->AddRun("depth 2", seed, ["test_accuracy", "f1"], [acc2[seed], f12[seed]]);
  rep->AddRun("depth 8", seed, ["test_accuracy", "f1"], [acc8[seed], f18[seed]]);
};
rep->GetMean("depth 2", "test_accuracy")->PrintLine();
rep->GetStd("depth 2", "test_accuracy")->PrintLine();        # sample (n - 1) standard deviation
rep->GetCiLow("depth 2", "test_accuracy")->PrintLine();      # t interval of the mean, n - 1 df
t := rep->Paired("depth 8", "depth 2", "test_accuracy");     # a TTestResult, paired by seed
"{$t->GetT()} {$t->GetP()} {$t->GetCohenD()}"->PrintLine();
```

Seeds pair the settings, not their position: add them in any order. `Paired` uses the seeds both settings share (`GetPairedCount`), `Welch` does not need shared seeds. Also `GetCount`, `GetStdError`, `GetMin`, `GetMax`, `GetCiHigh`, `GetValues` and `GetSeeds`. A repeated seed under the same setting and metric is refused.

`ResultTables` converts to and from a `System.ML.Lab` `ResultTable` (the Lab library is not changed): `FromReplicates(rep, metric, title, parameter)` (a row per setting: `mean`, `std`, `ci_low`, `ci_high`, `n`, `missing`), `MeansFromReplicates` (a column per metric, `mean ± std`), `FromComparison` (a row per metric: both means, the difference, its interval, t, df, p, Cohen's d, pairs), `FromOls`, `FromTTests`, and `ToCells` / `FromCells` for a grid of text.

`ResultTables->FromCsv(text)` reads a CSV written by `ResultTable->ToCsv` and, unlike `ResultTable->FromCsv`, which raises a `LabError`, returns `Nil` with the reason in `GetError()` for text that is empty, not CSV, or not in that layout (heading `<parameter>,<parameter>_value,...`, optional `<column>_std` columns, unique column names). `ResultTables->CsvToCells(text)` turns any CSV into a grid of text (heading row first) for `AddTable`, again `Nil` with a reason on failure, and `ResultTables->CsvColumnKinds(grid)` says per column whether it is `"integer"`, `"number"`, `"text"` or `"empty"`. Note that `CsvTable` counts its header as row 0 (`Size()` is records plus one; data starts at `Get(1)`), and a CSV with no records or a ragged record is not parsed at all.

`Report` builds the document:

```ruby
report := Report->New("Assignment 3");
report->SetAuthor("A. Student");
report->SetDate("2026-11-19");                    # text you choose: the library never reads the clock
report->AddSection(1, "Chapter 4", "Clustering");            # a label, or AddSection(1, "heading") for "1", "1.1", ...
report->AddSection(2, "Experiment 1", "Choosing k");         # shown as "Chapter 4 / Experiment 1"
report->AddParagraph("Five seeds per setting.");
report->AddTable("Accuracy by depth", ResultTables->MeansFromReplicates(rep, "Means", "depth"));
report->AddResultTableChart("Mean accuracy", summary, ["mean"], "bar");   # System.Plot, embedded
report->AddFigure("A scatter plot", fig);                     # a System.Plot Figure, or SVG text
report->AddFigureFile("A PNG", "plot.png");                   # embedded as a base64 data URI
report->AddCode("obc -src study.obs ...");
report->AddNote("Synthetic data.");
report->Save("report.html");                                  # or report.md
```

`AddCsvTable(caption, csvText)` adds a table from CSV text: a Lab-layout CSV becomes a formatted `ResultTable` table, any other CSV a grid, and text that is not CSV is refused. For a study whose results arrive over time, `AddPlaceholderTable(caption, parameter, columns, rows)` adds a table whose cells all read `not run yet`, `AddFigureSlot(caption, "results/fig1")` adds `fig1.svg` (or `.png`) if it exists and otherwise a note that says which file to drop in (`GetError()` is `""` for a file that is merely absent, and says why for one that was refused), and `AddRunStatus(caption, files)` adds a table of expected files with `present` or `not run yet` and returns how many exist. `AddResultTableChart(caption, table, columns, kind, title, skipRows)` also sets the title drawn in the chart (`""` uses the table's title; the caption is the figure's caption below it) and leaves out the rows whose names you list, so a total row or a row with no value yet neither draws nor makes the chart refuse a value that is not finite.

Also `AddBullets`, `AddNumbered`, `AddChart` (a Lab `Chart`), `AddPageBreak`, `SetContents(false)` and `SetPaper("A4")` or `"Letter"`. Tables and figures are numbered and captioned automatically, and a table's cells are spelled as `ResultTable->ToMarkdown()` spells them (the column's decimals, `mean ± std`, NaN as `n/a`). Text is plain text: `<`, `&`, quotes, backticks, pipes, asterisks and a line that starts like Markdown are escaped in both formats, so cell text cannot inject markup; an SVG with a script, an event handler or a `javascript:` link is refused.

The HTML (`ToHtml()`) is one file with its styles inline and no external request: a table of contents, inline SVG that scales to the page width, tables whose rows do not split across printed pages and whose header repeats, and a print stylesheet. Open it in a browser and choose Print, Save as PDF. `ToMarkdown()` writes CommonMark with pipe tables; `Save("report.md")` writes the SVG figures beside it (`report-figure-1.svg`).

Word: Word opens an HTML file but does not draw its inline SVG reliably. For a `.docx`, print the HTML to PDF from a browser, or convert the Markdown with pandoc if you have it, or use PNG figures (`PlotPng->Save` from `System.Plot.SDL` needs the SDL2 natives; `AddFigureFile` embeds the result). This library was checked in Chromium-based Edge and by parsing, and not in Word. Example: `programs/examples/ml/study_report.obs`; tests `ml_report_replicates` (statistics against numpy, scipy and statsmodels), `ml_report_build` and `ml_report_golden`.
### Face verification: FAR, FRR, EER and CLIP embeddings (System.ML.Verification, System.ML.Clip)

Two libraries for a verification study such as "does a CLIP image embedding separate same-person pairs from different-person pairs on Labeled Faces in the Wild". `ml_verify.obl` (in `@ai`, needs only `gen_collect`, pure Objeck, so it runs in the web playground) holds the metrics. `ml_clip.obl` (in `@vision`; needs `onnx`, `opencv`, `models`, `ml_verify`) holds the CLIP image encoder and the pair reader. No call in either ends the program on bad input: a call that cannot do its job returns a failure value (`Nil`, `false`, or a result whose `IsValid()` is false) and `GetError()` says why, `""` when there is nothing to report. A scalar with no value is `NaN`.

**Metrics.** A pair is accepted when its similarity score is greater than or equal to the threshold. FAR (false acceptance rate) is impostor pairs accepted over impostor pairs, FRR (false rejection rate) is genuine pairs rejected over genuine pairs, and the EER (equal error rate) is where the two are equal. `Verification->Evaluate(scores, same)` takes one score per pair (higher means more alike, finite) and a `Bool[]` that is true for a same pair, and returns a `VerificationResult`:

```ruby
use System.ML.Verification;

r := Verification->Evaluate(scores, same);
if(<>r->IsValid()) {
  r->GetError()->ErrorLine();            # "no impostor (different) pair: FAR is undefined", "score 3 is not finite", ...
  return;
};
"EER {$r->GetEer()} at threshold {$r->GetEerThreshold()}"->PrintLine();
far := r->FarAt(0.65);                   # FAR, FRR and accuracy at any threshold
frr := r->FrrAt(0.65);
acc := r->AccuracyAt(0.65);
best := r->GetBestAccuracyThreshold();   # the threshold with the best accuracy (ties: the lowest)
frr_1 := r->GetFrrAtFar(0.01);           # FRR when FAR may not exceed 1%
t_1 := r->GetThresholdAtFar(0.01);
```

The curve has one operating point per distinct score plus a last point at +Infinity that accepts nothing (FAR 0, FRR 1), thresholds ascending: `GetThresholds`, `GetFarCurve`, `GetFrrCurve`, or all three as rows with `GetCurve`. Scores that are equal share one point, so a tie is never split. The EER rule: `d = FAR - FRR` is 1 at the first point and -1 at the last and never increases; the EER is read at the first point where `d <= 0`. If `d` is exactly 0 the EER is that point's FAR and the threshold is its score; otherwise the two rates cross between two points and both the EER and the threshold are interpolated linearly along that segment (`lambda = d(j-1) / (d(j-1) - d(j))`), which is what interpolating the ROC polyline with scipy gives; when the crossing is after the highest score, the threshold reported is the highest score. `GetRocCurve` returns `[threshold, FAR, 1 - FRR]` rows in the layout `Metrics->RocCurve` returns, so `Axes->RocCurve("name", r->GetRocCurve())` from `System.Plot` draws it; `GetDetCurve` returns `[FAR, FRR]` rows for a DET plot (`Axes->SetLogX(true)` after dropping the rows where a rate is 0). `Verification->Far`, `Frr` and `Accuracy` give one number at one threshold in O(n) without building the curve, and `Verification->Check(scores, same)` returns the reason an input would be refused. `Similarity->Cosine(a, b)` and `Similarity->Normalize(v)` are the embedding helpers.

**CLIP encoder.** `ClipEncoder` runs an exported CLIP image tower (input `pixel_values` `[N, 3, 224, 224]`, output the embedding `[N, D]`; export the Hugging Face model with `torch.onnx.export` of `CLIPModel.get_image_features`, the text tower is not needed):

```ruby
use System.ML.Clip;
use System.ML.Verification;

encoder := ClipEncoder->New("clip-vit-base-patch32-image.onnx");
if(<>encoder->IsOpen()) {
  encoder->GetError()->ErrorLine();
  return;
};
pairs := FacePairs->ReadLfw("lfw_home/pairsDevTest.txt", "lfw_home/lfw_funneled");   # also pairs.txt, pairsDevTrain.txt, or ReadCsv
scores := encoder->ScorePairs(pairs);                    # cosine per pair; each distinct image is embedded once
r := Verification->Evaluate(scores, pairs->GetLabels());
"EER {$r->GetEer()}"->PrintLine();
```

`Embed(path, normalize)`, `EmbedImage(image, normalize)` and `EmbedBatch(paths, normalize)` give raw or L2-normalised embeddings (the batch size is `SetBatchSize`, 16 by default). `ClipPreprocessor` is what CLIPImageProcessor does: resize the shortest side to 224 with a bicubic filter, centre-crop 224 x 224, RGB, scale to 0..1, normalise with the CLIP mean (0.48145466, 0.4578275, 0.40821073) and standard deviation (0.26862954, 0.26130258, 0.27577711), CHW. Its default resize, `ClipPreprocessor->Resize->PIL_BICUBIC`, is Pillow's bicubic written in Objeck, with Pillow's antialiasing (the filter support grows with the shrink factor), 22-bit fixed-point coefficients, 8-bit intermediate rounding and the order of the two passes Pillow chooses (that order is an empirical rule, fitted on 1,478 random sizes and not read from Pillow's source). `ClipPreprocessor->Resize->OPENCV_CUBIC` is `cv::resize` with `INTER_CUBIC` instead. A model that was exported with a different input size takes `ClipPreprocessor->New(size, mode)` and `ClipEncoder->New(path, config, pre)`.

**Why Pillow's resize and not OpenCV's.** OpenCV's `INTER_CUBIC` does not antialias when it shrinks an image (it reads four pixels per output pixel, whatever the scale) and uses the kernel with `a = -0.75`; Pillow uses `a = -0.5` and widens the kernel by the shrink factor. On 12 test images (10 LFW faces, one 400 x 250 and one 180 x 320 image, so the aspect-ratio resize and the centre crop are exercised) the Objeck preprocessing with `PIL_BICUBIC` differs from `CLIPImageProcessor`'s `pixel_values` by at most 2.8e-7 (the reference is float32; the difference is float32 rounding), and with `OPENCV_CUBIC` by at most 0.26 in normalised units (about 18 grey levels, at one pixel); the embeddings differ from PyTorch's by at most 1.5e-5 (ViT-B/32), 1.1e-5 (ViT-B/16) and 4.8e-5 (ViT-L/14) with `PIL_BICUBIC`, and by up to 0.20, 0.28 and 0.38 with `OPENCV_CUBIC` (cosine to the PyTorch embedding at worst 0.9974, 0.9972 and 0.9945). The ONNX towers themselves agree with PyTorch to 1.1e-5, 1.1e-5 and 1.6e-5 on the same pixels. Two more differences from a Pillow pipeline: OpenCV decodes the image, so a JPEG decoder difference of a grey level is possible (none was seen on LFW), and it applies an EXIF orientation tag, which Pillow does not.

**LFW results.** CLIP image encoders, cosine similarity of the L2-normalised embeddings, LFW funneled images, the standard pair lists. EER and the best accuracy are read from the whole curve; FRR@FAR is the false rejection rate at the highest threshold whose FAR is at most 1% or 0.1%. The first table is `pairs.txt`, 6,000 pairs (3,000 same, 3,000 different, 7,701 distinct images, 10 folds), the second `pairsDevTest.txt`, 1,000 pairs (500 and 500, 1,549 images). Times are the whole of `ScorePairs` (image decoding, the preprocessing in Objeck, the model on ONNX Runtime's CPU provider, restricted to 8 logical processors of a Ryzen 9 7950X3D); the preprocessing is about 15 ms per image, so the three models cost about the same.

| model (6,000 pairs) | EER | EER threshold | best accuracy | FRR @ FAR 1% | FRR @ FAR 0.1% | seconds |
|---|---|---|---|---|---|---|
| ViT-B/32 (512) | 5.467% | 0.6862 | 94.633% | 18.533% | 40.633% | 115 |
| ViT-B/16 (512) | 4.267% | 0.7163 | 95.767% | 13.000% | 31.100% | 121 |
| ViT-L/14 (768) | 2.700% | 0.6571 | 97.350% | 7.033% | 25.933% | 143 |

| model (1,000 pairs) | EER | EER threshold | best accuracy | FRR @ FAR 1% | FRR @ FAR 0.1% | seconds |
|---|---|---|---|---|---|---|
| ViT-B/32 | 4.800% | 0.6889 | 95.400% | 11.400% | 49.000% | 21 |
| ViT-B/16 | 4.200% | 0.7126 | 95.900% | 10.400% | 54.800% | 23 |
| ViT-L/14 | 2.800% | 0.6442 | 97.500% | 4.000% | 19.600% | 28 |

These were checked twice from outside Objeck. The metrics: scikit-learn's `roc_curve` and the interpolation rule above, applied in Python to the scores Objeck wrote, give the same numbers to the digits shown (the regression test compares the library with the same independent code to 1e-12). The encoder: a pure-Python run (`CLIPImageProcessor` and the PyTorch `CLIPModel`, `tools/ml/clip_lfw_reference.py`) over the same pairs gives the same EER, EER threshold, best accuracy and FRR at FAR as Objeck's, to the digits shown, for all three models on the 1,000-pair list and for ViT-B/32 on the 6,000-pair list. Per pair, Objeck's cosine and PyTorch's differ by at most 2.1e-6 (B/32), 1.9e-6 (B/16) and 5.1e-6 (L/14) on the 1,000-pair list and 2.6e-6 (B/32) on the 6,000-pair list. The FRR at a very low FAR rests on a handful of impostor pairs (3 impostor pairs at FAR 0.1% of 3,000), so it moves a lot from one list or model to another; the EER is the steadier number.

Example: [`programs/examples/ml/clip_face_verification.obs`](../programs/examples/ml/clip_face_verification.obs) (`obr clip_face_verification.obe MODELS PAIRS IMAGES_DIR [STEP [SCORES_CSV [ROC_SVG]]]`) prints the table above for one or several models, and writes the scores and a ROC figure; [`clip_embed_check.obs`](../tools/ml/clip_embed_check.obs) is the preprocessing and embedding comparison against Python (`tools/ml/clip_reference.py`). Tests: `ml_verify_metrics` (14 score sets against scikit-learn and numpy, `ml_verify_golden/gen_expected.py`: ties, one score for every pair, perfect and inverted separation, tiny inputs, invalid input), `ml_clip_pairs` (the pair readers), `ml_clip_preprocess` (seven synthetic images against CLIPImageProcessor at 32 x 32) and `ml_clip_encoder` (a tiny ONNX tower, generated by `data/clip/gen_tiny_clip.py`, against onnxruntime; the last two skip when the ONNX or OpenCV native library is not deployed). What was not run: Linux, macOS and ARM64.

### Convolutional networks (System.ML.Cnn)

Convolutional networks for image classification, on the CPU (and, optionally, on an NVIDIA GPU: see [the CUDA backend](#the-optional-cuda-backend) below): `Conv`, `MaxPool`, `ReLU`, `Flatten`, `Dense` and `Dropout` layers with forward and backward passes, the Adam and SGD optimizers, binary cross-entropy on logits, an image dataset with a seeded train / validation / test split and on-the-fly augmentation, and a training loop that records loss, accuracy and wall time for every epoch. The layers are native (`libobjk_ml`, plain C++ and Eigen, nothing platform-specific: no intrinsics, no OpenMP) and the library is `ml_cnn.obl`: `obc -lib ml_cnn,ml,ml_lab,opencv,csv,json,cipher,gen_collect` or `-lib "@cnn,gen_collect"`. It reads image files through `opencv`, scores with `System.ML.Metrics` and writes its history as a `System.ML.Lab.ResultTable`.

```ruby
use System.ML.Cnn;

data := ImageDataset->New(224, 3);              # every image is resized to 224 x 224
data->AddDirectory("real", 0);                  # class 0
data->AddDirectory("fake", 1);                  # class 1
splits := data->Split(0.7, 0.15, 42);           # train, validation, test: seeded, repeatable
aug := Augmentation->New();
aug->SetFlip(0.5);                              # half the training images are mirrored
aug->SetRotation(0.3, 10.0);                    # 30% are turned by up to +-10 degrees
aug->SetBrightness(0.3, 0.8, 1.2);              # 30% are scaled by 0.8 .. 1.2
splits[0]->SetAugmentation(aug);                # augments the training subset only

# the study's baseline: three Conv 3x3 + ReLU + MaxPool blocks (16, 32, 64 filters),
# Dense 128, dropout 0.1, Adam at 1e-4; 5,561,633 parameters at 224 x 224
model := CnnModel->Baseline(224, 3, 0.1, 128, 0.0001, 42);

trainer := CnnTrainer->New(model, splits[0], splits[1], 64, 42);   # batch size 64
trainer->SetVerbose(true);
history := trainer->Fit(10);                    # per epoch: train/validation loss and accuracy, seconds
history->SaveCsv("history.csv");
test := trainer->Evaluate(splits[2]);           # accuracy, precision, recall, F1, confusion matrix
test->ToString()->PrintLine();
model->Save("model.bin");
```

A different architecture is built layer by layer (each `Add` answers `false` and `GetError()` says why if the layer does not fit):

```ruby
model := CnnModel->New(3, 64, 64, 42);          # channels, height, width, seed
model->AddConv(32, 3, 1, Padding->SAME);        # filters, kernel, stride, padding
model->AddReLU();
model->AddMaxPool(2);
model->AddFlatten();
model->AddDense(64);
model->AddDropout(0.3);
model->AddDense(1);                             # the last layer is one logit per image
model->Compile(0.001);                          # Adam; CompileSgd(lr, momentum) for SGD
loss := model->TrainBatch(images, labels);      # Float[] of whole images (NCHW) and 0.0 / 1.0 labels
probabilities := model->Predict(images);        # sigmoid of the logit: P(class 1)
```

**What it is, exactly.**

| | |
|---|---|
| Layout | NCHW, `float32`; a batch is `Float[]` of whole images, each channels x height x width (planes, not interleaved), values 0 to 1. Weights are `[filters][channels][kh][kw]` for a convolution and `[units][inputs]` for a dense layer, the layouts of PyTorch |
| `Conv` | cross-correlation, square kernel, stride, bias; `VALID` (no padding) or `SAME` (output `ceil(size / stride)`, an even kernel's extra pixel at the bottom/right, as TensorFlow does). im2col and one matrix multiply per image, the column buffer reused |
| `MaxPool` | square window, stride defaults to the window, no padding, floor; a tie goes to the first maximum in scan order |
| `Dropout` | inverted: survivors are scaled by `1 / (1 - rate)` in training, evaluation is the identity. The mask is a function of the model seed, the forward-pass counter and the element index, so a run repeats and `ResetDropout()` replays a mask |
| Loss | binary cross-entropy on the logit, `max(z, 0) - z y + log(1 + e^-|z|)`, stable for logits of any size (a logit of 30,000 gives 30,000 or 0, not NaN) |
| Optimizers | Adam as `torch.optim.Adam` (bias-corrected moments, `eps` outside the square root), and SGD with optional momentum |
| Initial weights | Glorot (Xavier) uniform, limit `sqrt(6 / (fan_in + fan_out))`, the Keras default; `SetInitializer(Initializer->KAIMING)` for He uniform, limit `sqrt(6 / fan_in)`; `Initializer->PYTORCH` for PyTorch's default for convolution and dense layers, limit `1 / sqrt(fan_in)`, biases drawn from the same range (with the other two, biases start at 0). Drawn from the model seed with a portable generator, so a seed gives the same weights on every platform |
| Threads | the batch is spread over a thread pool, default the hardware threads, at most 8 (`CnnRuntime->SetThreads(n)`). Work is split statically, so a run repeats bit for bit at a given thread count; different counts agree to rounding. The setting is process-wide (all models share one pool), and the default is the machine's hardware threads, so call `CnnRuntime->SetThreads(n)` with a fixed `n` when a result must be the same on another machine (the examples use 8) |
| Save / Load | weights only, in a small binary file with a digest of the architecture; `Load` is bit-exact and refuses a file from another architecture, a truncated file or a foreign one, leaving the model unchanged |
| Scope | binary classification (one logit per image). The default and the fallback is the CPU; an optional GPU backend (`model->SetDevice("cuda")`, below) implements the same layers. Layers are an interface over contiguous NCHW tensors (`core/lib/matrix/cnn.h`) |

Nothing here ends the program on bad input: an empty batch, a Nil array, a wrong size, a model that is not compiled or a layer that does not fit answers `false`, `-1.0`, `0` or `Nil`, and `GetError()` gives the reason. A model holds native memory, so call `Close()` when done (twice is harmless; `IsOpen()` says whether the model is alive). `GetError()` returns `""`, never `Nil`, when nothing went wrong. A model is not thread-safe: one thread at a time.

**Images.** `ImageDataset` holds file paths (decoded and resized when a batch needs them, or kept with `SetCache(true)`) and in-memory pixels. `AddDirectory` takes the `.jpg`, `.jpeg`, `.png` and `.bmp` files of a folder in name order, so the same folder always gives the same indexes; `Check()` decodes every file once and counts the ones that fail. `Split(train, validation, seed)` deals three `ImageSubset`s by a seeded shuffle (the rest is the test set); when the data is already in folders, make one dataset per folder and use `All(augment)`. Augmentation (`Augmentation`: flip, rotation by a random angle with bilinear interpolation, brightness factor) is applied as an image is staged for a batch and only on a subset made for training; whether each fires, and its value, is a function of the seed and the image's position in the epoch, so training repeats exactly. `ImageDataset->Synthetic(size, per_class, seed)` makes a procedural two-class set (low against high spatial frequency) for demos and tests with no files.

**Loading speed.** Decoding JPEGs used to run one image at a time on the calling thread, which for large sets cost more than the GPU training (140,000 256 x 256 JPEGs: 437 images/s). A batch is now decoded and resized on several native threads (`libobjk_opencv`; the Objeck class is `API.OpenCV.ImageBatch`), `ImageDataset->SetThreads(n)` sets how many (default 4, 1 to 64; separate from `CnnRuntime->SetThreads`, which sets the layers' threads), and `CnnTrainer->SetPrefetch(true)` (the default) decodes the next batch while the current one trains, in `Fit` and in `Evaluate`. The staging and the training stay on the calling thread, so the pixels, the training order and every loss are bit-identical to the one-thread, no-prefetch path whatever the settings (test `ml_cnn_loader`); only the time changes. `Check()` is parallel as well. For code that wants the batches itself, `ImageDataset->Begin(indexes)` and `ImageSubset->Begin(order, start, count)` start decoding and return a `PendingImages` whose `Get(j)` waits and returns the pixels of image j; `Close()` it when done. Memory: a decoded image is already kept as 8-bit pixels at the model size (224 x 224 x 3 = 150,528 bytes, 21 GB for 140,000 images with `SetCache(true)`), which is the least raw pixels can take, so no smaller cache is offered; with loading overlapped, leaving the cache off costs little and holds one extra batch instead. A disk-backed or memory-mapped cache was not added. Measured on the faces set (256 x 256 JPEGs decoded to 224 x 224, Ryzen 9 7950X3D, files in the OS cache, 10,000 images): the old path decoded 1,107 images/s (695 on a cold cache); the new one 1,253 with 1 thread, 2,432 with 2, 3,817 with 4, 5,236 with 8 and 6,131 with 16. An epoch of 20,000 images of the baseline model on the RTX 4090, no cache: 30 to 34 s before, 13.5 s with 4 decoding threads, 9.1 s with prefetch added (the GPU alone takes about 7.4 s); 8 threads with prefetch were no faster (9.5 to 11 s: the decoders compete with the layer threads). A 2-epoch seeded run on 2,000 images (losses, accuracies and a hash of every pixel) is bit-identical to the old code at 1 thread without prefetch and at 8 threads with prefetch.

**Metrics.** `CnnTrainer->Fit(epochs)` returns a `TrainingHistory`: per epoch the training loss and accuracy (running means over the epoch's batches in training mode, as Keras reports them), the validation loss and accuracy (evaluation mode, after the epoch) and the wall time; `ToCsv()`, `SaveCsv(path)` and `ToResultTable(title)` write it out, with the column names of the `System.ML.Lab` experiment tables (`train_loss`, `train_accuracy`, `val_loss`, `val_accuracy`, `epoch_seconds`). `Evaluate(subset)` returns a `CnnEvaluation` with loss, accuracy, precision, recall, F1 (`System.ML.Metrics`, class 1 positive, threshold 0.5) the confusion matrix, `GetScores()` (the class-1 probability of each image) with `GetActuals()` for `Metrics->AucRoc` and ROC curves, and `ToResultTable(title)`. `GetParameterCount()` gives the parameter count: for a convolution `filters x (channels x k x k) + filters`, for a dense layer `units x inputs + units`. For the baseline at 224 x 224 that is 448 + 4,640 + 18,496 for the three convolutions, a flatten of 26 x 26 x 64 = 43,264 values, 128 x 43,264 + 128 = 5,537,920 for the hidden dense layer and 129 for the output: **5,561,633**. The baseline takes `CnnModel->Baseline(image_size, conv_blocks, dropout, dense_units, learning_rate, seed)`, so the experiments of the study (2, 3 or 4 blocks; dropout 0, 0.1, 0.3, 0.5; image size 64, 128, 224; learning rate 1e-3, 1e-4, 1e-5) are one-argument changes.

**Complete runs.** [`programs/examples/ml/cnn_synthetic.obs`](../programs/examples/ml/cnn_synthetic.obs) trains the baseline on a generated 64 x 64 set in seconds, with no data. [`programs/examples/ml/cnn_images.obs`](../programs/examples/ml/cnn_images.obs) reads image folders (`--data ROOT` for the `train/`, `valid/`, `test/` layout of the 140k Real and Fake Faces dataset, or `--real DIR --fake DIR` for a seeded split) and takes the study's settings as options: `--blocks`, `--dropout`, `--lr`, `--size`, `--batch`, `--epochs` and `--augment`. It prints the parameter count, one line per epoch and the test metrics, and writes the history to a CSV file.

**How it was checked.** Five regression tests (`ml_cnn_*.obs`) and a PyTorch reference.

*Gradients.* `ml_cnn_gradcheck.obs` compares backpropagation with central finite differences for every layer type, alone and stacked, and for a three-block network. It runs on the float64 build of the same code (`CnnModel->NewReference`), because float32 differences cannot resolve a gradient better than about 1e-3: with a step of 1e-5 a correct backward pass agrees to better than 1e-7. Measured over about 2,400 parameters and 3,100 input pixels, with the error defined as `|analytic - numeric| / max(|analytic| + |numeric|, 1e-4)`, the worst was 9.1e-8 for a parameter and 5.7e-8 for an input pixel, against a bound of 1e-6. Dropout is checked in training mode with the mask replayed.

*PyTorch parity.* `tools/ml/cnn_parity.py` (PyTorch, CPU, float32) draws weights, inputs and labels from a fixed seed, runs forward and backward, and writes text files (`programs/regression/data/cnn_parity/`, about 2.4 MB). `ml_cnn_parity.obs` loads the same weights and compares the loss, the logits, every parameter gradient, the gradient with respect to the input and the output of each layer. Each difference is `max |ours - torch| / max |torch|` over the tensor:

| Case | Parameters | loss | logits | parameter gradients | input gradient | layer outputs |
|---|---|---|---|---|---|---|
| Conv 3x3 valid | 157 | 1.1e-7 | 3.8e-7 | 2.4e-7 | 2.3e-7 | 3.8e-7 |
| Conv 3x3 same | 175 | 1.0e-7 | 1.2e-7 | 3.2e-7 | 2.0e-7 | 2.3e-7 |
| Conv 4x4 same (even kernel) | 95 | 0.4e-7 | 1.2e-7 | 1.9e-7 | 2.1e-7 | 1.2e-7 |
| Conv 5x5 stride 2 | 265 | 0.6e-7 | 8.3e-7 | 5.0e-7 | 1.4e-7 | 8.3e-7 |
| Conv 1x1 | 97 | 0.5e-7 | 1.0e-7 | 2.8e-7 | 1.4e-7 | 1.0e-7 |
| Conv + ReLU | 79 | 0.3e-7 | 1.2e-7 | 1.5e-7 | 0.9e-7 | 1.6e-7 |
| MaxPool 2, odd input | 39 | 0.4e-7 | 2.0e-7 | 1.8e-7 | 1.5e-7 | 2.0e-7 |
| MaxPool 3, stride 2 | 25 | 0.8e-7 | 0.0e-7 | 0.8e-7 | 0.5e-7 | 0.0e-7 |
| Dense + ReLU | 251 | 0.1e-7 | 0.0e-7 | 1.3e-7 | 1.5e-7 | 0.0e-7 |
| Dropout (evaluation mode) | 109 | 0.0e-7 | 0.7e-7 | 2.9e-7 | 2.0e-7 | 0.7e-7 |
| **Baseline at 32 x 32** | 56,609 | 0.1e-7 | 3.8e-7 | 8.3e-7 | 1.4e-7 | 7.5e-7 |

Both sides are float32 but sum in different orders, which costs a few units of 1.2e-7 per accumulation (up to 2,304 products here), so the differences are a few ulps. The test allows 2e-5 per layer and 5e-5 for the whole network. Dropout is compared in evaluation mode only, since PyTorch's random numbers are not ours; its mask, scaling and backward are checked by the gradient check and by exact-value tests (`ml_cnn_edges.obs`).

*Training curve.* `train_baseline32` starts PyTorch and `ml_cnn` from the same weights, feeds both the same batches in the same order and takes 20 Adam steps (learning rate 1e-3). The loss falls from 0.721750 to 0.156777 in both; the worst per-step difference is 3.8e-7 (relative), and the weights after the 20 steps differ by 2.0e-5 relative to their scale (Adam divides by `sqrt(v)`, so entries with a tiny gradient move by more than the gradient difference). The test allows 1e-4 for the loss and 1e-3 for the weights. At 64 x 64 and above a float32 curve is not a fair comparison, because Adam amplifies rounding: in an experiment with identical weights and batches, PyTorch float32 differed from PyTorch float64 by 5e-4 after 20 steps at 64 x 64 and by 6% at 128 x 128, while this engine's float32 run differed from float64 by 4e-3 and 2e-4 respectively, and this engine's float64 build matched PyTorch float64 to 4e-16. So `ml_cnn_parity64.obs` compares the float64 build against PyTorch float64 (any wrong formula shows), with a loose bound for float32.

*Edge cases.* `ml_cnn_edges.obs`: parameter counts against the closed form (including the 5,561,633 above and variants at 64, 96, 128 and 224 pixels, 2 to 4 blocks, `SAME` padding), odd sizes, 1 and 3 channels, a batch of 1, loss values worked out by hand, dropout (same seed same masks, scaling, rate, identity in evaluation, replay), max-pool ties, one SGD step and the first Adam step, initializer limits, bit-exact `Save` / `Load`, and a list of bad inputs that must answer a failure value. `ml_cnn_dataset.obs`: the dataset, split, staging and augmentation (a flip mirrors, brightness multiplies, a rotation fills the corners with zeros, each fires at about its probability and repeats for a seed and key), BMP files, a corrupt file, and the trainer's history and metrics. `ml_cnn_train.obs`: the baseline on the synthetic set reaches at least 95% on the validation and the test sets (it reaches 100%).

*Repeatability.* A seeded run gives the same bits every time at a fixed layer-thread count: the pool hands each thread a fixed block of the batch, the dropout masks and the augmentations are functions of the seed and the position, and `libobjk_ml` fixes the cache sizes Eigen cuts a matrix product into blocks by (32 KiB, 256 KiB and 2 MiB, Eigen's own fallback) instead of letting Eigen read them from the CPU. The last one was a defect: Eigen asks the core that happens to run the first product, so on a CPU with two kinds of core (an i9-14900HX: 48 KiB of L1 on a performance core, 32 KiB on an efficiency core) a run that started on the other kind summed in another order and ended at 0.138356 where the usual run ended at 0.138337, mostly on a loaded machine. Fixing the sizes costs no speed (`cnn_speed.obs`, 64 to 224 pixels, within the run-to-run noise of that machine). `ml_cnn_train.obs` sets 4 layer threads, prints every loss with all its digits, and trains one model twice in the process, the second time with eight busy threads competing, requiring identical histories; `tools/ml/cnn_repeat.sh` (Linux) is the check between processes: one run pinned to each kind of core, then rounds of 8 copies at once on three CPUs that include one of each kind, every output identical. Results still differ between thread counts (the per-thread gradient sums are added in another order), between compilers and between x64 and ARM64, so set `CnnRuntime->SetThreads` for a result that must match another machine of the same kind.

**Speed.** `TrainBatch` (forward, backward and an Adam step) on a batch of 64 images, 3 blocks, Dense 128, 8 threads, Ryzen 9 7950X3D, Windows, MSVC `/O2` without `/arch` (SSE2: the release binaries must run on any x64 CPU), measured from Objeck over 3 to 5 batches after a warm-up:

| Image size | Parameters | 1 thread | 8 threads | Forward only, 8 threads |
|---|---|---|---|---|
| 64 x 64 | 318,753 | 0.136 s / batch (469 images/s) | 0.027 s (2,385 images/s) | 0.011 s (5,979 images/s) |
| 224 x 224 | 5,561,633 | 2.12 s (30 images/s) | 0.447 s (143 images/s) | 0.182 s (352 images/s) |

At 143 images/s an epoch of 100,000 images at 224 x 224 takes about 11.7 minutes of training, plus about a minute to validate 20,000 images; ten epochs are about 2.1 hours. At 64 x 64 an epoch of 100,000 images is 42 seconds. The same code compiled with `/arch:AVX2` ran 1.7 times faster on one thread and about 1.3 times faster on eight (a standalone harness, not a shipped option), so the convolutions are limited by memory traffic (im2col, ReLU and pooling over tensors of tens of megabytes) as much as by arithmetic; a CUDA backend is the way to a large step.

**Platforms.** Built and tested on Windows x64 (MSVC). The sources also compile cleanly with `g++ 13 -std=c++17 -O3 -Wall -Wextra` on Ubuntu 24.04 (WSL2), where a standalone harness gives the same losses to six digits as the Windows build (0.686856 at 64 x 64, 0.698541 at 224 x 224) and a gradient error of 2e-8. Linux and macOS (x64, arm64) and Windows arm64 were not built or run as part of this work; the code is standard C++14 with Eigen and `std::thread` and is built by the existing `libobjk_ml` project files and scripts, which is what CI exercises.

#### The optional CUDA backend

The same model can run on an NVIDIA GPU. It is **optional and is not shipped**: Objeck's releases and CI build no CUDA code, `libobjk_ml` links nothing from CUDA and does not need it to load, and without the extra library every model simply stays on the CPU, which is the default. The GPU code is a separate shared library, `libobjk_ml_cuda` (`core/lib/matrix/cuda/`: the kernels and the cuBLAS calls in `objk_ml_cuda.cu`, the C interface in `objk_ml_cuda.h`), that `libobjk_ml` loads on demand with `LoadLibrary` / `dlopen` the first time a `"cuda"` device is asked for.

```ruby
use System.ML.Cnn;

CnnRuntime->GetDevices()->PrintLine();      # "cpu", "cuda:0 NVIDIA GeForce RTX 4090 (24563 MB, compute capability 8.9)"
model := CnnModel->Baseline(224, 3, 0.1, 128, 0.0001, 42);
if(model->SetDevice("cuda")) {              # or "cuda:1"; "cpu" moves it back
  "on {$model->GetDevice()}"->PrintLine();
}
else {
  "staying on the CPU: {$model->GetError()}"->PrintLine();   # no library, no GPU, out of memory ...
};
trainer := CnnTrainer->New(model, train, validation, 64, 42);  # unchanged: the same trainer, history and metrics
```

`CnnRuntime->HasCuda()`, `CudaDeviceCount()`, `CudaStatus()` (why not), `CudaFreeMemory(index)` and `GetDevices()` describe what is there; `CnnModel->SetDevice(name)`, `GetDevice()` and `GetDeviceMemory()` (the GPU bytes the model holds) place it. A refused `SetDevice` answers `false`, says why in `GetError()` and leaves the model where it was; nothing crashes. A model can move at any time and keeps its weights (the Adam moments restart from zero). `Save` and `Load` write the same bytes on both devices, so a model trained on the GPU loads on the CPU and the other way round. `programs/examples/ml/cnn_images.obs` takes `--device cuda`, and `tools/ml/cnn_speed.obs` measures images per second.

**What it needs.** An NVIDIA GPU of compute capability 7.5 or newer (Turing and later) with a current driver, and the CUDA Toolkit 12.x or 13.x to build it (nvcc and cuBLAS; **cuDNN is not used**). At run time `libobjk_ml_cuda` needs `cublas64_*.dll` (Windows, found through `CUDA_PATH`) or `libcublas.so` (Linux, on the loader path).

**Building it.** By hand, never as part of the Objeck build:

```
core\lib\matrix\cuda\build_cuda.cmd [output-dir]     (Windows)
core/lib/matrix/cuda/build_cuda.sh [output-dir]      (Linux)
```

then copy `libobjk_ml_cuda.dll` / `.so` next to `libobjk_ml` (for a release tree, `lib/native`), or set the environment variable `OBJK_CUDA_LIB` to its full path. The script builds machine code for compute capabilities 7.5 to 9.0 and 12.0 and PTX for newer GPUs (`CUDA_ARCHS` changes the list). Host compiler: CUDA 13.1 accepts only the Visual Studio 2019 and 2022 compilers (`_MSC_VER` below 1950) and refuses the v145 toolset of Visual Studio 2026 (`unsupported Microsoft Visual Studio version`). That IDE still installs the v143 toolset beside it, which is what `build_cuda.cmd` selects (`vcvarsall.bat amd64 -vcvars_ver=14.4`), so `-allow-unsupported-compiler` is not needed; `VC_TOOLSET` and `VCVARSALL` override the choice.

**How it works.** The model keeps its weights, activations and gradients on the GPU between layers; per batch only the images and labels go in and the loss and logits come out. Convolution is an im2col kernel and `cublasSgemmStridedBatched` (one matrix multiply per image, launched as a batch), its input gradient a batched multiply and a gather (`col2im`), its weight gradient a batched multiply into per-image partial sums that a kernel adds in a fixed order; dense layers are `cublasSgemm`; max pooling, ReLU, bias, dropout, the loss and the Adam and SGD updates are small CUDA kernels. Nothing uses atomic additions on floats, so a run repeats bit for bit on the same GPU and driver. Dropout draws the CPU engine's counter-based mask (same seed, same forward-pass counter, same element index, compared in double), so a given seed drops the same activations on both devices. Everything is full FP32: cuBLAS runs in its default math mode, which does not use Tensor Cores. `SetDevice("cuda", true)` allows TF32 instead; it was measured to change the logits by 2e-3 and the gradients by up to 7e-2 (relative to the largest entry) and to give no speed-up on this network (the matrix multiplies are not the bottleneck), so it is not recommended.

**Memory.** A model holds its parameters, gradients and optimizer state plus buffers for the largest batch it has seen: the baseline at 224 x 224 takes 1.1 GB at batch 32, 2.1 GB at 64, 4.2 GB at 128 and 8.2 GB at 256 (`GetDeviceMemory()`). A batch that does not fit answers `-1.0` and "out of GPU memory: a batch of N needs about X MB and Y MB are free" and leaves the model usable with a smaller one. `Close()`, `SetDevice("cpu")` or the end of the program give the memory back; a model left open is released when the library unloads.

**Speed.** `TrainBatch` and `Predict` from Objeck on random images, batch 64, the baseline (3 blocks, Dense 128), RTX 4090, full FP32, Windows, CUDA 13.1; the CPU is the 8-thread engine above. PyTorch 2.11 (CUDA 12.8 build, cuDNN, TF32 off, Adam) on the same GPU and the same network is the reference. Images per second:

| Image size | CPU train | GPU train (best batch) | PyTorch GPU train | GPU predict | PyTorch GPU predict |
|---|---|---|---|---|---|
| 64 x 64 | 2,393 | 50,181 (57,181 at batch 128) | 45,671 (90,287 at batch 128) | 99,585 | 191,913 |
| 128 x 128 | 492 | 11,433 (11,907 at batch 32) | 27,244 | 20,461 | 81,671 |
| 224 x 224 | 114 (143 in the table above) | 3,412 (batch 64) | 7,792 | 5,891 | 22,565 |

Training 100,000 images takes about 2.0 s at 64 x 64, 8.7 s at 128 x 128 and 29 s at 224 x 224 on the GPU (batch 64), against 42 s, 3.4 minutes and 14.6 minutes on the CPU: 21 times faster at 64 x 64, 23 times at 128 and 30 times at 224. Training is 1.1 times as fast as PyTorch's cuDNN at 64 x 64 and about 2.4 times slower at 128 and 224 pixels, prediction 2 to 4 times slower; the layer timings show the three convolutions taking about 80% of a 224 x 224 step, which is the price of an im2col matrix multiply that writes a column tensor 9 times the size of the image, where cuDNN convolves directly. Prediction from `Float[]` is limited by the host: converting and copying 38 MB of doubles per batch of 64 takes about as long as the GPU does the forward pass, and training from 8-bit staged pixels is within 1% of training from `Float[]` at 224 x 224 (the "staged train" figure of `cnn_speed.obs`). Decoding and augmenting real image files (OpenCV) stays on the CPU and bounds a real epoch; `cnn_images.obs --cache` keeps decoded images in memory.

**How the GPU backend was checked.** Three tests that print `SKIP` and exit 0 where there is no CUDA library or device (they are inert on CI), and one that runs only there.

*Against PyTorch and the CPU engine.* `ml_cnn_cuda_parity.obs` runs the cases of `ml_cnn_parity.obs` (every layer type alone, the baseline at 32 x 32, 20 Adam steps) on the GPU and on the CPU engine and compares each with PyTorch and with each other, on the loss, the logits, every parameter gradient, the input gradient and each layer's output. Largest difference over the cases, `max |a - b| / max |b|` per tensor, in units of 1e-7 (float32 rounding is 1.2e-7):

| | loss | logits | parameter gradients | input gradient | layer outputs |
|---|---|---|---|---|---|
| GPU vs PyTorch (CPU fixtures) | 0.8 | 4.6 | 7.2 | 2.3 | 6.5 |
| GPU vs PyTorch on the GPU (`cnn_parity.py --device cuda`) | 0.9 | 3.8 | 7.0 | 2.0 | 5.4 |
| GPU vs the CPU engine | 1.4 | 10.0 | 5.6 | 2.0 | 10.0 |
| CPU engine vs PyTorch (for scale) | 1.1 | 8.3 | 8.1 | 2.3 | 8.3 |

The GPU is as close to PyTorch as the CPU engine is. The test allows 2e-5 per layer and 5e-5 for the network, the tolerances of the CPU test, which are 100 to 400 times the measurement: float32 sums of up to 2,304 products in a different order (cuBLAS, Eigen, PyTorch) differ by a few ulps, and the GPU also fuses a multiply and an add that the CPU does not. The 20 Adam steps of `train_baseline32` agree with PyTorch to 9e-7 per step (loss) and 5e-5 in the final weights, and with the CPU engine to 1e-6 and 7e-5. At larger sizes (`cnn_parity.py --large --float64`, `ml_cnn_cuda_parity.obs <dir> large`, not committed: megabytes) the baseline at 64 x 64 agrees with PyTorch to 8e-7 (gradients) and at 224 x 224 to 2.1e-6 (gradients) and 1.4e-7 (input gradient). Against a float32 PyTorch reference the 224 x 224 gradients differ by 2.9e-3 and the input gradient by 6e-2, **for the CPU engine and the GPU alike**: PyTorch's own float32 run differs from its float64 run by exactly that much (a ReLU input within rounding of zero flips sign with the summation order, and over 800,000 activations per image a few do), so the float64 reference is the one to compare with. In a 20-step Adam run at 64 x 64 the GPU follows PyTorch to 8e-5 per step and 5e-3 in the weights, and the CPU engine to 4.2e-3 and 3.9e-2: Adam amplifies the float32 noise of near-zero gradients, and it is the CPU engine's trajectory that drifts there (not investigated further; it does not depend on the thread count).

*Unit tests.* `ml_cnn_cuda.obs` compares the GPU with a CPU twin of the same seed for: the device list, selection, refusal and the move back; odd and non-square sizes, 1, 2 and 3 channels, a 1 x 1 image, a kernel as large as the image, stride 3, an even `SAME` kernel, overlapping pooling windows, batches of 1, 3 and 6 (worst 1.1e-6); dropout (the same seed gives the same mask on two GPU models and on the CPU, element for element, another seed another mask, `ResetDropout` replays, the rate and the scaling are right, training-mode gradients agree); 20 Adam steps from the same weights and batches following the CPU loss curve step by step (worst 8e-8 relative), SGD with momentum, `SetLearningRate`; two GPU models trained alike being identical bit for bit; `Save` and `Load` between devices in both directions (weights bit-identical, predictions equal to 1e-7); four models alive and trained in turn, each equal to its twin; memory returned to its baseline after repeated create, train and close cycles and after `SetDevice("cpu")`; a batch of 400 that needs 55 GB answering `-1.0` with a reason and leaving the model working; bad arguments refused as on the CPU; and a 20-epoch `CnnTrainer` run on the synthetic texture set that reaches 100% validation and test accuracy on both devices (3.0 s on the CPU, 0.4 s on the GPU). `ml_cnn_cuda_fallback.obs` is the other half and runs wherever CUDA is *absent*, CI included: no device is counted, the reason is given, `SetDevice("cuda")` is refused, and a model refused the GPU trains exactly as one that never asked.

*Not verified.* The whole path through Objeck (tests, speed, parity) was run on Windows x64 with an RTX 4090 (compute capability 8.9, driver 621.24, CUDA 13.1) only. On Linux (Ubuntu 24.04 under WSL2, g++ 13, CUDA 13.1, the same GPU) `build_cuda.sh` builds the library and a standalone C++ program that loads it with `dlopen` trains the baseline through it next to the CPU engine, agreeing to 1.2e-4 over 20 Adam steps on random labels; `libobjk_ml`'s own loader compiles there but was not run, and macOS has no CUDA. No other GPU generation, no multi-GPU machine and no older toolkit were tried; TF32 was measured on one batch only.

### Sparse matrices (System.ML.SparseMatrix)

`System.ML.SparseMatrix` is a compressed-sparse-row matrix held in native memory, for data such as bag-of-words and TF-IDF where almost every entry is zero. It is part of `ml.obl` (`-lib ml,gen_collect,csv`). Full reference: [ai_sections/ml_sparse.md](ai_sections/ml_sparse.md).

### Gradient boosting (System.ML.Boost)

Design and measurements: [ai_sections/ml_boost.md](ai_sections/ml_boost.md).

**Experimental: API may change.** `System.ML.Boost` adds gradient boosted trees: `GradientBoostingRegressor` (squared, absolute and Huber loss) and `GradientBoostingClassifier` (binary logistic and multiclass softmax). It is pure Objeck in its own library; compile with `-lib ml_boost,ml,gen_collect,csv` (`@ai` includes it). The trees are XGBoost's second-order trees, grown level by level; the classifier implements `ScoreModel`, so a binary model drops into `CrossValidation`.

```ruby
use System.ML;
use System.ML.Boost;

class BoostDemo {
  # y = a^2 + 0.5 b on seeded random rows
  function : Fill(rand : System.ML.Random, X : Float[,], y : Float[]) ~ Nil {
    each(i : y) {
      X[i, 0] := 2.0 * rand->NextReal() - 1.0;
      X[i, 1] := 2.0 * rand->NextReal() - 1.0;
      y[i] := X[i, 0] * X[i, 0] + 0.5 * X[i, 1];
    };
  }

  function : Main(args : String[]) ~ Nil {
    rand := System.ML.Random->New(7);
    train_x := Float->New[300, 2];
    train_y := Float->New[300];
    test_x := Float->New[100, 2];
    test_y := Float->New[100];
    Fill(rand, train_x, train_y);
    Fill(rand, test_x, test_y);

    model := GradientBoostingRegressor->New(100, 0.1, 3, 42);   # stages, learning rate, max depth, seed
    model->SetSubsample(0.8);
    if(<>model->Fit(train_x, train_y)) {
      "fit refused: {$model->GetError()}"->PrintLine();
      return;
    };
    "stages {$model->GetNumStages()}, test mean squared error {$model->Score(test_x, test_y)}"->PrintLine();
    importance := model->GetFeatureImportances();
    each(j : importance) {
      "feature {$j}: importance {$importance[j]}"->PrintLine();
    };
  }
}
```

```
stages 100, test mean squared error 0.001871
feature 0: importance 0.470712
feature 1: importance 0.529288
```

- **Classification.** `GradientBoostingClassifier->New(60, 0.1, 3, 42)`; `Fit(X, labels)` takes `Int` labels (two classes use the logistic loss, more use softmax), `PredictProba(X)` returns one row per sample, `Predict(X)` the labels, `Score(X, labels)` the accuracy and `LogLoss(X, labels)`. Use `SetLambda(1.0)` for classifiers, as XGBoost does by default.
- **Loss.** `GradientBoostingRegressor->New(BoostLoss->HUBER, 100, 0.1, 3, 42)`; `SQUARED` is the default, `ABSOLUTE` and `HUBER` are the robust options.
- **Early stopping and staged predictions.** `SetEarlyStopping(patience, held_out_share)` or `Fit(X, y, Xv, yv)` with a validation set; `StagedPredict(X)` returns the prediction after every stage.
- **Other settings.** `SetMinSamplesLeaf`, `SetSubsample`, `SetColumnSample`, `SetLambda`, `SetMinSplitGain`, `SetMinChildWeight` and `SetHistogram(bins)` (approximate splits on a histogram). A setter returns `false` and sets `GetError()` for a value it refuses; `Fit` returns `false` rather than ending the program. A `NaN` feature is a missing value; a `NaN` target is refused.
- **Model files.** `Store(file)` and `GradientBoostingClassifier->Load(file)` (or `Export` and `Import` for a string); `Load` returns `Nil` for a missing, damaged or wrong-kind file.

Limits: trees grow level by level to `max_depth` (1 to 30), there are no categorical features or monotone constraints, training is single threaded, and a loaded model predicts but cannot be refitted. The tests compare against numbers from scikit-learn and XGBoost generated by `programs/regression/ml_boost_ref/boost_ref.py` (`ml_boost_accuracy`); the classifier at `lambda` 0 agrees only loosely, because tiny arithmetic differences move a tree choice. A longer program is [`programs/examples/ml/gradient_boosting.obs`](../programs/examples/ml/gradient_boosting.obs).

### Time series forecasting (System.ML.TimeSeries)

Full reference: [ai_sections/ml_timeseries.md](ai_sections/ml_timeseries.md).

**Experimental: API may change.** `System.ML.TimeSeries` forecasts one numeric series with a prediction interval around every forecast: benchmark forecasters, exponential smoothing (simple, Holt, damped Holt, Holt-Winters), ARIMA with optional seasonal differencing, automatic selection, and rolling-origin evaluation. It also has what a forecasting workflow needs around the models: a container with a missing-value policy, transforms and a classical decomposition, autocorrelation, and an augmented Dickey-Fuller test. It is pure Objeck in one library, `ml_timeseries`, which needs only `gen_collect` (`-lib ml_timeseries,gen_collect`, or `@ai`).

A model is fitted with `Fit` and used with `Forecast`. Nothing ends the program on bad input: `Fit` returns `false` and `GetError()` says why (a missing value, a series that is too short), and helpers return `Nil` or `NaN`. Results are deterministic.

```ruby
use System.ML.TimeSeries;

class Forecasting {
  function : Main(args : String[]) ~ Nil {
    # n, level, slope, amplitude, period, noise sd, seed
    y := TimeSeries->New(Simulate->TrendSeasonal(120, 20.0, 0.3, 5.0, 12, 0.5, 15));
    hw := ExponentialSmoothing->HoltWinters(12, false);
    if(<>hw->Fit(y)) {
      hw->GetError()->PrintLine();
      return;
    };

    f := hw->Forecast(6, 0.9);        # 6 steps ahead, 90% interval
    m := f->GetMean();
    lo := f->GetLower();
    hi := f->GetUpper();
    each(i : 6) {
      "+{$i + 1}: {$m[i]}  [{$lo[i]}, {$hi[i]}]"->PrintLine();
    };

    # walk-forward check: fit on 60 values, forecast 6, move the origin 6, refit
    cv := Evaluation->RollingOrigin(hw, y, 60, 6, 6, 0.9, 12);
    "{$cv->GetFolds()} folds: MAE {$cv->GetMae()}  RMSE {$cv->GetRmse()}  MASE {$cv->GetMase()}"->PrintLine();
  }
}
```

```
+1: 56.339340  [55.452744, 57.225937]
+2: 58.839322  [57.950277, 59.728366]
+3: 60.825144  [59.933409, 61.716878]
+4: 61.889253  [60.994577, 62.783929]
+5: 61.525722  [60.627842, 62.423601]
+6: 59.881050  [58.979696, 60.782403]
10 folds: MAE 0.417388  RMSE 0.542908  MASE 0.114954
```

Look at the data, then let the library choose:

```ruby
use System.ML.TimeSeries;

class Choosing {
  function : Main(args : String[]) ~ Nil {
    values := Simulate->TrendSeasonal(72, 100.0, 1.5, 12.0, 12, 2.0, 2026);
    adf := Stationarity->Adf(values, -1, "c");     # -1: choose the lag count by AIC
    "ADF {$adf->GetStatistic()}, 5% value {$adf->GetCritical(0.05)}, stationary {$adf->IsStationary(0.05)}"->PrintLine();

    y := TimeSeries->New(Simulate->RandomWalk(200, 0.3, 1.0, 17));
    auto := AutoArima->New(2, 2, 2, 1, SelectionCriterion->Kind->AICC);   # max p, max q, max d, period (1 = none), criterion
    if(auto->Fit(y)) {
      "{$auto->GetName()}, criterion {$auto->GetBestCriterion()}"->PrintLine();
      f := auto->Forecast(3, 0.95);
      m := f->GetMean();
      each(i : m) {
        "+{$i + 1}: {$m[i]}"->PrintLine();
      };
    };
  }
}
```

```
ADF 0.591916, 5% value -2.911939, stationary false
AutoARIMA(1,1,1), criterion 539.577740
+1: 62.054499
+2: 62.344310
+3: 62.653396
```

- **Container.** `TimeSeries->New(values)` or `New(values, times)`, `SetPeriod(Frequency->Monthly())`, `Check()`, and `Impute(TimeSeries->Missing->LINEAR)` (also `FORWARD`, `MEAN`, `ZERO`, `DROP`). The models refuse a series with a `NaN`; fill it first.
- **Models** (all implement `Forecaster`): `BaselineForecaster` (naive, seasonal naive, drift, mean, moving average), `ExponentialSmoothing` (`Simple()`, `Holt(damped)`, `HoltWinters(period, multiplicative)`), `ArimaModel->New(p, d, q)` or `New(p, d, q, D, period)`, and the selectors `AutoArima` and `AutoEts`.
- **Tools.** `SeriesTransform` (`Diff`, `BoxCox`, `Decompose`, rolling statistics, lag matrices), `Acf` (`Compute`, `Partial`, `LjungBox`), `Stationarity` (`Adf`, `SuggestDiff`), `ForecastMetrics` (`Mae`, `Rmse`, `Mape`, `Smape`, `Mase`, `Coverage`) and `Evaluation->RollingOrigin`, which copies the model per fold and never changes the one you pass.
- **Accuracy.** The regression tests (`ml_timeseries_transform`, `_smoothing`, `_arima`, `_eval`, `_edges`) compare the library against numbers computed by statsmodels, scipy and numpy (`programs/regression/ml_timeseries_ref/gen_reference.py`). The ACF, ADF, decomposition and fixed-parameter smoothing recursions agree to rounding; ARIMA agrees with a conditional-least-squares reference, and with statsmodels' maximum-likelihood fit only to about 0.03 on the coefficients.

Limits:

- **One series, evenly spaced.** There are no exogenous regressors and no multivariate models; timestamps are kept but the models treat observations as equally spaced.
- **Exponential smoothing** is the additive-error family: no multiplicative trend, no multiplicative-error models. The initial states come from a fixed rule, so the fit is not the exact state-space maximum likelihood, and the multiplicative-season interval is an approximation.
- **ARIMA** is conditional least squares, not exact maximum likelihood. The seasonal part is differencing only (no seasonal AR or MA terms, so the common "airline" model is not available); check residuals with `Acf->LjungBox`. Intervals do not include coefficient uncertainty.
- **Stationarity.** `Adf` gives a statistic and critical values but no p-value, and there is no KPSS test. `SuggestDiff` is a heuristic for a first guess.
- Results are deterministic on a platform; across platforms compare with a tolerance, not for equality.

A whole workflow (decompose, test, compare four models by walk-forward evaluation, forecast, let `AutoArima` choose) is [`programs/examples/ml/timeseries_forecast.obs`](../programs/examples/ml/timeseries_forecast.obs).

### Statistics (System.Stats)

Classical statistics for the analysis that comes before (or instead of) a model: descriptive statistics, t-tests with confidence intervals and effect sizes, Pearson correlation with a p-value, and an ordinary least squares fit with the full `statsmodels`-style summary. It is `stats.obl` (`-lib stats,gen_collect` or `-lib "@ai"`) and needs nothing from `System.ML`. No call ends the program on bad input: a `Float` function returns NaN, and a result object comes back with `IsValid()` false and `GetError()` saying why (Nil, a single value, zero variance, mismatched lengths, NaN or infinity, a confidence level outside (0, 1), a rank-deficient design).

| Class | What it does |
|---|---|
| `Stats` | `Mean`, `Variance` (n - 1), `PopulationVariance`, `StdDev`, `StdError`, `Covariance`, `Median`, `Sum` |
| `TTest` | `OneSample(x, mu)`, `TwoSample(x, y)` (Student, pooled variance), `Welch(x, y)`, `Paired(x, y)`; each takes an optional confidence level (default 0.95) and returns a `TTestResult` |
| `TTestResult` | `GetT`, `GetDf`, `GetP` (two-sided), `GetMeanDiff`, `GetCiLow`, `GetCiHigh`, `GetCohenD`, `GetHedgesG`, `GetN1`, `GetN2`, `IsSignificant(alpha)`, `ToString` |
| `Correlation` | `Pearson(x, y)` with a p-value (Student t, n - 2 df) and a Fisher-z interval, as a `CorrelationResult` |
| `OLS` | `Fit(X, y, add_intercept)` and `Fit(X, y, add_intercept, names)` by Householder QR, as an `OLSResult` |
| `OLSResult` | `GetCoefficients`, `GetStdErrors`, `GetTStats`, `GetPValues`, `GetConfInt(level)`, `GetRSquared`, `GetAdjustedRSquared`, `GetResidualStdError`, `GetFStat`, `GetFPValue`, `GetAIC`, `GetBIC`, `GetLogLikelihood`, `GetResiduals`, `GetFitted`, `GetCovariance`, `Predict(X)`, `ToString` (the summary table) |
| `Design` | `AddIntercept`, `Column`, `HStack`, `Levels`, `Dummies` (0/1 columns, first sorted level is the reference) and `DummiesFor` (explicit level order) |
| `Dist` | the building blocks: `StudentTwoSidedP`, `StudentCdf`, `StudentQuantile`, `NormalCdf`, `NormalQuantile`, `ChiSquareCdf`/`Sf`, `FCdf`/`Sf`, `BetaInc`, `GammaInc`, `LogGamma` |

```ruby
use System.Stats;

class Demo {
  function : Main(args : String[]) ~ Nil {
    genuine := [52.0, 61.5, 48.2, 70.1, 55.3, 49.9, 66.0, 58.4];
    fake := [40.2, 45.8, 52.1, 38.9, 47.5, 44.0, 50.3, 41.7];

    r := TTest->Welch(genuine, fake);          # unequal variances; the safer default
    r->ToString()->PrintLine();                # t, df, p, mean diff, 95% CI, Cohen d, Hedges g
    if(r->IsValid() & r->IsSignificant(0.05)) {
      "difference {$r->GetMeanDiff()} (95% CI {$r->GetCiLow()} to {$r->GetCiHigh()}), g = {$r->GetHedgesG()}"->PrintLine();
    };

    # regression with a categorical predictor: an intercept, a numeric column and 0/1 columns
    length := [10.0, 25.0, 31.0, 12.0, 40.0, 22.0, 35.0, 18.0, 29.0, 44.0];
    kind := ["a", "b", "c", "a", "b", "c", "a", "b", "c", "a"];
    rating := [2.0, 3.1, 4.2, 2.4, 3.9, 3.8, 3.3, 3.0, 4.6, 4.1];
    X := Design->HStack(Design->Column(length), Design->Dummies(kind));
    fit := OLS->Fit(X, rating, true, ["length", "kind_b", "kind_c"]);
    fit->ToString()->PrintLine();              # coef, std err, t, P>|t|, 95% CI, R-squared, F, AIC, BIC
    fit->GetPValues()[1]->PrintLine();         # a Float[], one p-value per coefficient
  }
}
```

Conventions worth knowing. The mean difference is the first group minus the second, and the confidence interval is for that difference (for a one-sample test, mean minus the hypothesised mean). Cohen's d divides by the pooled standard deviation (one-sample: the sample's; paired: that of the differences), and Hedges' g multiplies it by the exact correction `Gamma(df/2) / (sqrt(df/2) * Gamma((df-1)/2))` (`Dist->HedgesJ`, about `1 - 3 / (4 df - 1)`); the Welch test reports the same pooled-sd d and g as the Student test. A regression with an intercept uses the centred total sum of squares and tests against the intercept-only model; without one it uses the uncentred sum and `df_model = k`, as `statsmodels` does, and AIC and BIC count one parameter per coefficient, also as `statsmodels` does. Put every level of a categorical variable beside an intercept and the fit is refused as rank deficient (the dummy trap); `Design->Dummies` drops the first level for that reason.

The p-values come from the regularized incomplete beta function (continued fraction, Lentz), so they stay accurate in the far tail (`p = 7e-18` is `7e-18`, not 0) and for large degrees of freedom. Every distribution function is tested against `scipy` at small and large df.

A short program with a test, a correlation and a fitted line is [`programs/examples/libraries/stats.obs`](../programs/examples/libraries/stats.obs).

### Plotting (System.Plot)

A matplotlib-shaped plotting library (scatter, histogram, line, bars, heatmap, confusion matrix, box plot, ROC and precision-recall curves, annotations, subplots) that writes standalone SVG 1.1: no display, no native library, no script, no font file. It is `plot.obl` (`-lib plot,gen_collect` or `-lib "@ai"`) and needs nothing from `System.ML`, so a figure can come from any `Float[]`. A `Figure` holds one or more `Axes`; `fig->Save("a.svg")` writes the file and `fig->ToSvg()` returns the text. Every coordinate is written with one decimal and nothing depends on the clock, a locale or a font, so the same data gives the same bytes on every platform and a chart can be compared against a golden file in a test. `System.ML.Lab.Chart` (the line and bar writer behind `ResultTable->ToChart`) is unchanged and still the one-call API for experiment tables; `System.Plot` is the general one. Design: [`docs/PLOT_DESIGN.md`](PLOT_DESIGN.md).

```ruby
use System.Plot;

# a scatter plot, one series per class; the legend lists the named series
fig := Figure->New(800, 480);
ax := fig->GetAxes();
ax->SetTitle("Two classes");
ax->SetXLabel("feature 1");
ax->SetYLabel("feature 2");
ax->Scatter("class A", xa, ya);
ax->Scatter("class B", xb, yb);
fig->Save("scatter.svg");

# color the points by a third column (a color bar appears) and size them by a fourth
ax->Scatter("", xs, ys, score, weight);       # Nil->As(Float[]) leaves either one out

# a histogram: 20 bins, or 0 for Sturges' rule; the fourth argument true gives density
ax->Hist("residuals", errors, 20);

# lines, bars (grouped, over named categories), log axes, fixed limits
ax->Plot("loss", epochs, loss);
ax->SetCategories(["A", "B", "C"]);
ax->Bar("2026", [4.0, 4.5, 6.0]);
ax->SetLogX(true);
ax->SetYLim(0.0, 1.0);

# a heatmap with its values printed in the cells (row 0 is at the top); a color bar is added
ax->Heatmap(values, ["low", "mid", "high"], ["w", "x", "y", "z"], true, 1);

# a confusion matrix: Metrics->ConfusionMatrix feeds straight in; true shows fractions per row
ax->ConfusionMatrix(Metrics->ConfusionMatrix(predictions, actuals), ["negative", "positive"], false);

# a box plot: one Box call per group, left to right; the whiskers reach the furthest value
# within 1.5 x the interquartile range and the rest are circles; the quartiles are linear
# interpolation between ranks (numpy's default), so Q1 of 1 .. 4 is 1.75
ax->Box("control", control_values);
ax->Box("treated", treated_values);

# ROC and precision-recall from the curve matrices System.ML returns; the legend carries
# the area under the curve (trapezoid rule) or the average precision
ax->RocCurve("model", Metrics->RocCurve(scores, actuals));     # [threshold, FPR, TPR] rows
ax->PrCurve("model", Metrics->PrCurve(scores, actuals));       # [threshold, recall, precision] rows

# text in data coordinates, text with a line pointing at a point, a dashed reference line
ax->Text(1.2, 5.5, "a label");
ax->Annotate("peak", 6.0, 6.0, 4.2, 6.4);                      # text at (4.2, 6.4) pointing at (6, 6)
ax->Reference(0.0, 3.5, 7.0, 3.5);
ax->SetLegendCorner("lower right");

# several plots on one canvas: a rows x cols grid, left to right and top to bottom
board := Figure->New(900, 640);
board->SetTitle("Dashboard");
board->Subplots(2, 2);
board->GetAxes(0, 0)->Scatter("A", xa, ya);
board->GetAxes(0, 1)->Hist("", residuals, 12);
board->Save("dashboard.svg");
```

Bad input never produces a broken picture: a mismatched length, a NaN or infinite value, a non-positive value on a log axis, bars without categories, `Hist` or `Bar` on a log y axis (an empty bin has height 0, which has no log) or an empty axes raise `PlotError`, with a message that says what was wrong; control characters other than tab and line breaks are dropped from titles and labels so the SVG stays valid XML; numbers are always written with a decimal point whatever the C locale says; tick labels carry the decimals their step needs (so a 1-second range of epoch seconds reads 1700000000.2, not float noise) and switch to scientific form below 1e-6 (`try { } on(e : PlotError) { }`). A `Figure` draws into a `PlotScene`, an ordered list of pixel-space primitives (lines, polylines, polygons, rects, circles, text with an anchor), and `SvgWriter` turns that into text; `fig->ToScene()` is the hook a second backend would use. The library is allowed in the web playground, since SVG needs no display. For a window or a raster file there is a second library, `plot_sdl.obl` (below).

A heatmap owns its axes and a box plot cannot share axes with other plots; both refuse otherwise. A confusion matrix's colors run from 0 (the smallest count is only the darkest when it is 0), and a heatmap value that rounds to zero prints as 0.00, never -0.00. `PrCurve` of scores that are all tied is a single point, which is refused with that reason. `RocCurve` and `PrCurve` take the matrix as it is, so `System.Plot` does not link `System.ML` (compile with `-lib ml,plot,gen_collect,csv` only when you call `Metrics`; `PrCurve` is in `System.ML` from the scores PR on). Two complete runs: [`programs/examples/ml/plot_demo.obs`](../programs/examples/ml/plot_demo.obs) writes four files (scatter, colored scatter, histogram, a dashboard), and [`programs/examples/ml/plot_evaluation.obs`](../programs/examples/ml/plot_evaluation.obs) writes the confusion matrix, the ROC curve and a three-panel classifier report. The tests are `plot_svg.obs` (scatter, histogram, line, bars, log axes, subplots) and `plot_svg_more.obs` (box statistics against a hand-worked sample, the legend's AUC against `Metrics->AucRoc`, annotation text, refusals). They check structure (one circle per point, one bar per bin, one box per group, a color bar only when points are colored), the histogram counts against hand-counted bins, the area of a density histogram, geometry (every coordinate inside the viewport) and a byte-for-byte golden per chart under `programs/regression/plot_golden/`; each golden has a control showing that one changed value changes the bytes.

#### In a window, or as a PNG (System.Plot.SDL)

`plot_sdl.obl` draws the same `PlotScene` with SDL2 (`-lib "@plot,gen_collect"`, which is `plot`, `plot_sdl` and `sdl2`). It is separate from `plot.obl` so that SVG-only programs, the web playground and headless CI never need SDL.

```ruby
use System.Plot;
use System.Plot.SDL;

# an interactive window: the wheel zooms about the pointer, dragging with the left button pans,
# the pointer reads out the data position, R resets the view, Escape or closing ends it
PlotWindow->New(fig, "my plot")->Run();      # false when there is no display

# a PNG, with no window and no display: it draws on a software surface
PlotPng->Save(fig, "plot.png");
```

Zoom and pan change the axes' limits (`Axes->Zoom`, `Axes->Pan`, `Axes->DataAt`, `Axes->ResetLimits`) and the scene is rebuilt, so ticks and labels stay sharp; a log axis zooms in log space, so a decade stays a decade; categorical axes and heatmaps do not zoom; a zoom stops short of the float limit (a range narrower than 1e-200, or a log axis reaching 1e-300 or 1e300) instead of failing; `R` returns to the limits the figure chose (`Axes->ResetView`: a ROC plot's -0.02 .. 1.02), not to the data's range, while `Axes->ResetLimits` forgets the limits altogether; a figure that cannot be drawn (a `PlotError` in a frame) resets the view and shows the reason at the bottom of the window instead of ending the program. Everything is clipped to the canvas and a margin before it reaches SDL2_gfx, which takes 16-bit coordinates, so a 200000-pixel line or a billion-pixel dashed line draws correctly and quickly. A rect with no width or no height draws nothing, as in SVG. Text uses SDL_ttf with the shipped `lib/sdl/fonts/lato.ttf` (or `SdlCanvas->SetFont`) and falls back to SDL2_gfx's 8x8 bitmap font when no font file is found. The font is looked for under `OBJECK_LIB_PATH/sdl/fonts/lato.ttf`, then at `../lib/sdl/fonts/lato.ttf` relative to the current directory (the toolchain's `bin` directory under the regression runner); a font that fails to open is not retried on every text. A PNG is not byte-identical across SDL, FreeType and SDL2_gfx versions the way the SVG is, which is why the SVG is the format the golden tests use; the PNG is tested by reading pixels back. A window needs a display; `SDL_VIDEODRIVER=dummy` runs the whole backend without one, which is how it is tested. A complete run is [`programs/examples/ml/plot_window.obs`](../programs/examples/ml/plot_window.obs), tested by `plot_sdl.obs` (exact pixel colors for each primitive, a clip, text, a figure's marker, PNG signature and size, a hidden window driven through zoom, pan, hover, reset and a user close event) and `plot_view.obs` (the zoom and pan arithmetic, with no SDL).

## Classic AI (System.AI)

Search, game playing, optimization and tabular reinforcement learning — `-lib ai` (or the `@ai` alias). All stochastic algorithms are seeded for reproducible runs.

```
obc -src program.obs -lib ai,gen_collect -dest program.obe
```

### Graph Search

```ruby
use System.AI;

graph := Graph->New(6);                # nodes 0..5
graph->AddEdge(0, 1, 1.0);             # directed; add both ways if undirected
graph->AddEdge(1, 2, 1.0);
graph->AddEdge(2, 5, 1.0);
graph->AddEdge(0, 5, 100.0);

# minimum cost
result := Dijkstra->FindPath(graph, 0, 5);
"cost={$result->GetCost()}"->PrintLine();          # 3.0
path := result->GetPath();                          # [0, 1, 2, 5]

# A* with a per-node heuristic (admissible -> same cost, fewer expansions)
heuristic := [3.0, 2.0, 1.0, 0.0, 0.0, 0.0];
result := AStar->FindPath(graph, 0, 5, heuristic);

# fewest hops / reachability
result := BreadthFirst->FindPath(graph, 0, 5);      # takes the direct edge
result := DepthFirst->FindPath(graph, 0, 5);
```

### Game Playing

Implement the `GameState` interface (`GetMoves`, `Apply`, `IsTerminal`, `Evaluate`, `IsMaximizing` — evaluation is always from the maximizing player's perspective), then search it:

```ruby
# perfect play with alpha-beta pruning
searcher := Minimax->New(9);            # depth limit
best := searcher->FindBestMove(state);

# Monte Carlo tree search for bigger branching factors
mcts := MonteCarloTreeSearch->New(2000, 1.414, 7);  # playouts, UCB1 c, seed
best := mcts->FindBestMove(state);
```

### Optimization

```ruby
# genetic algorithm over Bool[] chromosomes: implement FitnessFunction
class OneMax implements FitnessFunction {
  New() {}
  method : public : Fitness(genes : Bool[]) ~ Float {
    count := 0;
    each(i : genes) { if(genes[i]) { count += 1; }; };
    return count->As(Float);
  }
}

ga := GeneticAlgorithm->New(40, 24, 0.02, 0.9, 7);  # pop, genes, mutate, cross, seed
best := ga->Run(OneMax->New(), 80);
"fitness: {$ga->GetBestFitness()}"->PrintLine();    # 24.0
```

```ruby
# simulated annealing / hill climbing over Float[] states: implement EnergyFunction
sa := SimulatedAnnealing->New(10.0, 0.995, 0.5, 7); # temp, cooling, step, seed
best := sa->Run(energy, [-8.0, 9.0], 4000);

hc := HillClimbing->New(0.5, 50, 5.0, 7);           # step, patience, restart range, seed
best := hc->Run(energy, start, 3000);
```

### Reinforcement Learning

Implement the `Environment` interface (`GetNumStates`, `GetNumActions`, `Reset`, `Step`), then train:

```ruby
agent := QLearning->New(0.2, 0.95, 0.2, 7);  # alpha, gamma, epsilon, seed
agent->Train(env, 400, 60);                  # episodes, max steps
best := agent->BestAction(state);

# on-policy variant
sarsa := Sarsa->New(0.2, 0.95, 0.2, 7);
sarsa->Train(env, 400, 60);
```

```ruby
# explicit MDP solved by value iteration
mdp := MarkovDecisionProcess->New(6, 2);     # states, actions
mdp->AddTransition(0, 1, 1, 1.0, -1.0);      # state, action, next, prob, reward
mdp->AddTransition(4, 1, 5, 1.0, 10.0);
mdp->Solve(0.95, 0.000001, 1000);            # gamma, tolerance, max iterations
policy := mdp->GetPolicy();
values := mdp->GetValues();
```

---

## Library Aliases

`-lib` accepts `@`-prefixed aliases that expand to groups of libraries, defined in `lib/configobjk.ini` next to the installed `.obl` files:

```
obc -src program.obs -lib "@ai" -dest program.obe
```

| Alias | Expands to | Use for |
|---|---|---|
| `@std` | `json`, `json_stream`, `net`, `cipher` | everyday networked apps |
| `@web` | `net_h2`, `net_quic`, `web_server`, `json_rpc`, `net_server`, `net`, `json`, `cipher` | HTTP/2, HTTP/3, the embedded server, JSON-RPC |
| `@data` | `xml`, `regex`, `csv`, `query`, `rss`, `misc`, `net`, `json`, `cipher` | parsing and querying structured data |
| `@ml` | `gemini`, `openai`, `ollama`, `ai_api`, `agent`, `actor`, `mcp` and what they need | LLM clients, `API.AI` models and agents |
| `@ai` | `ai`, `ml`, `ml_lab`, `ml_boost`, `ml_vector`, `ml_report`, `ml_verify`, `ml_timeseries`, `stats`, `plot`, `nlp`, `nlp_topics`, `csv`, `json`, and others listed in `configobjk.ini` | local System.ML / System.ML.Lab / System.ML.Boost / System.ML.TimeSeries / System.Stats / System.Plot / System.AI / System.NLP / System.NLP.Topics work |
| `@ai_api` | `ai_api`, `llm_util`, `regex`, `net`, `json`, `cipher`, `misc` | `API.AI`: models, embedders, structured calls, logs |
| `@rag` | `rag`, `rag_adapters`, `ml_vector`, `ai_api` and what it needs, BERT, CLIP and their dependencies | `System.ML.Rag` with the BERT and CLIP embedders |
| `@plot` | `plot`, `plot_sdl`, `sdl2` | charts in a window or as PNG (SVG alone needs only `plot`) |
| `@local_models` | `local_models`, `ai_hub`, `models`, `onnx`, `opencv`, `nlp`, `net`, `json`, `cipher`, `gen_collect` | local text models, the lock file and the model cache |
| `@ai_api_local` | `ai_api_local`, `local_models`, `ai_api`, `llm_util`, `regex`, `ai_hub`, `models`, `onnx`, `opencv`, `nlp`, `net`, `json`, `cipher`, `misc`, `gen_collect` | a local text model as an `API.AI` model (`LocalTextModel`) |
| `@vision` | `opencv`, `onnx`, `local_models`, `ml_clip`, `ml_verify`, `models`, `nlp`, `ai_hub`, `net`, `json`, `cipher` | OpenCV and ONNX inference, BERT text embeddings, CLIP image embeddings and face verification |
| `@cnn` | `ml_cnn`, `ml`, `ml_lab`, `opencv`, `csv`, `json`, `cipher` | `System.ML.Cnn` convolutional networks, image loading and history tables |
| `@game` | `sdl2`, `sdl_game`, `sdl_gl`, `json`, `gen_collect` | SDL games, 2D and OpenGL |

Aliases and explicit names mix in any order, for either `--target` (`-lib "@ai,json"` and `-lib "json,@ai"` are the same). Groups are user-editable: add a section to `configobjk.ini` and reference it as `@yourname`.

A group must be **closed under dependencies** — the linker loads exactly what the group lists and does not chase a member's own dependencies, so a group that omits one fails on every use, even from a program that never touches it.

An unknown alias names the config file and lists the groups it does define. An unresolvable class names the library that would supply it:

```
Error: Unable to resolve external library class: 'Web.HTTP.Server.Request'.
        Add it with '-lib net_server'
```

See [cli_options.md](cli_options.md#library-groups) for the same table alongside the rest of `obc`'s options.

---

## Quick Reference

| Capability | Class | Library | Key |
|---|---|---|---|
| Chat completion | `OpenAIModel`, `OpenAIChatModel` | `@ai_api` | OpenAI |
| Vision (image input) | `OpenAIModel` + `AiPart->Image` | `@ai_api` | OpenAI |
| Realtime audio | `Realtime` | `openai` | OpenAI |
| Speech to text and back | `AiTranscriber`, `AiSynthesizer` | `@ai_api` | The provider's, or None for Ollama |
| Text to speech on this machine | `LocalSynthesizer` | `@ai_api_local` | None |
| Image generation | `Image` | `openai` | OpenAI |
| Text embeddings | `OpenAIEmbedder` | `@ai_api` | OpenAI |
| Content moderation | `Moderation` | `openai` | OpenAI |
| Batch processing | `Batch` | `openai` | OpenAI |
| Generate (text/vision) | `GeminiModel`, `GeminiInteractionModel` | `@ai_api` | Gemini |
| Structured JSON output | `AiOptions::SetSchema` + `AiReply::GetJson` | `@ai_api` | Gemini |
| Search grounding | `AiHostedTool::WebSearch` | `@ai_api` | Gemini |
| Gemini embeddings | `GeminiEmbedder` | `@ai_api` | Gemini |
| File upload | `FileManager` | `gemini` | Gemini |
| Context caching | `CachedContent` | `gemini` | Gemini |
| Local chat models | `OllamaModel` | `@ai_api` | None |
| Local embeddings | `OllamaEmbedder` | `@ai_api` | None |
| Face recognition | `FaceDetector`, `FaceEmbedder` | `local_models` | None |
| Object detection | `ObjectDetector` | `local_models` | None |
| Local SLM | `TextGenerator` | `local_models` | None |
| Image classification | `ImageClassifier` | `local_models` | None |
| Pose estimation | `PoseEstimator` | `local_models` | None |
| Segmentation | `ImageSegmenter` | `local_models` | None |
| Any ONNX model | `Session`, `Tensor` | `models`, `onnx` | None |
| Model served over HTTP | `Client`, `Tensor` | `models`, `inference` | None |
| Either, behind one interface | `Engine`, `OnnxEngine`, `HttpEngine` | `models` + one backend | None |
| Computer vision | `Image`, `VideoCapture` | `opencv` | None |
| Sentiment / TF-IDF | `SentimentAnalyzer`, `TF_IDF` | `nlp` | None |
| Spelling and style features | `SpellChecker`, `TextFeatures` | `nlp` | None |
| BERT tokenization | `WordPieceTokenizer`, `ApiSequenceTokenizer` | `nlp` | None |
| Sentence embeddings (BERT) | `BertEmbedder` | `@local_models` | None |
| Text classification (fine-tuned BERT) | `TextClassifier`, `Prediction` | `@local_models` | None |
| Lock file and model cache | `ModelStore`, `ModelCache` | `@local_models` | Network to add or update (fetch works offline from the cache) |
| Image embeddings (CLIP) and LFW pair scoring | `ClipEncoder`, `ClipPreprocessor`, `FacePairs` | `ml_clip` + `onnx`, `opencv`, `models`, `ml_verify` | A CLIP image ONNX model |
| FAR, FRR, EER, ROC and DET points for a verifier | `Verification`, `VerificationResult`, `Similarity` | `ml_verify` | None |
| Hugging Face Hub downloads | `HubClient` | `ai_hub` + `net`, `json`, `cipher` | Network (cache works offline) |
| Actors, mailboxes and supervisors | `Actor`, `Mailbox`, `Supervisor` | `actor` + `gen_collect`, `concurrent` | None |
| Inference latency, resources and profiles | `Telemetry`, `SeriesStats`, `ProfileStore` | `telemetry` + `gen_collect`, `json` | None |
| Prompt templates and checked `prompt "..."` literals, token budgets, JSON Schema | `PromptTemplate`, `Prompt`, `ContextWindow`, `JsonSchema` | `llm_util` + `regex`, `json`, `gen_collect` | None |
| Any chat model or embedder the same way, structured calls, record and replay | `AiModel`, `AiEmbedder`, `StructuredCall`, `AiLog` | `ai_api` + `llm_util`, `regex`, `net`, `json`, `cipher`, `misc` | The provider's, or None for Ollama and the scripted model |
| A model's answer as a typed object (`class Weather : json`, `Weather->Ask(agent, prompt)`) | `AgentAsk`, the compiler-written `JsonSchema`/`FromJson`/`Ask` | `agent_json` + `llm_util`, `agent`, `json`, `net`, `cipher`, `misc`, `gen_collect`, `regex` | Per the backend |
| Evaluate a model on checkable tasks | `EvalRunner`, `ModelResults`, `ModelComparison` | compile `tools/llm_eval/llm_eval.obs` with `ml`, `csv`, `json`, `gen_collect` | Provider key for a live model |
| Linear / regularized regression | `LinearRegression`, `RidgeRegression`, `LassoRegression`, `ElasticNet` | `ml` | None |
| Linear classifiers | `LogisticRegression`, `SVM`, `Perceptron` | `ml` | None |
| Kernel SVMs | `KernelSVM` (linear, RBF, poly, sigmoid), `OneClassSVM` | `ml` | None |
| Probabilistic classifiers | `GaussianNaiveBayes`, `NaiveBayes` | `ml` | None |
| Trees & ensembles | `DecisionTree`, `RandomForest`, `AdaBoost` | `ml` | None |
| Nearest neighbors | `KNearestNeighbors`, `KDTree` | `ml` | None |
| Clustering | `KMeans`, `DBSCAN`, `GaussianMixture` | `ml` | None |
| Decomposition | `PCA` | `ml` | None |
| Neural network | `NeuralNetwork` | `ml` | None |
| Classifier head over embeddings | `EmbeddingClassifier` | `ml` | None |
| Tool-use loop over any chat model; `agent Name { ... }` declarations | `Agent`, `ToolRegistry`, `AgentTool` | `agent` + `net`, `json`, `cipher`, `misc` | The provider's, or None for Ollama and the scripted backend |
| MCP server, client and tool bridge | `McpService`, `McpClient`, `McpToolBridge` | `mcp` + `gen_collect`, `json`, `net`, `net_server`, `cipher`, `misc` | None |
| Retrieval-augmented generation | `RagPipeline`, `RagIndex`, `RagChunker` | `rag` + `ml_vector`, `ai_api` | None (offline); a real model needs its provider's |
| Gradient boosted trees (experimental) | `GradientBoostingRegressor`, `GradientBoostingClassifier` | `ml_boost` + `ml` | None |
| Time series forecasting (experimental) | `TimeSeries`, `ExponentialSmoothing`, `ArimaModel`, `AutoArima` | `ml_timeseries` | None |
| Tensors on the GPU, half precision | `DeviceTensor`, `BoundSession`, `Half`, `BFloat16` | `onnx` | None |
| Graph search | `Dijkstra`, `AStar`, `BreadthFirst`, `DepthFirst` | `ai` | None |
| Game playing | `Minimax`, `MonteCarloTreeSearch` | `ai` | None |
| Metaheuristics | `GeneticAlgorithm`, `SimulatedAnnealing`, `HillClimbing` | `ai` | None |
| Reinforcement learning | `QLearning`, `Sarsa`, `MarkovDecisionProcess` | `ai` | None |

### Model Recommendations

| Task | OpenAI | Gemini | Ollama |
|---|---|---|---|
| General chat | `gpt-6-luna` | `gemini-3.8-flash` | `llama3.2` |
| Reasoning | `gpt-6.2-sol` | `gemini-3.1-pro-preview` | `qwen2.5` |
| Vision | `gpt-6-luna` | `gemini-3.8-flash` | `llava` |
| Realtime audio | `gpt-realtime-2.1-mini` | — | — |
| Embeddings | `text-embedding-3-small` | `text-embedding-004` | `nomic-embed-text` |
| Image gen | `gpt-image-2.6-flare` | — | — |
| Fast + cheap | `gpt-6-luna` | `gemini-3.5-flash-lite` | `phi3` |

### Example Programs
Full working examples are in [`programs/frameworks/`](../programs/frameworks/):

```
openai/   openai_chat.obs     openai_images.obs   openai_moderation.obs
          openai_batch.obs    openai_tune.obs      openai_responses.obs

gemini/   gemini_image.obs    gemini_audio.obs     gemini_files.obs
          gemini_cache.obs    gemini_grounding.obs gemini_embed.obs

ollama/   test_0.obs (generate)   test_1.obs (vision)
          test_2.obs (chat)       test_3.obs (models)
          test_4.obs (tools)      test_5.obs (cloud)

opencv_onnx/  demo_face.obs    demo_yolo.obs    demo_resnet.obs
              demo_phi3_*.obs  demo_phi3v_*.obs
```

### How to check

The libraries in this guide are covered by the regression suite in `programs/regression/`:

| Area | Tests |
|---|---|
| `System.Plot`, `System.Plot.SDL` | `plot_svg.obs`, `plot_svg_more.obs` (with goldens in `plot_golden/`), `plot_view.obs`, `plot_sdl.obs` |
| `System.ML.Cnn` | `ml_cnn_gradcheck.obs` (finite differences, float64), `ml_cnn_parity.obs` (against PyTorch, data from `tools/ml/cnn_parity.py`), `ml_cnn_parity64.obs` (float64 engine against PyTorch float64 at 64 x 64, 20 Adam steps), `ml_cnn_edges.obs`, `ml_cnn_dataset.obs`, `ml_cnn_train.obs`, and for the optional GPU backend `ml_cnn_cuda.obs`, `ml_cnn_cuda_parity.obs` (both skip without a CUDA device) and `ml_cnn_cuda_fallback.obs` (runs only without one) |

| `System.Stats` | `stats_dist.obs`, `stats_ttest.obs`, `stats_corr_ols.obs`, `stats_degenerate.obs` (expected values from scipy / numpy, generated by `tools/stats/gen_stats_reference.py`) |
| `System.ML.Verification`, `System.ML.Clip` | `ml_verify_metrics.obs` (against scikit-learn and numpy, generated by `ml_verify_golden/gen_expected.py`), `ml_clip_pairs.obs`, `ml_clip_preprocess.obs`, `ml_clip_encoder.obs` (data from `data/clip/gen_tiny_clip.py`) |
| `System.ML.VectorSearch` | `ml_vector_exact.obs`, `ml_vector_edges.obs`, `ml_vector_validation.obs`, `ml_vector_persist.obs` |
| `System.ML` | `ml_*.obs`, e.g. `ml_kernel_svm_reference.obs` and `ml_one_class_svm_reference.obs` (against an independent reference, generated by `tools/ml/svm_reference/gen_reference_test.py`), `ml_outlier_*.obs`, `ml_lab_*.obs` |
| `System.AI` | `ai_search_test.obs`, `ai_game_test.obs`, `ai_optimize_test.obs`, `ai_rl_test.obs` |
| `System.NLP` | `nlp_*.obs`, e.g. `nlp_wordpiece_parity.obs`, `nlp_bpe_tokenizer.obs` |
| `System.NLP.Topics` | `nlp_topics_bson.obs`, `nlp_topics_bson_pymongo.obs`, `nlp_topics_dictionary.obs`, `nlp_topics_lda.obs`, `nlp_topics_metrics.obs`, `nlp_topics_plots.obs`; the reference values come from `nlp_topics_reference.py`, `nlp_topics_bson_fixtures.py`, `nlp_topics_bson_pymongo.py` and `nlp_topics_gensim_check.py` |
| ONNX, local models, remote inference, Hub | `onnx_*.obs`, `local_models_*.obs`, `inference_client_test.obs`, `ai_hub_client.obs` |

A test passes when it exits 0 and is compiled with the libraries its `# EXTRA_LIBS:` line names; a test that needs a model or a native library that is not deployed prints `SKIP:` instead. To run one:

```
cd programs/regression
obc -src ml_kernel_svm_reference.obs -lib ml,gen_collect,csv -dest ml_kernel_svm_reference.obe
obr ml_kernel_svm_reference.obe
```

`./run_regression.sh x64` (`run_regression.cmd x64` on Windows) runs the whole suite.
