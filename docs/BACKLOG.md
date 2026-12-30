# Backlog

Known issues that do not block a release. Release blockers are silently wrong results, crashes, lost data, and
valid code newly refused with no easy way around it. Everything else is listed here and worked off as other work
goes on. Remove an entry in the change that fixes it.

## Found in UAT (2026-12-29)

| Issue | What a user sees | Workaround |
|---|---|---|
| A chunked `Char[]` file read splits a character past U+FFFF that straddles the chunk's end (also in 2026.12.0; `DecodeCharRead`) | The character reads as U+FFFD and the text is one `Char` short | `ReadFile` or `ReadLine` |
| `Console->ReadBuffer` into a `Byte[]` gives UTF-16 units in the default stdio mode, and 0x1A ends the input | Binary input arrives changed | `obr --objeck-stdio=binary` |
| An untyped lambda for a generic class method's `(T) ~ Bool` is typed as `T`'s bound | A method of the type argument is refused | Write the lambda's type |
| `FileReaderWriter->New` empties an existing file, and the documentation does not say so | The file's old content is gone | `FileReader` to read, `FileWriter->Append` to add |
| A 32 MB or larger WebSocket frame is allocated on its 8-byte length before any of it arrives, up to 2 GB | A hostile server can make the client run out of memory | None |
| A read timeout of `ReadWaitMs` has a floor of 30 s under a shorter wall budget | A server that never answers holds a 2 s run for 30 s | `SetBoundedModelCalls(true)` |
| A custom `http` address with no key sends the request with no key, and a key with a line break inside is dropped | A 401 from the server where a CONFIG error was expected | Check the key |
| `OpenAIModel` fails the reply when a tool's arguments are empty or not an object; `OpenAIChatModel` hands back `Nil` | The two adapters differ | None |
| The MCP client reports a timeout or a dropped connection as `HTTP 0 from <url>` | An unclear message | None |
| A negative budget value means no limit | A mistake in a limit is not reported | Pass 0 for none |
| An `McpService` given two methods of one name lists both and calls the second | The first cannot be called | Use different names |
| `LocalTextModel->SetChatTemplate` returns false with `GetError` Nil for a template it cannot use | No reason is given | Check the template |
| A misspelled `LocalTextModel` setting on macOS counts as a CoreML setting | The open fails with a message about the error stream | Correct the spelling |
| `update_lsp.sh` copies over a running server, which macOS then kills | The editor's language server stops | Close the editor first |
| A declared agent with `tools` but no `-lib mcp_agent` says only `Undefined class: 'API.MCP.McpAgentTools'` | An unclear compile error | Add `-lib mcp_agent` |
| `VoiceSynthesizer->Speak` fails on a very long unbroken word, or with `SetMaxFrames` over about 600, with an ONNX Runtime error | The whole text is lost, good sentences too | `SetMaxFrames(500)`; break long words |
| A failed `ModelStore->Add` or `Update` leaves an empty snapshot folder that `Remove` refuses | An entry of 0 bytes in `ModelCache->List` | Fetch again, then remove |
| A lock file saved with a byte order mark is called damaged | `ModelStore` does not open a hand-edited file | Save without a BOM |
| `TextClassifier->SetMaxLength` accepts more than the model's positions | Long texts then fail | Keep to the model's length |
| `LocalTextModel->Generate(Nil)` answers, where `TextGenerator` refuses an empty prompt | An unexpected reply | Pass a prompt |
| `AiLog->Save("")` leaves the log in a temporary file in the current folder | A file with conversation text stays behind; the error names it | Pass a path |
| `ChatTemplate->SetDate(2026, 2, 30)` is accepted | A date that does not exist is written into the prompt | Pass a real date |
| Some vision inputs are accepted (a box of almost no size, landmarks far outside the picture) or refused with no reason (`SegmentationMask->Paint`) | A meaningless result, or `Nil` with no error | Check the inputs |
| `TextGenerator->New` of a folder that does not exist, and `TextTokenizer->New("")`, name the wrong problem | An unclear message | Check the path |
| After a failed socket write, `GetLastError` is `Nil` or an older error | The reason for the failure is missing | Check `IsOK` and reconnect |
| A string written to a socket after `Close` is dropped while `IsOK` still answers true | No error for data that never left | Do not write after `Close` |
| A server's 413 reply reaches the client as "no valid HTTP status line" | The wrong reason for a refused upload | Send less |
| `Get` returns `Nil` with a `Nil` `GetError` when the connection, TLS or a reply header fails | No reason to report | None |
| The WebSocket client never answers the server's close frame | The server waits out its close timeout | Call `Close` |
| A stalled reply body with a 5000 ms read timeout is given up after 10000 ms | A wait twice as long as set | Set half the wait |
| The ONNX library cannot use a Hailo accelerator (no provider exists; LVS calls HailoRT itself with a compiled `.hef`). Deferred until after 2026.12.1 | Models on a Raspberry Pi 5 with a Hailo-10H run on the CPU | None |
| In an MSYS2 UCRT build the file-time calls do not follow a symbolic link (`file_time_unreadable` fails; the MSVC and Clang builds pass) | A link's times are its own, and a dangling link is read | Use the Clang or MSVC build |
| A bad cast written on the receiver of `?->` (`x?->As(C)->Name()`) ends the program instead of taking the `??` default | A crash where a default was asked for | Test the type with `TypeOf` first |
| Inside a generic class, a local made from `As(Cell)` is treated as the class's own `T` | A wrong type can be stored by code inside the class | Cast with type arguments |
| `each(y : v)` over a `Vector` of a generic class (`Vector<Cell<Dog>>`) loses the element's type: `y->Get()` is undefined | Valid code refused | `x := v->Get(i)` in an indexed loop |
| `color->As(Int) ?? 0` for an enum is refused as a type mismatch | Valid code refused | `color->As(Int)` alone; an enum is never Nil |
| `deploy_msys2-ucrt.sh` and `deploy_msys2-clang.sh` need the ONNX Runtime DirectML NuGet package, which a fresh clone does not hold; CI builds neither | The build stops at the ONNX stage with "no Windows ONNX Runtime import library" | Restore the package first |

## Compiler

| Issue | What a user sees | Workaround |
|---|---|---|
| A `function` that does `x := x ?? y` inside a loop, with `x` declared before the loop, compiles into code the loader rejects (`a method called on an object of another class`); a `method` is not affected | The program does not start | Write `if(x = Nil) { x := y; };` |
| Types are identified by name in parts of the generics code | Look-alike names are refused (a class named like another class's type parameter) | Rename one |
| A lambda without a written type on a value with several bounds uses the first bound | A compile error for a method of another bound | Write the lambda's type |
| `b->As(T)->ToString()` on a class type parameter that has no bound is refused (one with a bound is called as its bound) | Compile error | Assign to a local of type `T` first |
| A generic class cannot be a type bound | Compile error | Bound by a plain class or interface |
| `As(U)` to a method's own type parameter is checked against the bound of `U` only while the program runs, not against the type the call gives it: `Pick<U : Animal>(a : Animal) ~ U { return a->As(U); }` called as `Pick(cat)<Dog>` returns the `Cat` as a `Dog`, and `Fill<U : Animal>(a : Animal, into : Cell<U>)` puts it in a `Cell<Dog>`. The same for a cast to a class's type parameter inside a lambda (it runs on its closure, not the instance), for `As(T[])` on an array at `-opt s0` (refused at load above that), and in an instance whose type arguments are not known. A class's type parameter in a method is checked since 2026.12.1. Closing the rest needs the type arguments passed to a generic method as a hidden argument and kept in a closure (docs/DESIGN_GENERIC_CAST_CHECK.md) | A `Cat` is used as a `Dog`: the wrong method is called, and a field is read past the object's end | Check the object where it is made: take a `U`, not its bound, as the parameter |
| `Pick<T : Named>(Int) ~ T` wins `Pick(1)<Cat>` over `Pick(Float) ~ Cell<Cat>` though `Cat` is not `Named` | Compile error | `Pick(1.0)<Cat>` |
| Named arguments stay ambiguous between overloads that differ only in the class of an array (`Dog[]`, `Cat[]`) | Compile error | Pass them by position |
| Probing a library parent's overloads leaks small records inside the compiler | Nothing visible | |
| A map literal's error for an indexed element names the array instead | Confusing message | |
| A written type such as `Pick(1)<Dog>` does not choose between overloads that return `Cell[]` | Compile error | Write the argument's exact type |
| A named call that fits no overload says it is ambiguous | Confusing message | |
| With a `T : Dog` argument, `Pick(Mammal)` and `Pick(Animal)` are not ranked. Ranking them by the bound was tried for 2026.12.1 and taken out: every such call that compiled already went somewhere, and the ranking moved it without a word (to a child's method from its parent's, to another overload from the first declared after a leading exact argument, to `Pick(Base)` through an interface bound, to an overload from a local function value of the same name, and among boxed and generic overloads). Doing it needs those calls refused or kept first, and a comparison of every call that compiles today against the old compiler | Compile error ("Undefined function/method call", or "Ambiguous function/method call" beside a boxed argument, a leading exact argument or a parent's method) | Cast the argument |
| Among overloads that take a call's first arguments exactly, one that fits every argument at least as well as the other is called only where it was the one called before 2026.12.1 (the first declared): `Pick(1, ppp, pup)` with `Pick(Int, Mammal, Pup)` and `Pick(Int, Pup, Animal)` compiles with the first declared first and is refused the other way round | Compile error that depends on the order of declaration | Cast an argument |
| A call that two overloads of one class take equally, with no method of a parent in play, says "Undefined function/method call ... none of which takes those arguments" (`Pick(pup, pup)`); with a leading exact argument or a parent's method it says "Ambiguous function/method call" | Unclear message | |
| A written type does not choose between named calls whose argument orders differ | Compile error | Pass the arguments by position |
| A cast of a generic object is checked for its type arguments (2026.12.1), except for an object made by reflection, a native library or the deserializer, one made from a method's own type parameter (`Cell->New(x)` with `x : U`) or in a function or lambda of a generic class from the class's type parameters, and an `As` on an array | Such an object passes as any `Cell<..>`. Closing the method type parameter gap needs a hidden argument at every generic method call (`docs/DESIGN_GENERIC_CAST_CHECK.md`) | Write the type arguments, `Cell->New(x)<Dog>`, where they are known |
| `Runtime->Copy` between arrays of different classes reports "Undefined function/method call" | Unclear message | Copy arrays of one class |
| An array that fits no overload reports "Undefined function/method call" from source, but the array message from a library | Unclear message | |
| A named call counts an overload that its generic bound rules out | Compile error, "more than one overload" | Pass the arguments by position |
| The item of a class's enum, named with its class and converted, cannot start a statement: `Holder->Inner->Q->As(Float)->PrintLine();` is "Undefined enum item: ''" (a library's too, `Runtime->ErrorKind->NONE->As(Float)->PrintLine();`). As a value it compiles | Compile error | Assign it to a local first |
| A cast directly after a cast, `a->As(B)->As(C)`, does not parse: "Expected identifier, found keyword 'As'" | Compile error | Put the first in parentheses, `(a->As(B))->As(C)` |
| A field interpolated in a string inside a lambda, `\() ~ String : () => "{$@field}"`, is "Cannot reference an instance variable from this context"; the lambda may read `@field` anywhere else | Compile error | Read the field into a local of the lambda and interpolate that |
| A `?:` or a `??` of two classes with a common parent, neither the other's, is not typed as that parent where no class is asked for: `x := c ? Cat->New() : Dog->New();` and `(c ? cat : dog)->Name()` are "Invalid cast between classes: 'Cat' and 'Dog'" (`a : Animal := c ? cat : dog;` works) | Compile error | Declare the variable, or cast one value, `c ? cat->As(Animal) : dog` |
| A `??` does not parse in a branch of a `?:` without parentheses: `x := c ? a : b ?? d;` is "Expected ';' between two statements on the same line" (also 2026.12.0) | Compile error | Parentheses, `c ? a : (b ?? d)` |
| The default of a `??` is still converted to the receiver's class first, where a class the receiver is not of as it stands is asked for, in two shapes: a chain (`r : Readable := named ?? named2 ?? other;`) and a receiver of a type parameter; a default that is a `Readable` and no `Named` then ends with "Invalid object cast" (also 2026.12.0). As an argument (`Take(named ?? other)` for a `Readable` parameter) it is refused, as `Take(named)` is | Run-time error | Declare the default with the class asked for, or cast the receiver, `named->As(Readable) ?? other` |
| An element of an array literal that is a `?:` or a `??` is not given to the class of the array asked for: `a : Dog[] := [no ? pup : dog];` ends with "Invalid object cast: 'Dog' to 'Puppy'" when the `Dog` is taken (also 2026.12.0; `[dog, no ? pup : dog]`, which 2026.12.0 refused as a mixed literal, compiles and ends the same way) | Run-time error | Declare the element first, `d : Dog := no ? pup : dog;`, or cast one value, `no ? pup->As(Dog) : dog` |
| A cast on a call's result left of `??` is checked but does not type the value: `x := Pick()->As(Child) ?? Child->New();` leaves `x` a `Plain`, and `x->OnlyChild()` is "Undefined function/method call" (also 2026.12.0; a cast on a variable there types it where the default is of the cast's class) | Compile error | Assign the cast to a local first |
| An argument that is a `??` whose receiver is cast and whose default is of another class is matched by the variable's class: `Take(named->As(Dog) ?? cat)` for a `Take(a : Animal)` and a `named : Named` is "Undefined function/method call", though each value is an `Animal` (also 2026.12.0) | Compile error | Declare a local, `a : Animal := named->As(Dog) ?? cat;` |
| A value cast to a type parameter on the left of `??` with a default of that parameter or `Nil` is refused where a class narrower than the bound is asked for: in a `Holder<T : Plain>`, `x : Other := @plain->As(T) ?? Nil;` is "Type parameter 'T' is not a 'Other'", though `x : Other := @plain->As(T);` is accepted and checked (`x : Other := @t;` is refused) | Compile error | Cast to the class asked for, `@plain->As(Other)` |
| A value of a type parameter stored to an element of an array of a class narrower than its bound is accepted and checked when the program runs, `others[0] := @t;` for a `T : Plain`, where `x : Other := @t;` is "Type parameter 'T' is not a 'Other'" (inside a `?:` or a `??` both are refused) | Inconsistent, checked at run time | Write the cast, `@t->As(Other)` |
| A cast on the receiver of `?->` is refused: `named->As(Dog)?->Bark()` is "'Try()' can only be called on object types" (also 2026.12.0; `named->As(Dog) ?? pup` works) | Compile error | Assign the cast to a local first |
| An argument that is a `?:` or a `??` with a value of a parent of the parameter's class is accepted and that value checked when the program runs: `TakeDog(c ? pup : animal)` compiles (as in 2026.12.0, where it was checked against `Puppy`), though `TakeDog(animal)` is "Undefined function/method call" | Inconsistent, checked at run time | Write the cast, `animal->As(Dog)` |
| A `?:` whose second branch is of a parent of the first's class is of the first's class where no class is asked for: `x := no ? pup : dog;` and `(no ? pup : dog)->Kind()` end with "Invalid object cast: 'Dog' to 'Puppy'" when the second branch is taken, and an overload is chosen for a `Puppy`. Typing it as the parent would change which overload existing programs call (2026.12.0 behaviour kept) | Run-time error | Declare the variable, `x : Dog := no ? pup : dog;`, or put the parent first |
| A cast does not parse after a call on an element: `items[0]->Me()->As(Dog)` is "Expected ';' between two statements on the same line" | Compile error | Assign `items[0]->Me()` to a local first |
| A minus before an enum or consts item, `x := -Tone->LOW` or `x := -Tone->LOW->Pow(3)`, is "Expected '('" | Compile error | Write `-(Tone->LOW->Pow(3))` or `-1 * Tone->LOW->Pow(3)` |
| An element of a call's result, `Items()[0]->Pick(y)`, is called through the first bound of `T` that takes the call, where a variable of type `T` chooses among all its bounds (and refuses a tie). Making the two agree changes which method runs in programs that compile today | The first bound's method runs | Store the element in a `T` local first |
| For an element of a call's result, a method of the first bound with a type parameter of several bounds, `Pick<U : Named & Aged>(x : U)`, is checked against the first of them only: for a value that is `Named` and not `Aged` the call stops at the first bound, and the second bound's `Pick(NameOnly)` is not looked at (as before 2026.12.1) | Compile error, "Type parameter 'U': 'NameOnly' does not meet its bound 'Aged'" | Store the element in a `T` local first |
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

## Runtime

| Issue | What a user sees | Workaround |
|---|---|---|
| An allocation that fails, in a program or for the result of a library call, ends the program and cannot be caught | `>>> Unable to allocate memory of size: N <<<` and exit status 1 | Work on the data in smaller pieces, or give the machine more memory |

## MP3 encoding (`Game.SDL2.Aux.Lame`)

| Issue | What a user sees | Workaround |
|---|---|---|
| `lame_encode_test` reads the MP3 frame by frame but does not decode the audio, so damaged compressed data inside well-formed frames would pass it | Nothing known; a gap in what the test shows | None needed |
| A clip of a few samples at a rate MP3 does not have (4 stereo frames at 96000 Hz) declares more playable samples in its tag than it was given: the delay and padding LAME reports are copied as they are | The clip plays a fraction of a millisecond long (8 samples where 2 were due, at 48000 Hz) | None needed |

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
| `gemini_http_test`: the raw `stream` checks would also pass for a wrong wire type or a stream that fails after its first piece | A regression there could go unnoticed | None |
| A Gemini stream that fails (a broken answer, a cut, a bad event) keeps no answer body in a recorded call | What the provider sent, its token counts too, cannot be read back | Record the same request without streaming |
| A recorded Gemini reply body keeps a key that the service sent back split across two parts | Only if the service echoes your key in pieces; the reply text is masked | Treat logs as sensitive |
| `ParseStream` refuses a two-answer Gemini recording when one answer's token count arrives before the other answer ends | A complete answer fails to replay | None |
| A live Gemini stream ignores an extra answer sent after `[DONE]` | Only from a broken service or gateway; the call reports success | None |
| `GeminiModel->ParseStream` is not told how many candidates were asked for | A recording that lacks a later candidate altogether is read as a success, where the live call failed | Use the live call's reply |
| `GeminiModel->ParseStream` expects the candidate count the model defaults to now, not the one the recorded call asked for | On a model that defaults to two, a complete one-answer recording made with an override fails as incomplete. Expecting one instead would read a cut two-answer recording as a success | Parse on a model with no default candidate count |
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
| A tool call whose arguments are not an object is a successful reply with `Nil` arguments, in all four adapters, and goes back in history as `{}` | A program that runs tools itself can run one with no arguments | Check `GetArguments()` for `Nil`; the agent already does |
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
| A gateway that puts a credential of its own in a `response.failed` reply (an upstream token the program never gave) has it in `GetResponseBody()` of a recorded call: only known credentials are struck from the live body | An application that prints the body prints it | Do not print the body of a failed call where others can read it |
| A log compares a Chat Completions turn by its raw completion and provider, not by the endpoint it came from, which decides whether `reasoning_content` is sent back | A replayed tool continuation whose earlier reply was rebuilt with `ParseBody` can answer from the log where a live call would send other reasoning | Build the conversation from live or replayed replies |
| With `ep` `tensorrt` on a build that also has CUDA, what TensorRT cannot take of a graph runs on CUDA, and a `LocalTextModel` records `tensorrt` alone (`onnx.cpp`) | A log does not say the run was mixed, and a strict replay takes it for one on TensorRT | Name `cuda` where the log must be exact |

## Text generation (`API.LocalModels`, `API.Onnx`)

| Issue | What a user sees | Workaround |
|---|---|---|
| A local recording names the provider a session was opened with, not where each node ran (`ai_api_local.obs`) | A `dml` run that placed some nodes on the CPU is recorded as `dml`, and a strict replay can't tell it from one placed differently | None; it would need ONNX Runtime's profiling |
| A stop string that is a special token is searched over the whole reply at every token (`local_models_text.obs`) | A very long reply that never meets the stop slows down as it grows | Cap the reply with `SetMaxTokens` |
| On DirectML a graph run with a KV buffer written in place may leave the length of `position_ids` open (fixed KV, mask and `input_ids`): it is accepted, though the other lengths have to be fixed there (`kv_buffer.h`) | Nothing wrong: one position is fed a run, and the tokens are right (`kv_buffer_directml.obs`). Such a graph may run slower than one of fixed shapes | Fix the dimension with `free_dimension.<name>` |
| No test fails if `run_shared` stops reading the guard bytes after a run that failed: the unit test calls the recovery helper directly, and the regression graph is refused by ONNX Runtime with the guards whole (`token_generator.h`, `test_kv_buffer.cpp`) | Nothing today; a later change to that path would go unnoticed. Shown once by hand with a build that damaged a guard | A test seam that damages a guard before a run |
| A folder's `past_present_share_buffer` is applied to the decoder `genai_config.json` names, known by its path and not by the file behind it: a symlink or junction to it under another name (a `model.onnx` linked to the named decoder), or another graph built for the buffer, is run without it | Right tokens, slower: on DirectML such a `GroupQueryAttention` graph has no KV cache, so the whole sequence is run for each token (Phi-3 Mini 4k on an RTX 4090: about 2 tokens a second, against more than 100 with the buffer); on the CPU its cache grows. Resolving links needs a native call Objeck does not have | Name the decoder itself, or set `kv_share_buffer` |
| A folder whose named decoder asks for a buffer written in place but names a dimension otherwise than onnxruntime-genai does is refused by `TextGenerator` on DirectML, though the same graph without the folder's word opens and runs without a KV cache | The open fails with the `free_dimension.<name>` setting that fixes it; no Microsoft folder is like this | Add that setting, or `kv_share_buffer` `0` |
| `TextGenerator` opens a decoder named by the `model` option twice when the folder asks for a buffer written in place for it and its graph turns out to take embeddings (graphs named by `objeck_model.json` beside a `genai_config.json` with no `vision` entry) | A slower open | None needed |
| Where `genai_config.json`'s `context_length` is shorter than `config.json`'s `max_position_embeddings`, the DirectML buffer written in place holds the shorter one, and `GetContextLength` still says the longer | On DirectML a longer prompt, or a reply that reaches the end of the buffer, fails with the KV buffer's message instead of stopping at the context | `max_tokens` below the export's length |
| `programs/tests/local_models/kv_buffer_directml.obs`, the DirectML tests of the buffer written in place (device buffers, the fixed mask, the buffer's length), is run by hand: CI runs the CPU tests and the buffer unit test. So is what is done when there is no memory for a buffer (the same program with `OBJECK_ONNX_NO_KV_MEMORY=1`, which fails every allocation of one; a real shortage was not reproduced) | A change that breaks DirectML alone passes CI | Run it on a machine with a display adapter before a release |
| A stream on DirectML that finds no memory for its own buffer, as a second open stream may (Phi-3 Mini 4k: 1.6 GB each), is not run without the buffer: the session's shapes are fixed. Only the first buffer, at the model's open, falls back | The reply fails, with a message naming `kv_share_buffer` | Close a stream, or open the model with a smaller `kv_share_buffer`, or `0` |
| No test asserts that the buffer written in place is one allocation kept from step to step: a copy made each step would write the same tokens and report the same mode | A slowdown of that kind would pass | None needed |
| On Windows the decoder `genai_config.json` names is matched without regard to case, so in a case-sensitive directory another file differing only in case (`Model.onnx` beside `model.onnx`), chosen with `model=`, is given the buffer too | Its first reply fails when its cache grows | None needed outside such a directory; `kv_share_buffer` `0` |
| `ep` given under two spellings (`ep` and `EP`) is not refused as other options are: the one read last picks the provider | The provider, and with it whether the buffer grows or has a fixed length, depends on a hash table's order (predates the buffer work) | Give it once |
| The dynamic folder's CPU check compares tokens without asserting that the generator shares its buffer | Sharing turned off for open-length graphs alone would pass | None needed |
| `TextGenerator` does not fall back without the buffer when any `free_dimension.*` setting is given, one that would be harmless included | With no memory for the buffer the open fails, saying what to set | Leave the setting out |
| The fixed-buffer folder test compares the decoded text at the buffer's end, not the token ids | A wrong id that decodes to the same text would pass there; the lower-level tests compare ids | None needed |
| The test of `session_config.custom.Mode` beside `custom.mode` checks only that the session opens | A change that dropped both entries would pass | None needed |
| `TextGenerator` reads its own `model`, `description` and `kv_cache` settings by exact spelling, while session options are read in any case (predates the buffer work) | `MODEL=` is not read: the folder's own decoder answers, after at most a warning that the option was ignored | Spell them in lower case |
| The DirectML tests step two generators in turn on one thread; two threads never run on one session at the same time | A fault only two overlapping runs show would pass | None |
| `TokenGenerator->New` does not release the generator or its hold on the session if the handle table fails to allocate (`token_generator.h`) | Memory is kept until the program ends; only when it is out of memory | None needed |
| `AnthropicModel->ParseStream` takes more comment lines after `message_stop` than a live stream does | A recorded body that a live call would refuse is read | None needed |
| A decoder that none of the supported tokenizer families has (a longer `Replace` or a `ByteFallback` after `Fuse`, a step after a `Strip` of the end) is not decoded piece by piece | A stream gives the whole text at its end | Use `Chat` or `Complete` |
| With a decoder that strips the end of a text (`Strip` after `Fuse`), a special token after a stripped character is placed before it when a stop string with that token is looked for | Such a stop string, one that spells the stripped character before the token, is missed | Leave the character out of the stop string |
| A score of -Inf from the graph is taken as a masked token, on purpose (`token_generator.h`); only NaN and +Inf fail the reply | A broken graph that gives -Inf for some tokens of a row finishes, choosing among the others | None needed |
| A `generation_config.json` with `"min_p": null` does not keep out a `min_p` of 0.1 in `genai_config.json`'s search, as it would for a sampling setting | A split folder is wrongly refused: it does not open when it samples, and otherwise a call that would sample fails | Take `min_p` out of `genai_config.json` |
| Each `LocalTextModel->New` leaks a native mutex, which `Close()` does not free | A program that opens many models grows a little with each one | Open a model once and share it |
| With ONNX Runtime 1.22.1, a `GroupQueryAttention` graph gives wrong output on DirectML when its KV cache grows, so it is run without the cache. The cause is not found (a fixed buffer written in place may work) | Each token costs more than the one before; Phi-3 Vision writes about 2 tokens a second on an RTX 4090 | `ep` set to `cpu` for a long reply from a small model |
| A vision-language model runs its vision graph again for every picture of the conversation on every call | Later turns of a chat with pictures are slower (about 13 s a picture for Phi-3 Vision on a 16-core CPU) | |
| Phi-3 Vision's `cpu-int4` export on DirectML fails at the first token with ONNX Runtime's own error (`GroupQueryAttention`, "The parameter is incorrect") | An unclear message | `ep` set to `cpu`, or the `directml` export |
| ONNX Runtime 1.22.1 runs no decoder in its own format (`.ort`) on DirectML that was tried: an `Equal` node fails with "The parameter is incorrect" | The first reply fails | Use the `.onnx` file, or `ep` set to `cpu` |
| `Phi3VisionSession` cuts a FP32 pixel value off to FP16 where the new classes round to the nearest (`common.h`) | Pixel values differ from numpy's in the last bit | Use `TextGenerator` |
| No test has a text decoder with `GroupQueryAttention`: the tiny one is a vision-language model's. The flag that runs such a graph without its cache on DirectML is read the same way for both | A change that kept the cache for a text model alone would pass the tests | None needed |
| `ModelStore` does not hold `generation_config.json`, `genai_config.json`, `processor_config.json`, a chat template file or a vision-language model's graphs to the lock file when they are in a locked folder but not locked | A file added or changed by hand is read unchecked | Lock every file the model reads |
| When CoreML cannot open a graph and `ep` names no provider, the native library opens it on the cpu with the session's settings but without its `free_dimension.*` overrides (`onnx.cpp`) | A dimension the caller fixed is left open; needs a CoreML open that fails | Name `ep` |
| Of scores that tie at the `top_k` cut only `k` tokens are kept, those of the lower ids, where `transformers` keeps every token tied with the last (`phi3_sampling.h`; no released version had `top_k`) | A tied token past `k` is never drawn, so a seeded reply can differ from what `transformers` draws | Raise `top_k` |

## Segmentation and pose (`API.LocalModels`)

| Issue | What a user sees | Workaround |
|---|---|---|
| A mask too large to allocate ends the program: the VM exits when an `Int[]` cannot be allocated (`memory.cpp`), here a class per pixel (`opencv_class_map`), about 290 MB for 24 megapixels | The program stops with "Unable to allocate memory"; only when memory is nearly gone | Give the segmenter a smaller picture |
| A ViTPose++ export that takes `dataset_index` beside the picture is not read: a vision graph is given the picture only | The folder does not open, with a message naming `dataset_index` | Export with `dataset_index` fixed (0 is COCO); support needs the value as a setting and a second input for the graph |
| MMPose `UDPHeatmap` exports of `heatmap` models are not read: MMPose samples the person's box with OpenCV's affine warp and blurs the maps another way than the Hugging Face ViTPose pipeline the built-in decoder follows, which moves points by a pixel or more, more at the picture's edge | Such a folder does not open with the built-in decoder | ViTPose exported from `transformers`; support needs its own sampler and blur, and a parity run against MMPose |
| MMPose `MSRAHeatmap` exports (many HRNet and SimpleBaseline ones) are not read | Such a folder does not open with the built-in decoder | ViTPose, or a `KeypointDecoder` of the program's own |
| Known difference, not a fault: a letterboxed picture's boxes and points are mapped back through the whole pixels it was resized to and pasted at. Ultralytics releases that map points back with one ratio and unrounded padding give other numbers (8.4.264, which parity was run against, agrees) | Under one pixel of the model's input, which is up to about 6 pixels of a 4032 wide picture at 640; a parity reference made with such a release fails the runner's 1 pixel limit | Make references with Ultralytics 8.4.264 or later |
| `yolo-v8-pose` and `yolo-v8` keep a candidate whose score equals the threshold; Ultralytics keeps only those above it | One more person or box when a score is exactly the threshold, as reduced-precision outputs can be | A threshold a little higher |
| A raw head can be taken for an NMS export: `yolo-v8-pose` with two classes is as wide as an NMS export's people (`6 + 3 x points`), and `yolo-v8` with two as wide as its boxes. Rows that pass for NMS output refuse the model before `labels` are read | The call fails, asking for an export without NMS; no stock export does this | A decoder of the program's own |
| The segmentation reference script stops at a centre crop whose edges do not fall on whole pixels of the picture, as for a 4032x2260 photo | The MobileViT parity check does not cover a fractional crop; a test gap | Compare with pictures whose crop falls on whole pixels |
| Known difference for FP16 segmentation models: the library resizes the scores in FP32 and rounds to FP16 before comparing, which is what torch does up to 128 pixels a side; above that torch's CPU resize of FP16 works with less precision and is up to one FP16 step off | A pixel on a boundary between two near equal classes can differ from the reference (440 of 921,600 on one 1280x720 picture with SegFormer-b0's scores cast to FP16), so a parity run of an FP16 export fails the runner's limit | None needed; compare an FP32 export for parity |
| BF16 segmentation logits are compared in FP32, not rounded to BF16 as the reference does | A boundary pixel between two classes can differ on a BF16-output export | Export with FP32 or FP16 output |
| The segmentation parity runner names references by picture file name | Two pictures with one name in different folders overwrite each other's reference and can pass falsely | Give the pictures distinct names |
| A segmentation output whose second and last dimensions both equal the number of labels is read the way the input is laid out (`ClassScoresDecoder`), which is wrong for a graph that takes channels first and gives them last | A plausible mask with scores from the wrong axes; no known export does this | A `SegmentationDecoder` of the program's own, which says the layout |
| A mask costs the picture's pixels times the model's classes, on one thread | With 150 classes, seconds for a phone photo (2 to 4 at 12 megapixels on a 7950X3D) | Segment a resized copy of the picture |

## Tokenizers and the text normaliser (`API.LocalModels`)

| Issue | What a user sees | Workaround |
|---|---|---|
| The limits on `Replace` steps cover Unigram tokenizers only (and how far a text grows, only their clean-up, not a decoder) | A `tokenizer.json` written to do it can exhaust memory or take very long | Use model folders from a source you trust |
| The pattern comparison in `local_models_unigram` compares decoded text, not ids | A wrong id that decodes to the same text (U+FFFD) would pass | None needed |
| A phone number written in spaced groups other than `(212) 555-0123` (`+44 20 7946 0958`) is read by `TextNormalizer` as numbers | Digits spoken as counts | Write it with dashes, or turn the normaliser off |
| A `TokenizerStream` fed a very long run of byte tokens keeps them all and reads them again at every one | A stream of such ids takes time that grows with the square of their number | Use `Decode` |
| A clean-up pattern with thousands of alternatives checks each of them at every character | A `tokenizer.json` written to do it is very slow on long text | Use model folders from a source you trust |
| The streaming tests in `local_models_unigram` join every piece | A stream that held all its text until `Finish` would pass | None needed |
| `TextNormalizer` reads any `H:MM` with a leading zero as a time, a duration too | `Duration: 09:00 (mm:ss).` is read "Duration: nine o'clock (mm:ss)." | Write `9:00`, or turn the normaliser off |
| A Metaspace step with `"add_prefix_space": false` and no `prepend_scheme` is refused, as `tokenizers` 0.22.2 and 0.23.3 refuse it | The tokenizer does not open | Add `"prepend_scheme": "never"` |
| A range written with spaces around the dash is rewritten end by end | "Delivery takes 5 - 10 days." reads "five - ten days"; `5-10` passes through | Write the range in words, or without the spaces |
| A Unigram model that omits `unk_id` is refused; Hugging Face opens it | `"vocab": [["a", 0]]` with no `unk_id` encodes `a` as `[0]` there; this loader requires an explicit `null` | Add `"unk_id": null` to `tokenizer.json` |
| A decoder `Replace` with a regular expression is refused; Hugging Face accepts it | A tokenizer whose decoder has such a step (`a+` to `x`) does not open. Phonon uses regular expressions only in its normaliser | None |
| The test of a 257-character literal `Replace` in a BPE tokenizer only checks that it opens | The test would pass if encoding skipped the replacement; encoding 257 `a`s with `b` in the vocabulary and checking the id would show it (`programs/regression/local_models_unigram.obs`) | None |
| An amount after "a" or "an" keeps the singular only before a listed noun | "a $5 government contract" reads "a five dollars government contract", and so does an amount with cents | Write the amount in words |
| A currency word or a scale further from the amount is not seen | "$5 fresh dollars" reads "five dollars fresh dollars": only capitalized words and a few others, such as `more` and `US`, are looked past | Write the symbol or the word, not both |
| "+1" takes the plural | "The reading was +1 kg." reads "plus one kilograms"; the value and unit are right | None |
| A very wide `Sequence` of `Prepend` steps is accepted | A tokenizer with 20,000 one-character `Prepend` steps copies about 200 million characters to encode `a`: each step copies the whole text, and only the depth of a sequence is bounded | Do not load such a file |
| A Metaspace with `"prepend_scheme": "first"` is refused; Hugging Face accepts it | A tokenizer that marks only the first split does not open. Phonon does not use it | None |
| A Unigram tokenizer with a `Digits` pre-tokenizer is refused; Hugging Face accepts it | A model that splits `a12` into `a`, `1`, `2` before segmentation does not open. Only Metaspace is read for Unigram; Phonon uses no `Digits` step | None |
| After "the", an amount keeps the plural | "The $5 fee is waived." reads "The five dollars fee is waived."; the amount is right, the grammar is not | Write the amount in words |
| A measure before a noun keeps the plural | "a 5 min drive" reads "a five minutes drive", and "a 10 kg bag" likewise | Write the measure in words |
| A long literal pattern is slow on text that nearly matches it | `a` followed by 4,095 `b`s on a million `a`s is about four billion matcher steps: the time grows with the length of the text times that of the pattern | Do not load such a file |
| The comma-locale path is tested only where the test runs under such a locale | `Scores()` in `programs/regression/local_models_unigram.obs` would pass without the conversion on a dot-decimal runner | Run it under `LC_ALL=de_DE.UTF-8` |
| The shared-normalizer test does not show that its threads overlap | The workers are not started together, so it could pass with them run one after another | None |
| A contrived pre-tokenizer multiplies its pieces without limit | A `Sequence` of 40 `Metaspace` steps that alternate two replacement characters, each adding its prefix and splitting, makes over 100 million pieces from one letter. Nesting depth is bounded, the number of pieces is not | Do not load such a file |
| Cents of two currencies sound alike | "US fee: $0.50, EU fee: €0.50." reads "fifty cents" for both: the number is right, the currency is not said | Write the currency's name |
| A very wide `Sequence` of regular-expression `Replace` steps is accepted and slow | 10,000 steps that map `a` to `a` read a 100,000 character input about a billion positions in all; each step is within the pattern and growth limits | Do not load such a file |
| Streaming loses a character a contrived decoder chain keeps | With `ByteLevel` then `Metaspace` whose replacement is U+FFFD and `prepend_scheme: always`, `Decode` of the tokens `Ã` and `©` gives `é`; a `TokenizerStream` gives nothing: the window closes on the provisional U+FFFD that Metaspace removes | Use `Decode` |
| `TextNormalizer` sees a foreign currency only in the amount's own sentence | "Prices are in MXN. The fee is $5." reads "five dollars" | Name the currency in the amount's sentence, or turn the normaliser off |
| `TextNormalizer` drops punctuation that ends a quoted web address | `Open "https://example.com/wiki/Help!"` says the path without its `!`: the mark is taken for the sentence's | Write the address without quotes and marks |
| A BPE ByteLevel decoder maps a piece that mixes byte-alphabet and other characters one character at a time; `tokenizers` 0.22.2 and 0.23.3 keep the whole piece, as the Unigram path now does. Left so BPE decodes as before | Trained vocabularies hold only the byte alphabet; only a hand-made piece or added token can differ | Apply the Unigram rule to BPE, with a test against `tokenizers` |
| `TextNormalizer` reads counts in a compact month list as days | "In October 12, in November 15, and in December 20 people enrolled." reads "twelfth" and "fifteenth": a comma after the number is enough to make it a date | Ask for a year or an ordinal where the month follows "in" |
| `TextNormalizer` misses a standalone "I" joined to a dash, and reads `pm` meaning picometres as a time | "the 5 am I—first or last?" reads "a.m."; "a 5 pm resolution" reads "five p.m." | Write the words out, or turn the normaliser off |
| A tokenizer file whose normaliser `Prepend` is very long makes added-token matching quadratic | Encoding is very slow with a hand-made file; no published tokenizer does this | Use a published tokenizer file |
| A `Replace` pattern of hundreds of assertions recurses once for each | 300 `^` before an `a` pass the pattern's limits, and encoding then exceeds `--call-depth=256` | Bound assertions in a row, or run them in a loop |
| `TextNormalizer` knows a fixed set of currency signs, codes and words | An amount beside a sign or word outside it, such as one in Cyrillic or Arabic letters, is read as a decimal where it has three digits after one point | Add the ones that English text carries |
| The long-input tests check one size, a time limit and a count of ids | A change that makes time quadratic, or gives wrong ids in the right number, can pass | None needed |

## Speech input (`audio_input.h`)

| Issue | What a user sees | Workaround |
|---|---|---|
| A WAV file whose samples are inside a `LIST` chunk of type `wavl` (segments of `data` and `slnt`) is not read; only a top-level `data` chunk is | "The WAV file has no samples ('data' chunk)" for a segmented WAV file, which few programs write | Save it as an ordinary WAV file |
| An 8-bit WAV of unstated length can end with its padding byte read as a sample | A click at the end of a piped 8-bit recording | Write 16-bit audio |
| Two audio feature tests are loose: short resampling cases ignore NaN, and errors that cancel in row and frame sums pass | Nothing today |  |
| `log_mel_window` trusts a hand-built `MelFilters` | Unreachable from audio files; only native callers | Use `make_mel_filters` |

## Local speech output (`API.Onnx` voice generator)

| Issue | What a user sees | Workaround |
|---|---|---|
| What a graph does inside one run is not bounded. `voice_generator.h` checks what the two graphs declare and what they return, and holds its own memory to the frame cap and the cache limits (`voice_rules.h`), but a graph with the right signature can still allocate a huge tensor or loop for a long time inside ONNX Runtime before anything comes back. A run has no deadline: nothing in this library sets ONNX Runtime's terminate flag yet. The other local-model classes have the same limit | A graph from an untrusted source can exhaust memory or hang on its first sentence | Load speech models from a source you trust, as with any model |
| A seed gives the same noise bit for bit only under the default floating-point mode. A thread set to flush subnormal values to zero gets zeros where another gets tiny values, at a temperature near `1e-80` | Nothing at a temperature a speech model uses | Leave the floating-point mode alone, or use a usual temperature |
| A seed gives the same audio only on the same ONNX Runtime version and thread count: the noise is the same everywhere, the runtime's arithmetic is not (1 step of 16-bit PCM between thread counts, up to 32 between 1.22.1 and 1.32.0) | Audio that is equal to the ear and not to the byte | Compare with a tolerance |
| The decoder's working memory grows with the sentence (the process peaks near 1.5 GB for 40 seconds of speech on Phonon 31M), and after a long sentence the runtime's arena can keep it until the next sentence or the close. It does not add up from sentence to sentence | A process that spoke one very long sentence stays large until it speaks again | Speak sentence by sentence; pass a frame limit for text that is not split |
| `VoiceSynthesizer` returns the audio of a whole text at once | The first sound waits for the last sentence | Speak a sentence at a time |
| A sentence ends at `.`, `!`, `?` or an ellipsis followed by a space, so an abbreviation the normaliser leaves (`Elm Dr. is closed`) can end a chunk | A short pause inside a sentence | Write the word out |
| `voice_parity.obs` needs a downloaded model and reference audio made outside the repository; the script that makes the reference is not in it | The parity numbers cannot be reproduced from the repository alone | Add the reference script with stage V6 |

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

## Vision

| Issue | What a user sees | Workaround |
|---|---|---|
| A 32-bit BMP with an alpha mask is read without its transparency by the vision-language processors | A transparent area reaches the model as black, not white | Convert the picture to PNG |
| A failed ONNX session open can leave the native session allocated when registering it runs out of memory | Memory stays held until the program ends; older than this release | None |
| `FaceDetector->Detect` then `FaceEmbedder->EmbedAll` decodes the picture twice | About 6 ms more per picture on DirectML than the old class | None needed on the CPU |
| YOLO output on DirectML is read and decoded in Objeck | Detection takes 3 to 9 ms longer than the old class on DirectML | Run on the CPU, or keep the old class for now |
| `ObjectDetector` has no setting for a model whose scores are logits | A logits export is refused | A `DetectionDecoder` of your own, or export with its sigmoid |
| A model folder's file name with `..` inside it, as `model..fp16.onnx`, is refused as a path out of the folder (labels too) | The model does not open | Rename the file |
| `DeepLabSession` builds its mask and overlay as if the output were `[1, classes, height, width]`; an `[1, height, width, classes]` one gives the right classes | A wrong mask image | Export the classes first |
| No test decodes an EXIF-turned PNG end to end; only its header is checked, and the JPEG | A build of OpenCV that leaves a PNG unturned would give boxes of another size than the row's | |
| On ARM64 the three OpenCV-linear cases of `local_models_vision_image` compare two sums, not the bytes | A wrong tensor that keeps both sums would pass there | |
| The face smoke test `test_face_detector.obs` checks each landmark only to be near its box | A detector that put all five at the box's centre would pass it | `parity_vision.obs` compares the positions |
| The rotated-face case of `local_models_vision_tasks` takes its expected pixels from `AlignPoints`, which warps with the code `FaceEmbedder` uses | A border filled black instead of reflected would pass both | |
| The face-count regression (`onnx_face_count.obs`) has one face | A `FaceSession` that dropped every face after the first would pass it; it needs a two-face fixture | |
| The SCRFD layout check takes output groups with more rows than the input has anchors, and reads the first of them (`scrfd_decode.h`) | A padded or miswired export gives detections, or none, where it should be refused | |
| `Image->Save` over an existing file empties it before writing, as 2026.12.0 did (`opencv.cpp`) | If the disk fills during the save, `Save` returns false and the old picture is gone | Save to a new name, then rename |
| A detector whose graph yields NaN or infinite numbers is not rejected (`scrfd_decode.h`, `common.h`) | A numerically broken export gives bogus detections or can end the program | Use a working export |
| The face recognizer's output size is not checked (`common.h`) | A graph that takes the same picture but returns 128 numbers is accepted as a face result | Use a 512-number ArcFace model |

## Vision: later review

| Issue | What a user sees | Workaround |
|---|---|---|
| The shared KV cache check compares element counts, not shapes | Nothing with published Phi-3 models; a hand-made decoder could be read in the wrong layout |  |
| The image embedding parity check passes when every vector is zero | Nothing today; a test gap |  |
| The detection parity check passes when neither path finds anything | Nothing today; a test gap |  |

## Vision-language

| Issue | What a user sees | Workaround |
|---|---|---|
| The picture placement check can be fooled by a custom template that moves pictures only when a turn has two or more | A wrong reply with no error; not the published templates | Use the folder's own template |
| The private-use character U+E002 in an earlier reply can make a multi-picture SmolVLM chat be refused | A refused call | Remove the character |
| Two vision-language tests are loose: the DirectML comparison passes when both opens fail, and the pixel check ignores NaN and the second input | Nothing today |  |
| A custom decoder that exposes only `logits` beside its `past_key_values` inputs is refused at the open, though it could run without its cache | A refused open; no published export is like this | Export with the `present` outputs |
| No test runs the deprecated `Phi3Session` on DirectML past its first token with a `GroupQueryAttention` graph | Taking its cache guard out would pass the tests | None needed |
| A custom embedding graph that mixes one feature row into another's position can pass the placement check | A wrong reply with no error; no published export does this | Use the published export |
| A picture within 32768 pixels a side is decoded whole, whatever its pixel count: a 16384 by 16384 transparent PNG takes about 1.8 GB before it is resized | High memory use, or a failed allocation on a small machine | Make very large pictures smaller first |
| A transparent TIFF goes to a vision-language model with its alpha dropped, not over white | What was transparent may be black | Save it as a PNG |
| `do_convert_rgb: false` in a vision-language model's processor settings is not read; pictures are always converted, transparency over white | A custom folder's setting has no effect; the published folders ask for the conversion | Convert pictures as you want them first |
| The oversized-picture tests see the refusal's message and not whether the pixels were decoded first | A change that decoded before refusing would still pass | None needed |
| A PNM, PAM, PFM, Sun raster, Radiance HDR, JPEG 2000 or BigTIFF picture over 32768 pixels a side is decoded before it is refused; only PNG, JPEG, GIF, WebP, BMP and TIFF headers are read first (OpenCV offers no size query, and swapping its allocator would race other threads) | Memory for a picture that is then refused, at most OpenCV's 2^30 pixels | Give pictures in a format whose header is read |
| A custom vision-language decoder that leaves the width of `inputs_embeds` symbolic keeps the configured context, so a prompt past what 2^28 embedding numbers hold is refused only after the embedding graph has run | A late refusal; the published Phi-3 Vision export declares its width | Declare the width in the export |
| With `model=` naming a text decoder, a damaged `objeck_model.json` still refuses the open; a `description` of `{}` falls back to the folder's own graphs without saying so | A refused open, or graphs found by name | Fix or remove the file |
| The DirectML attention checks are skipped when the probe graph does not open, on a machine that has DirectML too | A test that would pass over a session-opening regression | None needed |
| The Phi-3 Vision pixel reference follows the same crop and padding rules as the library, written again | A shared mistake in them would pass | None needed |

## Local models: wrong input

| Issue | What a user sees | Workaround |
|---|---|---|
| Phi-3 Vision on the CPU runs a whole prompt in one pass, so memory grows fast with its length: 7.5 GB at 2,000 words, 12 GB at 4,000, over 80 GB at 20,000. The context it allows is 87,381 tokens. The KV cache alone is about 0.8 MB a token; feeding the prompt in pieces (`token_generator.h`) would bound the rest | The machine swaps, or the run fails after a long wait | Keep prompts short, or lower `max_position_embeddings` in the folder's `config.json` |
| A model folder given as the path of a file says "does not exist" | Misleading message | Give the folder |
| `ObjectDetector`, `FaceDetector` and `FaceEmbedder` on an empty or wrong folder report a missing `decoder` or `align` setting, not a missing `objeck_model.json` | Misleading message | Check the folder |
| A session that ONNX Runtime does not open says only "the reason was written to the error stream" in `GetError` | The reason is not in the program's error text | Read the error stream |
| An unknown or misspelled session option key, such as `EP`, is ignored | The default provider runs | Spell `ep` as documented |
| A `TextGenerator` folder whose graph is `onnx/model_q4.onnx` is not found without the `model` setting | A refused open that says so | Pass `model` |
| Opening local model sessions without `Close()` keeps them until the program ends (about 100 MB and 46 threads for a small classifier) | Memory and threads grow in a loop | Call `Close()` |

## MP3 writer

| Issue | What a user sees | Workaround |
|---|---|---|
| The Lame WAV example accepts a file whose RIFF header claims more bytes than it has | A damaged file with all its samples is encoded | Check the file first |
| The Lame examples exit with status 0 when a conversion fails | A script may use an older output file | Check for the printed error |
| Two Lame tests are loose: a one-sample clip with no audio frames passes, and an empty array passes as `Nil` | Nothing today |  |

## Voice generator

| Issue | What a user sees | Workaround |
|---|---|---|
| The voice adapter leaves the last frame count, capped flag or error in a reused argument array | A wrapper that reuses arrays reads stale values | Read them only for the result just returned |
| The voice generator takes only the newest block of a flow output; an export that revised earlier frames would be heard without the revision | Not the case for Phonon |  |
| The voice generator checks the whole cache for bad values on every step | Long sentences may be slower; not measured | Shorter sentences |
| Two voice tests are loose: a changed voice is not checked for changed audio, and expected PCM uses the production conversion | Nothing today |  |
| `VoiceAudio->Save` truncates the file it replaces before it writes the new one | When the write fails for want of space, the old recording is lost and a partial WAV can be left | Save to a new name, then rename |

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
