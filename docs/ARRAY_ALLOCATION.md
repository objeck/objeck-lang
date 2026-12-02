# Array allocation: why arrays are old-generation, what it cost, and what was changed

Written 2026-12-01 against master `544f83322e` (the 2026.12.0 bump), branch `perf/array-nursery`.
It answers the allocator question raised by `docs/NATIVE_CANDIDATES.md` on branch
`perf/native-candidates` (item 11, "array allocation in the nursery"): a `Char[8]` cost 110 to 136 ns
against 41 to 49 ns for an object, and every `String` makes arrays.

**Outcome.** Arrays stay in the old generation and still never move. Most of the cost was not the
old generation itself. It was three things in the old-generation path, all fixed here without
changing what the collector marks, moves or frees, and without changing how an array is allocated:

1. the free-block cache was thrown away at almost every major collection, so a loop of small
   arrays paid `calloc` and `free` for every array;
2. the sweep took a lock for every block it freed and did two atomic updates per dead object;
3. the three mark threads took one shared lock around every membership test.

Measured on Linux x64 (section 4): `Char[8]` 136 to 72 ns, a string literal 528 to 338 ns, the
5 MB JSON parse 1.10 to 1.02 s, the 5 MB XML parse 1.94 to 1.76 s, binarytrees unchanged (2 to 3%
faster, inside its spread), 4 to 16 threads allocating arrays at once 6 to 10% faster in wall time. Moving small arrays into the nursery
is **not** done; section 5 says why and what it would take.

## 1. What the code does

`MemoryManager::AllocateObject` bump-allocates an object in the 128 MB nursery with a
compare-and-swap on `young_offset` (the AMD64 and ARM64 JITs do the same inline for
`NEW_OBJ_INST`). A minor collection copies the survivors into individually allocated
old-generation blocks, leaves a forwarding address in the nursery header and rewrites every
reference it can type or validate.

`MemoryManager::AllocateArray` never uses the nursery. Every array is a `calloc`ed block (or a
cached one, see below) entered in `old_generation`, an open-addressing set of block addresses
(`ptr_set.h`). The set exists because the collector tests untyped words (operand stacks, JIT
temporaries) that may not be pointers, and membership has to be decidable without dereferencing
the candidate.

Dead old-generation blocks are found only by a major collection, which pushes them on
`free_buckets`, one intrusive list per size class (`size_class.h`, four classes per power of two).
An allocation pops its class's list before it calls `calloc`.

A consequence worth knowing when reading numbers: an array allocation is charged its payload bytes
against the heap threshold (`mem_max_size`, 8 MB to start, then twice the live heap), and a
`Char[8]` on Linux is 132 payload bytes (the three header words are counted as 24 *characters*,
4 bytes each) in a 160-byte block. A loop that only allocates small arrays therefore runs a major
collection about every 63,000 arrays and never a minor one.

## 2. Why arrays are old-generation only

It is a decision made after two failed attempts, and later code was built on it.

* `92e0287c67` (2026-02-18) put objects **and arrays** in the nursery. `e93b2b6b09` (2026-02-24)
  turned the bump allocator off again: promotion could not update every root.
* `16aee7aaeb` (2026-04-01) turned it on again for both. `738db56cfc` (2026-04-02) turned it off:
  `xml_2.obs` crashed on a Nil dereference in CI, and the commit names the cause, "array interior
  pointers and interpreter temp values are missed during young to old forwarding".
* `0ce0c55ad7` (2026-04-02) enabled the nursery **for objects only**. `AllocateArray` kept the
  comment "bump allocator disabled: promotion/fixup cannot safely update all root locations".

Since then "an array never moves" has become a rule that other code depends on:

| Where | What relies on it |
|---|---|
| `lib_api.h` (`APITools_Parked`) | The published contract for native libraries: "Arrays are allocated in the old generation and never move, so a pointer into an argument array's data stays valid" while the thread is parked and a collection runs. 12 library sources take raw array or string data pointers (193 call sites), 37 parked scopes. `lib/sdl/sdl.cpp` plays audio from an argument `Byte[]` on another thread while parked. Third-party libraries built against `lib_api.h` rely on it too. |
| `memory.h` `IsYoungObjectStart`, `CheckObject` | The fix for #816 (a stale nursery address marked in the middle of another object): a nursery address is accepted from a conservative scan only if its header names a loaded class and the block's size word equals that class's size. "The nursery holds objects only" is the premise. An array has no class pointer to check against a table, and its payload is program data that can imitate a header. |
| `common.cpp` traps | 77 blocking regions and 35 array allocations. Some were written for a moving array (`FileInByteAry` re-roots the array on the operand stack and reads into a C buffer), others hold `array + 3` across the region. Every one would need an audit. |
| `AllocateObjectNative`, `APITools_SetObjectValue` | A native library's stores run no write barrier, so everything a library allocates is old. The same would have to hold for arrays, by a flag on the allocation callback. |
| `ScanDirtyObject`, closure capture blocks | A capture block is a `BYTE_ARY_TYPE` array that is "always old"; its dirty-scan and fixup paths assume it. |
| Both JITs | Element stores emit the write barrier on the array ("an always old-gen array"); nothing there breaks if the array is young, since the barrier's fast path already skips a young holder. Not audited beyond that. |

Leftovers of the earlier design are still in the collector: the promotion walk sizes arrays as well
as objects, and `ScanDirtyObject` has an `IsYoung` branch for array fields that can no longer fire.

## 3. Where the time went (measured)

`perf record` on the Ubuntu box (i9-14900HX, P-cores), master build, percentages of CPU samples.

`Char->New[8]` in a loop, 20M arrays (`arr_bench.obe char8`), 316 major collections:

| | share |
|---|---|
| `pthread_mutex_lock` + `unlock` (two pairs per allocation, one per freed block) | 26.6% |
| `MemoryManager::CollectMemory` (the sweep; most of it two lock-prefixed counter updates per dead block) | 17.1% |
| `calloc`, `malloc`, `free` (the cache had been cleared) | 24.0% |
| `AllocateArray` + `GetMemory` (set insert, header) | 11.8% |
| JIT callback, dimension pop, compiled loop | the rest |

The `calloc`/`free` line is the surprise. After each major the sweep cleared the whole cache when it
held more bytes than the heap threshold. The cache counts whole blocks (160 bytes for a `Char[8]`)
and the threshold counts payload (132), so a loop that allocates one threshold's worth of small
arrays between majors always freed more than a threshold's worth of blocks: the cache was emptied at
every major and refilled by `calloc` one array at a time. Whether a program hits this depends on
how much else is live, which is why the same loop measured 110 ns in `nc_bench` (cache kept) and
136 ns in `arr_bench` (cache cleared).

5 MB JSON parse (`json_bench.obe parse`), 7 majors, no minors, 1.79M objects promoted:

| | share |
|---|---|
| `CollectMemory` (promotion walk, old sweep, flag clearing over the whole old generation) | 17.6% |
| `pthread_mutex_lock` + `unlock` | 9.4%, two thirds of it called from `CheckObject` in the mark threads |
| `FixupMemory` + `FixupObject` | 8.4% |
| marking (`CheckObject`, `CheckMemory`, `MarkMemory`, `ScanDirtyObject`) | about 8% |
| `calloc`/`malloc` | about 5% |
| `AllocateArray` + `AllocateObject` | 3.6% |

The parse builds a document, so nearly everything it allocates survives. A nursery does not help
such a program: a survivor allocated in the nursery is copied (a `calloc`, a `memcpy`, a set
insert and a fixup pass) where an array allocated old is simply already there. What the parse pays
for is promotion and three whole-heap passes per major, plus the mark threads' lock.

## 4. What was changed, and what it measured

All in `core/vm/arch/memory.cpp` and `memory.h`. Nothing about what is marked, moved, promoted or
freed changes, no JIT, interpreter, trap or library code is touched, and an allocation takes the
same two locks in the same order as before.

1. **The free-block cache is kept while one thread is using it.** The sweep still clears it when
   it holds more than the heap threshold, unless (a) it holds no more than twice the bytes of
   cacheable blocks the program asked for since the previous major collection
   (`free_memory_cache_demand`) and (b) allocations are not queueing (item 2). The old rule
   cleared a strict superset of the times the new one does, so this never frees a cache the old
   rule kept. A cache the next cycle does not draw on is freed one major later than before, which
   is the cost: after a change of block sizes, up to one cycle's garbage stays cached for one
   more cycle (the new test, which changes sizes on purpose, peaks at 47 MB RSS against 36 MB;
   the `nc_bench` rows 29 to 31 MB against 25 to 26 MB; every other row below is unchanged).
2. **Not when threads are allocating at once.** With 4 to 16 threads doing nothing but allocating
   arrays, keeping the cache cost up to 8% more time and 26% more CPU than clearing it (the
   likely reason, not established: cached blocks come back in sweep order, so threads allocating
   at once are handed neighbouring blocks, where the C allocator gives each thread memory of its
   own). Every sixteenth old-generation allocation of a thread now tries `allocated_lock` before
   it locks it and records whether it was held (`LockForOldAllocation`). In that test 28% to 52%
   of the tries found it held; with one allocating thread none does, however many other threads
   exist. When more than one in sixteen did, the sweep applies the old rule.
3. **The sweep takes the free-list lock once**, around its loop, where `AddFreeMemory` took it for
   every block it cached, and adds the dead bytes up in locals where it did an atomic subtraction
   (and the cache an atomic addition) per dead object, in the nursery walk too.
   `free_memory_cache_size` is a plain word under `free_memory_cache_lock`.
4. **The mark phase reads `old_generation` without a lock.** Every `IsAllocated` call in the mark
   threads took `allocated_lock` (twice per reference for an array, through `GetClassMapping`).
   The set changes only in an allocation, made by a mutator, and in the sweep, made by the
   collecting thread after the mark threads have joined; with the world stopped the mark threads
   read a set nobody writes. The heap verifier already read it that way. Checked: no blocking
   region in the VM (83) and no `APITools_Parked` scope in the libraries (37) allocates, and
   ThreadSanitizer builds of both VMs report the same five sites before and after
   (`old_allocation_size` written under the lock and read without it in `AllocateObject`, flag
   words in `IsOldGen`, `StackInstr` patching), none of them on the set or the free lists.

**Tried and not kept.** Taking the cached block and registering it under one lock instead of two
made a single thread faster still (`Char[8]` 56 ns, 0.41 of master) and was the first version
validated, but with several threads allocating it was 26% to 35% slower than master in wall
time: an allocation that finds no cached block takes the same lock twice. Free lists kept as
arrays beside the heap (so the lock is not held across a read of a cold block) and a try-lock on
the cache were measured too and bought nothing. The allocation path was put back as it is in
master.

Linux x64, Ubuntu box (i9-14900HX, pinned to the P-cores), `arr_run.py`: base and new VM run
alternately 11 times, median CPU time with min, max and spread ((max - min) / median). Per-element
rows are (run - run with 0 repetitions) / elements. Outputs of both VMs were compared on every run
and never differed. The new VM is the binary the tests below ran.

| Case | base | new | new / base | spread base / new |
|---|---|---|---|---|
| `Char->New[8]` | 136.3 ns | 71.5 ns | 0.52 | 7% / 7% |
| `Byte->New[8]` | 122.2 ns | 60.1 ns | 0.49 | 3% / 6% |
| `Int->New[8]` | 129.8 ns | 63.9 ns | 0.49 | 7% / 21% |
| `Float->New[8]` | 127.5 ns | 65.1 ns | 0.51 | 3% / 18% |
| `Base->New[8]` (reference array) | 131.1 ns | 66.5 ns | 0.51 | 2% / 2% |
| `Char->New[256]` | 235.4 ns | 132.4 ns | 0.56 | 11% / 17% |
| `IntRef->New(i)` (nursery object, control) | 41.2 ns | 40.2 ns | 0.98 | 12% / 16% |
| `Blob17->New()` (nursery object the size of a `Char[8]`) | 46.5 ns | 44.9 ns | 0.97 | 6% / 10% |
| string literal `"abcdefgh"` | 527.8 ns | 337.9 ns | 0.64 | 6% / 4% |
| `String->New()` | 180.8 ns | 113.6 ns | 0.63 | 7% / 8% |
| `a + b` (two short strings) | 459.3 ns | 331.5 ns | 0.72 | 4% / 6% |
| `Int->ToString()` | 378.0 ns | 306.9 ns | 0.81 | 3% / 3% |
| `String->New()`, every 16th kept | 180.0 ns | 115.8 ns | 0.64 | 7% / 7% |
| JSON parse, 5.43 MB | 1101 ms | 1018 ms | 0.92 | 4% / 3% |
| XML parse, 5.09 MB | 1936 ms | 1759 ms | 0.91 | 3% / 4% |
| JSON parse + 2 serializations | 2052 ms | 1878 ms | 0.92 | 3% / 2% |
| binarytrees 16 | 1592 ms | 1556 ms | 0.98 | 6% / 9% |
| binarytrees 18 | 7609 ms | 7374 ms | 0.97 | 8% / 7% |

The same loop in `nc_bench` (the program NATIVE_CANDIDATES measured, where more is live and the
old rule happened to keep the cache) shows what the sweep work alone is worth:

| Case | base | new | new / base | spread base / new |
|---|---|---|---|---|
| `Char->New[8]` (`l_newchar8`) | 110.8 ns | 91.9 ns | 0.83 | 5% / 3% |
| `String->New(Char[8])` | 318.1 ns | 289.5 ns | 0.91 | 3% / 9% |
| `Split(',')`, per call (8 fields) | 1688 ns | 1514 ns | 0.90 | 4% / 2% |
| `SubString(10, 5)` | 188.1 ns | 171.7 ns | 0.91 | 9% / 4% |

Threads allocating at once (`arr_mt_bench.obe <threads> <iterations>`: each thread allocates a
`Char[8]` and an `Int[16]` per iteration; the totals are equal across the rows with 4 threads
and more). CPU is summed over the threads; wall is the elapsed time:

| Case | CPU base | CPU new | new / base | wall base | wall new | new / base |
|---|---|---|---|---|---|---|
| 1 worker thread, 2M iterations | 557 ms | 288 ms | 0.52 | 549 ms | 281 ms | 0.51 |
| 4 threads, 1M each | 6727 ms | 6880 ms | 1.02 | 2278 ms | 2135 ms | 0.94 |
| 8 threads, 500k each | 14768 ms | 14455 ms | 0.98 | 2561 ms | 2299 ms | 0.90 |
| 16 threads, 250k each | 29896 ms | 29738 ms | 0.99 | 2614 ms | 2392 ms | 0.92 |

Array allocation does not scale with threads before or after: four threads take as long as one
does for the same number of arrays, because every array is registered under `allocated_lock` and
a third of the time is the kernel's futex queue (`perf`: `native_queued_spin_lock_slowpath`
28% to 36%). That is the next thing to fix (section 6), and it is why the cache rule steps aside
there.

`OBJECK_GC_STATS=1` reports the same collections and the same promotions before and after (JSON
parse 7 majors, 0 minors, 1,788,988 objects promoted; XML parse 9 majors, 1,370,927 promoted; the
`Char[8]` loop 316 majors), since nothing about when to collect or what survives changed. The
pauses are shorter: the `Char[8]` loop's median major 3.64 ms to 0.80 ms; the XML parse's median
22 ms to 12 ms and longest 407 ms to 316 ms; the JSON parse's longest 464 ms to 233 ms in one
pair of runs and 302 ms to 250 ms in another. Peak RSS of the two parses is unchanged (482 MB and
653 MB).

Windows x64 (this PC, MSVC Release, a base `obr.exe` built from master beside the new one, the
same driver logic on wall time, 11 alternating runs). **The machine was running other builds and
tests throughout, so the spread is large and only the direction and rough size are evidence**
(the whole-program rows moved by less than their spread):

| Case | base | new | new / base | spread base / new |
|---|---|---|---|---|
| `Char->New[8]` | 206.6 ns | 110.1 ns | 0.53 | 24% / 32% |
| `Byte->New[8]` | 182.7 ns | 78.8 ns | 0.43 | 21% / 44% |
| `Int->New[8]` | 232.4 ns | 120.2 ns | 0.52 | 21% / 37% |
| `Float->New[8]` | 233.1 ns | 119.8 ns | 0.51 | 16% / 52% |
| `Base->New[8]` | 188.4 ns | 94.2 ns | 0.50 | 28% / 65% |
| `Char->New[256]` | 527.2 ns | 229.8 ns | 0.44 | 23% / 62% |
| `IntRef->New(i)` (control) | 32.9 ns | 30.4 ns | 0.92 | 23% / 39% |
| `Blob17->New()` (control) | 35.3 ns | 33.5 ns | 0.95 | 61% / 41% |
| string literal | 775.6 ns | 516.2 ns | 0.67 | 18% / 38% |
| `String->New()` | 227.9 ns | 145.0 ns | 0.64 | 26% / 40% |
| `a + b` | 924.3 ns | 703.3 ns | 0.76 | 40% / 30% |
| `Int->ToString()` | 1190.7 ns | 934.6 ns | 0.79 | 19% / 13% |
| `String->New()`, every 16th kept | 308.3 ns | 178.3 ns | 0.58 | 15% / 29% |
| JSON parse, 5.43 MB | 1506 ms | 1492 ms | 0.99 | 50% / 38% |
| XML parse, 5.09 MB | 4711 ms | 4586 ms | 0.97 | 10% / 18% |
| binarytrees 16 | 1890 ms | 1884 ms | 1.00 | 44% / 19% |

### Tests

* New regression program `programs/regression/gc_array_free_cache.obs`: one size across many
  majors, a second size (the first cache is abandoned and freed), the first again, four threads
  allocating both sizes while each keeps a ring of live arrays, and a check that a reused block
  is zeroed. A VM built without the zeroing fails it ("a new array is zeroed"), the base VM
  passes it: it guards the allocator's correctness, not its speed.
* Linux x64, `tools/cicd/local_linux.sh` on the commit: regression 1282 passed, 0 failed; the same
  with `OBJECK_JIT_THRESHOLD=1`; `run_vm_flag_tests.py` 1147 passed. (Its `runtime_deps.json` check
  fails on this box, which lacks the OpenCV and ONNX libraries; unrelated.)
* Linux x64, the suite again (1,291 programs, 8 shards) in six more modes:

  | Mode | Result |
  |---|---|
  | `--jit=off` (400 s per test) | 1282 passed, 0 failed |
  | `--gc-threshold=64k` | 1280 passed, 0 failed |
  | `--gc-threshold=64k --jit=off` (400 s) | 1280 passed, 0 failed |
  | `OBJECK_GC_VERIFY=1 OBJECK_NURSERY=256k` (400 s) | 1282 passed, 0 failed, no verifier report |
  | the same with `OBJECK_JIT_THRESHOLD=1` | 1282 passed, 0 failed, no verifier report |
  | `OBJECK_GC_VERIFY=checkmark OBJECK_NURSERY=64k` (60 s) | 1265 passed, 17 failed: in master too, below |

  **The 17 under `checkmark` at a 64k nursery are in master.** Nine are verifier aborts: the base
  VM aborts in the same programs with the same number of report lines
  (`agent_bounded_tool_cancel_test`, `nlp_onnx_layers`, `query_catalog_concurrent`,
  `query_source_archive`, `_filesystem`, `_ml`, `_vision`, `_xlsx`, `query_url_cache_processes`).
  Each is "B2 ... (minor, before): array ... class='object array, or an Int array a native
  allocated' field=k value=0x1: typed reference is not a heap object": an `INT_TYPE` array
  holding small integers. Not caused or changed by this work, and not seen at
  `OBJECK_GC_VERIFY=1`; it wants its own look (a verifier false positive on an `Int` array a trap
  allocated, or a real mistyped array). The other eight run out of the 60 s budget on both VMs
  alike, because the verifier walks the heap at every 64k of allocation (run alone, base / new:
  `core_thread_gc_stress` 470 s / 487 s, `mcp_cancel_before_validation_test` 334 s / 340 s,
  `jit_closure_call_in_creating_frame` 236 s / 231 s, `gc_minor_closure_capture` 214 s / 204 s,
  `gc_minor_str_array_literal` 120 s / 119 s, `ml_vector_parallel_full` 779 s / 794 s, all
  passing; `collect_hash_open` and `gc_deep_chain` over 900 s on both). Those per-test
  comparisons were made on the first version of this change; the final one fails the same 17.
* Windows x64 (this PC, MSVC, `deploy_windows.cmd x64` of the branch, the suite in 8 shards):

  | Mode | Result |
  |---|---|
  | default | 1267 passed, 8 failed |
  | `OBJECK_JIT_THRESHOLD=1` | 1266 passed, 9 failed |
  | `--jit=off` | 1265 passed, 10 failed |
  | `--gc-threshold=64k` | 1264 passed, 9 failed |
  | `OBJECK_GC_VERIFY=checkmark OBJECK_NURSERY=64k` | 1244 passed, 31 failed |

  Outside the verifier mode every failure is one of ten loopback HTTP, TLS, WebSocket or socket
  tests; this machine filters loopback traffic, a known cause of exactly these. Run one at a time
  on an `obr.exe` built from master, eight of them fail there too (`static_files_test`,
  `http_request_hardening`, `ai_hub_client`, `http_redirect_credentials`, `http_stream_to_file`,
  `socket_graceful_close_test`, `tls_concurrent_connections`, `websocket_handshake`), and the
  other two fail now and then on either VM: `socket_graceful_close_peer_eof` in 2 of 8 runs on
  master's VM and 4 of 8 on the new one, `socket_server_stop_exit_time` (a parent that runs
  children) in 5 of 32 runs with master's VM as the parent and 4 of 32 with the new one. In the
  verifier mode the rest are the B2 aborts described above (13 programs here; the seven compared
  give the same report lines on master's VM, or pass on both when run alone) and five GC and
  thread tests over the 300 s budget, which were not rerun on Windows.
* ThreadSanitizer (g++ `-fsanitize=thread`), base and new VM, on `core_thread_gc_stress`,
  `gc_mt_small_nursery_stress`, `minor_gc_stress`, `spawn_gc_stress`, `jit_gc_stress`,
  `gc_array_free_cache`, `virtual_dispatch_threads` and `thread_join_handles` with
  `--nursery=256k`: the same five report sites in both (item 4), none in `PtrSet`, `IsAllocated`,
  the free lists or the new counters.

**Not verified:** Linux ARM64, macOS ARM64 and Windows ARM64 (the change is portable C++ in the
collector and touches neither JIT, but none of the three was built or run; `TryEnterCriticalSection`
and `pthread_mutex_trylock` are the only new calls, both already used by the collector); the
debugger (`obd` compiles the same `memory.cpp` and built on both platforms; its tests were not
run); the nightly stress configurations beyond the modes listed; the one-in-sixteen threshold on
anything but the thread benchmark above, which ran on Linux only (on Windows `allocated_lock` is
a critical section, which spins before it sleeps, so the share of tries that find it held will
differ).

## 5. Moving small arrays into the nursery: what it would take, and why it was not done

Measured ceiling first. An object with the same block size as a `Char[8]` (`Blob17`, 17 `Int`
fields, allocated through the JIT's inline nursery path) costs 45 ns. After this change a
`Char[8]` costs 72 ns. That gap is what moving arrays could still win on a loop of
short-lived arrays, less the cost of an allocation callback (arrays are not allocated inline). For
arrays that survive, the nursery costs more than it saves (section 3).

What it would take:

1. **Validity of conservative candidates.** `IsYoungObjectStart` cannot vouch for an array. The
   sound replacement is a side table of block starts for the nursery (one bit per word, 2 MB for
   128 MB), set by every allocator including both JITs' inline paths, or rebuilt by a linear walk
   at the start of each collection. It would also replace the class-table check for objects.
2. **The native contract.** Either `lib_api.h` changes (every library, including third-party
   ones, re-reads array pointers after a parked scope and never hands one to another thread), or
   arrays that reach a native call are old. The second needs the array to be old *before* it is
   passed, and a young array cannot be made old in place without a collection, so it means
   "allocated old by a rule the compiler can apply", which loses the strings this is for.
3. **Every trap that holds `array + 3`** across an allocation that may collect or across a
   blocking region: audit all of `common.cpp`, convert to the re-root pattern or to a C buffer.
4. **Unbarriered stores of an array reference** into an object that may be old, in C++ (traps that
   build a `String` around an array, `APITools_SetObjectValue`): each needs the barrier or an
   old array.
5. **Fixup coverage for array references** in every root kind (typed frames already treat
   `*_ARY_PARM` like `OBJ_PARM`; the untyped ones go through `ForwardedAddr`, which is generic).
   This is what failed twice in 2026; the root model has been rebuilt since
   ([GC_ROOTS_DESIGN.md](GC_ROOTS_DESIGN.md)), so it is plausible now, and it is where the test
   effort would go: `OBJECK_GC_VERIFY=checkmark` at small nursery sizes, the `tools/gc_roots`
   generator extended to arrays, both JITs, all five platforms.
6. **A size cap** (a few hundred bytes), since copying a large array out of the nursery costs more
   than allocating it old.

A design that keeps arrays where they are but makes their death cheap (a "young" flag on
old-generation array blocks, a list of them freed by a minor collection, promotion in place) was
considered and set aside: it moves nothing, so it keeps the native contract, but it also keeps the
allocation cost, and a collection of dead arrays costs the same per array whether it is called
minor or major. It helps only programs with a large live heap and many short-lived arrays, and
they are better served by reducing the per-major whole-heap passes listed in section 6.

**Decision:** not now. The remaining gain is bounded by the gap above on temporaries, it is
negative for survivors, and the change breaks a published native-library contract and reopens the
class of bug behind #816 and the two reverted attempts. The fixes in section 4 needed
none of that.

## 6. What is left on the table (not done here)

Measured in the profiles above, in the order they showed up:

* **Whole-heap passes per collection.** A minor collection clears the mark bit of every
  old-generation object (`CollectMemory`, "Minor GC: just clear mark bits"), touching every old
  header. A major runs the sweep, then `FixupObject` on every old object, then (when the dirty
  list overflowed, which the JSON parse does) a third pass to clear `GC_RSET_BIT`. Each is a cache
  miss per object in hash order.
* **`Char[]` over-allocation.** The array header (`size`, `dim`, the dimensions) is counted in
  elements, so a `Char[]` reserves 96 bytes for a 24-byte header on Linux and macOS (48 on
  Windows). A `Char[8]` is 132 payload bytes where 60 would do. Fixing it means changing every
  caller that computes `count + (dim + 2) * sizeof(size_t)` for a `CHAR_ARY_TYPE` allocation
  (interpreter, JIT callback, the traps that build strings), and the slack may be hiding small overruns, so it
  wants its own change with the regression suite under the heap verifier.
* **The allocation locks.** An array allocation takes two uncontended locks (the free lists, then
  the set), about a third of what it now costs, and with several threads allocating the second
  one is the whole story: no speedup from threads at all (section 4). Merging the two was
  measured and made that worse. What would help is per-thread free lists and batched
  registration; the set must be complete before any collection reads it, so the batches have to
  be flushed inside the stop-the-world handshake.
* **`String` construction.** `String->New(Char[])` allocates three arrays; a literal costs
  338 ns after this change. That is item 1 of NATIVE_CANDIDATES.md and is
  independent of the allocator.

## 7. Reproducing

```
programs/tests/perf/array_alloc/arr_bench.obs      the micro-benchmarks
programs/tests/perf/array_alloc/arr_mt_bench.obs   the same from several threads
programs/tests/perf/array_alloc/arr_run.py         interleaved A/B driver (Linux): median, min, max, ratio
programs/tests/perf/array_alloc/specs.txt          the single-thread rows (its JSON and XML paths are the Ubuntu box's)
programs/tests/perf/array_alloc/specs_mt.txt       the thread rows
json_bench.obs, xml_bench.obs and the 5 MB inputs  on branch perf/native-candidates
                                                   (programs/tests/perf/native_candidates)
```

`python3 arr_run.py 11 specs.txt base=<obr> new=<obr> --cpus 0-15` with `OBJECK_LIB_PATH` set.
`OBJECK_GC_STATS=1` prints the collection counts and pauses of a run.
