# Speech support: design

For 2026.12.1. Approved by the owner on 2026-12-28. Built so far: stages S1, S2 and V5
([interfaces, cloud adapters and local voice](#built-s1-s2-and-v5-the-interfaces-cloud-adapters-and-local-voice)),
S3 ([audio input and rules](#built-s3-audio-input-and-whisper-rules)), S4, S5 and S7
([recognizer and formats](#built-s4-s5-the-local-recognizer-and-s7)), and stages V1 to V4 of
[local speech output](#local-speech-output). S6 is partly done (parity on Windows x64).

Two interfaces shaped like `AiEmbedder`, one to transcribe and one to speak, with cloud adapters, then a local
Whisper model behind the first, as `LocalTextModel` sits behind `AiModel`, and a local voice model behind the
second.

## Decisions

| Question | Decision |
|---|---|
| OpenAI speech output | Its speech models shut down on 2027-01-06 with no replacement for `/audio/speech`. Keep the adapter for compatible servers and say so; Gemini and Ollama give real output. Realtime is not presented as speech output |
| Gemini as a transcriber | Included, documented as a chat model following a prompt, not speech recognition. The instruction is recorded |
| Old `API.OpenAI.Audio` and `API.Ollama.Audio` | Removed |
| Local audio input | WAV and raw PCM, then MP3 and FLAC through vendored public-domain decoders (dr_mp3, dr_flac). The approval was for MP3 through the shipped LAME; changed on 2026-12-30, with approval, since LAME's Windows build has no decoder |
| Generated speech in a log | Stored inline |
| Local speech output | Included (added 2026-12-28): Phonon 31M, English only. See below |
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
| local | Whisper | Phonon 31M |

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
| S8 | Local speech output behind `AiSynthesizer` (stages V0 to V6 below) | S1 for the adapter |

## Local speech output

**Model:** Gradium's Phonon 31M English through its `onnx-community` export, on the CPU. Weights and voices are
Apache-2.0 and it needs no phonemizer or dictionary, so nothing under the GPL is involved. Supertonic 3 is the
fallback; it speaks more languages but its licence restricts use. The multilingual and 40M Phonon checkpoints
are non-commercial: they are not blocked and not listed as supported. The training data and the origin of the
voices are not disclosed, and the documentation says so.

**Native:** `voice_generator.h` (the two graphs, their state, the frame loop, PCM out) and `voice_rules.h` with no
VM code (noise from our own generator, so a seed gives the same audio on every platform; stop and length
rules). **Objeck:** `VoiceSynthesizer` in `local_models_voice.obs`, `LocalSynthesizer` behind `AiSynthesizer`,
an English text normaliser (numbers, money, dates, abbreviations; on by default), and in the tokenizer the
Unigram model, the Metaspace pre-tokenizer and the pattern subset the model's clean-up rules use. Speed control
and other languages are refused. Precision is fp32; quantized graphs are listed only after a test on each
platform.

**Known limit:** the graphs come from a download. The native code checks what they declare and what they
return (sizes, values that are not numbers in the frames, the state or the cache, an end of speech that never
comes), caps a sentence at 4096 frames and at 64 MB of PCM, and refuses a KV cache that could pass 512 MB
(counting the cache that is fed and the one that comes back) or has more than 64 heads of 1024 values. It cannot
bound what a graph does inside one run: a graph with the right signature can still use a great deal of memory or
time inside ONNX Runtime, and a run has no deadline. That is the trust any local model is loaded with;
`docs/BACKLOG.md` lists it.

**Memory between sentences:** every run asks ONNX Runtime to shrink its CPU arena. Measured on Phonon 31M
(Windows x64, runtime 1.22.1): without that request a 40-second sentence left 2.4 GB committed, a second one
4.5 GB, and short sentences after them gave nothing back; with it the process returns to about 195 MB (180 MB is
the two loaded graphs). The request costs no measurable time. Two things follow for the wiring: the two sessions
must keep the CPU arena, which is the default (a session made with `DisableCpuMemArena` refuses every run), and
the decoder's working memory of the last long sentence can stay until the next sentence or the close (1.6 GB
resident after a 40-second sentence).

| Stage | Work |
|---|---|
| V0 | Download the export; confirm file names, tensors, voices and both graphs on each platform's runtime |
| V1 | Tokenizer additions and the pattern matcher |
| V2 | Native loop and rules, tiny graphs |
| V3 | `VoiceSynthesizer` |
| V4 | Text normaliser |
| V5 | `AiSynthesizer` adapter and log |
| V6 | Parity with a Python loop over the same graphs, documentation, platforms |

V1 to V5 are built, and tested on Windows x64. `TextTokenizer` gives the same ids and decoded text as
Hugging Face `tokenizers` 0.22.2 and 0.23.3 for Phonon 31M's `tokenizer.json` over about 235,000 generated
texts; 1.0.1 agrees on the texts of 3,000 characters or less and gives up on some longer ones. The pattern
subset is in `local_models_pattern.obs`, the normaliser is `TextNormalizer` in
`local_models_normalizer.obs`.

**V3 as built.** `VoiceSynthesizer`, `VoiceReply` and `VoiceInfo` are in `local_models_voice.obs`. They sit on
`API.Onnx.VoiceGenerator`, the thin class over the native loop (`onnx_voice_new`, `_set`, `_speak`, `_close`),
which takes token ids and gives PCM. Text is normalised and split at sentence ends and line breaks. Whole sentences
share a chunk while it holds no more than 50 tokens, as the export's model card describes; a longer sentence
has chunks of its own, split at commas, semicolons, colons and dashes and then between words. Each chunk starts
the graphs afresh. On Phonon 31M (Windows x64, runtime 1.22.1, CPU) four texts gave the same ids and sample counts
as a Python loop over the same graphs, and audio within one 16-bit step of it, one of them sampled at
temperature 0.3 with a seed (`programs/tests/local_models/voice_parity.obs`).

## To check early

Whether `TextTokenizer` accepts Whisper's `tokenizer.json`; whether a second source file in `ai_api` can use its
private classes; the exact tensor names of the merged decoder; each provider's accepted formats and size limits.

## Built: S1, S2 and V5, the interfaces, cloud adapters and local voice

`ai_speech.obs` is the second source of `ai_api.obl` (it can use the private classes of `ai_api.obs`). It holds
`AiAudio`, `AiSegment`, `AiTranscribeRequest`, `AiTranscript`, `AiTranscriber`, `AiSpeechRequest`, `AiSpeech`,
`AiSynthesizer`, the OpenAI, Gemini and Ollama adapters and the two replay classes. `AiModels->OpenTranscriber`
and `OpenSynthesizer` are in `ai_api.obs`. `API.OpenAI.Audio` and `API.Ollama.Audio` are removed.
`LocalSynthesizer` is in `ai_api_local.obs`. Tests: `ai_speech_test` (the adapters against a loopback stub,
errors, keys, record and replay, speech that holds a key) and `ai_speech_local_test` (the tiny voice model).

**A transcriber from another library** extends `AiTranscriber`: `New` names what it takes with `Parent([...])`
(`language`, `prompt`, `keywords`, `timestamps`, `word_timestamps`, `translate`, `temperature`, `seed`, `set`
or `set:name`), and it has `GetName`, `GetSettings` and `Exchange(request)`. The base class does the rest:
refusing or leaving out what is not named, the log, replay and the elapsed time.

**Where the adapters differ from the table above, or go beyond it**

- No cloud adapter takes `translate`. Timestamps are asked of OpenAI-shaped models whose name does not begin
  `gpt-`; a reply without the segments or words asked for fails.
- The Ollama transcriber also takes a temperature and `Set`, as its endpoint does. It takes WAV and raw samples.
- A request with no voice is sent `alloy` to OpenAI and `Kore` to Gemini; Ollama is sent none.
- The Gemini synthesizer uses the Interactions API with `"store": false`. `aac` and `flac` are `UNSUPPORTED`.
- A replayed call is compared with the request as it was made, before a lenient one left anything out. Whichever
  adapter replays, a strict request is refused when a recording answers it only by leaving something out.
- A field or member given with `Set` is sent in place of the typed one, which is then not checked. On a transcribe
  request `name` and `name[]` are one setting, and `language` is `languages`: the later replaces the earlier, and
  the adapter writes the value where it writes that setting. An object given over one the adapter wrote joins it,
  member by member, the program's winning. A camelCase name and its snake_case one are one member at any depth, and
  one of them is sent. A typed setting that `Set` replaces is not checked against what the adapter supports.
- A request is resolved once: the upload form or the body is what is sent, and the reply is read by it (its format,
  its voice, the language and the timestamps that must be there; `audio/pcm` and `audio/l16` are samples, and a
  WAV file where samples were asked for gives its samples). The log keeps the typed settings and what `Set` gave
  under the names that are sent, so that a replay does not take two requests that differ on the wire for one. A
  replay adapter has no wire form of its own, which is why the log's form is made from the request alone.
- A credential given with `Set`, at any depth of what was given and in an object of any shape (the name of a JSON
  Schema's property aside, when a schema stands under it), is not sent over `http` to another machine, is masked in the log, and is struck
  from errors and replies where `Transcribe` and `Speak` return, for every adapter. Speech that holds it is not
  kept. A value of fewer than 8 characters is taken for a stand-in and left in a reply's words, as any key is.
- The provider shapes are from the providers' documentation. On 2026-12-30 both synthesizers (`gpt-4o-mini-tts`,
  `gemini-3.8-flash-tts`) and the OpenAI (`gpt-transcribe`, `whisper-1` with word times) and Gemini
  (`gemini-3.8-flash`) transcribers were run against the providers with one English sentence. The Ollama adapters
  and compatible servers have not been.

`LocalSynthesizer` was run on Phonon 31M (Windows x64) through record and replay. Its settings name the SHA-256
of the graphs, their weights, the describing files and the voices, not the seed it drew, so a recording replays
in another process; a request's own seed is compared with the request.

## Built: S3, audio input and Whisper rules

Two headers in `core/lib/onnx/eq`, with no VM, ONNX Runtime or OpenCV code in them. Every function returns
`false` with a reason; none reads outside the buffer it is given.

**The wiring.** `audio_entries.h` holds an `Audio` behind a handle, and `API.Onnx.AudioInput` is the class over
it: `New(wav)` or `New(data, rate, channels, bits, is_float)`, then `Features(first, mels)` for a window, as a
`Tensor` named `input_features`. The handle's samples are never changed, the bytes are copied before the thread
is parked, and the mel filters are made again for each window. The rules are reached through
`TokenGenerator->SetWhisperRules`: the generator applies them to the scores of every step, after the repetition
penalty and before the draw, with the tokens given to `Start` as the prompt.

**`audio_input.h`** (namespace `audio_input`)

| Step | Function | What it restates |
|---|---|---|
| WAV | `parse_wav`, `decode_wav` | RIFF/WAVE: PCM of 8, 16, 24 and 32 bits, floating point of 32 and 64, plain or extensible |
| Raw PCM | `raw_pcm`, `decode_pcm` | the same sample formats, with the rate and channels stated |
| Downmix | `read_mono` | the mean of the channels, scaled as libsndfile and torchaudio scale them |
| Resampling | `resample_mono` | `torchaudio.functional.resample` with its defaults: Hann-windowed sinc, width 6, rolloff 0.99 |
| Transform | `Fourier` | a mixed-radix transform of any size (400 is 2·2·2·2·5·5) |
| Mel filters | `make_mel_filters` | `transformers.audio_utils.mel_filter_bank`, Slaney scale and norm, 1 to 256 bins |
| Features | `log_mel_window` | `WhisperFeatureExtractor` for the 30 seconds from a sample: `mels` x 3000 floats |

`decode_wav` and `decode_pcm` give an `Audio`: one channel at 16 kHz as floats, with the source's rate,
channels, sample size and length. That is what the handle of the wiring holds.

Limits, each a refusal with a reason:

- 1 to 32 channels, 1000 to 384000 Hz, at most 4 hours (about 920 MB decoded). The length is checked against
  the bytes before anything is allocated. `resample_mono` asked for a rate above 16 kHz refuses more than
  `MAX_SAMPLES` (4 hours at 16 kHz) before any size is narrowed, so the count fits 32 bits.
- Every size a WAV file states must be true: a RIFF size or a chunk longer than the bytes there is refused, so
  a file cut short is; chunks after the samples are checked as those before them are, a file that ends inside
  a chunk's header is refused, and so is an extensible format whose extension is longer than its chunk. Sample data that is not
  a whole number of frames is refused. RF64, RIFX and compressed formats are named in the message.
- The one exception: a RIFF size or a `data` size of `0xFFFFFFFF` was never filled in, as when ffmpeg writes a
  WAV file to a pipe. The file, or its samples, then runs to the last byte there is, less a frame that the end
  cut: samples of unstated length end the file, and no chunk is looked for after them. A file ffmpeg piped
  decodes to the samples of the file it was made from.
- A WAV file whose samples are in a `LIST` chunk of type `wavl` is not read ([backlog](BACKLOG.md)).
- A floating point sample that is not a number is refused, with its index. A 64 bit sample too large for a
  float becomes the largest float, of its own sign: the mean of the channels is held to a float's range
  before it is resampled, so channels of the largest doubles do not sum to infinity and then to no number.
- The resampler keeps only the taps inside the window, so its table is at most 16000 rows of about 300
  whatever the rate. torchaudio's own table is `2 * width + rate` long a row, which is tens of GB at a rate
  such as 383999 Hz. A block of 4096 output samples decodes the source frames its kernels reach and no more,
  so each frame is decoded once, plus the filter's reach at each block's edges; a test counts them.
- Channels are averaged without their sum overflowing: four 64 bit channels of `1e308, 1e308, -1e308, -1e308`
  are silence.

Two things a caller should know:

- A window's floor is 8 below the largest value of that window, as the extractor floors the 30 seconds it is
  given. `transformers`' long-form `generate` and `openai/whisper` compute the features of the whole recording
  once, with one floor for all of it, and slice them. The two differ in quiet windows of a recording that is
  loud elsewhere, and in the 200 samples at each window edge. S6 measures whether that changes any token.
- torchaudio's filter is not steep: a tone at 7 kHz comes through 1.8 dB down, and one at 9 kHz, which folds
  to 7 kHz, only 17 dB down; 10 kHz and above are at least 40 dB down. That is torchaudio's behaviour,
  restated, not a fault of this code.

**`whisper_rules.h`** (namespace `whisper_rules`): `apply` runs, in `transformers`' order,
`SuppressTokensAtBeginLogitsProcessor`, `SuppressTokensLogitsProcessor` and, when timestamps are asked for,
`WhisperTimeStampLogitsProcessor`. Each id comes from `generation_config.json` through a `Rules` value:
`suppress_tokens`, `begin_suppress_tokens`, `eos_token_id`, `no_timestamps_token_id` and
`max_initial_timestamp_index`. `check` refuses ids outside the model's vocabulary (a `max_initial_timestamp_index` past the last timestamp is no limit, as in `transformers`); `token_probability` is the
softmax of one token, for the no-speech probability.

The timestamp rule's last step asks whether the timestamps together are likelier than the likeliest other
token. `transformers` answers in 32 bit log probabilities, where a difference that exact arithmetic has can
round away and leave the two level, and level is not ahead; a greedy choice turns on it. The header takes the
same steps in 32 bit floats (`log_softmax`, then `logsumexp` of the timestamps), and adds as torch adds. The
order matters: a real model has 1501 timestamps, and added one after another in 32 bit floats, each of 1500
small ones is below half a step of the sum and is lost, however much they weigh together. torch's
`log_softmax` adds in as many lanes as the processor's vectors are wide, and its `sum`, which `logsumexp`
uses, adds in pairs of halves. The header adds the first in 16 lanes (AVX-512's, which the reference values
were made with) and the second in pairs, on every machine, and takes each `exp` and `log` as the nearest
float to the exact value, so that the same scores give the same token everywhere.

The orders were chosen by measuring each against torch 2.16.0 (AVX-512) on four sets of scores. The counts
are answers that differ from torch's:

| Sum of `log_softmax` / of `logsumexp` | 1500 timestamps at -17.5, text at 2e-5 | 3000 scores within three float steps of level, 48 tokens | 2000 scores where 1500 small timestamps decide, text well off level | 1500 of those with text within three float steps of level |
|---|---|---|---|---|
| One after another / the same (what the header did before) | differs | 154 | 426 | 169 |
| 8 lanes / 8 lanes | agrees | 174 | 53 | 163 |
| 16 lanes / 16 lanes | agrees | 44 | 33 | 202 |
| In pairs / in pairs | agrees | 191 | 4 | 262 |
| In 64 bit floats, rounded once / the same | agrees | 194 | 6 | 684 |
| **16 lanes / in pairs** (the header) | agrees | 44 | 4 | 261 |

It cannot be torch bit for bit. Within a few steps of a float of level, torch's own answer depends on its
vector width, on its own `exp` and `log` (with numpy's `log`, which like torch's is not always the nearest
float, the 44 are 8) and, for many timestamps, on the exact order of its `sum`: the last column is that
case, and no order tried is within 160 of 1500 there, where torch's own `sum` on the same terms is 5 off.
Those are scores built to be level to the last bits; off level, the header and torch agree. The test holds
300 level cases and 150 with 1500 small timestamps for which torch's answer did not depend on the lanes (4,
8 or 16) or on a step of each `exp`: about one in eight level cases built is dropped for that, and none of
the others. Exact arithmetic decides 15 of the 300 the other way, and a sum taken one after another 82 of
the 150.

**Agreement with the references**, measured on 2026-12-28 with transformers 5.23.0, torch 2.16.0 and
torchaudio 2.11.1:

| What | Against | Largest difference |
|---|---|---|
| Mel filters, 80 and 128 | `mel_filter_bank` | 8e-17 |
| Features, 80 and 128, six windows of a 35 second signal | the extractor's float64 path | 1.2e-7, one step of a float |
| The same | the extractor's float32 (torch) path | 1.7e-5, which is the distance between its own two paths |
| Resampling from 13 rates, 1000 to 192000 Hz | `resample` on float64 input | 6e-8, a float's rounding |
| The same | `resample` on float32 input | 5e-6 at 44100 Hz; up to 1e-3 at rates such as 16001 Hz, again the distance between torchaudio's own two paths |
| The rules, 400 cases | the three logits processors | the same tokens suppressed in every case |
| The timestamp rule within three float steps of level, 300 cases | `WhisperTimeStampLogitsProcessor` | the same in every case; exact arithmetic differs in 15 |
| The timestamp rule with 1500 small timestamps, 150 cases | `WhisperTimeStampLogitsProcessor` | the same in every case; a sum taken one after another differs in 82 |
| Resampling 44100 and 8000 Hz past the first block of 4096 samples (9000 and 4200 samples) | `resample` on float64 input | 1.5e-7 on every sample |

Not measured: real speech, a real model's tokens (S6), and any platform but Windows x64 and Linux x64.

**Tests**: `core/lib/onnx/eq/test/test_audio_input.cpp` and `test_whisper_rules.cpp`, built with `g++` in CI
on the Linux x64 leg where `test_phi3_sampling.cpp` is; both run again under the address and
undefined-behaviour sanitizers (the rules with ids and settings at the ends of a 64 bit integer). Their reference values are in `audio_goldens.h` and `whisper_goldens.h`,
written by `gen_goldens.py` from torchaudio and transformers for inputs made of whole numbers, so nothing in
them comes from the code under test. The transform is compared with its defining sum; one mel weight, a
tone's features and the resampler's pass and stop bands are worked out by hand in the test. A window's
features are checked at 45 places, by the sum of each mel row and, for two windows, by the sum of each of
the 3000 frames, so that a value in the wrong place fails: the test exchanges two frames, exchanges two rows
and moves every frame one late, and requires each to be caught.

**The tiny model**: `programs/regression/data/whisper`, written by `gen_tiny_whisper.py`, whose first
comment is its description. Half a second of audio is one byte of text, as up to eight tones; the encoder
finds the tones and the decoder says the bytes, with timestamps, a language, a no-speech score and `'!'`
when its caches are fed wrongly. The merged decoder's cached branch reads the audio from
`past_key_values.*.encoder.*` and returns Optimum's empty `present.*.encoder.*` of shape `[0, heads, 1, size]`.
`expected.json` holds what ONNX Runtime decodes for six scenes (one of three windows) with `transformers`'
features and logits processors; `variants/` has one graph that returns the encoder's cache whole and ten to
refuse. `hi.wav` and `french.wav` decoded by `audio_input.h` give the expected tokens through ONNX Runtime.

## Built: S4, S5 (the local recognizer) and S7

**S4, the token generator** (`token_generator.h`). A decoder with `encoder_hidden_states` must be the merged
decoder of Optimum's layout; the two-file layout, shared buffers and a missing encoder cache are refused when the
generator is made. `TokenGenerator->Start(ids, encoded)` takes the encoder's rows. The first pass feeds them and
keeps `present.*.encoder.*`; cached passes feed that cache as views, ask only for the decoder's presents and
check their lengths. `GetLogProbability` is the chosen token's log probability after the rules and penalties,
and `GetPromptProbabilities(ids)` the probabilities at the first prompt position, which language detection and
the no-speech score read.

**S5, `SpeechRecognizer`** (`local_models_speech.obs`), with `SpeechOptions`, `SpeechTranscript` and
`SpeechSegment`. `LocalTranscriber` (`ai_api_local.obs`) puts it behind `AiTranscriber`:

- It takes `language`, `translate`, `timestamps`, `temperature`, `seed` and `set:deadline_ms` (the request has no
  deadline of its own). The base class refuses a prompt, keywords and word timestamps.
- The model always runs with timestamps, so long audio is cut at them; the reply has segments only when the
  request asks for times. The reply's text is trimmed.
- Failures: unreadable audio, a temperature over 2, a bad deadline, an endpoint, a closed or unopened model are
  `CONFIG`; an unknown language, or translation on an English-only model, `UNSUPPORTED`; the deadline `TIMEOUT`;
  a failed run `PROTOCOL`, and so is a transcript cut off at the model's `max_length`, as the Gemini
  transcriber's is. `SpeechRecognizer` keeps such a transcript and says `length` in `GetStopReason()`.
- A WAV file goes to the decoder as it is, so one cut short is refused (the cloud adapters send what
  `AiAudio->ToWav` mends); only sizes a streaming writer left 0 are filled in first.
- `AiModels` does not open it, as it does not open `LocalSynthesizer`: `ai_api` does not link ONNX Runtime.
  `replay:` answers its recordings. Tested in `ai_speech_local_test`.

Known limits: silence can yield a stray word (the scores are reported, nothing is dropped); decoded audio is
held whole in memory.

- Folder: `onnx/encoder_model.onnx` and `onnx/decoder_model_merged.onnx`, or the pair the `encoder` and
  `decoder` settings name. A quantized graph is never picked by itself. The configuration files, the token ids
  and the graphs' inputs and outputs are checked before the model is used.
- Prompt: `<|startoftranscript|>`, language, task, and `<|notimestamps|>` without timestamps; an English-only
  model has no language or task.
- Windows: `openai/whisper`'s seek and segment rules, with greedy decoding by default. Each window's features are
  computed by themselves (see the first note under S3).
- A temperature above 0 draws from the scores; there is one draw per token and no `best_of`.
- `avg_logprob` is the mean over the tokens the model gave, the end token included.

**S7, MP3 and FLAC** (`audio_formats.h`). The format is told by the bytes. Both decoders are vendored
([third party](third_party_dependencies.md#audio-decoders)) and behave the same on every platform. A FLAC file
that decodes to another length than it states is refused. MP3 is decoded by `dr_mp3`, one Layer III frame at a
time, with LAME's gapless delay and padding removed. A change of sample rate is refused; a change between one
and two channels is read, each frame's channels averaged. MP3 states no sure length, so a cut file is read as
far as it goes, and junk after the last frame can cost that frame. LAME's end padding is at the end of the whole
stream, so a file that holds fewer samples than it states has only the rest of the padding removed. That is right
for a cut file. A file that lost frames from the middle states the same shortfall, and since the decoder finds the
next header where it looks for it there is nothing to tell the two apart: it keeps its padding (silence), which
costs less than cutting sound off a cut file.

Both are held to the limits of S3, and to one more: audio is held decoded, so past 10 minutes a compressed file
may decode to at most 1024 samples at 16 kHz for each of its bytes. Speech is under 20 a byte and libFLAC's
digital silence about 600; without the rule a FLAC file of
a few kilobytes could take 920 MB.

**Tests.** `programs/regression/local_models_speech.obs` on the tiny model: the six scenes, options, FLAC and
MP3, bad audio, deadline, threads, identity, the export variants and folders that must be refused, and an
English-only variant. `core/lib/onnx/eq/test/test_audio_formats.cpp` (in CI beside the other native tests, and
under the sanitizers): FLAC against the WAV it encodes, cut and damaged files; MP3 lengths and tones, tags,
rate and channel changes, truncation, garbage, files with no sound, oversized files and random damage. Both
pass on Windows x64 and Linux x64, and the native test with MSVC and MSYS2.

**Parity on real models** (2026-12-30, Windows x64, CPU, ONNX Runtime 1.22.1 on both sides; reference: ONNX
Runtime greedy decoding with transformers 5.23.0's logits processors and feature extractor and
`openai/whisper`'s window rules). The audio was Windows' English voices, silence, and French text read by an
English voice, up to 60 seconds, at 16 kHz and 44.1 kHz, WAV and FLAC.

| Model (`onnx-community`, commit) | Mel bins | Jobs the same | Largest difference: mel / `avg_logprob` / no-speech / language probability |
|---|---|---|---|
| `whisper-tiny.en` (`794207f`), English only | 80 | 10 of 10 | 2.9e-5 / 1.7e-5 / 3.6e-6 / none detected |
| `whisper-base` (`27a07b4`), multilingual | 80 | 15 of 15 | 2.9e-5 / 1.5e-5 / 7.4e-7 / 4.0e-7 |
| `whisper-large-v3-turbo` (`20ccdf3`), q4 encoder and decoder | 128 | 15 of 15 | 3.1e-5 / 6.1e-5 / 6.3e-14 / 1.5e-4 |

Each job compares the language, the text, the number of windows and output tokens, and every segment's times,
text and token ids. Four MP3 files (32 and 128 kbit/s, 16 and 44.1 kHz) transcribed by `whisper-base` also
gave the same segments, ids and length as the reference over ffmpeg's decoding of them. Not measured: recorded human speech, real non-English speech, features computed over
the whole recording (as `transformers`' long-form `generate` does), a GPU, macOS and ARM64.
