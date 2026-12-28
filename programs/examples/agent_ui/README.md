## Objeck Agent Studio

An OpenGL window that shows an agent at work: its prompt, each model call, every tool call as it
queues, runs and finishes (with the arguments it was given and what came back), the question it asks
you before doing something dangerous, and the final answer typed out at the end. A timeline in the
corner lays the model calls and tool calls on one time axis.

![The agent has asked for three tools at once; the calculator is running](screenshots/parallel_tools_running.png)

The agent is `API.Agent`'s real loop. It runs on a **background thread** and posts what happens to a
queue; the window drains the queue once a frame. That is the whole contract between the two: the
window never calls into the agent, and the agent never touches OpenGL, so the window keeps drawing
(about 100 frames a second here) whatever the model or a tool is doing. Close it in the middle of a
tool call and it stops the agent first.

### Sound and motion

Every event has a sound, synthesized when it happens (a few short tones, no sound files, so nothing is
written to disk): a soft blip as the model starts to think, a tick as a tool starts, a two-note chime
when it succeeds, a low buzz when it fails, a falling pair when you decline, a ding-dong when the agent asks
you something, a rising phrase for the answer and three steps down when a run fails. `M` turns it off and
`--mute` starts it off; a machine with no sound card is silent without complaint, and a screenshot run
(`--shots`) never makes a sound.

Cards slide in with a ripple off their node on the rail, flash green when a tool succeeds, shake once when
one fails, and the answer throws a short burst of gold sparks.

### Run it

```
play.cmd              Windows
./play.sh             Linux / macOS
```

Needs `obc` and `obr` on the path and `OBJECK_LIB_PATH` set, as for the other OpenGL examples (or build
a deploy tree with `core/release/deploy_windows.cmd` / `deploy_posix.sh`). Or by hand, from this folder:

```
obc -src agent_ui_main.obs,agent_ui.obs,agent_ui_pane.obs,agent_ui_kit.obs,agent_ui_feed.obs,agent_ui_run.obs -lib sdl2,sdl_gl,agent,ai_api,llm_util,regex,net,json,cipher,misc,collect -dest agent_ui.obe
obr agent_ui.obe
```

| key | |
| --- | --- |
| `1` to `5` | choose a story |
| `Enter` / `Space` | run it, or stop it while it runs (the buttons work too) |
| `A` / `D` | approve / decline when the agent asks |
| `R` | clear the screen |
| `M` | sound on / off |
| wheel, arrows, `PgUp` `PgDn`, `Home`, `End` | scroll the feed; `End` follows the newest card again |
| `Esc` | quit |

### No key, no network

By default a **scripted model** plays one of five stories. It waits like a slow model would and
answers from a script, but everything the loop does around it is real: the tools are real functions
(the calculator really calculates), the loop checks their arguments against a schema, times them,
turns a failure into an error the model reads, and asks the approver before it runs a tool marked
dangerous.

| story | what it shows |
| --- | --- |
| 1. Parallel tools | three tool calls in one model turn |
| 2. Recover from a failure | a tool errors, the model searches, picks another route and answers |
| 3. Ask before acting | `send_email` is dangerous: the loop stops and the window asks you. Decline it and the model finds out |
| 4. Chain of lookups | each call needs the one before it: a knowledge-base search finds the daily allowance, the calculator multiplies it by fourteen days |
| 5. Two approvals | two weather lookups in parallel, then two `send_email` calls in one turn: the window asks about each. Decline and the model says what it held back |

![The model reads a tool's error and routes round it](screenshots/recover_from_failure.png)

![A dangerous tool waits for you](screenshots/ask_before_acting.png)

![Approved: the tool runs and the answer is typed out](screenshots/approved_and_answered.png)

### Two agents, one question

The window can hold two lanes. Each is its own agent loop on its own thread, with its own queue, so
a slow lane never holds up the other, and the question that is waiting longest is the one you are asked.

```
play.cmd --dual                          two scripted models, no key
play.cmd compare                         OpenAI and Gemini, live, on the same question
play.cmd compare "your question" --openai gpt-6-luna --gemini gemini-3.5-flash-lite
play.cmd compare --claude                add Claude as a third lane (--claude MODEL picks the model)
```

`--dual` needs nothing: lane A explains each step before it asks for tools, lane B goes straight to the
tools, and you watch the two loops differ on the same story. `compare` runs the real thing, `API.AI`'s
`OpenAIChatModel` and `GeminiModel` behind `API.Agent`, offered the same tools (the calculator, the weather, the
knowledge-base search, and `send_email` behind the approval question). With no question typed, keys `1` to `5` (or the pills in the header) choose which story's question
every model gets, so the same story runs across models and you can compare their routes. A question typed
after `compare` is asked instead. The keys come from `OPENAI_API_KEY`, `GOOGLE_API_KEY` and, for the Claude lane, `ANTHROPIC_API_KEY`, or from
`openai_api_key.dat`, `gemini_api_key.dat` and `anthropic_api_key.dat` in the working directory, as in `agent_demo.obs`. A lane whose key is missing ends
with the library's own "no API key" message and the other lane still runs.

![Two scripted models on the same question, side by side](screenshots/dual_running.png)

![Both lanes finished: same answer, different routes](screenshots/dual_finished.png)

![Two lanes can ask at once; the one that asked first is answered first](screenshots/dual_approval.png)

`compare` with no keys, which is what this was written on (no call leaves the machine):

![compare without keys: each lane says which key it needs](screenshots/compare_no_keys.png)

### One real model

Name the provider, the model and the question, exactly as in `programs/examples/agent_demo.obs`. The key
comes from the environment (`ANTHROPIC_API_KEY`, `OPENAI_API_KEY`, `GOOGLE_API_KEY`) or a key file in the
working directory; Ollama needs none. The same tools are offered.

```
play.cmd ollama llama3.2 "What is 17 * 23, and what is the weather in Paris?"
play.cmd anthropic claude-sonnet-5-5 "..."
```

(Only the scripted model was exercised while this was written: there were no keys and no Ollama server,
so the live paths are untested here beyond their failure cards.)

### What was here before

`programs/examples/mcp_canvas.obs` (two painters, Claude and OpenAI, drawing on one canvas through an
in-process MCP server, in SDL2) shows agents using tools to make something. `agent_demo.obs` is the
offline agent with no window. Neither lets you watch the loop itself: the model calls, the tools that run
at once, the failure the model reads, the question it asks you. That is what this adds, over the same
`API.Agent`.

### Files

| file | |
| --- | --- |
| `agent_ui.obs` | the window: layout for one lane or two, input, the header, the sidebar, screenshots |
| `agent_ui_pane.obs` | one lane: its queue, its cards and how they are drawn, its scrolling and its approval question |
| `agent_ui_kit.obs` | a small 2D toolkit over `Game.OpenGL`'s `Overlay`: anti-aliased rounded corners, glows, shadows, gradients, a text renderer with word wrap and its own cache |
| `agent_ui_feed.obs` | what the window remembers about a run: the cards and the numbers |
| `agent_ui_run.obs` | the agent side: observer, approver, event queue, the scripted model, the tools, the thread |
| `agent_ui_main.obs` | the entry point |

The tests are in the repository's `programs/tests/agent_ui/`: `agent_ui_tests.obs` holds headless
checks of the agent side, run by the regression suite, and `make_regression_test.py` joins them
and the files above into `programs/regression/agent_ui_test.obs` (`--check` fails when that is
stale).

### Why OpenGL and not SDL2

Both can draw this. OpenGL won on three counts. The look comes from alpha: soft shadows, glows that
pulse, cards that fade and slide in, a dimmed backdrop behind the approval question. In `Game.OpenGL`
every one of those is one textured, tinted quad with real blending and a scissor to clip the scrolling
feed, and a corner texture made once serves every card at any opacity. The SDL2 renderer can blend too,
but each tint and fade is per-texture state to set and restore, and there is no clip stack. Second,
the library's `Overlay` already gives rectangles and text over a GL context, so the toolkit here is
about 500 lines on top rather than a renderer. Third, `Game.OpenGL` is where the headless recipe lives
(a hidden window and `GL->ReadPixel`), which is how the screenshots here were taken, by the program
itself: `obr agent_ui.obe --shots DIR --story 1` runs one story in a hidden window and writes PNGs.

The two limits worth knowing: `Overlay` only caches 64 strings, which a scrolling feed overflows every
frame, so the toolkit keeps its own text cache; and it has no rounded shapes, hence the corner textures.

### Options for tests and screenshots

`--story N` (0-4) picks a story, `--auto` runs it at once and approves the question by itself, and
`--shots DIR` (with `--dual` for two lanes) runs one story in a hidden window, saves PNGs of it to `DIR` and leaves. Taking a picture
reads the framebuffer one pixel per call, which takes tens of seconds, so the agent is frozen
meanwhile (`Pace`) and the picture shows what the run looked like at that moment.
