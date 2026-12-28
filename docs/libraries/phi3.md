# Phi-3 (a language model on your machine)

**In plain words:** A chat model small enough to run on your own computer. You download the model once. New to Objeck? [Start here](../GETTING_STARTED.md).

Ask questions and generate text with no API key, no server and nothing leaving your computer. `TextGenerator` runs Microsoft's Phi-3 Mini, a small language model, through ONNX Runtime. It runs other decoders too, such as Qwen2.5; [Text generation](local_models.md#text-generation) describes all of it.

| | |
|---|---|
| `use` | `API.LocalModels` |
| Compile with | `-lib "@local_models"` |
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
use API.LocalModels, Collection;

class Phi3Example {
  function : Main(args : String[]) ~ Nil {
    if(args->Size() <> 2) {
      "usage: obr phi3.obe <model folder> <question>"->PrintLine();
      return;
    };
    folder := args[0];
    question := args[1];

    # run on the CPU; this model's graph is refused on DirectML
    config := Map->New()<String, String>;
    config->Insert("ep", "cpu");
    generator := TextGenerator->New(folder, config);
    if(<>generator->IsOpen()) {
      generator->GetError()->ErrorLine();
      return;
    };
    leaving { generator->Close(); };

    # the model's own chat template writes the conversation the way it was trained
    chat := ChatPrompt->New();
    chat->AddUser(question);

    # at most 128 new tokens; the folder asks for greedy, always the likeliest one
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
$ obc -src phi3.obs -lib "@local_models"
$ obr phi3.obe data/models/phi3/directml/directml-int4-awq-block-128 "What is 17 times 23?"
17 times 23 equals 391.
Therefore, 17 times 23 is 391.
```

This run took about 8 seconds on a 16-core desktop processor, loading included.

The program asks for the CPU on purpose. Microsoft's Phi-3 ONNX graphs write their KV cache in place, which the generator does not do, and on DirectML (the Windows default when `ep` is left out) they then fail or write unreadable text. `TextGenerator` refuses that combination and says so. On the CPU of a DirectML build, `config->Insert("intra_op_threads", "16")`, with your number of physical cores, was about three times faster than the default on the same machine.

How it works:

- The folder says the rest: its tokenizer, its chat template (which writes the `<|user|>` and `<|assistant|>` markers the model learned), the tokens that end a reply and the sampling it asks for.
- `Chat` answers a conversation; `Complete` continues a text with no template; `Stream` gives the reply a piece at a time.

## Ask several questions

Loading the model is the slow part, so keep one generator and reuse it:

```ruby
use API.LocalModels, Collection;

class Questions {
  function : Main(args : String[]) ~ Nil {
    config := Map->New()<String, String>;
    config->Insert("ep", "cpu");
    generator := TextGenerator->New(args[0], config);
    if(<>generator->IsOpen()) {
      generator->GetError()->ErrorLine();
      return;
    };
    leaving { generator->Close(); };

    # loading takes longest, so keep the generator and ask it several things
    Ask(generator, "Name three primary colours. Answer in one line.");
    Ask(generator, "How many days are in a week? Answer in one short sentence.");
  }

  function : Ask(generator : TextGenerator, question : String) ~ Nil {
    chat := ChatPrompt->New();
    chat->AddUser(question);
    # 64 limits the length; raise the temperature above 0 for varied replies
    options := generator->GetDefaultOptions();
    options->SetMaxTokens(64);
    reply := generator->Chat(chat, options);
    if(reply <> Nil) {
      "Q: {$question}"->PrintLine();
      "A: {$(reply->GetText()->Trim())}"->PrintLine();
    };
  }
}
```

```text
$ obc -src chat.obs -lib "@local_models"
$ obr chat.obe data/models/phi3/directml/directml-int4-awq-block-128
Q: Name three primary colours. Answer in one line.
A: Red, blue, and yellow.

(Note: While red, blue, and yellow are often referred to as primary colors, it's important to clarify that in the context of light and color theory, the primary colors are actually red, green, and blue. However, in the context of pigments
Q: How many days are in a week? Answer in one short sentence.
A: There are 7 days in a week.
```

The first answer stops in the middle because of the limit of 64 tokens: `GetStopReason()` says `length`. Each question stands alone, as the generator keeps no memory of the last one. For a conversation, add the earlier turns to the `ChatPrompt` with `AddAssistant` and `AddUser`.

## The older classes

`Phi3Session`, `Phi3Tokenizer` and `Phi3Result` (`API.Onnx`) are deprecated. They work as before in 2026.12.1 and are removed in the release after.

| Before | Now |
|---|---|
| `Phi3Tokenizer->New("{$folder}/tokenizer.json")` | `TextTokenizer->New(folder)`, or nothing: the generator reads it |
| `Phi3Session->New("{$folder}/model.onnx", config)` | `TextGenerator->New(folder, config)` |
| `tokenizer->Encode("<\|user\|>\n{$question}<\|end\|>\n<\|assistant\|>\n")` | `chat->AddUser(question)` |
| `session->Generate(tokens, 128, 0.0, [32000, 32001, 32007])` | `generator->Chat(chat, options)` |
| `tokenizer->Decode(result->GetTokens())` | `reply->GetText()` |

Pictures go to the same `TextGenerator`, on a Phi-3 Vision folder: see [pictures in a conversation](local_models.md#pictures-in-a-conversation). `Phi3VisionSession` is deprecated with the others.

## More

- [Models and where to get them](../MODELS.md#onnx-models), and [the other ONNX sessions](onnx.md)
- Longer programs: [`demo_phi3_explain.obs`](../../programs/frameworks/opencv_onnx/demo_phi3_explain.obs) and, for pictures, [`demo_phi3v_describe.obs`](../../programs/frameworks/opencv_onnx/demo_phi3v_describe.obs)
- A bigger model without the download steps: [Ollama](ollama.md)
- [API reference](https://www.objeck.org/api/latest/)
- Source: [`local_models_text.obs`](../../core/compiler/lib_src/local_models_text.obs)
