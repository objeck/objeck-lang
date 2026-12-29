# AI APIs: the target shape

Target: **2026.12.1**. Status: the questions were answered on 2026-12-24;
nothing here is built. Companion to
[DESIGN_GENERIC_MODELS.md](DESIGN_GENERIC_MODELS.md) (local models and model
management); the order of both is in
[PLAN_AI_2026_12_1.md](PLAN_AI_2026_12_1.md).

Line references are to `core/compiler/lib_src/` on `master` (`0ee3a174a9`).
Findings come from reading the source. Nothing was compiled or run for this
document.

## Decisions in brief

1. **One neutral layer for calling a model**, in a new library `ai_api` (bundle
   `API.AI`). `ai.obl` is already the classical AI library (`System.AI`).
2. **The neutral agent types are renamed to `Ai*`**, now, with no alias.
3. **The provider libraries are cut down.** What the shared layer covers is
   removed from them; only what is one provider's own stays. `anthropic` has
   nothing of its own and is removed.
4. **Errors are on the reply** each call returns. There is no "last error".
5. **An option a provider cannot honour fails the call**, naming the option;
   `SetLenient(true)` opts out.
6. **One log records and replays.** It holds the full request and reply text,
   only when a program sets one, with keys removed. `AgentTape` becomes part of
   it.
7. **No default output limit**, except where the provider requires one
   (Anthropic). What was sent is recorded.
8. Everything ships in 2026.12.1, streaming and the local model adapter
   included.

## 1. The flows a researcher writes today

| Flow | Provider-specific code today |
|---|---|
| One-shot text | All of it, four shapes |
| Streaming | All of it, six stream classes; none in the neutral layer |
| Tools and agents | One constructor line, plus per-backend setters |
| Embeddings, retrieval | One adapter line inside `rag`; otherwise all of it |
| Structured output | All of it natively; neutral only by prompt, validate, retry |
| Record and replay | Agent runs only |
| Another provider or a local model | A rewrite, except for agents |

**One-shot.** `rag_adapters.obs` writes one operation four times. Ollama calls a
static function and reads the global error (`:429-445`); OpenAI builds a `Pair`
and takes `GetFirstChoice()->GetMessage()->GetSecond()` (`:484-501`); Anthropic
builds a `Chat` (`:553-563`); Gemini builds `Content` and `TextPart` and takes
`candidates->Get(0)->GetAllText()` (`:603-617`).

**Streaming.** `anthropic.obs:2426`, `ollama.obs:3359`, `openai.obs:6760` and
`:3435`, `gemini.obs:2557` and `:10886`. `ChatBackend` returns a whole reply
(`agent.obs:148`); Ollama's adapter sends `"stream": false` (`:11521`).

**Tools.** The neutral path works: `ChatBackend` (`agent.obs:135-155`) with
adapters at `:10227`, `:10561`, `:10893`, `:11428`. Natively there are four tool
shapes, and MCP converts to each (`mcp.obs:4751-4870`).

**Embeddings.** OpenAI takes one text and returns `Float[]` (`openai.obs:12096`),
Gemini returns `Vector<EmbeddingValues>`, Ollama `Float[,]`. `RagEmbedder`
(`rag.obs:550`) unifies them, but its OpenAI adapter sends one request per text
(`rag_adapters.obs:267-268`), and any adapter links all four providers.

**Structured output.** Four native setters; the neutral route is `StructuredCall`
(`llm_util.obs:3716`) over `ChatFn` (`:3569`), which never uses a provider's
schema support.

**Record and replay.** `AgentTape` (`agent.obs:7254`) records agent runs only.

## 2. Problems, ranked

**P1. A result cannot be reproduced or reported.**

- No seed, top-p or stop strings in any agent backend. Ollama and Gemini have
  `SetSeed` (`ollama.obs:1547`, `gemini.obs:4900`); agents cannot reach it.
- `AgentReply` (`agent.obs:236`) drops the served model, response id and
  fingerprint. A paper cannot say which model version answered.
- **Replay bug.** `OpenAIBackend` sends `reasoning_effort` (`agent.obs:10685`)
  but leaves it out of `GetSettings` (`:10647`), which replay compares.
- **Hidden retries.** `HttpsClient` retries 429 and 503 three times by default
  (`net_secure.obs:893`). OpenAI turns it off (`openai.obs:12976`); the agent's
  and Anthropic's calls leave it on (`agent.obs:10098`, `anthropic.obs:240`), so
  one "attempt" in a trace can be four requests.
- No request log. Trace events carry counts and time, not text.

**P2. There is no neutral way to call a model.** Three interfaces
(`ChatBackend`, `ChatFn`, `RagGenerator`); two return a bare `String`. One-shot,
streaming and structured output have no neutral form.

**P3. Errors are held globally and reported differently.** Statics in OpenAI
(`openai.obs:12564`, "no error" is `"<none>"`, `:13763`), Anthropic
(`anthropic.obs:15`), Gemini (two, `gemini.obs:15`, `:114`), Ollama and ONNX
(`Nil`); per instance in agents and RAG. Two threads can read each other's.

**P4. Hidden global configuration.** Key, URL and certificate are process-wide in
the four provider libraries, so a program cannot safely compare two endpoints of
one provider.

**P5. Local and compatible servers** (read, not tested). `OpenAIBackend` posts
only through `HttpsClient`, which sends nothing for `http://`
(`net_secure.obs:926`). `OllamaBackend` has a plain client only: no HTTPS, no key.

**P6. Different names for one thing.** Output limit: `SetMaxTokens`,
`SetMaxOutputTokens`, `SetNumPredict`. Stop: `GetStopReason`, `GetFinishReason`,
`GetDoneReason`. OpenAI alone cannot pin a certificate.

**P7. Duplication.** Each wire format is written twice (library and
`agent.obs`); key lookup five times, and differently.

## 3. Target API

### The abstractions

One interface for chat, one for embeddings. Every provider and the local adapter implement the same one, so
agents and the call log work with any of them. (The diagram shows the 2026.12.1 design; some of it is still
landing.)

```mermaid
flowchart TD
    program["Your program"] --> model
    agent["Agent: tools and steps"] --> model
    log["AiLog: record and replay"] --> model
    model["AiModel: one request and reply shape"]
    anthropic["AnthropicModel"] -- implements --> model
    openai["OpenAIModel, OpenAIChatModel"] -- implements --> model
    gemini["GeminiModel, GeminiInteractionModel"] -- implements --> model
    ollama["OllamaModel"] -- implements --> model
    local["LocalTextModel, in ai_api_local"] -- implements --> model
    anthropic --> rest
    openai --> rest
    gemini --> rest
    ollama --> rest
    rest["AiRest: shared HTTP, errors and key redaction"]
    local --> generator["TextGenerator, see the local models design"]
    embedder["AiEmbedder"]
    embedders["OpenAI, Gemini and Ollama embedders"] -- implement --> embedder
```

### Shape

```
API.AI (library ai_api, alias -lib @ai_api; links gen_collect, json, net, cipher, misc,
        llm_util, regex)
  AiModel        base class: Generate, Stream, BuildBody, SetLog
    AnthropicModel, OpenAIModel, OpenAIChatModel, GeminiModel,
    GeminiInteractionModel, OllamaModel, ScriptedModel
  AiModels       factory: "provider:model" -> AiModel or AiEmbedder
  AiRequest      conversation, tools, options; Completion(prompt)
  AiConversation, AiMessage, AiPart, AiToolSpec, AiHostedTool, AiToolCall
  AiOptions      max tokens, temperature, top-p, top-k, seed, stop, effort,
                 thinking, penalties, logprobs, tool choice, schema, Set(name, json)
  AiEndpoint     URL, key, headers, certificate, timeout, retries (per instance)
  AiStatus       ok, error, kind, HTTP status, attempts
    AiReply      text, thinking, parts, tool calls, citations, stop, usage,
                 served model, ids, elapsed ms, raw JSON, wire bodies
    AiEmbeddings dimension, vectors
    AiResult<T>  the value of a provider-only call
  AiStream       HasNext, Next, GetReply, Close
  AiEmbedder     interface: Embed(texts) ~ AiEmbeddings
  AiChat         a conversation that keeps its history: Send, Stream, AddToolResult
  AiLog          record and replay
  Redactor       moved down from API.Agent
```

`AiModel` is a base class because interfaces cannot give a default: `Generate`
does the common work (check options, retry, time, log) and calls a virtual
exchange. `openai:` is the Responses API; `openai-chat:` is Chat Completions,
which compatible servers speak and which today's `OpenAIBackend` uses.

### One-shot, any provider

```objeck
use API.AI;

class Study {
  function : Main(args : String[]) ~ Nil {
    model := AiModels->Open(args[0]);   # "anthropic:<id>", "ollama:qwen3:8b", ...
    if(model = Nil) {
      "unknown provider"->ErrorLine();
      return;
    };

    options := AiOptions->New()->SetTemperature(0.0)->SetSeed(7)->SetMaxTokens(512);
    reply := model->SetOptions(options)->Generate("Name one prime above 100.");
    if(<>reply->IsOk()) {
      reply->GetError()->ErrorLine();
      return;
    };
    reply->GetText()->PrintLine();
    "{$reply->GetModel()} {$reply->GetId()} {$reply->GetOutputTokens()}"->PrintLine();
  }
}
```

`Generate` never returns `Nil`. Anthropic has no seed, so this program fails there
with kind `UNSUPPORTED` naming `seed`, unless the options say `SetLenient(true)`;
then the reply lists what was dropped. Kinds: `CONFIG`, `TRANSPORT`, `TIMEOUT`,
`HTTP`, `PROTOCOL`, `REFUSED`, `UNSUPPORTED`. A limit not set is not sent, except
Anthropic's `max_tokens` (4096), which the reply and log show.

### Streaming, tools, structured output

```objeck
stream := model->Stream(AiRequest->New("Explain tail calls."));
while(stream->HasNext()) {
  stream->Next()->Print();
};
reply := stream->GetReply();   # the same AiReply Generate gives, errors included
stream->Close();

registry := ToolRegistry->New()->Add(AgentTools->Calculator());
result := Agent->New(model, registry)->Run("What is 17 * 23?");

request := AiRequest->New("Extract the city and year from: ...");
request->GetOptions()->SetSchema("fact", schema);
value := model->Generate(request)->GetJson();   # Nil unless it fits the schema
```

`Stream` never returns `Nil`. `AgentTool` derives from `AiToolSpec`; running,
timeouts and approval stay in `API.Agent`. A schema uses the provider's native
mechanism and is validated locally either way; `StructuredCall` takes an
`AiModel` and keeps the retry-with-feedback loop. Both need the schema validator,
which is in `llm_util`, so `ai_api` links `llm_util` and `regex` and
`StructuredCall` is in `API.AI` (stage D4; `llm_util` itself links no client).

### Embeddings and retrieval

```objeck
embedder := AiModels->OpenEmbedder("ollama:nomic-embed-text");
made := embedder->Embed(docs);
if(made->IsOk()) {
  index := VectorIndex->New(made->GetDimension(), VectorMetric->COSINE);
  each(i : docs) {
    index->Add("{$i}", made->GetVector(i));
  };
};
```

### Another address

`model->SetEndpoint(AiEndpoint->New(url))` accepts `http` and `https` for every
provider. Retries are the endpoint's, are off in the transport, and are counted.

### What the language does not allow

| Not possible | Consequence |
|---|---|
| Default values or named arguments on interface and virtual methods (`context.cpp:1442`, [NAMED_ARGUMENTS_DESIGN.md](NAMED_ARGUMENTS_DESIGN.md)) | Options are an object with chained setters |
| An interface extending another (`parser.cpp:1961`) | `AiEmbedder` stands alone |
| Aliasing a class (`alias` names function types only) | Renames cannot be shimmed |
| A deprecation warning | Removed things are removed |
| `Vector<AgentTool>` where `Vector<AiToolSpec>` is wanted | Tools are added one at a time |
| Errors crossing threads ([ERROR_HANDLING_DESIGN.md](ERROR_HANDLING_DESIGN.md)) | Errors are values, not raised |
| Two libraries' classes with one short name as generic arguments (`docs/AI.md:1207`) | Everything new is `Ai*`; no `Tool` or `Reply` |
| `async`, generators | Streams are pulled |

To verify in D1, not assumed: a non-public virtual method overridden from a
second library (else it is public and documented as internal); a generic class
over a plain base across libraries (`AiResult<T>`), with a nested generic as `T`.

## 4. Record and replay: one log

`AiLog` is `AgentTape`'s code moved into `ai_api` and extended. `AgentTape`
and `SetTape` are removed.

```objeck
log := AiLog->New();
model->SetLog(log);            # direct calls
agent->SetLog(log);            # a whole run: model calls, tool results, stops
model->Generate("...");
log->Save("run-01.jsonl");

again := AiModels->Open("replay:run-01.jsonl");   # no network, no key
```

A call is written once, even when the model and the agent share the log. The
agent records from the reply, which carries the wire bodies.

**Format (version 3).** JSON lines: a `log` header with the mask salt; events
`model`, `embed`, `tool`, `value`, `end`, `refused`; a `sealed` line with the
event count and the SHA-256 of everything before it. A `model` event keeps every
member a tape has today (normalized system, tools, messages, settings, reply) and
adds time, endpoint, requested and served model, ids, fingerprint, HTTP status,
attempts, latency, error kind, and the **request and reply text**.

**Keys removed.** `Redactor`'s salted marks, as on a tape, over every string.
Header values are never written: a header that is no credential is named in
the settings with a salted hash of its value, so a replay still tells two values
apart; the URL is masked. A streamed reply is stored
assembled and masked whole, because a key split across deltas cannot be found in
the raw events.

**Matching.** The tape's rule: strict recorded order, with a mismatch that says
where. `SetUnordered(true)` matches direct calls made from several threads to the
first unused event with the same settings and request.

**Carried over unchanged:** owner-only file, atomic replace, links refused; load
limits of 256 MiB, 1,000,000 events and depth 64, duplicate members refused, an
unsealed or altered file refused; tool results, cancellation, deadline and budget
replay; `Keep` for clocks and random numbers.

**Existing tapes replay; no conversion step.** `Load` accepts version 2 as it is:
its events are a subset of version 3. This holds only if the settings string and
the normalized text and tool messages stay byte-identical when nothing new is
set, so new members appear only when set and provider names do not change. Stage
A2 commits one version 2 tape per provider, and the suite replays them from then
on. Exception: a tape recorded with a reasoning effort before A2 reports a
mismatch and needs `SetCheckSettings(false)`. No release has shipped
`AgentTape` (`v2026.12.0` has none) and the repo holds no tape file, so only
tapes from builds of `master` exist.

**Safety tests.** `agent_tape_safety_test` and `agent_replay_test` are ported
name for name (`AgentTape` to `AiLog`, written version 2 to 3); every check stays.
`tools/cicd/check_tape_save_handle.py` moves to the new `Save`; its self-test
must still fail the old body.

**Cost.** Full bodies repeat the conversation on every turn, so logs are far
larger than tapes; `Load` with your own limit already exists. `Save` writes the
whole file at once, so a crash loses what was not saved.
`SetAutoSave(path, every)` rewrites it every `every` events.

A seed makes a remote run more repeatable at best; the log is what makes it
reportable.

## 5. The provider libraries, cut down

### What is removed and what stays

| Library | Removed (now `API.AI`) | Stays |
|---|---|---|
| `anthropic` | **everything**: `EndPoint`, `Chat`, `Tool`, `ToolUse`, `Reply`, `ReplyStream`, `StreamAssembler`. The library, its `.obl` and its page are deleted | nothing |
| `ollama` | `EndPoint`, `Options`, `Tool`, `ToolCall`, `Logprob`, `Reply`, `ReplyStream`, `Completion`, `Chat`, `EmbedInput`, `Model->Embed` and `Embeddings` | `Model` (List, Running, Version, Pull, Push, Show, Delete, Copy, Create, blobs, ParseModelfile) with `ModelSpec`, `ModelDetails`, `ModelInfo`, `ModelPulled`, `Progress`, `ProgressStream`; `Audio`; `Decision*`; `Cloud` with its search, page, usage and balance classes |
| `gemini` | `EndPoint`, `Model` generation and embedding, `ContentRequest`, the `*Part` classes, `GenerationConfig`, `Content`, `UsageMetadata`, `Citation`, `Grounding*`, `Candidate`, `ContentStream`, `Chat`, `EmbeddingValues`, `InteractionRequest`, `InteractionStream`, `Interaction` create and stream | `FileManager`, `GeminiFile`, `CachedContent*`, `GeminiBatch`, `GeminiOperation`, `FileSearchStore*`, `Webhook`, the `Corpus` bundle with `OAuthEndPoint`; `Models` (names, List, Get, CountTokens); `StoredInteraction` (Get, Delete, Cancel) |
| `openai` | `EndPoint`, the `Chat` bundle, all of `Responses` except what is at right, `Embedding`, `FileQuery`, `ImageQuery` | `Audio` (Transcription, Speech), `Realtime`, `LiveSession`, `Image` and `ImageOptions`, `File`, `VectorStore*`, `Batch*`, `Tuning`, `Moderation*`, `Models`, `ModelCard`, `Conversations*`, `Decision*`; `ResponsesSocket` (takes an `AiRequest`); `StoredResponse` (Retrieve, Cancel, Delete, Wait) |

What stays changes shape once: the `token : String` argument becomes an
`AiEndpoint` (`AiEndpoint->OpenAI()`, `->Gemini()`, `->Ollama()`,
`->OllamaCloud()`), and the call returns `AiResult<T>` or `AiReply`, so no
static key, URL, certificate or error is left. These libraries then link
`ai_api`. `CachedContent` and `GeminiBatch` take `AiRequest` and use the model's
`BuildBody`.

`McpToolBridge`'s `ToAnthropicJson`, `ToOpenAiJson`, `ToFunctionType` and
`GetFunctions` (`mcp.obs`) would feed calls that no longer exist; they are
removed, and `McpAgentTools` is the route. `Run` stays.

### What the shared layer must gain so nothing is lost

| Gain | Replaces |
|---|---|
| `AiPart`: text, image, audio, document, file reference, tool call, tool result with media, thinking with its signature | query classes, part classes, Ollama images |
| On `AiReply`: thinking, media output, citations and grounding, logprobs, candidates, cache and reasoning tokens, raw and normalized stop reason, `GetRaw()` for everything else | `Candidate`, `Grounding*`, `Citation`, usage, `Output`, `Annotation`, `Choice` |
| Options for effort, thinking, verbosity, penalties, logprobs, candidate count, service tier, tool choice, parallel calls; `Set(name, json)` merged deeply into the body; endpoint headers | four sets of setters |
| `AiHostedTool`: web search, URL context, code execution, file search, computer use, maps, MCP server; strict and grammar tools; `AddItem(json)` for provider items (computer and shell output, MCP approvals) | `Responses.Tool`, the `Add*` methods |
| Server state: previous reply id, store, background, conversation, cached content | Responses and Interactions requests |
| `AiRequest->Completion(prompt)` with suffix and raw | Ollama `Completion` |
| Typed stream pieces: text, thinking, tool call | six stream classes |
| `AiChat` | three `Chat` classes |
| Embeddings: dimensions, document or query, title, truncation, image and audio inputs | five embedding calls |
| Gemini image and speech output through reply media | `GenerateContent` modalities |

Automatic function calling (`Model->Dispatch`) becomes `Agent`.

**Move the parsers, do not rewrite them.** The provider libraries' reply and
stream checks are stricter than `agent.obs`'s. Each adapter takes them over in
the stage that cuts its library, and that library's tests move with them.

### Who in the repo breaks

| Consumer | Change |
|---|---|
| 61 regression programs (34,861 lines) that use a provider bundle | ported; a check on a removed surface is rewritten against `API.AI`, and any dropped is listed in the pull request. This is the largest piece of work |
| `rag_adapters` | the seven remote adapters go; BERT and CLIP become `AiEmbedder` |
| `llm_util`, `agent_json` | `ChatFn` goes; `StructuredCall` takes `AiModel` |
| `agent`, `mcp_agent`, `actor_agents`, the compiler's `agent` declaration | renamed types |
| `programs/`: 26 framework programs, 5 examples, `llm_29`, `mcp_canvas`, 4 live tests, `prgm304` | rewritten |
| `tools/`: 4 `llm_eval` adapters, the LSP server's inline completion, `mcp_live_stub`, the `tools/cicd` checks that read these sources (image dispatch, API index, getter oracle, tape save) | rewritten or repointed |
| Build and playground: `build_libs.sh` and `.cmd`, `configobjk.ini` (`[@ai_api]`, `@ml`, `@rag`), `libmap_data.json` | updated |
| Programs outside the repo on the removed classes | do not compile; the release note gives before and after per row |

## 6. What else breaks

| Old | New |
|---|---|
| `ChatBackend`, `ChatSettings` | `AiModel` |
| `OpenAIBackend` | `OpenAIChatModel` |
| `AnthropicBackend`, `GeminiBackend`, `OllamaBackend`, `ScriptedBackend` | `AnthropicModel`, `GeminiModel`, `OllamaModel`, `ScriptedModel` |
| `AgentReply`, `AgentConversation`, `AgentEntry`, `AgentToolCall` | `AiReply`, `AiConversation`, `AiMessage`, `AiToolCall` |
| `AgentTape`, `Agent->SetTape` | `AiLog`, `Agent->SetLog` |
| `Redactor` (`API.Agent`) | `Redactor` (`API.AI`) |

`Agent`, `AgentTool`, `ToolRegistry`, `AgentResult` and `AgentBudget` keep their
names. Agent programs add `use API.AI` and `-lib @ai_api`. The compiler writes
`API.Agent.ChatBackend` into every `agent` declaration (`parser.cpp:11347`) and
names a backend in an error (`:11300`); both change.

Behaviour: one retry policy, counted; unsupported options fail; `"<none>"` is
gone; a model that has a log writes to it.

## 7. Stages

Each merges alone with its tests and docs. Letters are the plan's.

| # | Stage | Test | Breaks |
|---|---|---|---|
| A1 | Bad-server tests for all four providers | itself | no |
| A2 | Replay bug and uncounted retries; version 2 tape fixtures | `agent_http_test`, `agent_backend_test`, `agent_replay_test` | no |
| B | Shared helpers | A1, `ai_key_echo_test`, `openai_*`, `ollama_*` | no |
| D1 | `ai_api`: neutral types, `AiModel`, endpoint, reply, errors, the four adapters moved from `agent.obs`, `Agent` on top, renames, compiler | all `agent_*`, `mcp_agent_*`, `bad_agent_*`, `json_class_test`, A1 | yes |
| D2 | `AiLog`; `AgentTape` merged in | the two tape tests, the fixtures, new `ai_log_test` | yes |
| D3 | The surface of section 5, as types: parts, options, hosted tools, stream, embedder, chat | new `ai_request_test` on `ScriptedModel` | no |
| D4 | Embeddings for OpenAI, Gemini, Ollama; `rag`, `llm_util`, `agent_json` rebased | `rag_*`, `llm_util_*`, `json_class_test`, `rag_adapters_ollama_test` | yes |
| D5 | Anthropic: full adapter with streaming; library deleted | `anthropic_*`, the shared `ai_*` tests, A1 | yes |
| D6 | Ollama: the same, then the cut | `ollama_*`, record tests, A1 | yes |
| D7 | Gemini: adds `GeminiInteractionModel`; cut | `gemini_*`, record tests, A1 | yes |
| D8 | OpenAI: adds `OpenAIModel`; cut | `openai_*`, `responses_*`, record tests, A1 | yes |
| G | Local model adapter (section 8), after stage 6 of the generic design | its tiny decoder | no |

**Order differs from the plan in one place.** The plan puts streaming in G. A
provider's stream classes cannot be removed before the neutral stream replaces
them, so streaming lands with D5 to D8.

**A1.** `programs/regression/ai_bad_server_test.obs`: one table of replies (error
after a success, repeated member, echoed key, cut stream, wrong types), one
loopback server, run against the four provider libraries and the four agent
backends, since they parse separately. Each must fail with a reason that does not
contain the key. No library change. Provider differences are per-provider
expectations.

**B.** The approved, narrowed move. `Without`, identical in OpenAI
(`openai.obs:12854`) and Anthropic (`anthropic.obs:46`), goes to
`Web.HTTP.WebCommon`; Ollama's differs and stays. `OpensObject` (OpenAI's, which
checks `Nil`) and `IsJsonObject` (identical in two) go to `misc.obs`; `net` links
neither `json` nor `misc`.

### Updated with each stage

Every stage also does what the generic design lists under "Done means": `.obl`
files, build lists, `CHANGELOG.md`, `programs/regression/TESTS.md`, the generated
files (`docs/web`, `docs/readme.*`, `readme.json*`, both `objk_apis.json`,
`libmap_data.json`), and a `git grep` for each replaced name.

| Stage | Examples, documents and references |
|---|---|
| A1 | none further |
| A2 | `docs/AI.md` (settings, retries), `docs/libraries/agent.md` |
| B | none further |
| D1 | `programs/deploy/{agent_33,agent_control_34,agent_decl_48,agent_scope_45,json_class_46,local_model_52,mcp_agent_42}`; `examples/{agent_demo,agent_ui/agent_ui_run,guides/agent_local,libraries/agent}`; `tests/perf/suite/{agent_first.obs,perf_run.py}`; `tools/research/faults/fault_agents.obs`; `tools/docs/test_{editor_grammars,objeck_highlight}.py`; `docs/{AI,MCP_WALKTHROUGH,architecture}.md`, `docs/images/objeck-architecture.svg`, `docs/ai_sections/{agent,agent_control,llm_util}.md`, `docs/design/AGENT_SYNTAX.md`, `docs/libraries/{actor,agent,anthropic,gemini,ollama,openai}.md`, `docs/site/{agents.md,examples/{agent,local,scope}.obs}`, `docs/guides/whats_new_11_4.md` (a note only), `README.md`, `core/lib/README.md` |
| D2 | `docs/AI.md` (record and replay), `docs/libraries/agent.md`, `docs/site/{agents.md,examples/replay.obs}`, `README.md`, `tools/cicd/{README.md,check_tape_save_handle.py}`, the unreleased `AgentTape` entries in `CHANGELOG.md` |
| D3 | new `docs/libraries/ai_api.md`, `docs/AI.md` |
| D4 | `programs/deploy/{rag_36,structured_37}`, `examples/libraries/{llm_util,rag}.obs`, `examples/rag_demo.obs`, `docs/AI.md`, `docs/ai_sections/{llm_util,rag}.md`, `docs/libraries/{llm_util,rag}.md`, `core/lib/README.md` |
| D5 | `examples/libraries/anthropic.obs`, `examples/{mcp_canvas.obs,mcp_canvas.md,run_mcp_canvas.cmd}`, `tests/ai_live/anthropic_live.obs`, `tools/llm_eval/{adapter_anthropic,eval}.obs`, `tools/lsp` (server, build scripts, READMEs, `bench_incremental.py`), `tools/mcp/mcp_live_stub.obs`, `tools/cicd/check_oracle_getters.py` with the record oracle tests (D6 to D8 too), `docs/AI.md`, `docs/ai_sections/{llm_eval,mcp,rag}.md`, `docs/libraries/{anthropic (deleted),rag}.md` |
| D6 | `examples/libraries/ollama.obs`, `frameworks/ollama/*`, `deploy/llm_29.obs`, `tests/ai_live/ollama_live.obs`, `tools/llm_eval`, `tools/lsp`, `web-playground/backend/tests/test_libmap.py`, `docs/{AI,MODELS,architecture}.md`, `docs/ai_sections/rag.md`, `docs/libraries/{ollama,llm_util,rag}.md`; a "moved" note on `docs/AI_FOUNDATION_DESIGN.md` |
| D7 | `examples/libraries/gemini.obs`, `frameworks/gemini/*`, `deploy/{llm_29.obs,README.md}`, `tests/ai_live/gemini_live.obs`, `tools/llm_eval`, `tools/lsp`, `test_libmap.py`, `docs/{AI,architecture}.md`, `docs/ai_sections/{mcp,rag}.md`, `docs/libraries/{gemini,rag}.md`; VM comments that name `gemini.obl` |
| D8 | `examples/libraries/openai.obs`, `examples/{mcp_canvas*,agent_ui/README.md}`, `programs/README.md`, `frameworks/openai/*`, `tests/{prgm304.obs,ai_live/openai_live.obs}`, `tools/llm_eval`, `tools/lsp`, `tools/mcp`, `tools/cicd/{check_openai_image_dispatch,check_api_index,test_check_api_index,check_oracle_getters}.py`, `ci-build.yml`, `test_libmap.py`, `docs/{AI,EXAMPLES,architecture}.md`, `docs/ai_sections/{llm_util,rag}.md`, `docs/libraries/{openai,rag}.md` |
| G | `docs/libraries/{ai_api,local_models}.md`, one example that takes `local:<folder>` or a remote spec |

## 8. Fit with local models

The generic design is final: the local classes are in `local_models` (bundle
`API.LocalModels`), and `nlp_onnx` is gone.

- **Local generation is an `AiModel`.** `LocalTextModel`, in a small library
  `ai_api_local` (links `ai_api` and `local_models`), maps an `AiConversation` to
  `ChatPrompt` and image parts to `AddImage`, `AiOptions` to the setters of the
  same names, `Chat` to `Generate`, `Stream` to `Stream`, and `Completion` to
  `Complete`. `TextReply` gives the tokens, stop reason, seed and rendered prompt.
- **Unsupported, by name:** tools (that design's open question 1), a schema,
  hosted tools and server state.
- **Choosing by string.** `LocalTextModel->Open(spec)` takes `local:<folder>` and
  passes anything else to `AiModels->Open`, so `ai_api` links nothing local.
- **Two things to confirm before its stage 6,** not listed there: `TextStream`
  must give its final `TextReply` (else a streamed reply has no token counts),
  and `ChatPrompt` must take assistant turns.
- **As built (2026-12-28).** `LocalTextModel` is in `ai_api_local`, constructed
  from a folder. `Open(spec)` waits for `AiModels`, which is not written yet.
  Image parts are refused: a vision-language folder is chatted with in text, and
  passing pictures on to it is not written yet. A conversation whose
  words the chat template does not write whole and unchanged is refused too, as
  are `top_p` and `top_k` at a temperature of 0. A log identifies the model by the
  hashes of its graph, weight and configuration files (a vision-language folder's
  vision and embedding graphs, model description and processor settings too),
  settled when it opens, with the repo and commit of a cached snapshot.
- **Embeddings.** `rag_adapters` already links `local_models` under that design;
  its BERT embedder implements `AiEmbedder`.
- **Model identity** in the log: repo and commit from the cache manifest or lock
  file, else SHA-256 of the graph and `tokenizer.json`.
- `Engine` and `HttpEngine` are unchanged.

## 9. Questions

**Decided 2026-12-24:** rename now; cut the provider libraries down; errors on the
reply; unsupported options fail, with an opt-out; full text logged only when a log
is set, keys removed; merge `AgentTape` now; nothing held back; the narrowed
helper move; no default output limit unless required.

**New, from the cut and the merge:**

| # | Question | Recommendation |
|---|---|---|
| 1 | `anthropic.obl` ends up empty. Delete it? | Yes. An empty library only misleads |
| 2 | Is saving on `Save` or every N events enough? A crash-safe append needs a new runtime call that holds a private file open | Enough for now; add the call only if a long run shows it |
| 3 | Do streaming stages move from G into D? | Yes; the alternative is a release step with no streaming for a cut provider |
