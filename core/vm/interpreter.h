/***************************************************************************
 * VM stack machine.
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

#include "common.h"
#include "call_stack.h"
#include <atomic>
#include <random>
#include <string.h>
#include <thread>
#include <chrono>

#ifdef _WIN32
#include "arch/memory.h"
#else
#include "arch/memory.h"
#endif

#ifdef _DEBUGGER
#include "../debugger/debugger.h"
#endif

#undef max

// Kept out of the instruction handlers: what is rare must not cost what is not
#ifdef _MSC_VER
#define OBJECK_NOINLINE __declspec(noinline)
#else
#define OBJECK_NOINLINE __attribute__((noinline))
#endif

namespace Runtime {
  class Debugger;
  // The one debugger in the process, or nullptr. A free function because this
  // header only forward-declares Debugger (the two headers include each other),
  // so a static member cannot be called from here.
  Debugger* ActiveDebugger();
#ifdef _DEBUGGER
  class Debugger;
#endif


  // Forward declarations for dispatch
  enum class DispatchResult : int;
  struct DispatchContext;
  typedef DispatchResult (*OpcodeHandler)(DispatchContext& ctx);

  // holds the calling context for async
  // method calls
  struct ThreadHolder {
    StackMethod* called;
    size_t* self;
    size_t* param;
    // what the thread's fault is recorded under, and its Join asks by (interpreter.cpp)
    size_t fault_key;
  };

  //
  // StackInterpreter
  //
  class StackInterpreter {
    // program
    static StackProgram* program;
    static std::set<StackInterpreter*> intpr_threads;
    // Threads the program has spawned that have not finished are counted by
    // MemoryManager::spawned_threads (ThreadSpawned / ThreadFinished below): by
    // the PARENT before the native thread exists (ProcessAsyncMethodCall) and
    // given back as the child's last act (AsyncMethodCall). intpr_threads alone
    // cannot answer "has every thread stopped" at exit: a child is absent from it
    // until it has started and registered, and again while it frees its
    // interpreter. The count lives with the collector because the process's exit
    // path (MemoryManager::Exit) asks the same question.
    // Set by HaltAllExcept, under the intpr_threads lock: a thread that registers
    // after the halt went out is halted as it registers. Cleared when a program
    // starts (Initialize): obd runs one program after another in a process, and
    // the halt that ended one run is not meant for the next run's threads.
    static std::atomic<bool> halting_threads;

#ifdef _WIN32
    static bool is_stdio_binary;
    static bool is_stdin_byte_switch;
#endif

#ifdef _WIN32
    static CRITICAL_SECTION intpr_threads_cs;
#else
    static pthread_mutex_t intpr_threads_mutex;
#endif

    // call stack and current frame pointer. call_stack_pos is the pos field of
    // a CallStack (call_stack.h); owned_stack is that CallStack when this
    // interpreter owns it, nullptr for a bridge, which shares its thread's.
    StackFrame** call_stack;
    long* call_stack_pos;
    CallStack* owned_stack = nullptr;

    StackFrame** stack_frame;
    StackFrameMonitor* stack_frame_monitor;

    // halt. Written by OTHER threads (HaltAllExcept, RequestHalt from the DAP
    // reader) and spun on by this thread's dispatch loop. As a plain bool the
    // -O3 -flto build was free to keep it in a register across iterations, so a
    // halt could simply never land; the structurally identical safepoint flag
    // (MemoryManager::stw_active) was already atomic.
    std::atomic<bool> halt;

    // A bridge interpreter -- one compiled code starts, to run a callee that
    // is not compiled -- shares the thread's call stack and its Try() handlers.
    // bridge_call_pos is the call-stack depth it began at (-1: not a bridge).
    // A handler pushed below that depth belongs to a frame beneath the compiled
    // caller, so the bridge must not recover into it: it unwinds to its entry,
    // sets bridge_deferred, and the compiled caller passes the failure outward
    // as a status (#1171). Recovering here ran the outer method's code on top
    // of compiled frames whose stack frames were then released.
    long bridge_call_pos = -1;
    bool bridge_deferred = false;

    // A callback interpreter (see CallBack) runs on its thread's call stack
    // above the frames already there: base_call_pos is the depth it began at,
    // and its entry method's return to that depth ends it. 0 for every other
    // interpreter, whose stack starts empty or (a bridge) returns by jit_called.
    bool is_callback = false;
    long base_call_pos = 0;

    // try/error handler stack -- PER THREAD, not per interpreter instance.
    //
    // A Try() is inherently per-thread: a handler pushed on one thread must
    // never catch an error raised on another. These used to be instance fields,
    // which got that right only because each thread runs its own interpreter.
    //
    // They moved because a JIT callback cannot reach an interpreter at all.
    // JitStackCallback is static and receives no interpreter, so the handler
    // stack holding the active Try() was invisible to it -- jit_common.cpp's
    // OBJ_INST_CAST case builds a THROWAWAY StackInterpreter purely to print a
    // stack listing, which is the clearest evidence of it. See
    // docs/TRY_IN_JIT_DESIGN.md (#925), gap 1.
    //
    // THE HAZARD, and why this struct has no Reset():
    //
    // One thread genuinely holds several StackInterpreter instances. jit_common.cpp
    // constructs one at three sites on the same thread as the interpreter already
    // executing below, and one of those is inside StackCallbackBody itself. Every
    // constructor used to zero try_handler_pos. With the state per-thread, a
    // constructor that zeroed it would WIPE A LIVE HANDLER STACK -- a Try()
    // active below would be destroyed the moment compiled code took any
    // callback, turning a working recovery into an abort, intermittently,
    // depending on which methods had been compiled.
    //
    // So nothing resets this. The default member initialisers below run once per
    // thread, by language guarantee, which is both sufficient and safer than an
    // explicit reset: there is no "top-level Execute" to reset at, because
    // Execute is re-entered on the same thread through the JIT bridge. If you
    // find yourself wanting to clear this state, that is the bug above.
    //
    // The handler stack grows (#1247). It held 16: a 17th push was dropped while
    // its TRY_END still popped, so with 21 nested guarded calls (recursion
    // through '?->' is enough) an error recovered at the 16th handler from the
    // outside and the five frames inside it never ran their recovery code.
    //
    struct TryHandlerState {
      std::vector<long> stack;
      std::vector<size_t> stack_pos;
      std::vector<long> call_stack_pos;
      // the locks the thread held where the region begins: an error that leaves critical
      // sections opened in it skips their ends, so the recovery releases the others
      std::vector<size_t> locks_held;
      int pos = 0;
      long recovery_ip = -1;

      // Thread-fault isolation (OBJECK_THREAD_FAULTS=isolate, --thread-faults).
      // A spawned thread then starts with a sentinel handler at the bottom of
      // this stack, THREAD_FAULT_IP, saved at call depth -1 (below any bridge,
      // so a bridge always hands it outward as a status, like a Try() beneath
      // compiled frames). An error nothing else catches is "recovered" into
      // that sentinel: it is reported as it always was, and the thread ends
      // instead of the process. 'isolated' is true while the sentinel is
      // pushed; 'faulted' once it has been taken; 'fault_reported' stops the
      // report being printed twice as the error travels outward through bridges.
      bool isolated = false;
      bool fault_reported = false;
      bool faulted = false;
      std::wstring fault_message;
    };

    // the sentinel's handler address: never a real instruction index
    // (an enumerator, not a static const long: that would need a definition where it is bound to a reference)
    enum : long { THREAD_FAULT_IP = 0x7FFFFFFE };

    //
    // This thread's handler state. Reachable from anywhere on the thread,
    // including a static JIT callback, which is the whole point.
    //
    static TryHandlerState& TryState() {
      static thread_local TryHandlerState state;
      return state;
    }

  public:
    //
    // The error a Try() region last recovered from, per thread (#1247; see
    // docs/RECOVERED_ERRORS_DESIGN.md). Kinds match lang.obs's
    // Runtime->ErrorKind, and the JIT's statuses map onto them.
    //
    enum RecoveredErrorKind : long {
      RECOVERED_NONE = 0,
      RECOVERED_NIL_DEREFERENCE,
      RECOVERED_INDEX_OUT_OF_BOUNDS,
      RECOVERED_DIVIDE_BY_ZERO,
      RECOVERED_INVALID_CAST,
      RECOVERED_OTHER,
      RECOVERED_RAISED
    };

    //
    // The Error object a raise carried, or the one GetLastError built for a
    // runtime fault, per thread (#1247). Its slot is a GC root from the first
    // store until the thread ends; a C++ thread_local is otherwise invisible
    // to the collector, which would free or move the object under it.
    //
    struct RaisedErrorState {
      size_t* object = nullptr;
      bool registered = false;

      ~RaisedErrorState() {
        if(registered) {
          MemoryManager::RemovePendingThreadRoot(&object);
        }
      }
    };

    static RaisedErrorState& RaisedError() {
      static thread_local RaisedErrorState state;
      return state;
    }

    //
    // Called by a spawned thread as it ends, before it reports itself finished
    // (AsyncMethodCall): the root is given back while the collector's tables are
    // certain to exist. Left to ~RaisedErrorState it was removed by a thread_local
    // destructor, which runs after the thread's entry function has returned --
    // after ThreadFinished(), the point from which the VM takes every thread to be
    // gone. Main's drain could see the count reach zero, return, and have exit()
    // destroy pending_thread_roots while that thread was still on its way to
    // erasing from it. The destructor stays for a thread that does not end through
    // AsyncMethodCall; after this call it finds nothing registered.
    //
    static void ReleaseRaisedError() {
      RaisedErrorState& state = RaisedError();
      if(state.registered) {
        MemoryManager::RemovePendingThreadRoot(&state.object);
        state.registered = false;
      }
      state.object = nullptr;
    }

    static void SetRaisedErrorObject(size_t* object) {
      RaisedErrorState& state = RaisedError();
      if(!state.registered) {
        MemoryManager::AddPendingThreadRoot(&state.object);
        state.registered = true;
      }
      state.object = object;
    }

    //
    // Set by a trap that failed under a handler after recording its own error,
    // so the recovery does not replace it with a generic one
    //
    static bool& TrapErrorRecorded() {
      static thread_local bool recorded = false;
      return recorded;
    }

    struct RecoveredErrorState {
      long kind = RECOVERED_NONE;
      std::wstring message;
    };

    static RecoveredErrorState& RecoveredError() {
      static thread_local RecoveredErrorState state;
      return state;
    }

    // records an error a handler takes; the text without the '>>> <<<' markers
    static void RecordRecoveredError(long kind, const std::wstring &message) {
      RecoveredErrorState& state = RecoveredError();
      state.kind = kind;
      // a raise sets its object after this; any other error has none until asked
      RaisedError().object = nullptr;
      std::wstring text = message;
      if(text.compare(0, 4, L">>> ") == 0) {
        text.erase(0, 4);
      }
      if(text.size() >= 4 && text.compare(text.size() - 4, 4, L" <<<") == 0) {
        text.erase(text.size() - 4);
      }
      state.message = text;
    }

    // The index and size of the last array access a compiled guard stub
    // rejected. Compiled code carries only a status (-2/-3) back to the
    // interpreter, which used to give "Index out of bounds" with neither
    // number, while the interpreter says "Index out of bounds: 5,2". The
    // guard's cold out-of-line stub calls JitBoundsFault with both values
    // before the method returns its status; whoever reports the status
    // (RecordRecoveredStatus, or the uncaught-error printers) reads them back
    // here. Per thread: the fault and its report are on the same thread, and
    // only the cold path touches it.
    struct BoundsFaultState {
      bool valid = false;
      int64_t index = 0;
      int64_t size = 0;
    };

    static BoundsFaultState& BoundsFault() {
      static thread_local BoundsFaultState state;
      return state;
    }

    // Called from the JIT's guard stubs (index, size); returns the status the
    // method hands back. Touches no managed memory and never reaches a
    // safepoint, so it is safe to call from a frame that is being abandoned.
    static int64_t JitBoundsFault(int64_t index, int64_t size) {
      BoundsFaultState& state = BoundsFault();
      state.valid = true;
      state.index = index;
      state.size = size;
      return index < 0 ? -2 : -3;
    }

    // The interpreter's text for the fault a compiled guard recorded
    static std::wstring TakeBoundsMessage() {
      BoundsFaultState& state = BoundsFault();
      if(!state.valid) {
        return L"Index out of bounds";
      }
      state.valid = false;
      return L"Index out of bounds: " + std::to_wstring(state.index) + L"," + std::to_wstring(state.size);
    }

    // a JIT status (-1 to -5) as a recovered error
    static void RecordRecoveredStatus(long status) {
      switch(status) {
      case -1:
        RecordRecoveredError(RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory instance");
        break;
      case -2:
      case -3:
        RecordRecoveredError(RECOVERED_INDEX_OUT_OF_BOUNDS, TakeBoundsMessage());
        break;
      case -4:
        RecordRecoveredError(RECOVERED_DIVIDE_BY_ZERO, OBJECK_DIVIDE_BY_ZERO_MESSAGE);
        break;
      default:
        // -5: the bridge callback recorded the cast with both class names;
        // -6: deferred by a bridge, which recorded the error it saw;
        // -7: a failing trap or a raise, recorded by the callback
        break;
      }
    }

  private:

#ifdef _DEBUGGER
    Debugger* debugger;
#endif

    // (GetStackFrame declared in public section)

    //
    // push call frame
    //
    // Returns false when the call stack is full. It used to print and exit here,
    // which made a runaway recursion fatal even inside a Try() region, unlike every
    // other runtime error (#900). The caller decides: recover into a handler, or
    // report and end the program.
    //
    // Full means the maximum depth, or an operand stack without OP_HEADROOM words
    // left above stack_pos (call_stack.h). Below the maximum, reaching the
    // committed part commits more.
    inline bool PushFrame(StackFrame* f, size_t* stack_pos) {
      CallStack* stack = CallStack::FromPos(call_stack_pos);
      if(*call_stack_pos >= stack->depth_limit || *stack_pos > stack->op_limit) {
        if(!stack->Grow(*stack_pos)) {
          return false;
        }
      }

      // Write frame pointer before advancing position so GC never
      // sees an incremented call_stack_pos with a stale/null slot.
      long pos = *call_stack_pos;
      call_stack[pos] = f;
      std::atomic_thread_fence(std::memory_order_release);
      *call_stack_pos = pos + 1;

      return true;
    }

    //
    // pop call frame
    //
    inline StackFrame* PopFrame() {
      if((*call_stack_pos) <= 0) {
        std::wcerr << L">>> call stack bounds have been exceeded! <<<" << std::endl;
        VmExit(1);
      }

      // Decrement position before reading the frame so GC does not
      // access a slot that the worker thread is about to reuse.
      long pos = *call_stack_pos - 1;
      std::atomic_thread_fence(std::memory_order_release);
      *call_stack_pos = pos;
      return call_stack[pos];
    }

    //
    // is call stack empty?
    //
    inline bool StackEmpty() {
      return (*call_stack_pos) == base_call_pos;
    }

    //
    // check if a try handler is active
    //
    inline bool HasTryHandler() {
      return TryState().pos > 0;
    }

    //
    // get the current try handler target IP
    //
    inline long GetTryHandlerIP() {
      const TryHandlerState& state = TryState();
      return state.stack[state.pos - 1];
    }

    //
    // get the saved stack position for current try handler
    //
    inline size_t GetTryHandlerStackPos() {
      const TryHandlerState& state = TryState();
      return state.stack_pos[state.pos - 1];
    }

  public:
    //
    // Whether a Try() is active on THIS thread.
    //
    // Public and static for the JIT bridge. StackCallbackBody reports an error
    // by returning a status, and it should print the diagnostic only when
    // nothing will catch it: the interpreter recovers SILENTLY, so printing
    // unconditionally would make compiled code noisier than interpreted code
    // for the very same recovered error -- and #925 is about the two agreeing.
    //
    // Reachable at all only because the handler stack is per-thread: a JIT
    // callback is static and holds no interpreter (see TryHandlerState above).
    //
    static bool ThreadHasTryHandler() {
      return TryState().pos > 0;
    }

    //
    // Thread-fault isolation (see TryHandlerState; docs/research/thread_fault_isolation.md)
    //
    // Whether a spawned thread's uncaught runtime error ends only that thread.
    // Off by default: the process ends, as it always has.
    static bool ThreadFaultIsolation();
    static void SetThreadFaultIsolation(bool isolate);
    // Called on a spawned thread before it runs: pushes the sentinel handler
    static void EnterIsolatedThread();
    // Called by the thread body once Execute returns: true when the thread
    // ended by a fault, which it has then recorded for Join
    static bool ThreadEndedInFault(std::wstring& message);
    // The registry Thread->Join reads: threads that ended in a fault. A thread
    // is known in it by a key the VM gives it before it is started, never by an
    // id of the system's (RegisterThreadFault), and tells it how it ended
    // (EndThreadFault), which is also when a thread nothing can join any more
    // is dropped from it.
    static size_t RegisterThreadFault();
    // A Thread object's handle slot (its first word) changes hands in one step,
    // under the registry's lock, so an Execute and a Join of the same object on
    // two threads cannot undo each other:
    // PublishThreadHandle, by Execute: binds the new thread's key to its handle
    // and stores the handle; a handle already there can never be joined again,
    // so what was kept for its Join goes. Returns that handle (0: there was
    // none), which is now the caller's alone, for ReleaseReplacedThread.
    // TakeThreadHandle, by Join before it waits: returns the handle and leaves
    // the slot empty (0: nothing to join), with the key bound to the handle
    // (0: nothing to report).
    static size_t PublishThreadHandle(size_t* slot, size_t handle, size_t fault_key);
    static size_t TakeThreadHandle(size_t* slot, size_t& fault_key);
    // Lets go of a thread whose handle an Execute overwrote (0: none), and of
    // any such thread that has ended since; see interpreter.cpp.
    static void ReleaseReplacedThread(size_t handle);
    static void EndThreadFault(size_t key, bool faulted, const std::wstring& message);
    // `faulted`: what the joined thread itself said as it ended (its exit status)
    static void TakeThreadFault(size_t key, bool faulted);
    // The exit status of a thread the VM started that ended in an isolated
    // fault (0 otherwise): the thread function's return value, which Join reads
    // back from the system. It is how a Join knows the thread faulted when the
    // registry no longer has its message (THREAD_FAULT_RECORD_CAP).
    static const unsigned int THREAD_FAULT_EXIT = 1;
    // The most messages kept for faulted threads that nothing has joined yet.
    // One more drops the oldest; its Join then reports THREAD_FAULT_DROPPED.
    static const size_t THREAD_FAULT_RECORD_CAP = 4096;
    static size_t ThreadFaultCount();
    // Test hook: with OBJECK_THREAD_FAULT_STATS=1, what the registry still holds
    // when Main has returned, as one line on stderr. Not a program-visible value.
    static void ReportThreadFaultRegistry();
    static std::wstring LastThreadFault();
    // the fault of the thread this thread last joined ("" when it ended normally)
    static std::wstring& JoinedThreadFault();
    // Ends this interpreter's run after a fault: releases the frames that remain
    void FinishThreadFault();
    // Prints the thread's fault as the process-ending path prints it
    void ReportThreadFault();

    // JIT callback support: frame allocation/deallocation
    static StackFrame* GetStackFrame(StackMethod* method, size_t* instance);
    static void ReleaseStackFrame(StackFrame* frame);

    // The override a `virtual` declaration reaches for a receiver of
    // concrete_class, from the class's cache or by the name walk that fills it.
    // Shared by the interpreter's cold path and the JIT's callback bridge.
    static StackMethod* ResolveVirtualTarget(StackClass* concrete_class, StackMethod* concrete_call, const long virtual_cls_id, const long virtual_mthd_id);

    //
    // pop the current try handler
    //
    inline void PopTryHandler() {
      TryHandlerState& state = TryState();
      if(state.pos > 0) {
        --state.pos;
      }
    }

    //
    // push a try handler
    //
    inline void PushTryHandler(long handler_ip, size_t saved_stack_pos, long saved_call_stack_pos) {
      TryHandlerState& state = TryState();
      if((size_t)state.pos == state.stack.size()) {
        state.stack.push_back(handler_ip);
        state.stack_pos.push_back(saved_stack_pos);
        state.call_stack_pos.push_back(saved_call_stack_pos);
        state.locks_held.push_back(ThreadMutexesHeld());
      }
      else {
        state.stack[state.pos] = handler_ip;
        state.stack_pos[state.pos] = saved_stack_pos;
        state.call_stack_pos[state.pos] = saved_call_stack_pos;
        state.locks_held[state.pos] = ThreadMutexesHeld();
      }
      ++state.pos;
    }

    //
    // recover from error using try handler
    // returns true if recovery happened, false if no handler
    //
    inline bool TryErrorRecovery(size_t* &stack_pos, long kind = RECOVERED_OTHER, const std::wstring &message = L"") {
      if(HasTryHandler()) {
        // what went wrong, for the code after the guarded call (#1247)
        if(kind != RECOVERED_NONE) {
          RecordRecoveredError(kind, message);
        }
        TryHandlerState& state = TryState();

        // The thread's own sentinel is the only handler left: this error will end
        // the thread (see TryHandlerState). Reported once, here, where the frames
        // it unwinds are still on the stack to list.
        const bool thread_fault = state.isolated && state.pos == 1;
        if(thread_fault && !state.fault_reported) {
          ReportThreadFault();
        }

        // the handler is beneath this bridge's compiled caller: leave it for
        // that caller's status path (see bridge_call_pos)
        if(bridge_call_pos >= 0 && state.call_stack_pos[state.pos - 1] < bridge_call_pos) {
          while(*call_stack_pos > bridge_call_pos) {
            StackFrame* current = *stack_frame;
            *stack_frame = PopFrame();
            if(current != *stack_frame) {
              ReleaseStackFrame(current);
            }
          }
          bridge_deferred = true;
          halt = true;
          return true;
        }

        state.recovery_ip = GetTryHandlerIP();
        // The saved position is an unwind TARGET, not a value to assign (#1067).
        //
        // TRY_START records the operand stack as it stands, which includes
        // anything an enclosing expression has already pushed -- in
        // `if(a?->M() = Nil)` the Nil for the comparison is pushed BEFORE the
        // try region and popped after the handler. Unwinding DOWN to the saved
        // position discards what the failing call left behind and leaves that
        // operand intact, which is what the interpreted path needs: it arrives
        // here with the stack above the mark (measured: 4, target 2).
        //
        // A compiled callee that reports a status arrives BELOW the mark
        // (measured: 1, target 2) -- the call consumed its receiver and the
        // method returned a status instead of a value. Assigning the saved
        // position there RAISES the stack pointer and resurrects the slot the
        // receiver occupied, and the enclosing expression then pops that stale
        // pointer as its own operand. `a?->M() = Nil` compared the recovered
        // Nil against the receiver and answered false, while
        // `r := a?->M(); r = Nil` was correct because nothing of its own was
        // left on the stack across the region.
        //
        // So: only ever unwind.
        if(*stack_pos > GetTryHandlerStackPos()) {
          *stack_pos = GetTryHandlerStackPos();
        }
        long saved_call_pos = state.call_stack_pos[state.pos - 1];
        if(saved_call_pos < 0) {
          // the thread's sentinel: unwind to the entry frame, which FinishThreadFault releases
          saved_call_pos = 0;
        }
        // (a thread that ends says how many it lets go of: FinishThreadFault)
        if(!thread_fault) {
          ThreadMutexReleaseTo(state.locks_held[state.pos - 1]);
        }
        else {
          state.isolated = false;
          state.faulted = true;
        }
        PopTryHandler();
        while(*call_stack_pos > saved_call_pos) {
          StackFrame* current = *stack_frame;
          *stack_frame = PopFrame();
          if(current != *stack_frame) {
            ReleaseStackFrame(current);
          }
        }
        return true;
      }
      return false;
    }

    //
    // check and get recovery IP (called from Execute loop)
    //
    inline long CheckTryRecovery() {
      TryHandlerState& state = TryState();
      long ip = state.recovery_ip;
      state.recovery_ip = -1;
      return ip;
    }

    //
    // check if a try error recovery is pending (used by dispatch handlers
    // to skip jit_called checks after TryErrorRecovery unwound frames)
    //
    inline bool HasPendingRecovery() {
      return TryState().recovery_ip >= 0;
    }

    // true when this bridge left an error to its compiled caller (see
    // bridge_call_pos); the caller returns a status instead of a value
    inline bool BridgeDeferred() const {
      return bridge_deferred;
    }

    // The following methods are public to allow access from dispatch handlers

    //
    // pops an integer from the calculation stack. this code
    // in normally inlined and there's a macro version available.
    //
    inline size_t PopInt(size_t* op_stack, size_t* stack_pos) {
#ifdef _DEBUG
      size_t v = op_stack[--(*stack_pos)];
      std::wcout << L"  [pop_i: stack_pos=" << (*stack_pos) << L"; value=" << v << L"("
            << (size_t*)v << L")]; frame=" << (*stack_frame) << L"; call_pos=" << (*call_stack_pos) << std::endl;
      return v;
#else
      return op_stack[--(*stack_pos)];
#endif
    }

    //
    // pushes an integer onto the calculation stack.  this code
    // in normally inlined and there's a macro version available.
    //
    inline void PushInt(const size_t v, size_t* op_stack, size_t* stack_pos) {
#ifdef _DEBUG
      std::wcout << L"  [push_i: stack_pos=" << (*stack_pos) << L"; value=" << v << L"("
            << (size_t*)v << L")]; frame=" << (*stack_frame) << L"; call_pos=" << (*call_stack_pos) << std::endl;
#endif
      op_stack[(*stack_pos)++] = v;
    }

    //
    // pushes an double onto the calculation stack.
    //
    inline void PushFloat(const FLOAT_VALUE v, size_t* op_stack, size_t* stack_pos) {
#ifdef _DEBUG
      std::wcout << L"  [push_f: stack_pos=" << (*stack_pos) << L"; value=" << v
            << L"]; frame=" << (*stack_frame) << L"; call_pos=" << (*call_stack_pos) << std::endl;
#endif
      *((FLOAT_VALUE*)(&op_stack[(*stack_pos)])) = v;
      (*stack_pos)++;
    }

    //
    // swaps two integers on the calculation stack
    //
    inline void SwapInt(size_t* op_stack, size_t* stack_pos) {
      const size_t v = op_stack[(*stack_pos) - 2];
      op_stack[(*stack_pos) - 2] = op_stack[(*stack_pos) - 1];
      op_stack[(*stack_pos) - 1] = v;
    }

    //
    // pops a double from the calculation stack
    //
    inline FLOAT_VALUE PopFloat(size_t* op_stack, size_t* stack_pos) {
      (*stack_pos)--;

#ifdef _DEBUG
      FLOAT_VALUE v = *((FLOAT_VALUE*)(&op_stack[(*stack_pos)]));
      std::wcout << L"  [pop_f: stack_pos=" << (*stack_pos) << L"; value=" << v
            << L"]; frame=" << (*stack_frame) << L"; call_pos=" << (*call_stack_pos) << std::endl;
      return v;
#endif

      return *((FLOAT_VALUE*)(&op_stack[(*stack_pos)]));
    }

    //
    // peeks at the integer on the top of the execution stack.
    //
    inline size_t TopInt(size_t* op_stack, size_t* stack_pos) {
#ifdef _DEBUG
      size_t v = op_stack[(*stack_pos) - 1];
      std::wcout << L"  [top_i: stack_pos=" << (*stack_pos) << L"; value=" << v << L"(" << (void*)v
            << L")]; frame=" << (*stack_frame) << L"; call_pos=" << (*call_stack_pos) << std::endl;
      return v;
#else
      return op_stack[(*stack_pos) - 1];
#endif
    }

    //
    // peeks at the double on the top of the execution stack.
    //
    inline FLOAT_VALUE TopFloat(size_t* op_stack, size_t* stack_pos) {
      const size_t index = (*stack_pos) - 1;

#ifdef _DEBUG
      FLOAT_VALUE v = *((FLOAT_VALUE*)(&op_stack[index]));
      std::wcout << L"  [top_f: stack_pos=" << (*stack_pos) << L"; value=" << v
            << L"]; frame=" << (*stack_frame) << L"; call_pos=" << (*call_stack_pos) << std::endl;
      return v;
#endif

      return *((FLOAT_VALUE*)(&op_stack[index]));
    }

    //
    // calculates an array offset
    //
    INT64_VALUE ArrayIndex(StackInstr* instr, size_t* array, const int64_t size, size_t* &op_stack, size_t* &stack_pos);

    //
    // creates a string object instance
    //
    size_t* CreateStringObject(const std::wstring &value_str, size_t* &op_stack, size_t* &stack_pos);

    void StorLoclIntVar(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos);
    void StorClsInstIntVar(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos);
    void CopyLoclIntVar(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos);
    void CopyClsInstIntVar(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos);
    void LoadLoclIntVar(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos);
    void LoadClsInstIntVar(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos);

    void Str2Int(size_t* &op_stack, size_t* &stack_pos);
    void Str2Float(size_t* &op_stack, size_t* &stack_pos);
    void Int2Str(size_t* &op_stack, size_t* &stack_pos);
    void Float2Str(size_t*& op_stack, size_t*& stack_pos);
    void ShlInt(size_t* &op_stack, size_t* &stack_pos);
    void ShrInt(size_t* &op_stack, size_t* &stack_pos);
    void AndInt(size_t* &op_stack, size_t* &stack_pos);
    void OrInt(size_t* &op_stack, size_t* &stack_pos);
    void AddInt(size_t* &op_stack, size_t* &stack_pos);
    void AddFloat(size_t* &op_stack, size_t* &stack_pos);
    void SubInt(size_t* &op_stack, size_t* &stack_pos);
    void SubFloat(size_t* &op_stack, size_t* &stack_pos);
    void MulInt(size_t* &op_stack, size_t* &stack_pos);
    void DivInt(size_t* &op_stack, size_t* &stack_pos);
    void MulFloat(size_t* &op_stack, size_t* &stack_pos);
    void DivFloat(size_t* &op_stack, size_t* &stack_pos);
    void ModInt(size_t* &op_stack, size_t* &stack_pos);
    void BitAndInt(size_t* &op_stack, size_t* &stack_pos);
    void BitOrInt(size_t* &op_stack, size_t* &stack_pos);
    void BitXorInt(size_t*& op_stack, size_t*& stack_pos);
    void BitNotInt(size_t*& op_stack, size_t*& stack_pos);
    void LesEqlInt(size_t* &op_stack, size_t* &stack_pos);
    void GtrEqlInt(size_t* &op_stack, size_t* &stack_pos);
    void LesEqlFloat(size_t* &op_stack, size_t* &stack_pos);
    void GtrEqlFloat(size_t* &op_stack, size_t* &stack_pos);
    void EqlInt(size_t* &op_stack, size_t* &stack_pos);
    void NeqlInt(size_t* &op_stack, size_t* &stack_pos);
    void LesInt(size_t* &op_stack, size_t* &stack_pos);
    void GtrInt(size_t* &op_stack, size_t* &stack_pos);
    void EqlFloat(size_t* &op_stack, size_t* &stack_pos);
    void NeqlFloat(size_t* &op_stack, size_t* &stack_pos);
    void LesFloat(size_t* &op_stack, size_t* &stack_pos);
    void GtrFloat(size_t* &op_stack, size_t* &stack_pos);
    void LoadArySize(size_t* &op_stack, size_t* &stack_pos);
    void CpyByteAry(size_t* &op_stack, size_t* &stack_pos);
    void CpyCharAry(size_t* &op_stack, size_t* &stack_pos);
    void CpyIntAry(size_t* &op_stack, size_t* &stack_pos);
    void CpyFloatAry(size_t* &op_stack, size_t* &stack_pos);
    void NilArrayCleared(size_t* &stack_pos);
    void ZeroByteAry(size_t*& op_stack, size_t*& stack_pos);
    void ZeroCharAry(size_t*& op_stack, size_t*& stack_pos);
    void ZeroIntAry(size_t*& op_stack, size_t*& stack_pos);
    void ZeroFloatAry(size_t*& op_stack, size_t*& stack_pos);
    void ObjTypeOf(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos);
    void ObjInstCast(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos);
    void AsyncMthdCall(size_t* &op_stack, size_t* &stack_pos);
    OBJECK_NOINLINE void ThreadJoin(size_t* &op_stack, size_t* &stack_pos);
    void ThreadMutex(size_t* &op_stack, size_t* &stack_pos);
    OBJECK_NOINLINE void CriticalStart(size_t* &op_stack, size_t* &stack_pos);
    OBJECK_NOINLINE void CriticalEnd(size_t* &op_stack, size_t* &stack_pos);

    void ProcessNewArray(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos, instructions::MemoryType elem_type);
    void ProcessNewByteArray(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos);
    void ProcessNewCharArray(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos);
    void ProcessNewObjectInstance(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos);
    void ProcessNewFunctionInstance(StackInstr* instr, size_t*& op_stack, size_t*& stack_pos);
    void ProcessReturn(StackInstr* &instrs, long &ip);

    void ProcessMethodCall(StackInstr* instr, StackInstr* &instrs, long &ip, size_t* &op_stack, size_t* &stack_pos);
    void ProcessJitOnlyMethodCall(StackInstr* instr, StackInstr* &instrs, long &ip, size_t* &op_stack, size_t* &stack_pos);
    StackMethod* ResolveVirtualMethod(StackMethod* concrete_call, size_t* instance, StackInstr* instr, StackInstr* &instrs, long &ip, size_t* &stack_pos);

    //
    // The method a call instruction names, or nullptr when its class or method
    // id is out of range. Both lookups already bounds-check; this only stops
    // the nullptr from being dereferenced. The loader does not validate call
    // operands, so a corrupt or crafted .obe reaches here
    // (docs/SECURITY_MODEL.md).
    //
    inline StackMethod* ResolveCallTarget(const long cls_id, const long mthd_id) const {
      StackClass* cls = program->GetClass(cls_id);
      return cls ? cls->GetMethod(mthd_id) : nullptr;
    }
    void UnresolvedMethodCall(const long cls_id, const long mthd_id, size_t* &stack_pos);
    bool NilFunctionValue(size_t* &op_stack, size_t* &stack_pos);
    void ProcessDynamicMethodCall(StackInstr* instr, StackInstr* &instrs, long &ip, size_t* &op_stack, size_t* &stack_pos);
    void ProcessJitOnlyDynamicMethodCall(StackInstr* instr, StackInstr* &instrs, long &ip, size_t* &op_stack, size_t* &stack_pos);
    void ProcessJitMethodCall(StackMethod* called, size_t* instance, StackInstr* &instrs, long &ip, size_t* &op_stack, size_t* &stack_pos);
    void CheckAutoJit(StackMethod* called, StackInstr* instr);
    void CheckAutoJitDynamic(StackMethod* called);
    void ProcessAsyncMethodCall(StackMethod* called, size_t* param);

    void ProcessInterpretedMethodCall(StackMethod* called, size_t* instance, StackInstr* &instrs, long &ip);
    void ProcessLoadIntArrayElement(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos);
    void ProcessStoreIntArrayElement(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos);
    void ProcessLoadFloatArrayElement(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos);
    void ProcessStoreFloatArrayElement(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos);
    void ProcessLoadByteArrayElement(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos);
    void ProcessStoreByteArrayElement(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos);
    void ProcessStoreCharArrayElement(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos);
    void ProcessLoadCharArrayElement(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos);
    void ProcessStoreFunctionVar(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos);
    void ProcessLoadFunctionVar(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos);
    void ProcessStoreFloat(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos);
    void ProcessLoadFloat(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos);
    void ProcessCopyFloat(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos);

    OBJECK_NOINLINE void SharedLibraryLoad(StackInstr* instr, size_t* &stack_pos);
    OBJECK_NOINLINE void SharedLibraryUnload(StackInstr* instr, size_t* &stack_pos);
    void SharedLibraryNilInstance(size_t* &stack_pos);
    OBJECK_NOINLINE void InvalidHandle(size_t* &stack_pos);
    OBJECK_NOINLINE void SharedLibraryCall(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos);
    void SharedLibraryCallbackFailure(size_t* &stack_pos);
    bool SharedLibraryArgument(size_t* &stack_pos);
    // Drops every thread's cache of resolved native entry points. Called
    // when a shared library is unloaded, so nothing keeps a pointer into it.
    static void InvalidateSharedLibraryCache();

    // Additional static accessors for dispatch handlers
    static StackProgram* GetProgram() { return program; }
    // (ReleaseStackFrame declared in public section)
    void StackErrorUnwind();
    // The same dump with the top frame named by the caller: the method whose
    // frame is not on the call stack, a compiled one (the interpreter's JIT call
    // path and the JIT's bridge, which reports an exception it caught this way).
    void StackErrorUnwind(StackMethod* method);
    bool ProcessTrap(size_t* &op_stack, size_t* &stack_pos);

    // initialize the runtime system
    static void Initialize(StackProgram* p, size_t m);

    // ready the lock HaltAllExcept and its like take; a second call does nothing
    static void InitializeThreadsLock();

#ifdef _WIN32
    inline static void SetBinaryStdio(bool i) {
      is_stdio_binary = i;
    }

    inline static bool IsBinaryStdio() {
      return is_stdio_binary;
    }

    // set by the console setup of the default I/O mode: a Byte[] read of standard input may then
    // make it binary (StdInAsBytes in common.cpp)
    inline static void AllowStdInByteSwitch() {
      is_stdin_byte_switch = true;
    }

    inline static bool IsStdInByteSwitch() {
      return is_stdin_byte_switch;
    }
#else
    inline static bool IsBinaryStdio() {
      return false;
    }
#endif

    static void AddThread(StackInterpreter* i) {
#ifdef _WIN32
      EnterCriticalSection(&intpr_threads_cs);
#else
      pthread_mutex_lock(&intpr_threads_mutex);
#endif

      intpr_threads.insert(i);
      if(halting_threads) {
        i->Halt();
      }

#ifdef _WIN32
      LeaveCriticalSection(&intpr_threads_cs);
#else
      pthread_mutex_unlock(&intpr_threads_mutex);
#endif
    }

    static void RemoveThread(StackInterpreter* i) {
#ifdef _WIN32
      EnterCriticalSection(&intpr_threads_cs);
#else
      pthread_mutex_lock(&intpr_threads_mutex);
#endif

      intpr_threads.erase(i);

#ifdef _WIN32
      LeaveCriticalSection(&intpr_threads_cs);
#else
      pthread_mutex_unlock(&intpr_threads_mutex);
#endif
    }

    static void HaltAll() {
#ifdef _WIN32
      EnterCriticalSection(&intpr_threads_cs);
#else
      pthread_mutex_lock(&intpr_threads_mutex);
#endif

      std::set<StackInterpreter*>::iterator iter;
      for(iter = intpr_threads.begin(); iter != intpr_threads.end(); ++iter) {
        (*iter)->Halt();
      }

#ifdef _WIN32
      LeaveCriticalSection(&intpr_threads_cs);
#else
      pthread_mutex_unlock(&intpr_threads_mutex);
#endif
    }

    //
    void Halt() {
      halt = true;
    }

    bool IsHalted() const {
      return halt.load(std::memory_order_relaxed);
    }

    // A spawned thread, from before it exists until it has released everything
    // it owns. See spawned_threads.
    static void ThreadSpawned() {
      MemoryManager::ThreadSpawned();
    }

    static void ThreadFinished() {
      MemoryManager::ThreadFinished();
    }

    // Halt every registered interpreter EXCEPT `self`. Used at program teardown
    // so other VM threads (e.g. web-server request workers) stop before the
    // Loader frees the program — otherwise a worker can auto-JIT (PatchCallSites
    // walks the class tables) while ~StackProgram frees them => use-after-free.
    // Never halts `self` (the thread running teardown), so it stays usable.
    static void HaltAllExcept(StackInterpreter* self) {
#ifdef _WIN32
      EnterCriticalSection(&intpr_threads_cs);
#else
      pthread_mutex_lock(&intpr_threads_mutex);
#endif
      // a thread still on its way to AddThread is halted there
      halting_threads = true;
      for(std::set<StackInterpreter*>::iterator iter = intpr_threads.begin(); iter != intpr_threads.end(); ++iter) {
        if(*iter != self) {
          (*iter)->Halt();
        }
      }
#ifdef _WIN32
      LeaveCriticalSection(&intpr_threads_cs);
#else
      pthread_mutex_unlock(&intpr_threads_mutex);
#endif
    }

    // Wait (bounded) until only `self` (or nothing) remains registered, i.e.
    // every other thread has unwound and deregistered (RemoveThread), and every
    // spawned thread has finished. Returns true if drained, false on timeout (a
    // worker blocked in a syscall may not observe Halt; the caller proceeds
    // anyway). Pair with HaltAllExcept.
    //
    // The spawned count is what covers a thread that was created moments before
    // Main returned and has not registered yet. Counting only the registered ones
    // reported "drained" with such a thread about to start, the program was freed
    // and the thread then ran its entry method against it: three threads started
    // and not joined crashed four runs in five.
    static bool WaitForThreadsToDrain(StackInterpreter* self, long timeout_ms) {
      // Measure real elapsed time. Counting iterations and assuming each
      // sleep_for(1ms) costs 1ms overshoots badly on Windows, where the default
      // timer granularity is ~15.6ms: a nominal 2000ms budget took 20-30s of
      // wall clock, so every program with a live thread at exit hung for half a
      // minute before terminating.
      const std::chrono::steady_clock::time_point deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
      while(std::chrono::steady_clock::now() < deadline) {
        size_t remaining;
#ifdef _WIN32
        EnterCriticalSection(&intpr_threads_cs);
#else
        pthread_mutex_lock(&intpr_threads_mutex);
#endif
        remaining = intpr_threads.size();
        // self stays registered during Release teardown (RemoveThread is only in
        // the _SANITIZE path), so <= 1 means no other threads remain.
        const bool only_self = (remaining <= 1) && MemoryManager::SpawnedThreads() == 0;
        (void)self;
#ifdef _WIN32
        LeaveCriticalSection(&intpr_threads_cs);
#else
        pthread_mutex_unlock(&intpr_threads_mutex);
#endif
        if(only_self) {
          return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
      return false;
    }

#ifdef _WIN32
    static unsigned int WINAPI AsyncMethodCall(LPVOID arg);
#else
    static void* AsyncMethodCall(void* arg);
#endif

    // Runs a registered signal handler (Runtime->SetSignal) with 'signal_id' as its
    // argument, on the calling thread, which becomes a mutator for the duration. Called
    // from the signal dispatch thread (common.cpp), never from a signal handler.
    static void RunSignalMethod(StackMethod* method, long signal_id);

    StackInterpreter(StackFrame** c, long* cp) {
#ifdef _DEBUGGER
      debugger = nullptr;   // see the note in StackInterpreter()
#endif

      // setup frame
      call_stack = c;
      call_stack_pos = cp;
      stack_frame_monitor = nullptr;
      stack_frame = new StackFrame*;
      // Published before any collection can read it: the mark phase dereferences
      // this slot for every registered monitor, and `new StackFrame*` leaves it
      // indeterminate until Execute's prologue stores the first frame.
      *stack_frame = nullptr;
      halt = false;

      MemoryManager::AddPdaMethodRoot(stack_frame);
    }

    StackInterpreter() {
#ifdef _DEBUGGER
      // Spawned VM threads use this constructor. It used to leave debugger at
      // nullptr -- which stopped the crash an indeterminate pointer caused, and
      // also meant the per-instruction hook never ran on any spawned thread, so
      // a breakpoint inside a thread body never fired at all. Attach the one
      // debugger in the process instead; ProcessInstruction serializes itself,
      // which is what makes a shared debugger safe to reach from many threads.
      debugger = ActiveDebugger();
#endif

      // setup frame
      owned_stack = CallStack::Create();
      call_stack = owned_stack->frames;
      call_stack_pos = &owned_stack->pos;
      halt = false;

      // register monitor
      stack_frame_monitor = new StackFrameMonitor;
      stack_frame_monitor->call_stack = call_stack;
      stack_frame_monitor->call_stack_pos = call_stack_pos;
      stack_frame_monitor->op_stack = nullptr;
      stack_frame_monitor->stack_pos = nullptr;
      stack_frame_monitor->thread_id = MemoryManager::CurrentThreadId();

      stack_frame = new StackFrame*;
      // Published before any collection can read it: the mark phase dereferences
      // this slot for every registered monitor, and `new StackFrame*` leaves it
      // indeterminate until Execute's prologue stores the first frame.
      *stack_frame = nullptr;
      stack_frame_monitor->cur_frame = stack_frame;
      MemoryManager::AddPdaMethodRoot(stack_frame_monitor);
    }

    StackInterpreter(StackProgram* p, size_t m) {
      Initialize(p, m);

#ifdef _DEBUGGER
      debugger = nullptr;   // see the note in StackInterpreter()
#endif

      // setup frame
      owned_stack = CallStack::Create();
      call_stack = owned_stack->frames;
      call_stack_pos = &owned_stack->pos;
      stack_frame = new StackFrame*;
      // Published before any collection can read it: the mark phase dereferences
      // this slot for every registered monitor, and `new StackFrame*` leaves it
      // indeterminate until Execute's prologue stores the first frame.
      *stack_frame = nullptr;
      halt = false;

      // register monitor
      stack_frame_monitor = new StackFrameMonitor;
      stack_frame_monitor->call_stack = call_stack;
      stack_frame_monitor->call_stack_pos = call_stack_pos;
      stack_frame_monitor->cur_frame = stack_frame;
      stack_frame_monitor->op_stack = nullptr;
      stack_frame_monitor->stack_pos = nullptr;
      stack_frame_monitor->thread_id = MemoryManager::CurrentThreadId();
      MemoryManager::AddPdaMethodRoot(stack_frame_monitor);
    }

#ifdef _MODULE
    const std::wstringstream& GetOutputBuffer() {
      return program->output_buffer;
    }
#endif

#ifdef _DEBUGGER
    StackInterpreter(StackProgram* p, Debugger* d) {
      Initialize(p, 0);

      debugger = d;

      // setup frame
      owned_stack = CallStack::Create();
      call_stack = owned_stack->frames;
      call_stack_pos = &owned_stack->pos;
      stack_frame = new StackFrame*;
      // Published before any collection can read it: the mark phase dereferences
      // this slot for every registered monitor, and `new StackFrame*` leaves it
      // indeterminate until Execute's prologue stores the first frame.
      *stack_frame = nullptr;
      halt = false;

      // register monitor
      stack_frame_monitor = new StackFrameMonitor;
      stack_frame_monitor->call_stack = call_stack;
      stack_frame_monitor->call_stack_pos = call_stack_pos;
      stack_frame_monitor->cur_frame = stack_frame;
      stack_frame_monitor->op_stack = nullptr;
      stack_frame_monitor->stack_pos = nullptr;
      stack_frame_monitor->thread_id = MemoryManager::CurrentThreadId();
      MemoryManager::AddPdaMethodRoot(stack_frame_monitor);
    }
#endif

    ~StackInterpreter() {
      if(stack_frame_monitor) {
        MemoryManager::RemovePdaMethodRoot(stack_frame_monitor);

        CallStack::Destroy(owned_stack);
        owned_stack = nullptr;
        call_stack = nullptr;
        call_stack_pos = nullptr;

        delete stack_frame_monitor;
        stack_frame_monitor = nullptr;
      }
      else {
        MemoryManager::RemovePdaMethodRoot(stack_frame);
      }

      delete stack_frame;
      stack_frame = nullptr;
    }

    // The operand stack to run this interpreter's thread on: reserved with its
    // call stack, so a call can check both (call_stack.h). Owned by the call
    // stack; freed with this interpreter.
    size_t* GetOpStack() {
      return owned_stack->OpStack();
    }

    // execute method
    void Execute(size_t* op_stack, size_t* stack_pos, long i, StackMethod* method, size_t* instance, bool jit_called);

    //
    // A call back into Objeck from C++: a native library's APITools_CallMethod,
    // or Class->Instance running the constructor it names. Runs 'method' on the
    // calling thread's call stack and operand stack, checked like any call, and
    // leaves its result on the operand stack. Returns false when the call
    // failed under a Try() beneath it: the error is recorded, a zero result of
    // the method's width is left in place of the value, and CallbackFailed()
    // is set for whoever made the call to recover from (see SharedLibraryCall).
    // Without a Try() a failure is reported and ends the program, as anywhere.
    //
    static bool CallBack(size_t* op_stack, size_t* stack_pos, StackMethod* method, size_t* instance);

    // set by a failed CallBack until its caller takes it, per thread; while
    // set, a further call back on the thread fails at once, so native code
    // making several returns to the VM as soon as it can
    static bool& CallbackFailed() {
      static thread_local bool failed = false;
      return failed;
    }

#ifdef _DEBUGGER
    // Ask the dispatch loop to stop at the next opcode boundary. Used by the
    // debugger to cleanly unwind a parked run (DAP disconnect/restart) instead
    // of letting the program drain to completion.
    void RequestHalt() { halt = true; }
#endif
  };
}
