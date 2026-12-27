# Local models and model management

**In plain words:** run trained models on your own computer, turn text into the tokens and chat prompts they expect, and write down exactly which model files your project uses, so that every machine gets the same ones. New to Objeck? [Start here](../GETTING_STARTED.md).

Three things live here. The task classes turn a BERT-family ONNX model into text embeddings or a text classifier. A model folder's own tokenizer and chat template are run as the model was trained with them. Model management pins a project's models in a lock file and lists, verifies and removes what the model cache holds.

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

## Main classes

| Class | What you do with it |
|---|---|
| `ModelStore` | `Add`, `Fetch`, `Update` a project's models; `GetNames`, `GetCommit`, `GetLicense`, `GetVariant`, `GetDescription`, `GetError` |
| `ModelCache`, `CachedModel` | `List`, `Verify`, `Remove`; `GetCacheDir`, `GetError` |
| `TextClassifier`, `Prediction` | classify text with a fine-tuned BERT-family model |
| `BertEmbedder` | turn text into vectors |
| `TextTokenizer` | a model folder's tokenizer: `Encode`, `Decode` |
| `ChatTemplate`, `ChatPrompt` | write a conversation in a model's own format |

## More

- [Model downloads (`HubClient`)](ai_hub.md)
- [Which models the bindings expect](../MODELS.md)
- [API reference](https://www.objeck.org/api/latest/)
- Source: [`local_models_store.obs`](../../core/compiler/lib_src/local_models_store.obs), [`local_models_bert.obs`](../../core/compiler/lib_src/local_models_bert.obs), [`local_models_tokenizer.obs`](../../core/compiler/lib_src/local_models_tokenizer.obs), [`local_models_template.obs`](../../core/compiler/lib_src/local_models_template.obs), [`local_models_template_run.obs`](../../core/compiler/lib_src/local_models_template_run.obs)
