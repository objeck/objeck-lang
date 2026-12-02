# Which Objeck library code should move to native C++ (Phase 0: measure and rank)

Status: assessment only. No VM, compiler or library source changed. Measured 2026-12-01 on master
`544f83322` (2026.12.0 bump). Everything marked **measured** has a raw line in
`programs/tests/perf/native_candidates/results_2026-12-01/`; everything marked **estimated** is
arithmetic on measured floors, and says so.

## 1. Bottom line

1. **The expensive thing is allocation, not interpretation.** A fresh `Char[8]` costs 110 ns, an
   object 49 ns, and `String->New(Char[])` 312 ns (it makes three arrays). A string literal costs
   **439 ns**. Arrays are always allocated in the *old* generation under a global lock with a
   `PtrSet` insert (`MemoryManager::AllocateArray`, the "bump allocator disabled" comment), so the
   5 MB JSON parse does 7 *major* collections and 0 minor ones. Only 28-33% of JSON/XML parse time
   is compiled Objeck code; GC 25-33%, allocation 18-23%, kernel page faults 10-13%
   (perf, section 3.4). A native tokenizer alone can therefore buy at most about 1.25x on the JIT.
2. **The cheapest big wins are not native libraries.** (a) string-literal / `String` constructor
   diet (439 -> about 190 ns, estimated, no VM change), (b) inline `GetClassID` in the JIT
   (34.7 ns trap -> about 2 ns, estimated), (c) `String.Compare/Equals` as one trap (Compare 122 -> about 35 ns on
   5 chars, 613 -> about 45 ns on 64, estimated). Together they should cut `Map<String,_>` and `Hash<String,_>` and string sorts by
   2-3x, because those spend most of their time in `GetClassID` + `Compare` (section 3.2).
3. **A fine-grained native *library* call is a loser: 640-700 ns per call** (measured with the
   existing `libobjk_crypto` Base64/SHA-1 on 3 bytes: the boxed `Base[]` argument array, the name
   lookup, the result `String`). Native work shorter than about 10 us belongs in a VM trap
   (about 16-25 ns), not in `libobjk_*`.
4. **Native cannot beat the allocator.** Ops that return many small strings (`Split`, `Lines`, CSV
   fields, JSON strings) pay 160 ns per string (object + exact-size array) even from C++, so native
   `Split` buys about 1.15x over an Objeck `Split` that merely avoided the extra arrays
   (estimated). Gains come where the work is *scanning* (`Find`, `Contains`, `ReplaceAll`, `Trim`,
   `ToUpper`, regex, sort), not where it is *allocating*.
5. **JSON/XML are 22-24x slower than Python** (JSON 1.06 s vs 48 ms; XML 1.89 s vs 79 ms for the
   same 5 MB files) and use 482 MB of RSS for 5.4 MB of JSON. Closing that needs an arena document
   (native tape, lazily materialised `JsonElement`s), not a faster lexer. It is the biggest win and
   the biggest design and risk item; it should start with a design note, after the allocator and
   string work.

## 2. Method and honesty notes

* Box: Ubuntu 192.168.1.66 (32 threads), uptime load 0.3-1.4 during runs (other jobs idle). Build
  `nbA` (master, default `Makefile.amd64`, no PGO). Linux x64 only.
  Spot check on Windows x64 (deploy-x64 v2026.11.4 tools, single runs, not medians): JSON parse
  0.9-1.3 s (Linux 1.06 s), 20M literals 14.5 s = 725 ns each (Linux 439 ns), `GetClassID` about 50-58 ns.
  Same shape, slower constants. **Not measured: Windows ARM64, Linux ARM64, macOS arm64.**
* Driver: `programs/tests/perf/native_candidates/nc_run.py`. Per row and mode it calibrates
  repetitions to about 0.4 s, then runs the 0-repetition ("fixed") and full program alternately 11 times
  and reports the median of (full - fixed) in CPU ns per element, plus min/max. Spread is below 10% except where noted.
  JIT is the default mode; "interp" is `--jit=off`.
* **Methodology bug found in the existing suite:** `suite/coll_bench.obs` dispatches on the test name with a chain of
  `test->Equals("...")` whose literals cost 439 ns each, about 7 us per repetition for the later tests. Rows that do one
  call per repetition at n=64 (`str_equals`, `str_compare`, `str_hash`) were therefore dominated by dispatch.
  The numbers below for those come from `nc_bench.obs` (`l_*` tests: n calls per repetition). Large-n coll_bench rows are fine.
  A second trap I fell into and fixed: a string literal inside the timed loop (`s->StartsWith("x")`) measures the literal (439 ns), not the call.
* Native estimates use these measured floors: trap call 16 ns (given; consistent with `HashID` on 5 chars
  at 30.4 ns including the Objeck wrapper and loop), object alloc 49 ns, `Char[]` alloc 110 ns, so a native op that returns
  a new string costs at least 16 + 160 = 176 ns. They are **estimates, not prototypes.**
* Not analysed, as instructed: sparse matrices, MLP, TF-IDF vectorising, the ml_cnn/ml_core/nlp worktrees.
  Not measured: `query.obs` (24.5k lines; its loops are `Hash/Map/Vector/String` operations covered below,
  I did not find a separate pure-Objeck hot loop to profile), `net`, `agent`.

## 3. Measurements

### 3.1 Strings (ns per call, median; JIT / interpreter)

| Operation (input) | JIT | interp | What it is today |
|---|---|---|---|
| string literal `"abcdefgh"` | **439** | 1419 | `NEW_CHAR_ARY` + `CPY_CHAR_STR_ARY` trap + `NEW_OBJ_INST` + `String.New(Char[])`, which allocates `Char[8]`, then a grown array, then copies per char |
| `Char->New[8]` | 110 | 191 | old-gen array, locked set insert |
| `IntRef->New(i)` (object) | 49 | 174 | young bump alloc |
| `String->New()` | 152 | 298 | object + `Char[8]` |
| `String->New(Char[8])` | 312 | 1270 | object + 2 arrays + char loop |
| `s->Equals(t)` 5 chars | 35.6 | 328 | JIT-compiled Objeck loop, already near the trap floor |
| `s->Equals(t)` 64 chars | **541** | 7054 | per-char `Get` method call |
| `s->Compare(t)` 5 chars | **122** | 854 | 2 `GetClassID` traps (35 each) + loop |
| `s->Compare(t)` 64 chars | **613** | 7994 | same |
| `s->HashID()` 5 / 64 chars | 30.4 / 67.8 | 117 / 162 | already a trap (`STRING_HASH_ID`) |
| `o->GetClassID()` | **34.7** | 137 | `LOAD_CLS_INST_ID` trap; the work is two loads |
| `IntRef` HashID / Compare | 7.0 / 78 | 56 / 252 | Objeck |
| `Find(Char)` in 64 chars | 102 | 2465 | Objeck loop, 1.6 ns/char |
| `Find(String)` in 64 chars | 141 | 3074 | |
| `Contains` (needle at end of 560 chars) | 670 | 21002 | 1.2 ns/char JIT, 38 ns/char interp |
| `StartsWith(String)` / `(Char)` | 66 / 9.9 | 855 / 135 | |
| `Trim` (36 chars) | 333 | 1233 | alloc-bound |
| `ToLower` (36) / `ToUpper` (64) | 293 / 444 | 4798 / 8738 | ASCII-only loop (`c > 96 & c < 123`) |
| `Reverse` (36) | 313 | 4039 | |
| `SubString(10,5)` | 187 | 829 | already uses `New(array, false)`: obj + array |
| `ReplaceAll("cat","doggo")` (52 chars, 2 hits) | **1791** | 16070 | 34 ns/char |
| `Split(',')` 8 fields (52 chars) | 1675 | 8969 | 209 ns/field |
| `Split(", ")` 8 fields | 3266 | 25224 | |
| `Lines()` 2000 lines (62 KB) | 900 us | 15.1 ms | 450 ns/line |
| `String->Join` 100 parts | 9.6 us | 118 us | 96 ns/part |
| `Append(String)` 8 chars | 106 | 1182 | per-char loop below 32 chars |
| `Append(Char)` | 10.7 | 141 | |
| `ToInt` (7 digits) / `ToFloat` | 43 / 66 | 146 / 130 | already intrinsics (`S2I`, `S2F`) |
| `Int->ToString` / `Float->ToString` | 350 / 483 | 832 / 1215 | `I2S`/`F2S` + 2 allocs |
| `a + "-" + b` | 667 | 2781 | includes one literal |
| `ToCharArray` (560 chars) | 360 | 584 | |

Already native or intrinsic: `HashID`, `ToInt`, `ToFloat`, `I2S/F2S`, array copy/fill, `GetClassID`.
`native` on a method means "always JIT-compile", not "C++"; most `native`-marked String methods are Objeck loops.

### 3.2 Collections (JIT, ns per element; "pair" = one insert plus one lookup)

| Case | JIT | interp | Notes |
|---|---|---|---|
| `Vector.AddBack` | 23 | 157 | leave |
| `List` / `Queue` / `Stack` push+pop | 43 / 103 / 32 | 189 / 676 / 286 | allocation of nodes; leave |
| `Hash<IntRef,IntRef>` pair, 1e5 | 745 | 1749 | two `IntRef` allocs are ~100 of it |
| `Hash<String,String>` pair, 1e3 / 1e5 | 250 / 412 | 1023 / 1256 | ~200 ns per op |
| `Map<IntRef,IntRef>` pair, 1e5 | **3973** | 12785 | AA tree, `Compare` per level |
| `Map<String,String>` pair, 1e3 / 1e5 | **3008 / 6125** | 15893 / 31350 | ~3 us per op |
| 8-member `Map` build (per insert) | 510 | 2049 | JSON object shape |
| `CompareVector<IntRef>.Sort` 1e5 | **1725** | 5705 | per element |
| `CompareVector<String>.Sort` 1e5 | **2518** | 13483 | per element |
| `Int[]` `Sort` 1e5 | 105 | 947 | Objeck quicksort |

What dominates `Map` and `Hash` is **not** boxing or the write barrier: the cost per tree level is
`key->Compare(node->GetKey())`, which for `String` is 2 x `GetClassID` trap (70 ns) + Compare body,
17 levels at 1e5 keys = 2-3 us, matching the measured 3 us/op. `Hash` has the same pattern
(`k->GetClassID() = key->GetClassID() & k->Compare(key) = 0`) once per probe hit, plus the `HashID` trap.
`Hash` is already open addressing with stored hashes (recent rewrite); do not rewrite it, speed up
what it calls. An `Int[]` sort is within 2x of `std::sort` (estimated 55 ns/element), so a native one pays only in the interpreter (947 -> about 55).

### 3.3 Documents and other libraries (5 MB inputs, whole-file)

| Case | JIT | interp | Python (same file) | Notes |
|---|---|---|---|---|
| JSON parse, 5.43 MB | **1.064 s** (5.1 MB/s) | 4.15 s | 48 ms | 80k objects, 80k arrays, 160k strings, 240k numbers, 320k keys: 1.15 us per node |
| JSON serialize | 371 ms (spread 28%) | 1.27 s | | |
| XML parse, 5.09 MB | **1.893 s** | 6.11 s | ET 79 ms | 280k elements: 6.8 us per element |
| XML serialize | 402 ms (13%) | 1.15 s | | |
| CSV parse 2000 rows x 4 | 11.3 ms (5.7 us/row, 1.4 us/field) | 45.5 ms | | char-at-a-time |
| Base64 encode 3000 B / decode | 20.7 us / 68 us | 25.6 / 77 us | | already native (mbedtls) but 6.9 / 17 ns per byte from marshalling |
| Regex `MatchExact` `[a-z]+[0-9]+` | 281 ns | 2135 | | |
| Regex `Find` all, 34 KB text, 4000 matches | 1.96 ms (490 ns/match) | 14.7 ms | | `Result` object per match |
| Regex `ReplaceAll` same text | 2.01 ms (59 ns/char) | 18.2 ms | | |
| native lib call floor (`Base64` / `SHA1` of 3 bytes via `DllProxy`) | **697 / 640** | 925 / 957 | | |

### 3.4 Where the JSON/XML time goes

`perf record` (root, cpu_core samples) on the JIT, categorised by symbol (`cat.py` logic: anonymous addresses are JIT code):

| | JIT code | GC (collect/mark/fixup/check) | allocation (AllocateArray/calloc/malloc/mutex) | JIT->VM callbacks | kernel (page faults) |
|---|---|---|---|---|---|
| JSON parse | 33% | 25% | 18% | 6% | 13% |
| XML parse | 28% | 33% | 23% | 2% | 10% |

`OBJECK_GC_STATS=1` on the JSON parse: `minor=0 major=7`, pause p95 137 ms, max 327 ms, promoted 109 MB,
peak RSS 482 MB. Interpreter opcode profile (`OBJECK_INSTR_PROFILE`, nbP, `--jit=off`): 192 dispatched
instructions per JSON byte (1.04 G total), 249 per XML byte; dominated by `LOAD_INST_MEM` / `LOAD_CLS_INST_INT_VAR`
(field access to `@input[@input_index]`) and `EQL_INT`/`JMP`/`LOAD_CHAR_LIT` character-class ladders.
Those ladders are what a native tokenizer removes; they are a third of JIT time at most.

## 4. Candidates, ranked

Fix kinds: **a** = VM intrinsic/trap or JIT inline (small primitive); **b** = coarse whole-operation native
function; **c** = leave in Objeck (or fix in Objeck). Gain is estimated unless it says measured. "Realistic" means the workload named.

| # | Candidate | Measured now (JIT) | Expected native / after | Expected realistic gain | Kind | Risk | Effort | Depends on |
|---|---|---|---|---|---|---|---|---|
| 1 | **String literal + `String` constructor diet**: literal path calls an adopt-the-array constructor (compiler picks the ctor id; `New(Char[])` stops allocating `Char[8]` + a grown array); same for `New(Char[],off,len)` used by `Split`/`Lines`/CSV | literal 439; `New(Char[8])` 312 | about 190 (obj 49 + array 110 + trap 17 + call), `New(Char[8])` about 190 | literal-heavy code (Hash lookups by literal key, JSON `Get("name")`, string building) 1.5-2.3x on that op; `Split` 1675 -> about 1300 | c (compiler + `lang.obs`; no C++) | Low-medium: ctor ids are position dependent, every `.obe`/`.obl` changes, NUL-truncation semantics of `Append(Char[])` must be preserved | S | none |
| 2 | **JIT-inline `LOAD_CLS_INST_ID`** (and a fast path in the interpreter handler) | 34.7 (interp 137) | about 2 (two loads and a nil test) | -33 ns x 1-2 per `Hash` probe hit, x 1-2 per `String.Compare`, per `Map` level: Map<String> about 1.3x alone; most of the win lands together with #3 | a (JIT) | Medium: AMD64 and ARM64 emitters, GC-safe nil case returns -1; ARM64 untested here | S-M | none |
| 3 | **`STRING_COMPARE` / `STRING_EQUALS` traps** (class check done in the handler or by #2); `String.Equals/Compare/CompareIgnoreCase` bodies become the trap | Compare 122 (5 ch) / 613 (64); Equals 35.6 / 541 | about 30-35 / 40-45; Equals(5) about 30 (no gain) | `Map<String,_>` 3.0 -> about 1.0 us/op (3x), `Hash<String,_>` find 200 -> about 100 (2x), `CompareVector<String>.Sort` 2518 -> about 1000 ns/elem (2.5x); long-string `Equals` 13x | a | Low: pure function, no allocation, no GC interaction; semantic oracle = the Objeck code; `wchar_t` is 16 bit on Windows, so compare code units exactly as the loop does | S | #2 optional |
| 4 | **Bulk scan traps**: `Find(Char/String, offset)`, `Contains`, `Count`, `StartsWith/EndsWith(String)`, `ReplaceAll(Char)`, `ToUpper/ToLower` (ASCII, same rule), `Reverse`, `Trim*`, `Replace/ReplaceAll(String)` | Find 102-141 (64 ch), Contains 670 (560 ch), ReplaceAll 1791 (52 ch), ToUpper 444 (64), Trim 333, tolower 293 | scan ops 25-60; ops returning a string 176 + scan (about 200-250) | `ReplaceAll` 7-9x, `Contains`/`Find` 3-13x by length, `ToUpper` 2x, `Trim`/`Reverse` 1.3-1.5x (allocation-bound); interpreter 20-100x | a | Medium: allocating traps must use `MemoryManager::Allocate*` with `collect=false` (as `lib_api.h` does) or keep operands on the op stack (minor GC moves objects: `FixupObject`) | M (about 1 PR per 4 ops) | #1 for the string constructor; allocation floor caps the string-returning ops |
| 5 | **Sort specialisation**: `Int[]`/`Float[]` `ArraySort` trap; `CompareVector.Sort` fast path when every element is a `String`/`IntRef`/`FloatRef` (check class ids, sort pointers with a native comparator in place) | `Int[]` 105; `CompareVector<IntRef>` 1725, `<String>` 2518 per elem | about 55; about 80-120; about 150-250 | Vector sorts 10-20x; `Int[]` sort only 2x in JIT (but 17x interpreter) | a/b | Medium: sorting references in place is safe inside a trap (no allocation) but must keep the write-barrier/remembered-set invariant for old arrays holding young pointers; unstable vs stable order must match the current merge sort (it is stable) | M | none |
| 6 | **Regex native matcher** (compile in Objeck or C++, match in C++): `MatchExact`, `Match`, `FindFirst`, `ReplaceAll`, `Find` | MatchExact 281; ReplaceAll 59 ns/char; Find 490 ns/match | about 60; about 6-10 ns/char; `Find` bounded by `Result` allocation (about 300 ns/match) | `ReplaceAll`/`Match` on large text 6-10x, `Find` all about 1.6x | b | Medium-high: must match the Objeck engine (leftmost-longest DFA + NFA fallback, captures, `\b`) on every pattern: differential fuzz against the Objeck engine kept as the oracle; thread safety (`RegEx` is shared across threads today) | L | #1 |
| 7 | **CSV parse** native split into `String[][]` | 11.3 ms (1.4 us/field) | about 1.5-2 ms (8000 fields x 160 ns allocation floor) | about 6x | b | Medium: quoting/escape rules, `GetError` text, line endings must match; returns arrays so no object-layout coupling | M | #1 |
| 8 | **JSON/XML arena document** (native parse to a compact tape; `JsonElement`/`XmlElement` materialised lazily or wrap tape indices) | JSON 1.064 s, XML 1.893 s, RSS 482 MB | parse about 15-40 ms (estimated from tape parsers at about 0.2-0.4 GB/s plus our boundary); RSS about 20-40 MB | "read a few fields from a 5 MB file" 20-40x; full traversal that materialises every node about 2-3x (920k nodes x allocation floor) | b | **High**: `JsonElement` is a mutable public class used by builders, `Map` iteration order, `GetNames`, error texts, depth limits, UTF-16/surrogate handling; GC visibility of a native arena (needs an Objeck-owned `Byte[]/Int[]` backing so the GC owns it, not a C++ heap) | XL, design note first | #1, ideally an allocator fix |
| 8a | JSON/XML native *tokenizer only* (hybrid, Objeck builds the tree) | 1.064 s | about 0.8-0.85 s (lexing is at most 1/3 of the JIT time, estimated) | about 1.25x JIT, about 2.5x interpreter | b | Medium | M | not recommended: too small a gain for the marshalling/semantic risk |
| 9 | `Int->ToString`, `Float->ToString`, `ToFloat` | 350 / 483 / 66 | about 190 / 280 / 66 | 1.8x / 1.7x / none | a | Low (but `Float` formatting must match `Number->SetFloatFormat` state byte for byte) | S | #1 |
| 10 | `Split`, `Lines`, `Join` native | 1675 / 450 ns per line / 96 per part | about 1400 / 400 / 70 | **1.15-1.4x only**: allocation-bound | a | Low | S | #1 first: Objeck-side adoption of the array gets most of it |
| 11 | **Array allocation in the nursery** (not native code, but it gates 8, 7, 10 and every string) | `Char[8]` 110 vs object 49; 7 majors in the JSON run | arrays at about 50-60 | JSON/XML 1.3-1.8x by itself (estimated), every string-heavy program faster | VM/GC | **High**: the source comment says promotion/fixup cannot safely update every root (PDA thread operand stacks); needs the GC owner and `gc-details` rules | L | none; run as its own investigation |
| - | `Vector`, `List`, `Queue`, `Stack`, `Hash<IntRef,_>`, `IntVector`, `Set` bodies | 23-100 ns/op | | none worth the boundary | c | | | leave |
| - | Fine-grained `libobjk_*` natives for anything under about 10 us | 640-700 ns/call floor | | negative | - | | | do not do |
| - | Map as a native tree | 3 us/op | | not needed: keys are Objeck objects, a native tree cannot hold them without a GC-visible container; fix `Compare` (#2, #3) first, then re-measure (a B-tree in Objeck is the next step if needed) | c | | | |

Per-kind summary: **a** = #2, 3, 4, 5, 9, 10; **b** = #6, 7, 8; **c** = #1 and the leave-alone rows.

## 5. Boundary costs and risks

* **Trap vs native library.** A trap is a `switch` in `TrapProcessor::ProcessTrap`; the JIT reaches it through the generic
  `ProcessStackCallback` (about 16 ns; operands spilled to the op stack and reloaded). A `libobjk_*` call
  goes through `DllProxy.CallFunction`: boxed `Base[]` arguments, a wide-string name cached per thread, result boxed back:
  measured 640-700 ns. Use traps for small ops, libraries for whole-document ops (the fixed cost is then noise).
* **Marshalling.** A `String` is `{Char[] @string, @max, @pos}`; the data is `wchar_t` at `array + 3`, so a trap reads it in place,
  zero copy (`HashStringId` does exactly this). `Char` is `wchar_t`: **16-bit on Windows, 32-bit on Linux/macOS**, so no
  trap may assume a width, and `IsUtf16Storage`/surrogate behaviour of the Objeck code must be reproduced, not "improved".
  `ToUpper/ToLower` are ASCII-only today; a native `towupper` would change behaviour and depend on locale.
  Returning data means allocating Objeck arrays/objects; the current native-library path does `std::wstring` copies (Base64 is 7-17 ns/byte for that reason).
* **GC visibility.** Native code must not keep Objeck pointers in C++ memory across a collection. Existing library natives
  allocate with `collect=false` (`APITools_CreateStringObject`), so the collector cannot run inside the call and raw pointers are
  safe for its duration; traps that allocate with `collect=true` must keep operands on the op stack because minor GC moves
  nursery objects (`FixupObject`). A native arena (item 8) must live inside an Objeck `Byte[]`/`Int[]` so the GC owns it.
  `ml`/`matrix` natives hold raw C++ memory, but only for numeric buffers with no references.
* **Platforms (5):** Windows x64, Windows ARM64, Linux x64, Linux ARM64, macOS arm64. Traps are portable C++ (one source, five builds,
  all CI legs). A JIT inline (#2) needs both `jit_amd_lp64.cpp` and the ARM64 emitter; I could not run ARM64 here (lab Mac/Jetson/Pi are the testers).
  A new `libobjk_*` module needs `core/lib/<name>/` build scripts for each platform, `vcxproj`/Makefiles, deploy scripts, release CI,
  signing, and the `lib/native` layout; none of that exists for text libraries today.
* **How a new trap is registered** (`docs/ADDING_AN_INTRINSIC.md`, 9 sites): `traps.h` (append only: position is the wire id),
  `scanner.h`, `scanner.cpp`, `parser.cpp`, `intermediate.cpp` (`EmitSystemDirective`), `common.cpp` (`ProcessTrap` case,
  no `default:`), the `lang.obs` method whose body is the bare keyword, rebuild and commit `lang.obl` with `sys_obc`, and a regression
  test; then `tools/cicd/gen_trap_signatures.py` regenerates `trap_signatures.h` (used by `Loader::Verify`), and
  `python3 tools/cicd/check_trap_handlers.py` (also in `local_ci.py`) must pass. Use `TRAP_RTRN` for value-returning traps.
* **Version coupling.** Every new trap changes `lang.obl`; `.obl` files are tracked and copied, and a stale deploy tree gives
  "lang.obl ... different version of the tool chain". A change to literal construction (#1) changes every compiled program.
* **What each PR must prove (compile-equality / regression):** (1) differential test: old Objeck implementation kept in the test as the oracle against the new
  trap on generated strings (empty, 1 char, NUL inside, surrogate pairs, long, overlapping matches, Nil receiver and argument), (2) `programs/regression`
  (about 299 programs) green in all three modes (default, `--jit=off`, `OBJECK_JIT_THRESHOLD=1`) on at least Windows x64 and Linux x64, (3)
  for pure refactors, byte-identical `.obe` output for the regression corpus where the source change should not alter codegen, and a reviewed, minimal
  `lang.obl` diff where it does, (4) GC stress (`OBJECK_GC_TEST_HOOKS`, minor + major) on every allocating trap, (5) loader-verifier pass over all `.obe`, (6) the before/after
  numbers from `nc_run.py` on the same box, medians of 11 with the spread printed.

## 6. Proposed first PRs

1. **String construction diet (kind c, no C++).** Literal emission picks a size-aware adopt constructor; `New(Char[])`, `New(Char[],off,len)`, `Split`, `Lines`, `Join`
   stop over-allocating. Must prove: `l_literal` 439 -> <= 220 ns, `alloc_string_chars8` 312 -> <= 200, `split_char_8f` 1675 -> <= 1400, `json_parse_5MB` and
   `xml_parse_5MB` no slower (expect a small gain), regression 3 modes, NUL/empty/Nil string tests, `.obe` size diff reported.
2. **`LOAD_CLS_INST_ID` JIT inline + interpreter fast path (kind a).** Must prove: `getclassid` 34.7 -> < 5 ns, `hash_str_1e5` and `map_str_1e5` improve, ARM64 JIT run on the Mac/Jetson, GC test with Nil receiver.
3. **`STRING_COMPARE` / `STRING_EQUALS` traps (kind a).** Must prove: differential fuzz, `compare_5` 122 -> <= 40, `compare_64` 613 -> <= 60, `equals_64` 541 -> <= 50, `map_str_1e5` 6125 -> <= 2500, `hash_str_1e5` 412 -> <= 250, `vec_sort_str_1e5` 2518 -> <= 1200, regression in all modes.
   (PRs 2 and 3 can swap; run the table after each so each one's share is visible.)
4. **Bulk scan traps, batch 1 (kind a): `Find`/`Contains`/`Count`/`StartsWith`/`EndsWith(String)`/`ReplaceAll`/`ToUpper`/`ToLower`.** Must prove: per-op table in 3.1 for each op against a stated target (`replace_all_52` 1791 -> <= 400, `contains` 670 -> <= 100), GC stress on the allocating ones, differential fuzz.
5. **Allocator investigation: arrays in the nursery (VM, parallel track, GC owner).** Not a native library, but item 11 caps every string-returning native and the JSON/XML work. Must produce: a measured prototype (`alloc_char8` 110 ns, JSON majors 7 -> fewer) or a written reason it cannot be done, before PRs for CSV, regex and the JSON/XML arena design note.

After these: sort specialisation (#5), regex (#6), CSV (#7), then a design note for the JSON/XML arena (#8) with a prototype on the 5 MB documents before any API decision.

## 7. Reproducing

```
programs/tests/perf/native_candidates/nc_bench.obs   obc -src ... -lib gen_collect,regex,csv,cipher   (needs libobjk_crypto in lib/native)
programs/tests/perf/native_candidates/xml_bench.obs  obc -src ... -lib xml,gen_collect
python3 nc_run.py <bin_dir> <work_dir> default,nojit 11 specs_looped.txt     # also specs_nc / specs_strings / specs_collections / specs_docs / specs_alloc
```
`<bin_dir>` holds `obc`/`obr` with `lib/` beside it. `specs_docs.txt` takes absolute paths to the 5 MB documents (the files used were the 5 MB `big.json`/`big.xml`, 40k items, kept on the box in `~/tcocmp/ops`; `suite/gen_json.py` makes comparable ones).
Profiling: `sudo perf record -F 4000 obr ...` (the box has `perf_event_paranoid=4`), `OBJECK_GC_STATS=1`, and an `-DOBJECK_INSTR_PROFILE` obr with `tools/perf/instr_profile_report.py`.
