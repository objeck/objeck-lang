# Ollama

**In plain words:** Ollama is a free program that runs chat models on your own computer. Install it first, from ollama.com. New to Objeck? [Start here](../GETTING_STARTED.md).

Run a language model on your own machine and use it from an Objeck program: chat, stream the answer, let the model call your functions, read images and make embeddings. There is no API key and nothing is sent to a cloud service. The same client also talks to Ollama Cloud.

| | |
|---|---|
| `use` | `API.Ollama` |
| Compile with | `-lib ollama,net,json,cipher,misc` |
| Needs | [Ollama](https://ollama.com) running, and a model: `ollama pull llama3.2` ([which models](../MODELS.md#ollama-models)) |

## Example

Ask one question. The program is [`ollama.obs`](../../programs/examples/libraries/ollama.obs):

```ruby
use API.Ollama;

class AskOllama {
  function : Main(args : String[]) ~ Nil {
    # ask the command line's question, or a default one
    question := "In one sentence, why is the sky blue?";
    if(args->Size() > 0) {
      question := args[0];
    };

    # a Chat keeps the history; false means "do not contact the server yet"
    chat := Chat->New("llama3.2", false);
    # the system message steers every reply, the user message is the question
    chat->AddMessage("system", "Answer briefly.");
    chat->AddMessage("user", question);

    # show what will be sent: useful when a reply is not what you expect
    "request: {$(chat->BuildRequest(Nil, Nil, Nil)->ToString())}"->PrintLine();

    # send the history as it stands (the three Nils: no new message, no options, no tools)
    reply := chat->SendReply(Nil, Nil, Nil);
    if(reply = Nil) {
      # no server, no such model and so on: the library says which
      "no reply: {$(EndPoint->GetLastError())}"->PrintLine();
      return;
    };
    reply->GetText()->PrintLine();
  }
}
```

```text
$ obc -src ollama.obs -lib ollama,net,json,cipher,misc
$ obr ollama.obe
request: {"messages":[{"content":"Answer briefly.","role":"system"},{"content":"In one sentence, why is the sky blue?","role":"user"}],"model":"llama3.2","stream":false}
no reply: no response from http://localhost:11434/api/chat: could not connect to localhost:11434: No connection could be made because the target machine actively refused it.
```

That is the output with no Ollama server running: the request, then the reason there was no reply. With a server, the second line is the model's answer, worded differently each run.

How it works:

- `Chat->New(model, false)` starts an empty history without contacting the server.
- `SendReply` sends the history and adds the answer to it, so you can keep asking.
- A failed call returns `Nil`, and `EndPoint->GetLastError()` says why.

## Stream the answer as it is written

```ruby
use API.Ollama;

class StreamOllama {
  function : Main(args : String[]) ~ Nil {
    chat := Chat->New("llama3.2", false);

    # ask and receive the answer in pieces
    stream := chat->Stream("Write a haiku about the sea.");
    if(stream = Nil) {
      "request failed: {$(EndPoint->GetLastError())}"->PrintLine();
      return;
    };

    while(stream->HasNext()) {
      stream->Next()->Print();
    };
    ""->PrintLine();

    # Nil means the stream broke before the model finished
    if(stream->GetReply() = Nil) {
      "stream failed: {$(EndPoint->GetLastError())}"->PrintLine();
    };
    stream->Close();
  }
}
```

```text
$ obc -src stream.obs -lib ollama,net,json,cipher,misc
$ obr stream.obe
request failed: no response from http://localhost:11434/api/chat: No connection could be made because the target machine actively refused it.
```

That is without a server. With one, the text prints as the model produces it.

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

That is without a server. To use a server on another machine, pass its address to `SetHost` (`EndPoint->SetHost` for `Chat` and `Completion`). For Ollama Cloud, set the host to `https://ollama.com` and give a key with `EndPoint->SetApiKey`.

## Main classes

| Class | What you do with it |
|---|---|
| `Chat` | hold a conversation: `AddMessage`, `SendReply`, `Stream`, `AddToolResult` |
| `Completion` | one prompt, one answer: `Generate`, with images or a JSON format |
| `Reply`, `ReplyStream` | read an answer whole or piece by piece |
| `Model` | manage and use models: `Embed`, `Create` and more |
| `EndPoint` | `SetHost`, `SetApiKey`, `GetLastError` |

## More

- [AI guide: Ollama](../AI.md#ollama-local-models) and [local models for agents](../AI.md#local-models-with-ollama)
- Longer programs: [`programs/frameworks/ollama`](../../programs/frameworks/ollama/), and [`local_model_52.obs`](../../programs/deploy/local_model_52.obs), which ships with a release
- [API reference: `Model`](https://www.objeck.org/api/latest/api.ollama-model.html)
- Source: [`ollama.obs`](../../core/compiler/lib_src/ollama.obs)
