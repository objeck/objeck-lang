# Backlog

Known issues that do not block a release. Release blockers are silently wrong results, crashes, lost data, and
valid code newly refused with no easy way around it. Everything else is listed here and worked off as other work
goes on. Remove an entry in the change that fixes it.

## Compiler

| Issue | What a user sees | Workaround |
|---|---|---|
| A `function` that does `x := x ?? y` inside a loop, with `x` declared before the loop, compiles into code the loader rejects (`a method called on an object of another class`); a `method` is not affected | The program does not start | Write `if(x = Nil) { x := y; };` |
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
| `Realtime`, `LiveSession` and `ResponsesSocket` cannot pin a certificate, as `SecureWebSocket` has no way to | An endpoint with `SetCertificate` is refused for them | Trust the certificate in the system, or use HTTP calls |
| OpenAI's image generation, shell and patch tools have no `AiHostedTool` kind | They are offered and read as raw items | `options->Set("tools", array)`; answer with `AiConversation->AddItem` |
| A custom or computer-use call of the OpenAI models has not been checked against the live API | The shape is from the documentation | |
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
| A short credential in a header of the endpoint (`AddHeader`) that is also a word of the protocol, such as `filter`, is struck from the answer before it is parsed | A field of the reply (a stop reason, a type) can read `[redacted]`, and the reply fails or loses a value | Give it as the model's key, which is left in replies when under 8 characters |
| A tool schema written by hand (the raw `tools` option) that is only a literal, such as `{"const":{"password":"..."}}`, is not read as a schema, so a value under a credential's name in it is taken for a credential sent | That value is struck from the answer of that call, such as one explaining what input is allowed | Give the literal a `type`, or declare the tool with `AiToolSpec` |
| A Chat Completions choice with audio is sent back by the audio's ID, and the check is the provider's name, which every OpenAI-compatible endpoint shares | A conversation carried to another endpoint sends the first one's audio ID in place of the transcript, and the turn can be refused | Keep a conversation with audio output on one endpoint |
| `AiEndpoint->GetUrl()` gives the string the endpoint holds, so changing that string in place changes the address; an open `ResponsesSocket` does not see it | The socket goes on sending to the address it was opened with | Do not edit the string; make another endpoint and open another socket |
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
| A credential object whose `type` is a schema type name, such as `string`, is read as a schema | Its value is not taken for a credential, so an echo can be logged | Register it with `Redactor->Add` |
| A citation or image address is read as prose, so trailing punctuation of a token is left out | Part or all of an odd token stays in the log | None needed for usual tokens |
| A log made by an earlier 2026.12.1 build with a link credential in a prompt no longer replays, and the mismatch shows the recorded text | The replay stops; the credential was already in that log | Record again |
| The held-file Save test keeps the `.tmp` it expects and does not check that the reader opened | Test gap | |
| A tool argument named `token` beside a number named `logprob` is taken for a log probability | The value is saved in the log as written | Name the argument otherwise |
| `local_models_chat_template` exited 1 once under `OBJECK_GC_VERIFY=1 --gc-threshold=1m --jit=1`; 160 later runs on Windows and 800 on macOS passed. Two copies sharing one scratch folder, since fixed, give the same exit | A rare memory or JIT fault is not ruled out | Rerun with the whole output saved |
| A tool call whose arguments are not an object is a successful reply with `Nil` arguments, in all four adapters, and goes back in history as `{}` except to Gemini | A program that runs tools itself can run one with no arguments | Check `GetArguments()` for `Nil`; the agent already does |
| Another provider's tool calls replayed to Gemini 3 or later carry no `thoughtSignature`, which the API asks for | The request is refused | Keep a conversation with tool calls on one provider |
| A key that is percent-encoded and also split between two stream pieces is struck from the finished reply but not from the pieces as they are handed out | The encoded key can be read from the pieces | Read the finished reply where a server might echo the key |
| A Gemini reply with `"content": null` is accepted whole and refused when streamed | The two calls differ for the same answer | None needed; no such reply has been seen |

## Text generation (`API.LocalModels`, `API.Onnx`)

| Issue | What a user sees | Workaround |
|---|---|---|
| `TokenGenerator->New` does not release the generator or its hold on the session if the handle table fails to allocate (`token_generator.h`) | Memory is kept until the program ends; only when it is out of memory | None needed |
| `AnthropicModel->ParseStream` takes more comment lines after `message_stop` than a live stream does | A recorded body that a live call would refuse is read | None needed |
| A decoder that none of the supported tokenizer families has (a longer `Replace` or a `ByteFallback` after `Fuse`, a step after a `Strip` of the end) is not decoded piece by piece | A stream gives the whole text at its end | Use `Chat` or `Complete` |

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

## OpenAI adapter

| Issue | What a user sees | Workaround |
|---|---|---|
| A key a service echoes in two halves across a paused turn is masked in the result but stays in two pieces in each step's reply and in the log; replaying may join them | Only if a service echoes your key in pieces | Treat logs as sensitive |
| `System.Time.Timer->GetElapsedTime` stops the timer on its first read, and its doc does not say so | A timing loop never ends | Read the runtime property `runtime.uptime_ms`, or use a new timer |
| The older Gemini corpora calls (`-lib gemini`) and `-lib inference` use `HttpsClient->QuickPost` or `HttpClient->QuickPost`, not the shared AI request path | A redirect to another server would still be followed with the body there; the corpora address is fixed to Google | Use a client of your own with the address of a server you trust |
| A time limit, `StoredResponse->Wait` included, does not cover the name lookup: the socket calls the system resolver before the deadline applies | A call can outlast its timeout while DNS is slow or down | None; bounding it is VM work (`win32.cpp`, `posix.h`) |
| A chat stream that sent a spoken transcript before written text would hand out both | Only if a service sends both, in that order; OpenAI is not known to | Read `GetReply()->GetText()`, which is right |
| `GetRequestBody()` masks prose that reads like a credential, `Bearer instrument` among it | A recorded prompt that defines such a phrase loses it in the kept request; what is sent and the reply are right | Keep your own copy of the prompt |
| A short header credential written with two spaces (`Bearer  test`) is not taken for a stand-in | A reply that quotes that header has the phrase struck | Use one space |
| An endpoint's credential header changed while a call is in flight is struck from that call's reply, though it was never sent | Only if the reply holds the new value's words | None needed in normal use |
| No test puts the new header value in the reply of the call during which it changed | It would fail today, see the row above | None needed by a user |
| A key a service echoes in two halves over two Responses text blocks is masked in the reply but stays in two pieces in `GetResponseBody()` | Only with a recorded call and a service that echoes your key | Do not print `GetResponseBody()` where others can read it |
| A Chat Completions turn that holds both written text and different spoken audio is sent back as the audio reference alone | Written words the audio did not say drop out of the model's history; OpenAI is not known to reply with both | Add the text to the next message yourself |
| A redirect written as `//other.host/path` is read as a path on the same server | The request is sent there again, to a wrong path; nothing goes to the other host. Only with a gateway that writes it so | Set the endpoint to the new address |
| `Retry-After` is read as seconds or the current HTTP date form only | A gateway that sends an obsolete date form gets no retry | None needed for the providers known |
| A download is held twice as it is read, as in 2026.12.0, and more while the receive buffer grows by doubling (2026.12.0 read a known length into one array) | A large `OpenAIFiles->Download` can run out of memory on a small machine, which ends the program | Give the worker room for three times the file. Avoiding it takes a download to a file, or a VM call that shortens an array |
| A Responses gateway that opens a text part with words already in `response.content_part.added` hands a stream only the deltas after it | `GetText()` holds all of it, the pieces of the stream lack the opening; OpenAI opens a part empty | Read `GetReply()->GetText()` |
| No test reads a body over 256 MB through the OpenAI download | A limit put back on that path would go unnoticed | None needed by a user |
| A Responses gateway that streams one text block and gives a second only in the completed event: the stream does not hand out the second | `GetReply()->GetText()` holds both, the pieces of the stream only the first; OpenAI streams every block | Read `GetReply()->GetText()` |
| A replay does not see a custom tool declared only in the model's raw `tools` option when it compares a result's kind | A log recorded with a result given by id, replayed with the same result given from a function call, is taken as the same request | Declare the tool with `SetTextInput()` |
| A batch file that the program uploads is not checked for a hosted server's credential before it goes over plain http | Only with a remote `http` gateway and MCP tools inside an uploaded JSON Lines batch | Use `https`, or leave hosted credentials out of batch lines |
| The routing-header test does not check the reply's text | A reply cleanup that struck the routing word would pass the test | None needed by a user |
| On Anthropic and Gemini, a tool declared only in the raw `tools` option cannot be chosen by name or required | The call fails before anything is sent: "not one of the request's tools" or "offers no tool" | Declare the tool with `AddTool` |
| A service call whose successful body stops short on the endpoint's read timeout, with no overall limit, reports `TRANSPORT` | A file download or other service call that stalls looks like a broken connection, not a timeout | Treat `TRANSPORT` with a "cut off" message as retryable too |
| A request's own raw `tools` list takes the place of its typed tools on Anthropic, Ollama, Gemini and Chat Completions (the Responses API gets both) | Tools added with `AddTool` are not offered when the same request sets raw `tools`; on Anthropic and Gemini, naming one in `tool_choice` then fails at the server, not before sending | Put every tool in one of the two lists |
| `StoredResponse->Wait` takes a poll that fails on the endpoint's own read timeout within 50 ms of the wait's end as the wait running out | It returns the last `queued` reply as a success instead of the timeout; only with the two limits that close together | Give `Wait` a limit well above the endpoint's timeout, and check `GetRawStopReason()` |
