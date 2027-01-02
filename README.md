<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="core/lib/code_doc/templates/resources/objeck-logo-alt.png">
    <img src="core/lib/code_doc/templates/resources/objeck-logo.png" height="80" alt="Objeck">
  </picture>
  
  <a href="https://www.objeck.org"><img src="docs/web/images/objeck-hero.svg" width="720" alt="Object-oriented, functional and fast: an open source programming language. Nicknamed Gila: a pixel-art Gila monster curls around a gold dot, with mountains and the Denver skyline behind."/></a>
</p>

<p align="center">
<strong>An agentic language and runtime</strong><br/>
A general-purpose, statically typed language, object-oriented and functional, with its own compiler and JIT VM.<br/>
Tools, agents, MCP and local models are built in.
</p>

<p align="center">
  <a href="https://github.com/objeck/objeck-lang/actions/workflows/codeql.yml"><img src="https://github.com/objeck/objeck-lang/actions/workflows/codeql.yml/badge.svg" alt="GitHub CodeQL"></a>
  <a href="https://scan.coverity.com/projects/objeck"><img src="https://scan.coverity.com/projects/10314/badge.svg" alt="Coverity Scan Build Status"></a>
  <a href="https://github.com/objeck/objeck-lang/actions/workflows/ci-build.yml"><img src="https://github.com/objeck/objeck-lang/actions/workflows/ci-build.yml/badge.svg" alt="CI Build"></a>
  <a href="https://github.com/objeck/objeck-lang/actions/workflows/release-build.yml"><img src="https://github.com/objeck/objeck-lang/actions/workflows/release-build.yml/badge.svg" alt="Release Build"></a>
  <a href="https://github.com/objeck/objeck-lang/releases"><img src="https://img.shields.io/badge/release-v2026.12.1-blue" alt="Latest Release"></a>
</p>

<p align="center">
  <a href="https://www.objeck.org/video/objeck_tour.mp4">Watch the 2-minute tour</a> &middot;
  <a href="https://playground.objeck.org">Try it online</a> &middot;
  <a href="#downloads">Download</a> &middot;
  <a href="#quick-start">Quick start</a> &middot;
  <a href="#examples">Examples</a> &middot;
  <a href="#libraries">Libraries</a> &middot;
  <a href="https://www.objeck.org">Documentation</a> &middot;
  <a href="https://github.com/objeck/objeck-lang/discussions">Discussions</a>
</p>

Objeck is a general-purpose programming language with its own compiler and runtime. You write a program in a `.obs`
file, compile it with `obc` and run it with `obr`.

**New to Objeck?** [Start here](docs/GETTING_STARTED.md): install it, write your first program and run it, step by step.

## An agentic language and runtime

Objeck can give AI assistants your own code to use, through MCP (Model Context Protocol). A function is a tool, a program is an MCP server, and an agent is a loop with limits. A doc comment with `@tool` is the whole declaration; the schema comes from the types.

<!-- agent-hero:start -->
```ruby
use API.MCP, Data.JSON;

class Tools {
  #~
  Greet a person.
  @tool
  @readonly
  @param name who to greet
  ~#
  function : Greet(name : String) ~ String {
    return "Hello, {$name}";
  }

  function : Main(args : String[]) ~ Nil {
    server := McpService->New("greeter", "1.0.0");
    Tools->McpTools(server);

    client := McpClient->InProcess(server);
    client->Initialize("demo", "1.0");
    each(tool in client->ListTools()) {
      "{$tool->GetName()}: {$tool->GetDescription()}"->PrintLine();
      tool->GetInputSchema()->ToString()->PrintLine();
    };
    client->CallTool("greet", "{\"name\":\"Ada\"}")->GetText()->PrintLine();
  }
}
```

```console
$ obc -src tool.obs -lib gen_collect,json,net,net_server,cipher,misc,mcp
$ obr tool.obe
greet: Greet a person.
{"properties":{"name":{"description":"who to greet","type":"string"}},"required":["name"],"type":"object"}
Hello, Ada
```
<!-- agent-hero:end -->

Serve it to Claude Code, Claude Desktop or any MCP client with `obr --mcp tool.obe`. Then call servers through typed clients, run agents with budgets, cancel and approval, bound a block of code with `AgentScope`, and use local models through Ollama with no key. Every program on the [Agents page](https://www.objeck.org/agents.html) was compiled and run; the output is what it printed.

### Building with AI? Start here

| Give a model your functions | Serve tools over MCP | Run models your way |
| :-- | :-- | :-- |
| Add `@tool` to a doc comment, hand the class to an agent, and set what it may spend. | `obr --mcp` turns a program into an MCP server for Claude Code, Claude Desktop or any MCP client. | Anthropic, OpenAI and Gemini, Ollama with no key, or ONNX on your own machine. |
| [Agent guide](docs/libraries/agent.md) | [MCP guide](docs/libraries/mcp.md) | [AI APIs](docs/libraries/ai_api.md) and [local models](docs/libraries/local_models.md) |

Nothing to install: open the [playground](https://playground.objeck.org), change a demo and run it.
Using a coding assistant? Give it [llms.txt](docs/web/llms.txt), a short primer whose examples are all tested.

## Why Objeck?

**Built for agents, and for modern development:**
- 🔧 **The language**: classes, interfaces, generics, closures, inferred types, `match` that must cover every case, `?->` and `??` for `Nil`, threads, reflection, serialization
- 🤖 **Agents built in** (programs where an AI model calls your code): `@tool`/`@resource`/`@prompt` declarations, `obr --mcp` servers, typed MCP clients, budgets, cancel and approval, `AgentScope`, actors with supervision, telemetry
- 🏠 **Local or hosted models**: Ollama (no key), Anthropic, OpenAI, Gemini, ONNX, OpenCV — no third-party packages
- 🚀 **JIT-compiled** for performance (ARM64/AMD64)
- 🌐 **Network-complete**: HTTP/1.1 · HTTP/2 · HTTP/3/QUIC · WebSocket · DTLS — all standard library
- 💻 **Developer-friendly**: REPL shell, LSP plugins for VSCode/Sublime/Kate, DAP debugger
- 🌍 **Cross-platform**: Linux, macOS, Windows (x64 + ARM64, including 64-bit Raspberry Pi)

**Perfect for:**
AI/ML prototyping • Computer vision • Web services • Real-time applications • Game development

## Quick Start

To try Objeck with nothing to install, use the [Playground](https://playground.objeck.org): 42 demos across 10 categories in a browser editor.

To install it, follow [Start here](docs/GETTING_STARTED.md), which explains each step. In short:

**Windows:** run the `.msi` installer from the [latest release](https://github.com/objeck/objeck-lang/releases/latest),
open a new PowerShell window, save the Hello World program below (from `class` to the last `}`) as `hello.obs`, then type `obc hello` and `obr hello`.

**macOS:** run the `.pkg` installer from the same page and open a new Terminal window.

**Linux:**

```bash
# Ubuntu and Debian: one package (-arm64 for ARM)
curl -LO https://github.com/objeck/objeck-lang/releases/download/v2026.12.1/objeck-ubuntu24.04-x64_2026.12.1.deb
sudo apt install ./objeck-ubuntu24.04-x64_2026.12.1.deb

# Other Linux (see Platform support below): the archive
curl -LO https://github.com/objeck/objeck-lang/releases/download/v2026.12.1/objeck-linux-x64_2026.12.1.tgz
tar xzf objeck-linux-x64_2026.12.1.tgz
# Linux, optional: the system libraries the SDL2/OpenGL, OpenCV, ODBC and
# LAME bindings use. Everything else runs without it. --check only reports.
./objeck-lang/install_deps.sh
# Sets PATH and OBJECK_LIB_PATH for this shell. Source it, do not run it.
source ./objeck-lang/env.sh

# Hello World
echo 'class Hello {
  function : Main(args : String[]) ~ Nil {
    "Hello World"->PrintLine();
  }
}' > hello.obs

# Compile and run (modern syntax)
obc hello && obr hello
```

📖 **Full docs**: [objeck.org](https://www.objeck.org) &nbsp;·&nbsp; 💡 **Examples**: [below](#examples) and in [`programs/`](programs/README.md)

### Platform support

| Platform | Install with | Notes |
|---|---|---|
| macOS (Apple silicon: M1 and later) | `.pkg`, `.tgz` or `.zip` | macOS 13.3 or newer; nothing else needed |
| Ubuntu 22.04+, Debian 12+ (x64, ARM64) | `.deb` | Nothing else needed |
| Other Linux (x64; arm64 incl. Raspberry Pi 4 or later) | `.tgz` | glibc 2.28 or newer; nothing else needed |

<details>
<summary>Which Linux distributions, and what about v2026.11.3?</summary>

Since v2026.11.4 the Linux release is built against glibc 2.28 with mbedTLS and OpenCV linked in, so the compiler, VM, debugger and REPL need only the C and C++ runtime and zlib, which every distribution has. Each release is run on clean Ubuntu 22.04, 24.04 and 26.04, Debian 12 and 13, Fedora, Arch and AlmaLinux 8 before it is published ([how](docs/design/PORTABLE_LINUX.md)). musl distributions such as Alpine are not supported.

Four bindings use libraries that stay the system's: SDL2 and OpenGL, GTK 3 and GStreamer (OpenCV windows and video), unixODBC, and LAME. A program that loads one without them stops with a message naming the missing library; `./objeck-lang/install_deps.sh` installs them, and the `.deb` lists them as recommended packages.

v2026.11.3 and earlier were built on Ubuntu 24.04 and run only there: they need glibc 2.38 and that release's mbedTLS 2.28 and OpenCV 4.6, so `obr` does not start on Ubuntu 26.04, Debian, Fedora or Arch. Use v2026.11.4 or later on those.

</details>

## Examples

Every program below was compiled and run; the output is what it printed. They are in
[`programs/examples/guides`](programs/examples/guides/), with longer ones and a [guide](docs/guides/README.md)
for each topic. Libraries are named with `-lib`; `obc` does not pull in a library's own dependencies.

### The language

Classes, virtual methods, a generic `Vector`, a closure and string formatting.

<details>
<summary>Program and output (<code>readme_tour.obs</code>)</summary>

```ruby
use Collection;

class Shape {
  @name : String;

  New(name : String) {
    @name := name;
  }

  method : virtual : public : Area() ~ Float;

  method : public : Describe() ~ String {
    return "{$@name}: area {$(Area()):.2}";
  }
}

class Circle from Shape {
  @radius : Float;

  New(radius : Float) {
    Parent("circle");
    @radius := radius;
  }

  method : public : Area() ~ Float {
    return Float->Pi() * @radius * @radius;
  }
}

class Square from Shape {
  @side : Float;

  New(side : Float) {
    Parent("square");
    @side := side;
  }

  method : public : Area() ~ Float {
    return @side * @side;
  }
}

class Tour {
  function : Main(args : String[]) ~ Nil {
    shapes := Vector->New()<Shape>;
    shapes->AddBack(Circle->New(1.5));
    shapes->AddBack(Square->New(2.0));
    each(i : shapes) {
      shapes->Get(i)->Describe()->PrintLine();
    };

    # a function that returns a function (the closure remembers `factor`)
    triple := Scaler(3);
    "triple(14) = {$(triple(14))}"->PrintLine();
  }

  function : Scaler(factor : Int) ~ (Int) ~ Int {
    return \(Int) ~ Int : (x) => x * factor;
  }
}
```

```text
$ obc -src readme_tour.obs
$ obr readme_tour.obe
circle: area 7.07
square: area 4.00
triple(14) = 42
```

</details>

### A database in your program

`Query.Structured` runs SQL over typed in-memory tables, files and archives. A bad query is a message, not a crash. [Query guide](docs/guides/query.md)

<details open>
<summary>Program and output (<code>readme_query.obs</code>)</summary>

```ruby
use Query.Structured;

class Sales {
  function : Main(args : String[]) ~ Nil {
    sales := Table->New("sales", ["region", "item", "qty", "price"]);
    Add(sales, "east", "widget", 10, 2.5);
    Add(sales, "west", "gadget", 4, 10.0);
    Add(sales, "east", "gadget", 3, 10.0);
    Add(sales, "west", "widget", 7, 2.5);

    result := sales->Query("select region, sum(qty * price) as revenue from sales group by region order by revenue desc");
    result->ToCsv()->Print();

    if(sales->Query("select nothing from sales") = Nil) {
      sales->GetError()->PrintLine();
    };
  }

  function : Add(table : Table, region : String, item : String, qty : Int, price : Float) ~ Nil {
    row := table->Insert();
    row->Set("region", region);
    row->Set("item", item);
    row->Set("qty", IntRef->New(qty));
    row->Set("price", FloatRef->New(price));
  }
}
```

```text
$ obc -src readme_query.obs -lib query,misc,net,json,regex,xml,csv,cipher
$ obr readme_query.obe
region,revenue
west,57.5
east,55.0
unknown column 'nothing'
```

</details>

### JSON

Parse, read typed values, build, and tell when the text is not JSON. [JSON guide](docs/guides/data_and_text.md)

<details>
<summary>Program and output (<code>readme_json.obs</code>)</summary>

```ruby
use Data.JSON;

class Json {
  function : Main(args : String[]) ~ Nil {
    root := JsonParser->TextToElement("{\"name\": \"Ada\", \"langs\": [\"en\", \"fr\"], \"age\": 36}");
    name := root->Get("name")->GetString();
    age := root->Get("age")->GetInt();
    langs := root->Get("langs")->Size();
    "{$name} is {$age} and speaks {$langs} languages"->PrintLine();

    doc := JsonElement->New(JsonElement->JsonType->OBJECT);
    doc->Insert("ok", true);
    doc->Insert("count", 3);
    doc->ToString()->PrintLine();

    broken := JsonParser->TextToElement("{\"name\": ");
    "broken text parses to Nil: {$(broken = Nil)}"->PrintLine();
  }
}
```

```text
$ obc -src readme_json.obs -lib json
$ obr readme_json.obe
Ada is 36 and speaks 2 languages
{"count":3,"ok":true}
broken text parses to Nil: true
```

</details>

### Regular expressions

Find, capture, replace. A pattern the engine cannot accept is not OK and matches nothing. [Regular expression guide](docs/guides/data_and_text.md)

<details>
<summary>Program and output (<code>readme_regex.obs</code>)</summary>

```ruby
use Query.RegEx;

class Dates {
  function : Main(args : String[]) ~ Nil {
    text := "shipped 2026-10-31, patched 2026-11-02";
    found := RegEx->New("(\\d{4})-(\\d{2})-(\\d{2})")->Find(text);
    each(i : found) {
      date := found->Get(i);
      "{$(date->GetValue())} is month {$(date->GetGroup(2))}"->PrintLine();
    };

    hidden := RegEx->New("\\d")->ReplaceAll("call 555-0199", "#");
    hidden->PrintLine();

    bad := RegEx->New("a{2,1}");
    "a{2,1} is a valid pattern: {$(bad->IsOk())}"->PrintLine();
  }
}
```

```text
$ obc -src readme_regex.obs -lib regex
$ obr readme_regex.obe
2026-10-31 is month 10
2026-11-02 is month 11
call ###-####
a{2,1} is a valid pattern: false
```

</details>

### Collections

A `Hash` to count, a `Map` to report in key order. [Collections guide](docs/guides/collections.md) and [choosing a collection](docs/COLLECTIONS_GUIDE.md)

<details>
<summary>Program and output (<code>readme_collections.obs</code>)</summary>

```ruby
use Collection;

class Words {
  function : Main(args : String[]) ~ Nil {
    counts := Hash->New()<String, IntRef>;
    words := "the cat and the hat and the bat"->Split(" ");
    each(i : words) {
      seen := counts->Find(words[i]);
      if(seen = Nil) {
        counts->Insert(words[i], IntRef->New(1));
      }
      else {
        seen->Set(seen->Get() + 1);
      };
    };

    ordered := Map->New()<String, IntRef>;
    pairs := counts->GetKeyValues();
    each(i : pairs) {
      ordered->Insert(pairs->Get(i)->GetFirst(), pairs->Get(i)->GetSecond());
    };
    entries := ordered->GetKeyValues();
    each(i : entries) {
      "{$(entries->Get(i)->GetFirst())}: {$(entries->Get(i)->GetSecond()->Get())}"->PrintLine();
    };
  }
}
```

```text
$ obc -src readme_collections.obs
$ obr readme_collections.obe
and: 2
bat: 1
cat: 1
hat: 1
the: 3
```

</details>

### A web server and a client

A one-route server, a request to it, and a clean stop. [HTTP client and server guide](docs/guides/http.md)

<details>
<summary>Program and output (<code>readme_http.obs</code>)</summary>

```ruby
use System.Concurrency;
use Web.HTTP.Server;

class Greeter from HttpRequestHandler {
  New() {
    Parent();
  }

  method : ProcessGet(request : Request, response : Response) ~ Bool {
    name := request->GetParam("name");
    if(name = Nil) {
      name := "world";
    };
    response->SetCodeTypeContent(200, "text/plain", "Hello, {$name}!");
    return false;
  }

  method : ProcessPost(request : Request, response : Response) ~ Bool {
    response->SetCodeContent(405, "Method not allowed");
    return false;
  }
}

class HelloWeb {
  function : Main(args : String[]) ~ Nil {
    # Serve() blocks, so it runs on a thread; port 0 means any free port
    server := Thread->New() {
      New() {
        Parent();
      }

      method : public : Run(arg : System.Base) ~ Nil {
        WebServer->Serve(Greeter->New()->GetClass(), "127.0.0.1", 0);
      }
    };
    server->Execute(Nil);

    while(WebServer->GetBoundPort() = 0) {
      Thread->Sleep(25);
    };
    port := WebServer->GetBoundPort();

    client := Web.HTTP.HttpClient->New();
    response := client->Get(Web.HTTP.Url->New("http://127.0.0.1:{$port}/hello?name=Ada"));
    "{$(response->GetCode())} {$(response->GetContent()->ToString())}"->PrintLine();

    WebServer->Stop();
  }
}
```

```text
$ obc -src readme_http.obs -lib net,net_server,json,cipher
$ obr readme_http.obe
200 Hello, Ada!
```

</details>

### Game search

Describe a game once; `Minimax` and `MonteCarloTreeSearch` choose moves. [Game AI guide](docs/guides/ai.md)

<details>
<summary>Program and output (<code>readme_ai.obs</code>)</summary>

```ruby
use System.AI;

class Nim implements GameState {
  @stones : Int;
  @a_to_move : Bool;

  New(stones : Int, a_to_move : Bool) {
    @stones := stones;
    @a_to_move := a_to_move;
  }

  method : public : GetMoves() ~ Int[] {
    count := @stones < 3 ? @stones : 3;
    moves := Int->New[count];
    each(i : count) {
      moves[i] := i + 1;
    };
    return moves;
  }

  method : public : Apply(move : Int) ~ GameState {
    return Nim->New(@stones - move, <>@a_to_move);
  }

  method : public : IsTerminal() ~ Bool {
    return @stones = 0;
  }

  # +1 when player A took the last stone, -1 when B did
  method : public : Evaluate() ~ Float {
    if(@stones > 0) {
      return 0.0;
    };
    return @a_to_move ? -1.0 : 1.0;
  }

  method : public : IsMaximizing() ~ Bool {
    return @a_to_move;
  }
}

class Play {
  function : Main(args : String[]) ~ Nil {
    state := Nim->New(10, true)->As(GameState);
    "Minimax takes {$(Minimax->New(12)->FindBestMove(state))} of 10 stones"->PrintLine();
    "Monte Carlo takes {$(MonteCarloTreeSearch->New(2000, 1.414, 7)->FindBestMove(state))} of 10 stones"->PrintLine();
  }
}
```

```text
$ obc -src readme_ai.obs -lib ai
$ obr readme_ai.obe
Minimax takes 2 of 10 stones
Monte Carlo takes 2 of 10 stones
```

</details>

More: [all the guides](docs/guides/README.md), the numbered programs in [`programs/deploy`](programs/deploy/README.md) that ship with every release, and [what is new in v2026.12.1](#whats-new).

## Libraries

A library is ready-made code you can use in your program. All of these come with Objeck. New to them? See [Use a library](docs/GETTING_STARTED.md#4-use-a-library).

`lang` and `gen_collect` are linked by default; name any other with `-lib`, as in `obc -src app.obs -lib json`. `obc` does not pull in a library's own dependencies, so copy the whole list from the table.

Each name opens a page with a short program and how to run it. See also the [library index](docs/libraries/README.md), the [library source](core/compiler/lib_src/README.md) and the [API reference](https://www.objeck.org/api/latest/).

To call C or C++ code of your own, see [Writing native libraries for Objeck](docs/native_interface.md), which starts from a [small worked example](programs/examples/native/README.md).

### AI and language models

Developer guide: [docs/AI.md](docs/AI.md). Where to get models: [docs/MODELS.md](docs/MODELS.md).

| Library | What you get | `-lib` |
|---|---|---|
| [OpenAI](docs/libraries/openai.md) | OpenAI's own services: speech, realtime, images, files, vector stores, batches and moderation (needs a paid API key) | `openai,ai_api,llm_util,regex,net,net_server,json,cipher,misc` |
| [Gemini](docs/libraries/gemini.md) | Google's own services: files, context caches, batches and File Search stores (needs an API key) | `gemini,ai_api,llm_util,regex,net,net_server,json,cipher,misc` |
| [AI models](docs/libraries/ai_api.md) | Ask Claude, OpenAI, Gemini, Ollama or a stand-in model the same way, and record and replay the calls | `ai_api,llm_util,regex,json,net,cipher,misc` |
| [Ollama](docs/libraries/ollama.md) | Run a chat model on your own computer, with no account or key | `ollama,ai_api,llm_util,regex,json,net,cipher,misc` |
| [Agent](docs/libraries/agent.md) | Let a model call your functions to get a job done, with limits and your approval | `agent,ai_api,llm_util,regex,json,net,cipher,misc` |
| [MCP](docs/libraries/mcp.md) | Offer your functions to AI assistants such as Claude (Model Context Protocol) | `gen_collect,json,net,net_server,cipher,misc,mcp` |
| [LLM utilities](docs/libraries/llm_util.md) | Fill in prompts and check that a model's answer has the shape you asked for | `@ai_api` |
| [RAG kit](docs/libraries/rag.md) | Answer questions from your own documents and say where each answer came from | `rag,ml_vector,@ai_api` |
| [Actor](docs/libraries/actor.md) | Workers that send each other messages and are restarted if they fail | `gen_collect,concurrent,actor` |
| [Telemetry](docs/libraries/telemetry.md) | Time your code and see how slow the slowest calls are | `telemetry,gen_collect,json` |
| [Model downloads](docs/libraries/ai_hub.md) | Download a trained model from Hugging Face by name | `gen_collect,cipher,json,net,ai_hub` |
| [Model servers](docs/libraries/inference.md) | Use a model that is running on another computer | `models,net,json,cipher,gen_collect,inference` |
| [LLM evaluation](tools/llm_eval/README.md) | Test how well a language model writes Objeck | &mdash; |

### Machine learning, language and vision

| Library | What you get | `-lib` |
|---|---|---|
| [Machine learning](docs/libraries/ml.md) | Learn from a table of examples and predict new ones | `ml,csv,gen_collect` |
| [Probabilistic programs](docs/libraries/probabilistic.md) | Describe how something happens and ask what most likely caused what you saw (v2026.12.1 or later) | `ai,gen_collect` |
| [Game search](docs/guides/ai.md) | Let the computer choose moves in a game | `ai` |
| [Statistics](docs/libraries/stats.md) | Averages, spread, and whether a difference is real | `stats,gen_collect` |
| [Plotting](docs/libraries/plot.md) | Draw line, bar and scatter charts and save them as pictures | `plot,gen_collect` |
| [NLP](docs/libraries/nlp.md) | Split text into words, score it as positive or negative, search it | `nlp` |
| [OpenCV](docs/libraries/opencv.md) | Read, change and save pictures and video | `opencv,cipher,json` |
| [ONNX Runtime](docs/libraries/onnx.md) | Run a trained model, for example to find objects in a photo | `models,opencv,cipher,json,onnx` |
| [Face recognition](docs/libraries/face_recognition.md) | Find faces in photos and tell whether two show the same person | `models,opencv,cipher,json,onnx` |
| [Phi-3 and Phi-3 Vision](docs/libraries/phi3.md) | Run a small chat model on your own computer | `@local_models` |

### Web and networking

| Library | What you get | `-lib` |
|---|---|---|
| [HTTP/1.1 client and server](docs/guides/http.md) | Fetch web pages and write a web server | `net,net_server,json,cipher` |
| [Web.Server](docs/libraries/web_server.md) | A web server where you write one method that answers each request | `web_server,net,net_server,json,cipher` |
| [JSON-RPC](docs/libraries/json_rpc.md) | Let one program call functions in another over a network | `json_rpc,json,net,cipher` |
| [HTTP/2](docs/libraries/http2.md) | Fetch from web sites with the newer HTTP/2 protocol | `net_h2,net,cipher,json` |
| [HTTP/3 (QUIC)](docs/libraries/http3.md) | Fetch from web sites with the newest HTTP protocol | `net_quic,net,cipher` |
| [OAuth](docs/libraries/oauth.md) | Let users sign in to a web service from your program | `net_server,net,json,cipher` |
| [RSS](docs/libraries/rss.md) | Read news and blog feeds | `rss,xml,net,cipher` |

### Data

| Library | What you get | `-lib` |
|---|---|---|
| [JSON](docs/libraries/json.md) | Read and write JSON, a common text format for data | `json` |
| [JSON streaming](docs/libraries/json_stream.md) | Read a JSON file too big to load all at once | `json_stream` |
| [XML](docs/libraries/xml.md) | Read and write XML, another text format for data | `xml` |
| [CSV](docs/libraries/csv.md) | Read and write spreadsheet-style text files | `csv` |
| [Query](docs/guides/query.md) | Ask SQL questions of data in memory and in files | `query,misc,net,json,regex,xml,csv,cipher` |
| [SQL and ODBC](docs/libraries/odbc.md) | Store and look up data in a database | `odbc` |
| [Collections](docs/guides/collections.md) | Lists, maps, sets and queues | nothing |

### Graphics and games

| Library | What you get | `-lib` |
|---|---|---|
| [3D graphics (OpenGL)](docs/opengl.md) | Draw 3D scenes with lights and shadows | `sdl2,sdl_gl` |
| [2D games (SDL)](docs/libraries/sdl.md) | Open a window and make 2D games with sound | `sdl2,sdl_game,json,gen_collect` |
| [MP3 audio](docs/libraries/lame.md) | Save sound as an MP3 file | `lame` |

### Utilities

| Library | What you get | `-lib` |
|---|---|---|
| [Regular expressions](docs/libraries/regex.md) | Search text for patterns and replace them | `regex` |
| [Encryption and hashing](docs/libraries/cipher.md) | Scramble data so only someone with the passphrase can read it | `cipher` |
| [Exact arithmetic](docs/libraries/math.md) | Huge whole numbers, exact fractions and complex numbers | `math` |
| [Concurrency](docs/libraries/concurrency.md) | Do several things at the same time and wait for them | `concurrent` |

## Language Features

**Object-Oriented**
- Inheritance, interfaces, generics
- Type inference and boxing
- Reflection and dependency injection
- [Object-oriented features, with examples →](docs/FEATURES.md#oop)

**Functional**
- Closures and lambda expressions
- First-class functions
- [Closures and functions, with examples →](docs/FEATURES.md#functional)

**Strings & Formatting**
- Interpolation with expressions: `"{$i + 1}"`, `"{$obj->M()}"`
- Format specifiers: `"{$pi:.2}"`, `"{$n:05}"`, `"{$v:x}"`
- Positional templates: `String->Format("{0} = {1}", a, b)`
- [String formatting, with examples →](docs/FEATURES.md#strings)

**Platform Support**
- Unicode, file I/O, sockets, named pipes
- Threading with mutexes
- [Files, sockets and threads, with examples →](docs/FEATURES.md#platform)

## Downloads

**Latest Release:** [v2026.12.1](https://github.com/objeck/objeck-lang/releases/latest)

Every file below is on the [latest release page](https://github.com/objeck/objeck-lang/releases/latest); `<VERSION>` is the number in the release's name.

| Platform | Architecture | File to download |
|----------|--------------|------------------|
| **Windows** | x64 | `objeck-windows-x64_<VERSION>.msi` (installer) or `.zip` |
| **Windows** | ARM64 | `objeck-windows-arm64_<VERSION>.msi` (installer) or `.zip` |
| **Linux** | x64 | `objeck-ubuntu24.04-x64_<VERSION>.deb` (Ubuntu, Debian) or `objeck-linux-x64_<VERSION>.tgz` |
| **Linux** | ARM64 | `objeck-ubuntu24.04-arm64_<VERSION>.deb` (Ubuntu, Debian) or `objeck-linux-arm64_<VERSION>.tgz` |
| **macOS** | ARM64 | `objeck-macos-arm64_<VERSION>.pkg` (installer), `.tgz` or `.zip` |
| **Editor support** ([setup](docs/guides/language_server.md)) | any | `objeck-lsp_<VERSION>.zip` |

📦 **Alternative:** [Sourceforge](https://sourceforge.net/projects/objeck-lang/files/) • 📚 **API Docs:** [objeck.org/api/latest](https://www.objeck.org/api/latest/)

> **Note:** Windows installers are signed and timestamped (`CN=Randy Hollines`, Sectigo); the macOS `.pkg` is signed and notarized. Signing uses a hardware token and therefore happens locally after publication, so verify rather than assume — `Get-AuthenticodeSignature <file>.msi` reports `Valid` only when it really is signed. Check any download against the release's `SHA256SUMS`, which is regenerated after signing. The executables and DLLs inside the portable Windows `.zip` archives are not individually signed (see [SIGNING.md](SIGNING.md)), so Windows SmartScreen may ask before running them; the signed `SHA256SUMS` is how to confirm they are the published bytes. Builds are automated on GitHub Actions runners.

### Verifying a download

Every release ships `SHA256SUMS` and an Ed25519 signature over it,
`SHA256SUMS.minisig`. Download both beside the archive:

```bash
obu verify objeck-linux-x64_<VERSION>.tgz SHA256SUMS
```

`obu` checks the signature before it reads a line of the manifest, and refuses a
manifest it cannot verify. Exit codes are distinct on purpose: `0` matches, `1`
does not match, `2` could not be checked.

The manifest matters because it is served from the same place as the assets it
describes — anyone able to replace an archive could replace the manifest to match.
The Linux and macOS archives carry no platform signature at all, so for those it
is the only integrity claim there is. The signature is what an attacker cannot
reproduce.

**The release public key**, for checking out of band — with `minisign`, or against
what `obu` reports:

```
untrusted comment: minisign public key 8237C6B17C7EA6B9
RWS5pn58scY3gv7X3EL/fJaOQli1V0HDwwFVt+2IWqPXBxvE4U1UhxHC
```

Key ID `8237C6B17C7EA6B9`. The same key is committed at
[`core/release/objeck-release.pub`](core/release/objeck-release.pub) and served,
independently of this repository, from
**<https://www.objeck.org/objeck-release.pub>**. A key you can only obtain from
the thing you are trying to verify proves nothing, which is why it is in more
than one place. Check that they agree:

```bash
curl -sS https://www.objeck.org/objeck-release.pub | sha256sum
# 864c6a9951a539ec356520dbeca4f97ec7a5fc9f4fd31d881f659f59bf7a6c04
```

That digest is of the whole 113-byte file, both lines, newline included. The
site serves it as plain text. Design and
key-rotation procedure: [`docs/release_integrity.md`](docs/release_integrity.md).

## What's New

Full details for every release are in the [CHANGELOG](CHANGELOG.md).

### v2026.12.1 ✅
  * **One API for every model** &mdash; `API.AI` (library `ai_api`) gives Claude, OpenAI, Gemini, Ollama and local models the same requests, replies, streaming and tool loops, and `AiModels->Open("provider:model")` picks one by name. The `anthropic` and `nlp_onnx` libraries are gone, the provider libraries no longer ask models anything, and a reply with a missing or wrong field is now an error, not a partial success.
  * **Local models** &mdash; `API.LocalModels` runs an ONNX model folder on your machine: text generation (Phi-3 on the GPU through DirectML), pictures in a conversation, image classification, object detection, faces, segmentation, pose and English speech output. A lock file pins each downloaded file, and `LocalTextModel` makes a local model an `AiModel`.
  * **Probabilistic programs as syntax** &mdash; `model Name(params) ~ Result { x := sample Dist(args); observe ...; return x; }` declares a function that makes random choices and states what it saw, and `infer Name(args) using enumerate()` (or `importance`, `rejection`) returns the distribution of what it returned. These are contextual words, so existing programs compile to the same `.obe`.
  * **Record and replay for models and agents** &mdash; an `AiLog` records every call to a model and an agent's model replies and tool results; replaying it repeats them with no model, no tool and no key, and says where a run differs. Keys are masked before they are recorded.
  * **Security** &mdash; no API key is sent over a TLS connection the VM does not verify, key headers are dropped on a cross-origin redirect, and the web server refuses an oversized `Content-Length`, which allowed request smuggling.
  * **Stricter generics and overloads (check your code)** &mdash; a cast and `TypeOf` check type arguments while the program runs, the better-matching overload wins whatever order they are declared in, and generic code that would fail at run time or load is now refused. A constructor can build its own class, and `Parent(...)` from a `function` is a compile error.
  * **Stricter JSON (check your code)** &mdash; `JsonParser` refuses missing and trailing commas, bare words and content after the document, `StreamParser` reports the right tokens and levels (one lower than before), and `JsonElement->IsInt()` says whether a number fits an `Int`.
  * **OpenGL and games** &mdash; `Game.OpenGL` opens a 4.1 core context where the driver has one and adds tessellation, and Checkers, Draughts Arena and Lifter One ship under `examples/games`.
  * **Testing and release** &mdash; each change is built and tested on Linux and Windows (x64 and ARM64) and macOS (ARM64), and before a release the code also gets an independent review and a Coverity scan.

### v2026.12.0
  * **Faster interpreter and generated code** &mdash; interpreted code (`--jit=off`, cold code and startup) runs 18 to 41% fewer cycles (nbody -40%, mandelbrot -41%, spectralnorm -22%, binarytrees -18%); common-subexpression elimination now fires, so a repeated `a + b` over locals is computed once; JIT method entries are aligned on AMD64, which ends build-to-build swings of up to 24%; the JIT inlines the class-id load; `String->Equals` and `String->Compare` are native VM traps.
  * **Sparse machine learning** &mdash; `System.ML.SparseMatrix` is a native CSR matrix; `LogisticRegression` fits it with an L-BFGS solver; `DenseNetwork` trains and predicts on it (equal to the dense path to about 1e-12) and skips zero entries in matrix products (32x on bag-of-words input); `TF_IDF` counts terms natively, gives bit-identical results and returns rows as a `CsrMatrix`.
  * **A fuller CNN library** &mdash; `BatchNorm` and `GlobalAvgPool` layers, the PyTorch default initializer, datasets resident on the host or the GPU, matrix products chosen at run time (AVX2 + FMA with an SSE2 fallback, 1.2 to 1.5x) and a hand-written NEON `Gemm` for Windows ARM64 (a training step on a Snapdragon X went from 847 ms to 143.9 ms on one thread); a throwing pool worker no longer terminates the process.
  * **Editor and debugger** &mdash; the language server warns on `a & b | c`, which is `a & (b | c)` because the two operators share one precedence and group from the right, the opposite of C; the debug adapter shows integers in hexadecimal on request; a debugger line number that does not fit an int is an error instead of a clamped line; a deeply nested formatted interpolation says why it was refused.
  * **A cleaner build** &mdash; built as C++23 in every makefile and Visual Studio project; the VM trap table is the single source of truth for the trap enum, scanner, parser and loader; regression tests exit non-zero on failure; the Float operations of the interpreter's fast loop no longer rely on undefined behavior.
  * **Platforms stated plainly** &mdash; macOS builds run on every Apple silicon Mac (arm64, M1 and later, proven on an M4) and the Linux ARM64 build runs on Raspberry Pi 4 or later.
### v2026.11.4 
  * **A toolkit for AI agents** &mdash; `API.Agent` is a provider-neutral tool-use loop for Claude, OpenAI, Gemini and Ollama with cancellation, budgets, bounded tool calls and a trace; `mcp` is a Model Context Protocol server and client over stdio and streamable HTTP; `System.Actor` adds actors with supervision; and `llm_util`, `rag` and `System.Telemetry` add prompt templates and JSON Schema checks, a retrieval-augmented generation kit and inference timing, all in Objeck.
  * **Functions become MCP tools** &mdash; a `@tool`, `@resource` or `@prompt` line in a function's doc comment is the whole declaration: the compiler writes the name, the JSON Schema and the argument checks. `obr --mcp prog.obe` serves it on standard input and output and `obr --mcp-http=8080 prog.obe` over HTTP. `mcp_stubs` writes a typed client and `--check` fails the build when a server's tools change, and the `@readonly` and `@destructive` hints tell an agent which calls to ask about. See the [MCP walkthrough](docs/MCP_WALKTHROUGH.md).
  * **Scoped agent limits** &mdash; `AgentScope->Run(scope, Work() ~ Nil)` applies one step, token, tool-call and time budget, a cancel switch and a trace to every agent run in the block; a run that finds nothing left is not started.
  * **Agents and prompts as syntax** &mdash; `agent Name(parameters) { backend : ...; instructions : ...; tools : ...; budget { steps : 8; } }` declares an agent in one place, `prompt "Summarise {text} in {count : Int} bullets."` is a prompt whose holes the compiler checks, and `class Weather : json { ... }` turns a model's answer into a typed object.
  * **Smaller programs** &mdash; `json{"n": 3, "tags": [a, b]}` and `{"a": 1, "b": 2}` literals, `match` and `select` as values (an enum `match` must cover the enum), `if(value is Type name)`, `x := E ?? return V;`, `spawn { ... }` for a thread, `using(w := E) { ... }` and `assert E : "label";`, type arguments inferred where a generic class is constructed, and a method reference written `Class->Function`.
  * **Behavior changes to check** &mdash; a postfix update in a loop condition (`while(i-- > 0)`) now takes effect right after the test, as in C and Java; `Char[]` reads store whole characters; `SymbolicLink->Location` returns a `String`; a unary `-` before a parenthesis negates only the parenthesis (`-(2) + x` was `-(2 + x)`) and `-x->Abs()` on a name makes the call before the negation; bitwise `not` takes only its own operand; a Float operand of `and`, `or`, `xor`, `<<` or `>>` is a compile error; the right operand of a binary operator is evaluated first; the WebSocket clients refuse a reply that is not a valid RFC 6455 handshake; `.obe` and `.obl` files made by an earlier build of 2026.11.4 must be rebuilt. The [CHANGELOG](CHANGELOG.md) has the details and examples.
  * **A stricter loader** &mdash; the VM refuses a program file whose operand stack, traps, function values or classes are not what the compiler wrote (a file changed after it was compiled), and a library whose magic number is from an earlier build. The [security model](docs/SECURITY_MODEL.md) lists what this does and does not cover.
  * **Agents on a local model** &mdash; `OllamaModel` runs the same agent loop on a model served by Ollama (tried with `qwen3:8b`): no API key, and no data leaves the machine. Requires a local Ollama server. See [Local models with Ollama](docs/AI.md#local-models-with-ollama).
  * **OpenAI tool calls** &mdash; `Completion->CompleteWithTools` sends a `tools` array to Chat Completions and `Choice->GetToolCalls()` returns the calls the model asked for, so the OpenAI client takes part in the same tool loop as the other providers.
  * **Boosting and forecasting** &mdash; `System.ML.Boost` is gradient boosting (regressor and classifier, early stopping, feature importances) and `System.ML.TimeSeries` is forecasting (imputation, differencing, ACF, an ADF test, exponential smoothing), both in pure Objeck.
  * **ONNX on the GPU** &mdash; `DeviceTensor` and `BoundSession` keep tensors in the provider's memory (ResNet-34, batch 32, RTX 4090: 48.9 ms per `Session->Run`, 6.1 ms with the data resident), `ep=tensorrt` adds an engine cache and CUDA graphs, `Half`, `BFloat16` and `Quantization` convert exactly for FP16 and INT8 models, and an inference no longer holds up the garbage collector or a session shared by threads.
  * **Editor support** &mdash; the language server offers inline completion (off by default, local-first), `inlineValue`, `linkedEditingRange`, `onTypeFormatting`, `willRenameFiles` and variable semantic tokens, and `obd --dap` adds `stepInTargets`, `goto`, `cancel`, `disassemble` and the `invalidated` and `progress` events, halts a running program on `disconnect`, and verifies breakpoints against the program.
  * **Time limits for HTTP** &mdash; `HttpClient` and `HttpsClient` take `SetConnectTimeout`, `SetReadTimeout` and `SetDeadline` (connect, handshake, reads, redirects and retries), where before a server that dribbled one byte at a time could keep a request alive indefinitely.
  * **A thread's error need not end the process** &mdash; `--thread-faults=isolate` (or `OBJECK_THREAD_FAULTS=isolate`) ends only the thread that raised an uncaught error, prints its stack, releases its locks and lets the others run.
  * **Safer secrets** &mdash; the OpenAI, Gemini and Anthropic clients refuse the API key while `OBJECK_TLS_INSECURE_SKIP_VERIFY` is set, and `Cipher.Encrypt->AES256` writes AES-256-GCM with a PBKDF2 key and a random salt and nonce (the old format is still read, and is no longer produced).
  * **Input and files** &mdash; `Console->ReadLine` returns `Nil` at the end of input, and `File` records I/O errors (`IsOK()`, `GetLastError()`, `ClearError()`) instead of ignoring them.
  * **Faster generated code** &mdash; the Linux x64 JIT keeps `Float` loop locals in registers, the ARM64 JIT pins loop locals in callee-saved registers, more methods are JIT-compiled instead of interpreted, the optimizer folds integer identities and uses a control-flow graph for loop-invariant code motion and dead stores, and `obc` resolves names about 27% faster.
  * **Compiler and runtime fixes** &mdash; `String->New(Byte[])` no longer reads past the array, a method chain on a parenthesised calculation keeps every call, a local declared without a value in a loop starts empty each iteration, dead-store elimination keeps a store a handler reads, loop-invariant code motion no longer hoists an observable store, function references to method ids of 32768 or more work, threads making the first call of one long-running method no longer run it 20x slower, and an ARM64 hang on the minimum `Int` is gone.
  * **Library fixes** &mdash; `KNearestNeighbors->Query`, bounded `LevenshteinDistance` and the threaded `VectorIndex` search are corrected at their edges, `SentimentAnalyzer`, `View->ToJson`, `Table->Save` and the Gemini and JSON-schema parsers no longer carry a previous value into the next, and a `Nil` collection lookup reports not-found.
  * **Build and release** &mdash; `core/lib/*.obl` are rebuilt from source and compared in CI, `docs/api.zip` and the Windows `objeck.rc` files are generated instead of committed, and `tools/hpc/alderaan` runs Objeck on a Slurm cluster without root.
  * **Fourteen AI examples** &mdash; `mcp_32.obs` to `agent_scope_45.obs` ship with every release and run offline with no key or model: an MCP server and client, an agent loop, agent run control, a supervised actor, retrieval with citations, structured output with retry, telemetry, a forecast, and the `@tool`, `@resource`, typed-client, approval and `obr --mcp` examples.
  * **A new objeck.org** &mdash; a dark-first design with new navigation, Learn, Start, Libraries and Community pages, and code samples that a CI check compiles and runs.
  * **Steadier tests and CI** &mdash; the nightly differential run no longer sees timings on stdout, the CodeQL steps move to 4.39.4 together, and the Windows build legs have a 90-minute cap.

A function is an MCP tool, and `obr --mcp` serves it (`programs/examples/guides/mcp_tool.obs`; [what is new in v2026.11.4](docs/guides/whats_new_11_4.md)):

```ruby
#~
Count the words in a text.
@tool
@readonly
~#
function : CountWords(text : String) ~ Int { ... }
```

```text
$ obr --mcp mcp_tool.obe        # one JSON-RPC message per line on standard input
{"id":2,"jsonrpc":"2.0","result":{"content":[{"text":"3","type":"text"}],"isError":false}}
```

`AgentScope` limits every agent run in a block (`agent_scope_45.obs`): `scope := AgentScope->New()->SetMaxSteps(2); AgentScope->Run(scope, Questions() ~ Nil);` ran question 1 to `completed` and left questions 2 and 3 with `budget_steps` and no model call.

The same agent loop on a model on your own machine (requires a local Ollama server; `agent_local.obs`):

```ruby
agent := Agent->New(OllamaModel->New("qwen3:8b"), registry);
agent->SetBudget(AgentBudget->New()->SetMaxSteps(6)->SetMaxWallMs(120000));
result := agent->Run("What is 17 plus 25? Use the add tool.");
# answer: The sum of 17 and 25 is **42**.
```

## Architecture

[![Objeck toolchain architecture](docs/images/objeck-architecture.svg)](docs/architecture.md)

One compiler front end serves `obc` and the language server; the VM interprets, then JIT-compiles hot methods for AMD64 and ARM64; libraries reach SDL2, ONNX Runtime, OpenCV, mbedTLS and more through native modules. [How the compiler, VM and libraries fit together](docs/architecture.md). Finding your way through the code: [class maps of the libraries](docs/CLASS_MAP.md) and [what is Objeck and what is C++](docs/NATIVE_BOUNDARY.md).

## Repository layout

Each folder has a `README.md` that says what is in it and how to use it.

| Folder | What is in it |
|---|---|
| [`core/`](core/) | The compiler (`obc`), virtual machine and JIT (`obr`), debugger (`obd`), REPL (`obi`) and how to build them |
| [`core/compiler/lib_src/`](core/compiler/lib_src/README.md) | The Objeck source of every standard library |
| [`core/lib/`](core/lib/README.md) | The compiled libraries (`.obl`) and the native modules behind some of them |
| [`programs/`](programs/README.md) | [Examples](programs/examples/README.md), the [numbered examples](programs/deploy/README.md) that ship with a release, the [regression suite](programs/regression/README.md) and [benchmarks](programs/tests/README.md) |
| [`docs/`](docs/README.md) | [Guides](docs/guides/README.md), [library pages](docs/libraries/README.md), language reference and design records |
| [`tools/`](tools/README.md) | Language server, CI checks, packaging, fuzzers and other tooling |
| [`docker/`](docker/README.md) | Running and building Objeck in containers |
| [`perf-results/`](perf-results/README.md) | Benchmark scripts and recorded results |

## Development

**Changing Objeck itself?** Start with [Developing Objeck](docs/DEVELOPING.md): get the source, build, run the tests and send a change.

**Modern tooling and practices:**
- 🤖 **Claude Code** for pair programming, debugging, and refactoring
- 🔄 **CI/CD**: Fully automated build, test, sign, and release pipeline (GitHub Actions)
  - ✅ Every push triggers multi-platform builds (Windows, Linux, macOS)
  - ✅ macOS installers signed and notarized in CI (Windows signing is a local step — hardware token)
  - ✅ One-tag releases: `git tag v2026.2.1` → automated distribution in 60 minutes
  - ✅ Parallel builds across 5 platforms (Windows x64/ARM64, Linux x64/ARM64, macOS ARM64)
  - 📖 [Release Process Documentation](docs/release_process.md) • [CI/CD Architecture](docs/CI_CD.md) • [System Architecture](docs/architecture.md)
- 🔍 **Quality**: CodeQL security scanning + gitleaks secret scanning
- 🧪 **Testing**: a regression suite of more than 1,200 tests (the count is in [programs/regression/TESTS.md](programs/regression/TESTS.md); many of them check that a bad program is refused), run on all five platforms twice (as is and with every method JIT-compiled on its first call)
  - **Regression suite**: `programs/regression/`, the gate for every pull request ([TESTS.md](programs/regression/TESTS.md) lists each test)
  - **How a release is tested and reviewed**: [How Objeck is tested](docs/TESTING.md) covers the five platforms, independent model and fuzzer review and a public review ledger; the plan itself is the [Release test plan](docs/testing/TEST_PLAN.md)
  - **Fuzzers, verifiers and nightly stress runs**: see [Testing and assurance](docs/TESTING_AND_ASSURANCE.md)
  - **Examples**: the programs in `programs/deploy`, compiled by CI and, where they need no key, display or network, run and compared with their stated output

**Editor Support:**
- LSP plugins for [VSCode, Sublime, Kate, Neovim, Emacs, Helix, and more](tools/lsp/)
- REPL for interactive development
- API docs at [objeck.org](https://www.objeck.org)

**📚 [Testing Documentation](programs/TESTING.md)** • **🔬 [How Objeck is tested](docs/TESTING.md)** • **📋 [Release test plan](docs/testing/TEST_PLAN.md)** • **🧪 [Regression Tests](programs/regression/)** • **📊 [Performance & Benchmarks](docs/performance.md)**

## Resources

- 📖 [Documentation](https://www.objeck.org) and [API reference](https://www.objeck.org/api/latest/)
- 🧭 [Guides](docs/guides/README.md), [library pages](docs/libraries/README.md) and [all documentation in this repository](docs/README.md)
- 🤝 [Contributing](CONTRIBUTING.md), [security policy](SECURITY.md) and [code of conduct](CODE_OF_CONDUCT.md)
- 🏗️ [Architecture](docs/architecture.md) — a one-page toolchain diagram, plus Mermaid diagrams of the compiler, VM, JIT, libraries and CI/CD
- 🎯 [Examples](programs/README.md)
- 💬 [Discussions](https://github.com/objeck/objeck-lang/discussions)
- 🐛 [Issues](https://github.com/objeck/objeck-lang/issues)
