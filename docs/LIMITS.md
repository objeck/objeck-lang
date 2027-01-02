# Documented limits

Behaviour that is strict on purpose, or that only affects our own tests. It is not counted in the
[backlog](BACKLOG.md). A limit that turns out to give a wrong result or expose a secret goes back there.

## Reading input

| Limit | What a user sees | Workaround |
|---|---|---|
| `ReadLine` on a socket or a pipe returns a line longer than 1 MiB (1,048,576 bytes) in pieces, one to a call. The bound keeps a peer that sends no line end from taking the program's memory | One line reads as several | Read bytes with `ReadBuffer` |

## AI models (`API.AI`)

| Limit | What a user sees | Workaround |
|---|---|---|
| One `AiLog` serves one agent run at a time: a model call made directly on the log from another thread while the run is on, or still out when a run starts, is refused, not queued | That call fails with a CONFIG error; one that was already out has been sent, and its answer is dropped | Give the model a log of its own, or wait for the run |
| With `SetUnordered(true)` an agent's run still takes the next unused events in recorded order | A run replayed before a direct call that was recorded before it stops with `replay_mismatch` | Replay the earlier direct calls first, or give the agent a log of its own |
| A recorded stream keeps the reply put together from its events, not the events (by design: a key split across pieces can't be masked in them), and a stream that fails keeps no answer text | A log can't show where the pieces broke or what a failed stream had sent, and members of a piece that the reader does not gather are not in it (Anthropic and Ollama alike) | Call without streaming, or capture at a proxy |
| A recording made with `SetLenient(true)` replays also where the current model would not drop the same options | The replayed reply was made without options the call now says it sends, or the reverse | Compare `GetDropped()`, or record again after changing what a model supports |
| Agent replay does not apply the unsupported-field check a live call applies | A recorded success replays on a model that would refuse | None needed for a true replay |
| A value of a reply under a name such as `token` or `next_token` counts as a credential, also when it is a cursor; only `page_token`, `next_page_token`, `sync_token` and `continuation_token` are kept | That call can't be replayed; the live call is not changed | Give the argument another name, such as `page_token` |
| A Gemini reply with `"content": null` is accepted whole and refused when streamed | The two calls differ for the same answer | None needed; no such reply has been seen |
| ONNX Runtime passes over a `session_config.` key it does not know. The library warns on stderr about a key it does not list, and still gives it to the session; only the switches it lists are checked for `0` or `1` | A misspelled key does nothing, with a warning on stderr | Check stderr, or the key against `onnxruntime_session_options_config_keys.h` |
| A `LocalTextModel` log records the session's settings as given, thread counts and any paths among them | It replays strictly only with the same values | `AiLog->SetCheckSettings(false)` |
| Reasoning data, thought signatures and file links that one endpoint, key or tenant returned are still sent when the program passes that conversation to another one: Chat Completions `reasoning_content` (to the same address), OpenAI Responses items, Claude's content blocks, Gemini parts, steps and file URIs, and a file uploaded to Gemini and added with `GeminiFile->ToPart()` | The other tenant's provider is sent data that means something only to the first; it can refuse the call, and a gateway or compatible server can read it | Keep one conversation per endpoint, tenant and credential |
| A replay compares the credentials a program gives: a key, a credential header, and what an address or a URL in a request holds. A key read from the environment or a key file, which goes only to the provider's own address, is not compared, and a log written by 2026.12.1 or earlier holds nothing to compare | Two such accounts at one provider under one model name record alike, so a replay can return the other's recording | Give the key to the model, or keep one log per account |
| A credential object made of schema words alone, such as `{"type":"string","format":"..."}`, is read as a schema | What it holds is not taken for a credential, so an echo can be logged | Name the member `value`, or register it with `Redactor->Add` |
| A secret that a percent-decoded form of 1 to 3 characters gives is struck where it stands alone, not glued to other letters or digits | It can stay in a reply or a log | Use a longer secret |
| `//name@host` with no scheme, password or path is left as it is, since it reads like a note in a program | A token given that way is in the log file | Write the link with its scheme, or register the token with `Redactor->Add` |
| With `AiLog->SetCheckSettings(false)`, a `LocalTextModel` replay is answered from the log before the model looks at whether its folder changed while it was open | Such a change does not fail the replay | Leave the check on, or open the model again |
| `ai_model_real.obs` checks the folder's sampling defaults in the request the log records, not in the generator's own draws | A generator that drew with other settings than the request says would pass it | The decoder tests in `local_models_ai_model.obs` check the draws themselves |
| `LocalTextModel` takes a `</think>` that starts a line of an earlier answer for the end of its reasoning, also when the answer only quotes it there | A template that cuts reasoning leaves out what came before it, and the call is not refused | Keep a quoted tag off the start of a line |
| `LocalTextModel` refuses a chat template that changes a turn's words other than as `tojson` or a `</think>` cut does, or that writes other text around a turn depending on what it says | A conversation fails that the template would render with `TextGenerator` | Send a completion, or set a template that writes the words as they are |
