# Run-time check of generic type arguments

Status: **built for 2026.12.1**, stages 1 to 5. Line numbers were read at commit `18755a8a9f`, before the
work; "As built" at the end says where the result differs from this plan.

A `Cell<Dog>` held as `Base` and cast with `->As(Cell<Cat>)` passes today, and the `Dog` is then used as a `Cat`.
The fix: each generic instance remembers its type arguments, and a cast that names type arguments compares them.

## What makes it tractable

- Every cast and `TypeOf`, interpreter and both JITs, ends in `MemoryManager::ValidObjectCast`
  (`core/vm/arch/memory.cpp:1348`). Neither JIT inlines a cast.
- `from` and `implements` take bare class names, so arguments only need comparing when the object's class is
  exactly the target's class.
- The `.obe` type list already holds terms such as `o.Collection.Vector<o.System.String,>`, `o.$0` and `o.%T`
  (`core/compiler/types.h:917`), and the VM parses them (`core/vm/arch/ref_map.h:3744`).

## The slot

One extra `INT_PARM` word named `#types`, the **last** own instance field of a generic class (only if no
ancestor already has one). Last, because a native library writes `Collection.Tuple.Pair` fields by index
(`core/lib/onnx/eq/common.h:1427`) and the debugger falls back to fixed slot numbers
(`core/debugger/obj_layout.h:171`). Emitted in `IntermediateEmitter::CalculateEntrySpace`
(`core/compiler/intermediate.cpp:8425`). Put reads and writes of it behind two accessors.

The value is a small id into a VM table, 0 meaning unknown. An id out of range is treated as unknown.

## Descriptors

- `{class or name-only node, argument ids, has_unknown}`, interned so equal types have equal ids.
- Fixed chunks never reallocated, so readers take no lock. Inserts take a leaf mutex that is never held across
  a safepoint and never taken by the collector. Cap nesting depth and table size; past the cap, unknown.
- Each term is parsed at load. A ground term becomes an id then. A term containing `$i` is resolved at run time
  from the descriptor of `self`, with a one-entry cache, and only when `self`'s class owns the method.
- Static functions and lambdas of a generic class have no usable `self`: the compiler writes `?`, and the
  loader refuses `$` in them.
- Method type parameters (`%T`) are **unknown** in this release. So are function and enum type arguments.
- Variance: the class record gains arity and one variance byte per parameter. Invariant arguments must be
  equal (or match structurally around an unknown); `out` requires a subtype, `in` the reverse. Memoise results.

## Allocation sites

| Path | Site | Slot |
|---|---|---|
| Interpreter `NEW_OBJ_INST` | `vm/interpreter.cpp:2168` | stamp after allocation when operand2 is non-zero |
| JIT callback | `vm/arch/jit/jit_common.cpp:969` | the same |
| AMD64 inline bump | `vm/arch/jit/amd64/jit_amd_lp64.cpp:1572` | ground term: one more store. Open term: return -1 for the callback |
| ARM64 | `jit_arm_a64.cpp:972` | callback only |
| Reflection, deserialization, native libraries | | stays 0 |

The compiler emits `NEW_OBJ_INST` for user classes at one place (`compiler/intermediate.cpp:7741`).

## Format

- `NEW_OBJ_INST`, `OBJ_INST_CAST`, `OBJ_TYPE_OF` gain a second int: term index + 1, or 0.
- `LIB_NEW_OBJ_INST`, `LIB_OBJ_INST_CAST`, `LIB_OBJ_TYPE_OF` gain the term in operand6, which must survive the
  linker's resolution (`compiler/linker.cpp:275`).
- The class record gains the slot index (-1 for none), arity and variance bytes.
- Also update `core/shared/instr_info.h`, `tools/cicd/check_instr_table.py`, `docs/INSTRUCTION_SET.md`,
  `tools/fuzz/loader/obe_image.py` and the emit dump. Move `MAGIC_NUM_EXE` and `MAGIC_NUM_LIB`
  (`core/shared/version.h` and `version.in`) and rebuild every `.obl`. `VER_NUM` is the release's version
  and does not move for a format change.

## Compiler

`AnalyzeClassCast` (`context.cpp:17933`) calls `SetToClass` / `SetToLibraryClass` in several places; record
the whole target type beside each, before the bound substitution. Implicit narrowing takes the same path.
Encode with `DeclaredObject` (`intermediate.cpp:8603`) plus an "exact" flag, since it blanks `out`/`in`.

## Other effects

- GC, card barriers, JIT field offsets, native ABI: none.
- Serialization: skip the slot when writing and reading, so the wire format is unchanged.
- Debugger: the leading `#` already hides the field.
- Verifier: refuse bytecode that loads or stores a class's slot.
- Loader: check the slot index is inside the instance and on an `INT_PARM` word.
- Optimizer: do not inline a method with an open term; add `LIB_OBJ_TYPE_OF` to the refusal list
  (`optimization.cpp:907`).

## Stages

Each builds and passes on its own.

1. Format only; the VM ignores it.
2. Descriptor table and templates (`vm/arch/type_desc.h`, header-only like `ptr_set.h` and `ref_map.h`, so
   no project file changes) with a standalone test (`type_desc_test.cpp`).
3. The slot: layout, loader checks, stamping, serializer skip, verifier rule, inliner refusal. No check yet.
4. The check in `ValidObjectCast`, with type arguments in the error text. Run the whole suite in warn-only mode
   first, at `--jit=off` and `--jit=1`, then enforce. Riskiest: any compile-time leniency becomes a run-time
   failure in a program that ran before.
5. AMD64 inline cache for open terms, and a benchmark of list and map insertion.

## Tests

Negative: `Cell<Dog>` through `Base` to `Cell<Cat>` (also under `Try` and `TypeOf`), nested
`Cell<Vector<Dog>>`, a `Cell<T>` made inside `Box<Dog>`, implicit narrowing, `Producer<Animal>` to
`Producer<Dog>`. Positive: variance both ways, Base and interface casts, Nil. Pin as unchecked: reflection,
native, deserialized, method type parameters, array `As`. Also: a generic `new` and cast inside a library,
threaded interning, promotion under a 64k nursery, an image that stores to the slot, the debugger.

## What it does not cover

An unknown passes any cast: objects from reflection, native code, deserialization, anonymous classes, static
functions and lambdas of a generic class, and anything built from a method type parameter (a `Vector<U>` made
by a generic method). An explicit `As` on an array is not checked at run time. Closing the method type
parameter gap needs a hidden argument at every generic method call and is left out.

A cast to a type parameter, `v->As(T)`, was at first a cast to the parameter's bound and no more; "A cast to a
type parameter" under "As built" says what is checked now and what is left.

To check while building: `CheckParent` refuses a program generic class as a parent but no rule was found that
refuses a library one (`context.cpp:2256`).

## As built

Where the result differs from the plan above, or adds to it.

- **Format.** `MAGIC_NUM_EXE` is `0xffc5` and `MAGIC_NUM_LIB` `0xffc4`; `VER_NUM` did not move. The loader
  fixtures (`programs/regression/vm_flag_fixtures/loader`) and the fuzz tools' own readers of a class record
  (`tools/fuzz/adhoc/obe_campaign.py`, `tools/fuzz/loader/obe_image.py`) follow the format and were updated.
- **The table** is one header, `core/vm/arch/type_desc.h`. A template that names a type parameter is copied
  for each class whose methods use it (`OwnedTemplate`), so the one-entry cache beside it only ever holds the
  answer for an instance of that class.
- **The compiler never writes a bound for a type parameter.** A type parameter reads as its bound once it is
  resolved, and three paths carried the bound into the type an instruction names: a `new` whose type arguments
  were worked out from its arguments or from the declared type (`Cell->New(x)` with `x : U`, `U : Animal`), a
  method's own parameter in either, and a class's parameter that came through a call (`o->Get()` of an
  `o : Box<T>`). An instance stamped `Cell<Animal>` fails a valid cast to `Cell<Dog>`. The copy the analyzer
  makes of a worked-out type argument now notes which parameter it was (`Type::GetTermParameter`, set in
  `ContextAnalyzer::WrittenTypeArgument`), and `IntermediateEmitter::DeclaredObject` writes `$n` for a class's,
  `?` for a method's and for one that is neither. `programs/regression/check_generic_cast_check.py` reads the
  instructions back.
- **The check** is in `MemoryManager::ValidObjectCast`, which takes the type the instruction names
  (`StackProgram::GetInstructionTypes`) and asks `StackProgram::FitsInstanceTypes`. It compares only when the
  object is of exactly the class the type names. There is no switch: the warn-only build that was run over
  the regression suite, the check scripts, the tool tests and the other programs of the repository reported
  nothing in a valid program, and was removed.
- **The loader refuses** more than the plan lists: a type word on a class with no type parameters or on a
  field that is not the class's last; a type that is not well formed (`TypeDescTable::IsMalformed`: an
  unclosed `<`, text after the type, a class given a number of arguments it does not take); a type parameter
  the method's class does not have; a type of another class than the instruction's. A class has at most 64
  type parameters, which the compiler now says (`instructions::MAX_TYPE_PARAMETERS`).
- **The verifier's rule** covers a load or store through a receiver whose class is known (the method's own
  instance, a new object) or spelled. A store into a descendant's word through a reference typed as an
  ancestor, or untyped, is not caught; no compiler output does this.
- **Stage 5.** `JitAmd64::EmitNewObjectInline` reads the template's cache once, before it allocates; when the
  high half is the word of the method's instance plus one, the low half is the id, kept on the machine stack
  across the allocation. Anything else takes the callback, which fills the cache. Two types taking turns at
  one site therefore take the callback each time. `OBJECK_JIT_OPEN_TYPE_CACHE=0` turns the sequence off. ARM64
  takes the callback for every `new`, as it did.
- **Left as it is:** the optimizer does not inline a method whose `new`, cast or type test names a type
  parameter of its class, so a small factory method (`Next(v) ~ Node<T>`) that was inlined into a loop is now
  a call. A class cannot derive from a generic class, a program's or a library's (`from Vector<String>` does
  not parse, and `from Vector` fails at the `Parent()` call), so the word is never inherited in practice.
- **A cast to a type parameter** (added after the stages above; backlog row "`As(T)` is checked against the
  bound"). `@v->As(T)` in a `Box<T : Animal>` read as a cast to `Animal`, and of an `Animal` wrote no
  instruction: a `Box<Dog>` made with a `Cat` handed it out as a `Dog`, and a field of `Dog` was read past
  the `Cat`'s end. The class's parameter is now checked:
  - The compiler writes the cast to the bound whatever the value's type
    (`ContextAnalyzer::CheckCastToParameter`), with `$n` beside it for the n-th type parameter of the method's
    class (`IntermediateEmitter::CastTypeTerm`): `OBJ_INST_CAST <Animal> 'o.$0'`. The format does not change:
    the type is one more entry in the list of types, of a form the list already holds inside others.
  - The loader takes `o.$n` beside a cast only, in a method (not a function or a lambda) of a class that has
    the parameter, and leaves the template in operand2 as for any open type.
  - `MemoryManager::ValidObjectCast` is given the instance's type argument as the type the cast names. Its
    class takes the place of the bound's (`StackProgram::GetTypesClass`), so in a `Box<Dog>` the object must be
    a `Dog` or below; where the argument is itself generic, `Cell<Dog>`, an object of that class is compared
    by its own type arguments as in any cast. An argument that is not known leaves the cast to the bound.
  - The optimizer does not inline a method with such a cast (the `$` rule above), so
    `Get() ~ T { return @v->As(T); }` is a call at every level.
  - No library in the repository casts to a class's type parameter: every `.obl` is byte for byte what it was.
  - Tests: `programs/regression/generic_cast_to_parameter.obs`, and the library, image and loader cases in
    `check_generic_cast_check.py`.

  **Still not checked**, each a `Cat` used as a `Dog` with no error:
  1. *A method's own type parameter*: `Pick<U : Animal>(a : Animal) ~ U { return a->As(U); }` called as
     `Pick(cat)<Dog>`, and `Fill<U : Animal>(a : Animal, into : Cell<U>)`, which puts the `Cat` in a
     `Cell<Dog>`. Nothing tells the method what `U` is when it runs. Options: (a) pass the type arguments as
     a hidden argument at every call of a generic method, which is the complete fix and changes the calling
     convention, the JITs and the format; (b) cast what such a call returns at the call site, where `U` is
     known, which costs every such call a cast, and misses a value that leaves by another way (`Fill`); (c)
     refuse `As(U)` in the compiler, which refuses programs that are correct today.
  2. *A lambda in a method of a generic class*: it runs on its closure, so `c->Set(v->As(T))` in one is a
     cast to the bound. The closure would have to keep the instance's type arguments.
  3. *An array*: `@v->As(T[])` of an `Animal[]`. At `-opt s1` and above the program is refused at load (as
     `animals->As(Dog[])` is at every level); at `-opt s0` it runs.
  4. *An instance whose type arguments are not known* (made by reflection, by native code, by the
     deserializer, or from a method's own type parameter): the cast is one to the bound.
