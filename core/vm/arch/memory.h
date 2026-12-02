/***************************************************************************
 * Implements a caching "mark and sweep" collector
 *
 * Copyright (c) 2025, Randy Hollines
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 * - Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 * - Redistributions in binary form must reproduce the above copyright
 * notice, this list of conditions and the following disclaimer in
 * the documentation and/or other materials provided with the distribution.
 * - Neither the name of the Objeck Team nor the names of its
 * contributors may be used to endorse or promote products derived
 * from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED
 * TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 *  PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
 * LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
 * NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 ***************************************************************************/

#pragma once


#include "../common.h"
#include "ptr_set.h"
#include "size_class.h"
#include <algorithm>
#include <random>
#include <atomic>
#include <chrono>
#include <mutex>
#include <unordered_map>
#ifndef _WIN32
#include <sys/mman.h>
#endif

// basic VM tuning parameters

#define MEM_START_MAX 4096 * 2048

// after a major collection the next one waits until the heap reaches this many
// times its live size (see CollectMemory)
#define GC_HEAP_GROWTH 2

// a threshold given with --gc-threshold holds while a major collection leaves at
// least 1/GC_FIXED_HEADROOM_DIV of it free for new allocation (see CollectMemory)
#define GC_FIXED_HEADROOM_DIV 4

#define EXTRA_BUF_SIZE 3
#define MARKED_FLAG -1
#define SIZE_OR_CLS -2
#define TYPE -3

// JIT_TMP_LOOK_BACK, the untyped words scanned beside every compiled frame,
// comes from the frame layout the backends and the collector share
#include "jit/jit_frame_layout.h"

#define ALIGN_POOL_MAX (1 << 22)

// Generational GC: bit-packing in MARKED_FLAG slot
// Bit 0:    Mark bit (existing)
// Bit 1:    Old generation flag (0=young, 1=old)
// Bit 2:    Remembered-set flag (0=not in rset, 1=in rset)
// Bit 3:    Closure captures traced this collection (closure capture blocks only)
#define GC_MARK_BIT    0x1ULL
#define GC_OLD_BIT     0x2ULL
#define GC_RSET_BIT    0x4ULL
#define GC_TRACED_BIT  0x8ULL

// Young generation bump allocator sizing
#define YOUNG_REGION_SIZE  (128 * 1024 * 1024)  // 128MB young region
// Max dirty old-gen objects tracked. Past this the write barrier stops recording and the
// next minor collection scans the whole old generation instead, a path a normal program
// seldom reaches. -DOBJECK_DIRTY_LIST_MAX=64 builds a VM that reaches it constantly, to
// test it (programs/regression/dirty_list_overflow.sh). The default is unchanged.
#ifdef OBJECK_DIRTY_LIST_MAX
#define DIRTY_LIST_MAX     OBJECK_DIRTY_LIST_MAX
#else
#define DIRTY_LIST_MAX     65536
#endif

// Peak resident set size (peak working set on Windows) of this process in bytes,
// 0 if unavailable. Defined in common.cpp beside the current-RSS reader.
size_t GetProcessPeakResidentBytes();

// used to monitor the state of active stack frames
struct StackFrameMonitor {
  StackFrame** call_stack;
  long* call_stack_pos;
  StackFrame** cur_frame;
  // operand stack tracking for young-gen fixup across threads
  size_t* op_stack;
  size_t* stack_pos;
  // the thread that owns this monitor (MemoryManager::CurrentThreadId)
  uintptr_t thread_id;
};

// holders
struct CollectionInfo {
  size_t* op_stack;
  size_t stack_pos;
};

class RefMap;

// The captures declared for the lambda a function value's id names, none for an
// id that names no class. The collector reads the id from memory: a local or a
// field declared as a function holds whatever the program stored, and an id of a
// class that does not exist was a null class read during marking (found by the
// mutation campaign).
inline std::pair<int, StackDclr**> ClosureDeclarationsOf(StackProgram* prgm, long cls_id, int mthd_id) {
  StackClass* cls = prgm->GetClass(cls_id);
  return cls ? cls->GetClosureDeclarations(mthd_id) : std::pair<int, StackDclr**>(0, nullptr);
}

class MemoryManager {
  static bool initialized;
  static StackProgram* prgm;
  static std::unordered_set<StackFrameMonitor*> pda_monitors; // deleted elsewhere
  static std::unordered_set<StackFrame**> pda_frames;
  // A spawning thread's self/param live as raw pointers in a heap ThreadHolder until
  // the child wires its own scannable roots in Execute. Each entry is the address of
  // such a slot (&holder->self / &holder->param). The moving collector marks AND
  // relocates these across any collection during the spawn handoff; without it a
  // promotion mid-spawn leaves the child a stale self/param that a later minor GC
  // marks-but-cannot-forward -> a bare GC mark bit written into a root -> AV.
  static std::unordered_set<size_t**> pending_thread_roots;
  static std::vector<StackFrame*> jit_frames; // deleted elsewhere
  // Free-list cache: one intrusive singly-linked list per size class (see
  // size_class.h), from 16 bytes to ALIGN_POOL_MAX. Each cached block keeps its
  // usable size in word [0] and the next-free pointer in word [1] (cleared on
  // reuse), so caching a freed block needs no separate node allocation. Every
  // block in a list is at least its class's size, so a request takes the head of
  // its list without searching it.
  static const size_t FREE_POOL_COUNT = size_class::Count(ALIGN_POOL_MAX);
  static_assert(size_class::Size(FREE_POOL_COUNT - 1) == ALIGN_POOL_MAX,
                "the last size class must be ALIGN_POOL_MAX");
  // The next-free link lives in word [1], the block's first usable word, so a
  // cached block needs at least one usable word; smaller ones are freed instead.
  static_assert(size_class::MIN_SIZE >= sizeof(size_t),
                "the free-list link needs one usable word in a cached block");
  static size_t* free_buckets[FREE_POOL_COUNT];
  // The lists and both counts below are guarded by 'free_memory_cache_lock'.
  static size_t free_memory_cache_size;
  // Bytes of cacheable blocks asked for since the last major collection, hits and
  // misses alike: what the sweep weighs the cache against (CollectMemory).
  static size_t free_memory_cache_demand;

  // Young generation: contiguous bump-allocated region. YOUNG_REGION_SIZE bytes are
  // always reserved, and on Windows only young_region_size of that is committed
  // (#841); young_region_size is the usable LIMIT (--nursery /
  // OBJECK_NURSERY), which every bump path (AllocateObject, the JIT inline
  // allocator) compares against. The collector walks [0, young_offset), and
  // young_offset never passes the limit, so nothing else depends on the limit.
  static uint8_t* young_region;
  static size_t young_region_size;
  static size_t nursery_size_request;  // 0 = YOUNG_REGION_SIZE
  static std::atomic<size_t> young_offset;

  // Old generation: individually allocated, tracked in an open-addressing set.
  // Not std::unordered_set -- that allocates a node per insert, and the old
  // generation gains one entry per promoted object, so a minor collection paid
  // that allocation once per survivor. On Windows it cost 239.5 ns each against
  // 67.5 ns under g++, more than the object's own calloc (#871). See ptr_set.h.
  static PtrSet old_generation;
  static size_t old_allocation_size;

  // Instance IDs (GetInstanceID): a number assigned the first time an object's ID is
  // asked for, from a counter that never repeats, kept here by the object's address.
  // An ID used to be the address itself, and a minor collection moves young objects,
  // so an object's ID, its BasicCompare HashID and its Compare order all changed when
  // it was promoted: a Hash or Map keyed by such objects lost them. The collector
  // re-keys the table as it moves objects and forgets the dead, so an address reused
  // by a new object never inherits an old ID. Only objects whose ID was asked for
  // have an entry.
  static std::unordered_map<size_t*, INT64_VALUE> instance_ids;
  static std::mutex instance_ids_lock;
  static INT64_VALUE next_instance_id;
  static void RekeyInstanceIds();
  // The caller holds instance_ids_lock (the old-generation sweep, once for all objects).
  static inline void ForgetInstanceId(size_t* mem) {
    if(!instance_ids.empty()) {
      instance_ids.erase(mem);
    }
  }

  // Lock-free dirty list (replaces remembered_set + remembered_set_lock)
  static size_t* dirty_list[DIRTY_LIST_MAX];
  static std::atomic<size_t> dirty_count;

  static std::atomic<bool> minor_gc_mode;

  // Cooperative stop-the-world coordination. The collector frees objects whose
  // roots it cannot see; while other mutator threads run, their in-flight roots
  // (registers / mid-opcode C-locals) aren't on the scannable op-stack, so live
  // objects get collected (use-after-free). Mutators poll SafePoint() at clean
  // points (dispatch loop + allocation) and park while a collection runs, so the
  // marker sees a complete, stable root set. Single-threaded programs never park.
  static std::atomic<long> mutator_count;   // registered mutator threads (incl. main)
  // Threads the program has spawned that have not finished: counted by the parent
  // before the native thread exists and given back as the child's last act, after
  // it has released everything it owns (StackInterpreter::ThreadSpawned /
  // ThreadFinished). Wider than mutator_count at both ends: a child is not a
  // mutator until it registers, and it stops being one (UnregisterMutator) before
  // it removes its roots from the collector's tables. Exit() and the drain at the
  // end of Main read it.
  static std::atomic<long> spawned_threads;
  static std::atomic<long> parked_count;    // mutators currently parked at a safepoint
  static std::atomic<bool> stw_active;      // a collection is in progress
#ifdef _WIN32
  static CRITICAL_SECTION stw_lock;
  static CONDITION_VARIABLE stw_cv;
#else
  static pthread_mutex_t stw_lock;
  static pthread_cond_t stw_cv;
#endif

  // OBJECK_STW_WATCHDOG_MS=<n> (0/unset = off): a collector that has waited more than
  // n ms for the other mutators to park reports, once per process, which threads have
  // not and where they are, then keeps waiting. A native call that blocks without
  // BeginBlocking/EndBlocking otherwise hangs the VM with no output. Read once by
  // Initialize; the off path is the original wait loop.
  static long stw_watchdog_ms;
  // Wait, with stw_lock held, until every other mutator has parked.
  static void WaitForMutatorsToPark();
  static void ReportUnparkedMutators(long waited_ms);

  // LOCK ORDER. A thread that holds one of these and takes another takes them in
  // this order, outermost first; no path takes them the other way round:
  //
  //   marked_sweep_lock            one collector at a time (CollectAllMemory, CollectMinor)
  //   pda_monitor_lock             the root sets: every thread's monitor,
  //   pda_frame_lock                 the registered frames,
  //   pending_thread_root_lock       the mid-spawn and raised-error roots
  //   jit_frame_lock               the compiled frames gathered by the mark phase
  //   allocated_lock               old_generation and the allocation counters
  //   instance_ids_lock            taken by the sweep inside allocated_lock
  //   free_memory_cache_lock       a leaf: nothing is taken inside it
  //
  // stw_lock (the park handshake) is released before any lock below
  // marked_sweep_lock is taken -- the stall watchdog only TRIES pda_monitor_lock
  // inside it -- and gc_stats_lock is a leaf. Who nests what:
  //   - the mark threads hold a root-set lock while they walk it and take
  //     jit_frame_lock (CheckPdaRoots) inside it. They read old_generation
  //     (IsAllocated) without allocated_lock: see IsAllocated;
  //   - the sweep in CollectMemory takes the three root-set locks, in the order
  //     above, and then allocated_lock, and holds all four across the promotion,
  //     the sweep and FixupRoots, which therefore takes none itself;
  //   - a mutator takes one at a time (Add/RemovePdaMethodRoot,
  //     Add/RemovePendingThreadRoot, an allocation's allocated_lock).
  // The sweep takes free_memory_cache_lock once, around its loop over the old
  // generation, inside the locks above; an allocation takes it alone (GetFreeMemory).
  // The sweep once took allocated_lock first and the root-set locks inside it. That
  // could not deadlock only because marking and sweeping never overlap, which
  // ThreadSanitizer and Coverity (CID 1677214) cannot know and a later change could
  // break; one order needs no such argument. A new nested acquisition must fit it.
#ifdef _WIN32
  static CRITICAL_SECTION jit_frame_lock;
  static CRITICAL_SECTION pda_frame_lock;
  static CRITICAL_SECTION pda_monitor_lock;
  static CRITICAL_SECTION pending_thread_root_lock;
  static CRITICAL_SECTION allocated_lock;
  static CRITICAL_SECTION marked_sweep_lock;
  static CRITICAL_SECTION free_memory_cache_lock;
#else
  static pthread_mutex_t pda_monitor_lock;
  static pthread_mutex_t pda_frame_lock;
  static pthread_mutex_t jit_frame_lock;
  static pthread_mutex_t pending_thread_root_lock;
  static pthread_mutex_t allocated_lock;
  static pthread_mutex_t marked_sweep_lock;
  static pthread_mutex_t free_memory_cache_lock;
#endif
    
  // A sample of the old-generation allocations since the last major collection,
  // and how many of the sample found allocated_lock held and had to wait for it:
  // how the sweep tells a program whose threads allocate at once (see the free
  // cache rule in CollectMemory). Both are guarded by allocated_lock.
  static size_t old_allocation_probes;
  static size_t old_allocation_waits;

  // Takes allocated_lock to register a new old-generation block. Every sixteenth
  // call of a thread tries the lock first and records whether it was held; the
  // others just lock, so a thread that does wait pays for the extra try rarely.
  static inline void LockForOldAllocation() {
#ifndef _GC_SERIAL
    static thread_local unsigned calls = 0;
    if((++calls & 15) != 0) {
      MUTEX_LOCK(&allocated_lock);
      return;
    }
#ifdef _WIN32
    if(!TryEnterCriticalSection(&allocated_lock)) {
      EnterCriticalSection(&allocated_lock);
      ++old_allocation_waits;
    }
#else
    if(pthread_mutex_trylock(&allocated_lock)) {
      pthread_mutex_lock(&allocated_lock);
      ++old_allocation_waits;
    }
#endif
    ++old_allocation_probes;
#endif
  }

  // allocation_size is bumped lock-free on the young fast path (AllocateObject and
  // the JIT inline allocator) and under 'allocated_lock' on the old-gen path, so it
  // must be atomic to avoid lost updates that would skew the major-GC trigger (H3).
  static std::atomic<size_t> allocation_size;
  // note: protected by 'allocated_lock'
  static size_t mem_max_size;
  // true when --gc-threshold gave the threshold (mem_fixed_threshold): it then holds
  // as given while the live heap fits under it, and scales with the live heap while
  // it does not (see CollectMemory)
  static bool mem_fixed_size;
  static size_t mem_fixed_threshold;

  // always-on GC cycle counters (exposed via Get*GcCount for runtime diagnostics).
  // Unlike mem_cycle these exist in every build, not just under _MEM_LOGGING.
  static std::atomic<long> minor_gc_count;
  static std::atomic<long> major_gc_count;

  // Phase 3 NICE metrics: collection pause (us), promotion, alloc-at-last-GC snapshot,
  // and lock contention. All written only by a collecting thread; read lock-free.
  static std::atomic<long> gc_pause_last_us;
  static std::atomic<long> gc_pause_max_us;
  static std::atomic<long long> gc_pause_total_us;
  static std::atomic<size_t> gc_promoted_last;
  static std::atomic<size_t> gc_promoted_total;
  // Real bytes copied out of the nursery (headers included). Reporting only: the
  // GC triggers keep counting allocation_size/old_allocation_size as before.
  static std::atomic<size_t> gc_promoted_bytes_total;

  // OBJECK_GC_STATS=1: every collection's pause, measured from the moment the
  // collecting thread owns marked_sweep_lock (so the stop-the-world handshake and
  // the minor dirty-list scan are inside it) until the world is resumed. Kept in
  // a fixed buffer under gc_stats_lock -- a lock the collector never waits on
  // anything else while holding -- and summarized to stderr at exit.
  static const size_t GC_STATS_SAMPLE_MAX = 1 << 20;
  static bool gc_stats_enabled;
  static uint32_t* gc_pause_samples;
  static size_t gc_pause_sample_count;
#ifdef _WIN32
  static CRITICAL_SECTION gc_stats_lock;
#else
  static pthread_mutex_t gc_stats_lock;
#endif
  static void RecordPause(const std::chrono::steady_clock::time_point& start);
  static void PrintGcStats();
  static std::atomic<size_t> gc_alloc_at_last;
  static std::atomic<long> gc_contention;

  // if return true, trace memory otherwise do not
  static inline bool MarkMemory(size_t* mem);

  // Marks a closure capture block reached through a typed function reference and
  // returns true exactly once per collection, for the caller that must trace its
  // captures (#880, #881). The mark bit cannot decide that: a conservative scan
  // (CheckObject on a stale JIT temp or operand-stack word) marks the block without
  // knowing its declarations, and a typed walk that found the bit already set used
  // to skip the captures, so a capture reachable only through the block was freed.
  static inline bool MarkClosureCaptures(size_t* mem);

  // Generational GC helpers
  static inline bool IsYoung(size_t* mem) {
    uint8_t* p = (uint8_t*)mem;
    // acquire pairs with the release fence in AllocateObject's young bump path so a
    // thread that observes the advanced offset also observes the object's header
    // stores (ARM64 weak memory model).
    return p >= young_region && p < young_region + young_offset.load(std::memory_order_acquire);
  }

  // Could this word BE a young object pointer? IsYoung is a bare ADDRESS RANGE
  // test, and every IsAllocated caller is a CONSERVATIVE SCAN of untyped words --
  // operand stacks, JIT temp windows, monitor stacks, a JIT frame's slot 0. A
  // non-pointer that merely lands in the nursery's range therefore passed
  // IsAllocated and was then dereferenced as an object header, which is an
  // access violation inside CheckObject whenever the arithmetic goes somewhere
  // unmapped. ForwardedAddr twenty lines below documents this exact hazard and
  // already guards against it; this is the same predicate.
  //
  // Two requirements, both of which every genuine young object satisfies, so
  // this can only ever reject non-pointers:
  //   - 8-byte aligned. A real object's mem is young_region plus a whole number
  //     of words, and the value that crashed here ended in 0xec.
  //   - at least four words in (the size word plus the three header words every
  //     object starts with), because callers read mem[TYPE], mem[SIZE_OR_CLS] and
  //     mem[MARKED_FLAG], down to mem[-3], before anything else is known.
  static inline bool IsYoungCandidate(size_t* mem) {
    uint8_t* p = (uint8_t*)mem;
    return ((uintptr_t)p & (sizeof(size_t) - 1)) == 0 &&
           p >= young_region + sizeof(size_t) * (1 + EXTRA_BUF_SIZE) &&
           p < young_region + young_offset.load(std::memory_order_acquire);
  }

  // Every StackClass* the program loaded, sorted; built once in Initialize and read-only
  // afterwards. A conservative candidate's class word is checked against it before it
  // is dereferenced (G5).
  static std::vector<StackClass*> class_ptrs;

  static inline bool IsClassPointer(StackClass* cls) {
    return cls && std::binary_search(class_ptrs.begin(), class_ptrs.end(), cls);
  }

  // Bytes an object of inst_size field bytes occupies after its size word: the header
  // words plus its fields, and never fewer than ONE field word. An object's address is
  // the word after its header, so a zero-field object with no field word would point
  // one past its own block. When that object is the last one in the nursery its address
  // equals young_region + young_offset, which every half-open young test (IsYoung,
  // IsYoungCandidate, ForwardedAddr, the write barriers) rejects: the collector never
  // marked, promoted or forwarded it, reset the nursery under it, and the next
  // allocation to reach the end overwrote its header ("zero-field object lost its
  // class", reproducible with --nursery=128k). The pad word keeps every object's
  // address strictly inside its block. AllocateObject, the JIT inline allocator and
  // IsYoungObjectStart must all size objects with this one function.
 public:
  static inline size_t ObjectBlockSize(size_t inst_size) {
    return (inst_size ? inst_size : sizeof(size_t)) + sizeof(size_t) * EXTRA_BUF_SIZE;
  }
 private:

  // Is this young candidate a real object's start? The nursery holds objects only
  // (AllocateArray always allocates in the old generation), and AllocateObject writes
  // each one's allocation size in the word before its three header words. A stale or
  // interior address a conservative scan picks up fails this, where marking it would
  // OR GC_MARK_BIT into the middle of another object (#816: a TreeNode's @right became
  // 1). Call only for an address IsYoungCandidate accepted.
  static inline bool IsYoungObjectStart(size_t* mem, StackClass* cls) {
    // cls came from the candidate's own SIZE_OR_CLS word, so it is only a number
    // until IsClassPointer says otherwise: an interior word whose TYPE slot happens
    // to read NIL_TYPE hands over an arbitrary value (G5).
    if(!IsClassPointer(cls) || (uint8_t*)mem < young_region + sizeof(size_t) * (1 + EXTRA_BUF_SIZE)) {
      return false;
    }
    const long inst_size = cls->GetInstanceMemorySize();
    if(inst_size < 0) {
      return false;
    }
    return mem[-(long)(1 + EXTRA_BUF_SIZE)] == ObjectBlockSize((size_t)inst_size);
  }

  static inline bool IsAllocated(size_t* mem) {
    // The old-generation branch is an exact set lookup, so it cannot alias the
    // way a range test can and needs no extra guard.
    //
    // Called only by the mark phase and the verifier, with the world stopped, and
    // takes no lock: old_generation changes only in an allocation (a mutator, and
    // every mutator is parked) and in the sweep (the collecting thread, after the
    // mark threads have joined), so the mark threads read a set nobody writes. Each
    // caller used to take allocated_lock around this test, twice per reference for
    // an array, and the three mark threads spent their time handing that one lock
    // to each other (docs/ARRAY_ALLOCATION.md).
    return IsYoungCandidate(mem) || old_generation.count(mem);
  }

  static inline bool IsOldGen(size_t* mem) {
    return mem && (mem[MARKED_FLAG] & GC_OLD_BIT);
  }

  // An object's flag word, read while another thread may be storing into it: the
  // mark threads set GC_MARK_BIT and GC_TRACED_BIT in the same objects with a
  // compare-and-swap (MarkMemory, MarkClosureCaptures). A relaxed atomic load is
  // the one instruction a plain read is, and says what the read is: the value is
  // either the word before a concurrent store or after it, and every caller
  // re-checks under its compare-and-swap. As a plain read it was a data race by
  // the C++ rules (ThreadSanitizer, v2026.11.4 soak). _MSC_VER, not _WIN32: see
  // WriteBarrier.
  static inline size_t LoadFlags(const size_t* mem) {
#if defined(_MSC_VER)
    return (size_t)ReadNoFence64((const volatile LONG64*)&mem[MARKED_FLAG]);
#else
    return __atomic_load_n(&mem[MARKED_FLAG], __ATOMIC_RELAXED);
#endif
  }

  // Generational GC fixup helper. Given a slot value, returns the relocated old-gen
  // address if the slot points to a promoted young object, else 0. Conservative scans
  // (operand stacks, JIT temps) pass untyped words here: a non-pointer value that
  // merely aliases the young address range is rejected because its forwarding word
  // won't be a genuine member of old_generation. (Do NOT gate on IsAllocated/IsOldGen:
  // IsAllocated==IsYoung for young-range values and would also misfire on real old-gen
  // pointers whose MARKED_FLAG holds GC_OLD_BIT, not a forwarding address.)
  static inline size_t ForwardedAddr(size_t* ref) {
    uint8_t* p = (uint8_t*)ref;
    // Reading ref[MARKED_FLAG] dereferences the word *below* ref (MARKED_FLAG == -1).
    // Conservative scans (operand stacks, JIT temps) pass untyped words; a non-pointer
    // value that merely aliases the young range -- common on ARM64, whose JIT-temp
    // window overlaps float/scratch slots -- must not fault that read. Require ref to
    // be 8-byte aligned and far enough into the nursery that ref-1 stays mapped, and
    // strictly below the bump offset. A real young object's mem pointer is always
    // young_region + offset + (1 + EXTRA_BUF_SIZE) words, so it passes; stray words
    // pointing at/just past the region edges are rejected before the header read.
    if(((uintptr_t)p & (sizeof(size_t) - 1)) == 0 &&
       p >= young_region + sizeof(size_t) &&
       p < young_region + young_offset.load(std::memory_order_acquire)) {
      const size_t fwd = ref[MARKED_FLAG];
      if(fwd && old_generation.count((size_t*)fwd)) {
        return fwd;
      }
    }
    return 0;
  }

  // Relocate a single slot in place if it holds a pointer to a promoted young object.
  // Safe for conservative scans (operand stacks, JIT temps) of untyped words.
  static inline void FixupSlot(size_t* slot) {
    const size_t fwd = ForwardedAddr((size_t*)*slot);
    if(fwd) {
      *slot = fwd;
    }
  }

  // Relocate a frame's self (mem[0]) only if its object was promoted; see memory.cpp.
  static void FixupSelf(size_t* mem, StackMethod* method);

  static void CollectMinor(size_t* op_stack, size_t stack_pos);
  static void CollectMajor(size_t* op_stack, size_t stack_pos);
  static void ScanDirtyObject(size_t* mem);
  static void FixupObject(size_t* mem);
  static void FixupMemory(size_t* mem, StackDclr** dclrs, const long dcls_size);
  static void FixupRoots(size_t* op_stack, size_t stack_pos);

  // Heap verifier (OBJECK_GC_VERIFY, see memory_verify.cpp). Both stay 0 unless the
  // variable is set, so each hook in the collector costs one predictable branch.
  friend class GcVerifier;
  enum GcVerifyInject { GC_VERIFY_INJECT_NONE = 0, GC_VERIFY_INJECT_FIELD, GC_VERIFY_INJECT_BARRIER, GC_VERIFY_INJECT_MARK,
                        GC_VERIFY_INJECT_TERMINATOR };
  static int gc_verify;
  static int gc_verify_inject;
  static void VerifyInitialize();
  static void VerifyBeforeCollection(bool minor);
  static void VerifyAfterMark();
  static void VerifyNotePromoted(std::vector<size_t*>& promoted);
  static void VerifyAfterCollection(bool minor);
  static void VerifyUnforwarded(size_t* value);
  static bool VerifySkipBarrier(size_t* target_obj);

  // Operand-stack root audit (OBJECK_GC_ROOTS=audit, memory_verify.cpp): checks
  // the reference maps (ref_map.h) against the live stacks at every collection
  static int gc_roots_audit;
  static void RootAuditInitialize();
  static void AuditRoots();
  static RefMap* GetRefMap(StackMethod* method);
  static void AuditWord(size_t value, uint8_t kind, StackMethod* method, long pc, long depth);
  // AMD64 (GC roots phase 3): a compiled frame's TMP_VAL_* slot k, which the
  // collector never reads; the audit reports one that holds an object's address
  static void AuditJitValueSlot(size_t* slot, StackMethod* method, int k);
  struct RootSite {
    StackMethod* method;
    long pc;
    long depth;
  };
  static bool AttributeThread(StackFrameMonitor* monitor, std::vector<uint8_t>& kinds,
                              std::vector<std::pair<StackFrame*, uint8_t> >& andors,
                              std::vector<RootSite>* sites, std::wstring& why);

  // Precise operand-stack roots (memory_verify.cpp, docs/GC_ROOTS_DESIGN.md phase
  // 2): computed by ComputeStackRoots at the start of every collection, with the
  // world stopped and before the mark threads start, and only read after that.
  // A word the reference maps type Int or Float, on a thread whose frames the
  // maps account for, is not a root; nor is an and/or slot typed so.
  static int gc_roots_conservative;
  // Which heap arrays hold references the collector marks and relocates: an
  // object array (INT_TYPE) and an Int array a native allocated (INT_TYPE too),
  // never an Int[] the program allocated (INT_ARY_TYPE, GC roots phase 6),
  // except under OBJECK_GC_ROOTS=conservative, the old guess: the negative
  // control for gc_address_int_array.
  static inline bool ArrayElementsAreRoots(size_t type) {
    return type == instructions::INT_TYPE || type == instructions::NIL_TYPE ||
      (type == instructions::INT_ARY_TYPE && gc_roots_conservative);
  }
  static std::unordered_map<const size_t*, std::vector<bool> > stack_non_refs;
  static std::unordered_set<StackFrame*> andor_non_refs;
  static void ComputeStackRoots();

  // the precise verdicts for one operand stack: null when the whole stack is
  // treated conservatively
  static inline const std::vector<bool>* StackNonRefs(const size_t* op_stack) {
    auto found = stack_non_refs.find(op_stack);
    return found == stack_non_refs.end() ? nullptr : &found->second;
  }

  static inline bool IsStackNonRef(const std::vector<bool>* non_refs, size_t index) {
    return non_refs && index < non_refs->size() && (*non_refs)[index];
  }

  static inline bool IsAndOrNonRef(StackFrame* frame) {
    return andor_non_refs.count(frame) != 0;
  }

#ifdef _MEM_LOGGING
  static ofstream mem_logger;
  static long mem_cycle;
#endif
  
#ifdef _WIN32
  // mark memory
  static unsigned int WINAPI CheckStatic(LPVOID arg);
  static unsigned int WINAPI CheckStack(LPVOID arg);
  static unsigned int WINAPI CheckPdaRoots(LPVOID arg);
  static unsigned int WINAPI CheckJitRoots(LPVOID arg);
  
  // recover memory
  static void CollectAllMemory(size_t* op_stack, size_t stack_pos);
  static unsigned int WINAPI CollectMemory(LPVOID arg);
#else  
  // mark memory
  static void* CheckStatic(void* arg);
  static void* CheckStack(void* arg);
  static void* CheckPdaRoots(void* arg);
  static void* CheckJitRoots(void* arg);
  // recover memory
  static void CollectAllMemory(size_t* op_stack, size_t stack_pos);
  static void* CollectMemory(void* arg);
#endif
    
  static inline StackClass* GetClassMapping(size_t* mem) {
    if(!mem) {
      return nullptr;
    }

    // mark phase only: see IsAllocated for why no lock is taken
    if(IsAllocated(mem) && mem[TYPE] == instructions::MemoryType::NIL_TYPE) {
      // A young candidate's class word is unverified; return only a real class (G5)
      StackClass* cls = (StackClass*)mem[SIZE_OR_CLS];
      return IsClassPointer(cls) ? cls : nullptr;
    }

    return nullptr;
  }

  static size_t* GetMemory(size_t alloc_size);
  static void AddFreeMemory(size_t* raw_mem);
  static size_t* GetFreeMemory(size_t index);
  static void ClearFreeMemory();
  
 public:
  static void Initialize(StackProgram* p, size_t m);
  // VmExit (common.h): end the process with 'status' from any VM thread.
  [[noreturn]] static void Exit(int status);

  static void ThreadSpawned() {
    spawned_threads.fetch_add(1, std::memory_order_acq_rel);
  }

  static void ThreadFinished() {
    spawned_threads.fetch_sub(1, std::memory_order_acq_rel);
  }

  static long SpawnedThreads() {
    return spawned_threads.load(std::memory_order_acquire);
  }
  // test hook: the collector's fatal out-of-memory exit (see memory.cpp)
  [[noreturn]] static void TestCollectorOutOfMemory();
  // The one place the process ends (see memory.cpp): flushes every stream, then exit()
  // when run_teardown, else _Exit.
  [[noreturn]] static void EndProcess(int status, bool run_teardown);
  // Nursery limit for the next Initialize; the caller has validated it
  // (vm_options.h: 64k..128m). 0 restores the default.
  static void SetNurserySize(size_t size) { nursery_size_request = size; }

  // Cooperative stop-the-world API (see field comments above).
  static void RegisterMutator();    // a thread begins executing bytecode
  static void UnregisterMutator();  // a thread finishes executing bytecode
  static void SafePoint();          // poll: park if a collection is in progress
  // An id for the calling thread, recorded in its StackFrameMonitor so the stop-the-world
  // watchdog can pair a registered mutator with its frames.
  static uintptr_t CurrentThreadId();
  // Address of the stop-the-world flag, for the JIT's inline safepoint fast path:
  // the JIT loads this flag and skips the SafePoint() call when no collection is
  // active, so a hot JITed loop pays only a load+test+branch per poll, not a call.
  static void* StwActiveAddr() { return (void*)&stw_active; }
  // Young-gen bump-allocator state addresses for the JIT's inline NEW_OBJ_INST.
  static void* YoungOffsetAddr() { return (void*)&young_offset; }
  static void* YoungRegionAddr() { return (void*)&young_region; }
  static void* YoungRegionSizeAddr() { return (void*)&young_region_size; }
  static void* AllocationSizeAddr() { return (void*)&allocation_size; }
  // Bracket a blocking operation (sleep / join / I/O): the thread's VM state is
  // frozen and scannable, so count it as parked for the duration.
  static void BeginBlocking();
  static void EndBlocking();

  static FLOAT_VALUE GetRandomValue();

  // Runtime statistics, surfaced to Objeck via Runtime->GetProperty("runtime.*").
  // allocation_size is the live tracked heap (sawtooth: climbs with allocation,
  // drops on collection); the GC counts are monotonic since process start.
  static size_t GetHeapAllocatedSize() { return allocation_size.load(std::memory_order_relaxed); }
  static size_t GetHeapMaxSize()       { return mem_max_size; }
  static long   GetMinorGcCount()      { return minor_gc_count.load(std::memory_order_relaxed); }
  static long   GetMajorGcCount()      { return major_gc_count.load(std::memory_order_relaxed); }

  // Concurrency / nursery monitors (lock-free; safe to poll while the world runs).
  static long   GetMutatorCount()      { return mutator_count.load(std::memory_order_relaxed); }
  static long   GetParkedCount()       { return parked_count.load(std::memory_order_relaxed); }
  static bool   IsStwActive()          { return stw_active.load(std::memory_order_acquire); }
  static size_t GetNurseryUsed()       { return young_offset.load(std::memory_order_relaxed); }
  static size_t GetNurseryCapacity()   { return young_region_size; }
  static size_t GetRememberedCount()   { return dirty_count.load(std::memory_order_relaxed); }

  // Phase 3 NICE metric getters (lock-free reads).
  static long   GetPauseLastUs()       { return gc_pause_last_us.load(std::memory_order_relaxed); }
  static long   GetPauseMaxUs()        { return gc_pause_max_us.load(std::memory_order_relaxed); }
  static long   GetPauseAvgUs() {
    const long long n = (long long)minor_gc_count.load(std::memory_order_relaxed) +
                        (long long)major_gc_count.load(std::memory_order_relaxed);
    return n ? (long)(gc_pause_total_us.load(std::memory_order_relaxed) / n) : 0;
  }
  static size_t GetPromotedLast()      { return gc_promoted_last.load(std::memory_order_relaxed); }
  static size_t GetPromotedTotal()     { return gc_promoted_total.load(std::memory_order_relaxed); }
  static size_t GetPromotedBytes()     { return gc_promoted_bytes_total.load(std::memory_order_relaxed); }
  static size_t GetAllocSinceGc() {
    const size_t now = allocation_size.load(std::memory_order_relaxed);
    const size_t at = gc_alloc_at_last.load(std::memory_order_relaxed);
    return now > at ? now - at : 0;
  }
  static long   GetGcContention()      { return gc_contention.load(std::memory_order_relaxed); }
  static size_t GetOldGenBytes()       { return old_allocation_size; }  // single-word benign read
  static long   GetUptimeMs();         // defined in memory.cpp (steady_clock)

  static bool IsInitialized() {
    return initialized;
  }

  static void Clear() {
    // idempotent: a second Clear (e.g. a debugger run + restart both tearing
    // down) must not double-free the young region or double-delete the locks
    if(!initialized) {
      return;
    }

#ifdef _MEM_LOGGING
    mem_logger.close();
#endif

    ClearFreeMemory();

    // Free old generation (individually allocated)
    for(auto iter = old_generation.begin(); iter != old_generation.end(); ++iter) {
      size_t* mem = *iter;
      mem -= EXTRA_BUF_SIZE + 1;
      free(mem);
    }
    old_generation.clear();

    // Free young region (single contiguous block)
    if(young_region) {
#ifdef _WIN32
      VirtualFree(young_region, 0, MEM_RELEASE);
#else
      munmap(young_region, YOUNG_REGION_SIZE);  // the reservation, not the limit
#endif
      young_region = nullptr;
    }
    young_offset.store(0, std::memory_order_relaxed);
    dirty_count.store(0, std::memory_order_relaxed);

#ifdef _WIN32
    DeleteCriticalSection(&jit_frame_lock);
    DeleteCriticalSection(&pda_monitor_lock);
    DeleteCriticalSection(&pending_thread_root_lock);
    DeleteCriticalSection(&allocated_lock);
    DeleteCriticalSection(&marked_sweep_lock);
    DeleteCriticalSection(&free_memory_cache_lock);
#endif

    initialized = false;
  }
  
  // add and remove pda roots
  static void AddPdaMethodRoot(StackFrame** frame);
  static void RemovePdaMethodRoot(StackFrame** frame);
  static void AddPdaMethodRoot(StackFrameMonitor* monitor);
  static void RemovePdaMethodRoot(StackFrameMonitor* monitor);

  // Track/relocate a spawning thread's self/param slots (see pending_thread_roots).
  static void AddPendingThreadRoot(size_t** root);
  static void RemovePendingThreadRoot(size_t** root);
  static void CheckPendingThreadRoots();   // mark phase
  static void FixupPendingThreadRoots();   // fixup phase
  
  static void CheckMemory(size_t* mem, StackDclr** dclrs, const long dcls_size, const long depth);
  static void CheckObject(size_t* mem, bool is_obj, const long depth);
  static void MarkChildren(size_t* mem, StackClass* cls);
  static void MarkChildrenNow(size_t* mem, StackClass* cls);
  // marks what an untyped frame word (a JIT temporary, the and/or slot) names, if it is a heap address
  static void CheckUntypedSlot(size_t* slot);
  
  static size_t* AllocateObject(const wchar_t* obj_name, size_t* op_stack, size_t stack_pos, bool collect = true) {
    StackClass* cls = prgm->GetClass(obj_name);
    if(cls) {
      return AllocateObject(cls->GetId(), op_stack, stack_pos, collect);
    }
    
    return nullptr;
  }

  // Allocator handed to native (C++ shared library) code through VMContext.
  //
  // Native libraries return a value by storing it into the caller's argument
  // array, and lib_api.h does that with a plain store -- APITools_SetObjectValue
  // has no write barrier and cannot have one, since it is compiled into each
  // library rather than into the VM. An unbarriered store into an old-generation
  // object (which every array is: AllocateArray never uses the nursery) leaves a
  // reference the minor GC's fixup phase does not visit, so a young object stored
  // that way is moved out from under the reference when it is promoted.
  //
  // Allocating in the old generation removes the hazard at the source rather than
  // relying on every library to be barrier-correct: an old object is never moved,
  // and a major GC recurses into old objects, so it stays reachable through the
  // argument array. It also makes the rule for library authors a single sentence
  // -- everything a native library allocates is old-generation -- which was
  // already true of arrays and is now true of objects too.
  static size_t* AllocateObjectNative(const wchar_t* obj_name, size_t* op_stack, size_t stack_pos, bool collect) {
    StackClass* cls = prgm->GetClass(obj_name);
    if(cls) {
      return AllocateObject(cls->GetId(), op_stack, stack_pos, collect, true);
    }

    return nullptr;
  }

  static size_t* AllocateObject(const long obj_id, size_t* op_stack, size_t stack_pos, bool collect = true, bool force_old = false);
  // COLLECTION POINTS AND RAW POINTERS. Both allocators call SafePoint() when
  // 'collect' is true, so each is a point where another thread's collection can run
  // to completion: young objects move to the old generation and the nursery is reset
  // under them. A GC pointer held only in a C++ local is not a root and is not fixed
  // up, so it is stale afterwards -- it may name recycled nursery memory that a
  // different object now occupies (#874 read a thread handle out of one). While a
  // raw pointer is live in a C++ local, pass collect=false (nearly every trap in
  // common.cpp does), or re-root the pointer on the op_stack across the call and
  // re-read it afterwards (SockTcpConnect, SockTcpInByteAry).
  static size_t* AllocateArray(const size_t size, const MemoryType type, size_t* op_stack, size_t stack_pos, bool collect = true);

  // Generational GC write barrier: lock-free dirty list append. Mutator
  // threads can race each other here (the collector only touches these bits
  // under stop-the-world), so the flag word is accessed atomically — a plain
  // |= is a data race that weakly-ordered hardware (ARM64) is free to break.
  //
  // _MSC_VER, not _WIN32: ReadNoFence64 and _InterlockedOr64 are MSVC
  // intrinsics, and MinGW-w64 defines _WIN32 while compiling with GCC, which
  // has neither. The whole MSYS2 build died here -- every translation unit that
  // includes this header, so obr, obd, obi and the module all failed at once
  // with "'ReadNoFence64' was not declared in this scope". GCC on Windows has
  // the __atomic builtins below and wants that path.
  static inline void WriteBarrier(size_t* target_obj) {
    if(!target_obj) return;
#if defined(_MSC_VER)
    const size_t flags = (size_t)ReadNoFence64((volatile LONG64*)&target_obj[MARKED_FLAG]);
#else
    const size_t flags = __atomic_load_n(&target_obj[MARKED_FLAG], __ATOMIC_RELAXED);
#endif
    if(!(flags & GC_OLD_BIT)) return;      // young target, skip
    if(flags & GC_RSET_BIT) return;        // already tracked
    // OBJECK_GC_VERIFY_INJECT=barrier: 0 unless the verifier is on
    if(gc_verify_inject == GC_VERIFY_INJECT_BARRIER && VerifySkipBarrier(target_obj)) return;
#if defined(_MSC_VER)
    _InterlockedOr64((volatile LONG64*)&target_obj[MARKED_FLAG], (LONG64)GC_RSET_BIT);
#else
    __atomic_fetch_or(&target_obj[MARKED_FLAG], GC_RSET_BIT, __ATOMIC_RELAXED);
#endif
    size_t idx = dirty_count.fetch_add(1, std::memory_order_relaxed);
    if(idx < DIRTY_LIST_MAX) {
      dirty_list[idx] = target_obj;
    }
    // If overflow: next minor GC falls back to full old-gen scan
  }

  // Non-inline, stably-addressable entry point for JIT-emitted write barriers. The
  // JIT inlines the fast-path test (skip when the holder is young or already tracked)
  // and only calls this for the rare slow path that records the holder in the rset.
  static void JitWriteBarrier(size_t* target_obj);
  
  // object verification
  static size_t* ValidObjectCast(size_t* mem, long to_id, long* cls_hierarchy, long** cls_interfaces);

  // an object's instance ID: stable for its lifetime, unique among objects, never 0
  static INT64_VALUE GetInstanceId(size_t* mem);
  
  //
  // returns the class reference for an object instance
  //
  static inline StackClass* GetClass(size_t* mem) {
    if(mem && mem[TYPE] == instructions::MemoryType::NIL_TYPE) {
      return (StackClass*)mem[SIZE_OR_CLS];
    }
    return nullptr;
  }

  //
  // returns a unique object id for an instance
  //
  static inline long GetObjectID(size_t* mem) {
    StackClass* klass = GetClass(mem);
    if(klass) {
      return klass->GetId();
    }
    
    return -1;
  }

#ifdef _DEBUGGER
  static size_t GetAllocationSize() {
    return allocation_size;
  }

  static size_t GetMaxMemory() {
    return mem_max_size;
  }
#endif
};
