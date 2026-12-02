# Adding an intrinsic (a new trap)

An *intrinsic* is a bare keyword that only the library sources may use, such as
`THREAD_IS_ALIVE;` in `core/compiler/lib_src/lang.obs`. The compiler lowers it to a
`TRAP` instruction whose operand-stack id names a C++ handler in the VM. This is how
`Runtime->GetProcessId()`, `Base->GetInstanceID()` and most of the system library reach
the operating system. A user program cannot write one: the keywords exist only in the
bootstrap compiler, `sys_obc`, which is built with `-D_SYSTEM` and compiles `lang.obs`.

A trap is **declared once**, as one line of the trap table, `core/shared/trap_table.h`, and
**implemented once**, as a `case` in the VM. The enum, the scanner keyword, the parser case,
the compiler's code for the call and the loader's id range are all generated from that line
at compile time (an X-macro list; no generator and no build step); there is nothing to copy
between files. `python3 tools/cicd/check_trap_handlers.py` checks what is left (CI runs it in
the `tools` job and `tools/cicd/local_ci.py` runs it on your machine in under a second).

**Status:** the procedure is the one in use, and the throwaway trap in the worked example at the
end was built and run with it. `python3 tools/cicd/check_trap_handlers.py` passes (273 traps, 270
handled by `ProcessTrap`, 3 allowlisted; 319 intrinsics, 240 of them emitted from a table shape).

## The steps

| # | File | What to do |
|---|------|------------|
| 1 | `core/shared/trap_table.h` | **append** one `OBJK_TRAP(NAME, PARSED, RTRN, "Si")` line at the end **[checked]** |
| 2 | `core/vm/common.cpp` | a `case NAME:` in `TrapProcessor::ProcessTrap`, with the handler **[checked]** |
| 3 | `core/compiler/lib_src/lang.obs` (or another `lib_src` file) | the library method whose body is the bare keyword, with a doc comment |
| 4 | `core/lib/lang.obl` (or the other `.obl` you changed) | rebuild and commit it |
| 5 | `core/shared/trap_signatures.h` | regenerate: the loader's row for the trap **[checked]** |
| 6 | `programs/regression/` | a test that calls the new method |

Only if the handler reads the interpreter's frame or instruction pointer: also add the trap to
`HasFrameDependentTrap()` in `core/vm/arch/jit/jit_common.h` (see step 2).

### 1. The table entry

```
OBJK_TRAP(GC_TEST_ADDRESS, PARSED, RTRN, "i")
```

The line says everything the compiler needs, and its **position is the wire id**: the first
entry is `-4000` and each next one is one more. That id is written into every compiled `.obl`
and `.obe`, so **only ever append** at the end of the file (before the closing `#undef` lines, with
a comment naming the method), and never delete, reorder or insert one. `check_trap_handlers.py`
fails if you do: `tools/cicd/trap_ids_pinned.txt` lists the order the last release shipped and
the table must begin with exactly those names. (After a release, `check_trap_handlers.py --pin`
adds the new ones.) The two dead entries `LOAD_CLS_BY_NAME` and `FILE_LOGGER_DIR` are still
there for that reason.

The columns, which the header of the table also explains:

* **kw**: `PARSED` for an ordinary intrinsic: it gets a scanner token and `ident_map` entry
  (`Scanner::LoadKeywords`), and a `case NAME:` in `Parser::ParseStatement` that builds the
  `SystemStatement` for the same name. `SCANNED` is a keyword without a parser case, so no
  program can reach it (`SOCK_TCP_SSL_SRV_CERT`; it needs a reason in `NOT_PARSED_INTRINSICS`).
  `HIDDEN` is not a keyword at all (the compiler writes the id itself).
* **emit** and **shape**: what `IntermediateEmitter::EmitSystemDirective` writes for the call.
  The shape is fixed: push each argument, then the trap id, then `TRAP, n` or `TRAP_RTRN, n`,
  where `n` counts the values pushed **including the id** (a trap with one argument is `2L`). The
  shape string lists the pushed words in order: `S` is the method's instance (`LOAD_INST_MEM`,
  for `@self` in an instance method), `i` the next Int or object parameter (`LOAD_INT_VAR n,
  LOCL`) and `f` the next Float parameter (`LOAD_FLOAT_VAR n, LOCL`); `n` counts the `i` and `f`
  words from 0, in the order the handler pops them in reverse. `"Si"` is the instance and one
  parameter; `"fi"` is a Float and then an Int. `RTRN` writes `TRAP_RTRN` (the handler pushes a
  result word: use it for any trap that returns a value); `TRAP` writes `TRAP` (it pushes
  nothing). The JIT and the reference-map verifier (`core/vm/arch/ref_map.h`) model a plain
  `TRAP` as pushing nothing, so a value-returning trap written as `TRAP` is only safe as the last
  thing a method does before its return. Several older traps do exactly that; for a new one use
  `RTRN`.
* A trap whose arguments are not a plain list of the method's parameters (it loads a field, a
  constant, builds an array, or branches on `is_lib`: `HTTP2_REQUEST`, `SERL_INT` and 22 more
  today) is `CUSTOM`: leave the shape `""` and write a `case instructions::NAME:` in
  `EmitSystemDirective`, as before. A shaped trap must not also have one (the hand-written case
  would win; the check fails).

### 2. The VM handler

`ProcessTrap` pops the id, then switches on it. It has **no `default:`**: an id with no
case falls out of the switch and returns false, `Handle_TRAP` (`core/vm/dispatch.cpp`)
unwinds the stack and the process exits with status 1. The handler is either the body of the
`case` or a call to a `TrapProcessor` method (declared in `core/vm/common.h`); it pops its
arguments in reverse order of pushing and pushes the result. Remember:

* anything that reads or writes the interpreter's `frame`, or the instruction pointer
  `inst`, is a *frame-dependent* trap. Compiled code calls `ProcessTrap` with
  `frame == nullptr`, so such a trap must be listed in `HasFrameDependentTrap()` in
  `core/vm/arch/jit/jit_common.h`, which keeps the method out of the JIT;
* a handler that holds an object across an allocation or a blocking call must keep it
  reachable for the collector (see `StdInString` in `common.cpp` for the pattern) and an
  object stored into another object needs the write barrier (`docs/native_interface.md`);
* the handler is shared by the interpreter and by JIT-compiled code, so test both
  (`OBJECK_JIT_THRESHOLD=1`, which the Linux CI leg also runs).

`GC_TEST_ADDRESS` is deliberately inert unless `OBJECK_GC_TEST_HOOKS=1`; its `static
const bool hooks` reads the variable once. A test-only trap should be gated like this
so ordinary programs cannot reach it.

### 3. The library method

The method body is nothing but the keyword, with a trailing semicolon:
`function : TestAddressOf(o : Base) ~ Int { GC_TEST_ADDRESS; }`. Give it a doc
comment (`#~ ... ~#`, ending any code fence it opens: `check_doc_fences.py` enforces
that). A new public method also changes the editor API index; `tools/cicd/check_api_index.py`
(run by CI against a built tree) fails when `tools/lsp/server/objk_apis.json` is stale,
so regenerate it with `tools/lsp/server/doc_json/gen_json.sh`.

### 4. Rebuild `lang.obl` and commit it

The library is compiled by `sys_obc`. On Windows `core/compiler/build_lang_windows.cmd` builds it
(the Release-Sys configuration); on Linux or macOS:

```
cd core/compiler && ./update_version.sh        # sys_obc, then lang.obl, then every other .obl
```

`core/lib/*.obl` are **tracked** and are copied, not rebuilt, into deploy trees. The
Linux and macOS CI legs regenerate `lang.obl` from source, which hides a forgotten
commit there, but the windows-x64 leg links the committed file: it fails (or, worse,
passes with a library that lacks the method) if you did not commit the rebuilt one.
For the same reason a local deploy tree may be stale: `cp core/lib/*.obl core/release/deploy*/lib/`.

### 5. The signature row (the loader's table)

The loader refuses a trap that is not written as its row in `core/shared/trap_signatures.h`
says (the instruction, the count, the kind of each word: the verifier needs the *types*, which
only the library method that holds the directive knows), so a new trap needs its row, or every
program that uses it is refused at load with "a trap id the compiler does not write". The header
is generated: build the toolchain and the libraries, compile a corpus of programs that link them
(`python3 tools/fuzz/adhoc/obe_corpus_gate.py <tree> <deploy> <out>`), and run
`python3 tools/cicd/gen_trap_signatures.py <out>/cover <out>/img`. It types a trap's words from
the library method the directive is written in, so the library has to hold the new directive
first (steps 3 and 4). `gen_trap_signatures.py --check` runs in CI beside
`check_trap_handlers.py` and fails when a row's instruction or count is not what the table's
shape says (or what a `CUSTOM` case writes), or a trap has no row. A trap whose handler pushes a
result its wrapper does not return, or reads its caller's frame, is the case to look at by hand
(`OVERRIDES` in the generator). Rebuild the VM and `obc` afterwards: both include the header.

### 6. A test

A regression test (`programs/regression/*.obs`, exit code 0 passes) or, for something
that needs flags, a fixture and a section in `programs/regression/run_vm_flag_tests.py`.
Run it interpreted and with `OBJECK_JIT_THRESHOLD=1`.

## What goes wrong when a step is forgotten

| Forgotten | What you see |
|-----------|--------------|
| the table entry | the keyword scans as an identifier: a parse error naming the line in `lang.obs` |
| the entry inserted or moved, not appended | **nothing at run time**; every library built before the change misbehaves or exits. `check_trap_handlers.py` fails (the pinned order) |
| a wrong shape | the method pushes the wrong words: the loader's verifier or `--check` reports the count, or the handler pops the wrong values. The count is derived from the shape, so only the words themselves can be wrong |
| `RTRN` where the handler pushes nothing, or `TRAP` where it pushes a result | the interpreter may work; the JIT or the verifier reports a missing or extra return value |
| `ProcessTrap` case | builds, links, passes every test that does not call it, then kills the program with exit status 1 and a stack unwind the first time it runs **[checked]** |
| `CUSTOM` with no emitter case | `EmitSystemDirective` falls to its generic code, finds no shape, and stops the build with "internal error: no code emitted for system directive N" **[checked]** |
| `lang.obl` not rebuilt | the new method does not exist in the shipped library; windows-x64 CI fails or the call is a compile error |
| the signature row | every program that calls the method is refused at load, "a trap id the compiler does not write" **[checked]** |
| `HasFrameDependentTrap` | a JIT-compiled method crashes on a null frame, only when hot, only under `--jit` |

Before the table, a trap was declared in nine places (`traps.h`, the scanner's token enum and
`ident_map`, a `case` in `ParseStatement`, a `case` in `EmitSystemDirective`, `LAST_TRAP` in the
loader, and the three above). `Parser` once also carried a second copy of the whole intrinsic
switch, about 1,900 lines that nothing called, and a patch to the dead copy compiled, changed
nothing and printed no error. If you find a second copy of any of these lists, assume one of
them is dead and prove which before editing.

## What `check_trap_handlers.py` does and does not cover

It parses the trap table, `scanner.cpp`, `ParseStatement`, `EmitSystemDirective`, `ProcessTrap` and
the loader, and fails when:

* the table is malformed: an entry does not parse, a name is twice, a column has an unknown
  value, a shape has an unknown word or sits on a `CUSTOM` trap, a keyword has `emit` `NONE`,
  or the order differs from the pinned one;
* a trap has no `case` in `ProcessTrap` and is not on its allowlist (`NOT_VM_TRAPS`, each entry
  with a written reason: *dead* or *pseudo-op*), or an allowlist entry has gone stale (it gained
  a handler, the compiler started to emit it, something started to mention a "dead" one);
* a `CUSTOM` keyword has no emitter case, or a shaped one also has a hand-written case or parser
  case; a `SCANNED` one has no reason in `NOT_PARSED_INTRINSICS`;
* the macros that expand the table (the enum, the scanner, the parser, the emitter, the loader's
  bounds) were edited so they no longer do what the check assumes;
* a keyword still written by hand (`S2I`, `CPY_BYTE_ARY`, `SET_SIGNAL`, ...) lacks its `ident_map`
  entry, parser case, or emitter case, or a parser case builds a neighbour's statement;
* the emitter writes a trap id the VM has no `case` for.

Run `python3 tools/cicd/check_trap_handlers.py --test` to see the negative controls: the
script mutates the real sources, one site at a time, and fails unless each break is
reported.

It does **not** check: that the handler pops as many values as the shape pushes, `HasFrameDependentTrap`,
the `lang.obs` method, or that `lang.obl` was rebuilt. Those are on you, and the regression suite is the
oracle for the rest. `python3 tools/cicd/dump_trap_mapping.py` prints every trap's id, keyword, parser
case, emitted code, handler and signature row, one line each, from the sources: diff its output
before and after any change that moves where a trap is declared.

## Worked example: a trap from one table line and a handler

The throwaway `DUMMY_ADD_ONE` (an `Int` in, that `Int` plus one out), built in a scratch copy
and never committed:

```
// core/shared/trap_table.h: the last entry
OBJK_TRAP(DUMMY_ADD_ONE, PARSED, RTRN, "i")

// core/vm/common.cpp, in TrapProcessor::ProcessTrap
  case DUMMY_ADD_ONE: {
    const size_t v = PopInt(op_stack, stack_pos);
    PushInt(v + 1, op_stack, stack_pos);
    return true;
  }
```

with `function : DummyAddOne(x : Int) ~ Int { DUMMY_ADD_ONE; }` in the `Thread` class of `lang.obs`.
No other C++ file changed: `sys_obc` compiled `lang.obs` with the new keyword, the generator
wrote the row `DUMMY_ADD_ONE, true, 2, 1, { W_INT }, { { W_INT } }`, and `Thread->DummyAddOne(41)`
printed 42 under the interpreter and with `OBJECK_JIT_THRESHOLD=1`.

## A new VM *instruction* is a different, larger job

An opcode such as `LOAD_ARY_SIZE` or `F2S` lives in `core/shared/instrs.h`
(`enum InstructionType`) rather than the trap table, and also needs the interpreter
(`core/vm/dispatch.cpp`), both JIT back ends, the loader (`core/vm/loader.cpp`), the
assembler listing (`core/compiler/emit.cpp`) and the reference-map verifier. Prefer a
trap unless the operation must be as cheap as a machine instruction.
