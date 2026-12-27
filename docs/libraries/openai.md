# OpenAI

**In plain words:** Send a question to OpenAI's models over the internet and get the answer back. You need an API key, a password that identifies your paid account. New to Objeck? [Start here](../GETTING_STARTED.md).

Call OpenAI's models from an Objeck program: ask a question, stream the answer as it is written, let the model call your functions, and work with images, audio, embeddings and files. The key is read from your environment, and the request can be inspected before anything is sent.

| | |
|---|---|
| `use` | `API.OpenAI.Responses` (also `API.OpenAI.Chat`, `API.OpenAI.Audio`, `API.OpenAI`) |
| Compile with | `-lib openai,net,net_server,json,misc,cipher` |
| Needs | an API key in `OPENAI_API_KEY` to send anything |

## Example

Ask one question. Without a key the program prints the request instead of sending it. The program is [`openai.obs`](../../programs/examples/libraries/openai.obs):

```ruby
use API.OpenAI.Responses;

class AskOpenAI {
  function : Main(args : String[]) ~ Nil {
    # ask the command line's question, or a default one
    question := "In one sentence, why is the sky blue?";
    if(args->Size() > 0) {
      question := args[0];
    };

    # build the request first: it needs no key, so you can look at it
    request := ResponseRequest->New("gpt-6-luna");
    # instructions steer every reply; the message is what the user says
    request->SetInstructions("Answer briefly.");
    request->AddMessage("user", question);
    # an upper bound on the reply, which also bounds what it can cost
    request->SetMaxOutputTokens(200);

    # the key comes from the environment, so it never sits in the source
    key := Runtime->GetEnvironmentVariable("OPENAI_API_KEY");
    if(key = Nil | key->Trim()->IsEmpty()) {
      "OPENAI_API_KEY is not set. This is the request that would be sent:"->PrintLine();
      request->ToJson()->ToString()->PrintLine();
      return;
    };

    # send and wait for the whole reply; Nil means it failed
    response := request->Send(key->Trim());
    if(response = Nil) {
      "request failed: {$(API.OpenAI.EndPoint->GetLastError())}"->ErrorLine();
      return;
    };
    # the reply's text, joined from its parts
    response->GetText()->PrintLine();
  }
}
```

```text
$ obc -src openai.obs -lib openai,net,net_server,json,misc,cipher
$ obr openai.obe
OPENAI_API_KEY is not set. This is the request that would be sent:
{"input":[{"content":"In one sentence, why is the sky blue?","role":"user","type":"message"}],"instructions":"Answer briefly.","max_output_tokens":200,"model":"gpt-6-luna"}
```

That is the output with no key set. With `OPENAI_API_KEY` set, the program prints the model's answer instead.

How it works:

- `ResponseRequest` collects what you want to ask. `ToJson` shows exactly what will go over the wire.
- `Send` returns a `Response`, or `Nil` with the reason in `EndPoint->GetLastError()`.
- Your question can be the first argument: `obr openai.obe "what is a monad?"`.

## Stream the answer as it is written

```ruby
use API.OpenAI.Responses;

class StreamOpenAI {
  function : Main(args : String[]) ~ Nil {
    key := Runtime->GetEnvironmentVariable("OPENAI_API_KEY");
    if(key = Nil | key->Trim()->IsEmpty()) {
      "set OPENAI_API_KEY first"->PrintLine();
      return;
    };

    # the same request as before, sent as a stream
    request := ResponseRequest->New("gpt-6-luna", "Write a haiku about the sea.");
    stream := request->Stream(key);
    if(stream = Nil) {
      "request failed: {$(API.OpenAI.EndPoint->GetLastError())}"->PrintLine();
      return;
    };

    # print each piece of text as it arrives
    while(stream->HasNext()) {
      stream->Next()->Print();
    };
    ""->PrintLine();

    # a stream can fail part way, so check after the loop
    if(stream->IsFailed()) {
      "stream failed: {$(API.OpenAI.EndPoint->GetLastError())}"->PrintLine();
    };
    stream->Close();
  }
}
```

```text
$ obc -src stream.obs -lib openai,net,net_server,json,misc,cipher
```

`Next` returns the next piece of text, so the loop prints the answer as it arrives. No output is shown: it was checked here against a local stand-in, not the live service.

## Let the model call your functions

The [agent library](agent.md) runs the loop: the model asks for a tool, the program runs it, and the result goes back until there is an answer.

```ruby
use API.Agent, API.AI, Data.JSON;

class ToolsOpenAI {
  function : Main(args : String[]) ~ Nil {
    # the tools the model may call
    registry := ToolRegistry->New();
    registry->Add(AgentTools->Calculator());

    # Nil for the key: use OPENAI_API_KEY
    # current models refuse function tools here unless reasoning is off
    backend := OpenAIChatModel->New("gpt-6-luna", Nil)->SetReasoningEffort("none");
    agent := Agent->New(backend, registry);
    # the agent calls the tool, sends the result back and returns the answer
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
error: no API key: pass one, set OPENAI_API_KEY, or create openai_api_key.dat
```

That is what you see without a key. To add a tool of your own, see [Agents](agent.md).

To send your key through a proxy or gateway, set `API.OpenAI.EndPoint->SetBaseUrl("https://...")`. The library refuses to send a key over an unverified TLS connection.

## Main classes

| Class | What you do with it |
|---|---|
| `ResponseRequest` | build a request: `AddMessage`, `SetInstructions`, `SetMaxOutputTokens`, `AddTool`, then `Send` or `Stream` |
| `Response` | `GetText` and `GetFunctionCalls`; `Respond` is the one-line form |
| `ResponseStream` | read a streamed answer: `HasNext`, `Next`, `IsFailed`, `Close` |
| `API.OpenAI.Chat.Completion` | the Chat Completions API: `Complete` |
| `Image`, `Embedding`, `Moderation`, `Audio.Speech`, `Audio.Transcription` | images, embeddings, moderation, text to speech and speech to text |
| `API.OpenAI.EndPoint` | `SetApiKey`, `SetBaseUrl`, `GetLastError` |

## More

- [AI guide: OpenAI](../AI.md#openai)
- Longer programs: [`programs/frameworks/openai`](../../programs/frameworks/openai/) (chat, images, vision, batch, tuning)
- [API reference: `Response`](https://www.objeck.org/api/latest/api.openai.responses-response.html)
- Source: [`openai.obs`](../../core/compiler/lib_src/openai.obs)
