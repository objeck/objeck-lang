# OpenAI

**In plain words:** OpenAI's own services beside its models: draw images, keep files and search them, run requests in a batch, check text for harm and talk with a model by voice. You need an API key, a password that identifies your paid account. New to Objeck? [Start here](../GETTING_STARTED.md).

Asking an OpenAI model (a question, a stream, a chat, your functions, images and embeddings) is done with [`API.AI`](ai_api.md#openai): `OpenAIModel`, `OpenAIChatModel` and `OpenAIEmbedder`. Turning speech into text and back is `API.AI`'s too: [`OpenAITranscriber` and `OpenAISynthesizer`](../AI.md#speech). This library has what only OpenAI offers.

| | |
|---|---|
| `use` | `API.OpenAI` (also `API.OpenAI.Responses`, `API.OpenAI.Tuning`), and `API.AI` |
| Compile with | `-lib openai,ai_api,llm_util,regex,net,net_server,json,cipher,misc` |
| Needs | an API key in `OPENAI_API_KEY`, or in `openai_api_key.dat` |

## Example

Check a text, then say it aloud into a file with `API.AI`'s synthesizer:

```ruby
use API.AI, API.OpenAI;

class CheckAndSpeak {
  function : Main(args : String[]) ~ Nil {
    # where the requests go; with no key set here, the environment's is used
    endpoint := AiEndpoint->OpenAI();
    text := "The meeting moved to three o'clock.";

    checked := Moderation->Check(endpoint, text, API.OpenAI.Models->OMNI_MODERATION_LATEST());
    if(<>checked->IsOk()) {
      checked->GetError()->ErrorLine();
      return;
    };
    if(checked->Get()->IsFlagged()) {
      "flagged"->PrintLine();
      return;
    };

    # a model your account lists for /audio/speech: tts-1 and gpt-4o-mini-tts shut down on 2027-01-06
    synthesizer := OpenAISynthesizer->New(args[0]);
    synthesizer->SetEndpoint(endpoint);
    said := synthesizer->Speak(AiSpeechRequest->New(text)->SetVoice("marin")->SetFormat("mp3"));
    if(<>said->IsOk()) {
      said->GetError()->ErrorLine();
      return;
    };
    said->GetAudio()->Save("meeting.mp3");
  }
}
```

```text
$ obc -src speak.obs -lib openai,ai_api,llm_util,regex,net,net_server,json,cipher,misc
$ obr speak.obe your-speech-model
```

No output is shown: the library was checked here against local stand-in servers, not the live service.

Every call takes the endpoint first (`Nil` for `AiEndpoint->OpenAI()`). One that reads something returns an `AiResult<T>` (`IsOk()`, `Get()`, `GetError()`), one that only acts returns an `AiStatus`, and one that a model answers returns an `AiReply`.

## Main classes

| Class | What you do with it |
|---|---|
| `Realtime`, `LiveSession` | talk with a model over a WebSocket |
| `Image`, `ImageOptions` | draw and edit pictures |
| `File`, `VectorStore`, `VectorStoreFile` | keep files and search them; offer a store with `AiHostedTool->FileSearch(ids)` |
| `Batch`, `Tuner` | run many requests at once; fine-tune a model (closing to self-serve accounts) |
| `Moderation`, `Models`, `DecisionRequest` | check text, list models, ask a decision model |
| `Conversations` | history OpenAI keeps, for `AiRequest->SetConversationId` |
| `StoredResponse` | read, wait for, cancel or delete a stored or background response |
| `ResponsesSocket` | an `OpenAIModel` over one WebSocket, at the address it was opened with |

## Moving from the model calls

`ResponseRequest`, `Response`, `ResponseStream`, the chat and completion classes, the embedding and tool classes and `EndPoint` are gone. [The table](ai_api.md#moving-from-the-openai-librarys-model-calls) says what to write instead, and the CHANGELOG lists what behaves differently.

## More

- [AI guide: OpenAI](../AI.md#openai)
- Longer programs: [`programs/frameworks/openai`](../../programs/frameworks/openai/) (chat, images, vision, batch, tuning), and [`openai.obs`](../../programs/examples/libraries/openai.obs), a first question
- [API reference: `Image`](https://www.objeck.org/api/latest/api.openai-image.html)
- Source: [`openai.obs`](../../core/compiler/lib_src/openai.obs)
