# Agents

**In plain words:** You give a chat model a list of your functions, and it decides which to call to finish a job. New to Objeck? [Start here](../GETTING_STARTED.md).

Let a model do things, not just talk: give it your Objeck functions as tools and it calls them until it has an answer. You decide which tools it may use, what needs approval and how long it may run, and you can record a run and replay it. It works with Claude, OpenAI, Gemini, Ollama, or a scripted stand-in that needs no key.

| | |
|---|---|
| `use` | `API.Agent`, `API.AI` |
| Compile with | `-lib agent,ai_api,llm_util,regex,json,net,cipher,misc` |
| Needs | nothing for the example; a key or a local server for real models ([below](#use-a-real-model)) |

## Example

A calculator and a weather function, driven by a scripted model so it runs anywhere. The program is [`agent.obs`](../../programs/examples/libraries/agent.obs):

```ruby
use API.Agent, API.AI, Data.JSON, Collection;

class WeatherAgent {
  function : Main(args : String[]) ~ Nil {
    # the tools the model may call: a built-in calculator ...
    registry := ToolRegistry->New();
    registry->Add(AgentTools->Calculator());
    # ... and a function of ours, described by a JSON Schema for its arguments
    schema := json {"type": "object", "properties": {"city": {"type": "string"}}, "required": ["city"]};
    registry->Add(AgentTool->New("get_weather", "Get the weather for a city", schema, WeatherAgent->Weather));

    # a stand-in model: first it asks for both tools ...
    calls : Vector<AiToolCall> := [
      AiToolCall->New("call_1", "calculator", json {"expression": "17 * 23"}),
      AiToolCall->New("call_2", "get_weather", json {"city": "Paris"})];
    # ... then, having seen their results, it answers
    script : Vector<AiReply> := [
      AiReply->AskAll(calls),
      AiReply->Say("17 * 23 is 391, and Paris is 18C and sunny.")];

    # the agent is a model plus tools, with limits so a run always ends
    agent := Agent->New(ScriptedModel->New(script), registry);
    agent->SetBudget(AgentBudget->New()->SetMaxSteps(5)->SetMaxToolCalls(10));
    result := agent->Run("What is 17 * 23, and what is the weather in Paris?");

    # the result records every step: which tools ran, with what, and what came back
    each(step in result->GetSteps()) {
      each(called in step->GetResults()) {
        "{$(called->GetToolName())}({$(called->GetArguments())}) -> {$(called->GetContent())}"->PrintLine();
      };
    };
    "answer: {$(result->GetText())}"->PrintLine();
    # "completed" means the model finished; a budget or an error says otherwise
    "stopped: {$(result->GetStopReason())} after {$(result->GetModelCalls())} model calls"->PrintLine();
  }

  # a tool is a function from the arguments to the text the model reads
  function : Weather(arguments : JsonElement) ~ String {
    city := arguments->Get("city")->GetString();
    return city->Equals("Paris") ? "18C and sunny" : "no data";
  }
}
```

```text
$ obc -src agent.obs -lib agent,ai_api,llm_util,regex,json,net,cipher,misc
$ obr agent.obe
calculator({"expression":"17 * 23"}) -> 391
get_weather({"city":"Paris"}) -> 18C and sunny
answer: 17 * 23 is 391, and Paris is 18C and sunny.
stopped: completed after 2 model calls
```

The model asked for both tools at once, read the results and answered in a second call.

How it works:

- A tool is a name, a description, a JSON Schema and a function. The model picks tools from the descriptions.
- `Agent->Run` loops: ask the model, run the tools it asked for, send the results back, stop when it answers in text.
- The budget stops a run that goes round in circles.

## Ask before a tool runs

```ruby
use API.Agent, API.AI, Data.JSON, Collection;

# decides whether a tool call may run; here nothing that deletes is allowed
class Careful implements AgentApprover {
  New() {
  }

  method : public : Approve(call : AiToolCall, tool : AgentTool) ~ Bool {
    "asked to run {$(tool->GetName())}: refused"->PrintLine();
    return false;
  }
}

class Guarded {
  function : Main(args : String[]) ~ Nil {
    registry := ToolRegistry->New();
    schema := json {"type": "object", "properties": {"path": {"type": "string"}}, "required": ["path"]};
    registry->Add(AgentTool->New("delete_file", "Delete a file", schema, Guarded->Delete));

    # a stand-in model that tries to delete, then reports back
    script : Vector<AiReply> := [
      AiReply->Ask("c1", "delete_file", "{\"path\": \"notes.txt\"}"),
      AiReply->Say("I was not allowed to delete the file.")];

    agent := Agent->New(ScriptedModel->New(script), registry);
    # ask before every tool call
    agent->SetApprover(Careful->New())->SetApproveAll(true);
    # and never let a run go on for long
    agent->SetBudget(AgentBudget->New()->SetMaxSteps(3)->SetMaxWallMs(30000));

    result := agent->Run("Delete notes.txt");
    result->GetText()->PrintLine();
  }

  function : Delete(arguments : JsonElement) ~ String {
    "this line is never printed"->PrintLine();
    return "deleted";
  }
}
```

```text
$ obc -src approve.obs -lib agent,ai_api,llm_util,regex,json,net,cipher,misc
$ obr approve.obe
asked to run delete_file: refused
I was not allowed to delete the file.
```

The approver said no, so the function never ran and the model was told the call was declined.

## Record a run and replay it

A log (`AiLog`) keeps every model reply and tool result. A replay needs no model and no key, and stops if the program now asks something different.

```ruby
use API.Agent, API.AI, Data.JSON, Collection;

class Replay {
  function : Main(args : String[]) ~ Nil {
    registry := ToolRegistry->New();
    registry->Add(AgentTools->Calculator());

    # record: every model reply and tool result goes onto the log
    script : Vector<AiReply> := [
      AiReply->Ask("c1", "calculator", "{\"expression\": \"6 * 7\"}"),
      AiReply->Say("6 * 7 is 42.")];
    log := AiLog->New();
    agent := Agent->New(ScriptedModel->New(script), registry);
    agent->SetLog(log);
    agent->Run("What is 6 * 7?")->GetText()->PrintLine();
    log->Save("math.log");

    # replay: the model has nothing to say, and is never asked
    loaded := AiLog->Load("math.log");
    again := Agent->New(ScriptedModel->New(Vector->New()<AiReply>), registry);
    again->SetLog(loaded);
    result := again->Run("What is 6 * 7?");
    "replayed: {$(result->GetText())}"->PrintLine();

    # a different question is not on the log, so the run stops
    loaded->Rewind();
    again->Reset();
    again->SetLog(loaded);
    changed := again->Run("What is 6 * 8?");
    changed->GetStopReason()->PrintLine();
  }
}
```

```text
$ obc -src replay.obs -lib agent,ai_api,llm_util,regex,json,net,cipher,misc
$ obr replay.obe
6 * 7 is 42.
replayed: 6 * 7 is 42.
replay_mismatch
```

The program writes `math.log` beside where it runs. A model with no agent is recorded the same way, with `model->SetLog(log)`. [More on record and replay](../AI.md#record-and-replay).

## Use a real model

Only the model passed to `Agent->New` changes:

| Model | Class | Needs | Example |
|---|---|---|---|
| Claude | `AnthropicModel->New(model, Nil)` | `ANTHROPIC_API_KEY` | [Claude](ai_api.md#claude) |
| OpenAI | `OpenAIChatModel->New(model, Nil)` | `OPENAI_API_KEY` | [OpenAI](ai_api.md#openai) |
| Gemini | `GeminiModel->New(model, Nil)` | `GOOGLE_API_KEY` or `GEMINI_API_KEY` | [Gemini](ai_api.md#gemini) |
| Ollama | `OllamaModel->New(model)` | a local server | [Ollama](ollama.md#let-the-model-call-your-functions) |

## Ask a model without an agent

The models are in `API.AI` (library `ai_api`) and can be asked directly. `Generate` always returns a reply: `IsOk()` says whether the call worked, and a failed one carries the reason (`GetError()`), its kind (`GetKindName()`: `CONFIG`, `TRANSPORT`, `TIMEOUT`, `HTTP`, `PROTOCOL`, `REFUSED` or `UNSUPPORTED`), the HTTP status and the number of requests sent. An `AiEndpoint` says where a model's requests go.

```ruby
use API.AI, Collection;

class Direct {
  function : Main(args : String[]) ~ Nil {
    # a stand-in model with one reply; a real one is AnthropicModel->New(model, Nil) and so on
    script : Vector<AiReply> := [AiReply->Say("Paris.")];
    model : AiModel := ScriptedModel->New(script);

    # a reply always comes back: ask it whether the call worked
    reply := model->Generate("What is the capital of France?");
    if(reply->IsOk()) {
      reply->GetText()->PrintLine();
    };

    # the script has run out, so this call fails; the reason is on the reply
    reply := model->Generate("And of Italy?");
    if(<>reply->IsOk()) {
      "{$(reply->GetKindName())}: {$(reply->GetError())}"->PrintLine();
    };

    # another address for a provider's model: a server of your own that speaks its API
    local := OpenAIChatModel->New("my-model", Nil);
    local->SetEndpoint(AiEndpoint->New("http://localhost:8080/v1")->SetTimeoutMs(30000)->SetRetries(1));
    local->GetSettings()->PrintLine();
  }
}
```

```text
$ obc -src direct.obs -lib ai_api,llm_util,regex,json,net,cipher,misc
$ obr direct.obe
Paris.
CONFIG: the script has no reply number 2
{"address":"http://localhost:8080/v1","model":"my-model","provider":"openai","reasoning_effort":null}
```

- An endpoint holds the address (`http` or `https`), a key (`SetKey`), a certificate to pin (`SetCertificate`), extra headers (`AddHeader`), a per-read timeout (`SetTimeoutMs`; with none, a call that is not streamed waits 10 minutes for its answer and a streamed one 30 seconds for each read) and how often a 429 or a 503 is asked again (`SetRetries`, 3 unless set, waiting what the server's `Retry-After` says up to a minute; a 500 is the answer at once). Each model has its own, so two servers of one provider can be asked side by side.
- `SetEndpoint` returns the model as an `AiModel`: call a model's own setters (`SetMaxTokens`, `SetTemperature`) before it in a chain.
- A key from the environment or a key file (`OPENAI_API_KEY`, `openai_api_key.dat` and the like) is used only when the address is the provider's own: `https://api.anthropic.com`, `https://api.openai.com`, `https://generativelanguage.googleapis.com` or `https://ollama.com`, that host exactly, on the default port. For any other address, a gateway or a compatible server, pass the key to the model or call `AiEndpoint->SetKey`; with none, and no credential header of yours, the reply is a `CONFIG` failure and nothing is sent (`OllamaModel` needs no key and sends the request without one). At the provider's own address a header of yours that carries its authentication (`Authorization`, `x-api-key`, `x-goog-api-key`, `api-key`) is used and no key is looked up; any other header, `Idempotency-Key` for one, changes nothing there.
- Over `http` no key is looked up in the environment, and a key you give is sent only to this machine unless `OBJECK_TLS_INSECURE_ALLOW_API_KEYS=1`. A credential given with `AddHeader` (`Authorization`, `X-Api-Key` and the like) is held to the same rule and is masked like a key; a key of 8 characters or more that the server quotes back is taken out of the reply (a shorter one, a stand-in such as `ollama`, is left in an answer's words). Over `https`, at an address that is not the provider's own, such a header stands for the key when there is none, which is what a gateway with its own credential needs (a server there that wants no credential is named so with `SetKeyless(true)`), and it does not follow a redirect to another host or port. No model call is sent on to another scheme, host or port at all: such a redirect is an error with its status, and the endpoint should be given the new address. A secret in the address itself (`?token=...`, `user:password@`) is written `[redacted]` in settings, tapes and errors, as is one in an address that a provider's error quotes, and over `http` such an address is used only on this machine.
- An answer the provider withheld (a refusal, a content filter) is a `REFUSED` failure whose text can still be read; a time limit of the transport is `TIMEOUT`.
- A model of your own derives from `AiModel` and writes `GetName()`, `GetSettings()` (may return `Nil`) and a non-public `Exchange(request : AiRequest) ~ AiReply`; `AiReply->Failed(kind, message)` reports a failure.

## Main classes

| Class | What you do with it |
|---|---|
| `Agent` | run a question: `Run`, `SetBudget`, `SetApprover`, `SetLog`, `Reset` |
| `AgentTool`, `ToolRegistry` | describe your functions and choose which are allowed (`Allow`, `Deny`) |
| `AgentTools` | ready-made tools such as `Calculator` |
| `AgentBudget` | cap steps, tool calls and time |
| `AgentResult` | read what happened: `GetText`, `GetSteps`, `GetStopReason`, `GetError` |
| `AiModel`, `AiRequest`, `AiReply`, `AiEndpoint` (`API.AI`) | ask a model directly: `Generate`, `IsOk`, `GetError`, `GetKind`, `SetEndpoint` |
| `AiLog` (`API.AI`) | record and replay: `Save`, `Load`, `Rewind`, `GetMismatch`, `SetUnordered`, `SetAutoSave` |
| `ScriptedModel` | test your agent with fixed replies |

## More

- [AI guide: agents](../AI.md#agents-apiagent)
- Tools from an [MCP](mcp.md) server, and agents as [actors](actor.md#run-agents-as-actors)
- Programs that ship with a release: [`agent_33.obs`](../../programs/deploy/agent_33.obs), [`agent_control_34.obs`](../../programs/deploy/agent_control_34.obs)
- [API reference: `Agent`](https://www.objeck.org/api/latest/api.agent-agent.html)
- Source: [`agent.obs`](../../core/compiler/lib_src/agent.obs)
