/************************************************************************
 * JIT compiler for x86-64 architectures (Windows, macOS and Linux).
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
 *************************************************************************/

#pragma once

#include "../jit_common.h"
#include "../jit_frame_layout.h"
#include <unordered_set>

namespace Runtime {
  // The frame layout (CLS_ID .. FRAME_MEM, the TMP_* spill slots, RED_ZONE,
  // NATIVE_ARGS/OUT_ARGS and the REC_* record block) lives in
  // ../jit_frame_layout.h, shared with the collector.

#define MAX_DBLS 256
#define BUFFER_SIZE 512
#define PAGE_SIZE 4096

  // register type
  typedef enum _RegType {
    IMM_INT = -4000,
    REG_INT,
    MEM_INT,
    IMM_FLOAT,
    REG_FLOAT,
    MEM_FLOAT,
  } RegType;

  // general and SSE registers
  typedef enum _Register {
    RAX = -5000,
    RBX,
    RCX,
    RDX,
    RDI,
    RSI,
    RBP,
    RSP,
    R8,
    R9,
    R10,
    R11,
    R12,
    R13,
    R14,
    R15,
    XMM0,
    XMM1,
    XMM2,
    XMM3,
    XMM4,
    XMM5,
    XMM6,
    XMM7,
    XMM8,
    XMM9,
    XMM10,
    XMM11,
    XMM12,
    XMM13,
    XMM14,
    XMM15,
  } Register;

  /**
   * RegisterHolder class
   */
  class RegisterHolder {
    Register reg;

  public:
    RegisterHolder(Register r) {
      reg = r;
    }

    ~RegisterHolder() {
    }

    inline Register GetRegister() {
      return reg;
    }
  };

  /**
   * RegInstr class
   */
  class RegInstr {
    RegType type;
    int64_t operand;
#ifdef _WIN64
    size_t operand2;
#endif
    RegisterHolder* holder;
    StackInstr* instr;

  public:
    RegInstr(RegisterHolder* h) {
      if(h->GetRegister() < XMM0) {
        type = REG_INT;
      }
      else {
        type = REG_FLOAT;
      }
      holder = h;
      instr = nullptr;
    }

    RegInstr(double* da) {
      type = IMM_FLOAT;
#ifdef _WIN64
      operand2 = (size_t)da;
#else
      operand = (int64_t)da;
#endif
      holder = nullptr;
      instr = nullptr;
    }

    RegInstr(RegType t, int64_t o) {
      type = t;
      operand = o;
    }

    RegInstr(StackInstr* si);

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

    void SetOperand(int64_t o) {
      operand = o;
    }

    int64_t GetOperand() {
      return operand;
    }

#ifdef _WIN64
    void SetOperand2(size_t o2) {
      operand2 = o2;
    }

    size_t GetOperand2() {
      return operand2;
    }
#endif
  };

  /**
   * Manage executable buffers of memory
   */
  class PageHolder {
    unsigned char* buffer;
    int32_t available, index;

  public:
    PageHolder(int32_t size) {
      index = 0;
      int factor = 1;
      if(size > PAGE_SIZE) {
        factor = size / PAGE_SIZE + 1;
      }
      available = factor * PAGE_SIZE;

#ifdef _WIN64
      buffer = (unsigned char*)VirtualAlloc(nullptr, available, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
      if(!buffer) {
        std::wcerr << L"Unable to allocate JIT memory!" << std::endl;
        VmExit(1);
      }
#else
      if(posix_memalign((void**)&buffer, PAGE_SIZE, available)) {
        std::wcerr << L"Unable to allocate JIT memory!" << std::endl;
        VmExit(1);
      }
      if(mprotect(buffer, available, PROT_READ | PROT_WRITE | PROT_EXEC) < 0) {
        std::wcerr << L"Unable to mprotect" << std::endl;
        VmExit(1);
      }
#endif
    }

    PageHolder();

    ~PageHolder() {
#ifdef _WIN64
      VirtualFree(buffer, 0, MEM_RELEASE);
#else
      munmap(buffer, PAGE_SIZE);
#endif
      buffer = nullptr;
    }

    // Each method starts on a 32-byte boundary, so where a method lands no longer
    // depends on the size of the one before it. Unaligned entries and loop heads made
    // identical code run up to 24% apart (bench_tco) and the benchmark gate noisy.
    static const int32_t CODE_ALIGN = 32;

    inline int32_t Padding() const {
      const uintptr_t addr = reinterpret_cast<uintptr_t>(buffer) + index;
      return static_cast<int32_t>((CODE_ALIGN - (addr & (CODE_ALIGN - 1))) & (CODE_ALIGN - 1));
    }

    inline bool CanAddCode(int32_t size) {
      if(available - size - Padding() > 0) {
        return true;
      }

      return false;
    }

    inline unsigned char* AddCode(unsigned char* code, int32_t size) {
      const int32_t pad = Padding();
      if(pad) {
        memset(buffer + index, 0xCC, pad);  // int3: never executed, traps if reached
        index += pad;
        available -= pad;
      }

      unsigned char* temp = buffer + index;
      memcpy(temp, code, size);
      index += size;
      available -= size;

      return temp;
    }
  };

  /**
   * Manage executable buffers of memory
   */
  class PageManager {
    std::vector<PageHolder*> holders;

  public:
    PageManager();

    ~PageManager();

    unsigned char* GetPage(unsigned char* code, int32_t size);
  };

  /**
   * JIT compiler class for AMD64
   */
  class JitAmd64 : public JitCompiler {
    static PageManager* page_manager;
    std::deque<RegInstr*> working_stack;
    // Every register holder this compiler made (NewRegisterHolder), deleted
    // once by the destructor. The pools, the working stack and the local
    // caches only borrow them. Deleting from the lists instead freed RSI
    // and RDI twice once they had been through the local cache (#773).
    std::vector<RegisterHolder*> all_regs;
    std::vector<RegisterHolder*> aval_regs;
    std::stack<RegisterHolder*> aux_regs;
    RegisterHolder* rax_reg;
    std::vector<RegisterHolder*> aval_xregs;
    std::unordered_map<long, StackInstr*> jump_table; // jump addresses
    std::vector<long> nil_deref_offsets;      // code -1
    // Each array bounds guard (CheckArrayBounds): the two rel32 fields of its
    // jl/jge and the registers holding the index and the element count at the
    // jump. The jumps go to a per-guard cold stub (EmitBoundsStubs) that reports
    // both numbers before the method returns its -2/-3 status.
    struct BoundsSite {
      long less_pos;
      long greater_pos;
      Register index_reg;
      Register size_reg;
    };
    std::vector<BoundsSite> bounds_sites;
    std::vector<long> div_by_zero_offsets;    // code -4
    // A bridge call that reported an error (#925). Not tied to one code: the
    // status is whatever StackCallbackBody returned, already in RAX.
    std::vector<long> bridge_status_offsets;
    long local_space, org_local_space;
    StackMethod* method;
    long instr_count;
    unsigned char* code;
    long code_index;
    long epilog_index;
    long nil_deref_handler_index;
    long bounds_less_handler_index;
    long bounds_greater_handler_index;
    long div_by_zero_handler_index;
    long bridge_status_handler_index;
    double* float_consts;
    long floats_index;
    long instr_index;
    long code_buf_max;
    bool compile_success;
    bool skip_jump;
    // Why the compile failed, for OBJECK_JIT_REPORT=1: the first reason given
    // to CompileFailed, the instruction being translated then, and the method
    // being inlined when it failed inside an inlined callee (else nullptr)
    std::wstring compile_fail_reason;
    long compile_fail_instr;
    // The register pool's size once set up, so AuditRegisterPool can find a
    // holder that was taken and never given back (a leak) or given back twice
    size_t gp_pool_size;
    size_t xmm_pool_size;
    bool pool_audit_reported;

    // loop detection
    struct LoopInfo {
      long header_index;     // LBL instruction index (loop target)
      long backedge_index;   // backward JMP instruction index
    };
    std::vector<LoopInfo> detected_loops;
    // instruction indices of loop-header labels (back-edge targets); only these
    // labels need a GC safepoint poll — if/else merge labels are skipped.
    std::unordered_set<long> safepoint_lbl_indices;

    // GC roots phase 3 (docs/GC_ROOTS_DESIGN.md): the method's reference map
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
      bool andor;   // the and/or temp's copy (GC roots phase 5), not a register
    };
    bool SpillPending(long popped, long keep, long xmm_first, std::vector<PendingSpill>& regs,
                      std::vector<PendingSpill>& xmms, const wchar_t* what, bool gc_point);
    void pop_mem(long offset, Register dest);
    void ReloadPending(const std::vector<PendingSpill>& regs, const std::vector<PendingSpill>& xmms);

    // F3 (docs/JIT_LOOP_LOCALS_DESIGN.md): the hottest integer locals of each
    // loop live in callee-saved registers for the loop's extent. R13-R15 are
    // never handed out by the allocator, every path that leaves JIT code
    // preserves them by ABI, and only INT/CHAR slots qualify (the collector
    // skips those, so a stale copy in the frame slot is invisible to it).
    struct PinRegion {
      long header;                 // instruction index of the loop-header LBL
      long end;                    // instruction index of the last instruction (the back-edge JMP)
      std::vector<long> slots;     // frame offsets (operand3) of the pinned locals, one per register
      std::vector<long> fslots;    // frame offsets of the pinned Float locals, one per XMM register (phase 4d)
      long loop_offset;            // native offset past the entry loads: interior jumps to the header land here
    };
    std::vector<PinRegion> pin_regions;
    int active_pin_region;         // region whose instructions are being emitted, -1 outside any
    bool method_pins;              // some region pins: the prologue saves the pinning registers
    bool method_pins_float;        // some region pins floats: the prologue saves XMM6-XMM9 (Windows; SysV saves around each call instead)
    // Calling-convention phase 2 (docs/JIT_CALLING_CONVENTION_DESIGN.md): the
    // prologue saves XMM10-XMM15 and the epilogue restores them, 96 bytes and
    // twelve movdqu per call, for the pool GetXmmRegister hands out. A method
    // that never took one leaves them untouched, so once the body is emitted
    // Compile() turns both blocks into a jump over themselves (Windows only;
    // POSIX XMMs are caller-saved and there is no block).
    // Every RTRN emits its own epilogue, so a method has as many restore
    // blocks as it has returns, and two save blocks, one per entry; all of
    // them are patched together.
    bool xmm_pool_used;
    std::vector<long> xmm_save_indices;
    long xmm_save_size;
    std::vector<long> xmm_restore_indices;
    long xmm_restore_size;
    // The register-argument entry (docs/JIT_CALLING_CONVENTION_DESIGN.md,
    // section 11; EmitNativePrologue): the frame record block's offset from
    // RBP, the outgoing area's size below the prologue's stack pointer (0
    // when the method makes no native call), and the entry's code offset
    // (-1 while the method has the bridge entry only).
    long rec_base;
    long out_area;
    long native_entry_offset;
    // the callee's result type at the call site being emitted, and whether
    // ProcessStackCallback took the result itself (a native site)
    MemoryType call_return_type;
    bool native_result_taken;
    std::unordered_map<StackInstr*, long> instr_index_of;   // instruction -> index, for the jump fixups
    std::unordered_map<long, long> pin_exit_stub_offsets;   // jump displacement offset -> exit stub offset
    // F8: a select's jump table -- each 32-bit entry is patched with the
    // target's offset relative to the table's own start (see ProcessJumpTable)
    struct TableEntry { long entry_offset; long table_offset; long target_index; };
    std::vector<TableEntry> table_entries;
    std::vector<StackInstr*> synthetic_jumps;   // the tables' default-arm jumps, owned here
    static const int PIN_REG_COUNT = 3;
    static Register PinRegister(int i) {
      static const Register regs[PIN_REG_COUNT] = { R13, R14, R15 };
      return regs[i];
    }
    // phase 4d: XMM6-XMM9 are callee-saved on Windows and outside the pool
    // (which hands out XMM10-XMM15), so a Float loop local can live there. Under
    // SysV the same four serve, with call_reg saving them around each call.
    // (Eight, adding XMM2-XMM5, was measured on Linux: mandelbrot 4% faster, but
    // nbody 4% slower, whose loop calls Sqrt and pays two more stores and loads
    // per pin on every call. Four it stays.)
    static const int PIN_FREG_COUNT = 4;
    static Register PinFloatRegister(int i) {
      static const Register regs[PIN_FREG_COUNT] = { XMM6, XMM7, XMM8, XMM9 };
      return regs[i];
    }
    static bool IsPinFloatRegister(Register r) {
      return r == XMM6 || r == XMM7 || r == XMM8 || r == XMM9;
    }
    void EmitXmmSave(bool store, int disp, Register xmm);
    void PlanPinRegions();
    void AuditRegisterPool();
    int PinRegionStartingAt(long lbl_index);
    int PinRegionContaining(long instr_idx);
    bool PinnedSlot(long offset, int& reg_index);
    bool PinnedFloatSlot(long offset, int& reg_index);
    void EmitPinEntry(int region);
    void EmitPinWriteBack(int region);
    void EmitPinFloatWriteBack(int region);   // SysV: pinned floats to their slots before a call
    void EmitPinFloatReload(int region);      // SysV: and back into XMM6-XMM9 after it
    void EmitPinExitStubs();
    void EmitBoundsStubs();

    // local variable register cache: keeps registers live after store
    // to avoid redundant reloads. Evicted on demand when pool is empty.
    std::unordered_map<long, RegisterHolder*> local_reg_cache;
    std::unordered_map<long, RegisterHolder*> local_xreg_cache;

    // set around ProcessStackCallback for a MTHD_CALL whose callee is bound at
    // compile time: the callback goes to JitCompiler::JitDirectCall with this
    // StackMethod* in place of the opcode
    StackMethod* direct_callee;
    // set around ProcessStackCallback for a MTHD_CALL to a `virtual`
    // declaration or a DYN_MTHD_CALL: the site's inline cache (phase 3),
    // owned by the method's NativeCode once the compile succeeds
    JitVirtualSite* virtual_site;
    std::vector<JitVirtualSite*> virtual_sites;
    // setup and tear down
    void Prolog();
    void Epilog();
    // The two entries. The bridge prologue stores the eleven values
    // JitRuntime::Execute passes, sets `top` to the operand stack's top and
    // drops the arguments from the count, then jumps to the join. The native
    // prologue fills the same slots from its own constants, self and the
    // caller's frame, builds and pushes the frame record, and sets `top` to
    // the end of the caller's outgoing area. RegisterRoot and
    // ProcessParameters follow once.
    void EmitBridgePrologue(long params, Register top, long& join_patch);
    void EmitNativePrologue(long params, Register top);
    // RTRN's value into XMM0 for a native caller
    void EmitReturnValue();

    // stack conversion operations: the arguments sit below `top`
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
    void ProcessFloatSquareRoot(StackInstr* instruction);
    void ProcessFloatRound(StackInstr* instruction, wchar_t mode);

    void ProcessReturn(long params = -1);
    void ProcessStackCallback(long instr_id, StackInstr* instr, long &instr_index, long params);
    void ProcessFunctionCallParameter();
    void ProcessIntCallParameter(RegisterHolder* into = nullptr);
    void ProcessFloatCallParameter();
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
    void EmitJitSafePoint();
    void EmitWriteBarrier(Register holder);
    long EmitNewObjectInline(StackClass* cls, RegisterHolder* result, StackInstr* instr);
    void ProcessFloatToInt(StackInstr* instr);
    void ProcessIntToFloat(StackInstr* instr);

    /**
     * Add byte code to buffer
     */
    void AddMachineCode(unsigned char b) {
      if(code_index == code_buf_max) {
        code = (unsigned char*)realloc(code, code_buf_max * 2);
        if(!code) {
          std::wcerr << L"Unable to allocate memory!" << std::endl;
          VmExit(1);
        }

        code_buf_max *= 2;
      }
      code[code_index++] = b;
    }

    /**
     * Encodes and writes out 32-bit integer values; note sizeof(int)
     */
    inline void AddImm(int imm) {
      unsigned char buffer[sizeof(int)];
      ByteEncode32(buffer, imm);
      for(size_t i = 0; i < sizeof(int); ++i) {
        AddMachineCode(buffer[i]);
      }
    }

    /**
    * Encodes and writes out a 16-bit integer value
    */
    inline void AddImm16(int16_t imm) {
      unsigned char buffer[sizeof(int16_t)];
      ByteEncode16(buffer, imm);
      for(size_t i = 0; i < sizeof(int16_t); ++i) {
        AddMachineCode(buffer[i]);
      }
    }

    /**
     * Encodes and writes out 64-bit integer values
     */
#ifdef _WIN64
    inline void AddImm64(size_t imm) {
      unsigned char buffer[sizeof(size_t)];
      ByteEncode64(buffer, imm);
      for(size_t i = 0; i < sizeof(size_t); ++i) {
        AddMachineCode(buffer[i]);
      }
  }
#else
    inline void AddImm64(long imm) {
      unsigned char buffer[sizeof(int64_t)];
      ByteEncode64(buffer, imm);
      for(size_t i = 0; i < sizeof(int64_t); ++i) {
        AddMachineCode(buffer[i]);
      }
    }
#endif

    /**
     * Encoding for AMD64 "REX.W" bits
     */
    inline unsigned char REXW(Register reg) {
      switch(reg) {
      case RAX:
      case XMM0:
      case R8:
      case XMM8:
        return 0xd0;

      case RBX:
      case XMM3:
      case R11:
      case XMM11:
        return 0xd0 + 0x3;

      case RCX:
      case XMM1:
      case R9:
      case XMM9:
        return 0xd0 + 0x1;

      case RDX:
      case XMM2:
      case R10:
      case XMM10:
        return 0xd0 + 0x2;

      case RDI:
      case XMM7:
      case R15:
      case XMM15:
        return 0xd0 + 0x7;

      case RSI:
      case XMM6:
      case R14:
      case XMM14:
        return 0xd0 + 0x6;

      case RSP:
      case XMM4:
      case R12:
      case XMM12:
        return 0xd0 + 0x4;

      case RBP:
      case XMM5:
      case R13:
      case XMM13:
        return 0xd0 + 0x5;

      default:
        std::wcerr << L"internal error" << std::endl;
        VmExit(1);
        break;
      }

      return 0;
    }

    /**
     * Encoding for AMD64 "B" bits
     */
    inline unsigned char B(Register b) {
      if((b > RSP && b < XMM0) || b > XMM7) {
        return 0x49;
      }

      return 0x48;
    }

    /**
     * Encoding for AMD64 "XB" bits
     */
    inline unsigned char XB(Register b) {
      if((b > RSP && b < XMM0) || b > XMM7) {
        return 0x4b;
      }

      return 0x4a;
    }

    /**
     * Encoding for AMD64 "RXB" bits
     */
    inline unsigned char RXB(Register r, Register b) {
      unsigned char value = 0x4a;
      if((r > RSP && r < XMM0) || r > XMM7) {
        value += 0x4;
      }

      if((b > RSP && b < XMM0) || b > XMM7) {
        value += 0x1;
      }

      return value;
    }

    /**
     * Encoding for AMD64 "RXB" bits
     */
    inline unsigned char RXB32(Register r, Register b) {
      unsigned char value = 0x42;
      if((r > RSP && r < XMM0) || r > XMM7) {
        value += 0x4;
      }

      if((b > RSP && b < XMM0) || b > XMM7) {
        value += 0x1;
      }

      return value;
    }

    /**
     * Encoding for AMD64 "ROB" bits
     */
    inline unsigned char ROB(Register r, Register b) {
      unsigned char value = 0x48;
      if((r > RSP && r < XMM0) || r > XMM7) {
        value += 0x4;
      }

      if((b > RSP && b < XMM0) || b > XMM7) {
        value += 0x1;
      }

      return value;
    }

    /**
     * Calculates the AMD64 MOD R/M offset
     */
    unsigned char ModRM(Register eff_adr, Register mod_rm);

    /**
     * A ModRM byte (built with mod=10 by ModRM or by hand) and its
     * displacement: mod=01 with one byte when the displacement fits, else
     * mod=10 with four. Every memory encoder emitted four unconditionally,
     * seven bytes for a frame slot where four do. A base of RSP or R12 would
     * need a SIB byte, which no encoder here supports; RBP and R13 need the
     * displacement even at zero, which mod=01 supplies.
     */
    inline void EmitModRMDisp(unsigned char modrm, long offset) {
      if(offset >= -128 && offset <= 127) {
        AddMachineCode((unsigned char)((modrm & 0x3f) | 0x40));
        AddMachineCode((unsigned char)(int8_t)offset);
      }
      else {
        AddMachineCode(modrm);
        AddImm((int)offset);
      }
    }

    /**
     * Returns the name of a register
     */
    std::wstring GetRegisterName(Register reg);

    /**
     * Encodes a byte array with a 32-bit value
     */
    inline void ByteEncode32(unsigned char buffer[], int value) {
      memcpy(buffer, &value, sizeof(int));
    }

    /**
     * Encodes a byte array with a 16-bit value
     */
    inline void ByteEncode16(unsigned char buffer[], int16_t value) {
      memcpy(buffer, &value, sizeof(int16_t));
    }

    /**
     * Encodes a byte array with a 64-bit value
     */
#ifdef _WIN64
    inline void ByteEncode64(unsigned char buffer[], size_t value) {
      memcpy(buffer, &value, sizeof(size_t));
    }
#else
  inline void ByteEncode64(unsigned char buffer[], long value) {
      memcpy(buffer, &value, sizeof(int64_t));
    }
#endif

    /**
     * Encodes an array with the binary ID of a register
     */
    void RegisterEncode3(unsigned char& code, long offset, Register reg);

    /**
     * Loads the object reference an instance-memory access goes through into a
     * register, whatever shape it has on the working stack
     */
    RegisterHolder* LoadObjectReference(RegInstr* left);

    /**
     * Check for 'Nil' dereferencing
     */
    inline void CheckNilDereference(Register reg) {
      cmp_imm_reg(0, reg);
#ifdef _DEBUG_JIT
      std::wcout << L"  " << (++instr_count) << L": [je <err>]" << std::endl;
#endif
      // jump not equal
      AddMachineCode(0x0f);
      AddMachineCode(0x84);
      nil_deref_offsets.push_back(code_index);
      AddImm(0);
      // jump to exit
    }

    /**
     * A bridge call's reported status (#925).
     *
     * The call returns 0, or a negative status in the guard stubs' space. A
     * negative one leaves the method the same way a guard stub does -- through
     * the epilogue, with the status in RAX -- so the interpreter's bridge can
     * recover it into an active Try().
     *
     * `jl` and not `jne`: 0 is success and every status is negative, while a
     * bridge call that yields a value leaves a positive one in RAX.
     */
    inline void CheckBridgeStatus() {
      cmp_imm_reg(0, RAX);
#ifdef _DEBUG_JIT
      std::wcout << L"  " << (++instr_count) << L": [jl <bridge-status>]" << std::endl;
#endif
      AddMachineCode(0x0f);
      AddMachineCode(0x8c);                  // jl rel32
      bridge_status_offsets.push_back(code_index);
      AddImm(0);
    }

    /**
     * Check for divide by 0
     */
    inline void CheckDivideByZero(Register reg) {
      if(reg < XMM0) {
        cmp_imm_reg(0, reg);
      }
      else {
        cmp_imm_xreg((size_t)&float_consts[0], reg);
        // ucomisd sets ZF for an unordered compare as well as for an equal one,
        // so a bare je raised "Divide by zero" for `x / NaN`, which the
        // interpreter (right == 0.0, false for NaN) computes as NaN. jp over the
        // je: only a divisor that is really +0.0 or -0.0 takes the trap. Same
        // parity rule as the fused float compare in cond_jmp (#1170).
        AddMachineCode(0x7a);   // jp rel8, over the 6-byte je rel32
        AddMachineCode(0x06);
      }
#ifdef _DEBUG_JIT
      std::wcout << L"  " << (++instr_count) << L": [je <err>]" << std::endl;
#endif
      // jump not equal
      AddMachineCode(0x0f);
      AddMachineCode(0x84);
      div_by_zero_offsets.push_back(code_index);
      AddImm(0);
      // jump to exit
    }

    /**
     * Check for divide by 0
     */
    inline void CheckDivideByZero(int32_t offset, Register src) {
      cmp_imm_mem(offset, src, 0);
#ifdef _DEBUG_JIT
      std::wcout << L"  " << (++instr_count) << L": [je <err>]" << std::endl;
#endif
      // jump not equal
      AddMachineCode(0x0f);
      AddMachineCode(0x84);
      div_by_zero_offsets.push_back(code_index);
      AddImm(0);
      // jump to exit
    }

    /**
     * Checks array bounds
     */
    inline void CheckArrayBounds(Register reg, Register max_reg) {

      // less than zero
      cmp_imm_reg(0, reg);
#ifdef _DEBUG_JIT
      std::wcout << L"  " << (++instr_count) << L": [jl <err>]" << std::endl;
#endif
      // jump not equal
      AddMachineCode(0x0f);
      AddMachineCode(0x8c);
      const long less_pos = code_index;
      AddImm(0);
      // jump to exit

      // greater than max
      cmp_reg_reg(max_reg, reg);
#ifdef _DEBUG_JIT
      std::wcout << L"  " << (++instr_count) << L": [jge <err>]" << std::endl;
#endif
      // jump not equal
      AddMachineCode(0x0f);
      AddMachineCode(0x8d);
      const long greater_pos = code_index;
      AddImm(0);
      // jump to exit
      bounds_sites.push_back({ less_pos, greater_pos, reg, max_reg });
    }

    // A register holder owned by this compiler; all_regs deletes it
    RegisterHolder* NewRegisterHolder(Register reg) {
      RegisterHolder* holder = new RegisterHolder(reg);
      all_regs.push_back(holder);
      return holder;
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

    // What holds the pool's registers, for an exhaustion report
    std::wstring PoolPressure() {
      size_t gp_stack = 0, xmm_stack = 0;
      for(RegInstr* entry : working_stack) {
        if(entry->GetType() == REG_INT) {
          ++gp_stack;
        }
        else if(entry->GetType() == REG_FLOAT) {
          ++xmm_stack;
        }
      }
      return L"the working stack holds " + std::to_wstring(gp_stack) + L" integer and " +
        std::to_wstring(xmm_stack) + L" float register(s) in " + std::to_wstring(working_stack.size()) +
        L" entries, of a pool of " + std::to_wstring(gp_pool_size) + L" integer and " +
        std::to_wstring(xmm_pool_size) + L" float";
    }

    // Gets an available register from the pool of registers
    RegisterHolder* GetRegister(bool use_aux = true) {
      RegisterHolder* holder;
      if(aval_regs.empty()) {
        // evict a cached local register before falling back to aux/failure
        if(!local_reg_cache.empty()) {
          auto it = local_reg_cache.begin();
          holder = it->second;
          local_reg_cache.erase(it);
#ifdef _VERBOSE
          std::wcout << L"\t * evicting cached " << GetRegisterName(holder->GetRegister())
            << L" *" << std::endl;
#endif
          return holder;
        }
        if(use_aux && !aux_regs.empty()) {
          holder = aux_regs.top();
          aux_regs.pop();
        }
        else {
          CompileFailed(L"no free integer register: " + PoolPressure());
#ifdef _DEBUG_JIT
          std::wcout << L">>> No general registers avaiable! <<<" << std::endl;
#endif
          aux_regs.push(rax_reg);
          holder = aux_regs.top();
          aux_regs.pop();
        }
      }
      else {
        holder = aval_regs.back();
        aval_regs.pop_back();
      }
#ifdef _VERBOSE
      std::wcout << L"\t * allocating " << GetRegisterName(holder->GetRegister())
        << L" *" << std::endl;
#endif

      return holder;
    }

    // Returns a register to the pool
    // True when the register is in the free pool: not on the working stack,
    // not caching a local, not held by any RegInstr. Anything else may be live.
    bool IsRegisterFree(Register reg) {
      for(size_t i = 0; i < aval_regs.size(); ++i) {
        if(aval_regs[i]->GetRegister() == reg) {
          return true;
        }
      }
      return false;
    }

    void ReleaseRegister(RegisterHolder* h) {
      // A float holder released here enters the integer pool and is later
      // handed out as the GPR with the same number (XMM14 -> R14). That was
      // harmless while R13-R15 were never live; it corrupts a pinned loop
      // local now. Route it to the right pool and, in report mode, say where.
      if(h->GetRegister() >= XMM0) {
        static const bool report = JitEnvFlag("OBJECK_JIT_REPORT");
        if(report) {
          std::wcerr << L"[jit] " << (method ? method->GetName() : L"?") << L": float register "
                     << GetRegisterName(h->GetRegister()) << L" released into the integer pool at instruction "
                     << (instr_index - 1) << std::endl;
        }
        ReleaseXmmRegister(h);
        return;
      }
#ifdef _VERBOSE
      std::wcout << L"\t * releasing " << GetRegisterName(h->GetRegister())
        << L" *" << std::endl;
#endif

#ifdef _DEBUG_JIT
      assert(h->GetRegister() < XMM0);
      for(size_t i = 0; i < aval_regs.size(); ++i) {
        assert(h != aval_regs[i]);
      }
#endif

      if(h->GetRegister() == RDI || h->GetRegister() == RSI) {
        aux_regs.push(h);
      }
      else {
        aval_regs.push_back(h);
      }
    }

    // Gets an available register from the pool of registers
    RegisterHolder* GetXmmRegister() {
      RegisterHolder* holder;
      xmm_pool_used = true;
      if(aval_xregs.empty()) {
        // evict a cached local float register before failing
        if(!local_xreg_cache.empty()) {
          auto it = local_xreg_cache.begin();
          holder = it->second;
          local_xreg_cache.erase(it);
#ifdef _VERBOSE
          std::wcout << L"\t * evicting cached " << GetRegisterName(holder->GetRegister())
            << L" *" << std::endl;
#endif
          return holder;
        }
        CompileFailed(L"no free float register: " + PoolPressure());
#ifdef _DEBUG_JIT
        std::wcout << L">>> No XMM registers avaiable! <<<" << std::endl;
#endif
        holder = NewRegisterHolder(XMM0);
      }
      else {
        holder = aval_xregs.back();
        aval_xregs.pop_back();
      }
#ifdef _VERBOSE
      std::wcout << L"\t * allocating " << GetRegisterName(holder->GetRegister())
        << L" *" << std::endl;
#endif

      return holder;
    }

    // Returns a register to the pool
    void ReleaseXmmRegister(RegisterHolder* h) {
      // a pinned float register is never in the pool (phase 4d); releasing it
      // would hand a live loop local out as scratch
      if(IsPinFloatRegister(h->GetRegister())) {
        static const bool report_pin = JitEnvFlag("OBJECK_JIT_REPORT");
        if(report_pin) {
          std::wcerr << L"[jit] " << (method ? method->GetName() : L"?") << L": pinned float register "
                     << GetRegisterName(h->GetRegister()) << L" released at instruction " << (instr_index - 1) << std::endl;
        }
        return;
      }
      if(h->GetRegister() < XMM0) {
        static const bool report = JitEnvFlag("OBJECK_JIT_REPORT");
        if(report) {
          std::wcerr << L"[jit] " << (method ? method->GetName() : L"?") << L": integer register "
                     << GetRegisterName(h->GetRegister()) << L" released into the float pool at instruction "
                     << (instr_index - 1) << std::endl;
        }
        ReleaseRegister(h);
        return;
      }
#ifdef _DEBUG_JIT
      assert(h->GetRegister() >= XMM0);
      for(size_t i = 0; i < aval_xregs.size(); ++i) {
        assert(h != aval_xregs[i]);
      }
#endif

#ifdef _VERBOSE
      std::wcout << L"\t * releasing: " << GetRegisterName(h->GetRegister()) << L" * " << std::endl;
#endif
      aval_xregs.push_back(h);
    }

    // Caches a register holding a local variable value (by frame offset).
    // It stays in the cache until a load takes it or a flush releases it.
    void CacheLocalRegister(long offset, RegisterHolder* h) {
      auto it = local_reg_cache.find(offset);
      if(it != local_reg_cache.end()) {
        ReleaseRegister(it->second);
        local_reg_cache.erase(it);
      }
      local_reg_cache[offset] = h;
    }

    void CacheLocalXmmRegister(long offset, RegisterHolder* h) {
      auto it = local_xreg_cache.find(offset);
      if(it != local_xreg_cache.end()) {
        ReleaseXmmRegister(it->second);
        local_xreg_cache.erase(it);
      }
      local_xreg_cache[offset] = h;
    }

    // Releases all cached registers back to their pools.
    void FlushLocalCache() {
      for(auto& pair : local_reg_cache) {
        ReleaseRegister(pair.second);
      }
      local_reg_cache.clear();

      for(auto& pair : local_xreg_cache) {
        ReleaseXmmRegister(pair.second);
      }
      local_xreg_cache.clear();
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
          move_mem_reg((long)pend->GetOperand(), RBP, mh->GetRegister());
          delete pend;
          working_stack[wi] = new RegInstr(mh);
        }
        else if(pend->GetType() == MEM_FLOAT) {
          RegisterHolder* mh = GetXmmRegister();
          move_mem_xreg((long)pend->GetOperand(), RBP, mh->GetRegister());
          delete pend;
          working_stack[wi] = new RegInstr(mh);
        }
      }
    }

    // move instructions
    void move_reg_mem8(Register src, long offset, Register dest);
    void move_mem8_reg(long offset, Register src, Register dest);
    void move_imm_mem8(int8_t imm, long offset, Register dest);
    void move_reg_mem16(Register src, int32_t offset, Register dest);
    void move_mem16_reg(int32_t offset, Register src, Register dest);
    void move_imm_mem16(int16_t imm, int32_t offset, Register dest);
    void move_imm_mem32(int32_t imm, long offset, Register dest);
    void move_reg_mem32(Register src, long offset, Register dest);
    void move_mem32_reg(long offset, Register src, Register dest);
    void move_reg_reg(Register src, Register dest);
    void move_reg_mem(Register src, long offset, Register dest);
    void move_mem_reg(long offset, Register src, Register dest);
    void move_mem_reg32(long offset, Register src, Register dest);
    void move_imm_memx(RegInstr* instr, long offset, Register dest);
    void move_imm_mem(int64_t imm, long offset, Register dest);
#ifdef _WIN64
    void move_imm_reg(int64_t imm, Register reg);
#else
    void move_imm_reg(long imm, Register reg);
#endif
    void move_imm_xreg(RegInstr* instr, Register reg);
    void move_mem_xreg(long offset, Register src, Register dest);
    void move_xreg_mem(Register src, long offset, Register dest);
    void move_xreg_xreg(Register src, Register dest);
    // movq between a general register and an XMM register (the bits, no conversion)
    void move_reg_xreg(Register src, Register dest);
    void move_xreg_reg(Register src, Register dest);
    // pxor dest, src; movups [base + offset], src (16 bytes, no alignment)
    void pxor_xreg_xreg(Register src, Register dest);
    void move_xreg_mem128(Register src, long offset, Register base);

    // math instructions
    void math_imm_reg(int64_t imm, Register reg, InstructionType type);
    void math_reg_reg(Register src, Register dest, InstructionType type);
    void math_xreg_xreg(Register src, Register dest, InstructionType type);
    void math_mem_reg(long offset, Register reg, InstructionType type);
    void math_mem_xreg(long offset, Register reg, InstructionType type);

    // logical
    void and_imm_reg(int64_t imm, Register reg);
    void and_reg_reg(Register src, Register dest);
    void and_mem_reg(long offset, Register src, Register dest);
    void not_reg(Register reg);
    void neg_reg(Register reg);
    long EmitDivMinusOneFastPath(Register dest, bool is_mod);
    void PatchDivMinusOneJump(long done_patch);

    void or_imm_reg(int64_t imm, Register reg);
    void or_reg_reg(Register src, Register dest);
    void or_mem_reg(long offset, Register src, Register dest);
    void xor_imm_reg(int64_t imm, Register reg);
    void xor_reg_reg(Register src, Register dest);
    void xor_mem_reg(long offset, Register src, Register dest);

    // float functions
    void fstp_mem(int32_t offset, Register src);
    void fsin();
    void fcos();
    void ftan();
    void fsqrt();
    void flog();
    void flog10();

    // add instructions
    void add_imm_mem(int64_t imm, long offset, Register dest);
    void add_imm_reg(int64_t imm, Register reg);
    void add_imm_xreg(RegInstr* instr, Register reg);
    void add_xreg_xreg(Register src, Register dest);
    void add_mem_reg(long offset, Register src, Register dest);
    void add_mem_xreg(long offset, Register src, Register dest);
    void add_reg_reg(Register src, Register dest);
    void sqrt_xreg_xreg(Register src, Register dest);
    void round_xreg_xreg(Register src, Register dest, wchar_t mode);

    // sub instructions
    void sub_imm_xreg(RegInstr* instr, Register reg);
    void sub_xreg_xreg(Register src, Register dest);
    void sub_mem_xreg(long offset, Register src, Register dest);
    void sub_imm_reg(int64_t imm, Register reg);
    void sub_imm_mem(int64_t imm, long offset, Register dest);
    void sub_reg_reg(Register src, Register dest);
    void sub_mem_reg(long offset, Register src, Register dest);

    // mul instructions
    void mul_imm_xreg(RegInstr* instr, Register reg);
    void mul_xreg_xreg(Register src, Register dest);
    void mul_mem_xreg(long offset, Register src, Register dest);
    void mul_imm_reg(int64_t imm, Register reg);
    void mul_reg_reg(Register src, Register dest);
    void mul_mem_reg(long offset, Register src, Register dest);

    // div instructions
    void div_imm_xreg(RegInstr* instr, Register reg);
    void div_xreg_xreg(Register src, Register dest);
    void div_mem_xreg(long offset, Register src, Register dest);
    void div_imm_reg(int64_t imm, Register reg, bool is_mod = false);
    void EmitMagicDivision(int64_t d, Register dest, bool is_mod);
    void imul_mem(long offset, Register base);
    void lea_base_index_reg(long disp, Register base, Register index, int scale, Register dest);
    // mov dest, [base + index*scale + disp] and its movsd twin: one load where
    // the operand-stack code used to shift, add and then load
    void move_base_index_xreg(long disp, Register base, Register index, int scale, Register dest);
    // mov [base + index*scale + disp], src
    void move_reg_base_index(Register src, long disp, Register base, Register index, int scale);
    // lea dest, [src + offset]
    void lea_mem_reg(long offset, Register src, Register dest);
    // 32-bit inc/dec of a memory word (a `long` on Windows)
    void inc_mem32(long offset, Register dest);
    void dec_mem32(long offset, Register dest);
    // a forward jump's rel32 placeholder, patched to land here
    void PatchForwardJump(long patch_index);
    void EmitLoadClsInstId();
    // A native call site (the calling convention's register-argument entry):
    // the call's values into this frame's outgoing area, then a bound
    // callee's entry, or a cached site's record (the receiver's class or the
    // func-ref word against the site's current record; JitResolveVirtualSite
    // or JitResolveFuncRefSite on a miss), called with self and this frame's
    // pointer in registers. The bridge, with the values copied onto the
    // operand stack, is the slow path: no native code yet, a full call stack,
    // a Nil receiver, a miss the resolver cannot fill. Both paths leave an
    // Int or Float result in XMM0.
    void MarshalOutArgs(long params);
    void EmitNativeCallSite(long instr_id, StackInstr* instr, long instr_index, long params);
    // with RAX holding the entry: the depth check, the argument registers,
    // the call, the status check; the jumps to the slow path, the error
    // block and past the slow path are returned for patching
    void EmitNativeCall(long self_offset, std::vector<long>& slow_patches, long& error_patch, long& done_patch);
    // the bridge sequence: JitDirectCall for a bound callee, else
    // JitStackCallback with the opcode
    void EmitBridgeCall(long instr_id, StackInstr* instr, long instr_index);
    void div_reg_reg(Register src, Register dest, bool is_mod = false, bool src_nonzero = false);
    void div_mem_reg(long offset, Register src, Register dest, bool is_mod = false);

    // compare instructions
    void cmp_reg_reg(Register src, Register dest);
    void cmp_mem_reg(long offset, Register src, Register dest);
    void cmp_imm_reg(int64_t imm, Register reg);
    void cmp_imm_mem(long offset, Register src, int64_t imm);
    void cmp_xreg_xreg(Register src, Register dest);
    void cmp_mem_xreg(long offset, Register src, Register dest);
    void cmp_imm_xreg(size_t addr, Register reg);
    void cmov_reg(Register reg, InstructionType oper);

    // inc/dec instructions
    void inc_reg(Register dest);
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
    void sar_imm_reg(int64_t value, Register dest);
    void sar_reg_reg(Register src, Register dest);
    void sar_mem_reg(long offset, Register src, Register dest);

    // push/pop instructions
    void push_imm(long value);
    void push_reg(Register reg);
    void pop_reg(Register reg);
    void push_mem(long offset, Register src);

    // type conversion instructions
    void cvt_xreg_reg(Register src, Register dest);
    void cvt_imm_reg(RegInstr* instr, Register reg);
    void cvt_mem_reg(long offset, Register src, Register dest);
    void cvt_reg_xreg(Register src, Register dest);
    void cvt_imm_xreg(RegInstr* instr, Register reg);
    void cvt_mem_xreg(long offset, Register src, Register dest);

    // function call instruction
    void call_reg(Register reg);
    void jmp_reg(Register reg);
    long lea_rip_reg(Register dest);
    void movsxd_base_index_reg(Register base, Register index, Register dest);
    RegisterHolder* call_xfunc(double(*func_ptr)(double), RegInstr* left);
    RegisterHolder* call_xfunc2(double(*func_ptr)(double, double), RegInstr* left);

    // generates a conditional jump
    bool cond_jmp(InstructionType type);
    void loop(long offset);

    // Calculates array element offset.
    // Note: this code must match up with the interpreter's 'ArrayIndex' method.
    RegisterHolder* ArrayIndex(StackInstr* instr, MemoryType type);

    // Calculates the indices for memory references.
    void ProcessIndices();

  public:
    static void Initialize(StackProgram* p);

    JitAmd64() {
    }

    ~JitAmd64() {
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

      // each holder once, whichever list last borrowed it (all_regs)
      for(RegisterHolder* holder : all_regs) {
        delete holder;
      }
      all_regs.clear();
    }

    /**
     * Compiles stack code into AMD64 machine code
     */
    bool Compile(StackMethod* cm);
  };

  /**
   * Prototype for JIT function
   */
  typedef long(*jit_fun_ptr)(long cls_id, long mthd_id, size_t* cls_mem, size_t* inst, size_t* op_stack, size_t* stack_pos,
                             StackFrame** call_stack, long* call_stack_pos, size_t** jit_mem, long* offset, size_t* frame_mem);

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
