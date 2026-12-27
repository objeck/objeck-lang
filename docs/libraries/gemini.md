# Gemini

**In plain words:** Send a question to Google's model over the internet and get its answer back. You need an API key, a password that identifies your account. New to Objeck? [Start here](../GETTING_STARTED.md).

Call Google's Gemini models from an Objeck program: ask a question, stream the answer, let the model call your functions, and work with images, files, search grounding, caching and embeddings. The key is read from your environment, and the request can be inspected before anything is sent.

| | |
|---|---|
| `use` | `API.Google.Gemini` |
| Compile with | `-lib gemini,net,net_server,json,misc,cipher` |
| Needs | an API key in `GEMINI_API_KEY` to send anything ([get one](https://aistudio.google.com/apikey)); the library also reads `GOOGLE_API_KEY` |

## Example

Ask one question. Without a key the program prints the request instead of sending it. The program is [`gemini.obs`](../../programs/examples/libraries/gemini.obs):

```ruby
use API.Google.Gemini;

class AskGemini {
  function : Main(args : String[]) ~ Nil {
    # ask the command line's question, or a default one
    question := "In one sentence, why is the sky blue?";
    if(args->Size() > 0) {
      question := args[0];
    };

    # build the request first: it needs no key, so you can look at it
    request := ContentRequest->New(Model->GEMINI_3_8_FLASH());
    # a turn is Content made of Parts; images and files are Parts too
    request->SetSystemInstruction(Content->New("user")->AddPart(TextPart->New("Answer briefly.")));
    request->AddContent(Content->New("user")->AddPart(TextPart->New(question)));

    # the key comes from the environment, so it never sits in the source
    key := Runtime->GetEnvironmentVariable("GEMINI_API_KEY");
    if(key = Nil | key->Trim()->IsEmpty()) {
      "GEMINI_API_KEY is not set. This is the request that would be sent:"->PrintLine();
      request->ToJson()->ToString()->PrintLine();
      return;
    };

    # Gemini answers with candidates; none means the request failed
    candidates := Model->GenerateContent(request, key->Trim());
    if(candidates = Nil | candidates->IsEmpty()) {
      "request failed: {$(EndPoint->GetLastError())}"->ErrorLine();
      return;
    };
    # the first candidate is the usual one to show
    candidates->First()->GetAllText()->PrintLine();
  }
}
```

```text
$ obc -src gemini.obs -lib gemini,net,net_server,json,misc,cipher
$ obr gemini.obe
GEMINI_API_KEY is not set. This is the request that would be sent:
{"contents":[{"parts":[{"text":"In one sentence, why is the sky blue?"}],"role":"user"}],"systemInstruction":{"parts":[{"text":"Answer briefly."}]}}
```

That is the output with no key set. With `GEMINI_API_KEY` set, the program prints the model's answer instead.

How it works:

- `ContentRequest` holds the conversation: each turn is a `Content` made of parts (text, images, files).
- `Model->GenerateContent` returns the candidate answers, or `Nil` with the reason in `EndPoint->GetLastError()`.
- Your question can be the first argument: `obr gemini.obe "what is a monad?"`.

## Stream the answer as it is written

```ruby
use API.Google.Gemini;

class StreamGemini {
  function : Main(args : String[]) ~ Nil {
    key := Runtime->GetEnvironmentVariable("GEMINI_API_KEY");
    if(key = Nil | key->Trim()->IsEmpty()) {
      "set GEMINI_API_KEY first"->PrintLine();
      return;
    };

    request := ContentRequest->New(Model->GEMINI_3_8_FLASH());
    request->AddContent(Content->New("user")->AddPart(TextPart->New("Write a haiku about the sea.")));

    stream := Model->StreamContent(request, key);
    if(stream = Nil) {
      "request failed: {$(EndPoint->GetLastError())}"->PrintLine();
      return;
    };

    # print each piece of text as it arrives
    while(stream->HasNext()) {
      stream->Next()->Print();
    };
    ""->PrintLine();

    # no candidate means the stream did not end properly
    if(stream->GetCandidate() = Nil) {
      "stream failed: {$(EndPoint->GetLastError())}"->PrintLine();
    };
    stream->Close();
  }
}
```

```text
$ obc -src stream.obs -lib gemini,net,net_server,json,misc,cipher
```

`Next` returns the next piece of text. No output is shown: it was checked here against a local stand-in, not the live service. A function call in a stream is not answered for you; read it from `GetCandidate`.

## Let the model call your functions

The [agent library](agent.md) runs the loop: the model asks for a tool, the program runs it, and the result goes back until there is an answer.

```ruby
use API.Agent, API.AI, Data.JSON;

class ToolsGemini {
  function : Main(args : String[]) ~ Nil {
    # the tools the model may call
    registry := ToolRegistry->New();
    registry->Add(AgentTools->Calculator());

    # Nil for the key: use the key from the environment
    agent := Agent->New(GeminiModel->New("gemini-3.8-flash", Nil), registry);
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
error: no API key: pass one, set GOOGLE_API_KEY, or create gemini_api_key.dat
```

That is what you see without a key. To add a tool of your own, see [Agents](agent.md).

## Main classes

| Class | What you do with it |
|---|---|
| `ContentRequest` | build a request: `AddContent`, `SetSystemInstruction` |
| `Content`, `TextPart`, `BinaryPart` | make a turn: text, images and other data |
| `Model` | `GenerateContent`, `StreamContent`, `EmbedContent`, `CountTokens` |
| `Candidate` | read an answer: `GetAllText` |
| `ContentStream` | read a streamed answer: `HasNext`, `Next`, `GetCandidate`, `Close` |
| `FileManager`, `CachedContent`, `FileSearchStore` | upload files, cache context, search your files |
| `EndPoint` | `SetApiKey`, `SetBaseUrl`, `GetLastError` |

## More

- [AI guide: Gemini](../AI.md#gemini)
- Longer programs: [`programs/frameworks/gemini`](../../programs/frameworks/gemini/), and [`llm_29.obs`](../../programs/deploy/llm_29.obs), which ships with a release
- [API reference: `Model`](https://www.objeck.org/api/latest/api.google.gemini-model.html)
- Source: [`gemini.obs`](../../core/compiler/lib_src/gemini.obs)
