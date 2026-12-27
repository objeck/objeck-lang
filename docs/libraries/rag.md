# RAG kit

**In plain words:** A chatbot that answers from your own files and tells you which file each answer came from. New to Objeck? [Start here](../GETTING_STARTED.md).

Answer questions from your own documents, with citations. The kit cuts text into chunks, indexes them, finds the chunks closest to a question and asks a model to answer from those alone, citing them as `[1]`, `[2]`. It runs with no key and no model while you are building, and you swap in real models by changing two objects.

| | |
|---|---|
| `use` | `System.ML.Rag` |
| Compile with | `-lib rag,ml_vector,gen_collect` |
| Needs | nothing for the example; Ollama or an API key for real models ([below](#use-real-models)) |

## Example

Two documents and two questions. The program is [`rag.obs`](../../programs/examples/libraries/rag.obs):

```ruby
use System.ML.Rag;

class AskDocs {
  function : Main(args : String[]) ~ Nil {
    # 512 hash buckets match shared words, not meaning; swap in the adapters
    # from the rag_adapters library to use real models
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
    if(answer = Nil) {
      "no answer: {$(pipeline->GetError())}"->PrintLine();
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
$ obc -src rag.obs -lib rag,ml_vector,gen_collect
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
      "indexed {$added} chunk(s) from {$path}"->PrintLine();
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
$ obc -src tasks.obs -lib rag,ml_vector,gen_collect
$ obr tasks.obe
indexed 1 chunk(s) from notes.txt
reloaded 1 chunk(s)
```

Adding a file again under the same name replaces its old chunks.

## Use real models

The adapters are in a second library, `rag_adapters`. Only the two objects passed to `RagPipeline` change:

```ruby
use System.ML.Rag;

class Real {
  function : Main(args : String[]) ~ Nil {
    embedder := RagOllamaEmbedder->New("nomic-embed-text");
    pipeline := RagPipeline->New(embedder, RagOllamaGenerator->New("llama3.2"));
    if(pipeline->AddText("notes.txt", "The build takes six minutes.") < 0) {
      pipeline->GetError()->PrintLine();
      return;
    };

    answer := pipeline->Answer("How long does the build take?");
    if(answer = Nil) {
      pipeline->GetError()->PrintLine();
    }
    else {
      answer->GetText()->PrintLine();
    };
  }
}
```

`rag_adapters` links every model library it can plug in, so the `-lib` list is long:

```text
$ obc -src real.obs -lib gen_collect,ml_vector,rag,net,net_server,json,cipher,misc,openai,gemini,ollama,anthropic,models,opencv,onnx,nlp,ai_hub,local_models,ml_verify,ml_clip,rag_adapters
```

To run it, start [Ollama](https://ollama.com) and fetch the two models with `ollama pull nomic-embed-text` and `ollama pull llama3.2`. This page does not show an answer from a real model because it was not run against one. Without a server the program prints why:

```text
$ obr real.obe
embedder: no response from http://localhost:11434/api/embed: could not connect to localhost:11434: No connection could be made because the target machine actively refused it.
```

| Adapter | Turns text into vectors | Writes the answer | Needs |
|---|---|---|---|
| Ollama | `RagOllamaEmbedder` | `RagOllamaGenerator` | a local Ollama server |
| OpenAI | `RagOpenAIEmbedder` | `RagOpenAIGenerator` | an API key |
| Gemini | `RagGeminiEmbedder` | `RagGeminiGenerator` | an API key |
| Anthropic | | `RagAnthropicGenerator` | an API key |
| BERT (ONNX) | `RagBertEmbedder` | | [model files](../MODELS.md#onnx-models) |
| CLIP (images) | `RagClipImageEmbedder`, searching pictures by example | | [model files](../MODELS.md#onnx-models) |

## Main classes

| Class | What you do with it |
|---|---|
| `RagPipeline` | `AddText` documents and `Answer` questions; `Retrieve` for the matches alone; `SetTopK`, `SetMinScore`, `SetChunker`, `SetNoAnswerText` |
| `RagAnswer` | `GetText`, `GetCitedSources`, `GetSources`, `GetPrompt` (what the model was sent) |
| `RagChunker` | how text is cut: by size, paragraph or sentence (`RagSplit`) |
| `RagIndex` | `Search`, `Remove`, `RemoveSource`, `Store` and `Load` |
| `RagPromptBuilder` | `SetInstruction` and `SetMaxContext` for the grounded prompt |
| `RagEmbedder`, `RagGenerator` | interfaces to implement for a model the adapters do not cover |

## More

- [AI guide: retrieval-augmented generation](../AI.md#retrieval-augmented-generation-systemmlrag)
- A longer program: [`rag_demo.obs`](../../programs/examples/rag_demo.obs), and [`rag_36.obs`](../../programs/deploy/rag_36.obs), which ships with a release
- [API reference: `RagPipeline`](https://www.objeck.org/api/latest/system.ml.rag-ragpipeline.html)
- Source: [`rag.obs`](../../core/compiler/lib_src/rag.obs), [`rag_adapters.obs`](../../core/compiler/lib_src/rag_adapters.obs)
