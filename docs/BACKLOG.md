# Backlog

Known issues that do not block a release. Release blockers are silently wrong results, crashes, lost data, and
valid code newly refused with no easy way around it. Everything else is listed here and worked off as other work
goes on. Remove an entry in the change that fixes it.

## Compiler

| Issue | What a user sees | Workaround |
|---|---|---|
| Types are identified by name in parts of the generics code | Look-alike names are refused (a class named like another class's type parameter) | Rename one |
| A lambda without a written type on a value with several bounds uses the first bound | A compile error for a method of another bound | Write the lambda's type |
| `b->As(T)->Pick(1)` on a class type parameter is refused | Compile error | Assign to a local of type `T` first |
| A lambda returning `T` in a class `G<T : Dog>` is refused with "Mismatch function return types" | Compile error | Return the bound type |
| A generic class cannot be a type bound | Compile error | Bound by a plain class or interface |
| `As(T)` for a method's own type parameter is not checked while the program runs | A wrong cast is found later than it should be | |
| `Pick<T : Named>(Int) ~ T` wins `Pick(1)<Cat>` over `Pick(Float) ~ Cell<Cat>` though `Cat` is not `Named` | Compile error | `Pick(1.0)<Cat>` |
| Named arguments stay ambiguous between overloads that differ only in the class of an array (`Dog[]`, `Cat[]`) | Compile error | Pass them by position |
| Probing a library parent's overloads leaks small records inside the compiler | Nothing visible | |
| A map literal's error for an indexed element names the array instead | Confusing message | |
| A written type such as `Pick(1)<Dog>` does not choose between overloads that return `Cell[]` | Compile error | Write the argument's exact type |
| A named call that fits no overload says it is ambiguous | Confusing message | |
| `Pick<T>(T, T)` wins over `Pick(Animal, Animal)` for two type parameters with the same bound, then fails "Invalid cast between generics" | Compile error | Cast the arguments to the bound |
| Among overloads that tie, those whose first parameters are the arguments' own types are picked by order of declaration: `Pick(Int, Mammal, Animal)` before `Pick(Int, Animal, Mammal)` for `(1, dog, dog)`. Without the `Int` the call is refused | The method declared first runs; from a library the order may be another | Cast an argument |
| An overload of a child that ties with one of its parent's is not refused: the parent's is called (`Far(Animal, Mammal)` in the child, `Far(Mammal, Animal)` in the parent, two `Pup`s) | The parent's method runs | Cast an argument |
| A written type does not choose between named calls whose argument orders differ | Compile error | Pass the arguments by position |
| A cast of a generic object is checked for its type arguments (2026.12.1), except for an object made by reflection, a native library or the deserializer, one made from a method's own type parameter (`Cell->New(x)` with `x : U`) or in a function or lambda of a generic class from the class's type parameters, and an `As` on an array | Such an object passes as any `Cell<..>`. Closing the method type parameter gap needs a hidden argument at every generic method call (`docs/DESIGN_GENERIC_CAST_CHECK.md`) | Write the type arguments, `Cell->New(x)<Dog>`, where they are known |
| `Runtime->Copy` between arrays of different classes reports "Undefined function/method call" | Unclear message | Copy arrays of one class |
| An array that fits no overload reports "Undefined function/method call" from source, but the array message from a library | Unclear message | |
| `box->Items()[0]->Age()` fails when `Age` comes from the second bound of `T` | Compile error | Store the element in a `T` local first |
| With a `T : Dog` argument, `Pick(Mammal)` and `Pick(Animal)` are not ranked | Compile error | Cast the argument |
| A named call counts an overload that its generic bound rules out | Compile error, "more than one overload" | Pass the arguments by position |
| The JIT releases the base register before loading the value in a copy to instance or class memory (both back ends); no compiler output is known to emit it | A crash, if it did | None known |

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
| The test of copying between object arrays checks only one copied element | Nothing visible | |
| `Console->ReadLine` still stops at a zero byte (files, sockets and pipes do not) | The rest of that line is lost | Read bytes instead |
| On Linux and macOS, two file names that differ only in bytes that are not UTF-8 list as the same name | A delete by the listed name can act on a file whose name really holds the replacement character | Rename files to UTF-8 |
| `ReadLine` on a UDP socket keeps the first 8191 bytes of a larger datagram | The rest is lost | Use `ReadBuffer` with a large buffer |
| `ReadLine` on a socket or pipe returns a line longer than 8191 bytes in pieces, and a Windows pipe can split a line written in two parts | One line reads as two | Join pieces until the line end, or read bytes |

## Model cache

| Issue | What a user sees | Workaround |
|---|---|---|
| A download that puts a snapshot back while `ModelCache->Remove` is deleting it can lose that snapshot's records and manifest | It is listed as unverified, and is not trusted offline | Fetch it again online |

## AI library tests

| Issue | Effect | Workaround |
|---|---|---|
| The key-echo test does not check that a short key inside a longer word is left alone | Nothing visible | |
| No test feeds the speech calls malformed or repeated-member JSON that only `IsJsonObject` would catch | Nothing visible | |
| The repeated-member transcript test does not inspect the reply body for the short key | Nothing visible | |
| The older `openai` and `ollama` libraries, the RAG adapters and `HubClient->SetToken` likely drop a key or token with a trailing space or newline (read from code, not tested) | The call goes out without it and is refused | Trim the value |
| The save race test, the old-header replay checks and the `HTTPS://` test accept more than they should (stale file, any reply text, a connection with no request) | Nothing visible | |
| The `ai_request_test` credential-echo and strict-tool checks can pass with broken behaviour | Nothing visible | |

## AI models (`API.AI`)

| Issue | What a user sees | Workaround |
|---|---|---|
| A streamed reply whose body ends only when the connection closes (no chunks, no length) is taken as whole once its finish reason has arrived, though the end of the body was not read | A connection cut just after the finish reason, or an error the server sent late, goes unnoticed | A server that frames its answer with chunks or a length, as the providers' own do |
| A streamed interaction hands out its pieces as they arrive, and its reply joins the steps in the order of their indices | When steps arrive out of order, what `Next()` gave reads in another order than `GetReply()->GetText()` | Use the text of `GetReply()` |
| A Gemini reply ending with `ESCALATION` or `PUP_LIMITED_DISABLED` (and `NO_IMAGE`, `IMAGE_OTHER`, `CONTINUATION`) is a success with stop reason `other`, even with no content | A refused, account-limited or cut-off answer can look like an empty success | Check `GetRaw()` for `finishReason` when the reply is empty |
| A Gemini stream hands out the text of the event that also says the answer was broken (`MALFORMED_FUNCTION_CALL` and the like) | `Next()` shows text that the reply then fails | Check the reply before keeping what was shown |
| The `rag_model` example sends a tool call with unusable arguments back to Gemini as it was | Gemini may refuse the next request | Start the turn again |
| A Gemini candidate with a blocked safety rating and a broken finish reason is a success with stop reason `filtered` | A caller that checks only `IsOk()` accepts an empty answer | Check the stop reason |
| `gemini_http_test`: the raw `stream` checks would also pass for a wrong wire type or a stream that fails after its first piece | A regression there could go unnoticed | None |
| `AnthropicModel` and `OllamaModel`: a raw `messages`, `system` or `stream` set on the model replaces what the request says | The request's own turns or instructions are not the ones sent | Set those on the request, not raw on the model |
| `AnthropicModel`: text that follows a tool call in one reply is listed ahead of the call, unless the reply also has thinking, citations or another kind of block | `GetParts()` and the next turn's history carry the text in another order than it was sent | `GetRaw()` keeps the order |
| A Gemini thought part that carries inline image data is read as an empty thinking part | The image is not in `GetParts()` or `GetMedia()` | Read its bytes from `GetRaw()` |
| `CachedContent->Create` leaves out a `cachedContent` member set raw on the model, without saying so | The new cache is not built on the one named | Put the text to be cached in the request |
| A whole reply with fewer candidates than `SetCandidateCount` asked for succeeds, while a stream of the same answer fails | `Generate` and `Stream` differ on the same answer | Count the answers when the number matters: `GetCandidates()` holds those after the first |
| `GeminiEmbedder` embeds one text or medium to a vector, and `SetTask` has `QUERY`, `DOCUMENT` and `NONE` only | No one vector for an image with its caption, and no classification, clustering or similarity task type, which the removed `Model->EmbedContent` had | Embed the parts one at a time, or derive a class from `AiEmbedder` that posts to `:embedContent` |
| A short gateway key that is also a word of the protocol, such as `filter`, is struck from the answer before it is parsed | A field of the reply (a stop reason, a type) can read `[redacted]`, and the reply fails or loses a value | Use a key that is no protocol word |
| `ParseBody`, which is public, does not take keys out of what it reads; only a reply that came through `Generate` is cleaned | A key in a body a program parses itself stays in the text | Pass the text through `Redactor->Scrub` |
| A query on an endpoint's base address lands before the path the model adds (`.../v1?x=1/chat/completions`) | The server gets a wrong path | Put nothing after the path of a base address; use `AddHeader` |
| A quote character inside a secret of an address can leave part of it in a replay's mismatch message | Part of the secret in an error text | Percent-encode it, or give the credential with `AddHeader` |
| An endpoint written `user:pass@host`, or `[::1]:port`, is not understood by the `Url` class | The request goes nowhere or to a wrong host | Use a header for the credential; use `127.0.0.1` or `localhost` |
| One `AiLog` serves one agent run at a time: a model call made directly on the log from another thread while the run is on, or still out when a run starts, is refused, not queued | That call fails with a CONFIG error; one that was already out has been sent, and its answer is dropped | Give the model a log of its own, or wait for the run |
| With `SetUnordered(true)` an agent's run still takes the next unused events in recorded order | A run replayed before a direct call that was recorded before it stops with `replay_mismatch` | Replay the earlier direct calls first, or give the agent a log of its own |
| A credential in a link with no scheme (`//host/x?sig=...`), or in a percent-encoded link inside another, is not found; a quote, backslash or angle bracket inside one ends the link there | All or part of it is in the log file | Register it with `Redactor->Add` |
| A link's parameter is judged by its name, so `?pageToken=`, `?sort_key=`, `?code=` or `?key=YOUR_API_KEY` counts as a credential | A call whose reply held such a link can't be replayed | None; the live call is not changed |
| A value kept with `AiLog->Keep` is written with its links as they are | A credential in one is in the log file unless it is a registered key | Register it with `Redactor->Add` |
| A version 2 tape whose address secret ends in punctuation (`.`, `,`, `)`, `]` and the like) fails strict replay | The run stops with `replay_mismatch` | Record again, or `SetCheckSettings(false)` |
| A version 2 tape whose address secret was already recorded as `[redacted]]` fails strict replay | The run stops with `replay_mismatch` | Record the tape again |
| The test that re-saves an old tape accepts any reply text | Nothing visible | |
| A decoded address secret that is a word of the protocol (`%6Dessage`) or a short number is struck from the answer before it is parsed | The call fails as a protocol error | Give the credential with `AddHeader` |
| Two endpoint header values that differ only in a secret inside a URL are recorded the same | A replay can return the other route's reply | Keep the two in separate logs |
| A secret of one character, or a decoded one glued to other letters, is not struck | It can stay in a reply or a log | Register it with `Redactor->Add` |
| A header value the server echoes back is stored in the reply's text | The value is in the log file | Do not send secrets in headers with ordinary names |
| Replay compares a header value as given, not as trimmed for sending | A value that differs only in surrounding spaces stops with `replay_mismatch` | Give it the same way both times |
| A header value shaped like a log's own mark, or a custom model naming `headers` with an escaped letter, is recorded as written | The value is in the log file | None needed in ordinary use |
| Two requests that differ only in a credential inside a URL (an image, document or MCP server address) are recorded the same | A replay can return the other request's reply | Keep the two in separate logs |
| Replay does not compare credentials, so a gateway that routes by credential under one model name records two tenants alike | A replay can return another tenant's recording | Keep one log per credential |
| A recording with `RagClipImageEmbedder` reads each image once to identify it and again to encode it | An image changed between the two reads is recorded with the other content's vector | Do not change images while they are embedded |
| The playground's source check does not look inside string interpolation | A refused name written in `{$(...)}` with a comment in it, or with blanks around its dots, passes the check; the sandbox itself is unchanged | None needed: the container is the boundary |
| A model that returns the same `AiReply` object twice gives it the later request's schema | `GetJson` on the earlier reply checks the wrong schema | Return a new reply for each call |
| A replay in a new process does not know a key the recording process had registered, when an embedding input contains the model's own key | The replay stops as a mismatch | Keep keys out of what is embedded, or register the key with `Redactor->Add` before replaying |
| A recorded stream keeps the reply put together from its events, not the events (by design: a key split across pieces can't be masked in them), and a stream that fails keeps no answer text | A log can't show where the pieces broke or what a failed stream had sent, and members of a piece that the reader does not gather are not in it (Anthropic and Ollama alike) | Call without streaming, or capture at a proxy |
| `GetJson` validates against the schema object the caller gave, not a copy | Changing the schema after the call changes the answer | Do not change a schema object after using it |
| A recording made with `SetLenient(true)` replays also where the current model would not drop the same options | The replayed reply was made without options the call now says it sends, or the reverse | Compare `GetDropped()`, or record again after changing what a model supports |
| A tool result part that holds itself, directly or through another, overflows the stack when the request is logged or checked | The program crashes | Do not add a part to itself |
| A registered secret split across two request parts is recorded as one mark, so two different splits look alike | A replay can return the other request's answer | Keep a secret in one part |
| A registered secret with non-ASCII characters is not found inside reply media | The secret is in the log file | Use ASCII keys |
| A short numeric registered key that equals a model call's token count makes the recorded event read as damaged (`'input_tokens' is not a whole number`) | That call can't be replayed, and the message does not say why | Do not register short numbers |
| Agent replay does not apply the unsupported-field check a live call applies | A recorded success replays on a model that would refuse | None needed for a true replay |
| A value of a reply under a name such as `token` or `next_token` counts as a credential, also when it is a cursor; only `page_token`, `next_page_token`, `sync_token` and `continuation_token` are kept | That call can't be replayed; the live call is not changed | Give the argument another name, such as `page_token` |
| A log made before the paging cursor names were kept, with one in what the program sends (a prompt, a tool's schema), no longer replays | The replay stops with `replay_mismatch` | Record again |
| A credential object whose `type` is a schema type name, such as `string`, is read as a schema | Its value is not registered, so an echo can be logged | Register it with `Redactor->Add` |
| A citation or image address is read as prose, so trailing punctuation of a token is left out | Part or all of an odd token stays in the log | None needed for usual tokens |
| A log made by an earlier 2026.12.1 build with a link credential in a prompt no longer replays, and the mismatch shows the recorded text | The replay stops; the credential was already in that log | Record again |
| The held-file Save test keeps the `.tmp` it expects and does not check that the reader opened | Test gap | |
| A tool argument named `token` beside a number named `logprob` is taken for a log probability | The value is saved in the log as written | Name the argument otherwise |
| `local_models_chat_template` exited 1 once under `OBJECK_GC_VERIFY=1 --gc-threshold=1m --jit=1`; 160 later runs on Windows and 800 on macOS passed. Two copies sharing one scratch folder, since fixed, give the same exit | A rare memory or JIT fault is not ruled out | Rerun with the whole output saved |
| A tool call whose arguments are not an object is a successful reply with `Nil` arguments, in all four adapters, and goes back in history as `{}` except to Gemini | A program that runs tools itself can run one with no arguments | Check `GetArguments()` for `Nil`; the agent already does |
| Another provider's tool calls replayed to Gemini 3 or later carry no `thoughtSignature`, which the API asks for | The request is refused | Keep a conversation with tool calls on one provider |
| A key that is percent-encoded and also split between two stream pieces is struck from the finished reply but not from the pieces as they are handed out | The encoded key can be read from the pieces | Read the finished reply where a server might echo the key |
| A Gemini reply with `"content": null` is accepted whole and refused when streamed | The two calls differ for the same answer | None needed; no such reply has been seen |
| `TextGenerator` itself, unlike `LocalTextModel`, opens a cpu session with a provider's options, with a warning on stderr | The options are not applied | Check stderr |
| `LocalTextModel->New` asks the ONNX library for its provider before it looks at the folder; with `libobjk_onnx` or a library it needs missing, the VM ends the program | No `IsOpen()` or `GetError()` to report it | Install the ONNX libraries the release ships |
| An `Agent` with a log identifies a `LocalTextModel` before the time of the call starts, the first time | That call can take some seconds longer than its limit | None needed; it is done once for a model |
| A stream whose reply ends at a stop token learns it from a step that gives no text, so `Close()` straight after the last piece reports `TRANSPORT` | A program that counts pieces and closes loses the reply | Ask `HasNext()` until it is false, or `GetReply()` |
| The `LocalTextModel` path that opens with CoreML and else on the cpu has not run on a Mac | The open could behave otherwise than written | Name `ep` |
| `LocalTextModel` looks at a file over 16 MiB in 64 blocks of it when the model opens, and hashes all of it at the first recorded or replayed call | A file rewritten between the two, with the same size and the same bytes in those blocks, is named as the model in memory | Do not change a model folder while it is open |
| `LocalTextModel` hashes its files once, at the first recorded or replayed call; only `SetChatTemplate` looks at the special-token files again | A file edited after that is not noticed; the model in memory and the log's identity stay as they were | Open the model again after changing its folder |
| With a `ModelCacheDirectory` of the caller's, CoreML keys the compiled graph by the model's path | A graph replaced in place can run as it was compiled before, under the new file's identity in a log | Clear the directory when a model's files change, or name none |
| ONNX Runtime passes over a `session_config.` key it does not know, and only the switches this library lists are checked for `0` or `1` | A misspelled key, or a new ORT switch, is taken and does nothing | Check the key against `onnxruntime_session_options_config_keys.h` |
| The test of an empty `ModelCacheDirectory` does not make CoreML's open fail, and does not say which provider ran | On a Mac where CoreML opens the fixture, the cpu retry is not exercised | Exercised on a CoreML-default build without CoreML |
| `File->ModifiedTime`, `CreateTime` and `AccessedTime` end the VM for a time of 0 and for a file that is not there | A program that asks cannot go on | Ask `File->Exists` first; a time of 0 cannot be asked about |
| `File->Seek` moves from where the reader is, and its documentation says it seeks to a point | A second seek lands elsewhere | `Rewind()` first, or seek by the difference |
| A chat template that writes the digits `LocalTextModel` stands in for a message passes its check for a message that is those digits | The message is not read by the template; the prompt holds its words all the same | None needed |
| Finding the weight files a graph names reads the whole graph, which for one that holds its weights (786 MB) took 5 s, and 69 s with `--jit=off` | The first recorded or replayed call is slow | None needed; it is done once for a model |
| A `LocalTextModel` log records the session's settings as given, thread counts and any paths among them | It replays strictly only with the same values | `AiLog->SetCheckSettings(false)` |
| On macOS, ONNX sessions other than text generation (vision, embeddings, `Phi3Session`) keep CoreML's compiled models on disk, keyed by the model's path | A model file replaced in place can run what was compiled from the earlier one | Clear `~/Library/Caches/objeck-onnx`, or pass an empty `ModelCacheDirectory` |
| With `AiLog->SetCheckSettings(false)`, a `LocalTextModel` replay is answered from the log before the model looks at whether its folder changed while it was open | Such a change does not fail the replay | Leave the check on, or open the model again |
| `ai_model_real.obs` checks the folder's sampling defaults in the request the log records, not in the generator's own draws | A generator that drew with other settings than the request says would pass it | The decoder tests in `local_models_ai_model.obs` check the draws themselves |
| `SetChatTemplate` while a logged call on the same `LocalTextModel` is under way on another thread can come between the log taking the settings and the prompt being rendered | The call is recorded under the earlier template's hash, and a replay with that template returns its reply | Set a template before sharing the model |
| A chat template that writes the clock to the second (`strftime_now("%S")`) can differ between `LocalTextModel`'s two renders of a conversation | A call that crosses a second is refused as if the template had changed a message | Set a template without the seconds, or send the call again |
| `ai_model_real.obs` compares a streamed reply's text, usage and stop reason, not how many pieces it came in | A stream that held the whole reply back would pass it | The decoder tests in `local_models_ai_model.obs` require several pieces |
| `search.random_seed` of `genai_config.json` is neither applied nor refused | Each call without a seed of its own draws with a new one | Set the seed on the call or the model |
| `ep` `coreml` in a build of `libobjk_onnx` without CoreML, beside an ONNX Runtime that offers it, opens the session without CoreML | It runs on the cpu, and `GetSettings` and a log name `coreml` | Use a CoreML build, or name `cpu` |
| `LocalTextModel` takes a `</think>` that starts a line of an earlier answer for the end of its reasoning, also when the answer only quotes it there | A template that cuts reasoning leaves out what came before it, and the call is not refused | Keep a quoted tag off the start of a line |
| On Linux and macOS, a graph that names weight files differing only in case (`weights.bin`, `Weights.bin`) has them taken for one file by `LocalTextModel`'s identity | The first recorded or replayed call fails, though nothing changed | Give the files names that differ in more than case |
| `LocalTextModel` refuses a chat template that changes a turn's words other than as `tojson` or a `</think>` cut does, or that writes other text around a turn depending on what it says | A conversation fails that the template would render with `TextGenerator` | Send a completion, or set a template that writes the words as they are |

## Text generation (`API.LocalModels`, `API.Onnx`)

| Issue | What a user sees | Workaround |
|---|---|---|
| `TokenGenerator->New` does not release the generator or its hold on the session if the handle table fails to allocate (`token_generator.h`) | Memory is kept until the program ends; only when it is out of memory | None needed |
| `AnthropicModel->ParseStream` takes more comment lines after `message_stop` than a live stream does | A recorded body that a live call would refuse is read | None needed |
| A decoder that none of the supported tokenizer families has (a longer `Replace` or a `ByteFallback` after `Fuse`, a step after a `Strip` of the end) is not decoded piece by piece | A stream gives the whole text at its end | Use `Chat` or `Complete` |
| With a decoder that strips the end of a text (`Strip` after `Fuse`), a special token after a stripped character is placed before it when a stop string with that token is looked for | Such a stop string, one that spells the stripped character before the token, is missed | Leave the character out of the stop string |
| A score of -Inf from the graph is taken as a masked token, on purpose (`token_generator.h`); only NaN and +Inf fail the reply | A broken graph that gives -Inf for some tokens of a row finishes, choosing among the others | None needed |

## Generic cast check tests

| Issue | Effect | Workaround |
|---|---|---|
| No test shows that the optimizer leaves a factory using its class's type parameter as a call | Nothing visible | |
| The threaded cast test does not show that the inline allocation path ran, or grow the type table per thread | Nothing visible | |

## Model store and cache

| Issue | Effect | Workaround |
|---|---|---|
| A junction at a cached repository's `snapshots` folder is followed by repair | Repairs the cache where the link points |  |
| `ModelCache.Remove` can stop halfway on a read-only subfolder | Returns false with the model partly removed | Make the folder writable, remove again |
| `ModelCache.Remove` checks file names, not contents | A hand-edited cached file is removed with the model | Keep edits outside the cache |
| `ModelStore` finds a graph's external weights only where the graph writes the key `location` before its value | Weights of a graph that writes the value first are not checked against the lock | Lock the weight files in the same variant as the graph |
| Graph metadata with the key `location` is read as an external weight file | A valid graph is refused, naming a file that is not there | Rename the metadata key |
| External weight file names are matched ignoring case on every platform | On Linux a file that differs only in case counts as the graph's | Keep one spelling |
| An ORT-format graph (`.ort`) is not read for external weight files | Such weights are not checked against the lock | Lock them in the same variant as the graph |
| A lock entry with the right hash but a wrong size leaves the download cached | Only after editing the lock by hand | Correct the size |
| A `\\?\` cache folder gets `/` in file paths | Downloads into it fail, as before | Use a plain path |
| `HubClient` re-reads Git-backed files to write its manifest on every call | Slower repeat calls for large text files |  |
| `ModelStore` does not check the external weight files of an `.ort` model, only of `.onnx` | A changed weight file of an `.ort` model could change answers | Use the `.onnx` form, or list the weights in the lock |
