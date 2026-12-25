# Phi-3 (a language model on your machine)

**In plain words:** A chat model small enough to run on your own computer. You download the model file once. New to Objeck? [Start here](../GETTING_STARTED.md).

Ask questions and generate text with no API key, no server and nothing leaving your computer. `Phi3Session` runs Microsoft's Phi-3 Mini, a small language model, through ONNX Runtime.

| | |
|---|---|
| `use` | `API.Onnx` |
| Compile with | `-lib models,opencv,cipher,json,onnx` |
| Needs | a Phi-3 Mini ONNX model folder, about 2 GB |

## Get the model

```bash
pip install huggingface_hub
huggingface-cli download microsoft/Phi-3-mini-4k-instruct-onnx --include "directml/directml-int4-awq-block-128/*" --local-dir data/models/phi3
```

The folder to pass to the program is `data/models/phi3/directml/directml-int4-awq-block-128`.

## Example

One question, one answer. The program is [`phi3.obs`](../../programs/examples/libraries/phi3.obs):

```ruby
use API.Onnx, Collection;

class Phi3Example {
  function : Main(args : String[]) ~ Nil {
    if(args->Size() <> 2) {
      "usage: obr phi3.obe <model folder> <question>"->PrintLine();
      return;
    };
    folder := args[0];
    question := args[1];

    # the tokenizer turns text into the numbers the model reads, and back
    tokenizer := Phi3Tokenizer->New("{$folder}/tokenizer.json");
    if(<>tokenizer->IsLoaded()) {
      "could not load the tokenizer"->ErrorLine();
      return;
    };

    # run on the CPU; "dml", "cuda" or "coreml" choose an accelerator
    config := Map->New()<String, String>;
    config->Insert("ep", "cpu");
    session := Phi3Session->New("{$folder}/model.onnx", config);
    if(<>session->IsOpen()) {
      "could not load the model"->ErrorLine();
      return;
    };
    leaving { session->Close(); };

    # the model was trained on this chat layout: the question, then the
    # marker that says the assistant speaks next
    tokens := tokenizer->Encode("<|user|>\n{$question}<|end|>\n<|assistant|>\n");
    # token ids that mean the reply is finished
    stop := [32000, 32001, 32007];

    # at most 128 new tokens; temperature 0 always takes the likeliest one
    result := session->Generate(tokens, 128, 0.0, stop);
    if(result = Nil) {
      "generation failed"->ErrorLine();
      return;
    };

    tokenizer->Decode(result->GetTokens())->PrintLine();
  }
}
```

```text
$ obc -src phi3.obs -lib models,opencv,cipher,json,onnx
$ obr phi3.obe data/models/phi3/directml/directml-int4-awq-block-128 "What is 17 times 23?"
17 times 23 equals 391.

Here is the breakdown of the multiplication:

  17
x 23
-----
  51   (17 x 3)
 34   (17 x 20, shift one position to the left)
-----
 391

So, 17 multiplied by 23 equals 391.
```

This run took about 50 seconds on a 16-core desktop processor, loading included, at about 2 tokens a second.

The program asks for the CPU on purpose. On the Windows x64 machine used for this page, leaving `ep` out (which picks DirectML, the GPU) produced unreadable text with this model. If that happens to you, use `cpu`.

How it works:

- `Phi3Tokenizer` turns the text into token numbers and turns the reply back into text.
- The `<|user|>` and `<|assistant|>` markers are the chat layout the model learned; without them it simply continues your sentence.
- `Generate` stops at a `stop` token or after the given number of tokens.

## Ask several questions

Loading the model is the slow part, so keep one session and reuse it:

```ruby
use API.Onnx, Collection;

class Questions {
  function : Main(args : String[]) ~ Nil {
    folder := args[0];
    tokenizer := Phi3Tokenizer->New("{$folder}/tokenizer.json");
    config := Map->New()<String, String>;
    config->Insert("ep", "cpu");
    session := Phi3Session->New("{$folder}/model.onnx", config);
    if(<>tokenizer->IsLoaded() | <>session->IsOpen()) {
      "could not load the model"->ErrorLine();
      return;
    };
    leaving { session->Close(); };

    # loading takes longest, so keep the session and ask it several things
    Ask(tokenizer, session, "Name three primary colours. Answer in one line.");
    Ask(tokenizer, session, "How many days are in a week? Answer in one short sentence.");
  }

  function : Ask(tokenizer : Phi3Tokenizer, session : Phi3Session, question : String) ~ Nil {
    tokens := tokenizer->Encode("<|user|>\n{$question}<|end|>\n<|assistant|>\n");
    stop := [32000, 32001, 32007];
    # 64 limits the length; raise the temperature above 0 for varied replies
    result := session->Generate(tokens, 64, 0.0, stop);
    if(result <> Nil) {
      "Q: {$question}"->PrintLine();
      "A: {$(tokenizer->Decode(result->GetTokens())->Trim())}"->PrintLine();
    };
  }
}
```

```text
$ obc -src chat.obs -lib models,opencv,cipher,json,onnx
$ obr chat.obe data/models/phi3/directml/directml-int4-awq-block-128
Q: Name three primary colours. Answer in one line.
A: Red, blue, and yellow.
Q: How many days are in a week? Answer in one short sentence.
A: There are 7 days in a week.
```

Each question stands alone: the session keeps no memory of the last one. For a conversation, send the earlier turns again in the prompt.

## Main classes

| Class | What you do with it |
|---|---|
| `Phi3Tokenizer` | `Encode` a prompt, `Decode` the reply; `IsLoaded` |
| `Phi3Session` | `Generate` tokens with a length, a temperature and stop tokens; `IsOpen`, `Close` |
| `Phi3Result` | `GetTokens` |
| `Phi3VisionSession` | ask about a picture, with the Phi-3 Vision model |

## More

- [Models and where to get them](../MODELS.md#onnx-models), and [the other ONNX sessions](onnx.md)
- Longer programs: [`demo_phi3_explain.obs`](../../programs/frameworks/opencv_onnx/demo_phi3_explain.obs) and, for pictures, [`demo_phi3v_describe.obs`](../../programs/frameworks/opencv_onnx/demo_phi3v_describe.obs)
- A bigger model without the download steps: [Ollama](ollama.md)
- [API reference: `Phi3Session`](https://www.objeck.org/api/latest/api.onnx-phi3session.html)
- Source: [`onnx.obs`](../../core/compiler/lib_src/onnx.obs)
