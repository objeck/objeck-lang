# Objeck Language Architecture

> **Comprehensive technical architecture with interactive diagrams**

This document provides detailed architectural views of the Objeck programming language implementation, including the compiler, virtual machine, JIT compilation, and development tools.

![Objeck toolchain architecture](images/objeck-architecture.svg)

*The whole toolchain on one page ([SVG](images/objeck-architecture.svg)); the sections below go into each part. For a short written map with the invariants and the page that goes deeper on each part, see [ARCHITECTURE_MAP.md](ARCHITECTURE_MAP.md). To find your way through the library classes, see [Class maps](CLASS_MAP.md); for what runs in Objeck and what in C++, see [Objeck and native code](NATIVE_BOUNDARY.md).*

---

## Table of Contents

1. [Complete System Overview](#1-complete-system-overview)
2. [Compiler Pipeline](#2-compiler-pipeline)
3. [Virtual Machine Runtime](#3-virtual-machine-runtime)
4. [JIT Compilation Architecture](#4-jit-compilation-architecture)
5. [Library Ecosystem](#5-library-ecosystem)
6. [Development Tools](#6-development-tools)
7. [CI/CD Pipeline](#7-cicd-pipeline)
8. [Memory Management](#8-memory-management)
9. [Platform Abstraction](#9-platform-abstraction)
10. [Runtime Errors](#10-runtime-errors)

---

## 1. Complete System Overview

The whole toolchain, from the editor to the five platforms a release ships to. Source is
compiled by `obc` into an executable (`.obe`) or a library (`.obl`); `obr` runs it, interpreting
until a method is hot and then compiling it to native code. The language server analyzes the
same source with the compiler's own front end, linked into a native library.

```mermaid
flowchart LR
    subgraph AUTHOR["Authoring"]
        direction TB
        EDITORS["Editors<br/>VS Code · Neovim · Vim · Emacs<br/>Helix · Sublime · Kate"]
        LSP["Language server<br/>tools/lsp (Objeck)<br/>LSP 3.17: diagnostics, hover,<br/>completion, rename, symbols,<br/>semantic tokens, code lens"]
        DIAGS["libobjk_diags<br/>compiler front end<br/>as a native library"]
        EDITORS <-->|"JSON-RPC over stdio"| LSP
        LSP --> DIAGS
    end

    subgraph COMPILE["Compiler · obc"]
        direction TB
        SRC[".obs source"]
        FRONT["Scanner → Parser<br/>→ Context analyzer<br/>types, generics, named and<br/>ref arguments, try/on/finally"]
        BACK["Intermediate emitter<br/>→ Optimizer s0–s3<br/>(inlining, tail calls,<br/>constant folding)"]
        LINK["Linker<br/>reads .obl libraries"]
        OUT[".obe program<br/>.obl library"]
        SRC --> FRONT --> BACK --> OUT
        LINK --> FRONT
    end

    subgraph RUN["Virtual machine · obr"]
        direction TB
        LOAD["Loader"]
        INTERP["Stack interpreter<br/>?-> and try regions,<br/>error recovery"]
        JIT["JIT compilers<br/>AMD64 · ARM64<br/>hot methods → native"]
        GC["Memory manager<br/>generational GC,<br/>multithreaded"]
        TRAPS["Trap processor<br/>I/O · sockets · threads<br/>time · native calls"]
        LOAD --> INTERP
        INTERP <-->|"bridge, statuses"| JIT
        INTERP <--> GC
        JIT <--> GC
        INTERP --> TRAPS
    end

    subgraph LIBS["Libraries · .obl"]
        direction TB
        CORE["lang · collections · concurrency<br/>regex · math · misc"]
        DOMAIN["Data · Networking · Web<br/>AI and ML · Media"]
        NATIVE["Native modules<br/>.dll · .so · .dylib<br/>(see the library stack below)"]
        DOMAIN --> NATIVE
    end

    subgraph AGENTS["Agents and MCP"]
        direction TB
        MCPRUN["obr --mcp / --mcp-http<br/>serves @tool, @resource,<br/>@prompt functions"]
        MCPSRV["API.MCP server<br/>McpService"]
        MCPCLI["API.MCP client<br/>McpClient · McpToolBridge<br/>mcp_stubs --manifest / --check"]
        AGENT["API.Agent<br/>ToolRegistry · budgets, cancel,<br/>approval hints, trace · AgentScope"]
        MODELS["Model backends<br/>Claude · OpenAI · Gemini<br/>Ollama (local)"]
        MCPRUN --> MCPSRV
        MCPCLI -->|"tools"| AGENT
        AGENT <-->|"chat"| MODELS
    end

    subgraph TOOLS["Command-line tools"]
        direction TB
        OBI["obi · REPL and editor"]
        OBD["obd · debugger<br/>CLI and Debug Adapter Protocol"]
        OBU["obu · updater<br/>signed release manifests"]
        OBB["obb · app builder<br/>native launchers"]
    end

    subgraph PLAT["Platforms"]
        direction TB
        WIN["Windows x64 · ARM64"]
        LNX["Linux x64 · ARM64"]
        MAC["macOS ARM64"]
    end

    subgraph SHIP["Build, test and release"]
        direction TB
        CI["GitHub Actions<br/>CI on 5 platform legs<br/>regression suite, two JIT thresholds<br/>LSP, DAP, debugger tests"]
        REL["Release build and publish<br/>MSI · ZIP · TGZ · signed .pkg<br/>.vsix · SHA256SUMS (minisign)"]
        SITE["objeck.org API docs<br/>playground (sandboxed)"]
        CI --> REL --> SITE
    end

    DIAGS -.->|"same front end"| FRONT
    EDITORS -->|"debug sessions"| OBD
    OUT --> LOAD
    CORE --> LINK
    DOMAIN --> LINK
    AGENTS --> LINK
    MCPRUN --> INTERP
    FRONT -.->|"@tool doc comments"| MCPSRV
    NATIVE -->|"loaded at run time"| TRAPS
    OBI --> FRONT
    OBI --> INTERP
    OBD <--> INTERP
    OBU --> REL
    TRAPS --> PLAT
    JIT --> PLAT
    COMPILE -.-> CI
    RUN -.-> CI
```

### The library stack

Most libraries are Objeck alone. Some pair an Objeck interface with a C++ module that the VM
loads when the program first calls it, and that module wraps the third-party code a release
bundles or the platform supplies. Networking is different: sockets, TLS, HTTP/2, HTTP/3 and
compression are built into `obr` and reached through traps, with no module to load.

```mermaid
flowchart LR
    L_AI["onnx<br/>local_models"] --> M_ONNX["libobjk_onnx"] --> T_ORT["ONNX Runtime<br/>and OpenCV"]
    L_CV["opencv"] --> M_CV["libobjk_opencv"] --> T_CV["OpenCV"]
    L_ML["ml_* and nlp"] --> M_ML["libobjk_ml"] --> T_ML["Eigen, SIMD"]
    L_CRY["cipher"] --> M_CRY["libobjk_crypto"] --> T_TLS["mbedTLS"]
    L_DB["odbc"] --> M_ODBC["libobjk_odbc"] --> T_ODBC["ODBC driver<br/>manager"]
    L_SDL["sdl2 and sdl_gl"] --> M_SDL["libobjk_sdl"] --> T_SDL["SDL2, OpenGL"]
    L_MP3["lame"] --> M_LAME["libobjk_lame"] --> T_LAME["LAME"]
    L_DIAG["diags"] --> M_DIAG["libobjk_diags"] --> T_CC["compiler<br/>front end"]
    L_NET["lang, net*,<br/>web_server"] -->|"TRAP"| VM["inside obr"] --> T_VM["mbedTLS, nghttp2,<br/>HTTP/3 engine, zlib"]
    click L_AI href "https://github.com/objeck/objeck-lang/blob/master/docs/NATIVE_BOUNDARY.md#onnx-runtime" "ONNX"
    click L_CV href "https://github.com/objeck/objeck-lang/blob/master/docs/NATIVE_BOUNDARY.md#opencv" "OpenCV"
    click L_ML href "https://github.com/objeck/objeck-lang/blob/master/docs/NATIVE_BOUNDARY.md#matrices-and-machine-learning" "Machine learning"
    click L_CRY href "https://github.com/objeck/objeck-lang/blob/master/docs/NATIVE_BOUNDARY.md#cryptography" "Cryptography"
    click L_DB href "https://github.com/objeck/objeck-lang/blob/master/docs/NATIVE_BOUNDARY.md#databases-odbc" "ODBC"
    click L_SDL href "https://github.com/objeck/objeck-lang/blob/master/docs/NATIVE_BOUNDARY.md#graphics-input-and-sound-sdl2-and-opengl" "SDL2"
    click L_MP3 href "https://github.com/objeck/objeck-lang/blob/master/docs/NATIVE_BOUNDARY.md#mp3-encoding" "MP3"
    click L_DIAG href "https://github.com/objeck/objeck-lang/blob/master/docs/NATIVE_BOUNDARY.md#compiler-diagnostics" "Diagnostics"
    click L_NET href "https://github.com/objeck/objeck-lang/blob/master/docs/NATIVE_BOUNDARY.md#networking-tls-and-compression-built-into-the-vm" "Networking"
```

Each path, the files on it and who owns the data: [Objeck and native code](NATIVE_BOUNDARY.md).

**Key components:**
- **Compiler (`obc`):** scanner, parser and context analyzer, an intermediate emitter, an optimizer with four levels (s0–s3, s3 by default), and a linker that reads `.obl` libraries. Libraries record their methods' parameter names and type parameters, so named arguments and generic inference work across binaries.
- **VM (`obr`):** a stack interpreter that JIT-compiles hot methods for AMD64 and ARM64. Errors under `?->` or `try` recover in either mode; a compiled method reports a status the interpreter that owns the handler acts on.
- **Memory:** generational, multithreaded garbage collection; C++ code that stores into an old object takes a write barrier.
- **Language server:** written in Objeck (`tools/lsp`), analyzing with the compiler's own front end through `libobjk_diags`, so editor diagnostics match `obc`.
- **Tools:** `obi` (REPL and full-screen editor), `obd` (debugger, also a Debug Adapter Protocol server), `obu` (updater that verifies signed manifests), `obb` (builds a native launcher for a program).
- **Agents and MCP:** `API.Agent` runs a provider-neutral tool-use loop (`ToolRegistry` with allow and deny lists; run control with budgets, cancellation, approval hints and a trace; `AgentScope` limits every run in a block) over a `AiModel` for Claude, OpenAI, Gemini or a local Ollama model. `API.MCP` is a Model Context Protocol server (`McpService`, stdio or streamable HTTP) and client (`McpClient`, `McpToolBridge`); `mcp_stubs --manifest` and `--check` generate typed client stubs and fail the build when they drift. The scanner keeps `@tool`, `@resource` and `@prompt` doc-comment tags, the context analyzer derives the JSON Schema and writes the registration, and `obr --mcp prog.obe` (or `--mcp-http=<port>`) serves the functions with no server code.
- **VM safety:** a load-time stack verifier refuses a malformed `.obe`; `--thread-faults=isolate` ends only the thread that raised an uncaught error; native libraries are unloaded at exit.
- **Libraries:** compiled libraries (`.obl`, listed on the [libraries page](libraries/README.md)); native modules wrap ONNX Runtime, OpenCV, Eigen, mbedTLS, ODBC, SDL2 and LAME, and `obr` itself links mbedTLS, nghttp2, the HTTP/3 engine and zlib.
- **CI and release:** five platform legs on every pull request, the regression suite at the default JIT threshold and with every method compiled, LSP, DAP and debugger tests, and a release gate that verifies all five platforms at one commit before tagging.

---

## 2. Compiler Pipeline

Detailed compilation flow from source to bytecode with optimization stages.

```mermaid
flowchart LR
    subgraph "Frontend"
        A[Source .obs] --> B[Scanner]
        B --> C[Parser]
        C --> D[AST]
        D --> E[Contextual Analyzer]
    end

    subgraph "Optimization Pipeline"
        E --> F[Intermediate Code]
        F --> G{Optimization Level?}

        G -->|s0 None| H[Skip Optimization]
        G -->|s1 Basic| I[Constant Folding<br/>Dead Code Removal]
        G -->|s2 Moderate| J[+ CSE, Loop-Invariant Motion<br/>+ Strength Reduction]
        G -->|s3 Aggressive| K[+ Method Inlining<br/>+ Instruction Replacement<br/>+ Peephole Optimization]

        H --> L[Bytecode]
        I --> L
        J --> L
        K --> L
    end

    subgraph "Backend"
        L --> M[Linker]
        N[Libraries .obl] --> M
        M --> O[Executable .obe]
    end

    style G fill:#fff4e1
    style K fill:#e1ffe1
```

**Probabilistic programs.** `model`, `sample`, `observe` and `infer` are contextual words: the parser
turns a `model` declaration into a class, which the rest of the compiler treats as any other, and a
program that does not use the words compiles as before ([Probabilistic programs](libraries/probabilistic.md)).

### Optimization Levels

The authoritative per-level pass list is [optimization_pipeline.md](optimization_pipeline.md); this table is the summary. A `-tar lib` build stops after dead-block elimination (`is_lib` in `ItermediateOptimizer::OptimizeMethod`, `core/compiler/optimization.cpp`), and `--debug` forces s0; library code that a program links is optimized when the program is compiled, at the program's level.

| Level | Name | Optimizations | Use Case |
|-------|------|---------------|----------|
| **s0** | None | Jump cleanup and removal of useless instructions only | Fast compilation, debugging |
| **s1** | Basic | + Dead-block elimination, tail calls, getter/setter inlining, constant propagation, dead-store removal, constant folding | Development builds |
| **s2** | Moderate | + Common-subexpression elimination, loop-invariant code motion, strength reduction | Testing |
| **s3** | Aggressive | + Method inlining (not in libraries), instruction replacement, peephole optimization | **Production (default)** |

### Optimization Passes (s3)

In the order `ItermediateOptimizer` runs them on each method, once each; the method inliner
runs last, after every method of the class has been through the rest.

```mermaid
graph TD
    A[Intermediate Code] --> B[Jump Cleanup]
    B --> C[Dead Block Elimination]
    C --> D[Tail Calls, Getter/Setter Inlining]
    D --> E[Constant Propagation]
    E --> F[Dead Store Removal]
    F --> G[CSE, Loop-Invariant Motion]
    G --> H[Constant Folding]
    H --> I[Strength Reduction]
    I --> J[Instruction Replacement, Peephole]
    J --> K[Dead Code Elimination]
    K --> L[Method Inlining]
    L --> M[Optimized Bytecode]

    style A fill:#e1f5ff
    style M fill:#e1ffe1
```

**Performance impact:** the figures that used to stand here (about 30-40% faster, 10-15% smaller bytecode, 1.5x compile time for s0 to s3) have no benchmark in the repository that reproduces them and are withdrawn. To measure the effect on your own program, compile it at each level (`obc -opt s0 ...`, `-opt s3 ...`) and time `obr` on each `.obe`; `docs/performance.md` states the methodology the project's own benchmarks use.

**Source Files:**
- `core/compiler/optimization.h/cpp` - Optimization engine
- `core/compiler/intermediate.h/cpp` - IR generation
- `core/compiler/emit.h/cpp` - Bytecode emission

---

## 3. Virtual Machine Runtime

Execution model with interpreter and JIT compilation.

```mermaid
flowchart TB
    subgraph "VM Initialization"
        A[Load Bytecode .obe] --> B[Parse Program Header]
        B --> C[Load Class Metadata]
        C --> D[Initialize Memory Manager]
    end

    subgraph "Execution Engine"
        D --> E[Runtime Interpreter]
        E --> F{Hot Code?}

        F -->|"not yet"| E
        F -->|"10th call, or first call<br/>of a method with a loop"| G[Compile Method]

        G --> H{Platform?}
        H -->|ARM64| I[ARM64 JIT Compiler]
        H -->|x64| J[AMD64 JIT Compiler]

        I --> K[JIT Code Cache]
        J --> K

        K --> L[Execute Native Code]
        L --> M{More Code?}
        M -->|Yes| F
        M -->|No| N[Exit]
    end

    subgraph "Memory Management"
        O[Memory Manager]
        O <--> E
        O <--> I
        O <--> J
        O <--> L
    end

    subgraph "Host Interaction"
        P[Host APIs]
        E --> P
        L --> P
        P --> Q[File I/O, Network, Graphics]
    end

    style F fill:#fff4e1
    style K fill:#e1ffe1
    style O fill:#ffe1e1
```

### Execution Modes

```mermaid
stateDiagram-v2
    [*] --> Interpreted
    Interpreted --> Counting: Called
    Counting --> JIT_Compiling: 10th call, or first call with a loop
    JIT_Compiling --> Interpreted: Pre-scan rejects the method
    JIT_Compiling --> Native_Execution: Compilation complete
    Native_Execution --> [*]: Method returns

    note right of Counting
        Call count tracked
        per method; no
        deoptimization
    end note

    note right of JIT_Compiling
        Platform-specific
        ARM64 or AMD64
    end note
```

### Memory Layout

```mermaid
graph TB
    subgraph "Memory Regions"
        A[Operand and Call Stacks]
        B[Nursery, bump-allocated]
        C[Old Generation]
    end

    A -->|"Roots: locals, frames"| F[Memory Manager]
    B -->|New objects| F
    C -->|"Promoted objects, arrays,<br/>native allocations"| F

    F -->|"O(1) membership"| G[Old-gen address set]
    F -->|GC| H["Minor: promote survivors<br/>Major: mark and sweep"]

    style F fill:#ffe1e1
    style G fill:#e1f5ff
```

**Key Features:**
- **Tiered Execution:** Interpreter → call counting → JIT
- **Hot Code Detection:** Automatic at 10 calls (default; configurable via `--jit=<calls>` or `OBJECK_JIT_THRESHOLD`). A method with a loop is compiled on its first call instead, which is how `Main` gets compiled, and a thread's `Run` with a loop on entry; see `docs/JIT_ENTRY_COMPILE_DESIGN.md`
- **Platform-Specific JIT:** Separate compilers for ARM64/x64
- **Efficient Memory:** O(1) object lookups, generational GC

### Call Depth

Each VM thread has its own call stack: an array of frame pointers, with the operand stack
beside it (`core/vm/call_stack.h`). Calls may nest **16,384 frames** deep by default;
`obr --call-depth=<frames>` (or `OBJECK_CALL_DEPTH`) sets it, from 256 to 1,048,576. Until
2026-10 the limit was a fixed 256 frames, which the Rosetta "Man or boy" test (647 frames at
k=10) and a recursive-descent parser on input nested a few hundred deep both exceeded.

- **Reserved, then committed as it deepens.** A thread reserves address space for the maximum
  -- 8 bytes a frame, and 8 operand-stack words a frame -- and commits it as the stack grows,
  so an idle thread holds a page of frame array and 32 KB of operand stack, not the maximum.
  Measured on Windows x64 with 1,000 threads: the working set per thread is unchanged (94 KB
  idle). Frames themselves come from a per-thread pool, as before.
- **The operand stack is checked.** An interpreted frame can leave values on it across a call
  (`Sum(n - 1) + n` keeps `n`), one word a frame for plain recursion. Nothing checked it when
  it was 768 words; each interpreted call now checks that 1,024 words are left.
- **The native stack is checked.** A compiled frame is on the machine stack (about 520 bytes
  for a small method on x64), and so is each interpreter a JIT bridge starts. The compiled call
  site compares the stack pointer with the thread's floor -- its stack's lowest address plus
  1 MB -- as well as the depth with the committed limit; the bridge and the interpreter's call
  into compiled code test the floor too. So running out of native stack is the same
  `call stack bounds have been exceeded` error, and recovers the same way. On Windows a thread
  the VM starts reserves 16 MB of native stack (1 KB a frame plus 2 MB for a larger
  `--call-depth`), and `obr.exe` and `obi.exe` reserve 32 MB for the main thread, so compiled
  code reaches the maximum. On Linux and macOS a thread gets 8 MB (macOS's default was 512 KB),
  more only for a `--call-depth` above the default, and the main thread has what `ulimit -s`
  gives it, typically 8 MB: about 12,000 small compiled frames, so there a compiled recursion
  stops before the maximum -- with the same error. Bigger POSIX stacks are not free: where
  transparent huge pages are on for every mapping, 2 MB pages back thread stacks, and 100 idle
  threads measured 48 MB resident with 8 MB stacks and 86 MB with 18 MB ones.
- **Full is a recoverable error.** At the maximum, the error is a `RuntimeError` that `try`/`on`
  and `?->` recover from, compiled or interpreted (`core_call_depth_max.obs`). Unhandled, the
  listing shows the innermost 40 and outermost 10 frames and counts the rest.
- `Runtime->GetProperty("runtime.call.depth_max")` reports the maximum.

**Source Files:**
- `core/vm/interpreter.h/cpp` - Bytecode interpreter
- `core/vm/call_stack.h` - A thread's call and operand stacks, and the depth limits
- `core/vm/arch/jit/jit_common.h/cpp` - JIT infrastructure
- `core/vm/arch/memory.h/cpp` - Memory management

---

## 4. JIT Compilation Architecture

Platform-specific native code generation for ARM64 and AMD64.

```mermaid
graph TB
    subgraph "JIT Compilation Flow"
        A[Hot Method Detected] --> B{Select Platform}

        B -->|ARM64| C1[ARM64 JIT Compiler]
        B -->|AMD64| C2[AMD64 JIT Compiler]

        C1 --> D1[AArch64 Register Allocation]
        C2 --> D2[x86-64 Register Allocation]

        D1 --> E1[ARM64 Instruction Selection]
        D2 --> E2[x64 Instruction Selection]

        E1 --> F1[Generate AArch64 Code]
        E2 --> F2[Generate x86-64 Code]

        F1 --> G[Link with Memory Manager]
        F2 --> G

        G --> H[Store in Code Cache]
        H --> I[Execute Native Code]
    end

    subgraph "ARM64 Specifics"
        J1[30 General Purpose Registers]
        J2[NEON SIMD Support]
        J3[Conditional Select, csel]
        J4[Fixed 32-bit Instructions]
    end

    subgraph "AMD64 Specifics"
        K1[16 General Purpose Registers]
        K2[SSE/AVX SIMD Support]
        K3[Variable Length Instructions]
        K4[Complex Addressing Modes]
    end

    C1 -.-> J1 & J2 & J3 & J4
    C2 -.-> K1 & K2 & K3 & K4

    style C1 fill:#e1f5ff
    style C2 fill:#e1f5ff
    style H fill:#e1ffe1
```

**Calls between compiled methods.** Since v2026.9.1 a compiled caller enters a
compiled callee's *native entry* directly — arguments in the caller's outgoing
area, the frame record built in the callee's own frame, the result in `XMM0`
(`D0` on ARM64) — with an inline cache at `virtual` and func-ref sites. The C++
callback bridge remains the slow path (a callee not yet compiled, a full call
stack, a `Nil` receiver, a megamorphic site) and the only path for allocation,
traps and conversions. A bound call costs 5.5 ns rather than 26.5 ns as a result.
The call path is drawn in `core/vm/arch/jit/README.md`; the design and its
measurements are in `docs/JIT_CALLING_CONVENTION_DESIGN.md`.


### JIT Frame Structure

```mermaid
graph TD
    subgraph "JIT Function Frame"
        A[Prolog: Save registers]
        B[Link with Memory Manager]
        C[Store Local Variables]
        D[Execute Generated Code]
        E[Error Handling Routines]
        F[Epilog: Restore registers]

        A --> B --> C --> D --> E --> F
    end

    subgraph "Memory Manager Integration"
        G[GC Safepoints]
        H[Object Allocation]
        I[Write Barriers]
    end

    B -.-> G & H & I
    D -.-> G & H & I

    style B fill:#ffe1e1
    style D fill:#e1ffe1
```

### Register Allocation Strategy

The registers each backend's allocator hands out; neither spills, so an expression that needs
more falls back to the interpreter whole.

| Platform | General Purpose | Float/Vector | Reserved |
|----------|----------------|--------------|----------|
| **ARM64** | x0-x7, x12-x15 (12 regs) | d0-d15 (16 regs) | x9-x11 (scratch), x19 (safepoint flag's address), x29 (FP), x30 (LR) |
| **AMD64** | rax, rbx, rcx, rdx, r8-r11 (8 regs; Windows adds rsi, rdi) | xmm10-xmm15 (6 regs) | r12 (safepoint flag's address), r13-r15 (pinned loop locals), rsp (SP), rbp (BP) |

**Source Files:**
- `core/vm/arch/jit/arm64/jit_arm_a64.h/cpp` - ARM64 JIT
- `core/vm/arch/jit/amd64/jit_amd_lp64.h/cpp` - AMD64 JIT
- `core/vm/arch/jit/jit_common.h/cpp` - Shared JIT infrastructure

---

## 5. Library Ecosystem

The compiled libraries (`.obl`), by family. Their classes are drawn in [Class maps](CLASS_MAP.md).

```mermaid
mindmap
    root((Objeck Libraries))
        Core Runtime
            lang: runtime, errors, strings, sockets
            gen_collect: Vector, Map, Hash, List
            concurrent · actor: locks, tasks, actors
            math: Rational, Complex
            regex · misc · diags
        Machine Learning
            ml: linear, trees, Bayes, SVM, clustering, outliers
            ml_boost · ml_cnn · ml_lab · ml_vector
            ml_report · ml_timeseries · ml_verify
            nlp · nlp_topics: tokenizers, TF-IDF, sentiment, topics
        AI
            onnx: in-process inference, face detection and recognition
            local_models: text, embeddings, vision and speech
            ai_hub: Hugging Face Hub downloads into a verified cache
            inference: model server over HTTP
            models: shared Tensor and Engine
            ai_api · ai_api_local · openai · gemini · ollama
            agent · mcp · llm_util · rag
            ai: search, games, optimization, probability, RL
            opencv: computer vision
        Web and Networking
            net: HTTP/1.1, HTTPS, WebSocket
            net_h2 · net_quic
            net_server · web_server
            json_rpc · rss
        Data Processing
            json · json_stream · xml
            csv · query · odbc
            cipher: hashing and encryption via mbedTLS
        Media and Gaming
            sdl2 · sdl_game · sdl_gl
            lame: MP3 encoding
```

### AI and local model layers

Two routes to a model. A hosted model, or an Ollama server, is reached over HTTP by `API.AI`.
A model file is run in your process by `API.LocalModels` over ONNX Runtime. `API.Agent` and the
RAG kit sit on top of `API.AI`.

```mermaid
flowchart TB
    APP["Your program"]
    APP --> TOP["API.Agent and<br/>System.ML.Rag"]
    APP --> AIAPI["API.AI"]
    APP --> LM["API.LocalModels"]
    TOP --> AIAPI
    AIAPI --> LOCAL["LocalTextModel<br/>LocalTranscriber<br/>LocalSynthesizer"] --> LM
    AIAPI -.-> LOG["AiLog<br/>record and replay"]
    AIAPI --> HTTP["Web.HTTP"] --> SVC["Claude, OpenAI,<br/>Gemini, Ollama"]
    TOP -.->|"rag_adapters"| LM
    LM --> ONNX["API.Onnx"] --> MOD["libobjk_onnx"] --> ORT["ONNX Runtime<br/>and OpenCV"]
    LM --> HUB["System.AI.Hub<br/>downloads models"] --> HTTP
    click TOP href "https://github.com/objeck/objeck-lang/blob/master/docs/CLASS_MAP.md#agents" "Agents"
    click AIAPI href "https://github.com/objeck/objeck-lang/blob/master/docs/CLASS_MAP.md#the-ai-provider-api" "The AI provider API"
    click LM href "https://github.com/objeck/objeck-lang/blob/master/docs/CLASS_MAP.md#local-models" "Local models"
    click HTTP href "https://github.com/objeck/objeck-lang/blob/master/docs/CLASS_MAP.md#web-servers-and-clients" "HTTP clients"
    click ONNX href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/onnx.obs" "onnx.obs"
    click MOD href "https://github.com/objeck/objeck-lang/blob/master/docs/NATIVE_BOUNDARY.md#onnx-runtime" "ONNX in native code"
    click HUB href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_hub.obs" "ai_hub.obs"
```

`LocalTextModel` (library `ai_api_local`) puts a local text model behind the same `AiModel`
interface as a hosted one, so an agent can run on a model file. Speech has one interface too:
`AiTranscriber` (OpenAI, Gemini, Ollama or local) and `AiSynthesizer` (OpenAI, Gemini or local);
the local ones run `SpeechRecognizer` and `VoiceSynthesizer` of `API.LocalModels`
([DESIGN_SPEECH.md](DESIGN_SPEECH.md)). An `AiLog` records what a model and an agent answered and
replays it with no model, tool or key.

### Library Dependencies

```mermaid
graph TB
    subgraph "Core Dependencies"
        A[lang.obl] --> B[All Libraries]
    end

    subgraph "AI/ML Stack"
        C[onnx.obl] --> D[ONNX Runtime]
        E[opencv.obl] --> F[OpenCV 4.12]
        G[ml_*.obl] --> H[matrix module · Eigen3]
        I[ollama.obl] --> AI[ai_api.obl]
        AI --> J[HTTP Client]
        K[openai.obl] --> AI
        L[gemini.obl] --> AI
        HUB[ai_hub.obl] --> J
        NO[local_models.obl] --> C
        C --> E
    end

    subgraph "Web Stack"
        M[web_server.obl] --> N[net_server.obl]
        O[json_rpc.obl] --> P[json.obl]
        N --> Q[net.obl]
        Q -->|"TLS in obr"| R[mbedTLS 3.6]
    end

    subgraph "Data Stack"
        S[json.obl]
        T[xml.obl]
        U[csv.obl]
        V[query.obl] --> S & T & U
    end

    subgraph "Media Stack"
        W[sdl2.obl] --> X[SDL2]
        Y[sdl_game.obl] --> W
        Z[lame.obl] --> AA[LAME 3.100]
    end

    style D fill:#e1f5ff
    style F fill:#e1f5ff
    style R fill:#ffe1e1
    style X fill:#fff4e1
```

### External Dependencies

Versions differ by platform (vcpkg, vendored DLLs, apt, Homebrew, static builds); the
per-platform table, and how to check each one, is in
[third_party_dependencies.md](third_party_dependencies.md).

| Category | Library | Purpose |
|----------|---------|---------|
| **Crypto** | mbedTLS 3.6 LTS | TLS, hashing, encryption |
| **HTTP** | nghttp2; ngtcp2 + nghttp3 + AWS-LC (POSIX) | HTTP/2, HTTP/3 |
| **ML/AI** | ONNX Runtime (CPU, DirectML, QNN, CoreML) | Neural network inference |
| **Vision** | OpenCV 4.12 | Computer vision, image processing |
| **Math** | Eigen 3.4 (vendored) | Linear algebra, matrices |
| **Graphics** | SDL2, SDL2_image, SDL2_mixer, SDL2_ttf | Cross-platform graphics/input/audio |
| **Audio** | LAME 3.100 | MP3 encoding |
| **Database** | ODBC | System driver manager |

### Face Recognition Example

```objeck
use API.LocalModels, Collection, System.IO.Filesystem;

class FaceDemo {
  function : Main(args : String[]) ~ Nil {
    # det.json and rec.json, in the folder, say what each model takes
    detector := FaceDetector->New("buffalo_l", Described("det.json"));
    embedder := FaceEmbedder->New("buffalo_l", Described("rec.json"));
    if(<>detector->IsOpen() | <>embedder->IsOpen()) {
      return;
    };
    leaving { detector->Close(); embedder->Close(); };

    a := FileReader->ReadBinaryFile("person_a.jpg");
    b := FileReader->ReadBinaryFile("person_b.jpg");
    first := detector->Detect(a, 0.5);
    second := detector->Detect(b, 0.5);
    if(first <> Nil & second <> Nil) {
      if(first->Size() > 0 & second->Size() > 0) {
        x := embedder->Embed(a, first[0]);
        y := embedder->Embed(b, second[0]);
        if(x <> Nil & y <> Nil) {
          similarity := FaceEmbedder->Similarity(x, y);    # >0.35 = same person
          "Similarity: {$similarity}"->PrintLine();
        };
      };
    };
  }

  function : Described(name : String) ~ Map<String, String> {
    config := Map->New()<String, String>;
    config->Insert("description", name);
    return config;
  }
}
```

Uses SCRFD 10G-KPS detector + ArcFace R50 recognizer from InsightFace buffalo_l, through [`local_models`](libraries/face_recognition.md). Runs on DirectML (Windows x64), QNN (Windows ARM64), CoreML (macOS) and the CPU (Linux).

**Source Files:**
- `core/compiler/lib_src/*.obs` - Library source code
- `core/lib/*.obl` - Compiled libraries, shipped in a release's `lib/`

---

## 6. Development Tools

Interactive development environment with REPL, debugger, and LSP support.

```mermaid
graph TB
    subgraph "REPL (Interactive Shell)"
        A[User Input] --> B[Command Parser]
        B --> C{Command Type?}

        C -->|Code| D[Scanner]
        C -->|File| E[Load File]
        C -->|Command| F[Execute Command]

        D --> G[Parser]
        E --> G
        G --> H[Contextual Analyzer]
        H --> I[Interpreter]
        I --> J[Display Result]

        F --> K[REPL Commands]
        K --> J
    end

    subgraph "Integrated Editor"
        L[Syntax Highlighting]
        M[Undo / Redo]
        N[F5 Run Pane]
    end

    A -.-> L & M & N

    style I fill:#e1ffe1
    style J fill:#fff4e1
```

### Debugger Architecture

```mermaid
sequenceDiagram
    participant User
    participant Debugger
    participant VM
    participant Memory

    User->>Debugger: Set breakpoint at line 42
    Debugger->>VM: Install breakpoint

    User->>Debugger: Run program
    Debugger->>VM: Start execution

    VM->>VM: Execute bytecode
    VM->>Debugger: Hit breakpoint at line 42

    User->>Debugger: Inspect variable 'x'
    Debugger->>VM: Get stack frame
    VM->>Memory: Lookup variable 'x'
    Memory->>VM: Return value
    VM->>Debugger: Variable value
    Debugger->>User: Display: x = 42

    User->>Debugger: Step over
    Debugger->>VM: Execute next instruction
    VM->>Debugger: Paused at line 43

    User->>Debugger: Continue
    Debugger->>VM: Resume execution
    VM->>VM: Run to completion
```

### LSP Server Integration

```mermaid
graph LR
    subgraph "Editors (tools/lsp/clients)"
        A1[VS Code]
        A2[Neovim]
        A3[Vim]
        A4[Emacs]
        A5[Helix]
        A6[Sublime Text]
    end

    subgraph "LSP Server (tools/lsp, LSP 3.17)"
        B[Language Server Protocol]
        C[Analysis, reused until the text changes]
        D[Symbol Table]
        E[Pull Diagnostics]
    end

    subgraph "Compiler Services (libobjk_diags)"
        F[Scanner]
        G[Parser]
        H[Contextual Analyzer]
    end

    A1 & A2 & A3 & A4 & A5 & A6 --> B
    B --> C --> F & G & H
    C --> D
    C --> E

    style B fill:#e1f5ff
    style D fill:#fff4e1
```

An analyzed program is keyed by the exact texts of its files and its library
list. Diagnostics analyze each edit; hover and completion work from the last
program that analyzed cleanly. Since v2026.10.2 an edit retires programs rather
than freeing them, and a request whose texts and libraries match a retired
program reuses it, so each edit is analyzed once instead of twice (about 2×
faster per edit). Unclaimed programs are freed at the next edit, and
`OBJECK_LSP_NO_CACHE=1` turns all reuse off.

### REPL Features

- **Interactive Evaluation:** Execute code line-by-line
- **Syntax Highlighting:** In the full-screen editor (`/e`); the line prompt colors only its prompt, status and errors
- **No history or completion yet:** the line prompt is plain line entry
- **File Loading:** Execute entire files
- **Inline/File Modes:** Switch between modes

### Full-Screen Editor (`/e`)

A terminal editor over the REPL buffer, header-only (`core/repl/{term,screen,keymap,tui_editor,highlight,child_run}.h`) so it adds no build-system changes on any platform. Raw-mode input and damage-diffed rendering work identically on Windows (VT console) and POSIX (termios), with display-width handling for CJK/wide characters.

- **Editing:** movement, selection (Shift+arrows), undo/redo with coalesced typing, an internal clipboard (Ctrl+C/X/V)
- **Run pane (F5):** compiles the buffer with `obc` and runs it with `obr` as child processes, started from an argument vector with no shell, and streams their merged output into a pane; **Esc** cancels a run, **F8** jumps the cursor through compile errors. The in-process VM cannot run off the main thread, which is why the run is a child
- **Binding profiles:** a notepad-style default and an opt-in `vi` profile (F2) — a second binding table plus a mode field over the same actions, not a second editor
- **Read-only shell:** the REPL's class/function frame is dimmed and protected at both the view and model level

### Software Updater (`obu`)

`core/utils/updater/obu.cpp` — in-place version upgrades without reinstalling. `obu check` compares the installed version against GitHub releases; `obu update`/`rollback` download the platform archive, **verify a SHA-256 digest against the release's `SHA256SUMS` before touching disk**, then perform an all-or-nothing staged swap with an `obc -v` post-install check and automatic rollback. No shell is used anywhere — curl/tar/obc run via argument vectors (`fork`/`execvp` on POSIX, `CreateProcess` on Windows), including the release-JSON fetch behind `obu check`. The flow is covered by an offline CI test (`test_update.py`) that runs on both Linux and Windows: `check` is exercised on every platform against fake releases, and the update/rollback swap plus a command-injection PoC wherever the swap is implemented. The Windows swap needs no re-exec dance: Windows forbids deleting a running image but allows renaming one, so the running `obu.exe` moves into `.previous` and keeps executing. Since v2026.10.0 a release's `SHA256SUMS` is itself signed with minisign, and `obu` refuses a manifest whose signature does not verify against the release key compiled into it, so a substituted archive cannot pass with a substituted manifest. Still outstanding (`docs/UPDATER_DESIGN.md`): reconciling an MSI-managed install's registry entries, and elevation against a real `Program Files` tree.

### Debugger Features

- **Breakpoints:** Set/remove at any line
- **Step Execution:** Step over, step into, step out
- **Stack Inspection:** View call stack at any depth
- **Variable Viewing:** Inspect locals and instance variables
- **Expression Evaluation:** Evaluate expressions in context
- **Memory Inspection:** View heap objects

**Source Files:**
- `core/repl/repl.h/cpp` - REPL implementation
- `core/repl/editor.h/cpp` - Integrated line editor
- `core/repl/{term,screen,keymap,tui_editor,highlight,child_run}.h` - full-screen editor
- `core/debugger/debugger.h/cpp` - Debugger core
- `core/debugger/obj_layout.h` - shared object/collection layout (CLI + DAP)
- `core/debugger/parser.h/cpp` - Debug command parser
- `core/utils/updater/obu.cpp` - software updater

---

## 7. CI/CD Pipeline

Automated multi-platform testing and build system.

```mermaid
graph TB
    subgraph "GitHub Actions Trigger"
        A[Push to master] --> B[GitHub Actions]
        C[Pull Request] --> B
    end

    subgraph "Multi-Platform Matrix Build"
        B --> D{Platform Matrix}

        D -->|Linux x64| E1[ubuntu-24.04]
        D -->|Linux ARM64| E4[ubuntu-24.04-arm]
        D -->|macOS ARM64| E2[macos-15]
        D -->|Windows x64| E3[windows-2025-vs2026]
        D -->|Windows ARM64| E5[windows-11-arm]
    end

    subgraph "Build Process"
        E1 & E2 & E3 & E4 & E5 --> F[Install Dependencies]

        F --> G{Cache Hit?}
        G -->|Yes| H[Restore Cache]
        G -->|No| I[Download & Install]

        H & I --> J[Build Toolchain]
        J --> K[Compile Tests]
    end

    subgraph "Testing"
        K --> L[Run Deployment Tests]
        L --> M[Run Regression Suite]
        M --> N{All Tests Pass?}

        N -->|Yes| O[Upload Artifacts]
        N -->|No| P[Report Failure]
    end

    subgraph "Artifacts & Reporting"
        O --> Q[Build Artifacts<br/>7-day retention]
        O --> R[Generate API Docs]
        P --> S[CI Status Badge]
    end

    style N fill:#fff4e1
    style O fill:#e1ffe1
    style P fill:#ffe1e1
```

### Platform Matrix

| Platform | Runner | Architecture | Compiler | Tests |
|----------|--------|--------------|----------|-------|
| **Linux** | `ubuntu-24.04` | x64 | GCC | the regression suite |
| **Linux** | `ubuntu-24.04-arm` | ARM64 | GCC | the regression suite |
| **macOS** | `macos-15` | ARM64 (Apple silicon) | Clang | the regression suite |
| **Windows** | `windows-2025-vs2026` | x64 | MSVC (v145) | the regression suite |
| **Windows** | `windows-11-arm` | ARM64 | MSVC (v143) | the regression suite |

The suite's size is in `programs/regression/TESTS.md` (generated).

Every leg builds natively and runs what it builds: the regression suite twice, at the default
JIT threshold and with every method compiled on its first call (`OBJECK_JIT_THRESHOLD=1`), then
the debugger, DAP and VM-flag tests. The Windows ARM64 leg used to be **cross-compiled on an x64
host, which cannot execute what it builds**, so its tests were skipped. That blind spot is how
an ARM64-only miscompile reached six releases before anyone noticed. The release build still
cross-compiles Windows ARM64 on the x64 image; CI's native leg is what tests it.

### Caching Strategy

```mermaid
graph LR
    subgraph "Linux Cache"
        A1[APT Packages] --> B1[500MB]
        A2[ccache Objects] --> B2[500MB]
    end

    subgraph "macOS Cache"
        C1[Homebrew Bottles] --> D1[1GB]
        C2[ccache Objects] --> D2[500MB]
    end

    subgraph "Cache Management"
        E[Cache Key: workflow + commit]
        F[Restore Key: workflow]
        G["GitHub evicts at the<br/>10 GB repo ceiling"]
        H["codeql.yml prunes<br/>superseded entries"]
    end

    B1 & B2 & D1 & D2 --> E
    E --> F --> G
    H --> G

    style E fill:#e1ffe1
    style H fill:#e1ffe1
```

**The 10 GB ceiling is the constraint that matters.** Actions caches are capped
per repository, and past the cap GitHub evicts the oldest entries -- which is how
a release build lost its dependency caches and gained about forty minutes. The
families that grow without bound are the ones whose key embeds something that
changes: CodeQL writes a ~460 MB TRAP cache per analysed *commit*, and the
dependency caches re-key whenever their input hash moves. A superseded entry can
never be hit again, because the key names it.

A `prune-caches` job in `codeql.yml` therefore keeps only the newest few of each
family, listed as `<prefix>:<keep>` pairs in the job's `FAMILIES` variable. It
keeps several rather than one because these actions restore by key *prefix*, so
a recent entry still warm-starts a new run; pruning to exactly one would trade
the ceiling problem for a slower build.

### Regression Test Suite

The tests under `programs/regression/` are grouped by the prefix on each filename. The counts change with almost every pull request, so they are not repeated here: `programs/regression/TESTS.md` (generated) has the current number per category.

```mermaid
mindmap
    root((Regression Tests))
        Language core
            core_*
                Arithmetic, arrays, classes, generics, strings
        Rejected programs
            bad_*
                Errors the compiler must refuse
        JIT
            jit_*
                Native compilation, float paths, GC interaction
        Machine learning
            ml_*
                System.ML models and inference
        Fixed defects
            fix_*
                Regressions pinned to the bug that caused them
        Collections
            collect_*
                Vector, Hash, Map, Set, Stack, Queue
        Math and strings
            math_* string_* func_*
                Numerics, formatting, higher-order functions
        ARM64 specific
            arm64_*
                Bitwise, char arrays, 64-bit immediates, multiply
        Networking and web
            http_* mcp_* xml_* json_* api_*
                Clients, servers, serialisation
        Rosetta Code tasks
            rosetta_*
                Programs from Rosetta Code, output checked
        Remainder
            closure_* try_* vm_* gc_* opt_* dap_* debugger_* onnx_* and others
                Closures, error handling, the VM and its collector, AI bindings, debugger
```

---

## 8. Memory Management

### Multithreaded Collection (Cooperative Stop-the-World)

With multiple threads running, a collection cannot begin until every other
thread has reached a known-safe point. Objeck uses a **cooperative**
stop-the-world scheme rather than OS thread suspension:

- **Safepoints.** The interpreter polls a safepoint on every 1,024th jump or
  slow instruction (a call, a return, anything that can collect or fail; the
  inline fast opcodes in between do not poll, so a run of straight-line code is
  bounded by one method body), and every allocation polls too. The loop keeps
  the stack position, frame memory and instruction position in locals and
  writes them back before a poll, so the collector always sees the exact stack. When a collection is
  requested, threads observe the request at their next safepoint and **park**
  until it completes. The AMD64 and ARM64 JITs emit the same poll at every loop
  header, so JIT-compiled code parks just as promptly; a compiled loop that
  starts with values still pending in registers spills them to the frame's
  typed spill slots before it parks and reloads them after, because a register
  cannot be relocated; a reference goes to a `TMP_REF_*` slot the collector reads and
  relocates, an `Int` the reference map proves to a `TMP_VAL_*` slot it never reads.
- **Blocking calls.** A thread about to block in a syscall (thread `Join`/sleep,
  socket I/O) brackets the call with *begin/end-blocking* markers so it counts as
  already parked — a collection never waits on a thread stuck in a blocking read.
- **Root scanning.** Once all threads are parked, the collector marks from every
  thread's roots: static fields, each thread's full call stack **including the
  currently-executing top-level frame**, and each thread's operand stack. The set
  of roots scanned by the mark phase is exactly the set the fixup phase rewrites,
  so a live object can never be reclaimed while a reference to it survives in a
  parked thread's frame or operand stack.
- **Typed and untyped roots.** A frame's declared locals are walked by type, so
  only object slots are followed. Some words have no declaration. The operand
  stacks and a method's **and/or slot** (where a conditional `c ? a : b` leaves its
  value between the branch that stores it and the load after the join) are
  described instead by per-method *reference maps* computed from the bytecode
  (`core/vm/arch/ref_map.h`): a word the map proves `Int` or `Float` is not a root and
  is never relocated, and a word the map types as a reference, leaves unknown or
  types two ways is treated as a possible reference. Such a word is a root only if
  it is the address of a live object, and relocated only through a genuine
  forwarding address. A compiled frame is read through typed spill slots
  (`TMP_REF_*` scanned, `TMP_VAL_*` and scratch slots never). The reference maps
  shipped in v2026.10.2 (interpreter) and v2026.10.3 (compiled frames); words the
  maps leave unknown, and stack segments above the first compiled frame on a thread,
  are still scanned conservatively. Before v2026.10.2 the and/or slot was not a
  root at all, and a promoted object could be read back through its old nursery
  address. The residue and the proof obligations are in
  [GC_ROOTS_DESIGN.md](GC_ROOTS_DESIGN.md); check them with `OBJECK_GC_ROOTS=audit`.

The collector remains generational and non-OS-suspending; correctness comes from
complete root coverage at the safepoint, not from freezing threads mid-instruction.

### Old-Generation Membership

The collector must answer "is this address a live old-generation object?" for
words taken from conservative scans — operand stacks and JIT temporaries — which
may not be pointers at all. That rules out reading a flag from the candidate:
the answer has to be decidable **without dereferencing it**. An object's header
does carry `GC_OLD_BIT`, but reading it means trusting the address first.

So the old generation keeps a set of known-good addresses, `PtrSet`
(`core/vm/arch/ptr_set.h`). It is open-addressed: keys live directly in one
power-of-two array, probed linearly, with `nullptr` for an empty slot and an
all-ones sentinel for a tombstone.

```mermaid
graph LR
    subgraph "PtrSet -- open addressing"
        A[Object address] --> B["hash = address >> 3<br/>no mixing"]
        B --> C[index = hash & mask]
        C --> D[Slot array]
        D --> E{Occupied?}

        E -->|"empty"| F[Not a member]
        E -->|"this key"| G[Member]
        E -->|"other key<br/>or tombstone"| H[probe i+1]
        H --> D
    end

    style B fill:#e1f5ff
    style G fill:#e1ffe1
```

Two properties are deliberate and easy to undo by accident:

- **The hash is unmixed.** Allocator addresses arrive in rising runs, so an
  unmixed hash keeps objects allocated near each other in slots near each other
  and a probe reuses the cache line the last one pulled in. Fibonacci mixing
  scatters them and costs a miss per lookup: over 2M realistic addresses,
  insert 6.8 ns and lookup 4.0 ns unmixed against 9.4 ns and 8.2 ns mixed.
- **There is no reference counting.** Collection is generational mark-and-sweep.
  The header carries `GC_MARK_BIT`, `GC_OLD_BIT`, `GC_RSET_BIT` and
  `GC_TRACED_BIT`, and nothing counts references.

This replaced a `std::unordered_set` in v2026.9.7. That container is node-based,
so every insert was a separate heap allocation, and the old generation gains one
entry per promoted object — a minor collection paid that allocation once per
survivor, on top of the object's own. On Windows it cost 239.5 ns per insert
against the allocation's 38.5 ns. Promotion cost tracks promoted bytes rather
than collection count, so it dominated: `binarytrees(17)` went from 2.392 s to
1.789 s (−25.2%) with peak RSS 194.6 MB → 179.1 MB, closing a 3.5× gap against
Linux on the same hardware. `ptr_set_test.cpp` pins the behaviour the collector
relies on, including that `count()` never dereferences its argument.

### GC Algorithm Flow

```mermaid
sequenceDiagram
    participant App as Application
    participant MM as Memory Manager
    participant YG as Young Gen
    participant OG as Old Gen

    App->>MM: Allocate object
    MM->>YG: Allocate in young gen
    YG->>MM: Return pointer
    MM->>App: Object ready

    Note over YG: Young gen fills up

    YG->>MM: Trigger GC (nursery full, or old generation past its threshold)
    MM->>App: Stop the World (every other thread parks)

    MM->>MM: Mark phase (from roots, and the dirty list on a minor GC)
    MM->>YG: Mark reachable objects
    MM->>OG: Mark reachable objects (major GC)

    MM->>MM: Promote survivors
    YG->>OG: Copy each marked young object, leave a forwarding address
    MM->>MM: Fix up roots and old objects to the new addresses
    MM->>YG: Reset the nursery (nothing in it is swept)

    MM->>OG: Major GC only: sweep unmarked old objects into the free lists

    MM->>App: Resume execution
```

### Memory Manager Improvements

```mermaid
mindmap
    root((Memory Manager))
        Constant-time lookups
            Open-addressed old-gen set
            No per-entry allocation
            No linear scans
        Generational collection
            Young gen frequent and fast
            Old gen infrequent and thorough
            Survivors promoted with forwarding pointers
        Old-gen sweeping in place
            No old-object copying
            Better cache locality
```

### Where Allocations Go

| Region | What lands there | Collected by |
|--------|------------------|--------------|
| **Nursery** (young) | Objects, bump-allocated in one contiguous region: 128 MB reserved (`YOUNG_REGION_SIZE`), its usable limit set by `--nursery` / `OBJECK_NURSERY`; on Windows only the limit is committed | Minor GC: survivors promoted to the old generation, references fixed up |
| **Old generation** | Promoted objects, arrays, objects larger than the nursery limit, and every allocation a native library makes; each tracked in `PtrSet` | Major GC: mark and sweep in place |
| **Operand and call stacks** | Locals, frames, temporaries | Scanned as roots, never collected |

### When Collections Run

- **Minor** collections run when the nursery fills.
- **Major** collections run when the old generation outgrows its threshold.
  After each major the next threshold is twice the live heap, never below
  8 MB, so collection work stays proportional to allocation (before
  v2026.10.2 it grew only after eight majors in a row freed nothing, and a
  program holding a large table collected on nearly every array allocation).
- **`--gc-threshold`** sets the threshold. It holds as given while a major
  leaves at least a quarter of it free, which is what lets a stress run such
  as the nightly `--gc-threshold=64k` collect every 64 KB; once more than three
  quarters of it survive, it scales with the live heap like the default, and
  returns to the given value once the live heap fits under it again.
- **Freed old-generation blocks** go to one free list per size class, four
  classes per power of two from 32 bytes to 4 MB (smaller blocks are not cached), so a reuse is a single pop
  rather than a search.

**Key Characteristics:**
- **O(1) Membership:** the old generation is an open-addressed address set; no linear scans
- **Generational:** a nursery that moves survivors (promote-and-forward with pointer fixup); an old generation swept in place
- **Write barrier:** a store of a young object into an old one is recorded on a lock-free dirty list, so a minor GC need not scan the whole old generation; C++ code that stores into an old object must call `WriteBarrier`
- **Stop-the-World:** cooperative, at safepoints (above)

**Source Files:**
- `core/vm/arch/memory.h/cpp` - Memory manager: allocation, collection, write barrier
- `core/vm/arch/ptr_set.h` - Old-generation address set
- `core/vm/arch/memory_verify.cpp` - Heap verifier (`OBJECK_GC_VERIFY`)

---

## 9. Platform Abstraction

Cross-platform system call abstraction for POSIX and Win32.

```mermaid
graph TB
    subgraph "Application Layer"
        A[Objeck Program]
    end

    subgraph "VM & Libraries"
        B[Runtime Interpreter]
        C[JIT Compiled Code]
        D[Standard Libraries]
    end

    subgraph "Host API Layer"
        E[Host APIs<br/>Platform Abstraction]
    end

    subgraph "Platform Implementations"
        F1[POSIX APIs]
        F2[Win32 APIs]

        G1[File I/O]
        G2[Networking]
        G3[Threading]
        G4[Dynamic Loading]
        G5[System Calls]

        F1 --> G1 & G2 & G3 & G4 & G5
        F2 --> G1 & G2 & G3 & G4 & G5
    end

    subgraph "Operating Systems"
        H1[Linux]
        H2[macOS]
        H3[Windows]
    end

    A --> B & C & D
    B & C & D --> E
    E --> F1 & F2
    G1 & G2 & G3 & G4 & G5 --> H1 & H2 & H3

    style E fill:#fff4e1
    style F1 fill:#e1f5ff
    style F2 fill:#e1f5ff
```

### Platform-Specific Implementations

```mermaid
graph LR
    subgraph "File I/O"
        A1[open/read/write] -->|POSIX| B1[open/read/write syscalls]
        A1 -->|Win32| B2[_wfopen / CreateFileW]
    end

    subgraph "Threading"
        A2[Thread Create] -->|POSIX| C1[pthread_create]
        A2 -->|Win32| C2[_beginthreadex]

        A3[Mutex] -->|POSIX| C3[pthread_mutex_*]
        A3 -->|Win32| C4[CRITICAL_SECTION]
    end

    subgraph "Networking"
        A4[Socket] -->|POSIX| D1[socket/bind/listen]
        A4 -->|Win32| D2[Winsock socket/bind/listen]
        A6[HTTP/2] --> D3[nghttp2 + mbedTLS]
        A7[HTTP/3] -->|POSIX| D4[ngtcp2 + nghttp3 + AWS-LC, static]
        A7 -->|Win32| D5[WinHTTP over MsQuic]
    end

    subgraph "Dynamic Loading"
        A5[Load Library] -->|POSIX| E1[dlopen/dlsym]
        A5 -->|Win32| E2[LoadLibrary/GetProcAddress]
    end

    style A1 fill:#fff4e1
    style A2 fill:#fff4e1
    style A4 fill:#fff4e1
    style A6 fill:#fff4e1
    style A7 fill:#fff4e1
    style A5 fill:#fff4e1
```

### HTTP Protocol Stack

Three protocols, and they do **not** share a serialization path — which is the
single most important thing to know before touching this code.

| Protocol | Where the request is built | Engine |
| --- | --- | --- |
| HTTP/1.1, HTTPS | **Objeck** (`net.obs`, `net_secure.obs`) — assembled as text | sockets + mbedTLS |
| HTTP/2 | **Native** (`common.cpp`) | nghttp2, all platforms |
| HTTP/3 | **Native** (`common.cpp`) | ngtcp2 + nghttp3 + AWS-LC on POSIX, linked statically (`tools/deps/build_quic_deps.sh`); **WinHTTP over MsQuic** on Windows 11 / Server 2022+ |

Consequences that have each produced a real bug:

- **Request headers.** HTTP/1.1 serializes headers in Objeck, so `AddHeader`
  worked there from the start. HTTP/2 and HTTP/3 hand off to a trap, and for a
  long time that trap had no headers argument — so `AddHeader` stored values
  that were silently dropped. They now travel as a `String[]` of alternating
  key/value through `HTTP2_REQUEST_HDRS` / `HTTP3_REQUEST_HDRS`.

- **Header validation lives in Objeck** (`Web.HTTP.HeaderCheck`), not in the
  trap, precisely because HTTP/1.1 never reaches native code. A trap-side check
  could not have covered the line-oriented protocol where injection is worst.
  The native validators are defence in depth for the two protocols that do
  cross into C++.

- **HTTP/3 on Windows must assert the negotiated protocol.** WinHTTP treats
  HTTP/3 as a *preference* and falls back to HTTP/2 or HTTP/1.1 transparently,
  so a 200 proves nothing. Every request checks
  `WINHTTP_OPTION_HTTP_PROTOCOL_USED` and fails unless HTTP/3 was really used.
  (Also non-obvious: `WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL` must be set on the
  **session** handle before the request is created; setting it later is
  accepted and silently ignored.)

- **Capability is reportable.** The traps compile unconditionally, so the
  presence of `Http3Client` proves nothing about whether an engine is behind
  it. `Runtime->GetProperty("runtime.feature.http3")` (and `.http2`) returns
  `"1"` only when one is compiled in — which is how a caller, or a test, tells
  *unsupported* apart from *the network failed*. The msys2 Windows builds have
  no HTTP/3 engine and correctly report `"0"`.


### Threading Model

Objeck threads are operating-system threads. There is no collector thread waiting in the
background: the thread whose allocation fills the nursery runs the collection, after every
other thread has parked at a safepoint, and it starts short-lived helper threads to mark.

```mermaid
sequenceDiagram
    participant T1 as Thread 1
    participant T2 as Thread 2
    participant M as Mark threads

    T1->>T2: create
    Note over T1,T2: both run
    T1->>T1: allocation fills the nursery
    T1->>T2: ask to stop
    T2->>T2: park at its next safepoint
    T1->>M: start
    M->>T1: marked
    T1->>T1: promote, fix up, reset
    T1->>T2: resume
```

### Platform Detection

| Platform | Macro | Compiler | ABI |
|----------|-------|----------|-----|
| **Linux x64** | `__linux__` && `__x86_64__` | GCC/Clang | System V AMD64 |
| **Linux ARM64** | `__linux__` && `__aarch64__` | GCC | ARM64 AAPCS |
| **macOS ARM64** | `__APPLE__` && `__aarch64__` | Clang | ARM64 AAPCS |
| **Windows x64** | `_WIN32` && `_WIN64` | MSVC | Microsoft x64 |
| **Windows ARM64** | `_WIN32` && `_M_ARM64` | MSVC | Microsoft ARM64 |

**Source Files:**
- `core/vm/arch/posix/posix.h` - POSIX abstractions
- `core/vm/arch/win32/win32.h/cpp` - Win32 abstractions
- `core/shared/sys.h/cpp` - Cross-platform utilities

---

## 10. Runtime Errors

Errors are objects. `System.Error` and its subclasses are raised with `Runtime->Raise` and
caught by type with `try { } on(e : T) { } finally { }`; the runtime's own faults are raised
the same way, as `NilError`, `IndexError`, `DivideByZeroError`, `CastError` and
`RuntimeError`. `?->` still recovers from any error in a call chain, yielding `Nil`. An error
nothing handles ends the program.

```objeck
try {
  port := ParsePort(text, line);   # may Runtime->Raise(ConfigError->New(...))
}
on(e : ConfigError) {               # clauses are tested in order
  "line {$(e->GetLine())}: {$(e->GetMessage())}"->PrintLine();
}
on(e : Error) {                     # a catch-all goes last
  e->GetMessage()->PrintLine();
}
finally {                           # runs on every way out, return/break/continue included
  "checked"->PrintLine();
};
```

```mermaid
flowchart TB
    A["Error raised<br/>Runtime->Raise, or a runtime fault:<br/>Nil, index, divide by zero, cast"] --> B{"Handler on this<br/>thread's handler stack?"}
    B -->|yes| C["TryErrorRecovery: pop frames back to<br/>the handler's, restore the operand stack"]
    C --> D{"Which construct?"}
    D -->|"?-> / Try()"| E["The guarded chain yields Nil<br/>(?? may supply a default)"]
    D -->|"try / on"| F["First clause whose type matches runs;<br/>no match: the error goes on after finally"]
    F --> H["finally runs"]
    B -->|no| G["Message on stderr, the call stack,<br/>exit with status 1 (obd halts instead)"]

    style E fill:#e1ffe1
    style H fill:#e1ffe1
    style G fill:#ffe1e1
```

- **`try`/`on`/`finally`** (`EmitTry`, design in `docs/ERROR_HANDLING_DESIGN.md`). The words
  are contextual, so no existing name stops compiling. The body runs in a `TRY_START`/`TRY_END`
  region; its handler fetches the error with `GetLastError` and tests each clause's type in
  order. The clauses run in a region of their own, so `finally` runs before an error raised in
  a clause goes on. An error no clause names is raised again after `finally`, so a typed `try`
  never swallows what it did not ask for. A `return`, `break` or `continue` that leaves the
  `try` closes its region and runs `finally` on the way out.
- **Fatal unless handled.** The interpreter prints one `>>> ... <<<` line, such as
  `>>> Attempting to dereference a 'Nil' memory instance <<<`, `>>> Index out of bounds: <index>,<size> <<<`
  or `>>> Divide by zero <<<`, then lists the methods on the call stack (`StackErrorUnwind`) and
  exits with status 1. An invalid cast (`>>> Invalid object cast ... <<<`) and a full call
  stack are recovered like the rest when they happen in interpreted code. An invalid cast is
  now recovered inside a JIT-compiled method too (#925): the handler stack is per-thread, so
  the bridge callback that raises the cast can see it, and the callback reports a status (-5)
  that compiled code tests and carries out through its epilogue, where the interpreter already
  recovers a guard stub's status. The diagnostic is printed only when no handler is active, so
  a recovered cast is as silent as it is in interpreted code. **A full call stack is recovered
  in compiled code too** (since 2026-10): compiled frames consume the real C stack, which used
  to run out first and end the process in the OS. The compiled call site now tests the native
  stack as well as the depth (two compares a call; see Call Depth in section 3), so the call
  that would overrun it fails as a full call stack does, with no compiled frame left mid-way.
- **`Try()` and `?->`.** `a?->b()` is `a->Try()->b()`. The compiler brackets the rest of the
  chain with `TRY_START` and `TRY_END` (`EmitTryIntrinsic`); `TRY_START` pushes a handler, with the
  operand-stack position and call-stack depth to return to, on the thread's handler stack
  (which grows as needed). On a `Nil` dereference, a bad index or a zero divisor, `TryErrorRecovery` pops frames
  back to that depth, restores the operand stack and resumes at the handler, which stores `Nil`
  as the chain's value, and `Runtime->GetLastError()` says what it was. A compiled callee that
  returns one of those errors as its status is recovered the same way.
- **`Otherwise()` and `??`.** `a ?? b` is `a->Otherwise(b)`: a `Nil` test, not a handler, so `b`
  is evaluated only when `a` is `Nil`.
- **The JIT leaves try regions alone.** `TRY_START` and `TRY_END` are in neither backend's
  whitelist, so a method that holds a `?->` or a `try` stays interpreted: recovery needs the
  interpreter's handler stack. Errors raised inside a compiled *callee* still reach it.
- **Under the debugger** (`obd`, built with `_NO_HALT`) an unguarded error halts the program
  instead of exiting, and DAP "uncaught" exception breakpoints stop there first
  (`Debugger::OnRuntimeError`).
- **Faults in the VM itself**, a C++ exception such as `std::bad_alloc`, are caught at the top
  of `Execute`, or by the JIT bridge under compiled code, and reported as
  `>>> virtual machine: ... <<<`.

**Source Files:**
- `core/compiler/intermediate.cpp` - `EmitTry`, `EmitTryIntrinsic`, `EmitOtherwiseIntrinsic`
- `core/compiler/lib_src/lang.obs` - `System.Error` and its subclasses, `Runtime->Raise`, `Runtime->GetLastError`
- `core/vm/interpreter.h` - the handler stack (`PushTryHandler`, `TryErrorRecovery`)
- `core/vm/dispatch.cpp` - `TRY_START`, `TRY_END`
- `core/vm/interpreter.cpp` - error messages and `StackErrorUnwind`

---

## Summary

This architecture demonstrates a modern, multi-platform language implementation with:

✅ **Multi-tiered Execution:** Interpreter → call counting → JIT compilation
✅ **Platform-Specific JIT:** Optimized ARM64 and x64 code generation
✅ **Efficient Memory Management:** O(1) lookups, generational GC
✅ **Structured Errors:** `try`/`on`/`finally` over typed `Error` objects, plus `?->` recovery
✅ **Rich Library Ecosystem:** compiled libraries including AI/ML and web servers
✅ **Modern Development Tools:** REPL, debugger, LSP support
✅ **Automated CI/CD:** Multi-platform testing with caching
✅ **Cross-Platform:** Linux x64/ARM64, macOS ARM64 (Apple silicon), Windows x64/ARM64
✅ **Full Unicode:** Emoji and supplementary plane characters on all platforms including Windows console

**For More Information:**
- [Core Implementation README](../core/readme.md)
- [Compiler Details](../core/compiler/README.md)
- [VM Architecture](../core/vm/README.md)
- [JIT Compilation](../core/vm/arch/jit/README.md)
- [Regression Tests](../programs/regression/README.md)

**Contributing:**
See [CONTRIBUTING.md](../CONTRIBUTING.md) for guidelines on improving this architecture.
