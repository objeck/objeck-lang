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
| The older `openai`, `gemini` and `ollama` libraries, the RAG adapters and `HubClient->SetToken` likely drop a key or token with a trailing space or newline (read from code, not tested) | The call goes out without it and is refused | Trim the value |
| The save race test, the old-header replay checks and the `HTTPS://` test accept more than they should (stale file, any reply text, a connection with no request) | Nothing visible | |
| The `ai_request_test` credential-echo and strict-tool checks can pass with broken behaviour | Nothing visible | |

## AI models (`API.AI`)

| Issue | What a user sees | Workaround |
|---|---|---|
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

## Text generation (`API.LocalModels`, `API.Onnx`)

| Issue | What a user sees | Workaround |
|---|---|---|
| `TokenGenerator->New` does not release the generator or its hold on the session if the handle table fails to allocate (`token_generator.h`) | Memory is kept until the program ends; only when it is out of memory | None needed |
| `AnthropicModel->ParseStream` takes more comment lines after `message_stop` than a live stream does | A recorded body that a live call would refuse is read | None needed |
| A decoder that none of the supported tokenizer families has (a longer `Replace` or a `ByteFallback` after `Fuse`, a step after a `Strip` of the end) is not decoded piece by piece | A stream gives the whole text at its end | Use `Chat` or `Complete` |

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
