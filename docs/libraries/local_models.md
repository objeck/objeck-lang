# Local models and model management

**In plain words:** run trained models on your own computer, chat with them or have them continue a text, turn text into the tokens and chat prompts they expect, and write down exactly which model files your project uses, so that every machine gets the same ones. New to Objeck? [Start here](../GETTING_STARTED.md).

Four things live here. `TextGenerator` runs a text model from its folder. The task classes turn a BERT-family ONNX model into text embeddings or a text classifier. A model folder's own tokenizer and chat template are run as the model was trained with them. Model management pins a project's models in a lock file and lists, verifies and removes what the model cache holds.

| | |
|---|---|
| `use` | `API.LocalModels` |
| Compile with | `-lib @local_models` |
| Needs | network access to fetch a model the first time; ONNX Runtime to run one (not for tokenizers or chat templates) |

`@local_models` names `local_models` and everything it links: `gen_collect`, `models`, `onnx`, `opencv`, `cipher`, `json`, `net`, `nlp` and `ai_hub`.

## Example

Lock a model the first time, fetch it afterwards, and check the cache. The program is [`model_store.obs`](../../programs/examples/libraries/model_store.obs); its core is:

```ruby
use API.LocalModels;

class Models {
  function : Main(args : String[]) ~ Nil {
    store := ModelStore->New("models.lock.json");
    repo := "Xenova/distilbert-base-uncased-finetuned-sst-2-english";

    folder : String;
    if(store->GetCommit("sentiment") = Nil) {
      # the first time: resolve, download, and write the lock file
      folder := store->Add("sentiment", repo, ["config.json", "tokenizer.json", "onnx/model.onnx"]);
    }
    else {
      # afterwards: exactly the locked files, or an error
      folder := store->Fetch("sentiment");
    };

    if(folder = Nil) {
      store->GetError()->PrintLine();
      return;
    };
    folder->PrintLine();

    cache := ModelCache->New();
    models := cache->List();
    each(model in models) {
      model->ToString()->PrintLine();
    };
  }
}
```

```text
$ obc -src model_store.obs -lib @local_models
$ obr model_store.obe
```

No output is shown: the program downloads from huggingface.co, and it was checked here against a local stand-in only.

## The lock file

Commit it to the project. No model bytes go in the repository.

```json
{
  "version": 1,
  "models": {
    "chat": {
      "repo": "microsoft/Phi-3-mini-4k-instruct-onnx",
      "revision": "main",
      "commit": "<40 hex digits>",
      "license": "mit",
      "variants": {
        "dml": {
          "root": "directml/directml-int4-awq-block-128",
          "files": [ { "path": "model.onnx", "size": 0, "sha256": "<64 hex digits>" } ]
        }
      }
    },
    "faces": { "folder": "models/buffalo_l", "description": "faces.model.json" }
  }
}
```

Writers of one lock file take turns through a folder beside it, `models.lock.json.writers`, so two jobs with different caches cannot lose each other's entries. It has its own `.gitignore`.

A model is a Hub repository at a commit, with a variant for each execution provider the project runs on, or a local folder. `root` is the folder of the repository a variant's files are in, and each `path` is relative to it. `folder` and `description` are relative to the lock file's own folder. A `description` may be given for a Hub model too; `GetDescription` returns its path after `Fetch`. You write `folder` and `description` by hand.

| Call | What it does |
|---|---|
| `Add(name, repo, files)` | locks a model at `main` as the `cpu` variant, from files at the repository's root |
| `Add(name, repo, revision, provider, root, files)` | the same, with every choice; a second provider's variant is taken at the locked commit |
| `Fetch(name)`, `Fetch(name, provider)` | returns the folder of the locked files; the provider's variant, else `cpu` |
| `Update(name)` | moves a model to the commit its revision is at now, all variants or none |
| `GetNames`, `GetCommit`, `GetLicense` | what the lock file says |

- **Name every file.** `Add` downloads the files you list, the graph and its external weights (`model.onnx.data`) included, and computes each one's SHA-256 itself.
- **A file that differs is refused.** `Fetch` checks each locked file's size and SHA-256, wherever it came from, a mirror included. A locked file without a hash, or without a size, is refused. A download that differs from the lock file is not kept, and replaces nothing.
- **Only locked files.** `Fetch`, `Add` and `Update` fail when the folder they would hand out holds something the task classes open that the lock file does not hold as it is: any graph (`.onnx`, `.ort`, `.onnx.data`), the files of any other name that an ONNX graph in the folder keeps its weights in (`weights.bin`, say: the graph's external-data entries say where, and each such file must be there and locked; a file the graph merely mentions in a comment is not one), and `config.json`, `tokenizer.json`, `vocab.txt` or `tokenizer_config.json`. So name those in the lock along with the graph. A file is taken to be named when the last part of its path is written anywhere in a graph, whatever the case of its letters, so a file a graph only mentions is held to the lock too. Other files are not looked at, and a local folder is not checked. Weights that a graph keeps outside the variant's folder are not looked for.
- **Variants that share a folder.** `Add` refuses a second variant whose `model.onnx` or `tokenizer.json` would be read in place of the first's. Give each variant its own `root`, or lock the second under a name of its own.
- **Only `Update` moves a commit.** `Fetch` never asks what `main` is at.
- **A damaged lock file is refused and never written over.** A missing one is an empty store: `Add` creates it.
- **Licences are recorded and shown, not enforced.** Nothing is accepted on your behalf: a gated repository still needs your own acceptance and `HF_TOKEN`.

`Fetch` hashes every locked file each time, which takes a few seconds for a model of several gigabytes. Keep the folder it returns; do not call it for each request.

To choose the variant for the machine:

```ruby
folder := store->Fetch("chat", API.Onnx.OnnxRuntime->GetDefaultProvider());
```

## Work without a network

A cache that already holds the locked files is used without a request. For a machine with no network, run `Fetch` on a connected one, copy the cache folder and the lock file, and set `OBJECK_HUB_OFFLINE=1`. `Add` and `Update` need the Hub.

The cache folder, the token, a mirror and offline mode are [`HubClient`](ai_hub.md)'s, from the same environment variables. To set them in the program, pass your own client: `ModelStore->New("models.lock.json", hub)`.

## The model cache

```ruby
cache := ModelCache->New();
models := cache->List();
each(model in models) {
  model->ToString()->PrintLine();     # repository, commit, bytes, licence
  if(<>cache->Verify(model->GetRepo(), model->GetCommit())) {
    cache->GetError()->PrintLine();   # what is missing, changed or added
  };
};
cache->Remove("test-org/model", "0123456789012345678901234567890123456789");
```

Each snapshot the cache downloads gets a manifest: every file's size and SHA-256.

- `Verify` hashes the snapshot again and compares it with the manifest.
- A snapshot cached by an earlier release has no manifest. It is listed as `(unverified)`, and is not removed, until it is fetched again or matched against a lock file.
- `Remove` deletes a snapshot's files, its manifest and any ref that names it. It removes nothing while Windows has a file of the snapshot open, or when the snapshot holds a file or a folder link that the manifest does not list (the reason names them; an interrupted download can leave a `.download` file), when the repository's folders are reached through a link, or when the snapshot is also in Python's `huggingface_hub` cache.
- The cache folder is trusted: these checks find damaged and partial files, not a program that rewrites both a file and its manifest.

## Embeddings and classification

```ruby
use API.LocalModels;

# the folder a Fetch returned, holding model.onnx, a tokenizer and config.json
classifier := TextClassifier->New(folder);
if(classifier->IsOpen()) {
  each(p in classifier->Classify(["a fine film"])) {
    p->GetLabel()->PrintLine();
    p->GetScore()->PrintLine();
  };
  classifier->Close();
};
```

`BertEmbedder` gives one vector per text. The [AI guide](../AI.md#bert-tokens-and-sentence-embeddings) covers both.

Both classes were in the library `nlp_onnx`, under `System.NLP.Onnx`, before 2026.12.1. In such a program change `use System.NLP.Onnx;` to `use API.LocalModels;` and compile with `-lib @local_models`.

## Tokenizers

`TextTokenizer` reads a model folder's `tokenizer.json` and gives the ids Hugging Face's `tokenizers` library gives for it. `tokenizer_config.json`, when it is there, names the beginning and end tokens.

```ruby
tokenizer := TextTokenizer->New(folder);
if(<>tokenizer->IsOpen()) {
  tokenizer->GetError()->ErrorLine();
  return;
};
ids := tokenizer->Encode("Hello world");
tokenizer->Decode(ids)->PrintLine();   # Hello world
```

| Call | What it does |
|---|---|
| `Encode(text)`, `Encode(text, add_special_tokens)` | the ids; the tokens the tokenizer puts around a text are added unless you say `false` |
| `Decode(ids)`, `Decode(ids, skip_special_tokens)` | the text; special tokens are left out unless you say `false` |
| `GetVocabularySize`, `GetId(token)`, `GetToken(id)` | the vocabulary |
| `GetBosId`, `GetEndId`, `IsSpecial(id)` | the beginning, end and special tokens |

It runs BPE with byte fallback: the byte-level tokenizers of Qwen, Llama 3, SmolLM and SmolVLM, and the metaspace tokenizer of Phi-3. A tokenizer that needs anything else (WordPiece, Unigram, an unknown normalizer or decoder) is refused by name; `System.NLP` has WordPiece.

- **A special token written in the input is read as that token**, as Hugging Face reads it. Do not paste untrusted text into a prompt and expect its `<|im_end|>` to stay text.
- **One thread per object.** A tokenizer caches the pieces it has merged.
- **Load it once.** A large `tokenizer.json` takes a few seconds.
- **No padding or truncation.** The `padding` and `truncation` settings saved in `tokenizer.json` are ignored: `Encode` gives every id of the text and adds no pad tokens. `transformers` ignores them too unless a call asks for them; the `tokenizers` library on its own applies them.
- **It follows `tokenizer.json`.** Some `transformers` tokenizer classes rebuild a tokenizer instead of reading that file, and can differ from it: transformers 5.23 does for SmolLM2, where digits are split differently.

## Chat templates

A chat model expects its conversation written in the format it was trained on, which the model ships as a Jinja template. `ChatTemplate` runs that template as written and gives the text `apply_chat_template` of `transformers` gives.

```ruby
template := ChatTemplate->Load(folder);
if(<>template->IsOpen()) {
  template->GetError()->ErrorLine();
  return;
};
chat := ChatPrompt->New();
chat->AddSystem("Answer in one sentence.");
chat->AddUser("Why is the sky blue?");
text := template->Render(chat, true);   # true: up to where the model's answer starts
if(text = Nil) {
  template->GetError()->ErrorLine();
  return;
};
# the template wrote the special tokens itself, so none are added again
ids := TextTokenizer->New(folder)->Encode(text, false);
```

| Call | What it does |
|---|---|
| `ChatTemplate->Load(folder)` | the folder's template: `chat_template.jinja`, else `tokenizer_config.json`, else `chat_template.json`, with its special tokens |
| `ChatTemplate->New(source)`, `SetSpecialToken(name, value)` | a template of your own |
| `Render(chat, add_generation_prompt)` | renders a `ChatPrompt` |
| `RenderJson(context_json)` | renders with any variables the template reads: `tools`, `enable_thinking`, messages with more members |
| `SetDate(year, month, day)` | fixes what `strftime_now` writes, so a prompt can be repeated on another day |

**What runs:**

- `if`, `for` (with a condition, `else`, `break` and `continue`), `set` (a name, a namespace attribute or a block), `macro`, `raw` and `generation`;
- strings, numbers, lists, tuples and dictionaries; attributes, subscripts and slices; `and`, `or`, `not`, comparisons, `in`, `+ - * / // %`, `~` and `x if c else y`;
- the filters `trim`, `tojson`, `length`, `capitalize`, `upper`, `lower`, `replace`, `join`, `default`, `first`, `last`, `items`, `int`, `string`, `list`, `map`, `select`, `reject`, `selectattr`, `rejectattr`, `reverse` and `safe`;
- the tests `defined`, `undefined`, `none`, `string`, `mapping`, `sequence`, `iterable`, `number`, `integer`, `float`, `boolean`, `true`, `false` and `equalto`;
- the string methods `strip`, `lstrip`, `rstrip`, `split`, `startswith`, `endswith`, `upper`, `lower` and `replace`; `get`, `items`, `keys` and `values` of dictionaries;
- `range`, `namespace`, `raise_exception`, `strftime_now` and the loop variable.

Anything else is refused when the template is loaded, with its name and line. Nothing is skipped, and there is no other format to fall back to.

**Where it is stricter than Jinja:** a list, dictionary, function or namespace cannot be printed or joined as text (use `tojson`), and a `raw` block that is never closed is refused.

**A template is downloaded input.** It runs in an interpreter that can read no file, address or environment variable, and a render fails, naming the limit, past any of these:

| Limit | Most |
|---|---|
| template source | 262,144 bytes |
| nesting | 100 levels |
| macro calls inside macro calls | 20 |
| loop iterations, `range` items, items in a list the template makes | 100,000 |
| evaluation steps | 5,000,000 |
| characters in the output, or in any one string | 8,000,000 |
| characters of text built during a render | 32,000,000 |

## Text generation

`TextGenerator` chats with a text model in a folder, such as Phi-3 Mini or Qwen2.5 in ONNX form. It runs on this machine through ONNX Runtime.

```ruby
use API.LocalModels;

class Ask {
  function : Main(args : String[]) ~ Nil {
    generator := TextGenerator->New(args[0]);   # the model folder
    if(<>generator->IsOpen()) {
      generator->GetError()->ErrorLine();
      return;
    };
    leaving { generator->Close(); };

    chat := ChatPrompt->New();
    chat->AddSystem("Answer in one sentence.");
    chat->AddUser("Why is the sky blue?");

    options := generator->GetDefaultOptions();
    options->SetMaxTokens(128);
    reply := generator->Chat(chat, options);
    if(reply = Nil) {
      generator->GetError()->ErrorLine();
      return;
    };
    reply->GetText()->PrintLine();
  }
}
```

```text
$ obc -src ask.obs -lib @local_models
$ obr ask.obe models/qwen2.5-0.5b-instruct
```

A folder whose graph has another name is opened with the `model` setting; the other settings are the [session's](onnx.md), such as `ep`:

```ruby
config := Map->New()<String, String>;
config->Insert("model", "onnx/model_q4.onnx");
config->Insert("ep", "cpu");
generator := TextGenerator->New(folder, config);
```

| Call | What it does |
|---|---|
| `Chat(chat, options)` | answers a conversation, written out by the model's chat template |
| `Complete(text, options)` | continues a text as it is, without the template |
| `Stream(chat, options)` | the same as `Chat`, a piece at a time |
| `GetDefaultOptions()` | the options the folder asks for, a copy to change |
| `SetChatTemplate(source)` | a template of your own, for a folder that has none or one that cannot run |
| `RenderChat(chat)` | what the template writes for a conversation, the prompt `Chat` gives the model, without running it |
| `StreamCompletion(text, options)` | the same as `Complete`, a piece at a time |
| `HasChatTemplate()` | whether the folder gave a template that runs, so that `Chat` can answer |
| `GetContextLength()`, `GetStopTokenIds()`, `GetTokenizer()`, `GetGraphPath()` | what was read from the folder |
| `GetError()` | why the model did not open, or the last call returned `Nil` |

`options` may be `Nil` for the folder's defaults.

### Options

| Setter | Meaning | A new `TextOptions` |
|---|---|---|
| `SetMaxTokens(n)` | the most tokens of the reply, the stop token included | until the context is full; the folder's default options also stop at its `max_length`, prompt and reply together, which `SetMaxTokens` replaces |
| `SetTemperature(t)` | 0 is greedy: always the likeliest token | 0 |
| `SetTopK(k)` | draw from the `k` likeliest; 0 is no limit | 0 |
| `SetTopP(p)` | draw from the likeliest that together have probability `p` | 1 |
| `SetRepetitionPenalty(r)` | the score of a token already in the prompt or reply is divided by `r` | 1 |
| `SetSeed(n)` | the same seed gives the same draws | drawn for each call |
| `SetStop(strings)` | the reply ends before any of them; one may hold a special token's text, such as `<\|im_start\|>`, which the reply never shows | none |

The setters return the options, so they chain. A new `TextOptions` is greedy; `GetDefaultOptions` gives what the folder asks for, which for many chat models is sampling (Qwen2.5 asks for temperature 0.7, top-k 20, top-p 0.8 and a penalty of 1.1). For a result you can repeat, set the temperature to 0 or set a seed.

The order of the sampling steps is that of Hugging Face's `transformers`: repetition penalty, temperature, top-k, top-p. A folder that asks for something else, such as `min_p` while sampling or `no_repeat_ngram_size`, does not open.

### The reply, and what to report

| `TextReply` | |
|---|---|
| `GetText()` | the text, without the stop token or stop string |
| `GetPrompt()` | what the model was given, as the template wrote it |
| `GetInputTokens()`, `GetOutputTokens()`, `GetTokenIds()` | the counts and the ids written |
| `GetStopReason()` | `end` (a stop token or stop string) or `length` (max tokens, the folder's `max_length` or a full context) |
| `GetStopString()` | the stop string that ended it, or `Nil` |
| `GetSeed()` | the seed of the draws, set or drawn |
| `IsKvCacheUsed()` | false when the graph has no KV cache and ran the whole sequence for each token |

For an experiment, record the model's commit (`ModelStore`), the prompt, the options, the seed and the execution provider. A reply is repeated by the same model, prompt, options and seed on the same ONNX Runtime and provider. Another runtime version, provider or machine can differ in the last bits of a score, and so take the other of two nearly equal tokens.

### Streaming

```ruby
stream := generator->Stream(chat, options);
if(stream <> Nil) {
  while(stream->HasNext()) {
    stream->Next()->Print();
  };
  if(stream->GetError() <> Nil) {
    stream->GetError()->ErrorLine();
  };
  stream->Close();
};
```

The pieces joined are the text `Chat` gives. A character made of several tokens is given whole, and text that a later token could still change, or that may be the start of a stop string, is held until it is certain. `GetReply()` gives the `TextReply` once the stream has ended, and `GetPrompt()` what the model was given, from the start.

A model can have token ids its tokenizer has no text for. A reply that writes one fails, naming the id.

### What is read from the folder

| What | From |
|---|---|
| the graph | the `model` setting, else `model.onnx`, else `onnx/model.onnx`, else the file `genai_config.json` names |
| the tokenizer | `tokenizer.json`, with `tokenizer_config.json` |
| the chat template | as [`ChatTemplate->Load`](#chat-templates) |
| the context length | `config.json`, else `genai_config.json` |
| stop tokens | `eos_token_id` of `generation_config.json` and `genai_config.json`, and the tokenizer's end token |
| default options | `generation_config.json` (its sampling, `max_new_tokens`, `max_length` and `stop_strings`), else the `search` part of `genai_config.json`, else greedy. For the sampling, a key `generation_config.json` names is its own, `null` included; when it does not name `do_sample`, the search fills the `do_sample`, `temperature`, `top_k`, `top_p` and `repetition_penalty` it leaves out. A `null` or missing setting is the default of transformers and of ONNX Runtime GenAI: `top_k` 50, `top_p` 1, `temperature` 1 and no penalty (`top_k` 0 is no limit). A folder that does not sample keeps its `top_k` and `top_p`, 50 and 1 when it names none, for a call that sets a temperature: with `top_k` 1, as in Microsoft's Phi-3 ONNX folders, such a call stays greedy until it sets `top_k` too. A new `TextOptions` has no `top_k` limit. Beside a `generation_config.json` with no `max_new_tokens` and no `max_length`, the search's length limit is taken, and its `stop_strings` when the first has none. A `max_length` above the context limits nothing |

A fact that is needed and missing, or a file that is damaged, fails the open with the reason. So does `do_sample` with a `temperature` under 0.000001, where no draw is made. So does a generation setting that would change the reply and is not applied here, named in the reason: `min_new_tokens`, `min_length` above 1, beam search (`num_beams`, `num_beam_groups`, `num_return_sequences` above 1), `no_repeat_ngram_size`, banned, forced or biased tokens (`bad_words_ids`, `suppress_tokens`, `sequence_bias`, `forced_eos_token_id` and the like), `penalty_alpha`, `guidance_scale`, `max_time`, `token_healing` true, and, with `do_sample`, `min_p`, `typical_p` and the other cutoffs (without `do_sample` the folder opens, and a call that sets a temperature is refused). A value that says nothing (`num_beams` 1, `min_length` 0, an empty list) is let be. The graph has the inputs `input_ids` and, where it declares them, `attention_mask`, `position_ids`, `use_cache_branch` and `past_key_values.*` (FP32 or FP16). Its `logits` may cover every position fed or only the last. Refused by name: a graph that wants another input, an encoder-decoder, three-dimensional position ids, a fixed batch other than 1 and other cache types. Images are not read yet.

- **On the CPU with a DirectML build (the Windows release),** set `intra_op_threads` to the number of physical cores, as `config->Insert("intra_op_threads", "16")`. The default uses every logical processor, which was three times slower on a 16-core machine with Phi-3 Mini.
- **DirectML and in-place KV buffers.** A folder whose `genai_config.json` says `past_present_share_buffer`, as Microsoft's Phi-3 ONNX folders do, is refused on DirectML: the generator does not write its KV cache in place, and without that those graphs fail or write wrong text there. Open them with `ep` set to `cpu`.
- **CoreML compiles the graph at each open.** `TextGenerator` turns off the cache of compiled models that other ONNX sessions keep on disk: it is keyed by the graph's path, so a replaced `model.onnx` would run what was compiled from the earlier one. A `ModelCacheDirectory` of your own in the settings is used, with that fault: clear it when the model's files change, or a model replaced at the same path can run what was compiled from the earlier one while a log names the new file.
- **One thread per generator.** Its tokenizer caches what it has merged.
- **One reply or many.** Each call has its own KV cache, freed when the reply is done or the stream is closed.
- **It replaces `Phi3Session`,** `Phi3Result` and `Phi3Tokenizer` of `API.Onnx`, which still work in 2026.12.1 and are removed in the release after.

## A local model as an `AiModel`

`LocalTextModel` (`API.AI`) is a model folder behind the same calls as [a provider's model](ai_api.md): `Generate`, `Stream`, `AiChat`, `StructuredCall`, `AiLog` and [`Agent`](agent.md). Nothing is sent anywhere and no key is needed. It is in a library of its own, `ai_api_local`, so that a program that only calls providers does not link ONNX Runtime. The program is [`local_model.obs`](../../programs/examples/libraries/local_model.obs):

```ruby
use API.AI;

class Ask {
  function : Main(args : String[]) ~ Nil {
    model := LocalTextModel->New(args[0]);   # the model folder
    if(<>model->IsOpen()) {
      model->GetError()->ErrorLine();
      return;
    };
    leaving { model->Close(); };

    chat := AiChat->New(model);
    chat->SetSystem("Answer in one short sentence.");
    chat->SetOptions(AiOptions->New()->SetTemperature(0.0)->SetMaxTokens(80));

    reply := chat->Send("Why is the sky blue?");
    text := reply->IsOk() ? reply->GetText() : reply->GetError();
    text->PrintLine();
  }
}
```

```text
$ obc -src ask.obs -lib @ai_api_local
$ obr ask.obe models/qwen2.5-0.5b-instruct
```

`LocalTextModel->New(folder, config)` takes `TextGenerator`'s settings, such as `model`, `ep` and `intra_op_threads`. `SetMaxTokens` and `SetTemperature` set values for every call, and `SetChatTemplate` a template of your own. `Close()` frees the model; a stream that is open can still be read.

A setting that would not be applied stops the open: ONNX Runtime's cpu provider takes no options, so with `ep` `cpu` (or a build whose default is the cpu) only the session's own settings are taken (`intra_op_threads`, `inter_op_threads`, `graph_optimization`, `execution_mode`, `mem_pattern`, `cpu_mem_arena` and `session_config.` entries). A switch among those entries, such as `session_config.session.disable_prepacking`, takes `"0"` or `"1"` and no other value; ONNX Runtime passes over a key it does not know, so a misspelled one does nothing. On macOS with no `ep`, a graph that CoreML cannot open is opened on the cpu, with those settings, and `GetSettings` says `cpu`. A session that fails for a provider you named, or with a provider's options, is not tried again without them; an empty `ModelCacheDirectory` is not such an option, as it only turns a cache off.

| It takes | |
|---|---|
| options | `max_tokens`, `temperature`, `top_p`, `top_k` (at most that many candidates: of equal scores at the cut, the lower token ids), `seed`, `stop`, and the repetition penalty as `Set("repetition_penalty", value)` |
| conversations | a system prompt, user and assistant turns, text parts (a message with parts is sent as its parts, not as its `GetText()`) |
| completions | `AiRequest->Completion(text)`, which needs no chat template; with `SetRaw(true)`, without the start token the tokenizer puts in front of a text |
| replies | whole and streamed, with the same text, stop reason and token counts |

An option that is not set is the folder's own, as for `TextGenerator`. A reply stops with `end` at a stop token or stop string, and with `length` at `max_tokens`, the folder's `max_length` or a full context; `GetRawStopReason()` is `stop_token`, `stop_string`, `max_tokens`, `max_length` or `context_length`. `GetRaw()` holds the seed of the draws, whether the KV cache was used, and the stop string that ended the reply.

What it can't do fails, and the model is not run:

- **Tools.** A model folder does not say how a tool call is read back, so a request with tools, or a conversation with tool calls or results, fails as `UNSUPPORTED`. An `Agent` with no tools runs; one with tools fails.
- **Schemas** are not sent to the model: `SetSchema` fails as `UNSUPPORTED`. `StructuredCall`, which puts the schema into the system prompt and checks the answer, works, and so does `reply->GetJson()` with a lenient request.
- **Images, audio and documents**, and every option not in the table above. `SetLenient(true)` leaves out options only.
- **A conversation that the chat template does not write whole.** Every turn's words reach the model, or the call fails. The template is run twice, on the conversation and on the same one with a number in place of each message; the prompt sent has to be the second with each message's words put back where its number stands. The words may be as they are (with or without the spaces and new lines around them), as JSON writes them (`tojson`, with or without `ensure_ascii`), or, for an earlier answer, without the reasoning before its `</think>` (one that starts its line, or the only one of an answer that opens with `<think>`). A system prompt set to `""` is an empty system turn, as a provider is sent it; only an unset one is left out. So a template fails that leaves a turn out, cuts it, changes it (capitals, HTML escapes, new lines replaced, reasoning marked some other way), or writes other text around a turn depending on what it says. Use a completion, or `TextGenerator`, which checks none of this.
- **`top_p` or `top_k` at a temperature of 0**, or one under 0.000001, which counts as 0, whether that is the folder's own, the model's or the request's: the likeliest token is always taken, so they would do nothing (`top_k` 1 and `top_p` 1 say the same, and are accepted). That is `UNSUPPORTED`. Set a temperature above 0, or `SetLenient(true)` to leave them out; `GetDropped()` on the reply names them.

A generation that breaks is a `PROTOCOL` failure, never a short reply that looks finished; a score from the graph that is NaN or +Inf breaks it. A deadline (`SetDeadlineMs`, which `Agent` sets) is looked at before and after each token, so a reply whose last token is made too late is a `TIMEOUT`; one that has its last token is done, however late its stream is read, and closing it keeps the reply when that token was also its last piece of text. With a log, the time counts from the call: reading an earlier stream to its end and identifying the model are part of it (an `Agent` with a log identifies the model before the time of its first call starts). Time spent waiting for another call's token counts too. A token that is being made is not interrupted, the first of which reads the whole prompt.

One model can be shared by several threads; their tokens are written one at a time.

**Which model answered.** `GetSettings()`, which an `AiLog` records, identifies the model by the SHA-256 of the graph, of the files the graph names as holding its weights, and of the tokenizer and configuration files; a snapshot that `ModelStore` fetched has its repository and commit too. The execution provider, the session's other settings and whether an endpoint is set are recorded beside it. Which files the model is made of is settled when it opens, so changing the current folder afterwards does no harm. They are read once, the first time a call is recorded or replayed (some seconds for a model of a few GB), and if one had changed by then since the model opened, that call fails. That is told by each file's size and bytes, not its time; of a file over 16 MiB, the open looks at 64 blocks spread over it. Files changed after that first reading are not looked at again: the log goes on naming what the model opened, which is what answers. A replay does not run the model, and a model opened on other files does not replay it. `SetChatTemplate` reads the folder's special tokens again; if their files have changed since the open, it returns false, keeps the template it had, and recorded and replayed calls fail from then on.

**What a log holds of a reply.** `GetResponseBody()`, kept while a log records, holds the text, the stop reason and the seed, but no token ids: a log takes [keys](ai_api.md) out of the text, and the ids would spell them out again. A replay of a call whose reply held a key succeeds, with the text as the log holds it: a `[REDACTED:...]` mark where the key was.

## Main classes

| Class | What you do with it |
|---|---|
| `ModelStore` | `Add`, `Fetch`, `Update` a project's models; `GetNames`, `GetCommit`, `GetLicense`, `GetVariant`, `GetDescription`, `GetError` |
| `ModelCache`, `CachedModel` | `List`, `Verify`, `Remove`; `GetCacheDir`, `GetError` |
| `TextGenerator`, `TextOptions` | chat with a text model or have it continue a text |
| `TextReply`, `TextStream` | what it wrote, at once or a piece at a time |
| `TextClassifier`, `Prediction` | classify text with a fine-tuned BERT-family model |
| `BertEmbedder` | turn text into vectors |
| `TextTokenizer` | a model folder's tokenizer: `Encode`, `Decode` |
| `ChatTemplate`, `ChatPrompt` | write a conversation in a model's own format |
| `LocalTextModel` (`API.AI`, library `ai_api_local`) | use a model folder as an `AiModel` |

## More

- [Model downloads (`HubClient`)](ai_hub.md)
- [Which models the bindings expect](../MODELS.md)
- [API reference](https://www.objeck.org/api/latest/)
- Source: [`local_models_store.obs`](../../core/compiler/lib_src/local_models_store.obs), [`local_models_bert.obs`](../../core/compiler/lib_src/local_models_bert.obs), [`local_models_tokenizer.obs`](../../core/compiler/lib_src/local_models_tokenizer.obs), [`local_models_template.obs`](../../core/compiler/lib_src/local_models_template.obs), [`local_models_template_run.obs`](../../core/compiler/lib_src/local_models_template_run.obs), [`local_models_text.obs`](../../core/compiler/lib_src/local_models_text.obs), [`ai_api_local.obs`](../../core/compiler/lib_src/ai_api_local.obs)
