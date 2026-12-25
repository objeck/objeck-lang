# Model servers over HTTP

**In plain words:** A model runs as a service on some computer; you send it numbers and it sends its predictions back. New to Objeck? [Start here](../GETTING_STARTED.md).

Use a model that is served somewhere else: send it numbers, get numbers back. It speaks the KServe v2 protocol (NVIDIA Triton, KServe, OpenVINO Model Server, Seldon) and TensorFlow Serving's REST API, so a model trained in any framework can be called without a native binding.

| | |
|---|---|
| `use` | `API.Inference`, `API.Models` |
| Compile with | `-lib models,net,json,cipher,gen_collect,inference` |
| Needs | a running model server; the repository has a [mock one](../../tools/cicd/mock_inference_server.py) to try |

## Example

Send one row of three numbers to a model. The program is [`inference.obs`](../../programs/examples/libraries/inference.obs):

```ruby
use API.Inference, API.Models, Collection;

class CallServer {
  function : Main(args : String[]) ~ Nil {
    # where the server is and which model to ask; the defaults match the mock
    url := "http://localhost:8000";
    name := "test_model";
    if(args->Size() > 0) {
      url := args[0];
    };
    if(args->Size() > 1) {
      name := args[1];
    };

    # KServe v2 by default; Triton and OpenVINO Model Server speak it too
    client := Client->New(url);
    # a tensor is a name, a shape and the values: here one row of three numbers
    input := Tensor->New("x", [1, 3], [1.0, 2.0, 3.0]);

    # send it and get the model's output tensors back, or Nil
    outputs := client->Predict(name, input);
    if(outputs = Nil) {
      "no prediction: {$(EndPoint->GetLastError())}"->PrintLine();
      return;
    };

    # each output carries its name and its values
    each(i : outputs) {
      output := outputs->Get(i);
      values := output->GetFloats();
      line := "{$(output->GetName())}:";
      each(j : values) {
        line += " {$(values[j]):.1}";
      };
      line->PrintLine();
    };
  }
}
```

Start the mock server from a checkout of the repository; it serves a model called `test_model` that doubles its input:

```text
$ python tools/cicd/mock_inference_server.py --port 8000
```

Then, in a second terminal:

```text
$ obc -src inference.obs -lib models,net,json,cipher,gen_collect,inference
$ obr inference.obe
x_out: 2.0 4.0 6.0
```

With no server listening, the program prints:

```text
no prediction: empty response body, HTTP 0
```

For your own server, pass its address and the model's name: `obr inference.obe http://myhost:8000 resnet50`.

How it works:

- A `Tensor` is a name, a shape and the values. The shape is checked against the number of values before anything is sent.
- `Predict` returns the output tensors, or `Nil` with the reason in `EndPoint->GetLastError()`.

## Check that the model is ready

```ruby
use API.Inference, API.Models;

class Describe {
  function : Main(args : String[]) ~ Nil {
    client := Client->New("http://localhost:8000");

    # is the model loaded and ready for requests?
    ready := client->IsReady("test_model");
    "ready: {$ready}"->PrintLine();

    # what does it take and return? (not every server says)
    info := client->Metadata("test_model");
    if(info = Nil) {
      "no metadata: {$(EndPoint->GetLastError())}"->PrintLine();
      return;
    };
    info->ToString()->PrintLine();
  }
}
```

```text
$ obc -src meta.obs -lib models,net,json,cipher,gen_collect,inference
$ obr meta.obe
ready: true
test_model (onnxruntime_onnx): 1 input(s), 1 output(s)
```

## Talk to TensorFlow Serving

```ruby
use API.Inference, API.Models, Collection;

class TensorFlow {
  function : Main(args : String[]) ~ Nil {
    # TensorFlow Serving has its own protocol: name it, and the port differs
    client := Client->New("http://localhost:8000", Client->Protocol->TF_SERVING);
    input := Tensor->New("x", [1, 3], [1.0, 2.0, 3.0]);

    outputs := client->Predict("test_model", input);
    if(outputs = Nil) {
      "no prediction: {$(EndPoint->GetLastError())}"->PrintLine();
      return;
    };
    each(i : outputs) {
      outputs->Get(i)->ToString()->PrintLine();
    };
  }
}
```

```text
$ obc -src tf.obs -lib models,net,json,cipher,gen_collect,inference
$ obr tf.obe
x_out: FP32[1,3], 3 element(s)
```

TensorFlow Serving usually listens on port 8501; the mock answers both protocols on one port.

## Main classes

| Class | What you do with it |
|---|---|
| `Client` | `Predict`, `IsReady`, `Metadata`; choose the protocol when you create it |
| `Tensor` (`API.Models`) | pack inputs and read outputs: `GetName`, `GetShape`, `GetFloats` |
| `ModelMetadata` | read a model's inputs and outputs |
| `EndPoint` | `GetLastError` |

## More

- [AI guide: remote inference servers](../AI.md#remote-inference-servers)
- To run a model in your own process instead: ONNX (`-lib onnx`)
- [API reference: `Client`](https://www.objeck.org/api/latest/api.inference-client.html)
- Source: [`inference.obs`](../../core/compiler/lib_src/inference.obs), [`models.obs`](../../core/compiler/lib_src/models.obs)
