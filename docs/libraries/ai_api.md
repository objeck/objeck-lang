# AI models

**In plain words:** One way to ask any chat model, whoever makes it, and to get back an answer or a clear reason why there is none. New to Objeck? [Start here](../GETTING_STARTED.md).

`API.AI` asks Claude, OpenAI, Gemini, Ollama, a model on your own machine or a scripted stand-in through the same classes. A call always returns a reply that says whether it worked, a setting a model can't send makes the call fail instead of being dropped, and a log records calls so they replay with no model and no key. For a model that runs your functions on its own, add an [agent](agent.md).

| | |
|---|---|
| `use` | `API.AI` |
| Compile with | `-lib "@ai_api"`, which is `ai_api,llm_util,regex,json,net,cipher,misc` |
| Needs | nothing for the examples; a key or a local server for real models ([below](#what-works-with-which-model)) |

## Example

The program is [`ai_api.obs`](../../programs/examples/libraries/ai_api.obs). A scripted model answers, so it runs anywhere:

```ruby
use API.AI, Data.JSON, Collection;

class AskAModel {
  function : Main(args : String[]) ~ Nil {
    # a stand-in model with fixed replies; a real one is AnthropicModel->New(model, Nil) and so on
    script : Vector<AiReply> := [
      AiReply->Say("Paris."),
      AiReply->Say("About two million people."),
      AiReply->Say("It is on the Seine.")];
    model := ScriptedModel->New(script);

    # options go with a request; a reply always comes back, and says whether the call worked
    request := AiRequest->New("What is the capital of France?");
    request->GetOptions()->SetMaxTokens(100)->SetTemperature(0.0);
    reply := model->Generate(request);
    if(reply->IsOk()) {
      reply->GetText()->PrintLine();
    };

    # a chat keeps the history
    chat := AiChat->New(model);
    chat->SetSystem("Answer in one sentence.");
    chat->Send("How many people live in Paris?")->GetText()->PrintLine();

    # the same reply in pieces, as it would be streamed
    model->SetChunkSize(8);
    stream := chat->Stream("Which river runs through it?");
    while(stream->HasNext()) {
      "[{$(stream->Next()->GetText())}]"->Print();
    };
    ""->PrintLine();
    "messages kept: {$(chat->GetConversation()->Size())}"->PrintLine();

    # an option the model does not take fails the call, and nothing is sent
    claude := AnthropicModel->New("claude-sonnet-5-5", "not-a-real-key");
    seeded := AiRequest->New("Hello");
    seeded->GetOptions()->SetSeed(7);
    refused := claude->Generate(seeded);
    "{$(refused->GetKindName())}: {$(refused->GetError())}"->PrintLine();
  }
}
```

```text
$ obc -src ai_api.obs -lib ai_api,llm_util,regex,json,net,cipher,misc
$ obr ai_api.obe
Paris.
About two million people.
[It is on][ the Sei][ne.]
messages kept: 4
UNSUPPORTED: the anthropic model does not support seed: nothing was sent (AiOptions->SetLenient(true) leaves options out)
```

## What works with which model

The request has more in it than some provider models send today. A call that asks for something a model does not send fails with the kind `UNSUPPORTED`, names what it can't send, and sends nothing.

| Model | Class | Needs | Sends |
|---|---|---|---|
| Claude | `AnthropicModel->New(model, Nil)` | `ANTHROPIC_API_KEY` | text, images, documents, function and hosted tools, thinking, JSON schema, streaming ([below](#claude)) |
| OpenAI | `OpenAIModel->New(model, Nil)` | `OPENAI_API_KEY` | text, images, documents, function, custom and hosted tools, reasoning, JSON schema, stored responses, streaming ([below](#openai)) |
| OpenAI and compatible servers | `OpenAIChatModel->New(model, Nil)` | `OPENAI_API_KEY` | text, images, audio, documents, function and custom tools, JSON schema, streaming ([below](#openai)) |
| Gemini | `GeminiModel->New(model, Nil)`, `GeminiInteractionModel->New(model, Nil)` | `GOOGLE_API_KEY` or `GEMINI_API_KEY` | text, media, function and hosted tools, thinking, JSON schema, streaming ([below](#gemini)) |
| Ollama | `OllamaModel->New(model)` | a local server | text, images, function tools, raw completion, `max_tokens`, `temperature`, `top_p`, `top_k`, `seed`, `stop`, the penalties, `logprobs`, thinking, `effort`, JSON schema, `Set`, streaming ([Ollama](ollama.md)) |
| A model on this machine | `LocalTextModel->New(folder)`, with `-lib @ai_api_local` | a model folder | text, completions, `max_tokens`, `temperature`, `top_p`, `top_k`, `seed`, `stop`, the repetition penalty, streaming; no tools ([local models](local_models.md#a-local-model-as-an-aimodel)) |
| Stand-in | `ScriptedModel->New(script)` | nothing | accepts all of it |

`model->Supports("seed")` answers for one name before you ask. The names are those of the options (`max_tokens`, `temperature`, `top_p`, `top_k`, `seed`, `stop`, `effort`, `thinking`, `thinking_budget`, `verbosity`, `frequency_penalty`, `presence_penalty`, `logprobs`, `candidate_count`, `service_tier`, `tool_choice`, `parallel_tool_calls`, `schema`, and `set` for anything given with `Set`), and `parts`, `items` (entries added with `AddItem`), `hosted_tools`, `strict_tools`, `grammar_tools`, `previous_reply_id`, `store`, `background`, `conversation_id`, `cached_content`, `completion` and `stream`.

## Claude

`AnthropicModel` speaks the Messages API, whole replies and streams. It replaces the `anthropic` library.

```ruby
use API.AI;

class AskClaude {
  function : Main(args : String[]) ~ Nil {
    # Nil for the key: ANTHROPIC_API_KEY, else anthropic_api_key.dat
    model := AnthropicModel->New("claude-sonnet-5-6", Nil);
    request := AiRequest->New("Why is the sky blue?");
    request->GetOptions()->SetMaxTokens(200);

    # the text as it arrives, then the whole reply
    stream := model->Stream(request);
    while(stream->HasNext()) {
      piece := stream->Next();
      if(piece->GetKindName()->Equals("text")) {
        piece->GetText()->Print();
      };
    };
    ""->PrintLine();

    reply := stream->GetReply();
    if(<>reply->IsOk()) {
      reply->GetError()->ErrorLine();
    };
  }
}
```

- **Options.** `max_tokens` (4096 unless set: the API needs one), `temperature`, `top_p`, `top_k`, `stop`, `effort`, `thinking`, `thinking_budget`, `service_tier`, `tool_choice`, `parallel_tool_calls`, `schema`, strict tools, and `Set(name, value)` for anything else of the request body. `seed`, the penalties, `logprobs`, `verbosity` and `candidate_count` are not sent. Newer models refuse some settings the model sends; their message comes back on the reply.
- **Parts.** Text, images (bytes, an address or an uploaded file), PDF and text documents, and tool results that hold such media. Audio is refused.
- **Hosted tools.** Web search, URL context (web fetch), code execution, computer use and remote MCP servers. `AiHostedTool->Set` writes a member of the tool's entry, `"type"` included, for another version of a tool. Computer use asks for the toolset `computer_toolset_20260801`, which takes no screen size; `Set("type", "computer_20251124")` asks for the older tool, which does.
- **Thinking.** `SetThinking(true)` asks for adaptive thinking. `GetThinking()` reads it, and a reply added back to the conversation carries its signature, so a tool loop with thinking on is accepted.
- **Tokens.** `GetInputTokens()` counts the whole prompt, what was read from and written to the cache included; `GetCacheReadTokens()` and `GetCacheWriteTokens()` say how much of it that was. A usage with a count that is not a whole number fails the reply.
- **Cut off, refused, paused.** A reply that was cut off, refused or paused hands you no tool call to run. `GetStopReason()` is `other` for a paused turn (`GetRawStopReason()` is `pause_turn`, a long turn of hosted tools): add the reply with `conversation->AddAssistant(reply, "anthropic")` and send the conversation again for the model to go on. An `Agent` does this by itself, counting each time as a step.
- **The whole message.** `GetRaw()` is the message as the API gave it: `stop_details`, `usage`, `container` and the rest.
- **API version.** Requests name `2023-06-01`. An endpoint header replaces it: `AiEndpoint->Anthropic()->AddHeader("anthropic-version", "2026-10-21")`. Version `2026-10-21` refuses `temperature`, `top_p` and `top_k`.
- **Long thinking.** A call that is not streamed waits 10 minutes for the answer (less when the model has a shorter deadline, but at least 30 seconds); a streamed one waits 30 seconds for each read, which the server's pings keep alive. `AiEndpoint->SetTimeoutMs` sets both.

### Moving from the `anthropic` library

| Was (`API.Anthropic`) | Write now (`API.AI`) |
|---|---|
| `-lib anthropic,net,json,cipher,misc` | `-lib "@ai_api"` |
| `Chat->New(model, key)` | `AiChat->New(AnthropicModel->New(model, key))` |
| `chat->SetSystem`, `SetMaxTokens` | `chat->SetSystem`; `AnthropicModel->SetMaxTokens` |
| `chat->Send(message)`, `SendReply(message, tools)` | `chat->Send(message)`, which returns an `AiReply`; offer tools with `chat->AddTool` |
| `Tool->New(name, description, schema)` | `AiToolSpec->New(name, description, schema)` |
| `reply->HasToolUses()`, `GetToolUses()`, `ToolUse->GetInput()` | `reply->HasToolCalls()`, `GetToolCalls()`, `AiToolCall->GetArguments()` |
| `chat->AddToolResult(id, content, is_error)` | `chat->AddToolResult(id, tool_name, content, is_error)`, then `chat->Send()` |
| `chat->Stream(message, tools)` | `chat->Stream(message)` |
| `chat->SetThinking`, `SetEffort`, `SetStopSequences`, structured output | `AiOptions`: `SetThinking`, `SetEffort`, `SetStop`, `SetSchema` |
| `Nil` on failure and `EndPoint->GetLastError()` | the reply is never `Nil`: `IsOk()`, `GetError()`, `GetKind()` |
| `EndPoint->SetBaseUrl`, `SetApiKey`, `SetCertificate` | `model->SetEndpoint(AiEndpoint->New(url)->SetKey(key)->SetCertificate(path))` |

## Gemini

`GeminiModel` speaks `generateContent` and `GeminiInteractionModel` the Interactions API, which keeps the conversation on Google's side. Both give whole replies and streams. What is Google's own (files, context caches, batches, File Search stores, webhooks) is in [the `gemini` library](gemini.md).

```ruby
use API.AI;

class AskGemini {
  function : Main(args : String[]) ~ Nil {
    # Nil for the key: GOOGLE_API_KEY, else GEMINI_API_KEY, else gemini_api_key.dat
    model := GeminiModel->New("gemini-3.8-flash", Nil);
    request := AiRequest->New("What changed in the news today?");
    request->AddHostedTool(AiHostedTool->WebSearch());

    # the text as it arrives, then the whole reply
    stream := model->Stream(request);
    while(stream->HasNext()) {
      piece := stream->Next();
      if(piece->GetKindName()->Equals("text")) {
        piece->GetText()->Print();
      };
    };
    ""->PrintLine();

    reply := stream->GetReply();
    if(<>reply->IsOk()) {
      reply->GetError()->ErrorLine();
      return;
    };
    each(source in reply->GetCitations()) {
      source->GetUrl()->PrintLine();
    };

    # the Interactions API: the second question continues the first
    agent := GeminiInteractionModel->New("gemini-3.8-flash", Nil);
    first := agent->Generate("Name a prime above 100.");
    if(first->IsOk()) {
      next := AiRequest->New("And the one after it?")->SetPreviousReplyId(first->GetId());
      said := agent->Generate(next);
      text := said->IsOk() ? said->GetText() : said->GetError();
      text->PrintLine();
    };
  }
}
```

- **Options.** `GeminiModel` takes `max_tokens`, `temperature`, `top_p`, `top_k`, `seed`, `stop`, `effort` (the thinking level), `thinking`, `thinking_budget`, the penalties, `logprobs`, `candidate_count`, `service_tier`, `tool_choice` and `schema`. `GeminiInteractionModel` takes `max_tokens`, `seed`, `stop`, `effort`, `thinking`, `service_tier`, `tool_choice` and `schema`.
- **Thinking off.** The Interactions API has levels of thinking and no way to have none, so `SetThinking(false)` on `GeminiInteractionModel` fails the call as `UNSUPPORTED` (a lenient request leaves it out). `SetEffort("low")` keeps the thinking short; `SetThinking(true)` asks for summaries of it.
- **Continuing an interaction.** With `SetPreviousReplyId`, the turn of the conversation that is that reply, and everything before it, is not sent again: the server holds it. Turns after it are sent, also when you continue from an older reply. A conversation that does not hold the named reply is sent whole.
- **Calls that have run.** A function call whose result the interaction already holds is a `hosted_call` part with its `tool_result`, not one of `GetToolCalls()`.
- **Several candidates.** A `GeminiModel` stream with `candidate_count` above 1 succeeds only when every candidate asked for has finished.
- **Anything else.** `Set(member, json)` writes a member of the request body; an object is merged into the one there. The name is one member, not a path: `Set("generationConfig", config)` for `responseModalities` or `speechConfig`, `Set("safetySettings", list)` for the safety settings. What a request says itself (its history, system prompt, tools, cached content, store, background and previous reply id, and whether it is streamed) is not replaced by a member set on the model.
- **Parts.** Text, images, audio, video and documents, as bytes, by address or as an uploaded file (`GeminiFile->ToPart()`), and tool results. `GetMedia()` has the images and audio a model made.
- **Hosted tools.** Google Search, URL context, code execution, file search, computer use, maps and remote MCP servers. `AiHostedTool->Set` writes a member of the tool's entry.
- **Tool calls.** A reply added back to the conversation goes back as the model wrote it, thought signatures included. A call recorded from another provider has no signature, which Gemini 3 and later require.
- **Refused or cut off.** A blocked prompt or a filtered answer is a `REFUSED` reply. Such a reply, and one that was cut off, hands you no tool call to run.
- **Tokens.** `GetOutputTokens()` counts the thinking (`GetReasoningTokens()` says how much), and `GetInputTokens()` the tool results put into the prompt. A count that is not a whole number fails the reply.
- **The whole answer.** `GetRaw()` is the response or the interaction as the API gave it.
- **Embeddings** are `GeminiEmbedder`'s ([below](#embeddings)).

### Moving from the `gemini` library's model calls

| Was (`API.Google.Gemini`) | Write now (`API.AI`) |
|---|---|
| `Model->GenerateContent(name, content, key)` | `GeminiModel->New(name, key)->Generate(request)` |
| `Content`, `TextPart`, `BinaryPart`, `FileDataPart` | `AiPart->Text`, `Image`, `Document`, `FileRef` with `conversation->AddUserParts` |
| `Model->StreamContent`, `ContentStream` | `model->Stream(request)`, `AiStream` |
| `Chat->New(model, key)`, `SendPart` | `AiChat->New(GeminiModel->New(model, key))`, `Send`, `SendParts` |
| `FunctionType` and callbacks | `AiToolSpec`, `reply->GetToolCalls()`, `chat->AddToolResult`, `chat->Send()` |
| `GenerationConfig` | `request->GetOptions()` |
| `Model->EmbedContent` | `GeminiEmbedder->Embed`: one text or one medium to a vector. One vector for several parts together (an image with its caption), and the task types other than `QUERY` and `DOCUMENT`, are gone |
| `Interaction`, `InteractionRequest` | `GeminiInteractionModel`, `AiRequest` |
| `Candidate`, `GetAllText` | `AiReply`, `GetText` |
| `Nil` and `EndPoint->GetLastError()` | the reply is never `Nil`: `IsOk()`, `GetError()`, `GetKind()` |

## OpenAI

`OpenAIModel` speaks the Responses API, the one OpenAI's own features are in. `OpenAIChatModel` speaks Chat Completions, which compatible servers (vLLM, llama.cpp, LM Studio and others) speak too. Both send whole and streamed requests. Speech is `AiTranscriber` and `AiSynthesizer` of this library ([Speech](../AI.md#speech)). What else OpenAI does beside running a model (images, files, batches, tuning) is in [the `openai` library](openai.md).

```ruby
use API.AI;

class AskOpenAI {
  function : Main(args : String[]) ~ Nil {
    # Nil for the key: OPENAI_API_KEY, else openai_api_key.dat
    model := OpenAIModel->New("gpt-6-luna", Nil);
    request := AiRequest->New("What changed in the news today?");
    request->AddHostedTool(AiHostedTool->WebSearch());

    stream := model->Stream(request);
    while(stream->HasNext()) {
      piece := stream->Next();
      if(piece->GetKindName()->Equals("text")) {
        piece->GetText()->Print();
      };
    };
    ""->PrintLine();

    reply := stream->GetReply();
    if(<>reply->IsOk()) {
      reply->GetError()->ErrorLine();
      return;
    };

    # ask a follow-up of the response the server kept: only the new question goes out
    conversation := request->GetConversation();
    conversation->AddAssistant(reply, model->GetName());
    conversation->AddUser("Say more about the first one.");
    next := AiRequest->New(conversation);
    next->SetPreviousReplyId(reply->GetId());
    model->Generate(next)->GetText()->PrintLine();
  }
}
```

| | `OpenAIModel` (`openai-responses`) | `OpenAIChatModel` (`openai`) |
|---|---|---|
| Parts | text, images, documents, uploaded files | text, images, wav and mp3 audio, documents, uploaded files |
| Tools | function, custom (text input), hosted | function, custom (text input) |
| Options | `max_tokens`, `temperature`, `top_p`, `effort`, `thinking`, `verbosity`, `logprobs`, `service_tier`, `tool_choice`, `parallel_tool_calls`, `schema`, `set` | the same without `thinking`, with `seed`, `stop`, the penalties and `candidate_count` |
| Server state | previous reply, conversation, store, background | store |

- **Turns.** A reply added back to the conversation goes out as the items it came as, reasoning included, so a tool loop with a reasoning model is accepted. Another provider's turn is sent as its text and calls. `OpenAIChatModel` sends a compatible server's `reasoning_content` back with the tool calls it led to, to the address that gave it.
- **Reasoning.** `SetThinking(true)` asks for summaries, which `GetThinking()` reads; `SetThinking(false)` turns reasoning off. `SetEffort` sets how hard the model thinks.
- **Hosted tools.** Web search, code execution, file search, computer use (the API takes no screen size), image generation, a shell, file patches and MCP servers, which are called without approval unless the tool is `Set("require_approval", ...)`. Add a tool with no `AiHostedTool` of its own with `options->Set("tools", array)`: it is added to the request's own. URL context and maps are refused. Image generation, the shell and patches are this model's alone.
- **Images.** `AiHostedTool->ImageGeneration()` gives the reply an image part, after the hosted call `image_generation_call`, whose arguments hold the `revised_prompt`. An image that failed is a tool result with `IsError()` true. `Set` chooses `size`, `quality`, `output_format` and the rest.
- **Shell commands and patches.** `AiHostedTool->Shell()` and `ApplyPatch()` run and change nothing. `AiShellCall->Pending(reply)` and `AiPatchCall->Pending(reply)` give the program the calls to decide on. Answer each with `conversation->AddItem`: `call->AddOutput(stdout, stderr, exit_code)` for each command and then `ToOutput()`, or `Decline(reason)`; for a patch, `Applied(message)` or `Failed(message)`. Both lists are empty for a reply that failed, was cut short or is still running. Treat the commands, paths and patches as untrusted input. `Shell()->Set("environment", ...)` asks for a container of OpenAI's, which runs its own commands.
- **A call you answer yourself.** Computer use, shell, patch and MCP approval requests stop the reply with the reason `other` and are hosted calls. Answer with `conversation->AddItem(json)` and send again; `AiChat` does that with `chat->Send()`.
- **Stored and background work.** `SetPreviousReplyId`, `SetConversationId`, `SetStore` and `SetBackground` are `AiRequest`'s. A queued background reply is a success whose stop reason is `other`; get its result with `API.OpenAI.Responses.StoredResponse->Wait`.
- **Over a WebSocket.** `API.OpenAI.Responses.ResponsesSocket` is an `OpenAIModel` that keeps one connection, for long tool loops. It keeps the key and headers it was opened with: after a change to either on the endpoint it refuses to send, so open another.
- **Custom tools.** `AiToolSpec->SetTextInput()` makes a tool take free text, and `SetGrammar("lark", ...)` or `SetGrammar("regex", ...)` text of that shape. Read it with `call->GetInput()`; a handler also finds it as the argument `input`.
- **Compatible servers.** Point the model at one with `SetEndpoint(AiEndpoint->New(url)->SetKey(key))`. The environment's key is used for `https://api.openai.com` only. Current OpenAI models refuse function tools on Chat Completions unless reasoning is `none`: use `OpenAIModel` for OpenAI itself.

### Picking a model by name

`AiModels->Open` takes `provider:model`, for a program that is told at run time which to use: `openai`, `openai-chat`, `anthropic`, `gemini`, `gemini-interactions` or `ollama`, and `replay:path` for a saved [log](#keys-addresses-and-records). `AiModels->OpenEmbedder` does the same for embedders. An unknown name gives `Nil`.

```ruby
model := AiModels->Open("ollama:qwen3:8b");
if(model <> Nil) {
  model->Generate("Name one prime above 100.")->GetText()->PrintLine();
};
```

### Moving from the `openai` library's model calls

| Was | Write now (`API.AI`) |
|---|---|
| `-lib openai,net,net_server,json,cipher,misc` | `-lib @ai_api` |
| `ResponseRequest->New(model, text)->Send(token)` | `OpenAIModel->New(model, token)->Generate(text)` |
| `ResponseRequest->Stream`, `ResponseStream` | `OpenAIModel->Stream(request)`, `AiStream` |
| `Response->Respond(model, message, token)` | `OpenAIModel->New(model, token)->Generate(text)`, or an `AiConversation` for roles |
| `SetInstructions`, `SetMaxOutputTokens`, `AddMessage` | `conversation->SetSystem`, `options->SetMaxTokens`, `conversation->AddUser` |
| `SetPreviousResponseId`, `SetConversation`, `SetStore`, `SetBackground` | `request->SetPreviousReplyId`, `SetConversationId`, `SetStore`, `SetBackground` |
| `AddTool(Tool)`, `AddWebSearch`, `AddFileSearch`, `AddMcp` | `request->AddTool(spec)`, `AddHostedTool(AiHostedTool->...)` |
| `response->GetFunctionCalls()`, `AddFunctionOutput(id, text)` | `reply->GetToolCalls()`, `conversation->AddToolResult(id, name, text, is_error)` |
| `ResponseRequest->AddFile`, `AddImage` | `AiPart->FileRef`, `Image`, `ImageUrl`, `Document` in `AddUserParts` |
| `Chat.Completion->Complete`, `CompleteWithTools`, `ChatStream` | `OpenAIChatModel->Generate`, `Stream` |
| `Embedding->Create` | `OpenAIEmbedder` ([Embeddings](#embeddings)) |
| `Response->Retrieve`, `Cancel`, `Delete`, `Wait` | `API.OpenAI.Responses.StoredResponse` (`-lib openai`) |
| `ResponsesSocket->Open(token)` | `ResponsesSocket->Open(endpoint, model)`, then `Generate` or `Stream` |
| `EndPoint->SetApiKey`, `SetBaseUrl`, `SetCertificate`, `SetTimeout` | `AiEndpoint->...->SetKey`, `AiEndpoint->New(url)`, `SetCertificate`, `SetTimeoutMs` |
| `EndPoint->GetLastError()` | `reply->GetError()`, `GetKind()`, `GetHttpStatus()` |
| `McpToolBridge->ToOpenAiJson()`, `GetFunctions()` | `GetTools()` with `AiToolSpec->New`, then `Run`; or `McpAgentTools` for an agent |

## Errors

Every call returns a reply, never `Nil`. `IsOk()` says whether it worked; `GetError()` says why not, with keys taken out; `GetKind()` and `GetKindName()` give the kind:

| Kind | Means |
|---|---|
| `CONFIG` | the request or the setup is wrong (a value out of range, no key, a tool choice with no tools): nothing was sent |
| `UNSUPPORTED` | the model does not send something the request asks for: nothing was sent |
| `TRANSPORT`, `TIMEOUT` | the server was not reached, or did not answer in time |
| `HTTP` | the server answered with an error status (`GetHttpStatus()`) |
| `PROTOCOL` | the answer could not be read |
| `REFUSED` | the provider withheld the answer; what text came with it can still be read |

## Requests

`AiRequest->New(prompt)` asks one question, `AiRequest->New(conversation)` sends a whole conversation, and `AiRequest->Completion(prompt)` asks for raw text to be continued.

| To | Use |
|---|---|
| set the usual options | `request->GetOptions()->SetMaxTokens(500)->SetTemperature(0.2)` |
| set them for every call of a model | `model->SetOptions(options)`; a request's own values win |
| name a provider's option that has no setter | `options->Set("name", value)` |
| let a model leave out options it can't send | `options->SetLenient(true)`; `reply->GetDropped()` names what was left out. A request's `SetLenient(false)` wins over a model's `true` |
| ask for JSON of a given shape | `options->SetSchema("name", schema)`, then `reply->GetJson()` ([below](#json-that-fits-a-schema)) |
| send images and files | `conversation->AddUserParts(parts)` with `AiPart->Text`, `Image`, `ImageUrl`, `Audio`, `Document`, `DocumentUrl`, `FileRef` |
| offer your own functions | `request->AddTool(AiToolSpec->New(name, description, schema))`; `SetStrict(true)` or `SetStrict(false)` on the tool says which, and then the model has to support `strict_tools` |
| offer the provider's tools | `request->AddHostedTool(AiHostedTool->WebSearch())`, `CodeExecution()`, `UrlContext()`, `FileSearch(ids)`, `McpServer(name, url)` and others |
| continue something the provider keeps | `SetPreviousReplyId`, `SetConversationId`, `SetCachedContent`, `SetStore`, `SetBackground` |

Leniency drops options only. A part, a hosted tool or a conversation id is never left out, because without it the model would be asked something else.

A reply has its text (`GetText`), tool calls (`GetToolCalls`), why it stopped (`GetStopReason`) and token counts. `GetParts()` is the same content in order, and where a model gives them it also holds thinking (`GetThinking`), media (`GetMedia`) and the calls and results of tools the provider ran. Text and calls are never held twice: `GetText()` is the text of the text parts, and `GetToolCalls()` the calls of the `tool_call` parts, the ones your program answers. A call the provider ran itself is a `hosted_call` part (`AiPart->HostedCall`) and is not among them. A reply may also carry citations, log probabilities, other candidates and cache and reasoning token counts.

## Chat and tools

`AiChat` keeps the history of one conversation. A call that fails leaves the history as it was, so it can be sent again. `Send(prompt)` and `SendParts(parts)` send a message. When the model asks for a tool, give each result with `AddToolResult`, which takes it only for the call's own id and tool name, and then call `Send()`:

```ruby
use API.AI, Data.JSON, Collection;

class ToolRound {
  function : Main(args : String[]) ~ Nil {
    script : Vector<AiReply> := [
      AiReply->Ask("c1", "weather", "{\"city\": \"Paris\"}"),
      AiReply->Say("It is 18C in Paris.")];
    chat := AiChat->New(ScriptedModel->New(script));
    chat->AddTool(AiToolSpec->New("weather", "The weather in a city",
      json {"type": "object", "properties": {"city": {"type": "string"}}, "required": ["city"]}));

    reply := chat->Send("What is the weather in Paris?");
    calls := reply->GetToolCalls();
    each(i : calls) {
      call := calls->Get(i);
      city := call->GetArgument("city");
      "asked for {$(call->GetName())} of {$city}"->PrintLine();
      # your code runs the tool and hands back the result
      chat->AddToolResult(call->GetId(), call->GetName(), "18C", false);
    };
    # the results are in; send them
    chat->Send()->GetText()->PrintLine();
  }
}
```

```text
$ obc -src tools.obs -lib ai_api,llm_util,regex,json,net,cipher,misc
$ obr tools.obe
asked for weather of Paris
It is 18C in Paris.
```

An [agent](agent.md) does this loop for you, with limits and your approval.

## Streaming

`model->Stream(request)` and, in a chat, `Stream(prompt)`, `StreamParts(parts)` and `Stream()` (after tool results) return an `AiStream`: read it with `HasNext()` and `Next()`, which gives one part at a time, and get the whole reply, with its errors and token counts, from `GetReply()`. `AnthropicModel` hands out each piece as the server writes it, and a call of your tool only once the reply has said that it stopped for it. `ScriptedModel` hands out its reply in pieces of `SetChunkSize` characters. `OllamaModel` hands out the text and thinking as each line arrives, and the Gemini models as each event arrives; their calls and media come once the whole reply has been read. The OpenAI models hand out text and reasoning as they arrive, and calls once the reply is whole.

A recorded stream replays with the same text, in pieces that need not be cut at the same places. A stream that failed replays the text it had handed out and then the failure.

## Embeddings

An embedder turns texts into vectors: `Embed(texts)` returns `AiEmbeddings`, which reports errors as a reply does. Keys, addresses (`SetEndpoint`), retries, masking and `SetLog` work as they do for a model. All the inputs of a call go in one request.

| Embedder | Needs | Takes besides texts |
|---|---|---|
| `OpenAIEmbedder->New(model, Nil)`, also for compatible servers | `OPENAI_API_KEY` | `SetDimensions` |
| `GeminiEmbedder->New(model, Nil)` | `GOOGLE_API_KEY` or `GEMINI_API_KEY` | images, audio, documents and uploaded files; `SetDimensions`, every `SetTask`, `SetTitle`, `AddCombined` |
| `OllamaEmbedder->New(model)` | a local server | images and audio; `SetDimensions`, `SetTruncate` |

```ruby
embedder := OllamaEmbedder->New("nomic-embed-text");
made := embedder->Embed(["the cat sat", "on the mat"]);
if(made->IsOk()) {
  made->GetVector(0)->Size()->PrintLine();
}
else {
  made->GetError()->PrintLine();
};
```

A provider's embedder does not know the length of its model's vectors before it is called: `GetDimension()` is 0 until a call that asked for no length (no `SetDimensions`) has answered, and says that length from then on. To size an index before indexing anything, embed one text first and take the result's `GetDimension()`.

Anything else an `AiEmbedRequest` asks for fails as `UNSUPPORTED` and nothing is sent. `SetTask` says what the vectors are for. `QUERY` (what is searched for) and `DOCUMENT` (what is searched, with a title if there is one) are for searching. `GeminiEmbedder` also takes `SEMANTIC_SIMILARITY`, `CLASSIFICATION`, `CLUSTERING`, `QUESTION_ANSWERING`, `FACT_VERIFICATION` and `CODE_QUERY`.

`AddText` and `AddInput` give each input a vector of its own. `AddCombined(parts)` gives several parts one vector together, such as an image with its caption. It needs `GeminiEmbedder` with `gemini-embedding-2`, and with a task or a title the parts must all be texts.

An embedder of your own derives from `AiEmbedder`, and then has the same checks and the same log:

```ruby
use API.AI, Collection;

# an embedder of your own: here each text becomes its length and its number of spaces
class Lengths from AiEmbedder {
  New() {
    # the request fields this one takes, besides the texts
    Parent(["dimensions"]);
  }

  method : public : GetName() ~ String {
    return "lengths";
  }

  method : public : GetSettings() ~ String {
    return Nil;
  }

  method : Exchange(request : AiEmbedRequest) ~ AiEmbeddings {
    result := AiEmbeddings->New();
    inputs := request->GetInputs();
    each(i : inputs) {
      text := inputs->Get(i)->GetText();
      spaces := 0;
      each(j : text) {
        if(text->Get(j) = ' ') {
          spaces += 1;
        };
      };
      vector := [text->Size()->As(Float), spaces->As(Float)];
      result->Add(vector);
    };
    return result;
  }
}

class Embed {
  function : Main(args : String[]) ~ Nil {
    # record the call, then answer it from the log
    log := AiLog->New();
    embedder := Lengths->New();
    embedder->SetLog(log);
    texts := ["the cat sat", "on the mat"];
    vectors := embedder->Embed(texts);
    "{$(vectors->GetSize())} vectors of {$(vectors->GetDimension())} numbers"->PrintLine();

    log->Save("embed.log");
    loaded := AiLog->Load("embed.log");
    if(loaded <> Nil) {
      again := Lengths->New();
      again->SetLog(loaded);
      first := again->Embed(texts)->GetVector(0);
      "replayed: {$(first[0]->As(Int))} characters, {$(first[1]->As(Int))} spaces"->PrintLine();
    };

    # this embedder takes no task, so the call fails and says so
    request := AiEmbedRequest->New()->AddText("hello")->SetTask(AiEmbedRequest->Task->QUERY);
    refused := Lengths->New()->Embed(request);
    "{$(refused->GetKindName())}: {$(refused->GetError())}"->PrintLine();
  }
}
```

```text
$ obc -src embed.obs -lib ai_api,llm_util,regex,json,net,cipher,misc
$ obr embed.obe
2 vectors of 2 numbers
replayed: 11 characters, 2 spaces
UNSUPPORTED: the lengths embedding model does not support task: nothing was sent
```

An embedding call that asks for something the embedder does not take always fails; there is no leniency for it.

## JSON that fits a schema

`reply->GetJson()` reads a reply's text as JSON, and holds it to the schema of the request (`AiOptions->SetSchema`) in your program, whether or not the model was sent the schema. It gives `Nil`, with the reason in `GetJsonError()`, when the call failed, the reply was cut off at the output limit, the text is not exactly one JSON value, or the value does not fit:

```ruby
use API.AI, Data.JSON, Collection;

class Typed {
  function : Main(args : String[]) ~ Nil {
    # stand-ins: a real embedder is OllamaEmbedder->New("nomic-embed-text") and so on
    script : Vector<AiReply> := [AiReply->Say("{\"city\": \"Paris\"}"), AiReply->Say("{\"town\": \"Paris\"}")];
    model := ScriptedModel->New(script);

    fields := json {"city": {"type": "string"}};
    schema := json {"type": "object", "required": ["city"], "properties": fields};
    request := AiRequest->New("The capital of France, as JSON.");
    request->GetOptions()->SetSchema("place", schema);

    each(i : 2) {
      reply := model->Generate(request);
      value := reply->GetJson();
      if(value <> Nil) {
        value->ToString()->PrintLine();
      }
      else {
        reply->GetJsonError()->PrintLine();
      };
    };
  }
}
```

```text
$ obc -src typed.obs -lib "@ai_api"
$ obr typed.obe
{"city":"Paris"}
the reply does not fit the schema: /city: the required property 'city' is missing
```

`NaN`, `Infinity` and `-Infinity` are read, as Python's `json.loads` reads them, although RFC 8259 has none of the three; `NaN` also passes `minimum` and `maximum`. Test the value where that matters. `StructuredCall` refuses all three.

`GetJson` takes the reply as it is. To ask again with the errors, to find the JSON inside other text or to mend it, use `StructuredCall->New(model, schema)`, which works with every model ([LLM utilities](llm_util.md)).

## A model of your own

Derive from `AiModel` and write `GetName()`, `GetSettings()` (may return `Nil`) and `Exchange(request)`. Tell `Parent` what your `Exchange` sends, so that everything else fails instead of being ignored:

```ruby
class MyModel from AiModel {
  New() {
    Parent(["max_tokens", "temperature", "seed"]);
  }

  # GetName, GetSettings, and Exchange, which reads request->GetOptions()
}
```

With `Parent()` the model takes nothing beyond the conversation and the tools. A model that puts parts on its replies has to name `parts`, or the next turn of a conversation that holds them fails.

## Keys, addresses and records

- Where requests go, the key, a certificate, extra headers, timeouts and retries are an `AiEndpoint`: `model->SetEndpoint(AiEndpoint->New(url)->SetKey(key))`. A key from the environment or a key file is used only at the provider's own address. See [asking a model without an agent](agent.md#ask-a-model-without-an-agent).
- **Each call hides what it sent.** The key, the endpoint's credential headers and what the request sends as a credential are taken out of that call's reply, stream pieces, errors, kept request and answer, and log record: a hosted tool's token, and a value given with `AiHostedTool->AddHeader` or written by hand under a name whose last word is a credential's (`Set("api_key", ...)`, `db_password` or `client_secret` inside a value, `authorization`, `session_cookie`, `X-Figma-Token`). That last word is `auth`, `oauth`, `bearer`, `passwd`, `cookie` or `credential...`; or ends in `token`, `secret`, `password`, `authorization` or `apikey`; or is `key` after `api`, `secret`, `private`, `access`, `subscription`, `auth`, `functions`, `app`, `client` or `master`; or is `header`, `value` or `string` after `authorization` or `cookie` (`cookie_value`); or ends in one of those pairs written as one word, since a header's name has no case (`x-clientkey`, `cookievalue`). So `authorization_status`, `token_count`, `session_name` and `max_tokens` are not such names. The log goes by the same names, and so does which of an endpoint's headers are credentials (`AiEndpoint->IsCredentialName`). `metadata`, messages and a tool's arguments are not looked through. Give a secret under another name to `Redactor->Add`, or a header to `AddHeader`.
- **A guess never changes an answer.** A hosted tool's header of 8 characters or more under a name of your own (`X-Workspace`), and a parameter of an address taken for a credential by part of its name (`?sort_key=`), may be nothing secret. They are masked in errors, in the kept request and answer, and in what a log records of the request; they are left in the reply's text, stream pieces, refusals, raw form and tool arguments.
- Only what goes on the wire counts: a header or an item the model leaves out of the request is not hidden. A tool's or an answer's schema holds no credentials, whatever its properties are called (`cookie`, `token`).
- A call that does not send a value leaves it as it is: a later prompt or reply that repeats a hosted tool's password is not changed. What you hand over as a key stays hidden for the life of the program: a model's key, `AiEndpoint->SetKey` and its credential headers, `AiHostedTool->SetAuthorization`, `Redactor->Add`, and what an address holds that is secret.
- An answer is read as it came, and what is made of it is struck, so a key that spells a word the answer is read by (`completed`, `assistant`) changes the reply's text and never whether the reply is good.
- A secret a server sends back is struck from the words of a reply when it is 8 characters or more. A shorter one, a stand-in such as `ollama` for a local server, is left in the answer's words, a refusal's too; errors and logs mask it as they mask any key.
- A hosted tool's token or header goes over plain `http` to this machine only, and so does a hosted tool's header under any name but `Accept`, `Accept-Encoding`, `Accept-Language`, `Cache-Control`, `Content-Type`, `User-Agent` and `Idempotency-Key`.
- `model->SetLog(log)` records each call, and a replay of the saved log answers with no key and no network. Every part of a request is compared, so a changed request does not get another's answer (a credential inside a URL is the [known exception](../BACKLOG.md#ai-models-apiai)). Keys are masked. The answer, and the body it came in, are written as your program got them, so a replay gives the same words and tool arguments: a key of fewer than 8 characters or a guessed value that an answer says is in the file. A key of 8 characters or more, one given to `Redactor->Add`, and text shaped like a key are marked in an answer too, and that call can't be replayed: the replay stops and says why. A label alone (a line `Cookie: ...`, a member named `password`) marks nothing in an answer. Media you send is recorded as its size and a salted digest, not its bytes, and media a model sends back is kept so it can be replayed. [More on record and replay](../AI.md#record-and-replay).
- Test your own code with `ScriptedModel`: `GetLastRequest()` shows what was asked, `SetUnsupported(name)` makes it refuse something, and `SetChunkSize(n)` sets the size of its stream pieces.

## Main classes

| Class | What you do with it |
|---|---|
| `AiModel` | ask: `Generate`, `Stream`, `Supports`, `SetOptions`, `SetEndpoint`, `SetLog` |
| `AiModels` | open a model, an embedder, a transcriber or a synthesizer by name |
| `AiRequest`, `AiOptions` | say what to ask and how |
| `AiReply` | read the answer or the error |
| `AiConversation`, `AiMessage`, `AiPart` | the messages and replies and what is in them |
| `AiChat` | keep one conversation going |
| `AiToolSpec`, `AiHostedTool`, `AiToolCall` | describe tools and read the calls |
| `AiStream` | read a reply in pieces |
| `OpenAIEmbedder`, `GeminiEmbedder`, `OllamaEmbedder`, `AiEmbedder`, `AiEmbedRequest`, `AiEmbeddings` | turn texts and media into vectors |
| `AiTranscriber`, `AiSynthesizer`, `AiAudio`, `OpenAITranscriber`, `GeminiSynthesizer` and the other adapters | [speech](../AI.md#speech) to text and back |
| `StructuredCall`, `StructuredOutcome` | ask for JSON of a given shape, and again until it fits |
| `AiEndpoint`, `AiLog`, `Redactor` | addresses and keys, record and replay, masking |
| `AiRest`, `AiData` | a provider's other services (model management, files) with the endpoint's keys, retries and masking; the `ollama` library is built on them |

## More

- [AI guide](../AI.md#requests-and-replies-apiai)
- [Agents](agent.md): a model that calls your functions until the job is done
- [API reference: `AiModel`](https://www.objeck.org/api/latest/api.ai-aimodel.html)
- Source: [`ai_api.obs`](../../core/compiler/lib_src/ai_api.obs)
