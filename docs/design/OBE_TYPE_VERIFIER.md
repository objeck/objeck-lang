# Completing the `.obe` verifier: what is still trusted, and how to stop trusting it

**Status (2026-12, v2026.12.1): the declarations are in the image, with the type
arguments of a generic, and the loader holds every value to them (sections 0 and
0a). What it still lets through is a value whose class the image does not say:
section 0a says which those are.**
The later sections are the history of how the rules came to be and what was
measured on the way; each says what section 0 has changed. What the loader checks
is in [SECURITY_MODEL.md](../SECURITY_MODEL.md); the rule at the top of that page --
an `.obe` is native code, do not run one you do not trust -- still stands.

## 0. Declared classes (v2026.12.1)

**What an image records.** Beside each `OBJ_PARM` and `OBJ_ARY_PARM` declaration
(locals, instance and class variables, a lambda's captures) the id of its class,
beside each `FUNC_PARM` its function type (`m.(o.System.String,i,)~o.?`), and beside
an object return its class. An `.obl` holds the class's name in place of the id, and
the linker looks it up. Three ids are not classes (`core/shared/sys.h`):

| id | meaning | what it may hold |
|---|---|---|
| -1 `DCLR_CLASS_UNSAID` | nothing is said of the class (a row of a jagged array taken as an element) | anything |
| -2 `DCLR_CLASS_ABSENT` | a class nothing else in the program uses, so it is not in the image | `Nil` |
| -3 `DCLR_CLASS_ENUM` | (a return) an enum | a number |

The ids from -16 (`DCLR_TYPE_FIRST`) down are types with type arguments (section 0a).

The magics are `0xffc3` and `0xffc2`. The ids are read when a program loads and by
nothing after that: no instruction changed.

**What is held to it** (`Builder::CheckDeclaredTypes`, `core/vm/arch/ref_map.h`).
Every value on the operand stack keeps the declared type of each thing that can
have made it. Each is held to the declaration of what the value is stored to (a
local, a variable, a capture, an element), passed as, returned as, and called on:
an object must be of the class or below it, an array of the same kind (Byte, Char,
Float, word) or of objects of the class, a function value of a type whose
parameters and return fit, and a reference is not kept as a number. A variable read
or written through a reference is one its class declares, of the kind the
instruction takes. A word of the frame that nothing declares is not read or written.

**A `try` region** is opened and closed in pairs on every path: a method that returned
inside one left a handler naming a frame that was gone. Its code takes nothing that was
on the stack before it, because its handler resumes with what was there.

The declarations are held to each other too: a method's to the classes its name
spells, an override's to what it overrides, and a class's variables begin with its
parent's.

**What had to be true first.** A checker that refuses what the compiler writes
refuses valid programs, so the compiler's declarations were made to say what a slot
holds: a temporary for a nil test and for a row of a jagged array is declared of
its class and shared only by values of it, and an enum's array is allocated as the
Int array it is declared as. The gate that compiles and loads every program in the
tree (9,121 images) refuses none.

## 0a. Type arguments (v2026.12.1)

`Vector:Get` is declared to return `Vector`'s parameter, and `names->Get(0)->Size()`
calls a String's method on it with nothing between. With only the class recorded the
loader had to take the result for whatever the program used it as.

**What an image records.** A declaration of a generic class says its arguments, and
one of a type parameter says which. The notation is that of a function type:

| written | meaning |
|---|---|
| `o.Collection.Vector<o.System.String,>` | a `Vector` of Strings; arguments nest |
| `o.$0` | the first type parameter of the method's own class |
| `o.%T` | the method's own type parameter `T` (`function : Pick<T>(..)`) |
| `o.&3$0`, `o.&3%T` | those of the third method inlined into this one |
| `o.?` as an argument | not said |

A program holds each such type once, in a list after its classes, and a declaration
or an object return names it by `-16 - index`. A library holds the text itself. A
constructor is recorded as returning its class with its own parameters
(`Vector<o.$0,>`).

**What the loader does with it** (`Builder::TermFits`, `core/vm/arch/ref_map.h`). At
a call the callee's type parameters are fresh unknowns, one set per call. An
argument passed as `T` says what `T` is at least; a use of the result says what it
is at most; every "at least" is held to every "at most". So nothing beside a call
has to record what the compiler inferred, and a constructor needs no arguments
recorded either. Type arguments are held both ways: a `Vector<Dog>` is not a
`Vector<Animal>`. Within a generic class its own parameter is only itself.

**What the compiler does not say**, because it would refuse a valid program:

- the argument of a parameter declared `out` or `in`: a `Producer<Dog>` is passed as
  a `Producer<Animal>`;
- the arguments written after a call where they are not what the call returns.
  `map->GetValues()<Foo>` is taken at its word by the compiler, whatever the map
  holds. **This is a hole in the language, not only in the image:** a valid program
  can call a method of `Foo` on something else through it.

A class cannot derive from a generic class and an interface takes no type arguments,
so there is nothing to record of what a class gives its parent.

**What is still let through**: 486 of the 342,734 uses held to a declaration in all
libraries at `-opt s3` (0.14%; 2,443, or 0.7%, before the arguments were recorded). They are

- a value declared an interface or `System.Base` and used as a class below it, and the
  error a handler is given;
- a value of a type parameter used as its bound (`K : Compare`): the image does not say
  the bound (a *variable* of such a value is refused: the compiler casts first);
- a row of a jagged array, which is held as an Int;
- an argument recorded as `?`.

A changed program can write any of these in a declaration, so the rule makes a
mistake or a random change visible; it does not make a hostile file safe. Closing
that takes a check at run time where the value *becomes* the class (a store, an
argument, a receiver, a return), only where the loader could not prove it.

**A native handle is not a matter of classes at all.** `Thread`, `File`, `ThreadMutex` and
their like keep a native handle in an `Int` variable. The compiler lets only the
class's own methods name it; a changed program can store any number there, an Int in
an Int. A rule about who may store to those variables would have to allow for the
inliner, which puts one class's code in another's methods, so it is not the loader that
answers this but the VM and the native libraries: the number is looked up in a table
each time it is used, and one that is not found is a runtime error
([SECURITY_MODEL.md](../SECURITY_MODEL.md), "Native handles").

## Where things are

`Loader::Verify` walks every method once with the reference-map builder
(`core/vm/arch/ref_map.h`) and relates what **made** each operand-stack value
to what it is **used as**: a number read through as a reference, a float used
as an integer, an object used as an array, a return at the wrong stack height,
and so on (the full table is in SECURITY_MODEL.md). Since 2026-11 it also knows
what every trap takes and returns and the method a function value names.

Measured with `tools/fuzz/adhoc/obe_campaign.py` (changed programs made from
278 compiled regression programs, each run with the default JIT,
`--jit=off` and `OBJECK_JIT_THRESHOLD=1`; the same 30,000 changes for every
row):

| VM | crashed | distinct faulting sites |
|---|---|---|
| before the stack and operand rules (v2026.11.3) | 582 | 75 |
| with them (the start of this work) | 45 | 16 |
| + the trap table, a frame's size, the JIT's literal array | 26 | 11 |
| + a reference's class, where spelled | 26 | 10 |
| + function values | 13 | 7 |
| + the kind of array | 13 | 6 |
| + a class's family bound, undeclared locals, new arrays (every rule on) | 11 | 5 |
| **the VM as shipped**: the trap table, function values, the small cases; class and array-kind rules off | 11 | 5 |

(The first row is from the earlier campaign, on other seeds. One of the seeds,
compiled by the earlier compiler, holds the valueless return after a `try`
that the later rows refuse, so its changes are all refused there.) The class
rule and the array kinds bought nothing measurable here, and a rule that buys
nothing is only a chance to refuse a valid program: both are in the builder
behind `CLASS_RULES` and `ARRAY_KIND_RULES` (`core/vm/arch/ref_map.h`), and
both were off when this table was made. `CLASS_RULES` is on since the later
campaign, where it does buy something ("What still crashes"); the last row of
the table is therefore the VM of that time, not today's. No valid program
is refused by any row: every `.obs` in the repository at `-opt s0` to `s3`, a
quarter again with `-debug`, and one program per library that names every
documented class, 5,067 images, load under `OBJECK_VERIFY_ONLY=1`
(`tools/fuzz/adhoc/obe_corpus_gate.py`). That gate decided the shape of every
rule below: three stricter forms were written first and dropped because valid
programs broke them, and each is recorded where it applies.

## 1. A reference's class

**Built (`CLASS_RULES`), and since v2026.12.1 a second line behind section 0: it
needs only the names an image spells. One constant in `core/vm/arch/ref_map.h` turns
it off. A reference is given the
static class of the expression that made it, as far as an image says one: `NEW_OBJ_INST`, `OBJ_INST_CAST`, the method's
own instance, a parameter or a call's result whose name spells a *qualified*
class (`o.System.String`), a trap's result, and a load of a parameter's local.
It is refused when it is then used as an **unrelated** class -- neither
inherits from the other and neither is an interface -- as the receiver of a
method that is not virtual and reads its instance, as an argument or a returned
value where a class is spelled, stored to a parameter's local, or handed to a
trap that reads an object. An instance variable read through it must lie
within the largest object of that class and its descendants (not, as before,
of any class).

**Why only that.** The first version carried a class through every local and
required each use to be *an instance of* the class needed. It refused 262 of
5,067 valid images, for three reasons that are properties of the compiler, not
of the rule:

- **A cast is checked and then not always written.** The compiler checks that
  `As(T)` is between related classes. In a call chain it does not always emit
  `OBJ_INST_CAST`: `worker->Call(Nil, 5000)->GetValue()->As(IntRef)->Get()`
  (programs/deploy/actors_35.obs) calls `IntRef:Get` on `GetValue`'s
  `System.Base` with nothing between. So a valid program may use a reference as
  any class *related* to its static type, and "is an instance of" cannot be a
  rule. It is also a hole in valid programs: that call on a value that is not
  an `IntRef` reads the wrong object instead of failing the cast.
- **A temporary's slot holds values of different classes.** The compiler gives
  every *variable* a slot of its own, and the inliner and string interpolation
  reuse one temporary slot for unrelated values (`Classes:Main`,
  programs/deploy/classes_4.obs: a Shape, then a String). What was stored to a
  slot anywhere in the method says nothing about one load of it.
- **A variable's static type is its declaration's.** `b : Base := Dog->New()`
  followed by `b->As(Cat)` behind a type test is valid, and with the cast not
  written the value "made as a Dog" is used as a Cat. A claim may be no more
  precise than the static type of the expression at the use, and for a load of
  a local that is the variable's declared type, which an image does not record
  (a parameter's is in the method's name, which is why that one local counts).
  For the same reason two different claims that meet at a join are no claim:
  `c ? cat : dog` has their common type.

Two more things a name cannot say: `o.T` may be a generic's parameter or a
class of the program named `T`, and nothing in an image tells which, so only a
qualified name is taken for a class; and a function (the language's static
method) is called with whatever instance its caller has, which the inliner
also parks in a local, so only a callee that *reads* its instance (a field
through it, a store, an argument, a return, a trap that reads it, or a call to
a method that does) holds its callers to its class. A local counts as the
parked instance only when a store of the instance reaches it: locals stored
only from each other (`found := F(x) ?? found;`) hold Nil.

**What was open** until section 0: everything the builder could not give a static class:

- a field read from an object that is not the method's own instance or one
  `NEW_OBJ_INST` just made: the loader bounds the field's index by the
  *largest* object of any class, and types the value it loads by nothing;
- a reference loaded from a local that is not a parameter, from a field, a
  capture or an array element, and then used as a receiver or an argument;
- a class of the program's own (unqualified) bundle anywhere a name spells it.

These were most of the crashes that remained (the list at the end).

**What closed it** (as planned; section 0 is what was built, in which an interface
and `System.Base` keep their ids). The static class of each declaration, written by
the compiler: a class id beside each `OBJ_PARM` and `OBJ_ARY_PARM` (locals,
instance and class variables, closure captures), -1 for a generic's parameter,
an interface and `System.Base`. With it every load has a static class, and the
rules above (unrelated classes only) apply to all of them. For a field read
through a reference of static class *S* the bound becomes the largest object
among *S* and its descendants rather than of the program, and the field's kind
the one declared at that index wherever *S*'s family agrees.

It is a format change (the declaration record in `.obe` and `.obl`, the
linker, the loader, `tools/fuzz/loader/obe_image.py`, every committed `.obl`),
so it belongs with a version bump, and three compiler changes come first,
because a checker that refuses what the compiler writes refuses valid
programs:

1. **Write every cast** (done in v2026.12.1: every class cast is checked when it
   runs). `OBJ_INST_CAST` wherever `As(T)` narrows, including
   mid-chain. Then a static class is an upper bound the program cannot leave
   without a run-time check, "is an instance of" replaces "is related to", and
   a field index can be held to the static class itself. It costs one check per
   cast that is skipped today; measure it on the benchmarks before deciding.
2. **Enums are not objects** (done in v2026.12.1). An enum-typed local, field or parameter holds an
   `Int` and is declared `OBJ_PARM` (and an enum's array is declared
   `INT_ARY_PARM` and allocated with `NEW_OBJ_ARY`). Give enums their own
   declaration type, scanned by the collector as an `Int`.
3. **A temporary is declared as what it holds** (done in v2026.12.1). The inliner's temporary for
   `a ? b : c` is declared `Int` whatever the branches are (the loader takes an
   `Int` local for untyped because of it, and lets a Float be stored to one),
   and one slot serves temporaries of different classes. Either declare a
   temporary per type or mark temporaries as untyped.

Without 1, the declared classes still close the "two loads exchanged" changes
between unrelated classes, which is most of them.

## 2. What a trap takes and returns

**Built.** `core/shared/trap_signatures.h`, one row per trap id: the
instruction (`TRAP` or `TRAP_RTRN`) and count the compiler writes, whether the
handler pushes a result, the kind of each word (Int, Float, which arrays, an
object and of which classes) and of the result, and for the 27 traps whose
handler reads its caller's frame or instance rather than the operand stack, the
library methods it may stand in and whether it is the instance it reads. The
builder requires the row's instruction, count and method, types the words and
the result, and so knows every instruction's effect on the stack: the
return-height rule now applies to every method.

The table is generated (`tools/cicd/gen_trap_signatures.py`), from the two
places that already agreed on it: `IntermediateEmitter::EmitSystemDirective`
(the instruction and count, `trap_shapes.py`) and the compiled libraries, where
a directive is a statement of a library method and the method's own signature
types its words. `--check` compares the header with the compiler without a
build and runs in CI; `--observed` compares it with a run. That last check is
how the two rows the libraries do not imply were found: the regression suite on
a VM that printed each trap's effect on the stack agreed with the table for 190
of the 192 traps that ran (`FILE_TEMP_NAME` pushes a result its wrapper's shape
hides, and `LOAD_CLS_BY_INST`, written `TRAP_RTRN`, pushes none). The 77 traps
the suite does not run are as the libraries imply and not observed.

One compiler defect came out of it: a value-returning method that ends in a
`try` whose handlers do not match re-raises and then reached the method's
implicit return with nothing on the stack. The compiler now returns the type's
zero there.

**What is still open.** A handler that trusts a length or an index inside a
well-typed argument; that is a bug in the handler, found by fuzzing the traps,
not a loader rule. Four rows are typed by count only (no library method holds
the directive in the form the generator reads).

## 3. Function values

**Built.** A function value is two words, an id (the tag, a class and a method
packed in a literal) and a closure. The builder follows an id from the literal
that made it, on the stack and through the method's function-typed locals (a
function variable has one declared type, so every store to it fits every call
through it), and from the function types an image spells (a parameter's, a
call's result's). A literal used as an id names a method that exists; a number
or a reference is not used as one; where the use says what is called
(`DYN_MTHD_CALL`'s count and return, an argument or a return whose type is
spelled) every method and spelled type the id can be has those parameter words
and that return; a lambda that declares captures is paired with a closure made
large enough for them, and a new closure takes no store past its size or its
lambda's captures, each as the kind declared.

No comparison was added to the call path: `ProcessDynamicMethodCall` is
unchanged.

Added on 2026-12-22, after a campaign that changes only where captures are
described (`obe_campaign.py --focus closures`): `NEW_FUNC_INST` asks for the
size of some lambda's captures, and for exactly the size of the lambda the
closure is paired with; a closure is not paired with a method that captures
nothing; what is stored for a capture, or a field of the method's own class,
that is declared a reference is not a number, nor an object for an array or an
array of another kind (from a local's declaration, whatever `ARRAY_KIND_RULES`
says); and a class's and an instance's memory are exactly as large as declared,
not only as large. The method an id names, or the type spelled for the value, is
also met with the call's arguments and result one by one: a number is not given
for a parameter the method reads through or returned for a result the caller
does, and two classes that are both known are related. The class a local holds
is known where all that is stored to it is of one class, and a field such a
class declares a number is not read through.

What that campaign still found accepted was a field reached through a reference
whose class the image did not record: a capture (the captured variable's class
was not in the closure's declarations), and an object of a class of no bundle,
whose name a signature spells as it spells a generic's parameter. **With section 0
all 20 programs of the table below are refused** (made again in the new format,
each change at every place in its class where the same operand stands; what is
still accepted there puts a value of the same class, or one Int for another, in the
place of the first).

What that was worth to someone who writes such a file was measured on the 20
changed programs of one campaign of 20,000 (`--focus closures --seed 3`), each
run on the release VM, on a VM built with AddressSanitizer at `-O3`, and on one
that compares every field access with the object's own size:

| programs | effect |
|---|---|
| 15 | one 8-byte read up to 24 bytes past the end of a captured object; the program goes on with a wrong number, once a heap address |
| 1 | one 8-byte write past the end of a captured object, onto the next object's header; the program goes on |
| 2 | a number used as an object or an array and written through: the VM crashes, at an address the file can choose |
| 1 | a number used as an array and read through: the VM crashes |
| 1 | a number declared an object array in a closure: the collector follows it and the VM crashes |

So the accepted files were not only wrong programs: a file made on purpose could
read and write memory of its choice, and with a generic's result (section 0) it
still can. That is what the rule at the top of
SECURITY_MODEL.md says of every `.obe`. `obc` writes no such file.

The 64 libraries grew by 2.3% with the declarations (1,519,634 to 1,555,081 bytes;
6.4% at most).

**What is still open.** A function value loaded from a field or a capture has the
type declared for it since section 0. The pairing of an id and a closure that were
not made together in the method that uses them is not checked.

## 4. Values nothing types

(Before section 0. What is left of this is what section 0 lets through, and the
results of the four untyped traps.)

A value loaded from a field of an object that is not the method's own instance,
from an element of an array, or returned by one of the four untyped traps has
no maker the builder knows: it may be read through unchecked. Section 1's
declarations give each a type; this is listed so the claim "nothing unknown is
read through" is not made before they exist. When they do, the builder's
lenient mode can refuse a read through an untyped value outright.

## 4a. The kind of an array

**On since v2026.12.1 as part of section 0**, from the declarations; the text below
is of an earlier form that worked from the instructions alone
(`ARRAY_KIND_RULES`, still switched off). Per reference, the
arrays it was made as (an allocation, a declared local, field, capture or
parameter, a spelled result, a trap's result) against the arrays every use
allows (an element instruction, a copy, a clear, a text conversion, a declared
store, argument or return, a trap's argument), in four kinds: Byte and Bool,
Char, Float, and word. Int and object arrays cannot be told apart: an enum's
array is declared `INT_ARY_PARM` and allocated with `NEW_OBJ_ARY`. No valid
image is refused, and on the campaign it changed one outcome. What stays on
from it: a new array is an array, so one passed where an object is declared is
refused.

## 5. The JIT

The compilers (`arch/jit/amd64`, `arch/jit/arm64`) were written for what `obc`
emits. Assumptions that are now loader rules: a method begins by storing its
parameters; jumps land past labels; float and integer words are not mixed. One was fixed in the compilers instead,
because a valid (if wrong) program can reach it: `STOR_INT_ARY_ELM` with a
literal where the array should be read the literal's register before
`ArrayIndex` refused it. A changed program the loader accepts can still take a
path through `ProcessInstructions` nobody has compiled before; the campaign's
`OBJECK_JIT_THRESHOLD=1` mode is the test for that.

## What still crashed in 2026-11

Measured again on 2026-11-27 with more seeds, so the changed programs are other
ones than in the table at the top and the counts do not continue it: 30,000
changes of 344 compiled regression programs (`obe_campaign.py --seed 2`, each
run with the default JIT, `--jit=off` and `OBJECK_JIT_THRESHOLD=1`). 19 crashed
the VM, at 9 faulting sites, in eight classes:

| changed programs | what the change does | where the VM faults | what would refuse it |
|---|---|---|---|
| 1 | a store dropped, so a `Serializer` local stays Nil and `Write` is called on it | `SerializeObject` | **fixed, and not a loader rule:** a trap-bodied library method is not virtual, the call does not look at the receiver, and the handler read through Nil. Valid source did the same (`s : String; select(s) {...}`). The handlers check now; the changed program ends with the Nil runtime error |
| 3 | the method's own instance used as an unrelated class: `String:Append` called on a `StrBuilder`, `Vector:Get` on another class, a parser returned as a `JsonElement` | `CpyCharAry`, `LoadClsInstIntVar`, compiled code | **refused now** by `CLASS_RULES` (section 1): "a method called on an object of another class", twice; "an object returned where the method returns another class" |
| 10 | a field read through a reference whose class the image does not record: a closure capture (3), an object field of the instance (2), the result of a generic `Vector:Get` with its cast checked and not written (1), a parameter typed as an interface (1), another object local (1); and a field declared `Int` in a parameter's spelled class, then read through (2) | `LoadClsInstIntVar`, `StorClsInstIntVar`, `ValidObjectCast`, compiled code | declared classes (section 1) for six; "write every cast" as well for the generic and the interface; for the last two a rule that is not written yet: type the value by the declared kind of the field in the spelled class |
| 1 | a constructor call replaced, so the new `Char[]` it took is left as the receiver of the next `String` method | `CpyCharAry` | the object-or-array rule exempts a call's receiver (a primitive array's helper functions take an array there); keep the exemption only for callees that do not read their instance. Not written |
| 1 | an element of a local declared `Int[]` read through as an array | `Handle_LOAD_INT_ARY_ELM` | the element type of an array: a candidate rule (an element of an array every maker of which is declared `INT_ARY_PARM` is a number), not yet run over the corpus |
| 1 | an `Int[]` field returned where a `String[,]` is spelled (JIT only; interpreted, `ArrayIndex` stops it with "more indices than it has dimensions") | compiled code | the compiled array access makes no dimension check, and Int and object arrays are one kind to the verifier |
| 1 | one word of a function-typed local loaded as an `Int` and used as a reference | `ProcessStoreFunctionVar` | the kind of a local slot that belongs to a function value, read with an Int instruction: a candidate rule, not yet run over the corpus |
| 1 | a `RTRN` put mid-method; the rest is unreachable and begins with a store on an empty stack (JIT only; interpreted it runs) | `JitAmd64::ProcessStore`, while compiling | the verifier walks reachable paths and the JIT compiles every instruction: skip what the reference map marks unreachable, or fail the compile and stay interpreted |

So 18 crash with the receiver checks and 15 with `CLASS_RULES` on as well,
which is the VM as shipped. Ten of those 15 are section 1 (a reference whose class no image records);
the others are an array as a receiver, an array's element, an array's
dimensions in compiled code, a function value's word, and unreachable code,
which the sentence that stood here ("every one is section 1") did not foresee.

The earlier campaign (278 seeds) ended with 11 crashes at 5 sites. Two of them
faulted in `HashStringId` and were listed as a reference of no declared class;
that site is the missing Nil check of the first row, not a class problem.

## Order of work

1. (done) The three compiler changes of section 1 (casts, enums, temporaries).
2. (done) Declared classes and function types and the builder's rules over them:
   section 0.
3. A generic's result: one of the two ways at the end of section 0.
4. (done for an instruction the builder does not model: it refuses the program) Turn
   the lenient mode off for a read through an untyped value too.

After each step: the campaign, and the valid-program corpus must load with no
refusal. A refusal there is either a rule that is wrong or a compiler bug; the
rules added in 2026-11 found four of the second kind (duplicated arguments
after `??`, undiscarded statement values, a stray swap, a return with no value
after a `try`), which is the other reason to finish this.
