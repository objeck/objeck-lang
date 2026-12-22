/**
 * JIT compiler for ARMv8 architecture (Apple Silicon and Linux ARM 64-bit)
 *
 * Copyright (c) 2020-2023, Randy Hollines
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 * - Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 * - Redistributions in binary form must reproduce the above copyrightx
 * notice, this list of conditions and the following disclaimer in
 * the documentation and/or other materials provided with the distribution.
 * - Neither the name of the Objeck team nor the names of its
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
 */

#pragma once

#include "../jit_common.h"
#include "../jit_frame_layout.h"
#include <unordered_set>

using namespace std;

namespace Runtime {
  // The frame layout (TMP_LR .. JIT_OFFSET, the TMP_D*/TMP_X* spill slots,
  // the SAVE_D* area, RED_ZONE and the REC_* record block) lives in
  // ../jit_frame_layout.h, shared with the collector.

  // buffer sizes
#define MAX_INTS 128
#define MAX_DBLS 256
#define BUFFER_SIZE 512
#define PAGE_SIZE 4096

  // The most words of machine code a compiled method may have. B.cond, CBZ and
  // CBNZ reach a signed 19-bit word displacement, -262144 .. +262143. A branch
  // and its target both lie inside the method, so no displacement exceeds the
  // method's length in words: at or under this bound every one of them fits,
  // wherever the two ends are. That covers the guards (Nil, bounds, divide by
  // zero, a bridge call's status), whose handlers and stubs sit at the end of
  // the method, and the conditional jumps of the program itself. A method that
  // comes out longer (1 MiB of code) is left to the interpreter; see Compile().
#define MAX_CODE_WORDS 262143

#define B_INSTR 0x14000000

  // register type
  enum RegType {
    IMM_INT = -4000,
    REG_INT,
    MEM_INT,
    IMM_FLOAT,
    REG_FLOAT,
    MEM_FLOAT,
  };

  // general and float registers
  enum Register {
    X0 = 0,
    X1,
    X2,
    X3,
    X4,
    X5,
    X6,
    X7,
    XS0,
    X9,
    X10,
    X11,
    X12,
    X13,
    X14,
    X15,
    XS1,
    XS2,
    XS3,
    X19,
    X20,
    X21,
    X22,
    X23,
    X24,
    X25,
    X26,
    X27,
    X28,
    FP,
    LR,
    SP,
    // floating point
    D0 = 0,
    D1,
    D2,
    D3,
    D4,
    D5,
    D6,
    D7,
    D8,
    D9,
    D10,
    D11,
    D12,
    D13,
    D14,
    D15
  };

  /**
   * RegisterHolder class
   */
  class RegisterHolder {
    Register reg;
    bool is_float;

  public:
    RegisterHolder(Register r, bool f) {
      reg = r;
      is_float = f;
    }

    ~RegisterHolder() {
    }

    Register GetRegister() {
      return reg;
    }

    inline bool IsDouble() {
      return is_float;
    }
  };

  /**
   * RegInstr class
   */
  class RegInstr {
    RegType type;
    size_t operand;
    RegisterHolder* holder;
    StackInstr* instr;

  public:
    RegInstr(RegisterHolder* h) {
      if(h->IsDouble()) {
        type = REG_FLOAT;
      }
      else {
        type = REG_INT;
      }
      holder = h;
      instr = nullptr;
    }

    RegInstr(double* da) {
      type = IMM_FLOAT;
      operand = (size_t)da;
      holder = nullptr;
      instr = nullptr;
    }

    RegInstr(RegType t, size_t o) {
      type = t;
      operand = o;
    }

    RegInstr(StackInstr* si) {
      switch(si->GetType()) {
      case LOAD_INT_LIT:
          type = IMM_INT;
          operand = si->GetInt64Operand();
          break;

      case LOAD_CHAR_LIT:
        type = IMM_INT;
        operand = si->GetOperand();
        break;

      case LOAD_CLS_MEM:
        type = MEM_INT;
        operand = CLASS_MEM;
        break;

      case LOAD_INST_MEM:
        type = MEM_INT;
        operand = INSTANCE_MEM;
        break;

      case LOAD_LOCL_INT_VAR:
      case LOAD_CLS_INST_INT_VAR:
      case STOR_LOCL_INT_VAR:
      case STOR_CLS_INST_INT_VAR:
      case LOAD_FUNC_VAR:
      case STOR_FUNC_VAR:
      case COPY_LOCL_INT_VAR:
      case COPY_CLS_INST_INT_VAR:
        type = MEM_INT;
        operand = si->GetOperand3();
        break;

      case LOAD_FLOAT_VAR:
      case STOR_FLOAT_VAR:
      case COPY_FLOAT_VAR:
        type = MEM_FLOAT;
        operand = si->GetOperand3();
        break;

      default:
        throw runtime_error("Invalid load instruction!");
        break;
      }
      instr = si;
      holder = nullptr;
    }

    ~RegInstr() {
    }

    StackInstr* GetInstruction() {
      return instr;
    }

    RegisterHolder* GetRegister() {
      return holder;
    }

    void SetType(RegType t) {
      type = t;
    }

    RegType GetType() {
      return type;
    }

    size_t GetOperand() {
      return operand;
    }
  };

  /**
   * Manage executable buffers of memory
   */
  class PageHolder {
    uint32_t* buffer;
    uint32_t available, index, total_alloc_size;

  public:
    PageHolder(int32_t size) {
      index = 0;

      const uint32_t byte_size = size * sizeof(uint32_t);
      int factor = byte_size / PAGE_SIZE + 1;
      const uint32_t alloc_size = PAGE_SIZE * factor;

#if defined(_M_ARM64)
      buffer = (uint32_t*)VirtualAlloc(nullptr, alloc_size, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
      if(!buffer) {
        std::wcerr << L"unable virtualalloc!" << std::endl;
        VmExit(1);
      }
#elif defined(_OSX)
      buffer = (uint32_t*)mmap(nullptr, alloc_size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_JIT, 0, 0);
      if(buffer == MAP_FAILED) {
        cerr << "unable to mmap!" << endl;
        VmExit(1);
      }
#else
      buffer = (uint32_t*)mmap(nullptr, alloc_size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, 0, 0);
      if(buffer == MAP_FAILED) {
        cerr << "unable to mmap!" << endl;
        VmExit(1);
      }
#endif

      available = alloc_size;
      total_alloc_size = alloc_size;
    }

    ~PageHolder() {
#if defined(_M_ARM64)
      VirtualFree(buffer, 0, MEM_RELEASE);
#else
      munmap(buffer, total_alloc_size);
#endif
      buffer = nullptr;
    }

    inline bool CanAddCode(int32_t size) {
      const int32_t size_diff = available - size * sizeof(uint32_t);
      if(size_diff > 0) {
        return true;
      }

      return false;
    }

    uint32_t* AddCode(uint32_t* code, int32_t size);
  };

  class PageManager {
    vector<PageHolder*> holders;

  public:
    PageManager();
    ~PageManager();

    uint32_t* GetPage(uint32_t* code, int32_t size);
  };

  /**
   * JitArm64 class
   */
  class JitArm64 : public JitCompiler {
    static PageManager* page_manager;
    deque<RegInstr*> working_stack;
    vector<RegisterHolder*> aval_regs;
    list<RegisterHolder*> used_regs;
    vector<RegisterHolder*> aval_fregs;
    list<RegisterHolder*> used_fregs;
    unordered_map<long, StackInstr*> jump_table;
    // F8: a select's jump table -- each 32-bit entry is patched with the
    // target's byte offset relative to the table's own start (ProcessJumpTable)
    struct TableEntry { long entry_offset; long table_offset; long target_index; };
    std::vector<TableEntry> table_entries;
    std::vector<StackInstr*> synthetic_jumps;   // the tables' default-arm jumps, owned here
    multimap<size_t, size_t> const_int_pool;
    vector<long> deref_offsets;          // -1
    // Each array bounds guard (CheckArrayBounds): the code index of its two
    // b.cond words and the registers holding the index and the element count at
    // the branch. The branches go to a per-guard cold stub (EmitBoundsStubs)
    // that reports both numbers before the method returns its -2/-3 status.
    struct BoundsSite {
      long less_index;
      long greater_index;
      Register index_reg;
      Register size_reg;
    };
    vector<BoundsSite> bounds_sites;
    vector<long> div_by_zero_offsets;    // code -4
    // A bridge call that reported an error (#925). Not tied to one code: the
    // status is whatever StackCallbackBody returned, already in X0.
    vector<long> bridge_status_offsets;
    long local_space;
    bool realign_stack;
    StackMethod* method;
    int32_t instr_count;
    uint32_t* code;
    long code_index;
    long epilog_index;
    int64_t* ints;
    double* float_consts;
    long floats_index;
    long instr_index;
    long code_buf_max;
    bool compile_success;
    // Why the compile failed, for OBJECK_JIT_REPORT=1: the first reason given
    // to CompileFailed and the instruction being translated then
    std::wstring compile_fail_reason;
    long compile_fail_instr;
    // The register pool's size once set up, so AuditRegisterPool can find a
    // holder that was taken and never given back (a leak) or given back twice
    size_t gp_pool_size;
    size_t fp_pool_size;
    bool pool_audit_reported;
    // set around ProcessStackCallback for a MTHD_CALL whose callee is bound at
    // compile time: the callback goes to JitCompiler::JitDirectCall with this
    // StackMethod* in place of the opcode
    StackMethod* direct_callee;
    // a `virtual` or func-ref call site's inline cache, set around
    // ProcessStackCallback like direct_callee; the method's NativeCode owns
    // every site once it is compiled
    JitVirtualSite* virtual_site;
    std::vector<JitVirtualSite*> virtual_sites;
    // the call's result type, and whether a native site already put the
    // result on the working stack (ProcessReturnParameters skips it then)
    MemoryType call_return_type;
    bool native_result_taken;
    // SP-relative: the frame's size (sub sp at entry, add sp at exit), the
    // frame record block and the outgoing area; the native entry's
    // instruction offset, or -1 when the method has the bridge entry only
    long frame_size;
    long rec_base;
    long out_base;
    long native_entry_offset;
    bool skip_jump;
    // phase 2: the prologue's D8-D15 save and each epilogue's restore are
    // patched into a branch over themselves when no callee-saved float
    // register was ever taken from the pool (set in GetFpRegister). Every
    // RTRN emits its own epilogue, so every restore block is recorded.
    bool fp_callee_saved_used;
    // which of D8-D15 the method really uses (bit i is D8+i): the prologue saves, and every
    // epilogue restores, only those. A method that pins one float, or takes one pool
    // register, used to pay for all eight on every call.
    unsigned fp_callee_used_mask;
    std::vector<long> fp_save_indices;   // one per prologue
    std::vector<long> fp_restore_indices;
    // instruction indices of loop-header labels (back-edge targets); only these
    // labels need a GC safepoint poll — if/else merge labels are skipped.
    unordered_set<long> safepoint_lbl_indices;

    // F3 (docs/JIT_LOOP_LOCALS_DESIGN.md, phase 4c): the hottest integer locals
    // of each loop live in the callee-saved X20-X27 for the loop's extent. A
    // region is a maximal loop [header, end] (header = the back-edge target, the
    // instruction the poll is emitted at; end = the last back-edge). slots are
    // frame offsets (operand3), one per register; loop_offset is where a jump
    // from inside the loop lands, past the entry loads.
    struct PinRegion {
      long header;
      long end;
      long loop_offset;
      std::vector<long> slots;
      std::vector<long> fslots;   // frame offsets of the pinned Float locals, one per D12-D15
    };
    static const int PIN_REG_COUNT = 8;
    static const int PIN_FREG_COUNT = 4;
    std::vector<PinRegion> pin_regions;
    int active_pin_region;                 // region being emitted, -1 outside any
    int pin_count;                         // registers some region pins: the prologue saves X20..X20+pin_count-1
    bool pins_float;                       // some region pins Floats: D12-D15 are out of the pool and the D8-D15 save stays
    long pin_save_base;                    // frame offset of the first save slot; slot i is at pin_save_base - 8 * i
    std::unordered_map<StackInstr*, long> instr_index_of;
    std::unordered_map<long, long> pin_exit_stub_offsets;   // a jump's code index -> its exit stub's offset

    static Register PinRegister(int i) {
      return (Register)(X20 + i);
    }
    static Register PinFloatRegister(int i) {
      return (Register)(D12 + i);   // callee-saved: the prologue's D8-D15 save covers them
    }
    bool PinnedFloatSlot(long offset, int& reg_index);
    void PlanPinRegions();
    int PinRegionStartingAt(long header_index);
    int PinRegionContaining(long instr_idx);
    bool PinnedSlot(long offset, int& reg_index);
    void EmitPinEntry(int region);
    void EmitPinWriteBack(int region);
    void EmitPinExitStubs();
    void EmitBoundsStubs();
    void EmitPinSave(bool store);

    // GC roots phase 4 (docs/GC_ROOTS_DESIGN.md): the method's reference map
    // (ref_map.h), built once per compile, types each value the working
    // stack holds at a spill site, and the value goes to a TMP_VAL_* slot
    // only when the map proves it an Int there (SpillPending). ref_map_ip is
    // the instruction ProcessInstructions is emitting, the map's index.
    RefMap* ref_map;
    long ref_map_ip;
    // what the spills did, for OBJECK_JIT_REPORT
    long spill_sites, spill_refs, spill_vals, spill_unknown, spill_mismatch, spill_andor;
    struct PendingSpill {
      Register reg;
      long offset;
      bool is_ref;
      bool andor;   // the and/or temp's copy (GC roots phase 5), not a pending register
    };
    // a caller-saved float parked in a callee-saved register across a libm call
    struct ParkedFp {
      Register reg;
      RegisterHolder* park;
    };
    bool SpillPending(long popped, long keep, bool fp_slots, std::vector<PendingSpill>& regs,
                      std::vector<PendingSpill>& fregs, std::vector<ParkedFp>& parked, const wchar_t* what,
                      bool gc_point);
    void ReloadPending(const std::vector<PendingSpill>& regs, const std::vector<PendingSpill>& fregs,
                       std::vector<ParkedFp>& parked);
    // CBZ/CBNZ optimization: track last comparison
    bool last_cmp_was_zero;
    Register last_cmp_reg;

    // local variable register cache: keeps registers live after store
    // to avoid redundant reloads. Evicted on demand when pool is empty.
    unordered_map<long, RegisterHolder*> local_reg_cache;
    unordered_map<long, RegisterHolder*> local_freg_cache;

    // setup and teardown
    void EmitFrameEntry(bool bridge);
    void EmitFpSaveBlock();
    void EmitBridgePrologue(long params, Register top, long& join_patch);
    void EmitNativePrologue(long params, Register top);
    void Epilog();
    void EmitReturnValue();
    void MarshalOutArgs(long params);
    void EmitNativeCallSite(long instr_id, StackInstr* instr, long instr_index, long params);
    void EmitNativeCall(long self_offset, Register entry, std::vector<long>& slow_patches, long& error_patch, long& done_patch);
    void EmitBridgeCall(long instr_id, StackInstr* instr, long instr_index);
    void PatchBranch(long from, long to);
    void EmitLoadClsInstId();
    void ReleaseVirtualSites();
    void EmitFrameAdjust(long size, bool is_sub);

    // stack conversion operations
    void ProcessParameters(long count, Register top);
    void RegisterRoot();
    void ProcessInstructions();
    void ProcessNot(StackInstr* instr);

    void ProcessLoad(StackInstr* instr);
    void ProcessStore(StackInstr* instruction);
    void ProcessCopy(StackInstr* instr);
    RegInstr* ProcessIntFold(int64_t left_imm, int64_t right_imm, InstructionType type);
    void ProcessIntCalculation(StackInstr* instruction);
    void ProcessFloatCalculation(StackInstr* instruction);
    void ProcessFloatOperation(StackInstr* instruction);
    void ProcessFloatOperation2(StackInstr* instruction);
    void ProcessFloatRound(StackInstr* instruction, const wchar_t mode);
    void ProcessFloatSquareRoot(StackInstr* instruction);
    void ProcessReturn(long params = -1);
    void ProcessStackCallback(long instr_id, StackInstr* instr, long &instr_index, long params);
    void EmitJitSafePoint();
    void EmitWriteBarrier(Register holder);
    void ProcessIntCallParameter();
    void ProcessFloatCallParameter();
    void ProcessFunctionCallParameter();
    void ProcessReturnParameters(MemoryType type);
    void ProcessLoadByteElement(StackInstr* instr);
    void ProcessLoadCharElement(StackInstr* instr);
    void ProcessStoreByteElement(StackInstr* instr);
    void ProcessStoreCharElement(StackInstr* instr);
    void ProcessLoadIntElement(StackInstr* instr);
    void ProcessStoreIntElement(StackInstr* instr);
    void ProcessLoadFloatElement(StackInstr* instr);
    void ProcessStoreFloatElement(StackInstr* instr);
    void ProcessJump(StackInstr* instr);
    void ProcessJumpTable(StackInstr* instr);
    void ProcessFloatToInt(StackInstr* instr);
    void ProcessIntToFloat(StackInstr* instr);

    // Add byte code to buffer
    inline void AddMachineCode(uint32_t i) {
      if(code_index * sizeof(uint32_t) >= (uint32_t)code_buf_max) {
        code_buf_max *= 2;
        code = (uint32_t*)realloc(code, code_buf_max);
        if(!code) {
          wcerr << L"Unable to allocate JIT memory!" << endl;
          VmExit(1);
        }
      }
      code[code_index++] = i;
    }

    // Encodes and writes out a 32-bit integer value
    inline void AddImm(int32_t imm) {
      AddMachineCode(imm);
    }

    // Returns the name of a register
    wstring GetRegisterName(Register reg);

    /**
     * Loads the object reference an instance-memory access goes through into a
     * register, whatever shape it has on the working stack
     */
    RegisterHolder* LoadObjectReference(RegInstr* left);

    /**
     * Check for 'Nil' dereferencing
     */
    /**
     * A bridge call's reported status (#925).
     *
     * The call returns 0, or a negative status in the guard stubs' space, in
     * X0. A negative one leaves the method the way a guard stub does -- through
     * the teardown, with the status in X0 -- so the interpreter's bridge can
     * recover it into an active Try().
     *
     * b.lt and not b.ne: 0 is success and every status is negative, while a
     * bridge call that yields a value leaves a positive one in X0. The branch
     * targets the teardown directly rather than a handler of its own, because
     * X0 is already what a handler would be setting; see the patch loop for
     * why not adding one matters here.
     */
    inline void CheckBridgeStatus() {
      cmp_imm_reg(0, X0);
#ifdef _DEBUG_JIT
      std::wcout << L"  " << (++instr_count) << L": [b.lt <teardown>]" << std::endl;
#endif
      bridge_status_offsets.push_back(code_index);
      AddMachineCode(0x5400000B);        // b.lt, imm19 patched in Compile()

      // cmp_imm_reg left last_cmp_was_zero set, which is a peephole: a
      // following EQL_INT/NEQL_INT jump would emit `cbz/cbnz last_cmp_reg`
      // instead of using the flags -- and last_cmp_reg is now X0, holding this
      // call's return value. The comparison above is consumed by the branch
      // above and by nothing else, so say so.
      last_cmp_was_zero = false;
    }

    inline void CheckNilDereference(Register reg) {
      // less than zero
      cmp_imm_reg(0, reg);
 #ifdef _DEBUG_JIT_JIT
      std::wcout << L"  " << (++instr_count) << L": [b.eq]" << std::endl;
 #endif
      deref_offsets.push_back(code_index);
      AddMachineCode(0x54000000);


      // jump to exit
      // ...
    }

    /**
     * Check for divide by 0
     */
    inline void CheckIntDivideByZero(Register reg) {
      // less than zero
      cmp_imm_reg(0, reg);

 #ifdef _DEBUG_JIT_JIT
      std::wcout << L"  " << (++instr_count) << L": [b.eq]" << std::endl;
 #endif
      div_by_zero_offsets.push_back(code_index);
      AddMachineCode(0x54000000);


      // jump to exit
      // ...
    }

    inline void CheckFloatDivideByZero(Register reg) {
      // less than zero
      cmp_imm_freg((size_t)(&float_consts[0]), reg);

#ifdef _DEBUG_JIT_JIT
      std::wcout << L"  " << (++instr_count) << L": [b.eq]" << std::endl;
#endif
      div_by_zero_offsets.push_back(code_index);
      AddMachineCode(0x54000000);


      // jump to exit
      // ...
    }

    /**
     * Checks array bounds
     */
    inline void CheckArrayBounds(Register reg, Register max_reg) {
      // less than zero
      cmp_imm_reg(0, reg);
 #ifdef _DEBUG_JIT_JIT
      std::wcout << L"  " << (++instr_count) << L": [b.lt]" << std::endl;
 #endif
      const long less_index = code_index;
      AddMachineCode(0x5400000B);
      // jump to exit
      // ...

      // greater-equal than max
      cmp_reg_reg(max_reg, reg);
#ifdef _DEBUG_JIT_JIT
        std::wcout << L"  " << (++instr_count) << L": [b.ge]" << std::endl;
#endif
      const long greater_index = code_index;
      AddMachineCode(0x5400000A);
      bounds_sites.push_back({ less_index, greater_index, reg, max_reg });

      // jump to exit
      // ...
    }

    // Fails the compile. The first reason, with the instruction being
    // translated, is what OBJECK_JIT_REPORT=1 prints for the method: a bare
    // "compile failed" said nothing about which resource or shape gave out.
    void CompileFailed(const std::wstring& reason) {
      if(compile_success) {
        compile_fail_reason = reason;
        compile_fail_instr = instr_index - 1;
      }
      compile_success = false;
    }

    // The next 'count' operands as a math call takes them, in a register or in the frame.
    // The compiler hands it nothing else; a changed image's literal was read as an offset
    // from the frame. Such a method is left to the interpreter.
    bool HasMathOperands(size_t count) {
      for(size_t i = 0; i < count; ++i) {
        const RegType type = i < working_stack.size() ? working_stack[i]->GetType() : IMM_INT;
        if(type != REG_FLOAT && type != MEM_FLOAT && type != MEM_INT) {
          CompileFailed(L"a math operation on an operand of an unexpected kind");
          return false;
        }
      }
      return true;
    }

    // the reason a method past MAX_CODE_WORDS is not compiled
    std::wstring CodeTooLargeReason() const {
      return L"more than " + std::to_wstring(MAX_CODE_WORDS) + L" words of machine code (" +
             std::to_wstring(code_index) + L" so far), past the reach of a conditional branch";
    }

    // What holds the pool's registers, for an exhaustion report
    std::wstring PoolPressure() {
      size_t gp_stack = 0, fp_stack = 0;
      for(RegInstr* entry : working_stack) {
        if(entry->GetType() == REG_INT) {
          ++gp_stack;
        }
        else if(entry->GetType() == REG_FLOAT) {
          ++fp_stack;
        }
      }
      return L"the working stack holds " + std::to_wstring(gp_stack) + L" integer and " +
        std::to_wstring(fp_stack) + L" float register(s) in " + std::to_wstring(working_stack.size()) +
        L" entries, of a pool of " + std::to_wstring(gp_pool_size) + L" integer and " +
        std::to_wstring(fp_pool_size) + L" float";
    }

    void AuditRegisterPool();

    /**
     * Gets an avaiable register from
     */
    inline RegisterHolder* GetRegister(bool use_aux = true) {
      RegisterHolder* holder;
      if(aval_regs.empty()) {
        // evict a cached local register before failing
        if(!local_reg_cache.empty()) {
          auto it = local_reg_cache.begin();
          holder = it->second;
          local_reg_cache.erase(it);
          used_regs.push_back(holder);
#ifdef _VERBOSE
          wcout << L"\t * evicting cached " << GetRegisterName(holder->GetRegister()) << L" *" << endl;
#endif
          return holder;
        }
#ifdef _DEBUG_JIT_JIT
        wcout << L">>> No general registers avaiable! <<<" << endl;
#endif
        CompileFailed(L"no free integer register: " + PoolPressure());
        holder = new RegisterHolder(X0, false);
        used_regs.push_back(holder);
      }
      else {
        holder = aval_regs.back();
        aval_regs.pop_back();
        used_regs.push_back(holder);
      }
#ifdef _VERBOSE
      wcout << L"\t * allocating " << GetRegisterName(holder->GetRegister()) << L" *" << endl;
#endif

      return holder;
    }

    // Returns a register to the pool
    inline void ReleaseRegister(RegisterHolder* h) {
#ifdef _VERBOSE
      wcout << L"\t * releasing " << GetRegisterName(h->GetRegister())
            << L" *" << endl;
#endif

#ifdef _DEBUG_JIT_JIT
      assert(!h->IsDouble());
      for(size_t i  = 0; i < aval_regs.size(); ++i) {
        assert(h != aval_regs[i]);
      }
#endif
      aval_regs.push_back(h);
      used_regs.remove(h);
    }

    // Gets an avaiable register from
    // the pool of registers
    inline RegisterHolder* GetFpRegister() {
      RegisterHolder* holder;
      if(aval_fregs.empty()) {
        // evict a cached local float register before failing
        if(!local_freg_cache.empty()) {
          auto it = local_freg_cache.begin();
          holder = it->second;
          local_freg_cache.erase(it);
          used_fregs.push_back(holder);
#ifdef _VERBOSE
          wcout << L"\t * evicting cached " << GetRegisterName(holder->GetRegister()) << L" *" << endl;
#endif
          if(holder->GetRegister() >= D8) {
            fp_callee_saved_used = true;
            fp_callee_used_mask |= 1u << (holder->GetRegister() - D8);
          }
          return holder;
        }
        CompileFailed(L"no free float register: " + PoolPressure());
#ifdef _DEBUG_JIT_JIT
        wcout << L">>> No D registers avaiable! <<<" << endl;
#endif
        aval_fregs.push_back(new RegisterHolder(D0, true));
        holder = aval_fregs.back();
        aval_fregs.pop_back();
        used_fregs.push_back(holder);
      }
      else {
        holder = aval_fregs.back();
        aval_fregs.pop_back();
        used_fregs.push_back(holder);
      }
#ifdef _VERBOSE
      wcout << L"\t * allocating " << GetRegisterName(holder->GetRegister())
            << L" *" << endl;
#endif

      if(holder->GetRegister() >= D8) {
        fp_callee_saved_used = true;
        fp_callee_used_mask |= 1u << (holder->GetRegister() - D8);
      }
      return holder;
    }

    // A free callee-saved float register (D8-D15) for a value that must
    // survive a call, or nullptr when none is free. The prologue's save of
    // those registers then stays for the method (fp_callee_saved_used).
    inline RegisterHolder* GetCalleeSavedFpRegister() {
      for(auto it = aval_fregs.begin(); it != aval_fregs.end(); ++it) {
        if((*it)->GetRegister() >= D8) {
          RegisterHolder* holder = *it;
          aval_fregs.erase(it);
          used_fregs.push_back(holder);
          fp_callee_saved_used = true;
          fp_callee_used_mask |= 1u << (holder->GetRegister() - D8);
          return holder;
        }
      }
      return nullptr;
    }

    // Returns a register to the pool
    inline void ReleaseFpRegister(RegisterHolder* h) {
#ifdef _DEBUG_JIT_JIT
      assert(h->IsDouble());
      for(size_t i = 0; i < aval_fregs.size(); ++i) {
        assert(h != aval_fregs[i]);
      }
#endif

#ifdef _VERBOSE
      wcout << L"\t * releasing: " << GetRegisterName(h->GetRegister())
            << L" * " << endl;
#endif
      aval_fregs.push_back(h);
      used_fregs.remove(h);
    }

    // Caches a register holding a local variable value (by frame offset).
    void CacheLocalRegister(long offset, RegisterHolder* h) {
      auto it = local_reg_cache.find(offset);
      if(it != local_reg_cache.end()) {
        ReleaseRegister(it->second);
        local_reg_cache.erase(it);
      }
      used_regs.remove(h);
      local_reg_cache[offset] = h;
    }

    void CacheLocalFpRegister(long offset, RegisterHolder* h) {
      auto it = local_freg_cache.find(offset);
      if(it != local_freg_cache.end()) {
        ReleaseFpRegister(it->second);
        local_freg_cache.erase(it);
      }
      used_fregs.remove(h);
      local_freg_cache[offset] = h;
    }

    // Releases all cached registers back to their pools.
    void FlushLocalCache() {
      for(auto& pair : local_reg_cache) {
        ReleaseRegister(pair.second);
      }
      local_reg_cache.clear();

      for(auto& pair : local_freg_cache) {
        ReleaseFpRegister(pair.second);
      }
      local_freg_cache.clear();
    }

    // A value left on the working stack across a block boundary (a jump, a
    // jump table, falling into a label) must be in a register before it. A deferred LOAD (MEM_INT/MEM_FLOAT, still naming its
    // slot) is otherwise materialized by whichever later store overwrites the
    // slot, and that store's block runs on one path only: the other path reads
    // a register nothing set. `f(a <> Nil & a->X(), b <> Nil & b->Y())` keeps
    // the first argument in the temp both `&`s store to (#1256). Every boundary
    // calls this, so the first one after a push -- on every path to a later
    // use -- does the load, and later blocks see the same register.
    void MaterializeWorkingStack() {
      for(size_t wi = 0; wi < working_stack.size(); ++wi) {
        RegInstr* pend = working_stack[wi];
        if(pend->GetType() == MEM_INT) {
          RegisterHolder* mh = GetRegister();
          move_mem_reg((long)pend->GetOperand(), SP, mh->GetRegister());
          delete pend;
          working_stack[wi] = new RegInstr(mh);
        }
        else if(pend->GetType() == MEM_FLOAT) {
          RegisterHolder* mh = GetFpRegister();
          move_mem_freg((long)pend->GetOperand(), SP, mh->GetRegister());
          delete pend;
          working_stack[wi] = new RegInstr(mh);
        }
      }
    }

    // move instructions
    void move_sp_reg(Register dest);

    void move_reg_mem8(Register src, long offset, Register dest);
    void move_mem8_reg(long offset, Register src, Register dest);
    void move_imm_mem8(int8_t imm, long offset, Register dest);

    void move_reg_mem32(Register src, long offset, Register dest);
    void move_mem32_reg(long offset, Register src, Register dest);

    void move_mem16_reg(long offset, Register src, Register dest);
    void move_reg_mem16(Register src, long offset, Register dest);

    void move_imm_mem32(int32_t imm, long offset, Register dest);
    void move_reg_reg(Register src, Register dest);
    void move_reg_mem(Register src, long offset, Register dest);
    void move_mem_reg(long offset, Register src, Register dest);
    // Shared load/store emitter with a SIGNED byte displacement. base=Rn (address),
    // data=Rt (value), scale=access width (8/4/2/1). Non-negative offsets use the
    // scaled unsigned-immediate LDR/STR (byte-identical to the historical encoding);
    // negative offsets use the unscaled signed LDUR/STUR form the scaled imm cannot
    // represent. Centralizes the sign handling that the old per-encoder abs() broke.
    void emit_ldst_imm(uint32_t scaled_op, long scale, long offset, Register base, Register data);
    void move_imm_memf(RegInstr* instr, long offset, Register dest);
    void move_imm_mem(int64_t imm, long offset, Register dest);
#ifdef _WIN64
    void move_imm_reg(int64_t imm, Register reg);
#else
    void move_imm_reg(long imm, Register reg);
#endif
    void move_imm_reg32(int32_t imm, Register reg);
    void move_imm_freg(RegInstr* instr, Register reg);
    void move_mem_freg(long offset, Register src, Register dest);
    void move_freg_mem(Register src, long offset, Register dest);
    void move_freg_freg(Register src, Register dest);
    void fmov_freg_freg(Register src, Register dest);   // fmov Dd, Dn, the register itself (move_freg_freg bridges through a GP register)

    // math instructions
    void math_imm_reg(int64_t imm, Register reg, InstructionType type);
    void math_reg_reg(Register src, Register dest, InstructionType type);
    void math_mem_reg(long offset, Register reg, InstructionType type);
    void math_mem_freg(long offset, RegisterHolder *&reg, InstructionType type);
    void math_freg_freg(Register src, RegisterHolder *&dest, InstructionType type);

    // logical
    void and_imm_reg(int64_t imm, Register reg);
    void and_reg_reg(Register src, Register dest);
    void and_mem_reg(long offset, Register src, Register dest);
    void or_imm_reg(int64_t imm, Register reg);
    void or_reg_reg(Register src, Register dest);
    void or_mem_reg(long offset, Register src, Register dest);
    void xor_imm_reg(int64_t imm, Register reg);
    void xor_reg_reg(Register src, Register dest);
    void xor_mem_reg(long offset, Register src, Register dest);
    void not_reg(Register reg);

    // add instructions
    void add_imm_mem(int64_t imm, long offset, Register dest);
    void add_imm_reg(int64_t imm, Register reg);
    void add_freg_freg(Register src, Register dest);
    void add_mem_reg(long offset, Register src, Register dest);
    void add_reg_reg(Register src, Register dest);

    // sub instructions
    void sub_freg_freg(Register src, Register dest);
    void sub_imm_reg(int64_t imm, Register reg);
    void sub_imm_mem(int64_t imm, long offset, Register dest);
    void sub_reg_reg(Register src, Register dest);
    void sub_mem_reg(long offset, Register src, Register dest);

    // mul instructions
    void mul_freg_freg(Register src, Register dest);
    void mul_imm_reg(int64_t imm, Register reg);
    void mul_reg_reg(Register src, Register dest);
    void mul_mem_reg(long offset, Register src, Register dest);

    // div instructions
    void div_freg_freg(Register src, Register dest);
    void div_imm_reg(int64_t imm, Register reg, bool is_mod = false);
    void EmitMagicDivision(int64_t d, Register dest, bool is_mod);
    void add_shifted_reg_reg(Register src, int shift, Register dest);
    void add_lsr_reg_reg(Register src, int shift, Register dest);
    void smulh_reg_reg_reg(Register a, Register b, Register dest);
    void msub_reg_reg_reg(Register a, Register b, Register minuend, Register dest);
    void div_reg_reg(Register src, Register dest, bool is_mod = false, bool src_nonzero = false);
    void div_mem_reg(long offset, Register src, Register dest, bool is_mod = false);

    // operations
    void round_freg_freg(Register src, Register dest);
    void floor_freg_freg(Register src, Register dest);
    void ceil_freg_freg(Register src, Register dest);
    void sqrt_freg_freg(Register src, Register dest);

    // compare instructions
    void cmp_reg_reg(Register src, Register dest);
    void cmp_mem_reg(long offset, Register src, Register dest);
    void cmp_imm_reg(int64_t imm, Register reg);

    // CBZ/CBNZ: Compare and Branch if Zero/Non-Zero (optimized for zero comparisons)
    void cbz_reg(Register reg);   // Branch if reg == 0
    void adr_reg(long byte_offset, Register dest);                          // adr Xd, pc+offset
    void ldrsw_base_index_reg(Register base, Register index, Register dest); // ldrsw Xt, [Xn, Xm, lsl #2]
    void ldr_base_index_reg(Register base, Register index, Register dest);   // ldr Xt, [Xn, Xm, lsl #3]
    void stp_xzr_mem(long offset, Register base);                            // stp xzr, xzr, [Xn, #offset]
    void ldar_reg_mem(Register base, Register dest);                         // ldar Xt, [Xn]
    void stlr_reg_mem(Register src, Register base, bool is32);               // stlr Xt/Wt, [Xn]
    void str_base_index_reg(Register src, Register base, Register index);    // str Xt, [Xn, Xm, lsl #3]
    void fmov_reg_freg(Register src, Register dest);                        // fmov Dd, Xn
    void fmov_freg_reg(Register src, Register dest);                         // fmov Xd, Dn
    void move_imm64_reg(int64_t imm, Register reg);                          // movz/movk, never the constant pool
    void add_sp_imm_reg(long imm, Register dest);                            // add Xd, sp, #imm
    void load_long(long offset, Register base, Register dest);               // a VM `long`: 4 bytes on Windows
    void store_long(Register src, long offset, Register base);
    void store_long_zero(long offset, Register base);
    void str_xzr_mem(long offset, Register base);                            // str xzr, [Xn, #offset]
    void EmitZeroWords(long offset, long words, Register base);
    void ldr_base_index_freg(Register base, Register index, Register dest);  // ldr Dt, [Xn, Xm, lsl #3]
    void br_reg(Register reg);                                               // br Xn
    void cbnz_reg(Register reg);  // Branch if reg != 0

    void cmp_freg_freg(Register src, Register dest);
    void cmp_mem_freg(long offset, Register src, Register dest);
    void cmp_imm_freg(size_t addr, Register reg);

    void cmov_reg(Register reg, InstructionType oper);

    // inc/dec instructions
    void dec_reg(Register dest);
    void dec_mem(long offset, Register dest);
    void inc_mem(long offset, Register dest);

    // shift instructions
    void shl_reg_reg(Register src, Register dest);
    void shl_mem_reg(long offset, Register src, Register dest);
    void shl_imm_reg(int64_t value, Register dest);

    void shr_reg_reg(Register src, Register dest);
    void shr_mem_reg(long offset, Register src, Register dest);
    void shr_imm_reg(int64_t value, Register dest);

    // push/pop instructions
    void push_imm(int32_t value);
    void push_reg(Register reg);
    void pop_reg(Register reg);
    void push_mem(long offset, Register src);

    // type conversion instructions
    void vcvt_freg_reg(Register src, Register dest);
    void vcvt_imm_reg(RegInstr* instr, Register reg);
    void vcvt_mem_reg(long offset, Register src, Register dest);
    void vcvt_reg_freg(Register src, Register dest);
    void vcvt_imm_freg(RegInstr* instr, Register reg);
    void vcvt_mem_freg(long offset, Register src, Register dest);

    // function call instruction
    void call_reg(Register reg);

    // generates a conditional jump
    bool cond_jmp(InstructionType type);
    void loop(long offset);

    // Calculates array element offset.
    // Note: this code must match up
    // with the interpreter's 'ArrayIndex'
    // method. Bounds checks are not done on
    // JIT code.
    RegisterHolder* ArrayIndex(StackInstr* instr, MemoryType type);

    // Caculates the indices for
    // memory references.
    void ProcessIndices();

  public:
    static void Initialize(StackProgram* p);

    JitArm64() {
    }

    ~JitArm64() {
      for(StackInstr* jump : synthetic_jumps) {
        delete jump;
      }
      synthetic_jumps.clear();

      while(!working_stack.empty()) {
        RegInstr* instr = working_stack.front();
        working_stack.pop_front();
        if(instr) {
          delete instr;
          instr = nullptr;
        }
      }

      while(!aval_regs.empty()) {
        RegisterHolder* holder = aval_regs.back();
        aval_regs.pop_back();
        if(holder) {
          delete holder;
          holder = nullptr;
        }
      }

      while(!aval_fregs.empty()) {
        RegisterHolder* holder = aval_fregs.back();
        aval_fregs.pop_back();
        if(holder) {
          delete holder;
          holder = nullptr;
        }
      }

      while(!used_regs.empty()) {
        RegisterHolder* holder = used_regs.front();
        if(holder) {
          delete holder;
          holder = nullptr;
        }
        // next
        used_regs.pop_front();
      }
      used_regs.clear();

      while(!used_fregs.empty()) {
        RegisterHolder* holder = used_fregs.front();
        if(holder) {
          delete holder;
          holder = nullptr;
        }
        // next
        used_fregs.pop_front();
      }
      used_fregs.clear();
    }

    //
    // Compiles stack code into AMD64 machine code
    //
    bool Compile(StackMethod* cm);
  };

  /**
   * Prototype for jit function
   */
  typedef long (*jit_fun_ptr)(long cls_id, long mthd_id, size_t* cls_mem, size_t *inst,
                              size_t *op_stack, size_t*stack_pos, StackFrame **call_stack,
                              long *call_stack_pos, size_t **jit_mem, long *offset, int64_t*ints);


  /**
   * JIT runtime wrapper class
   */
  class JitRuntime {
    static StackProgram* program;

  public:
    static void Initialize(StackProgram* p);

    // Executes machine code
    long Execute(StackMethod* method, size_t* inst, size_t* op_stack, size_t* stack_pos,
                 StackFrame** call_stack, long* call_stack_pos, StackFrame* frame);
  };
}
