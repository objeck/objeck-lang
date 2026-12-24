# Anthropic (Claude)

**In plain words:** Send a question to Claude over the internet and get its answer back. You need an API key, a password that identifies your paid account. New to Objeck? [Start here](../GETTING_STARTED.md).

Talk to Claude from an Objeck program: hold a conversation with a system prompt, stream the answer, get the answer back as JSON in a shape you choose, and give the model tools. The key is read from your environment, and the request can be inspected before anything is sent.

The client is tested against recorded responses and a local mock server, not the live API.

| | |
|---|---|
| `use` | `API.Anthropic` |
| Compile with | `-lib anthropic,net,json,cipher,misc` |
| Needs | an API key in `ANTHROPIC_API_KEY` to send anything |

## Example

Ask one question. Without a key the program prints the request instead of sending it. The program is [`anthropic.obs`](../../programs/examples/libraries/anthropic.obs):

```ruby
use API.Anthropic;

class AskClaude {
  function : Main(args : String[]) ~ Nil {
    # ask the command line's question, or a default one
    question := "In one sentence, why is the sky blue?";
    if(args->Size() > 0) {
      question := args[0];
    };

    # a Chat keeps the history; Nil for the key means "use ANTHROPIC_API_KEY"
    chat := Chat->New("claude-sonnet-5-6", Nil);
    # the system prompt steers every reply; the token limit bounds its length
    chat->SetSystem("Answer briefly.")->SetMaxTokens(200);
    chat->AddMessage("user", question);

    # without a key, show what would be sent instead of failing
    key := Runtime->GetEnvironmentVariable("ANTHROPIC_API_KEY");
    if(key = Nil | key->Trim()->IsEmpty()) {
      "ANTHROPIC_API_KEY is not set. This is the request that would be sent:"->PrintLine();
      chat->BuildRequest(Nil, false)->ToString()->PrintLine();
      return;
    };

    # the question is already in the history, so send with no new message
    reply := chat->SendReply(Nil, Nil);
    if(reply = Nil) {
      "request failed: {$(EndPoint->GetLastError())}"->ErrorLine();
      return;
    };
    # the reply's text; it is also kept in the history for the next turn
    reply->GetText()->PrintLine();
  }
}
```

```text
$ obc -src anthropic.obs -lib anthropic,net,json,cipher,misc
$ obr anthropic.obe
ANTHROPIC_API_KEY is not set. This is the request that would be sent:
{"max_tokens":200,"messages":[{"content":"In one sentence, why is the sky blue?","role":"user"}],"model":"claude-sonnet-5-6","system":"Answer briefly."}
```

That is the output with no key set. With `ANTHROPIC_API_KEY` set, the program prints Claude's answer instead.

How it works:

- `Chat` keeps the history, so the next question can refer to the last one.
- `BuildRequest` shows what will go over the wire; `SendReply` sends it.
- A failed call returns `Nil`, and `EndPoint->GetLastError()` says why.

## Stream the answer as it is written

```ruby
use API.Anthropic;

class StreamClaude {
  function : Main(args : String[]) ~ Nil {
    chat := Chat->New("claude-sonnet-5-6", Nil);

    # ask and receive the answer in pieces; Nil: no tools
    stream := chat->Stream("Write a haiku about the sea.", Nil);
    if(stream = Nil) {
      "request failed: {$(EndPoint->GetLastError())}"->PrintLine();
      return;
    };

    while(stream->HasNext()) {
      stream->Next()->Print();
    };
    ""->PrintLine();

    # the finished reply carries token counts; Nil means the stream broke
    reply := stream->GetReply();
    if(reply = Nil) {
      "stream failed: {$(EndPoint->GetLastError())}"->PrintLine();
    }
    else {
      "{$(reply->GetInputTokens())} tokens in, {$(reply->GetOutputTokens())} out"->PrintLine();
    };
    stream->Close();
  }
}
```

```text
$ obc -src stream.obs -lib anthropic,net,json,cipher,misc
$ obr stream.obe
request failed: no API key: call SetApiKey, set ANTHROPIC_API_KEY, or create anthropic_api_key.dat
```

That is what you see without a key. With one, the answer prints piece by piece, followed by the token counts.

## Get JSON in the shape you want

```ruby
use API.Anthropic, Data.JSON;

class JsonClaude {
  function : Main(args : String[]) ~ Nil {
    chat := Chat->New("claude-sonnet-5-6", Nil);

    # describe the shape of the answer with a JSON Schema
    fields := json {"name": {"type": "string"}, "age": {"type": "integer"}};
    schema := json {"type": "object", "required": ["name", "age"], "properties": fields};

    # the reply is parsed JSON in that shape, not prose
    person := chat->SendJson("Ada Lovelace was 36.", "person", schema);
    if(person = Nil) {
      "request failed: {$(EndPoint->GetLastError())}"->PrintLine();
      return;
    };
    name := person->Get("name")->GetString();
    age := person->Get("age")->GetInt();
    "{$name} is {$age}"->PrintLine();
  }
}
```

```text
$ obc -src json.obs -lib anthropic,net,json,cipher,misc
$ obr json.obe
request failed: no API key: call SetApiKey, set ANTHROPIC_API_KEY, or create anthropic_api_key.dat
```

`SendJson` makes the model fill in your schema, so there is no prose to strip. Without a key you get the message above. To give the model tools that run your functions, use the [agent library](agent.md) with `AnthropicBackend`.

## Main classes

| Class | What you do with it |
|---|---|
| `Chat` | hold a conversation: `SetSystem`, `SetMaxTokens`, `AddMessage`, `SendReply`, `Stream`, `SendJson`, `AddToolResult` |
| `Reply` | read an answer: `GetText`, `GetToolUses`, `GetThinking`, token counts |
| `ReplyStream` | read a streamed answer: `HasNext`, `Next`, `GetReply`, `Close` |
| `Tool`, `ToolUse` | describe a tool and read the model's call to it |
| `EndPoint` | `SetApiKey`, `SetBaseUrl`, `SetCertificate`, `GetLastError` |

## More

- [AI guide: Anthropic](../AI.md#anthropic-claude)
- [Agents](agent.md) with `AnthropicBackend`
- [API reference: `Chat`](https://www.objeck.org/api/latest/api.anthropic-chat.html)
- Source: [`anthropic.obs`](../../core/compiler/lib_src/anthropic.obs)
