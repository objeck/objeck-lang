# RAG kit

**In plain words:** A chatbot that answers from your own files and tells you which file each answer came from. New to Objeck? [Start here](../GETTING_STARTED.md).

Answer questions from your own documents, with citations. The kit cuts text into chunks, indexes them, finds the chunks closest to a question and asks a model to answer from those alone, citing them as `[1]`, `[2]`. It runs with no key and no model while you are building, and you swap in real models by changing two objects.

| | |
|---|---|
| `use` | `System.ML.Rag` |
| Compile with | `-lib "rag,ml_vector,@ai_api"` |
| Needs | nothing for the example; Ollama or an API key for real models ([below](#use-real-models)) |

## Example

Two documents and two questions. The program is [`rag.obs`](../../programs/examples/libraries/rag.obs):

```ruby
use System.ML.Rag;

class AskDocs {
  function : Main(args : String[]) ~ Nil {
    # 512 hash buckets match shared words, not meaning; any AiEmbedder and
    # AiModel of API.AI take the place of these two
    pipeline := RagPipeline->New(RagHashEmbedder->New(512), RagStubGenerator->New());
    pipeline->SetTopK(2);
    pipeline->SetMinScore(0.1);

    pipeline->AddText("vm.txt", "The virtual machine has a generational garbage collector, so short-lived objects are cheap.");
    pipeline->AddText("index.txt", "A vector index can be saved to a file and loaded again, so the documents are embedded once.");

    Ask(pipeline, "What kind of garbage collector does the virtual machine have?");
    Ask(pipeline, "What is the capital of France?");
  }

  function : Ask(pipeline : RagPipeline, question : String) ~ Nil {
    "Q: {$question}"->PrintLine();
    answer := pipeline->Answer(question);
    if(<>answer->IsOk()) {
      "no answer: {$(answer->GetError())}"->PrintLine();
      return;
    };
    "A: {$(answer->GetText())}"->PrintLine();
    cited := answer->GetCitedSources();
    each(i : cited) {
      "   cited {$(cited->Get(i)->GetChunk()->GetId())}"->PrintLine();
    };
  }
}
```

```text
$ obc -src rag.obs -lib "rag,ml_vector,@ai_api"
$ obr rag.obe
Q: What kind of garbage collector does the virtual machine have?
A: The virtual machine has a generational garbage collector, so short-lived objects are cheap. [1]
   cited vm.txt#0
Q: What is the capital of France?
A: I do not know: no relevant source was found.
```

The second question has no matching source, so the pipeline says so instead of guessing.

The two stand-ins are deliberately simple. `RagHashEmbedder` matches shared words, not meaning, and `RagStubGenerator` answers with the first sentence of the best source.

## Index your own files and keep the index

Add files with `AddText`, then store the index so the next run does not have to embed them again:

```ruby
use System.ML.Rag;

class Tasks {
  function : Main(args : String[]) ~ Nil {
    pipeline := RagPipeline->New(RagHashEmbedder->New(512), RagStubGenerator->New());

    # your own files
    path := "notes.txt";
    text := System.IO.Filesystem.FileReader->ReadFile(path);
    if(text <> Nil) {
      added := pipeline->AddText(path, text);
      if(added->IsOk()) {
        "indexed {$(added->GetCount())} chunk(s) from {$path}"->PrintLine();
      };
    };

    # keep the index between runs
    built := pipeline->GetIndex();
    if(built = Nil) {
      # there is no index until something has been added
      "nothing to keep: put some text in {$path}"->PrintLine();
      return;
    };
    built->Store("docs.idx");
    index := RagIndex->Load("docs.idx");
    again := RagPipeline->New(RagHashEmbedder->New(512), RagStubGenerator->New());
    again->SetIndex(index);
    "reloaded {$(index->Size())} chunk(s)"->PrintLine();
  }
}
```

With a one-line `notes.txt` beside it:

```text
$ obc -src tasks.obs -lib "rag,ml_vector,@ai_api"
$ obr tasks.obe
indexed 1 chunk(s) from notes.txt
reloaded 1 chunk(s)
```

Adding a file again under the same name replaces its old chunks.

## Use real models

`RagPipeline` takes any embedder and any model of [`API.AI`](ai_api.md). Only the two objects passed to it change:

```ruby
use System.ML.Rag;
use API.AI;

class Real {
  function : Main(args : String[]) ~ Nil {
    pipeline := RagPipeline->New(OllamaEmbedder->New("nomic-embed-text"), OllamaModel->New("llama3.2"));
    added := pipeline->AddText("notes.txt", "The build takes six minutes.");
    if(<>added->IsOk()) {
      added->GetError()->PrintLine();
      return;
    };

    answer := pipeline->Answer("How long does the build take?");
    if(answer->IsOk()) {
      answer->GetText()->PrintLine();
    }
    else {
      answer->GetError()->PrintLine();
    };
  }
}
```

```text
$ obc -src real.obs -lib "rag,ml_vector,@ai_api"
```

To run it, start [Ollama](https://ollama.com) and fetch the two models with `ollama pull nomic-embed-text` and `ollama pull llama3.2`. This page does not show an answer from a real model because it was not run against one. Without a server the program prints why:

```text
$ obr real.obe
embedder: no response from the Ollama server at http://localhost:11434
```

| Provider | Turns text into vectors | Writes the answer | Needs |
|---|---|---|---|
| Ollama | `OllamaEmbedder` | `OllamaModel` | a local Ollama server |
| OpenAI | `OpenAIEmbedder` | `OpenAIChatModel` | an API key |
| Gemini | `GeminiEmbedder` | `GeminiModel` | an API key |
| Anthropic | | `AnthropicModel` | an API key |
| BERT (ONNX) | `RagBertEmbedder` | | [model files](../MODELS.md#onnx-models) |
| CLIP (images) | `RagClipImageEmbedder`, searching pictures by example | | [model files](../MODELS.md#onnx-models) |

The last two run a model in your program. They are in a second library, `rag_adapters` (compile with `-lib "@rag"`), and each is given the name a recording keeps for its model: `RagBertEmbedder->New(bert, "bge-small")`.

A key, a server's address and a certificate are set as for any model, with `SetEndpoint(AiEndpoint->New(url)->SetKey(key))`, and `SetLog` records the calls and replays them with no server.

## Main classes

| Class | What you do with it |
|---|---|
| `RagPipeline` | `AddText` documents and `Answer` questions; `Retrieve` for the matches alone; `SetTopK`, `SetMinScore`, `SetChunker`, `SetNoAnswerText` |
| `RagAnswer` | `IsOk`, `GetError`, `GetText`, `GetCitedSources`, `GetSources`, `GetPrompt` (what the model was sent), `GetReply` (the model's reply) |
| `RagAdded`, `RagRetrieved` | what `AddText` and `Retrieve` return: `IsOk`, `GetError`, then `GetCount` or `GetMatches` |
| `RagChunker` | how text is cut: by size, paragraph or sentence (`RagSplit`) |
| `RagIndex` | `Search`, `Remove`, `RemoveSource`, `Store` and `Load` |
| `RagPromptBuilder` | `SetInstruction` and `SetMaxContext` for the grounded prompt |
| `AiEmbedder`, `AiModel` (`API.AI`) | classes to derive from for a model of your own |

## More

- [AI guide: retrieval-augmented generation](../AI.md#retrieval-augmented-generation-systemmlrag)
- A longer program: [`rag_demo.obs`](../../programs/examples/rag_demo.obs), and [`rag_36.obs`](../../programs/deploy/rag_36.obs), which ships with a release
- [API reference: `RagPipeline`](https://www.objeck.org/api/latest/system.ml.rag-ragpipeline.html)
- Source: [`rag.obs`](../../core/compiler/lib_src/rag.obs), [`rag_adapters.obs`](../../core/compiler/lib_src/rag_adapters.obs)
