# Gemini

**In plain words:** Google's own services beside its models: keep files, cache a long context, run requests in a batch and search your documents. You need an API key, a password that identifies your account. New to Objeck? [Start here](../GETTING_STARTED.md).

Asking a Gemini model (a question, a stream, a chat, your functions, images and embeddings) is done with [`API.AI`](ai_api.md#gemini): `GeminiModel`, `GeminiInteractionModel` and `GeminiEmbedder`. This library has what only Google offers.

| | |
|---|---|
| `use` | `API.Google.Gemini`, and `API.AI` |
| Compile with | `-lib gemini,ai_api,llm_util,regex,net,net_server,json,cipher,misc` |
| Needs | an API key in `GOOGLE_API_KEY` or `GEMINI_API_KEY` ([get one](https://aistudio.google.com/apikey)), or in `gemini_api_key.dat` |

## Example

Upload a file, ask a model about it and delete it:

```ruby
use API.AI, API.Google.Gemini, Collection;

class AskAboutAFile {
  function : Main(args : String[]) ~ Nil {
    # where the requests go; with no key set here, the environment's is used
    endpoint := AiEndpoint->Gemini();

    bytes := "The secret word is marmalade."->ToByteArray();
    uploaded := FileManager->Upload(endpoint, "note.txt", bytes, "text/plain");
    if(<>uploaded->IsOk()) {
      uploaded->GetError()->ErrorLine();
      return;
    };
    file := uploaded->Get();

    # the file is one part of the message, the question another
    parts := Vector->New()<AiPart>;
    parts->AddBack(file->ToPart());
    parts->AddBack(AiPart->Text("What is the secret word in the file?"));
    conversation := AiConversation->New();
    conversation->AddUserParts(parts);

    reply := GeminiModel->New("gemini-3.8-flash", Nil)->Generate(AiRequest->New(conversation));
    text := reply->IsOk() ? reply->GetText() : reply->GetError();
    text->PrintLine();

    status := FileManager->Delete(endpoint, file->GetName());
    if(<>status->IsOk()) {
      status->GetError()->ErrorLine();
    };
  }
}
```

```text
$ obc -src file.obs -lib gemini,ai_api,llm_util,regex,net,net_server,json,cipher,misc
$ obr file.obe
```

No output is shown: the library was checked here against local stand-in servers, not the live service.

Every call takes the endpoint first. One that reads something returns an `AiResult<T>` (`IsOk()`, `Get()`, `GetError()`), and one that only acts returns an `AiStatus`.

## Main classes

| Class | What you do with it |
|---|---|
| `Models` | `List`, `Get`, `CountTokens` |
| `FileManager`, `GeminiFile` | upload, list, read and delete files; `ToPart()` puts one in a message |
| `CachedContent` | cache a long context, then `AiRequest->SetCachedContent(name)` |
| `GeminiBatch`, `GeminiOperation` | run many requests at a lower price and collect the replies |
| `FileSearchStore` | index your documents, then offer `AiHostedTool->FileSearch(stores)` |
| `Webhook` | be told when a long job ends |
| `StoredInteraction` | read, cancel or delete an interaction that `GeminiInteractionModel` made |
| `Corpus`, `Document`, `Chunk` | the older semantic retriever, with an OAuth token; use `FileSearchStore` for new work |

## Moving from the model calls

`Model`, `Content`, the part classes, `GenerationConfig`, `Candidate`, `Chat`, `ContentStream`, `Interaction` and `EndPoint` are gone. [The table](ai_api.md#moving-from-the-gemini-librarys-model-calls) says what to write instead, and the CHANGELOG lists what behaves differently.

## More

- [AI guide: Gemini](../AI.md#gemini)
- Longer programs: [`programs/frameworks/gemini`](../../programs/frameworks/gemini/), and [`llm_29.obs`](../../programs/deploy/llm_29.obs), which ships with a release
- [API reference: `Models`](https://www.objeck.org/api/latest/api.google.gemini-models.html)
- Source: [`gemini.obs`](../../core/compiler/lib_src/gemini.obs)
