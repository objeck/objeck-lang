# ONNX models

**In plain words:** ONNX is a file format for trained models. This opens such a file and runs it on your computer. New to Objeck? [Start here](../GETTING_STARTED.md).

Run a trained model on your own machine: feed any ONNX file its inputs and read its outputs. For pictures, faces and text, [`local_models`](local_models.md) does the preparing and reading for you. The library wraps [ONNX Runtime](https://onnxruntime.ai/), using a GPU or NPU where the platform offers one.

| | |
|---|---|
| `use` | `API.Onnx`, plus `API.Models` for `Tensor` |
| Compile with | `-lib models,opencv,cipher,json,onnx` |
| Needs | an `.onnx` model; the example uses a tiny one from this repository |

## Example

Open a model, ask what it takes and returns, and run it once. The program is [`onnx.obs`](../../programs/examples/libraries/onnx.obs):

```ruby
use API.Onnx, API.Models, Collection;

class OnnxExample {
  function : Main(args : String[]) ~ Nil {
    # a model to try without downloading anything
    model := "../../regression/data/bert/tiny_bert.onnx";
    if(args->Size() > 0) {
      model := args[0];
    };

    # a session that does not open says why on standard error
    session := Session->New(model);
    if(<>session->IsOpen()) {
      "could not open {$model}"->ErrorLine();
      return;
    };
    # release the model on every path out of this method
    leaving { session->Close(); };

    # the model describes itself: names, element types and shapes (-1 = any size)
    session->GetModelInfo()->ToString()->PrintLine();

    # one named tensor per model input: a batch of 1 sentence of 4 tokens
    inputs := Vector->New()<Tensor>;
    inputs->AddBack(Tensor->New("input_ids", [1, 4], [2, 5, 6, 3]));
    # 1 = a real token, not padding
    inputs->AddBack(Tensor->New("attention_mask", [1, 4], [1, 1, 1, 1]));
    # 0 = every token belongs to the first sentence
    inputs->AddBack(Tensor->New("token_type_ids", [1, 4], [0, 0, 0, 0]));

    outputs := session->Run(inputs);
    if(outputs = Nil) {
      "the run failed"->ErrorLine();
      return;
    };

    # each output comes back as a named tensor; print its shape for this input
    "run on one sentence of 4 tokens:"->PrintLine();
    each(i : outputs->Size()) {
      tensor := outputs->Get(i);
      shape := tensor->GetShape();
      text := "  {$(tensor->GetName())}:";
      each(d : shape) {
        text += " {$(shape[d])}";
      };
      text->PrintLine();
    };
  }
}
```

```text
$ cd programs/examples/libraries
$ obc -src onnx.obs -lib models,opencv,cipher,json,onnx
$ obr onnx.obe
inputs:
  input_ids: INT64[-1,-1]
  attention_mask: INT64[-1,-1]
  token_type_ids: INT64[-1,-1]
outputs:
  last_hidden_state: FP32[-1,-1,8]
  pooler_output: FP32[-1,8]
run on one sentence of 4 tokens:
  last_hidden_state: 1 4 8
  pooler_output: 1 8
```

The `-1` sizes in the model's description become real ones when it runs: 1 sentence, 4 tokens, 8 numbers per token. ONNX Runtime may also print warnings on standard error about where it placed the work.

How it works:

- `Session->New` loads any ONNX file. Always check `IsOpen`; the reason for a failure is written to standard error.
- `GetModelInfo` tells you the input names, types and shapes, which is what you need to build the `Tensor`s.
- `Run` takes a list of named tensors and returns one for every model output.

## Choose where the model runs

A session uses the platform's accelerator unless the `ep` setting names another. This lists what is there and asks for the CPU:

```ruby
use API.Onnx, Collection;

class Providers {
  function : Main(args : String[]) ~ Nil {
    # the provider a session gets when it names none, and all that can be named
    "default: {$(OnnxRuntime->GetDefaultProvider())}"->PrintLine();
    names := OnnxRuntime->GetProviders();
    each(i : names) {
      "  has {$(names[i])}"->PrintLine();
    };

    # "ep" picks one per session; a provider that is missing is refused
    config := Map->New()<String, String>;
    config->Insert("ep", "cpu");
    session := Session->New("tiny_bert.onnx", config);
    "opened on the CPU: {$(session->IsOpen())}"->PrintLine();
    session->Close();
  }
}
```

With `tiny_bert.onnx` copied beside it, on Windows x64:

```text
$ obc -src providers.obs -lib models,opencv,cipher,json,onnx
$ obr providers.obe
default: dml
  has DmlExecutionProvider
  has CPUExecutionProvider
opened on the CPU: true
```

The names are `cpu`, `cuda`, `dml`, `qnn`, `vitisai` and `coreml`. See [choosing the provider](../../core/lib/onnx/README.md#choosing-the-provider) for what each platform ships.

## Use a ready-made vision or language session

For pictures, faces and text there is no need to build tensors: [`API.LocalModels`](local_models.md) opens a model folder, prepares the input as the folder says and reads the answer, with `ImageClassifier`, `ImageEmbedder`, `ObjectDetector`, `FaceDetector`, `FaceEmbedder`, `ImageSegmenter`, `PoseEstimator` and `TextGenerator`. The session classes below are tied to one family of models each.

| Class | Model | What you get |
|---|---|---|
| `YoloSession` | YOLO v8 and later | deprecated: use [`ObjectDetector`](local_models.md#pictures-classification-detection-and-faces) |
| `ResNetSession` | ResNet | deprecated: use [`ImageClassifier`](local_models.md#pictures-classification-detection-and-faces) |
| `DeepLabSession` | DeepLabV3 | deprecated: use [`ImageSegmenter`](local_models.md#pictures-segmentation-and-pose) |
| `OpenPoseSession` | OpenPose | deprecated: use [`PoseEstimator`](local_models.md#pictures-segmentation-and-pose) |
| `FaceSession` | SCRFD and ArcFace | deprecated: use [`FaceDetector` and `FaceEmbedder`](face_recognition.md) |
| `TokenGenerator` | any text decoder with a KV cache | token ids, one at a time; `TextGenerator` of [`local_models`](local_models.md#text-generation) does the text |
| `Phi3Session` | Phi-3 Mini | deprecated: use [`TextGenerator`](phi3.md) |
| `Phi3VisionSession` | Phi-3 Vision | deprecated: use [`TextGenerator`](local_models.md#pictures-in-a-conversation) |
| `FeatureRows` | a vision graph | its output, kept in the native library for a `TokenGenerator` |

`TokenGenerator->Start(ids, features, positions)` writes the features over the embeddings at `positions`. An embedding graph that takes them itself (an `image_features` input) places them at its image token, so the ids at exactly those positions have to be that token. `Start` checks that each feature row ends at its own position, running the graph again with other numbers, and fails otherwise. A graph that changes the rows on the way costs one run more for each doubling of their number.

The deprecated classes still work in 2026.12.1 and are removed in the release after. [Moving from the `API.Onnx` classes](local_models.md#moving-from-the-apionnx-classes) lists what replaces each call, and why the numbers differ a little.

## Audio input

`AudioInput` decodes a WAV file, or raw PCM, to one channel at 16 kHz and holds it in the native library, so a long recording never becomes a large `Float[]`. `Features` gives the input of a Whisper encoder for one 30 second window: the log-mel features, computed as Hugging Face's extractor computes them.

```ruby
use API.Onnx, System.IO.Filesystem;

class Hear {
  function : Main(args : String[]) ~ Nil {
    audio := AudioInput->New(FileReader->ReadBinaryFile(args[0]));
    if(<>audio->IsOpen()) {
      audio->GetError()->ErrorLine();
      return;
    };
    leaving { audio->Close(); };

    "{$(audio->GetDurationMs())} ms at {$(audio->GetSampleRate())} Hz"->PrintLine();
    features := audio->Features(0, 80);   # [1,80,3000], named input_features
    if(features <> Nil) {
      "{$(features->GetCount())} features"->PrintLine();
    };
  }
}
```

WAV files of 8, 16, 24 and 32 bit integer and 32 and 64 bit floating point samples are read, of up to 32 channels, 1000 to 384000 Hz and 4 hours; MP3 and compressed WAV formats are not. Channels are averaged, and another rate is resampled as `torchaudio.functional.resample` does it. A window starts at any sample below `GetSampleCount` and is silence past the end. [What is restated, and how closely](../DESIGN_SPEECH.md#built-s3-audio-input-and-whisper-rules).

`TokenGenerator->SetWhisperRules` applies a Whisper decoder's suppressed tokens and timestamp rules, with the ids of the folder's `generation_config.json`, before each token is chosen. There is no speech recognition yet: the generator does not feed an encoder's values to a decoder.

## Main classes

| Class | What you do with it |
|---|---|
| `Session` | `Run` any model on named tensors; `GetModelInfo`, `IsOpen`, `Close` |
| `Tensor` (`API.Models`) | build inputs; `GetName`, `GetShape`, `GetFloats`, `GetInts` |
| `ModelInfo` | `GetInputNames`, `GetOutputNames`, `GetInputs`, `GetOutputs` |
| `OnnxRuntime` | `GetProviders`, `GetDefaultProvider`, `HasProvider` |
| `AudioInput` | decode WAV or PCM; `Features` of a 30 second window |
| `VoiceGenerator`, `VoiceAudio` | a speech model's two graphs: token ids and a voice in, PCM out; `VoiceSynthesizer` of [`local_models`](local_models.md#speech-output) does the text |
| `YoloSession` and the other sessions above | `Inference` on image bytes, or `Generate` text |

## More

- [ONNX library notes](../../core/lib/onnx/README.md): providers, building, keeping tensors on the GPU
- [Models and where to get them](../MODELS.md#onnx-models)
- Longer programs: [`programs/frameworks/opencv_onnx/`](../../programs/frameworks/opencv_onnx/)
- [API reference: `Session`](https://www.objeck.org/api/latest/api.onnx-session.html)
- Source: [`onnx.obs`](../../core/compiler/lib_src/onnx.obs)
