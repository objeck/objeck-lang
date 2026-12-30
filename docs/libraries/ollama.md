# Ollama

**In plain words:** Ollama is a free program that runs chat models on your own computer. Install it first, from ollama.com. New to Objeck? [Start here](../GETTING_STARTED.md).

Run a language model on your own machine and use it from an Objeck program: chat, stream the answer, let the model call your functions, read images and make embeddings. A local server needs no API key, and nothing is sent to a cloud service. The same classes also talk to Ollama Cloud.

Two libraries take part:

- **Asking a model** is `OllamaModel` and `OllamaEmbedder` of [`API.AI`](ai_api.md), the classes every provider uses.
- **Looking after the server** (listing, pulling and creating models, Ollama Cloud's search and account) is `API.Ollama`.

| | To ask a model | To manage the server as well |
|---|---|---|
| `use` | `API.AI` | `API.Ollama, API.AI` |
| Compile with | `-lib ai_api,llm_util,regex,json,net,cipher,misc` | `-lib ollama,ai_api,llm_util,regex,json,net,cipher,misc` |
| Needs | [Ollama](https://ollama.com) running, and a model: `ollama pull llama3.2` ([which models](../MODELS.md#ollama-models)) | a running server |

## Example

Ask one question and print the answer as it is written. The program is [`ollama.obs`](../../programs/examples/libraries/ollama.obs):

```ruby
use API.AI;

class AskOllama {
  function : Main(args : String[]) ~ Nil {
    # ask the command line's question, or a default one
    question := "In one sentence, why is the sky blue?";
    if(args->Size() > 0) {
      question := args[0];
    };

    # no key: the default address is the server on this machine
    model := OllamaModel->New("llama3.2");
    # Ollama's own settings: the context window, and how long the model stays loaded
    model->SetNumCtx(4096)->SetKeepAlive("10m");

    # the system prompt steers every reply; the token limit bounds its length
    conversation := AiConversation->New();
    conversation->SetSystem("Answer briefly.");
    conversation->AddUser(question);
    request := AiRequest->New(conversation);
    request->GetOptions()->SetMaxTokens(200);

    # the reply's text as it arrives
    stream := model->Stream(request);
    while(stream->HasNext()) {
      piece := stream->Next();
      if(piece->GetKindName()->Equals("text")) {
        piece->GetText()->Print();
      };
    };
    ""->PrintLine();

    # the whole reply, which says whether the call worked
    reply := stream->GetReply();
    if(<>reply->IsOk()) {
      # no server, no such model and so on
      "no reply: {$(reply->GetError())}"->PrintLine();
    };
  }
}
```

```text
$ obc -src ollama.obs -lib ai_api,llm_util,regex,json,net,cipher,misc
$ obr ollama.obe

no reply: no response from the Ollama server at http://localhost:11434
```

That is the output with no Ollama server running: an empty answer, then the reason. With a server, the first line is the model's answer, worded differently each run.

How it works:

- `OllamaModel->New(model)` names a model and contacts nothing.
- `Stream` returns the answer in pieces; `Generate` takes the same requests and returns it whole.
- A call always returns a reply. `IsOk()` says whether it worked, `GetError()` why not and `GetKind()` what kind of failure it was.

## A server elsewhere, and Ollama Cloud

An `AiEndpoint` says where the server is:

```ruby
model := OllamaModel->New("qwen3:8b");
model->SetEndpoint(AiEndpoint->New("http://192.168.1.20:11434"));

# https://ollama.com; the key is read from OLLAMA_API_KEY, or given with SetKey
cloud := OllamaModel->New("gpt-oss:120b");
cloud->SetEndpoint(AiEndpoint->OllamaCloud());
```

`OLLAMA_API_KEY` is sent to `https://ollama.com` and nowhere else. A server of your own that wants a token gets it with `SetKey`.

## Ollama's settings

| To set | Use |
|---|---|
| the context window, for every call | `model->SetNumCtx(8192)` |
| any other of the model's `options` (`min_p`, `repeat_penalty`, `num_gpu` and so on) | `model->SetOption("min_p", 0.05)` |
| how long the model stays loaded | `model->SetKeepAlive("10m")` |
| the usual settings | `request->GetOptions()`: `SetMaxTokens`, `SetTemperature`, `SetTopP`, `SetTopK`, `SetSeed`, `SetStop` |
| thinking | `SetThinking(true)`, or a level with `SetEffort("low")`; read it with `reply->GetThinking()` |
| JSON of a given shape | `SetSchema("name", schema)`, then `reply->GetJson()` (not on Ollama Cloud) |
| `options` for one call, or another member of the request | `request->GetOptions()->Set("options", json {"num_ctx": 2048})` |

A request asking for something Ollama has no setting for, such as `tool_choice`, fails with the kind `UNSUPPORTED` and nothing is sent. The durations and counts the server reports are in `reply->GetRaw()`.

## Raw completion

`AiRequest->Completion(prompt)` sends one prompt to `/api/generate`, with no conversation. `SetRaw(true)` leaves out the model's template, and `SetSuffix` asks for the text between the two, with a model that can fill in:

```ruby
model := OllamaModel->New("codellama:7b");
request := AiRequest->Completion("function : Double(n : Int) ~ Int {");
request->SetSuffix("}");
reply := model->Generate(request);
```

## Let the model call your functions

The [agent library](agent.md) runs the tool loop. Pick a model that supports tools.

```ruby
use API.Agent, API.AI, Data.JSON;

class ToolsOllama {
  function : Main(args : String[]) ~ Nil {
    # the tools the model may call
    registry := ToolRegistry->New();
    registry->Add(AgentTools->Calculator());

    # pick a model that supports tools; SetEndpoint names a server elsewhere
    backend := OllamaModel->New("qwen3:8b");
    backend->SetEndpoint(AiEndpoint->New("http://localhost:11434"));

    agent := Agent->New(backend, registry);
    result := agent->Run("What is 17 * 23? Use the calculator.");
    if(result->IsCompleted()) {
      result->GetText()->PrintLine();
    }
    else {
      "{$(result->GetStopReason())}: {$(result->GetError())}"->PrintLine();
    };
  }
}
```

```text
$ obc -src tools.obs -lib agent,ai_api,llm_util,regex,json,net,cipher,misc
$ obr tools.obe
error: no response from the Ollama server at http://localhost:11434
```

That is without a server. To run the loop yourself, offer tools with `AiChat->AddTool` or `AiRequest->AddTool` ([chat and tools](ai_api.md#chat-and-tools)).

## Images and embeddings

```ruby
use API.AI, Collection, System.IO.Filesystem;

class DescribeOllama {
  function : Main(args : String[]) ~ Nil {
    parts := Vector->New()<AiPart>;
    parts->AddBack(AiPart->Text("What is in this picture?"));
    parts->AddBack(AiPart->Image("image/png", FileReader->ReadBinaryFile("picture.png")));
    conversation := AiConversation->New();
    conversation->AddUserParts(parts);
    # a model that reads images, such as llava
    reply := OllamaModel->New("llava")->Generate(AiRequest->New(conversation));
    text := reply->IsOk() ? reply->GetText() : reply->GetError();
    text->PrintLine();

    # one vector for each text
    vectors := OllamaEmbedder->New("nomic-embed-text")->Embed(["How fast does moss grow?"]);
    if(vectors->IsOk()) {
      "{$(vectors->GetDimension())} dimensions"->PrintLine();
    }
    else {
      vectors->GetError()->PrintLine();
    };
  }
}
```

## Manage the server's models

The calls of `API.Ollama` take the endpoint first. They answer with an `AiResult` or an `AiStatus`, which report errors as a reply does.

```ruby
use API.Ollama, API.AI;

class ListOllama {
  function : Main(args : String[]) ~ Nil {
    server := AiEndpoint->Ollama();

    models := Model->List(server);
    if(<>models->IsOk()) {
      models->GetError()->PrintLine();
      return;
    };

    each(model in models->Get()) {
      pulled := model->GetPulled();
      "{$(pulled->GetName())}: {$(pulled->GetSize())} bytes"->PrintLine();
    };
  }
}
```

```text
$ obc -src list.obs -lib ollama,ai_api,llm_util,regex,json,net,cipher,misc
$ obr list.obe
no response from the Ollama server at http://localhost:11434
```

`Model` also has `Running`, `Show`, `Version`, `Pull`, `Push`, `Create`, `Copy`, `Delete` and the blob calls. The long ones have a streamed form (`PullStream`, `PushStream`, `CreateStream`) that reports progress. Speech and transcription through the server's audio endpoints are `API.AI`'s `OllamaSynthesizer` and `OllamaTranscriber` (see [Speech](../AI.md#speech)), and `Cloud` has Ollama Cloud's web search, web fetch, usage and balance.

## Moving from the old classes

`API.Ollama` no longer asks models anything; `API.AI` does.

| Was (`API.Ollama`) | Write now (`API.AI`) |
|---|---|
| `-lib ollama,net,json,cipher,misc` | `-lib ai_api,llm_util,regex,json,net,cipher,misc`, with `ollama` as well for `API.Ollama` |
| `Completion->Generate(model, prompt)` | `OllamaModel->New(model)->Generate(AiRequest->Completion(prompt))` |
| `Completion->Generate` with files | `AiPart->Image("image/png", bytes)` in a message, as above |
| `Chat->New(model)`, `AddMessage`, `SendReply` | `AiChat->New(OllamaModel->New(model))`, `chat->SetSystem`, `chat->Send` |
| `chat->Stream`, `ReplyStream` | `chat->Stream` or `model->Stream`, an `AiStream` |
| `Tool`, `ToolCall`, `chat->AddToolResult(name, result)` | `AiToolSpec`, `AiToolCall`, `chat->AddToolResult(id, name, result, is_error)` then `chat->Send()` |
| `Options->New()->SetTemperature(0.2)->SetNumPredict(128)` | `request->GetOptions()->SetTemperature(0.2)->SetMaxTokens(128)` |
| `Options->SetNumCtx`, `SetMinP`, `SetRepeatPenalty` | `model->SetNumCtx`, `model->SetOption(name, value)` |
| a `keep_alive` argument | `model->SetKeepAlive(duration)` |
| `Model->Embed`, `Embeddings` | `OllamaEmbedder->New(model)->Embed(texts)` |
| `Reply->GetTokensPerSecond` | `eval_count` and `eval_duration` in `reply->GetRaw()` |
| `EndPoint->SetHost`, `SetApiKey`, `SetCertificate` | `AiEndpoint->New(url)->SetKey(key)->SetCertificate(path)`, given to `SetEndpoint` or to a call of `API.Ollama` |
| `Nil` on failure and `EndPoint->GetLastError()` | `IsOk()`, `GetError()`, `GetKind()` on what the call returns |

## Main classes

| Class | What you do with it |
|---|---|
| `OllamaModel` | ask: `Generate`, `Stream`, `SetNumCtx`, `SetOption`, `SetKeepAlive`, `SetEndpoint` |
| `OllamaEmbedder` | turn texts and images into vectors |
| `Model` | manage the server's models |
| `Decision` | structured decisions |
| `Cloud` | Ollama Cloud: web search and fetch, usage and balance |

## More

- [AI guide: Ollama](../AI.md#ollama-local-models) and [local models for agents](../AI.md#local-models-with-ollama)
- [`API.AI`](ai_api.md): requests, replies, chat, streaming, records
- Longer programs: [`programs/frameworks/ollama`](../../programs/frameworks/ollama/), and [`local_model_52.obs`](../../programs/deploy/local_model_52.obs), which ships with a release
- [API reference: `OllamaModel`](https://www.objeck.org/api/latest/api.ai-ollamamodel.html) and [`Model`](https://www.objeck.org/api/latest/api.ollama-model.html)
- Source: [`ai_api.obs`](../../core/compiler/lib_src/ai_api.obs) and [`ollama.obs`](../../core/compiler/lib_src/ollama.obs)
