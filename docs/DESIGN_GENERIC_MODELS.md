# Generic model support: design

Target: **2026.12.1**. Status: proposed, nothing here is built. The order of this
work and of [the AI API](DESIGN_AI_API.md) is in
[PLAN_AI_2026_12_1.md](PLAN_AI_2026_12_1.md). Background:
[INFERENCE_ENGINES_PLAN.md](INFERENCE_ENGINES_PLAN.md), whose unstarted P5
(per-family decoders over `Engine`) this design takes up.

Using a model should not depend on which model it is. A program names a model,
opens it by **task** (generate text, classify an image, detect objects, embed a
face), and the model folder says the rest. Public APIs may change. The old
model-specific classes are marked deprecated with a release note, keep working in
2026.12.1, and are removed in the next release.

## Decisions in brief

1. One new library, `local_models` (bundle `API.LocalModels`), holds every class
   that runs a local model, and model management.
2. One class per task, opened from a folder: `New(folder)`, `IsOpen()`,
   `GetError()`, `Close()`. A vision-language model is the same `TextGenerator`,
   given an image.
3. Model knowledge comes from files in the folder. A missing fact is an error
   that names it, never a default borrowed from one model family.
4. Each model's own chat template script runs, in a sandboxed Jinja interpreter
   written in Objeck. Templates are not matched to known families.
5. Native code does what is costly or must match a reference number for number:
   the generation loop, KV cache, image-embedding splice, image resampling. The
   rest is Objeck.
6. Deprecated classes keep their own code. They are **not** rewritten as
   wrappers, which would change their results.
7. Everything here ships in 2026.12.1. Nothing is cut.

## 1. Today's surface and who uses it

### Already generic (not deprecated)

`API.Models` (`Tensor`, `TensorSpec`, `EndPoint`, `Engine`), `API.Onnx.Session`,
`OnnxEngine`, `BoundSession`, `DeviceTensor`, `API.Inference.HttpEngine`,
`System.ML.Clip`, `System.AI.Hub.HubClient`, and
`System.NLP.Onnx.TextClassifier` and `BertEmbedder` (which move, section 2).

### Model-specific (`core/compiler/lib_src/onnx.obs`)

| Class | What ties it to a model |
|---|---|
| `Phi3Session`, `Phi3Result` | Temperature is the only sampling control. No streaming or stop strings. KV cache size falls back to 32 heads and 96 dimensions when the model leaves them symbolic. |
| `Phi3Tokenizer` | One tokenizer style (metaspace BPE). The caller writes the chat format and stop ids by hand. Two defects, below. |
| `Phi3VisionSession` | Three files, fixed tensor names, 336 px tiles, 16 crops, KV cache switched off. |
| `YoloSession` | Letterbox, /255, output layout, NMS at 0.45, all in C++. |
| `ResNetSession` | Stretch resize, ImageNet mean and std, in C++. |
| `DeepLabSession`, `OpenPoseSession` | Preprocessing and decoding in C++. |
| `FaceSession` | SCRFD decode, 5-point alignment and ArcFace normalization, in C++. |

Two defects in `Phi3Tokenizer`, reproduced with a synthetic `tokenizer.json` on
a 2026.12.1 build:

- `merges` written as pairs (`[["a","b"]]`, the newer Hugging Face form) are
  silently ignored, so the token ids are wrong.
- `Decode` turns each byte token into one character: `<0xC3><0xA9>` gives two
  characters (195, 169), not `é`. Non-ASCII text that falls back to bytes is
  garbled.

### Users in this repository

`examples/` and `frameworks/` below are under `programs/`.

| Class | Users |
|---|---|
| `Phi3Tokenizer` | `examples/libraries/phi3.obs`, `frameworks/opencv_onnx/demo_phi3*.obs` (8), `programs/tests/onnx_vision/ab_phi3.obs` |
| `Phi3Session` | `phi3.obs` example, `demo_phi3_{explain,haiku,list,math}.obs` |
| `Phi3VisionSession` | `demo_phi3v_{colors,count,describe,detail}.obs` |
| `YoloSession` | **`Query.Structured.Vision.YoloDetector`** (`query_vision.obs`), `demo0`, `demo_one`, `demo_yolo`, the `onnx_failed_session` and `onnx_generic_run` tests, `onnx_vision/test_all.obs` |
| `ResNetSession` | `demo0`, `demo_one`, `demo_resnet`, `onnx_failed_session`, `onnx_generic_run`, `onnx_iobinding`, `ab_resnet`, `test_all` |
| `DeepLabSession`, `OpenPoseSession` | `demo0`, `demo_one`, `demo_openpose`, `onnx_failed_session`, `onnx_generic_run`, `test_all` |
| `FaceSession` | `examples/libraries/face_recognition.obs`, `demo_face`, `face_example`, `onnx_failed_session`, `onnx_generic_run`, `onnx_vision/test_face_detect.obs` (run by CI) |

`Query.Structured.Vision` is the one **library** consumer of these
(`programs/regression/query_source_vision.obs` tests it through its `Detector`
interface). `rag_adapters` is the one library consumer of `BertEmbedder`.

## 2. The new library

### The abstractions

Task classes, not model classes. Each reads its settings from the model folder; text classes share the tokenizer
and chat templates, vision classes share one image preprocessor and take a decoder of your own for a new output
layout. (The diagram shows the 2026.12.1 design; some of it is still landing.)

```mermaid
flowchart TD
    subgraph textTasks["Text"]
        generator["TextGenerator: text and pictures"]
        classifier["TextClassifier"]
        bert["BertEmbedder"]
    end
    subgraph visionTasks["Vision"]
        images["ImageClassifier, ImageEmbedder"]
        objects["ObjectDetector, FaceDetector, FaceEmbedder"]
        shapes["ImageSegmenter, PoseEstimator"]
    end
    textTasks --> tokenizer["TextTokenizer, ChatTemplate"]
    visionTasks --> prep["ImagePreprocessor: resize, and map coordinates back"]
    objects --> decoders["DetectionDecoder"]
    shapes --> more["SegmentationDecoder, PoseDecoder, KeypointDecoder"]
    tokenizer --> runtime["ONNX Runtime, with settings from the model folder"]
    prep --> runtime
    decoders --> runtime
    more --> runtime
```

### Layout

| | |
|---|---|
| Library, bundle | `local_models.obl`, `API.LocalModels` |
| Sources | `lib_src/local_models_*.obs`: text, tokenizer, template, vision, vlm, bert, store |
| Links | `gen_collect`, `models`, `onnx`, `opencv`, `cipher`, `json`, `net`, `nlp`, `ai_hub` |
| Compile alias | `[@local_models]` in `core/lib/configobjk.ini`, closed under those links |

Library dependencies are not transitive in Objeck (a program linking only
`nlp_onnx` today fails until `nlp`, `onnx`, `models`, `json` and `opencv` are
named too), so the alias is what the docs teach: `-lib @local_models`.

What the other libraries keep: `onnx` the runtime (sessions, tensors) and, for
this release, the deprecated classes; `nlp` its tokenizers, unchanged; `ai_hub`
the download client, `HubClient`; `opencv` image operations, gaining a color load
and Pillow-compatible resampling.

In `build_libs.sh`: `local_models` is built after `ai_hub`; the `query_vision`
line moves below it; `rag_adapters` links `local_models` and `ai_hub` instead of
`nlp_onnx`; the `nlp_onnx` line goes. All names below were checked against
`lib_src` and collide with nothing.

### What breaks

`TextClassifier`, `BertEmbedder` and `Prediction` move from `System.NLP.Onnx` to
`API.LocalModels`, and `nlp_onnx` is no longer built. No forwarding copies are
left behind: two classes with one short name invite collisions (library generic
arguments resolve by short name).

| Who | What happens | Fix |
|---|---|---|
| Programs using those three classes | `use System.NLP.Onnx;` and `nlp_onnx.obl` are gone | `use API.LocalModels;`, `-lib @local_models` |
| Explicit `-lib` lists that name `nlp_onnx` | the library cannot be read | same |
| Explicit lists for `rag_adapters` | unresolved classes | replace `nlp_onnx` with `local_models,ai_hub` |
| Explicit lists for `Query.Structured.Vision` | unresolved classes (it now needs `local_models`) | add `local_models,ai_hub,nlp,cipher,json` |
| `-lib @vision`, `-lib @rag` | nothing: both groups are updated to carry the new libraries | none |
| Already compiled programs | nothing: libraries are linked in at compile time | none |

`onnx`, `nlp`, `opencv`, `ai_hub`, `ml_clip`, `inference` and `models` users do
not change anything.

### Text generation

```objeck
use API.LocalModels;

generator := TextGenerator->New(folder);
if(<>generator->IsOpen()) {
  generator->GetError()->ErrorLine();
  return;
};
leaving { generator->Close(); };

chat := ChatPrompt->New();
chat->AddSystem("Answer in one sentence.");
chat->AddUser("What is 17 times 23?");

options := generator->GetDefaultOptions();   # from the folder
options->SetMaxTokens(128);
options->SetTemperature(0.0);

reply := generator->Chat(chat, options);     # Nil on failure, see GetError
if(reply <> Nil) {
  reply->GetText()->PrintLine();
};

# the same, a piece at a time
stream := generator->Stream(chat, options);
if(stream <> Nil) {
  leaving { stream->Close(); };
  while(stream->HasNext()) {
    stream->Next()->Print();
  };
};

# no template: the text goes to the model as written
generator->Complete("The capital of France is", options);
```

Option setters are `SetMaxTokens`, `SetTemperature`, `SetTopP`, `SetTopK`,
`SetSeed`, `SetStop`, the names the AI API uses. `TextReply` gives the text,
input and output token counts, why it stopped, the seed used, the rendered
prompt and whether the KV cache was used.

| Fact | Read from |
|---|---|
| graph file | the `"model"` option, else `model.onnx`, else `onnx/model.onnx` |
| which inputs the graph wants (`position_ids` or not, FP16 or FP32) | the session's own signature |
| KV cache heads and size | the signature, else `config.json` or `genai_config.json`; else refuse |
| context length | `config.json` |
| tokenizer | `tokenizer.json` |
| chat template | see Chat templates |
| stop token ids | union of `eos_token_id` in `generation_config.json` and `genai_config.json`, and the tokenizer's `eos_token` |
| sampling defaults | `generation_config.json`, else `genai_config.json`, else greedy |

Built (stage 6), in `local_models_text.obs` and
`core/lib/onnx/eq/token_generator.h`. Beyond the plan above:
`SetRepetitionPenalty`; `TextReply` also gives the token ids and the stop
string; `genai_config.json`'s decoder filename is the last place a graph is
looked for, and its `context_length` the second for the context; a top-k that
no file gives is off, not a library's 50.

**The KV buffer written in place.** As a rule the generator grows its KV cache:
each run's `present.*` tensors are the next run's `past_key_values.*`.
Microsoft's Phi-3 graphs (`GroupQueryAttention`, from onnxruntime-genai's model
builder) write wrong text on DirectML when run that way, and report nothing.
They are built for one buffer of `[1, heads, rows, size]` bound as both the past
input and the present output, read up to the tokens the attention mask counts
and written after them; the folder says so with `past_present_share_buffer` in
`genai_config.json`. `TextGenerator` passes that on as the session setting
`kv_share_buffer` (the context length), and the native generator then binds one
buffer for both, on the CPU and on DirectML; other providers keep the cache
that grows.

- *DirectML.* Sharing the buffer makes the tokens right but not fast: a graph
  of open shapes runs there a node at a time, about 4 tokens a second for Phi-3
  Mini on an RTX 4090. The session is therefore also given fixed shapes, through
  the model builder's dimension names (`batch_size` 1, `sequence_length` 1,
  `past_sequence_length` and `total_sequence_length` the buffer's length), which
  DirectML compiles once: 245 tokens a second. The cost is a prompt run one
  token at a time (160 tokens a second), a buffer of the whole context for every
  reply (1.6 GB for 4,096 tokens of Phi-3 Mini) and a mask of that length, ones
  for the tokens held. ONNX Runtime's own graph capture
  (`ep.dml.enable_graph_capture`) was tried first and gave zeros after the
  first run. The buffers are the provider's memory, which cannot be copied from
  here, so the length is fixed for the session. Every length has to come out
  fixed, the mask's at the buffer's: a graph that names a dimension otherwise
  would be fed a mask as long as the sequence, a shape the session was not
  compiled for, so it is refused when the generator is made, with the setting
  that fixes it ("open the session with free_dimension.mask_length set to
  4096"). No message there offers `kv_share_buffer` 0.
- *Without the buffer.* On DirectML a graph with `GroupQueryAttention` that is
  not written in place is run with no KV cache, the whole sequence for every
  token (`graph_scan.h` reads the operator from the file): right, and slower as
  the reply grows. So a `kv_share_buffer` of 0 is not refused, and a graph the
  folder's word is not about, or one whose path the generator does not
  recognise, costs speed and not correctness.
- *The folder's word.* It describes the decoder `genai_config.json` names; a
  graph that is not that file is opened as in any folder. The named decoder is
  recognised by its full path, on Windows without regard to case. It is not
  read for a vision-language model: that decoder takes embeddings, which are not
  run in place, so Phi-3 Vision, whose folders say the same word, keeps its
  cache on the CPU and runs without one on DirectML. A `kv_share_buffer` a
  program gives such a model is refused.
- *CPU.* The shapes stay open. The buffer starts at the prompt and 16 tokens and
  doubles, the rows held being copied; the mask is as long as the sequence.
- *Bounds.* Before every run the generator checks that the tokens the cache will
  hold fit the buffer, and fails the step otherwise ("the KV buffer holds 4096
  tokens and the sequence has reached 4097"); a prompt longer than a fixed
  buffer does not start. Nothing is left to the graph: with a mask of fixed
  length a run past the end writes wrong text and no error. Behind that check,
  ONNX Runtime holds a bound output to the buffer's shape, so a graph that would
  write a longer cache fails the run, and each CPU buffer has guard bytes at
  both ends that are checked after every run, one that failed too. Buffers
  written past are given up, so the next sequence starts on new ones.
- *Tests.* `local_models_text_generator` runs a tiny `GroupQueryAttention`
  decoder (`data/decoder_gqa`) on the CPU: in place against growing, growth,
  fixed shapes both declared and by free dimension overrides, a buffer filled
  to its last token and then one more, a prompt of the buffer's length and one
  longer, and a graph that would write past its buffer. Its expected tokens
  (`expected_ids.txt`) come from a Python loop with a cache that grows, and
  `mask_probe.onnx` writes other tokens unless its mask is the buffer's length
  with a one for each token held. `core/lib/onnx/eq/test/test_kv_buffer.cpp`
  runs the guard bytes, the shape rules and the mask with no ONNX Runtime (CI,
  Linux). Two tests need a machine CI does not have:
  `programs/tests/local_models/kv_buffer_directml.obs` runs the tiny decoder on
  DirectML, the refusals included, and `kv_buffer_limits.obs` runs a real
  folder at the full context, comparing every token with a Python reference
  made on the CPU with a cache that grows (`--limits`). `generator_parity`
  compares replies with a Python reference that has the same two modes
  (`--provider dml --kv-buffer`).

**Tokenizers** (built: stage 3). A `TextTokenizer` class (`Encode(text)`, `Decode(ids)`) with
byte-level BPE (Qwen, Llama 3, SmolVLM) and metaspace BPE (Phi-3; a fixed
rewrite of `Phi3Tokenizer`), built from `tokenizer.json` alone. Normalizers and
word-split patterns are recognised by exact match; anything else is refused by
name. Qwen composes text to NFC and splits on Unicode letter and number classes:
both come from tables made by `tools/local_models/gen_unicode_tables.py`, with
`tokenizers` itself as the reference, not from a regex approximation. Python's
`unicodedata` was not used: the classes `tokenizers` splits on are newer than
it, and the NFC data older. Unigram
with Metaspace was added for speech (docs/DESIGN_SPEECH.md, "Local speech
output"); SentencePiece's `Precompiled` normalizer and WordPiece are still
refused here. A rendered template is encoded without adding a BOS, because the
template writes it.

### Chat templates

Built (stages 4 and 5). A Hugging Face chat template is a Jinja program shipped with the model. It runs
as written. `local_models_template.obs` implements a subset of Jinja **in
Objeck**: the work is strings, lists and maps, speed does not matter at one
render per request, one implementation serves every platform, and an interpreter
fed downloaded input should not be new C++.

```objeck
template := ChatTemplate->New(source);             # parses; refuses what it cannot run
text := template->RenderJson(context_json);        # Nil on failure, see GetError
generator->SetChatTemplate(source);                # caller's own, explicit override
```

**Source order:** the caller's override; `chat_template.jinja` in the folder;
`chat_template` in `tokenizer_config.json` (a string, or the entry named
`default`); for a vision-language folder, the processor's template
(`chat_template.json`). With none, `Chat` fails and `Complete` still works.

**What real templates need.** "On disk" means read from a file on the
maintainer's machine. The rest is from knowledge and is **confirmed against the
downloaded file before a model is claimed**.

| Template | Beyond text, `if`, `for`, subscripts and `+` | Seen |
|---|---|---|
| Phi-3 mini | nothing | on disk |
| Qwen2.5 | `set`, `loop.first/last/index0`, `messages[i].role`, `is defined`, `tojson`, `and/or/not`, `{%- -%}` | on disk |
| SmolVLM | content as a list of parts, `capitalize` | `transformers` default on disk; the model's own to confirm |
| Phi-3 Vision | `messages[-1]` | from knowledge |
| Llama 3, 3.1 | `trim`, `strftime_now`, `tojson(indent=4)`, `raise_exception` | from knowledge |
| Mistral, Gemma | `messages[1:]`, `%`, `raise_exception` | from knowledge |
| Zephyr | `loop.last`; relies on block trimming | from knowledge |
| Qwen3, DeepSeek | `namespace`, macros, `[::-1]`, `split`, `startswith`, `strip`, `is string` | from knowledge |

A scan of the templates embedded in the installed `transformers` sources found
the tags `if`, `set`, `for`, `elif`, `else`; the filters `tojson`, `trim`,
`length`, `capitalize`; the tests `defined`, `string`, `none`, `mapping`,
`iterable`.

**The subset**

- Syntax: `{{ }}`, `{% %}`, `{# #}`, `-` and `+` whitespace control.
- Statements: `if`/`elif`/`else`; `for` with filter, `else` and two-name
  unpacking; `break`, `continue`; `set`, block `set`, `namespace` attribute set;
  `macro`; `raw`; `generation` (renders its body).
- Expressions: literals (including list, tuple, dict), names, attribute,
  subscript and slice, calls, `not`, `and`, `or`, comparisons, `in`, `+ - * / //
  %`, `~`, `x if c else y`.
- Filters: `trim`, `tojson`, `length`, `capitalize`, `upper`, `lower`,
  `replace`, `join`, `default`, `first`, `last`, `items`, `int`, `string`,
  `list`, `map`, `select`, `selectattr`, `rejectattr`, `reject`, `reverse`,
  `safe`, and the aliases `count` and `d`.
- Tests: `defined`, `undefined`, `none`, `string`, `mapping`, `sequence`,
  `iterable`, `number`, `integer`, `float`, `boolean`, `true`, `false`,
  `equalto` (`eq`).
- Methods: `strip`, `lstrip`, `rstrip`, `split`, `startswith`, `endswith`,
  `upper`, `lower`, `replace`; `get`, `items`, `keys`, `values`. Nothing that
  changes a value.
- Globals: `range`, `namespace`, `raise_exception`, `strftime_now`; loop fields
  `index`, `index0`, `revindex`, `revindex0`, `first`, `last`, `length`,
  `previtem`, `nextitem`, `cycle`.

**Behaviour copied exactly** from `transformers`' environment (read from the
installed `utils/chat_template_utils.py`): `trim_blocks` and `lstrip_blocks` on,
`tojson` as `json.dumps` without ASCII escaping, `raise_exception` failing the
render with the template's message. And from Jinja: the final newline dropped; a
`set` inside a loop does not leave it; a name a loop, macro or block assigns as
its own is undefined there until it is assigned, whatever the context holds;
Python truthiness; an undefined name
prints nothing and is false, but reading through it fails; `True` and `None`
print that way.

Two places where plain Objeck would give wrong answers:

- `Data.JSON` sorts object keys (`{"b":1,"a":2}` prints back as `a`, `b`), while
  Python keeps the written order. The interpreter has its own ordered map and
  JSON reader, or `tojson` of a tool declaration differs.
- On Windows a character outside the BMP has `Size()` 2. Length, index and slice
  count code points.

**Unsupported means failure.** An unknown tag, filter, test, method or global is
an error when the template is loaded, with its name and line. Nothing is skipped
and nothing falls back to another format. Refused outright: `include`, `extends`,
`import`, `from`, `call`, `filter` blocks, `block`, `with`, recursive loops,
`**`, names starting with `_`, and printing a list or map with `{{ }}`. A caller
who must use such a model supplies a template with `SetChatTemplate`.

**Safety.** The script comes from a download. Its values are the interpreter's
own types, with no reflection and no access to files, network, environment or
other objects; the only outside fact is the date for `strftime_now`, which the
caller can fix. Limits, each failing the render with its name:

| Limit | Value |
|---|---|
| template source | 256 KB |
| nesting when parsing | 100 |
| macro call depth | 20 |
| loop iterations in one render, `range` size, and items of a list the template makes | 100,000 |
| evaluation steps | 5,000,000 |
| output, and any one string | 8 million characters |
| all text built in one render | 32 million characters |

As in Python, a message that contains a special token's text is tokenized as that
token. Tool declarations are not passed to templates in 2026.12.1 (question 1).

### Vision

```objeck
use API.LocalModels;

classifier := ImageClassifier->New(folder);
if(classifier->IsOpen()) {
  each(hit in classifier->Classify(image_bytes, 5)) {
    name := hit->GetName();
    score := hit->GetScore();
    "{$name} {$score}"->PrintLine();
  };
};
classifier->Close();

detector := ObjectDetector->New(folder);
boxes := detector->Detect(image_bytes, 0.5);    # ObjectBox: label, score, x, y, w, h

faces := FaceDetector->New(detector_folder);
embedder := FaceEmbedder->New(embedder_folder);
found := faces->Detect(image_bytes, 0.5);       # boxes and 5 landmarks
if(found <> Nil & found->Size() > 0) {
  vector := embedder->Embed(image_bytes, found[0]);
};
```

(`Nil` checks trimmed.) Also `ImageEmbedder`, `ImageSegmenter`, `PoseEstimator`.

**Preprocessing** is one `ImagePreprocessor` (resize rule, filter, crop or
letterbox, pad value, channel order, scale, mean, std, layout), built from
`preprocessor_config.json`, a model description, or code. Each
`image_processor_type` gives the same keys its own meaning, so the supported ones
are listed and others refused. Hugging Face resizes with Pillow filters, which
differ from OpenCV's; `System.ML.Clip` reproduces Pillow bicubic in Objeck and is
the reference for the new resampling operation.

**Model description.** Many vision exports (ONNX Model Zoo, Ultralytics,
InsightFace) ship no configuration. The caller writes a small
`objeck_model.json`, in the folder or named by the `"description"` option:

```json
{
  "task": "object-detection",
  "model": "yolo11n.onnx",
  "labels": "yolo_labels.txt",
  "decoder": "yolo-v8",
  "image": { "size": [640, 640], "resize": "letterbox", "pad": 114,
             "color": "rgb", "scale": 0.00392156862745098, "layout": "nchw" }
}
```

**Decoders** are what remains family-specific, because output layouts differ.
Each is named (`yolo-v8`, `scrfd`, `class-scores`, `yolo-v8-pose`, `heatmap`) and
chosen by the description. A program can supply its own by implementing the
interface the built-in one is behind: `DetectionDecoder` (output tensors in,
boxes out), `SegmentationDecoder` (a score for each class at each place),
`PoseDecoder` (people and their points) or `KeypointDecoder` (the points of one
person, in a box).

`Query.Structured.Vision` gains `ModelDetector implements Detector` over
`ObjectDetector`, in a library of its own, `query_vision_local`, so that a
program using `query_vision` alone links no local models; `YoloDetector` stays
until the old classes are removed.

### Vision-language generation

The same `TextGenerator`, on a folder that has a vision graph:

```objeck
generator := TextGenerator->New(folder);
if(<>generator->AcceptsImages()) {
  "this model takes text only"->ErrorLine();
  return;
};

chat := ChatPrompt->New();
chat->AddUser("What is in this image?");
chat->AddImage(System.IO.Filesystem.FileReader->ReadBinaryFile("street.jpg"));

reply := generator->Chat(chat, generator->GetDefaultOptions());
```

(`IsOpen` check and `Close` as above.) `AddImage` attaches to the last user
message, before its text. Streaming, options and the reply are unchanged. An
image given to a text-only model is an error.

**What the folder supplies**, beyond the text-generation facts:

| Fact | Read from |
|---|---|
| vision, embedding and decoder graphs | `objeck_model.json` `graphs`, else `genai_config.json`, else `onnx/{vision_encoder,embed_tokens,decoder_model_merged}.onnx`; else refuse |
| image processor | `image_processor_type` in `preprocessor_config.json` or `processor_config.json` |
| tile size, tile count, mean, std, filter | the same files |
| image token id, features per tile | `config.json`, the processor config, the tokenizer's added tokens |
| how a picture appears in the chat template | the processor: a placeholder string in the text, or an image part in the content |

**Image processors** are named, like decoders. Each does two things: turn an
image into the vision graph's inputs, and say which token run stands for that
image. 2026.12.1 has two; any other name is refused.

| Processor | Pixels | Tokens | Template |
|---|---|---|---|
| `phi3v` | scale to at most 16 crops of 336 px, pad to white, add one global view | one run, as long as the vision graph's features | `<\|image_1\|>` in the text |
| `idefics3` (SmolVLM) | longest edge resized, cut into 512 px tiles, plus one global view | per tile: a marker, `<row_r_col_c>`, a fixed run of image tokens; then the global view | an image part |

The `idefics3` layout was read from the installed `transformers` processor.
Today's C++ Phi-3 path resizes with OpenCV bicubic; the publisher's processor is
understood to use an antialiased bilinear first resize (**confirm**). The new
path follows the publisher, so its features differ from `Phi3VisionSession`'s,
and the difference is recorded.

**The splice** is one rule for every model:

1. The processors give the token ids, with a known set of image positions.
2. The embedding graph runs on the ids, with a pad id at image positions.
3. The vision graph's feature rows overwrite those positions, in order. A row
   count or hidden size that does not match is an error. FP16 and FP32 are
   converted in either direction. (Today, FP16 embeddings with FP32 features are
   silently not spliced; read, not run.)
4. The decoder starts from `inputs_embeds`.

If the embedding graph itself has an image-features input, the features are
passed to it and steps 2 and 3 are its job. The signature decides. A decoder that
needs other position ids (Qwen2-VL's three-dimensional ones) is refused.

**What stays native.** Image decode, resize, pad and tiling; the three graph
runs; the splice. Phi-3 Vision at 16 crops is about 2,500 rows of 3,072 values,
some 62 MB as `Float[]`, so features never cross into Objeck. Parameters, the
token layout and the template are Objeck. The native operations are named for
what they do and take parameters; nothing is compiled in for 336 px.

**As built (2026-12-28).** The publisher's first resize is Pillow's antialiased
bilinear (confirmed). The DirectML fault still happens with ONNX Runtime 1.22.1
and is not Phi-3 Vision's alone: any graph with `GroupQueryAttention` gave wrong
text there with a growing cache, without an error, text decoders included. The
library looks for the operator in the graph file and runs such a graph without
the cache on DirectML. The cause in the provider is not found. `AddImage` takes a
picture only when the last message is the user's. A file that sets no tile size,
mean or deviation gets `phi3v`'s published 336 pixels and CLIP values, which the
exports do not carry.

**The DirectML KV-cache workaround.** Today `use_kv_cache = false` for every
provider, with the comment that the DirectML GroupQueryAttention decode produces
garbage with a cache. Each token re-embeds and re-splices the whole sequence, so
cost grows with the square of the length.

- The cache becomes the default, and the spliced prefill happens once.
- The stage starts by testing whether the fault still happens with the shipped
  ONNX Runtime (1.22.1), and finding its cause.
- If it does and cannot be fixed, recompute is used only for that provider and
  graph feature, never by model name. It keeps the spliced embeddings and appends
  one row per token, and `TextReply` reports that the cache was not used.
- Each provider is enabled for the cache only after cached and recomputed greedy
  tokens match on a real model.

### Language features and limits

Checked by compiling and running on a 2026.12.1 build: a class implementing two
interfaces, a factory returning `Nil`, `leaving`, default parameters, named
arguments (`temp: 0.7`), `??`. In use in the libraries today: method generics,
function-typed values, enums, `Map`.

- No exceptions: failures are `Nil` plus `GetError()`.
- No destructors: `Close` is explicit, usually in `leaving`.
- No generators or async: streaming is a `HasNext()` / `Next()` object.
- Named arguments do not work on interface or virtual methods, so options are a
  class with setters.
- Generics are erased, so there is no `Open<ImageClassifier>(folder)`.

"Generic" means no per-model API. A new output layout or image processor still
needs a decoder or processor written. Refused by name: encoder-decoder models, KV
types other than FP32 and FP16, three-dimensional position ids, ONNX exports with
other inputs than those above. A folder that is not ONNX is not converted. Speech
is a later release.

## 3. Model management

Library calls and one example. A command-line tool comes later.

### What exists (`ai_hub.obs`, verified by reading it)

It does: a cache in `huggingface_hub`'s layout (`OBJECK_HUB_CACHE`, default
`~/.objeck/hub`); resolving a revision to a commit and downloading every file
from that commit; streaming to disk; checking size plus SHA-256 (large files) or
git blob hash (small ones); offline mode, falling back to Python's cache,
read-only; a token that is dropped on cross-origin redirects; `HF_ENDPOINT`.

It does not: list, verify or remove cached models, or record the hashes it
checked. Also:

- A cached file is trusted if its **size** matches; hashes are checked only at
  download. Offline, only existence is checked.
- `refs/<revision>` is written **before** the files download, so a failed update
  leaves offline use pointing at an incomplete snapshot.
- Against an `http://` endpoint the token is sent in clear text.
- The temporary file name is fixed (`<file>.download`), so two processes fetching
  one model collide.
- The hashes come from the same endpoint as the files, so a bad mirror can serve
  a consistent lie. Pinning in the project is the answer.

### Naming and fetching

A model is a **local folder** or a **hub repository plus revision**. The two are
not guessed apart from a string: a program passes a folder to a task class, or
asks the store for a name its lock file defines.

```objeck
use API.LocalModels, API.Onnx;

store := ModelStore->New("models.lock.json");
folder := store->Fetch("chat", OnnxRuntime->GetDefaultProvider());
if(folder = Nil) {
  store->GetError()->ErrorLine();
  return;
};
generator := TextGenerator->New(folder);
```

Only the store uses `HubClient`. Task classes take a folder and never open a
socket.

### What the folder must describe

Task, graph files, input preparation (tokenizer and template, or image
processing), output meaning (labels, decoder), stop and sampling rules. Hugging
Face files are read first; `objeck_model.json` fills gaps and overrides.
Per-project settings go in the description file named by the lock entry, not into
the shared cache.

### Pinning: `models.lock.json`

One file, committed to the project, holding what was asked for and what it
resolved to. No model bytes go in the repository.

```json
{
  "version": 1,
  "models": {
    "chat": {
      "repo": "microsoft/Phi-3-mini-4k-instruct-onnx",
      "revision": "main",
      "commit": "<40 hex>",
      "license": "<as the Hub reports it>",
      "variants": {
        "dml": { "root": "directml/directml-int4-awq-block-128",
                 "files": [ { "path": "model.onnx", "size": 0, "sha256": "<64 hex>" } ] }
      }
    },
    "faces": { "folder": "models/buffalo_l", "description": "faces.model.json" }
  }
}
```

- `Add` resolves a revision, downloads, and writes commit, sizes and a locally
  computed SHA-256 of **every** file, external weights included.
- `Fetch` downloads only what is locked and refuses any file that differs,
  whatever endpoint served it.
- `Update` is the only thing that moves a commit.

### Cache: list, verify, remove

Each snapshot gets a manifest (path, size, SHA-256) written after its files pass,
kept beside the snapshots so the Hugging Face layout is unchanged.

```objeck
cache := ModelCache->New();
each(entry in cache->List()) {
  repo := entry->GetRepo();
  commit := entry->GetCommit();
  bytes := entry->GetBytes();
  license := entry->GetLicense();
  "{$repo} {$commit} {$bytes} {$license}"->PrintLine();
};
cache->Verify("org/name", commit);   # re-hashes against the manifest
cache->Remove("org/name", commit);   # frees the space
```

A snapshot cached before this release has no manifest and reports "unverified"
until re-fetched or matched against a lock file. `Remove` deletes only snapshots
with an Objeck manifest, never Python's cache. A ref moves only after its
snapshot is complete.

### Choosing a variant for the hardware

| Provider | Shipped on | Variant |
|---|---|---|
| `cpu` | everywhere | CPU export; the only choice on Linux |
| `dml` | Windows x64 | DirectML export |
| `cuda` | nowhere; needs the user's own runtime | CUDA export |
| `qnn` | Windows ARM64 | QNN-specific export |
| `coreml` | macOS | CPU export |

Variants are listed in the lock entry. `Fetch` takes the one for the provider
asked for, else `cpu` if listed, and says which (`GetVariant()`); with neither it
fails. It never infers one from file names. The shipped runtimes differ (1.22.1
Windows x64, 1.19.0 Linux, 1.30.0 macOS), so support is claimed per platform,
from a test.

### Licences: recorded and shown, not enforced

The lock entry and the manifest record the licence the Hub reports, and `List`
shows it. Nothing is accepted on the user's behalf: a gated repository still needs
the user's own acceptance and token. Objeck ships no model. The repo states no
licence for the models in `docs/MODELS.md`; the docs should, after checking each
publisher. InsightFace's `buffalo_l` weights are for non-commercial research;
Ultralytics YOLO is understood to carry AGPL terms (confirm).

### Offline and air-gapped

Run `Fetch` on a connected machine, copy the cache folder and lock file, set
`OBJECK_HUB_OFFLINE=1`. `Fetch` then verifies against the lock and opens no
socket. Local `folder` entries need no cache.

### Later

Pruning by lock files, export and import archives, resumed and parallel
downloads, the command-line tool.

## 4. What stays native

| Stays native | Why |
|---|---|
| ONNX Runtime calls | it is a C++ library |
| generation loop, KV cache, sampling | cost, below |
| image-embedding splice | size of the features |
| image decode, resize, warp, tiling | OpenCV and Pillow-exact kernels |
| face alignment (`estimateAffinePartial2D`, warp with reflected border) | a hand-written fit would give different embeddings |

**The KV cache cannot cross into Objeck.** `Session->Run` carries every tensor as
`Float[]`, 8 bytes a value. A Phi-3 Mini cache is 32 x 2 x 32 x 96 = 196,608
values per token position, so at 1,000 tokens each step would move about 1.5 GB
each way. `BoundSession` avoids the copy but does not support DirectML.

So the Phi-3 loop becomes a generic generator: create (graphs, KV dimensions,
sampling settings), start (ids, and images with their positions), next (one token
id), close. One crossing per token gives streaming and stop strings in Objeck. It
adds top-k, top-p, repetition penalty and a seed to `phi3_sampling.h`, which has
model-free unit tests, and passes `position_ids` and `use_cache_branch` only when
the graph declares them.

**One native fix is needed for parity.** `API.OpenCV.Image->Load` decodes with
`IMREAD_UNCHANGED`; every per-family path uses `IMREAD_COLOR`. Grayscale, alpha,
16-bit and EXIF-rotated images would differ. Add a color load.

### Moving preprocessing and decoding out of C++: how to decide

Run old and new on the same original file bytes (the `ab_resnet.obs` method):

1. **Input tensor:** the same pipeline settings give a maximum difference of 0
   (1e-6 for float rounding).
2. **Output:** same top-1 and score within 1e-5; same boxes within 1 px; face
   embeddings at cosine 0.9999 or better; identical segmentation mask.
3. **Time:** end to end, on CPU and the platform's accelerator, median of 50.

Keep a step native if a difference cannot be explained and removed, or if the
whole call is more than 10% slower. Likely candidates: NMS, DeepLab's per-pixel
argmax, OpenPose's heatmaps (21 classes at 513 x 513 is 5.5 million values). A
helper kept native takes tensors and is named for the operation (`Nms`,
`ArgMax`), never for a model. Vision-language is judged against the publisher,
not the old class.

## 5. The deprecated classes

| Deprecated | Replacement | Marked in stage |
|---|---|---|
| `Phi3Session`, `Phi3Result` | `TextGenerator`, `TextStream`, `TextReply` | 6 |
| `Phi3Tokenizer` | `TextTokenizer` (metaspace BPE) | 6 |
| `Phi3VisionSession` | `TextGenerator` with `ChatPrompt->AddImage` | 10 |
| `ResNetSession` | `ImageClassifier` | 7 |
| `YoloSession` | `ObjectDetector` | 8 |
| `FaceSession` | `FaceDetector`, `FaceEmbedder` | 9 |
| `DeepLabSession` | `ImageSegmenter` | 11 |
| `OpenPoseSession` | `PoseEstimator` | 11 |

- A class is marked (a doc comment beginning `Deprecated: ...`, naming the
  replacement) in the change that ships its replacement. Their result classes are
  marked with them.
- In 2026.12.1 they keep their native implementations and results. Only the two
  tokenizer defects are fixed.
- Not wrappers: a wrapper would change preprocessing and results.
- **Next release: removed**, with their native entry points, each after its
  replacement matches it on a real model (`Phi3VisionSession`'s bar is the
  publisher's pipeline). `YoloDetector` is removed in the same change.

Release note, with a before-and-after snippet per row: "The model-specific
classes are deprecated. They work in 2026.12.1 and are removed in the next
release. `TextClassifier` and `BertEmbedder` moved to `API.LocalModels`."

## 6. Stages

All ship in 2026.12.1. Nothing is cut: a late stage holds the release. Each
lands on `master` alone.

| # | Plan | Stage | Contents | Needs |
|---|---|---|---|---|
| 0 | A | Fixes | two tokenizer defects; four cache defects | |
| 1 | C | New library | `local_models`, `TextClassifier` and `BertEmbedder` moved, `nlp_onnx` removed, aliases | |
| 2 | C | Model management | manifest, lock file, list, verify, remove, one example | 0, 1 |
| 3 | E | Tokenizers | `TextTokenizer`, both BPE styles, NFC and class tables | 1 |
| 4 | E | Templates, core | lexer, parser, expressions, `if`/`for`/`set`, whitespace rules, `raise_exception`, limits, goldens. Enough for Phi-3 | 1 |
| 5 | E | Templates, full | `tojson` and the ordered map, `namespace`, macros, slices, methods, other filters and tests. Needed for Qwen2.5 | 4 |
| 6 | E | Text generation | native generator, `TextGenerator`, streaming | 3, 5 |
| 7 | F | Image input | color load, resampling, `ImagePreprocessor`, `ImageClassifier`, `ImageEmbedder` | 1 |
| 8 | F | Detection | decoder interface, `yolo-v8`, `ObjectDetector`, `ModelDetector` | 7 |
| 9 | F | Faces | `scrfd` decoder, alignment, `FaceDetector`, `FaceEmbedder` | 8 |
| 10 | F2 | Vision-language | three graphs, `phi3v` and `idefics3`, splice, KV cache | 6, 7 |
| 11 | G | Segmentation, pose | `ImageSegmenter`, `PoseEstimator` | 7 |

The local `AiModel` adapter and streaming on `AiModel` are stages of the AI API
design. Stages 3 to 6 and 7 to 9 can run side by side; the interpreter and the
vision-language stage carry the most risk, so their tests are written first.

Later releases: removing the old classes, local Whisper. There is no in-process
speech-to-text today (only `API.OpenAI.Audio.Transcription` and
`API.Ollama.Audio->Transcribe`); a local one needs audio features and an
encoder-decoder loop, which this generator does not cover.

### Done means, for every stage

- Code and tests; changed `.obl` files rebuilt and committed; `build_libs.sh` and
  `configobjk.ini`; a new source file added to the five lists
  `tools/cicd/check_doc_lists.py` checks.
- A release note in `CHANGELOG.md`; `docs/libraries/local_models.md` (new in
  stage 1); `programs/regression/TESTS.md`.
- Generated files regenerated: `docs/web`, `docs/readme.{html,txt}`,
  `readme.json(.in)`, both `objk_apis.json`, the playground's `libmap_data.json`.
- Every example and document the change affects is updated, and `git grep` for a
  replaced name finds only the deprecated class, its parity tests, dated design
  records and changelog history.

### Places per stage

| Stage | Besides the above |
|---|---|
| 0 | `docs/libraries/{ai_hub,phi3}.md` |
| 1 | code: `nlp_onnx.obs` (moved), `rag_adapters.obs`, comments in `nlp.obs` and `ai_hub.obs`. Tests: `nlp_onnx_{embedder,layers,text_classifier}`, `lib_alias_vision` and its expected output, `rag_adapters_ollama_test`, `onnx_tiny_bert_model`, `data/bert/{gen_tiny_bert.py,gen_tiny_classifier.py,bpe_parity.txt}`. Build and tools: `ci-build.yml`, `gen_api_docs.sh`, `gen_json.{sh,cmd}`, `code_doc64.{in,cmd}`, `guides_to_html.py`, `format_corpus.py`, `tools/hpc/alderaan/bench/{scaling.py,workloads/onnx_infer.obs}`, `programs/web-playground` (`config.py`, `libmap.py`, README). Docs: `docs/{AI,MODELS,README,architecture,cli_options,hpc_alderaan,ML_API_CONVENTIONS}.md`, `docs/ai_sections/rag.md`, `docs/libraries/{README,nlp,rag,ai_hub}.md`, `core/lib/README.md`, `core/compiler/lib_src/README.md`, `core/lib/onnx/MODELS.md`, `programs/TESTING.md`, `examples/ml/vector_search.obs`; a "moved" note on `ML_BERT_DESIGN.md` and `AI_FOUNDATION_DESIGN.md` |
| 2 | new `examples/libraries/model_store.obs`, `examples/libraries/{README.md,ai_hub.obs}`, `docs/libraries/ai_hub.md`, `docs/MODELS.md` (lock files, licences) |
| 3 to 5 | `docs/libraries/local_models.md` (tokenizers, what templates run), `docs/libraries/nlp.md` |
| 6 | `examples/libraries/phi3.obs`, `demo_phi3_{explain,haiku,list,math}`, `docs/libraries/phi3.md`, `docs/{AI,MODELS,EXAMPLES}.md`, `core/lib/onnx/{README,MODELS}.md`, root `README.md` |
| 7 | `demo_resnet`, `demo0`, `demo_one`, `docs/libraries/{onnx,opencv}.md`, `docs/ai_sections/{onnx_gpu,telemetry}.md`, `programs/tests/onnx_gpu` |
| 8 | `demo_yolo`, `query_vision.obs`, `query_source_vision` and its `EXTRA_LIBS`, `docs/QUERY_DESIGN.md`, `docs/libraries/onnx.md` |
| 9 | `examples/libraries/face_recognition.obs`, `demo_face`, `face_example`, `docs/libraries/face_recognition.md`, a new face check beside `test_face_detect.obs` in `ci-build.yml` |
| 10 | `demo_phi3v_{colors,count,describe,detail}`, the Phi-3 Vision text in the stage 6 docs |
| 11 | `demo_openpose`, the rest of `demo0` and `demo_one`, `docs/libraries/onnx.md` |

The demos are under `programs/frameworks/opencv_onnx`. Tests that exercise the
old classes (`onnx_failed_session`, `onnx_generic_run`, `onnx_iobinding`,
`test_all`, the `ab_*` comparisons) keep them until removal.

## 7. Testing

### Without large downloads

Follow the existing pattern: tiny ONNX models with closed-form weights, made by a
committed script (`programs/regression/data/bert/gen_tiny_bert.py` needs only
the Python `onnx` package), and `SKIP_ALLOWED` where `libobjk_onnx` is not
deployed.

| Stage | Test |
|---|---|
| 0, 2 | extend `ai_hub_client.obs` (two in-process servers): interrupted update, altered cached file, lock mismatch, offline, remove guard |
| 1 | the moved tests pass unchanged apart from names; `@local_models`, `@vision` and `@rag` each link |
| 3 | synthetic `tokenizer.json` files, both styles and both `merges` forms, decomposed accents, against ids recorded from Hugging Face `tokenizers` |
| 4, 5 | template goldens, below |
| 6 | a tiny decoder with KV inputs whose next token is computable by hand; with and without `position_ids` and `use_cache_branch`; FP16 and FP32; stop ids and strings; split UTF-8 in a stream; refusals |
| 7 | generated images and a tiny classifier; tensors against recorded Pillow and OpenCV values |
| 8, 9 | tiny models emitting fixed boxes, scores and landmarks: decoding, NMS, mapping back to pixels |
| 10 | below |
| 11 | tiny models emitting known masks and heatmaps |

Each decoder and processor is also given wrong-shaped input, so a test can fail.

**Template goldens.** A committed script renders each case with Python `jinja2`
(3.1.6 or later) set up as `transformers` sets it up, with a fixed date, and
writes template, context and expected output **or expected error** to
`programs/regression/data/chat_templates/`. The Objeck test compares character
for character and needs no Python. Cases: each construct in small templates of
our own; each refusal and limit (ours alone, not from `jinja2`); real templates
over conversations with and without a system message, several turns, both
generation-prompt settings, tools, non-BMP text, and ones the template rejects.
Only templates whose licence allows redistribution are committed (Phi, Qwen,
SmolVLM; confirm each). Llama and Gemma goldens are generated locally from a
downloaded folder (question 4). A real model is called supported only when its
rendered **ids** match `apply_chat_template`.

**Tiny vision-language models.** A script builds two, one per processor style:
a vision graph whose feature rows are the means of image regions, an embedding
graph that looks ids up in a small table, and a decoder over `inputs_embeds` with
KV inputs whose next token depends on which rows sit where. Tile size and counts
come from their `preprocessor_config.json`, so images are a few pixels. Checked:
the splice position; cached and recomputed tokens equal; row count and hidden
size mismatches refused; FP16 and FP32 both ways; an image to a text-only folder;
pixel tensors and token runs against recorded processor values.

### Proof on real models

The maintainer has approved downloads; none has been made for this design. Real
checks live under `programs/tests/`, not in the regression suite. "Not stated"
means the repo gives no figure.

Already on the maintainer's machine, outside the repo: Phi-3 mini 4k CPU INT4 and
DirectML INT4 folders, Qwen2.5 0.5B Instruct Q4 (`model_q4.onnx`, 786 MB), and
in the hub cache distilbert SST-2.

| Stage | Files | Source | Size |
|---|---|---|---|
| 6 | none to download: Phi-3 mini (both), Qwen2.5 0.5B | | |
| 7 | `resnet34-v1-7.onnx` (labels are in the repo) | ONNX Model Zoo | not stated |
| 8 | `yolo11n.pt`, exported to `yolo11n.onnx` | Ultralytics | not stated |
| 9 | `buffalo_l.zip`, for `det_10g.onnx` and `w600k_r50.onnx`; a test photograph | github.com/deepinsight/insightface release v0.7; upload.wikimedia.org | about 17 MB and 174 MB unpacked |
| 10 | `directml-int4-rtn-block-32/`: `phi-3-v-128k-instruct-vision.onnx`, `...-text-embedding.onnx`, `model.onnx`, each with `.data`; tokenizer and config files | huggingface.co/microsoft/Phi-3-vision-128k-instruct-onnx-directml | about 2.5 GB (vision 270 MB, embedding 188 MB, decoder 2.0 GB) |
| 10, CPU and Linux | the CPU export | huggingface.co/microsoft/Phi-3-vision-128k-instruct-onnx-cpu (not in the repo) | not stated |
| 10, second model | `onnx/{vision_encoder,embed_tokens,decoder_model_merged}.onnx`, `config.json`, preprocessor, processor, tokenizer and template files (names to confirm) | huggingface.co/HuggingFaceTB/SmolVLM-256M-Instruct (not in the repo) | not stated; my estimate from 256M parameters is about 1 GB at FP32 |
| 11 | `deeplabv3.onnx`, `openpose.onnx` | ONNX Model Zoo; CMU OpenPose | not stated |
| fixtures, parity | `jinja2`, `torch`, `torchvision`, `ultralytics`, `onnxruntime-genai` | PyPI | not stated |

`transformers` 5.23, `tokenizers` 0.23, `onnxruntime` 1.31, Pillow and `onnx`
are already installed.

**Why two vision-language models.** Phi-3 Vision and SmolVLM differ in tiling
(336 px crops against 512 px tiles with row and column markers), in how the
template names a picture, in hidden size and in graph naming. Both passing with
no per-model code outside the two processors is the evidence. Each is checked by
comparing input ids and the first greedy tokens with a reference run of the same
files: `onnxruntime-genai` for Phi-3 Vision (which avoids running the
publisher's remote Python code), `transformers` or `onnxruntime` for SmolVLM.

## 8. Questions

### Decided (2026-12-24)

Run each model's own template script. One new library for the local classes.
Remove the old classes in the next release. Everything ships in 2026.12.1.
Vision-language is in. Licences are recorded and shown, not enforced. Model
management is library calls and one example. Downloads are approved.

### Open

1. **Tools for local models.** Templates can render tool declarations, but
   reading a model's tool calls back is not designed, and is in no stage.
   Recommendation: pass no tools in 2026.12.1; the local `AiModel` adapter
   answers a request with tools as unsupported.
2. **The AI API's library name.** It proposes a new library `ai`, but `ai.obl`
   already exists (`System.AI`, search and game algorithms). Recommendation:
   rename the new one before its stage starts, for example `ai_api`. Its local
   adapter should link `local_models`, not `nlp_onnx`.
3. **If the DirectML cache fault still happens,** is recompute acceptable for the
   release? Recommendation: yes, reported in the reply.
4. **Llama and Gemma template text in the repository?** Recommendation: no;
   generate their goldens locally.
5. **Phi-3 Vision answers will differ from `Phi3VisionSession`** if the
   publisher's resize differs. Recommendation: follow the publisher, and say so
   in the release note.
