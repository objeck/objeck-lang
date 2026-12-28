<p align="center">
<strong>Objeck LSP</strong><br>
Language Server Protocol support for <a href="https://github.com/objeck/objeck-lang">Objeck</a><br>
Code intelligence for 7 editors across Windows, Linux, and macOS
</p>

<hr/>

<p align="center">
  <a href="https://github.com/objeck/objeck-lang/actions/workflows/release-build.yml"><img src="https://github.com/objeck/objeck-lang/actions/workflows/release-build.yml/badge.svg" alt="Release Build"></a>
  <a href="https://github.com/objeck/objeck-lang/releases"><img src="https://img.shields.io/github/v/release/objeck/objeck-lang?sort=date" alt="Latest Release"></a>
</p>

The Objeck LSP server brings code intelligence to the [Objeck](https://github.com/objeck/objeck-lang) programming language &mdash; diagnostics, completion, hover docs, go-to-definition, rename, formatting, and more. It runs on **Windows**, **Linux**, and **macOS** (AMD64 and ARM64).

## Quick Start

**1. Install Objeck** from [github.com/objeck/objeck-lang](https://github.com/objeck/objeck-lang/releases/latest)

On **Linux**, the Objeck runtime dynamically links mbedTLS for crypto/TLS; HTTP/2 and HTTP/3 are linked into it. Install mbedTLS first — the install script checks for it and stops with the same hint if it's missing. macOS and Windows releases need nothing extra:
```sh
# Debian / Ubuntu
sudo apt-get install libmbedtls-dev
```

**2. Run the install script** from the extracted release directory:
```sh
# Windows - user install (no admin required)
scripts\install.cmd C:\Users\you\objeck vscode

# Windows - system-wide install
scripts\install.cmd "C:\Program Files\Objeck" vscode

# Linux / macOS - user install
./scripts/install.sh ~/objeck vscode

# Linux / macOS - system-wide install
./scripts/install.sh /usr/local/objeck vscode
```
This creates a self-contained deployment at `~/.objeck-lsp/` and configures your editor. Replace `vscode` with `sublime`, `neovim`, `emacs`, or `all`. The first argument is wherever you installed Objeck.

**3. Or configure manually** &mdash; pick your editor below, then follow the [editor setup guide](../../docs/guides/language_server.md) (the release also ships it as an [HTML install guide](docs/install_guide.html), which GitHub shows as source). Set environment variables (required for STDIO transport):
```sh
export OBJECK_LIB_PATH=<objeck_install_dir>/lib
export OBJECK_STDIO=binary
```

**4. Create a workspace** &mdash; add a `build.json` to your project root for multi-file projects:
```json
{
  "files": ["main.obs", "helper.obs"],
  "libs": ["gen_collect.obl", "net.obl", "json.obl"],
  "flags": ""
}
```

Open the folder in your editor and the LSP server handles the rest.

**5. To debug** &mdash; compile with debug symbols first, or no breakpoint will bind:
```sh
obc -src myprog.obs --debug -dest myprog.obe
```
Then add a launch configuration. In **VS Code** the extension contributes an `objeck` debug type,
so `Run > Add Configuration...` writes a `launch.json` entry for you. In **Sublime** put a
`debugger_configurations` block in a `.sublime-project`, or a `global_debugger_configurations`
block in `Packages/User/Debugger.sublime-settings` to debug without a project at all &mdash; see
[`clients/sublime/README.md`](clients/sublime/README.md) for both routes and their example files.
The `.obe` is what runs, so recompile after every edit.

## Supported Editors

| Editor | Transport | Setup |
|--------|-----------|-------|
| **VS Code** | STDIO (one server per window) | Install the [`.vsix` extension](https://github.com/objeck/objeck-lang/releases/latest), set install path in settings ([readme](clients/vscode/README.md)) |
| **Sublime Text** | STDIO | Add config from [`clients/sublime/`](clients/sublime/) to LSP settings |
| **Kate** | STDIO | Add server entry in LSP Client settings ([instructions](README.txt)) |
| **ecode** | STDIO | Add server to [`lspclient.json`](README.txt) |
| **Neovim** (0.11+) | STDIO | Copy [`objeck.lua`](clients/neovim/) + [`objeck.vim`](clients/neovim/) to nvim config |
| **Emacs** (29+) | STDIO | Copy [`objeck-mode.el`](clients/emacs/) to your load-path (includes syntax highlighting) |
| **Vim / GVim** (9.0+) | STDIO | See [`clients/vim/`](clients/vim/README.md) |
| **Helix** | STDIO | Merge [`clients/helix/languages.toml`](clients/helix/) into your config |

Install scripts (`scripts/install.cmd` and `scripts/install.sh`) automate setup for VS Code, Sublime, Neovim, and Emacs. Use `scripts/update_lsp` to refresh the runtime after rebuilding Objeck. The server itself is described in [server/README.md](server/README.md).

## Features

- **Diagnostics** &mdash; Real-time error and warning reporting
- **Code Completion** &mdash; Variables, methods, and functions with trigger characters (`@`, `.`, `>`)
- **Signature Help** &mdash; Method/function parameter hints
- **Hover** &mdash; Bundle documentation on hover
- **Go to Definition / Declaration** &mdash; Navigate to variables, classes, and methods
- **Find References** &mdash; Locate all usages of a symbol
- **Rename** &mdash; Project-wide variable and method renaming
- **Document & Workspace Symbols** &mdash; Outline and cross-file search
- **Code Actions** &mdash; Quick fixes (add `use` statements, qualify references)
- **Formatting** &mdash; Document and range formatting
- **Multi-root Workspaces** &mdash; JSON-configured project support via `build.json`

## Debugging Features

The debug adapter (`obd --dap`) is shared by every editor that speaks DAP.

- **Structured variable inspection** &mdash; objects expand into their instance fields, arrays into indexed elements, and `Vector`, `Map` and `Hash` into their contents. A `Map` shows `key → value` in key order rather than an address, and each child expands recursively
- **Readable values** &mdash; strings show their text, boxed scalars (`IntRef`, `FloatRef`, …) show their value, and collections show `Vector(size=3)`. These are deliberately terminal: drilling into them would only expose backing storage
- **Watch and hover** &mdash; expressions resolving to an object or collection expand exactly like the Variables pane
- **Variable paging** &mdash; large arrays and collections report `indexedVariables` and honour `start`/`count`, so a client can page instead of pulling everything
- **Breakpoint validation** &mdash; `breakpointLocations` reports only lines that carry an instruction, so editors stop offering breakpoints that cannot bind
- **Data breakpoints** &mdash; break when a value *changes* rather than when a line is reached, which is how you find the one write among many that corrupts a field. Right-click a variable and choose "Break on Value Change"; the stop names the watch and reports the old &rarr; new transition. Write/change only: the watch compares values after each instruction, so a read that leaves the value alone cannot be seen
- **Debug console completion** &mdash; `completions` suggests the variables visible in the selected frame
- **Also supported** &mdash; conditional breakpoints, function breakpoints, logpoints, exception breakpoints with `exceptionInfo`, `setVariable`/`setExpression`, `restart`, `terminate`, `modules` and `loadedSources`

- **Generated code stays out of sight** &mdash; stepping, stack frames, variables and completions leave out what the compiler writes for a `model` or an `agent`
- **Checked requests** &mdash; a request out of order, or with a wrong argument, gets an error and the session goes on; a program that ends itself (an uncaught error, `Runtime->Exit`) ends with `terminated`

Not supported: stepping backwards, and `goto`/`restartFrame` &mdash; the last two would need the VM's interpreter loop to expose its program counter, which it currently passes to the debugger by value.

## Architecture

```mermaid
graph LR
    subgraph Editors
        VSCode[VS Code]
        Sublime[Sublime Text]
        Kate[Kate]
        ecode[ecode]
        Neovim[Neovim]
        Emacs[Emacs]
        Helix[Helix]
    end

    subgraph Transport
        STDIO[STDIO]
        Pipe[Named Pipe]
        Socket[TCP Socket]
    end

    subgraph Runtime["Objeck Runtime"]
        Workspace[In-Memory Workspace]
        Compiler[Analysis Compiler]
        Detection[Issue Detection]
        Navigation[Code Navigation & Refactoring]
        Docs[API Documentation]

        Workspace --> Compiler
        Compiler --> Detection
        Compiler --> Navigation
        Compiler --> Docs
    end

    VSCode --> STDIO
    Sublime --> STDIO
    Kate --> STDIO
    ecode --> STDIO
    Neovim --> STDIO
    Emacs --> STDIO
    Helix --> STDIO

    STDIO --> Workspace
    Pipe --> Workspace
    Socket --> Workspace
```

<details>
<summary><strong>LSP Protocol Coverage</strong></summary>

### Notifications

| Event | Method |
|-------|--------|
| Initialized | `initialized` |
| Cancel Request | `$/cancelRequest` |
| File Open | `textDocument/didOpen` |
| File Changed | `textDocument/didChange` |
| File Save | `textDocument/didSave` |
| File Close | `textDocument/didClose` |
| Exit | `exit` |

### Requests

| Feature | Method |
|---------|--------|
| Initialize | `initialize` |
| Shutdown | `shutdown` |
| Completion | `textDocument/completion`, `completionItem/resolve` |
| Hover | `textDocument/hover` (MarkupContent) |
| Signature Help | `textDocument/signatureHelp` |
| Definition | `textDocument/definition` |
| Declaration | `textDocument/declaration` |
| Type Definition | `textDocument/typeDefinition` |
| Implementation | `textDocument/implementation` |
| References | `textDocument/references` |
| Document Highlight | `textDocument/documentHighlight` |
| Document Symbol | `textDocument/documentSymbol` (a tree for clients that take one) |
| Rename | `textDocument/prepareRename`, `textDocument/rename` |
| Code Action | `textDocument/codeAction` (quick fixes, `source.organizeImports`) |
| Diagnostics (pull) | `textDocument/diagnostic`, for clients that pull |
| Code Lens | `textDocument/codeLens` (Run on `Main`) |
| Document Link | `textDocument/documentLink` (`use` bundles to the API reference) |
| Format Document | `textDocument/formatting` |
| Format Selection | `textDocument/rangeFormatting` |
| Folding Range | `textDocument/foldingRange` |
| Selection Range | `textDocument/selectionRange` |
| Inlay Hint | `textDocument/inlayHint` |
| Inline Completion | `textDocument/inlineCompletion` (ghost text from a model; off by default, see below) |
| Inline Value | `textDocument/inlineValue` (locals and parameters as variable lookups, instance variables as expressions, while debugging) |
| Linked Editing Range | `textDocument/linkedEditingRange` (every occurrence of a local or parameter in its method) |
| On-Type Formatting | `textDocument/onTypeFormatting` (`}`, `;` and new line re-indent the line to the formatter's depth) |
| Semantic Tokens | `textDocument/semanticTokens/full`, `/full/delta`, `/range` |
| Call Hierarchy | `textDocument/prepareCallHierarchy`, `callHierarchy/incomingCalls`, `callHierarchy/outgoingCalls` |
| Type Hierarchy | `textDocument/prepareTypeHierarchy`, `typeHierarchy/supertypes`, `typeHierarchy/subtypes` |

### Server to client

| Feature | Method |
|---------|--------|
| Diagnostics | `textDocument/publishDiagnostics` (push clients), `workspace/diagnostic/refresh` (pull clients) |
| Log | `window/logMessage` |
| Progress | `window/workDoneProgress/create`, `$/progress` |
| Watch build.json | `client/registerCapability` |

### Workspace

| Feature | Method |
|---------|--------|
| Watch File Changes | `workspace/didChangeWatchedFiles` |
| Workspace Folder Changes | `workspace/didChangeWorkspaceFolders` |
| Find Symbol | `workspace/symbol` |
| Configuration | `workspace/didChangeConfiguration` (the `objeck.inlineCompletion` section) |
| Rename Files | `workspace/willRenameFiles` (`build.json` follows a source file, or a directory of them, that is renamed or moved) |

</details>

## Inline completion (ghost text), off by default

`textDocument/inlineCompletion` (LSP 3.18) suggests the next statement as ghost text from a
language model. **It is off by default, and with the provider `none` nothing leaves your machine.**
Code is sent to a model only after you choose a provider:

| Provider | Where the code goes | Key |
|----------|---------------------|-----|
| `none` (default) | nowhere | none |
| `ollama` | a local Ollama server, `http://localhost:11434` unless `ollamaHost` says otherwise (a host that is not this machine receives the code) | none |
| `anthropic` | Anthropic's API | `ANTHROPIC_API_KEY` or `anthropic_api_key.dat`, as `API.AI`'s `AnthropicModel` reads them |
| `openai` | OpenAI's API | `OPENAI_API_KEY` or `openai_api_key.dat`, as `API.AI`'s `OpenAIModel` reads them |
| `gemini` | Google's API, through `API.AI`'s `GeminiModel` | `GOOGLE_API_KEY`, `GEMINI_API_KEY` or `gemini_api_key.dat` |

The server asks a provider with the text before the cursor (at most 4,000 characters) and a short
suffix (500), takes the first statement or block of the answer, and replies with one item at the
cursor. It uses the Objeck AI libraries' own HTTP clients, so a cloud provider is subject to their
rules: the key is refused while `OBJECK_TLS_INSECURE_SKIP_VERIFY` is set. A provider that does not
answer within `timeoutMs` (3 seconds) is ignored for that request, `$/cancelRequest` ends the wait,
and any failure is an empty list, never an error.

Settings, under `objeck.inlineCompletion` in VS Code (any client can send them as
`initializationOptions.inlineCompletion` or in `workspace/didChangeConfiguration`):

| Setting | Default | |
|---------|---------|-|
| `provider` | `none` | `none`, `ollama`, `anthropic`, `openai` or `gemini` |
| `model` | the provider's | ollama `qwen2.5-coder:1.5b`, anthropic `claude-haiku-4-5`, openai `gpt-6-luna`, gemini `gemini-3.5-flash-lite` |
| `ollamaHost` | `http://localhost:11434` | the Ollama server |
| `timeoutMs` | `3000` | 200 to 30000 |

## Development

**Building the VS Code extension:**
```sh
npm install -g yo generator-code typescript @vscode/vsce
cd clients/vscode && npm run compile
```

**Building the LSP server** (requires [Objeck](https://github.com/objeck/objeck-lang)):
```sh
cd server
obc -src frameworks.obs,proxy.obs,server.obs,inline_completion.obs,format_code/scanner.obs,format_code/formatter.obs \
    -lib diags,net,json,regex,cipher,net_server,misc,ai_api,llm_util -dest objeck_lsp.obe
```

**Testing the server:** `python tests/run_lsp_tests.py <objeck>/bin [server_dir]`.
The server keeps each parsed and analyzed program until a document changes;
set `OBJECK_LSP_NO_CACHE=1` to parse afresh for every request instead, and
compare the two when a result looks wrong.

## Resources

- [Install Guide](docs/install_guide.html) &mdash; detailed setup for all editors
- [README.txt](README.txt) &mdash; quick-reference setup instructions
- [Objeck Language](https://github.com/objeck/objeck-lang) &mdash; compiler, runtime, and documentation
- [Issues](https://github.com/objeck/objeck-lang/issues) &mdash; bug reports and feature requests
