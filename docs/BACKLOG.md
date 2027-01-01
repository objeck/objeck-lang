# Backlog

Known issues that do not block a release. Release blockers are silently wrong results, crashes, lost data, and
valid code newly refused with no easy way around it. Everything else is listed here and worked off as other work
goes on. Remove an entry in the change that fixes it.
Behaviour kept on purpose is not listed here but in [LIMITS.md](LIMITS.md).

## Found in UAT (2026-12-29)

| Issue | What a user sees | Workaround |
|---|---|---|
| On Windows, a `Char[]` file read with room for one `Char`, or from a FIFO or terminal, still reads a character past U+FFFF as U+FFFD | That character is lost | Read into a buffer of two or more |
| `Console->ReadBuffer` into a `Byte[]` gives UTF-16 units in the default stdio mode, and 0x1A ends the input | Binary input arrives changed | `obr --objeck-stdio=binary` |
| A read timeout of `ReadWaitMs` has a floor of 30 s under a shorter wall budget | A server that never answers holds a 2 s run for 30 s | `SetBoundedModelCalls(true)` |
| A misspelled `LocalTextModel` setting on macOS counts as a CoreML setting | The open fails with a message about the error stream | Correct the spelling |
| Some vision inputs are accepted (a box of almost no size, landmarks far outside the picture) or refused with no reason (`SegmentationMask->Paint`) | A meaningless result, or `Nil` with no error | Check the inputs |
| The ONNX library cannot use a Hailo accelerator (no provider exists; LVS calls HailoRT itself with a compiled `.hef`). Deferred until after 2026.12.1 | Models on a Raspberry Pi 5 with a Hailo-10H run on the CPU | None |
| Inside a generic class, what a value cast to the class alone returns, `x := b->As(Cell); @v := x->Get()`, is taken as the class's own `T` (passing it to a method that takes `T` is refused) | A wrong type can be stored by code inside the class | Cast with type arguments |
| `deploy_msys2-ucrt.sh` and `deploy_msys2-clang.sh` need the ONNX Runtime DirectML NuGet package, which a fresh clone does not hold; CI builds neither | The build stops at the ONNX stage with "no Windows ONNX Runtime import library" | Restore the package first |

## Compiler

| Issue | What a user sees | Workaround |
|---|---|---|
| An array literal with a `?:` element that is indexed in place, `[no ? pup : dog][0]`, takes the wrong element type (also before this change) | The run ends with "Invalid object cast" | None known |
| Types are identified by name in parts of the generics code | Look-alike names are refused (a class named like another class's type parameter) | Rename one |
| A lambda without a written type on a value with several bounds uses the first bound | A compile error for a method of another bound | Write the lambda's type |
| A generic class cannot be a type bound | Compile error | Bound by a plain class or interface |
| `As(U)` to a method's own type parameter is checked against the bound of `U` only while the program runs, not against the type the call gives it: `Pick<U : Animal>(a : Animal) ~ U { return a->As(U); }` called as `Pick(cat)<Dog>` returns the `Cat` as a `Dog`, and `Fill<U : Animal>(a : Animal, into : Cell<U>)` puts it in a `Cell<Dog>`. The same for a cast to a class's type parameter inside a lambda (it runs on its closure, not the instance), for `As(T[])` on an array at `-opt s0` (refused at load above that), and in an instance whose type arguments are not known. A class's type parameter in a method is checked since 2026.12.1. Closing the rest needs the type arguments passed to a generic method as a hidden argument and kept in a closure (docs/DESIGN_GENERIC_CAST_CHECK.md) | A `Cat` is used as a `Dog`: the wrong method is called, and a field is read past the object's end | Check the object where it is made: take a `U`, not its bound, as the parameter |
| Probing a library parent's overloads leaks small records inside the compiler | Nothing visible | |
| With a `T : Dog` argument, `Pick(Mammal)` and `Pick(Animal)` are not ranked. Ranking them by the bound was tried for 2026.12.1 and taken out: every such call that compiled already went somewhere, and the ranking moved it without a word (to a child's method from its parent's, to another overload from the first declared after a leading exact argument, to `Pick(Base)` through an interface bound, to an overload from a local function value of the same name, and among boxed and generic overloads). Doing it needs those calls refused or kept first, and a comparison of every call that compiles today against the old compiler | Compile error ("Undefined function/method call", or "Ambiguous function/method call" beside a boxed argument, a leading exact argument or a parent's method) | Cast the argument |
| Among overloads that take a call's first arguments exactly, one that fits every argument at least as well as the other is called only where it was the one called before 2026.12.1 (the first declared): `Pick(1, ppp, pup)` with `Pick(Int, Mammal, Pup)` and `Pick(Int, Pup, Animal)` compiles with the first declared first and is refused the other way round | Compile error that depends on the order of declaration | Cast an argument |
| A cast of a generic object is checked for its type arguments (2026.12.1), except for an object made by reflection, a native library or the deserializer, one made from a method's own type parameter (`Cell->New(x)` with `x : U`) or in a function or lambda of a generic class from the class's type parameters, and an `As` on an array | Such an object passes as any `Cell<..>`. Closing the method type parameter gap needs a hidden argument at every generic method call (`docs/DESIGN_GENERIC_CAST_CHECK.md`) | Write the type arguments, `Cell->New(x)<Dog>`, where they are known |
| A `?:` or a `??` of two classes with a common parent, neither the other's, is not typed as that parent where no class is asked for: `x := c ? Cat->New() : Dog->New();` and `(c ? cat : dog)->Name()` are "Invalid cast between classes: 'Cat' and 'Dog'" (`a : Animal := c ? cat : dog;` works) | Compile error | Declare the variable, or cast one value, `c ? cat->As(Animal) : dog` |
| The default of a `??` is still converted to the receiver's class first where the receiver is of a type parameter and a class it is not of as it stands is asked for; a default that is of the class asked for and not of the receiver's then ends with "Invalid object cast" (also 2026.12.0). As an argument (`Take(named ?? other)` for a `Readable` parameter) a `??` of a `Named` receiver is refused, as `Take(named)` is | Run-time error | Declare the default with the class asked for, or cast the receiver, `named->As(Readable) ?? other` |
| A cast on a call's result left of `??` is checked but does not type the value: `x := Pick()->As(Child) ?? Child->New();` leaves `x` a `Plain`, and `x->OnlyChild()` is "Undefined function/method call" (also 2026.12.0; a cast on a variable there types it where the default is of the cast's class) | Compile error | Assign the cast to a local first |
| An argument that is a `??` whose receiver is cast and whose default is of another class is matched by the variable's class: `Take(named->As(Dog) ?? cat)` for a `Take(a : Animal)` and a `named : Named` is "Undefined function/method call", though each value is an `Animal` (also 2026.12.0) | Compile error | Declare a local, `a : Animal := named->As(Dog) ?? cat;` |
| A value cast to a type parameter on the left of `??` with a default of that parameter or `Nil` is refused where a class narrower than the bound is asked for: in a `Holder<T : Plain>`, `x : Other := @plain->As(T) ?? Nil;` is "Type parameter 'T' is not a 'Other'", though `x : Other := @plain->As(T);` is accepted and checked (`x : Other := @t;` is refused) | Compile error | Cast to the class asked for, `@plain->As(Other)` |
| A value of a type parameter stored to an element of an array of a class narrower than its bound is accepted and checked when the program runs, `others[0] := @t;` for a `T : Plain`, where `x : Other := @t;` is "Type parameter 'T' is not a 'Other'" (inside a `?:` or a `??` both are refused) | Inconsistent, checked at run time | Write the cast, `@t->As(Other)` |
| An argument that is a `?:` or a `??` with a value of a parent of the parameter's class is accepted and that value checked when the program runs: `TakeDog(c ? pup : animal)` compiles (as in 2026.12.0, where it was checked against `Puppy`), though `TakeDog(animal)` is "Undefined function/method call" | Inconsistent, checked at run time | Write the cast, `animal->As(Dog)` |
| A `?:` whose second branch is of a parent of the first's class is of the first's class where no class is asked for: `x := no ? pup : dog;` and `(no ? pup : dog)->Kind()` end with "Invalid object cast: 'Dog' to 'Puppy'" when the second branch is taken, and an overload is chosen for a `Puppy`. Typing it as the parent would change which overload existing programs call (2026.12.0 behaviour kept) | Run-time error | Declare the variable, `x : Dog := no ? pup : dog;`, or put the parent first |
| An element of a call's result, `Items()[0]->Pick(y)`, is called through the first bound of `T` that takes the call, where a variable of type `T` chooses among all its bounds (and refuses a tie). Making the two agree changes which method runs in programs that compile today | The first bound's method runs | Store the element in a `T` local first |

## Characters and saved data

| Issue | What a user sees | Workaround |
|---|---|---|
| A `Char` literal past U+FFFF is refused on Windows | Compile error | Use a `String` |
| A `Char` array literal with such a character is one element longer on Windows | Size differs between platforms | Use a `String` |
| `Char[]` to `String` and back stops at the first zero with `String->New(Char[])` | Shorter `String` (documented) | `String->New(array, offset, length)` |
| Data saved by 2026.12.0 or earlier does not say which platform wrote it | Old Linux data with a character past U+FFFF reads one character short on Windows | Save it again |
| A `String` over half a surrogate pair, its other half in spare room, saved on Windows and read elsewhere | The `String` gains the whole character | None needed in practice |
| On Linux and macOS, a `String` built from surrogate halves can match a `select` label it does not equal | Wrong arm, needs halves appended by hand | |
| The console test captures output through pipes, so the Windows terminal path is not checked | Nothing visible | |
| A `String` saved by an older release comes back with its text but not its spare capacity | Slightly slower appends | |
| On Linux and macOS, two file names that differ only in bytes that are not UTF-8 list as the same name | A delete by the listed name can act on a file whose name really holds the replacement character | Rename files to UTF-8 |
| `ReadLine` on a socket or pipe returns a line longer than 8191 bytes in pieces, and a Windows pipe can split a line written in two parts | One line reads as two | Join pieces until the line end, or read bytes |

## Runtime

| Issue | What a user sees | Workaround |
|---|---|---|
| An allocation that fails, in a program or for the result of a library call, ends the program and cannot be caught | `>>> Unable to allocate memory of size: N <<<` and exit status 1 | Work on the data in smaller pieces, or give the machine more memory |

## Speech adapters (`API.AI`)

| Issue | What a user sees | Workaround |
|---|---|---|
| There is no adapter for Google's `gemini-transcribe-1` speech recognition model; `GeminiTranscriber` asks a chat model to transcribe | The words of a Gemini transcript can be reworded, and it has no timestamps | Transcribe with OpenAI, Ollama or `LocalTranscriber` |
| `AiAudio->Save` and `VoiceReply->Save` write through a link, and over a file another program holds open, then write the old bytes back if that fails. If writing them back fails too, as under a file size limit below the old file's size, the recording is cut short | Only when two writes to the same file fail in a row | Save to a new name |

## AI models (`API.AI`)

| Issue | What a user sees | Workaround |
|---|---|---|
| Reasoning data, thought signatures and file links that one endpoint, key or tenant returned are still sent when the program passes that conversation to another one: Chat Completions `reasoning_content` (to the same address), OpenAI Responses items, Claude's content blocks, Gemini parts, steps and file URIs, and a file uploaded to Gemini and added with `GeminiFile->ToPart()` | The other tenant's provider is sent data that means something only to the first; it can refuse the call, and a gateway or compatible server can read it | Keep one conversation per endpoint, tenant and credential |
| OpenAI's image generation, shell and patch tools have no `AiHostedTool` kind | They are offered and read as raw items | `options->Set("tools", array)`; answer with `AiConversation->AddItem` |
| A custom or computer-use call of the OpenAI models has not been checked against the live API | The shape is from the documentation | |
| A streamed reply whose body ends only when the connection closes (no chunks, no length) is taken as whole once its finish reason has arrived, though the end of the body was not read | A connection cut just after the finish reason, or an error the server sent late, goes unnoticed | A server that frames its answer with chunks or a length, as the providers' own do |
| A whole reply with fewer candidates than `SetCandidateCount` asked for succeeds, while a stream of the same answer fails | `Generate` and `Stream` differ on the same answer | Count the answers when the number matters: `GetCandidates()` holds those after the first |
| `GeminiEmbedder` embeds one text or medium to a vector, and `SetTask` has `QUERY`, `DOCUMENT` and `NONE` only | No one vector for an image with its caption, and no classification, clustering or similarity task type, which the removed `Model->EmbedContent` had | Embed the parts one at a time, or derive a class from `AiEmbedder` that posts to `:embedContent` |
| A credential in a link with no scheme (`//host/x?sig=...`), or in a percent-encoded link inside another, is not found; a quote, backslash or angle bracket inside one ends the link there | All or part of it is in the log file | Register it with `Redactor->Add` |
| A value kept with `AiLog->Keep` is written with its links as they are | A credential in one is in the log file unless it is a registered key | Register it with `Redactor->Add` |
| A secret of one character, or a decoded one glued to other letters, is not struck | It can stay in a reply or a log | Register it with `Redactor->Add` |
| A header value the server echoes back is stored in the reply's text | The value is in the log file | Do not send secrets in headers with ordinary names |
| Two requests that differ only in a credential inside a URL (an image, document or MCP server address) are recorded the same | A replay can return the other request's reply | Keep the two in separate logs |
| Replay does not compare credentials, so a gateway that routes by credential under one model name records two tenants alike | A replay can return another tenant's recording | Keep one log per credential |
| A credential object whose `type` is a schema type name, such as `string`, is read as a schema | Its value is not taken for a credential, so an echo can be logged | Register it with `Redactor->Add` |
| `local_models_chat_template` exited 1 once under `OBJECK_GC_VERIFY=1 --gc-threshold=1m --jit=1`; 160 later runs on Windows and 800 on macOS passed. Two copies sharing one scratch folder, since fixed, give the same exit | A rare memory or JIT fault is not ruled out | Rerun with the whole output saved |
| A tool call whose arguments are not an object is a successful reply with `Nil` arguments, except `OpenAIModel`, which fails the reply (the adapters differ), and goes back in history as `{}` | A program that runs tools itself can run one with no arguments | Check `GetArguments()` for `Nil`; the agent already does |
| Another provider's tool calls replayed to Gemini 3 or later carry no `thoughtSignature`, which the API asks for | The request is refused | Keep a conversation with tool calls on one provider |
| `TextGenerator` itself, unlike `LocalTextModel`, opens a cpu session with a provider's options, with a warning on stderr | The options are not applied | Check stderr |
| `LocalTextModel->New` asks the ONNX library for its provider before it looks at the folder; with `libobjk_onnx` or a library it needs missing, the VM ends the program | No `IsOpen()` or `GetError()` to report it | Install the ONNX libraries the release ships |
| A stream whose reply ends at a stop token learns it from a step that gives no text, so `Close()` straight after the last piece reports `TRANSPORT` | A program that counts pieces and closes loses the reply | Ask `HasNext()` until it is false, or `GetReply()` |
| `LocalTextModel` looks at a file over 16 MiB in 64 blocks of it when the model opens, and hashes all of it at the first recorded or replayed call | A file rewritten between the two, with the same size and the same bytes in those blocks, is named as the model in memory | Do not change a model folder while it is open |
| `LocalTextModel` hashes its files once, at the first recorded or replayed call; only `SetChatTemplate` looks at the special-token files again | A file edited after that is not noticed; the model in memory and the log's identity stay as they were | Open the model again after changing its folder |
| With a `ModelCacheDirectory` of the caller's, CoreML keys the compiled graph by the model's path | A graph replaced in place can run as it was compiled before, under the new file's identity in a log | Clear the directory when a model's files change, or name none |
| The test of an empty `ModelCacheDirectory` does not make CoreML's open fail, and does not say which provider ran | On a Mac where CoreML opens the fixture, the cpu retry is not exercised | Exercised on a CoreML-default build without CoreML |
| On macOS, ONNX sessions other than text generation (vision, embeddings, `Phi3Session`) keep CoreML's compiled models on disk, keyed by the model's path | A model file replaced in place can run what was compiled from the earlier one | Clear `~/Library/Caches/objeck-onnx`, or pass an empty `ModelCacheDirectory` |
| `SetChatTemplate` while a logged call on the same `LocalTextModel` is under way on another thread can come between the log taking the settings and the prompt being rendered | The call is recorded under the earlier template's hash, and a replay with that template returns its reply | Set a template before sharing the model |
| `ep` `coreml` in a build of `libobjk_onnx` without CoreML, beside an ONNX Runtime that offers it, opens the session without CoreML | It runs on the cpu, and `GetSettings` and a log name `coreml` | Use a CoreML build, or name `cpu` |
| A numeric key of 1 to 7 digits split over two blocks of an answer that reads as JSON when joined stays in the kept body, in two halves | Needs a server that echoes the key inside JSON text; the reply body and a log can hold it | Use a longer key; treat bodies and logs as sensitive |

## Text generation (`API.LocalModels`, `API.Onnx`)

| Issue | What a user sees | Workaround |
|---|---|---|
| A local recording names the provider a session was opened with, not where each node ran (`ai_api_local.obs`) | A `dml` run that placed some nodes on the CPU is recorded as `dml`, and a strict replay can't tell it from one placed differently | None; it would need ONNX Runtime's profiling |
| On DirectML a graph run with a KV buffer written in place may leave the length of `position_ids` open (fixed KV, mask and `input_ids`): it is accepted, though the other lengths have to be fixed there (`kv_buffer.h`) | Nothing wrong: one position is fed a run, and the tokens are right (`kv_buffer_directml.obs`). Such a graph may run slower than one of fixed shapes | Fix the dimension with `free_dimension.<name>` |
| A folder's `past_present_share_buffer` is applied only to the decoder `genai_config.json` names (or a link to it): another graph built for the buffer, chosen with `model`, is run without it | Right tokens, slower: on DirectML such a `GroupQueryAttention` graph has no KV cache; on the CPU its cache grows | Name the decoder itself, or set `kv_share_buffer` |
| A folder whose named decoder asks for a buffer written in place but names a dimension otherwise than onnxruntime-genai does is refused by `TextGenerator` on DirectML, though the same graph without the folder's word opens and runs without a KV cache | The open fails with the `free_dimension.<name>` setting that fixes it; no Microsoft folder is like this | Add that setting, or `kv_share_buffer` `0` |
| `TextGenerator` opens a decoder named by the `model` option twice when the folder asks for a buffer written in place for it and its graph turns out to take embeddings (graphs named by `objeck_model.json` beside a `genai_config.json` with no `vision` entry) | A slower open | None needed |
| `programs/tests/local_models/kv_buffer_directml.obs`, the DirectML tests of the buffer written in place (device buffers, the fixed mask, the buffer's length), is run by hand: CI runs the CPU tests and the buffer unit test. So is what is done when there is no memory for a buffer (the same program with `OBJECK_ONNX_NO_KV_MEMORY=1`, which fails every allocation of one; a real shortage was not reproduced) | A change that breaks DirectML alone passes CI | Run it on a machine with a display adapter before a release |
| A stream on DirectML that finds no memory for its own buffer, as a second open stream may (Phi-3 Mini 4k: 1.6 GB each), is not run without the buffer: the session's shapes are fixed. Only the first buffer, at the model's open, falls back | The reply fails, with a message naming `kv_share_buffer` | Close a stream, or open the model with a smaller `kv_share_buffer`, or `0` |
| The DirectML tests step two generators in turn on one thread; two threads never run on one session at the same time | A fault only two overlapping runs show would pass | None |
| A decoder that none of the supported tokenizer families has (a longer `Replace` or a `ByteFallback` after `Fuse`, a step after a `Strip` of the end) is not decoded piece by piece | A stream gives the whole text at its end | Use `Chat` or `Complete` |
| A score of -Inf from the graph is taken as a masked token, on purpose (`token_generator.h`); only NaN and +Inf fail the reply | A broken graph that gives -Inf for some tokens of a row finishes, choosing among the others | None needed |
| Each `LocalTextModel->New` leaks a native mutex, which `Close()` does not free | A program that opens many models grows a little with each one | Open a model once and share it |
| With ONNX Runtime 1.22.1, a `GroupQueryAttention` graph gives wrong output on DirectML when its KV cache grows, so it is run without the cache. The cause is not found (a fixed buffer written in place may work) | Each token costs more than the one before; Phi-3 Vision writes about 2 tokens a second on an RTX 4090 | `ep` set to `cpu` for a long reply from a small model |
| A vision-language model runs its vision graph again for every picture of the conversation on every call | Later turns of a chat with pictures are slower (about 13 s a picture for Phi-3 Vision on a 16-core CPU) | |
| Phi-3 Vision's `cpu-int4` export on DirectML fails at the first token with ONNX Runtime's own error (`GroupQueryAttention`, "The parameter is incorrect") | An unclear message | `ep` set to `cpu`, or the `directml` export |
| ONNX Runtime 1.22.1 runs no decoder in its own format (`.ort`) on DirectML that was tried: an `Equal` node fails with "The parameter is incorrect" | The first reply fails | Use the `.onnx` file, or `ep` set to `cpu` |

## Segmentation and pose (`API.LocalModels`)

| Issue | What a user sees | Workaround |
|---|---|---|
| A mask too large to allocate ends the program: the VM exits when an `Int[]` cannot be allocated (`memory.cpp`), here a class per pixel (`opencv_class_map`), about 290 MB for 24 megapixels | The program stops with "Unable to allocate memory"; only when memory is nearly gone | Give the segmenter a smaller picture |
| MMPose `UDPHeatmap` exports of `heatmap` models are not read: MMPose samples the person's box with OpenCV's affine warp and blurs the maps another way than the Hugging Face ViTPose pipeline the built-in decoder follows, which moves points by a pixel or more, more at the picture's edge | Such a folder does not open with the built-in decoder | ViTPose exported from `transformers`; support needs its own sampler and blur, and a parity run against MMPose |
| MMPose `MSRAHeatmap` exports (many HRNet and SimpleBaseline ones) are not read | Such a folder does not open with the built-in decoder | ViTPose, or a `KeypointDecoder` of the program's own |
| Known difference, not a fault: a letterboxed picture's boxes and points are mapped back through the whole pixels it was resized to and pasted at. Ultralytics releases that map points back with one ratio and unrounded padding give other numbers (8.4.264, which parity was run against, agrees) | Under one pixel of the model's input, which is up to about 6 pixels of a 4032 wide picture at 640; a parity reference made with such a release fails the runner's 1 pixel limit | Make references with Ultralytics 8.4.264 or later |
| A raw head can be taken for an NMS export: `yolo-v8-pose` with two classes is as wide as an NMS export's people (`6 + 3 x points`), and `yolo-v8` with two as wide as its boxes. Rows that pass for NMS output refuse the model before `labels` are read | The call fails, asking for an export without NMS; no stock export does this | A decoder of the program's own |
| The segmentation reference script stops at a centre crop whose edges do not fall on whole pixels of the picture, as for a 4032x2260 photo | The MobileViT parity check does not cover a fractional crop; a test gap | Compare with pictures whose crop falls on whole pixels |
| Known difference for FP16 segmentation models: the library resizes the scores in FP32 and rounds to FP16 before comparing, which is what torch does up to 128 pixels a side; above that torch's CPU resize of FP16 works with less precision and is up to one FP16 step off | A pixel on a boundary between two near equal classes can differ from the reference (440 of 921,600 on one 1280x720 picture with SegFormer-b0's scores cast to FP16), so a parity run of an FP16 export fails the runner's limit | None needed; compare an FP32 export for parity |
| A segmentation output whose second and last dimensions both equal the number of labels is read the way the input is laid out (`ClassScoresDecoder`), which is wrong for a graph that takes channels first and gives them last | A plausible mask with scores from the wrong axes; no known export does this | A `SegmentationDecoder` of the program's own, which says the layout |
| A mask costs the picture's pixels times the model's classes, on one thread | With 150 classes, seconds for a phone photo (2 to 4 at 12 megapixels on a 7950X3D) | Segment a resized copy of the picture |

## Tokenizers and the text normaliser (`API.LocalModels`)

| Issue | What a user sees | Workaround |
|---|---|---|
| A clean-up pattern with thousands of alternatives checks each of them at every character | A `tokenizer.json` written to do it is very slow on long text | Use model folders from a source you trust |
| A Metaspace step with `"add_prefix_space": false` and no `prepend_scheme` is refused, as `tokenizers` 0.22.2 and 0.23.3 refuse it | The tokenizer does not open | Add `"prepend_scheme": "never"` |
| A stream holds the text so far to the decoder step limit (4,194,304 characters), also where later tokens would shorten it | A custom decoder that writes that much and then takes it back fails while streaming and not in one `Decode`; no published model family does | `Decode` all the ids at once |
| A measure before a noun keeps the plural after anything but "a" or "an" | "the 10 kg bag" reads "the ten kilograms bag" | Write the measure in words |
| `TextNormalizer` takes a `.` or `,` that ends a quoted web address for the sentence's (a quoted path ending in `!` or `?` is left as written) | A path that ends in one is said without it | Write the address without quotes |

## Local speech output (`API.Onnx` voice generator)

| Issue | What a user sees | Workaround |
|---|---|---|
| What a graph does inside one run is not bounded. `voice_generator.h` checks what the two graphs declare and what they return, and holds its own memory to the frame cap and the cache limits (`voice_rules.h`), but a graph with the right signature can still allocate a huge tensor or loop for a long time inside ONNX Runtime before anything comes back. A run has no deadline: nothing in this library sets ONNX Runtime's terminate flag yet. The other local-model classes have the same limit | A graph from an untrusted source can exhaust memory or hang on its first sentence | Load speech models from a source you trust, as with any model |
| A seed gives the same audio only on the same ONNX Runtime version and thread count: the noise is the same everywhere, the runtime's arithmetic is not (1 step of 16-bit PCM between thread counts, up to 32 between 1.22.1 and 1.32.0) | Audio that is equal to the ear and not to the byte | Compare with a tolerance |
| The decoder's working memory grows with the sentence (the process peaks near 1.5 GB for 40 seconds of speech on Phonon 31M), and after a long sentence the runtime's arena can keep it until the next sentence or the close. It does not add up from sentence to sentence | A process that spoke one very long sentence stays large until it speaks again | Speak sentence by sentence; pass a frame limit for text that is not split |
| `VoiceSynthesizer` returns the audio of a whole text at once | The first sound waits for the last sentence | Speak a sentence at a time |

## Generic cast check tests

| Issue | Effect | Workaround |
|---|---|---|
| The threaded cast test does not show that the inline allocation path ran, or grow the type table per thread | Nothing visible | |

## Model store and cache

| Issue | Effect | Workaround |
|---|---|---|
| `ModelCache.Remove` checks file names, not contents | A hand-edited cached file is removed with the model | Keep edits outside the cache |
| An ORT-format graph (`.ort`) is not read for external weight files | Such weights are not checked against the lock | Lock them in the same variant as the graph |

## Vision

| Issue | What a user sees | Workaround |
|---|---|---|
| A failed ONNX session open can leave the native session allocated when registering it runs out of memory | Memory stays held until the program ends; older than this release | None |
| `FaceDetector->Detect` then `FaceEmbedder->EmbedAll` decodes the picture twice | About 6 ms more per picture on DirectML than the old class | None needed on the CPU |
| YOLO output on DirectML is read and decoded in Objeck | Detection takes 3 to 9 ms longer than the old class on DirectML | Run on the CPU, or keep the old class for now |
| On ARM64 the three OpenCV-linear cases of `local_models_vision_image` compare two sums, not the bytes | A wrong tensor that keeps both sums would pass there | |

## Vision-language

| Issue | What a user sees | Workaround |
|---|---|---|
| The DirectML comparison in `local_models_vlm` passes when both probe graphs fail to open | A broken DirectML open would be read as a machine with no adapter, and its checks skipped with a note | None needed. Telling the two apart needs a signal of its own |
| A picture within 32768 pixels a side is decoded whole, whatever its pixel count: a 16384 by 16384 transparent PNG takes about 1.8 GB before it is resized | High memory use, or a failed allocation on a small machine | Make very large pictures smaller first |
| `do_convert_rgb: false` in a vision-language model's processor settings is not read; pictures are always converted, transparency over white | A custom folder's setting has no effect; the published folders ask for the conversion | Convert pictures as you want them first |
| The Phi-3 Vision pixel reference follows the same crop and padding rules as the library, written again | A shared mistake in them would pass | None needed |

## Local models: wrong input

| Issue | What a user sees | Workaround |
|---|---|---|
| Phi-3 Vision on the CPU runs a whole prompt in one pass, so memory grows fast with its length: 7.5 GB at 2,000 words, 12 GB at 4,000, over 80 GB at 20,000. The context it allows is 87,381 tokens. The KV cache alone is about 0.8 MB a token; feeding the prompt in pieces (`token_generator.h`) would bound the rest | The machine swaps, or the run fails after a long wait | Keep prompts short, or lower `max_position_embeddings` in the folder's `config.json` |
| With `ep` set to `coreml`, `qnn` or `vitisai`, an unknown option key goes to ONNX Runtime, which may pass over it with nothing said (cpu and DirectML warn; CUDA and TensorRT refuse) | A misspelled option does nothing | Check the spelling |
| Opening local model sessions without `Close()` keeps them until the program ends (about 100 MB and 46 threads for a small classifier) | Memory and threads grow in a loop | Call `Close()` |

## Voice generator

| Issue | What a user sees | Workaround |
|---|---|---|
| The voice generator takes only the newest block of a flow output; an export that revised earlier frames would be heard without the revision | Not the case for Phonon |  |
| The voice generator checks the whole cache for bad values on every step | Long sentences may be slower; not measured | Shorter sentences |

## OpenAI adapter

| Issue | What a user sees | Workaround |
|---|---|---|
| A key a service echoes in two halves across a paused turn is masked in the result but stays in two pieces in each step's reply and in the log; replaying may join them | Only if a service echoes your key in pieces | Treat logs as sensitive |
| A time limit, `StoredResponse->Wait` included, does not cover the name lookup: the socket calls the system resolver before the deadline applies | A call can outlast its timeout while DNS is slow or down | None; bounding it is VM work (`win32.cpp`, `posix.h`) |
| A chat stream that sent a spoken transcript before written text would hand out both | Only if a service sends both, in that order; OpenAI is not known to | Read `GetReply()->GetText()`, which is right |
| `GetRequestBody()` masks prose that reads like a credential, `Bearer instrument` among it | A recorded prompt that defines such a phrase loses it in the kept request; what is sent and the reply are right | Keep your own copy of the prompt |
| An endpoint's credential header changed while a call is in flight is struck from that call's reply, though it was never sent | Only if the reply holds the new value's words | None needed in normal use |
| A download is held twice as it is read, as in 2026.12.0, and more while the receive buffer grows by doubling (2026.12.0 read a known length into one array) | A large `OpenAIFiles->Download` can run out of memory on a small machine, which ends the program | Give the worker room for three times the file. Avoiding it takes a download to a file, or a VM call that shortens an array |
| A request's own raw `tools` list takes the place of its typed tools on Anthropic, Ollama, Gemini and Chat Completions (the Responses API gets both) | Tools added with `AddTool` are not offered when the same request sets raw `tools`; on Anthropic and Gemini, naming one in `tool_choice` then fails at the server, not before sending | Put every tool in one of the two lists |
