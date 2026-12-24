# Agents

**In plain words:** You give a chat model a list of your functions, and it decides which to call to finish a job. New to Objeck? [Start here](../GETTING_STARTED.md).

Let a model do things, not just talk: give it your Objeck functions as tools and it calls them until it has an answer. You decide which tools it may use, what needs approval and how long it may run, and you can record a run and replay it. It works with Claude, OpenAI, Gemini, Ollama, or a scripted stand-in that needs no key.

| | |
|---|---|
| `use` | `API.Agent` |
| Compile with | `-lib agent,json,net,cipher,misc` |
| Needs | nothing for the example; a key or a local server for real models ([below](#use-a-real-model)) |

## Example

A calculator and a weather function, driven by a scripted model so it runs anywhere. The program is [`agent.obs`](../../programs/examples/libraries/agent.obs):

```ruby
use API.Agent, Data.JSON, Collection;

class WeatherAgent {
  function : Main(args : String[]) ~ Nil {
    # the tools the model may call: a built-in calculator ...
    registry := ToolRegistry->New();
    registry->Add(AgentTools->Calculator());
    # ... and a function of ours, described by a JSON Schema for its arguments
    schema := json {"type": "object", "properties": {"city": {"type": "string"}}, "required": ["city"]};
    registry->Add(AgentTool->New("get_weather", "Get the weather for a city", schema, WeatherAgent->Weather));

    # a stand-in model: first it asks for both tools ...
    calls : Vector<AgentToolCall> := [
      AgentToolCall->New("call_1", "calculator", json {"expression": "17 * 23"}),
      AgentToolCall->New("call_2", "get_weather", json {"city": "Paris"})];
    # ... then, having seen their results, it answers
    script : Vector<AgentReply> := [
      AgentReply->AskAll(calls),
      AgentReply->Say("17 * 23 is 391, and Paris is 18C and sunny.")];

    # the agent is a model plus tools, with limits so a run always ends
    agent := Agent->New(ScriptedBackend->New(script), registry);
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
$ obc -src agent.obs -lib agent,json,net,cipher,misc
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
use API.Agent, Data.JSON, Collection;

# decides whether a tool call may run; here nothing that deletes is allowed
class Careful implements AgentApprover {
  New() {
  }

  method : public : Approve(call : AgentToolCall, tool : AgentTool) ~ Bool {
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
    script : Vector<AgentReply> := [
      AgentReply->Ask("c1", "delete_file", "{\"path\": \"notes.txt\"}"),
      AgentReply->Say("I was not allowed to delete the file.")];

    agent := Agent->New(ScriptedBackend->New(script), registry);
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
$ obc -src approve.obs -lib agent,json,net,cipher,misc
$ obr approve.obe
asked to run delete_file: refused
I was not allowed to delete the file.
```

The approver said no, so the function never ran and the model was told the call was declined.

## Record a run and replay it

A tape keeps every model reply and tool result. A replay needs no model and no key, and stops if the program now asks something different.

```ruby
use API.Agent, Data.JSON, Collection;

class Replay {
  function : Main(args : String[]) ~ Nil {
    registry := ToolRegistry->New();
    registry->Add(AgentTools->Calculator());

    # record: every model reply and tool result goes onto the tape
    script : Vector<AgentReply> := [
      AgentReply->Ask("c1", "calculator", "{\"expression\": \"6 * 7\"}"),
      AgentReply->Say("6 * 7 is 42.")];
    tape := AgentTape->New();
    agent := Agent->New(ScriptedBackend->New(script), registry);
    agent->SetTape(tape);
    agent->Run("What is 6 * 7?")->GetText()->PrintLine();
    tape->Save("math.tape");

    # replay: the model has nothing to say, and is never asked
    loaded := AgentTape->Load("math.tape");
    again := Agent->New(ScriptedBackend->New(Vector->New()<AgentReply>), registry);
    again->SetTape(loaded);
    result := again->Run("What is 6 * 7?");
    "replayed: {$(result->GetText())}"->PrintLine();

    # a different question is not on the tape, so the run stops
    loaded->Rewind();
    again->Reset();
    again->SetTape(loaded);
    changed := again->Run("What is 6 * 8?");
    changed->GetStopReason()->PrintLine();
  }
}
```

```text
$ obc -src replay.obs -lib agent,json,net,cipher,misc
$ obr replay.obe
6 * 7 is 42.
replayed: 6 * 7 is 42.
replay_mismatch
```

The program writes `math.tape` beside where it runs. [More on record and replay](../AI.md#record-and-replay).

## Use a real model

Only the backend passed to `Agent->New` changes:

| Model | Backend | Needs | Example |
|---|---|---|---|
| Claude | `AnthropicBackend->New(model, Nil)` | `ANTHROPIC_API_KEY` | [Anthropic](anthropic.md) |
| OpenAI | `OpenAIBackend->New(model, Nil)` | `OPENAI_API_KEY` | [OpenAI](openai.md#let-the-model-call-your-functions) |
| Gemini | `GeminiBackend->New(model, Nil)` | `GOOGLE_API_KEY` or `GEMINI_API_KEY` | [Gemini](gemini.md#let-the-model-call-your-functions) |
| Ollama | `OllamaBackend->New(model)` | a local server | [Ollama](ollama.md#let-the-model-call-your-functions) |

## Main classes

| Class | What you do with it |
|---|---|
| `Agent` | run a question: `Run`, `SetBudget`, `SetApprover`, `SetTape`, `Reset` |
| `AgentTool`, `ToolRegistry` | describe your functions and choose which are allowed (`Allow`, `Deny`) |
| `AgentTools` | ready-made tools such as `Calculator` |
| `AgentBudget` | cap steps, tool calls and time |
| `AgentResult` | read what happened: `GetText`, `GetSteps`, `GetStopReason`, `GetError` |
| `AgentTape` | `Save`, `Load`, `Rewind`, `GetMismatch` |
| `ScriptedBackend` | test your agent with fixed replies |

## More

- [AI guide: agents](../AI.md#agents-apiagent)
- Tools from an [MCP](mcp.md) server, and agents as [actors](actor.md#run-agents-as-actors)
- Programs that ship with a release: [`agent_33.obs`](../../programs/deploy/agent_33.obs), [`agent_control_34.obs`](../../programs/deploy/agent_control_34.obs)
- [API reference: `Agent`](https://www.objeck.org/api/latest/api.agent-agent.html)
- Source: [`agent.obs`](../../core/compiler/lib_src/agent.obs)
