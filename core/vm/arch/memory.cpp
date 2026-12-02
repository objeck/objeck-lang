/***************************************************************************
* VM memory manager. Implements a "mark and sweep" collection algorithm.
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

#include "memory.h"
#include "../cfg_trace.h"
#include <iomanip>
#include <chrono>
#include <algorithm>
#include <time.h>

// OBJECK_GC_TRACE=1: name every JIT frame the collector scans and print each
// declared slot's type and value first, so a crash in the root scan says which
// frame and slot held the bad pointer.
static bool GcTraceEnabled() {
#ifdef _WIN32
  static const bool enabled = []() { size_t len = 0; getenv_s(&len, nullptr, 0, "OBJECK_GC_TRACE"); return len > 0; }();
#else
  static const bool enabled = std::getenv("OBJECK_GC_TRACE") != nullptr;
#endif
  return enabled;
}

// A collection that cannot allocate is fatal. It runs inside stop-the-world holding
// the GC locks with every other mutator parked, and a survivor it could not copy would
// leave references dangling once the nursery resets, so report and end the process
// here rather than unwinding (G6, G15). The report uses C stdio: formatting through
// wcerr allocates, and under a real memory cap it threw bad_alloc from this very
// handler. _Exit: no destructors or atexit handlers run while the heap is half-promoted.
[[noreturn]] static void FatalCollectorOutOfMemory(size_t bytes) {
  fwprintf(stderr, L">>> garbage collector: out of memory promoting a live object (%zu bytes) <<<\n", bytes);
  // what the program printed before this still reaches its reader
  MemoryManager::EndProcess(1, false);
}

// exit() runs the process's teardown on the calling thread while every other
// thread keeps executing: static destructors free the collector's containers,
// and on Windows the static C++ runtime frees its locale state. A runtime error or
// Runtime->Exit with one busy peer thread therefore crashed after the program's
// own message -- exit 139 instead of 1 on Linux x64 and arm64 and Windows x64, in
// every JIT mode (#877). While another mutator is registered there is no point at
// which teardown is safe, so flush what the program wrote and end the process
// without it: std::_Exit, as FatalCollectorOutOfMemory already does. With no other
// thread, exit() runs as before, atexit handlers included.
//
// "No other thread" is two counts, not one. A spawned thread is a mutator only
// between RegisterMutator and UnregisterMutator, and it touches the collector's
// tables on both sides of that: once it has unregistered it still removes its
// monitor and its pending roots (AsyncMethodCall's clean up), and a thread just
// created has not registered yet. mutator_count alone said "one thread" in both
// windows, and a Runtime->Exit on the main thread then ran the static destructors
// under a thread that was erasing from pending_thread_roots (ThreadSanitizer,
// v2026.11.4 soak, dual_stack_servers: the same fault as #877 with a thread that
// is ending rather than busy). spawned_threads covers a thread from before it
// exists until its last act, so teardown runs only when it is zero as well. A
// spawned thread that itself ends the process counts itself, and takes _Exit.
void MemoryManager::Exit(int status)
{
  EndProcess(status, mutator_count.load(std::memory_order_acquire) <= 1 && SpawnedThreads() == 0);
}

// The one place the VM ends the process. Every VM-initiated exit (a trap's error, a
// loader or interpreter failure, Runtime->Exit, the collector's out-of-memory report)
// goes through VmExit -> MemoryManager::Exit or FatalCollectorOutOfMemory, and both
// arrive here. run_teardown is true only when no other mutator is registered: exit()
// then runs atexit handlers and static destructors as it always did. Otherwise, and
// always for the collector's fatal error (the heap is half promoted), the process
// ends with _Exit, so everything a destructor or atexit handler would have written
// is written here: the C++ and C streams, and the GC statistics line.
static void FlushOutputStreams()
{
  // a flush can throw (a full disk, a stream in a failed state); the process is
  // ending either way, so a later stream is still tried
  try { std::wcout.flush(); } catch(...) {}
  try { std::cout.flush(); } catch(...) {}
  try { std::wcerr.flush(); } catch(...) {}
  try { std::cerr.flush(); } catch(...) {}
  fflush(nullptr);
}

// A native library may run threads of its own (OpenCV's ImageBatch decodes on
// workers). exit() destroys static objects -- the library's, and those of
// everything it links -- on the calling thread while such a worker still uses
// them: a program that ended with a batch running crashed in cv::imread on Linux,
// the image decoder table already destroyed under it. No destructor order fixes
// that, because the statics a worker creates on first use are destroyed first.
// So the library is told to stop before exit() begins: its unload_lib runs, as
// DllProxy->Unload would have run it. The library stays mapped; only the process
// teardown that follows unmaps it.
static std::mutex native_libraries_lock;
static std::vector<void*> native_libraries;

void NativeLibraryLoaded(void* handle)
{
  // once per library, however many DllProxy instances name it: its unload_lib
  // is called once at exit, and not at all after the program unloaded it
  std::lock_guard<std::mutex> lock(native_libraries_lock);
  if(std::find(native_libraries.begin(), native_libraries.end(), handle) == native_libraries.end()) {
    native_libraries.push_back(handle);
  }
}

void NativeLibraryUnloaded(void* handle)
{
  std::lock_guard<std::mutex> lock(native_libraries_lock);
  std::vector<void*>::iterator found = std::find(native_libraries.begin(), native_libraries.end(), handle);
  if(found != native_libraries.end()) {
    native_libraries.erase(found);
  }
}

void UnloadNativeLibrariesAtExit()
{
  // taken out under the lock and called with it released; a second call finds none
  std::vector<void*> libraries;
  {
    std::lock_guard<std::mutex> lock(native_libraries_lock);
    libraries.swap(native_libraries);
  }

  typedef void (*ext_unload_def)();
  // last loaded, first unloaded
  for(size_t i = libraries.size(); i > 0; --i) {
#ifdef _WIN32
    ext_unload_def ext_unload = (ext_unload_def)GetProcAddress((HINSTANCE)libraries[i - 1], "unload_lib");
#else
    ext_unload_def ext_unload = (ext_unload_def)dlsym(libraries[i - 1], "unload_lib");
#endif
    if(ext_unload) {
      (*ext_unload)();
    }
  }
}

[[noreturn]] void MemoryManager::EndProcess(int status, bool run_teardown)
{
  if(run_teardown) {
    UnloadNativeLibrariesAtExit();
    exit(status);
  }

  FlushOutputStreams();
  if(gc_stats_enabled) {
    PrintGcStats();
    FlushOutputStreams();
  }
  std::_Exit(status);
}

// Runtime->TestCollectorOutOfMemory (OBJECK_GC_TEST_HOOKS=1 only): the collector's
// fatal out-of-memory exit, which cannot be reached on demand otherwise
void MemoryManager::TestCollectorOutOfMemory()
{
  FatalCollectorOutOfMemory(0);
}

[[noreturn]] void VmExit(int status)
{
#ifdef OBJECK_CFG_TRACE
  CfgTrace::Flush();
#endif
  MemoryManager::Exit(status);
}

StackProgram* MemoryManager::prgm;
std::vector<StackClass*> MemoryManager::class_ptrs;

std::unordered_set<StackFrame**> MemoryManager::pda_frames;
std::unordered_set<StackFrameMonitor*> MemoryManager::pda_monitors;
std::unordered_set<size_t**> MemoryManager::pending_thread_roots;
std::vector<StackFrame*> MemoryManager::jit_frames;

size_t* MemoryManager::free_buckets[MemoryManager::FREE_POOL_COUNT];
size_t MemoryManager::free_memory_cache_size;
size_t MemoryManager::free_memory_cache_demand;
size_t MemoryManager::old_allocation_probes;
size_t MemoryManager::old_allocation_waits;

bool MemoryManager::initialized;
std::atomic<size_t> MemoryManager::allocation_size;
size_t MemoryManager::mem_max_size;
bool MemoryManager::mem_fixed_size;
size_t MemoryManager::mem_fixed_threshold;
std::atomic<long> MemoryManager::minor_gc_count(0);
std::atomic<long> MemoryManager::major_gc_count(0);
std::atomic<long> MemoryManager::gc_pause_last_us(0);
std::atomic<long> MemoryManager::gc_pause_max_us(0);
std::atomic<long long> MemoryManager::gc_pause_total_us(0);
std::atomic<size_t> MemoryManager::gc_promoted_last(0);
std::atomic<size_t> MemoryManager::gc_promoted_total(0);
std::atomic<size_t> MemoryManager::gc_promoted_bytes_total(0);
bool MemoryManager::gc_stats_enabled = false;
static void WatchCurrentThread();   // defined with the stop-the-world watchdog below
uint32_t* MemoryManager::gc_pause_samples = nullptr;
size_t MemoryManager::gc_pause_sample_count = 0;
#ifdef _WIN32
CRITICAL_SECTION MemoryManager::gc_stats_lock;
#else
pthread_mutex_t MemoryManager::gc_stats_lock = PTHREAD_MUTEX_INITIALIZER;
#endif
std::atomic<size_t> MemoryManager::gc_alloc_at_last(0);
std::atomic<long> MemoryManager::gc_contention(0);
// Process start, for runtime.uptime_ms and the alloc-rate derivation.
static std::chrono::steady_clock::time_point g_mm_start_time = std::chrono::steady_clock::now();

long MemoryManager::GetUptimeMs() {
  return (long)std::chrono::duration_cast<std::chrono::milliseconds>(
    std::chrono::steady_clock::now() - g_mm_start_time).count();
}

// Young generation bump allocator
uint8_t* MemoryManager::young_region;
size_t MemoryManager::young_region_size;
size_t MemoryManager::nursery_size_request = 0;
std::atomic<size_t> MemoryManager::young_offset;

// Old generation
PtrSet MemoryManager::old_generation;
size_t MemoryManager::old_allocation_size;

// Instance IDs (see memory.h)
std::unordered_map<size_t*, INT64_VALUE> MemoryManager::instance_ids;
std::mutex MemoryManager::instance_ids_lock;
INT64_VALUE MemoryManager::next_instance_id = 1;

// Lock-free dirty list
size_t* MemoryManager::dirty_list[DIRTY_LIST_MAX];
std::atomic<size_t> MemoryManager::dirty_count;

std::atomic<bool> MemoryManager::minor_gc_mode;
std::atomic<long> MemoryManager::mutator_count(1);   // main thread is mutator #1
std::atomic<long> MemoryManager::spawned_threads(0);
std::atomic<long> MemoryManager::parked_count(0);
std::atomic<bool> MemoryManager::stw_active(false);
#ifdef _WIN32
CRITICAL_SECTION MemoryManager::stw_lock;
CONDITION_VARIABLE MemoryManager::stw_cv;
#else
pthread_mutex_t MemoryManager::stw_lock = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t MemoryManager::stw_cv = PTHREAD_COND_INITIALIZER;
#endif

#ifdef _MEM_LOGGING
ofstream MemoryManager::mem_logger;
long MemoryManager::mem_cycle = 0L;
#endif

// operation locks (marked_lock removed — MarkMemory now uses lock-free CAS)
#ifdef _WIN32
CRITICAL_SECTION MemoryManager::jit_frame_lock;
CRITICAL_SECTION MemoryManager::pda_frame_lock;
CRITICAL_SECTION MemoryManager::pda_monitor_lock;
CRITICAL_SECTION MemoryManager::pending_thread_root_lock;
CRITICAL_SECTION MemoryManager::allocated_lock;
CRITICAL_SECTION MemoryManager::marked_sweep_lock;
CRITICAL_SECTION MemoryManager::free_memory_cache_lock;
#else
pthread_mutex_t MemoryManager::pda_monitor_lock = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t MemoryManager::pda_frame_lock = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t MemoryManager::jit_frame_lock = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t MemoryManager::pending_thread_root_lock = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t MemoryManager::allocated_lock = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t MemoryManager::marked_sweep_lock = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t MemoryManager::free_memory_cache_lock = PTHREAD_MUTEX_INITIALIZER;
#endif

void MemoryManager::Initialize(StackProgram* p, size_t m)
{
  prgm = p;

  // The set of real class pointers conservative scans check candidates against (G5).
  StackClass** clss = prgm->GetClasses();
  const size_t cls_num = (size_t)prgm->GetClassNumber();
  class_ptrs.assign(clss, clss + cls_num);
  std::sort(class_ptrs.begin(), class_ptrs.end());

  mem_fixed_size = m > 0;
  mem_fixed_threshold = m;
  mem_max_size = mem_fixed_size ? m : MEM_START_MAX;
  allocation_size = 0;
  free_memory_cache_size = 0;
  free_memory_cache_demand = 0;
  old_allocation_probes = old_allocation_waits = 0;
  memset(free_buckets, 0, sizeof(free_buckets));

  // Young generation bump allocator. YOUNG_REGION_SIZE is RESERVED so the address
  // range is fixed for the lifetime of the process; only the usable limit is
  // committed (--nursery, rounded down to a word).
  young_region_size = YOUNG_REGION_SIZE;
  if(nursery_size_request > 0 && nursery_size_request < YOUNG_REGION_SIZE) {
    young_region_size = nursery_size_request & ~(sizeof(size_t) - 1);
  }
#ifdef _WIN32
  // Reserve the whole range, commit only the limit (#841).
  //
  // This used to be MEM_RESERVE | MEM_COMMIT over YOUNG_REGION_SIZE, so every
  // program charged 128 MB of commit at startup whatever --nursery said: the
  // flag lowered the limit the bump paths test and nothing else. --nursery=16m
  // asked for a 16 MB nursery and still cost 128 MB of commit, which made the
  // flag useless for the reason most people would reach for it.
  //
  // Committing the limit rather than the reservation needs no change to any
  // allocation path, because none of them can reach past the limit: the C++ bump
  // CAS at AllocateObject tests `offset + aligned_total <= young_region_size`,
  // the collector walks [0, young_offset), and young_offset never passes the
  // limit. The amd64 JIT inlines the same bump in generated code and loads the
  // same young_region_size (jit_amd_lp64.cpp, YoungRegionSizeAddr), so it is
  // bounded identically.
  //
  // What this deliberately does NOT do is commit on growth for the default
  // 128 MB case -- that would let a short program charge only what it touches.
  // It is left out because the JIT inlines the bump: generated code would reach
  // a page that the runtime had not committed yet, and the commit check would
  // have to be emitted into the fast path on each backend that inlines it. That
  // is a separate change and wants its own nightly window. See the issue.
  young_region = (uint8_t*)VirtualAlloc(nullptr, YOUNG_REGION_SIZE, MEM_RESERVE, PAGE_READWRITE);
  if(young_region && !VirtualAlloc(young_region, young_region_size, MEM_COMMIT, PAGE_READWRITE)) {
    VirtualFree(young_region, 0, MEM_RELEASE);
    young_region = nullptr;
  }
#else
  young_region = (uint8_t*)mmap(nullptr, YOUNG_REGION_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if(young_region == MAP_FAILED) {
    young_region = nullptr;
  }
#endif
  if(!young_region) {
    std::wcerr << L">>> Failed to allocate young generation region (reserve " << YOUNG_REGION_SIZE << L" bytes, commit " << young_region_size
               << L" bytes) <<<" << std::endl;
    VmExit(1);
  }
  young_offset.store(0, std::memory_order_relaxed);

  // Old generation — reserve larger initial capacity to reduce rehashing
  // for workloads that allocate many objects (e.g. binarytrees creates millions)
  old_allocation_size = 0;
  old_generation.reserve(65536);

  // Dirty list
  memset(dirty_list, 0, sizeof(dirty_list));
  dirty_count.store(0, std::memory_order_relaxed);

  minor_gc_mode.store(false, std::memory_order_relaxed);

#ifdef _MEM_LOGGING
  mem_logger.open("mem_log.csv");
  mem_logger << L"cycle,oper,type,addr,size" << std::endl;
#endif

#ifdef _WIN32
  InitializeCriticalSection(&jit_frame_lock);
  InitializeCriticalSection(&pda_frame_lock);
  InitializeCriticalSection(&pda_monitor_lock);
  InitializeCriticalSection(&pending_thread_root_lock);
  InitializeCriticalSection(&allocated_lock);
  InitializeCriticalSection(&marked_sweep_lock);
  InitializeCriticalSection(&free_memory_cache_lock);
  InitializeCriticalSection(&stw_lock);
  InitializeConditionVariable(&stw_cv);
#endif

  mutator_count.store(1, std::memory_order_relaxed);   // main thread
  parked_count.store(0, std::memory_order_relaxed);
  stw_active.store(false, std::memory_order_relaxed);

  // OBJECK_STW_WATCHDOG_MS: off unless set to a positive number of milliseconds
  {
    long ms = 0;
#ifdef _WIN32
    char value[16];
    size_t len = 0;
    if(!getenv_s(&len, value, sizeof(value), "OBJECK_STW_WATCHDOG_MS") && len > 0) {
      ms = atol(value);
    }
#else
    const char* value = getenv("OBJECK_STW_WATCHDOG_MS");
    if(value) {
      ms = atol(value);
    }
#endif
    stw_watchdog_ms = ms > 0 ? ms : 0;
    if(stw_watchdog_ms > 0) {
      WatchCurrentThread();   // the main thread is mutator #1 and never calls RegisterMutator
    }
  }

  // OBJECK_GC_STATS=1: summary line on stderr at exit. atexit covers a return
  // from main and Runtime->Exit alike. Registered once: the debugger initializes
  // again on every restart.
  if(!gc_stats_enabled) {
    bool enabled = false;
#ifdef _WIN32
    char value[8];
    size_t len = 0;
    enabled = !getenv_s(&len, value, sizeof(value), "OBJECK_GC_STATS") && !strcmp(value, "1");
#else
    const char* value = getenv("OBJECK_GC_STATS");
    enabled = value && !strcmp(value, "1");
#endif
    if(enabled) {
      gc_pause_samples = (uint32_t*)calloc(GC_STATS_SAMPLE_MAX, sizeof(uint32_t));
      if(gc_pause_samples) {
#ifdef _WIN32
        InitializeCriticalSection(&gc_stats_lock);
#endif
        gc_stats_enabled = true;
        atexit(PrintGcStats);
      }
    }
  }

  // OBJECK_GC_VERIFY / OBJECK_GC_VERIFY_INJECT, read once (memory_verify.cpp)
  VerifyInitialize();
  RootAuditInitialize();

  initialized = true;
}

// Every completed collection, minor or major. 'start' is taken as soon as the
// collecting thread owns marked_sweep_lock, before the stop-the-world handshake.
void MemoryManager::RecordPause(const std::chrono::steady_clock::time_point& start)
{
  const long long elapsed = (long long)std::chrono::duration_cast<std::chrono::microseconds>(
    std::chrono::steady_clock::now() - start).count();
  const long pause_us = elapsed > 0x7fffffffLL ? 0x7fffffffL : (long)elapsed;
  gc_pause_last_us.store(pause_us, std::memory_order_relaxed);
  if(pause_us > gc_pause_max_us.load(std::memory_order_relaxed)) {
    gc_pause_max_us.store(pause_us, std::memory_order_relaxed);
  }
  gc_pause_total_us.fetch_add(pause_us, std::memory_order_relaxed);

  if(gc_stats_enabled) {
    MUTEX_LOCK(&gc_stats_lock);
    if(gc_pause_sample_count < GC_STATS_SAMPLE_MAX) {
      gc_pause_samples[gc_pause_sample_count++] = (uint32_t)pause_us;
    }
    MUTEX_UNLOCK(&gc_stats_lock);
  }
}

// atexit handler for OBJECK_GC_STATS=1. Percentiles are nearest-rank over the
// recorded pauses (the first GC_STATS_SAMPLE_MAX); max covers every collection.
void MemoryManager::PrintGcStats()
{
  std::vector<uint32_t> pauses;
  MUTEX_LOCK(&gc_stats_lock);
  pauses.assign(gc_pause_samples, gc_pause_samples + gc_pause_sample_count);
  MUTEX_UNLOCK(&gc_stats_lock);
  std::sort(pauses.begin(), pauses.end());

  const size_t n = pauses.size();
  const uint32_t p50 = n ? pauses[(n - 1) * 50 / 100] : 0;
  const uint32_t p95 = n ? pauses[(n - 1) * 95 / 100] : 0;

  std::wcerr << L"[gc-stats] minor=" << minor_gc_count.load()
             << L" major=" << major_gc_count.load()
             << L" pauses=" << n
             << L" pause_p50_us=" << p50
             << L" pause_p95_us=" << p95
             << L" pause_max_us=" << gc_pause_max_us.load()
             << L" promoted_objects=" << gc_promoted_total.load()
             << L" promoted_bytes=" << gc_promoted_bytes_total.load()
             << L" peak_rss_bytes=" << GetProcessPeakResidentBytes()
             << std::endl;
}

// --- Cooperative stop-the-world ----------------------------------------------

long MemoryManager::stw_watchdog_ms = 0;

// Per-thread record kept only while the watchdog is on: which registered mutators have
// not parked. Guarded by stw_lock, like the counts it explains. 'parked' counts nested
// SafePoint / BeginBlocking sections; the owning thread is the only writer.
struct MutatorInfo {
  uintptr_t thread_id;
  std::atomic<int> parked;
};
static std::vector<MutatorInfo*> watched_mutators;
static thread_local MutatorInfo* tls_mutator = nullptr;

uintptr_t MemoryManager::CurrentThreadId()
{
#ifdef _WIN32
  return (uintptr_t)GetCurrentThreadId();
#else
  return (uintptr_t)pthread_self();
#endif
}

// Called with stw_lock held (or before any other thread exists)
static void WatchCurrentThread()
{
  if(!tls_mutator) {
    tls_mutator = new MutatorInfo;
    tls_mutator->thread_id = MemoryManager::CurrentThreadId();
    tls_mutator->parked.store(0, std::memory_order_relaxed);
    watched_mutators.push_back(tls_mutator);
  }
}

static void NoteParked(int delta)
{
  if(tls_mutator) {
    tls_mutator->parked.fetch_add(delta, std::memory_order_release);
  }
}

// The collector's wait for every other mutator to park. With the watchdog off this is
// the plain wait loop that was here before. With it on, the same loop wakes at least
// every few milliseconds to compare the elapsed time with the limit.
void MemoryManager::WaitForMutatorsToPark()
{
  if(stw_watchdog_ms <= 0) {
    while(parked_count.load(std::memory_order_acquire) <
          mutator_count.load(std::memory_order_acquire) - 1) {
      SLEEP_CONDITION(&stw_cv, &stw_lock);
    }
    return;
  }

  const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
  bool reported = false;
  while(parked_count.load(std::memory_order_acquire) <
        mutator_count.load(std::memory_order_acquire) - 1) {
    const long slice_ms = stw_watchdog_ms < 50 ? stw_watchdog_ms : 50;
#ifdef _WIN32
    SleepConditionVariableCS(&stw_cv, &stw_lock, (DWORD)slice_ms);
#else
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += slice_ms / 1000;
    until.tv_nsec += (slice_ms % 1000) * 1000000L;
    if(until.tv_nsec >= 1000000000L) {
      until.tv_sec++;
      until.tv_nsec -= 1000000000L;
    }
    pthread_cond_timedwait(&stw_cv, &stw_lock, &until);
#endif
    if(!reported) {
      const long waited_ms = (long)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start).count();
      if(waited_ms >= stw_watchdog_ms &&
         parked_count.load(std::memory_order_acquire) < mutator_count.load(std::memory_order_acquire) - 1) {
        reported = true;
        static std::atomic<bool> reported_once(false);
        if(!reported_once.exchange(true)) {
          ReportUnparkedMutators(waited_ms);
        }
      }
    }
  }
}

// Diagnostic only; the caller keeps waiting. Runs with stw_lock held. The frames it
// reads belong to threads that are still running, so a value may be a moment stale,
// and a thread that returns from its entry method as this prints can show no frame.
void MemoryManager::ReportUnparkedMutators(long waited_ms)
{
  const uintptr_t self = CurrentThreadId();
  fwprintf(stderr, L"[stw-watchdog] a collection has waited %ld ms for other threads to park "
           L"(parked=%ld, mutators=%ld including the collector)\n",
           waited_ms, parked_count.load(), mutator_count.load());

  // the monitor list is guarded by pda_monitor_lock; do not block on it, since the
  // stuck thread is the one most likely to be holding something
  bool have_monitors;
#ifdef _WIN32
  have_monitors = TryEnterCriticalSection(&pda_monitor_lock) != 0;
#else
  have_monitors = pthread_mutex_trylock(&pda_monitor_lock) == 0;
#endif

  size_t reported = 0;
  for(size_t i = 0; i < watched_mutators.size(); ++i) {
    MutatorInfo* info = watched_mutators[i];
    if(info->thread_id == self || info->parked.load(std::memory_order_acquire) > 0) {
      continue;
    }
    reported++;
    fwprintf(stderr, L"[stw-watchdog]   thread 0x%llx has not parked\n", (unsigned long long)info->thread_id);
    if(!have_monitors) {
      fwprintf(stderr, L"[stw-watchdog]     (frame list busy, no location)\n");
      continue;
    }
    bool located = false;
    for(std::unordered_set<StackFrameMonitor*>::iterator it = pda_monitors.begin(); it != pda_monitors.end(); ++it) {
      StackFrameMonitor* monitor = *it;
      if(monitor->thread_id != info->thread_id || !monitor->cur_frame || !monitor->call_stack_pos) {
        continue;
      }
      StackFrame* frame = *(monitor->cur_frame);
      if(!frame || !frame->method) {
        continue;
      }
      located = true;
      fwprintf(stderr, L"[stw-watchdog]     in %ls: ip=%ld cur_ip=%ld %ls, call depth %ld\n",
               frame->method->GetName().c_str(), frame->ip, frame->jit_mem ? 0L : frame->cur_ip,
               frame->jit_mem ? L"(compiled frame, ip not tracked)" : L"(interpreted)", *(monitor->call_stack_pos));
      // its callers, innermost first (the top frame is often the native call itself)
      long depth = *(monitor->call_stack_pos);
      for(long level = 0; level < 8 && depth > 0 && monitor->call_stack; ++level) {
        StackFrame* caller = monitor->call_stack[--depth];
        if(caller && caller->method) {
          fwprintf(stderr, L"[stw-watchdog]       called from %ls\n", caller->method->GetName().c_str());
        }
      }
    }
    if(!located) {
      fwprintf(stderr, L"[stw-watchdog]     (no frame published yet, or the thread is exiting)\n");
    }
  }
  if(have_monitors) {
#ifdef _WIN32
    LeaveCriticalSection(&pda_monitor_lock);
#else
    pthread_mutex_unlock(&pda_monitor_lock);
#endif
  }
  fwprintf(stderr, L"[stw-watchdog] %zu thread(s) not parked. A native call that blocks must bracket the "
           L"wait with MemoryManager::BeginBlocking/EndBlocking. Still waiting.\n", reported);
  fflush(stderr);
}

void MemoryManager::RegisterMutator()
{
  // Join the mutator set under stw_lock, waiting out a collection already in
  // progress. The old code incremented outside the lock and relied on the
  // caller's following SafePoint() to notice an active collection. That pair --
  // the collector stores stw_active then loads mutator_count, the new thread
  // increments mutator_count then loads stw_active -- is only correct if both
  // are sequentially consistent; a release store and an acquire load are not, so
  // each side can miss the other. The collector then scans while this thread
  // runs bytecode: its monitor is already registered, but its first frame is not
  // published until Execute's prologue, so the mark phase can read a frame
  // pointer that was never stored. Taking the lock makes the order explicit --
  // either this thread is counted before the collector reads the count (and the
  // collector waits for it to park), or the collection has already finished.
  MUTEX_LOCK(&stw_lock);
  while(stw_active.load(std::memory_order_acquire)) {
    SLEEP_CONDITION(&stw_cv, &stw_lock);
  }
  mutator_count.fetch_add(1, std::memory_order_acq_rel);
  if(stw_watchdog_ms > 0) {
    WatchCurrentThread();
  }
  MUTEX_UNLOCK(&stw_lock);
}

void MemoryManager::UnregisterMutator()
{
  // If a collection is waiting for this thread to park, leaving counts as parking.
  // Decrement under the lock, so the count a waiting collector re-reads on this
  // wake-up cannot be the pre-decrement one.
  MUTEX_LOCK(&stw_lock);
  mutator_count.fetch_sub(1, std::memory_order_acq_rel);
  if(tls_mutator) {
    watched_mutators.erase(std::remove(watched_mutators.begin(), watched_mutators.end(), tls_mutator), watched_mutators.end());
    delete tls_mutator;
    tls_mutator = nullptr;
  }
  WAKE_ALL_CONDITION(&stw_cv);   // collector may now have all-but-self parked
  MUTEX_UNLOCK(&stw_lock);
}

// Poll point: if a collection is in progress, park here (a clean point where all
// of this thread's live roots are on its op-stack/frames) until it completes.
void MemoryManager::SafePoint()
{
  if(!stw_active.load(std::memory_order_acquire)) {
    return;
  }
  MUTEX_LOCK(&stw_lock);
  parked_count.fetch_add(1, std::memory_order_acq_rel);
  if(stw_watchdog_ms > 0) {
    NoteParked(1);
  }
  WAKE_ALL_CONDITION(&stw_cv);   // tell the collector we've parked
  while(stw_active.load(std::memory_order_acquire)) {
    SLEEP_CONDITION(&stw_cv, &stw_lock);
  }
  parked_count.fetch_sub(1, std::memory_order_acq_rel);
  if(stw_watchdog_ms > 0) {
    NoteParked(-1);
  }
  MUTEX_UNLOCK(&stw_lock);
}

// A thread about to block in a syscall (sleep / join / I/O) freezes its VM state,
// which is then stable and scannable — so count it as parked for the duration.
void MemoryManager::BeginBlocking()
{
  MUTEX_LOCK(&stw_lock);
  parked_count.fetch_add(1, std::memory_order_acq_rel);
  if(stw_watchdog_ms > 0) {
    NoteParked(1);
  }
  WAKE_ALL_CONDITION(&stw_cv);
  MUTEX_UNLOCK(&stw_lock);
}

void MemoryManager::EndBlocking()
{
  MUTEX_LOCK(&stw_lock);
  // If a collection is in progress, stay parked (still COUNTED) until it
  // finishes, THEN decrement — like SafePoint. Decrementing first would leave
  // this thread parked-but-uncounted and the collector would wait forever for a
  // count it can never reach (the deadlock). Holding stw_lock across the wait
  // and the decrement means no new collection can start in the gap (the
  // collector takes stw_lock to set stw_active).
  while(stw_active.load(std::memory_order_acquire)) {
    SLEEP_CONDITION(&stw_cv, &stw_lock);
  }
  parked_count.fetch_sub(1, std::memory_order_acq_rel);
  if(stw_watchdog_ms > 0) {
    NoteParked(-1);
  }
  MUTEX_UNLOCK(&stw_lock);
}

FLOAT_VALUE MemoryManager::GetRandomValue() {
  // Seed a Mersenne Twister once per thread. Re-constructing and re-seeding a
  // fresh mt19937 (624-word state) from std::random_device on every call -- as
  // this did -- is a per-draw syscall plus full state init, pathological in any
  // RNG loop, and it also degrades quality (each draw is the first output of a
  // freshly seeded generator).
  static thread_local std::mt19937 gen(std::random_device{}());
  static thread_local std::uniform_real_distribution<FLOAT_VALUE> dis(0.0, 1.0);

  return dis(gen);
}

// if return true, trace memory otherwise do not
// Generational: mark bit is bit 0 of MARKED_FLAG, preserving gen/age/rset bits
inline bool MemoryManager::MarkMemory(size_t* mem)
{
  if(mem) {
    // check if memory has been marked (bit 0). A fast path only: another mark
    // thread may be setting the bit right now, so a clear bit read here decides
    // nothing -- the compare-and-swap below does. Within a collection the bit only
    // goes from 0 to 1, so a set bit read here is final.
    if(LoadFlags(mem) & GC_MARK_BIT) {
      return false;
    }

    // mark using lock-free CAS (avoids mutex contention across 3 mark threads)
#ifndef _GC_SERIAL
    size_t old_val, new_val;
    do {
      old_val = LoadFlags(mem);
      if(old_val & GC_MARK_BIT) return false;
      new_val = old_val | GC_MARK_BIT;
#ifdef _WIN32
    } while(InterlockedCompareExchange64((volatile LONG64*)&mem[MARKED_FLAG], (LONG64)new_val, (LONG64)old_val) != (LONG64)old_val);
#else
    } while(!__sync_bool_compare_and_swap(&mem[MARKED_FLAG], old_val, new_val));
#endif
#else
    mem[MARKED_FLAG] |= GC_MARK_BIT;
#endif

    return true;
  }

  return false;
}

inline bool MemoryManager::MarkClosureCaptures(size_t* mem)
{
  if(!mem) {
    return false;
  }

  MarkMemory(mem);

  // claim the trace: set GC_TRACED_BIT, whoever set the mark bit
#ifndef _GC_SERIAL
  size_t old_val, new_val;
  do {
    old_val = LoadFlags(mem);
    if(old_val & GC_TRACED_BIT) return false;
    new_val = old_val | GC_TRACED_BIT;
#ifdef _WIN32
  } while(InterlockedCompareExchange64((volatile LONG64*)&mem[MARKED_FLAG], (LONG64)new_val, (LONG64)old_val) != (LONG64)old_val);
#else
  } while(!__sync_bool_compare_and_swap(&mem[MARKED_FLAG], old_val, new_val));
#endif
#else
  if(mem[MARKED_FLAG] & GC_TRACED_BIT) {
    return false;
  }
  mem[MARKED_FLAG] |= GC_TRACED_BIT;
#endif

  return true;
}

void MemoryManager::AddPdaMethodRoot(StackFrame** frame)
{
  if(!initialized) {
    return;
  }

#ifdef _DEBUG_GC
  std::wcout << L"adding PDA frame: addr=" << frame << std::endl;
#endif

#ifndef _GC_SERIAL
  MUTEX_LOCK(&pda_frame_lock);
#endif
  pda_frames.insert(frame);
  
#ifndef _GC_SERIAL
  MUTEX_UNLOCK(&pda_frame_lock);
#endif
}

void MemoryManager::RemovePdaMethodRoot(StackFrame** frame)
{
#ifdef _DEBUG_GC
  std::wcout << L"removing PDA frame: addr=" << frame << std::endl;
#endif
  
#ifndef _GC_SERIAL
  MUTEX_LOCK(&pda_frame_lock);
#endif
  pda_frames.erase(frame);
#ifndef _GC_SERIAL
  MUTEX_UNLOCK(&pda_frame_lock);
#endif
}

void MemoryManager::AddPdaMethodRoot(StackFrameMonitor* monitor)
{
#ifdef _DEBUG_GC
  std::wcout << L"adding PDA method: monitor=" << monitor << std::endl;
#endif

#ifndef _GC_SERIAL
  MUTEX_LOCK(&pda_monitor_lock);
#endif
  pda_monitors.insert(monitor);
  
#ifndef _GC_SERIAL
  MUTEX_UNLOCK(&pda_monitor_lock);
#endif
}

void MemoryManager::RemovePdaMethodRoot(StackFrameMonitor* monitor)
{
  if(!initialized) {
    return;
  }

#ifdef _DEBUG_GC
  std::wcout << L"removing PDA method: monitor=" << monitor << std::endl;
#endif

#ifndef _GC_SERIAL
  MUTEX_LOCK(&pda_monitor_lock);
#endif
  pda_monitors.erase(monitor);
#ifndef _GC_SERIAL
  MUTEX_UNLOCK(&pda_monitor_lock);
#endif
}

// --- Pending thread roots: a spawning thread's self/param (raw pointers in a heap
// ThreadHolder) tracked so the moving collector marks AND relocates them across any
// collection during the spawn handoff. See pending_thread_roots in memory.h. ---

void MemoryManager::AddPendingThreadRoot(size_t** root)
{
  if(!root) {
    return;
  }
#ifndef _GC_SERIAL
  MUTEX_LOCK(&pending_thread_root_lock);
#endif
  pending_thread_roots.insert(root);
#ifndef _GC_SERIAL
  MUTEX_UNLOCK(&pending_thread_root_lock);
#endif
}

void MemoryManager::RemovePendingThreadRoot(size_t** root)
{
  if(!initialized || !root) {
    return;
  }
#ifndef _GC_SERIAL
  MUTEX_LOCK(&pending_thread_root_lock);
#endif
  pending_thread_roots.erase(root);
#ifndef _GC_SERIAL
  MUTEX_UNLOCK(&pending_thread_root_lock);
#endif
}

// Mark phase: keep each pending self/param alive. Holds pending_thread_root_lock for
// the whole walk so a concurrently tearing-down child's RemovePendingThreadRoot can't
// mutate the set mid-iteration. *root may be null (e.g. a Nil param) — skipped.
void MemoryManager::CheckPendingThreadRoots()
{
#ifndef _GC_SERIAL
  MUTEX_LOCK(&pending_thread_root_lock);
#endif
  for(auto iter = pending_thread_roots.begin(); iter != pending_thread_roots.end(); ++iter) {
    size_t* obj = **iter;
    if(obj) {
      const bool found = IsAllocated(obj);
      if(found) {
        CheckObject(obj, false, 1);
      }
    }
  }
#ifndef _GC_SERIAL
  MUTEX_UNLOCK(&pending_thread_root_lock);
#endif
}

// Relocate a frame's self, mem[0], if its object was promoted. A young object's
// MARKED_FLAG word holds a forwarding address only once promotion has copied it;
// until then it holds the mark bits, and GC_MARK_BIT is 1. The fixups used to take
// any non-zero word as the new address, so a self that was not forwarded became 1.
// ForwardedAddr accepts only an address that is a member of the old generation (#820).
void MemoryManager::FixupSelf(size_t* mem, StackMethod* method)
{
  const size_t fwd = ForwardedAddr((size_t*)mem[0]);
  if(fwd) {
    mem[0] = fwd;
  }
  else if(GcTraceEnabled()) {
    // Report only a genuine young object start left unforwarded; a stale or interior
    // nursery word is not a self and is expected to fail ForwardedAddr.
    size_t* self = (size_t*)mem[0];
    if(IsYoungCandidate(self) && IsYoungObjectStart(self, GetClass(self)) && self[MARKED_FLAG]) {
      std::wcerr << L"[gc] self not forwarded: method='" << method->GetName() << L"' self=" << (void*)self
                 << L" header=" << (void*)self[MARKED_FLAG] << std::endl;
    }
  }
}

// Fixup phase: relocate each pending self/param if its young object was promoted.
// FixupSlot validates the forwarding target, so a non-pointer/aliasing value is left
// untouched. pending_thread_root_lock pairs with RemovePendingThreadRoot (see
// CheckPendingThreadRoots); the caller holds it -- CollectMemory's sweep takes it
// before allocated_lock, in the one lock order (memory.h).
void MemoryManager::FixupPendingThreadRoots()
{
  for(auto iter = pending_thread_roots.begin(); iter != pending_thread_roots.end(); ++iter) {
    FixupSlot((size_t*)*iter);
  }
}

size_t* MemoryManager::AllocateObject(const long obj_id, size_t* op_stack, size_t stack_pos, bool collect, bool force_old)
{
  // Allocation is a safepoint: park here if another thread is collecting. Reached
  // from JITed code too (it calls back to allocate), so allocation-heavy threads
  // park promptly even without interpreter dispatch polling.
  if(collect) { SafePoint(); }
  StackClass* cls = prgm->GetClass(obj_id);
#ifdef _DEBUG_GC
  assert(cls);
#endif

  size_t* mem = nullptr;
  if(cls) {
    const long inst_size = cls->GetInstanceMemorySize();
    // Instance size comes from class metadata (loader-supplied, unvalidated). A
    // negative or huge value would wrap the size math below (header words, the
    // size word and alignment), under-allocating the object while field stores
    // use the class's declared offsets -> nursery heap overflow. Fail closed,
    // mirroring the AllocateArray overflow guard.
    if(inst_size < 0 || (size_t)inst_size > ~(size_t)0 - sizeof(size_t) * (EXTRA_BUF_SIZE + 2)) {
      std::wcerr << L">>> Object allocation size overflow <<<" << std::endl;
      VmExit(1);
    }
    const size_t size = (size_t)inst_size;
    // The instance size is already in bytes (one word per field, two per function
    // reference), padded to one field word for a zero-field class (see ObjectBlockSize).
    // Keep in step with IsYoungObjectStart and the JIT inline allocator.
    const size_t alloc_size = ObjectBlockSize(size);

    // Total size including the size header for free cache
    const size_t total_size = alloc_size + sizeof(size_t);
    // Align to sizeof(size_t) boundary for bump allocator
    const size_t aligned_total = (total_size + sizeof(size_t) - 1) & ~(sizeof(size_t) - 1);

    // Try young generation bump allocation first. Advance young_offset with a CAS
    // that commits ONLY when the block fits: a plain fetch_add over-advances under
    // concurrency (many threads add past the end without rolling back), leaving
    // young_offset > young_region_size. The collector then uses young_offset as the
    // length of its young walk + reset memset, running off the end of the mapping —
    // promoting garbage as objects (corruption) and overrunning memset (crash).
    // `force_old` skips the nursery: see AllocateObjectNative. A native library
    // reaches Objeck only through a plain store into the argument array, which runs
    // no write barrier, so a young object stored there would not be fixed up when
    // promotion moves it.
    // An object larger than the nursery limit can never fit, and trying would run a
    // collection on every such allocation; it goes straight to the old generation.
    if(young_region && !force_old && aligned_total <= young_region_size) {
      size_t offset = young_offset.load(std::memory_order_relaxed);
      while(offset + aligned_total <= young_region_size) {
        if(young_offset.compare_exchange_weak(offset, offset + aligned_total,
                                              std::memory_order_relaxed)) {
          // Bump allocation succeeded
          size_t* raw_mem = (size_t*)(young_region + offset);
          raw_mem[0] = alloc_size;  // store size for promotion
          mem = raw_mem + 1;
          mem[EXTRA_BUF_SIZE + TYPE] = NIL_TYPE;
          mem[EXTRA_BUF_SIZE + SIZE_OR_CLS] = (size_t)cls;
          mem += EXTRA_BUF_SIZE;
          // Young object: no GC_OLD_BIT, no hash set insert, no mutex.
          // Explicitly clear the GC flag word.
          mem[MARKED_FLAG] = 0;
          // Zero the object's field words here (zero-on-alloc) instead of relying on a
          // post-collection memset of the whole nursery. The old design zeroed the
          // entire used nursery inside the stop-the-world pause (up to nursery-size of
          // memset on every GC -> a big latency spike for allocation-heavy code). The
          // total zeroing work is the same, but moving it to the allocator takes it out
          // of the pause and gives better cache locality (we are about to write the
          // object anyway). Field bytes = alloc_size - the EXTRA_BUF header words.
          memset(mem, 0, (size_t)alloc_size - sizeof(size_t) * EXTRA_BUF_SIZE);
          // release fence: header stores must be visible before this object can be
          // observed as young (pairs with the acquire load of young_offset in IsYoung).
          std::atomic_thread_fence(std::memory_order_release);
          allocation_size.fetch_add(size, std::memory_order_relaxed);
          return mem;
        }
        // CAS failed: offset was reloaded with the current value — re-test and retry
      }
      // Young gen full — collect to promote survivors and reset the nursery.
      if(collect) {
        // Minor GC (scan the remembered set + roots, promote reachable young
        // objects, recycle the nursery without sweeping old gen) is the common,
        // cheap case. Fall back to a full major GC once the old generation has
        // grown past the heap threshold, since only a major GC reclaims dead
        // old-gen objects. Requires the JIT/interpreter write barriers (H1) so the
        // remembered set captures every old->young store.
        if(old_allocation_size > mem_max_size) {
          CollectMajor(op_stack, stack_pos);
        }
        else {
          CollectMinor(op_stack, stack_pos);
        }
        // Retry bump allocation after GC (young_offset reset to 0)
        size_t retry_offset = young_offset.load(std::memory_order_relaxed);
        while(retry_offset + aligned_total <= young_region_size) {
          if(young_offset.compare_exchange_weak(retry_offset, retry_offset + aligned_total,
                                                std::memory_order_relaxed)) {
            size_t* raw_mem = (size_t*)(young_region + retry_offset);
            raw_mem[0] = alloc_size;
            mem = raw_mem + 1;
            mem[EXTRA_BUF_SIZE + TYPE] = NIL_TYPE;
            mem[EXTRA_BUF_SIZE + SIZE_OR_CLS] = (size_t)cls;
            mem += EXTRA_BUF_SIZE;
            mem[MARKED_FLAG] = 0;
            // Zero-on-alloc (see the initial bump path above for the rationale).
            memset(mem, 0, (size_t)alloc_size - sizeof(size_t) * EXTRA_BUF_SIZE);
            std::atomic_thread_fence(std::memory_order_release);
            allocation_size.fetch_add(size, std::memory_order_relaxed);
            return mem;
          }
        }
      }
    }

    // Fallback: old gen allocation
    if(collect && allocation_size + size > mem_max_size) {
      CollectMajor(op_stack, stack_pos);
    }
    mem = GetMemory(alloc_size);
    if(!mem) {
      std::wcerr << L">>> Unable to allocate memory of size: " << alloc_size << L" <<<" << std::endl;
      VmExit(1);
    }
    mem[EXTRA_BUF_SIZE + TYPE] = NIL_TYPE;
    mem[EXTRA_BUF_SIZE + SIZE_OR_CLS] = (size_t)cls;
    mem += EXTRA_BUF_SIZE;
    mem[MARKED_FLAG] |= GC_OLD_BIT;
    LockForOldAllocation();
    allocation_size += size;
    old_allocation_size += size;
    old_generation.insert(mem);
#ifndef _GC_SERIAL
    MUTEX_UNLOCK(&allocated_lock);
#endif

#ifdef _MEM_LOGGING
    mem_logger << mem_cycle << L",alloc,obj," << mem << L"," << size << std::endl;
#endif

#ifdef _DEBUG_GC
    std::wcout << L"# allocating object: addr=" << mem << L"(" << (size_t)mem
          << L"), size=" << size << L" byte(s), used=" << allocation_size << L" byte(s) #" << std::endl;
#endif
  }

  return mem;
}

size_t* MemoryManager::AllocateArray(const size_t size, const MemoryType type, size_t* op_stack, size_t stack_pos, bool collect)
{
  // Allocation safepoint (see AllocateObject).
  if(collect) { SafePoint(); }
  size_t elem_size;
  size_t* mem;
  switch (type) {
  case BYTE_ARY_TYPE:
    elem_size = sizeof(char);
    break;

  case CHAR_ARY_TYPE:
    elem_size = sizeof(wchar_t);
    break;

  case INT_TYPE:
  case INT_ARY_TYPE:
    elem_size = sizeof(size_t);
    break;

  case FLOAT_TYPE:
    elem_size = sizeof(FLOAT_VALUE);
    break;

  default:
    std::wcerr << L">>> Invalid memory allocation <<<" << std::endl;
    VmExit(1);
  }

  // Guard against integer overflow in the size computation: a wrapped value
  // would under-allocate while the logical array bound (mem[0]) stays huge,
  // letting in-range indices address memory past the buffer. Fail closed.
  if(size > (~(size_t)0 - sizeof(size_t) * EXTRA_BUF_SIZE) / elem_size) {
    std::wcerr << L">>> Array allocation size overflow <<<" << std::endl;
    VmExit(1);
  }
  const size_t calc_size = size * elem_size;
  const size_t alloc_size = calc_size + sizeof(size_t) * EXTRA_BUF_SIZE;

  // Allocate in old gen (bump allocator disabled — promotion/fixup cannot safely
  // update all root locations including PDA thread operand stacks)
  if(collect && allocation_size + calc_size > mem_max_size) {
    CollectMajor(op_stack, stack_pos);
  }
  mem = GetMemory(alloc_size);
  if(!mem) {
    std::wcerr << L">>> Unable to allocate memory of size: " << alloc_size << L" <<<" << std::endl;
    VmExit(1);
  }
  mem[EXTRA_BUF_SIZE + TYPE] = type;
  mem[EXTRA_BUF_SIZE + SIZE_OR_CLS] = calc_size;
  mem += EXTRA_BUF_SIZE;
  mem[MARKED_FLAG] |= GC_OLD_BIT;
  LockForOldAllocation();
  allocation_size += calc_size;
  old_allocation_size += calc_size;
  old_generation.insert(mem);
#ifndef _GC_SERIAL
  MUTEX_UNLOCK(&allocated_lock);
#endif

#ifdef _MEM_LOGGING
  mem_logger << mem_cycle << L",alloc,array," << mem << L"," << size << std::endl;
#endif

#ifdef _DEBUG_GC
  std::wcout << L"# allocating array: addr=" << mem << L"(" << (size_t)mem
    << L"), size=" << calc_size << L" byte(s), used=" << allocation_size << L" byte(s) #" << std::endl;
#endif

  return mem;
}

size_t* MemoryManager::GetMemory(size_t size) {
  // A cacheable size is rounded up to its class, so the block returns to the same
  // class when it is freed and can serve any request that maps there.
  if(size <= ALIGN_POOL_MAX) {
    const size_t index = size_class::Ceil(size);
    size_t* mem = GetFreeMemory(index);
    if(mem) {
      return mem;
    }
    size = size_class::Size(index);
  }

  size_t* raw_mem = (size_t*)calloc(size + sizeof(size_t), sizeof(char));
  if(!raw_mem) {
    return nullptr;
  }

#ifdef _DEBUG_GC
  std::wcout << L"*** Raw allocation: address=" << raw_mem << L" ***" << std::endl;
#endif
  raw_mem[0] = size;
  return raw_mem + 1;
}

// Caches a block the sweep freed. The caller holds free_memory_cache_lock: the
// sweep takes it once for all the blocks it frees, not once per block.
void MemoryManager::AddFreeMemory(size_t* raw_mem) {
  const size_t size = raw_mem[0];
  if(size < size_class::MIN_SIZE || size > ALIGN_POOL_MAX) {
    free(raw_mem);
    return;
  }

  free_memory_cache_size += size;

  // Push onto the list of the largest class the block can serve: word [0] keeps
  // the block's usable size, word [1] becomes the next-free link.
  const size_t index = size_class::Floor(size);
  raw_mem[1] = (size_t)free_buckets[index];
  free_buckets[index] = raw_mem;
}

// Pops a cached block of class 'index', or nullptr. Every block on the list is at
// least the class's size, so the head always fits. Hit or miss, the request counts
// toward what the program asked the cache for since the last major collection
// (see the sweep's use of free_memory_cache_demand in CollectMemory).
size_t* MemoryManager::GetFreeMemory(size_t index) {
#ifndef _GC_SERIAL
  MUTEX_LOCK(&free_memory_cache_lock);
#endif
  free_memory_cache_demand += size_class::Size(index);
  size_t* raw_mem = free_buckets[index];
  if(raw_mem) {
    free_buckets[index] = (size_t*)raw_mem[1];
    free_memory_cache_size -= raw_mem[0];
  }
#ifndef _GC_SERIAL
  MUTEX_UNLOCK(&free_memory_cache_lock);
#endif

  if(!raw_mem) {
    return nullptr;
  }
  memset(raw_mem + 1, 0, raw_mem[0]);   // also clears the next link
  return raw_mem + 1;
}

void MemoryManager::ClearFreeMemory() {
#ifndef _GC_SERIAL
  MUTEX_LOCK(&free_memory_cache_lock);
#endif
  for(size_t i = 0; i < FREE_POOL_COUNT; ++i) {
    size_t* raw_mem = free_buckets[i];
    while(raw_mem) {
      size_t* next = (size_t*)raw_mem[1];
      free_memory_cache_size -= raw_mem[0];
      free(raw_mem);
      raw_mem = next;
    }
    free_buckets[i] = nullptr;
  }
#ifndef _GC_SERIAL
  MUTEX_UNLOCK(&free_memory_cache_lock);
#endif
}

INT64_VALUE MemoryManager::GetInstanceId(size_t* mem)
{
  if(!mem) {
    return 0;
  }

  // A mutator holds the lock only here, and allocates nothing while it does, so it
  // never parks holding it; the collector takes it only once the world is stopped.
  std::lock_guard<std::mutex> guard(instance_ids_lock);
  auto found = instance_ids.find(mem);
  if(found != instance_ids.end()) {
    return found->second;
  }
  const INT64_VALUE id = next_instance_id++;
  instance_ids[mem] = id;
  return id;
}

// After a collection has promoted the nursery's survivors and before the nursery is
// reused: a promoted object's ID moves to its new address, and a dead young object's
// ID is forgotten, so the next object allocated at that address gets an ID of its own.
void MemoryManager::RekeyInstanceIds()
{
  std::lock_guard<std::mutex> guard(instance_ids_lock);
  if(instance_ids.empty()) {
    return;
  }

  std::vector<std::pair<size_t*, INT64_VALUE>> moved;
  for(auto iter = instance_ids.begin(); iter != instance_ids.end(); ) {
    size_t* mem = iter->first;
    if(IsYoungCandidate(mem)) {
      const size_t fwd = ForwardedAddr(mem);
      if(fwd) {
        moved.push_back(std::make_pair((size_t*)fwd, iter->second));
      }
      iter = instance_ids.erase(iter);
    }
    else {
      ++iter;
    }
  }
  for(size_t i = 0; i < moved.size(); ++i) {
    instance_ids[moved[i].first] = moved[i].second;
  }
}

size_t* MemoryManager::ValidObjectCast(size_t* mem, long to_id, long* cls_hierarchy, long** cls_interfaces)
{
  // invalid array cast  
  long id = GetObjectID(mem);
  if(id < 0) {
    return nullptr;
  }

  // upcast
  long virtual_cls_id = id;
  while(virtual_cls_id != -1) {
    if (virtual_cls_id == to_id) {
      return mem;
    }
    // update
    virtual_cls_id = cls_hierarchy[virtual_cls_id];
  }

  // check interfaces
  virtual_cls_id = id;
  while(virtual_cls_id != -1) {
    long* interfaces = cls_interfaces[virtual_cls_id];
    if(interfaces) {
      int i = 0;
      long inf_id = interfaces[i];
      while(inf_id > INF_ENDING) {
        if (inf_id == to_id) {
          return mem;
        }
        inf_id = interfaces[++i];
      }
    }
    // update
    virtual_cls_id = cls_hierarchy[virtual_cls_id];
  }

  return nullptr;
}

void MemoryManager::CollectAllMemory(size_t* op_stack, size_t stack_pos)
{
#ifdef _TIMING
  std::wcout << L"=========================================" << std::endl;
  clock_t start = clock();
#endif

  // The pause as mutators see it: the trylock below either succeeds at once or
  // returns without collecting, so this includes the stop-the-world handshake.
  const std::chrono::steady_clock::time_point pause_start = std::chrono::steady_clock::now();

#ifndef _GC_SERIAL
#ifdef _WIN32
  // only one thread at a time can invoke the gargabe collector
  if(!TryEnterCriticalSection(&marked_sweep_lock)) {
    gc_contention.fetch_add(1, std::memory_order_relaxed);
    // Another thread is collecting. Count as parked (this thread's VM roots are
    // stable while it blocks here) and wait the collection out, rather than
    // mutating concurrently. A one-shot SafePoint would race the collector
    // setting stw_active just after it won the lock.
    BeginBlocking();
    EnterCriticalSection(&marked_sweep_lock);
    LeaveCriticalSection(&marked_sweep_lock);
    EndBlocking();
    return;
  }
#else
  if(pthread_mutex_trylock(&marked_sweep_lock)) {
    gc_contention.fetch_add(1, std::memory_order_relaxed);
    BeginBlocking();
    pthread_mutex_lock(&marked_sweep_lock);
    pthread_mutex_unlock(&marked_sweep_lock);
    EndBlocking();
    return;
  }
#endif

  // Stop the world: wait until every OTHER mutator has parked at a safepoint, so
  // the marker scans a complete, stable root set and never frees a live object
  // whose root is in a running thread's registers / mid-opcode C-locals.
  MUTEX_LOCK(&stw_lock);
  stw_active.store(true, std::memory_order_release);
  WaitForMutatorsToPark();
  MUTEX_UNLOCK(&stw_lock);
#endif

  // Major collection mode. Set HERE, under marked_sweep_lock, not in the
  // CollectMajor caller: an unlocked store there could land mid-CollectMinor (which
  // set it true under the lock), flipping that minor sweep to major-mode and
  // freeing live old-gen objects (UAF). Mirrors CollectMinor's locked store.
  minor_gc_mode.store(false, std::memory_order_release);

  if(gc_verify) {
    VerifyBeforeCollection(false);
  }
  if(gc_roots_audit) {
    AuditRoots();
  }

  CollectionInfo* info = new CollectionInfo;
  info->op_stack = op_stack;
  info->stack_pos = stack_pos;

  CollectMemory(info);

  if(gc_verify) {
    VerifyAfterCollection(false);
  }

#ifndef _GC_SERIAL
  // Resume the world.
  MUTEX_LOCK(&stw_lock);
  stw_active.store(false, std::memory_order_release);
  WAKE_ALL_CONDITION(&stw_cv);
  MUTEX_UNLOCK(&stw_lock);
#endif

  RecordPause(pause_start);

#ifndef _GC_SERIAL
  MUTEX_UNLOCK(&marked_sweep_lock);
#endif

  delete info;
  info = nullptr;

#ifdef _TIMING
  clock_t end = clock();
  std::wcout << L"Collection: size=" << mem_max_size << L", time=" << (double)(end - start) / CLOCKS_PER_SEC << L" second(s)." << std::endl;
  std::wcout << L"=========================================" << std::endl << std::endl;
#endif
}

#ifdef _WIN32
unsigned int MemoryManager::CollectMemory(void* arg)
#else
void* MemoryManager::CollectMemory(void* arg)
#endif
{
#ifdef _TIMING
  clock_t start = clock();
#endif

  CollectionInfo* info = (CollectionInfo*)arg;
  const size_t saved_stack_pos = info->stack_pos;  // Save before CheckStack modifies it

  // which operand-stack words are not roots, before any thread marks or fixes up
  ComputeStackRoots();

  // always-on collection statistics (independent of _MEM_LOGGING / _DEBUG_GC).
  // This is the single choke point for both minor and major collections; the
  // minor_gc_mode flag distinguishes which is running.
  if(minor_gc_mode.load(std::memory_order_acquire)) {
    minor_gc_count.fetch_add(1, std::memory_order_relaxed);
  }
  else {
    major_gc_count.fetch_add(1, std::memory_order_relaxed);
  }

  // The pause is timed by the callers (CollectMinor / CollectAllMemory), so it
  // includes the stop-the-world handshake and the minor dirty-list scan.

#ifdef _DEBUG_GC
  size_t start = allocation_size;
  std::wcout << std::dec << std::endl << L"=========================================" << std::endl;
#ifdef _WIN32  
  std::wcout << L"Starting Garbage Collection; thread=" << GetCurrentThread() << std::endl;
#else
  std::wcout << L"Starting Garbage Collection; thread=" << pthread_self() << std::endl;
#endif  
  std::wcout << L"=========================================" << std::endl;
  std::wcout << L"## Marking memory ##" << std::endl;
#endif

#ifndef _GC_SERIAL
#ifdef _WIN32
  const int num_threads = 3;
  HANDLE thread_ids[num_threads];

  thread_ids[0] = (HANDLE)_beginthreadex(nullptr, 0, CheckStatic, info, 0, nullptr);
  if(!thread_ids[0]) {
    std::wcerr << L"Unable to create garbage collection thread!" << std::endl;
    VmExit(-1);
  }

  thread_ids[1] = (HANDLE)_beginthreadex(nullptr, 0, CheckStack, info, 0, nullptr);
  if(!thread_ids[1]) {
    std::wcerr << L"Unable to create garbage collection thread!" << std::endl;
    VmExit(-1);
  }

  thread_ids[2] = (HANDLE)_beginthreadex(nullptr, 0, CheckPdaRoots, nullptr, 0, nullptr);
  if(!thread_ids[2]) {
    std::wcerr << L"Unable to create garbage collection thread!" << std::endl;
    VmExit(-1);
  }

  // join all mark threads
  if(WaitForMultipleObjects(num_threads, thread_ids, TRUE, INFINITE) != WAIT_OBJECT_0) {
    std::wcerr << L"Unable to join garbage collection threads!" << std::endl;
    VmExit(-1);
  }

  for(int i=0; i < num_threads; ++i) {
    CloseHandle(thread_ids[i]);
  }
#else
  pthread_attr_t attrs;
  pthread_attr_init(&attrs);
  pthread_attr_setdetachstate(&attrs, PTHREAD_CREATE_JOINABLE);
  
  pthread_t static_thread;
  if(pthread_create(&static_thread, &attrs, CheckStatic, (void*)info)) {
    std::wcerr << L"Unable to create garbage collection thread!" << std::endl;
    VmExit(-1);
  }

  pthread_t stack_thread;
  if(pthread_create(&stack_thread, &attrs, CheckStack, (void*)info)) {
    std::wcerr << L"Unable to create garbage collection thread!" << std::endl;
    VmExit(-1);
  }

  pthread_t pda_thread;
  if(pthread_create(&pda_thread, &attrs, CheckPdaRoots, nullptr)) {
    std::wcerr << L"Unable to create garbage collection thread!" << std::endl;
    VmExit(-1);
  }
  
  pthread_attr_destroy(&attrs);
  
  // join all of the mark threads
  void *status;

  if(pthread_join(static_thread, &status)) {
    std::wcerr << L"Unable to join garbage collection threads!" << std::endl;
    VmExit(-1);
  }
  
  if(pthread_join(stack_thread, &status)) {
    std::wcerr << L"Unable to join garbage collection threads!" << std::endl;
    VmExit(-1);
  }

  if(pthread_join(pda_thread, &status)) {
    std::wcerr << L"Unable to join garbage collection threads!" << std::endl;
    VmExit(-1);
  }
#endif  
#else
  CheckStatic(nullptr);
  CheckStack(info);
  CheckPdaRoots(nullptr);
  CheckJitRoots(nullptr);
#endif

  // mark threads joined; promotion has not yet rewritten the nursery's flag words
  if(gc_verify) {
    VerifyAfterMark();
  }

#ifdef _TIMING
  clock_t end = clock();
  std::wcout << std::dec << L"Mark time: " << (double)(end - start) / CLOCKS_PER_SEC << L" second(s)." << std::endl;
  start = clock();
#endif
  
  // sweep memory
#ifdef _DEBUG_GC
  std::wcout << L"## Sweeping memory ##" << std::endl;
#endif

  // Sweep phase: mark threads have already joined. allocated_lock protects the
  // old_generation set from concurrent allocations; marked_lock is no longer
  // needed here since MarkMemory uses lock-free CAS.
  //
  // LOCK ORDER (see the declarations in memory.h): the root-set locks come
  // BEFORE allocated_lock. The fixup below walks the root sets under
  // allocated_lock, so the three locks it needs are taken here, first, and
  // FixupRoots takes none itself.
  //
  // This used to take allocated_lock alone and let FixupRoots take the root-set
  // locks inside it: the reverse of the mark threads' order. No deadlock was
  // reachable -- the mark threads are joined above, and marked_sweep_lock admits
  // one collector at a time, so the two orders never ran together -- but that
  // was an invariant held by code far from the locks, one overlap of sweep and
  // marking away from an ABBA hang, and ThreadSanitizer (lock-order-inversion)
  // and Coverity (CID 1677214) both reported it. With one order there is
  // nothing to keep true by hand.
  //
  // Holding the root-set locks for the whole sweep, rather than only around the
  // fixup, blocks nothing that could otherwise run: every registered mutator is
  // parked, and a thread that is starting or tearing down (Add/RemovePdaMethodRoot,
  // Add/RemovePendingThreadRoot, each taking one of these locks and no other)
  // only waits a little longer than it already did for the fixup.
#ifndef _GC_SERIAL
  MUTEX_LOCK(&pda_monitor_lock);
  MUTEX_LOCK(&pda_frame_lock);
  MUTEX_LOCK(&pending_thread_root_lock);
  MUTEX_LOCK(&allocated_lock);
#endif

#ifdef _DEBUG_GC
  std::wcout << L"-----------------------------------------" << std::endl;
  std::wcout << L"Sweeping..." << std::endl;
  std::wcout << L"-----------------------------------------" << std::endl;
#endif

  // --- Promote surviving young objects to old gen ---
  std::vector<size_t*> promoted_objects;
  size_t young_used = young_offset.load(std::memory_order_relaxed);
  size_t dead_young_size = 0;
  size_t promoted_count = 0;
  size_t promoted_bytes = 0;

  // Linear walk through young region
  uint8_t* scan_ptr = young_region;
  while(scan_ptr < young_region + young_used) {
    size_t* raw_mem = (size_t*)scan_ptr;
    size_t alloc_size = raw_mem[0];
    size_t total = sizeof(size_t) + alloc_size;

    // Alignment: round up total to sizeof(size_t) boundary (matches allocation alignment)
    total = (total + sizeof(size_t) - 1) & ~(sizeof(size_t) - 1);

    size_t* mem = raw_mem + 1 + EXTRA_BUF_SIZE;

    // Get object size for accounting
    size_t mem_size;
    if(mem[TYPE] == NIL_TYPE) {
      StackClass* cls = (StackClass*)mem[SIZE_OR_CLS];
      mem_size = cls ? cls->GetInstanceMemorySize() : 0;
    }
    else {
      mem_size = mem[SIZE_OR_CLS];
    }

    if(mem[MARKED_FLAG] & GC_MARK_BIT) {
      // Promote to old gen: allocate, copy, store forwarding pointer. A survivor that
      // cannot be copied is fatal (G6): every reference to it would dangle once the
      // nursery resets below, and no fixup can recover that.
      size_t* new_raw = (size_t*)calloc(total, 1);
      if(!new_raw) {
        FatalCollectorOutOfMemory(total);
      }
      memcpy(new_raw, raw_mem, total);
      size_t* new_mem = new_raw + 1 + EXTRA_BUF_SIZE;
      new_mem[MARKED_FLAG] = GC_OLD_BIT | GC_MARK_BIT;  // set old bit + keep mark bit so sweep preserves it
      // Both containers can throw bad_alloc; never let it unwind out of stop-the-world
      // with both GC locks held and every other mutator parked (G15).
      try {
        old_generation.insert(new_mem);
        promoted_objects.push_back(new_mem);
      }
      catch(const std::bad_alloc&) {
        FatalCollectorOutOfMemory(total);
      }
      old_allocation_size += mem_size;
      promoted_count++;
      promoted_bytes += total;
      // Store forwarding pointer in young region (safe — region is about to be reclaimed)
      mem[MARKED_FLAG] = (size_t)new_mem;
    }
    else {
      // Dead young object
      dead_young_size += mem_size;
    }

    scan_ptr += total;
  }
  // One atomic subtraction for the walk, not one per dead object: the world is
  // stopped, so nothing reads the count in between.
  allocation_size -= dead_young_size;

  // instance IDs follow promoted objects and drop dead young ones (forwarding words
  // are in place, and the nursery has not been reset)
  try {
    RekeyInstanceIds();
  }
  catch(const std::bad_alloc&) {
    FatalCollectorOutOfMemory(0);
  }

  // --- Sweep old generation (major GC only) ---
  size_t dead_old_count = 0;
  size_t dead_old_size = 0;
  [[maybe_unused]] const size_t prev_old_size = old_generation.size();

  if(!minor_gc_mode.load(std::memory_order_acquire)) {
    // Major GC: free dead old-gen objects. One hold of the instance-ID lock covers the
    // whole sweep (ForgetInstanceId needs it): every mutator is parked, and none parks
    // holding it, so it is never contended and costs nothing per object.
    std::lock_guard<std::mutex> instance_ids_guard(instance_ids_lock);
    // One hold of the free-list lock for every block this sweep caches. AddFreeMemory
    // used to take it per block: a lock and an unlock for each dead array.
#ifndef _GC_SERIAL
    MUTEX_LOCK(&free_memory_cache_lock);
#endif
    for(auto iter = old_generation.begin(); iter != old_generation.end(); ) {
      size_t* mem = *iter;
      if(mem[MARKED_FLAG] & GC_MARK_BIT) {
        mem[MARKED_FLAG] &= ~(GC_MARK_BIT | GC_TRACED_BIT);
        ++iter;
      }
      else {
        size_t mem_size;
        if(mem[TYPE] == NIL_TYPE) {
          StackClass* cls = (StackClass*)mem[SIZE_OR_CLS];
          mem_size = cls ? cls->GetInstanceMemorySize() : mem[SIZE_OR_CLS];
        }
        else {
          mem_size = mem[SIZE_OR_CLS];
        }
        dead_old_size += mem_size;
        dead_old_count++;

        ForgetInstanceId(mem);

        size_t* tmp = mem - EXTRA_BUF_SIZE;
        AddFreeMemory(tmp - 1);

#ifdef _DEBUG_GC
        std::wcout << L"# freeing old memory: addr=" << mem << L"(" << (size_t)mem
              << L"), size=" << mem_size << L" byte(s) #" << std::endl;
#endif
        iter = old_generation.erase(iter);
      }
    }
#ifndef _GC_SERIAL
    MUTEX_UNLOCK(&free_memory_cache_lock);
#endif
    // once for the sweep, not once per dead object (allocation_size is atomic)
    allocation_size -= dead_old_size;
    old_allocation_size -= dead_old_size;
  }
  else {
    // Minor GC: just clear mark bits on old objects
    for(auto iter = old_generation.begin(); iter != old_generation.end(); ++iter) {
      size_t* mem = *iter;
      mem[MARKED_FLAG] &= ~(GC_MARK_BIT | GC_TRACED_BIT);
    }
  }

  // --- Fixup phase: replace young pointers with forwarded old-gen addresses ---
  if(young_used > 0) {
    // Fix up roots (use saved_stack_pos since CheckStack decremented info->stack_pos to -1).
    // Its frame list can throw bad_alloc; fatal rather than unwinding out of STW (G15).
    try {
      FixupRoots(info->op_stack, saved_stack_pos);
    }
    catch(const std::bad_alloc&) {
      FatalCollectorOutOfMemory(0);
    }

    // Fix up old-gen objects
    size_t dc = dirty_count.load(std::memory_order_relaxed);
    bool overflow = dc > DIRTY_LIST_MAX;

    if(overflow || !minor_gc_mode.load(std::memory_order_acquire)) {
      // Overflow or major GC: scan all old-gen objects
      for(auto iter = old_generation.begin(); iter != old_generation.end(); ++iter) {
        FixupObject(*iter);
      }
    }
    else {
      // Minor GC: only fix up dirty objects + promoted objects
      for(size_t i = 0; i < dc; ++i) {
        // Dirty object might have been freed during major sweep — check it's still valid
        if(dirty_list[i] && old_generation.count(dirty_list[i])) {
          FixupObject(dirty_list[i]);
        }
      }
      for(size_t i = 0; i < promoted_objects.size(); ++i) {
        FixupObject(promoted_objects[i]);
      }
    }

    // Reset young region. The nursery is NO LONGER memset here: objects are zeroed at
    // allocation time (zero-on-alloc, see AllocateObject / the JIT inline allocator),
    // which moves this potentially nursery-sized memset out of the stop-the-world pause.
    young_offset.store(0, std::memory_order_relaxed);
  }

  // hand the verifier this collection's promotions (checked after the lock drops)
  if(gc_verify) {
    VerifyNotePromoted(promoted_objects);
  }

  // --- Clear dirty list and RSET bits ---
  {
    size_t dc = dirty_count.load(std::memory_order_acquire);
    if(dc > DIRTY_LIST_MAX) {
      // Overflow: objects dirtied past DIRTY_LIST_MAX had GC_RSET_BIT set by the
      // write barrier but were never recorded in dirty_list, so the list-based clear
      // would miss them and leave a stale rset bit that permanently suppresses their
      // future write barrier. Clear the bit across all of old gen instead.
      for(auto iter = old_generation.begin(); iter != old_generation.end(); ++iter) {
        (*iter)[MARKED_FLAG] &= ~GC_RSET_BIT;
      }
      for(size_t i = 0; i < DIRTY_LIST_MAX; ++i) {
        dirty_list[i] = nullptr;
      }
    }
    else {
      for(size_t i = 0; i < dc; ++i) {
        if(dirty_list[i] && old_generation.count(dirty_list[i])) {
          dirty_list[i][MARKED_FLAG] &= ~GC_RSET_BIT;
        }
        dirty_list[i] = nullptr;
      }
    }
    dirty_count.store(0, std::memory_order_release);
  }

  // The next major collection runs once the heap has grown by as much again as
  // survived this one: the threshold is GC_HEAP_GROWTH times the live heap, and
  // never below MEM_START_MAX. Only a major GC sets it, since only a major GC
  // measures the old generation.
  //
  // The old policy grew the threshold only after eight majors in a row freed
  // NOTHING, and shrank it after 24 that freed anything. A program that keeps a
  // large data set while making temporaries -- any table or model -- never met
  // the first condition, so once its live data passed the 8 MB start, nearly
  // every array allocation ran a full collection: saving and loading a 70,000-row
  // table ran 137 majors, each scanning hundreds of megabytes. Sized to the live
  // heap, collection work stays proportional to allocation.
  //
  // A threshold given with --gc-threshold is how stress runs force frequent
  // collections, so it holds exactly as given while a major leaves at least a
  // quarter of it free. Once more than three quarters of it survive, the next
  // major waits for the heap to grow GC_HEAP_GROWTH times the live size -- what
  // it would do with no flag, without the MEM_START_MAX floor -- and the given
  // value returns as soon as the live heap fits under it again. Held fixed
  // whatever survived, a threshold below the live heap ran a full collection on
  // EVERY old-generation allocation, each scanning everything kept: 800 objects
  // kept under --gc-threshold=64k cost 200,240 majors and 127 s. Either way the
  // collector does at most GC_FIXED_HEADROOM_DIV times the work per byte
  // allocated that the default policy does.
  if(!minor_gc_mode.load(std::memory_order_acquire)) {
    const size_t live = allocation_size.load(std::memory_order_relaxed);
    if(!mem_fixed_size) {
      mem_max_size = live > MEM_START_MAX / GC_HEAP_GROWTH ? live * GC_HEAP_GROWTH : MEM_START_MAX;
    }
    else if(live <= mem_fixed_threshold - mem_fixed_threshold / GC_FIXED_HEADROOM_DIV) {
      mem_max_size = mem_fixed_threshold;
    }
    else {
      mem_max_size = live * GC_HEAP_GROWTH;
      // once per run: say why collections have become less frequent than asked
      static bool reported = false;
      if(!reported && GcTraceEnabled()) {
        reported = true;
        std::wcerr << L"[gc-trace] live heap " << live << L" bytes is over three quarters of --gc-threshold="
                   << mem_fixed_threshold << L"; the next major waits until the heap reaches " << mem_max_size
                   << L" bytes, and the threshold returns once the live heap fits under it" << std::endl;
      }
    }
  }

  // Clear the free memory cache if oversized: when it holds more than the heap
  // threshold, unless the program is drawing on it and is not contending for it.
  //
  // The threshold alone was the old rule, and it compares unlike things: the cache
  // counts whole blocks (header words and size-class rounding included) while the
  // threshold counts payload, so a program that allocates one threshold's worth of
  // small arrays between majors frees more than a threshold's worth of blocks. A
  // loop of Char[8] (132 payload bytes in a 160-byte block) had its whole cache
  // freed at every major and then called calloc for every array until the next: a
  // quarter of its time was malloc and free (docs/ARRAY_ALLOCATION.md). What the
  // program asked for in the last cycle is what it is likely to ask for in the
  // next, so a cache of up to twice that is kept. A cache that the next cycle does
  // not draw on is freed by the major after it, one cycle later than before.
  //
  // Not when threads are queueing to allocate, though: then the old rule applies.
  // With 4 to 16 threads doing nothing but allocating arrays, keeping the cache
  // cost up to 8% more time and 26% more CPU than clearing it. (The likely reason,
  // not established: the cache hands blocks back in the order the sweep found them,
  // so threads allocating at once get neighbours and write to the same cache
  // lines, where the C allocator gives each thread memory of its own.) An
  // allocation that had to wait for allocated_lock is the sign of such a program:
  // none does with one allocating thread, and 28% to 52% of those sampled did in
  // that test. The line is drawn at one in sixteen (LockForOldAllocation).
  //
  // Only a major collection sweeps the old generation, so only a major adds to the
  // cache or ends a cycle of demand; a minor leaves all of it alone.
  if(!minor_gc_mode.load(std::memory_order_acquire)) {
    // allocated_lock, which guards the two counts, is held
    const bool contended = old_allocation_waits * 16 > old_allocation_probes;
    old_allocation_probes = old_allocation_waits = 0;
#ifndef _GC_SERIAL
    MUTEX_LOCK(&free_memory_cache_lock);
#endif
    const size_t cached = free_memory_cache_size;
    const size_t demand = free_memory_cache_demand;
    free_memory_cache_demand = 0;
#ifndef _GC_SERIAL
    MUTEX_UNLOCK(&free_memory_cache_lock);
#endif
    if(cached > mem_max_size && (contended || cached / 2 > demand)) {
      ClearFreeMemory();
    }
  }

#ifndef _GC_SERIAL
  MUTEX_UNLOCK(&allocated_lock);
  MUTEX_UNLOCK(&pending_thread_root_lock);
  MUTEX_UNLOCK(&pda_frame_lock);
  MUTEX_UNLOCK(&pda_monitor_lock);
#endif

#ifdef _MEM_LOGGING
  mem_cycle++;
#endif

#ifdef _DEBUG_GC
  std::wcout << L"===============================================================" << std::endl;
  std::wcout << L"Finished Collection: promoted=" << promoted_count
        << L", dead_young=" << dead_young_size << L" byte(s)"
        << L", dead_old=" << dead_old_count
        << L", alloc=" << allocation_size << L" byte(s)" << std::endl;
  std::wcout << L"===============================================================" << std::endl;
#endif

#ifdef _TIMING
  end = clock();
  std::wcout << std::dec << L"Sweep time: " << (double)(end - start) / CLOCKS_PER_SEC << L" second(s)." << std::endl;
#endif

  // Phase 3 metrics: promotion and the alloc-since-GC snapshot (pause: RecordPause).
  {
    gc_promoted_last.store(promoted_count, std::memory_order_relaxed);
    gc_promoted_total.fetch_add(promoted_count, std::memory_order_relaxed);
    gc_promoted_bytes_total.fetch_add(promoted_bytes, std::memory_order_relaxed);
    gc_alloc_at_last.store(allocation_size.load(std::memory_order_relaxed), std::memory_order_relaxed);
  }

  return 0;
}

#ifdef _WIN32
unsigned int MemoryManager::CheckStatic([[maybe_unused]] void* arg)
#else
void* MemoryManager::CheckStatic([[maybe_unused]] void* arg)
#endif
{
  StackClass** clss = prgm->GetClasses();
  const int cls_num = static_cast<int>(prgm->GetClassNumber());

  for(int i = 0; i < cls_num; ++i) {
    StackClass* cls = clss[i];
    CheckMemory(cls->GetClassMemory(), cls->GetClassDeclarations(), cls->GetNumberClassDeclarations(), 0);
  }

  // Mark self/param of threads still mid-spawn (raw pointers a child has not yet
  // installed into its own scannable roots). Piggybacks on this mark thread.
  CheckPendingThreadRoots();

  return 0;
}

#ifdef _WIN32
unsigned int MemoryManager::CheckStack(void* arg)
#else
void* MemoryManager::CheckStack(void* arg)
#endif
{
  CollectionInfo* info = (CollectionInfo*)arg;
#ifdef _DEBUG_GC
  std::wcout << L"----- Marking Stack: stack: pos=" << info->stack_pos 
#ifdef _WIN32  
        << L"; thread=" << GetCurrentThread() << L" -----" << std::endl;
#else
        << L"; thread=" << pthread_self() << L" -----" << std::endl;
#endif    
#endif

  const std::vector<bool>* non_refs = StackNonRefs(info->op_stack);
  while((int64_t)info->stack_pos > -1) {
    if(IsStackNonRef(non_refs, info->stack_pos)) {
      info->stack_pos--;
      continue;
    }
    size_t* check_mem = (size_t*)info->op_stack[info->stack_pos--];
    const bool found = IsAllocated(check_mem);
    if(found) {
      CheckObject(check_mem, false, 1);
    }
  }

    
  return 0;  
}

#ifdef _WIN32
unsigned int MemoryManager::CheckJitRoots([[maybe_unused]] void* arg)
#else
void* MemoryManager::CheckJitRoots([[maybe_unused]] void* arg)
#endif
{
#ifndef _GC_SERIAL
  MUTEX_LOCK(&jit_frame_lock);
#endif  

#ifdef _DEBUG_GC
  std::wcout << L"---- Marking JIT method root(s): num=" << jit_frames.size()
#ifdef _WIN32
        << L"; thread=" << GetCurrentThread() << L" ------" << std::endl;
#else
        << L"; thread=" << pthread_self() << L" ------" << std::endl;
#endif    
  std::wcout << L"memory types: " << std::endl;
#endif
  
  for(size_t i = 0; i < jit_frames.size(); ++i) {
    StackFrame* frame = jit_frames[i];
    StackMethod* method = frame->method;
    size_t* mem = frame->jit_mem;
    size_t* self = (size_t*)frame->mem[0];
    const long dclrs_num = method->GetNumberDeclarations();
    const bool gc_trace = GcTraceEnabled();
    if(gc_trace) {
      std::wcerr << L"[gc] jit frame '" << method->GetName() << L"' mem=" << (void*)mem << L" self=" << (void*)self
                 << L" dclrs=" << dclrs_num << std::endl;
    }

#ifdef _DEBUG_GC
    std::wcout << L"\t===== JIT method: name=" << method->GetName() << L", id=" << method->GetClass()->GetId()
      << L"," << method->GetId() << L"; addr=" << method << L"; mem=" << mem << L"; self=" << self
      << L"; num=" << method->GetNumberDeclarations() << L" =====" << std::endl;
#endif

    if(mem) {
#ifdef JIT_LAYOUT_ARM64
      size_t* start = mem - 1;
#endif
      
      // check self
      if(!method->IsLambda()) {
        CheckObject(self, true, 1);
      }

      StackDclr** dclrs = method->GetDeclarations();
#ifdef JIT_LAYOUT_ARM64
      // front to back...
      if(method->HasAndOr()) {
        // The and/or temporary (slot 0) has no declaration, and it is not only
        // a Bool: a conditional's value meets at its join there, an object for
        // 'c ? a : b' over objects, and so does a Try() receiver (#1429-#1431).
        // Since GC roots phase 5 the compiled method carries it through a
        // TMP_REF_* slot across every point that can collect (SpillPending),
        // where it is marked and relocated with the other references, so the
        // slot itself is not a root. Under OBJECK_GC_ROOTS=conservative it is
        // scanned the old way.
        if(gc_roots_conservative) {
          CheckUntypedSlot(mem);
        }
        mem++;
      }

      for(int j = 0; j < dclrs_num; ++j) {
#else
      // front to back...
      for(long j = dclrs_num - 1; j >= 0; --j) {
#endif
        if(gc_trace) {
          std::wcerr << L"[gc]   slot " << j << L" type=" << dclrs[j]->type << L" value=" << (void*)(*mem) << std::endl;
        }
        // update address based upon type
        switch(dclrs[j]->type) {
        case FUNC_PARM: {
          size_t* lambda_mem = (size_t*) * (mem + 1);
          const size_t mthd_cls_id = *mem;
          const long virtual_cls_id = (mthd_cls_id >> (16 * (1))) & 0xFFFF;
          const long mthd_id = (mthd_cls_id >> (16 * (0))) & 0xFFFF;
#ifdef _DEBUG_GC
          std::wcout << L"\t" << j << L": FUNC_PARM: id=(" << virtual_cls_id << L"," << mthd_id << L"), mem=" << lambda_mem << std::endl;
#endif
          std::pair<int, StackDclr**> closure_dclrs = ClosureDeclarationsOf(prgm, virtual_cls_id, static_cast<int>(mthd_id));
          if(MarkClosureCaptures(lambda_mem)) {
            CheckMemory(lambda_mem, closure_dclrs.second, closure_dclrs.first, 1);
          }
          // update
          mem += 2;
        }
          break;

        case CHAR_PARM:
        case INT_PARM:
#ifdef _DEBUG_GC
          std::wcout << L"\t" << j << L": CHAR_PARM/INT_PARM: value=" << (*mem) << std::endl;
#endif
          // update
          mem++;
          break;

        case FLOAT_PARM: {
#ifdef _DEBUG_GC
          FLOAT_VALUE value;
          memcpy(&value, mem, sizeof(FLOAT_VALUE));
          std::wcout << L"\t" << j << L": FLOAT_PARM: value=" << value << std::endl;
#endif
          // update
          mem++;
        }
          break;

        case BYTE_ARY_PARM:
#ifdef _DEBUG_GC
          std::wcout << L"\t" << j << L": BYTE_ARY_PARM: addr=" << (size_t*)(*mem) << L"("
            << (size_t)(*mem) << L"), size=" << ((*mem) ? ((size_t*)(*mem))[SIZE_OR_CLS] : 0)
            << L" byte(s)" << std::endl;
#endif
          // mark data
          MarkMemory((size_t*)(*mem));
          // update
          mem++;
          break;

        case CHAR_ARY_PARM:
#ifdef _DEBUG_GC
          std::wcout << L"\t" << j << L": CHAR_ARY_PARM: addr=" << (size_t*)(*mem) << L"(" << (size_t)(*mem)
            << L"), size=" << ((*mem) ? ((size_t*)(*mem))[SIZE_OR_CLS] : 0)
            << L" byte(s)" << std::endl;
#endif
          // mark data
          MarkMemory((size_t*)(*mem));
          // update
          mem++;
          break;

        case INT_ARY_PARM:
#ifdef _DEBUG_GC
          std::wcout << L"\t" << j << L": INT_ARY_PARM: addr=" << (size_t*)(*mem)
            << L"(" << (size_t)(*mem) << L"), size="
            << ((*mem) ? ((size_t*)(*mem))[SIZE_OR_CLS] : 0)
            << L" byte(s)" << std::endl;
#endif
          // mark data
          MarkMemory((size_t*)(*mem));
          // update
          mem++;
          break;

        case FLOAT_ARY_PARM:
#ifdef _DEBUG_GC
          std::wcout << L"\t" << j << L": FLOAT_ARY_PARM: addr=" << (size_t*)(*mem)
            << L"(" << (size_t)(*mem) << L"), size=" << L" byte(s)"
            << ((*mem) ? ((size_t*)(*mem))[SIZE_OR_CLS] : 0) << std::endl;
#endif
          // mark data
          MarkMemory((size_t*)(*mem));
          // update
          mem++;
          break;

        case OBJ_PARM: {
#ifdef _DEBUG_GC
          std::wcout << L"\t" << j << L": OBJ_PARM: addr=" << (size_t*)(*mem)
            << L"(" << (size_t)(*mem) << L"), id=";
          if(*mem) {
            StackClass* tmp = (StackClass*)((size_t*)(*mem))[SIZE_OR_CLS];
           std::wcout << L"'" << tmp->GetName() << L"'" << std::endl;
          }
          else {
            std::wcout << L"Unknown" << std::endl;
          }
#endif
          // check object
          CheckObject((size_t*)(*mem), true, 1);
          // update
          mem++;
        }
          break;

        case OBJ_ARY_PARM:
#ifdef _DEBUG_GC
          std::wcout << L"\t" << j << L": OBJ_ARY_PARM: addr=" << (size_t*)(*mem) << L"("
            << (size_t)(*mem) << L"), size=" << ((*mem) ? ((size_t*)(*mem))[SIZE_OR_CLS] : 0)
            << L" byte(s)" << std::endl;
#endif
          // mark data
          if(MarkMemory((size_t*)(*mem))) {
            size_t* array = (size_t*)(*mem);
            const size_t size = array[0];
            const size_t dim = array[1];
            size_t* objects = (size_t*)(array + 2 + dim);
            for(size_t k = 0; k < size; ++k) {
              CheckObject((size_t*)objects[k], true, 2);
            }
          }
          // update
          mem++;
          break;

        default:
          break;
        }
      }

      // The spill slots: the values a compiled method keeps pending across a
      // call, a loop-header park or a libm call go to its TMP_* slots
      // (SpillPending on AMD64, ProcessStackCallback and the safepoint on
      // ARM64).
#ifdef JIT_LAYOUT_ARM64
      // ARM64 (GC roots phase 4): start is the RED_ZONE word below the and/or
      // temp (scanned above) and the locals; the frame's typed spill slots lie
      // below it at fixed distances. Only the TMP_REF_* slots, which hold
      // references and whatever the map could not type, are read; the
      // TMP_VAL_* slots hold Ints the map proved and the TMP_SCR_* slots
      // scratch saves, and neither is a root. Under OBJECK_GC_ROOTS=
      // conservative the old window over every slot is scanned instead: the
      // negative control for gc_address_int_pending.
      if(gc_roots_conservative) {
        for(int i = 0; i < Runtime::JitFrameLayout::CONSERVATIVE_WINDOW; ++i) {
          CheckUntypedSlot(&start[-i]);
        }
      }
      else {
        for(int k = 0; k < Runtime::JitFrameLayout::TMP_REF_SLOTS; ++k) {
          size_t* slot = Runtime::JitFrameLayout::RefSlot(start, k);
          if(gc_trace && *slot) {
            std::wcerr << L"[gc]   ref slot " << k << L" @" << (void*)slot << L" -> " << (void*)(*slot) << std::endl;
          }
          CheckUntypedSlot(slot);
        }
        if(gc_roots_audit) {
          for(int k = 0; k < Runtime::JitFrameLayout::TMP_VAL_SLOTS; ++k) {
            AuditJitValueSlot(Runtime::JitFrameLayout::ValSlot(start, k), method, k);
          }
        }
      }
#else
      // AMD64 (GC roots phase 3): mem is the word after the declared locals,
      // the and/or temporary when the method has one, which is still scanned
      // conservatively (it is typed in phase 5). The frame's spill slots are
      // typed: only the TMP_REF_* slots, which hold references and whatever
      // the map could not type, are read; the TMP_VAL_* slots hold Ints the
      // map proved and the TMP_SCR_* slots scratch saves, and neither is a
      // root, so an Int equal to a moved object's address is never relocated
      // (docs/GC_ROOTS_DESIGN.md section 3.3). Under OBJECK_GC_ROOTS=
      // conservative the old window over every slot is scanned instead: the
      // negative control for gc_address_int_pending.
      const bool has_andor = method->HasAndOr();
      if(gc_roots_conservative) {
        for(int i = 0; i < Runtime::JitFrameLayout::CONSERVATIVE_WINDOW; ++i) {
          CheckUntypedSlot(&mem[i]);
        }
      }
      else {
        // the and/or temp (mem[0] when the method has one) is not a root since
        // GC roots phase 5: the compiled method carries it through a TMP_REF_*
        // slot across every point that can collect (SpillPending)
        size_t* rbp = Runtime::JitFrameLayout::FramePointer(mem, has_andor);
        for(int k = 0; k < Runtime::JitFrameLayout::TMP_REF_SLOTS; ++k) {
          size_t* slot = Runtime::JitFrameLayout::RefSlot(rbp, k);
          if(gc_trace && *slot) {
            std::wcerr << L"[gc]   ref slot " << k << L" @" << (void*)slot << L" -> " << (void*)(*slot) << std::endl;
          }
          CheckUntypedSlot(slot);
        }
        if(gc_roots_audit) {
          // a value slot that holds an object's address is a map that typed a
          // reference Int, or a working stack the map did not line up with
          for(int k = 0; k < Runtime::JitFrameLayout::TMP_VAL_SLOTS; ++k) {
            AuditJitValueSlot(Runtime::JitFrameLayout::ValSlot(rbp, k), method, k);
          }
        }
      }
#endif
    }
#ifdef _DEBUG_GC
    else {
      std::wcout << L"\t\t--- Nil memory ---" << std::endl;
    }
#endif
  }
  jit_frames.clear();

#ifndef _GC_SERIAL
  MUTEX_UNLOCK(&jit_frame_lock);
#endif

  return 0;
}

void MemoryManager::CheckUntypedSlot(size_t* slot)
{
  size_t* check_mem = (size_t*)*slot;
  const bool found = IsAllocated(check_mem);
  if(found) {
    CheckObject(check_mem, false, 1);
  }
}

#ifdef _WIN32
unsigned int MemoryManager::CheckPdaRoots([[maybe_unused]] void* arg)
#else
void* MemoryManager::CheckPdaRoots([[maybe_unused]] void* arg)
#endif
{
  std::vector<StackFrame*> frames;

#ifndef _GC_SERIAL
  MUTEX_LOCK(&pda_frame_lock);
#endif

#ifdef _DEBUG_GC
  std::wcout << L"----- PDA frames(s): num=" << pda_frames.size() 
#ifdef _WIN32  
        << L"; thread=" << GetCurrentThread()<< L" -----" << std::endl;
#else
        << L"; thread=" << pthread_self() << L" -----" << std::endl;
#endif    
  std::wcout << L"memory types:" <<  std::endl;
#endif

  for(std::unordered_set<StackFrame**>::iterator iter = pda_frames.begin(); iter != pda_frames.end(); ++iter) {
    StackFrame** frame = *iter;
    if(*frame) {
      if((*frame)->jit_mem) {
#ifndef _GC_SERIAL
        MUTEX_LOCK(&jit_frame_lock);
#endif
        jit_frames.push_back(*frame);
#ifndef _GC_SERIAL
        MUTEX_UNLOCK(&jit_frame_lock);
#endif
      }
      else {
        frames.push_back(*frame);
      }
    }
  }
#ifndef _GC_SERIAL
  MUTEX_UNLOCK(&pda_frame_lock);
#endif 
  
  // ------
  // This holds pda_monitor_lock across the IsAllocated loop below, which takes no
  // lock of its own (see IsAllocated in memory.h).
#ifndef _GC_SERIAL
  MUTEX_LOCK(&pda_monitor_lock);
#endif

#ifdef _DEBUG_GC
  std::wcout << L"----- PDA method root(s): num=" << pda_monitors.size() 
#ifdef _WIN32  
        << L"; thread=" << GetCurrentThread()<< L" -----" << std::endl;
#else
        << L"; thread=" << pthread_self()<< L" -----" << std::endl;
#endif    
  std::wcout << L"memory types:" <<  std::endl;
#endif

    // look at pda methods
  std::unordered_set<StackFrameMonitor*>::iterator pda_iter;
  for(pda_iter = pda_monitors.begin(); pda_iter != pda_monitors.end(); ++pda_iter) {
    StackFrameMonitor* monitor = *pda_iter;
    // gather stack frames — acquire fence pairs with release fence in PushFrame/PopFrame
    // to ensure we see the frame pointers corresponding to the position we read
    long call_stack_pos = *(monitor->call_stack_pos);
    std::atomic_thread_fence(std::memory_order_acquire);

    // >= 0 (not > 0): at call_stack_pos==0 the thread is executing its TOP-LEVEL
    // method, whose frame lives in cur_frame with an empty call_stack. The old
    // `> 0` guard skipped that frame entirely, so a thread parked while running
    // its top method (between inlined ops) had its locals unscanned -> freed.
    // call_stack_pos==-1 is the constructor state (cur_frame uninitialized) — skip.
    if(call_stack_pos >= 0) {
      StackFrame** call_stack = monitor->call_stack;
      StackFrame* cur_frame = *(monitor->cur_frame);

      // cur_frame is null once the thread's entry method has returned: Execute and
      // ProcessReturn release the top frame and store nullptr but leave
      // call_stack_pos at 0. The exiting thread then calls UnregisterMutator, so a
      // collection on another thread no longer waits for it, while its monitor stays
      // in pda_monitors until ~StackInterpreter removes it. A collection landing in
      // that window reached this line with a null frame and crashed the mark thread
      // (SIGSEGV, core_thread_gc_stress with a 256k nursery). FixupRoots and the
      // verifier already skip a null cur_frame; a finished thread has no frame roots.
      if(cur_frame) {
        if(cur_frame->jit_mem) {
#ifndef _GC_SERIAL
          MUTEX_LOCK(&jit_frame_lock);
#endif
          jit_frames.push_back(cur_frame);
#ifndef _GC_SERIAL
          MUTEX_UNLOCK(&jit_frame_lock);
#endif
        }
        else {
          frames.push_back(cur_frame);
        }
      }

      // copy frames locally
      while(--call_stack_pos > -1) {
        StackFrame* frame = call_stack[call_stack_pos];
        if(frame && frame->jit_mem) {
#ifndef _GC_SERIAL
          MUTEX_LOCK(&jit_frame_lock);
#endif
          jit_frames.push_back(frame);
#ifndef _GC_SERIAL
          MUTEX_UNLOCK(&jit_frame_lock);
#endif
        }
        else if(frame) {
          frames.push_back(frame);
        }
      }
    }

    // Mark THIS thread's operand stack. CheckStack only marks the GC-triggering
    // thread's op_stack (info->op_stack), but FixupRoots later relocates refs in
    // EVERY monitor's op_stack. That asymmetry meant an object live solely via a
    // PARKED thread's op_stack slot (a transient mid-expression, not yet stored to
    // a frame local) went unmarked -> swept -> fixup then chased a dangling pointer.
    // Mark exactly the slots fixup will touch, for every thread. (Re-marking the
    // triggering thread's stack here is harmless — CheckObject is idempotent.)
    size_t* mon_op_stack = monitor->op_stack;
    size_t* mon_stack_pos = monitor->stack_pos;
    if(mon_op_stack && mon_stack_pos) {
      const size_t pos = *mon_stack_pos;
      std::atomic_thread_fence(std::memory_order_acquire);
      const std::vector<bool>* non_refs = StackNonRefs(mon_op_stack);
      for(size_t i = 0; i <= pos; ++i) {
        if(IsStackNonRef(non_refs, i)) {
          continue;
        }
        size_t* check_mem = (size_t*)mon_op_stack[i];
        const bool found = IsAllocated(check_mem);
        if(found) {
          CheckObject(check_mem, false, 1);
        }
      }
    }
  }

#ifndef _GC_SERIAL
  MUTEX_UNLOCK(&pda_monitor_lock);
#endif

  // check JIT roots in separate thread
#ifndef _GC_SERIAL
#ifdef _WIN32
  HANDLE thread_id = (HANDLE)_beginthreadex(nullptr, 0, CheckJitRoots, nullptr, 0, nullptr);
  if(!thread_id) {
    std::wcerr << L"Unable to create garbage collection thread!" << std::endl;
    VmExit(-1);
  }
#else
  pthread_attr_t attrs;
  pthread_attr_init(&attrs);
  pthread_attr_setdetachstate(&attrs, PTHREAD_CREATE_JOINABLE);
  
  pthread_t jit_thread;
  if(pthread_create(&jit_thread, &attrs, CheckJitRoots, nullptr)) {
    std::wcerr << L"Unable to create garbage collection thread!" << std::endl;
    VmExit(-1);
  }
#endif
#endif

  // check PDA roots
  for(size_t i = 0; i < frames.size(); ++i) {
    StackFrame* frame = frames[i];
    StackMethod* method = frame->method;
    size_t* mem = frame->mem;

#ifdef _DEBUG_GC
    std::wcout << L"\t===== PDA method: name=" << method->GetName() << L", addr="
      << method << L", num=" << method->GetNumberDeclarations() << L" =====" << std::endl;
#endif

    // mark self
    if(!method->IsLambda()) {
      CheckObject((size_t*)(*mem), true, 1);
    }

    if(method->HasAndOr()) {
      // the and/or slot (mem[1]) has no declaration but holds a conditional's value,
      // an object for 'c ? a : b' over objects, from the branch's store until the load
      // after the join; a collection in between must mark it and FixupRoots relocate
      // it, or a promoted object is read back through its old nursery address
      // (#1429-#1431: B3 on LiveNode and SqlItem, interpreted on every platform)
      if(!IsAndOrNonRef(frame)) {
        CheckUntypedSlot(mem + 1);
      }
      mem += 2;
    }
    else {
      mem++;
    }

    // mark rest of memory
    CheckMemory(mem, method->GetDeclarations(), method->GetNumberDeclarations(), 0);
  }

#ifndef _GC_SERIAL
#ifdef _WIN32
  // wait for JIT thread
  if(WaitForSingleObject(thread_id, INFINITE) != WAIT_OBJECT_0) {
    std::wcerr << L"Unable to join garbage collection threads!" << std::endl;
    VmExit(-1);
  }
  CloseHandle(thread_id);
#else
  void *status;
  if(pthread_join(jit_thread, &status)) {
    std::wcerr << L"Unable to join garbage collection threads!" << std::endl;
    VmExit(-1);
  }
#endif
#endif

  return 0;
}

void MemoryManager::CheckMemory(size_t* mem, StackDclr** dclrs, const long dcls_size, long depth)
{
  // check method
  for(long i = 0; i < dcls_size; ++i) {
#ifdef _DEBUG_GC
    for(int j = 0; j < depth; ++j) {
      std::wcout << L"\t";
    }
#endif

    // update address based upon type
    switch(dclrs[i]->type) {
    case FUNC_PARM: {
      size_t* lambda_mem = (size_t*) * (mem + 1);
      const size_t mthd_cls_id = *mem;
      const long virtual_cls_id = (mthd_cls_id >> (16 * (1))) & 0xFFFF;
      const long mthd_id = (mthd_cls_id >> (16 * (0))) & 0xFFFF;
#ifdef _DEBUG_GC
      std::wcout << L"\t" << i << L": FUNC_PARM: id=(" << virtual_cls_id << L"," << mthd_id << L"), mem=" << lambda_mem << std::endl;
#endif
      std::pair<int, StackDclr**> closure_dclrs = ClosureDeclarationsOf(prgm, virtual_cls_id, static_cast<int>(mthd_id));
      if(MarkClosureCaptures(lambda_mem)) {
        CheckMemory(lambda_mem, closure_dclrs.second, closure_dclrs.first, depth + 1);
      }
      // update
      mem += 2;
    }
      break;

    case CHAR_PARM:
    case INT_PARM:
#ifdef _DEBUG_GC
      std::wcout << L"\t" << i << L": CHAR_PARM/INT_PARM: value=" << (*mem) << std::endl;
#endif
      // update
      mem++;
      break;

    case FLOAT_PARM: {
#ifdef _DEBUG_GC
      FLOAT_VALUE value;
      memcpy(&value, mem, sizeof(FLOAT_VALUE));
      std::wcout << L"\t" << i << L": FLOAT_PARM: value=" << value << std::endl;
#endif
      // update
      mem++;
    }
      break;

    case BYTE_ARY_PARM:
#ifdef _DEBUG_GC
      std::wcout << L"\t" << i << L": BYTE_ARY_PARM: addr=" << (size_t*)(*mem) << L"("
            << (size_t)(*mem) << L"), size=" << ((*mem) ? ((size_t*)(*mem))[SIZE_OR_CLS] : 0)
            << L" byte(s)" << std::endl;
#endif
      // mark data
      MarkMemory((size_t*)(*mem));
      // update
      mem++;
      break;

    case CHAR_ARY_PARM:
#ifdef _DEBUG_GC
      std::wcout << L"\t" << i << L": CHAR_ARY_PARM: addr=" << (size_t*)(*mem) << L"("
            << (size_t)(*mem) << L"), size=" << ((*mem) ? ((size_t*)(*mem))[SIZE_OR_CLS] : 0) 
            << L" byte(s)" << std::endl;
#endif
      // mark data
      MarkMemory((size_t*)(*mem));
      // update
      mem++;
      break;

    case INT_ARY_PARM:
#ifdef _DEBUG_GC
      std::wcout << L"\t" << i << L": INT_ARY_PARM: addr=" << (size_t*)(*mem) << L"("
            << (size_t)(*mem) << L"), size=" << ((*mem) ? ((size_t*)(*mem))[SIZE_OR_CLS] : 0) 
            << L" byte(s)" << std::endl;
#endif
      // mark data
      MarkMemory((size_t*)(*mem));
      // update
      mem++;
      break;

    case FLOAT_ARY_PARM:
#ifdef _DEBUG_GC
      std::wcout << L"\t" << i << L": FLOAT_ARY_PARM: addr=" << (size_t*)(*mem) << L"("
            << (size_t)(*mem) << L"), size=" << ((*mem) ? ((size_t*)(*mem))[SIZE_OR_CLS] : 0) 
            << L" byte(s)" << std::endl;
#endif
      // mark data
      MarkMemory((size_t*)(*mem));
      // update
      mem++;
      break;

    case OBJ_PARM: {
#ifdef _DEBUG_GC
      std::wcout << L"\t" << i << L": OBJ_PARM: addr=" << (size_t*)(*mem) << L"(" << (size_t)(*mem) << L"), id=";
      if(*mem) {
        StackClass* tmp = (StackClass*)((size_t*)(*mem))[SIZE_OR_CLS];
        std::wcout << L"'" << tmp->GetName() << L"'" << std::endl;
      }
      else {
        std::wcout << L"Unknown" << std::endl;
      }
#endif
      // check object
      CheckObject((size_t*)(*mem), true, depth + 1);
      // update
      mem++;
    }
      break;

    case OBJ_ARY_PARM:
#ifdef _DEBUG_GC
      std::wcout << L"\t" << i << L": OBJ_ARY_PARM: addr=" << (size_t*)(*mem) << L"("
            << (size_t)(*mem) << L"), size=" << ((*mem) ? ((size_t*)(*mem))[SIZE_OR_CLS] : 0)
            << L" byte(s)" << std::endl;
#endif
      // mark data
      if(MarkMemory((size_t*)(*mem))) {
        size_t* array = (size_t*)(*mem);
        const size_t size = array[0];
        const size_t dim = array[1];
        size_t* objects = (size_t*)(array + 2 + dim);
        for(size_t k = 0; k < size; ++k) {
          CheckObject((size_t*)objects[k], true, 2);
        }
      }
      // update
      mem++;
      break;

    default:
      break;
    }
  }
}

// ---- Generational GC: Dirty object scanning ----

void MemoryManager::ScanDirtyObject(size_t* mem)
{
  if(!mem) return;

  // A dirty closure capture block. NEW_FUNC_INST allocates it (BYTE_ARY_TYPE, always
  // old) and the capture stores that follow run the write barrier on it BEFORE any
  // object holds the closure: until the FuncRef (or other holder) is constructed, the
  // block is reachable only through the method's hidden closure slot (INT_PARM) and the
  // operand stack, both untyped. A collection triggered by allocating that holder
  // promoted a young captured object through its own typed local but never marked or
  // forwarded the block's copy of it, which then dangled into the recycled nursery
  // ("closure capture field" in obj_size_layout with --nursery=128k). The block has no
  // declarations of its own, so its words are treated conservatively: CheckObject
  // accepts only a word that is a real young object's start. GC_RSET_BIT limits this
  // to blocks written since the last collection -- a capture that was young then
  // necessarily went through the barrier -- and keeps byte arrays out.
  if(mem[TYPE] == BYTE_ARY_TYPE) {
    if(mem[MARKED_FLAG] & GC_RSET_BIT) {
      const size_t words = mem[SIZE_OR_CLS] / sizeof(size_t);
      for(size_t k = 0; k < words; ++k) {
        size_t* ref = (size_t*)mem[k];
        if(ref && IsYoungCandidate(ref)) {
          CheckObject(ref, true, 1);
        }
      }
    }
    return;
  }

  // Scan one dirty old-gen object's direct fields for young pointers and mark them
  if(mem[TYPE] == NIL_TYPE) {
    StackClass* cls = (StackClass*)mem[SIZE_OR_CLS];
    if(!cls) return;
    StackDclr** dclrs = cls->GetInstanceDeclarations();
    const long num_dclrs = cls->GetNumberInstanceDeclarations();
    size_t* field_ptr = mem;
    for(long i = 0; i < num_dclrs; ++i) {
      switch(dclrs[i]->type) {
      case FUNC_PARM: {
        // A closure's capture block comes from AllocateArray, so it is always old and
        // the old "descend only if young" test never fired: young captures stored
        // behind an old holder were never marked (G12). Descend into the captures
        // regardless of generation, mirroring CheckMemory and FixupMemory. The barrier
        // on the capture store dirties only the untyped BYTE_ARY_TYPE block, which
        // cannot be scanned on its own, so the holder is the only place to type it.
        size_t* lambda_mem = (size_t*)*(field_ptr + 1);
        if(MarkClosureCaptures(lambda_mem)) {
          const size_t mthd_cls_id = *field_ptr;
          const long virtual_cls_id = (mthd_cls_id >> 16) & 0xFFFF;
          const long mthd_id = mthd_cls_id & 0xFFFF;
          std::pair<int, StackDclr**> closure_dclrs =
            ClosureDeclarationsOf(prgm, virtual_cls_id, static_cast<int>(mthd_id));
          CheckMemory(lambda_mem, closure_dclrs.second, closure_dclrs.first, 1);
        }
        field_ptr += 2;
        break;
      }
      case OBJ_PARM: {
        size_t* ref = (size_t*)(*field_ptr);
        if(ref && IsYoung(ref)) {
          CheckObject(ref, true, 0);
        }
        field_ptr++;
        break;
      }
      case OBJ_ARY_PARM:
      case BYTE_ARY_PARM:
      case CHAR_ARY_PARM:
      case INT_ARY_PARM:
      case FLOAT_ARY_PARM: {
        size_t* ref = (size_t*)(*field_ptr);
        if(ref && IsYoung(ref)) {
          if(MarkMemory(ref)) {
            if(ArrayElementsAreRoots(ref[TYPE])) {
              size_t size = ref[0];
              size_t dim = ref[1];
              size_t* objects = ref + 2 + dim;
              for(size_t k = 0; k < size; ++k) {
                CheckObject((size_t*)objects[k], false, 1);
              }
            }
          }
        }
        field_ptr++;
        break;
      }
      default:
        field_ptr++;
        break;
      }
    }
  }
  else if(mem[TYPE] == INT_TYPE || (mem[TYPE] == INT_ARY_TYPE && gc_roots_conservative)) {
    // an array of references, or an Int[] under the old guess; an Int[] the
    // program allocated (INT_ARY_TYPE) holds no reference (GC roots phase 6)
    size_t size = mem[0];
    size_t dim = mem[1];
    size_t* objects = mem + 2 + dim;
    for(size_t k = 0; k < size; ++k) {
      size_t* ref = (size_t*)objects[k];
      if(ref && IsYoung(ref)) {
        CheckObject(ref, false, 0);
      }
    }
  }
}

// ---- Fixup functions: replace young pointers with forwarded old-gen addresses ----

void MemoryManager::FixupMemory(size_t* mem, StackDclr** dclrs, const long dcls_size)
{
  for(long i = 0; i < dcls_size; ++i) {
    switch(dclrs[i]->type) {
    case FUNC_PARM: {
      // Relocate the closure pointer if it was promoted...
      size_t* lambda_mem = (size_t*)*(mem + 1);
      const size_t fwd = ForwardedAddr(lambda_mem);
      if(fwd) {
        *(mem + 1) = fwd;
        lambda_mem = (size_t*)fwd;
      }
      // ...then descend into the closure's captured memory, mirroring CheckMemory's
      // FUNC_PARM case. The mark side traverses captures; if fixup does not, a young
      // object captured by a closure is promoted but its captured slot keeps pointing
      // at the old nursery address -> dangling after the nursery is reset. The
      // recursion follows closure nesting only (acyclic by construction), so it ends.
      if(lambda_mem) {
        const size_t mthd_cls_id = *mem;
        const long virtual_cls_id = (mthd_cls_id >> 16) & 0xFFFF;
        const long mthd_id = mthd_cls_id & 0xFFFF;
        std::pair<int, StackDclr**> closure_dclrs =
          ClosureDeclarationsOf(prgm, virtual_cls_id, static_cast<int>(mthd_id));
        FixupMemory(lambda_mem, closure_dclrs.second, closure_dclrs.first);
      }
      mem += 2;
      break;
    }
    case OBJ_PARM:
    case OBJ_ARY_PARM:
    case BYTE_ARY_PARM:
    case CHAR_ARY_PARM:
    case INT_ARY_PARM:
    case FLOAT_ARY_PARM: {
      const size_t fwd = ForwardedAddr((size_t*)(*mem));
      if(fwd) *mem = fwd;
      // invariant C: a typed slot must not hold a young object that was never marked
      else if(gc_verify && *mem) VerifyUnforwarded((size_t*)(*mem));
      mem++;
      break;
    }
    case CHAR_PARM:
    case INT_PARM:
    case FLOAT_PARM:
      mem++;
      break;
    default:
      mem++;
      break;
    }
  }
}

void MemoryManager::FixupObject(size_t* mem)
{
  if(!mem) return;

  if(mem[TYPE] == NIL_TYPE) {
    StackClass* cls = (StackClass*)mem[SIZE_OR_CLS];
    if(cls) {
      FixupMemory(mem, cls->GetInstanceDeclarations(), cls->GetNumberInstanceDeclarations());
    }
  }
  else if(mem[TYPE] == INT_TYPE || (mem[TYPE] == INT_ARY_TYPE && gc_roots_conservative)) {
    // An array of references, or an Int array a native allocated, can hold
    // object references; an Int[] the program allocated (INT_ARY_TYPE) never
    // does, and its elements are not relocated, so an Int that equals a moved
    // object's address keeps its value (GC roots phase 6). The old guess is
    // kept under OBJECK_GC_ROOTS=conservative.
    size_t size = mem[0];
    size_t dim = mem[1];
    size_t* objects = mem + 2 + dim;
    for(size_t i = 0; i < size; ++i) {
      const size_t fwd = ForwardedAddr((size_t*)objects[i]);
      if(fwd) objects[i] = fwd;
    }
  }
  else if(mem[TYPE] == BYTE_ARY_TYPE && (mem[MARKED_FLAG] & GC_RSET_BIT)) {
    // A closure capture block written since the last collection, possibly before any
    // holder types it (see ScanDirtyObject). Relocate every word that refers to a
    // promoted young object; ForwardedAddr accepts only a genuine forwarding address.
    const size_t words = mem[SIZE_OR_CLS] / sizeof(size_t);
    for(size_t k = 0; k < words; ++k) {
      FixupSlot(&mem[k]);
    }
  }
}

void MemoryManager::FixupRoots(size_t* op_stack, size_t stack_pos)
{
  // Fix up GC-triggering thread's operand stack. Conservative scan of untyped words:
  // FixupSlot validates the forwarding target so a plain integer that merely aliases
  // the young address range is not misread as a relocatable reference.
  const std::vector<bool>* own_non_refs = StackNonRefs(op_stack);
  for(size_t i = 0; i <= stack_pos; ++i) {
    if(!IsStackNonRef(own_non_refs, i)) {
      FixupSlot(&op_stack[i]);
    }
  }

  // Fix up other threads' operand stacks via monitors.
  // Needs pda_monitor_lock: a thread tearing down (UnregisterMutator +
  // ~StackInterpreter) can erase from pda_monitors and free the op_stack
  // concurrently -> iterator invalidation / UAF. The caller (CollectMemory's sweep)
  // holds it, with pda_frame_lock and pending_thread_root_lock, all taken before
  // allocated_lock; this function takes no lock (they are not recursive on POSIX).
  for(auto pda_iter = pda_monitors.begin(); pda_iter != pda_monitors.end(); ++pda_iter) {
    StackFrameMonitor* monitor = *pda_iter;
    size_t* other_op_stack = monitor->op_stack;
    size_t* other_stack_pos = monitor->stack_pos;
    if(other_op_stack && other_stack_pos && other_op_stack != op_stack) {
      size_t pos = *other_stack_pos;
      const std::vector<bool>* non_refs = StackNonRefs(other_op_stack);
      for(size_t i = 0; i <= pos; ++i) {
        if(!IsStackNonRef(non_refs, i)) {
          FixupSlot(&other_op_stack[i]);  // conservative scan — validated relocation
        }
      }
    }
  }

  // Relocate self/param of threads still mid-spawn, so a child reads the promoted
  // address instead of a stale nursery pointer (mirrors the mark side).
  FixupPendingThreadRoots();

  // Fix up static class memory
  StackClass** clss = prgm->GetClasses();
  const int cls_num = static_cast<int>(prgm->GetClassNumber());
  for(int i = 0; i < cls_num; ++i) {
    StackClass* cls = clss[i];
    FixupMemory(cls->GetClassMemory(), cls->GetClassDeclarations(), cls->GetNumberClassDeclarations());
  }

  // Fix up PDA frames (skip JIT frames — they use jit_mem, not mem for locals)
  std::vector<StackFrame*> jit_fixup_frames;

  for(auto iter = pda_frames.begin(); iter != pda_frames.end(); ++iter) {
    StackFrame** frame_ptr = *iter;
    if(*frame_ptr) {
      StackFrame* frame = *frame_ptr;
      if(frame->jit_mem) {
        jit_fixup_frames.push_back(frame);
      }
      else {
        StackMethod* method = frame->method;
        size_t* mem = frame->mem;

        // Fix up self
        if(!method->IsLambda()) {
          FixupSelf(mem, method);
        }

        // Fix up locals
        // the and/or slot: a conservative root (see CheckPdaRoots)
        if(method->HasAndOr() && !IsAndOrNonRef(frame)) {
          FixupSlot(mem + 1);
        }
        size_t* local_mem = mem + (method->HasAndOr() ? 2 : 1);
        FixupMemory(local_mem, method->GetDeclarations(), method->GetNumberDeclarations());
      }
    }
  }

  // Fix up PDA monitor frames
  for(auto pda_iter = pda_monitors.begin(); pda_iter != pda_monitors.end(); ++pda_iter) {
    StackFrameMonitor* monitor = *pda_iter;
    // acquire fence pairs with release fence in PushFrame/PopFrame
    long call_stack_pos = *(monitor->call_stack_pos);
    std::atomic_thread_fence(std::memory_order_acquire);

    // >= 0: also fix up the top-level method frame (cur_frame at call_stack_pos==0),
    // matching the mark side. -1 is the constructor state (cur_frame invalid).
    if(call_stack_pos >= 0) {
      StackFrame** call_stack = monitor->call_stack;
      StackFrame* cur_frame = *(monitor->cur_frame);

      // Fix up current frame
      if(cur_frame) {
        if(cur_frame->jit_mem) {
          jit_fixup_frames.push_back(cur_frame);
        }
        else {
          StackMethod* method = cur_frame->method;
          size_t* mem = cur_frame->mem;
          if(!method->IsLambda()) {
            FixupSelf(mem, method);
          }
          if(method->HasAndOr() && !IsAndOrNonRef(cur_frame)) {
            FixupSlot(mem + 1);
          }
          size_t* local_mem = mem + (method->HasAndOr() ? 2 : 1);
          FixupMemory(local_mem, method->GetDeclarations(), method->GetNumberDeclarations());
        }
      }

      // Fix up call stack frames (walk from top down, using PushFrame
      // convention where call_stack_pos points past the last valid entry)
      for(long f = call_stack_pos - 1; f >= 0; --f) {
        StackFrame* frame = call_stack[f];
        if(frame) {
          if(frame->jit_mem) {
            jit_fixup_frames.push_back(frame);
          }
          else {
            StackMethod* method = frame->method;
            size_t* mem = frame->mem;
            if(!method->IsLambda()) {
              FixupSelf(mem, method);
            }
            if(method->HasAndOr() && !IsAndOrNonRef(frame)) {
              FixupSlot(mem + 1);
            }
            size_t* local_mem = mem + (method->HasAndOr() ? 2 : 1);
            FixupMemory(local_mem, method->GetDeclarations(), method->GetNumberDeclarations());
          }
        }
      }
    }
  }

  // Fix up JIT frames (collected from pda_frames and pda_monitors above)
  for(size_t i = 0; i < jit_fixup_frames.size(); ++i) {
    StackFrame* frame = jit_fixup_frames[i];
    StackMethod* method = frame->method;
    size_t* mem = frame->jit_mem;

    if(mem) {
      // Fix up self
      if(!method->IsLambda()) {
        FixupSelf(frame->mem, method);
      }

      // Fix up JIT locals
#ifdef JIT_LAYOUT_ARM64
      if(method->HasAndOr()) {
        // the and/or temporary travels through a TMP_REF_* slot across a call
        // (GC roots phase 5); scanned the old way only under the conservative control
        if(gc_roots_conservative) {
          FixupSlot(mem);
        }
        mem++;
      }
      StackDclr** dclrs = method->GetDeclarations();
      const long dclrs_num = method->GetNumberDeclarations();
      for(int j = 0; j < dclrs_num; ++j) {
#else
      StackDclr** dclrs = method->GetDeclarations();
      const long dclrs_num = method->GetNumberDeclarations();
      for(long j = dclrs_num - 1; j >= 0; --j) {
#endif
        switch(dclrs[j]->type) {
        case FUNC_PARM: {
          // Relocate the closure pointer, then descend into its captured memory
          // (mirror CheckMemory / FixupMemory FUNC_PARM — see B1 there).
          size_t* lambda_mem = (size_t*)*(mem + 1);
          const size_t fwd = ForwardedAddr(lambda_mem);
          if(fwd) {
            *(mem + 1) = fwd;
            lambda_mem = (size_t*)fwd;
          }
          if(lambda_mem) {
            const size_t mthd_cls_id = *mem;
            const long virtual_cls_id = (mthd_cls_id >> 16) & 0xFFFF;
            const long mthd_id = mthd_cls_id & 0xFFFF;
            std::pair<int, StackDclr**> closure_dclrs =
              ClosureDeclarationsOf(prgm, virtual_cls_id, static_cast<int>(mthd_id));
            FixupMemory(lambda_mem, closure_dclrs.second, closure_dclrs.first);
          }
          mem += 2;
          break;
        }
        case OBJ_PARM:
        case OBJ_ARY_PARM:
        case BYTE_ARY_PARM:
        case CHAR_ARY_PARM:
        case INT_ARY_PARM:
        case FLOAT_ARY_PARM: {
          FixupSlot(mem);
          mem++;
          break;
        }
        default:
          mem++;
          break;
        }
      }

      // Fix up JIT temps: the same words CheckJitRoots marks, and only those.
#ifdef JIT_LAYOUT_ARM64
      // ARM64 (GC roots phase 4): the TMP_REF_* slots below the RED_ZONE word,
      // the same words CheckJitRoots marks. A TMP_VAL_* slot is never
      // relocated: it holds an Int the map proved.
      size_t* start = frame->jit_mem - 1;
      if(gc_roots_conservative) {
        for(int i = 0; i < Runtime::JitFrameLayout::CONSERVATIVE_WINDOW; ++i) {
          FixupSlot(&start[-i]);
        }
      }
      else {
        for(int k = 0; k < Runtime::JitFrameLayout::TMP_REF_SLOTS; ++k) {
          FixupSlot(Runtime::JitFrameLayout::RefSlot(start, k));
        }
      }
#else
      // AMD64: the and/or temporary (mem[0] when the method has one) and the
      // TMP_REF_* slots. A TMP_VAL_* slot is never relocated: it holds an Int
      // the map proved, which keeps its value even when it equals a moved
      // object's old address.
      const bool has_andor = method->HasAndOr();
      if(gc_roots_conservative) {
        for(int k = 0; k < Runtime::JitFrameLayout::CONSERVATIVE_WINDOW; ++k) {
          FixupSlot(&mem[k]);
        }
      }
      else {
        // the and/or temp is relocated through its TMP_REF_* copy (GC roots phase 5)
        size_t* rbp = Runtime::JitFrameLayout::FramePointer(mem, has_andor);
        for(int k = 0; k < Runtime::JitFrameLayout::TMP_REF_SLOTS; ++k) {
          FixupSlot(Runtime::JitFrameLayout::RefSlot(rbp, k));
        }
      }
#endif
    }
  }
}

// ---- Generational GC: Minor and Major collection entry points ----

void MemoryManager::CollectMinor(size_t* op_stack, size_t stack_pos)
{
  // Timed from here: includes the handshake and the dirty-list scan (see CollectAllMemory).
  const std::chrono::steady_clock::time_point pause_start = std::chrono::steady_clock::now();

#ifndef _GC_SERIAL
#ifdef _WIN32
  // only one thread at a time can invoke the garbage collector
  if(!TryEnterCriticalSection(&marked_sweep_lock)) {
    gc_contention.fetch_add(1, std::memory_order_relaxed);
    // Another thread is collecting. Park (counted) and wait the collection out
    // rather than returning while still running: a running thread would stall
    // the other collector's stop-the-world wait and could mutate mid-collection.
    BeginBlocking();
    EnterCriticalSection(&marked_sweep_lock);
    LeaveCriticalSection(&marked_sweep_lock);
    EndBlocking();
    return;
  }
#else
  if(pthread_mutex_trylock(&marked_sweep_lock)) {
    gc_contention.fetch_add(1, std::memory_order_relaxed);
    BeginBlocking();
    pthread_mutex_lock(&marked_sweep_lock);
    pthread_mutex_unlock(&marked_sweep_lock);
    EndBlocking();
    return;
  }
#endif

  // Stop the world before touching the remembered set, roots, or the nursery. A
  // minor GC scans old->young refs, promotes young survivors, fixes up references
  // and resets young_offset; if any other mutator keeps running it can hold a live
  // young ref only in its registers / op-stack (never scanned -> freed -> dangling)
  // or bump-allocate into the nursery being recycled. Mirrors CollectAllMemory.
  MUTEX_LOCK(&stw_lock);
  stw_active.store(true, std::memory_order_release);
  WaitForMutatorsToPark();
  MUTEX_UNLOCK(&stw_lock);
#endif

#ifdef _DEBUG_GC
  std::wcout << L"=== Minor GC: young_offset=" << young_offset.load(std::memory_order_relaxed)
        << L", old_count=" << old_generation.size()
        << L", dirty_count=" << dirty_count.load(std::memory_order_relaxed)
        << L" ===" << std::endl;
#endif

  // world stopped, remembered set not yet scanned (A1/A2 need it untouched)
  if(gc_verify) {
    VerifyBeforeCollection(true);
  }
  if(gc_roots_audit) {
    AuditRoots();
  }

  // Phase 1: Scan dirty old-gen objects for young references (with minor_gc_mode=true)
  minor_gc_mode.store(true, std::memory_order_release);

  size_t dc = dirty_count.load(std::memory_order_relaxed);
  bool overflow = dc > DIRTY_LIST_MAX;

  if(overflow) {
    // Dirty list overflowed — scan all old-gen objects
    for(auto iter = old_generation.begin(); iter != old_generation.end(); ++iter) {
      ScanDirtyObject(*iter);
    }
  }
  else {
    for(size_t i = 0; i < dc; ++i) {
      ScanDirtyObject(dirty_list[i]);
    }
  }

  // Phase 2: Mark from roots + sweep (promote-all + fixup + reset)
  CollectionInfo* info = new CollectionInfo;
  info->op_stack = op_stack;
  info->stack_pos = stack_pos;

  CollectMemory(info);

  if(gc_verify) {
    VerifyAfterCollection(true);
  }

#ifndef _GC_SERIAL
  // Resume the world.
  MUTEX_LOCK(&stw_lock);
  stw_active.store(false, std::memory_order_release);
  WAKE_ALL_CONDITION(&stw_cv);
  MUTEX_UNLOCK(&stw_lock);
#endif

  RecordPause(pause_start);

#ifndef _GC_SERIAL
  MUTEX_UNLOCK(&marked_sweep_lock);
#endif

#ifdef _DEBUG_GC
  std::wcout << L"=== Minor GC complete: old_count=" << old_generation.size() << L" ===" << std::endl;
#endif

  delete info;
  info = nullptr;
}

void MemoryManager::CollectMajor(size_t* op_stack, size_t stack_pos)
{
  // NOTE: minor_gc_mode is set to false INSIDE CollectAllMemory (under
  // marked_sweep_lock), not here. Setting it here (unlocked) raced an in-progress
  // CollectMinor and could free live old-gen objects. See CollectAllMemory.
  CollectAllMemory(op_stack, stack_pos);
}

// Slow-path target for JIT-emitted write barriers (see JitArm64/JitAmd64
// EmitWriteBarrier). The JIT already tested GC_OLD_BIT/GC_RSET_BIT inline; the
// shared WriteBarrier re-tests (idempotent) so this stays correct if reached
// directly. Kept non-inline so codegen can take a stable function address.
void MemoryManager::JitWriteBarrier(size_t* target_obj)
{
  WriteBarrier(target_obj);
}

// ---- End Generational GC ----

// Bounded-recursion marking. A long chain of objects (a linked list of a million
// nodes) made CheckObject -> CheckMemory -> CheckObject recurse until the collector
// thread's native stack overflowed. Past MARK_RECURSION_LIMIT the already-marked
// object is parked on a per-thread work stack and drained by the outermost call, so
// shallow graphs pay one counter increment and deep ones use heap, not stack.
static const int MARK_RECURSION_LIMIT = 256;
struct PendingMark { size_t* mem; StackClass* cls; };  // cls == nullptr: reference array
static thread_local int mark_recursion = 0;
static thread_local std::vector<PendingMark> mark_pending;

void MemoryManager::MarkChildrenNow(size_t* mem, StackClass* cls)
{
  if(cls) {
    CheckMemory(mem, cls->GetInstanceDeclarations(), cls->GetNumberInstanceDeclarations(), 1);
  }
  else {
    const size_t size = mem[0];
    const size_t dim = mem[1];
    size_t* objects = (size_t*)(mem + 2 + dim);
    for(size_t i = 0; i < size; ++i) {
      CheckObject((size_t*)objects[i], false, 2);
    }
  }
}

void MemoryManager::MarkChildren(size_t* mem, StackClass* cls)
{
  if(mark_recursion >= MARK_RECURSION_LIMIT) {
    mark_pending.push_back({mem, cls});
    return;
  }

  ++mark_recursion;
  MarkChildrenNow(mem, cls);
  --mark_recursion;

  // only the outermost call drains
  if(mark_recursion == 0 && !mark_pending.empty()) {
    ++mark_recursion;
    while(!mark_pending.empty()) {
      const PendingMark item = mark_pending.back();
      mark_pending.pop_back();
      MarkChildrenNow(item.mem, item.cls);
    }
    --mark_recursion;
  }
}

void MemoryManager::CheckObject(size_t* mem, bool is_obj, [[maybe_unused]] long depth)
{
  const bool is_allocated = IsAllocated(mem);
  if(is_allocated) {
    // A nursery address from a conservative scan (operand stacks, JIT temp windows,
    // monitor stacks) may be stale or point into an object; the checks below keep
    // such a word from being marked (#816).
    const bool young = IsYoungCandidate(mem);

    // Minor GC optimization: mark old objects but don't recurse into them. IsOldGen
    // reads the word below mem, which for a nursery address is not a header.
    if(!young && minor_gc_mode.load(std::memory_order_acquire) && IsOldGen(mem)) {
      MarkMemory(mem);
      return;
    }
    StackClass* cls;
    if(is_obj) {
      cls = GetClass(mem);
    }
    else {
      cls = GetClassMapping(mem);
    }

    if(cls) {
      // A nursery address whose header merely looks like an object's
      if(young && !IsYoungObjectStart(mem, cls)) {
        return;
      }
#ifdef _DEBUG_GC
      for(int i = 0; i < depth; ++i) {
        std::wcout << L"\t";
      }
      std::wcout << L"\t----- object: addr=" << mem << L"(" << (size_t)mem << L"), name='"
            << cls->GetName() << L"', num=" << cls->GetNumberInstanceDeclarations() << L" -----" << std::endl;
#endif

      // mark data
      if(MarkMemory(mem)) {
        MarkChildren(mem, cls);
      }
    } 
    else {
      // NOTE: this happens when we are trying to mark unidentified memory
      // segments. these segments may be parts of that stack or temp for
      // register variables
#ifdef _DEBUG_GC
      for(int i = 0; i < depth; ++i) {
        std::wcout << L"\t";
      }
      std::wcout <<"$: addr/value=" << mem << std::endl;
      if(is_obj) {
        assert(cls);
      }
#endif
      // Arrays are never allocated in the nursery, so a nursery address with no class
      // mapping is not an object at all. Marking it ORed GC_MARK_BIT into whatever word
      // lies below it: a stale or interior pointer to a young TreeNode's @level turned
      // its Nil @right into 1, and promotion kept the damage (#816, ARM64 JIT temps).
      if(young) {
        return;
      }

      // primitive or object array
      if(MarkMemory(mem)) {
        // only an array that holds references: not an Int[] the program
        // allocated (GC roots phase 6), nor a Byte, Char or Float array
        if(ArrayElementsAreRoots(mem[TYPE])) {
          MarkChildren(mem, nullptr);
        }
      }
    }
  }
}
