# LLM utilities

**In plain words:** An LLM is a large language model, like the one behind a chatbot. These tools help your program get answers it can rely on. New to Objeck? [Start here](../GETTING_STARTED.md).

Get dependable data out of a language model: fill prompt templates, check a reply against a JSON Schema, mend damaged JSON, ask again with the errors until the reply is right, and estimate how many tokens a text takes. It works with any model, and all but the model call runs offline.

| | |
|---|---|
| `use` | `API.LlmUtil`; `API.AI` for `StructuredCall` and the models |
| Compile with | `-lib "@ai_api"`; `-lib llm_util,json,regex,gen_collect` when no model is called |
| Needs | nothing; a model only if you call one |

## Example

Extract a person from a sentence. The model here is a stand-in that gets the type wrong the first time. The program is [`llm_util.obs`](../../programs/examples/libraries/llm_util.obs):

```ruby
use API.LlmUtil;
use API.AI;
use Data.JSON;
use Collection;

class Extract {
  function : Main(args : String[]) ~ Nil {
    # the shape the answer must have, as a JSON Schema
    fields := json {"name": {"type": "string"}, "age": {"type": "integer"}};
    schema := json {"type": "object", "required": ["name", "age"], "properties": fields};

    # a prompt with a hole, filled from variables
    template := PromptTemplate->New("Extract the person from: {{text}}");
    vars := PromptVars->New()->Set("text", "Ada Lovelace was 36 when she wrote it.");
    template->Render(vars)->PrintLine();

    # the first canned reply has a string where a number belongs
    replies := Vector->New()<AiReply>;
    replies->AddBack(AiReply->Say("{\"name\": \"Ada\", \"age\": \"36\"}"));
    replies->AddBack(AiReply->Say("{\"name\": \"Ada\", \"age\": 36}"));

    # StructuredCall checks the reply and asks again, quoting the errors
    outcome := StructuredCall->New(ScriptedModel->New(replies), schema)->Ask(template, vars);
    "ok: {$(outcome->IsOk())}, attempts: {$(outcome->GetAttempts())}"->PrintLine();
    outcome->GetValue()->ToString()->PrintLine();

    # an offline, approximate token count, for staying inside a context window
    text := vars->Get("text");
    "about {$(TokenEstimator->New()->Estimate(text))} tokens"->PrintLine();
  }
}
```

```text
$ obc -src llm_util.obs -lib "@ai_api"
$ obr llm_util.obe
Extract the person from: Ada Lovelace was 36 when she wrote it.
ok: true, attempts: 2
{"age":36,"name":"Ada"}
about 10 tokens
```

The first reply had `"36"` as a string, so it was rejected and the model was asked again: two attempts, one good value.

How it works:

- `PromptTemplate` fills `{{holes}}` from `PromptVars`.
- `StructuredCall` (in `API.AI`) asks any `AiModel`, validates the reply, and on a mismatch sends the exact errors back and retries.
- `ScriptedModel` is an `AiModel` with fixed replies, so a real model and a test double are interchangeable.

## Check and repair a reply you already have

```ruby
use API.LlmUtil, Data.JSON;

class CheckReply {
  function : Main(args : String[]) ~ Nil {
    # a typical model reply: chatter, a code fence, single quotes, a stray comma
    reply := "Sure! Here it is:\n```json\n{'name': 'Grace', 'age': 'eighty',}\n```";

    # pull the JSON out of the text, mending it if it is damaged
    value := JsonExtractor->New()->SetRepair(true)->Parse(reply);
    if(value = Nil) {
      "no JSON in the reply"->PrintLine();
      return;
    };
    value->ToString()->PrintLine();

    # check it against a schema and say exactly what is wrong
    fields := json {"name": {"type": "string"}, "age": {"type": "integer"}};
    schema := JsonSchema->New(json {"type": "object", "required": ["name", "age"], "properties": fields});
    errors := schema->Validate(value);
    each(i : errors) {
      error := errors->Get(i);
      "{$(error->GetPath())}: {$(error->GetMessage())}"->PrintLine();
    };
  }
}
```

```text
$ obc -src check.obs -lib llm_util,json,regex,gen_collect
$ obr check.obe
{"age":"eighty","name":"Grace"}
/age: expected integer, got string
```

The parser dug the object out of the chatter and fixed the quotes and the comma; the schema check then reports the value that is still wrong, by its path.

## Ask a real model

Pass any model of [`API.AI`](ai_api.md). This one is a local [Ollama](ollama.md) model:

```ruby
use API.LlmUtil, API.AI, Data.JSON;

class AskLocal {
  function : Main(args : String[]) ~ Nil {
    fields := json {"name": {"type": "string"}, "age": {"type": "integer"}};
    schema := json {"type": "object", "required": ["name", "age"], "properties": fields};

    # a local Ollama model
    call := StructuredCall->New(OllamaModel->New("llama3.2"), schema);
    outcome := call->Ask("Ada Lovelace was 36. Reply with JSON.");
    if(outcome->IsOk()) {
      outcome->GetValue()->ToString()->PrintLine();
    }
    else {
      # a failed model call, or a reply that never matched the schema
      "no answer ({$(outcome->GetKindName())}): {$(outcome->GetError())}"->PrintLine();
    };
  }
}
```

```text
$ obc -src model.obs -lib "@ai_api"
$ obr model.obe
no answer (TRANSPORT): the model call failed: no response from the Ollama server at http://localhost:11434
```

That is without an Ollama server running. With one, the program prints the JSON object.

`StructuredCall` puts the schema in the system prompt and checks the reply in your program, so it works the same with every model. A reply cut off at the model's output limit (stop reason `length`) is never taken, even when what is left fits the schema (`12` of `12345`) or repair could close it: it is retried, and the last one ends as a failure that says so. `SetNativeSchema(true)` also sends the schema with the request, for a model that takes one: `AnthropicModel`, the Gemini models, `OllamaModel` and `ScriptedModel` do, and `OpenAIChatModel` refuses the call as `UNSUPPORTED`.

For a single request of your own, `reply->GetJson()` reads the reply as JSON and holds it to the schema set with `AiOptions->SetSchema` (see [AI models](ai_api.md#json-that-fits-a-schema)).

## Main classes

| Class | What you do with it |
|---|---|
| `PromptTemplate`, `PromptVars` | write a prompt with holes and fill them: `Set`, `Render` |
| `PromptBuilder` | assemble system, user and assistant turns |
| `StructuredCall`, `StructuredOutcome` (`API.AI`) | ask for JSON and read what came back: `Ask`, `IsOk`, `GetValue`, `GetError`, `GetKind`, `GetAttempts` |
| `JsonSchema` | `Validate` a value and get each error's path and message |
| `JsonExtractor`, `JsonRepair` | pull JSON out of chatter and mend it |
| `TokenEstimator`, `ContextWindow` | estimate tokens offline and keep a conversation inside a model's limit |

## More

- [AI guide: LLM utilities](../AI.md#llm-utilities-apillmutil)
- A longer program: [`structured_37.obs`](../../programs/deploy/structured_37.obs), which ships with a release
- [API reference: `StructuredCall`](https://www.objeck.org/api/latest/api.ai-structuredcall.html)
- Source: [`llm_util.obs`](../../core/compiler/lib_src/llm_util.obs), and `StructuredCall` in [`ai_api.obs`](../../core/compiler/lib_src/ai_api.obs)
