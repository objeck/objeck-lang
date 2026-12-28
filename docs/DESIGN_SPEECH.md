# Speech support: design

For 2026.12.1. Approved by the owner on 2026-12-28; not built yet.

Two interfaces shaped like `AiEmbedder`, one to transcribe and one to speak, with cloud adapters, then a local
Whisper model behind the first, as `LocalTextModel` sits behind `AiModel`, and a local voice model behind the
second.

## Decisions

| Question | Decision |
|---|---|
| OpenAI speech output | Its speech models shut down on 2027-01-06 with no replacement for `/audio/speech`. Keep the adapter for compatible servers and say so; Gemini and Ollama give real output. Realtime is not presented as speech output |
| Gemini as a transcriber | Included, documented as a chat model following a prompt, not speech recognition. The instruction is recorded |
| Old `API.OpenAI.Audio` and `API.Ollama.Audio` | Removed |
| Local audio input | WAV and raw PCM, then MP3 through the shipped LAME, and FLAC through a vendored public-domain decoder |
| Generated speech in a log | Stored inline |
| Local speech output | Included (added 2026-12-28). The model is not chosen yet: it must need nothing under the GPL |
| Not in this release | Streaming transcription or speech, neutral live voice, word timestamps (local), diarization, voice activity detection, beam search and temperature fallback, chunking cloud uploads, Ogg, Opus, M4A and AAC decoding |

## API

```
AiAudio          Load(path), New(media_type, data), Pcm(data, rate, channels)
                 GetData, GetMediaType, GetSampleRate, GetChannels, GetDurationMs (0 = unknown)
                 ToWav, Save, ToPart   # ToPart sends it to a chat AiModel

AiTranscriber    Transcribe(AiAudio | AiTranscribeRequest) ~ AiTranscript
  request        SetLanguage, SetPrompt, SetKeywords, SetTimestamps(NONE|SEGMENT|WORD),
                 SetTranslate, SetTemperature, SetSeed, Set(name, json), SetLenient
  AiTranscript   from AiStatus: text, language and IsLanguageDetected, segments, words,
                 duration, model, id, tokens, elapsed, raw, dropped
  AiSegment      start and end ms, text, average log probability and no-speech probability when known

AiSynthesizer    Speak(String | AiSpeechRequest) ~ AiSpeech
  request        SetVoice, SetInstructions, SetSpeed, SetFormat, SetSeed, Set, SetLenient
  AiSpeech       from AiStatus: AiAudio, voice, model, id, tokens, elapsed, raw

AiModels         OpenTranscriber("provider:model" | "replay:path"), OpenSynthesizer(...)
```

Both classes also have `Supports`, `SetLog` and `SetEndpoint`. The rules of [the AI APIs](DESIGN_AI_API.md)
carry over: errors are on the reply, an unsupported option fails before anything is sent, and a key goes only to
the provider's host. Output is WAV unless another format is asked for. No voice is sent unless the provider
requires one; then the adapter's default is sent and recorded.

```objeck
transcriber := AiModels->OpenTranscriber("openai:gpt-transcribe");
request := AiTranscribeRequest->New(AiAudio->Load("meeting.wav"))->SetLanguage("en");
heard := transcriber->Transcribe(request);
if(<>heard->IsOk()) { heard->GetError()->ErrorLine(); return; };
heard->GetText()->PrintLine();

synthesizer := AiModels->OpenSynthesizer("gemini:gemini-3.8-flash-tts");
said := synthesizer->Speak(AiSpeechRequest->New("Hello there")->SetVoice("Kore"));
if(said->IsOk()) { said->GetAudio()->Save("hello.wav"); };
```

```objeck
transcriber := LocalTranscriber->New("models/whisper-base");
if(<>transcriber->IsOpen()) { transcriber->GetError()->ErrorLine(); return; };
leaving { transcriber->Close(); };
```

## Record and replay

`AiLog` gains the event kinds `transcribe` and `speak`, still version 3.

| | Stored for the request | Stored for the reply |
|---|---|---|
| `transcribe` | media type, byte count, salted SHA-256 (never the audio), options, settings | text, language, segments, words, served model, id, tokens, status, attempts, ms |
| `speak` | text, voice, options, settings | the audio as hex, media type, rate, and the same identity fields |

At 24 kHz mono the audio is about 96 KB of log a second, so the 256 MiB load limit holds about 46 minutes. The
key scan runs over those bytes too: test its speed on several MB, and that random bytes do not withhold audio.

## Providers

| Provider | Transcribe | Speak |
|---|---|---|
| `openai` and compatible servers | `/audio/transcriptions`: language, prompt, keywords; timestamps for Whisper-type models, `UNSUPPORTED` for `gpt-transcribe` | `/audio/speech`: voice, instructions, speed 0.25 to 4, mp3, opus, aac, flac, wav, pcm |
| `gemini` | a chat call with an audio part and a fixed instruction; no timestamps | audio response with a voice; raw PCM wrapped as WAV; no speed |
| `ollama` | `/v1/audio/transcriptions`: language, prompt | `/v1/audio/speech`: voice, wav or pcm |
| local | Whisper | a voice model, to be chosen |

The adapters live in `ai_api`. It does not link `net_server`, so the multipart body is built by hand, as the
Ollama library does. Realtime and live sessions stay provider-specific. Audio inside a conversation stays on
`AiModel`.

## Local Whisper

`SpeechRecognizer` in `API.LocalModels` (`local_models_speech.obs`), and `LocalTranscriber` in
`ai_api_local.obs`, as `TextGenerator` and `LocalTextModel`.

**Native, in the ONNX library**

- `audio_input.h`, with no VM code: WAV parsing, downmix, resampling to 16 kHz, the Fourier transform, mel
  filters, logarithm and scaling. The resampler restates torchaudio's windowed sinc.
- A handle holds the decoded samples, so long audio never becomes a large `Float[]`; one call a window returns
  the mel tensor.
- The encoder should need no new code (`FeatureRows`). The token generator gains a cross-attention cache that is
  taken from the first pass and then only fed, plus token log probabilities.
- `whisper_rules.h`, with no VM code: suppressed tokens and timestamp rules.

**Objeck:** reading the model folder's configuration, the prompt ids, the window loop, segments, language
detection, text through `TextTokenizer`, and the identity a log records.

**Behaviour**

- Long audio: 30 second windows, seeking by the last timestamp.
- Previous text is not fed forward by default. No temperature fallback and no silent skipping: the scores are
  reported.
- With no language set on a multilingual model, it is detected on the first window and marked as detected. An
  English-only model refuses other languages.
- Translation is local only. Word timestamps are refused.

**Exports supported:** the Optimum (`onnx-community`) layout only, an encoder and a merged decoder. Other
layouts are refused by name.

**Platforms:** CPU everywhere. GPU support is claimed only after a test.

## Tests

- In the repository: a tiny encoder and merged decoder whose next token depends on the encoder's values, with a
  byte-level tokenizer; broken variants of it; native unit tests for the transform, filters, resampler and
  timestamp rules; a loopback test of the cloud request shapes, record and replay; bad audio input (lying sizes,
  impossible rates and channel counts, truncation, non-audio bytes).
- On real models: the mel values within 1e-4 of Hugging Face's extractor, and the same token ids, text, language
  and segments as ONNX Runtime greedy decoding, for an English-only, a multilingual and a 128-mel model.

## Build order

| Stage | Work | Waits for |
|---|---|---|
| S1 | Types, base classes, log events, factory (`ai_speech.obs`) | the OpenAI adapter (D8) |
| S2 | Cloud adapters; old `Audio` classes removed; programs and tests ported | S1 |
| S3 | Native audio input and rules, then their library wiring | wiring waits for the vision stage |
| S4 | Cross-attention in the token generator | the vision-language and Phi-3 GPU work, S3 |
| S5 | `SpeechRecognizer`, `LocalTranscriber` | local `AiModel`, S1, S4 |
| S6 | Parity, documentation, platforms | S5 |
| S7 | MP3 and FLAC input | S3 |
| S8 | Local speech output behind `AiSynthesizer` | S1, the choice of model |

## To check early

Whether `TextTokenizer` accepts Whisper's `tokenizer.json`; whether a second source file in `ai_api` can use its
private classes; the exact tensor names of the merged decoder; each provider's accepted formats and size limits.
