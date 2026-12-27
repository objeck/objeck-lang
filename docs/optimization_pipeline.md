# Objeck Optimization Pipeline

> How Objeck optimizes code across three tiers: the **compiler** (ahead-of-time),
> the **VM interpreter** (baseline), and the **JIT** backends (hot-method tier-2).

**Status:** implemented as described. The compiler passes are in `core/compiler/optimization.cpp`; the JIT thresholds in `core/vm/arch/jit/jit_common.h`. Nothing here is planned-only except where a row says "not yet".

Optimization in Objeck is not a single stage — it is split across three layers,
each working on a different representation and at a different point in time.

```mermaid
flowchart TD
    SRC[".obs source"] --> SCAN["Scanner → Parser → ContextAnalyzer<br/>(typecheck, symbol resolution)"]
    SCAN --> EMIT["IntermediateEmitter<br/>→ IntermediateBlock IR (basic blocks)"]

    %% ============ COMPILER (AOT) ============
    subgraph COMPILER["① COMPILER  obc   —  ItermediateOptimizer (-opt sN, per method)"]
        direction TB
        EMIT --> S0
        S0["<b>s0 / always</b><br/>CleanJumps · RemoveUselessInstructions"]
        S0 --> S1["<b>s1+</b>  DeadBlockElimination · TailCallOpt<br/>InlineSettersGetters · ConstantProp · DeadStore<br/>FoldIntConstants · FoldFloatConstants"]
        S1 --> S2["<b>s2+</b>  CSE · LICM<br/>StrengthReduction · DeadCodeElim"]
        S2 --> S3["<b>s3</b>  InstructionReplacement · PeepholeOptimize<br/>InlineMethod (non-lib, after the rest) · each pass runs once"]
    end

    S3 --> FE["FileEmitter → Linker<br/>(bytecode written to .obe, zlib-compressed)"]
    FE --> OBE[".obe bytecode"]

    %% ============ VM TIER-1 ============
    OBE --> LOAD["Loader::Load — decompress + ReadStatement parse<br/>→ StackProgram + constant pools"]
    subgraph VM["② VM  obr   —  Tier-1 interpreter (baseline)"]
        direction TB
        LOAD --> EXEC["StackInterpreter::Execute()<br/>hot opcodes inlined · cold via dispatch table"]
        EXEC --> CALL{"MTHD_CALL<br/>operand3?"}
        CALL -->|"native kw"| FORCE["force JIT on first call"]
        CALL -->|"= 0 (untried)"| COUNT["CheckAutoJit():<br/>callee has a loop? compile now<br/>else ++callCount; reached threshold?<br/>(10, or OBJECK_JIT_THRESHOLD)"]
        CALL -->|"< 0 (failed)"| INTERP["interpret forever"]
        COUNT -->|"not yet"| EXEC
    end

    %% ============ JIT TIER-2 ============
    FORCE --> TRY
    COUNT -->|"loop, or threshold hit"| TRY["JitCompiler::TryAutoJitCompile()"]
    subgraph JIT["③ JIT  tier-2   —  JitAmd64 / JitArm64 backend"]
        direction TB
        TRY --> SCANV{"Pre-scan validation"}
        SCANV -->|"CanJitInstruction whitelist, both backends<br/>(try regions, frame-dependent traps rejected)"| OK
        SCANV -->|"unsupported instr"| FAIL["return false → operand3 = -1"]
        OK["accepted"] --> GEN["Codegen + opts:<br/>constant folding (ProcessIntFold)<br/>local register caching · register alloc<br/>magic-number division · select jump tables<br/>loop locals in registers (AMD64)<br/>native JIT→JIT calls + inline caches"]
        GEN --> PATCH["PatchCallSites():<br/>MTHD_CALL → MTHD_CALL_JIT, DYN_MTHD_CALL → DYN_MTHD_CALL_JIT<br/>(zero-branch dispatch); operand3 = 1"]
    end

    PATCH --> JITRUN["subsequent calls run native JIT code"]
    FAIL --> INTERP
    FORCE -.->|"validation fails"| INTERP

    classDef comp fill:#e3f2fd,stroke:#1565c0;
    classDef vm fill:#fff3e0,stroke:#e65100;
    classDef jit fill:#e8f5e9,stroke:#2e7d32;
    class S0,S1,S2,S3,EMIT comp;
    class EXEC,CALL,COUNT,INTERP,FORCE vm;
    class SCANV,OK,GEN,PATCH,FAIL,JITRUN jit;
```

## How the three tiers divide the work

| Layer | When | Optimizes on | Key idea |
|-------|------|-------------|----------|
| **① Compiler (`obc`)** | Ahead-of-time, once | `IntermediateBlock` IR, per method, gated by `-opt s0..s3` | Classic basic-block passes, each run **once** per method (`num_iterations = 1`). `s3` adds instruction replacement, peephole and method inlining. A `-tar lib` build stops early, but the program build that links the library does not (below). |
| **② VM interpreter** | Every run; all code starts here | `StackInstr` bytecode | Baseline tier. ~30 hot opcodes inlined in `Execute()`; the rest go through a dispatch table. Counts calls per method. |
| **③ JIT (tier-2)** | A method with a loop on its **first call** (a thread's `Run` on entry); any other after **10 calls**; `native` immediately | One method's bytecode → machine code | Validates first (each backend's `CanJitInstruction` **whitelist**), then does its *own* opt pass: constant folding, register caching, magic-number division, `select` jump tables, loop locals in registers (AMD64), native JIT→JIT calls. It does not inline methods. |

## Two details worth knowing

- **The `operand3` field is the hinge between tiers 2 and 3.** `0` = not yet attempted,
  `> 0` = JIT'd (the call site is rewritten to `MTHD_CALL_JIT` for zero-branch dispatch),
  `< 0` = JIT rejected, interpret forever. A method that fails validation is never retried.
- **Constant folding happens in both the compiler and the JIT.** The compiler folds in the
  IR (`FoldIntConstants`); the JIT folds again at codegen (`ProcessIntFold`), because `s3`
  inlining runs after the compiler's folding and can expose *new* constant operands it never
  saw, and a library's code is folded when a program links it rather than when the
  library itself was built (below).

## What the JIT adds

The docs in the last column, all under `docs/`, record what was built and what it measured.

| Optimization | AMD64 | ARM64 | Design |
|---|---|---|---|
| Division by a constant becomes a multiply by a magic number (`EmitMagicDivision`, F2b); AMD64 turns a power of two into a biased shift | yes | yes | `JIT_CODEGEN_ASSESSMENT_2026_09.md` |
| Loop locals in registers (F3): the hottest `Int`/`Char` locals of each loop in `R13`-`R15`, and `Float` locals in `XMM6`-`XMM9` on Windows | yes | not yet | `JIT_LOOP_LOCALS_DESIGN.md` |
| A dense `select` becomes a jump table (F8) | yes | yes | `JIT_SELECT_TABLES_DESIGN.md` |
| A compiled caller enters a compiled callee's native entry directly, with inline caches at `virtual` and func-ref sites (F7); the C++ bridge is the slow path | yes | yes | `JIT_CALLING_CONVENTION_DESIGN.md` |
| A method with a loop compiles on its first call or entry, not its tenth | yes | yes | `JIT_ENTRY_COMPILE_DESIGN.md` |
| Method inlining | no: the unused `ProcessInlineMethod` was deleted in GC roots phase 5 (#1511); the compiler's `s3` pass inlines | no | |

## The optimization levels (`-opt`)

| Level | Adds (cumulative) |
|-------|-------------------|
| `s0` | `CleanJumps`, `RemoveUselessInstructions` (always run) |
| `s1` | `DeadBlockElimination`, `TailCallOpt`, getter/setter inlining, constant propagation, dead-store removal, int/float constant folding |
| `s2` | common-subexpression elimination (CSE), loop-invariant code motion (LICM), strength reduction, dead-code elimination |
| `s3` | instruction replacement, peephole optimization, method inlining (after every other pass has run on the class's methods) |

Three more things are keyed on the level or the build kind, not listed above:

- `--debug` (`-D`) forces level 0 whatever `-opt` says (the constructor of `ItermediateOptimizer`), so a debug build is `s0`.
- After the per-method passes, `Optimize()` runs two whole-program walks: `CleanLabelsLocation` at `s2` and above (library classes included), and `JumpToLocation` (rewrites jump targets to instruction offsets) on every non-library build at every level, `s0` included.
- The default is `s3`, and an `-opt` value other than `s0`..`s3` is rejected by the option parser; the optimizer itself treats anything that is not `s0`..`s2` as `s3`.

### The control-flow graph (`core/compiler/cfg.h`) and LICM

A method's code is one flat instruction list, so most passes guess control flow for
themselves and reset their state at every label and jump. `Cfg` is the one description of
it: basic blocks, edges, dominators (Cooper-Harvey-Kennedy), natural loops with their
preheaders, and a liveness query for local slots. It is pure analysis -- a pass that edits
the list builds a new `Cfg` -- and it reads labels as the optimizer sees them, before
`JumpToLocation`.

- Leaders are the first instruction, every `LBL`, and the instruction after a `JMP`,
  `RTRN`, `TRY_START`, `TRY_END` or a `JMP_TABLE` with its slots. A `JMP_TABLE` has an edge to
  every slot and to its default.
- A `TRY_START`..`TRY_END` region's handler is an edge from **every** block of the region
  (a trap can leave anywhere in it), found by walking the edges, not the layout: a `return`,
  `break` or `continue` inside a region closes it with a `TRY_END` of its own.
- A handler's live-in counts as live through the whole region, so a store that a handler
  could observe is never treated as dead or movable.
- `OBJECK_CFG_VERIFY=1 obc ...` builds the graph of every method the optimizer sees, before
  and after its passes, and checks the invariants (`Cfg::Verify`: blocks cover every
  instruction once, edges leave a block's end and arrive at a leader, the dominator tree
  agrees with an independent dataflow computation, every loop header dominates its
  latches); the summary goes to stderr. `make cfg_test && ./cfg_test` (in `core/compiler`,
  amd64 makefile) runs the hand-built cases.

`LICM` (s2+) finds loops from the graph (so a `do`/`while`, whose back edge is a conditional
jump, and a loop with a `continue` count) and moves a store `t := <expr>` of local loads,
literals and non-trapping arithmetic to the loop's preheader when its operands are not
written in the loop, it is the only store to `t` there, `t` is **not live at the loop
header**, and no handler reachable from the loop reads `t`. That one liveness test replaces
the old pass's list of special cases (a read before the store, an `if` or `continue` around
it, a zero-trip loop, a read after the loop). `arr->Size()` of an array the loop never
reassigns is cached only when it is read at the top of the loop's header, ahead of anything
the loop could do first, because a Nil array traps there.

### What `-tar lib` does and does not skip

A **library build** stops after `DeadBlockElimination` (`is_lib` in the early return of
`OptimizeMethod`), and skips `InlineMethod` and `JumpToLocation` in `Optimize()`. So the
committed `.obl` files hold bytecode that has seen only jump cleanup, useless-instruction
removal and dead-block elimination.

That is a **deferral, not a skip**. When a program links a library, `EmitLibraries`
materialises every *called* library class out of its `.obl` and into the program's IR as
an ordinary `IntermediateClass`, and `Optimize()` then walks `program->GetClasses()`
without filtering. Library methods therefore go through the full pass list along with the
program's own — at the **program's** `-opt` level, not the level the library was built at.
Compiling one program at `s0` versus `s1` rewrites 27 `lang.obl` methods; at `s3`,
`System.String:ToUpper` gets a `MTHD_CALL` inlined and its frame grows 24 to 40 bytes.

One class of pass genuinely cannot run on library code: instructions reloaded from a
`.obl` carry `statement = nullptr`, and the statement-sensitive passes test for it
(`DeadStore` checks `instr->GetStatement()` outright), so those fire only while the
front-end context still exists — that is, on the code being compiled from source.

Measured: building every shipped library with the `is_lib` early return removed leaves
277 of 282 regression programs and all 18 CLBG/perf benchmarks compiling to byte-identical
`.obe` images. See #899.

## How to check

- Compare bytecode at two levels: `obc -src t.obs -dest t.obe -opt s0 -asm` versus `-opt s3 -asm` (`-asm` writes the post-optimization instruction listing to `t.obm` beside the output, `FileEmitter` in `emit.h`; see [cli_options.md](cli_options.md)).
- See what the JIT did: `OBJECK_JIT_REPORT=1 obr t.obe` names every method it compiles and every one it hands back, with the reason.
- Interpreter only, for a differential run: `obr --jit=off t.obe`; eager JIT: `obr --jit=1 t.obe`.
- The "byte-identical `.obe`" and "27 methods" figures above come from the #899 investigation (commit `13d1f37f9f`); the repo does not carry a script that regenerates them, so treat them as reported, not re-checked here.

## Tunables (environment variables)

| Variable | Effect |
|----------|--------|
| `OBJECK_JIT_THRESHOLD=N` | Call count before a method is auto-JIT'd (default `10`). At `10` or below, a method with a loop is compiled on its first call instead. `--jit=<calls>` does the same and wins |
| `OBJECK_JIT_DISABLE=1` | Disable auto-JIT entirely, **including** `native` methods, which are interpreted too (`TryAutoJitCompile` refuses every compile when the threshold is the disabled sentinel, `jit_common.cpp`); `--jit=off` does the same |
| `OBJECK_JIT_REPORT=1` | Name every method the JIT compiles, and every one it hands back to the interpreter with the reason |
| `OBJECK_JIT_PIN_MAX=n`, `OBJECK_JIT_PIN_SKIP=<substring>` | AMD64: cap the loop locals pinned per loop (`0` turns pinning off), or exempt matching methods |
| `OBJECK_JIT_ALLOC_REG=0` | AMD64: the inline allocator returns a new object's pointer through the operand stack, as before v2026.11.4, instead of in a register ([JIT_OPERAND_STACK_DESIGN.md](JIT_OPERAND_STACK_DESIGN.md)) |
| `OBJECK_JIT_OPEN_TYPE_CACHE=0` | AMD64: a `new` of a generic class whose type names a type parameter of the method's class (`Node->New(v)<T>` in a `Node<T>`) calls into the VM every time for the type, instead of reading the cached answer and allocating inline ([DESIGN_GENERIC_CAST_CHECK.md](DESIGN_GENERIC_CAST_CHECK.md)) |

## Source map

| Stage | File(s) |
|-------|---------|
| Compiler optimizer | `core/compiler/optimization.{h,cpp}` (`ItermediateOptimizer`) |
| IR + emitter | `core/compiler/intermediate.{h,cpp}`, `core/compiler/emit.{h,cpp}` |
| Bytecode loader | `core/vm/loader.cpp` |
| Interpreter | `core/vm/interpreter.cpp` (`StackInterpreter::Execute`, `CheckAutoJit`) |
| JIT common / threshold | `core/vm/arch/jit/jit_common.{h,cpp}` |
| AMD64 JIT | `core/vm/arch/jit/amd64/jit_amd_lp64.cpp` |
| ARM64 JIT | `core/vm/arch/jit/arm64/jit_arm_a64.cpp` |
