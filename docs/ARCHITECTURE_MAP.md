# Architecture map

The one-page entry point to how Objeck is put together: what each part is for, where it lives, what goes in and out, what must not be done to it, and which document goes deeper. Where this page and the code disagree, the code wins.

This page is the map. [architecture.md](architecture.md) is the long illustrated tour of the same ground, [Class maps](CLASS_MAP.md) draws the library classes, [Objeck and native code](NATIVE_BOUNDARY.md) follows each call into C++, and every other page in `docs/` is listed in [README.md](README.md).

## The whole system

```mermaid
flowchart LR
    SRC[".obs source"] --> OBC["obc<br/>compiler"]
    LIBSRC["core/compiler/lib_src<br/>library sources"] --> OBC
    OBC --> OBE[".obe program"]
    OBC --> OBL[".obl library"]
    OBL -->|"read by the linker<br/>at compile time"| OBC
    OBE --> OBR["obr<br/>virtual machine"]
    OBL -.->|"not read at run time:<br/>the .obe embeds what it links"| OBR
    OBR --> INTERP["interpreter"]
    INTERP -->|"hot method"| JIT["JIT<br/>AMD64 or ARM64"]
    OBR --- GC["garbage collector"]
    OBR -->|"DllProxy"| NATIVE["native libraries<br/>lib/native/libobjk_*"]
    OBE --> OBD["obd debugger<br/>and DAP adapter"]
    OBC -.->|"front end only"| DIAGS["libobjk_diags"]
    DIAGS --> LSP["language server<br/>tools/lsp"]
    OBC --> OBI["obi REPL<br/>compiler and VM in one process"]
```

The statement "the `.obe` embeds what it links" is checked in [File formats](#file-formats). The dashed edges are the ones that are easy to get wrong: the VM never opens an `.obl`, and the language server and REPL do not run the `obc` executable, they link its sources.

## Directory map

| Path | What is there |
|---|---|
| `core/compiler/` | `obc`: scanner, parser, analyzer, intermediate emitter, optimizer, linker, file emitter. `lib_src/` holds the standard-library sources (`.obs`). `build_libs.sh` compiles them |
| `core/vm/` | `obr`: loader and verifier, interpreter, trap handlers (`common.cpp`), native-library API (`lib_api.h`). `arch/` is the collector, `arch/jit/` the two JITs |
| `core/shared/` | headers and code every executable includes: opcodes (`instrs.h`), the trap table (`trap_table.h`), the version header, byte streams and zlib (`sys.h`) |
| `core/lib/` | the shipped libraries: the committed `.obl` files, and one directory per native module (`sdl`, `onnx`, `opencv`, `odbc`, `diags` and others) |
| `core/debugger/`, `core/repl/` | `obd` (command line and DAP) and `obi` |
| `core/module/` | the compiler and VM packaged as one static library (`module.a`) that `obi` links |
| `core/utils/` | `obu` (updater), `obb` (application builder) and `obn` (the launcher it copies in), the Windows and macOS launcher apps |
| `core/release/` | solutions, deploy scripts, packaging, `runtime_deps.json`, `update_version.ps1` |
| `tools/` | `cicd/` (checks and release scripts), `lsp/` (language server and editor clients), `fuzz/`, `deps/`, `packaging/` |
| `programs/` | `regression/` (the suite), `tests/` (older tests and benchmarks), `examples/`, `deploy/` (the examples a release ships), `web-playground/` |
| `docs/` | documentation; `docs/web/` is the published site |
| `.github/workflows/` | CI, release, nightly and probe workflows |

## Compiler

**Purpose.** Turn `.obs` source into an executable (`.obe`) or a library (`.obl`).

**Where.** `core/compiler/`. The pipeline is written out in `Compile()` in `compiler.cpp`:

```mermaid
flowchart LR
    A["Parser<br/>scanner.cpp, parser.cpp"] --> B["ContextAnalyzer<br/>context.cpp"]
    B --> C["IntermediateEmitter<br/>intermediate.cpp"]
    C --> D["ItermediateOptimizer<br/>optimization.cpp"]
    D --> E["FileEmitter<br/>emit.cpp"]
    L["Linker<br/>linker.cpp"] -.->|"Linker::Load, called<br/>from Analyze"| B
```

| Stage | Output | Notes |
|---|---|---|
| Scanner and parser (`scanner.cpp`, `parser.cpp`, tree in `tree.h`) | a `ParsedProgram` | hand-written recursive descent. Nodes come from factories |
| Context analyzer (`context.cpp`, types in `types.cpp`) | the same tree, resolved and checked | types, generics, named and `ref` arguments, `?->`. The linker is loaded from here, so library classes are known before analysis starts |
| Linker (`linker.cpp`, `Library` and `Linker` in `linker.h`) | the library classes the program uses | reads each `.obl` named by `-lib`, plus `lang` and `gen_collect` unless `--strict` |
| Intermediate emitter (`intermediate.cpp`) | blocks of VM instructions per method | the opcodes are `core/shared/instrs.h`. The system intrinsics (below) are lowered here |
| Optimizer (`optimization.cpp`) | the same blocks, rewritten | `-opt s0` to `s3`, default `s3`. [optimization_pipeline.md](optimization_pipeline.md) lists the passes per level |
| File emitter (`emit.cpp`) | the `.obe` or `.obl` | zlib-compressed; the writer is `OutputStream` in `core/shared/sys.h` |

**Inputs and outputs.** In: `.obs` files (`-src`, comma-separated or `*.obs`), `.obl` libraries (`-lib`), options ([cli_options.md](cli_options.md)). Out: one `.obe` or `.obl`. Exit status: 0 success, 1 command-line or fatal error, 2 parse error, 3 analysis error (`compiler.cpp`).

**Three more builds of the same sources.** The Makefiles compile the compiler files with different defines:

| Build | Define | Product | Used for |
|---|---|---|---|
| `obc` | none | the compiler | everything |
| `sys_obc` (`make/Makefile.sys.*`) | `_SYSTEM` | the bootstrap compiler | `lang.obs` only: the intrinsic keywords exist only here |
| `compiler.a` (`make/Makefile.*.mod`) | `_MODULE` | a static library | `core/module/` and so `obi` |
| `libobjk_diags` (`core/lib/diags`) | `_DIAG_LIB` | scanner, parser, analyzer and tree only | the language server |

**Invariants and rules.**
- A new intrinsic or trap is one line in `core/shared/trap_table.h`, a handler in `common.cpp`, a library method, a regenerated `trap_signatures.h` and a test. Follow [ADDING_AN_INTRINSIC.md](ADDING_AN_INTRINSIC.md); `tools/cicd/check_trap_handlers.py` checks the sites it marks.
- Append to the trap table, `core/shared/trap_table.h` (`traps.h` generates `enum Traps` from it), never insert or delete: an entry's position (counting up from `LOAD_CLS_INST_ID = -4000`) is the wire id written into every `.obl` and `.obe`.
- The back end reports a fatal error by throwing `CompilerFatal`, caught in `Compile()`, so a host that embeds the compiler survives it (the language server and `obi` embed it). Do not add an `exit()` call.
- The linker checks that a library's toolchain version equals `VER_NUM`; do not hand-edit a library's header.

**Deeper.** [architecture.md](architecture.md) section 2; [optimization_pipeline.md](optimization_pipeline.md); [METHOD_GENERICS_DESIGN.md](METHOD_GENERICS_DESIGN.md), [NAMED_ARGUMENTS_DESIGN.md](NAMED_ARGUMENTS_DESIGN.md), [REFERENCE_PARAMETERS_DESIGN.md](REFERENCE_PARAMETERS_DESIGN.md), [ARRAY_LITERALS_DESIGN.md](ARRAY_LITERALS_DESIGN.md), [JAGGED_ARRAYS_DESIGN.md](JAGGED_ARRAYS_DESIGN.md) for individual features; [core/compiler/README.md](../core/compiler/README.md).

## File formats

| | `.obe` (program) | `.obl` (library) |
|---|---|---|
| Written by | `FileEmitter` via `IntermediateProgram::Write` (`emit.cpp`) | the same, with `-tar lib` |
| Read by | `Loader::LoadImage` (`core/vm/loader.cpp`) | `Library::LoadFile` in `linker.cpp` at compile time |
| On disk | `[uncompressed size: 4 bytes][zlib stream]`; an older raw zlib stream (first byte `0x78`) is still accepted | the same |
| First two integers | `VER_NUM`, then the magic `MAGIC_NUM_EXE` (`0xffc5`) | `VER_NUM`, then `MAGIC_NUM_LIB` (`0xffc4`) |
| Then | the string id, the float, bool, byte, int and char string tables, the start class and method, classes (methods, instructions), then the list of types with type arguments | the same tables, plus bundle names, aliases, enums, and each method's signature, parameter names and defaults |
| An enum record | none: a program carries no enums | the name with its bundle, the offset (8 bytes), the **kind** (one byte: 0 an `enum`, 1 a `consts` group), the item count, then each item's name and value (8 bytes) |
| A class record | the id, the name, the parent's id and name, the interface ids, virtual, debug (and then the file name), the class and instance sizes in bytes, then **the word of an instance that holds its type arguments** (4 bytes, -1 for none), **the count of type parameters** (4 bytes) and **one byte for each**: 0 invariant, 1 `out`, 2 `in`; then the class, instance and closure declarations and the methods | the same, with the interface names, interface and public flags and the type parameters' names after the interface ids |
| An instruction that makes, casts or tests an object (`NEW_OBJ_INST`, `OBJ_INST_CAST`, `OBJ_TYPE_OF`) | the class id, then **the type arguments it names**: the place of a type in the list after the classes plus one, 0 for none | `LIB_NEW_OBJ_INST`, `LIB_OBJ_INST_CAST`, `LIB_OBJ_TYPE_OF`: the class's name, then the type's text (`Cell<o.Dog,>`), empty for none |
| A method record begins | `id` (4 bytes), then five one-byte fields: virtual, has an and/or temporary, lambda, **function**, **MCP entry**; then the name, the return type, the parameter count, the frame size, the declarations and the instructions | `id`, the method type (4 bytes), then virtual, and/or (with what the temporary holds), lambda, native, function, **MCP entry**; then the same, plus the parameter names and defaults and the generic marks before the instructions |
| A declaration | its type, its name in a debug build, then for an object or an object array the class id (-1 not said; -2 a class not in the program; -16 and below a type of the list after the classes: a generic with its arguments, or a type parameter) and for a function value its function type; the return's class or function type follows the return type | the same, with the class's name, or the type's text, in place of the id |
| Debug data | per-instruction line numbers and the source file name, only when compiled with `--debug` | the same flag |

The magic numbers and `VER_NUM` are defined in `core/shared/version.in` and rendered into `core/shared/version.h` by `core/release/update_version.ps1`. Edit the template, not the header.

Two compatibility rules, both enforced by refusal with a message:
- **Version.** The loader and the linker accept a file only when its first integer equals `VER_NUM`, the release number with the dots removed (2026.10.3 is `2026103`). Any release invalidates every older `.obe` and `.obl`. Every committed `core/lib/*.obl` must therefore be rebuilt at a version bump; `tools/cicd/check_obl_versions.py` fails the Tools job when one is stale.
- **Magic.** A change to a file's layout, or to what a file means without a change to what it looks like, bumps the magic. Only the two current values are accepted (`MAGIC_NUM_EXE`, `MAGIC_NUM_LIB`), and only after the file's toolchain version equals this one exactly. A release never changes a layout without its version, so a file that has this version and another magic of ours (`IS_IMAGE_MAGIC`: every one since has been `0xffXX`) comes from another development build of the same version; `obr` ("File layout mismatch") and the linker ("its file layout is not the one this toolchain reads") name the file and both magics and say to recompile or rebuild. `core/shared/version.in` records what each value changed.

The two flags in bold are what `obr --mcp` chooses its entry by (`Loader::SelectMcpEntry`; [design/MCP_FIRST_CLASS.md](design/MCP_FIRST_CLASS.md), Stage 3): *function* says the method can be started without an instance, and *MCP entry* is set by the compiler on the one function it writes into a class with `@tool`, `@resource` or `@prompt` functions, and by nothing else. The linker copies both from a library's record into the program's. The loader refuses a value other than 0 or 1, a marked method that is not a function taking the argument array and returning Nil, and a second mark in one class. Nothing that runs a method reads either flag. Every Python reader of a record (`tools/fuzz/loader/obe_image.py` and the tests and generators built on it) takes the flags' count and order from `obe_image.METHOD_FLAGS`.

An enum record's *kind* is what tells a `consts` group from an `enum` when the linker reads a library back (`LibraryEnum::IsConsts`): a `match` on an enum takes its items as arms and needs no `other` when it names them all, one on a `consts` group takes numbers and always needs `other`. The linker refuses a value other than 0 or 1 ("is corrupt"). Until the byte existed it guessed from the offset and the items, and a `consts` group whose values were -1, 0, .. read back as `enum := -1`. `programs/regression/check_lib_enum_consts.py` compiles the same programs against a library and beside its source and holds the two to the same results and messages.

A library records what the compiler needs to link against it. A program records what the VM needs to run it, including the classes and methods it linked from libraries, which is why `obr` needs no `.obl`. (This is checked in `LoadImage`, which reads only the `.obe`; the only library files `obr` opens are the native shared libraries.)

**Do not.** Do not read an `.obe` as trusted input: see [SECURITY_MODEL.md](SECURITY_MODEL.md). Do not add a field without reading how the older magics are handled in `loader.cpp` and `linker.cpp`.

**Deeper.** [OTAB_FORMAT.md](OTAB_FORMAT.md) is a different format (the `.otab` table file of `Query.Structured`); [SECURITY_MODEL.md](SECURITY_MODEL.md) for what the loader checks.

## Virtual machine

**Purpose.** Run an `.obe`.

**Where.** `core/vm/`. `posix_main.cpp` and `win_main.cpp` parse options through the single parser in `vm_options.h`, then `Execute()` in `vm.cpp` builds a `Loader`, loads, and starts the interpreter.

```mermaid
flowchart TD
    FILE[".obe file"] --> DEC["Loader::DecodeImage<br/>inflate"]
    DEC --> LI["Loader::LoadImage<br/>version and magic, tables,<br/>classes, methods, instructions"]
    LI --> VER["Loader::Verify<br/>operands against the program"]
    VER --> INT["StackInterpreter::Execute<br/>core/vm/interpreter.cpp,<br/>handlers in dispatch.cpp"]
    INT -->|"TRAP"| TRAP["TrapProcessor::ProcessTrap<br/>core/vm/common.cpp"]
    INT -->|"method called<br/>10 times, or has a loop"| JIT["JIT compile<br/>arch/jit"]
    JIT -->|"native entry, call sites patched"| INT
    TRAP -->|"load library, call by name"| NAT["native library<br/>lib_api.h"]
    INT --- MM["MemoryManager<br/>arch/memory.cpp"]
    JIT --- MM
```

### Loader and verifier

`Loader::Load` returns false with a message instead of exiting (`LoadFailed` throws, `Load` catches), so the debugger, the REPL and the fuzz harness can survive a bad file. It checks structure (every read stays inside the buffer, counts are bounded by the bytes left, ids are in range, opcodes are known). `Loader::Verify` then relates operands to the program: jump targets, local and field offsets against frame and object sizes, class and method ids, trap ids. Since PR #1598 (2026-11-18) it also runs the reference-map builder (`arch/ref_map.h`) over every method and refuses one that pops an empty operand stack, joins two paths at different heights, or reads through a non-zero integer literal as an array or object. The full list, and what is still unchecked (the stack's height bound, trap pop counts, types), is in [SECURITY_MODEL.md](SECURITY_MODEL.md).

**Rule.** An `.obe` is native code with the privileges of `obr`. Do not describe `obr` as a sandbox; the playground isolates with a container.

### Type arguments of generic instances

A `Cell<Dog>` and a `Cell<Cat>` are instances of one class. Since `MAGIC_NUM_EXE` `0xffc5` each instance of a generic class has one more word, an Int the compiler declares last among the fields of the first generic class in a line of parents (`IntermediateEmitter::AddTypesSlot`; a program cannot name it, `#types`), and the class record says which word it is. It holds the id of a descriptor in the program's table (`arch/type_desc.h`, `StackProgram::GetTypeDescriptors`), 0 for "not known". `NEW_OBJ_INST`, `OBJ_INST_CAST` and `OBJ_TYPE_OF` name the type they make, cast to or test (`Cell<o.Dog,>`, or `Cell<o.$0,>` for the `Cell<T>` of the instance the method runs on); the loader parses each once (`Loader::ResolveTypeTerms`) and `NEW_OBJ_INST` writes the id into the new instance: the interpreter, the JIT's callback, and the AMD64 inline allocation. A cast or a type test that names a type compares it with the instance's in `MemoryManager::ValidObjectCast`, where every cast ends, each type parameter by its variance (`TypeDescTable::Fits`); it does so only for an instance of exactly the class the type names, and what is not known fits. [DESIGN_GENERIC_CAST_CHECK.md](DESIGN_GENERIC_CAST_CHECK.md) has the design and what is not checked.

**Rules.** Every read and write of the word goes through `StackClass::GetInstanceTypes` and `SetInstanceTypes`. An instance made by reflection, by the deserializer or by a native library has 0 there. A type the compiler writes must be the type the instance is made as or not known, never a type parameter's bound: a bound makes a valid cast fail (`Type::GetTermParameter`, `IntermediateEmitter::DeclaredObject`). The serializer skips the word in both directions, so serialized bytes are what they were. The verifier refuses code that reads or writes it, and the optimizer does not inline a method whose `NEW_OBJ_INST`, cast or type test names a type parameter of its class (it would run on the caller's instance).

### Interpreter and traps

A stack machine over the opcodes in `core/shared/instrs.h`. System services (files, sockets, time, threads, process, serialization) are **traps**: a `TRAP` instruction whose operand-stack id is a value of `enum Traps` (declared in `core/shared/trap_table.h`), handled by one big `switch` in `TrapProcessor::ProcessTrap`. A trap handler allocates without collecting and pops exactly the arguments its declaration says; leaving one on the stack shifted every frame above it (#1457).

**Rules.** The trap table is append-only (see Compiler). A trap that reads `frame->mem` cannot be compiled: it is on the JIT's rejection list (`HasFrameDependentTrap` in `jit_common.h`).

### Native libraries and the versioned ABI

`DllProxy->New("libobjk_x")` loads `<lib dir>/native/libobjk_x.dll|.so|.dylib` (`StackInterpreter::SharedLibraryLoad`); `CallFunction` finds an exported function by name and passes a `VMContext` (`core/vm/lib_api.h`) with the argument array. There is no signature checking: the name is the only link. `VMContext` only grows at the end. Since 2026.10.3 it carries `abi_version` and `struct_size`; a library must read fields appended after them through `APITools_HasField`.

Networking, TLS, HTTP/2, HTTP/3 and compression are **not** native libraries: they are traps built into `obr`. [NATIVE_BOUNDARY.md](NATIVE_BOUNDARY.md) draws both routes, library by library.

**Rules.** Never insert or reorder a `VMContext` field. A native library must not let an exception escape or call `exit()`. Everything a native library allocates lives in the old generation. A native library that stores an object it *received* (an argument, or a callback's result) into one it allocated must run the write barrier; `tools/cicd/check_native_write_barrier.py` scans for it.

**Deeper.** [native_interface.md](native_interface.md) is the whole contract.

### JIT

`core/vm/arch/jit/`: `jit_common.{h,cpp}` is the shared driver, `amd64/jit_amd_lp64.{h,cpp}` and `arm64/jit_arm_a64.{h,cpp}` the two code generators, `jit_frame_layout.h` the frame constants both generators and the collector share (with `static_assert`s).

A method is compiled on its call count reaching the threshold (default 10, `--jit=<n>` or `OBJECK_JIT_THRESHOLD`), or on its first call when it contains a loop. A pre-scan (`CanJitInstruction`, a whitelist) decides whether every opcode can be compiled; a method that cannot stays interpreted. `--jit=off` compiles nothing, including `native` methods. Compiled code reaches the interpreter, allocation and traps through a callback bridge, and compiled code calls compiled code directly through patched call sites and per-site inline caches.

**Rules.** After any point where compiled code can park or call back, `self` must be re-read from `frame->mem[0]`: a collection may have moved it. A frame's slot layout must be the same in the code generator and in the collector's frame walker, which is why they share `jit_frame_layout.h`. Bisect a suspected JIT bug with `--jit=off`, then `OBJECK_JIT_REPORT=1`.

**Deeper.** [core/vm/arch/jit/README.md](../core/vm/arch/jit/README.md) and its `amd64/` and `arm64/` pages; [JIT_CALLING_CONVENTION_DESIGN.md](JIT_CALLING_CONVENTION_DESIGN.md), [JIT_ENTRY_COMPILE_DESIGN.md](JIT_ENTRY_COMPILE_DESIGN.md), [JIT_LOOP_LOCALS_DESIGN.md](JIT_LOOP_LOCALS_DESIGN.md), [JIT_SELECT_TABLES_DESIGN.md](JIT_SELECT_TABLES_DESIGN.md), [TRY_IN_JIT_DESIGN.md](TRY_IN_JIT_DESIGN.md); [JIT_ARM64_HANDOFF_2026_09.md](JIT_ARM64_HANDOFF_2026_09.md) for what is open on ARM64.

### Garbage collector

`core/vm/arch/memory.{h,cpp}`. Generational, mark-and-sweep with promotion:

- Objects are bump-allocated in a **nursery** (a 128 MB reservation; `--nursery` lowers the limit). A **minor** collection promotes survivors to the **old generation** and resets the nursery. A **major** collection marks both generations and frees dead old objects. Arrays are allocated directly in the old generation.
- A **write barrier** (a remembered set) records old objects that point into the nursery. The interpreter, both JITs and the native API all emit it.
- Every collection runs **stop-the-world** and cooperative: other threads park at safepoints (the dispatch loop, allocation, blocking calls).
- **Roots.** Class statics, operand stacks, interpreter frames and compiled frames. The collector no longer guesses which words are references where it can know: reference maps (`arch/ref_map.h`) type the interpreter's operand stack, and compiled frames have typed spill slots (`TMP_REF_*` are scanned, `TMP_VAL_*` are not). Words no map types are still scanned conservatively (`OBJECK_GC_ROOTS=conservative` restores the old behaviour everywhere, as a negative control; `=audit` reports where maps and live stacks disagree).
- **Checkers.** `OBJECK_GC_VERIFY` runs the heap verifier (`arch/memory_verify.cpp`); `OBJECK_GC_VERIFY_INJECT` plants faults to prove it notices; `OBJECK_GC_TRACE`, `OBJECK_GC_STATS` print what happened.

**Status and limits.** All of the above is implemented and on by default; the generational collector has been enabled since v2026.6.3 (#574), the heap verifier since v2026.9.5, the typed roots since v2026.10.2 (interpreter) and v2026.10.3 (compiled frames, `Int[]` tag), per `git tag --contains`. It is stop-the-world with three parallel mark threads, so a major collection's pause grows with the old generation. It is conservative for operand-stack words the reference maps cannot type, so an integer equal to a live young object's address on such a stack can still retain or relocate it ([GC_ROOTS_DESIGN.md](GC_ROOTS_DESIGN.md), section 12). **How to check:** `OBJECK_GC_STATS=1 obr prog.obe` for what a run did; `OBJECK_GC_VERIFY=checkmark obr --nursery=64k prog.obe` for the invariants ([arch/README.md](../core/vm/arch/README.md)).

**Rules.** Any new collection entry point must replicate the stop-the-world protocol of `CollectMajor` and `CollectMinor`; a minor collection that ran beside live threads corrupted memory once. The object-layout walkers (mark, fixup, dirty scan, verifier) must agree on field widths. Counters must not reach stdout (differential runs compare stdout). A teardown crash means earlier heap corruption: look upstream.

**Deeper.** [core/vm/arch/README.md](../core/vm/arch/README.md); [GC_ROOTS_DESIGN.md](GC_ROOTS_DESIGN.md) for the root model and what is left.

## Standard libraries

**Purpose.** The class library: collections, I/O, networking, JSON and XML, machine learning, graphics, and bindings to native code.

**Where.** Sources are `core/compiler/lib_src/*.obs`. `core/compiler/build_libs.sh` is the one list of how they group into libraries (several source files can make one `.obl`, for example `ml_*.obs` into `ml.obl`) and in what dependency order. `lang.obl` is the exception: it is built by `sys_obc` because only that compiler accepts the intrinsic keywords. The results are committed in `core/lib/*.obl` and copied, not rebuilt, by the deploy scripts. Native modules live in `core/lib/<name>/`, and ship as `lib/native/libobjk_*`.

**Inputs and outputs.** A program names what it uses with `-lib` (`lang` and `gen_collect` are implicit); `@std`, `@web`, `@data`, `@ml`, `@ai`, `@vision` and `@game` expand from `lib/configobjk.ini`.

**Rules.**
- A new library is added in `build_libs.sh` and in the doc-build lists that `tools/cicd/check_doc_lists.py` verifies against `lib_src`.
- Doc comments are `#~ ... ~#` immediately before a class, method, function, enum or constructor; `code_doc` builds the API reference from them, and `tools/cicd/check_doc_fences.py` guards the code-fence rule. `tools/cicd/doc_coverage.py` measures which public members have one.
- `.obl` files are tied to the toolchain version (see File formats); a source change that must reach users means rebuilding and committing the `.obl`.
- Report failure the way the library you are editing does, until [ERROR_CONVENTIONS.md](ERROR_CONVENTIONS.md) (a proposal) is adopted.

**Deeper.** [core/lib/README.md](../core/lib/README.md); [COLLECTIONS_GUIDE.md](COLLECTIONS_GUIDE.md); [AI.md](AI.md), [MODELS.md](MODELS.md), [QUERY_DESIGN.md](QUERY_DESIGN.md), [opengl.md](opengl.md).

### AI and local model layers

| Layer | Source | Library | Reaches the model by |
|---|---|---|---|
| Provider API: requests, replies, streaming, logs | `lib_src/ai_api.obs` | `ai_api` | HTTP (`net`) |
| Agents and tools | `lib_src/agent.obs`, `mcp_agent.obs` | `agent`, `mcp_agent` | the provider API |
| Retrieval | `lib_src/rag.obs`, `rag_adapters.obs` | `rag`, `rag_adapters` | the provider API and local models |
| Local models: text, embeddings, vision | `lib_src/local_models_*.obs` | `local_models` | `onnx`, then `libobjk_onnx` |
| ONNX sessions and tensors | `lib_src/onnx.obs`, `models.obs` | `onnx`, `models` | `libobjk_onnx` |
| Model downloads and cache | `lib_src/ai_hub.obs` | `ai_hub` | HTTP (`net`) |

The dependency order is the one in `build_libs.sh`. The classes are drawn in [CLASS_MAP.md](CLASS_MAP.md). Speech is designed and not built ([DESIGN_SPEECH.md](DESIGN_SPEECH.md)).

## Tools

| Tool | Source | What it does | Deeper |
|---|---|---|---|
| `obc` | `core/compiler/` | compile | [cli_options.md](cli_options.md) |
| `obr` | `core/vm/` | run an `.obe` | [cli_options.md](cli_options.md) |
| `obd` | `core/debugger/` | command-line debugger; `--dap` is a Debug Adapter Protocol server for editors. Built from the VM sources with `-D_DEBUGGER`, so it has its own interpreter build and no JIT | [core/debugger/README.md](../core/debugger/README.md) |
| `obi` | `core/repl/` | REPL and a small full-screen editor. Links `core/module/module.a`, so it compiles and runs in one process. It re-runs the whole buffer on every entry | [core/repl/README.md](../core/repl/README.md) |
| `obu` | `core/utils/updater/` | `check`, `update`, `rollback`, `verify`. Verifies a signature before trusting the manifest | [UPDATER_DESIGN.md](UPDATER_DESIGN.md), [release_integrity.md](release_integrity.md) |
| `obb`, `obn` | `core/utils/launcher/` | `obb` builds a self-contained application directory from an `.obe` and a toolchain directory; `obn` is the launcher it copies in, which starts `runtime/bin/obr` on `app/app.obe` | |
| Language server | `tools/lsp/server/` (Objeck) | LSP over stdio; analysis through `libobjk_diags`; editor clients in `tools/lsp/clients/` | [tools/lsp/README.md](../tools/lsp/README.md), [INCREMENTAL_ANALYSIS_DESIGN.md](INCREMENTAL_ANALYSIS_DESIGN.md), [editors.md](editors.md) |
| `code_doc` | `core/lib/code_doc/` (Objeck) | builds the API reference from doc comments; the release ships it as `api.zip` | `core/release/code_doc64.in` |

## Build and release

**Build.** Windows builds with MSBuild on `core/release/objeck.sln`; Linux and macOS with the Makefiles under each component's `make/` directory (`core/vm/make/Makefile.amd64` and so on) or the Xcode projects. The QUIC and mbedTLS dependencies are built by `tools/deps/`. `core/release/deploy_windows.cmd`, `deploy_posix.sh` and `deploy_macos_arm64.sh` assemble a deploy tree (`core/release/deploy-x64`, `deploy`, ...) with `bin/`, `lib/` and `lib/native/`; the regression runners use that tree. [core/readme.md](../core/readme.md) has the per-platform steps.

**Version.** `core/release/update_version.ps1` holds the release number and renders every file that carries it from a `.in` template, including `core/shared/version.h`. Edit the `.in`, never the output; `tools/cicd/check_version_templates.py` fails when a generated file does not match its template. A bump must also rebuild and commit every `.obl`.

**Workflows** (`.github/workflows/`):

| Workflow | Runs | Purpose |
|---|---|---|
| `ci-build.yml` | every push and pull request to master | builds and tests the five platforms (windows-x64, windows-arm64, linux-x64, linux-arm64, macos-arm64), then the `Tools` job: the build-free checks, the language server and the editor extension |
| `libs.yml`, `ci-windows.yml` | called by other workflows | build every `.obl` once for all jobs; build and test the two Windows legs |
| `portable-linux.yml` | pull requests that touch what a Linux release links | builds the portable release and runs it on each distribution it supports ([design/PORTABLE_LINUX.md](design/PORTABLE_LINUX.md)) |
| `soak.yml` | on dispatch | the long mixed-load release soak |
| `nightly-hardening.yml` | daily 07:23 UTC, and on dispatch | the long checks CI cannot afford per push, run on the binaries CI built |
| `release-build.yml`, `release-publish.yml` | a `v*.*.*` tag | build, sign (macOS) and publish; Windows installers are signed afterwards by hand. [release_process.md](release_process.md) |
| `release-deb.yml`, `resign-manifest.yml`, `verify-platforms.yml`, `verify-signing-credentials.yml` | after publish, or on dispatch | `.deb` packages, re-signing `SHA256SUMS`, the cloud form of the release gate, a signing-secret check |
| `perf-gate.yml`, `benchmark.yml`, `stress-probe.yml` | dispatch or `probe/**` branches | performance and flake measurement; the perf gate is report-only |
| `codeql.yml`, `secret-scan.yml`, `playground-tests.yml`, `tests-manifest.yml`, `jekyll-gh-pages.yml`, `release-drafter.yml`, `release-stats.yml` | various | static analysis, secret scan, playground backend tests, the generated `TESTS.md`, the published site, release notes draft, download counts |

**Rules.** Do not commit `programs/regression/TESTS.md`: `tests-manifest.yml` regenerates it on master. A release dispatch of `release-build.yml` from master publishes. A check that can only return one answer proves nothing: give a gate a negative control (see the `--test` options in `tools/cicd/`).

**Deeper.** [CI_CD.md](CI_CD.md), [release_process.md](release_process.md), [release_integrity.md](release_integrity.md), [third_party_dependencies.md](third_party_dependencies.md), [tools/cicd/README.md](../tools/cicd/README.md).

## Testing

| Layer | Where | What it catches |
|---|---|---|
| Regression suite | `programs/regression/` (see `TESTS.md` for the current count), `run_regression.sh` and `.cmd` | language, library and compiler behaviour, including `bad_*` programs that must be rejected. Run again with `OBJECK_JIT_THRESHOLD=1` |
| VM flag, loader and GC-fixture tests | `programs/regression/run_vm_flag_tests.py` | `obr` options, interpreter and JIT equivalence, loader refusals, GC address fixtures |
| Debugger and DAP | `run_debugger_tests.*`, `run_dap_tests.py` | `obd` and the adapter |
| Differential | `programs/regression/run_differential.py` | the same program must print the same output at `-opt s0` and `s3`, JIT off and forced on |
| Build-free checks | `tools/cicd/check_*.py`, run by `tools/cicd/local_ci.py` and the `Tools` job | drift between things that must agree by hand: trap sites, library lists, versions, templates, doc links |
| Language server | `tools/lsp/tests/run_lsp_tests.py` | diagnostics, completion, actions |
| Fuzz | `tools/fuzz/` (program generator, EMI mutation) and `tools/fuzz/loader/` (libFuzzer on `Loader::Load`) | miscompiles, VM crashes, loader robustness |
| Nightly | `nightly-hardening.yml` | the differential run, the fuzzer, the suite under the heap verifier, GC stress in both JIT modes; `tools/cicd/nightly_triage.py` sorts failures into infrastructure, known and new |
| Performance | `programs/tests/clbg`, `programs/tests/perf`, `perf-results/`, `perf-gate.yml` | regressions against Java and LuaJIT ratios (report-only today) |
| Local CI | `tools/cicd/local_ci.py` (seconds), `local_linux.sh` and `local_docker.sh` (a clean Linux build of the committed tree) | the cloud run, before the push |

A test fails by its exit code. A test that prints `FAIL` and returns normally is scored a pass, which `tools/cicd/check_test_exit_codes.py` exists to prevent. A reduced test gets a reason line: `# JIT_DISABLE`, `# VERIFY_SKIP` and `# GC_STRESS_SKIP` each need a following `# reason:`.

**Deeper.** [programs/TESTING.md](../programs/TESTING.md), [programs/regression/README.md](../programs/regression/README.md), [tools/fuzz/README.md](../tools/fuzz/README.md), [PLAN_2026_10_0_HARDENING.md](PLAN_2026_10_0_HARDENING.md).

## Facts that must agree by hand

The recurring defects in this project come from facts kept in several places. Each row names the places and the check that guards them; a row with no check is a known risk.

| Fact | Kept in | Guard |
|---|---|---|
| A trap or intrinsic | `trap_table.h`, `common.cpp`, the `lib_src` method, `trap_signatures.h` (generated) | `check_trap_handlers.py`, `gen_trap_signatures.py --check` |
| The release version | `update_version.ps1` and every file it renders; every `.obl` | `check_version_templates.py`, `check_obl_versions.py` |
| The library list | `build_libs.sh`; five doc-build lists | `check_doc_lists.py` |
| JIT frame layout | `jit_frame_layout.h`, both code generators, the collector's frame walkers | `static_assert`s in the header; the root audit (`OBJECK_GC_ROOTS=audit`) |
| Object layout | mark, fixup, dirty scan, heap verifier; `obd`'s `obj_layout.h` | the verifier; no single guard for `obd` |
| Native API layout | `lib_api.h` (compiled into every library) | `abi_version` and `struct_size`, checked by a VM flag test |
| Documentation counts and names | prose in many pages | none; `check_doc_links.py` covers links only |
