# Objeck v<VERSION>: is it ready to release?

You are the independent QA for this release. Review the checked-out commit and decide, by your own judgment, whether v<VERSION> is ready to be tagged and published.

## What is being released

- Changes since the last release: `git diff v<PREVIOUS>..HEAD`. The change log is `CHANGELOG.md`.
- Committed `.obl` libraries are build products of `core/compiler/lib_src`; CI compares them byte for byte with a rebuild.
- The change log's `Unreleased` date is filled in when the release is made.

## The language

Objeck is a statically typed, object-oriented and functional language, unrelated to Java or C# despite the resemblance. `obc` compiles `.obs` source to bytecode (`.obe` programs, `.obl` libraries) and `obr` runs it on a VM with a JIT and a generational collector. The compiler, VM and libraries are all in this repository, under `core`.

Reading it:

- `#` starts a line comment; `#~ ... ~#` is a block or doc comment.
- `:=` assigns, `=` compares, `<>` is "not equal" and, before an expression, "not". `&` and `|` are the logical operators.
- A block ends with `};`, after the last `else` of an `if` chain.
- `function` is static and `method` belongs to an instance. A method without `public` is private.
- `@name` is an instance field, `@self` the instance, `New` a constructor, `Parent()` the base constructor, `class B from A` inheritance.
- `Vector->New()<String>` is a generic type; `->` calls; `x->As(T)` casts; `x->TypeOf(T)` tests the type.
- `Nil` is null; `a ?? b` takes `b` when `a` is `Nil`; `c ? a : b` is the conditional.
- `"{$name}"` interpolates a variable into a string.
- `each(i : n)`, with `n` an `Int`, counts 0 to `n - 1`. `each(i : x)`, with `x` an array or collection (`Vector`, `JsonElement`), gives its indexes. `each(v in x)` gives its elements.
- `for(i := 0; i < n; i += 1;)` and `while` are the other loops.

More: `docs/web/guide_language_sugar.html`, and the programs in `programs/regression`.

## Earlier rounds

Replace this section for each release. Reviews of earlier commits of this release led to changes in:

- the JSON parsers, the OpenGL bindings, the release scripts and the live AI tests;
- AI streaming: events that are not JSON, several Gemini candidates, `Close()`, and checking a chunked or `Content-Length` body after a reply's last event;
- HTTP reading: chunk sizes and their overflow, `Content-Length` values and repeats, and the time limit on the read after the last event;
- `HttpStream->ReadLine` returning a line as soon as it arrives, empty data events in Gemini `StreamContent`, and the status of Ollama `Pull`, `Push` and `Create` when an error follows success;
- early `Close()` and the wait after the finish reason on OpenAI chat streams, and long or cut-off response headers in `HttpStream` and `StreamPost`;
- what Ollama `Pull`, `Push` and `Create` read after `success`, and over-long or codeless status lines;
- replies with no length or chunk framing that go quiet after their last line;
- printing, storing or returning a Gemini error (streamed, batch and operation ones too) before the key and upload address are masked;
- Windows ARM64 codec DLLs missing from the signing lists;
- a Gemini upload address echoed before it was read, or by its path, and a key lost from a shared list
  when two requests ran at once (each reply and stream event now has its own key struck as it arrives);
- a Gemini delete ignoring the configured certificate, and a key with a backslash missed in a stream;
- a key left in downloaded batch results, in an error with no message, and in a refused upload host;
- an escaped or short key left in an error, and half of a streamed call's arguments accepted;
- a short key spelled with an escape in downloaded batch results, a key left partly shown by a cut
  header value, and an Ollama key lost when two first requests ran at once;
- an upload address only mentioned in a refused start, a key put together from a stream's pieces, a
  short key in a finish message, and an Ollama key lost while keys were being changed;
- a Gemini part marked `thought: false`, a long response header in `HttpClient` and `HttpsClient`, and
  an Ollama environment key that changed before the reply came;
- a shared list of Ollama keys behind a lazily made lock (gone: each request strikes its own), thoughts of
  two interaction steps joining into a key, and a response head cut off before its blank line;
- a key spelled with JSON escapes in a server's error, and Ollama masking that rewrote good replies (it now
  rewrites only the `error` and `status` members, and only when they spell the key);
- Ollama connection errors that quote a server's header without the request's key being struck, a short key
  in a status, and a release dry run that could repair and re-sign a published checksum file;
- an upload path dressed up as `path=/x` in a refused upload's error, and a key of digits that a server
  sends back as a JSON number;
- an upload path spelled with JSON escapes in a refusal that is not a JSON object, and an Interactions
  event whose `interaction` or `step` is not an object crashing the program;
- a key holding a backslash missed once escapes were undone, and a streamed delta without its piece
  (Gemini Interactions and Anthropic) leaving a reply or a tool's input that read as whole;
- halves of a key in separate parts or steps of a reply that was not streamed (Gemini joins them when
  read), and a `thought_summary` delta without its text;
- an upload grant under eight characters, or a piece of the upload path alone, left in an error, and an
  OpenAI Responses stream that finished without a response object or lost a delta in silence;
- a percent-decoded upload grant in an error, halves of a key in a downloaded batch reply, and OpenAI
  `ChatStream` dropping a tool-call piece of the wrong kind;
- after an audit of every stream reader for both of those classes: pieces dropped in silence by the
  OpenAI, Gemini, Anthropic and Ollama readers, OpenAI and Anthropic errors that quoted the key, and
  an accepted upload reply that echoed its grant.

Two choices made along the way, for you to judge: that read is bounded to 2 seconds and 64 KiB, so a later cut goes unnoticed, as does any cut of a body that runs to the connection's close; and the JSON parsers accept raw control characters in strings.

## How the work is checked

A commit under review also gets a Linux build, which may still be running: it rebuilds all the libraries from source, compares them with the committed ones and runs the regression suite. Pull request CI also runs `core/release/deploy_windows.cmd` on Windows, including the example games and the copy steps after them.

## Verdict

Make the first line of your answer exactly `VERDICT: READY` or `VERDICT: HOLD`.

Then list your findings, those that block the release first. For each, give the file and line, how to reproduce it, whether it is new since v<PREVIOUS>, your confidence, and why it does or does not block. Say what you did not check.

## Rules

- Read only. Do not change files, push, tag or publish.
- Never open `*.dat` or other key files, and make no calls to AI providers or other outside services.
