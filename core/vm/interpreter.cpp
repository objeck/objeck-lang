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

#include "interpreter.h"
#include "../shared/version.h"
#include "vm_options.h"
#include "dispatch.h"
#include "instr_profile.h"
#include "cfg_trace.h"

namespace {
  // A Float lives in an op-stack slot that is typed size_t. Reading or writing it through a
  // FLOAT_VALUE pointer is undefined behavior (strict aliasing); a memcpy of the same eight
  // bytes compiles to the same move.
  inline FLOAT_VALUE LoadFloat(const size_t& slot) {
    FLOAT_VALUE value;
    memcpy(&value, &slot, sizeof(value));
    return value;
  }

  inline void StoreFloat(size_t& slot, const FLOAT_VALUE value) {
    memcpy(&slot, &value, sizeof(value));
  }
}

// IEEE comparison semantics for this translation unit.
//
// core/vm/vs/vm.vcxproj builds the VM with <FloatingPointModel>Fast</...>,
// i.e. MSVC /fp:fast, which permits assuming operands are not NaN and folding
// comparisons accordingly. The C++ below is IEEE-correct -- `left < right` on
// two doubles -- but under /fp:fast it compiled into something that was not:
// EVERY comparison involving NaN returned true, in both operand orders, so NaN
// compared equal to 1.0 and was simultaneously less than and greater than it.
//
// It also diverged by platform. This is the only project in the repository that
// sets FloatingPointModel, and core/vm/Makefile passes no -ffast-math, so the
// same program answered differently on Windows than on Linux or macOS.
//
// The whole file is pinned rather than the six comparison helpers, because the
// non-debugger build handles LES_FLOAT and friends in the inline hot-opcode
// switch inside Execute() and only falls through to those helpers in `default:`
// -- both paths are here, and a pragma can only wrap whole functions.
//
// Scoped to this file so the rest of the VM keeps the faster model. Issue #1000.
#ifdef _MSC_VER
#pragma float_control(precise, on, push)
#endif
#include "lib_api.h"

#ifndef _NO_JIT
#if defined(_M_ARM64)
#include "arch/jit/arm64/jit_arm_a64.h"
#elif defined(_WIN64) || defined(_X64)
#include "arch/jit/amd64/jit_amd_lp64.h"
#else
#include "arch/jit/arm64/jit_arm_a64.h"
#endif
#endif

#ifdef _WIN32
#include "arch/win32/win32.h"
#else
#include "arch/posix/posix.h"
#endif

#ifdef _DEBUGGER
#include "../debugger/debugger.h"
#endif

#include <sstream>
#include <math.h>
#include <atomic>
#include <mutex>
#include <unordered_map>

using namespace Runtime;

StackProgram* StackInterpreter::program;
std::set<StackInterpreter*> StackInterpreter::intpr_threads;
std::atomic<bool> StackInterpreter::halting_threads(false);

#ifdef _WIN32
bool StackInterpreter::is_stdio_binary;
bool StackInterpreter::is_stdin_byte_switch;
#endif

#ifdef _WIN32
CRITICAL_SECTION StackInterpreter::intpr_threads_cs;
#else
pthread_mutex_t StackInterpreter::intpr_threads_mutex = PTHREAD_MUTEX_INITIALIZER;
#endif

/********************************
 * Frame pool: one free list per thread. A frame is acquired and released on
 * the thread whose call stack it sits on, so the list needs no lock; the
 * global stack it replaces cost a critical-section round trip on each side
 * of every call. A thread's list is filled on demand and freed when the
 * thread ends (the frames a thread holds at any moment are on its call
 * stack, never in the list).
 ********************************/
namespace {
  struct FramePool {
    std::vector<StackFrame*> free_frames;

    ~FramePool() {
      for(StackFrame* frame : free_frames) {
        free(frame->mem);
        delete frame;
      }
    }
  };
  thread_local FramePool tl_frame_pool;
  const size_t FRAME_POOL_FILL = 64;
}

/********************************
 * Readies the lock of the thread registry,
 * once per process: the debugger starts the VM
 * for each run, and asks for the threads to be
 * halted before the first one has begun
 ********************************/
void StackInterpreter::InitializeThreadsLock()
{
#ifdef _WIN32
  static std::once_flag once;
  std::call_once(once, []() { InitializeCriticalSection(&intpr_threads_cs); });
#endif
}

/********************************
 * VM initialization
 ********************************/
void StackInterpreter::Initialize(StackProgram* p, size_t m)
{
  program = p;
  // a halt sent while the last program was torn down ends with it (obd)
  halting_threads = false;

  // Every VM start readies the process for sockets and pipes (SIGPIPE ignored
  // on POSIX, Winsock started on Windows), whichever host started it: obr,
  // obd, obi or an embedding program. See IPSocket::Startup.
  IPSocket::Startup();

  InitializeThreadsLock();

#ifndef _NO_JIT
#if defined(_M_ARM64)
  JitArm64::Initialize(program);
#elif defined(_WIN64) || defined(_X64)
  JitAmd64::Initialize(program);
#else
  JitArm64::Initialize(program);
#endif
#endif
  MemoryManager::Initialize(program, m);

#ifdef _MODULE
  TrapProcessor::Initialize(program);
#endif
}

/********************************
 * Main VM execution loop. Method
 * also used for C API callbacks.
 ********************************/
void StackInterpreter::Execute(size_t* op_stack, size_t* stack_pos, long i, StackMethod* method, size_t* instance, bool jit_called)
{
#ifdef _TIMING
  clock_t start = clock();
#endif

  // initial setup. ORDER MATTERS: the collector reads a monitor's current frame
  // as soon as call_stack_pos is >= 0, so the frame must be stored -- and the
  // store made visible -- before that. Setting call_stack_pos to 0 first left a
  // window in which a collection on another thread dereferenced a frame pointer
  // this thread had not written yet.
  (*stack_frame) = GetStackFrame(method, instance);
  if(stack_frame_monitor) {
    // register op_stack for young-gen fixup across threads
    stack_frame_monitor->op_stack = op_stack;
    stack_frame_monitor->stack_pos = stack_pos;
    // pairs with the acquire fence the mark and fixup phases take after reading
    // call_stack_pos (CheckPdaRoots / FixupRoots)
    std::atomic_thread_fence(std::memory_order_release);
    (*call_stack_pos) = 0;
  }

#ifdef _DEBUG
  std::wcout << L"creating frame=" << (*stack_frame) << std::endl;
#endif
  (*stack_frame)->jit_called = jit_called;
  if(jit_called) {
    bridge_call_pos = *call_stack_pos;
    bridge_deferred = false;
  }
  else if(is_callback) {
    // runs above the thread's frames: returns when the entry method returns to
    // this depth, and leaves an error a Try() beneath it would take to the C++
    // that called back (see CallBack), as a bridge does to compiled code
    base_call_pos = *call_stack_pos;
    bridge_call_pos = base_call_pos;
    bridge_deferred = false;
  }

#if !defined(_DEBUGGER) && !defined(_NO_JIT)
  // An entry method -- Main, a thread's Run -- is called once, so the auto-JIT's
  // call count never reaches it, and a hot loop written there ran interpreted for
  // the life of the program (~50x slower than the same loop in a helper). Compile
  // it on entry when it holds a loop and the JIT is on. A method the JIT rejects
  // (try regions, frame-dependent traps) stays interpreted exactly as before, and
  // the compiled path ends the way ProcessReturn ends the entry frame.
  if(!jit_called && i == 0 && JitEagerLoops() && JitCompiler::HasLoop(method)) {
    JitCompiler::TryAutoJitCompile(method);
    if(method->GetNativeCode()) {
      static const bool report = JitEnvFlag("OBJECK_JIT_REPORT");
      if(report) {
        std::wcerr << L"[jit] " << method->GetName() << L": compiled on entry (has a loop)" << std::endl;
      }
      JitRuntime jit_executor;
      const long status = jit_executor.Execute(method, instance, op_stack, stack_pos, call_stack, call_stack_pos, *stack_frame);
      if(status < 0) {
        // A guard stub's error is recoverable like the interpreter's own: the
        // compiled frame has already returned, so a Try() region below can take
        // over (#900). An invalid cast raised in a bridge callback arrives here
        // the same way since #925 -- as status -5, because the handler stack is
        // per-thread and the callback can report instead of exiting. Since
        // gap 3 a compiled callee's status arrives the same way, having
        // travelled outward one compiled frame at a time, so this is also where
        // an unguarded JIT-to-JIT failure is reported -- with the stack listing
        // below, which the old JitNativeCallError did not produce.
        if(HasTryHandler()) {
          RecordRecoveredStatus(status);
        }
        if(TryErrorRecovery(stack_pos, RECOVERED_NONE)) {
          return;
        }

        switch(status) {
        case -1:
          std::wcerr << L">>> Attempting to dereference a 'Nil' memory instance in native JIT code <<<" << std::endl;
          break;

        case -2:
        case -3:
          // the interpreter's text, with the index and size the guard stub recorded
          std::wcerr << L">>> " << TakeBoundsMessage() << L" <<<" << std::endl;
          break;

        case -4:
          // the same text the interpreter prints (S4)
          std::wcerr << OBJECK_DIVIDE_BY_ZERO_MESSAGE << std::endl;
          break;
        }
        StackErrorUnwind(method);
#ifdef _NO_HALT
        halt = true;
        return;
#else
        VmExit(1);
#endif
      }
      ReleaseStackFrame(*stack_frame);
      (*stack_frame) = nullptr;
      halt = true;
      return;
    }
  }
#endif

  StackInstr* instrs = (*stack_frame)->method->GetInstructions();
  long ip = i;

#ifdef _TIMING
  const std::wstring mthd_name = (*frame)->method->GetName();
#endif

#ifdef _DEBUG
  std::wcout << L"\n---------- Executing Interpreted Code: id="
        << (((*stack_frame)->method->GetClass()) ? (*stack_frame)->method->GetClass()->GetId() : -1) << L","
        << (*stack_frame)->method->GetId() << L"; method_name='" << (*stack_frame)->method->GetName()
        << L"' ---------\n" << std::endl;
#endif

  // Setup dispatch context
  DispatchContext ctx;
  ctx.op_stack = op_stack;
  ctx.stack_pos = stack_pos;
  ctx.instrs = instrs;
  ctx.ip = &ip;
  ctx.stack_frame = stack_frame;
  ctx.call_stack = call_stack;
  ctx.call_stack_pos = call_stack_pos;
  ctx.interp = this;
  ctx.halt = &halt;

  // GC safepoint polling. Poll every 1024 opcodes so a thread in a no-allocation
  // loop still reaches a safepoint promptly (bounded collector wait) without a
  // per-opcode atomic on the hot path. Allocation is also a safepoint (below),
  // so allocation-heavy threads park immediately. Single-threaded runs never park.
  unsigned safepoint_ticks = 0;

  // execute using dispatch table
#ifdef _DEBUGGER
  do {
    if((++safepoint_ticks & 0x3FF) == 0) {
      // parked between instructions: the next one has not started
      (*stack_frame)->cur_ip = -(ip + 2);
      MemoryManager::SafePoint();
    }
    StackInstr* instr = &instrs[ip++];
    ctx.instr = instr;
#ifdef OBJECK_CFG_TRACE
    CfgTrace::Step(*stack_frame, ip - 1);
#endif
#ifdef OBJECK_INSTR_PROFILE
    InstrProfile::Count(instrs, (long)(ip - 1), (int)instr->GetType());
#endif

    // Null only when no debugger exists in the process (a plain obr build with
    // _DEBUGGER defined but no Debugger constructed). Spawned threads attach to
    // the active debugger now, so breakpoints inside a thread body fire.
    if(debugger) {
      debugger->ProcessInstruction(instr, ip, call_stack, (*call_stack_pos), (*stack_frame));
      // DAP goto: a stopped thread told to set its next statement continues from
      // there. The debugger has checked that the target is in this method.
      long goto_ip;
      if(debugger->TakeGotoIp(goto_ip)) {
        ip = goto_ip;
        instr = &instrs[ip++];
        ctx.instr = instr;
      }
    }
    (*stack_frame)->cur_ip = ip;
    DispatchResult result = instr_dispatch[instr->GetType()](ctx);
    if(result == DispatchResult::RETURN_JIT) {
      return;
    }
    if(result == DispatchResult::HALT) {
      break;
    }
    // check for try error recovery
    long recovery_ip = CheckTryRecovery();
    if(recovery_ip == THREAD_FAULT_IP) {
      // the error went to the thread's sentinel: nothing is left to run. The
      // thread body (ExecuteThreadBody) takes the fault and releases the frames.
      halt = true;
      break;
    }
    if(recovery_ip >= 0) {
      ip = recovery_ip;
#ifdef OBJECK_CFG_TRACE
      CfgTrace::Trap(*stack_frame, recovery_ip);
#endif
      ctx.instrs = (*stack_frame)->method->GetInstructions();
    }

    // instrs may have changed from method calls
    instrs = ctx.instrs;
  }
  while(!halt.load(std::memory_order_relaxed));

#else
  // Hot state lives in locals. `ip` (its address is in ctx), `*stack_pos` and `(*stack_frame)->mem`
  // are memory the compiler must reload after every op-stack store, because all of them are
  // `size_t`/`long` stores that may alias; copies in locals never escape, so they stay in registers.
  // They are written back (`ip`, `*stack_pos`) before anything that can read them -- a safepoint, a
  // slow handler -- and read again after, since a call or a return changes all three.
  static_assert(sizeof(FLOAT_VALUE) == sizeof(size_t), "a float occupies one op-stack slot");
  size_t sp = *stack_pos;
  long pc = ip;
  size_t* fmem = (*stack_frame)->mem;
  TryHandlerState& try_state = TryState();
  StackInstr* instr = nullptr;

  for(;;) {
    // the fast instructions: no polling, no write-back
    for(;;) {
      instr = &instrs[pc++];
#ifdef OBJECK_CFG_TRACE
      CfgTrace::Step(*stack_frame, pc - 1);
#endif
#ifdef OBJECK_INSTR_PROFILE
      InstrProfile::Count(instrs, (long)(pc - 1), (int)instr->GetType());
#endif

    switch(instr->GetType()) {
    case LOAD_INT_LIT:
      op_stack[sp++] = (size_t)instr->GetInt64Operand();
      continue;

    case LOAD_LOCL_INT_VAR:
      op_stack[sp++] = fmem[instr->GetOperand() + 1];
      continue;

    case STOR_LOCL_INT_VAR:
      fmem[instr->GetOperand() + 1] = op_stack[--sp];
      continue;

    case COPY_LOCL_INT_VAR:
      fmem[instr->GetOperand() + 1] = op_stack[sp - 1];
      continue;

    // integer semantics (wrapping, masked shifts) live in shared/int_ops.h
    case ADD_INT: {
      op_stack[sp - 2] = (size_t)objeck_int::Add((INT64_VALUE)op_stack[sp - 1], (INT64_VALUE)op_stack[sp - 2]);
      --sp;
      continue;
    }

    case SUB_INT: {
      op_stack[sp - 2] = (size_t)objeck_int::Sub((INT64_VALUE)op_stack[sp - 1], (INT64_VALUE)op_stack[sp - 2]);
      --sp;
      continue;
    }

    case MUL_INT: {
      op_stack[sp - 2] = (size_t)objeck_int::Mul((INT64_VALUE)op_stack[sp - 1], (INT64_VALUE)op_stack[sp - 2]);
      --sp;
      continue;
    }

    case LOAD_CHAR_LIT:
      op_stack[sp++] = (size_t)instr->GetOperand();
      continue;

    // integer comparisons (pop 2, push 0/1)
    case EQL_INT: {
      op_stack[sp - 2] = (INT64_VALUE)op_stack[sp - 1] == (INT64_VALUE)op_stack[sp - 2];
      --sp;
      continue;
    }
    case NEQL_INT: {
      op_stack[sp - 2] = (INT64_VALUE)op_stack[sp - 1] != (INT64_VALUE)op_stack[sp - 2];
      --sp;
      continue;
    }
    case LES_INT: {
      op_stack[sp - 2] = (INT64_VALUE)op_stack[sp - 1] < (INT64_VALUE)op_stack[sp - 2];
      --sp;
      continue;
    }
    case GTR_INT: {
      op_stack[sp - 2] = (INT64_VALUE)op_stack[sp - 1] > (INT64_VALUE)op_stack[sp - 2];
      --sp;
      continue;
    }
    case LES_EQL_INT: {
      op_stack[sp - 2] = (INT64_VALUE)op_stack[sp - 1] <= (INT64_VALUE)op_stack[sp - 2];
      --sp;
      continue;
    }
    case GTR_EQL_INT: {
      op_stack[sp - 2] = (INT64_VALUE)op_stack[sp - 1] >= (INT64_VALUE)op_stack[sp - 2];
      --sp;
      continue;
    }

    // logical ops
    case AND_INT: {
      op_stack[sp - 2] = (INT64_VALUE)op_stack[sp - 1] && (INT64_VALUE)op_stack[sp - 2];
      --sp;
      continue;
    }
    case OR_INT: {
      op_stack[sp - 2] = (INT64_VALUE)op_stack[sp - 1] || (INT64_VALUE)op_stack[sp - 2];
      --sp;
      continue;
    }

    // bitwise ops
    case BIT_AND_INT: {
      op_stack[sp - 2] = (size_t)((INT64_VALUE)op_stack[sp - 1] & (INT64_VALUE)op_stack[sp - 2]);
      --sp;
      continue;
    }
    case BIT_OR_INT: {
      op_stack[sp - 2] = (size_t)((INT64_VALUE)op_stack[sp - 1] | (INT64_VALUE)op_stack[sp - 2]);
      --sp;
      continue;
    }
    case BIT_XOR_INT: {
      op_stack[sp - 2] = (size_t)((INT64_VALUE)op_stack[sp - 1] ^ (INT64_VALUE)op_stack[sp - 2]);
      --sp;
      continue;
    }

    // shift ops
    case SHL_INT: {
      op_stack[sp - 2] = (size_t)objeck_int::Shl((INT64_VALUE)op_stack[sp - 1], (INT64_VALUE)op_stack[sp - 2]);
      --sp;
      continue;
    }
    case SHR_INT: {
      op_stack[sp - 2] = (size_t)objeck_int::Sar((INT64_VALUE)op_stack[sp - 1], (INT64_VALUE)op_stack[sp - 2]);
      --sp;
      continue;
    }

    // float arithmetic (operands bit-stored in op_stack slots; left=sp-1, right=sp-2,
    // matching AddFloat/SubFloat/MulFloat). DIV_FLOAT is NOT inlined — its
    // divide-by-zero path needs the recovery check below, same as DIV_INT/MOD_INT.
    case ADD_FLOAT: {
      StoreFloat(op_stack[sp - 2], LoadFloat(op_stack[sp - 1]) + LoadFloat(op_stack[sp - 2]));
      --sp;
      continue;
    }
    case SUB_FLOAT: {
      StoreFloat(op_stack[sp - 2], LoadFloat(op_stack[sp - 1]) - LoadFloat(op_stack[sp - 2]));
      --sp;
      continue;
    }
    case MUL_FLOAT: {
      StoreFloat(op_stack[sp - 2], LoadFloat(op_stack[sp - 1]) * LoadFloat(op_stack[sp - 2]));
      --sp;
      continue;
    }

    // float comparisons (pop 2, push 0/1)
    case LES_FLOAT: {
      op_stack[sp - 2] = LoadFloat(op_stack[sp - 1]) < LoadFloat(op_stack[sp - 2]);
      --sp;
      continue;
    }
    case GTR_FLOAT: {
      op_stack[sp - 2] = LoadFloat(op_stack[sp - 1]) > LoadFloat(op_stack[sp - 2]);
      --sp;
      continue;
    }
    case LES_EQL_FLOAT: {
      op_stack[sp - 2] = LoadFloat(op_stack[sp - 1]) <= LoadFloat(op_stack[sp - 2]);
      --sp;
      continue;
    }
    case GTR_EQL_FLOAT: {
      op_stack[sp - 2] = LoadFloat(op_stack[sp - 1]) >= LoadFloat(op_stack[sp - 2]);
      --sp;
      continue;
    }
    case EQL_FLOAT: {
      op_stack[sp - 2] = LoadFloat(op_stack[sp - 1]) == LoadFloat(op_stack[sp - 2]);
      --sp;
      continue;
    }
    case NEQL_FLOAT: {
      op_stack[sp - 2] = LoadFloat(op_stack[sp - 1]) != LoadFloat(op_stack[sp - 2]);
      --sp;
      continue;
    }

    case LBL:
      continue;

    case JMP:
      if(instr->GetOperand2() < 0) {
        pc = instr->JumpTargetIndex();
      }
      else if((INT64_VALUE)op_stack[--sp] == instr->GetOperand2()) {
        pc = instr->JumpTargetIndex();
      }
      // Every loop passes through a jump and every call through the slow path below, so the
      // safepoint and the halt flag are polled here instead of on every instruction.
      // Straight-line code between two polls is bounded by the length of one method body (no jump, call
      // or other slow instruction in it), a few microseconds even for thousands of inline instructions;
      // polling inside that run would cost every instruction to bound a wait that is already short.
      if((++safepoint_ticks & 0x3FF) == 0) {
        *stack_pos = sp;
        (*stack_frame)->cur_ip = -(pc + 2);  // parked between instructions: the next one has not started
        MemoryManager::SafePoint();
      }
      if(halt.load(std::memory_order_relaxed)) {
        *stack_pos = sp;
        ip = pc;
        goto loop_exit;
      }
      continue;

    // The same variable operations on floats and on instance fields as the integer ones above. A
    // local needs no check; an instance field reads through a pointer, and a Nil one is left to the
    // slow path (`break`), which reports it, before anything has been touched.
    case LOAD_FLOAT_LIT:
      StoreFloat(op_stack[sp++], instr->GetFloatOperand());
      continue;

    case LOAD_FLOAT_VAR:
      if(instr->GetOperand2() == LOCL) {
        op_stack[sp++] = fmem[instr->GetOperand() + 1];
        continue;
      }
      else {
        const size_t* cls_inst_mem = (const size_t*)op_stack[sp - 1];
        if(cls_inst_mem) {
          op_stack[sp - 1] = cls_inst_mem[instr->GetOperand()];
          continue;
        }
      }
      break;

    case STOR_FLOAT_VAR:
      if(instr->GetOperand2() == LOCL) {
        fmem[instr->GetOperand() + 1] = op_stack[--sp];
        continue;
      }
      else {
        size_t* cls_inst_mem = (size_t*)op_stack[sp - 1];
        if(cls_inst_mem) {
          cls_inst_mem[instr->GetOperand()] = op_stack[sp - 2];
          sp -= 2;
          continue;
        }
      }
      break;

    case COPY_FLOAT_VAR:
      if(instr->GetOperand2() == LOCL) {
        fmem[instr->GetOperand() + 1] = op_stack[sp - 1];
        continue;
      }
      else {
        size_t* cls_inst_mem = (size_t*)op_stack[sp - 1];
        if(cls_inst_mem) {
          cls_inst_mem[instr->GetOperand()] = op_stack[sp - 2];
          --sp;
          continue;
        }
      }
      break;

    case LOAD_INST_MEM:
      op_stack[sp++] = fmem[0];
      continue;

    case LOAD_CLS_MEM:
      op_stack[sp++] = (size_t)(*stack_frame)->method->GetClass()->GetClassMemory();
      continue;

    case LOAD_CLS_INST_INT_VAR: {
      const size_t* cls_inst_mem = (const size_t*)op_stack[sp - 1];
      if(cls_inst_mem) {
        op_stack[sp - 1] = cls_inst_mem[instr->GetOperand()];
        continue;
      }
      break;
    }

    default:
      break;
    }
      break;
    }

    // a slow instruction: anything that can collect, call, return or fail
    if((++safepoint_ticks & 0x3FF) == 0) {
      *stack_pos = sp;
      (*stack_frame)->cur_ip = -((pc - 1) + 2);  // parked between instructions: this one has not started
      MemoryManager::SafePoint();
    }
    ip = pc;
    *stack_pos = sp;
    ctx.instr = instr;
    (*stack_frame)->cur_ip = ip;
    DispatchResult result = instr_dispatch[instr->GetType()](ctx);
    if(result == DispatchResult::RETURN_JIT) {
      return;
    }
    if(result == DispatchResult::HALT) {
      goto loop_exit;
    }

    // check for try error recovery (CheckTryRecovery, with the thread's state looked up once)
    long recovery_ip = try_state.recovery_ip;
    try_state.recovery_ip = -1;
    if(recovery_ip == THREAD_FAULT_IP) {
      // the error went to the thread's sentinel: nothing is left to run. The
      // thread body (ExecuteThreadBody) takes the fault and releases the frames.
      halt = true;
      goto loop_exit;
    }
    if(recovery_ip >= 0) {
      ip = recovery_ip;
#ifdef OBJECK_CFG_TRACE
      CfgTrace::Trap(*stack_frame, recovery_ip);
#endif
      ctx.instrs = (*stack_frame)->method->GetInstructions();
    }

    // instrs may have changed from method calls; so may the frame, the position and the stack
    instrs = ctx.instrs;
    if(halt.load(std::memory_order_relaxed)) {
      goto loop_exit;
    }
    pc = ip;
    sp = *stack_pos;
    fmem = (*stack_frame)->mem;
  }
loop_exit: ;
#endif
  // A bridge that left an error to its compiled caller stopped on its entry
  // frame; release it as the return to compiled code does (#1171)
  if(bridge_deferred && *stack_frame) {
    (*stack_frame)->jit_called = false;
    ReleaseStackFrame(*stack_frame);
    *stack_frame = nullptr;
  }

#ifdef _TIMING
  clock_t end = clock();
  std::wcout << L"---------------------------" << std::endl;
  std::wcout << L"Dispatch method='" << mthd_name << L"', time=" << (double)(end - start) / CLOCKS_PER_SEC << L" second(s)." << std::endl;
#endif
}

bool StackInterpreter::ProcessTrap(size_t* &op_stack, size_t* &stack_pos)
{
  if(TrapProcessor::RunTrap(program, (size_t*)(*stack_frame)->mem[0], op_stack, stack_pos, (*stack_frame))) {
    return true;
  }

  // A failing trap -- Runtime->Raise among them -- recovers under a ?-> handler
  // like any runtime error (#1247). It went straight to exit before.
  bool& recorded = TrapErrorRecorded();
  const bool had_record = recorded;
  recorded = false;
  if(HasTryHandler()) {
    return TryErrorRecovery(stack_pos, had_record ? RECOVERED_NONE : RECOVERED_OTHER,
                            had_record ? L"" : L"A runtime library call failed");
  }
  return false;
}

void StackInterpreter::StorLoclIntVar(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: STOR_LOCL_INT_VAR; index=" << instr->GetOperand() << std::endl;
#endif
  size_t* mem = (*stack_frame)->mem;
  mem[instr->GetOperand() + 1] = PopInt(op_stack, stack_pos);
}

void StackInterpreter::StorClsInstIntVar(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: STOR_CLS_INST_INT_VAR; index=" << instr->GetOperand() << std::endl;
#endif

  size_t* cls_inst_mem = (size_t*)op_stack[(*stack_pos) - 1];
  if(!cls_inst_mem) {
    if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory instance")) {
      return;
    }
    std::wcerr << L">>> Attempting to dereference a 'Nil' memory instance <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }
  size_t mem = op_stack[(*stack_pos) - 2];
  (*stack_pos) -= 2;
  cls_inst_mem[instr->GetOperand()] = mem;
  // Generational GC write barrier (skip for class static memory which has no GC header)
  if(instr->GetOperand2() != CLS) {
    MemoryManager::WriteBarrier(cls_inst_mem);
  }
}

void StackInterpreter::CopyLoclIntVar(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: COPY_LOCL_INT_VAR; index=" << instr->GetOperand() << std::endl;
#endif
  size_t* mem = (*stack_frame)->mem;
  mem[instr->GetOperand() + 1] = TopInt(op_stack, stack_pos);
}

void StackInterpreter::CopyClsInstIntVar(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: COPY_CLS_INST_INT_VAR; index=" << instr->GetOperand() << std::endl;
#endif

  size_t* cls_inst_mem = (size_t*)PopInt(op_stack, stack_pos);
  if(!cls_inst_mem) {
    if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory instance")) {
      return;
    }
    std::wcerr << L">>> Attempting to dereference a 'Nil' memory instance <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }
  cls_inst_mem[instr->GetOperand()] = TopInt(op_stack, stack_pos);
  // Generational GC write barrier (skip for class static memory which has no GC header)
  if(instr->GetOperand2() != CLS) {
    MemoryManager::WriteBarrier(cls_inst_mem);
  }
}

void StackInterpreter::Str2Int(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: S2I; call_pos=" << (*call_stack_pos) << std::endl;
#endif

  size_t* str_ptr = (size_t*)PopInt(op_stack, stack_pos);
  long base = (long)PopInt(op_stack, stack_pos);
  if(str_ptr) {
    PushInt((size_t)ParseIntText((wchar_t*)(str_ptr + 3), static_cast<int>(base)), op_stack, stack_pos);
  }
  else {
    if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory instance")) {
      return;
    }
    std::wcerr << L">>> Attempting to dereference a 'Nil' memory instance <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }
}

void StackInterpreter::Str2Float(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: S2F; call_pos=" << (*call_stack_pos) << std::endl;
#endif

  size_t* str_ptr = (size_t*)PopInt(op_stack, stack_pos);
  if(str_ptr) {
    const wchar_t* str = (wchar_t*)(str_ptr + 3);
    PushFloat(ParseFloatText(str), op_stack, stack_pos);
  }
  else {
    if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory instance")) {
      return;
    }
    std::wcerr << L">>> Attempting to dereference a 'Nil' memory instance <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }
}

void StackInterpreter::Int2Str(size_t* &op_stack, size_t* &stack_pos)
{
  size_t* str_ptr = (size_t*)PopInt(op_stack, stack_pos);
  if(str_ptr) {
    wchar_t* str = (wchar_t*)(str_ptr + 3);
    const size_t base = PopInt(op_stack, stack_pos);
    const INT64_VALUE value = (INT64_VALUE)PopInt(op_stack, stack_pos);

    std::wstring conv;
    std::wstringstream formatter;

    const std::wstring int_format = program->GetProperty(L"int:string:format");
    if(!int_format.empty()) {
      if(int_format == L"dec") {
        formatter << std::dec;
      }
      else if(int_format == L"oct") {
        formatter << std::oct;
      }
      else if(int_format == L"hex") {
        formatter << std::hex;
      }

      formatter << value;
      conv = formatter.str();
    }
    else {
      switch(base) {
      case 8:
        formatter << std::oct;
        break;

      case 10:
        formatter << std::dec;
        break;

      case 16:
        formatter << std::hex << L"0x";
        break;
      }

      formatter << value;
      conv = formatter.str();
    }

    // The buffer is the caller's Char[]: str_ptr[0] elements. The text is cut to it and
    // ended with a zero, which for text exactly as long as the buffer is the array's
    // spare element (common.h). The interpreter gave wcsncpy_s the element count as the
    // size, so a value exactly as long as its buffer ("-128" into Char->New[4]) ended
    // the process on Windows, and on POSIX it copied up to 32 characters whatever
    // the buffer held; the JIT's copy was already bounded. One rule for both now.
    const size_t capacity = str_ptr[0];
    StoreCharArrayText(str, conv.c_str(), conv.size() < capacity ? conv.size() : capacity);
  }
}

void StackInterpreter::Float2Str(size_t* &op_stack, size_t* &stack_pos)
{
  size_t* str_ptr = (size_t*)PopInt(op_stack, stack_pos);
  if(str_ptr) {
    wchar_t* str = (wchar_t*)(str_ptr + 3);
    const FLOAT_VALUE value = PopFloat(op_stack, stack_pos);

    std::wstringstream formatter;
    std::wstring conv;

		const std::wstring float_format = program->GetProperty(L"float:string:format");
		const std::wstring float_precision = program->GetProperty(L"float:string:precision");
		// not std::stoll, which threw on a value that was not a number (common.h)
		int precision = 0;
		const bool has_precision = ParseFloatPrecision(float_precision, precision);

    if(!float_format.empty() && has_precision) {
      if(float_format == L"fixed") {
        formatter << std::fixed;
      }
      else if(float_format == L"scientific") {
        formatter << std::scientific;
      }
      else if(float_format == L"hex") {
        formatter << std::hexfloat;
      }
      formatter << std::setprecision(precision);

      formatter << value;
      conv = formatter.str();
    }
    else if(!float_format.empty()) {
			if(float_format == L"fixed") {
				formatter << std::fixed;
			}
			else if(float_format == L"scientific") {
				formatter << std::scientific;
			}
			else if(float_format == L"hex") {
				formatter << std::hexfloat;
			}

			formatter << value;
			conv = formatter.str();
    }
    else if(has_precision) {
			formatter << std::setprecision(precision);

			formatter << value;
			conv = formatter.str();
    }
    else {
      conv = std::to_wstring(value);
    }

    // The buffer is the caller's Char->New[64]: str_ptr[0] elements. Fixed-point
    // text of a large value does not fit -- 1e60 is 61 digits and ".000000" --
    // and copying 64 characters into it left no room for the terminator:
    // MSVC's invalid-parameter handler ended the process with no message, and
    // POSIX left the string unterminated (#1173). Such a value is written in
    // scientific notation instead, and the copy always keeps the terminator.
    const size_t capacity = str_ptr[0];
    if(conv.size() >= capacity) {
      std::wstringstream scientific;
      scientific << std::scientific << value;
      conv = scientific.str();
    }
    // (a zero-length buffer takes the zero on its spare element: wcsncpy_s refused a size
    // of 0 and ended the process)
    const size_t max = conv.size() < capacity ? conv.size() : (capacity > 0 ? capacity - 1 : 0);
    StoreCharArrayText(str, conv.c_str(), max);
  }
}

void StackInterpreter::ShlInt(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: SHL_INT; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;
  const INT64_VALUE left = static_cast<INT64_VALUE>(op_stack[sp - 1]);
  const INT64_VALUE right = static_cast<INT64_VALUE>(op_stack[sp - 2]);
  op_stack[sp - 2] = objeck_int::Shl(left, right);
  *stack_pos = sp - 1;
}

void StackInterpreter::ShrInt(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: SHR_INT; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;
  const INT64_VALUE left = static_cast<INT64_VALUE>(op_stack[sp - 1]);
  const INT64_VALUE right = static_cast<INT64_VALUE>(op_stack[sp - 2]);
  op_stack[sp - 2] = objeck_int::Sar(left, right);
  *stack_pos = sp - 1;
}

void StackInterpreter::LoadLoclIntVar(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: LOAD_LOCL_INT_VAR; index=" << instr->GetOperand() << std::endl;
#endif
  size_t* mem = (*stack_frame)->mem;
  PushInt(mem[instr->GetOperand() + 1], op_stack, stack_pos);
}

void StackInterpreter::LoadClsInstIntVar(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: LOAD_CLS_INST_INT_VAR; index=" << instr->GetOperand() << std::endl;
#endif
  size_t* cls_inst_mem = (size_t*)op_stack[(*stack_pos) - 1];
  if(!cls_inst_mem) {
    if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory instance")) {
      return;
    }
    std::wcerr << L">>> Attempting to dereference a 'Nil' memory instance <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }
  op_stack[(*stack_pos) - 1] = cls_inst_mem[instr->GetOperand()];
}

void StackInterpreter::AndInt(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: AND; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;
  const INT64_VALUE left = static_cast<INT64_VALUE>(op_stack[sp - 1]);
  const INT64_VALUE right = static_cast<INT64_VALUE>(op_stack[sp - 2]);
  op_stack[sp - 2] = left && right;
  *stack_pos = sp - 1;
}

void StackInterpreter::OrInt(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: OR; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;
  const INT64_VALUE left = static_cast<INT64_VALUE>(op_stack[sp - 1]);
  const INT64_VALUE right = static_cast<INT64_VALUE>(op_stack[sp - 2]);
  op_stack[sp - 2] = left || right;
  *stack_pos = sp - 1;
}

void StackInterpreter::AddInt(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: ADD; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;  // Cache stack position locally
  const INT64_VALUE left = static_cast<INT64_VALUE>(op_stack[sp - 1]);
  const INT64_VALUE right = static_cast<INT64_VALUE>(op_stack[sp - 2]);
  op_stack[sp - 2] = objeck_int::Add(left, right);
  *stack_pos = sp - 1;
}

void StackInterpreter::AddFloat(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: ADD; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;  // Cache stack position locally
  const FLOAT_VALUE left_double = *reinterpret_cast<FLOAT_VALUE*>(&op_stack[sp - 1]);
  const FLOAT_VALUE right_double = *reinterpret_cast<FLOAT_VALUE*>(&op_stack[sp - 2]);
  *reinterpret_cast<FLOAT_VALUE*>(&op_stack[sp - 2]) = left_double + right_double;
  *stack_pos = sp - 1;
}

void StackInterpreter::SubInt(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: SUB; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;  // Cache stack position locally
  const INT64_VALUE left = static_cast<INT64_VALUE>(op_stack[sp - 1]);
  const INT64_VALUE right = static_cast<INT64_VALUE>(op_stack[sp - 2]);
  op_stack[sp - 2] = objeck_int::Sub(left, right);
  *stack_pos = sp - 1;
}

void StackInterpreter::SubFloat(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: SUB; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;  // Cache stack position locally
  const FLOAT_VALUE left_double = *reinterpret_cast<FLOAT_VALUE*>(&op_stack[sp - 1]);
  const FLOAT_VALUE right_double = *reinterpret_cast<FLOAT_VALUE*>(&op_stack[sp - 2]);
  *reinterpret_cast<FLOAT_VALUE*>(&op_stack[sp - 2]) = left_double - right_double;
  *stack_pos = sp - 1;
}

void StackInterpreter::MulInt(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: MUL; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;  // Cache stack position locally
  const INT64_VALUE left = static_cast<INT64_VALUE>(op_stack[sp - 1]);
  const INT64_VALUE right = static_cast<INT64_VALUE>(op_stack[sp - 2]);
  op_stack[sp - 2] = objeck_int::Mul(left, right);
  *stack_pos = sp - 1;
}

void StackInterpreter::DivInt(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: DIV; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;  // Cache stack position locally
  const INT64_VALUE left = static_cast<INT64_VALUE>(op_stack[sp - 1]);
  const INT64_VALUE right = static_cast<INT64_VALUE>(op_stack[sp - 2]);
  if(right == 0) [[unlikely]] {
    if(TryErrorRecovery(stack_pos, RECOVERED_DIVIDE_BY_ZERO, OBJECK_DIVIDE_BY_ZERO_MESSAGE)) {
      return;
    }
    std::wcerr << OBJECK_DIVIDE_BY_ZERO_MESSAGE << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }
  // MIN / -1 wraps to MIN instead of faulting (shared/int_ops.h)
  op_stack[sp - 2] = objeck_int::Div(left, right);
  *stack_pos = sp - 1;
}

void StackInterpreter::MulFloat(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: MUL; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;  // Cache stack position locally
  const FLOAT_VALUE left_double = *reinterpret_cast<FLOAT_VALUE*>(&op_stack[sp - 1]);
  const FLOAT_VALUE right_double = *reinterpret_cast<FLOAT_VALUE*>(&op_stack[sp - 2]);
  *reinterpret_cast<FLOAT_VALUE*>(&op_stack[sp - 2]) = left_double * right_double;
  *stack_pos = sp - 1;
}

void StackInterpreter::DivFloat(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: DIV; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;  // Cache stack position locally
  const FLOAT_VALUE left_double = *reinterpret_cast<FLOAT_VALUE*>(&op_stack[sp - 1]);
  const FLOAT_VALUE right_double = *reinterpret_cast<FLOAT_VALUE*>(&op_stack[sp - 2]);
  if(right_double == 0.0) [[unlikely]] {
    if(TryErrorRecovery(stack_pos, RECOVERED_DIVIDE_BY_ZERO, OBJECK_DIVIDE_BY_ZERO_MESSAGE)) {
      return;
    }
    std::wcerr << OBJECK_DIVIDE_BY_ZERO_MESSAGE << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }
  *reinterpret_cast<FLOAT_VALUE*>(&op_stack[sp - 2]) = left_double / right_double;
  *stack_pos = sp - 1;
}

void StackInterpreter::ModInt(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: MOD; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;  // Cache stack position locally
  const INT64_VALUE left = static_cast<INT64_VALUE>(op_stack[sp - 1]);
  const INT64_VALUE right = static_cast<INT64_VALUE>(op_stack[sp - 2]);
  // modulus by zero raises the same hardware fault division does; without
  // this guard it died silently instead of trapping like DivInt
  if(right == 0) [[unlikely]] {
    if(TryErrorRecovery(stack_pos, RECOVERED_DIVIDE_BY_ZERO, OBJECK_DIVIDE_BY_ZERO_MESSAGE)) {
      return;
    }
    std::wcerr << OBJECK_DIVIDE_BY_ZERO_MESSAGE << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }
  // MIN % -1 is 0 instead of faulting (shared/int_ops.h)
  op_stack[sp - 2] = objeck_int::Mod(left, right);
  *stack_pos = sp - 1;
}

void StackInterpreter::BitAndInt(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: BIT_AND; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;  // Cache stack position locally
  const INT64_VALUE left = static_cast<INT64_VALUE>(op_stack[sp - 1]);
  const INT64_VALUE right = static_cast<INT64_VALUE>(op_stack[sp - 2]);
  op_stack[sp - 2] = left & right;
  *stack_pos = sp - 1;
}

void StackInterpreter::BitOrInt(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: BIT_OR; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;  // Cache stack position locally
  const INT64_VALUE left = static_cast<INT64_VALUE>(op_stack[sp - 1]);
  const INT64_VALUE right = static_cast<INT64_VALUE>(op_stack[sp - 2]);
  op_stack[sp - 2] = left | right;
  *stack_pos = sp - 1;
}

void StackInterpreter::BitNotInt(size_t*& op_stack, size_t*& stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: BIT_NOT; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;  // Cache stack position locally
  const INT64_VALUE left = static_cast<INT64_VALUE>(op_stack[sp - 1]);
  op_stack[sp - 1] = ~left;
}

void StackInterpreter::BitXorInt(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: BIT_XOR; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;  // Cache stack position locally
  const INT64_VALUE left = static_cast<INT64_VALUE>(op_stack[sp - 1]);
  const INT64_VALUE right = static_cast<INT64_VALUE>(op_stack[sp - 2]);
  op_stack[sp - 2] = left ^ right;
  *stack_pos = sp - 1;
}

void StackInterpreter::LesEqlInt(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: LES_EQL; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;  // Cache stack position locally
  const INT64_VALUE left = static_cast<INT64_VALUE>(op_stack[sp - 1]);
  const INT64_VALUE right = static_cast<INT64_VALUE>(op_stack[sp - 2]);
  op_stack[sp - 2] = left <= right;
  *stack_pos = sp - 1;
}

void StackInterpreter::GtrEqlInt(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: GTR_EQL; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;  // Cache stack position locally
  const INT64_VALUE left = static_cast<INT64_VALUE>(op_stack[sp - 1]);
  const INT64_VALUE right = static_cast<INT64_VALUE>(op_stack[sp - 2]);
  op_stack[sp - 2] = left >= right;
  *stack_pos = sp - 1;
}

void StackInterpreter::LesEqlFloat(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: LES_EQL; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;  // Cache stack position locally
  const FLOAT_VALUE left_double = *reinterpret_cast<FLOAT_VALUE*>(&op_stack[sp - 1]);
  const FLOAT_VALUE right_double = *reinterpret_cast<FLOAT_VALUE*>(&op_stack[sp - 2]);
  op_stack[sp - 2] = left_double <= right_double;
  *stack_pos = sp - 1;
}

void StackInterpreter::GtrEqlFloat(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: GTR_EQL; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;  // Cache stack position locally
  const FLOAT_VALUE left_double = *reinterpret_cast<FLOAT_VALUE*>(&op_stack[sp - 1]);
  const FLOAT_VALUE right_double = *reinterpret_cast<FLOAT_VALUE*>(&op_stack[sp - 2]);
  op_stack[sp - 2] = left_double >= right_double;
  *stack_pos = sp - 1;
}

void StackInterpreter::EqlInt(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: EQL; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;  // Cache stack position locally
  const INT64_VALUE left = static_cast<INT64_VALUE>(op_stack[sp - 1]);
  const INT64_VALUE right = static_cast<INT64_VALUE>(op_stack[sp - 2]);
  op_stack[sp - 2] = left == right;
  *stack_pos = sp - 1;
}

void StackInterpreter::NeqlInt(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: NEQL; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;  // Cache stack position locally
  const INT64_VALUE left = static_cast<INT64_VALUE>(op_stack[sp - 1]);
  const INT64_VALUE right = static_cast<INT64_VALUE>(op_stack[sp - 2]);
  op_stack[sp - 2] = left != right;
  *stack_pos = sp - 1;
}

void StackInterpreter::LesInt(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: LES; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;  // Cache stack position locally
  const INT64_VALUE left = static_cast<INT64_VALUE>(op_stack[sp - 1]);
  const INT64_VALUE right = static_cast<INT64_VALUE>(op_stack[sp - 2]);
  op_stack[sp - 2] = left < right;
  *stack_pos = sp - 1;
}

void StackInterpreter::GtrInt(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: GTR; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;  // Cache stack position locally
  const INT64_VALUE left = static_cast<INT64_VALUE>(op_stack[sp - 1]);
  const INT64_VALUE right = static_cast<INT64_VALUE>(op_stack[sp - 2]);
  op_stack[sp - 2] = left > right;
  *stack_pos = sp - 1;
}

void StackInterpreter::EqlFloat(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: EQL; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;  // Cache stack position locally
  const FLOAT_VALUE left_double = *reinterpret_cast<FLOAT_VALUE*>(&op_stack[sp - 1]);
  const FLOAT_VALUE right_double = *reinterpret_cast<FLOAT_VALUE*>(&op_stack[sp - 2]);
  op_stack[sp - 2] = left_double == right_double;
  *stack_pos = sp - 1;
}

void StackInterpreter::NeqlFloat(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: NEQL; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;  // Cache stack position locally
  const FLOAT_VALUE left_double = *reinterpret_cast<FLOAT_VALUE*>(&op_stack[sp - 1]);
  const FLOAT_VALUE right_double = *reinterpret_cast<FLOAT_VALUE*>(&op_stack[sp - 2]);
  op_stack[sp - 2] = left_double != right_double;
  *stack_pos = sp - 1;
}

void StackInterpreter::LesFloat(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: LES; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;  // Cache stack position locally
  const FLOAT_VALUE left_double = *reinterpret_cast<FLOAT_VALUE*>(&op_stack[sp - 1]);
  const FLOAT_VALUE right_double = *reinterpret_cast<FLOAT_VALUE*>(&op_stack[sp - 2]);
  op_stack[sp - 2] = left_double < right_double;
  *stack_pos = sp - 1;
}

void StackInterpreter::GtrFloat(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: GTR_FLOAT; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const size_t sp = *stack_pos;  // Cache stack position locally
  const FLOAT_VALUE left_double = *reinterpret_cast<FLOAT_VALUE*>(&op_stack[sp - 1]);
  const FLOAT_VALUE right_double = *reinterpret_cast<FLOAT_VALUE*>(&op_stack[sp - 2]);
  op_stack[sp - 2] = left_double > right_double;
  *stack_pos = sp - 1;
}

void StackInterpreter::LoadArySize(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: LOAD_ARY_SIZE; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  size_t* array = (size_t*)PopInt(op_stack, stack_pos);
  if(!array) {
    if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory instance")) {
      return;
    }
    std::wcerr << L">>> Attempting to dereference a 'Nil' memory instance <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }
  PushInt(array[2], op_stack, stack_pos);
}

void StackInterpreter::CpyByteAry(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: CPY_BYTE_ARY; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const INT64_VALUE length = (INT64_VALUE)PopInt(op_stack, stack_pos);
  const INT64_VALUE src_offset = (INT64_VALUE)PopInt(op_stack, stack_pos);
  size_t* src_array = (size_t*)PopInt(op_stack, stack_pos);
  const INT64_VALUE dest_offset = (INT64_VALUE)PopInt(op_stack, stack_pos);
  size_t* dest_array = (size_t*)PopInt(op_stack, stack_pos);

  if(!src_array || !dest_array) {
    if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory instance")) {
      return;
    }
    std::wcerr << L">>> Attempting to dereference a 'Nil' memory instance <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }

  const INT64_VALUE src_array_len = (INT64_VALUE)src_array[2];
  const INT64_VALUE dest_array_len = (INT64_VALUE)dest_array[2];
  if(length > 0 && src_offset >= 0 && dest_offset >= 0 && length <= src_array_len - src_offset && length <= dest_array_len - dest_offset) {
    const char* src_array_ptr = (char*)(src_array + 3);
    char* dest_array_ptr = (char*)(dest_array + 3);
    if(src_array_ptr == dest_array_ptr) {
      memmove(dest_array_ptr + dest_offset, src_array_ptr + src_offset, length);
    }
    else {
      memcpy(dest_array_ptr + dest_offset, src_array_ptr + src_offset, length);
    }
    PushInt(1, op_stack, stack_pos);
  }
  else {
    PushInt(0, op_stack, stack_pos);
  }
}

void StackInterpreter::CpyCharAry(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: CPY_CHAR_ARY; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const INT64_VALUE length = (INT64_VALUE)PopInt(op_stack, stack_pos);
  const INT64_VALUE src_offset = (INT64_VALUE)PopInt(op_stack, stack_pos);
  size_t* src_array = (size_t*)PopInt(op_stack, stack_pos);
  const INT64_VALUE dest_offset = (INT64_VALUE)PopInt(op_stack, stack_pos);
  size_t* dest_array = (size_t*)PopInt(op_stack, stack_pos);

  if(!src_array || !dest_array) {
    if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory instance")) {
      return;
    }
    std::wcerr << L">>> Attempting to dereference a 'Nil' memory instance <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }

  const INT64_VALUE src_array_len = (INT64_VALUE)src_array[2];
  const INT64_VALUE dest_array_len = (INT64_VALUE)dest_array[2];
  if(length > 0 && src_offset >= 0 && dest_offset >= 0 && length <= src_array_len - src_offset && length <= dest_array_len - dest_offset) {
    wchar_t* src_array_ptr = (wchar_t*)(src_array + 3);
    wchar_t* dest_array_ptr = (wchar_t*)(dest_array + 3);
    if(src_array_ptr == dest_array_ptr) {
      memmove(dest_array_ptr + dest_offset, src_array_ptr + src_offset, length * sizeof(wchar_t));
    }
    else {
      memcpy(dest_array_ptr + dest_offset, src_array_ptr + src_offset, length * sizeof(wchar_t));
    }
    PushInt(1, op_stack, stack_pos);
  }
  else {
    PushInt(0, op_stack, stack_pos);
  }
}

void StackInterpreter::CpyIntAry(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: CPY_INT_ARY; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const INT64_VALUE length = (INT64_VALUE)PopInt(op_stack, stack_pos);
  const INT64_VALUE src_offset = (INT64_VALUE)PopInt(op_stack, stack_pos);
  size_t* src_array = (size_t*)PopInt(op_stack, stack_pos);
  const INT64_VALUE dest_offset = (INT64_VALUE)PopInt(op_stack, stack_pos);
  size_t* dest_array = (size_t*)PopInt(op_stack, stack_pos);

  if(!src_array || !dest_array) {
    if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory instance")) {
      return;
    }
    std::wcerr << L">>> Attempting to dereference a 'Nil' memory instance <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }

  const INT64_VALUE src_array_len = (INT64_VALUE)src_array[0];
  const INT64_VALUE dest_array_len = (INT64_VALUE)dest_array[0];
  if(length > 0 && src_offset >= 0 && dest_offset >= 0 && length <= src_array_len - src_offset && length <= dest_array_len - dest_offset) {
    size_t* src_array_ptr = src_array + 3;
    size_t* dest_array_ptr = dest_array + 3;
    if(src_array_ptr == dest_array_ptr) {
      memmove(dest_array_ptr + dest_offset, src_array_ptr + src_offset, length * sizeof(size_t));
    }
    else {
      memcpy(dest_array_ptr + dest_offset, src_array_ptr + src_offset, length * sizeof(size_t));
    }
    // Generational GC write barrier: an Int[] can hold object references (object
    // arrays are int arrays of pointers), so a bulk copy can deposit young refs into
    // an old destination array invisibly to a minor GC. Record the destination.
    MemoryManager::WriteBarrier(dest_array);
    PushInt(1, op_stack, stack_pos);
  }
  else {
    PushInt(0, op_stack, stack_pos);
  }
}

void StackInterpreter::CpyFloatAry(size_t*& op_stack, size_t*& stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: CPY_FLOAT_ARY; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  const INT64_VALUE length = (INT64_VALUE)PopInt(op_stack, stack_pos);
  const INT64_VALUE src_offset = (INT64_VALUE)PopInt(op_stack, stack_pos);
  size_t* src_array = (size_t*)PopInt(op_stack, stack_pos);
  const INT64_VALUE dest_offset = (INT64_VALUE)PopInt(op_stack, stack_pos);
  size_t* dest_array = (size_t*)PopInt(op_stack, stack_pos);

  if(!src_array || !dest_array) {
    if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory instance")) {
      return;
    }
    std::wcerr << L">>> Attempting to dereference a 'Nil' memory instance <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }

  const INT64_VALUE src_array_len = (INT64_VALUE)src_array[0];
  const INT64_VALUE dest_array_len = (INT64_VALUE)dest_array[0];
  if(length > 0 && src_offset >= 0 && dest_offset >= 0 && length <= src_array_len - src_offset && length <= dest_array_len - dest_offset) {
    size_t* src_array_ptr = src_array + 3;
    size_t* dest_array_ptr = dest_array + 3;
    if(src_array_ptr == dest_array_ptr) {
      memmove(dest_array_ptr + dest_offset, src_array_ptr + src_offset, length * sizeof(FLOAT_VALUE));
    }
    else {
      memcpy(dest_array_ptr + dest_offset, src_array_ptr + src_offset, length * sizeof(FLOAT_VALUE));
    }
    PushInt(1, op_stack, stack_pos);
  }
  else {
    PushInt(0, op_stack, stack_pos);
  }
}

// A Nil array handed to one of the four clears below: the same runtime error as
// any other use of Nil. They read the array's length with no check, so clearing a
// Nil array ended the VM with a segmentation fault instead.
void StackInterpreter::NilArrayCleared(size_t* &stack_pos)
{
  if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory instance")) {
    return;
  }
  std::wcerr << L">>> Attempting to dereference a 'Nil' memory instance <<<" << std::endl;
  StackErrorUnwind();
#ifdef _NO_HALT
  halt = true;
#else
  VmExit(1);
#endif
}

void StackInterpreter::ZeroByteAry(size_t*& op_stack, size_t*& stack_pos)
{
  size_t* array_ptr = (size_t*)PopInt(op_stack, stack_pos);
  if(!array_ptr) {
    NilArrayCleared(stack_pos);
    return;
  }
  const size_t array_len = array_ptr[0];
  char* buffer = (char*)(array_ptr + 3);
  memset(buffer, 0, array_len * sizeof(char));
}

void StackInterpreter::ZeroCharAry(size_t*& op_stack, size_t*& stack_pos)
{
  size_t* array_ptr = (size_t*)PopInt(op_stack, stack_pos);
  if(!array_ptr) {
    NilArrayCleared(stack_pos);
    return;
  }
  const size_t array_len = array_ptr[0];
  wchar_t* buffer = (wchar_t*)(array_ptr + 3);
  memset(buffer, 0, array_len * sizeof(wchar_t));
}

void StackInterpreter::ZeroIntAry(size_t*& op_stack, size_t*& stack_pos)
{
  size_t* array_ptr = (size_t*)PopInt(op_stack, stack_pos);
  if(!array_ptr) {
    NilArrayCleared(stack_pos);
    return;
  }
  const size_t array_len = array_ptr[0];
  size_t* buffer = (size_t*)(array_ptr + 3);
  memset(buffer, 0, array_len * sizeof(size_t));
}

void StackInterpreter::ZeroFloatAry(size_t*& op_stack, size_t*& stack_pos)
{
  size_t* array_ptr = (size_t*)PopInt(op_stack, stack_pos);
  if(!array_ptr) {
    NilArrayCleared(stack_pos);
    return;
  }
  const size_t array_len = array_ptr[0];
  FLOAT_VALUE* buffer = (FLOAT_VALUE*)(array_ptr + 3);
  memset(buffer, 0, array_len * sizeof(FLOAT_VALUE));
}

void StackInterpreter::ObjTypeOf(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos)
{
  // Nil is of no type: the test is false. It used to end the program here
  // (">>> TypeOf(..) check on Nil value <<<") while the JIT's callback for the
  // same instruction answered false, so what 'x->TypeOf(T)' did with a Nil x
  // depended on whether the method had been compiled yet.
  size_t* mem = (size_t*)PopInt(op_stack, stack_pos);
  if(mem && MemoryManager::ValidObjectCast(mem, instr->GetOperand(), program->GetHierarchy(), program->GetInterfaces(),
                                           program->GetInstructionTypes(instr, (size_t*)(*stack_frame)->mem[0], (*stack_frame)->method->GetClass()))) {
    PushInt(1, op_stack, stack_pos);
  }
  else {
    PushInt(0, op_stack, stack_pos);
  }
}

void StackInterpreter::ObjInstCast(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos)
{
  size_t* mem = (size_t*)PopInt(op_stack, stack_pos);
  // (the type the cast names beside the class, 'Cell<Cat>': an instance made as a
  // Cell<Dog> is not one)
  const uint32_t want = mem ? program->GetInstructionTypes(instr, (size_t*)(*stack_frame)->mem[0], (*stack_frame)->method->GetClass()) : 0;
  const size_t result = (size_t)MemoryManager::ValidObjectCast(mem, instr->GetOperand(), program->GetHierarchy(), program->GetInterfaces(), want);
#ifdef _DEBUG
  std::wcout << L"stack oper: OBJ_INST_CAST: from=" << mem << L", to=" << instr->GetOperand() << std::endl;
#endif
  if(!result && mem) {
    // the target class id comes from the instruction, which nothing validates
    const std::wstring cast_name = program->FormatTypes(want, instr->GetOperand());
    const std::wstring from_name = program->FormatInstanceType(mem, MemoryManager::GetClass((size_t*)mem));
    // Recoverable like the other runtime errors: a?->b() yields Nil rather than
    // ending the program (#900).
    if(TryErrorRecovery(stack_pos, RECOVERED_INVALID_CAST, std::wstring(L"Invalid object cast: '") + from_name + L"' to '" + cast_name + L"'")) {
      return;
    }

    std::wcerr << L">>> Invalid object cast: '" << from_name << L"' to '" << cast_name << L"' <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }
  PushInt(result, op_stack, stack_pos);
}

void StackInterpreter::AsyncMthdCall([[maybe_unused]] size_t* &op_stack, size_t* &stack_pos)
{
  size_t* instance = (size_t*)(*stack_frame)->mem[0];
  size_t* param = (size_t*)(*stack_frame)->mem[1];

  StackClass* impl_class = MemoryManager::GetClass(instance);
  if(!impl_class) {
    if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory element")) {
      return;
    }
    std::wcerr << L">>> Attempting to dereference a 'Nil' memory element <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }

  std::wstring method_name = impl_class->GetName() + L":Run:o.System.Base,";
  StackMethod* called = impl_class->GetMethod(method_name);
  for(StackClass* parent = impl_class->GetParent(); !called && parent; parent = parent->GetParent()) {
    method_name = parent->GetName() + L":Run:o.System.Base,";
    called = parent->GetMethod(method_name);
  }
  // no Run(Base) anywhere up the hierarchy: the walk used to step off the root
  // and dereference nullptr. System.Concurrency.Thread declares Run(Base)
  // (lang.obs), so the walk stops there for any Thread subclass; only an
  // instance outside that hierarchy -- a corrupt .obe -- gets here. So does a walk
  // that ends at that declaration, which has no body: running it read past its
  // (empty) instructions.
  if(!called || called->GetInstructionCount() < 1 || called->GetParamCount() != 1 || called->GetReturn() != NIL_TYPE) {
    const std::wstring message = L"Invalid thread class: no Run method in '" +
      MemoryManager::GetClass(instance)->GetName() + L"'";
    if(TryErrorRecovery(stack_pos, RECOVERED_OTHER, message)) {
      return;
    }
    std::wcerr << L">>> " << message << L" <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }

#ifdef _DEBUG
  assert(called);
  std::wcout << L"=== ASYNC_MTHD_CALL: id=" << called->GetClass()->GetId() << L","
        << called->GetId() << L"; name='" << called->GetName()
        << L"'; param=" << param << L" ===" << std::endl;
#endif

  // create and execute the new thread
  // make sure that calls to the model are synced.  Are find method synced?
  ProcessAsyncMethodCall(called, param);
}

void StackInterpreter::ThreadJoin([[maybe_unused]] size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: THREAD_JOIN; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  size_t* instance = (size_t*)(*stack_frame)->mem[0];
  if(!instance) {
    if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory instance")) {
      return;
    }
    std::wcerr << L">>> Attempting to dereference a 'Nil' memory instance <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }

  // The handle is read BEFORE parking. Between BeginBlocking and the read this
  // thread counts as parked, so another thread's collection can run to completion:
  // it promotes this Thread object out of the nursery and fixes up the frame's self
  // slot, but not the C++ local 'instance' taken above, which then points into the
  // recycled nursery. Reading instance[0] there returned whatever reused that memory
  // -- once on macOS CI a handle of 0x4, and pthread_join answered ESRCH (#874). The
  // handle value itself never moves, so reading it first is enough.
  JoinedThreadFault().clear();
#ifdef _WIN32
  // Taken out of the Thread object before the wait, in one step with its key
  // (TakeThreadHandle). This path used to leave the handle in the object while
  // it waited and clear the slot afterwards, whatever it then held: a Thread
  // started again in the meantime had its new handle wiped, and the next Join
  // returned at once without waiting for that thread or reporting its fault.
  size_t fault_key = 0;
  HANDLE vm_thread = (HANDLE)TakeThreadHandle(instance, fault_key);
  if(HandleTable::TakeBad()) {
    InvalidHandle(stack_pos);
    return;
  }
  if(!vm_thread) {
    // already joined, or being joined: that Join took the handle
    return;
  }

  // Joining blocks in a syscall — count this thread as parked so a collection on
  // another thread doesn't wait forever for it to reach a safepoint.
  MemoryManager::BeginBlocking();
  const DWORD wait_result = WaitForSingleObject(vm_thread, INFINITE);
  if(wait_result != WAIT_OBJECT_0) {
    // captured before EndBlocking so nothing can overwrite it (#874)
    const DWORD last_error = GetLastError();
    MemoryManager::EndBlocking();
    std::wcerr << L">>> Unable to join thread! <<<" << std::endl;
    std::wcerr << L"  wait result=" << wait_result << L", GetLastError=" << last_error
               << L", handle=0x" << std::hex << (size_t)vm_thread << L", thread object=0x" << (size_t)instance
               << std::dec << std::endl;
#ifdef _NO_HALT
    return;
#else
    VmExit(1);
#endif
  }
#else
  void* status;
  // taken out of the Thread object now, while 'instance' is the live object and
  // in one step with its key (TakeThreadHandle): a second Join finds the slot
  // empty instead of joining a thread that no longer exists
  size_t fault_key = 0;
  pthread_t vm_thread = (pthread_t)TakeThreadHandle(instance, fault_key);
  if(HandleTable::TakeBad()) {
    InvalidHandle(stack_pos);
    return;
  }
  if(!vm_thread) {
    // already joined, or being joined: that Join took the handle
    return;
  }

  // see the note above: the handle is read before this thread parks
  MemoryManager::BeginBlocking();
  const int join_result = pthread_join(vm_thread, &status);
  if(join_result) {
    MemoryManager::EndBlocking();
    // the return code is the diagnosis: ESRCH (not a live thread), EINVAL (not
    // joinable, or already joined), EDEADLK (joining itself) (#874)
    std::wcerr << L">>> Unable to join thread! <<<" << std::endl;
    std::wcerr << L"  pthread_join=" << join_result << L" (" << strerror(join_result) << L"), handle=0x"
               << std::hex << (size_t)vm_thread << L", thread object=0x" << (size_t)instance << std::dec << std::endl;
#ifdef _NO_HALT
    return;
#else
    VmExit(1);
#endif
  }
  TakeThreadFault(fault_key, (size_t)status == THREAD_FAULT_EXIT);
#ifdef OBJECK_VM_THREAD_STACKS
  // the stack the VM allocated for it (ProcessAsyncMethodCall)
  ThreadStacks::Release(vm_thread);
#endif
#endif
  MemoryManager::EndBlocking();

#ifdef _WIN32
  DWORD exit_code = 0;
  GetExitCodeThread(vm_thread, &exit_code);
  TakeThreadFault(fault_key, exit_code == THREAD_FAULT_EXIT);
  // The thread has finished and been joined. Close its handle, which nothing did: each
  // thread a program started kept a kernel object for the life of the process. The
  // Thread object is not touched again: its slot was emptied before the wait, and may
  // hold the handle of a thread started since.
  CloseHandle(vm_thread);
#endif
}

void StackInterpreter::ThreadMutex([[maybe_unused]] size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: THREAD_MUTEX; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  size_t* instance = (size_t*)(*stack_frame)->mem[0];
  if(!instance) {
    if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory instance")) {
      return;
    }
    std::wcerr << L">>> Attempting to dereference a 'Nil' memory instance <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }
  ThreadMutexCreate(instance);
}

void StackInterpreter::CriticalStart(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: CRITICAL_START; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  size_t* instance = (size_t*)PopInt(op_stack, stack_pos);
  if(!instance) {
    if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory instance")) {
      return;
    }
    std::wcerr << L">>> Attempting to dereference a 'Nil' memory instance <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }
  ThreadMutexLock(instance);
  if(HandleTable::TakeBad()) {
    InvalidHandle(stack_pos);
  }
}

void StackInterpreter::CriticalEnd(size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: CRITICAL_END; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  size_t* instance = (size_t*)PopInt(op_stack, stack_pos);
  if(!instance) {
    if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory instance")) {
      return;
    }
    std::wcerr << L">>> Attempting to dereference a 'Nil' memory instance <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }
  ThreadMutexUnlock(instance);
  if(HandleTable::TakeBad()) {
    InvalidHandle(stack_pos);
  }
}

/********************************
 * Processes a load function variable instruction.
 ********************************/
void StackInterpreter::ProcessLoadFunctionVar(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: LOAD_FUNC_VAR; index=" << instr->GetOperand()
        << L"; local=" << ((instr->GetOperand2() == LOCL) ? L"true" : L"false") << std::endl;
#endif
  if(instr->GetOperand2() == LOCL) {
    size_t* mem = (*stack_frame)->mem;
    PushInt(mem[instr->GetOperand() + 2], op_stack, stack_pos);
    PushInt(mem[instr->GetOperand() + 1], op_stack, stack_pos);
  }
  else {
    size_t* cls_inst_mem = (size_t*)PopInt(op_stack, stack_pos);
    if(!cls_inst_mem) {
      if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory instance")) {
        return;
      }
      std::wcerr << L">>> Attempting to dereference a 'Nil' memory instance <<<" << std::endl;
      StackErrorUnwind();
#ifdef _NO_HALT
      halt = true;
      return;
#else
      VmExit(1);
#endif
    }
    PushInt(cls_inst_mem[instr->GetOperand() + 1], op_stack, stack_pos);
    PushInt(cls_inst_mem[instr->GetOperand()], op_stack, stack_pos);
  }
}

/********************************
 * Processes a load float variable instruction.
 ********************************/
void StackInterpreter::ProcessLoadFloat(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: LOAD_FLOAT_VAR; index=" << instr->GetOperand()
        << L"; local=" << ((instr->GetOperand2() == LOCL) ? L"true" : L"false") << std::endl;
#endif
  FLOAT_VALUE value;
  if(instr->GetOperand2() == LOCL) {
    size_t* mem = (*stack_frame)->mem;
    value = *((FLOAT_VALUE*)(&mem[instr->GetOperand() + 1]));

  } else {
    size_t* cls_inst_mem = (size_t*)PopInt(op_stack, stack_pos);
    if(!cls_inst_mem) {
      if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory instance")) {
        return;
      }
      std::wcerr << L">>> Attempting to dereference a 'Nil' memory instance <<<" << std::endl;
      StackErrorUnwind();
#ifdef _NO_HALT
      halt = true;
      return;
#else
      VmExit(1);
#endif
    }
    value = *((FLOAT_VALUE*)(&cls_inst_mem[instr->GetOperand()]));
  }
  PushFloat(value, op_stack, stack_pos);
}

/********************************
 * Processes a store function variable instruction.
 ********************************/
void StackInterpreter::ProcessStoreFunctionVar(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: STOR_FUNC_VAR; index=" << instr->GetOperand()
        << L"; local=" << ((instr->GetOperand2() == LOCL) ? L"true" : L"false") << std::endl;
#endif
  if(instr->GetOperand2() == LOCL) {
    size_t* mem = (*stack_frame)->mem;
    mem[instr->GetOperand() + 1] = PopInt(op_stack, stack_pos);
    mem[instr->GetOperand() + 2] = PopInt(op_stack, stack_pos);
  }
  else {
    size_t* cls_inst_mem = (size_t*)PopInt(op_stack, stack_pos);
    if(!cls_inst_mem) {
      if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory instance")) {
        return;
      }
      std::wcerr << L">>> Attempting to dereference a 'Nil' memory instance <<<" << std::endl;
      StackErrorUnwind();
#ifdef _NO_HALT
      halt = true;
      return;
#else
      VmExit(1);
#endif
    }
    cls_inst_mem[instr->GetOperand()] = PopInt(op_stack, stack_pos);
    cls_inst_mem[instr->GetOperand() + 1] = PopInt(op_stack, stack_pos);
    // Generational GC write barrier (skip for class static memory which has no GC header)
    if(instr->GetOperand2() != CLS) {
      MemoryManager::WriteBarrier(cls_inst_mem);
    }
  }
}

/********************************
 * Processes a store float
 * variable instruction.
 ********************************/
void StackInterpreter::ProcessStoreFloat(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: STOR_FLOAT_VAR; index=" << instr->GetOperand()
        << L"; local=" << ((instr->GetOperand2() == LOCL) ? L"true" : L"false") << std::endl;
#endif
  if(instr->GetOperand2() == LOCL) {
    const FLOAT_VALUE value = PopFloat(op_stack, stack_pos);
    size_t* mem = (*stack_frame)->mem;
    *((FLOAT_VALUE*)(&mem[instr->GetOperand() + 1])) = value;
  }
  else {
    size_t* cls_inst_mem = (size_t*)PopInt(op_stack, stack_pos);
    if(!cls_inst_mem) {
      if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory instance")) {
        return;
      }
      std::wcerr << L">>> Attempting to dereference a 'Nil' memory instance <<<" << std::endl;
      StackErrorUnwind();
#ifdef _NO_HALT
      halt = true;
      return;
#else
      VmExit(1);
#endif
    }
    const FLOAT_VALUE value = PopFloat(op_stack, stack_pos);
    *((FLOAT_VALUE*)(&cls_inst_mem[instr->GetOperand()])) = value;
  }
}

/********************************
 * Processes a copy float
 * variable instruction.
 ********************************/
void StackInterpreter::ProcessCopyFloat(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: COPY_FLOAT_VAR; index=" << instr->GetOperand()
        << L"; local=" << ((instr->GetOperand2() == LOCL) ? L"true" : L"false") << std::endl;
#endif
  if(instr->GetOperand2() == LOCL) {
    FLOAT_VALUE value = TopFloat(op_stack, stack_pos);
    size_t* mem = (*stack_frame)->mem;
    *((FLOAT_VALUE*)(&mem[instr->GetOperand() + 1])) = value;
  } else {
    size_t* cls_inst_mem = (size_t*)PopInt(op_stack, stack_pos);
    if(!cls_inst_mem) {
      if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory instance")) {
        return;
      }
      std::wcerr << L">>> Attempting to dereference a 'Nil' memory instance <<<" << std::endl;
      StackErrorUnwind();
#ifdef _NO_HALT
      halt = true;
      return;
#else
      VmExit(1);
#endif
    }
    FLOAT_VALUE value = TopFloat(op_stack, stack_pos);
    *((FLOAT_VALUE*)(&cls_inst_mem[instr->GetOperand()])) = value;
  }
}

/********************************
 * Processes a new object instance
 * request.
 ********************************/
void StackInterpreter::ProcessNewObjectInstance(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: NEW_OBJ_INST: id=" << instr->GetOperand() << std::endl;
#endif

  // the type arguments the instruction names (a 'Cell<Dog>', or the 'Cell<T>' of the
  // instance this method runs on), found before the allocation: it may move that instance
  const uint32_t types = program->GetInstructionTypes(instr, (size_t*)(*stack_frame)->mem[0], (*stack_frame)->method->GetClass());
  size_t* inst_mem = MemoryManager::AllocateObject(instr->GetOperand(), op_stack, *stack_pos);
  if(types) {
    program->SetNewInstanceTypes(inst_mem, instr, types);
  }
  PushInt((size_t)inst_mem, op_stack, stack_pos);
}

/********************************
 * Processes a new object instance
 * request.
 ********************************/
void StackInterpreter::ProcessNewFunctionInstance(StackInstr* instr, size_t*& op_stack, size_t*& stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: NEW_FUNC_INST: mem_size=" << instr->GetOperand() << std::endl;
#endif

  const long size = (long)instr->GetOperand();
  size_t func_mem = (size_t)MemoryManager::AllocateArray(size, BYTE_ARY_TYPE, op_stack, *stack_pos);
  PushInt(func_mem, op_stack, stack_pos);
}

/********************************
 * Processes a new array instance request.
 ********************************/
void StackInterpreter::ProcessNewArray(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos, instructions::MemoryType elem_type)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: NEW_INT_ARY/NEW_OBJ_ARY/NEW_FLOAT_ARY; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  size_t indices[8]{};
  const size_t value = PopInt(op_stack, stack_pos);
  // a negative dimension is a huge size_t; with a zero beside it the product
  // would pass the overflow checks (#1181)
  if((int64_t)value < 0) {
    std::wcerr << L">>> Array allocation size overflow <<<" << std::endl;
    VmExit(1);
  }
  size_t size = value;
  indices[0] = value;
  long dim = 1;
  for(long i = 1; i < instr->GetOperand(); i++) {
    const size_t value = PopInt(op_stack, stack_pos);
    // overflow-safe accumulation; AllocateArray applies the final element-size guard
    if((int64_t)value < 0 || (value != 0 && size > (~(size_t)0) / value)) {
      std::wcerr << L">>> Array allocation size overflow <<<" << std::endl;
      VmExit(1);
    }
    size *= value;
    indices[dim++] = value;
  }

  // Pass the full size_t element count (no narrowing cast — a 32-bit 'long'
  // truncation would under-allocate while mem[0] below stays huge → OOB).
  if(size > (~(size_t)0) - (size_t)dim - 2) {
    std::wcerr << L">>> Array allocation size overflow <<<" << std::endl;
    VmExit(1);
  }
  // elem_type is the heap tag: INT_ARY_TYPE for an Int[] (never scanned),
  // INT_TYPE for an array of references, FLOAT_TYPE for a Float[]
  size_t* mem = (size_t*)MemoryManager::AllocateArray(size + (size_t)dim + 2, elem_type, op_stack, *stack_pos);
  mem[0] = size;
  mem[1] = dim;

  memcpy(mem + 2, indices, dim * sizeof(size_t));
  PushInt((size_t)mem, op_stack, stack_pos);
}

/********************************
 * Processes a new byte array instance request.
 ********************************/
void StackInterpreter::ProcessNewByteArray(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: NEW_BYTE_ARY; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  size_t indices[8]{};
  const size_t value = PopInt(op_stack, stack_pos);
  // a negative dimension is a huge size_t; with a zero beside it the product
  // would pass the overflow checks (#1181)
  if((int64_t)value < 0) {
    std::wcerr << L">>> Array allocation size overflow <<<" << std::endl;
    VmExit(1);
  }
  size_t size = value;
  indices[0] = value;
  long dim = 1;
  for(long i = 1; i < instr->GetOperand(); i++) {
    const size_t value = PopInt(op_stack, stack_pos);
    if((int64_t)value < 0 || (value != 0 && size > (~(size_t)0) / value)) {
      std::wcerr << L">>> Array allocation size overflow <<<" << std::endl;
      VmExit(1);
    }
    size *= value;
    indices[dim++] = value;
  }

  // null terminated string
  size++;
  // overflow-safe header addition; no narrowing cast (a 32-bit 'long' truncation
  // would under-allocate while mem[0] stays huge → OOB).
  if(size == 0 || size > (~(size_t)0) - (static_cast<size_t>(dim) + 2) * sizeof(size_t)) {
    std::wcerr << L">>> Array allocation size overflow <<<" << std::endl;
    VmExit(1);
  }
  size_t* mem = MemoryManager::AllocateArray(size + ((static_cast<size_t>(dim) + 2) * sizeof(size_t)), BYTE_ARY_TYPE, op_stack, *stack_pos);
  mem[0] = size - 1;
  mem[1] = dim;
  memcpy(mem + 2, indices, dim * sizeof(size_t));
  PushInt((size_t)mem, op_stack, stack_pos);
}

/********************************
 * Processes a new char array instance request.
 ********************************/
void StackInterpreter::ProcessNewCharArray(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: NEW_CHAR_ARY; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  size_t indices[8]{};
  const size_t value = PopInt(op_stack, stack_pos);
  // a negative dimension is a huge size_t; with a zero beside it the product
  // would pass the overflow checks (#1181)
  if((int64_t)value < 0) {
    std::wcerr << L">>> Array allocation size overflow <<<" << std::endl;
    VmExit(1);
  }
  size_t size = value;
  indices[0] = value;
  long dim = 1;
  for(long i = 1; i < instr->GetOperand(); i++) {
    const size_t value = PopInt(op_stack, stack_pos);
    if((int64_t)value < 0 || (value != 0 && size > (~(size_t)0) / value)) {
      std::wcerr << L">>> Array allocation size overflow <<<" << std::endl;
      VmExit(1);
    }
    size *= value;
    indices[dim++] = value;
  }

  // null-terminated string
  size++;
  // overflow-safe header addition; no narrowing cast (a 32-bit 'long' truncation
  // would under-allocate while mem[0] stays huge → OOB).
  if(size == 0 || size > (~(size_t)0) - (static_cast<size_t>(dim) + 2) * sizeof(size_t)) {
    std::wcerr << L">>> Array allocation size overflow <<<" << std::endl;
    VmExit(1);
  }
  size_t* mem = MemoryManager::AllocateArray(size + ((static_cast<size_t>(dim) + 2) * sizeof(size_t)), CHAR_ARY_TYPE, op_stack, *stack_pos);
  mem[0] = size - 1;
  mem[1] = dim;
  memcpy(mem + 2, indices, dim * sizeof(size_t));
  PushInt((size_t)mem, op_stack, stack_pos);
}

/********************************
 * Processes a return instruction,
 * this modifies the call std::stack.
 ********************************/
void StackInterpreter::ProcessReturn(StackInstr* &instrs, long &ip)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: RTRN; call_pos=" << (*call_stack_pos) << std::endl;
#endif

  // unregister old frame
#ifdef _DEBUG
  std::wcout << L"removing frame=" << (*stack_frame) << std::endl;
#endif

  ReleaseStackFrame(*stack_frame);

  // restore previous frame
  if(!StackEmpty()) {
    (*stack_frame) = PopFrame();
    instrs = (*stack_frame)->method->GetInstructions();
    ip = (*stack_frame)->ip;
  }
  else {
    (*stack_frame) = nullptr;
    halt = true;
  }
}

/********************************
 * Processes a asynchronous method call.
 ********************************/
void StackInterpreter::ProcessAsyncMethodCall(StackMethod* called, size_t* param)
{
  size_t* instance = (size_t*)(*stack_frame)->mem[0];
  ThreadHolder* holder = new ThreadHolder;
  holder->called = called;
  holder->param = param;
  holder->self = instance;
  // Registered before the thread exists, so that whenever it ends the registry
  // knows the key; and only when an uncaught error will end this thread alone,
  // which is decided here, once, for parent and child: with isolation off no
  // fault is ever recorded, so there is nothing for a Join to look up and the
  // thread costs the registry nothing (key 0). Read back below from the local:
  // the thread may have ended, and freed the holder, by then.
  const size_t fault_key = ThreadFaultIsolation() ? RegisterThreadFault() : 0;
  holder->fault_key = fault_key;

  // self/param are raw object pointers living in this heap holder until the child
  // installs them into its own scannable roots inside Execute. Register them so the
  // moving collector marks AND relocates them across any collection during the spawn
  // handoff; otherwise a promotion between here and the child reading them leaves the
  // child a stale (interior) pointer that a later minor GC marks-but-cannot-forward,
  // writing a bare GC mark bit into the self slot -> access violation. Unregistered in
  // AsyncMethodCall at teardown. No collection can run between these stores and the
  // registration (no allocation/safepoint), so the values cannot move in the gap.
  MemoryManager::AddPendingThreadRoot(&holder->self);
  MemoryManager::AddPendingThreadRoot(&holder->param);

  // counted here, by the parent: the child cannot be missed by an exit that
  // arrives before it has started (WaitForThreadsToDrain)
  ThreadSpawned();

#ifdef _WIN32
  // The native stack is sized for the maximum call depth (call_stack.h):
  // reserved, not committed. The 1 MB default held about 1,800 compiled frames.
  HANDLE vm_thread = (HANDLE)_beginthreadex(nullptr, (unsigned)NativeThreadStackBytes(), AsyncMethodCall, holder,
                                            STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
  if(!vm_thread) {
    std::wcerr << L">>> Internal error: Unable to create garbage collection thread! <<<" << std::endl;
    VmExit(-1);
  }
#else
  pthread_attr_t attrs;
  pthread_attr_init(&attrs);
  pthread_attr_setdetachstate(&attrs, PTHREAD_CREATE_JOINABLE);
  // 8 MB, or more for a --call-depth above the default (call_stack.h); macOS's
  // own default is 512 KB
  const size_t native_stack = NativeThreadStackBytes();
#ifdef OBJECK_VM_THREAD_STACKS
  // allocated here with huge pages off, freed at the join (call_stack.h)
  size_t stack_mapped = 0;
  void* stack_base = native_stack ? ThreadStacks::Allocate(&attrs, native_stack, stack_mapped) : nullptr;
  if(native_stack && !stack_base) {
    pthread_attr_setstacksize(&attrs, native_stack);
  }
#else
  if(native_stack) {
    pthread_attr_setstacksize(&attrs, native_stack);
  }
#endif

  // execute thread
  pthread_t vm_thread;
  if(pthread_create(&vm_thread, &attrs, AsyncMethodCall, (void*)holder)) {
    std::wcerr << L">>> Internal error: Internal error: Unable to create runtime thread! <<<" << std::endl;
    VmExit(-1);
  }
  pthread_attr_destroy(&attrs);
#ifdef OBJECK_VM_THREAD_STACKS
  if(stack_base) {
    ThreadStacks::Record(vm_thread, stack_base, stack_mapped);
  }
#endif
#endif

  // assign thread ID
  if(!instance) {
    std::wcerr << L">>> Internal error: Unable to create runtime thread! <<<" << std::endl;
    VmExit(-1);
  }

  // The key is bound and the handle stored in one step, so a Join that finds
  // the handle finds the key. A Thread started again before it was joined: the
  // earlier thread's handle is overwritten here and can never be joined, so
  // what was kept for its Join goes, and so does the VM's hold on the thread
  // itself (ReleaseReplacedThread; with no handle replaced it lets go of any
  // such thread that has ended since).
  ReleaseReplacedThread(PublishThreadHandle(instance, (size_t)vm_thread, fault_key));
  // a word that was no thread's handle has been overwritten, and was not used
  (void)HandleTable::TakeBad();
#ifdef _DEBUG
  std::wcout << L"*** New Thread ID: " << vm_thread  << L": " << instance << L" ***" << std::endl;
#endif
}

//
// Runs a spawned thread's entry method under the same last-resort catches as
// the main thread's (Execute in vm.cpp): a C++ exception that escapes the
// interpreter -- bad_alloc when memory runs out, or anything a trap throws --
// used to leave the thread entry point and call std::terminate, an abort with
// no word of the VM's. It is reported with the main thread's lines and ends
// the program with the main thread's status (-1, USAGE_ERROR there). This
// thread is still a registered mutator, so VmExit takes the _Exit path and does
// not run teardown under live threads (#877). Compiled code has its own catch
// in the JIT's bridge, which reports the same way; this one covers the
// interpreter.
//
// Returns whether the thread ended in an isolated fault.
static bool ExecuteThreadBody(Runtime::StackInterpreter* intpr, size_t* op_stack, size_t* stack_pos,
                              StackMethod* called, size_t* self, bool isolate = false, size_t fault_key = 0)
{
  try {
    if(isolate) {
      // an error nothing catches ends this thread, not the process
      StackInterpreter::EnterIsolatedThread();
    }
    intpr->Execute(op_stack, stack_pos, 0, called, self, false);
    std::wstring fault;
    const bool faulted = isolate && StackInterpreter::ThreadEndedInFault(fault);
    if(faulted) {
      intpr->FinishThreadFault();
    }
    // however it ended: a thread nothing can join any more leaves the registry here
    StackInterpreter::EndThreadFault(fault_key, faulted, fault);
    return faulted;
  }
  catch(const std::bad_alloc&) {
    std::wcerr << L">>> virtual machine: out of memory <<<" << std::endl;
    VmExit(-1);
  }
  catch(const std::exception& e) {
    const std::string msg(e.what());
    std::wcerr << L">>> virtual machine: internal error: " << std::wstring(msg.begin(), msg.end()) << L" <<<" << std::endl;
    VmExit(-1);
  }
  catch(...) {
    std::wcerr << L">>> virtual machine: unexpected error <<<" << std::endl;
    VmExit(-1);
  }
  // not reached: each catch ends the process
  return false;
}

//
// An Objeck signal handler, run by the signal dispatch thread. The same shape as a
// spawned thread's body (AsyncMethodCall): its own interpreter and operand stack, a
// registered mutator (so the collector waits for it, scans it and moves its objects),
// the same last-resort catches.
//
void StackInterpreter::RunSignalMethod(StackMethod* method, long signal_id)
{
  Runtime::StackInterpreter* intpr = new Runtime::StackInterpreter;
  size_t* op_stack = intpr->GetOpStack();
  size_t* stack_pos = new size_t;
  *stack_pos = 0;

  AddThread(intpr);
  MemoryManager::RegisterMutator();
  MemoryManager::SafePoint();   // park immediately if a collection is already underway
  op_stack[(*stack_pos)++] = (size_t)signal_id;
  ExecuteThreadBody(intpr, op_stack, stack_pos, method, nullptr);
  MemoryManager::UnregisterMutator();

  // roots first, then the memory they point into (see AsyncMethodCall)
  RemoveThread(intpr);
  delete intpr;
  delete stack_pos;
}

#ifdef _WIN32
//
// windows thread callback
//
unsigned int WINAPI StackInterpreter::AsyncMethodCall(LPVOID arg)
{
  ThreadHolder* holder = (ThreadHolder*)arg;

  // execute
  size_t* thread_stack_pos = new size_t;
  (*thread_stack_pos) = 0;

#ifdef _DEBUG
  HANDLE vm_thread;
  DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &vm_thread, 0, TRUE, DUPLICATE_SAME_ACCESS);
  std::wcout << L"# Starting thread=" << vm_thread << L" #" << std::endl;
#endif

  Runtime::StackInterpreter* intpr = new Runtime::StackInterpreter;
  // owned by the interpreter's call stack, reserved with it (call_stack.h)
  size_t* thread_op_stack = intpr->GetOpStack();
  AddThread(intpr);
  MemoryManager::RegisterMutator();
  MemoryManager::SafePoint();   // park immediately if a collection is already underway
  // Read self/param from the GC-tracked holder at the last GC-safe moment. The
  // pending-thread-root registration (ProcessAsyncMethodCall) kept them relocated
  // across every collection during the spawn handoff, so these reads see the current
  // (post-promotion) addresses rather than stale nursery pointers. Execute's prologue
  // wires op_stack/cur_frame before any allocation or safepoint, so the param placed
  // here becomes GC-scannable before this thread can park -> it cannot go stale.
  thread_op_stack[(*thread_stack_pos)++] = (size_t)holder->param;
  // Halted on registering: Main returned before this thread started, and the
  // program is being torn down. It ends as a thread halted mid-run does, without
  // entering a method it would only leave again.
  bool faulted = false;
  if(!intpr->IsHalted()) {
    // isolated when its parent registered it (ProcessAsyncMethodCall)
    faulted = ExecuteThreadBody(intpr, thread_op_stack, thread_stack_pos, holder->called, holder->self,
                                holder->fault_key != 0, holder->fault_key);
  }
  else {
    // it ran nothing, and ended without a fault
    StackInterpreter::EndThreadFault(holder->fault_key, false, std::wstring());
  }
  MemoryManager::UnregisterMutator();

#ifdef _DEBUG
  std::wcout << L"# final std::stack: pos=" << (*thread_stack_pos) << L", thread=" << vm_thread << L" #" << std::endl;
#endif

  // clean up — ORDER MATTERS. Remove this thread's GC roots (its monitor, via
  // ~StackInterpreter -> RemovePdaMethodRoot) BEFORE freeing the op/stack memory
  // those roots point to. RemovePdaMethodRoot takes pda_monitor_lock, which the
  // collector also holds while scanning/fixing monitors, so once delete intpr
  // returns no collector can reach this thread's op_stack/stack_pos. Freeing them
  // first (the previous order) let a collection on another thread read a freed
  // stack_pos (garbage length) and fix up a freed op_stack -> use-after-free:
  // garbage values and crashes that scale with thread-teardown churn.
  RemoveThread(intpr);
  delete intpr;
  intpr = nullptr;
  // freed with intpr, after its roots were removed
  thread_op_stack = nullptr;

  delete thread_stack_pos;
  thread_stack_pos = nullptr;

  // The child's own frame/op_stack covered self/param for the whole run; drop the
  // spawn-handoff roots before freeing the holder they point into.
  MemoryManager::RemovePendingThreadRoot(&holder->self);
  MemoryManager::RemovePendingThreadRoot(&holder->param);
  delete holder;
  holder = nullptr;

  // the root a raise on this thread registered: now, not in a thread_local
  // destructor that runs after ThreadFinished (see ReleaseRaisedError)
  StackInterpreter::ReleaseRaisedError();

  // last: nothing of the VM's is touched after this (WaitForThreadsToDrain)
  ThreadFinished();

  // the thread's exit status: its Join reads whether it faulted (THREAD_FAULT_EXIT)
  return faulted ? THREAD_FAULT_EXIT : 0;
}
#else
//
// posix thread callback
//
void* StackInterpreter::AsyncMethodCall(void* arg)
{
  ThreadHolder* holder = (ThreadHolder*)arg;

  // execute
  size_t* thread_stack_pos = new size_t;
  (*thread_stack_pos) = 0;

#ifdef _DEBUG
  std::wcout << L"# Starting thread=" << pthread_self() << L" #" << std::endl;
#endif

  Runtime::StackInterpreter* intpr = new Runtime::StackInterpreter;
  // owned by the interpreter's call stack, reserved with it (call_stack.h)
  size_t* thread_op_stack = intpr->GetOpStack();
  AddThread(intpr);
  MemoryManager::RegisterMutator();
  MemoryManager::SafePoint();   // park immediately if a collection is already underway
  // Read self/param from the GC-tracked holder at the last GC-safe moment. The
  // pending-thread-root registration (ProcessAsyncMethodCall) kept them relocated
  // across every collection during the spawn handoff, so these reads see the current
  // (post-promotion) addresses rather than stale nursery pointers. Execute's prologue
  // wires op_stack/cur_frame before any allocation or safepoint, so the param placed
  // here becomes GC-scannable before this thread can park -> it cannot go stale.
  thread_op_stack[(*thread_stack_pos)++] = (size_t)holder->param;
  // Halted on registering: Main returned before this thread started, and the
  // program is being torn down. It ends as a thread halted mid-run does, without
  // entering a method it would only leave again.
  bool faulted = false;
  if(!intpr->IsHalted()) {
    // isolated when its parent registered it (ProcessAsyncMethodCall)
    faulted = ExecuteThreadBody(intpr, thread_op_stack, thread_stack_pos, holder->called, holder->self,
                                holder->fault_key != 0, holder->fault_key);
  }
  else {
    // it ran nothing, and ended without a fault
    StackInterpreter::EndThreadFault(holder->fault_key, false, std::wstring());
  }
  MemoryManager::UnregisterMutator();

#ifdef _DEBUG
  std::wcout << L"# final std::stack: pos=" << (*thread_stack_pos) << L", thread=" << pthread_self() << L" #" << std::endl;
#endif

  // clean up — ORDER MATTERS. Remove this thread's GC roots (its monitor, via
  // ~StackInterpreter -> RemovePdaMethodRoot) BEFORE freeing the op/stack memory
  // those roots point to. RemovePdaMethodRoot takes pda_monitor_lock, which the
  // collector also holds while scanning/fixing monitors, so once delete intpr
  // returns no collector can reach this thread's op_stack/stack_pos. Freeing them
  // first (the previous order) let a collection on another thread read a freed
  // stack_pos (garbage length) and fix up a freed op_stack -> use-after-free:
  // garbage values and crashes that scale with thread-teardown churn.
  RemoveThread(intpr);
  delete intpr;
  intpr = nullptr;
  // freed with intpr, after its roots were removed
  thread_op_stack = nullptr;

  delete thread_stack_pos;
  thread_stack_pos = nullptr;

  // The child's own frame/op_stack covered self/param for the whole run; drop the
  // spawn-handoff roots before freeing the holder they point into.
  MemoryManager::RemovePendingThreadRoot(&holder->self);
  MemoryManager::RemovePendingThreadRoot(&holder->param);
  delete holder;
  holder = nullptr;

  // the root a raise on this thread registered: now, not in a thread_local
  // destructor that runs after ThreadFinished (see ReleaseRaisedError)
  StackInterpreter::ReleaseRaisedError();

  // last: nothing of the VM's is touched after this (WaitForThreadsToDrain)
  ThreadFinished();

  // the thread's exit status: its Join reads whether it faulted (THREAD_FAULT_EXIT)
  return faulted ? (void*)(size_t)THREAD_FAULT_EXIT : nullptr;
}
#endif

#ifndef _NO_JIT
/********************************
 * Auto-JIT: check if a method should be JIT-compiled.
 * Kept out-of-line to avoid icache bloat in the dispatch loop.
 ********************************/
// One call of `called` from interpreted code, counted toward the auto-JIT
// threshold, with the compile when the count gets there. False when the JIT
// has definitively refused the callee; what that means for the call site is
// the caller's business (a direct call site is marked, a dynamic one is not).
static inline bool CountAutoJitCall(StackMethod* called)
{
  // Already compiled elsewhere: nothing to count (the *_JIT opcode / operand3
  // patch drives dispatch from here on).
  if(called->GetNativeCode()) {
    return true;
  }

  // A callee with a loop is compiled on its first call, not its tenth. Main is
  // the case that matters: the program's real entry is the loader's
  // $Initialization$ routine, which calls Main exactly once, so a hot loop
  // written in Main never crossed the call-count threshold and ran interpreted
  // for the life of the program. The same holds for any once-called driver.
  // Straight-line methods keep the counted threshold; a raised threshold turns
  // this off (JitEagerLoops), and a callee the JIT rejects is marked as before.
  if(called->GetJitCallCount() == 0 && JitEagerLoops() && JitCompiler::HasLoop(called)) {
    return JitCompiler::TryAutoJitCompile(called);
  }

  // Once the threshold is reached we stop bumping the counter (no unbounded
  // growth / overflow) and just consult the shared compile state.
  if(called->GetJitCallCount() >= JIT_AUTO_THRESHOLD) {
    return JitCompiler::TryAutoJitCompile(called);
  }

  // fetch_add returns the previous value, so exactly one thread observes the
  // increment that crosses the threshold and triggers the (compile-once) compile.
  const long prev = called->IncrementJitCallCount();
  if(prev + 1 == JIT_AUTO_THRESHOLD) {
    // success: PatchCallSites already set operand3=1 on all call sites
    return JitCompiler::TryAutoJitCompile(called);
  }
  return true;
}

// A direct call site (MTHD_CALL): the instruction names the callee, so a callee
// the JIT refused is marked on it and the site is interpreted from then on
// without asking again.
//
// The mark is stored under the JIT's call-site lock (MarkCallSiteRefused). It
// was a bare store: threads that reached one site together, before the callee
// was refused, each found the site unmarked and each stored -1 into the same
// word, unsynchronised (jit_refused_site_threads.obs; ThreadSanitizer, a report
// per site). The value was the same from each, so no call went wrong, but two
// plain stores to one word from two threads are a data race whatever they store.
#ifdef _MSC_VER
__declspec(noinline) void StackInterpreter::CheckAutoJit(StackMethod* called, StackInstr* instr)
#else
void __attribute__((noinline)) StackInterpreter::CheckAutoJit(StackMethod* called, StackInstr* instr)
#endif
{
  if(!CountAutoJitCall(called)) {
    JitCompiler::MarkCallSiteRefused(instr);
  }
}

// A dynamic call site (DYN_MTHD_CALL): the instruction names no callee, every
// thread calling a function value through it shares it, and nothing reads its
// operand3. The site is given nothing. This path used CheckAutoJit, whose
// "refused" mark two threads calling different refused functions stored into
// the same instruction, unsynchronised (jit_dynamic_call_shared_site.obs).
#ifdef _MSC_VER
__declspec(noinline) void StackInterpreter::CheckAutoJitDynamic(StackMethod* called)
#else
void __attribute__((noinline)) StackInterpreter::CheckAutoJitDynamic(StackMethod* called)
#endif
{
  CountAutoJitCall(called);
}
#endif

/********************************
 * Processes a synchronous dynamic method call.
 ********************************/
/********************************
 * A call through an unassigned function variable: its value word is 0,
 * since every real function value carries FUNC_VALUE_TAG. Calling it ran
 * class 0's method 0 and usually segfaulted with no message (#1183); it is
 * a Nil dereference, recoverable under Try() like any other. Returns true
 * when it handled the call.
 ********************************/
bool StackInterpreter::NilFunctionValue(size_t* &op_stack, size_t* &stack_pos)
{
  if(op_stack[(*stack_pos) - 1] != 0) {
    return false;
  }

  // the value's two words: the method word and the instance word
  (*stack_pos) -= 2;
  if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory instance")) {
    return true;
  }

  std::wcerr << L">>> Attempting to dereference a 'Nil' memory instance <<<" << std::endl;
  std::wcerr << L"  the function variable was never assigned" << std::endl;
  StackErrorUnwind();
#ifdef _NO_HALT
  halt = true;
  return true;
#else
  VmExit(1);
  return true;
#endif
}

/********************************
 * A call instruction whose class or method id resolves to nothing (see
 * ResolveCallTarget). The compiler never emits one, so this is a corrupt or
 * crafted .obe: reported and recoverable like the other runtime errors, where
 * it used to dereference nullptr. The caller's frame is already pushed;
 * recovery pops it with the rest. Kept out of line, off the call path.
 ********************************/
#ifdef _MSC_VER
__declspec(noinline) void StackInterpreter::UnresolvedMethodCall(
#else
void __attribute__((noinline, cold)) StackInterpreter::UnresolvedMethodCall(
#endif
    const long cls_id, const long mthd_id, size_t* &stack_pos)
{
  const std::wstring message = L"Invalid method call: class id=" + std::to_wstring(cls_id) +
    L", method id=" + std::to_wstring(mthd_id);
  if(TryErrorRecovery(stack_pos, RECOVERED_OTHER, message)) {
    return;
  }

  std::wcerr << L">>> " << message << L" <<<" << std::endl;
  StackErrorUnwind();
#ifdef _NO_HALT
  halt = true;
#else
  VmExit(1);
#endif
}

void StackInterpreter::ProcessDynamicMethodCall([[maybe_unused]] StackInstr* instr, StackInstr* &instrs, long &ip, size_t* &op_stack, size_t* &stack_pos)
{
  if(NilFunctionValue(op_stack, stack_pos)) {
    return;
  }

  // save current method
  (*stack_frame)->ip = ip;
  if(!PushFrame((*stack_frame), stack_pos)) {
    if(TryErrorRecovery(stack_pos, RECOVERED_OTHER, L"call stack bounds have been exceeded!")) {
      return;
    }
    std::wcerr << L">>> call stack bounds have been exceeded! <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }

  // make call
  const size_t mthd_cls_id = PopInt(op_stack, stack_pos);
  const long cls_id = (mthd_cls_id >> (16 * (1))) & 0xFFFF;
  const long mthd_id = (mthd_cls_id >> (16 * (0))) & 0xFFFF;

  if(mthd_id < 0 || cls_id < 0) {
    std::wcerr << L"Internal VM error." << std::endl;
    VmExit(1);
  }

  // pop instance
  size_t* instance = (size_t*)PopInt(op_stack, stack_pos);

#ifdef _DEBUG
  std::wcout << L"stack oper: DYN_MTHD_CALL; cls_mtd_id=" << cls_id << L"," << mthd_id << std::endl;
#endif
  StackMethod* called = ResolveCallTarget(cls_id, mthd_id);
  if(!called) {
    UnresolvedMethodCall(cls_id, mthd_id, stack_pos);
    return;
  }
#ifdef _DEBUG
  std::wcout << L"=== Binding function call: to: '" << called->GetName() << L"' ===" << std::endl;
#endif

#ifndef _NO_JIT
  // Dispatched on the callee this call resolved to, never on the site. The
  // site's operands are a word count and a return type, not a method, so
  // nothing recorded against the site says anything about the next function
  // called through it: this used to read the site's operand3 and opcode, which
  // PatchCallSites set when an unrelated method whose ids happened to equal
  // those operands compiled (see IsCallSite in jit_common.cpp), and which
  // CheckAutoJit set to -1 when one callee failed to compile; either way every
  // other function called through the site was compiled on its first call
  // there, bypassing the auto-JIT threshold. A callee that failed to compile
  // is not counted again; one with native code runs it. Nothing is stored into
  // the instruction either (CheckAutoJitDynamic).
  if(!called->GetNativeCode() && called->GetJitState() != StackMethod::JIT_FAILED) {
    CheckAutoJitDynamic(called);
  }
  if(called->GetNativeCode()) {
    ProcessJitMethodCall(called, instance, instrs, ip, op_stack, stack_pos);
  }
  else {
    (*stack_frame) = GetStackFrame(called, instance);
    instrs = (*stack_frame)->method->GetInstructions();
    ip = 0;
  }
#else
  ProcessInterpretedMethodCall(called, instance, instrs, ip);
#endif
}

/********************************
 * Processes a synchronous method call.
 ********************************/
/********************************
 * Cold path: virtual method resolution + auto-JIT.
 * Kept noinline to reduce icache pressure on the dispatch hot path.
 ********************************/
#ifdef _MSC_VER
__declspec(noinline) StackMethod* StackInterpreter::ResolveVirtualMethod(
#else
StackMethod* __attribute__((noinline, cold)) StackInterpreter::ResolveVirtualMethod(
#endif
    StackMethod* concrete_call, size_t* instance, StackInstr* instr,
    [[maybe_unused]] StackInstr* &instrs, [[maybe_unused]] long &ip, size_t* &stack_pos)
{
  StackClass* concrete_class = MemoryManager::GetClass((size_t*)instance);
  if(!concrete_class) {
    if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory instance")) {
      return nullptr;
    }
    std::wcerr << L">>> Attempting to dereference a 'Nil' memory instance <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return nullptr;
#else
    VmExit(1);
#endif
  }

  return ResolveVirtualTarget(concrete_class, concrete_call, instr->GetOperand(), instr->GetOperand2());
}

/********************************
 * The override a virtual declaration reaches for a receiver of
 * concrete_class. The class caches the answer by (virtual class id, virtual
 * method id); a miss walks the receiver's class and its parents by the
 * method's name. The entry goes on the receiver's class -- the class
 * GetVirtualMethod is asked about next time -- where it used to go on the
 * class the walk ended at, so an inherited override missed on every call.
 ********************************/
#ifdef _MSC_VER
[[noreturn]] static __declspec(noinline) void UnresolvedVirtualCall(StackClass* concrete_class, StackMethod* concrete_call, const wchar_t* why)
#else
[[noreturn]] static void __attribute__((noinline, cold)) UnresolvedVirtualCall(StackClass* concrete_class, StackMethod* concrete_call, const wchar_t* why)
#endif
{
  std::wcerr << L">>> Invalid virtual call: '" << concrete_call->GetName() << L"' on an instance of '"
             << concrete_class->GetName() << L"': " << why << L" <<<" << std::endl;
  VmExit(1);
}

StackMethod* StackInterpreter::ResolveVirtualTarget(StackClass* concrete_class, StackMethod* concrete_call, const long virtual_cls_id, const long virtual_mthd_id)
{
  StackMethod* virtual_call = concrete_class->GetVirtualMethod(virtual_cls_id, virtual_mthd_id);
  if(!virtual_call) {
    const std::wstring qualified_method_name = concrete_call->GetName();
    const std::wstring method_ending = qualified_method_name.substr(qualified_method_name.find(L':'));

    StackClass* klass = concrete_class;
    std::wstring method_name = klass->GetName() + method_ending;
    virtual_call = klass->GetMethod(method_name);
    while(!virtual_call) {
      klass = klass->GetParent();
      // The receiver's class and its parents have no such method: the receiver is
      // not what the call's declaration says. The compiler does not write that, so
      // this is a changed program image; the walk used to run off the top of the
      // hierarchy and read a null class. Checked here, on the miss, so a resolved
      // call costs what it did.
      if(!klass) {
        UnresolvedVirtualCall(concrete_class, concrete_call, L"no such method in the receiver's class");
      }
      method_name = klass->GetName() + method_ending;
      virtual_call = klass->GetMethod(method_name);
    }
    // The caller's stack was checked against the declaration (Loader::Verify): the
    // override must take and leave the same words, and must have a body to run.
    // A name ending carries the parameter types, so a compiled override always
    // agrees; a changed image need not.
    if(virtual_call->GetInstructionCount() < 1) {
      UnresolvedVirtualCall(concrete_class, concrete_call, L"the method it resolves to has no body");
    }
    if(virtual_call->GetParamCount() != concrete_call->GetParamCount() || virtual_call->GetReturn() != concrete_call->GetReturn()) {
      UnresolvedVirtualCall(concrete_class, concrete_call, L"the method it resolves to takes or returns different words");
    }
    if(virtual_call->GetReturn() != NIL_TYPE && virtual_call->GetInstructionCount() == 1 &&
       virtual_call->GetInstruction(0)->GetType() == RTRN) {
      UnresolvedVirtualCall(concrete_class, concrete_call, L"the method it resolves to returns no value");
    }
    concrete_class->AddVirtualMethod(virtual_cls_id, virtual_mthd_id, virtual_call);
  }
#ifdef _DEBUG
  assert(virtual_call);
#endif
  return virtual_call;
}

void StackInterpreter::ProcessMethodCall(StackInstr* instr, StackInstr* &instrs, long &ip, size_t* &op_stack, size_t* &stack_pos)
{
  // save current method
  (*stack_frame)->ip = ip;
  if(!PushFrame((*stack_frame), stack_pos)) {
    if(TryErrorRecovery(stack_pos, RECOVERED_OTHER, L"call stack bounds have been exceeded!")) {
      return;
    }
    std::wcerr << L">>> call stack bounds have been exceeded! <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }

  // pop instance
  size_t* instance = (size_t*)PopInt(op_stack, stack_pos);

  // make call
  StackMethod* concrete_call = ResolveCallTarget(instr->GetOperand(), instr->GetOperand2());
  if(!concrete_call) {
    UnresolvedMethodCall(instr->GetOperand(), instr->GetOperand2(), stack_pos);
    return;
  }

  // virtual method call -- resolve in cold path
  if(concrete_call->IsVirtual()) {
    concrete_call = ResolveVirtualMethod(concrete_call, instance, instr, instrs, ip, stack_pos);
    if(!concrete_call) return;
  }

#ifndef _NO_JIT
  // MTHD_CALL dispatch: operand3 > 0 means JIT compiled, < 0 means failed,
  // 0 means not yet attempted. Failed methods go straight to interpreter
  // to avoid re-attempting Compile() on every call.
  if(instr->GetCallSiteMark() > 0) {
    ProcessJitMethodCall(concrete_call, instance, instrs, ip, op_stack, stack_pos);
  }
  else if(instr->GetCallSiteMark() == 0) {
    // auto-JIT counting (first 10 calls only, noinline)
    CheckAutoJit(concrete_call, instr);
    // Take the JIT path when the callee has native code, not only when this
    // site was rewritten to MTHD_CALL_JIT: PatchCallSites walks the program's
    // classes, and the loader's $Initialization$ routine -- the one caller of
    // Main -- belongs to none, so its call site is never rewritten. Dispatching
    // on the opcode alone sent a freshly compiled Main to the interpreter for
    // its one and only call.
    if(instr->GetType() == MTHD_CALL_JIT || concrete_call->GetNativeCode()) {
      ProcessJitMethodCall(concrete_call, instance, instrs, ip, op_stack, stack_pos);
    }
    else {
      ProcessInterpretedMethodCall(concrete_call, instance, instrs, ip);
    }
  }
  else {
    // operand3 < 0: auto-JIT failed, always interpret
    ProcessInterpretedMethodCall(concrete_call, instance, instrs, ip);
  }
#else
  ProcessInterpretedMethodCall(concrete_call, instance, instrs, ip);
#endif
}

/********************************
 * JIT-only method call (dispatched via MTHD_CALL_JIT opcode).
 * No auto-JIT checks, no operand3 branches -- straight to JIT.
 ********************************/
void StackInterpreter::ProcessJitOnlyMethodCall(StackInstr* instr, StackInstr* &instrs, long &ip, size_t* &op_stack, size_t* &stack_pos)
{
  (*stack_frame)->ip = ip;
  if(!PushFrame((*stack_frame), stack_pos)) {
    if(TryErrorRecovery(stack_pos, RECOVERED_OTHER, L"call stack bounds have been exceeded!")) {
      return;
    }
    std::wcerr << L">>> call stack bounds have been exceeded! <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }
  size_t* instance = (size_t*)PopInt(op_stack, stack_pos);
  StackMethod* concrete_call = ResolveCallTarget(instr->GetOperand(), instr->GetOperand2());
  if(!concrete_call) {
    UnresolvedMethodCall(instr->GetOperand(), instr->GetOperand2(), stack_pos);
    return;
  }

  if(concrete_call->IsVirtual()) {
    concrete_call = ResolveVirtualMethod(concrete_call, instance, instr, instrs, ip, stack_pos);
    if(!concrete_call) return;
  }

  ProcessJitMethodCall(concrete_call, instance, instrs, ip, op_stack, stack_pos);
}

/********************************
 * JIT-only dynamic method call (dispatched via DYN_MTHD_CALL_JIT opcode).
 ********************************/
void StackInterpreter::ProcessJitOnlyDynamicMethodCall([[maybe_unused]] StackInstr* instr, StackInstr* &instrs, long &ip, size_t* &op_stack, size_t* &stack_pos)
{
  if(NilFunctionValue(op_stack, stack_pos)) {
    return;
  }

  (*stack_frame)->ip = ip;
  if(!PushFrame((*stack_frame), stack_pos)) {
    if(TryErrorRecovery(stack_pos, RECOVERED_OTHER, L"call stack bounds have been exceeded!")) {
      return;
    }
    std::wcerr << L">>> call stack bounds have been exceeded! <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }

  const size_t mthd_cls_id = PopInt(op_stack, stack_pos);
  const long cls_id = (mthd_cls_id >> (16 * (1))) & 0xFFFF;
  const long mthd_id = (mthd_cls_id >> (16 * (0))) & 0xFFFF;

  if(mthd_id < 0 || cls_id < 0) {
    std::wcerr << L"Internal VM error." << std::endl;
    VmExit(1);
  }

  size_t* instance = (size_t*)PopInt(op_stack, stack_pos);
  StackMethod* called = ResolveCallTarget(cls_id, mthd_id);
  if(!called) {
    UnresolvedMethodCall(cls_id, mthd_id, stack_pos);
    return;
  }

  ProcessJitMethodCall(called, instance, instrs, ip, op_stack, stack_pos);
}

/********************************
 * Processes an interpreted
 * synchronous method call.
 ********************************/
void StackInterpreter::ProcessJitMethodCall(StackMethod* called, size_t* instance, StackInstr* &instrs, long &ip, size_t* &op_stack, size_t* &stack_pos)
{
#if defined(_DEBUGGER) || defined(_NO_JIT)
  ProcessInterpretedMethodCall(called, instance, instrs, ip);
#else
  // Compile if needed, via the shared compile-once path (claims the method so two
  // threads never compile/patch it concurrently). If it is still not available --
  // a definitive failure, or another thread is mid-compile / patched a call site
  // before publishing native_code -- safely fall back to interpreting this call.
  if(!called->GetNativeCode()) {
    JitCompiler::TryAutoJitCompile(called);
    if(!called->GetNativeCode()) {
      ProcessInterpretedMethodCall(called, instance, instrs, ip);
#ifdef _DEBUG
      std::wcerr << L"### Interpreting (native code unavailable): " << called->GetName() << L" ###" << std::endl;
#endif
      return;
    }
  }

  // A compiled method runs on the native stack, which can run out before the
  // call stack does (call_stack.h). That is a full call stack too: the same
  // report, and recoverable the same way. The caller's frame is pushed;
  // recovery pops it with the rest.
  if(CallStack::FromPos(call_stack_pos)->NativeStackLow()) {
    if(TryErrorRecovery(stack_pos, RECOVERED_OTHER, L"call stack bounds have been exceeded!")) {
      return;
    }
    std::wcerr << L">>> call stack bounds have been exceeded! <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }

  // execute
  (*stack_frame) = GetStackFrame(called, instance);
  JitRuntime jit_executor;
  const long status = jit_executor.Execute(called, instance, op_stack, stack_pos, call_stack, call_stack_pos, *stack_frame);
  if(status < 0) {
    // Recoverable, as above (#900).
    if(HasTryHandler()) {
      RecordRecoveredStatus(status);
    }
    if(TryErrorRecovery(stack_pos, RECOVERED_NONE)) {
      return;
    }

    if(HasTryHandler()) {
      RecordRecoveredStatus(status);
    }
    if(TryErrorRecovery(stack_pos, RECOVERED_NONE)) {
      return;
    }
    switch(status) {
    case -1:
      std::wcerr << L">>> Attempting to dereference a 'Nil' memory instance in native JIT code <<<" << std::endl;
      break;

    case -2:
    case -3:
      std::wcerr << L">>> " << TakeBoundsMessage() << L" <<<" << std::endl;
      break;

    case -4:
      // the same text the interpreter prints (S4)
      std::wcerr << OBJECK_DIVIDE_BY_ZERO_MESSAGE << std::endl;
      break;
    }
    StackErrorUnwind(called);
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }

  // restore previous state
  ReleaseStackFrame(*stack_frame);
  (*stack_frame) = PopFrame();
  instrs = (*stack_frame)->method->GetInstructions();
  ip = (*stack_frame)->ip;
#endif
}

/********************************
 * Processes an interpreted
 * synchronous method call.
 ********************************/
void StackInterpreter::ProcessInterpretedMethodCall(StackMethod* called, size_t* instance, StackInstr* &instrs, long &ip)
{
#ifdef _DEBUG
  std::wcout << L"=== MTHD_CALL: id=" << called->GetClass()->GetId() << L","
        << called->GetId() << L"; name='" << called->GetName() << L"' ===" << std::endl;
#endif
  (*stack_frame) = GetStackFrame(called, instance);
  instrs = (*stack_frame)->method->GetInstructions();
  ip = 0;
#ifdef _DEBUG
  std::wcout << L"creating frame=" << (*stack_frame) << std::endl;
#endif
}

/********************************
 * Processes a load integer array
 * variable instruction.
 ********************************/
void StackInterpreter::ProcessLoadIntArrayElement(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: LOAD_INT_ARY_ELM; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  size_t* array = (size_t*)PopInt(op_stack, stack_pos);
  if(!array) {
    if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory element")) {
      return;
    }
    std::wcerr << L">>> Attempting to dereference a 'Nil' memory element <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }
  const INT64_VALUE size = (long)array[0];
  array += 2;
  const INT64_VALUE index = ArrayIndex(instr, array, size, op_stack, stack_pos);
  // a recovered (or, under _NO_HALT, halting) bounds error: nothing to load or store
  if(index < 0) {
    return;
  }
  PushInt(array[index + instr->GetOperand()], op_stack, stack_pos);
}

/********************************
 * Processes a load store array
 * variable instruction.
 ********************************/
void StackInterpreter::ProcessStoreIntArrayElement(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: STOR_INT_ARY_ELM; call_pos=" << (*call_stack_pos) << std::endl;
#endif

  size_t* array = (size_t*)PopInt(op_stack, stack_pos);
  if(!array) {
    if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory element")) {
      return;
    }
    std::wcerr << L">>> Attempting to dereference a 'Nil' memory element <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }

  const INT64_VALUE size = (long)array[0];
  array += 2;
  const INT64_VALUE index = ArrayIndex(instr, array, size, op_stack, stack_pos);
  // a recovered (or, under _NO_HALT, halting) bounds error: nothing to load or store
  if(index < 0) {
    return;
  }
  array[index + instr->GetOperand()] = PopInt(op_stack, stack_pos);
  // Generational GC write barrier for array stores (array base is at array - 2)
  MemoryManager::WriteBarrier(array - 2);
}

/********************************
 * Processes a load byte array
 * variable instruction.
 ********************************/
void StackInterpreter::ProcessLoadByteArrayElement(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: LOAD_BYTE_ARY_ELM; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  size_t* array = (size_t*)PopInt(op_stack, stack_pos);
  if(!array) {
    if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory element")) {
      return;
    }
    std::wcerr << L">>> Attempting to dereference a 'Nil' memory element <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }
  const INT64_VALUE size = (INT64_VALUE)array[0];
  array += 2;
  const INT64_VALUE index = ArrayIndex(instr, array, size, op_stack, stack_pos);
  // a recovered (or, under _NO_HALT, halting) bounds error: nothing to load or store
  if(index < 0) {
    return;
  }
  array += instr->GetOperand();
  PushInt(((unsigned char*)array)[index], op_stack, stack_pos);
}

/********************************
 * Processes a load char array
 * variable instruction.
 ********************************/
void StackInterpreter::ProcessLoadCharArrayElement(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: LOAD_CHAR_ARY_ELM; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  size_t* array = (size_t*)PopInt(op_stack, stack_pos);
  if(!array) {
    if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory element")) {
      return;
    }
    std::wcerr << L">>> Attempting to dereference a 'Nil' memory element <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }
  const INT64_VALUE size = (INT64_VALUE)array[0];
  array += 2;
  const INT64_VALUE index = ArrayIndex(instr, array, size, op_stack, stack_pos);
  // a recovered (or, under _NO_HALT, halting) bounds error: nothing to load or store
  if(index < 0) {
    return;
  }
  array += instr->GetOperand();
  const wchar_t* char_array = (wchar_t*)array;
  PushInt(char_array[index], op_stack, stack_pos);
}

/********************************
 * Processes a store byte array
 * variable instruction.
 ********************************/
void StackInterpreter::ProcessStoreByteArrayElement(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: STOR_BYTE_ARY_ELM; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  size_t* array = (size_t*)PopInt(op_stack, stack_pos);
  if(!array) {
    if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory element")) {
      return;
    }
    std::wcerr << L">>> Attempting to dereference a 'Nil' memory element <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }
  const INT64_VALUE size = (INT64_VALUE)array[0];
  array += 2;
  const INT64_VALUE index = ArrayIndex(instr, array, size, op_stack, stack_pos);
  // a recovered (or, under _NO_HALT, halting) bounds error: nothing to load or store
  if(index < 0) {
    return;
  }
  array += instr->GetOperand();
  ((unsigned char*)array)[index] = (char)PopInt(op_stack, stack_pos);
}

/********************************
 * Processes a store char array
 * variable instruction.
 ********************************/
void StackInterpreter::ProcessStoreCharArrayElement(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: STOR_CHAR_ARY_ELM; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  size_t* array = (size_t*)PopInt(op_stack, stack_pos);
  if(!array) {
    if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory element")) {
      return;
    }
    std::wcerr << L">>> Attempting to dereference a 'Nil' memory element <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }
  const long size = (long)array[0];
  array += 2;
  const INT64_VALUE index = ArrayIndex(instr, array, size, op_stack, stack_pos);
  // a recovered (or, under _NO_HALT, halting) bounds error: nothing to load or store
  if(index < 0) {
    return;
  }
  array += instr->GetOperand();
  ((wchar_t*)array)[index] = (wchar_t)PopInt(op_stack, stack_pos);
}

/********************************
 * Processes a load float array
 * variable instruction.
 ********************************/
void StackInterpreter::ProcessLoadFloatArrayElement(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: LOAD_FLOAT_ARY_ELM; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  size_t* array = (size_t*)PopInt(op_stack, stack_pos);
  if(!array) {
    if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory element")) {
      return;
    }
    std::wcerr << L">>> Attempting to dereference a 'Nil' memory element <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }
  const long size = (long)array[0];
  array += 2;
  const INT64_VALUE index = ArrayIndex(instr, array, size, op_stack, stack_pos);
  // a recovered (or, under _NO_HALT, halting) bounds error: nothing to load or store
  if(index < 0) {
    return;
  }
  FLOAT_VALUE value;
  memcpy(&value, array + index + instr->GetOperand(), sizeof(FLOAT_VALUE));
  PushFloat(value, op_stack, stack_pos);
}

/********************************
 * Processes a store float array
 * variable instruction.
 ********************************/
void StackInterpreter::ProcessStoreFloatArrayElement(StackInstr* instr, size_t* &op_stack, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: STOR_FLOAT_ARY_ELM; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  size_t* array = (size_t*)PopInt(op_stack, stack_pos);
  if(!array) {
    if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory element")) {
      return;
    }
    std::wcerr << L">>> Attempting to dereference a 'Nil' memory element <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }
  const long size = (long)array[0];
  array += 2;
  const INT64_VALUE index = ArrayIndex(instr, array, size, op_stack, stack_pos);
  // a recovered (or, under _NO_HALT, halting) bounds error: nothing to load or store
  if(index < 0) {
    return;
  }
  FLOAT_VALUE value = PopFloat(op_stack, stack_pos);
  memcpy(array + index + instr->GetOperand(), &value, sizeof(FLOAT_VALUE));
}

/********************************
 * Shared library operations
 ********************************/

typedef void (*ext_load_def)(VMContext& callbacks);

// The classes a native library's argument helpers ask for, by their APITOOLS_ numbers
// (lib_api.h), and the type of the field the helper reads
static const struct {
  const wchar_t* name;
  ParamType field;
} NATIVE_KIND_CLASSES[] = {
  { L"", OBJ_PARM },
  { L"System.IntRef", INT_PARM },
  { L"System.FloatRef", FLOAT_PARM },
  { L"System.BoolRef", INT_PARM },
  { L"System.CharRef", CHAR_PARM },
  { L"System.ByteRef", INT_PARM },
  { L"System.String", CHAR_ARY_PARM },
  { L"System.IntArrayRef", INT_ARY_PARM },
  { L"System.FloatArrayRef", FLOAT_ARY_PARM },
  { L"System.ML.FloatMatrixRef", FLOAT_ARY_PARM },
  { L"System.BoolArrayRef", BYTE_ARY_PARM },
  { L"System.CharArrayRef", CHAR_ARY_PARM },
  { L"System.ByteArrayRef", BYTE_ARY_PARM },
  { L"System.StringArrayRef", OBJ_ARY_PARM },
  { L"System.IntArrayRef or another array class", OBJ_PARM }
};
static constexpr size_t NATIVE_KINDS = sizeof(NATIVE_KIND_CLASSES) / sizeof(NATIVE_KIND_CLASSES[0]);
static_assert(NATIVE_KINDS == APITOOLS_ANY_ARRAY + 1, "one class for each kind of argument");

// 'cls' or the class above it with the name; a changed image can make a circle of parents
static bool IsClassNamed(StackClass* cls, const wchar_t* name)
{
  for(int depth = 0; cls && depth < 4096; ++depth) {
    if(cls->GetName() == name) {
      return true;
    }
    cls = cls->GetParent();
  }
  return false;
}

int StackClass::GetNativeKind()
{
  int kind = native_kind.load(std::memory_order_relaxed);
  if(kind < 0) {
    kind = 0;
    for(size_t i = 1; i < NATIVE_KINDS && !kind; ++i) {
      // (a changed image can also declare the class otherwise)
      if(IsClassNamed(this, NATIVE_KIND_CLASSES[i].name) && inst_num_dclrs > 0 && inst_dclrs[0]->type == NATIVE_KIND_CLASSES[i].field) {
        kind = (int)i;
      }
    }
    native_kind.store(kind, std::memory_order_relaxed);
  }
  return kind;
}

// The first argument of the running native call that was of the wrong class, for the
// error the call then ends with (SharedLibraryArgument)
struct NativeArgumentError {
  bool found = false;
  std::wstring message;
};

static NativeArgumentError& ArgumentError()
{
  static thread_local NativeArgumentError error;
  return error;
}

static bool CheckNativeArgument(const size_t* object, size_t kind, const wchar_t* cls_name, size_t index)
{
  if(kind == APITOOLS_ARGS_READ) {
    return !ArgumentError().found;
  }

  StackClass* cls = MemoryManager::GetClass((size_t*)object);
  if(kind) {
    const size_t found = cls ? (size_t)cls->GetNativeKind() : 0;
    if(cls && (found == kind || (kind == APITOOLS_ANY_ARRAY && found >= APITOOLS_INT_ARRAY))) {
      return true;
    }
    cls_name = kind < NATIVE_KINDS ? NATIVE_KIND_CLASSES[kind].name : L"(unknown)";
  }
  else if(cls_name && IsClassNamed(cls, cls_name)) {
    return true;
  }

  NativeArgumentError& error = ArgumentError();
  if(!error.found) {
    error.found = true;
    error.message = L"Invalid argument " + std::to_wstring(index) + L" of a native library function: '" +
      (cls ? cls->GetName() : std::wstring(object ? L"an array" : L"Nil")) + L"' where a '" + (cls_name ? cls_name : L"") + L"' is expected";
  }
  return false;
}

// The one place a VMContext is built, for the load call and for every function call
static void InitVMContext(VMContext& context, size_t* args, size_t* op_stack, size_t* stack_pos)
{
  context.data_array = args;
  context.op_stack = op_stack;
  context.stack_pos = stack_pos;
  context.call_method_by_name = APITools_MethodCall;
  context.call_method_by_id = APITools_MethodCallId;
  context.alloc_managed_array = MemoryManager::AllocateArray;
  context.alloc_managed_obj = MemoryManager::AllocateObjectNative;
  context.write_barrier = MemoryManager::JitWriteBarrier;
  context.blocking_abi = APITOOLS_BLOCKING_ABI;
  context.begin_blocking = MemoryManager::BeginBlocking;
  context.end_blocking = MemoryManager::EndBlocking;
  context.abi_version = APITOOLS_ABI_TAG | APITOOLS_ABI_VERSION;
  context.struct_size = sizeof(VMContext);
  context.invalid_handle = HandleTable::SetBad;
  context.check_argument = CheckNativeArgument;
}

// A native library may export "objk_lib_abi" (see lib_api.h) to say which VMContext
// version and toolchain it was built against. A library without it is accepted as
// before. One that has it is refused, before load_lib runs, when it needs a newer
// VMContext than this VM provides (fields appended since would be read as garbage)
// or comes from another toolchain version (the VM's traps and structures change
// between versions; a library built before a bump is easy to miss).
typedef void (*ext_abi_def)(size_t* abi_version, int* toolchain_version);
static bool NativeLibraryAbiAccepted(ext_abi_def ext_abi, const std::wstring& lib_name)
{
  if(!ext_abi) {
    return true;
  }

  size_t lib_abi = 0;
  int lib_toolchain = 0;
  (*ext_abi)(&lib_abi, &lib_toolchain);
  if(lib_abi <= APITOOLS_ABI_VERSION && lib_toolchain == VER_NUM) {
    return true;
  }

  std::wcerr << L">>> Runtime error: native library '" << lib_name << L"' is incompatible with this runtime <<<" << std::endl
             << L"\tthe library was built for VMContext ABI version " << lib_abi << L", toolchain " << lib_toolchain << std::endl
             << L"\tthis runtime provides VMContext ABI version " << APITOOLS_ABI_VERSION << L", toolchain " << VER_NUM << std::endl
             << L"\t-> rebuild the library with this toolchain's lib_api.h" << std::endl;
  return false;
}

// The library a DllProxy loaded, or 0: by its handle (handle_table.h), in instance[1]
static constexpr HandleTable::Kind LIBRARY_HANDLE = HandleKind("vm.library");

static size_t LibraryOf(const size_t* instance)
{
  size_t library;
  return HandleSlot::Find(LIBRARY_HANDLE, &instance[1], library) ? library : 0;
}

static void CloseLibraryHandle(size_t* instance)
{
  HandleSlot::Close(LIBRARY_HANDLE, HandleSlot::Take(&instance[1]));
}

void StackInterpreter::SharedLibraryLoad([[maybe_unused]] StackInstr* instr, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: shared LIBRARY_LOAD; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  size_t* instance = (size_t*)(*stack_frame)->mem[0];
  if(!instance) {
    std::wcerr << L">>> Unable to load shared library! <<<" << std::endl;
#ifdef _NO_HALT
    VmExit(1);
#else
    return;
#endif
  }

  size_t* str_obj = (size_t*)instance[0];
  if(!str_obj || !(size_t*)str_obj[0]) {
    std::wcerr << L">>> Name of runtime shared library was not specified! <<<" << std::endl;
#ifdef _NO_HALT
    return;
#else
    VmExit(1);
#endif
  }

  std::wstring path_str;
  const std::wstring pre_path = GetLibraryPath();
#ifdef _OBJECK_NATIVE_LIB_PATH
#ifdef _WIN32
  if(!pre_path.empty()) {
    path_str += pre_path + L"\\native\\";
  }
  else {
    path_str += L"..\\lib\\native\\";
  }
#else
  if(!pre_path.empty()) {
     path_str += pre_path + L"/native/";
  }
  else {
    path_str += L"../lib/native/";
  }
#endif
#else
#ifdef _WIN32
  path_str += L"..\\lib\\native\\";
#else
  path_str += L"../lib/native/";
#endif
#endif
  size_t* array = (size_t*)str_obj[0];
  const std::wstring post_path_str((wchar_t*)(array + 3));
  // a name in the library directory and not a path out of it, on every platform
  if(post_path_str.find_first_of(L"/\\") != std::wstring::npos || post_path_str.find(L"..") != std::wstring::npos) {
    const std::wstring message = L"Invalid native library name '" + post_path_str + L"': it is a name, without '/', '\\' or '..'";
    if(TryErrorRecovery(stack_pos, RECOVERED_OTHER, message)) {
      return;
    }
    std::wcerr << L">>> " << message << L" <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return;
#else
    VmExit(1);
#endif
  }
  path_str += post_path_str;

  std::string dll_string = UnicodeToBytes(path_str);
  if(dll_string.size() == 0) {
    std::wcerr << L">>> Name of runtime shared library was not specified! <<<" << std::endl;
#ifdef _NO_HALT
    return;
#else
    VmExit(1);
#endif
  }

#ifdef _WIN32
  dll_string += ".dll";
#elif _OSX
  dll_string += ".dylib";
#else
  dll_string += ".so";
#endif

  // load shared library
#ifdef _WIN32
  // Load shared library file
  // by the UTF-16 name: LoadLibraryA read the UTF-8 bytes in the ANSI code page,
  // so an install directory with a non-ASCII name could load no native library
  HINSTANCE dll_handle = LoadLibraryW((path_str + L".dll").c_str());
  if(!dll_handle) {
    // Report WHY. The POSIX branch below has always printed dlerror(); this
    // one printed only the path, so every Windows load failure looked
    // identical whether the file was missing, built for another
    // architecture, or present but missing a dependency of its own. That
    // last case is the common one and the least guessable -- a native
    // library sitting right where it belongs, failing because something it
    // imports is absent (error 126).
    const DWORD load_error = GetLastError();
    wchar_t* error_text = nullptr;
    const DWORD error_len = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                           FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, load_error,
                                           MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), (LPWSTR)&error_text, 0, nullptr);
    std::wstring error_str;
    if(error_len && error_text) {
      error_str.assign(error_text, error_len);
      while(!error_str.empty() && (error_str.back() == L'\r' || error_str.back() == L'\n')) {
        error_str.pop_back();
      }
    }
    if(error_text) {
      LocalFree(error_text);
    }

    std::wstring message = L"Runtime error loading shared library: " + path_str + L".dll (error " + std::to_wstring(load_error);
    if(!error_str.empty()) {
      message += L": " + error_str;
    }
    message += L")";
    // inside a try, the program is told, and goes on without the library
    if(TryErrorRecovery(stack_pos, RECOVERED_OTHER, message)) {
      return;
    }
    std::wcerr << L">>> " << message << L" <<<" << std::endl;
#ifdef _NO_HALT
    return;
#else
    VmExit(1);
#endif
  }
  instance[1] = HandleTable::Open(LIBRARY_HANDLE, (size_t)dll_handle);

  // optional ABI declaration, checked before the library runs any code of its own
  if(!NativeLibraryAbiAccepted((ext_abi_def)GetProcAddress(dll_handle, "objk_lib_abi"), post_path_str)) {
    FreeLibrary(dll_handle);
    CloseLibraryHandle(instance);
#ifdef _NO_HALT
    return;
#else
    VmExit(1);
#endif
  }

  // call load function
  ext_load_def ext_load = (ext_load_def)GetProcAddress(dll_handle, "load_lib");
  if(!ext_load) {
    std::wcerr << L">>> Runtime error calling function: load_lib <<<" << std::endl;
    CloseLibraryHandle(instance);
    FreeLibrary(dll_handle);
#ifdef _NO_HALT
    return;
#else
    VmExit(1);
#endif
  }

  // call function
  VMContext context{};
  InitVMContext(context, nullptr, nullptr, nullptr);
  (*ext_load)(context);
  NativeLibraryLoaded((void*)dll_handle);
#else
  void* dll_handle = dlopen(dll_string.c_str(), RTLD_LAZY);
  if(!dll_handle) {
    const char* load_error = dlerror();
    const std::wstring message = L"Runtime error loading shared library: " + BytesToUnicode(load_error ? load_error : "");
    // inside a try, the program is told, and goes on without the library
    if(TryErrorRecovery(stack_pos, RECOVERED_OTHER, message)) {
      return;
    }
    std::wcerr << L">>> " << message << L" <<<" << std::endl;
#ifdef _NO_HALT
    return;
#else
    VmExit(1);
#endif
  }
  instance[1] = HandleTable::Open(LIBRARY_HANDLE, (size_t)dll_handle);

  // optional ABI declaration, checked before the library runs any code of its own
  ext_abi_def ext_abi = (ext_abi_def)dlsym(dll_handle, "objk_lib_abi");
  dlerror();  // the symbol is optional: its absence is not an error to report below
  if(!NativeLibraryAbiAccepted(ext_abi, post_path_str)) {
    dlclose(dll_handle);
    CloseLibraryHandle(instance);
#ifdef _NO_HALT
    return;
#else
    VmExit(1);
#endif
  }

  // call load function
  ext_load_def ext_load = (ext_load_def)dlsym(dll_handle, "load_lib");
  char* error;
  if((error = dlerror()) != nullptr)  {
    std::wcerr << L">>> Runtime error calling function: " << error << L" <<<" << std::endl;
#ifdef _NO_HALT
    return;
#else
    VmExit(1);
#endif
  }
  // call function
  VMContext context{};
  InitVMContext(context, nullptr, nullptr, nullptr);
  (*ext_load)(context);
  NativeLibraryLoaded(dll_handle);
#endif
}

//
// The thread, lock or library handle an instruction read from an object was not a
// handle (HandleSlot): the runtime error the traps give (TrapProcessor::RunTrap),
// recovered under a handler. The instruction has used nothing.
//
void StackInterpreter::InvalidHandle(size_t* &stack_pos)
{
  if(TryErrorRecovery(stack_pos, RECOVERED_OTHER, OBJECK_INVALID_HANDLE_MESSAGE)) {
    return;
  }
  std::wcerr << L">>> " << OBJECK_INVALID_HANDLE_MESSAGE << L" <<<" << std::endl;
  StackErrorUnwind();
#ifdef _NO_HALT
  halt = true;
#else
  VmExit(1);
#endif
}

//
// DllProxy->Unload() or ->CallFunction() on Nil. The two are not virtual, so
// the call itself never looks at the receiver, and their instruction read the
// library's handle through it: a valid program ('p : DllProxy; p->Unload();')
// ended the VM with a segmentation fault. It is the Nil runtime error every
// other use of Nil gets, recovered under a handler.
//
void StackInterpreter::SharedLibraryNilInstance(size_t* &stack_pos)
{
  if(TryErrorRecovery(stack_pos, RECOVERED_NIL_DEREFERENCE, L"Attempting to dereference a 'Nil' memory instance")) {
    return;
  }
  std::wcerr << L">>> Attempting to dereference a 'Nil' memory instance <<<" << std::endl;
  StackErrorUnwind();
#ifdef _NO_HALT
  halt = true;
#else
  VmExit(1);
#endif
}

typedef void (*ext_unload_def)();
void StackInterpreter::SharedLibraryUnload([[maybe_unused]] StackInstr* instr, size_t* &stack_pos)
{
#ifdef _DEBUG
  std::wcout << L"stack oper: shared library_UNLOAD; call_pos=" << (*call_stack_pos) << std::endl;
#endif
  size_t* instance = (size_t*)(*stack_frame)->mem[0];
  if(!instance) {
    SharedLibraryNilInstance(stack_pos);
    return;
  }
  // unload shared library
#ifdef _WIN32
  HINSTANCE dll_handle = (HINSTANCE)LibraryOf(instance);
  if(HandleTable::TakeBad()) {
    InvalidHandle(stack_pos);
    return;
  }
  if(dll_handle) {
    // the program releases it here, so the exit path must not
    NativeLibraryUnloaded((void*)dll_handle);
    // call unload function
    ext_unload_def ext_unload = (ext_unload_def)GetProcAddress(dll_handle, "unload_lib");
    if(!ext_unload) {
      std::wcerr << L">>> Runtime error calling function: unload_lib <<<" << std::endl;
      // released all the same; nothing may keep a pointer into it, or its handle
      InvalidateSharedLibraryCache();
      FreeLibrary(dll_handle);
      CloseLibraryHandle(instance);
#ifdef _NO_HALT
      return;
#else
      VmExit(1);
#endif
    }
    (*ext_unload)();
    // Nothing may hold a resolved pointer into a library that is about to be
    // unloaded, on this thread or any other.
    InvalidateSharedLibraryCache();
    // free handle
    FreeLibrary(dll_handle);
    // The handle is dead: a second Unload, or a call through this proxy, finds
    // none instead of using it. Read again from the frame, as unload_lib is
    // the library's code and may have called back into the program.
    instance = (size_t*)(*stack_frame)->mem[0];
    CloseLibraryHandle(instance);
  }
#else
  void* dll_handle = (void*)LibraryOf(instance);
  if(HandleTable::TakeBad()) {
    InvalidHandle(stack_pos);
    return;
  }
  if(dll_handle) {
    // the program releases it here, so the exit path must not
    NativeLibraryUnloaded(dll_handle);
    // call unload function
    ext_unload_def ext_unload = (ext_unload_def)dlsym(dll_handle, "unload_lib");
    char* error;
    if((error = dlerror()) != nullptr)  {
      std::wcerr << L">>> Runtime error calling function: " << error << L" <<<" << std::endl;
      // The library has no unload_lib to call, and it is released all the same,
      // as on Windows: it has just been taken off the list the exit path
      // unloads, so a return here (_NO_HALT: the REPL, the debugger) left it
      // loaded with nothing to release it.
      InvalidateSharedLibraryCache();
      dlclose(dll_handle);
      CloseLibraryHandle(instance);
#ifdef _NO_HALT
      return;
#else
      VmExit(1);
#endif
    }
    // call function
    (*ext_unload)();
    // Nothing may hold a resolved pointer into a library that is about to be
    // unloaded, on this thread or any other.
    InvalidateSharedLibraryCache();
    // unload lib
    dlclose(dll_handle);
    // The handle is dead: a second Unload, or a call through this proxy, finds
    // none instead of using it. Read again from the frame, as unload_lib is
    // the library's code and may have called back into the program.
    instance = (size_t*)(*stack_frame)->mem[0];
    CloseLibraryHandle(instance);
  }
#endif
}

typedef void (*lib_func_def) (VMContext& callbacks);

// A failed call back leaves a zero in place of each word of its result, so the
// native code that made it reads a 0 or a Nil rather than popping what lies
// beneath; recovery then unwinds the operand stack below all of it. Whatever
// the failed call left above its entry position goes first: a runaway fails
// once per nested call back on the way out, and without that the leftovers
// of thousands of them ran past the operand stack's committed end.
static void PushCallbackPlaceholder(StackMethod* method, size_t* op_stack, size_t* stack_pos, const size_t entry_pos)
{
  if(*stack_pos > entry_pos) {
    *stack_pos = entry_pos;
  }
  switch(method->GetReturn()) {
  case NIL_TYPE:
    break;

  case FUNC_TYPE:
    op_stack[(*stack_pos)++] = 0;
    op_stack[(*stack_pos)++] = 0;
    break;

  default:
    op_stack[(*stack_pos)++] = 0;
    break;
  }
}

//
// A call back into Objeck from C++ (see the header).
//
// Each call back used to build an interpreter with a call stack of its own, so
// the calls nested in it were counted from zero again, and its operand-stack
// limit was SIZE_MAX, since the operand stack it ran on was not that call
// stack's. A recursion through a callback was bounded by nothing: native code
// calling back into Objeck that called the native code again, or a constructor
// that made another of its class through Class->Instance, recursed until the
// native stack ran out and the process died in the OS (0xC00000FD, SIGSEGV).
//
// It runs on the thread's own call stack now (CallStack::Current), above the
// frames already there, like the bridge compiled code starts. Every call it
// makes is checked against the thread's depth, operand stack and native stack,
// and the entry is checked too, since each nested callback also costs native
// stack for the C++ between it and the last.
//
bool StackInterpreter::CallBack(size_t* op_stack, size_t* stack_pos, StackMethod* method, size_t* instance)
{
  CallStack* stack = CallStack::Current();
  if(!stack || op_stack != stack->op_stack) {
    // a thread the VM did not start: it has no call stack to share, so the
    // call runs as it always did
    StackInterpreter intpr;
    intpr.Execute(op_stack, stack_pos, 0, method, instance, false);
    return true;
  }

  const size_t entry_pos = *stack_pos;

  // a call back on this thread already failed and its caller has not taken
  // the error yet: native code is unwinding to the VM, so do not run more
  bool& failed = CallbackFailed();
  if(failed) {
    PushCallbackPlaceholder(method, op_stack, stack_pos, entry_pos);
    return false;
  }

  StackInterpreter intpr(stack->frames, &stack->pos);
  intpr.is_callback = true;

  // room for the entry: a frame slot, OP_HEADROOM operand words and the
  // native stack the nested interpreter runs on
  const bool room = (stack->pos < stack->depth_limit && *stack_pos <= stack->op_limit) || stack->Grow(*stack_pos);
  if(!room || stack->NativeStackLow()) {
    if(ThreadHasTryHandler()) {
      RecordRecoveredError(RECOVERED_OTHER, L"call stack bounds have been exceeded!");
      failed = true;
      PushCallbackPlaceholder(method, op_stack, stack_pos, entry_pos);
      return false;
    }
    std::wcerr << L">>> call stack bounds have been exceeded! <<<" << std::endl;
    intpr.StackErrorUnwind(method);
    VmExit(1);
  }

  intpr.Execute(op_stack, stack_pos, 0, method, instance, false);
  if(intpr.bridge_deferred) {
    // Execute released its entry frame, except where a method compiled on
    // entry returned early with the error
    if(*intpr.stack_frame) {
      ReleaseStackFrame(*intpr.stack_frame);
      *intpr.stack_frame = nullptr;
    }
    failed = true;
    PushCallbackPlaceholder(method, op_stack, stack_pos, entry_pos);
    return false;
  }

  return true;
}

//
// Resolved native entry points, cached.
//
// Every EXT_LIB_FUNC_CALL used to convert the function's name from wide to
// narrow and then ask the loader for its address -- GetProcAddress walks a
// DLL's export table, dlsym walks the module's symbol hash -- and it did that
// on every call, for a name that never changes. Measured on this tree at 110ns
// per call: 69ns in the lookup and 39ns in the conversion that feeds it.
//
// The cache is THREAD-LOCAL rather than shared behind a lock. A native call is
// on the hot path of anything using a native library, and an uncontended mutex
// would give back a useful fraction of what the cache saves. The cost is that
// each thread resolves a given symbol once, which is a handful of lookups per
// thread rather than one per call.
//
// Invalidation is a generation counter rather than per-entry bookkeeping. A
// library being unloaded is rare and a thread cannot reach into another
// thread's cache to purge it, so an unload bumps the counter and every thread
// drops its whole cache the next time it looks something up. Without that, a
// library unloaded and a different one loaded at the same address would be
// called through a stale pointer.
//
static std::atomic<uint64_t> ext_lib_generation{ 0 };

void StackInterpreter::InvalidateSharedLibraryCache()
{
  ext_lib_generation.fetch_add(1, std::memory_order_relaxed);
}

static lib_func_def ResolveSharedLibraryFunction(void* dll_handle, const std::wstring& name)
{
  thread_local uint64_t seen_generation = 0;
  thread_local std::unordered_map<const void*, std::unordered_map<std::wstring, lib_func_def> > resolved;

  const uint64_t current = ext_lib_generation.load(std::memory_order_relaxed);
  if(seen_generation != current) {
    resolved.clear();
    seen_generation = current;
  }

  std::unordered_map<std::wstring, lib_func_def>& per_library = resolved[dll_handle];
  const std::unordered_map<std::wstring, lib_func_def>::const_iterator found = per_library.find(name);
  if(found != per_library.end()) {
    // A miss is cached too. The name comes from the same call site every time,
    // so a symbol that is absent now will be absent on the next million calls,
    // and re-asking the loader each time only slows down the error path.
    return found->second;
  }

  const std::string narrow = UnicodeToBytes(name);
  lib_func_def address = nullptr;
#ifdef _WIN32
  address = (lib_func_def)GetProcAddress((HINSTANCE)dll_handle, narrow.c_str());
#else
  // Clear any error left by something else before asking, so the check below is
  // about THIS lookup. dlsym returning null is legitimate for a null symbol,
  // which is why dlerror rather than the return value is the test.
  dlerror();
  address = (lib_func_def)dlsym(dll_handle, narrow.c_str());
  if(dlerror() != nullptr) {
    address = nullptr;
  }
#endif

  per_library[name] = address;

  return address;
}

void StackInterpreter::SharedLibraryCall([[maybe_unused]] StackInstr* instr, size_t* &op_stack, size_t* &stack_pos)
{
  size_t* instance = (size_t*)(*stack_frame)->mem[0];
  size_t* str_obj = (size_t*)(*stack_frame)->mem[1];
  // the receiver, or the function's name: both are read through below
  if(!instance || !str_obj) {
    SharedLibraryNilInstance(stack_pos);
    return;
  }
  size_t* array = (size_t*)str_obj[0];
  if(!array) {
    std::wcerr << L">>> Runtime error calling function <<<" << std::endl;
#ifdef _NO_HALT
    return;
#else
    VmExit(1);
#endif
  }

  const std::wstring wstr((wchar_t*)(array + 3));
  size_t* args = (size_t*)(*stack_frame)->mem[2];
  lib_func_def ext_func;

#ifdef _DEBUG
  std::wcout << L"stack oper: shared LIBRARY_FUNC_CALL; call_pos=" << (*call_stack_pos) << "; function='" << wstr << L"'" << std::endl;
#endif

#ifdef _WIN32
  HINSTANCE dll_handle = (HINSTANCE)LibraryOf(instance);
  if(HandleTable::TakeBad()) {
    InvalidHandle(stack_pos);
    return;
  }
  if(dll_handle) {
    // resolved once per library per thread; see ResolveSharedLibraryFunction
    ext_func = ResolveSharedLibraryFunction((void*)dll_handle, wstr);
    if(!ext_func) {
      std::wcerr << L">>> Runtime error calling function: " << wstr << L" <<<" << std::endl;
      // The library is going away, so nothing may keep a pointer into it, or its handle.
      InvalidateSharedLibraryCache();
      CloseLibraryHandle(instance);
      FreeLibrary(dll_handle);
#ifdef _NO_HALT
      return;
#else
      VmExit(1);
#endif
    }
    // call function
    VMContext context{};
    InitVMContext(context, args, op_stack, stack_pos);
    // (a library that found one and then calls back into Objeck keeps it for its own return)
    NativeArgumentError outer_error;
    if(ArgumentError().found) {
      std::swap(outer_error, ArgumentError());
    }
    (*ext_func)(context);
    const bool argument_error = SharedLibraryArgument(stack_pos);
    if(outer_error.found) {
      ArgumentError() = std::move(outer_error);
    }
    if(argument_error) {
      return;
    }
    if(HandleTable::TakeBad() && !CallbackFailed()) {
      InvalidHandle(stack_pos);
      return;
    }
    SharedLibraryCallbackFailure(stack_pos);
  }
#else
  // load function
  void* dll_handle = (void*)LibraryOf(instance);
  if(HandleTable::TakeBad()) {
    InvalidHandle(stack_pos);
    return;
  }
  if(dll_handle) {
    // resolved once per library per thread; see ResolveSharedLibraryFunction
    ext_func = ResolveSharedLibraryFunction(dll_handle, wstr);
    if(!ext_func) {
      std::wcerr << L">>> Runtime error calling function: " << wstr << L" <<<" << std::endl;
      InvalidateSharedLibraryCache();
#ifdef _NO_HALT
      return;
#else
      VmExit(1);
#endif
    }
    // call function
    VMContext context{};
    InitVMContext(context, args, op_stack, stack_pos);
    // (a library that found one and then calls back into Objeck keeps it for its own return)
    NativeArgumentError outer_error;
    if(ArgumentError().found) {
      std::swap(outer_error, ArgumentError());
    }
    (*ext_func)(context);
    const bool argument_error = SharedLibraryArgument(stack_pos);
    if(outer_error.found) {
      ArgumentError() = std::move(outer_error);
    }
    if(argument_error) {
      return;
    }
    if(HandleTable::TakeBad() && !CallbackFailed()) {
      InvalidHandle(stack_pos);
      return;
    }
    SharedLibraryCallbackFailure(stack_pos);
  }
#endif
}

//
// After a native call returns: whether an argument was of the wrong class, which the
// library did not read (CheckNativeArgument), and is this call's runtime error. A
// failed call back is the error that is reported when there are both.
//
bool StackInterpreter::SharedLibraryArgument(size_t* &stack_pos)
{
  NativeArgumentError& error = ArgumentError();
  if(!error.found) {
    return false;
  }
  error.found = false;
  if(CallbackFailed()) {
    return false;
  }
  (void)HandleTable::TakeBad();

  if(TryErrorRecovery(stack_pos, RECOVERED_OTHER, error.message)) {
    return true;
  }
  std::wcerr << L">>> " << error.message << L" <<<" << std::endl;
  StackErrorUnwind();
#ifdef _NO_HALT
  halt = true;
#else
  VmExit(1);
#endif
  return true;
}

//
// After a native call returns: a call back into Objeck that it made failed
// under a Try() beneath this native call (see CallBack). The native frames are
// gone now, so the error is this call's, recovered here -- or left further out,
// when this interpreter is itself a call back from native code.
//
void StackInterpreter::SharedLibraryCallbackFailure(size_t* &stack_pos)
{
  bool& failed = CallbackFailed();
  if(!failed) {
    return;
  }
  failed = false;

  // the error was recorded where it happened
  if(TryErrorRecovery(stack_pos, RECOVERED_NONE)) {
    return;
  }

  // a call back fails this way only while a handler exists, so this is not
  // reached; report rather than run on if it ever is
  std::wcerr << L">>> " << RecoveredError().message << L" <<<" << std::endl;
  StackErrorUnwind();
#ifdef _NO_HALT
  halt = true;
#else
  VmExit(1);
#endif
}

StackFrame* Runtime::StackInterpreter::GetStackFrame(StackMethod* method, size_t* instance)
{
  FramePool& pool = tl_frame_pool;
  if(pool.free_frames.empty()) {
    pool.free_frames.reserve(FRAME_POOL_FILL * 4);
    for(size_t i = 0; i < FRAME_POOL_FILL; ++i) {
      StackFrame* frame = new StackFrame();
      frame->mem = (size_t*)calloc(FRAME_MEM_SIZE, sizeof(char));
      pool.free_frames.push_back(frame);
    }
  }
  StackFrame* frame = pool.free_frames.back();
  pool.free_frames.pop_back();

  // Zero what this method can address: its local space in bytes (mem_size, a
  // multiple of the word size) after the instance word and the and/or slot --
  // the layout StackMethod::NewMemory allocates. An uninitialized local reads
  // as 0/Nil because of this. The whole LOCAL_SIZE buffer used to be cleared
  // on release, for a compiled callee that addresses one word of it; the
  // compiler refuses a method that needs more than LOCAL_SIZE.
  size_t bytes = (size_t)method->GetMemorySize() + 2 * sizeof(size_t);
  if(bytes > FRAME_MEM_SIZE) {
    bytes = FRAME_MEM_SIZE;
  }
  memset(frame->mem, 0, bytes);

  frame->method = method;
  frame->mem[0] = (size_t)instance;
  frame->ip = -1;
  frame->jit_called = false;
  frame->jit_mem = nullptr;
  frame->jit_offset = 0;
#ifdef _DEBUG
  std::wcout << L"fetching frame=" << frame << std::endl;
#endif

  return frame;
}

void Runtime::StackInterpreter::ReleaseStackFrame(StackFrame* frame)
{
  frame->jit_mem = nullptr;
  tl_frame_pool.free_frames.push_back(frame);
#ifdef _DEBUG
  std::wcout << L"caching frame=" << frame << std::endl;
#endif
}

// An uncaught error used to list every frame, and there were at most 256 of
// them. With thousands, the listing buried the error: list the innermost
// UNWIND_SHOW_TOP and the outermost UNWIND_SHOW_BOTTOM, and count the rest.
static const long UNWIND_SHOW_TOP = 40;
static const long UNWIND_SHOW_BOTTOM = 10;

// whether the unwind listing shows the frame at pos when the stack holds top
// frames; says, once, how many it leaves out
static bool UnwindShows(long pos, long top, bool& noted)
{
  if(pos > top - UNWIND_SHOW_TOP || pos <= UNWIND_SHOW_BOTTOM) {
    return true;
  }
  if(!noted) {
    noted = true;
    std::wcerr << L"  ... " << (top - UNWIND_SHOW_TOP - UNWIND_SHOW_BOTTOM) << L" frame(s) not shown ..." << std::endl;
  }
  return false;
}

void Runtime::StackInterpreter::StackErrorUnwind()
{
#ifdef _DEBUGGER
  // An uncaught runtime error reached the top of the stack (no try/error
  // handler recovered it). Give the debugger a chance to break here before the
  // VM halts, so DAP "uncaught" exception breakpoints can stop and inspect.
  if(debugger) {
    debugger->OnRuntimeError(call_stack, *call_stack_pos, *stack_frame);
  }
#endif

  long pos = (*call_stack_pos);
#ifdef _NO_HALT
  std::wcerr << L"Unwinding local stack (" << this << L"):" << std::endl;
  StackMethod* method = (*stack_frame)->method;
  if((*stack_frame)->ip > 0 && pos > -1 &&
     method->GetInstruction((*stack_frame)->ip)->GetLineNumber() > 0) {
    std::wcerr << L"  method: pos=" << pos << L", file="
          << (*stack_frame)->method->GetClass()->GetFileName() << L", name='"
          << MethodFormatter::Format((*stack_frame)->method->GetName()) << L"', line="
          << method->GetInstruction((*stack_frame)->ip)->GetLineNumber() << std::endl;
  }
  if(pos != 0) {
    const long top = pos;
    bool noted = false;
    while(--pos) {
      if(!UnwindShows(pos, top, noted)) {
        continue;
      }
      StackMethod* method = call_stack[pos]->method;
      if(call_stack[pos]->ip > 0 && pos > -1 &&
         method->GetInstruction(call_stack[pos]->ip)->GetLineNumber() > 0) {
        std::wcerr << L"  method: pos=" << pos << L", file="
              << call_stack[pos]->method->GetClass()->GetFileName() << L", name='"
              << MethodFormatter::Format(call_stack[pos]->method->GetName()) << L"', line="
              << method->GetInstruction(call_stack[pos]->ip)->GetLineNumber() << std::endl;
      }
    }
  }
  std::wcerr << L"  ..." << std::endl;
#else
  std::wcerr << L"Unwinding local stack (" << this << L"):" << std::endl;
  std::wcerr << L"  method: pos=" << pos << L", name='"
        << MethodFormatter::Format((*stack_frame)->method->GetName()) << L"'" << std::endl;
  if(pos != 0) {
    const long top = pos;
    bool noted = false;
    while(--pos && pos > -1) {
      if(UnwindShows(pos, top, noted)) {
        std::wcerr << L"  method: pos=" << pos << L", name='"
              << MethodFormatter::Format(call_stack[pos]->method->GetName()) << L"'" << std::endl;
      }
    }
  }
  std::wcerr << L"  ..." << std::endl;
#endif
}

INT64_VALUE Runtime::StackInterpreter::ArrayIndex(StackInstr* instr, size_t* array, const INT64_VALUE size, size_t*& op_stack, size_t*& stack_pos)
{
  // generate index
  INT64_VALUE index = (INT64_VALUE)PopInt(op_stack, stack_pos);
  const long dim = instr->GetOperand();

  // The sizes of dimensions 1 to dim - 1 are read from the array's header, which
  // holds as many as the array has (array[-1]); a count beyond that reads the
  // elements, or past the allocation, as sizes. A one-index access reads none.
  if(dim > 1 && dim > (long)array[-1]) {
    if(TryErrorRecovery(stack_pos, RECOVERED_INDEX_OUT_OF_BOUNDS, L"Array accessed with more indices than it has dimensions")) {
      return -1;
    }
    std::wcerr << L">>> Array accessed with more indices than it has dimensions <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return -1;
#else
    VmExit(1);
#endif
  }

  for(long i = 1; i < dim; ++i) {
    index *= (long)array[i];
    index += (INT64_VALUE)PopInt(op_stack, stack_pos);
  }

#ifdef _DEBUG
  std::wcout << L"  [raw index=" << index << L", raw size=" << size << L"]" << std::endl;
#endif

  // bounds check
  if(index < 0 || index >= size) {
    if(TryErrorRecovery(stack_pos, RECOVERED_INDEX_OUT_OF_BOUNDS, L"Index out of bounds: " + std::to_wstring(index) + L"," + std::to_wstring(size))) {
      return -1;
    }
    std::wcerr << L">>> Index out of bounds: " << index << L"," << size << L" <<<" << std::endl;
    StackErrorUnwind();
#ifdef _NO_HALT
    halt = true;
    return -1;
#else
    VmExit(1);
#endif
  }

  return index;
}

size_t* Runtime::StackInterpreter::CreateStringObject(const std::wstring& value_str, size_t*& op_stack, size_t*& stack_pos)
{
  // create character array
  const long char_array_size = (long)value_str.size();
  const long char_array_dim = 1;
  size_t* char_array = (size_t*)MemoryManager::AllocateArray(static_cast<size_t>(char_array_size) + 1 + ((static_cast<size_t>(char_array_dim) + 2) * sizeof(size_t)),
                                                             CHAR_ARY_TYPE, op_stack, *stack_pos, false);
  // the element count, not the count plus the spare element: every other allocation writes it so, and a
  // count that takes in the spare lets a program store into the array's terminator (common.h)
  char_array[0] = char_array_size;
  char_array[1] = char_array_dim;
  char_array[2] = char_array_size;

  // copy string
  wchar_t* char_array_ptr = (wchar_t*)(char_array + 3);
#ifdef _WIN32
  wcsncpy_s(char_array_ptr, static_cast<rsize_t>(char_array_size) + 1, value_str.c_str(), char_array_size);
#else
  wcsncpy(char_array_ptr, value_str.c_str(), char_array_size);
#endif

  // create 'System.String' object instance
  size_t * str_obj = MemoryManager::AllocateObject(program->GetStringObjectId(), op_stack, *stack_pos, false);
  str_obj[0] = (size_t)char_array;
  str_obj[1] = char_array_size;
  str_obj[2] = char_array_size;

  return str_obj;
}

void Runtime::StackInterpreter::StackErrorUnwind(StackMethod* method)
{
  long pos = (*call_stack_pos);
  std::wcerr << L"Unwinding local stack (" << this << L"):" << std::endl;
  std::wcerr << L"  method: pos=" << pos << L", name='" << MethodFormatter::Format(method->GetName()) << L"'" << std::endl;
  // stops at zero: with an empty call stack (a thread's entry method compiled
  // on entry) the old test never reached it and the walk ran below the array
  const long top = pos;
  bool noted = false;
  while(--pos > 0) {
    if(UnwindShows(pos, top, noted)) {
      std::wcerr << L"  method: pos=" << pos << L", name='" << MethodFormatter::Format(call_stack[pos]->method->GetName()) << L"'" << std::endl;
    }
  }
  std::wcerr << L"  ..." << std::endl;
}

// --jit from the command line. Declared in vm_options.h so the platform mains
// can call it without including the JIT headers.
void Runtime::SetJitAutoThreshold(long threshold)
{
  JitAutoThresholdOverride() = threshold;
}

// --nursery / OBJECK_NURSERY, validated by ParseVmOptions. Applied when the
// interpreter calls MemoryManager::Initialize.
void Runtime::SetNurserySize(size_t size)
{
  MemoryManager::SetNurserySize(size);
}

// --call-depth / OBJECK_CALL_DEPTH, validated by ParseVmOptions. Applied before
// the first call stack is created; every thread's is reserved for it.
static_assert(CALL_DEPTH_MIN == Runtime::CALL_DEPTH_FLAG_MIN && CALL_DEPTH_MAX == Runtime::CALL_DEPTH_FLAG_MAX,
              "call_stack.h and vm_options.h must agree on the --call-depth range");

void Runtime::SetMaxCallDepth(long depth)
{
  if(depth >= CALL_DEPTH_MIN && depth <= CALL_DEPTH_MAX) {
    MaxCallDepthRef() = depth;
  }
}

//
// Thread-fault isolation (docs/research/thread_fault_isolation.md)
//
// By default an error nothing catches ends the process from whichever thread
// raised it. With OBJECK_THREAD_FAULTS=isolate (or --thread-faults=isolate) a
// spawned thread ends alone: the error is reported as before, the thread's
// frames are released, its mutator registration and interpreter go through the
// ordinary thread teardown, the locks it held are released, and the fault is
// kept for Thread->Join to report. The main thread, Runtime->Exit and the
// VM's own internal failures (out of memory, a corrupt program, a failed
// join) still end the process.
//
static std::atomic<int> thread_fault_mode(-1);   // -1 unread, 0 exit, 1 isolate

bool StackInterpreter::ThreadFaultIsolation()
{
  int mode = thread_fault_mode.load(std::memory_order_acquire);
  if(mode < 0) {
    char value[32] = { 0 };
#ifdef _WIN32
    size_t len = 0;
    if(getenv_s(&len, value, sizeof(value), "OBJECK_THREAD_FAULTS")) {
      value[0] = '\0';
    }
#else
    const char* env = getenv("OBJECK_THREAD_FAULTS");
    if(env) {
      strncpy(value, env, sizeof(value) - 1);
    }
#endif
    mode = strcmp(value, "isolate") == 0 ? 1 : 0;
    thread_fault_mode.store(mode, std::memory_order_release);
  }
  return mode == 1;
}

void StackInterpreter::SetThreadFaultIsolation(bool isolate)
{
  thread_fault_mode.store(isolate ? 1 : 0, std::memory_order_release);
}

void StackInterpreter::EnterIsolatedThread()
{
  TryHandlerState& state = TryState();
  state.isolated = true;
  state.fault_reported = false;
  state.faulted = false;
  state.fault_message.clear();
  // depth -1: below every bridge, so a bridge always hands an error outward
  state.stack.assign(1, THREAD_FAULT_IP);
  state.stack_pos.assign(1, 0);
  state.call_stack_pos.assign(1, -1);
  state.locks_held.assign(1, 0);
  state.pos = 1;
  state.recovery_ip = -1;
}

bool StackInterpreter::ThreadEndedInFault(std::wstring& message)
{
  TryHandlerState& state = TryState();
  // an early return from Execute (a method compiled on entry) leaves the sentinel's
  // recovery pending
  state.recovery_ip = -1;
  if(!state.faulted) {
    return false;
  }
  state.faulted = false;
  message = state.fault_message;
  return true;
}

// The report the process-ending path prints, then the frames it unwinds.
void StackInterpreter::ReportThreadFault()
{
  TryHandlerState& state = TryState();
  state.fault_reported = true;

  const RecoveredErrorState& error = RecoveredError();
  std::wstring text = error.message;
  if(error.kind == RECOVERED_RAISED) {
    StackClass* cls = RaisedError().object ? MemoryManager::GetClass(RaisedError().object) : nullptr;
    text = std::wstring(L"Unhandled ") + (cls ? cls->GetName() : L"System.Error") + L": " + text;
  }
  else if(text.empty()) {
    text = L"A runtime library call failed";
  }
  state.fault_message = text;

  std::wcerr << L">>> " << text << L" <<<" << std::endl;
  if(*stack_frame && (*stack_frame)->method) {
    StackErrorUnwind();
  }
}

// Releases what the recovery left: the entry frame. Locks the thread held are
// released here too (see ThreadMutexReleaseAll), so a thread that died inside a
// critical section does not leave the others waiting for it forever.
void StackInterpreter::FinishThreadFault()
{
  while(*call_stack_pos > 0) {
    StackFrame* current = *stack_frame;
    *stack_frame = PopFrame();
    if(current != *stack_frame) {
      ReleaseStackFrame(current);
    }
  }
  if(*stack_frame) {
    ReleaseStackFrame(*stack_frame);
    *stack_frame = nullptr;
  }
  halt = true;

  const size_t released = ThreadMutexReleaseAll();
  if(released) {
    std::wcerr << L"  (released " << released << L" lock(s) the thread held)" << std::endl;
  }
}

// What Join reports, keyed by a number the VM gives each thread it starts and
// never gives twice.
//
// It was keyed by the system's thread id (GetCurrentThreadId, pthread_self),
// which Join derived from the handle it holds, and a thread starting up dropped
// whatever was recorded under its own id. The system gives an id out again once
// its thread can no longer be joined. On Windows that is when the last handle
// closes, and Join read the fault before closing it, so nothing could go wrong
// there (measured: an ended thread's id is not given out in 200,000 starts while
// its handle is open, and within 700 once it is closed). With pthreads it is the
// moment pthread_join returns, which was before Join read the fault: where the
// stack is the C library's (macOS, and Linux when the VM's own stack mapping
// fails) a thread started in that gap by another thread took the same id and
// dropped the fault Join was about to read, or left its own there to be read.
// Forced on Linux (the C library's stacks, the gap held open for 2 ms, two
// threads starting workers meanwhile; thread_fault_join_own.obs): of 600 Joins
// of a faulted thread 157 reported no fault and 368 another thread's.
//
// Join finds the key by the handle it holds: bound when the thread is started,
// as the handle is published in the Thread object, and claimed -- looked up
// and unbound -- BEFORE Join waits, while the handle can only name that thread.
// A handle value is not given out again before its Join closes or joins it.
//
// What the registry holds for a key, and until when:
//   - from RegisterThreadFault (before the thread is created) until the thread
//     ends, an entry that says whether a Join can still come for it: it can
//     while the handle is in a Thread object ("bound") or in the hands of a
//     Join that is waiting ("claimed"), and it cannot once another Execute has
//     overwritten the handle ("abandoned");
//   - after the thread has ended, the entry is kept only if a Join can still
//     come and the thread faulted, or a Join is already waiting, and then only
//     until that Join (TakeThreadFault). A thread that ended without a fault
//     takes its handle's binding with it; a thread started while isolation is
//     off is never in the registry at all (thread_fault_registry.obs,
//     "unjoined" and "plain": 2,000 unjoined threads used to leave 2,000
//     bindings);
//   - of the entries kept for a Join that has not come, at most
//     THREAD_FAULT_RECORD_CAP (see EndThreadFault). An abandoned
//     thread's entry goes when the thread ends, its message with it. It used
//     to be the other way about: the restart dropped the binding, and when the
//     earlier run faulted afterwards its message was stored under a key no
//     Join could ask for, one for good per such thread
//     (thread_fault_registry.obs, "abandoned": 200 repetitions left 200).
//
// The Thread object's handle slot is read and written under the same lock as
// the bindings (PublishThreadHandle, TakeThreadHandle). Execute and Join of one
// object from two threads each read the slot and then stored into it, with
// nothing between them: a Join could empty a slot that an Execute had just
// filled (on Windows the interpreter's Join did so after its wait, so any
// restart during the wait was wiped), and the thread whose handle was lost was
// never joined and its fault never read (thread_restart_join.obs). No thread
// parks while it holds the lock, so the object cannot move under it.
static std::mutex thread_fault_lock;
struct ThreadFaultEntry {
  size_t handle = 0;        // the handle it is bound to in a Thread object, or 0
  bool claimed = false;     // a Join took the handle and will ask for the outcome
  bool abandoned = false;   // the handle was overwritten: no Join will ever ask
  bool ended = false;       // the thread has reported how it ended
  bool faulted = false;
  std::wstring message;     // the fault, once ended
};
static std::unordered_map<size_t, ThreadFaultEntry>& ThreadFaults()
{
  static std::unordered_map<size_t, ThreadFaultEntry> faults;   // key -> entry
  return faults;
}
static std::unordered_map<size_t, size_t>& ThreadFaultKeys()
{
  static std::unordered_map<size_t, size_t> keys;   // handle -> key
  return keys;
}
// The keys of the entries that are only waiting for a Join that may never
// come: ended, faulted, not claimed, not abandoned. These are the registry's
// one open-ended part -- a program that starts faulting threads and never joins
// them adds one per thread -- so there are at most THREAD_FAULT_RECORD_CAP of
// them. Keys rise with each start, so the first is the oldest.
static std::set<size_t>& ThreadFaultsUnjoined()
{
  static std::set<size_t> unjoined;
  return unjoined;
}
static size_t thread_faults_dropped = 0;
// Test hook (OBJECK_THREAD_FAULT_STATS): the most records that were ever waiting
// for a Join at once, counted from the entries themselves and not from the set
// above, so that it can show the cap was exceeded if the bookkeeping were wrong.
static size_t thread_faults_peak = 0;
static bool ThreadFaultStatsWanted()
{
  // (read as OBJECK_THREAD_FAULTS is: the debugger's build of this file has no JIT helpers)
  static const bool wanted = [] {
#ifdef _WIN32
    char value[8] = { 0 };
    size_t len = 0;
    return !getenv_s(&len, value, sizeof(value), "OBJECK_THREAD_FAULT_STATS") && len > 0;
#else
    return getenv("OBJECK_THREAD_FAULT_STATS") != nullptr;
#endif
  }();
  return wanted;
}
// what the Join of a thread whose record was dropped reports
static const wchar_t* const THREAD_FAULT_DROPPED =
  L"Thread fault record dropped: the thread ended in an uncaught error, but too many faulted threads were left unjoined to keep its message";
static std::atomic<size_t> thread_fault_next_key(1);
static std::atomic<size_t> thread_fault_count(0);
static std::wstring last_thread_fault;

size_t StackInterpreter::RegisterThreadFault()
{
  const size_t key = thread_fault_next_key.fetch_add(1, std::memory_order_relaxed);
  std::lock_guard<std::mutex> guard(thread_fault_lock);
  ThreadFaults()[key];
  return key;
}

//
// A thread whose handle another Execute of the same Thread object overwrote
//
// The handle in the Thread object is the one way a program can join a thread.
// When Execute stores a new one over it (PublishThreadHandle), the earlier
// thread can never be joined, and until v2026.11.4 nothing else let go of it
// either: on Windows its handle stayed open, a kernel object for every
// restart, and on POSIX it stayed a joinable thread that nobody would join, so
// on Linux its stack stayed mapped (two mappings for every restart, against a
// limit of 65,530 a process). A worker object restarted for each job without
// a Join lost one for each job until the process ended, and joining the last
// run gave none of the earlier ones back (thread_restart_unjoined.obs: 300
// restarts left 598 mappings on Linux and 300 handles on Windows).
//
// Publication hands the replaced handle to its caller, and nobody else has it:
// a Join takes the handle out of the object before it waits (TakeThreadHandle),
// so a handle still in the object is in no Join's hands. What is done with it:
//   - Windows: the handle is closed. The thread runs on to its end; the system
//     frees it when it gets there.
//   - Linux with glibc: the thread is joined, but never waited for. It is kept
//     in a list, and each thread start (this one included) joins those in the
//     list that have ended (pthread_tryjoin_np) and frees the stacks the VM
//     mapped for them (ThreadStacks). A detach would not do: the stack is the
//     VM's mapping, which must outlive the thread and which only a join tells
//     the VM it may unmap. So what stays is the threads that are still running,
//     and those that ended after the program's last thread start.
//   - elsewhere (macOS, the BSDs, Linux with another libc): the thread is
//     detached, and the system frees it when it ends, its stack included: the
//     VM maps no stacks of its own there (OBJECK_VM_THREAD_STACKS, call_stack.h).
//     It did on every Linux, while only glibc got the join above: with musl a
//     replaced thread was detached, counted as reclaimed, and its stack stayed.
//
// Not covered, and not changed: a Thread object that is neither joined nor
// started again. Its handle is still in the object, where a Join may yet come
// for it, so the VM cannot let go of the thread; its stack or handle stays
// until exit (docs/FEATURES.md, "Threading with Mutexes", says so).
//
static std::atomic<size_t> replaced_threads(0);    // handles overwritten by an Execute
static std::atomic<size_t> reclaimed_threads(0);   // of those, let go of (closed, joined, detached)
#if defined(OBJECK_VM_THREAD_STACKS)
static std::atomic<size_t> replaced_threads_waiting(0);
static std::mutex& ReplacedThreadsLock()
{
  static std::mutex* lock = new std::mutex;
  return *lock;
}
static std::vector<pthread_t>& ReplacedThreads()
{
  static std::vector<pthread_t>* threads = new std::vector<pthread_t>;   // replaced, not yet ended
  return *threads;
}
#endif

void StackInterpreter::ReleaseReplacedThread(size_t handle)
{
  if(handle) {
    replaced_threads.fetch_add(1, std::memory_order_relaxed);
  }
#ifdef _WIN32
  if(handle && CloseHandle((HANDLE)handle)) {
    reclaimed_threads.fetch_add(1, std::memory_order_relaxed);
  }
#elif defined(OBJECK_VM_THREAD_STACKS)
  // nothing replaced now and nothing waiting: the usual thread start
  if(!handle && replaced_threads_waiting.load(std::memory_order_relaxed) == 0) {
    return;
  }

  std::vector<pthread_t> ended;
  {
    std::lock_guard<std::mutex> guard(ReplacedThreadsLock());
    std::vector<pthread_t>& waiting = ReplacedThreads();
    if(handle) {
      waiting.push_back((pthread_t)handle);
    }
    size_t kept = 0;
    for(size_t i = 0; i < waiting.size(); ++i) {
      void* status;
      const int joined = pthread_tryjoin_np(waiting[i], &status);
      if(joined == 0) {
        ended.push_back(waiting[i]);
      }
      else if(joined == EBUSY) {
        // still running: asked again at the next thread start
        waiting[kept++] = waiting[i];
      }
      // any other answer: not a thread that can be joined, and not asked again
    }
    waiting.resize(kept);
    replaced_threads_waiting.store(kept, std::memory_order_relaxed);
  }
  for(size_t i = 0; i < ended.size(); ++i) {
    // the stack the VM allocated for it (ProcessAsyncMethodCall)
    ThreadStacks::Release(ended[i]);
    reclaimed_threads.fetch_add(1, std::memory_order_relaxed);
  }
#else
  if(handle && pthread_detach((pthread_t)handle) == 0) {
    reclaimed_threads.fetch_add(1, std::memory_order_relaxed);
  }
#endif
}

// a Thread object holds its thread by a handle (handle_table.h); the thread's own is what
// the registry and everything below know it by
static constexpr HandleTable::Kind THREAD_HANDLE = HandleKind("vm.thread");

size_t StackInterpreter::PublishThreadHandle(size_t* slot, size_t handle, size_t fault_key)
{
  std::lock_guard<std::mutex> guard(thread_fault_lock);
  size_t replaced;
  if(!HandleSlot::Close(THREAD_HANDLE, HandleSlot::Take(slot), &replaced)) {
    replaced = 0;
  }
  if(replaced) {
    // never to be joined: its binding goes now, and its entry now if the thread
    // has ended, else when it does (EndThreadFault)
    const auto bound = ThreadFaultKeys().find(replaced);
    if(bound != ThreadFaultKeys().end()) {
      const auto entry = ThreadFaults().find(bound->second);
      if(entry != ThreadFaults().end()) {
        if(entry->second.ended) {
          ThreadFaultsUnjoined().erase(bound->second);
          ThreadFaults().erase(entry);
        }
        else {
          entry->second.abandoned = true;
          entry->second.handle = 0;
        }
      }
      ThreadFaultKeys().erase(bound);
    }
  }
  // Bound only while there is something a Join could read: not for a thread
  // started with isolation off (key 0), nor for one that has already ended
  // without a fault (no entry). A Join that finds no binding reports no fault.
  const auto entry = fault_key ? ThreadFaults().find(fault_key) : ThreadFaults().end();
  if(entry != ThreadFaults().end()) {
    entry->second.handle = handle;
    ThreadFaultKeys()[handle] = fault_key;
  }
  HandleSlot::Store(slot, HandleTable::Open(THREAD_HANDLE, handle));
  return replaced;
}

size_t StackInterpreter::TakeThreadHandle(size_t* slot, size_t& fault_key)
{
  std::lock_guard<std::mutex> guard(thread_fault_lock);
  size_t handle;
  if(!HandleSlot::Close(THREAD_HANDLE, HandleSlot::Take(slot), &handle)) {
    handle = 0;
  }
  fault_key = 0;
  if(handle) {
    const auto found = ThreadFaultKeys().find(handle);
    if(found != ThreadFaultKeys().end()) {
      fault_key = found->second;
      ThreadFaultKeys().erase(found);
      const auto entry = ThreadFaults().find(fault_key);
      if(entry != ThreadFaults().end()) {
        entry->second.claimed = true;
        entry->second.handle = 0;
        // a Join has it now: no longer one of the records that may wait for ever
        ThreadFaultsUnjoined().erase(fault_key);
      }
    }
  }
  return handle;
}

// A thread the VM started has run to its end, by a fault or not.
void StackInterpreter::EndThreadFault(size_t key, bool faulted, const std::wstring& message)
{
  std::lock_guard<std::mutex> guard(thread_fault_lock);
  if(faulted) {
    last_thread_fault = message;
    thread_fault_count.fetch_add(1, std::memory_order_relaxed);
  }

  const auto found = ThreadFaults().find(key);
  if(found == ThreadFaults().end()) {
    return;
  }
  ThreadFaultEntry& entry = found->second;
  if(entry.abandoned || (!faulted && !entry.claimed)) {
    // Nothing will ask, or there is nothing to tell: the entry goes, and no
    // message is kept. So does the binding of its handle, which used to stay
    // until a Join that for most threads never comes: a server that starts a
    // thread per request and joins none of them kept one binding per request.
    // (A Join that does come later for a thread that ended without a fault
    // finds no binding, which is what "no fault" reads as.)
    if(entry.handle) {
      ThreadFaultKeys().erase(entry.handle);
    }
    ThreadFaults().erase(found);
    return;
  }
  // Kept for the Join that is waiting, or for one that may still come.
  entry.ended = true;
  entry.faulted = faulted;
  entry.message = message;
  if(entry.claimed) {
    return;
  }

  // One that may still come, and may never: a program that starts faulting
  // threads and joins none of them would add a record per thread for the life
  // of the process, so only the newest THREAD_FAULT_RECORD_CAP are kept. The
  // oldest goes, binding and message. Its Join still learns that the thread
  // faulted, from the thread's exit status, and reports THREAD_FAULT_DROPPED:
  // never "no fault", which is what the cap this registry once had (clear
  // everything at 4096) made 4096 Joins read.
  ThreadFaultsUnjoined().insert(key);
  if(ThreadFaultsUnjoined().size() > THREAD_FAULT_RECORD_CAP) {
    const size_t oldest = *ThreadFaultsUnjoined().begin();
    ThreadFaultsUnjoined().erase(ThreadFaultsUnjoined().begin());
    const auto dropped = ThreadFaults().find(oldest);
    if(dropped != ThreadFaults().end()) {
      if(dropped->second.handle) {
        ThreadFaultKeys().erase(dropped->second.handle);
      }
      ThreadFaults().erase(dropped);
    }
    if(++thread_faults_dropped == 1) {
      // said once, when it starts; the count is printed when Main returns
      std::wcerr << std::dec << L"[thread-faults] unjoined worker faults are being dropped (cap " << THREAD_FAULT_RECORD_CAP
                 << L"): Join the threads a program starts, or their fault messages are lost" << std::endl;
    }
  }

  // The record was added and the oldest dropped in this one critical section, so
  // no thread ever sees more than the cap. The hook checks that the slow way.
  if(ThreadFaultStatsWanted()) {
    size_t waiting = 0;
    for(const auto& each : ThreadFaults()) {
      if(each.second.ended && each.second.faulted && !each.second.claimed && !each.second.abandoned) {
        ++waiting;
      }
    }
    if(waiting > thread_faults_peak) {
      thread_faults_peak = waiting;
    }
  }
}

std::wstring& StackInterpreter::JoinedThreadFault()
{
  static thread_local std::wstring fault;
  return fault;
}

// Join found the thread: its fault, if it had one, is what this thread's
// Runtime->GetProperty("runtime.thread.join.fault") now reads. `faulted` is
// the thread's own exit status. With no entry it tells a thread that ended
// without a fault (nothing was kept) from one whose record was dropped at the
// cap, which must not read as "no fault".
void StackInterpreter::TakeThreadFault(size_t key, bool faulted)
{
  std::lock_guard<std::mutex> guard(thread_fault_lock);
  auto found = ThreadFaults().find(key);
  if(found != ThreadFaults().end()) {
    JoinedThreadFault() = found->second.faulted ? found->second.message : std::wstring();
    ThreadFaults().erase(found);
  }
  else if(faulted) {
    JoinedThreadFault() = THREAD_FAULT_DROPPED;
  }
  else {
    JoinedThreadFault().clear();
  }
}

void StackInterpreter::ReportThreadFaultRegistry()
{
  const bool report = ThreadFaultStatsWanted();
  if(report) {
    // The test hook's count of replaced threads let go of is read after Main has
    // returned, when the last of them may be a moment from gone: on Linux they
    // are joined as they end, so ask until none is running or a second has passed.
#if defined(OBJECK_VM_THREAD_STACKS)
    for(int i = 0; i < 100; ++i) {
      ReleaseReplacedThread(0);
      if(replaced_threads_waiting.load(std::memory_order_relaxed) == 0) {
        break;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
#endif
  }
  std::lock_guard<std::mutex> guard(thread_fault_lock);
  if(thread_faults_dropped) {
    // not a test hook: a program that lost fault messages is told how many
    // (std::dec: a stack report before this may have left the stream in hex)
    std::wcerr << std::dec << L"[thread-faults] " << thread_faults_dropped << L" unjoined worker faults dropped (cap "
               << THREAD_FAULT_RECORD_CAP << L")" << std::endl;
  }
  if(report) {
    std::wcerr << std::dec << L"[thread-faults] records=" << ThreadFaults().size() << L" handles=" << ThreadFaultKeys().size()
               << L" dropped=" << thread_faults_dropped << L" peak=" << thread_faults_peak
               // Thread objects started again over a handle nothing had joined, and how many of
               // those earlier threads the VM has let go of (ReleaseReplacedThread)
               << L" restarted=" << replaced_threads.load(std::memory_order_relaxed)
               << L" reclaimed=" << reclaimed_threads.load(std::memory_order_relaxed) << std::endl;
  }
}

size_t StackInterpreter::ThreadFaultCount()
{
  return thread_fault_count.load(std::memory_order_relaxed);
}

std::wstring StackInterpreter::LastThreadFault()
{
  std::lock_guard<std::mutex> guard(thread_fault_lock);
  return last_thread_fault;
}

// --thread-faults / OBJECK_THREAD_FAULTS, validated by ParseVmOptions
void Runtime::SetThreadFaults(bool isolate)
{
  StackInterpreter::SetThreadFaultIsolation(isolate);
}
