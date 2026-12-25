# LLM utilities

**In plain words:** An LLM is a large language model, like the one behind a chatbot. These tools help your program get answers it can rely on. New to Objeck? [Start here](../GETTING_STARTED.md).

Get dependable data out of a language model: fill prompt templates, check a reply against a JSON Schema, mend damaged JSON, ask again with the errors until the reply is right, and estimate how many tokens a text takes. It works with any model, and all but the model call runs offline.

| | |
|---|---|
| `use` | `API.LlmUtil` |
| Compile with | `-lib llm_util,json,regex,gen_collect` |
| Needs | nothing; a model only if you call one |

## Example

Extract a person from a sentence. The model here is a stand-in that gets the type wrong the first time. The program is [`llm_util.obs`](../../programs/examples/libraries/llm_util.obs):

```ruby
use API.LlmUtil;
use Data.JSON;
use Collection;

# anything with Complete(turns) and GetError() is a model
class CannedModel implements ChatFn {
  @replies : Vector<String>;
  @next : Int;

  New(replies : Vector<String>) {
    @replies := replies;
  }

  # hand out the replies in order, one per call
  method : public : Complete(turns : Vector<PromptTurn>) ~ String {
    reply := @replies->Get(@next);
    @next += 1;
    return reply;
  }

  method : public : GetError() ~ String {
    return Nil;
  }
}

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
    replies := Vector->New()<String>;
    replies->AddBack("{\"name\": \"Ada\", \"age\": \"36\"}");
    replies->AddBack("{\"name\": \"Ada\", \"age\": 36}");

    # StructuredCall checks the reply and asks again, quoting the errors
    outcome := StructuredCall->New(CannedModel->New(replies), schema)->Ask(template, vars);
    "ok: {$(outcome->IsOk())}, attempts: {$(outcome->GetAttempts())}"->PrintLine();
    outcome->GetValue()->ToString()->PrintLine();

    # an offline, approximate token count, for staying inside a context window
    text := vars->Get("text");
    "about {$(TokenEstimator->New()->Estimate(text))} tokens"->PrintLine();
  }
}
```

```text
$ obc -src llm_util.obs -lib llm_util,json,regex,gen_collect
$ obr llm_util.obe
Extract the person from: Ada Lovelace was 36 when she wrote it.
ok: true, attempts: 2
{"age":36,"name":"Ada"}
about 10 tokens
```

The first reply had `"36"` as a string, so it was rejected and the model was asked again: two attempts, one good value.

How it works:

- `PromptTemplate` fills `{{holes}}` from `PromptVars`.
- `StructuredCall` sends the prompt to any `ChatFn`, validates the reply, and on a mismatch sends the exact errors back and retries.
- A `ChatFn` is any class with `Complete` and `GetError`, so a real client and a test double are interchangeable.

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

Wrap any client in a `ChatFn`. This one uses a local [Ollama](ollama.md) model:

```ruby
use API.LlmUtil, API.Ollama, Data.JSON, Collection;

# a ChatFn backed by a local model
class LocalModel implements ChatFn {
  New() {
  }

  method : public : Complete(turns : Vector<PromptTurn>) ~ String {
    # join the turns into one prompt; a Nil return means the call failed
    prompt := "";
    each(i : turns) {
      prompt += turns->Get(i)->GetText();
      prompt += "\n";
    };
    return Completion->Generate("llama3.2", prompt);
  }

  method : public : GetError() ~ String {
    return EndPoint->GetLastError();
  }
}

class AskLocal {
  function : Main(args : String[]) ~ Nil {
    fields := json {"name": {"type": "string"}, "age": {"type": "integer"}};
    schema := json {"type": "object", "required": ["name", "age"], "properties": fields};

    outcome := StructuredCall->New(LocalModel->New(), schema)->Ask("Ada Lovelace was 36. Reply with JSON.");
    if(outcome->IsOk()) {
      outcome->GetValue()->ToString()->PrintLine();
    }
    else {
      # a failed model call, or a reply that never matched the schema
      "no answer: {$(outcome->GetError())}"->PrintLine();
    };
  }
}
```

```text
$ obc -src model.obs -lib llm_util,json,regex,gen_collect,ollama,net,cipher,misc
$ obr model.obe
no answer: the chat backend failed: no response from http://localhost:11434/api/generate: could not connect to localhost:11434: No connection could be made because the target machine actively refused it.
```

That is without an Ollama server running. With one, the program prints the JSON object.

## Main classes

| Class | What you do with it |
|---|---|
| `PromptTemplate`, `PromptVars` | write a prompt with holes and fill them: `Set`, `Render` |
| `PromptBuilder` | assemble system, user and assistant turns |
| `StructuredCall`, `StructuredOutcome` | ask for JSON and read what came back: `Ask`, `IsOk`, `GetValue`, `GetError`, `GetAttempts` |
| `JsonSchema` | `Validate` a value and get each error's path and message |
| `JsonExtractor`, `JsonRepair` | pull JSON out of chatter and mend it |
| `TokenEstimator`, `ContextWindow` | estimate tokens offline and keep a conversation inside a model's limit |

## More

- [AI guide: LLM utilities](../AI.md#llm-utilities-apillmutil)
- A longer program: [`structured_37.obs`](../../programs/deploy/structured_37.obs), which ships with a release
- [API reference: `StructuredCall`](https://www.objeck.org/api/latest/api.llmutil-structuredcall.html)
- Source: [`llm_util.obs`](../../core/compiler/lib_src/llm_util.obs)
