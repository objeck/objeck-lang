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

It runs two kinds of tokenizer: BPE with byte fallback (the byte-level tokenizers of Qwen, Llama 3, SmolLM and SmolVLM, and the metaspace tokenizer of Phi-3) and Unigram with Metaspace, as the Phonon 31M speech model uses. A tokenizer that needs anything else (WordPiece, an unknown normalizer or decoder) is refused by name; `System.NLP` has WordPiece.

A Unigram tokenizer's clean-up rules may hold regular expressions. They are run by a small matcher of their own, in time that grows with the length of the text, and it accepts only this: literal characters, escaped punctuation, `\n` `\r` `\t`, `\s` `\S`, `\p{Cc}` `\p{N}` `\p{Alphabetic}`, character classes (not negated), `(?:...)`, `|`, a greedy `+`, `^` and `$` (line ends, as in the `tokenizers` library), and lookarounds of one character. Anything else refuses the tokenizer by name.

A Unigram tokenizer has two limits. A vocabulary token or a literal `Replace` pattern longer than 256 characters refuses the tokenizer. `Replace` steps may make a text at most 16 times as long, plus 1,024 characters; past that `Encode` returns `Nil` and `GetError` says why. A model with `"unk_id": null` encodes what its tokens cover, and `Encode` fails the same way on a text that needs an unknown token.

- **A special token written in the input is read as that token**, as Hugging Face reads it. Do not paste untrusted text into a prompt and expect its `<|im_end|>` to stay text.
- **One thread per object.** A tokenizer caches the pieces it has merged.
- **Load it once.** A large `tokenizer.json` takes a few seconds.
- **No padding or truncation.** The `padding` and `truncation` settings saved in `tokenizer.json` are ignored: `Encode` gives every id of the text and adds no pad tokens. `transformers` ignores them too unless a call asks for them; the `tokenizers` library on its own applies them.
- **It follows `tokenizer.json`.** Some `transformers` tokenizer classes rebuild a tokenizer instead of reading that file, and can differ from it: transformers 5.23 does for SmolLM2, where digits are split differently.

## Text normaliser

`TextNormalizer` writes English text the way it is read aloud. It is meant to run before speech synthesis, and can be used alone.

```ruby
normalizer := TextNormalizer->New();
normalizer->Normalize("Dr. Smith paid $5.50 on 3/4/2026.")->PrintLine();
# Doctor Smith paid five dollars and fifty cents on March fourth, twenty twenty-six.
```

| Written | Read |
|---|---|
| `1,250`, `-5`, `3.14`, `50%` | one thousand two hundred fifty; minus five; three point one four; fifty percent |
| `21st`, `1984`, `the 1990s` | twenty-first; nineteen eighty-four; the nineteen nineties |
| `09:30`, `7pm` | nine thirty; seven p.m. |
| `2026-12-28`, `Jan. 5, 2026` | December twenty-eighth, twenty twenty-six; January fifth, twenty twenty-six |
| `$1.01`, `£3.50`, `$5 million` | one dollar and one cent; three pounds and fifty pence; five million dollars |
| `5km`, `100 mph`, `16 kg` | five kilometers; one hundred miles per hour; sixteen kilograms |
| `e.g.`, `etc.`, `Mr. Jones` | for example; et cetera; Mister Jones |
| `a.b@example.org` | a dot b at example dot org |

| Call | What it does |
|---|---|
| `Normalize(text)` | the text as it is read; line breaks and the spaces between words are kept, `Nil` gives `Nil` |
| `SetEnabled(false)` | returns the text as given; it is on by default |
| `SetDayFirst(true)` | reads `3/4/2026` as April third; month first by default |

It reads something only where the writing shows what it is, and otherwise leaves it as written:

- `30s` is a decade only as `'30s`, `early 30s`, `in her 30s` or `in the 30s`; `1990s` also after `the`. The words and the number must be on one line. A bare `30s` may be thirty seconds.
- `3:10` may be a time, a score or a ratio, whatever word stands before it. It is read as a time when `am` or `pm` follows on the same line, when `UTC` or `GMT` follows, or when the hour is written `09`. `am` before `I` on the same line is the verb. **Known limit:** a duration written that way is read as a time too, so `Duration: 09:00 (mm:ss)` becomes `Duration: nine o'clock (mm:ss)`; write `9:00`, or turn the normaliser off.
- `12 500` may be one number: digits in groups of three with a space between are all left.
- After `March`, `April`, `May`, `June`, `August`, `Jan` or `Mar`, which are words or names too, a number is a day only as `May 5th`, `May 5, 2026`, `on May 5` or `Jan. 5`.
- A currency takes the singular (`a $5 bill`, `a $5 million contract`: five dollar, five million dollar) only between `a` or `an` and a noun from a short list, such as `bill`, `contract`, `deal`, `fee`, `fine`, `note` or `ticket`, for a whole or scaled amount. Elsewhere it stays plural.
- Money is read for `$`, `£` and `€` with its scale and its currency, or not at all. `thousand`, `million`, `billion` and `trillion` are read in any capitals (`$5 Million`: five Million dollars); with any other scale or abbreviation of one (`$5 billion-plus`, `$5 grand`, `$5 bn`, `$20 mln`, `$5 and a half million`), or with anything but closing punctuation stuck to the scale or the currency (`$5 million–$10 million`, `$5 million—a record`) the amount is left as written, also where the scale is in brackets, in quotes or on the next line. `¥` is always left: it is yen or yuan.
- **A sentence with a shared scale keeps all its numbers.** If a sentence has money (`$`, `£`, `€`, `¥`), a scale or its abbreviation anywhere, and also a number without a scale of its own, none of its numbers is rewritten: `$5 to $10 million`, `$5, 10, and 20 million`, `He paid $5 and spent $10 million`, and also `In 2024 they raised $5 million`, where nothing is shared. A number written with `%` cannot take a scale and does not count: `Revenue rose 12% to $5.2 billion` is read. A sentence with no scale (`$5, $10 and $20`), or where every number has its own (`$5 million to $10 million`), is read. A sentence ends at a blank line, or at `.`, `!` or `?` before a capital, abbreviations apart; a single line break does not end one.
- `$5 to $10 USD` names the currency once, so that range is left too.
- **A sentence with money keeps its ambiguous numbers.** A number with three digits after one point, after one to three that do not begin with 0, is left as written if the sentence names money anywhere, by a sign, a code or a word (`€1.250`, `$2.500 million`, `1.250 US dollars`, `The price in euros is 1.250`, and also `$5 for 1.250 kg`): in much of Europe the point separates thousands. `$0.125`, `$1,234.567` and `$1234.567` can only be English and are read, and so is `$1,250`. In a sentence without money the number is an English decimal (`1.250 kg` is one point two five zero kilograms); money named only in another sentence is not seen.
- **A sentence that names another currency keeps its `$` amounts.** `$` is read as the US dollar, so if a sentence has a currency code or word other than the US dollar's anywhere (`Total (MXN): $500.00`, `all in pesos`, `Canadian dollars`, `C$5`, `HK$`), no `$` amount in it is rewritten; this includes an exchange rate or a comparison (`$5 in euros`), and `pound` meaning a weight. `£` and `€` amounts and other numbers are read. A currency named in another sentence is not seen: write `(MXN)` in the same sentence as the amount, or turn the normaliser off.
- A currency word written after the amount on the same line is said once: `$5 million dollars` is five million dollars. The amount is left as written beside another currency's word or code (`$5 million euros`, `$5 MXN`), a code (`$50 USD`, `USD $50`), or its own word behind a qualifier or in a compound (`$5 million US dollars`, `$5 million-dollar`).
- A dash written onto a number is a minus sign only where no number stands before it in the sentence. Otherwise it may be a range's (`$5 -$10`, `5 km -10 km`), and the sentence keeps all its numbers, also where the dash was a sign (`In 2024 growth was -1.5%`). `(-5)` is read either way.
- `No.` is left as written everywhere: it may be the answer. `Dr.` is `Doctor` only where no street's name can stand before it: at the start of a line, after a word in small letters, or after punctuation such as a comma. After a capitalized word or a number it is left (`Elm Dr.`, and also `Ask Dr. Jones`). `Sr.` and `Jr.` are left.

Some readings are still choices, and can be wrong for your text:

- A date written with slashes is month first (US) unless that is impossible.
- A four-digit number without a comma, from 1100 to 1999 or from 2010 to 2099, is read as a year.
- A month and a number (`October 12`) are a date only where the number cannot be counting what follows: it is written `12th`, or a year, punctuation or the end of the text follows. So in `October 12 people` and `July 20 km` the number stays a count, and so it does in `on October 12 we met`, `October 12 (Monday)` and at the end of a line. `March`, `April`, `May`, `June`, `August`, `Jan` and `Mar` also need `12th`, a year or `on` before them. A four-digit number after the day is taken for a year, so `October 12 2000 people` is still read as a date.
- A number is read together with the next word (a unit, `million`, `am`, `UTC`, a month) only on one line, as are a title and its name. A year on the next line belongs to a date only after a comma. A scale or a currency on the next line is not read with an amount; it makes the amount stay as written.

What it does not handle is left exactly as written: fractions, ratios, ranges and scores (`1/2`, `3:1`, `5-10`), version and phone numbers, numbers joined to letters (`A4`, `4K`), times with seconds, units that could mean several things (`m`, `in`, `s`, `min` for minimum, `sec` for section, `mm` for millions, `ft` for featuring, `GB` for Great Britain, `TB` for tuberculosis), `St.`, other currencies, numbers of sixteen digits or more, and every language but English. A voice says those as its model sees fit.

One `TextNormalizer` can be used by several threads at once.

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
| `GetContextLength()`, `GetStopTokenIds()`, `GetTokenizer()` | what was read from the folder |
| `GetError()` | why the model did not open, or the last call returned `Nil` |

`options` may be `Nil` for the folder's defaults.

### Options

| Setter | Meaning | A new `TextOptions` |
|---|---|---|
| `SetMaxTokens(n)` | the most tokens of the reply, the stop token included | until the context is full |
| `SetTemperature(t)` | 0 is greedy: always the likeliest token | 0 |
| `SetTopK(k)` | draw from the `k` likeliest; 0 is no limit | 0 |
| `SetTopP(p)` | draw from the likeliest that together have probability `p` | 1 |
| `SetRepetitionPenalty(r)` | the score of a token already in the prompt or reply is divided by `r` | 1 |
| `SetSeed(n)` | the same seed gives the same draws | drawn for each call |
| `SetStop(strings)` | the reply ends before any of them | none |

The setters return the options, so they chain. A new `TextOptions` is greedy; `GetDefaultOptions` gives what the folder asks for, which for many chat models is sampling (Qwen2.5 asks for temperature 0.7, top-k 20, top-p 0.8 and a penalty of 1.1). For a result you can repeat, set the temperature to 0 or set a seed.

The order of the sampling steps is that of Hugging Face's `transformers`: repetition penalty, temperature, top-k, top-p. A folder's other sampling settings, such as `min_p` or `no_repeat_ngram_size`, are not applied.

### The reply, and what to report

| `TextReply` | |
|---|---|
| `GetText()` | the text, without the stop token or stop string |
| `GetPrompt()` | what the model was given, as the template wrote it |
| `GetInputTokens()`, `GetOutputTokens()`, `GetTokenIds()` | the counts and the ids written |
| `GetStopReason()` | `end` (a stop token or stop string) or `length` (max tokens or a full context) |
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

The pieces joined are the text `Chat` gives. A character made of several tokens is given whole, and text that a later token could still change, or that may be the start of a stop string, is held until it is certain. `GetReply()` gives the `TextReply` once the stream has ended.

A model can have token ids its tokenizer has no text for. A reply that writes one fails, naming the id.

### What is read from the folder

| What | From |
|---|---|
| the graph | the `model` setting, else `model.onnx`, else `onnx/model.onnx`, else the file `genai_config.json` names |
| the tokenizer | `tokenizer.json`, with `tokenizer_config.json` |
| the chat template | as [`ChatTemplate->Load`](#chat-templates) |
| the context length | `config.json`, else `genai_config.json` |
| stop tokens | `eos_token_id` of `generation_config.json` and `genai_config.json`, and the tokenizer's end token |
| default options | `generation_config.json`, else the `search` part of `genai_config.json`, else greedy |

A fact that is needed and missing, or a file that is damaged, fails the open with the reason. The graph has the inputs `input_ids` and, where it declares them, `attention_mask`, `position_ids`, `use_cache_branch` and `past_key_values.*` (FP32 or FP16). Its `logits` may cover every position fed or only the last. Refused by name: a graph that wants another input, an encoder-decoder, three-dimensional position ids, a fixed batch other than 1 and other cache types. Images are not read yet.

- **On the CPU with a DirectML build (the Windows release),** set `intra_op_threads` to the number of physical cores, as `config->Insert("intra_op_threads", "16")`. The default uses every logical processor, which was three times slower on a 16-core machine with Phi-3 Mini.
- **DirectML and in-place KV buffers.** A folder whose `genai_config.json` says `past_present_share_buffer`, as Microsoft's Phi-3 ONNX folders do, is refused on DirectML: the generator does not write its KV cache in place, and without that those graphs fail or write wrong text there. Open them with `ep` set to `cpu`.
- **One thread per generator.** Its tokenizer caches what it has merged.
- **One reply or many.** Each call has its own KV cache, freed when the reply is done or the stream is closed.
- **It replaces `Phi3Session`,** `Phi3Result` and `Phi3Tokenizer` of `API.Onnx`, which still work in 2026.12.1 and are removed in the release after.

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
| `TextNormalizer` | write English numbers, dates, money and the like as they are read |
| `ChatTemplate`, `ChatPrompt` | write a conversation in a model's own format |

## More

- [Model downloads (`HubClient`)](ai_hub.md)
- [Which models the bindings expect](../MODELS.md)
- [API reference](https://www.objeck.org/api/latest/)
- Source: [`local_models_store.obs`](../../core/compiler/lib_src/local_models_store.obs), [`local_models_bert.obs`](../../core/compiler/lib_src/local_models_bert.obs), [`local_models_tokenizer.obs`](../../core/compiler/lib_src/local_models_tokenizer.obs), [`local_models_template.obs`](../../core/compiler/lib_src/local_models_template.obs), [`local_models_template_run.obs`](../../core/compiler/lib_src/local_models_template_run.obs), [`local_models_text.obs`](../../core/compiler/lib_src/local_models_text.obs)
