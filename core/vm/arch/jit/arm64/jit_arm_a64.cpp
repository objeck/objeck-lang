/**
 * JIT compiler for ARMv8 architecture (Apple Silicon and Linux ARM 64-bit)
 *
 * Copyright (c) 2020-2024, Randy Hollines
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
 * - Neither the name of the Objeck team nor the names of its
 * contributors may be used to endorse or promote products derived
 * from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED
 * TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 *  PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
 * LIABILITY, WHETHER IN CONTRACT, STRICT LIABILSITY, OR TORT (INCLUDING
 * NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "jit_arm_a64.h"
#include "../../ref_map.h"
#include <unordered_map>
#include <mutex>

#include <bitset>
#include <cstddef>

using namespace Runtime;

// defined below, next to Compile(); PlanPinRegions reports pinned loops through it
static bool JitReportEnabled();

PageManager* JitArm64::page_manager;

void JitArm64::Initialize(StackProgram* p) {
  JitCompiler::Initialize(p);
  page_manager = new PageManager;
}

// setup of stack frame
// The frame's entry, shared by both prologues (JIT_CALLING_CONVENTION_DESIGN.md
// section 12): sub sp; for the bridge entry the eleven values of jit_fun_ptr
// into their slots, for the native entry the constant pool's address, which
// it is not passed; the D8-D15 save; X19 saved and loaded with &stw_active.
// The frame's layout is computed in Compile().
void JitArm64::EmitFrameEntry(bool bridge) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << (bridge ? L": [<prolog: bridge entry>]" : L": [<prolog: native entry>]") << std::endl;
#endif
  if(bridge) {
    // the bridge entry's three stack values, read before sp moves
    AddMachineCode(0xF94003E8); // ldr x8, [sp, #0]
    AddMachineCode(0xF94007E9); // ldr x9, [sp, #8]
    AddMachineCode(0xF9400BEA); // ldr x10, [sp, #16]
  }
  EmitFrameAdjust(frame_size, true);            // sub sp, sp, #frame_size

  if(bridge) {
    static const uint32_t setup_code[] = {
      0xf9002fe0, // str x0, [sp, #88]
      0xf9002be1, // str x1, [sp, #80]
      0xf90027e2, // str x2, [sp, #72]
      0xf90023e3, // str x3, [sp, #64]
      0xf9001fe4, // str x4, [sp, #56]
      0xf9001be5, // str x5, [sp, #48]
      0xf90017e6, // str x6, [sp, #40]
      0xf90013e7, // str x7, [sp, #32]
      0xf9000fe8, // str x8, [sp, #24]
      0xf9000be9, // str x9, [sp, #16]
      0xF90033Ea  // str x10, [sp, #96]
    };
    for(size_t i = 0; i < sizeof(setup_code) / sizeof(uint32_t); ++i) {
      AddMachineCode(setup_code[i]);
    }
  }
  else {
    // move_imm_reg falls back to the constant pool for a wide constant, and
    // reaches the pool through this slot, so its address goes in first and
    // without it
    move_imm64_reg((int64_t)ints, X9);
    move_reg_mem(X9, INT_CONSTS, SP);
  }

  EmitFpSaveBlock();

  // Save callee-saved X19 and cache &stw_active in it once per method (restored in
  // the epilog). Each loop back-edge's GC safepoint poll then becomes a 2-instr
  // `ldarb W11,[X19]; cbz` instead of re-materializing the 64-bit &stw_active
  // address (movz + 3x movk) every poll. Mirror of the AMD64 R12 caching.
  // The save slot is the frame's top word (frame_size - 8), above the locals,
  // the frame record block and the outgoing area, none of which reach it: the
  // fixed slots and the locals are written by callbacks or zeroed by
  // RegisterRoot, the record and the area by the entries and the call sites.
  const long stw_save_off = frame_size - (long)sizeof(size_t);
  move_reg_mem(X19, stw_save_off, SP);                              // str x19, [sp, #stw_save_off]
  move_imm_reg((size_t)MemoryManager::StwActiveAddr(), X19);         // X19 = &stw_active

  // F3: save the callee-saved registers loop locals are pinned in (the same
  // slots are reloaded in every epilogue)
  EmitPinSave(true);
}

// X20..X20+pin_count-1 to or from their frame slots, below X19's. Callee-saved,
// so nothing between the prologue and an epilogue needs to preserve them: every
// callback, native call and safepoint park returns them as it found them, and a
// compiled callee that pins saves and restores them in its own frame.
void JitArm64::EmitPinSave(bool store) {
  for(int i = 0; i < pin_count; ++i) {
    if(store) {
      move_reg_mem(PinRegister(i), pin_save_base - (long)sizeof(size_t) * i, SP);
    }
    else {
      move_mem_reg(pin_save_base - (long)sizeof(size_t) * i, SP, PinRegister(i));
    }
  }
}

// Callee-saved D8-D15, which the pool hands out after D0-D7 (GetFpRegister).
// A method that never takes one leaves them untouched, so Compile() turns
// each prologue's block and every epilogue's restore into a branch over
// itself once the body is emitted (fp_callee_saved_used). The slots are above
// the spill slots and outside the zeroing.
void JitArm64::EmitFpSaveBlock() {
  fp_save_indices.push_back(code_index);
  // str d8..d15, [sp, #SAVE_D8..SAVE_D15]: the slots come from the layout
  for(int i = 0; i < JitFrameLayout::SAVE_AREA_WORDS; ++i) {
    const long slot = SAVE_D8 + i * (long)sizeof(size_t);
    AddMachineCode(0xFD000000 | ((uint32_t)(slot / 8) << 10) | (31u << 5) | (uint32_t)(8 + i));
  }
}

// The bridge entry at offset 0, what JitRuntime::Execute calls: the eleven
// values of jit_fun_ptr, the arguments on the operand stack, a frame record
// the caller made. Ends with a branch to the join, RegisterRoot.
void JitArm64::EmitBridgePrologue(long params, Register top, long& join_patch) {
  EmitFrameEntry(true);
  // the entry kind RTRN tests: 0, the bridge
  str_xzr_mem(rec_base + REC_KIND, SP);
  if(params > 0) {
    // top = &op_stack[count], then the arguments come off the count; they
    // stay in place for ProcessParameters, and nothing between here and its
    // stores can park (the collector reads the operand stack up to the count)
    move_mem_reg(OP_STACK, SP, top);
    move_mem_reg(OP_STACK_POS, SP, X10);
    move_mem_reg(0, X10, X11);
    add_shifted_reg_reg(X11, 3, top);
    sub_imm_reg(params, X11);
    move_reg_mem(X11, 0, X10);
  }
  join_patch = code_index;
  AddMachineCode(B_INSTR);                      // b join
}

// The native entry, what a compiled caller calls (EmitNativeCall): self in
// X0, the caller's stack pointer in X1 (its four stack pointers are copied
// from that frame), the end of the caller's outgoing area in X2 (the
// arguments sit below it, the last one nearest). The method's ids and class
// memory are constants; the frame record is built in this frame (rec_base)
// and pushed on the call stack. Falls through to the join.
void JitArm64::EmitNativePrologue(long params, Register top) {
  static const long FR_METHOD = (long)offsetof(StackFrame, method);
  static const long FR_MEM = (long)offsetof(StackFrame, mem);
  static const long FR_IP = (long)offsetof(StackFrame, ip);
  static const long FR_JIT_CALLED = (long)offsetof(StackFrame, jit_called);
  static const long FR_JIT_MEM = (long)offsetof(StackFrame, jit_mem);
  static const long FR_JIT_OFFSET = (long)offsetof(StackFrame, jit_offset);
  static const long FR_JIT_INST_MEM = (long)offsetof(StackFrame, jit_inst_mem);
  static_assert(sizeof(StackFrame) <= REC_MEM, "the frame record block holds a StackFrame before its mem words");
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"NATIVE_ENTRY" << std::endl;
  assert(top != X1 && top != X2);
#endif
  native_entry_offset = code_index;
  EmitFrameEntry(false);

  // self and the caller's stacks first: X1 and X2 are needed only here, and
  // a wide immediate below may take a pool register for a moment
  move_reg_mem(X0, INSTANCE_MEM, SP);
  move_reg_mem(X0, rec_base + REC_MEM, SP);                  // the record's mem[0] = self
  static const long ctx_slots[] = { OP_STACK, OP_STACK_POS, CALL_STACK, CALL_STACK_POS };
  for(const long slot : ctx_slots) {
    move_mem_reg(slot, X1, X9);
    move_reg_mem(X9, slot, SP);
  }
  move_reg_reg(X2, XS2);                                     // the arguments' end, in x17 until the join

  // the method's own constants
  move_imm_reg(method->GetClass()->GetId(), X9);
  move_reg_mem(X9, CLS_ID, SP);
  move_imm_reg(method->GetId(), X9);
  move_reg_mem(X9, MTHD_ID, SP);
  move_imm_reg((int64_t)method->GetClass()->GetClassMemory(), X9);
  move_reg_mem(X9, CLASS_MEM, SP);

  // the frame record: method, mem = &mem[0], ip = -1, jit_called = false,
  // jit_mem = 0 (RegisterRoot sets it), jit_offset = 0, jit_inst_mem = 0,
  // mem[1] = 0; the entry kind RTRN tests, 1. A `long` is four bytes on
  // Windows ARM64 and eight elsewhere, so ip and jit_offset are stored by
  // their size (load_long, store_long).
  move_imm_reg((int64_t)method, X9);
  move_reg_mem(X9, rec_base + FR_METHOD, SP);
  add_sp_imm_reg(rec_base + REC_MEM, X9);
  move_reg_mem(X9, rec_base + FR_MEM, SP);
  move_imm_reg(-1, X9);
  store_long(X9, rec_base + FR_IP, SP);
  emit_ldst_imm(0x39000000, 1, rec_base + FR_JIT_CALLED, SP, SP);   // strb wzr: jit_called = false
  str_xzr_mem(rec_base + FR_JIT_MEM, SP);
  store_long_zero(rec_base + FR_JIT_OFFSET, SP);
  str_xzr_mem(rec_base + FR_JIT_INST_MEM, SP);
  str_xzr_mem(rec_base + REC_MEM + (long)sizeof(size_t), SP);
  move_imm_reg(1, X9);
  move_reg_mem(X9, rec_base + REC_KIND, SP);

  // push it: call_stack[pos] = &record, then pos + 1 with a release store --
  // PushFrame's order and its fence. The record is scanned only once this
  // thread parks, which it cannot do before RegisterRoot fills jit_mem.
  move_mem_reg(CALL_STACK, SP, X9);
  move_mem_reg(CALL_STACK_POS, SP, X10);
  load_long(0, X10, X11);
  add_sp_imm_reg(rec_base, X12);
  str_base_index_reg(X12, X9, X11);
  add_imm_reg(1, X11);
  stlr_reg_mem(X11, X10, sizeof(long) == 4);

  // where RegisterRoot and the self reload after a callback or a park look
  add_sp_imm_reg(rec_base + FR_JIT_MEM, X9);
  move_reg_mem(X9, JIT_MEM, SP);
  add_sp_imm_reg(rec_base + FR_JIT_OFFSET, X9);
  move_reg_mem(X9, JIT_OFFSET, SP);

  // the arguments end where the caller said
  if(params > 0) {
    move_reg_reg(XS2, top);
  }
}

// tear down of stack frame
void JitArm64::Epilog() {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [<epilog>]" << std::endl;
#endif

  epilog_index = code_index;

  // nominal
  uint32_t op_code = B_INSTR;
  op_code |= 9;
  AddMachineCode(op_code);

  // nullptr deref
  move_imm_reg(-1, X0);
  op_code = B_INSTR;
  op_code |= 8;
  AddMachineCode(op_code);

  // under bounds
  move_imm_reg(-2, X0);
  op_code = B_INSTR;
  op_code |= 6;
  AddMachineCode(op_code);

  // over bounds
  move_imm_reg(-3, X0);
  op_code = B_INSTR;
  op_code |= 4;
  AddMachineCode(op_code);

  // divide by zero
  move_imm_reg(-4, X0);
  op_code = B_INSTR;
  op_code |= 2;
  AddMachineCode(op_code);

  move_imm_reg(0, X0);

  // This method's own frame record comes off the call stack here, if it pushed
  // one -- the first instruction of the teardown, which is still
  // epilog_index + 10, so the hand-computed offsets above are unaffected.
  // EmitNativePrologue pushes the record and sets REC_KIND = 1; the bridge
  // prologue sets REC_KIND = 0 and the interpreter pops that one. RTRN used to
  // do this, but a guard stub never reaches RTRN, so a natively entered method
  // that failed left the record registered and call_stack_pos too high, and
  // StackErrorUnwind then walked entries that are not frames (#925). The
  // nominal return falls through to this point (from `mov x0, 0` at +9) and
  // every error handler branches to it, so one test covers all of them.
  //
  // X0 holds the status and is untouched; X9-X11 are scratch. SP has not moved
  // yet, so rec_base and CALL_STACK_POS are still valid, and X19 is restored
  // just below -- this does not use it.
  move_mem_reg(rec_base + REC_KIND, SP, X9);
  const long no_rec_patch = code_index;
  AddMachineCode(0xB4000000 | X9);                                 // cbz x9, skip
  move_mem_reg(CALL_STACK_POS, SP, X10);
  load_long(0, X10, X11);
  sub_imm_reg(1, X11);
  store_long(X11, 0, X10);
  PatchBranch(no_rec_patch, code_index);

  // Restore callee-saved X19 (cached &stw_active) from the top-of-frame slot the
  // prologue used. Emitted here, before the teardown block, so it is reached by both
  // the nominal fall-through and every error-exit branch above (which all target the
  // first teardown instruction). Done before `add sp` so the offset is still valid.
  const long stw_save_off = frame_size - (long)sizeof(size_t);
  move_mem_reg(stw_save_off, SP, X19);                             // ldr x19, [sp, #stw_save_off]
  EmitPinSave(false);                                              // X20.. the loops pinned locals in
  // Restore callee-saved D8-D15. Every RTRN emits its own epilogue, so every
  // restore block is recorded; Compile() patches each one, with the
  // prologue's save, into a branch over itself when the method never took
  // one of these registers.
  fp_restore_indices.push_back(code_index);
  // ldr d8..d15, [sp, #SAVE_D8..SAVE_D15]
  for(int i = 0; i < JitFrameLayout::SAVE_AREA_WORDS; ++i) {
    const long slot = SAVE_D8 + i * (long)sizeof(size_t);
    AddMachineCode(0xFD400000 | ((uint32_t)(slot / 8) << 10) | (31u << 5) | (uint32_t)(8 + i));
  }
  EmitFrameAdjust(frame_size, false);         // add sp, sp, #frame_size
  AddMachineCode(0xd65f03c0);                 // ret
}

// sub sp, sp, #size (is_sub) or add sp, sp, #size, the immediate computed
// exactly. The old template held 96 in its immediate field and the frame size
// was ORed onto it, so a frame whose size had bits 5 or 6 clear was
// over-allocated by up to 96 bytes -- harmless while nothing below the locals
// was addressed from the size, which the native entry's outgoing area will
// be -- and a frame past 4 KB overflowed into the shift bit. Past 4095 bytes
// the size goes through X11, scratch and dead at both ends of a method.
void JitArm64::EmitFrameAdjust(long size, bool is_sub) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [" << (is_sub ? L"sub" : L"add") << L" sp, sp, #" << size << L"]" << std::endl;
#endif
  if(size >= 0 && size <= 4095) {
    uint32_t op_code = is_sub ? 0xD10003FF : 0x910003FF;
    op_code |= (uint32_t)size << 10;
    AddMachineCode(op_code);
  }
  else {
    move_imm_reg(size, X11);
    AddMachineCode((is_sub ? 0xCB2063FF : 0x8B2063FF) | ((uint32_t)X11 << 16));   // sub/add sp, sp, x11 (extended, uxtx)
  }
}

// register with memory manager
void JitArm64::RegisterRoot() {
  const size_t mem_offset = RED_ZONE + sizeof(size_t);
  size_t offset = local_space - TMP_D3;
  if(realign_stack) {
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"*** Realign Stack ***" << std::endl;
#endif
    offset += sizeof(size_t);
  }

  RegisterHolder* holder = GetRegister();
  RegisterHolder* mem_holder = GetRegister();

  move_sp_reg(holder->GetRegister());
  add_imm_reg(mem_offset, holder->GetRegister());

  // set JIT memory pointer to stack
  move_mem_reg(JIT_MEM, SP, mem_holder->GetRegister());
  move_reg_mem(holder->GetRegister(), 0, mem_holder->GetRegister());

  // set JIT offset value
  move_mem_reg(JIT_OFFSET, SP, mem_holder->GetRegister());
  move_imm_mem((long)offset, 0, mem_holder->GetRegister());

  // clean up
  ReleaseRegister(mem_holder);
  ReleaseRegister(holder);

  // Zero the frame: the reference spill slots TMP_REF_0..5, the RED_ZONE
  // word and the locals through zero_end (local_space + 8, or + 16 when the
  // frame was realigned: the bound the loop had), which the layout makes one
  // range (jit_frame_layout.h). Those are every word the collector reads
  // from this frame beside self, so none can carry what an earlier method
  // entered at the same stack pointer left there. The value and scratch
  // slots are never read by the collector and are not zeroed, except under
  // OBJECK_GC_ROOTS=audit, whose value-slot check must not see stale words.
  // The D8-D15 save area sits below TMP_REF_0, outside the range: the loop
  // once ran through it and returned zeros in the caller's callee-saved
  // float registers. Straight stores, two words each, while stp's
  // displacement (504 from SP) reaches; a loop for the rest.
  const long zero_end = (long)local_space + (long)sizeof(size_t) + (realign_stack ? (long)sizeof(size_t) : 0);
  const long zero_words = (zero_end - TMP_REF_0) / (long)sizeof(size_t) + 1;
  static const bool zero_value_slots = []() {
    std::string roots;
    return JitEnvFlag("OBJECK_GC_ROOTS", &roots) && roots == "audit";
  }();
  if(zero_value_slots) {
    EmitZeroWords(TMP_VAL_0, JitFrameLayout::TMP_VAL_SLOTS, SP);
  }
  if(TMP_REF_0 + (zero_words - 1) * (long)sizeof(size_t) <= 504) {
    EmitZeroWords(TMP_REF_0, zero_words, SP);
  }
  else {
    RegisterHolder* start_reg = GetRegister();
    RegisterHolder* end_reg = GetRegister();
    move_sp_reg(start_reg->GetRegister());
    add_imm_reg(TMP_REF_0, start_reg->GetRegister());
    move_sp_reg(end_reg->GetRegister());
    add_imm_reg(zero_end, end_reg->GetRegister());
    // while(start <= end) { *start = 0; start += 8; }
    cmp_reg_reg(start_reg->GetRegister(), end_reg->GetRegister());
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"  " << (++instr_count) << L": [b.lt +4]" << std::endl;
#endif
    AddMachineCode(0x5400008B);                      // b.lt past the three below
    str_xzr_mem(0, start_reg->GetRegister());
    add_imm_reg(sizeof(size_t), start_reg->GetRegister());
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"  " << (++instr_count) << L": [b -4]" << std::endl;
#endif
    AddMachineCode(0x17000000 | (-4 & 0x00ffffff));  // back to the cmp
    ReleaseRegister(end_reg);
    ReleaseRegister(start_reg);
  }
}

void JitArm64::ProcessParameters(long params, Register top) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"CALLED_PARMS: regs=" << aval_regs.size() << endl;
#endif
  if(params < 1) {
    return;
  }

  // The arguments sit below `top`, the last one nearest it: the operand
  // stack's top when the bridge entry set it (its prologue dropped them from
  // the count already), or the end of the caller's outgoing area when the
  // native entry did (EmitNativePrologue). Each is read at a fixed
  // displacement below it; the operand stack is not touched here.
  // ldur's displacement is nine bits, so past 32 words top steps down
  long words = 0;
  long base_words = 0;
  auto arg_offset = [&](long word) -> long {
    while((word - base_words) * (long)sizeof(size_t) > 256) {
      sub_imm_reg(256, top);
      base_words += 32;
    }
    return -(word - base_words) * (long)sizeof(size_t);
  };

  for(long i = 0; i < params; ++i) {
    StackInstr* instr = method->GetInstruction(instr_index++);
    instr->SetOffset(code_index);

    // A parameter may arrive as STOR_* (pop into slot) or, when the optimizer
    // keeps the incoming arg on the stack to reuse it directly (e.g. forwarding
    // a param into a call: `f(x)` with x a param), as COPY_* (store to slot AND
    // leave on the working stack). COPY_* must route to ProcessCopy, not
    // ProcessStore. An int COPY_LOCL_INT_VAR param must also be classified as
    // int here, not fall through to the float else-branch (which would read it
    // into an FP reg and crash). Mirrors the AMD64 fix.
    if(instr->GetType() == STOR_LOCL_INT_VAR || instr->GetType() == STOR_CLS_INST_INT_VAR ||
       instr->GetType() == COPY_LOCL_INT_VAR || instr->GetType() == COPY_CLS_INST_INT_VAR) {
      words++;
      RegisterHolder* dest_holder = GetRegister();
      move_mem_reg(arg_offset(words), top, dest_holder->GetRegister());
      working_stack.push_front(new RegInstr(dest_holder));
      // store int (COPY keeps the value on the working stack for later use)
      if(instr->GetType() == COPY_LOCL_INT_VAR || instr->GetType() == COPY_CLS_INST_INT_VAR) {
        ProcessCopy(instr);
      }
      else {
        ProcessStore(instr);
      }
    }
    else if(instr->GetType() == STOR_FUNC_VAR) {
      // two words; the one nearer top ends up on top of the working stack
      RegisterHolder* dest_holder = GetRegister();
      move_mem_reg(arg_offset(words + 1), top, dest_holder->GetRegister());
      RegisterHolder* dest_holder2 = GetRegister();
      move_mem_reg(arg_offset(words + 2), top, dest_holder2->GetRegister());
      words += 2;

      working_stack.push_front(new RegInstr(dest_holder2));
      working_stack.push_front(new RegInstr(dest_holder));

      // store int
      ProcessStore(instr);
      i++;
    }
    else {
      words++;
      RegisterHolder* dest_holder = GetFpRegister();
      move_mem_freg(arg_offset(words), top, dest_holder->GetRegister());
      working_stack.push_front(new RegInstr(dest_holder));
      // store float (COPY keeps the value on the working stack for later use)
      if(instr->GetType() == COPY_FLOAT_VAR) {
        ProcessCopy(instr);
      }
      else {
        ProcessStore(instr);
      }
    }
  }
}

void JitArm64::ProcessIntCallParameter() {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"INT_CALL: regs=" << aval_regs.size() << endl;
#endif
  // the value the callee left: count -= 1, then op_stack[count] in one load
  RegisterHolder* op_stack_holder = GetRegister();
  RegisterHolder* count_holder = GetRegister();
  move_mem_reg(OP_STACK_POS, SP, op_stack_holder->GetRegister());
  move_mem_reg(0, op_stack_holder->GetRegister(), count_holder->GetRegister());
  sub_imm_reg(1, count_holder->GetRegister());
  move_reg_mem(count_holder->GetRegister(), 0, op_stack_holder->GetRegister());
  move_mem_reg(OP_STACK, SP, op_stack_holder->GetRegister());
  ldr_base_index_reg(op_stack_holder->GetRegister(), count_holder->GetRegister(), op_stack_holder->GetRegister());
  working_stack.push_front(new RegInstr(op_stack_holder));

  ReleaseRegister(count_holder);
}

void JitArm64::ProcessFunctionCallParameter() {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"FUNC_CALL: regs=" << aval_regs.size() << endl;
#endif
  // two words: count -= 2, then op_stack[count] and op_stack[count + 1]
  RegisterHolder* op_stack_holder = GetRegister();
  RegisterHolder* count_holder = GetRegister();
  move_mem_reg(OP_STACK_POS, SP, op_stack_holder->GetRegister());
  move_mem_reg(0, op_stack_holder->GetRegister(), count_holder->GetRegister());
  sub_imm_reg(2, count_holder->GetRegister());
  move_reg_mem(count_holder->GetRegister(), 0, op_stack_holder->GetRegister());
  move_mem_reg(OP_STACK, SP, op_stack_holder->GetRegister());
  add_shifted_reg_reg(count_holder->GetRegister(), 3, op_stack_holder->GetRegister());
  ReleaseRegister(count_holder);

  // The func value is two words {block_ptr, mthd_cls_id}; the second sits at
  // [base, #8] and ends up on top of the working stack. move_mem_reg scales
  // the byte offset by sizeof(size_t) to build the LDR imm12, so the literal
  // offset is the word size, not 4 (which collapsed to imm12=0 and re-read
  // word 0, landing the method id in the closure-block slot and crashing on
  // invoke).
  RegisterHolder* holder = GetRegister();
  move_mem_reg(sizeof(size_t), op_stack_holder->GetRegister(), holder->GetRegister());
  move_mem_reg(0, op_stack_holder->GetRegister(), op_stack_holder->GetRegister());
  working_stack.push_front(new RegInstr(op_stack_holder));
  working_stack.push_front(new RegInstr(holder));
}

void JitArm64::ProcessFloatCallParameter() {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"FLOAT_CALL: regs=" << aval_regs.size() << endl;
#endif
  RegisterHolder* op_stack_holder = GetRegister();
  RegisterHolder* count_holder = GetRegister();
  move_mem_reg(OP_STACK_POS, SP, op_stack_holder->GetRegister());
  move_mem_reg(0, op_stack_holder->GetRegister(), count_holder->GetRegister());
  sub_imm_reg(1, count_holder->GetRegister());
  move_reg_mem(count_holder->GetRegister(), 0, op_stack_holder->GetRegister());
  move_mem_reg(OP_STACK, SP, op_stack_holder->GetRegister());
  RegisterHolder* dest_holder = GetFpRegister();
  ldr_base_index_freg(op_stack_holder->GetRegister(), count_holder->GetRegister(), dest_holder->GetRegister());
  working_stack.push_front(new RegInstr(dest_holder));

  ReleaseRegister(op_stack_holder);
  ReleaseRegister(count_holder);
}

void JitArm64::ProcessInstructions() {
  while(instr_index < method->GetInstructionCount() && compile_success) {
    // past the reach of a conditional branch (MAX_CODE_WORDS): stop here rather
    // than translate the rest of a method that cannot be kept
    if(code_index > MAX_CODE_WORDS) {
      CompileFailed(CodeTooLargeReason());
      break;
    }
    StackInstr* instr = method->GetInstruction(instr_index++);
    instr->SetOffset(code_index);
    // the reference map's index for every spill this instruction emits
    ref_map_ip = instr_index - 1;
    // Nothing reaches this one, so nothing checked what it finds on the stack: code
    // after a return could take more than the working stack held here. (A select's
    // slots are read by its header and never run.) A label is not one of these: a jump
    // resolves to the instruction after its label, so a label that only jumps reach has
    // no height of its own, yet its case below ends the block before it (the flush of
    // the local cache and of the working stack), and the code after it must not start
    // with the ended block's registers.
    if(ref_map && ref_map->ok && ref_map->height[ref_map_ip] < 0 && instr->GetType() != JMP_TABLE_SLOT &&
       instr->GetType() != LBL) {
      // F3: a pinned loop may end in a jump back that nothing reaches (its body always
      // returns). What follows the loop is outside it all the same: its locals are in
      // their slots, and the registers were never loaded if the loop was not entered.
      if(active_pin_region >= 0 && ref_map_ip == pin_regions[active_pin_region].end) {
        active_pin_region = -1;
      }
      continue;
    }
    // F3: a pinned loop's header loads its locals into X20.. . The fall-through
    // path and jumps from outside land on the instruction's offset, before the
    // loads; jumps from inside the loop land on loop_offset, past them and on
    // the safepoint poll, so every iteration polls.
    const int pin_region = PinRegionStartingAt(instr_index - 1);
    if(pin_region >= 0) {
      EmitPinEntry(pin_region);
    }
    // GC safepoint at loop headers only: a label's target is the head of a loop
    // iff some jump to it is backward, and every cyclic path contains a
    // back-edge, so polling these alone reaches every JITed loop (else the
    // stop-the-world collector waits forever on an allocation-free loop).
    // The working stack is empty here, right after a label. ARM64 has no method
    // inlining, so all loops live in this instruction stream.
    if(safepoint_lbl_indices.find(instr_index - 1) != safepoint_lbl_indices.end()) {
      EmitJitSafePoint();
    }

    switch(instr->GetType()) {
      // load literal
    case LOAD_CHAR_LIT:
    case LOAD_INT_LIT:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"LOAD_INT: value=" << instr->GetOperand() << L"; regs=" << aval_regs.size() << endl;
#endif
      working_stack.push_front(new RegInstr(instr));
      break;

      // float literal
    case LOAD_FLOAT_LIT:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"LOAD_FLOAT_LIT: value=" << instr->GetFloatOperand()
            << L"; regs=" << aval_regs.size() << endl;
#endif
      // Bounds-check the per-method float-constant pool. Overrunning float_consts
      // writes the literal's bit pattern (e.g. 0.02 -> 0x3F94...) past the array
      // end and trashes an adjacent heap block, corrupting the heap and crashing
      // late and non-deterministically. Bail to the interpreter instead.
      if(floats_index >= MAX_DBLS) {
        CompileFailed(L"the float-constant pool is full");
        break;
      }
      float_consts[floats_index] = instr->GetFloatOperand();
      working_stack.push_front(new RegInstr(&float_consts[floats_index++]));
      break;

      // Float->NaN(), Float->Inf(), Float->NegInf(): float literals by
      // another name, through the same constant pool and so the same
      // IMM_FLOAT loads as LOAD_FLOAT_LIT -- nothing is emitted here. The
      // slot holds exactly the value the interpreter pushes (dispatch.cpp).
    case NAN_FLOAT:
    case INF_FLOAT:
    case NEG_INF_FLOAT:
      if(floats_index >= MAX_DBLS) {
        compile_success = false;
        break;
      }
      float_consts[floats_index] = JitFloatLimit(instr->GetType());
      working_stack.push_front(new RegInstr(&float_consts[floats_index++]));
      break;

      // load self
    case LOAD_INST_MEM: {
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"LOAD_INST_MEM; regs=" << aval_regs.size() << endl;
#endif
      working_stack.push_front(new RegInstr(instr));
    }
      break;

      // load self
    case LOAD_CLS_MEM: {
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"LOAD_CLS_MEM; regs=" << aval_regs.size() << endl;
#endif
      working_stack.push_front(new RegInstr(instr));
    }
      break;

      // load variable
    case LOAD_LOCL_INT_VAR:
    case LOAD_CLS_INST_INT_VAR:
    case LOAD_FLOAT_VAR:
    case LOAD_FUNC_VAR:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"LOAD_INT_VAR/LOAD_FLOAT_VAR/LOAD_FUNC_VAR: id=" << instr->GetOperand() << L"; regs="
            << aval_regs.size() << endl;
#endif
      ProcessLoad(instr);
      break;

      // store value
    case STOR_LOCL_INT_VAR:
    case STOR_CLS_INST_INT_VAR:
    case STOR_FLOAT_VAR:
    case STOR_FUNC_VAR:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"STOR_INT_VAR/STOR_FLOAT_VAR/STOR_FUNC_VAR: id=" << instr->GetOperand()
            << L"; regs=" << aval_regs.size() << endl;
#endif
      ProcessStore(instr);
      break;

      // copy value
    case COPY_LOCL_INT_VAR:
    case COPY_CLS_INST_INT_VAR:
    case COPY_FLOAT_VAR:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"COPY_INT_VAR/COPY_FLOAT_VAR: id=" << instr->GetOperand()
            << L"; regs=" << aval_regs.size() << endl;
#endif
      ProcessCopy(instr);
      break;

      // mathematical
    case AND_INT:
    case OR_INT:
    case ADD_INT:
    case SUB_INT:
    case MUL_INT:
    case DIV_INT:
    case MOD_INT:
    case BIT_AND_INT:
    case BIT_OR_INT:
    case BIT_XOR_INT:
      // comparison
    case LES_INT:
    case GTR_INT:
    case LES_EQL_INT:
    case GTR_EQL_INT:
    case EQL_INT:
    case NEQL_INT:
    case SHL_INT:
    case SHR_INT:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"INT ADD/SUB/MUL/DIV/MOD/BIT_AND/BIT_OR/BIT_XOR/LES/GTR/EQL/NEQL/SHL_INT/SHR_INT:: regs="
            << aval_regs.size() << endl;
#endif
      ProcessIntCalculation(instr);
      break;

    case ADD_FLOAT:
    case SUB_FLOAT:
    case MUL_FLOAT:
    case DIV_FLOAT:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"FLOAT ADD/SUB/MUL/DIV/: regs=" << aval_regs.size() << endl;
#endif
      ProcessFloatCalculation(instr);
      break;

    case SIN_FLOAT:
    case COS_FLOAT:
    case TAN_FLOAT:
    case ASIN_FLOAT:
    case ACOS_FLOAT:
    case ATAN_FLOAT:
    case ACOSH_FLOAT:
    case ASINH_FLOAT:
    case ATANH_FLOAT:
    case COSH_FLOAT:
    case SINH_FLOAT:
    case TANH_FLOAT:
    case LOG2_FLOAT:
    case CBRT_FLOAT:
    case LOG_FLOAT:
    case EXP_FLOAT:
    case LOG10_FLOAT:
    case TRUNC_FLOAT:
    case GAMMA_FLOAT:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"FLOAT SIN/COS/TAN/SQRT/FLOR/CEIL: regs=" << aval_regs.size() << endl;
#endif
      ProcessFloatOperation(instr);
      break;

    case ROUND_FLOAT:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"FLOAT ROUND: regs=" << aval_regs.size() << endl;
#endif
      ProcessFloatRound(instr, L'r');
      break;

    case FLOR_FLOAT:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"FLOAT FLOR: regs=" << aval_regs.size() << endl;
#endif
      ProcessFloatRound(instr, L'f');
      break;

    case CEIL_FLOAT:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"FLOAT CEIL: regs=" << aval_regs.size() << endl;
#endif
      ProcessFloatRound(instr, L'c');
      break;

    case SQRT_FLOAT:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"FLOAT SQRT: regs=" << aval_regs.size() << endl;
#endif
      ProcessFloatSquareRoot(instr);
      break;

    case ATAN2_FLOAT:
    case POW_FLOAT:
    case MOD_FLOAT:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"POW/ATAN2/MOD_FLOAT: regs=" << aval_regs.size() << endl;
#endif
      ProcessFloatOperation2(instr);
      break;

    case LES_FLOAT:
    case GTR_FLOAT:
    case LES_EQL_FLOAT:
    case GTR_EQL_FLOAT:
    case EQL_FLOAT:
    case NEQL_FLOAT:

#ifdef _DEBUG_JIT_JIT
      std::wcout << L"FLOAT LES/GTR/EQL/NEQL: regs=" << aval_regs.size() << endl;
#endif
      ProcessFloatCalculation(instr);
      break;

    case RTRN:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"RTRN: regs=" << aval_regs.size() << endl;
#endif
      FlushLocalCache();
      if(native_entry_offset >= 0) {
        // Two exits for the two entries (EmitNativePrologue). The value goes
        // to D0 first, while the working stack still holds it: a native
        // caller takes it from there, and the method's own frame record
        // comes off the call stack. A bridge caller takes it from the
        // operand stack, as before; the entry kind says which. A value the
        // working stack does not hold -- a callback left it on the operand
        // stack, as CPY_CHAR_ARY does for Runtime->Copy -- is already where
        // the bridge exit wants it; the native exit pops it into D0.
        const MemoryType rtrn = method->GetReturn();
        const bool value_on_op_stack = (rtrn == INT_TYPE || rtrn == FLOAT_TYPE) && working_stack.empty();
        EmitReturnValue();
        move_mem_reg(rec_base + REC_KIND, SP, X9);
        const long native_patch = code_index;
        AddMachineCode(0xB5000000 | X9);            // cbnz x9, native exit
        ProcessReturn();
        const long epilog_patch = code_index;
        AddMachineCode(B_INSTR);                    // b epilog
        PatchBranch(native_patch, code_index);
        if(value_on_op_stack) {
          move_mem_reg(OP_STACK_POS, SP, X10);
          move_mem_reg(0, X10, X11);
          sub_imm_reg(1, X11);
          move_reg_mem(X11, 0, X10);
          move_mem_reg(OP_STACK, SP, X9);
          ldr_base_index_freg(X9, X11, D0);
        }
        // The record comes off the call stack in the teardown, which every
        // exit reaches -- not here, which only a normal return reaches.
        PatchBranch(epilog_patch, code_index);
        Epilog();
      }
      else {
        ProcessReturn();
        // teardown
        Epilog();
      }
      break;

    case MTHD_CALL:
    case MTHD_CALL_JIT: {
      StackMethod* called_method = program->GetClass(instr->GetOperand())->GetMethod(instr->GetOperand2());
      if(called_method) {
#ifdef _DEBUG_JIT_JIT
        assert(called_method);
        std::wcout << L"MTHD_CALL: name='" << called_method->GetName() << L"': id="<< instr->GetOperand()
              << L"," << instr->GetOperand2() << L", params=" << (called_method->GetParamCount() + 1)
              << L": regs=" << aval_regs.size() << endl;
#endif
        // A callee bound here -- anything but a `virtual` declaration -- is
        // called straight into its native entry once it has one and through
        // the direct bridge entry until then (EmitNativeCallSite); a
        // `virtual` site keeps an inline cache keyed by the receiver's class.
        direct_callee = called_method->IsVirtual() ? nullptr : called_method;
        if(called_method->IsVirtual()) {
          virtual_site = new JitVirtualSite(called_method, instr->GetOperand(), instr->GetOperand2());
          virtual_sites.push_back(virtual_site);
        }
        call_return_type = called_method->GetReturn();
        ProcessStackCallback(MTHD_CALL, instr, instr_index, called_method->GetParamCount() + 1);
        direct_callee = nullptr;
        virtual_site = nullptr;
        // a native site put the result on the working stack itself
        if(!native_result_taken) {
          ProcessReturnParameters(called_method->GetReturn());
        }
        native_result_taken = false;
      }
    }
      break;

    // DYN_MTHD_CALL_JIT is the same call: PatchCallSites rewrites a site whose
    // operands match a method that compiles. The pre-scan accepted it and this
    // switch had no case, so compiling a method holding one ended the process.
    case DYN_MTHD_CALL:
    case DYN_MTHD_CALL_JIT: {
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"DYN_MTHD_CALL: regs=" << aval_regs.size() << endl;
#endif
      // Working stack at the call = [args..., func-ref word2 (instance), func-ref
      // word1 (packed cls<<16|mthd)] = operand + 2 entries. (Was +3, over-counting
      // by one -> ProcessStackCallback marshalled past the stack -> crash.)
      // The site keeps an inline cache keyed by the func-ref word.
      virtual_site = new JitVirtualSite(nullptr, 0, 0);
      virtual_sites.push_back(virtual_site);
      call_return_type = (MemoryType)instr->GetOperand2();
      ProcessStackCallback(DYN_MTHD_CALL, instr, instr_index, instr->GetOperand() + 2);
      virtual_site = nullptr;
      if(!native_result_taken) {
        ProcessReturnParameters((MemoryType)instr->GetOperand2());
      }
      native_result_taken = false;
    }
      break;

    case NEW_BYTE_ARY:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"NEW_BYTE_ARY: dim=" << instr->GetOperand() << L" regs=" << aval_regs.size()
            << endl;
#endif
      ProcessStackCallback(NEW_BYTE_ARY, instr, instr_index, instr->GetOperand());
      ProcessReturnParameters(INT_TYPE);
      break;

    case NEW_CHAR_ARY:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"NEW_CHAR_ARY: dim=" << instr->GetOperand() << L" regs=" << aval_regs.size()
            << endl;
#endif
      ProcessStackCallback(NEW_CHAR_ARY, instr, instr_index, instr->GetOperand());
      ProcessReturnParameters(INT_TYPE);
      break;

    case NEW_INT_ARY:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"NEW_INT_ARY: dim=" << instr->GetOperand() << L" regs=" << aval_regs.size()
            << endl;
#endif
      ProcessStackCallback(NEW_INT_ARY, instr, instr_index, instr->GetOperand());
      ProcessReturnParameters(INT_TYPE);
      break;

    case NEW_OBJ_ARY:
      ProcessStackCallback(NEW_OBJ_ARY, instr, instr_index, instr->GetOperand());
      ProcessReturnParameters(INT_TYPE);
      break;

    case NEW_FLOAT_ARY:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"NEW_FLOAT_ARY: dim=" << instr->GetOperand() << L" regs=" << aval_regs.size()
            << endl;
#endif
      ProcessStackCallback(NEW_FLOAT_ARY, instr, instr_index, instr->GetOperand());
      ProcessReturnParameters(INT_TYPE);
      break;

    case NEW_OBJ_INST: {
#ifdef _DEBUG_JIT_JIT
      StackClass* called_klass = program->GetClass(instr->GetOperand());
      std::wcout << L"NEW_OBJ_INST: name='" << called_klass->GetName() << L"': id=" << instr->GetOperand()
            << L": regs=" << aval_regs.size() << endl;
#endif
      // note: object id passed in instruction param
      ProcessStackCallback(NEW_OBJ_INST, instr, instr_index, 0);
      ProcessReturnParameters(INT_TYPE);
    }
      break;

    case THREAD_JOIN: {
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"THREAD_JOIN: regs=" << aval_regs.size() << endl;
#endif
      ProcessStackCallback(THREAD_JOIN, instr, instr_index, 0);
    }
      break;

    case THREAD_SLEEP: {
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"THREAD_SLEEP: regs=" << aval_regs.size() << endl;
#endif
      ProcessStackCallback(THREAD_SLEEP, instr, instr_index, 1);
    }
      break;

    case CRITICAL_START: {
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"CRITICAL_START: regs=" << aval_regs.size() << endl;
#endif
      ProcessStackCallback(CRITICAL_START, instr, instr_index, 1);
    }
      break;

    case CRITICAL_END: {
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"CRITICAL_END: regs=" << aval_regs.size() << endl;
#endif
      ProcessStackCallback(CRITICAL_END, instr, instr_index, 1);
    }
      break;

    case CPY_BYTE_ARY: {
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"CPY_BYTE_ARY: regs=" << aval_regs.size() << endl;
#endif
      ProcessStackCallback(CPY_BYTE_ARY, instr, instr_index, 5);
    }
      break;

    case CPY_CHAR_ARY: {
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"CPY_CHAR_ARY: regs=" << aval_regs.size() << endl;
#endif
      ProcessStackCallback(CPY_CHAR_ARY, instr, instr_index, 5);
    }
      break;

    case CPY_INT_ARY: {
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"CPY_INT_ARY: regs=" << aval_regs.size() << endl;
#endif
      ProcessStackCallback(CPY_INT_ARY, instr, instr_index, 5);
    }
      break;

    case CPY_FLOAT_ARY: {
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"CPY_FLOAT_ARY: regs=" << aval_regs.size() << endl;
#endif
      ProcessStackCallback(CPY_FLOAT_ARY, instr, instr_index, 5);
    }
      break;

    case ZERO_BYTE_ARY: {
#ifdef _DEBUG_JIT
      std::wcout << L"ZERO_BYTE_ARY: regs=" << aval_regs.size() << L"," << aux_regs.size() << std::endl;
#endif
      ProcessStackCallback(ZERO_BYTE_ARY, instr, instr_index, 5);
    }
      break;

    case ZERO_CHAR_ARY: {
#ifdef _DEBUG_JIT
      std::wcout << L"ZERO_CHAR_ARY: regs=" << aval_regs.size() << L"," << aux_regs.size() << std::endl;
#endif
      ProcessStackCallback(ZERO_CHAR_ARY, instr, instr_index, 5);
    }
      break;

    case ZERO_INT_ARY: {
#ifdef _DEBUG_JIT
      std::wcout << L"ZERO_INT_ARY: regs=" << aval_regs.size() << L"," << aux_regs.size() << std::endl;
#endif
      ProcessStackCallback(ZERO_INT_ARY, instr, instr_index, 5);
    }
      break;

    case ZERO_FLOAT_ARY: {
#ifdef _DEBUG_JIT
      std::wcout << L"ZERO_FLOAT_ARY: regs=" << aval_regs.size() << L"," << aux_regs.size() << std::endl;
#endif
      ProcessStackCallback(ZERO_FLOAT_ARY, instr, instr_index, 5);
    }
      break;

    case TRAP:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"TRAP: regs=" << aval_regs.size() << endl;
#endif
      ProcessStackCallback(TRAP, instr, instr_index, instr->GetOperand());
      break;

    case TRAP_RTRN:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"TRAP_RTRN: args=" << instr->GetOperand() << L"; regs="
            << aval_regs.size() << endl;
      assert(instr->GetOperand());
#endif
      // GetClassID(): the receiver, then the trap id. Mirror of the AMD64 inline.
      if(instr->GetOperand() == 2 && working_stack.size() >= 2 &&
         working_stack[0]->GetType() == IMM_INT && working_stack[0]->GetOperand() == (size_t)instructions::LOAD_CLS_INST_ID &&
         (working_stack[1]->GetType() == REG_INT || working_stack[1]->GetType() == MEM_INT)) {
        EmitLoadClsInstId();
        break;
      }
      ProcessStackCallback(TRAP_RTRN, instr, instr_index, instr->GetOperand());
      ProcessReturnParameters(INT_TYPE);
      break;

    case STOR_BYTE_ARY_ELM:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"STOR_BYTE_ARY_ELM: regs=" << aval_regs.size() << endl;
#endif
      ProcessStoreByteElement(instr);
      break;

    case STOR_CHAR_ARY_ELM:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"STOR_CHAR_ARY_ELM: regs=" << aval_regs.size() << endl;
#endif
      ProcessStoreCharElement(instr);
      break;

    case STOR_INT_ARY_ELM:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"STOR_INT_ARY_ELM: regs=" << aval_regs.size() << endl;
#endif
      ProcessStoreIntElement(instr);
      break;

    case STOR_FLOAT_ARY_ELM:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"STOR_FLOAT_ARY_ELM: regs=" << aval_regs.size() << endl;
#endif
      ProcessStoreFloatElement(instr);
      break;

    case SWAP_INT: {
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"SWAP_INT: regs=" << aval_regs.size() << endl;
#endif
      RegInstr* left = working_stack.front();
      working_stack.pop_front();

      RegInstr* right = working_stack.front();
      working_stack.pop_front();

      working_stack.push_front(left);
      working_stack.push_front(right);
    }
      break;

    case POP_INT:
    case POP_FLOAT: {
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"POP_INT/POP_FLOAT: regs=" << aval_regs.size() << endl;
#endif
      // note: there may be constants that aren't
      // in registers and don't need to be popped
      if(!working_stack.empty()) {
        // pop and release
        RegInstr* left = working_stack.front();
        working_stack.pop_front();
        if(left->GetType() == REG_INT) {
          ReleaseRegister(left->GetRegister());
        }
        else if(left->GetType() == REG_FLOAT) {
          ReleaseFpRegister(left->GetRegister());
        }
        // clean up
        delete left;
        left = nullptr;
      }
    }
      break;

    case F2I:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"F2I: regs=" << aval_regs.size() << endl;
#endif
      ProcessFloatToInt(instr);
      break;

    case I2F:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"I2F: regs=" << aval_regs.size() << endl;
#endif
      ProcessIntToFloat(instr);
      break;

    case I2S:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"I2S: regs=" << aval_regs.size() << endl;
#endif
      ProcessStackCallback(I2S, instr, instr_index, 3);
      break;

    case F2S:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"F2S: regs=" << aval_regs.size() << endl;
#endif
      ProcessStackCallback(F2S, instr, instr_index, 2);
      break;

    case S2F:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"S2F: regs=" << aval_regs.size() << endl;
#endif
      ProcessStackCallback(S2F, instr, instr_index, 1);
      ProcessReturnParameters(FLOAT_TYPE);
      break;

    case RAND_FLOAT:
#ifdef _DEBUG_JIT
      std::wcout << L"RAND_FLOAT: regs=" << aval_regs.size() << L"," << aux_regs.size() << std::endl;
#endif
      ProcessStackCallback(RAND_FLOAT, instr, instr_index, 0);
      ProcessReturnParameters(FLOAT_TYPE);
      break;

    case S2I:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"S2I: regs=" << aval_regs.size() << endl;
#endif
      ProcessStackCallback(S2I, instr, instr_index, 2);
      ProcessReturnParameters(INT_TYPE);
      break;

    case OBJ_TYPE_OF: {
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"OBJ_TYPE_OF: regs=" << aval_regs.size() << endl;
#endif
      ProcessStackCallback(OBJ_TYPE_OF, instr, instr_index, 1);
      ProcessReturnParameters(INT_TYPE);
    }
      break;

    case OBJ_INST_CAST: {
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"OBJ_INST_CAST: regs=" << aval_regs.size() << endl;
#endif
      ProcessStackCallback(OBJ_INST_CAST, instr, instr_index, 1);
      ProcessReturnParameters(INT_TYPE);
    }
      break;

    case LOAD_ARY_SIZE: {
#ifdef _DEBUG_JIT
      std::wcout << L"LOAD_ARY_SIZE: regs=" << aval_regs.size() << std::endl;
#endif
      // Inline: the size is header word 2 (the first dimension), which is what
      // StackInterpreter::LoadArySize pushes. Mirror of the AMD64 change; this
      // was an interpreter callback per evaluation of `i < a->Size()`.
      RegInstr* left = working_stack.front();
      working_stack.pop_front();
      RegisterHolder* holder = nullptr;
      switch(left->GetType()) {
      case REG_INT:
        holder = left->GetRegister();
        break;

      case MEM_INT:
        holder = GetRegister();
        move_mem_reg((long)left->GetOperand(), SP, holder->GetRegister());
        break;

      default:
        CompileFailed(L"LOAD_ARY_SIZE on an operand that is not a reference");
        break;
      }
      delete left;
      left = nullptr;
      if(!holder) {
        break;
      }
      CheckNilDereference(holder->GetRegister());
      move_mem_reg(2 * sizeof(size_t), holder->GetRegister(), holder->GetRegister());
      working_stack.push_front(new RegInstr(holder));
    }
      break;

    case LOAD_BYTE_ARY_ELM:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"LOAD_BYTE_ARY_ELM: regs=" << aval_regs.size() << endl;
#endif
      ProcessLoadByteElement(instr);
      break;

    case LOAD_CHAR_ARY_ELM:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"LOAD_CHAR_ARY_ELM: regs=" << aval_regs.size() << endl;
#endif
      ProcessLoadCharElement(instr);
      break;

    case LOAD_INT_ARY_ELM:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"LOAD_INT_ARY_ELM: regs=" << aval_regs.size() << endl;
#endif
      ProcessLoadIntElement(instr);
      break;

    case LOAD_FLOAT_ARY_ELM:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"LOAD_FLOAT_ARY_ELM: regs=" << aval_regs.size() << endl;
#endif
      ProcessLoadFloatElement(instr);
      break;

      case BIT_NOT_INT:
#ifdef _DEBUG_JIT
      std::wcout << L"BIT_NOT_INT: regs=" << aval_regs.size() << endl;
#endif
      ProcessNot(instr);
      break;

    case JMP:
      ProcessJump(instr);
      break;

    case JMP_TABLE:
      ProcessJumpTable(instr);
      break;

    case JMP_TABLE_SLOT:
      // read by the table that precedes it; emits nothing of its own
      break;

    case LBL:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"LBL: id=" << instr->GetOperand() << endl;
#endif
      FlushLocalCache();
      // falling into a label ends a block too (#1256)
      MaterializeWorkingStack();
      AuditRegisterPool();
      // The safepoint poll is emitted at the jump TARGET, the instruction after
      // this label (see the top of ProcessInstructions): the compiler resolves
      // a label to the index of the next instruction, so keying on the LBL's
      // own index never matched and no loop was polled.
      break;

    default: {
      InstructionType error = (InstructionType)instr->GetType();
      wcerr << L"Unknown instruction: " << error << L"!" << std::endl;
      VmExit(1);
    }
      break;
    }
    // F3: leaving a pinned loop by fall-through (a conditional back-edge not
    // taken): the locals go back to their slots
    if(active_pin_region >= 0 && instr_index - 1 == pin_regions[active_pin_region].end) {
      EmitPinWriteBack(active_pin_region);
      active_pin_region = -1;
    }
  }
}

void Runtime::JitArm64::ProcessNot(StackInstr* instr)
{
  RegInstr* left = working_stack.front();
  working_stack.pop_front();

  switch(left->GetType()) {
  case IMM_INT: {
    RegisterHolder* holder = GetRegister();
    move_imm_reg(left->GetOperand(), holder->GetRegister());
    not_reg(holder->GetRegister());
    working_stack.push_front(new RegInstr(holder));
  }
    break;

  case REG_INT:
    not_reg(left->GetRegister()->GetRegister());
    working_stack.push_front(new RegInstr(left->GetRegister()));
    break;

  case MEM_INT: {
    RegisterHolder* holder = GetRegister();
    move_mem_reg((long)left->GetOperand(), SP, holder->GetRegister());
    not_reg(holder->GetRegister());
    working_stack.push_front(new RegInstr(holder));
  }
    break;

  default:
    std::wcerr << L">>> Should never occur (compiler bug?) type=" << left->GetType() << L" <<<" << std::endl;
    VmExit(1);
    break;
  }
}

// The object an instance-memory load/store/copy goes through. Usually a
// register or a frame slot, but at -opt s3 constant propagation can forward a
// literal: `s : Sh := Nil; s->Get()` with Get() inlined becomes LOAD_INT_LIT 0
// then LOAD_INT_VAR local=false. Reading an IMM_INT's operand as a frame
// offset loaded [SP+0], which is not 0, so the Nil check passed and the field
// was read from the stack. Materialize the immediate so the check sees the
// real value (jit_nil_inlined_field.obs; mirrors the AMD64 fix).
RegisterHolder* JitArm64::LoadObjectReference(RegInstr* left) {
  if(left->GetType() == REG_INT) {
    return left->GetRegister();
  }

  RegisterHolder* holder = GetRegister();
  if(left->GetType() == IMM_INT) {
    move_imm_reg((long)left->GetOperand(), holder->GetRegister());
  }
  else {
    move_mem_reg((long)left->GetOperand(), SP, holder->GetRegister());
  }
  return holder;
}

void JitArm64::ProcessLoad(StackInstr* instr) {
  // method/function memory
  if(instr->GetOperand2() == LOCL) {
    if(instr->GetType() == LOAD_FUNC_VAR) {
      RegisterHolder* holder = GetRegister();
      move_mem_reg(instr->GetOperand3() + sizeof(size_t), SP, holder->GetRegister());
      working_stack.push_front(new RegInstr(holder));

      RegisterHolder* holder2 = GetRegister();
      move_mem_reg(instr->GetOperand3(), SP, holder2->GetRegister());
      working_stack.push_front(new RegInstr(holder2));
    }
    else {
      long offset = instr->GetOperand3();
      // F3: a pinned loop local lives in its register; read it into a fresh pool
      // register (consumers write their operands in place, so the pin itself is
      // never handed out), never as a deferred MEM_INT
      int pin_reg;
      if(instr->GetType() == LOAD_FLOAT_VAR && PinnedFloatSlot(offset, pin_reg)) {
        RegisterHolder* fholder = GetFpRegister();
        fmov_freg_freg(PinFloatRegister(pin_reg), fholder->GetRegister());
        working_stack.push_front(new RegInstr(fholder));
        return;
      }
      if(instr->GetType() != LOAD_FLOAT_VAR && PinnedSlot(offset, pin_reg)) {
        RegisterHolder* holder = GetRegister();
        move_reg_reg(PinRegister(pin_reg), holder->GetRegister());
        working_stack.push_front(new RegInstr(holder));
        return;
      }
      // check local register cache for int locals
      auto reg_it = local_reg_cache.find(offset);
      if(reg_it != local_reg_cache.end()) {
        RegisterHolder* cached = reg_it->second;
        local_reg_cache.erase(reg_it);
        used_regs.push_back(cached);
        working_stack.push_front(new RegInstr(cached));
      }
      // check local register cache for float locals
      else {
        auto freg_it = local_freg_cache.find(offset);
        if(freg_it != local_freg_cache.end()) {
          RegisterHolder* cached = freg_it->second;
          local_freg_cache.erase(freg_it);
          used_fregs.push_back(cached);
          working_stack.push_front(new RegInstr(cached));
        }
        else {
          working_stack.push_front(new RegInstr(instr));
        }
      }
    }
  }
  // class or instance memory
  else {
    RegInstr* left = working_stack.front();
    working_stack.pop_front();

    RegisterHolder* holder = LoadObjectReference(left);
    CheckNilDereference(holder->GetRegister());

    // int value
    if(instr->GetType() == LOAD_LOCL_INT_VAR ||
       instr->GetType() == LOAD_CLS_INST_INT_VAR) {
      move_mem_reg(instr->GetOperand3(), holder->GetRegister(), holder->GetRegister());
      working_stack.push_front(new RegInstr(holder));
    }
    // function value
    else if(instr->GetType() == LOAD_FUNC_VAR) {
      RegisterHolder* holder2 = GetRegister();
      move_mem_reg(instr->GetOperand3() + sizeof(size_t), holder->GetRegister(), holder2->GetRegister());
      working_stack.push_front(new RegInstr(holder2));

      move_mem_reg(instr->GetOperand3(), holder->GetRegister(), holder->GetRegister());
      working_stack.push_front(new RegInstr(holder));
    }
    // float value
    else {
      RegisterHolder* fp_holder = GetFpRegister();
      move_mem_freg(instr->GetOperand3(), holder->GetRegister(), fp_holder->GetRegister());
      ReleaseRegister(holder);
      working_stack.push_front(new RegInstr(fp_holder));
    }

    delete left;
    left = nullptr;
  }
}

// F8: a dense select. The value is bounds-checked against [base, base+range)
// and dispatched through a table of 32-bit byte offsets placed inline right
// after the indirect branch, so its address is PC-relative:
//   sub x_idx, x_idx, #base ; cmp x_idx, #range ; b.hs DEFAULT
//   adr x_tbl, TABLE ; ldrsw x_tmp, [x_tbl, x_idx, lsl #2] ; add x_tbl, x_tbl, x_tmp ; br x_tbl
//   TABLE: .word target0-TABLE, target1-TABLE, ...
// The branch to the default goes through jump_table like any conditional
// branch (with a synthetic JMP for the fixup); the entries are resolved in the
// same pass. Every target lies after the table, as the case bodies follow the
// slots, so the entries are non-negative.
void JitArm64::ProcessJumpTable(StackInstr* instr) {
  FlushLocalCache();
  // the selector is an integer expression, never a pending fused compare
  if(skip_jump || working_stack.empty()) {
    CompileFailed(L"a select with no selector on the working stack");
    skip_jump = false;
    return;
  }
  const long base = instr->GetOperand();
  const long range = instr->GetOperand2();
  const long default_index = instr->JumpDefaultTargetIndex();
  // instr_index already points at the first slot
  if(range <= 0 || instr_index + range > method->GetInstructionCount()) {
    CompileFailed(L"a select table that runs past the method");
    return;
  }
  for(long i = 0; i < range; ++i) {
    if(method->GetInstruction(instr_index + i)->GetType() != JMP_TABLE_SLOT) {
      CompileFailed(L"a select table with a missing slot");
      return;
    }
  }

  RegInstr* left = working_stack.front();
  working_stack.pop_front();
  // every arm must see what stays on the working stack in one place (#1256)
  MaterializeWorkingStack();
  RegisterHolder* idx_holder = nullptr;
  switch(left->GetType()) {
  case IMM_INT:
    idx_holder = GetRegister();
    move_imm_reg(left->GetOperand(), idx_holder->GetRegister());
    break;

  case REG_INT:
    idx_holder = left->GetRegister();
    break;

  case MEM_INT:
    idx_holder = GetRegister();
    move_mem_reg((long)left->GetOperand(), SP, idx_holder->GetRegister());
    break;

  default:
    delete left;
    left = nullptr;
    CompileFailed(L"a select selector of an unexpected kind");
    return;
  }
  delete left;
  left = nullptr;

  const Register idx = idx_holder->GetRegister();
  if(base != 0) {
    sub_imm_reg(base, idx);
  }
  cmp_imm_reg(range, idx);
  // b.hs DEFAULT: unsigned, so a negative index falls out with the large ones
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [b.hs <default>]" << std::endl;
#endif
  AddMachineCode(0x54000002);
  StackInstr* to_default = new StackInstr(instr->GetLineNumber(), JMP, default_index, -1L);
  synthetic_jumps.push_back(to_default);
  jump_table.insert(pair<long, StackInstr*>(code_index, to_default));

  RegisterHolder* tbl_holder = GetRegister();
  RegisterHolder* tmp_holder = GetRegister();
  const Register tbl = tbl_holder->GetRegister();
  const Register tmp = tmp_holder->GetRegister();
  adr_reg(16, tbl);                   // the table starts four instructions ahead
  ldrsw_base_index_reg(tbl, idx, tmp);
  add_reg_reg(tmp, tbl);
  br_reg(tbl);
  ReleaseRegister(tmp_holder);
  ReleaseRegister(tbl_holder);
  ReleaseRegister(idx_holder);

  const long table_offset = code_index;
  for(long i = 0; i < range; ++i) {
    StackInstr* slot = method->GetInstruction(instr_index + i);
    TableEntry entry;
    entry.entry_offset = code_index;
    entry.table_offset = table_offset;
    entry.target_index = slot->JumpTargetLabelIndex();
    table_entries.push_back(entry);
    AddMachineCode(0);
  }
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"JMP_TABLE: base=" << base << L", range=" << range << L", default=" << default_index << endl;
#endif
}

void JitArm64::ProcessJump(StackInstr* instr) {
  FlushLocalCache();
  // A conditional jump consumes its comparison value; if the compile-time
  // stack model has diverged (e.g. a front-end type bug fed unexpected
  // operand kinds to an earlier instruction), fail the compile cleanly so
  // the method falls back to the interpreter instead of crashing.
  if(working_stack.empty() && (instr->GetOperand2() >= 0 || skip_jump)) {
    CompileFailed(L"a conditional jump with an empty working stack");
    skip_jump = false;
    return;
  }
  if(!skip_jump) {
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"JMP: id=" << instr->GetOperand() << L", regs=" << aval_regs.size()
          << endl;
#endif
    if(instr->GetOperand2() < 0) {
      MaterializeWorkingStack();
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"  " << (++instr_count) << L": [b <imm>]" << std::endl;
#endif
      AddMachineCode(B_INSTR);
    }
    else {
      RegInstr* left = working_stack.front();
      working_stack.pop_front();
      MaterializeWorkingStack();

      switch(left->GetType()) {
      case IMM_INT:{
        RegisterHolder* holder = GetRegister();
        move_imm_reg(left->GetOperand(), holder->GetRegister());
        cmp_imm_reg(instr->GetOperand2(), holder->GetRegister());
        ReleaseRegister(holder);
      }
        break;

      case REG_INT:
        cmp_imm_reg(instr->GetOperand2(), left->GetRegister()->GetRegister());
        ReleaseRegister(left->GetRegister());
        break;

      case MEM_INT: {
        RegisterHolder* holder = GetRegister();
        move_mem_reg((long)left->GetOperand(), SP, holder->GetRegister());
        cmp_imm_reg(instr->GetOperand2(), holder->GetRegister());
        ReleaseRegister(holder);
      }
        break;

      default:
        wcerr << L">>> Should never occur (compiler bug?) type=" << left->GetType() << L" <<<" << std::endl;
        VmExit(1);
        break;
      }

      // compare with register
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"  " << (++instr_count) << L": [b.eq]" << std::endl;
#endif
      AddMachineCode(0x54000000);

      // clean up
      delete left;
      left = nullptr;
    }

    // store update index
    jump_table.insert(pair<long, StackInstr*>(code_index, instr));
  }
  else {
    RegInstr* left = working_stack.front();
    working_stack.pop_front();
    skip_jump = false;

    // release register. A fused FLOAT compare (math_freg_freg + cond_jmp)
    // leaves its D register on the working stack as REG_FLOAT; releasing only
    // REG_INT leaked one FP register per fused float compare, and a method
    // with more of them than the pool holds fell back to the interpreter.
    if(left->GetType() == REG_INT) {
      ReleaseRegister(left->GetRegister());
    }
    else if(left->GetType() == REG_FLOAT) {
      ReleaseFpRegister(left->GetRegister());
    }

    // clean up
    delete left;
    left = nullptr;
  }
}

void JitArm64::ProcessReturnParameters(MemoryType type) {
  switch(type) {
  case INT_TYPE:
    ProcessIntCallParameter();
    break;

  case FLOAT_TYPE:
    ProcessFloatCallParameter();
    break;

  case FUNC_TYPE:
    ProcessFunctionCallParameter();
    break;

  default:
    break;
  }
}

void JitArm64::ProcessLoadByteElement(StackInstr* instr) {
  RegisterHolder* holder = GetRegister();
  RegisterHolder* elem_holder = ArrayIndex(instr, BYTE_ARY_TYPE);
  xor_reg_reg(holder->GetRegister(), holder->GetRegister());
  move_mem8_reg(0, elem_holder->GetRegister(), holder->GetRegister());
  ReleaseRegister(elem_holder);
  working_stack.push_front(new RegInstr(holder));
}

void JitArm64::ProcessLoadCharElement(StackInstr* instr) {
  RegisterHolder* holder = GetRegister();
  RegisterHolder* elem_holder = ArrayIndex(instr, CHAR_ARY_TYPE);
  xor_reg_reg(holder->GetRegister(), holder->GetRegister());
#ifdef _M_ARM64
  move_mem16_reg(0, elem_holder->GetRegister(), holder->GetRegister());
#else
  move_mem32_reg(0, elem_holder->GetRegister(), holder->GetRegister());
#endif
  ReleaseRegister(elem_holder);
  working_stack.push_front(new RegInstr(holder));
}

void JitArm64::ProcessLoadIntElement(StackInstr* instr) {
  RegisterHolder* elem_holder = ArrayIndex(instr, INT_TYPE);
  move_mem_reg(0, elem_holder->GetRegister(), elem_holder->GetRegister());
  working_stack.push_front(new RegInstr(elem_holder));
}

void JitArm64::ProcessLoadFloatElement(StackInstr* instr) {
  RegisterHolder* elem_holder = ArrayIndex(instr, FLOAT_TYPE);
  RegisterHolder* holder = GetFpRegister();
  move_mem_freg(0, elem_holder->GetRegister(), holder->GetRegister());
  working_stack.push_front(new RegInstr(holder));
  ReleaseRegister(elem_holder);
}

void JitArm64::ProcessStoreByteElement(StackInstr* instr) {
  RegisterHolder* elem_holder = ArrayIndex(instr, BYTE_ARY_TYPE);
  RegInstr* left = working_stack.front();
  working_stack.pop_front();

  switch(left->GetType()) {
  case IMM_INT:
    move_imm_mem8((int8_t)left->GetOperand(), 0, elem_holder->GetRegister());
    ReleaseRegister(elem_holder);
    break;

  case MEM_INT: {
    RegisterHolder* holder = GetRegister(false);
    move_mem_reg((long)left->GetOperand(), SP, holder->GetRegister());
    move_reg_mem8(holder->GetRegister(), 0, elem_holder->GetRegister());
    ReleaseRegister(holder);
    ReleaseRegister(elem_holder);
  }
    break;

  case REG_INT: {
    RegisterHolder* holder = left->GetRegister();
    move_reg_mem8(holder->GetRegister(), 0, elem_holder->GetRegister());
    ReleaseRegister(holder);
    ReleaseRegister(elem_holder);
  }
    break;

  default:
    break;
  }

  delete left;
  left = nullptr;
}

void JitArm64::ProcessStoreCharElement(StackInstr* instr) {
  RegisterHolder* elem_holder = ArrayIndex(instr, CHAR_ARY_TYPE);
  RegInstr* left = working_stack.front();
  working_stack.pop_front();

  switch(left->GetType()) {
  case IMM_INT: {
    // A character is 16 bits on Windows and 32 elsewhere, as in the two cases
    // below. This stored the whole register (move_imm_mem32 went through
    // move_reg_mem), overwriting the next one or three elements and, at the
    // last one, whatever followed the array.
    RegisterHolder* holder = GetRegister();
    move_imm_reg32(int32_t(left->GetOperand()), holder->GetRegister());
#ifdef _M_ARM64
    move_reg_mem16(holder->GetRegister(), 0, elem_holder->GetRegister());
#else
    move_reg_mem32(holder->GetRegister(), 0, elem_holder->GetRegister());
#endif
    ReleaseRegister(holder);
  }
    break;

  case MEM_INT: {
    RegisterHolder* holder = GetRegister(false);
    move_mem_reg((long)left->GetOperand(), SP, holder->GetRegister());
#ifdef _M_ARM64
    move_reg_mem16(holder->GetRegister(), 0, elem_holder->GetRegister());
#else
    move_reg_mem32(holder->GetRegister(), 0, elem_holder->GetRegister());
#endif
    ReleaseRegister(holder);
  }
    break;

  case REG_INT: {
    RegisterHolder* holder = left->GetRegister();
#ifdef _M_ARM64
    move_reg_mem16(holder->GetRegister(), 0, elem_holder->GetRegister());
#else
    move_reg_mem32(holder->GetRegister(), 0, elem_holder->GetRegister());
#endif
    ReleaseRegister(holder);
  }
    break;

  default:
    break;
  }

  ReleaseRegister(elem_holder);

  delete left;
  left = nullptr;
}

void JitArm64::ProcessStoreIntElement(StackInstr* instr) {
  // Capture the array base for the write barrier before ArrayIndex rewrites the base
  // register into the element address. An Int[] element store can deposit a young
  // object reference into an (always old-gen) array; a minor GC must see it via the
  // remembered set.
  RegInstr* arr = working_stack.front();
  // A literal where the array should be (Nil indexed directly) has no register:
  // ArrayIndex refuses it for every element instruction, and this one read the
  // register first (found by the mutation campaign: two instructions exchanged
  // left a literal 0 as the array, and compiling the method crashed the VM).
  if(arr->GetType() == IMM_INT) {
    std::wcerr << L">>> trying to index a constant! <<<" << std::endl;
    VmExit(1);
  }
  RegisterHolder* base_holder = GetRegister();
  if(arr->GetType() == MEM_INT) {
    move_mem_reg((long)arr->GetOperand(), SP, base_holder->GetRegister());
  }
  else {  // REG_INT
    move_reg_reg(arr->GetRegister()->GetRegister(), base_holder->GetRegister());
  }

  RegisterHolder* elem_holder = ArrayIndex(instr, INT_TYPE);
  RegInstr* left = working_stack.front();
  working_stack.pop_front();

  switch(left->GetType()) {
  case IMM_INT:
    move_imm_mem((int64_t)left->GetOperand(), 0, elem_holder->GetRegister());
    break;

  case MEM_INT: {
    RegisterHolder* holder = GetRegister();
    move_mem_reg((long)left->GetOperand(), SP, holder->GetRegister());
    move_reg_mem(holder->GetRegister(), 0, elem_holder->GetRegister());
    ReleaseRegister(holder);
  }
    break;

  case REG_INT: {
    RegisterHolder* holder = left->GetRegister();
    move_reg_mem(holder->GetRegister(), 0, elem_holder->GetRegister());
    ReleaseRegister(holder);
  }
    break;

  default:
    break;
  }
  ReleaseRegister(elem_holder);

  EmitWriteBarrier(base_holder->GetRegister());
  ReleaseRegister(base_holder);

  delete left;
  left = nullptr;
}

void JitArm64::ProcessStoreFloatElement(StackInstr* instr) {
  RegisterHolder* elem_holder = ArrayIndex(instr, FLOAT_TYPE);
  RegInstr* left = working_stack.front();
  working_stack.pop_front();

  switch(left->GetType()) {
  case IMM_FLOAT:
    move_imm_memf(left, 0, elem_holder->GetRegister());
    break;

  case MEM_FLOAT:
  case MEM_INT: {
    RegisterHolder* holder = GetFpRegister();
    move_mem_freg((long)left->GetOperand(), SP, holder->GetRegister());
    move_freg_mem(holder->GetRegister(), 0, elem_holder->GetRegister());
    ReleaseFpRegister(holder);
  }
    break;

  case REG_FLOAT: {
    RegisterHolder* holder = left->GetRegister();
    move_freg_mem(holder->GetRegister(), 0, elem_holder->GetRegister());
    ReleaseFpRegister(holder);
  }
    break;

  default:
    break;
  }
  ReleaseRegister(elem_holder);

  delete left;
  left = nullptr;
}

void JitArm64::ProcessFloatToInt(StackInstr* instr) {
  RegInstr* left = working_stack.front();
  working_stack.pop_front();

  RegisterHolder* holder = GetRegister();
  switch(left->GetType()) {
  case IMM_FLOAT:
    vcvt_imm_reg(left, holder->GetRegister());
    break;

  case MEM_FLOAT:
  case MEM_INT:
    vcvt_mem_reg((long)left->GetOperand(), SP, holder->GetRegister());
    break;

  case REG_FLOAT:
    vcvt_freg_reg(left->GetRegister()->GetRegister(), holder->GetRegister());
    ReleaseFpRegister(left->GetRegister());
    break;

  default:
    break;
  }
  working_stack.push_front(new RegInstr(holder));

  delete left;
  left = nullptr;
}

void JitArm64::ProcessIntToFloat(StackInstr* instr) {
  RegInstr* left = working_stack.front();
  working_stack.pop_front();

  RegisterHolder* holder = GetFpRegister();
  switch(left->GetType()) {
  case IMM_INT:
    vcvt_imm_freg(left, holder->GetRegister());
    break;

  case MEM_INT:
    vcvt_mem_freg((long)left->GetOperand(),
     SP, holder->GetRegister());
    break;

  case REG_INT:
    vcvt_reg_freg(left->GetRegister()->GetRegister(),
                 holder->GetRegister());
    ReleaseRegister(left->GetRegister());
    break;

  default:
    break;
  }
  working_stack.push_front(new RegInstr(holder));

  delete left;
  left = nullptr;
}

// Inline generational write barrier for a reference store into 'holder'. The fast
// path (holder young, or old but already in the remembered set) is LDUR + AND + SUB
// + CBNZ and never calls out. Only the first young-ref store into a given old object
// reaches the slow path. ARM64 has no push_reg, so the slow path mirrors the existing
// hidden-call discipline: FlushLocalCache (write-through, just drops the cache) and
// save the pending int temps and the destination object to the scratch slots
// (ProcessCopy stores through it after the call), call JitWriteBarrier(holder),
// then restore. Emit while 'holder' still holds the destination object. Inert unless
// minor GC runs (the remembered set is cleared each major cycle). Mirror of
// JitAmd64::EmitWriteBarrier.
void JitArm64::EmitWriteBarrier(Register holder) {
  RegisterHolder* flags_holder = GetRegister();
  Register flags = flags_holder->GetRegister();

  // flags = holder[MARKED_FLAG]   (MARKED_FLAG == -1 word -> LDUR with -8 offset)
  move_mem_reg(MARKED_FLAG * (long)sizeof(size_t), holder, flags);
  // barrier needed iff (flags & (OLD|RSET)) == OLD; (flags & 6) - 2 == 0 selects it
  and_imm_reg(GC_OLD_BIT | GC_RSET_BIT, flags);
  sub_imm_reg(GC_OLD_BIT, flags);
  const long cbnz_index = code_index;
  cbnz_reg(flags);                       // if nonzero -> skip (patched below)
  ReleaseRegister(flags_holder);

  // --- slow path: record holder in the remembered set ---
  FlushLocalCache();                     // drop cached locals (write-through; reload later)

  // Preserve in-flight working-stack int temps across the call. JitWriteBarrier
  // cannot collect, so these are scratch saves (TMP_SCR_1, TMP_SCR_2), never
  // read by the collector. Barrier sites carry an empty working stack (STOR /
  // array element) or a single pending value (COPY); one that carried more
  // used to be skipped silently, and now leaves the method to the interpreter.
  std::vector<std::pair<Register, long> > spilled_ws;
  long ws_off = TMP_SCR_1;
  for(RegInstr* pending : working_stack) {
    if(pending->GetType() == REG_INT) {
      if(ws_off > TMP_SCR_2) {
        CompileFailed(L"more live integer values across a write barrier than scratch slots");
        break;
      }
      const Register r = pending->GetRegister()->GetRegister();
      move_reg_mem(r, ws_off, SP);
      spilled_ws.push_back(std::make_pair(r, ws_off));
      ws_off += sizeof(size_t);
    }
  }

  move_reg_mem(holder, TMP_SCR_0, SP);   // save destination object across the call
  if(holder != X0) {
    move_reg_reg(holder, X0);            // arg0 = holder (AAPCS64)
  }
  move_imm_reg((size_t)MemoryManager::JitWriteBarrier, X10);
  call_reg(X10);
  move_mem_reg(TMP_SCR_0, SP, holder);   // restore destination object
  for(size_t i = 0; i < spilled_ws.size(); ++i) {
    move_mem_reg(spilled_ws[i].second, SP, spilled_ws[i].first);
  }

  // skip:
  const long skip_index = code_index;
  const int32_t imm19 = (int32_t)(skip_index - cbnz_index);
  code[(size_t)cbnz_index] |= ((uint32_t)(imm19 & 0x7FFFF)) << 5;
}

void JitArm64::ProcessStore(StackInstr* instr) {
  Register dest;
  RegisterHolder* addr_holder = nullptr;
  bool is_local = (instr->GetOperand2() == LOCL);
  bool is_func_var = (instr->GetType() == STOR_FUNC_VAR);

  // instance/method memory
  if(is_local) {
    dest = SP;
    // F3: a pinned loop local's register is the local; nothing reaches its frame
    // slot until the loop is left (exit stubs and the fall-through write-back).
    // A deferred MEM_INT never names a pinned slot: loads of pinned slots always
    // produce REG_INT.
    int pin_freg;
    if(instr->GetType() == STOR_FLOAT_VAR && PinnedFloatSlot(instr->GetOperand3(), pin_freg)) {
      RegInstr* value = working_stack.front();
      working_stack.pop_front();
      const Register fpin = PinFloatRegister(pin_freg);
      switch(value->GetType()) {
      case IMM_FLOAT:
        move_imm_freg(value, fpin);
        break;
      case MEM_FLOAT:
        move_mem_freg((long)value->GetOperand(), SP, fpin);
        break;
      case REG_FLOAT:
        fmov_freg_freg(value->GetRegister()->GetRegister(), fpin);
        ReleaseFpRegister(value->GetRegister());
        break;
      default:
        CompileFailed(L"a store to a pinned Float local of an unexpected kind");
        break;
      }
      delete value;
      return;
    }
    int pin_reg;
    if(!is_func_var && PinnedSlot(instr->GetOperand3(), pin_reg)) {
      RegInstr* value = working_stack.front();
      working_stack.pop_front();
      const Register pin = PinRegister(pin_reg);
      switch(value->GetType()) {
      case IMM_INT:
        move_imm_reg(value->GetOperand(), pin);
        break;
      case MEM_INT:
        move_mem_reg((long)value->GetOperand(), SP, pin);
        break;
      case REG_INT:
        move_reg_reg(value->GetRegister()->GetRegister(), pin);
        ReleaseRegister(value->GetRegister());
        break;
      default:
        CompileFailed(L"a store to a pinned loop local of an unexpected kind");
        break;
      }
      delete value;
      return;
    }
    // invalidate cache for this offset (value is being overwritten)
    if(!is_func_var) {
      auto reg_it = local_reg_cache.find(instr->GetOperand3());
      if(reg_it != local_reg_cache.end()) {
        ReleaseRegister(reg_it->second);
        local_reg_cache.erase(reg_it);
      }
      auto freg_it = local_freg_cache.find(instr->GetOperand3());
      if(freg_it != local_freg_cache.end()) {
        ReleaseFpRegister(freg_it->second);
        local_freg_cache.erase(freg_it);
      }

      // Materialize any pending working-stack value that defers to this slot
      // BEFORE it is overwritten. A deferred LOAD of this local (a MEM_INT/
      // MEM_FLOAT still pointing at the slot) would otherwise read the post-store
      // value. This is what breaks TCO'd self-recursive tail calls: e.g.
      // `return Gcd(b, a%b)` compiles to LOAD b; ...; STOR b (:=a%b); STOR a
      // (:= the deferred b) -- without this, the second store reads b's slot,
      // which now holds a%b, so a := a%b instead of the old b.
      const long stor_slot = instr->GetOperand3();
      for(size_t wi = 0; wi < working_stack.size(); ++wi) {
        RegInstr* pend = working_stack[wi];
        if(pend->GetType() == MEM_INT && (long)pend->GetOperand() == stor_slot) {
          RegisterHolder* mh = GetRegister();
          move_mem_reg(stor_slot, SP, mh->GetRegister());
          delete pend;
          working_stack[wi] = new RegInstr(mh);
        }
        else if(pend->GetType() == MEM_FLOAT && (long)pend->GetOperand() == stor_slot) {
          RegisterHolder* mh = GetFpRegister();
          move_mem_freg(stor_slot, SP, mh->GetRegister());
          delete pend;
          working_stack[wi] = new RegInstr(mh);
        }
      }
    }
  }
  // class or instance memory
  else {
    RegInstr* left = working_stack.front();
    working_stack.pop_front();

    addr_holder = LoadObjectReference(left);
    dest = addr_holder->GetRegister();
    CheckNilDereference(dest);

    delete left;
    left = nullptr;
  }

  RegInstr* left = working_stack.front();
  working_stack.pop_front();

  // A func-ref is two words, and each is stored by its OWN working-stack
  // shape: a closure built in this method is a slot or register (closure
  // memory) under an immediate (the packed method id). Every case used to
  // assume the second word had the first word's shape (mirrors the AMD64 fix;
  // jit_funcref_store_mixed_words.obs).
  if(is_func_var) {
    RegInstr* left2 = working_stack.front();
    working_stack.pop_front();
    const long offsets[2] = { instr->GetOperand3(), instr->GetOperand3() + (long)sizeof(size_t) };
    RegInstr* words[2] = { left, left2 };
    for(int w = 0; w < 2; ++w) {
      RegInstr* word = words[w];
      switch(word->GetType()) {
      case IMM_INT:
        move_imm_mem((int64_t)word->GetOperand(), offsets[w], dest);
        break;

      case MEM_INT: {
        RegisterHolder* holder = GetRegister();
        move_mem_reg((long)word->GetOperand(), SP, holder->GetRegister());
        move_reg_mem(holder->GetRegister(), offsets[w], dest);
        ReleaseRegister(holder);
      }
        break;

      case REG_INT:
        move_reg_mem(word->GetRegister()->GetRegister(), offsets[w], dest);
        ReleaseRegister(word->GetRegister());
        break;

      default:
        CompileFailed(L"a function-reference word of an unexpected kind");
        break;
      }
    }
    delete left2;
    left2 = nullptr;
  }
  else switch(left->GetType()) {
  case IMM_INT:
    move_imm_mem((int64_t)left->GetOperand(), instr->GetOperand3(), dest);
    break;

  case MEM_INT: {
    RegisterHolder* holder = GetRegister();
    move_mem_reg((long)left->GetOperand(), SP, holder->GetRegister());
    move_reg_mem(holder->GetRegister(), instr->GetOperand3(), dest);
    if(is_local) {
      CacheLocalRegister(instr->GetOperand3(), holder);
    }
    else {
      ReleaseRegister(holder);
    }
  }
    break;

  case REG_INT: {
    RegisterHolder* holder = left->GetRegister();
    move_reg_mem(holder->GetRegister(), instr->GetOperand3(), dest);
    if(is_local) {
      CacheLocalRegister(instr->GetOperand3(), holder);
    }
    else {
      ReleaseRegister(holder);
    }
  }
    break;

  case IMM_FLOAT:
    move_imm_memf(left, instr->GetOperand3(), dest);
    break;

  case MEM_FLOAT: {
    RegisterHolder* holder = GetFpRegister();
    move_mem_freg((long)left->GetOperand(), SP, holder->GetRegister());
    move_freg_mem(holder->GetRegister(), instr->GetOperand3(), dest);
    if(is_local) {
      CacheLocalFpRegister(instr->GetOperand3(), holder);
    }
    else {
      ReleaseFpRegister(holder);
    }
  }
    break;

  case REG_FLOAT: {
    RegisterHolder* holder = left->GetRegister();
    move_freg_mem(holder->GetRegister(), instr->GetOperand3(), dest);
    if(is_local) {
      CacheLocalFpRegister(instr->GetOperand3(), holder);
    }
    else {
      ReleaseFpRegister(holder);
    }
  }
    break;
  }

  if(addr_holder) {
    // Generational write barrier on instance-field reference stores (not static
    // class memory, which has no GC header).
    if(instr->GetOperand2() != CLS) {
      EmitWriteBarrier(dest);
    }
    ReleaseRegister(addr_holder);
  }

  delete left;
  left = nullptr;
}

void JitArm64::ProcessCopy(StackInstr* instr) {
  Register dest;
  // holds the address of class or instance memory until the value is stored
  RegisterHolder* addr_holder = nullptr;
  // instance/method memory
  if(instr->GetOperand2() == LOCL) {
    dest = SP;
    // F3: copy into a pinned loop local's register; the value stays on the
    // working stack as it is
    int pin_freg;
    if(instr->GetType() == COPY_FLOAT_VAR && PinnedFloatSlot(instr->GetOperand3(), pin_freg)) {
      RegInstr* value = working_stack.front();
      const Register fpin = PinFloatRegister(pin_freg);
      switch(value->GetType()) {
      case IMM_FLOAT:
        move_imm_freg(value, fpin);
        break;
      case MEM_FLOAT:
        move_mem_freg((long)value->GetOperand(), SP, fpin);
        break;
      case REG_FLOAT:
        fmov_freg_freg(value->GetRegister()->GetRegister(), fpin);
        break;
      default:
        CompileFailed(L"a copy to a pinned Float local of an unexpected kind");
        break;
      }
      return;
    }
    int pin_reg;
    if(PinnedSlot(instr->GetOperand3(), pin_reg)) {
      RegInstr* value = working_stack.front();
      const Register pin = PinRegister(pin_reg);
      switch(value->GetType()) {
      case IMM_INT:
        move_imm_reg(value->GetOperand(), pin);
        break;
      case MEM_INT:
        move_mem_reg((long)value->GetOperand(), SP, pin);
        break;
      case REG_INT:
        move_reg_reg(value->GetRegister()->GetRegister(), pin);
        break;
      default:
        CompileFailed(L"a copy to a pinned loop local of an unexpected kind");
        break;
      }
      return;
    }
    // invalidate cache for this offset (value is being modified)
    auto reg_it = local_reg_cache.find(instr->GetOperand3());
    if(reg_it != local_reg_cache.end()) {
      ReleaseRegister(reg_it->second);
      local_reg_cache.erase(reg_it);
    }
    auto freg_it = local_freg_cache.find(instr->GetOperand3());
    if(freg_it != local_freg_cache.end()) {
      ReleaseFpRegister(freg_it->second);
      local_freg_cache.erase(freg_it);
    }

    // A copy overwrites the slot as a store does, so a load of this local that
    // is still deferred on the working stack (a MEM_INT/MEM_FLOAT naming the
    // slot) is read into a register first, as in ProcessStore. Without it the
    // deferred operand read the copied value: at -opt s3 'STOR x; LOAD x' is
    // one COPY, and `F(a ?? "x", b ?? "y")` -- LOAD t; LOAD b; COPY t; ...;
    // LOAD t -- passed b's value as both arguments
    // (jit_copy_deferred_load.obs). The value being copied is the top of the
    // stack and is left as it is: the cases below read it.
    const long copy_slot = instr->GetOperand3();
    for(size_t wi = 1; wi < working_stack.size(); ++wi) {
      RegInstr* pend = working_stack[wi];
      if(pend->GetType() == MEM_INT && (long)pend->GetOperand() == copy_slot) {
        RegisterHolder* mh = GetRegister();
        move_mem_reg(copy_slot, SP, mh->GetRegister());
        delete pend;
        working_stack[wi] = new RegInstr(mh);
      }
      else if(pend->GetType() == MEM_FLOAT && (long)pend->GetOperand() == copy_slot) {
        RegisterHolder* mh = GetFpRegister();
        move_mem_freg(copy_slot, SP, mh->GetRegister());
        delete pend;
        working_stack[wi] = new RegInstr(mh);
      }
    }
  }
  // class or instance memory
  else {
    RegInstr* left = working_stack.front();
    working_stack.pop_front();

    addr_holder = LoadObjectReference(left);
    CheckNilDereference(addr_holder->GetRegister());
    dest = addr_holder->GetRegister();
    // Generational write barrier on instance-field reference stores (not static
    // class memory). Emitted while 'addr_holder' still pins the destination object.
    if(instr->GetOperand2() != CLS) {
      EmitWriteBarrier(dest);
    }

    delete left;
    left = nullptr;
  }

  RegInstr* left = working_stack.front();
  switch(left->GetType()) {
  case IMM_INT: {
    RegisterHolder* holder = GetRegister();
    move_imm_reg(left->GetOperand(), holder->GetRegister());
    move_reg_mem(holder->GetRegister(), instr->GetOperand3(), dest);
    // save register
    working_stack.pop_front();
    working_stack.push_front(new RegInstr(holder));

    delete left;
    left = nullptr;
  }
    break;

  case MEM_INT: {
    RegisterHolder* holder = GetRegister();
    move_mem_reg((long)left->GetOperand(), SP, holder->GetRegister());
    move_reg_mem(holder->GetRegister(), instr->GetOperand3(), dest);
    // save register
    working_stack.pop_front();
    working_stack.push_front(new RegInstr(holder));

    delete left;
    left = nullptr;
  }
    break;

  case REG_INT: {
    RegisterHolder* holder = left->GetRegister();
    move_reg_mem(holder->GetRegister(), instr->GetOperand3(), dest);
  }
    break;

  case IMM_FLOAT: {
    RegisterHolder* holder = GetFpRegister();
    move_imm_freg(left, holder->GetRegister());
    move_freg_mem(holder->GetRegister(), instr->GetOperand3(), dest);
    // save register
    working_stack.pop_front();
    working_stack.push_front(new RegInstr(holder));

    delete left;
    left = nullptr;
  }
    break;

  case MEM_FLOAT: {
    RegisterHolder* holder = GetFpRegister();
    move_mem_freg((long)left->GetOperand(), SP, holder->GetRegister());
    move_freg_mem(holder->GetRegister(), instr->GetOperand3(), dest);
    // save register
    working_stack.pop_front();
    working_stack.push_front(new RegInstr(holder));

    delete left;
    left = nullptr;
  }
    break;

  case REG_FLOAT: {
    RegisterHolder* holder = left->GetRegister();
    move_freg_mem(holder->GetRegister(), instr->GetOperand3(), dest);
  }
    break;
  }

  // released only now: a value loaded above could otherwise take the same register
  if(addr_holder) {
    ReleaseRegister(addr_holder);
  }
}

/**
 * GC roots phase 4 (docs/GC_ROOTS_DESIGN.md section 6.3, option C; the AMD64
 * twin is JitAmd64::SpillPending). The values the working stack holds at a
 * point that can collect -- a callback, a loop-header park -- or that a libm
 * call would clobber are spilled to the frame's typed slots and reloaded
 * after. Which class a value goes to is what the method's reference map says
 * of that operand-stack depth at this instruction:
 *
 *   - an Int, proven, goes to a TMP_VAL_* slot the collector never reads, so
 *     an Int that equals a moved object's address is not rewritten;
 *   - a reference, an unknown, a conflict or a literal goes to a TMP_REF_* slot
 *     the collector scans and relocates, and the slot is cleared on reload so
 *     a dead object does not stay reachable through it;
 *   - a float goes to a TMP_D* slot (fp_slots) or, across a libm call, a
 *     caller-saved one is parked in a free callee-saved register.
 *
 * The map is read only when it lines up with the working stack: the map's
 * height at this instruction, less what the site popped already, must be the
 * working stack's size, and no entry may be a float where the map says Int or
 * reference, or an integer register where it says Float. Otherwise every
 * integer goes to a reference slot, which costs retention at worst. `keep` is
 * how many values from the bottom are spilled (-1: all).
 */
bool JitArm64::SpillPending(long popped, long keep, bool fp_slots, std::vector<PendingSpill>& regs,
                            std::vector<PendingSpill>& fregs, std::vector<ParkedFp>& parked, const wchar_t* what,
                            bool gc_point) {
  const long size = (long)working_stack.size();
  if(keep < 0 || keep > size) {
    keep = size;
  }

  bool mapped = ref_map && ref_map->ok && ref_map_ip >= 0 && ref_map_ip < (long)ref_map->height.size() &&
                ref_map->height[ref_map_ip] == (int)(size + popped);
  if(mapped) {
    long depth = 0;
    for(deque<RegInstr*>::reverse_iterator iter = working_stack.rbegin(); iter != working_stack.rend() && depth < keep; ++iter, ++depth) {
      const RegType type = (*iter)->GetType();
      const uint8_t kind = ref_map->Kind(ref_map_ip, (int)depth);
      const bool is_float = type == REG_FLOAT || type == MEM_FLOAT || type == IMM_FLOAT;
      if(is_float ? (kind == RK_INT || kind == RK_REF) : kind == RK_FLOAT) {
        mapped = false;
        break;
      }
    }
  }
  if(!mapped) {
    spill_mismatch++;
  }

  long ref_offset = TMP_REF_0;
  long val_offset = TMP_VAL_0;
  long fp_offset = TMP_D0;
  long depth = 0;
  for(deque<RegInstr*>::reverse_iterator iter = working_stack.rbegin(); iter != working_stack.rend() && depth < keep; ++iter, ++depth) {
    RegInstr* pending = *iter;
    const uint8_t kind = mapped ? ref_map->Kind(ref_map_ip, (int)depth) : RK_UNKNOWN;
    if(pending->GetType() == REG_INT) {
      const Register r = pending->GetRegister()->GetRegister();
      if(kind == RK_INT) {
        if(val_offset > TMP_VAL_5) {
          CompileFailed(std::wstring(L"more live integer values across ") + what + L" than value slots");
          return false;
        }
        move_reg_mem(r, val_offset, SP);
        regs.push_back({ r, val_offset, false, false });
        val_offset += (long)sizeof(size_t);
        spill_vals++;
      }
      else {
        if(ref_offset > TMP_REF_5) {
          CompileFailed(std::wstring(L"more live references across ") + what + L" than reference slots");
          return false;
        }
        move_reg_mem(r, ref_offset, SP);
        regs.push_back({ r, ref_offset, true, false });
        ref_offset += (long)sizeof(size_t);
        if(kind == RK_REF) {
          spill_refs++;
        }
        else {
          spill_unknown++;
        }
      }
    }
    else if(pending->GetType() == REG_FLOAT) {
      const Register r = pending->GetRegister()->GetRegister();
      if(fp_slots) {
        if(fp_offset > TMP_D3) {
          CompileFailed(std::wstring(L"more live float values across ") + what + L" than float slots");
          return false;
        }
        move_freg_mem(r, fp_offset, SP);
        fregs.push_back({ r, fp_offset, false, false });
        fp_offset += (long)sizeof(size_t);
      }
      else if(r <= D7) {
        // the call preserves D8-D15; only a caller-saved float needs parking
        RegisterHolder* park = GetCalleeSavedFpRegister();
        if(!park) {
          CompileFailed(std::wstring(L"a float value across ") + what + L" and no callee-saved float register free");
          return false;
        }
        fmov_freg_freg(r, park->GetRegister());
        parked.push_back({ r, park });
      }
    }
  }
  // GC roots phase 5: the and/or temp (slot 0) holds what a conditional's
  // branches meet with, an object as often as a Bool, and the collector used
  // to scan it conservatively (9cdc656566). At a point that can collect its
  // word goes to a reference slot when the map says it may be a reference
  // there, and comes back relocated, through X10: a scratch register the pool
  // never hands out, dead at a call either side of it.
  if(gc_point && method->HasAndOr()) {
    const uint8_t kind = mapped ? ref_map->andor[ref_map_ip] : RK_UNKNOWN;
    if(kind != RK_INT && kind != RK_FLOAT && kind != RK_LIT) {
      if(ref_offset > TMP_REF_5) {
        CompileFailed(std::wstring(L"more live references across ") + what + L" than reference slots");
        return false;
      }
      move_mem_reg(JitFrameLayout::ANDOR_OFFSET, SP, X10);
      move_reg_mem(X10, ref_offset, SP);
      regs.push_back({ X10, ref_offset, true, true });
      ref_offset += (long)sizeof(size_t);
      spill_andor++;
    }
  }
  spill_sites++;

  return true;
}

// the values SpillPending spilled come back; a reference slot is cleared so
// the frame does not keep a dead object reachable for as long as it runs.
// The and/or temp's copy goes back to its slot first, through X10, before
// any pending register is reloaded.
void JitArm64::ReloadPending(const std::vector<PendingSpill>& regs, const std::vector<PendingSpill>& fregs,
                             std::vector<ParkedFp>& parked) {
  for(const PendingSpill& spill : regs) {
    if(spill.andor) {
      move_mem_reg(spill.offset, SP, X10);
      move_reg_mem(X10, JitFrameLayout::ANDOR_OFFSET, SP);
      str_xzr_mem(spill.offset, SP);
    }
  }
  for(const PendingSpill& spill : regs) {
    if(spill.andor) {
      continue;
    }
    move_mem_reg(spill.offset, SP, spill.reg);
    if(spill.is_ref) {
      str_xzr_mem(spill.offset, SP);
    }
  }
  for(const PendingSpill& spill : fregs) {
    move_mem_freg(spill.offset, SP, spill.reg);
  }
  for(ParkedFp& p : parked) {
    fmov_freg_freg(p.park->GetRegister(), p.reg);
    ReleaseFpRegister(p.park);
  }
  parked.clear();
}

void JitArm64::ProcessStackCallback(long instr_id, StackInstr* instr, long &instr_index, long params) {
  // flush cached locals before callback (callback may modify memory)
  FlushLocalCache();

  int32_t non_params;
  if(params < 0) {
    non_params = 0;
  }
  else {
    non_params = static_cast<int>(static_cast<int>(working_stack.size()) - params);
  }

#ifdef _DEBUG_JIT_JIT
  std::wcout << L"Return: params=" << params << L", non-params=" << non_params << endl;
#endif

  // The values that stay pending across the call (everything under the
  // arguments) go to the typed spill slots: SpillPending. The map's index is
  // the instruction ProcessInstructions is emitting; a callback for any other
  // instruction would type the stack with the wrong map, so it is checked.
  if(ref_map_ip < 0 || ref_map_ip >= method->GetInstructionCount() || method->GetInstruction(ref_map_ip) != instr) {
    ref_map_ip = -1;
  }
  std::vector<PendingSpill> spilled_regs;
  std::vector<PendingSpill> spilled_fregs;
  std::vector<ParkedFp> parked_fp;
  if(!SpillPending(0, non_params, true, spilled_regs, spilled_fregs, parked_fp, L"a call", true)) {
    return;
  }

  // A bound or cached callee is called straight into its native entry with
  // the values in this frame's outgoing area (EmitNativeCallSite); the bridge
  // is its slow path. Everything else -- an opcode's callback, or a callee
  // whose func-ref result needs two words -- takes the bridge with the values
  // on the operand stack.
  const bool native_site = (direct_callee || virtual_site) && call_return_type != FUNC_TYPE;
  if(native_site) {
    EmitNativeCallSite(instr_id, instr, instr_index, params);
  }
  else {
    // copy values to execution stack
    ProcessReturn(params);
    EmitBridgeCall(instr_id, instr, instr_index);
  }

  // A native site leaves an Int or Float result in D0, whichever path ran. D0
  // is a pool register, so the result moves to a free one before the spilled
  // values come back, one of which may live in D0.
  RegisterHolder* result_holder = nullptr;
  if(native_site) {
    if(call_return_type == FLOAT_TYPE) {
      result_holder = GetFpRegister();
      fmov_freg_freg(D0, result_holder->GetRegister());
    }
    else if(call_return_type == INT_TYPE) {
      result_holder = GetRegister();
      fmov_freg_reg(D0, result_holder->GetRegister());
    }
  }

  // restore register values; a reference slot is cleared once reloaded
  ReloadPending(spilled_regs, spilled_fregs, parked_fp);

  // Reload INSTANCE_MEM from frame->mem[0] in case the GC moved the young
  // 'self' object during the callback: the GC fixes up frame->mem[0] but
  // cannot see the copy in this frame's [SP+INSTANCE_MEM] slot (parity with
  // the AMD64 fix). ARM64 isn't passed frame->mem directly, so derive it
  // from the &frame->jit_mem pointer held in the JIT_MEM slot. A native
  // entry's JIT_MEM points into its own record, which is a StackFrame too.
  {
    const long mem_delta = (long)(offsetof(StackFrame, jit_mem) - offsetof(StackFrame, mem));
    RegisterHolder* tmp = GetRegister();
    move_mem_reg(JIT_MEM, SP, tmp->GetRegister());           // tmp = &frame->jit_mem
    sub_imm_reg(mem_delta, tmp->GetRegister());              // tmp = &frame->mem
    move_mem_reg(0, tmp->GetRegister(), tmp->GetRegister()); // tmp = frame->mem
    move_mem_reg(0, tmp->GetRegister(), tmp->GetRegister()); // tmp = frame->mem[0]
    move_reg_mem(tmp->GetRegister(), INSTANCE_MEM, SP);      // refresh self
    ReleaseRegister(tmp);
  }

  if(native_site) {
    if(result_holder) {
      working_stack.push_front(new RegInstr(result_holder));
    }
    native_result_taken = true;
  }
}

/**
 * LOAD_CLS_INST_ID inline (the receiver is the second working-stack entry, the trap id the
 * first). The same answer as TrapProcessor::LoadClsInstId / MemoryManager::GetObjectID:
 * -1 for a Nil receiver or a word that is not an object instance (mem[TYPE] != NIL_TYPE),
 * else the class id read through the class word (mem[SIZE_OR_CLS] -> StackClass::id, a
 * long: 32 bits on Windows, sign-extended as the interpreter's PushInt does). No call, no
 * allocation and no safepoint, so the receiver in a register cannot go stale.
 *
 * NOT RUN: written without an ARM64 machine, mirroring EmitNativeCallSite's receiver test.
 */
void JitArm64::EmitLoadClsInstId() {
  RegInstr* id_instr = working_stack.front();
  working_stack.pop_front();
  delete id_instr;
  RegInstr* recv = working_stack.front();
  working_stack.pop_front();

  RegisterHolder* holder = nullptr;
  if(recv->GetType() == REG_INT) {
    holder = recv->GetRegister();
  }
  else {
    holder = GetRegister();
    move_mem_reg((long)recv->GetOperand(), SP, holder->GetRegister());
  }
  delete recv;
  recv = nullptr;
  const Register reg = holder->GetRegister();
  RegisterHolder* tmp_holder = GetRegister();
  const Register tmp = tmp_holder->GetRegister();

  std::vector<long> neg_patches;
  neg_patches.push_back(code_index);
  AddMachineCode(0xB4000000 | reg);              // cbz reg, neg: Nil
  move_mem_reg(TYPE * (long)sizeof(size_t), reg, tmp);
  AddMachineCode(0xF100001F | ((uint32_t)instructions::NIL_TYPE << 10) | ((uint32_t)tmp << 5));   // cmp tmp, #NIL_TYPE
  neg_patches.push_back(code_index);
  AddMachineCode(0x54000001);                    // b.ne neg: not an object instance
  move_mem_reg(SIZE_OR_CLS * (long)sizeof(size_t), reg, reg);   // the StackClass
  const long id_offset = (long)StackClass::IdOffset();
  if(sizeof(long) == 4) {
    // ldrsw reg, [reg, #id_offset]
    emit_ldst_imm(0xB9800000, 4, id_offset, reg, reg);
  }
  else {
    move_mem_reg(id_offset, reg, reg);
  }
  const long done_patch = code_index;
  AddMachineCode(B_INSTR);                       // b done
  for(size_t i = 0; i < neg_patches.size(); ++i) {
    PatchBranch(neg_patches[i], code_index);
  }
  move_imm_reg(-1, reg);
  PatchBranch(done_patch, code_index);

  ReleaseRegister(tmp_holder);
  working_stack.push_front(new RegInstr(holder));
}

/**
 * The bridge sequence: JitDirectCall for a bound callee, JitStackCallback
 * with the opcode for anything else. The values are on the operand stack.
 */
void JitArm64::EmitBridgeCall(long instr_id, StackInstr* instr, long instr_index) {
  // set parameters
  move_imm_mem(instr_index - 1, 8, SP);
  move_mem_reg(CALL_STACK_POS, SP, X10);
  move_reg_mem(X10, 0, SP);

  move_mem_reg(CALL_STACK, SP, X7);
  move_mem_reg(OP_STACK_POS, SP, X6);
  move_mem_reg(OP_STACK, SP, X5);
  move_mem_reg(INSTANCE_MEM, SP, X4);
  move_mem_reg(MTHD_ID, SP, X3);
  move_mem_reg(CLS_ID, SP, X2);
  move_imm_reg((size_t)instr, X1);
  // the direct entry takes the callee in place of the opcode
  if(direct_callee) {
    move_imm_reg((size_t)direct_callee, X0);
  }
  else {
    move_imm_reg(instr_id, X0);
  }

  move_imm_reg(direct_callee ? (size_t)JitArm64::JitDirectCall : (size_t)JitArm64::JitStackCallback, X10);
  call_reg(X10);

  // Immediately after the call, while the status is still in X0 and before
  // anything reads the call's value out of it (#925).
  CheckBridgeStatus();
}

/**
 * RTRN with a native entry: the method's value, the working stack's top, into
 * D0 -- Int bits or a Float -- ahead of the exit the entry kind selects.
 * Nothing for a method that returns Nil.
 */
void JitArm64::EmitReturnValue() {
  const MemoryType rtrn = method->GetReturn();
  if((rtrn != INT_TYPE && rtrn != FLOAT_TYPE) || working_stack.empty()) {
    return;
  }
  RegInstr* left = working_stack.front();
  switch(left->GetType()) {
  case IMM_INT:
    move_imm_reg((int64_t)left->GetOperand(), X9);
    fmov_reg_freg(X9, D0);
    break;

  case MEM_INT:
  case MEM_FLOAT:
    move_mem_freg((long)left->GetOperand(), SP, D0);
    break;

  case REG_INT:
    fmov_reg_freg(left->GetRegister()->GetRegister(), D0);
    break;

  case IMM_FLOAT:
    move_imm_freg(left, D0);
    break;

  case REG_FLOAT:
    fmov_freg_freg(left->GetRegister()->GetRegister(), D0);
    break;
  }
}

/**
 * The call's values -- the arguments, the receiver and, for a func-ref call,
 * its packed word -- into this frame's outgoing area in operand-stack order
 * (the receiver above the arguments), and off the working stack. The callee
 * reads its arguments below the end the call site passes in X2; the slow
 * path copies them all onto the operand stack.
 */
void JitArm64::MarshalOutArgs(long params) {
  if(params < 1 || params > (long)working_stack.size()) {
    CompileFailed(L"a call with fewer values on the working stack than arguments");
    return;
  }
  const long non_params = (long)working_stack.size() - params;
  long i = 0;
  long disp = out_base;
  for(deque<RegInstr*>::reverse_iterator iter = working_stack.rbegin(); iter != working_stack.rend(); ++iter) {
    RegInstr* left = (*iter);
    if(i < non_params) {
      i++;
      continue;
    }
    switch(left->GetType()) {
    case IMM_INT:
      move_imm_mem((int64_t)left->GetOperand(), disp, SP);
      break;

    case MEM_INT: {
      RegisterHolder* temp_holder = GetRegister();
      move_mem_reg((long)left->GetOperand(), SP, temp_holder->GetRegister());
      move_reg_mem(temp_holder->GetRegister(), disp, SP);
      ReleaseRegister(temp_holder);
    }
      break;

    case REG_INT:
      move_reg_mem(left->GetRegister()->GetRegister(), disp, SP);
      break;

    case IMM_FLOAT:
      move_imm_memf(left, disp, SP);
      break;

    case MEM_FLOAT: {
      RegisterHolder* temp_holder = GetFpRegister();
      move_mem_freg((long)left->GetOperand(), SP, temp_holder->GetRegister());
      move_freg_mem(temp_holder->GetRegister(), disp, SP);
      ReleaseFpRegister(temp_holder);
    }
      break;

    case REG_FLOAT:
      move_freg_mem(left->GetRegister()->GetRegister(), disp, SP);
      break;
    }
    disp += (long)sizeof(size_t);
  }

  // clean up working stack
  for(long j = 0; j < params; ++j) {
    RegInstr* left = working_stack.front();
    working_stack.pop_front();
    switch(left->GetType()) {
    case REG_INT:
      ReleaseRegister(left->GetRegister());
      break;

    case REG_FLOAT:
      ReleaseFpRegister(left->GetRegister());
      break;

    default:
      break;
    }
    delete left;
    left = nullptr;
  }
}

/**
 * A native call site (JIT_CALLING_CONVENTION_DESIGN.md section 12, the ARM64
 * form of sections 8 to 11). The values go to the outgoing area; the entry
 * comes from the callee's word (a bound call) or the site's inline cache (a
 * `virtual` or func-ref call); a negative status branches to the teardown,
 * carrying the callee's status out to this method's own caller (#925 gap 3).
 * The slow path -- a callee not compiled yet, a full call stack, a Nil
 * receiver, a miss the resolver cannot fill -- copies the area onto the
 * operand stack and runs the bridge, then pops the result into D0, where the
 * fast path leaves it. Every live register was spilled to its TMP slot by
 * ProcessStackCallback, so the sequence uses any register it likes; x17
 * carries the entry (add_sp_imm_reg borrows x16 for a wide offset).
 */
void JitArm64::EmitNativeCallSite(long instr_id, StackInstr* instr, long instr_index, long params) {
  static const long RECORD_KEY = (long)offsetof(JitVirtualRecord, key);
  static const long RECORD_ENTRY = (long)offsetof(JitVirtualRecord, entry);
  const bool funcref = virtual_site && virtual_site->funcref;
  const long callee_params = params - (funcref ? 2 : 1);
  const long SELF = out_base + callee_params * (long)sizeof(size_t);
  const long KEY = SELF + (long)sizeof(size_t);
#ifdef _DEBUG_JIT_JIT
  if(direct_callee) {
    std::wcout << L"NATIVE_CALL: name='" << direct_callee->GetName() << L"'" << std::endl;
  }
  else if(funcref) {
    std::wcout << L"FUNCREF_CALL" << std::endl;
  }
  else {
    std::wcout << L"VIRTUAL_CALL: name='" << virtual_site->declaration->GetName() << L"'" << std::endl;
  }
#endif
  MarshalOutArgs(params);
  if(!compile_success) {
    return;
  }

  std::vector<long> slow_patches;
  long error_patch = -1;
  long done_patch = -1;
  if(direct_callee) {
    // x17 = callee->native_entry, with the acquire x86 gets from a plain
    // load; null while the callee has none, and the slow path counts the call
    move_imm_reg((int64_t)direct_callee->NativeEntryAddress(), XS2);
    ldar_reg_mem(XS2, XS2);
    slow_patches.push_back(code_index);
    AddMachineCode(0xB4000000 | XS2);            // cbz x17, slow
    EmitNativeCall(SELF, XS2, slow_patches, error_patch, done_patch);
  }
  else {
    // the key: the receiver's class word, or the func-ref word. A Nil
    // receiver or a non-object goes to the bridge, which reports it.
    move_mem_reg(funcref ? KEY : SELF, SP, X10);
    if(funcref) {
      move_reg_reg(X10, X11);
    }
    else {
      slow_patches.push_back(code_index);
      AddMachineCode(0xB4000000 | X10);          // cbz x10, slow: Nil receiver
      move_mem_reg(TYPE * (long)sizeof(size_t), X10, X11);
      AddMachineCode(0xF100001F | ((uint32_t)instructions::NIL_TYPE << 10) | ((uint32_t)X11 << 5));   // cmp x11, #NIL_TYPE
      slow_patches.push_back(code_index);
      AddMachineCode(0x54000001);                // b.ne slow: not an object instance
      move_mem_reg(SIZE_OR_CLS * (long)sizeof(size_t), X10, X11);   // the receiver's class
    }
    move_imm_reg((int64_t)virtual_site, X12);   // &site->current, the site's first member
    ldar_reg_mem(X12, X13);                      // the site's current record
    const long miss_patch_a = code_index;
    AddMachineCode(0xB4000000 | X13);            // cbz x13, miss
    move_mem_reg(RECORD_KEY, X13, X14);
    AddMachineCode(0xEB00001F | ((uint32_t)X11 << 16) | ((uint32_t)X14 << 5));   // cmp x14, x11
    const long miss_patch_b = code_index;
    AddMachineCode(0x54000001);                  // b.ne miss
    // hit: the record for the error report goes to the first fixed slot
    // (only a callback's arguments use it), then its entry
    const long hit_index = code_index;
    move_reg_mem(X13, 0, SP);
    move_mem_reg(RECORD_ENTRY, X13, XS2);
    EmitNativeCall(SELF, XS2, slow_patches, error_patch, done_patch);

    // miss: a record from the resolver, or the bridge
    PatchBranch(miss_patch_a, code_index);
    PatchBranch(miss_patch_b, code_index);
    move_reg_reg(X10, X1);
    move_imm_reg((int64_t)virtual_site, X0);
    move_imm_reg(funcref ? (int64_t)(size_t)JitCompiler::JitResolveFuncRefSite
                         : (int64_t)(size_t)JitCompiler::JitResolveVirtualSite, XS2);
    call_reg(XS2);
    slow_patches.push_back(code_index);
    AddMachineCode(0xB4000000 | X0);             // cbz x0, slow: no record
    move_reg_reg(X0, X13);
    AddMachineCode(B_INSTR | ((uint32_t)(hit_index - code_index) & 0x03FFFFFF));   // b hit
  }

  // error: the callee's status leaves this method the way a guard stub's does
  // (#925 gap 3) -- through the teardown with the status still in X0, so a
  // Try() region below can take it. This used to call JitNativeCallError, which
  // printed and exited, so a compiled caller could not recover from a compiled
  // callee's failure even though the failing frame had already returned and the
  // handler stack was intact.
  //
  // The same exit and the same patch list as CheckBridgeStatus, deliberately:
  // both arrive with the status in X0 and want the same unwinding. `b.al`
  // rather than `b`, because that list writes imm19 at bits 23:5 -- the
  // conditional encoding -- and a plain B's imm26 would be corrupted by it.
  // The teardown pops this frame's own record on the way out when it owns one,
  // which is what makes the chain unwind: the callee popped its own already.
  PatchBranch(error_patch, code_index);
  bridge_status_offsets.push_back(code_index);
  AddMachineCode(0x5400000E);                    // b.al <teardown>, imm19 patched

  // slow: the values onto the operand stack, in order, then the bridge
  for(const long patch : slow_patches) {
    PatchBranch(patch, code_index);
  }
  move_mem_reg(OP_STACK, SP, X9);
  move_mem_reg(OP_STACK_POS, SP, X10);
  move_mem_reg(0, X10, X11);
  add_shifted_reg_reg(X11, 3, X9);               // x9 = &op_stack[count]
  for(long i = 0; i < params; ++i) {
    move_mem_reg(out_base + i * (long)sizeof(size_t), SP, X12);
    move_reg_mem(X12, i * (long)sizeof(size_t), X9);
  }
  add_imm_reg(params, X11);
  move_reg_mem(X11, 0, X10);
  EmitBridgeCall(instr_id, instr, instr_index);
  // the result from the operand stack into D0, where the native path leaves it
  if(call_return_type == INT_TYPE || call_return_type == FLOAT_TYPE) {
    move_mem_reg(OP_STACK_POS, SP, X10);
    move_mem_reg(0, X10, X11);
    sub_imm_reg(1, X11);
    move_reg_mem(X11, 0, X10);
    move_mem_reg(OP_STACK, SP, X9);
    ldr_base_index_freg(X9, X11, D0);
  }
  PatchBranch(done_patch, code_index);
  last_cmp_was_zero = false;
}

/**
 * With the entry in `entry`: a full call stack goes to the bridge, which
 * reports it; self, this frame's stack pointer and the arguments' end go into
 * X0-X2; the call (call_reg keeps LR); a negative status goes to the error
 * block, anything else past it.
 */
void JitArm64::EmitNativeCall(long self_offset, Register entry, std::vector<long>& slow_patches, long& error_patch, long& done_patch) {
  // X10 = the thread's CallStack (call_stack.h). The depth is compared with
  // its committed limit, not a constant (the bridge commits more, or reports
  // the maximum); a 4-byte long loads zero-extended, and pos is never -1 at a
  // call. Then the native stack: below the floor, the bridge reports a full
  // call stack. X12 is free: every live register was spilled.
  move_mem_reg(CALL_STACK_POS, SP, X10);
  load_long(0, X10, X11);
  move_mem_reg(CALL_STACK_LIMIT_OFFSET, X10, X12);
  AddMachineCode(0xEB00001F | ((uint32_t)X12 << 16) | ((uint32_t)X11 << 5));   // cmp x11, x12
  slow_patches.push_back(code_index);
  AddMachineCode(0x5400000A);                    // b.ge slow
  move_mem_reg(CALL_STACK_FLOOR_OFFSET, X10, X12);
  AddMachineCode(0xEB2063FF | ((uint32_t)X12 << 16));   // cmp sp, x12 (SUBS XZR, SP, X12, UXTX)
  slow_patches.push_back(code_index);
  AddMachineCode(0x54000003);                    // b.lo slow
  add_sp_imm_reg(self_offset, X2);               // the arguments' end
  add_sp_imm_reg(0, X1);                         // this frame: the callee copies its stacks from here
  move_mem_reg(self_offset, SP, X0);             // self
  call_reg(entry);
  error_patch = code_index;
  AddMachineCode(0xB7F80000 | X0);               // tbnz x0, #63, error
  done_patch = code_index;
  AddMachineCode(B_INSTR);                       // b done
}

// Patch a forward or backward branch at `from` to land on `to`: B (imm26),
// TBZ/TBNZ (imm14), or B.cond/CBZ/CBNZ (imm19), the field cleared first.
void JitArm64::PatchBranch(long from, long to) {
  if(from < 0) {
    return;
  }
  const uint32_t offset = (uint32_t)(to - from);
  uint32_t op_code = code[(size_t)from];
  if((op_code & 0x7C000000) == 0x14000000) {
    op_code = (op_code & 0xFC000000) | (offset & 0x03FFFFFF);
  }
  else if((op_code & 0x7E000000) == 0x36000000) {
    op_code = (op_code & ~(0x3FFFu << 5)) | ((offset & 0x3FFF) << 5);
  }
  else {
    op_code = (op_code & ~(0x7FFFFu << 5)) | ((offset & 0x7FFFF) << 5);
  }
  code[(size_t)from] = op_code;
}

// the method's inline caches when its compile fails (a compiled method's
// NativeCode owns them)
void JitArm64::ReleaseVirtualSites() {
  for(JitVirtualSite* site : virtual_sites) {
    delete site;
  }
  virtual_sites.clear();
}

// ldar Xt, [Xn]
void JitArm64::ldar_reg_mem(Register base, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [ldar " << GetRegisterName(dest) << L", [" << GetRegisterName(base) << L"]]" << std::endl;
#endif
  AddMachineCode(0xC8DFFC00 | ((uint32_t)(base & 0x1F) << 5) | (uint32_t)(dest & 0x1F));
}

// stlr Xt, [Xn] (or Wt for a four-byte field)
void JitArm64::stlr_reg_mem(Register src, Register base, bool is32) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [stlr " << GetRegisterName(src) << L", [" << GetRegisterName(base) << L"]]" << std::endl;
#endif
  AddMachineCode((is32 ? 0x889FFC00 : 0xC89FFC00) | ((uint32_t)(base & 0x1F) << 5) | (uint32_t)(src & 0x1F));
}

// str Xt, [Xn, Xm, lsl #3]
void JitArm64::str_base_index_reg(Register src, Register base, Register index) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [str " << GetRegisterName(src) << L", [" << GetRegisterName(base)
             << L", " << GetRegisterName(index) << L", lsl #3]]" << std::endl;
#endif
  AddMachineCode(0xF8207800 | ((uint32_t)(index & 0x1F) << 16) | ((uint32_t)(base & 0x1F) << 5) | (uint32_t)(src & 0x1F));
}

// fmov Dd, Xn: the integer bits, unconverted
void JitArm64::fmov_reg_freg(Register src, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [fmov " << GetRegisterName(dest) << L", " << GetRegisterName(src) << L"]" << std::endl;
#endif
  AddMachineCode(0x9E670000 | ((uint32_t)(src & 0x1F) << 5) | (uint32_t)(dest & 0x1F));
}

// fmov Xd, Dn: the float's bits, unconverted
void JitArm64::fmov_freg_reg(Register src, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [fmov " << GetRegisterName(dest) << L", " << GetRegisterName(src) << L"]" << std::endl;
#endif
  AddMachineCode(0x9E660000 | ((uint32_t)(src & 0x1F) << 5) | (uint32_t)(dest & 0x1F));
}

// a 64-bit immediate with movz/movk only: move_imm_reg may load a wide
// constant from the constant pool, which the native prologue has not set up
void JitArm64::move_imm64_reg(int64_t imm, Register reg) {
  const uint64_t value = (uint64_t)imm;
  bool first = true;
  for(int i = 0; i < 4; ++i) {
    const uint32_t chunk = (uint32_t)((value >> (i * 16)) & 0xFFFF);
    if(chunk || (i == 3 && first)) {
      AddMachineCode((first ? 0xD2800000 : 0xF2800000) | ((uint32_t)i << 21) | (chunk << 5) | (uint32_t)(reg & 0x1F));
      first = false;
    }
  }
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [mov " << GetRegisterName(reg) << L", #" << imm << L" (movz/movk)]" << std::endl;
#endif
}

// add Xd, sp, #imm; a wide one goes through x16, which nothing else uses
void JitArm64::add_sp_imm_reg(long imm, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [add " << GetRegisterName(dest) << L", sp, #" << imm << L"]" << std::endl;
#endif
  if(imm >= 0 && imm <= 4095) {
    AddMachineCode(0x910003E0 | ((uint32_t)imm << 10) | (uint32_t)(dest & 0x1F));
  }
  else {
    move_imm64_reg(imm, XS1);
    AddMachineCode(0x8B2063E0 | ((uint32_t)XS1 << 16) | (uint32_t)(dest & 0x1F));   // add xd, sp, x16 (uxtx)
  }
}

// A VM `long` (a StackFrame's ip and jit_offset, the call stack's position):
// four bytes on Windows ARM64, eight on macOS and Linux.
void JitArm64::load_long(long offset, Register base, Register dest) {
  if(sizeof(long) == 4) {
    move_mem32_reg(offset, base, dest);
  }
  else {
    move_mem_reg(offset, base, dest);
  }
}

void JitArm64::store_long(Register src, long offset, Register base) {
  if(sizeof(long) == 4) {
    move_reg_mem32(src, offset, base);
  }
  else {
    move_reg_mem(src, offset, base);
  }
}

void JitArm64::store_long_zero(long offset, Register base) {
  if(sizeof(long) == 4) {
    emit_ldst_imm(0xB9000000, 4, offset, base, SP);          // str wzr
  }
  else {
    str_xzr_mem(offset, base);
  }
}

/**
 * F3: choose, per loop, the integer locals that live in X20.. for the loop's
 * extent (docs/JIT_LOOP_LOCALS_DESIGN.md, section 3; the AMD64 backend's
 * PlanPinRegions is the reference). Runs after ProcessIndices, so the slots are
 * known, and before the frame is sized, which reserves the save slots.
 * This backend keys a jump's target on the LBL that names it
 * (StackInstr::JumpTargetLabelIndex), throughout.
 */
void JitArm64::PlanPinRegions() {
  pin_regions.clear();
  pin_count = 0;
  pins_float = false;
  active_pin_region = -1;
  const long count = method->GetInstructionCount();
  instr_index_of.clear();
  std::vector<std::pair<long, long> > spans;   // (header, back-edge) of every loop
  for(long i = 0; i < count; ++i) {
    StackInstr* instr = method->GetInstruction(i);
    instr_index_of[instr] = i;
    if(instr->GetType() == JMP && instr->JumpTargetLabelIndex() < i) {
      spans.push_back(std::make_pair(instr->JumpTargetLabelIndex(), i));
    }
  }
  if(spans.empty()) {
    return;
  }
  // diagnostics: OBJECK_JIT_PIN_MAX=<n> caps the pinned locals per loop (0 turns
  // pinning off); OBJECK_JIT_PIN_SKIP=<substring> leaves matching methods alone
  int pin_max = PIN_REG_COUNT;
  std::string env_max;
  if(JitEnvFlag("OBJECK_JIT_PIN_MAX", &env_max)) {
    pin_max = atoi(env_max.c_str());
    if(pin_max < 0) pin_max = 0;
    if(pin_max > PIN_REG_COUNT) pin_max = PIN_REG_COUNT;
  }
  std::string skip;
  if(JitEnvFlag("OBJECK_JIT_PIN_SKIP", &skip) && !skip.empty()) {
    const std::wstring name = method->GetName();
    if(name.find(std::wstring(skip.begin(), skip.end())) != std::wstring::npos) {
      pin_max = 0;
    }
  }
  if(pin_max == 0) {
    return;
  }
  // Float locals pin in D12-D15, callee-saved (the prologue's D8-D15 save
  // covers them), so a call inside the loop leaves them as they were. The full
  // set by default; OBJECK_JIT_PIN_MAX caps floats too when it is set.
  int pin_fmax = PIN_FREG_COUNT;
  if(!env_max.empty()) {
    pin_fmax = std::min(pin_fmax, pin_max);
  }
  // maximal regions: sort the loops by header and merge overlapping and nested ones
  std::vector<std::pair<long, long> > sorted_spans(spans);
  std::sort(sorted_spans.begin(), sorted_spans.end());
  std::vector<std::pair<long, long> > regions;
  for(const auto& span : sorted_spans) {
    if(!regions.empty() && span.first <= regions.back().second) {
      regions.back().second = std::max(regions.back().second, span.second);
    }
    else {
      regions.push_back(span);
    }
  }
  // slot id -> declared type. The and/or temp (slot 0 when HasAndOr) has no
  // declaration and is left alone; FUNC_PARM takes two slots.
  std::unordered_map<long, ParamType> id_types;
  {
    long id = method->HasAndOr() ? 1 : 0;
    StackDclr** dclrs = method->GetDeclarations();
    const long num_dclrs = method->GetNumberDeclarations();
    for(long j = 0; j < num_dclrs; ++j) {
      id_types[id] = dclrs[j]->type;
      id += (dclrs[j]->type == FUNC_PARM) ? 2 : 1;
    }
  }
  for(const auto& region : regions) {
    const long header = region.first;
    const long end = region.second;
    // eligible only if no jump from outside lands inside (other than on the
    // header) and no jump from inside leaves backwards past the header
    bool eligible = true;
    for(long i = 0; i < count && eligible; ++i) {
      StackInstr* instr = method->GetInstruction(i);
      std::vector<long> targets;
      if(instr->GetType() == JMP) {
        targets.push_back(instr->JumpTargetLabelIndex());
      }
      else if(instr->GetType() == JMP_TABLE) {
        // a select's table is a bundle of edges, the default plus one per slot.
        // Only a JMP gets a write-back stub on the way out of a region, so none
        // of a table's edges may cross the region's boundary or land on its header.
        targets.push_back(instr->JumpDefaultTargetLabelIndex());
        for(long s = 1; s <= instr->GetOperand2() && i + s < count; ++s) {
          targets.push_back(method->GetInstruction(i + s)->JumpTargetLabelIndex());
        }
      }
      else {
        continue;
      }
      const bool src_in = (i >= header && i <= end);
      for(const long target : targets) {
        const bool dst_in = (target > header && target <= end);
        const bool table = (instr->GetType() == JMP_TABLE);
        if((!src_in && dst_in) || (src_in && target < header) ||
           (src_in && !dst_in && table) || (src_in && table && target == header)) {
          eligible = false;
          break;
        }
      }
    }
    if(!eligible) {
      continue;
    }
    // accesses per candidate slot, an access in a nested loop weighted by depth
    std::unordered_map<long, long> weights;
    std::unordered_map<long, long> fweights;   // Float candidates
    std::unordered_map<long, long> slot_ids;
    for(long i = header; i <= end; ++i) {
      StackInstr* instr = method->GetInstruction(i);
      const InstructionType type = instr->GetType();
      const bool int_access = (type == LOAD_LOCL_INT_VAR || type == STOR_LOCL_INT_VAR || type == COPY_LOCL_INT_VAR);
      const bool float_access = (type == LOAD_FLOAT_VAR || type == STOR_FLOAT_VAR || type == COPY_FLOAT_VAR);
      if((!int_access && !float_access) || instr->GetOperand2() != LOCL) {
        continue;
      }
      auto declared = id_types.find(instr->GetOperand());
      if(declared == id_types.end()) {
        continue;
      }
      if(int_access && declared->second != INT_PARM && declared->second != CHAR_PARM) {
        continue;
      }
      if(float_access && (pin_fmax == 0 || declared->second != FLOAT_PARM)) {
        continue;
      }
      long depth = 0;
      for(const auto& span : spans) {
        if(i >= span.first && i <= span.second) {
          ++depth;
        }
      }
      (float_access ? fweights : weights)[instr->GetOperand3()] += (1L << std::min(depth * 2, 12L));
      slot_ids[instr->GetOperand3()] = instr->GetOperand();
    }
    if(weights.empty() && fweights.empty()) {
      continue;
    }
    std::vector<std::pair<long, long> > ranked;   // (-weight, slot): heaviest first, ties by slot
    for(const auto& weight : weights) {
      ranked.push_back(std::make_pair(-weight.second, weight.first));
    }
    std::sort(ranked.begin(), ranked.end());
    std::vector<std::pair<long, long> > franked;
    for(const auto& weight : fweights) {
      franked.push_back(std::make_pair(-weight.second, weight.first));
    }
    std::sort(franked.begin(), franked.end());
    PinRegion pin;
    pin.header = header;
    pin.end = end;
    pin.loop_offset = -1;
    for(size_t k = 0; k < ranked.size() && (int)pin.slots.size() < pin_max; ++k) {
      pin.slots.push_back(ranked[k].second);
    }
    for(size_t k = 0; k < franked.size() && (int)pin.fslots.size() < pin_fmax; ++k) {
      pin.fslots.push_back(franked[k].second);
    }
    pin_regions.push_back(pin);
    pin_count = std::max(pin_count, (int)pin.slots.size());
    if(!pin.fslots.empty()) {
      pins_float = true;
    }
    if(JitReportEnabled()) {
      std::wcerr << L"[jit] " << method->GetName() << L": pinned " << pin.slots.size()
                 << L" local(s) in loop [" << header << L"," << end << L"], slot id(s)";
      for(size_t k = 0; k < pin.slots.size(); ++k) {
        std::wcerr << L" " << slot_ids[pin.slots[k]];
      }
      if(!pin.fslots.empty()) {
        std::wcerr << L"; " << pin.fslots.size() << L" float(s), slot id(s)";
        for(size_t k = 0; k < pin.fslots.size(); ++k) {
          std::wcerr << L" " << slot_ids[pin.fslots[k]];
        }
      }
      std::wcerr << std::endl;
    }
  }
}

int JitArm64::PinRegionStartingAt(long header_index) {
  for(size_t r = 0; r < pin_regions.size(); ++r) {
    if(pin_regions[r].header == header_index) {
      return (int)r;
    }
  }
  return -1;
}

int JitArm64::PinRegionContaining(long instr_idx) {
  for(size_t r = 0; r < pin_regions.size(); ++r) {
    if(instr_idx >= pin_regions[r].header && instr_idx <= pin_regions[r].end) {
      return (int)r;
    }
  }
  return -1;
}

bool JitArm64::PinnedSlot(long offset, int& reg_index) {
  if(active_pin_region < 0) {
    return false;
  }
  const std::vector<long>& slots = pin_regions[active_pin_region].slots;
  for(size_t i = 0; i < slots.size(); ++i) {
    if(slots[i] == offset) {
      reg_index = (int)i;
      return true;
    }
  }
  return false;
}

bool JitArm64::PinnedFloatSlot(long offset, int& reg_index) {
  if(active_pin_region < 0) {
    return false;
  }
  const std::vector<long>& fslots = pin_regions[active_pin_region].fslots;
  for(size_t i = 0; i < fslots.size(); ++i) {
    if(fslots[i] == offset) {
      reg_index = (int)i;
      return true;
    }
  }
  return false;
}

// entry loads; interior jumps to the header land on loop_offset, past them
void JitArm64::EmitPinEntry(int region) {
  PinRegion& pin = pin_regions[region];
  for(size_t i = 0; i < pin.slots.size(); ++i) {
    move_mem_reg(pin.slots[i], SP, PinRegister((int)i));
  }
  for(size_t i = 0; i < pin.fslots.size(); ++i) {
    move_mem_freg(pin.fslots[i], SP, PinFloatRegister((int)i));
  }
  pin.loop_offset = code_index;
  active_pin_region = region;
}

void JitArm64::EmitPinWriteBack(int region) {
  const PinRegion& pin = pin_regions[region];
  for(size_t i = 0; i < pin.slots.size(); ++i) {
    move_reg_mem(PinRegister((int)i), pin.slots[i], SP);
  }
  for(size_t i = 0; i < pin.fslots.size(); ++i) {
    move_freg_mem(PinFloatRegister((int)i), pin.fslots[i], SP);
  }
}

// one stub per jump that leaves a pinned loop: store the locals, then branch to
// the real target. Emitted after the body; reached only by those jumps.
void JitArm64::EmitPinExitStubs() {
  pin_exit_stub_offsets.clear();
  if(pin_regions.empty()) {
    return;
  }
  for(const auto& entry : jump_table) {
    StackInstr* jump = entry.second;
    auto src_index = instr_index_of.find(jump);
    if(src_index == instr_index_of.end()) {
      continue;
    }
    const int region = PinRegionContaining(src_index->second);
    if(region < 0) {
      continue;
    }
    const PinRegion& pin = pin_regions[region];
    const long target = jump->JumpTargetLabelIndex();
    if(target >= pin.header && target <= pin.end) {
      continue;
    }
    pin_exit_stub_offsets[entry.first] = code_index;
    EmitPinWriteBack(region);
    const long dest_offset = method->GetInstruction(target)->GetOffset();
    const long rel = dest_offset - code_index;
    AddMachineCode(B_INSTR | (uint32_t)(rel & 0x03FFFFFF));
  }
}

// GC safepoint: poll MemoryManager::SafePoint() so a JITed loop parks for a
// stop-the-world collection. Emitted only at loop-header labels (back-edge
// targets), so every cyclic path hits one each iteration. The working stack is
// flushed at a label so no live JIT temp is held; persistent JIT state lives in
// SP-relative slots, not caller-saved registers, and SafePoint takes no params
// and returns void, so the call clobbers nothing the JIT relies on (x30 is saved
// in the prologue).
//
// A hot loop crosses the header each iteration, so the common case (no collection)
// must stay off the call path: inline a load-acquire of the stop-the-world flag
// and only CALL SafePoint() when it is set. ldarb mirrors SafePoint's acquire
// load on the weak ARM64 memory model. &stw_active is cached in callee-saved X19
// (prologue), so the fast path needs no address materialization; X10/X11 are
// caller-saved scratch, dead at a label. Mirror of JitAmd64::EmitJitSafePoint.
void JitArm64::EmitJitSafePoint() {
  // Fast path: ldarb W11, [X19]; cbz W11, skip. X19 caches &stw_active (loaded once
  // in the prologue), so the common no-collection path is just this load + branch —
  // no per-poll address materialization. ldarb keeps SafePoint's acquire ordering.
  AddMachineCode(0x08DFFC00 | ((X19 & 0x1F) << 5) | (X11 & 0x1F));    // ldarb W11, [X19]
  const long cbz_index = code_index;
  cbz_reg(X11);                                                       // cbz W11, skip (patched below)
  // Slow path: a collection is active — park.
  //
  // The working stack is usually empty at a loop header, but not when the -opt
  // s3 inliner pastes a callee with a loop into an expression whose earlier
  // operands are still pending in pool registers (materialized at the label,
  // #1256). Every pool register (X0-X7, X12-X15, D0-D7) is caller-saved, so
  // SafePoint, an ordinary call, clobbers them, and while this thread is parked
  // another thread's collection may move a young object a pending value points
  // to. The pending values go to the typed spill slots the callback path
  // uses (SpillPending): a reference to a TMP_REF_* slot the collector marks
  // and relocates, an Int the map proves to a TMP_VAL_* slot it never reads,
  // and they come back after the park; see the AMD64 twin. All of this sits
  // between the cbz and its target, whose distance is computed below, so no
  // hand-computed offset moves.
  std::vector<PendingSpill> parked_regs;
  std::vector<PendingSpill> parked_fregs;
  std::vector<ParkedFp> parked_fp;
  if(!SpillPending(0, -1, true, parked_regs, parked_fregs, parked_fp, L"a loop-header safepoint", true)) {
    return;
  }
  move_imm_reg((size_t)MemoryManager::SafePoint, X10);
  call_reg(X10);
  // While this thread was parked, another thread's collection may have promoted
  // (moved) the young 'self' this frame runs on. The collector relocates
  // frame->mem[0], but it cannot see this frame's [SP+INSTANCE_MEM] copy, which
  // every instance-variable access in the loop reads. The callback path refreshes
  // the slot after its call for the same reason (ProcessStackCallback); a
  // loop-header park needs the same refresh (#746). Only the slow path parks, so
  // only it pays. X10 carried the call target: clobbered by the call, dead at a
  // label. Same derivation as the callback path: ARM64 is not passed frame->mem,
  // so walk from the &frame->jit_mem pointer in the JIT_MEM slot.
  {
    const long mem_delta = (long)(offsetof(StackFrame, jit_mem) - offsetof(StackFrame, mem));
    move_mem_reg(JIT_MEM, SP, X10);           // X10 = &frame->jit_mem
    sub_imm_reg(mem_delta, X10);              // X10 = &frame->mem
    move_mem_reg(0, X10, X10);                // X10 = frame->mem
    move_mem_reg(0, X10, X10);                // X10 = frame->mem[0], relocated self
    move_reg_mem(X10, INSTANCE_MEM, SP);      // refresh the frame's self
  }
  // the pending values, relocated if a collection moved what they point to
  ReloadPending(parked_regs, parked_fregs, parked_fp);
  // Backpatch the cbz imm19 (bits 23:5, offset in instructions) to land past the call.
  const long skip_index = code_index;
  const int32_t imm19 = (int32_t)(skip_index - cbz_index);
  code[(size_t)cbz_index] |= ((uint32_t)(imm19 & 0x7FFFF)) << 5;
}

// A bounds guard's cold stub; the twin of JitAmd64::EmitBoundsStubs, which
// has the reasoning. The guard's two b.cond used to branch to the shared
// -2/-3 handlers in the epilogue, which know nothing about the access, so a
// compiled fault said "Index out of bounds" where the interpreter says "Index
// out of bounds: 5,2". Each now branches here: the index and element count are
// still in the two registers the compare used; they go to
// StackInterpreter::JitBoundsFault, which records them and returns -2
// (negative index) or -3, and the stub branches to the teardown with the
// status in X0, as a bridge call's status does (epilog_index + 10, see Epilog).
// Nothing on the in-bounds path changes: the compare and the two b.cond words
// are the ones they were, only their targets differ, and the stub sits after
// the epilogue.
//
// SP is fixed for the method body on ARM64 and 16-byte aligned, as at the
// safepoint call, so the call needs no alignment fix; the frame is abandoned,
// so every register is free. Written following the AMD64 stub; NOT built or
// run on ARM64 by the author.
void JitArm64::EmitBoundsStubs() {
  for(const BoundsSite& site : bounds_sites) {
    const long stub_index = code_index;
    PatchBranch(site.less_index, stub_index);
    PatchBranch(site.greater_index, stub_index);

    // index -> X0, size -> X1 through X9/X10: either may already sit in the
    // other's argument register
    move_reg_reg(site.index_reg, X9);
    move_reg_reg(site.size_reg, X10);
    move_reg_reg(X9, X0);
    move_reg_reg(X10, X1);
    move_imm_reg((size_t)Runtime::StackInterpreter::JitBoundsFault, X10);
    call_reg(X10);

    // X0 = the status; to the teardown, which leaves it alone
    const long branch_index = code_index;
    AddMachineCode(B_INSTR);
    PatchBranch(branch_index, epilog_index + 10);
  }
}

void JitArm64::ProcessReturn(long params) {
  // A params count above the modeled working stack means the instruction's
  // operand over-counts (the TRAP *_ARY_LEN emissions stamped 5 for 4 pushed
  // values; .obl files built before that fix still carry the bad operand).
  // The cleanup loop below would then front()/pop_front() an empty deque --
  // a compile-time crash. Values beyond the model never existed, so flushing
  // exactly what the model holds is the correct marshalling: clamp.
  if(params > (long)working_stack.size()) {
    params = (long)working_stack.size();
  }
  if(!working_stack.empty()) {
    // top = &op_stack[count]; every value goes at a growing displacement from
    // it and the count is bumped once at the end. Each value used to reload
    // the count pointer, store, read-modify-write the count and advance the
    // base.
    RegisterHolder* top_holder = GetRegister();
    RegisterHolder* stack_pos_holder = GetRegister();
    const Register top = top_holder->GetRegister();
    move_mem_reg(OP_STACK, SP, top);
    move_mem_reg(OP_STACK_POS, SP, stack_pos_holder->GetRegister());
    {
      RegisterHolder* count_holder = GetRegister();
      move_mem_reg(0, stack_pos_holder->GetRegister(), count_holder->GetRegister());
      add_shifted_reg_reg(count_holder->GetRegister(), 3, top);
      ReleaseRegister(count_holder);
    }

    int32_t non_params;
    if(params < 0) {
      non_params = 0;
    }
    else {
      non_params = (int32_t)(working_stack.size() - params);
    }
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"Return: params=" << params << L", non-params=" << non_params << endl;
#endif

    int32_t i = 0;
    long disp = 0;
    for(deque<RegInstr*>::reverse_iterator iter = working_stack.rbegin(); iter != working_stack.rend(); ++iter) {
      // skip non-params... processed above
      RegInstr* left = (*iter);
      if(i < non_params) {
        i++;
      }
      else {
        switch(left->GetType()) {
        case IMM_INT:
          move_imm_mem((int64_t)left->GetOperand(), disp, top);
          disp += sizeof(size_t);
          break;

        case MEM_INT: {
            RegisterHolder* temp_holder = GetRegister();
            move_mem_reg((long)left->GetOperand(), SP, temp_holder->GetRegister());
            move_reg_mem(temp_holder->GetRegister(), disp, top);
            disp += sizeof(size_t);
            ReleaseRegister(temp_holder);
          }
          break;

        case REG_INT:
          move_reg_mem(left->GetRegister()->GetRegister(), disp, top);
          disp += sizeof(size_t);
          break;

        case IMM_FLOAT:
          move_imm_memf(left, disp, top);
          disp += sizeof(double);
          break;

        case MEM_FLOAT: {
            RegisterHolder* temp_holder = GetFpRegister();
            move_mem_freg((long)left->GetOperand(), SP, temp_holder->GetRegister());
            move_freg_mem(temp_holder->GetRegister(), disp, top);
            disp += sizeof(double);
            ReleaseFpRegister(temp_holder);
          }
          break;

        case REG_FLOAT:
          move_freg_mem(left->GetRegister()->GetRegister(), disp, top);
          disp += sizeof(double);
          break;
        }
      }
    }
    // the count, once
    if(disp > 0) {
      add_imm_mem(disp / (long)sizeof(size_t), 0, stack_pos_holder->GetRegister());
    }
    ReleaseRegister(stack_pos_holder);
    ReleaseRegister(top_holder);

    // clean up working stack
    if(params < 0) {
      params = (long)working_stack.size();
    }
    for(int32_t i = 0; i < params; ++i) {
      RegInstr* left = working_stack.front();
      working_stack.pop_front();

      // release register
      switch(left->GetType()) {
      case REG_INT:
        ReleaseRegister(left->GetRegister());
        break;

      case REG_FLOAT:
        ReleaseFpRegister(left->GetRegister());
        break;

      default:
        break;
      }

      // clean up
      delete left;
      left = nullptr;
    }
  }
}

RegInstr* JitArm64::ProcessIntFold(int64_t left_imm, int64_t right_imm, InstructionType type) {
  switch(type) {
  case AND_INT:
    // Bug fix: Use bitwise AND (&), not logical AND (&&)
    return new RegInstr(IMM_INT, left_imm & right_imm);

  case OR_INT:
    // Bug fix: Use bitwise OR (|), not logical OR (||)
    return new RegInstr(IMM_INT, left_imm | right_imm);

  // shared/int_ops.h: the interpreter's semantics, so a fold cannot differ
  case ADD_INT:
    return new RegInstr(IMM_INT, objeck_int::Add(left_imm, right_imm));

  case SUB_INT:
    return new RegInstr(IMM_INT, objeck_int::Sub(left_imm, right_imm));

  case MUL_INT:
    return new RegInstr(IMM_INT, objeck_int::Mul(left_imm, right_imm));

  case DIV_INT:
    if(right_imm == 0) return nullptr;
    return new RegInstr(IMM_INT, objeck_int::Div(left_imm, right_imm));

  case MOD_INT:
    if(right_imm == 0) return nullptr;
    return new RegInstr(IMM_INT, objeck_int::Mod(left_imm, right_imm));

  case SHL_INT:
    return new RegInstr(IMM_INT, objeck_int::Shl(left_imm, right_imm));

  case SHR_INT:
    return new RegInstr(IMM_INT, objeck_int::Sar(left_imm, right_imm));

  case BIT_AND_INT:
    return new RegInstr(IMM_INT, left_imm & right_imm);

  case BIT_OR_INT:
    return new RegInstr(IMM_INT, left_imm | right_imm);

  case BIT_XOR_INT:
    return new RegInstr(IMM_INT, left_imm ^ right_imm);

  case LES_INT:
    return new RegInstr(IMM_INT, left_imm < right_imm);

  case GTR_INT:
    return new RegInstr(IMM_INT, left_imm > right_imm);

  case EQL_INT:
    return new RegInstr(IMM_INT, left_imm == right_imm);

  case NEQL_INT:
    return new RegInstr(IMM_INT, left_imm != right_imm);

  case LES_EQL_INT:
    return new RegInstr(IMM_INT, left_imm <= right_imm);

  case GTR_EQL_INT:
    return new RegInstr(IMM_INT, left_imm >= right_imm);

  default:
    return nullptr;
  }
}

void JitArm64::ProcessIntCalculation(StackInstr* instruction) {
  RegInstr* left = working_stack.front();
  working_stack.pop_front();

  RegInstr* right = working_stack.front();
  working_stack.pop_front();

  switch(left->GetType()) {
    // intermidate
  case IMM_INT:
    switch(right->GetType()) {
    case IMM_INT: {
      RegInstr* folded = ProcessIntFold((int64_t)left->GetOperand(), (int64_t)right->GetOperand(), instruction->GetType());
      if(folded) {
        working_stack.push_front(folded);
      }
      else {
        // div by zero at compile time: emit both as registers, let runtime handle
        RegisterHolder* lh = GetRegister();
        move_imm_reg(left->GetOperand(), lh->GetRegister());
        RegisterHolder* rh = GetRegister();
        move_imm_reg(right->GetOperand(), rh->GetRegister());
        math_reg_reg(rh->GetRegister(), lh->GetRegister(), instruction->GetType());
        ReleaseRegister(rh);
        working_stack.push_front(new RegInstr(lh));
      }
    }
      break;

    case REG_INT: {
      RegisterHolder* imm_holder = GetRegister();
      move_imm_reg(left->GetOperand(), imm_holder->GetRegister());
      RegisterHolder* holder = right->GetRegister();

      math_reg_reg(holder->GetRegister(), imm_holder->GetRegister(), instruction->GetType());

      ReleaseRegister(holder);
      working_stack.push_front(new RegInstr(imm_holder));
    }
      break;

    case MEM_INT: {
      RegisterHolder* holder = GetRegister();
      move_mem_reg((long)right->GetOperand(), SP, holder->GetRegister());

      RegisterHolder* imm_holder = GetRegister();
      move_imm_reg(left->GetOperand(), imm_holder->GetRegister());

      math_reg_reg(holder->GetRegister(), imm_holder->GetRegister(), instruction->GetType());

      ReleaseRegister(holder);
      working_stack.push_front(new RegInstr(imm_holder));
    }
      break;

    default:
      // unexpected operand kind (e.g. a float fed to an integer compare by a
      // front-end type bug): fail the compile cleanly so the method falls
      // back to the interpreter instead of corrupting the stack model
      CompileFailed(L"an integer operation on an operand of an unexpected kind");
      break;
    }
    break;

    // register
  case REG_INT:
    switch(right->GetType()) {
    case IMM_INT: {
      RegisterHolder* holder = left->GetRegister();
      math_imm_reg((int64_t)right->GetOperand(), holder->GetRegister(), instruction->GetType());
      working_stack.push_front(new RegInstr(holder));
    }
      break;
    case REG_INT: {
      RegisterHolder* holder = right->GetRegister();
      math_reg_reg(holder->GetRegister(), left->GetRegister()->GetRegister(), instruction->GetType());
      working_stack.push_front(new RegInstr(left->GetRegister()));
      ReleaseRegister(holder);
    }
      break;
    case MEM_INT: {
      RegisterHolder* lhs = left->GetRegister();
      RegisterHolder* rhs = GetRegister();
      move_mem_reg((long)right->GetOperand(), SP, rhs->GetRegister());
      math_reg_reg(rhs->GetRegister(), lhs->GetRegister(), instruction->GetType());
      ReleaseRegister(rhs);
      working_stack.push_front(new RegInstr(lhs));
    }
      break;

    default:
      // unexpected operand kind (e.g. a float fed to an integer compare by a
      // front-end type bug): fail the compile cleanly so the method falls
      // back to the interpreter instead of corrupting the stack model
      CompileFailed(L"an integer operation on an operand of an unexpected kind");
      break;
    }
    break;

    // memory
  case MEM_INT:
    switch(right->GetType()) {
    case IMM_INT: {
      RegisterHolder* holder = GetRegister();
      move_mem_reg((long)left->GetOperand(), SP, holder->GetRegister());
      math_imm_reg((int64_t)right->GetOperand(), holder->GetRegister(), instruction->GetType());
      working_stack.push_front(new RegInstr(holder));
    }
      break;
    case REG_INT: {
      RegisterHolder* lhs = right->GetRegister();
      RegisterHolder* rhs = GetRegister();
      move_mem_reg((long)left->GetOperand(), SP, rhs->GetRegister());
      math_reg_reg(lhs->GetRegister(), rhs->GetRegister(), instruction->GetType());
      ReleaseRegister(lhs);
      working_stack.push_front(new RegInstr(rhs));
    }
      break;
    case MEM_INT: {
      RegisterHolder* holder = GetRegister();
      move_mem_reg((long)left->GetOperand(), SP, holder->GetRegister());
      math_mem_reg((long)right->GetOperand(), holder->GetRegister(), instruction->GetType());
      working_stack.push_front(new RegInstr(holder));
    }
      break;

    default:
      // unexpected operand kind (e.g. a float fed to an integer compare by a
      // front-end type bug): fail the compile cleanly so the method falls
      // back to the interpreter instead of corrupting the stack model
      CompileFailed(L"an integer operation on an operand of an unexpected kind");
      break;
    }
    break;

  default:
    CompileFailed(L"an integer operation on an operand of an unexpected kind");
    break;
  }

  delete left;
  left = nullptr;

  delete right;
  right = nullptr;
}

 void JitArm64::ProcessFloatCalculation(StackInstr* instruction) {
  RegInstr* left = working_stack.front();
  working_stack.pop_front();

  RegInstr* right = working_stack.front();
  working_stack.pop_front();

  InstructionType type = instruction->GetType();
  switch(left->GetType()) {
    // intermidate
  case IMM_FLOAT:
    switch(right->GetType()) {
    case IMM_FLOAT: {
      RegisterHolder* left_holder = GetFpRegister();
      move_imm_freg(left, left_holder->GetRegister());

      RegisterHolder* right_holder = GetFpRegister();
      move_imm_freg(right, right_holder->GetRegister());

      math_freg_freg(right_holder->GetRegister(), left_holder, instruction->GetType());
      ReleaseFpRegister(right_holder);
      working_stack.push_front(new RegInstr(left_holder));
    }
      break;

    case REG_FLOAT: {
      RegisterHolder* imm_holder = GetFpRegister();
      move_imm_freg(left, imm_holder->GetRegister());

      math_freg_freg(right->GetRegister()->GetRegister(), imm_holder, type);
      ReleaseFpRegister(right->GetRegister());
      working_stack.push_front(new RegInstr(imm_holder));
    }
      break;

    case MEM_FLOAT:
    case MEM_INT: {
      RegisterHolder* holder = GetFpRegister();
      move_mem_freg((long)right->GetOperand(), SP, holder->GetRegister());

      RegisterHolder* imm_holder = GetFpRegister();
      move_imm_freg(left, imm_holder->GetRegister());

      math_freg_freg(holder->GetRegister(), imm_holder, type);
      ReleaseFpRegister(holder);
      working_stack.push_front(new RegInstr(imm_holder));
    }
      break;

    default:
      // unexpected operand kind (e.g. a float fed to an integer compare by a
      // front-end type bug): fail the compile cleanly so the method falls
      // back to the interpreter instead of corrupting the stack model
      CompileFailed(L"a float operation on an operand of an unexpected kind");
      break;
    }
    break;

    // register
  case REG_FLOAT:
    switch(right->GetType()) {
    case IMM_FLOAT: {
      RegisterHolder* left_holder = left->GetRegister();
      RegisterHolder* right_holder = GetFpRegister();
      move_imm_freg(right, right_holder->GetRegister());

      math_freg_freg(right_holder->GetRegister(), left_holder, instruction->GetType());
      ReleaseFpRegister(right_holder);
      working_stack.push_front(new RegInstr(left_holder));
    }
      break;

    case REG_FLOAT: {
      RegisterHolder* holder = right->GetRegister();
      RegisterHolder* temp = left->GetRegister();
      math_freg_freg(holder->GetRegister(), temp, instruction->GetType());
      working_stack.push_front(new RegInstr(temp));
      ReleaseFpRegister(holder);
    }
      break;

    case MEM_FLOAT:
    case MEM_INT: {
      RegisterHolder* holder = left->GetRegister();
      math_mem_freg((long)right->GetOperand(), holder, instruction->GetType());
      working_stack.push_front(new RegInstr(holder));
    }
      break;

    default:
      // unexpected operand kind (e.g. a float fed to an integer compare by a
      // front-end type bug): fail the compile cleanly so the method falls
      // back to the interpreter instead of corrupting the stack model
      CompileFailed(L"a float operation on an operand of an unexpected kind");
      break;
    }
    break;

    // memory
  case MEM_FLOAT:
    switch(right->GetType()) {
    case IMM_FLOAT: {
      RegisterHolder* holder = GetFpRegister();
      move_mem_freg((long)left->GetOperand(), SP, holder->GetRegister());

      RegisterHolder* imm_holder = GetFpRegister();
      move_imm_freg(right, imm_holder->GetRegister());
      math_freg_freg(imm_holder->GetRegister(), holder, type);
      ReleaseFpRegister(imm_holder);
      working_stack.push_front(new RegInstr(holder));
    }
      break;

    case REG_FLOAT: {
      RegisterHolder* holder = right->GetRegister();
      RegisterHolder* right_holder = GetFpRegister();
      move_mem_freg((long)left->GetOperand(), SP, right_holder->GetRegister());
      math_freg_freg(holder->GetRegister(), right_holder, instruction->GetType());
      ReleaseFpRegister(holder);
      working_stack.push_front(new RegInstr(right_holder));
    }
      break;

    case MEM_FLOAT:
    case MEM_INT: {
      RegisterHolder* left_holder = GetFpRegister();
      move_mem_freg((long)left->GetOperand(), SP, left_holder->GetRegister());

      RegisterHolder* right_holder = GetFpRegister();
      move_mem_freg((long)right->GetOperand(), SP, right_holder->GetRegister());
      math_freg_freg(right_holder->GetRegister(), left_holder, instruction->GetType());
      ReleaseFpRegister(right_holder);
      working_stack.push_front(new RegInstr(left_holder));
    }
      break;

    default:
      // unexpected operand kind (e.g. a float fed to an integer compare by a
      // front-end type bug): fail the compile cleanly so the method falls
      // back to the interpreter instead of corrupting the stack model
      CompileFailed(L"a float operation on an operand of an unexpected kind");
      break;
    }
    break;

  default:
    CompileFailed(L"a float operation on an operand of an unexpected kind");
    break;
  }

  delete left;
  left = nullptr;

  delete right;
  right = nullptr;
}

//
// -------- Start: Port to A64 encoding --------
//

void JitArm64::move_sp_reg(Register dest) {
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"  " << (++instr_count) << L": [sub " << GetRegisterName(dest)<< L", sp, #0]" << std::endl;
#endif

  uint32_t op_code = 0xD10003E0;
  op_code |= dest;
  AddMachineCode(op_code);
}

void JitArm64::move_reg_reg(Register src, Register dest) {
  if(src != dest) {
#ifdef _DEBUG_JIT_JIT
    assert(src != SP);
    std::wcout << L"  " << (++instr_count) << L": [mov " << GetRegisterName(dest)
    << L", " << GetRegisterName(src) << L"]" << std::endl;
#endif

    uint32_t op_code = 0xAA0003E0;

    op_code |= dest;

    const uint32_t op_offset = src << 16;
    op_code |= op_offset;

    // encode
    AddMachineCode(op_code);
  }
}

// Shared load/store emitter with a SIGNED byte displacement. Centralizes the
// sign handling that each per-encoder abs() used to get wrong: a non-negative
// offset uses the scaled unsigned-immediate LDR/STR (imm12 = offset/scale, the
// historical encoding -- byte-identical); a negative offset uses the unscaled
// signed LDUR/STUR form (the same opcode with bit 24 cleared and a signed 9-bit
// byte displacement in [20:12]) because the scaled imm12 cannot represent it.
// base = Rn (address reg), data = Rt (value reg), scale = access width (8/4/2/1).
void JitArm64::emit_ldst_imm(uint32_t scaled_op, long scale, long offset, Register base, Register data) {
  uint32_t op_code = scaled_op | ((uint32_t)base << 5) | (uint32_t)data;
  if(offset < 0) {
    assert(offset >= -256);
    op_code &= ~0x01000000u;                           // scaled LDR/STR -> unscaled LDUR/STUR
    op_code |= ((uint32_t)(offset & 0x1FF)) << 12;     // simm9 (signed byte offset)
  }
  else {
    op_code |= static_cast<uint32_t>((size_t)offset / (size_t)scale) << 10;  // imm12 (scaled)
  }
  AddMachineCode(op_code);
}

void JitArm64::move_reg_mem(Register src, long offset, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [str " << GetRegisterName(src) << L", (" << GetRegisterName(dest) << L", #" << offset << L")]" << std::endl;
#endif
  emit_ldst_imm(0xF9000000, sizeof(size_t), offset, dest, src);
}

void JitArm64::move_reg_mem32(Register src, long offset, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [str.w " << GetRegisterName(src) << L", (" << GetRegisterName(dest) << L", #" << offset << L")]" << std::endl;
#endif
  emit_ldst_imm(0xB9000000, 4, offset, dest, src);
}

void JitArm64::move_reg_mem16(Register src, long offset, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [str.w " << GetRegisterName(src) << L", (" << GetRegisterName(dest) << L", #" << offset << L")]" << std::endl;
#endif
  emit_ldst_imm(0x79000000, 2, offset, dest, src);
}


void JitArm64::move_mem_reg(long offset, Register src, Register dest) {
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"  " << (++instr_count) << L": [ldr " << GetRegisterName(dest) << L", (" << GetRegisterName(src) << L", #" << offset << L")]" << std::endl;
#endif
  emit_ldst_imm(0xF9400000, sizeof(size_t), offset, src, dest);
}

void JitArm64::move_mem32_reg(long offset, Register src, Register dest) {
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"  " << (++instr_count) << L": [ldr.w " << GetRegisterName(dest) << L", (" << GetRegisterName(src) << L", #" << offset << L")]" << std::endl;
#endif
  emit_ldst_imm(0xB9400000, 4, offset, src, dest);
}

// TODO: 64-bits all around?
#ifdef _WIN64
void JitArm64::move_imm_reg(int64_t imm, Register reg) {
#else
void JitArm64::move_imm_reg(long imm, Register reg) {
#endif
  // Optimization: Use MOV from zero register for zero (XZR/WZR)
  // This is encoded as ORR Xd, XZR, XZR which is often faster
  if(imm == 0) {
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"  " << (++instr_count) << L": [mov " << GetRegisterName(reg) << L", xzr]" << std::endl;
#endif
    // MOV Xd, XZR (encoded as ORR Xd, XZR, XZR)
    // Opcode: 0xAA1F03E0 | (dest)
    uint32_t op_code = 0xAA1F03E0;
    op_code |= reg;
    AddMachineCode(op_code);
  }
  else if(imm >= -4096 && imm < 0) {
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"  " << (++instr_count) << L": [mvn " << GetRegisterName(reg) << L", #" << imm << L"]" << std::endl;
#endif
    uint32_t op_code = 0x92800000;

    op_code |= (abs(imm) - 1) << 5;
    op_code |= reg;

    AddMachineCode(op_code);
  }
  else if(imm >= 0 && imm <= 4095) {
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"  " << (++instr_count) << L": [mov " << GetRegisterName(reg) << L", #" << imm << L"]" << std::endl;
#endif
    uint32_t op_code = 0xd2800000;

    op_code |= abs(imm) << 5;
    op_code |= reg;

    AddMachineCode(op_code);
  }
  else {
    // Optimization: Try to synthesize with MOVZ/MOVK for values with 1-2 non-zero 16-bit chunks
    // This is faster than constant pool access (avoids memory load)
    uint64_t val = (uint64_t)imm;
    int non_zero_chunks = 0;
    int chunk_positions[4];

    // Count non-zero 16-bit chunks
    for(int i = 0; i < 4; i++) {
      uint16_t chunk = (val >> (i * 16)) & 0xFFFF;
      if(chunk != 0) {
        chunk_positions[non_zero_chunks++] = i;
      }
    }

    // Use MOVZ/MOVK synthesis for 1-2 non-zero chunks (more efficient than constant pool)
    if(non_zero_chunks > 0 && non_zero_chunks <= 2) {
      // First instruction: MOVZ with first non-zero chunk
      int pos = chunk_positions[0];
      uint16_t chunk = (val >> (pos * 16)) & 0xFFFF;

      uint32_t op_code = 0xd2800000;  // MOVZ
      op_code |= ((uint32_t)pos << 21);  // shift amount
      op_code |= ((uint32_t)chunk << 5); // immediate value
      op_code |= reg;
      AddMachineCode(op_code);

      // Second instruction: MOVK for second chunk if present
      if(non_zero_chunks == 2) {
        pos = chunk_positions[1];
        chunk = (val >> (pos * 16)) & 0xFFFF;

        op_code = 0xf2800000;  // MOVK (keep other bits)
        op_code |= ((uint32_t)pos << 21);
        op_code |= ((uint32_t)chunk << 5);
        op_code |= reg;
        AddMachineCode(op_code);
      }
    }
    else {
      // Fall back to constant pool for complex values (3-4 non-zero chunks)
      move_mem_reg(INT_CONSTS, SP, X9);
      move_mem_reg(0, X9, reg);
      const_int_pool.insert(pair<size_t, size_t>(imm, code_index - 1));
    }
  }
}

void JitArm64::move_imm_reg32(int32_t imm, Register reg) {
  move_imm_reg(imm, reg);
}

void JitArm64::add_reg_reg(Register src, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [add " << GetRegisterName(dest)
  << L", " << GetRegisterName(src) << L", " << GetRegisterName(dest) << L"]" << std::endl;
#endif
  uint32_t op_code = 0x8B000000;

  // rn <- src
  uint32_t op_src = src << 16;
  op_code |= op_src;

  // rm=rd <- dest
  uint32_t op_dest = dest << 5;
  op_code |= op_dest;

  op_dest = dest;
  op_code |= op_dest;

  AddMachineCode(op_code);
}

void JitArm64::add_imm_reg(int64_t imm, Register reg) {
  // The minimum Int has no positive counterpart (-imm is INT64_MIN again), so negating it into the
  // other helper bounced the two between each other forever. It goes through a register below.
  if(imm < 0 && imm != (-9223372036854775807LL - 1)) {
    sub_imm_reg(-imm, reg);
  }
  else if(imm >= 0 && imm <= 4095) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [add " << GetRegisterName(reg) << L", "
        << GetRegisterName(reg)  << L", #" << imm << L"]" << std::endl;
#endif
    uint32_t op_code = 0x91000000;

    uint32_t op_src = reg << 5;
    op_code |= op_src;

    uint32_t op_dest = reg;
    op_code |= op_dest;

    uint32_t op_imm = static_cast<uint32_t>(imm) << 10;
    op_code |= op_imm;

    // encode
    AddMachineCode(op_code);
  }
  else {
    RegisterHolder* imm_holder = GetRegister();
    move_imm_reg(imm, imm_holder->GetRegister());
    add_reg_reg(imm_holder->GetRegister(), reg);
    ReleaseRegister(imm_holder);
  }
}

void JitArm64::add_mem_reg(long offset, Register src, Register dest) {
  RegisterHolder* mem_holder = GetRegister();
  move_mem_reg(offset, src, mem_holder->GetRegister());
  add_reg_reg(mem_holder->GetRegister(), dest);
  ReleaseRegister(mem_holder);
}

void JitArm64::inc_mem(long offset, Register dest) {
  add_imm_mem(1, offset, dest);
}

void JitArm64::add_imm_mem(int64_t imm, long offset, Register dest) {
  RegisterHolder* mem_holder = GetRegister();
  move_mem_reg(offset, dest, mem_holder->GetRegister());
  add_imm_reg(imm, mem_holder->GetRegister());
  move_reg_mem(mem_holder->GetRegister(), offset, dest);
  ReleaseRegister(mem_holder);
}

void JitArm64::sub_reg_reg(Register src, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [subs " << GetRegisterName(dest) << L", "
  << GetRegisterName(src) << L", " << GetRegisterName(dest) << L"]" << std::endl;
#endif
  uint32_t op_code = 0xEB000000;

  uint32_t op_src = src << 16;
  op_code |= op_src;

  uint32_t op_dest = dest << 5;
  op_code |= op_dest;

  op_dest = dest;
  op_code |= op_dest;

  AddMachineCode(op_code);
}

void JitArm64::sub_mem_reg(long offset, Register src, Register dest) {
  RegisterHolder* mem_holder = GetRegister();
  move_mem_reg(offset, src, mem_holder->GetRegister());
  sub_reg_reg(mem_holder->GetRegister(), dest);
  ReleaseRegister(mem_holder);
}

void JitArm64::sub_imm_reg(int64_t imm, Register reg) {
  // see add_imm_reg: the minimum Int cannot be negated, it is loaded into a register instead
  if(imm < 0 && imm != (-9223372036854775807LL - 1)) {
    add_imm_reg(-imm, reg);
  }
  else if(imm >= 0 && imm <= 4095) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [sub " << GetRegisterName(reg) << L", " << GetRegisterName(reg)  << L", #" << imm << L"]" << std::endl;
#endif

    uint32_t op_code = 0xF1000000;

    uint32_t op_src = reg << 5;
    op_code |= op_src;

    uint32_t op_dest = reg;
    op_code |= op_dest;

    op_code |= imm << 10;

    // encode
    AddMachineCode(op_code);
  }
  else {
    RegisterHolder* imm_holder = GetRegister();
    move_imm_reg(imm, imm_holder->GetRegister());
    sub_reg_reg(imm_holder->GetRegister(), reg);
    ReleaseRegister(imm_holder);
  }
}

void JitArm64::sub_imm_mem(int64_t imm, long offset, Register dest) {
  RegisterHolder* mem_holder = GetRegister();
  move_mem_reg(offset, dest, mem_holder->GetRegister());
  sub_imm_reg(imm, mem_holder->GetRegister());
  move_reg_mem(mem_holder->GetRegister(), offset, dest);
  ReleaseRegister(mem_holder);
}

void JitArm64::dec_mem(long offset, Register dest) {
  sub_imm_mem(1, offset, dest);
}

void JitArm64::dec_reg(Register dest) {
  sub_imm_reg(1, dest);
}

void JitArm64::mul_imm_reg(int64_t imm, Register reg) {
  // Optimization: Replace multiply by power-of-2 with left shift
  // Example: x * 8 becomes x << 3 (faster, no register allocation needed)
  if(imm > 0 && (imm & (imm - 1)) == 0) {
    // imm is a power of 2, calculate shift amount
    int shift = 0;
    int64_t temp = imm;
    while(temp > 1) {
      temp >>= 1;
      shift++;
    }
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"  " << (++instr_count) << L": [lsl " << GetRegisterName(reg)
          << L", " << GetRegisterName(reg) << L", #" << shift
          << L"] (optimized from mul #" << imm << L")" << std::endl;
#endif
    shl_imm_reg(shift, reg);
  }
  // NEW: Multiply by 3 using ADD with LSL #1 (x*3 = x + x*2)
  else if(imm == 3) {
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"  " << (++instr_count) << L": [add "
          << GetRegisterName(reg) << L", " << GetRegisterName(reg)
          << L", " << GetRegisterName(reg) << L", lsl #1] (optimized mul #3)" << std::endl;
#endif
    // ADD Xd, Xn, Xm, LSL #1
    uint32_t op_code = 0x8B000000;
    op_code |= (1 << 10);   // LSL #1
    op_code |= (reg << 16); // Xm (shifted)
    op_code |= (reg << 5);  // Xn (base)
    op_code |= reg;         // Xd (dest)
    AddMachineCode(op_code);
  }
  // Multiply by 5 using ADD with LSL #2 (x*5 = x + x*4)
  else if(imm == 5) {
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"  " << (++instr_count) << L": [add "
          << GetRegisterName(reg) << L", " << GetRegisterName(reg)
          << L", " << GetRegisterName(reg) << L", lsl #2] (optimized mul #5)" << std::endl;
#endif
    uint32_t op_code = 0x8B000000;
    op_code |= (2 << 10);   // LSL #2
    op_code |= (reg << 16);
    op_code |= (reg << 5);
    op_code |= reg;
    AddMachineCode(op_code);
  }
  // Multiply by 9 using ADD with LSL #3 (x*9 = x + x*8)
  else if(imm == 9) {
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"  " << (++instr_count) << L": [add "
          << GetRegisterName(reg) << L", " << GetRegisterName(reg)
          << L", " << GetRegisterName(reg) << L", lsl #3] (optimized mul #9)" << std::endl;
#endif
    uint32_t op_code = 0x8B000000;
    op_code |= (3 << 10);   // LSL #3
    op_code |= (reg << 16);
    op_code |= (reg << 5);
    op_code |= reg;
    AddMachineCode(op_code);
  }
  // Multiply by 7: x*7 = x*8 - x (requires temp register)
  else if(imm == 7) {
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"  " << (++instr_count) << L": [lsl #3, sub] (optimized mul #7)" << std::endl;
#endif
    RegisterHolder* temp_holder = GetRegister();
    if(temp_holder) {
      move_reg_reg(reg, temp_holder->GetRegister());
      shl_imm_reg(3, reg);
      sub_reg_reg(temp_holder->GetRegister(), reg);
      ReleaseRegister(temp_holder);
    }
    else {
      goto use_mul;
    }
  }
  // Multiply by 6: x*6 = x*2 + x*4 (shift then add with shift)
  else if(imm == 6) {
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"  " << (++instr_count) << L": [lsl #1, add lsl #2] (optimized mul #6)" << std::endl;
#endif
    RegisterHolder* temp_holder = GetRegister();
    if(temp_holder) {
      move_reg_reg(reg, temp_holder->GetRegister());
      shl_imm_reg(1, reg);  // x*2
      // ADD with LSL #2: adds temp*4 (x*4) to reg (x*2) = x*6
      uint32_t op_code = 0x8B000000;
      op_code |= (2 << 10);
      op_code |= (temp_holder->GetRegister() << 16);
      op_code |= (reg << 5);
      op_code |= reg;
      AddMachineCode(op_code);
      ReleaseRegister(temp_holder);
    }
    else {
      goto use_mul;
    }
  }
  // Multiply by 10: x*10 = x*2 + x*8
  else if(imm == 10) {
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"  " << (++instr_count) << L": [lsl #1, add lsl #2] (optimized mul #10)" << std::endl;
#endif
    RegisterHolder* temp_holder = GetRegister();
    if(temp_holder) {
      move_reg_reg(reg, temp_holder->GetRegister());
      shl_imm_reg(1, reg);  // x*2
      // ADD with LSL #2: adds temp*4 (x*8) to reg (x*2)
      uint32_t op_code = 0x8B000000;
      op_code |= (3 << 10);  // LSL #3 would give x*8 from original
      op_code |= (temp_holder->GetRegister() << 16);
      op_code |= (reg << 5);
      op_code |= reg;
      AddMachineCode(op_code);
      ReleaseRegister(temp_holder);
    }
    else {
      goto use_mul;
    }
  }
  else {
use_mul:
    // Use regular multiply for other values
    RegisterHolder* src_holder = GetRegister();
    move_imm_reg(imm, src_holder->GetRegister());
    mul_reg_reg(src_holder->GetRegister(), reg);
    ReleaseRegister(src_holder);
  }
}

void JitArm64::mul_mem_reg(long offset, Register src, Register dest) {
  RegisterHolder* src_holder = GetRegister();
  move_mem_reg(offset, src, src_holder->GetRegister());
  mul_reg_reg(src_holder->GetRegister(), dest);
  ReleaseRegister(src_holder);
}

void JitArm64::mul_reg_reg(Register src, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [mul " << GetRegisterName(dest) << L", " << GetRegisterName(src) << L", " << GetRegisterName(dest) << L"]" << std::endl;
#endif
  uint32_t op_code = 0x9B007C00;

  // rn <- src
  uint32_t op_src = src << 16;
  op_code |= op_src;

  // rm=rd <- dest
  uint32_t op_dest = dest << 5;
  op_code |= op_dest;

  op_dest = dest;
  op_code |= op_dest;

  AddMachineCode(op_code);
}

// add dest, dest, src, lsl #shift
void JitArm64::add_shifted_reg_reg(Register src, int shift, Register dest) {
  uint32_t op_code = 0x8B000000;                 // ADD (shifted register), LSL
  op_code |= ((uint32_t)src & 0x1F) << 16;
  op_code |= ((uint32_t)shift & 0x3F) << 10;
  op_code |= ((uint32_t)dest & 0x1F) << 5;
  op_code |= (uint32_t)dest & 0x1F;
  AddMachineCode(op_code);
#ifdef _DEBUG_JIT
  std::wcout << L"  " << (++instr_count) << L": [add " << GetRegisterName(dest) << L", " << GetRegisterName(dest)
        << L", " << GetRegisterName(src) << L", lsl #" << shift << L"]" << std::endl;
#endif
}

// add dest, dest, src, lsr #shift
void JitArm64::add_lsr_reg_reg(Register src, int shift, Register dest) {
  uint32_t op_code = 0x8B400000;                 // ADD (shifted register), LSR
  op_code |= ((uint32_t)src & 0x1F) << 16;
  op_code |= ((uint32_t)shift & 0x3F) << 10;
  op_code |= ((uint32_t)dest & 0x1F) << 5;
  op_code |= (uint32_t)dest & 0x1F;
  AddMachineCode(op_code);
#ifdef _DEBUG_JIT
  std::wcout << L"  " << (++instr_count) << L": [add " << GetRegisterName(dest) << L", " << GetRegisterName(dest)
        << L", " << GetRegisterName(src) << L", lsr #" << shift << L"]" << std::endl;
#endif
}

// dest = high 64 bits of (a * b)
void JitArm64::smulh_reg_reg_reg(Register a, Register b, Register dest) {
  uint32_t op_code = 0x9B407C00;                 // SMULH
  op_code |= ((uint32_t)b & 0x1F) << 16;
  op_code |= ((uint32_t)a & 0x1F) << 5;
  op_code |= (uint32_t)dest & 0x1F;
  AddMachineCode(op_code);
#ifdef _DEBUG_JIT
  std::wcout << L"  " << (++instr_count) << L": [smulh " << GetRegisterName(dest) << L", " << GetRegisterName(a)
        << L", " << GetRegisterName(b) << L"]" << std::endl;
#endif
}

// dest = minuend - a * b
void JitArm64::msub_reg_reg_reg(Register a, Register b, Register minuend, Register dest) {
  uint32_t op_code = 0x9B008000;                 // MSUB
  op_code |= ((uint32_t)b & 0x1F) << 16;
  op_code |= ((uint32_t)minuend & 0x1F) << 10;
  op_code |= ((uint32_t)a & 0x1F) << 5;
  op_code |= (uint32_t)dest & 0x1F;
  AddMachineCode(op_code);
#ifdef _DEBUG_JIT
  std::wcout << L"  " << (++instr_count) << L": [msub " << GetRegisterName(dest) << L", " << GetRegisterName(a)
        << L", " << GetRegisterName(b) << L", " << GetRegisterName(minuend) << L"]" << std::endl;
#endif
}

// n / d or n % d for a constant d (|d| >= 2) without sdiv: see MagicSigned64.
// smulh gives the high half directly, so unlike AMD64 nothing implicit is clobbered.
void JitArm64::EmitMagicDivision(int64_t d, Register dest, bool is_mod) {
  int64_t magic;
  int shift;
  MagicSigned64(d, magic, shift);

  RegisterHolder* m = GetRegister();
  move_imm_reg(magic, m->GetRegister());
  RegisterHolder* q = GetRegister();
  smulh_reg_reg_reg(dest, m->GetRegister(), q->GetRegister());   // q = high64(n * magic)
  if(d > 0 && magic < 0) {
    add_reg_reg(dest, q->GetRegister());                           // q += n
  }
  else if(d < 0 && magic > 0) {
    sub_reg_reg(dest, q->GetRegister());                           // q -= n
  }
  if(shift > 0) {
    shr_imm_reg(shift, q->GetRegister());                          // SBFM: arithmetic shift right
  }
  add_lsr_reg_reg(q->GetRegister(), 63, q->GetRegister());         // q += (q >>> 63)
  if(is_mod) {
    move_imm_reg(d, m->GetRegister());
    msub_reg_reg_reg(q->GetRegister(), m->GetRegister(), dest, dest);   // dest = n - q * d
  }
  else {
    move_reg_reg(q->GetRegister(), dest);
  }
  ReleaseRegister(q);
  ReleaseRegister(m);
}

void JitArm64::div_imm_reg(int64_t imm, Register reg, bool is_mod) {
  // 1 and -1 stay on sdiv (so INT64_MIN / -1 matches the interpreter); 0 so
  // the runtime check fires; everything else is a multiply by a magic number
  if(imm != 0 && imm != 1 && imm != -1) {
    EmitMagicDivision(imm, reg, is_mod);
    return;
  }
  RegisterHolder* src_holder = GetRegister();
  move_imm_reg(imm, src_holder->GetRegister());
  div_reg_reg(src_holder->GetRegister(), reg, is_mod, imm != 0);
  ReleaseRegister(src_holder);
}

void JitArm64::div_mem_reg(long offset, Register src, Register dest, bool is_mod) {
  RegisterHolder* src_holder = GetRegister();
  move_mem_reg(offset, src, src_holder->GetRegister());
  div_reg_reg(src_holder->GetRegister(), dest, is_mod);
  ReleaseRegister(src_holder);
}

void JitArm64::div_reg_reg(Register src, Register dest, bool is_mod, bool src_nonzero) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [sdiv " << GetRegisterName(dest) << L", " << GetRegisterName(src) << L", " << GetRegisterName(dest) << L"]" << std::endl;
#endif

  // an immediate divisor is known non-zero at compile time; no runtime check
  if(!src_nonzero) {
    CheckIntDivideByZero(src);
  }

  uint32_t op_code = 0x9AC00C00;

  // rn <- src
  uint32_t op_src = src << 16;
  op_code |= op_src;

  // rm=rd <- dest
  uint32_t op_dest = dest << 5;
  op_code |= op_dest;

  if(is_mod) {
    RegisterHolder* holder = GetRegister();

    op_code |= holder->GetRegister();
    AddMachineCode(op_code);
    mul_reg_reg(src, holder->GetRegister());
    sub_reg_reg(holder->GetRegister(), dest);

    ReleaseRegister(holder);
  }
  else {
    op_dest = dest;
    op_code |= op_dest;
    AddMachineCode(op_code);
  }
}

void JitArm64::shl_imm_reg(int64_t value, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [lsl " << GetRegisterName(dest) << L", " << GetRegisterName(dest) << L", #" << value << L"]" << std::endl;
#endif

  uint32_t op_code = 0xD3400000;

  uint32_t op_dest = dest << 5;
  op_code |= op_dest;

  uint32_t op_src = dest;
  op_code |= op_src;

  // lsl #n is UBFM immr=(64-n)%64, imms=63-n. The count is taken modulo 64
  // like every other shift (S2): abs() turned `x << -1` into `x << 1`, and an
  // unmasked immr of 64 spilled into the opcode's N bit.
  const uint32_t shift = (uint32_t)(value & 63);
  const uint32_t imms = 63 - shift;
  op_code |= imms << 10;

  const uint32_t immr = (64 - shift) & 63;
  op_code |= immr << 16;

  // encode
  AddMachineCode(op_code);
}

void JitArm64::shl_mem_reg(long offset, Register src, Register dest)
{
  RegisterHolder* mem_holder = GetRegister();
  move_mem_reg(offset, src, mem_holder->GetRegister());
  shl_reg_reg(mem_holder->GetRegister(), dest);
  ReleaseRegister(mem_holder);
}

void JitArm64::shl_reg_reg(Register src, Register dest)
{
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [lsl " << GetRegisterName(dest) << L", " << GetRegisterName(src) << L", " << GetRegisterName(dest) << L"]" << std::endl;
#endif
  uint32_t op_code = 0x9AC02000;

  // rn <- src
  uint32_t op_src = src << 16;
  op_code |= op_src;

  // rm=rd <- dest
  uint32_t op_dest = dest << 5;
  op_code |= op_dest;

  op_dest = dest;
  op_code |= op_dest;

  AddMachineCode(op_code);
}

void JitArm64::shr_imm_reg(int64_t value, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [asr $" << value << L", %" << GetRegisterName(dest) << L"]" << std::endl;
#endif
  uint32_t op_code = 0x9340FC00;

  uint32_t op_dest = dest << 5;
  op_code |= op_dest;

  uint32_t op_src = dest;
  op_code |= op_src;

  // asr #n is SBFM immr=n, imms=63; the count is taken modulo 64 (S2): abs()
  // turned `x >> -1` into `x >> 1`, and a count past 63 overwrote opcode bits
  op_code |= (uint32_t)(value & 63) << 16;

  AddMachineCode(op_code);
}

void JitArm64::shr_mem_reg(long offset, Register src, Register dest)
{
  RegisterHolder* mem_holder = GetRegister();
  move_mem_reg(offset, src, mem_holder->GetRegister());
  shr_reg_reg(mem_holder->GetRegister(), dest);
  ReleaseRegister(mem_holder);
}

void JitArm64::shr_reg_reg(Register src, Register dest)
{
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [asr " << GetRegisterName(dest) << L", " << GetRegisterName(src) << L"]" << std::endl;
#endif
  uint32_t op_code = 0x9AC02800;

  // rn <- src
  uint32_t op_src = src << 16;
  op_code |= op_src;

  // rm=rd <- dest
  uint32_t op_dest = dest << 5;
  op_code |= op_dest;

  op_dest = dest;
  op_code |= op_dest;

  AddMachineCode(op_code);
}

// --- function calls ---
void JitArm64::call_reg(Register reg) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [blr %" << GetRegisterName(reg) << L"]" << std::endl;
#endif

  move_reg_mem(LR, TMP_LR, SP);

  uint32_t op_code = 0xD63F0000;
  op_code |= reg << 5;
  AddMachineCode(op_code);

  move_mem_reg(TMP_LR, SP, LR);
}

void JitArm64::and_reg_reg(Register src, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [and " << GetRegisterName(dest)
        << L", " << GetRegisterName(src) << L", " << GetRegisterName(dest) << L"]" << std::endl;
#endif
  uint32_t op_code = 0x8A000000;

  // rn <- src
  uint32_t op_src = src << 16;
  op_code |= op_src;

  // rm=rd <- dest
  uint32_t op_dest = dest << 5;
  op_code |= op_dest;

  op_dest = dest;
  op_code |= op_dest;

  AddMachineCode(op_code);
}

void JitArm64::and_imm_reg(int64_t imm, Register reg) {
  RegisterHolder* src_holder = GetRegister();
  move_imm_reg(imm, src_holder->GetRegister());
  and_reg_reg(src_holder->GetRegister(), reg);
  ReleaseRegister(src_holder);
}

void JitArm64::and_mem_reg(long offset, Register src, Register dest) {
  RegisterHolder* mem_holder = GetRegister();
  move_mem_reg(offset, src, mem_holder->GetRegister());
  and_reg_reg(mem_holder->GetRegister(), dest);
  ReleaseRegister(mem_holder);
}

void JitArm64::not_reg(Register reg) {
#ifdef _DEBUG_JIT
  std::wcout << L"  " << (++instr_count) << L": [not " << GetRegisterName(reg) << L"]" << std::endl;
#endif
  uint32_t op_code = 0xAA2003E0;

  // rn <- src
  uint32_t op_src = reg << 16;
  op_code |= op_src;

  // rm=rd <- dest
  uint32_t op_dest = reg << 5;
  op_code |= op_dest;

  op_dest = reg;
  op_code |= op_dest;

  AddMachineCode(op_code);
}

void JitArm64::or_reg_reg(Register src, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [orr " << GetRegisterName(dest)
        << L", " << GetRegisterName(src) << L", " << GetRegisterName(dest) << L"]" << std::endl;
#endif
  uint32_t op_code = 0xAA000000;

  // rn <- src
  uint32_t op_src = src << 16;
  op_code |= op_src;

  // rm=rd <- dest
  uint32_t op_dest = dest << 5;
  op_code |= op_dest;

  op_dest = dest;
  op_code |= op_dest;

  AddMachineCode(op_code);
}

void JitArm64::or_imm_reg(int64_t imm, Register reg) {
  RegisterHolder* src_holder = GetRegister();
  move_imm_reg(imm, src_holder->GetRegister());
  or_reg_reg(src_holder->GetRegister(), reg);
  ReleaseRegister(src_holder);
}

void JitArm64::or_mem_reg(long offset, Register src, Register dest) {
  RegisterHolder* src_holder = GetRegister();
  move_mem_reg(offset, src, src_holder->GetRegister());
  or_reg_reg(src_holder->GetRegister(), dest);
  ReleaseRegister(src_holder);
}

void JitArm64::xor_reg_reg(Register src, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [eor " << GetRegisterName(dest)
        << L", " << GetRegisterName(src) << L", " << GetRegisterName(dest) << L"]" << std::endl;
#endif
  uint32_t op_code = 0xCA000000;
  uint32_t op_src = src << 16;
  op_code |= op_src;

  // rm=rd <- dest
  uint32_t op_dest = dest << 5;
  op_code |= op_dest;

  // rm <- dest
  op_dest = dest;
  op_code |= op_dest;

  AddMachineCode(op_code);
}

void JitArm64::xor_imm_reg(int64_t imm, Register reg) {
  RegisterHolder* src_holder = GetRegister();
  move_imm_reg(imm, src_holder->GetRegister());
  xor_reg_reg(src_holder->GetRegister(), reg);
  ReleaseRegister(src_holder);
}

void JitArm64::xor_mem_reg(long offset, Register src, Register dest) {
  RegisterHolder* src_holder = GetRegister();
  move_mem_reg(offset, src, src_holder->GetRegister());
  xor_reg_reg(src_holder->GetRegister(), dest);
  ReleaseRegister(src_holder);
}

void JitArm64::cmp_imm_reg(int64_t imm, Register reg) {
  // Track if this is a zero comparison for CBZ/CBNZ optimization
  last_cmp_was_zero = (imm == 0);
  last_cmp_reg = reg;

  if(imm >= 0 && imm <= 4095) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [cmp/cmn " << GetRegisterName(reg) << L", " << imm << L"]" << std::endl;
#endif

    uint32_t op_code = 0xF100001F;

    uint32_t op_dest = reg << 5;
    op_code |= op_dest;

    op_code |= abs(imm) << 10;

    AddMachineCode(op_code);
  }
  else {
    RegisterHolder* src_holder = GetRegister();
    move_imm_reg(imm, src_holder->GetRegister());
    cmp_reg_reg(src_holder->GetRegister(), reg);
    ReleaseRegister(src_holder);
  }
}

void JitArm64::cmp_mem_reg(long offset, Register src, Register dest) {
  RegisterHolder* src_holder = GetRegister();
  move_mem_reg(offset, src, src_holder->GetRegister());
  cmp_reg_reg(src_holder->GetRegister(), dest);
  ReleaseRegister(src_holder);
}

/**
 * CBZ: Compare and Branch if Zero
 * Single-instruction alternative to CMP + B.EQ for zero comparisons
 * Encoding: 0xB4000000 | (imm19 << 5) | Rt
 * Branch offset will be patched during fixup phase
 */
// adr Xd, <pc + byte_offset>: PC-relative address, +-1MB
void JitArm64::adr_reg(long byte_offset, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [adr " << GetRegisterName(dest)
             << L", pc+" << byte_offset << L"]" << std::endl;
#endif
  uint32_t op_code = 0x10000000;
  op_code |= (uint32_t)(byte_offset & 0x3) << 29;               // immlo
  op_code |= (uint32_t)((byte_offset >> 2) & 0x7FFFF) << 5;     // immhi
  op_code |= (uint32_t)(dest & 0x1F);
  AddMachineCode(op_code);
}

// ldrsw Xt, [Xn, Xm, lsl #2]: a sign-extended 32-bit table entry
void JitArm64::ldrsw_base_index_reg(Register base, Register index, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [ldrsw " << GetRegisterName(dest)
             << L", [" << GetRegisterName(base) << L", " << GetRegisterName(index) << L", lsl #2]]" << std::endl;
#endif
  uint32_t op_code = 0xB8A07800;                                 // size=10, opc=10, option=011 (LSL), S=1
  op_code |= (uint32_t)(index & 0x1F) << 16;
  op_code |= (uint32_t)(base & 0x1F) << 5;
  op_code |= (uint32_t)(dest & 0x1F);
  AddMachineCode(op_code);
}

// stp xzr, xzr, [Xn, #offset]: two words zeroed, offset a multiple of 8 in [-512, 504]
void JitArm64::stp_xzr_mem(long offset, Register base) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [stp xzr, xzr, (" << GetRegisterName(base) << L", #" << offset << L")]" << std::endl;
#endif
  assert(offset % 8 == 0 && offset >= -512 && offset <= 504);
  uint32_t op_code = 0xA9007C1F;                                 // opc=10, L=0, Rt2=Rt=xzr
  op_code |= ((uint32_t)(offset / 8) & 0x7F) << 15;
  op_code |= (uint32_t)(base & 0x1F) << 5;
  AddMachineCode(op_code);
}

// str xzr, [Xn, #offset]: one word zeroed
void JitArm64::str_xzr_mem(long offset, Register base) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [str xzr, (" << GetRegisterName(base) << L", #" << offset << L")]" << std::endl;
#endif
  emit_ldst_imm(0xF9000000, sizeof(size_t), offset, base, SP);   // Rt=31 is xzr for a store
}

// zero `words` consecutive words at [base, #offset), pairs first
void JitArm64::EmitZeroWords(long offset, long words, Register base) {
  for(; words >= 2; words -= 2, offset += 2 * (long)sizeof(size_t)) {
    stp_xzr_mem(offset, base);
  }
  if(words == 1) {
    str_xzr_mem(offset, base);
  }
}

// ldr Xt, [Xn, Xm, lsl #3]: a word of the operand stack by its index
void JitArm64::ldr_base_index_reg(Register base, Register index, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [ldr " << GetRegisterName(dest)
             << L", [" << GetRegisterName(base) << L", " << GetRegisterName(index) << L", lsl #3]]" << std::endl;
#endif
  uint32_t op_code = 0xF8607800;                                 // size=11, opc=01, option=011 (LSL), S=1
  op_code |= (uint32_t)(index & 0x1F) << 16;
  op_code |= (uint32_t)(base & 0x1F) << 5;
  op_code |= (uint32_t)(dest & 0x1F);
  AddMachineCode(op_code);
}

// ldr Dt, [Xn, Xm, lsl #3]
void JitArm64::ldr_base_index_freg(Register base, Register index, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [f.ldr " << GetRegisterName(dest)
             << L", [" << GetRegisterName(base) << L", " << GetRegisterName(index) << L", lsl #3]]" << std::endl;
#endif
  uint32_t op_code = 0xFC607800;                                 // size=11, V=1, opc=01, option=011 (LSL), S=1
  op_code |= (uint32_t)(index & 0x1F) << 16;
  op_code |= (uint32_t)(base & 0x1F) << 5;
  op_code |= (uint32_t)(dest & 0x1F);
  AddMachineCode(op_code);
}

// br Xn
void JitArm64::br_reg(Register reg) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [br " << GetRegisterName(reg) << L"]" << std::endl;
#endif
  AddMachineCode(0xD61F0000 | ((uint32_t)(reg & 0x1F) << 5));
}

void JitArm64::cbz_reg(Register reg) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [cbz "
             << GetRegisterName(reg) << L", <offset>] (optimized from cmp+b.eq)" << std::endl;
#endif
  // CBZ encoding: 0xB4000000 | (rt << 0)
  // imm19: branch offset (bits 5-23), filled during fixup
  uint32_t op_code = 0xB4000000;
  op_code |= (reg & 0x1F);  // Encode register in bits 0-4
  AddMachineCode(op_code);
}

/**
 * CBNZ: Compare and Branch if Non-Zero
 * Single-instruction alternative to CMP + B.NE for zero comparisons
 * Encoding: 0xB5000000 | (imm19 << 5) | Rt
 */
void JitArm64::cbnz_reg(Register reg) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [cbnz "
             << GetRegisterName(reg) << L", <offset>] (optimized from cmp+b.ne)" << std::endl;
#endif
  // CBNZ encoding: 0xB5000000 | (rt << 0)
  uint32_t op_code = 0xB5000000;
  op_code |= (reg & 0x1F);  // Encode register in bits 0-4
  AddMachineCode(op_code);
}

void JitArm64::cmp_reg_reg(Register src, Register dest) {
  last_cmp_was_zero = false;

#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [cmp " << GetRegisterName(dest)
       << L", " << GetRegisterName(src) << L"]" << std::endl;
#endif
  uint32_t op_code = 0xEB00001F;

  op_code |= dest << 5;
  op_code |= src << 16;

  AddMachineCode(op_code);
}

void JitArm64::move_mem_freg(long offset, Register src, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [f.ldr " << offset << L"(%"
        << GetRegisterName(src) << L"), %" << GetRegisterName(dest) << L"]" << std::endl;
#endif

  emit_ldst_imm(0xFD400000, sizeof(size_t), offset, src, dest);
}

void JitArm64::move_freg_mem(Register src, long offset, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [f.str %" << GetRegisterName(src)
        << L", " << offset << L"(%" << GetRegisterName(dest) << L")" << L"]"
        << endl;
#endif
  emit_ldst_imm(0xFD000000, sizeof(size_t), offset, dest, src);
}

void JitArm64::move_imm_memf(RegInstr* instr, long offset, Register dest) {
  RegisterHolder* tmp_holder = GetFpRegister();
  move_imm_freg(instr, tmp_holder->GetRegister());
  move_freg_mem(tmp_holder->GetRegister(), offset, dest);
  ReleaseFpRegister(tmp_holder);
}

void JitArm64::move_imm_freg(RegInstr* instr, Register reg) {
  // copy address of imm value
  RegisterHolder* imm_holder = GetRegister();
  move_imm_reg(instr->GetOperand(), imm_holder->GetRegister());
  move_mem_freg(0, imm_holder->GetRegister(), reg);
  ReleaseRegister(imm_holder);
}

void JitArm64::add_freg_freg(Register src, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [fadd " << GetRegisterName(dest)
        << L", " << GetRegisterName(src) << L", " << GetRegisterName(dest) << L"]" << std::endl;
#endif

  uint32_t op_code = 0x1E602800;

  // rn <- src
  uint32_t op_src = src << 16;
  op_code |= op_src;

  // rm=rd <- dest
  uint32_t op_dest = dest << 5;
  op_code |= op_dest;

  op_dest = dest;
  op_code |= op_dest;

  AddMachineCode(op_code);
}

void JitArm64::sub_freg_freg(Register src, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [fsub " << GetRegisterName(dest)
        << L", " << GetRegisterName(src) << L", " << GetRegisterName(dest) << L"]" << std::endl;
#endif

  uint32_t op_code = 0x1E603800;

  // rn <- src
  uint32_t op_src = src << 16;
  op_code |= op_src;

  // rm=rd <- dest
  uint32_t op_dest = dest << 5;
  op_code |= op_dest;

  op_dest = dest;
  op_code |= op_dest;

  AddMachineCode(op_code);
}

void JitArm64::mul_freg_freg(Register src, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [fmul " << GetRegisterName(dest)
        << L", " << GetRegisterName(src) << L", " << GetRegisterName(dest) << L"]" << std::endl;
#endif

  uint32_t op_code = 0x1E600800;

  // rn <- src
  uint32_t op_src = src << 16;
  op_code |= op_src;

  // rm=rd <- dest
  uint32_t op_dest = dest << 5;
  op_code |= op_dest;

  op_dest = dest;
  op_code |= op_dest;

  AddMachineCode(op_code);
}

void JitArm64::div_freg_freg(Register src, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [fdiv " << GetRegisterName(dest)
        << L", " << GetRegisterName(src) << L", " << GetRegisterName(dest) << L"]" << std::endl;
#endif

  CheckFloatDivideByZero(src);

  uint32_t op_code = 0x1e601800;

  // rn <- src
  uint32_t op_src = src << 16;
  op_code |= op_src;

  // rm=rd <- dest
  uint32_t op_dest = dest << 5;
  op_code |= op_dest;

  op_dest = dest;
  op_code |= op_dest;

  AddMachineCode(op_code);
}

void JitArm64::round_freg_freg(Register src, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [frinta " << GetRegisterName(src) << L", " << GetRegisterName(dest) << L"]" << std::endl;
#endif

  uint32_t op_code = 0x1E664000;

  // rm=rd <- dest
  uint32_t op_dest = dest << 5;
  op_code |= op_dest;

  op_dest = dest;
  op_code |= op_dest;

  AddMachineCode(op_code);
}

void JitArm64::floor_freg_freg(Register src, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [frintm " << GetRegisterName(src) << L", " << GetRegisterName(dest) << L"]" << std::endl;
#endif

  uint32_t op_code = 0x1E654000;

  // rm=rd <- dest
  uint32_t op_dest = dest << 5;
  op_code |= op_dest;

  op_dest = dest;
  op_code |= op_dest;

  AddMachineCode(op_code);
}

void JitArm64::ceil_freg_freg(Register src, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [frintp " << GetRegisterName(src) << L", " << GetRegisterName(dest) << L"]" << std::endl;
#endif

  uint32_t op_code = 0x1E64C000;

  // rm=rd <- dest
  uint32_t op_dest = dest << 5;
  op_code |= op_dest;

  op_dest = dest;
  op_code |= op_dest;

  AddMachineCode(op_code);
}

void JitArm64::sqrt_freg_freg(Register src, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [fsqrt " << GetRegisterName(src) << L", " << GetRegisterName(dest) << L"]" << std::endl;
#endif

  uint32_t op_code = 0x1E61C000;

  // rm=rd <- dest
  uint32_t op_dest = dest << 5;
  op_code |= op_dest;

  op_dest = dest;
  op_code |= op_dest;

  AddMachineCode(op_code);
}

void JitArm64::vcvt_imm_reg(RegInstr* instr, Register reg) {
  // copy address of imm value
  RegisterHolder* imm_holder = GetRegister();
  move_imm_reg(instr->GetOperand(), imm_holder->GetRegister());
  vcvt_mem_reg(0, imm_holder->GetRegister(), reg);
  ReleaseRegister(imm_holder);
}

void JitArm64::vcvt_imm_freg(RegInstr* instr, Register reg) {
  // copy address of imm value
  RegisterHolder* imm_holder = GetRegister();
  move_imm_reg(instr->GetOperand(), imm_holder->GetRegister());
  vcvt_reg_freg(imm_holder->GetRegister(), reg);
  ReleaseRegister(imm_holder);
}

void JitArm64::vcvt_reg_freg(Register src, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [scvtf %" << GetRegisterName(src)
        << L", %" << GetRegisterName(dest) << L"]" << std::endl;
#endif
  uint32_t op_code = 0x9E620000;

  op_code |= dest;
  op_code |= src << 5;

  AddMachineCode(op_code);
}

void JitArm64::vcvt_mem_freg(long offset, Register src, Register dest) {
  RegisterHolder* mem_holder = GetRegister();
  move_mem_reg(offset, src, mem_holder->GetRegister());
  vcvt_reg_freg(mem_holder->GetRegister(), dest);
  ReleaseRegister(mem_holder);
}

void JitArm64::vcvt_freg_reg(Register src, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [fcvtzs %" << GetRegisterName(src)
        << L", %" << GetRegisterName(dest) << L"]" << std::endl;
#endif
  uint32_t op_code = 0x9E780000;

  op_code |= dest;
  op_code |= src << 5;

  AddMachineCode(op_code);
}

void JitArm64::vcvt_mem_reg(long offset, Register src, Register dest) {
  RegisterHolder* mem_holder = GetFpRegister();
  move_mem_freg(offset, src, mem_holder->GetRegister());
  vcvt_freg_reg(mem_holder->GetRegister(), dest);
  ReleaseFpRegister(mem_holder);
}

void JitArm64::move_imm_mem8(int8_t imm, long offset, Register dest) {
  RegisterHolder* imm_holder = GetRegister();
  move_imm_reg32(imm, imm_holder->GetRegister());
  move_reg_mem8(imm_holder->GetRegister(), offset, dest);
  ReleaseRegister(imm_holder);
}

void JitArm64::move_imm_mem(int64_t imm, long offset, Register dest) {
  RegisterHolder* imm_holder = GetRegister();
  move_imm_reg(imm, imm_holder->GetRegister());
  move_reg_mem(imm_holder->GetRegister(), offset, dest);
  ReleaseRegister(imm_holder);
}

void JitArm64::move_imm_mem32(int32_t imm, long offset, Register dest) {
  RegisterHolder* imm_holder = GetRegister();
  move_imm_reg32(imm, imm_holder->GetRegister());
  // 32 bits, as the name says. It stored the whole register, and the Char[]
  // constant store that used to call it overwrote the elements after it.
  move_reg_mem32(imm_holder->GetRegister(), offset, dest);
  ReleaseRegister(imm_holder);
}

// Removed: math_imm_freg and its add/sub/mul/div_imm_freg + add/sub/mul/div_mem_freg
// helpers. They were unreachable (math_imm_freg had no callers) and were a divergent
// duplicate of the canonical math_freg_freg/math_mem_freg path -- with reversed
// operands for sub/div/cmp and a trailing move_freg_freg that clobbered the result.
// Float arithmetic goes through ProcessFloatCalculation -> math_freg_freg/math_mem_freg.
// cmp_imm_freg + cmp_mem_freg remain: they are the JIT divide-by-zero guard.

void JitArm64::math_mem_freg(long offset, RegisterHolder* &dest, InstructionType type) {
  RegisterHolder* holder = GetFpRegister();
  move_mem_freg(offset, SP, holder->GetRegister());
  math_freg_freg(holder->GetRegister(), dest, type);
  ReleaseFpRegister(holder);
}

// Canonical float binary-op path. The primitives (add/sub/mul/div/cmp_freg_freg)
// all compute `dest = dest OP src` (result left IN dest); cmp emits FCMP dest, src.
// So callers must NOT append a move_freg_freg to shuffle a result back -- the result
// is already in dest. (A parallel *_mem_freg family that did exactly that is what
// let the divide-by-zero divisor-clobber bug hide; see cmp_mem_freg.)
void JitArm64::math_freg_freg(Register src, RegisterHolder *&dest, InstructionType type) {
  switch(type) {
  case ADD_FLOAT:
    add_freg_freg(src, dest->GetRegister());
    break;

  case SUB_FLOAT:
    sub_freg_freg(src, dest->GetRegister());
    break;

  case MUL_FLOAT:
    mul_freg_freg(src, dest->GetRegister());
    break;

  case DIV_FLOAT:
    div_freg_freg(src, dest->GetRegister());
    break;

  case LES_FLOAT:
  case LES_EQL_FLOAT:
  case GTR_FLOAT:
  case EQL_FLOAT:
  case NEQL_FLOAT:
  case GTR_EQL_FLOAT:
    cmp_freg_freg(src, dest->GetRegister());
    if(!cond_jmp(type)) {
      ReleaseFpRegister(dest);
      dest = GetRegister();
      cmov_reg(dest->GetRegister(), type);
    }
    break;

  default:
    break;
  }
}

void JitArm64::cmp_mem_freg(long offset, Register src, Register dest) {
  // Mirror math_freg_freg: compare `dest` against the memory operand in place and
  // leave `dest` untouched. cmp_freg_freg(holder, dest) emits FCMP dest, holder
  // (the `dest ? mem` sense used by cond_jmp/cmov and by AMD64's ucomisd).
  //
  // Do NOT append a move_freg_freg(holder, dest) here: FCMP produces flags only,
  // the result must stay in `dest`. The old trailing move copied the memory value
  // (e.g. the 0.0 constant from CheckFloatDivideByZero) back into `dest` -- i.e. it
  // clobbered the divisor. With the pre-2026.8 move_freg_freg encoding that copy was
  // an inert no-op on the FP file (but stray-clobbered general reg X{dest}); once
  // move_freg_freg was corrected to a real `fmov Dd,Dn` the copy started zeroing the
  // divisor, making every JIT float division compute x / 0.0.
  RegisterHolder* holder = GetFpRegister();
  move_mem_freg(offset, src, holder->GetRegister());
  cmp_freg_freg(holder->GetRegister(), dest);
  ReleaseFpRegister(holder);
}

void JitArm64::cmp_imm_freg(size_t addr, Register reg) {
  // copy address of imm value
  RegisterHolder* imm_holder = GetRegister();
  move_imm_reg(addr, imm_holder->GetRegister());
  cmp_mem_freg(0, imm_holder->GetRegister(), reg);
  ReleaseRegister(imm_holder);
}

void JitArm64::math_imm_reg(int64_t imm, Register reg, InstructionType type) {
  switch(type) {
  case AND_INT:
    and_imm_reg(imm, reg);
    break;

  case OR_INT:
    or_imm_reg(imm, reg);
    break;

  case ADD_INT:
    add_imm_reg(imm, reg);
    break;

  case SUB_INT:
    sub_imm_reg(imm, reg);
    break;

  case MUL_INT:
    mul_imm_reg(imm, reg);
    break;

  case DIV_INT:
    div_imm_reg(imm, reg);
    break;

  case MOD_INT:
    div_imm_reg(imm, reg, true);
    break;

  case SHL_INT:
    shl_imm_reg(imm, reg);
    break;

  case SHR_INT:
    shr_imm_reg(imm, reg);
    break;

  case BIT_AND_INT:
    and_imm_reg(imm, reg);
    break;

  case BIT_OR_INT:
    or_imm_reg(imm, reg);
    break;

  case BIT_XOR_INT:
    xor_imm_reg(imm, reg);
    break;

  case LES_INT:
  case GTR_INT:
  case EQL_INT:
  case NEQL_INT:
  case LES_EQL_INT:
  case GTR_EQL_INT:
    cmp_imm_reg(imm, reg);
    if(!cond_jmp(type)) {
      cmov_reg(reg, type);
    }
    break;

  default:
    break;
  }
}

void JitArm64::math_reg_reg(Register src, Register dest, InstructionType type) {
  switch(type) {
  case SHL_INT:
    shl_reg_reg(src, dest);
    break;

  case SHR_INT:
    shr_reg_reg(src, dest);
    break;

  case AND_INT:
    and_reg_reg(src, dest);
    break;

  case OR_INT:
    or_reg_reg(src, dest);
    break;

  case ADD_INT:
    add_reg_reg(src, dest);
    break;

  case SUB_INT:
    sub_reg_reg(src, dest);
    break;

  case MUL_INT:
    mul_reg_reg(src, dest);
    break;

  case DIV_INT:
    div_reg_reg(src, dest);
    break;

  case MOD_INT:
    div_reg_reg(src, dest, true);
    break;

  case BIT_AND_INT:
    and_reg_reg(src, dest);
    break;

  case BIT_OR_INT:
    or_reg_reg(src, dest);
    break;

  case BIT_XOR_INT:
    xor_reg_reg(src, dest);
    break;

  case LES_INT:
  case GTR_INT:
  case EQL_INT:
  case NEQL_INT:
  case LES_EQL_INT:
  case GTR_EQL_INT:
    cmp_reg_reg(src, dest);
    if(!cond_jmp(type)) {
      cmov_reg(dest, type);
    }
    break;

  default:
    break;
  }
}

void JitArm64::math_mem_reg(long offset, Register reg, InstructionType type) {
  switch(type) {
  case SHL_INT:
    shl_mem_reg(offset, SP, reg);
    break;

  case SHR_INT:
    shr_mem_reg(offset, SP, reg);
    break;

  case AND_INT:
    and_mem_reg(offset, SP, reg);
    break;

  case OR_INT:
    or_mem_reg(offset, SP, reg);
    break;

  case ADD_INT:
    add_mem_reg(offset, SP, reg);
    break;

  case SUB_INT:
    sub_mem_reg(offset, SP, reg);
    break;

  case MUL_INT:
    mul_mem_reg(offset, SP, reg);
    break;

  case DIV_INT:
    div_mem_reg(offset, SP, reg, false);
    break;

  case MOD_INT:
    div_mem_reg(offset, SP, reg, true);
    break;

  case BIT_AND_INT:
    and_mem_reg(offset, SP, reg);
    break;

  case BIT_OR_INT:
    or_mem_reg(offset, SP, reg);
    break;

  case BIT_XOR_INT:
    xor_mem_reg(offset, SP, reg);
    break;

  case LES_INT:
  case LES_EQL_INT:
  case GTR_INT:
  case EQL_INT:
  case NEQL_INT:
  case GTR_EQL_INT:
    cmp_mem_reg(offset, SP, reg);
    if(!cond_jmp(type)) {
      cmov_reg(reg, type);
    }
    break;

  default:
    break;
  }
}

// fmov Dd, Dn: the FP register itself. move_freg_freg bridges through a GP
// register and drops a value that lives only in the FP register.
void JitArm64::fmov_freg_freg(Register src, Register dest) {
  if(src != dest) {
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"  " << (++instr_count) << L": [fmov " << GetRegisterName(dest) << L", " << GetRegisterName(src) << L"]" << std::endl;
#endif
    AddMachineCode(0x1E604000 | ((uint32_t)(src & 0x1F) << 5) | (uint32_t)(dest & 0x1F));
  }
}

void JitArm64::move_freg_freg(Register src, Register dest) {
  if(src != dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [fmov " << GetRegisterName(dest)
        << L", " << GetRegisterName(src) << L"]" << std::endl;
#endif
    // fmov D{dest}, D{src}
    //
    // This previously bridged through a GP register pair:
    //   fmov D10, X{src}   (0x9E67000A -- FMOV Dd,Xn, reads the GENERAL file)
    //   fmov X{dest}, D10  (0x9E660140 -- FMOV Xd,Dn, writes the GENERAL file)
    // Because the Register enum restarts float numbering at D0 = 0, those
    // encodings addressed X{src}/X{dest} rather than D{src}/D{dest}. Floats
    // genuinely live in the FP file here (move_mem_freg emits LDR Dt,
    // cmp_freg_freg emits FCMP Dn,Dm), so the move both failed to happen AND
    // clobbered general-purpose register X{dest} with unrelated bits. When
    // X{dest} held a live pointer, the next use of that field followed a
    // float bit pattern as an address.
    AddMachineCode(0x1E604000 | ((uint32_t)src << 5) | (uint32_t)dest);
  }
}

void JitArm64::cmp_freg_freg(Register src, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [fcmp " << GetRegisterName(dest)
        << L", " << GetRegisterName(src) << L", " << GetRegisterName(dest) << L"]" << std::endl;
#endif

  uint32_t op_code = 0x1E602000;

  op_code |= src << 16;
  op_code |= dest << 5;

  // encode
  AddMachineCode(op_code);
}

// --- 8-bit operations ---
void JitArm64::move_reg_mem8(Register src, long offset, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [strb " << GetRegisterName(src)
        << L", (" << GetRegisterName(dest) << L", #" << offset << L")]" << std::endl;
#endif
  emit_ldst_imm(0x39000000, 1, offset, dest, src);
}

void JitArm64::move_mem16_reg(long offset, Register src, Register dest) {
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"  " << (++instr_count) << L": [ldrh " << GetRegisterName(dest)
    << L", (" << GetRegisterName(src) << L", #" << offset << L")]" << std::endl;
#endif
  emit_ldst_imm(0x79400000, 2, offset, src, dest);
}


void JitArm64::move_mem8_reg(long offset, Register src, Register dest) {
  #ifdef _DEBUG_JIT_JIT
    std::wcout << L"  " << (++instr_count) << L": [ldrb " << GetRegisterName(dest)
          << L", (" << GetRegisterName(src) << L", #" << offset << L")]" << std::endl;
  #endif
  emit_ldst_imm(0x39400000, 1, offset, src, dest);
}

//
// -------- End: Port to A64 encoding --------
//

bool JitArm64::cond_jmp(InstructionType type) {
  if(instr_index >= method->GetInstructionCount()) {
    return false;
  }

  StackInstr* next_instr = method->GetInstruction(instr_index);
  if(next_instr->GetType() == JMP && next_instr->GetOperand2() > -1) {
    // the jump ends the block: what stays on the working stack must be in a
    // register on both paths (a mov or ldr leaves the flags alone) (#1256)
    MaterializeWorkingStack();
    //
    // jump if true
    //
    if(next_instr->GetOperand2() == 1) {
      switch(type) {
      case LES_INT:
#ifdef _DEBUG_JIT_JIT
        std::wcout << L"  " << (++instr_count) << L": [b.lt]" << std::endl;
#endif
        AddMachineCode(0x5400000B);
        break;

      // a float compare with a NaN operand is unordered (N=0 Z=0 C=1 V=1), where
      // lt/le/ge/gt-as-ints would read it as less: use the ordered conditions
      case LES_FLOAT:
#ifdef _DEBUG_JIT_JIT
        std::wcout << L"  " << (++instr_count) << L": [b.mi]" << std::endl;
#endif
        AddMachineCode(0x54000004);
        break;

      case GTR_INT:
      case GTR_FLOAT:
#ifdef _DEBUG_JIT_JIT
        std::wcout << L"  " << (++instr_count) << L": [b.gt]" << std::endl;
#endif
        AddMachineCode(0x5400000C);
        break;

      case EQL_INT:
      case EQL_FLOAT:
        // OPTIMIZATION: Use CBZ for zero comparisons (1 instruction vs 2)
        if(type == EQL_INT && last_cmp_was_zero) {
          cbz_reg(last_cmp_reg);
        }
        else {
#ifdef _DEBUG_JIT_JIT
          std::wcout << L"  " << (++instr_count) << L": [b.eq]" << std::endl;
#endif
          AddMachineCode(0x54000000);
        }
        break;

      case NEQL_INT:
      case NEQL_FLOAT:
        // OPTIMIZATION: Use CBNZ for non-zero comparisons (1 instruction vs 2)
        if(type == NEQL_INT && last_cmp_was_zero) {
          cbnz_reg(last_cmp_reg);
        }
        else {
#ifdef _DEBUG_JIT_JIT
          std::wcout << L"  " << (++instr_count) << L": [b.ne]" << std::endl;
#endif
          AddMachineCode(0x54000001);
        }
        break;

      case LES_EQL_INT:
#ifdef _DEBUG_JIT_JIT
        std::wcout << L"  " << (++instr_count) << L": [b.le]" << std::endl;
#endif
        AddMachineCode(0x5400000D);
        break;

      // a float compare with a NaN operand is unordered (N=0 Z=0 C=1 V=1), where
      // lt/le/ge/gt-as-ints would read it as less: use the ordered conditions
      case LES_EQL_FLOAT:
#ifdef _DEBUG_JIT_JIT
        std::wcout << L"  " << (++instr_count) << L": [b.ls]" << std::endl;
#endif
        AddMachineCode(0x54000009);
        break;

      case GTR_EQL_INT:
      case GTR_EQL_FLOAT:
#ifdef _DEBUG_JIT_JIT
        std::wcout << L"  " << (++instr_count) << L": [b.ge]" << std::endl;
#endif
        AddMachineCode(0x5400000A);
        break;

      default:
        break;
      }
    }
    //
    // jump - false
    //
    else {
      switch(type) {
      case LES_INT:
#ifdef _DEBUG_JIT_JIT
        std::wcout << L"  " << (++instr_count) << L": [b.ge]" << std::endl;
#endif
        AddMachineCode(0x5400000A);
        break;

      // a float compare with a NaN operand is unordered (N=0 Z=0 C=1 V=1), where
      // lt/le/ge/gt-as-ints would read it as less: use the ordered conditions
      case LES_FLOAT:
#ifdef _DEBUG_JIT_JIT
        std::wcout << L"  " << (++instr_count) << L": [b.pl]" << std::endl;
#endif
        AddMachineCode(0x54000005);
        break;

      case GTR_INT:
      case GTR_FLOAT:
#ifdef _DEBUG_JIT_JIT
        std::wcout << L"  " << (++instr_count) << L": [b.le]" << std::endl;
#endif
        AddMachineCode(0x5400000D);
        break;

      case EQL_INT:
      case EQL_FLOAT:
        // OPTIMIZATION: Use CBNZ for zero comparisons (jump if NOT equal to zero)
        if(type == EQL_INT && last_cmp_was_zero) {
          cbnz_reg(last_cmp_reg);
        }
        else {
#ifdef _DEBUG_JIT_JIT
          std::wcout << L"  " << (++instr_count) << L": [b.ne]" << std::endl;
#endif
          AddMachineCode(0x54000001);
        }
        break;

      case NEQL_INT:
      case NEQL_FLOAT:
        // OPTIMIZATION: Use CBZ for zero comparisons (jump if equal to zero)
        if(type == NEQL_INT && last_cmp_was_zero) {
          cbz_reg(last_cmp_reg);
        }
        else {
#ifdef _DEBUG_JIT_JIT
          std::wcout << L"  " << (++instr_count) << L": [b.eq]" << std::endl;
#endif
          AddMachineCode(0x54000000);
        }
        break;

      case LES_EQL_INT:
#ifdef _DEBUG_JIT_JIT
        std::wcout << L"  " << (++instr_count) << L": [b.gt]" << std::endl;
#endif
        AddMachineCode(0x5400000C);
        break;

      // a float compare with a NaN operand is unordered (N=0 Z=0 C=1 V=1), where
      // lt/le/ge/gt-as-ints would read it as less: use the ordered conditions
      case LES_EQL_FLOAT:
#ifdef _DEBUG_JIT_JIT
        std::wcout << L"  " << (++instr_count) << L": [b.hi]" << std::endl;
#endif
        AddMachineCode(0x54000008);
        break;

      case GTR_EQL_INT:
      case GTR_EQL_FLOAT:
#ifdef _DEBUG_JIT_JIT
        std::wcout << L"  " << (++instr_count) << L": [b.lt]" << std::endl;
#endif
        AddMachineCode(0x5400000B);
        break;

      default:
        break;
      }
    }
    // store update index
    jump_table.insert(pair<long, StackInstr*>(code_index, next_instr));

    // temp offset
    skip_jump = true;
    return true;
  }

  return false;
}

void JitArm64::cmov_reg(Register reg, InstructionType oper)
{
  uint32_t op_code;

  switch (oper) {
  case LES_INT:
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"  " << (++instr_count) << L": [cset  w9, lt]" << std::endl;
#endif
    AddMachineCode(0x1A9FA7E9);
    break;

  case LES_FLOAT:
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"  " << (++instr_count) << L": [cset  w9, mi]" << std::endl;
#endif
    AddMachineCode(0x1A9F57E9);
    break;

  case GTR_INT:
  case GTR_FLOAT:
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"  " << (++instr_count) << L": [cset  w9, gt]" << std::endl;
#endif
    AddMachineCode(0x1A9FD7E9);
    break;

  case EQL_INT:
  case EQL_FLOAT:
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"  " << (++instr_count) << L": [cset  w9, eq]" << std::endl;
#endif
    AddMachineCode(0x1A9F17E9);
    break;

  case NEQL_INT:
  case NEQL_FLOAT:
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"  " << (++instr_count) << L": [cset  w9, ne]" << std::endl;
#endif
    AddMachineCode(0x1A9F07E9);
    break;

  case LES_EQL_INT:
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"  " << (++instr_count) << L": [cset  w9, le]" << std::endl;
#endif
    AddMachineCode(0x1A9FC7E9);
    break;

  case LES_EQL_FLOAT:
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"  " << (++instr_count) << L": [cset  w9, ls]" << std::endl;
#endif
    AddMachineCode(0X1A9F87E9);
    break;

  case GTR_EQL_INT:
  case GTR_EQL_FLOAT:
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"  " << (++instr_count) << L": [cset  w9, ge]" << std::endl;
#endif
    AddMachineCode(0x1A9FB7E9);
    break;

  default:
    break;
  }

#ifdef _DEBUG_JIT_JIT
    std::wcout << L"  " << (++instr_count) << L": [and x8, x0, #0x1]" << std::endl;
#endif
  op_code = 0x92400120;
  op_code |= reg;
  AddMachineCode(op_code);
}

void JitArm64::ProcessFloatOperation(StackInstr* instruction)
{
  if(!HasMathOperands(1)) {
    return;
  }
  RegInstr* left = working_stack.front();
  working_stack.pop_front();

  InstructionType type = instruction->GetType();
#ifdef _DEBUG_JIT_JIT
  assert(left->GetType() == MEM_FLOAT || left->GetType() == REG_FLOAT);
#endif

  // Drop cached locals across the clobbering libc call. A local var held in the
  // register cache (e.g. an object 'self'/param loaded before a Float->Sin) lives
  // in a caller-saved reg the libc blr destroys; ProcessLoad's cache-hit path
  // would then return the clobbered reg -- a wild (often float-bit) pointer that
  // corrupts the heap on the next store. Stores are write-through, so flushing
  // just drops the cached registers; later loads reload from memory. (The
  // working-stack spill below only covers in-flight temps, not the local cache.)
  FlushLocalCache();

  // Preserve caller-saved working-stack registers across the libc call below (see
  // ProcessFloatOperation2 for the rationale): int temps go to the typed spill
  // slots (SpillPending; the caller popped the operand already, so the map's
  // stack is one deeper), a pending caller-saved float (D0-D7) is parked in a
  // free callee-saved register for the call's duration, two fmovs and no
  // memory. With more temps than slots, or no callee-saved float register
  // free, the method falls back to the interpreter, as every such method did
  // before (the fixture's Arith:Mix, a Sin result pending across the Cos call).
  std::vector<PendingSpill> spilled_regs;
  std::vector<PendingSpill> spilled_fregs;
  std::vector<ParkedFp> parked_fp;
  if(!SpillPending(1, -1, false, spilled_regs, spilled_fregs, parked_fp, L"a math call", false)) {
    return;
  }

  // Save D0 and load the argument into it. A cached local arrives as REG_FLOAT
  // (value already in a float reg); a slot or constant arrives as MEM_FLOAT. The
  // old code always did move_mem_freg(operand), but a REG_FLOAT's "operand" is
  // register bookkeeping, not an SP slot -> a garbage argument (e.g. atan got 0).
  // The result register is allocated AFTER the call (below): allocating it here,
  // while a cached operand is still live, can spill that operand's register and
  // corrupt the argument. Mirrors AMD64 call_xfunc.
  move_freg_mem(D0, TMP_D0, SP);
  if(left->GetType() == REG_FLOAT) {
    const Register src = left->GetRegister()->GetRegister();
    if(src != D0) {
      // True fmov D0, D{src}. move_freg_freg bridges through a GP reg and would
      // load garbage for a value that lives only in the FP register (the common
      // case when the argument isn't already in D0, e.g. Exp(x*-1.0) inside
      // 1.0/(1.0+Exp(..))), giving exp the wrong argument.
      fmov_freg_freg(src, D0);
    }
    ReleaseFpRegister(left->GetRegister());
  }
  else {
    move_mem_freg((long)left->GetOperand(), SP, D0);
  }

  // choose function
  double(*func_ptr)(double);
  switch (type) {
  case SIN_FLOAT:
    func_ptr = sin;
    break;

  case COS_FLOAT:
    func_ptr = cos;
    break;

  case TAN_FLOAT:
    func_ptr = tan;
    break;

  case ASIN_FLOAT:
    func_ptr = asin;
    break;

  case ATAN_FLOAT:
    func_ptr = atan;
    break;

  case ACOS_FLOAT:
    func_ptr = acos;
    break;

  case ACOSH_FLOAT:
    func_ptr = acosh;
    break;

  case ASINH_FLOAT:
    func_ptr = asinh;
    break;

  case ATANH_FLOAT:
    func_ptr = atanh;
    break;

  case COSH_FLOAT:
    func_ptr = cosh;
    break;

  case SINH_FLOAT:
    func_ptr = sinh;
    break;

  case TANH_FLOAT:
    func_ptr = tanh;
    break;

  case EXP_FLOAT:
    func_ptr = exp;
    break;

  case LOG10_FLOAT:
    func_ptr = log10;
    break;

  case TRUNC_FLOAT:
    func_ptr = trunc;
    break;

  case LOG_FLOAT:
    func_ptr = log;
    break;

  case GAMMA_FLOAT:
    func_ptr = tgamma;
    break;

  case LOG2_FLOAT:
    func_ptr = log2;
    break;

  case CBRT_FLOAT:
    func_ptr = cbrt;
    break;

  default:
    throw runtime_error("Invalid function call!");
    break;
  }

  // call function (X9 is scratch across it: a never-scanned slot)
  move_reg_mem(X9, TMP_SCR_0, SP);
  move_imm_reg((size_t)func_ptr, X9);
  call_reg(X9);
  move_mem_reg(TMP_SCR_0, SP, X9);

  // Result is in D0. Allocate the holder now (the cached operand, if any, was
  // already released above, so this can't spill a live argument), move the result
  // into it, and restore D0 unless the holder is D0 itself. Use a true fmov Dd,Dn:
  // move_freg_freg bridges through a GP reg and drops a value that lives only in
  // the FP register (which a libc call result does), so it can't be used here.
  RegisterHolder* holder = GetFpRegister();
  if(holder->GetRegister() != D0) {
    fmov_freg_freg(D0, holder->GetRegister());
    move_mem_freg(TMP_D0, SP, D0);
  }

  // restore the working-stack registers the call clobbered
  ReloadPending(spilled_regs, spilled_fregs, parked_fp);

  working_stack.push_front(new RegInstr(holder));

  delete left;
  left = nullptr;
}

void JitArm64::ProcessFloatRound(StackInstr* instruction, const wchar_t mode)
{
  if(!HasMathOperands(1)) {
    return;
  }
  RegInstr* left = working_stack.front();
  working_stack.pop_front();

#ifdef _DEBUG_JIT_JIT
  assert(left->GetType() == MEM_FLOAT || left->GetType() == REG_FLOAT);
#endif

  // frintm/frintp/frintn are freg->freg with no libc call, so round in place. A
  // cached local arrives as REG_FLOAT (already in a float reg); a slot or constant
  // arrives as MEM_FLOAT. The old code always did move_mem_freg(operand) into D0,
  // but a REG_FLOAT's "operand" is register bookkeeping, not an SP slot -> it
  // rounded a garbage value (e.g. Floor(3.14)->As(Int) yielded INT64_MIN).
  RegisterHolder* holder;
  if(left->GetType() == REG_FLOAT) {
    holder = left->GetRegister();
  }
  else {
    holder = GetFpRegister();
    move_mem_freg((long)left->GetOperand(), SP, holder->GetRegister());
  }

  const Register fr = holder->GetRegister();
  if(mode == L'f') {
    floor_freg_freg(fr, fr);
  }
  else if(mode == L'c') {
    ceil_freg_freg(fr, fr);
  }
  else {
    round_freg_freg(fr, fr);
  }

  working_stack.push_front(new RegInstr(holder));

  delete left;
  left = nullptr;
}

void JitArm64::ProcessFloatSquareRoot(StackInstr* instruction)
{
  if(!HasMathOperands(1)) {
    return;
  }
  RegInstr* left = working_stack.front();
  working_stack.pop_front();

#ifdef _DEBUG_JIT_JIT
  assert(left->GetType() == MEM_FLOAT || left->GetType() == REG_FLOAT);
#endif

  // fsqrt is freg->freg with no libc call, so take the square root in place.
  // REG_FLOAT = cached local (already in a float reg); MEM_FLOAT = slot/constant.
  // The old code always did move_mem_freg(operand), reading a cached operand's
  // register bookkeeping as a bogus SP slot.
  RegisterHolder* holder;
  if(left->GetType() == REG_FLOAT) {
    holder = left->GetRegister();
  }
  else {
    holder = GetFpRegister();
    move_mem_freg((long)left->GetOperand(), SP, holder->GetRegister());
  }

  sqrt_freg_freg(holder->GetRegister(), holder->GetRegister());

  working_stack.push_front(new RegInstr(holder));

  delete left;
  left = nullptr;
}

void JitArm64::ProcessFloatOperation2(StackInstr* instruction)
{
  if(!HasMathOperands(2)) {
    return;
  }
  RegInstr* left = working_stack.front();
  working_stack.pop_front();

  RegInstr* right = working_stack.front();
  working_stack.pop_front();

  InstructionType type = instruction->GetType();
#ifdef _DEBUG_JIT_JIT
  assert(left->GetType() == MEM_FLOAT || left->GetType() == REG_FLOAT);
#endif

  // Drop cached locals across the clobbering libc call (see ProcessFloatOperation).
  FlushLocalCache();

  // Preserve caller-saved working-stack registers across the libc call below. The
  // call clobbers x0-x17/d0-d7, but any pending working-stack temp (e.g. an earlier
  // F2I result awaiting an add, when Float->Pow is inlined into this method) must
  // survive — the operand allocator never spills it because it does not know about
  // this hidden call. Int temps go to the typed spill slots (SpillPending; both
  // operands are off the working stack by now, so the map's stack is two
  // deeper), a pending caller-saved float is parked in a callee-saved register;
  // the rarer cases that do not fit fall back to the interpreter.
  std::vector<PendingSpill> spilled_regs;
  std::vector<PendingSpill> spilled_fregs;
  std::vector<ParkedFp> parked_fp;
  if(!SpillPending(2, -1, false, spilled_regs, spilled_fregs, parked_fp, L"a math call", false)) {
    return;
  }

  // Save D0/D1. The result holder is allocated after the call (below), not here:
  // allocating it while a cached operand is still live could spill that operand's
  // register and corrupt the argument.
  move_freg_mem(D0, TMP_D0, SP);
  move_freg_mem(D1, TMP_D1, SP);

  // Load D0=right, D1=left. Either operand may be a cached float register
  // (REG_FLOAT) rather than a slot (MEM_FLOAT). A REG_FLOAT's "operand" is register
  // bookkeeping, not an SP slot, so the old direct move_mem_freg read garbage for
  // cached float locals. Resolve any cached operand to a scratch slot FIRST so the
  // two register loads below can't clobber each other (e.g. right cached in D1,
  // left in D0).
  long right_off = (long)right->GetOperand();
  if(right->GetType() == REG_FLOAT) {
    move_freg_mem(right->GetRegister()->GetRegister(), TMP_D2, SP);
    ReleaseFpRegister(right->GetRegister());
    right_off = TMP_D2;
  }
  long left_off = (long)left->GetOperand();
  if(left->GetType() == REG_FLOAT) {
    move_freg_mem(left->GetRegister()->GetRegister(), TMP_D3, SP);
    ReleaseFpRegister(left->GetRegister());
    left_off = TMP_D3;
  }
  move_mem_freg(right_off, SP, D0);
  move_mem_freg(left_off, SP, D1);

  // choose function
  double(*func_ptr)(double, double);
  switch (type) {
    case ATAN2_FLOAT:
      func_ptr = atan2;
      break;

    case POW_FLOAT:
      func_ptr = pow;
      break;

    case MOD_FLOAT:
      func_ptr = fmod;
      break;

    default:
      throw runtime_error("Invalid function call!");
      break;
  }

  // call function (X9 is scratch across it: a never-scanned slot)
  move_reg_mem(X9, TMP_SCR_0, SP);
  move_imm_reg((size_t)func_ptr, X9);
  call_reg(X9);
  move_mem_reg(TMP_SCR_0, SP, X9);

  // Result is in D0. Allocate the holder now (both operands already released),
  // move the result into it, and restore the caller's D0/D1 from their temps —
  // skipping whichever the holder aliases (that register now holds the result).
  // Use a true fmov Dd,Dn (move_freg_freg bridges through a GP reg and would drop
  // the libc result, which lives only in the FP register).
  RegisterHolder* holder = GetFpRegister();
  if(holder->GetRegister() != D0) {
    fmov_freg_freg(D0, holder->GetRegister());
    move_mem_freg(TMP_D0, SP, D0);
  }
  if(holder->GetRegister() != D1) {
    move_mem_freg(TMP_D1, SP, D1);
  }

  // restore the working-stack registers the call clobbered
  ReloadPending(spilled_regs, spilled_fregs, parked_fp);

  working_stack.push_front(new RegInstr(holder));

  delete left;
  left = nullptr;

  delete right;
  right = nullptr;
}

// --- push/pop cpu stack ---
void JitArm64::push_mem(long offset, Register dest) {
  throw runtime_error("Method 'push_mem(..)' not implemented for ARM64 target");
}

void JitArm64::push_reg(Register reg) {
  throw runtime_error("Method 'push_reg(..)' not implemented for ARM64 target");
}

void JitArm64::push_imm(int32_t value) {
  throw runtime_error("Method 'push_imm(..)' not implemented for ARM64 target");
}

void JitArm64::pop_reg(Register reg) {
  throw runtime_error("Method 'pop_reg(..)' not implemented for ARM64 target");
}

//
// Get register name
//
std::wstring JitArm64::GetRegisterName(Register reg)
{
  switch(reg) {
  case X0:
    return L"X0/D0";

  case X1:
    return L"X1/D1";

  case X2:
    return L"X2/D2";

  case X3:
    return L"X3/D3";

  case X4:
    return L"X4/D4";

  case X5:
    return L"X5/D5";

  case X6:
    return L"X6/D6";

  case X7:
    return L"X7/D7";

  case XS0:
    return L"XS0/D8";

  case X9:
    return L"X9/D9";

  case X10:
    return L"X10/D10";

  case X11:
    return L"X11/D11";

  case X12:
    return L"X12/D12";

  case X13:
    return L"X13/D13";

  case X14:
    return L"X14/D14";

  case X15:
    return L"X14/D15";

  case XS1:
    return L"XS1/D16";

  case XS2:
    return L"XS2/D17";

  case XS3:
    return L"XS3/D18";

  case X19:
    return L"X19/D19";

  case X20:
    return L"X20/D20";

  case X21:
    return L"X21/D21";

  case X22:
    return L"X22/D22";

  case X23:
    return L"X23/D23";

  case X24:
    return L"X24/D24";

  case X25:
    return L"X25/D25";

  case X26:
    return L"X26/D26";

  case X27:
    return L"X27/D27";

  case X28:
    return L"X28/D28";

  case FP:
    return L"FP/D29";

  case LR:
    return L"LR/D30";

  case SP:
    return L"SP/D31";
  }

  return L"unknown";
}

//
// calculate array index
//
RegisterHolder* JitArm64::ArrayIndex(StackInstr* instr, MemoryType type)
{
  RegInstr* holder = working_stack.front();
  working_stack.pop_front();

  RegisterHolder* array_holder;
  switch(holder->GetType()) {
  case IMM_INT:
    wcerr << L">>> trying to index a constant! <<<" << std::endl;
    VmExit(1);
    break;

  case REG_INT:
    array_holder = holder->GetRegister();
    break;

  case MEM_INT:
    array_holder = GetRegister();
    move_mem_reg((long)holder->GetOperand(), SP, array_holder->GetRegister());
    break;

  default:
    wcerr << L">>> Internal error! <<<" << std::endl;
    VmExit(1);
    break;
  }
  CheckNilDereference(array_holder->GetRegister());

  /* Algorithm:
     int32_t index = PopInt();
     const int32_t dim = instr->GetOperand();

     for(int i = 1; i < dim; ++i) {
       index *= array[i];
       index += PopInt();
     }
  */

  delete holder;
  holder = nullptr;

  // get initial index
  RegisterHolder* index_holder;
  holder = working_stack.front();
  working_stack.pop_front();
  switch(holder->GetType()) {
  case IMM_INT:
    index_holder = GetRegister();
    move_imm_reg(holder->GetOperand(), index_holder->GetRegister());
    break;

  case REG_INT:
    index_holder = holder->GetRegister();
    break;

  case MEM_INT:
    index_holder = GetRegister();
    move_mem_reg((long)holder->GetOperand(), SP, index_holder->GetRegister());
    break;

  default:
    wcerr << L">>> Internal error! <<<" << std::endl;
    VmExit(1);
    break;
  }

  const long dim = instr->GetOperand();
  // Optimization: Skip loop for 1D arrays (most common case)
  // Multi-dimensional array indexing requires multiply-accumulate loop
  if(dim > 1) {
    for(int i = 1; i < dim; ++i) {
      // index *= array[i];
      mul_mem_reg((i + 2) * sizeof(size_t), array_holder->GetRegister(), index_holder->GetRegister());
      delete holder;
      holder = nullptr;

      holder = working_stack.front();
      working_stack.pop_front();
      switch(holder->GetType()) {
      case IMM_INT:
        add_imm_reg((int64_t)holder->GetOperand(), index_holder->GetRegister());
        break;

      case REG_INT:
        add_reg_reg(holder->GetRegister()->GetRegister(),
                    index_holder->GetRegister());
        // the index's register is spent: back to the pool, or every 2-D
        // access with a computed or cached index leaked one (see AMD64)
        ReleaseRegister(holder->GetRegister());
        break;

      case MEM_INT:
        add_mem_reg((long)holder->GetOperand(), SP, index_holder->GetRegister());
        break;

      default:
        wcerr << L">>> Internal error! <<<" << std::endl;
        VmExit(1);
        break;
      }
    }
  }

  // Bounds check on the UNSCALED index against the element count (header
  // word 0): the two shifts before the compare changed nothing about it.
  RegisterHolder* bounds_holder = GetRegister();
  move_mem_reg(0, array_holder->GetRegister(), bounds_holder->GetRegister());
  CheckArrayBounds(index_holder->GetRegister(), bounds_holder->GetRegister());
  ReleaseRegister(bounds_holder);

  int shift;
  switch(type) {
  case BYTE_ARY_TYPE:
    shift = 0;
    break;

  case CHAR_ARY_TYPE:
#ifdef _WIN64
    shift = 1;
#else
    shift = 2;
#endif
    break;

  default:
    shift = 3;   // INT_TYPE, FLOAT_TYPE
    break;
  }
  // array = array + (index << shift) + header, in two instructions
  add_shifted_reg_reg(index_holder->GetRegister(), shift, array_holder->GetRegister());
  add_imm_reg((instr->GetOperand() + 2) * sizeof(size_t), array_holder->GetRegister());
  ReleaseRegister(index_holder);

  delete holder;
  holder = nullptr;

  return array_holder;
}

void JitArm64::ProcessIndices()
{
#ifdef _DEBUG_JIT_JIT
  std::wcout << L"Calculating indices for variables..." << std::endl;
#endif
  multimap<long, StackInstr*> values;
  for(long i = 0; i < method->GetInstructionCount(); ++i) {
    StackInstr* instr = method->GetInstruction(i);
    switch(instr->GetType()) {
    case LOAD_LOCL_INT_VAR:
    case LOAD_CLS_INST_INT_VAR:
    case STOR_LOCL_INT_VAR:
    case STOR_CLS_INST_INT_VAR:
    case LOAD_FUNC_VAR:
    case STOR_FUNC_VAR:
    case COPY_LOCL_INT_VAR:
    case COPY_CLS_INST_INT_VAR:
    case LOAD_FLOAT_VAR:
    case STOR_FLOAT_VAR:
    case COPY_FLOAT_VAR:
      values.insert(pair<long, StackInstr*>(instr->GetOperand(), instr));
      break;

    default:
      break;
    }
  }

  // Lay the frame out from the declarations, not from the references: one
  // slot per declaration in id order (two for a func-ref), after the and/or
  // temp at id 0 when the method has one. The collector walks a JIT frame by
  // declaration, one word each (CheckJitRoots), so a declared local that no
  // instruction references still needs its slot. It used to get none, and
  // every slot below it was then read under the next declaration's type: an
  // object where an object array was declared had its first field taken for
  // a length, which is how a compiled HttpRequestHandler:ServeOne brought the
  // collector down on Linux with every method compiled. Any id beyond the
  // declarations (none is expected) is allocated below them as before.
  // jit_frame_unreferenced_local.obs fails on the old layout.
  std::unordered_map<long, long> slot_offsets;
  long index = RED_ZONE;
  {
    long id = 0;
    if(method->HasAndOr()) {
      index += sizeof(size_t);
      slot_offsets[0] = index;
      id = 1;
    }
    StackDclr** dclrs = method->GetDeclarations();
    const long num_dclrs = method->GetNumberDeclarations();
    for(long j = 0; j < num_dclrs; ++j) {
      const long words = (dclrs[j]->type == FUNC_PARM) ? 2 : 1;
      index += words * (long)sizeof(size_t);
      // A slot's offset is its lowest word: a func-ref's two words are
      // written and read at [offset] and [offset + 8] (ProcessStore,
      // ProcessLoad), and the collector walks the pair the same way. The
      // offset used to be the pair's upper word, so the second word landed
      // in the next declaration's slot and the collector read the pair one
      // word low; jit_entry_shapes.obs (Applied, Cross) fails on that layout.
      slot_offsets[id] = index - (words - 1) * (long)sizeof(size_t);
      id += words;
    }
  }
  long last_id = -1;
  multimap<long, StackInstr*>::iterator value;
  for(value = values.begin(); value != values.end(); ++value) {
    long id = value->first;
    StackInstr* instr = (*value).second;
    // instance reference
    if(instr->GetOperand2() == INST || instr->GetOperand2() == CLS) {
      instr->SetOperand3(instr->GetOperand() * sizeof(size_t));
    }
    // local reference
    else {
      const auto slot = slot_offsets.find(id);
      if(slot != slot_offsets.end()) {
        instr->SetOperand3(slot->second);
      }
      else {
        if(last_id != id) {
          if(instr->GetType() == LOAD_LOCL_INT_VAR ||
             instr->GetType() == LOAD_CLS_INST_INT_VAR ||
             instr->GetType() == STOR_LOCL_INT_VAR ||
             instr->GetType() == STOR_CLS_INST_INT_VAR ||
             instr->GetType() == COPY_LOCL_INT_VAR ||
             instr->GetType() == COPY_CLS_INST_INT_VAR) {
            index += sizeof(size_t);
          }
          else if(instr->GetType() == LOAD_FUNC_VAR ||
                  instr->GetType() == STOR_FUNC_VAR) {
            index += sizeof(size_t) * 2;
          }
          else {
            index += sizeof(double);
          }
        }
        // the pair's lowest word, as above
        if(instr->GetType() == LOAD_FUNC_VAR || instr->GetType() == STOR_FUNC_VAR) {
          instr->SetOperand3(index - (long)sizeof(size_t));
        }
        else {
          instr->SetOperand3(index);
        }
        last_id = id;
      }
    }
#ifdef _DEBUG_JIT_JIT
    if(instr->GetOperand2() == INST || instr->GetOperand2() == CLS) {
      std::wcout << L"native memory: index=" << instr->GetOperand() << L"; jit index="
        << instr->GetOperand3() << endl;
    }
    else {
      std::wcout << L"native stack: index=" << instr->GetOperand() << L"; jit index="
        << instr->GetOperand3() << endl;
    }
#endif
  }

  // calculate local space (adjust for alignment)
  local_space += index;
  realign_stack = false;
  if(local_space % 16 != 0) {
    local_space += sizeof(size_t);
    realign_stack = true;
  }

#ifdef _DEBUG_JIT_JIT
  std::wcout << L"Local space required: " << local_space << L" byte(s)" << std::endl;
#endif
}

// Whitelist of instructions the ARM64 JIT can safely emit. Must match the
// cases handled by ProcessInstruction (the switch's default fatally exits).
static bool CanJitInstruction(InstructionType type) {
  switch(type) {
    // loads
  case LOAD_CHAR_LIT:
  case LOAD_INT_LIT:
  case LOAD_FLOAT_LIT:
  case NAN_FLOAT:
  case INF_FLOAT:
  case NEG_INF_FLOAT:
  case LOAD_INST_MEM:
  case LOAD_CLS_MEM:
  case LOAD_LOCL_INT_VAR:
  case LOAD_CLS_INST_INT_VAR:
  case LOAD_FLOAT_VAR:
  case LOAD_FUNC_VAR:
    // stores (instance-field ref stores now emit the JIT write barrier, so they
    // are safe under minor GC; see JitArm64::EmitWriteBarrier)
  case STOR_LOCL_INT_VAR:
  case STOR_CLS_INST_INT_VAR:
  case STOR_FLOAT_VAR:
  case STOR_FUNC_VAR:
    // copies
  case COPY_LOCL_INT_VAR:
  case COPY_CLS_INST_INT_VAR:
  case COPY_FLOAT_VAR:
    // int math
  case AND_INT:
  case OR_INT:
  case ADD_INT:
  case SUB_INT:
  case MUL_INT:
  case DIV_INT:
  case MOD_INT:
  case BIT_AND_INT:
  case BIT_OR_INT:
  case BIT_XOR_INT:
  case BIT_NOT_INT:
  case SHL_INT:
  case SHR_INT:
    // int compare
  case LES_INT:
  case GTR_INT:
  case LES_EQL_INT:
  case GTR_EQL_INT:
  case EQL_INT:
  case NEQL_INT:
    // float math
  case ADD_FLOAT:
  case SUB_FLOAT:
  case MUL_FLOAT:
  case DIV_FLOAT:
  case SIN_FLOAT:
  case COS_FLOAT:
  case TAN_FLOAT:
  case ASIN_FLOAT:
  case ACOS_FLOAT:
  case ATAN_FLOAT:
  case ACOSH_FLOAT:
  case ASINH_FLOAT:
  case ATANH_FLOAT:
  case COSH_FLOAT:
  case SINH_FLOAT:
  case TANH_FLOAT:
  case CBRT_FLOAT:
  case LOG_FLOAT:
  case LOG2_FLOAT:
  case LOG10_FLOAT:
  case EXP_FLOAT:
  case TRUNC_FLOAT:
  case GAMMA_FLOAT:
  case ROUND_FLOAT:
  case FLOR_FLOAT:
  case CEIL_FLOAT:
  case SQRT_FLOAT:
  case POW_FLOAT:
  case ATAN2_FLOAT:
  case MOD_FLOAT:
  case RAND_FLOAT:
    // float compare
  case LES_FLOAT:
  case GTR_FLOAT:
  case LES_EQL_FLOAT:
  case GTR_EQL_FLOAT:
  case EQL_FLOAT:
  case NEQL_FLOAT:
    // control flow
  case MTHD_CALL:
  case MTHD_CALL_JIT:
  case DYN_MTHD_CALL:        // P2: function-reference / closure call JIT
  case DYN_MTHD_CALL_JIT:
  case JMP:
  case JMP_TABLE:
  case JMP_TABLE_SLOT:
  case LBL:
  case RTRN:
    // memory allocation
  case NEW_BYTE_ARY:
  case NEW_CHAR_ARY:
  case NEW_INT_ARY:
  case NEW_OBJ_ARY:
  case NEW_FLOAT_ARY:
  case NEW_OBJ_INST:
    // array copy/zero
  case CPY_BYTE_ARY:
  case CPY_CHAR_ARY:
  case CPY_INT_ARY:
  case CPY_FLOAT_ARY:
  case ZERO_BYTE_ARY:
  case ZERO_CHAR_ARY:
  case ZERO_INT_ARY:
  case ZERO_FLOAT_ARY:
    // array access
  case LOAD_BYTE_ARY_ELM:
  case LOAD_CHAR_ARY_ELM:
  case LOAD_INT_ARY_ELM:
  case LOAD_FLOAT_ARY_ELM:
  case STOR_BYTE_ARY_ELM:
  case STOR_CHAR_ARY_ELM:
  case STOR_INT_ARY_ELM:
  case STOR_FLOAT_ARY_ELM:
  case LOAD_ARY_SIZE:
    // traps
  case TRAP:
  case TRAP_RTRN:
    // conversions
  case F2I:
  case I2F:
  case I2S:
  case S2I:
  case F2S:
  case S2F:
    // casting
  case OBJ_TYPE_OF:
  case OBJ_INST_CAST:
    // threading
  case THREAD_JOIN:
  case THREAD_SLEEP:
  case CRITICAL_START:
  case CRITICAL_END:
    // stack
  case SWAP_INT:
  case POP_INT:
  case POP_FLOAT:
    return true;

  default:
    return false;
  }
}

//
// translate bytecode to machine code
//

// OBJECK_JIT_REPORT=1 names every method the JIT hands back to the interpreter,
// and why. One unsupported opcode returns the WHOLE method to the interpreter
// and nothing said so; the opcode number maps to `obc -asm`'s listing.
static bool JitReportEnabled() {
#ifdef _WIN32
  static const bool enabled = []() { size_t len = 0; getenv_s(&len, nullptr, 0, "OBJECK_JIT_REPORT"); return len > 0; }();
#else
  static const bool enabled = getenv("OBJECK_JIT_REPORT") != nullptr;
#endif
  return enabled;
}

// OBJECK_JIT_REPORT=1: at a label every pool register is free, caching a
// local, or holding a value on the working stack. One that is none of these
// was taken and never given back: a leak, which costs nothing until the pool
// runs dry and a later instruction fails the whole compile ("no free integer
// register") far from the instruction that leaked. More than the pool is a
// double release. Report-only: it reads the allocator's lists, emits nothing.
void JitArm64::AuditRegisterPool() {
  if(!JitReportEnabled() || pool_audit_reported || !compile_success) {
    return;
  }
  size_t gp_held = 0, fp_held = 0;
  for(RegInstr* entry : working_stack) {
    if(entry->GetType() == REG_INT) {
      ++gp_held;
    }
    else if(entry->GetType() == REG_FLOAT) {
      ++fp_held;
    }
  }
  const size_t gp = aval_regs.size() + local_reg_cache.size() + gp_held;
  const size_t fp = aval_fregs.size() + local_freg_cache.size() + fp_held;
  if(gp != gp_pool_size || fp != fp_pool_size) {
    std::wcerr << L"[jit] " << method->GetName() << L": register pool out of balance at instruction "
               << (instr_index - 1) << L": " << gp << L" of " << gp_pool_size << L" integer, "
               << fp << L" of " << fp_pool_size << L" float accounted for" << std::endl;
    pool_audit_reported = true;
  }
}

bool JitArm64::Compile(StackMethod* cm)
{
  compile_success = true;
  compile_fail_reason.clear();
  compile_fail_instr = -1;
  pool_audit_reported = false;

  if(!cm->GetNativeCode()) {
    skip_jump = false;
    direct_callee = nullptr;
    fp_callee_saved_used = false;
    fp_callee_used_mask = 0;
    fp_save_indices.clear();
    fp_restore_indices.clear();
    virtual_site = nullptr;
    virtual_sites.clear();
    call_return_type = NIL_TYPE;
    native_result_taken = false;
    frame_size = rec_base = out_base = 0;
    pin_regions.clear();
    instr_index_of.clear();
    pin_exit_stub_offsets.clear();
    active_pin_region = -1;
    pin_count = 0;
    pins_float = false;
    pin_save_base = 0;
    native_entry_offset = -1;
    method = cm;
    // Initialize CBZ/CBNZ optimization tracking
    last_cmp_was_zero = false;
    last_cmp_reg = X0;  // Initialize to a valid register

    // Pre-scan: reject methods the JIT cannot safely compile. The default
    // branch in ProcessInstruction calls exit(1) on any unhandled opcode, so
    // anything not in the supported set below MUST be rejected here.
    // STOR_CLS_INST_INT_VAR / COPY_CLS_INST_INT_VAR are compiled: EmitWriteBarrier
    // covers class field stores.
    // MTHD_CALL and DYN_MTHD_CALL (P2) are supported via ProcessStackCallback
    // + direct JIT-to-JIT calling. STOR_INT_ARY_ELM is safe — integer array
    // stores don't hold references.
    safepoint_lbl_indices.clear();
    for(long i = 0; i < method->GetInstructionCount(); ++i) {
      StackInstr* scan_instr = method->GetInstruction(i);
      if(!CanJitInstruction(scan_instr->GetType())) {
        if(JitReportEnabled()) {
          std::wcerr << L"[jit] " << method->GetName() << L": not compiled -- unsupported opcode "
                     << scan_instr->GetType() << L" at instruction " << i << std::endl;
        }
        return false;
      }
      // DYN_MTHD_CALL return marshalling is driven by operand2 (the func-ref's
      // return MemoryType). A generic func-ref (`(H)~H`) compiled in library
      // mode collapses to NIL_TYPE — indistinguishable from a genuinely void
      // func-ref. JIT'ing such a call when the result IS consumed (e.g.
      // `a[i] := f(x)` in Collection.Map/Filter/Reduce) marshals no value and
      // underflows the working stack -> crash. Reject -> run in the interpreter.
      // Concrete-return func-refs keep a non-NIL operand2 and still JIT. Mirrors
      // the AMD64 guard.
      if((scan_instr->GetType() == DYN_MTHD_CALL || scan_instr->GetType() == DYN_MTHD_CALL_JIT) &&
         scan_instr->GetOperand2() == instructions::MemoryType::NIL_TYPE) {
        if(JitReportEnabled()) {
          std::wcerr << L"[jit] " << method->GetName() << L": not compiled -- function-reference call with an "
                     << L"untyped (generic) result at instruction " << i << std::endl;
        }
        return false;
      }
      // detect loops via backward jumps. On ARM64 a jump's target is keyed on its
      // LBL (JumpTargetLabelIndex; see the jump backpatch).
      // A target earlier than the jump is a loop back-edge; its target label is a
      // loop header and is the only kind of label that needs a safepoint poll.
      if(scan_instr->GetType() == JMP) {
        const long target_index = scan_instr->JumpTargetLabelIndex();
        if(target_index < i) {
          safepoint_lbl_indices.insert(target_index);
        }
      }
    }

    // frame->mem-dependent traps can't run from JIT code (null frame in the
    // trap callback; locals live in native stack slots)
    if(HasFrameDependentTrap(method)) {
      if(JitReportEnabled()) {
        std::wcerr << L"[jit] " << method->GetName() << L": not compiled -- a trap that reads the "
                   << L"interpreter frame" << std::endl;
      }
      return false;
    }

#ifdef _DEBUG_JIT_JIT
    const long cls_id = method->GetClass()->GetId();
    const long mthd_id = method->GetId();
    std::wcout << L"---------- Compiling Native Code: method_id=" << cls_id << L","
      << mthd_id << L"; mthd_name='" << method->GetName() << L"'; params="
      << method->GetParamCount() << L" ----------" << std::endl;
#endif

    code = (uint32_t*)malloc(BUFFER_SIZE);
    code_buf_max = BUFFER_SIZE;

    ints = new int64_t[MAX_INTS];
    float_consts = new double[MAX_DBLS];

    local_space = floats_index = instr_index = code_index = epilog_index = instr_count = 0;
    float_consts[floats_index++] = 0.0;

    // GC roots phase 4: the map that types the working stack at every spill
    // site. A map that does not build leaves every spilled value a reference.
    ref_map = RefMap::Build(program, method);
    ref_map_ip = -1;
    spill_sites = spill_refs = spill_vals = spill_unknown = spill_mismatch = spill_andor = 0;

    // General-purpose pool, handed out from the back: X0-X7 first, then
    // X12-X15 (F4 on ARM64). All twelve are caller-saved, and every path that
    // calls out spills whatever pool register the working stack holds
    // (ProcessStackCallback, EmitWriteBarrier, the libc calls) or runs with
    // nothing live (the safepoint poll, at a label), so the four new ones
    // need no save. X9-X11 stay scratch (the constant pool, callbacks, the
    // poll) and X19 holds &stw_active. The backend does not spill, so the
    // pool's size is the number of temporaries an expression may hold before
    // the method falls back to the interpreter: the bytecode pushes every
    // term of a chain before its first operation, so this raises the chain
    // an expression may carry from eight terms to twelve.
    aval_regs.push_back(new RegisterHolder(X15, false));
    aval_regs.push_back(new RegisterHolder(X14, false));
    aval_regs.push_back(new RegisterHolder(X13, false));
    aval_regs.push_back(new RegisterHolder(X12, false));
    aval_regs.push_back(new RegisterHolder(X7, false));
    aval_regs.push_back(new RegisterHolder(X6, false));
    aval_regs.push_back(new RegisterHolder(X5, false));
    aval_regs.push_back(new RegisterHolder(X4, false));
    aval_regs.push_back(new RegisterHolder(X3, false));
    aval_regs.push_back(new RegisterHolder(X2, false));
    aval_regs.push_back(new RegisterHolder(X1, false));
    aval_regs.push_back(new RegisterHolder(X0, false));


    // floating point registers
    // D8-D15 are callee-saved (will be saved/restored in prolog/epilog)
    aval_fregs.push_back(new RegisterHolder(D15, true));
    aval_fregs.push_back(new RegisterHolder(D14, true));
    aval_fregs.push_back(new RegisterHolder(D13, true));
    aval_fregs.push_back(new RegisterHolder(D12, true));
    aval_fregs.push_back(new RegisterHolder(D11, true));
    aval_fregs.push_back(new RegisterHolder(D10, true));
    aval_fregs.push_back(new RegisterHolder(D9, true));
    aval_fregs.push_back(new RegisterHolder(D8, true));
    // D0-D7 are caller-saved (no save/restore needed)
    aval_fregs.push_back(new RegisterHolder(D7, true));
    aval_fregs.push_back(new RegisterHolder(D6, true));
    aval_fregs.push_back(new RegisterHolder(D5, true));
    aval_fregs.push_back(new RegisterHolder(D4, true));
    aval_fregs.push_back(new RegisterHolder(D3, true));
    aval_fregs.push_back(new RegisterHolder(D2, true));
    aval_fregs.push_back(new RegisterHolder(D1, true));
    aval_fregs.push_back(new RegisterHolder(D0, true));
    gp_pool_size = aval_regs.size();
    fp_pool_size = aval_fregs.size();
#ifdef _DEBUG_JIT_JIT
    std::wcout << L"Compiling code for AArch64 architecture..." << std::endl;
#endif

    // process offsets
    ProcessIndices();

    // F3: the loops' pinned locals (needs the slots ProcessIndices just assigned)
    // and, below, the save slots they cost in the frame
    PlanPinRegions();
    if(pins_float) {
      // D12-D15 hold pinned Floats for the method: out of the pool, and the
      // D8-D15 save (which covers them) stays
      for(size_t k = 0; k < aval_fregs.size(); ) {
        const Register r = aval_fregs[k]->GetRegister();
        if(r >= PinFloatRegister(0) && r < PinFloatRegister(PIN_FREG_COUNT)) {
          delete aval_fregs[k];
          aval_fregs.erase(aval_fregs.begin() + k);
        }
        else {
          ++k;
        }
      }
      fp_pool_size = aval_fregs.size();
      fp_callee_saved_used = true;
      for(const PinRegion& region : pin_regions) {
        for(size_t k = 0; k < region.fslots.size(); ++k) {
          fp_callee_used_mask |= 1u << (PinFloatRegister((int)k) - D8);
        }
      }
    }

    // The frame above the locals (JIT_CALLING_CONVENTION_DESIGN.md section 12):
    // the frame record block a native entry builds, then the outgoing area for
    // the method's native call sites, sized for the widest (its arguments, the
    // receiver and, for a func-ref call, the func-ref word). Both start past
    // the last word RegisterRoot zeroes (local_space + 8, or + 16 when the
    // frame was realigned) and past the locals the collector walks, so neither
    // the zeroing nor the collector sees them. X19's save slot stays the
    // frame's top word.
    rec_base = local_space + 32;
    out_base = rec_base + REC_SIZE;
    long out_words = 0;
    for(long i = 0; i < method->GetInstructionCount(); ++i) {
      StackInstr* si = method->GetInstruction(i);
      long words = 0;
      if(si->GetType() == MTHD_CALL || si->GetType() == MTHD_CALL_JIT) {
        StackMethod* callee = program->GetClass(si->GetOperand())->GetMethod(si->GetOperand2());
        if(callee) {
          words = callee->GetParamCount() + 1;
        }
      }
      else if(si->GetType() == DYN_MTHD_CALL || si->GetType() == DYN_MTHD_CALL_JIT) {
        words = si->GetOperand() + 2;
      }
      if(words > out_words) {
        out_words = words;
      }
    }
    long out_bytes = out_words * (long)sizeof(size_t);
    while(out_bytes % 16 != 0) {
      out_bytes += 8;
    }
    // X19's save slot is the frame's top word (frame_size - 8); the word under
    // it keeps the size a multiple of 16. The frame used to add RED_ZONE (256
    // bytes) here instead: slack above the outgoing area that nothing
    // addressed, 256 of a small method's 600 bytes.
    // The pinned loops' callee-saved registers are saved just below it, one word
    // each (X20 first, nearest X19's slot); the total stays a multiple of 16.
    long top_words = 1 + pin_count;
    if(top_words % 2 != 0) {
      ++top_words;
    }
    frame_size = out_base + out_bytes + top_words * (long)sizeof(size_t);
    pin_save_base = frame_size - 2 * (long)sizeof(size_t);
    // every slot is addressed with a scaled 12-bit immediate from SP
    if(frame_size > 32000) {
      if(JitReportEnabled()) {
        std::wcerr << L"[jit] " << method->GetName() << L": not compiled -- a frame of " << frame_size << L" bytes" << std::endl;
      }
      CompileFailed(L"a frame of " + std::to_wstring(frame_size) + L" bytes, past the 12-bit SP offsets");
    }

    // The two entries (EmitNativePrologue): the bridge entry at offset 0,
    // then the native entry, meeting at RegisterRoot. `top` addresses the
    // arguments for ProcessParameters and is held across both. A method whose
    // result is a func-ref, two words, has the bridge entry only.
    RegisterHolder* top_holder = GetRegister();
    const Register top = top_holder->GetRegister();
    long join_patch = -1;
    EmitBridgePrologue(method->GetParamCount(), top, join_patch);
    if(method->GetReturn() != FUNC_TYPE) {
      EmitNativePrologue(method->GetParamCount(), top);
    }
    PatchBranch(join_patch, code_index);

    // register root
    RegisterRoot();

    // translate parameters
    ProcessParameters(method->GetParamCount(), top);
    ReleaseRegister(top_holder);

    // tranlsate program
    ProcessInstructions();

    if(compile_success) {
      // RTRN emits the epilogue, and with it the error handlers and the teardown
      // they branch to. A method with no RTRN -- a tail call the optimizer turned
      // into a loop ends in its backward branch -- had none, so epilog_index
      // stayed 0 and every error exit branched into the method's own prologue
      // (#1269). Emit one after the body; nothing falls through to it.
      if(epilog_index == 0) {
        Epilog();
      }

      // F3: a jump that leaves a pinned loop goes through a stub that stores the
      // pinned locals first; the stubs sit after the method body
      EmitPinExitStubs();

      // the bounds guards' cold stubs (after the epilogue, so epilog_index is set)
      EmitBoundsStubs();

      // Everything is emitted, and nothing below adds a word. Every branch that
      // is patched from here on, and every one patched so far, has both ends
      // inside the method, so its displacement is at most code_index words
      // either way. B.cond, CBZ and CBNZ carry a signed 19-bit word
      // displacement, and each patch masks it to 19 bits: one word further and
      // a guard's forward branch to its handler or stub, or a conditional jump
      // over a large body, wrapped to a backward branch into the middle of the
      // method. Such a method is not compiled; the interpreter runs it.
      if(code_index > MAX_CODE_WORDS) {
        CompileFailed(CodeTooLargeReason());
      }
    }

    if(!compile_success) {
      if(JitReportEnabled()) {
        // the instruction that failed, its opcode (as `obc -asm` numbers it) and why
        std::wcerr << L"[jit] " << method->GetName() << L": compile failed at instruction " << compile_fail_instr;
        if(compile_fail_instr >= 0 && compile_fail_instr < method->GetInstructionCount()) {
          std::wcerr << L" (opcode " << method->GetInstruction(compile_fail_instr)->GetType() << L")";
        }
        std::wcerr << L" -- " << (compile_fail_reason.empty() ? std::wstring(L"no reason recorded") : compile_fail_reason)
                   << std::endl;
      }
      free(code);
      code = nullptr;

      delete[] ints;
      ints = nullptr;

      delete[] float_consts;
      float_consts = nullptr;

      local_reg_cache.clear();
      local_freg_cache.clear();

      ReleaseVirtualSites();
      delete ref_map;
      ref_map = nullptr;
      return false;
    }

    // phase 2: a method that never took D8-D15 need not save and restore
    // them. The save block and every restore block (one per RTRN) become a
    // branch over their own eight words; nothing jumps into either.
    if(!fp_callee_saved_used && !fp_save_indices.empty()) {
#ifdef _DEBUG_JIT_JIT
      std::wcout << L"  [D8-D15 save and restore skipped: the pool never reached them]" << std::endl;
#endif
      for(const long save_index : fp_save_indices) {
        code[(size_t)save_index] = 0x14000008;                // b +8
      }
      for(const long restore_index : fp_restore_indices) {
        code[(size_t)restore_index] = 0x14000008;
      }
    }
    else if(fp_callee_saved_used && fp_callee_used_mask != 0xFFu) {
      // Some of D8-D15 are used: keep those saves and restores, turn the others
      // into nops. Every call pays for each store and load that stays, and a
      // method that pins one float (or takes one pool register) used to pay
      // for all eight.
      for(int i = 0; i < JitFrameLayout::SAVE_AREA_WORDS; ++i) {
        if((fp_callee_used_mask & (1u << i)) == 0) {
          for(const long save_index : fp_save_indices) {
            code[(size_t)(save_index + i)] = 0xD503201F;       // nop
          }
          for(const long restore_index : fp_restore_indices) {
            code[(size_t)(restore_index + i)] = 0xD503201F;
          }
        }
      }
    }

    // update jump addresses
    unordered_map<long, StackInstr*>::iterator jmp_iter;
    for(jmp_iter = jump_table.begin(); jmp_iter != jump_table.end(); ++jmp_iter) {
      StackInstr* instr = jmp_iter->second;
      const long src_offset = jmp_iter->first - 1;
      const long dest_index = instr->JumpTargetLabelIndex();
      long dest_offset = method->GetInstruction(dest_index)->GetOffset();
      // F3: an exit jump lands on its stub; a jump from inside a pinned loop to
      // the loop's header skips the entry loads
      auto stub = pin_exit_stub_offsets.find(jmp_iter->first);
      if(stub != pin_exit_stub_offsets.end()) {
        dest_offset = stub->second;
      }
      else if(!pin_regions.empty()) {
        auto src_index = instr_index_of.find(instr);
        if(src_index != instr_index_of.end()) {
          const int region = PinRegionContaining(src_index->second);
          if(region >= 0 && dest_index == pin_regions[region].header) {
            dest_offset = pin_regions[region].loop_offset;
          }
        }
      }
      const long offset = dest_offset - src_offset;

      // unconditional jump
      if(code[src_offset] == B_INSTR) {
        if(offset < 0) {
          uint32_t value = 0x17000000;
          value |= offset & 0x00ffffff;
          code[src_offset] = value;
        }
        else {
          code[src_offset] |= offset;
        }
      }
      // conditional jump
      else {
        if(offset < 0) {
          code[src_offset] |= 0xFFFFE0;
          code[src_offset] ^= (abs(offset) - 1) << 5;
        }
        else {
          code[src_offset] |= offset << 5;
        }
      }

#ifdef _DEBUG_JIT_JIT
      std::wcout << L"jump update: src=" << src_offset << L"; dest=" << dest_offset << endl;
#endif
    }

    // F8: each table entry is the target's byte offset relative to its table
    for(const TableEntry& entry : table_entries) {
      const long dest_offset = method->GetInstruction(entry.target_index)->GetOffset();
      const int32_t rel = (int32_t)((dest_offset - entry.table_offset) * 4);
      code[entry.entry_offset] = (uint32_t)rel;
    }

    // update error return codes
    for(size_t i = 0; i < deref_offsets.size(); ++i) {
      const long index = deref_offsets[i];
      const long offset = epilog_index - index + 1;
      code[index] |= (offset & 0x7FFFF) << 5;  // imm19 (bits 23:5); mask so a backward (negative) branch doesn't corrupt the opcode/cond bits
    }

    for(size_t i = 0; i < div_by_zero_offsets.size(); ++i) {
      const long index = div_by_zero_offsets[i];
      const long offset = epilog_index - index + 7;
      code[index] |= (offset & 0x7FFFF) << 5;  // imm19 (bits 23:5); mask so a backward (negative) branch doesn't corrupt the opcode/cond bits
    }

    // A bridge call's status (#925) branches to the TEARDOWN, not to a handler
    // of its own: X0 already holds the status, which is all a handler would
    // set. The teardown is epilog_index + 10 -- the four handlers above are at
    // +1, +3, +5, +7, each a one-instruction move followed by a one-instruction
    // branch, then `mov x0, 0` at +9. Adding a handler instead would have
    // shifted all ten of those hand-computed numbers, on the backend that
    // cannot be exercised locally.
    for(size_t i = 0; i < bridge_status_offsets.size(); ++i) {
      const long index = bridge_status_offsets[i];
      const long offset = epilog_index - index + 10;
      code[index] |= (offset & 0x7FFFF) << 5;  // imm19 (bits 23:5), as above
    }

    // update consts pools
    int ints_index = 0;
    unordered_map<size_t, size_t> int_pool_cache;
    multimap<size_t, size_t>::iterator int_pool_iter = const_int_pool.begin();
    for(; int_pool_iter != const_int_pool.end(); ++int_pool_iter) {
      const int64_t const_value = int_pool_iter->first;
      const int64_t src_offset = int_pool_iter->second;

      // 12-bit max for ldr offset
      if(ints_index >= MAX_INTS) {
        free(code);
        code = nullptr;

        delete[] ints;
        ints = nullptr;

        delete[] float_consts;
        float_consts = nullptr;

        ReleaseVirtualSites();
        return false;
      }

#ifdef _DEBUG_JIT_JIT
      assert(ints_index < MAX_INTS);
#endif

      unordered_map<size_t, size_t>::iterator int_pool_found = int_pool_cache.find(const_value);
      if(int_pool_found != int_pool_cache.end()) {
        code[src_offset] |= int_pool_found->second << 10;
      }
      else {
        code[src_offset] |= ints_index << 10;
        int_pool_cache.insert(pair<size_t, size_t>(const_value, ints_index));
        ints[ints_index++] = const_value;
      }
    }

#ifdef _DEBUG_JIT_JIT
    std::wcout << L"------------------------" << std::endl;
    std::wcout << L"int const pool: size=" << int_pool_cache.size() << L" ["
          << int_pool_cache.size() * sizeof(size_t) << L" of " << sizeof(size_t) * MAX_INTS << L" byte(s)]" << std::endl;
    std::wcout << L"Caching JIT code: actual=" << code_index << L", buffer=" << code_buf_max << L" byte(s)" << std::endl;
#endif

    // OBJECK_JIT_REPORT: what the spill sites did with the map (GC roots
    // phase 4). "mismatch" counts sites where the map and the working stack
    // did not line up and every value went to a reference slot.
    if(JitReportEnabled() && spill_sites > 0) {
      std::wcerr << L"[jit] " << method->GetName() << L": spills sites=" << spill_sites << L" ref=" << spill_refs
                 << L" val=" << spill_vals << L" unknown=" << spill_unknown << L" mismatch=" << spill_mismatch
                 << L" andor=" << spill_andor << (ref_map && ref_map->ok ? L"" : L" (no map)") << std::endl;
    }
    delete ref_map;
    ref_map = nullptr;

    // store compiled code
    // the method's inline caches go with its code
    NativeCode* native_code = new NativeCode(page_manager->GetPage(code, static_cast<int>(code_index)), code_index, ints, float_consts, native_entry_offset);
    native_code->SetVirtualSites(virtual_sites);
    method->SetNativeCode(native_code);

    free(code);
    code = nullptr;

    compile_success = true;
  }

  return compile_success;
}

/**
 * JitRuntime class
 */
StackProgram* JitRuntime::program;

void JitRuntime::Initialize(StackProgram* p)
{
  program = p;
}

// Executes machine code
long JitRuntime::Execute(StackMethod* method, size_t* inst, size_t* op_stack, size_t* stack_pos,
                          StackFrame** call_stack, long* call_stack_pos, StackFrame* frame)
{
  const int32_t cls_id = static_cast<int>(method->GetClass()->GetId());
  const int32_t mthd_id = static_cast<int>(method->GetId());
  NativeCode* native_code = method->GetNativeCode();
  int64_t* int_consts = native_code->GetInts();

#ifdef _DEBUG_JIT_JIT
  size_t code_size = native_code->GetSize();
  std::wcout << L"=== MTHD_CALL (native): id=" << cls_id << L"," << mthd_id << L"; name='" << method->GetName()
        << L"'; self=" << inst << L"(" << (size_t)inst << L"); stack=" << op_stack << L"; stack_pos="
        << (*stack_pos) << L"; params=" << method->GetParamCount() << L"; code=" << (size_t *)native_code->GetCode() << L"; code_index="
        << code_size << L" ===" << std::endl;
  assert((*stack_pos) >= method->GetParamCount());
#endif

  // create function
  uint32_t* code = native_code->GetCode();
  jit_fun_ptr jit_fun = (jit_fun_ptr)code;

  // execute
  const long rtrn_value = jit_fun(cls_id, mthd_id, method->GetClass()->GetClassMemory(), inst, op_stack, stack_pos,
                                  call_stack, call_stack_pos, &(frame->jit_mem), &(frame->jit_offset), int_consts);

#ifdef _DEBUG_JIT_JIT
  std::wcout << L"JIT return: " << rtrn_value << endl;
#endif

   return rtrn_value;
}

/**
 * Manage executable buffers of memory
 */
PageManager::PageManager()
{
  for(int i = 0; i < 4; ++i) {
    holders.push_back(new PageHolder(PAGE_SIZE * (i + 1)));
  }
}

PageManager::~PageManager()
{
  while(!holders.empty()) {
    PageHolder* tmp = holders.front();
    holders.erase(holders.begin());
    // delete
    delete tmp;
    tmp = nullptr;
  }
}

uint32_t* PageManager::GetPage(uint32_t* code, int32_t size)
{
  // Serialize concurrent JIT code-page allocation across mutator threads: the
  // page_manager singleton's `holders` vector and per-holder bump index are
  // shared, so unsynchronized GetPage calls (several threads compiling different
  // methods at once) corrupt the code pages. See the AMD64 GetPage for detail.
  static std::mutex page_mutex;
  std::lock_guard<std::mutex> lock(page_mutex);

  bool placed = false;

  uint32_t* temp = nullptr;
  for(size_t i = 0; !placed && i < holders.size(); ++i) {
    PageHolder* holder = holders[i];
    if(holder->CanAddCode(size)) {
      temp = holder->AddCode(code, size);
      placed = true;
    }
  }

  if(!placed) {
    PageHolder* buffer = new PageHolder(size);
    temp = buffer->AddCode(code, size);
    holders.push_back(buffer);
  }

  return temp;
}

/**
 * PageHolder class
 */
uint32_t* PageHolder::AddCode(uint32_t* code, int32_t size) {
  // get index into buffer
  uint32_t* temp = buffer + index;

  // copy and flush instruction cache
  const uint32_t byte_size = size * sizeof(uint32_t);

#ifdef _OSX
  pthread_jit_write_protect_np(false);
#endif

  memcpy(temp, code, byte_size);

#if defined(_OSX)
  __clear_cache((char*)temp, (char*)temp + byte_size);
#elif defined(_M_ARM64)
  if(!FlushInstructionCache(GetCurrentProcess(), temp, byte_size)) {
    wcerr << L">>> Unable to flush instruction cache! <<<" << std::endl;
    VmExit(1);
  }
#else
  __builtin___clear_cache((char*)temp, (char*)temp + byte_size);
#endif

#ifdef _OSX
  pthread_jit_write_protect_np(true);
#endif

  index += size;
  available -= byte_size;

  return temp;
}