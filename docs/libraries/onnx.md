# ONNX models

**In plain words:** ONNX is a file format for trained models. This opens such a file and runs it on your computer. New to Objeck? [Start here](../GETTING_STARTED.md).

Run a trained model on your own machine: detect objects, classify pictures, recognise faces, answer questions, or feed any other ONNX file its inputs and read its outputs. The library wraps [ONNX Runtime](https://onnxruntime.ai/), using a GPU or NPU where the platform offers one.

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

For common kinds of model there is no need to build tensors: the session class does the preparation and reads the answer.

| Class | Model | What you get |
|---|---|---|
| `YoloSession` | YOLO v8 and later | the objects in a picture, with boxes |
| `ResNetSession` | ResNet | what the picture is of |
| `DeepLabSession` | DeepLabV3 | a label for every pixel |
| `OpenPoseSession` | OpenPose | where the joints of a body are |
| `FaceSession` | SCRFD and ArcFace | [faces, and whose they are](face_recognition.md) |
| `TokenGenerator` | any text decoder with a KV cache | token ids, one at a time; `TextGenerator` of [`local_models`](local_models.md#text-generation) does the text |
| `Phi3Session` | Phi-3 Mini | deprecated: use [`TextGenerator`](phi3.md) |
| `Phi3VisionSession` | Phi-3 Vision | a description of a picture |

Object detection looks like this:

```ruby
use API.Onnx, API.OpenCV;

class Detect {
  function : Main(args : String[]) ~ Nil {
    # your YOLO model and the class names it was trained on, in order
    session := YoloSession->New("yolo11n.onnx");
    if(<>session->IsOpen()) {
      "could not open the model"->ErrorLine();
      return;
    };
    leaving { session->Close(); };
    labels := ["person", "bicycle", "car"];

    photo := Image->Load("street.jpg");
    if(photo = Nil | photo->IsEmpty()) {
      "could not read street.jpg"->ErrorLine();
      return;
    };

    # 640x640 is the model's input size; 0.5 drops weaker detections
    result := session->Inference(photo->Convert(Image->Format->JPEG), 640, 640, 0.5, labels);
    if(result = Nil) {
      "inference failed"->ErrorLine();
      return;
    };
    each(found in result->GetClassifications()) {
      "{$(found->GetName())}: {$(found->GetConfidence()):.2}"->PrintLine();
    };
  }
}
```

It compiles with this release; running it needs a YOLO model and a photograph, so no output is shown. [Download Models](../MODELS.md#download-models) says how to get the model.

## Main classes

| Class | What you do with it |
|---|---|
| `Session` | `Run` any model on named tensors; `GetModelInfo`, `IsOpen`, `Close` |
| `Tensor` (`API.Models`) | build inputs; `GetName`, `GetShape`, `GetFloats`, `GetInts` |
| `ModelInfo` | `GetInputNames`, `GetOutputNames`, `GetInputs`, `GetOutputs` |
| `OnnxRuntime` | `GetProviders`, `GetDefaultProvider`, `HasProvider` |
| `YoloSession` and the other sessions above | `Inference` on image bytes, or `Generate` text |

## More

- [ONNX library notes](../../core/lib/onnx/README.md): providers, building, keeping tensors on the GPU
- [Models and where to get them](../MODELS.md#onnx-models)
- Longer programs: [`programs/frameworks/opencv_onnx/`](../../programs/frameworks/opencv_onnx/)
- [API reference: `YoloSession`](https://www.objeck.org/api/latest/api.onnx-yolosession.html)
- Source: [`onnx.obs`](../../core/compiler/lib_src/onnx.obs)
